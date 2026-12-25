// Two-setting bridge: the radio hops between the repeater's normal settings (side 0) and the
// 'bridge radio' settings (side 1). Allowed traffic is repeated where it was heard, then on the other side.
// Everything here is RAM only: after a reboot the bridge is off and must be set up again.
#include "MyMesh.h"

bool MyMesh::bridgeAllows(const mesh::Packet* packet) const {
  uint8_t t = packet->getPayloadType();
  if (t == PAYLOAD_TYPE_ADVERT) return true;
  if (t != PAYLOAD_TYPE_GRP_TXT && t != PAYLOAD_TYPE_GRP_DATA) return false;   // DMs, ACKs, paths, traces ...
  if (packet->payload_len < 1) return false;
  uint8_t h = packet->payload[0];
  if (h == public_chan.hash[0]) return true;
  if (chan_key_set && h == chan.hash[0]) return true;
  for (int i = 0; i < BRIDGE_CHANNELS; i++) {
    if (bridge_chan[i][0] && bridge_chan_hash[i] == h) return true;
  }
  return false;
}

// called for a packet the normal rules have agreed to repeat
void MyMesh::bridgeRoute(mesh::Packet* pkt) {
  if (!pkt->isRouteFlood()) return;
  if (pkt->getPayloadType() != PAYLOAD_TYPE_ADVERT) {
    pkt->tx_mask = 3;
    return;
  }
  pkt->tx_mask = 1 << pkt->side;   // adverts: same side now, other side when quiet

  uint8_t dest = pkt->side ^ 1;
  int slot = -1, empty = -1, oldest = 0;
  for (int i = 0; i < BRIDGE_ADVERTS; i++) {
    HeldAdvert& a = held_adv[i];
    if (!a.used) {
      if (empty < 0) empty = i;
      continue;
    }
    if (a.dest == dest && memcmp(a.payload, pkt->payload, PUB_KEY_SIZE) == 0) slot = i;   // same node: keep the latest
    if (a.order < held_adv[oldest].order) oldest = i;
  }
  if (slot < 0) slot = empty >= 0 ? empty : oldest;

  HeldAdvert& a = held_adv[slot];
  a.used = true;
  a.dest = dest;
  a.order = ++bridge_adv_order;
  a.header = pkt->header;
  a.codes[0] = pkt->transport_codes[0];
  a.codes[1] = pkt->transport_codes[1];
  a.path_len = pkt->path_len;
  memcpy(a.path, pkt->path, sizeof(a.path));
  a.payload_len = pkt->payload_len;
  memcpy(a.payload, pkt->payload, pkt->payload_len);
}

// another bridge got an advert we're holding across first: don't send it again
void MyMesh::bridgeHeard(const mesh::Packet* pkt) {
  if (pkt->getPayloadType() != PAYLOAD_TYPE_ADVERT) return;
  for (int i = 0; i < BRIDGE_ADVERTS; i++) {
    HeldAdvert& a = held_adv[i];
    if (a.used && a.dest == pkt->side && a.payload_len == pkt->payload_len
        && memcmp(a.payload, pkt->payload, a.payload_len) == 0) {
      a.used = false;
    }
  }
}

// random, so two bridges don't send their copies on top of each other
uint32_t MyMesh::getCrossSideDelay(uint32_t airtime) {
  return 100 + getRNG()->nextInt(0, 3 * airtime + 1);
}

// region codes for a flood copy about to go out on 'dest'
void MyMesh::prepareForSide(mesh::Packet* pkt, uint8_t dest) {
  if (!bridge_on || bridge_num_regions == 0 || !pkt->isRouteFlood()) return;
  bool crossing = dest != pkt->side;
  if (!crossing && !(pkt->own && dest == 1)) return;   // repeating where heard: leave it alone

  const TransportKey* scope = NULL;   // NULL = unscoped
  if (dest == 1) {
    if (pkt->hasTransportCodes()) {
      for (int i = 0; i < bridge_num_regions; i++) {
        if (bridge_region_key[i].calcTransportCode(pkt) == pkt->transport_codes[0]) return;   // already a listed region
      }
    }
    scope = &bridge_region_key[0];
  } else if (!default_scope.isNull()) {
    scope = &default_scope;
  }

  pkt->header &= ~PH_ROUTE_MASK;
  if (scope) {
    pkt->header |= ROUTE_TYPE_TRANSPORT_FLOOD;
    pkt->transport_codes[0] = scope->calcTransportCode(pkt);
    pkt->transport_codes[1] = 0;
  } else {
    pkt->header |= ROUTE_TYPE_FLOOD;
  }
}

void MyMesh::handleBridgeRegion(const char* args, char* reply) {
  while (*args == ' ') args++;
  if (strcmp(args, "list") == 0) {
    if (bridge_num_regions == 0) { strcpy(reply, "no bridge regions"); return; }
    int pos = 0;
    for (int i = 0; i < bridge_num_regions && pos + strlen(bridge_region[i]) + 3 < 150; i++) {
      pos += sprintf(reply + pos, "%s%s", i ? ", " : "", bridge_region[i]);
    }
    return;
  }

  bool add = strncmp(args, "add ", 4) == 0;
  if (!add && strncmp(args, "remove ", 7) != 0) {
    strcpy(reply, "Err - bridge region add|remove <name>, or list");
    return;
  }
  const char* name = args + (add ? 4 : 7);
  while (*name == ' ') name++;
  if (*name == '#') name++;
  size_t len = strlen(name);
  if (len < 1 || len > 30 || *name == '$' || strchr(name, ' ')) {
    strcpy(reply, "Err - bad region name");
    return;
  }
  int found = -1;
  for (int i = 0; i < bridge_num_regions; i++) {
    if (strcmp(bridge_region[i], name) == 0) found = i;
  }

  if (add) {
    if (found >= 0) { strcpy(reply, "OK - already in the list"); return; }
    if (bridge_num_regions >= BRIDGE_REGIONS) { strcpy(reply, "Err - list full, remove one first"); return; }
    char tag[33];   // a region key is the start of SHA256 of '#name'
    snprintf(tag, sizeof(tag), "#%s", name);
    strcpy(bridge_region[bridge_num_regions], name);
    mesh::Utils::sha256(bridge_region_key[bridge_num_regions].key, 16, (const uint8_t*)tag, strlen(tag));
    bridge_num_regions++;
    strcpy(reply, "OK - region added");
  } else {
    if (found < 0) { strcpy(reply, "Err - not in the list"); return; }
    for (int i = found; i + 1 < bridge_num_regions; i++) {
      strcpy(bridge_region[i], bridge_region[i + 1]);
      bridge_region_key[i] = bridge_region_key[i + 1];
    }
    bridge_num_regions--;
    strcpy(reply, "OK - region removed");
  }
}

// releases one held advert, oldest first, when both sides have been quiet
void MyMesh::bridgeService() {
  if (!bridge_on) return;
  unsigned long now = millis();
  if (_mgr->getOutboundTotal() > 0 || _radio->isReceiving()) {
    bridge_active_ms = now;
    return;
  }
  if (now - bridge_active_ms < bridge_quiet_ms || now - bridge_release_ms < bridge_gap_ms) return;

  int best = -1;
  for (int i = 0; i < BRIDGE_ADVERTS; i++) {
    if (held_adv[i].used && (best < 0 || held_adv[i].order < held_adv[best].order)) best = i;
  }
  if (best < 0) return;
  mesh::Packet* p = obtainNewPacket();
  if (p == NULL) return;

  HeldAdvert& a = held_adv[best];
  p->header = a.header;
  p->transport_codes[0] = a.codes[0];
  p->transport_codes[1] = a.codes[1];
  p->path_len = a.path_len;
  memcpy(p->path, a.path, sizeof(a.path));
  p->payload_len = a.payload_len;
  memcpy(p->payload, a.payload, a.payload_len);
  p->side = a.dest ^ 1;   // where it came from, so it counts as crossing
  p->tx_mask = 1 << a.dest;
  getTables()->markSeen(p);   // so hearing it repeated doesn't bring it back across
  a.used = false;
  bridge_release_ms = now;
  bridge_quiet_ms = BRIDGE_QUIET_MS + getRNG()->nextInt(0, 10000);
  bridge_gap_ms = BRIDGE_GAP_MS + getRNG()->nextInt(0, 30000);
  sendPacket(p, 3);
}

bool MyMesh::bridgeStart() {
  mesh::RadioCfg home = { _prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr };
  return _radio->startHopping(home, bridge_cfg);
}

void MyMesh::bridgeStop() {
  bridge_on = false;
  _radio->stopHopping();
  memset(held_adv, 0, sizeof(held_adv));
}

void MyMesh::bridgeAdminActivity() {
  if (bridge_on) _radio->holdSide(_ctx_side, BRIDGE_HOLD_MS);
}

// Estimate: can the radio get back to side 'own' and lock on before a preamble there ends?
static bool preambleFits(uint8_t sf, float bw, uint8_t other_sf, float other_bw) {
  float tsym = (float)(1UL << sf) / bw;                     // ms
  float other_tsym = (float)(1UL << other_sf) / other_bw;
  float cad = 4 * tsym + 1, other_cad = 4 * other_tsym + 1;
  float need = 2 * cad + other_cad + 14 + 6 * tsym;        // two scans here, one there, two retunes, lock
  return (sf <= 8 ? 32 : 16) * tsym > need;
}

void MyMesh::handleBridgeCommand(const char* args, char* reply) {
  while (*args == ' ') args++;

  if (strcmp(args, "on") == 0) {
    if (bridge_on) { strcpy(reply, "bridge already on"); return; }
    if (!bridge_radio_set) { strcpy(reply, "Err - use bridge radio <freq>,<bw>,<sf>,<cr> first"); return; }
    if (sleeping) { strcpy(reply, "Err - radio is asleep"); return; }
    if (revert_radio_at) { strcpy(reply, "Err - tempradio is active"); return; }
    if (!bridgeStart()) { strcpy(reply, "Err - this radio can't bridge"); return; }
    bridge_on = true;
    bridge_active_ms = bridge_release_ms = millis();
    bool home_ok = preambleFits(_prefs.sf, _prefs.bw, bridge_cfg.sf, bridge_cfg.bw);
    bool br_ok = preambleFits(bridge_cfg.sf, bridge_cfg.bw, _prefs.sf, _prefs.bw);
    snprintf(reply, 120, "OK - bridge on%s", home_ok && br_ok ? ""
             : (!home_ok && !br_ok) ? ". Warning: may miss packets on both sides"
             : !home_ok ? ". Warning: may miss packets on normal side"
                        : ". Warning: may miss packets on bridge side");
  } else if (strcmp(args, "off") == 0) {
    bridgeStop();
    strcpy(reply, "OK - bridge off");
  } else if (strncmp(args, "radio", 5) == 0 && (args[5] == ' ' || args[5] == 0)) {
    const char* s = args + 5;
    float v[4];
    int n = 0;
    while (n < 4) {
      while (*s == ' ' || *s == ',') s++;
      char* end;
      v[n] = strtof(s, &end);
      if (end == s) break;
      s = end;
      n++;
    }
    if (n == 0 && *s == 0) {
      if (bridge_radio_set) {
        snprintf(reply, 100, "bridge radio %.3f,%.2f,%u,%u", bridge_cfg.freq, bridge_cfg.bw, bridge_cfg.sf, bridge_cfg.cr);
      } else {
        strcpy(reply, "bridge radio not set");
      }
    } else if (n != 4 || *s != 0 || v[0] < 150 || v[0] > 960 || v[1] < 7.8f || v[1] > 500
               || v[2] < 7 || v[2] > 12 || v[3] < 5 || v[3] > 8) {
      strcpy(reply, "Err - bridge radio <freq>,<bw>,<sf 7-12>,<cr 5-8>");
    } else {
      bridge_cfg = { v[0], v[1], (uint8_t)v[2], (uint8_t)v[3] };
      bridge_radio_set = true;
      if (bridge_on && !sleeping) bridgeStart();
      strcpy(reply, "OK - bridge radio set");
    }
  } else if (strncmp(args, "region ", 7) == 0) {
    handleBridgeRegion(args + 7, reply);
  } else if (strncmp(args, "add ", 4) == 0 || strncmp(args, "remove ", 7) == 0) {
    bool add = args[0] == 'a';
    const char* name = args + (add ? 4 : 7);
    while (*name == ' ') name++;
    size_t len = strlen(name);
    if (name[0] != '#' || len < 2 || len > 31 || strchr(name, ' ')) {
      strcpy(reply, "Err - give a #name (no spaces, max 31)");
      return;
    }
    int found = -1, free_slot = -1;
    for (int i = 0; i < BRIDGE_CHANNELS; i++) {
      if (strcmp(bridge_chan[i], name) == 0) found = i;
      else if (!bridge_chan[i][0] && free_slot < 0) free_slot = i;
    }
    if (!add) {
      if (found < 0) { strcpy(reply, "Err - not in the list"); return; }
      bridge_chan[found][0] = 0;
      strcpy(reply, "OK - removed");
    } else if (found >= 0) {
      strcpy(reply, "OK - already in the list");
    } else if (free_slot < 0) {
      strcpy(reply, "Err - list full, bridge remove one first");
    } else {
      uint8_t key[16];   // a '#name' channel key is the start of SHA256 of the name
      mesh::Utils::sha256(key, sizeof(key), (const uint8_t*)name, len);
      mesh::Utils::sha256(&bridge_chan_hash[free_slot], 1, key, sizeof(key));
      strcpy(bridge_chan[free_slot], name);
      strcpy(reply, "OK - added");
    }
  } else if (strcmp(args, "list") == 0) {
    int pos = snprintf(reply, 100, "Public%s", chan_key_set ? ", command channel" : "");
    for (int i = 0; i < BRIDGE_CHANNELS; i++) {
      if (bridge_chan[i][0] && pos + strlen(bridge_chan[i]) + 3 < 150) {
        pos += sprintf(reply + pos, ", %s", bridge_chan[i]);
      }
    }
  } else if (strcmp(args, "packets") == 0) {
    int held = 0;
    for (int i = 0; i < BRIDGE_ADVERTS; i++) held += held_adv[i].used ? 1 : 0;
    snprintf(reply, 130, "%s. Normal rx %lu tx %lu, bridge rx %lu tx %lu, blocked %lu, adverts held %d",
             bridge_on ? "on" : "off", (unsigned long)bridge_rx[0], (unsigned long)bridge_tx[0],
             (unsigned long)bridge_rx[1], (unsigned long)bridge_tx[1], (unsigned long)bridge_blocked, held);
  } else {
    strcpy(reply, "Err - bridge on|off|radio|add|remove|list|region|packets");
  }
}
