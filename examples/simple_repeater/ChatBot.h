#pragma once
/*
 * ELIZA-style chat engine for the bot channel (item 33). Pure functions: no mesh, radio or Arduino calls, so it can
 * be tested on a PC (tools/chatbot_test.cpp). HikeBot.h calls chatbotReply() for a '!' message it can not answer from the trail or hike knowledge.
 *
 * What it does, in order:
 *   1. cleans the message (lowercase, no punctuation, contractions expanded, a few slang words fixed)
 *   2. first looks at short replies to what the bot just said ("yes", "lol", "why", "good": CHAT_CTX in chatrules.h), then
 *      scores every rule: priority first, then how specific the matched phrase is and how many of its keys matched
 *   3. cuts out what the person said after the keyword, swaps I/you, my/your, am/are
 *   4. picks the next reply template of that rule (so it does not repeat), and fills in the blanks
 *   5. remembers one line per person (50 people) to bring up later, notices repeated messages, and remembers what kind of
 *      thing it said last (a question, a tip, a joke ...) in the shared person record (BotContext.h, in PSRAM)
 *
 * Jokes: "tell me a joke" always gets one (about the topic if the message has one). Ordinary chat on a topic that has jokes
 * (hills, creeks, rain, food ...) gets one now and then, 1 time in 10, in g_chat_joke for the caller to send after the reply.
 * Never after safety, emergency, toilet, joke or goodbye replies.
 * Safety rules (emergencies, being lost, snakes, low water ...) have the top priorities, so they win over chat.
 * A reply never starts with '!' or '*', so another bot repeater on the channel can not mistake it for a request.
 * Almost no RAM of its own: per-person memory is the shared CtxPerson record; the rules live in flash.
 */

#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "chatrules.h"
#include "BotContext.h"

#ifndef BOT_MSG_MAX
  #define BOT_MSG_MAX 150      // total message length including "<node name>: "
#endif

#define CHAT_TEXT_MAX  168     // longest cleaned message kept (characters)
#define CHAT_CAP_MAX   44      // longest piece of the person's words that is repeated back
#define CHAT_NAME_MAX  18      // longest sender name used in a reply (bytes)
#define CHAT_REPEAT_SECS 300   // "you already said that" only if the same message comes again within 5 minutes
#define CHAT_REPEAT_TICKS 3    // with no clock: only if at most two other messages came in between
#define CHAT_WORK_MAX  (CHAT_TEXT_MAX + 16)

static uint8_t g_chat_cyc[CHAT_RULE_COUNT];   // which reply of each rule is next (255 = not used yet)
static uint8_t g_chat_ctx_cyc[CHAT_CTX_COUNT];  // the same for the short-reply table
static uint8_t g_chat_back_cyc = 255;          // "going back to the ..." replies
static bool g_chat_avoidq = false;             // the bot's last reply was a question: prefer a reply that is not
static char g_cf_h[CTX_FACT_LEN + 4], g_cf_l[CTX_FACT_LEN + 4], g_cf_d[CTX_FACT_LEN + 12], g_cf_p[CTX_FACT_LEN + 4];   // #h #l #d #p
static char g_cf_t[28];                        // #t: a label for the topic they were on
static CtxPerson* g_chat_last_p = NULL;        // who chatbotReply last answered (so the caller can tell whether it ran this turn)
static uint8_t g_chat_fb, g_chat_fbq, g_chat_mem_cyc, g_chat_rep_cyc, g_chat_empty_cyc;
static bool g_chat_ready = false;
static uint16_t g_chat_tick = 0;
static uint8_t g_chat_jcyc[CHAT_JOKE_TOPIC_COUNT];   // which joke of each topic is next (255 = not used yet)
static char g_chat_joke[BOT_MSG_MAX + 1];            // a joke to send after the reply ("" = none): set by chatbotReply, read by the caller

// ---------------------------------------------------------------------------------------------------------------
// cleaning

struct ChatSubst { const char* from; const char* to; };
static const ChatSubst CHAT_SUBSTS[] = {
  {"im", "i am"}, {"ive", "i have"}, {"youre", "you are"}, {"youve", "you have"}, {"youll", "you will"},
  {"youd", "you would"}, {"dont", "do not"}, {"doesnt", "does not"}, {"didnt", "did not"}, {"cant", "cannot"},
  {"wont", "will not"}, {"isnt", "is not"}, {"arent", "are not"}, {"wasnt", "was not"}, {"havent", "have not"},
  {"hasnt", "has not"}, {"couldnt", "could not"}, {"shouldnt", "should not"}, {"wouldnt", "would not"},
  {"thats", "that is"}, {"whats", "what is"}, {"hows", "how is"}, {"theres", "there is"}, {"wanna", "want to"},
  {"gonna", "going to"}, {"gotta", "have to"}, {"mum", "mother"}, {"mom", "mother"}, {"dad", "father"},
  {"mates", "friends"}, {"mate", "friend"}, {"ur", "your"}, {"u", "you"}, {"r", "are"}, {"pls", "please"},
  {"plz", "please"}, {"thx", "thanks"}, {"yeh", "yes"}, {"yea", "yes"}, {"ya", "yes"}, {"nup", "no"},
  {"gday", "hello"},
  {"tierd", "tired"}, {"tird", "tired"}, {"exausted", "exhausted"}, {"exhuasted", "exhausted"}, {"knackerd", "knackered"},
  {"excitd", "excited"}, {"exited", "excited"}, {"frustated", "frustrated"}, {"awsome", "awesome"}, {"recomend", "recommend"},
  {"hikeing", "hiking"}, {"moutain", "mountain"}, {"montain", "mountain"}, {"beutiful", "beautiful"}, {"wether", "weather"},
  // text speak
  {"idk", "i do not know"}, {"imo", "i think"}, {"tbh", "honestly"}, {"btw", "by the way"}, {"rn", "right now"}, {"ppl", "people"},
  {"cos", "because"}, {"coz", "because"}, {"bc", "because"}, {"cuz", "because"}, {"k", "ok"}, {"kk", "ok"}, {"ty", "thanks"},
  {"thnx", "thanks"}, {"thanx", "thanks"}, {"tks", "thanks"}, {"np", "no problem"}, {"nvm", "never mind"}, {"gr8", "great"},
  {"gud", "good"}, {"wat", "what"}, {"wut", "what"}, {"hiya", "hello"}, {"heya", "hello"}, {"sup", "what is up"},
  {"wassup", "what is up"}, {"whatsup", "what is up"}, {"thru", "through"}, {"tho", "though"}, {"omg", "oh my god"},
  {"hbu", "how about you"},
  {"wbu", "what about you"}, {"gn", "goodnight"}, {"gm", "good morning"}, {"ily", "i love you"},
  // Australian slang
  {"arvo", "afternoon"}, {"brekkie", "breakfast"}, {"brekky", "breakfast"}, {"smoko", "break"}, {"servo", "petrol station"},
  {"sunnies", "sunglasses"}, {"cuppa", "coffee"},
  {"esky", "cooler"}, {"bushies", "bushwalkers"},
  // common typos
  {"definately", "definitely"}, {"definatly", "definitely"}, {"probly", "probably"}, {"tommorow", "tomorrow"},
  {"tomorow", "tomorrow"}, {"becuase", "because"}, {"becasue", "because"}, {"thankyou", "thank you"}, {"recieve", "receive"},
  {"wierd", "weird"}, {"freind", "friend"}, {"alot", "a lot"}, {"abit", "a bit"}, {"intresting", "interesting"},
  {"intersting", "interesting"}, {"hungery", "hungry"}, {"thirsy", "thirsty"}, {"wich", "which"},
  {"waterfal", "waterfall"}, {"wallabee", "wallaby"}, {"kangeroo", "kangaroo"}, {"cofee", "coffee"}, {"cofffee", "coffee"},
};
#define CHAT_SUBST_COUNT ((int)(sizeof(CHAT_SUBSTS) / sizeof(CHAT_SUBSTS[0])))

static bool chatWordIs(const char* w, int len, const char* lit) {
  return (int)strlen(lit) == len && memcmp(w, lit, len) == 0;
}

// lowercase words separated by single spaces, apostrophes and other punctuation removed, contractions expanded
static void chatNorm(const char* in, char* out, int outsz) {
  static char tmp[CHAT_WORK_MAX];
  int n = 0;
  bool space = false;
  for (const unsigned char* p = (const unsigned char*)in; *p && n < (int)sizeof(tmp) - 2; p++) {
    unsigned char c = *p;
    if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
      if (space && n > 0) tmp[n++] = ' ';
      space = false;
      tmp[n++] = (char)c;
    } else if (c == '\'' || c >= 0x80) {
      // dropped, joins the letters on either side
    } else {
      space = true;
    }
  }
  tmp[n] = 0;
  int o = 0;
  const char* p = tmp;
  while (*p && o < outsz - 1) {
    const char* e = strchr(p, ' ');
    int len = e ? (int)(e - p) : (int)strlen(p);
    const char* rep = NULL;
    for (int i = 0; i < CHAT_SUBST_COUNT; i++) {
      if (chatWordIs(p, len, CHAT_SUBSTS[i].from)) { rep = CHAT_SUBSTS[i].to; break; }
    }
    if (o > 0 && o < outsz - 1) out[o++] = ' ';
    const char* src = rep ? rep : p;
    int sl = rep ? (int)strlen(rep) : len;
    for (int i = 0; i < sl && o < outsz - 1; i++) out[o++] = src[i];
    p = e ? e + 1 : p + len;
  }
  out[o] = 0;
}

static uint16_t chatHash(const char* s, int len) {   // 16 bit FNV-1a
  uint32_t h = 2166136261UL;
  for (int i = 0; i < len; i++) {
    h ^= (uint8_t)s[i];
    h *= 16777619UL;
  }
  uint16_t r = (uint16_t)(h ^ (h >> 16));
  return r ? r : 1;
}

// ---------------------------------------------------------------------------------------------------------------
// swapping I / you

static bool chatIsVerbAfterYou(const char* w, int len) {
  static const char* const v[] = {"are", "were", "have", "will", "can", "cannot", "do", "did", "would", "should", "could", "may",
                                  "must", "had", "was", "shall", "like", "love", "want", "need", "know", "think", "feel", "see"};
  for (unsigned i = 0; i < sizeof(v) / sizeof(v[0]); i++) {
    if (chatWordIs(w, len, v[i])) return true;
  }
  return false;
}

static void chatPut(char* out, int outsz, int* o, const char* s, int len) {
  if (*o > 0 && *o < outsz - 1) out[(*o)++] = ' ';
  for (int i = 0; i < len && *o < outsz - 1; i++) out[(*o)++] = s[i];
  out[*o] = 0;
}

static void chatReflect(const char* in, char* out, int outsz) {
  out[0] = 0;
  int o = 0;
  const char* prev = "";
  int prev_len = 0;
  const char* p = in;
  while (*p) {
    const char* e = strchr(p, ' ');
    int len = e ? (int)(e - p) : (int)strlen(p);
    const char* next = e ? e + 1 : "";
    const char* ne = strchr(next, ' ');
    int next_len = *next ? (ne ? (int)(ne - next) : (int)strlen(next)) : 0;

    const char* r = NULL;
    if (chatWordIs(p, len, "i") || chatWordIs(p, len, "me")) r = "you";
    else if (chatWordIs(p, len, "my")) r = "your";
    else if (chatWordIs(p, len, "mine")) r = "yours";
    else if (chatWordIs(p, len, "myself")) r = "yourself";
    else if (chatWordIs(p, len, "am")) r = "are";
    else if (chatWordIs(p, len, "was") && chatWordIs(prev, prev_len, "i")) r = "were";
    else if (chatWordIs(p, len, "are") && chatWordIs(prev, prev_len, "you")) r = "am";
    else if (chatWordIs(p, len, "were") && chatWordIs(prev, prev_len, "you")) r = "was";
    else if (chatWordIs(p, len, "you")) r = chatIsVerbAfterYou(next, next_len) ? "I" : "me";
    else if (chatWordIs(p, len, "your")) r = "my";
    else if (chatWordIs(p, len, "yours")) r = "mine";
    else if (chatWordIs(p, len, "yourself")) r = "myself";
    if (r) chatPut(out, outsz, &o, r, (int)strlen(r));
    else chatPut(out, outsz, &o, p, len);

    prev = p;
    prev_len = len;
    p = e ? e + 1 : p + len;
  }
}

// ---------------------------------------------------------------------------------------------------------------
// matching

// does the key (len bytes) occur as whole words in 'padded' (" words ")? Returns the position just after it, or NULL.
static const char* chatFindKey(const char* padded, const char* k, int len) {
  char pk[48];
  if (len <= 0 || len > 44) return NULL;
  pk[0] = ' ';
  memcpy(&pk[1], k, len);
  pk[len + 1] = ' ';
  pk[len + 2] = 0;
  const char* f = strstr(padded, pk);
  return f ? f + len + 2 : NULL;   // after the space that ends the key
}

// Looks at every ';' separated key of a rule. Returns the position just after the FIRST key that occurs (the start of
// what follows it) and that key's text in 'matched'; NULL = no key occurs. *hits counts the keys that occur and *maxw is the
// word count of the longest one, so a rule that matches a whole phrase scores higher than one that matches a single word.
// A single word also matches its plural or singular ("knee" / "knees").
static const char* chatMatchRule(const char* padded, const char* keys, char* matched, int msz, int* hits, int* maxw) {
  const char* first = NULL;
  *hits = 0;
  *maxw = 0;
  const char* k = keys;
  while (*k) {
    const char* e = strchr(k, ';');
    int len = e ? (int)(e - k) : (int)strlen(k);
    if (len > 0 && len < 40) {
      const char* f = chatFindKey(padded, k, len);
      bool single = memchr(k, ' ', len) == NULL;
      if (!f && single && len >= 3) {
        if (k[len - 1] == 's') {
          if (len >= 5) f = chatFindKey(padded, k, len - 1);
        } else {
          char t[44];
          memcpy(t, k, len);
          t[len] = 's';
          f = chatFindKey(padded, t, len + 1);
        }
      }
      if (f) {
        (*hits)++;
        int w = 1;
        for (int i = 0; i < len; i++) if (k[i] == ' ') w++;
        if (w > *maxw) *maxw = w;
        if (!first) {
          first = f;
          int mlen = len < msz - 1 ? len : msz - 1;
          memcpy(matched, k, mlen);
          matched[mlen] = 0;
        }
      }
    }
    k = e ? e + 1 : k + len;
  }
  return first;
}

static const char* chatMatchKeys(const char* padded, const char* keys, char* matched, int msz) {
  int h, w;
  return chatMatchRule(padded, keys, matched, msz, &h, &w);
}

// what the person said after the keyword, up to a joining word, at most CHAT_CAP_MAX characters
static void chatCapture(const char* after, char* cap, int csz) {
  static const char* const cuts[] = {"but", "because", "so", "then", "though", "although", "however"};
  int o = 0;
  cap[0] = 0;
  const char* p = after;
  while (*p) {
    const char* e = strchr(p, ' ');
    int len = e ? (int)(e - p) : (int)strlen(p);
    if (len == 0) break;
    bool cut = false;
    for (unsigned i = 0; i < sizeof(cuts) / sizeof(cuts[0]); i++) {
      if (chatWordIs(p, len, cuts[i])) cut = true;
    }
    if (cut && o > 0) break;
    if (cut) { p = e ? e + 1 : p + len; continue; }
    if (o + (o ? 1 : 0) + len > CHAT_CAP_MAX || o + (o ? 1 : 0) + len > csz - 1) break;
    if (o) cap[o++] = ' ';
    memcpy(&cap[o], p, len);
    o += len;
    cap[o] = 0;
    p = e ? e + 1 : p + len;
  }
  // a trailing space from the padded input is already skipped (len == 0 above)
  while (o > 0 && cap[o - 1] == ' ') cap[--o] = 0;
}

// ---------------------------------------------------------------------------------------------------------------
// templates

static int chatCountSegs(const char* s) {
  int n = 1;
  for (; *s; s++) if (*s == '|') n++;
  return n;
}

static void chatSeg(const char* s, int idx, const char** start, int* len) {
  const char* p = s;
  while (idx > 0) {
    const char* e = strchr(p, '|');
    if (!e) break;
    p = e + 1;
    idx--;
  }
  const char* e = strchr(p, '|');
  *start = p;
  *len = e ? (int)(e - p) : (int)strlen(p);
}

static bool chatNeeds(const char* t, int len, char c) {
  return memchr(t, c, len) != NULL;
}

// "be hiking today", "have been", "going to" ... : a template marked with ^ before the % only suits a plain verb
static bool chatPlainVerb(const char* cap) {
  static const char* const bad[] = {"be", "been", "being", "am", "is", "are", "was", "were", "have", "has", "had", "will", "would",
                                    "going", "not", "never", "to", "do", "did", "does", "can", "cannot", "could", "should", "may",
                                    "might", "must", "just", "really", "still", "also", "always"};
  const char* e = strchr(cap, ' ');
  int len = e ? (int)(e - cap) : (int)strlen(cap);
  for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
    if (chatWordIs(cap, len, bad[i])) return false;
  }
  return true;
}

// fill in % & $ @ #x . returns false if a piece is needed but empty (or a ^% piece does not suit what was said).
static bool chatExpand(const char* t, int len, const char* name, const char* cap, const char* amp, const char* mem, char* out, int osz) {
  int o = 0;
  for (int i = 0; i < len && o < osz - 1; i++) {
    char c = t[i];
    const char* ins = NULL;
    if (c == '^') {
      if (i + 1 < len && t[i + 1] == '%' && cap[0] && !chatPlainVerb(cap)) return false;
      continue;   // never printed
    }
    if (c == '#' && i + 1 < len) {   // what the bot knows about this person: #h health, #l a liking, #d a pet, #p where they live, #t last topic
      char w = t[++i];
      ins = w == 'h' ? g_cf_h : w == 'l' ? g_cf_l : w == 'd' ? g_cf_d : w == 'p' ? g_cf_p : w == 't' ? g_cf_t : "";
    } else if (c == '%') ins = cap;
    else if (c == '&') ins = amp;
    else if (c == '$') ins = mem;
    else if (c == '@') ins = name;
    if (ins) {
      if (!ins[0]) return false;
      for (; *ins && o < osz - 1; ins++) out[o++] = *ins;
    } else {
      out[o++] = c;
    }
  }
  out[o] = 0;
  return true;
}

// the next usable template of a list. 'cyc' is the position to start from; it is advanced. 255 = start at 'seed'.
// When the bot's last reply was a question (g_chat_avoidq) a template that ends in a question is skipped if another one fits,
// so it does not fire question after question.
static bool chatPick(const char* list, uint8_t* cyc, uint32_t seed, const char* name, const char* cap, const char* amp,
                     const char* mem, char* out, int osz) {
  int n = chatCountSegs(list);
  int start = (*cyc == 255) ? (int)(seed % (uint32_t)n) : (int)(*cyc % n);
  for (int pass = 0; pass < (g_chat_avoidq ? 2 : 1); pass++) {
    for (int i = 0; i < n; i++) {
      int idx = (start + i) % n;
      const char* t;
      int len;
      chatSeg(list, idx, &t, &len);
      if (chatExpand(t, len, name, cap, amp, mem, out, osz)) {
        if (pass == 0 && g_chat_avoidq) {
          int ol = (int)strlen(out);
          while (ol > 0 && out[ol - 1] == ' ') ol--;
          if (ol > 0 && out[ol - 1] == '?') continue;
        }
        *cyc = (uint8_t)((idx + 1) % n);
        return true;
      }
    }
  }
  return false;
}

// ---------------------------------------------------------------------------------------------------------------
// what the bot knows about the person, and what it said last

static inline char chatLow(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

// old topics are not brought up again
#define CHAT_TOPIC_S 600
static inline bool chatRecent(uint32_t ts, uint16_t tick, uint32_t now_utc) {
  if (now_utc != 0 && ts != 0) return now_utc >= ts && now_utc - ts <= CHAT_TOPIC_S;
  return (uint16_t)(g_chat_tick - tick) <= 6;
}

// what kind of thing is this reply? Looks at the last sentence of it.
static int chatKindOfText(const char* s) {
  int n = (int)strlen(s);
  while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\n')) n--;
  if (n == 0) return LK_NONE;
  if (s[n - 1] != '?') return LK_STMT;
  int st = 0;
  for (int i = n - 2; i >= 0; i--) {
    if (s[i] == '.' || s[i] == '!' || s[i] == '?') { st = i + 1; break; }
  }
  while (st < n && s[st] == ' ') st++;
  char low[100];
  int l = 0;
  for (int i = st; i < n && l < (int)sizeof(low) - 1; i++) low[l++] = chatLow(s[i]);
  low[l] = 0;
  static const char* const how[] = {"how are you", "how is it going", "how are things", "how have you been", "how is your day", "how was your day",
                                    "how was the day", "how are you going", "how you going", "how is your week", "how are you finding",
                                    "how are you feeling", "how is it going", "hows it going", "how's it going", "how's your day", "how's the day"};
  for (unsigned i = 0; i < sizeof(how) / sizeof(how[0]); i++) if (strstr(low, how[i])) return LK_HOWARE;
  static const char* const aux[] = {"do ", "did ", "does ", "is ", "are ", "was ", "were ", "will ", "would ", "can ", "could ", "should ",
                                    "want ", "have ", "has ", "had ", "any ", "got ", "been ", "shall ", "am ", "isn't ", "aren't ", "ever "};
  for (unsigned i = 0; i < sizeof(aux) / sizeof(aux[0]); i++) if (strncmp(low, aux[i], strlen(aux[i])) == 0) return LK_QYN;
  return LK_QOPEN;
}

// remember what the bot just said to this person (chatbotReply does it for its own replies; HikeBot calls this for the others)
static void chatNoteText(CtxPerson* p, const char* text, uint32_t now_utc, int force_kind = LK_NONE) {
  if (!p) return;
  int k = force_kind ? force_kind : chatKindOfText(text);
  p->last_kind = (uint8_t)k;
  p->kind_ts = now_utc;
  p->kind_tick = g_chat_tick;
}

// is this a question? (a '?' or it starts with a question word)
static bool chatIsQuestion(const char* raw, const char* norm) {
  if (strchr(raw, '?')) return true;
  static const char* const w[] = {"who", "what", "when", "where", "why", "how", "which", "can", "could", "do", "does", "is", "are",
                                  "will", "would", "should", "did", "have", "has"};
  const char* e = strchr(norm, ' ');
  int len = e ? (int)(e - norm) : (int)strlen(norm);
  for (unsigned i = 0; i < sizeof(w) / sizeof(w[0]); i++) if (chatWordIs(norm, len, w[i])) return true;
  return false;
}

// the short reply, with leading and trailing filler words taken off ("oh yeah mate" -> "yeah"). 'core' gets the rest.
static bool chatCore(const char* norm, char* core, int cap) {
  static const char* const lead[] = {"oh", "ah", "um", "umm", "well", "so", "ok so", "yeah but", "hey"};
  static const char* const trail[] = {"mate", "man", "thanks", "though", "really", "actually", "honestly", "eh", "hey", "friend", "bot", "buddy",
                                      "thank you", "please", "at all", "i guess", "i think", "to be honest", "too", "as well"};
  char t[CHAT_WORK_MAX];
  snprintf(t, sizeof(t), "%s", norm);
  int words = 1;
  for (const char* q = t; *q; q++) if (*q == ' ') words++;
  if (words > 7) return false;
  for (bool again = true; again;) {
    again = false;
    for (unsigned i = 0; i < sizeof(lead) / sizeof(lead[0]); i++) {
      int l = (int)strlen(lead[i]);
      if (strncmp(t, lead[i], l) == 0 && t[l] == ' ') { memmove(t, t + l + 1, strlen(t + l + 1) + 1); again = true; }
    }
    for (unsigned i = 0; i < sizeof(trail) / sizeof(trail[0]); i++) {
      int l = (int)strlen(trail[i]), n = (int)strlen(t);
      if (n > l + 1 && strcmp(t + n - l, trail[i]) == 0 && t[n - l - 1] == ' ') { t[n - l - 1] = 0; again = true; }
    }
  }
  if (!t[0]) return false;
  snprintf(core, cap, "%s", t);
  return true;
}

// the short-reply table: -1 = nothing fits
static int chatCtxFind(const char* norm, const CtxPerson* p, uint32_t now_utc) {
  static char core[CHAT_WORK_MAX];
  if (!chatCore(norm, core, sizeof(core))) return -1;
  bool fresh = ctxKindFresh(p, now_utc, g_chat_tick);
  for (int i = 0; i < CHAT_CTX_COUNT; i++) {
    uint16_t m = CHAT_CTX[i].kinds;
    if (m != 0 && !(fresh && (m & (1u << p->last_kind)))) continue;
    if (ctxIs(core, CHAT_CTX[i].keys)) return i;
  }
  return -1;
}

static void chatFillFacts(const CtxPerson* p) {
  ctxFactPhrase(p, 'h', g_cf_h, sizeof(g_cf_h));
  ctxFactPhrase(p, 'l', g_cf_l, sizeof(g_cf_l));
  ctxFactPhrase(p, 'd', g_cf_d, sizeof(g_cf_d));
  ctxFactPhrase(p, 'p', g_cf_p, sizeof(g_cf_p));
  g_cf_t[0] = 0;
}

// ---------------------------------------------------------------------------------------------------------------
// the reply

// cut a UTF-8 name to at most CHAT_NAME_MAX bytes without splitting a character, and drop control characters
static void chatCleanName(const char* s, int slen, char* out) {
  int o = 0;
  for (int i = 0; i < slen && o < CHAT_NAME_MAX; i++) {
    unsigned char c = (unsigned char)s[i];
    if (c < 0x20 || c == 0x7f) continue;
    out[o++] = (char)c;
  }
  out[o] = 0;
  if (o == CHAT_NAME_MAX || (o > 0 && (unsigned char)out[o - 1] >= 0x80)) {   // may have cut a multi byte character
    int k = o;
    while (k > 0 && ((unsigned char)out[k - 1] & 0xC0) == 0x80) k--;   // continuation bytes
    if (k > 0 && (unsigned char)out[k - 1] >= 0xC0) {
      int need = ((unsigned char)out[k - 1] >= 0xF0) ? 4 : ((unsigned char)out[k - 1] >= 0xE0) ? 3 : 2;
      if (o - (k - 1) < need) o = k - 1;   // the character is incomplete: drop it
    }
    out[o] = 0;
  }
  while (o > 0 && out[o - 1] == ' ') out[--o] = 0;
  if (o == 0) strcpy(out, "friend");
}

// text: the message after the '*'. sender / slen: the name before the ": ". budget: characters left for the reply.
// seed: any random number. out: BOT_MSG_MAX + 1 bytes. returns the length (0 = send nothing).
// now_utc: UTC seconds, 0 = clock not set (used so that "you already said that" only answers a repeat within a few minutes).
static int chatbotReply(const char* sender, int slen, const char* text, int budget, uint32_t seed, uint32_t now_utc, char* out,
                        int hint_topic = -1) {
  g_chat_joke[0] = 0;
  if (!g_chat_ready) {
    memset(g_chat_cyc, 255, sizeof(g_chat_cyc));
    memset(g_chat_ctx_cyc, 255, sizeof(g_chat_ctx_cyc));
    memset(g_chat_jcyc, 255, sizeof(g_chat_jcyc));
    g_chat_fb = g_chat_fbq = g_chat_mem_cyc = g_chat_rep_cyc = g_chat_empty_cyc = g_chat_back_cyc = 255;
    g_chat_ready = true;
  }
  if (budget > BOT_MSG_MAX) budget = BOT_MSG_MAX;
  if (budget < 20) return 0;

  static char name[CHAT_NAME_MAX + 8];   // static: keeps the stack small (one request at a time)
  chatCleanName(sender, slen, name);

  static char norm[CHAT_WORK_MAX];
  chatNorm(text, norm, sizeof(norm));

  static char buf[CHAT_WORK_MAX + 8];
  const char* none = "";
  g_chat_tick++;
  CtxPerson* who = ctxPerson(chatHash(name, (int)strlen(name)));
  if (who->seen_at == 0) who->seen_at = now_utc ? now_utc : g_chat_tick;
  chatFillFacts(who);
  bool fresh = ctxKindFresh(who, now_utc, g_chat_tick);
  g_chat_avoidq = fresh && (who->last_kind == LK_HOWARE || who->last_kind == LK_QOPEN || who->last_kind == LK_QYN);
  bool ok = false;
  int best = -1;       // the rule that answered (-1 = none)
  bool joke_rule = false;

  if (norm[0] == 0) {   // just "!"
    ok = chatPick(CHAT_EMPTY, &g_chat_empty_cyc, seed, name, none, none, none, buf, sizeof(buf));
  } else {
    static char padded[CHAT_WORK_MAX + 4];
    snprintf(padded, sizeof(padded), " %s ", norm);
    uint16_t h = chatHash(norm, (int)strlen(norm));

    // score every rule: priority first, then how long the matched phrase is, then how many of its keys matched
    const char* best_after = NULL;
    static char best_key[44];
    best_key[0] = 0;
    int best_score = -1;
    for (int i = 0; i < CHAT_RULE_COUNT; i++) {
      int pr = CHAT_RULES[i].prio;
      if (best >= 0 && pr * 100 + 52 <= best_score) continue;   // cannot beat the best so far
      char mk[44];
      int hits, maxw;
      const char* after = chatMatchRule(padded, CHAT_RULES[i].keys, mk, sizeof(mk), &hits, &maxw);
      if (!after) continue;
      int score = pr * 100 + (maxw > 5 ? 5 : maxw) * 8 + (hits > 4 ? 4 : hits) * 3;
      if (score > best_score) {
        best = i;
        best_score = score;
        best_after = after;
        memcpy(best_key, mk, sizeof(best_key));
      }
    }
    // a long question that only matched a bare question word ("what is the capital of mongolia") is not one the rules can answer
    if (best >= 0 && CHAT_RULES[best].prio <= 15 && chatIsQuestion(text, norm)) {
      int words = 1;
      for (const char* q = norm; *q; q++) if (*q == ' ') words++;
      if (words >= 4) best = -1;
    }
    int prio = best >= 0 ? CHAT_RULES[best].prio : 0;
    int topic = -1;   // a joke topic the message is about
    for (int t = 0; t < CHAT_JOKE_TOPIC_COUNT && topic < 0; t++) {
      char tk[44];
      if (chatMatchKeys(padded, CHAT_JOKE_TOPICS[t].keys, tk, sizeof(tk))) topic = t;
    }
    bool plain = false;   // the reply came from a rule or the fallback (not a repeat, a memory or a short reply)

    // a short reply to what the bot just said ("yes", "lol", "why", "good"): safety words still win
    if (prio < 90) {
      int ci = chatCtxFind(norm, who, now_utc);
      if (ci >= 0) {
        ok = chatPick(CHAT_CTX[ci].replies, &g_chat_ctx_cyc[ci], seed, name, none, none, who->mem, buf, sizeof(buf));
        if (ok) best = -1;
      }
    }

    // said twice in a row, and recently (safety words are always answered; a hello, a thanks or a goodbye is never "a repeat")
    bool recent;
    if (now_utc != 0 && who->last_ts != 0) recent = now_utc >= who->last_ts && (now_utc - who->last_ts) <= CHAT_REPEAT_SECS;
    else recent = (uint16_t)(g_chat_tick - who->last_tick) <= CHAT_REPEAT_TICKS;
    if (!ok && prio < 90 && prio != 38 && recent && who->last_hash == h) {
      ok = chatPick(CHAT_REPEAT, &g_chat_rep_cyc, seed, name, none, none, none, buf, sizeof(buf));
      if (ok) best = -1;
    } else if (!ok && prio < 20 && who->mem[0] && (seed & 1) && chatRecent(who->mem_ts, who->mem_tick, now_utc)) {   // nothing much matched: go back to something they said
      ok = chatPick(CHAT_MEMORY, &g_chat_mem_cyc, seed, name, none, none, who->mem, buf, sizeof(buf));
      if (ok) { who->mem[0] = 0; best = -1; }
    }
    if (!ok && best >= 0 && (CHAT_RULES[best].flags & CHAT_JOKE) && topic >= 0) {   // "tell me a joke about hills"
      ok = chatPick(CHAT_JOKE_TOPICS[topic].jokes, &g_chat_jcyc[topic], seed, name, none, none, none, buf, sizeof(buf));
      if (ok) joke_rule = true;
    }
    if (!ok && best >= 0) {
      plain = true;
      static char cap_raw[CHAT_CAP_MAX + 8], cap[CHAT_CAP_MAX + 24], amp_raw[CHAT_CAP_MAX + 60], amp[CHAT_CAP_MAX + 80];
      chatCapture(best_after, cap_raw, sizeof(cap_raw));
      chatReflect(cap_raw, cap, sizeof(cap));
      snprintf(amp_raw, sizeof(amp_raw), "%s%s%s", best_key, cap_raw[0] ? " " : "", cap_raw);
      chatReflect(amp_raw, amp, sizeof(amp));
      snprintf(g_cf_t, sizeof(g_cf_t), "%s", who->topics[0] && chatRecent(who->topic_ts, who->topic_tick, now_utc) && CHAT_RULES[who->topics[0] - 1].label ? CHAT_RULES[who->topics[0] - 1].label : "");
      ok = chatPick(CHAT_RULES[best].replies, &g_chat_cyc[best], seed, name, cap, amp, who->mem, buf, sizeof(buf));
      if (ok && (CHAT_RULES[best].flags & CHAT_REMEMBER) && cap[0]) {   // keep it for later
        snprintf(who->mem, sizeof(who->mem), "%.*s", CTX_MEM_LEN - 1, amp);
        who->mem_ts = now_utc;
        who->mem_tick = g_chat_tick;
      }
      if (ok && CHAT_RULES[best].label) { who->topic_ts = now_utc; who->topic_tick = g_chat_tick; }
      if (ok && CHAT_RULES[best].label && (who->topics[0] != best + 1)) {   // the last few topics, newest first
        who->topics[2] = who->topics[1];
        who->topics[1] = who->topics[0];
        who->topics[0] = (uint16_t)(best + 1);
      }
    }
    if (!ok) {
      plain = true;
      best = -1;
      // nothing fits. Not a question: sometimes go back to what they were talking about. A question: say honestly that it is not known.
      bool isq = chatIsQuestion(text, norm);
      if (strcmp(norm, "more") == 0 || strcmp(norm, "tell me more") == 0) {
        snprintf(buf, sizeof(buf), "That's all I had on that one.");
        ok = true;
      }
      if (!isq && fresh && who->topics[0] && chatRecent(who->topic_ts, who->topic_tick, now_utc) && CHAT_RULES[who->topics[0] - 1].label && ((seed >> 4) & 1)) {
        snprintf(g_cf_t, sizeof(g_cf_t), "%s", CHAT_RULES[who->topics[0] - 1].label);
        ok = chatPick(CHAT_BACK, &g_chat_back_cyc, seed, name, none, none, none, buf, sizeof(buf));
      }
      if (!ok && isq) ok = chatPick(CHAT_FALLBACK_Q, &g_chat_fbq, seed, name, none, none, none, buf, sizeof(buf));
      if (!ok) ok = chatPick(CHAT_FALLBACK, &g_chat_fb, seed, name, none, none, none, buf, sizeof(buf));
    }
    // now and then (1 in 10) a joke about what is being talked about follows, never after safety, toilet, joke or goodbye replies
    if (ok && plain) {
      int jt = topic >= 0 ? topic : hint_topic;   // hint_topic: the grade of the trail they asked about last, if they mention a walk
      bool allowed = best < 0 || (CHAT_RULES[best].prio < 52 && !(CHAT_RULES[best].flags & (CHAT_JOKE | CHAT_NOJOKE)));
      if (jt >= 0 && jt < CHAT_JOKE_TOPIC_COUNT && allowed && ((seed >> 9) % 10) == 0) {
        chatPick(CHAT_JOKE_TOPICS[jt].jokes, &g_chat_jcyc[jt], seed, name, none, none, none, g_chat_joke, sizeof(g_chat_joke));
      }
    }
    who->last_hash = h;
    // remember what kind of thing was said, so a short reply to it can be answered to fit
    if (ok) {
      int kind = chatKindOfText(buf);
      if (best >= 0 && CHAT_RULES[best].prio >= 90) kind = LK_SAFETY;
      else if (joke_rule || (best >= 0 && (CHAT_RULES[best].flags & CHAT_JOKE))) kind = LK_JOKE;
      else if (kind == LK_STMT && best >= 0 && CHAT_RULES[best].prio >= 50) kind = LK_TIP;
      if (g_chat_joke[0]) kind = LK_JOKE;
      who->last_kind = (uint8_t)kind;
      who->kind_ts = now_utc;
      who->kind_tick = g_chat_tick;
    }
  }
  who->last_tick = g_chat_tick;
  who->last_ts = now_utc;
  g_chat_last_p = who;
  if (!ok) return 0;

  // finish: never start with '!' or '*', capital letter first, cut to the budget at a word boundary
  char* s = buf;
  while (*s == '!' || *s == '*' || *s == ' ') s++;
  int len = (int)strlen(s);
  if (len == 0) return 0;
  if (s[0] >= 'a' && s[0] <= 'z') s[0] = (char)(s[0] - 32);
  if (len > budget) {
    int cut = budget;
    while (cut > budget / 2 && s[cut] != ' ') cut--;
    if (s[cut] != ' ') cut = budget;   // no space in the second half: hard cut
    len = cut;
    while (len > 0 && s[len - 1] == ' ') len--;
  }
  memcpy(out, s, len);
  out[len] = 0;
  return len;
}
