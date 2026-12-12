#pragma once
// ---------------------------------------------------------------------------------------------------------------
// RemoteCli.h - remote management of STANDARD firmware repeaters from the command channel.
//
// Pure functions only (no Arduino, no radio): they can be tested on a PC (tools/trailbot_tests). The radio side (login,
// sending the command, receiving the reply) is in MyMesh.cpp ("poll bot" section).
//
// What is here:
//   * rcClassify      - is a CLI command read-only, a change, or a secret (get prv.key)?
//   * rcGuestKind     - which commands a GUEST login can still do (status, telemetry, neighbours)
//   * rcIsCliWord     - is this the first word of a standard CLI command (docs/cli_commands.md)?
//   * rcSplitTarget   - "set tx 20 Tuna Hut" -> command "set tx 20", target "Tuna Hut" (target = longest ending that is a
//                       selected repeater, chosen by a callback)
//   * rcNextChunk     - cut a long reply into channel messages at word boundaries
//   * rcParseMinutes / rcParseClock - "90", "2 hours", "half an hour" / "6am", "18:30"
//   * rcParseStatus / rcParseLpp / rcJsonInt - what a repeater sends back (status request, telemetry, stats-core JSON)
// ---------------------------------------------------------------------------------------------------------------
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#define RC_CLI_MAX   120     // longest CLI command sent (the repeater's own limit is about 160 with the header)

enum { RC_READ = 0, RC_WRITE = 1, RC_SECRET = 2 };

enum { RCG_NONE = 0, RCG_STATUS = 1, RCG_NEIGH = 2, RCG_TELEM = 3 };   // what a guest login can ask for

static inline char rcLc(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

// lower case copy, leading and trailing spaces removed, runs of spaces made single. Returns the length.
static inline int rcNorm(const char* s, char* out, int cap) {
  int n = 0;
  bool sp = true;   // at the start: skip spaces
  for (; *s && n < cap - 1; s++) {
    char c = *s;
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
      if (!sp) { out[n++] = ' '; sp = true; }
      continue;
    }
    out[n++] = rcLc(c);
    sp = false;
  }
  while (n > 0 && out[n - 1] == ' ') n--;
  out[n] = 0;
  return n;
}

static inline bool rcStarts(const char* s, const char* pre) { return strncmp(s, pre, strlen(pre)) == 0; }

// The first words of every command in the standard repeater CLI (docs/cli_commands.md), plus "status" and "telemetry"
// which the bot answers for guests. Lower case.
static const char* const RC_WORDS[] = {
  "reboot", "poweroff", "shutdown", "clkreboot", "clock", "time", "advert", "advert.zerohop", "start", "erase",
  "neighbors", "neighbours", "neighbor.remove", "discover.neighbors", "clear", "stats-core", "stats-radio",
  "stats-packets", "log", "ver", "board", "get", "set", "tempradio", "password", "powersaving", "region", "setperm",
  "gps", "sensor", "bridge", "status", "telemetry", "stats", NULL
};

static inline bool rcIsCliWord(const char* w) {
  char lw[24];
  int n = 0;
  while (w[n] && w[n] != ' ' && n < 23) { lw[n] = rcLc(w[n]); n++; }
  if (w[n] && w[n] != ' ') return false;
  lw[n] = 0;
  if (n == 0) return false;
  for (int i = 0; RC_WORDS[i]; i++) {
    if (strcmp(lw, RC_WORDS[i]) == 0) return true;
  }
  return false;
}

// RC_READ: runs at once. RC_WRITE: changes something (the bot asks "yes" first). RC_SECRET: reads the private key (only
// posted when asked for by name). Anything the bot does not recognise is RC_WRITE: it is sent as typed, after a "yes".
static inline int rcClassify(const char* cmd) {
  char c[RC_CLI_MAX + 8];
  rcNorm(cmd, c, sizeof(c));
  if (rcStarts(c, "get ")) return strcmp(c, "get prv.key") == 0 ? RC_SECRET : RC_READ;
  static const char* const exact[] = {
    "ver", "board", "clock", "neighbors", "neighbours", "stats-core", "stats-radio", "stats-packets", "log", "gps",
    "powersaving", "discover.neighbors", "status", "telemetry", "stats", "region", "sensor list", NULL
  };
  for (int i = 0; exact[i]; i++) {
    if (strcmp(c, exact[i]) == 0) return RC_READ;
  }
  if (rcStarts(c, "neighbors ") || rcStarts(c, "neighbours ")) return RC_READ;   // "neighbors summary"
  if (rcStarts(c, "sensor get ") || rcStarts(c, "region get ") || rcStarts(c, "region list ")) return RC_READ;
  return RC_WRITE;
}

// A guest login can ask for: the status block (battery, uptime, noise, SNR), the base telemetry (battery, board temperature)
// and the neighbour list. Everything else needs the admin password.
static inline int rcGuestKind(const char* cmd) {
  char c[RC_CLI_MAX + 8];
  rcNorm(cmd, c, sizeof(c));
  if (strcmp(c, "status") == 0 || strcmp(c, "stats-core") == 0 || strcmp(c, "stats") == 0) return RCG_STATUS;
  if (strcmp(c, "telemetry") == 0) return RCG_TELEM;
  if (strcmp(c, "neighbors") == 0 || strcmp(c, "neighbours") == 0 || rcStarts(c, "neighbors ") || rcStarts(c, "neighbours ")) return RCG_NEIGH;
  return RCG_NONE;
}

// "neighbours" is how people spell it; the standard CLI only knows "neighbors"
static inline void rcCanonCli(const char* cmd, char* out, int cap) {
  char t[RC_CLI_MAX + 8];
  rcNorm(cmd, t, sizeof(t));
  if (rcStarts(t, "neighbours") && (t[10] == 0 || t[10] == ' ')) {
    snprintf(out, (size_t)cap, "neighbors%s", t + 10);
  } else {
    snprintf(out, (size_t)cap, "%s", t);
  }
}

// ---------------------------------------------------------------------------------------------------------------
// "<cli command> <name or key>": the target is the END of the message. Repeater names can have spaces, so the longest ending
// that the callback accepts as a selected repeater wins, and what is before it is the command.
// line has no leading '!'. Returns the number of words in the target (0 = no target found).
typedef bool (*RcIsTarget)(void* ctx, const char* text);

static inline int rcSplitTarget(const char* line, RcIsTarget isTarget, void* ctx, char* cmd, int cmd_cap, char* tgt, int tgt_cap) {
  char b[RC_CLI_MAX + 64];
  int n = 0;
  bool sp = true;
  for (const char* p = line; *p && n < (int)sizeof(b) - 1; p++) {   // single spaces, no padding; case is kept (names and passwords)
    if (*p == ' ' || *p == '\t') {
      if (!sp) { b[n++] = ' '; sp = true; }
      continue;
    }
    b[n++] = *p;
    sp = false;
  }
  while (n > 0 && b[n - 1] == ' ') n--;
  b[n] = 0;
  if (n == 0) return 0;
  int starts[24], nw = 0;   // start offset of each word
  for (int i = 0; i < n && nw < 24; i++) {
    if (i == 0 || b[i - 1] == ' ') starts[nw++] = i;
  }
  int maxk = nw - 1;   // at least one word is left for the command
  if (maxk > 8) maxk = 8;
  for (int k = maxk; k >= 1; k--) {   // longest target first
    const char* t = &b[starts[nw - k]];
    if (!isTarget(ctx, t)) continue;
    int cl = starts[nw - k] - 1;   // command = everything before the target (minus the space)
    if (cl <= 0 || cl >= cmd_cap) return 0;
    memcpy(cmd, b, (size_t)cl);
    cmd[cl] = 0;
    snprintf(tgt, (size_t)tgt_cap, "%s", t);
    return k;
  }
  return 0;
}

// ---------------------------------------------------------------------------------------------------------------
// long replies: the next piece of text, at most budget bytes, cut at a space where there is one (and never inside a UTF-8
// character). *pos moves on. Returns the length copied (0 = nothing left).
static inline int rcNextChunk(const char* text, int tlen, int* pos, int budget, char* out) {
  int p = *pos;
  while (p < tlen && (text[p] == ' ' || text[p] == '\n' || text[p] == '\r')) p++;
  if (p >= tlen || budget < 8) { *pos = p; out[0] = 0; return 0; }
  int rest = tlen - p;
  int take = rest;
  if (rest > budget) {
    take = budget;
    int sp = -1;
    for (int i = budget; i > budget / 2; i--) {   // a space in the second half of the piece
      if (text[p + i] == ' ') { sp = i; break; }
    }
    if (sp > 0) {
      take = sp;
    } else {
      while (take > 1 && ((unsigned char)text[p + take] & 0xC0) == 0x80) take--;   // not in the middle of a character
    }
  }
  int e = take;
  while (e > 0 && text[p + e - 1] == ' ') e--;   // no trailing space
  memcpy(out, text + p, (size_t)e);
  out[e] = 0;
  *pos = p + take;
  return e;
}

// ---------------------------------------------------------------------------------------------------------------
// time words. Both return false when the text is not a time.

// "90", "90m", "90 min", "90 minutes", "2h", "2 hours", "1.5 hours", "1h30", "2h 15m", "an hour", "half an hour",
// "an hour and a half", "a minute". Result in minutes (1 .. 14 days).
static inline bool rcParseMinutes(const char* s, uint32_t* mins) {
  char b[64];
  rcNorm(s, b, sizeof(b));
  if (b[0] == 0) return false;
  if (strcmp(b, "half an hour") == 0 || strcmp(b, "half hour") == 0 || strcmp(b, "a half hour") == 0) { *mins = 30; return true; }
  if (strcmp(b, "an hour and a half") == 0 || strcmp(b, "hour and a half") == 0) { *mins = 90; return true; }
  if (strcmp(b, "an hour") == 0 || strcmp(b, "a hour") == 0 || strcmp(b, "hour") == 0) { *mins = 60; return true; }
  if (strcmp(b, "a minute") == 0 || strcmp(b, "minute") == 0) { *mins = 1; return true; }
  if (strcmp(b, "a day") == 0 || strcmp(b, "day") == 0) { *mins = 1440; return true; }
  const char* p = b;
  double total = 0;
  bool any = false;
  while (*p) {
    if (!((*p >= '0' && *p <= '9') || *p == '.')) return false;
    double v = 0, frac = 0, div = 1;
    bool dot = false, digits = false;
    while ((*p >= '0' && *p <= '9') || *p == '.') {
      if (*p == '.') {
        if (dot) return false;
        dot = true;
      } else if (!dot) {
        v = v * 10 + (*p - '0');
        digits = true;
      } else {
        div *= 10;
        frac += (*p - '0') / div;
        digits = true;
      }
      p++;
      if (v > 100000) return false;
    }
    if (!digits) return false;
    v += frac;
    while (*p == ' ') p++;
    double unit = 1;   // minutes by default
    if (*p) {
      char u[12];
      int ul = 0;
      while (*p >= 'a' && *p <= 'z' && ul < 11) u[ul++] = *p++;
      u[ul] = 0;
      if (ul == 0) return false;
      if (strcmp(u, "m") == 0 || strcmp(u, "min") == 0 || strcmp(u, "mins") == 0 || strcmp(u, "minute") == 0 || strcmp(u, "minutes") == 0) unit = 1;
      else if (strcmp(u, "h") == 0 || strcmp(u, "hr") == 0 || strcmp(u, "hrs") == 0 || strcmp(u, "hour") == 0 || strcmp(u, "hours") == 0) unit = 60;
      else if (strcmp(u, "d") == 0 || strcmp(u, "day") == 0 || strcmp(u, "days") == 0) unit = 1440;
      else return false;
    }
    total += v * unit;
    any = true;
    while (*p == ' ') p++;
    if (*p && !(*p >= '0' && *p <= '9')) {
      if (strncmp(p, "and ", 4) == 0) { p += 4; while (*p == ' ') p++; }
      else return false;
    }
  }
  if (!any || total < 1 || total > 14.0 * 1440) return false;
  *mins = (uint32_t)(total + 0.5);
  return true;
}

// "06:00", "6:30", "6am", "6 pm", "6.30pm", "18:00", "0600", "noon", "midnight". Result in minutes after midnight.
static inline bool rcParseClock(const char* s, int* mod) {
  char b[32];
  rcNorm(s, b, sizeof(b));
  if (strcmp(b, "noon") == 0 || strcmp(b, "midday") == 0) { *mod = 720; return true; }
  if (strcmp(b, "midnight") == 0) { *mod = 0; return true; }
  const char* p = b;
  int h = 0, m = 0, nd = 0;
  while (*p >= '0' && *p <= '9' && nd < 4) { h = h * 10 + (*p - '0'); p++; nd++; }
  if (nd == 0) return false;
  bool has_m = false;
  if (*p == ':' || *p == '.') {
    p++;
    int md = 0;
    while (*p >= '0' && *p <= '9' && md < 2) { m = m * 10 + (*p - '0'); p++; md++; }
    if (md != 2) return false;
    has_m = true;
  } else if (nd == 4) {   // 0600, 1830
    m = h % 100;
    h = h / 100;
    has_m = true;
  } else if (nd == 3) {   // 630
    m = h % 100;
    h = h / 100;
    has_m = true;
  } else if (nd > 2) {
    return false;
  }
  while (*p == ' ') p++;
  int ampm = 0;   // 1 am, 2 pm
  if (*p) {
    if (strcmp(p, "am") == 0 || strcmp(p, "a.m.") == 0 || strcmp(p, "a") == 0) ampm = 1;
    else if (strcmp(p, "pm") == 0 || strcmp(p, "p.m.") == 0 || strcmp(p, "p") == 0) ampm = 2;
    else return false;
  }
  if (m > 59) return false;
  if (ampm) {
    if (h < 1 || h > 12) return false;
    if (ampm == 1) h = (h == 12) ? 0 : h;
    else h = (h == 12) ? 12 : h + 12;
  } else {
    if (h > 23) return false;
    if (!has_m && nd <= 2 && h > 12) { /* "18" alone is 18:00 */ }
  }
  *mod = h * 60 + m;
  return true;
}

// minutes from now (given as minutes after midnight, local) until the next time the clock shows target. 1 .. 1440.
static inline uint32_t rcMinutesUntil(int now_mod, int target_mod) {
  int d = target_mod - now_mod;
  if (d <= 0) d += 1440;
  return (uint32_t)d;
}

// ---------------------------------------------------------------------------------------------------------------
// what a repeater sends back

// {"battery_mv":4020,"uptime_secs":12345,"errors":0,"queue_len":0}: the whole number after "key":
static inline bool rcJsonInt(const char* json, const char* key, long* v) {
  char pat[40];
  snprintf(pat, sizeof(pat), "\"%s\"", key);
  const char* p = strstr(json, pat);
  if (!p) return false;
  p += strlen(pat);
  while (*p == ' ' || *p == ':') p++;
  bool neg = false;
  if (*p == '-') { neg = true; p++; }
  if (*p < '0' || *p > '9') return false;
  long r = 0;
  while (*p >= '0' && *p <= '9') { if (r < 100000000L) r = r * 10 + (*p - '0'); p++; }
  *v = neg ? -r : r;
  return true;
}

struct RcStatus {          // the reply to a status request (REQ_TYPE_GET_STATUS), same layout as RepeaterStats in MyMesh.h
  uint16_t batt_mv;
  uint16_t queue;
  int16_t noise;
  int16_t rssi;
  uint32_t up_s;
  uint32_t air_s;
  uint32_t recv, sent;
  int16_t snr4;
};

// data = the whole reply: [tag 4][RepeaterStats ...]. Returns false when it is too short.
static inline bool rcParseStatus(const uint8_t* d, size_t len, RcStatus* s) {
  if (len < 4 + 44) return false;
  const uint8_t* b = d + 4;
  memcpy(&s->batt_mv, b + 0, 2);
  memcpy(&s->queue, b + 2, 2);
  memcpy(&s->noise, b + 4, 2);
  memcpy(&s->rssi, b + 6, 2);
  memcpy(&s->recv, b + 8, 4);
  memcpy(&s->sent, b + 12, 4);
  memcpy(&s->air_s, b + 16, 4);
  memcpy(&s->up_s, b + 20, 4);
  memcpy(&s->snr4, b + 42, 2);
  return true;
}

// Cayenne LPP telemetry: [channel][type][value...]. Gets the voltage (type 116, 0.01 V) and the temperature (type 103, 0.1 C).
// temp10 = INT16_MIN when there is none. Unknown types end the scan (their size is not known).
static inline bool rcParseLpp(const uint8_t* d, size_t len, int* mv, int* temp10) {
  *mv = -1;
  *temp10 = -32768;
  if (len < 4) return false;
  size_t p = 4;   // after the tag
  while (p + 2 <= len) {
    uint8_t type = d[p + 1];
    size_t sz;
    if (type == 116) sz = 2;       // voltage
    else if (type == 103) sz = 2;  // temperature
    else if (type == 104) sz = 1;  // humidity
    else if (type == 115) sz = 2;  // pressure
    else if (type == 2) sz = 2;    // analog input
    else if (type == 0 || type == 1) sz = 1;   // digital in / out
    else break;
    if (p + 2 + sz > len) break;
    if (type == 116 && *mv < 0) *mv = (int)(((uint16_t)d[p + 2] << 8 | d[p + 3])) * 10;
    if (type == 103 && *temp10 == -32768) *temp10 = (int)(int16_t)(((uint16_t)d[p + 2] << 8) | d[p + 3]);
    p += 2 + sz;
  }
  return *mv >= 0 || *temp10 != -32768;
}

// ---------------------------------------------------------------------------------------------------------------
// text

static inline int rcPct(int mv) {   // the firmware's own straight line: 3.00 V = 0 %, 4.20 V = 100 %
  if (mv <= 3000) return 0;
  if (mv >= 4200) return 100;
  return (int)(((uint32_t)(mv - 3000) * 100) / 1200);
}

static inline void rcFmtVolts(char* out, size_t n, int mv) {
  snprintf(out, n, "%d.%02dV %d%%", mv / 1000, (mv % 1000) / 10, rcPct(mv));
}

static inline void rcFmtUptime(char* out, size_t n, uint32_t s) {   // "3d 4h", "5h 12m", "7m"
  if (s >= 86400) snprintf(out, n, "%ud %uh", (unsigned)(s / 86400), (unsigned)((s % 86400) / 3600));
  else if (s >= 3600) snprintf(out, n, "%uh %um", (unsigned)(s / 3600), (unsigned)((s % 3600) / 60));
  else snprintf(out, n, "%um", (unsigned)(s / 60));
}

// a reply from the repeater without the "> " it puts in front of a 'get' answer, and without trailing spaces or line ends
static inline void rcCleanReply(const char* raw, char* out, size_t cap) {
  while (*raw == ' ' || *raw == '\n' || *raw == '\r') raw++;
  if (raw[0] == '>' && raw[1] == ' ') raw += 2;
  size_t n = 0;
  for (; raw[n] && n < cap - 1; n++) out[n] = (raw[n] == '\n' || raw[n] == '\r') ? ' ' : raw[n];
  while (n > 0 && out[n - 1] == ' ') n--;
  out[n] = 0;
}
