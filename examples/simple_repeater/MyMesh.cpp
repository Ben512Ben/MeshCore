#include "MyMesh.h"
#include "HikeBot.h"    // one bot for every "!" message: trails, hiking help, signal test and chat (uses TrailBot.h, ChatBot.h)
#include "CmdBot.h"     // command channel bot: remembers what the repeaters post there and answers "!" questions (pure functions)
#include "PollBot.h"    // poll bot: neighbour lists of selected repeaters (pure functions; the radio side is in the "poll bot" section below)
#include "DriftClock.h"  // the clock the mesh reads: hardware clock + software drift correction (main.cpp passes it in)
#include "ConvBot.h"    // conversational command bot: sentences to requests (pure functions; the radio side is in the "remote management" section)
#if defined(ESP32) && defined(WIKI_ENABLED)
  #include "WikiNet.h"  // WiFi + HTTPS fetch for the hike bot's Wikipedia lookups (ESP32 only, switched on in platformio.ini)
#endif
#include <new>
#include <algorithm>
#ifdef HELTEC_LORA_V4
#include <driver/gpio.h>   // gpio_pulldown_en() for DIO1 while the radio sleeps
#endif

/* ------------------- Sleep cycle / battery settings ------------------- */

#define BATT_CHECK_MS     (5UL * 60UL * 1000UL)   // battery check interval
#define BATT_LOW_MV       3500                    // start sleep cycle below this (3 checks in a row)
#define BATT_LOW_COUNT    3
#define BATT_CRIT_MV      3200                    // last resort: reboot below this (2 checks in a row)
#define BATT_CRIT_COUNT   2                       //   so the board's boot lock takes over
#define CYCLE_STOP_MV     4050                    // sleep cycle ends at/above this (4.05 V = 87%)
#define CYCLE_SLEEP_MS    (57UL * 60UL * 1000UL)  // sleep cycle: radio off
#define CYCLE_AWAKE_MS    (3UL * 60UL * 1000UL)   // sleep cycle: radio on
#define BRISBANE_UTC_OFFSET_SECS  (10L * 3600L)   // 'sleep until' uses Brisbane time (UTC+10, no DST)
#define CLOCK_VALID_AFTER 1767225600UL            // 1 Jan 2026: any earlier clock is considered 'not set'

// seconds since power on, never wraps (millis() does after 49 days): must be called at least once every few weeks
static uint32_t cmdbotNow() {
  static uint32_t last = 0;
  static uint64_t acc = 0;
  uint32_t m = millis();
  acc += (uint32_t)(m - last);
  last = m;
  return (uint32_t)(acc / 1000ULL);
}
#define CLOCK_SYNC_MARGIN_S 300UL                 // item 44: a channel message moves the clock only if it is more than 5 min ahead (or the clock is unset)
#define CLI_REPLY_MAX     150                     // keep replies well inside the 160 byte CLI buffer
#define HOT_START_C       60                      // chip temperature warning: 60C or more ...
#define HOT_COUNT         3                       //   ... for 3 checks in a row
#define HOT_RESUME_C      50                      //   re-armed once it falls below 50C
#define CRIT_WARN_MV      3300                    // 'battery critical' channel warning below this
#define REPORT_INTERVAL_MS (24UL * 60UL * 60UL * 1000UL)  // daily report: every 24h from boot
#define CHAN_GAP_MS       60000                   // gap between automatic channel messages
#define DISCOVER_REPORT_MS 62000                  // item 52: the discover answers are collected for 60 s, then reported
#define CHAN_PAIR_GAP_MS  10000                   // gap between the two daily report messages
#define BLOCK_NOTICE_GAP_MS (60UL * 60UL * 1000UL)  // at most one auto-block notice per hour
#define SLEEP_MSG_WAIT_MS 150000                  // sleep waits at most this long for queued channel messages
#define REBOOT_WAIT_MS    20000UL                 // item 46: a channel 'reboot' restarts after its reply has gone out, or after this at the latest
#define BOT_FIRST_MIN_MS  2000                    // trail bot: first reply 2 to 10 s after the request ...
#define BOT_FIRST_MAX_MS  10000
#define BOT_GAP_MS        5000                    //   ... then 5 s between the messages of one answer
#define BOT_USER_COOLDOWN_MS 5000                 //   ... and one person gets no new answer for  5 s after their last message
#define TX_QUIET_MS       6000                    // radio never goes to sleep until this long after the last queued send
#define STAGGER_BASE_S    112                     // reply delay of a sleep command sent to 'all': 112 s at 0 hops ...
#define STAGGER_STEP_S    10                      //   ... 10 s less per hop ...
#define STAGGER_SPREAD_S  8                       //   ... plus a random 0..8 s ...
#define STAGGER_FLOOR_S   5                       //   ... and never less than 5 s (so the furthest repeaters sleep first)
#define WD_TX_STUCK_MS    (10UL * 60UL * 1000UL)  // watchdog: packets queued but none sent for this long (radio awake) = stuck
#define WD_SILENCE_MS     (24UL * 60UL * 60UL * 1000UL)  // watchdog: this much awake time with nothing heard = silent
#define WD_REBOOT_GRACE_MS (6UL * 60UL * 60UL * 1000UL)  // a radio check may only cause a reboot once the node has been up this long
#define WD_SILENCE_ACTION 0                       // 0 = silence rule only posts a message; 1 = it also restarts the radio

/* ------------------------------ Config -------------------------------- */

#ifndef LORA_FREQ
  #define LORA_FREQ 915.0
#endif
#ifndef LORA_BW
  #define LORA_BW 250
#endif
#ifndef LORA_SF
  #define LORA_SF 10
#endif
#ifndef LORA_CR
  #define LORA_CR 5
#endif
#ifndef LORA_TX_POWER
  #define LORA_TX_POWER 20
#endif

#ifndef ADVERT_NAME
  #define ADVERT_NAME "repeater"
#endif
#ifndef ADVERT_LAT
  #define ADVERT_LAT 0.0
#endif
#ifndef ADVERT_LON
  #define ADVERT_LON 0.0
#endif

#ifndef ADMIN_PASSWORD
  #define ADMIN_PASSWORD "password"
#endif

#ifndef SERVER_RESPONSE_DELAY
  #define SERVER_RESPONSE_DELAY 300
#endif

#ifndef TXT_ACK_DELAY
  #define TXT_ACK_DELAY 200
#endif

#define FIRMWARE_VER_LEVEL       2

#define REQ_TYPE_GET_STATUS         0x01 // same as _GET_STATS
#define REQ_TYPE_KEEP_ALIVE         0x02
#define REQ_TYPE_GET_TELEMETRY_DATA 0x03
#define REQ_TYPE_GET_ACCESS_LIST    0x05
#define REQ_TYPE_GET_NEIGHBOURS     0x06
#define REQ_TYPE_GET_OWNER_INFO     0x07     // FIRMWARE_VER_LEVEL >= 2

#define RESP_SERVER_LOGIN_OK        0 // response to ANON_REQ

#define ANON_REQ_TYPE_REGIONS      0x01
#define ANON_REQ_TYPE_OWNER        0x02
#define ANON_REQ_TYPE_BASIC        0x03   // just remote clock

#define CLI_REPLY_DELAY_MILLIS      600

#define LAZY_CONTACTS_WRITE_DELAY    5000

bool MyMesh::putNeighbour(const mesh::Identity &id, uint32_t timestamp, float snr, const char* name) {
#if MAX_NEIGHBOURS // check if neighbours enabled
  // find existing neighbour, else use least recently updated
  uint32_t oldest_timestamp = 0xFFFFFFFF;
  NeighbourInfo *neighbour = &neighbours[0];
  bool known = false;
  for (int i = 0; i < MAX_NEIGHBOURS; i++) {
    // if neighbour already known, we should update it
    if (id.matches(neighbours[i].id)) {
      neighbour = &neighbours[i];
      known = true;
      break;
    }

    // otherwise we should update the least recently updated neighbour
    if (neighbours[i].heard_timestamp < oldest_timestamp) {
      neighbour = &neighbours[i];
      oldest_timestamp = neighbour->heard_timestamp;
    }
  }

  // update neighbour info
  if (!known) neighbour->name[0] = 0;   // a recycled slot must not keep the old repeater's name
  neighbour->id = id;
  neighbour->advert_timestamp = timestamp;
  neighbour->heard_timestamp = getRTCClock()->getCurrentTime();
  neighbour->snr = (int8_t)(snr * 4);
  if (name && name[0]) {   // the name from its advert (printable characters only)
    int k = 0;
    for (; name[k] && k < (int)sizeof(neighbour->name) - 1; k++) neighbour->name[k] = (name[k] >= 32 && name[k] < 127) ? name[k] : '?';
    neighbour->name[k] = 0;
  }
  if (!known) {   // item 53: a repeater that was not in the table
    neighbourAlert(id, neighbour->snr);
    return true;
  }
#endif
  return false;
}

uint8_t MyMesh::handleLoginReq(const mesh::Identity& sender, const uint8_t* secret, uint32_t sender_timestamp, const uint8_t* data, bool is_flood) {
  ClientInfo* client = NULL;
  if (data[0] == 0) {   // blank password, just check if sender is in ACL
    client = acl.getClient(sender.pub_key, PUB_KEY_SIZE);
    if (client == NULL) {
    #if MESH_DEBUG
      MESH_DEBUG_PRINTLN("Login, sender not in ACL");
    #endif
    }
  }
  if (client == NULL) {
    uint8_t perms;
    if (strcmp((char *)data, _prefs.password) == 0) { // check for valid admin password
      perms = PERM_ACL_ADMIN;
    } else if (strcmp((char *)data, _prefs.guest_password) == 0) { // check guest password
      perms = PERM_ACL_GUEST;
    } else {
#if MESH_DEBUG
      MESH_DEBUG_PRINTLN("Invalid password: %s", data);
#endif
      return 0;
    }

    client = acl.putClient(sender, 0);  // add to contacts (if not already known)
    if (sender_timestamp <= client->last_timestamp) {
      MESH_DEBUG_PRINTLN("Possible login replay attack!");
      return 0;  // FATAL: client table is full -OR- replay attack
    }

    MESH_DEBUG_PRINTLN("Login success!");
    client->last_timestamp = sender_timestamp;
    client->last_activity = getRTCClock()->getCurrentTime();
    client->permissions &= ~0x03;
    client->permissions |= perms;
    memcpy(client->shared_secret, secret, PUB_KEY_SIZE);

    if (perms != PERM_ACL_GUEST) {   // keep number of FS writes to a minimum
      dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
    }
  }

  if (is_flood) {
    client->out_path_len = OUT_PATH_UNKNOWN;  // need to rediscover out_path
  }

  if (client->isAdmin()) stopSleepCycle();   // an admin login ends a running sleep cycle

  uint32_t now = getRTCClock()->getCurrentTimeUnique();
  memcpy(reply_data, &now, 4);   // response packets always prefixed with timestamp
  reply_data[4] = RESP_SERVER_LOGIN_OK;
  reply_data[5] = 0;  // Legacy: was recommended keep-alive interval (secs / 16)
  reply_data[6] = client->isAdmin() ? 1 : 0;
  reply_data[7] = client->permissions;
  getRNG()->random(&reply_data[8], 4);   // random blob to help packet-hash uniqueness
  reply_data[12] = FIRMWARE_VER_LEVEL;  // New field

  return 13;  // reply length
}

uint8_t MyMesh::handleAnonRegionsReq(const mesh::Identity& sender, uint32_t sender_timestamp, const uint8_t* data) {
  if (anon_limiter.allow(rtc_clock.getCurrentTime())) {
    // request data has: {reply-path-len}{reply-path}
    reply_path_len = *data++;
    if (!mesh::Packet::isValidPathLen(reply_path_len)) return 0;  // reject - bad encoding

    mesh::Packet::writePath(reply_path, data, reply_path_len);
    // data += (uint8_t)reply_path_len * reply_path_hash_size;

    memcpy(reply_data, &sender_timestamp, 4);   // prefix with sender_timestamp, like a tag
    uint32_t now = getRTCClock()->getCurrentTime();
    memcpy(&reply_data[4], &now, 4);     // include our clock (for easy clock sync, and packet hash uniqueness)

    return 8 + region_map.exportNamesTo((char *) &reply_data[8], sizeof(reply_data) - 12, REGION_DENY_FLOOD);   // reply length
  }
  return 0;
}

uint8_t MyMesh::handleAnonOwnerReq(const mesh::Identity& sender, uint32_t sender_timestamp, const uint8_t* data) {
  if (anon_limiter.allow(rtc_clock.getCurrentTime())) {
    // request data has: {reply-path-len}{reply-path}
    reply_path_len = *data++;
    if (!mesh::Packet::isValidPathLen(reply_path_len)) return 0;  // reject - bad encoding

    mesh::Packet::writePath(reply_path, data, reply_path_len);
    // data += (uint8_t)reply_path_len * reply_path_hash_size;

    memcpy(reply_data, &sender_timestamp, 4);   // prefix with sender_timestamp, like a tag
    uint32_t now = getRTCClock()->getCurrentTime();
    memcpy(&reply_data[4], &now, 4);     // include our clock (for easy clock sync, and packet hash uniqueness)
    sprintf((char *) &reply_data[8], "%s\n%s", _prefs.node_name, _prefs.owner_info);

    return 8 + strlen((char *) &reply_data[8]);   // reply length
  }
  return 0;
}

uint8_t MyMesh::handleAnonClockReq(const mesh::Identity& sender, uint32_t sender_timestamp, const uint8_t* data) {
  if (anon_limiter.allow(rtc_clock.getCurrentTime())) {
    // request data has: {reply-path-len}{reply-path}
    reply_path_len = *data++;
    if (!mesh::Packet::isValidPathLen(reply_path_len)) return 0;  // reject - bad encoding

    mesh::Packet::writePath(reply_path, data, reply_path_len);
    // data += (uint8_t)reply_path_len * reply_path_hash_size;

    memcpy(reply_data, &sender_timestamp, 4);   // prefix with sender_timestamp, like a tag
    uint32_t now = getRTCClock()->getCurrentTime();
    memcpy(&reply_data[4], &now, 4);     // include our clock (for easy clock sync, and packet hash uniqueness)
    reply_data[8] = 0;  // features
#ifdef WITH_RS232_BRIDGE
    reply_data[8] |= 0x01;  // is bridge, type UART
#elif WITH_ESPNOW_BRIDGE
    reply_data[8] |= 0x03;  // is bridge, type ESP-NOW
#endif
    if (_prefs.disable_fwd) {   // is this repeater currently disabled
      reply_data[8] |= 0x80;  // is disabled
    }
    // TODO:  add some kind of moving-window utilisation metric, so can query 'how busy' is this repeater
    return 9;   // reply length
  }
  return 0;
}

int MyMesh::handleRequest(ClientInfo *sender, uint32_t sender_timestamp, uint8_t *payload, size_t payload_len) {
  // uint32_t now = getRTCClock()->getCurrentTimeUnique();
  // memcpy(reply_data, &now, 4);   // response packets always prefixed with timestamp
  memcpy(reply_data, &sender_timestamp, 4); // reflect sender_timestamp back in response packet (kind of like a 'tag')

  if (payload[0] == REQ_TYPE_GET_STATUS) {  // guests can also access this now
    RepeaterStats stats;
    stats.batt_milli_volts = board.getBattMilliVolts();
    stats.curr_tx_queue_len = _mgr->getOutboundTotal();
    stats.noise_floor = (int16_t)_radio->getNoiseFloor();
    stats.last_rssi = (int16_t)radio_driver.getLastRSSI();
    stats.n_packets_recv = radio_driver.getPacketsRecv();
    stats.n_packets_sent = radio_driver.getPacketsSent();
    stats.total_air_time_secs = getTotalAirTime() / 1000;
    stats.total_up_time_secs = uptime_millis / 1000;
    stats.n_sent_flood = getNumSentFlood();
    stats.n_sent_direct = getNumSentDirect();
    stats.n_recv_flood = getNumRecvFlood();
    stats.n_recv_direct = getNumRecvDirect();
    stats.err_events = _err_flags;
    stats.last_snr = (int16_t)(radio_driver.getLastSNR() * 4);
    stats.n_direct_dups = ((SimpleMeshTables *)getTables())->getNumDirectDups();
    stats.n_flood_dups = ((SimpleMeshTables *)getTables())->getNumFloodDups();
    stats.total_rx_air_time_secs = getReceiveAirTime() / 1000;
    stats.n_recv_errors = radio_driver.getPacketsRecvErrors();
    memcpy(&reply_data[4], &stats, sizeof(stats));

    return 4 + sizeof(stats); //  reply_len
  }
  if (payload[0] == REQ_TYPE_GET_TELEMETRY_DATA) {
    uint8_t perm_mask = ~(payload[1]); // NEW: first reserved byte (of 4), is now inverse mask to apply to permissions

    telemetry.reset();
    telemetry.addVoltage(TELEM_CHANNEL_SELF, (float)board.getBattMilliVolts() / 1000.0f);

    // query other sensors -- target specific
    if ((sender->permissions & PERM_ACL_ROLE_MASK) == PERM_ACL_GUEST) {
      perm_mask = 0x00;  // just base telemetry allowed
    }
    sensors.querySensors(perm_mask, telemetry);

	// This default temperature will be overridden by external sensors (if any)
    float temperature = board.getMCUTemperature();
    if(!isnan(temperature)) { // Supported boards with built-in temperature sensor. ESP32-C3 may return NAN
      telemetry.addTemperature(TELEM_CHANNEL_SELF, temperature); // Built-in MCU Temperature
    }

    uint8_t tlen = telemetry.getSize();
    memcpy(&reply_data[4], telemetry.getBuffer(), tlen);
    return 4 + tlen; // reply_len
  }
  if (payload[0] == REQ_TYPE_GET_ACCESS_LIST && sender->isAdmin()) {
    uint8_t res1 = payload[1];   // reserved for future  (extra query params)
    uint8_t res2 = payload[2];
    if (res1 == 0 && res2 == 0) {
      uint8_t ofs = 4;
      for (int i = 0; i < acl.getNumClients() && ofs + 7 <= sizeof(reply_data) - 4; i++) {
        auto c = acl.getClientByIdx(i);
        if (c->permissions == 0) continue;  // skip deleted entries
        memcpy(&reply_data[ofs], c->id.pub_key, 6); ofs += 6;  // just 6-byte pub_key prefix
        reply_data[ofs++] = c->permissions;
      }
      return ofs;
    }
  }
  if (payload[0] == REQ_TYPE_GET_NEIGHBOURS) {
    uint8_t request_version = payload[1];
    if (request_version == 0) {

      // reply data offset (after response sender_timestamp/tag)
      int reply_offset = 4;

      // get request params
      uint8_t count = payload[2]; // how many neighbours to fetch (0-255)
      uint16_t offset;
      memcpy(&offset, &payload[3], 2); // offset from start of neighbours list (0-65535)
      uint8_t order_by = payload[5]; // how to order neighbours. 0=newest_to_oldest, 1=oldest_to_newest, 2=strongest_to_weakest, 3=weakest_to_strongest
      uint8_t pubkey_prefix_length = payload[6]; // how many bytes of neighbour pub key we want
      // we also send a 4 byte random blob in payload[7...10] to help packet uniqueness

      MESH_DEBUG_PRINTLN("REQ_TYPE_GET_NEIGHBOURS count=%d, offset=%d, order_by=%d, pubkey_prefix_length=%d", count, offset, order_by, pubkey_prefix_length);

      // clamp pub key prefix length to max pub key length
      if(pubkey_prefix_length > PUB_KEY_SIZE){
        pubkey_prefix_length = PUB_KEY_SIZE;
        MESH_DEBUG_PRINTLN("REQ_TYPE_GET_NEIGHBOURS invalid pubkey_prefix_length=%d clamping to %d", pubkey_prefix_length, PUB_KEY_SIZE);
      }

      // create copy of neighbours list, skipping empty entries so we can sort it separately from main list
      int16_t neighbours_count = 0;
#if MAX_NEIGHBOURS
      NeighbourInfo* sorted_neighbours[MAX_NEIGHBOURS];
      for (int i = 0; i < MAX_NEIGHBOURS; i++) {
        auto neighbour = &neighbours[i];
        if (neighbour->heard_timestamp > 0) {
          sorted_neighbours[neighbours_count] = neighbour;
          neighbours_count++;
        }
      }

      // sort neighbours based on order
      if (order_by == 0) {
        // sort by newest to oldest
        MESH_DEBUG_PRINTLN("REQ_TYPE_GET_NEIGHBOURS sorting newest to oldest");
        std::sort(sorted_neighbours, sorted_neighbours + neighbours_count, [](const NeighbourInfo* a, const NeighbourInfo* b) {
          return a->heard_timestamp > b->heard_timestamp; // desc
        });
      } else if (order_by == 1) {
        // sort by oldest to newest
        MESH_DEBUG_PRINTLN("REQ_TYPE_GET_NEIGHBOURS sorting oldest to newest");
        std::sort(sorted_neighbours, sorted_neighbours + neighbours_count, [](const NeighbourInfo* a, const NeighbourInfo* b) {
          return a->heard_timestamp < b->heard_timestamp; // asc
        });
      } else if (order_by == 2) {
        // sort by strongest to weakest
        MESH_DEBUG_PRINTLN("REQ_TYPE_GET_NEIGHBOURS sorting strongest to weakest");
        std::sort(sorted_neighbours, sorted_neighbours + neighbours_count, [](const NeighbourInfo* a, const NeighbourInfo* b) {
          return a->snr > b->snr; // desc
        });
      } else if (order_by == 3) {
        // sort by weakest to strongest
        MESH_DEBUG_PRINTLN("REQ_TYPE_GET_NEIGHBOURS sorting weakest to strongest");
        std::sort(sorted_neighbours, sorted_neighbours + neighbours_count, [](const NeighbourInfo* a, const NeighbourInfo* b) {
          return a->snr < b->snr; // asc
        });
      }
#endif

      // build results buffer
      int results_count = 0;
      int results_offset = 0;
      uint8_t results_buffer[130];
      for(int index = 0; index < count && index + offset < neighbours_count; index++){
        
        // stop if we can't fit another entry in results
        int entry_size = pubkey_prefix_length + 4 + 1;
        if(results_offset + entry_size > sizeof(results_buffer)){
          MESH_DEBUG_PRINTLN("REQ_TYPE_GET_NEIGHBOURS no more entries can fit in results buffer");
          break;
        }

#if MAX_NEIGHBOURS
        // add next neighbour to results
        auto neighbour = sorted_neighbours[index + offset];
        uint32_t heard_seconds_ago = getRTCClock()->getCurrentTime() - neighbour->heard_timestamp;
        memcpy(&results_buffer[results_offset], neighbour->id.pub_key, pubkey_prefix_length); results_offset += pubkey_prefix_length;
        memcpy(&results_buffer[results_offset], &heard_seconds_ago, 4); results_offset += 4;
        memcpy(&results_buffer[results_offset], &neighbour->snr, 1); results_offset += 1;
        results_count++;
#endif

      }

      // build reply
      MESH_DEBUG_PRINTLN("REQ_TYPE_GET_NEIGHBOURS neighbours_count=%d results_count=%d", neighbours_count, results_count);
      memcpy(&reply_data[reply_offset], &neighbours_count, 2); reply_offset += 2;
      memcpy(&reply_data[reply_offset], &results_count, 2); reply_offset += 2;
      memcpy(&reply_data[reply_offset], &results_buffer, results_offset); reply_offset += results_offset;

      return reply_offset;
    }
  } else if (payload[0] == REQ_TYPE_GET_OWNER_INFO) {
    sprintf((char *) &reply_data[4], "%s\n%s\n%s", FIRMWARE_VERSION, _prefs.node_name, _prefs.owner_info);
    return 4 + strlen((char *) &reply_data[4]);
  }
  return 0; // unknown command
}

mesh::Packet *MyMesh::createSelfAdvert() {
  uint8_t app_data[MAX_ADVERT_DATA_SIZE];
  uint8_t app_data_len = _cli.buildAdvertData(ADV_TYPE_REPEATER, app_data);

  return createAdvert(self_id, app_data, app_data_len);
}

File MyMesh::openAppend(const char *fname) {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  return _fs->open(fname, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  return _fs->open(fname, "a");
#else
  return _fs->open(fname, "a", true);
#endif
}

static uint8_t max_loop_minimal[] =  { 0, /* 1-byte */  4, /* 2-byte */  2, /* 3-byte */  1 };
static uint8_t max_loop_moderate[] = { 0, /* 1-byte */  2, /* 2-byte */  1, /* 3-byte */  1 };
static uint8_t max_loop_strict[] =   { 0, /* 1-byte */  1, /* 2-byte */  1, /* 3-byte */  1 };

bool MyMesh::isLooped(const mesh::Packet* packet, const uint8_t max_counters[]) {
  uint8_t hash_size = packet->getPathHashSize();
  uint8_t hash_count = packet->getPathHashCount();
  uint8_t n = 0;
  const uint8_t* path = packet->path;
  while (hash_count > 0) {      // count how many times this node is already in the path
    if (self_id.isHashMatch(path, hash_size)) n++;
    hash_count--;
    path += hash_size;
  }
  return n >= max_counters[hash_size];
}

void MyMesh::sendFloodReply(mesh::Packet* packet, unsigned long delay_millis, uint8_t path_hash_size) {
  TransportKey req_scope;
  bool is_wildcard = recv_pkt_region != NULL && recv_pkt_region->isWildcard();
  bool req_scope_known = recv_pkt_region != NULL && !is_wildcard
                      && region_map.getTransportKeysFor(*recv_pkt_region, &req_scope, 1) > 0;

  switch (mesh::chooseReplyScope(req_scope_known, is_wildcard, !default_scope.isNull())) {
    case mesh::REPLY_SCOPE_REQUEST:
      sendFloodScoped(req_scope, packet, delay_millis, path_hash_size);   // reply with same scope as request
      break;
    case mesh::REPLY_SCOPE_DEFAULT:
      // requester's scope is unknown: DIRECT request (no transport codes), or code matched no Region.
      // un-scoped would be dropped at hop 0 by repeaters running flood.max.unscoped=0
      sendFloodScoped(default_scope, packet, delay_millis, path_hash_size);
      break;
    case mesh::REPLY_SCOPE_NONE:
      sendFlood(packet, delay_millis, path_hash_size);  // send un-scoped
      break;
  }
}

bool MyMesh::allowPacketForward(const mesh::Packet *packet) {
  if (_prefs.disable_fwd) return false;
  if (block_name_hit) return false;                // sender is on the blockname list (Public / filter channels)
  if (chanAllowBlocks(packet)) return false;       // channel is not on the chanallow whitelist
  if (packet->isRouteFlood() && blockHopCheck(packet)) return false;   // first relay is on the blockhop list
  if (packet->isRouteFlood()
      && mesh::isFloodHopLimitExceeded(packet, _prefs.flood_max, _prefs.flood_max_unscoped, _prefs.flood_max_advert)) {
    return false;
  }
  if (packet->isRouteFlood() && recv_pkt_region == NULL) {
    MESH_DEBUG_PRINTLN("allowPacketForward: unknown transport code, or wildcard not allowed for FLOOD packet");
    return false;
  }
  if (packet->isRouteFlood() && _prefs.loop_detect != LOOP_DETECT_OFF) {
    const uint8_t* maximums;
    if (_prefs.loop_detect == LOOP_DETECT_MINIMAL) {
      maximums = max_loop_minimal;
    } else if (_prefs.loop_detect == LOOP_DETECT_MODERATE) {
      maximums = max_loop_moderate;
    } else {
      maximums = max_loop_strict;
    }
    if (isLooped(packet, maximums)) {
      MESH_DEBUG_PRINTLN("allowPacketForward: FLOOD packet loop detected!");
      return false;
    }
  }
  return true;
}

const char *MyMesh::getLogDateTime() {
  static char tmp[32];
  uint32_t now = getRTCClock()->getCurrentTime();
  DateTime dt = DateTime(now);
  sprintf(tmp, "%02d:%02d:%02d - %d/%d/%d U", dt.hour(), dt.minute(), dt.second(), dt.day(), dt.month(),
          dt.year());
  return tmp;
}

void MyMesh::logRxRaw(float snr, float rssi, const uint8_t raw[], int len) {
#if MESH_PACKET_LOGGING
  Serial.print(getLogDateTime());
  Serial.print(" RAW: ");
  mesh::Utils::printHex(Serial, raw, len);
  Serial.println();
#endif
}

void MyMesh::logRx(mesh::Packet *pkt, int len, float score) {
#ifdef WITH_BRIDGE
  if (_prefs.bridge_pkt_src == 1) {
    bridge.sendPacket(pkt);
  }
#endif

  if (_logging) {
    File f = openAppend(PACKET_LOG_FILE);
    if (f) {
      f.print(getLogDateTime());
      f.printf(": RX, len=%d (type=%d, route=%s, payload_len=%d) SNR=%d RSSI=%d score=%d", len,
               pkt->getPayloadType(), pkt->isRouteDirect() ? "D" : "F", pkt->payload_len,
               (int)_radio->getLastSNR(), (int)_radio->getLastRSSI(), (int)(score * 1000));

      if (pkt->getPayloadType() == PAYLOAD_TYPE_PATH || pkt->getPayloadType() == PAYLOAD_TYPE_REQ ||
          pkt->getPayloadType() == PAYLOAD_TYPE_RESPONSE || pkt->getPayloadType() == PAYLOAD_TYPE_TXT_MSG) {
        f.printf(" [%02X -> %02X]\n", (uint32_t)pkt->payload[1], (uint32_t)pkt->payload[0]);
      } else {
        f.printf("\n");
      }
      f.close();
    }
  }
}

void MyMesh::logTx(mesh::Packet *pkt, int len) {
#ifdef WITH_BRIDGE
  if (_prefs.bridge_pkt_src == 0) {
    bridge.sendPacket(pkt);
  }
#endif

  if (_logging) {
    File f = openAppend(PACKET_LOG_FILE);
    if (f) {
      f.print(getLogDateTime());
      f.printf(": TX, len=%d (type=%d, route=%s, payload_len=%d)", len, pkt->getPayloadType(),
               pkt->isRouteDirect() ? "D" : "F", pkt->payload_len);

      if (pkt->getPayloadType() == PAYLOAD_TYPE_PATH || pkt->getPayloadType() == PAYLOAD_TYPE_REQ ||
          pkt->getPayloadType() == PAYLOAD_TYPE_RESPONSE || pkt->getPayloadType() == PAYLOAD_TYPE_TXT_MSG) {
        f.printf(" [%02X -> %02X]\n", (uint32_t)pkt->payload[1], (uint32_t)pkt->payload[0]);
      } else {
        f.printf("\n");
      }
      f.close();
    }
  }
}

void MyMesh::logTxFail(mesh::Packet *pkt, int len) {
  if (_logging) {
    File f = openAppend(PACKET_LOG_FILE);
    if (f) {
      f.print(getLogDateTime());
      f.printf(": TX FAIL!, len=%d (type=%d, route=%s, payload_len=%d)\n", len, pkt->getPayloadType(),
               pkt->isRouteDirect() ? "D" : "F", pkt->payload_len);
      f.close();
    }
  }
}

int MyMesh::calcRxDelay(float score, uint32_t air_time) const {
  if (_prefs.rx_delay_base <= 0.0f) return 0;
  return (int)((pow(_prefs.rx_delay_base, 0.85f - score) - 1.0) * air_time);
}

uint32_t MyMesh::getRetransmitDelay(const mesh::Packet *packet) {
  uint32_t t = (_radio->getEstAirtimeFor(packet->getPathByteLen() + packet->payload_len + 2) * _prefs.tx_delay_factor);
  return getRNG()->nextInt(0, 5*t + 1);
}
uint32_t MyMesh::getDirectRetransmitDelay(const mesh::Packet *packet) {
  uint32_t t = (_radio->getEstAirtimeFor(packet->getPathByteLen() + packet->payload_len + 2) * _prefs.direct_tx_delay_factor);
  return getRNG()->nextInt(0, 5*t + 1);
}

mesh::DispatcherAction MyMesh::onRecvPacket(mesh::Packet* pkt) {
  block_name_hit = false;   // the mark is only valid while this one packet is processed
  if (pkt->getRouteType() == ROUTE_TYPE_TRANSPORT_FLOOD) {
    recv_pkt_region = region_map.findMatch(pkt, REGION_DENY_FLOOD);
  } else if (pkt->getRouteType() == ROUTE_TYPE_FLOOD) {
    if (region_map.getWildcard().flags & REGION_DENY_FLOOD) {
      recv_pkt_region = NULL;
    } else {
      recv_pkt_region =  &region_map.getWildcard();
    }
  } else {
    recv_pkt_region = NULL;
  }
  return Mesh::onRecvPacket(pkt);
}

void MyMesh::onAnonDataRecv(mesh::Packet *packet, const uint8_t *secret, const mesh::Identity &sender,
                            uint8_t *data, size_t len) {
  if (packet->getPayloadType() == PAYLOAD_TYPE_ANON_REQ) { // received an initial request by a possible admin
                                                           // client (unknown at this stage)
    uint32_t timestamp;
    memcpy(&timestamp, data, 4);

    data[len] = 0;  // ensure null terminator
    uint8_t reply_len;

    reply_path_len = 0xFF;
    if (data[4] == 0 || data[4] >= ' ') {   // is password, ie. a login request
      reply_len = handleLoginReq(sender, secret, timestamp, &data[4], packet->isRouteFlood());
    } else if (data[4] == ANON_REQ_TYPE_REGIONS && packet->isRouteDirect()) {
      reply_len = handleAnonRegionsReq(sender, timestamp, &data[5]);
    } else if (data[4] == ANON_REQ_TYPE_OWNER && packet->isRouteDirect()) {
      reply_len = handleAnonOwnerReq(sender, timestamp, &data[5]);
    } else if (data[4] == ANON_REQ_TYPE_BASIC && packet->isRouteDirect()) {
      reply_len = handleAnonClockReq(sender, timestamp, &data[5]);
    } else {
      reply_len = 0;  // unknown/invalid request type
    }

    if (reply_len == 0) return;   // invalid request

    // a DIRECT login can reply via the stored out_path, as onPeerDataRecv() does for REQ
    ClientInfo* client = acl.getClient(sender.pub_key, PUB_KEY_SIZE);
    bool have_out_path = client != NULL && client->out_path_len != OUT_PATH_UNKNOWN;

    auto route = mesh::chooseReplyRoute(packet->isRouteFlood(), reply_path_len != 0xFF, have_out_path);

    if (route == mesh::REPLY_ROUTE_PATH_RETURN) {
      // let this sender know path TO here, so they can use sendDirect(), and ALSO encode the response
      mesh::Packet* path = createPathReturn(sender, secret, packet->path, packet->path_len,
                                            PAYLOAD_TYPE_RESPONSE, reply_data, reply_len);
      if (path) sendFloodReply(path, SERVER_RESPONSE_DELAY, packet->getPathHashSize());
      return;
    }

    mesh::Packet* reply = createDatagram(PAYLOAD_TYPE_RESPONSE, sender, secret, reply_data, reply_len);
    if (reply == NULL) return;

    if (route == mesh::REPLY_ROUTE_DIRECT_SUPPLIED) {
      sendDirect(reply, reply_path, reply_path_len, SERVER_RESPONSE_DELAY);
    } else if (route == mesh::REPLY_ROUTE_DIRECT_OUT_PATH) {
      sendDirect(reply, client->out_path, client->out_path_len, SERVER_RESPONSE_DELAY);
    } else {
      sendFloodReply(reply, SERVER_RESPONSE_DELAY, packet->getPathHashSize());
    }
  }
}

int MyMesh::searchPeersByHash(const uint8_t *hash) {
  int n = 0;
  for (int i = 0; i < acl.getNumClients(); i++) {
    if (acl.getClientByIdx(i)->id.isHashMatch(hash)) {
      matching_peer_indexes[n++] = i; // store the INDEXES of matching contacts (for subsequent 'peer' methods)
    }
  }
  // poll bot: while a repeater is being polled, its answers must be recognised too (slot number with POLL_PEER_FLAG)
  if (poll_reps != NULL && poll_cur >= 0 && n < MAX_CLIENTS && poll_reps[poll_cur].state != PS_IDLE
      && memcmp(poll_reps[poll_cur].pub, hash, PATH_HASH_SIZE) == 0) {
    matching_peer_indexes[n++] = POLL_PEER_FLAG | poll_cur;
  }
  return n;
}

void MyMesh::getPeerSharedSecret(uint8_t *dest_secret, int peer_idx) {
  int i = matching_peer_indexes[peer_idx];
  if (i >= 0 && (i & POLL_PEER_FLAG)) {   // a repeater being polled
    int s = i & 0xFF;
    if (poll_reps != NULL && s < POLL_MAX_REPS) memcpy(dest_secret, poll_reps[s].secret, PUB_KEY_SIZE);
    return;
  }
  if (i >= 0 && i < acl.getNumClients()) {
    // lookup pre-calculated shared_secret
    memcpy(dest_secret, acl.getClientByIdx(i)->shared_secret, PUB_KEY_SIZE);
  } else {
    MESH_DEBUG_PRINTLN("getPeerSharedSecret: Invalid peer idx: %d", i);
  }
}

static bool isShare(const mesh::Packet *packet) {
  if (packet->hasTransportCodes()) {
    return packet->transport_codes[0] == 0 && packet->transport_codes[1] == 0;  // codes { 0, 0 } means 'send to nowhere'
  }
  return false;
}

void MyMesh::onAdvertRecv(mesh::Packet *packet, const mesh::Identity &id, uint32_t timestamp,
                          const uint8_t *app_data, size_t app_data_len) {
  mesh::Mesh::onAdvertRecv(packet, id, timestamp, app_data, app_data_len); // chain to super impl

  // blockhop auto-add: a repeater advertising a location in the northern hemisphere (we are in Brisbane)
  {
    AdvertDataParser loc_parser(app_data, app_data_len);
    if (blockhop_auto_enabled && loc_parser.isValid() && loc_parser.getType() == ADV_TYPE_REPEATER
        && loc_parser.hasLatLon() && loc_parser.getIntLat() > 0) {
      blockHopAdd(id.pub_key, 3, true);
    }
  }

  // if this a zero hop advert (and not via 'Share'), add it to neighbours
  if (packet->getPathHashCount() == 0 && !isShare(packet)) {
    AdvertDataParser parser(app_data, app_data_len);
    if (parser.isValid() && parser.getType() == ADV_TYPE_REPEATER) { // just keep neigbouring Repeaters
      putNeighbour(id, timestamp, packet->getSNR(), parser.hasName() ? parser.getName() : NULL);
    }
  }

  pollAdvertSeen(packet, id, app_data, app_data_len);   // poll bot: remember the repeater, and poll it if it is selected and due
}

void MyMesh::onPeerDataRecv(mesh::Packet *packet, uint8_t type, int sender_idx, const uint8_t *secret,
                            uint8_t *data, size_t len) {
  int i = matching_peer_indexes[sender_idx];
  if (i >= 0 && (i & POLL_PEER_FLAG)) {   // an answer from a repeater being polled
    if (type == PAYLOAD_TYPE_RESPONSE) pollOnResponse(i & 0xFF, data, len);
    else if (type == PAYLOAD_TYPE_TXT_MSG) pollOnText(i & 0xFF, data, len);   // the reply to a CLI command
    return;
  }
  if (i < 0 || i >= acl.getNumClients()) { // get from our known_clients table (sender SHOULD already be known in this context)
    MESH_DEBUG_PRINTLN("onPeerDataRecv: invalid peer idx: %d", i);
    return;
  }
  ClientInfo* client = acl.getClientByIdx(i);

  if (type == PAYLOAD_TYPE_REQ) { // request (from a Known admin client!)
    uint32_t timestamp;
    memcpy(&timestamp, data, 4);

    if (timestamp > client->last_timestamp) { // prevent replay attacks
      int reply_len = handleRequest(client, timestamp, &data[4], len - 4);
      if (reply_len == 0) return; // invalid command

      client->last_timestamp = timestamp;
      client->last_activity = getRTCClock()->getCurrentTime();

      if (packet->isRouteFlood()) {
        // let this sender know path TO here, so they can use sendDirect(), and ALSO encode the response
        mesh::Packet *path = createPathReturn(client->id, secret, packet->path, packet->path_len,
                                              PAYLOAD_TYPE_RESPONSE, reply_data, reply_len);
        if (path) sendFloodReply(path, SERVER_RESPONSE_DELAY, packet->getPathHashSize());
      } else {
        mesh::Packet *reply =
            createDatagram(PAYLOAD_TYPE_RESPONSE, client->id, secret, reply_data, reply_len);
        if (reply) {
          if (client->out_path_len != OUT_PATH_UNKNOWN) { // we have an out_path, so send DIRECT
            sendDirect(reply, client->out_path, client->out_path_len, SERVER_RESPONSE_DELAY);
          } else {
            sendFloodReply(reply, SERVER_RESPONSE_DELAY, packet->getPathHashSize());
          }
        }
      }
    } else {
      MESH_DEBUG_PRINTLN("onPeerDataRecv: possible replay attack detected");
    }
  } else if (type == PAYLOAD_TYPE_TXT_MSG && len > 5 && client->isAdmin()) { // a CLI command
    uint32_t sender_timestamp;
    memcpy(&sender_timestamp, data, 4); // timestamp (by sender's RTC clock - which could be wrong)
    uint8_t flags = (data[4] >> 2);        // message attempt number, and other flags

    if (!(flags == TXT_TYPE_PLAIN || flags == TXT_TYPE_CLI_DATA)) {
      MESH_DEBUG_PRINTLN("onPeerDataRecv: unsupported text type received: flags=%02x", (uint32_t)flags);
    } else if (sender_timestamp >= client->last_timestamp) { // prevent replay attacks
      bool is_retry = (sender_timestamp == client->last_timestamp);
      client->last_timestamp = sender_timestamp;
      client->last_activity = getRTCClock()->getCurrentTime();

      // len can be > original length, but 'text' will be padded with zeroes
      data[len] = 0; // need to make a C string again, with null terminator

      if (flags == TXT_TYPE_PLAIN) { // for legacy CLI, send Acks
        uint32_t ack_hash; // calc truncated hash of the message timestamp + text + sender pub_key, to prove
                           // to sender that we got it
        mesh::Utils::sha256((uint8_t *)&ack_hash, 4, data, 5 + strlen((char *)&data[5]), client->id.pub_key,
                            PUB_KEY_SIZE);

        mesh::Packet *ack = createAck(ack_hash);
        if (ack) {
          if (client->out_path_len == OUT_PATH_UNKNOWN) {
            sendFloodReply(ack, TXT_ACK_DELAY, packet->getPathHashSize());
          } else {
            sendDirect(ack, client->out_path, client->out_path_len, TXT_ACK_DELAY);
          }
        }
      }

      uint8_t temp[166];
      char *command = (char *)&data[5];
      char *reply = (char *)&temp[5];
      if (is_retry) {
        *reply = 0;
      } else {
        handleCommand(sender_timestamp, command, reply);
      }
      int text_len = strlen(reply);
      if (text_len > 0) {
        uint32_t timestamp = getRTCClock()->getCurrentTimeUnique();
        if (timestamp == sender_timestamp) {
          // WORKAROUND: the two timestamps need to be different, in the CLI view
          timestamp++;
        }
        memcpy(temp, &timestamp, 4);        // mostly an extra blob to help make packet_hash unique
        temp[4] = (TXT_TYPE_CLI_DATA << 2); // NOTE: legacy was: TXT_TYPE_PLAIN

        auto reply = createDatagram(PAYLOAD_TYPE_TXT_MSG, client->id, secret, temp, 5 + text_len);
        if (reply) {
          if (client->out_path_len == OUT_PATH_UNKNOWN) {
            sendFloodReply(reply, CLI_REPLY_DELAY_MILLIS, packet->getPathHashSize());
          } else {
            sendDirect(reply, client->out_path, client->out_path_len, CLI_REPLY_DELAY_MILLIS);
          }
        }
      }
    } else {
      MESH_DEBUG_PRINTLN("onPeerDataRecv: possible replay attack detected");
    }
  }
}

bool MyMesh::onPeerPathRecv(mesh::Packet *packet, int sender_idx, const uint8_t *secret, uint8_t *path,
                            uint8_t path_len, uint8_t extra_type, uint8_t *extra, uint8_t extra_len) {
  // TODO: prevent replay attacks
  int i = matching_peer_indexes[sender_idx];

  if (i >= 0 && (i & POLL_PEER_FLAG)) {   // poll bot: the route to a repeater being polled, and often its answer as well
    int s = i & 0xFF;
    if (poll_reps != NULL && s < POLL_MAX_REPS) {
      PollRep* pr = &poll_reps[s];
      size_t bytes = (size_t)(path_len & 63) * (size_t)((path_len >> 6) + 1);
      if (bytes <= POLL_PATH_MAX) {
        pr->out_len = path_len;
        if (bytes) memcpy(pr->out_path, path, bytes);
      } else {
        pr->out_len = POLL_OUT_UNKNOWN;
      }
      if (extra_type == PAYLOAD_TYPE_RESPONSE) pollOnResponse(s, extra, extra_len);
      else if (extra_type == PAYLOAD_TYPE_TXT_MSG) pollOnText(s, extra, extra_len);
    }
    return false;   // no reciprocal path
  }

  if (i >= 0 && i < acl.getNumClients()) { // get from our known_clients table (sender SHOULD already be known in this context)
    MESH_DEBUG_PRINTLN("PATH to client, path_len=%d", (uint32_t)path_len);
    auto client = acl.getClientByIdx(i);

    // store a copy of path, for sendDirect()
    client->out_path_len = mesh::Packet::copyPath(client->out_path, path, path_len);
    client->last_activity = getRTCClock()->getCurrentTime();
  } else {
    MESH_DEBUG_PRINTLN("onPeerPathRecv: invalid peer idx: %d", i);
  }

  // NOTE: no reciprocal path send!!
  return false;
}

#define CTL_TYPE_NODE_DISCOVER_REQ   0x80
#define CTL_TYPE_NODE_DISCOVER_RESP  0x90

void MyMesh::onControlDataRecv(mesh::Packet* packet) {
  uint8_t type = packet->payload[0] & 0xF0;    // just test upper 4 bits
  if (type == CTL_TYPE_NODE_DISCOVER_REQ && packet->payload_len >= 6
      && !_prefs.disable_fwd && discover_limiter.allow(rtc_clock.getCurrentTime())
  ) {
    int i = 1;
    uint8_t  filter = packet->payload[i++];
    uint32_t tag;
    memcpy(&tag, &packet->payload[i], 4); i += 4;
    uint32_t since;
    if (packet->payload_len >= i+4) {   // optional since field
      memcpy(&since, &packet->payload[i], 4); i += 4;
    } else {
      since = 0;
    }

    if ((filter & (1 << ADV_TYPE_REPEATER)) != 0 && _prefs.discovery_mod_timestamp >= since) {
      bool prefix_only = packet->payload[0] & 1;
      uint8_t data[6 + PUB_KEY_SIZE];
      data[0] = CTL_TYPE_NODE_DISCOVER_RESP | ADV_TYPE_REPEATER;   // low 4-bits for node type
      data[1] = packet->_snr;   // let sender know the inbound SNR ( x 4)
      memcpy(&data[2], &tag, 4);     // include tag from request, for client to match to
      memcpy(&data[6], self_id.pub_key, PUB_KEY_SIZE);
      auto resp = createControlData(data, prefix_only ? 6 + 8 : 6 + PUB_KEY_SIZE);
      if (resp) {
        sendZeroHop(resp, getRetransmitDelay(resp)*4);  // apply random delay (widened x4), as multiple nodes can respond to this
      }
    }
  } else if (type == CTL_TYPE_NODE_DISCOVER_RESP && packet->payload_len >= 6) {
    uint8_t node_type = packet->payload[0] & 0x0F;
    if (node_type != ADV_TYPE_REPEATER) {
      return;
    }
    if (packet->payload_len < 6 + PUB_KEY_SIZE) {
      MESH_DEBUG_PRINTLN("onControlDataRecv: DISCOVER_RESP pubkey too short: %d", (uint32_t)packet->payload_len);
      return;
    }

    if (pending_discover_tag == 0 || millisHasNowPassed(pending_discover_until)) {
      pending_discover_tag = 0;
      return;
    }
    uint32_t tag;
    memcpy(&tag, &packet->payload[2], 4);
    if (tag != pending_discover_tag) {
      return;
    }

    mesh::Identity id(&packet->payload[6]);
    if (id.matches(self_id)) {
      return;
    }
    if (disc_report_on && disc_heard < 255) disc_heard++;   // item 52
    if (putNeighbour(id, rtc_clock.getCurrentTime(), packet->getSNR()) && disc_report_on && disc_new < 255) disc_new++;
  }
}

void MyMesh::sendNodeDiscoverReq() {
  uint8_t data[10];
  data[0] = CTL_TYPE_NODE_DISCOVER_REQ; // prefix_only=0
  data[1] = (1 << ADV_TYPE_REPEATER);
  getRNG()->random(&data[2], 4); // tag
  memcpy(&pending_discover_tag, &data[2], 4);
  pending_discover_until = futureMillis(60000);
  uint32_t since = 0;
  memcpy(&data[6], &since, 4);

  auto pkt = createControlData(data, sizeof(data));
  if (pkt) {
    sendZeroHop(pkt);
  }
}

MyMesh::MyMesh(mesh::MainBoard &board, mesh::Radio &radio, mesh::MillisecondClock &ms, mesh::RNG &rng,
               mesh::RTCClock &rtc, mesh::MeshTables &tables)
    : mesh::Mesh(radio, ms, rng, rtc, *new StaticPoolPacketManager(32), tables),
      region_map(key_store), temp_map(key_store),
      _cli(board, rtc, sensors, region_map, acl, &_prefs, this),
      telemetry(MAX_PACKET_PAYLOAD - 4),
      discover_limiter(4, 120),  // max 4 every 2 minutes
      anon_limiter(4, 180)   // max 4 every 3 minutes
#if defined(WITH_RS232_BRIDGE)
      , bridge(&_prefs, WITH_RS232_BRIDGE, _mgr, &rtc)
#endif
#if defined(WITH_ESPNOW_BRIDGE)
      , bridge(&_prefs, _mgr, &rtc)
#endif
{
  last_millis = 0;
  uptime_millis = 0;
  next_local_advert = next_flood_advert = 0;
  dirty_contacts_expiry = 0;
  set_radio_at = revert_radio_at = 0;
  sleep_pending = sleeping = false;
  sleep_start_at = sleep_wake_at = 0;
  sleep_duration_ms = 0;
  cycle_active = false;
  sleep_auto_enabled = false;  // off after every boot (!setup)
  blockhop_auto_enabled = false;  // item 49: off after every boot (!setup)
  cycle_awake_until = 0;
  batt_check_armed = false;
  next_batt_check = 0;
  batt_low_count = batt_crit_count = 0;
  batt_check_n = 0;
  batt_log_head = batt_log_count = 0;
  batt_prev24 = 0;
  batt_trend_valid = false;
  radio_on_total_ms = 0;
  radio_on_since_ms = 0;
  memset(ron_snap_t, 0, sizeof(ron_snap_t));
  memset(ron_snap_on, 0, sizeof(ron_snap_on));
  ron_snap_head = ron_snap_n = 0;
  list_pages_pending = 0;
  list_pages_kind = 0;
  neighbor_alert_enabled = false;  // item 53: off after every boot (!setup)
  disc_report_on = false;
  disc_heard = 0;
  disc_new = 0;
  disc_report_at = 0;
  memset(temp_log, 0, sizeof(temp_log));
  memset(blockhop, 0, sizeof(blockhop));
  memset(blockname, 0, sizeof(blockname));
  block_name_hit = false;
  memset(filter_keys, 0, sizeof(filter_keys));
  chanallow_on = false;
  chanallow_extra_n = 0;
  memset(chanallow_extra_hash, 0, sizeof(chanallow_extra_hash));
  chanallow_dropped = 0;
  chanallow_adv_dropped = 0;
  cmd_hops = -1;
  sleep_cmd_flag = false;
  {   // built-in Public channel key (publicly known): used read-only, to check sender names
    static const uint8_t PUBLIC_KEY[16] = {0x8b, 0x33, 0x87, 0xe9, 0xc5, 0xcd, 0xea, 0x6a,
                                           0xc9, 0xe5, 0xed, 0xba, 0xa1, 0x15, 0xcd, 0x72};
    memset(&public_chan, 0, sizeof(public_chan));
    memcpy(public_chan.secret, PUBLIC_KEY, sizeof(PUBLIC_KEY));
    mesh::Utils::sha256(public_chan.hash, sizeof(public_chan.hash), public_chan.secret, sizeof(PUBLIC_KEY));
  }
  hot_count = 0;
  hot_msg_sent = crit_msg_sent = false;
  blk_pending_n = 0;
  blk_msg_armed = false;
  blk_next_msg = 0;
  sleep_deadline = 0;
  chan_key_set = false;
  chan_key_len = 0;
  memset(&chan, 0, sizeof(chan));
  bot_key_set = bot_on = false;   // trail bot: off after every boot
  bot_key_len = 0;
  memset(&bot_chan, 0, sizeof(bot_chan));
  test_on = false;   // test channels: off after every boot too
  memset(test_slot_set, 0, sizeof(test_slot_set));
  memset(test_key_len, 0, sizeof(test_key_len));
  memset(test_chans, 0, sizeof(test_chans));
  test_replies = 0;
  calc_key_set = calc_on = false;   // calculator channel: off after every boot too
  calc_key_len = 0;
  memset(&calc_chan, 0, sizeof(calc_chan));
  calc_replies = 0;
  relay_key_set = relay_on = false;   // relay channel: off after every boot too
  relay_key_len = 0;
  memset(&relay_chan, 0, sizeof(relay_chan));
  relay_replies = 0;
  rem_awake = false;
  rem_back_at = 0;
  bot_q_n = 0;
  bot_ans_n = 0;
  memset(bot_ans_len, 0, sizeof(bot_ans_len));
  memset(bot_ans_ch, 0, sizeof(bot_ans_ch));
  memset(bot_ans_who, 0, sizeof(bot_ans_who));
  memset(bot_cd, 0, sizeof(bot_cd));
  bot_next_send_at = 0;
  bot_replies = 0;
  relay_n = 0;   // relay: nothing on the list after every boot
  memset(relay_cmds, 0, sizeof(relay_cmds));
  memset(relay_user_cd, 0, sizeof(relay_user_cd));
  memset(relay_named_cd, 0, sizeof(relay_named_cd));
  memset(relay_cmd_cd, 0, sizeof(relay_cmd_cd));
  relay_active = false;
  relay_phase = 0;
  relay_all = relay_unsent = relay_conflict = relay_foreign_get = false;
  relay_foreign_get_at = 0;
  relay_ch = BOT_CH_RELAY;
  relay_line[0] = relay_target[0] = 0;
  relay_deadline = 0;
  relay_count = relay_over = 0;
  last_post_ts = 0;
  poll_reps = NULL;   // poll bot: allocated on first use
  poll_seen = NULL;
  memset(sleepoff, 0, sizeof(sleepoff));
  poll_auto = false;   // off after every boot (!setup)
  su_have_prev = false;
  su_hash = su_last_ts = 0;
  su_check_at = 0;
  poll_plan_night = 0;
  poll_sum_night = 0;
  poll_cur = -1;
  poll_gap_on = false;
  poll_gap_until = 0;
  drift = NULL;
  clk.init();
  last_clk_ts = 0;
  last_cmd_post_ts = 0;
  clk_note_ms = 0;
  memset(rj_q, 0, sizeof(rj_q));
  memset(&rj_cur, 0, sizeof(rj_cur));
  poll_ask_who = 0;
  poll_ask_slot = -1;
  poll_ask_topic = 0;
  poll_ask_idlen = 0;
  for (int i = 0; i < POLL_MAX_REPS; i++) { rc_held[i] = NULL; rc_held_len[i] = 0; rc_held_pos[i] = 0; }
  memset(later_q, 0, sizeof(later_q));
  memset(later_note_who, 0, sizeof(later_note_who));
  later_note_n = 0;
  memset(&tfetch, 0, sizeof(tfetch));
  memset(&wk, 0, sizeof(wk));
  wk_next_ms = 0;
  cmd_to_all = false;
  beacon_on = false;
  beacon_chan_set = false;
  beacon_is_name = false;
  beacon_interval_s = 300;
  beacon_name[0] = 0;
  memset(&beacon_chan, 0, sizeof(beacon_chan));
  beacon_msg[0] = 0;
  beacon_next_at = 0;
  beacon_sent = 0;
  beacon_key_len = 0;
  wk_more = NULL;
  wk_more_n = 0;
  memset(wk_choice, 0, sizeof(wk_choice));
  selfh_next_ms = 0;
  wifi_on = false;
  wifi_ssid[0] = 0;
  wifi_pass[0] = 0;
  chan_q_n = 0;
  chan_enq_count = 0;
  reboot_pending = false;
  reboot_deadline = 0;
  chan_gap_on = false;
  chan_next_send_at = 0;
  report_armed = false;
  report_due_at = 0;
  last_cmd_ts = 0;
  last_bang_ts = 0;
  from_channel = false;
  sleep_target_at = 0;
  sleep_target_abs = false;
  busy_armed = false;
  busy_until = 0;
  boot_notice_pending = true;   // announce the (re)start on the channel
  boot_notice_armed = false;
  boot_notice_at = 0;
  wdt_feed_ok = true;
  wd_last_tick = 0;
  wd_last_sent = 0;
  wd_tx_stuck_ms = 0;
  wd_tx_restarted = false;
  wd_last_rx = 0;
  wd_silence_ms = 0;
  wd_silence_msg_sent = false;
  wd_grace_over = false;
  _logging = false;
  region_load_active = false;
  recv_pkt_region = NULL;

#if MAX_NEIGHBOURS
  memset(neighbours, 0, sizeof(neighbours));
#endif

  // defaults
  _prefs.airtime_factor = 1.0;
  _prefs.rx_delay_base = 0.0f;   // turn off by default, was 10.0;
  _prefs.tx_delay_factor = 0.5f; // was 0.25f
  _prefs.direct_tx_delay_factor = 0.3f; // was 0.2
  StrHelper::strncpy(_prefs.node_name, ADVERT_NAME, sizeof(_prefs.node_name));
  _prefs.node_lat = ADVERT_LAT;
  _prefs.node_lon = ADVERT_LON;
  StrHelper::strncpy(_prefs.password, ADMIN_PASSWORD, sizeof(_prefs.password));
  _prefs.freq = LORA_FREQ;
  _prefs.sf = LORA_SF;
  _prefs.bw = LORA_BW;
  _prefs.cr = LORA_CR;
  _prefs.tx_power_dbm = LORA_TX_POWER;
  _prefs.advert_interval = 1;        // default to 2 minutes for NEW installs
  _prefs.flood_advert_interval = 47; // 47 hours
  _prefs.flood_max = 64;
  _prefs.flood_max_unscoped = 64;
  _prefs.flood_max_advert = 8;
  _prefs.interference_threshold = 0; // disabled
  _prefs.cad_enabled = 0;            // hardware CAD before TX (off by default; 'set cad on')

  // bridge defaults
  _prefs.bridge_enabled = 1;    // enabled
  _prefs.bridge_delay   = 500;  // milliseconds
  _prefs.bridge_pkt_src = 0;    // logTx
  _prefs.bridge_baud = 115200;  // baud rate
  _prefs.bridge_channel = 1;    // channel 1

  StrHelper::strncpy(_prefs.bridge_secret, "LVSITANOS", sizeof(_prefs.bridge_secret));

  // GPS defaults
  _prefs.gps_enabled = 0;
  _prefs.gps_interval = 0;
  _prefs.advert_loc_policy = ADVERT_LOC_PREFS;

  _prefs.adc_multiplier = 0.0f; // 0.0f means use default board multiplier

#if defined(USE_SX1262) || defined(USE_SX1268)
#ifdef SX126X_RX_BOOSTED_GAIN
  _prefs.rx_boosted_gain = SX126X_RX_BOOSTED_GAIN;
#else
  _prefs.rx_boosted_gain = 1; // enabled by default;
#endif
#endif
  _prefs.radio_fem_rxgain = 1;
  _prefs.radio_fem_txgain = 0;

  pending_discover_tag = 0;
  pending_discover_until = 0;

  memset(default_scope.key, 0, sizeof(default_scope.key));
}

void MyMesh::begin(FILESYSTEM *fs) {
  mesh::Mesh::begin();
  _fs = fs;
  radio_on_since_ms = millis();   // the radio is on from boot: first radio-on snapshot (item 34)
  ronSnapshot();
  // load persisted prefs
  _cli.loadPrefs(_fs);
  acl.load(_fs, self_id);
  // TODO: key_store.begin();
  region_map.load(_fs);
  loadChannelKey();   // channel key saved by 'channel set'
  wk_more = (WkMore*)psBuf(sizeof(WkMore) * 4);   // PSRAM is ready by now (not in the constructor)
  wk_more_n = wk_more ? 4 : 0;
  loadBeaconChannel();   // beacon channel saved by 'beacon set' (the beacon itself stays off)
  loadBotKey();       // trail bot key saved by 'botchan set' (the bot itself stays off until 'botchan on')
  loadTestKeys();     // test channel keys saved by 'testchan set' (they stay off until 'testchan on')
  loadCalcKey();      // calculator channel key saved by 'calcchan set' (it stays off until 'calcchan on')
  loadRelayKey();     // relay channel key saved by 'relaychan set' (it stays off until 'relaychan on')
  pollLoadKeys();     // the selected poll repeaters (keys and passwords) saved by 'add' / 'remove'
  wifiSaveLoad(false);   // WiFi name, password and on / off saved by '!wifi'
  wifi_on = false;       // ... but WiFi starts off after every boot (!setup)
  clockSaveLoad(false);  // the clock's drift correction (ppm) learned earlier
  setup_bot.attach(this);
  suLoadState();         // what was running before this boot ('!setup last')

  // establish default-scope
  {
    RegionEntry* r = region_map.getDefaultRegion();
    if (r) {
      region_map.getTransportKeysFor(*r, &default_scope, 1);
    } else {
#ifdef DEFAULT_FLOOD_SCOPE_NAME
      r = region_map.findByName(DEFAULT_FLOOD_SCOPE_NAME);
      if (r == NULL) {
        r = region_map.putRegion(DEFAULT_FLOOD_SCOPE_NAME, 0);  // auto-create the default scope region
        if (r) { r->flags = 0; }   // Allow-flood
      }
      if (r) {
        region_map.setDefaultRegion(r);
        region_map.getTransportKeysFor(*r, &default_scope, 1);
      }
#endif
    }
  }

#if defined(WITH_BRIDGE)
  if (_prefs.bridge_enabled) {
    bridge.begin();
  }
#endif

  radio_driver.setParams(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
  radio_driver.setTxPower(_prefs.tx_power_dbm);

  radio_driver.setRxBoostedGainMode(_prefs.rx_boosted_gain);
  MESH_DEBUG_PRINTLN("RX Boosted Gain Mode: %s",
                     radio_driver.getRxBoostedGainMode() ? "Enabled" : "Disabled");
  board.setLoRaFemLnaEnabled(_prefs.radio_fem_rxgain);
  board.setLoRaFemPaGainEnabled(_prefs.radio_fem_txgain);

  updateAdvertTimer();
  updateFloodAdvertTimer();

  board.setAdcMultiplier(_prefs.adc_multiplier);

#if ENV_INCLUDE_GPS == 1
  applyGpsPrefs();
#endif
}

void MyMesh::sendFloodScoped(const TransportKey& scope, mesh::Packet* pkt, uint32_t delay_millis, uint8_t path_hash_size) {
  if (scope.isNull()) {
    sendFlood(pkt, delay_millis, path_hash_size);
  } else {
    uint16_t codes[2];
    codes[0] = scope.calcTransportCode(pkt);
    codes[1] = 0;  // REVISIT: set to 'home' Region, for sender/return region?
    sendFlood(pkt, codes, delay_millis, path_hash_size);
  }
}

void MyMesh::applyTempRadioParams(float freq, float bw, uint8_t sf, uint8_t cr, int timeout_mins) {
  set_radio_at = futureMillis(2000); // give CLI reply some time to be sent back, before applying temp radio params
  pending_freq = freq;
  pending_bw = bw;
  pending_sf = sf;
  pending_cr = cr;

  revert_radio_at = futureMillis(2000 + timeout_mins * 60 * 1000); // schedule when to revert radio params
}

/* ------------------------- sleep / battery / blockhop ------------------------- */

static void fmtAge(char* out, size_t n, unsigned long ms) {
  unsigned long s = ms / 1000UL;
  if (s < 60) snprintf(out, n, "%lus", s);
  else if (s < 3600) snprintf(out, n, "%lum", s / 60);
  else if (s < 86400) snprintf(out, n, "%luh", s / 3600);
  else snprintf(out, n, "%lud", s / 86400);
}

static int hexNibble(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// parse 2, 4 or 6 hex chars into 1..3 bytes. returns number of bytes, or 0 if invalid
static int parseHexId(const char* s, uint8_t* key) {
  size_t n = strlen(s);
  if (n != 2 && n != 4 && n != 6) return 0;
  for (size_t i = 0; i < n; i += 2) {
    int hi = hexNibble(s[i]);
    int lo = hexNibble(s[i + 1]);
    if (hi < 0 || lo < 0) return 0;
    key[i / 2] = (uint8_t)((hi << 4) | lo);
  }
  return (int)(n / 2);
}

// Items 50 and 51. The neighbour table keeps SNR as dB x 4 (the radio reports it in 0.25 dB steps): "+8.25", "-2.75".
static void fmtSnr(char* out, size_t n, int8_t snr4) {
  int a = snr4 < 0 ? -(int)snr4 : (int)snr4;
  snprintf(out, n, "%c%d.%02d", snr4 < 0 ? '-' : '+', a / 4, (a % 4) * 25);
}

// "45s", "5m", "2h", "3d" from a number of seconds
static void fmtAgeSecs(char* out, size_t n, uint32_t s) {
  if (s < 60) snprintf(out, n, "%us", (unsigned)s);
  else if (s < 3600) snprintf(out, n, "%um", (unsigned)(s / 60));
  else if (s < 86400) snprintf(out, n, "%uh", (unsigned)(s / 3600));
  else snprintf(out, n, "%ud", (unsigned)(s / 86400));
}

// age of a neighbour entry. Empty string when it cannot be trusted: the clock is not set now, or was not set when the
// advert was heard (the age would be wrong until the repeater is heard again).
static void neighbourAgeStr(char* out, size_t n, uint32_t now, uint32_t heard) {
  out[0] = 0;
  if (now < CLOCK_VALID_AFTER || heard < CLOCK_VALID_AFTER || heard > now) return;
  fmtAgeSecs(out, n, now - heard);
}

static int b64Val(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

// base64 -> bytes. returns number of bytes, or -1 if invalid
static int b64Decode(const char* in, uint8_t* out, int max_out) {
  int n = 0, bits = 0;
  uint32_t acc = 0;
  for (; *in; in++) {
    if (*in == '=') break;
    int v = b64Val(*in);
    if (v < 0) return -1;
    acc = (acc << 6) | (uint32_t)v;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      if (n >= max_out) return -1;
      out[n++] = (uint8_t)((acc >> bits) & 0xFF);
    }
  }
  return n;
}

// bytes -> base64 (with padding). out must hold 4*((n+2)/3)+1 bytes
static void b64Encode(const uint8_t* in, int n, char* out) {
  static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  int o = 0;
  for (int i = 0; i < n; i += 3) {
    uint32_t v = (uint32_t)in[i] << 16;
    if (i + 1 < n) v |= (uint32_t)in[i + 1] << 8;
    if (i + 2 < n) v |= in[i + 2];
    out[o++] = tbl[(v >> 18) & 63];
    out[o++] = tbl[(v >> 12) & 63];
    out[o++] = (i + 1 < n) ? tbl[(v >> 6) & 63] : '=';
    out[o++] = (i + 2 < n) ? tbl[v & 63] : '=';
  }
  out[o] = 0;
}

// drop the oldest values from a log line ("V/h old>new: 4.05 4.08 ...") until prefix + line fits one message
static void trimLogToFit(char* buf, int hdr_len, int prefix_len) {
  while ((int)strlen(buf) + prefix_len > CHAN_MSG_MAX) {
    char* p = strchr(buf + hdr_len + 1, ' ');
    if (p == NULL) break;
    memmove(buf + hdr_len, p, strlen(p) + 1);
  }
}

// uptime in seconds -> "2d4h5m" (shared by status and chanallow, item 48)
static void fmtUptime(char* out, size_t n, unsigned long up) {
  snprintf(out, n, "%lud%luh%lum", up / 86400UL, (up % 86400UL) / 3600UL, (up % 3600UL) / 60UL);
}

static int lowerc(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

// true if s ends with " <target>" (case-insensitive). cmd_len = length of the command in front of it
static bool endsWithTarget(const char* s, int slen, const char* target, int* cmd_len) {
  int tl = (int)strlen(target);
  if (tl == 0 || slen < tl + 2) return false;
  if (s[slen - tl - 1] != ' ') return false;
  for (int i = 0; i < tl; i++) {
    if (lowerc(s[slen - tl + i]) != lowerc(target[i])) return false;
  }
  *cmd_len = slen - tl - 1;
  return true;
}

#ifdef HELTEC_T096
// Heltec T096: switch the LoRa front-end chip (KCT8103L) fully off while the radio sleeps.
static void t096FrontEndOff() {
  board.loRaFEMControl.setSleepModeEnable();      // front-end shutdown pin low first
  nrf_gpio_cfg_default(P_LORA_KCT8103L_PA_CSD);   // release control pins (no leakage into an unpowered chip)
  nrf_gpio_cfg_default(P_LORA_KCT8103L_PA_CTX);
  digitalWrite(P_LORA_PA_POWER, LOW);             // cut the front-end supply
#ifdef PIN_GPS_EN
  nrf_gpio_cfg_default(PIN_GPS_EN);               // same as T096Board::powerOff(): GPS enable pin ~363uA -> ~39uA
#endif
}

static void t096FrontEndOn() {
#if ENV_INCLUDE_GPS == 1
  pinMode(PIN_GPS_EN, OUTPUT);
  digitalWrite(PIN_GPS_EN, !PIN_GPS_EN_ACTIVE);   // GPS stays off (same state as T096Board::initiateShutdown)
#endif                                            // (without GPS code the pin stays released = lowest draw)
  board.loRaFEMControl.init();                    // supply on, 1ms, enable, RX mode - same as at boot
}
#endif

void MyMesh::startSleep(uint32_t duration_ms, bool absolute) {
  sleep_duration_ms = duration_ms;
  sleep_target_abs = absolute;                    // 'sleep until': wake time counts from the command, not from when the radio goes off
  sleep_target_at = futureMillis(duration_ms);
  sleep_start_at = futureMillis(3000);  // give CLI reply some time to be sent back, before the radio goes off
  sleep_deadline = futureMillis(3000 + SLEEP_MSG_WAIT_MS);   // ... and queued channel messages some time to go out
  sleep_pending = true;
  sleep_cmd_flag = true;   // (handleChannelCommand checks this to pick the reply delay)
}

bool MyMesh::sleepFor(uint32_t duration_ms) {   // (CommonCLI hook; 'sleep <mins>' is handled in handleSleepCommands)
  cycle_active = false;   // a manual sleep overrides a running cycle
  startSleep(duration_ms);
  return true;
}

void MyMesh::radioSleep(uint32_t duration_ms) {
  if (!sleeping) radio_on_total_ms += (uint32_t)(millis() - radio_on_since_ms);   // radio-on time (item 34)
  sleeping = true;
  botQueueClear();   // trail bot replies still waiting are dropped, not held for the next wake
  pollAbort();       // a poll in progress (or waiting) is dropped too
  sleep_wake_at = futureMillis(duration_ms);
  radio_driver.powerOff();
#ifdef HELTEC_T096
  t096FrontEndOff();
#endif
#ifdef HELTEC_LORA_V4
  board.loRaFEMControl.setSleepModeEnable();            // front-end chip into its low-power mode (supply stays on)
  gpio_pullup_dis((gpio_num_t)P_LORA_DIO_1);            // hold DIO1 low while the radio sleeps, so a floating pin
  gpio_pulldown_en((gpio_num_t)P_LORA_DIO_1);           //   can't keep the MCU from light-sleeping
#endif
}

void MyMesh::radioWake() {
  sleeping = false;
  radio_on_since_ms = millis();   // radio is on again (item 34)
  uint32_t saved_time = getRTCClock()->getCurrentTime();
#ifdef HELTEC_T096
  t096FrontEndOn();                   // front-end chip must be powered before the radio restarts
#endif
#ifdef HELTEC_LORA_V4
  gpio_pulldown_dis((gpio_num_t)P_LORA_DIO_1);          // the radio drives DIO1 itself again
  board.loRaFEMControl.setRxModeEnable();               // front-end chip back to receive mode before the radio restarts
#endif
  radio_init();                       // full radio re-init (hardware reset), same as at boot
  getRTCClock()->setCurrentTime(saved_time);  // radio_init() may touch the clock; keep the time
  radio_driver.begin();               // re-arm receive state
  radio_driver.setParams(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
  radio_driver.setTxPower(_prefs.tx_power_dbm);
  radio_driver.setRxBoostedGainMode(_prefs.rx_boosted_gain);
  radio_driver.setCADEnabled(_prefs.cad_enabled);
}

// Radio restart: the same full restart a sleep wake does, with a short pause so the front-end chip power settles.
void MyMesh::radioRestart() {
  radioSleep(0);
  delay(100);
  radioWake();
}

// Radio health checks (item 43). Runs on every loop pass, also while the radio sleeps (then it only keeps time).
//  - stuck transmit: packets queued, none sent for 10 awake minutes -> restart the radio; if that does not help
//    within another 10 minutes -> stop feeding the hardware watchdog so the node reboots
//  - silence: 24 awake hours with nothing heard -> post a message (and, if WD_SILENCE_ACTION is 1, restart the radio).
//    The silence rule never causes a reboot: a node that is simply isolated would otherwise reboot for nothing.
void MyMesh::watchdogService() {
#if !defined(NRF52_PLATFORM)
  return;   // nRF52 boards only (T096, T114); other boards are not touched
#endif
  uint32_t now = millis();
  uint32_t dt = now - wd_last_tick;
  wd_last_tick = now;
  if (!wd_grace_over && now >= WD_REBOOT_GRACE_MS) wd_grace_over = true;   // (before millis() can wrap)
  if (sleeping) return;   // only awake time counts
  if (dt > 60000) dt = 0;   // never count a long gap (e.g. just woken from sleep)

  // stuck transmit
  uint32_t tx = radio_driver.getPacketsSent();
  if (hasPendingWork() && tx == wd_last_sent) {
    wd_tx_stuck_ms += dt;
  } else {
    wd_tx_stuck_ms = 0;          // queue empty or something was sent: fine
    wd_tx_restarted = false;
  }
  wd_last_sent = tx;
  if (wd_tx_stuck_ms >= WD_TX_STUCK_MS) {
    wd_tx_stuck_ms = 0;
    if (!wd_tx_restarted) {
      wd_tx_restarted = true;
      radioRestart();
    } else if (wd_grace_over) {
      wdt_feed_ok = false;       // still stuck after a radio restart: let the hardware watchdog reboot the node
    }
  }

  // silence
  uint32_t rx = radio_driver.getPacketsRecv() + radio_driver.getPacketsRecvErrors();
  if (rx != wd_last_rx) {
    wd_last_rx = rx;
    wd_silence_ms = 0;
    wd_silence_msg_sent = false;   // heard something: re-armed
  } else {
    wd_silence_ms += dt;
  }
  if (wd_silence_ms >= WD_SILENCE_MS && !wd_silence_msg_sent) {
    wd_silence_msg_sent = true;
    chanEnqueue("No packets heard for 24h", CHAN_GAP_MS);
#if WD_SILENCE_ACTION
    radioRestart();
#endif
  }
}

void MyMesh::stopSleepCycle() {
  if (!cycle_active) return;
  if (sleep_pending) sleep_pending = false;   // cycle's first sleep hasn't started yet: cancel it
  cycle_active = false;
  batt_low_count = 0;   // auto-start needs 3 fresh low readings
}

void MyMesh::batteryMonitor() {
  char msg[CHAN_MSG_MAX + 1];

  // chip temperature warning
  float temp_c = board.getMCUTemperature();   // NAN on boards without a sensor
  if (!isnan(temp_c)) {
    if (temp_c >= HOT_START_C) {
      if (hot_count < 255) hot_count++;
    } else {
      hot_count = 0;
    }
    if (temp_c < HOT_RESUME_C) hot_msg_sent = false;   // re-armed
    if (hot_count >= HOT_COUNT && !hot_msg_sent) {
      hot_msg_sent = true;
      int t10 = (int)(temp_c * 10.0f + 0.5f);
      snprintf(msg, sizeof(msg), "Chip temp %d.%dC", t10 / 10, t10 % 10);
      chanEnqueue(msg, CHAN_GAP_MS);
    }
  }

  uint16_t mv = board.getBattMilliVolts();
  if (mv < 1000) return;   // implausible reading (e.g. no battery): ignore

  if ((batt_check_n % 12) == 0) {   // hourly log (every 12th check)
    if (batt_log_count == 24) {   // the reading about to be replaced is exactly 24 h older: keep it for 'batttrend'
      batt_prev24 = batt_log[batt_log_head];
      batt_trend_valid = true;
    }
    batt_log[batt_log_head] = mv;
    float t = board.getMCUTemperature();   // chip temperature (NAN on boards without a sensor)
    temp_log[batt_log_head] = isnan(t) ? INT16_MIN : (int16_t)(t * 10.0f + (t >= 0 ? 0.5f : -0.5f));
    batt_log_head = (batt_log_head + 1) % 24;
    if (batt_log_count < 24) batt_log_count++;
    ronSnapshot();   // radio-on snapshot at the same moment (item 34)
  }
  batt_check_n++;

  // 'battery critical' channel warning (best effort: needs the key set and an awake radio)
  if (mv < CRIT_WARN_MV) {
    if (!crit_msg_sent) {
      crit_msg_sent = true;
      // early warning only: it makes no shutdown claim, because the shutdown (below) only happens at BATT_CRIT_MV
      snprintf(msg, sizeof(msg), "Battery critical %u.%02uV", (unsigned)(mv / 1000), (unsigned)((mv % 1000) / 10));
      chanEnqueue(msg, CHAN_GAP_MS);
    }
  } else if (mv >= BATT_LOW_MV) {
    crit_msg_sent = false;   // re-armed
  }

  // last resort: reboot so the board's boot lock (below 3.3V) puts the node into deep sleep
#ifdef NRF52_POWER_MANAGEMENT   // (only boards with the nRF52 boot lock; elsewhere a reboot would not help)
  if (mv < BATT_CRIT_MV) {
    if (batt_crit_count < 255) batt_crit_count++;
    if (batt_crit_count >= BATT_CRIT_COUNT && !reboot_pending) {
      // Confirmed: announce the shutdown, then reboot once the message has gone out (see the reboot_pending block in loop()).
      if (sleeping) radioWake();    // wake the radio so the message can be sent
      sleep_pending = false;        // no sleep may start again before the reboot
      cycle_active = false;
      chan_q_n = 0;                 // drop anything older and waiting: this message goes out now
      chan_gap_on = false;          // ... without waiting out the gap after an earlier message
      snprintf(msg, sizeof(msg), "Battery critical %u.%02uV, shutting down until recharged",
               (unsigned)(mv / 1000), (unsigned)((mv % 1000) / 10));
      chanEnqueue(msg, CHAN_GAP_MS);
      reboot_pending = true;        // reboots when the queue is empty and nothing is in flight, or after REBOOT_WAIT_MS
      reboot_deadline = futureMillis(REBOOT_WAIT_MS);
    }
  } else {
    batt_crit_count = 0;
  }
#endif

  // low battery: start the sleep cycle
  if (mv < BATT_LOW_MV) {
    if (batt_low_count < 255) batt_low_count++;
  } else {
    batt_low_count = 0;
  }
  if (sleep_auto_enabled && batt_low_count >= BATT_LOW_COUNT && !cycle_active && !sleeping && !sleep_pending) {
    cycle_active = true;
    snprintf(msg, sizeof(msg), "Battery low %u.%02uV, sleep cycle started",
             (unsigned)(mv / 1000), (unsigned)((mv % 1000) / 10));
    chanEnqueue(msg, CHAN_GAP_MS);
    startSleep(CYCLE_SLEEP_MS);
  }
}

// Battery percent from voltage: straight line from 3.00 V (0%) to 4.20 V (100%), whole percent
// rounded down. This is the same conversion the MeshCore app uses, so the numbers match the app.
static int battPercent(unsigned mv) {
  if (mv <= 3000) return 0;
  if (mv >= 4200) return 100;
  return (int)(((uint32_t)(mv - 3000) * 100) / 1200);
}

void MyMesh::formatBattLog(char* reply) {
  if (batt_log_count == 0) {
    strcpy(reply, "battlog: no data yet (first reading 5 min after boot)");
    return;
  }
  int pos = snprintf(reply, 20, "V/h old>new:");
  for (int i = 0; i < batt_log_count; i++) {
    int idx = (batt_log_head + 24 - batt_log_count + i) % 24;
    unsigned mv = batt_log[idx];
    pos += snprintf(&reply[pos], 8, " %u.%02u", mv / 1000, (mv % 1000) / 10);
  }
}

void MyMesh::formatBattPct(char* reply) {
  if (batt_log_count == 0) {
    strcpy(reply, "battpct: no data yet (first reading 5 min after boot)");
    return;
  }
  int pos = snprintf(reply, 20, "%%/h old>new:");
  for (int i = 0; i < batt_log_count; i++) {
    int idx = (batt_log_head + 24 - batt_log_count + i) % 24;
    if (pos > CLI_REPLY_MAX - 6) break;   // never overrun the reply buffer
    pos += snprintf(&reply[pos], 6, " %d", battPercent(batt_log[idx]));
  }
}

// ---- radio-on time (item 34) ----
uint32_t MyMesh::radioOnMs() const {
  uint32_t t = radio_on_total_ms;
  if (!sleeping) t += (uint32_t)(millis() - radio_on_since_ms);
  return t;
}

void MyMesh::ronSnapshot() {   // at boot and at every hourly log moment
  ron_snap_t[ron_snap_head] = millis();
  ron_snap_on[ron_snap_head] = radioOnMs();
  ron_snap_head = (uint8_t)((ron_snap_head + 1) % RON_SNAPS);
  if (ron_snap_n < RON_SNAPS) ron_snap_n++;
}

static int onPercent(uint32_t on_ms, uint32_t span_ms) {   // share of the span the radio was on, nearest whole percent
  if (span_ms == 0) return -1;
  uint64_t p = ((uint64_t)on_ms * 100ULL + span_ms / 2) / span_ms;
  return p > 100 ? 100 : (int)p;
}

int MyMesh::radioOnPercentSinceOldest() const {   // since boot at first, then about the last 24..25 hours
  if (ron_snap_n == 0) return -1;
  uint8_t oldest = (uint8_t)((ron_snap_head + RON_SNAPS - ron_snap_n) % RON_SNAPS);
  return onPercent(radioOnMs() - ron_snap_on[oldest], (uint32_t)(millis() - ron_snap_t[oldest]));
}

int MyMesh::radioOnPercentTrend() const {   // exactly the 24 hours between the newest snapshot and the one 24 h earlier
  if (ron_snap_n < RON_SNAPS) return -1;
  uint8_t oldest = ron_snap_head;   // ring is full: head points at the oldest
  uint8_t newest = (uint8_t)((ron_snap_head + RON_SNAPS - 1) % RON_SNAPS);
  return onPercent(ron_snap_on[newest] - ron_snap_on[oldest], ron_snap_t[newest] - ron_snap_t[oldest]);
}

// ---- battery trend (item 33): newest hourly reading against the one logged exactly 24 h earlier ----
void MyMesh::formatBattTrend(char* reply) {
  if (!batt_trend_valid) {
    strcpy(reply, "batttrend: needs 24h of data (first reading 5 min after boot)");
    return;
  }
  unsigned mv_new = batt_log[(batt_log_head + 23) % 24];   // newest reading
  int d = (int)(mv_new / 10) - (int)(batt_prev24 / 10);    // centivolts: voltages are cut to two decimals, as in battlog
  int a = d < 0 ? -d : d;
  int pos;
  if (a < 2) {
    pos = snprintf(reply, 48, "Battery steady (%d.%02dV) over 24h", a / 100, a % 100);
  } else {
    int pct = (a * 100 + 60) / 120;   // same straight line as battpct (1.20 V = 100%), nearest whole percent
    pos = snprintf(reply, 56, "Battery %s %d.%02dV (%c%d%%) over 24h", d < 0 ? "down" : "up", a / 100, a % 100,
                   d < 0 ? '-' : '+', pct);
  }
  int on = radioOnPercentTrend();
  if (on >= 0) snprintf(&reply[pos], 24, ", radio on %d%%", on);
}

void MyMesh::formatTempLog(char* reply) {
  if (batt_log_count == 0) {
    strcpy(reply, "templog: no data yet (first reading 5 min after boot)");
    return;
  }
  int pos = snprintf(reply, 20, "C/h old>new:");
  for (int i = 0; i < batt_log_count; i++) {
    int idx = (batt_log_head + 24 - batt_log_count + i) % 24;
    int v = temp_log[idx];
    if (pos > CLI_REPLY_MAX - 10) break;   // never overrun the reply buffer
    if (temp_log[idx] == INT16_MIN) {
      pos += snprintf(&reply[pos], 4, " ?");
    } else {
      int a = v < 0 ? -v : v;
      pos += snprintf(&reply[pos], 10, " %s%d.%d", v < 0 ? "-" : "", a / 10, a % 10);
    }
  }
}

bool MyMesh::blockHopCheck(const mesh::Packet* packet) {
  uint8_t hs = packet->getPathHashSize();
  if (hs == 0 || packet->getPathHashCount() == 0) return false;   // heard direct: no first hop
  for (int i = 0; i < MAX_BLOCKHOP; i++) {
    BlockHopEntry& e = blockhop[i];
    if (e.len == 0) continue;
    uint8_t n = e.len < hs ? e.len : hs;
    if (memcmp(e.key, packet->path, n) == 0) {
      unsigned long now = millis();
      e.hits++;
      e.last_hit_ms = now;
      e.last_activity_ms = now;
      return true;
    }
  }
  return false;
}

bool MyMesh::blockHopAdd(const uint8_t* key, uint8_t len, bool is_auto) {
  if (len < 1 || len > 3) return false;
  unsigned long now = millis();
  int free_idx = -1, oldest_idx = -1;
  unsigned long oldest_age = 0;
  for (int i = 0; i < MAX_BLOCKHOP; i++) {
    BlockHopEntry& e = blockhop[i];
    if (e.len == 0) {
      if (free_idx < 0) free_idx = i;
      continue;
    }
    if (e.len == len && memcmp(e.key, key, len) == 0) {   // already listed: refresh its activity
      e.last_activity_ms = now;
      if (!is_auto) e.is_auto = false;
      return true;
    }
    unsigned long age = now - e.last_activity_ms;
    if (oldest_idx < 0 || age > oldest_age) {
      oldest_idx = i;
      oldest_age = age;
    }
  }
  int idx = (free_idx >= 0) ? free_idx : oldest_idx;   // full: replace the entry with the oldest activity
  BlockHopEntry& e = blockhop[idx];
  memset(&e, 0, sizeof(e));
  memcpy(e.key, key, len);
  e.len = len;
  e.is_auto = is_auto;
  e.last_activity_ms = now;
  if (is_auto) noteAutoBlock(key, len);   // announced on the channel (at most one notice an hour)
  return true;
}

void MyMesh::formatBlockHopList(char* reply, int page) {
  int total = 0;
  for (int i = 0; i < MAX_BLOCKHOP; i++) {
    if (blockhop[i].len) total++;
  }
  if (total == 0) {
    strcpy(reply, "blockhop: list empty");
    return;
  }
  int pages = (total + BLOCKHOP_PER_PAGE - 1) / BLOCKHOP_PER_PAGE;
  if (page < 1) page = 1;
  if (page > pages) page = pages;
  int skip = (page - 1) * BLOCKHOP_PER_PAGE;
  int shown = 0;
  unsigned long now = millis();
  size_t pos = 0;
  reply[0] = 0;
  for (int i = 0; i < MAX_BLOCKHOP; i++) {
    const BlockHopEntry& e = blockhop[i];
    if (e.len == 0) continue;
    if (skip > 0) {
      skip--;
      continue;
    }
    if (shown >= BLOCKHOP_PER_PAGE) break;
    char id[8];
    for (int j = 0; j < e.len; j++) sprintf(&id[j * 2], "%02X", e.key[j]);
    char age[12];
    if (e.hits) fmtAge(age, sizeof(age), now - e.last_hit_ms);
    else strcpy(age, "-");
    char item[48];
    snprintf(item, sizeof(item), "%s%s x%lu %s%s", pos ? " | " : "", id, (unsigned long)e.hits, age,
             e.is_auto ? " A" : "");
    size_t il = strlen(item);
    if (pos + il > CLI_REPLY_MAX - 8) break;
    memcpy(&reply[pos], item, il + 1);
    pos += il;
    shown++;
  }
  if (pages > 1) snprintf(&reply[pos], 12, " p%d/%d", page, pages);
}

// ---------------------- 'blockname', 'filterchan' and 'chanallow' ----------------------

static bool eqNoCase(const char* a, const char* b) {
  while (*a && *b) {
    if (lowerc((unsigned char)*a) != lowerc((unsigned char)*b)) return false;
    a++;
    b++;
  }
  return *a == 0 && *b == 0;
}

// does a listed name match a sender name? exact (ignoring case), or a prefix if the listed name ends with '*'
static bool nameMatches(const char* entry, const char* sender, int slen) {
  int el = (int)strlen(entry);
  if (el > 0 && entry[el - 1] == '*') {
    int pl = el - 1;
    if (slen < pl) return false;
    for (int i = 0; i < pl; i++) {
      if (lowerc((unsigned char)entry[i]) != lowerc((unsigned char)sender[i])) return false;
    }
    return true;
  }
  if (el != slen) return false;
  for (int i = 0; i < el; i++) {
    if (lowerc((unsigned char)entry[i]) != lowerc((unsigned char)sender[i])) return false;
  }
  return true;
}

// '#name' hashtag channel (item 35): the key is the first 16 bytes of the SHA-256 of the lowercase name, '#' included.
// returns 16, or -1 if the name cannot be used (printable characters only, no spaces, 31 at most)
static int hashtagKey(const char* name, uint8_t* tmp) {
  size_t nl = strlen(name);
  if (nl < 2 || nl > 31) return -1;
  char low[32];
  for (size_t i = 0; i < nl; i++) {
    unsigned char c = (unsigned char)name[i];
    if (c <= 0x20 || c >= 0x7F) return -1;
    low[i] = (char)lowerc(c);
  }
  low[nl] = 0;
  mesh::Utils::sha256(tmp, 16, (const uint8_t*)low, (int)nl);
  return 16;
}

// channel key text -> bytes (same rules as 'channel set', or a #name). returns 16 or 32, or -1 if invalid. tmp must hold 32 bytes
static int parseChanKey(const char* key, uint8_t* tmp) {
  if (key[0] == '#') return hashtagKey(key, tmp);
  size_t kl = strlen(key);
  bool all_hex = kl > 0;
  for (size_t i = 0; i < kl; i++) {
    if (hexNibble(key[i]) < 0) all_hex = false;
  }
  int len;
  if ((kl == 32 || kl == 64) && all_hex) {
    len = (int)(kl / 2);
    for (int i = 0; i < len; i++) {
      tmp[i] = (uint8_t)((hexNibble(key[i * 2]) << 4) | hexNibble(key[i * 2 + 1]));
    }
  } else {
    len = b64Decode(key, tmp, 32);
  }
  return (len == 16 || len == 32) ? len : -1;
}

uint8_t MyMesh::blockNameCount() const {
  uint8_t n = 0;
  for (int i = 0; i < MAX_BLOCKNAME; i++) {
    if (blockname[i].name[0]) n++;
  }
  return n;
}

// text is "<sender>: <message>" from the Public channel or a filter channel
void MyMesh::blockNameCheckText(const char* text) {
  const char* sep = strstr(text, ": ");
  if (sep == NULL) return;
  int slen = (int)(sep - text);
  if (slen <= 0 || slen >= BLOCKNAME_LEN) return;
  for (int i = 0; i < MAX_BLOCKNAME; i++) {
    BlockNameEntry& e = blockname[i];
    if (e.name[0] == 0 || !nameMatches(e.name, text, slen)) continue;
    e.hits++;
    e.last_hit_ms = millis();
    block_name_hit = true;   // allowPacketForward() refuses to relay this packet
    return;
  }
}

// one line per page: "Spam123* x12 5m | Free Crypto x3 2h | Bot42 x0 - p1/2"; a page is filled as far as the reply fits
int MyMesh::formatBlockNameList(char* reply, int page) {   // returns the number of pages
  if (blockNameCount() == 0) {
    strcpy(reply, "blockname: list empty");
    return 1;
  }
  int limit = CLI_REPLY_MAX - 8;   // room for " pN/M"
  if (from_channel) {              // over the channel the repeater's name is added in front, and the message is cut at CHAN_MSG_MAX
    int prefix = (int)strlen(_prefs.node_name) + 2;
    if (prefix > 39) prefix = 39;
    limit = CHAN_MSG_MAX - prefix - 8;
  }
  unsigned long now = millis();
  int pages = 1;
  for (int pass = 0; pass < 2; pass++) {   // pass 0 counts the pages, pass 1 writes the wanted one
    int cur_page = 1, in_page = 0, cur_len = 0;
    size_t pos = 0;
    reply[0] = 0;
    for (int i = 0; i < MAX_BLOCKNAME; i++) {
      const BlockNameEntry& e = blockname[i];
      if (e.name[0] == 0) continue;
      char age[12];
      if (e.hits) fmtAge(age, sizeof(age), now - e.last_hit_ms);
      else strcpy(age, "-");
      char item[72];
      int il = snprintf(item, sizeof(item), "%s x%lu %s", e.name, (unsigned long)e.hits, age);
      if (il >= (int)sizeof(item)) il = (int)sizeof(item) - 1;
      int need = il + (in_page ? 3 : 0);   // " | " between entries
      if (in_page >= BLOCKNAME_PER_PAGE || (in_page > 0 && cur_len + need > limit)) {
        cur_page++;
        in_page = 0;
        cur_len = 0;
        need = il;
      }
      if (pass == 1 && cur_page == page) {
        if (in_page) {
          memcpy(&reply[pos], " | ", 4);
          pos += 3;
        }
        memcpy(&reply[pos], item, il + 1);
        pos += il;
      }
      cur_len += need;
      in_page++;
    }
    if (pass == 0) {
      pages = cur_page;
      if (page < 1) page = 1;
      if (page > pages) page = pages;
    } else if (pages > 1) {
      snprintf(&reply[pos], 12, " p%d/%d", page, pages);
    }
  }
  return pages;
}

// ---------------------- discover and new-neighbour alert (items 52 and 53) ----------------------

// An automatic message that goes out as soon as possible: 1 to 3 seconds when nothing is queued (even inside the gap that
// follows an earlier automatic message), otherwise right behind what is queued (10 s after the message before it).
// A burst of them goes out 10 s apart. A full queue drops the message.
void MyMesh::chanEnqueueSoon(const char* text, bool is_relay) {
  if (!chan_key_set || chan_q_n >= CHAN_Q_MAX) return;
  bool idle = (chan_q_n == 0);
  if (!idle && chan_q[chan_q_n - 1].gap_after_ms > CHAN_PAIR_GAP_MS) chan_q[chan_q_n - 1].gap_after_ms = CHAN_PAIR_GAP_MS;
  chanEnqueue(text, CHAN_PAIR_GAP_MS, false, is_relay);
  if (idle) {
    unsigned long at = futureMillis(getRNG()->nextInt(1000, 3001));
    if (!chan_gap_on || (long)(at - chan_next_send_at) < 0) chan_next_send_at = at;
    chan_gap_on = true;
  }
}

// item 53: "New neighbour discovered: 2F1E77 SNR +3.75dB". One message per new neighbour, no batching.
void MyMesh::neighbourAlert(const mesh::Identity& id, int8_t snr4) {
  if (!neighbor_alert_enabled || !chan_key_set) return;
  char idh[8], snr[10];
  for (int j = 0; j < 3; j++) sprintf(&idh[j * 2], "%02X", id.pub_key[j]);
  fmtSnr(snr, sizeof(snr), snr4);
  char msg[64];
  snprintf(msg, sizeof(msg), "New neighbour discovered: %s SNR %sdB", idh, snr);
  chanEnqueueSoon(msg);
}

// item 52: about a minute after a channel 'discover neighbors', post how many repeaters answered and how many were new
void MyMesh::discoverReportService() {
  if (!disc_report_on || !millisHasNowPassed(disc_report_at)) return;
  disc_report_on = false;
  if (sleeping) return;   // the radio went off before the answers were in: nothing useful to report
  char msg[40];
  snprintf(msg, sizeof(msg), "Discover: %u heard, %u new", (unsigned)disc_heard, (unsigned)disc_new);
  chanEnqueueSoon(msg);
}

// ---------------------- 'snr' and 'neighbors' (items 50 and 51) ----------------------
// Both read the neighbour table: repeaters whose adverts this node heard directly (zero hops). The SNR is the one of the
// last advert heard from that repeater, so it can be hours old (hence the age).

// item 50: "2F1E SNR +8.25dB | Last heard 5m ago" (no age while the clock is unset), or "2F1E not heard". A short id can match several repeaters: the strongest is shown, "(+N more)".
void MyMesh::formatSnrReply(char* reply, const char* hex) {
  uint8_t key[3];
  int len = parseHexId(hex, key);
  if (len == 0) {
    strcpy(reply, "Err - snr <id>, id is 2, 4 or 6 hex chars");
    return;
  }
  char id[8];
  for (int j = 0; j < len; j++) sprintf(&id[j * 2], "%02X", key[j]);
  int found = 0;
#if MAX_NEIGHBOURS
  int best = -1;
  for (int i = 0; i < MAX_NEIGHBOURS; i++) {
    const NeighbourInfo& nb = neighbours[i];
    if (nb.heard_timestamp == 0) continue;
    if (memcmp(nb.id.pub_key, key, len) != 0) continue;
    found++;
    if (best < 0 || nb.snr > neighbours[best].snr
        || (nb.snr == neighbours[best].snr && nb.heard_timestamp > neighbours[best].heard_timestamp)) best = i;
  }
  if (found) {
    const NeighbourInfo& nb = neighbours[best];
    char snr[10], age[12], more[16];
    fmtSnr(snr, sizeof(snr), nb.snr);
    neighbourAgeStr(age, sizeof(age), getRTCClock()->getCurrentTime(), nb.heard_timestamp);
    more[0] = 0;
    if (found > 1) snprintf(more, sizeof(more), " (+%d more)", found - 1);
    snprintf(reply, 100, "%s SNR %sdB%s%s%s%s", id, snr, age[0] ? " | Last heard " : "", age, age[0] ? " ago" : "", more);
    return;
  }
#endif
  snprintf(reply, 40, "%s not heard", id);
}

// item 51: "Neighbours 12, best A3F122 +8.50dB, 7BC011 +6.00dB, 1F22A0 +4.50dB" (the three strongest)
void MyMesh::formatNeighborSummary(char* reply) {
  int limit = CLI_REPLY_MAX;
  if (from_channel) {   // the repeater's name goes in front over the channel
    int prefix = (int)strlen(_prefs.node_name) + 2;
    if (prefix > 39) prefix = 39;
    limit = CHAN_MSG_MAX - prefix;
  }
  int count = 0;
#if MAX_NEIGHBOURS
  int top[3] = {-1, -1, -1};
  for (int i = 0; i < MAX_NEIGHBOURS; i++) {
    if (neighbours[i].heard_timestamp == 0) continue;
    count++;
    int cur = i;   // insert into the top 3 (strongest first, newest first on a tie)
    for (int k = 0; k < 3 && cur >= 0; k++) {
      if (top[k] < 0 || neighbours[cur].snr > neighbours[top[k]].snr
          || (neighbours[cur].snr == neighbours[top[k]].snr && neighbours[cur].heard_timestamp > neighbours[top[k]].heard_timestamp)) {
        int t = top[k];
        top[k] = cur;
        cur = t;
      }
    }
  }
#endif
  snprintf(reply, 24, "Neighbours %d", count);
#if MAX_NEIGHBOURS
  size_t pos = strlen(reply);
  for (int k = 0; k < 3 && top[k] >= 0; k++) {
    char id[8], snr[10];
    for (int j = 0; j < 3; j++) sprintf(&id[j * 2], "%02X", neighbours[top[k]].id.pub_key[j]);
    fmtSnr(snr, sizeof(snr), neighbours[top[k]].snr);
    char item[40];
    int il = snprintf(item, sizeof(item), "%s%s %sdB", k == 0 ? ", best " : ", ", id, snr);
    if ((int)pos + il > limit) break;
    memcpy(&reply[pos], item, il + 1);
    pos += il;
  }
#endif
}

// item 51: one line per page, strongest first: "A3F122 +8.25dB 5m | 7BC011 +6.00dB 2h | ... p1/3". A page is filled as far
// as the reply fits (at most NEIGHBOR_PER_PAGE entries); the page count is worked out the same way, so no entry is lost.
int MyMesh::formatNeighborList(char* reply, int page) {
#if MAX_NEIGHBOURS
  const NeighbourInfo* sorted[MAX_NEIGHBOURS];
  int total = 0;
  for (int i = 0; i < MAX_NEIGHBOURS; i++) {
    if (neighbours[i].heard_timestamp > 0) sorted[total++] = &neighbours[i];
  }
  if (total == 0) {
    strcpy(reply, "neighbors: list empty");
    return 1;
  }
  std::sort(sorted, sorted + total, [](const NeighbourInfo* a, const NeighbourInfo* b) {
    if (a->snr != b->snr) return a->snr > b->snr;   // strongest first
    return a->heard_timestamp > b->heard_timestamp;
  });
  int limit = CLI_REPLY_MAX - 8;   // room for " pN/M"
  if (from_channel) {
    int prefix = (int)strlen(_prefs.node_name) + 2;
    if (prefix > 39) prefix = 39;
    limit = CHAN_MSG_MAX - prefix - 8;
  }
  uint32_t now = getRTCClock()->getCurrentTime();
  int pages = 1;
  for (int pass = 0; pass < 2; pass++) {   // pass 0 counts the pages, pass 1 writes the wanted one
    int cur_page = 1, in_page = 0, cur_len = 0;
    size_t pos = 0;
    reply[0] = 0;
    for (int i = 0; i < total; i++) {
      const NeighbourInfo& nb = *sorted[i];
      char id[8], snr[10], age[12];
      for (int j = 0; j < 3; j++) sprintf(&id[j * 2], "%02X", nb.id.pub_key[j]);
      fmtSnr(snr, sizeof(snr), nb.snr);
      neighbourAgeStr(age, sizeof(age), now, nb.heard_timestamp);
      char item[40];
      int il = snprintf(item, sizeof(item), "%s %sdB%s%s", id, snr, age[0] ? " " : "", age);
      if (il >= (int)sizeof(item)) il = (int)sizeof(item) - 1;
      int need = il + (in_page ? 3 : 0);   // " | " between entries
      if (in_page >= NEIGHBOR_PER_PAGE || (in_page > 0 && cur_len + need > limit)) {
        cur_page++;
        in_page = 0;
        cur_len = 0;
        need = il;
      }
      if (pass == 1 && cur_page == page) {
        if (in_page) {
          memcpy(&reply[pos], " | ", 4);
          pos += 3;
        }
        memcpy(&reply[pos], item, il + 1);
        pos += il;
      }
      cur_len += need;
      in_page++;
    }
    if (pass == 0) {
      pages = cur_page;
      if (page < 1) page = 1;
      if (page > pages) page = pages;
    } else if (pages > 1) {
      snprintf(&reply[pos], 12, " p%d/%d", page, pages);
    }
  }
  return pages;
#else
  strcpy(reply, "neighbors: list empty");
  return 1;
#endif
}

// 'chanallow set': adds one extra allowed channel hash and writes the reply. Up to CHANALLOW_SLOTS are kept; when all are in use
// the oldest one is overwritten. A hash that is already in the list, or already always allowed, uses no slot.
void MyMesh::chanAllowAdd(uint8_t h, char* reply) {
  if (chan_key_set && h == chan.hash[0]) {
    snprintf(reply, 80, "%02X already allowed (command channel)", h);
    return;
  }
  if (h == public_chan.hash[0]) {
    snprintf(reply, 80, "%02X already allowed (Public)", h);
    return;
  }
  for (uint8_t i = 0; i < chanallow_extra_n; i++) {
    if (chanallow_extra_hash[i] == h) {   // already there: it keeps its place in the overwrite order
      int left = CHANALLOW_SLOTS - chanallow_extra_n;
      snprintf(reply, 80, "%02X already in list, %d slot%s remaining", h, left, left == 1 ? "" : "s");
      return;
    }
  }
  if (chanallow_extra_n < CHANALLOW_SLOTS) {
    chanallow_extra_hash[chanallow_extra_n++] = h;
    int left = CHANALLOW_SLOTS - chanallow_extra_n;
    snprintf(reply, 80, "OK - extra channel hash %02X, %d slot%s remaining", h, left, left == 1 ? "" : "s");
  } else {   // full: drop the oldest (the first), shift the rest down, the new one goes last
    uint8_t old = chanallow_extra_hash[0];
    memmove(&chanallow_extra_hash[0], &chanallow_extra_hash[1], CHANALLOW_SLOTS - 1);
    chanallow_extra_hash[CHANALLOW_SLOTS - 1] = h;
    snprintf(reply, 80, "OK - extra channel hash %02X, %02X overwritten, 0 slots remaining", h, old);
  }
}

// true if the relay whitelist is on and this is a flood advert, or a channel message from a channel that is not allowed
bool MyMesh::chanAllowBlocks(const mesh::Packet* packet) {
  if (!chanallow_on || !packet->isRouteFlood()) return false;
  uint8_t t = packet->getPayloadType();
  if (t == PAYLOAD_TYPE_ADVERT) {   // flood adverts are not relayed while the whitelist is on, counted separately (item 36)
    chanallow_adv_dropped++;        // (our own adverts and the blockhop auto-add from heard adverts are not affected)
    return true;
  }
  if (t != PAYLOAD_TYPE_GRP_TXT && t != PAYLOAD_TYPE_GRP_DATA) return false;   // direct messages, acks ...: relayed as always
  if (packet->payload_len < 1) return false;
  uint8_t h = packet->payload[0];   // channel hash, sent in the clear
  if (chan_key_set && h == chan.hash[0]) return false;   // the command channel is always allowed
  if (h == public_chan.hash[0]) return false;            // so is Public
  for (uint8_t i = 0; i < chanallow_extra_n; i++) {
    if (h == chanallow_extra_hash[i]) return false;      // one of the extra allowed channels
  }
  chanallow_dropped++;
  return true;
}

void MyMesh::saveChannelKey() {   // /chan_key: 1 byte key length + 32 bytes key
  if (_fs == NULL || !chan_key_set) return;
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  _fs->remove(CHAN_KEY_FILE);
  File f = _fs->open(CHAN_KEY_FILE, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  File f = _fs->open(CHAN_KEY_FILE, "w");
#else
  File f = _fs->open(CHAN_KEY_FILE, "w", true);
#endif
  if (f) {
    uint8_t buf[33];
    buf[0] = chan_key_len;
    memcpy(&buf[1], chan.secret, 32);
    f.write(buf, sizeof(buf));
    f.close();
  }
}

void MyMesh::loadChannelKey() {
  if (_fs == NULL || !_fs->exists(CHAN_KEY_FILE)) return;
#if defined(RP2040_PLATFORM)
  File f = _fs->open(CHAN_KEY_FILE, "r");
#else
  File f = _fs->open(CHAN_KEY_FILE);
#endif
  if (f) {
    uint8_t buf[33];
    int n = f.read(buf, sizeof(buf));
    f.close();
    if (n == 33 && (buf[0] == 16 || buf[0] == 32)) {
      memset(&chan, 0, sizeof(chan));
      memcpy(chan.secret, &buf[1], 32);
      mesh::Utils::sha256(chan.hash, sizeof(chan.hash), chan.secret, buf[0]);
      chan_key_len = buf[0];
      chan_key_set = true;
    }
  }
}

bool MyMesh::setChannelKey(const char* key) {
  uint8_t tmp[32];
  int len = -1;
  size_t kl = strlen(key);
  bool all_hex = kl > 0;
  for (size_t i = 0; i < kl; i++) {
    if (hexNibble(key[i]) < 0) all_hex = false;
  }
  if ((kl == 32 || kl == 64) && all_hex) {   // hex (a 24 or 44 character base64 key can't be confused with this)
    len = (int)(kl / 2);
    for (int i = 0; i < len; i++) {
      tmp[i] = (uint8_t)((hexNibble(key[i * 2]) << 4) | hexNibble(key[i * 2 + 1]));
    }
  } else {
    len = b64Decode(key, tmp, sizeof(tmp));
  }
  if (len != 16 && len != 32) return false;
  memset(&chan, 0, sizeof(chan));
  memcpy(chan.secret, tmp, len);
  mesh::Utils::sha256(chan.hash, sizeof(chan.hash), chan.secret, len);   // same as BaseChatMesh::addChannel()
  chan_key_len = (uint8_t)len;
  chan_key_set = true;
  return true;
}

// build and flood a channel text message, the same way BaseChatMesh::sendGroupMessage() does
bool MyMesh::postChannel(const char* text) {
  if (!chan_key_set) return false;
  uint8_t temp[5 + CHAN_MSG_MAX + 40];
  uint32_t ts = getRTCClock()->getCurrentTime();
  if (text[0] == '<') {   // a command for the repeaters: its stamp must be newer than the last one they accepted from us
    if (ts <= last_cmd_post_ts) ts = last_cmd_post_ts + 1;
    last_cmd_post_ts = ts;
  }
  last_post_ts = ts;   // (trail bot relay: see relayPosted)
  memcpy(temp, &ts, 4);
  temp[4] = 0;   // TXT_TYPE_PLAIN
  int prefix_len = snprintf((char*)&temp[5], 40, "%s: ", _prefs.node_name);   // <sender>: <msg>
  if (prefix_len > 39) prefix_len = 39;
  int text_len = (int)strlen(text);
  if (prefix_len + text_len > CHAN_MSG_MAX) text_len = CHAN_MSG_MAX - prefix_len;
  memcpy(&temp[5 + prefix_len], text, text_len);
  temp[5 + prefix_len + text_len] = 0;
  mesh::Packet* pkt = createGroupDatagram(PAYLOAD_TYPE_GRP_TXT, chan, temp, 5 + prefix_len + text_len);
  if (pkt == NULL) return false;
  sendFloodScoped(default_scope, pkt, 0, _prefs.path_hash_mode + 1);
  return true;
}

void MyMesh::chanEnqueue(const char* text, uint32_t gap_after_ms, bool is_report, bool is_relay) {
  if (!chan_key_set) return;            // no key: skipped silently, never retried
  if (chan_q_n >= CHAN_Q_MAX) return;   // queue full: drop
  ChanQueued& q = chan_q[chan_q_n++];
  strncpy(q.text, text, CHAN_MSG_MAX);
  q.text[CHAN_MSG_MAX] = 0;
  q.gap_after_ms = gap_after_ms;
  q.is_report = is_report;
  q.is_relay = is_relay;
  chan_enq_count++;   // item 44: lets the caller see whether a command queued a reply
}

void MyMesh::chanDropReports() {   // an older daily report that never got out is replaced by the new one
  int w = 0;
  for (int i = 0; i < chan_q_n; i++) {
    if (!chan_q[i].is_report) {
      if (w != i) chan_q[w] = chan_q[i];
      w++;
    }
  }
  chan_q_n = (uint8_t)w;
}

void MyMesh::chanService() {   // post queued channel messages, one at a time, only while the radio is awake
  if (chan_q_n == 0) return;
  if (!chan_key_set) {
    chan_q_n = 0;
    return;
  }
  if (chan_gap_on && !millisHasNowPassed(chan_next_send_at)) return;
  ChanQueued q = chan_q[0];
  for (int i = 1; i < chan_q_n; i++) chan_q[i - 1] = chan_q[i];
  chan_q_n--;
  postChannel(q.text);
  if (q.is_relay) relayPosted();   // trail bot relay: the reply collection window starts now
  chan_gap_on = true;
  chan_next_send_at = futureMillis(q.gap_after_ms);
}

void MyMesh::dailyReport() {   // every 24h from boot: one short summary message (item 45)
  if (!report_armed) {
    report_armed = true;
    report_due_at = futureMillis(REPORT_INTERVAL_MS);
    return;
  }
  if (!millisHasNowPassed(report_due_at)) return;
  report_due_at = futureMillis(REPORT_INTERVAL_MS);   // the next report is always 24h after this one
  chanDropReports();
  queueReport();
}

// Item 45: the daily report is one short message: battery now (and the 24 h change once 24 h of readings exist),
// chip temperature high and low from the hourly log, radio-on share. Skipped without a key or without logged data.
// Example: "Battery 3.92V 80%, down 2% over 24h. Chip temp hi 47C lo 15C. Radio on 100%. Tx 14dBm, LNA on."
// Tx power is the configured one; the LNA state is only given on boards that can control it. The channel message is cut at
// CHAN_MSG_MAX including the repeater's name in front, so when a long name leaves no room the last fields are left out, in the
// order LNA, Tx, radio on. Battery and chip temperature always stay.
void MyMesh::queueReport() {
  if (!chan_key_set || batt_log_count == 0) return;
  char buf[CHAN_MSG_MAX + 1];
  unsigned mv_new = batt_log[(batt_log_head + 23) % 24];   // newest hourly reading (the one the trend uses)
  int pos = snprintf(buf, 32, "Battery %u.%02uV %d%%", mv_new / 1000, (mv_new % 1000) / 10, battPercent(mv_new));
  if (batt_trend_valid) {
    int d = (int)(mv_new / 10) - (int)(batt_prev24 / 10);   // centivolts, as in batttrend (item 33)
    int a = d < 0 ? -d : d;
    if (a < 2) {
      pos += snprintf(&buf[pos], 24, ", steady over 24h");
    } else {
      int pct = (a * 100 + 60) / 120;   // same straight line as battpct, nearest whole percent
      pos += snprintf(&buf[pos], 32, ", %s %d%% over 24h", d < 0 ? "down" : "up", pct);
    }
  }
  buf[pos++] = '.';
  buf[pos] = 0;
  int tmin = 0, tmax = 0;   // chip temperature from the hourly log, tenths of a degree
  bool have_t = false;
  for (int i = 0; i < batt_log_count; i++) {
    int idx = (batt_log_head + 24 - batt_log_count + i) % 24;
    if (temp_log[idx] == INT16_MIN) continue;
    int v = temp_log[idx];
    if (!have_t || v < tmin) tmin = v;
    if (!have_t || v > tmax) tmax = v;
    have_t = true;
  }
  if (have_t) {
    int hi = tmax >= 0 ? (tmax + 5) / 10 : -((-tmax + 5) / 10);   // nearest whole degree
    int lo = tmin >= 0 ? (tmin + 5) / 10 : -((-tmin + 5) / 10);
    pos += snprintf(&buf[pos], 40, " Chip temp hi %dC lo %dC.", hi, lo);
  }
  int name_len = (int)strlen(_prefs.node_name) + 2;   // what postChannel() puts in front: "<name>: "
  if (name_len > 39) name_len = 39;
  int limit = CHAN_MSG_MAX - name_len;                // room left for the report text
  bool room = true;                                   // once a field does not fit, the later ones are left out too
  int on = batt_trend_valid ? radioOnPercentTrend() : -1;   // the same 24 h as the trend, else since boot
  if (on < 0) on = radioOnPercentSinceOldest();
  if (on >= 0) {
    char f[24];
    int n = snprintf(f, sizeof(f), " Radio on %d%%.", on);
    if (pos + n <= limit) pos += snprintf(&buf[pos], 24, "%s", f);
    else room = false;
  }
  if (room) {
    char f[16];
    int n = snprintf(f, sizeof(f), " Tx %ddBm", (int)_prefs.tx_power_dbm);
    if (pos + n + 1 <= limit) {   // +1 for the closing '.'
      pos += snprintf(&buf[pos], 16, "%s", f);
      if (board.canControlLoRaFemLna()) {   // only boards with a controllable LNA
        const char* l = board.isLoRaFemLnaEnabled() ? ", LNA on" : ", LNA off";
        int ln = (int)strlen(l);
        if (pos + ln + 1 <= limit) pos += snprintf(&buf[pos], 12, "%s", l);
      }
      buf[pos++] = '.';
      buf[pos] = 0;
    }
  }
  chanEnqueue(buf, CHAN_GAP_MS, true);
}

void MyMesh::formatStatus(char* reply) {
  unsigned mv = board.getBattMilliVolts();
  float t = board.getMCUTemperature();
  int blocked = 0;
  for (int i = 0; i < MAX_BLOCKHOP; i++) {
    if (blockhop[i].len) blocked++;
  }
  unsigned long up = (unsigned long)(uptime_millis / 1000ULL);
  int pos = snprintf(reply, 32, "Bat %u.%02uV %d%%", mv / 1000, (mv % 1000) / 10, battPercent(mv));
  if (!isnan(t)) {
    int t10 = (int)(t * 10.0f + (t >= 0 ? 0.5f : -0.5f));
    int a = t10 < 0 ? -t10 : t10;
    pos += snprintf(&reply[pos], 16, ", %s%d.%dC", t10 < 0 ? "-" : "", a / 10, a % 10);
  }
  int on = radioOnPercentSinceOldest();   // share of time the radio was on (item 34)
  if (on >= 0) pos += snprintf(&reply[pos], 16, ", on %d%%", on);
  else pos += snprintf(&reply[pos], 16, ", on -");
  char hops[8];   // hops the channel command took to reach us ('-' when the command did not come over the channel)
  if (cmd_hops >= 0) snprintf(hops, sizeof(hops), "%d", (int)cmd_hops);
  else strcpy(hops, "-");
  char upstr[24];
  fmtUptime(upstr, sizeof(upstr), up);
  int w = snprintf(&reply[pos], CLI_REPLY_MAX - pos, ", cycle %s, auto %s, blocked %d, key %s, hops %s, up %s",
                   cycle_active ? "on" : "off", sleep_auto_enabled ? "on" : "off", blocked,
                   chan_key_set ? "set" : "not set", hops, upstr);
  if (bot_key_set && w > 0 && pos + w < CLI_REPLY_MAX - 10) {   // trail bot (item 32): shown only when a bot key is set
    strcat(reply, bot_on ? ", bot on" : ", bot off");
  }
  int sl = (int)strlen(reply);
  int tcount = testCount();
  if (tcount > 0 && sl < CLI_REPLY_MAX - 16) {   // test channels: shown only when a test key is set
    char tb[16];
    snprintf(tb, sizeof(tb), ", test %s x%d", test_on ? "on" : "off", tcount);
    strcat(reply, tb);
  }
  sl = (int)strlen(reply);
  if (calc_key_set && sl < CLI_REPLY_MAX - 10) strcat(reply, calc_on ? ", calc on" : ", calc off");   // calculator channel: shown only when its key is set
  sl = (int)strlen(reply);
  if (relay_key_set && sl < CLI_REPLY_MAX - 12) strcat(reply, relay_on ? ", relaych on" : ", relaych off");   // relay channel: shown only when its key is set
  sl = (int)strlen(reply);
  if ((bot_key_set || tcount > 0) && sl < CLI_REPLY_MAX - 12) {   // trail bot relay: how many commands are on the relay list
    char rb[16];
    snprintf(rb, sizeof(rb), ", relay %d", (int)relay_n);
    strcat(reply, rb);
  }
}

void MyMesh::noteAutoBlock(const uint8_t* key, uint8_t len) {
  for (int i = 0; i < blk_pending_n; i++) {
    if (blk_pending_len[i] == len && memcmp(blk_pending[i], key, len) == 0) return;
  }
  if (blk_pending_n >= MAX_BLOCKHOP) return;
  memcpy(blk_pending[blk_pending_n], key, len);
  blk_pending_len[blk_pending_n] = len;
  blk_pending_n++;
}

void MyMesh::blockNoticeService() {   // at most one notice an hour, listing every new ID since the last one
  if (blk_pending_n == 0) return;
  if (blk_msg_armed && !millisHasNowPassed(blk_next_msg)) return;
  char msg[CHAN_MSG_MAX + 1];
  int pos = snprintf(msg, sizeof(msg), "Auto-blocked repeater");
  for (int i = 0; i < blk_pending_n; i++) {
    if (pos + 2 + 6 + 1 > 100) break;   // keep the notice short
    char id[8];
    for (int j = 0; j < blk_pending_len[i]; j++) sprintf(&id[j * 2], "%02X", blk_pending[i][j]);
    pos += snprintf(&msg[pos], 12, "%s%s", i ? ", " : " ", id);
  }
  blk_pending_n = 0;
  blk_msg_armed = true;
  blk_next_msg = futureMillis(BLOCK_NOTICE_GAP_MS);
  chanEnqueue(msg, CHAN_GAP_MS);
}

// ---------------------- trail info bot ('botchan', item 32) ----------------------

// true if ch is the command channel (same key, or same 1 byte hash): the bot must never share it
bool MyMesh::botSameAsCommandChannel(const mesh::GroupChannel& ch) const {
  if (!chan_key_set) return false;
  return memcmp(ch.secret, chan.secret, sizeof(chan.secret)) == 0 || ch.hash[0] == chan.hash[0];
}

// why `ch` cannot be the key of bot channel `which` (BOT_CH_BOT / BOT_CH_TEST), or NULL if it is fine. The key (or its 1 byte
// hash) must differ from Public, the command channel, the bot channel and the other test channels. skip_slot = the test slot
// being replaced (it may match itself), or -1.
const char* MyMesh::botKeyConflict(const mesh::GroupChannel& ch, uint8_t which, int skip_slot) const {
  const bool is_test = which == BOT_CH_TEST;
  const bool is_calc = which == BOT_CH_CALC;
  const bool is_relay = which == BOT_CH_RELAY;
  const char* who = is_test ? "test" : (is_calc ? "calc" : (is_relay ? "relay" : "bot"));
  static char msg[64];
  if (memcmp(ch.secret, public_chan.secret, sizeof(ch.secret)) == 0) return "Err - not the Public key";
  if (botSameAsCommandChannel(ch)) {
    snprintf(msg, sizeof(msg), "Err - %s key (or its hash) matches the command channel", who);
    return msg;
  }
  if (which != BOT_CH_BOT) {   // a test or calculator key must differ from the bot channel
    if (bot_key_set && (memcmp(ch.secret, bot_chan.secret, sizeof(ch.secret)) == 0 || ch.hash[0] == bot_chan.hash[0])) {
      snprintf(msg, sizeof(msg), "Err - %s key (or its hash) matches the bot channel", who);
      return msg;
    }
  }
  if (is_test) {
    for (int i = 0; i < TEST_CH_MAX; i++) {
      if (i == skip_slot || !test_slot_set[i]) continue;
      if (memcmp(ch.secret, test_chans[i].secret, sizeof(ch.secret)) == 0 || ch.hash[0] == test_chans[i].hash[0])
        return "Err - test key (or its hash) matches another test channel";
    }
  } else {   // the bot and calculator keys must differ from every test channel
    for (int i = 0; i < TEST_CH_MAX; i++) {
      if (!test_slot_set[i]) continue;
      if (memcmp(ch.secret, test_chans[i].secret, sizeof(ch.secret)) == 0 || ch.hash[0] == test_chans[i].hash[0]) {
        snprintf(msg, sizeof(msg), "Err - %s key (or its hash) matches a test channel", who);
        return msg;
      }
    }
  }
  if (!is_calc && calc_key_set && (memcmp(ch.secret, calc_chan.secret, sizeof(ch.secret)) == 0 || ch.hash[0] == calc_chan.hash[0])) {
    snprintf(msg, sizeof(msg), "Err - %s key (or its hash) matches the calc channel", who);
    return msg;
  }
  if (!is_relay && relay_key_set && (memcmp(ch.secret, relay_chan.secret, sizeof(ch.secret)) == 0 || ch.hash[0] == relay_chan.hash[0])) {
    snprintf(msg, sizeof(msg), "Err - %s key (or its hash) matches the relay channel", who);
    return msg;
  }
  return NULL;
}

int MyMesh::testCount() const {
  int n = 0;
  for (int i = 0; i < TEST_CH_MAX; i++) {
    if (test_slot_set[i]) n++;
  }
  return n;
}

// /bot_key: 1 byte key length + 32 bytes key (same layout as /chan_key)
void MyMesh::saveBotKey() {
  if (_fs == NULL || !bot_key_set) return;
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  _fs->remove(BOT_KEY_FILE);
  File f = _fs->open(BOT_KEY_FILE, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  File f = _fs->open(BOT_KEY_FILE, "w");
#else
  File f = _fs->open(BOT_KEY_FILE, "w", true);
#endif
  if (f) {
    uint8_t buf[33];
    buf[0] = bot_key_len;
    memcpy(&buf[1], bot_chan.secret, 32);
    f.write(buf, sizeof(buf));
    f.close();
  }
}

void MyMesh::loadBotKey() {
  if (_fs == NULL || !_fs->exists(BOT_KEY_FILE)) return;
#if defined(RP2040_PLATFORM)
  File f = _fs->open(BOT_KEY_FILE, "r");
#else
  File f = _fs->open(BOT_KEY_FILE);
#endif
  if (f) {
    uint8_t buf[33];
    int n = f.read(buf, sizeof(buf));
    f.close();
    if (n == 33 && (buf[0] == 16 || buf[0] == 32)) {
      mesh::GroupChannel tmp;
      memset(&tmp, 0, sizeof(tmp));
      memcpy(tmp.secret, &buf[1], 32);
      mesh::Utils::sha256(tmp.hash, sizeof(tmp.hash), tmp.secret, buf[0]);
      if (botKeyConflict(tmp, BOT_CH_BOT, -1) != NULL) return;   // never share the command channel / Public (e.g. a key was changed later)
      bot_chan = tmp;
      bot_key_len = buf[0];
      bot_key_set = true;
    }
  }
}

// /test_key: TEST_CH_MAX records of 33 bytes (1 byte key length, 0 = slot empty, then 32 bytes key). The first record is the
// same layout the single-channel version used, so an older /test_key loads into slot 1.
void MyMesh::saveTestKeys() {
  if (_fs == NULL) return;
  if (testCount() == 0) {
    _fs->remove(TEST_KEY_FILE);
    return;
  }
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  _fs->remove(TEST_KEY_FILE);
  File f = _fs->open(TEST_KEY_FILE, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  File f = _fs->open(TEST_KEY_FILE, "w");
#else
  File f = _fs->open(TEST_KEY_FILE, "w", true);
#endif
  if (f) {
    uint8_t buf[33 * TEST_CH_MAX];
    memset(buf, 0, sizeof(buf));
    for (int i = 0; i < TEST_CH_MAX; i++) {
      if (!test_slot_set[i]) continue;
      buf[i * 33] = test_key_len[i];
      memcpy(&buf[i * 33 + 1], test_chans[i].secret, 32);
    }
    f.write(buf, sizeof(buf));
    f.close();
  }
}

void MyMesh::loadTestKeys() {
  if (_fs == NULL || !_fs->exists(TEST_KEY_FILE)) return;
#if defined(RP2040_PLATFORM)
  File f = _fs->open(TEST_KEY_FILE, "r");
#else
  File f = _fs->open(TEST_KEY_FILE);
#endif
  if (f) {
    uint8_t buf[33 * TEST_CH_MAX];
    int n = f.read(buf, sizeof(buf));
    f.close();
    for (int i = 0; i < TEST_CH_MAX && (i + 1) * 33 <= n; i++) {
      const uint8_t* rec = &buf[i * 33];
      if (rec[0] != 16 && rec[0] != 32) continue;   // empty slot
      mesh::GroupChannel tmp;
      memset(&tmp, 0, sizeof(tmp));
      memcpy(tmp.secret, &rec[1], 32);
      mesh::Utils::sha256(tmp.hash, sizeof(tmp.hash), tmp.secret, rec[0]);
      if (botKeyConflict(tmp, BOT_CH_TEST, i) != NULL) continue;   // never share the command channel / Public / the bot channel / another test channel
      test_chans[i] = tmp;
      test_key_len[i] = rec[0];
      test_slot_set[i] = true;
    }
  }
}

// /calc_key: 1 byte key length + 32 bytes key (same layout as /bot_key)
void MyMesh::saveCalcKey() {
  if (_fs == NULL || !calc_key_set) return;
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  _fs->remove(CALC_KEY_FILE);
  File f = _fs->open(CALC_KEY_FILE, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  File f = _fs->open(CALC_KEY_FILE, "w");
#else
  File f = _fs->open(CALC_KEY_FILE, "w", true);
#endif
  if (f) {
    uint8_t buf[33];
    buf[0] = calc_key_len;
    memcpy(&buf[1], calc_chan.secret, 32);
    f.write(buf, sizeof(buf));
    f.close();
  }
}

void MyMesh::loadCalcKey() {
  if (_fs == NULL || !_fs->exists(CALC_KEY_FILE)) return;
#if defined(RP2040_PLATFORM)
  File f = _fs->open(CALC_KEY_FILE, "r");
#else
  File f = _fs->open(CALC_KEY_FILE);
#endif
  if (f) {
    uint8_t buf[33];
    int n = f.read(buf, sizeof(buf));
    f.close();
    if (n == 33 && (buf[0] == 16 || buf[0] == 32)) {
      mesh::GroupChannel tmp;
      memset(&tmp, 0, sizeof(tmp));
      memcpy(tmp.secret, &buf[1], 32);
      mesh::Utils::sha256(tmp.hash, sizeof(tmp.hash), tmp.secret, buf[0]);
      if (botKeyConflict(tmp, BOT_CH_CALC, -1) != NULL) return;   // never share the command channel / Public / the bot or a test channel
      calc_chan = tmp;
      calc_key_len = buf[0];
      calc_key_set = true;
    }
  }
}

// /relay_key: 1 byte key length + 32 bytes key (same layout as /bot_key)
void MyMesh::saveRelayKey() {
  if (_fs == NULL || !relay_key_set) return;
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  _fs->remove(RELAY_KEY_FILE);
  File f = _fs->open(RELAY_KEY_FILE, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  File f = _fs->open(RELAY_KEY_FILE, "w");
#else
  File f = _fs->open(RELAY_KEY_FILE, "w", true);
#endif
  if (f) {
    uint8_t buf[33];
    buf[0] = relay_key_len;
    memcpy(&buf[1], relay_chan.secret, 32);
    f.write(buf, sizeof(buf));
    f.close();
  }
}

void MyMesh::loadRelayKey() {
  if (_fs == NULL || !_fs->exists(RELAY_KEY_FILE)) return;
#if defined(RP2040_PLATFORM)
  File f = _fs->open(RELAY_KEY_FILE, "r");
#else
  File f = _fs->open(RELAY_KEY_FILE);
#endif
  if (f) {
    uint8_t buf[33];
    int n = f.read(buf, sizeof(buf));
    f.close();
    if (n == 33 && (buf[0] == 16 || buf[0] == 32)) {
      mesh::GroupChannel tmp;
      memset(&tmp, 0, sizeof(tmp));
      memcpy(tmp.secret, &buf[1], 32);
      mesh::Utils::sha256(tmp.hash, sizeof(tmp.hash), tmp.secret, buf[0]);
      if (botKeyConflict(tmp, BOT_CH_RELAY, -1) != NULL) return;   // never share the command channel / Public / the bot, test or calc channel
      relay_chan = tmp;
      relay_key_len = buf[0];
      relay_key_set = true;
    }
  }
}

// ---- reply queue: up to BOT_ANS_MAX answers (each up to BOT_Q_MAX messages) shared by the bot channel and the #test channel ----

void MyMesh::botQueueClear() {
  bot_q_n = 0;
  bot_ans_n = 0;
  relay_active = false;   // a relay in progress is dropped too (the radio is going to sleep)
}

// drop the waiting answers of channels ch_lo to ch_hi (switched off or key cleared); the other channels' answers stay
void MyMesh::botQueueDropChannel(uint8_t ch_lo, uint8_t ch_hi) {
  if (relay_active && relay_ch >= ch_lo && relay_ch <= ch_hi) relay_active = false;   // its results had nowhere to go
  int src = 0, dst = 0, dst_ans = 0;
  for (int a = 0; a < bot_ans_n; a++) {
    int len = bot_ans_len[a];
    if (bot_ans_ch[a] < ch_lo || bot_ans_ch[a] > ch_hi) {
      for (int i = 0; i < len; i++, dst++) {
        if (dst != src + i) strcpy(bot_q[dst], bot_q[src + i]);
      }
      bot_ans_len[dst_ans] = (uint8_t)len;
      bot_ans_ch[dst_ans] = bot_ans_ch[a];
      bot_ans_who[dst_ans] = bot_ans_who[a];
      dst_ans++;
    }
    src += len;
  }
  bot_q_n = (uint8_t)dst;
  bot_ans_n = (uint8_t)dst_ans;
}

// an answer of n messages was just written at bot_q[bot_q_n]: queue it. `spread` = first reply 2 to 10 s from now (random, so bot
// repeaters do not collide); an answer queued behind others just follows them at the normal 5 s gap.
void MyMesh::botCommit(uint8_t ch, uint16_t who, int n, bool spread) {
  bool was_empty = bot_q_n == 0;
  bot_ans_len[bot_ans_n] = (uint8_t)n;
  bot_ans_ch[bot_ans_n] = ch;
  bot_ans_who[bot_ans_n] = who;
  bot_ans_n++;
  bot_q_n = (uint8_t)(bot_q_n + n);
  if (was_empty) {
    unsigned long at = futureMillis(spread ? getRNG()->nextInt(BOT_FIRST_MIN_MS, BOT_FIRST_MAX_MS + 1) : 0);
    // never closer than the 5 s gap to the previous message
    if (!millisHasNowPassed(bot_next_send_at) && (long)(bot_next_send_at - at) > 0) at = bot_next_send_at;
    bot_next_send_at = at;
  }
}

// true while this person still has an answer waiting, or sent their last answer less than 10 s ago
bool MyMesh::botUserBlocked(uint16_t id) const {
  for (int a = 0; a < bot_ans_n; a++) {
    if (bot_ans_who[a] == id) return true;
  }
  for (int i = 0; i < BOT_CD_MAX; i++) {
    if (bot_cd[i].id == id && !millisHasNowPassed(bot_cd[i].ready_at)) return true;
  }
  return false;
}

// this person's answer is complete: 10 s before their next request is answered
void MyMesh::botUserDone(uint16_t id) {
  if (id == 0) return;
  int pick = -1;
  for (int i = 0; i < BOT_CD_MAX; i++) {
    if (bot_cd[i].id == id) { pick = i; break; }
  }
  if (pick < 0) {
    for (int i = 0; i < BOT_CD_MAX; i++) {   // a free or expired entry
      if (bot_cd[i].id == 0 || millisHasNowPassed(bot_cd[i].ready_at)) { pick = i; break; }
    }
  }
  if (pick < 0) {   // all in use: replace the one that ends first
    pick = 0;
    for (int i = 1; i < BOT_CD_MAX; i++) {
      if ((long)(bot_cd[i].ready_at - bot_cd[pick].ready_at) < 0) pick = i;
    }
  }
  bot_cd[pick].id = id;
  bot_cd[pick].ready_at = futureMillis(BOT_USER_COOLDOWN_MS);
}

// once an hour: a sample for "has anything changed?" and "lower than usual?"
void MyMesh::selfSample() {
  if (!millisHasNowPassed(selfh_next_ms)) return;
  selfh_next_ms = futureMillis(3600000UL);
  HikeSelf sv;
  botSelfReadings(&sv);
  uint16_t ids[SELF_HIST_N];
  int n = 0;
#if MAX_NEIGHBOURS
  for (int i = 0; i < MAX_NEIGHBOURS && n < SELF_HIST_N; i++) {
    if (neighbours[i].heard_timestamp == 0) continue;
    ids[n++] = (uint16_t)((neighbours[i].id.pub_key[0] << 8) | neighbours[i].id.pub_key[1]);
  }
#endif
  selfHistAdd(&sv, ids, n);
}

// The repeater's own readings for the trail bot's answers about itself (SelfBot.h): "how are you feeling?", "how's your battery?".
// Read-only: nothing here changes any setting. The same figures the cmdbot ledger and the daily report use.
void MyMesh::botSelfReadings(HikeSelf* s) {
  memset(s, 0, sizeof(*s));
  s->have = true;
  unsigned mv = board.getBattMilliVolts();
  s->batt_mv = (int)mv;
  s->batt_pct = mv >= 1000 ? battPercent(mv) : -1;   // under 1 V there is no battery to talk about
  s->has_trend = false;
  if (batt_trend_valid && batt_log_count > 0) {   // the same 24 hour comparison as 'batttrend'
    unsigned mv_new = batt_log[(batt_log_head + 23) % 24];
    int d = (int)(mv_new / 10) - (int)(batt_prev24 / 10);   // centivolts
    int a = d < 0 ? -d : d;
    int pct = a < 2 ? 0 : (a * 100 + 60) / 120;
    s->has_trend = true;
    s->trend_pct = d < 0 ? -pct : pct;
  }
  s->neighbours = -1;
#if MAX_NEIGHBOURS
  {
    int n = 0, best = -1, worst = -1, newest = -1;
    for (int i = 0; i < MAX_NEIGHBOURS; i++) {
      if (neighbours[i].heard_timestamp == 0) continue;
      n++;
      if (best < 0 || neighbours[i].snr > neighbours[best].snr) best = i;
      if (worst < 0 || neighbours[i].snr < neighbours[worst].snr) worst = i;
      if (newest < 0 || neighbours[i].heard_timestamp > neighbours[newest].heard_timestamp) newest = i;
    }
    s->neighbours = n;
    // how a neighbour is called: its advert name, or "the repeater 2F1E" (the start of its key) when no name is known
    auto label = [&](int i, char* o, size_t osz) {
      if (neighbours[i].name[0]) snprintf(o, osz, "%s", neighbours[i].name);
      else snprintf(o, osz, "the repeater %02X%02X", neighbours[i].id.pub_key[0], neighbours[i].id.pub_key[1]);
    };
    if (best >= 0) {
      float snr = (float)neighbours[best].snr / 4.0f;   // stored multiplied by 4
      s->has_best = true;
      s->best_snr10 = (int)(snr * 10.0f + (snr >= 0 ? 0.5f : -0.5f));
      label(best, s->best_name, sizeof(s->best_name));
    }
    if (worst >= 0 && worst != best && n > 1) {
      float snr = (float)neighbours[worst].snr / 4.0f;
      s->has_quiet = true;
      s->quiet_snr10 = (int)(snr * 10.0f + (snr >= 0 ? 0.5f : -0.5f));
      label(worst, s->quiet_name, sizeof(s->quiet_name));
    }
    if (newest >= 0) {
      label(newest, s->last_name, sizeof(s->last_name));
      uint32_t now_t = getRTCClock()->getCurrentTime();
      s->last_age_s = now_t > neighbours[newest].heard_timestamp ? now_t - neighbours[newest].heard_timestamp : 0;
    }
  }
#endif
  float t = board.getMCUTemperature();   // NAN on boards without a sensor
  if (!isnan(t)) {
    s->has_temp = true;
    s->temp_c = (int)(t + (t >= 0 ? 0.5f : -0.5f));
    int tmin = 0, tmax = 0, nread = 0;   // 24 hour low and high from the hourly log (needs 2 readings)
    for (int i = 0; i < batt_log_count; i++) {
      int idx = (batt_log_head + 24 - batt_log_count + i) % 24;
      if (temp_log[idx] == INT16_MIN) continue;
      int v = temp_log[idx];
      if (nread == 0 || v < tmin) tmin = v;
      if (nread == 0 || v > tmax) tmax = v;
      nread++;
    }
    if (nread >= 2) {
      s->has_range = true;
      s->temp_hi = tmax >= 0 ? (tmax + 5) / 10 : -((-tmax + 5) / 10);
      s->temp_lo = tmin >= 0 ? (tmin + 5) / 10 : -((-tmin + 5) / 10);
    }
  }
  s->tx_dbm = (int)_prefs.tx_power_dbm;
  s->uptime_s = (uint32_t)(uptime_millis / 1000);
  s->noise_dbm = (int)_radio->getNoiseFloor();
  s->pk_total = (uint32_t)(radio_driver.getPacketsRecv() + radio_driver.getPacketsSent());
  s->air_s = (uint32_t)(getTotalAirTime() / 1000);
  s->bot_replies = bot_replies;
}

// a message heard on the bot channel or the #test channel: "<sender>: !<trail, town, 'trails' or 'test'>".
// Only called while that channel is on and the radio is awake.
// hops / snr / rssi describe how this repeater heard the message ('!test' reports them; rssi is the radio's last reading).
// ch = BOT_CH_BOT: trails, hiking help, '!test' and chat. ch >= BOT_CH_TEST (a test channel): only '!test', '!ping' and the radio-check phrases.
void MyMesh::handleBotMessage(const char* text, int hops, float snr, int rssi, uint8_t ch) {
  const char* body = strstr(text, ": ");   // "<sender>: <message>"
  if (body == NULL) return;
  int slen = (int)(body - text);           // length of the sender name
  body += 2;
  while (*body == ' ') body++;
  if (*body != '!') return;                                         // '!' is the only trigger
  if (bot_ans_n >= BOT_ANS_MAX) return;                             // the queue is full: this request is ignored
  char nm[CHAT_NAME_MAX + 8];
  chatCleanName(text, slen, nm);
  uint16_t who = chatHash(nm, (int)strlen(nm));                     // the same id the bot's memory of people uses
  if (botUserBlocked(who)) return;                                  // this person: one answer per 10 s at most
  if (wk.on && wk.who == who) return;                               // their Wikipedia lookup is still running
  if (ch == BOT_CH_BOT) {   // "!more": the next sentences of the article this person asked about
    const char* mw = body + 1;
    while (*mw == ' ') mw++;
    if (lowerc((unsigned char)mw[0]) == 'm' && lowerc((unsigned char)mw[1]) == 'o' && lowerc((unsigned char)mw[2]) == 'r' && lowerc((unsigned char)mw[3]) == 'e' &&
        (mw[4] == 0 || mw[4] == ' ' || mw[4] == '?' || mw[4] == '!') && wikiMore(who, ch)) return;
  {
    const char* d = body + 2;   // "!2": a choice from a "which one?" list
    while (*d == ' ' || *d == '!') d++;
    if (d[0] >= '1' && d[0] <= '5' && (d[1] == 0 || d[1] == ' ') && wikiPick(who, ch, d[0] - '0')) return;
  }
  }
  if (ch == BOT_CH_RELAY) {   // the relay channel: relay commands ("!ver all": posted on the command channel, answered later) and "!help" only
    const char* rq = body + 1;
    while (*rq == ' ') rq++;
    char hw[10];
    int hl = 0;
    while (rq[hl] && rq[hl] != ' ' && rq[hl] != '?' && hl < 9) { hw[hl] = (char)lowerc((unsigned char)rq[hl]); hl++; }
    hw[hl] = 0;
    bool only_word = rq[hl] == 0 || rq[hl] == '?' || rq[hl] == ' ';
    if (only_word && (strcmp(hw, "help") == 0 || strcmp(hw, "relay") == 0 || strcmp(hw, "commands") == 0)) {
      relayHelp(who, ch);
      return;
    }
    relayRequest(rq, who, ch);
    return;   // nothing else is read here
  }
  HikeCtx hc;
  memset(&hc, 0, sizeof(hc));
  hc.sender = text;                                                 // the sender's name is the text before the ": "
  hc.slen = slen;
  hc.node_name = _prefs.node_name;
  uint32_t now = getRTCClock()->getCurrentTime();
  hc.now_utc = now < CLOCK_VALID_AFTER ? 0 : now;                   // 0 = clock not set
  hc.snr10 = (int)(snr * 10.0f + (snr >= 0 ? 0.5f : -0.5f));
  hc.rssi = rssi;
  hc.hops = hops;
  hc.seed = (uint32_t)getRNG()->nextInt(0, 65536);
  hc.test_only = (ch >= BOT_CH_TEST && ch < BOT_CH_CALC);
  hc.calc_only = (ch == BOT_CH_CALC);
#if defined(ESP32) && defined(WIKI_ENABLED)
  hc.wiki_ok = ch == BOT_CH_BOT && wifi_on && !sleeping && !wk.on && wikinetConnected() && millisHasNowPassed(wk_next_ms);
#endif
  if (ch == BOT_CH_BOT) {
    botSelfReadings(&hc.self);                                      // only the bot channel chats; the test and calc channels never need these
    hc.relay = NULL;                                                // relay commands work on the relay channel only, so the bot channel never lists them
    hc.relay_n = 0;
  }
  // the reply is written straight after the messages already waiting; there is always room for BOT_Q_MAX more while
  // fewer than BOT_ANS_MAX answers wait (an answer is never longer than BOT_Q_MAX messages)
  int n = hikebotReply(&hc, body + 1, bot_q + bot_q_n);
  if (hc.wiki_more && wikiMore(who, ch)) return;
  if (hc.wants_wiki && wikiStart(who, ch, hc.wiki_term, n > 0 ? n : 0, hc.wiki_q)) return;   // the answer (or the reply written above) follows in wikiService()
  if (n <= 0) return;
  if (n > BOT_Q_MAX) n = BOT_Q_MAX;
  botCommit(ch, who, n, true);
  if (ch == BOT_CH_CALC) calc_replies++;
  else if (ch != BOT_CH_BOT) test_replies++;
  else bot_replies++;
}

// build and flood a text message on the bot channel (ch = BOT_CH_BOT) or a test channel (BOT_CH_TEST + slot), the same way
// postChannel() does but with that channel's key and the bot length limit
bool MyMesh::postBotMessage(const char* text, uint8_t ch) {
  const bool is_calc = ch == BOT_CH_CALC;
  const bool is_relay = ch == BOT_CH_RELAY;
  const bool is_test = ch != BOT_CH_BOT && !is_calc && !is_relay;
  int slot = (int)ch - BOT_CH_TEST;
  if (is_test && (slot < 0 || slot >= TEST_CH_MAX)) return false;
  if (!(is_relay ? relay_key_set : (is_calc ? calc_key_set : (is_test ? test_slot_set[slot] : bot_key_set)))) return false;
  const mesh::GroupChannel& kc = is_relay ? relay_chan : (is_calc ? calc_chan : (is_test ? test_chans[slot] : bot_chan));
  uint8_t temp[5 + BOT_MSG_MAX + 40];
  uint32_t ts = getRTCClock()->getCurrentTime();
  memcpy(temp, &ts, 4);
  temp[4] = 0;   // TXT_TYPE_PLAIN
  int prefix_len = snprintf((char*)&temp[5], 40, "%s: ", _prefs.node_name);   // <sender>: <msg>
  if (prefix_len > 39) prefix_len = 39;
  int text_len = (int)strlen(text);
  if (prefix_len + text_len > BOT_MSG_MAX) text_len = BOT_MSG_MAX - prefix_len;
  memcpy(&temp[5 + prefix_len], text, text_len);
  temp[5 + prefix_len + text_len] = 0;
  mesh::Packet* pkt = createGroupDatagram(PAYLOAD_TYPE_GRP_TXT, kc, temp, 5 + prefix_len + text_len);
  if (pkt == NULL) return false;
  sendFloodScoped(default_scope, pkt, 0, _prefs.path_hash_mode + 1);
  return true;
}

void MyMesh::botService() {   // post the queued bot messages, one at a time, only while the radio is awake
  if (bot_q_n == 0) return;
  uint8_t ch = bot_ans_ch[0];
  bool key_ok = ch == BOT_CH_RELAY ? relay_key_set
                : ch == BOT_CH_CALC ? calc_key_set
                : (ch == BOT_CH_BOT ? bot_key_set
                   : ((int)ch - BOT_CH_TEST < TEST_CH_MAX && test_slot_set[(int)ch - BOT_CH_TEST]));
  if (!key_ok) {   // (a 'say' may be queued while the channel is off; 'off', 'clear' and sleep empty the queue themselves)
    botQueueDropChannel(ch, ch);
    return;
  }
  if (!millisHasNowPassed(bot_next_send_at)) return;
  char msg[BOT_MSG_MAX + 1];
  strcpy(msg, bot_q[0]);
  for (int i = 1; i < bot_q_n; i++) strcpy(bot_q[i - 1], bot_q[i]);
  bot_q_n--;
  postBotMessage(msg, ch);
  bot_next_send_at = futureMillis(BOT_GAP_MS);
  if (--bot_ans_len[0] == 0) {   // that answer is complete: its sender waits 10 s, the next answer moves up
    botUserDone(bot_ans_who[0]);
    for (int a = 1; a < bot_ans_n; a++) {
      bot_ans_len[a - 1] = bot_ans_len[a];
      bot_ans_ch[a - 1] = bot_ans_ch[a];
      bot_ans_who[a - 1] = bot_ans_who[a];
    }
    bot_ans_n--;
  }
}

// ---------------------- command relay ('relaychan relay') ----------------------
// RELAY-BEGIN
// The commands the repeaters accept over the command channel (what handleChannelCommand runs). `buf` is the command without
// its target, `to_all` = it was addressed to 'all'. The relay uses this too, so a command can only be put on the relay list
// if the repeaters would really run it.
bool MyMesh::chanCommandAllowed(const char* buf, bool to_all) const {
  bool timed_sleep = (strncmp(buf, "sleep until ", 12) == 0) || (strncmp(buf, "sleep ", 6) == 0 && buf[6] >= '0' && buf[6] <= '9');
  bool secret_get = false;   // never hand out the private key or passwords over the channel
  if (strncmp(buf, "get ", 4) == 0) {
    for (const char* p = buf + 4; *p; p++) {
      if (strncmp(p, "prv", 3) == 0 || strncmp(p, "password", 8) == 0 || strncmp(p, "secret", 6) == 0) secret_get = true;
    }
  }
  // item 46: 'reboot' and 'set tx <n>' are accepted only when addressed to this repeater by name (never to 'all')
  // item 51: the full 'neighbors list' is named-only too (every repeater sending several pages would cost too much airtime)
  bool named_only = strcmp(buf, "reboot") == 0 || strncmp(buf, "set tx ", 7) == 0
                    || strncmp(buf, "neighbors list", 14) == 0 || strncmp(buf, "neighbours list", 15) == 0
                    || strcmp(buf, "discover neighbors") == 0 || strcmp(buf, "discover neighbours") == 0   // item 52 (named only: every
                    || strcmp(buf, "discover.neighbors") == 0;                                           // repeater transmitting at once would collide)
  bool allowed = timed_sleep || strcmp(buf, "battlog") == 0 || strcmp(buf, "battpct") == 0 || strcmp(buf, "batttrend") == 0 || strcmp(buf, "templog") == 0
                 || strcmp(buf, "status") == 0 || strcmp(buf, "report") == 0 || strcmp(buf, "advert") == 0
                 || strcmp(buf, "ver") == 0 || strcmp(buf, "clock") == 0   // read-only commands
                 || strcmp(buf, "stats-core") == 0 || strcmp(buf, "stats-radio") == 0 || strcmp(buf, "stats-packets") == 0
                 || (strncmp(buf, "get ", 4) == 0 && !secret_get)   // every 'get' command except the secrets
                 || strncmp(buf, "blockhop ", 9) == 0   // blockhop add / remove / list / clear
                 || strncmp(buf, "snr ", 4) == 0   // item 50: snr <id>
                 || strcmp(buf, "neighbors") == 0 || strcmp(buf, "neighbors summary") == 0   // item 51 (bare = summary over the channel)
                 || strcmp(buf, "neighbours") == 0 || strcmp(buf, "neighbours summary") == 0
                 || strncmp(buf, "neighbors alert", 15) == 0 || strncmp(buf, "neighbours alert", 16) == 0   // item 53
                 || strncmp(buf, "blockname ", 10) == 0   // blockname add / remove / list / clear
                 || strcmp(buf, "botchan") == 0 || strncmp(buf, "botchan ", 8) == 0   // trail bot: get / set / clear / on / off / say
                 || strcmp(buf, "testchan") == 0 || strncmp(buf, "testchan ", 9) == 0   // #test channel: get / set / clear / on / off / say
                 || strcmp(buf, "calcchan") == 0 || strncmp(buf, "calcchan ", 9) == 0   // calculator channel: get / set / clear / on / off / say
                 || strcmp(buf, "relaychan") == 0 || strncmp(buf, "relaychan ", 10) == 0   // relay channel: get / set / clear / on / off / say / relay ...
                 || strcmp(buf, "chanallow") == 0 || strncmp(buf, "chanallow ", 10) == 0   // chanallow on / off / set / clear
                 || strcmp(buf, "filterchan get") == 0 || strncmp(buf, "filterchan set ", 15) == 0   // (never 'filterchan get <slot>': it shows a key)
                 || strncmp(buf, "filterchan clear", 16) == 0
                 || strcmp(buf, "sleep cycle on") == 0 || strcmp(buf, "sleep cycle off") == 0
                 || strcmp(buf, "sleep auto on") == 0 || strcmp(buf, "sleep auto off") == 0
                 || strcmp(buf, "beacon") == 0 || strncmp(buf, "beacon ", 7) == 0   // Beacon Mode: every beacon command
                 || (named_only && !to_all);   // item 46
  return allowed;
}

static bool relayWordChar(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.'; }
static bool relayTextChar(char c) {   // arguments and target names: letters, digits, . _ -
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
}

// Commands that can never go on the relay list, whatever the repeaters would accept: they change something, or make every
// repeater transmit. ('neighbors' with an argument could become 'neighbors list'; a 'get' of a key or password is refused
// by chanCommandAllowed.)
static bool relayDenied(const char* w, bool has_arg) {
  static const char* const deny[] = {"reboot", "set", "sleep", "advert", "discover", "discover.neighbors", "botchan", "testchan", "calcchan", "relaychan",
                                     "blockhop", "blockname", "chanallow", "filterchan"};
  for (size_t i = 0; i < sizeof(deny) / sizeof(deny[0]); i++) {
    if (strcmp(w, deny[i]) == 0) return true;
  }
  if (has_arg && (strcmp(w, "neighbors") == 0 || strcmp(w, "neighbours") == 0)) return true;
  return false;
}

// copy up to cap bytes of src, never cutting a multi-byte character in half
static void relayCopyCut(char* dst, int cap, const char* src, int srclen) {
  int n = srclen < cap ? srclen : cap;
  while (n > 0 && n < srclen && (((unsigned char)src[n]) & 0xC0) == 0x80) n--;
  memcpy(dst, src, n);
  dst[n] = 0;
}

static bool relayNameEq(const char* a, int alen, const char* b) {   // case-insensitive, whole name; padding at the ends is ignored
  return pollNameEqN(a, alen, b, (int)strlen(b));   // (the same rule as the poll bot, PollBot.h: spaces inside a name still count)
}

// Strict reply checks. Every command that can be relayed has an exact check of what its answer looks like, so nothing else heard on
// the command channel (an automatic message, another command's answer, a person typing) is taken for an answer. A command with
// no check here cannot be put on the relay list. (These do not prove who sent a reply: anyone with the channel key can type one.)
static bool relayStarts(const char* b, const char* pre) { return strncmp(b, pre, strlen(pre)) == 0; }
static bool relayDigit(char c) { return c >= '0' && c <= '9'; }

// the relay line is exactly this word (any case), with no argument
static bool relayLineIs(const char* line, const char* w) {
  for (; *w; line++, w++) {
    if (lowerc((unsigned char)*line) != lowerc((unsigned char)*w)) return false;
  }
  return *line == 0;
}
static bool relayLineNeighbours(const char* line) { return relayLineIs(line, "neighbours") || relayLineIs(line, "neighbors"); }
// a reply that says "<id> not heard" to a relayed snr request ('snr ... all' does not show these, it only counts them)
static bool relaySnrNotHeard(const char* line, const char* text) {
  size_t n = strlen(text);
  return strncmp(line, "snr ", 4) == 0 && n > 10 && strcmp(text + n - 10, " not heard") == 0;
}

static bool relayClockShape(const char* b) {   // "HH:MM - D/M/YYYY UTC"
  if (!(relayDigit(b[0]) && relayDigit(b[1]) && b[2] == ':' && relayDigit(b[3]) && relayDigit(b[4]))) return false;
  if (strncmp(b + 5, " - ", 3) != 0) return false;
  const char* p = b + 8;
  int slashes = 0, digits = 0;
  while (*p && *p != ' ') {
    if (*p == '/') slashes++;
    else if (relayDigit(*p)) digits++;
    else return false;
    p++;
  }
  return slashes == 2 && digits >= 3 && strcmp(p, " UTC") == 0;
}

static bool relayShapeKnown(const char* w) {
  static const char* const known[] = {"ver", "status", "report", "battlog", "battpct", "batttrend", "templog", "clock",
                                      "stats-core", "stats-radio", "stats-packets", "get", "snr", "neighbors", "neighbours"};
  for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
    if (strcmp(w, known[i]) == 0) return true;
  }
  return false;
}

// Does `body` look exactly like the answer to command `w` (with argument `arg`, if it has one)?
static bool relayShapeOk(const char* w, const char* arg, const char* b) {
  size_t bl = strlen(b);
  if (bl == 0) return false;
  if (strcmp(w, "ver") == 0) return strstr(b, " (Build: ") != NULL && b[bl - 1] == ')';          // "<firmware> (Build: <date>)"
  if (strcmp(w, "status") == 0) return relayStarts(b, "Bat ") && strstr(b, ", up ") != NULL;       // "Bat 4.05V 80%, 21.5C, on 12%, ... up 3d"
  if (strcmp(w, "report") == 0) return relayStarts(b, "Battery ") && relayDigit(b[8]);            // "Battery 80%, steady over 24h ..."
  if (strcmp(w, "battlog") == 0) return relayStarts(b, "V/h old>new:") || relayStarts(b, "battlog: no data");
  if (strcmp(w, "battpct") == 0) return relayStarts(b, "%/h old>new:") || relayStarts(b, "battpct: no data");
  if (strcmp(w, "batttrend") == 0)
    return relayStarts(b, "Battery steady (") || relayStarts(b, "Battery up ") || relayStarts(b, "Battery down ") || relayStarts(b, "batttrend: needs");
  if (strcmp(w, "templog") == 0) return relayStarts(b, "C/h old>new:") || relayStarts(b, "templog: no data");
  if (strcmp(w, "clock") == 0) return relayClockShape(b);
  if (strcmp(w, "stats-core") == 0) return relayStarts(b, "{\"battery_mv\":");
  if (strcmp(w, "stats-radio") == 0) return relayStarts(b, "{\"noise_floor\":");
  if (strcmp(w, "stats-packets") == 0) return relayStarts(b, "{\"recv\":");
  if (strcmp(w, "get") == 0) return relayStarts(b, "> ");                                          // every successful 'get' answer
  if (strcmp(w, "neighbors") == 0 || strcmp(w, "neighbours") == 0) return relayStarts(b, "Neighbours ") && relayDigit(b[11]);
  if (strcmp(w, "snr") == 0) {   // "<id> SNR +8.25dB | Last heard 5m ago" or "<id> not heard": it must repeat the id that was asked
    size_t al = strlen(arg);
    if (al == 0 || bl < al) return false;
    for (size_t i = 0; i < al; i++) {
      if (lowerc(b[i]) != lowerc(arg[i])) return false;
    }
    return relayStarts(b + al, " SNR ") || strcmp(b + al, " not heard") == 0;
  }
  return false;
}

int MyMesh::relayFind(const char* word) const {
  for (int i = 0; i < relay_n; i++) {
    if (strcmp(relay_cmds[i].word, word) == 0) return i;
  }
  return -1;
}

bool MyMesh::relayCdBlocked(const RelayCd* t, uint16_t id) const {
  for (int i = 0; i < BOT_RELAY_CD_MAX; i++) {
    if (t[i].id == id && !millisHasNowPassed(t[i].ready_at)) return true;
  }
  return false;
}

void MyMesh::relayCdSet(RelayCd* t, uint16_t id, uint32_t ms) {
  int pick = -1;
  for (int i = 0; i < BOT_RELAY_CD_MAX; i++) {
    if (t[i].id == id) { pick = i; break; }
  }
  if (pick < 0) {
    for (int i = 0; i < BOT_RELAY_CD_MAX; i++) {   // a free or expired entry
      if (t[i].id == 0 || millisHasNowPassed(t[i].ready_at)) { pick = i; break; }
    }
  }
  if (pick < 0) {   // all in use: replace the one that ends first
    pick = 0;
    for (int i = 1; i < BOT_RELAY_CD_MAX; i++) {
      if ((long)(t[i].ready_at - t[pick].ready_at) < 0) pick = i;
    }
  }
  t[pick].id = id;
  t[pick].ready_at = futureMillis(ms);
}

// "!ver all", "!ver Tuna", "!snr 2F1E all" heard on the bot channel or a test channel (req = the text after the '!').
// Returns false when the first word is not on the relay list (the normal bot handles the message). Returns true when it is:
// then every refusal is silent (busy, cooldown, clock not set, bad characters, a target the command is not set up for ...).
bool MyMesh::relayRequest(const char* req, uint16_t who, uint8_t ch) {
  if (relay_n == 0) return false;
  while (*req == ' ') req++;
  char word[BOT_RELAY_WORD_MAX + 1];
  int wl = 0;
  while (req[wl] && req[wl] != ' ') {
    if (wl >= BOT_RELAY_WORD_MAX) return false;
    word[wl] = (char)lowerc(req[wl]);
    wl++;
  }
  word[wl] = 0;
  int idx = relayFind(word);
  if (idx < 0) return false;
  const RelayCmd rc = relay_cmds[idx];
  const char* p = req + wl;
  while (*p == ' ') p++;

  if (relay_active) return true;                                              // one relay at a time
  if (getRTCClock()->getCurrentTime() < CLOCK_VALID_AFTER) return true;       // a wrong clock here would be copied by the repeaters
  if (!clockCmdOk()) return true;   // the clock must have been checked recently (by one of your messages) and be past the last command's stamp
  if (!chan_key_set || chan_q_n >= CHAN_Q_MAX - 1 || bot_ans_n >= BOT_ANS_MAX) return true;   // (room for the command and a possible report)

  char arg[BOT_RELAY_ARG_MAX + 1];
  arg[0] = 0;
  if (rc.has_arg) {
    int al = 0;
    while (p[al] && p[al] != ' ') {
      if (al >= BOT_RELAY_ARG_MAX || !relayTextChar(p[al])) return true;
      arg[al] = p[al];
      al++;
    }
    if (al == 0) return true;
    arg[al] = 0;
    p += al;
    while (*p == ' ') p++;
  }
  char target[BOT_RELAY_ARG_MAX + 1];
  int tl = (int)strlen(p);
  while (tl > 0 && p[tl - 1] == ' ') tl--;
  if (tl == 0 || tl > BOT_RELAY_ARG_MAX) return true;
  for (int i = 0; i < tl; i++) {
    if (!relayTextChar(p[i]) && p[i] != ' ') return true;
    target[i] = p[i];
  }
  target[tl] = 0;
  bool is_all = tl == 3 && lowerc(target[0]) == 'a' && lowerc(target[1]) == 'l' && lowerc(target[2]) == 'l';
  if (!(rc.targets & (is_all ? 1 : 2))) return true;

  char line[BOT_RELAY_WORD_MAX + BOT_RELAY_ARG_MAX + 2];
  if (rc.has_arg) snprintf(line, sizeof(line), "%s %s", word, arg);
  else snprintf(line, sizeof(line), "%s", word);
  if (relayDenied(word, rc.has_arg != 0)) return true;
  if (!chanCommandAllowed(line, is_all)) return true;   // double check: the repeaters must accept exactly this

  char key[BOT_RELAY_WORD_MAX + 2 * BOT_RELAY_ARG_MAX + 4];   // cooldown per command + argument + target
  int kl = snprintf(key, sizeof(key), "%s|%s", line, target);
  for (int i = 0; i < kl; i++) key[i] = (char)lowerc(key[i]);
  uint16_t ck = chatHash(key, kl);
  if (ck == 0) ck = 1;
  if (who == 0) who = 1;
  RelayCd* who_cd = is_all ? relay_user_cd : relay_named_cd;   // 'all' and named requests each have their own timer
  if (relayCdBlocked(who_cd, who) || relayCdBlocked(relay_cmd_cd, ck)) return true;

  bool is_self = !is_all && relayNameEq(target, (int)strlen(target), _prefs.node_name);
  // a key typed as the target of 'snr' or 'neighbours' that starts a selected (polled) repeater's key: answered from the stored poll
  // data at once, nothing is sent (no repeater answers to a key)
  bool key_polled = !is_all && !is_self && (strncmp(line, "snr ", 4) == 0 || relayLineNeighbours(line)) && pollKeyTarget(target) > 0;
  char lr[192];
  lr[0] = 0;
  if (is_all || is_self) {   // this repeater answers for itself: it cannot hear its own post
    char lc[BOT_RELAY_WORD_MAX + BOT_RELAY_ARG_MAX + 2];
    strcpy(lc, line);
    from_channel = true;
    cmd_hops = -1;
    handleCommand(0, lc, lr);
    from_channel = false;
    list_pages_pending = 0;
    list_pages_kind = 0;
    // The local answer is also the test of the request: if it is not what this command should answer (a bad snr id, an
    // unknown 'get' name ...) nobody would answer correctly, so nothing is sent. ('report' answers by posting, lr stays empty.)
    if (lr[0] != 0 && !relayShapeOk(word, arg, lr)) return true;
  }
  relayCdSet(who_cd, who, is_all ? BOT_RELAY_USER_CD_MS : BOT_RELAY_NAMED_CD_MS);
  relayCdSet(relay_cmd_cd, ck, BOT_RELAY_CMD_CD_MS);

  relay_count = 0;
  relay_over = 0;
  relay_nh = 0;
  relay_unsent = false;
  relay_conflict = false;
  relay_all = is_all;
  relay_ch = ch;
  strcpy(relay_line, line);
  strcpy(relay_target, target);
  if (lr[0] != 0) {
    if (is_all && relaySnrNotHeard(line, lr)) {   // this repeater's own "not heard" is only counted for 'all'
      relay_nh = 1;
    } else {
      RelayEntry& e = relay_ent[relay_count++];
      relayCopyCut(e.name, BOT_RELAY_NAME_MAX, _prefs.node_name, (int)strlen(_prefs.node_name));
      relayCopyCut(e.text, BOT_RELAY_TEXT_MAX, lr, (int)strlen(lr));
    }
  }
  relay_active = true;
  if (is_self || key_polled) {   // nothing to ask: the answer goes out as soon as the queue has room
    relay_phase = 2;
    relay_deadline = futureMillis(60000);
    return true;
  }

  // acknowledgement on the channel the request came from: 1 to 3 s from now (one bot, so nothing to spread out)
  if (is_all) snprintf(bot_q[bot_q_n], BOT_MSG_MAX + 1, "Asking all repeaters (%s), ~%d s...", line, (int)(BOT_RELAY_ALL_MS / 1000));
  else snprintf(bot_q[bot_q_n], BOT_MSG_MAX + 1, "Asking %s (%s), ~%d s...", target, line, (int)(BOT_RELAY_NAMED_MS / 1000));
  bool was_empty = bot_q_n == 0;
  bool gap_over = millisHasNowPassed(bot_next_send_at);
  botCommit(ch, who, 1, false);
  if (was_empty && gap_over) bot_next_send_at = futureMillis(getRNG()->nextInt(1000, 3001));

  relay_phase = 0;   // the collection window starts when the command is really on the air (relayPosted)
  relay_deadline = futureMillis(BOT_RELAY_POST_MS);
  char cmd[CHAN_MSG_MAX + 1];
  snprintf(cmd, sizeof(cmd), "<%s %s>", line, target);
  cbCommand(&cmd[1], cmdbotNow());   // a relayed "get tx ..." opens the TX power window too (the bot cannot hear its own post)
  chanEnqueueSoon(cmd, true);
  return true;
}

// called by chanService() the moment the relay command has been posted on the command channel
void MyMesh::relayPosted() {
  if (!relay_active || relay_phase != 0) return;
  relay_phase = 1;
  relay_deadline = futureMillis(relay_all ? BOT_RELAY_ALL_MS : BOT_RELAY_NAMED_MS);
  // 'get' answers do not say which setting they are for: a different 'get' sent by someone else shortly before ours could still be
  // being answered (the repeaters spread their answers over up to a minute)
  if (relay_foreign_get && relayStarts(relay_line, "get ") && !millisHasNowPassed(relay_foreign_get_at)) relay_conflict = true;
  // the repeaters ignore a command that is not newer than the last one they ran; the echo of our own post must not run here either
  if (last_post_ts > last_cmd_ts) last_cmd_ts = last_post_ts;
}

// a message heard on the command channel: "<repeater name>: <reply>" while a relay collects
void MyMesh::relayCollect(const char* text) {
  const char* body = strstr(text, ": ");
  if (body == NULL) return;
  int nlen = (int)(body - text);
  body += 2;
  while (*body == ' ') body++;
  if (nlen <= 0 || *body == 0) return;
  if (*body == '<') {   // somebody's command (not an answer). A different 'get' than ours makes 'get' answers ambiguous: note it.
    if (relayStarts(body, "<get ")) {
      relay_foreign_get = true;
      relay_foreign_get_at = futureMillis(70000);   // its answers can still be arriving for about a minute
      if (relay_active && relay_phase < 2 && relayStarts(relay_line, "get ")) {
        char ours[BOT_RELAY_WORD_MAX + 2 * BOT_RELAY_ARG_MAX + 6];
        int ol = snprintf(ours, sizeof(ours), "<%s %s>", relay_line, relay_target);
        bool same = (int)strlen(body) == ol;
        for (int i = 0; same && i < ol; i++) same = lowerc(body[i]) == lowerc(ours[i]);
        if (!same) relay_conflict = true;
      }
    }
    return;
  }
  if (!relay_active || relay_phase != 1) return;
  char word[BOT_RELAY_WORD_MAX + 1];
  int wl = 0;
  while (relay_line[wl] && relay_line[wl] != ' ' && wl < BOT_RELAY_WORD_MAX) { word[wl] = relay_line[wl]; wl++; }
  word[wl] = 0;
  const char* arg = relay_line[wl] == ' ' ? &relay_line[wl + 1] : "";
  if (!relay_all && !relayNameEq(text, nlen, relay_target)) return;   // a named relay only wants that repeater
  if (!relayShapeOk(word, arg, body)) return;
  for (int i = 0; i < relay_count; i++) {   // one answer per repeater
    if (relayNameEq(text, nlen, relay_ent[i].name)) return;
  }
  if (relay_all && relaySnrNotHeard(relay_line, body)) {   // 'all' does not show "not heard": it is only counted
    if (relay_nh < 255) relay_nh++;
    return;
  }
  if (relay_count >= BOT_RELAY_REPLIES) {
    if (relay_over < 255) relay_over++;
    return;
  }
  RelayEntry& e = relay_ent[relay_count++];
  relayCopyCut(e.name, BOT_RELAY_NAME_MAX, text, nlen);
  relayCopyCut(e.text, BOT_RELAY_TEXT_MAX, body, (int)strlen(body));
  if (!relay_all) {   // the one repeater asked has answered: no need to wait for the rest of the window
    relay_phase = 2;
    relay_deadline = futureMillis(60000);
  }
}

void MyMesh::relayService() {
  if (!relay_active) return;
  if (relay_phase < 2) {
    if (!millisHasNowPassed(relay_deadline)) return;
    if (relay_phase == 0) relay_unsent = true;   // the command never got out
    relay_phase = 2;
    relay_deadline = futureMillis(60000);
  }
  bool ch_ok = relay_ch == BOT_CH_RELAY ? (relay_key_set && relay_on)
                                        : relay_ch == BOT_CH_BOT ? (bot_key_set && bot_on)
                                      : (test_on && (int)relay_ch - BOT_CH_TEST < TEST_CH_MAX && test_slot_set[(int)relay_ch - BOT_CH_TEST]);
  if (!ch_ok) {   // the channel was switched off while we waited
    relay_active = false;
    return;
  }
  if (bot_ans_n >= BOT_ANS_MAX) {   // queue full: try again shortly, give up after a minute
    if (millisHasNowPassed(relay_deadline)) relay_active = false;
    return;
  }
  relayDeliver();
  relay_active = false;
}

// Write the results into the bot queue: "<repeater>: <reply>" entries joined with " | ", as many to a message as fit, at most
// BOT_Q_MAX messages, then "(N replied)" for a relay to 'all'. A named repeater that did not answer gives "<name>: no reply".
// The real answers and the selected (polled) repeaters' stored answers are shown as ONE list, taken in turn (one real, one
// polled, ...) up to BOT_RELAY_REPLIES entries, so both kinds are always in it. A polled answer looks exactly like a real one.
// 'neighbours ... all' shows only the count of each repeater ("Tuna 12, Hill 7"); 'snr ... all' does not show "not heard".
void MyMesh::relayDeliver() {
  int prefix = (int)strlen(_prefs.node_name) + 2;
  if (prefix > 39) prefix = 39;
  const int budget = BOT_MSG_MAX - prefix;
  char (*out)[BOT_MSG_MAX + 1] = bot_q + bot_q_n;   // there is always room for BOT_Q_MAX messages while fewer than BOT_ANS_MAX answers wait
  int n = 0, len = 0, shown = 0;
  int pe_elig = 0, pe_nh = 0;   // polled answers that can be shown / polled "not heard" answers that are only counted
  if (!relay_unsent && !relay_conflict) pollRelayScan(-1, NULL, &pe_elig, &pe_nh);
  const int avail = (int)relay_count + (int)relay_over + pe_elig;      // answers that could be shown
  const int total = avail + (int)relay_nh + pe_nh;                      // everybody that replied
  const bool count_only = relay_all && relayLineNeighbours(relay_line);
  const char* sep = count_only ? ", " : " | ";
  const int sepl = (int)strlen(sep);
  if (relay_unsent) {
    snprintf(out[0], BOT_MSG_MAX + 1, "%s %s: not sent", relay_line, relay_target);
    n = 1;
  } else if (relay_conflict) {   // another 'get' was on the channel at the same time: the answers cannot be told apart
    snprintf(out[0], BOT_MSG_MAX + 1, "%s %s: another get was sent at the same time, try again", relay_line, relay_target);
    n = 1;
  } else if (relay_count + pe_elig == 0) {
    if (relay_nh + pe_nh > 0) {   // everybody who answered said "not heard"
      char idu[8];
      int k = 0;
      for (const char* q = relay_line + 4; *q && k < 6; q++) idu[k++] = (char)((*q >= 'a' && *q <= 'f') ? *q - 32 : *q);
      idu[k] = 0;
      snprintf(out[0], BOT_MSG_MAX + 1, "%s: not heard (%d replied)", idu, total);
    } else {
      snprintf(out[0], BOT_MSG_MAX + 1, "%s: no reply", relay_target);
    }
    n = 1;
  } else {
    int ri = 0, pi = 0, k = 0;
    bool full = false;
    while (!full && shown < BOT_RELAY_REPLIES && (ri < relay_count || pi < pe_elig)) {
      RelayEntry pe;
      const RelayEntry* en;
      bool want_real = ri < relay_count && ((k & 1) == 0 || pi >= pe_elig);
      if (want_real) {
        en = &relay_ent[ri++];
      } else {
        pollRelayScan(pi++, &pe, &pe_elig, &pe_nh);
        en = &pe;
      }
      k++;
      char item[BOT_RELAY_NAME_MAX + BOT_RELAY_TEXT_MAX + 4];
      int il;
      if (count_only) {   // "Tuna 12": the number after "Neighbours "
        il = snprintf(item, sizeof(item), "%s %d", en->name, atoi(en->text + 11));
      } else {
        il = snprintf(item, sizeof(item), "%s: %s", en->name, en->text);
      }
      if (il >= (int)sizeof(item)) il = (int)sizeof(item) - 1;
      if (il > budget) {
        il = budget;
        while (il > 0 && (((unsigned char)item[il]) & 0xC0) == 0x80) il--;
        item[il] = 0;
      }
      if (n > 0 && len + sepl + il <= budget) {
        memcpy(&out[n - 1][len], sep, sepl);
        memcpy(&out[n - 1][len + sepl], item, il + 1);
        len += sepl + il;
        shown++;
        continue;
      }
      if (n == BOT_Q_MAX) {   // no more messages: the rest is counted, not shown
        full = true;
        break;
      }
      memcpy(out[n], item, il + 1);
      len = il;
      n++;
      shown++;
    }
    if (relay_all) {
      char sm[40];
      int not_shown = avail - shown;
      int sl = not_shown > 0 ? snprintf(sm, sizeof(sm), "(%d replied, %d not shown)", total, not_shown)
                             : snprintf(sm, sizeof(sm), "(%d replied)", total);
      if (len + 1 + sl <= budget) {
        out[n - 1][len] = ' ';
        memcpy(&out[n - 1][len + 1], sm, sl + 1);
      } else if (n < BOT_Q_MAX) {
        memcpy(out[n], sm, sl + 1);
        n++;
      } else {   // last message is full: make room for the count
        int keep = budget - 1 - sl;
        if (keep > len) keep = len;
        while (keep > 0 && (((unsigned char)out[n - 1][keep]) & 0xC0) == 0x80) keep--;
        out[n - 1][keep] = ' ';
        memcpy(&out[n - 1][keep + 1], sm, sl + 1);
      }
    }
  }
  botCommit(relay_ch, 0, n, false);
  relay_replies++;
}

// 'relaychan relay': [list] | add <command> [arg] <all|named|both> | remove <command> | clear
//   add ver both          the command takes no argument; "!ver all" and "!ver Tuna" both work
//   add snr arg all       the command takes exactly one argument; "!snr 2F1E all"
void MyMesh::relayCommand(const char* sub, char* reply) {
  if (*sub == 0 || strcmp(sub, "list") == 0) {
    if (relay_n == 0) {
      strcpy(reply, "relay: no commands (relaychan relay add <cmd> [arg] <all|named|both>)");
      return;
    }
    int w = snprintf(reply, 24, "relay %d:", (int)relay_n);
    for (int i = 0; i < relay_n; i++) {
      char it[48];
      int il = snprintf(it, sizeof(it), " %s%s %s%s", relay_cmds[i].word, relay_cmds[i].has_arg ? "+arg" : "",
                        relay_cmds[i].targets == 1 ? "all" : (relay_cmds[i].targets == 2 ? "named" : "both"), i < relay_n - 1 ? "," : "");
      if (w + il > 120) {
        strcpy(&reply[w], " ...");
        break;
      }
      memcpy(&reply[w], it, il + 1);
      w += il;
    }
    return;
  }
  if (strcmp(sub, "clear") == 0) {
    relay_n = 0;
    relay_active = false;
    memset(relay_cmds, 0, sizeof(relay_cmds));
    strcpy(reply, "OK - relay list cleared");
    return;
  }
  if (memcmp(sub, "remove ", 7) == 0) {
    const char* a = sub + 7;
    while (*a == ' ') a++;
    char word[BOT_RELAY_WORD_MAX + 1];
    int wl = 0;
    while (a[wl] && a[wl] != ' ' && wl < BOT_RELAY_WORD_MAX) { word[wl] = (char)lowerc(a[wl]); wl++; }
    word[wl] = 0;
    int idx = relayFind(word);
    if (idx < 0) {
      strcpy(reply, "Err - not in the relay list");
      return;
    }
    for (int i = idx; i < relay_n - 1; i++) relay_cmds[i] = relay_cmds[i + 1];
    relay_n--;
    memset(&relay_cmds[relay_n], 0, sizeof(relay_cmds[relay_n]));
    snprintf(reply, 60, "OK - relay %s removed", word);
    return;
  }
  if (memcmp(sub, "add ", 4) == 0) {
    const char* a = sub + 4;
    char tok[3][BOT_RELAY_WORD_MAX + 1];
    int nt = 0;
    while (*a) {
      while (*a == ' ') a++;
      if (*a == 0) break;
      if (nt >= 3) { nt = 4; break; }
      int tl = 0;
      while (a[tl] && a[tl] != ' ') {
        if (tl >= BOT_RELAY_WORD_MAX) { nt = 4; break; }
        tok[nt][tl] = (char)lowerc(a[tl]);
        tl++;
      }
      if (nt == 4) break;
      tok[nt][tl] = 0;
      a += tl;
      nt++;
    }
    bool has_arg = nt == 3;
    const char* mode = nt >= 2 && nt <= 3 ? tok[nt - 1] : "";
    uint8_t targets = strcmp(mode, "all") == 0 ? 1 : (strcmp(mode, "named") == 0 ? 2 : (strcmp(mode, "both") == 0 ? 3 : 0));
    if (nt < 2 || nt > 3 || targets == 0 || (has_arg && strcmp(tok[1], "arg") != 0)) {
      strcpy(reply, "Err - relaychan relay add <command> [arg] <all|named|both>");
      return;
    }
    const char* word = tok[0];
    for (const char* c = word; *c; c++) {
      if (!relayWordChar(*c)) {
        strcpy(reply, "Err - the command is one word (letters, digits, - and .)");
        return;
      }
    }
    if (relayDenied(word, has_arg)) {
      snprintf(reply, 60, "Err - %s cannot be relayed", word);
      return;
    }
    if (!relayShapeKnown(word)) {   // every relayed command needs an exact reply check
      snprintf(reply, 70, "Err - no reply check exists for %s, it cannot be relayed", word);
      return;
    }
    char test[BOT_RELAY_WORD_MAX + 4];
    if (has_arg) snprintf(test, sizeof(test), "%s x", word);   // the repeaters must accept it, for every target chosen
    else snprintf(test, sizeof(test), "%s", word);
    if (((targets & 1) && !chanCommandAllowed(test, true)) || ((targets & 2) && !chanCommandAllowed(test, false))) {
      strcpy(reply, "Err - the repeaters do not accept that over the channel (check the argument and all/named)");
      return;
    }
    int idx = relayFind(word);
    if (idx < 0) {
      if (relay_n >= BOT_RELAY_CMD_MAX) {
        snprintf(reply, 60, "Err - relay list full (%d)", BOT_RELAY_CMD_MAX);
        return;
      }
      idx = relay_n++;
    }
    strcpy(relay_cmds[idx].word, word);
    relay_cmds[idx].has_arg = has_arg ? 1 : 0;
    relay_cmds[idx].targets = targets;
    snprintf(reply, 80, "OK - relay %s%s %s", word, has_arg ? " +arg" : "", mode);
    return;
  }
  strcpy(reply, "Err - relaychan relay [list]|add <cmd> [arg] <all|named|both>|remove <cmd>|clear");
}
// RELAY-END

// ---------------------- poll bot (PollBot.h) ----------------------
// The trail bot logs in to repeaters that YOU select, as a GUEST (blank guest password), and asks for their whole neighbour
// list: how loud each of them hears its neighbours, and when. It only does this when this node has a bot channel key set
// (pollEnabled()) and the command channel key is set (the results are posted there). Everything is kept in RAM, separate
// from the command channel ledger (CmdBot.h): the ledger's answers are never changed by it. A repeater that is in the ledger
// is not polled: "!poll add" refuses it, and a selected repeater that shows up in the ledger is forgotten (pollForgetLedger),
// both announced on the command channel. Matching is by name, ignoring case. Nothing is selected automatically.
//
// Select with !poll add name|key (up to 50; the list of selected KEYS is saved to flash, and nothing else is). Polling is done
// in a nightly window, 23:00 to 03:00 Brisbane time: half of the selected repeaters one night, the other half the next night
// (by the first bit of the key), each with its own time spread evenly over the window in a random order. Adverts no longer start
// polls (they only keep names and routes up to date). One poll at a time, at least 60 s between polls. If the radio sleeps during
// the window, the polls that were missed are made back to back after it wakes, until 03:00. Each poll fetches up to 52 neighbours
// in 4 requests of 13. Four tries (POLL_TRIES): along the route learned from its advert (or flooded if there is none), then flooded
// three times. A page that does not come is asked for once more (flooded), then the poll ends with what it has. Each good poll
// posts "<name>: Neighbours 12, best ..." on the command channel. A failed scheduled poll is NOT posted at once: one summary
// "Poll failed 4: A, B, C, D" is posted when the window closes (nothing if none failed). A poll asked for with a command
// (!poll add, !poll name) can be made at any time and its failure IS posted at once: "<name>: poll failed, no reply".
// Commands (command channel, typed with a "!" and no brackets): !poll add name|key, !poll name|key, !poll remove name,
// !poll snr <id> all|name, !poll neighbours all|name|key, !poll repeaters all|name, !poll stale, !poll auto on|off (pauses or resumes
// the nightly window). Only a trail bot with polling on answers these.
// (The old <poll ...> form is gone.) "!poll snr <id> all" lists only the repeaters that heard the id; "not heard" is only shown
// when one repeater is named. A selected repeater that has never been heard is shown by the first 6 hex characters of its key
// (8 if that would clash) until its advert is heard; then its real name replaces it.

static void pollSetRoute(PollRep* r, uint8_t out_len, const uint8_t* path) {
  if (out_len == POLL_OUT_UNKNOWN) {
    r->out_len = POLL_OUT_UNKNOWN;
    return;
  }
  size_t bytes = (size_t)(out_len & 63) * (size_t)((out_len >> 6) + 1);
  if (bytes > POLL_PATH_MAX) {
    r->out_len = POLL_OUT_UNKNOWN;
    return;
  }
  r->out_len = out_len;
  if (bytes) memcpy(r->out_path, path, bytes);
}

// selected repeaters that match a name, the start of a key (4 or more hex characters) or a full 64 character key.
// Returns how many match; *first = the slot of the first.
static int pollMatchReps(const PollRep* reps, const char* arg, int* first) {
  uint8_t hx[32];
  size_t al = strlen(arg);
  int hn = (al >= 4 && al <= 64) ? pollParseHex(arg, hx, 32) : 0;
  int n = 0;
  for (int i = 0; i < POLL_MAX_REPS; i++) {
    if (!reps[i].used) continue;
    if (pollNameEq(reps[i].name, arg) || (hn > 0 && memcmp(reps[i].pub, hx, hn) == 0)) {
      if (n == 0) *first = i;
      n++;
    }
  }
  return n;
}

// the same for repeaters whose advert was heard
static int pollMatchSeen(const PollSeen* seen, const char* arg, int* first) {
  uint8_t hx[32];
  size_t al = strlen(arg);
  int hn = (al >= 4 && al <= 64) ? pollParseHex(arg, hx, 32) : 0;
  int n = 0;
  for (int i = 0; i < POLL_SEEN_MAX; i++) {
    if (!seen[i].used) continue;
    if (pollNameEq(seen[i].name, arg) || (hn > 0 && memcmp(seen[i].pub, hx, hn) == 0)) {
      if (n == 0) *first = i;
      n++;
    }
  }
  return n;
}

bool MyMesh::pollInitSeen() {
  if (poll_seen != NULL) return true;
  poll_seen = new (std::nothrow) PollSeen[POLL_SEEN_MAX];
  if (poll_seen == NULL) return false;   // no memory: the poll bot stays off
  memset(poll_seen, 0, sizeof(PollSeen) * POLL_SEEN_MAX);
  return true;
}

bool MyMesh::pollInitReps() {
  if (poll_reps != NULL) return true;
  poll_reps = (PollRep*)psBuf(sizeof(PollRep) * POLL_MAX_REPS);   // PSRAM (internal RAM if there is none)
  if (poll_reps == NULL) return false;
  memset(poll_reps, 0, sizeof(PollRep) * POLL_MAX_REPS);
  poll_cur = -1;
  return true;
}

// the radio is going to sleep (or the channel key went): nothing is being polled, nothing waits. No failure is posted.
void MyMesh::pollAbort() {
  if (poll_reps == NULL) return;
  for (int i = 0; i < POLL_MAX_REPS; i++) {
    poll_reps[i].state = PS_IDLE;
    poll_reps[i].pend = 0;
    poll_reps[i].manual = 0;
  }
  poll_cur = -1;
  memset(rj_q, 0, sizeof(rj_q));   // waiting remote jobs are dropped with the radio asleep (sleep and wake schedules stay)
  rj_cur.used = 0;
  poll_ask_slot = -1;
}

// an advert was heard: remember the repeater (so 'poll add <name>' can find it) and, if it is selected, update its name and route
void MyMesh::pollAdvertSeen(const mesh::Packet* packet, const mesh::Identity& id, const uint8_t* app_data, size_t app_len) {
  if (!pollEnabled() || sleeping) return;
  if (isShare(packet)) return;
  AdvertDataParser parser(app_data, (uint8_t)app_len);
  if (!parser.isValid() || parser.getType() != ADV_TYPE_REPEATER || !parser.hasName()) return;
  if (id.matches(self_id)) return;
  if (!pollInitSeen()) return;

  uint8_t hops = packet->getPathHashCount();
  uint8_t rev[POLL_PATH_MAX];
  uint8_t out_len = pollReversePath(packet->path, packet->path_len, rev, sizeof(rev));   // the route back to the advertiser
  pollSeenPut(poll_seen, POLL_SEEN_MAX, id.pub_key, parser.getName(), hops, out_len, rev, millis() / 1000);

  if (poll_reps == NULL) return;   // nothing selected yet
  int slot = pollFindRep(poll_reps, POLL_MAX_REPS, id.pub_key);
  if (slot < 0) return;            // not a selected repeater
  PollRep* r = &poll_reps[slot];
  uint32_t rtc = getRTCClock()->getCurrentTime();
  char adv_name[POLL_NAME_MAX + 1];
  strncpy(adv_name, parser.getName(), POLL_NAME_MAX);
  adv_name[POLL_NAME_MAX] = 0;
  pollTrimName(adv_name);   // an advert name may carry padding: the stored name does not
  if (adv_name[0]) memcpy(r->name, adv_name, sizeof(adv_name));   // (a name of nothing but spaces changes nothing)
  r->hops = hops;
  if (rtc >= CLOCK_VALID_AFTER) r->last_adv = rtc;
  if (r->state == PS_IDLE) pollSetRoute(r, out_len, rev);
  // (an advert no longer starts a poll: the nightly window does, see pollScheduled)
}

// poll this repeater now (a command asked for it): it starts within a second, whatever the timers say.
// False if it is already being polled or is waiting to be.
bool MyMesh::pollQueueNow(int slot) {
  PollRep* r = &poll_reps[slot];
  if (r->state != PS_IDLE || r->pend) return false;
  r->pend = 2;
  r->manual = 1;
  r->due_ms = futureMillis(1000);
  return true;
}

void MyMesh::pollSendPacket(PollRep* r, mesh::Packet* pkt, bool direct) {
  r->deadline_ms = futureMillis(direct ? POLL_TO_DIRECT_MS : POLL_TO_FLOOD_MS);
  if (pkt == NULL) return;   // packet pool empty: the wait runs out and the next try follows
  if (direct) sendDirect(pkt, r->out_path, r->out_len, 0);
  else sendFloodScoped(default_scope, pkt, 0, _prefs.path_hash_mode + 1);
}

// login: with the stored password (admin only), or with a blank one (a repeater whose guest password is empty lets us in as a guest)
// (the first try goes along the known route, if there is one; the later tries, up to POLL_TRIES in all, are flooded)
void MyMesh::pollSendLogin(PollRep* r) {
  uint8_t temp[4 + POLL_PW_MAX + 2];
  uint32_t ts = getRTCClock()->getCurrentTimeUnique();
  memcpy(temp, &ts, 4);
  int tl = 4;
  if (r->has_pw) {   // the stored password: the repeater lets us in as admin, or not at all (never a guest fallback)
    int pl = (int)strlen(r->pw);
    memcpy(&temp[4], r->pw, (size_t)pl);
    tl = 4 + pl;
  }
  mesh::Identity dest(r->pub);
  mesh::Packet* pkt = createAnonDatagram(PAYLOAD_TYPE_ANON_REQ, self_id, dest, r->secret, temp, tl);
  r->state = PS_WAIT_LOGIN;
  pollSendPacket(r, pkt, r->attempt == 0 && r->out_len != POLL_OUT_UNKNOWN);
}

// neighbours request: newest first, POLL_PAGE_COUNT entries from page * POLL_PAGE_COUNT, POLL_KEY_LEN bytes of each key
void MyMesh::pollSendReq(PollRep* r) {
  uint8_t temp[15];
  uint32_t ts = getRTCClock()->getCurrentTimeUnique();
  memcpy(temp, &ts, 4);
  temp[4] = REQ_TYPE_GET_NEIGHBOURS;
  temp[5] = 0;                          // request version
  temp[6] = POLL_PAGE_COUNT;
  uint16_t off = (uint16_t)(r->page * POLL_PAGE_COUNT);
  memcpy(&temp[7], &off, 2);
  temp[9] = 0;                          // 0 = newest to oldest
  temp[10] = POLL_KEY_LEN;
  getRNG()->random(&temp[11], 4);       // makes every request packet different
  mesh::Identity dest(r->pub);
  mesh::Packet* pkt = createDatagram(PAYLOAD_TYPE_REQ, dest, r->secret, temp, sizeof(temp));
  r->req_ts = ts;
  r->state = PS_WAIT_REQ;
  // along the route on the first try; flooded on the later tries and once a page had to be asked for again
  pollSendPacket(r, pkt, r->attempt == 0 && r->out_len != POLL_OUT_UNKNOWN && !r->pretry);
}

void MyMesh::pollFinish(PollRep* r, bool ok) {
  r->state = PS_IDLE;
  r->pend = 0;
  bool manual = r->manual != 0;   // asked for by a command (a failure is posted at once)
  r->manual = 0;
  if (poll_cur >= 0 && &poll_reps[poll_cur] == r) poll_cur = -1;
  poll_gap_on = true;   // the next scheduled poll waits POLL_GAP_MS
  poll_gap_until = futureMillis(POLL_GAP_MS);
  {   // tonight's poll is done (good or failed) whether it was scheduled or asked for during the window
    uint32_t nid, el;
    if (pollNightInfo(getRTCClock()->getCurrentTime(), CLOCK_VALID_AFTER, BRISBANE_UTC_OFFSET_SECS, &nid, &el)) {
      r->night_done = nid + 1;
      if (!ok && !manual) r->night_fail = nid + 1;
    }
  }
  char msg[CHAN_MSG_MAX + 1];
  if (ok) {
    bool complete = pollEndPoll(r);   // whole list fetched: neighbours that are gone are dropped
    r->ok = 1;
    r->last_ok = getRTCClock()->getCurrentTime();
    int prefix = (int)strlen(_prefs.node_name) + 2;
    if (prefix > 39) prefix = 39;
    int limit = CHAN_MSG_MAX - prefix - (int)strlen(r->name) - 2;
    char sum[CHAN_MSG_MAX];
    pollSummaryText(r, sum, sizeof(sum), limit);
    if (!complete && (int)strlen(sum) + 10 <= limit) strcat(sum, " (partial)");
    snprintf(msg, sizeof(msg), "%s: %s", r->name, sum);   // like 'neighbors summary', with the repeater's name in front
    if (poll_ask_slot == (int)(r - poll_reps)) {   // a sentence asked for it: what was asked, and the person's retry state is clear
      if (poll_ask_topic == CT_SNR && poll_ask_idlen > 0) {
        char txt[100];
        pollSnrText(r, poll_ask_id, poll_ask_idlen, getRTCClock()->getCurrentTime(), CLOCK_VALID_AFTER, txt, sizeof(txt));
        snprintf(msg, sizeof(msg), "%s: %s", r->name, txt);
      }
      cvDone(poll_ask_who, cmdbotNow());
      poll_ask_slot = -1;
    }
  } else {
    r->session = 0;
    bool asked = poll_ask_slot == (int)(r - poll_reps);
    if (!manual) return;   // a scheduled poll that failed is part of the summary posted when the window closes
    if (asked) {   // a person is waiting: ask whether to try again
      const char* sl = pollRouteSleeper(r);
      snprintf(msg, sizeof(msg), "%s: no reply after %d tries%s%s. Try again?", r->name, POLL_TRIES, sl ? ", route goes through sleeping " : "", sl ? sl : "");
      cvFailed(poll_ask_who, false, cmdbotNow());
      poll_ask_slot = -1;
    } else {
      snprintf(msg, sizeof(msg), "%s: poll failed, no reply", r->name);
    }
  }
  chanEnqueueSoon(msg);
}

// how a remote job ended (rjFinish)
enum { RJ_OK = 0, RJ_NOREPLY = 1, RJ_SENT_NOREPLY = 2, RJ_NOT_ADMIN = 3, RJ_NEEDS_ADMIN = 4 };

// the decrypted answer of the repeater being polled: to the login, or to a neighbours / status / telemetry request
void MyMesh::pollOnResponse(int slot, const uint8_t* data, size_t len) {
  if (poll_reps == NULL || slot < 0 || slot >= POLL_MAX_REPS || slot != poll_cur) return;
  PollRep* r = &poll_reps[slot];
  if (r->state == PS_WAIT_LOGIN) {
    if (len < 8 || data[4] != RESP_SERVER_LOGIN_OK) return;
    r->session = 1;
    r->role = data[6] ? 2 : 1;   // the login reply says whether we are admin
    r->page = 0;
    if (r->job == PJ_POLL) {
      pollSendReq(r);
      return;
    }
    // a remote job. A stored password means admin or nothing: a guest answer is a failure, never a fallback.
    if (r->has_pw && r->role != 2) { rjFinish(r, RJ_NOT_ADMIN, NULL); return; }
    if (r->job == PJ_CLI) {
      if (r->role != 2) { rjFinish(r, RJ_NEEDS_ADMIN, NULL); return; }
      pollSendCli(r, rj_cur.cli);
    } else if (r->job == PJ_STATUS) {
      pollSendStat(r, REQ_TYPE_GET_STATUS);
    } else if (r->job == PJ_TELEM) {
      pollSendStat(r, REQ_TYPE_GET_TELEMETRY_DATA);
    }
    return;
  }
  if (r->state == PS_WAIT_STAT) {   // a guest status or telemetry answer
    uint32_t tag;
    if (len < 8) return;
    memcpy(&tag, data, 4);
    if (tag != r->req_ts) return;
    uint32_t nowb = cmdbotNow();
    if (r->job == PJ_STATUS) {
      RcStatus st;
      if (!rcParseStatus(data, len, &st)) return;
      r->facts.batt_mv = st.batt_mv; r->facts.t_batt = nowb;
      r->facts.up_s = st.up_s; r->facts.t_up = nowb;
      r->facts.noise = st.noise; r->facts.rssi = st.rssi; r->facts.snr4 = st.snr4; r->facts.t_stat = nowb;
      rjFinish(r, RJ_OK, NULL);
    } else {
      int mv, t10;
      if (!rcParseLpp(data, len, &mv, &t10)) return;
      if (mv >= 0) { r->facts.batt_mv = (uint16_t)mv; r->facts.t_batt = nowb; }
      if (t10 != -32768) { r->facts.temp10 = (int16_t)t10; r->facts.t_temp = nowb; }
      rjFinish(r, RJ_OK, NULL);
    }
    return;
  }
  if (r->state == PS_WAIT_REQ) {
    uint32_t tag;
    if (len < 8) return;
    memcpy(&tag, data, 4);
    if (tag != r->req_ts) return;   // not the answer to our request
    uint16_t total = 0;
    int got = pollParseNeighbours(r, data, len, getRTCClock()->getCurrentTime(), &total);
    if (got < 0) return;
    r->total = total;
    r->page++;
    if (got == POLL_PAGE_COUNT && r->page < POLL_MAX_PAGES && (unsigned)(r->page * POLL_PAGE_COUNT) < total) {
      pollSendReq(r);   // a full page and more to get
    } else {
      pollFinish(r, true);
    }
  }
}

void MyMesh::pollService() {
  if (poll_reps == NULL) return;
  if (!pollEnabled()) {   // the channel key or the bot key went: stop
    pollAbort();
    return;
  }
  {   // keys loaded at boot without a clock: the 14 day 'stale' count starts when the clock is first valid
    uint32_t rtc0 = getRTCClock()->getCurrentTime();
    if (rtc0 >= CLOCK_VALID_AFTER) {
      for (int i = 0; i < POLL_MAX_REPS; i++) {
        if (poll_reps[i].used && poll_reps[i].added == 0) poll_reps[i].added = rtc0;
      }
    }
  }
  wakeService(getRTCClock()->getCurrentTime());   // a repeater put to sleep whose time is up: queue its wake
  if (poll_cur >= 0) {
    PollRep* r = &poll_reps[poll_cur];
    if (r->state == PS_IDLE) {
      poll_cur = -1;
      return;
    }
    if (!millisHasNowPassed(r->deadline_ms)) return;
    if (r->state == PS_WAIT_CLI) {   // a command that was sent is never sent a second time by itself: it may have worked
      rjFinish(r, RJ_SENT_NOREPLY, NULL);
      return;
    }
    if (r->state == PS_WAIT_REQ && r->page > 0) {   // a later page did not come
      if (!r->pretry) {
        r->pretry = 1;      // ask for it once more, flooded
        pollSendReq(r);
      } else {
        pollFinish(r, true);   // keep what arrived
      }
      return;
    }
    r->session = 0;
    if (r->attempt + 1 < POLL_TRIES) {
      r->attempt++;
      pollSendLogin(r);   // the next try: flooded
    } else if (r->job != PJ_POLL) {
      rjFinish(r, RJ_NOREPLY, NULL);
    } else {
      pollFinish(r, false);
    }
    return;
  }
  if (chan_q_n >= CHAN_Q_MAX - 1) return;   // the result must have room on the channel queue
  if (poll_gap_on && millisHasNowPassed(poll_gap_until)) poll_gap_on = false;
  int pick = -1;
  for (int i = 0; i < POLL_MAX_REPS; i++) {   // polls asked for by a command first: they do not wait for the gap
    const PollRep& c = poll_reps[i];
    if (!c.used || !c.pend || !millisHasNowPassed(c.due_ms)) continue;
    if (pick < 0 || (long)(c.due_ms - poll_reps[pick].due_ms) < 0) pick = i;
  }
  if (pick < 0 && rjStartNext()) return;   // a remote command, status or telemetry request (before the scheduled polls)
  bool scheduled = false;
  if (pick < 0 && poll_auto && !sleeping) {
    pick = pollScheduled();
    scheduled = pick >= 0;
  }
  if (pick < 0) return;
  PollRep* r = &poll_reps[pick];
  r->pend = 0;
  if (scheduled) r->manual = 0;
  poll_cur = (int8_t)pick;
  r->job = PJ_POLL;
  r->attempt = 0;
  r->page = 0;
  r->pretry = 0;
  uint32_t rtc = getRTCClock()->getCurrentTime();
  r->last_try = rtc;
  pollBeginPoll(r);
  self_id.calcSharedSecret(r->secret, r->pub);
  if (r->session) pollSendReq(r);   // a login worked before: try without one (the repeater may still know us)
  else pollSendLogin(r);
}

// The nightly window (23:00 to 03:00 Brisbane time). Returns the slot of the repeater to poll now, or -1.
// Inside the window the repeaters of tonight's group are planned once (spread evenly, random order); after the window has
// closed the failure summary of that night is posted once.
int MyMesh::pollScheduled() {
  uint32_t nid, el;
  uint32_t rtc = getRTCClock()->getCurrentTime();
  if (pollNightInfo(rtc, CLOCK_VALID_AFTER, BRISBANE_UTC_OFFSET_SECS, &nid, &el)) {
    if (poll_plan_night != nid + 1) {   // a new night: plan it (a summary that was never posted is dropped)
      pollPlanNight(poll_reps, POLL_MAX_REPS, nid, el, (uint32_t)getRNG()->nextInt(1, 0x7FFFFFFF));
      poll_plan_night = nid + 1;
    }
    if (poll_gap_on) return -1;
    return pollNextDue(poll_reps, POLL_MAX_REPS, nid, el);
  }
  if (poll_plan_night != 0 && poll_sum_night != poll_plan_night && pollFailSummary(poll_plan_night)) {
    poll_sum_night = poll_plan_night;
  }
  return -1;
}

// "Poll failed 4: Hill, Creek, Tuna, 1F22A0": the scheduled polls of that night that failed, packed into as many messages as
// the channel queue has room for. Nothing is posted (and true is returned) when none failed. False = no room yet, try again later.
bool MyMesh::pollFailSummary(uint32_t plan_id) {
  int count = 0;
  for (int i = 0; i < POLL_MAX_REPS; i++) {
    if (poll_reps[i].used && poll_reps[i].night_fail == plan_id) count++;
  }
  if (count == 0) return true;
  int msgs_left = CHAN_Q_MAX - (int)chan_q_n - 1;
  if (msgs_left < 1) return false;
  if (msgs_left > 3) msgs_left = 3;
  int prefix = (int)strlen(_prefs.node_name) + 2;
  if (prefix > 39) prefix = 39;
  const int budget = CHAN_MSG_MAX - prefix;
  char cur[CHAN_MSG_MAX + 1];
  int clen = snprintf(cur, sizeof(cur), "Poll failed %d:", count);
  int dropped = 0;
  bool empty = true, header = true;
  for (int i = 0; i < POLL_MAX_REPS; i++) {
    const PollRep& r = poll_reps[i];
    if (!r.used || r.night_fail != plan_id) continue;
    int no, nn;
    pollNameSpan(r.name, (int)strlen(r.name), &no, &nn);
    if (nn > POLL_NAME_MAX) nn = POLL_NAME_MAX;
    int sepl = empty ? (header ? 1 : 0) : 2;
    if (!empty && clen + sepl + nn > budget) {
      if (msgs_left <= 1) { dropped++; continue; }
      chanEnqueueSoon(cur);
      msgs_left--;
      clen = 0;
      cur[0] = 0;
      header = false;
      empty = true;
      sepl = 0;
    }
    if (sepl == 1) {
      cur[clen++] = ' ';
    } else if (sepl == 2) {
      cur[clen++] = ',';
      cur[clen++] = ' ';
    }
    memcpy(&cur[clen], r.name + no, nn);
    clen += nn;
    cur[clen] = 0;
    empty = false;
  }
  if (dropped > 0) {
    char more[16];
    int ml = snprintf(more, sizeof(more), " (+%d more)", dropped);
    if (clen + ml <= budget) memcpy(&cur[clen], more, ml + 1);
  }
  chanEnqueueSoon(cur);
  return true;
}

// ---- the list of selected keys, in flash (/poll_keys). Only the public keys are saved: everything else is rebuilt. ----
void MyMesh::pollSaveKeys() {
  if (_fs == NULL || poll_reps == NULL) return;
  uint8_t buf[POLL_KEYS_MAXBYTES];
  size_t len = pollKeysPack(poll_reps, POLL_MAX_REPS, buf, sizeof(buf));
  if (len == 0) return;
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  _fs->remove(POLL_KEYS_FILE);
  File f = _fs->open(POLL_KEYS_FILE, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  File f = _fs->open(POLL_KEYS_FILE, "w");
#else
  File f = _fs->open(POLL_KEYS_FILE, "w", true);
#endif
  if (f) {
    f.write(buf, len);
    f.close();
  }
}

// at boot: the saved keys become selected repeaters again (named by the start of the key until an advert is heard, never polled yet)
void MyMesh::pollLoadKeys() {
  if (_fs == NULL || !_fs->exists(POLL_KEYS_FILE)) return;
#if defined(RP2040_PLATFORM)
  File f = _fs->open(POLL_KEYS_FILE, "r");
#else
  File f = _fs->open(POLL_KEYS_FILE);
#endif
  if (!f) return;
  uint8_t buf[POLL_KEYS_MAXBYTES];
  int n = f.read(buf, sizeof(buf));
  f.close();
  if (n <= 0) return;
  static uint8_t keys[POLL_MAX_REPS * 32];
  static uint8_t pws[POLL_MAX_REPS * 32];
  int count = pollKeysUnpack(buf, (size_t)n, keys, pws, POLL_MAX_REPS);
  if (count <= 0 || !pollInitReps()) return;
  uint32_t now = getRTCClock()->getCurrentTime();
  for (int i = 0; i < count; i++) {
    const uint8_t* pub = &keys[i * 32];
    if (pollFindRep(poll_reps, POLL_MAX_REPS, pub) >= 0) continue;
    int slot = pollFreeSlot(poll_reps, POLL_MAX_REPS);
    if (slot < 0) break;
    PollRep* r = &poll_reps[slot];
    memset(r, 0, sizeof(PollRep));
    r->used = 1;
    memcpy(r->pub, pub, 32);
    if (pws[i * 32] != 0) {   // a stored password: logins are admin ONLY
      memcpy(r->pw, &pws[i * 32], POLL_PW_MAX);
      r->pw[POLL_PW_MAX] = 0;
      r->has_pw = 1;
    }
    r->facts.temp10 = POLL_NO_TEMP;
    r->facts.repeat = -1;
    r->added = now >= CLOCK_VALID_AFTER ? now : 0;   // (0: set when the clock is first valid, see pollService)
    r->hops = 0xFF;
    r->out_len = POLL_OUT_UNKNOWN;
    snprintf(r->name, sizeof(r->name), "%02X%02X%02X", pub[0], pub[1], pub[2]);
    for (int j = 0; j < slot; j++) {   // the same 6 characters as another: use 8
      if (poll_reps[j].used && pollNameEq(poll_reps[j].name, r->name)) {
        snprintf(r->name, sizeof(r->name), "%02X%02X%02X%02X", pub[0], pub[1], pub[2], pub[3]);
        break;
      }
    }
  }
}

// "Polled 3 of 12: Tuna 1h, Hill 5h" (stale = false: repeaters that have been polled successfully, with the time since the last good
// poll) or "Stale 2: Hill adv 20d poll 20d, Creek adv 3d poll never" (stale = true: selected repeaters with no good poll
// for 14 days, with the time since their last advert). Packed into as many messages as the channel queue has room for.
void MyMesh::pollListReply(bool stale) {
  uint32_t now = getRTCClock()->getCurrentTime();
  if (stale && now < CLOCK_VALID_AFTER) {
    chanEnqueueSoon("Stale: clock not set");
    return;
  }
  int prefix = (int)strlen(_prefs.node_name) + 2;
  if (prefix > 39) prefix = 39;
  const int budget = CHAN_MSG_MAX - prefix;
  int count = 0;
  for (int i = 0; i < POLL_MAX_REPS; i++) {
    const PollRep& r = poll_reps[i];
    if (r.used && (stale ? pollIsStale(&r, now, CLOCK_VALID_AFTER) : r.ok)) count++;
  }
  if (count == 0) {
    chanEnqueueSoon(stale ? "No stale repeaters" : "No poll data");
    return;
  }
  char cur[CHAN_MSG_MAX + 1];
  int clen;
  if (stale) {
    clen = snprintf(cur, sizeof(cur), "Stale %d:", count);
  } else {
    int total = 0;   // every selected repeater, polled or not
    for (int i = 0; i < POLL_MAX_REPS; i++) {
      if (poll_reps[i].used) total++;
    }
    clen = snprintf(cur, sizeof(cur), "Polled %d of %d:", count, total);
  }
  int msgs_left = CHAN_Q_MAX - (int)chan_q_n - 1;
  if (msgs_left < 1) msgs_left = 1;
  int dropped = 0;
  bool header = true;   // the message being built starts with the header
  bool empty = true;    // and has no repeater in it yet
  for (int i = 0; i < POLL_MAX_REPS; i++) {
    const PollRep& r = poll_reps[i];
    if (!r.used || !(stale ? pollIsStale(&r, now, CLOCK_VALID_AFTER) : r.ok)) continue;
    char a1[12], a2[12], nm[POLL_NAME_MAX + 40];
    pollAgeStr(a2, sizeof(a2), now, r.last_ok, CLOCK_VALID_AFTER);
    int nl;
    if (stale) {
      pollAgeStr(a1, sizeof(a1), now, r.last_adv, CLOCK_VALID_AFTER);
      nl = snprintf(nm, sizeof(nm), "%s adv %s poll %s", r.name, a1[0] ? a1 : "never", r.last_ok && a2[0] ? a2 : "never");
    } else {
      nl = snprintf(nm, sizeof(nm), "%s%s%s", r.name, a2[0] ? " " : "", a2);
    }
    if (nl >= (int)sizeof(nm)) nl = (int)sizeof(nm) - 1;
    int sepl = empty ? (header ? 1 : 0) : 2;   // " " after the header, ", " between repeaters
    if (!empty && clen + sepl + nl > budget) {   // message full: send it and carry on in the next, if the queue has room
      if (msgs_left <= 1) {
        dropped++;
        continue;
      }
      chanEnqueueSoon(cur);
      msgs_left--;
      clen = 0;
      cur[0] = 0;
      header = false;
      empty = true;
      sepl = 0;
    }
    if (sepl == 1) {
      cur[clen++] = ' ';
    } else if (sepl == 2) {
      cur[clen++] = ',';
      cur[clen++] = ' ';
    }
    memcpy(&cur[clen], nm, nl);
    clen += nl;
    cur[clen] = 0;
    empty = false;
  }
  if (dropped > 0) {
    char more[16];
    int ml = snprintf(more, sizeof(more), " (+%d more)", dropped);
    if (clen + ml <= budget) memcpy(&cur[clen], more, ml + 1);
  }
  chanEnqueueSoon(cur);
}

// A repeater that is in the command channel ledger (CmdBot.h) AND has answered an snr request (so it can answer the relayed
// commands itself) is not polled any more: it is dropped, the key is removed from flash, and the channel is told. A repeater
// that is only in the ledger (it posts, but cannot answer snr yet) stays selected. Called after every command channel message has
// been heard. Matching is by name, ignoring case, as the ledger does.
void MyMesh::pollForgetLedger() {
  if (poll_reps == NULL || !pollEnabled()) return;
  bool dropped = false;
  for (int i = 0; i < POLL_MAX_REPS; i++) {
    PollRep& r = poll_reps[i];
    if (!r.used || r.name[0] == 0 || !cbSnrAnswered(r.name)) continue;
    char msg[CHAN_MSG_MAX + 1];
    int no, nn;
    pollNameSpan(r.name, (int)strlen(r.name), &no, &nn);   // said without padding
    snprintf(msg, sizeof(msg), "%.*s answered snr, removed from poll", nn, r.name + no);
    if (poll_cur == i) poll_cur = -1;
    memset(&r, 0, sizeof(PollRep));
    chanEnqueueSoon(msg);
    dropped = true;
  }
  if (dropped) pollSaveKeys();
}

// ---- the poll commands on the command channel: "!poll ..." (args = the text after "poll ") ----
void MyMesh::pollChannelCommand(const char* args) {
  if (!pollInitSeen() || !pollInitReps()) {
    chanEnqueueSoon("Out of memory");
    return;
  }
  while (*args == ' ') args++;
  uint32_t now = getRTCClock()->getCurrentTime();
  int prefix = (int)strlen(_prefs.node_name) + 2;
  if (prefix > 39) prefix = 39;
  const int budget = CHAN_MSG_MAX - prefix;
  char msg[CHAN_MSG_MAX + 1];

  if (strncmp(args, "snr ", 4) == 0) {   // !poll snr 2f1e all or !poll snr 2f1e Tuna: the last stored answers
    const char* p = args + 4;
    while (*p == ' ') p++;
    char hex[8];
    int hl = 0;
    while (p[hl] && p[hl] != ' ' && hl < 7) {
      hex[hl] = p[hl];
      hl++;
    }
    hex[hl] = 0;
    uint8_t key[3];
    int klen = (p[hl] == ' ') ? parseHexId(hex, key) : 0;
    p += hl;
    while (*p == ' ') p++;
    if (klen == 0 || *p == 0) {
      chanEnqueueSoon("Err - snr <id> <all|name>, id is 2, 4 or 6 hex chars");
      return;
    }
    bool to_all = pollNameEq(p, "all");
    if (!to_all) {
      int s = pollFindRepByName(poll_reps, POLL_MAX_REPS, p);
      if (s < 0 || !poll_reps[s].ok) {
        snprintf(msg, sizeof(msg), "%s: no poll data", p);
        chanEnqueueSoon(msg);
        return;
      }
      char txt[100];
      pollSnrText(&poll_reps[s], key, klen, now, CLOCK_VALID_AFTER, txt, sizeof(txt));
      snprintf(msg, sizeof(msg), "%s: %s", poll_reps[s].name, txt);
      chanEnqueueSoon(msg);
      return;
    }
    // all selected repeaters that have data: the ones that heard the id first, then the rest. As many to a message as fit.
    char cur[CHAN_MSG_MAX + 1];
    int clen = 0, shown = 0, dropped = 0, with_data = 0;
    int msgs_left = CHAN_Q_MAX - (int)chan_q_n - 1;
    if (msgs_left < 1) msgs_left = 1;
    cur[0] = 0;
    for (int pass = 0; pass < 1; pass++) {   // 'all' lists only the repeaters that heard the id ("not heard" is for a named repeater)
      for (int i = 0; i < POLL_MAX_REPS; i++) {
        const PollRep& r = poll_reps[i];
        if (!r.used || !r.ok) continue;
        with_data++;
        char txt[100];
        int kind = pollSnrText(&r, key, klen, now, CLOCK_VALID_AFTER, txt, sizeof(txt));
        if (kind != POLL_ANS_FOUND) continue;
        char item[CHAN_MSG_MAX + 1];
        int il = snprintf(item, sizeof(item), "%s: %s", r.name, txt);
        if (il >= (int)sizeof(item)) il = (int)sizeof(item) - 1;
        if (il > budget) il = budget;
        if (clen > 0 && clen + 3 + il > budget) {   // this message is full: send it and start the next, if the queue has room
          if (msgs_left <= 1) {
            dropped++;
            continue;
          }
          chanEnqueueSoon(cur);
          clen = 0;
          cur[0] = 0;
          msgs_left--;
        }
        if (clen > 0) {
          memcpy(&cur[clen], " | ", 3);
          clen += 3;
        }
        memcpy(&cur[clen], item, il);
        clen += il;
        cur[clen] = 0;
        shown++;
      }
    }
    if (shown == 0) {
      if (with_data == 0) {
        chanEnqueueSoon("No poll data");
      } else {
        char idu[8];   // the id as upper case hex, as the answers show it
        for (int j = 0; j < klen && j < 3; j++) sprintf(&idu[j * 2], "%02X", key[j]);
        snprintf(msg, sizeof(msg), "%s not heard by any polled repeater", idu);
        chanEnqueueSoon(msg);
      }
      return;
    }
    if (dropped > 0) {
      char more[16];
      int ml = snprintf(more, sizeof(more), " (+%d more)", dropped);
      if (clen + ml <= budget) {
        memcpy(&cur[clen], more, ml + 1);
        clen += ml;
      }
    }
    chanEnqueueSoon(cur);
    return;
  }

  if (strncmp(args, "repeaters ", 10) == 0) {   // !poll repeaters all / !poll repeaters Tuna: only repeaters polled successfully
    const char* p = args + 10;
    while (*p == ' ') p++;
    if (*p == 0) {
      chanEnqueueSoon("Err - poll repeaters <all|name>");
      return;
    }
    if (pollNameEq(p, "all")) {
      pollListReply(false);
      return;
    }
    int s = pollFindRepByName(poll_reps, POLL_MAX_REPS, p);
    if (s < 0 || !poll_reps[s].ok) {
      snprintf(msg, sizeof(msg), "%s: no poll data", p);
    } else {
      const PollRep& r = poll_reps[s];
      char age[12];
      pollAgeStr(age, sizeof(age), now, r.last_ok, CLOCK_VALID_AFTER);
      int n = r.total > r.nn ? r.total : r.nn;
      snprintf(msg, sizeof(msg), "%s: %u hop%s%s%s%s, %d neighbours", r.name, (unsigned)(r.hops == 0xFF ? 0 : r.hops),
               r.hops == 1 ? "" : "s", age[0] ? ", polled " : "", age, age[0] ? " ago" : "", n);
    }
    chanEnqueueSoon(msg);
    return;
  }

  if (strncmp(args, "neighbours ", 11) == 0 || strncmp(args, "neighbors ", 10) == 0) {
    // !poll neighbours Tuna|key: the stored reply, in the form a repeater gives to <neighbours>: "Tuna: Neighbours 12, best A3F122
    // +8.50dB, 7BC011 +6.00dB, 1F22A0 +4.50dB". !poll neighbours all: "Tuna 12, Hill 7, ... (N polled)". Nothing is polled by this.
    const char* p = args + (strncmp(args, "neighbours ", 11) == 0 ? 11 : 10);
    while (*p == ' ') p++;
    if (*p == 0) {
      chanEnqueueSoon("Err - polled neighbours <all|name|key>");
      return;
    }
    if (pollNameEq(p, "all")) {
      char cur[CHAN_MSG_MAX + 1];
      int clen = 0, shown = 0, dropped = 0, with_data = 0;
      int msgs_left = CHAN_Q_MAX - (int)chan_q_n - 1;
      if (msgs_left < 1) msgs_left = 1;
      cur[0] = 0;
      for (int i = 0; i < POLL_MAX_REPS; i++) {
        const PollRep& r = poll_reps[i];
        if (!r.used || !r.ok) continue;
        with_data++;
        char item[POLL_NAME_MAX + 12];
        int no, nn;
        pollNameSpan(r.name, (int)strlen(r.name), &no, &nn);
        int il = snprintf(item, sizeof(item), "%.*s %d", nn, r.name + no, (int)(r.total > r.nn ? r.total : r.nn));
        if (il >= (int)sizeof(item)) il = (int)sizeof(item) - 1;
        if (clen > 0 && clen + 2 + il > budget) {   // this message is full: send it and start the next, if the queue has room
          if (msgs_left <= 1) {
            dropped++;
            continue;
          }
          chanEnqueueSoon(cur);
          clen = 0;
          cur[0] = 0;
          msgs_left--;
        }
        if (clen > 0) {
          memcpy(&cur[clen], ", ", 2);
          clen += 2;
        }
        memcpy(&cur[clen], item, il + 1);
        clen += il;
        shown++;
      }
      if (with_data == 0) {
        chanEnqueueSoon("No poll data");
        return;
      }
      char tail[32];
      int tl = dropped > 0 ? snprintf(tail, sizeof(tail), " (%d polled, %d not shown)", with_data, dropped)
                           : snprintf(tail, sizeof(tail), " (%d polled)", with_data);
      if (clen + tl <= budget) {
        memcpy(&cur[clen], tail, tl + 1);
        clen += tl;
      } else if (msgs_left > 1) {
        chanEnqueueSoon(cur);
        memcpy(cur, tail + 1, tl);   // without the leading space
      }
      chanEnqueueSoon(cur);
      return;
    }
    int first = -1;
    int mn = pollMatchReps(poll_reps, p, &first);
    if (mn > 1) {
      snprintf(msg, sizeof(msg), "%s: more than one repeater, use more of the key", p);
    } else if (mn == 0) {
      snprintf(msg, sizeof(msg), "%s: not selected", p);
    } else if (!poll_reps[first].ok) {
      snprintf(msg, sizeof(msg), "%s: not polled yet", poll_reps[first].name);
    } else {
      const PollRep& r = poll_reps[first];
      int no, nn;
      pollNameSpan(r.name, (int)strlen(r.name), &no, &nn);
      int limit = budget - nn - 2;
      char sum[CHAN_MSG_MAX];
      pollSummaryText(&r, sum, sizeof(sum), limit);
      snprintf(msg, sizeof(msg), "%.*s: %s", nn, r.name + no, sum);
    }
    chanEnqueueSoon(msg);
    return;
  }

  if (strcmp(args, "stale") == 0) {   // !poll stale: selected repeaters with no good poll for 14 days or more
    pollListReply(true);
    return;
  }

  if (strncmp(args, "remove ", 7) == 0) {   // !poll remove Tuna: unselect it and forget its data
    const char* p = args + 7;
    while (*p == ' ') p++;
    int first = -1;
    int n = *p ? pollMatchReps(poll_reps, p, &first) : 0;
    if (n > 1) {
      snprintf(msg, sizeof(msg), "%s: more than one repeater, use more of the key", p);
    } else if (n == 0) {
      snprintf(msg, sizeof(msg), "%s: not selected", p);
    } else {
      snprintf(msg, sizeof(msg), "OK - %s removed", poll_reps[first].name);
      if (poll_cur == first) { poll_cur = -1; rj_cur.used = 0; }
      if (rc_held[first] != NULL) { free(rc_held[first]); rc_held[first] = NULL; rc_held_len[first] = 0; rc_held_pos[first] = 0; }
      for (int j = 0; j < RJ_Q_MAX; j++) if (rj_q[j].used && rj_q[j].slot == first) rj_q[j].used = 0;
      memset(&poll_reps[first], 0, sizeof(PollRep));
      pollSaveKeys();
    }
    chanEnqueueSoon(msg);
    return;
  }

  if (strncmp(args, "auto ", 5) == 0) {   // !poll auto on|off: the nightly polling window (polls told by a command are not affected)
    const char* p = args + 5;
    while (*p == ' ') p++;
    if (pollNameEq(p, "on")) poll_auto = true;
    else if (pollNameEq(p, "off")) poll_auto = false;
    else {
      chanEnqueueSoon("Err - auto on|off");
      return;
    }
    chanEnqueueSoon(poll_auto ? "OK - auto on" : "OK - auto off");
    return;
  }

  if (strncmp(args, "add ", 4) == 0) {   // !add Tuna [password] or !add 64-hex-key [password]: select it (it is not polled now)
    const char* p0 = args + 4;
    while (*p0 == ' ') p0++;
    char tw[72];   // the target: the first word (a name with spaces cannot be added by name: use the key)
    int tl = 0;
    while (p0[tl] && p0[tl] != ' ' && tl < 70) { tw[tl] = p0[tl]; tl++; }
    tw[tl] = 0;
    const char* pwp = p0 + tl;
    while (*pwp == ' ') pwp++;
    char pwd[POLL_PW_MAX + 2];   // the password: everything after the target (it may have spaces)
    snprintf(pwd, sizeof(pwd), "%s", pwp);
    int pwl = (int)strlen(pwd);
    while (pwl > 0 && pwd[pwl - 1] == ' ') pwd[--pwl] = 0;
    if (pwl > POLL_PW_MAX) {
      chanEnqueueSoon("Err - the password is at most 31 characters");
      return;
    }
    const char* p = tw;
    if (*p == 0) {
      chanEnqueueSoon("Err - add <name|key> [password]");
      return;
    }
    uint8_t pub[32];
    int slot = -1, seen_i = -1, first = -1;
    if (!(strlen(p) == 64 && pollParseHex(p, pub, 32) == 32) && cbSnrAnswered(p)) {   // a name that is in the cmdbot ledger and has answered snr
      snprintf(msg, sizeof(msg), "%s has answered snr, not added to poll", p);
      chanEnqueueSoon(msg);
      return;
    }
    int mn = pollMatchReps(poll_reps, p, &first);
    if (mn > 1) {
      snprintf(msg, sizeof(msg), "%s: more than one repeater, use more of the key", p);
      chanEnqueueSoon(msg);
      return;
    }
    if (mn == 1) {   // already selected
      slot = first;
    } else {
      bool known = false;
      if (strlen(p) == 64 && pollParseHex(p, pub, 32) == 32) {   // a full key: no advert needed
        known = true;
        seen_i = pollSeenFind(poll_seen, POLL_SEEN_MAX, pub);
      } else {
        int sn = pollMatchSeen(poll_seen, p, &first);   // a name or key start of a repeater whose advert was heard
        if (sn > 1) {
          snprintf(msg, sizeof(msg), "%s: more than one repeater, use more of the key", p);
          chanEnqueueSoon(msg);
          return;
        }
        if (sn == 1) {
          memcpy(pub, poll_seen[first].pub, 32);
          seen_i = first;
          known = true;
        }
      }
      if (!known) {
        snprintf(msg, sizeof(msg), "%s: not heard, use the full 64 character key", p);
        chanEnqueueSoon(msg);
        return;
      }
      if (seen_i >= 0 && cbSnrAnswered(poll_seen[seen_i].name)) {   // heard by another name or key start, but its name is in the ledger and has answered snr
        snprintf(msg, sizeof(msg), "%s has answered snr, not added to poll", poll_seen[seen_i].name);
        chanEnqueueSoon(msg);
        return;
      }
      slot = pollFindRep(poll_reps, POLL_MAX_REPS, pub);   // a full key may be selected already
    }
    bool is_new = false;
    if (slot < 0) {
      slot = pollFreeSlot(poll_reps, POLL_MAX_REPS);
      if (slot < 0) {   // never replaces a selected repeater
        chanEnqueueSoon("List full, remove one first");
        return;
      }
      PollRep* n = &poll_reps[slot];
      memset(n, 0, sizeof(PollRep));
      n->used = 1;
      memcpy(n->pub, pub, 32);
      n->added = now;
      n->facts.temp10 = POLL_NO_TEMP;
      n->facts.repeat = -1;
      if (pwd[0]) {
        snprintf(n->pw, sizeof(n->pw), "%s", pwd);
        n->has_pw = 1;
      }
      n->hops = 0xFF;   // unknown until its advert is heard
      n->out_len = POLL_OUT_UNKNOWN;
      if (seen_i >= 0 && poll_seen[seen_i].name[0] == 0) seen_i = -1;   // an advert name of nothing but spaces is no name: use the key
      if (seen_i >= 0) {
        strncpy(n->name, poll_seen[seen_i].name, POLL_NAME_MAX);
        n->hops = poll_seen[seen_i].hops;
        pollSetRoute(n, poll_seen[seen_i].out_len, poll_seen[seen_i].out_path);
      } else {   // never heard: the start of the key stands in for the name (6 hex characters; 8 if that is already used)
        snprintf(n->name, sizeof(n->name), "%02X%02X%02X", pub[0], pub[1], pub[2]);
        for (int j = 0; j < POLL_MAX_REPS; j++) {
          if (j != slot && poll_reps[j].used && pollNameEq(poll_reps[j].name, n->name)) {
            snprintf(n->name, sizeof(n->name), "%02X%02X%02X%02X", pub[0], pub[1], pub[2], pub[3]);
            break;
          }
        }
      }
      is_new = true;
    }
    if (is_new) {
      pollSaveKeys();
      snprintf(msg, sizeof(msg), "Added %s%s", poll_reps[slot].name, pwd[0] ? " (admin password saved)" : " (guest, no password)");
    } else if (pwd[0]) {   // already added: a password updates the stored one
      snprintf(poll_reps[slot].pw, sizeof(poll_reps[slot].pw), "%s", pwd);
      poll_reps[slot].has_pw = 1;
      poll_reps[slot].role = 0;
      pollSaveKeys();
      snprintf(msg, sizeof(msg), "%s is already added, password updated", poll_reps[slot].name);
    } else {
      snprintf(msg, sizeof(msg), "%s is already added", poll_reps[slot].name);
    }
    chanEnqueueSoon(msg);
    return;
  }


  // !poll Tuna: poll a selected repeater now, ignoring the timers (it counts as a poll for the timers)
  if (*args == 0) {
    chanEnqueueSoon("Err - add <name|key> [password], remove <name|key>, poll <name>, polled neighbours <all|name|key>, snr <id> <all|name>, repeaters <all|name>, stale, auto on|off");
    return;
  }
  int first = -1;
  int n = pollMatchReps(poll_reps, args, &first);
  if (n == 0) {
    snprintf(msg, sizeof(msg), "%s: not selected, use add %s", args, args);
  } else if (n > 1) {
    snprintf(msg, sizeof(msg), "%s: more than one repeater, use more of the key", args);
  } else if (!pollQueueNow(first)) {
    snprintf(msg, sizeof(msg), "%s: already polling", poll_reps[first].name);
  } else {
    snprintf(msg, sizeof(msg), "Polling %s...", poll_reps[first].name);
  }
  chanEnqueueSoon(msg);
}

// selected repeaters whose key starts with the target, when the target is 4 to 20 hex characters (a key typed as the target of a
// relayed command). Returns how many.
int MyMesh::pollKeyTarget(const char* target) {
  if (poll_reps == NULL) return 0;
  size_t tl = strlen(target);
  uint8_t hx[32];
  if (tl < 4 || tl > 20) return 0;
  int hn = pollParseHex(target, hx, 32);
  if (hn < 2) return 0;
  int c = 0;
  for (int i = 0; i < POLL_MAX_REPS; i++) {
    if (poll_reps[i].used && memcmp(poll_reps[i].pub, hx, hn) == 0) c++;
  }
  return c;
}

// A relayed "!snr 2F1E all" / "!snr 2F1E Name" or "!neighbours all" / "!neighbours Name|key": the selected repeaters answer too,
// from their last good poll, in exactly the form of a real answer (nothing shows which is which). relayDeliver mixes them with the
// real answers. The want-th (0 based) answer that belongs in the list is copied to *out (out = NULL: only count). *elig = how many
// answers there are to show, *nh = polled repeaters that say "not heard" to an 'all' snr request (only counted).
// A repeater that answered for itself is not added again. A selected repeater with no good poll yet adds nothing.
void MyMesh::pollRelayScan(int want, RelayEntry* out, int* elig, int* nh) {
  *elig = 0;
  *nh = 0;
  if (poll_reps == NULL || relay_unsent || relay_conflict) return;
  bool is_snr = strncmp(relay_line, "snr ", 4) == 0;
  bool is_neigh = relayLineNeighbours(relay_line);
  uint8_t key[3];
  int klen = 0;
  if (is_snr) {
    klen = parseHexId(&relay_line[4], key);
    if (klen == 0) return;
  } else if (!is_neigh) {
    return;
  }
  uint8_t hx[32];
  int hn = 0;
  if (!relay_all && strlen(relay_target) >= 4) hn = pollParseHex(relay_target, hx, 32);
  uint32_t now = getRTCClock()->getCurrentTime();
  for (int i = 0; i < POLL_MAX_REPS; i++) {
    const PollRep& r = poll_reps[i];
    if (!r.used || !r.ok) continue;
    if (!relay_all && !pollNameEq(relay_target, r.name) && !(hn >= 2 && memcmp(r.pub, hx, hn) == 0)) continue;
    bool dup = false;   // a repeater that answered itself is not added twice
    for (int e = 0; e < relay_count; e++) {
      if (pollNameEq(relay_ent[e].name, r.name)) dup = true;
    }
    if (dup) continue;
    char txt[BOT_RELAY_TEXT_MAX + 1];
    if (is_snr) {
      char t[100];
      int kind = pollSnrText(&r, key, klen, now, CLOCK_VALID_AFTER, t, sizeof(t));
      if (kind == POLL_ANS_NOTINLIST) continue;
      if (kind == POLL_ANS_NOTHEARD && relay_all) {   // 'all' does not show "not heard"
        (*nh)++;
        continue;
      }
      relayCopyCut(txt, BOT_RELAY_TEXT_MAX, t, (int)strlen(t));
    } else {
      pollSummaryText(&r, txt, sizeof(txt), BOT_RELAY_TEXT_MAX);
    }
    if (out != NULL && *elig == want) {
      int no, nn;
      pollNameSpan(r.name, (int)strlen(r.name), &no, &nn);   // shown without padding
      relayCopyCut(out->name, BOT_RELAY_NAME_MAX, r.name + no, nn);
      relayCopyCut(out->text, BOT_RELAY_TEXT_MAX, txt, (int)strlen(txt));
    }
    (*elig)++;
  }
}

int MyMesh::searchChannelsByHash(const uint8_t* hash, mesh::GroupChannel channels[], int max_matches) {
  int n = 0;
  if (chan_key_set && n < max_matches && chan.hash[0] == hash[0]) {   // the private command channel
    channels[n++] = chan;
  }
  if (bot_key_set && bot_on && n < max_matches && bot_chan.hash[0] == hash[0]) {   // the trail bot channel (read for "!" requests only)
    channels[n++] = bot_chan;
  }
  for (int i = 0; test_on && i < TEST_CH_MAX; i++) {   // the test channels (read for "!test" requests only)
    if (test_slot_set[i] && n < max_matches && test_chans[i].hash[0] == hash[0]) channels[n++] = test_chans[i];
  }
  if (calc_key_set && calc_on && n < max_matches && calc_chan.hash[0] == hash[0]) {   // the calculator channel (read for "!" requests only)
    channels[n++] = calc_chan;
  }
  if (relay_key_set && relay_on && n < max_matches && relay_chan.hash[0] == hash[0]) {   // the relay channel (read for relay requests only)
    channels[n++] = relay_chan;
  }
  if (blockNameCount() == 0) return n;   // empty blockname list: Public / filter channels are not decrypted at all
  if (n < max_matches && public_chan.hash[0] == hash[0]) {
    channels[n++] = public_chan;
  }
  for (int i = 0; i < MAX_FILTER_KEYS && n < max_matches; i++) {
    const FilterKey& k = filter_keys[i];
    if (!k.set || k.ch.hash[0] != hash[0]) continue;
    bool dup = false;   // same key as one already offered (command, Public or another slot): don't decrypt twice
    for (int j = 0; j < n; j++) {
      if (memcmp(channels[j].secret, k.ch.secret, sizeof(k.ch.secret)) == 0) dup = true;
    }
    if (!dup) channels[n++] = k.ch;
  }
  return n;
}

// ---------------------- command channel bot ("!" questions on the command channel, see CmdBot.h) ----------------------
// every command channel message goes through here: it updates the ledger, and a "!" question gets its answer posted
// ---------------------- remote management of added repeaters (RemoteCli.h, ConvBot.h) ----------------------
// Added repeaters (!add <key> [password]) run the STANDARD firmware. With their admin password stored the bot can send them any CLI
// command; without one it logs in as a guest and can only ask for the status block, the base telemetry and the neighbour list.
// A job logs in (with the stored password, admin ONLY: a repeater that does not answer the login gives "no reply", never a guest
// fallback), then sends one command and waits for the one reply. The command is never sent twice by itself (it may have worked):
// the person is asked. Long replies go out 3 messages at a time with "!more <name>" for the rest.

int MyMesh::pollFindTarget(const char* text) {
  if (poll_reps == NULL) return -1;
  int first = -1;
  int n = pollMatchReps(poll_reps, text, &first);
  if (n == 1) return first;
  return n > 1 ? -2 : -1;
}

bool MyMesh::rcTargetThunk(void* ctx, const char* text) {
  return ((MyMesh*)ctx)->pollFindTarget(text) >= 0;
}

bool MyMesh::rjEnqueue(int slot, uint8_t kind, uint8_t deliver, uint8_t topic, uint16_t who, const char* cli, uint32_t minutes, const uint8_t* id, uint8_t idlen) {
  if (poll_reps == NULL || slot < 0 || slot >= POLL_MAX_REPS || !poll_reps[slot].used) return false;
  if (rc_held[slot] != NULL) {   // a new command to this repeater: what was held for '!more' goes
    free(rc_held[slot]);
    rc_held[slot] = NULL;
    rc_held_len[slot] = 0;
    rc_held_pos[slot] = 0;
  }
  for (int i = 0; i < RJ_Q_MAX; i++) {
    if (rj_q[i].used) continue;
    RemoteJob* j = &rj_q[i];
    memset(j, 0, sizeof(RemoteJob));
    j->used = 1;
    j->slot = (int8_t)slot;
    j->kind = kind;
    j->deliver = deliver;
    j->topic = topic;
    j->who = who;
    j->minutes = minutes;
    if (id != NULL && idlen > 0 && idlen <= 3) { memcpy(j->id, id, idlen); j->idlen = idlen; }
    if (cli != NULL) snprintf(j->cli, sizeof(j->cli), "%s", cli);
    return true;
  }
  return false;
}

// the next waiting job starts (called by pollService when nothing is running)
bool MyMesh::rjStartNext() {
  if (poll_reps == NULL || poll_cur >= 0) return false;
  for (int i = 0; i < RJ_Q_MAX; i++) {
    if (!rj_q[i].used) continue;
    RemoteJob job = rj_q[i];
    PollRep* r = &poll_reps[job.slot];
    if (!r->used) { rj_q[i].used = 0; continue; }   // removed in the meantime
    if (r->state != PS_IDLE || r->pend) continue;   // it is being polled (or is about to be): this job waits its turn
    rj_q[i].used = 0;
    rj_cur = job;
    rj_cur.used = 1;
    poll_cur = job.slot;
    r->job = job.kind;
    r->attempt = 0;
    r->page = 0;
    r->pretry = 0;
    r->session = 0;
    self_id.calcSharedSecret(r->secret, r->pub);
    pollSendLogin(r);
    return true;
  }
  return false;
}

// the CLI command, as a text message of type CLI data (what the repeater's own app sends). The route learned at the login is used.
void MyMesh::pollSendCli(PollRep* r, const char* cli) {
  uint8_t temp[5 + RC_CLI_MAX + 4];
  uint32_t ts = getRTCClock()->getCurrentTimeUnique();
  memcpy(temp, &ts, 4);
  temp[4] = (TXT_TYPE_CLI_DATA << 2);
  int l = (int)strlen(cli);
  if (l > RC_CLI_MAX) l = RC_CLI_MAX;
  memcpy(&temp[5], cli, (size_t)l);
  mesh::Identity dest(r->pub);
  mesh::Packet* pkt = createDatagram(PAYLOAD_TYPE_TXT_MSG, dest, r->secret, temp, 5 + (size_t)l);
  r->state = PS_WAIT_CLI;
  pollSendPacket(r, pkt, r->out_len != POLL_OUT_UNKNOWN);
  r->deadline_ms = futureMillis(POLL_CLI_TO_MS);
}

// a status (REQ_TYPE_GET_STATUS) or base telemetry (REQ_TYPE_GET_TELEMETRY_DATA) request: a guest may ask for both
void MyMesh::pollSendStat(PollRep* r, uint8_t req_type) {
  uint8_t temp[13];
  uint32_t ts = getRTCClock()->getCurrentTimeUnique();
  memcpy(temp, &ts, 4);
  temp[4] = req_type;
  temp[5] = req_type == REQ_TYPE_GET_TELEMETRY_DATA ? 0xFF : 0;   // (telemetry: the inverse permission mask, all clear = base values only)
  temp[6] = temp[7] = temp[8] = 0;
  getRNG()->random(&temp[9], 4);
  mesh::Identity dest(r->pub);
  mesh::Packet* pkt = createDatagram(PAYLOAD_TYPE_REQ, dest, r->secret, temp, sizeof(temp));
  r->req_ts = ts;
  r->state = PS_WAIT_STAT;
  pollSendPacket(r, pkt, r->out_len != POLL_OUT_UNKNOWN);
}

// a CLI reply from the repeater a job is talking to
void MyMesh::pollOnText(int slot, const uint8_t* data, size_t len) {
  if (poll_reps == NULL || slot < 0 || slot >= POLL_MAX_REPS || slot != poll_cur) return;
  PollRep* r = &poll_reps[slot];
  if (r->state != PS_WAIT_CLI || len < 6 || !rj_cur.used) return;
  if ((data[4] >> 2) != TXT_TYPE_CLI_DATA) return;
  char text[RC_CLI_MAX * 2 + 8];
  size_t tl = len - 5;
  if (tl > sizeof(text) - 1) tl = sizeof(text) - 1;
  memcpy(text, &data[5], tl);
  text[tl] = 0;
  for (size_t k = 0; k < tl; k++) if (text[k] == 0) { text[k] = ' '; }   // (a padded block)
  while (tl > 0 && text[tl - 1] == ' ') text[--tl] = 0;
  bool sw = rj_cur.deliver == RD_SLEEP || rj_cur.deliver == RD_WAKE || rj_cur.deliver == RD_AUTOWAKE;
  if (sw && rj_cur.step == 0) {   // 'set repeat off / on' answered: now read it back, in the same session
    char lo[24];
    rcNorm(text, lo, sizeof(lo));
    if (strncmp(lo, "ok", 2) == 0) {
      rj_cur.step = 1;
      pollSendCli(r, "get repeat");
      return;
    }
  }
  rjFinish(r, RJ_OK, text);
}

// what a reply tells about the repeater (kept in RAM, each value with the time it was learned)
void MyMesh::rjLearn(PollRep* r, const char* cli, const char* text) {
  PollFacts* f = &r->facts;
  uint32_t nowb = cmdbotNow();
  char c[RC_CLI_MAX + 8];
  rcNorm(cli, c, sizeof(c));
  long v;
  if (strcmp(c, "stats-core") == 0) {
    if (rcJsonInt(text, "battery_mv", &v) && v > 0 && v < 10000) { f->batt_mv = (uint16_t)v; f->t_batt = nowb; }
    if (rcJsonInt(text, "uptime_secs", &v) && v >= 0) { f->up_s = (uint32_t)v; f->t_up = nowb; }
  } else if (strcmp(c, "stats-radio") == 0) {
    if (rcJsonInt(text, "noise_floor", &v)) { f->noise = (int16_t)v; f->t_stat = nowb; }
    if (rcJsonInt(text, "last_rssi", &v)) f->rssi = (int16_t)v;
  } else if (strcmp(c, "get tx") == 0) {
    if (text[0] == '-' || (text[0] >= '0' && text[0] <= '9')) { f->tx = (int8_t)atoi(text); f->t_tx = nowb; }
  } else if (strcmp(c, "get repeat") == 0) {
    char lo[16];
    rcNorm(text, lo, sizeof(lo));
    if (strcmp(lo, "on") == 0) { f->repeat = 1; f->t_rep = nowb; }
    else if (strcmp(lo, "off") == 0) { f->repeat = 0; f->t_rep = nowb; }
  } else if (strcmp(c, "ver") == 0) {
    snprintf(f->ver, sizeof(f->ver), "%s", text);
    f->t_ver = nowb;
  } else if (strcmp(c, "get radio") == 0) {
    snprintf(f->radio, sizeof(f->radio), "%s", text);
    f->t_radio = nowb;
  } else if (strcmp(c, "get name") == 0) {
    snprintf(f->name, sizeof(f->name), "%s", text);
    f->t_name = nowb;
  }
}

// does the route to a pass through via (compare each hop's hash with the first bytes of via's key)?
static bool pollRouteHasHop(const PollRep* a, const PollRep* via) {
  if (a->out_len == POLL_OUT_UNKNOWN || a == via) return false;
  int hsz = (a->out_len >> 6) + 1;
  int cnt = a->out_len & 63;
  for (int h = 0; h < cnt; h++) {
    if ((h + 1) * hsz > POLL_PATH_MAX) break;
    if (memcmp(&a->out_path[h * hsz], via->pub, (size_t)hsz) == 0) return true;
  }
  return false;
}

// the name of a sleeping repeater on r's route (it would not forward anything), or NULL
const char* MyMesh::pollRouteSleeper(const PollRep* r) {
  for (int i = 0; i < POLL_MAX_REPS; i++) {
    const PollRep* o = &poll_reps[i];
    if (o->used && o->asleep && pollRouteHasHop(r, o)) return o->name;
  }
  return NULL;
}

// the name of a repeater whose route goes through via (putting via to sleep cuts it off), or NULL
const char* MyMesh::pollRouteVia(const PollRep* via) {
  for (int i = 0; i < POLL_MAX_REPS; i++) {
    const PollRep* o = &poll_reps[i];
    if (o->used && pollRouteHasHop(o, via)) return o->name;
  }
  return NULL;
}

// ---- long replies ----
// "Tuna: ..." in up to 3 messages (fewer when the channel queue is nearly full). When text is left, the last message ends with
// [more, send !more Tuna] and the rest is held until '!more Tuna' (or until the next command to that repeater).
void MyMesh::rcSendBatch(int slot) {
  PollRep* r = &poll_reps[slot];
  const char* text = rc_held[slot];
  if (text == NULL) return;
  int len = rc_held_len[slot];
  int pos = rc_held_pos[slot];
  int prefix = (int)strlen(_prefs.node_name) + 2;
  if (prefix > 39) prefix = 39;
  int budget = CHAN_MSG_MAX - prefix - (int)strlen(r->name) - 2;
  if (budget < 30) budget = 30;
  char foot[CB_NAME_MAX_H + 24];
  int fl = snprintf(foot, sizeof(foot), " [more, send !more %s]", r->name);
  int room = CHAN_Q_MAX - (int)chan_q_n - 1;
  int cap = room < 3 ? room : 3;
  if (cap < 1) cap = 1;
  for (int i = 0; i < cap; i++) {
    char chunk[CHAN_MSG_MAX + 1];
    bool last_allowed = i == cap - 1;
    int bud = last_allowed ? budget - fl : budget;
    int n = rcNextChunk(text, len, &pos, bud, chunk);
    if (n == 0) break;
    int p2 = pos;
    while (p2 < len && (text[p2] == ' ' || text[p2] == '\n')) p2++;
    bool more = p2 < len;
    char msg[CHAN_MSG_MAX + 1];
    if (more && last_allowed) snprintf(msg, sizeof(msg), "%s: %s%s", r->name, chunk, foot);
    else snprintf(msg, sizeof(msg), "%s: %s", r->name, chunk);
    chanEnqueueSoon(msg);
    if (!more) { pos = len; break; }
  }
  rc_held_pos[slot] = (uint16_t)pos;
  if (pos >= len) {   // all sent
    free(rc_held[slot]);
    rc_held[slot] = NULL;
    rc_held_len[slot] = 0;
    rc_held_pos[slot] = 0;
  }
}

void MyMesh::rcPost(int slot, const char* text, uint16_t who) {
  (void)who;
  if (poll_reps == NULL || slot < 0 || slot >= POLL_MAX_REPS) return;
  if (rc_held[slot] != NULL) { free(rc_held[slot]); rc_held[slot] = NULL; }
  size_t l = strlen(text);
  if (l == 0) { text = "OK"; l = 2; }
  rc_held[slot] = (char*)malloc(l + 1);
  if (rc_held[slot] == NULL) {   // no memory: one message, cut
    char msg[CHAN_MSG_MAX + 1];
    snprintf(msg, sizeof(msg), "%s: %.100s", poll_reps[slot].name, text);
    chanEnqueueSoon(msg);
    return;
  }
  memcpy(rc_held[slot], text, l + 1);
  rc_held_len[slot] = (uint16_t)(l > 4000 ? 4000 : l);
  rc_held_pos[slot] = 0;
  rcSendBatch(slot);
}

void MyMesh::rcMore(int slot, uint16_t who) {
  (void)who;
  if (poll_reps == NULL || slot < 0 || slot >= POLL_MAX_REPS || !poll_reps[slot].used) return;
  if (rc_held[slot] == NULL) {
    char msg[CHAN_MSG_MAX + 1];
    snprintf(msg, sizeof(msg), "%s: nothing more", poll_reps[slot].name);
    chanEnqueueSoon(msg);
    return;
  }
  rcSendBatch(slot);
}

// ---- the end of a job ----
void MyMesh::rjFinish(PollRep* r, int result, const char* text) {
  int slot = (int)(r - poll_reps);
  RemoteJob job = rj_cur;   // (kept: rj_cur is free for the next job from here on)
  r->state = PS_IDLE;
  r->pend = 0;
  r->manual = 0;
  r->session = 0;
  rj_cur.used = 0;
  if (poll_cur == slot) poll_cur = -1;
  poll_gap_on = true;   // the next scheduled poll waits a little
  poll_gap_until = futureMillis(POLL_GAP_MS / 4);
  uint32_t nowb = cmdbotNow();
  char msg[CHAN_MSG_MAX + 1];
  char clean[RC_CLI_MAX * 2 + 8];
  clean[0] = 0;
  if (text != NULL) rcCleanReply(text, clean, sizeof(clean));
  bool sw = job.deliver == RD_SLEEP || job.deliver == RD_WAKE || job.deliver == RD_AUTOWAKE;
  if (sw) {
    rjSleepDone(r, job, result, clean);
    return;
  }
  if (result == RJ_OK) {
    if (job.who) cvDone(job.who, nowb);
    if (job.kind == PJ_CLI && clean[0]) rjLearn(r, job.cli, clean);
    if (job.deliver == RD_CONV) {
      char t[CHAN_MSG_MAX];
      if (convSavedAdded(r, job.topic, true, t, sizeof(t))) {
        chanEnqueueSoon(t);
        return;
      }
    }
    if (job.kind == PJ_CLI) {
      char lab[RC_CLI_MAX * 2 + 40];
      if (strncmp(job.cli, "get ", 4) == 0 && clean[0]) {   // "get tx" answers "22": say which setting it is
        snprintf(lab, sizeof(lab), "%s %s", job.cli + 4, clean);
        rcPost(slot, lab, job.who);
      } else {
        rcPost(slot, clean[0] ? clean : "OK", job.who);
      }
    } else {   // a guest status / telemetry answer with nothing the question needs
      snprintf(msg, sizeof(msg), "%s: nothing about that in the status", r->name);
      chanEnqueueSoon(msg);
    }
    return;
  }
  bool write = job.kind == PJ_CLI && rcClassify(job.cli) == RC_WRITE;
  const char* ask = job.who ? (write && result == RJ_SENT_NOREPLY ? " Check, or send again?" : " Try again?") : "";
  switch (result) {
    case RJ_NOREPLY: {
      const char* sl = pollRouteSleeper(r);
      snprintf(msg, sizeof(msg), "%s: no reply after %d tries (%s)%s%s%s%s", r->name, POLL_TRIES,
               r->has_pw ? "admin login failed, or out of range" : "out of range, or asleep",
               sl ? ", route goes through sleeping " : "", sl ? sl : "", ".", ask);
      break;
    }
    case RJ_SENT_NOREPLY:
      if (write) snprintf(msg, sizeof(msg), "%s: sent, no reply. It may have worked.%s", r->name, ask);
      else snprintf(msg, sizeof(msg), "%s: no reply.%s", r->name, ask);
      break;
    case RJ_NOT_ADMIN:
      snprintf(msg, sizeof(msg), "%s: logged in, but not as admin: the stored password is a guest one", r->name);
      ask = "";
      break;
    default:
      snprintf(msg, sizeof(msg), "%s: needs the admin password, add it with !add <key> <password>", r->name);
      ask = "";
      break;
  }
  if (job.who && ask[0]) cvFailed(job.who, result == RJ_SENT_NOREPLY, nowb);
  chanEnqueueSoon(msg);
}

// the end of a sleep ('set repeat off'), a wake ('set repeat on') or an automatic wake, with its read-back
void MyMesh::rjSleepDone(PollRep* r, const RemoteJob& job, int result, const char* text) {
  char msg[CHAN_MSG_MAX + 1];
  uint32_t nowb = cmdbotNow();
  uint32_t rtc = getRTCClock()->getCurrentTime();
  bool to_sleep = job.deliver == RD_SLEEP;
  if (job.deliver == RD_AUTOWAKE) r->wake_busy = 0;
  if (result == RJ_OK) {
    char lo[24];
    rcNorm(text, lo, sizeof(lo));
    bool is_off = strcmp(lo, "off") == 0 || strncmp(lo, "off ", 4) == 0;   // (whole words: "error: bad option" is not an "on")
    bool is_on = strcmp(lo, "on") == 0 || strncmp(lo, "on ", 3) == 0;
    if (job.step == 0 && !is_off && !is_on) {   // the first reply was not an OK: say what the repeater said
      snprintf(msg, sizeof(msg), "%s: %s", r->name, text[0] ? text : "no OK");
      if (job.who) cvFailed(job.who, false, nowb);
      chanEnqueueSoon(msg);
      return;
    }
    if (to_sleep ? is_off : is_on) {
      if (job.who) cvDone(job.who, nowb);
      r->facts.repeat = is_on ? 1 : 0;
      r->facts.t_rep = nowb;
      if (to_sleep) {
        r->asleep = 1;
        r->wake_tries = 0;
        r->wake_busy = 0;
        r->wake_next_ms = 0;
        r->wake_who = job.who;
        r->wake_rtc = (job.minutes && rtc >= CLOCK_VALID_AFTER) ? rtc + job.minutes * 60UL : 0;
        const char* via = pollRouteVia(r);
        if (job.minutes && r->wake_rtc) {
          uint32_t local = r->wake_rtc + BRISBANE_UTC_OFFSET_SECS;
          snprintf(msg, sizeof(msg), "%s is asleep until %02u:%02u%s%s", r->name, (unsigned)((local % 86400UL) / 3600), (unsigned)((local % 3600) / 60),
                   via ? ". Note: the route to " : "", via ? via : "");
        } else {
          snprintf(msg, sizeof(msg), "%s is asleep until you wake it (!wake %s)%s%s", r->name, r->name, via ? ". Note: the route to " : "", via ? via : "");
        }
        if (via && strlen(msg) + 24 < sizeof(msg)) strcat(msg, " goes through it");
      } else {
        r->asleep = 0;
        r->wake_rtc = 0;
        r->wake_tries = 0;
        snprintf(msg, sizeof(msg), job.deliver == RD_AUTOWAKE ? "%s woke up" : "%s is awake", r->name);
      }
      chanEnqueueSoon(msg);
      return;
    }
    // the read-back says it did not change
    snprintf(msg, sizeof(msg), "%s: repeat is %s, not %s", r->name, is_on ? "on" : "off", to_sleep ? "off" : "on");
    result = RJ_SENT_NOREPLY;   // handled like a failure below (without a second message)
    if (job.who) cvFailed(job.who, false, nowb);
    chanEnqueueSoon(msg);
    if (job.deliver == RD_AUTOWAKE) { r->wake_tries++; r->wake_next_ms = futureMillis(600000UL); }
    return;
  }
  // failures
  if (job.deliver == RD_AUTOWAKE) {
    r->wake_tries++;
    if (r->wake_tries == 1) {
      snprintf(msg, sizeof(msg), "%s didn't wake, trying again every 10 minutes", r->name);
      chanEnqueueSoon(msg);
    }
    if (r->wake_tries >= 10) {   // 10 tries made: ask (a 'yes' makes another 10)
      r->wake_next_ms = 0;
      snprintf(msg, sizeof(msg), "%s didn't wake after %d tries. Try again?", r->name, (int)r->wake_tries);
      chanEnqueueSoon(msg);
      if (job.who) {
        CvMem* m = cvPerson(job.who, nowb, true);
        memset(&m->last, 0, sizeof(m->last));
        m->last.kind = CV_WAKE;
        m->last.nrep = 1;
        m->last.rep[0] = (int16_t)(r - poll_reps);
        m->state = CVS_FAILED;
        m->state_at = nowb;
      }
    } else {
      r->wake_next_ms = futureMillis(600000UL);   // 10 minutes
      if (r->wake_next_ms == 0) r->wake_next_ms = 1;
    }
    return;
  }
  const char* why = result == RJ_NOREPLY ? "no reply" : result == RJ_SENT_NOREPLY ? "sent, no reply, it may have worked" : result == RJ_NOT_ADMIN ? "the stored password is only a guest one" : "needs the admin password";
  const char* sl = result == RJ_NOREPLY ? pollRouteSleeper(r) : NULL;
  snprintf(msg, sizeof(msg), "%s: %s%s%s.%s", r->name, why, sl ? ", route goes through sleeping " : "", sl ? sl : "",
           (job.who && (result == RJ_NOREPLY || result == RJ_SENT_NOREPLY)) ? " Try again?" : "");
  if (job.who && (result == RJ_NOREPLY || result == RJ_SENT_NOREPLY)) cvFailed(job.who, result == RJ_SENT_NOREPLY, nowb);
  chanEnqueueSoon(msg);
}

// a repeater that was put to sleep and whose time is up: queue its wake (every 10 minutes after a failure, up to 10 times)
void MyMesh::wakeService(uint32_t rtc) {
  if (poll_reps == NULL || sleeping || rtc < CLOCK_VALID_AFTER) return;
  for (int i = 0; i < POLL_MAX_REPS; i++) {
    PollRep* r = &poll_reps[i];
    if (!r->used || !r->asleep || r->wake_busy || r->wake_rtc == 0 || rtc < r->wake_rtc) continue;
    if (r->wake_tries >= 10) continue;   // gave up and asked
    if (r->wake_next_ms != 0 && !millisHasNowPassed(r->wake_next_ms)) continue;
    if (rjEnqueue(i, PJ_CLI, RD_AUTOWAKE, 0, r->wake_who, "set repeat on", 0, NULL, 0)) r->wake_busy = 1;
  }
}

// ---- names the conversation bot knows: the added repeaters (index = their slot, so an index never moves) and then the ledger ----
static_assert(POLL_MAX_REPS + CB_MAX <= CV_NAMES_MAX, "the conversation bot's name table is too small");
static char cv_nb[POLL_MAX_REPS + CB_MAX][CB_NAME_MAX + 1];
static const char* cv_np[POLL_MAX_REPS + CB_MAX];
static uint8_t cv_nf[POLL_MAX_REPS + CB_MAX];

int MyMesh::convBuildNames() {
  for (int i = 0; i < POLL_MAX_REPS; i++) {
    cv_nb[i][0] = 0;
    cv_nf[i] = 0;
    if (poll_reps != NULL && poll_reps[i].used) {
      snprintf(cv_nb[i], sizeof(cv_nb[i]), "%.31s", poll_reps[i].name);
      pollTrimName(cv_nb[i]);
      cv_nf[i] = CVF_ADDED;
    }
    cv_np[i] = cv_nb[i];
  }
  for (int j = 0; j < CB_MAX; j++) {
    int k = POLL_MAX_REPS + j;
    cv_nb[k][0] = 0;
    cv_nf[k] = 0;
    if (g_cb[j].name[0] != 0) {
      snprintf(cv_nb[k], sizeof(cv_nb[k]), "%.31s", g_cb[j].name);
      pollTrimName(cv_nb[k]);
      cv_nf[k] = CVF_TRAIL;
    }
    cv_np[k] = cv_nb[k];
  }
  return POLL_MAX_REPS + CB_MAX;
}

static void convAge(char* out, size_t n, uint32_t nowb, uint32_t t) {   // " (40m ago)" for a value learned at t (seconds since boot)
  out[0] = 0;
  if (t == 0 || nowb < t) return;
  uint32_t d = nowb - t;
  if (d < 90) return;   // just now
  char a[16];
  if (d >= 86400) snprintf(a, sizeof(a), "%ud", (unsigned)(d / 86400));
  else if (d >= 3600) snprintf(a, sizeof(a), "%uh", (unsigned)(d / 3600));
  else snprintf(a, sizeof(a), "%um", (unsigned)(d / 60));
  snprintf(out, n, " (%s ago)", a);
}

// What is known about an added repeater for a topic. fresh = it has just been fetched (no age shown). False = nothing known.
bool MyMesh::convSavedAdded(PollRep* r, int topic, bool fresh, char* out, int cap) {
  uint32_t nowb = cmdbotNow();
  uint32_t rtc = getRTCClock()->getCurrentTime();
  const PollFacts* f = &r->facts;
  char age[20], v[24];
  age[0] = 0;
  switch (topic) {
    case CT_BATT:
      if (f->t_batt == 0) return false;
      rcFmtVolts(v, sizeof(v), f->batt_mv);
      if (!fresh) convAge(age, sizeof(age), nowb, f->t_batt);
      snprintf(out, (size_t)cap, "%s battery %s%s", r->name, v, age);
      return true;
    case CT_TEMP:
      if (f->t_temp == 0 || f->temp10 == POLL_NO_TEMP) return false;
      if (!fresh) convAge(age, sizeof(age), nowb, f->t_temp);
      snprintf(out, (size_t)cap, "%s temperature %d.%dC%s", r->name, f->temp10 / 10, abs(f->temp10 % 10), age);
      return true;
    case CT_TX:
      if (f->t_tx == 0) return false;
      if (!fresh) convAge(age, sizeof(age), nowb, f->t_tx);
      snprintf(out, (size_t)cap, "%s TX power %d dBm%s", r->name, (int)f->tx, age);
      return true;
    case CT_UP: {
      if (f->t_up == 0) return false;
      char up[16];
      rcFmtUptime(up, sizeof(up), f->up_s + (nowb - f->t_up));
      snprintf(out, (size_t)cap, "%s has been up %s", r->name, up);
      return true;
    }
    case CT_VER:
      if (f->t_ver == 0) return false;
      if (!fresh) convAge(age, sizeof(age), nowb, f->t_ver);
      snprintf(out, (size_t)cap, "%s firmware %s%s", r->name, f->ver, age);
      return true;
    case CT_NAME:
      if (f->t_name == 0) return false;
      snprintf(out, (size_t)cap, "%s is called %s", r->name, f->name);
      return true;
    case CT_RADIO:
      if (f->t_radio == 0) return false;
      snprintf(out, (size_t)cap, "%s radio %s (freq, bw, sf, cr)", r->name, f->radio);
      return true;
    case CT_NOISE:
      if (f->t_stat == 0) return false;
      if (!fresh) convAge(age, sizeof(age), nowb, f->t_stat);
      snprintf(out, (size_t)cap, "%s noise floor %d dBm%s", r->name, (int)f->noise, age);
      return true;
    case CT_SLEEPST:
      if (r->asleep) {
        if (r->wake_rtc && rtc >= CLOCK_VALID_AFTER) {
          uint32_t local = r->wake_rtc + BRISBANE_UTC_OFFSET_SECS;
          snprintf(out, (size_t)cap, "%s is asleep (repeat off), wakes at %02u:%02u", r->name, (unsigned)((local % 86400UL) / 3600), (unsigned)((local % 3600) / 60));
        } else {
          snprintf(out, (size_t)cap, "%s is asleep (repeat off) until you wake it", r->name);
        }
        return true;
      }
      if (f->t_rep == 0 || f->repeat < 0) return false;
      if (!fresh) convAge(age, sizeof(age), nowb, f->t_rep);
      snprintf(out, (size_t)cap, "%s is %s%s", r->name, f->repeat ? "awake (repeat on)" : "not repeating (repeat off)", age);
      return true;
    case CT_HEARD: {
      char a[12];
      pollAgeStr(a, sizeof(a), rtc, r->last_adv, CLOCK_VALID_AFTER);
      char b[12];
      pollAgeStr(b, sizeof(b), rtc, r->last_ok, CLOCK_VALID_AFTER);
      if (!a[0] && !b[0]) return false;
      snprintf(out, (size_t)cap, "%s: advert heard %s%s, last poll %s%s", r->name, a[0] ? a : "never", a[0] ? " ago" : "", b[0] ? b : "never", b[0] ? " ago" : "");
      return true;
    }
    case CT_HOPS:
      if (r->hops == 0xFF) return false;
      snprintf(out, (size_t)cap, "%s is %u hop%s away%s", r->name, (unsigned)r->hops, r->hops == 1 ? "" : "s", r->out_len == POLL_OUT_UNKNOWN ? " (no route stored)" : "");
      return true;
    case CT_STATUS: {
      if (f->t_batt == 0 && f->t_up == 0 && !r->asleep) return false;
      char b2[100];
      b2[0] = 0;
      if (f->t_batt) { rcFmtVolts(v, sizeof(v), f->batt_mv); snprintf(b2, sizeof(b2), "%s", v); }
      if (f->t_up) {
        char up[16];
        rcFmtUptime(up, sizeof(up), f->up_s + (nowb - f->t_up));
        size_t l = strlen(b2);
        snprintf(b2 + l, sizeof(b2) - l, "%sup %s", l ? ", " : "", up);
      }
      if (f->t_temp && f->temp10 != POLL_NO_TEMP) {
        size_t l = strlen(b2);
        snprintf(b2 + l, sizeof(b2) - l, "%s%d.%dC", l ? ", " : "", f->temp10 / 10, abs(f->temp10 % 10));
      }
      if (f->t_stat) {
        size_t l = strlen(b2);
        snprintf(b2 + l, sizeof(b2) - l, "%snoise %d dBm", l ? ", " : "", (int)f->noise);
      }
      if (r->asleep) {
        size_t l = strlen(b2);
        snprintf(b2 + l, sizeof(b2) - l, "%sasleep", l ? ", " : "");
      }
      uint32_t t = f->t_batt ? f->t_batt : f->t_up;
      if (!fresh) convAge(age, sizeof(age), nowb, t);
      snprintf(out, (size_t)cap, "%s: %s%s", r->name, b2, age);
      return true;
    }
    default: return false;
  }
}

// the same for a trailbot repeater, from the command channel ledger
bool MyMesh::convSavedTrail(const char* name, int topic, char* out, int cap) {
  CbRep* c = cbFind(name);
  if (c == NULL) return false;
  uint32_t nowb = cmdbotNow();
  char age[20], v[24];
  switch (topic) {
    case CT_BATT:
      if (!(c->flags & CBF_BATT)) return false;
      rcFmtVolts(v, sizeof(v), c->mv);
      convAge(age, sizeof(age), nowb, c->t_batt);
      snprintf(out, (size_t)cap, "%s battery %s%s%s", name, (c->flags & CBF_APPROX) ? "~" : "", v, age);
      return true;
    case CT_TEMP:
      if (!(c->flags & CBF_TEMP)) return false;
      convAge(age, sizeof(age), nowb, c->t_temp);
      snprintf(out, (size_t)cap, "%s temperature %d.%dC%s", name, c->temp10 / 10, abs(c->temp10 % 10), age);
      return true;
    case CT_TX:
      if (!(c->flags & CBF_TX)) return false;
      convAge(age, sizeof(age), nowb, c->t_tx);
      snprintf(out, (size_t)cap, "%s TX power %d dBm%s", name, (int)c->tx, age);
      return true;
    case CT_NEIGH:
      if (!(c->flags & CBF_NEIGH)) return false;
      convAge(age, sizeof(age), nowb, c->t_neigh);
      snprintf(out, (size_t)cap, "%s has %u neighbour%s%s", name, (unsigned)c->neigh, c->neigh == 1 ? "" : "s", age);
      return true;
    case CT_SLEEPST: {
      uint32_t wi, since;
      int st = cbSleepState(c, nowb, &wi, &since);
      if (st == 0) return false;
      if (st == 1) snprintf(out, (size_t)cap, "%s is awake", name);
      else snprintf(out, (size_t)cap, "%s is asleep, wakes in %um", name, (unsigned)(wi / 60));
      return true;
    }
    case CT_STATUS: {
      char b2[110];
      b2[0] = 0;
      if (c->flags & CBF_BATT) { rcFmtVolts(v, sizeof(v), c->mv); snprintf(b2, sizeof(b2), "%s%s", (c->flags & CBF_APPROX) ? "~" : "", v); }
      if (c->flags & CBF_TEMP) { size_t l = strlen(b2); snprintf(b2 + l, sizeof(b2) - l, "%s%d.%dC", l ? ", " : "", c->temp10 / 10, abs(c->temp10 % 10)); }
      if (c->flags & CBF_NEIGH) { size_t l = strlen(b2); snprintf(b2 + l, sizeof(b2) - l, "%s%u neighbours", l ? ", " : "", (unsigned)c->neigh); }
      uint32_t wi, since;
      if (cbSleepState(c, nowb, &wi, &since) == 2) { size_t l = strlen(b2); snprintf(b2 + l, sizeof(b2) - l, "%sasleep, wakes in %um", l ? ", " : "", (unsigned)(wi / 60)); }
      if (b2[0] == 0) return false;
      convAge(age, sizeof(age), nowb, c->t_batt ? c->t_batt : c->heard);
      snprintf(out, (size_t)cap, "%s: %s%s", name, b2, age);
      return true;
    }
    default: return false;
  }
}

// ask a trailbot repeater on the command channel: <status Name>. For the values the ledger learns (battery, temperature, TX power,
// neighbours) the bot waits for the ledger to change and answers from it; for other things the repeater's own answer is in the
// channel anyway.
void MyMesh::trailAsk(uint16_t who, int topic, const char* name, const uint8_t* id, int idlen) {
  if (!chan_key_set) { chanEnqueueSoon("No command channel key set"); return; }
  const char* cmd = NULL;
  char idc[24];
  bool watch = false;
  switch (topic) {
    case CT_BATT: case CT_TEMP: case CT_STATUS: case CT_SLEEPST: cmd = "status"; watch = true; break;
    case CT_TX: cmd = "get tx"; watch = true; break;
    case CT_NEIGH: cmd = "neighbors summary"; watch = true; break;
    case CT_VER: cmd = "ver"; break;
    case CT_CLOCK: cmd = "clock"; break;
    case CT_UP: cmd = "stats-core"; break;
    case CT_NOISE: cmd = "stats-radio"; break;
    case CT_PKTS: cmd = "stats-packets"; break;
    case CT_SNR:
      if (idlen > 0) {
        int n = snprintf(idc, sizeof(idc), "snr ");
        for (int i = 0; i < idlen && n < 20; i++) n += snprintf(idc + n, sizeof(idc) - (size_t)n, "%02X", id[i]);
        cmd = idc;
      }
      break;
    default: break;
  }
  char msg[CHAN_MSG_MAX + 1];
  if (cmd == NULL) {
    snprintf(msg, sizeof(msg), "%s is a trailbot repeater: I can ask it about battery, temperature, TX power, neighbours, version, uptime, clock, snr. Add it with !add <key> <password> for more", name);
    chanEnqueueSoon(msg);
    return;
  }
  if (tfetch.on) { chanEnqueueSoon("Still waiting for another repeater, try again in a moment"); return; }
  if (!clockCmdOk()) return;   // (it tells the channel why)
  snprintf(msg, sizeof(msg), "<%s %s>", cmd, name);
  if (strcmp(cmd, "get tx") == 0) cbCommand(&msg[1], cmdbotNow());   // the bot cannot hear its own post: it opens the TX power window itself
  chanEnqueueSoon(msg);
  CbRep* c = cbFind(name);
  if (watch) {
    memset(&tfetch, 0, sizeof(tfetch));
    tfetch.on = 1;
    tfetch.who = who;
    tfetch.topic = (uint8_t)topic;
    snprintf(tfetch.name, sizeof(tfetch.name), "%s", name);
    tfetch.before = c ? (topic == CT_TX ? c->t_tx : topic == CT_NEIGH ? c->t_neigh : topic == CT_TEMP ? c->t_temp : c->t_batt) : 0;
    tfetch.deadline_ms = futureMillis(40000UL);
  } else {
    snprintf(msg, sizeof(msg), "Asked %s (%s): its answer will appear here", name, cmd);
    chanEnqueueSoon(msg);
  }
}

// The live command for a topic. kind = PJ_CLI (needs admin) / PJ_STATUS / PJ_TELEM. Returns false when only an admin login can do it.
static bool convLiveCmd(int topic, const CvIntent& in, bool admin, uint8_t* kind, const char** cli) {
  *kind = PJ_CLI;
  *cli = "";
  switch (topic) {
    case CT_BATT: case CT_UP: case CT_STATUS:
      if (admin) { *cli = "stats-core"; return true; }
      *kind = PJ_STATUS;
      return true;
    case CT_NOISE:
      if (admin) { *cli = "stats-radio"; return true; }
      *kind = PJ_STATUS;
      return true;
    case CT_TEMP: *kind = PJ_TELEM; return true;
    case CT_TX: *cli = "get tx"; return admin;
    case CT_VER: *cli = "ver"; return admin;
    case CT_CLOCK: *cli = "clock"; return admin;
    case CT_PKTS: *cli = "stats-packets"; return admin;
    case CT_BOARD: *cli = "board"; return admin;
    case CT_SLEEPST: *cli = "get repeat"; return admin;
    case CT_NAME: *cli = "get name"; return admin;
    case CT_RADIO: *cli = "get radio"; return admin;
    case CT_LOC: *cli = "get lat"; return admin;
    case CT_GET: *cli = in.cli; return admin;
    default: return false;
  }
}

void MyMesh::convAskFailed(uint16_t who, const char* name, bool no_reply, bool allow_retry) {
  (void)name;
  if (who && allow_retry) cvFailed(who, no_reply, cmdbotNow());
}

// one repeater, one question
void MyMesh::convReadOne(uint16_t who, const CvIntent& in, int idx) {
  char out[CHAN_MSG_MAX + 1];
  int topic = in.topic;
  if (idx >= POLL_MAX_REPS) {   // a trailbot repeater
    const char* name = cv_nb[idx];
    if (!in.live && convSavedTrail(name, topic, out, sizeof(out))) { chanEnqueueSoon(out); return; }
    trailAsk(who, topic, name, in.id, in.idlen);
    return;
  }
  if (poll_reps == NULL || idx < 0 || !poll_reps[idx].used) return;
  int slot = idx;
  PollRep* r = &poll_reps[slot];
  uint32_t now = getRTCClock()->getCurrentTime();
  int prefix = (int)strlen(_prefs.node_name) + 2;
  if (prefix > 39) prefix = 39;
  // the neighbour list and snr come from the poll
  if (topic == CT_NEIGH || (topic == CT_SNR && in.idlen > 0)) {
    if (!in.live && r->ok) {
      char age[12];
      pollAgeStr(age, sizeof(age), now, r->last_ok, CLOCK_VALID_AFTER);
      if (topic == CT_NEIGH) {
        char sum[CHAN_MSG_MAX];
        pollSummaryText(r, sum, sizeof(sum), CHAN_MSG_MAX - prefix - (int)strlen(r->name) - 24);
        snprintf(out, sizeof(out), "%s: %s%s%s%s", r->name, sum, age[0] ? " (polled " : "", age, age[0] ? " ago)" : "");
      } else {
        char txt[100];
        pollSnrText(r, in.id, in.idlen, now, CLOCK_VALID_AFTER, txt, sizeof(txt));
        snprintf(out, sizeof(out), "%s: %s", r->name, txt);
      }
      chanEnqueueSoon(out);
      return;
    }
    // live (or never polled): a poll, answered when it ends. A guest login is enough.
    if (r->has_pw && r->asleep == 0) { /* the poll uses the stored password too */ }
    poll_ask_who = who;
    poll_ask_slot = (int8_t)slot;
    poll_ask_topic = (uint8_t)topic;
    poll_ask_idlen = in.idlen;
    memcpy(poll_ask_id, in.id, 3);
    if (!pollQueueNow(slot)) {
      snprintf(out, sizeof(out), "%s: already polling", r->name);
      chanEnqueueSoon(out);
      poll_ask_slot = -1;
    }
    return;
  }
  if (topic == CT_SNR) topic = CT_STATUS;
  // saved data first, unless the person wants it fresh
  if (!in.live && topic != CT_GET && topic != CT_LOC && convSavedAdded(r, topic, false, out, sizeof(out))) {
    chanEnqueueSoon(out);
    return;
  }
  if (topic == CT_HEARD || topic == CT_HOPS) {   // nothing to fetch for these
    snprintf(out, sizeof(out), "%s: nothing known yet", r->name);
    chanEnqueueSoon(out);
    return;
  }
  // live
  uint8_t kind;
  const char* cli;
  bool admin = r->has_pw != 0;
  if (!convLiveCmd(topic, in, admin, &kind, &cli)) {
    snprintf(out, sizeof(out), "%s: that needs the admin password (add it with !add <key> <password>)", r->name);
    chanEnqueueSoon(out);
    return;
  }
  if (!rjEnqueue(slot, kind, RD_CONV, (uint8_t)topic, who, cli, 0, NULL, 0)) {
    chanEnqueueSoon("Too many requests waiting, try again in a minute");
    return;
  }
  if (topic == CT_LOC) rjEnqueue(slot, PJ_CLI, RD_RAW, CT_LOC, who, "get lon", 0, NULL, 0);   // the second half of a location
}

// a request the engine has made (or a confirmed change): carry it out
void MyMesh::convExecute(uint16_t who, const CvIntent& in) {
  switch (in.kind) {
    case CV_SAY:
      if (in.say[0]) chanEnqueueSoon(in.say);
      return;
    case CV_MORE:
      if (in.nrep >= 1 && in.rep[0] >= 0 && in.rep[0] < POLL_MAX_REPS) rcMore(in.rep[0], who);
      else chanEnqueueSoon("Nothing more to show");
      return;
    case CV_LATER:
      convScheduleLater(who, in);
      return;
    case CV_READ: {
      if (in.all) {
        chanEnqueueSoon("I can't ask every repeater live, it would flood the network. Ask without 'now' for saved data, or name up to 3");
        return;
      }
      convBuildNames();
      for (int k = 0; k < in.nrep && k < CV_REPS; k++) convReadOne(who, in, in.rep[k]);
      if (in.nrep >= 2 && in.compare && (in.topic == CT_BATT || in.topic == CT_TEMP)) {   // "is Tuna lower than Koala": which one
        // (the two answers above carry the numbers; the verdict is added from the saved values)
      }
      return;
    }
    case CV_CLI: case CV_SLEEP: case CV_WAKE: {
      if (in.nrep != 1 || in.rep[0] < 0 || in.rep[0] >= POLL_MAX_REPS || poll_reps == NULL || !poll_reps[in.rep[0]].used) {
        chanEnqueueSoon("That repeater isn't added");
        return;
      }
      int slot = in.rep[0];
      PollRep* r = &poll_reps[slot];
      char msg[CHAN_MSG_MAX + 1];
      if (in.kind == CV_SLEEP || in.kind == CV_WAKE) {
        if (!r->has_pw) {
          snprintf(msg, sizeof(msg), "%s: that needs the admin password (add it with !add <key> <password>)", r->name);
          chanEnqueueSoon(msg);
          return;
        }
        if (in.kind == CV_WAKE) { r->wake_tries = 0; r->wake_next_ms = 0; }
        if (!rjEnqueue(slot, PJ_CLI, in.kind == CV_SLEEP ? RD_SLEEP : RD_WAKE, 0, who, in.kind == CV_SLEEP ? "set repeat off" : "set repeat on", in.minutes, NULL, 0))
          chanEnqueueSoon("Too many requests waiting, try again in a minute");
        return;
      }
      // a CLI command: with a password it is sent as typed; as a guest only status, telemetry and neighbours work
      if (r->has_pw) {
        char canon[RC_CLI_MAX + 8];
        rcCanonCli(in.cli, canon, sizeof(canon));
        bool ok;
        if (strcmp(canon, "telemetry") == 0) {   // not a CLI command of the standard firmware: the telemetry request
          ok = rjEnqueue(slot, PJ_TELEM, RD_CONV, CT_TEMP, who, "", 0, NULL, 0);
        } else {
          if (strcmp(canon, "status") == 0 || strcmp(canon, "stats") == 0) snprintf(canon, sizeof(canon), "stats-core");
          ok = rjEnqueue(slot, PJ_CLI, RD_RAW, 0, who, canon, 0, NULL, 0);
        }
        if (!ok) chanEnqueueSoon("Too many requests waiting, try again in a minute");
        return;
      }
      int gk = rcGuestKind(in.cli);
      if (gk == RCG_NONE) {
        snprintf(msg, sizeof(msg), "%s: needs the admin password (add it with !add <key> <password>). As a guest I can do status, telemetry and neighbours", r->name);
        chanEnqueueSoon(msg);
        return;
      }
      CvIntent rd;
      memset(&rd, 0, sizeof(rd));
      rd.kind = CV_READ;
      rd.nrep = 1;
      rd.rep[0] = (int16_t)slot;
      rd.live = 1;
      rd.topic = gk == RCG_NEIGH ? CT_NEIGH : gk == RCG_TELEM ? CT_TEMP : CT_STATUS;
      convBuildNames();
      convReadOne(who, rd, slot);
      return;
    }
    default: return;
  }
}

// "try again later": held in RAM until it falls due. (Dropped, with a note, if the radio was asleep then.)
void MyMesh::convScheduleLater(uint16_t who, const CvIntent& in) {
  uint32_t rtc = getRTCClock()->getCurrentTime();
  char msg[CHAN_MSG_MAX + 1];
  if (rtc < CLOCK_VALID_AFTER) {
    chanEnqueueSoon("My clock isn't set, so I can't ask again later");
    return;
  }
  int use = -1;
  for (int i = 0; i < 4; i++) if (later_q[i].used == 0) { use = i; break; }
  if (use < 0) {
    for (int i = 0; i < 4; i++) if (later_q[i].used == 2) { use = i; break; }   // a dropped one that was never told about
  }
  if (use < 0) use = 0;
  later_q[use].used = 1;
  later_q[use].who = who;
  later_q[use].due_rtc = rtc + in.minutes * 60UL;
  later_q[use].in = in;
  uint32_t m = in.minutes;
  if (m >= 120 && m % 60 == 0) snprintf(msg, sizeof(msg), "OK, I'll ask again in %u hours", (unsigned)(m / 60));
  else if (m >= 90) snprintf(msg, sizeof(msg), "OK, I'll ask again in %uh%02um", (unsigned)(m / 60), (unsigned)(m % 60));
  else snprintf(msg, sizeof(msg), "OK, I'll ask again in %u minutes", (unsigned)m);
  chanEnqueueSoon(msg);
}

void MyMesh::convService() {
  uint32_t rtc = getRTCClock()->getCurrentTime();
  if (tfetch.on) {   // a trailbot repeater was asked: the ledger learns its answer
    CbRep* c = cbFind(tfetch.name);
    uint32_t t = 0;
    if (c) t = tfetch.topic == CT_TX ? c->t_tx : tfetch.topic == CT_NEIGH ? c->t_neigh : tfetch.topic == CT_TEMP ? c->t_temp : c->t_batt;
    char out[CHAN_MSG_MAX + 1];
    if (c != NULL && t != 0 && t != tfetch.before && convSavedTrail(tfetch.name, tfetch.topic, out, sizeof(out))) {
      chanEnqueueSoon(out);
      cvDone(tfetch.who, cmdbotNow());
      tfetch.on = 0;
    } else if (millisHasNowPassed(tfetch.deadline_ms)) {
      snprintf(out, sizeof(out), "%s: no reply. Try again?", tfetch.name);
      chanEnqueueSoon(out);
      cvFailed(tfetch.who, false, cmdbotNow());
      tfetch.on = 0;
    }
  }
  for (int i = 0; i < 4; i++) {   // retries that were asked for "later"
    LaterReq* L = &later_q[i];
    if (L->used != 1 || rtc < CLOCK_VALID_AFTER || rtc < L->due_rtc) continue;
    if (rtc - L->due_rtc > 120) {   // it fell due while the radio was asleep (or never got a turn): dropped, and the person is told
      L->used = 2;
      continue;
    }
    if (chan_q_n >= CHAN_Q_MAX - 2) continue;   // room for the answer first
    CvIntent in = L->in;
    in.kind = in.later_kind;
    in.live = 1;
    in.retry = 1;
    bool write = in.kind == CV_SLEEP || in.kind == CV_WAKE || (in.kind == CV_CLI && rcClassify(in.cli) == RC_WRITE);
    uint16_t who = L->who;
    L->used = 0;
    if (write && in.noreply) {   // it was sent and may have worked: a reminder, not a second send
      char msg[CHAN_MSG_MAX + 1];
      convBuildNames();
      int k = in.nrep ? in.rep[0] : -1;
      snprintf(msg, sizeof(msg), "Reminder: %s was sent to %s with no reply. Check it with: !get <setting> %s", in.kind == CV_CLI ? in.cli : (in.kind == CV_SLEEP ? "sleep" : "wake"),
               (k >= 0 && k < POLL_MAX_REPS + CB_MAX) ? cv_nb[k] : "it", (k >= 0 && k < POLL_MAX_REPS + CB_MAX) ? cv_nb[k] : "<name>");
      chanEnqueueSoon(msg);
      continue;
    }
    in.confirmed = 1;
    convExecute(who, in);
  }
}

// "!<sentence>" or "!<cli command> <name>": the raw form first (a CLI command ending in the name of an added repeater), then the
// conversation engine. False = not for this bot (the ledger bot may know it).
bool MyMesh::convHear(const char* body, uint16_t who, bool raw_form) {
  (void)raw_form;
  int nn = convBuildNames();
  uint32_t nowb = cmdbotNow();
  uint32_t rtc = getRTCClock()->getCurrentTime();
  int mod = rtc < CLOCK_VALID_AFTER ? -1 : (int)(((rtc + BRISBANE_UTC_OFFSET_SECS) % 86400UL) / 60);
  for (int i = 0; i < 4; i++) {   // a retry that was dropped because the radio was asleep: say so before anything else
    if (later_q[i].used == 2 && later_q[i].who == who) {
      char msg[CHAN_MSG_MAX + 1];
      int k = later_q[i].in.nrep ? later_q[i].in.rep[0] : -1;
      snprintf(msg, sizeof(msg), "I dropped the retry for %s because I was asleep", (k >= 0 && k < nn && cv_nb[k][0]) ? cv_nb[k] : "that repeater");
      chanEnqueueSoon(msg);
      later_q[i].used = 0;
    }
  }
  CvIntent out;
  if (rcIsCliWord(body)) {
    char cmd[RC_CLI_MAX + 1], tgt[44];
    int k = rcSplitTarget(body, rcTargetThunk, this, cmd, sizeof(cmd), tgt, sizeof(tgt));
    if (k > 0 && rcIsCliWord(cmd)) {
      int slot = pollFindTarget(tgt);
      if (slot >= 0) {
        char canon[RC_CLI_MAX + 8], low[RC_CLI_MAX + 8];
        rcCanonCli(cmd, canon, sizeof(canon));
        rcNorm(canon, low, sizeof(low));
        CvIntent in;
        memset(&in, 0, sizeof(in));
        in.nrep = 1;
        in.rep[0] = (int16_t)slot;
        in.live = 1;
        if (strcmp(low, "set repeat off") == 0) in.kind = CV_SLEEP;       // the same as a sleep with no end time
        else if (strcmp(low, "set repeat on") == 0) in.kind = CV_WAKE;
        else { in.kind = CV_CLI; snprintf(in.cli, sizeof(in.cli), "%s", canon); }
        cvInject(who, &in, cv_np, cv_nf, nn, nowb, &out);   // a change asks for "yes" first, a read runs at once
        convExecute(who, out);
        return true;
      }
    }
  }
  if (cvHear(who, body, cv_np, cv_nf, nn, nowb, mod, &out)) {
    if (out.kind == CV_READ && out.all && out.nrep == 0 && !out.live) return false;   // saved data for everyone: the ledger bot answers
    convExecute(who, out);
    return true;
  }
  return false;
}

// ---------------------- the clock guard (ClockGuard.h, DriftClock.h) ----------------------
// The bot stamps the <...> commands it relays with its clock, and the repeaters copy a clock that is more than 5 minutes ahead and
// ignore commands that are not newer than the last one they took. So: (1) any '!' or <...> message YOU send on the command channel
// corrects the bot's clock (to its stamp + 1 s: never ahead), small errors at once, a big step back after a second message agrees;
// (2) the drift (how fast the clock runs) is learned from your messages 6+ hours apart and taken
// off in software; (3) relays are only sent when the clock was checked in the last 6 h (24 h once the drift is known) and is past
// the stamp of the last command sent.

static void clockAgeText(char* out, size_t n, uint32_t s) {   // 40s, 5m, 3h, 2d
  if (s < 120) snprintf(out, n, "%us", (unsigned)s);
  else if (s < 7200) snprintf(out, n, "%um", (unsigned)(s / 60));
  else if (s < 172800UL) snprintf(out, n, "%uh", (unsigned)(s / 3600));
  else snprintf(out, n, "%ud", (unsigned)(s / 86400UL));
}

void MyMesh::clockSaveLoad(bool save) {
  if (_fs == NULL) return;
  if (save) {
    char b[32];
    snprintf(b, sizeof(b), "%ld\n%d\n", (long)(drift ? drift->ppm() : 0), (int)clk.have_est);
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
    _fs->remove(CLOCK_FILE);
    File f = _fs->open(CLOCK_FILE, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
    File f = _fs->open(CLOCK_FILE, "w");
#else
    File f = _fs->open(CLOCK_FILE, "w", true);
#endif
    if (f) {
      f.write((const uint8_t*)b, strlen(b));
      f.close();
    }
    return;
  }
  if (!_fs->exists(CLOCK_FILE)) return;
#if defined(RP2040_PLATFORM)
  File f = _fs->open(CLOCK_FILE, "r");
#else
  File f = _fs->open(CLOCK_FILE);
#endif
  if (!f) return;
  char b[32];
  int n = f.read((uint8_t*)b, sizeof(b) - 1);
  f.close();
  if (n <= 0) return;
  b[n] = 0;
  long ppm = atol(b);
  const char* nl = strchr(b, '\n');
  if (ppm > CLK_MAX_PPM || ppm < -CLK_MAX_PPM) return;
  if (drift != NULL) drift->setPpm((int32_t)ppm);
  clk.have_est = (nl != NULL && atoi(nl + 1) != 0) ? 1 : 0;
}

// May a <...> command be posted now? The clock must have been checked recently and be past the stamp of the last command posted.
// Every place that posts one (the relay, a live request to a trailbot repeater, '!sleep cycle off') asks. If not: one note an hour.
bool MyMesh::clockCmdOk() {
  uint32_t now = getRTCClock()->getCurrentTime();
  if (now < CLOCK_VALID_AFTER) return false;   // (the callers say their own thing about an unset clock)
  uint32_t age;
  if (!clkRelayOk(&clk, now, &age)) { clockGuardNote(false, age); return false; }
  if (now <= last_cmd_post_ts) { clockGuardNote(true, 0); return false; }
  return true;
}

// an unusable clock holds the relay back: one note an hour on the command channel
void MyMesh::clockGuardNote(bool catching_up, uint32_t age) {
  if (!millisHasNowPassed(clk_note_ms)) return;
  clk_note_ms = futureMillis(3600000UL);
  if (clk_note_ms == 0) clk_note_ms = 1;
  char msg[CHAN_MSG_MAX + 1];
  if (catching_up) {
    snprintf(msg, sizeof(msg), "Relay waits: my clock was just corrected and is catching up. Try again in a minute");
  } else if (age == 0) {
    snprintf(msg, sizeof(msg), "Relay held: my clock hasn't been checked since boot. Send any ! message to check it");
  } else {
    char a[12];
    clockAgeText(a, sizeof(a), age);
    snprintf(msg, sizeof(msg), "Relay held: my clock wasn't checked for %s. Send any ! message to check it", a);
  }
  chanEnqueueSoon(msg);
}

// carry out what clkConsider decided
void MyMesh::clockApply(int r, uint32_t set_to, int32_t dp, uint32_t now, int32_t err) {
  char msg[CHAN_MSG_MAX + 1];
  if (r == CLK_STEP) {
    bool was_unset = now < CLOCK_VALID_AFTER;
    getRTCClock()->setCurrentTime(set_to);   // (DriftClock: the correction starts again from here)
    if (was_unset) {
      chanClockNotice(0, true, false);
    } else {
      char a[12];
      clockAgeText(a, sizeof(a), (uint32_t)abs(err));
      snprintf(msg, sizeof(msg), "Clock was %s %s, corrected", a, err > 0 ? "ahead" : "behind");
      chanEnqueueSoon(msg);
    }
  }
  if (dp != 0 && drift != NULL) {
    drift->addPpm(dp);
    clockSaveLoad(true);
    snprintf(msg, sizeof(msg), "Clock drift learned: %+ld ppm (%+ld)", (long)drift->ppm(), (long)dp);
    chanEnqueueSoon(msg);
  }
}

// Every message on the command channel, before anything else reads it. Only YOUR '!' and <...> messages count: not the bot's own,
// not a repeater's (its clock is no reference), not a replay, not from before 1 Jan 2026.
void MyMesh::clockFix(const char* text, uint32_t ts) {
  if (drift == NULL) return;
  const char* body = strstr(text, ": ");
  if (body == NULL) return;
  int nl = (int)(body - text);
  body += 2;
  while (*body == ' ') body++;
  int n = (int)strlen(body);
  while (n > 0 && body[n - 1] == ' ') n--;
  bool bang = n >= 2 && body[0] == '!';
  bool cmd = n >= 5 && body[0] == '<' && body[n - 1] == '>';
  if (!bang && !cmd) return;
  if (nl == (int)strlen(_prefs.node_name) && strncmp(text, _prefs.node_name, (size_t)nl) == 0) return;   // our own post
  char nm[CB_NAME_MAX + 1];
  int k = nl < CB_NAME_MAX ? nl : CB_NAME_MAX;
  memcpy(nm, text, (size_t)k);
  nm[k] = 0;
  if (cbFind(nm) != NULL) return;   // a trailbot repeater's post
  if (ts <= last_clk_ts || ts < CLOCK_VALID_AFTER) return;
  uint32_t now = getRTCClock()->getCurrentTime();
  bool unset = now < CLOCK_VALID_AFTER;
  if (cmd && (unset || ts > now + CLOCK_SYNC_MARGIN_S)) return;   // a big step forward on a <...> message is item 44's (it tells the channel, then records the check)
  last_clk_ts = ts;
  uint32_t set_to;
  int32_t dp, err;
  int r = clkConsider(&clk, now, ts + CLK_MSG_DELAY_S, false, &set_to, &dp, &err);
  clockApply(r, set_to, dp, now, err);
}

// "!clock" (status), "!clock drift <ppm>" (positive = the clock runs fast), "!clock drift 0", "!clock reset"
bool MyMesh::clockCommand(const char* args) {
  while (*args == ' ') args++;
  char msg[CHAN_MSG_MAX + 1];
  if (drift == NULL) { chanEnqueueSoon("Clock correction isn't built into this firmware"); return true; }
  if (strncmp(args, "reset", 5) == 0) {
    drift->setPpm(0);
    clk.init();
    clockSaveLoad(true);
    chanEnqueueSoon("Clock correction cleared. Send any ! message to check the clock");
    return true;
  }
  if (strncmp(args, "drift", 5) == 0) {
    const char* p = args + 5;
    while (*p == ' ') p++;
    if (*p == 0 || !((*p >= '0' && *p <= '9') || *p == '-' || *p == '+')) {
      chanEnqueueSoon("Err - clock drift <ppm>, positive if the clock runs fast (10000 ppm = 14 min a day)");
      return true;
    }
    long v = atol(p);
    if (v > CLK_MAX_PPM || v < -CLK_MAX_PPM) {
      chanEnqueueSoon("Err - drift is at most 50000 ppm either way");
      return true;
    }
    drift->setPpm((int32_t)v);
    clk.have_est = 1;
    clockSaveLoad(true);
    snprintf(msg, sizeof(msg), "Clock drift set to %+ld ppm", v);
    chanEnqueueSoon(msg);
    return true;
  }
  uint32_t now = getRTCClock()->getCurrentTime();
  char t1[48], t2[CHAN_MSG_MAX];
  if (now < CLOCK_VALID_AFTER) {
    snprintf(t1, sizeof(t1), "Clock not set");
  } else {
    uint32_t lt = now + BRISBANE_UTC_OFFSET_SECS;
    snprintf(t1, sizeof(t1), "Clock %02u:%02u", (unsigned)((lt % 86400UL) / 3600), (unsigned)((lt % 3600) / 60));
  }
  uint32_t age;
  bool ok = clkRelayOk(&clk, now, &age);
  char a[12], rem[12];
  clockAgeText(a, sizeof(a), age);
  uint32_t limit = clk.have_est ? CLK_GUARD_LEARNED_S : CLK_GUARD_FIRST_S;
  clockAgeText(rem, sizeof(rem), ok && age < limit ? limit - age : 0);
  int32_t ppm = drift->ppm();
  char dr[40];
  if (ppm != 0) snprintf(dr, sizeof(dr), "drift %+ld ppm", (long)ppm);
  else snprintf(dr, sizeof(dr), "%s", clk.have_est ? "no drift" : "drift not learned yet");
  if (clk.fix_time == 0) snprintf(t2, sizeof(t2), "%s, not checked since boot, relays held until you send any ! message", dr);
  else snprintf(t2, sizeof(t2), "%s, checked %s ago by your message, %s", dr, a, ok ? "relays OK" : "relays held until you send any ! message");
  if (ok) {
    size_t l = strlen(t2);
    snprintf(t2 + l, sizeof(t2) - l, " for %s more", rem);
  }
  snprintf(msg, sizeof(msg), "%s, %s", t1, t2);
  chanEnqueueSoon(msg);
  return true;
}

// ---------------------- WiFi and Wikipedia for the hike bot ----------------------
// The hike bot answers from its own data first. Only a general question it has nothing for ("where is Spain?") goes to Wikipedia, and
// only in the bot channel, only while WiFi is connected. The normal hike bot reply is held meanwhile and used when there is no
// answer (no connection, 8 seconds up, nothing found, an unsuitable subject), so nothing is ever said about the lookup.
static int wikiBudget(const char* node) {
  int prefix = (int)strlen(node) + 2;
  if (prefix > 39) prefix = 39;
  return BOT_MSG_MAX - prefix;
}

void MyMesh::wifiSaveLoad(bool save) {
#if defined(ESP32) && defined(WIKI_ENABLED)
  if (_fs == NULL) return;
  if (save) {
    File f = _fs->open(WIFI_FILE, "w", true);
    if (f) {
      f.print(wifi_ssid);
      f.print("\n");
      f.print(wifi_pass);
      f.print("\n");
      f.print(wifi_on ? "on" : "off");
      f.print("\n");
      f.close();
    }
    return;
  }
  if (!_fs->exists(WIFI_FILE)) return;
  File f = _fs->open(WIFI_FILE);
  if (!f) return;
  char buf[160];
  int n = f.read((uint8_t*)buf, sizeof(buf) - 1);
  f.close();
  if (n <= 0) return;
  buf[n] = 0;
  char* l1 = buf;
  char* l2 = strchr(l1, '\n');
  if (!l2) return;
  *l2++ = 0;
  char* l3 = strchr(l2, '\n');
  if (!l3) return;
  *l3++ = 0;
  char* e = strchr(l3, '\n');
  if (e) *e = 0;
  snprintf(wifi_ssid, sizeof(wifi_ssid), "%s", l1);
  snprintf(wifi_pass, sizeof(wifi_pass), "%s", l2);
  wifi_on = strcmp(l3, "on") == 0;
#else
  (void)save;
#endif
}

// "!wifi <name> <password>" (sets the network and switches WiFi on, replacing any earlier one), "!wifi on", "!wifi off", "!wifi status"
bool MyMesh::wifiCommand(const char* args) {
#if defined(ESP32) && defined(WIKI_ENABLED)
  while (*args == ' ') args++;
  char msg[CHAN_MSG_MAX + 1];
  if (*args == 0 || strcmp(args, "status") == 0) {
    if (wifi_ssid[0] == 0) snprintf(msg, sizeof(msg), "WiFi: no network set. !wifi <name> <password>");
    else snprintf(msg, sizeof(msg), "WiFi %s, network %s, %s", wifi_on ? "on" : "off", wifi_ssid, (wifi_on && wikinetConnected()) ? "connected" : "not connected");
    chanEnqueueSoon(msg);
    return true;
  }
  if (strcmp(args, "on") == 0 || strcmp(args, "off") == 0) {
    if (wifi_ssid[0] == 0) {
      chanEnqueueSoon("WiFi: no network set. !wifi <name> <password>");
      return true;
    }
    wifi_on = strcmp(args, "on") == 0;
    wifiSaveLoad(true);
    chanEnqueueSoon(wifi_on ? "WiFi on" : "WiFi off");
    return true;
  }
  char name[34];
  int nl = 0;
  while (args[nl] && args[nl] != ' ' && nl < 32) { name[nl] = args[nl]; nl++; }
  name[nl] = 0;
  if (args[nl] != ' ' && args[nl] != 0) {
    chanEnqueueSoon("Err - WiFi name too long (32 characters)");
    return true;
  }
  const char* pw = args + nl;
  while (*pw == ' ') pw++;
  char pass[66];
  snprintf(pass, sizeof(pass), "%s", pw);
  int pl = (int)strlen(pass);
  while (pl > 0 && pass[pl - 1] == ' ') pass[--pl] = 0;
  if (pl > 63) {
    chanEnqueueSoon("Err - WiFi password too long (63 characters)");
    return true;
  }
  snprintf(wifi_ssid, sizeof(wifi_ssid), "%s", name);
  snprintf(wifi_pass, sizeof(wifi_pass), "%s", pass);
  wifi_on = true;
  wifiSaveLoad(true);
  snprintf(msg, sizeof(msg), "WiFi network set to %s and switched on", name);
  chanEnqueueSoon(msg);
  return true;
#else
  (void)args;
  chanEnqueueSoon("WiFi isn't built into this firmware");
  return true;
#endif
}

// post the next piece of an article: up to 2 messages, ending with (Wiki). Returns how many were queued.
static int wikiBatch(char (*dst)[BOT_MSG_MAX + 1], const char* text, int* pos, int budget) {
  int n = 0;
  for (int i = 0; i < 2 && n < BOT_Q_MAX; i++) {
    char buf[BOT_MSG_MAX + 1];
    int l = wkTake(text, pos, budget, buf, sizeof(buf));
    if (l == 0) break;
    memcpy(dst[n], buf, (size_t)l + 1);
    n++;
  }
  return n;
}

// a lookup is wanted: hold the normal reply (the n messages already written at bot_q + bot_q_n) and ask. False = no lookup (the
// caller sends the normal reply as before).
bool MyMesh::wikiStart(uint16_t who, uint8_t ch, const char* term, int fb_n, const char* question, int mode) {
#if defined(ESP32) && defined(WIKI_ENABLED)
  if (ch != BOT_CH_BOT || !wifi_on || sleeping || wk.on || !wikinetConnected() || (mode == 0 && !millisHasNowPassed(wk_next_ms))) return false;
  if (fb_n < 0) fb_n = 0;
  if (fb_n > BOT_Q_MAX) fb_n = BOT_Q_MAX;
  if (!wikinetStart(term, mode)) return false;
  memset(&wk, 0, sizeof(wk));
  wk.on = 1;
  wk.mode = (uint8_t)mode;
  snprintf(wk.q, sizeof(wk.q), "%s", question);
  wk.who = who;
  wk.ch = ch;
  snprintf(wk.term, sizeof(wk.term), "%s", term);
  wk.fb_n = (uint8_t)fb_n;
  for (int i = 0; i < fb_n; i++) memcpy(wk.fb[i], bot_q[bot_q_n + i], BOT_MSG_MAX + 1);
  wk.deadline_ms = futureMillis(8000UL);
  wk_next_ms = futureMillis(5000UL);   // one lookup every 5 seconds at most
  return true;
#else
  (void)who; (void)ch; (void)term; (void)fb_n;
  return false;
#endif
}

void MyMesh::wikiService() {
#if defined(ESP32) && defined(WIKI_ENABLED)
  wikinetService(!sleeping, wifi_on, wifi_ssid, wifi_pass);
  if (!wk.on) return;
  const char* json = NULL;
  int r = wikinetResult(&json);
  bool timeout = millisHasNowPassed(wk.deadline_ms);
  if (r == 0 && !timeout) return;
  if (bot_ans_n >= BOT_ANS_MAX) { wk.on = 0; return; }   // no room to answer: dropped, like any request when the queue is full
  int n = 0;
  int budget = wikiBudget(_prefs.node_name);
  if (r == 1 && json != NULL && !timeout && wk.mode == 1) {   // the titles for "which one?"
    static char titles[WK_CHOICES][WK_TITLE_MAX + 1];
    int count = wkTitles(json, wk.term, titles);
    if (count > 0) {
      WkChoice* c = &wk_choice[0];
      for (int i = 0; i < 4; i++) {
        if (wk_choice[i].who == wk.who || wk_choice[i].who == 0) { c = &wk_choice[i]; break; }
        if ((long)(wk_choice[i].expires_ms - c->expires_ms) < 0) c = &wk_choice[i];
      }
      c->who = wk.who;
      c->n = (uint8_t)count;
      c->expires_ms = futureMillis(600000UL);
      snprintf(c->q, sizeof(c->q), "%s", wk.q);
      memcpy(c->title, titles, sizeof(titles));
      int room = budget > BOT_MSG_MAX ? BOT_MSG_MAX : budget;
      int len = snprintf(bot_q[bot_q_n], BOT_MSG_MAX + 1, "Which one? Send !1 to !%d.", count);
      n = 1;
      for (int i = 0; i < count; i++) {
        char item[WK_TITLE_MAX + 8];
        snprintf(item, sizeof(item), "%d) %s", i + 1, titles[i]);
        if (len + 1 + (int)strlen(item) > room && n < BOT_Q_MAX) { n++; len = 0; }
        char* dst = bot_q[bot_q_n + n - 1];
        len += snprintf(dst + len, BOT_MSG_MAX + 1 - len, "%s%s", len ? " " : "", item);
        if (len > BOT_MSG_MAX) len = BOT_MSG_MAX;
      }
    }
  } else if (r == 1 && json != NULL && !timeout) {
    char title[WK_TITLE_MAX + 1];
    static char* text = NULL;
    if (!text) text = (char*)psBuf(WK_TEXT_MAX + 1);
    int qt = wkQType(wk.q);
    int pr = text ? wkParse(json, wk.term, title, sizeof(title), text, WK_TEXT_MAX + 1, qt == WQ_WHEN, wk.mode == 2) : WK_BAD;
    if (pr == WK_OK && wk_more_n && wkBestFirst(text, qt, wk.q)) {
      WkMore* m = NULL;
      for (int i = 0; i < wk_more_n; i++) if (wk_more[i].who == wk.who) { m = &wk_more[i]; break; }
      if (m == NULL) {
        m = &wk_more[0];
        for (int i = 0; i < wk_more_n; i++) {
          if (wk_more[i].who == 0) { m = &wk_more[i]; break; }
          if ((long)(wk_more[i].stamp - m->stamp) < 0) m = &wk_more[i];
        }
      }
      m->who = wk.who;
      m->stamp = millis();
      m->pos = 0;
      snprintf(m->text, sizeof(m->text), "%s", text);
      n = wikiBatch(&bot_q[bot_q_n], m->text, &m->pos, budget);
      CtxPerson* cp = ctxPerson(wk.who);
      if (cp->kind == CTX_WIKI) snprintf(cp->subject, sizeof(cp->subject), "%.*s", CTX_NAME_LEN - 1, title);
    } else if (pr == WK_DISAMBIG && wikinetStart(wk.term, 1)) {
      wk.mode = 1;   // a second request for the choices
      wk.deadline_ms = futureMillis(8000UL);
      return;
    }
  }
  if (n == 0) {   // '!more' says nothing about an article that was not used
    for (int i = 0; i < wk_more_n; i++) if (wk_more[i].who == wk.who) wk_more[i].who = 0;
  }
  if (n == 0) {   // no answer: the normal hike bot reply
    for (int i = 0; i < wk.fb_n; i++) memcpy(bot_q[bot_q_n + i], wk.fb[i], BOT_MSG_MAX + 1);
    n = wk.fb_n;
  }
  uint16_t who = wk.who;
  uint8_t ch = wk.ch;
  wk.on = 0;
  if (n <= 0) return;
  if (bot_q_n + n > BOT_FIFO_MAX) return;
  botCommit(ch, who, n, true);
  bot_replies++;
#endif
}

// "!2" after "which one?"
bool MyMesh::wikiPick(uint16_t who, uint8_t ch, int num) {
  for (int i = 0; i < 4; i++) {
    WkChoice* c = &wk_choice[i];
    if (c->who != who || num < 1 || num > c->n) continue;
    if (millisHasNowPassed(c->expires_ms)) { c->who = 0; return false; }
    if (!wikiStart(who, ch, c->title[num - 1], 0, c->q, 2)) return false;
    c->who = 0;
    return true;
  }
  return false;
}

// '!more' in the hike channel: the next sentences of the article this person asked about
bool MyMesh::wikiMore(uint16_t who, uint8_t ch) {
  for (int i = 0; i < wk_more_n; i++) {
    WkMore* m = &wk_more[i];
    if (m->who != who) continue;
    int n = wikiBatch(&bot_q[bot_q_n], m->text, &m->pos, wikiBudget(_prefs.node_name));
    if (n <= 0) { m->who = 0; return false; }
    botCommit(ch, who, n, true);
    bot_replies++;
    return true;
  }
  return false;
}

void MyMesh::cmdbotHear(const char* text, uint32_t ts) {
  {   // chat setup ("!setup", and the answers while it is asking): before everything else that reads "!" messages
    const char* b = strstr(text, ": ");
    if (b != NULL && ts > su_last_ts) {   // a replayed message is ignored
      int nl = (int)(b - text);
      bool own = nl == (int)strlen(_prefs.node_name) && strncmp(text, _prefs.node_name, nl) == 0;
      if (!own && setup_bot.hear(b + 2, millis())) {
        su_last_ts = ts;
        suSaveIfChanged();
        return;
      }
    }
  }
  {   // "!sleep cycle off Tuna": a command for the trail bot (not a question for the ledger bot): it sends <sleep cycle off Tuna> when Tuna is awake
    const char* b = strstr(text, ": ");
    if (b != NULL) {
      int nl = (int)(b - text);
      b += 2;
      while (*b == ' ') b++;
      if (b[0] == '!') {
        const char* c = b + 1;
        while (*c == ' ') c++;
        static const char* const words[] = {"sleep", "cycle", "off"};
        bool match = true;
        for (int w = 0; w < 3 && match; w++) {
          size_t wl = strlen(words[w]);
          for (size_t k = 0; k < wl; k++) {
            if (lowerc((unsigned char)c[k]) != words[w][k]) { match = false; break; }
          }
          if (!match) break;
          c += wl;
          if (*c != ' ' && !(w == 2 && *c == 0)) { match = false; break; }   // (no name after "off" is answered with the usage)
          while (*c == ' ') c++;
        }
        if (match) {
          bool own = nl == (int)strlen(_prefs.node_name) && strncmp(text, _prefs.node_name, nl) == 0;
          if (pollEnabled() && !own && ts > last_cmd_ts) {   // only a trail bot answers; a replayed command is ignored
            last_cmd_ts = ts;
            char nm[SLEEPOFF_NAME_MAX + 2];
            snprintf(nm, sizeof(nm), "%s", c);
            int ml = (int)strlen(nm);
            while (ml > 0 && nm[ml - 1] == ' ') nm[--ml] = 0;
            sleepOffCommand(nm);
          }
          return;
        }
      }
    }
  }
  {   // "!add Tuna pw", "!remove Tuna", "!snr 2f1e all", "!repeaters all", "!stale", "!auto on", "!polled neighbours Tuna", "!poll Tuna", "!wifi ..."
      // and the sentences and CLI commands for added repeaters: for the poll bot (a trail bot with polling on), not for the ledger bot
    const char* b = strstr(text, ": ");
    if (b != NULL && pollEnabled()) {
      int nl = (int)(b - text);
      b += 2;
      while (*b == ' ') b++;
      bool own = nl == (int)strlen(_prefs.node_name) && strncmp(text, _prefs.node_name, nl) == 0;
      if (b[0] == '!' && !own && ts > last_bang_ts) {   // a replayed message is ignored
        last_bang_ts = ts;
        const char* c = b + 1;
        while (*c == ' ') c++;
        char w[12];
        int wl = 0;
        while (c[wl] && c[wl] != ' ' && wl < 11) { w[wl] = (char)lowerc((unsigned char)c[wl]); wl++; }
        w[wl] = 0;
        bool word_ok = c[wl] == ' ' || c[wl] == 0;   // (a longer word is never a command word)
        const char* rest = c + wl;
        while (*rest == ' ') rest++;
        char r1[16];   // the first word of rest, lower case
        int r1l = 0;
        while (rest[r1l] && rest[r1l] != ' ' && r1l < 15) { r1[r1l] = (char)lowerc((unsigned char)rest[r1l]); r1l++; }
        r1[r1l] = 0;
        bool r1_neigh = strcmp(r1, "neighbour") == 0 || strcmp(r1, "neighbours") == 0 || strcmp(r1, "neighbor") == 0 || strcmp(r1, "neighbors") == 0;
        char args[CHAN_MSG_MAX + 1];
        snprintf(args, sizeof(args), "%s%s%s", w, *rest ? " " : "", rest);
        int al = (int)strlen(args);
        while (al > 0 && args[al - 1] == ' ') args[--al] = 0;
        bool handled = false;
        if (word_ok && strcmp(w, "poll") == 0) {   // "!poll Tuna": a direct poll, the only command with the word poll in it
          const char* sub[] = {"add", "remove", "snr", "repeaters", "stale", "auto", "polled", NULL};
          bool old_form = r1_neigh;
          for (int i = 0; sub[i]; i++) if (strcmp(r1, sub[i]) == 0) old_form = true;
          if (old_form) {
            char m2[CHAN_MSG_MAX + 1];
            snprintf(m2, sizeof(m2), "Err - no need for poll: !%s ...", r1);
            chanEnqueueSoon(m2);
          } else {
            char da[CHAN_MSG_MAX + 1];
            snprintf(da, sizeof(da), "%s", rest);
            int dl = (int)strlen(da);
            while (dl > 0 && da[dl - 1] == ' ') da[--dl] = 0;
            pollChannelCommand(da);
          }
          handled = true;
        } else if (word_ok && strcmp(w, "polled") == 0) {   // "!polled neighbours Tuna": the stored list
          if (r1_neigh) {
            const char* r2 = rest + r1l;
            while (*r2 == ' ') r2++;
            char na[CHAN_MSG_MAX + 1];
            snprintf(na, sizeof(na), "neighbours %s", r2);
            int nal = (int)strlen(na);
            while (nal > 0 && na[nal - 1] == ' ') na[--nal] = 0;
            pollChannelCommand(na);
          } else {
            chanEnqueueSoon("Err - polled neighbours <all|name|key>");
          }
          handled = true;
        } else if (word_ok && (strcmp(w, "add") == 0 || strcmp(w, "remove") == 0)) {
          if (!r1_neigh) { pollChannelCommand(args); handled = true; }   // ("remove neighbour 2f1e Tuna" is a sentence)
        } else if (word_ok && strcmp(w, "snr") == 0) {
          uint8_t hb[3];
          if (r1l == 2 || r1l == 4 || r1l == 6) {
            if (pollParseHex(r1, hb, 3) >= 1) { pollChannelCommand(args); handled = true; }
          }
        } else if (word_ok && (strcmp(w, "repeaters") == 0 || strcmp(w, "stale") == 0 || (strcmp(w, "auto") == 0 && *rest))) {
          pollChannelCommand(args);
          handled = true;
        } else if (word_ok && strcmp(w, "wifi") == 0) {
          wifiCommand(rest);
          handled = true;
        } else if (word_ok && strcmp(w, "clock") == 0 && (*rest == 0 || strcmp(r1, "drift") == 0 || strcmp(r1, "status") == 0 || strcmp(r1, "reset") == 0)) {
          clockCommand(rest);   // ("!clock Tuna" is the CLI command for that repeater: not here)
          handled = true;
        }
        if (!handled) {
          char nm[CHAT_NAME_MAX + 8];
          chatCleanName(text, nl, nm);
          uint16_t who = chatHash(nm, (int)strlen(nm));
          handled = convHear(c, who, false);
        }
        if (handled) return;
      }
    }
  }
  sleepOffHear(text);   // a pending '!sleep cycle off': did that repeater just wake up, or answer?
  uint32_t now = cmdbotNow();
  uint32_t rtc = getRTCClock()->getCurrentTime();
  int32_t sod = rtc < CLOCK_VALID_AFTER ? -1 : (int32_t)((rtc + BRISBANE_UTC_OFFSET_SECS) % 86400UL);
  const char* q = cbHear(text, now, _prefs.node_name, sod);
  pollForgetLedger();   // the ledger may have just learned a repeater that was being polled
  if (q != NULL) {
    cmdbotAnswer(q, sod);
  } else if (pollEnabled()) {   // a "!" message nobody could use: say so once (never for the bot's own messages)
    const char* b = strstr(text, ": ");
    if (b != NULL) {
      int nl = (int)(b - text);
      b += 2;
      while (*b == ' ') b++;
      bool own = nl == (int)strlen(_prefs.node_name) && strncmp(text, _prefs.node_name, nl) == 0;
      if (b[0] == '!' && b[1] != 0 && !own) chanEnqueueSoon("I can't do that yet. Ask about a repeater (battery, temp, tx, neighbours, version...) or say help");
    }
  }
}

// ---- "!sleep cycle off Tuna" on the command channel ----
// A repeater on a sleep cycle only hears the channel for 3 minutes in every hour. The bot waits for that window: it sends
// <sleep cycle off Tuna> at once if the ledger says Tuna is awake, and otherwise when Tuna's wake message ("Awake for ...") is heard.
// It sends once more a minute later if there was no answer, and tries again in the next awake window, for up to 65 minutes.
// Tuna's own "sleep cycle stopped" (or "sleep cycle not running") ends it. If it never gets through the bot posts
// "Tuna: sleep cycle off not delivered". One repeater at a time per command ('all' is not supported).
void MyMesh::sleepOffCommand(const char* name) {
  if (!chan_key_set) return;
  if (name[0] == 0 || pollNameEq(name, "all")) {
    chanEnqueueSoon("Err - !sleep cycle off <name>, one repeater at a time");
    return;
  }
  if (relayNameEq(name, (int)strlen(name), _prefs.node_name)) {   // this repeater itself: it can run it at once
    char lc[24], lr[160];
    strcpy(lc, "sleep cycle off");
    lr[0] = 0;
    from_channel = true;
    cmd_hops = -1;
    handleCommand(0, lc, lr);
    from_channel = false;
    if (lr[0]) chanEnqueueSoon(lr);
    return;
  }
  SleepOff* use = NULL;
  for (int i = 0; i < SLEEPOFF_MAX; i++) {
    if (sleepoff[i].used && pollNameEq(sleepoff[i].name, name)) { use = &sleepoff[i]; break; }
  }
  if (use == NULL) {
    for (int i = 0; i < SLEEPOFF_MAX; i++) {
      if (!sleepoff[i].used) { use = &sleepoff[i]; break; }
    }
  }
  if (use == NULL) {
    chanEnqueueSoon("sleep cycle off: too many waiting, try again later");
    return;
  }
  memset(use, 0, sizeof(SleepOff));
  use->used = true;
  snprintf(use->name, sizeof(use->name), "%s", name);
  use->deadline_ms = futureMillis(SLEEPOFF_WAIT_MS);
  use->quiet_until_ms = millis();   // the ledger may trigger the first send at once (sleepOffService)

  // tell the person the request was received
  uint32_t wi, since;
  CbRep* r = cbFind(use->name);
  char ok[CHAN_MSG_MAX + 1];
  if (r != NULL && cbSleepState(r, cmdbotNow(), &wi, &since) != 0) {
    snprintf(ok, sizeof(ok), "OK - I'll turn off %s's sleep cycle when it's awake", use->name);
  } else {
    snprintf(ok, sizeof(ok), "OK - %s's sleep cycle not known, will wait and see", use->name);
  }
  chanEnqueueSoon(ok);
}

void MyMesh::sleepOffSend(SleepOff* s) {
  if (!clockCmdOk()) return;   // the clock is not checked: no command now (the service tries again until its deadline)
  char cmd[CHAN_MSG_MAX + 1];
  snprintf(cmd, sizeof(cmd), "<sleep cycle off %s>", s->name);
  chanEnqueueSoon(cmd);
  s->win_sends++;
  s->retry_ms = futureMillis(SLEEPOFF_RETRY_MS);
  s->quiet_until_ms = futureMillis(SLEEPOFF_QUIET_MS);
}

// every command channel message: Tuna's wake message sends the command at once; Tuna's answer ends the wait
void MyMesh::sleepOffHear(const char* text) {
  const char* body = strstr(text, ": ");
  if (body == NULL) return;
  int nlen = (int)(body - text);
  body += 2;
  while (*body == ' ') body++;
  for (int i = 0; i < SLEEPOFF_MAX; i++) {
    SleepOff* s = &sleepoff[i];
    if (!s->used || !relayNameEq(text, nlen, s->name)) continue;
    if (strcmp(body, "sleep cycle stopped") == 0 || strcmp(body, "sleep cycle not running") == 0) {
      s->used = false;   // it answered: done (the repeater said it itself)
    } else if (strncmp(body, "Awake for ", 10) == 0) {   // it has just woken: its 3 minutes start now
      s->win_sends = 0;
      sleepOffSend(s);
    }
  }
}

void MyMesh::sleepOffService() {
  for (int i = 0; i < SLEEPOFF_MAX; i++) {
    SleepOff* s = &sleepoff[i];
    if (!s->used) continue;
    if (millisHasNowPassed(s->deadline_ms)) {
      char msg[CHAN_MSG_MAX + 1];
      snprintf(msg, sizeof(msg), "%s: sleep cycle off not delivered", s->name);
      chanEnqueueSoon(msg);
      s->used = false;
      continue;
    }
    if (chan_q_n >= CHAN_Q_MAX - 1) continue;   // room for the command
    uint32_t wi, since;
    CbRep* r = cbFind(s->name);
    int st = r != NULL ? cbSleepState(r, cmdbotNow(), &wi, &since) : 0;
    if (s->win_sends == 1 && millisHasNowPassed(s->retry_ms)) {   // no answer yet: once more in the same window (if it can still hear)
      if (st != 2) sleepOffSend(s);
      s->win_sends = 0;   // that window is finished
      continue;
    }
    if (s->win_sends == 0 && st == 1 && millisHasNowPassed(s->quiet_until_ms)) {   // the ledger says it is awake right now
      sleepOffSend(s);
    }
  }
}

void MyMesh::cmdbotAnswer(const char* q, int32_t sod) {
  if (!chan_key_set) return;
  uint32_t now = cmdbotNow();
  // this repeater's own row is read from the board, so it is always current
  float t = board.getMCUTemperature();
  int t10 = isnan(t) ? CB_NO_TEMP : (int)(t * 10.0f + (t < 0 ? -0.5f : 0.5f));
  int neigh = 0;
#if MAX_NEIGHBOURS
  for (int i = 0; i < MAX_NEIGHBOURS; i++) {
    if (neighbours[i].heard_timestamp != 0) neigh++;
  }
#endif
  int thi = CB_NO_TEMP, tlo = CB_NO_TEMP;   // 24 hour high and low from its own hourly log (needs 2 readings)
  {
    int tmin = 0, tmax = 0, nread = 0;
    for (int i = 0; i < batt_log_count; i++) {
      int idx = (batt_log_head + 24 - batt_log_count + i) % 24;
      if (temp_log[idx] == INT16_MIN) continue;
      int v = temp_log[idx];
      if (nread == 0 || v < tmin) tmin = v;
      if (nread == 0 || v > tmax) tmax = v;
      nread++;
    }
    if (nread >= 2) {
      thi = tmax >= 0 ? (tmax + 5) / 10 : -((-tmax + 5) / 10);   // nearest whole degree, as the daily report does
      tlo = tmin >= 0 ? (tmin + 5) / 10 : -((-tmin + 5) / 10);
    }
  }
  cbSelf(_prefs.node_name, board.getBattMilliVolts(), t10, thi, tlo, (int)_prefs.tx_power_dbm, neigh, now);
  int prefix = (int)strlen(_prefs.node_name) + 2;
  if (prefix > 41) prefix = 41;
  int budget = CHAN_MSG_MAX - prefix - 2;
  char out[CB_MAX_MSGS][CB_BUF];
  int n = cbAnswer(q, now, sod, budget, out, CB_MAX_MSGS);
  for (int i = 0; i < n; i++) chanEnqueueSoon(out[i]);   // 1 to 3 s for the first, then 10 s apart
}

void MyMesh::onGroupDataRecv(mesh::Packet* packet, uint8_t type, const mesh::GroupChannel& channel, uint8_t* data, size_t len) {
  if (type != PAYLOAD_TYPE_GRP_TXT || len < 6) return;
  if ((data[4] >> 2) != 0) return;   // plain text only
  uint32_t ts;
  memcpy(&ts, data, 4);
  data[len] = 0;   // text is padded with zeroes (same as BaseChatMesh::onGroupDataRecv)
  bool is_command_channel = chan_key_set && memcmp(channel.secret, chan.secret, sizeof(chan.secret)) == 0;
  if (!is_command_channel && bot_key_set && memcmp(channel.secret, bot_chan.secret, sizeof(bot_chan.secret)) == 0) {
    if (bot_on) {   // the trail bot channel: "!" requests only, NEVER commands
      handleBotMessage((const char*)&data[5], (int)packet->getPathHashCount(), packet->getSNR(), (int)radio_driver.getLastRSSI(), BOT_CH_BOT);
    }
    return;
  }
  for (int i = 0; !is_command_channel && i < TEST_CH_MAX; i++) {
    if (test_slot_set[i] && memcmp(channel.secret, test_chans[i].secret, sizeof(channel.secret)) == 0) {
      if (test_on) {   // a test channel: "!test" requests only, NEVER commands
        handleBotMessage((const char*)&data[5], (int)packet->getPathHashCount(), packet->getSNR(), (int)radio_driver.getLastRSSI(), BOT_CH_TEST + i);
      }
      return;
    }
  }
  if (!is_command_channel && calc_key_set && memcmp(channel.secret, calc_chan.secret, sizeof(channel.secret)) == 0) {
    if (calc_on) {   // the calculator channel: maths and unit conversions only, NEVER commands
      handleBotMessage((const char*)&data[5], (int)packet->getPathHashCount(), packet->getSNR(), (int)radio_driver.getLastRSSI(), BOT_CH_CALC);
    }
    return;
  }
  if (!is_command_channel && relay_key_set && memcmp(channel.secret, relay_chan.secret, sizeof(channel.secret)) == 0) {
    if (relay_on) {   // the relay channel: relay requests only, NEVER commands typed here
      handleBotMessage((const char*)&data[5], (int)packet->getPathHashCount(), packet->getSNR(), (int)radio_driver.getLastRSSI(), BOT_CH_RELAY);
    }
    return;
  }
  if (!is_command_channel) {   // Public or a filter channel: only check the sender name, NEVER run commands
    blockNameCheckText((const char*)&data[5]);
    return;
  }
  clockFix((const char*)&data[5], ts);   // your message sets / corrects the bot's clock first (so the relay it may start is stamped right)
  cmdbotHear((const char*)&data[5], ts);   // command channel bot (and the "!poll" commands): remember what the repeaters post, answer "!" questions
  relayCollect((const char*)&data[5]);   // trail bot relay: a repeater's reply to the relayed command (and a watch for other 'get' commands)
  // item 44: any valid <...> message on the command channel can set an unset or stale clock, before the command runs
  uint32_t behind_s = 0;
  bool was_unset = false;
  bool synced = chanClockSync((const char*)&data[5], ts, &behind_s, &was_unset);
  if (synced) clkNoteSet(&clk, getRTCClock()->getCurrentTime());   // item 44 set the clock from a <...> message: that is a check
  uint16_t enq_before = chan_enq_count;
  handleChannelCommand((const char*)&data[5], ts, (int)packet->getPathHashCount());
  if (synced) chanClockNotice(behind_s, was_unset, chan_enq_count != enq_before);
}

// Item 44. Sets the clock from the channel message's own timestamp. Same checks as handleChannelCommand for the <...> wrapper,
// then: not a replay (ts newer than the last accepted command, read only here), not before 1 Jan 2026, and only if the clock is
// unset or ts is more than CLOCK_SYNC_MARGIN_S ahead of it. Never moves the clock backwards. Nothing is saved to flash.
bool MyMesh::chanClockSync(const char* text, uint32_t ts, uint32_t* behind_s, bool* was_unset) {
  const char* body = strstr(text, ": ");   // "<sender>: <message>"
  if (body == NULL) return false;
  body += 2;
  while (*body == ' ') body++;
  int n = (int)strlen(body);
  while (n > 0 && body[n - 1] == ' ') n--;
  if (n < 5 || body[0] != '<' || body[n - 1] != '>') return false;
  if (n - 2 > CHAN_MSG_MAX) return false;
  if (ts <= last_cmd_ts) return false;           // replayed or duplicate message: never syncs
  if (ts < CLOCK_VALID_AFTER) return false;      // the sender's own clock is not set either
  uint32_t now = getRTCClock()->getCurrentTime();
  bool unset = now < CLOCK_VALID_AFTER;
  if (!unset && ts <= now + CLOCK_SYNC_MARGIN_S) return false;   // clock is fine (or at most a few minutes behind)
  getRTCClock()->setCurrentTime(ts + 1);         // same +1 as the CLI 'clock sync'
  *was_unset = unset;
  *behind_s = ts - now;
  return true;
}

// Item 44: "Clock synced, was 7m behind" (or 3h / 2d for bigger jumps) or "Clock synced, was unset".
// Right after a reply to the same message: it follows that reply by about 10 s (so a sleep command's reply still goes out first).
// Otherwise: a random 5..60 s wait, like replies to 'all'. A queue that already holds messages keeps its own timing.
void MyMesh::chanClockNotice(uint32_t behind_s, bool was_unset, bool after_reply) {
  char msg[48];
  if (was_unset) {
    strcpy(msg, "Clock synced, was unset");
  } else if (behind_s < 3600UL) {
    snprintf(msg, sizeof(msg), "Clock synced, was %um behind", (unsigned)(behind_s / 60UL));
  } else if (behind_s < 48UL * 3600UL) {
    snprintf(msg, sizeof(msg), "Clock synced, was %uh behind", (unsigned)(behind_s / 3600UL));
  } else {
    snprintf(msg, sizeof(msg), "Clock synced, was %ud behind", (unsigned)(behind_s / 86400UL));
  }
  if (after_reply) {
    if (chan_q_n > 0) chan_q[chan_q_n - 1].gap_after_ms = CHAN_PAIR_GAP_MS;   // the notice follows the reply by ~10 s
    chanEnqueue(msg, CHAN_GAP_MS);
    return;
  }
  bool idle = (chan_q_n == 0);
  chanEnqueue(msg, CHAN_GAP_MS);
  if (idle && chan_q_n == 1) {
    unsigned long at = futureMillis(getRNG()->nextInt(5000, 60001));
    if (!chan_gap_on || (long)(at - chan_next_send_at) > 0) chan_next_send_at = at;   // never earlier than a gap already running
    chan_gap_on = true;
  }
}

// channel key text -> bytes for 'botchan set' / 'testchan set': a hashtag channel name ("#test") gives the key the apps
// use for that channel (first 16 bytes of the SHA-256 of the lower case name); anything else is a base64 / hex key like
// 'channel set'. Returns 16 or 32, or -1 if invalid. tmp must hold 32 bytes.
// (Only the bot channels accept '#name': it is a public key, so never use it for the private command channel.)
static int parseBotKey(const char* key, uint8_t* tmp) {
  if (key[0] != '#') return parseChanKey(key, tmp);
  char name[33];
  size_t kl = strlen(key);
  if (kl < 2 || kl > 31) return -1;
  for (size_t i = 0; i < kl; i++) {
    char c = key[i];
    if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
    bool ok = (i == 0) ? (c == '#') : ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-');
    if (!ok) return -1;
    name[i] = c;
  }
  name[kl] = 0;
  mesh::Utils::sha256(tmp, 16, (const uint8_t*)name, (int)kl);
  return 16;
}

// 'botchan': [get] | set <key or #name> | clear | on | off | say <text>. sub = what follows the command word. Writes the reply.
void MyMesh::botChanCommand(const char* sub, char* reply) {
  bool is_get = strcmp(sub, "get") == 0;
  if (*sub == 0 || is_get) {
    if (!bot_key_set) {
      strcpy(reply, "botchan key not set");
    } else if (is_get) {   // shows the key (over the command channel too: only command channel members can read it)
      char b64[48];
      b64Encode(bot_chan.secret, bot_key_len, b64);
      snprintf(reply, 120, "botchan %s, hash %02X, replies %lu, key: %s", bot_on ? "on" : "off", bot_chan.hash[0], (unsigned long)bot_replies, b64);
    } else {
      snprintf(reply, 80, "botchan %s, hash %02X, replies %lu", bot_on ? "on" : "off", bot_chan.hash[0], (unsigned long)bot_replies);
    }
  } else if (strcmp(sub, "on") == 0) {
    if (!bot_key_set) {
      strcpy(reply, "Err - botchan key not set (botchan set <key or #name>)");
    } else {
      bot_on = true;
      strcpy(reply, "OK - botchan on");
    }
  } else if (strcmp(sub, "off") == 0) {
    bot_on = false;
    botQueueDropChannel(BOT_CH_BOT, BOT_CH_BOT);   // the bot channel's waiting replies go; the test channels' stay
    strcpy(reply, "OK - botchan off");
  } else if (strcmp(sub, "say") == 0 || memcmp(sub, "say ", 4) == 0) {   // post a text to the bot channel
    const char* txt = sub + 3;
    while (*txt == ' ') txt++;
    int prefix = (int)strlen(_prefs.node_name) + 2;   // the channel shows "<node name>: <text>"
    if (prefix > 39) prefix = 39;
    int maxlen = BOT_MSG_MAX - prefix;
    if (!bot_key_set) {
      strcpy(reply, "Err - botchan key not set (botchan set <key or #name>)");
    } else if (*txt == 0) {
      strcpy(reply, "Err - botchan say <text>");
    } else if (bot_ans_n >= BOT_ANS_MAX) {
      strcpy(reply, "Err - bot busy, try again in a moment");
    } else {
      int tl = (int)strlen(txt);
      if (tl > maxlen) {
        tl = maxlen;
        while (tl > 0 && (((unsigned char)txt[tl]) & 0xC0) == 0x80) tl--;   // never cut an accented letter / emoji in half
      }
      memcpy(bot_q[bot_q_n], txt, tl);
      bot_q[bot_q_n][tl] = 0;
      // over the command channel (a command for 'all' reaches every repeater) the post is spread out at random; from the CLI it goes at once
      botCommit(BOT_CH_BOT, 0, 1, from_channel);
      strcpy(reply, tl < (int)strlen(txt) ? "OK - botchan say queued (cut to fit)" : "OK - botchan say queued");
    }
  } else if (strcmp(sub, "clear") == 0) {
    bot_key_set = false;
    bot_on = false;
    bot_key_len = 0;
    memset(&bot_chan, 0, sizeof(bot_chan));
    botQueueDropChannel(BOT_CH_BOT, BOT_CH_BOT);
    if (_fs) _fs->remove(BOT_KEY_FILE);
    strcpy(reply, "OK - botchan key cleared");
  } else if (memcmp(sub, "set ", 4) == 0) {
    const char* key = sub + 4;
    while (*key == ' ') key++;
    uint8_t tmpk[32];
    int len = parseBotKey(key, tmpk);
    if (len < 0) {
      strcpy(reply, "Err - key must be #name, or base64 / hex, 16 or 32 bytes");
    } else {
      mesh::GroupChannel tc;
      memset(&tc, 0, sizeof(tc));
      memcpy(tc.secret, tmpk, len);
      mesh::Utils::sha256(tc.hash, sizeof(tc.hash), tc.secret, len);
      const char* err = botKeyConflict(tc, BOT_CH_BOT, -1);
      if (err != NULL) {
        strcpy(reply, err);
      } else {
        bot_chan = tc;
        bot_key_len = (uint8_t)len;
        bot_key_set = true;
        saveBotKey();
        snprintf(reply, 100, "OK - bot key set and saved (hash %02X), bot is %s", bot_chan.hash[0], bot_on ? "on" : "off");
      }
    }
  } else {
    strcpy(reply, "Err - botchan [get]|set <key or #name>|clear|on|off|say <text> (relay commands: relaychan relay ...)");
  }
}

// 'calcchan': [get] | set <key or #name> | clear | on | off | say <text>. The calculator channel answers only maths and unit
// conversions ("12*(3+4)", "10km in miles"). Same rules as botchan: off after every boot, no relay, never runs commands.
void MyMesh::calcChanCommand(const char* sub, char* reply) {
  bool is_get = strcmp(sub, "get") == 0;
  if (*sub == 0 || is_get) {
    if (!calc_key_set) {
      strcpy(reply, "calcchan key not set");
    } else if (is_get) {   // shows the key (over the command channel too: only command channel members can read it)
      char b64[48];
      b64Encode(calc_chan.secret, calc_key_len, b64);
      snprintf(reply, 120, "calcchan %s, hash %02X, replies %lu, key: %s", calc_on ? "on" : "off", calc_chan.hash[0], (unsigned long)calc_replies, b64);
    } else {
      snprintf(reply, 80, "calcchan %s, hash %02X, replies %lu", calc_on ? "on" : "off", calc_chan.hash[0], (unsigned long)calc_replies);
    }
  } else if (strcmp(sub, "on") == 0) {
    if (!calc_key_set) {
      strcpy(reply, "Err - calcchan key not set (calcchan set <key or #name>)");
    } else {
      calc_on = true;
      strcpy(reply, "OK - calcchan on");
    }
  } else if (strcmp(sub, "off") == 0) {
    calc_on = false;
    botQueueDropChannel(BOT_CH_CALC, BOT_CH_CALC);   // the calculator channel's waiting replies go; the other channels' stay
    strcpy(reply, "OK - calcchan off");
  } else if (strcmp(sub, "say") == 0 || memcmp(sub, "say ", 4) == 0) {   // post a text to the calculator channel
    const char* txt = sub + 3;
    while (*txt == ' ') txt++;
    int prefix = (int)strlen(_prefs.node_name) + 2;   // the channel shows "<node name>: <text>"
    if (prefix > 39) prefix = 39;
    int maxlen = BOT_MSG_MAX - prefix;
    if (!calc_key_set) {
      strcpy(reply, "Err - calcchan key not set (calcchan set <key or #name>)");
    } else if (*txt == 0) {
      strcpy(reply, "Err - calcchan say <text>");
    } else if (bot_ans_n >= BOT_ANS_MAX) {
      strcpy(reply, "Err - bot busy, try again in a moment");
    } else {
      int tl = (int)strlen(txt);
      if (tl > maxlen) {
        tl = maxlen;
        while (tl > 0 && (((unsigned char)txt[tl]) & 0xC0) == 0x80) tl--;   // never cut an accented letter / emoji in half
      }
      memcpy(bot_q[bot_q_n], txt, tl);
      bot_q[bot_q_n][tl] = 0;
      botCommit(BOT_CH_CALC, 0, 1, from_channel);
      strcpy(reply, tl < (int)strlen(txt) ? "OK - calcchan say queued (cut to fit)" : "OK - calcchan say queued");
    }
  } else if (strcmp(sub, "clear") == 0) {
    calc_key_set = false;
    calc_on = false;
    calc_key_len = 0;
    memset(&calc_chan, 0, sizeof(calc_chan));
    botQueueDropChannel(BOT_CH_CALC, BOT_CH_CALC);
    if (_fs) _fs->remove(CALC_KEY_FILE);
    strcpy(reply, "OK - calcchan key cleared");
  } else if (memcmp(sub, "set ", 4) == 0) {
    const char* key = sub + 4;
    while (*key == ' ') key++;
    uint8_t tmpk[32];
    int len = parseBotKey(key, tmpk);
    if (len < 0) {
      strcpy(reply, "Err - key must be #name, or base64 / hex, 16 or 32 bytes");
    } else {
      mesh::GroupChannel tc;
      memset(&tc, 0, sizeof(tc));
      memcpy(tc.secret, tmpk, len);
      mesh::Utils::sha256(tc.hash, sizeof(tc.hash), tc.secret, len);
      const char* err = botKeyConflict(tc, BOT_CH_CALC, -1);
      if (err != NULL) {
        strcpy(reply, err);
      } else {
        calc_chan = tc;
        calc_key_len = (uint8_t)len;
        calc_key_set = true;
        saveCalcKey();
        snprintf(reply, 100, "OK - calc key set and saved (hash %02X), calc is %s", calc_chan.hash[0], calc_on ? "on" : "off");
      }
    }
  } else {
    strcpy(reply, "Err - calcchan [get]|set <key or #name>|clear|on|off|say <text>");
  }
}

// 'relaychan': [get] | set <key or #name> | clear | on | off | say <text> | relay [list]|add|remove|clear. The relay channel is the only
// place relay commands ("!ver all") are accepted: they are posted on the command channel and the replies come back here. Off after every
// boot, never runs commands typed on it, and its relay list is empty after every boot (add it again, or "!setup last").
void MyMesh::relayChanCommand(const char* sub, char* reply) {
  bool is_get = strcmp(sub, "get") == 0;
  if (*sub == 0 || is_get) {
    if (!relay_key_set) {
      strcpy(reply, "relaychan key not set");
    } else if (is_get) {   // shows the key (over the command channel too: only command channel members can read it)
      char b64[48];
      b64Encode(relay_chan.secret, relay_key_len, b64);
      snprintf(reply, 120, "relaychan %s, hash %02X, replies %lu, %d commands, key: %s", relay_on ? "on" : "off", relay_chan.hash[0],
               (unsigned long)relay_replies, relay_n, b64);
    } else {
      snprintf(reply, 100, "relaychan %s, hash %02X, replies %lu, %d commands", relay_on ? "on" : "off", relay_chan.hash[0],
               (unsigned long)relay_replies, relay_n);
    }
  } else if (strcmp(sub, "on") == 0) {
    if (!relay_key_set) {
      strcpy(reply, "Err - relaychan key not set (relaychan set <key or #name>)");
    } else {
      relay_on = true;
      strcpy(reply, relay_n == 0 ? "OK - relaychan on (no relay commands yet: relaychan relay add ...)" : "OK - relaychan on");
    }
  } else if (strcmp(sub, "off") == 0) {
    relay_on = false;
    botQueueDropChannel(BOT_CH_RELAY, BOT_CH_RELAY);   // the relay channel's waiting replies go; the other channels' stay
    strcpy(reply, "OK - relaychan off");
  } else if (strcmp(sub, "say") == 0 || memcmp(sub, "say ", 4) == 0) {   // post a text to the relay channel
    const char* txt = sub + 3;
    while (*txt == ' ') txt++;
    int prefix = (int)strlen(_prefs.node_name) + 2;   // the channel shows "<node name>: <text>"
    if (prefix > 39) prefix = 39;
    int maxlen = BOT_MSG_MAX - prefix;
    if (!relay_key_set) {
      strcpy(reply, "Err - relaychan key not set (relaychan set <key or #name>)");
    } else if (*txt == 0) {
      strcpy(reply, "Err - relaychan say <text>");
    } else if (bot_ans_n >= BOT_ANS_MAX) {
      strcpy(reply, "Err - bot busy, try again in a moment");
    } else {
      int tl = (int)strlen(txt);
      if (tl > maxlen) {
        tl = maxlen;
        while (tl > 0 && (((unsigned char)txt[tl]) & 0xC0) == 0x80) tl--;   // never cut an accented letter / emoji in half
      }
      memcpy(bot_q[bot_q_n], txt, tl);
      bot_q[bot_q_n][tl] = 0;
      botCommit(BOT_CH_RELAY, 0, 1, from_channel);
      strcpy(reply, tl < (int)strlen(txt) ? "OK - relaychan say queued (cut to fit)" : "OK - relaychan say queued");
    }
  } else if (strcmp(sub, "clear") == 0) {
    relay_key_set = false;
    relay_on = false;
    relay_key_len = 0;
    memset(&relay_chan, 0, sizeof(relay_chan));
    botQueueDropChannel(BOT_CH_RELAY, BOT_CH_RELAY);
    if (_fs) _fs->remove(RELAY_KEY_FILE);
    strcpy(reply, "OK - relaychan key cleared");
  } else if (memcmp(sub, "set ", 4) == 0) {
    const char* key = sub + 4;
    while (*key == ' ') key++;
    uint8_t tmpk[32];
    int len = parseBotKey(key, tmpk);
    if (len < 0) {
      strcpy(reply, "Err - key must be #name, or base64 / hex, 16 or 32 bytes");
    } else {
      mesh::GroupChannel tc;
      memset(&tc, 0, sizeof(tc));
      memcpy(tc.secret, tmpk, len);
      mesh::Utils::sha256(tc.hash, sizeof(tc.hash), tc.secret, len);
      const char* err = botKeyConflict(tc, BOT_CH_RELAY, -1);
      if (err != NULL) {
        strcpy(reply, err);
      } else {
        relay_chan = tc;
        relay_key_len = (uint8_t)len;
        relay_key_set = true;
        saveRelayKey();
        snprintf(reply, 100, "OK - relay key set and saved (hash %02X), relaychan is %s", relay_chan.hash[0], relay_on ? "on" : "off");
      }
    }
  } else if (strcmp(sub, "relay") == 0 || memcmp(sub, "relay ", 6) == 0) {   // which '!' commands are relayed: list / add / remove / clear
    const char* rs = sub + 5;
    while (*rs == ' ') rs++;
    relayCommand(rs, reply);
  } else {
    strcpy(reply, "Err - relaychan [get]|set <key or #name>|clear|on|off|say <text>|relay ...");
  }
}

// "!help" or "!relay" on the relay channel: the relay commands that work right now, as patterns ("!ver all", "!ver <name>"). Never a
// real repeater's name. Several messages when needed.
void MyMesh::relayHelp(uint16_t who, uint8_t ch) {
  int prefix = (int)strlen(_prefs.node_name) + 2;
  if (prefix > 39) prefix = 39;
  int budget = BOT_MSG_MAX - prefix;
  int n = 0;
  if (relay_n == 0) {
    snprintf(bot_q[bot_q_n], BOT_MSG_MAX + 1, "No relay commands are set up right now.");
    n = 1;
  } else {
    char cur[BOT_MSG_MAX + 1];
    snprintf(cur, sizeof(cur), "Relay commands: ");
    bool first = true;
    for (int i = 0; i < relay_n && n < BOT_Q_MAX; i++) {
      for (int t = 0; t < 2 && n < BOT_Q_MAX; t++) {
        if (!(relay_cmds[i].targets & (t == 0 ? 1 : 2))) continue;
        char item[BOT_RELAY_WORD_MAX + 24];
        snprintf(item, sizeof(item), "!%s%s %s", relay_cmds[i].word, relay_cmds[i].has_arg ? " <value>" : "", t == 0 ? "all" : "<name>");
        int need = (int)strlen(cur) + (first ? 0 : 2) + (int)strlen(item);
        if (need > budget && !first) {   // this message is full: queue it and start the next
          snprintf(bot_q[bot_q_n + n], BOT_MSG_MAX + 1, "%s", cur);
          n++;
          cur[0] = 0;
          first = true;
          if (n >= BOT_Q_MAX) break;
        }
        if (!first) strcat(cur, ", ");
        strncat(cur, item, sizeof(cur) - strlen(cur) - 1);
        first = false;
      }
    }
    if (n < BOT_Q_MAX && cur[0] && !first) {
      snprintf(bot_q[bot_q_n + n], BOT_MSG_MAX + 1, "%s", cur);
      n++;
    }
  }
  if (n > 0) botCommit(ch, who, n, true);
}

// 'testchan': up to TEST_CH_MAX test channels (slots 1 to 3), one on/off switch for all of them. A test channel answers only
// '!test', '!ping' and the radio-check phrases.
//   testchan                 state, how many channels, their hashes
//   testchan get [n]         the same / the key of channel n
//   testchan set [n] <key or #name>   adds a channel in the first free slot (or puts it in slot n, replacing that one)
//   testchan remove <n or key or #name>, clear (all), on, off, say <text> (posts on every test channel)
void MyMesh::testChanCommand(const char* sub, char* reply) {
  int cnt = testCount();
  bool is_get = strcmp(sub, "get") == 0 || memcmp(sub, "get ", 4) == 0;
  if (*sub == 0 || is_get) {
    if (cnt == 0) {
      strcpy(reply, "testchan key not set");
    } else if (is_get && sub[3] == ' ' && sub[4] >= '1' && sub[4] <= '0' + TEST_CH_MAX && sub[5] == 0) {   // testchan get n: shows the key
      int i = sub[4] - '1';
      if (!test_slot_set[i]) {
        snprintf(reply, 40, "testchan %d: empty", i + 1);
      } else {
        char b64[48];
        b64Encode(test_chans[i].secret, test_key_len[i], b64);
        snprintf(reply, 120, "testchan %d: hash %02X, key: %s", i + 1, test_chans[i].hash[0], b64);
      }
    } else {
      int w = snprintf(reply, 60, "testchan %s, %d of %d,", test_on ? "on" : "off", cnt, TEST_CH_MAX);
      for (int i = 0; i < TEST_CH_MAX; i++) {
        if (test_slot_set[i] && w < 100) w += snprintf(reply + w, 20, " %d:%02X", i + 1, test_chans[i].hash[0]);
      }
      snprintf(reply + w, 30, ", replies %lu", (unsigned long)test_replies);
    }
  } else if (strcmp(sub, "on") == 0) {
    if (cnt == 0) {
      strcpy(reply, "Err - testchan key not set (testchan set <key or #name>)");
    } else {
      test_on = true;
      strcpy(reply, "OK - testchan on");
    }
  } else if (strcmp(sub, "off") == 0) {
    test_on = false;
    botQueueDropChannel(BOT_CH_TEST, BOT_CH_TEST + TEST_CH_MAX - 1);   // the test channels' waiting replies go; the bot channel's stay
    strcpy(reply, "OK - testchan off");
  } else if (strcmp(sub, "say") == 0 || memcmp(sub, "say ", 4) == 0) {   // post a text on every test channel
    const char* txt = sub + 3;
    while (*txt == ' ') txt++;
    int prefix = (int)strlen(_prefs.node_name) + 2;   // the channel shows "<node name>: <text>"
    if (prefix > 39) prefix = 39;
    int maxlen = BOT_MSG_MAX - prefix;
    if (cnt == 0) {
      strcpy(reply, "Err - testchan key not set (testchan set <key or #name>)");
    } else if (*txt == 0) {
      strcpy(reply, "Err - testchan say <text>");
    } else if (bot_ans_n + cnt > BOT_ANS_MAX) {
      strcpy(reply, "Err - bot busy, try again in a moment");
    } else {
      int tl = (int)strlen(txt);
      if (tl > maxlen) {
        tl = maxlen;
        while (tl > 0 && (((unsigned char)txt[tl]) & 0xC0) == 0x80) tl--;   // never cut an accented letter / emoji in half
      }
      for (int i = 0; i < TEST_CH_MAX; i++) {
        if (!test_slot_set[i]) continue;
        memcpy(bot_q[bot_q_n], txt, tl);
        bot_q[bot_q_n][tl] = 0;
        botCommit((uint8_t)(BOT_CH_TEST + i), 0, 1, from_channel);
      }
      strcpy(reply, tl < (int)strlen(txt) ? "OK - testchan say queued (cut to fit)" : "OK - testchan say queued");
    }
  } else if (strcmp(sub, "clear") == 0) {
    memset(test_slot_set, 0, sizeof(test_slot_set));
    memset(test_key_len, 0, sizeof(test_key_len));
    memset(test_chans, 0, sizeof(test_chans));
    test_on = false;
    botQueueDropChannel(BOT_CH_TEST, BOT_CH_TEST + TEST_CH_MAX - 1);
    if (_fs) _fs->remove(TEST_KEY_FILE);
    strcpy(reply, "OK - testchan keys cleared");
  } else if (memcmp(sub, "remove ", 7) == 0) {
    const char* arg = sub + 7;
    while (*arg == ' ') arg++;
    int slot = -1;
    if (arg[0] >= '1' && arg[0] <= '0' + TEST_CH_MAX && arg[1] == 0) {
      slot = arg[0] - '1';
    } else {
      uint8_t tmpk[32];
      int len = parseBotKey(arg, tmpk);
      for (int i = 0; len > 0 && i < TEST_CH_MAX; i++) {
        if (test_slot_set[i] && test_key_len[i] == len && memcmp(test_chans[i].secret, tmpk, len) == 0) slot = i;
      }
    }
    if (slot < 0 || !test_slot_set[slot]) {
      strcpy(reply, "Err - no such test channel (testchan remove <1-3, key or #name>)");
    } else {
      test_slot_set[slot] = false;
      test_key_len[slot] = 0;
      memset(&test_chans[slot], 0, sizeof(test_chans[slot]));
      botQueueDropChannel((uint8_t)(BOT_CH_TEST + slot), (uint8_t)(BOT_CH_TEST + slot));
      if (testCount() == 0) test_on = false;
      saveTestKeys();
      snprintf(reply, 60, "OK - test channel %d removed", slot + 1);
    }
  } else if (memcmp(sub, "set ", 4) == 0) {
    const char* key = sub + 4;
    while (*key == ' ') key++;
    int slot = -1;   // -1: first free slot
    if (key[0] >= '1' && key[0] <= '0' + TEST_CH_MAX && key[1] == ' ') {   // testchan set <n> <key>: a chosen slot
      slot = key[0] - '1';
      key += 2;
      while (*key == ' ') key++;
    }
    uint8_t tmpk[32];
    int len = parseBotKey(key, tmpk);
    if (len < 0) {
      strcpy(reply, "Err - key must be #name, or base64 / hex, 16 or 32 bytes");
    } else {
      mesh::GroupChannel tc;
      memset(&tc, 0, sizeof(tc));
      memcpy(tc.secret, tmpk, len);
      mesh::Utils::sha256(tc.hash, sizeof(tc.hash), tc.secret, len);
      int same = -1;   // this key is already one of the test channels
      for (int i = 0; i < TEST_CH_MAX; i++) {
        if (test_slot_set[i] && memcmp(test_chans[i].secret, tc.secret, sizeof(tc.secret)) == 0) same = i;
      }
      if (slot < 0 && same >= 0) {
        snprintf(reply, 60, "OK - already test channel %d (hash %02X)", same + 1, tc.hash[0]);
        return;
      }
      if (slot < 0) {
        for (int i = 0; i < TEST_CH_MAX; i++) {
          if (!test_slot_set[i]) { slot = i; break; }
        }
      }
      if (slot < 0) {
        strcpy(reply, "Err - 3 test channels already set (testchan remove <1-3>)");
        return;
      }
      const char* err = botKeyConflict(tc, BOT_CH_TEST, slot);
      if (err != NULL) {
        strcpy(reply, err);
      } else {
        botQueueDropChannel((uint8_t)(BOT_CH_TEST + slot), (uint8_t)(BOT_CH_TEST + slot));   // (a key that is replaced)
        test_chans[slot] = tc;
        test_key_len[slot] = (uint8_t)len;
        test_slot_set[slot] = true;
        saveTestKeys();
        snprintf(reply, 100, "OK - test channel %d set and saved (hash %02X), test is %s", slot + 1, tc.hash[0], test_on ? "on" : "off");
      }
    }
  } else {
    strcpy(reply, "Err - testchan [get n]|set [n] <key or #name>|remove <n>|clear|on|off|say <text>");
  }
}

// channel commands look like  <battlog all>  <templog Tuna>  <sleep until 21:00 all>
void MyMesh::handleChannelCommand(const char* text, uint32_t ts, int hops) {
  const char* body = strstr(text, ": ");   // "<sender>: <message>"
  if (body == NULL) return;
  body += 2;
  while (*body == ' ') body++;
  int n = (int)strlen(body);
  while (n > 0 && body[n - 1] == ' ') n--;
  if (n < 5 || body[0] != '<' || body[n - 1] != '>') return;
  int inner = n - 2;
  if (inner > CHAN_MSG_MAX) return;
  char buf[CHAN_MSG_MAX + 1];
  memcpy(buf, body + 1, inner);
  buf[inner] = 0;

  // (the poll bot's commands are typed "!poll ..." and handled in cmdbotHear; the old "<poll ...>" form is gone)

  int cmd_len = -1;   // addressed to everyone, or to this repeater by name?
  bool to_all = endsWithTarget(buf, inner, "all", &cmd_len);
  if (!to_all && !endsWithTarget(buf, inner, _prefs.node_name, &cmd_len)) return;
  while (cmd_len > 0 && buf[cmd_len - 1] == ' ') cmd_len--;
  buf[cmd_len] = 0;

  // The whole CLI works on the command channel when the command is addressed to this repeater by name. A command given to 'all'
  // has to be safe to run on every repeater at once: the chanCommandAllowed() list (which the trail bot relay is still limited
  // to) plus a few more read-only commands.
  if (to_all && !chanCommandAllowed(buf, true)) {
    bool read_only = strcmp(buf, "board") == 0 || strcmp(buf, "gps") == 0 || strcmp(buf, "powersaving") == 0
                     || strncmp(buf, "sensor get ", 11) == 0 || strncmp(buf, "sensor list", 11) == 0
                     || strncmp(buf, "region list ", 12) == 0 || strncmp(buf, "region get ", 11) == 0 || strcmp(buf, "region home") == 0;
    if (!read_only) return;
  }

  if (ts <= last_cmd_ts) return;   // replayed or duplicate command
  last_cmd_ts = ts;

  char reply[192];
  reply[0] = 0;
  from_channel = true;
  cmd_to_all = to_all;      // 'beacon <secs>' spreads the first beacon out more for 'all'
  sleep_cmd_flag = false;   // startSleep() sets this if the command starts a sleep
  cmd_hops = hops;          // 'status' reports it
  list_pages_pending = 0;   // 'blockname list' sets this when it wants every page sent
  list_pages_kind = 0;
  if (strcmp(buf, "advert") == 0) {   // flood advert: for 'all' delayed at random 2..60 s so repeaters don't all send at once,
                                      // for one repeater by name only 1..3 s (item 41)
    sendSelfAdvertisement(to_all ? getRNG()->nextInt(2000, 60001) : getRNG()->nextInt(1000, 3001), true);
    strcpy(reply, "OK - advert sent");
  } else if (strcmp(buf, "reboot") == 0) {   // item 46 (named only): reply first, then restart once the reply has gone out (see loop())
    strcpy(reply, "OK - rebooting");
    reboot_pending = true;
    reboot_deadline = futureMillis(REBOOT_WAIT_MS);
  } else if (strncmp(buf, "set tx ", 7) == 0) {   // item 46 (named only): -9..30, the same limit the node applies when it loads its settings
    const char* q = buf + 7;
    while (*q == ' ') q++;
    bool neg = (*q == '-');
    if (neg) q++;
    int val = 0, digits = 0;
    while (*q >= '0' && *q <= '9' && digits < 3) {
      val = val * 10 + (*q - '0');
      q++;
      digits++;
    }
    if (neg) val = -val;
    if (digits == 0 || *q != 0 || val < -9 || val > 30) {
      strcpy(reply, "Err - tx must be -9..30");
    } else {
      char cmd[24];
      snprintf(cmd, sizeof(cmd), "set tx %d", val);
      handleCommand(0, cmd, reply);   // the normal CLI path: stores it, saves it and applies it
      snprintf(reply, 32, "OK - tx %d", val);
    }
  } else if (strncmp(buf, "region load", 11) == 0) {   // 'region load' takes the next lines as region entries until a blank line, which the channel can't send
    strcpy(reply, "Err - region load is serial only");
  } else {
    handleCommand(0, buf, reply);   // (0 = no clock sync from channel messages)
  }
  from_channel = false;
  cmd_to_all = false;
  cmd_hops = -1;
  bool started_sleep = sleep_cmd_flag;
  sleep_cmd_flag = false;
  int more_pages = 0;   // 'blockname list' over the channel: pages after the first, as many as the queue can hold (item 38)
  if (list_pages_pending > 1) {
    int room = CHAN_Q_MAX - (int)chan_q_n - 1;   // queue slots left after the first page
    if (room < 0) room = 0;
    int want = (int)list_pages_pending - 1;
    more_pages = want < room ? want : room;
  }
  if (reply[0] != 0) {
    if ((reply[0] == 'V' || reply[0] == 'C' || reply[0] == '%') && reply[1] == '/') {   // battlog / battpct / templog line: make it fit
      int prefix = (int)strlen(_prefs.node_name) + 2;
      if (prefix > 39) prefix = 39;
      trimLogToFit(reply, 12, prefix);
    }
    chanEnqueue(reply, more_pages ? CHAN_PAIR_GAP_MS : CHAN_GAP_MS);
    if (more_pages) {
      from_channel = true;   // the page layout depends on it (room for the repeater name in front)
      for (int p = 2; p <= 1 + more_pages; p++) {
        char pg[192];
        if (list_pages_kind == 1) formatNeighborList(pg, p);   // item 51
        else formatBlockNameList(pg, p);
        chanEnqueue(pg, p < 1 + more_pages ? CHAN_PAIR_GAP_MS : CHAN_GAP_MS);   // pages about 10 s apart
      }
      from_channel = false;
    }
  }
  list_pages_pending = 0;
  list_pages_kind = 0;
  chan_gap_on = true;
  if (to_all && started_sleep) {
    // a sleep command for 'all': the furthest repeaters answer (and sleep) first, so every reply can still be
    // relayed by nearer repeaters that are awake. 112 s at 0 hops, 10 s less per hop, plus a random 0..8 s.
    int32_t lo = (int32_t)STAGGER_BASE_S - (int32_t)STAGGER_STEP_S * (int32_t)hops;
    if (lo < STAGGER_FLOOR_S) lo = STAGGER_FLOOR_S;
    chan_next_send_at = futureMillis(getRNG()->nextInt(lo * 1000, (lo + STAGGER_SPREAD_S) * 1000 + 1));
  } else if (to_all) {
    // every repeater answers a command for 'all': spread the replies out by a random 5..60 seconds
    chan_next_send_at = futureMillis(getRNG()->nextInt(5000, 60001));
  } else {
    // a command for this repeater by name: nobody else answers, so only a short random 1..3 seconds (item 41)
    chan_next_send_at = futureMillis(getRNG()->nextInt(1000, 3001));
  }
}

// The inner handler trims trailing spaces off the command IN PLACE so that its exact matches work. A command it does not
// own must reach the stock handlers exactly as typed: the app's "clear neighbours" sends "neighbor.remove " (trailing
// space, empty key) and the stock handler matches that space. So the command is saved first and put back if not handled.
bool MyMesh::handleSleepCommands(uint32_t sender_timestamp, char* command, char* reply) {
  char saved[168];
  size_t len = strlen(command);
  if (len >= sizeof(saved)) return handleSleepCommandsInner(sender_timestamp, command, reply);   // (longer than any CLI line)
  memcpy(saved, command, len + 1);
  bool handled = handleSleepCommandsInner(sender_timestamp, command, reply);
  if (!handled) memcpy(command, saved, len + 1);   // not ours: hand it on untouched
  return handled;
}

// ---------------------- Beacon Mode ----------------------
// Posts a chosen message to a chosen channel (#name or key) every N seconds, so a mapping app (e.g. MeshMapper) that
// is out of zone and stuck in passive mode still has something to hear. Off after every boot; only the channel is saved to flash (/beacon_chan).
// A beacon is only sent while the radio is awake: one that falls due during a sleep goes out right after the radio
// wakes, and the interval restarts from there.

// build and flood the beacon, the same way postChannel() does, but on the beacon channel
bool MyMesh::postBeacon() {
  if (!beacon_chan_set || beacon_msg[0] == 0) return false;
  uint8_t temp[5 + CHAN_MSG_MAX + 40];
  uint32_t ts = getRTCClock()->getCurrentTime();
  memcpy(temp, &ts, 4);
  temp[4] = 0;   // TXT_TYPE_PLAIN
  int prefix_len = snprintf((char*)&temp[5], 40, "%s: ", _prefs.node_name);   // <sender>: <msg>
  if (prefix_len > 39) prefix_len = 39;
  int text_len = (int)strlen(beacon_msg);
  if (prefix_len + text_len > CHAN_MSG_MAX) text_len = CHAN_MSG_MAX - prefix_len;
  memcpy(&temp[5 + prefix_len], beacon_msg, text_len);
  temp[5 + prefix_len + text_len] = 0;
  mesh::Packet* pkt = createGroupDatagram(PAYLOAD_TYPE_GRP_TXT, beacon_chan, temp, 5 + prefix_len + text_len);
  if (pkt == NULL) return false;
  sendFloodScoped(default_scope, pkt, 0, _prefs.path_hash_mode + 1);
  return true;
}

void MyMesh::beaconService() {
  if (!beacon_on || sleeping) return;
  if (!millisHasNowPassed(beacon_next_at)) return;
  beacon_next_at = futureMillis((int)(beacon_interval_s * 1000UL));
  if (postBeacon()) beacon_sent++;   // (no free packet buffer: this one is skipped)
}

// beacon <seconds> | beacon off | beacon status | beacon set <#name or key> | beacon send <message>
bool MyMesh::handleBeaconCommand(char* command, char* reply) {
  if (memcmp(command, "beacon", 6) != 0 || (command[6] != 0 && command[6] != ' ')) return false;
  char* sub = command + 6;
  while (*sub == ' ') sub++;

  if (*sub == 0 || strcmp(sub, "status") == 0) {
    char chn[40];
    if (!beacon_chan_set) strcpy(chn, "no channel");
    else if (beacon_is_name) snprintf(chn, sizeof(chn), "%s", beacon_name);
    else snprintf(chn, sizeof(chn), "key, hash %02X", beacon_chan.hash[0]);   // never shows the key
    char head[96];
    int hl = snprintf(head, sizeof(head), "Beacon %s, every %lus, %s, sent %lu", beacon_on ? "on" : "off",
                      (unsigned long)beacon_interval_s, chn, (unsigned long)beacon_sent);
    if (hl >= (int)sizeof(head)) hl = (int)sizeof(head) - 1;
    int max = CLI_REPLY_MAX;
    if (from_channel) {   // over the channel "<node name>: " goes in front of the reply
      int prefix = (int)strlen(_prefs.node_name) + 2;
      if (prefix > 39) prefix = 39;
      if (CHAN_MSG_MAX - prefix < max) max = CHAN_MSG_MAX - prefix;
    }
    const char* m = beacon_msg[0] ? beacon_msg : "(not set)";
    int room = max - hl - 7;   // ". Msg: " + message must fit
    if ((int)strlen(m) > room) {
      snprintf(reply, CLI_REPLY_MAX + 1, "%s. Msg: %.*s...", head, room > 3 ? room - 3 : 0, m);
    } else {
      snprintf(reply, CLI_REPLY_MAX + 1, "%s. Msg: %s", head, m);
    }
    return true;
  }

  if (strcmp(sub, "off") == 0) {
    bool was_on = beacon_on;
    beacon_on = false;
    strcpy(reply, was_on ? "OK - beacon off" : "OK - beacon already off");
    return true;
  }

  if (memcmp(sub, "set", 3) == 0 && (sub[3] == 0 || sub[3] == ' ')) {   // beacon set <#name or key>
    const char* a = sub + 3;
    while (*a == ' ') a++;
    uint8_t tmp[32];
    int len = -1;
    bool is_name = false;
    char name[32];
    name[0] = 0;
    if (*a != 0) {
      if (a[0] == '#') {
        len = hashtagKey(a, tmp);
        is_name = true;
        snprintf(name, sizeof(name), "%s", a);
      } else {
        len = parseChanKey(a, tmp);   // hex or base64 key
        if (len < 0 && strlen(a) <= 30) {   // not a key: take it as a #name typed without the '#'
          name[0] = '#';
          snprintf(&name[1], sizeof(name) - 1, "%s", a);
          len = hashtagKey(name, tmp);
          is_name = true;
        }
      }
    }
    if (len != 16 && len != 32) {
      strcpy(reply, "Err - beacon set <#name or key>");
      return true;
    }
    memset(&beacon_chan, 0, sizeof(beacon_chan));
    memcpy(beacon_chan.secret, tmp, len);
    mesh::Utils::sha256(beacon_chan.hash, sizeof(beacon_chan.hash), beacon_chan.secret, len);   // same as BaseChatMesh::addChannel()
    beacon_chan_set = true;
    beacon_key_len = (uint8_t)len;
    beacon_is_name = is_name;
    if (is_name) {
      for (char* p = name; *p; p++) *p = (char)lowerc((unsigned char)*p);
      memcpy(beacon_name, name, sizeof(beacon_name));
      snprintf(reply, CLI_REPLY_MAX + 1, "OK - beacon channel %s", beacon_name);
    } else {
      beacon_name[0] = 0;
      snprintf(reply, CLI_REPLY_MAX + 1, "OK - beacon channel key, hash %02X", beacon_chan.hash[0]);   // never repeats the key
    }
    saveBeaconChannel();
    return true;
  }

  if (memcmp(sub, "send", 4) == 0 && (sub[4] == 0 || sub[4] == ' ')) {   // beacon send <message>
    const char* a = sub + 4;
    while (*a == ' ') a++;
    if (*a == 0) {
      strcpy(reply, "Err - beacon send <message>");
    } else {
      snprintf(beacon_msg, sizeof(beacon_msg), "%s", a);
      strcpy(reply, "OK - beacon message set");
    }
    return true;
  }

  if (*sub >= '0' && *sub <= '9') {   // beacon <seconds>: set the interval and turn the beacon on
    uint32_t v = 0;
    int digits = 0;
    const char* q = sub;
    while (*q >= '0' && *q <= '9' && digits < 7) {
      v = v * 10 + (uint32_t)(*q - '0');
      q++;
      digits++;
    }
    if (*q != 0 || v < BEACON_MIN_S || v > BEACON_MAX_S) {
      snprintf(reply, CLI_REPLY_MAX + 1, "Err - interval must be %d..%d seconds", BEACON_MIN_S, BEACON_MAX_S);
    } else {
      beacon_interval_s = v;
      if (!beacon_chan_set) {
        strcpy(reply, "Err - interval saved, set a channel first: beacon set <#name or key>");
      } else if (beacon_msg[0] == 0) {
        strcpy(reply, "Err - interval saved, set a message first: beacon send <message>");
      } else {
        beacon_on = true;
        // first beacon: 5..15 s, or 5..60 s for 'all' so repeaters enabled together don't all send at once
        beacon_next_at = futureMillis(cmd_to_all ? getRNG()->nextInt(5000, 60001) : getRNG()->nextInt(5000, 15001));
        snprintf(reply, CLI_REPLY_MAX + 1, "OK - beacon on, every %lus", (unsigned long)beacon_interval_s);
      }
    }
    return true;
  }

  strcpy(reply, "Err - beacon <secs>|off|status|set <#name or key>|send <msg>");
  return true;
}

void MyMesh::saveBeaconChannel() {   // /beacon_chan: key length, is-name flag, 32 bytes key, 32 bytes name
  if (_fs == NULL || !beacon_chan_set) return;
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  _fs->remove(BEACON_FILE);
  File f = _fs->open(BEACON_FILE, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  File f = _fs->open(BEACON_FILE, "w");
#else
  File f = _fs->open(BEACON_FILE, "w", true);
#endif
  if (f) {
    uint8_t buf[66];
    buf[0] = beacon_key_len;
    buf[1] = beacon_is_name ? 1 : 0;
    memcpy(&buf[2], beacon_chan.secret, 32);
    memcpy(&buf[34], beacon_name, 32);
    f.write(buf, sizeof(buf));
    f.close();
  }
}

void MyMesh::loadBeaconChannel() {
  if (_fs == NULL || !_fs->exists(BEACON_FILE)) return;
#if defined(RP2040_PLATFORM)
  File f = _fs->open(BEACON_FILE, "r");
#else
  File f = _fs->open(BEACON_FILE);
#endif
  if (f) {
    uint8_t buf[66];
    int n = f.read(buf, sizeof(buf));
    f.close();
    if (n == 66 && (buf[0] == 16 || buf[0] == 32)) {
      memset(&beacon_chan, 0, sizeof(beacon_chan));
      memcpy(beacon_chan.secret, &buf[2], 32);
      mesh::Utils::sha256(beacon_chan.hash, sizeof(beacon_chan.hash), beacon_chan.secret, buf[0]);
      memcpy(beacon_name, &buf[34], 32);
      beacon_name[31] = 0;
      beacon_is_name = buf[1] != 0;
      beacon_key_len = buf[0];
      beacon_chan_set = true;
    }
  }
}

bool MyMesh::handleSleepCommandsInner(uint32_t sender_timestamp, char* command, char* reply) {
  size_t cl = strlen(command);
  while (cl > 0 && command[cl - 1] == ' ') command[--cl] = 0;   // trim trailing spaces

  if (handleBeaconCommand(command, reply)) return true;   // Beacon Mode

  if (strcmp(command, "sleep cycle on") == 0) {
    if (cycle_active) {
      strcpy(reply, "sleep cycle already running");
      return true;
    }
    unsigned mv = board.getBattMilliVolts();
    if (mv >= CYCLE_STOP_MV) {
      snprintf(reply, 60, "Err - battery %u.%02uV is at/above %u.%02uV", mv / 1000, (mv % 1000) / 10,
               CYCLE_STOP_MV / 1000, (CYCLE_STOP_MV % 1000) / 10);
      return true;
    }
    cycle_active = true;
    startSleep(CYCLE_SLEEP_MS);
    strcpy(reply, "sleep cycle started");
    return true;
  }

  if (strcmp(command, "sleep cycle off") == 0) {
    if (cycle_active) {
      stopSleepCycle();
      strcpy(reply, "sleep cycle stopped");
    } else {
      strcpy(reply, "sleep cycle not running");
    }
    return true;
  }

  if (strcmp(command, "sleep auto on") == 0 || strcmp(command, "sleep auto off") == 0) {
    sleep_auto_enabled = (command[11] == 'o' && command[12] == 'n');
    strcpy(reply, sleep_auto_enabled ? "OK - sleep auto on" : "OK - sleep auto off");
    return true;
  }

  if (memcmp(command, "sleep until ", 12) == 0) {   // 'sleep until HH:MM' (Brisbane time)
    const char* p = &command[12];
    const char* colon = strchr(p, ':');
    if (colon == NULL || p[0] < '0' || p[0] > '9' || colon[1] < '0' || colon[1] > '9') {
      strcpy(reply, "Err - use: sleep until HH:MM (Brisbane time)");
      return true;
    }
    int hh = atoi(p);
    int mm = atoi(colon + 1);
    if (hh < 0 || hh > 23 || mm < 0 || mm > 59) {
      strcpy(reply, "Err - use: sleep until HH:MM (Brisbane time)");
      return true;
    }
    uint32_t now = getRTCClock()->getCurrentTime();
    bool synced = false;
    if (sender_timestamp > now) {   // same rule as 'clock sync': only ever move the clock forward
      getRTCClock()->setCurrentTime(sender_timestamp + 1);
      now = getRTCClock()->getCurrentTime();
      synced = true;
    }
    if (now < CLOCK_VALID_AFTER) {
      strcpy(reply, "Err - clock not set, use: clock sync");
      return true;
    }
    uint32_t sod = (now + BRISBANE_UTC_OFFSET_SECS) % 86400UL;   // seconds since local midnight
    uint32_t target = (uint32_t)hh * 3600UL + (uint32_t)mm * 60UL;
    uint32_t diff = (target + 86400UL - sod) % 86400UL;
    if (diff == 0) diff = 86400UL;
    if (diff < 60) {
      strcpy(reply, "Err - too soon (under 1 min)");
      return true;
    }
    cycle_active = false;   // a manual sleep overrides a running cycle
    startSleep(diff * 1000UL, true);   // wakes exactly at the requested time, however long the radio stays on first
    if (!from_channel) {   // (a command given on the channel gets its normal reply posted instead)
      char note[48];
      snprintf(note, sizeof(note), "Sleeping until %02d:%02d", hh, mm);
      chanEnqueue(note, CHAN_GAP_MS);
    }
    snprintf(reply, 100, "OK - sleeping until %02d:%02d (%lu mins)%s", hh, mm, (unsigned long)((diff + 30) / 60),
             synced ? ", clock synced" : "");
    return true;
  }

  if (memcmp(command, "sleep ", 6) == 0) {   // 'sleep <minutes>'
    int mins = atoi(&command[6]);
    if (mins < 1 || mins > 1440) {
      strcpy(reply, "Err - 1..1440 mins");
    } else {
      cycle_active = false;   // a manual sleep overrides a running cycle
      startSleep((uint32_t)mins * 60000UL);
      sprintf(reply, "OK - sleeping for %d mins", mins);
      if (!from_channel) {
        char note[48];
        snprintf(note, sizeof(note), "Sleeping for %d mins", mins);
        chanEnqueue(note, CHAN_GAP_MS);
      }
    }
    return true;
  }

  if (strcmp(command, "battlog") == 0) {
    formatBattLog(reply);
    return true;
  }

  if (strcmp(command, "battpct") == 0) {
    formatBattPct(reply);
    return true;
  }

  if (strcmp(command, "batttrend") == 0) {
    formatBattTrend(reply);
    return true;
  }

  if (strcmp(command, "status") == 0) {
    formatStatus(reply);
    return true;
  }

  if (strcmp(command, "report") == 0) {   // post the daily report now
    if (!chan_key_set) {
      strcpy(reply, "Err - channel key not set");
    } else if (batt_log_count == 0) {
      strcpy(reply, "Err - no log data yet");
    } else {
      chanDropReports();
      queueReport();
      if (from_channel) reply[0] = 0;   // the report message is the answer
      else strcpy(reply, "OK - report queued");
    }
    return true;
  }

  if (memcmp(command, "channel ", 8) == 0 || strcmp(command, "channel") == 0) {
    const char* sub = command + (command[7] == ' ' ? 8 : 7);
    while (*sub == ' ') sub++;
    if (memcmp(sub, "set ", 4) == 0) {
      const char* key = sub + 4;
      while (*key == ' ') key++;
      uint8_t ctmp[32];
      int clen = parseChanKey(key, ctmp);
      bool is_bot_key = false, is_test_key = false, is_calc_key = false, is_relay_key = false;   // the command channel must differ from the trail bot, test and calculator channels
      if (clen > 0 && (bot_key_set || testCount() > 0 || calc_key_set || relay_key_set)) {
        mesh::GroupChannel cc;
        memset(&cc, 0, sizeof(cc));
        memcpy(cc.secret, ctmp, clen);
        mesh::Utils::sha256(cc.hash, sizeof(cc.hash), cc.secret, clen);
        is_bot_key = bot_key_set && (memcmp(cc.secret, bot_chan.secret, sizeof(cc.secret)) == 0 || cc.hash[0] == bot_chan.hash[0]);
        for (int ti = 0; ti < TEST_CH_MAX; ti++) {
          if (test_slot_set[ti] && (memcmp(cc.secret, test_chans[ti].secret, sizeof(cc.secret)) == 0 || cc.hash[0] == test_chans[ti].hash[0]))
            is_test_key = true;
        }
        is_calc_key = calc_key_set && (memcmp(cc.secret, calc_chan.secret, sizeof(cc.secret)) == 0 || cc.hash[0] == calc_chan.hash[0]);
        is_relay_key = relay_key_set && (memcmp(cc.secret, relay_chan.secret, sizeof(cc.secret)) == 0 || cc.hash[0] == relay_chan.hash[0]);
      }
      if (is_bot_key) {
        strcpy(reply, "Err - that key (or its hash) is the trail bot channel");
      } else if (is_test_key) {
        strcpy(reply, "Err - that key (or its hash) is a test channel");
      } else if (is_calc_key) {
        strcpy(reply, "Err - that key (or its hash) is the calculator channel");
      } else if (is_relay_key) {
        strcpy(reply, "Err - that key (or its hash) is the relay channel");
      } else if (setChannelKey(key)) {
        saveChannelKey();
        strcpy(reply, "OK - channel key set and saved");
      } else {
        strcpy(reply, "Err - key must be base64 or hex, 16 or 32 bytes");
      }
    } else if (strcmp(sub, "get") == 0) {
      if (!chan_key_set) {
        strcpy(reply, "channel key not set");
      } else {
        char b64[48];
        b64Encode(chan.secret, chan_key_len, b64);
        snprintf(reply, 100, "key: %s", b64);
      }
    } else if (strcmp(sub, "clear") == 0) {
      chan_key_set = false;
      chan_key_len = 0;
      memset(&chan, 0, sizeof(chan));
      chan_q_n = 0;
      if (_fs) _fs->remove(CHAN_KEY_FILE);
      strcpy(reply, "OK - channel key cleared");
    } else {
      strcpy(reply, "Err - channel set <key>|get|clear");
    }
    return true;
  }

  if (strcmp(command, "say") == 0) {
    strcpy(reply, "Err - say <text>");
    return true;
  }
  if (memcmp(command, "say ", 4) == 0) {
    const char* text = command + 4;
    while (*text == ' ') text++;
    if (*text == 0) {
      strcpy(reply, "Err - say <text>");
    } else if (!chan_key_set) {
      strcpy(reply, "Err - channel key not set");
    } else {
      int prefix = (int)strlen(_prefs.node_name) + 2;
      if (prefix > 39) prefix = 39;
      int maxlen = CHAN_MSG_MAX - prefix;
      if ((int)strlen(text) > maxlen) {
        snprintf(reply, 60, "Err - too long (max %d chars)", maxlen);
      } else {
        strcpy(reply, postChannel(text) ? "OK - posted" : "Err - unable to send");
      }
    }
    return true;
  }

  if (strcmp(command, "templog") == 0) {
    formatTempLog(reply);
    return true;
  }

  {   // item 52: 'discover neighbors' / 'discover neighbours' (and the stock 'discover.neighbors' over the channel)
    bool spaced = strcmp(command, "discover neighbors") == 0 || strcmp(command, "discover neighbours") == 0;
    if (spaced || (from_channel && strcmp(command, "discover.neighbors") == 0)) {
      sendNodeDiscoverReq();   // the stock zero-hop discovery request; answers within about a minute are added to the neighbour table
      strcpy(reply, "OK - discover sent");
      if (from_channel) {      // a follow-up message once the answers are in
        disc_heard = 0;
        disc_new = 0;
        disc_report_on = true;
        disc_report_at = futureMillis(DISCOVER_REPORT_MS);
      }
      return true;
    }
  }

  if (memcmp(command, "snr", 3) == 0 && (command[3] == 0 || command[3] == ' ')) {   // item 50
    const char* arg = command + 3;
    while (*arg == ' ') arg++;
    formatSnrReply(reply, arg);   // no id, or a bad one: the reply says how to use it
    return true;
  }

  {   // item 51: 'neighbors summary' and 'neighbors list [page]' (the bare CLI 'neighbors' stays the stock command)
    int nb_len = memcmp(command, "neighbors", 9) == 0 ? 9 : (memcmp(command, "neighbours", 10) == 0 ? 10 : 0);
    if (nb_len && (command[nb_len] == 0 || command[nb_len] == ' ')) {
      const char* sub = command + nb_len;
      while (*sub == ' ') sub++;
      if (*sub == 0) {
        if (from_channel) {
          formatNeighborSummary(reply);   // over the channel a bare 'neighbors' is the summary
        } else if (nb_len == 10) {
          formatNeighborsReply(reply);    // the British spelling is not a stock command: give the stock output
        } else {
          return false;                   // stock 'neighbors'
        }
      } else if (strcmp(sub, "alert on") == 0 || strcmp(sub, "alert off") == 0) {   // item 53
        neighbor_alert_enabled = (sub[7] == 'n');
        strcpy(reply, neighbor_alert_enabled ? "OK - neighbors alert on" : "OK - neighbors alert off");
      } else if (strcmp(sub, "alert") == 0) {
        strcpy(reply, neighbor_alert_enabled ? "neighbors alert on" : "neighbors alert off");
      } else if (strcmp(sub, "summary") == 0) {
        formatNeighborSummary(reply);
      } else if (strcmp(sub, "list") == 0 || memcmp(sub, "list ", 5) == 0) {
        int pages = formatNeighborList(reply, sub[4] == ' ' ? atoi(&sub[5]) : 1);
        if (from_channel && sub[4] != ' ' && pages > 1) {   // no page number over the channel: send every page
          list_pages_pending = (uint8_t)pages;
          list_pages_kind = 1;
        }
      } else {
        strcpy(reply, "Err - neighbors summary|list [page]|alert");
      }
      return true;
    }
  }

  if (memcmp(command, "blockhop", 8) == 0 && (command[8] == 0 || command[8] == ' ')) {
    const char* sub = command + 8;
    while (*sub == ' ') sub++;
    if (strcmp(sub, "list") == 0 || memcmp(sub, "list ", 5) == 0) {
      formatBlockHopList(reply, sub[4] == ' ' ? atoi(&sub[5]) : 1);
    } else if (strcmp(sub, "auto on") == 0 || strcmp(sub, "auto off") == 0) {
      blockhop_auto_enabled = (sub[6] == 'n');   // item 49
      strcpy(reply, blockhop_auto_enabled ? "OK - blockhop auto on" : "OK - blockhop auto off");
    } else if (strcmp(sub, "auto") == 0) {
      strcpy(reply, blockhop_auto_enabled ? "blockhop auto on" : "blockhop auto off");
    } else if (strcmp(sub, "clear") == 0) {
      memset(blockhop, 0, sizeof(blockhop));
      strcpy(reply, "OK - blockhop cleared");
    } else if (memcmp(sub, "add ", 4) == 0 || memcmp(sub, "remove ", 7) == 0) {
      bool is_add = (sub[0] == 'a');
      const char* hex = sub + (is_add ? 4 : 7);
      while (*hex == ' ') hex++;
      uint8_t key[3];
      int len = parseHexId(hex, key);
      if (len == 0) {
        strcpy(reply, "Err - id must be 2, 4 or 6 hex chars");
      } else if (is_add) {
        blockHopAdd(key, (uint8_t)len, false);
        strcpy(reply, "OK - blocked");
      } else {
        int removed = 0;
        for (int i = 0; i < MAX_BLOCKHOP; i++) {
          if (blockhop[i].len == len && memcmp(blockhop[i].key, key, len) == 0) {
            memset(&blockhop[i], 0, sizeof(blockhop[i]));
            removed++;
          }
        }
        strcpy(reply, removed ? "OK - removed" : "Err - not in list");
      }
    } else {
      strcpy(reply, "Err - blockhop add|remove|list|clear|auto");
    }
    return true;
  }

  if (memcmp(command, "blockname", 9) == 0 && (command[9] == 0 || command[9] == ' ')) {
    const char* sub = command + 9;
    while (*sub == ' ') sub++;
    if (strcmp(sub, "list") == 0 || memcmp(sub, "list ", 5) == 0) {
      int pages = formatBlockNameList(reply, sub[4] == ' ' ? atoi(&sub[5]) : 1);
      if (from_channel && sub[4] != ' ' && pages > 1) list_pages_pending = (uint8_t)pages;   // no page number over the channel: send every page
    } else if (strcmp(sub, "clear") == 0) {
      memset(blockname, 0, sizeof(blockname));
      strcpy(reply, "OK - blockname cleared");
    } else if (memcmp(sub, "add ", 4) == 0 || memcmp(sub, "remove ", 7) == 0) {
      bool is_add = (sub[0] == 'a');
      const char* name = sub + (is_add ? 4 : 7);
      while (*name == ' ') name++;
      size_t nl = strlen(name);
      if (nl == 0) {
        strcpy(reply, "Err - name missing");
      } else if (nl >= BLOCKNAME_LEN) {
        snprintf(reply, 40, "Err - name max %d chars", BLOCKNAME_LEN - 1);
      } else if (is_add) {
        if (strcmp(name, "*") == 0) {
          strcpy(reply, "Err - '*' alone would block everyone");
        } else {
          int free_idx = -1;
          bool listed = false;
          for (int i = 0; i < MAX_BLOCKNAME; i++) {
            if (blockname[i].name[0] == 0) {
              if (free_idx < 0) free_idx = i;
            } else if (eqNoCase(blockname[i].name, name)) {
              listed = true;
            }
          }
          if (listed) {
            strcpy(reply, "OK - already listed");
          } else if (free_idx < 0) {
            snprintf(reply, 40, "Err - blockname list full (%d)", MAX_BLOCKNAME);
          } else {
            memset(&blockname[free_idx], 0, sizeof(blockname[free_idx]));
            strncpy(blockname[free_idx].name, name, BLOCKNAME_LEN - 1);
            strcpy(reply, "OK - blocked");
          }
        }
      } else {
        int removed = 0;
        for (int i = 0; i < MAX_BLOCKNAME; i++) {
          if (blockname[i].name[0] && eqNoCase(blockname[i].name, name)) {
            memset(&blockname[i], 0, sizeof(blockname[i]));
            removed++;
          }
        }
        strcpy(reply, removed ? "OK - removed" : "Err - not in list");
      }
    } else {
      strcpy(reply, "Err - blockname add|remove|list|clear");
    }
    return true;
  }

  if (memcmp(command, "filterchan", 10) == 0 && (command[10] == 0 || command[10] == ' ')) {
    const char* sub = command + 10;
    while (*sub == ' ') sub++;
    if (*sub == 0 || strcmp(sub, "get") == 0) {   // slots with the channel hash, never the keys
      int pos = 0;
      reply[0] = 0;
      for (int i = 0; i < MAX_FILTER_KEYS; i++) {
        const FilterKey& k = filter_keys[i];
        if (k.set) pos += snprintf(&reply[pos], 40, "%s%d: set (hash %02X)", i ? " | " : "", i + 1, k.ch.hash[0]);
        else pos += snprintf(&reply[pos], 40, "%s%d: empty", i ? " | " : "", i + 1);
      }
      snprintf(&reply[pos], 40, " | Public: built in");
    } else if (memcmp(sub, "get ", 4) == 0) {    // full key of one slot: CLI only
      if (from_channel) {
        strcpy(reply, "Err - filterchan get <slot> is CLI only");
      } else {
        int slot = atoi(&sub[4]);
        if (slot < 1 || slot > MAX_FILTER_KEYS) {
          strcpy(reply, "Err - filterchan get <1-4>");
        } else if (!filter_keys[slot - 1].set) {
          snprintf(reply, 40, "%d: empty", slot);
        } else {
          char b64[48];
          b64Encode(filter_keys[slot - 1].ch.secret, filter_keys[slot - 1].len, b64);
          snprintf(reply, 100, "%d: key: %s", slot, b64);
        }
      }
    } else if (memcmp(sub, "set ", 4) == 0) {   // 'filterchan set <key or #name>': goes in the first empty slot (item 37)
      const char* p = sub + 4;
      while (*p == ' ') p++;
      uint8_t tmp[32];
      int len = (*p == 0) ? -1 : parseChanKey(p, tmp);
      if (len < 0) {
        strcpy(reply, "Err - give a base64/hex key (16 or 32 bytes) or a #name");
      } else {
        mesh::GroupChannel cand;
        memset(&cand, 0, sizeof(cand));
        memcpy(cand.secret, tmp, len);
        mesh::Utils::sha256(cand.hash, sizeof(cand.hash), cand.secret, len);   // same as BaseChatMesh::addChannel()
        int existing = -1, free_idx = -1;
        for (int i = 0; i < MAX_FILTER_KEYS; i++) {
          const FilterKey& k = filter_keys[i];
          if (k.set) {
            if (k.len == len && memcmp(k.ch.secret, cand.secret, sizeof(cand.secret)) == 0) existing = i;
          } else if (free_idx < 0) {
            free_idx = i;
          }
        }
        if (existing >= 0) {
          snprintf(reply, 60, "OK - filterchan %d already set (hash %02X)", existing + 1, cand.hash[0]);
        } else if (free_idx < 0) {
          snprintf(reply, 80, "Err - filterchan full (%d), use filterchan clear <slot> first", MAX_FILTER_KEYS);
        } else {
          FilterKey& k = filter_keys[free_idx];
          memset(&k, 0, sizeof(k));
          k.ch = cand;
          k.len = (uint8_t)len;
          k.set = true;
          snprintf(reply, 60, "OK - filterchan %d set (hash %02X)", free_idx + 1, k.ch.hash[0]);   // never repeats the key
        }
      }
    } else if (memcmp(sub, "clear", 5) == 0 && (sub[5] == 0 || sub[5] == ' ')) {
      const char* a = sub + 5;
      while (*a == ' ') a++;
      if (strcmp(a, "all") == 0) {
        memset(filter_keys, 0, sizeof(filter_keys));
        strcpy(reply, "OK - filterchan keys cleared");
      } else {
        int slot = atoi(a);
        if (*a == 0 || slot < 1 || slot > MAX_FILTER_KEYS) {
          strcpy(reply, "Err - filterchan clear <1-4>|all");
        } else {
          memset(&filter_keys[slot - 1], 0, sizeof(filter_keys[slot - 1]));
          snprintf(reply, 40, "OK - filterchan %d cleared", slot);
        }
      }
    } else {
      strcpy(reply, "Err - filterchan get|set <key or #name>|clear <slot>|all");
    }
    return true;
  }

  if (memcmp(command, "chanallow", 9) == 0 && (command[9] == 0 || command[9] == ' ')) {
    const char* sub = command + 9;
    while (*sub == ' ') sub++;
    if (*sub == 0) {
      char cmdh[8], extra[CHANALLOW_SLOTS * 3 + 1];
      if (chan_key_set) snprintf(cmdh, sizeof(cmdh), "%02X", chan.hash[0]);
      else strcpy(cmdh, "-");
      if (chanallow_extra_n == 0) {
        strcpy(extra, "-");
      } else {   // "A1,3F,7C", in the order added
        extra[0] = 0;
        for (uint8_t i = 0; i < chanallow_extra_n; i++) {
          char one[4];
          snprintf(one, sizeof(one), i ? ",%02X" : "%02X", chanallow_extra_hash[i]);
          strcat(extra, one);
        }
      }
      char upstr[24];   // uptime covers the same period as the counters (both reset at reboot), so counters / uptime estimate the power saving, item 48
      fmtUptime(upstr, sizeof(upstr), (unsigned long)(uptime_millis / 1000ULL));
      snprintf(reply, 130, "chanallow %s, cmd %s, Public %02X, extra %s, dropped msgs %lu, adverts %lu, up %s", chanallow_on ? "on" : "off",
               cmdh, public_chan.hash[0], extra, (unsigned long)chanallow_dropped, (unsigned long)chanallow_adv_dropped, upstr);
    } else if (strcmp(sub, "on") == 0 || strcmp(sub, "off") == 0) {
      chanallow_on = (sub[1] == 'n');
      strcpy(reply, chanallow_on ? "OK - chanallow on" : "OK - chanallow off");
    } else if (strcmp(sub, "clear") == 0) {
      chanallow_extra_n = 0;
      memset(chanallow_extra_hash, 0, sizeof(chanallow_extra_hash));
      strcpy(reply, "OK - extra channel cleared");
    } else if (memcmp(sub, "set ", 4) == 0) {
      const char* a = sub + 4;
      while (*a == ' ') a++;
      if (strlen(a) == 2 && hexNibble(a[0]) >= 0 && hexNibble(a[1]) >= 0) {   // a 2 character hash
        chanAllowAdd((uint8_t)((hexNibble(a[0]) << 4) | hexNibble(a[1])), reply);
      } else if (from_channel && a[0] != '#') {   // a key never goes over the channel (a #name is public, so it may)
        strcpy(reply, "Err - over the channel give a 2 character hash or a #name");
      } else {
        uint8_t tmp[32];
        int len = parseChanKey(a, tmp);   // a base64/hex key (CLI only) or a #name
        if (len < 0) {
          strcpy(reply, a[0] == '#' ? "Err - bad #name (printable, no spaces, max 31)"
                                    : "Err - give a 2 character hash, a #name, or a base64/hex key (16 or 32 bytes)");
        } else {
          mesh::GroupChannel tmpc;
          memset(&tmpc, 0, sizeof(tmpc));
          memcpy(tmpc.secret, tmp, len);
          mesh::Utils::sha256(tmpc.hash, sizeof(tmpc.hash), tmpc.secret, len);
          chanAllowAdd(tmpc.hash[0], reply);
        }
      }
    } else {
      strcpy(reply, "Err - chanallow on|off|set <hash, key or #name>|clear");
    }
    return true;
  }

  // trail info bot (item 32): its own channel key. CLI: botchan [get] | set <key or #name> | clear | on | off
  //   also: botchan say <text>  (posts <text> to the bot channel, as this repeater)
  // all of them work over the command channel too, e.g. <botchan say hello all>  <botchan set <key> Tuna>
  // 'testchan' is the same for the #test channel (it answers only '!test', '!ping' and the radio-check phrases)
  if (memcmp(command, "botchan", 7) == 0 && (command[7] == 0 || command[7] == ' ')) {
    const char* sub = command + 7;
    while (*sub == ' ') sub++;
    botChanCommand(sub, reply);
    return true;
  }
  if (memcmp(command, "testchan", 8) == 0 && (command[8] == 0 || command[8] == ' ')) {
    const char* sub = command + 8;
    while (*sub == ' ') sub++;
    testChanCommand(sub, reply);
    return true;
  }
  if (memcmp(command, "calcchan", 8) == 0 && (command[8] == 0 || command[8] == ' ')) {   // calculator channel: get / set / clear / on / off / say
    const char* sub = command + 8;
    while (*sub == ' ') sub++;
    calcChanCommand(sub, reply);
    return true;
  }
  if (memcmp(command, "relaychan", 9) == 0 && (command[9] == 0 || command[9] == ' ')) {   // relay channel: get / set / clear / on / off / say / relay ...
    const char* sub = command + 9;
    while (*sub == ' ') sub++;
    relayChanCommand(sub, reply);
    return true;
  }

  return false;
}

bool MyMesh::formatFileSystem() {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  return InternalFS.format();
#elif defined(RP2040_PLATFORM)
  return LittleFS.format();
#elif defined(ESP32)
  return SPIFFS.format();
#else
#error "need to implement file system erase"
  return false;
#endif
}

void MyMesh::sendSelfAdvertisement(int delay_millis, bool flood) {
  mesh::Packet *pkt = createSelfAdvert();
  if (pkt) {
    if (flood) {
      sendFloodScoped(default_scope, pkt, delay_millis, _prefs.path_hash_mode + 1);
    } else {
      sendZeroHop(pkt, delay_millis);
    }
  } else {
    MESH_DEBUG_PRINTLN("ERROR: unable to create advertisement packet!");
  }
}

void MyMesh::updateAdvertTimer() {
  if (_prefs.advert_interval > 0) { // schedule local advert timer
    next_local_advert = futureMillis(((uint32_t)_prefs.advert_interval) * 2 * 60 * 1000);
  } else {
    next_local_advert = 0; // stop the timer
  }
}

void MyMesh::updateFloodAdvertTimer() {
  if (_prefs.flood_advert_interval > 0) { // schedule flood advert timer
    next_flood_advert = futureMillis(((uint32_t)_prefs.flood_advert_interval) * 60 * 60 * 1000);
  } else {
    next_flood_advert = 0; // stop the timer
  }
}

void MyMesh::dumpLogFile() {
#if defined(RP2040_PLATFORM)
  File f = _fs->open(PACKET_LOG_FILE, "r");
#else
  File f = _fs->open(PACKET_LOG_FILE);
#endif
  if (f) {
    while (f.available()) {
      int c = f.read();
      if (c < 0) break;
      Serial.print((char)c);
    }
    f.close();
  }
}

void MyMesh::setTxPower(int8_t power_dbm) {
  radio_driver.setTxPower(power_dbm);
}

bool MyMesh::setRxBoostedGain(bool enable) {
  return radio_driver.setRxBoostedGainMode(enable);
}

#if defined(USE_LR2021)
bool MyMesh::configSideDetectors(const uint8_t sideDetSFs[], uint8_t num, float bw) {
  return radio_driver.configSideDetectors(sideDetSFs, num, bw);
}
#endif

void MyMesh::formatNeighborsReply(char *reply) {
  char *dp = reply;

#if MAX_NEIGHBOURS
  // create copy of neighbours list, skipping empty entries so we can sort it separately from main list
  int16_t neighbours_count = 0;
  NeighbourInfo* sorted_neighbours[MAX_NEIGHBOURS];
  for (int i = 0; i < MAX_NEIGHBOURS; i++) {
    auto neighbour = &neighbours[i];
    if (neighbour->heard_timestamp > 0) {
      sorted_neighbours[neighbours_count] = neighbour;
      neighbours_count++;
    }
  }

  // sort neighbours newest to oldest
  std::sort(sorted_neighbours, sorted_neighbours + neighbours_count, [](const NeighbourInfo* a, const NeighbourInfo* b) {
    return a->heard_timestamp > b->heard_timestamp; // desc
  });

  for (int i = 0; i < neighbours_count && dp - reply < 134; i++) {
    NeighbourInfo *neighbour = sorted_neighbours[i];

    // add new line if not first item
    if (i > 0) *dp++ = '\n';

    char hex[10];
    // get 4 bytes of neighbour id as hex
    mesh::Utils::toHex(hex, neighbour->id.pub_key, 4);

    // add next neighbour
    uint32_t secs_ago = getRTCClock()->getCurrentTime() - neighbour->heard_timestamp;
    sprintf(dp, "%s:%d:%d", hex, secs_ago, neighbour->snr);
    while (*dp)
      dp++; // find end of string
  }
#endif
  if (dp == reply) { // no neighbours, need empty response
    strcpy(dp, "-none-");
    dp += 6;
  }
  *dp = 0; // null terminator
}

void MyMesh::removeNeighbor(const uint8_t *pubkey, int key_len) {
#if MAX_NEIGHBOURS
  for (int i = 0; i < MAX_NEIGHBOURS; i++) {
    NeighbourInfo *neighbour = &neighbours[i];
    if (memcmp(neighbour->id.pub_key, pubkey, key_len) == 0) {
      neighbours[i] = NeighbourInfo(); // clear neighbour entry
    }
  }
#endif
}

void MyMesh::startRegionsLoad() {
  temp_map.resetFrom(region_map);   // rebuild regions in a temp instance
  memset(load_stack, 0, sizeof(load_stack));
  load_stack[0] = &temp_map.getWildcard();
  region_load_active = true;
}

bool MyMesh::saveRegions() {
  return region_map.save(_fs);
}

void MyMesh::onDefaultRegionChanged(const RegionEntry* r) {
  if (r) {
    region_map.getTransportKeysFor(*r, &default_scope, 1);
  } else {
    memset(default_scope.key, 0, sizeof(default_scope.key));
  }
}

void MyMesh::formatStatsReply(char *reply) {
  StatsFormatHelper::formatCoreStats(reply, board, *_ms, _err_flags, _mgr);
}

void MyMesh::formatRadioStatsReply(char *reply) {
  StatsFormatHelper::formatRadioStats(reply, _radio, radio_driver, getTotalAirTime(), getReceiveAirTime());
}

void MyMesh::formatPacketStatsReply(char *reply) {
  StatsFormatHelper::formatPacketStats(reply, radio_driver, getNumSentFlood(), getNumSentDirect(), 
                                       getNumRecvFlood(), getNumRecvDirect());
}

void MyMesh::saveIdentity(const mesh::LocalIdentity &new_id) {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  IdentityStore store(*_fs, "");
#elif defined(ESP32)
  IdentityStore store(*_fs, "/identity");
#elif defined(RP2040_PLATFORM)
  IdentityStore store(*_fs, "/identity");
#else
#error "need to define saveIdentity()"
#endif
  store.save("_main", new_id);
}

void MyMesh::clearStats() {
  radio_driver.resetStats();
  resetStats();
  ((SimpleMeshTables *)getTables())->resetStats();
}

void MyMesh::handleCommand(uint32_t sender_timestamp, char *command, char *reply) {
  if (region_load_active) {
    if (StrHelper::isBlank(command)) {  // empty/blank line, signal to terminate 'load' operation
      region_map = temp_map;  // copy over the temp instance as new current map
      region_load_active = false;

      sprintf(reply, "OK - loaded %d regions", region_map.getCount());
    } else {
      char *np = command;
      while (*np == ' ') np++;   // skip indent
      int indent = np - command;

      char *ep = np;
      while (RegionMap::is_name_char(*ep)) ep++;
      if (*ep) { *ep++ = 0; }  // set null terminator for end of name

      while (*ep && *ep != 'F') ep++;  // look for (optional) flags

      if (indent > 0 && indent < 8 && strlen(np) > 0) {
        auto parent = load_stack[indent - 1];
        if (parent) {
          auto old = region_map.findByName(np);
          auto nw = temp_map.putRegion(np, parent->id, old ? old->id : 0);  // carry-over the current ID (if name already exists)
          if (nw) {
            nw->flags = old ? old->flags : (*ep == 'F' ? 0 : REGION_DENY_FLOOD);   // carry-over flags from curr

            load_stack[indent] = nw;  // keep pointers to parent regions, to resolve parent_id's
          }
        }
      }
      reply[0] = 0;
    }
    return;
  }

  while (*command == ' ') command++; // skip leading spaces

  if (strlen(command) > 4 && command[2] == '|') { // optional prefix (for companion radio CLI)
    memcpy(reply, command, 3);                    // reflect the prefix back
    reply += 3;
    command += 3;
  }

  if (handleSleepCommands(sender_timestamp, command, reply)) return;   // sleep*, battlog, blockhop

  // handle ACL related commands
  if (memcmp(command, "setperm ", 8) == 0) {   // format:  setperm {pubkey-hex} {permissions-int8}
    char* hex = &command[8];
    char* sp = strchr(hex, ' ');   // look for separator char
    if (sp == NULL) {
      strcpy(reply, "Err - bad params");
    } else {
      *sp++ = 0;   // replace space with null terminator

      uint8_t pubkey[PUB_KEY_SIZE];
      int hex_len = min(sp - hex, PUB_KEY_SIZE*2);
      if (mesh::Utils::fromHex(pubkey, hex_len / 2, hex)) {
        uint8_t perms = atoi(sp);
        if (acl.applyPermissions(self_id, pubkey, hex_len / 2, perms)) {
          dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);   // trigger acl.save()
          strcpy(reply, "OK");
        } else {
          strcpy(reply, "Err - invalid params");
        }
      } else {
        strcpy(reply, "Err - bad pubkey");
      }
    }
  } else if (sender_timestamp == 0 && strcmp(command, "get acl") == 0) {
    Serial.println("ACL:");
    for (int i = 0; i < acl.getNumClients(); i++) {
      auto c = acl.getClientByIdx(i);
      if (c->permissions == 0) continue;  // skip deleted (or guest) entries

      Serial.printf("%02X ", c->permissions);
      mesh::Utils::printHex(Serial, c->id.pub_key, PUB_KEY_SIZE);
      Serial.printf("\n");
    }
    reply[0] = 0;
  } else if (memcmp(command, "discover.neighbors", 18) == 0) {
    const char* sub = command + 18;
    while (*sub == ' ') sub++;
    if (*sub != 0) {
      strcpy(reply, "Err - discover.neighbors has no options");
    } else {
      sendNodeDiscoverReq();
      strcpy(reply, "OK - Discover sent");
    }
  } else{
    _cli.handleCommand(sender_timestamp, command, reply);  // common CLI commands
  }
}

// ---- reminders (RemindBot.h) -------------------------------------------------------------------------------------------------
// The decision (post / wake / sleep again) is remindSleepStep() in RemindBot.h, a pure function that is simulated on a computer.
//   RS_POST        a reminder is due and the radio is awake: queue "@[name] reminder: text" on the bot channel
//   RS_WAKE        asleep in a sleep CYCLE, battery not low, the normal wake is not near: wake the radio now for the reminder
//   RS_SLEEP_AGAIN the radio was woken only for a reminder and it has gone out: sleep until the ORIGINAL wake time
// A manual "sleep <mins>" / "sleep until" and a low-battery cycle are never woken early: the reminder goes out at the next wake.
int MyMesh::remindDecide(bool radio_quiet, uint32_t* now_out) {
  if (rem_awake && (sleeping || !cycle_active)) rem_awake = false;   // somebody else put the radio to sleep, or stopped the cycle: nothing to restore
  if (!rem_awake && remindCount() == 0) return RS_NONE;
  uint32_t now = getRTCClock()->getCurrentTime();
  *now_out = now;
  RemindSleepIn in;
  memset(&in, 0, sizeof(in));
  in.clock_ok = now >= CLOCK_VALID_AFTER;
  in.now_utc = now;
  if (in.clock_ok) remindPurge(now);   // more than 2 hours late: dropped
  in.next_due = remindNextDue();
  in.bot_ready = bot_key_set && bot_on;
  in.sleeping = sleeping;
  in.cycle_active = cycle_active;
  in.rem_awake = rem_awake;
  in.queue_room = bot_ans_n < BOT_ANS_MAX;
  in.queue_empty = bot_q_n == 0 && chan_q_n == 0 && !relay_active && poll_cur < 0 && !hasPendingWork();
  in.radio_quiet = radio_quiet;
  in.ms_to_wake = (long)((rem_awake ? rem_back_at : sleep_wake_at) - millis());
  if (sleeping && cycle_active && in.next_due != 0 && in.clock_ok && now + (uint32_t)REM_LEAD_S >= in.next_due)
    in.batt_ok = board.getBattMilliVolts() >= BATT_LOW_MV;   // the battery is read only when a wake is being considered
  return remindSleepStep(&in);
}

void MyMesh::remindService() {
  uint32_t now = 0;
  int act = remindDecide(!busy_armed || millisHasNowPassed(busy_until), &now);
  if (act == RS_POST) {
    RemindItem it;
    if (remindTakeDue(now, &it)) {
      int prefix = (int)strlen(_prefs.node_name) + 2;   // the channel shows "<node name>: <text>"
      if (prefix > 39) prefix = 39;
      remindFormat(&it, now, BOT_MSG_MAX - prefix, bot_q[bot_q_n], sizeof(bot_q[0]));
      botCommit(BOT_CH_BOT, 0, 1, false);   // nobody asked just now: no cooldown, and no random 2 to 10 s delay
    }
  } else if (act == RS_WAKE) {
    rem_back_at = sleep_wake_at;   // the normal wake time: restored when the reminder has gone out
    rem_awake = true;
    radioWake();
  }
}

bool MyMesh::remindSleepBack(bool radio_quiet) {
  uint32_t now = 0;
  if (remindDecide(radio_quiet, &now) != RS_SLEEP_AGAIN) return false;
  rem_awake = false;
  long remain = (long)(rem_back_at - millis());
  if (remain < 1000) remain = 1000;   // (the normal wake is due: the next pass wakes the radio the normal way)
  radioSleep((uint32_t)remain);
  return true;
}

void MyMesh::loop() {
  cmdbotNow();   // keeps the command channel bot clock from missing a millis() wrap
  watchdogService();   // radio health checks (item 43)
  // battery monitor: every 5 min (also runs while the radio sleeps)
  if (!batt_check_armed) {
    batt_check_armed = true;
    next_batt_check = futureMillis(BATT_CHECK_MS);
  } else if (millisHasNowPassed(next_batt_check)) {
    next_batt_check = futureMillis(BATT_CHECK_MS);
    batteryMonitor();
  }

  if (boot_notice_pending) {   // 'Rebooted' notice 20 to 60 seconds after start-up (needs the saved channel key)
    if (!boot_notice_armed) {
      boot_notice_armed = true;
      boot_notice_at = futureMillis(getRNG()->nextInt(20000, 60001));
    } else if (millisHasNowPassed(boot_notice_at)) {
      boot_notice_pending = false;
      unsigned mv = board.getBattMilliVolts();
      char msg[CHAN_MSG_MAX + 1];
      const char* why = "";   // why the node restarted (nRF52 boards with power management only)
#ifdef NRF52_POWER_MANAGEMENT
      uint32_t rr = board.getResetReason();   // RESETREAS register captured at boot
      if (rr & 0x00000002UL)      why = " (watchdog)";
      else if (rr & 0x00000008UL) why = " (cpu lockup)";
      else if (rr & 0x00000001UL) why = " (reset button)";
      else if (rr & 0x00000004UL) why = " (restart)";
      else if (rr & 0x001F0000UL) why = " (woke from deep sleep)";
      else                        why = " (power loss)";
#endif
      snprintf(msg, sizeof(msg), "Rebooted%s, battery %u.%02uV", why, mv / 1000, (mv % 1000) / 10);
      chanEnqueue(msg, CHAN_PAIR_GAP_MS);
      if (!setup_bot.active()) setup_bot.bootPrompt(millis());   // "Run setup?" follows the reboot notice
    }
  }
  setup_bot.tick(millis());
  if (millisHasNowPassed(su_check_at)) {
    su_check_at = futureMillis(3000);
    suSaveIfChanged();
  }
  dailyReport();           // 24h report timer (counts while asleep too)
  blockNoticeService();    // announce newly auto-blocked repeaters
  discoverReportService();   // item 52
  remindService();   // reminders: post one that is due, or wake the radio just for it (sleep cycle only)
  if (!sleeping) chanService();   // post queued channel messages while the radio is awake
  if (!sleeping) botService();    // post queued trail bot replies while the radio is awake
  if (!sleeping) relayService();  // trail bot relay: collect the replies, then queue the results
  if (!sleeping) pollService();   // poll bot: start a due poll, wait for its answers, post the result
  if (!sleeping) convService();   // conversation bot: retries asked for later, a trailbot repeater's answer
  beaconService();                // Beacon Mode (only sends while the radio is awake)
  selfSample();
  wikiService();                  // hike bot: Wikipedia answers (and WiFi, which is switched off while the radio sleeps)
  if (!sleeping) sleepOffService();   // '!sleep cycle off <name>': send it when that repeater is awake

  // A packet leaves the send queue when its transmission STARTS, and the transmission takes seconds.
  // So after the last queued send, stay awake for a quiet period before the radio may go to sleep.
  if (!sleeping && hasPendingWork()) {
    busy_armed = true;
    busy_until = futureMillis(TX_QUIET_MS);
  }
  bool radio_quiet = !busy_armed || millisHasNowPassed(busy_until);
  if (rem_awake && remindSleepBack(radio_quiet)) return;   // woken only for a reminder, and it has gone out: back to sleep until the normal wake time

  // item 46: 'reboot' over the channel restarts as soon as its reply has gone out: nothing queued, nothing in flight and the
  // radio back in receive mode. REBOOT_WAIT_MS is the longest it waits. (The CLI 'reboot' is still immediate.)
  if (reboot_pending && !sleeping
      && ((chan_q_n == 0 && !hasPendingWork() && radio_driver.isInRecvMode()) || millisHasNowPassed(reboot_deadline))) {
    reboot_pending = false;
    board.reboot();   // does not return
  }

  // sleep (CLI: "sleep <mins>", "sleep until", or the sleep cycle): radio fully off, no RX/TX
  if (sleep_pending && millisHasNowPassed(sleep_start_at) && !hasPendingWork() && radio_quiet
      && ((chan_q_n == 0 && bot_q_n == 0 && !relay_active && poll_cur < 0) || millisHasNowPassed(sleep_deadline))) {
    sleep_pending = false;
    if (!(sleep_target_abs && millisHasNowPassed(sleep_target_at))) {   // (target already passed: nothing to sleep)
      radioSleep(sleep_duration_ms);
      if (sleep_target_abs) sleep_wake_at = sleep_target_at;
    }
  }
  if (sleeping) {
    if (!millisHasNowPassed(sleep_wake_at)) {
      delay(500);  // idle; serial CLI (e.g. "reboot") is still serviced by main loop()
      return;
    }
    radioWake();
    if (cycle_active) {   // start of an awake window
      cycle_awake_until = futureMillis(CYCLE_AWAKE_MS);
      unsigned mv = board.getBattMilliVolts();
      if (mv >= CYCLE_STOP_MV) {   // charged: leave the sleep cycle and announce we are back
        stopSleepCycle();
        sendSelfAdvertisement(2000, true);
        char msg[CHAN_MSG_MAX + 1];
        snprintf(msg, sizeof(msg), "Sleep cycle ended, battery %u.%02uV, repeating resumed",
                 (unsigned)(mv / 1000), (unsigned)((mv % 1000) / 10));
        chanEnqueue(msg, CHAN_GAP_MS);
        chan_gap_on = true;
        chan_next_send_at = futureMillis(CHAN_PAIR_GAP_MS);   // message follows the advert by ~10s
      } else {   // still cycling: tell the channel that the repeater is awake now
        char msg[CHAN_MSG_MAX + 1];
        snprintf(msg, sizeof(msg), "Awake for %lu mins, battery %u.%02uV %d%%", (unsigned long)(CYCLE_AWAKE_MS / 60000UL),
                 mv / 1000, (mv % 1000) / 10, battPercent(mv));   // the reading taken at wake (same one as the end-of-cycle test)
        chanEnqueue(msg, CHAN_GAP_MS);
        chan_gap_on = true;
        chan_next_send_at = futureMillis(getRNG()->nextInt(2000, 20001));   // spread out nodes that wake together
      }
    } else {   // woke from "sleep <minutes>" or "sleep until"
      unsigned mv = board.getBattMilliVolts();
      char msg[CHAN_MSG_MAX + 1];
      snprintf(msg, sizeof(msg), "Awake from sleep, battery %u.%02uV", mv / 1000, (mv % 1000) / 10);
      chanEnqueue(msg, CHAN_GAP_MS);
      chan_gap_on = true;
      chan_next_send_at = futureMillis(getRNG()->nextInt(2000, 20001));   // spread out nodes that wake together
    }
  }
  // end of an awake window: back to sleep (an admin login stops the cycle before this)
  if (cycle_active && !sleeping && !sleep_pending && !rem_awake && millisHasNowPassed(cycle_awake_until) && !hasPendingWork() && radio_quiet
      && bot_q_n == 0 && !relay_active && poll_cur < 0) {
    radioSleep(CYCLE_SLEEP_MS);
    return;
  }

#ifdef WITH_BRIDGE
  bridge.loop();
#endif

  mesh::Mesh::loop();

  if (next_flood_advert && millisHasNowPassed(next_flood_advert)) {
    mesh::Packet *pkt = createSelfAdvert();
    uint32_t delay_millis = 0;
    if (pkt) sendFloodScoped(default_scope, pkt, delay_millis, _prefs.path_hash_mode + 1);

    updateFloodAdvertTimer(); // schedule next flood advert
    updateAdvertTimer();      // also schedule local advert (so they don't overlap)
  } else if (next_local_advert && millisHasNowPassed(next_local_advert)) {
    mesh::Packet *pkt = createSelfAdvert();
    if (pkt) sendZeroHop(pkt);

    updateAdvertTimer(); // schedule next local advert
  }

  if (set_radio_at && millisHasNowPassed(set_radio_at)) { // apply pending (temporary) radio params
    set_radio_at = 0;                                     // clear timer
    radio_driver.setParams(pending_freq, pending_bw, pending_sf, pending_cr);
    MESH_DEBUG_PRINTLN("Temp radio params");
  }

  if (revert_radio_at && millisHasNowPassed(revert_radio_at)) { // revert radio params to orig
    revert_radio_at = 0;                                        // clear timer
    radio_driver.setParams(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
    MESH_DEBUG_PRINTLN("Radio params restored");
  }

  // is pending dirty contacts write needed?
  if (dirty_contacts_expiry && millisHasNowPassed(dirty_contacts_expiry)) {
    acl.save(_fs);
    dirty_contacts_expiry = 0;
  }

  // update uptime
  uint32_t now = millis();
  uptime_millis += now - last_millis;
  last_millis = now;
}

// To check if there is pending work
bool MyMesh::hasPendingWork() const {
#if defined(WITH_BRIDGE)
  if (bridge.isRunning()) return true;  // bridge needs WiFi radio, can't sleep
#endif
  return _mgr->getOutboundTotal() > 0;
}

// ---------------------- chat setup (SetupBot.h): how it reads and changes this repeater ----------------------
#define SETUP_STATE_FILE "/setup_state"
static_assert(SU_RELAY_MAX == BOT_RELAY_CMD_MAX && SU_FILTER_MAX == MAX_FILTER_KEYS && SU_NAME_MAX == MAX_BLOCKNAME &&
              SU_NAME_LEN == BLOCKNAME_LEN && SU_HOP_MAX == MAX_BLOCKHOP && BOT_RELAY_WORD_MAX == 15, "SetupState sizes");

static uint32_t suHashState(const SetupState& s) {
  const uint8_t* p = (const uint8_t*)&s;
  uint32_t h = 2166136261UL;
  for (size_t i = 0; i < sizeof(s); i++) h = (h ^ p[i]) * 16777619UL;
  return h;
}

void MyMesh::suCapture(SetupState& s) {
  memset(&s, 0, sizeof(s));
  s.magic = SU_STATE_MAGIC;
  s.flags = (bot_on ? SUF_BOT : 0) | (test_on ? SUF_TEST : 0) | (calc_on ? SUF_CALC : 0) | (relay_on ? SUF_RELAYCH : 0) | (wifi_on ? SUF_WIFI : 0) |
            (poll_auto ? SUF_POLL : 0) | (chanallow_on ? SUF_CHANALLOW : 0) | (blockhop_auto_enabled ? SUF_HOPAUTO : 0) |
            (sleep_auto_enabled ? SUF_SLEEPAUTO : 0) | (neighbor_alert_enabled ? SUF_ALERTS : 0);
  static_assert(sizeof(s.allow_more) == CHANALLOW_SLOTS - 1 && sizeof(s.allow_more) % 4 == 0, "SetupState allow slots");
  s.allow_set = chanallow_extra_n;
  if (chanallow_extra_n > 0) s.allow_hash = chanallow_extra_hash[0];
  for (int i = 1; i < chanallow_extra_n; i++) s.allow_more[i - 1] = chanallow_extra_hash[i];
  for (int i = 0; i < relay_n && i < SU_RELAY_MAX; i++) {
    memcpy(s.relay[i].word, relay_cmds[i].word, sizeof(s.relay[i].word));
    s.relay[i].has_arg = relay_cmds[i].has_arg;
    s.relay[i].targets = relay_cmds[i].targets;
  }
  for (int i = 0; i < SU_FILTER_MAX; i++) {
    if (!filter_keys[i].set) continue;
    s.filter[i].len = filter_keys[i].len;
    memcpy(s.filter[i].key, filter_keys[i].ch.secret, filter_keys[i].len);
  }
  for (int i = 0; i < SU_NAME_MAX; i++) memcpy(s.name[i], blockname[i].name, SU_NAME_LEN);
  for (int i = 0; i < SU_HOP_MAX; i++) {
    if (blockhop[i].len == 0 || blockhop[i].is_auto) continue;
    s.hop[i].len = blockhop[i].len;
    memcpy(s.hop[i].key, blockhop[i].key, 3);
  }
}

void MyMesh::suLoadState() {
  su_have_prev = false;
  if (_fs != NULL && _fs->exists(SETUP_STATE_FILE)) {
#if defined(RP2040_PLATFORM)
    File f = _fs->open(SETUP_STATE_FILE, "r");
#else
    File f = _fs->open(SETUP_STATE_FILE);
#endif
    if (f) {
      memset(&su_prev, 0, sizeof(su_prev));
      int n = f.read((uint8_t*)&su_prev, sizeof(su_prev));
      f.close();
      // (a file saved before there were five allow slots is shorter by allow_more)
      su_have_prev = (n == (int)sizeof(su_prev) || n == (int)(sizeof(su_prev) - sizeof(su_prev.allow_more))) && su_prev.magic == SU_STATE_MAGIC;
    }
  }
  suCapture(su_now);            // the all-off state of this boot is not written: the saved one stays until something changes
  su_hash = suHashState(su_now);
}

void MyMesh::suSaveIfChanged() {
  if (_fs == NULL) return;
  suCapture(su_now);
  uint32_t h = suHashState(su_now);
  if (h == su_hash) return;
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  _fs->remove(SETUP_STATE_FILE);
  File f = _fs->open(SETUP_STATE_FILE, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  File f = _fs->open(SETUP_STATE_FILE, "w");
#else
  File f = _fs->open(SETUP_STATE_FILE, "w", true);
#endif
  if (!f) return;   // tried again at the next check
  bool ok = f.write((const uint8_t*)&su_now, sizeof(su_now)) == sizeof(su_now);
  f.close();
  if (ok) su_hash = h;
}

void MyMesh::suSay(const char* msg) { chanEnqueueSoon(msg); }

void MyMesh::suCmd(const char* cli, char* reply) {
  char buf[200];
  snprintf(buf, sizeof(buf), "%s", cli);
  bool was = from_channel;
  from_channel = true;   // same limits as a command that came over the channel (keys are never echoed)
  cmd_to_all = false;
  cmd_hops = -1;
  handleCommand(0, buf, reply);
  from_channel = was;
}

bool MyMesh::suAvailable(int item) {
#if defined(ESP32) && defined(WIKI_ENABLED)
  (void)item;
  return true;
#else
  return item != SUI_WIFI;
#endif
}

int MyMesh::suSaved(int item, int slot) {
  int n = 0;
  switch (item) {
    case SUI_BOT: return bot_key_set;
    case SUI_TEST: return slot >= 1 && slot <= TEST_CH_MAX && test_slot_set[slot - 1];
    case SUI_CALC: return calc_key_set;
    case SUI_RELAYCH: return relay_key_set;
    case SUI_WIFI: return wifi_ssid[0] != 0;
    case SUI_BEACON: return slot == 1 ? beacon_msg[0] != 0 : beacon_chan_set;
    case SUI_RELAY: return relay_n;
    case SUI_CHANALLOW: return chanallow_extra_n;
    case SUI_FILTER: for (int i = 0; i < MAX_FILTER_KEYS; i++) n += filter_keys[i].set; return n;
    case SUI_NAME: for (int i = 0; i < MAX_BLOCKNAME; i++) n += blockname[i].name[0] != 0; return n;
    case SUI_HOP: for (int i = 0; i < MAX_BLOCKHOP; i++) n += blockhop[i].len != 0; return n;
  }
  return 0;
}

void MyMesh::suSetWifi(const char* name, const char* pass) {
  snprintf(wifi_ssid, sizeof(wifi_ssid), "%s", name);
  snprintf(wifi_pass, sizeof(wifi_pass), "%s", pass);
  wifiSaveLoad(true);
}

void MyMesh::suSwitch(int item, bool on) {
  if (item == SUI_WIFI) {
    wifi_on = on && wifi_ssid[0] != 0;
    wifiSaveLoad(true);
  } else if (item == SUI_POLL) {
    poll_auto = on;
    if (on && !pollEnabled()) chanEnqueueSoon("Note: polling also needs the HikeBot key");
  }
}

void MyMesh::suShow() {
  const struct { const char* n; bool on; } t[] = {
    {"HikeBot", bot_on}, {"test", test_on}, {"calc", calc_on}, {"relaych", relay_on}, {"WiFi", wifi_on}, {"poll", poll_auto}, {"beacon", beacon_on},
    {"allow", chanallow_on}, {"hop-auto", blockhop_auto_enabled}, {"sleep", sleep_auto_enabled}, {"alerts", neighbor_alert_enabled} };
  char on[SU_MSG_MAX + 1] = "On:", off[SU_MSG_MAX + 1] = "Off:";
  for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
    char* d = t[i].on ? on : off;
    size_t l = strlen(d);
    snprintf(d + l, SU_MSG_MAX + 1 - l, " %s", t[i].n);
  }
  if (on[3] == 0) strcpy(on, "On: nothing");
  chanEnqueueSoon(on);
  if (off[4] != 0) chanEnqueueSoon(off);
  char lists[SU_MSG_MAX + 1];
  snprintf(lists, sizeof(lists), "Lists: relay %d, filters %d, names %d, hops %d",
           suSaved(SUI_RELAY, 0), suSaved(SUI_FILTER, 0), suSaved(SUI_NAME, 0), suSaved(SUI_HOP, 0));
  chanEnqueueSoon(lists);
}

// only ever switches on / adds what is missing now. The beacon and a manual sleep cycle are never restored.
void MyMesh::suRestore() {
  if (!su_have_prev) {
    chanEnqueueSoon("Nothing saved from before the reboot");
    return;
  }
  const SetupState& s = su_prev;
  if ((s.flags & SUF_BOT) && bot_key_set) bot_on = true;
  if ((s.flags & SUF_TEST) && testCount() > 0) test_on = true;
  if ((s.flags & SUF_CALC) && calc_key_set) calc_on = true;
  if ((s.flags & SUF_RELAYCH) && relay_key_set) relay_on = true;
  if ((s.flags & SUF_WIFI) && wifi_ssid[0]) { wifi_on = true; wifiSaveLoad(true); }
  if (s.flags & SUF_POLL) poll_auto = true;
  if (s.flags & SUF_HOPAUTO) blockhop_auto_enabled = true;
  if (s.flags & SUF_SLEEPAUTO) sleep_auto_enabled = true;
  if (s.flags & SUF_ALERTS) neighbor_alert_enabled = true;
  for (int i = 0; i < s.allow_set && i < CHANALLOW_SLOTS && chanallow_extra_n < CHANALLOW_SLOTS; i++) {
    char unused[80];
    chanAllowAdd(i == 0 ? s.allow_hash : s.allow_more[i - 1], unused);   // skips ones already allowed
  }
  if (s.flags & SUF_CHANALLOW) chanallow_on = true;
  for (int i = 0; i < SU_RELAY_MAX; i++) {
    if (s.relay[i].word[0] == 0 || relayFind(s.relay[i].word) >= 0 || relay_n >= BOT_RELAY_CMD_MAX) continue;
    memset(&relay_cmds[relay_n], 0, sizeof(relay_cmds[relay_n]));
    memcpy(relay_cmds[relay_n].word, s.relay[i].word, sizeof(s.relay[i].word));
    relay_cmds[relay_n].has_arg = s.relay[i].has_arg;
    relay_cmds[relay_n].targets = s.relay[i].targets;
    relay_n++;
  }
  for (int i = 0; i < SU_FILTER_MAX; i++) {
    int len = s.filter[i].len;
    if (len != 16 && len != 32) continue;
    int free_idx = -1;
    bool have = false;
    for (int k = 0; k < MAX_FILTER_KEYS; k++) {
      if (!filter_keys[k].set) { if (free_idx < 0) free_idx = k; }
      else if (filter_keys[k].len == len && memcmp(filter_keys[k].ch.secret, s.filter[i].key, len) == 0) have = true;
    }
    if (have || free_idx < 0) continue;
    FilterKey& f = filter_keys[free_idx];
    memset(&f, 0, sizeof(f));
    memcpy(f.ch.secret, s.filter[i].key, len);
    mesh::Utils::sha256(f.ch.hash, sizeof(f.ch.hash), f.ch.secret, len);
    f.len = (uint8_t)len;
    f.set = true;
  }
  for (int i = 0; i < SU_NAME_MAX; i++) {
    if (s.name[i][0] == 0) continue;
    char reply[SU_REPLY_MAX], cli[48];
    snprintf(cli, sizeof(cli), "blockname add %.31s", s.name[i]);
    reply[0] = 0;
    suCmd(cli, reply);
  }
  for (int i = 0; i < SU_HOP_MAX; i++) {
    if (s.hop[i].len >= 1 && s.hop[i].len <= 3) blockHopAdd(s.hop[i].key, s.hop[i].len, false);
  }
  chanEnqueueSoon("Restored what was on before the reboot (not the beacon)");
  suShow();
}
