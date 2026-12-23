#pragma once
/*
 * LastChat.h - how long since the bot chatted with anyone, and with you; greetings after a quiet spell; a hike tally.
 * Used by HikeBot.h. Pure functions (no mesh, radio or Arduino calls). RAM only: everything starts again after a reboot.
 * All times are the repeater's uptime in seconds, so an unset or corrected clock does not matter.
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define LC_PEOPLE         50
#define LC_CONV_GAP_S     (30UL * 60UL)         // this much quiet from a person starts a new conversation
#define LC_QUIET_S        (24UL * 3600UL)       // nobody at all for this long: "finally a human"
#define LC_MISSED_S       (48UL * 3600UL)       // this person not heard for this long: a personal greeting

enum { LCG_NONE = 0, LCG_BOOT, LCG_QUIET, LCG_MISSED, LCG_BOTH };
enum { LCQ_NONE = 0, LCQ_ANYONE, LCQ_ME, LCQ_MISS, LCQ_REMEMBER, LCQ_BEFORE };

struct LcPerson {
  uint16_t id;              // hash of the name, 0 = free
  bool chatted, has_prev, greeted, thanked;
  uint8_t turns;            // chat messages in this conversation
  uint8_t pend;             // LCG_*: a greeting still owed
  uint16_t hikes;           // hikes finished with the timer
  uint32_t km100;           // their listed distances
  uint32_t used;            // for recycling the oldest slot
  uint32_t last, prev_end;  // last message; end of the conversation before this one
  uint32_t pend_gap;
};

struct LcState {
  LcPerson p[LC_PEOPLE];
  uint16_t id1, id2;        // the two different people who chatted most recently (0 = none)
  uint32_t t1, t2;
};

static LcState g_lc;                 // zero = just restarted
static bool g_lc_greeting = false;   // a greeting goes out with this reply: hbGreet() must not greet a second time

static LcPerson* lcPerson(uint16_t id, uint32_t now) {
  if (id == 0) id = 1;
  LcPerson* pick = &g_lc.p[0];
  for (int i = 0; i < LC_PEOPLE; i++) {
    LcPerson* p = &g_lc.p[i];
    if (p->id == id) { p->used = now; return p; }
    if (pick->id != 0 && (p->id == 0 || p->used < pick->used)) pick = p;
  }
  memset(pick, 0, sizeof(*pick));
  pick->id = id;
  pick->used = now;
  return pick;
}

// the last chat with somebody other than `me`
static bool lcOther(const LcPerson* me, uint32_t* t) {
  if (g_lc.id1 != 0 && g_lc.id1 != me->id) { *t = g_lc.t1; return true; }
  if (g_lc.id2 != 0 && g_lc.id2 != me->id) { *t = g_lc.t2; return true; }
  return false;
}

// a real chat message was answered
static void lcRecord(LcPerson* p, uint32_t now) {
  if (!p->chatted || now - p->last >= LC_CONV_GAP_S) {
    p->has_prev = p->chatted;
    p->prev_end = p->last;
    p->turns = 0;
    p->greeted = false;
    p->thanked = false;
    p->pend = LCG_NONE;       // a greeting not sent in that conversation is stale
  }
  int g = LCG_NONE;
  uint32_t gap = 0;
  if (g_lc.id1 == 0) {
    g = LCG_BOOT;
  } else {
    bool quiet = now - g_lc.t1 >= LC_QUIET_S;
    bool missed = p->chatted && now - p->last >= LC_MISSED_S;
    if (quiet) { g = missed ? LCG_BOTH : LCG_QUIET; gap = now - g_lc.t1; }
    else if (missed) { g = LCG_MISSED; gap = now - p->last; }
  }
  if (g != LCG_NONE) { p->pend = (uint8_t)g; p->pend_gap = gap; }
  if (p->turns < 255) p->turns++;
  p->chatted = true;
  p->last = now;
  if (g_lc.id1 != p->id) { g_lc.id2 = g_lc.id1; g_lc.t2 = g_lc.t1; g_lc.id1 = p->id; }
  g_lc.t1 = now;
}

static void lcDur(uint32_t s, char* o, int cap) {
  unsigned m = s / 60, h = m / 60, d = h / 24;
  h %= 24;
  if (d > 0 && h > 0) snprintf(o, cap, "%u day%s, %u hour%s", d, d == 1 ? "" : "s", h, h == 1 ? "" : "s");
  else if (d > 0) snprintf(o, cap, "%u day%s", d, d == 1 ? "" : "s");
  else if (h > 0) snprintf(o, cap, "%u hour%s", h, h == 1 ? "" : "s");
  else if (m > 0) snprintf(o, cap, "%u minute%s", m, m == 1 ? "" : "s");
  else snprintf(o, cap, "less than a minute");
}

// is the message asking about the last chat? padded = " words like this "
static int lcQuestion(const char* padded) {
  static const struct { const char* key; int q; } k[] = {
    {"when did someone last talk to you", LCQ_ANYONE}, {"when did anyone last talk to you", LCQ_ANYONE},
    {"when did someone last chat", LCQ_ANYONE}, {"when did anyone last chat", LCQ_ANYONE},
    {"has anyone been chatting", LCQ_ANYONE}, {"has anyone been talking", LCQ_ANYONE}, {"has anyone talked to you", LCQ_ANYONE},
    {"has anyone chatted", LCQ_ANYONE}, {"when did you last speak to a human", LCQ_ANYONE},
    {"when did you last talk to a human", LCQ_ANYONE}, {"when did you last talk to someone", LCQ_ANYONE},
    {"when was your last chat", LCQ_ANYONE},
    {"when did we last talk", LCQ_ME}, {"when did we last chat", LCQ_ME}, {"when did we last speak", LCQ_ME},
    {"when did i last speak to you", LCQ_ME}, {"when did i last talk to you", LCQ_ME}, {"when did i last chat", LCQ_ME},
    {"when did you last hear from me", LCQ_ME}, {"how long has it been since we", LCQ_ME},
    {"did you miss me", LCQ_MISS}, {"have you missed me", LCQ_MISS}, {"do you remember me", LCQ_REMEMBER},
    {"have we talked before", LCQ_BEFORE}, {"have we spoken before", LCQ_BEFORE}, {"have we chatted before", LCQ_BEFORE},
    {"have we met", LCQ_BEFORE}};
  if (strcmp(padded, " how long has it been ") == 0) return LCQ_ME;
  for (size_t i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
    char w[48];
    snprintf(w, sizeof(w), " %s ", k[i].key);
    if (strstr(padded, w)) return k[i].q;
  }
  return LCQ_NONE;
}

static void lcAnswer(const LcPerson* p, int q, const char* name, uint32_t now, char* o, int cap) {
  char d[32];
  if (q == LCQ_ANYONE) {
    uint32_t t;
    if (lcOther(p, &t)) {
      lcDur(now - t, d, sizeof(d));
      snprintf(o, cap, "Apart from you, my last chat was %s ago. Lovely to have you here!", d);
    } else {
      lcDur(now, d, sizeof(d));
      if (p->has_prev) snprintf(o, cap, "Apart from our chats, nobody's talked to me since I restarted %s ago.", d);
      else snprintf(o, cap, "You're the first since I restarted %s ago. Lovely to have you!", d);
    }
    return;
  }
  if (!p->has_prev) {
    lcDur(now, d, sizeof(d));
    snprintf(o, cap, "This is the first time we've talked since I restarted %s ago.", d);
    return;
  }
  lcDur(now - p->prev_end, d, sizeof(d));
  const char* lead = q == LCQ_MISS ? "I did! " : q == LCQ_REMEMBER ? "Of course! " : q == LCQ_BEFORE ? "We have! " : "";
  snprintf(o, cap, "%sWe last talked about %s ago, %.24s.", lead, d, name);
}

// the greeting owed to p. mention = their name as they sent it (for "@[name]")
static void lcGreeting(const LcPerson* p, const char* mention, uint32_t seed, char* o, int cap) {
  static const char* const boot[6] = {
    "You're the first person I've heard from since I restarted. Good to have company!",
    "A voice! You're my first chat since I restarted, and I'm glad it's you.",
    "Hello! You're the first since my restart. What a nice way to wake up.",
    "First chat since I restarted! Thanks for breaking the ice.",
    "Oh, lovely. You're the first person since I restarted. Welcome!",
    "You've got the first hello since my restart. Happy to have you!"};
  static const char* const quiet[6] = {       // %s = how long
    "Finally a human! It's been %s since I last spoke to a real person.",
    "A real person! It's been %s. You're a breath of fresh air.",
    "Oh, hello! My last chat was %s ago. So glad you're here.",
    "You've made my day. It's been %s since anyone chatted with me.",
    "Company at last! It's been %s, and I'm very happy to hear from you.",
    "How nice! I've gone %s without a chat. Thanks for dropping by."};
  static const char* const missed[6] = {      // %s = name
    "@[%s] it's so good to hear from you again, it's been too long.",
    "@[%s] you're back! Lovely to hear from you again.",
    "@[%s] great to see your name pop up. I'm glad you came back.",
    "@[%s] hello again! It's been a while, and I'm happy you're here.",
    "@[%s] what a treat to hear from you again!",
    "@[%s] welcome back! It's really good to have you."};
  static const char* const both[6] = {        // name, how long
    "@[%s] finally a human! It's been %s, and good to have you back.",
    "@[%s] you're back! No one's chatted for %s. So happy it's you.",
    "@[%s] a friendly voice after %s of quiet. Great to have you back!",
    "@[%s] what a treat! %s without a chat, and then you.",
    "@[%s] hello again! It's been %s, and I'm thrilled you're here.",
    "@[%s] you broke %s of silence. Thank you, and welcome back!"};
  static uint8_t cyc = 255;
  cyc = cyc == 255 ? (uint8_t)(seed % 6) : (uint8_t)((cyc + 1) % 6);
  char d[32];
  lcDur(p->pend_gap, d, sizeof(d));
  if (p->pend == LCG_BOOT) snprintf(o, cap, "%s", boot[cyc]);
  else if (p->pend == LCG_QUIET) snprintf(o, cap, quiet[cyc], d);
  else if (p->pend == LCG_MISSED) snprintf(o, cap, missed[cyc], mention);
  else snprintf(o, cap, both[cyc], mention, d);
}

// a hike finished with the timer. dist100 < 0 = no listed distance
static void lcTally(uint16_t id, uint32_t now, int dist100, bool quicker, const char* name, char* o, int cap) {
  LcPerson* p = lcPerson(id, now);
  if (p->hikes < 65535) p->hikes++;
  if (dist100 > 0) p->km100 += (uint32_t)dist100;
  unsigned n = p->hikes;
  const char* th = (n % 100 >= 11 && n % 100 <= 13) ? "th" : n % 10 == 1 ? "st" : n % 10 == 2 ? "nd" : n % 10 == 3 ? "rd" : "th";
  char km[32] = "";
  if (p->km100) snprintf(km, sizeof(km), ", %u.%u km all up", (unsigned)(p->km100 / 100), (unsigned)(p->km100 % 100 / 10));
  snprintf(o, cap, "That's your %u%s hike with me%s. %s %.24s!", n, th, km, quicker ? "Quicker than your usual, too. Brilliant," : "Nice work,", name);
}
