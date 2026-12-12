#pragma once
// ---------------------------------------------------------------------------------------------------------------
// PollBot.h - the "poll" feature of the trail bot: logs in to repeaters that YOU select, as a GUEST (blank guest password),
// asks for their whole neighbour list and keeps the answers, separate from the command channel ledger (CmdBot.h).
//
// This file holds only plain functions and data (no Arduino, no radio), so it can be tested on a PC.
// The radio side (sending the login / request, receiving the answers, the commands) is in MyMesh.cpp ("poll bot").
//
// What is kept for each selected repeater: its public key, name, hops, the route to it, and up to POLL_MAX_NEIGH
// neighbours (4 byte key prefix, when it was heard, SNR). Everything is in RAM, EXCEPT the list of selected public keys,
// which is saved to flash (see pollKeysPack below) so the selection survives a reboot. Names, routes and neighbours are
// rebuilt from adverts and polls.
//
// Polling is done in a nightly window (POLL_WIN_START_H for POLL_WIN_LEN_S seconds, Brisbane time), half of the selected
// repeaters one night and the other half the next night, spread over the whole window (see pollPlanNight).
// ---------------------------------------------------------------------------------------------------------------
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>

#ifndef POLL_MAX_REPS
  #define POLL_MAX_REPS   50      // selected repeaters (when full, 'poll add' refuses until one is removed)
#endif
#ifndef POLL_MAX_NEIGH
  #define POLL_MAX_NEIGH  50      // neighbours kept per polled repeater (a repeater never holds more than 50)
#endif
#ifndef POLL_SEEN_MAX
  #define POLL_SEEN_MAX   32      // adverts remembered, so 'poll <name>' can find a repeater that has been heard
#endif
#define POLL_NAME_MAX     31
#define POLL_KEY_LEN      4       // bytes of each neighbour's public key asked for
#define POLL_PAGE_COUNT   13      // neighbours asked for per request (the repeater's reply holds 14 of this size)
#define POLL_MAX_PAGES    4       // requests per poll: POLL_PAGE_COUNT * POLL_MAX_PAGES = 52, enough for a full list of 50
#define POLL_PATH_MAX     16      // longest stored route in bytes (routes longer than this are not used: flood instead)
#define POLL_ZERO_MIN_S   (24UL * 3600UL)   // a zero hop repeater is polled again on its first advert after 24 .. 36 hours
#define POLL_ZERO_MAX_S   (36UL * 3600UL)   //   (the wait is picked at random each time)
#define POLL_REPOLL_S     (24UL * 3600UL)   // any other repeater: every advert, but at least 24 hours between polls
#define POLL_GAP_MS       60000UL // at least this long between the end of one poll and the start of the next automatic one
#define POLL_WIN_START_H  23      // the nightly polling window starts at 23:00 Brisbane time ...
#define POLL_WIN_LEN_S    (4UL * 3600UL)   // ... and lasts 4 hours (it ends at 03:00)
#define POLL_STALE_S      (14UL * 86400UL)  // 'poll stale': no good poll for this long
#define POLL_DELAY_MIN_MS 5000UL  // a poll starts 5..30 s after the advert that triggered it
#define POLL_DELAY_MAX_MS 30000UL
#define POLL_TO_DIRECT_MS 12000UL // wait for an answer: sent along a known route
#define POLL_TO_FLOOD_MS  25000UL // ... or flooded
#define POLL_TRIES        4       // tries to start a poll: the first along the known route (if there is one), the rest flooded.
                                  // (A later page that does not come is still asked for just once more.)
#define POLL_OUT_UNKNOWN  0xFF    // no route known

#define POLL_PEER_FLAG    0x1000  // in matching_peer_indexes[]: the peer is a polled repeater (the low byte is its slot)

enum { PS_IDLE = 0, PS_WAIT_LOGIN = 1, PS_WAIT_REQ = 2, PS_WAIT_CLI = 3, PS_WAIT_STAT = 4 };

// what a login is for: the poll (neighbour list), a CLI command (admin), or a guest status / telemetry request
enum { PJ_POLL = 0, PJ_CLI = 1, PJ_STATUS = 2, PJ_TELEM = 3 };

#define POLL_PW_MAX       31      // longest password kept (the repeater's own limit is 15)
#define POLL_CLI_TO_MS    30000UL // wait for the reply to a CLI command (it is never sent twice by itself)


struct PollNb {            // one neighbour of a polled repeater
  uint32_t heard;          // when the polled repeater heard it (our clock, seconds)
  uint8_t key[POLL_KEY_LEN];
  int8_t snr;              // dB x 4, as in the repeater's own table
  uint8_t fresh;           // seen in the poll that is running (entries not seen in a complete poll are dropped)
};

// What was last learned about an added repeater from live replies (kept in RAM; the age of each value is its own).
#define POLL_NO_TEMP   (-32768)
struct PollFacts {
  uint32_t t_batt, t_up, t_temp, t_tx, t_rep, t_stat, t_ver, t_radio, t_name;
  uint16_t batt_mv;
  uint32_t up_s;           // uptime at the moment t_up
  int16_t temp10;          // 0.1 C, POLL_NO_TEMP = none
  int16_t noise, rssi, snr4;
  int8_t tx;               // dBm
  int8_t repeat;           // -1 unknown, 0 off (asleep), 1 on
  char ver[24];
  char radio[40];          // "915.8,250,10,5"
  char name[POLL_NAME_MAX + 1];   // the name the repeater gave for itself (get name)
};

struct PollRep {           // one selected repeater
  uint8_t used;            // slot in use
  uint8_t ok;              // at least one poll has worked: the data below is real
  uint8_t state;           // PS_*
  uint8_t attempt;         // 0 = first try, 1 .. POLL_TRIES - 1 = the flooded tries after it
  uint8_t page;            // requests already answered in this poll
  uint8_t pretry;          // a page was asked for again (flooded): the rest of this poll is flooded too
  uint8_t session;         // a login worked: the next poll tries the request first
  uint8_t pend;            // a poll is waiting for due_ms: 2 = told to by a command (adverts no longer start polls)
  uint8_t manual;          // the poll that is running was asked for by a command (a failure is reported at once)
  uint8_t hops;            // hops of its last advert
  uint8_t out_len;         // route to it: encoded path length (hash size in the top 2 bits, count below), or POLL_OUT_UNKNOWN
  uint8_t nn;              // neighbours stored
  uint8_t pub[32];
  uint8_t secret[32];      // shared secret with it
  uint8_t out_path[POLL_PATH_MAX];
  char name[POLL_NAME_MAX + 1];
  uint16_t total;          // neighbours the repeater said it has, at the last good poll
  uint32_t added;          // clock (seconds) when it was selected
  uint32_t last_adv;       // clock (seconds) of its last advert, 0 = none heard since it was selected
  uint32_t last_try;       // clock (seconds) of the last attempt, 0 = never
  uint32_t next_ok;        // (no longer used: adverts do not start polls)
  uint32_t night_plan;     // night id + 1 this repeater is planned for (0 = none)
  uint32_t night_done;     // night id + 1 of its last poll (good or failed)
  uint32_t night_fail;     // night id + 1 of its last failed scheduled poll
  uint16_t plan_s;         // seconds after the start of the window at which tonight's poll is due
  uint32_t last_ok;        // clock (seconds) of the last good poll
  uint32_t req_ts;         // timestamp of the request in flight (the repeater echoes it back)
  unsigned long due_ms;      // millis(): start the poll then
  unsigned long deadline_ms; // millis(): give up waiting for the answer then
  uint8_t has_pw;          // a password is stored: the login is admin ONLY (no guest fallback); none: a blank (guest) login
  uint8_t role;            // from the last login reply: 0 unknown, 1 guest, 2 admin
  uint8_t job;             // PJ_*: what the running login is for
  uint8_t asleep;          // 1 = put to sleep by the bot (repeat is off)
  uint8_t wake_tries;      // wake attempts made so far
  uint8_t wake_busy;       // a wake job is queued or running
  uint16_t wake_who;       // who put it to sleep (asked again if it does not wake)
  uint32_t wake_rtc;       // clock (seconds) at which to wake it; 0 = until told to
  unsigned long wake_next_ms;   // millis(): next wake attempt after a failed one
  char pw[POLL_PW_MAX + 1];     // the password, plain text, in flash with the key (see pollKeysPack)
  PollFacts facts;
  PollNb nb[POLL_MAX_NEIGH];
};

struct PollSeen {          // an advert heard from a repeater
  uint8_t used;
  uint8_t hops;
  uint8_t out_len;         // encoded path length of the route TO that repeater (reversed from the advert), or POLL_OUT_UNKNOWN
  uint8_t pub[32];
  uint8_t out_path[POLL_PATH_MAX];
  char name[POLL_NAME_MAX + 1];
  uint32_t heard;          // millis() / 1000 when heard (only used to find the oldest)
};

// ---------------------------------------------------------------------------------------------------------------
// small helpers

static inline char pollLc(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

// Names come from adverts and from channel messages exactly as the repeater's owner typed them, so they can carry padding.
// Whitespace at either END of a name never counts: a space, a tab, a carriage return or line feed, any other control
// character, and a UTF-8 no-break space (C2 A0). Whitespace INSIDE a name is part of the name and is compared exactly.
static inline int pollSpaceAt(const char* s, int len, int at) {   // bytes of a whitespace character that starts at s[at], else 0
  unsigned char c = (unsigned char)s[at];
  if (c <= 0x20 || c == 0x7F) return 1;
  if (c == 0xC2 && at + 1 < len && (unsigned char)s[at + 1] == 0xA0) return 2;
  return 0;
}

// the part of s (len bytes, not necessarily NUL terminated) between its leading and trailing whitespace
static inline void pollNameSpan(const char* s, int len, int* off, int* n) {
  int a = 0, b = len;
  for (int k; a < b && (k = pollSpaceAt(s, len, a)) > 0;) a += k;
  while (b > a) {
    if ((unsigned char)s[b - 1] <= 0x20 || (unsigned char)s[b - 1] == 0x7F) { b--; continue; }
    if (b - 2 >= a && (unsigned char)s[b - 2] == 0xC2 && (unsigned char)s[b - 1] == 0xA0) { b -= 2; continue; }
    break;
  }
  *off = a;
  *n = b - a;
}

// Two names are the same when they are equal ignoring case and any whitespace at their ends. A name with nothing but
// whitespace in it matches nothing.
static inline bool pollNameEqN(const char* a, int alen, const char* b, int blen) {
  int ao, an, bo, bn;
  pollNameSpan(a, alen, &ao, &an);
  pollNameSpan(b, blen, &bo, &bn);
  if (an == 0 || an != bn) return false;
  for (int i = 0; i < an; i++) {
    if (pollLc(a[ao + i]) != pollLc(b[bo + i])) return false;
  }
  return true;
}

static inline bool pollNameEq(const char* a, const char* b) { return pollNameEqN(a, (int)strlen(a), b, (int)strlen(b)); }

// strip the whitespace at both ends of a name in place (used when a name is stored, so it is also shown without padding)
static inline void pollTrimName(char* s) {
  int len = (int)strlen(s), off, n;
  pollNameSpan(s, len, &off, &n);
  if (off > 0) memmove(s, s + off, n);
  s[n] = 0;
}

static inline int pollHexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// 2 to 64 hex characters (even count) -> bytes. Returns the number of bytes, 0 if it is not hex.
static inline int pollParseHex(const char* s, uint8_t* out, int max_bytes) {
  size_t n = strlen(s);
  if (n < 2 || (n & 1) || (int)(n / 2) > max_bytes) return 0;
  for (size_t i = 0; i < n; i += 2) {
    int hi = pollHexVal(s[i]), lo = pollHexVal(s[i + 1]);
    if (hi < 0 || lo < 0) return 0;
    out[i / 2] = (uint8_t)((hi << 4) | lo);
  }
  return (int)(n / 2);
}

// The path of a flood packet lists the repeaters it went through, the one nearest its sender first. A packet sent back
// the other way needs that list reversed (a hash is 1 to 4 bytes: whole hashes are swapped, not single bytes).
// src_len is the packet's encoded path length. Returns the encoded length of the reversed route (0 = zero hops, the
// repeater is a direct neighbour), or POLL_OUT_UNKNOWN when the route does not fit.
static inline uint8_t pollReversePath(const uint8_t* src, uint8_t src_len, uint8_t* dst, size_t dst_cap) {
  uint8_t count = src_len & 63;
  uint8_t hsz = (uint8_t)((src_len >> 6) + 1);
  if (count == 0) return 0;
  if ((size_t)count * hsz > dst_cap) return POLL_OUT_UNKNOWN;
  for (uint8_t i = 0; i < count; i++) {
    memcpy(&dst[(size_t)i * hsz], &src[(size_t)(count - 1 - i) * hsz], hsz);
  }
  return src_len;
}

// ---------------------------------------------------------------------------------------------------------------
// the tables

static inline int pollFindRep(const PollRep* t, int n, const uint8_t* pub) {
  for (int i = 0; i < n; i++) {
    if (t[i].used && memcmp(t[i].pub, pub, 32) == 0) return i;
  }
  return -1;
}

static inline int pollFindRepByName(const PollRep* t, int n, const char* name) {
  for (int i = 0; i < n; i++) {
    if (t[i].used && pollNameEq(t[i].name, name)) return i;
  }
  return -1;
}

// a free slot, or -1 when all are in use (a selected repeater is never replaced: it has to be removed first)
static inline int pollFreeSlot(const PollRep* t, int n) {
  for (int i = 0; i < n; i++) {
    if (!t[i].used) return i;
  }
  return -1;
}

static inline int pollSeenFind(const PollSeen* t, int n, const uint8_t* pub) {
  for (int i = 0; i < n; i++) {
    if (t[i].used && memcmp(t[i].pub, pub, 32) == 0) return i;
  }
  return -1;
}

// remember (or refresh) an advert. Returns the slot.
static inline int pollSeenPut(PollSeen* t, int n, const uint8_t* pub, const char* name, uint8_t hops, uint8_t out_len,
                              const uint8_t* out_path, uint32_t stamp) {
  int i = pollSeenFind(t, n, pub);
  if (i < 0) {
    for (int k = 0; k < n && i < 0; k++) {
      if (!t[k].used) i = k;
    }
    if (i < 0) {   // full: replace the advert heard longest ago
      i = 0;
      for (int k = 1; k < n; k++) {
        if ((int32_t)(t[k].heard - t[i].heard) < 0) i = k;
      }
    }
    memset(&t[i], 0, sizeof(PollSeen));
    t[i].used = 1;
    memcpy(t[i].pub, pub, 32);
  }
  strncpy(t[i].name, name, POLL_NAME_MAX);
  t[i].name[POLL_NAME_MAX] = 0;
  pollTrimName(t[i].name);
  t[i].hops = hops;
  t[i].out_len = out_len;
  if (out_len != POLL_OUT_UNKNOWN && out_len != 0) {
    size_t bytes = (size_t)(out_len & 63) * ((out_len >> 6) + 1);
    if (bytes > POLL_PATH_MAX) {
      t[i].out_len = POLL_OUT_UNKNOWN;
    } else {
      memcpy(t[i].out_path, out_path, bytes);
    }
  }
  t[i].heard = stamp;
  return i;
}

// ---------------------------------------------------------------------------------------------------------------
// the list of selected repeaters, saved to flash: 'P', version 2, count (2 bytes, little endian), then count x (32 byte key +
// 32 byte password). Only 'add', 'remove' and an automatic drop write it. (Passwords are plain text, as agreed.)

#define POLL_KEYS_MAGIC   'P'
#define POLL_KEYS_VERSION 2       // 2: every record is the 32 byte key followed by a 32 byte password (NUL padded, all zero = none)
#define POLL_KEYS_REC     64
#define POLL_KEYS_MAXBYTES (4 + POLL_MAX_REPS * POLL_KEYS_REC)

// returns the number of bytes written to buf (cap must be at least POLL_KEYS_MAXBYTES)
static inline size_t pollKeysPack(const PollRep* t, int n, uint8_t* buf, size_t cap) {
  if (cap < (size_t)POLL_KEYS_MAXBYTES) return 0;
  uint16_t count = 0;
  size_t pos = 4;
  for (int i = 0; i < n; i++) {
    if (!t[i].used) continue;
    memcpy(&buf[pos], t[i].pub, 32);
    memset(&buf[pos + 32], 0, 32);
    if (t[i].has_pw) memcpy(&buf[pos + 32], t[i].pw, POLL_PW_MAX);   // (POLL_PW_MAX + 1 = 32: the last byte stays 0)
    pos += POLL_KEYS_REC;
    count++;
  }
  buf[0] = POLL_KEYS_MAGIC;
  buf[1] = POLL_KEYS_VERSION;
  buf[2] = (uint8_t)(count & 0xFF);
  buf[3] = (uint8_t)(count >> 8);
  return pos;
}

// Reads a saved file. Up to max_keys records are copied: keys (32 bytes each) and pws (32 bytes each, NUL terminated, "" = none).
// Returns the number of records, or -1 when the file is not a valid list.
static inline int pollKeysUnpack(const uint8_t* buf, size_t len, uint8_t* keys, uint8_t* pws, int max_keys) {
  if (len < 4 || buf[0] != POLL_KEYS_MAGIC || buf[1] != POLL_KEYS_VERSION) return -1;
  int count = buf[2] | (buf[3] << 8);
  if (count > POLL_MAX_REPS || len < 4 + (size_t)count * POLL_KEYS_REC) return -1;
  if (count > max_keys) count = max_keys;
  for (int i = 0; i < count; i++) {
    memcpy(&keys[(size_t)i * 32], &buf[4 + (size_t)i * POLL_KEYS_REC], 32);
    memcpy(&pws[(size_t)i * 32], &buf[4 + (size_t)i * POLL_KEYS_REC + 32], 32);
    pws[(size_t)i * 32 + 31] = 0;
  }
  return count;
}

// ---------------------------------------------------------------------------------------------------------------
// the nightly window. Times are Brisbane time (the caller gives the offset). A night starts at POLL_WIN_START_H and has an
// id (the number of days since 1 Jan 1970 of the day it starts on); the window is its first POLL_WIN_LEN_S seconds.
// Returns true inside the window and gives the night id and the seconds since the window started.
static inline bool pollNightInfo(uint32_t rtc, uint32_t valid_after, int32_t utc_offset_s, uint32_t* nid, uint32_t* elapsed) {
  if (rtc < valid_after) return false;
  uint32_t local = rtc + (uint32_t)utc_offset_s;
  uint32_t t = local - (uint32_t)POLL_WIN_START_H * 3600UL;   // seconds since 23:00 of day 0 (local is far above 23 hours)
  *nid = t / 86400UL;
  *elapsed = t % 86400UL;
  return *elapsed < POLL_WIN_LEN_S;
}

// A repeater is polled on alternate nights: the group comes from its key, so it never changes.
static inline int pollGroup(const uint8_t* pub) { return pub[0] & 1; }

// Plan tonight: the repeaters of tonight's group that have not been polled tonight get due times spread evenly over what is
// left of the window, in a random order (seed is any random number). Returns how many were planned.
static inline int pollPlanNight(PollRep* t, int n, uint32_t nid, uint32_t elapsed, uint32_t seed) {
  int idx[POLL_MAX_REPS];
  int cnt = 0;
  for (int i = 0; i < n && cnt < POLL_MAX_REPS; i++) {
    if (!t[i].used || pollGroup(t[i].pub) != (int)(nid & 1) || t[i].night_done == nid + 1) continue;
    idx[cnt++] = i;
  }
  if (seed == 0) seed = 0x9E3779B9UL;
  for (int i = cnt - 1; i > 0; i--) {   // Fisher-Yates with a small xorshift generator
    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
    int j = (int)(seed % (uint32_t)(i + 1));
    int tmp = idx[i]; idx[i] = idx[j]; idx[j] = tmp;
  }
  uint32_t left = elapsed < POLL_WIN_LEN_S ? POLL_WIN_LEN_S - elapsed : 0;
  uint32_t step = cnt > 0 ? left / (uint32_t)cnt : 0;
  for (int k = 0; k < cnt; k++) {
    PollRep* r = &t[idx[k]];
    uint32_t at = elapsed + step * (uint32_t)k + step / 2;
    r->plan_s = (uint16_t)(at > 0xFFFF ? 0xFFFF : at);
    r->night_plan = nid + 1;
  }
  return cnt;
}

// The repeater whose planned time has come (the earliest one first, so a night that was interrupted catches up), or -1.
static inline int pollNextDue(const PollRep* t, int n, uint32_t nid, uint32_t elapsed) {
  int best = -1;
  for (int i = 0; i < n; i++) {
    if (!t[i].used || t[i].night_plan != nid + 1 || t[i].night_done == nid + 1 || t[i].state != PS_IDLE || t[i].pend) continue;
    if (t[i].plan_s > elapsed) continue;
    if (best < 0 || t[i].plan_s < t[best].plan_s) best = i;
  }
  return best;
}

// ---------------------------------------------------------------------------------------------------------------
// neighbour lists

// merge one neighbour into a polled repeater's list: a known key is updated (the newer 'heard' wins), a new key is added;
// when the list is full the neighbour heard longest ago is replaced
static inline void pollMergeNb(PollRep* r, const uint8_t* key, uint32_t heard, int8_t snr) {
  for (int i = 0; i < r->nn; i++) {
    if (memcmp(r->nb[i].key, key, POLL_KEY_LEN) == 0) {
      r->nb[i].fresh = 1;
      if (heard >= r->nb[i].heard) {
        r->nb[i].heard = heard;
        r->nb[i].snr = snr;
      }
      return;
    }
  }
  int use;
  if (r->nn < POLL_MAX_NEIGH) {
    use = r->nn++;
  } else {
    use = 0;
    for (int i = 1; i < r->nn; i++) {
      if (r->nb[i].heard < r->nb[use].heard) use = i;
    }
  }
  memcpy(r->nb[use].key, key, POLL_KEY_LEN);
  r->nb[use].heard = heard;
  r->nb[use].snr = snr;
  r->nb[use].fresh = 1;
}

// A poll starts: nothing has been seen in it yet.
static inline void pollBeginPoll(PollRep* r) {
  for (int i = 0; i < r->nn; i++) r->nb[i].fresh = 0;
}

// A poll ends. When it fetched the repeater's whole list (as many entries as the total it reported), the neighbours it did
// not list any more are dropped, so the stored list is exactly the repeater's. A poll that missed pages keeps the older entries.
// Returns true when the list is complete.
static inline bool pollEndPoll(PollRep* r) {
  int fresh = 0;
  for (int i = 0; i < r->nn; i++) {
    if (r->nb[i].fresh) fresh++;
  }
  if (fresh < r->total) return false;
  int w = 0;
  for (int i = 0; i < r->nn; i++) {
    if (r->nb[i].fresh) {
      if (w != i) r->nb[w] = r->nb[i];
      w++;
    }
  }
  r->nn = (uint8_t)w;
  return true;
}

// 'poll stale': no good poll for POLL_STALE_S (counted from when it was selected if it never had one). Needs a real clock.
static inline bool pollIsStale(const PollRep* r, uint32_t now, uint32_t valid_after) {
  if (now < valid_after) return false;
  uint32_t ref = r->last_ok ? r->last_ok : r->added;
  if (ref < valid_after || ref > now) return false;
  return now - ref >= POLL_STALE_S;
}

// The reply to a neighbours request, after the repeater's own checks: [tag 4][total 2][count 2] then count entries of
// [key POLL_KEY_LEN][heard seconds ago 4][snr 1]. The reply may be padded with zero bytes. Merges the entries into r.
// Returns the number of entries in this reply, or -1 if the reply is not valid.
static inline int pollParseNeighbours(PollRep* r, const uint8_t* data, size_t len, uint32_t now, uint16_t* total_out) {
  if (len < 8) return -1;
  uint16_t total, count;
  memcpy(&total, &data[4], 2);
  memcpy(&count, &data[6], 2);
  const size_t esz = POLL_KEY_LEN + 4 + 1;
  if (count > 64 || 8 + (size_t)count * esz > len) return -1;
  for (uint16_t i = 0; i < count; i++) {
    const uint8_t* e = &data[8 + (size_t)i * esz];
    uint32_t ago;
    memcpy(&ago, &e[POLL_KEY_LEN], 4);
    uint32_t heard = now >= ago ? now - ago : 0;
    pollMergeNb(r, e, heard, (int8_t)e[POLL_KEY_LEN + 4]);
  }
  *total_out = total;
  return (int)count;
}

// ---------------------------------------------------------------------------------------------------------------
// text

static inline void pollFmtSnr(char* out, size_t n, int8_t snr4) {   // "+8.25" (dB x 4 -> text, same as 'snr' replies)
  int a = snr4 < 0 ? -(int)snr4 : (int)snr4;
  snprintf(out, n, "%c%d.%02d", snr4 < 0 ? '-' : '+', a / 4, (a % 4) * 25);
}

static inline void pollFmtAge(char* out, size_t n, uint32_t s) {   // "45s", "5m", "2h", "3d"
  if (s < 60) snprintf(out, n, "%us", (unsigned)s);
  else if (s < 3600) snprintf(out, n, "%um", (unsigned)(s / 60));
  else if (s < 86400) snprintf(out, n, "%uh", (unsigned)(s / 3600));
  else snprintf(out, n, "%ud", (unsigned)(s / 86400));
}

// empty when the age cannot be trusted (the clock is not set, or the entry is from before it was set)
static inline void pollAgeStr(char* out, size_t n, uint32_t now, uint32_t heard, uint32_t valid_after) {
  out[0] = 0;
  if (now < valid_after || heard < valid_after || heard > now) return;
  pollFmtAge(out, n, now - heard);
}

#define POLL_ANS_FOUND    1
#define POLL_ANS_NOTHEARD 0   // the repeater's whole list is known and the id is not in it
#define POLL_ANS_NOTINLIST 2  // the stored list may be incomplete (fewer neighbours stored than the repeater has)

// The answer to 'snr <id>' from one polled repeater, without the repeater's name in front. It looks like the answer a
// repeater gives for itself: "2F1E SNR +8.25dB | Last heard 5m ago" or "2F1E not heard". A short id can match several
// neighbours: the strongest is shown, "(+N more)". Returns POLL_ANS_*.
static inline int pollSnrText(const PollRep* r, const uint8_t* key, int klen, uint32_t now, uint32_t valid_after,
                              char* out, size_t outn) {
  char id[8];
  for (int j = 0; j < klen && j < 3; j++) sprintf(&id[j * 2], "%02X", key[j]);
  int found = 0, best = -1;
  for (int i = 0; i < r->nn; i++) {
    if (memcmp(r->nb[i].key, key, klen) != 0) continue;
    found++;
    if (best < 0 || r->nb[i].snr > r->nb[best].snr
        || (r->nb[i].snr == r->nb[best].snr && r->nb[i].heard > r->nb[best].heard)) best = i;
  }
  if (found) {
    char snr[10], age[12], more[24];
    pollFmtSnr(snr, sizeof(snr), r->nb[best].snr);
    pollAgeStr(age, sizeof(age), now, r->nb[best].heard, valid_after);
    more[0] = 0;
    if (found > 1) snprintf(more, sizeof(more), " (+%d more)", found - 1);
    snprintf(out, outn, "%s SNR %sdB%s%s%s%s", id, snr, age[0] ? " | Last heard " : "", age, age[0] ? " ago" : "", more);
    return POLL_ANS_FOUND;
  }
  if (r->nn >= r->total) {
    snprintf(out, outn, "%s not heard", id);
    return POLL_ANS_NOTHEARD;
  }
  snprintf(out, outn, "%s not in list", id);
  return POLL_ANS_NOTINLIST;
}

// "Neighbours 12, best A3F122 +8.50dB, 7BC011 +6.00dB, 1F22A0 +4.50dB": what 'neighbors summary' gives for a repeater itself.
// The number is the total the polled repeater reported; the three strongest come from what is stored. limit = most characters.
static inline void pollSummaryText(const PollRep* r, char* out, size_t outn, int limit) {
  int top[3] = {-1, -1, -1};
  for (int i = 0; i < r->nn; i++) {
    int cur = i;   // insert into the top 3 (strongest first, newest first on a tie)
    for (int k = 0; k < 3 && cur >= 0; k++) {
      if (top[k] < 0 || r->nb[cur].snr > r->nb[top[k]].snr
          || (r->nb[cur].snr == r->nb[top[k]].snr && r->nb[cur].heard > r->nb[top[k]].heard)) {
        int t = top[k];
        top[k] = cur;
        cur = t;
      }
    }
  }
  int count = r->total > r->nn ? r->total : r->nn;
  snprintf(out, outn, "Neighbours %d", count);
  size_t pos = strlen(out);
  for (int k = 0; k < 3 && top[k] >= 0; k++) {
    char id[8], snr[10], item[40];
    for (int j = 0; j < 3; j++) sprintf(&id[j * 2], "%02X", r->nb[top[k]].key[j]);
    pollFmtSnr(snr, sizeof(snr), r->nb[top[k]].snr);
    int il = snprintf(item, sizeof(item), "%s%s %sdB", k == 0 ? ", best " : ", ", id, snr);
    if ((int)pos + il > limit || pos + (size_t)il >= outn) break;
    memcpy(&out[pos], item, (size_t)il + 1);
    pos += (size_t)il;
  }
}
