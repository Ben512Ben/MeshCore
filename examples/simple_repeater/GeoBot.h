#pragma once
// GeoBot.h - where things are: peaks, waterfalls, places, caves, lookouts and trail starts (data in GeoData.h).
// Included by HikeBot.h just above the reply entry point (it uses HikeBot's own types and helpers). All distances are straight line.
#include <math.h>
#include "GeoData.h"

#define GEO_PEOPLE   50
#define GEO_SAME_S   600u       // up to 10 minutes: "it" is assumed to be the same thing
#define GEO_ASK_S    86400u     // up to 24 hours: "Do you mean ...?"
#define GEO_LIST     30         // results kept for !more
#define GEO_TRAILREF 10000      // refs from here up are trail starts, below are GEO_PTS

#define GM(k)    (1u << (k))
#define GM_PLACE (GM(K_CITY) | GM(K_TOWN) | GM(K_VILLAGE) | GM(K_SUBURB) | GM(K_LOCALITY))
#define GM_TOWN  (GM(K_CITY) | GM(K_TOWN) | GM(K_VILLAGE) | GM(K_SUBURB))
#define GM_SEE   (GM(K_PEAK) | GM(K_FALLS) | GM(K_LOOKOUT) | GM(K_CAVE))
#define GM_TRAIL GM(15)

enum { GO_NONE, GO_WHERE, GO_HEIGHT, GO_DIST, GO_DIR, GO_TOWN, GO_START };

struct GeoMem {
  uint16_t id;
  uint32_t seen;
  int last, prev, me;                    // refs, -1 = none
  uint32_t last_at, prev_at, me_at, list_at, pend_at;
  int from;                              // the "from" place of the last distance or direction question
  uint8_t op, listn, shown;
  int16_t list[GEO_LIST];
  char pend[96];                         // the question waiting for !yes / !no
  char lastq[96];                        // the last question, for "not X, I meant Y"
};

static void geoNorm(const char* in, char* out, int osz);
static int geoStartOf(const char* trail);
static GeoMem* geoMem(uint16_t id, uint32_t now) {
  static GeoMem* t = NULL;
  if (!t) t = (GeoMem*)psBuf(sizeof(GeoMem) * GEO_PEOPLE);
  if (!t) return NULL;
  int old = 0;
  for (int i = 0; i < GEO_PEOPLE; i++) {
    if (t[i].seen && t[i].id == id) { t[i].seen = now + 1; return &t[i]; }
    if (t[i].seen < t[old].seen) old = i;
  }
  GeoMem* m = &t[old];
  memset(m, 0, sizeof(*m));
  m->id = id;
  m->seen = now + 1;
  m->last = m->prev = m->me = m->from = -1;
  return m;
}

#define GEO_N  ((int)(sizeof(GEO_PTS) / sizeof(GEO_PTS[0])))
#define GEO_NS ((int)(sizeof(GEO_STARTS) / sizeof(GEO_STARTS[0])))

#define GEO_NOSTART 20000   // refs from here up are walks with no confirmed start (index into TRAILS)
static const char* geoName(int r) { return r >= GEO_NOSTART ? TRAILS[r - GEO_NOSTART].name : r >= GEO_TRAILREF ? GEO_STARTS[r - GEO_TRAILREF].name : GEO_PTS[r].name; }
static int geoKind(int r) { return r >= GEO_TRAILREF ? 15 : GEO_PTS[r].kind; }
static void geoPos(int r, float* la, float* lo) {
  if (r >= GEO_TRAILREF) { *la = GEO_STARTS[r - GEO_TRAILREF].lat * 1e-5f; *lo = GEO_STARTS[r - GEO_TRAILREF].lon * 1e-5f; }
  else { *la = GEO_PTS[r].lat * 1e-5f; *lo = GEO_PTS[r].lon * 1e-5f; }
}
static float geoKmLL(float a, float b, float c, float d) {
  float x = (d - b) * cosf((a + c) * 0.0087266f) * 111.32f, y = (c - a) * 110.95f;
  return sqrtf(x * x + y * y);
}
static float geoKm(int a, int b) {
  float p, q, r, s;
  geoPos(a, &p, &q);
  geoPos(b, &r, &s);
  return geoKmLL(p, q, r, s);
}
static int geoBearing8(int from, int to) {   // 0 = north, clockwise
  float a, b, c, d;
  geoPos(from, &a, &b);
  geoPos(to, &c, &d);
  float deg = atan2f((d - b) * cosf(a * 0.0174533f), c - a) * 57.29578f;
  return ((int)((deg + 382.5f) / 45.0f)) & 7;
}
static const char* GEO_DIRS[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
static void geoFmtKm(float km, char* out, int osz) {
  if (km < 0.95f) snprintf(out, osz, "%dm", (int)(km * 10 + 0.5f) * 100);
  else if (km < 9.95f) snprintf(out, osz, "%.1fkm", km);
  else snprintf(out, osz, "%dkm", (int)(km + 0.5f));
}

// lower case, apostrophes dropped, everything else not a letter or digit is a space, "mt" is "mount"; padded with spaces
static void geoNorm(const char* in, char* out, int osz) {
  char t[240];
  int n = 0;
  bool sp = true;
  t[n++] = ' ';
  for (const unsigned char* p = (const unsigned char*)in; *p && n < (int)sizeof(t) - 2; p++) {
    if (isalnum(*p) && *p < 0x80) { t[n++] = (char)tolower(*p); sp = false; }
    else if (*p == '\'' || *p >= 0x80) continue;
    else if (!sp) { t[n++] = ' '; sp = true; }
  }
  if (!sp) t[n++] = ' ';
  t[n] = 0;
  int o = 0;
  for (const char* p = t; *p && o < osz - 1;) {
    const char* rep = NULL;
    int skip = 0;
    static const char* const SUB[][2] = {
      {" mt ", " mount "}, {" purling brook ", " purlingbrook "}, {" springbrook mountain ", " springbrook mtn "},
      {" mount barney east ", " mount barney east "}, {" mount barney ", " mount barney west peak "},
      {" mount french ", " mount french north peak "}, { " mount warning ", " mount warning "}, {" mount cougal ", " mount cougal east "}};
    for (unsigned i = 0; i < sizeof(SUB) / sizeof(SUB[0]); i++) {
      int l = (int)strlen(SUB[i][0]);
      if (strncmp(p, SUB[i][0], l) == 0) {
        if ((i == 4 || strcmp(SUB[i][0], " mount cougal ") == 0) && (strncmp(p + l, "west", 4) == 0 || strncmp(p + l, "east", 4) == 0)) break;
        rep = SUB[i][1];
        skip = l;
        break;
      }
    }
    if (rep) {
      for (const char* r = rep; r[1] && o < osz - 1; r++) out[o++] = *r;
      p += skip - 1;   // keep the closing space
    } else out[o++] = *p++;
  }
  out[o] = 0;
}

// is 'key' in the padded text as whole words? returns its position or -1
static int geoAt(const char* pd, const char* key) {
  int l = (int)strlen(key);
  if (l < 3) return -1;
  for (const char* f = strstr(pd, key); f; f = strstr(f + 1, key))
    if (f > pd && f[-1] == ' ' && (f[l] == ' ' || f[l] == 0)) return (int)(f - pd);
  return -1;
}

static int geoRank(int kind, unsigned prefer) {
  if (prefer & GM(kind)) return 0;
  if (kind <= K_SUBURB) return 1;
  if (kind == K_PEAK || kind == K_FALLS) return 2;
  if (kind == 15 || kind == K_LOOKOUT || kind == K_CAVE) return 3;
  return 4;
}

struct GeoHit { int ref, at, len, rank, same, other[3]; };

// the best name in the text: longest wins, then the preferred kind. 'same' = how many different places share that name.
static bool geoFind(const char* pd, unsigned prefer, GeoHit* h, int skip_at = -1, int skip_len = 0) {
  h->ref = -1;
  h->len = 0;
  h->rank = 9;
  h->same = 0;
  static const char* const COMMON = ";the;near;peak;hill;mount;falls;lookout;view;cave;city;town;track;walk;point;gap;top;first;second;north;south;east;west;";
  for (int i = 0; i < GEO_N + GEO_NS; i++) {
    int ref = i < GEO_N ? i : GEO_TRAILREF + i - GEO_N;
    const char* key = i < GEO_N ? GEO_PTS[i].key : GEO_STARTS[i - GEO_N].key;
    int at = geoAt(pd, key), len = (int)strlen(key);
    if (at < 0 && i < GEO_N && GEO_PTS[i].kind == K_PEAK && strncmp(key, "mount ", 6) == 0) {   // "Barney" for Mount Barney
      at = geoAt(pd, key + 6);
      len -= 6;
    }
    if (at < 0) continue;
    if (skip_at >= 0 && at < skip_at + skip_len && at + len > skip_at) continue;
    char w[16];
    if (len < 12) {
      snprintf(w, sizeof(w), ";%.*s;", len, pd + at);
      if (strstr(COMMON, w)) continue;
    }
    int rank = geoRank(geoKind(ref), prefer);
    // a preferred kind beats a slightly longer name of another kind
    bool better = h->ref < 0 || (rank == 0 && h->rank != 0 && len + 2 >= h->len) ||
                  (!(h->rank == 0 && rank != 0 && h->len + 2 >= len) && (len > h->len || (len == h->len && rank < h->rank)));
    if (better) {
      h->ref = ref; h->at = at; h->len = len; h->rank = rank; h->same = 1;
    } else if (len == h->len && rank == h->rank && at == h->at && geoKm(ref, h->ref) > 2.0f) {
      if (h->same <= 3) h->other[h->same - 1] = ref;
      h->same++;
    }
  }
  return h->ref >= 0;
}

static int geoNearestTown(int r, float* km) {
  int best = -1;
  float bd = 1e9f, la, lo;
  geoPos(r, &la, &lo);
  for (int i = 0; i < GEO_N; i++) {
    if (i == r || !(GM_TOWN & GM(GEO_PTS[i].kind))) continue;
    float d = geoKmLL(la, lo, GEO_PTS[i].lat * 1e-5f, GEO_PTS[i].lon * 1e-5f);
    if (d < bd) { bd = d; best = i; }
  }
  *km = bd;
  return best;
}

static void geoNote(GeoMem* m, int ref, uint32_t now) {
  if (m->last != ref) { m->prev = m->last; m->prev_at = m->last_at; }
  m->last = ref;
  m->last_at = now;
}

static void geoHeight(int r, char* out, int osz) {
  out[0] = 0;
  if (r < GEO_TRAILREF && GEO_PTS[r].h > 0) snprintf(out, osz, "%s%dm", (GEO_PTS[r].flags & 1) ? "about " : "", GEO_PTS[r].h);
}

static void geoSayStart(HbOut* o, int r) {
  const GeoStart* s = &GEO_STARTS[r - GEO_TRAILREF];
  if (s->lat2)
    hbMsg(o, "%s has 2 starts. %s: %.5f, %.5f. %s: %.5f, %.5f", s->name, s->note, s->lat * 1e-5, s->lon * 1e-5, s->note2,
          s->lat2 * 1e-5, s->lon2 * 1e-5);
  else if (strncmp(s->note, "off ", 4) == 0)
    hbMsg(o, "%s branches %s at %.5f, %.5f", s->name, s->note, s->lat * 1e-5, s->lon * 1e-5);
  else
    hbMsg(o, "%s starts at %.5f, %.5f", s->name, s->lat * 1e-5, s->lon * 1e-5);
}

static void geoSayWhere(HbOut* o, int r) {
  if (r >= GEO_TRAILREF) { geoSayStart(o, r); return; }
  const GeoPt* p = &GEO_PTS[r];
  float km;
  int t = geoNearestTown(r, &km);
  char d[12], h[24];
  geoFmtKm(km, d, sizeof(d));
  geoHeight(r, h, sizeof(h));
  char rel[80] = "";
  if (t >= 0) {
    if (km < 0.5f) snprintf(rel, sizeof(rel), "at %s", GEO_PTS[t].name);
    else snprintf(rel, sizeof(rel), "%s %s of %s", d, GEO_DIRS[geoBearing8(t, r)], GEO_PTS[t].name);
  }
  hbMsg(o, "%s%s%s%s: %s. %.5f, %.5f%s", p->name, h[0] ? " (" : "", h, h[0] ? ")" : "", rel, p->lat * 1e-5, p->lon * 1e-5,
        (p->flags & 2) ? " (approximate)" : "");
  if (p->kind == K_CAVE) {
    for (unsigned i = 0; i < sizeof(GEO_CAVE_NOTES) / sizeof(GEO_CAVE_NOTES[0]); i++)
      if (strcmp(GEO_CAVE_NOTES[i].name, p->name) == 0) { hbMsg(o, "%s Check park alerts.", GEO_CAVE_NOTES[i].note); break; }
  } else if (p->kind == K_LOOKOUT) hbMsg(o, "Check park alerts before you go.");
}

static void geoSayHeight(HbOut* o, int r) {
  char h[24];
  geoHeight(r, h, sizeof(h));
  if (h[0]) hbMsg(o, "%s is %s%s.", geoName(r), h, geoKind(r) == K_FALLS ? " high" : "");
  else hbMsg(o, "I don't have a reliable height for %s.", geoName(r));
}

static void geoSayDist(HbOut* o, int to, int from, bool dir) {
  char d[12];
  geoFmtKm(geoKm(from, to), d, sizeof(d));
  static const char* FULL[8] = {"north", "northeast", "east", "southeast", "south", "southwest", "west", "northwest"};
  if (dir) hbMsg(o, "%s is %s of %s, %s (straight line).", geoName(to), FULL[geoBearing8(from, to)], geoName(from), d);
  else hbMsg(o, "%s is about %s %s of %s (straight line).", geoName(to), d, FULL[geoBearing8(from, to)], geoName(from));
}

// the next 3 of the saved list
static void geoSayList(HbOut* o, GeoMem* m, const char* head) {
  char s[300];
  int l = snprintf(s, sizeof(s), "%s", head);
  int stop = m->shown + 3 < m->listn ? m->shown + 3 : m->listn;
  for (int i = m->shown; i < stop && l < (int)sizeof(s) - 60; i++) {
    int r = m->list[i];
    char d[12] = "", h[24] = "";
    if (r >= GEO_NOSTART) snprintf(h, sizeof(h), "(distance unknown)");
    else if (m->from >= 0) geoFmtKm(geoKm(m->from, r), d, sizeof(d));
    else geoHeight(r, h, sizeof(h));
    char num[8] = "";
    if (m->listn > 1) snprintf(num, sizeof(num), "%d. ", i + 1);
    l += snprintf(s + l, sizeof(s) - l, "%s%s%s%s%s", i > m->shown ? ", " : "", num, geoName(r), d[0] || h[0] ? " " : "",
                  d[0] ? d : h);
  }
  m->shown = (uint8_t)stop;
  hbMsg(o, "%s", s);
  if (m->listn > stop) hbMsg(o, "%d more, send !more to list them.", m->listn - stop);
}

// fills m->list with up to GEO_LIST refs, sorted by 'score' (lowest first)
static void geoAdd(GeoMem* m, float* score, int ref, float v) {
  int n = m->listn;
  if (n == GEO_LIST && v >= score[n - 1]) return;
  for (int i = 0; i < n; i++)   // the same name close by twice (map duplicates)
    if (strcmp(geoName(m->list[i]), geoName(ref)) == 0 && geoKm(m->list[i], ref) < 0.5f) return;
  if (n < GEO_LIST) n++;
  int i = n - 1;
  while (i > 0 && score[i - 1] > v) { score[i] = score[i - 1]; m->list[i] = m->list[i - 1]; i--; }
  score[i] = v;
  m->list[i] = (int16_t)ref;
  m->listn = (uint8_t)n;
}

static unsigned geoWanted(const char* pd) {
  unsigned k = 0;
  if (hbHas(pd, "peak;peaks;mountain;mountains;summit;summits")) k |= GM(K_PEAK);
  if (hbHas(pd, "waterfall;waterfalls;falls")) k |= GM(K_FALLS);
  if (hbHas(pd, "cave;caves")) k |= GM(K_CAVE);
  if (hbHas(pd, "lookout;lookouts;viewpoint;viewpoints")) k |= GM(K_LOOKOUT);
  if (hbHas(pd, "town;towns;suburb;suburbs;village;villages;places")) k |= GM_TOWN;
  if (hbHas(pd, "trail;trails;walk;walks;hike;hikes")) k |= GM_TRAIL;
  if (hbHas(pd, "to see;to do;see there;sights")) k |= GM_SEE;
  return k;
}
static const char* geoWord(unsigned k) {
  if (k == GM(K_PEAK)) return "Peaks";
  if (k == GM(K_FALLS)) return "Waterfalls";
  if (k == GM(K_CAVE)) return "Caves";
  if (k == GM(K_LOOKOUT)) return "Lookouts";
  if (k == GM_TOWN) return "Places";
  if (k == GM_TRAIL) return "Walks";
  return "Sights";
}

static int geoNumber(const char* pd, const char* after) {   // the number following any of these words, or 0
  char list[80];
  snprintf(list, sizeof(list), "%s", after);
  for (char* w = strtok(list, ";"); w; w = strtok(NULL, ";")) {
    char k[24];
    snprintf(k, sizeof(k), " %s ", w);
    const char* f = strstr(pd, k);
    if (f && isdigit((unsigned char)f[strlen(k)])) return atoi(f + strlen(k));
  }
  return 0;
}

// map entries that only say what the thing is, not what it is called
static bool geoUnnamed(int r) {
  return r < GEO_TRAILREF && (strcmp(GEO_PTS[r].name, "Water Fall") == 0 || strcmp(GEO_PTS[r].name, "Water Falls") == 0);
}

// adds the walks filed under the anchor's town that have no confirmed start
static void geoAddNoStart(GeoMem* m, int anchor) {
  char a[64], key[64];
  geoNorm(geoName(anchor), a, sizeof(a));
  int town = -1;
  for (unsigned i = 0; i < sizeof(TRAIL_TOWNS) / sizeof(TRAIL_TOWNS[0]) && town < 0; i++) {
    geoNorm(TRAIL_TOWNS[i].name, key, sizeof(key));
    if (strcmp(a, key) == 0 || (strstr(a, "tamborine") && strstr(key, "tamborine")) ||
        (strcmp(a, " eagle heights ") == 0 && strstr(key, "tamborine"))) town = (int)i;
  }
  if (town < 0) return;
  for (unsigned i = 0; i < sizeof(TRAILS) / sizeof(TRAILS[0]) && m->listn < GEO_LIST; i++)
    if (TRAILS[i].town == town && geoStartOf(TRAILS[i].name) < 0) m->list[m->listn++] = (int16_t)(GEO_NOSTART + i);
}

// a list of things around 'anchor' (distance), or from the anchor's direction, or the tallest
static int geoNear(HbOut* o, GeoMem* m, int anchor, unsigned want, const char* pd, uint32_t now) {
  static float score[GEO_LIST];
  bool tallest = hbHas(pd, "tallest;highest;biggest");
  int within = geoNumber(pd, "within"), over = geoNumber(pd, "over;above;higher than;taller than");
  int dir = -1;
  static const char* const DW[4] = {" north of ", " east of ", " south of ", " west of "};
  for (int i = 0; i < 4; i++) if (strstr(pd, DW[i])) dir = i * 2;
  float radius = within > 0 ? (float)within : tallest ? 20.0f : 40.0f;
  bool closest = hbHas(pd, "closest;nearest"), unnamed = want == GM(K_FALLS) && hbHas(pd, "unnamed;un named");
  bool named = !unnamed && hbHas(pd, "named");
  bool any = closest && !named && !unnamed;   // "closest" means closest, with or without a name
  bool walks = want == GM_TRAIL && within <= 0 && !closest && !tallest;
  if (unnamed) radius = 500.0f;
  if (walks) radius = 10.0f;   // widened below only if there are fewer than 3
again:
  m->listn = 0;
  for (int i = 0; i < GEO_N + GEO_NS; i++) {
    int r = i < GEO_N ? i : GEO_TRAILREF + i - GEO_N;
    if (geoKind(r) == K_FALLS && (want & GM(K_FALLS)) && (unnamed ? !geoUnnamed(r) : geoUnnamed(r) && !any)) continue;
    if (r == anchor || !(want & GM(geoKind(r)))) continue;
    float d = geoKm(anchor, r);
    if (d > radius) continue;
    if (r < GEO_TRAILREF && over > 0 && GEO_PTS[r].h <= over) continue;
    if (tallest && (r >= GEO_TRAILREF || GEO_PTS[r].h <= 0)) continue;
    if (dir >= 0) {
      int b = geoBearing8(anchor, r);
      if (b != dir && b != ((dir + 1) & 7) && b != ((dir + 7) & 7)) continue;
    }
    geoAdd(m, score, r, tallest ? -(float)GEO_PTS[r].h : d);
  }
  if (walks && m->listn < 3 && radius < 40.0f) { radius *= 2; goto again; }
  int located = m->listn;
  if (walks && dir < 0) geoAddNoStart(m, anchor);
  if (m->listn == 0) {
    hbMsg(o, "I don't know of any within %dkm of %s.", (int)radius, geoName(anchor));
    return o->n;
  }
  m->shown = 0;
  m->list_at = now;
  m->from = tallest ? -1 : anchor;
  char head[120];
  snprintf(head, sizeof(head), "%s %s %s: ", tallest ? "Tallest" : geoWord(want), tallest ? "near" : "near", geoName(anchor));
  if (closest && located > 0) {
    m->listn = 1;
    const char* what = want == GM(K_FALLS) ? (unnamed ? "unnamed waterfall" : named ? "named waterfall" : "waterfall") : want == GM(K_PEAK) ? "peak"
                       : want == GM(K_CAVE) ? "cave" : want == GM(K_LOOKOUT) ? "lookout" : want == GM_TRAIL ? "walk" : NULL;
    if (what && !tallest) {
      int r = m->list[0];
      char d[12];
      geoFmtKm(geoKm(anchor, r), d, sizeof(d));
      double la = (r >= GEO_TRAILREF ? GEO_STARTS[r - GEO_TRAILREF].lat : GEO_PTS[r].lat) * 1e-5;
      double lo = (r >= GEO_TRAILREF ? GEO_STARTS[r - GEO_TRAILREF].lon : GEO_PTS[r].lon) * 1e-5;
      if (geoUnnamed(r)) hbMsg(o, "The closest %s is %s away: %.5f, %.5f", what, d, la, lo);
      else hbMsg(o, "The closest %s is %s, %s away. %.5f, %.5f", what, geoName(r), d, la, lo);
      m->shown = 1;
      if (want & (GM(K_CAVE) | GM(K_LOOKOUT))) hbMsg(o, "Check access and park alerts before you go.");
      geoNote(m, r, now);
      return o->n;
    }
  }
  if (hbHas(pd, "suggest;recommend")) {
    m->list[0] = m->list[now % (m->listn < 8 ? m->listn : 8)];
    m->listn = 1;
    snprintf(head, sizeof(head), "Try this near %s: ", geoName(anchor));
  }
  geoSayList(o, m, head);
  if (want & GM_TRAIL) hbMsg(o, m->listn > located ? "Distances are only known for walks with a confirmed start."
                                                  : "Only trails with a confirmed start are counted.");
  else if (want & (GM(K_CAVE) | GM(K_LOOKOUT))) hbMsg(o, "Check access and park alerts before you go.");
  if (m->listn && m->list[0] < GEO_NOSTART) geoNote(m, m->list[0], now);
  return o->n;
}

static int geoBetween(HbOut* o, GeoMem* m, int a, int b, unsigned want, uint32_t now) {
  static float score[GEO_LIST];
  float ax, ay, bx, by;
  geoPos(a, &ax, &ay);
  geoPos(b, &bx, &by);
  float len = geoKm(a, b), wide = len * 0.15f < 3.0f ? 3.0f : len * 0.15f;
  m->listn = 0;
  for (int r = 0; r < GEO_N; r++) {
    if (r == a || r == b || !(want & GM(GEO_PTS[r].kind))) continue;
    float da = geoKm(a, r), db = geoKm(b, r);
    if (da >= len || db >= len) continue;
    float s = (da + db + len) / 2, area = s * (s - da) * (s - db) * (s - len);
    float off = area > 0 ? 2 * sqrtf(area) / len : 0;
    if (off <= wide) geoAdd(m, score, r, da);
  }
  if (m->listn == 0) { hbMsg(o, "I don't have anything between %s and %s.", geoName(a), geoName(b)); return o->n; }
  m->shown = 0;
  m->list_at = now;
  m->from = a;
  char head[140];
  snprintf(head, sizeof(head), "Between %s and %s (km from %s): ", geoName(a), geoName(b), geoName(a));
  geoSayList(o, m, head);
  return o->n;
}

// ---- trails ----
static int geoTrailNamed(const char* pd) {   // longest trail name or alias from trails.h in the text, or -1
  int best = -1, bl = 0;
  for (unsigned i = 0; i < sizeof(TRAILS) / sizeof(TRAILS[0]); i++) {
    char key[64];
    geoNorm(TRAILS[i].name, key, sizeof(key));
    int l = (int)strlen(key) - 2;
    if (l > bl && strstr(pd, key)) { best = (int)i; bl = l; }
    const char* a = TRAILS[i].aliases;
    while (*a) {
      const char* e = strchr(a, '|');
      int n = e ? (int)(e - a) : (int)strlen(a);
      snprintf(key, sizeof(key), " %.*s ", n, a);
      if (n > bl && strstr(pd, key)) { best = (int)i; bl = n; }
      a = e ? e + 1 : a + n;
    }
  }
  return best;
}
static int geoStartOf(const char* trail) {
  for (int i = 0; i < GEO_NS; i++) if (strcmp(GEO_STARTS[i].name, trail) == 0) return GEO_TRAILREF + i;
  return -1;
}

// "second shortest trail at Springbrook", "easiest walk near Tamborine Mountain"
static int geoRankTrails(HbOut* o, const char* pd) {
  bool shortest = hbHas(pd, "shortest"), longest = hbHas(pd, "longest"), easiest = hbHas(pd, "easiest");
  if (!(shortest || longest || easiest) || !hbHas(pd, "trail;trails;walk;walks;hike;hikes;one;shortest at;longest at")) return 0;
  int town = -1;
  for (unsigned i = 0; i < sizeof(TRAIL_TOWNS) / sizeof(TRAIL_TOWNS[0]); i++) {
    char key[64];
    geoNorm(TRAIL_TOWNS[i].name, key, sizeof(key));
    if (strstr(pd, key)) { town = (int)i; break; }
    if (hbHas(pd, "tamborine") && strstr(TRAIL_TOWNS[i].name, "Tamborine")) { town = (int)i; break; }
  }
  if (town < 0) return 0;
  int nth = hbHas(pd, "second;2nd") ? 2 : hbHas(pd, "third;3rd") ? 3 : 1;
  int ids[40], val[40], n = 0;
  for (unsigned i = 0; i < sizeof(TRAILS) / sizeof(TRAILS[0]) && n < 40; i++) {
    if (TRAILS[i].town != town) continue;
    static HikeInfo inf;
    hbParseInfo(TRAILS[i].info, &inf);
    int v = easiest ? (inf.grade > 0 ? inf.grade * 100000 + inf.dist100 : -1) : inf.dist100;
    if (v < 0) continue;
    int k = n++;
    while (k > 0 && (longest ? val[k - 1] < v : val[k - 1] > v)) { val[k] = val[k - 1]; ids[k] = ids[k - 1]; k--; }
    val[k] = v;
    ids[k] = (int)i;
  }
  if (n < nth) return 0;
  const Trail* t = &TRAILS[ids[nth - 1]];
  hbMsg(o, "%s: %s", t->name, t->info);
  return o->n;
}

// the text on each side of " or ": which side has no known name? (for "I don't know X")
static void geoUnknownSide(const char* pd, const GeoHit* h, char* out, int osz) {
  out[0] = 0;
  const char* orp = strstr(pd, " or ");
  if (!orp) orp = strstr(pd, " than ");
  if (!orp) return;
  int cut = (int)(orp - pd);
  const char* from;
  const char* to;
  if (h->at < cut) { from = orp + (orp[1] == 'o' ? 4 : 6); to = pd + strlen(pd); }
  else {
    to = orp;
    from = pd + 1;
    const char* m = strstr(pd, " mount ");
    if (m && m < orp) from = m + 1;
  }
  static const char* const LEAD[] = {"which ", "is ", "taller ", "higher ", "the ", "what ", "whats ", "than ", "or "};
  for (bool again = true; again;) {
    again = false;
    for (unsigned i = 0; i < sizeof(LEAD) / sizeof(LEAD[0]); i++)
      if (strncmp(from, LEAD[i], strlen(LEAD[i])) == 0) { from += strlen(LEAD[i]); again = true; }
  }
  int l = (int)(to - from);
  while (l > 0 && from[l - 1] == ' ') l--;
  if (l <= 2 || l > 40 || l >= osz) return;
  bool up = true;
  for (int i = 0; i < l; i++) { out[i] = up ? (char)toupper((unsigned char)from[i]) : from[i]; up = from[i] == ' '; }
  out[l] = 0;
}

static bool geoSaidSide(const char* text) {
  char t[200];
  int i = 0;
  for (; text[i] && i < (int)sizeof(t) - 1; i++) t[i] = (char)tolower((unsigned char)text[i]);
  t[i] = 0;
  return strstr(t, "east") || strstr(t, "west");
}

// the words from 'from' up to 'to', without leading "the"
static void geoPhrase(const char* from, const char* to, char* out, int osz) {
  if (strncmp(from, "the ", 4) == 0) from += 4;
  int l = (int)(to - from);
  while (l > 0 && from[l - 1] == ' ') l--;
  snprintf(out, osz, "%.*s", l > 0 ? l : 0, from);
}
static int geoTrailNamed(const char* pd);
static bool geoPronoun(const char* s) {
  static const char* const P[] = {"it", "here", "there", "me", "that", "this", "my place", "where i am",
                                "start", "end", "finish", "top", "bottom", "car", "carpark", "car park", "trailhead"};
  for (unsigned i = 0; i < sizeof(P) / sizeof(P[0]); i++) if (strcmp(s, P[i]) == 0) return true;
  return false;
}
static int geoExact(const char* s) {   // a known name in this phrase, or -1
  char pd[80];
  snprintf(pd, sizeof(pd), " %s ", s);
  static GeoHit h;
  return geoFind(pd, 0, &h) ? h.ref : -1;
}
static int geoLonger(const char* s) {   // "noosa" -> the town "Noosa Heads", or -1
  int l = (int)strlen(s);
  if (l < 4) return -1;
  for (int i = 0; i < GEO_N; i++)
    if ((GM_TOWN & GM(GEO_PTS[i].kind)) && strncmp(GEO_PTS[i].key, s, l) == 0 && GEO_PTS[i].key[l] == ' ') return i;
  return -1;
}
// asks "Do you mean Noosa Heads?" and holds the question, with the full name put in, for !yes
static bool geoAskMean(HbOut* o, GeoMem* m, const char* pd, const char* s, uint32_t now) {
  int r = geoLonger(s);
  const char* at = strstr(pd, s);
  if (r < 0 || !at) return false;
  snprintf(m->pend, sizeof(m->pend), "%.*s%s%s", (int)(at - pd), pd, GEO_PTS[r].key, at + strlen(s));
  m->pend_at = now;
  hbMsg(o, "Do you mean %s? Send !yes or !no.", GEO_PTS[r].name);
  return true;
}

// returns messages written, 0 = not a location question
static int geoAnswer(const char* text, const char* name, uint32_t now, HbOut* o) {
  static char pd[260];
  geoNorm(text, pd, sizeof(pd));
  if (hbInjury(pd) || hbSafetyWins(pd, false)) return 0;
  GeoMem* m = geoMem(chatHash(name, (int)strlen(name)), now);
  if (!m) return 0;
  int words = hbWordCount(pd);
  if (words == 0) return 0;

  // "not Noosa, I meant Nerang": ask the last question again with the right name
  {
    const char* meant = strstr(pd, " meant ");
    if (strncmp(pd, " not ", 5) == 0 && meant) {
      const char* e = strstr(pd + 4, " i meant ");
      if (!e) e = meant;
      char bad[48], good[48];
      geoPhrase(pd + 5, e, bad, sizeof(bad));
      geoPhrase(meant + 7, pd + strlen(pd), good, sizeof(good));
      const char* at = bad[0] ? strstr(m->lastq, bad) : NULL;
      if (at && good[0]) {
        static char fixed[260];
        snprintf(fixed, sizeof(fixed), "%.*s%s%s", (int)(at - m->lastq), m->lastq, good, at + strlen(bad));
        int r = geoAnswer(fixed, name, now, o);
        if (r > 0) return r;
      }
      hbMsg(o, "Sorry about that. What would you like to know about %s?", good);
      return o->n;
    }
    if (words >= 3) snprintf(m->lastq, sizeof(m->lastq), "%s", pd);
  }
  // "walks at Tamborine" means the mountain, not the old locality below it
  if (hbHas(pd, "walk;walks;trail;trails;hike;hikes")) {
    static const char* const PRE[] = {" at tamborine ", " near tamborine ", " around tamborine ", " on tamborine "};
    for (int i = 0; i < 4; i++) {
      char* f = strstr(pd, PRE[i]);
      if (!f || strncmp(f + strlen(PRE[i]), "mountain", 8) == 0) continue;
      char* tam = strstr(f, "tamborine");
      if (strlen(pd) + 7 < sizeof(pd)) { memmove(tam + 6, tam, strlen(tam) + 1); memcpy(tam, "mount ", 6); }
    }
  }

  // just the name of a waterfall, lookout, cave or peak: say where it is (a walk, town or region of that name comes first)
  {
    char q[TRAILBOT_QUERY_MAX + 8];
    trailbotNorm(text, q, sizeof(q));
    const char* n = strncmp(q, "the ", 4) == 0 ? q + 4 : q;
    bool place = false;
    for (int i = 0; i < GEO_N && !place; i++) {
      int k = GEO_PTS[i].kind;
      place = (k == K_FALLS || k == K_LOOKOUT || k == K_CAVE || k == K_PEAK) && strcmp(GEO_PTS[i].key, n) == 0 && !geoUnnamed(i);
    }
    if (place && trailbotFindTrail(n) < 0) {
      for (unsigned i = 0; i < sizeof(TRAIL_TOWNS) / sizeof(TRAIL_TOWNS[0]) && place; i++)
        if (trailbotMatches(TRAIL_TOWNS[i].name, TRAIL_TOWNS[i].aliases, n)) place = false;
      for (unsigned i = 0; i < sizeof(TRAIL_REGIONS) / sizeof(TRAIL_REGIONS[0]) && place; i++)
        if (trailbotMatches(TRAIL_REGIONS[i].name, TRAIL_REGIONS[i].aliases, n)) place = false;
      if (place) snprintf(pd, sizeof(pd), " where is %s ", n);
    }
  }

  // ---- chat fixes ----
  if (hbHas(pd, "did you see my message;did you get my message;did you see my last message;did you get my last message")) {
    hbMsg(o, "No, sorry, can you please send it again?");
    return o->n;
  }
  if (strcmp(pd, " beauty ") == 0) { hbMsg(o, "Sorry, that just means great."); return o->n; }
  if (words <= 10 && hbHas(pd, "you misunderstood;you misunderstand;not what i asked;not what i meant;thats not what i")) {
    // "no you misunderstood, what's the second shortest ...": answer the question that follows
    int r = geoRankTrails(o, pd);
    if (r) return r;
    hbMsg(o, "Sorry about that. What did you mean?");
    return o->n;
  }
  {
    int r = geoRankTrails(o, pd);
    if (r) return r;
  }
  if (hbHas(pd, "openstreetmap;open street map;your sources;your data from;map data;your maps")) {
    hbMsg(o, "Map data (c) OpenStreetMap contributors, ODbL: openstreetmap.org/copyright");
    return o->n;
  }

  // ---- yes / no to "do you mean" ----
  static char again[200];
  int forced = -1;
  if (m->pend[0]) {
    bool live = now - m->pend_at < GEO_SAME_S;
    if (live && (strcmp(pd, " yes ") == 0 || strcmp(pd, " yes please ") == 0 || strcmp(pd, " yep ") == 0 || strcmp(pd, " yeah ") == 0)) {
      geoNorm(m->pend, again, sizeof(again));
      snprintf(pd, sizeof(pd), "%s", again);
      forced = m->last;
      m->last_at = now;
    } else if (live && (strcmp(pd, " no ") == 0 || strcmp(pd, " nope ") == 0)) {
      m->pend[0] = 0;
      hbMsg(o, "OK, which place do you mean?");
      return o->n;
    }
    m->pend[0] = 0;
  }

  // ---- !more and "the second one" ----
  bool listed = m->listn && now - m->list_at < GEO_SAME_S;
  if (listed && (strcmp(pd, " more ") == 0 || strcmp(pd, " list more ") == 0)) {
    if (m->shown >= m->listn) { hbMsg(o, "That's all of them."); return o->n; }
    geoSayList(o, m, "");
    return o->n;
  }
  if (listed && words <= 6 && hbHas(pd, "first one;second one;third one;the first;the second;the third")) {
    int k = hbHas(pd, "first") ? 0 : hbHas(pd, "second") ? 1 : 2;
    if (k < m->listn) {
      if (m->list[k] >= GEO_NOSTART) { hbMsg(o, "I don't have a confirmed start for %s.", geoName(m->list[k])); return o->n; }
      geoNote(m, m->list[k], now); geoSayWhere(o, m->list[k]); return o->n;
    }
  }

  // ---- "what's near -28.28, 152.69" ----
  {
    const char* p = strstr(text, "-2");
    float la, lo;
    if (p && sscanf(p, "%f%*[, ]%f", &la, &lo) == 2 && la < -20 && la > -40 && lo > 140 && lo < 160) {
      static float score[GEO_LIST];
      unsigned want = geoWanted(pd) ? geoWanted(pd) : GM_SEE;
      m->listn = 0;
      for (int i = 0; i < GEO_N; i++) {
        if (!(want & GM(GEO_PTS[i].kind))) continue;
        float d = geoKmLL(la, lo, GEO_PTS[i].lat * 1e-5f, GEO_PTS[i].lon * 1e-5f);
        if (d <= 20) geoAdd(m, score, i, d);
      }
      if (!m->listn) { hbMsg(o, "I don't know of anything within 20km of there."); return o->n; }
      m->shown = 0; m->list_at = now; m->from = -1;
      geoSayList(o, m, "Nearest to there: ");
      return o->n;
    }
  }

  bool q_start = hbHas(pd, "start;starts;start point;starting point;trailhead;location;located;where");
  bool q_where = hbHas(pd, "where;wheres;location;located;coordinates;gps");
  bool q_height = hbHas(pd, "how tall;how high;height;elevation");
  bool q_comp = hbHas(pd, "taller;higher") && !hbHas(pd, "taller than;higher than") ? true
              : (hbHas(pd, "taller than;higher than") && geoNumber(pd, "taller than;higher than") == 0);
  bool q_close = hbHas(pd, "closer;farther;further") && strstr(pd, " or ");
  bool q_between = hbHas(pd, "between");
  bool q_dist = hbHas(pd, "how far;distance");
  bool q_dir = hbHas(pd, "which way;what way;which direction;what direction");
  bool q_town = hbHas(pd, "what town;which town;nearest town;closest town;what suburb;which suburb");
  bool q_near = hbHas(pd, "near;nearby;around;close to;closest;nearest;within;to see;north of;south of;east of;west of;tallest;highest;suggest;"
                          "over;above;there");
  bool q_walks = hbHas(pd, "any hikes;any walks;any trails;walk to it;hike to it;walks to it;hikes to it;walk there;hikes there");
  bool q_follow = hbHas(pd, "what about;how about") || (strncmp(pd, " and ", 5) == 0 && words <= 5);
  int op = q_dist ? GO_DIST : q_dir ? GO_DIR : q_town ? GO_TOWN : q_height ? GO_HEIGHT : q_where ? GO_WHERE : GO_NONE;

  // ---- "I'm at Tallai" ----
  bool iam = (strncmp(pd, " im at ", 7) == 0 || strncmp(pd, " i am at ", 9) == 0) && words <= 7;

  unsigned prefer = q_height || q_comp ? (GM(K_PEAK) | GM(K_FALLS)) : (q_start && hbHas(pd, "start;starts;trailhead;start point"))
                  ? GM_TRAIL : (q_near || q_dist || q_dir) ? 0 : (GM(K_PEAK) | GM(K_FALLS));
  if (op == GO_WHERE && !hbHas(pd, "start;starts;trailhead;circuit;track;walk;trail;lookout")) prefer = GM(K_PEAK) | GM(K_FALLS);
  static GeoHit a, b, c;
  bool ha = geoFind(pd, prefer, &a);
  if (ha && a.ref >= GEO_TRAILREF && op == GO_WHERE && !hbHas(pd, "start;starts;trailhead;circuit;track;walk;trail")) {
    static GeoHit f;
    if (geoFind(pd, prefer, &f, -1, 0) && f.ref >= GEO_TRAILREF) {
      for (int i = 0; i < GEO_N; i++)
        if (GEO_PTS[i].kind == K_FALLS && geoAt(pd, GEO_PTS[i].key) >= 0 && (int)strlen(GEO_PTS[i].key) + 8 >= a.len) {
          a.ref = i; a.len = (int)strlen(GEO_PTS[i].key); a.at = geoAt(pd, GEO_PTS[i].key); a.same = 1;
          for (int j = i + 1; j < GEO_N; j++)
            if (strcmp(GEO_PTS[j].key, GEO_PTS[i].key) == 0 && geoKm(i, j) > 2.0f && a.same <= 3) a.other[a.same++ - 1] = j;
          break;
        }
    }
  }
  bool hb = ha && geoFind(pd, prefer, &b, a.at, a.len);
  bool hc = hb && (q_close) && [&]() {   // a third name, for "closer to X, A or B"
    static char rest[260];
    snprintf(rest, sizeof(rest), "%s", pd);
    memset(rest + a.at, '_', a.len);
    return geoFind(rest, prefer, &c, b.at, b.len);
  }();

  // "from X to Y" / "between X and Y": both must be known, never filled in from memory
  if (q_dist || q_dir) {
    const char* f = strstr(pd, " from ");
    const char* sep = " to ";
    int skip = 6;
    if (!f) { f = strstr(pd, " between "); sep = " and "; skip = 9; }
    const char* t = f ? strstr(f + skip, sep) : NULL;
    if (t) {
      char p1[48], p2[48];
      geoPhrase(f + skip, t, p1, sizeof(p1));
      geoPhrase(t + strlen(sep), pd + strlen(pd), p2, sizeof(p2));
      if (p1[0] && p2[0] && !geoPronoun(p1) && !geoPronoun(p2)) {
        int r1 = geoExact(p1), r2 = geoExact(p2);
        // only when one side is clearly a place: other wording is left to the rest of the bot
        bool places = r1 >= 0 || r2 >= 0 || geoLonger(p1) >= 0 || geoLonger(p2) >= 0;
        char t1[52], t2[52];
        snprintf(t1, sizeof(t1), " %s ", p1);
        snprintf(t2, sizeof(t2), " %s ", p2);
        bool walk = (r1 < 0 && geoTrailNamed(t1) >= 0) || (r2 < 0 && geoTrailNamed(t2) >= 0);
        if ((r1 < 0 || r2 < 0) && places && !walk) {
          const char* bad = r1 < 0 ? p1 : p2;
          if (!geoAskMean(o, m, pd, bad, now)) {
            char cap[48];
            snprintf(cap, sizeof(cap), "%s", bad);
            for (int i = 0; cap[i]; i++) if (i == 0 || cap[i - 1] == ' ') cap[i] = (char)toupper((unsigned char)cap[i]);
            hbMsg(o, "%s isn't in my map, so I can't work out that distance.", cap);
          }
          return o->n;
        }
        if (r1 >= 0 && r2 >= 0) {
        geoNote(m, r2, now);
        m->from = r1;
        m->op = (uint8_t)op;
        geoSayDist(o, r2, r1, q_dir);
        return o->n;
        }
      }
    }
  }

  // "where is Noosa?": a name the map doesn't have is said so, never answered with a list of walks
  if (op == GO_WHERE && !ha && geoTrailNamed(pd) < 0) {
    const char* w = strstr(pd, " where is ");
    int skip = 10;
    if (!w) { w = strstr(pd, " wheres "); skip = 8; }
    if (w) {
      char p1[48];
      geoPhrase(w + skip, pd + strlen(pd), p1, sizeof(p1));
      if (geoAskMean(o, m, pd, p1, now)) return o->n;
      for (unsigned i = 0; i < sizeof(TRAIL_TOWNS) / sizeof(TRAIL_TOWNS[0]); i++) {
        char key[64];
        geoNorm(TRAIL_TOWNS[i].name, key, sizeof(key));
        char pp[52];
        snprintf(pp, sizeof(pp), " %s ", p1);
        if (strcmp(pp, key) == 0) { hbMsg(o, "I don't have a map location for %s.", TRAIL_TOWNS[i].name); return o->n; }
      }
    }
  }

  // "how far is Noosa?": offer the full name
  if (q_dist && !ha && strncmp(pd, " how far is ", 12) == 0) {
    char p1[48];
    geoPhrase(pd + 12, pd + strlen(pd), p1, sizeof(p1));
    if (geoAskMean(o, m, pd, p1, now)) return o->n;
  }

  // "which is closer to North Tamborine?" re-sorts the list just given
  if (listed && m->listn > 1 && ha && !hb && hbHas(pd, "which") && hbHas(pd, "closer;closest;nearest")) {
    static float score[GEO_LIST];
    int16_t old[GEO_LIST];
    int n = m->listn;
    memcpy(old, m->list, sizeof(old));
    m->listn = 0;
    for (int i = 0; i < n; i++) geoAdd(m, score, old[i], old[i] >= GEO_NOSTART ? 1e9f : geoKm(a.ref, old[i]));
    m->shown = 0;
    m->from = a.ref;
    m->list_at = now;
    char head[80];
    snprintf(head, sizeof(head), "Closest to %s: ", geoName(a.ref));
    geoSayList(o, m, head);
    return o->n;
  }

  // what kind of thing is asked for: the words of the names themselves don't count ("Mount Barney West Peak" is not "peaks")
  static char bare[260];
  snprintf(bare, sizeof(bare), "%s", pd);
  if (ha) memset(bare + a.at, '_', a.len);
  if (hb) memset(bare + b.at, '_', b.len);
  unsigned want = geoWanted(bare);

  // a trail named (for its start)
  int trail = -1;
  if (op == GO_WHERE || hbHas(pd, "start;starts;trailhead;start point")) trail = geoTrailNamed(pd);
  if (trail >= 0) {
    char key[64];
    geoNorm(TRAILS[trail].name, key, sizeof(key));
    if (!ha || (strstr(pd, key) && (int)strlen(key) - 2 >= a.len) || hbHas(pd, "start;starts;trailhead;on the mountain")) {
      int s = geoStartOf(TRAILS[trail].name);
      if (s >= 0) { geoNote(m, s, now); geoSayStart(o, s); return o->n; }
      if (hbHas(pd, "start;starts;trailhead;on the mountain") || !ha) {
        hbMsg(o, "I don't have a confirmed start for %s.", TRAILS[trail].name);
        return o->n;
      }
    }
  }

  if (iam) {
    if (!ha) return 0;
    m->me = a.ref;
    m->me_at = now;
    hbMsg(o, "Noted, you're at %s. Ask what's near me.", geoName(a.ref));
    return o->n;
  }
  bool me_ok = m->me >= 0 && now - m->me_at < 4 * 3600u;
  if (hbHas(pd, "near me;from me;from here;near here")) {
    if (!me_ok) {
      if (!ha && (q_near || q_dist)) { hbMsg(o, "Where are you? Send !I'm at <place>."); return o->n; }
      return 0;
    }
    if (ha && (q_dist || q_dir)) { geoSayDist(o, a.ref, m->me, q_dir); geoNote(m, a.ref, now); return o->n; }
    return geoNear(o, m, m->me, want ? want : GM_SEE, pd, now);
  }

  // two mountains or falls compared
  if (q_comp) {
    if (ha && hb) {
      int x = a.ref, y = b.ref;
      char hx[24], hy[24];
      geoHeight(x, hx, sizeof(hx));
      geoHeight(y, hy, sizeof(hy));
      geoNote(m, x, now);
      geoNote(m, y, now);
      if (!hx[0] || !hy[0]) { geoSayHeight(o, x); geoSayHeight(o, y); return o->n; }
      if (GEO_PTS[x].h < GEO_PTS[y].h) { int t = x; x = y; y = t; }
      hbMsg(o, "%s (%dm) is %dm higher than %s (%dm).", geoName(x), GEO_PTS[x].h, GEO_PTS[x].h - GEO_PTS[y].h, geoName(y), GEO_PTS[y].h);
      return o->n;
    }
    if (ha && (strstr(pd, " or ") || strstr(pd, " than "))) {
      char u[48];
      geoUnknownSide(pd, &a, u, sizeof(u));
      if (u[0] && !hbHas(pd, "it;that")) {
        hbMsg(o, "I don't know %s.", u);
        geoNote(m, a.ref, now);
        geoSayHeight(o, a.ref);
        return o->n;
      }
    }
    // "which is taller?" (the last two) or "is it taller than Barney?"
    int x = ha ? a.ref : m->prev, y = m->last;
    if (x >= 0 && y >= 0 && x != y && now - m->last_at < GEO_SAME_S) {
      if (x >= GEO_TRAILREF || y >= GEO_TRAILREF || GEO_PTS[x].h <= 0 || GEO_PTS[y].h <= 0) { geoSayHeight(o, x); geoSayHeight(o, y); return o->n; }
      if (GEO_PTS[x].h < GEO_PTS[y].h) { int t = x; x = y; y = t; }
      hbMsg(o, "%s (%dm) is %dm higher than %s (%dm).", geoName(x), GEO_PTS[x].h, GEO_PTS[x].h - GEO_PTS[y].h, geoName(y), GEO_PTS[y].h);
      return o->n;
    }
    return 0;
  }

  if (q_close && ha && hb && hc) {   // the first name said is the reference point
    int r[3] = {a.ref, b.ref, c.ref}, at[3] = {a.at, b.at, c.at};
    for (int i = 0; i < 2; i++)
      for (int j = i + 1; j < 3; j++)
        if (at[j] < at[i]) { int t = at[i]; at[i] = at[j]; at[j] = t; t = r[i]; r[i] = r[j]; r[j] = t; }
    float d1 = geoKm(r[0], r[1]), d2 = geoKm(r[0], r[2]);
    bool far = hbHas(pd, "farther;further");
    bool first = far ? d1 > d2 : d1 < d2;
    char s1[12], s2[12];
    geoFmtKm(first ? d1 : d2, s1, sizeof(s1));
    geoFmtKm(first ? d2 : d1, s2, sizeof(s2));
    hbMsg(o, "%s is %s to %s: %s, against %s for %s (straight line).", geoName(r[first ? 1 : 2]), far ? "farther" : "closer",
          geoName(r[0]), s1, s2, geoName(r[first ? 2 : 1]));
    return o->n;
  }

  if (q_between && ha && hb) return geoBetween(o, m, a.ref, b.ref, want ? want : (GM_TOWN | GM_SEE), now);

  if ((q_dist || q_dir) && ha && hb) {   // "how far is X from Y": what follows "from"/"of" is the start
    const char* f = strstr(pd, " from ");
    if (!f && q_dir) f = strstr(pd, " of ");
    int fa = f ? (int)(f - pd) : -1;
    int from = a.ref, to = b.ref;
    bool a_from = fa >= 0 ? (a.at > fa && (b.at < fa || a.at < b.at)) : a.at < b.at;
    if (!a_from) { from = b.ref; to = a.ref; }
    geoNote(m, to, now);
    m->from = from;
    m->op = (uint8_t)op;
    geoSayDist(o, to, from, q_dir);
    return o->n;
  }

  // "how far is it from Tallai?"
  if ((q_dist || q_dir) && ha && !hb && hbHas(pd, "it;that;there") && m->last >= 0 && m->last != a.ref) {
    const char* f = strstr(pd, " from ");
    if (!f) f = strstr(pd, " of ");
    if (f && a.at > (int)(f - pd)) {
      uint32_t age = now - m->last_at;
      if (age < GEO_SAME_S || forced >= 0) {
        m->from = a.ref;
        m->op = (uint8_t)op;
        geoSayDist(o, m->last, a.ref, q_dir);
        return o->n;
      }
      if (age < GEO_ASK_S) {
        snprintf(m->pend, sizeof(m->pend), "%s", text);
        m->pend_at = now;
        hbMsg(o, "Do you mean %s? Send !yes or !no.", geoName(m->last));
        return o->n;
      }
      hbMsg(o, "What place are you referring to?");
      return o->n;
    }
  }

  // ---- anything else needs one thing: named, or "it" ----
  bool it = hbHas(pd, "it;that;there;its;one") || forced >= 0;
  bool asks = op != GO_NONE || (q_near && (want || q_walks)) || q_walks || (q_start && it);
  int ref = forced >= 0 && !ha ? forced : ha ? a.ref : -1;

  if (q_follow && ha && m->op && now - m->last_at < GEO_SAME_S) {   // "and Mount Maroon?"
    op = m->op;
    asks = true;
  }

  if (ref < 0 && asks && (it || q_walks) && m->last >= 0) {
    uint32_t age = now - m->last_at;
    if (age < GEO_SAME_S) ref = m->last;
    else if (age < GEO_ASK_S) {
      snprintf(m->pend, sizeof(m->pend), "%s", text);
      m->pend_at = now;
      hbMsg(o, "Do you mean %s? Send !yes or !no.", geoName(m->last));
      return o->n;
    } else {
      hbMsg(o, "What place are you referring to?");
      return o->n;
    }
  }

  if (ref >= 0 && asks) {
    // "waterfalls near Mudgeeraba", "closest peak to Tallai", "what is there to see near Uki"
    if (q_walks && (geoKind(ref) == K_PEAK || geoKind(ref) == K_FALLS)) {
      int before = o->n;
      geoNear(o, m, ref, GM_TRAIL, " within 5 ", now);
      geoNote(m, ref, now);
      return o->n > before ? o->n : 0;
    }
    if (q_near && want && !q_town) {
      if ((want & GM_TRAIL) && ha) {   // areas the walk lists already cover are left to them
        for (unsigned i = 0; i < sizeof(TRAIL_REGIONS) / sizeof(TRAIL_REGIONS[0]); i++) {
          char key[64];
          geoNorm(TRAIL_REGIONS[i].name, key, sizeof(key));
          if (strstr(pd, key)) return 0;
        }
        for (unsigned i = 0; i < sizeof(TRAIL_TOWNS) / sizeof(TRAIL_TOWNS[0]); i++) {
          char key[64];
          geoNorm(TRAIL_TOWNS[i].name, key, sizeof(key));
          if (strstr(pd, key)) return 0;
        }
      }
      return geoNear(o, m, ref, want, pd, now);
    }
    if (op == GO_NONE) return 0;
    if (ha && a.same > 1 && forced < 0) {   // the same name in more than one place
      float km;
      m->listn = 0;
      m->list[m->listn++] = (int16_t)a.ref;
      for (int i = 0; i < a.same - 1 && i < 3; i++) m->list[m->listn++] = (int16_t)a.other[i];
      m->list_at = now;
      m->shown = m->listn;
      char s[240];
      int l = snprintf(s, sizeof(s), "Which %s? ", geoName(a.ref));
      for (int i = 0; i < m->listn; i++) {
        int t = geoNearestTown(m->list[i], &km);
        l += snprintf(s + l, sizeof(s) - l, "%s%d. near %s", i ? ", " : "", i + 1, t >= 0 ? GEO_PTS[t].name : "?");
        if (l >= (int)sizeof(s) - 1) break;
      }
      hbMsg(o, "%s. Say the first one, the second one...", s);
      return o->n;
    }
    int was = (now - m->last_at < GEO_SAME_S) ? m->last : -1;
    geoNote(m, ref, now);
    m->op = (uint8_t)op;
    switch (op) {
      case GO_WHERE:
        geoSayWhere(o, ref);
        if (strncmp(geoName(ref), "Mount Cougal ", 13) == 0 && !geoSaidSide(text)) {
          for (int i = 0; i < GEO_N; i++)
            if (i != ref && GEO_PTS[i].kind == K_PEAK && strncmp(GEO_PTS[i].name, "Mount Cougal ", 13) == 0) geoSayWhere(o, i);
        }
        break;
      case GO_HEIGHT: geoSayHeight(o, ref); break;
      case GO_TOWN: {
        float km;
        int t = geoNearestTown(ref, &km);
        if (t >= 0) geoSayDist(o, ref, t, false);
        break;
      }
      case GO_DIST:
      case GO_DIR: {
        int from = me_ok ? m->me : m->from;
        if (from < 0 || from == ref) {   // "how far is Barney": from where?
          if (ref >= GEO_TRAILREF || geoTrailNamed(pd) >= 0) return 0;
          if (was >= 0 && was != ref && was < GEO_TRAILREF) {
            char k1[64], k2[64];
            geoNorm(geoName(was), k1, sizeof(k1));
            geoNorm(geoName(ref), k2, sizeof(k2));
            snprintf(m->pend, sizeof(m->pend), "how far from%sto%s", k1, k2);
            m->pend_at = now;
            hbMsg(o, "From %s? Send !yes or !no.", geoName(was));
          } else hbMsg(o, "From where? Send !I'm at <place>, or name both places.");
        } else geoSayDist(o, ref, from, op == GO_DIR);
        break;
      }
    }
    return o->n;
  }

  // a name mentioned in passing is what "it" means next
  int t = geoTrailNamed(pd);
  char tk[64] = "";
  if (t >= 0) geoNorm(TRAILS[t].name, tk, sizeof(tk));
  if (t >= 0 && strstr(pd, tk) && geoStartOf(TRAILS[t].name) >= 0) geoNote(m, geoStartOf(TRAILS[t].name), now);
  else if (!ha && words >= 4 && !it && m->last >= 0 && now - m->last_at < GEO_SAME_S) m->last_at = now - GEO_SAME_S;
  else if (ha && a.len >= 6 && (geoKind(a.ref) == K_PEAK || geoKind(a.ref) == K_FALLS)) geoNote(m, a.ref, now);

  if (ha && t < 0 && a.ref < GEO_TRAILREF && a.len >= 10 && words <= hbWordCount(GEO_PTS[a.ref].key) + 1 &&
      (geoKind(a.ref) == K_LOOKOUT || geoKind(a.ref) == K_CAVE) && !hbHas(pd, "at;love;loved;nice;great")) {
    geoNote(m, a.ref, now);
    geoSayWhere(o, a.ref);
    return o->n;
  }
  if (hbHas(pd, "tips;any tips;advice") && ha) {
    hbMsg(o, "Take water, check the weather and park closures, and tell someone your plan. Send !trails near %s for the list.", geoName(a.ref));
    return o->n;
  }
  return 0;
}

static int geoReply(const char* text, const char* name, uint32_t now, HbOut* o) {
  int n = geoAnswer(text, name, now, o);
  if (n <= 0) {
    GeoMem* m = geoMem(chatHash(name, (int)strlen(name)), now);
    if (m) m->listn = 0;
  }
  return n;
}
