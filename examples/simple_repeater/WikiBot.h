#pragma once
// ---------------------------------------------------------------------------------------------------------------
// WikiBot.h - Wikipedia lookups for the hike bot (the logic only: no WiFi, no Arduino, testable on a PC).
//
// The hike bot answers from its own data first. Only when it has nothing for a general question ("where is Spain?",
// "who is Seneca?", "what is a black hole?") and the repeater has an internet connection, the question goes to Wikipedia:
//
//   wkTerm        question -> search term ("what is a black hole?" -> "black hole"). 0 = not a factual question.
//   wkQType       what kind of fact was asked (who, when, how tall ...)
//   wkBestFirst   moves the sentence that answers it to the front (false = no sentence does)
//   wkParse       the MediaWiki API answer -> article title and the plain text of its introduction
//   wkTake        the first sentence(s) that fit, ending with " (Wiki)"; the rest is kept for "!more"
//
// The network side (WikiNet.h) only fetches the JSON text. Wikipedia text is CC BY-SA, so every reply ends with "(Wiki)".
// ---------------------------------------------------------------------------------------------------------------
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include "PsBuf.h"

#define WK_TERM_MAX    80
#define WK_TITLE_MAX   80
#define WK_TEXT_MAX    8000    // the whole introduction
#define WK_CHOICES     5
#define WK_TAG         " (Wiki)"

enum { WK_NOTFOUND = 0, WK_OK = 1, WK_DISAMBIG = 2, WK_BAD = 3 };

static inline char wkLc(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }
static inline bool wkIsAlnum(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || ((unsigned char)c >= 0x80); }

// ---------------------------------------------------------------------------------------------------------------
// question -> search term

static inline bool wkStartsWord(const char* s, const char* pre) {   // s starts with pre, and pre ends at a word edge
  size_t n = strlen(pre);
  if (strncmp(s, pre, n) != 0) return false;
  return s[n] == 0 || s[n] == ' ' || pre[n - 1] == ' ';
}

static inline bool wkWordIn(const char* s, const char* w) {   // whole word w in s (both lower case)
  size_t n = strlen(w);
  for (const char* p = s; (p = strstr(p, w)) != NULL; p++) {
    bool l = (p == s) || !wkIsAlnum(p[-1]);
    bool r = !wkIsAlnum(p[n]);
    if (l && r) return true;
  }
  return false;
}

// Returns 1 and the term when the text is a general factual question, 0 when it is not (small talk, a question about the bot
// or the person, a sentence that is not a question).
static inline int wkTerm(const char* q, char* term, int cap) {
  char s[200];
  int n = 0;
  bool sp = true;
  for (const char* p = q; *p && n < (int)sizeof(s) - 1; p++) {
    char c = wkLc(*p);
    if (c == '\'' || c == '\xE2') {   // apostrophes vanish ("what's" -> "whats"); a UTF-8 typographic one is E2 80 99
      if (c == '\xE2' && (unsigned char)p[1] == 0x80 && ((unsigned char)p[2] == 0x99 || (unsigned char)p[2] == 0x98)) { p += 2; continue; }
      if (c == '\'') continue;
    }
    if (c == '?' || c == '!' || c == ',' || c == ';' || c == ':' || c == '"' || c == '(' || c == ')' || c == '\t' || c == '\n' || c == '\r') c = ' ';
    if (c == ' ') {
      if (!sp) s[n++] = ' ';
      sp = true;
      continue;
    }
    s[n++] = c;
    sp = false;
  }
  while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '.')) n--;
  s[n] = 0;
  if (n < 5) return 0;

  const char* p = s;
  static const char* const fill[] = {
    "hey ", "hi ", "hello ", "ok ", "okay ", "so ", "um ", "umm ", "please ", "pls ", "quick question ", "bot ", "trailbot ",
    "can you tell me ", "could you tell me ", "can you explain ", "could you explain ", "can you tell us ", "do you know ",
    "i wonder ", "i was wondering ", "id like to know ", "i want to know ", "just wondering ", "random question ", "also ",
    "and ", "but ", "then ", NULL
  };
  for (bool again = true; again;) {
    again = false;
    for (int i = 0; fill[i]; i++) {
      size_t fl = strlen(fill[i]);
      if (strncmp(p, fill[i], fl) == 0) { p += fl; again = true; }
    }
  }
  // patterns: the text after the prefix is the term
  static const char* const pre[] = {
    "what do you know about ", "what can you tell me about ", "tell me more about ", "tell me about ", "info on ", "info about ",
    "information on ", "information about ", "facts about ", "give me facts about ", "explain ", "define ", "definition of ",
    "meaning of ", "whats the meaning of ", "what is the meaning of ", "history of ", "whats the history of ",
    "where is ", "where are ", "wheres ", "where was ", "where can i find ",
    "who is ", "who was ", "who were ", "whos ", "who are ", "who invented ", "who discovered ", "who wrote ", "who painted ",
    "what is ", "what are ", "what was ", "what were ", "whats ", "what does ", "what do ",
    "when was ", "when did ", "when is ", "when were ", "when do ",
    "how tall is ", "how tall are ", "how big is ", "how big are ", "how old is ", "how old are ", "how long is ", "how long are ",
    "how deep is ", "how high is ", "how wide is ", "how far is ", "how hot is ", "how cold is ", "how heavy is ", "how fast is ",
    "how does ", "how do ", "how is ", "how are ",
    "why is ", "why are ", "why do ", "why does ", "why did ", "which country is ", "what country is ", "what year was ", "what year did ",
    NULL
  };
  const char* t = NULL;
  int pi = -1;
  for (int i = 0; pre[i]; i++) {
    if (strncmp(p, pre[i], strlen(pre[i])) == 0) { t = p + strlen(pre[i]); pi = i; break; }
  }
  if (t == NULL) return 0;
  char w[200];
  snprintf(w, sizeof(w), "%s", t);
  int wl = (int)strlen(w);

  // trailing words that are not part of the subject
  static const char* const tail[] = {
    " please", " pls", " thanks", " thank you", " for me", " mean", " means", " work", " works", " located", " exactly", " anyway",
    " built", " born", " founded", " invented", " discovered", " made", " written", " created", " established", " died", " formed", NULL
  };
  for (bool again = true; again;) {
    again = false;
    for (int i = 0; tail[i]; i++) {
      int tl = (int)strlen(tail[i]);
      if (wl > tl && strcmp(&w[wl - tl], tail[i]) == 0) { wl -= tl; w[wl] = 0; again = true; }
    }
  }
  // leading articles
  const char* a = w;
  for (bool again = true; again;) {
    again = false;
    if (strncmp(a, "a ", 2) == 0) { a += 2; again = true; }
    else if (strncmp(a, "an ", 3) == 0) { a += 3; again = true; }
    else if (strncmp(a, "the ", 4) == 0) { a += 4; again = true; }
    else if (strncmp(a, "some ", 5) == 0) { a += 5; again = true; }
  }
  if (strncmp(a, "capital of ", 11) == 0 && a[11]) a += 11;   // the country's article names its capital in the introduction
  if (strncmp(a, "population of ", 14) == 0 && a[14]) a += 14;
  (void)pi;
  // questions about the bot, the person or the moment are not for Wikipedia
  static const char* const self[] = {
    "you", "your", "yours", "yourself", "i", "me", "my", "mine", "we", "us", "our", "ours", "myself", "u", "ur",
    "it", "that", "this", "there", "here", "going", "happening", "wrong", "next", "today", "tonight", "tomorrow", "now",
    "time", "date", "weather", "temperature", "forecast", "word", "point", "difference", "best", "worst", "good", "bad", "else",
    "on", "up", "out", "off", "around", NULL
  };
  {
    char one[WK_TERM_MAX + 2];
    int words = 0;
    const char* c = a;
    bool all_self = true;
    while (*c) {
      int k = 0;
      while (c[k] && c[k] != ' ' && k < (int)sizeof(one) - 1) { one[k] = c[k]; k++; }
      one[k] = 0;
      words++;
      bool is_self = false;
      for (int i = 0; self[i]; i++) {
        if (strcmp(one, self[i]) == 0) { is_self = true; break; }
      }
      // a pronoun anywhere makes it personal ("what is your name", "who are you", "where is my car")
      static const char* const personal[] = {"you", "your", "yours", "yourself", "i", "me", "my", "mine", "we", "our", "myself", "u", "ur", NULL};
      for (int i = 0; personal[i]; i++) {
        if (strcmp(one, personal[i]) == 0) return 0;
      }
      if (!is_self) all_self = false;
      c += k;
      while (*c == ' ') c++;
    }
    if (all_self || words == 0 || words > 10) return 0;
  }
  int tl = (int)strlen(a);
  if (tl < 3 || tl > WK_TERM_MAX) return 0;
  if (tl >= cap) return 0;
  memcpy(term, a, (size_t)tl + 1);
  return 1;
}

// ---------------------------------------------------------------------------------------------------------------
// the API answer. The request (WikiNet.h) is
//   /w/api.php?action=query&format=json&formatversion=2&redirects=1&generator=search&gsrsearch=<term>&gsrlimit=1
//     &prop=extracts&exintro=1&explaintext=1&(no length limit: the whole introduction)
// and gives {"query":{"pages":[{"pageid":1,"title":"Spain","index":1,"extract":"Spain is a country ..."}]}}

// decode the JSON string that starts just after an opening quote. Returns the bytes written (out is NUL terminated); *end is the
// closing quote's position (NULL if the text ended first).
static inline int wkJsonString(const char* p, char* out, int cap, const char** end) {
  int n = 0;
  *end = NULL;
  while (*p) {
    if (*p == '"') { *end = p; break; }
    if (*p == '\\') {
      p++;
      char c = *p;
      if (c == 0) break;
      uint32_t cp = 0;
      bool uni = false;
      switch (c) {
        case 'n': case 'r': case 't': c = ' '; break;
        case 'b': case 'f': c = ' '; break;
        case 'u': {
          int v = 0, k = 0;
          while (k < 4 && p[1 + k]) {
            char h = p[1 + k];
            int d = (h >= '0' && h <= '9') ? h - '0' : (h >= 'a' && h <= 'f') ? h - 'a' + 10 : (h >= 'A' && h <= 'F') ? h - 'A' + 10 : -1;
            if (d < 0) break;
            v = v * 16 + d;
            k++;
          }
          if (k < 4) { p++; continue; }
          p += 4;
          cp = (uint32_t)v;
          if (cp >= 0xD800 && cp <= 0xDBFF && p[1] == '\\' && p[2] == 'u') {   // a surrogate pair
            int lo = 0, j = 0;
            while (j < 4 && p[3 + j]) {
              char h = p[3 + j];
              int d = (h >= '0' && h <= '9') ? h - '0' : (h >= 'a' && h <= 'f') ? h - 'a' + 10 : (h >= 'A' && h <= 'F') ? h - 'A' + 10 : -1;
              if (d < 0) break;
              lo = lo * 16 + d;
              j++;
            }
            if (j == 4 && lo >= 0xDC00 && lo <= 0xDFFF) {
              cp = 0x10000 + ((cp - 0xD800) << 10) + (uint32_t)(lo - 0xDC00);
              p += 6;
            }
          }
          uni = true;
          break;
        }
        default: break;   // \" \\ \/ stay as the character
      }
      if (uni) {
        if (cp < 0x80) { if (n < cap - 1) out[n++] = (char)cp; }
        else if (cp < 0x800) { if (n < cap - 2) { out[n++] = (char)(0xC0 | (cp >> 6)); out[n++] = (char)(0x80 | (cp & 0x3F)); } }
        else if (cp < 0x10000) { if (n < cap - 3) { out[n++] = (char)(0xE0 | (cp >> 12)); out[n++] = (char)(0x80 | ((cp >> 6) & 0x3F)); out[n++] = (char)(0x80 | (cp & 0x3F)); } }
        else { if (n < cap - 4) { out[n++] = (char)(0xF0 | (cp >> 18)); out[n++] = (char)(0x80 | ((cp >> 12) & 0x3F)); out[n++] = (char)(0x80 | ((cp >> 6) & 0x3F)); out[n++] = (char)(0x80 | (cp & 0x3F)); } }
      } else if (n < cap - 1) {
        out[n++] = c;
      }
      p++;
      continue;
    }
    if (n < cap - 1) out[n++] = *p;
    p++;
  }
  out[n] = 0;
  return n;
}

static inline const char* wkFindKey(const char* json, const char* key) {   // the text after  "key":"  (a string value), or NULL
  char pat[32];
  snprintf(pat, sizeof(pat), "\"%s\":\"", key);
  const char* p = strstr(json, pat);
  return p ? p + strlen(pat) : NULL;
}

static inline bool wkHasStem(const char* s, const char* stem) {   // a word that starts with stem
  for (const char* p = s; (p = strstr(p, stem)) != NULL; p++) if (p == s || !wkIsAlnum(p[-1])) return true;
  return false;
}

// the title must share a word with what was asked: the search engine always returns something
static inline bool wkTitleMatches(const char* term, const char* title) {
  char t[WK_TERM_MAX + 2], ti[WK_TITLE_MAX + 2];
  int n = 0;
  for (const char* p = term; *p && n < WK_TERM_MAX; p++) t[n++] = wkLc(*p);
  t[n] = 0;
  n = 0;
  for (const char* p = title; *p && n < WK_TITLE_MAX; p++) ti[n++] = wkLc(*p);
  ti[n] = 0;
  const char* c = t;
  while (*c) {
    char w[40];
    int k = 0;
    while (c[k] && c[k] != ' ' && k < 39) { w[k] = c[k]; k++; }
    w[k] = 0;
    c += k;
    while (*c == ' ') c++;
    if (k < 3) continue;
    static const char* const skip[] = {"the", "and", "for", "from", "with", "that", "this", "are", "was", "has", "did", "does", "how", "who", "what", "when", "where", "why", NULL};
    bool sk = false;
    for (int i = 0; skip[i]; i++) if (strcmp(w, skip[i]) == 0) sk = true;
    if (sk) continue;
    if (wkWordIn(ti, w)) return true;
    if (k >= 5) {   // a plural or a typo: the first 4 letters of a longer word
      char st[5];
      memcpy(st, w, 4);
      st[4] = 0;
      if (wkHasStem(ti, st)) return true;
    }
  }
  return false;
}

// Fills title and text (the introduction, whitespace tidied, long bracketed asides removed). Returns WK_*.
static inline int wkParse(const char* json, const char* term, char* title, int tcap, char* text, int xcap,
                          bool keep_asides = false, bool exact = false) {
  title[0] = 0;
  text[0] = 0;
  if (json == NULL || strstr(json, "\"pages\"") == NULL) return WK_NOTFOUND;
  const char* tp = wkFindKey(json, "title");
  const char* xp = wkFindKey(json, "extract");
  if (tp == NULL || xp == NULL) return WK_NOTFOUND;
  const char* e;
  wkJsonString(tp, title, tcap, &e);
  static char* raw = NULL;
  if (!raw) raw = (char*)psBuf(WK_TEXT_MAX + 1500);
  if (!raw) return WK_BAD;
  wkJsonString(xp, raw, WK_TEXT_MAX + 1500, &e);
  if (e == NULL && strlen(raw) < 20) return WK_BAD;   // cut off mid-string
  if (raw[0] == 0) return WK_NOTFOUND;
  if (!exact && !wkTitleMatches(term, title)) return WK_NOTFOUND;
  // a disambiguation page: "Seneca may refer to:" / "... most commonly refers to"
  {
    char lo[200];
    int n = 0;
    for (const char* p = raw; *p && n < 190; p++) lo[n++] = wkLc(*p);
    lo[n] = 0;
    if (strstr(lo, "may refer to") || strstr(lo, "may also refer to") || strstr(lo, "commonly refers to") || strstr(lo, "can refer to") ||
        strstr(lo, "usually refers to") || strstr(lo, "disambiguation")) return WK_DISAMBIG;
  }
  // tidy: single spaces, remove bracketed asides of 10 or more characters ("(Latin: ...; c. 4 BC - AD 65)") and empty ones
  int n = 0, depth = 0, start = 0;
  bool sp = true;
  for (const char* p = raw; *p && n < xcap - 1; p++) {
    char c = *p;
    if (c == '(' ) {
      if (depth == 0) start = n;
      depth++;
      // text inside is copied for now; removed again at the closing bracket when long
    }
    if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    if (c == ' ') {
      if (sp) continue;
      sp = true;
    } else {
      sp = false;
    }
    text[n++] = c;
    if (c == ')' && depth > 0) {
      depth--;
      if (depth == 0 && n - start >= 10 && !keep_asides) {   // drop it, and the space before it
        n = start;
        while (n > 0 && text[n - 1] == ' ') n--;
        sp = false;
      }
    }
  }
  if (depth > 0) n = start;   // an unclosed bracket
  while (n > 0 && text[n - 1] == ' ') n--;
  text[n] = 0;
  // (the space that was before a removed aside is now missing before the next word: add it back where a letter follows a letter)
  if (n == 0) return WK_NOTFOUND;
  return WK_OK;
}

// ---------------------------------------------------------------------------------------------------------------
// shaping. text is the introduction. From position *pos the whole sentences that fit in 'budget' bytes (with the tag) are copied to
// out, and *pos moves on. At least one sentence is taken: when the first is longer than the budget it is cut at a word with "...".
// Returns the length of out, 0 when nothing is left.
static inline bool wkSentenceEnd(const char* t, int i, int len) {   // a '.' '!' '?' that ends a sentence
  char c = t[i];
  if (c != '.' && c != '!' && c != '?') return false;
  if (i + 1 < len && t[i + 1] != ' ') return false;            // "3.5", "e.g.x"
  if (c == '.') {
    int k = i - 1;
    int wl = 0;
    while (k >= 0 && t[k] != ' ') { k--; wl++; }
    if (wl <= 2 && i > 0 && ((t[i - 1] >= 'A' && t[i - 1] <= 'Z') || wl == 1)) return false;   // "J. Smith", "St."
    char w[8];
    if (wl < 7) {
      for (int j = 0; j < wl; j++) w[j] = wkLc(t[k + 1 + j]);
      w[wl] = 0;
      static const char* const abbr[] = {"mr.", "mrs.", "ms.", "dr.", "st.", "mt.", "no.", "vs.", "etc.", "c.", "ca.", "jr.", "sr.", "prof.", "gen.", "col.", "lt.", "sgt.", "fig.", "approx.", "inc.", "ltd.", "co.", "b.c.", "a.d.", "bc.", "ad.", NULL};
      for (int a = 0; abbr[a]; a++) {
        if (strcmp(w, abbr[a]) == 0) return false;
      }
    }
  }
  return true;
}

static inline int wkTake(const char* text, int* pos, int budget, char* out, int ocap) {
  int len = (int)strlen(text);
  int p = *pos;
  while (p < len && text[p] == ' ') p++;
  if (p >= len) { out[0] = 0; return 0; }
  int tagl = (int)strlen(WK_TAG);
  int room = budget - tagl;
  if (room < 20) room = 20;
  if (room >= ocap - tagl) room = ocap - tagl - 1;
  int taken = 0;       // bytes of whole sentences accepted
  int i = p;
  int last_end = -1;
  while (i < len) {
    if (wkSentenceEnd(text, i, len)) {
      int end = i + 1;
      if (end - p <= room) last_end = end; else break;
    }
    i++;
    if (i - p > room + 60) break;
  }
  if (i >= len && last_end < 0 && len - p <= room) last_end = len;   // text ends without a full stop
  if (last_end > 0) {
    taken = last_end - p;
    memcpy(out, text + p, (size_t)taken);
    out[taken] = 0;
    *pos = last_end;
  } else {   // the first sentence is longer than the budget: cut it at a word
    int cut = room - 3;
    if (cut > len - p) cut = len - p;
    while (cut > 10 && text[p + cut] != ' ') cut--;
    while (cut > 1 && ((unsigned char)text[p + cut] & 0xC0) == 0x80) cut--;
    memcpy(out, text + p, (size_t)cut);
    out[cut] = 0;
    strcat(out, "...");
    taken = cut + 3;
    *pos = p + cut;
  }
  strcat(out, WK_TAG);
  return (int)strlen(out);
}

// ---------------------------------------------------------------------------------------------------------------
// answering the question that was asked
enum { WQ_GENERAL = 0, WQ_MAKER, WQ_WHEN, WQ_HEIGHT, WQ_LENGTH, WQ_POP, WQ_WHERE, WQ_CAPITAL };

static inline bool wkAnyIn(const char* lower, const char* list) {   // any ';' separated substring
  char w[32];
  while (*list) {
    int n = 0;
    while (*list && *list != ';') { if (n < 31) w[n++] = *list; list++; }
    if (*list) list++;
    w[n] = 0;
    if (n && strstr(lower, w)) return true;
  }
  return false;
}

static inline int wkQType(const char* question) {
  char q[200];
  int n = 0;
  for (const char* p = question; *p && n < 199; p++) q[n++] = wkLc(*p);
  q[n] = 0;
  if (wkAnyIn(q, "who invented;who discovered;who wrote;who painted;who built;who designed;who created;who made;who founded")) return WQ_MAKER;
  if (wkAnyIn(q, "when was;when did;when is;when were;what year;how old")) return WQ_WHEN;
  if (wkAnyIn(q, "how tall;how high;height of;elevation")) return WQ_HEIGHT;
  if (wkAnyIn(q, "how long is;how long are;length of")) return WQ_LENGTH;
  if (wkAnyIn(q, "population;how many people")) return WQ_POP;
  if (wkAnyIn(q, "capital of")) return WQ_CAPITAL;
  if (wkAnyIn(q, "where is;where are;where was;wheres")) return WQ_WHERE;
  return WQ_GENERAL;
}

static inline bool wkHasMeasure(const char* s) {   // a number followed closely by a length unit
  for (const char* p = s; *p; p++) {
    if (*p < '0' || *p > '9') continue;
    const char* q = p + 1;
    while ((*q >= '0' && *q <= '9') || *q == ',' || *q == '.') q++;
    while (*q == ' ' || (unsigned char)*q >= 0x80) q++;
    if (strncmp(q, "m ", 2) == 0 || strncmp(q, "m)", 2) == 0 || strncmp(q, "m,", 2) == 0 || strncmp(q, "m.", 2) == 0 ||
        strncmp(q, "km", 2) == 0 || strncmp(q, "metre", 5) == 0 || strncmp(q, "meter", 5) == 0 || strncmp(q, "ft", 2) == 0 ||
        strncmp(q, "feet", 4) == 0 || strncmp(q, "mi", 2) == 0 || strncmp(q, "kilomet", 7) == 0) return true;
  }
  return false;
}
static inline bool wkHasDigits(const char* s, int want) {
  int run = 0;
  for (; *s; s++) {
    if (*s >= '0' && *s <= '9') { if (++run >= want) return true; }
    else run = 0;
  }
  return false;
}

static inline int wkScore(const char* lo, int type, const char* question) {
  switch (type) {
    case WQ_MAKER: {
      int sc = 0;
      if (wkAnyIn(lo, "invent;discover;written;wrote;paint;design;built;creat;develop;patent;found;credited")) sc += 2;
      if (strstr(lo, " by ") || strstr(lo, "credited")) sc += 2;
      return sc >= 4 ? sc : 0;
    }
    case WQ_WHEN: {
      if (!wkHasDigits(lo, 3)) return 0;
      char q[200];
      int n = 0;
      for (const char* p = question; *p && n < 199; p++) q[n++] = wkLc(*p);
      q[n] = 0;
      static const char* const ev[][2] = {{"born", "born;("}, {"die", "died;death;\xE2\x80\x93"}, {"built", "built;complet;construct;opened"},
                                          {"found", "found;establish"}, {"invent", "invent;patent"}, {"discover", "discover"}};
      for (int i = 0; i < 6; i++) if (strstr(q, ev[i][0])) return wkAnyIn(lo, ev[i][1]) ? 4 : 0;
      return wkAnyIn(lo, "born;died;built;complet;opened;found;establish;invent;discover;first;released;began") ? 3 : 0;
    }
    case WQ_HEIGHT: return wkHasMeasure(lo) && wkAnyIn(lo, "tall;height;elevation;high;summit;peak;above sea") ? 4 : 0;
    case WQ_LENGTH: return wkHasMeasure(lo) && wkAnyIn(lo, "long;length;stretch;runs;flows") ? 4 : 0;
    case WQ_POP: return wkHasDigits(lo, 1) && wkAnyIn(lo, "population;inhabitants;residents;million people;home to") ? 4 : 0;
    case WQ_CAPITAL: return strstr(lo, "capital") ? 4 : 0;
    case WQ_WHERE: return wkAnyIn(lo, "located;situated; is in ; in the ;lies ; is a ") ? (wkAnyIn(lo, "located;situated;lies ") ? 4 : 3) : 0;
  }
  return 0;
}

// Reorders text so the best answering sentence comes first. false = no sentence answers a specific question.
static inline bool wkBestFirst(char* text, int type, const char* question) {
  if (type == WQ_GENERAL) return true;
  int len = (int)strlen(text), a = 0, best = 0, ba = 0, bb = 0;
  for (int i = 0; i < len; i++) {
    if (!wkSentenceEnd(text, i, len) && i != len - 1) continue;
    char lo[600];
    int n = 0;
    for (int k = a; k <= i && n < 599; k++) lo[n++] = wkLc(text[k]);
    lo[n] = 0;
    int sc = wkScore(lo, type, question);
    if (sc > best) { best = sc; ba = a; bb = i + 1; }
    a = i + 1;
    while (a < len && text[a] == ' ') a++;
    i = a - 1;
  }
  if (best == 0) return false;
  if (ba > 0) {   // rotate [0, bb) so the chosen sentence leads
    static char* tmp = NULL;
    if (!tmp) tmp = (char*)psBuf(WK_TEXT_MAX + 2);
    if (!tmp) return true;   // no room to reorder: the article is sent from its start
    int sl = bb - ba, head = ba;
    while (head > 0 && text[head - 1] == ' ') head--;
    int n = 0;
    memcpy(tmp, text + ba, (size_t)sl); n = sl;
    tmp[n++] = ' ';
    memcpy(tmp + n, text, (size_t)head); n += head;
    snprintf(tmp + n, WK_TEXT_MAX + 2 - n, "%s", text + bb);
    snprintf(text, len + 2 > WK_TEXT_MAX ? WK_TEXT_MAX : len + 2, "%s", tmp);
  }
  return true;
}

// the titles of a search answer, for "which one do you mean?". Returns how many (up to WK_CHOICES).
static inline int wkTitles(const char* json, const char* term, char titles[][WK_TITLE_MAX + 1]) {
  int n = 0;
  const char* p = json;
  while (n < WK_CHOICES && p && (p = strstr(p, "\"title\":\"")) != NULL) {
    p += 9;
    const char* e;
    char t[WK_TITLE_MAX + 1];
    wkJsonString(p, t, sizeof(t), &e);
    if (!e) break;
    p = e;
    char a[WK_TITLE_MAX + 1], b[WK_TERM_MAX + 1];
    int i;
    for (i = 0; t[i]; i++) a[i] = wkLc(t[i]);
    a[i] = 0;
    for (i = 0; term[i] && i < WK_TERM_MAX; i++) b[i] = wkLc(term[i]);
    b[i] = 0;
    if (strcmp(a, b) == 0 || strstr(a, "disambiguation")) continue;
    memcpy(titles[n++], t, sizeof(t));
  }
  return n;
}
