#pragma once
/*
 * Hiking bot: the one place every '!' message goes. Pure functions: no mesh, radio or Arduino calls, so it can be
 * tested on a PC. MyMesh.cpp passes it the text after the '!' and queues the replies.
 *
 * In order:
 *   1. "!test" and "!ping": the signal report, plus a plain verdict, a tip when weak and a comparison with the
 *      person's last test. "!radio check", "!can you hear me" ... give the same reply.
 *   2. exact trail, town, region or "!trails" lookups (TrailBot.h), exactly as before.
 *   3. everything else is natural conversation:
 *        safety rules in chatrules.h always win (emergencies, lost, snakes, storms, low water ...)
 *        then: hike timer, time/date/sunrise/sunset/moon/glow worms (today, or another day: "sunrise tomorrow", "moon on Friday"), "when should I start", compare trails,
 *        what to take, how long/far/hard, walk suggestions, hiking knowledge (hikeknowledge.h),
 *        a trail, town or region named anywhere in the sentence (typos tolerated),
 *        and finally the ELIZA chat (ChatBot.h).
 *
 * It remembers 50 people (oldest slot recycled, no expiry): their last trail, hike timer, pace, last signal test
 * and last walk search. About 32 bytes each. A person with a running hike timer is never recycled (see
 * hikePersonFor). Nothing here changes trails.h.
 *
 * Test-only mode (HikeCtx.test_only, used for the test channels): only '!test', '!ping' and the radio-check
 * phrases are answered; everything else is ignored. A signal test uses no memory slot at all.
 *
 * Hike timer: the hike can be one of my trails, an unlisted hike (HT_UNKNOWN) or an off-trail hike (HT_OFFTRAIL). A start
 * with no trail named reuses the person's last hike and says so; a short reply naming the right trail (or "off trail")
 * corrects it. Off-trail and unknown hikes are only timed: no listed time, no pace learning.
 *
 * Sky: moon phase, moonrise and moonset, and the next meteor shower are worked out from the clock (hbDoMoon, hbDoMeteors).
 *
 * Every message is at most the budget (135, or 150 minus the "<node name>: " prefix if less) and never starts with '!'.
 */

#include "BotContext.h"
#include "WikiBot.h"   // general questions the hike bot has no answer for can go to Wikipedia (pure functions; the lookup itself is in MyMesh.cpp)
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>
#include "trails.h"
#include "TrailBot.h"
#include "ChatBot.h"
#include "SelfBot.h"
#include "hikeknowledge.h"
#include "landmarks.h"
#include "skybot.h"
#include <ctype.h>
#include <stdlib.h>
#include "WildBot.h"
#include "CalcBot.h"
#include "RemindBot.h"
#include "LastChat.h"
#include "Peaks.h"
#include "RailTrail.h"

#ifndef BOT_MSG_MAX
  #define BOT_MSG_MAX 150
#endif
#ifndef BOT_TEXT_MAX
  #define BOT_TEXT_MAX 135   // the bot's own words; BOT_MSG_MAX includes "<node name>: "
#endif
#ifndef BOT_Q_MAX
  #define BOT_Q_MAX 4
#endif
#ifdef BRISBANE_UTC_OFFSET_SECS
  #define HIKE_TZ_SECS ((long)BRISBANE_UTC_OFFSET_SECS)
#else
  #define HIKE_TZ_SECS 36000L      // Queensland: UTC+10, no daylight saving
#endif
#define HIKE_LAT  (-27.6f)         // middle of South East Queensland (Brisbane to Gold Coast to Scenic Rim)
#define HIKE_LON  (153.0f)
#define HIKE_PEOPLE 50
#define HIKE_MAXW 40

// Stack is small on the repeater. Handlers are never inlined into each other, and every large work buffer is static
// (the bot answers one request at a time and is never re-entered), so at most one small frame is live at a time.
#if defined(__GNUC__)
  #define HB_NOINLINE __attribute__((noinline))
#else
  #define HB_NOINLINE
#endif

// ---------------------------------------------------------------------------------------------------------------
// request context

struct HikeCtx {
  const char* sender;   // sender name, not 0 terminated
  int slen;
  const char* node_name;
  uint32_t now_utc;     // 0 = clock not set
  int snr10;            // SNR of the request in tenths of a dB
  int rssi;
  int hops;
  uint32_t seed;        // random number, for variety
  bool test_only;       // #test channel: answer only the signal-test commands, ignore everything else
  bool calc_only;       // calcchan: answer only calculator and unit-conversion requests (CalcBot.h), ignore everything else
  HikeSelf self;        // the repeater's own readings (battery, neighbours ...), for questions about the bot itself (SelfBot.h)
  const HikeRelayCmd* relay;   // the relay commands switched on right now, or NULL
  int relay_n;
  bool wiki_ok;         // the host can look things up on Wikipedia right now (connected, bot channel, not busy)
  mutable bool wants_wiki;      // OUT: nothing in the bot answered a general question: the host may ask Wikipedia (the chat reply is still written, as the fallback)
  mutable char wiki_term[WK_TERM_MAX + 1];   // OUT: what to look up
  mutable char wiki_q[160];      // OUT: the question, after follow-ups are filled in
  mutable bool wiki_more;        // OUT: "tell me more" about the last article
};

// ---------------------------------------------------------------------------------------------------------------
// memory of people

#define HP_OFFTRAIL  0x01   // said they are going off trail; used by their next hike timer
#define HP_AWAIT_DUR 0x02
#define HP_HINT_SEEN 0x04
#define HP_ASSUMED   0x08   // the running timer's trail was assumed (same as last time): a trail name or "off trail" corrects it
#define HP_MULTIDAY  0x10   // the running timer is for a hike of more than a day (they said so): it is kept for up to 7 days

// what last_trail / t_trail can hold besides a trail number (0 or more)
#define HT_NONE     (-1)    // nothing known
#define HT_UNKNOWN  (-2)    // a hike that is not in the trail library
#define HT_OFFTRAIL (-3)    // an off-trail hike
#define HI_NONE    0
#define HI_SUGGEST 1

// a question the bot has just asked this person, so a short answer ("easy", "Springbrook", "10am") is understood as the answer.
// Any other message (one that is not an answer) clears it.
#define HA_NONE    0
#define HA_WALK    1   // "What kind of walk?"            the answer is easy / short / a waterfall ... (and maybe a place)
#define HA_PLACE   2   // "Which town or region?"         the answer is a place (the walk wishes are already saved)
#define HA_TRAIL   3   // "Which trail do you mean?"      the answer is a trail; ask_a holds what was asked (bits, see HF_*)
#define HA_COMPARE 4   // "Compare X with which trail?"   the answer is the other trail; ask_a is the first one
#define HA_DEST    5   // "Where are you headed?"         the answer is a place, a trail, or "not sure"
#define HA_REMIND  6   // "What time?"                    the answer is a time; the reminder text is in g_rpend_text
#define HA_FINISH  7   // "Are you finished?"             yes stops the timer; ask_a is the hike named (a trail number or HT_*)
#define HA_RESTART 8   // "Drop the old timer?"           yes starts the new one; ask_a = (trail + 8) | 0x4000 if the trail was assumed
#define HA_CKTRAIL 9   // "Which hike is that?"           after "I made it to the top" with no timer; ask_a is the direction (HD_*)
#define HA_CKDUR   10  // "How long did it take?"         the answer is a duration; ask_a = (trail + 8) | (direction << 8)
#define HA_HOWWAS  11  // "How was it?"                   the answer is how the hike went; ask_a = trail + 8

// which way the walk goes after a checkpoint ("I made it to the top": the way back is downhill)
#define HD_NONE 0
#define HD_DOWN 1   // they reached a high point: the way back is downhill
#define HD_UP   2   // they reached a low point: the way back is uphill
#define HD_MID  3   // halfway, a turnaround or somewhere that does not say
#define HF_TIME 1
#define HF_DIST 2
#define HF_GRADE 4
#define HF_KIDS 8
#define HF_FEAT 16

struct HikePerson {
  uint16_t id;          // hash of the sender's name, 0 = free slot
  uint16_t age;
  int16_t last_trail;   // the last hike: a trail number, or HT_NONE / HT_UNKNOWN / HT_OFFTRAIL
  int16_t t_trail;      // the running hike timer's hike: a trail number, or HT_NONE / HT_UNKNOWN / HT_OFFTRAIL
  uint32_t t_start;     // UTC seconds when the timer started, 0 = no timer
  uint16_t pace_pct;    // this person's time as a percent of the listed time, 0 = unknown
  uint8_t pace_n;
  uint8_t flags;
  uint8_t last_intent;
  uint8_t sg_glo, sg_ghi;     // grade range of the last walk search
  uint8_t sg_tmin, sg_tmax;   // minutes / 10, 0 = no limit
  uint16_t sg_feat;           // feature bits
  int8_t sg_town, sg_region;  // place filter, -1 none
  uint8_t sg_off;             // how many results were shown already
  uint16_t sg_dmin, sg_dmax;  // km * 10, 0 = no limit
  uint8_t ask;                // HA_*: the question just asked of this person, 0 = none
  int16_t ask_a;              // what that question needs to remember
  uint32_t last_ts;           // UTC seconds of this person's last message, 0 = unknown (for "welcome back")
  uint32_t t_mid;             // UTC seconds of the last checkpoint on the running hike ("made it to the top"), 0 = none
  uint8_t t_dir;              // HD_*: which way the walk goes after that checkpoint
  uint8_t t_ckn;              // how many checkpoints so far
};

// the 50 people live in PSRAM (PsBuf.h, internal RAM if there is no PSRAM), made the first time they are used
static HikePerson* g_hike_people_p = NULL;
static inline HikePerson* hikePeopleArr() {
  if (!g_hike_people_p) g_hike_people_p = (HikePerson*)psBuf(sizeof(HikePerson) * HIKE_PEOPLE);
  return g_hike_people_p;
}
#define g_hike_people (hikePeopleArr())
static uint16_t g_hike_tick = 0;
static bool g_hike_ready = false;
static uint8_t g_hike_cyc[HIKE_TOPIC_COUNT];
static void hbStart();   // clears the bot's memory of people, once

// a running hike timer older than this is treated as left on (the same limit hbDoFinish uses), so it no longer
// protects its slot
#define HIKE_TIMER_LIVE_SECS (16UL * 3600UL)
// a hike that is not a listed trail (or one they call a multi-day hike) can take days: its timer is kept up to 7 days
#define HIKE_TIMER_LONG_SECS (7UL * 86400UL)

// when every slot holds a live timer, a new person gets this scratch slot: it works for one request and is not remembered
static HikePerson g_hike_temp;

// a reminder with no time ("remind me to pack my boots"): the text waits here for the answer to "What time?". One at a time is enough:
// the question is answered in a message or two, and any other message from that person clears it.
static uint16_t g_rpend_id = 0;
static char g_rpend_text[REM_TEXT_MAX + 1];

static inline uint32_t hikeTimerLimit(const HikePerson* p) {
  return ((p->flags & HP_MULTIDAY) || p->t_trail < 0) ? HIKE_TIMER_LONG_SECS : HIKE_TIMER_LIVE_SECS;   // a listed trail is a day walk
}

static bool hikeTimerLive(const HikePerson* p, uint32_t now_utc) {
  if (p->t_start == 0) return false;
  if (now_utc == 0 || now_utc < p->t_start) return true;   // clock not set / went backwards: keep the timer
  return (now_utc - p->t_start) <= hikeTimerLimit(p);
}

// the person's slot. Order: their own slot, a free slot, the oldest slot WITHOUT a live hike timer. If every slot has a
// live timer (50 hikers walking at once) the scratch slot g_hike_temp is returned, so no running timer is ever lost.
static HikePerson* hikePersonFor(uint16_t id, uint32_t now_utc) {
  if (id == 0) id = 1;
  g_hike_tick++;
  HikePerson* free_slot = NULL;
  HikePerson* oldest = NULL;
  for (int i = 0; i < HIKE_PEOPLE; i++) {
    HikePerson* p = &g_hike_people[i];
    if (p->id == id) { p->age = g_hike_tick; return p; }
    if (p->id == 0) {
      if (!free_slot) free_slot = p;
      continue;
    }
    if (hikeTimerLive(p, now_utc)) continue;   // protected
    if (!oldest || (uint16_t)(g_hike_tick - p->age) > (uint16_t)(g_hike_tick - oldest->age)) oldest = p;
  }
  HikePerson* p = free_slot ? free_slot : oldest;
  if (!p) p = &g_hike_temp;   // every slot has a live timer
  memset(p, 0, sizeof(*p));
  p->id = id;
  p->age = g_hike_tick;
  p->last_trail = HT_NONE;
  p->t_trail = HT_NONE;
  p->sg_town = -1;
  p->sg_region = -1;
  return p;
}

static void hbStart() {
  if (g_hike_ready) return;
  memset(g_hike_cyc, 255, sizeof(g_hike_cyc));
  memset(g_hike_people, 0, sizeof(HikePerson) * HIKE_PEOPLE);
  g_hike_ready = true;
}

// ---------------------------------------------------------------------------------------------------------------
// small helpers

static bool hbHas(const char* padded, const char* keys) {
  char mk[48];
  return chatMatchKeys(padded, keys, mk, sizeof(mk)) != NULL;
}

static int hbWordCount(const char* s) {
  int n = 0;
  bool in = false;
  for (; *s; s++) {
    if (*s == ' ') in = false;
    else if (!in) { in = true; n++; }
  }
  return n;
}

// append a message (printf style). A text longer than the budget (a long node name) is split at a sentence end,
// else at a space, and goes on in the next message; if the queue is full the rest is dropped.
struct HbOut {
  char (*out)[BOT_MSG_MAX + 1];
  int n;
  int budget;
};

static HB_NOINLINE bool hbMsg(HbOut* o, const char* fmt, ...) {
  static char tmp[BOT_MSG_MAX * 2 + 80];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(tmp, sizeof(tmp), fmt, ap);
  va_end(ap);
  int tl = (int)strlen(tmp);
  while (tl > 0 && tmp[tl - 1] == ' ') tmp[--tl] = 0;
  const char* s = tmp;
  while (*s) {
    if (o->n >= BOT_Q_MAX) return false;
    int len = (int)strlen(s);
    int cut = len;
    if (len > o->budget) {
      cut = -1;
      for (int i = o->budget; i > o->budget / 3; i--) if (s[i] == ' ' && s[i - 1] == '.') { cut = i; break; }
      if (cut < 0) for (int i = o->budget; i > o->budget / 3; i--) if (s[i] == ' ') { cut = i; break; }
      if (cut < 0) cut = o->budget;
    }
    int pl = cut;
    while (pl > 0 && (s[pl - 1] == ' ' || (cut < len && (s[pl - 1] == ',' || s[pl - 1] == ';')))) pl--;
    if (pl > 0) {
      memcpy(o->out[o->n], s, pl);
      o->out[o->n][pl] = 0;
      if (o->out[o->n][0] == '!') o->out[o->n][0] = '.';   // never start with '!'
      o->n++;
    }
    s += cut;
    while (*s == ' ') s++;
  }
  return true;
}

// a text of up to 4 parts separated by '~' becomes messages
static HB_NOINLINE void hbParts(HbOut* o, const char* text) {
  while (text && *text) {
    const char* e = strchr(text, '~');
    int len = e ? (int)(e - text) : (int)strlen(text);
    char seg[BOT_MSG_MAX + 1];
    if (len > BOT_MSG_MAX) len = BOT_MSG_MAX;
    memcpy(seg, text, len);
    seg[len] = 0;
    hbMsg(o, "%s", seg);
    text = e ? e + 1 : NULL;
  }
}

static void hbFmtMin(int m, char* out, int osz) {
  if (m < 0) m = 0;
  int h = m / 60, mm = m % 60;
  if (m >= 2 * 1440) snprintf(out, osz, "%d days %d hr", m / 1440, (m % 1440) / 60);
  else if (h == 0) snprintf(out, osz, "%d min", mm);
  else if (mm == 0) snprintf(out, osz, "%d hr", h);
  else snprintf(out, osz, "%d hr %d min", h, mm);
}

static void hbFmtClock(int mins, char* out, int osz) {   // "5:07 pm"
  mins = ((mins % 1440) + 1440) % 1440;
  int h = mins / 60, m = mins % 60;
  int h12 = h % 12;
  if (h12 == 0) h12 = 12;
  snprintf(out, osz, "%d:%02d %s", h12, m, h < 12 ? "am" : "pm");
}

static void hbFmtKm(int d100, char* out, int osz) {
  if (d100 % 100 == 0) snprintf(out, osz, "%dkm", d100 / 100);
  else if (d100 % 10 == 0) snprintf(out, osz, "%d.%dkm", d100 / 100, (d100 % 100) / 10);
  else snprintf(out, osz, "%d.%02dkm", d100 / 100, d100 % 100);
}

// ---------------------------------------------------------------------------------------------------------------
// reading the trail info text ("4km return, 2h, Gr 3, waterfalls, rainforest")

struct HikeInfo {
  int dist100;       // km * 100, -1 unknown
  int tlo, thi;      // minutes, -1 unknown
  bool tapprox;
  int grade;         // 1..5, 0 none listed
  int gword;         // 0, or 2 / 3 / 4 when the info says easy / moderate / hard in words (used to filter walk searches, never printed as a grade)
  bool offtrack;
  char f0[30];       // distance text as listed ("4km return"), or a label, "" if none
  char ft[14];       // time text as listed
  char feat[100];    // the rest
};

static bool hbReadNum100(const char** pp, int* v) {
  const char* p = *pp;
  if (*p < '0' || *p > '9') return false;
  int ip = 0, fp = 0, fd = 0;
  while (*p >= '0' && *p <= '9') { ip = ip * 10 + (*p - '0'); p++; }
  if (*p == '.') {
    p++;
    while (*p >= '0' && *p <= '9') {
      if (fd < 2) { fp = fp * 10 + (*p - '0'); fd++; }
      p++;
    }
  }
  while (fd < 2) { fp *= 10; fd++; }
  *v = ip * 100 + fp;
  *pp = p;
  return true;
}

// "2h", "15-30min", "~7h": the whole field must be a time
static bool hbParseTimeField(const char* f, int* lo, int* hi, bool* approx) {
  const char* p = f;
  *approx = false;
  if (*p == '~') { *approx = true; p++; }
  int a, b;
  if (!hbReadNum100(&p, &a)) return false;
  b = a;
  if (*p == '-') { p++; if (!hbReadNum100(&p, &b)) return false; }
  int mul;
  if (strcmp(p, "h") == 0) mul = 60;
  else if (strcmp(p, "min") == 0) mul = 1;
  else return false;
  *lo = a * mul / 100;
  *hi = b * mul / 100;
  return true;
}

// "4km return", "4-5.6km return", "0.6km one way": a number (or range) straight followed by km
static bool hbParseDistField(const char* f, int* d100) {
  const char* p = f;
  if (*p == '~') p++;
  int a, b;
  if (!hbReadNum100(&p, &a)) return false;
  b = a;
  if (*p == '-') { p++; if (!hbReadNum100(&p, &b)) return false; }
  if (p[0] != 'k' || p[1] != 'm') return false;
  *d100 = (a + b) / 2;
  return true;
}

static HB_NOINLINE void hbParseInfo(const char* info, HikeInfo* r) {
  r->dist100 = -1; r->tlo = r->thi = -1; r->tapprox = false; r->grade = 0; r->gword = 0; r->offtrack = false;
  r->f0[0] = r->ft[0] = r->feat[0] = 0;
  char buf[160];
  strncpy(buf, info, sizeof(buf) - 1);
  buf[sizeof(buf) - 1] = 0;
  char* p = buf;
  int idx = 0;
  while (p && *p) {
    char* e = strchr(p, ',');
    if (e) *e = 0;
    while (*p == ' ') p++;
    int len = (int)strlen(p);
    while (len > 0 && p[len - 1] == ' ') p[--len] = 0;
    int lo, hi, d;
    bool ap;
    if (len > 0) {
      if (r->gword == 0) {   // "easy", "moderate", "hard" written as words instead of Gr 1..5
        if (strcmp(p, "easy") == 0) r->gword = 2;
        else if (strcmp(p, "moderate") == 0) r->gword = 3;
        else if (strcmp(p, "hard") == 0) r->gword = 4;
      }
      if (r->tlo < 0 && hbParseTimeField(p, &lo, &hi, &ap)) {
        r->tlo = lo; r->thi = hi; r->tapprox = ap;
        snprintf(r->ft, sizeof(r->ft), "%s", p);
      } else if (r->grade == 0 && strncmp(p, "Gr ", 3) == 0 && p[3] >= '1' && p[3] <= '5') {
        r->grade = p[3] - '0';
      } else if (r->dist100 < 0 && hbParseDistField(p, &d)) {
        r->dist100 = d;
        snprintf(r->f0, sizeof(r->f0), "%s", p);
      } else if (idx == 0 && r->f0[0] == 0) {
        snprintf(r->f0, sizeof(r->f0), "%s", p);   // a label such as "short walk"
      } else {
        int fl = (int)strlen(r->feat);
        snprintf(r->feat + fl, sizeof(r->feat) - fl, "%s%s", fl ? ", " : "", p);
      }
    }
    idx++;
    p = e ? e + 1 : NULL;
  }
  if (strstr(info, "off-track") || strstr(info, "off track")) r->offtrack = true;
}

static bool hbInfoHas(const char* info, const char* word) {
  return strstr(info, word) != NULL;
}

// ---------------------------------------------------------------------------------------------------------------
// clock, date and sun times (South East Queensland, approximate)

struct HikeClock {
  bool ok;
  int year, mon, day, wday, mins;   // mins = minutes since local midnight
  int rise, set;                    // local minutes since midnight
};

static const char* const HB_DAYS[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
static const char* const HB_MONTHS[] = {"January", "February", "March", "April", "May", "June", "July", "August",
                                        "September", "October", "November", "December"};

static void hbCivil(long z, int* y, int* m, int* d) {   // days since 1970-01-01 to a calendar date
  z += 719468;
  long era = (z >= 0 ? z : z - 146096) / 146097;
  long doe = z - era * 146097;
  long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  long yy = yoe + era * 400;
  long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  long mp = (5 * doy + 2) / 153;
  *d = (int)(doy - (153 * mp + 2) / 5 + 1);
  *m = (int)(mp < 10 ? mp + 3 : mp - 9);
  *y = (int)(yy + (*m <= 2));
}

static void hbSun(int year, int mon, int day, int* rise, int* set) {
  static const int cum[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
  int doy = cum[mon - 1] + day;
  bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
  if (leap && mon > 2) doy++;
  float g = 6.2831853f / (leap ? 366.0f : 365.0f) * (float)(doy - 1);
  float eq = 229.18f * (0.000075f + 0.001868f * cosf(g) - 0.032077f * sinf(g) - 0.014615f * cosf(2 * g) -
                        0.040849f * sinf(2 * g));
  float decl = 0.006918f - 0.399912f * cosf(g) + 0.070257f * sinf(g) - 0.006758f * cosf(2 * g) +
               0.000907f * sinf(2 * g) - 0.002697f * cosf(3 * g) + 0.00148f * sinf(3 * g);
  float lat = HIKE_LAT * 0.017453293f;
  float c = (cosf(90.833f * 0.017453293f) - sinf(lat) * sinf(decl)) / (cosf(lat) * cosf(decl));
  if (c > 1) c = 1;
  if (c < -1) c = -1;
  float ha = acosf(c) * 57.29578f;   // degrees
  float tz = (float)HIKE_TZ_SECS / 60.0f;
  float rs = 720.0f - 4.0f * (HIKE_LON + ha) - eq + tz;
  float st = 720.0f - 4.0f * (HIKE_LON - ha) - eq + tz;
  *rise = (int)(rs + 0.5f);
  *set = (int)(st + 0.5f);
}

static void hbClockInit(uint32_t now_utc, HikeClock* c) {
  memset(c, 0, sizeof(*c));
  if (now_utc == 0) return;
  long local = (long)now_utc + HIKE_TZ_SECS;
  long days = local / 86400L;
  long secs = local % 86400L;
  hbCivil(days, &c->year, &c->mon, &c->day);
  c->wday = (int)((days + 4) % 7);
  c->mins = (int)(secs / 60);
  hbSun(c->year, c->mon, c->day, &c->rise, &c->set);
  c->ok = true;
}

// ---------------------------------------------------------------------------------------------------------------
// a day named in a sentence: tomorrow, Friday, in 3 days, 25 December (for sunrise, sunset, moon and glow worm times)

static long hbDaysFromCivil(int y, int m, int d) {   // calendar date to days since 1970-01-01 (the inverse of hbCivil)
  y -= (m <= 2);
  long era = (y >= 0 ? y : y - 399) / 400;
  long yoe = y - era * 400;
  long doy = (153L * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
  long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097L + doe - 719468L;
}

static int hbDaysInMonth(int y, int m) {
  static const int dm[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
  return dm[m - 1] + (m == 2 && leap ? 1 : 0);
}

static bool hbWordIs(const char* w, int n, const char* lit) {
  return (int)strlen(lit) == n && strncmp(w, lit, n) == 0;
}

static int hbMonthWord(const char* w, int n) {   // 1 to 12, 0 if not a month
  static const char* const nm[] = {"january", "february", "march", "april", "may", "june", "july", "august", "september",
                                   "october", "november", "december"};
  for (int i = 0; i < 12; i++) {
    if (hbWordIs(w, n, nm[i])) return i + 1;
    if (n == 3 && strncmp(w, nm[i], 3) == 0) return i + 1;   // jan, feb, mar ...
  }
  if (hbWordIs(w, n, "sept")) return 9;
  return 0;
}

static int hbWeekdayWord(const char* w, int n) {   // 0 Sunday to 6 Saturday, -1 if not a weekday
  static const char* const wd[] = {"sunday", "monday", "tuesday", "wednesday", "thursday", "friday", "saturday"};
  for (int i = 0; i < 7; i++) if (hbWordIs(w, n, wd[i])) return i;
  if (hbWordIs(w, n, "tues")) return 2;
  if (hbWordIs(w, n, "weds")) return 3;
  if (hbWordIs(w, n, "thur") || hbWordIs(w, n, "thurs")) return 4;
  return -1;
}

// "25", "25th", "3rd" or a number word one to ten
static bool hbNumberWord(const char* w, int n, int* v) {
  int i = 0, x = 0;
  while (i < n && w[i] >= '0' && w[i] <= '9') { x = x * 10 + (w[i] - '0'); i++; if (x > 9999) return false; }
  if (i > 0) {
    bool suffix = (n - i == 2) && ((w[i] == 's' && w[i + 1] == 't') || (w[i] == 'n' && w[i + 1] == 'd') ||
                                   (w[i] == 'r' && w[i + 1] == 'd') || (w[i] == 't' && w[i + 1] == 'h'));
    if (i == n || suffix) { *v = x; return true; }
    return false;
  }
  static const char* const nw[] = {"one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten"};
  for (int k = 0; k < 10; k++) if (hbWordIs(w, n, nw[k])) { *v = k + 1; return true; }
  return false;
}

// Easter Sunday of a year, as days since 1970-01-01 (the anonymous Gregorian algorithm)
static long hbEasterLd(int y) {
  int a = y % 19, b = y / 100, c = y % 100, d = b / 4, e = b % 4, f = (b + 8) / 25, g = (b - f + 1) / 3;
  int h = (19 * a + b - d - g + 15) % 30, i = c / 4, k = c % 4, l = (32 + 2 * e + 2 * i - h - k) % 7;
  int m = (a + 11 * h + 22 * l) / 451;
  int month = (h + l - 7 * m + 114) / 31, day = ((h + l - 7 * m + 114) % 31) + 1;
  return hbDaysFromCivil(y, month, day);
}

// The first day the sentence names, as days since 1970-01-01 (local). false if none.
// tomorrow, yesterday, today, tonight, the day after tomorrow, in 3 days, in a week, Friday (the next one),
// 25 December, 25th of December, December 25, with an optional year, Christmas Day, New Year's Day, Easter (Sunday).
static bool hbFindDay(const char* norm, long today_ld, long* out_ld) {
  const char* tp[32];
  int tl[32];
  int nt = 0;
  const char* s = norm;
  while (*s && nt < 32) {
    while (*s == ' ') s++;
    if (!*s) break;
    const char* e = strchr(s, ' ');
    int len = e ? (int)(e - s) : (int)strlen(s);
    tp[nt] = s;
    tl[nt] = len;
    nt++;
    s += len;
  }
  int ty, tm, td;
  hbCivil(today_ld, &ty, &tm, &td);
  int today_wd = (int)((today_ld + 4) % 7);
  for (int i = 0; i < nt; i++) {
    const char* w = tp[i];
    int n = tl[i];
    long ld = 0;
    bool found = false;
    if (hbWordIs(w, n, "day") && i + 2 < nt && hbWordIs(tp[i + 1], tl[i + 1], "after") &&
        (hbWordIs(tp[i + 2], tl[i + 2], "tomorrow") || hbWordIs(tp[i + 2], tl[i + 2], "tmrw"))) {
      ld = today_ld + 2; found = true;
    } else if (hbWordIs(w, n, "tomorrow") || hbWordIs(w, n, "tomorow") || hbWordIs(w, n, "tommorow") || hbWordIs(w, n, "tmrw") ||
               hbWordIs(w, n, "tmr")) {
      ld = today_ld + 1; found = true;
    } else if (hbWordIs(w, n, "yesterday")) {
      ld = today_ld - 1; found = true;
    } else if (hbWordIs(w, n, "today") || hbWordIs(w, n, "tonight")) {
      ld = today_ld; found = true;
    } else if (hbWordIs(w, n, "in") && i + 2 < nt) {
      int v = 0;
      if (hbWordIs(tp[i + 1], tl[i + 1], "a") && hbWordIs(tp[i + 2], tl[i + 2], "week")) { ld = today_ld + 7; found = true; }
      else if (hbNumberWord(tp[i + 1], tl[i + 1], &v) && v >= 1 && v <= 366) {
        if (hbWordIs(tp[i + 2], tl[i + 2], "day") || hbWordIs(tp[i + 2], tl[i + 2], "days")) { ld = today_ld + v; found = true; }
        else if (hbWordIs(tp[i + 2], tl[i + 2], "week") || hbWordIs(tp[i + 2], tl[i + 2], "weeks")) { ld = today_ld + 7L * v; found = true; }
      }
    }
    if (!found) {   // holidays: Christmas Day, New Year's Day, Easter (Sunday). This year's, or next year's if it has passed.
      int hm = 0, hd = 0;
      bool hol = false, easter = false;
      if (hbWordIs(w, n, "christmas") || hbWordIs(w, n, "xmas")) {
        hol = true; hm = 12; hd = (i + 1 < nt && hbWordIs(tp[i + 1], tl[i + 1], "eve")) ? 24 : 25;
      } else if (hbWordIs(w, n, "new") && i + 1 < nt && (hbWordIs(tp[i + 1], tl[i + 1], "year") || hbWordIs(tp[i + 1], tl[i + 1], "years"))) {
        hol = true;
        bool eve = (i + 2 < nt && hbWordIs(tp[i + 2], tl[i + 2], "eve"));
        hm = eve ? 12 : 1; hd = eve ? 31 : 1;
      } else if (hbWordIs(w, n, "easter")) {
        hol = true; easter = true;
      }
      if (hol) {
        for (int pass = 0; pass < 2 && !found; pass++) {
          long cand = easter ? hbEasterLd(ty + pass) : hbDaysFromCivil(ty + pass, hm, hd);
          if (cand >= today_ld) { ld = cand; found = true; }
        }
      }
    }
    if (!found) {
      int wd = hbWeekdayWord(w, n);
      if (wd >= 0) {
        int off = (wd - today_wd + 7) % 7;
        if (off == 0) off = 7;   // today's weekday name means a week away
        ld = today_ld + off;
        found = true;
      }
    }
    if (!found) {
      int mo = hbMonthWord(w, n);
      if (mo > 0) {
        int d = 0, yr = 0, yi = i + 1;
        bool have = false;
        if (i >= 1 && hbNumberWord(tp[i - 1], tl[i - 1], &d)) have = true;
        else if (i >= 2 && hbWordIs(tp[i - 1], tl[i - 1], "of") && hbNumberWord(tp[i - 2], tl[i - 2], &d)) have = true;
        if (!have) {
          int j = i + 1;
          if (j < nt && hbWordIs(tp[j], tl[j], "the")) j++;
          if (j < nt && hbNumberWord(tp[j], tl[j], &d)) { have = true; yi = j + 1; }
        }
        if (have && d >= 1 && d <= 31) {
          int v = 0;
          if (yi < nt && hbNumberWord(tp[yi], tl[yi], &v) && v >= 2000 && v <= 2100 && tl[yi] == 4) yr = v;
          int y = yr ? yr : ty;
          if (d <= hbDaysInMonth(y, mo)) {
            ld = hbDaysFromCivil(y, mo, d);
            if (!yr && ld < today_ld) {
              y++;
              if (d <= hbDaysInMonth(y, mo)) ld = hbDaysFromCivil(y, mo, d);
              else have = false;
            }
            found = have;
          }
        }
      }
    }
    if (found) {
      if (ld - today_ld > 3660L || today_ld - ld > 3660L) return false;
      *out_ld = ld;
      return true;
    }
  }
  return false;
}

// ---------------------------------------------------------------------------------------------------------------
// finding trails, towns and regions named in a sentence (exact, or a close misspelling)

struct HbWords {
  int n;
  const char* p[HIKE_MAXW];
  int l[HIKE_MAXW];
  bool used[HIKE_MAXW];
};

static void hbSplit(const char* norm, HbWords* w) {
  w->n = 0;
  const char* s = norm;
  while (*s && w->n < HIKE_MAXW) {
    const char* e = strchr(s, ' ');
    int len = e ? (int)(e - s) : (int)strlen(s);
    w->p[w->n] = s;
    w->l[w->n] = len;
    w->used[w->n] = false;
    w->n++;
    s = e ? e + 1 : s + len;
  }
}

struct HbHit {
  bool ok;
  int kind;    // 0 trail, 1 town, 2 region
  int idx;
  int dist;    // 0 = exact
  int plen;    // length of the phrase matched
  int w0, nw;  // words covered
  bool tie;    // another, different, equally good fuzzy match exists
  int alt_kind, alt_idx;
};

// edit distance of a and b (insert, delete, change, swap two letters) if it is at most maxd, else maxd + 1
static HB_NOINLINE int hbEdit(const char* a, int la, const char* b, int lb, int maxd) {
  if (la - lb > maxd || lb - la > maxd) return maxd + 1;
  if (la > 48 || lb > 48) return maxd + 1;
  static int r0[50], r1[50], r2[50];
  int *p2 = r0, *p1 = r1, *cur = r2;
  for (int j = 0; j <= lb; j++) p1[j] = j;
  for (int i = 1; i <= la; i++) {
    cur[0] = i;
    int rowmin = i;
    for (int j = 1; j <= lb; j++) {
      int v = p1[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1);
      if (p1[j] + 1 < v) v = p1[j] + 1;
      if (cur[j - 1] + 1 < v) v = cur[j - 1] + 1;
      if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1] && p2[j - 2] + 1 < v) v = p2[j - 2] + 1;
      cur[j] = v;
      if (v < rowmin) rowmin = v;
    }
    if (rowmin > maxd) return maxd + 1;
    int* tmp = p2;
    p2 = p1;
    p1 = cur;
    cur = tmp;
  }
  return p1[lb] <= maxd ? p1[lb] : maxd + 1;
}

static bool hbBetter(const HbHit* a, const HbHit* b) {   // is a better than b?
  if (!b->ok) return true;
  bool ae = a->dist == 0, be = b->dist == 0;
  if (ae != be) return ae;
  if (ae) {
    if (a->plen != b->plen) return a->plen > b->plen;
    return a->kind < b->kind;
  }
  if (a->dist != b->dist) return a->dist < b->dist;
  if (a->plen != b->plen) return a->plen > b->plen;
  return a->kind < b->kind;
}

static void hbTryPhrase(const HbWords* w, const char* phrase, int kind, int idx, HbHit* best) {
  int pl = (int)strlen(phrase);
  if (pl == 0) return;
  int pw = 1;
  for (const char* c = phrase; *c; c++) if (*c == ' ') pw++;
  int tol = pl < 6 ? 0 : (pl < 10 ? 1 : 2);
  for (int s = 0; s + pw <= w->n; s++) {
    bool bad = false;
    int wl = pw - 1;
    for (int k = 0; k < pw; k++) { if (w->used[s + k]) bad = true; wl += w->l[s + k]; }
    if (bad) continue;
    if (wl - pl > tol || pl - wl > tol) continue;
    char win[56];
    if (wl > 54) continue;
    int o = 0;
    for (int k = 0; k < pw; k++) {
      if (k) win[o++] = ' ';
      memcpy(win + o, w->p[s + k], w->l[s + k]);
      o += w->l[s + k];
    }
    win[o] = 0;
    int d;
    if (wl == pl && memcmp(win, phrase, pl) == 0) d = 0;
    else if (tol == 0 || wl < 5) continue;
    else {
      d = hbEdit(win, wl, phrase, pl, tol);
      if (d > tol) continue;
    }
    HbHit h;
    h.ok = true; h.kind = kind; h.idx = idx; h.dist = d; h.plen = pl; h.w0 = s; h.nw = pw; h.tie = false;
    h.alt_kind = h.alt_idx = -1;
    if (best->ok && best->kind == kind && best->idx == idx) {
      if (hbBetter(&h, best)) *best = h;
      continue;
    }
    if (hbBetter(&h, best)) {
      HbHit old = *best;
      *best = h;
      if (old.ok && old.dist > 0 && h.dist > 0 && old.dist == h.dist && old.plen == h.plen && old.kind == h.kind) {
        best->tie = true; best->alt_kind = old.kind; best->alt_idx = old.idx;
      }
    } else if (best->ok && best->dist > 0 && h.dist == best->dist && h.plen == best->plen && h.kind == best->kind) {
      best->tie = true; best->alt_kind = kind; best->alt_idx = idx;
    }
  }
}

static void hbTryEntity(const HbWords* w, const char* name, const char* aliases, int kind, int idx, HbHit* best) {
  char tmp[TRAILBOT_QUERY_MAX + 8];
  trailbotNorm(name, tmp, sizeof(tmp));
  hbTryPhrase(w, tmp, kind, idx, best);
  const char* p = aliases;
  while (p && *p) {
    const char* e = strchr(p, '|');
    int len = e ? (int)(e - p) : (int)strlen(p);
    char seg[TRAILBOT_QUERY_MAX + 8];
    if (len > (int)sizeof(seg) - 1) len = (int)sizeof(seg) - 1;
    memcpy(seg, p, len);
    seg[len] = 0;
    trailbotNorm(seg, tmp, sizeof(tmp));
    if (tmp[0]) hbTryPhrase(w, tmp, kind, idx, best);
    p = e ? e + 1 : NULL;
  }
}

// best trail / town / region named in the words not yet used (kinds: bit 0 trails, 1 towns, 2 regions)
static HbHit hbFind(HbWords* w, int kinds) {
  HbHit best;
  memset(&best, 0, sizeof(best));
  if (kinds & 1) for (int i = 0; i < TRAIL_COUNT; i++) hbTryEntity(w, TRAILS[i].name, TRAILS[i].aliases, 0, i, &best);
  if (kinds & 2) for (int i = 0; i < TRAIL_TOWN_COUNT; i++) hbTryEntity(w, TRAIL_TOWNS[i].name, TRAIL_TOWNS[i].aliases, 1, i, &best);
  if (kinds & 4) for (int i = 0; i < TRAIL_REGION_COUNT; i++) hbTryEntity(w, TRAIL_REGIONS[i].name, TRAIL_REGIONS[i].aliases, 2, i, &best);
  return best;
}

static void hbUse(HbWords* w, const HbHit* h) {
  for (int k = 0; k < h->nw; k++) w->used[h->w0 + k] = true;
}

static const char* hbEntityName(int kind, int idx) {
  return kind == 0 ? TRAILS[idx].name : (kind == 1 ? TRAIL_TOWNS[idx].name : TRAIL_REGIONS[idx].name);
}

static int hbTrailByWords(const char* phrase) {   // "natural bridge" -> trail index, or -1
  char norm[60];
  trailbotNorm(phrase, norm, sizeof(norm));
  static HbWords w;
  hbSplit(norm, &w);
  HbHit h = hbFind(&w, 1);
  return (h.ok && h.dist == 0) ? h.idx : -1;
}

// ---------------------------------------------------------------------------------------------------------------
// durations in a message: "2 hours", "90 minutes", "1h 20m", "an hour"

static HB_NOINLINE int hbParseDuration(const char* norm) {
  int total = -1;
  static HbWords w;
  hbSplit(norm, &w);
  for (int i = 0; i < w.n; i++) {
    // forms: "2" "hours" | "2h" | "2hours" | "an" "hour" | "half" "an" "hour"
    int val = -1;
    const char* unit = NULL;
    int ul = 0;
    const char* s = w.p[i];
    int l = w.l[i];
    int k = 0;
    int num = 0;
    while (k < l && s[k] >= '0' && s[k] <= '9') { num = num * 10 + (s[k] - '0'); k++; if (num > 5000) break; }
    if (k > 0) {
      val = num;
      if (k < l) { unit = s + k; ul = l - k; }
      else if (i + 1 < w.n) { unit = w.p[i + 1]; ul = w.l[i + 1]; }
    } else if (l == 2 && memcmp(s, "an", 2) == 0 && i + 1 < w.n) {
      val = 1; unit = w.p[i + 1]; ul = w.l[i + 1];
    }
    if (val < 0 || !unit) continue;
    int mins = -1;
    // "1h30": the minutes are stuck to the hour unit
    int extra = 0;
    for (int u = 1; u < ul; u++)
      if (unit[u] >= '0' && unit[u] <= '9') {
        for (int d = u; d < ul && unit[d] >= '0' && unit[d] <= '9' && extra < 100; d++) extra = extra * 10 + (unit[d] - '0');
        ul = u;
        break;
      }
    if ((ul == 1 && unit[0] == 'h') || (ul == 2 && memcmp(unit, "hr", 2) == 0) || (ul == 3 && memcmp(unit, "hrs", 3) == 0) ||
        (ul == 4 && memcmp(unit, "hour", 4) == 0) || (ul == 5 && memcmp(unit, "hours", 5) == 0))
    {
      mins = val * 60 + (extra < 60 ? extra : 0);
      int j = (k > 0 && k < l) ? i + 1 : i + 2;   // the word after the unit
      if (!extra && j == w.n - 1) {   // "1h 30", "2 hours 15": a bare number at the end is the minutes
        int m = 0, d = 0;
        while (d < w.l[j] && w.p[j][d] >= '0' && w.p[j][d] <= '9' && m < 100) m = m * 10 + (w.p[j][d++] - '0');
        if (d == w.l[j] && m < 60) mins += m;
      }
    }
    else if ((ul == 1 && unit[0] == 'm') || (ul == 3 && memcmp(unit, "min", 3) == 0) || (ul == 4 && memcmp(unit, "mins", 4) == 0) ||
             (ul == 6 && memcmp(unit, "minute", 6) == 0) || (ul == 7 && memcmp(unit, "minutes", 7) == 0))
      mins = val;
    if (mins >= 0) total = (total < 0 ? 0 : total) + mins;
  }
  return total;
}

// ---------------------------------------------------------------------------------------------------------------
// the sentence being answered

struct HbCtx {
  const char* c_text;   // the message as sent
  const HikeCtx* c;
  HbOut o;
  HikePerson* who;
  HikeClock clk;
  char norm[CHAT_WORK_MAX];
  char padded[CHAT_WORK_MAX + 4];
  HbWords w;
  bool question;     // the raw text had a '?'
  uint32_t prev_ts;  // when this person last wrote (0 = unknown or first time)
};

// may a short follow-up use the person's last trail? ("how long is it", "what should i take") but not a long sentence
static bool hbLastOk(HbCtx* H) {
  return hbWordCount(H->norm) <= 4 ||
         hbHas(H->padded, "it;that;there;this;the walk;the trail;the track;the hike;that walk;this walk;that trail;this trail");
}

// copies of the sentence's words for searches that mark words as used (static: keeps the stack small)
static HbWords* g_hb_scratch_p = NULL;   // in PSRAM
#define g_hb_scratch (hbScratchArr())
static inline HbWords* hbScratchArr() {
  if (!g_hb_scratch_p) g_hb_scratch_p = (HbWords*)psBuf(sizeof(HbWords) * 3);
  return g_hb_scratch_p;
}
static HbWords* hbCopyWords(const HbWords* src, int k) {
  g_hb_scratch[k] = *src;
  return &g_hb_scratch[k];
}

// trail named in the sentence; else (if allowed) the person's last trail. -1 if none.
static int hbTrailIn(HbCtx* H, bool allow_last, bool mark = true) {
  HbHit h = hbFind(&H->w, 1);
  if (h.ok) {
    if (mark) hbUse(&H->w, &h);
    return h.idx;
  }
  if (allow_last && H->who->last_trail >= 0) return H->who->last_trail;
  return -1;
}

// words that say "off trail" (an off-trail hike has no listed time)
#define HB_OFFTRAIL_PHRASES "off trail;off track;off the trail;off the track;offtrail;offtrack;bush bash;bush bashing;bushbash;bushbashing;" \
                            "cross country;my own route;own route;no track;no trail;without a track;without a trail;unmarked;" \
                            "not on a trail;not on a track;pathless;off path;off the path"

static bool hbWordIn(const char* w, int l, const char* list) {
  const char* s = list;
  while (*s) {
    const char* e = strchr(s, ';');
    int len = e ? (int)(e - s) : (int)strlen(s);
    if (len == l && memcmp(s, w, l) == 0) return true;
    if (!e) break;
    s = e + 1;
  }
  return false;
}

// "starting the Barney Peak walk": a name in front of a trail word, or after Mt / Mount, that is not one of my trails.
// Only asked when no trail of mine was named in the sentence.
static bool hbUnlistedName(HbCtx* H) {
  static const char* const nouns = "track;trail;walk;hike;circuit;loop;climb;summit;peak;falls;lookout;ridge;hikes;walks;trails;tracks";
  static const char* const plain = "the;my;a;an;our;this;that;new;first;next;another;same;last;your;their;whole;full;quick;short;long;little;big;"
                                   "easy;hard;hilly;day;morning;afternoon;evening;night;sunrise;sunset;solo;group;family;dog;bush;nature;"
                                   "coastal;rainforest;local;nice;good;great;steep;scenic;off;own;now;again;today;am;are;to;on;in;of;and;"
                                   "for;with;it;is;i;we;us;start;starting;started;begin;beginning;hit;hitting;head;heading;set;setting;"
                                   "done;finish;finished;completed;stop;timer;out;at;trailhead;im;going;doing;about;gonna;will;were;just;"
                                   "back;from;mountain;half;overnight;weekend;sunny;cool;hot;cold;km;kms;k;kilometre;kilometres;hour;hours;hr;hrs;min;mins;"
                                   "minute;minutes;mile;miles;lunch;birthday";
  const HbWords* w = &H->w;
  for (int i = 0; i < w->n; i++) {
    bool is_noun = hbWordIn(w->p[i], w->l[i], nouns);
    if (is_noun && i >= 1) {
      const char* pw = w->p[i - 1];
      int pl = w->l[i - 1];
      if (pw[0] >= '0' && pw[0] <= '9') continue;   // "a 5 km walk"
      if (!hbWordIn(pw, pl, plain) && !hbWordIn(pw, pl, nouns)) return true;
    }
    if ((w->l[i] == 2 && memcmp(w->p[i], "mt", 2) == 0) || (w->l[i] == 5 && memcmp(w->p[i], "mount", 5) == 0)) {
      if (i + 1 < w->n) return true;
    }
  }
  return false;
}

// which hike does this message talk about? A trail of mine (its number), HT_OFFTRAIL, HT_UNKNOWN, or (if allowed) the
// person's last hike, whatever that was (*assumed is then true), else HT_NONE.
static HB_NOINLINE int hbPickHike(HbCtx* H, bool allow_last, bool* assumed) {
  HikePerson* P = H->who;
  if (assumed) *assumed = false;
  int t = hbTrailIn(H, false);
  if (t >= 0) { P->flags &= ~HP_OFFTRAIL; return t; }
  if (hbHas(H->padded, HB_OFFTRAIL_PHRASES)) { P->flags &= ~HP_OFFTRAIL; return HT_OFFTRAIL; }
  if (hbUnlistedName(H)) { P->flags &= ~HP_OFFTRAIL; return HT_UNKNOWN; }
  if (P->flags & HP_OFFTRAIL) { P->flags &= ~HP_OFFTRAIL; return HT_OFFTRAIL; }
  if (allow_last && P->last_trail != HT_NONE) {
    if (assumed) *assumed = true;
    return P->last_trail;
  }
  return HT_NONE;
}

static bool hbIsGlowTrail(int t) {
  return t >= 0 && strstr(TRAILS[t].name, "Natural Bridge") != NULL;
}

// ---------------------------------------------------------------------------------------------------------------
// signal test
// What this repeater heard from the LAST hop (the hiker's radio only when Hops is 0, else the previous repeater), so it
// is reported as it is, with no verdict, no tip and no comparison with an earlier test.

static HB_NOINLINE int hbDoTest(HbCtx* H) {
  const HikeCtx* c = H->c;
  char tstr[12];
  if (!H->clk.ok) strcpy(tstr, "n/a");
  else {
    long secs = ((long)c->now_utc + HIKE_TZ_SECS) % 86400L;
    snprintf(tstr, sizeof(tstr), "%02d:%02d:%02d", (int)(secs / 3600), (int)((secs % 3600) / 60), (int)(secs % 60));
  }
  static char rep[BOT_MSG_MAX + 1];
  trailbotTestReply(c->sender, c->slen, H->o.budget, tstr, c->snr10, c->rssi, c->hops, rep);
  hbMsg(&H->o, "%s", rep);
  return H->o.n;
}

// ---------------------------------------------------------------------------------------------------------------
// another day than today, named in the sentence ("!sunrise tomorrow", "sunset on Friday", "moon on 25 December")

struct HbDay {
  long ld;            // local days since 1970-01-01
  int off;            // days from today (negative = past)
  int year, mon, day, wday;
  int rise, set;      // sun, local minutes since midnight
};

// true (and the day filled in) only if the sentence names a day other than today
static bool hbDayInfo(const HbCtx* H, HbDay* d) {
  if (!H->clk.ok) return false;
  long today_ld = ((long)H->c->now_utc + HIKE_TZ_SECS) / 86400L;
  long ld = 0;
  if (!hbFindDay(H->norm, today_ld, &ld) || ld == today_ld) return false;
  d->ld = ld;
  d->off = (int)(ld - today_ld);
  hbCivil(ld, &d->year, &d->mon, &d->day);
  d->wday = (int)((ld + 4) % 7);
  hbSun(d->year, d->mon, d->day, &d->rise, &d->set);
  return true;
}

// "Tomorrow (Sun 8 Nov)", "Fri 13 Nov (in 6 days)", "Sun 1 Nov (3 days ago)"
static void hbDayLabel(const HbDay* d, char* out, int osz) {
  char dt[24];
  if (d->off > 300 || d->off < -300) snprintf(dt, sizeof(dt), "%.3s %d %.3s %d", HB_DAYS[d->wday], d->day, HB_MONTHS[d->mon - 1], d->year);
  else snprintf(dt, sizeof(dt), "%.3s %d %.3s", HB_DAYS[d->wday], d->day, HB_MONTHS[d->mon - 1]);
  if (d->off == 1) snprintf(out, osz, "Tomorrow (%s)", dt);
  else if (d->off == -1) snprintf(out, osz, "Yesterday (%s)", dt);
  else if (d->off > 0) snprintf(out, osz, "%s (in %d days)", dt, d->off);
  else snprintf(out, osz, "%s (%d days ago)", dt, -d->off);
}

// ---------------------------------------------------------------------------------------------------------------
// time, date and daylight

static HB_NOINLINE void hbNoClock(HbCtx* H) {
  hbMsg(&H->o, "My clock isn't set, so I can't tell the time.");
  hbMsg(&H->o, "In SE Qld sunrise is about 4:40 to 6:30 am and sunset about 4:55 to 6:35 pm, depending on the season.");
}

static HB_NOINLINE int hbDoTimeDate(HbCtx* H) {
  if (!H->clk.ok) { hbNoClock(H); return H->o.n; }
  HbDay td;
  if (hbDayInfo(H, &td)) {   // "what is the date tomorrow", "what day is it on 25 December"
    char r[14], s[14];
    hbFmtClock(td.rise, r, sizeof(r));
    hbFmtClock(td.set, s, sizeof(s));
    if (td.off == 1) hbMsg(&H->o, "Tomorrow is %s %d %s %d.", HB_DAYS[td.wday], td.day, HB_MONTHS[td.mon - 1], td.year);
    else if (td.off == -1) hbMsg(&H->o, "Yesterday was %s %d %s %d.", HB_DAYS[td.wday], td.day, HB_MONTHS[td.mon - 1], td.year);
    else if (td.off > 0) hbMsg(&H->o, "In %d days it's %s %d %s %d.", td.off, HB_DAYS[td.wday], td.day, HB_MONTHS[td.mon - 1], td.year);
    else hbMsg(&H->o, "%d days ago it was %s %d %s %d.", -td.off, HB_DAYS[td.wday], td.day, HB_MONTHS[td.mon - 1], td.year);
    hbMsg(&H->o, "Sunrise is about %s and sunset about %s that day (SE Qld).", r, s);
    return H->o.n;
  }
  char t[14], r[14], s[14];
  hbFmtClock(H->clk.mins, t, sizeof(t));
  hbFmtClock(H->clk.rise, r, sizeof(r));
  hbFmtClock(H->clk.set, s, sizeof(s));
  hbMsg(&H->o, "It's %s %d %s %d, %s (my clock).", HB_DAYS[H->clk.wday], H->clk.day, HB_MONTHS[H->clk.mon - 1], H->clk.year, t);
  hbMsg(&H->o, "Sunrise is about %s and sunset about %s today (SE Qld).", r, s);
  return H->o.n;
}

static HB_NOINLINE int hbDoSun(HbCtx* H) {
  if (!H->clk.ok) { hbNoClock(H); return H->o.n; }
  HbDay td;
  if (hbDayInfo(H, &td)) {   // "!sunrise tomorrow", "sunset on Friday", "sunrise 25 December"
    char r[14], s[14], fl[14], ll[14], dl[20], lab[44];
    hbFmtClock(td.rise, r, sizeof(r));
    hbFmtClock(td.set, s, sizeof(s));
    hbFmtClock(td.rise - 25, fl, sizeof(fl));
    hbFmtClock(td.set + 25, ll, sizeof(ll));
    hbFmtMin(td.set - td.rise, dl, sizeof(dl));
    hbDayLabel(&td, lab, sizeof(lab));
    hbMsg(&H->o, "%s: sunrise about %s, sunset about %s.", lab, r, s);
    hbMsg(&H->o, "First light about %s, last light about %s. About %s of daylight.", fl, ll, dl);
    return H->o.n;
  }
  char r[14], s[14], x[14], d[20];
  hbFmtClock(H->clk.rise, r, sizeof(r));
  hbFmtClock(H->clk.set, s, sizeof(s));
  hbMsg(&H->o, "Today sunrise is about %s and sunset about %s.", r, s);
  int m = H->clk.mins;
  if (m < H->clk.rise - 25) {
    hbFmtClock(H->clk.rise - 25, x, sizeof(x));
    hbMsg(&H->o, "It's still dark. First light is about %s.", x);
  } else if (m < H->clk.set) {
    hbFmtMin(H->clk.set - m, d, sizeof(d));
    hbFmtClock(H->clk.set - 30, x, sizeof(x));
    hbMsg(&H->o, "About %s of daylight left. Aim to be off the track by %s.", d, x);
  } else {
    hbMsg(&H->o, "It's after sunset. Use a head torch and stay on the track.");
  }
  return H->o.n;
}

// minutes a walk is expected to take for this person: the listed upper time, scaled by their pace
static int hbNeedMin(const HikePerson* p, const HikeInfo* inf) {
  if (inf->thi < 0) return -1;
  int m = inf->thi;
  if (p->pace_pct) m = m * p->pace_pct / 100;
  return m;
}

// one message about the daylight for a walk of need minutes starting at 'start' (local minutes)
static HB_NOINLINE void hbDaylightVerdict(HbCtx* H, int start, int need) {
  const HikeClock* k = &H->clk;
  char s[14], l[14], r[14], f[14];
  hbFmtClock(k->set, s, sizeof(s));
  if (start < k->rise - 25) {
    hbFmtClock(k->rise, r, sizeof(r));
    hbMsg(&H->o, "It's still dark: sunrise is about %s. Wait for light unless you have a head torch and the experience.", r);
    return;
  }
  if (start >= k->set) {
    hbMsg(&H->o, "That's after sunset (about %s). Only go with a head torch and a spare, and tell someone.", s);
    return;
  }
  if (need < 0) {
    hbFmtClock(k->set - 30, l, sizeof(l));
    hbMsg(&H->o, "Sunset is about %s, so aim to be back by %s.", s, l);
    return;
  }
  int fin = start + need;
  hbFmtClock(fin, f, sizeof(f));
  if (fin <= k->set - 30) {
    hbMsg(&H->o, "Back by about %s. Sunset is about %s, so you have plenty of daylight.", f, s);
  } else if (fin <= k->set) {
    hbMsg(&H->o, "Back by about %s, close to sunset (%s). Carry a head torch just in case.", f, s);
  } else {
    int latest = k->set - need - 30;
    if (latest > start) {
      hbFmtClock(latest, l, sizeof(l));
      hbMsg(&H->o, "You'd be back about %s, after sunset (%s). Start by %s, or carry a head torch.", f, s, l);
    } else {
      hbMsg(&H->o, "You'd be back about %s, after sunset (%s). Bring a head torch and a spare, or save it for earlier.", f, s);
    }
  }
}

static HB_NOINLINE int hbDoStartAdvice(HbCtx* H, int t, int dur_min) {
  if (!H->clk.ok) {
    hbMsg(&H->o, "I can't see the time (my clock isn't set). Start early so you're back well before sunset.");
    hbMsg(&H->o, "SE Qld sunset is about 4:55 pm in winter to 6:35 pm in summer. Allow the listed time plus rests.");
    return H->o.n;
  }
  HbDay td;
  if (hbDayInfo(H, &td)) {   // "when should I start tomorrow", "what time should I leave on Saturday"
    int need = dur_min;
    char lab[44], r[14], s[14], d[20], x[14];
    if (t >= 0) {
      HikeInfo inf;
      hbParseInfo(TRAILS[t].info, &inf);
      need = hbNeedMin(H->who, &inf);
      if (need >= 0) {
        hbFmtMin(need, d, sizeof(d));
        hbMsg(&H->o, "%s takes %s%s.", TRAILS[t].name, inf.tapprox ? "about " : "up to ", d);
      } else {
        hbMsg(&H->o, "I don't have a time for %s.", TRAILS[t].name);
      }
    } else if (need >= 0) {
      hbFmtMin(need, d, sizeof(d));
      hbMsg(&H->o, "For a %s walk:", d);
    }
    hbDayLabel(&td, lab, sizeof(lab));
    hbFmtClock(td.rise, r, sizeof(r));
    hbFmtClock(td.set, s, sizeof(s));
    hbMsg(&H->o, "%s: sunrise about %s, sunset about %s.", lab, r, s);
    if (need < 0) {
      hbFmtClock(td.set - 30, x, sizeof(x));
      hbMsg(&H->o, "Aim to be off the track by %s. Tell me the trail or how long you'll walk and I'll work out a start time.", x);
    } else {
      int latest = td.set - need - 30;
      if (latest <= td.rise - 25) {
        hbFmtClock(td.rise - 25, x, sizeof(x));
        hbMsg(&H->o, "That's a long day: even starting at first light (%s) you'd finish near or after dark. Carry a head torch.", x);
      } else {
        hbFmtClock(latest, x, sizeof(x));
        hbFmtClock(td.set - 30, r, sizeof(r));
        hbMsg(&H->o, "Latest start is %s, to be back by about %s (half an hour before sunset).", x, r);
      }
    }
    return H->o.n;
  }
  char tn[14];
  hbFmtClock(H->clk.mins, tn, sizeof(tn));
  int need = dur_min;
  if (t >= 0) {
    HikeInfo inf;
    hbParseInfo(TRAILS[t].info, &inf);
    need = hbNeedMin(H->who, &inf);
    char d[20];
    if (need >= 0) {
      hbFmtMin(need, d, sizeof(d));
      hbMsg(&H->o, "%s takes %s%s. It's %s now.", TRAILS[t].name, inf.tapprox ? "about " : "up to ", d, tn);
    } else {
      hbMsg(&H->o, "I don't have a time for %s. It's %s now.", TRAILS[t].name, tn);
    }
  } else if (need >= 0) {
    char d[20];
    hbFmtMin(need, d, sizeof(d));
    hbMsg(&H->o, "For a %s walk, starting now (%s):", d, tn);
  } else {
    hbMsg(&H->o, "It's %s now. Tell me the trail, or how long you'll walk, and I'll work out a finish time.", tn);
  }
  hbDaylightVerdict(H, H->clk.mins, need);
  return H->o.n;
}

// glow worms: they only show in full darkness, about half an hour after sunset
static HB_NOINLINE int hbDoGlow(HbCtx* H) {
  if (!H->clk.ok) return -1;
  HbDay td;
  if (hbDayInfo(H, &td)) {   // glow worms on another day
    char s[14], g[14], x[14], lab[44];
    hbFmtClock(td.set, s, sizeof(s));
    hbFmtClock(td.set + 35, g, sizeof(g));
    hbFmtClock(td.set + 25, x, sizeof(x));
    hbDayLabel(&td, lab, sizeof(lab));
    hbMsg(&H->o, "%s: sunset about %s, so glow worms show in full dark from about %s.", lab, s, g);
    hbMsg(&H->o, "Natural Bridge Circuit takes about 1 hr. Arrive about %s with a head torch, and check parks.qld.gov.au.", x);
    return H->o.n;
  }
  int from = H->clk.set + 35;
  char s[14], g[14], x[14];
  hbFmtClock(H->clk.set, s, sizeof(s));
  hbFmtClock(from, g, sizeof(g));
  int m = H->clk.mins;
  if (m < H->clk.set - 20) {
    hbFmtClock(from - 10, x, sizeof(x));
    hbMsg(&H->o, "Too early for glow worms: they show in full dark, from about %s. Sunset is about %s.", g, s);
    hbMsg(&H->o, "Natural Bridge Circuit takes about 1 hr. Arrive about %s with a head torch, and check parks.qld.gov.au.", x);
  } else if (m < from) {
    hbMsg(&H->o, "Nearly time. Sunset was about %s and glow worms show from about %s.", s, g);
    hbMsg(&H->o, "Take a head torch for the track, then use a dim or red light at the cave. No flash.");
  } else {
    hbMsg(&H->o, "It's dark, so glow worms should be showing. Use a dim or red light, no flash photos.");
    hbMsg(&H->o, "Stay on the track, don't touch the worms or the walls, go with a friend and allow about 1 hr.");
  }
  return H->o.n;
}

// ---------------------------------------------------------------------------------------------------------------
// hike timer

static HB_NOINLINE void hbTimerReminder(HbCtx* H) {
  static const char* const v[] = {
    "Tell someone your plan and carry a PLB. I can't raise an alarm if you're overdue.",
    "Leave your plan with someone and carry a PLB. I can't alert anyone if you don't finish.",
  };
  hbMsg(&H->o, "%s", v[(H->c->seed >> 3) & 1]);
}

static HB_NOINLINE void hbOffTrailReminder(HbCtx* H) {
  hbMsg(&H->o, "Off track is easy to get lost on: carry a map or GPS and a PLB. I can't raise an alarm if you're overdue.");
}

// t_in: a trail number, HT_OFFTRAIL, HT_UNKNOWN or HT_NONE. assumed: it is the person's last hike, not named this time.
static HB_NOINLINE int hbDoStart(HbCtx* H, int t_in, bool assumed, bool confirmed = false) {
  if (!H->clk.ok) {
    hbMsg(&H->o, "My clock isn't set, so I can't time your hike. Note your start time yourself.");
    hbTimerReminder(H);
    return H->o.n;
  }
  HikePerson* p = H->who;
  if (p == &g_hike_temp) {   // every slot holds a running timer: this one could not be kept
    hbMsg(&H->o, "My timers are full, so I can't time your hike. Note your start time yourself.");
    hbTimerReminder(H);
    return H->o.n;
  }
  // a timer is already running and it is not brand new: ask before throwing it away (it may be a multi-day hike)
  if (p->t_start && !confirmed && H->c->now_utc > p->t_start && (H->c->now_utc - p->t_start) >= 600) {
    char e[24];
    hbFmtMin((int)((H->c->now_utc - p->t_start) / 60), e, sizeof(e));
    hbMsg(&H->o, "You have a timer running for %s (%s so far). Drop it and start a new one? Say yes or no.",
          p->t_trail >= 0 ? TRAILS[p->t_trail].name : "an unlisted hike", e);
    p->ask = HA_RESTART;
    p->ask_a = (int16_t)((t_in + 8) | (assumed ? 0x4000 : 0));
    return H->o.n;
  }
  int t = t_in;
  char tn[14];
  hbFmtClock(H->clk.mins, tn, sizeof(tn));
  char prev[40] = "";
  if (p->t_start && confirmed) {
    snprintf(prev, sizeof(prev), " (replaced your old timer)");
  } else if (p->t_start) {
    char pc[14];
    long ps = ((long)p->t_start + HIKE_TZ_SECS) % 86400L;
    hbFmtClock((int)(ps / 60), pc, sizeof(pc));
    snprintf(prev, sizeof(prev), " (restarted, was %s)", pc);
  }
  p->t_start = H->c->now_utc;
  p->t_trail = (int16_t)t;
  p->t_mid = 0;
  p->t_dir = HD_NONE;
  p->t_ckn = 0;
  if (t != HT_NONE) p->last_trail = (int16_t)t;
  p->flags &= ~HP_AWAIT_DUR;
  bool multi = hbHas(H->padded, "multi day;multiday;overnight;overnighter;two days;three days;four days;five days;2 days;3 days;4 days;5 days;"
                                "couple of days;few days;several days;over the weekend;all weekend;a week;for days;two day;three day;2 day;3 day");
  if (multi) p->flags |= HP_MULTIDAY;
  else p->flags &= ~HP_MULTIDAY;
  bool guess = (assumed && t != HT_NONE) || t == HT_UNKNOWN;   // an assumed hike, or a name I don't know: a correction is welcome
  if (guess) p->flags |= HP_ASSUMED;
  else p->flags &= ~HP_ASSUMED;
  const char* same = (assumed && t != HT_NONE) ? " (same as last time)" : "";
  int need = -1;
  if (t >= 0) {
    HikeInfo inf;
    hbParseInfo(TRAILS[t].info, &inf);
    need = hbNeedMin(p, &inf);
    char d[20];
    if (need >= 0) {
      hbFmtMin(need, d, sizeof(d));
      hbMsg(&H->o, "Timer started %s on %s%s%s. Allow %s%s.", tn, TRAILS[t].name, prev, same, inf.tapprox ? "about " : "up to ", d);
    } else {
      hbMsg(&H->o, "Timer started %s on %s%s%s. I don't have a listed time for it.", tn, TRAILS[t].name, prev, same);
    }
  } else if (t == HT_OFFTRAIL) {
    hbMsg(&H->o, "Timer started %s%s for your off-trail hike%s. I have no listed time, so I'll just time it.", tn, prev, same);
  } else if (t == HT_UNKNOWN) {
    hbMsg(&H->o, "Timer started %s%s%s. I don't have that hike listed, so I'll just time it.", tn, prev, same);
  } else {
    hbMsg(&H->o, "Timer started %s%s. Which trail are you on? Tell me and I'll compare your time later.", tn, prev);
  }
  if (multi) hbMsg(&H->o, "A multi-day hike: I'll keep this timer for up to 7 days.");
  else if (guess && H->o.n <= 1) hbMsg(&H->o, "Not right? Name the trail, or say off trail.");
  bool glow = hbHas(H->padded, "glow worm;glow worms;glowworm;glowworms");
  if (glow && (t < 0 || hbIsGlowTrail(t))) {
    hbDoGlow(H);
  } else {
    hbDaylightVerdict(H, H->clk.mins, need);
  }
  if (t == HT_OFFTRAIL) hbOffTrailReminder(H);
  else hbTimerReminder(H);
  return H->o.n;
}

static HB_NOINLINE void hbExplainElapsed(HbCtx* H, int elapsed, int t, bool from_clock, bool brief = false) {
  char e[20];
  hbFmtMin(elapsed, e, sizeof(e));
  HikePerson* p = H->who;
  static const char* const praise[] = {"Great work", "Nice one", "Well done"};
  const char* pr = praise[(H->c->seed >> 5) % 3];
  if (t == HT_OFFTRAIL) {
    hbMsg(&H->o, "%s! %s for your off-trail hike%s. No listed time to compare it with.", pr, e,
          from_clock ? " (breaks included)" : "");
    return;
  }
  if (t == HT_UNKNOWN) {
    hbMsg(&H->o, "%s, that took %s%s. I don't have that hike listed, so there's no time to compare it with.", pr, e,
          from_clock ? " (breaks included)" : "");
    return;
  }
  if (t < 0) {
    hbMsg(&H->o, "%s, that took %s%s. Tell me which trail it was and I'll compare it with the listed time.", pr, e,
          from_clock ? " (breaks included)" : "");
    return;
  }
  HikeInfo inf;
  hbParseInfo(TRAILS[t].info, &inf);
  char cmp[80] = "";
  if (inf.tlo >= 0) {
    char lt[20];
    if (elapsed < inf.tlo * 95 / 100) {
      hbFmtMin(inf.tlo - elapsed, lt, sizeof(lt));
      snprintf(cmp, sizeof(cmp), "about %s quicker than the %s listed", lt, inf.ft);
    } else if (elapsed > inf.thi * 105 / 100) {
      hbFmtMin(elapsed - inf.thi, lt, sizeof(lt));
      snprintf(cmp, sizeof(cmp), "about %s longer than the %s listed", lt, inf.ft);
    } else {
      snprintf(cmp, sizeof(cmp), "in line with the %s listed", inf.ft);
    }
  }
  if (cmp[0]) hbMsg(&H->o, "%s! %s in %s, %s.", pr, TRAILS[t].name, e, cmp);
  else hbMsg(&H->o, "%s! %s in %s.", pr, TRAILS[t].name, e);
  // speed
  if (!brief && inf.dist100 >= 50 && elapsed >= 5) {
    int kmh100 = inf.dist100 * 60 / elapsed;
    char dk[14];
    hbFmtKm(inf.dist100, dk, sizeof(dk));
    hbMsg(&H->o, "That's about %d.%d km/h over the listed %s%s.", kmh100 / 100, (kmh100 % 100) / 10, dk,
          from_clock ? ", breaks included" : "");
  }
  // learn the pace
  if (inf.thi > 0 && elapsed >= 5 && elapsed <= 16 * 60) {
    int mid = (inf.tlo + inf.thi) / 2;
    if (mid > 0) {
      int pct = elapsed * 100 / (inf.thi);   // against the upper listed time, which is what is predicted from
      if (pct > 400) pct = 400;
      if (pct < 20) pct = 20;
      p->pace_pct = p->pace_pct ? (uint16_t)((p->pace_pct + pct) / 2) : (uint16_t)pct;
      if (p->pace_n < 255) p->pace_n++;
      hbMsg(&H->o, "Pace updated: for a 2h walk I now expect you to take about %d min.", 120 * p->pace_pct / 100);
    }
  }
}

// t_in: the hike named in this message (a trail number, HT_OFFTRAIL, HT_UNKNOWN) or HT_NONE.
// A running timer is finished as the hike it was started on, never as "the last trail they talked about".
static HB_NOINLINE int hbDoFinish(HbCtx* H, int t_in) {
  HikePerson* p = H->who;
  int dur = hbParseDuration(H->norm);
  if (p->t_start && H->clk.ok && dur < 0) {
    long el = (long)H->c->now_utc - (long)p->t_start;
    int elapsed = el < 0 ? 0 : (int)(el / 60);
    int t = t_in != HT_NONE ? t_in : p->t_trail;
    p->flags &= ~(HP_ASSUMED | HP_OFFTRAIL);
    uint32_t mid = p->t_mid;
    uint8_t dir = p->t_dir;
    uint32_t start = p->t_start;
    if (elapsed > (int)(hikeTimerLimit(p) / 60)) {
      char e[20];
      hbFmtMin(elapsed, e, sizeof(e));
      hbMsg(&H->o, "That timer has run %s, so it was probably left on. Say I am starting now next time.", e);
      p->t_start = 0;
      p->t_trail = HT_NONE;
      p->t_mid = 0;
      p->t_dir = HD_NONE;
      p->t_ckn = 0;
      p->flags &= ~HP_MULTIDAY;
      return H->o.n;
    }
    p->t_start = 0;
    p->t_trail = HT_NONE;
    p->t_mid = 0;
    p->t_dir = HD_NONE;
    p->t_ckn = 0;
    p->flags &= ~HP_MULTIDAY;
    if (t != HT_NONE) p->last_trail = (int16_t)t;
    bool split = mid > start && dir != HD_NONE && (long)(mid - start) / 60 >= 1 && (long)(mid - start) / 60 < elapsed;
    uint16_t usual = p->pace_pct;   // their pace before this hike
    hbExplainElapsed(H, elapsed, t, true, split);
    if (split) {   // how the two halves went
      int first = (int)((mid - start) / 60);
      char a1[24], a2[24], tt[24];
      hbFmtMin(first, a1, sizeof(a1));
      hbFmtMin(elapsed - first, a2, sizeof(a2));
      hbFmtMin(elapsed, tt, sizeof(tt));
      if (dir == HD_DOWN) hbMsg(&H->o, "Up in %s, back down in %s, %s in total.", a1, a2, tt);
      else if (dir == HD_UP) hbMsg(&H->o, "Down in %s, back up in %s, %s in total.", a1, a2, tt);
      else hbMsg(&H->o, "First half %s, second half %s, %s in total.", a1, a2, tt);
    }
    if (elapsed >= 5 && H->c->self.have) {   // the tally, and a cheer
      int dist = -1;
      bool quicker = false;
      if (t >= 0) {
        HikeInfo ti;
        hbParseInfo(TRAILS[t].info, &ti);
        dist = ti.dist100;
        quicker = usual && ti.thi > 0 && elapsed * 100 / ti.thi + 5 < usual;
      }
      char name[CHAT_NAME_MAX + 8], msg[BOT_MSG_MAX + 1];
      chatCleanName(H->c->sender, H->c->slen, name);
      lcTally(chatHash(name, (int)strlen(name)), H->c->self.uptime_s, dist, quicker, name, msg, sizeof(msg));
      if (H->o.n < BOT_Q_MAX - 1) hbMsg(&H->o, "%s", msg);   // (the last message is kept for "How was it?")
    }
    if (elapsed >= 20 && H->o.n < BOT_Q_MAX) {   // how was it? (the answer is remembered and used when suggesting walks)
      hbMsg(&H->o, "How was it?");
      p->ask = HA_HOWWAS;
      p->ask_a = (int16_t)(t + 8);
    }
    return H->o.n;
  }
  if (dur >= 0 && dur <= ((p->flags & HP_MULTIDAY) || t_in < 0 ? 7 * 24 * 60 : 16 * 60)) {   // they told us how long they were out
    int t = t_in != HT_NONE ? t_in : (p->t_trail != HT_NONE ? p->t_trail : p->last_trail);
    p->t_start = 0;
    p->t_trail = HT_NONE;
    p->t_mid = 0;
    p->t_dir = HD_NONE;
    p->t_ckn = 0;
    p->flags &= ~(HP_AWAIT_DUR | HP_ASSUMED | HP_OFFTRAIL | HP_MULTIDAY);
    if (t != HT_NONE) p->last_trail = (int16_t)t;
    hbExplainElapsed(H, dur, t, false);
    if (dur >= 20 && H->o.n < BOT_Q_MAX) {
      hbMsg(&H->o, "How was it?");
      p->ask = HA_HOWWAS;
      p->ask_a = (int16_t)(t + 8);
    }
    return H->o.n;
  }
  p->flags |= HP_AWAIT_DUR;
  hbMsg(&H->o, "I don't have a start time for you. How long were you out? Say something like 2 hours.");
  return H->o.n;
}

// ---------------------------------------------------------------------------------------------------------------
// finishing needs a yes, and checkpoints on the way ("I made it to the top", "halfway", "I'm at the bottom")

// Are you finished? Only when a timer is running; with no timer there is nothing to stop, so the old question (how long were you out) is asked.
static HB_NOINLINE int hbAskFinish(HbCtx* H, int t_in) {
  HikePerson* p = H->who;
  if (!(p->t_start && H->clk.ok && hbParseDuration(H->norm) < 0)) return hbDoFinish(H, t_in);
  long el = (long)H->c->now_utc - (long)p->t_start;
  char e[24];
  hbFmtMin(el < 0 ? 0 : (int)(el / 60), e, sizeof(e));
  hbMsg(&H->o, "Are you finished? You're %s in so far. Say yes to stop the timer.", e);
  p->ask = HA_FINISH;
  p->ask_a = (int16_t)t_in;
  return H->o.n;
}

// 1 = yes, 2 = no, 0 = not an answer
static int hbYesNo(HbCtx* H) {
  if (hbWordCount(H->norm) > 6) return 0;
  if (hbHas(H->padded, "no;nope;nah;not yet;not finished;not done;keep it;keep going;keep it going;still going;still walking;cancel;do not")) return 2;
  if (hbHas(H->padded, "yes;yeah;yep;yup;sure;ok;okay;correct;finished;finish;done;stop;stop it;yes please;do it;go ahead;drop it;start it;i am finished;i am done"))
    return 1;
  return 0;
}

// which kind of walk a trail is, from how its distance is listed
#define HK_RETURN  0
#define HK_CIRCUIT 1
#define HK_ONEWAY  2
static int hbKindOf(const HikeInfo* inf) {
  if (strstr(inf->f0, "circuit") || strstr(inf->f0, "loop")) return HK_CIRCUIT;
  if (strstr(inf->f0, "one way") || strstr(inf->f0, "one-way")) return HK_ONEWAY;
  return HK_RETURN;
}

// Is this message "I made it to the top / halfway / I'm at the bottom"? Returns HD_* or -1.
static HB_NOINLINE int hbCkDir(HbCtx* H, bool timer_running) {
  if (hbWordCount(H->norm) > 16) return -1;
  bool strong = hbHas(H->padded, "made it to;made it up;made it down;made it halfway;made it half way;reached;i made it;we made it;got to the;i got to;we got to;"
                                 "finally reached;just reached;just got to;finally made it;we have made it;i have made it;i have reached;we have reached");
  bool weak = timer_running && hbHas(H->padded, "i am at;we are at;i am on;we are on;now at;now on;at the;on the;standing on;i am here;we are here;on top");
  bool top = hbHas(H->padded, "top;summit;peak;ridge;ridgeline;lookout;crest;trig;trig point;high point;on top");
  bool bot = hbHas(H->padded, "bottom;base;valley floor;valley;creek;rock pool;gorge;riverbed;river;pool;foot of the track;foot of the trail");
  bool mid = hbHas(H->padded, "halfway;half way;midway;turnaround;turning around;turn around;turning back;heading back;head back;on my way back;"
                              "on the way back;the falls;the waterfall;the junction;the saddle;the cave;the campsite;the hut;the lake;the end of the track;"
                              "the end of the trail;the end of the walk;the end");
  bool half = hbHas(H->padded, "halfway;half way;midway;turning around;turning back;heading back;head back;on my way back;on the way back");
  if (half && !timer_running && !strong) return -1;   // "heading back" with no timer and no arrival is just chat
  if (!(strong || weak || (half && timer_running))) return -1;
  if (top && !bot) return HD_DOWN;
  if (bot && !top) return HD_UP;
  if (top || bot || mid) return HD_MID;
  return -1;
}

// "Up in 1 hr 20 min. Allow about 1 hr 20 min back ...": the reply to a checkpoint. elapsed = minutes since the start (or as told).
static HB_NOINLINE void hbCkReply(HbCtx* H, int elapsed, int dir, int t, bool multi) {
  char e[24];
  hbFmtMin(elapsed, e, sizeof(e));
  HikeInfo inf;
  bool listed = t >= 0;
  int kind = HK_RETURN, tlo = -1, thi = -1;
  if (listed) {
    hbParseInfo(TRAILS[t].info, &inf);
    kind = hbKindOf(&inf);
    tlo = inf.tlo;
    thi = inf.thi;
  }
  static const char* const praise[] = {"Great work", "Nice one", "Well done"};
  const char* pr = praise[(H->c->seed >> 5) % 3];
  char cmp[48] = "";
  if (dir == HD_MID && listed && kind == HK_RETURN && tlo > 0 && elapsed >= 5) {   // halfway out and back: compare with half the listed time
    int exp = (tlo + thi) / 4;
    if (exp > 0) {
      if (elapsed > exp * 115 / 100) snprintf(cmp, sizeof(cmp), ", a bit slower than the listed pace");
      else if (elapsed < exp * 85 / 100) snprintf(cmp, sizeof(cmp), ", quicker than the listed pace");
      else snprintf(cmp, sizeof(cmp), ", right on the listed pace");
    }
  }
  if (dir == HD_DOWN) hbMsg(&H->o, "%s! Up in %s%s.", pr, e, cmp);
  else if (dir == HD_UP) hbMsg(&H->o, "%s! Down in %s%s.", pr, e, cmp);
  else hbMsg(&H->o, "%s! %s so far%s.", pr, e, cmp);
  if (multi) return;   // a multi-day hike: no daylight sums for one day

  // how long to get back, always on the careful side. The listed time left over is used when it is longer.
  int rem = (thi > 0) ? thi - elapsed : -1;
  int est;
  const char* note = "";
  if (kind == HK_ONEWAY) {
    est = rem > 0 ? rem : elapsed / 2;
  } else if (kind == HK_CIRCUIT) {
    est = rem > 0 ? rem : elapsed;
    if (dir == HD_UP && elapsed * 13 / 10 > est) est = elapsed * 13 / 10;
  } else {
    est = elapsed;                                    // back at least as long as the way out
    if (dir == HD_UP) est = elapsed * 13 / 10;        // the way back is the climb
    if (rem > est) est = rem;
  }
  if (est < 5) est = 5;
  if (dir == HD_UP) note = " The climb is at the end, so go steady.";
  else if (dir == HD_DOWN) note = " Downhills can be slow on tired legs.";
  char a[24];
  hbFmtMin(est, a, sizeof(a));
  if (kind == HK_ONEWAY) hbMsg(&H->o, "Allow about %s to go.%s", a, note);
  else hbMsg(&H->o, "Allow about %s back.%s", a, note);
  if (H->clk.ok) hbDaylightVerdict(H, H->clk.mins, est);
}

static HB_NOINLINE int hbCheckpoint(HbCtx* H, int dir) {
  HikePerson* P = H->who;
  if (P->t_start && H->clk.ok) {
    long el = (long)H->c->now_utc - (long)P->t_start;
    int elapsed = el < 0 ? 0 : (int)(el / 60);
    int t = P->t_trail;
    P->t_mid = H->c->now_utc;
    P->t_dir = (uint8_t)dir;
    if (P->t_ckn < 255) P->t_ckn++;
    if (t >= 0 && dir != HD_MID) {
      HikeInfo inf;
      hbParseInfo(TRAILS[t].info, &inf);
      if (hbKindOf(&inf) == HK_ONEWAY) {   // the top is the end of a one-way walk
        hbMsg(&H->o, "You made it! Is that the end of the walk? Say yes and I'll stop the timer.");
        P->ask = HA_FINISH;
        P->ask_a = (int16_t)t;
        return H->o.n;
      }
    }
    hbCkReply(H, elapsed, dir, t, (P->flags & HP_MULTIDAY) != 0);
    return H->o.n;
  }
  // no timer: use the hike we were talking about, or ask which one
  int t = P->last_trail;
  if (t >= 0) {
    hbMsg(&H->o, "Great work! I'll take it you mean the %s. How long did it take to get there?", TRAILS[t].name);
    P->ask = HA_CKDUR;
    P->ask_a = (int16_t)((t + 8) | (dir << 8));
    return H->o.n;
  }
  hbMsg(&H->o, "Great work! Which hike is that?");
  P->ask = HA_CKTRAIL;
  P->ask_a = (int16_t)dir;
  return H->o.n;
}

// how a hike went: HFB_* or 0
static int hbFeedbackKind(const char* padded) {
  if (hbHas(padded, "steep;stairs;climb;hills;uphill;killer climb")) return HFB_STEEP;
  if (hbHas(padded, "hard;tough;difficult;exhausting;brutal;gruelling;grueling;long;too long;wrecked")) return HFB_HARD;
  if (hbHas(padded, "crowded;busy;packed;too many people;full of people;people everywhere")) return HFB_CROWDED;
  if (hbHas(padded, "wet;muddy;slippery;rain;raining;leeches;boggy")) return HFB_WET;
  if (hbHas(padded, "easy;too easy;gentle;flat;relaxing;relaxed;stroll")) return HFB_EASY;
  if (hbHas(padded, "short;quick;too short")) return HFB_SHORT;
  if (hbHas(padded, "loved;love;great;amazing;awesome;beautiful;fantastic;brilliant;best;ripper;stunning;gorgeous;wonderful;fun;good;lovely;excellent;superb"))
    return HFB_LOVED;
  if (hbHas(padded, "ok;okay;alright;fine;decent;not bad;average;so so;meh")) return HFB_OK;
  return 0;
}

// ---------------------------------------------------------------------------------------------------------------
// moon and meteor showers (worked out from the clock, for South East Queensland; times are approximate)

#define HB_RAD 0.017453292519943295

static double hbRev(double x) {   // an angle in degrees, brought into 0 to 360
  long k = (long)(x / 360.0);
  x -= (double)k * 360.0;
  if (x < 0) x += 360.0;
  return x;
}
static float hbSin(double deg) { return sinf((float)(hbRev(deg) * HB_RAD)); }
static float hbCos(double deg) { return cosf((float)(hbRev(deg) * HB_RAD)); }

struct HbMoon {
  float elong;      // how far the moon is ahead of the sun, 0 to 360 degrees (0 new, 180 full)
  float ra, dec;    // the moon's position in degrees
};

// the moon's position and phase at a UTC time (low-precision lunar theory: about 0.1 degree, plenty for phase and
// rise/set to within a few minutes)
static HB_NOINLINE void hbMoonAt(long utc, HbMoon* m) {
  double d = (double)(utc - 946598400L) / 86400.0;   // days since 1999-12-31 00:00 UTC
  double N = 125.1228 - 0.0529538083 * d;
  double w = 318.0634 + 0.1643573223 * d;
  double Mm = 115.3654 + 13.0649929509 * d;
  double ws = 282.9404 + 4.70935e-5 * d;
  double Ms = 356.0470 + 0.9856002585 * d;
  const double e = 0.0549;
  // eccentric anomaly
  double E = Mm + (e / HB_RAD) * hbSin(Mm) * (1.0 + e * hbCos(Mm));
  for (int i = 0; i < 2; i++) E = E - (E - (e / HB_RAD) * hbSin(E) - Mm) / (1.0 - e * hbCos(E));
  double xv = 60.2666 * (hbCos(E) - e);
  double yv = 60.2666 * sqrtf(1.0f - (float)(e * e)) * hbSin(E);
  double v = atan2f((float)yv, (float)xv) / HB_RAD;
  double r = sqrtf((float)(xv * xv + yv * yv));
  double vw = v + w;
  double ci = 0.99597, si = 0.08968;   // cos and sin of the 5.1454 degree inclination
  double xh = r * (hbCos(N) * hbCos(vw) - hbSin(N) * hbSin(vw) * ci);
  double yh = r * (hbSin(N) * hbCos(vw) + hbCos(N) * hbSin(vw) * ci);
  double zh = r * hbSin(vw) * si;
  double lon = atan2f((float)yh, (float)xh) / HB_RAD;
  double lat = atan2f((float)zh, sqrtf((float)(xh * xh + yh * yh))) / HB_RAD;
  double Ls = ws + Ms, Lm = N + w + Mm;
  double D = Lm - Ls, F = Lm - N;
  lon += -1.274 * hbSin(Mm - 2 * D) + 0.658 * hbSin(2 * D) - 0.186 * hbSin(Ms) - 0.059 * hbSin(2 * Mm - 2 * D) -
         0.057 * hbSin(Mm - 2 * D + Ms) + 0.053 * hbSin(Mm + 2 * D) + 0.046 * hbSin(2 * D - Ms) + 0.041 * hbSin(Mm - Ms) -
         0.035 * hbSin(D) - 0.031 * hbSin(Mm + Ms) - 0.015 * hbSin(2 * F - 2 * D) + 0.011 * hbSin(Mm - 4 * D);
  lat += -0.173 * hbSin(F - 2 * D) - 0.055 * hbSin(Mm - F - 2 * D) - 0.046 * hbSin(Mm + F - 2 * D) + 0.033 * hbSin(F + 2 * D) +
         0.017 * hbSin(2 * Mm + F);
  double sun = Ls + 1.915 * hbSin(Ms) + 0.020 * hbSin(2 * Ms);   // the sun's longitude
  m->elong = (float)hbRev(lon - sun);
  // ecliptic to equatorial
  double ecl = 23.4393 - 3.563e-7 * d;
  double x = hbCos(lon) * hbCos(lat), y = hbSin(lon) * hbCos(lat), z = hbSin(lat);
  double ye = y * hbCos(ecl) - z * hbSin(ecl), ze = y * hbSin(ecl) + z * hbCos(ecl);
  m->ra = (float)hbRev(atan2f((float)ye, (float)x) / HB_RAD);
  m->dec = asinf((float)ze) / (float)HB_RAD;
}

static int hbMoonLitPct(float elong) {   // percent of the moon's face that is lit
  return (int)((1.0f - hbCos(elong)) * 50.0f + 0.5f);
}

static const char* hbMoonPhaseName(float e) {
  if (e < 12 || e >= 348) return "new moon";
  if (e < 84) return "waxing crescent";
  if (e <= 96) return "first quarter";
  if (e < 168) return "waxing gibbous";
  if (e <= 192) return "full moon";
  if (e < 264) return "waning gibbous";
  if (e <= 276) return "last quarter";
  return "waning crescent";
}

// the moon's height above the horizon (degrees) from the middle of SE Qld
#define HB_LAT (-27.6)
#define HB_LON (153.0)
static float hbMoonAlt(long utc) {
  HbMoon m;
  hbMoonAt(utc, &m);
  double gmst = 280.46061837 + 360.98564736629 * ((double)(utc - 946728000L) / 86400.0);
  double H = gmst + HB_LON - m.ra;
  float sa = hbSin(HB_LAT) * hbSin(m.dec) + hbCos(HB_LAT) * hbCos(m.dec) * hbCos(H);
  if (sa > 1) sa = 1;
  if (sa < -1) sa = -1;
  return asinf(sa) / (float)HB_RAD;
}

// local minutes since midnight of the moon's rise and set on the local day starting at midnight_utc (-1 = none that day)
static HB_NOINLINE void hbMoonRiseSet(long midnight_utc, int* rise, int* set) {
  *rise = *set = -1;
  const float h0 = 0.125f;   // the moon's centre is on the horizon when it is a little above it (parallax and refraction)
  float prev = hbMoonAlt(midnight_utc) - h0;
  for (int k = 1; k <= 72; k++) {
    long t = midnight_utc + (long)k * 1200L;
    float f = hbMoonAlt(t) - h0;
    if ((prev < 0) != (f < 0)) {
      float frac = prev / (prev - f);
      int mins = (int)(((long)(k - 1) * 1200L + (long)(frac * 1200.0f) + 30L) / 60L);
      if (mins > 1439) mins = 1439;
      if (prev < 0 && *rise < 0) *rise = mins;
      if (prev >= 0 && *set < 0) *set = mins;
    }
    prev = f;
  }
}

// the next time (UTC) the moon's elongation is `target` degrees (180 full, 0 new); a few hours in the past still counts
static HB_NOINLINE long hbMoonNext(long utc, float target) {
  long t = utc;
  for (int i = 0; i < 6; i++) {
    HbMoon m;
    hbMoonAt(t, &m);
    float diff = (float)hbRev((double)target - (double)m.elong);
    if (diff > 350.0f) diff -= 360.0f;
    t += (long)((double)diff / 12.19 * 86400.0);
  }
  return t;
}

// "Fri 30 Oct" for a UTC time, and how many local days away it is
static void hbFmtDay(long utc, long today_ld, char* out, int osz, int* days_away) {
  long ld = (utc + HIKE_TZ_SECS) / 86400L;
  int y, mo, dd;
  hbCivil(ld, &y, &mo, &dd);
  int wd = (int)((ld + 4) % 7);
  snprintf(out, osz, "%.3s %d %.3s", HB_DAYS[wd], dd, HB_MONTHS[mo - 1]);
  if (days_away) *days_away = (int)(ld - today_ld);
}

static HB_NOINLINE int hbDoMoon(HbCtx* H) {
  if (!H->clk.ok) {
    hbMsg(&H->o, "My clock isn't set, so I can't work out the moon.");
    return H->o.n;
  }
  long now = (long)H->c->now_utc;
  long today_ld = (now + HIKE_TZ_SECS) / 86400L;
  HbDay td;
  bool fut = hbDayInfo(H, &td);   // "moon tomorrow", "moonrise on Friday"
  if (fut) { today_ld = td.ld; now = td.ld * 86400L - HIKE_TZ_SECS + 20L * 3600L; }   // the evening of that day
  long midnight = today_ld * 86400L - HIKE_TZ_SECS;
  const char* when = fut ? "that day" : "today";
  HbMoon m;
  hbMoonAt(now, &m);
  if (fut) {
    char lab[44];
    hbDayLabel(&td, lab, sizeof(lab));
    hbMsg(&H->o, "%s: moon is %s, about %d%% lit.", lab, hbMoonPhaseName(m.elong), hbMoonLitPct(m.elong));
  } else {
    hbMsg(&H->o, "Moon: %s, about %d%% lit.", hbMoonPhaseName(m.elong), hbMoonLitPct(m.elong));
  }

  int rise, set;
  hbMoonRiseSet(midnight, &rise, &set);
  char rs[14], ss[14];
  char tl[100];
  if (rise >= 0) hbFmtClock(rise, rs, sizeof(rs));
  if (set >= 0) hbFmtClock(set, ss, sizeof(ss));
  if (rise >= 0 && set >= 0) {
    if (set < rise) snprintf(tl, sizeof(tl), "Moonset %s, moonrise %s %s.", ss, rs, when);
    else snprintf(tl, sizeof(tl), "Moonrise %s, moonset %s %s.", rs, ss, when);
  } else if (rise >= 0) {
    snprintf(tl, sizeof(tl), "Moonrise %s %s, no moonset until the next day.", rs, when);
  } else if (set >= 0) {
    snprintf(tl, sizeof(tl), "Moonset %s %s, no moonrise until the next day.", ss, when);
  } else {
    snprintf(tl, sizeof(tl), "No moonrise or moonset %s.", when);
  }
  long tf = hbMoonNext(now, 180.0f), tn = hbMoonNext(now, 0.0f);
  if (tn < now - 3600L * 12) tn = hbMoonNext(now + 86400L * 3, 0.0f);   // never report a new moon from yesterday
  char fs[20], ns[20];
  hbFmtDay(tf, today_ld, fs, sizeof(fs), NULL);
  hbFmtDay(tn, today_ld, ns, sizeof(ns), NULL);
  hbMsg(&H->o, "%s Full moon %s, new moon %s.", tl, fs, ns);
  return H->o.n;
}

struct HbShower {
  uint8_t mon, day;   // usual peak date (it moves by a day or so from year to year)
  uint8_t zhr;        // meteors an hour under perfect dark skies; far fewer are seen in practice
  const char* name;
  const char* note;
};

// showers worth watching from SE Qld
static const HbShower HB_SHOWERS[] = {
  {2, 8, 6, "Alpha Centaurids", "A few bright fireballs; best before dawn."},
  {4, 22, 18, "Lyrids", "The radiant is low in the north-east before dawn."},
  {5, 6, 50, "Eta Aquariids", "One of the best from here; watch in the 2 hours before dawn."},
  {7, 30, 25, "Southern Delta Aquariids", "Best after midnight."},
  {8, 12, 100, "Perseids", "The radiant stays very low from SE Qld, so you'll see far fewer."},
  {10, 21, 20, "Orionids", "Best after midnight to dawn."},
  {11, 5, 5, "Southern Taurids", "Few meteors, but some bright fireballs."},
  {11, 17, 15, "Leonids", "Best after midnight to dawn."},
  {12, 14, 120, "Geminids", "The best of the year: good from about 9 pm, best near midnight to 2 am."},
};
#define HB_NSHOWERS ((int)(sizeof(HB_SHOWERS) / sizeof(HB_SHOWERS[0])))

static int hbDayOfYear(int mon, int day) {   // 1 to 365 (leap days ignored)
  static const int cum[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
  return cum[mon - 1] + day;
}

static HB_NOINLINE int hbDoMeteors(HbCtx* H) {
  if (!H->clk.ok) {
    hbMsg(&H->o, "My clock isn't set, so I can't tell which meteor shower is next.");
    return H->o.n;
  }
  long now = (long)H->c->now_utc;
  long today_ld = (now + HIKE_TZ_SECS) / 86400L;
  int y = H->clk.year, mo = H->clk.mon, dd = H->clk.day;
  (void)y;
  int today = hbDayOfYear(mo, dd);
  // days from today to each shower's peak (wrapping past new year); a peak up to 2 days ago still counts as "now"
  int best = -1, best_delta = 9999;
  int delta[HB_NSHOWERS];
  for (int i = 0; i < HB_NSHOWERS; i++) {
    int dlt = hbDayOfYear(HB_SHOWERS[i].mon, HB_SHOWERS[i].day) - today;
    if (dlt < -2) dlt += 365;
    delta[i] = dlt;
    if (dlt < best_delta) { best_delta = dlt; best = i; }
  }
  const HbShower& sh = HB_SHOWERS[best];
  char when[24];
  snprintf(when, sizeof(when), "%d %.3s", sh.day, HB_MONTHS[sh.mon - 1]);
  if (best_delta <= 0 && best_delta >= -2) {
    hbMsg(&H->o, "The %s are at their peak around now (usual peak %s). Up to about %d an hour under perfect dark skies.", sh.name, when, sh.zhr);
  } else if (best_delta == 1) {
    hbMsg(&H->o, "Next meteor shower: the %s, peaking about tomorrow (%s). Up to about %d an hour under perfect dark skies.", sh.name, when, sh.zhr);
  } else {
    hbMsg(&H->o, "Next meteor shower: the %s, peaking about %s (in %d days). Up to about %d an hour under perfect dark skies.", sh.name,
          when, best_delta, sh.zhr);
  }
  // the moon that night (11 pm)
  long peak_ld = today_ld + (best_delta < 0 ? 0 : best_delta);
  long night = peak_ld * 86400L + 23L * 3600L - HIKE_TZ_SECS;
  HbMoon m;
  hbMoonAt(night, &m);
  int lit = hbMoonLitPct(m.elong);
  const char* mv = lit < 15 ? "dark skies, ideal" : (lit < 50 ? "some moonlight, face away from it" : "a bright moon will hide the fainter ones");
  hbMsg(&H->o, "Moon that night: about %d%% lit (%s). %s Get away from town lights.", lit, mv, sh.note);
  // the one after
  int nxt = -1, nxt_delta = 9999;
  for (int i = 0; i < HB_NSHOWERS; i++) {
    if (i == best) continue;
    if (delta[i] >= 0 && delta[i] < nxt_delta && delta[i] > best_delta) { nxt_delta = delta[i]; nxt = i; }
  }
  if (nxt < 0) {   // wrapped: the first one of the new year
    for (int i = 0; i < HB_NSHOWERS; i++) {
      if (i != best && (nxt < 0 || delta[i] < nxt_delta)) { nxt = i; nxt_delta = delta[i]; }
    }
  }
  if (nxt >= 0) hbMsg(&H->o, "After that: the %s, about %d %.3s.", HB_SHOWERS[nxt].name, HB_SHOWERS[nxt].day, HB_MONTHS[HB_SHOWERS[nxt].mon - 1]);
  return H->o.n;
}

// ---------------------------------------------------------------------------------------------------------------
// what to take

#define GB_SWIM   0x001
#define GB_NAV    0x002
#define GB_BIG    0x004
#define GB_SCRAM  0x008
#define GB_CREEK  0x010
#define GB_HOT    0x020
#define GB_COLD   0x040
#define GB_RAIN   0x080
#define GB_KIDS   0x100
#define GB_NIGHT  0x200

static HB_NOINLINE int hbDoGear(HbCtx* H, int t) {
  uint16_t b = 0;
  if (t >= 0) {
    const char* inf = TRAILS[t].info;
    HikeInfo hi;
    hbParseInfo(inf, &hi);
    if (hbInfoHas(inf, "swim") || hbInfoHas(inf, "pool") || hbInfoHas(inf, "waterfall") || hbInfoHas(inf, "beach") ||
        hbInfoHas(inf, "lagoon") || hbInfoHas(inf, "cascade"))
      b |= GB_SWIM;
    if (hi.offtrack || hbInfoHas(inf, "hard navigation") || hbInfoHas(inf, "easy to lose")) b |= GB_NAV;
    if (hi.dist100 >= 1000 || hi.thi >= 240 || hi.grade >= 4 || (hi.grade == 0 && hi.gword >= 4)) b |= GB_BIG;
    if (hbInfoHas(inf, "scrambl") || hbInfoHas(inf, "rock scramble")) b |= GB_SCRAM;
    if (hbInfoHas(inf, "creek")) b |= GB_CREEK;
  }
  if (hbHas(H->padded, "hot;summer;warm;heat;sunny")) b |= GB_HOT;
  if (hbHas(H->padded, "cold;winter;chilly;freezing;frost;misty;mist")) b |= GB_COLD;
  if (hbHas(H->padded, "rain;raining;wet;drizzle;storm;showers")) b |= GB_RAIN;
  if (hbHas(H->padded, "kids;kid;children;child;toddler;toddlers;baby;family")) b |= GB_KIDS;
  if (hbHas(H->padded, "night;after dark;evening;glow worm;glow worms;glowworm;glowworms;dusk")) b |= GB_NIGHT;
  if (hbHas(H->padded, "off track;off trail;offtrack;bushbash;bush bash;cross country")) b |= GB_NAV;

  if (hbHas(H->padded, "overnight;camp;camping;multi day;multiday;two day;2 day;tent")) {
    hbMsg(&H->o, "This is for day walks. Overnight needs shelter, sleeping gear, stove, and extra food and water.");
    hbMsg(&H->o, "Plan with parks.qld.gov.au, book campsites, tell someone your route, and carry a PLB.");
    return H->o.n;
  }

  hbParts(&H->o, HIKE_GEAR_BASE);
  const char* list[10];
  int nl = 0;
  if (b & GB_BIG) list[nl++] = "3 L or more of water, extra food, a warm layer";
  if (b & GB_NAV) list[nl++] = "map, compass, long pants, gloves";
  if (b & GB_SCRAM) list[nl++] = "sturdy boots and gloves for the scramble";
  if (b & GB_KIDS) list[nl++] = "snacks, sun hats, a carrier for little ones";
  if (b & GB_HOT) list[nl++] = (b & GB_BIG) ? "electrolytes, a wide hat" : "extra water, electrolytes, a wide hat";
  if (b & GB_COLD) list[nl++] = "warm layer, beanie, gloves";
  if (b & GB_RAIN) list[nl++] = "rain jacket, grippy shoes";
  if (b & GB_NIGHT) list[nl++] = "spare head torch and batteries, a red light";
  if (b & GB_SWIM) list[nl++] = "swimwear and a towel";
  if (b & GB_CREEK) list[nl++] = "check recent rain first";
  if (nl > 0) {
    static char cur[BOT_MSG_MAX + 1];
    snprintf(cur, sizeof(cur), "%s", t >= 0 ? "Extras for this walk: " : "Extras: ");
    bool first = true;
    for (int i = 0; i < nl; i++) {
      int need = (int)strlen(cur) + (first ? 0 : 2) + (int)strlen(list[i]) + 1;
      if (need > H->o.budget) {
        if (H->o.n + 1 >= BOT_Q_MAX && !first) break;   // no room for another message: the rest is dropped
        if (!first) {
          hbMsg(&H->o, "%s.", cur);
          snprintf(cur, sizeof(cur), "Also: ");
          first = true;
        }
      }
      if (!first) strcat(cur, "; ");
      strncat(cur, list[i], sizeof(cur) - strlen(cur) - 1);
      first = false;
    }
    hbMsg(&H->o, "%s.", cur);
  } else if (t < 0) {
    hbMsg(&H->o, "Tell me the trail, or the conditions (hot, cold, rain, kids), and I'll add extras.");
  }
  if ((b & GB_NAV) && H->o.n < BOT_Q_MAX) hbMsg(&H->o, "Ask me about off-track walking for more tips.");
  return H->o.n;
}

// ---------------------------------------------------------------------------------------------------------------
// trail facts, compare, suggestions

static const char* hbGradeWords(int g) {
  switch (g) {
    case 1: return "flat, even and easy";
    case 2: return "gentle, with a few steps";
    case 3: return "hills, steps and uneven ground";
    case 4: return "steep and rough, sometimes unmarked";
    case 5: return "very rough, experts only";
  }
  return "";
}

static HB_NOINLINE int hbDoTrailInfo(HbCtx* H, int t) {
  hbMsg(&H->o, "%s: %s", TRAILS[t].name, TRAILS[t].info);
  if (!(H->who->flags & HP_HINT_SEEN)) {
    H->who->flags |= HP_HINT_SEEN;
    hbMsg(&H->o, "Ask me what to take, how long it takes you, or when to start. Say I am starting now to time it.");
  }
  return H->o.n;
}

static HB_NOINLINE int hbDoFacet(HbCtx* H, int t, bool want_time, bool want_dist, bool want_grade, bool want_kids, bool want_feat) {
  HikeInfo inf;
  hbParseInfo(TRAILS[t].info, &inf);
  const char* nm = TRAILS[t].name;
  char d[20];
  if (want_kids) {
    bool easy = inf.grade > 0 && inf.grade <= 2 && (inf.dist100 < 0 || inf.dist100 <= 400);
    if (easy) hbMsg(&H->o, "%s is Gr %d (%s), %s. A good choice for kids; take water and snacks.", nm, inf.grade,
                    hbGradeWords(inf.grade), inf.f0[0] ? inf.f0 : "short");
    else if (inf.grade == 0) hbMsg(&H->o, "%s has no grade listed: %s. Check it's suitable before you take kids.", nm, TRAILS[t].info);
    else hbMsg(&H->o, "%s is Gr %d (%s)%s%s. Better for older kids; keep them close.", nm, inf.grade, hbGradeWords(inf.grade),
               inf.f0[0] ? ", " : "", inf.f0);
    return H->o.n;
  }
  if (want_grade) {
    if (inf.grade > 0) hbMsg(&H->o, "%s is Gr %d: %s.", nm, inf.grade, hbGradeWords(inf.grade));
    else hbMsg(&H->o, "No grade is listed for %s. %s", nm, TRAILS[t].info);
  }
  if (want_time || want_dist) {
    char me[48] = "";
    if (want_time && H->who->pace_pct && inf.thi > 0) {
      hbFmtMin(inf.thi * H->who->pace_pct / 100, d, sizeof(d));
      snprintf(me, sizeof(me), " At your pace, about %s.", d);
    }
    if (want_time && want_dist && inf.tlo >= 0 && inf.dist100 >= 0) {
      hbMsg(&H->o, "%s is %s and takes %s%s.%s", nm, inf.f0, inf.tapprox ? "about " : "", inf.ft, me);
    } else if (want_time && inf.tlo >= 0) {
      hbMsg(&H->o, "%s takes %s%s%s%s.%s", nm, inf.tapprox ? "about " : "", inf.ft, inf.f0[0] ? " for " : "", inf.f0, me);
    } else if (want_time) {
      hbMsg(&H->o, "No time is listed for %s%s%s.", nm, inf.f0[0] ? ": " : "", inf.f0);
    } else if (inf.dist100 >= 0) {
      hbMsg(&H->o, "%s is %s%s%s.", nm, inf.f0, inf.ft[0] ? ", about " : "", inf.ft);
    } else {
      hbMsg(&H->o, "No distance is listed for %s: %s", nm, TRAILS[t].info);
    }
  }
  if (want_feat) {
    if (inf.feat[0]) hbMsg(&H->o, "%s has: %s.", nm, inf.feat);
    else hbMsg(&H->o, "%s: %s", nm, TRAILS[t].info);
  }
  return H->o.n;
}

static HB_NOINLINE int hbDoCompare(HbCtx* H, int a, int b) {
  HikeInfo ia, ib;
  hbParseInfo(TRAILS[a].info, &ia);
  hbParseInfo(TRAILS[b].info, &ib);
  bool fh = hbHas(H->padded, "harder;easier;hardest;easiest;difficult;steeper;steepest;tougher;grade");
  bool fl = hbHas(H->padded, "longer;shorter;longest;shortest;further;farther;distance");
  bool fq = hbHas(H->padded, "quicker;faster;slower;quickest;fastest;time;takes longer;less time;more time");
  if (!fh && !fl && !fq) fh = fl = fq = true;
  static char sen[3][110];
  int ns = 0;
  if (fh) {
    if (ia.grade && ib.grade && ia.grade != ib.grade) {
      bool aH = ia.grade > ib.grade;
      snprintf(sen[ns++], sizeof(sen[0]), "%s is harder (Gr %d v %d).", aH ? TRAILS[a].name : TRAILS[b].name, aH ? ia.grade : ib.grade, aH ? ib.grade : ia.grade);
    } else if (ia.grade && ib.grade) snprintf(sen[ns++], sizeof(sen[0]), "Both are Gr %d.", ia.grade);
    else snprintf(sen[ns++], sizeof(sen[0]), "I can't compare grades: one isn't graded.");
  }
  if (fl) {
    if (ia.dist100 >= 0 && ib.dist100 >= 0 && ia.dist100 != ib.dist100) {
      char x[14], y[14];
      bool aL = ia.dist100 > ib.dist100;
      hbFmtKm(aL ? ia.dist100 : ib.dist100, x, sizeof(x));
      hbFmtKm(aL ? ib.dist100 : ia.dist100, y, sizeof(y));
      snprintf(sen[ns++], sizeof(sen[0]), "%s is longer (%s v %s).", aL ? TRAILS[a].name : TRAILS[b].name, x, y);
    } else if (ia.dist100 >= 0 && ib.dist100 >= 0) snprintf(sen[ns++], sizeof(sen[0]), "Same distance.");
    else snprintf(sen[ns++], sizeof(sen[0]), "A distance is missing for one of them.");
  }
  if (fq) {
    int ma = ia.thi < 0 ? -1 : (ia.tlo + ia.thi) / 2, mb = ib.thi < 0 ? -1 : (ib.tlo + ib.thi) / 2;
    if (ma >= 0 && mb >= 0 && ma != mb)
      snprintf(sen[ns++], sizeof(sen[0]), "%s takes longer (%s v %s).", ma > mb ? TRAILS[a].name : TRAILS[b].name, ma > mb ? ia.ft : ib.ft,
               ma > mb ? ib.ft : ia.ft);
    else if (ma >= 0 && mb >= 0) snprintf(sen[ns++], sizeof(sen[0]), "Similar times.");
  }
  static char cur[BOT_MSG_MAX + 1];
  cur[0] = 0;
  for (int i = 0; i < ns; i++) {
    if (cur[0] && (int)strlen(cur) + 1 + (int)strlen(sen[i]) > H->o.budget) { hbMsg(&H->o, "%s", cur); cur[0] = 0; }
    if (cur[0]) strcat(cur, " ");
    strncat(cur, sen[i], sizeof(cur) - strlen(cur) - 1);
  }
  if (cur[0]) hbMsg(&H->o, "%s", cur);
  if (H->o.n + 2 <= BOT_Q_MAX) {
    hbMsg(&H->o, "%s: %s", TRAILS[a].name, TRAILS[a].info);
    hbMsg(&H->o, "%s: %s", TRAILS[b].name, TRAILS[b].info);
  }
  return H->o.n;
}

// feature bits for walk searches
struct HbFeat { const char* keys; const char* match; };   // match: '|' separated words looked for in the info text
static const HbFeat HB_FEATS[] = {
  {"waterfall;waterfalls;falls;cascade;cascades", "fall|cascade"},
  {"swim;swimming;rock pool;rock pools;rockpool;pool;pools;waterhole;lagoon;lagoons", "swim|pool|lagoon"},
  {"lookout;lookouts;views;view;summit;scenic;panorama;panoramic", "view|lookout|summit"},
  {"rainforest;jungle", "rainforest"},
  {"beach;beaches;coast;coastal;ocean;headland;dunes", "beach|coast|headland"},
  {"cave;caves;glow worm;glow worms", "cave"},
  {"boardwalk;accessible;paved;sealed;wheelchair;pram;stroller", "boardwalk|accessible|sealed"},
  {"birds;birdlife;birdwatching;bird watching", "bird"},
  {"gorge;gorges", "gorge"},
  {"creek;creeks", "creek"},
  {"off track;off trail;offtrack", "off-track"},
};
#define HB_FEAT_COUNT ((int)(sizeof(HB_FEATS) / sizeof(HB_FEATS[0])))

static bool hbInfoAny(const char* info, const char* alts) {   // any of the '|' words in info
  const char* p = alts;
  while (*p) {
    const char* e = strchr(p, '|');
    int len = e ? (int)(e - p) : (int)strlen(p);
    char w[24];
    if (len > 23) len = 23;
    memcpy(w, p, len);
    w[len] = 0;
    if (strstr(info, w)) return true;
    p = e ? e + 1 : p + len;
  }
  return false;
}

// how well a trail fits the filters: -1 = no, else a score (higher is better)
static int hbFit(const HikePerson* p, const Trail* tr, bool strict) {
  HikeInfo inf;
  hbParseInfo(tr->info, &inf);
  if (p->sg_town >= 0 && tr->town != p->sg_town) return -1;
  if (p->sg_region >= 0 && TRAIL_TOWNS[tr->town].region != p->sg_region) return -1;
  int score = 10;
  for (int i = 0; i < HB_FEAT_COUNT; i++) {
    if (p->sg_feat & (1u << i)) {
      if (!hbInfoAny(tr->info, HB_FEATS[i].match)) return -1;
      score += 3;
    }
  }
  if (p->sg_ghi) {
    int g = inf.grade ? inf.grade : inf.gword;   // a trail marked easy / moderate / hard in words counts too
    if (g == 0) { if (strict) return -1; }
    else if (g < p->sg_glo || g > p->sg_ghi) { if (strict) return -1; score -= 2 * (g < p->sg_glo ? p->sg_glo - g : g - p->sg_ghi); }
  }
  if (p->sg_dmin || p->sg_dmax) {   // a distance limit is never relaxed
    int km10 = inf.dist100 < 0 ? -1 : inf.dist100 / 10;
    if (km10 < 0) return -1;
    if (p->sg_dmax && km10 > p->sg_dmax) return -1;
    if (p->sg_dmin && km10 < p->sg_dmin) return -1;
  }
  int tm = inf.thi < 0 ? -1 : inf.thi;
  if (p->sg_tmax) {
    if (tm < 0) { if (strict) return -1; }
    else if (tm > p->sg_tmax * 10) { if (strict) return -1; score -= 2; }
  }
  if (p->sg_tmin) {
    if (tm < 0) { if (strict) return -1; }
    else if (tm < p->sg_tmin * 10) { if (strict) return -1; score -= 2; }
  }
  return score;
}

static void hbFmtItem(const Trail* tr, char* out, int osz) {
  HikeInfo inf;
  hbParseInfo(tr->info, &inf);
  char g[8] = "";
  if (inf.grade) snprintf(g, sizeof(g), "Gr %d", inf.grade);
  const char* parts[3] = {inf.f0, inf.ft, g};
  char det[64];
  int n = 0;
  det[0] = 0;
  for (int i = 0; i < 3; i++) if (parts[i][0]) n += snprintf(det + n, sizeof(det) - n, "%s%s", n ? ", " : "", parts[i]);
  if (n) snprintf(out, osz, "%s (%s)", tr->name, det);
  else snprintf(out, osz, "%s", tr->name);
}

static HB_NOINLINE int hbSuggestList(HbCtx* H, bool more) {
  HikePerson* p = H->who;
  // they said their last walk was steep or hard: unless they asked for a grade, keep the suggestions gentle
  bool gentle = false;
  {
    CtxPerson* fcp = ctxFindPerson(p->id);
    if (!more && !p->sg_ghi && fcp && (fcp->fb == HFB_STEEP || fcp->fb == HFB_HARD)) {
      p->sg_glo = 1;
      p->sg_ghi = 3;
      gentle = true;
    }
  }
  static int idx[TRAIL_COUNT];
  static int sc[TRAIL_COUNT];
  int cnt = 0;
  bool relaxed = false;
  for (int pass = 0; pass < 2 && cnt == 0; pass++) {
    for (int i = 0; i < TRAIL_COUNT; i++) {
      int s = hbFit(p, &TRAILS[i], pass == 0);
      if (s >= 0) { idx[cnt] = i; sc[cnt] = s; cnt++; }
    }
    if (cnt == 0) relaxed = true;
  }
  if (cnt == 0) {
    hbMsg(&H->o, "I couldn't find a walk like that. Try fewer requirements, or browse with !trails.");
    return H->o.n;
  }
  // best score first, library order for ties
  for (int i = 1; i < cnt; i++) {
    int ti = idx[i], ts = sc[i], j = i - 1;
    while (j >= 0 && sc[j] < ts) { idx[j + 1] = idx[j]; sc[j + 1] = sc[j]; j--; }
    idx[j + 1] = ti; sc[j + 1] = ts;
  }
  int off = p->sg_off;
  if (more) {
    if (off >= cnt) {
      hbMsg(&H->o, "That's all I have for that. Try different words, or browse with !trails.");
      return H->o.n;
    }
  } else {
    off = 0;
  }
  int shown = 0;
  static char cur[BOT_MSG_MAX + 1];
  cur[0] = 0;
  const char* head = relaxed ? "Closest matches: " : gentle ? "Kept gentle after your last walk. Try: " : "Try: ";
  snprintf(cur, sizeof(cur), "%s", head);
  bool first_in_msg = true;
  int msgs_started = 1;
  for (int k = off; k < cnt && shown < ((p->sg_dmin || p->sg_dmax || p->sg_feat) ? 12 : 5); k++) {
    static char item[100];
    hbFmtItem(&TRAILS[idx[k]], item, sizeof(item));
    int need = (int)strlen(cur) + (first_in_msg ? 0 : 2) + (int)strlen(item);
    if (need > H->o.budget) {
      if (first_in_msg) {   // a single item is too long: cut it
        hbMsg(&H->o, "%s%s", cur, item);
        cur[0] = 0;
        shown++;
        continue;
      }
      hbMsg(&H->o, "%s", cur);
      msgs_started++;
      if (msgs_started > 3) { cur[0] = 0; break; }
      cur[0] = 0;
      first_in_msg = true;
      need = (int)strlen(item);
      if (need > H->o.budget) { hbMsg(&H->o, "%s", item); shown++; continue; }
    }
    if (!first_in_msg) strcat(cur, "; ");
    strcat(cur, item);
    first_in_msg = false;
    shown++;
  }
  if (cur[0]) hbMsg(&H->o, "%s", cur);
  p->sg_off = (uint8_t)(off + shown > 250 ? 0 : off + shown);
  p->last_intent = HI_SUGGEST;
  if (off + shown < cnt && H->o.n < BOT_Q_MAX) hbMsg(&H->o, "Say more for other options, or ask about one.");
  return H->o.n;
}

// "under 4km", "over 10 km", "between 5 and 8 km", "less than 2.5 kms" (read from the raw text: decimals survive)
static void hbReadKm(const char* text, uint16_t* dmin, uint16_t* dmax) {
  char s[200];
  int n = 0;
  for (; text[n] && n < (int)sizeof(s) - 1; n++) s[n] = (char)tolower((unsigned char)text[n]);
  s[n] = 0;
  const char* k = strstr(s, "km");
  if (!k) k = strstr(s, "kilomet");
  if (!k) return;
  const char* e = k;
  while (e > s && e[-1] == ' ') e--;
  const char* b = e;
  while (b > s && (isdigit((unsigned char)b[-1]) || b[-1] == '.')) b--;
  if (b == e) return;
  uint16_t v = (uint16_t)(atof(b) * 10 + 0.5);
  const char* bt = strstr(s, "between ");
  if (bt && bt < b) { *dmin = (uint16_t)(atof(bt + 8) * 10 + 0.5); *dmax = v; }
  else if (strstr(s, "over ") || strstr(s, "more than") || strstr(s, "longer than") || strstr(s, "longer then") || strstr(s, "more then") || strstr(s, "at least")) *dmin = v;
  else if (strstr(s, "under ") || strstr(s, "less than") || strstr(s, "shorter than") || strstr(s, "shorter then") || strstr(s, "less then") || strstr(s, "up to") || strstr(s, "max") ||
           strstr(s, "within") || strstr(s, "below")) *dmax = v;
}

// read the walk preferences out of the sentence into the person's search
static HB_NOINLINE void hbReadFilters(HbCtx* H, HbWords* w) {
  HikePerson* p = H->who;
  p->sg_glo = p->sg_ghi = 0;
  p->sg_tmin = p->sg_tmax = 0;
  p->sg_dmin = p->sg_dmax = 0;
  p->sg_feat = 0;
  p->sg_town = p->sg_region = -1;
  p->sg_off = 0;
  HbHit pl = hbFind(w, 2 | 4);   // the place first, so its own words ("gold coast") are not read as wishes
  if (pl.ok) {
    hbUse(w, &pl);
    if (pl.kind == 1) p->sg_town = (int8_t)pl.idx; else p->sg_region = (int8_t)pl.idx;
  }
  char pdbuf[CHAT_WORK_MAX + 4];
  int po = 0;
  pdbuf[po++] = ' ';
  for (int i = 0; i < w->n; i++) {
    if (w->used[i] || po + w->l[i] + 2 >= (int)sizeof(pdbuf)) continue;
    memcpy(pdbuf + po, w->p[i], w->l[i]);
    po += w->l[i];
    pdbuf[po++] = ' ';
  }
  pdbuf[po] = 0;
  const char* pd = pdbuf;
  if (hbHas(pd, "easy;beginner;beginners;gentle;flat;relaxed;simple;pram;stroller;wheelchair;toddler;toddlers;kids;kid;children;child;baby;family;nothing hard;not hard")) { p->sg_glo = 1; p->sg_ghi = 2; }
  else if (hbHas(pd, "moderate;medium;intermediate")) { p->sg_glo = 3; p->sg_ghi = 3; }
  else if (hbHas(pd, "hard;harder;challenge;challenging;difficult;tough;steep;advanced;experienced;serious;strenuous;fit")) { p->sg_glo = 4; p->sg_ghi = 5; }
  if (hbHas(pd, "short;quick;little;brief;lunch;half hour;under an hour;an hour or less;toddler;toddlers;kids;kid;baby;pram;stroller")) p->sg_tmax = 9;   // 90 min
  else if (hbHas(pd, "half day;few hours;a few hours")) { p->sg_tmin = 12; p->sg_tmax = 30; }
  else if (hbHas(pd, "long;full day;all day;big;epic")) p->sg_tmin = 24;
  hbReadKm(H->c_text, &p->sg_dmin, &p->sg_dmax);
  int d = hbParseDuration(H->norm);
  if (d > 0 && hbHas(pd, "over;more than;longer than;at least")) p->sg_tmin = (uint8_t)(d / 10 > 250 ? 250 : d / 10);
  if (d > 0 && hbHas(pd, "under;less than;within;max;maximum;up to;no more than")) p->sg_tmax = (uint8_t)(d / 10 > 250 ? 250 : d / 10);
  for (int i = 0; i < HB_FEAT_COUNT; i++) if (hbHas(pd, HB_FEATS[i].keys)) p->sg_feat |= (uint16_t)(1u << i);
}

static bool hbHasFilters(const HikePerson* p) {
  return p->sg_dmin || p->sg_dmax || p->sg_ghi || p->sg_tmin || p->sg_tmax || p->sg_feat || p->sg_town >= 0 || p->sg_region >= 0;
}

// ---------------------------------------------------------------------------------------------------------------
// safety: the high priority chat rules always win

// Injuries and medical trouble however they are worded ("I broke my ankle", "my mate's leg is broken"). The safety rules in
// chatrules.h only match fixed phrases, so these used to fall through to chat and could get a joke.
// padded = " words like this ". 0 = no, 1 = a minor injury, 2 = serious
static int hbInjury(const char* padded) {
  // said outright, no body part needed
  static const char* const grave[] = {" bleeding ", " unconscious ", " not breathing ", " cannot breathe ", " cant breathe ", " can not breathe ",
    " struggling to breathe ", " heart attack ", " chest pain", " collapsed ", " passed out ", " fainted ", " seizure ", " anaphyla", " hypothermi",
    " heat stroke ", " heatstroke ", " having a stroke ", " bitten by ", " bit me ", " snake bite ", " snakebite ", " had a fall ", " fell off ",
    " fell down ", " cannot walk ", " cant walk ", " can not walk ", " cannot move ", " cannot stand ", " is hurt ", " am hurt ", " badly hurt ",
    " is injured ", " am injured ", " broken bone", " hes hurt ", " shes hurt ", " theyre hurt ", " hes injured ", " shes injured ",
    " he s hurt ", " she s hurt "};
  for (size_t i = 0; i < sizeof(grave) / sizeof(grave[0]); i++) if (strstr(padded, grave[i])) return 2;

  // an injury word and a body part close together, either way round
  const char* w[64];
  int len[64], n = 0;
  for (const char* p = padded; *p && n < 64;) {
    while (*p == ' ') p++;
    if (!*p) break;
    w[n] = p;
    while (*p && *p != ' ') p++;
    len[n] = (int)(p - w[n]);
    n++;
  }
  int level = 0;
  for (int i = 0; i < n; i++) {
    bool bad = hbWordIn(w[i], len[i], "broke;broken;fractured;fracture;dislocated;crushed;smashed;gashed;snapped");
    bool mild = hbWordIn(w[i], len[i], "hurt;hurts;hurting;injured;twisted;rolled;sprained;strained;cut;burnt;burned;sore;swollen");
    if (!bad && !mild) continue;
    for (int j = i - 3; j <= i + 3; j++) {
      if (j < 0 || j >= n || j == i) continue;
      bool head = hbWordIn(w[j], len[j], "head;neck;spine;skull");
      bool part = head || hbWordIn(w[j], len[j], "ankle;ankles;leg;legs;arm;arms;wrist;knee;knees;foot;feet;hip;back;shoulder;rib;ribs;collarbone;"
                                                 "hand;finger;fingers;toe;toes;elbow;nose;jaw;pelvis;thigh;shin;calf");
      if (!part) continue;
      // "back" is mostly a direction: only "my back", "his back" ...
      if (hbWordIn(w[j], len[j], "back") && !(j > 0 && hbWordIn(w[j - 1], len[j - 1], "my;his;her;their;your;our"))) continue;
      int l = (bad || head) ? 2 : 1;
      if (l > level) level = l;
    }
  }
  return level;
}

static bool hbSafetyWins(const char* padded, bool gearish) {
  if (hbInjury(padded)) return true;
  for (int i = 0; i < CHAT_RULE_COUNT; i++) {
    if (CHAT_RULES[i].prio < 90) continue;
    char mk[44];
    if (!chatMatchKeys(padded, CHAT_RULES[i].keys, mk, sizeof(mk))) continue;
    if (gearish && (CHAT_RULES[i].prio == 90 || strncmp(mk, "snake", 5) == 0 || strncmp(mk, "bitten", 6) == 0)) continue;
    return true;
  }
  return false;
}

static HB_NOINLINE void hbWildSay(HbOut* o, int s);
static HB_NOINLINE int hbWildExact(HbOut* o, const char* q);

static HB_NOINLINE int hbWildList(HbOut* o, int kind, int idx);
// ---------------------------------------------------------------------------------------------------------------
// astronomy (skybot.h), landmarks (landmarks.h) and trail searches by feature or distance

static HB_NOINLINE int hbDoPlanets(HbCtx* H, int only) {
  if (!H->clk.ok) { hbMsg(&H->o, "My clock isn't set, so I can't work out where the planets are."); return H->o.n; }
  long now = (long)H->c->now_utc;
  long midnight = (now + HIKE_TZ_SECS) / 86400L * 86400L - HIKE_TZ_SECS;
  long eve = midnight + 19L * 3600L + 1800L, dawn = midnight + 29L * 3600L;   // 7:30 pm tonight, 5 am tomorrow
  static const int order[] = {1, 3, 4, 5, 0};
  char ev[90] = "", mo[90] = "";
  for (int k = 0; k < 5; k++) {
    int p = order[k];
    if (only >= 0 && p != only) continue;
    double lon, lat, sun;
    skyGeo(p, now, &lon, &lat, &sun);
    double sep = fabs(fmod(lon - sun + 540.0, 360.0) - 180.0);
    bool e = sep > 14 && skyAlt(lon, lat, eve, HIKE_LAT, HIKE_LON) > 8;
    bool m = sep > 14 && skyAlt(lon, lat, dawn, HIKE_LAT, HIKE_LON) > 8;
    if (only >= 0) {
      const char* when = e && m ? "evening and before dawn" : e ? "in the evening" : m ? "before dawn" : sep <= 14 ? "too close to the Sun to see" : "not well placed at dusk or dawn";
      hbMsg(&H->o, "%s is in %s: %s%s.", SKY_ORB[p].name, SKY_CONS[skyConAt(lon)].name, e || m ? "look " : "", when);
      return H->o.n;
    }
    if (e) snprintf(ev + strlen(ev), sizeof(ev) - strlen(ev), "%s%s in %s", ev[0] ? ", " : "", SKY_ORB[p].name, SKY_CONS[skyConAt(lon)].name);
    else if (m) snprintf(mo + strlen(mo), sizeof(mo) - strlen(mo), "%s%s", mo[0] ? ", " : "", SKY_ORB[p].name);
  }
  hbMsg(&H->o, "This evening: %s.", ev[0] ? ev : "no bright planets well placed");
  if (mo[0]) hbMsg(&H->o, "Before dawn: %s.", mo);
  return H->o.n;
}

static HB_NOINLINE int hbDoEclipse(HbCtx* H) {
  if (!H->clk.ok) { hbMsg(&H->o, "My clock isn't set, so I can't tell which eclipse is next."); return H->o.n; }
  long today = H->clk.year * 10000L + H->clk.mon * 100L + H->clk.day;
  bool lun = hbHas(H->padded, "lunar;moon"), sol = hbHas(H->padded, "solar;sun");
  int shown = 0;
  bool solar = false;
  for (int i = 0; i < SKY_ECL_COUNT && shown < 2; i++) {
    const SkyEclipse& e = SKY_ECL[i];
    if (e.y * 10000L + e.m * 100L + e.d < today || (lun && e.solar) || (sol && !e.solar)) continue;
    hbMsg(&H->o, "%s: %s eclipse, %d %.3s %d, seen from SE Qld.", shown ? "Then" : "Next", e.what, e.d, HB_MONTHS[e.m - 1], e.y);
    solar = solar || e.solar;
    shown++;
  }
  if (!shown) hbMsg(&H->o, "My eclipse table ends in 2040 and has nothing further.");
  else if (solar) hbMsg(&H->o, "Never look at the Sun without certified eclipse glasses.");
  return H->o.n;
}

static HB_NOINLINE int hbDoTonight(HbCtx* H) {
  if (!H->clk.ok) { hbMsg(&H->o, "My clock isn't set. On a dark, clear night, look for the Southern Cross and the Milky Way."); return H->o.n; }
  hbDoPlanets(H, -1);
  HbMoon m;
  hbMoonAt((long)H->c->now_utc, &m);
  double ra = m.ra * SKY_RAD, dec = m.dec * SKY_RAD, ecl = 23.4393 * SKY_RAD;
  double lon = atan2(sin(ra) * cos(ecl) + tan(dec) * sin(ecl), cos(ra)) / SKY_RAD - 0.01397 * (H->clk.year - 2000);
  hbMsg(&H->o, "Moon: %s in %s. Evening constellations: %s.", hbMoonPhaseName(m.elong), SKY_CONS[skyConAt(lon)].name,
        SKY_MONTH[H->clk.mon - 1]);
  int today = hbDayOfYear(H->clk.mon, H->clk.day);
  for (int i = 0; i < HB_NSHOWERS; i++) {
    int d = hbDayOfYear(HB_SHOWERS[i].mon, HB_SHOWERS[i].day) - today;
    if (d < -180) d += 365;
    if (d >= -2 && d <= 3) {
      hbMsg(&H->o, "Meteors: the %s peak about %d %.3s.", HB_SHOWERS[i].name, HB_SHOWERS[i].day, HB_MONTHS[HB_SHOWERS[i].mon - 1]);
      break;
    }
  }
  return H->o.n;
}

static HB_NOINLINE int hbDoSky(HbCtx* H) {
  if (hbHas(H->padded, "eclipse;eclipses")) return hbDoEclipse(H);
  static const char* const pk[] = {"mercury", "venus", "", "mars", "jupiter", "saturn"};
  bool sky_q = hbHas(H->padded, "planet;planets;constellation;constellations;zodiac;sky;tonight;see;where is");
  for (int p = 0; p < 6; p++)
    if (pk[p][0] && hbHas(H->padded, pk[p]) && sky_q) return hbDoPlanets(H, p);
  if (hbHas(H->padded, "planet;planets")) return hbDoPlanets(H, -1);
  bool con_q = hbHas(H->padded, "constellation;constellations;zodiac;star sign;star signs");
  if (con_q && hbHas(H->padded, "moon")) {
    if (!H->clk.ok) { hbMsg(&H->o, "My clock isn't set, so I can't place the Moon."); return H->o.n; }
    HbMoon m;
    hbMoonAt((long)H->c->now_utc, &m);
    double ra = m.ra * SKY_RAD, dec = m.dec * SKY_RAD, ecl = 23.4393 * SKY_RAD;
    double lon = atan2(sin(ra) * cos(ecl) + tan(dec) * sin(ecl), cos(ra)) / SKY_RAD - 0.01397 * (H->clk.year - 2000);
    int c = skyConAt(lon);
    hbMsg(&H->o, "The Moon is in %s now (approximate near a boundary). Spot it: %s.", SKY_CONS[c].name, SKY_CONS[c].tip);
    return H->o.n;
  }
  for (int i = 0; i < SKY_CON_COUNT; i++) {
    char nm[16];
    int j = 0;
    for (; SKY_CONS[i].name[j]; j++) nm[j] = (char)tolower((unsigned char)SKY_CONS[i].name[j]);
    nm[j] = 0;
    // "cancer" alone is never taken as a star question
    if (hbHas(H->padded, nm) && (con_q || (i != 4 && hbHas(H->padded, "stars;find;spot;sky")))) {
      hbMsg(&H->o, "%s: %s.", SKY_CONS[i].name, SKY_CONS[i].tip);
      return H->o.n;
    }
  }
  if (con_q) {
    if (H->clk.ok) hbMsg(&H->o, "In the evenings this month, look for %s. Ask me about one to learn how to spot it.", SKY_MONTH[H->clk.mon - 1]);
    else hbMsg(&H->o, "The zodiac constellations follow the Sun's path across the sky. Name one and I'll tell you how to spot it.");
    return H->o.n;
  }
  for (int i = 0; i < SKY_NOTE_COUNT; i++)
    if (hbHas(H->padded, SKY_NOTES[i].keys)) { hbParts(&H->o, SKY_NOTES[i].text); return H->o.n; }
  // "what can I see in the sky tonight?": one summary of everything that is up
  if (hbHas(H->padded, "in the sky;in the night sky;sky tonight;night sky;the sky this evening;sky this morning;sky before dawn;"
                       "up there tonight;see up there;up in the sky;stars tonight;stars are out;stars are up;stars can i see;"
                       "look up tonight;looking up tonight;anything up tonight;in the heavens;astronomy tonight;sky guide") &&
      !hbHas(H->padded, "weather;cloud;clouds;cloudy;rain;storm;smoke;red sky;bird;birds;bat;bats;drone;plane;moon;sun"))
    return hbDoTonight(H);
  return 0;
}

static HB_NOINLINE int hbDoLandmark(HbCtx* H) {
  if (hbHas(H->padded, "landmark;landmarks")) {
    char cur[BOT_MSG_MAX + 1] = "Landmarks: ";
    static uint8_t page = 0;
    page = hbHas(H->padded, "more") ? page + 1 : 0;
    int msg = 0, sent = 0;
    for (int i = 0; i < LANDMARK_COUNT; i++) {
      if ((int)(strlen(cur) + strlen(LANDMARKS[i].name) + 2) > H->o.budget) {
        if (msg >= page * 3 && sent < 3) { hbMsg(&H->o, "%s", cur); sent++; }
        msg++;
        cur[0] = 0;
      }
      snprintf(cur + strlen(cur), sizeof(cur) - strlen(cur), "%s%s", cur[0] && cur[strlen(cur) - 1] != ' ' ? ", " : "", LANDMARKS[i].name);
    }
    if (cur[0] && msg >= page * 3 && sent < 3) { hbMsg(&H->o, "%s", cur); msg++; }
    if (msg > page * 3 + sent && H->o.n < BOT_Q_MAX) hbMsg(&H->o, "Send !more landmarks for the rest, or ask about one.");
    return H->o.n;
  }
  // walk, gear, time and safety wording is left to the trail replies
  if (hbHas(H->padded, "what is there to see;what can i see;what is on it;highlights")) return 0;
  if (hbHas(H->padded, "how long;how far;how hard;how difficult;how steep;distance;grade;walk;walks;hike;hikes;trail;track;circuit;climb;"
                       "take;bring;pack;wear;start;starting;finished;sunset;sunrise;moon;compare;weather;remind")) return 0;
  int best = -1, len = 0;
  for (int i = 0; i < LANDMARK_COUNT; i++) {
    char mk[48];
    const char* m = chatMatchKeys(H->padded, LANDMARKS[i].keys, mk, sizeof(mk));
    if (m && (int)strlen(mk) > len) { best = i; len = (int)strlen(mk); }
  }
  if (best < 0) return 0;
  bool ask = hbHas(H->padded, "what is;what are;tell me about;tell me;where is;what about;about;info;information;describe;history;how tall;how high");
  int name_words = 1;
  for (const char* c = LANDMARKS[best].name; *c; c++) if (*c == ' ') name_words++;
  if (!ask && hbWordCount(H->norm) > name_words + 1) return 0;
  const Landmark& L = LANDMARKS[best];
  hbParts(&H->o, L.text);
  if (L.walk) hbMsg(&H->o, "Walk: %s. Ask how long it is for the details.", L.walk);
  for (int i = 0; L.walk && i < TRAIL_COUNT; i++)
    if (strcmp(TRAILS[i].name, L.walk) == 0) H->who->last_trail = (int16_t)i;
  return H->o.n;
}

static HB_NOINLINE int hbExtra(HbCtx* H) {
  if (hbHas(H->padded, "glow worm;glow worms;glowworm;glowworms") && hbHas(H->padded, "where;what are;what is")) {
    int g = wildMentionSpecies(H->padded);
    if (g >= 0) { hbWildSay(&H->o, g); return H->o.n; }
  }
  if (hbHas(H->padded, "fungi;fungus") && hbHas(H->padded, "what;which;list") && !hbHas(H->padded, "eat;ghost;bracket")) {
    int w = hbWildList(&H->o, 1, wildFindCat("fungi"));
    if (w > 0) return w;
  }
  int n = hbDoSky(H);
  if (n > 0) return n;
  // "which walks have waterfalls", "trails under 4km", "walks over 3 hours"
  bool walks = hbHas(H->padded, "walk;walks;hike;hikes;trail;trails;track;tracks;bushwalk;bushwalks");
  bool list = hbHas(H->padded, "which;list;show me;what;any;all;under;over;less than;more than;between;shorter than;longer than;at least;up to");
  if (walks && list && !hbHas(H->padded, "take;bring;pack;wear;how long;how far;how hard;what time")) {
    HikePerson save = *H->who;
    HbWords& w = *hbCopyWords(&H->w, 0);
    hbReadFilters(H, &w);
    HikePerson* p = H->who;
    if (p->sg_dmin || p->sg_dmax || (p->sg_feat && hbHas(H->padded, "which;list;all")) ||
        (p->sg_tmin && hbHas(H->padded, "over;more than;longer than;at least")))
      return hbSuggestList(H, false);
    *p = save;
  }
  return hbDoLandmark(H);
}

// ---------------------------------------------------------------------------------------------------------------
// the front door

// a joke topic from the grade of the trail the person asked about last (Gr 4 or 5: steep, Gr 1 or 2: easy), when they mention a walk
static int hbJokeHint(HbCtx* H) {
  int t = H->who->last_trail;
  if (t < 0 || !hbHas(H->padded, "trail;track;walk;hike;hiking;walking;bushwalk;route")) return -1;
  const char* g = strstr(TRAILS[t].info, ", Gr ");
  if (g == NULL) return -1;
  int gr = g[5] - '0';
  if (gr >= 4 && gr <= 5) return JT_STEEP;
  if (gr >= 1 && gr <= 2) return JT_EASY;
  return -1;
}

static HB_NOINLINE int hbChat(HbCtx* H, const char* text) {
  static char rep[BOT_MSG_MAX + 1];
  rep[0] = 0;
  {   // just the name of a mountain
    char low[96], about[160];
    int k = 0;
    for (const char* p = text; *p && k < 94; p++) {
      char ch = (*p >= 'A' && *p <= 'Z') ? (char)(*p + 32) : *p;
      if ((ch >= 'a' && ch <= 'z') || ch == ' ') low[k++] = ch;
      else if (ch == '-') low[k++] = ' ';
    }
    while (k > 0 && low[k - 1] == ' ') k--;
    low[k] = 0;
    if (peakNamed(low, about, sizeof(about))) {
      hbMsg(&H->o, "%s", about);
      return H->o.n;
    }
  }
  if (peakIsFactQuestion(text)) {   // asking for a fact the bot does not have: say so, no small talk
    char who[CHAT_NAME_MAX + 8];
    chatCleanName(H->c->sender, H->c->slen, who);
    hbMsg(&H->o, "Sorry %s, I don't know that one.", who);
    return H->o.n;
  }
  int n = chatbotReply(H->c->sender, H->c->slen, text, H->o.budget, H->c->seed, H->c->now_utc, rep, hbJokeHint(H));
  if (n <= 0 || rep[0] == 0) return H->o.n;
  hbMsg(&H->o, "%s", rep);
  if (g_chat_joke[0]) hbMsg(&H->o, "%s", g_chat_joke);   // now and then a joke about what is being talked about
  return H->o.n;
}

static bool hbTopicExists(HbCtx* H, int min_prio) {
  for (int i = 0; i < HIKE_TOPIC_COUNT; i++)
    if (HIKE_TOPICS[i].prio >= min_prio && hbHas(H->padded, HIKE_TOPICS[i].keys)) return true;
  return false;
}

static HB_NOINLINE bool hbTopic(HbCtx* H, int min_prio, int max_prio) {
  int best = -1;
  for (int i = 0; i < HIKE_TOPIC_COUNT; i++) {
    int pr = HIKE_TOPICS[i].prio;
    if (pr < min_prio || pr > max_prio) continue;
    if (best >= 0 && pr <= HIKE_TOPICS[best].prio) continue;
    if (hbHas(H->padded, HIKE_TOPICS[i].keys)) best = i;
  }
  if (best < 0) return false;
  // variants separated by '|', used in turn
  const char* txt = HIKE_TOPICS[best].text;
  int nv = 1;
  for (const char* c = txt; *c; c++) if (*c == '|') nv++;
  uint8_t* cyc = &g_hike_cyc[best];
  int v = (*cyc == 255) ? (int)(H->c->seed % nv) : (*cyc + 1) % nv;
  *cyc = (uint8_t)v;
  const char* s = txt;
  for (int k = 0; k < v; k++) { s = strchr(s, '|'); s++; }
  const char* e = strchr(s, '|');
  static char seg[4 * (HIKE_PART_MAX + 2) + 8];
  int len = e ? (int)(e - s) : (int)strlen(s);
  if (len > (int)sizeof(seg) - 1) len = (int)sizeof(seg) - 1;
  memcpy(seg, s, len);
  seg[len] = 0;
  hbParts(&H->o, seg);
  return true;
}

// ---------------------------------------------------------------------------------------------------------------
// local wildlife (wildlife.h, WildBot.h)

// one species: "<name>: <first part>", then any further parts (separated by '~')
static HB_NOINLINE void hbWildSay(HbOut* o, int s) {
  const char* info = WILDLIFE[s].info;
  const char* e = strchr(info, '~');
  char seg[BOT_MSG_MAX + 1];
  int len = e ? (int)(e - info) : (int)strlen(info);
  if (len > BOT_MSG_MAX) len = BOT_MSG_MAX;
  memcpy(seg, info, len);
  seg[len] = 0;
  hbMsg(o, "%s: %s", WILDLIFE[s].name, seg);
  if (e) hbParts(o, e + 1);
}

// kind 1 = the species of category idx, 2 = the items of group idx, 3 = the top level groups
static HB_NOINLINE int hbWildList(HbOut* o, int kind, int idx) {
  const char* names[TRAILBOT_MAX_ITEMS];
  int n = 0;
  if (kind == 1) n = wildCatSpecies(idx, names, TRAILBOT_MAX_ITEMS);
  else if (kind == 2) n = wildGroupItems(idx, names, TRAILBOT_MAX_ITEMS);
  else n = wildTopGroups(names, TRAILBOT_MAX_ITEMS);
  if (n <= 0) return 0;
  o->n = trailbotList(names, n, o->budget, o->out);
  return o->n;
}

// an exact "!koala", "!frogs", "!birds", "!animals", "!wildlife". q is the normalised text. 0 = not wildlife.
static HB_NOINLINE int hbWildExact(HbOut* o, const char* q) {
  int s = wildFindSpecies(q);
  if (s >= 0) { hbWildSay(o, s); return o->n; }
  int c = wildFindCat(q);
  if (c >= 0) return hbWildList(o, 1, c);
  int g = wildFindGroup(q);
  if (g >= 0) return hbWildList(o, 2, g);
  if (wildIsTop(q)) return hbWildList(o, 3, 0);
  return 0;
}

// a found injured, sick or orphaned animal: the wildlife care entry (the general first aid topics are for people)
static HB_NOINLINE bool hbWildInjured(HbCtx* H) {
  if (!hbHas(H->padded, "injured animal;injured wildlife;injured bird;injured koala;injured joey;injured possum;injured kangaroo;"
                         "injured wallaby;injured echidna;injured turtle;injured bat;injured lizard;injured platypus;injured owl;"
                         "sick animal;sick bird;sick koala;hurt animal;hurt bird;orphaned joey;orphaned animal;orphaned wildlife;"
                         "abandoned joey;baby bird on the ground;found a joey;found a baby bird;dead animal;hit a kangaroo;"
                         "hit a wallaby;hit a koala;hit a possum;hit an animal"))
    return false;
  int s = wildFindSpecies("injured wildlife");
  if (s < 0) return false;
  hbWildSay(&H->o, s);
  return true;
}

// "what birds can I see?" : a category or group named in a question gives its list (a named species is answered later)
static HB_NOINLINE bool hbWildAsk(HbCtx* H) {
  bool ask = H->question || hbHas(H->padded, "what;which;list;show me;types of;kinds of;names of;any;tell me about;where can i see;can i see;do you know");
  if (!ask) return false;
  if (hbHas(H->padded, "allowed;permitted;banned;dog;dogs;pet;pets;leash;gear;pack;bring;take;wear;carry;bite;bitten;walk;walks;trail;trails;track;hike;hikes")) return false;
  if (wildMentionSpecies(H->padded) >= 0) return false;
  int kind = 0, idx = -1;
  if (!wildMentionList(H->padded, &kind, &idx)) {
    if (!hbHas(H->padded, "wildlife;nature")) return false;
    kind = 3;   // "what wildlife can I see?": the top level groups
  }
  return hbWildList(&H->o, kind, idx) > 0;
}

// the radio-check phrases that give the same reply as '!test' (used by the normal flow and by the #test channel)
#define HB_RADIO_PHRASES "radio check;signal check;can you hear me;do you copy;how is my signal;how is my reception;am i getting through;" \
                         "test message;radio test;signal test;do you read me;are you receiving me;can you read me"

// ---------------------------------------------------------------------------------------------------------------
// time until / since, and reminders. Bot channel only. All times are Queensland time (UTC+10, no daylight saving).

// dates written 25/12 or 25/12/2026 (day first, as in Australia) become "25 december [2026]" for the day parser, but only in a
// sentence that is about time, so "3/4 of the way" and a bare "!25/12" (a division) are left alone
static void hbSlashDates(const char* raw, char* out, int osz) {
  static const char* const key[] = {"sunrise", "sunset", "moon", "daylight", "light", "dark", "glow", "date", "until", "till", "since",
                                    "remind", "days", "start", "leave", "what day", "how long"};
  char lc[CHAT_WORK_MAX + 8];
  int ln = 0;
  for (const char* p = raw; *p && ln < (int)sizeof(lc) - 1; p++) lc[ln++] = (*p >= 'A' && *p <= 'Z') ? (char)(*p + 32) : *p;
  lc[ln] = 0;
  bool about_time = false;
  for (size_t k = 0; k < sizeof(key) / sizeof(key[0]); k++) if (strstr(lc, key[k])) { about_time = true; break; }
  int n = 0, i = 0;
  while (raw[i] && n < osz - 24) {
    bool start = (i == 0) || !(calcIsDig(raw[i - 1]) || raw[i - 1] == '/' || raw[i - 1] == '.');
    if (about_time && start && calcIsDig(raw[i])) {
      int j = i, d1 = 0, d2 = 0, yv = 0, yl = 0;
      while (calcIsDig(raw[j]) && j - i < 2) { d1 = d1 * 10 + (raw[j] - '0'); j++; }
      if (raw[j] == '/' && calcIsDig(raw[j + 1])) {
        int k = j + 1;
        while (calcIsDig(raw[k]) && k - (j + 1) < 2) { d2 = d2 * 10 + (raw[k] - '0'); k++; }
        int e = k;
        if (raw[k] == '/' && calcIsDig(raw[k + 1])) {
          int y0 = k + 1, y = y0;
          while (calcIsDig(raw[y]) && y - y0 < 4) { yv = yv * 10 + (raw[y] - '0'); y++; }
          yl = y - y0;
          if (yl == 2 || yl == 4) { e = y; if (yl == 2) yv += 2000; } else yv = 0;
        }
        bool tail_ok = !(calcIsDig(raw[e]) || raw[e] == '/');
        int yy = yv ? yv : 2026;
        if (tail_ok && d1 >= 1 && d1 <= 31 && d2 >= 1 && d2 <= 12 && d1 <= hbDaysInMonth(yy, d2)) {
          n += snprintf(out + n, osz - n, "%d %s", d1, HB_MONTHS[d2 - 1]);
          if (yv) n += snprintf(out + n, osz - n, " %d", yv);
          i = e;
          continue;
        }
      }
    }
    out[n++] = raw[i++];
  }
  out[n] = 0;
}

// a clock time in lower case text, searching from index 'from'. 1 = found (*mins 0..1440, *end = index after it), 0 = none,
// -1 = "at 5" with no am or pm. Understands 5pm, 5:30pm, 5.30 pm, 17:30, noon, midday, midnight (= 1440, the end of the day).
static int hbClockAt(const char* s, int from, int* mins, int* end) {
  int n = (int)strlen(s);
  for (int i = from; i < n; i++) {
    bool edge = (i == 0) || !(calcIsAlpha(s[i - 1]) || calcIsDig(s[i - 1]) || s[i - 1] == ':' || s[i - 1] == '.' || s[i - 1] == '/');
    if (!edge) continue;
    if (strncmp(s + i, "noon", 4) == 0 && !calcIsAlpha(s[i + 4])) { *mins = 720; *end = i + 4; return 1; }
    if (strncmp(s + i, "midday", 6) == 0 && !calcIsAlpha(s[i + 6])) { *mins = 720; *end = i + 6; return 1; }
    if (strncmp(s + i, "midnight", 8) == 0 && !calcIsAlpha(s[i + 8])) { *mins = 1440; *end = i + 8; return 1; }
    if (!calcIsDig(s[i])) continue;
    int j = i, h = 0, mm = 0;
    while (calcIsDig(s[j]) && j - i < 3) { h = h * 10 + (s[j] - '0'); j++; }
    if (calcIsDig(s[j]) || j - i > 2) continue;                         // a long number is not a time
    bool colon = false, dot = false;
    if ((s[j] == ':' || s[j] == '.') && calcIsDig(s[j + 1]) && calcIsDig(s[j + 2]) && !calcIsDig(s[j + 3])) {
      colon = (s[j] == ':');
      dot = !colon;
      mm = (s[j + 1] - '0') * 10 + (s[j + 2] - '0');
      j += 3;
    }
    int k = j;
    if (s[k] == ' ') k++;
    int ap = 0;   // 1 am, 2 pm
    if ((s[k] == 'a' || s[k] == 'p') && s[k + 1] == 'm' && !calcIsAlpha(s[k + 2])) { ap = s[k] == 'a' ? 1 : 2; k += 2; }
    else if ((s[k] == 'a' || s[k] == 'p') && s[k + 1] == '.' && s[k + 2] == 'm' && !calcIsAlpha(s[k + 3])) { ap = s[k] == 'a' ? 1 : 2; k += 3; if (s[k] == '.') k++; }
    if (ap) {
      if (h < 1 || h > 12 || mm > 59) continue;
      *mins = (h % 12) * 60 + mm + (ap == 2 ? 720 : 0);
      *end = k;
      return 1;
    }
    if (colon) {
      if (h > 23 || mm > 59) continue;
      *mins = h * 60 + mm;
      *end = j;
      return 1;
    }
    if (dot) continue;   // 5.30 on its own could be a distance
    // a bare hour: only an "at 5" or "5 o'clock" is taken for a time, and it needs am or pm
    int b = i - 1;
    while (b >= 0 && s[b] == ' ') b--;
    bool after_at = b >= 1 && s[b] == 't' && s[b - 1] == 'a' && (b == 1 || !calcIsAlpha(s[b - 2]));
    if (!after_at && b >= 4 && (strncmp(s + b - 4, "until", 5) == 0 || strncmp(s + b - 4, "since", 5) == 0)) after_at = true;
    if (!after_at && b >= 3 && strncmp(s + b - 3, "till", 4) == 0) after_at = true;
    bool oclock = strncmp(s + j, " o'clock", 8) == 0 || strncmp(s + j, " oclock", 7) == 0;
    if ((after_at || oclock) && h >= 1 && h <= 12) return -1;
  }
  return 0;
}

static void hbLower(const char* in, char* out, int osz) {   // same length as the input (ASCII lower case)
  int n = 0;
  for (; in[n] && n < osz - 1; n++) out[n] = (in[n] >= 'A' && in[n] <= 'Z') ? (char)(in[n] + 32) : in[n];
  out[n] = 0;
}

// a span of minutes: "45 min", "2 hr 14 min", "4 days 3 hr"
static void hbFmtSpan(long m, char* out, int osz) {
  if (m < 0) m = -m;
  if (m >= 2880) {
    long d = m / 1440, h = (m % 1440) / 60;
    if (h == 0) snprintf(out, osz, "%ld days", d);
    else snprintf(out, osz, "%ld days %ld hr", d, h);
  } else {
    hbFmtMin((int)m, out, osz);
  }
}

static void hbDayShort(long ld, char* out, int osz, bool with_year) {   // "Sat 28 Nov", "Fri 25 Dec 2026"
  int y, m, d;
  hbCivil(ld, &y, &m, &d);
  int wd = (int)((ld + 4) % 7);
  if (with_year) snprintf(out, osz, "%.3s %d %.3s %d", HB_DAYS[wd], d, HB_MONTHS[m - 1], y);
  else snprintf(out, osz, "%.3s %d %.3s", HB_DAYS[wd], d, HB_MONTHS[m - 1]);
}

static const char* hbHolidayName(const HbCtx* H) {
  if (hbHas(H->padded, "christmas eve;xmas eve")) return "Christmas Eve";
  if (hbHas(H->padded, "christmas;xmas")) return "Christmas Day";
  if (hbHas(H->padded, "new year eve;new years eve")) return "New Year's Eve";
  if (hbHas(H->padded, "new year;new years")) return "New Year's Day";
  if (hbHas(H->padded, "easter")) return "Easter Sunday";
  return NULL;
}

// minute of the day (local) of a sun or moon event on a day. ev: 0 sunrise, 1 sunset, 2 first light, 3 last light, 4 moonrise, 5 moonset.
// -1 if there is none that day (the moon can skip a rise or set).
static int hbEventMin(int ev, long ld) {
  int y, m, d, rise, set;
  hbCivil(ld, &y, &m, &d);
  if (ev <= 3) {
    hbSun(y, m, d, &rise, &set);
    if (ev == 0) return rise;
    if (ev == 1) return set;
    if (ev == 2) return rise - 25;
    return set + 25;
  }
  int mr, ms;
  hbMoonRiseSet(ld * 86400L - HIKE_TZ_SECS, &mr, &ms);
  return ev == 4 ? mr : ms;
}

// "how long until ...", "how long since ...", "how long from 6am to 2:30pm", "how long have I been walking"
static HB_NOINLINE int hbTimeChat(HbCtx* H, const char* src) {
  bool between_q = hbHas(H->padded, "from;between") && hbHas(H->padded, "how long;how many hours;how many minutes;how many mins;how much time;duration;hours between");
  bool walked = hbHas(H->padded, "have i been walking;have i been hiking;have i been out;have i been going;have we been walking;have we been hiking;"
                                 "have we been out;been on the trail;been on the track;been on the hike;been on this walk;been on the walk;"
                                 "how long since i started;how long since we started;how long since i left;how long since we left;"
                                 "how long have i walked;how long have i hiked;how long have we walked;how long have we hiked;how long was i out");
  bool until = hbHas(H->padded, "until;till;til") &&
               hbHas(H->padded, "how long;how many;how much time;time until;time till;countdown;how far away;sleeps;how soon");
  bool since = (hbHas(H->padded, "since") && hbHas(H->padded, "how long;how many;how much time;time since;it been;it has been")) ||
               hbHas(H->padded, "how long ago");
  if (!between_q && !walked && !until && !since) return 0;

  static char lc[CHAT_WORK_MAX + 8];
  hbLower(src, lc, sizeof(lc));
  uint32_t now = H->c->now_utc;

  // between two times of day: needs no clock
  if (between_q && !walked) {
    int m1 = 0, e1 = 0, m2 = 0, e2 = 0;
    int r1 = hbClockAt(lc, 0, &m1, &e1);
    int r2 = r1 == 1 ? hbClockAt(lc, e1, &m2, &e2) : 0;
    if (r1 == -1 || r2 == -1) { hbMsg(&H->o, "Please give am or pm, for example: how long from 6am to 2:30pm."); return H->o.n; }
    if (r1 == 1 && r2 == 1 && m1 != m2) {
      char f[14], t[14], sp[24];
      int d = m2 - m1;
      if (d < 0) d += 1440;
      hbFmtClock(m1, f, sizeof(f));
      hbFmtClock(m2, t, sizeof(t));
      hbFmtSpan(d, sp, sizeof(sp));
      hbMsg(&H->o, "From %s to %s is %s.", f, t, sp);
      return H->o.n;
    }
    if (!until && !since) return 0;
  }

  if (walked) {
    if (!H->clk.ok) { hbMsg(&H->o, "My clock isn't set, so I can't tell how long you've been out."); return H->o.n; }
    if (!hikeTimerLive(H->who, now)) {
      hbMsg(&H->o, "I don't have a hike timer running for you. Say I am starting now when you set off, and I'll time the walk.");
      return H->o.n;
    }
    long el = ((long)now - (long)H->who->t_start) / 60L;
    long sl = ((long)H->who->t_start + HIKE_TZ_SECS) % 86400L / 60L;
    char sp[24], st[14];
    hbFmtSpan(el, sp, sizeof(sp));
    hbFmtClock((int)sl, st, sizeof(st));
    hbMsg(&H->o, "You've been out about %s. Your timer started at %s (Qld time).", sp, st);
    return H->o.n;
  }

  if (!H->clk.ok) { hbNoClock(H); return H->o.n; }
  long today_ld = ((long)now + HIKE_TZ_SECS) / 86400L;
  int nowmin = H->clk.mins;
  long now_lmin = today_ld * 1440L + nowmin;
  long dld = 0;
  bool have_day = hbFindDay(H->norm, today_ld, &dld);
  int cm = 0, ce = 0;
  int cr = hbClockAt(lc, 0, &cm, &ce);
  char sp[24], tm[14], dl[28], dl2[28];

  if (until) {
    // sun and moon events
    int ev = -1;
    if (hbHas(H->padded, "moonrise;moon rise;moon rises")) ev = 4;
    else if (hbHas(H->padded, "moonset;moon set;moon sets")) ev = 5;
    else if (hbHas(H->padded, "first light;dawn")) ev = 2;
    else if (hbHas(H->padded, "last light;dusk;dark;nightfall;get dark;gets dark")) ev = 3;
    else if (hbHas(H->padded, "sunrise;sun rise;sun rises")) ev = 0;
    else if (hbHas(H->padded, "sunset;sun set;sun sets")) ev = 1;
    if (ev >= 0) {
      static const char* const nm[] = {"Sunrise", "Sunset", "First light", "Last light", "Moonrise", "Moonset"};
      long tld = have_day ? dld : today_ld;
      if (tld < today_ld) { hbMsg(&H->o, "That day has passed."); return H->o.n; }
      bool rolled = false;
      int em = -1;
      for (int tries = 0; tries < 3; tries++) {
        em = hbEventMin(ev, tld);
        if (em >= 0 && tld * 1440L + em > now_lmin) break;
        if (em >= 0 && tld == today_ld) rolled = true;
        em = -1;
        tld++;
      }
      if (em < 0) { hbMsg(&H->o, "I can't find a %s in the next few days.", nm[ev]); return H->o.n; }
      hbFmtClock(em, tm, sizeof(tm));
      hbFmtSpan(tld * 1440L + em - now_lmin, sp, sizeof(sp));
      hbDayShort(tld, dl, sizeof(dl), false);
      if (rolled) hbMsg(&H->o, "%s has passed today. Tomorrow's is about %s (Qld time), in %s.", nm[ev], tm, sp);
      else if (tld == today_ld) hbMsg(&H->o, "%s is about %s (Qld time), in %s.", nm[ev], tm, sp);
      else hbMsg(&H->o, "%s on %s is about %s (Qld time), in %s.", nm[ev], dl, tm, sp);
      return H->o.n;
    }
    if (cr == -1) { hbMsg(&H->o, "Please give am or pm, for example: how long until 5pm."); return H->o.n; }
    if (cr == 1) {   // a time of day, perhaps on a named day
      long tld = have_day ? dld : today_ld;
      bool rolled = false;
      if (!have_day && cm <= nowmin) { tld = today_ld + 1; rolled = true; }
      long diff = tld * 1440L + cm - now_lmin;
      hbFmtClock(cm, tm, sizeof(tm));
      hbDayShort(tld, dl, sizeof(dl), false);
      if (diff <= 0) {
        hbFmtSpan(-diff, sp, sizeof(sp));
        hbMsg(&H->o, "%s on %s (Qld time) was %s ago.", tm, dl, sp);
      } else {
        hbFmtSpan(diff, sp, sizeof(sp));
        if (rolled) hbMsg(&H->o, "%s has passed today, so I took tomorrow's: %s, %s (Qld time) is in %s.", tm, dl, tm, sp);
        else if (tld == today_ld) hbMsg(&H->o, "%s (Qld time) is in %s.", tm, sp);
        else hbMsg(&H->o, "%s, %s (Qld time) is in %s.", dl, tm, sp);
      }
      return H->o.n;
    }
    if (have_day && dld != today_ld) {   // a day only: how many days
      const char* hn = hbHolidayName(H);
      long off = dld - today_ld;
      hbDayShort(dld, dl, sizeof(dl), true);
      if (off == 1) hbMsg(&H->o, "%s%s%s is tomorrow.", hn ? hn : "", hn ? ": " : "", dl);
      else if (off == -1) hbMsg(&H->o, "%s%s%s was yesterday.", hn ? hn : "", hn ? ": " : "", dl);
      else if (off > 0) hbMsg(&H->o, "%s%s%s is in %ld days.", hn ? hn : "", hn ? ": " : "", dl, off);
      else hbMsg(&H->o, "%s%s%s was %ld days ago.", hn ? hn : "", hn ? ": " : "", dl, -off);
      return H->o.n;
    }
    return 0;
  }

  // since
  long tld = today_ld;
  bool rolled = false;
  if (have_day) {
    tld = dld;
    if (tld > today_ld) {   // a future day cannot be "since": take the latest one that has passed
      if (hbHas(H->padded, "monday;tuesday;wednesday;thursday;friday;saturday;sunday;mon;tues;weds;thur;thurs;tue;wed;thu;fri;sat;sun")) tld -= 7;
      else {
        int ty, tmo, tdd;
        hbCivil(today_ld, &ty, &tmo, &tdd);
        long shifted = hbDaysFromCivil(ty - 1, tmo, tdd > hbDaysInMonth(ty - 1, tmo) ? hbDaysInMonth(ty - 1, tmo) : tdd);
        long d2 = 0;
        if (hbFindDay(H->norm, shifted, &d2) && d2 <= today_ld) tld = d2;
        else { hbMsg(&H->o, "That day hasn't happened yet. Try: how long until..."); return H->o.n; }
      }
    }
  }
  if (cr == -1) { hbMsg(&H->o, "Please give am or pm, for example: how long since 2pm."); return H->o.n; }
  if (cr == 1) {
    if (!have_day && cm > nowmin) { tld = today_ld - 1; rolled = true; }
    long diff = now_lmin - (tld * 1440L + cm);
    hbFmtClock(cm, tm, sizeof(tm));
    hbDayShort(tld, dl, sizeof(dl), false);
    if (diff < 0) { hbMsg(&H->o, "%s on %s hasn't happened yet. Try: how long until...", tm, dl); return H->o.n; }
    hbFmtSpan(diff, sp, sizeof(sp));
    if (rolled) hbMsg(&H->o, "%s hasn't come yet today, so I took yesterday's: it's been %s (Qld time).", tm, sp);
    else hbMsg(&H->o, "It's been %s since %s on %s (Qld time).", sp, tm, dl);
    return H->o.n;
  }
  if (have_day) {
    const char* hn = hbHolidayName(H);
    long off = today_ld - tld;
    hbDayShort(tld, dl, sizeof(dl), true);
    if (off == 0) hbMsg(&H->o, "%s%sThat's today.", hn ? hn : "", hn ? ": " : "");
    else if (off == 1) hbMsg(&H->o, "%s%s%s was yesterday.", hn ? hn : "", hn ? ": " : "", dl);
    else hbMsg(&H->o, "It's been %ld days since %s%s%s.", off, hn ? hn : "", hn ? ", " : "", dl);
    (void)dl2;
    return H->o.n;
  }
  return 0;
}

// ---- reminders ------------------------------------------------------------------------------------------------

// a word (lower case, apostrophes removed) that can be part of "at 10am on Saturday", "in 2 hours", "tomorrow", "25 December"
static bool hbWhenWord(const char* w, int n) {
  static const char* const L[] = {"at", "on", "in", "this", "next", "the", "of", "and", "a", "an", "tomorrow", "tmrw", "tomorow", "tommorow",
                                  "tmr", "today", "tonight", "day", "month", "months", "after", "noon", "midday", "midnight", "am", "pm", "oclock", "minute",
                                  "minutes", "min", "mins", "hour", "hours", "hr", "hrs", "week", "weeks", "days", "christmas", "xmas", "new",
                                  "year", "years", "easter", "eve"};
  for (size_t i = 0; i < sizeof(L) / sizeof(L[0]); i++) if (hbWordIs(w, n, L[i])) return true;
  int v;
  if (hbWeekdayWord(w, n) >= 0 || hbMonthWord(w, n) > 0 || hbNumberWord(w, n, &v)) return true;
  if (calcIsDig(w[0])) {   // 10am, 10:30pm, 17:30, 9.15am
    int i = 0;
    while (i < n && (calcIsDig(w[i]) || w[i] == ':' || w[i] == '.')) i++;
    if (i == n) return true;
    if (n - i == 2 && (w[i] == 'a' || w[i] == 'p') && w[i + 1] == 'm') return true;
  }
  return false;
}

// 0 = ok, 1 = no time found, 2 = that time has passed, 3 = more than 7 days ahead, 4 = needs am or pm, 5 = needs a time of day
static HB_NOINLINE int hbWhenParse(HbCtx* H, const char* when, uint32_t* due, bool* rolled) {
  uint32_t now = H->c->now_utc;
  long today_ld = ((long)now + HIKE_TZ_SECS) / 86400L;
  long now_lsec = (long)now + HIKE_TZ_SECS;
  *rolled = false;
  // "in 2 hours", "in 30 minutes" (days and weeks go with a time of day below)
  {
    char nm[CHAT_WORK_MAX + 8];
    chatNorm(when, nm, sizeof(nm));
    HbWords w;
    hbSplit(nm, &w);
    for (int i = 0; i + 2 < w.n; i++) {
      if (!hbWordIs(w.p[i], w.l[i], "in")) continue;
      int v = 0;
      bool art = hbWordIs(w.p[i + 1], w.l[i + 1], "a") || hbWordIs(w.p[i + 1], w.l[i + 1], "an");
      if (!art && !hbNumberWord(w.p[i + 1], w.l[i + 1], &v)) continue;
      if (art) v = 1;
      const char* u = w.p[i + 2];
      int ul = w.l[i + 2];
      long secs = 0;
      if (hbWordIs(u, ul, "minute") || hbWordIs(u, ul, "minutes") || hbWordIs(u, ul, "min") || hbWordIs(u, ul, "mins")) secs = 60L * v;
      else if (hbWordIs(u, ul, "hour") || hbWordIs(u, ul, "hours") || hbWordIs(u, ul, "hr") || hbWordIs(u, ul, "hrs")) secs = 3600L * v;
      if (secs > 0) {
        if (secs > REM_MAX_AHEAD_S) return 3;
        *due = now + (uint32_t)secs;
        return 0;
      }
    }
  }
  int cm = 0, ce = 0;
  int cr = hbClockAt(when, 0, &cm, &ce);
  if (cr == -1) return 4;
  long dld = 0;
  char nm2[CHAT_WORK_MAX + 8];
  chatNorm(when, nm2, sizeof(nm2));
  bool have_day = hbFindDay(nm2, today_ld, &dld);
  if (!have_day && (strstr(when, "next ") || strstr(when, "this ") || strstr(when, "month"))) return 1;   // "next month", "this week": say a day
  long due_lsec;
  if (cr == 1 && have_day) {
    if (dld < today_ld) return 2;
    due_lsec = dld * 86400L + (long)cm * 60L;
  } else if (cr == 1) {
    due_lsec = today_ld * 86400L + (long)cm * 60L;
    if (due_lsec <= now_lsec) { due_lsec += 86400L; *rolled = true; }
  } else if (have_day) {
    return 5;
  } else {
    return 1;
  }
  if (due_lsec <= now_lsec) return 2;
  if (due_lsec - now_lsec > REM_MAX_AHEAD_S) return 3;
  *due = (uint32_t)(due_lsec - HIKE_TZ_SECS);
  return 0;
}

// "Sat 28 Nov, 10:00 am (in 4 days)"
static void hbDueLabel(uint32_t due, uint32_t now, char* out, int osz) {
  long dl = (long)due + HIKE_TZ_SECS;
  char d[24], t[14], sp[24];
  hbDayShort(dl / 86400L, d, sizeof(d), false);
  hbFmtClock((int)(dl % 86400L / 60L), t, sizeof(t));
  long delta = ((long)due - (long)now) / 60L;
  if (delta < 1) delta = 1;
  hbFmtSpan(delta, sp, sizeof(sp));
  snprintf(out, osz, "%s, %s Qld time (in %s)", d, t, sp);
}

static const char* hbRemindHelp = "Try: remind me at 10am on Saturday to take my hiking boots. Or: remind me in 2 hours to ...";

// "cancel reminder 2", "cancel my second reminder": 1..3, or 0 if no number is named
static int hbRemNum(const char* padded) {
  static const char* const w[3] = {"1;one;first;1st", "2;two;second;2nd", "3;three;third;3rd"};
  for (int n = 0; n < 3; n++) if (hbHas(padded, w[n])) return n + 1;
  return 0;
}

static HB_NOINLINE int hbRemindChat(HbCtx* H, const char* src, uint16_t id) {
  bool list_q = hbHas(H->padded, "my reminder;my reminders;what reminders;any reminders;do i have a reminder;show reminders;list reminders;list my reminders");
  bool cancel_q = hbHas(H->padded, "cancel my reminder;cancel my reminders;cancel reminder;cancel reminders;cancel the reminder;cancel all my reminders;cancel all reminders;"
                                   "delete my reminder;delete my reminders;delete reminder;delete all reminders;remove my reminder;remove my reminders;remove reminder;"
                                   "clear my reminder;clear my reminders;clear all reminders;forget my reminder;forget my reminders;stop my reminder;stop my reminders;"
                                   "cancel my first reminder;cancel my second reminder;cancel my third reminder");
  static char lc[CHAT_WORK_MAX + 8];
  hbLower(src, lc, sizeof(lc));
  // where the arguments of "remind me ..." start
  static const char* const kw[] = {"remind me", "set a reminder", "set me a reminder", "set reminder", "add a reminder", "make a reminder", "create a reminder"};
  int args = -1;
  for (size_t k = 0; k < sizeof(kw) / sizeof(kw[0]); k++) {
    const char* f = strstr(lc, kw[k]);
    if (!f) continue;
    int at = (int)(f - lc);
    if (at > 0 && calcIsAlpha(lc[at - 1])) continue;
    int e = at + (int)strlen(kw[k]);
    if (calcIsAlpha(lc[e])) continue;
    if (args < 0 || e < args) args = e;
  }
  if (args < 0 && !list_q && !cancel_q) return 0;
  if (hbSafetyWins(H->padded, true)) return 0;   // a real emergency comes first (snake, tick and gear words do not count here)

  if (args < 0 && cancel_q) {
    int have = remindCountFor(id);
    if (!have) { hbMsg(&H->o, "You don't have a reminder set."); return H->o.n; }
    int num = hbRemNum(H->padded);
    bool all = hbHas(H->padded, "all;every;everything;cancel my reminders;cancel reminders;delete my reminders;delete reminders;remove my reminders;"
                                "remove reminders;clear my reminders;clear reminders;stop my reminders;forget my reminders");
    if (num > 0 && !all) {
      RemindItem* r = remindNth(id, num - 1);
      if (!r) { hbMsg(&H->o, "You only have %d reminder%s. Say my reminders to see them.", have, have == 1 ? "" : "s"); return H->o.n; }
      char t[REM_TEXT_MAX + 1];
      strcpy(t, r->text);
      remindCancelNth(id, num - 1);
      hbMsg(&H->o, "Cancelled reminder %d: %s", num, t);
    } else if (all || have == 1) {
      char t[REM_TEXT_MAX + 1];
      strcpy(t, remindNth(id, 0)->text);
      int n = remindCancelAll(id);
      if (n == 1) hbMsg(&H->o, "Cancelled your reminder: %s", t);
      else hbMsg(&H->o, "Cancelled all %d of your reminders.", n);
    } else {
      hbMsg(&H->o, "You have %d reminders. Say cancel reminder 1, 2 or 3, or cancel all.", have);
    }
    return H->o.n;
  }
  if (args < 0 && list_q) {
    int have = remindCountFor(id);
    if (!have) { hbMsg(&H->o, "You don't have a reminder set. %s", hbRemindHelp); return H->o.n; }
    for (int n = 0; n < have; n++) {
      RemindItem* r = remindNth(id, n);
      if (!r) break;
      char lab[64];
      hbDueLabel(r->due, H->c->now_utc, lab, sizeof(lab));
      if (have == 1) hbMsg(&H->o, "Your reminder: %s: %s", lab, r->text);
      else hbMsg(&H->o, "Reminder %d of %d: %s: %s", n + 1, have, lab, r->text);
    }
    return H->o.n;
  }
  if (cancel_q) return 0;   // "remind me ... cancel my reminder" is too mixed up to act on
  if (!H->clk.ok) { hbMsg(&H->o, "My clock isn't set, so I can't set reminders."); return H->o.n; }

  // the words after "remind me": the time part is made of time words only, the rest is the reminder text
  const char* wp[28];
  int wl[28];
  char wlow[28][22];
  int nw = 0;
  {
    const char* s = src + args;
    while (*s && nw < 28) {
      while (*s == ' ') s++;
      if (!*s) break;
      const char* e = s;
      while (*e && *e != ' ') e++;
      wp[nw] = s;
      wl[nw] = (int)(e - s);
      // lower case, without punctuation at the ends or apostrophes
      int k = 0;
      for (const char* q = s; q < e && k < 20; q++) {
        char c = (*q >= 'A' && *q <= 'Z') ? (char)(*q + 32) : *q;
        if (c == '\'') continue;
        if ((c == ',' || c == '.' || c == ';' || c == '!' || c == '?') && (q + 1 == e || q == s)) { if (!(calcIsDig(c) )) continue; }
        wlow[nw][k++] = c;
      }
      wlow[nw][k] = 0;
      nw++;
      s = e;
    }
  }
  int i0 = 0;
  while (i0 < nw && (strcmp(wlow[i0], "please") == 0 || strcmp(wlow[i0], "for") == 0)) i0++;
  auto isWhen = [&](int a, int b) {   // words a .. b-1 are all time words
    if (a >= b) return false;
    for (int i = a; i < b; i++) if (!hbWhenWord(wlow[i], (int)strlen(wlow[i]))) return false;
    return true;
  };
  auto joinWhen = [&](int a, int b, char* out, int osz) {
    int n = 0;
    for (int i = a; i < b && n < osz - 24; i++) n += snprintf(out + n, osz - n, "%s%s", n ? " " : "", wlow[i]);
    out[n] = 0;
  };
  static char when[CHAT_WORK_MAX + 8];
  int tstart = -1, tend = -1;   // the text is words tstart .. tend-1
  int status = 1;
  uint32_t due = 0;
  bool rolled = false;
  bool text_first = i0 < nw && (strcmp(wlow[i0], "to") == 0 || strcmp(wlow[i0], "that") == 0 || strcmp(wlow[i0], "about") == 0);
  {   // "what does that remind me of", "remind me how to tie a knot": not a reminder, leave it to the normal chat
    bool when_start = i0 < nw && hbWhenWord(wlow[i0], (int)strlen(wlow[i0])) && strcmp(wlow[i0], "of") != 0 && strcmp(wlow[i0], "and") != 0 &&
                      strcmp(wlow[i0], "the") != 0 && strcmp(wlow[i0], "a") != 0 && strcmp(wlow[i0], "an") != 0;
    if (!text_first && !when_start) return 0;
  }
  if (!text_first) {
    // "at 10am on Saturday to take my boots": the time first, then " to ", then the text
    int k0 = -1;
    for (int k = i0 + 1; k < nw; k++) if (strcmp(wlow[k], "to") == 0 || strcmp(wlow[k], "that") == 0) { k0 = k; break; }
    if (k0 > 0 && isWhen(i0, k0)) {
      joinWhen(i0, k0, when, sizeof(when));
      status = hbWhenParse(H, when, &due, &rolled);
      tstart = k0 + 1;
      tend = nw;
    } else {
      // "at 10am take my boots": the longest run of time words, then the text
      for (int k = nw - 1; k > i0; k--) {
        if (!isWhen(i0, k)) continue;
        joinWhen(i0, k, when, sizeof(when));
        status = hbWhenParse(H, when, &due, &rolled);
        tstart = k;
        tend = nw;
        break;
      }
    }
  } else {
    // "to take my boots at 10am on Saturday": the text first, the time at the end
    for (int i = i0 + 2; i < nw; i++) {
      if (!isWhen(i, nw)) continue;
      joinWhen(i, nw, when, sizeof(when));
      int st = hbWhenParse(H, when, &due, &rolled);
      if (st == 1) continue;
      status = st;
      tstart = i0 + 1;
      tend = i;
      break;
    }
  }
  if (tstart < 0 || status == 1) {
    if (text_first && nw > i0 + 1) {   // "remind me to pack my boots": ask for the time and keep the text for the answer
      const char* ts = wp[i0 + 1];
      int tl = (int)((wp[nw - 1] + wl[nw - 1]) - ts);
      while (tl > 0 && (ts[tl - 1] == '.' || ts[tl - 1] == '!' || ts[tl - 1] == '?' || ts[tl - 1] == ',')) tl--;
      if (tl > REM_TEXT_MAX) tl = REM_TEXT_MAX;
      if (tl > 0) {
        memcpy(g_rpend_text, ts, tl);
        g_rpend_text[tl] = 0;
        g_rpend_id = id;
        H->who->ask = HA_REMIND;
        hbMsg(&H->o, "What time should I remind you? Say something like 10am, 6:30pm, in 2 hours or tomorrow 6am.");
        return H->o.n;
      }
    }
    hbMsg(&H->o, "I couldn't find a time in that. %s", hbRemindHelp);
    return H->o.n;
  }
  if (status == 2) { hbMsg(&H->o, "That time has already passed. Try a later time, or say tomorrow."); return H->o.n; }
  if (status == 3) { hbMsg(&H->o, "I can only set reminders up to 7 days ahead."); return H->o.n; }
  if (status == 4) { hbMsg(&H->o, "Please give am or pm, for example: remind me at 10am to ..."); return H->o.n; }
  if (status == 5) { hbMsg(&H->o, "What time? For example: remind me at 8am on Saturday to ..."); return H->o.n; }
  while (tstart < tend && (strcmp(wlow[tstart], "to") == 0 || strcmp(wlow[tstart], "that") == 0 || strcmp(wlow[tstart], "about") == 0)) tstart++;
  if (tstart >= tend) { hbMsg(&H->o, "What should I remind you about? %s", hbRemindHelp); return H->o.n; }
  // the text as typed, from the first word to the last (trailing punctuation dropped)
  const char* ts = wp[tstart];
  int tlen = (int)((wp[tend - 1] + wl[tend - 1]) - ts);
  while (tlen > 0 && (ts[tlen - 1] == '.' || ts[tlen - 1] == '!' || ts[tlen - 1] == '?' || ts[tlen - 1] == ',')) tlen--;
  static char text[CHAT_WORK_MAX + 8];
  if (tlen > (int)sizeof(text) - 1) tlen = (int)sizeof(text) - 1;
  memcpy(text, ts, tlen);
  text[tlen] = 0;

  bool cut = false;
  int r = remindAdd(id, H->c->sender, H->c->slen, text, due, &cut);
  char lab[64];
  if (r == 1) {
    hbMsg(&H->o, "You already have %d reminders, which is the limit. Say cancel reminder 1, 2 or 3 first.", REM_PER_PERSON);
    return H->o.n;
  }
  if (r == 3) { hbMsg(&H->o, "You already have that reminder set."); return H->o.n; }
  if (r == 2) { hbMsg(&H->o, "Reminders are full right now. Try again later."); return H->o.n; }
  RemindItem* it = g_rem_last;
  int have = remindCountFor(id);
  hbDueLabel(due, H->c->now_utc, lab, sizeof(lab));
  hbMsg(&H->o, "Reminder set for %s: %s%s", lab, it->text, cut ? " (text cut to fit)" : "");
  if (have == 1) hbMsg(&H->o, "Best effort: lost if the repeater restarts, and everyone on this channel can read it.");
  else hbMsg(&H->o, "You have %d of %d reminders set.", have, REM_PER_PERSON);
  return H->o.n;
}

// ---------------------------------------------------------------------------------------------------------------
// calculator, unit conversions and hiking maths (CalcBot.h). Called after the safety rules, so those always win.
//   "I'm going on a hike, it's 8km and climbs 300m. How long will it take?"  -> Naismith's rule (rough), scaled to the person's pace
//   "how many miles is 10km", "30c in f", "what is 12*(3+4)", "15% of 80"      -> conversions and maths
// Returns the number of messages, or 0 if the sentence is not for the calculator.
static HB_NOINLINE int hbCalcChat(HbCtx* H, const char* text, uint16_t id) {
  CalcHike hk;
  static char ex[BOT_MSG_MAX];
  if (!hbHas(H->padded, "sunset;dark") && calcExtras(text, ex, sizeof(ex))) {
    calcRemember(id, ex);
    hbMsg(&H->o, "%s", ex);
    return H->o.n;
  }
  if (calcHikeParse(text, &hk)) {
    bool timeq = hbHas(H->padded, "how long;how many hours;how many hrs;how many minutes;how many mins;how much time;will it take;would it take;"
                                  "does it take;take me;estimate;naismith;time for;how fast;eta");
    bool startq = hbHas(H->padded, "when should i start;when should i leave;what time should i start;what time should i leave;latest start;"
                                   "when should i set off;what time should i set off;when do i need to start;when do i need to leave");
    bool gradeq = hk.has_climb && hbHas(H->padded, "how steep;gradient;slope;what grade;how hard;steepness;average grade");
    // a trail named with no climb given ("how long is the 4km Natural Bridge walk") is a question about that trail: leave it to the trail lookup
    bool trail_named = !hk.has_climb && hbTrailIn(H, false, false) >= 0;
    if ((timeq || startq) && !trail_named) {
      int need = calcNaismithMin(&hk);
      if (need < 0) {
        hbMsg(&H->o, "Those numbers look off. Give the distance in km (or miles) and the climb in metres, for example: 8km and climbs 300m.");
        return H->o.n;
      }
      char dd[16], cc[16], ds[16], head[96], tm[20], tp[20];
      calcFmt(hk.dist_km, 4, dd, sizeof(dd));
      int hl = snprintf(head, sizeof(head), "%skm%s", dd, hk.one_way ? " one way" : "");
      if (hk.has_climb) { calcFmt(hk.climb_m, 4, cc, sizeof(cc)); hl += snprintf(head + hl, sizeof(head) - hl, " with %sm climb", cc); }
      if (hk.has_desc) { calcFmt(hk.desc_m, 4, ds, sizeof(ds)); snprintf(head + hl, sizeof(head) - hl, " and %sm descent", ds); }
      hbFmtMin(need, tm, sizeof(tm));
      if (H->who->pace_pct) {
        hbFmtMin(need * H->who->pace_pct / 100, tp, sizeof(tp));
        hbMsg(&H->o, "%s: about %s on foot (rough, Naismith's rule), plus rests. At your pace, about %s.", head, tm, tp);
        need = need * H->who->pace_pct / 100;
      } else {
        hbMsg(&H->o, "%s: about %s on foot (rough, Naismith's rule), plus rests.", head, tm);
      }
      HbDay td;
      bool use_start = startq || hbDayInfo(H, &td);   // a question about when to start, or a walk on another day
      char tot[16];
      if (hk.one_way) calcFmt(hk.dist_km * 2.0, 4, tot, sizeof(tot));
      if (use_start) {
        hbDoStartAdvice(H, -1, need);
        if (!hk.one_way && !hk.full) hbMsg(&H->o, "I took %skm as the whole walk. Say 'one way' if you walk it twice.", dd);
      } else {
        if (hk.one_way) hbMsg(&H->o, "That is %skm walked in total (there and back).", tot);
        else if (!hk.full) hbMsg(&H->o, "I took %skm as the whole walk. Say 'one way' if you walk it twice.", dd);
        if (H->clk.ok) {
          int latest = H->clk.set - need - 30;
          if (latest > H->clk.mins) {
            char sl[14], lt[14];
            hbFmtClock(H->clk.set, sl, sizeof(sl));
            hbFmtClock(latest, lt, sizeof(lt));
            hbMsg(&H->o, "To finish 30 min before sunset (about %s), leave by %s.", sl, lt);
          } else {
            hbDaylightVerdict(H, H->clk.mins, need);
          }
        }
        if (!hk.has_climb) hbMsg(&H->o, "No climb given: add something like 'climbs 300m' for a better figure.");
      }
      return H->o.n;
    }
    if (gradeq && !timeq && !startq && !trail_named) {
      int t10 = calcSlopeTenths(hk.climb_m, hk.dist_km);
      char dd[16], cc[16];
      calcFmt(hk.dist_km, 4, dd, sizeof(dd));
      calcFmt(hk.climb_m, 4, cc, sizeof(cc));
      hbMsg(&H->o, "Climbing %sm over %skm is an average slope of about %d.%d%% (roughly Gr %d).", cc, dd, t10 / 10, t10 % 10, calcSlopeGrade(t10));
      hbMsg(&H->o, "The listed grade also counts steps and surface, so check the park page for the track.");
      return H->o.n;
    }
  }
  if (H->clk.ok && calcHikeParse(text, &hk) && hbHas(H->padded, "pace;how fast") && hbHas(H->padded, "sunset;dark")) {
    int left = H->clk.set - H->clk.mins;
    if (left <= 0) hbMsg(&H->o, "The sun has already set. Carry a torch and don't rush.");
    else {
      char v[16], d[16];
      calcFmt(hk.dist_km * 60.0 / left, 2, v, sizeof(v));
      calcFmt(hk.dist_km, 4, d, sizeof(d));
      hbMsg(&H->o, "To finish %skm before sunset you need about %s km/h (rough guide, allow for climbs and rests).", d, v);
    }
    return H->o.n;
  }
  static char ans[BOT_MSG_MAX];
  int r = calcAnswer(text, false, id, ans, sizeof(ans));
  if (r == 0) return 0;
  hbMsg(&H->o, "%s", ans);
  return H->o.n;
}

// ---------------------------------------------------------------------------------------------------------------
// follow-up answers, greetings, plans, and questions about the bot itself

static void hbClearFilters(HikePerson* p) {
  p->sg_dmin = p->sg_dmax = 0;
  p->sg_glo = p->sg_ghi = 0;
  p->sg_tmin = p->sg_tmax = 0;
  p->sg_feat = 0;
  p->sg_town = p->sg_region = -1;
  p->sg_off = 0;
}

// "What kind of walk?": the next short answer (easy, short, a waterfall, a place) is the answer
static HB_NOINLINE int hbAskWalk(HbCtx* H) {
  hbClearFilters(H->who);
  H->who->ask = HA_WALK;
  hbMsg(&H->o, "What kind of walk? Say easy or hard, short or long, something to see (waterfall, lookout, swim) and a place.");
  return H->o.n;
}

// the person's walk wishes so far are kept in their search (sg_*); the place is asked for first
static HB_NOINLINE int hbAskPlace(HbCtx* H, bool near_me) {
  H->who->ask = HA_PLACE;
  if (near_me) hbMsg(&H->o, "I can't tell where you are from here. Which town or region are you near? Add easy, short or a waterfall if you like.");
  else hbMsg(&H->o, "Which town or region? For example Springbrook, Gold Coast or Brisbane.");
  return H->o.n;
}

// the answer to "what kind of walk?" or "which town or region?": reads the wishes out of the short reply, keeps the earlier ones,
// asks for a place if there is none yet, and lists walks. 0 = the reply held nothing about a walk (so it is another question).
static HB_NOINLINE int hbWalkAnswer(HbCtx* H, HbWords* w) {
  HikePerson* P = H->who;
  HikePerson old = *P;
  hbReadFilters(H, w);
  if (!hbHasFilters(P)) { *P = old; return 0; }
  if (!P->sg_ghi) { P->sg_glo = old.sg_glo; P->sg_ghi = old.sg_ghi; }
  if (!P->sg_tmin && !P->sg_tmax) { P->sg_tmin = old.sg_tmin; P->sg_tmax = old.sg_tmax; }
  P->sg_feat |= old.sg_feat;
  if (!P->sg_dmin && !P->sg_dmax) { P->sg_dmin = old.sg_dmin; P->sg_dmax = old.sg_dmax; }
  if (P->sg_town < 0 && P->sg_region < 0) { P->sg_town = old.sg_town; P->sg_region = old.sg_region; }
  P->ask = HA_NONE;
  if (P->sg_town < 0 && P->sg_region < 0) return hbAskPlace(H, false);   // town first
  bool place_only = P->sg_glo == 0 && P->sg_ghi == 0 && P->sg_tmin == 0 && P->sg_tmax == 0 && P->sg_dmin == 0 && P->sg_dmax == 0 && P->sg_feat == 0;
  if (place_only) {   // just a place: the same list as the !trails tree
    const char* nm = P->sg_town >= 0 ? TRAIL_TOWNS[P->sg_town].name : TRAIL_REGIONS[P->sg_region].name;
    char q[TRAILBOT_QUERY_MAX + 8];
    snprintf(q, sizeof(q), "%s", nm);
    int n = trailbotLookup(q, H->c->node_name, H->o.out);
    P->sg_town = P->sg_region = -1;
    if (n > 0) return n;
  }
  return hbSuggestList(H, false);
}

// a question the bot asked this person a moment ago (HA_*): a short answer is read as the answer. Any other message is a new
// question: the state is cleared and 0 is returned, so the normal handling goes on.
static HB_NOINLINE int hbPending(HbCtx* H, const char* src, uint16_t rid) {
  HikePerson* P = H->who;
  uint8_t ask = P->ask;
  int ask_a = P->ask_a;
  P->ask = HA_NONE;   // used up, unless it is set again below
  if (ask == HA_NONE || hbWordCount(H->norm) > 8) return 0;
  HbWords* w = hbCopyWords(&H->w, 0);
  if (ask == HA_WALK || ask == HA_PLACE || ask == HA_DEST) {
    HbWords* w1 = hbCopyWords(&H->w, 1);
    HbHit th = hbFind(w1, 1);
    if (th.ok && th.dist == 0) return 0;   // a trail is named: the normal lookups answer that
  }
  switch (ask) {
    case HA_WALK:
    case HA_PLACE:
      if (hbHas(H->padded, "not sure;do not know;no idea;anywhere;whatever;you choose;you pick;surprise me;anything;dunno;idk;does not matter"))
        return hbAskPlace(H, false);   // no wishes at all: the place is the one thing I need
      return hbWalkAnswer(H, w);
    case HA_DEST:
      if (hbHas(H->padded, "not sure;do not know;no idea;undecided;anywhere;whatever;you choose;you pick;surprise me;something;anything;"
                           "dunno;idk;not yet;have not decided;somewhere"))
        return hbAskWalk(H);
      return hbWalkAnswer(H, w);
    case HA_TRAIL: {
      HbHit h = hbFind(w, 1);
      if (!h.ok) return 0;
      P->last_trail = (int16_t)h.idx;
      return hbDoFacet(H, h.idx, (ask_a & HF_TIME) != 0, (ask_a & HF_DIST) != 0, (ask_a & HF_GRADE) != 0, (ask_a & HF_KIDS) != 0,
                       (ask_a & HF_FEAT) != 0);
    }
    case HA_COMPARE: {
      HbHit h = hbFind(w, 1);
      if (!h.ok || h.idx == ask_a) return 0;
      P->last_trail = (int16_t)h.idx;
      return hbDoCompare(H, ask_a, h.idx);
    }
    case HA_REMIND: {
      if (g_rpend_id != rid || !g_rpend_text[0]) return 0;
      // every word of the reply must be a time word ("10am", "tomorrow 6am", "in 2 hours")
      int nw = 0;
      bool all = true;
      for (const char* s = src; *s;) {
        while (*s == ' ') s++;
        if (!*s) break;
        const char* e = s;
        while (*e && *e != ' ') e++;
        char tok[24];
        int k = 0;
        for (const char* q = s; q < e && k < 22; q++) tok[k++] = (*q >= 'A' && *q <= 'Z') ? (char)(*q + 32) : *q;
        while (k > 0 && (tok[k - 1] == '.' || tok[k - 1] == ',' || tok[k - 1] == '!' || tok[k - 1] == '?')) k--;
        tok[k] = 0;
        if (k > 0) { nw++; if (!hbWhenWord(tok, k)) all = false; }
        s = e;
      }
      if (!all || nw == 0 || nw > 8) return 0;
      static char comp[CHAT_WORK_MAX + REM_TEXT_MAX + 40];
      snprintf(comp, sizeof(comp), "remind me %s to %s", src, g_rpend_text);
      g_rpend_id = 0;
      return hbRemindChat(H, comp, rid);
    }
    case HA_FINISH: {   // "Are you finished?"
      if (!P->t_start) return 0;
      int yn = hbYesNo(H);
      if (yn == 1) return hbDoFinish(H, ask_a);
      if (yn == 2) {
        int dir = hbCkDir(H, true);   // "no, I'm only at the bottom": a checkpoint
        if (dir >= 0) return hbCheckpoint(H, dir);
        hbMsg(&H->o, "OK, I'll keep timing you.");
        return H->o.n;
      }
      return 0;   // not an answer: the message is dealt with as usual and the timer keeps running
    }
    case HA_RESTART: {   // "Drop the old timer and start a new one?"
      int yn = hbYesNo(H);
      if (yn == 1) return hbDoStart(H, (ask_a & 0xFF) - 8, (ask_a & 0x4000) != 0, true);
      if (yn == 2) {
        hbMsg(&H->o, "OK, your timer keeps running.");
        return H->o.n;
      }
      return 0;
    }
    case HA_CKTRAIL: {   // "Which hike is that?"
      int dir = ask_a & 3;
      int t = HT_NONE;
      HbHit h = hbFind(w, 1);
      if (h.ok && h.dist == 0) t = h.idx;
      else if (hbHas(H->padded, HB_OFFTRAIL_PHRASES)) t = HT_OFFTRAIL;
      else if (hbHas(H->padded, "not sure;no idea;do not know;dunno;skip;never mind;forget it")) {
        hbMsg(&H->o, "No worries. Well done anyway!");
        return H->o.n;
      } else if (hbUnlistedName(H)) t = HT_UNKNOWN;
      if (t == HT_NONE) return 0;
      if (t >= 0) P->last_trail = (int16_t)t;
      if (t >= 0) hbMsg(&H->o, "The %s, nice. How long did it take to get there?", TRAILS[t].name);
      else hbMsg(&H->o, "Righto. How long did it take to get there?");
      P->ask = HA_CKDUR;
      P->ask_a = (int16_t)((t + 8) | (dir << 8));
      return H->o.n;
    }
    case HA_CKDUR: {   // "How long did it take to get there?"
      int t = (ask_a & 0xFF) - 8;
      int dir = (ask_a >> 8) & 3;
      int d = hbParseDuration(H->norm);
      if (d >= 0 && d <= 7 * 24 * 60) {
        hbCkReply(H, d, dir, t, false);
        return H->o.n;
      }
      if (hbHas(H->padded, "not sure;no idea;do not know;dunno;skip;never mind;forget it")) {
        hbMsg(&H->o, "No worries, well done!");
        return H->o.n;
      }
      return 0;
    }
    case HA_HOWWAS: {   // "How was it?"
      int fb = hbFeedbackKind(H->padded);
      if (!fb) return 0;
      CtxPerson* cp = ctxPerson(rid);
      cp->fb = (uint8_t)fb;
      cp->fb_trail = (int16_t)((ask_a & 0xFF) - 8);
      if (cp->fb_trail < 0) cp->fb_trail = -1;
      switch (fb) {
        case HFB_LOVED:   hbMsg(&H->o, "Glad you loved it! I'll remember that."); break;
        case HFB_STEEP:   hbMsg(&H->o, "Steep ones earn the view. I'll go easy on the climbs when I suggest your next walk."); break;
        case HFB_HARD:    hbMsg(&H->o, "Sounds like a tough one, good effort. I'll suggest gentler walks next time."); break;
        case HFB_EASY:    hbMsg(&H->o, "An easy one is a fine day out. Ask me for something harder when you're ready."); break;
        case HFB_CROWDED: hbMsg(&H->o, "Crowds, eh. An early start or a weekday helps next time."); break;
        case HFB_WET:     hbMsg(&H->o, "Wet and muddy comes with the green. Hope you dried out."); break;
        case HFB_SHORT:   hbMsg(&H->o, "Short and sweet is a good one too. Ask me for a longer one if you want."); break;
        default:          hbMsg(&H->o, "Fair enough. Can't win them all."); break;
      }
      return H->o.n;
    }
  }
  return 0;
}

// "hello", "hi trailbot", "morning": nothing but greeting words
static bool hbGreetOnly(HbCtx* H) {
  static const char* const core = "hello;hi;hey;howdy;yo;hiya;heya;hullo;morning;afternoon;evening;greetings;sup";
  static const char* const fill = "good;day;there;you;bot;friend;everyone;all;again;folks;guys";
  int n = hbWordCount(H->norm);
  if (n == 0 || n > 4) return false;
  char nn[48];
  chatNorm(H->c->node_name, nn, sizeof(nn));
  bool has_core = false;
  const char* p = H->norm;
  while (*p) {
    const char* e = strchr(p, ' ');
    int l = e ? (int)(e - p) : (int)strlen(p);
    bool ok = false;
    if (hbWordIn(p, l, core)) { ok = true; has_core = true; }
    else if (hbWordIn(p, l, fill)) ok = true;
    else {   // the repeater's own name ("hi trailbot")
      const char* q = nn;
      while (*q) {
        const char* qe = strchr(q, ' ');
        int ql = qe ? (int)(qe - q) : (int)strlen(q);
        if (ql == l && memcmp(q, p, l) == 0) { ok = true; break; }
        if (!qe) break;
        q = qe + 1;
      }
    }
    if (!ok) return false;
    if (!e) break;
    p = e + 1;
  }
  return has_core;
}

// A hello. A third of the time (in turn) it is one of the old replies; the rest know the time of day and whether this person has
// been here before. A second hello is never an accusation: it is somebody coming back.
static HB_NOINLINE int hbGreet(HbCtx* H, const char* text) {
  const HikeCtx* c = H->c;
  HikePerson* P = H->who;
  char name[CHAT_NAME_MAX + 8];
  chatCleanName(c->sender, c->slen, name);
  if (g_lc_greeting) {   // LastChat.h has already said hello: just carry on the conversation
    if (P->last_trail >= 0) hbMsg(&H->o, "Last time we talked about %s. How did it go?", TRAILS[P->last_trail].name);
    else hbMsg(&H->o, "What can I do for you today?");
    return H->o.n;
  }
  static uint8_t cyc = 255;
  cyc = (cyc == 255) ? (uint8_t)(c->seed % 3) : (uint8_t)((cyc + 1) % 3);
  bool known = H->prev_ts != 0 && c->now_utc != 0 && c->now_utc >= H->prev_ts;
  uint32_t gap = known ? c->now_utc - H->prev_ts : 0;
  int alt = (int)((c->seed >> 3) & 1);
  if (cyc == 0 && !(known && gap < 600)) return hbChat(H, text);   // the old replies (never right after the last hello)
  if (known) {
    if (gap < 600) {
      if (alt) hbMsg(&H->o, "Hi again, %s. Anything else?", name);
      else hbMsg(&H->o, "Hello again, %s. What can I do for you?", name);
    } else if (gap < 3UL * 3600UL) {
      if (alt) hbMsg(&H->o, "G'day again, %s. What do you need?", name);
      else hbMsg(&H->o, "Back again, %s? How can I help?", name);
    } else if (gap >= 3UL * 3600UL && cyc != 0 && ctxFindPerson(chatHash(name, (int)strlen(name))) &&
               ctxFindPerson(chatHash(name, (int)strlen(name)))->fb_trail >= 0 &&
               (ctxFindPerson(chatHash(name, (int)strlen(name)))->fb == HFB_STEEP || ctxFindPerson(chatHash(name, (int)strlen(name)))->fb == HFB_HARD ||
                ctxFindPerson(chatHash(name, (int)strlen(name)))->fb == HFB_LOVED)) {
      CtxPerson* fcp = ctxFindPerson(chatHash(name, (int)strlen(name)));
      const char* tn = TRAILS[fcp->fb_trail].name;
      if (fcp->fb == HFB_LOVED) hbMsg(&H->o, "Welcome back, %s. You loved the %s last time. Want something similar?", name, tn);
      else hbMsg(&H->o, "Welcome back, %s. The %s was a tough one last time. Fancy something gentler?", name, tn);
      fcp->fb_trail = -1;   // said once
    } else if (P->last_trail >= 0 && cyc == 2) {
      hbMsg(&H->o, "Welcome back, %s. Last time we talked about %s. How did it go?", name, TRAILS[P->last_trail].name);
    } else if (gap < 18UL * 3600UL) {
      if (alt) hbMsg(&H->o, "Good to see you again, %s.", name);
      else hbMsg(&H->o, "Welcome back, %s. How can I help?", name);
    } else {
      if (alt) hbMsg(&H->o, "Welcome back, %s. It's been a while.", name);
      else hbMsg(&H->o, "Good to see you again, %s. What's the plan?", name);
    }
    // now and then ask "How are you?": 1 in 4, once a day, never on a first visit, never right after a quick repeat, and not when
    // they have a health problem on record (the greeting asks about that) or the reply already ends in a question
    if (gap >= 600 && c->now_utc != 0 && H->o.n > 0 && ((c->seed >> 6) & 3) == 0) {
      CtxPerson* cp = ctxPerson(chatHash(name, (int)strlen(name)));
      uint16_t day = (uint16_t)(c->now_utc / 86400UL + 1);
      char* last = H->o.out[H->o.n - 1];
      int ll = (int)strlen(last);
      if (cp->how_day != day && !ctxHealth(cp) && ll > 0 && last[ll - 1] != '?' && ll + 13 <= H->o.budget) {
        strcat(last, " How are you?");
        cp->how_day = day;
      }
    }
    return H->o.n;
  }
  if (!H->clk.ok) return hbChat(H, text);
  int m = H->clk.mins;
  if (m >= 22 * 60 || m < 60) {   // 10pm to 1am
    if (alt) hbMsg(&H->o, "You're up late, %s! What can I do for you?", name);
    else hbMsg(&H->o, "Hello %s, you're up late. How can I help?", name);
  } else if (m < 6 * 60) {        // 1am to 6am
    if (alt) hbMsg(&H->o, "You're up early, %s! What's the plan?", name);
    else hbMsg(&H->o, "Hello %s, you're up early. How can I help?", name);
  } else if (m < 12 * 60) {
    if (alt) hbMsg(&H->o, "Good morning, %s. Where are you headed today?", name);
    else hbMsg(&H->o, "Morning, %s! How can I help?", name);
  } else if (m < 17 * 60) {
    if (alt) hbMsg(&H->o, "Afternoon, %s! What are you up to?", name);
    else hbMsg(&H->o, "G'day %s, good afternoon. How can I help?", name);
  } else {
    if (alt) hbMsg(&H->o, "Good evening, %s. How was the day?", name);
    else hbMsg(&H->o, "Evening, %s! How can I help?", name);
  }
  return H->o.n;
}

// "I will be hiking today": a plan. The bot asks where, and holds the question open so "Springbrook" or "easy" is the answer.
static HB_NOINLINE int hbPlanChat(HbCtx* H) {
  if (hbWordCount(H->norm) > 12) return 0;
  if (!hbHas(H->padded, "i will be hiking;i will be walking;i will go hiking;i will go for a hike;i will go for a walk;i am going hiking;"
                        "i am going for a hike;i am going for a walk;i am going on a hike;i am going on a walk;i am going bushwalking;"
                        "i am hiking today;i am walking today;we will be hiking;we will be walking;we are going hiking;"
                        "we are going for a hike;we are going for a walk;we are going on a hike;we are going on a walk;"
                        "i am planning a hike;i am planning a walk;i am planning to hike;i am planning to walk;planning a hike;"
                        "planning a walk;going hiking;going for a hike;going for a walk;going on a hike;going on a walk;"
                        "going bushwalking;hiking today;hiking tomorrow;walking today;walking tomorrow;hiking this weekend;"
                        "hiking this morning;hiking this afternoon;hiking later;walking later;i will hike;i will walk;i am going to hike;"
                        "i am going to walk"))
    return 0;
  if (hbHas(H->padded, "suggest;recommend;ideas;idea;easy;hard;short;long;waterfall;lookout;swim;moderate;steep;kids;family;looking for;find me;"
                       "something;anything"))
    return 0;   // they are already saying what they want: the walk search answers that
  HbWords* w = hbCopyWords(&H->w, 2);
  HbHit th = hbFind(w, 7);
  if (th.ok && th.dist == 0) return 0;   // a trail, town or region is named: the normal lookups answer that
  char name[CHAT_NAME_MAX + 8];
  chatCleanName(H->c->sender, H->c->slen, name);
  static uint8_t cyc = 255;
  cyc = (cyc == 255) ? (uint8_t)(H->c->seed % 3) : (uint8_t)((cyc + 1) % 3);
  if (cyc == 0) hbMsg(&H->o, "Nice one, %s. Where are you headed? Tell me a trail or town, or what kind of walk you'd like.", name);
  else if (cyc == 1) hbMsg(&H->o, "Sounds good, %s. Which trail or town? Or say easy, short or a waterfall and I'll suggest something.", name);
  else hbMsg(&H->o, "Enjoy it, %s! Where to? Give me a trail or town and I can check times and sunset.", name);
  if (H->clk.ok && hbHas(H->padded, "today;this morning;this afternoon;tonight;later;now")) {
    char t[14];
    hbFmtClock(H->clk.set, t, sizeof(t));
    hbMsg(&H->o, "Sunset today is about %s. Say I am starting now when you set off and I'll time the walk.", t);
  } else {
    hbMsg(&H->o, "Say I am starting now when you set off, and I'll time the walk.");
  }
  hbClearFilters(H->who);
  H->who->ask = HA_DEST;
  return H->o.n;
}

// questions about the bot itself ("how are you feeling?", "what LLM are you?", "what can you do?"). 0 = not one.
static void hbPeopleTimers(const HikeCtx* c, int* people, int* timers) {
  *people = 0;
  *timers = 0;
  for (int i = 0; i < HIKE_PEOPLE; i++) {
    if (g_hike_people[i].id) (*people)++;
    if (g_hike_people[i].id && hikeTimerLive(&g_hike_people[i], c->now_utc)) (*timers)++;
  }
}

// "good, and you?" / "fine thanks, how about you?": answer the feeling, then answer the question back honestly from the bot's own readings
static HB_NOINLINE int hbAndYou(HbCtx* H) {
  const HikeCtx* c = H->c;
  int nw = hbWordCount(H->norm);
  if (nw > 8) return 0;
  bool asks = hbHas(H->padded, "and you;how about you;what about you;and yourself;how about yourself;what about yourself;wbu;hbu;and u;you too;and how are you");
  if (!asks && H->question && nw <= 5) {   // "good, you?"
    const char* lw = strrchr(H->norm, ' ');
    lw = lw ? lw + 1 : H->norm;
    asks = strcmp(lw, "you") == 0 || strcmp(lw, "yourself") == 0;
  }
  if (!asks) return 0;
  bool pos = hbHas(H->padded, "good;great;fine;well;not bad;pretty good;all good;grand;excellent;happy;ok;okay;alright;beauty;fantastic;wonderful;sweet;cannot complain;no complaints;ripper;doing well");
  bool neg = hbHas(H->padded, "bad;not good;terrible;awful;rough;tired;exhausted;sick;sore;stressed;busy;not great;meh;so so;down;flat;over it;wrecked");
  char name[CHAT_NAME_MAX + 8];
  chatCleanName(c->sender, c->slen, name);
  CtxPerson* cp = ctxFindPerson(chatHash(name, (int)strlen(name)));
  bool asked = cp && ctxKindFresh(cp, c->now_utc, g_chat_tick) && cp->last_kind == LK_HOWARE;
  if (!(pos || neg || asked || nw <= 3)) return 0;
  int people, timers;
  hbPeopleTimers(c, &people, &timers);
  static char mood[4 * (HIKE_PART_MAX + 16)];
  if (!selfAnswer(&c->self, SELF_MOOD, c->seed, people, timers, remindCount(), mood, sizeof(mood))) return 0;
  char ack[48];
  if (neg && !pos) snprintf(ack, sizeof(ack), "Sorry to hear that, %s.", name);
  else if (pos) snprintf(ack, sizeof(ack), "Glad to hear it, %s.", name);
  else snprintf(ack, sizeof(ack), "Cheers, %s.", name);
  if (!strchr(mood, '~') && (int)(strlen(ack) + 1 + strlen(mood)) <= H->o.budget) hbMsg(&H->o, "%s %s", ack, mood);
  else {
    hbMsg(&H->o, "%s", ack);
    hbParts(&H->o, mood);
  }
  return H->o.n;
}

static HB_NOINLINE int hbSelfChat(HbCtx* H) {
  const HikeCtx* c = H->c;
  static char tx[4 * (HIKE_PART_MAX + 16)];
  {
    int ay = hbAndYou(H);
    if (ay > 0) return ay;
  }
  {   // the bot's own small life: what it does all day, what it fears ... (before "what can you do", which is about its features)
    int lt = lifeTopic(H->padded);
    if (lt >= 0 && lifeAnswer(&c->self, lt, c->seed, tx, sizeof(tx))) {
      hbParts(&H->o, tx);
      return H->o.n;
    }
  }
  int ab = aboutTopic(H->padded, hbWordCount(H->norm));
  if (ab >= ABOUT_D_TRAILS) {   // a part of what I can do: not if a trail, town or region is named (that is a lookup)
    HbWords* w = hbCopyWords(&H->w, 0);
    HbHit h = hbFind(w, 7);
    if (h.ok && h.dist == 0) ab = ABOUT_NONE;
  }
  if (ab != ABOUT_NONE && aboutAnswer(ab, c->relay, c->relay_n, c->seed, tx, sizeof(tx))) {
    hbParts(&H->o, tx);
    return H->o.n;
  }
  int st = selfTopic(H->padded);
  if (st != SELF_NONE) {
    int people, timers;
    hbPeopleTimers(c, &people, &timers);
    if (selfAnswer(&c->self, st, c->seed, people, timers, remindCount(), tx, sizeof(tx))) {
      hbParts(&H->o, tx);
      return H->o.n;
    }
  }
  return 0;
}

static HB_NOINLINE int hbWildExact(HbOut* o, const char* q);
static HB_NOINLINE int hbWildList(HbOut* o, int kind, int idx);
static HB_NOINLINE int hikebotCore(const HikeCtx* c, const char* text, char out[][BOT_MSG_MAX + 1]) {
  hbStart();
  static HbCtx H;   // static: keeps the stack small
  memset(&H, 0, sizeof(H));
  H.c = c;
  H.o.out = out;
  H.o.n = 0;
  int prefix = (int)strlen(c->node_name) + 2;
  if (prefix > 39) prefix = 39;
  H.c_text = text;
  H.o.budget = BOT_MSG_MAX - prefix;
  if (H.o.budget > BOT_TEXT_MAX) H.o.budget = BOT_TEXT_MAX;
  if (H.o.budget < 30) return 0;

  if (c->calc_only) {   // calcchan: only calculator and conversion requests, nothing remembered and no memory slot used
    char cn[CHAT_NAME_MAX + 8];
    chatCleanName(c->sender, c->slen, cn);
    static char cans[BOT_MSG_MAX];
    if (calcAnswer(text, true, chatHash(cn, (int)strlen(cn)), cans, sizeof(cans)) == 0) return 0;
    hbMsg(&H.o, "%s", cans);
    return H.o.n;
  }

  static char dtxt[CHAT_WORK_MAX + 40];   // the text with day-first dates (25/12) written out, for the time and reminder code
  hbSlashDates(text, dtxt, sizeof(dtxt));
  chatNorm(dtxt, H.norm, sizeof(H.norm));
  snprintf(H.padded, sizeof(H.padded), " %s ", H.norm);
  {   // a signal test needs nothing remembered: no memory slot is used for it (and none for anything else on a test channel)
    char tq[TRAILBOT_QUERY_MAX + 8];
    trailbotNorm(text, tq, sizeof(tq));
    bool exact_test = strcmp(tq, "test") == 0 || strcmp(tq, "ping") == 0;
    if (c->test_only) {   // test channel: only the signal-test commands, nothing else
      if (!exact_test && !hbHas(H.padded, HB_RADIO_PHRASES)) return 0;
      hbClockInit(c->now_utc, &H.clk);
      return hbDoTest(&H);
    }
    if (exact_test) {
      hbClockInit(c->now_utc, &H.clk);
      return hbDoTest(&H);
    }
  }

  char name[CHAT_NAME_MAX + 8];
  chatCleanName(c->sender, c->slen, name);
  H.who = hikePersonFor(chatHash(name, (int)strlen(name)), c->now_utc);
  hbClockInit(c->now_utc, &H.clk);
  for (const char* q = text; *q; q++) if (*q == '?') H.question = true;
  hbSplit(H.norm, &H.w);
  HikePerson* P = H.who;

  if (H.norm[0] == 0) return hbChat(&H, text);   // just "!"

  bool q_words = H.question || hbHas(H.padded, "should i;what time;when should;if i;can i;is it;how long;will i");
  bool gearish = hbHas(H.padded, "kit;bandage;bandages;pack;packing;carry;gear;what to take;should i take;to take;what to bring;"
                                 "to bring;should i bring;to pack;what should i wear;checklist;equipment");

  H.prev_ts = P->last_ts;                       // when this person last wrote (for "welcome back")
  if (c->now_utc) P->last_ts = c->now_utc;
  if (P->ask) {   // the bot just asked this person something: a short answer is read as the answer; anything else clears it
    if (hbSafetyWins(H.padded, gearish)) P->ask = HA_NONE;
    else {
      int pr = hbPending(&H, dtxt, chatHash(name, (int)strlen(name)));
      if (pr > 0) return pr;
    }
  }

  // reminders ("remind me at 10am on Saturday to take my hiking boots"). Before the hike timer, so "remind me to start at 6am" does not start a timer.
  {
    int rr = hbRemindChat(&H, dtxt, chatHash(name, (int)strlen(name)));
    if (rr > 0) return rr;
  }

  // 4. hike timer
  bool has_finish = hbHas(H.padded, "finished;finish hike;finished hike;finished the hike;finished my hike;finished the walk;finished my walk;"
                                    "done hiking;done the hike;done the walk;back at the car;back at the carpark;made it back;got back;"
                                    "i am back;completed the hike;completed the walk;completed;stop the timer;stop timer;end timer;"
                                    "hike done;walk done;hike complete;walk complete;all done");
  bool has_start = hbHas(H.padded, "starting now;starting my hike;starting the hike;starting my walk;starting the walk;starting out;"
                                   "setting off;set off now;heading out;head out;off we go;start the timer;start timer;start hike;"
                                   "begin hike;beginning my hike;hit the trail;hitting the trail;at the trailhead;leaving now;"
                                   "starting a hike;starting a walk;starting off;i am starting;we are starting");
  if (!has_start && hbHas(H.padded, "starting the;starting my;starting our;starting a;beginning the;beginning my;beginning a") &&
      hbHas(H.padded, "track;trail;walk;hike;circuit;loop;climb;summit;peak;falls;lookout;ridge"))
    has_start = true;   // "starting the Barney Peak walk"
  // "I'm starting the Twin Falls walk tomorrow" is a plan for another day: work out the daylight, don't start a timer now
  // finishing a walk back where it started ("back at the start / the bottom / the top") counts too, after a checkpoint or a timer
  if (!has_finish && (P->t_start || P->t_mid) &&
      hbHas(H.padded, "back at the start;back at the bottom;back at the trailhead;back at the top;back to the car;back to the start;back to the bottom;"
                      "back to the trailhead;back at my car;back at the cars;made it back to the car;made it back to the start;made it back to the bottom;"
                      "made it back to the top;made it back to the trailhead"))
    has_finish = true;
  int ck_dir = (!q_words && !has_start && !has_finish) ? hbCkDir(&H, P->t_start != 0) : -1;   // "I made it to the top", "halfway"
  bool plan_day = false;
  if (has_start && !q_words) {
    HbDay pd;
    if (hbDayInfo(&H, &pd)) { plan_day = true; has_start = false; }
  }

  // 1. exact commands
  {
    char q[TRAILBOT_QUERY_MAX + 8];
    trailbotNorm(text, q, sizeof(q));
    bool timer_msg = !q_words && (has_start || has_finish || ck_dir >= 0);   // "starting the Mt Barney track now" is a timer, not a lookup
    bool fix_reply = P->t_start && (P->t_trail == HT_NONE || (P->flags & HP_ASSUMED)) && strncmp(q, "trails", 6) != 0 &&
                     trailbotFindTrail(q) >= 0;   // a trail name answering "Not right? Name the trail": handled below
    int n = (timer_msg || fix_reply) ? -1 : trailbotLookup(text, c->node_name, out);
    if (n >= 0) {
      if (strncmp(q, "trails", 6) != 0) {
        int t = trailbotFindTrail(q);
        if (t >= 0) P->last_trail = (int16_t)t;
      }
      return n;
    }
    if (!timer_msg && !fix_reply) {
      int w = hbWildExact(&H.o, q);   // !koala, !frogs, !birds, !plants, !wildlife
      if (w > 0) return w;
    }
  }

  // a request for the list of fungi (nothing about eating them)
  if (hbHas(H.padded, "what fungi;which fungi;list fungi") && !hbHas(H.padded, "eat;ate;eaten;sick;poisoned")) {
    int w = hbWildList(&H.o, 1, wildFindCat("fungi"));
    if (w > 0) return w;
  }

  // 2. safety first
  if (hbSafetyWins(H.padded, gearish)) return hbChat(&H, text);

  // 3. radio check
  if (hbHas(H.padded, HB_RADIO_PHRASES)) {
    return hbDoTest(&H);
  }

  // 3b. questions about the bot itself, and plain greetings
  {
    int sr = hbSelfChat(&H);
    if (sr > 0) return sr;
    if (hbGreetOnly(&H)) return hbGreet(&H, text);
  }

  bool offtrail_say = hbHas(H.padded, HB_OFFTRAIL_PHRASES);
  if (P->flags & HP_AWAIT_DUR) {
    int d = hbParseDuration(H.norm);
    if (d >= 0 && !has_start) {
      int t = hbPickHike(&H, false, NULL);
      return hbDoFinish(&H, t);
    }
  }
  if (has_finish && !q_words) {
    int t = hbPickHike(&H, false, NULL);
    return hbAskFinish(&H, t);   // always asks "Are you finished?" when a timer is running
  }
  if (has_start && !q_words) {
    bool assumed = false;
    int t = hbPickHike(&H, true, &assumed);
    return hbDoStart(&H, t, assumed);
  }
  if (ck_dir >= 0) return hbCheckpoint(&H, ck_dir);
  // a running timer whose hike was assumed (or not known): a short message naming the right trail, or saying off trail, corrects it
  if (P->t_start && !q_words && (P->t_trail == HT_NONE || (P->flags & HP_ASSUMED)) && hbWordCount(H.norm) <= 7) {
    int nt = HT_NONE;
    HbWords& w3 = *hbCopyWords(&H.w, 1);
    HbHit h3 = hbFind(&w3, 1);
    if (h3.ok && h3.dist == 0) nt = h3.idx;
    else if (offtrail_say) nt = HT_OFFTRAIL;
    else if ((P->flags & HP_ASSUMED) && hbUnlistedName(&H)) nt = HT_UNKNOWN;
    if (nt != HT_NONE && nt != P->t_trail) {
      P->t_trail = (int16_t)nt;
      P->last_trail = (int16_t)nt;
      P->flags &= ~(HP_ASSUMED | HP_OFFTRAIL);
      {   // reply and stop: this message was the correction
        if (nt >= 0) {
          HikeInfo inf;
          hbParseInfo(TRAILS[nt].info, &inf);
          int need = hbNeedMin(P, &inf);
          char d[20];
          if (need >= 0) {
            hbFmtMin(need, d, sizeof(d));
            hbMsg(&H.o, "OK, timing you on %s. Allow %s%s.", TRAILS[nt].name, inf.tapprox ? "about " : "up to ", d);
          } else {
            hbMsg(&H.o, "OK, timing you on %s. I don't have a listed time for it.", TRAILS[nt].name);
          }
        } else if (nt == HT_OFFTRAIL) {
          hbMsg(&H.o, "OK, timing your off-trail hike. I have no listed time, so I'll just time it.");
          hbOffTrailReminder(&H);
        } else {
          hbMsg(&H.o, "OK, I'll just time it. I don't have that hike listed.");
        }
        return H.o.n;
      }
    }
  }
  // a trail named while a timer without a trail is running: attach it
  if (P->t_start && P->t_trail == HT_NONE) {
    HbWords& w2 = *hbCopyWords(&H.w, 0);
    HbHit h = hbFind(&w2, 1);
    if (h.ok && h.dist == 0) { P->t_trail = (int16_t)h.idx; }
  }
  // "I'm going off trail": remembered for their next hike timer
  if (offtrail_say && !q_words && hbHas(H.padded, "i am;im;we are;were;going;heading;doing;about to;gonna;i will;we will;planning"))
    P->flags |= HP_OFFTRAIL;

  // 5. more of the last walk search
  if (P->last_intent == HI_SUGGEST && hbWordCount(H.norm) <= 4 &&
      hbHas(H.padded, "more;another;what else;anything else;others;next;more options;other options;show me more;give me more")) {
    return hbSuggestList(&H, true);
  }

  // 4b. astronomy, landmarks and trail searches by feature or distance
  {
    int xr = hbExtra(&H);
    if (xr > 0) return xr;
  }

  // 5a. time until and since ("how long until 5pm", "how many days until Christmas", "how long have I been walking")
  {
    int tr = hbTimeChat(&H, dtxt);
    if (tr > 0) return tr;
  }

  // 5a. calculator, unit conversions, hiking maths (after the safety rules, which have already had their turn)
  {
    int cr = hbCalcChat(&H, text, chatHash(name, (int)strlen(name)));
    if (cr > 0) return cr;
  }

  // 5b. a walk planned for another day
  if (plan_day) {
    int t = hbTrailIn(&H, hbLastOk(&H));
    int dur = hbParseDuration(H.norm);
    if (t >= 0) P->last_trail = (int16_t)t;
    return hbDoStartAdvice(&H, t, dur);
  }

  // 6. glow worms, time, date, daylight
  if (hbHas(H.padded, "glow worm;glow worms;glowworm;glowworms") && H.clk.ok && !hbHas(H.padded, "gear;pack;bring;take;wear")) {
    int g = hbDoGlow(&H);
    if (g > 0) return g;
  }
  if (hbHas(H.padded, "moon;moons;moonrise;moonset;moon rise;moon set;moonlight;moonlit;full moon;new moon;half moon;quarter moon;crescent;"
                      "lunar;moon phase;phase of the moon;moon phases") && !hbHas(H.padded, "gear;pack;bring;take;wear")) {
    return hbDoMoon(&H);
  }
  if (hbHas(H.padded, "meteor;meteors;meteor shower;meteor showers;meteorite;meteorites;shooting star;shooting stars;falling star;"
                      "falling stars;perseids;geminids;leonids;orionids;lyrids;taurids;aquariids;stargazing;star gazing;stargaze") &&
      !hbHas(H.padded, "gear;pack;bring;take;wear")) {
    return hbDoMeteors(&H);
  }
  if (hbHas(H.padded, "what time is it;what is the time;time now;current time;what day is it;what is the date;todays date;today date;"
                      "what date;what is today;what month;what year;what is the day;what is todays date;the date;what day is tomorrow;tomorrows date;"
                      "date tomorrow;what day is it tomorrow;what day is it on")) {
    return hbDoTimeDate(&H);
  }
  if (hbHas(H.padded, "when should i start;when should i leave;what time should i start;what time should i leave;when should i set off;"
                      "what time should i set off;what time should i go;when should i go;when should i head;latest start;too late to start;"
                      "is it too late;too late;too early;is it too early;should i start now;should i go now;if i start now;"
                      "if i leave now;if i go now;what time will i finish;what time will i be back;when will i be back;when will i finish;"
                      "return time;get back by;start now;leave now;go now")) {
    int t = hbTrailIn(&H, hbLastOk(&H));
    int dur = hbParseDuration(H.norm);
    if (t >= 0) P->last_trail = (int16_t)t;
    return hbDoStartAdvice(&H, t, dur);
  }
  if (hbHas(H.padded, "sunset;sunrise;when does it get dark;how long until dark;before dark;daylight;when is sunset;when is sunrise;"
                      "how much daylight;first light;last light;dusk;dawn;get dark;gets dark")) {
    return hbDoSun(&H);
  }

  // 7. compare two trails
  if (hbHas(H.padded, "harder;easier;longer;shorter;quicker;faster;slower;steeper;tougher;versus;vs;compared to;compare;which is better;"
                      "which one is;which is longer;which is harder;difference between")) {
    HbWords& w2 = *hbCopyWords(&H.w, 0);
    HbHit h1 = hbFind(&w2, 1);
    if (h1.ok) {
      hbUse(&w2, &h1);
      HbHit h2 = hbFind(&w2, 1);
      int a = -1, b = -1;
      if (h2.ok) {
        // keep the order they were said in
        if (h1.w0 <= h2.w0) { a = h1.idx; b = h2.idx; } else { a = h2.idx; b = h1.idx; }
      } else if (P->last_trail >= 0 && P->last_trail != h1.idx) {
        a = h1.idx; b = P->last_trail;
      }
      if (a >= 0 && b >= 0 && a != b) {
        P->last_trail = (int16_t)b;
        return hbDoCompare(&H, a, b);
      }
      if (!h2.ok && a < 0) {   // only one trail named and no earlier one to compare it with
        P->ask = HA_COMPARE;
        P->ask_a = (int16_t)h1.idx;
        hbMsg(&H.o, "Compare %s with which trail?", TRAILS[h1.idx].name);
        return H.o.n;
      }
    }
  }

  // 8. what to take
  bool gear_q = hbHas(H.padded, "what should i take;what should i bring;what should i pack;what to take;what to bring;what to pack;"
                                "what do i need;what gear;gear;packing list;pack list;checklist;equipment;what to wear;what should i wear;"
                                "what do i wear;should i take;should i bring;should i pack;do i need to bring;do i need to take;"
                                "do i need to pack;items to take;stuff to take;stuff to bring;essentials;what to carry;what should i carry;"
                                "what do i take;what do i bring;what do i pack;what do i carry;what do we need;what should we take;"
                                "what should we bring;what do we take;what do we bring");
  bool water_q = hbHas(H.padded, "how much water;how many litres;how many liters;litres of water;water per hour");
  if (gear_q && !water_q) {
    int t = hbTrailIn(&H, hbLastOk(&H));
    if (t >= 0) P->last_trail = (int16_t)t;
    return hbDoGear(&H, t);
  }

  // 8b. an injured animal, or a wildlife group or category asked about ("what birds can I see?")
  if (hbWildInjured(&H)) return H.o.n;
  if (hbWildAsk(&H)) return H.o.n;

  // 9. how long / how far / how hard / what is there to see (a trail named, or the last one)
  {
    bool f_time = hbHas(H.padded, "how long;how much time;how many hours;how many minutes;how many mins;duration;time does it take;"
                                  "how quick;how fast;how long does;how long will;how long would;time it takes;take me");
    bool f_dist = hbHas(H.padded, "how far;distance;how many km;how many kilometres;how many kilometers;kilometres;kilometers;kms;how long is the walk;"
                                  "how long is the trail;how long is the track;how long is it;length");
    bool f_grade = hbHas(H.padded, "how hard;how difficult;how steep;is it hard;is it easy;is it steep;difficulty;grade;how tough;"
                                   "how strenuous;is it difficult;hard is;difficult is;steep is;what grade");
    bool f_kids = hbHas(H.padded, "good for kids;suitable for kids;ok for kids;okay for kids;with kids;with a toddler;with toddlers;"
                                  "with a pram;with a stroller;kid friendly;family friendly;for children;with children;with a baby;with babies");
    bool f_feat = hbHas(H.padded, "what is there to see;what can i see;what is on it;highlights;what does it have;features;what is along");
    if (f_time || f_dist || f_grade || f_kids || f_feat) {
      HbWords& w2 = *hbCopyWords(&H.w, 0);
      HbHit h = hbFind(&w2, 1);
      int t = -1;
      if (h.ok) t = h.idx;
      else {
        HbWords& w3 = *hbCopyWords(&H.w, 1);
        HbHit place = hbFind(&w3, 6);   // a town or region named: that is a search, not a question about the last trail
        if (!place.ok && P->last_trail >= 0 && (hbLastOk(&H) || hbWordCount(H.norm) <= 5)) t = P->last_trail;
      }
      if (t >= 0) {
        P->last_trail = (int16_t)t;
        bool both = f_time && f_dist;
        if (f_time && hbHas(H.padded, "how long is the walk;how long is the trail;how long is the track;how long is it")) both = true;
        return hbDoFacet(&H, t, f_time || both, f_dist || both, f_grade, f_kids, f_feat);
      }
      if (hbWordCount(H.norm) <= 5 && !(f_time && hbHas(H.padded, "hike;walk"))) {
        HbWords& w3 = *hbCopyWords(&H.w, 1);
        HbHit place = hbFind(&w3, 6);
        if (!place.ok) {
          P->ask = HA_TRAIL;
          P->ask_a = (int16_t)((f_time ? HF_TIME : 0) | (f_dist ? HF_DIST : 0) | (f_grade ? HF_GRADE : 0) | (f_kids ? HF_KIDS : 0) |
                               (f_feat ? HF_FEAT : 0));
          hbMsg(&H.o, "Which trail do you mean? Tell me the name, like Twin Falls, and I'll look it up.");
          return H.o.n;
        }
      }
    }
  }

  // 9b. "I will be hiking today": a plan, not a request: ask where, and keep the question open
  if (!q_words) {
    int pl = hbPlanChat(&H);
    if (pl > 0) return pl;
  }

  // 10. walk suggestions
  {
    bool sug_key = hbHas(H.padded, "suggest;recommend;recommendation;recommendations;ideas;idea;where should i;where can i;what is there to walk;what walks;"
                                   "which walk;which trail;which track;looking for;find me;something;anything;i want to do a;i want a;i would like;"
                                   "easy walk;short walk;best walk;best hike;good walk;good hike;nice walk;nice hike;any walks;any trails;any hikes;"
                                   "what is a good;what is an easy;what is a short;a walk;a hike");
    bool sug_loose = !sug_key && !hbTopicExists(&H, 60) &&
                     hbHas(H.padded, "walk;walks;hike;hikes;trail;trails;track;tracks;route;routes;bushwalk;bushwalks");
    bool near_q = hbHas(H.padded, "nearest;closest;near me;nearby;close by;close to me") &&
                  hbHas(H.padded, "walk;walks;hike;hikes;trail;trails;track;tracks;bushwalk;bushwalks;route;routes");
    bool named_trail = false;
    {
      HbWords& w4 = *hbCopyWords(&H.w, 2);
      HbHit th = hbFind(&w4, 1);
      named_trail = th.ok && th.dist == 0;
      if (named_trail) {   // a trail is named, but a place too ("easy coastal walk near the gold coast"): still a search
        hbUse(&w4, &th);
        HbHit place = hbFind(&w4, 6);
        if (place.ok) named_trail = false;
      }
    }
    if ((sug_key || sug_loose || near_q) && !named_trail) {
      HbWords& w2 = *hbCopyWords(&H.w, 0);
      HikePerson save = *P;
      hbReadFilters(&H, &w2);
      if (hbHasFilters(P)) {
        if (near_q && P->sg_town < 0 && P->sg_region < 0) return hbAskPlace(&H, true);   // "nearest": I don't know where they are
        bool place_only = P->sg_glo == 0 && P->sg_ghi == 0 && P->sg_tmin == 0 && P->sg_tmax == 0 && P->sg_dmin == 0 && P->sg_dmax == 0 && P->sg_feat == 0 &&
                          (P->sg_town >= 0 || P->sg_region >= 0);
        if (place_only) {   // just a place: the same list as the !trails tree
          const char* nm = P->sg_town >= 0 ? TRAIL_TOWNS[P->sg_town].name : TRAIL_REGIONS[P->sg_region].name;
          char q[TRAILBOT_QUERY_MAX + 8];
          snprintf(q, sizeof(q), "%s", nm);
          int n = trailbotLookup(q, c->node_name, out);
          P->sg_town = P->sg_region = -1;
          if (n > 0) return n;
        } else {
          return hbSuggestList(&H, false);
        }
      } else {
        *P = save;
        if (near_q) {
          hbClearFilters(P);
          return hbAskPlace(&H, true);
        }
        if (sug_key && hbHas(H.padded, "walk;walks;hike;hikes;trail;trails;track;tracks;bushwalk;suggest;recommend;recommendation;ideas;idea;looking for")) {
          return hbAskWalk(&H);
        }
      }
    }
  }

  // 11. specific hiking knowledge
  if (hbTopic(&H, 60, 255)) return H.o.n;

  // 11b. a local animal, plant or field guide topic named anywhere in the sentence
  {
    int ws = wildMentionSpecies(H.padded);
    if (ws >= 0) {
      hbWildSay(&H.o, ws);
      return H.o.n;
    }
  }

  // 12. a trail, town or region named anywhere in the sentence
  {
    HbWords& w2 = *hbCopyWords(&H.w, 0);
    HbHit h = hbFind(&w2, 7);
    if (h.ok) {
      if (h.tie && h.alt_kind >= 0) {
        hbMsg(&H.o, "Did you mean %s or %s?", hbEntityName(h.kind, h.idx), hbEntityName(h.alt_kind, h.alt_idx));
        return H.o.n;
      }
      if (h.kind == 0) {
        P->last_trail = (int16_t)h.idx;
        return hbDoTrailInfo(&H, h.idx);
      }
      char q[TRAILBOT_QUERY_MAX + 8];
      snprintf(q, sizeof(q), "%s", hbEntityName(h.kind, h.idx));
      int n = trailbotLookup(q, c->node_name, out);
      if (n > 0) return n;
    }
  }

  // 13. lighter topics (what can you do, help)
  if (hbTopic(&H, 0, 59)) return H.o.n;

  // 14. chat. A general question ("where is Spain?", "who is Seneca?") that nothing above could answer may be looked up on Wikipedia
  // by the host; the chat reply below is then only the fallback, used when there is no answer.
  if (c->wiki_ok && wkTerm(text, c->wiki_term, sizeof(c->wiki_term))) c->wants_wiki = true;
  return hbChat(&H, text);
}

// ---------------------------------------------------------------------------------------------------------------
// the entry point: follow-ups and memory around hikebotCore
static const char* hbAnimalIn(const char* s) {
  static const char* const a[] = {"koala", "kangaroo", "wallaby", "platypus", "echidna", "snake", "kookaburra", "lyrebird", "glow worm", "possum", "goanna", "frog"};
  for (unsigned i = 0; i < sizeof(a) / sizeof(a[0]); i++) if (strstr(s, a[i])) return a[i];
  return NULL;
}

#include "Extras.h"
#include "GeoBot.h"

static HB_NOINLINE int hikebotReplyInner(const HikeCtx* c, const char* text, char out[][BOT_MSG_MAX + 1]) {
  c->wiki_q[0] = 0;
  c->wiki_more = false;
  if (c->test_only || c->calc_only) return hikebotCore(c, text, out);

  static char norm[CHAT_WORK_MAX], padded[CHAT_WORK_MAX + 4], msg[CTX_Q_LEN];
  chatNorm(text, norm, sizeof(norm));
  snprintf(padded, sizeof(padded), " %s ", norm);
  char name[CHAT_NAME_MAX + 8];
  chatCleanName(c->sender, c->slen, name);
  uint16_t id = chatHash(name, (int)strlen(name));
  uint32_t now = c->self.have ? c->self.uptime_s : c->now_utc;
  CtxPerson* p = ctxPerson(id);
  if (now - p->seen_at > CTX_SURE_S) p->asked = 0;
  p->seen_at = now;
  int hurt = hbInjury(padded);
  if (hurt) {   // a plain, serious answer: never chat, never a joke
    p->pending[0] = 0;
    if (g_hike_ready) hikePersonFor(id, c->now_utc)->ask = HA_NONE;
    ctxLearn(p, norm);   // (so it can ask how they are another day)
    HbOut h;
    h.out = out;
    h.n = 0;
    int pre = (int)strlen(c->node_name) + 2;
    h.budget = BOT_MSG_MAX - (pre > 39 ? 39 : pre);
    if (h.budget > BOT_TEXT_MAX) h.budget = BOT_TEXT_MAX;
    if (hurt == 2) {
      hbMsg(&h, "That sounds serious, %s. Call 000 now (112 from a mobile). Stay still and keep warm.", name);
      hbMsg(&h, "I'm only a bot and can't send help. Mesh messages may not reach rescuers.");
    } else {
      hbMsg(&h, "Sorry you're hurt, %s. Stop and rest it. If you can't put weight on it or it gets worse, call 000.", name);
    }
    return h.n;
  }
  if (hbSafetyWins(padded, false)) { p->pending[0] = 0; return hikebotCore(c, text, out); }

  HbOut o;
  o.out = out;
  o.n = 0;
  int prefix = (int)strlen(c->node_name) + 2;
  o.budget = BOT_MSG_MAX - (prefix > 39 ? 39 : prefix);
  if (o.budget > BOT_TEXT_MAX) o.budget = BOT_TEXT_MAX;

  {   // rivers, sounds, peak comparisons, runs, pace, walk follow-ups (Extras.h)
    XMem* xm = xMem(id);
    hbStart();
    HikePerson* xp = hikePersonFor(id, c->now_utc);
    int got = 0;
    if (ctxAny(norm, "whats my pace;what is my pace;my pace;how fast am i;how fast do i walk")) {
      if (xp && xp->pace_pct) hbMsg(&o, "For a 2h walk I expect you to take about %d min.", 120 * xp->pace_pct / 100);
      else hbMsg(&o, "I don't know your pace yet. Time a walk with the hike timer and I'll learn it.");
      got = o.n;
    }
    if (!got) got = xPlainWord(norm, &o);
    if (!got) got = xRun(norm, padded, xp, &o);
    if (!got) got = xSounds(padded, &o);
    if (!got) got = xRivers(xm, norm, padded, now, &o);
    if (!got) got = xPeaks(xm, norm, padded, now, &o);
    if (got) {
      p->pending[0] = 0;
      if (xp) xp->ask = HA_NONE;
      return o.n;
    }
    if (!hbHas(padded, "it;that river;that one")) xm->river = -1;   // they moved on: "it" is no longer the river
    static char follow[CHAT_WORK_MAX];
    if (xWalkFollow(xm, text, norm, padded, now, xp && xp->ask == HA_PLACE, follow, sizeof(follow))) {
      p->pending[0] = 0;
      if (!strstr(follow, " in ") && xp) {   // no recent area: keep the wishes and ask where
        hbClearFilters(xp);
        hbReadKm(text, &xp->sg_dmin, &xp->sg_dmax);
        if (hbHas(padded, "easy;easier")) { xp->sg_glo = 1; xp->sg_ghi = 2; }
        else if (hbHas(padded, "moderate")) { xp->sg_glo = 3; xp->sg_ghi = 3; }
        else if (hbHas(padded, "hard;harder")) { xp->sg_glo = 4; xp->sg_ghi = 5; }
        for (int i = 0; i < HB_FEAT_COUNT; i++) if (hbHas(padded, HB_FEATS[i].keys)) xp->sg_feat |= (uint16_t)(1u << i);
        xp->ask = HA_PLACE;
        hbMsg(&o, "Which town or region? For example Springbrook, Gold Coast or Brisbane.");
        return o.n;
      }
      return hikebotCore(c, follow, out);
    }
  }

  {   // rail trail sections, then peak heights: facts, so they come before follow-ups and small talk
    static char fact[200];
    if (glowAnswer(norm, id, now, fact, sizeof(fact)) || railAnswer(norm, id, now, fact, sizeof(fact)) || peakAnswer(norm, name, fact, sizeof(fact))) {
      p->pending[0] = 0;
      if (g_hike_ready) hikePersonFor(id, c->now_utc)->ask = HA_NONE;
      hbMsg(&o, "%s", fact);
      return o.n;
    }
  }

  static char r[CTX_Q_LEN];
  int how = ctxResolve(p, norm, now, r, sizeof(r));
  if (how == CTXR_REPLY) { hbMsg(&o, "%s", r); return o.n; }
  if (how == CTXR_WIKI_MORE) c->wiki_more = true;
  if (how == CTXR_SELF_WHY && c->self.have) {
    static char why[200];
    selfWhy(&c->self, why, sizeof(why));
    hbParts(&o, why);
    p->topic_at = now;
    return o.n;
  }
  const char* use = how == CTXR_REWRITTEN ? r : text;
  snprintf(msg, sizeof(msg), "%s", how == CTXR_REWRITTEN ? r : norm);

  if (ctxLearn(p, msg)) { hbMsg(&o, "I'm glad you're better, %s.", name); return o.n; }
  if (ctxAny(msg, "what do you remember about me;what do you know about me")) {
    char list[220] = "";
    int l = 0;
    for (int i = 0; i < CTX_FACTS && l < (int)sizeof(list) - 1; i++)
      if (p->fact[i].kind) l += snprintf(list + l, sizeof(list) - l, "%s%s", l ? ", " : "", p->fact[i].t);
    if (list[0]) hbMsg(&o, "From what you've told me: %s.", list);
    else hbMsg(&o, "Not much yet. Tell me about your walks.");
    return o.n;
  }

  uint32_t calc_before = g_calc_count;
  HikePerson* P = g_hike_ready ? hikePersonFor(id, c->now_utc) : NULL;
  int before = P ? P->last_trail : HT_NONE;
  int n = hikebotCore(c, use, out);
  P = hikePersonFor(id, c->now_utc);

  // what are we talking about now?
  static char low[CHAT_WORK_MAX], tn[CTX_NAME_LEN];
  chatNorm(use, low, sizeof(low));
  const char* animal = hbAnimalIn(low);
  bool trail = false;
  if (P->last_trail >= 0) {
    chatNorm(TRAILS[P->last_trail].name, tn, sizeof(tn));
    static const char* const tails[] = {" circuit", " walk", " track", " trail"};   // people say "Twin Falls"
    for (int i = 0; i < 4; i++) {
      int a = (int)strlen(tn), b = (int)strlen(tails[i]);
      if (a > b && strcmp(tn + a - b, tails[i]) == 0) tn[a - b] = 0;
    }
    trail = P->last_trail != before || strstr(low, tn) != NULL;
  }
  if (!trail && animal) {   // a trail named beside an animal
    for (unsigned t = 0; t < sizeof(TRAILS) / sizeof(TRAILS[0]); t++) {
      static char nm[CTX_NAME_LEN];
      chatNorm(TRAILS[t].name, nm, sizeof(nm));
      char* cut = strstr(nm, " circuit");
      if (!cut) cut = strstr(nm, " walk");
      if (!cut) cut = strstr(nm, " track");
      if (cut) *cut = 0;
      if (strlen(nm) > 5 && ctxFind(low, nm)) { snprintf(tn, sizeof(tn), "%s", nm); trail = true; break; }
    }
  }
  bool looked_up = c->wants_wiki;
  if (!c->wants_wiki && how == CTXR_REWRITTEN && p->kind == CTX_WIKI && c->wiki_ok && wkTerm(use, c->wiki_term, sizeof(c->wiki_term))) {
    c->wants_wiki = true;   // a follow-up about an article goes back to Wikipedia, the reply above is the fallback
    looked_up = true;
  }
  if (looked_up) {
    snprintf(c->wiki_q, sizeof(c->wiki_q), "%s", low);
    ctxSetTopic(p, CTX_WIKI, c->wiki_term, now);
  } else if (g_calc_count != calc_before && g_calc_last[0]) {
    ctxSetTopic(p, CTX_CALC, g_calc_last, now);
  } else if (trail) {
    ctxSetTopic(p, CTX_TRAIL, tn, now);
    if (animal) { p->alt_kind = CTX_ANIMAL; snprintf(p->alt, sizeof(p->alt), "the %s", animal); }
  } else if (animal) {
    ctxSetTopic(p, CTX_ANIMAL, animal, now);
  } else if (selfTopic(padded) != SELF_NONE) {
    ctxSetTopic(p, CTX_SELF, "me", now);
  }
  if (!ctxAny(low, "what about;how about") && ctxFind(low, "why") == NULL) snprintf(p->last_q, sizeof(p->last_q), "%.*s", CTX_Q_LEN - 1, low);

  // answer first, then ask: at most once a conversation, when saying hello
  const CtxFact* f = ctxHealth(p);
  if (f && !p->asked && n > 0 && n < BOT_Q_MAX && ctxIs(norm, "hi;hello;hey;gday;g day;morning;good morning;good afternoon;hi there")) {
    o.n = n;
    hbMsg(&o, "Last I heard: %s. How's that going?", f->t);
    n = o.n;
    p->asked = 1;
  }
  return n;
}

// ---------------------------------------------------------------------------------------------------------------
// direct answers: legends, yes-or-no safety questions, tips, and replies to what the bot just asked
enum { HBQ_NONE = 0, HBQ_WALKED, HBQ_AFTER, HBQ_CAN };
#define HBQ_FRESH_S 600
static bool g_hb_plain = false;   // a direct answer: nothing is added after it

static const char* const HB_LEGEND_KEYS[] = {"yowie;yowies", "drop bear;drop bears;dropbear;dropbears", "bunyip;bunyips",
                                             "queensland tiger;queensland tigers;qld tiger;qld tigers;yarri"};
static const char* const HB_LEGEND_SAFE[] = {
  "No proof yowies exist, so they're not a known danger.",
  "There's no proof drop bears exist, so they're not a known danger.",
  "It's a creature of story, not a known danger.",
  "No living one has been confirmed, so it's not a known danger."};

struct HbYesNo { const char* keys; const char* answer; };
static const HbYesNo HB_YESNO[] = {
  {"snake;snakes", "Yes, some are venomous."},
  {"dingo;dingoes;dingos", "Yes, they can be."},
  {"spider;spiders", "Yes, some are."},
  {"tick;ticks", "Yes, they can be."},
  {"leech;leeches", "No, they're mostly just a nuisance."},
  {"kangaroo;kangaroos", "Yes, they can be if crowded."},
  {"magpie;magpies", "They can be, in swooping season."},
  {"creek crossing;creek crossings;crossing creeks;flooded creek;flooded creeks", "Yes, they can be, especially after rain."}};

// returns messages written, 0 = not one of these
static HB_NOINLINE int hbDirect(const HikeCtx* c, CtxPerson* p, const char* text, const char* norm, const char* padded,
                                uint32_t now, HbOut* o) {
  if (hbInjury(padded)) return 0;
  int words = hbWordCount(norm);
  if (words == 0) return 0;

  int legend = -1;
  for (int i = 0; i < 4; i++) if (hbHas(padded, HB_LEGEND_KEYS[i])) legend = i;
  bool named = legend >= 0;
  if (!named && p->legend && now - p->legend_ts <= HBQ_FRESH_S && hbHas(padded, "they;it;them;one")) legend = p->legend - 1;
  if (named) { p->legend = (uint8_t)(legend + 1); p->legend_ts = now; }
  bool danger = hbHas(padded, "dangerous;danger;safe;harmful;aggressive;attack;attacks;bite;bites");
  bool yesno = strncmp(norm, "are ", 4) == 0 || strncmp(norm, "is ", 3) == 0 || strncmp(norm, "do ", 3) == 0 ||
               strncmp(norm, "does ", 5) == 0 || strncmp(norm, "can ", 4) == 0 || strncmp(norm, "will ", 5) == 0;

  if (legend >= 0 && danger && words <= 8) { hbMsg(o, "%s", HB_LEGEND_SAFE[legend]); return o->n; }

  if (legend == 0 && words <= 10) {   // yowie places
    bool where = hbHas(padded, "where"), there = hbHas(padded, "are there;is there;any yowie;any yowies;been seen in;seen in");
    if (where || there) {
      const char* at = NULL;
      if (hbHas(padded, "springbrook")) at = "Springbrook";
      else if (hbHas(padded, "woodenbong")) at = "Woodenbong";
      else if (hbHas(padded, "kilcoy")) at = "Kilcoy";
      else if (hbHas(padded, "mulgowie")) at = "Mulgowie";
      bool elsewhere = !at && there && hbHas(padded, "in;at;near;around") && !hbHas(padded, "around here;near here;in australia;in queensland;in qld;in nsw");
      if (at) hbMsg(o, "There's no proof, but yowies have been reported around %s.", at);
      else if (elsewhere) hbMsg(o, "I don't know of any yowie reports there.");
      else hbMsg(o, "Yowies have been reported around Springbrook, Woodenbong, Kilcoy and Mulgowie.");
      return o->n;
    }
  }

  if (danger && yesno && words <= 6 && !hbHas(padded, "bit;bitten;me;my;what;how;if"))
    for (unsigned i = 0; i < sizeof(HB_YESNO) / sizeof(HB_YESNO[0]); i++)
      if (hbHas(padded, HB_YESNO[i].keys)) { hbMsg(o, "%s", HB_YESNO[i].answer); return o->n; }

  if (hbSafetyWins(padded, false)) return 0;

  if (words <= 6 && hbHas(padded, "hiking tips;hiking tip;hike tips;walking tips;bushwalking tips;tips for hiking;hiking advice;any tips;give me a tip")) {
    hbMsg(o, "Tell someone your plan, carry plenty of water, wear good shoes, pack a torch and first aid, and be back before dark.");
    return o->n;
  }

  int asked = (p->asked_q && now - p->asked_ts <= HBQ_FRESH_S) ? p->asked_q : HBQ_NONE;
  bool question = strchr(text, '?') != NULL;
  if (asked == HBQ_WALKED && !question && words <= 8 && !hbHas(padded, "remind;timer;starting;finished;left;until")) {
    bool num = false, unit = false;
    for (const char* q = norm; *q; q++) if (*q >= '0' && *q <= '9') num = true;
    unit = strstr(norm, "hour") || strstr(norm, "hr") || strstr(norm, "min");
    if ((num && unit) || hbHas(padded, "all day;all morning;an hour;half an hour;a while;not long;just started")) {
      hbMsg(o, "Nice effort. Have you had a drink and a snack lately?");
      return o->n;
    }
  }
  if (asked == HBQ_AFTER && !question && words <= 6 && hbHas(padded, "peace;quiet;peace and quiet;fresh air;views;a view;exercise;calm")) {
    hbMsg(o, "That's a good thing to be after. The bush is great for it.");
    return o->n;
  }
  if (asked == HBQ_CAN && (strcmp(norm, "more") == 0 || strcmp(norm, "tell me more") == 0)) {
    hbMsg(o, "I can also time your walk (say 'I am starting now') and remind you ('remind me at 10am to pack').");
    return o->n;
  }
  return 0;
}

// Questions the bot can't answer: say so plainly, never a walk list or small talk
static int geoTrailNamed(const char* pd);
static void geoNorm(const char* in, char* out, int osz);
struct HbGuardMem { uint16_t id; uint32_t at; uint8_t what; };   // waiting for a walk name: 1 distance, 2 time
static HbGuardMem g_guard[8];

static void hbPartWay(HbOut* o, int t, int what) {
  char info[40];
  snprintf(info, sizeof(info), "%.*s", (int)strcspn(TRAILS[t].info, ","), TRAILS[t].info);
  hbMsg(o, "%s: %s. I don't have the %s from the start to the top.", TRAILS[t].name, info, what == 2 ? "time" : "distance");
}

static int hbGuard(const HikeCtx* c, const char* text, const char* name, const char* padded, uint32_t now, HbOut* o) {
  static char pd[260];
  geoNorm(text, pd, sizeof(pd));
  uint16_t id = chatHash(name, (int)strlen(name));

  // lost, however it is put
  if (hbHas(padded, "dont know where i am;do not know where i am;dont know where we are;do not know where we are;no idea where i am;"
                    "no idea where we are;not sure where i am;not sure where we are")) {
    hbMsg(o, "Lost? Stop, stay put, stay warm. Call 000 if you can. Mesh may not reach help.");
    return o->n;
  }
  if (hbInjury(padded)) return 0;

  HbGuardMem* g = NULL;
  for (int i = 0; i < 8; i++) if (g_guard[i].what && g_guard[i].id == id) g = &g_guard[i];
  if (g) {
    int t = geoTrailNamed(pd);
    int what = g->what;
    g->what = 0;
    if (t >= 0 && now - g->at < 600 && hbWordCount(pd) <= 7) {
      HikePerson* seen = hikePersonFor(id, c->now_utc);
      if (seen) seen->last_trail = (int16_t)t;
      hbPartWay(o, t, what);
      return o->n;
    }
  }
  if (hbSafetyWins(padded, false)) return 0;

  bool ask = strchr(text, '?') != NULL;
  static const char* const STARTS[] = {"can ", "is ", "are ", "will ", "what ", "whats ", "do ", "does ", "where ", "how ", "any "};
  for (int i = 0; i < 11; i++) if (strncmp(pd + 1, STARTS[i], strlen(STARTS[i])) == 0) ask = true;

  if (hbHas(padded, "hospital;hospitals;doctor;doctors;medical centre;pharmacy;chemist;ambulance station")) {
    if (!ask && !hbHas(padded, "closest;nearest")) return 0;
    hbMsg(o, "I don't know where the nearest medical help is. In an emergency call 000 (112 from a mobile).");
    return o->n;
  }
  if (!ask) return 0;

  int t = geoTrailNamed(pd);
  if ((hbHas(pd, "how far;how long;distance") && hbHas(pd, "to the top;to the summit;from the start;halfway;half way")) &&
      !hbHas(pd, "you;sunset;dark")) {
    int what = hbHas(pd, "how long") ? 2 : 1;
    HikePerson* P = hikePersonFor(id, c->now_utc);
    if (t < 0 && P && P->last_trail >= 0) t = P->last_trail;
    if (t >= 0) { hbPartWay(o, t, what); return o->n; }
    static uint8_t next = 0;
    HbGuardMem* w = &g_guard[next++ % 8];
    w->id = id; w->at = now; w->what = (uint8_t)what;
    hbMsg(o, "Which walk do you mean?");
    return o->n;
  }

  const char* say = NULL;
  bool there = t >= 0 || hbHas(pd, "at;on;there;along");
  if (hbHas(pd, "swim;swimming") && hbHas(pd, "safe;ok;okay;can i")) say = "I can't check water conditions. Check park alerts, and never swim in a flooded creek.";
  else if (hbHas(pd, "open;closed;closure;closures") && !hbHas(pd, "openstreetmap;open street map;open fire"))
    say = "I can't check if it's open. Check park alerts before you go.";
  else if (hbHas(pd, "toilet;toilets") && there) say = "I don't know if there are toilets there.";
  else if (hbHas(pd, "drinking water;drinking tap;water tap;water taps;refill water;fill water") ||
           (hbHas(pd, "water") && hbHas(pd, "nearest water;closest water;where is water;water on;water at;water there")))
    say = there ? "I don't know if there's drinking water there." : "I don't know where there's drinking water.";
  else if (hbHas(pd, "dog;dogs") && hbHas(pd, "take;bring;allowed;can i;my")) say = "I don't know the dog rules there. Check with the park.";
  else if (hbHas(pd, "camp;camping;campsite;campsites;campground")) say = "I don't know about camping there. Check with the park.";
  else if (hbHas(pd, "reception;phone signal;mobile signal;phone coverage;mobile coverage")) say = "I don't know what phone reception is like there.";
  else if (hbHas(pd, "weather;forecast;will it rain;is it going to rain;is it raining")) say = "I don't know the weather. Check a forecast before you go.";
  else if (hbHas(pd, "thongs;sandals;crocs;barefoot")) say = "I don't know if that footwear is OK for that walk.";
  else if (hbHas(pd, "without steps;no steps;without stairs;no stairs;wheelchair;pram;prams;stroller"))
    say = "I don't have information on steps or access, so I can't say which walks suit.";
  else if (hbHas(pd, "by road;by car;drive time;driving time;driving distance;to drive"))
    say = "I don't know road distances or drive times.";
  if (!say) return 0;
  hbMsg(o, "%s", say);
  return o->n;
}

// what the bot has just said, so the reply to it is understood
static void hbNoteAsked(const HikeCtx* c, CtxPerson* p, char out[][BOT_MSG_MAX + 1], int n, uint32_t now) {
  p->asked_q = HBQ_NONE;
  for (int i = 0; i < n; i++) {
    if (strstr(out[i], "How long have you been walking")) p->asked_q = HBQ_WALKED;
    else if (strstr(out[i], "What are you after")) p->asked_q = HBQ_AFTER;
    else if (strstr(out[i], "I help with trails (try")) p->asked_q = HBQ_CAN;
    if (strstr(out[i], "How are you") && c->now_utc) p->how_day = (uint16_t)(c->now_utc / 86400UL + 1);   // don't ask again today
  }
  p->asked_ts = now;
}

// "what are you after? how is your battery?": each question gets its own answer. Returns 0 if it is not that.
static HB_NOINLINE int hbEachQuestion(const HikeCtx* c, const char* text, char out[][BOT_MSG_MAX + 1]) {
  static char part[2][CHAT_TEXT_MAX + 1];
  static char tmp[BOT_Q_MAX][BOT_MSG_MAX + 1];
  const char* q1 = strchr(text, '?');
  if (!q1 || !q1[1]) return 0;
  static char norm[CHAT_WORK_MAX], padded[CHAT_WORK_MAX + 4];
  chatNorm(text, norm, sizeof(norm));
  snprintf(padded, sizeof(padded), " %s ", norm);
  if (hbInjury(padded) || hbSafetyWins(padded, false)) return 0;
  const char* s2 = q1 + 1;
  while (*s2 == ' ' || *s2 == '!') s2++;
  int l1 = (int)(q1 - text) + 1, l2 = (int)strlen(s2);
  if (l1 > CHAT_TEXT_MAX || l2 > CHAT_TEXT_MAX || l2 == 0) return 0;
  snprintf(part[0], sizeof(part[0]), "%.*s", l1, text);
  snprintf(part[1], sizeof(part[1]), "%s", s2);
  for (int i = 0; i < 2; i++) {
    chatNorm(part[i], norm, sizeof(norm));
    if (hbWordCount(norm) < 3 || !chatIsQuestion(part[i], norm)) return 0;
  }
  HikeCtx one = *c;
  one.wiki_ok = false;   // one lookup can't cover two questions
  int n = 0;
  for (int i = 0; i < 2; i++) {
    int k = hikebotReplyInner(&one, part[i], tmp);
    for (int j = 0; j < k && n < BOT_Q_MAX; j++) snprintf(out[n++], BOT_MSG_MAX + 1, "%s", tmp[j]);
  }
  c->wants_wiki = false;
  c->wiki_more = false;
  return n;
}

// the entry point. Remembers what kind of thing the bot said last (a question, a tip, a joke ...), so a short reply to it ("yes", "lol",
// "why", "good, and you?") is answered to fit. chatbotReply does that for its own replies; every other reply is noted here.
static HB_NOINLINE int hikebotReplyNoted(const HikeCtx* c, const char* text, char out[][BOT_MSG_MAX + 1]) {
  uint16_t t0 = g_chat_tick;
  g_hb_plain = false;
  CtxPerson* me = NULL;
  uint32_t now = c->self.have ? c->self.uptime_s : c->now_utc;
  int n = 0;
  if (!c->test_only && !c->calc_only) {
    static char norm[CHAT_WORK_MAX], padded[CHAT_WORK_MAX + 4];
    chatNorm(text, norm, sizeof(norm));
    snprintf(padded, sizeof(padded), " %s ", norm);
    char who[CHAT_NAME_MAX + 8];
    chatCleanName(c->sender, c->slen, who);
    me = ctxPerson(chatHash(who, (int)strlen(who)));
    HbOut o;
    o.out = out;
    o.n = 0;
    int prefix = (int)strlen(c->node_name) + 2;
    o.budget = BOT_MSG_MAX - (prefix > 39 ? 39 : prefix);
    if (o.budget > BOT_TEXT_MAX) o.budget = BOT_TEXT_MAX;
    c->wiki_q[0] = 0;
    c->wiki_more = false;
    n = hbGuard(c, text, who, padded, now, &o);
    if (n <= 0) n = geoReply(text, who, now, &o);   // where things are (GeoBot.h)
    if (n <= 0) n = hbDirect(c, me, text, norm, padded, now, &o);
    if (n > 0) {
      g_hb_plain = true;
      g_chat_joke[0] = 0;
      me->seen_at = now;
    } else {
      n = hbEachQuestion(c, text, out);
    }
  }
  if (n <= 0) n = hikebotReplyInner(c, text, out);
  if (n > 0 && me && g_chat_tick != t0) {
    static char low[CHAT_WORK_MAX + 4];
    chatNorm(text, low + 1, sizeof(low) - 2);
    low[0] = ' ';
    strcat(low, " ");
    if (hbHas(low, "how far;how long") && !hbHas(low, "you;your")) {
      snprintf(out[0], BOT_MSG_MAX + 1, "Sorry, I don't know that one.");
      n = 1;
      g_hb_plain = true;
    }
  }
  if (me) hbNoteAsked(c, me, out, n, now);
  if (n > 0 && !c->test_only && !c->calc_only && g_chat_tick == t0) {
    char name[CHAT_NAME_MAX + 8];
    chatCleanName(c->sender, c->slen, name);
    chatNoteText(ctxPerson(chatHash(name, (int)strlen(name))), out[n - 1], c->now_utc);
  }
  return n;
}

// Around the reply: how long since the last chat, greetings after a quiet spell, and a little gratitude (LastChat.h).
// Only real chat on the bot channel counts: not signal tests, not the calculator (nor the test, calc and relay channels).
// "1.5 hours", "2.25h" -> "90 min", "135 min": normalising would drop the point and read "1 5 hours" as 5 hours
static void hbFixHours(const char* in, char* out, int osz) {
  int n = 0;
  for (const char* p = in; *p && n < osz - 1;) {
    bool start = isdigit((unsigned char)*p) && (p == in || !(isalnum((unsigned char)p[-1]) || p[-1] == '.'));
    if (start) {
      char* end;
      long whole = strtol(p, &end, 10);
      if (*end == '.' && isdigit((unsigned char)end[1]) && whole < 1000) {
        const char* q = end + 1;
        long frac = 0, scale = 1;
        for (; isdigit((unsigned char)*q); q++)
          if (scale < 1000) { frac = frac * 10 + (*q - '0'); scale *= 10; }
        const char* u = q;
        while (*u == ' ') u++;
        char w[8];
        int k = 0;
        while (k < 7 && isalpha((unsigned char)u[k])) { w[k] = (char)tolower((unsigned char)u[k]); k++; }
        w[k] = 0;
        if (!strcmp(w, "h") || !strcmp(w, "hr") || !strcmp(w, "hrs") || !strcmp(w, "hour") || !strcmp(w, "hours")) {
          int got = snprintf(out + n, osz - n, "%ld min", whole * 60 + (frac * 60 + scale / 2) / scale);
          n = got < osz - n ? n + got : osz - 1;
          p = u + k;
          continue;
        }
        while (p < q && n < osz - 1) out[n++] = *p++;   // another decimal ("2.5 km"): unchanged
        continue;
      }
    }
    out[n++] = *p++;
  }
  out[n] = 0;
}

// one wrong, missing, extra or swapped letter
static bool hbOneOff(const char* a, const char* b) {
  int la = (int)strlen(a), lb = (int)strlen(b), i = 0;
  while (a[i] && a[i] == b[i]) i++;
  if (la == lb) return a[i] && (!strcmp(a + i + 1, b + i + 1) || (a[i + 1] && a[i] == b[i + 1] && a[i + 1] == b[i] && !strcmp(a + i + 2, b + i + 2)));
  if (la == lb + 1) return !strcmp(a + i + 1, b + i);
  if (lb == la + 1) return !strcmp(a + i, b + i + 1);
  return false;
}

// corrects misspelt feature words only, never place names
static void hbFixTypos(const char* in, char* out, int osz) {
  static const char* const LONG[] = {"lookout", "lookouts", "waterfall", "waterfalls", "mountain", "mountains"};
  static const char* const REAL[] = {"fountain", "fountains"};   // real words one letter away
  static const char* const SHORT[][2] = {   // short words are listed: "have" and "care" are one letter from "cave"
    {"hieght", "height"}, {"heigth", "height"}, {"hight", "height"}, {"heigt", "height"}, {"heght", "height"},
    {"caver", "caves"}, {"cavs", "caves"}, {"cvaes", "caves"}, {"caevs", "caves"}, {"paeks", "peaks"}, {"peeks", "peaks"}};
  int n = 0;
  for (const char* p = in; *p && n < osz - 1;) {
    if (!isalpha((unsigned char)*p)) { out[n++] = *p++; continue; }
    char w[24];
    int len = 0;
    while (isalpha((unsigned char)p[len])) { if (len < 23) w[len] = (char)tolower((unsigned char)p[len]); len++; }
    w[len < 23 ? len : 23] = 0;
    const char* fix = NULL;
    if (len < 23) {
      for (unsigned i = 0; i < sizeof(SHORT) / sizeof(SHORT[0]); i++) if (!strcmp(w, SHORT[i][0])) fix = SHORT[i][1];
      bool known = !strcmp(w, REAL[0]) || !strcmp(w, REAL[1]);
      for (int i = 0; i < 6; i++) if (!strcmp(w, LONG[i])) known = true;
      for (int i = 0; i < 6 && !known && !fix; i++) if (hbOneOff(w, LONG[i])) fix = LONG[i];
    }
    int got = fix ? snprintf(out + n, osz - n, "%s", fix) : snprintf(out + n, osz - n, "%.*s", len, p);
    n = got < osz - n ? n + got : osz - 1;
    p += len;
  }
  out[n] = 0;
}

static HB_NOINLINE int hikebotReply(const HikeCtx* c, const char* text, char out[][BOT_MSG_MAX + 1]) {
  static char fixed[CHAT_WORK_MAX];
  hbFixHours(text, fixed, sizeof(fixed));
  static char spelt[CHAT_WORK_MAX];
  hbFixTypos(fixed, spelt, sizeof(spelt));
  text = spelt;
  g_lc_greeting = false;
  if (c->test_only || c->calc_only || !c->self.have) return hikebotReplyNoted(c, text, out);

  static char norm[CHAT_WORK_MAX], padded[CHAT_WORK_MAX + 4];
  chatNorm(text, norm, sizeof(norm));
  snprintf(padded, sizeof(padded), " %s ", norm);
  char tq[TRAILBOT_QUERY_MAX + 8];
  trailbotNorm(text, tq, sizeof(tq));
  if (strcmp(tq, "test") == 0 || strcmp(tq, "ping") == 0 || hbHas(padded, HB_RADIO_PHRASES)) return hikebotReplyNoted(c, text, out);

  char name[CHAT_NAME_MAX + 8];
  chatCleanName(c->sender, c->slen, name);
  uint16_t id = chatHash(name, (int)strlen(name));
  uint32_t now = c->self.uptime_s;
  LcPerson* me = lcPerson(id, now);
  bool urgent = hbSafetyWins(padded, false) ||   // (wider than the safety rules: a greeting must never get in the way of trouble)
                hbHas(padded, "help;emergency;sos;ambulance;hurt;hurts;injured;injury;broke;broken;bleeding;bitten;stung;lost;stuck;fell;fallen;unconscious;breathe;chest pain");
  int q = urgent ? LCQ_NONE : lcQuestion(padded);

  // the hike timer and reminders, before and after: a message that works them gets no greeting
  HikePerson none;
  memset(&none, 0, sizeof(none));
  HikePerson was = g_hike_ready ? *hikePersonFor(id, c->now_utc) : none;
  int reminders = remindCount();
  uint32_t calcs = g_calc_count;

  int n;
  if (q != LCQ_NONE) {
    n = 1;   // written below, once this message has been recorded
  } else {
    bool quiet = g_lc.id1 == 0 || now - g_lc.t1 >= LC_QUIET_S;
    bool missed = me->chatted && now - me->last >= LC_MISSED_S;
    bool owed = me->pend != LCG_NONE && now - me->last < LC_CONV_GAP_S;
    g_lc_greeting = !urgent && (quiet || missed || owed);
    n = hikebotReplyNoted(c, text, out);
    g_lc_greeting = false;
    if (g_calc_count != calcs) return n;          // the calculator is not a chat
    if (n <= 0 && !c->wants_wiki) return n;       // nothing was said
  }
  lcRecord(me, now);
  if (q != LCQ_NONE) lcAnswer(me, q, name, now, out[0], BOT_MSG_MAX + 1);
  if (c->wants_wiki || n <= 0) return n;          // the answer comes later: any greeting waits for the next message

  const HikePerson* is = g_hike_ready ? hikePersonFor(id, c->now_utc) : &none;
  if (q != LCQ_NONE) me->pend = LCG_NONE;        // the answer already says how long it has been
  bool practical = (was.ask != 0 && was.ask != HA_HOWWAS && me->turns > 1) || (was.ask == HA_FINISH) || is->ask == HA_FINISH || was.t_start != is->t_start || was.t_mid != is->t_mid || reminders != remindCount() ||
                   hbHas(padded, "remind;reminder;reminders;timer;finished;starting;setting off;heading out;back at;made it");
  if (urgent || practical || g_hb_plain) return n;

  uint32_t other = 0;
  bool has_other = lcOther(me, &other);
  int topic = q != LCQ_NONE ? SELF_NONE : selfTopic(padded);
  char d[32];

  if (me->pend != LCG_NONE && n < BOT_Q_MAX) {   // the greeting goes first, then the answer
    char mention[32];
    int ml = c->slen < 31 ? c->slen : 31;
    while (ml > 0 && ml < c->slen && ((unsigned char)c->sender[ml] & 0xC0) == 0x80) ml--;
    memcpy(mention, c->sender, ml);
    mention[ml] = 0;
    memmove(out[1], out[0], (size_t)n * (BOT_MSG_MAX + 1));
    lcGreeting(me, mention, c->seed, out[0], BOT_MSG_MAX + 1);
    me->pend = LCG_NONE;
    me->greeted = true;
    n++;
    if (topic != SELF_LONELY) return n;
  }

  if (topic != SELF_LONELY && n > 1) return n;   // an answer of several messages gets no extra line
  if (topic == SELF_LONELY && n < BOT_Q_MAX) {   // neighbours were answered above: now people
    if (has_other) {
      lcDur(now - other, d, sizeof(d));
      snprintf(out[n++], BOT_MSG_MAX + 1, "As for people, my last chat before this one was %s ago. Glad you're here!", d);
    } else {
      lcDur(now, d, sizeof(d));
      if (me->has_prev) snprintf(out[n++], BOT_MSG_MAX + 1, "As for people, you're my only chat since I restarted. I'm glad of it!");
      else snprintf(out[n++], BOT_MSG_MAX + 1, "As for people, you're my first chat since I restarted %s ago.", d);
    }
  } else if (topic == SELF_MOOD && !me->greeted && has_other && now - other >= LC_QUIET_S && n < BOT_Q_MAX) {
    lcDur(now - other, d, sizeof(d));
    snprintf(out[n++], BOT_MSG_MAX + 1, "It's been %s since anyone else chatted, so this is a treat.", d);
  } else if (q == LCQ_NONE && topic == SELF_NONE && !me->greeted && n < BOT_Q_MAX) {
    int l = (int)strlen(out[n - 1]);
    if (l == 0 || out[n - 1][l - 1] == '?') return n;
    if (me->turns >= 3 && !me->thanked) {   // a thank-you, once a conversation, that does not sound like a goodbye
      static const char* const t[4] = {"I'm really enjoying this, %s.", "You're good company, %s.", "I love a good chat, %s.",
                                       "It's great having you here, %s."};
      snprintf(out[n++], BOT_MSG_MAX + 1, t[c->seed % 4], name);
      me->thanked = true;
    } else if (me->turns == 2 && (c->seed >> 4) % 3 == 0 && c->now_utc != 0) {   // a friendly question, once a day at most
      CtxPerson* cp = ctxPerson(id);
      uint16_t day = (uint16_t)(c->now_utc / 86400UL + 1);
      if (cp->how_day != day && !ctxHealth(cp)) {
        snprintf(out[n], BOT_MSG_MAX + 1, "How are you?");
        chatNoteText(cp, out[n], c->now_utc);
        cp->how_day = day;
        n++;
      }
    }
  }
  return n;
}
