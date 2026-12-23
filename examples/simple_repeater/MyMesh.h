#pragma once

#include <Arduino.h>
#include <Mesh.h>
#include <RTClib.h>
#include <target.h>

#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  #include <InternalFileSystem.h>
#elif defined(RP2040_PLATFORM)
  #include <LittleFS.h>
#elif defined(ESP32)
  #include <SPIFFS.h>
  using File = fs::File;
#endif

#ifdef WITH_RS232_BRIDGE
#include "helpers/bridges/RS232Bridge.h"
#define WITH_BRIDGE
#endif

#ifdef WITH_ESPNOW_BRIDGE
#include "helpers/bridges/ESPNowBridge.h"
#define WITH_BRIDGE
#endif

#include <helpers/AdvertDataHelpers.h>
#include <helpers/ArduinoHelpers.h>
#include <helpers/ClientACL.h>
#include <helpers/CommonCLI.h>
#include <helpers/IdentityStore.h>
#include <helpers/SimpleMeshTables.h>
#include <helpers/StaticPoolPacketManager.h>
#include <helpers/StatsFormatHelper.h>
#include <helpers/TxtDataHelpers.h>
#include <helpers/RegionMap.h>
#include <helpers/RoutingPolicy.h>
#include "RateLimiter.h"
#include "SetupBot.h"   // chat style setup over the command channel
#include "PollBot.h"      // poll bot: neighbour lists of selected repeaters, read with a guest login (pure functions and data)
#include "RemoteCli.h"    // remote management of added (standard firmware) repeaters: command classes, paging, time words (pure functions)
#include "ConvTypes.h"    // the conversational command bot: the request structure (the engine itself, ConvBot.h, is only in MyMesh.cpp)
#include "ClockGuard.h"    // keeps the bot's clock honest: drift correction, what a reference tells us, the relay guard (pure functions)
#include "WikiBot.h"      // Wikipedia lookups for the hike bot (pure functions); the network part is WikiNet.h, only in MyMesh.cpp
struct HikeSelf;          // SelfBot.h: the repeater's own readings, for questions put to the trail bot about itself

#ifdef WITH_BRIDGE
extern AbstractBridge* bridge;
#endif

struct RepeaterStats {
  uint16_t batt_milli_volts;
  uint16_t curr_tx_queue_len;
  int16_t  noise_floor;
  int16_t  last_rssi;
  uint32_t n_packets_recv;
  uint32_t n_packets_sent;
  uint32_t total_air_time_secs;
  uint32_t total_up_time_secs;
  uint32_t n_sent_flood, n_sent_direct;
  uint32_t n_recv_flood, n_recv_direct;
  uint16_t err_events;                // was 'n_full_events'
  int16_t  last_snr;   // x 4
  uint16_t n_direct_dups, n_flood_dups;
  uint32_t total_rx_air_time_secs;
  uint32_t n_recv_errors;
};

#ifndef MAX_CLIENTS
  #define MAX_CLIENTS           32
#endif

struct NeighbourInfo {
  mesh::Identity id;
  uint32_t advert_timestamp;
  uint32_t heard_timestamp;
  int8_t snr; // multiplied by 4, user should divide to get float value
  char name[20]; // the name from its advert ("" = not known), for the bot's "who is your loudest neighbour?"
};

#ifndef FIRMWARE_BUILD_DATE
  #define FIRMWARE_BUILD_DATE   "23 Dec 2026"
#endif

#ifndef FIRMWARE_VERSION
  #define FIRMWARE_VERSION   "v1.19"
#endif

#define FIRMWARE_ROLE "repeater"

#define MAX_BLOCKHOP 20   // max repeater IDs in the 'blockhop' list
#define BLOCKHOP_PER_PAGE 5   // entries shown by one 'blockhop list'
#define CHAN_KEY_FILE "/chan_key"
#define CHAN_Q_MAX   6    // channel messages waiting to be posted
#define CHAN_MSG_MAX 150  // max bytes of a channel message ("name: text")
#define CHANALLOW_SLOTS 5   // extra channels 'chanallow set' can hold (besides the command channel and Public)
// Beacon Mode: a chosen message posted to a chosen channel at a chosen interval (off after every boot; the channel is saved)
#define BEACON_MIN_S     1       // shortest interval: 1 second
#define BEACON_MAX_S     86400   // longest interval: 24 h
#define BEACON_FILE      "/beacon_chan"
#define MAX_BLOCKNAME 20        // names in the 'blockname' list
#define BLOCKNAME_LEN 32        // 31 characters + terminator
#define NEIGHBOR_PER_PAGE 6    // most entries shown by one 'neighbors list' page (item 51)
#define BLOCKNAME_PER_PAGE 5    // most entries shown by one 'blockname list'
#define MAX_FILTER_KEYS 4       // extra read-only channel keys ('filterchan')
#define RON_SNAPS 25            // radio-on snapshots kept: boot + one per hourly log moment (25 = exactly 24 h span)

#define POLL_KEYS_FILE "/poll_keys"   // poll bot: the public keys and passwords of the selected repeaters (PollBot.h pollKeysPack)
#define CLOCK_FILE     "/clock"       // the clock's drift correction (ppm) and whether it has been learned
#define WIFI_FILE      "/wifi"        // WiFi name, password and on / off (the Wikipedia lookup for the hike bot)
#define CB_NAME_MAX_H  31             // (the same as CB_NAME_MAX in CmdBot.h, which only MyMesh.cpp includes)
#define BOT_KEY_FILE "/bot_key"   // trail bot channel key (item 32), same layout as /chan_key
#define TEST_KEY_FILE "/test_key" // #test channel keys ('testchan'): TEST_CH_MAX records of 33 bytes, same layout as /chan_key
#define TEST_CH_MAX  3            // most test channels at once (one on/off switch for all of them)
#define CALC_KEY_FILE "/calc_key" // calculator channel key ('calcchan'): same layout as /bot_key
#define RELAY_KEY_FILE "/relay_key" // relay channel key ('relaychan'): same layout as /bot_key
#define BOT_MSG_MAX  150          // trail bot: max bytes of a message INCLUDING "<node name>: "
#define BOT_Q_MAX    4            // trail bot: most messages one request can produce
#define BOT_ANS_MAX  3            // trail bot: answers waiting to be sent at once (a request is ignored when the queue is full)
#define BOT_FIFO_MAX (BOT_ANS_MAX * BOT_Q_MAX)   // trail bot: messages waiting (3 answers of up to 4 messages)
#define BOT_CD_MAX   8            // trail bot: people whose per-user cooldown is tracked
#define SLEEPOFF_MAX        4                         // command channel '!sleep cycle off <name>': most repeaters waiting at once
#define SLEEPOFF_NAME_MAX   31
#define SLEEPOFF_WAIT_MS    (65UL * 60UL * 1000UL)    // wait this long for the repeater to be awake (one full cycle and a margin)
#define SLEEPOFF_RETRY_MS   60000UL                   // send once more in the same awake window if it did not answer
#define SLEEPOFF_QUIET_MS   (5UL * 60UL * 1000UL)     // after sending in a window, wait for the next window
#define BOT_RELAY_CMD_MAX   10    // relay channel: commands on the relay list ('relaychan relay add')
#define BOT_RELAY_REPLIES   10    // relay: most repeater replies kept for one relay
#define BOT_RELAY_NAME_MAX  31    // relay: repeater name length kept (same as a node name)
#define BOT_RELAY_TEXT_MAX  96    // relay: reply text kept per repeater (longer replies are cut)
#define BOT_RELAY_WORD_MAX  15    // relay: command word length
#define BOT_RELAY_ARG_MAX   20    // relay: longest argument and longest target name (longer requests are ignored)
#define BOT_RELAY_CD_MAX    8     // relay: users / commands whose cooldown is tracked
#define BOT_RELAY_USER_CD_MS  (10UL * 60UL * 1000UL)  // one relay to 'all' per person per 10 minutes
#define BOT_RELAY_NAMED_CD_MS (2UL * 60UL * 1000UL)   // one relay to a named repeater per person per 2 minutes (own timer)
#define BOT_RELAY_CMD_CD_MS  (2UL * 60UL * 1000UL)    // one relay per command + target per 2 minutes
#define BOT_RELAY_ALL_MS    90000UL                   // collect replies for 90 s after a command to 'all'
#define BOT_RELAY_NAMED_MS  20000UL                   // ... or 20 s after a command to one repeater
#define BOT_RELAY_POST_MS   120000UL                  // give up if the command could not be posted within 2 minutes
#define BOT_CH_BOT   0            // which channel a request came from / a reply goes to
#define BOT_CH_TEST  1            // test channel slot i (0 to TEST_CH_MAX-1) is channel BOT_CH_TEST + i
#define BOT_CH_CALC  (BOT_CH_TEST + TEST_CH_MAX)   // the calculator channel ('calcchan'): answers only maths and unit conversions
#define BOT_CH_RELAY (BOT_CH_CALC + 1)             // the relay channel ('relaychan'): the only place relay commands are accepted

#define PACKET_LOG_FILE  "/packet_log"

class DriftRTCClock;   // (DriftClock.h, included by main.cpp and MyMesh.cpp)

class MyMesh : public mesh::Mesh, public CommonCLICallbacks, public SetupHost {
  FILESYSTEM* _fs;
  uint32_t last_millis;
  uint64_t uptime_millis;
  unsigned long next_local_advert, next_flood_advert;
  bool _logging;
  NodePrefs _prefs;
  ClientACL  acl;
  CommonCLI _cli;
  uint8_t reply_data[MAX_PACKET_PAYLOAD];
  uint8_t reply_path[MAX_PATH_SIZE];
  uint8_t reply_path_len;
  TransportKeyStore key_store;
  RegionMap region_map, temp_map;
  RegionEntry* load_stack[8];
  RegionEntry* recv_pkt_region;
  TransportKey default_scope;
  RateLimiter discover_limiter, anon_limiter;
  uint32_t pending_discover_tag;
  unsigned long pending_discover_until;
  bool region_load_active;
  unsigned long dirty_contacts_expiry;
#if MAX_NEIGHBOURS
  NeighbourInfo neighbours[MAX_NEIGHBOURS];
#endif
  CayenneLPP telemetry;
  unsigned long set_radio_at, revert_radio_at;
  bool sleep_pending, sleeping;
  unsigned long sleep_start_at, sleep_wake_at;
  bool rem_awake;                  // the radio was woken only to send a reminder (during a sleep cycle)
  unsigned long rem_back_at;       // the normal wake time of that sleep, restored when the reminder has gone out
  uint32_t sleep_duration_ms;

  // sleep cycle + battery monitor (+ hourly battery log)
  bool cycle_active, sleep_auto_enabled;
  bool blockhop_auto_enabled;   // item 49: automatic blockhop adding from heard adverts (RAM only, on after boot)
  unsigned long cycle_awake_until;
  bool batt_check_armed;
  unsigned long next_batt_check;
  uint8_t batt_low_count, batt_crit_count;
  uint32_t batt_check_n;
  uint16_t batt_log[24];
  int16_t temp_log[24];   // chip temperature, tenths of a degree C (INT16_MIN = no reading)
  uint8_t batt_log_head, batt_log_count;
  uint16_t batt_prev24;        // the reading the newest one replaced = exactly 24 h older (item 33)
  bool batt_trend_valid;       // true once 25 hourly readings exist
  uint32_t radio_on_total_ms;  // radio-on time added up (wraps; only differences are used) (item 34)
  uint32_t radio_on_since_ms;  // millis() when the radio last came on
  uint32_t ron_snap_t[RON_SNAPS];    // millis() at boot and at every hourly log moment
  uint32_t ron_snap_on[RON_SNAPS];   // radio-on total at those moments
  uint8_t ron_snap_head, ron_snap_n;

  // 'blockhop' list (RAM only): repeaters whose relayed packets (first hop) we refuse to forward
  struct BlockHopEntry {
    uint8_t key[3];          // first bytes of the repeater's public key (= its path hash)
    uint8_t len;             // 1..3 valid bytes in key, 0 = unused slot
    bool is_auto;            // added automatically from an advert
    uint32_t hits;           // packets blocked
    unsigned long last_hit_ms;
    unsigned long last_activity_ms;
  };
  BlockHopEntry blockhop[MAX_BLOCKHOP];

  // 'blockname' list (RAM only): senders on the Public / filter channels whose messages we refuse to relay
  struct BlockNameEntry {
    char name[BLOCKNAME_LEN];   // as typed, "" = unused slot. A trailing '*' matches any name starting with the text before it
    uint32_t hits;              // messages blocked
    unsigned long last_hit_ms;
  };
  BlockNameEntry blockname[MAX_BLOCKNAME];
  bool block_name_hit;          // set while ONE packet is processed: its sender is on the blockname list (cleared in onRecvPacket)
  mesh::GroupChannel public_chan;   // built-in Public channel key. Read-only: name check only, never commands
  struct FilterKey {
    bool set;
    uint8_t len;
    mesh::GroupChannel ch;
  };
  FilterKey filter_keys[MAX_FILTER_KEYS];   // extra read-only channel keys (RAM only)

  // 'chanallow' relay whitelist (RAM only, off after every boot)
  bool chanallow_on;
  uint8_t chanallow_extra_hash[CHANALLOW_SLOTS];   // extra allowed channel hashes, in the order added (oldest first)
  uint8_t chanallow_extra_n;                       // how many of the slots are in use
  uint32_t chanallow_dropped;       // channel messages not relayed
  uint32_t chanallow_adv_dropped;   // flood adverts not relayed (item 36)

  // trail bot (item 32): own channel + key, answers "!trail" / "!town" messages. Off after every boot.
  bool bot_key_set, bot_on;
  uint8_t bot_key_len;
  mesh::GroupChannel bot_chan;
  // test channels ('testchan', up to TEST_CH_MAX such as #test): each has its own key and answers only the signal-test commands
  // ('!test', '!ping' ...). One on/off switch for all of them, off after every boot.
  bool test_on;
  bool test_slot_set[TEST_CH_MAX];
  uint8_t test_key_len[TEST_CH_MAX];
  mesh::GroupChannel test_chans[TEST_CH_MAX];
  uint32_t test_replies;
  // calculator channel ('calcchan'): one channel with its own key, answers only maths and unit conversions (CalcBot.h).
  // Off after every boot, uses no memory slot, shares the reply queue and the per-person cooldown.
  bool calc_key_set, calc_on;
  uint8_t calc_key_len;
  mesh::GroupChannel calc_chan;
  uint32_t calc_replies;
  // relay channel ('relaychan'): its own key. Relay commands ("!ver all") are accepted ONLY here, never on the bot or test channels,
  // and nothing else is read on it except "!help" / "!relay". Off after every boot, uses no memory slot, shares the reply queue.
  bool relay_key_set, relay_on;
  uint8_t relay_key_len;
  mesh::GroupChannel relay_chan;
  uint32_t relay_replies;
  // reply queue shared by both channels: up to BOT_ANS_MAX answers, each of up to BOT_Q_MAX messages, sent oldest first
  char bot_q[BOT_FIFO_MAX][BOT_MSG_MAX + 1];   // messages waiting to be posted
  uint8_t bot_q_n;                          // messages waiting (0 = nothing queued)
  uint8_t bot_ans_n;                        // answers waiting
  uint8_t bot_ans_len[BOT_ANS_MAX];         // messages still to send of each waiting answer
  uint8_t bot_ans_ch[BOT_ANS_MAX];          // channel of each waiting answer (BOT_CH_BOT, or BOT_CH_TEST + slot)
  uint16_t bot_ans_who[BOT_ANS_MAX];        // who asked (hash of the sender name, 0 = nobody: 'botchan say')
  unsigned long bot_next_send_at;
  struct BotCooldown {                      // per-person cooldown: no new answer for 10 s after their last one
    uint16_t id;                            // hash of the sender name, 0 = free
    unsigned long ready_at;
  };
  BotCooldown bot_cd[BOT_CD_MAX];
  uint32_t bot_replies;

  // relay ('relaychan relay'): a "!<command> <target>" on the RELAY channel is posted as "<command target>" on the command
  // channel; the replies are collected and posted back, each with its repeater's name. One relay at a time. RAM only.
  struct RelayCmd {
    char word[BOT_RELAY_WORD_MAX + 1];
    uint8_t has_arg;            // 1 = the command takes exactly one argument
    uint8_t targets;            // 1 = 'all' only, 2 = a named repeater only, 3 = both
  };
  struct RelayCd {              // a cooldown: no new relay for this person / command until ready_at
    uint16_t id;                // hash, 0 = free
    unsigned long ready_at;
  };
  struct RelayEntry {
    char name[BOT_RELAY_NAME_MAX + 1];
    char text[BOT_RELAY_TEXT_MAX + 1];
  };
  RelayCmd relay_cmds[BOT_RELAY_CMD_MAX];
  uint8_t relay_n;
  RelayCd relay_user_cd[BOT_RELAY_CD_MAX];    // per person, requests to 'all'
  RelayCd relay_named_cd[BOT_RELAY_CD_MAX];   // per person, requests to a named repeater
  RelayCd relay_cmd_cd[BOT_RELAY_CD_MAX];
  bool relay_active;
  uint8_t relay_phase;          // 0 = command waiting to be posted, 1 = collecting replies, 2 = results waiting to be queued
  bool relay_all, relay_unsent;
  bool relay_conflict;          // another 'get' command was on the channel at the same time (get answers do not name their setting)
  bool relay_foreign_get;       // a 'get' command from someone else was heard ...
  unsigned long relay_foreign_get_at;   // ... and its answers can still be arriving until this time
  uint8_t relay_ch;             // channel the request came from (the results go back there)
  char relay_line[BOT_RELAY_WORD_MAX + BOT_RELAY_ARG_MAX + 2];   // "ver" or "snr 2F1E"
  char relay_target[BOT_RELAY_ARG_MAX + 1];                      // "all" or a repeater name
  unsigned long relay_deadline;
  uint8_t relay_count, relay_over;   // replies kept / replies beyond the ones kept
  uint8_t relay_nh;                  // 'snr ... all': replies that said "not heard" (counted, never shown)
  RelayEntry relay_ent[BOT_RELAY_REPLIES];
  uint32_t last_post_ts;        // timestamp of the last message this node posted on the command channel

  // poll bot (PollBot.h): logs in to repeaters you select (!poll add name|key) as a guest and keeps their neighbour lists.
  // Works only on a trail bot (bot channel key set) with the command channel key set. Allocated on first use. RAM only.
  PollRep* poll_reps;           // selected repeaters (POLL_MAX_REPS), NULL until the first poll command
  PollSeen* poll_seen;          // adverts heard from repeaters, so 'poll add <name>' can find them
  bool poll_auto;               // '!poll auto on|off': the nightly polling window (on after boot)
  uint32_t poll_plan_night;     // night id + 1 that has been planned (0 = none yet)
  uint32_t poll_sum_night;      // night id + 1 whose failure summary has been posted
  int8_t poll_cur;              // slot being polled, -1 = none
  bool poll_gap_on;             // waiting out the gap after the last poll
  unsigned long poll_gap_until;


  // ---- remote management of added repeaters (RemoteCli.h) and the conversational command bot (ConvBot.h) ----
  // A job = log in to one added repeater (with its stored password: admin only; without one: a blank, guest login) and send it one
  // CLI command, a status request or a telemetry request. One job runs at a time (it uses the poll machinery: poll_cur), after any
  // poll that was asked for by a command and before the scheduled polls. All in RAM.
  enum { RD_RAW = 0, RD_CONV = 1, RD_SLEEP = 2, RD_WAKE = 3, RD_AUTOWAKE = 4 };   // what happens with the answer
  #define RJ_Q_MAX 8
  struct RemoteJob {
    uint8_t used;
    int8_t slot;               // the repeater (poll_reps slot)
    uint8_t kind;              // PJ_CLI / PJ_STATUS / PJ_TELEM
    uint8_t deliver;           // RD_*
    uint8_t topic;             // CT_*: what the answer is for (RD_CONV)
    uint8_t step;              // sleep / wake: 0 = the set, 1 = the check
    uint16_t who;              // who asked (0 = nobody)
    uint32_t minutes;          // RD_SLEEP: how long (0 = until woken)
    uint8_t idlen;
    uint8_t id[3];
    char cli[CV_CLI_LEN + 1];
  };
  RemoteJob rj_q[RJ_Q_MAX];
  RemoteJob rj_cur;            // the job that is running (used = 1) on poll_cur
  uint16_t poll_ask_who;       // who asked for the poll that is running (a conversation answer or a retry question follows)
  int8_t poll_ask_slot;
  uint8_t poll_ask_topic;      // CT_NEIGH or CT_SNR
  uint8_t poll_ask_idlen;
  uint8_t poll_ask_id[3];
  char* rc_held[POLL_MAX_REPS];        // the rest of a long reply, for '!more <name>' (malloc'd, dropped by the next command to that repeater)
  uint16_t rc_held_len[POLL_MAX_REPS];
  uint16_t rc_held_pos[POLL_MAX_REPS];
  struct LaterReq {            // "try again later": RAM only; dropped if the radio was asleep when it fell due
    uint8_t used;
    uint16_t who;
    uint32_t due_rtc;
    CvIntent in;
  };
  LaterReq later_q[4];
  uint16_t later_note_who[4];  // people to tell (at their next message) that a retry was dropped
  uint8_t later_note_n;
  struct TrailFetch {          // a live request to a trailbot repeater on the channel, waiting for the ledger to learn the answer
    uint8_t on;
    uint16_t who;
    uint8_t topic;
    char name[CB_NAME_MAX_H + 1];
    uint32_t before;           // the ledger time stamp of that value when asked
    unsigned long deadline_ms;
  };
  TrailFetch tfetch;
  // Wikipedia for the hike bot (WikiBot.h, WikiNet.h): only on the bot channel, only with a connection, after the hike bot had nothing
  struct WikiReq {
    uint8_t mode;               // 0 search, 1 list of choices, 2 a chosen title
    char q[160];                // the question, to pick the answering sentence
    uint8_t on;
    uint16_t who;
    uint8_t ch;
    char term[WK_TERM_MAX + 1];
    unsigned long deadline_ms;
    char fb[BOT_Q_MAX][BOT_MSG_MAX + 1];   // the normal hike bot reply, used when there is no answer
    uint8_t fb_n;
  };
  WikiReq wk;
  unsigned long wk_next_ms;    // one lookup every 5 seconds at most
  struct WkMore {              // the rest of an article introduction, for '!more' in the hike channel (per person)
    uint16_t who;
    unsigned long stamp;
    int pos;
    char text[WK_TEXT_MAX + 1];
  };
  WkMore* wk_more;              // 4 entries, in PSRAM
  int wk_more_n;                // 4, or 0 if there was no memory
  struct WkChoice {             // open "which one?" lists, answered with !1 to !5 (10 minutes)
    uint16_t who;
    uint8_t n;
    unsigned long expires_ms;
    char q[160];
    char title[WK_CHOICES][WK_TITLE_MAX + 1];
  };
  WkChoice wk_choice[4];
  bool wikiPick(uint16_t who, uint8_t ch, int num);
  bool wifi_on;                // '!wifi on|off' (kept in flash with the name and password)
  char wifi_ssid[33];
  char wifi_pass[65];


  // ---- the clock guard (ClockGuard.h): your messages correct the bot's clock; relays need a recent check ----
  DriftRTCClock* drift;            // the clock the mesh reads (main.cpp): carries the software drift correction
  ClockModel clk;                  // what the last references told us
  uint32_t last_clk_ts;            // the newest message stamp used as a reference (a replay never counts twice)
  uint32_t last_cmd_post_ts;       // the stamp of the last <...> command the bot posted (the next must be newer)
  unsigned long clk_note_ms;       // the last "relay held" note (at most one an hour)

  int16_t cmd_hops;             // hops the channel command being run took to reach us (-1 = not from the channel)
  bool sleep_cmd_flag;          // set by startSleep(): the command being run started a sleep
  bool cmd_to_all;              // true while a channel command addressed to 'all' is being run
  bool neighbor_alert_enabled;   // item 53: post 'New neighbour discovered' (RAM only, on after boot)
  bool disc_report_on;           // item 52: a channel 'discover neighbors' is waiting to post its follow-up
  uint8_t disc_heard, disc_new;  // item 52: answers heard / of them new neighbours, during that discover
  unsigned long disc_report_at;  // item 52: when the follow-up is due
  uint8_t list_pages_kind;      // which list list_pages_pending sends: 0 = blockname, 1 = neighbors (item 51)
  uint8_t list_pages_pending;   // 'blockname list' over the channel: total pages to send (0 = just the one reply) (item 38)

  // warnings / notices
  uint8_t hot_count;
  bool hot_msg_sent, crit_msg_sent;
  uint8_t blk_pending[MAX_BLOCKHOP][3];   // newly auto-blocked IDs not yet announced
  uint8_t blk_pending_len[MAX_BLOCKHOP];
  uint8_t blk_pending_n;
  bool blk_msg_armed;
  unsigned long blk_next_msg;
  unsigned long sleep_deadline;           // sleep starts at the latest here, even if channel messages are still queued

  // channel posting (key is kept in RAM only, lost on reboot)
  bool chan_key_set;
  uint8_t chan_key_len;
  mesh::GroupChannel chan;
  struct ChanQueued {
    char text[CHAN_MSG_MAX + 1];
    uint32_t gap_after_ms;
    bool is_report;
    bool is_relay;     // the bot's relay command: posting it starts the reply collection window
  };
  ChanQueued chan_q[CHAN_Q_MAX];
  uint8_t chan_q_n;
  uint16_t chan_enq_count;   // counts every message queued (item 44: shows whether a command queued a reply)
  bool reboot_pending;           // item 46: a channel 'reboot' is waiting for its reply to go out
  unsigned long reboot_deadline; // item 46: restart by this time even if the reply is stuck
  bool chan_gap_on;
  unsigned long chan_next_send_at;
  bool report_armed;
  unsigned long report_due_at;
  uint32_t last_cmd_ts;   // newest channel command accepted (older/equal ones are ignored: replay protection)
  uint32_t last_bang_ts;  // newest '!' message the poll / conversation bot has handled (its own replay protection)
  bool from_channel;      // true while a command received on the channel is being run
  unsigned long sleep_target_at;   // 'sleep until': the wake time, counted from the command
  bool sleep_target_abs;
  bool busy_armed;                 // sending seen recently ...
  unsigned long busy_until;        // ... radio stays on until a quiet period has passed
  // chat setup ("!setup"): the dialogue, and what was running (saved on change, so "!setup last" can bring it back)
  SetupBot setup_bot;
  SetupState su_prev, su_now;      // as saved before this boot / scratch
  bool su_have_prev;
  uint32_t su_hash, su_last_ts;
  unsigned long su_check_at;
  void suCapture(SetupState& s);
  void suLoadState();
  void suSaveIfChanged();
  void suSay(const char* msg) override;
  void suCmd(const char* cli, char* reply) override;
  bool suAvailable(int item) override;
  int  suSaved(int item, int slot) override;
  void suSetWifi(const char* name, const char* pass) override;
  void suSwitch(int item, bool on) override;
  void suShow() override;
  void suRestore() override;
  bool boot_notice_pending, boot_notice_armed;   // 'Rebooted' channel message after start-up
  unsigned long boot_notice_at;
  // watchdog / radio health (item 43)
  bool wdt_feed_ok;               // false = main loop stops feeding the hardware watchdog, so it reboots the node
  uint32_t wd_last_tick;          // millis() at the previous watchdogService() pass
  uint32_t wd_last_sent;          // radio sent counter at the previous pass
  uint32_t wd_tx_stuck_ms;        // awake ms with packets queued and nothing sent
  bool wd_tx_restarted;           // radio already restarted for this stuck spell
  uint32_t wd_last_rx;            // radio received counter (good + bad packets) at the previous pass
  uint32_t wd_silence_ms;         // awake ms with nothing heard
  bool wd_silence_msg_sent;       // 'No packets heard' already posted for this silent spell
  bool wd_grace_over;             // node has been up long enough for a radio check to cause a reboot
  float pending_freq;
  float pending_bw;
  uint8_t pending_sf;
  uint8_t pending_cr;
  int  matching_peer_indexes[MAX_CLIENTS];
#if defined(WITH_RS232_BRIDGE)
  RS232Bridge bridge;
#elif defined(WITH_ESPNOW_BRIDGE)
  ESPNowBridge bridge;
#endif

  bool putNeighbour(const mesh::Identity& id, uint32_t timestamp, float snr, const char* name = NULL);   // returns true when the repeater is a new neighbour (item 53)
  uint8_t handleLoginReq(const mesh::Identity& sender, const uint8_t* secret, uint32_t sender_timestamp, const uint8_t* data, bool is_flood);
  bool handleSleepCommands(uint32_t sender_timestamp, char* command, char* reply);
  bool handleSleepCommandsInner(uint32_t sender_timestamp, char* command, char* reply);
  void startSleep(uint32_t duration_ms, bool absolute = false);
  void radioSleep(uint32_t duration_ms);
  void radioWake();
  void stopSleepCycle();
  void batteryMonitor();
  void watchdogService();
  void radioRestart();
  void formatBattLog(char* reply);
  void formatBattPct(char* reply);
  void formatBattTrend(char* reply);
  uint32_t radioOnMs() const;
  void ronSnapshot();
  int radioOnPercentSinceOldest() const;
  int radioOnPercentTrend() const;
  void formatTempLog(char* reply);
  bool blockHopCheck(const mesh::Packet* packet);
  bool blockHopAdd(const uint8_t* key, uint8_t len, bool is_auto);
  void formatBlockHopList(char* reply, int page);
  uint8_t blockNameCount() const;
  void blockNameCheckText(const char* text);
  int formatBlockNameList(char* reply, int page);   // returns the number of pages
  bool botSameAsCommandChannel(const mesh::GroupChannel& ch) const;
  const char* botKeyConflict(const mesh::GroupChannel& ch, uint8_t which, int skip_slot) const;
  int testCount() const;
  void saveBotKey();
  void loadBotKey();
  void saveTestKeys();
  void loadTestKeys();
  void saveCalcKey();
  void loadCalcKey();
  void calcChanCommand(const char* sub, char* reply);
  void saveRelayKey();
  void loadRelayKey();
  void relayChanCommand(const char* sub, char* reply);   // relaychan [get]|set|clear|on|off|say|relay ...
  void relayHelp(uint16_t who, uint8_t ch);              // "!help" / "!relay" on the relay channel: the commands that work right now
  void handleBotMessage(const char* text, int hops, float snr, int rssi, uint8_t ch);
  bool postBotMessage(const char* text, uint8_t ch);
  void botService();
  int remindDecide(bool radio_quiet, uint32_t* now_out);   // reminders: what to do now (RemindBot.h remindSleepStep)
  void remindService();                                    // post a due reminder, or wake the radio just for it
  bool remindSleepBack(bool radio_quiet);                  // back to sleep after a reminder wake: true if the radio went to sleep
  void botQueueClear();
  void botQueueDropChannel(uint8_t ch_lo, uint8_t ch_hi);
  void botCommit(uint8_t ch, uint16_t who, int n, bool spread);
  bool botUserBlocked(uint16_t id) const;
  void botUserDone(uint16_t id);
  void botChanCommand(const char* sub, char* reply);
  bool chanCommandAllowed(const char* buf, bool to_all) const;   // the commands the repeaters accept over the command channel
  int relayFind(const char* word) const;
  bool relayCdBlocked(const RelayCd* t, uint16_t id) const;
  void relayCdSet(RelayCd* t, uint16_t id, uint32_t ms);
  bool relayRequest(const char* req, uint16_t who, uint8_t ch);
  void relayCollect(const char* text);
  void cmdbotHear(const char* text, uint32_t ts);      // command channel bot (CmdBot.h), and the "!poll" commands (ts = the message time)
  void botSelfReadings(struct HikeSelf* s);            // trail bot: battery, neighbours, temperature ... for "how are you feeling?"
  void cmdbotAnswer(const char* q, int32_t sod);
  void relayPosted();
  void relayService();
  void relayDeliver();
  void relayCommand(const char* sub, char* reply);
  bool pollEnabled() const { return bot_key_set && chan_key_set; }   // poll bot: only a trail bot polls
  // command channel '!sleep cycle off <name>': the bot sends <sleep cycle off name> when that repeater is awake (it hears nothing asleep)
  struct SleepOff {
    bool used;
    uint8_t win_sends;               // sends made in the awake window that is running (0, 1, 2)
    char name[SLEEPOFF_NAME_MAX + 1];
    unsigned long deadline_ms;       // give up then
    unsigned long retry_ms;          // send once more then, if there was no answer
    unsigned long quiet_until_ms;    // no send triggered by the ledger before this (the window is over)
  };
  SleepOff sleepoff[SLEEPOFF_MAX];
  void sleepOffCommand(const char* name);
  void sleepOffSend(SleepOff* s);
  void sleepOffHear(const char* text);
  void sleepOffService();
  void pollForgetLedger();   // poll bot: a repeater that is in the command channel ledger and has answered snr is dropped from the poll
  int pollScheduled();       // poll bot: the repeater to poll now inside the nightly window (-1 = none); posts the failure summary after it
  bool pollFailSummary(uint32_t plan_id);
  void pollSaveKeys();       // poll bot: write the selected keys to flash
  void pollLoadKeys();       // poll bot: read them back at boot
  bool pollInitSeen();
  bool pollInitReps();
  void pollAbort();
  void pollAdvertSeen(const mesh::Packet* packet, const mesh::Identity& id, const uint8_t* app_data, size_t app_len);
  bool pollQueueNow(int slot);
  void pollService();
  void pollSendPacket(PollRep* r, mesh::Packet* pkt, bool direct);
  void pollSendLogin(PollRep* r);
  void pollSendReq(PollRep* r);
  void pollFinish(PollRep* r, bool ok);
  void pollOnResponse(int slot, const uint8_t* data, size_t len);
  // remote management (RemoteCli.h) and the conversational bot (ConvBot.h)
  int pollFindTarget(const char* text);   // the one selected repeater a name or key start names: its slot, -1 none, -2 more than one
  static bool rcTargetThunk(void* ctx, const char* text);
  bool rjEnqueue(int slot, uint8_t kind, uint8_t deliver, uint8_t topic, uint16_t who, const char* cli, uint32_t minutes, const uint8_t* id, uint8_t idlen);
  bool rjStartNext();
  void pollSendCli(PollRep* r, const char* cli);
  void pollSendStat(PollRep* r, uint8_t req_type);
  void pollOnText(int slot, const uint8_t* data, size_t len);
  void rjFinish(PollRep* r, int result, const char* text);
  void rjLearn(PollRep* r, const char* cli, const char* text);
  void rjSleepDone(PollRep* r, const RemoteJob& job, int result, const char* text);
  const char* pollRouteSleeper(const PollRep* r);
  const char* pollRouteVia(const PollRep* via);
  void rcSendBatch(int slot);
  void trailAsk(uint16_t who, int topic, const char* name, const uint8_t* id, int idlen);
  void rcPost(int slot, const char* text, uint16_t who);
  void rcMore(int slot, uint16_t who);
  void wakeService(uint32_t rtc);
  int convBuildNames();
  bool convHear(const char* body, uint16_t who, bool raw_form);
  void convExecute(uint16_t who, const CvIntent& in);
  void convReadOne(uint16_t who, const CvIntent& in, int name_idx);
  bool convSavedAdded(PollRep* r, int topic, bool fresh, char* out, int cap);
  bool convSavedTrail(const char* name, int topic, char* out, int cap);
  void convAskFailed(uint16_t who, const char* name, bool no_reply, bool allow_retry = true);
  void convService();
  void convScheduleLater(uint16_t who, const CvIntent& in);
  void wikiService();
  bool wikiStart(uint16_t who, uint8_t ch, const char* term, int fb_n, const char* question = "", int mode = 0);
  bool wikiMore(uint16_t who, uint8_t ch);
  unsigned long selfh_next_ms;  // hourly sample for the self questions
  void selfSample();
  bool wifiCommand(const char* args);
  void wifiSaveLoad(bool save);
  void clockFix(const char* text, uint32_t ts);
  void clockApply(int r, uint32_t set_to, int32_t dp, uint32_t now, int32_t err);
  void clockGuardNote(bool catching_up, uint32_t age);
  bool clockCmdOk();   // may a <...> command be posted now? (every poster of one asks)
  bool clockCommand(const char* args);
  void clockSaveLoad(bool save);
  void pollListReply(bool stale);
  void pollChannelCommand(const char* args);
  void pollRelayScan(int want, RelayEntry* out, int* elig, int* nh);   // poll bot: the selected repeaters' answers for the relay in progress
  int pollKeyTarget(const char* target);   // selected repeaters whose key starts with the hex target (0 = not a key or no match)
  void testChanCommand(const char* sub, char* reply);
  void chanEnqueueSoon(const char* text, bool is_relay = false);                   // items 52 and 53: an automatic message that goes out as soon as possible
  void neighbourAlert(const mesh::Identity& id, int8_t snr4);   // item 53
  void discoverReportService();                             // item 52: 'Discover: N heard, M new'
  void formatSnrReply(char* reply, const char* hex);   // item 50: 'snr <id>'
  void formatNeighborSummary(char* reply);            // item 51: 'neighbors summary'
  int formatNeighborList(char* reply, int page);      // item 51: 'neighbors list [page]', returns the number of pages
  bool chanAllowBlocks(const mesh::Packet* packet);
  void chanAllowAdd(uint8_t h, char* reply);
  bool setChannelKey(const char* key);
  void saveChannelKey();
  void loadChannelKey();
  void queueReport();
  void formatStatus(char* reply);
  bool postChannel(const char* text);
  void chanEnqueue(const char* text, uint32_t gap_after_ms, bool is_report = false, bool is_relay = false);
  void chanDropReports();
  void chanService();
  // Beacon Mode (off after every boot)
  bool beacon_on;                       // sending is enabled
  bool beacon_chan_set;                 // a channel has been set
  bool beacon_is_name;                  // channel was given as a #name (false = a key: only its hash is ever shown)
  uint32_t beacon_interval_s;           // seconds between beacons
  char beacon_name[32];                 // the #name, lowercase (only when beacon_is_name)
  mesh::GroupChannel beacon_chan;       // destination channel
  char beacon_msg[CHAN_MSG_MAX + 1];    // outgoing text ("" = not set)
  unsigned long beacon_next_at;         // millis() when the next beacon is due
  uint32_t beacon_sent;                 // beacons sent since boot
  uint8_t beacon_key_len;
  bool postBeacon();
  bool handleBeaconCommand(char* command, char* reply);
  void beaconService();
  void saveBeaconChannel();
  void loadBeaconChannel();
  void dailyReport();
  void noteAutoBlock(const uint8_t* key, uint8_t len);
  void blockNoticeService();
  void handleChannelCommand(const char* text, uint32_t ts, int hops);
  bool chanClockSync(const char* text, uint32_t ts, uint32_t* behind_s, bool* was_unset);   // item 44
  void chanClockNotice(uint32_t behind_s, bool was_unset, bool after_reply);               // item 44
  uint8_t handleAnonRegionsReq(const mesh::Identity& sender, uint32_t sender_timestamp, const uint8_t* data);
  uint8_t handleAnonOwnerReq(const mesh::Identity& sender, uint32_t sender_timestamp, const uint8_t* data);
  uint8_t handleAnonClockReq(const mesh::Identity& sender, uint32_t sender_timestamp, const uint8_t* data);
  int handleRequest(ClientInfo* sender, uint32_t sender_timestamp, uint8_t* payload, size_t payload_len);
  mesh::Packet* createSelfAdvert();

  File openAppend(const char* fname);
  bool isLooped(const mesh::Packet* packet, const uint8_t max_counters[]);

protected:
  float getAirtimeBudgetFactor() const override {
    return _prefs.airtime_factor;
  }

  bool allowPacketForward(const mesh::Packet* packet) override;
  const char* getLogDateTime() override;
  void logRxRaw(float snr, float rssi, const uint8_t raw[], int len) override;

  void logRx(mesh::Packet* pkt, int len, float score) override;
  void logTx(mesh::Packet* pkt, int len) override;
  void logTxFail(mesh::Packet* pkt, int len) override;
  int calcRxDelay(float score, uint32_t air_time) const override;

  uint32_t getRetransmitDelay(const mesh::Packet* packet) override;
  uint32_t getDirectRetransmitDelay(const mesh::Packet* packet) override;

  int getInterferenceThreshold() const override {
    return _prefs.interference_threshold;
  }
  bool getCADEnabled() const override {
    return _prefs.cad_enabled;
  }
  int getAGCResetInterval() const override {
    return ((int)_prefs.agc_reset_interval) * 4000;   // milliseconds
  }
  uint8_t getExtraAckTransmitCount() const override {
    return _prefs.multi_acks;
  }

#if ENV_INCLUDE_GPS == 1
  void applyGpsPrefs() {
    sensors.setSettingValue("gps", _prefs.gps_enabled?"1":"0");
  }
#endif

  mesh::DispatcherAction onRecvPacket(mesh::Packet* pkt) override;

  void onAnonDataRecv(mesh::Packet* packet, const uint8_t* secret, const mesh::Identity& sender, uint8_t* data, size_t len) override;
  int searchPeersByHash(const uint8_t* hash) override;
  void getPeerSharedSecret(uint8_t* dest_secret, int peer_idx) override;
  void onAdvertRecv(mesh::Packet* packet, const mesh::Identity& id, uint32_t timestamp, const uint8_t* app_data, size_t app_data_len);
  void onPeerDataRecv(mesh::Packet* packet, uint8_t type, int sender_idx, const uint8_t* secret, uint8_t* data, size_t len) override;
  int searchChannelsByHash(const uint8_t* hash, mesh::GroupChannel channels[], int max_matches) override;
  void onGroupDataRecv(mesh::Packet* packet, uint8_t type, const mesh::GroupChannel& channel, uint8_t* data, size_t len) override;
  bool onPeerPathRecv(mesh::Packet* packet, int sender_idx, const uint8_t* secret, uint8_t* path, uint8_t path_len, uint8_t extra_type, uint8_t* extra, uint8_t extra_len) override;
  void onControlDataRecv(mesh::Packet* packet) override;

  void sendFloodReply(mesh::Packet* packet, unsigned long delay_millis, uint8_t path_hash_size);

public:
  MyMesh(mesh::MainBoard& board, mesh::Radio& radio, mesh::MillisecondClock& ms, mesh::RNG& rng, mesh::RTCClock& rtc, mesh::MeshTables& tables);

  void setDriftClock(DriftRTCClock* d) { drift = d; }
  void begin(FILESYSTEM* fs);
  void sendNodeDiscoverReq();
  const char* getFirmwareVer() override { return FIRMWARE_VERSION; }
  const char* getBuildDate() override { return FIRMWARE_BUILD_DATE; }
  const char* getRole() override { return FIRMWARE_ROLE; }
  const char* getNodeName() { return _prefs.node_name; }
  NodePrefs* getNodePrefs() {
    return &_prefs;
  }

  void savePrefs() override {
    _cli.savePrefs(_fs);
  }

  void sendFloodScoped(const TransportKey& scope, mesh::Packet* pkt, uint32_t delay_millis, uint8_t path_hash_size);

  // CommonCLICallbacks
  void applyTempRadioParams(float freq, float bw, uint8_t sf, uint8_t cr, int timeout_mins) override;
  bool sleepFor(uint32_t duration_ms) override;
  bool formatFileSystem() override;
  void sendSelfAdvertisement(int delay_millis, bool flood) override;
  void updateAdvertTimer() override;
  void updateFloodAdvertTimer() override;

  void setLoggingOn(bool enable) override { _logging = enable; }

  void eraseLogFile() override {
    _fs->remove(PACKET_LOG_FILE);
  }

  void dumpLogFile() override;
  void setTxPower(int8_t power_dbm) override;
  void formatNeighborsReply(char *reply) override;
  void removeNeighbor(const uint8_t* pubkey, int key_len) override;
  void formatStatsReply(char *reply) override;
  void formatRadioStatsReply(char *reply) override;
  void formatPacketStatsReply(char *reply) override;
  void startRegionsLoad() override;
  bool saveRegions() override;
  void onDefaultRegionChanged(const RegionEntry* r) override;

  mesh::LocalIdentity& getSelfId() override { return self_id; }

  void saveIdentity(const mesh::LocalIdentity& new_id) override;
  void clearStats() override;

  void handleCommand(uint32_t sender_timestamp, char* command, char* reply);
  void loop();

#if defined(WITH_BRIDGE)
  void setBridgeState(bool enable) override {
    if (enable == bridge.isRunning()) return;
    if (enable)
    {
      bridge.begin();
    }
    else 
    {
      bridge.end();
    }
  }

  void restartBridge() override {
    if (!bridge.isRunning()) return;
    bridge.end();
    bridge.begin();
  }
#endif

  // To check if there is pending work
  bool hasPendingWork() const;

  // true while timed channel work is waiting (ESP32 only): the main loop must not light-sleep for up to 30 s then
  bool needsFastLoop() const {
#if defined(ESP32)
    return sleep_pending || ((chan_q_n > 0 || bot_q_n > 0 || relay_active || poll_cur >= 0 || wk.on || tfetch.on) && !sleeping)
           || (beacon_on && !sleeping && millisHasNowPassed(beacon_next_at - 35000UL));   // a beacon is due within 35 s
#else
    return false;
#endif
  }

  // false once a radio check has decided the node must be rebooted: main.cpp then stops feeding the hardware watchdog
  bool watchdogFeedOk() const { return wdt_feed_ok; }

  bool setRxBoostedGain(bool enable) override;

  #if defined(USE_LR2021)
  virtual bool configSideDetectors(const uint8_t sideDetSFs[], uint8_t num, float bw) override;
  #endif

};
