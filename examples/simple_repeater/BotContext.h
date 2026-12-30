#pragma once
// BotContext.h - shared "last topic" memory, follow-up questions and facts about people. Pure functions (testable on a PC).
// Everything is in RAM and is forgotten on reboot.
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "PsBuf.h"

#define CTX_PEOPLE   50
#define CTX_FACTS    10
#define CTX_FACT_LEN 40
#define CTX_NAME_LEN 64
#define CTX_Q_LEN    152
#define CTX_SURE_S   600UL      // within 10 minutes the last topic is assumed
#define CTX_ASK_S    86400UL    // up to 24 hours: "Do you mean ...?"

#define CTX_MEM_LEN  56         // a line they said earlier that the chat engine can bring up again
#define CTX_KIND_S   600UL      // what the bot last said still counts for a short reply within 10 minutes

enum { CTX_NONE = 0, CTX_TRAIL, CTX_WIKI, CTX_SELF, CTX_CALC, CTX_ANIMAL };
// what the bot said last to this person (so "yes", "no", "lol", "why", "good" can be answered to fit)
enum { LK_NONE = 0, LK_HOWARE, LK_QOPEN, LK_QYN, LK_JOKE, LK_TIP, LK_STMT, LK_SAFETY };
// how their last hike went (asked after a confirmed finish)
enum { HFB_NONE = 0, HFB_LOVED, HFB_OK, HFB_STEEP, HFB_HARD, HFB_EASY, HFB_CROWDED, HFB_WET, HFB_SHORT };
enum { FACT_NONE = 0, FACT_HEALTH, FACT_LIKE, FACT_OTHER };
enum { CTXR_SAME = 0, CTXR_REWRITTEN, CTXR_REPLY, CTXR_WIKI_MORE, CTXR_SELF_WHY };

struct CtxFact { uint8_t kind; char t[CTX_FACT_LEN]; };
// last area, walk wishes, river and peak (Extras.h). -1 = none, once 'set'
struct XMem {
  uint8_t set;
  int8_t town, region, river;
  int16_t peak, peak2;
  uint32_t place_at, river_at, peak_at;
  char grade[10], size[8], feat[12], km[24];
};

struct CtxPerson {
  uint16_t id;
  uint8_t kind, alt_kind, asked;          // asked: a follow-up question was already asked in this conversation
  uint32_t topic_at, seen_at;
  char subject[CTX_NAME_LEN], alt[CTX_NAME_LEN];
  char last_q[CTX_Q_LEN];
  char pending[CTX_Q_LEN];                // waiting for !yes / !no
  CtxFact fact[CTX_FACTS];
  uint8_t fact_next;
  // chat engine state (ChatBot.h): one shared record per person, so chat, greetings and follow-ups all see the same memory
  uint16_t last_hash, last_tick;          // their last message (repeat check)
  uint32_t last_ts;                       // UTC seconds of it, 0 = clock not set
  char mem[CTX_MEM_LEN];                  // a line they said earlier ("your feet hurt"), or ""
  uint8_t last_kind;                      // LK_*: what the bot said last
  uint16_t kind_tick;
  uint32_t kind_ts;
  uint16_t topics[3];                     // the last few chat topics (rule index + 1, newest first), 0 = none
  // follow-ups
  uint8_t fb;                             // HFB_*: how their last hike went
  int16_t fb_trail;                       // which trail (-1 = not known)
  uint16_t how_day;                       // day number when "How are you?" was last asked (0 = never)
  uint8_t greets;                         // greetings answered (0 = first visit)
  uint8_t asked_q;                        // HBQ_*: a question or list the bot just sent, so the next message can be read as a reply
  uint8_t legend;                         // the bush legend last asked about (index + 1), for "are they dangerous?"
  uint32_t asked_ts, legend_ts;           // when (uptime seconds)
  uint32_t topic_ts, mem_ts;              // UTC seconds of the newest chat topic and of 'mem', 0 = clock not set
  uint16_t topic_tick, mem_tick;          // the same, when the clock is not set
  XMem x;
};
static CtxPerson* g_ctx = NULL;   // CTX_PEOPLE entries, in PSRAM
static int g_ctx_n = 0;

static CtxPerson* ctxPerson(uint16_t id) {
  if (!g_ctx) {
    g_ctx = (CtxPerson*)psBuf(sizeof(CtxPerson) * CTX_PEOPLE);
    g_ctx_n = CTX_PEOPLE;
    if (!g_ctx) { static CtxPerson spare; g_ctx = &spare; g_ctx_n = 1; }   // out of memory: keep running
  }
  CtxPerson* old = &g_ctx[0];
  for (int i = 0; i < g_ctx_n; i++) if (g_ctx[i].id == id) return &g_ctx[i];
  for (int i = 0; i < g_ctx_n; i++) {
    if (g_ctx[i].id == 0) { old = &g_ctx[i]; break; }
    if (g_ctx[i].seen_at < old->seen_at) old = &g_ctx[i];
  }
  memset(old, 0, sizeof(*old));
  old->id = id;
  return old;
}

static inline CtxPerson* ctxFindPerson(uint16_t id) {   // no new slot is made
  if (!g_ctx) return NULL;
  for (int i = 0; i < g_ctx_n; i++) if (g_ctx[i].id == id) return &g_ctx[i];
  return NULL;
}

static void ctxSetTopic(CtxPerson* p, int kind, const char* subject, uint32_t now) {
  p->kind = (uint8_t)kind;
  snprintf(p->subject, sizeof(p->subject), "%s", subject);
  p->alt_kind = CTX_NONE;
  p->topic_at = now;
}

// s and w are lower case words separated by single spaces
static const char* ctxFind(const char* s, const char* w) {
  size_t n = strlen(w);
  for (const char* p = s; (p = strstr(p, w)) != NULL; p++)
    if ((p == s || p[-1] == ' ') && (p[n] == 0 || p[n] == ' ')) return p;
  return NULL;
}
static bool ctxAny(const char* s, const char* list) {   // any ';' separated phrase
  char w[40];
  while (*list) {
    int n = 0;
    while (*list && *list != ';') { if (n < 39) w[n++] = *list; list++; }
    if (*list) list++;
    w[n] = 0;
    if (n && ctxFind(s, w)) return true;
  }
  return false;
}
static bool ctxIs(const char* s, const char* list) {   // the whole message is one of the phrases
  size_t n = strlen(s);
  for (const char* p = list; *p; ) {
    const char* e = strchr(p, ';');
    size_t l = e ? (size_t)(e - p) : strlen(p);
    if (l == n && memcmp(p, s, n) == 0) return true;
    p += l + (e ? 1 : 0);
  }
  return false;
}
// copy of s with the first whole word 'from' replaced
static bool ctxReplace(const char* s, const char* from, const char* to, char* out, int cap) {
  const char* p = ctxFind(s, from);
  if (!p) return false;
  snprintf(out, cap, "%.*s%s%s", (int)(p - s), s, to, p + strlen(from));
  return true;
}
static void ctxLower(const char* in, char* out, int cap) {
  int n = 0;
  for (; *in && n < cap - 1; in++) out[n++] = (*in >= 'A' && *in <= 'Z') ? (char)(*in + 32) : *in;
  out[n] = 0;
}

// "how tall is it" -> "how tall is mount everest". 0 = the message does not refer back.
static bool ctxPronoun(const char* s, const char* subj, int kind, char* out, int cap) {
  static const char* const starts =
    "how tall;how high;how old;how big;how long is;how long does;how far;how steep;how hard;how deep;how wide;how heavy;how fast is;"
    "where is;where was;when was;when did;who is;who was;who invented;who discovered;who built;who wrote;who painted;what is it;"
    "tell me about;tell me more about;is it steep;is it hard;is it easy;is it long;is it far;is it good for;what should i take;what to take;"
    "what is the population;what is the height";
  if (!ctxAny(s, starts)) return false;
  if (ctxAny(s, "what time is it;how long until;is it going;how is it going")) return false;
  static const char* const pro[] = {"that one", "it", "there", "he", "she", "they"};
  for (int i = 0; i < 6; i++) {
    if (i >= 3 && kind != CTX_WIKI) break;
    if (ctxReplace(s, pro[i], subj, out, cap)) return true;
  }
  return false;
}

static const char* const CTX_DAYS = "today;tonight;tomorrow;monday;tuesday;wednesday;thursday;friday;saturday;sunday;this weekend;next week";

// "what about X" / "and X": built from the previous question
static bool ctxShort(const CtxPerson* p, const char* s, char* out, int cap) {
  const char* x = NULL;
  if (strncmp(s, "what about ", 11) == 0) x = s + 11;
  else if (strncmp(s, "how about ", 10) == 0) x = s + 10;
  else if (strncmp(s, "and ", 4) == 0) x = s + 4;
  if (!x || !*x) return false;
  if (strncmp(x, "the ", 4) == 0) x += 4;
  if (p->kind == CTX_TRAIL) {
    if (ctxIs(x, "grade;difficulty;how hard")) { snprintf(out, cap, "how hard is %s", p->subject); return true; }
    if (ctxIs(x, "distance;length;how far")) { snprintf(out, cap, "how far is %s", p->subject); return true; }
    if (ctxIs(x, "time;how long")) { snprintf(out, cap, "how long does %s take", p->subject); return true; }
    if (ctxIs(x, "gear;what to take")) { snprintf(out, cap, "what should i take for %s", p->subject); return true; }
  }
  if (ctxAny(x, "an easier one;easier one;something easier")) { snprintf(out, cap, "suggest an easy walk"); return true; }
  if (ctxIs(x, CTX_DAYS) && p->last_q[0]) {
    char q[CTX_Q_LEN], t[CTX_Q_LEN];
    snprintf(q, sizeof(q), "%s", p->last_q);
    for (const char* d = CTX_DAYS; *d; ) {
      const char* e = strchr(d, ';');
      char w[16];
      snprintf(w, sizeof(w), "%.*s", (int)(e ? e - d : (long)strlen(d)), d);
      if (ctxReplace(q, w, "", t, sizeof(t))) snprintf(q, sizeof(q), "%s", t);
      d = e ? e + 1 : d + strlen(d);
    }
    snprintf(out, cap, "%s %s", q, x);
    return true;
  }
  if ((p->kind == CTX_WIKI || p->kind == CTX_TRAIL) && p->last_q[0]) {   // same question about something else
    char sub[CTX_NAME_LEN];
    ctxLower(p->subject, sub, sizeof(sub));
    return ctxReplace(p->last_q, sub, x, out, cap);
  }
  return false;
}

// s is the normalised message. out receives the new message (REWRITTEN) or a reply for the person (REPLY).
static int ctxResolve(CtxPerson* p, const char* s, uint32_t now, char* out, int cap) {
  if (p->pending[0]) {
    if (ctxIs(s, "yes;yep;yeah;yup;correct")) {
      snprintf(out, cap, "%s", p->pending);
      p->pending[0] = 0;
      p->topic_at = now;
      return CTXR_REWRITTEN;
    }
    p->pending[0] = 0;
    if (ctxIs(s, "no;nope;nah")) {
      p->kind = CTX_NONE;
      snprintf(out, cap, "No worries. What did you mean?");
      return CTXR_REPLY;
    }
  }
  char t[CTX_Q_LEN];
  t[0] = 0;
  int res = CTXR_SAME;
  bool refers = false;
  if (ctxIs(s, "why;why is that;why so;how come")) {
    refers = true;
    if (p->kind == CTX_SELF) res = CTXR_SELF_WHY;
    else if (p->kind == CTX_WIKI) res = CTXR_WIKI_MORE;
  } else if (ctxIs(s, "tell me more;go on;what else about it")) {
    refers = true;
    if (p->kind == CTX_WIKI) res = CTXR_WIKI_MORE;
    else if (p->kind == CTX_TRAIL || p->kind == CTX_ANIMAL) { snprintf(t, sizeof(t), "tell me about %s", p->subject); res = CTXR_REWRITTEN; }
    else if (p->kind == CTX_SELF) res = CTXR_SELF_WHY;
  } else if ((p->kind == CTX_TRAIL || p->kind == CTX_WIKI || p->kind == CTX_ANIMAL) && ctxPronoun(s, p->subject, p->kind, t, sizeof(t))) {
    refers = true;
    res = CTXR_REWRITTEN;
    if (p->alt_kind != CTX_NONE && now - p->topic_at <= CTX_SURE_S) {
      snprintf(out, cap, "Do you mean %s or %s?", p->subject, p->alt);
      return CTXR_REPLY;
    }
  } else if (p->kind == CTX_CALC && ctxAny(s, "that;now in")) {
    refers = true;
    res = CTXR_REWRITTEN;
    if (strncmp(s, "now in ", 7) == 0) snprintf(t, sizeof(t), "%s to %s", p->subject, s + 7);
    else if (ctxIs(s, "double that")) snprintf(t, sizeof(t), "ans * 2");
    else if (ctxIs(s, "halve that;half that")) snprintf(t, sizeof(t), "ans / 2");
    else { refers = false; res = CTXR_SAME; }
  } else if (ctxShort(p, s, t, sizeof(t))) {
    refers = true;
    res = CTXR_REWRITTEN;
  } else if (p->kind == CTX_NONE && ctxIs(s, "how tall is it;how high is it;how old is it;where is it;how far is it;tell me more")) {
    snprintf(out, cap, "Sorry, what are you referring to?");
    return CTXR_REPLY;
  }
  if (!refers || p->kind == CTX_NONE) return CTXR_SAME;
  uint32_t age = now - p->topic_at;
  if (age > CTX_ASK_S) {
    snprintf(out, cap, "It's been a while. What are you referring to?");
    p->kind = CTX_NONE;
    return CTXR_REPLY;
  }
  if (age > CTX_SURE_S) {
    snprintf(p->pending, sizeof(p->pending), "%s", res == CTXR_REWRITTEN ? t : s);
    if (res != CTXR_REWRITTEN) snprintf(p->pending, sizeof(p->pending), "tell me about %s", p->subject);
    snprintf(out, cap, "Do you mean %s? Send !yes or !no.", p->subject);
    return CTXR_REPLY;
  }
  if (res == CTXR_REWRITTEN) snprintf(out, cap, "%s", t);
  return res;
}

// ---- facts ----------------------------------------------------------------------------------------------------
static const char* const CTX_PARTS[] = {"knee", "knees", "ankle", "ankles", "back", "hip", "hips", "foot", "feet", "leg", "legs", "shoulder",
                                        "calf", "calves", "toe", "toes", "heel", "wrist", "neck", "head", "shin", "shins", "hamstring", "elbow"};
static const char* const CTX_ILLS = "a cold;the flu;asthma;diabetes;a blister;blisters;a headache;a cough;a migraine;sunburn;hay fever;a fever;covid";

static void ctxAddFact(CtxPerson* p, int kind, const char* t) {
  for (int i = 0; i < CTX_FACTS; i++) if (p->fact[i].kind == kind && strcmp(p->fact[i].t, t) == 0) return;
  int slot = -1;
  for (int i = 0; i < CTX_FACTS && slot < 0; i++) if (p->fact[i].kind == FACT_NONE) slot = i;
  if (slot < 0) { slot = p->fact_next; p->fact_next = (uint8_t)((p->fact_next + 1) % CTX_FACTS); }
  p->fact[slot].kind = (uint8_t)kind;
  snprintf(p->fact[slot].t, CTX_FACT_LEN, "%s", t);
}

// Learns from a message. Returns true when the person says they are better and a health fact was dropped.
static bool ctxLearn(CtxPerson* p, const char* s) {
  bool better = ctxAny(s, "is better;am better;feeling better;feel better;all better;healed;recovered;fine now;good now;not sore;no longer sore");
  if (better && !ctxAny(s, "if;not better;hope;when;will")) {
    int named = -1, hit = -1;
    for (unsigned k = 0; k < sizeof(CTX_PARTS) / sizeof(CTX_PARTS[0]); k++) if (ctxFind(s, CTX_PARTS[k])) named = (int)k;
    for (int i = 0; i < CTX_FACTS; i++) {
      if (p->fact[i].kind != FACT_HEALTH) continue;
      if (named < 0 || ctxFind(p->fact[i].t, CTX_PARTS[named])) { p->fact[i].kind = FACT_NONE; hit = i; }
    }
    return hit >= 0;
  }
  if (ctxAny(s, "sore;hurts;hurt;hurting;aching;ache;aches;injured;twisted;rolled;busted;bad;stuffed;killing me")) {
    for (unsigned k = 0; k < sizeof(CTX_PARTS) / sizeof(CTX_PARTS[0]); k++)
      if (ctxFind(s, CTX_PARTS[k]) && ctxAny(s, "my;a sore;a bad")) {
        char f[CTX_FACT_LEN];
        snprintf(f, sizeof(f), "sore %s", CTX_PARTS[k]);
        ctxAddFact(p, FACT_HEALTH, f);
      }
  }
  if (ctxAny(s, "i have;i have got;i got")) {
    for (const char* d = CTX_ILLS; *d; ) {
      const char* e = strchr(d, ';');
      char w[24];
      snprintf(w, sizeof(w), "%.*s", (int)(e ? e - d : (long)strlen(d)), d);
      if (ctxFind(s, w)) ctxAddFact(p, FACT_HEALTH, w);
      d = e ? e + 1 : d + strlen(d);
    }
  }
  static const struct { const char* pre; const char* as; int kind; } L[] = {
    {"i like ", "likes ", FACT_LIKE}, {"i love ", "loves ", FACT_LIKE}, {"i enjoy ", "enjoys ", FACT_LIKE},
    {"my favourite ", "favourite ", FACT_LIKE}, {"my favorite ", "favourite ", FACT_LIKE}, {"my dog ", "dog ", FACT_OTHER},
    {"my cat ", "cat ", FACT_OTHER}, {"i am from ", "from ", FACT_OTHER}, {"i live in ", "lives in ", FACT_OTHER}};
  for (unsigned i = 0; i < sizeof(L) / sizeof(L[0]); i++) {
    const char* q = strstr(s, L[i].pre);
    if (!q || (q != s && q[-1] != ' ')) continue;
    q += strlen(L[i].pre);
    if (!*q || ctxIs(q, "it;that;this;you")) continue;
    char tail[CTX_FACT_LEN + 24];
    snprintf(tail, sizeof(tail), "%s", q);
    static const char* const stops[] = {" but ", " because ", " and ", " so ", " when ", " though ", " except ", " if ", " since "};
    for (unsigned k = 0; k < sizeof(stops) / sizeof(stops[0]); k++) {   // keep the thought whole: stop where the sentence turns
      char* c = strstr(tail, stops[k]);
      if (c) *c = 0;
    }
    if (L[i].kind == FACT_OTHER && L[i].as[0] == 'd') { char* sp = strchr(tail, ' '); if (sp) *sp = 0; }   // "my dog rex is great": the name only
    if (L[i].kind == FACT_OTHER && L[i].as[0] == 'c') { char* sp = strchr(tail, ' '); if (sp) *sp = 0; }
    if (!tail[0]) continue;
    char f[CTX_FACT_LEN];
    snprintf(f, sizeof(f), "%s%.*s", L[i].as, CTX_FACT_LEN - 1 - (int)strlen(L[i].as), tail);
    ctxAddFact(p, L[i].kind, f);
  }
  return false;
}

static const CtxFact* ctxHealth(const CtxPerson* p) {
  for (int i = 0; i < CTX_FACTS; i++) if (p->fact[i].kind == FACT_HEALTH) return &p->fact[i];
  return NULL;
}

// ---- pieces of what the bot knows, for chat replies ---------------------------------------------------------------
static const CtxFact* ctxFactOf(const CtxPerson* p, int kind) {
  for (int i = 0; i < CTX_FACTS; i++) if (p->fact[i].kind == kind) return &p->fact[i];
  return NULL;
}

// which: 'h' a health fact ("sore knee"), 'l' something they like ("waterfalls"), 'd' a pet ("your dog Rex"),
// 'p' where they live ("Brisbane"). false = nothing known.
static bool ctxFactPhrase(const CtxPerson* p, char which, char* out, int cap) {
  out[0] = 0;
  if (!p) return false;
  if (which == 'h') {
    const CtxFact* f = ctxFactOf(p, FACT_HEALTH);
    if (!f) return false;
    snprintf(out, cap, "%s", f->t);
    return out[0] != 0;
  }
  if (which == 'l') {
    for (int i = 0; i < CTX_FACTS; i++) {
      if (p->fact[i].kind != FACT_LIKE) continue;
      const char* t = p->fact[i].t;
      static const char* const pre[] = {"likes ", "loves ", "enjoys ", "favourite "};
      for (unsigned k = 0; k < 4; k++) if (strncmp(t, pre[k], strlen(pre[k])) == 0) { t += strlen(pre[k]); break; }
      if (strncmp(t, "to ", 3) == 0) t += 3;
      snprintf(out, cap, "%s", t);
      return out[0] != 0;
    }
    return false;
  }
  for (int i = 0; i < CTX_FACTS; i++) {
    if (p->fact[i].kind != FACT_OTHER) continue;
    const char* t = p->fact[i].t;
    if (which == 'd' && (strncmp(t, "dog ", 4) == 0 || strncmp(t, "cat ", 4) == 0)) {
      snprintf(out, cap, "your %.3s %s", t, t + 4);
      int n = 9;   // "your dog " is 9 characters: capitalise the name
      if ((int)strlen(out) > n && out[n] >= 'a' && out[n] <= 'z') out[n] = (char)(out[n] - 32);
      return true;
    }
    if (which == 'p' && (strncmp(t, "from ", 5) == 0 || strncmp(t, "lives in ", 9) == 0)) {
      snprintf(out, cap, "%s", t + (t[0] == 'f' ? 5 : 9));
      if (out[0] >= 'a' && out[0] <= 'z') out[0] = (char)(out[0] - 32);
      return out[0] != 0;
    }
  }
  return false;
}

// is the bot's last reply recent enough to matter for a short answer?
static inline bool ctxKindFresh(const CtxPerson* p, uint32_t now_utc, uint16_t tick) {
  if (p->last_kind == LK_NONE) return false;
  if (now_utc != 0 && p->kind_ts != 0) return now_utc >= p->kind_ts && (now_utc - p->kind_ts) <= CTX_KIND_S;
  return (uint16_t)(tick - p->kind_tick) <= 6;
}
