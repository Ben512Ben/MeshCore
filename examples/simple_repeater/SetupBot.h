#pragma once
// SetupBot.h - chat style setup of the bots over the command channel ("!setup", "!yes", "!no" ...).
// Pure logic (testable on a PC): everything it reads or changes goes through SetupHost.
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#define SU_TIMEOUT_MS  (5UL * 60UL * 1000UL)
#define SU_MSG_MAX     115    // leaves room for "<node name>: " in one channel message
#define SU_HIST        24     // steps '!back' can return through
#define SU_REPLY_MAX   192

#define SU_RELAY_MAX   10
#define SU_FILTER_MAX  4
#define SU_NAME_MAX    20
#define SU_NAME_LEN    32
#define SU_HOP_MAX     20

// what was running: saved to flash on every change, read back by "!setup last". The beacon is never part of it.
enum { SUF_BOT = 1, SUF_TEST = 2, SUF_CALC = 4, SUF_WIFI = 8, SUF_POLL = 16, SUF_CHANALLOW = 32,
       SUF_HOPAUTO = 64, SUF_SLEEPAUTO = 128, SUF_ALERTS = 256, SUF_RELAYCH = 512 };
struct SetupState {
  uint32_t magic;
  uint16_t flags;
  uint8_t allow_set, allow_hash;
  struct { char word[16]; uint8_t has_arg, targets; } relay[SU_RELAY_MAX];
  struct { uint8_t len; uint8_t key[32]; } filter[SU_FILTER_MAX];
  char name[SU_NAME_MAX][SU_NAME_LEN];
  struct { uint8_t len; uint8_t key[3]; } hop[SU_HOP_MAX];   // only the ones you added yourself
  uint8_t allow_more[4];   // allowed channels 2 to 5 (allow_set = how many, allow_hash = the first). Added last: older files end before it
};
#define SU_STATE_MAGIC 0x31505553UL   // "SUP1"

enum { SUI_BOT = 0, SUI_TEST, SUI_CALC, SUI_WIFI, SUI_POLL, SUI_BEACON, SUI_RELAYCH, SUI_RELAY,
       SUI_CHANALLOW, SUI_FILTER, SUI_NAME, SUI_HOP, SUI_SLEEP, SUI_ALERTS, SUI_COUNT };

class SetupHost {
public:
  virtual void suSay(const char* msg) = 0;
  virtual void suCmd(const char* cli, char* reply) = 0;   // runs a normal CLI command; an error reply starts with "Err"
  virtual bool suAvailable(int item) = 0;                 // false: not built into this firmware
  virtual int  suSaved(int item, int slot) = 0;           // something already saved / listed (count, or 0 / 1)
  virtual void suSetWifi(const char* name, const char* pass) = 0;
  virtual void suSwitch(int item, bool on) = 0;           // items without a CLI switch (WiFi, auto poll)
  virtual void suShow() = 0;                              // posts what is on and off
  virtual void suRestore() = 0;                           // turns on what was running before the reboot
};

static const char* const su_title[SUI_COUNT] = { "HikeBot", "test channels", "calculator", "WiFi", "auto poll", "beacon",
  "relay channel", "relay commands", "channel allow", "filter channels", "name blocking", "hop blocking", "auto-sleep", "neighbour alerts" };

static bool suWord(const char* a, const char* w) {   // same word, ignoring case
  while (*a && *w) {
    char c = *a, d = *w;
    if (c >= 'A' && c <= 'Z') c += 32;
    if (c != d) return false;
    a++; w++;
  }
  return *a == 0 && *w == 0;
}

// "!setup hikebot" -> the item(s) it names. first..last inclusive; false = unknown name
static bool suItemByName(const char* n, int* first, int* last) {
  static const struct { const char* n; int a, b; } t[] = {
    {"hikebot", SUI_BOT, SUI_BOT}, {"botchan", SUI_BOT, SUI_BOT}, {"test", SUI_TEST, SUI_TEST}, {"testchan", SUI_TEST, SUI_TEST},
    {"calc", SUI_CALC, SUI_CALC}, {"calcchan", SUI_CALC, SUI_CALC}, {"wifi", SUI_WIFI, SUI_WIFI}, {"poll", SUI_POLL, SUI_POLL},
    {"beacon", SUI_BEACON, SUI_BEACON}, {"relay", SUI_RELAYCH, SUI_RELAY}, {"relaychan", SUI_RELAYCH, SUI_RELAYCH}, {"chanallow", SUI_CHANALLOW, SUI_CHANALLOW},
    {"filterchan", SUI_FILTER, SUI_FILTER}, {"blockname", SUI_NAME, SUI_NAME}, {"blockhop", SUI_HOP, SUI_HOP},
    {"filters", SUI_CHANALLOW, SUI_HOP}, {"sleep", SUI_SLEEP, SUI_SLEEP}, {"alerts", SUI_ALERTS, SUI_ALERTS} };
  for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
    if (suWord(n, t[i].n)) { *first = t[i].a; *last = t[i].b; return true; }
  }
  return false;
}

class SetupBot {
  enum { S_IDLE = 0, S_PROMPT, S_ASK, S_CHANGE, S_VALUE, S_PASS, S_ADD, S_MSG_CHANGE, S_MSG, S_SECS, S_CLEAR, S_LIST, S_ON };
  struct Pos { uint8_t item, step, slot; };
  SetupHost* h;
  Pos p, hist[SU_HIST];
  int nh, last_item;
  uint32_t last_ms, secs;
  const char* lead;   // put in front of the next question ("Added. ")
  char ssid[34];

  void say(const char* s) { h->suSay(s); }
  void finish() { p.step = S_IDLE; nh = 0; }

  void question() {
    char q[SU_MSG_MAX + 1];
    const char* t = su_title[p.item];
    int it = p.item;
    q[0] = 0;
    switch (p.step) {
      case S_ASK: snprintf(q, sizeof(q), "Set up %s? !yes / !no", t); break;
      case S_CHANGE:
        if (it == SUI_TEST) snprintf(q, sizeof(q), "Test channel %d key is saved. Change it? !yes / !no", p.slot);
        else if (it == SUI_WIFI) snprintf(q, sizeof(q), "A WiFi network is saved. Change it? !yes / !no");
        else if (it == SUI_BEACON) snprintf(q, sizeof(q), "Beacon channel is saved. Change it? !yes / !no");
        else if (it == SUI_CHANALLOW) snprintf(q, sizeof(q), "Extra allowed channels are set. Add or clear? !yes / !no");
        else snprintf(q, sizeof(q), "%s key is saved. Change it? !yes / !no", t);
        break;
      case S_VALUE:
        if (it == SUI_TEST) snprintf(q, sizeof(q), "Send test channel %d key: !#name or !key", p.slot);
        else if (it == SUI_WIFI) snprintf(q, sizeof(q), "Send the WiFi network name, starting with !");
        else if (it == SUI_BEACON) snprintf(q, sizeof(q), "Send beacon channel: !#name or !key");
        else if (it == SUI_RELAYCH) snprintf(q, sizeof(q), "Send relay channel key: !#name or !key (relay commands work only there)");
        else if (it == SUI_CHANALLOW) snprintf(q, sizeof(q), "Channel to add: !#name, !2-char hash, or !none to clear all");
        else snprintf(q, sizeof(q), "Send %s key: !#name or !key", t);
        break;
      case S_PASS: snprintf(q, sizeof(q), "Send the WiFi password, starting with ! (!none if open)"); break;
      case S_ADD: snprintf(q, sizeof(q), "Add test channel %d? !yes / !no", p.slot); break;
      case S_MSG_CHANGE: snprintf(q, sizeof(q), "A beacon message is set. Change it? !yes / !no"); break;
      case S_MSG: snprintf(q, sizeof(q), "Send the beacon message, starting with !"); break;
      case S_SECS: snprintf(q, sizeof(q), "Beacon every how many seconds? !1 to !86400"); break;
      case S_CLEAR: snprintf(q, sizeof(q), "%s: %d saved. Clear them? !yes / !no", t, h->suSaved(it, 0)); break;
      case S_LIST:
        if (it == SUI_RELAY) snprintf(q, sizeof(q), "Add relay (works on the relay channel only): !<command> [arg] <all|named|both>, or !done");
        else if (it == SUI_FILTER) snprintf(q, sizeof(q), "Add filter channel: !#name or !key, or !done");
        else if (it == SUI_NAME) snprintf(q, sizeof(q), "Block a sender: !name (end with * for a prefix), or !done");
        else snprintf(q, sizeof(q), "Block a repeater: !id (2, 4 or 6 hex), or !done");
        break;
      case S_ON:
        if (it == SUI_TEST) snprintf(q, sizeof(q), "Activate test channels? !yes / !no");
        else if (it == SUI_POLL || it == SUI_SLEEP || it == SUI_ALERTS || it == SUI_WIFI) snprintf(q, sizeof(q), "Turn %s on? !yes / !no", t);
        else if (it == SUI_HOP) snprintf(q, sizeof(q), "Turn automatic hop blocking on? !yes / !no");
        else if (it == SUI_RELAYCH) snprintf(q, sizeof(q), "Activate the relay channel? !yes / !no");
        else snprintf(q, sizeof(q), "Activate %s? !yes / !no", t);
        break;
    }
    if (lead != NULL) {
      char m[SU_MSG_MAX + 1];
      snprintf(m, sizeof(m), "%s%s", lead, q);
      lead = NULL;
      say(m);
    } else say(q);
  }

  void go(int step, int slot) {   // next question of this item (remembered for '!back')
    if (nh == SU_HIST) { memmove(hist, hist + 1, sizeof(Pos) * (SU_HIST - 1)); nh--; }
    hist[nh++] = p;
    p.step = (uint8_t)step;
    p.slot = (uint8_t)slot;
    question();
  }

  void nextItem() {
    int i = p.item + 1;
    while (i <= last_item && !h->suAvailable(i)) i++;
    if (i > last_item) {
      finish();
      say("Setup finished");
      h->suShow();
      return;
    }
    if (nh == SU_HIST) { memmove(hist, hist + 1, sizeof(Pos) * (SU_HIST - 1)); nh--; }
    hist[nh++] = p;
    p.item = (uint8_t)i; p.step = S_ASK; p.slot = 0;
    question();
  }

  // the first question after "yes, set this item up"
  void enter() {
    int it = p.item;
    if (it == SUI_BOT || it == SUI_CALC || it == SUI_RELAYCH || it == SUI_WIFI || it == SUI_BEACON || it == SUI_CHANALLOW) go(h->suSaved(it, 0) ? S_CHANGE : S_VALUE, 0);
    else if (it == SUI_TEST) go(h->suSaved(it, 1) ? S_CHANGE : S_VALUE, 1);
    else if (it == SUI_RELAY || it == SUI_FILTER || it == SUI_NAME || it == SUI_HOP) go(h->suSaved(it, 0) ? S_CLEAR : S_LIST, 0);
    else go(S_ON, 0);
  }

  void testAfter(int slot) {   // what follows test channel 'slot'
    if (slot < 3) {
      int n = slot + 1;
      go(h->suSaved(SUI_TEST, n) ? S_CHANGE : S_ADD, n);
    } else testActivate();
  }
  void testActivate() {
    if (h->suSaved(SUI_TEST, 1) || h->suSaved(SUI_TEST, 2) || h->suSaved(SUI_TEST, 3)) go(S_ON, 0);
    else nextItem();
  }

  void listDone() {
    if (p.item == SUI_HOP) go(S_ON, 0);
    else nextItem();
  }

  // runs a CLI command; on an error it is shown and the question repeated
  bool run(const char* fmt, const char* a) {
    char cli[200], reply[SU_REPLY_MAX];
    snprintf(cli, sizeof(cli), fmt, a);
    reply[0] = 0;
    h->suCmd(cli, reply);
    if (strncmp(reply, "Err", 3) == 0) {
      reply[SU_MSG_MAX] = 0;
      say(reply);
      question();
      return false;
    }
    return true;
  }

  void onYesNo(bool yes) {
    int it = p.item;
    switch (p.step) {
      case S_PROMPT:
        if (yes) startAll(); else { finish(); say("OK, everything stays off. !setup any time"); }
        break;
      case S_ASK: if (yes) enter(); else nextItem(); break;
      case S_CHANGE:
        if (yes) go(S_VALUE, p.slot);
        else if (it == SUI_TEST) testAfter(p.slot);
        else if (it == SUI_BEACON) go(h->suSaved(it, 1) ? S_MSG_CHANGE : S_MSG, 0);
        else go(S_ON, 0);
        break;
      case S_ADD:
        if (yes) go(S_VALUE, p.slot);
        else if (p.slot == 2 && h->suSaved(SUI_TEST, 3)) go(S_CHANGE, 3);
        else testActivate();
        break;
      case S_MSG_CHANGE: go(yes ? S_MSG : S_SECS, 0); break;
      case S_CLEAR:
        if (yes) {
          const char* c = it == SUI_RELAY ? "relaychan relay clear" : it == SUI_FILTER ? "filterchan clear all"
                          : it == SUI_NAME ? "blockname clear" : "blockhop clear";
          if (!run("%s", c)) return;
        }
        go(S_LIST, 0);
        break;
      case S_ON:
        if (it == SUI_BOT) { if (!run("botchan %s", yes ? "on" : "off")) return; }
        else if (it == SUI_TEST) { if (!run("testchan %s", yes ? "on" : "off")) return; }
        else if (it == SUI_CALC) { if (!run("calcchan %s", yes ? "on" : "off")) return; }
        else if (it == SUI_RELAYCH) { if (!run("relaychan %s", yes ? "on" : "off")) return; }
        else if (it == SUI_BEACON) {
          if (yes) {
            char n[12];
            snprintf(n, sizeof(n), "%lu", (unsigned long)secs);
            if (!run("beacon %s", n)) return;
          } else if (!run("%s", "beacon off")) return;
        }
        else if (it == SUI_CHANALLOW) { if (!run("chanallow %s", yes ? "on" : "off")) return; }
        else if (it == SUI_HOP) { if (!run("blockhop auto %s", yes ? "on" : "off")) return; }
        else if (it == SUI_SLEEP) { if (!run("sleep auto %s", yes ? "on" : "off")) return; }
        else if (it == SUI_ALERTS) { if (!run("neighbors alert %s", yes ? "on" : "off")) return; }
        else h->suSwitch(it, yes);
        nextItem();
        break;
      default: break;
    }
  }

  void onValue(const char* v) {
    int it = p.item;
    char slot_fmt[24];
    switch (p.step) {
      case S_VALUE:
        if (it == SUI_BOT) { if (run("botchan set %s", v)) go(S_ON, 0); }
        else if (it == SUI_CALC) { if (run("calcchan set %s", v)) go(S_ON, 0); }
        else if (it == SUI_RELAYCH) { if (run("relaychan set %s", v)) go(S_ON, 0); }
        else if (it == SUI_TEST) {
          snprintf(slot_fmt, sizeof(slot_fmt), "testchan set %d %%s", p.slot);
          if (run(slot_fmt, v)) testAfter(p.slot);
        }
        else if (it == SUI_WIFI) {
          if (strlen(v) > 32) { say("Err - WiFi name too long (32 characters)"); question(); return; }
          snprintf(ssid, sizeof(ssid), "%s", v);
          go(S_PASS, 0);
        }
        else if (it == SUI_BEACON) { if (run("beacon set %s", v)) go(h->suSaved(it, 1) ? S_MSG_CHANGE : S_MSG, 0); }
        else if (it == SUI_CHANALLOW) {
          if (run(suWord(v, "none") ? "chanallow clear" : "chanallow set %s", v)) go(S_ON, 0);
        }
        break;
      case S_PASS:
        if (strlen(v) > 63) { say("Err - WiFi password too long (63 characters)"); question(); return; }
        h->suSetWifi(ssid, suWord(v, "none") ? "" : v);
        go(S_ON, 0);
        break;
      case S_MSG: if (run("beacon send %s", v)) go(S_SECS, 0); break;
      case S_SECS: {
        char* end = NULL;
        unsigned long n = (v[0] >= '0' && v[0] <= '9') ? strtoul(v, &end, 10) : 0;
        if (end == NULL || *end != 0 || n < 1 || n > 86400UL) { say("Err - 1 to 86400 seconds"); question(); return; }
        secs = (uint32_t)n;
        go(S_ON, 0);
        break;
      }
      case S_LIST: {
        const char* f = it == SUI_RELAY ? "relaychan relay add %s" : it == SUI_FILTER ? "filterchan set %s"
                        : it == SUI_NAME ? "blockname add %s" : "blockhop add %s";
        if (run(f, v)) { lead = "Added. "; question(); }
        break;
      }
      default: break;
    }
  }

  void startAll() {
    nh = 0;
    last_item = SUI_COUNT - 1;
    p.item = SUI_BOT; p.step = S_ASK; p.slot = 0;
    question();
  }

public:
  SetupBot() : h(NULL), nh(0), last_item(0), last_ms(0), secs(300), lead(NULL) { p.item = 0; p.step = S_IDLE; p.slot = 0; ssid[0] = 0; }
  void attach(SetupHost* host) { h = host; }
  bool active() const { return p.step != S_IDLE; }

  void bootPrompt(uint32_t now_ms) {
    p.item = 0; p.step = S_PROMPT; p.slot = 0; nh = 0; last_ms = now_ms;
    say("Run setup? !yes / !no / !last");
  }

  void tick(uint32_t now_ms) {
    if (p.step == S_IDLE || now_ms - last_ms < SU_TIMEOUT_MS) return;
    bool quiet = p.step == S_PROMPT;   // nobody answered the boot question: say nothing more
    finish();
    if (!quiet) say("Setup timed out. !setup to start again");
  }

  // body = a command channel message without the "name: " part. Returns true if it was for the setup bot.
  bool hear(const char* body, uint32_t now_ms) {
    while (*body == ' ') body++;
    if (*body != '!') return false;
    char v[160];
    const char* s = body + 1;
    while (*s == ' ') s++;
    snprintf(v, sizeof(v), "%s", s);
    int n = (int)strlen(v);
    while (n > 0 && v[n - 1] == ' ') v[--n] = 0;
    tick(now_ms);

    if (n >= 5 && (n == 5 || v[5] == ' ')) {
      char w[6];
      memcpy(w, v, 5);
      w[5] = 0;
      if (suWord(w, "setup")) {
        const char* a = v + 5;
        while (*a == ' ') a++;
        last_ms = now_ms;
        int f, l;
        if (*a == 0) bootPrompt(now_ms);   // the same question as after a reboot, so !last is offered again
        else if (suWord(a, "show")) h->suShow();
        else if (suWord(a, "last")) { finish(); h->suRestore(); }
        else if (suItemByName(a, &f, &l)) {
          if (!h->suAvailable(f)) { say("That isn't built into this firmware"); return true; }
          nh = 0; last_item = l;
          p.item = (uint8_t)f; p.step = S_ASK; p.slot = 0;
          if (f == l) enter(); else question();   // you named it: no "set up?" question
          nh = 0;
        }
        else say("Try !setup, !setup show, !setup last or !setup hikebot, beacon, wifi ...");
        return true;
      }
    }

    if (p.step == S_IDLE || n == 0) return false;
    bool yes = suWord(v, "yes"), no = suWord(v, "no");
    if (p.step == S_PROMPT) {   // only !yes / !no / !last belong to the boot question
      if (suWord(v, "last")) { finish(); h->suRestore(); return true; }
      if (!yes && !no) return false;
      last_ms = now_ms;
      onYesNo(yes);
      return true;
    }
    last_ms = now_ms;
    if (suWord(v, "stop")) { finish(); say("Setup stopped. Changes so far are kept"); return true; }
    if (suWord(v, "again")) { question(); return true; }
    if (suWord(v, "skip")) { nextItem(); return true; }
    if (suWord(v, "back")) {
      if (nh > 0) p = hist[--nh];
      question();
      return true;
    }
    if (p.step == S_LIST && suWord(v, "done")) { listDone(); return true; }
    bool value_step = p.step == S_VALUE || p.step == S_PASS || p.step == S_MSG || p.step == S_SECS || p.step == S_LIST;
    if (value_step) { onValue(v); return true; }
    if (p.step == S_CHANGE && suWord(v, "keep")) no = true;
    if (p.step == S_CHANGE && suWord(v, "change")) yes = true;
    if (yes || no) onYesNo(yes);
    else { say("Please answer !yes or !no (!stop ends setup)"); question(); }
    return true;
  }
};
