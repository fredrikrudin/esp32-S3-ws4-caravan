// esp32-S3-ws4-caravan v1.2.1
/* Network task (core 0, never touches LVGL): WiFi, NTP, Open-Meteo weather.
   It also does all flash writes the UI asks for, so they happen in one place. */
#include "app.h"
#include <esp_wifi.h>  // esp_wifi_set_country_code
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

/* Plain HTTP for public data (Open-Meteo): HTTPS needs 40+ KB of internal RAM,
   which isn't available with WiFi, BLE and the display running. */
static int http_get(const String &url, String &body) {
  WiFiClient client;
  HTTPClient http;
  http.setTimeout(10000);
  http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  if (!http.begin(client, url)) return -100;
  int code = http.GET();
  if (code == HTTP_CODE_OK) {
    body = http.getString();
  } else {
    USBSerial.printf("HTTP %d (%s) for %s\n", code, HTTPClient::errorToString(code).c_str(), url.c_str());
    USBSerial.printf("Internal heap free %u, largest block %u\n",
                     heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
  }
  http.end();
  return code;
}

/* What a scan heard, with channel and signal, for /log (helps when a network is missing) */
static void log_scan(int n) {
  char line[400];
  int hidden = 0, len = snprintf(line, sizeof(line), "WiFi scan: %d network(s):", n < 0 ? 0 : n);
  for (int i = 0; i < n && len < (int)sizeof(line) - 40; i++) {
    if (WiFi.SSID(i).length() == 0) {
      hidden++;
      continue;
    }
    len += snprintf(line + len, sizeof(line) - len, " %.20s (ch %d, %d dBm)", WiFi.SSID(i).c_str(), WiFi.channel(i), WiFi.RSSI(i));
  }
  if (hidden && len < (int)sizeof(line) - 20) snprintf(line + len, sizeof(line) - len, ", %d hidden", hidden);
  logf("%s", line);
}

static int scan_now();

/* Picks the strongest remembered network in range and puts it in g.ssid/g.pass.
   Returns false when none of them is heard. */
static bool pick_known_network() {
  WifiCred saved[MAX_WIFI];
  LOCK();
  memcpy(saved, g.wifis, sizeof(saved));
  UNLOCK();
  if (!saved[0].ssid[0]) return false;
  int n = scan_now();
  int best = -1, best_rssi = -1000;
  for (int i = 0; i < n; i++) {
    String s = WiFi.SSID(i);
    for (int k = 0; k < MAX_WIFI; k++)
      if (saved[k].ssid[0] && s == saved[k].ssid && WiFi.RSSI(i) > best_rssi) {
        best = k;
        best_rssi = WiFi.RSSI(i);
      }
  }
  WiFi.scanDelete();
  if (best < 0) return false;
  logf("WiFi: joining %s (%d dBm), a remembered network", saved[best].ssid, best_rssi);
  LOCK();
  strlcpy(g.ssid, saved[best].ssid, sizeof(g.ssid));
  strlcpy(g.pass, saved[best].pass, sizeof(g.pass));
  UNLOCK();
  return true;
}

/* When to look for a remembered network (net_task); 0 = not now */
static uint32_t next_pick = 1;

/* A scan fails ("no networks") while the board keeps trying to join a network that
   isn't there: after each "network not found" (reason 201) it starts over at once, and
   the radio is never free to scan. So a scan stops that first, and afterwards the
   remembered networks are looked for again. */
static int scan_now() {
  if (WiFi.status() != WL_CONNECTED) {
    WiFi.disconnect();
    vTaskDelay(pdMS_TO_TICKS(150));
  }
  int n = WiFi.scanNetworks();
  if (n < 0) {  // busy after all: once more
    vTaskDelay(pdMS_TO_TICKS(500));
    n = WiFi.scanNetworks();
  }
  log_scan(n);
  return n;
}

static void do_scan() {
  set_wifi_status(TR("Scanning..."));
  int n = scan_now();
  if (WiFi.status() != WL_CONNECTED) next_pick = (millis() + 3000UL) | 1;  // then join a remembered one, if any is here

  char saved[33];
  LOCK();
  strlcpy(saved, g.ssid, sizeof(saved));
  UNLOCK();

  char list[1024] = "";
  size_t len = 0;
  int count = 0, sel = 0;
  for (int i = 0; i < n; i++) {
    String s = WiFi.SSID(i);
    if (s.length() == 0) continue;  // hidden network
    bool dup = false;
    for (int j = 0; j < i; j++) {
      if (WiFi.SSID(j) == s) {
        dup = true;
        break;
      }
    }
    if (dup) continue;
    if (len + s.length() + 2 >= sizeof(list)) break;
    if (count) list[len++] = '\n';
    memcpy(list + len, s.c_str(), s.length());
    len += s.length();
    list[len] = 0;
    if (s == saved) sel = count;
    count++;
  }
  WiFi.scanDelete();

  LOCK();
  if (count) strlcpy(g.scan_list, list, sizeof(g.scan_list));
  else strlcpy(g.scan_list, NO_NET_FOUND, sizeof(g.scan_list));
  g.scan_sel = sel;
  g.scan_ready = true;
  UNLOCK();

  if (WiFi.status() == WL_CONNECTED)
    set_wifi_status(TR("Connected to %s\nIP %s"), WiFi.SSID().c_str(), WiFi.localIP().toString().c_str());
  else
    set_wifi_status(TR("Found %d networks"), count);
}

static void do_geocode() {
  char city[64];
  LOCK();
  strlcpy(city, g.city, sizeof(city));
  UNLOCK();
  if (!city[0]) return;

  /* "City, Country" -> search for "City", then pick the result in "Country" */
  char name[64], country[64] = "";
  strlcpy(name, city, sizeof(name));
  char *comma = strchr(name, ',');
  if (comma) {
    *comma = 0;
    const char *c = comma + 1;
    while (*c == ' ') c++;
    strlcpy(country, c, sizeof(country));
  }
  char *start = name;
  while (*start == ' ') start++;
  memmove(name, start, strlen(start) + 1);
  for (int i = (int)strlen(name) - 1; i >= 0 && name[i] == ' '; i--) name[i] = 0;
  for (int i = (int)strlen(country) - 1; i >= 0 && country[i] == ' '; i--) country[i] = 0;
  if (!name[0]) return;

  serf("Geocode: name='%s' country='%s'\n", name, country);
  set_loc_status(TR("Looking up %s..."), city);

  String url = String("http://geocoding-api.open-meteo.com/v1/search?count=10&language=en&format=json&name=") + url_encode(name);
  String body;
  int code = http_get(url, body);
  if (code != HTTP_CODE_OK) {
    set_loc_status(TR("Lookup failed (error %d) - try again"), code);
    return;
  }
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, body);
  if (err) {
    USBSerial.printf("Geocode JSON error: %s\n", err.c_str());
    set_loc_status(TR("Lookup failed (bad response)"));
    return;
  }
  JsonArray results = doc["results"].as<JsonArray>();
  serf("Geocode: %u results\n", (unsigned)results.size());

  JsonObject r;
  for (JsonObject c : results) {
    if (!country[0] || !strcasecmp(c["country"] | "", country) || !strcasecmp(c["country_code"] | "", country)) {
      r = c;
      break;
    }
  }
  if (r.isNull()) {
    if (country[0]) set_loc_status(TR("Not found: %s in %s"), name, country);
    else set_loc_status(TR("Not found: %s"), name);
    return;
  }

  char place[96];
  snprintf(place, sizeof(place), "%s, %s", r["name"] | "?", r["country"] | "");
  float lat = r["latitude"].as<float>();
  float lon = r["longitude"].as<float>();

  LOCK();
  strlcpy(g.place, place, sizeof(g.place));
  g.lat = lat;
  g.lon = lon;
  g.has_loc = true;
  UNLOCK();

  prefs.putString("city", city);
  prefs.putString("place", place);
  prefs.putFloat("lat", lat);
  prefs.putFloat("lon", lon);
  prefs.putBool("hasloc", true);

  set_loc_status(TR("Location: %s"), place);
  cmd_weather = true;
}

static bool do_weather() {
  float lat, lon;
  LOCK();
  lat = g.lat;
  lon = g.lon;
  UNLOCK();

  char url[600];
  snprintf(url, sizeof(url),
           "http://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
           "&current=temperature_2m,relative_humidity_2m,apparent_temperature,weather_code,wind_speed_10m,wind_direction_10m"
           "&daily=weather_code,temperature_2m_max,temperature_2m_min,sunrise,sunset,"
           "precipitation_sum,wind_speed_10m_max,wind_direction_10m_dominant"
           "&timezone=auto&forecast_days=4&wind_speed_unit=ms",
           lat, lon);

  String body;
  if (http_get(url, body) != HTTP_CODE_OK) return false;
  JsonDocument doc;
  if (deserializeJson(doc, body)) return false;

  JsonObject cur = doc["current"];
  JsonObject d = doc["daily"];
  if (cur.isNull() || d.isNull()) return false;

  Weather w;
  w.temp = cur["temperature_2m"].as<float>();
  w.feels = cur["apparent_temperature"].as<float>();
  w.humidity = cur["relative_humidity_2m"].as<int>();
  w.wind = cur["wind_speed_10m"].as<float>();
  w.code = cur["weather_code"].as<int>();
  w.wind_dir = cur["wind_direction_10m"] | 0;
  w.today_max = d["temperature_2m_max"][0].as<float>();
  w.today_min = d["temperature_2m_min"][0].as<float>();
  w.today_code = d["weather_code"][0] | w.code;
  w.today_rain = d["precipitation_sum"][0] | 0.0f;
  w.today_wind = d["wind_speed_10m_max"][0] | 0.0f;
  w.today_wdir = d["wind_direction_10m_dominant"][0] | 0;
  {  // "2026-10-26T07:12", local time: kept as minutes after midnight
    int hh, mi;
    const char *sr = d["sunrise"][0] | "", *ss = d["sunset"][0] | "";
    if (strlen(sr) >= 16 && sscanf(sr + 11, "%d:%d", &hh, &mi) == 2) w.sunrise_min = hh * 60 + mi;
    if (strlen(ss) >= 16 && sscanf(ss + 11, "%d:%d", &hh, &mi) == 2) w.sunset_min = hh * 60 + mi;
  }

  for (int i = 0; i < 3; i++) {
    const char *date = d["time"][i + 1] | "";
    int yy, mm, dd;
    if (sscanf(date, "%d-%d-%d", &yy, &mm, &dd) == 3) {
      struct tm tm = {};
      tm.tm_year = yy - 1900;
      tm.tm_mon = mm - 1;
      tm.tm_mday = dd;
      tm.tm_hour = 12;
      mktime(&tm);  // fills in tm_wday
      strftime(w.fc_day[i], sizeof(w.fc_day[i]), "%a", &tm);
    } else {
      strlcpy(w.fc_day[i], "?", sizeof(w.fc_day[i]));
    }
    w.fc_code[i] = d["weather_code"][i + 1].as<int>();
    w.fc_max[i] = d["temperature_2m_max"][i + 1].as<float>();
    w.fc_min[i] = d["temperature_2m_min"][i + 1].as<float>();
    w.fc_rain[i] = d["precipitation_sum"][i + 1] | 0.0f;
    w.fc_wind[i] = d["wind_speed_10m_max"][i + 1] | 0.0f;
    w.fc_wdir[i] = d["wind_direction_10m_dominant"][i + 1] | 0;
  }
  w.fetched = time(nullptr);
  w.valid = true;

  int32_t off = doc["utc_offset_seconds"] | 0;

  LOCK();
  g.weather = w;
  g.weather_changed = true;
  bool off_changed = !g.offset_valid || g.utc_offset != off;
  g.utc_offset = off;
  g.offset_valid = true;
  UNLOCK();

  if (off_changed) prefs.putInt("utcoff", off);
  return true;
}

/* Flash writes requested by the UI */
static void save_pending() {
  if (cmd_save_lang) {
    prefs.putString("lang", lang_pending);
    cmd_save_lang = false;  // cleared after the write: the UI restarts once it sees this
  }
  if (cmd_save_ruuvi) {
    cmd_save_ruuvi = false;
    RuuviCfg copy[MAX_RUUVI];
    LOCK();
    memcpy(copy, ruuvi_cfg, sizeof(copy));
    UNLOCK();
    prefs.putBytes("ruuvis", copy, sizeof(copy));
  }
  if (cmd_save_relay) {
    cmd_save_relay = false;
    RelayCfg copy;
    LOCK();
    copy = relay_cfg;
    UNLOCK();
    prefs.putBytes("relay", &copy, sizeof(copy));
  }
  if (cmd_save_rhist) {
    cmd_save_rhist = false;
    static RuuviHist copy[MAX_RUUVI];
    LOCK();
    memcpy(copy, ruuvi_hist, sizeof(copy));
    UNLOCK();
    prefs.putBytes("rhist", copy, sizeof(copy));
  }
  if (cmd_save_wifis) {
    cmd_save_wifis = false;
    static WifiCred copy[MAX_WIFI];
    LOCK();
    memcpy(copy, g.wifis, sizeof(copy));
    UNLOCK();
    prefs.putBytes("wifis", copy, sizeof(copy));
  }
  if (cmd_save_splash) {
    cmd_save_splash = false;
    SplashCfg copy;
    LOCK();
    copy = splash_cfg;
    UNLOCK();
    prefs.putBytes("splash", &copy, sizeof(copy));
  }
  if (cmd_save_sched) {
    cmd_save_sched = false;
    Schedule copy[SCHED_COUNT];
    LOCK();
    memcpy(copy, sched, sizeof(copy));
    UNLOCK();
    prefs.putBytes("sched", copy, sizeof(copy));
  }
  if (cmd_save_alarm) {
    cmd_save_alarm = false;
    AlarmCfg copy;
    LOCK();
    copy = alarm_cfg;
    UNLOCK();
    prefs.putBytes("alarm", &copy, sizeof(copy));
  }
  if (cmd_save_feat) {
    cmd_save_feat = false;
    prefs.putUChar("feat", (feat_ruuvi ? 0x01 : 0) | (feat_relays ? 0x02 : 0) | (feat_bms ? 0x04 : 0) | (feat_shelly ? 0x08 : 0) | (feat_remote ? 0x10 : 0) | (feat_sdlog ? 0x20 : 0) | (feat_csv ? 0x40 : 0));
    prefs.putUChar("csvmin", csv_interval_min);
    prefs.putUChar("battmode", feat_battmode ? 1 : 0);
    prefs.putUChar("battpct", batt_shutdown_pct);
    prefs.putBool("serial", feat_serial);
    prefs.putBool("perflog", feat_perflog);
  }
  if (cmd_save_shelly) {
    cmd_save_shelly = false;
    ShellyCfg copy[MAX_SHELLY];
    LOCK();
    memcpy(copy, shelly_cfg, sizeof(copy));
    UNLOCK();
    prefs.putBytes("shelly", copy, sizeof(copy));
  }
  if (cmd_save_web) {
    cmd_save_web = false;
    char pass[33];
    LOCK();
    strlcpy(pass, g.web_pass, sizeof(pass));
    UNLOCK();
    prefs.putString("webpass", pass);
    char name[24];
    LOCK();
    strlcpy(name, g.web_name, sizeof(name));
    UNLOCK();
    prefs.putString("webname", name);
    prefs.putUChar("noweb", feat_web ? 0 : 1);
  }
  if (cmd_save_bms) {
    cmd_save_bms = false;
    BmsCfg copy;
    LOCK();
    copy = bms_cfg;
    UNLOCK();
    prefs.putBytes("bms", &copy, sizeof(copy));
  }
  if (cmd_save_bl) {
    cmd_save_bl = false;
    prefs.putUChar("bl", bl_normal);
    prefs.putUChar("blsaver", bl_saver);
  }
  if (cmd_save_scan) {
    cmd_save_scan = false;
    prefs.putUShort("scan_s", scan_interval_s);
  }
  if (cmd_save_vic) {
    cmd_save_vic = false;
    static VicCfg copy[MAX_VIC];
    xSemaphoreTake(vic_mtx, portMAX_DELAY);
    memcpy(copy, vic_cfg, sizeof(copy));
    xSemaphoreGive(vic_mtx);
    prefs.putBytes("victron", copy, sizeof(copy));
  }
}

static volatile bool wifi_inited = false;
static volatile uint8_t last_disc_reason = 0;  // why the last connection attempt failed

/* WiFi tells us why a connection failed or dropped; show it instead of guessing */
static void wifi_event(arduino_event_id_t event, arduino_event_info_t info) {
  if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    last_disc_reason = info.wifi_sta_disconnected.reason;
    USBSerial.printf("WiFi disconnected, reason %u (%s)\n", last_disc_reason,
                     WiFi.disconnectReasonName((wifi_err_reason_t)last_disc_reason));
  }
}

/* Plain-language version of the most common reasons */
static const char *disc_reason_text(uint8_t r) {
  switch (r) {
    case 0: return N_("no answer");
    case WIFI_REASON_NO_AP_FOUND: return N_("network not found");
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT: return N_("wrong password or handshake timeout");
    case WIFI_REASON_AUTH_EXPIRE:
    case WIFI_REASON_ASSOC_EXPIRE:
    case WIFI_REASON_BEACON_TIMEOUT: return N_("weak signal / timeout");
    case WIFI_REASON_ASSOC_FAIL:
    case WIFI_REASON_CONNECTION_FAIL: return N_("router refused the connection");
    default: return WiFi.disconnectReasonName((wifi_err_reason_t)r);
  }
}

bool net_wait_wifi_init(uint32_t ms) {
  uint32_t start = millis();
  while (!wifi_inited && millis() - start < ms) delay(10);
  return wifi_inited;
}

static void net_task(void *arg) {
  serf("Before WiFi init: internal heap free %u, largest block %u\n",
                   heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                   heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
  WiFi.persistent(false);  // we store credentials ourselves; avoid extra flash writes
  WiFi.onEvent(wifi_event);
  WiFi.mode(WIFI_STA);
  /* Channels 1-13 as in Sweden and the rest of Europe. Without this the board is in
     "world safe" mode and searches only channels 1-11 properly, so a router on
     channel 12 or 13 is never found. With 802.11d on, a router abroad that announces
     its own country is followed while connected. */
  if (esp_wifi_set_country_code(WIFI_COUNTRY, true) != ESP_OK) logf("WiFi: country %s not accepted", WIFI_COUNTRY);
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(true);  // modem sleep: required while Bluetooth shares the radio (BOARD_NOTES.md)
  wifi_inited = true;  // setup() waits for this before starting Bluetooth

  bool was_up = false, ntp_started = false;
  uint32_t connect_started = 0, next_weather = 0;
  /* When to look for a remembered network: at start, and a minute after a failed
     attempt or a lost connection (so the board finds the caravan's WiFi after
     leaving home, say). 0 = not now. */
  next_pick = millis() | 1;

  for (;;) {
    if (cmd_scan) {
      cmd_scan = false;
      do_scan();
    }

    if (!cmd_connect && next_pick && (int32_t)(millis() - next_pick) >= 0 && !connect_started &&
        WiFi.status() != WL_CONNECTED && !power_on_battery()) {
      next_pick = 0;
      if (pick_known_network()) {
        cmd_connect = true;
      } else {
        LOCK();
        bool any = g.wifis[0].ssid[0] != 0;
        UNLOCK();
        if (any) {
          set_wifi_status(TR("No remembered network in range"));
          next_pick = (millis() + 60000UL) | 1;  // look again in a minute
        }  // none remembered yet: wait for Connect in Settings
      }
    }

    if (cmd_connect) {
      cmd_connect = false;
      char ssid[33], pass[65];
      LOCK();
      strlcpy(ssid, g.ssid, sizeof(ssid));
      strlcpy(pass, g.pass, sizeof(pass));
      UNLOCK();
      // only write to flash when something changed (flash writes can disturb the RGB display)
      if (prefs.getString("ssid", "") != ssid) prefs.putString("ssid", ssid);
      if (prefs.getString("pass", "") != pass) prefs.putString("pass", pass);
      WiFi.disconnect();
      vTaskDelay(pdMS_TO_TICKS(200));
      last_disc_reason = 0;
      ble_pause_scan(true);  // WiFi and Bluetooth share the radio: give WiFi all of it while joining
      WiFi.begin(ssid, pass);
      connect_started = millis() | 1;
      was_up = false;
      set_wifi_status(TR("Connecting to %s..."), ssid);
    }

    save_pending();

    bool up = (WiFi.status() == WL_CONNECTED);
    {
      int rssi = up ? WiFi.RSSI() : 0;  // for the WiFi indicator on the home page
      LOCK();
      g.wifi_up = up;
      g.wifi_rssi = rssi;
      UNLOCK();
    }
    if (up && !was_up) {
      static bool ever_up = false;
      if (ever_up) {
        logf("WiFi: connected again, IP %s", WiFi.localIP().toString().c_str());
        web_wifi_back();
      }
      ever_up = true;
      set_wifi_status(TR("Connected to %s\nIP %s"), WiFi.SSID().c_str(), WiFi.localIP().toString().c_str());
      serf("WiFi connected. Internal heap free %u, largest block %u\n",
                       heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                       heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
      connect_started = 0;
      next_pick = 0;
      {  // it worked: remember it (first in the list)
        String now_ssid = WiFi.SSID();
        LOCK();
        if (now_ssid == g.ssid) wifi_remember(g.ssid, g.pass);
        UNLOCK();
      }
      ble_pause_scan(false);  // connected: Bluetooth scanning can continue
      if (!ntp_started) {
        configTime(0, 0, "pool.ntp.org", "time.google.com");  // UTC; local offset comes from Open-Meteo
        ntp_started = true;
      }
      cmd_weather = true;
    } else if (!up && was_up && power_on_battery()) {
      logf("WiFi: off while running on the battery");  // switched off on purpose: no reconnecting
      set_wifi_status(TR("Off while running on the battery"));
    } else if (!up && was_up) {
      logf("WiFi: connection lost (reason %u), reconnecting", last_disc_reason);
      set_wifi_status(TR("Connection lost - reconnecting..."));
      next_pick = (millis() + 60000UL) | 1;  // still gone in a minute: look for another one
    }
    was_up = up;

    if (!up && connect_started && millis() - connect_started > 20000) {
      set_wifi_status(TR("Could not connect: %s (reason %u)"), TR(disc_reason_text(last_disc_reason)), last_disc_reason);
      connect_started = 0;
      ble_pause_scan(false);  // don't leave Bluetooth paused; WiFi keeps retrying by itself
      next_pick = (millis() + 60000UL) | 1;  // then try the remembered networks again
    }

    if (cmd_geocode) {
      cmd_geocode = false;
      if (up) do_geocode();
      else set_loc_status(TR("Connect to WiFi first"));
    }

    LOCK();
    bool has_loc = g.has_loc;
    UNLOCK();
    /* every hour while the screen is awake (at once on waking if one is due), on
       request from the Refresh button, and a minute after a failed attempt */
    if (up && has_loc && (cmd_weather || (!screen_asleep && (int32_t)(millis() - next_weather) >= 0))) {
      cmd_weather = false;
      bool ok = do_weather();
      next_weather = millis() + (ok ? WEATHER_EVERY_MS : 60UL * 1000);
      if (!ok) USBSerial.println("Weather fetch failed");
    }

    vTaskDelay(pdMS_TO_TICKS(250));
  }
}

void net_start() {
  /* measured: only ~1.6 kB headroom at 6 kB, and this task does HTTP, JSON and
     flash writes, so give it another 2 kB */
  xTaskCreatePinnedToCore(net_task, "net", 8192, NULL, 1, NULL, 0);
}
