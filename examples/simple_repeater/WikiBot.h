#pragma once
// ---------------------------------------------------------------------------------------------------------------
// WikiBot.h - Wikipedia lookups for the hike bot (the logic only: no WiFi, no Arduino, testable on a PC).
//
// The hike bot answers from its own data first. Only when it has nothing for a general question ("where is Spain?",
// "who is Seneca?", "what is a black hole?") and the repeater has an internet connection, the question goes to Wikipedia:
//
//   wkTerm        question -> search term ("what is a black hole?" -> "black hole"). 0 = not a factual question.
//   wkBlocked     adult / unsuitable subjects: asked about or found in the article -> the normal hike bot reply is used
//   wkParse       the MediaWiki API answer -> article title and the plain text of its introduction
//   wkTake        the first sentence(s) that fit, ending with " (Wiki)"; the rest is kept for "!more"
//
// The network side (WikiNet.h) only fetches the JSON text. Wikipedia text is CC BY-SA, so every reply ends with "(Wiki)".
// ---------------------------------------------------------------------------------------------------------------
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>

#define WK_TERM_MAX    80
#define WK_TITLE_MAX   80
#define WK_TEXT_MAX    900     // introduction text kept (about 7 channel messages)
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
// the filter: adult and unsuitable subjects (a trail channel). The list is whole words, or word starts for the stems.
static inline bool wkHasStem(const char* s, const char* stem) {   // a word that starts with stem
  for (const char* p = s; (p = strstr(p, stem)) != NULL; p++) {
    if (p == s || !wkIsAlnum(p[-1])) return true;
  }
  return false;
}

static inline bool wkUnsuitableText(const char* lower) {
  static const char* const words[] = {"sex", "sexy", "anal", "oral", "gore", "nude", "nudes", "naked", "rape", "rapes", "raped", "incest", "porn", "xxx", "cum", "semen", "fetish", "kink", "orgy", "milf", "dildo", "boob", "boobs", "tits", "cock", "dick", "pussy", "slut", "whore", "hooker", "rapist", "suicide", "suicidal", NULL};
  static const char* const stems[] = {"pornogra", "erotic", "masturbat", "orgasm", "genital", "penis", "vagina", "vulva", "prostitut", "paedophil", "pedophil", "bestial", "necrophil", "hentai", "bdsm", "sadomasoch", "sexual", "sexuality", "strip club", "stripper", "self-harm", "self harm", "child abuse", "child sex", "snuff", "decapitat", "beheading", "dismember", NULL};
  for (int i = 0; words[i]; i++) {
    if (wkWordIn(lower, words[i])) return true;
  }
  for (int i = 0; stems[i]; i++) {
    if (wkHasStem(lower, stems[i])) return true;
  }
  return false;
}

// term and the start of the text are both checked
static inline bool wkBlocked(const char* term, const char* text) {
  char b[480];
  int n = 0;
  for (const char* p = term; *p && n < 120; p++) b[n++] = wkLc(*p);
  b[n++] = ' ';
  for (const char* p = text; p && *p && n < (int)sizeof(b) - 1; p++) b[n++] = wkLc(*p);
  b[n] = 0;
  return wkUnsuitableText(b);
}

// ---------------------------------------------------------------------------------------------------------------
// the API answer. The request (WikiNet.h) is
//   /w/api.php?action=query&format=json&formatversion=2&redirects=1&generator=search&gsrsearch=<term>&gsrlimit=1
//     &prop=extracts&exintro=1&explaintext=1&exsentences=6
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
static inline int wkParse(const char* json, const char* term, char* title, int tcap, char* text, int xcap) {
  title[0] = 0;
  text[0] = 0;
  if (json == NULL || strstr(json, "\"pages\"") == NULL) return WK_NOTFOUND;
  const char* tp = wkFindKey(json, "title");
  const char* xp = wkFindKey(json, "extract");
  if (tp == NULL || xp == NULL) return WK_NOTFOUND;
  const char* e;
  wkJsonString(tp, title, tcap, &e);
  static char raw[WK_TEXT_MAX * 2 + 16];
  wkJsonString(xp, raw, sizeof(raw), &e);
  if (e == NULL && strlen(raw) < 20) return WK_BAD;   // cut off mid-string
  if (raw[0] == 0) return WK_NOTFOUND;
  if (!wkTitleMatches(term, title)) return WK_NOTFOUND;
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
      if (depth == 0 && n - start >= 10) {   // drop it, and the space before it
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
