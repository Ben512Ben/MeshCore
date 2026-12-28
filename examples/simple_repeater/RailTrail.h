// RailTrail.h - the Brisbane Valley and Tweed rail trails. Pure functions; a small memory per person, in RAM only.
#pragma once
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#define RAIL_SURE_S 600UL   // within 10 minutes of mentioning a rail trail it is assumed (same as the other follow-ups)
#define RAIL_PEOPLE 50

struct RailStop { uint8_t line; const char* name; const char* key; uint16_t at; };   // at = tenths of a km from the start
static const RailStop RAIL_STOPS[] = {
  {0, "Wulkuraka", "wulkuraka", 0},        {0, "Fernvale", "fernvale", 230},   {0, "Lowood", "lowood", 310},
  {0, "Coominya", "coominya", 430},        {0, "Esk", "esk", 670},             {0, "Toogoolawah", "toogoolawah", 860},
  {0, "Harlin", "harlin", 1000},           {0, "Moore", "moore", 1130},        {0, "Linville", "linville", 1200},
  {0, "Benarkin", "benarkin", 1370},       {0, "Blackbutt", "blackbutt", 1420}, {0, "Yarraman", "yarraman", 1610},
  {1, "Murwillumbah", "murwillumbah", 0},  {1, "Stokers Siding", "stokers siding", 83},
  {1, "Upper Burringbar", "upper burringbar", 154}, {1, "Burringbar", "burringbar", 187},
  {1, "Mooball", "mooball", 208},          {1, "Crabbes Creek", "crabbes creek", 237},
};
#define RAIL_STOP_COUNT ((int)(sizeof(RAIL_STOPS) / sizeof(RAIL_STOPS[0])))

struct RailPerson { uint16_t id; uint8_t line, has_line, pending, a, b; uint32_t at; };
static RailPerson g_rail[RAIL_PEOPLE];
static int g_rail_next = 0;

static RailPerson* railPerson(uint16_t id) {
  for (int i = 0; i < RAIL_PEOPLE; i++) if (g_rail[i].id == id) return &g_rail[i];
  RailPerson* p = &g_rail[g_rail_next];
  g_rail_next = (g_rail_next + 1) % RAIL_PEOPLE;
  memset(p, 0, sizeof(*p));
  p->id = id;
  return p;
}

static void railSection(int a, int b, char* out, int outsz) {
  int d = (int)RAIL_STOPS[a].at - (int)RAIL_STOPS[b].at;
  if (d < 0) d = -d;
  char km[12];
  if (d % 10) snprintf(km, sizeof(km), "%d.%d", d / 10, d % 10);
  else snprintf(km, sizeof(km), "%d", d / 10);
  snprintf(out, outsz, "%s %s to %s: %skm one way", RAIL_STOPS[a].line ? "Tweed Rail Trail" : "BVRT", RAIL_STOPS[a].name,
           RAIL_STOPS[b].name, km);
}

// takes word(s) w out of s (" a b c "), true if they were there
static bool railCut(char* s, const char* w) {
  char pat[40];
  snprintf(pat, sizeof(pat), " %s ", w);
  char* p = strstr(s, pat);
  if (!p) return false;
  memmove(p, p + strlen(pat) - 1, strlen(p + strlen(pat) - 1) + 1);
  return true;
}

// q = the cleaned message (lowercase, no punctuation). true = out holds the reply.
static bool railAnswer(const char* q, uint16_t id, uint32_t now, char* out, int outsz) {
  RailPerson* p = railPerson(id);
  if (p->pending) {   // we asked "Is that on the ... Rail Trail?"
    p->pending = 0;
    if (strcmp(q, "yes") == 0 || strcmp(q, "yeah") == 0 || strcmp(q, "yep") == 0) {
      p->at = now;
      p->has_line = 1;
      p->line = RAIL_STOPS[p->a].line;
      railSection(p->a, p->b, out, outsz);
      return true;
    }
    if (strcmp(q, "no") == 0 || strcmp(q, "nope") == 0) {
      snprintf(out, outsz, "No worries, what did you mean?");
      return true;
    }
  }

  char s[200];
  snprintf(s, sizeof(s), " %s ", q);
  int line = -1;
  if (railCut(s, "brisbane valley rail trail") || railCut(s, "brisbane valley rail") || railCut(s, "bvrt")) line = 0;
  else if (railCut(s, "tweed valley rail trail") || railCut(s, "tweed rail trail") || railCut(s, "northern rivers rail trail")) line = 1;
  bool generic = line < 0 && (railCut(s, "rail trail") || railCut(s, "railtrail"));
  if (line >= 0) { p->line = (uint8_t)line; p->has_line = 1; p->at = now; }

  // the stops named, in the order written. Longer names first ("upper burringbar")
  char t[200];
  snprintf(t, sizeof(t), "%s", s);
  int found[2], pos[2], n = 0;
  static const int order[] = {14, 13, 17, 12, 15, 16, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
  for (int i = 0; i < RAIL_STOP_COUNT && n < 2; i++) {
    int k = order[i];
    char pat[40];
    snprintf(pat, sizeof(pat), " %s ", RAIL_STOPS[k].key);
    const char* at = strstr(s, pat);
    if (at && railCut(t, RAIL_STOPS[k].key)) {
      found[n] = k;
      pos[n] = (int)(at - s);
      n++;
    }
  }
  // what is left must be only the words of a distance question, so ordinary chat is not caught
  static const char* const fill[] = {"to", "from", "how", "far", "long", "is", "it", "the", "distance", "between", "and",
                                     "on", "section", "what", "tell", "me", "about"};
  for (unsigned i = 0; i < sizeof(fill) / sizeof(fill[0]); i++) while (railCut(t, fill[i])) {}
  bool clean = strspn(t, " ") == strlen(t);

  if (clean && n == 2 && RAIL_STOPS[found[0]].line == RAIL_STOPS[found[1]].line && (line < 0 || RAIL_STOPS[found[0]].line == line)) {
    int a = found[0], b = found[1];
    if (pos[0] > pos[1]) { a = found[1]; b = found[0]; }
    int l = RAIL_STOPS[a].line;
    if (line == l || (p->has_line && p->line == l && now - p->at <= RAIL_SURE_S)) {
      p->at = now;
      railSection(a, b, out, outsz);
    } else {
      p->pending = 1;
      p->a = (uint8_t)a;
      p->b = (uint8_t)b;
      snprintf(out, outsz, "Is that on the %s Rail Trail?", l ? "Tweed" : "Brisbane Valley");
    }
    return true;
  }
  if (clean && n == 0 && line >= 0) {
    if (line == 0) snprintf(out, outsz, "Brisbane Valley Rail Trail: 161km one way, Wulkuraka to Yarraman, walk, bike or horse");
    else snprintf(out, outsz, "Tweed Rail Trail: 24km one way, Murwillumbah to Crabbes Creek, walk or bike");
    return true;
  }
  if (clean && n == 0 && generic) {
    snprintf(out, outsz, "Which one: Brisbane Valley Rail Trail or Tweed Rail Trail?");
    return true;
  }
  return false;
}

// ---- glow worms: a direct "where" answer, and "them" / "they" afterwards ----
struct GlowPerson { uint16_t id; uint8_t live, pending; uint32_t at; };
static GlowPerson g_glow[RAIL_PEOPLE];
static int g_glow_next = 0;
static const char GLOW_WHAT[] = "Glow worms: Fly larvae that glow blue-green to lure insects, in damp dark places. Best in warm, wet months.";
static const char GLOW_WHERE[] = "See glow worms at Natural Bridge or Burringbar Tunnel after dark. Walks: !Natural Bridge Circuit, !Tweed Valley Rail Trail";

// q = the cleaned message. true = out holds the reply; false = answer it the usual way
static bool glowAnswer(const char* q, uint16_t id, uint32_t now, char* out, int outsz) {
  GlowPerson* p = NULL;
  for (int i = 0; i < RAIL_PEOPLE; i++) if (g_glow[i].id == id) p = &g_glow[i];
  bool named = strstr(q, "glow worm") || strstr(q, "glowworm");
  if (!p) {
    if (!named) return false;
    p = &g_glow[g_glow_next];
    g_glow_next = (g_glow_next + 1) % RAIL_PEOPLE;
    memset(p, 0, sizeof(*p));
    p->id = id;
  }
  bool where = strncmp(q, "where", 5) == 0;
  if (p->pending) {   // we asked "Do you mean glow worms?"
    int was = p->pending;
    p->pending = 0;
    if (strcmp(q, "yes") == 0 || strcmp(q, "yeah") == 0 || strcmp(q, "yep") == 0) {
      p->at = now;
      snprintf(out, outsz, "%s", was == 1 ? GLOW_WHERE : GLOW_WHAT);
      return true;
    }
    if (strcmp(q, "no") == 0 || strcmp(q, "nope") == 0) {
      p->live = 0;
      snprintf(out, outsz, "No worries, what did you mean?");
      return true;
    }
  }
  if (named) {
    p->live = 1;
    p->at = now;
    if (where) { snprintf(out, outsz, "%s", GLOW_WHERE); return true; }
    return false;
  }
  static const char* const wheres[] = {"where can i see them", "where can i see it", "where can we see them", "where to see them",
                                       "where do i see them", "where are they", "where can i find them"};
  static const char* const whats[] = {"what are they", "what is that", "what are those"};
  int kind = 0;
  for (unsigned i = 0; i < sizeof(wheres) / sizeof(wheres[0]); i++) if (strcmp(q, wheres[i]) == 0) kind = 1;
  for (unsigned i = 0; i < sizeof(whats) / sizeof(whats[0]); i++) if (strcmp(q, whats[i]) == 0) kind = 2;
  if (!kind || !p->live || now - p->at > 86400UL) {
    p->live = 0;   // they have moved on to something else
    return false;
  }
  if (now - p->at <= RAIL_SURE_S) {
    p->at = now;
    snprintf(out, outsz, "%s", kind == 1 ? GLOW_WHERE : GLOW_WHAT);
  } else {
    p->pending = (uint8_t)kind;
    snprintf(out, outsz, "Do you mean glow worms?");
  }
  return true;
}
