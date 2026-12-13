#pragma once
// ---------------------------------------------------------------------------------------------------------------
// WikiNet.h - WiFi and the HTTPS request for the hike bot's Wikipedia lookups (ESP32 only; built when WIKI_ENABLED is defined).
//
// WiFi is only used while it has been switched on with "!wifi on" (set the network with "!wifi <name> <password>" on the command
// channel) and the radio is awake. It never blocks the main loop: connecting happens in the background (a try every 20 s while it is
// not connected) and each request runs in its own small task with a 6 second limit. WikiBot.h (pure logic) decides what is asked and
// what is done with the answer.
//
// The request:  https://en.wikipedia.org/w/api.php?action=query&format=json&formatversion=2&redirects=1&generator=search
//               &gsrsearch=<term>&gsrlimit=1&prop=extracts&exintro=1&explaintext=1&exchars=900
//
// Note: the TLS connection is made without checking the server certificate (setInsecure): the text is only ever posted, never
// run, and WikiBot.h filters it, but a person on your network could in theory change the text the bot posts.
// ---------------------------------------------------------------------------------------------------------------
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#define WIKINET_JSON_MAX   16000
#define WIKINET_TIMEOUT_MS 6000
#define WIKINET_RETRY_MS   20000UL

namespace wikinet {
  static volatile int g_state = 0;        // 0 idle, 1 fetching, 2 done, 3 failed
  static char g_term[100];
  static int g_mode = 0;                  // 0 search, 1 list of titles, 2 exact title
  static char* g_json = NULL;           // WIKINET_JSON_MAX + 1 bytes, in PSRAM
  static char g_ssid[33];
  static char g_pass[65];
  static bool g_on = false;
  static unsigned long g_next_try = 0;
  static bool g_begun = false;

  static void urlEncode(const char* in, char* out, size_t cap) {
    static const char hex[] = "0123456789ABCDEF";
    size_t n = 0;
    for (; *in && n + 4 < cap; in++) {
      unsigned char c = (unsigned char)*in;
      if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
        out[n++] = (char)c;
      } else if (c == ' ') {
        out[n++] = '+';
      } else {
        out[n++] = '%';
        out[n++] = hex[c >> 4];
        out[n++] = hex[c & 15];
      }
    }
    out[n] = 0;
  }

  static void task(void*) {
    char enc[320];
    urlEncode(g_term, enc, sizeof(enc));
    String url = String("https://en.wikipedia.org/w/api.php?action=query&format=json&formatversion=2&redirects=1");
    if (g_mode == 1) url += String("&list=search&srlimit=7&srprop=&srsearch=") + enc;
    else if (g_mode == 2) url += String("&prop=extracts&exintro=1&explaintext=1&titles=") + enc;
    else url += String("&generator=search&gsrlimit=1&prop=extracts&exintro=1&explaintext=1&gsrsearch=") + enc;
    int ok = 0;
    {
      WiFiClientSecure client;
      client.setInsecure();
      client.setTimeout(WIKINET_TIMEOUT_MS / 1000);
      HTTPClient http;
      http.setTimeout(WIKINET_TIMEOUT_MS);
      http.setConnectTimeout(WIKINET_TIMEOUT_MS);
      if (http.begin(client, url)) {
        http.addHeader("User-Agent", "MeshCoreTrailbot/1.0 (hiking radio bot; lookups are rare and rate limited)");
        http.addHeader("Accept", "application/json");
        int code = http.GET();
        if (code == 200) {
          WiFiClient* st = http.getStreamPtr();
          int n = 0;
          unsigned long t0 = millis();
          while ((http.connected() || st->available()) && n < WIKINET_JSON_MAX && millis() - t0 < WIKINET_TIMEOUT_MS) {
            int av = st->available();
            if (av <= 0) { delay(5); continue; }
            if (av > WIKINET_JSON_MAX - n) av = WIKINET_JSON_MAX - n;
            int got = st->readBytes((uint8_t*)&g_json[n], (size_t)av);
            if (got <= 0) break;
            n += got;
          }
          g_json[n] = 0;
          ok = n > 0;
        }
        http.end();
      }
    }
    g_state = ok ? 2 : 3;
    vTaskDelete(NULL);
  }
}

static bool wikinetConnected() { return WiFi.status() == WL_CONNECTED; }

// every loop: follow the settings. allowed = false while the radio sleeps (WiFi is switched off then).
static void wikinetService(bool allowed, bool on, const char* ssid, const char* pass) {
  using namespace wikinet;
  bool want = on && allowed && ssid[0] != 0;
  bool changed = strcmp(g_ssid, ssid) != 0 || strcmp(g_pass, pass) != 0;
  if (!want) {
    if (g_begun) {
      WiFi.disconnect(true, false);
      WiFi.mode(WIFI_OFF);
      g_begun = false;
    }
    g_on = false;
    snprintf(g_ssid, sizeof(g_ssid), "%s", ssid);
    snprintf(g_pass, sizeof(g_pass), "%s", pass);
    return;
  }
  if (!g_begun || changed || !g_on) {
    snprintf(g_ssid, sizeof(g_ssid), "%s", ssid);
    snprintf(g_pass, sizeof(g_pass), "%s", pass);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(g_ssid, g_pass);
    g_begun = true;
    g_on = true;
    g_next_try = millis() + WIKINET_RETRY_MS;
    return;
  }
  if (WiFi.status() != WL_CONNECTED && (long)(millis() - g_next_try) >= 0) {   // not connected: try again in the background
    WiFi.disconnect(false, false);
    WiFi.begin(g_ssid, g_pass);
    g_next_try = millis() + WIKINET_RETRY_MS;
  }
}

// start a lookup (false when one is running or there is no connection)
static bool wikinetStart(const char* term, int mode = 0) {
  using namespace wikinet;
  if (g_state == 1 || !wikinetConnected()) return false;
  snprintf(g_term, sizeof(g_term), "%s", term);
  if (!g_json) g_json = (char*)psBuf(WIKINET_JSON_MAX + 1);
  if (!g_json) return false;
  g_json[0] = 0;
  g_mode = mode;
  g_state = 1;
  if (xTaskCreate(task, "wiki", 9216, NULL, 1, NULL) != pdPASS) {
    g_state = 0;
    return false;
  }
  return true;
}

// 0 = nothing finished yet (or nothing running), 1 = answer in *json, -1 = failed. A finished answer is read once.
static int wikinetResult(const char** json) {
  using namespace wikinet;
  if (g_state == 2) { *json = g_json; g_state = 0; return 1; }
  if (g_state == 3) { g_state = 0; return -1; }
  return 0;
}

// abandon a lookup that took too long (its task ends by itself; the answer is thrown away)
static void wikinetCancel() {
  using namespace wikinet;
  if (g_state == 2 || g_state == 3) g_state = 0;
}
