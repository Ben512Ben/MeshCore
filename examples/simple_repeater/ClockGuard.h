#pragma once
// ---------------------------------------------------------------------------------------------------------------
// ClockGuard.h - keeps the trail bot's clock honest (pure logic, no Arduino: tested on a PC, tools/trailbot_tests).
//
// Why: the trail bot stamps the <...> commands it relays with its own clock. A repeater that sees such a stamp more than 5 minutes
// ahead of its own clock sets its clock to it (item 44), and every repeater only accepts a command whose stamp is newer than the last
// one it accepted. A bot clock that runs fast therefore (1) drags the other repeaters forward and (2) makes them ignore the
// commands you send from your phone until real time catches up with the bot's stamps.
//
// What this file provides:
//   ClockCorr   a software correction for a clock that runs fast or slow: corrected = raw - (what has been taken off so far) -
//               (raw time since the reference) x ppm / 1e6. Monotonic (it only ever repeats a second, never goes back), so
//               stamps stay in order. DriftClock.h puts it between the hardware clock and the mesh.
//   ClockModel  decides what a time reference tells us. A reference is the timestamp of one of YOUR messages on the command
//               channel (plus 2 s for the radio delay: the clock is then set to the stamp + 1 s, never ahead). Small errors are corrected at once; a big step back needs a second message to agree (a delayed
//               message looks like a clock that is ahead); the drift (ppm) is learned from the fixes at least 6 hours apart.
//   clkRelayOk  the guard: relays are only sent when the clock was checked recently (6 h; 24 h once the drift has been learned).
// ---------------------------------------------------------------------------------------------------------------
#include <stdint.h>
#include <stdlib.h>

#define CLK_VALID_AFTER     1767225600UL   // 1 Jan 2026: an earlier clock is "not set"
#define CLK_MSG_DELAY_S     2              // a message's stamp is when it was sent: it arrives about this much later
#define CLK_SMALL_MSG_S     10             // within this of a message's time: the clock is left alone (and counts as checked)
#define CLK_SMALL_NTP_S     2              // ... of the internet time
#define CLK_BIG_BACK_S      120            // ahead by more than this (from a message): wait for a second message to agree
#define CLK_CAND_WINDOW_S   1800           // ... within this long
#define CLK_CAND_AGREE_S    30             // ... and agreeing this closely
#define CLK_MIN_BASELINE_S  (6UL * 3600UL) // the drift is only learned from fixes at least this far apart
#define CLK_REANCHOR_S      (3UL * 86400UL)
#define CLK_DEADBAND_PPM    80             // a smaller change of rate than this is noise: kept for a longer baseline
#define CLK_MAX_PPM         50000          // 5 %
#define CLK_GUARD_FIRST_S   (6UL * 3600UL)   // relays allowed this long after a check, before any drift is known
#define CLK_GUARD_LEARNED_S (24UL * 3600UL)  // ... and this long once it is

// ---- the correction ----
struct ClockCorr {
  uint32_t ref;   // raw time at the last change of rate or set
  int32_t acc;    // seconds already taken off at ref
  int32_t ppm;    // how fast the raw clock runs (positive: fast, so time is taken off)

  void init() { ref = 0; acc = 0; ppm = 0; }
  static int32_t part(uint32_t elapsed, int32_t ppm) {   // elapsed x ppm / 1e6, rounded down (towards minus infinity)
    int64_t v = (int64_t)elapsed * (int64_t)ppm;
    int64_t q = v / 1000000LL;
    if (v < 0 && v % 1000000LL != 0) q--;
    return (int32_t)q;
  }
  uint32_t apply(uint32_t raw) const {
    if (ref == 0 || raw < ref) return raw;
    return (uint32_t)((int64_t)raw - acc - part(raw - ref, ppm));
  }
  // the rate changes from this raw time on; the corrected time stays continuous
  void setPpm(uint32_t raw, int32_t new_ppm) {
    if (new_ppm > CLK_MAX_PPM) new_ppm = CLK_MAX_PPM;
    if (new_ppm < -CLK_MAX_PPM) new_ppm = -CLK_MAX_PPM;
    if (ref != 0 && raw >= ref) acc += part(raw - ref, ppm);
    ref = raw;
    ppm = new_ppm;
  }
  // the clock was set: the correction starts again from this raw time (corrected == raw at that moment)
  void restart(uint32_t raw) { ref = raw; acc = 0; }
};

// ---- the decisions ----
enum { CLK_NOTHING = 0, CLK_CHECKED = 1, CLK_STEP = 2, CLK_WAIT = 3 };

struct ClockModel {
  uint32_t fix_time;      // our (corrected) time when the clock was last checked against a reference (0 = not since boot)
  uint8_t fix_ntp;        // that reference was the internet
  uint8_t have_est;       // a drift estimate has been learned (or typed in)
  uint32_t anchor_time;   // our time at the fix the drift is measured from (0 = none)
  int32_t anchor_err;     // our error (ours minus true) just after that fix
  uint8_t cand_on;        // a big step back is waiting for a second message
  uint32_t cand_time;
  int32_t cand_err;

  void init() { fix_time = 0; fix_ntp = 0; have_est = 0; anchor_time = 0; anchor_err = 0; cand_on = 0; cand_time = 0; cand_err = 0; }
};

// One reference. now = our time, truth = the true time we believe now (a message: its stamp + 2; the internet: its time).
// is_ntp = the reference is accurate (small tolerance, no confirmation needed). (The firmware never sets it: only phone message
// timestamps are used. It is kept for the tests.) margin = the 'set to' offset below truth
// (a message: 1 s behind what it says; NTP: 0).
// Returns CLK_CHECKED (fine as it is), CLK_STEP (set the clock to *set_to; also *ppm_delta to add to the rate, 0 = none), or CLK_WAIT
// (a big step back is waiting for a second message). *err is our error before any change.
static inline int clkConsider(ClockModel* m, uint32_t now, uint32_t truth, bool is_ntp, uint32_t* set_to, int32_t* ppm_delta, int32_t* err) {
  *ppm_delta = 0;
  *set_to = truth;
  int32_t e = (int32_t)((int64_t)now - (int64_t)truth);   // positive: we are ahead
  *err = e;
  int32_t margin = is_ntp ? 0 : 1;
  int32_t small = is_ntp ? CLK_SMALL_NTP_S : CLK_SMALL_MSG_S;
  bool unset = now < CLK_VALID_AFTER;
  bool step;
  if (unset) {
    step = true;
  } else if (abs(e) <= small) {
    step = false;
  } else if (e < 0) {
    step = true;   // a message from the future cannot be a delayed one: we are behind
  } else if (!is_ntp && e > CLK_BIG_BACK_S) {   // far ahead: or a very late message. A second one must agree.
    if (m->cand_on && now - m->cand_time <= CLK_CAND_WINDOW_S && now >= m->cand_time) {
      int32_t grown = e - m->cand_err;   // (a little drift in between is fine)
      if (abs(grown) <= CLK_CAND_AGREE_S + (int32_t)((now - m->cand_time) / 60)) { step = true; m->cand_on = 0; }
      else { m->cand_time = now; m->cand_err = e; return CLK_WAIT; }
    } else {
      m->cand_on = 1;
      m->cand_time = now;
      m->cand_err = e;
      return CLK_WAIT;
    }
  } else {
    step = true;
  }
  m->cand_on = 0;
  // the drift: how far the error has moved since the fix the baseline starts from (measured before any step)
  if (!unset && m->anchor_time != 0 && now > m->anchor_time) {
    uint32_t dt = now - m->anchor_time;
    if (dt >= CLK_MIN_BASELINE_S) {
      int64_t resid = ((int64_t)(e - m->anchor_err) * 1000000LL) / (int64_t)dt;   // ppm faster than the corrected rate
      if (resid > CLK_MAX_PPM) resid = CLK_MAX_PPM;
      if (resid < -CLK_MAX_PPM) resid = -CLK_MAX_PPM;
      bool noise = llabs(resid) < CLK_DEADBAND_PPM;
      if (!noise) {
        // the delay of a message is uncertain by a few seconds: over this baseline that is +- noise_ppm. A change far above it is
        // believed in full; a smaller one only by half (and a day or more is believed in full).
        int64_t noise_ppm = 5000000LL / (int64_t)dt;
        bool sure = dt >= 86400UL || llabs(resid) > 10 * noise_ppm;
        *ppm_delta = (int32_t)(sure ? resid : resid / 2);
        m->have_est = 1;
      } else if (dt >= CLK_MIN_BASELINE_S * 2) {
        m->have_est = 1;   // a long baseline shows no drift worth correcting: the estimate is "none", and known
      }
      if (!noise || dt >= CLK_REANCHOR_S) { m->anchor_time = 0; }   // start a new baseline after this fix
    }
  }
  if (step) *set_to = (uint32_t)((int64_t)truth - margin);
  uint32_t after = step ? *set_to : now;
  int32_t err_after = step ? -margin : e;
  m->fix_time = after;
  m->fix_ntp = is_ntp ? 1 : 0;
  if (m->anchor_time == 0) { m->anchor_time = after; m->anchor_err = err_after; }
  return step ? CLK_STEP : CLK_CHECKED;
}

// The guard: may the bot send a <...> command now? age_s is set to how long ago the clock was checked (0 if never).
static inline bool clkRelayOk(const ClockModel* m, uint32_t now, uint32_t* age_s) {
  *age_s = 0;
  if (now < CLK_VALID_AFTER || m->fix_time == 0) return false;
  uint32_t age = now >= m->fix_time ? now - m->fix_time : 0;
  *age_s = age;
  return age <= (m->have_est ? CLK_GUARD_LEARNED_S : CLK_GUARD_FIRST_S);
}

// the bot just set its clock for another reason (a '<...>' sync by item 44, 'clock sync' ...): that is a check as well
static inline void clkNoteSet(ClockModel* m, uint32_t now_after) {
  m->fix_time = now_after;
  m->fix_ntp = 0;
  m->anchor_time = 0;   // the drift baseline restarts: the error after a set is not known to better than the delay
  m->cand_on = 0;
}
