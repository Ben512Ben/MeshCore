// Peaks.h - "highest peaks near ...", "highest peak near ..." and "how high is ...". Pure functions, all text in flash.
// To add a town, add it to the list of its area. To add a mountain, add a row to PEAKS.
#pragma once
#include <stdio.h>
#include <string.h>

struct PeakArea {
  const char* label;    // start of the "peaks" reply
  const char* where;    // used in "Highest peak ...:"
  const char* places;   // towns that point here, ';' separated
  const char* top[3];   // highest three, "Name 123m"
  const char* walk;     // a walk that goes up one of them, or NULL
};
static const PeakArea PEAK_AREAS[] = {
  {"Glass House peaks", "in the Glass House Mountains", "glass house mountains;glasshouse mountains;glass house;glasshouse;beerwah;beerburrum;landsborough;caboolture;bribie;bribie island",
   {"Beerwah 556m", "Coonowrin 377m", "Tibrogargan 364m"}, "Tibrogargan Circuit"},
  {"Flinders group peaks", "in the Flinders group", "ipswich;peak crossing;flinders;flinders goolman;lowood;springfield;ripley",
   {"Flinders 679m", "Joyce 469m", "Blaine 457m"}, "Flinders Peak Summit"},
  {"SEQ peaks", "in SEQ", "seq;se qld;south east queensland;southeast queensland;south east qld;southeast qld",
   {"Mt Superbus 1375m", "Mt Barney 1359m", "Mt Roberts 1324m"}, "Mount Superbus Summit"},
  {"Scenic Rim peaks", "in the Scenic Rim", "scenic rim;boonah;rathdowney;beaudesert;aratula;warwick;killarney;main range;mount barney;tamborine;tamborine mountain;oreillys;o reillys;binna burra;lamington;cunninghams gap;moogerah;moogerah peaks;spicers gap;queen mary falls",
   {"Mt Superbus 1375m", "Mt Barney 1359m", "Mt Roberts 1324m"}, "Mount Superbus Summit"},
  {"Gold Coast peaks", "on the Gold Coast", "gold coast;springbrook;nerang;mudgeeraba;burleigh;burleigh heads;currumbin;tallebudgera;bonogin;numinbah;southport;surfers paradise;robina;coolangatta;natural bridge;wongawallan;neranwood",
   {"Mt Mumdjin 1031m", "Mt Thillinmam 970m", "Springbrook Mtn 960m"}, "Best of All Lookout"},
  {"Near Nimbin", "near Nimbin", "nimbin;lismore;nightcap;nightcap range;whian whian",
   {"Mt Burrell 933m", "Mt Neville 919m", "Mt Nardi 812m"}, NULL},
  {"Northern Rivers peaks", "in the Northern Rivers", "tweed;tweed valley;murwillumbah;uki;tyalgum;kyogle;border ranges;northern rivers;byron bay;byron;mullumbimby;mount jerusalem;burringbar;mooball",
   {"Nothofagus Mtn 1296m", "Mt Bithongabel 1213m", "Mt Wanungara 1202m"}, "Mount Bithongabel Walk"},
  {"Sunshine Coast hinterland peaks", "in the Sunshine Coast hinterland", "maleny;sunshine coast;noosa;noosa heads;coolum;pomona;buderim;kondalilla;montville;mapleton;kenilworth;conondale;baroon pocket;mooloolah",
   {"Mt Langley 868m", "Mt Cabinet 840m", "Mt Ramsden 810m"}, NULL},
  {"D'Aguilar Range peaks", "in the D'Aguilar Range", "daguilar;d aguilar;brisbane;mount glorious;mount nebo;mount mee;the gap;coot tha;mount coot tha",
   {"Tenison Woods 770m", "Mt D'Aguilar 750m", "Mt Samson 690m"}, NULL},
  {"Toowoomba-Lockyer peaks", "around Toowoomba and the Lockyer", "toowoomba;lockyer;lockyer valley;gatton;laidley;helidon;withcott;glen rock;crows nest;ravensbourne",
   {"Mt Mistake 998m", "Mt Castle 969m", "Mt Haldon 906m"}, NULL},
};

struct Peak {
  const char* keys;     // names without "mount", ';' separated
  const char* name;
  int m;
  const char* walk;     // or NULL
};
static const Peak PEAKS[] = {
  {"tenison woods", "Tenison Woods Mountain", 770, "Tenison Woods Summit Walk"},
  {"daguilar;d aguilar", "Mount D'Aguilar", 750, "Mount D'Aguilar Summit"},
  {"samson", "Mount Samson", 690, NULL},
  {"glorious", "Mount Glorious", 619, NULL},
  {"nebo", "Mount Nebo", 611, NULL},
  {"mee", "Mount Mee", 498, NULL},
  {"mistake", "Mount Mistake", 998, NULL},
  {"castle", "Mount Castle", 969, NULL},
  {"haldon", "Mount Haldon", 906, NULL},
  {"table top;tabletop", "Table Top Mountain", 613, "Table Top Mountain Walk"},
  {"langley", "Mount Langley", 868, NULL},
  {"cabinet", "Mount Cabinet", 840, NULL},
  {"ramsden", "Mount Ramsden", 810, NULL},
  {"wilsons", "Wilsons Peak", 1229, "Wilsons Peak Climb"},
  {"spicers", "Spicers Peak", 1222, "Spicers Peak Summit"},
  {"bare rock", "Bare Rock", 1168, "Bare Rock Track"},
  {"cordeaux", "Mount Cordeaux", 1144, "Mount Cordeaux Track"},
  {"moon", "Mount Moon", 786, NULL},
  {"greville", "Mount Greville", 772, "Mount Greville Track"},
  {"edwards", "Mount Edwards", 634, "Mount Edwards Summit Trail"},
  {"french", "Mount French", 579, "North Cliff Track"},
  {"nothofagus", "Nothofagus Mountain", 1296, NULL},
  {"bithongabel", "Mount Bithongabel", 1213, "Mount Bithongabel Walk"},
  {"wanungara", "Mount Wanungara", 1202, "Toolona Creek Circuit"},
  {"chowan", "Mount Chowan", 517, "Mount Chowan"},
  {"nullum", "Mount Nullum", 488, NULL},
  {"burringbar", "Burringbar Mountain", 401, "Burringbar Mountain"},
  {"maroon", "Mount Maroon", 966, "Mount Maroon Summit Track"},
  {"ernest", "Mount Ernest", 964, NULL},
  {"mount may;mt may", "Mount May", 836, "Mount May Summit"},
  {"coolum", "Mount Coolum", 208, "Mount Coolum Summit Walk"},
  {"cooroora", "Mount Cooroora", 439, "Mount Cooroora Climb"},
  {"tempest", "Mount Tempest", 280, "Mount Tempest Lookout Track"},
  {"emu mountain", "Emu Mountain", 71, "Emu Mountain Summit Walk"},
  {"bally", "Bally Mountain", 489, "Bally Mountain Summit Track"},
  {"wongawallan", "Mount Wongawallan", 378, "Mount Wongawallan Track"},
  {"mermaid", "Mermaid Mountain", 396, "Mermaid Mountain Walk"},
  {"hobwee", "Mount Hobwee", 1164, "Mount Hobwee Circuit"},
  {"merino", "Mount Merino", 1148, "Mount Merino Track"},
  {"toolona", "Mount Toolona", 1190, "Toolona Creek Circuit"},
  {"jerusalem", "Jerusalem Mountain", 805, "Jerusalem Mountain Walk"},
  {"coot tha;cootha", "Mount Coot-tha", 287, "Mount Coot-tha Summit Track"},
  {"catherine", "Mount Catherine", 305, "Mount Catherine Trail"},
  {"chincogan", "Mount Chincogan", 309, NULL},
  {"petrie", "Mount Petrie", 170, NULL},
  {"asplenium", "Mount Asplenium", 1298, NULL},
  {"huntley", "Mount Huntley", 1262, NULL},
  {"steamer", "Mount Steamer", 1215, NULL},
  {"alford", "Mount Alford", 521, NULL},
  {"superbus", "Mount Superbus", 1375, "Mount Superbus Summit"},
  {"barney", "Mount Barney", 1359, "Mount Barney South Ridge"},
  {"roberts", "Mount Roberts", 1324, NULL},
  {"ballow", "Mount Ballow", 1313, NULL},
  {"lindesay", "Mount Lindesay", 1175, NULL},
  {"mitchell", "Mount Mitchell", 1168, "Mount Mitchell Track"},
  {"warning;wollumbin", "Mount Warning", 1157, NULL},
  {"bar mountain", "Bar Mountain", 1130, "Bar Mountain Circuit"},
  {"mumdjin;mundjin", "Mount Mumdjin", 1031, "Best of All Lookout"},
  {"thillinmam", "Mount Thillinmam", 970, NULL},
  {"springbrook mountain", "Springbrook Mountain", 960, NULL},
  {"burrell", "Mount Burrell", 933, NULL},
  {"neville", "Mount Neville", 919, NULL},
  {"nardi", "Mount Nardi", 812, "Pholis Gap Track"},
  {"matheson", "Mount Matheson", 804, "Mount Matheson Loop"},
  {"cougal", "Mount Cougal", 734, "Mount Cougal Summit"},
  {"flinders", "Flinders Peak", 679, "Flinders Peak Summit"},
  {"peates", "Peates Mountain", 604, "Peates Mountain"},
  {"beerwah", "Mount Beerwah", 556, "Mount Beerwah Summit"},
  {"joyce", "Mount Joyce", 469, "Mount Joyce Summit"},
  {"blaine", "Mount Blaine", 457, "Mount Blaine Track"},
  {"goolman", "Mount Goolman", 454, "Mount Goolman Summit"},
  {"coonowrin;crookneck", "Mount Coonowrin", 377, NULL},
  {"tibrogargan", "Mount Tibrogargan", 364, "Tibrogargan Circuit"},
  {"beerburrum", "Mount Beerburrum", 278, "Mount Beerburrum Walk"},
  {"ngungun", "Mount Ngungun", 253, "Mount Ngungun Summit Walk"},
};

// is one of the ';' separated keys in s as whole words? returns the length of the longest one, 0 = none
static int peakHas(const char* s, const char* keys) {
  int best = 0;
  for (const char* k = keys; *k;) {
    const char* e = strchr(k, ';');
    int n = e ? (int)(e - k) : (int)strlen(k);
    for (const char* p = s; (p = strchr(p, k[0])) != NULL; p++) {
      if ((p == s || p[-1] == ' ') && strncmp(p, k, n) == 0 && (p[n] == 0 || p[n] == ' ') && n > best) best = n;
    }
    k += n + (e ? 1 : 0);
  }
  return best;
}

// a question that wants a fact ("how high is ...", "longest ..."), not a remark about the person
static bool peakIsFactQuestion(const char* text) {
  char s[96];
  int n = 0;
  for (const char* p = text; *p && n < 94; p++) {
    char ch = (*p >= 'A' && *p <= 'Z') ? (char)(*p + 32) : *p;
    if ((ch >= 'a' && ch <= 'z') || ch == ' ') s[n++] = ch;
  }
  s[n] = 0;
  if (peakHas(s, "i;my;me;we;our;you;your")) return false;
  static const char* const starts[] = {"how high ", "how tall ", "highest ", "tallest ", "longest ", "what is the highest ",
                                       "what is the tallest ", "which is the highest ", "which is the tallest "};
  for (unsigned i = 0; i < sizeof(starts) / sizeof(starts[0]); i++)
    if (strncmp(s, starts[i], strlen(starts[i])) == 0) return true;
  return false;
}

static bool peakNamed(const char* q, char* out, int outsz);

// q = the cleaned message (lowercase, no punctuation). true = out holds the reply.
static bool peakAnswer(const char* q, const char* who, char* out, int outsz) {
  // these names are otherwise taken for something else (the moon, Mount Greville, the beech tree)
  if (peakHas(q, "mount moon;mt moon;mount neville;mt neville;nothofagus mountain;mount nothofagus;mt nothofagus") &&
      peakNamed(q, out, outsz)) return true;
  bool high = peakHas(q, "highest;tallest;biggest");
  bool many = peakHas(q, "peaks;mountains;mounts;summits");
  bool one = peakHas(q, "peak;mountain;mount;summit");
  if (high && (many || one)) {
    const PeakArea* a = NULL;
    int best = 0;
    for (unsigned i = 0; i < sizeof(PEAK_AREAS) / sizeof(PEAK_AREAS[0]); i++) {
      int n = peakHas(q, PEAK_AREAS[i].places);
      if (n > best) { best = n; a = &PEAK_AREAS[i]; }
    }
    if (a == NULL) {   // no town we know. A place was named ("near x"): say we don't know. None: ask.
      if (peakHas(q, "near;in;at;around;of")) snprintf(out, outsz, "Sorry %s, I don't have peak info for that place.", who);
      else snprintf(out, outsz, "Near which town? Try: highest peaks near Nimbin");
      return true;
    }
    int len;
    if (many) len = snprintf(out, outsz, "%s: %s, %s, %s", a->label, a->top[0], a->top[1], a->top[2]);
    else len = snprintf(out, outsz, "Highest peak %s: %s", a->where, a->top[0]);
    // the walk is a bonus: a single peak shows its own walk
    const char* walk = a->walk;
    if (!many) {
      walk = NULL;
      for (unsigned i = 0; i < sizeof(PEAKS) / sizeof(PEAKS[0]); i++) {
        const char* last = strrchr(PEAKS[i].name, ' ');   // "Mount Barney" matches "Mt Barney 1359m"
        const char* full = PEAKS[i].name;
        if (strncmp(full, "Mount ", 6) == 0) full += 6;
        else if (last && (strcmp(last, " Mountain") == 0 || strcmp(last, " Peak") == 0)) full = PEAKS[i].name;
        char word[32];
        snprintf(word, sizeof(word), "%s", full);
        char* sp = strrchr(word, ' ');
        if (sp && (strcmp(sp, " Mountain") == 0 || strcmp(sp, " Peak") == 0)) *sp = 0;
        if (strstr(a->top[0], word)) { walk = PEAKS[i].walk; break; }
      }
    }
    if (walk && len > 0 && len < outsz) snprintf(out + len, outsz - len, ". Walk: !%s", walk);
    return true;
  }
  if (peakHas(q, "how high;how tall;height of;elevation of")) {
    const Peak* k = NULL;
    int best = 0;
    for (unsigned i = 0; i < sizeof(PEAKS) / sizeof(PEAKS[0]); i++) {
      int n = peakHas(q, PEAKS[i].keys);
      if (n > best) { best = n; k = &PEAKS[i]; }
    }
    if (k) {
      int len = snprintf(out, outsz, "%s: %dm", k->name, k->m);
      if (k->walk && len > 0 && len < outsz) snprintf(out + len, outsz - len, ". Walk: !%s", k->walk);
      return true;
    }
    if (peakHas(q, "mount;mt;mountain;peak")) {
      snprintf(out, outsz, "Sorry %s, I don't have info on that mountain.", who);
      return true;
    }
  }
  return false;
}

// just a mountain's name ("mt mumdjin", "tell me about mount neville"). Used only when nothing else answered.
static bool peakNamed(const char* q, char* out, int outsz) {
  static const char* const lead[] = {"tell me about ", "what about ", "info on ", "about "};
  for (unsigned i = 0; i < sizeof(lead) / sizeof(lead[0]); i++)
    if (strncmp(q, lead[i], strlen(lead[i])) == 0) { q += strlen(lead[i]); break; }
  if (strncmp(q, "the ", 4) == 0) q += 4;
  if (strncmp(q, "mount ", 6) == 0) q += 6;
  else if (strncmp(q, "mt ", 3) == 0) q += 3;
  int len = (int)strlen(q);
  for (unsigned i = 0; i < sizeof(PEAKS) / sizeof(PEAKS[0]); i++) {
    int n = peakHas(q, PEAKS[i].keys);
    const char* rest = q + n;
    if (n == 0 || !(n == len || strcmp(rest, " mountain") == 0 || strcmp(rest, " peak") == 0)) continue;
    int w = snprintf(out, outsz, "%s: %dm", PEAKS[i].name, PEAKS[i].m);
    if (PEAKS[i].walk && w > 0 && w < outsz) snprintf(out + w, outsz - w, ". Walk: !%s", PEAKS[i].walk);
    return true;
  }
  return false;
}
