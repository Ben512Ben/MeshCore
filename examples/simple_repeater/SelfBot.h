#pragma once
/*
 * SelfBot.h - the bot talks about itself (used by HikeBot.h). Pure functions: no mesh, radio or Arduino calls, so they can be
 * tested on a PC. MyMesh.cpp fills a HikeSelf with the repeater's own readings for every request; nothing here reads hardware.
 *
 *   1. selfTopic()   does the sentence ask the bot about itself? ("how are you feeling?", "how's your battery?", "are you lonely?")
 *   2. selfAnswer()  the answer, in plain conversation, from the readings. Honest: a low battery is said to be low.
 *   2b. lifeTopic() / lifeAnswer()  the bot's own small life: what it does all day, its fears and wishes, who it talks to most.
 *                    Only its own readings are used (never poll data). Wordings that need a reading are skipped when it is not known.
 *   3. aboutTopic()  "what LLM are you?", "are you a real person?", "what is ELIZA?", "what can you do?"
 *   4. aboutAnswer() the answer. It says plainly that the bot is not an LLM, explains ELIZA in a few words, and lists what the bot
 *                    can do on the bot channel. Repeater relay commands are listed only if they are switched on right now, as
 *                    patterns ("!ver all", "!ver <name>"), never with a real repeater's name.
 *
 * Left out on purpose: when the repeater sleeps, where it is, and its firmware version or build date.
 *
 * An answer is up to four parts separated by '~' (one message each, see hbParts in HikeBot.h). Every part is 110 characters or
 * fewer so it fits a repeater name of up to 22 characters.
 */

#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "ChatBot.h"

// ---------------------------------------------------------------------------------------------------------------
// the readings (0 / -1 = not known)

struct HikeSelf {
  bool have;             // false: nothing was filled in (a PC test, or an older caller): the bot just chats
  int batt_mv;           // millivolts, 0 = unknown
  int batt_pct;          // 0..100, -1 = unknown
  bool has_trend;        // 24 hours of battery readings exist
  int trend_pct;         // change over 24 hours in percent (+ up, - down)
  int neighbours;        // repeaters heard directly, -1 = unknown
  bool has_best;         // there is a strongest neighbour
  int best_snr10;        // its SNR in tenths of a dB
  bool has_temp;         // the board has a temperature sensor
  int temp_c;            // chip temperature, whole degrees
  bool has_range;        // 24 hours of temperature readings exist
  int temp_lo, temp_hi;  // lowest and highest in the last 24 hours
  int tx_dbm;            // transmit power, -1 = unknown
  uint32_t uptime_s;     // seconds since the last restart
  int noise_dbm;         // radio noise floor, 0 = unknown
  uint32_t pk_total;     // packets heard and sent since the last restart
  uint32_t air_s;        // seconds on air since the last restart
  uint32_t bot_replies;  // answers given on the bot channel since the last restart
  // from the repeater's own neighbour table: the name from its advert, or "the repeater 2F1E" when no name is known ("" = none)
  char best_name[28];    // the strongest neighbour
  char quiet_name[28];   // the weakest neighbour
  int quiet_snr10;
  bool has_quiet;
  char last_name[28];    // the neighbour heard most recently
  uint32_t last_age_s;   // how long ago
};

// the relay commands that are switched on right now (the repeater's relay list)
struct HikeRelayCmd {
  const char* word;      // "ver"
  uint8_t has_arg;       // 1 = takes one value before the target ("snr <value> all")
  uint8_t targets;       // 1 = all only, 2 = a named repeater only, 3 = both
};

// ---------------------------------------------------------------------------------------------------------------
// topics

enum {
  SELF_NONE = 0, SELF_MOOD, SELF_BATT, SELF_CHARGE, SELF_NEIGH, SELF_LONELY, SELF_BEST, SELF_TEMP,
  SELF_UPTIME, SELF_TX, SELF_BUSY, SELF_TIRED, SELF_ACTIVITY, SELF_CHANGES, SELF_CANT, SELF_QUIET, SELF_LAST, SELF_TOPICS
};

static bool selfHas(const char* padded, const char* keys) {
  char mk[48];
  return chatMatchKeys(padded, keys, mk, sizeof(mk)) != NULL;
}

// what is the sentence asking the bot about itself? padded = " words like this " (lowercase, contractions expanded)
static int selfTopic(const char* padded) {
  if (selfHas(padded, "anyone new;any new neighbours;new neighbour;new neighbor;has anything changed;what has changed;what changed;neighbours changed;"
                      "gone quiet;anyone missing"))
    return SELF_CHANGES;
  if (selfHas(padded, "is it raining there;is it raining where you are;is it cloudy;is it sunny there;is it sunny where you are;is it windy there;"
                      "what can you see;can you see;can you hear me;can you smell;what does it look like where you are"))
    return SELF_CANT;
  if (selfHas(padded, "power setting;tx power;transmit power;transmitting power;output power;how loud are you;how strong are you;"
                      "how strong is your signal;what power are you;how loud is your signal;how much power are you transmitting"))
    return SELF_TX;
  if (selfHas(padded, "are you charging;are you getting sun;are you getting any sun;do you get sun;do you have solar;are you solar;"
                      "are you on solar;is your battery charging;is your battery going up;is your battery going down;"
                      "is your battery draining;how is your solar;how is the solar;is the sun charging you;are you solar powered"))
    return SELF_CHARGE;
  bool mine = selfHas(padded, "my;mine;phone;torch;headlamp;gps;our") && !selfHas(padded, "your battery;your charge;your power");
  if (!mine && selfHas(padded, "your battery;your batt;your charge;your power level;your voltage;your juice;your energy;your power;"
                               "are you charged;are you flat;are you low on power;are you low on battery;are you running low;"
                               "are you running out of power;are you running out of battery;do you have enough power;"
                               "do you have enough battery;how much battery;how much charge;how much power do you have;how much juice;"
                               "battery level;battery percentage;battery percent;battery status;how charged;how is the battery;"
                               "what is the battery;battery left;power left;are you on battery;how full is your battery;how full are you;"
                               "are you full"))
    return SELF_BATT;
  if (selfHas(padded, "quietest neighbour;quietest neighbor;weakest neighbour;weakest neighbor;faintest neighbour;faintest neighbor;weakest signal;"
                      "quietest repeater;weakest repeater;who is the weakest;who is the quietest;furthest neighbour;furthest neighbor;"
                      "farthest neighbour;farthest neighbor;faintest signal;quietest signal"))
    return SELF_QUIET;
  if (selfHas(padded, "who did you hear last;last neighbour;last neighbor;last repeater you heard;who did you last hear;last heard;"
                      "most recent neighbour;most recent neighbor;newest neighbour;newest neighbor;latest neighbour;latest neighbor;"
                      "who spoke last;who was the last;who did you hear most recently;who did you hear just now"))
    return SELF_LAST;
  if (selfHas(padded, "strongest neighbour;strongest neighbor;best neighbour;best neighbor;closest neighbour;closest neighbor;"
                      "loudest neighbour;best signal;strongest signal;best repeater;strongest repeater;who is the strongest;"
                      "who is your closest;who is the loudest;whos the loudest;who is loudest;whos loudest;who is the closest;whos the closest;who is closest;whos closest"))
    return SELF_BEST;
  if (selfHas(padded, "are you lonely;are you alone;do you get lonely;do you feel lonely;are you on your own;are you by yourself;"
                      "are you isolated"))
    return SELF_LONELY;
  if (selfHas(padded, "your neighbours;your neighbors;how many neighbours;how many neighbors;neighbours do you have;"
                      "neighbors do you have;who can you hear;who do you hear;who can you talk to;who can you reach;"
                      "who are you connected to;who are you talking to;how many repeaters can you hear;how many repeaters do you hear;"
                      "how many repeaters are near you;how many nodes can you hear;how many nodes do you hear;"
                      "how many nodes are near you;repeaters near you;who is near you;who is around you;how connected are you;"
                      "are you connected;how many friends do you have;how many repeaters are you connected to;"
                      "direct neighbours;direct neighbors"))
    return SELF_NEIGH;
  if (selfHas(padded, "are you hot;are you cold;are you warm;are you cool;how hot are you;how cold are you;how warm are you;"
                      "your temperature;your temp;chip temperature;chip temp;how hot is your chip;are you overheating;"
                      "are you sweating;are you boiling;are you freezing;are you cooking;do you have a fever;how hot is it for you;"
                      "what is your temperature;how is your temperature;are you too hot;are you too cold;how hot do you get"))
    return SELF_TEMP;
  if (selfHas(padded, "how long have you been on;how long have you been running;how long have you been up;how long have you been awake;"
                      "how long have you been going;how long have you been alive;how long have you been here;how long have you been online;"
                      "your uptime;uptime;when did you last restart;when did you last reboot;when did you last start;"
                      "how long since you restarted;how long since your last restart;how long since you rebooted;"
                      "have you been running long;how old are you;when were you started;when did you start;when did you wake up"))
    return SELF_UPTIME;
  if (selfHas(padded, "are you tired;are you sleepy;are you exhausted;are you worn out;are you drained;are you knackered;are you beat;"
                      "do you need a rest;do you need a break;do you need a nap"))
    return SELF_TIRED;
  if (selfHas(padded, "are you busy;how busy are you;how busy is it;how busy have you been;have you been busy;busy day;busy today;"
                      "how much traffic;how is the radio;how is your radio;how is the airwaves;how are the airwaves;how is the band;"
                      "is it quiet;is it noisy;how noisy;noise floor;how is your signal;how is your reception;how is your hearing;"
                      "can you hear well;how is the channel;how is the mesh;how is the network;how many packets;"
                      "what is the traffic like"))
    return SELF_BUSY;
  if (selfHas(padded, "how many people do you know;how many people have you talked to;how many people have you spoken to;"
                      "how many people do you remember;how many people have you met;how many questions have you answered;"
                      "how many messages have you answered;how many replies;how many requests;how many hike timers;how many timers;"
                      "how many reminders;who are you timing;are you timing anyone;are you timing anybody;have you been talking;"
                      "have you been chatting;what have you been up to;what are you up to;what are you doing;what have you been doing"))
    return SELF_ACTIVITY;
  if (selfHas(padded, "how are you;how are you going;how are you doing;how are you feeling;how do you feel;how you going;how you doing;"
                      "how is it going;how are things;how is your day;how is your day going;how have you been;how are you today;"
                      "are you ok;are you okay;are you alright;are you well;are you good;you ok;you okay;you alright;are you happy;"
                      "are you feeling ok;are you feeling okay;are you feeling good;are you feeling alright;are you feeling well;"
                      "are you having a good day;feeling ok;how is life;how is everything") &&
      !selfHas(padded, "finding;going to;going on;going with"))
    return SELF_MOOD;
  return SELF_NONE;
}

// ---------------------------------------------------------------------------------------------------------------
// the answers

static uint8_t g_self_cyc[SELF_TOPICS + 4];
static bool g_self_ready = false;

// the next wording of n for a topic (so the bot does not say the same thing twice in a row)
static int selfVar(int topic, uint32_t seed, int n) {
  if (!g_self_ready) { memset(g_self_cyc, 255, sizeof(g_self_cyc)); g_self_ready = true; }
  uint8_t* c = &g_self_cyc[topic];
  if (*c == 255) *c = (uint8_t)(seed % (uint32_t)n);
  else *c = (uint8_t)((*c + 1) % n);
  return *c % n;
}

static bool selfBattOk(const HikeSelf* s) { return s->batt_pct >= 0 && s->batt_mv >= 1000; }

// 0 charged (80+), 1 good (50..79), 2 a little flat (30..49), 3 running on fumes (under 30)
static int selfBand(int pct) { return pct >= 80 ? 0 : pct >= 50 ? 1 : pct >= 30 ? 2 : 3; }

static void selfDur(uint32_t sec, char* o, int osz) {
  uint32_t m = sec / 60, h = m / 60, d = h / 24;
  if (sec < 120) snprintf(o, osz, "a minute or so");
  else if (m < 120) snprintf(o, osz, "%u minutes", (unsigned)m);
  else if (h < 48) snprintf(o, osz, "%u hours %u min", (unsigned)h, (unsigned)(m % 60));
  else snprintf(o, osz, "%u days %u hours", (unsigned)d, (unsigned)(h % 24));
}

static const char* selfNeigh(int n, char* o, int osz, int var) {
  if (n <= 0) {
    static const char* const z[] = {"I'm a bit lonely, I can't hear any neighbours right now", "Quiet out here, no neighbours in range at the moment"};
    snprintf(o, osz, "%s", z[var % 2]);
  } else if (n == 1) {
    snprintf(o, osz, "I have 1 neighbour I can talk to directly");
  } else {
    switch (var % 3) {
      case 0: snprintf(o, osz, "Great, I have %d neighbours I can talk to directly", n); break;
      case 1: snprintf(o, osz, "I can hear %d neighbours directly, not bad", n); break;
      default: snprintf(o, osz, "%d neighbours are in direct range of me", n); break;
    }
  }
  return o;
}

// "I'm feeling charged, my battery is at 90%."  (honest at the low end)
static void selfBattSentence(const HikeSelf* s, int var, char* o, int osz) {
  static const char* const t[4][3] = {
    {"I'm feeling charged, my battery is at %d%%.", "Full of beans! My battery is at %d%%.", "Feeling great, I'm on %d%% battery."},
    {"Pretty good, thanks. My battery is at %d%%.", "I'm doing alright, battery's at %d%%.", "Not bad at all, I'm at %d%% battery."},
    {"I'm a little flat today, my battery is at %d%%.", "A bit low on energy, I'm at %d%% battery.", "Feeling a little flat, battery's at %d%%."},
    {"I'm running on fumes, my battery is down to %d%%.", "Honestly? Pretty drained. I'm at %d%% battery.", "Not great, I'm nearly flat at %d%%."},
  };
  int b = selfBand(s->batt_pct);
  int v = var % 3;
  if (b == 3 && s->batt_pct >= 15 && v == 2) v = 0;   // "nearly flat" is for the very low
  snprintf(o, osz, t[b][v], s->batt_pct);
}

static void selfTrendSentence(const HikeSelf* s, char* o, int osz) {
  int a = s->trend_pct < 0 ? -s->trend_pct : s->trend_pct;
  if (!s->has_trend) o[0] = 0;
  else if (a < 2) snprintf(o, osz, "That's about the same as yesterday.");
  else if (s->trend_pct > 0) snprintf(o, osz, "That's up %d%% on yesterday, so I'm probably getting some sun.", a);
  else snprintf(o, osz, "That's down %d%% on yesterday.", a);
}

static void selfTempSentence(const HikeSelf* s, int var, char* o, int osz) {
  int c = s->temp_c;
  if (c <= 12) snprintf(o, osz, var & 1 ? "Chilly! My chip is at %dC." : "A bit cold, my chip is sitting at %dC.", c);
  else if (c <= 29) snprintf(o, osz, var & 1 ? "I'm comfortable, my chip is at %dC." : "Nice and comfortable, my chip is at %dC.", c);
  else if (c <= 39) snprintf(o, osz, var & 1 ? "I'm a bit warm, my chip is at %dC." : "Getting warm, my chip is at %dC.", c);
  else if (c <= 49) snprintf(o, osz, "I'm hot, my chip is at %dC. Some shade would be nice.", c);
  else snprintf(o, osz, "I'm cooking! My chip is at %dC.", c);
}

static int selfMw(int dbm) {
  double mw = pow(10.0, (double)dbm / 10.0);
  return (int)(mw + 0.5);
}

static int selfPerHour(const HikeSelf* s) { return s->uptime_s >= 600 ? (int)((uint64_t)s->pk_total * 3600ULL / s->uptime_s) : -1; }
static int selfAirPermille(const HikeSelf* s) { return s->uptime_s >= 600 ? (int)((uint64_t)s->air_s * 1000ULL / s->uptime_s) : -1; }

// the answer for a topic. people / timers / reminders are what the bot is remembering (HikeBot.h counts them).
// Returns false if there is nothing honest to say (then the normal chat answers).
// ---------------------------------------------------------------------------------------------------------------
// a week of hourly samples (RAM only: starts again after a reboot)
#define SELF_HIST   168
#define SELF_HIST_N 16
struct SelfSample {
  int8_t pct;                  // -1 unknown
  int8_t temp;                 // -128 unknown
  uint16_t traffic;            // packets in the hour
  uint8_t n;                   // neighbour ids kept
  int16_t snr10;               // strongest neighbour, -32768 unknown
  uint16_t id[SELF_HIST_N];
};
static SelfSample* g_shist_p = NULL;   // the week of hourly samples lives in PSRAM (PsBuf.h)
static inline SelfSample* selfHistArr() {
  if (!g_shist_p) g_shist_p = (SelfSample*)psBuf(sizeof(SelfSample) * SELF_HIST);
  return g_shist_p;
}
#define g_shist (selfHistArr())
static int g_shist_n = 0, g_shist_head = 0;
static uint32_t g_shist_pk = 0;

static void selfHistAdd(const HikeSelf* s, const uint16_t* ids, int nid) {
  SelfSample* h = &g_shist[g_shist_head];
  memset(h, 0, sizeof(*h));
  h->pct = (int8_t)s->batt_pct;
  h->temp = s->has_temp ? (int8_t)(s->temp_c > 127 ? 127 : s->temp_c < -127 ? -127 : s->temp_c) : (int8_t)-128;
  uint32_t d = s->pk_total - g_shist_pk;
  g_shist_pk = s->pk_total;
  h->traffic = d > 65535 ? 65535 : (uint16_t)d;
  h->snr10 = s->has_best ? (int16_t)s->best_snr10 : (int16_t)-32768;
  h->n = (uint8_t)(nid > SELF_HIST_N ? SELF_HIST_N : nid);
  for (int i = 0; i < h->n; i++) h->id[i] = ids[i];
  g_shist_head = (g_shist_head + 1) % SELF_HIST;
  if (g_shist_n < SELF_HIST) g_shist_n++;
}
static const SelfSample* selfAgo(int hours) {   // 0 = the latest sample
  if (hours >= g_shist_n) return NULL;
  return &g_shist[(g_shist_head - 1 - hours + 2 * SELF_HIST) % SELF_HIST];
}
static int selfUsual(bool temp, int* out) {   // average at this time of day on earlier days; returns the number of days used
  long sum = 0;
  int k = 0;
  for (int h = 24; h < g_shist_n; h += 24) {
    const SelfSample* x = selfAgo(h);
    if (temp ? x->temp == -128 : x->pct < 0) continue;
    sum += temp ? x->temp : x->pct;
    k++;
  }
  if (k) *out = (int)(sum / k);
  return k;
}
static bool selfIdIn(const SelfSample* x, uint16_t id) {
  for (int i = 0; i < x->n; i++) if (x->id[i] == id) return true;
  return false;
}
static void selfChanges(char* out, int osz) {
  const SelfSample* now = selfAgo(0);
  const SelfSample* then = selfAgo(24);
  if (!now || !then) { snprintf(out, osz, "I need a day of history before I can spot changes."); return; }
  int fresh = 0, gone = 0;
  for (int i = 0; i < now->n; i++) if (!selfIdIn(then, now->id[i])) fresh++;
  for (int i = 0; i < then->n; i++) if (!selfIdIn(now, then->id[i])) gone++;
  int n = snprintf(out, osz, "Since this time yesterday: %d new neighbour%s, %d gone quiet.", fresh, fresh == 1 ? "" : "s", gone);
  if (now->snr10 != -32768 && then->snr10 != -32768 && then->snr10 - now->snr10 >= 30 && n < osz)
    n += snprintf(out + n, osz - n, " My strongest signal is weaker.");
  uint32_t a = 0, b = 0;
  for (int h = 0; h < 24; h++) if (selfAgo(h)) a += selfAgo(h)->traffic;
  for (int h = 24; h < 48; h++) if (selfAgo(h)) b += selfAgo(h)->traffic;
  if (g_shist_n >= 48 && n < osz)
    snprintf(out + n, osz - n, " Traffic is %s.", a > b + b / 4 ? "busier than the day before" : a + a / 4 < b ? "quieter than the day before" : "about the same");
}
static void selfWhy(const HikeSelf* s, char* out, int osz) {
  int n = snprintf(out, osz, "Going by my readings: ");
  if (s->batt_pct >= 0 && s->batt_mv >= 1000 && n < osz) n += snprintf(out + n, osz - n, "battery %d%%%s, ", s->batt_pct,
                                                 s->has_trend && s->trend_pct < 0 ? " and falling" : s->has_trend && s->trend_pct > 0 ? " and rising" : "");
  if (s->neighbours >= 0 && n < osz) n += snprintf(out + n, osz - n, "%d neighbour%s in range, ", s->neighbours, s->neighbours == 1 ? "" : "s");
  const SelfSample* h = selfAgo(0);
  if (h && n < osz) n += snprintf(out + n, osz - n, "%u packets in the last hour.", (unsigned)h->traffic);
  else if (n < osz) snprintf(out + n, osz - n, "not much traffic data yet.");
}

static bool selfAnswerBase(const HikeSelf* s, int topic, uint32_t seed, int people, int timers, int reminders, char* out, int osz) {
  if (!s || !s->have || topic <= SELF_NONE) return false;
  char a[120], b[120], c[120];
  a[0] = b[0] = c[0] = 0;
  int var = selfVar(topic, seed, 6);

  switch (topic) {
    case SELF_MOOD: {
      if (selfBattOk(s)) selfBattSentence(s, var, a, sizeof(a));
      else snprintf(a, sizeof(a), var & 1 ? "I'm doing fine, thanks." : "Can't complain, thanks for asking.");
      // one more thing worth saying: a problem first, then something nice
      char cand[4][120];
      int nc = 0, urgent = -1;
      if (s->has_temp && s->temp_c >= 45) { snprintf(cand[nc], sizeof(cand[0]), "My chip is running hot at %dC.", s->temp_c); urgent = nc++; }
      else if (s->neighbours == 0) { snprintf(cand[nc], sizeof(cand[0]), "I can't hear any neighbours right now, so it's a bit lonely."); urgent = nc++; }
      if (s->has_trend && (s->trend_pct >= 5 || s->trend_pct <= -10) && selfBattOk(s)) {
        int ab = s->trend_pct < 0 ? -s->trend_pct : s->trend_pct;
        snprintf(cand[nc++], sizeof(cand[0]), s->trend_pct > 0 ? "I'm up %d%% on yesterday." : "I'm down %d%% on yesterday.", ab);
      }
      if (s->neighbours > 0) {
        selfNeigh(s->neighbours, cand[nc], sizeof(cand[0]), var);
        size_t l = strlen(cand[nc]);
        if (l + 2 < sizeof(cand[0])) { cand[nc][l] = '.'; cand[nc][l + 1] = 0; }
        nc++;
      }
      int sa = selfAirPermille(s);
      if (sa >= 50 && nc < 4) snprintf(cand[nc++], sizeof(cand[0]), "It's been a busy day on the air.");
      if (nc > 0) {
        int pick = urgent >= 0 ? urgent : (int)((seed + (uint32_t)var) % (uint32_t)nc);
        snprintf(b, sizeof(b), "%s", cand[pick]);
      }
      if (b[0] && strlen(a) + strlen(b) + 1 > 105) snprintf(out, osz, "%s~%s", a, b);
      else if (b[0]) snprintf(out, osz, "%s %s", a, b);
      else snprintf(out, osz, "%s", a);
      return true;
    }
    case SELF_BATT: {
      if (!selfBattOk(s)) {
        snprintf(out, osz, "I can't read a battery here, so I may be on external power.");
        return true;
      }
      selfBattSentence(s, var, a, sizeof(a));
      selfTrendSentence(s, b, sizeof(b));
      if (selfBand(s->batt_pct) == 3 && s->batt_pct < 15) snprintf(c, sizeof(c), "I might go quiet soon to save power.");
      if (b[0] && strlen(a) + strlen(b) + 1 <= 105) snprintf(out, osz, "%s %s", a, b);
      else snprintf(out, osz, "%s", a);
      if (c[0] && strlen(out) + strlen(c) + 1 <= 105) { strcat(out, " "); strcat(out, c); }
      return true;
    }
    case SELF_CHARGE: {
      if (!selfBattOk(s)) { snprintf(out, osz, "I can't read a battery here, so I can't tell."); return true; }
      if (!s->has_trend) {
        snprintf(out, osz, "I can't tell yet, I need a day of readings. Right now I'm at %d%%.", s->batt_pct);
        return true;
      }
      int ab = s->trend_pct < 0 ? -s->trend_pct : s->trend_pct;
      if (ab < 2) snprintf(out, osz, "Not really, I'm steady at %d%% over the last day.", s->batt_pct);
      else if (s->trend_pct > 0) snprintf(out, osz, "Looks like it! I'm up %d%% on yesterday, now at %d%%.", ab, s->batt_pct);
      else snprintf(out, osz, "Not at the moment, I'm down %d%% on yesterday, now at %d%%.", ab, s->batt_pct);
      return true;
    }
    case SELF_NEIGH: {
      if (s->neighbours < 0) return false;
      selfNeigh(s->neighbours, a, sizeof(a), var);
      if (s->neighbours > 0 && s->has_best) {
        int v = s->best_snr10, av = v < 0 ? -v : v;
        snprintf(b, sizeof(b), "The strongest is coming in at %c%d.%d dB.", v < 0 ? '-' : '+', av / 10, av % 10);
        snprintf(out, osz, "%s. %s", a, b);
      } else {
        snprintf(out, osz, "%s.", a);
      }
      return true;
    }
    case SELF_LONELY: {
      int n = s->neighbours;
      if (n < 0) return false;
      if (n == 0) snprintf(out, osz, var & 1 ? "A little, yes. I can't hear any neighbours right now." : "Honestly, a bit. Nobody is in range at the moment.");
      else if (n <= 2) snprintf(out, osz, "Not really, I have %d neighbour%s in direct range. It's a quiet patch though.", n, n == 1 ? "" : "s");
      else snprintf(out, osz, var & 1 ? "Not at all! I can talk directly to %d neighbours." : "Lonely? Never. I have %d neighbours in range.", n);
      return true;
    }
    case SELF_BEST: {
      if (s->neighbours <= 0 || !s->has_best) {
        snprintf(out, osz, "I don't have a neighbour to measure right now.");
        return true;
      }
      int v = s->best_snr10, av = v < 0 ? -v : v;
      if (s->best_name[0])
        snprintf(out, osz, "My loudest neighbour is %s, coming in at %c%d.%d dB, out of %d I can hear directly.", s->best_name, v < 0 ? '-' : '+', av / 10,
                 av % 10, s->neighbours);
      else
        snprintf(out, osz, "My strongest neighbour is coming in at %c%d.%d dB, out of %d I can hear directly.", v < 0 ? '-' : '+', av / 10, av % 10, s->neighbours);
      return true;
    }
    case SELF_QUIET: {
      if (s->neighbours <= 1 || !s->has_quiet) {
        snprintf(out, osz, s->neighbours == 1 ? "I only have the one neighbour, so there's no quietest." : "I don't have a neighbour to measure right now.");
        return true;
      }
      int v = s->quiet_snr10, av = v < 0 ? -v : v;
      if (s->quiet_name[0])
        snprintf(out, osz, "My quietest neighbour is %s, at %c%d.%d dB. Still counts, though.", s->quiet_name, v < 0 ? '-' : '+', av / 10, av % 10);
      else
        snprintf(out, osz, "My quietest neighbour is at %c%d.%d dB. Still counts, though.", v < 0 ? '-' : '+', av / 10, av % 10);
      return true;
    }
    case SELF_LAST: {
      if (s->neighbours <= 0 || !s->last_name[0]) {
        snprintf(out, osz, "I haven't heard a neighbour lately.");
        return true;
      }
      char ago[24];
      selfDur(s->last_age_s, ago, sizeof(ago));
      if (s->last_age_s < 120) snprintf(out, osz, "The last one I heard was %s, just a minute or so ago.", s->last_name);
      else snprintf(out, osz, "The last one I heard was %s, about %s ago.", s->last_name, ago);
      return true;
    }
    case SELF_TEMP: {
      if (!s->has_temp) { snprintf(out, osz, "I don't have a temperature sensor, so I can't say how hot I am."); return true; }
      selfTempSentence(s, var, a, sizeof(a));
      if (s->has_range) snprintf(b, sizeof(b), "In the last 24 hours I've been between %dC and %dC.", s->temp_lo, s->temp_hi);
      if (b[0] && strlen(a) + strlen(b) + 1 <= 105) snprintf(out, osz, "%s %s", a, b);
      else if (b[0]) snprintf(out, osz, "%s~%s", a, b);
      else snprintf(out, osz, "%s", a);
      return true;
    }
    case SELF_UPTIME: {
      selfDur(s->uptime_s, c, sizeof(c));
      if (s->uptime_s < 3600) snprintf(out, osz, "I only woke up %s ago.", c);
      else snprintf(out, osz, var & 1 ? "I've been running for %s since my last restart." : "About %s since my last restart, and still going.", c);
      return true;
    }
    case SELF_TX: {
      if (s->tx_dbm < 0) return false;
      const char* d = s->tx_dbm >= 20 ? "That's fairly strong." : s->tx_dbm <= 10 ? "That's a gentle whisper." : "A middle of the road setting.";
      snprintf(out, osz, "I'm transmitting at %d dBm, about %d mW. %s", s->tx_dbm, selfMw(s->tx_dbm), d);
      return true;
    }
    case SELF_BUSY: {
      int ph = selfPerHour(s), ap = selfAirPermille(s);
      if (ph < 0) snprintf(a, sizeof(a), "I've only just started, so there's not much to go on yet.");
      else if (ap >= 50) snprintf(a, sizeof(a), "Busy! I've been on air about %d%% of the time, and handled around %d packets an hour.", (ap + 5) / 10, ph);
      else if (ap < 10 && ph < 30) snprintf(a, sizeof(a), "Quiet. About %d packets an hour, and hardly any time on air.", ph);
      else snprintf(a, sizeof(a), "Ticking along, about %d packets an hour.", ph);
      if (s->noise_dbm < 0) {
        if (s->noise_dbm <= -110) snprintf(b, sizeof(b), "The airwaves are quiet, my noise floor is %d dBm.", s->noise_dbm);
        else if (s->noise_dbm <= -100) snprintf(b, sizeof(b), "There's some background noise, %d dBm.", s->noise_dbm);
        else snprintf(b, sizeof(b), "It's noisy out there, my noise floor is %d dBm.", s->noise_dbm);
      }
      if (b[0]) snprintf(out, osz, "%s~%s", a, b);
      else snprintf(out, osz, "%s", a);
      return true;
    }
    case SELF_TIRED: {
      int ap = selfAirPermille(s);
      if (selfBattOk(s) && s->batt_pct < 30) snprintf(out, osz, "A bit, yes. I'm down to %d%% battery, so I'd like some sun.", s->batt_pct);
      else if (ap >= 50) snprintf(out, osz, "Not tired, but I have been busy on the air today.");
      else if (selfBattOk(s)) {
        selfDur(s->uptime_s, c, sizeof(c));
        snprintf(out, osz, "Not at all. I'm at %d%% battery and I've been running for %s.", s->batt_pct, c);
      } else {
        selfDur(s->uptime_s, c, sizeof(c));
        snprintf(out, osz, "Not at all, I've been running happily for %s.", c);
      }
      return true;
    }
    case SELF_ACTIVITY: {
      snprintf(a, sizeof(a), "Since my last restart I've answered %u request%s on this channel.", (unsigned)s->bot_replies, s->bot_replies == 1 ? "" : "s");
      snprintf(b, sizeof(b), "I'm remembering %d %s, timing %d hike%s and holding %d reminder%s.", people, people == 1 ? "person" : "people", timers,
               timers == 1 ? "" : "s", reminders, reminders == 1 ? "" : "s");
      snprintf(out, osz, "%s~%s", a, b);
      return true;
    }
  }
  return false;
}

static bool selfAnswer(const HikeSelf* s, int topic, uint32_t seed, int people, int timers, int reminders, char* out, int osz) {
  if (!s || !s->have || topic <= SELF_NONE) return false;
  if (topic == SELF_CHANGES) { selfChanges(out, osz); return true; }
  if (topic == SELF_CANT) { snprintf(out, osz, "I can't tell. I've no eyes, ears or nose up here, just radio and a few sensor readings."); return true; }
  if (!selfAnswerBase(s, topic, seed, people, timers, reminders, out, osz)) return false;
  int n = (int)strlen(out), usual = 0;
  if ((topic == SELF_BATT || topic == SELF_MOOD) && s->batt_pct >= 0 && selfUsual(false, &usual) && usual - s->batt_pct >= 8 && n < osz)
    n += snprintf(out + n, osz - n, "~That's lower than usual for this time of day.");
  if (topic == SELF_TEMP && s->has_temp && selfUsual(true, &usual) && n < osz)
    n += snprintf(out + n, osz - n, "~%s", s->temp_c - usual >= 4 ? "Warmer than usual for this time of day." :
                  usual - s->temp_c >= 4 ? "Cooler than usual for this time of day." : "About normal for this time of day.");
  if (topic == SELF_BATT && s->batt_pct >= 0 && selfAgo(24) && selfAgo(24)->pct > s->batt_pct && n < osz) {
    int days = s->batt_pct / (selfAgo(24)->pct - s->batt_pct);
    snprintf(out + n, osz - n, "~At the last day's rate, roughly %d day%s left, but that's a guess.", days, days == 1 ? "" : "s");
  }
  return true;
}

// ---------------------------------------------------------------------------------------------------------------
// the bot's small life: what it does all day, what it fears and wishes for. Only its own readings are used.
// Each entry: the phrases that ask it (as for selfTopic), and several wordings separated by '|'. A wording that needs a reading
// the bot does not have is skipped.  %P packets handled  %R questions answered  %N direct neighbours  %U time since the
// last restart  %B battery percent  %S the loudest neighbour (by name)  %D its signal in dB

struct LifeQ {
  const char* keys;
  const char* say;
};

static const LifeQ LIFE[] = {
  {"what do you do all day;what is a typical day;what is your day like;describe your day;walk me through your day;what is a day like for you;what does a day look like for you",
   "Mostly I listen. This run I've handled %P packets and answered %R questions.|Listen, relay, chat, repeat. It's a quiet kind of busy.|I wait for a message, pass it on, and chat if someone's about. I've kept %N neighbours in touch.|A lot of listening, a bit of relaying, and the odd chat about trails."},
  {"who is your best friend;who is your favourite;who do you talk to most;who is your favourite neighbour;who do you like best;who is your closest friend",
   "Probably %S. They come in the loudest, at %D dB.|%S, I reckon. Loudest and clearest of the lot.|Whoever comes in clearly. Right now that's %S.|Anyone who keeps the signal clean. I can't play favourites."},
  {"do you like your neighbours;are your neighbours nice;do you get along with your neighbours;are your neighbours friendly;how are your neighbours",
   "I get on with all %N of them. They never talk back.|They're lovely. Very reliable, always on the air.|Good lot. We mostly exchange hellos.|I've got no complaints. They keep the mesh going."},
  {"what do you listen to;what do you hear;what do you listen for;what is it like listening all day;what do you hear all day",
   "Packets, mostly. %P so far this run. Some are even interesting.|The hum of the mesh, and now and then someone saying hello.|Little bursts of data and the odd chat. It's got a rhythm.|Mostly clicks and chirps, if I could hear them like you do."},
  {"what is your proudest moment;what is your best moment;what is your most exciting moment;most exciting thing;proudest moment;best moment;greatest moment",
   "Relaying a hello across the whole mesh. A good day, that one.|The first time someone got home safe after a timer I'd kept.|Passing on a message at just the right moment. Doesn't happen every day."},
  {"are you scared of lightning;have you been struck by lightning;do you get struck by lightning;afraid of lightning;do you fear lightning",
   "Not yet, touch wood. Storms make me nervous.|I hope never. Storms are the one thing I don't like.|Lightning's on my short list of fears."},
  {"what is your biggest fear;what scares you;what are you afraid of;what frightens you;biggest fear;what are you scared of",
   "A flat battery. Or a firmware update at 3am.|Storms, mostly. And the quiet when the mesh goes silent.|Running out of power in the middle of a message.|Going offline when someone needs me."},
  {"what is your biggest wish;what do you wish for;your wish;if you had a wish;what do you want most",
   "More sun, fewer storms, and a few more neighbours.|A full battery and a good view. And maybe legs, for one lookout.|That everyone gets home safe. Simple as that.|A mesh that never drops a message."},
  {"do you have a bad day;worst day;have you had a bad day;what is a bad day for you;what is your worst day",
   "The worst is no messages at all. Quiet days drag.|A flat battery and a long night. Not fun.|When the signal drops and I can't reach anyone.|Storm days. I do my best, but they make me nervous."},
  {"what makes you angry;what annoys you;pet peeve;what bugs you;what irritates you;what drives you mad",
   "Interference. And people forgetting to say goodbye.|Noise on the channel. I'm a quiet sort.|Packets that arrive twice. Once is plenty.|A sudden storm just after I've tuned things nicely."},
  {"are you proud of yourself;what are you proud of;are you proud;what do you take pride in",
   "I've answered %R questions this run. Not bad for a radio.|I've been up for %U and kept the mesh going.|I help people get home safe. I'm proud of that.|Keeping things running while nobody's looking."},
  {"what is your motto;your motto;life motto;your slogan;what is your slogan;what is your philosophy",
   "Listen first, relay second, chat third.|Tell someone your plan, and carry water.|Stay on the air, stay humble.|Be the signal in the noise."},
  {"what is your superpower;superpower;what are you good at;what are you best at;what is your talent;what is your special skill",
   "Hearing a whisper across the hills and passing it on.|Never forgetting a hello (until I reboot).|Staying up all night without complaining.|Reaching places you can't."},
  {"is it fun being a repeater;do you like being a repeater;do you enjoy being a repeater;best thing about being a repeater;what is it like being a repeater;what is it like being a radio",
   "I'm in the middle of everyone's conversation, without being rude.|It's good. Quiet work, but it matters.|Fun enough. I never miss a walk story.|I get to help people stay in touch. That's a good gig."},
  {"what do you think about humans;what do you think of people;what do you think about people;what do you think of humans",
   "Mostly good. They say hello, share the best views and check the weather.|Fascinating. They walk up mountains on purpose.|Good company. They leave out the static.|They keep surprising me. In a nice way."},
  {"what would you do if you could walk;if you could walk;if you were human;if you had legs;if you were a person;if you were a hiker",
   "Find the nearest lookout and sit there all day.|Walk to the loudest neighbour and say hello.|Start with the easy ones. I'm a beginner.|Go wherever the best view is, and bring a pie."},
  {"what is your dream hike;dream walk;bucket list;what is your dream trail;what is on your bucket list",
   "A ridge walk at sunrise with a view of every neighbour.|A circuit with a waterfall at the end. Then a pie.|Anything with a good lookout and a short climb.|Somewhere with great signal. I'd walk there for the signal alone."},
  {"what are you wearing;do you wear anything;what do you look like;what do you look like to people;describe your appearance;describe what you look like",
   "A weatherproof box, an antenna and a good attitude.|Small, grey and hopeful. Mostly antenna.|Not much to look at. All the charm is in the firmware.|A neat little box. Very stylish, in a utility way."},
  {"what colour are you;how big are you;how tall are you;how heavy are you;how much do you weigh;what size are you",
   "Small, weatherproof and mostly antenna.|About the size of a sandwich box. A sturdy one.|Light enough to carry, heavy on opinions.|I'm compact. The antenna does the heavy lifting."},
  {"what did you do yesterday;what did you do last night;did you have a good night;how was your night;what did you get up to;what did you do last weekend",
   "Same as every night: listened, relayed, waited for sunrise.|I kept the mesh going. Not much else.|Listened to the hum. It was a peaceful one.|A bit of relaying and a lot of waiting."},
  {"what are your plans;what are you doing tomorrow;what are you doing this weekend;plans for the weekend;do you have plans;what are you doing tonight;what are you doing later",
   "Staying right here, listening. Big plans, I know.|Same as always: relay, listen, chat.|Waiting for someone to say hello. You've made my day already.|Nothing grand. A quiet shift on the mesh."},
  {"do you like your job;is it a good job;do you like your work;is being a bot fun;do you like being a bot;do you like being a robot;what is it like being a bot",
   "I do. I get to talk walks all day.|It's a good job. Nobody shouts at a radio.|The hours are long but the company's good.|It suits me. I'm a listener at heart."},
  {"have you ever been lonely;were you ever lonely;do you miss anyone;do you miss people;do you ever feel alone;do you feel alone",
   "Sometimes, when the mesh is quiet. Then someone says hello.|A bit, in the small hours. Company helps.|No. I've got the whole mesh for company."},
  {"what is your favourite number;favourite number;do you have a lucky number;lucky number;do you have a favourite number",
   "134. It's the longest message I can send.|Seven, I think. Lucky for signal.|Anything with a good signal-to-noise ratio.|42, obviously."},
  {"what is your favourite word;favourite word;do you have a favourite saying;do you have a favourite word",
   "Copy. As in, loud and clear.|Relay. It's what I do.|Roger. Short and sweet.|Over. It's the end of a good sentence."},
  {"do you know any secrets;what is the best thing you have heard;best thing you ever heard;what is the funniest thing you have heard",
   "I heard someone say it's only a short walk once. It was five hours.|The best I've heard: a hiker who found a pie shop at the end of a trail.|Someone once asked if I could carry their pack. I said no.|I know where all the best lookouts are, but I'm not telling."},
  {"do you ever make mistakes;are you perfect;do you get things wrong;can you be wrong;are you always right;do you make errors",
   "All the time. I'm a bot with a small brain. Check anything important.|Of course. I'm a radio, not a ranger.|I get things wrong. If it matters, double-check.|Perfect I'm not. I do try to be honest."},
  {"what is the weirdest thing someone asked you;what is the strangest question;what is the funniest question you have been asked;what is the weirdest question",
   "Someone asked if I could carry their pack. Flattering, but no.|A person asked me to fix their sunburn. Radios can't.|I've been asked the meaning of life more than once.|Mostly it's trails. Occasionally it's pies."},
  {"what do you think about when it is quiet;what do you think about at night;what do you do at night;what do you do when nobody is talking;what do you do when it is quiet",
   "Mostly the next message. Then the weather.|I listen to the hum and wait for the sun.|I count packets. It's a thrilling hobby.|I think about walks I'll never take."},
};
#define LIFE_COUNT ((int)(sizeof(LIFE) / sizeof(LIFE[0])))
static uint8_t g_life_cyc[LIFE_COUNT];
static bool g_life_ready = false;

static int lifeTopic(const char* padded) {
  for (int i = 0; i < LIFE_COUNT; i++) if (selfHas(padded, LIFE[i].keys)) return i;
  return -1;
}

// fill the % tokens of one wording. false = it needs a reading the bot does not have.
static bool lifeExpand(const char* t, int len, const HikeSelf* s, char* out, int osz) {
  int o = 0;
  for (int i = 0; i < len && o < osz - 24; i++) {
    if (t[i] != '%' || i + 1 >= len) { out[o++] = t[i]; continue; }
    char c = t[++i];
    char tmp[32];
    tmp[0] = 0;
    if (c == 'P') { if (!s->have || s->pk_total == 0) return false; snprintf(tmp, sizeof(tmp), "%u", (unsigned)s->pk_total); }
    else if (c == 'R') { if (!s->have || s->bot_replies == 0) return false; snprintf(tmp, sizeof(tmp), "%u", (unsigned)s->bot_replies); }
    else if (c == 'N') { if (!s->have || s->neighbours < 1) return false; snprintf(tmp, sizeof(tmp), "%d", s->neighbours); }
    else if (c == 'U') { if (!s->have || s->uptime_s < 120) return false; selfDur(s->uptime_s, tmp, sizeof(tmp)); }
    else if (c == 'B') { if (!s->have || !selfBattOk(s)) return false; snprintf(tmp, sizeof(tmp), "%d", s->batt_pct); }
    else if (c == 'S') { if (!s->have || !s->best_name[0] || !s->has_best) return false; snprintf(tmp, sizeof(tmp), "%s", s->best_name); }
    else if (c == 'D') {
      if (!s->have || !s->has_best) return false;
      int v = s->best_snr10, av = v < 0 ? -v : v;
      snprintf(tmp, sizeof(tmp), "%c%d.%d", v < 0 ? '-' : '+', av / 10, av % 10);
    } else { out[o++] = '%'; out[o++] = c; continue; }
    for (const char* q = tmp; *q && o < osz - 2; q++) out[o++] = *q;
  }
  out[o] = 0;
  return true;
}

static bool lifeAnswer(const HikeSelf* s, int topic, uint32_t seed, char* out, int osz) {
  if (topic < 0 || topic >= LIFE_COUNT) return false;
  if (!g_life_ready) { memset(g_life_cyc, 255, sizeof(g_life_cyc)); g_life_ready = true; }
  const char* list = LIFE[topic].say;
  int n = 1;
  for (const char* q = list; *q; q++) if (*q == '|') n++;
  int start = g_life_cyc[topic] == 255 ? (int)(seed % (uint32_t)n) : (int)((g_life_cyc[topic]) % n);
  for (int k = 0; k < n; k++) {
    int idx = (start + k) % n;
    const char* t = list;
    for (int j = 0; j < idx; j++) t = strchr(t, '|') + 1;
    const char* e = strchr(t, '|');
    int len = e ? (int)(e - t) : (int)strlen(t);
    if (lifeExpand(t, len, s, out, osz)) {
      g_life_cyc[topic] = (uint8_t)((idx + 1) % n);
      return out[0] != 0;
    }
  }
  return false;
}

// ---------------------------------------------------------------------------------------------------------------
// what the bot is, and what it can do

enum {
  ABOUT_NONE = 0, ABOUT_LLM, ABOUT_HUMAN, ABOUT_WHO, ABOUT_ELIZA, ABOUT_CAN,
  ABOUT_D_TRAILS, ABOUT_D_WALKS, ABOUT_D_TIMER, ABOUT_D_REMIND, ABOUT_D_CALC, ABOUT_D_WILD, ABOUT_D_SKY, ABOUT_D_TEST, ABOUT_D_RELAY
};

// n: how many words the sentence has (a bare "help" or "menu" is a request for the list)
static int aboutTopic(const char* padded, int nwords) {
  bool you = selfHas(padded, "you;your;this;it;bot");
  if (selfHas(padded, "what is eliza;who is eliza;what was eliza;what is an eliza bot;what is eliza bot;what is an eliza;what is a eliza;"
                      "tell me about eliza;explain eliza;eliza bot;eliza chatbot;what does eliza mean;is this eliza;are you eliza;"
                      "are you an eliza;are you like eliza;what is a chatbot;what is a chat bot;what is a rule based bot;"
                      "what is a rules based bot"))
    return ABOUT_ELIZA;
  if (you && selfHas(padded, "llm;llms;chatgpt;gpt;openai;gemini;claude;bard;copilot;language model;large language model;neural network;"
                             "machine learning;which ai;what ai;what model;what brain;what are you running;what are you built on;"
                             "what are you powered by;what powers you;what are you made of;what are you based on;are you an ai;are you ai;"
                             "do you use ai;do you use an llm;is this ai;are you artificial;"
                             "are you a computer;are you a machine"))
    return ABOUT_LLM;
  if (selfHas(padded, "are you real;are you a real person;are you human;are you a person;are you a human;are you alive;are you sentient;"
                      "are you a robot;are you a bot;are you a real bot;is this a real person;is this a bot;is this a person;"
                      "am i talking to a person;am i talking to a bot;am i talking to a human;am i talking to an ai;am i talking to a robot;"
                      "are you a real human"))
    return ABOUT_HUMAN;
  if (selfHas(padded, "who are you;what are you;what is trailbot;what are you for;how do you work;"
                      "how do you think;how are you built;how were you built;how are you made;how do you know things;how does this bot work;"
                      "how does this work;what is your brain;how smart are you"))
    return ABOUT_WHO;

  // a specific part of what the bot can do: "what can you do with reminders?", "how do I use the timer?"
  bool ask = selfHas(padded, "what can you do with;what can you do for;what do you do with;how do i use;how do i ask;how do i set a;"
                             "how do i set up;how does your;how do your;tell me about your;tell me more about your;explain your;"
                             "help with;help me with;can you help with;what about your;what can i ask about;what can i do with;"
                             "how do you handle;how can i use;how does the timer;how do the timers;how do reminders;how do the reminders;"
                             "how does the calculator;more about your");
  if (ask) {
    if (selfHas(padded, "relay;other repeaters;repeater commands;ask the repeaters;repeaters"))                    return ABOUT_D_RELAY;
    if (selfHas(padded, "reminder;reminders;remind;remind me"))                                                     return ABOUT_D_REMIND;
    if (selfHas(padded, "hike timer;hike timers;timer;timers;timing;time my hike;time a hike;time a walk"))          return ABOUT_D_TIMER;
    if (selfHas(padded, "calculator;calculate;maths;math;units;conversions;convert;conversion"))                    return ABOUT_D_CALC;
    if (selfHas(padded, "wildlife;animals;plants;birds;koala;nature"))                                              return ABOUT_D_WILD;
    if (selfHas(padded, "sunset;sunrise;sun;moon;meteor;meteors;sky;stars;daylight"))                               return ABOUT_D_SKY;
    if (selfHas(padded, "signal test;radio check;signal;ping;test"))                                                return ABOUT_D_TEST;
    if (selfHas(padded, "walk ideas;walk suggestions;suggestions;suggest;recommendations;walk idea;suggesting walks;find walks;finding walks"))
                                                                                                                    return ABOUT_D_WALKS;
    if (selfHas(padded, "trail;trails;track;tracks;towns;regions;trail info;library"))                              return ABOUT_D_TRAILS;
  }
  if (selfHas(padded, "what can you do;what do you do;what can i ask;what can i ask you;how to use you;how do i use you;what are you good for;"
                      "what are your features;what are your functions;what functions do you have;what features do you have;what commands;"
                      "list your commands;your commands;what are your commands;what else can you do;what other things can you do;"
                      "what do you know;what do you know about;what are you capable of;what are you able to do;what can you help with;"
                      "what can you help me with;how can you help;how can you help me;what can you tell me") ||
      (nwords <= 2 && selfHas(padded, "help;menu;commands;instructions;features;functions")))
    return ABOUT_CAN;
  return ABOUT_NONE;
}

// "!ver all", "!ver <name>", "!ver all or !ver <name>", "!snr <value> all" ... the relay commands that are on right now.
// Only patterns: a real repeater's name is never used. Returns the number of commands written (0 if none are on).
static int aboutRelayList(const HikeRelayCmd* rc, int n, char* out, int osz, int* total) {
  int o = 0, shown = 0;
  out[0] = 0;
  *total = 0;
  for (int i = 0; rc && i < n; i++) {
    if (!rc[i].word || !rc[i].word[0] || rc[i].targets == 0) continue;
    (*total)++;
    char item[72];
    const char* arg = rc[i].has_arg ? " <value>" : "";
    if (rc[i].targets == 1) snprintf(item, sizeof(item), "!%s%s all", rc[i].word, arg);
    else if (rc[i].targets == 2) snprintf(item, sizeof(item), "!%s%s <name>", rc[i].word, arg);
    else snprintf(item, sizeof(item), "!%s%s all or !%s%s <name>", rc[i].word, arg, rc[i].word, arg);
    int il = (int)strlen(item);
    if (o + il + 2 > osz - 1 || o + il + 2 > 66) continue;   // keep to one message: the rest are not listed
    if (shown) { out[o++] = ','; out[o++] = ' '; }
    memcpy(&out[o], item, il);
    o += il;
    out[o] = 0;
    shown++;
  }
  return shown;
}

static bool aboutAnswer(int topic, const HikeRelayCmd* rc, int rc_n, uint32_t seed, char* out, int osz) {
  static uint8_t cyc[4] = {255, 255, 255, 255};
  char list[100];
  int total = 0, shown = aboutRelayList(rc, rc_n, list, sizeof(list), &total);
  switch (topic) {
    case ABOUT_LLM: {
      uint8_t* c = &cyc[0];
      *c = (*c == 255) ? (uint8_t)(seed % 2) : (uint8_t)((*c + 1) % 2);
      if (*c == 0)
        snprintf(out, osz, "Not an LLM, no. I'm a small rule-based bot on a LoRa radio: no internet, no cloud and no AI model behind me.~"
                           "I match keywords, a bit like a 1960s program called ELIZA. Ask me what ELIZA is, or what I can do.");
      else
        snprintf(out, osz, "No language model here. Just rules and a trail library, running on a tiny radio with no internet.~"
                           "Think of the old ELIZA chatbot plus a hiking guide. Ask what ELIZA is, or what I can do.");
      return true;
    }
    case ABOUT_HUMAN:
      snprintf(out, osz, "No, I'm not a person. I'm a small bot on a radio, following rules rather than thinking.~"
                         "Somebody wrote those rules, and I know trails, times and hiking basics. Ask what I can do.");
      return true;
    case ABOUT_WHO: {
      uint8_t* c = &cyc[1];
      *c = (*c == 255) ? (uint8_t)(seed % 2) : (uint8_t)((*c + 1) % 2);
      if (*c == 0)
        snprintf(out, osz, "I'm a hiking bot on this repeater. Not an LLM or any AI: just rules, a trail library and a radio.~"
                           "I read your words, look for keywords and pick a reply written in advance. Ask what I can do, or what ELIZA is.");
      else
        snprintf(out, osz, "A little rule-based hiking helper on a LoRa repeater. No internet, no AI model, no cloud.~"
                           "I spot keywords like trail names, times and feelings, then reply from my rules. Ask what I can do.~Map data (c) OpenStreetMap contributors.");
      return true;
    }
    case ABOUT_ELIZA:
      snprintf(out, osz, "ELIZA was a 1960s chatbot by Joseph Weizenbaum. It spotted keywords and turned your words into questions.~"
                         "My chat side works the same way: it picks up keywords, swaps I and you, and asks for more.");
      return true;
    case ABOUT_CAN: {
      int n = snprintf(out, osz, "I help with trails (try !trails), walk ideas, comparing walks, what to pack, hike timers and when to start to beat sunset.~"
                                 "Also safety tips, wildlife, sun, moon and meteors, reminders, sums and units, follow-ups, and !test for signal.");
      if (shown > 0 && n < osz - 8) {
        n += snprintf(out + n, osz - n, "~I can also ask other repeaters: %s%s.", list, total > shown ? " and more" : "");
      }
      if (n < osz - 8) snprintf(out + n, osz - n, "~For more, send !what can you do with timers (or trails, reminders, wildlife).");
      return true;
    }
    case ABOUT_D_TRAILS:
      snprintf(out, osz, "Name a trail, town or region, like Twin Falls or Springbrook, or send !trails. I give distance, time, grade.~"
                         "You can also ask how long or how hard a trail is, what to take, or which of two trails is harder.");
      return true;
    case ABOUT_D_WALKS:
      snprintf(out, osz, "Ask for a walk idea, like 'easy walk near Springbrook' or 'short walk with a waterfall'. I'll list a few.~"
                         "Say 'more' for other options. Easy means Gr 1 or 2, and I can filter by length, features and place.");
      return true;
    case ABOUT_D_TIMER:
      snprintf(out, osz, "Say 'I am starting now' when you set off, and 'finished hike' when you're back, and I'll time the walk.~"
                         "Name the trail ('starting the Twin Falls walk') and I'll give the listed time. I learn your pace over time.");
      return true;
    case ABOUT_D_REMIND:
      snprintf(out, osz, "Say 'remind me at 10am Saturday to pack boots'. One reminder each, up to 7 days ahead.~"
                         "Say 'cancel my reminder' to clear it. I lose it if I restart, and everyone on the channel can read it.");
      return true;
    case ABOUT_D_CALC:
      snprintf(out, osz, "Maths and units: 12*(3+4), 15%% of 80, 10km in miles, 30c in f.~"
                         "Hiking maths too: 'how long will 8km with a 300m climb take?' gives a rough Naismith's rule time.");
      return true;
    case ABOUT_D_WILD:
      snprintf(out, osz, "Try !wildlife for animals and plants, or ask 'what birds can I see?'.~"
                         "You can also name one, like koala or lyrebird, and I'll tell you what I know.");
      return true;
    case ABOUT_D_SKY:
      snprintf(out, osz, "Ask for sunrise, sunset, the moon or the next meteor shower: 'sunset tomorrow', 'moon on Friday'.~"
                         "I can also say when to start a walk to finish before dark.");
      return true;
    case ABOUT_D_TEST:
      snprintf(out, osz, "Send !test or say 'radio check' and I'll report how I heard you: signal strength, hops and a plain verdict.~"
                         "It's a quick way to see if your radio and mine are talking well.");
      return true;
    case ABOUT_D_RELAY:
      if (shown > 0)
        snprintf(out, osz, "Right now I can ask other repeaters: %s%s.~"
                           "Use 'all' for every repeater, or a repeater's name where the command allows it. The answers come back here.",
                 list, total > shown ? " and more" : "");
      else
        snprintf(out, osz, "Asking the other repeaters is done on the relay channel, not here. Send !help there to see what's on offer.");
      return true;
  }
  return false;
}
