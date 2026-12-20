#pragma once
// ---------------------------------------------------------------------------------------------------------------
// ConvBot.h - the conversational side of the command bot.
//
// You write to the bot on the command channel in ordinary sentences ("!how is Tuna's battery?", "!what about now?",
// "!set Koala's tx power to 14", "!put Tuna to sleep until 6am", "!yes"). This file turns one sentence into one structured
// request (CvIntent). MyMesh.cpp carries the request out: it answers from saved data, or polls / sends a CLI command to an
// added repeater, or asks a trailbot repeater on the channel, and reports back with cvFailed / cvDone.
//
// It is rule based (the repeater has no language model): words and phrases, a typo allowed in words of 5+ letters, repeater
// names matched whole, by their first word, or with one typo. Pure functions and RAM only, so it is tested on a PC
// (tools/trailbot_tests/test_convbot.cpp).
//
// Per person it remembers (until the topic changes): the repeater(s) and topic last talked about, a change waiting for "yes"
// (dropped after CV_CONFIRM_S), a question about which of two similar names was meant, and a request that failed (so "yes" /
// "try again" / "later" / "try Koala instead" work).
// ---------------------------------------------------------------------------------------------------------------
#include "PsBuf.h"
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "RemoteCli.h"
#include "PollBot.h"
#include "CmdBot.h"

#include "ConvTypes.h"

enum { CVS_NONE = 0, CVS_CONFIRM, CVS_AMBIG, CVS_NEEDVAL, CVS_FAILED, CVS_NOREPLY };

struct CvMem {
  uint16_t who;          // 0 = free
  uint32_t stamp;        // last used (for replacing the oldest)
  uint8_t state;         // CVS_*
  uint32_t state_at;     // when it was set
  CvIntent last;         // the last request carried out (for follow-ups and retries)
  CvIntent pend;         // a change waiting for yes, or a request waiting for an answer
  int16_t cand[CV_CAND_MAX];
  uint8_t ncand;
  uint8_t need_vt;       // CVS_NEEDVAL: what kind of value is asked for
};

static CvMem* g_cv_p = NULL;   // per-person memory lives in PSRAM (PsBuf.h)
static inline CvMem* cvMemArr() {
  if (!g_cv_p) g_cv_p = (CvMem*)psBuf(sizeof(CvMem) * CV_PEOPLE);
  return g_cv_p;
}
#define g_cv (cvMemArr())

// ---------------------------------------------------------------------------------------------------------------
// text helpers

struct CvTok { char w[CV_TOK_LEN]; uint16_t s, e; uint8_t used; };
struct CvMsg { CvTok t[CV_TOK_MAX]; int n; const char* orig; bool q; };

static inline char cvLc(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }
static inline bool cvTokCh(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_' || c == ':' || c == '+' || (unsigned char)c >= 0x80;
}

static void cvTokenize(const char* text, CvMsg* M) {
  M->n = 0;
  M->orig = text;
  M->q = strchr(text, '?') != NULL;
  const char* p = text;
  while (*p && M->n < CV_TOK_MAX) {
    while (*p && !cvTokCh(*p) && *p != '\'') p++;
    if (!*p) break;
    CvTok* t = &M->t[M->n];
    int n = 0;
    t->s = (uint16_t)(p - text);
    const char* q = p;
    while (*q && (cvTokCh(*q) || *q == '\'')) {
      if (*q == '\'') {   // tuna's -> tuna, don't -> dont
        if ((q[1] == 's' || q[1] == 'S') && !cvTokCh(q[2]) && q[2] != '\'') { q += 2; break; }
        q++;
        continue;
      }
      if (n < CV_TOK_LEN - 1) t->w[n++] = cvLc(*q);
      q++;
    }
    // a typographic apostrophe (E2 80 99) inside a word is not part of it: it ends here
    t->e = (uint16_t)(q - text);
    while (n > 0 && (t->w[n - 1] == '.' || t->w[n - 1] == ':' || t->w[n - 1] == '-' || t->w[n - 1] == '_')) n--;   // trailing punctuation
    t->w[n] = 0;
    t->used = 0;
    p = q;
    if (n > 0) M->n++;
  }
}

// edit distance of at most one between two words: one letter different, one letter extra or missing. A letter added or dropped at
// the very START is not a typo ("sleep" is not "asleep").
static bool cvEd1(const char* a, const char* b) {
  int la = (int)strlen(a), lb = (int)strlen(b);
  if (la < lb) { const char* t = a; a = b; b = t; int x = la; la = lb; lb = x; }
  if (la - lb > 1) return false;
  int i = 0;
  while (i < lb && a[i] == b[i]) i++;
  if (i == la) return true;
  if (la == lb) return strcmp(a + i + 1, b + i + 1) == 0;                       // one letter different
  if (i == 0) return false;                                                      // a letter at the start
  return strcmp(a + i + 1, b + i) == 0;                                          // one letter extra in a
}

static bool cvTransposed(const char* a, const char* b) {   // two neighbouring letters swapped (e.g. "batetry")
  int la = (int)strlen(a);
  if (la != (int)strlen(b) || la < 2) return false;
  int i = 0;
  while (i < la && a[i] == b[i]) i++;
  if (i >= la - 1) return false;
  return a[i] == b[i + 1] && a[i + 1] == b[i] && strcmp(a + i + 2, b + i + 2) == 0;
}

// token matches a word: equal, or (both 6+ letters) one typo. (Shorter words must be exact: "state" and "stats" are different words.)
static bool g_cv_exact = false;   // set while a table is scanned for exact words first ("rxdelay" must not be read as a typo of "txdelay")
static bool cvTokIs(const char* tok, const char* w) {
  if (strcmp(tok, w) == 0) return true;
  if (g_cv_exact) return false;
  if (strlen(tok) < 6 || strlen(w) < 6) return false;
  return cvEd1(tok, w) || cvTransposed(tok, w);
}

// "a|b c|d": alternatives of one or more words. Returns the index of the first token where one starts (unused tokens only), -1 if none.
// Whole-word match, a typo allowed in words of 5+ letters. mark = those tokens are used up.
static int cvPhrase(CvMsg* M, const char* list, bool mark = false, int from = 0, int to = -1) {
  if (to < 0 || to > M->n) to = M->n;
  const char* p = list;
  while (*p) {
    char alt[64];
    int al = 0;
    while (*p && *p != '|' && al < 63) alt[al++] = *p++;
    alt[al] = 0;
    if (*p == '|') p++;
    char wd[4][CV_TOK_LEN];
    int nw = 0, k = 0;
    for (int i = 0; i <= al && nw < 4; i++) {
      if (alt[i] == ' ' || alt[i] == 0) {
        if (k > 0) { wd[nw][k] = 0; nw++; k = 0; }
      } else if (k < CV_TOK_LEN - 1) {
        wd[nw][k++] = alt[i];
      }
    }
    if (nw == 0) continue;
    for (int i = from; i < to; i++) {
      if (M->t[i].used) continue;
      int idx[4];
      int p = i;
      bool ok = true;
      for (int j = 0; j < nw && ok; j++) {
        while (j > 0 && p < to && M->t[p].used) p++;   // a repeater name between the words is skipped ("clear Tuna's stats")
        if (p >= to || M->t[p].used || !cvTokIs(M->t[p].w, wd[j])) ok = false;
        else idx[j] = p++;
      }
      if (ok) {
        if (mark) for (int j = 0; j < nw; j++) M->t[idx[j]].used = 1;
        return i;
      }
    }
  }
  return -1;
}

static inline bool cvHas(CvMsg* M, const char* list) { return cvPhrase(M, list) >= 0; }

// one word against a list of single words (typos allowed in words of 5+ letters)
static bool cvWordIn(const char* w, const char* list) {
  const char* p = list;
  while (*p) {
    char alt[40];
    int al = 0;
    while (*p && *p != '|' && al < 39) alt[al++] = *p++;
    alt[al] = 0;
    if (*p == '|') p++;
    if (al && !strchr(alt, ' ') && cvTokIs(w, alt)) return true;
  }
  return false;
}

static bool cvAllIn(CvMsg* M, const char* list) {   // every unused token is one of the words in list
  for (int i = 0; i < M->n; i++) {
    if (!M->t[i].used && !cvWordIn(M->t[i].w, list)) return false;
  }
  return true;
}

static bool cvIsNumber(const char* w, double* v) {
  const char* p = w;
  bool neg = false;
  if (*p == '-' || *p == '+') { neg = *p == '-'; p++; }
  if (!(*p >= '0' && *p <= '9')) return false;
  double r = 0, f = 0, d = 1;
  bool dot = false;
  while ((*p >= '0' && *p <= '9') || *p == '.') {
    if (*p == '.') {
      if (dot) return false;
      dot = true;
    } else if (!dot) r = r * 10 + (*p - '0');
    else { d *= 10; f += (*p - '0') / d; }
    p++;
  }
  if (*p) {   // a unit glued on: 20dbm, 14db, 915.8mhz, 250khz
    if (strcmp(p, "dbm") && strcmp(p, "db") && strcmp(p, "mhz") && strcmp(p, "khz") && strcmp(p, "v") && strcmp(p, "c") && strcmp(p, "deg") &&
        strcmp(p, "m") && strcmp(p, "min") && strcmp(p, "s") && strcmp(p, "x") && strcmp(p, "%")) return false;
  }
  *v = neg ? -(r + f) : (r + f);
  return true;
}

// ---------------------------------------------------------------------------------------------------------------
// tables

enum { V_NONE = 0, V_NUM, V_INT, V_ONOFF, V_TEXT, V_RADIO, V_WORD, V_SLEEPY };

struct CvKey { const char* ph; const char* key; uint8_t vt; uint8_t topic; uint8_t nogs; };   // nogs: the command has no get / set (powersaving)

static const CvKey CV_KEYS[] = {
  {"tx power|txpower|transmit power|transmission power|output power|power output|power level|tx|transmitter|transmit|transmitting|transmits", "tx", V_INT, CT_TX, 0},
  {"frequency|freq|mhz", "freq", V_NUM, CT_GET, 0},
  {"radio settings|radio params|radio parameters|lora settings|lora params|radio config|radio configuration|bandwidth|spreading factor|coding rate|radio", "radio", V_RADIO, CT_RADIO, 0},
  {"latitude|lat", "lat", V_NUM, CT_GET, 0},
  {"longitude|lon|lng", "lon", V_NUM, CT_GET, 0},
  {"direct txdelay|direct tx delay|direct delay|direct.txdelay", "direct.txdelay", V_NUM, CT_GET, 0},
  {"txdelay|tx delay|transmit delay|flood delay", "txdelay", V_NUM, CT_GET, 0},
  {"rxdelay|rx delay|receive delay", "rxdelay", V_NUM, CT_GET, 0},
  {"duty cycle|dutycycle|duty", "dutycycle", V_INT, CT_GET, 0},
  {"airtime factor|air time factor|af", "af", V_NUM, CT_GET, 0},
  {"flood advert interval|flood.advert.interval", "flood.advert.interval", V_INT, CT_GET, 0},
  {"advert interval|advertise interval|advert timer|advert.interval", "advert.interval", V_INT, CT_GET, 0},
  {"flood max|max hops|hop limit|flood limit|max flood|flood.max", "flood.max", V_INT, CT_GET, 0},
  {"path hash mode|hash mode|path hash|path.hash.mode", "path.hash.mode", V_INT, CT_GET, 0},
  {"loop detect|loop detection|loop.detect", "loop.detect", V_WORD, CT_GET, 0},
  {"multi acks|multiacks|multi.acks", "multi.acks", V_INT, CT_GET, 0},
  {"agc reset interval|agc reset|agc.reset.interval", "agc.reset.interval", V_INT, CT_GET, 0},
  {"interference threshold|int thresh|int.thresh", "int.thresh", V_INT, CT_GET, 0},
  {"channel activity detection|cad", "cad", V_INT, CT_GET, 0},
  {"guest password|guest.password", "guest.password", V_TEXT, CT_GET, 0},
  {"owner info|owner information|owner", "owner.info", V_TEXT, CT_GET, 0},
  {"adc multiplier|adc.multiplier", "adc.multiplier", V_NUM, CT_GET, 0},
  {"power saving|powersaving|power save", "powersaving", V_ONOFF, CT_GET, 1},
  {"fem rx gain|fem rxgain|radio.fem.rxgain", "radio.fem.rxgain", V_ONOFF, CT_GET, 0},
  {"fem tx gain|fem txgain|radio.fem.txgain", "radio.fem.txgain", V_ONOFF, CT_GET, 0},
  {"rx gain|rxgain|boosted gain|radio.rxgain", "radio.rxgain", V_ONOFF, CT_GET, 0},
  {"role", "role", V_NONE, CT_GET, 0},
  {"public key|pubkey|public.key", "public.key", V_NONE, CT_GET, 0},
  {"name|callsign|rename", "name", V_TEXT, CT_NAME, 0},
  {NULL, NULL, 0, 0, 0}
};

struct CvTopicRow { const char* ph; uint8_t topic; };

static const CvTopicRow CV_TOPICS[] = {
  {"battery|batt|volts|voltage|charge|charging|juice|power left|flat", CT_BATT},
  {"temperature|temp|temps|hot|cold|warm|heat|degrees|celsius|overheating", CT_TEMP},
  {"neighbours|neighbors|neighbour|neighbor|nearby repeaters|who can hear|who hears|hear it|hearing|who hear", CT_NEIGH},
  {"snr|signal|rssi|signal strength|signal to noise|hear|hears", CT_SNR},
  {"asleep|sleeping|awake|sleep state|sleep status|napping|is it repeating|is repeating|wakes|waking|wake up|wake|wakeup|gone to sleep|go to sleep|gone asleep|fallen asleep", CT_SLEEPST},
  {"version|firmware|software|build|ver", CT_VER},
  {"uptime|up time|how long running|how long up|been up|been running|running for|since boot|last reboot|last rebooted", CT_UP},
  {"clock|what time|date|time", CT_CLOCK},
  {"last heard|last seen|last advert|last poll|when was it heard|heard from|last contact", CT_HEARD},
  {"noise floor|noise", CT_NOISE},
  {"packets|traffic|airtime|air time|packet counts", CT_PKTS},
  {"board|hardware|device|model", CT_BOARD},
  {"hops|how far|distance|route|path", CT_HOPS},
  {"location|coordinates|gps position|located|position|where", CT_LOC},
  {"status|stats|statistics|doing|health|healthy|okay|alright|all good|fine|going|summary|overview|report", CT_STATUS},
  {NULL, 0}
};

static const char* CV_LIVE_WORDS = "now|currently|current|right now|latest|live|just now|at the moment|fresh|real time|realtime|right away|up to date|again|recheck|refresh|re-check";
static const char* CV_QWORDS = "is|are|was|were|did|does|do|has|have|what|whats|how|hows|when|why|which|who|where|can|could|will|would|any|tell|show|check";
static const char* CV_FILLERS = "please|pls|can|could|would|will|you|kindly|hey|bot|trailbot|just|go|ahead|and|then|also|ok|okay|so|i|want|need|to|like|wanna|id|lets|let|us|me|for|the|a|an|of|on|at|in|if|it|its|that|one|there";

static const char* CV_YES = "yes|yep|yeah|yup|y|ok|okay|sure|go|proceed|confirm|confirmed|affirmative|please|do it|go ahead|absolutely|correct|aye|yes please|do|it|that|them|one|thanks|thank you|ahead|sounds good|fine|right";
static const char* CV_BARE_OK = "how|is|what|whats|hows|about|and|its|the|now|please|status|up|doing|with|then|ok|okay|are|tell|me|give|show|check|on|of|for";
static const char* CV_RETRYW = "yes|yep|yeah|yup|y|ok|okay|sure|go|proceed|again|retry|try|resend|ahead|aye|do|please|send|redo|once|more|time|it|that|check";
static const char* CV_NO = "no|nope|nah|cancel|stop|abort|dont|never mind|nevermind|leave it|forget it|negative|no thanks|n|thanks|it|that|cancel that|skip|nothing";

// ---------------------------------------------------------------------------------------------------------------
// repeater names

typedef char CvNameToks[CV_NAME_TOKS][CV_TOK_LEN];
static CvNameToks* g_cv_nt_p = NULL;   // the repeater name tokens live in PSRAM (PsBuf.h)
static inline CvNameToks* cvNtArr() {
  if (!g_cv_nt_p) g_cv_nt_p = (CvNameToks*)psBuf(sizeof(CvNameToks) * CV_NAMES_MAX);
  return g_cv_nt_p;
}
#define g_cv_nt (cvNtArr())
static uint8_t g_cv_nn[CV_NAMES_MAX];

static void cvPrepNames(const char* const* names, int nn) {
  for (int i = 0; i < nn && i < CV_NAMES_MAX; i++) {
    CvMsg tmp;
    cvTokenize(names[i], &tmp);
    int k = tmp.n < CV_NAME_TOKS ? tmp.n : CV_NAME_TOKS;
    for (int j = 0; j < k; j++) snprintf(g_cv_nt[i][j], CV_TOK_LEN, "%s", tmp.t[j].w);
    g_cv_nn[i] = (uint8_t)k;
  }
}

struct CvClaim { int name; int pos; int ntok; uint8_t cand_n; int16_t cand[CV_CAND_MAX]; };

// Finds the repeaters the sentence names, left to right: a whole name (longest first), else the first word of a longer name when
// only one name starts with it (more than one = ambiguous), else a name that is one typo away. Tokens at or after 'limit' are not looked at.
static int cvClaims(CvMsg* M, int nn, int limit, CvClaim* out, int maxc) {
  int nc = 0;
  if (nn > CV_NAMES_MAX) nn = CV_NAMES_MAX;
  int i = 0;
  while (i < limit && nc < maxc) {
    if (M->t[i].used) { i++; continue; }
    int best = -1, bestn = 0;
    for (int k = 0; k < nn; k++) {   // 1. a whole name
      int nt = g_cv_nn[k];
      if (nt == 0 || i + nt > limit) continue;
      bool ok = true;
      for (int j = 0; j < nt && ok; j++) {
        if (M->t[i + j].used || strcmp(M->t[i + j].w, g_cv_nt[k][j]) != 0) ok = false;
      }
      if (ok && nt > bestn) { best = k; bestn = nt; }
    }
    if (best >= 0) {
      out[nc].name = best; out[nc].pos = i; out[nc].ntok = bestn; out[nc].cand_n = 0;
      nc++;
      i += bestn;
      continue;
    }
    const char* w = M->t[i].w;
    int lw = (int)strlen(w);
    if (lw >= 5 && w[lw - 1] == 's') {   // "tunas battery": the possessive without its apostrophe
      char base[CV_TOK_LEN];
      memcpy(base, w, (size_t)lw - 1);
      base[lw - 1] = 0;
      int hit = -1;
      for (int k = 0; k < nn; k++) if (g_cv_nn[k] == 1 && strcmp(base, g_cv_nt[k][0]) == 0) { hit = k; break; }
      if (hit >= 0) {
        out[nc].name = hit; out[nc].pos = i; out[nc].ntok = 1; out[nc].cand_n = 0;
        nc++; i++;
        continue;
      }
    }
    // known words are never a partial or typo of a name
    static const char* const stop = "battery|temperature|neighbours|neighbors|version|firmware|status|uptime|clock|sleep|sleeping|asleep|awake|power|radio|signal|reboot|restart|please|repeater|repeaters|all|every|everything|again|latest|current|currently";
    bool known = cvWordIn(w, stop);
    if (!known && lw >= 3) {
      int cand[CV_CAND_MAX], nca = 0, total = 0;
      for (int k = 0; k < nn; k++) {   // 2. the first word of a longer name (any word of 4+ letters)
        int nt = g_cv_nn[k];
        bool hit = false;
        if (nt > 1) {
          if (strcmp(w, g_cv_nt[k][0]) == 0) hit = true;
          else if (lw >= 4) for (int j = 1; j < nt; j++) if (strcmp(w, g_cv_nt[k][j]) == 0) hit = true;
        }
        if (hit) { total++; if (nca < CV_CAND_MAX) cand[nca++] = k; }
      }
      if (total == 1) {
        out[nc].name = cand[0]; out[nc].pos = i; out[nc].ntok = 1; out[nc].cand_n = 0;
        nc++; i++;
        continue;
      }
      if (total > 1) {
        out[nc].name = -1; out[nc].pos = i; out[nc].ntok = 1; out[nc].cand_n = (uint8_t)nca;
        for (int a = 0; a < nca; a++) out[nc].cand[a] = (int16_t)cand[a];
        nc++; i++;
        continue;
      }
      if (lw >= 5) {   // 3. one typo in a single word name
        int hit = -1, hits = 0;
        for (int k = 0; k < nn; k++) {
          if (g_cv_nn[k] != 1 || (int)strlen(g_cv_nt[k][0]) < 4) continue;
          if (cvEd1(w, g_cv_nt[k][0]) || cvTransposed(w, g_cv_nt[k][0])) { hit = k; hits++; }
        }
        if (hits == 1) {
          out[nc].name = hit; out[nc].pos = i; out[nc].ntok = 1; out[nc].cand_n = 0;
          nc++; i++;
          continue;
        }
      }
    }
    i++;
  }
  return nc;
}

// ---------------------------------------------------------------------------------------------------------------
// people

static CvMem* cvPerson(uint16_t who, uint32_t now_s, bool create) {
  if (who == 0) who = 1;
  CvMem* free_slot = NULL;
  CvMem* oldest = &g_cv[0];
  for (int i = 0; i < CV_PEOPLE; i++) {
    if (g_cv[i].who == who) { g_cv[i].stamp = now_s; return &g_cv[i]; }
    if (g_cv[i].who == 0 && free_slot == NULL) free_slot = &g_cv[i];
    if (g_cv[i].stamp < oldest->stamp) oldest = &g_cv[i];
  }
  if (!create) return NULL;
  CvMem* m = free_slot ? free_slot : oldest;
  memset(m, 0, sizeof(CvMem));
  m->who = who;
  m->stamp = now_s;
  return m;
}

static void cvSay(CvIntent* o, const char* fmt, const char* a = "", const char* b = "") {
  memset(o, 0, sizeof(CvIntent));
  o->kind = CV_SAY;
  snprintf(o->say, sizeof(o->say), fmt, a, b);
}

// the host calls these after it has carried a request out
static void cvFailed(uint16_t who, bool no_reply, uint32_t now_s) {
  CvMem* m = cvPerson(who, now_s, false);
  if (!m || m->last.kind == CV_NONE) return;
  m->state = no_reply ? CVS_NOREPLY : CVS_FAILED;
  m->state_at = now_s;
}
static void cvDone(uint16_t who, uint32_t now_s) {
  CvMem* m = cvPerson(who, now_s, false);
  if (m && (m->state == CVS_FAILED || m->state == CVS_NOREPLY)) m->state = CVS_NONE;
}

// ---------------------------------------------------------------------------------------------------------------
// durations and times inside a sentence

// tries 4, 3, 2, 1 tokens from idx joined with spaces
static bool cvTryMinutes(CvMsg* M, int idx, uint32_t* mins, int* used) {
  for (int n = 4; n >= 1; n--) {
    if (idx + n > M->n) continue;
    char b[80];
    b[0] = 0;
    for (int j = 0; j < n; j++) {
      if (j) strncat(b, " ", sizeof(b) - strlen(b) - 1);
      strncat(b, M->t[idx + j].w, sizeof(b) - strlen(b) - 1);
    }
    if (rcParseMinutes(b, mins)) { *used = n; return true; }
  }
  return false;
}
static bool cvTryClock(CvMsg* M, int idx, int* mod, int* used) {
  for (int n = 2; n >= 1; n--) {
    if (idx + n > M->n) continue;
    char b[60];
    b[0] = 0;
    for (int j = 0; j < n; j++) {
      if (j) strncat(b, " ", sizeof(b) - strlen(b) - 1);
      strncat(b, M->t[idx + j].w, sizeof(b) - strlen(b) - 1);
    }
    if (rcParseClock(b, mod)) { *used = n; return true; }
  }
  return false;
}

// "for 90 minutes" / "until 6am" / "in 2 hours" / "at 9pm": minutes from now. 0 = none found, -1 = a time was given but the clock is not set.
static long cvWhen(CvMsg* M, int mod_now, bool allow_bare) {
  for (int i = 0; i < M->n; i++) {   // "overnight" = until 6 in the morning
    if (!M->t[i].used && !strcmp(M->t[i].w, "overnight")) {
      M->t[i].used = 1;
      if (mod_now < 0) return -1;
      return (long)rcMinutesUntil(mod_now, 360);
    }
  }
  for (int i = 0; i < M->n; i++) {
    if (M->t[i].used) continue;
    const char* w = M->t[i].w;
    bool dur_w = !strcmp(w, "for") || !strcmp(w, "in") || !strcmp(w, "after") || !strcmp(w, "within");
    bool clk_w = !strcmp(w, "until") || !strcmp(w, "till") || !strcmp(w, "til") || !strcmp(w, "at") || !strcmp(w, "by") || !strcmp(w, "around");
    uint32_t mins; int mod, used;
    if (dur_w && i + 1 < M->n && cvTryMinutes(M, i + 1, &mins, &used)) {
      for (int j = 0; j <= used; j++) M->t[i + j].used = 1;
      return (long)mins;
    }
    if (clk_w && i + 1 < M->n && cvTryClock(M, i + 1, &mod, &used)) {
      for (int j = 0; j <= used; j++) M->t[i + j].used = 1;
      if (mod_now < 0) return -1;
      return (long)rcMinutesUntil(mod_now, mod);
    }
  }
  if (allow_bare) {   // "sleep 90 tuna": a duration right after the verb
    for (int i = 0; i < M->n; i++) {
      if (M->t[i].used) continue;
      uint32_t mins; int used;
      double dv;
      bool numlead = cvIsNumber(M->t[i].w, &dv);
      if ((numlead || !strcmp(M->t[i].w, "half") || !strcmp(M->t[i].w, "an")) && cvTryMinutes(M, i, &mins, &used)) {
        for (int j = 0; j < used; j++) M->t[i + j].used = 1;
        return (long)mins;
      }
    }
  }
  return 0;
}

// ---------------------------------------------------------------------------------------------------------------
// confirmations

static void cvConfirmText(const CvIntent* in, const char* rname, char* out, int cap) {
  if (in->kind == CV_SLEEP) {
    if (in->minutes) {
      char d[24];
      if (in->minutes % 60 == 0) snprintf(d, sizeof(d), "%uh", (unsigned)(in->minutes / 60));
      else if (in->minutes >= 120) snprintf(d, sizeof(d), "%uh%02um", (unsigned)(in->minutes / 60), (unsigned)(in->minutes % 60));
      else snprintf(d, sizeof(d), "%um", (unsigned)in->minutes);
      snprintf(out, (size_t)cap, "Put %s to sleep for %s (repeat off, then wake)? yes/no", rname, d);
    } else {
      snprintf(out, (size_t)cap, "Put %s to sleep until you wake it (repeat off)? yes/no", rname);
    }
  } else if (in->kind == CV_WAKE) {
    snprintf(out, (size_t)cap, "Wake %s (repeat on)? yes/no", rname);
  } else if (strcmp(in->cli, "poweroff") == 0) {
    snprintf(out, (size_t)cap, "Power off %s? It stays off until someone turns it on by hand. yes/no", rname);
  } else if (strcmp(in->cli, "erase") == 0) {
    snprintf(out, (size_t)cap, "ERASE %s (factory reset)? yes/no", rname);
  } else {
    snprintf(out, (size_t)cap, "Send '%s' to %s? yes/no", in->cli, rname);
  }
}

// ---------------------------------------------------------------------------------------------------------------
// the main entry

struct CvCtx {
  CvMem* mem;
  const char* const* names;
  const uint8_t* flags;
  int nn;
  uint32_t now;
  int mod;
};

static CvMsg g_cv_msg;   // the sentence being read (static: keeps the stack small; the bot reads one sentence at a time)

// A request is known. Checks it can be carried out and, for a change, asks for "yes" first.
static bool cvFinish(CvCtx* C, CvIntent* o, CvIntent* out) {
  CvMem* mem = C->mem;
  *out = *o;
  if (o->kind == CV_READ) {
    if (o->nrep == 0 && !o->all) return false;
    mem->last = *o;
    return true;
  }
  if (o->all) { cvSay(out, "I won't send changes to every repeater, name one"); return true; }
  if (o->nrep > 1) { cvSay(out, "One repeater at a time for changes"); return true; }
  if (o->nrep == 0) { cvSay(out, "Which repeater?"); return true; }
  int k = o->rep[0];
  if (k < 0 || k >= C->nn) { cvSay(out, "Which repeater?"); return true; }
  if (!(C->flags[k] & CVF_ADDED)) {
    if (C->flags[k] & CVF_TRAIL) cvSay(out, "%s is a trailbot repeater, so no login. Add it with !add <key> <password> to manage it", C->names[k]);
    else cvSay(out, "%s isn't added. Use !add <key> <password>", C->names[k]);
    return true;
  }
  bool needs_yes = true;
  if (o->kind == CV_CLI) {
    int cls = rcClassify(o->cli);
    if (cls == RC_READ || cls == RC_SECRET) needs_yes = false;
  }
  if (o->kind == CV_LATER || o->confirmed) needs_yes = false;
  if (!needs_yes) {
    mem->last = *o;
    return true;
  }
  mem->pend = *o;
  mem->pend.confirmed = 0;
  mem->state = CVS_CONFIRM;
  mem->state_at = C->now;
  char q[CV_SAY_LEN + 1];
  cvConfirmText(o, C->names[k], q, sizeof(q));
  cvSay(out, "%s", q);
  return true;
}

static void cvAskWhich(CvCtx* C, CvIntent* out) {
  char q[CV_SAY_LEN + 1];
  snprintf(q, sizeof(q), "Which one:");
  for (int a = 0; a < C->mem->ncand; a++) {
    int k = C->mem->cand[a];
    if (k < 0 || k >= C->nn) continue;
    char item[48];
    snprintf(item, sizeof(item), "%s %s", a ? ", or" : "", C->names[k]);
    if (strlen(q) + strlen(item) + 2 < sizeof(q)) strcat(q, item);
  }
  strcat(q, "?");
  cvSay(out, "%s", q);
}

static const char* const CV_IMPER = "set|change|make|update|adjust|configure|modify|alter|put|send|tell|turn|switch|rename|reboot|restart|reset|sleep|wake|hibernate|nap|resume|advertise|advert|sync|fix|start|stop|erase|clear|wipe|remove|delete|forget|discover|scan|shut|shutdown|poweroff|power|cycle|enable|disable|raise|lower|increase|decrease|reduce|boost|bump|bounce|flash|upgrade|awaken|call|let|get|snooze|silence|repeat|repeating";

// first word that is not a filler and not a repeater name
static const char* cvFirstWord(CvMsg* M) {
  for (int i = 0; i < M->n; i++) {
    if (M->t[i].used) continue;
    if (cvWordIn(M->t[i].w, CV_FILLERS)) continue;
    return M->t[i].w;
  }
  return NULL;
}

// "yes", "no", an answer to "which one?", a value that was asked for, "try again" ... Returns true when the sentence was one of those.
static bool cvPending(CvCtx* C, CvMsg* M, const char* text, CvIntent* out, bool* result) {
  CvMem* mem = C->mem;
  *result = true;
  if (mem->state == CVS_CONFIRM && C->now - mem->state_at > CV_CONFIRM_S) mem->state = CVS_NONE;   // too old: never run a stale change
  if (mem->state == CVS_CONFIRM) {
    if (M->n <= 5 && cvAllIn(M, CV_YES) && cvHas(M, "yes|yep|yeah|yup|y|ok|okay|sure|go|proceed|confirm|confirmed|affirmative|absolutely|aye|do|ahead")) {
      *out = mem->pend;
      out->confirmed = 1;
      mem->last = *out;
      mem->state = CVS_NONE;
      return true;
    }
    if (M->n <= 5 && cvAllIn(M, CV_NO) && cvHas(M, "no|nope|nah|cancel|stop|abort|dont|never mind|nevermind|leave it|forget it|negative|n|skip")) {
      mem->state = CVS_NONE;
      cvSay(out, "OK, cancelled");
      return true;
    }
    mem->state = CVS_NONE;   // something else: the change is dropped and the sentence is read on its own
  }
  if (mem->state == CVS_AMBIG) {
    mem->state = CVS_NONE;
    int pick = -1;
    if (mem->ncand == 0) {   // "which repeater?": the answer names it
      CvClaim cl[CV_REPS];
      int nc = cvClaims(M, C->nn, M->n, cl, CV_REPS);
      if (nc >= 1 && cl[0].name >= 0) pick = cl[0].name;
    } else {
      int bestc = -1, bests = 0;
      bool tie = false;
      for (int c = 0; c < mem->ncand; c++) {
        int k = mem->cand[c];
        if (k < 0 || k >= C->nn) continue;
        int score = 0;
        for (int j = 0; j < g_cv_nn[k]; j++) {
          for (int i = 0; i < M->n; i++) if (!strcmp(M->t[i].w, g_cv_nt[k][j])) { score++; break; }
        }
        if (score > bests) { bests = score; bestc = k; tie = false; }
        else if (score == bests && score > 0) tie = true;
      }
      if (bestc >= 0 && !tie) pick = bestc;
      if (pick < 0 && M->n <= 3) {   // "first", "second", "1", "2"
        static const char* const ord[] = {"first|1|one|1st", "second|2|two|2nd", "third|3|three|3rd", "fourth|4|four|4th", "fifth|5|five|5th", "sixth|6|six|6th"};
        for (int c = 0; c < mem->ncand && c < 6; c++) if (cvHas(M, ord[c])) { pick = mem->cand[c]; break; }
      }
    }
    if (pick >= 0) {
      CvIntent in = mem->pend;
      in.rep[0] = (int16_t)pick;
      in.nrep = 1;
      *result = cvFinish(C, &in, out);
      return true;
    }
    // not an answer: a new sentence
  }
  if (mem->state == CVS_NEEDVAL) {
    mem->state = CVS_NONE;
    // only a short answer is a value: a new command ("rename tuna to ...", "make koala 915.8 mhz") is read on its own
    bool new_cmd = false;
    {
      const char* fw = cvFirstWord(M);
      if (fw && cvWordIn(fw, CV_IMPER)) new_cmd = true;
      if (mem->need_vt != V_TEXT && M->n > 4) new_cmd = true;
      if (mem->need_vt != V_TEXT && !new_cmd) { CvClaim cl0[CV_REPS]; if (cvClaims(M, C->nn, M->n, cl0, CV_REPS) > 0) new_cmd = true; }
      if (mem->need_vt == V_TEXT && M->n > 8) new_cmd = true;
    }
    char val[CV_CLI_LEN + 1];
    val[0] = 0;
    int vt = mem->need_vt;
    double dv = 0;
    if (vt == V_TEXT) {
      snprintf(val, sizeof(val), "%s", text);
    } else if (vt == V_ONOFF) {
      if (cvHas(M, "on|enable|enabled|true|yes|start")) snprintf(val, sizeof(val), "on");
      else if (cvHas(M, "off|disable|disabled|false|no|stop")) snprintf(val, sizeof(val), "off");
    } else if (vt == V_WORD) {
      static const char* const w[] = {"off", "minimal", "moderate", "strict"};
      for (int i = 0; i < 4; i++) if (cvHas(M, w[i])) { snprintf(val, sizeof(val), "%s", w[i]); break; }
    } else if (vt == V_RADIO) {
      int got = 0;
      for (int i = 0; i < M->n && got < 4; i++) {
        if (cvIsNumber(M->t[i].w, &dv)) {
          if (got) strncat(val, ",", sizeof(val) - strlen(val) - 1);
          char num[CV_TOK_LEN + 4];
          snprintf(num, sizeof(num), "%s", M->t[i].w);
          int nl = (int)strlen(num);
          while (nl > 0 && !(num[nl - 1] >= '0' && num[nl - 1] <= '9')) num[--nl] = 0;
          strncat(val, num, sizeof(val) - strlen(val) - 1);
          got++;
        }
      }
      if (got < 4) val[0] = 0;
    } else {
      for (int i = 0; i < M->n; i++) {
        if (cvIsNumber(M->t[i].w, &dv)) {
          if (vt == V_INT) snprintf(val, sizeof(val), "%ld", (long)(dv < 0 ? dv - 0.5 : dv + 0.5));
          else {
            snprintf(val, sizeof(val), "%s", M->t[i].w);
            int nl = (int)strlen(val);
            while (nl > 0 && !(val[nl - 1] >= '0' && val[nl - 1] <= '9')) val[--nl] = 0;
          }
          break;
        }
      }
    }
    if (val[0] && !new_cmd) {
      CvIntent in = mem->pend;
      size_t l = strlen(in.cli);
      snprintf(in.cli + l, sizeof(in.cli) - l, " %s", val);
      *result = cvFinish(C, &in, out);
      return true;
    }
    // not a value: a new sentence
  }
  if (mem->state == CVS_FAILED || mem->state == CVS_NOREPLY) {
    bool noreply = mem->state == CVS_NOREPLY;
    bool short_msg = M->n <= 6;
    if (short_msg && cvHas(M, "later|in|after|at|until|till")) {   // "try again later", "in 2 hours", "at 9pm"
      long w = cvWhen(M, C->mod, false);
      if (w > 0 || cvHas(M, "later")) {
        *out = mem->last;
        out->retry = 1;
        out->later_kind = mem->last.kind;
        out->noreply = noreply ? 1 : 0;
        out->kind = CV_LATER;
        out->minutes = w > 0 ? (uint32_t)w : 30;
        mem->state = CVS_NONE;
        return true;
      }
    }
    if (short_msg && noreply && cvHas(M, "check|verify|readback")) {
      *out = mem->last;
      out->retry = 1;
      out->kind = CV_CLI;
      out->confirmed = 1;
      if (mem->last.kind == CV_CLI && strncmp(mem->last.cli, "set ", 4) == 0) {
        char key[40];
        int kl = 0;
        const char* p = mem->last.cli + 4;
        while (*p && *p != ' ' && kl < 39) key[kl++] = *p++;
        key[kl] = 0;
        snprintf(out->cli, sizeof(out->cli), "get %s", key);
      } else if (mem->last.kind == CV_SLEEP || mem->last.kind == CV_WAKE) {
        snprintf(out->cli, sizeof(out->cli), "get repeat");
      } else {
        cvSay(out, "I can't check that one, send it again to be sure");
      }
      mem->state = CVS_NONE;
      return true;
    }
    if (cvHas(M, "instead|try|rather|other|different")) {   // "try Koala instead"
      CvClaim cl[CV_REPS];
      int nc = cvClaims(M, C->nn, M->n, cl, CV_REPS);
      if (nc >= 1 && cl[0].name >= 0) {
        CvIntent in = mem->last;
        in.retry = 1;
        in.nrep = 1;
        in.rep[0] = (int16_t)cl[0].name;
        in.confirmed = 0;
        mem->state = CVS_NONE;
        *result = cvFinish(C, &in, out);   // a change to another repeater needs its own yes
        return true;
      }
    }
    if (short_msg && cvAllIn(M, CV_RETRYW) && cvHas(M, "yes|yep|yeah|yup|y|ok|okay|sure|go|proceed|again|retry|try|resend|ahead|aye|redo|send")) {
      *out = mem->last;
      out->retry = 1;
      out->live = 1;
      out->confirmed = 1;
      if (noreply && !cvHas(M, "resend|again|retry")) {   // a plain "yes" to "check, or send again?" means check
        if (out->kind == CV_CLI && strncmp(out->cli, "set ", 4) == 0) {
          char key[40];
          int kl = 0;
          const char* p = out->cli + 4;
          while (*p && *p != ' ' && kl < 39) key[kl++] = *p++;
          key[kl] = 0;
          snprintf(out->cli, sizeof(out->cli), "get %s", key);
        } else if (out->kind == CV_SLEEP || out->kind == CV_WAKE) {
          out->kind = CV_CLI;
          snprintf(out->cli, sizeof(out->cli), "get repeat");
        }
      }
      mem->state = CVS_NONE;
      return true;
    }
    if (M->n <= 4 && cvAllIn(M, CV_NO) && cvHas(M, "no|nope|nah|cancel|stop|abort|dont|never mind|nevermind|leave it|forget it|negative|n|skip")) {
      mem->state = CVS_NONE;
      cvSay(out, "OK, leaving it");
      return true;
    }
    mem->state = CVS_NONE;
  }
  return false;
}


// Sleep (repeat off) and wake (repeat on). Returns 1 = in is filled, -1 = *say is filled, 0 = not this.
static int cvSleepWake(CvCtx* C, CvMsg* M, CvIntent* in, bool imper, bool question, CvIntent* say) {
  int sl = cvPhrase(M, "sleep|nap|hibernate|snooze|rest|doze");
  int wk = cvPhrase(M, "wake|awaken|resume|revive|turn on|switch on|back on|bring back|turn back on");
  int rp = cvPhrase(M, "repeat|repeating|repeats");
  int onp = cvPhrase(M, "on|enable|enabled|start|resume|true");
  int offp = cvPhrase(M, "off|disable|disabled|stop|false");
  if (sl < 0 && wk < 0 && rp < 0) return 0;
  bool state_q = cvHas(M, "state|status|asleep|awake|sleeping") && !cvHas(M, "put|send|tell|let|make|set|turn|switch|go");
  if (state_q) return 0;
  if (question && !imper) return 0;
  int act = 0;   // 1 sleep (repeat off), 2 wake (repeat on)
  if (rp >= 0 && (onp >= 0 || offp >= 0)) {   // "repeat off" / "turn repeating off on Tuna": the first on / off word counts
    act = (offp >= 0 && (onp < 0 || offp < onp)) ? 1 : 2;
  } else if (sl >= 0 && wk < 0 && (onp >= 0 || offp >= 0) && !cvHas(M, "to sleep")) {   // "sleep on" = sleep, "sleep off" = wake
    act = (onp >= 0 && (offp < 0 || onp < offp)) ? 1 : 2;
  } else if (wk >= 0 && sl < 0) {
    act = 2;
  } else if (sl >= 0) {
    act = 1;
  }
  if (!act) return 0;
  if (rp >= 0) M->t[rp].used = 1;
  long w = 0;
  if (act == 1) w = cvWhen(M, C->mod, true);
  if (w < 0) { cvSay(say, "My clock isn't set, give me minutes instead (sleep 90 Tuna)"); return -1; }
  in->kind = (uint8_t)(act == 1 ? CV_SLEEP : CV_WAKE);
  in->minutes = (uint32_t)(w > 0 ? w : 0);
  in->live = 1;
  return 1;
}

struct CvAct { const char* ph; const char* cli; };
static const CvAct CV_ACTS[] = {
  {"erase log|clear log|delete log|wipe log|clear the log|erase the log|log erase", "log erase"},
  {"stop logging|log stop|end logging|disable logging|stop log", "log stop"},
  {"start logging|log start|begin logging|enable logging|start log", "log start"},
  {"clear stats|reset stats|clear statistics|reset statistics|zero stats|clear the stats|reset the stats", "clear stats"},
  {"factory reset|erase|wipe|format|reset to defaults|reset everything", "erase"},
  {"poweroff|power off|shut down|shutdown|switch off completely", "poweroff"},
  {"reboot|restart|power cycle|powercycle|bounce|reset", "reboot"},
  {"zero hop advert|zerohop advert|zero hop|zerohop|local advert|advert.zerohop", "advert.zerohop"},
  {"send advert|send an advert|advert|advertise|announce|flood advert|send a flood advert", "advert"},
  {"sync the clock|sync clock|clock sync|fix the clock|set the clock|update the clock|correct the clock|set clock|sync time|fix time|sync its clock", "clock sync"},
  {"start ota|ota|update firmware|firmware update|flash firmware|upgrade firmware|enter ota|ota mode|update the firmware", "start ota"},
  {"discover neighbours|discover neighbors|scan for neighbours|scan for neighbors|find neighbours|neighbour discovery|discover.neighbors|discover", "discover.neighbors"},
  {NULL, NULL}
};

// Actions that are one command. Returns 1 = in filled, -1 = say filled, 0 = not this.
static int cvActions(CvMsg* M, CvIntent* in, bool imper, bool question, CvIntent* say) {
  bool polite = cvHas(M, "can you|could you|would you|please|pls|will you");
  if ((!question || !M->q || polite) && !(M->q && !polite && !imper) && cvHas(M, "sync|synchronise|synchronize|fix|correct|update|reset|wrong|off") && cvHas(M, "clock|time")) {   // "fix tuna's clock", "its clock is wrong, sync it"
    if (cvHas(M, "sync|synchronise|synchronize|fix|correct|update|reset")) {
      in->kind = CV_CLI;
      snprintf(in->cli, sizeof(in->cli), "clock sync");
      return 1;
    }
  }
  for (int a = 0; CV_ACTS[a].ph; a++) {
    g_cv_exact = true;   // an action is only ever an exact word: one wrong letter must not reboot a repeater
    int pos = cvPhrase(M, CV_ACTS[a].ph);
    if (pos < 0) { g_cv_exact = false; continue; }
    g_cv_exact = false;
    if (question && !imper && !polite) continue;
    if (question && cvHas(M, "last|when|did|does|was|ever|often|how long|since") && !polite) continue;   // "when did it last reboot"
    if (!strcmp(CV_ACTS[a].cli, "advert") && cvHas(M, "interval|timer|every")) continue;   // a setting
    if (!strcmp(CV_ACTS[a].cli, "reboot") && cvHas(M, "stats|statistics|clock|time|radio")) continue;
    g_cv_exact = true;
    cvPhrase(M, CV_ACTS[a].ph, true);
    g_cv_exact = false;
    in->kind = CV_CLI;
    snprintf(in->cli, sizeof(in->cli), "%s", CV_ACTS[a].cli);
    return 1;
  }
  if (cvHas(M, "remove|forget|delete|drop") && cvHas(M, "neighbour|neighbor|neighbours|neighbors")) {
    for (int i = 0; i < M->n; i++) {
      if (M->t[i].used) continue;
      uint8_t b[3];
      size_t l = strlen(M->t[i].w);
      if (l >= 4 && l <= 12 && pollParseHex(M->t[i].w, b, 3) >= 2) {
        in->kind = CV_CLI;
        snprintf(in->cli, sizeof(in->cli), "neighbor.remove %s", M->t[i].w);
        return 1;
      }
    }
  }
  if (cvHas(M, "gps") && imper) {
    if (cvHas(M, "off|disable|stop")) { in->kind = CV_CLI; snprintf(in->cli, sizeof(in->cli), "gps off"); return 1; }
    if (cvHas(M, "on|enable|start")) { in->kind = CV_CLI; snprintf(in->cli, sizeof(in->cli), "gps on"); return 1; }
  }
  if (cvHas(M, "password") && !cvHas(M, "guest") && cvHas(M, "set|change|update|new|make")) {
    int to_i = -1;
    for (int i = 0; i < M->n; i++) if (!strcmp(M->t[i].w, "to") || !strcmp(M->t[i].w, "as") || !strcmp(M->t[i].w, "be")) to_i = i;
    if (to_i >= 0 && to_i + 1 < M->n) {
      in->kind = CV_CLI;
      snprintf(in->cli, sizeof(in->cli), "password %s", M->orig + M->t[to_i + 1].s);
      int l = (int)strlen(in->cli);
      while (l > 0 && (in->cli[l - 1] == ' ' || in->cli[l - 1] == '?' || in->cli[l - 1] == '.' || in->cli[l - 1] == '!')) in->cli[--l] = 0;
      return 1;
    }
    cvSay(say, "What should the new admin password be? (change password to <new>)");
    return -1;
  }
  return 0;
}

// Settings: a key (tx power, radio, name ...) with or without a value. Returns 1 = in filled (a set or a read), 2 = a value is needed
// (in.cli holds the command so far, mem->need_vt says what kind), 0 = no setting named.
static int cvSettings(CvCtx* C, CvMsg* M, CvIntent* in, bool imper, bool question, bool live) {
  bool set_verb = cvHas(M, "set|change|make|update|adjust|configure|modify|alter|switch|turn|rename|raise|lower|increase|decrease|reduce|boost|bump|put|call|enable|disable");
  int kbest = -1, kpos = -1;
  bool exact_pass = true;
  for (int pass = 0; pass < 2 && kbest < 0; pass++) {   // exact words first, then a typo
    exact_pass = pass == 0;
    g_cv_exact = exact_pass;
    for (int k = 0; CV_KEYS[k].ph; k++) {
      int pos = cvPhrase(M, CV_KEYS[k].ph);
      if (pos < 0) continue;
      if (kbest < 0 || pos < kpos) { kbest = k; kpos = pos; }
    }
  }
  g_cv_exact = false;
  if (kbest < 0) {   // no setting named, but a unit gives it away: "set tuna to 20 dbm", "make koala 915.8 mhz"
    for (int i = 0; i < M->n && kbest < 0; i++) {
      if (M->t[i].used) continue;
      const char* w = M->t[i].w;
      size_t l = strlen(w);
      bool dbm = !strcmp(w, "dbm") || (l > 3 && !strcmp(w + l - 3, "dbm"));
      bool mhz = !strcmp(w, "mhz") || (l > 3 && !strcmp(w + l - 3, "mhz"));
      if (!dbm && !mhz) continue;
      for (int k = 0; CV_KEYS[k].ph; k++) {
        if ((dbm && !strcmp(CV_KEYS[k].key, "tx")) || (mhz && !strcmp(CV_KEYS[k].key, "freq"))) { kbest = k; kpos = i; break; }
      }
    }
  }
  if (kbest < 0) return 0;
  const CvKey* K = &CV_KEYS[kbest];
  bool rename = cvHas(M, "rename");
  (void)rename;
  int vpos = -1;   // the value starts after "to" / "as" / "at" if there is one
  for (int i = kpos; i < M->n; i++) {
    if (!strcmp(M->t[i].w, "to") || !strcmp(M->t[i].w, "as") || !strcmp(M->t[i].w, "at") || !strcmp(M->t[i].w, "be") || !strcmp(M->t[i].w, "equals")) { vpos = i + 1; break; }
  }
  g_cv_exact = exact_pass;
  cvPhrase(M, K->ph, true);
  g_cv_exact = false;
  char val[CV_CLI_LEN + 1];
  val[0] = 0;
  bool have_val = false;
  int from = vpos >= 0 ? vpos : kpos + 1;
  double dv = 0;
  switch (K->vt) {
    case V_TEXT:
      if (vpos >= 0 && vpos < M->n) {
        snprintf(val, sizeof(val), "%s", M->orig + M->t[vpos].s);
        int l = (int)strlen(val);
        while (l > 0 && (val[l - 1] == ' ' || val[l - 1] == '?' || val[l - 1] == '"' || val[l - 1] == '\'')) val[--l] = 0;
        if (val[0] == '"' || val[0] == '\'') memmove(val, val + 1, strlen(val));
        have_val = val[0] != 0;
      }
      break;
    case V_ONOFF:
      for (int i = 0; i < M->n && !have_val; i++) {
        if (M->t[i].used) continue;
        const char* w = M->t[i].w;
        if (!strcmp(w, "on") || !strcmp(w, "enable") || !strcmp(w, "enabled") || !strcmp(w, "true")) { snprintf(val, sizeof(val), "on"); have_val = true; }
        else if (!strcmp(w, "off") || !strcmp(w, "disable") || !strcmp(w, "disabled") || !strcmp(w, "false")) { snprintf(val, sizeof(val), "off"); have_val = true; }
      }
      break;
    case V_WORD: {
      static const char* const w[] = {"off", "minimal", "moderate", "strict"};
      for (int i = 0; i < 4 && !have_val; i++) if (cvHas(M, w[i])) { snprintf(val, sizeof(val), "%s", w[i]); have_val = true; }
      break;
    }
    case V_RADIO: {
      int got = 0;
      for (int i = from; i < M->n && got < 4; i++) {
        if (M->t[i].used) continue;
        if (cvIsNumber(M->t[i].w, &dv)) {
          if (got) strncat(val, ",", sizeof(val) - strlen(val) - 1);
          char num[CV_TOK_LEN + 4];
          snprintf(num, sizeof(num), "%s", M->t[i].w);
          int nl = (int)strlen(num);
          while (nl > 0 && !(num[nl - 1] >= '0' && num[nl - 1] <= '9')) num[--nl] = 0;
          strncat(val, num, sizeof(val) - strlen(val) - 1);
          got++;
        }
      }
      have_val = got == 4;
      if (!have_val) val[0] = 0;
      break;
    }
    case V_NUM: case V_INT:
      for (int step = 0; step < M->n && !have_val; step++) {   // the number after the setting, else one before it ("make koala 915.8 mhz")
        int i = from + step;
        if (i >= M->n) i -= M->n;
        if (M->t[i].used) continue;
        if (cvIsNumber(M->t[i].w, &dv)) {
          if (K->vt == V_INT) snprintf(val, sizeof(val), "%ld", (long)(dv < 0 ? dv - 0.5 : dv + 0.5));
          else {
            snprintf(val, sizeof(val), "%s", M->t[i].w);
            int nl = (int)strlen(val);
            while (nl > 0 && !(val[nl - 1] >= '0' && val[nl - 1] <= '9')) val[--nl] = 0;
          }
          have_val = true;
        }
      }
      break;
    default: break;
  }
  bool wants_set = false;
  if (K->vt != V_NONE) {
    if (have_val && (set_verb || !question)) wants_set = true;
    if (!have_val && set_verb && !question) wants_set = true;
    if (imper && have_val) wants_set = true;
  }
  if (wants_set) {
    in->kind = CV_CLI;
    in->live = 1;
    in->topic = K->topic;
    if (K->nogs) snprintf(in->cli, sizeof(in->cli), "%s", K->key);
    else snprintf(in->cli, sizeof(in->cli), "set %s", K->key);
    if (!have_val) {
      C->mem->need_vt = K->vt;
      return 2;
    }
    size_t l = strlen(in->cli);
    snprintf(in->cli + l, sizeof(in->cli) - l, " %s", val);
    return 1;
  }
  in->kind = CV_READ;
  in->topic = (uint8_t)(K->topic == CT_NONE ? (int)CT_GET : (int)K->topic);
  if (K->topic == CT_GET || K->topic == CT_RADIO || K->topic == CT_NAME) {
    if (K->nogs) snprintf(in->cli, sizeof(in->cli), "%s", K->key);
    else snprintf(in->cli, sizeof(in->cli), "get %s", K->key);
  }
  in->live = live;
  return 1;
}

// a read of something a repeater reports. Returns 1 when in is filled.
static int cvTopics(CvMsg* M, CvIntent* in, bool live, bool all_words, int nrep_named, bool bare_name, bool allow_status) {
  int best = -1, bpos = -1;
  for (int pass = 0; pass < 2 && best < 0; pass++) {   // exact words first, then a typo
    g_cv_exact = pass == 0;
    for (int t = 0; CV_TOPICS[t].ph; t++) {
      if (CV_TOPICS[t].topic == CT_STATUS) continue;
      int pos = cvPhrase(M, CV_TOPICS[t].ph);
      if (pos >= 0 && (best < 0 || pos < bpos)) { best = t; bpos = pos; }
    }
  }
  g_cv_exact = false;
  bool alive_q = cvHas(M, "alive|online|offline|dead|down|working|responding|reachable|responsive");
  bool status_q = allow_status && (cvHas(M, "how|hows") || cvHas(M, "status|stats|statistics|doing|health|healthy|okay|alright|all good|fine|going|summary|overview|report"));
  if (best < 0 && !status_q && !alive_q && !bare_name) return 0;
  in->kind = CV_READ;
  in->all = all_words;
  in->live = live;
  if (best >= 0) {
    in->topic = CV_TOPICS[best].topic;
    if (in->topic == CT_SNR) {   // snr / signal: with a neighbour id it is a neighbour question
      for (int i = 0; i < M->n; i++) {
        if (M->t[i].used) continue;
        uint8_t b[3];
        size_t l = strlen(M->t[i].w);
        if ((l == 4 || l == 6 || l == 2) && pollParseHex(M->t[i].w, b, 3) >= 1) {
          in->idlen = (uint8_t)(l / 2);
          memcpy(in->id, b, in->idlen);
          M->t[i].used = 1;
          break;
        }
      }
      if (in->idlen == 0) in->topic = CT_STATUS;   // no id: the repeater's own signal is in its status
    }
  } else {
    in->topic = CT_STATUS;
    if (alive_q) in->live = 1;
  }
  (void)nrep_named;
  return 1;
}

static bool cvFresh(CvCtx* C, CvMsg* M, CvIntent* out) {
  CvMem* mem = C->mem;
  int nn = C->nn;
  // help and "more"
  if (cvHas(M, "help|commands|what can you do|how do i use you")) {
    cvSay(out, "Ask about a repeater: battery, temp, tx, neighbours, version, uptime... say 'now' for live. I can set things, sleep/wake, reboot (I ask yes first). !<cli> <name> sends a raw CLI command. !more <name> for the rest of a long reply");
    return true;
  }
  // names are not looked for after "to" in a text setting (rename Tuna to Tuna Hut)
  int limit = M->n;
  {
    int to_i = -1;
    for (int i = 0; i < M->n; i++) if (!strcmp(M->t[i].w, "to") || !strcmp(M->t[i].w, "as")) { to_i = i; break; }
    if (to_i > 0 && cvHas(M, "name|rename|callsign|password|owner|info|information") && cvHas(M, "set|change|rename|make|update|call|new|modify|alter")) limit = to_i;
  }
  CvClaim cl[CV_REPS + 1];
  int nc = cvClaims(M, nn, limit, cl, CV_REPS);
  CvIntent in;
  memset(&in, 0, sizeof(in));
  bool ambiguous = false;
  int amb_i = -1;
  for (int c = 0; c < nc; c++) {
    for (int j = 0; j < cl[c].ntok; j++) M->t[cl[c].pos + j].used = 1;
    if (cl[c].name >= 0) {
      bool dup = false;
      for (int k = 0; k < in.nrep; k++) if (in.rep[k] == cl[c].name) dup = true;
      if (!dup && in.nrep < CV_REPS) in.rep[in.nrep++] = (int16_t)cl[c].name;
    } else if (!ambiguous) {
      ambiguous = true;
      amb_i = c;
    }
  }
  if (M->n <= 5 && cvAllIn(M, "more|show|next|continue|rest|please|else|the|anything|go|on|keep|going|of|it") && cvHas(M, "more|next|continue|rest|else|anything|keep|going")) {
    out->kind = CV_MORE;   // "more", "more tuna", "show the rest"
    if (in.nrep >= 1) { out->nrep = 1; out->rep[0] = in.rep[0]; }
    else if (mem->last.nrep >= 1) { out->nrep = 1; out->rep[0] = mem->last.rep[0]; }
    return true;
  }
  bool all_words = cvHas(M, "all|every|everyone|everything|everybody|whole network|network|each");
  bool live = cvHas(M, CV_LIVE_WORDS);
  const char* first = cvFirstWord(M);
  bool imper = first && cvWordIn(first, CV_IMPER);
  if (first && (!strcmp(first, "get") || !strcmp(first, "tell") || !strcmp(first, "send") || !strcmp(first, "let") || !strcmp(first, "call")))
    imper = cvHas(M, "advert|sleep|wake|reboot|restart|clock|firmware|ota|rename|set|change");   // "get me Tuna's battery" is a question
  bool question = M->q || (first && !imper && cvHas(M, CV_QWORDS));

  CvIntent say;
  memset(&say, 0, sizeof(say));
  int r;
  int stage = 0;   // which detector made `in`
  if ((r = cvSleepWake(C, M, &in, imper, question, &say)) != 0) {
    if (r < 0) { *out = say; return true; }
    stage = 1;
  } else if ((r = cvActions(M, &in, imper, question, &say)) != 0) {
    if (r < 0) { *out = say; return true; }
    stage = 2;
  } else if ((r = cvSettings(C, M, &in, imper, question, live)) != 0) {
    stage = (r == 2) ? 4 : 3;
  } else if (cvTopics(M, &in, live, all_words, nc, M->n <= 3 && in.nrep > 0 && mem->last.kind != CV_READ && cvAllIn(M, CV_BARE_OK),
                      !(mem->last.kind == CV_READ && cvHas(M, "how about|what about|and what about|and how about")))) {
    stage = 5;
    int cmp = 0;
    if (in.nrep >= 2) cmp = cvHas(M, "than|vs|versus|compared|compare|or|lower|higher|more|less|better|worse|difference") ? 1 : 0;
    in.compare = (uint8_t)cmp;
  }

  if (stage == 0) {
    // follow-ups from memory
    if (mem->last.kind != CV_NONE) {
      if (live && M->n <= 7 && in.nrep == 0 && !ambiguous && !imper) {   // "what about now?", "check again"
        CvIntent r2 = mem->last;
        r2.live = 1;
        r2.retry = 0;
        r2.confirmed = 0;
        if (r2.kind == CV_READ) { *out = r2; mem->last = r2; return true; }
        if (r2.kind == CV_CLI && rcClassify(r2.cli) == RC_READ) { r2.confirmed = 1; *out = r2; return true; }
        cvSay(out, "That was a change, so I won't repeat it on 'now'. Tell me what to do");
        return true;
      }
      if (in.nrep > 0 && M->n <= 6 && mem->last.kind == CV_READ && !imper) {   // "what about Koala?", "and Koala?"
        CvIntent r2 = mem->last;
        r2.nrep = in.nrep;
        for (int i = 0; i < CV_REPS; i++) r2.rep[i] = in.rep[i];
        r2.live = (uint8_t)live;
        r2.retry = 0;
        *out = r2;
        mem->last = r2;
        return true;
      }
    }
    if (in.nrep > 0 && !ambiguous && !question && cvHas(M, "turn off|switch off|shut off|power down")) {
      cvSay(out, "Asleep (repeat off) or powered off? Say 'sleep %s' or 'power off %s'", C->names[in.rep[0]], C->names[in.rep[0]]);
      return true;
    }
    if (ambiguous) {
      mem->pend = in;
      mem->pend.kind = CV_READ;
      mem->pend.topic = CT_STATUS;
      mem->state = CVS_AMBIG;
      mem->state_at = C->now;
      mem->ncand = cl[amb_i].cand_n;
      for (int a = 0; a < mem->ncand; a++) mem->cand[a] = cl[amb_i].cand[a];
      cvAskWhich(C, out);
      return true;
    }
    return false;
  }

  // use the repeater(s) talked about before when the sentence names none
  if (in.nrep == 0 && !ambiguous) {
    if (all_words && in.kind == CV_READ) {
      in.all = 1;
    } else if (mem->last.nrep > 0) {
      in.nrep = mem->last.nrep;
      for (int i = 0; i < CV_REPS; i++) in.rep[i] = mem->last.rep[i];
    }
  }
  if (ambiguous) {
    mem->pend = in;
    mem->state = CVS_AMBIG;
    mem->state_at = C->now;
    mem->ncand = cl[amb_i].cand_n;
    for (int a = 0; a < mem->ncand; a++) mem->cand[a] = cl[amb_i].cand[a];
    cvAskWhich(C, out);
    return true;
  }
  if (stage == 4) {   // a value is needed: ask, and remember the command so far
    if (in.nrep == 0) { cvSay(out, "Which repeater?"); return true; }
    mem->pend = in;
    mem->state = CVS_NEEDVAL;
    mem->state_at = C->now;
    static const char* const what[] = {"a value", "a number", "a whole number", "on or off", "the text", "freq, bw, sf, cr (4 numbers)", "off, minimal, moderate or strict", "a value"};
    const char* kind = what[mem->need_vt < 8 ? mem->need_vt : 0];
    int k = in.rep[0];
    cvSay(out, "What should it be set to on %s? Send %s", (k >= 0 && k < nn) ? C->names[k] : "it", kind);
    return true;
  }
  if (in.nrep == 0 && !in.all) {
    if (in.kind == CV_READ) return false;   // no repeater named: the ledger bot (lowest battery, list ...) may know
    mem->pend = in;
    mem->state = CVS_AMBIG;   // the answer must name it
    mem->state_at = C->now;
    mem->ncand = 0;
    cvSay(out, "Which repeater?");
    return true;
  }
  in.live = (uint8_t)(in.live | live);
  return cvFinish(C, &in, out);
}

// Reads one sentence. Returns false when it is not for the conversation bot (the host then lets the ledger bot try it).
static bool cvHear(uint16_t who, const char* text, const char* const* names, const uint8_t* flags, int nn, uint32_t now_s, int mod_now, CvIntent* out) {
  memset(out, 0, sizeof(CvIntent));
  CvMsg* M = &g_cv_msg;
  cvTokenize(text, M);
  if (M->n == 0) return false;
  if (nn > CV_NAMES_MAX) nn = CV_NAMES_MAX;
  CvCtx C;
  C.mem = cvPerson(who, now_s, true);
  C.names = names;
  C.flags = flags;
  C.nn = nn;
  C.now = now_s;
  C.mod = mod_now;
  cvPrepNames(names, nn);
  if (cvHas(M, "sleep cycle")) return false;   // "sleep cycle off Tuna" belongs to the trailbot repeaters, not here
  bool result = false;
  if (cvPending(&C, M, text, out, &result)) return result;
  for (int i = 0; i < M->n; i++) M->t[i].used = 0;
  return cvFresh(&C, M, out);
}

// A change typed in the raw form ("!set tx 20 Tuna"): the same confirmation as a sentence. in must have kind CV_CLI, one repeater
// and the command in cli.
static bool cvInject(uint16_t who, const CvIntent* in, const char* const* names, const uint8_t* flags, int nn, uint32_t now_s, CvIntent* out) {
  CvCtx C;
  C.mem = cvPerson(who, now_s, true);
  C.names = names;
  C.flags = flags;
  C.nn = nn;
  C.now = now_s;
  C.mod = -1;
  CvIntent tmp = *in;
  return cvFinish(&C, &tmp, out);
}
