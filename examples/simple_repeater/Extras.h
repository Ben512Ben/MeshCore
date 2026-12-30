// Extras.h: rivers, animal sounds, peak comparisons, running times, pace, walk follow-ups and plain animal words.
// Included by HikeBot.h just above the reply entry point (it uses HikeBot's own types and helpers).
#pragma once

struct XRiver { const char* name; int km; bool nr; const char* from; const char* to; const char* towns; };
// km 0 = not known. Creeks are the ones on popular walks.
static const XRiver XRIVERS[] = {
  {"Brisbane", 344, false, "Mount Stanley", "Moreton Bay", "brisbane;ipswich;esk;fernvale"},
  {"Mary", 291, false, "the Conondale Range", "Great Sandy Strait", "gympie;maryborough;kenilworth;conondale"},
  {"Logan", 184, false, "the McPherson Range", "southern Moreton Bay", "logan;beaudesert;jimboomba;beenleigh"},
  {"Albert", 102, false, "the McPherson Range", "the Logan River", "beaudesert;beenleigh"},
  {"Coomera", 80, false, "the Lamington area", "the Broadwater", "coomera;oxenford;gold coast"},
  {"Mooloolah", 70, false, "the Maleny area", "Mooloolaba", "mooloolaba;mooloolah"},
  {"Nerang", 62, false, "the Gold Coast hinterland", "the Broadwater", "nerang;gold coast;southport"},
  {"Noosa", 60, false, "the Great Sandy area", "Noosa Heads", "noosa;tewantin"},
  {"Maroochy", 26, false, "the Blackall Range foothills", "Maroochydore", "maroochydore;yandina;nambour"},
  {"Pine", 0, false, "the D'Aguilar Range", "Bramble Bay", "strathpine;petrie"},
  {"Clarence", 394, true, "the Border Ranges", "the sea at Yamba", "grafton;yamba;iluka;maclean"},
  {"Wilsons", 131, true, "Nightcap National Park", "the Richmond River at Coraki", "lismore"},
  {"Tweed", 78, true, "the ranges around Wollumbin", "the sea at Tweed Heads", "murwillumbah;tweed heads;uki"},
  {"Brunswick", 34, true, "the Mount Jerusalem area", "Brunswick Heads", "mullumbimby;brunswick heads"},
  {"Richmond", 0, true, "the McPherson Range", "the sea at Ballina", "ballina;casino;kyogle;lismore;woodburn"},
};
#define XRIVER_N ((int)(sizeof(XRIVERS) / sizeof(XRIVERS[0])))
struct XCreek { const char* name; const char* where; };
static const XCreek XCREEKS[] = {
  {"Obi Obi Creek", "runs from the Maleny area through Kondalilla country to the Mary River"},
  {"Booloumba Creek", "is in Conondale National Park and flows to the Mary River"},
  {"Christmas Creek", "rises in Lamington National Park and flows to the Logan River"},
  {"Currumbin Creek", "runs from the Gold Coast hinterland to the sea at Currumbin"},
  {"Tallebudgera Creek", "runs from the Springbrook area to the sea at Burleigh"},
  {"Enoggera Creek", "runs from D'Aguilar National Park through Brisbane to Breakfast Creek"},
};

// one description per call, used both ways. keys = the sounds people describe
struct XCall { const char* animal; const char* say; const char* keys; };
static const XCall XCALLS[] = {
  {"Scarlet-sided banjo frog", "a hollow bonk or plonk, like a plucked banjo string", "bonk;bonking;plonk;plonking;banjo;pobblebonk"},
  {"Striped marsh frog", "a single sharp tok, like a tennis ball being hit", "tok;tock;tennis ball"},
  {"Peron's tree frog", "a long, cackling rattle", "cackle;cackling;rattle"},
  {"Eastern dwarf tree frog", "a high, insect-like buzzing creak", "buzz;buzzing;creak"},
  {"Common eastern froglet", "a repeated cricket-like crik", "crick;crik;clicking"},
  {"Green tree frog", "a deep, repeated crawk", "crawk;deep croak"},
  {"Stony creek frog", "a soft, purring rattle", "purr;purring"},
  {"Koala", "a loud, deep, snoring bellow", "bellow;bellowing;snore;snoring;grunt;grunting"},
  {"Bush stone-curlew", "an eerie, rising wail at night", "wail;wailing;scream;screaming;eerie"},
  {"Southern boobook", "a two-note boo-book", "boobook;boo book;mopoke"},
  {"Powerful owl", "a slow, deep woo-hoo", "woo hoo;hoot;hooting;deep hoot"},
  {"Eastern barn owl", "a harsh, hissing screech", "screech;screeching"},
  {"Eastern koel", "a loud, rising coo-ee, over and over", "coo ee;cooee;koel"},
  {"Yellow-bellied glider", "a loud shriek ending in a gurgle", "shriek;gurgle;scream;screaming"},
  {"Sugar glider", "a small, repeated yapping bark", "yap;yapping"},
  {"Common brushtail possum", "throaty coughs, hisses and growls", "hiss;hissing;cough;coughing;growl"},
  {"Dingo", "a long howl rather than a bark", "howl;howling"},
  {"Asian house gecko", "a quick chuck-chuck-chuck chirp", "chirp;chirping;chuck"},
  {"Laughing kookaburra", "a rolling laugh, mostly at dawn and dusk", "laugh;laughing"},
  {"Eastern whipbird", "a long whistle ending in a whip crack", "whip;whipcrack;crack;cracking"},
  {"Green catbird", "a yowl like a cat or a crying baby", "crying baby;baby crying;cat;meow;yowl"},
  {"Bell miner", "a clear, bell-like tink", "tink;bell;ping"},
  {"Noisy pitta", "a whistled walk to work", "walk to work"},
  {"Wompoo fruit dove", "a deep wollack-a-woo", "wompoo;wollack"},
  {"Pied currawong", "a ringing curra-wong", "currawong"},
  {"Australian magpie", "a rich, warbling carol", "carol;warble;warbling"},
  {"Whistling kite", "a falling whistle followed by quick rising notes", "whistle;whistling"},
  {"Yellow-tailed black cockatoo", "a drawn-out, creaky wail", "wail;wailing;creaky"},
  {"Spotted dove", "a soft, repeated coo", "coo;cooing"},
};
#define XCALL_N ((int)(sizeof(XCALLS) / sizeof(XCALLS[0])))

struct XMem { uint16_t id; int8_t town, region, river; int16_t peak, peak2; uint32_t place_at, river_at, peak_at; char grade[10], size[8], feat[12], km[24]; };
static XMem g_xmem[12];
static int g_xnext = 0;
static XMem* xMem(uint16_t id) {
  for (int i = 0; i < 12; i++) if (g_xmem[i].id == id) return &g_xmem[i];
  XMem* m = &g_xmem[g_xnext];
  g_xnext = (g_xnext + 1) % 12;
  *m = {id, -1, -1, -1, -1, -1, 0, 0, 0, "", "", "", ""};
  return m;
}
#define X_FRESH 1800u

static bool xSame(const char* a, const char* b) {   // names compared after normalising
  char x[64], y[64];
  trailbotNorm(a, x, sizeof(x));
  trailbotNorm(b, y, sizeof(y));
  return strcmp(x, y) == 0;
}

static int xRivers(XMem* m, const char* q, const char* pd, uint32_t now, HbOut* o) {
  int sp = wildMentionSpecies(pd);
  if (sp >= 0) return 0;   // "the Mary River turtle" is about the turtle
  int found[2] = {-1, -1}, pos[2], nf = 0;
  bool word = hbHas(pd, "river;rivers;creek;creeks");
  for (int i = 0; i < XRIVER_N; i++) {
    char n[24], k[40];
    trailbotNorm(XRIVERS[i].name, n, sizeof(n));
    snprintf(k, sizeof(k), " %s ", n);
    const char* at = strstr(pd, k);
    if (at && nf < 2) { found[nf] = i; pos[nf] = (int)(at - pd); nf++; }
  }
  bool longest = hbHas(pd, "longest;biggest"), shortest = hbHas(pd, "shortest;smallest");
  bool len = hbHas(pd, "how long;length;how many km"), from = hbHas(pd, "start;starts;source;begin;begins;rise;rises");
  bool to = hbHas(pd, "end;ends;finish;mouth;flow;flows;end up;ends up"), longer = hbHas(pd, "longer;shorter");
  bool follow = m->river >= 0 && now - m->river_at < X_FRESH && hbHas(pd, "it;that river;that one");
  for (unsigned i = 0; i < sizeof(XCREEKS) / sizeof(XCREEKS[0]); i++) {
    char n[32];
    trailbotNorm(XCREEKS[i].name, n, sizeof(n));
    if (strstr(q, n) && (from || to || len || hbHas(pd, "where;about"))) {
      if (len) hbMsg(o, "I don't have a length for %s.", XCREEKS[i].name);
      else hbMsg(o, "%s %s.", XCREEKS[i].name, XCREEKS[i].where);
      return o->n;
    }
  }
  if (hbHas(pd, "rivers") && hbHas(pd, "near;around;in")) {
    char list[160] = "";
    int l = 0;
    for (int i = 0; i < XRIVER_N; i++)
      if (hbHas(pd, XRIVERS[i].towns) && l < (int)sizeof(list) - 1)
        l += snprintf(list + l, sizeof(list) - l, "%s%s", l ? ", " : "", XRIVERS[i].name);
    if (l) { hbMsg(o, "Rivers there: %s.", list); return o->n; }
  }
  if (word && (longest || shortest)) {
    bool nr = hbHas(pd, "northern rivers;nsw;new south wales"), seq = hbHas(pd, "seq;south east queensland;southeast queensland;queensland;qld");
    int best = -1;
    for (int i = 0; i < XRIVER_N; i++) {
      const XRiver& r = XRIVERS[i];
      if (!r.km || (nr && !r.nr) || (seq && r.nr)) continue;
      if (best < 0 || (longest ? r.km > XRIVERS[best].km : r.km < XRIVERS[best].km)) best = i;
    }
    m->river = (int8_t)best;
    m->river_at = now;
    hbMsg(o, "The %s I have%s is the %s River, about %dkm.", longest ? "longest" : "shortest",
          nr ? " in the Northern Rivers" : seq ? " in SEQ" : "", XRIVERS[best].name, XRIVERS[best].km);
    return o->n;
  }
  if (nf == 2 && (longer || word)) {
    const XRiver &a = XRIVERS[found[0]], &b = XRIVERS[found[1]];
    if (!a.km || !b.km) hbMsg(o, "I don't have a length for the %s, so I can't compare them.", !a.km ? a.name : b.name);
    else {
      const XRiver &hi = a.km >= b.km ? a : b, &lo = a.km >= b.km ? b : a;
      hbMsg(o, "The %s (about %dkm) is %dkm longer than the %s (%dkm).", hi.name, hi.km, hi.km - lo.km, lo.name, lo.km);
    }
    return o->n;
  }
  int i = nf && (word || longer) ? found[0] : follow && (len || from || to) ? m->river : -1;
  if (i < 0) return 0;
  const XRiver& r = XRIVERS[i];
  m->river = (int8_t)i;
  m->river_at = now;
  if (len) {
    if (r.km) hbMsg(o, "The %s River is about %dkm long.", r.name, r.km);
    else hbMsg(o, "I don't have a reliable length for the %s River.", r.name);
  } else if (from) hbMsg(o, "The %s River starts in %s.", r.name, r.from);
  else if (to) hbMsg(o, "The %s River ends at %s.", r.name, r.to);
  else if (r.km) hbMsg(o, "%s River: about %dkm, from %s to %s.", r.name, r.km, r.from, r.to);
  else hbMsg(o, "%s River: from %s to %s. Length not known to me.", r.name, r.from, r.to);
  return o->n;
}

static int xSounds(const char* pd, HbOut* o) {
  bool noise = hbHas(pd, "sound;sounds;noise;call;calls");
  bool by_animal = noise && hbHas(pd, "what does;what sound does;what noise does;what sound is made by;what call does;how does");
  if (by_animal) {
    int sp = wildMentionSpecies(pd);
    for (int i = 0; i < XCALL_N; i++)
      if ((sp >= 0 && xSame(XCALLS[i].animal, WILDLIFE[sp].name)) || hbHas(pd, XCALLS[i].keys)) {
        if (sp >= 0 && !xSame(XCALLS[i].animal, WILDLIFE[sp].name)) continue;
        hbMsg(o, "%s: %s.", XCALLS[i].animal, XCALLS[i].say);
        return o->n;
      }
    // a plain word ("koala", "kookaburra", "magpie") that is the last word of one of the callers
    for (int i = 0; i < XCALL_N; i++) {
      char n[48], k[52];
      trailbotNorm(XCALLS[i].animal, n, sizeof(n));
      const char* last = strrchr(n, ' ');
      snprintf(k, sizeof(k), " %s ", last ? last + 1 : n);
      if (strstr(pd, k)) { hbMsg(o, "%s: %s.", XCALLS[i].animal, XCALLS[i].say); return o->n; }
    }
    if (sp >= 0) { hbMsg(o, "I don't have a call recorded for the %s.", WILDLIFE[sp].name); return o->n; }
    return 0;
  }
  // by the sound
  if (!hbHas(pd, "what;which;who")) return 0;
  bool asks = noise || hbHas(pd, "makes;make;making;goes") || hbHas(pd, "what bird;what frog;what animal;which bird;which frog;which animal");
  if (!asks) return 0;
  bool frog = hbHas(pd, "frog"), bird = hbHas(pd, "bird");
  char list[180] = "";
  int l = 0, n = 0, one = -1;
  for (int i = 0; i < XCALL_N; i++) {
    if (!hbHas(pd, XCALLS[i].keys)) continue;
    int sp = -1;
    for (int k = 0; k < WILD_COUNT; k++) if (xSame(WILDLIFE[k].name, XCALLS[i].animal)) { sp = k; break; }
    int cat = sp >= 0 ? WILDLIFE[sp].cat : -1;
    if (hbHas(pd, "night") && strcmp(XCALLS[i].animal, "Yellow-tailed black cockatoo") == 0) continue;
    if (frog && cat != 8) continue;
    if (bird && !(cat >= 2 && cat <= 5) && cat != 14 && cat != 29 && cat != 30) continue;
    one = i;
    n++;
    if (l < (int)sizeof(list) - 1) l += snprintf(list + l, sizeof(list) - l, "%s%s", l ? " or " : "", XCALLS[i].animal);
  }
  if (n == 1) hbMsg(o, "Likely the %s: %s.", XCALLS[one].animal, XCALLS[one].say);
  else if (n > 1) hbMsg(o, "Could be: %s.", list);
  return o->n;
}

static int xPeakIn(const char* q, int* second) {   // up to two peaks named, in the order said
  int a = -1, b = -1, pa = 999, pb = 999;
  for (unsigned i = 0; i < sizeof(PEAKS) / sizeof(PEAKS[0]); i++) {
    const char* p = PEAKS[i].keys;
    int at = -1;
    while (*p && at < 0) {
      const char* e = strchr(p, ';');
      int len = e ? (int)(e - p) : (int)strlen(p);
      char k[48];
      snprintf(k, sizeof(k), "%.*s", len, p);
      const char* f = ctxFind(q, k) ? strstr(q, k) : NULL;
      if (f) at = (int)(f - q);
      p = e ? e + 1 : p + len;
    }
    if (at < 0) continue;
    if (at < pa) { b = a; pb = pa; a = (int)i; pa = at; }
    else if (at < pb) { b = (int)i; pb = at; }
  }
  *second = b;
  return a;
}

static int xPeaks(XMem* m, const char* q, const char* pd, uint32_t now, HbOut* o) {
  int b, a = xPeakIn(q, &b);
  const int N = (int)(sizeof(PEAKS) / sizeof(PEAKS[0]));
  bool fresh = m->peak >= 0 && now - m->peak_at < X_FRESH;
  bool cmp = hbHas(pd, "higher;taller;lower;bigger;compare;versus;vs");
  if (cmp && a >= 0 && b < 0 && fresh && m->peak != a) { b = a; a = m->peak; }   // "is Mt Cordeaux higher?"
  if (fresh && !cmp && a >= 0 && b < 0 && hbHas(pd, "what about;how about")) { b = a; a = m->peak; cmp = true; }
  if (fresh && a < 0 && m->peak2 >= 0 && hbHas(pd, "how much higher;how much taller;how much lower;difference")) { a = m->peak; b = m->peak2; cmp = true; }
  if (cmp && a >= 0 && b >= 0) {
    const Peak &x = PEAKS[a].m >= PEAKS[b].m ? PEAKS[a] : PEAKS[b], &y = PEAKS[a].m >= PEAKS[b].m ? PEAKS[b] : PEAKS[a];
    hbMsg(o, "%s (%dm) is %dm higher than %s (%dm).", x.name, x.m, x.m - y.m, y.name, y.m);
    m->peak = (int16_t)a;
    m->peak2 = (int16_t)b;
    m->peak_at = now;
    return o->n;
  }
  bool many = hbHas(pd, "peaks;mountains;mounts;summits;peak;mountain");
  if (many && hbHas(pd, "lowest;smallest")) {
    int lo = 0;
    for (int i = 1; i < N; i++) if (PEAKS[i].m < PEAKS[lo].m) lo = i;
    hbMsg(o, "The lowest on my list is %s at %dm.", PEAKS[lo].name, PEAKS[lo].m);
    return o->n;
  }
  bool over = hbHas(pd, "over;above;more than;higher than;taller than"), under = hbHas(pd, "under;below;less than;lower than");
  if (many && (over || under)) {
    const char* d = q;
    while (*d && !isdigit((unsigned char)*d)) d++;
    int v = atoi(d);
    if (v <= 0) return 0;
    char list[200] = "";
    int l = 0, total = 0, shown = 0;
    const PeakArea* area = NULL;
    for (unsigned i = 0; i < sizeof(PEAK_AREAS) / sizeof(PEAK_AREAS[0]); i++)
      if (hbHas(pd, PEAK_AREAS[i].places)) { area = &PEAK_AREAS[i]; break; }
    if (area) {
      for (int i = 0; i < 3; i++) {
        const char* sp = strrchr(area->top[i], ' ');
        int h = sp ? atoi(sp + 1) : 0;
        if (over ? h > v : h < v) l += snprintf(list + l, sizeof(list) - l, "%s%s", l ? ", " : "", area->top[i]);
      }
      if (l) hbMsg(o, "From the top three %s: %s.", area->where, list);
      else hbMsg(o, "None of the top three %s is %s %dm.", area->where, over ? "over" : "under", v);
      return o->n;
    }
    if (hbHas(pd, "near;around")) return 0;
    int prev = 100000;
    for (int i = 0; i < N; i++) if (over ? PEAKS[i].m > v : PEAKS[i].m < v) total++;
    while (shown < 6 && l < (int)sizeof(list) - 40) {   // tallest first
      int top = -1;
      for (int i = 0; i < N; i++)
        if ((over ? PEAKS[i].m > v : PEAKS[i].m < v) && PEAKS[i].m < prev && (top < 0 || PEAKS[i].m > PEAKS[top].m)) top = i;
      if (top < 0) break;
      prev = PEAKS[top].m;
      l += snprintf(list + l, sizeof(list) - l, "%s%s %dm", l ? ", " : "", PEAKS[top].name, PEAKS[top].m);
      shown++;
    }
    if (!total) hbMsg(o, "I have no peaks %s %dm.", over ? "over" : "under", v);
    else hbMsg(o, "%d peaks %s %dm, including: %s.", total, over ? "over" : "under", v, list);
    return o->n;
  }
  if (a >= 0 && hbHas(pd, "how high;how tall;height")) { m->peak = (int16_t)a; m->peak_at = now; }   // answered by Peaks.h
  return 0;
}

static int xRun(const char* q, const char* pd, HikePerson* P, HbOut* o) {
  if (!hbHas(pd, "to run;to jog;i run;i jog;run it;jog it;running time;if running") || !hbHas(pd, "how long;how fast;time;take")) return 0;
  int t = -1, best = 0;
  for (unsigned i = 0; i < sizeof(TRAILS) / sizeof(TRAILS[0]); i++) {
    char n[64];
    trailbotNorm(TRAILS[i].name, n, sizeof(n));
    static const char* const tails[] = {" circuit", " walk", " track", " trail"};
    for (int k = 0; k < 4; k++) {
      int x = (int)strlen(n), y = (int)strlen(tails[k]);
      if (x > y && strcmp(n + x - y, tails[k]) == 0) n[x - y] = 0;
    }
    if ((int)strlen(n) > best && strlen(n) > 4 && ctxFind(q, n)) { best = (int)strlen(n); t = (int)i; }
  }
  if (t < 0 && P && P->last_trail >= 0) t = P->last_trail;
  if (t < 0) { hbMsg(o, "Which trail? Name it and I'll estimate a running time."); return o->n; }
  HikeInfo inf;
  hbParseInfo(TRAILS[t].info, &inf);
  if (inf.dist100 <= 0) { hbMsg(o, "No distance is listed for %s, so I can't estimate a run.", TRAILS[t].name); return o->n; }
  if (P) P->last_trail = (int16_t)t;
  int lo = (inf.dist100 * 8 + 50) / 100, hi = (inf.dist100 * 10 + 50) / 100;
  hbMsg(o, "Running %s (%s): roughly %d-%d min, more if steep or wet. Use the hike timer to track your pace.", TRAILS[t].name,
        inf.f0, lo, hi);
  return o->n;
}

// "!gecko", "!curlew": a plain word that ends several species names lists them all
static int xPlainWord(const char* q, HbOut* o) {
  if (!*q || strchr(q, ' ') || strlen(q) < 3) return 0;
  char w[24];
  snprintf(w, sizeof(w), "%s", q);
  int len = (int)strlen(w);
  if (w[len - 1] == 's') w[len - 1] = 0;
  if (trailbotFindTrail(q) >= 0 || trailbotFindTown(q) >= 0 || trailbotFindRegion(q) >= 0) return 0;
  if (wildFindCat(q) >= 0 || wildFindGroup(q) >= 0) return 0;
  char list[200] = "";
  int l = 0, n = 0;
  for (int i = 0; i < WILD_COUNT; i++) {
    char nm[64];
    trailbotNorm(WILDLIFE[i].name, nm, sizeof(nm));
    const char* sp = strrchr(nm, ' ');
    if (strcmp(sp ? sp + 1 : nm, w) != 0) continue;
    n++;
    if (l < (int)sizeof(list) - 40) l += snprintf(list + l, sizeof(list) - l, "%s!%s", l ? " " : "", WILDLIFE[i].name);
  }
  if (n < 2) return 0;
  hbMsg(o, "Which one? %s", list);
  return o->n;
}

static void xPlace(const char* pd, int* town, int* region) {
  int bt = 0, br = 0;
  *town = *region = -1;
  for (int i = 0; i < TRAIL_TOWN_COUNT; i++) {
    int l = wildBestKey(pd, TRAIL_TOWNS[i].name, TRAIL_TOWNS[i].aliases);
    if (l > bt) { bt = l; *town = i; }
  }
  for (int i = 0; i < (int)(sizeof(TRAIL_REGIONS) / sizeof(TRAIL_REGIONS[0])); i++) {
    int l = wildBestKey(pd, TRAIL_REGIONS[i].name, TRAIL_REGIONS[i].aliases);
    if (l > br) { br = l; *region = i; }
  }
  if (br >= bt && br) *town = -1;
  else if (bt) *region = -1;
}

// the first of these words in the sentence is copied to 'to'
static bool xWord(const char* pd, const char* const* words, char* to, int size) {
  for (; *words; words++)
    if (hbHas(pd, *words)) { snprintf(to, size, "%s", *words); return true; }
  return false;
}

// keep the walk wishes said so far, so "one with a waterfall" after "any easy ones" is still easy
static void xWishes(XMem* m, const char* text, const char* pd) {
  static const char* const grades[] = {"easy", "easier", "moderate", "hard", "harder", NULL};
  static const char* const sizes[] = {"short", "shorter", "long", "longer", NULL};
  static const char* const feats[] = {"waterfall", "lookout", "swimming", "swim", NULL};
  xWord(pd, grades, m->grade, sizeof(m->grade));
  xWord(pd, feats, m->feat, sizeof(m->feat));
  bool sized = xWord(pd, sizes, m->size, sizeof(m->size));
  uint16_t lo = 0, hi = 0;
  hbReadKm(text, &lo, &hi);
  if (lo && hi) snprintf(m->km, sizeof(m->km), "between %d and %d km", lo / 10, hi / 10);
  else if (hi) snprintf(m->km, sizeof(m->km), "under %d.%d km", hi / 10, hi % 10);
  else if (lo) snprintf(m->km, sizeof(m->km), "over %d.%d km", lo / 10, lo % 10);
  if (lo || hi) { if (!sized) m->size[0] = 0; }   // a distance replaces "short" / "long"
  else if (sized) m->km[0] = 0;
}

// a follow-up about walks that names no place: rewritten with the last place and wishes. false = leave the message alone
static bool xWalkFollow(XMem* m, const char* text, const char* q, const char* pd, uint32_t now, bool answering, char* out, int osz) {
  int town, region;
  xPlace(pd, &town, &region);
  if (town >= 0 || region >= 0) {   // a new place starts a new search
    m->town = (int8_t)town; m->region = (int8_t)region; m->place_at = now;
    if (!answering) m->grade[0] = m->size[0] = m->feat[0] = m->km[0] = 0;   // answering "which town?" keeps the wishes
    xWishes(m, text, pd);
    return false;
  }
  bool km = hbHas(pd, "km;kms") || strstr(q, "km ") != NULL;
  bool wish = km || hbHas(pd, "easy;easier;moderate;hard;harder;short;shorter;long;longer;waterfall;lookout;swim;swimming");
  bool opener = hbHas(pd, "something;anything;one;ones;any");
  if (!wish || !opener || hbHas(pd, "how long;how far;joke;river;creek;peak;mountain;bird;frog")) return false;
  const char* place = NULL;
  if (now - m->place_at < X_FRESH) place = m->town >= 0 ? TRAIL_TOWNS[m->town].name : m->region >= 0 ? TRAIL_REGIONS[m->region].name : NULL;
  if (!place) m->grade[0] = m->size[0] = m->feat[0] = m->km[0] = 0;
  xWishes(m, text, pd);
  snprintf(out, osz, "any walks %s %s %s %s%s%s", m->grade, m->size, m->feat, m->km, place ? " in " : "", place ? place : "");
  if (place) m->place_at = now;
  return true;
}
