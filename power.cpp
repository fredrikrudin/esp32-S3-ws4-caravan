// esp32-S3-ws4-caravan v1.2.1
/* Power saving and a periodic performance log.
 *
 * Power saving while the screen saver shows: the backlight is dimmed (ui_saver.cpp),
 * hidden tabs are not redrawn and the weather is not fetched.
 *
 * The CPU always runs at 240 MHz. Slowing it to 80 MHz under the screen saver
 * (and in battery mode) made the board freeze: display and web page both stopped
 * after "Power: CPU at 80 MHz". WiFi modem sleep is used only while the web server
 * is switched off: in modem sleep the radio misses most multicast packets, so
 * http://<name>.local/ stops resolving.
 *
 * The performance log prints one line every 30 s: free memory, the largest
 * block, PSRAM, the LVGL pool and how much stack each task has left. It is the
 * measurement that told us the LVGL pool belonged in PSRAM. */
#include "app.h"
#include <algorithm>
#include <WiFi.h>
#include <NimBLEDevice.h>
#include <Wire.h>
#include "WS_CH32_IO.h"

volatile bool screen_asleep = false;

/* Called by the screen saver when it starts and stops. The CPU speed is left
   alone: changing it froze the board (see the top of this file). */
void power_set_saving(bool asleep) {
  screen_asleep = asleep;  // the weather is not fetched while nobody looks
}

/* ---------- where internal RAM goes ---------- */
static int32_t mem_sum[MEM_SOURCES];  // written from two tasks: rough sums are enough
static uint32_t mem_count[MEM_SOURCES];

void mem_note(int source, int32_t change) {
  if (source < 0 || source >= MEM_SOURCES) return;
  mem_sum[source] += change;  // only rough sums: an occasional lost update doesn't matter
  mem_count[source]++;
}

/* Every 10 minutes: free internal RAM and how it changed, and the part of that
   change that happened during Bluetooth scans and battery connection attempts.
   A steady fall that matches one of them shows what keeps memory. */
static void mem_report() {
  static uint32_t next = 0, last_free = 0;
  if (next && (int32_t)(millis() - next) < 0) return;
  next = millis() + 600000;
  uint32_t f = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  if (last_free)
    logf("Memory: internal free %u (lowest %u, largest block %u), %+d in 10 min; "
         "during %u Bluetooth scans %+d, during %u battery connects %+d, during %u Shelly Bluetooth reads %+d",
         (unsigned)f, (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
         (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), (int)(f - last_free),
         (unsigned)mem_count[MEM_BLE_SCAN], (int)mem_sum[MEM_BLE_SCAN],
         (unsigned)mem_count[MEM_BMS_CONNECT], (int)mem_sum[MEM_BMS_CONNECT],
         (unsigned)mem_count[MEM_SHELLY_BT], (int)mem_sum[MEM_SHELLY_BT]);
  last_free = f;
  for (int i = 0; i < MEM_SOURCES; i++) mem_sum[i] = mem_count[i] = 0;
}

/* Called from loop() */
void perf_service() {
  mem_report();

  static uint32_t next = 0;
  if (next && (int32_t)(millis() - next) < 0) return;
  next = millis() + 30000;

  /* Always on: internal RAM running short is what stops WiFi and the web page,
     so it is logged (at most every 10 minutes) even without the performance log */
  {
    static uint32_t next_warn = 0;
    uint32_t f = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    if (f < 16384 && (int32_t)(millis() - next_warn) >= 0) {
      next_warn = millis() + 600000;
      logf("Memory: internal RAM low, %u free (lowest %u, largest block %u) after %lu min",
           (unsigned)f, (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), (unsigned long)(millis() / 60000));
    }
  }
  if (!DEBUG_LOG && !feat_perflog) return;

  static uint32_t worst = 0xFFFFFFFF;
  uint32_t now_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  if (now_free < worst) worst = now_free;

  lv_mem_monitor_t mem;
  lv_mem_monitor(&mem);
  logf("perf: internal free %u (min %u, largest %u), psram free %u, lvgl %u%% of %u, cpu %d MHz",
       heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
       heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
       heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
       heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
       (unsigned)mem.used_pct, (unsigned)mem.total_size,
       getCpuFrequencyMhz());

  /* stack headroom, so the task sizes can be trimmed with confidence */
  const char *names[] = { "net", "bms", "shelly", "loopTask" };
  char line[140] = "perf: stack left";
  bool tight = false;
  for (const char *n : names) {
    TaskHandle_t h = xTaskGetHandle(n);
    if (!h) continue;
    unsigned left = uxTaskGetStackHighWaterMark(h);
    if (left < 1024) tight = true;  // under 1 kB is close to a stack overflow
    char part[32];
    snprintf(part, sizeof(part), " %s=%u%s", n, left, left < 1024 ? "!" : "");
    strlcat(line, part, sizeof(line));
  }
  logf("%s%s", line, tight ? "  <- marked tasks are close to overflowing" : "");
}

/* ---------- running on the onboard LiPo ----------
 * There is no "external power lost" signal, so it is inferred from the cell:
 * not charging, and the voltage falling steadily. On battery the board becomes a
 * local display: WiFi off, Bluetooth scanning once every 6 minutes so the Victron
 * and RuuviTag readings stay current, and the screen dimmed until touched. Below the shutdown threshold it closes the
 * log, unmounts the card and sleeps, so the cell is never run flat.
 */
static bool on_battery = false;
static float batt_min = 0;  // lowest smoothed voltage since going onto the battery
static lv_obj_t *batt_banner = nullptr, *batt_banner_lbl = nullptr;

bool power_on_battery() {
  return on_battery;
}

/* What powers the board, for the start page and the screen saver: a flash and
   EXT_POWER_TEXT ("12V") on external power, a battery symbol and the charge on the
   LiPo. Returns true while on the LiPo; *low is set below 20 %. */
static int last_pct = -1;  // the LiPo's charge at the last reading (every 10 s)

bool power_source_text(char *buf, size_t n, bool *low) {
  if (low) *low = false;
  if (!on_battery) {
    snprintf(buf, n, LV_SYMBOL_CHARGE " " EXT_POWER_TEXT);
    return false;
  }
  int pct = last_pct;
  const char *sym = pct >= 80 ? LV_SYMBOL_BATTERY_FULL : pct >= 55 ? LV_SYMBOL_BATTERY_3
                  : pct >= 30 ? LV_SYMBOL_BATTERY_2 : pct >= 10 ? LV_SYMBOL_BATTERY_1 : LV_SYMBOL_BATTERY_EMPTY;
  if (pct < 0) snprintf(buf, n, "%s", LV_SYMBOL_BATTERY_2);
  else snprintf(buf, n, "%s %d%%", sym, pct);
  if (low) *low = pct >= 0 && pct < 20;
  return true;
}

static void make_banner() {
  if (batt_banner) return;
  batt_banner = lv_obj_create(lv_layer_top());  // on top of every tab and screen
  lv_obj_remove_style_all(batt_banner);
  lv_obj_set_size(batt_banner, 480, 34);
  lv_obj_align(batt_banner, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_obj_set_style_bg_color(batt_banner, lv_color_hex(0x8A4D06), 0);
  lv_obj_set_style_bg_opa(batt_banner, LV_OPA_COVER, 0);
  lv_obj_clear_flag(batt_banner, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(batt_banner, LV_OBJ_FLAG_SCROLLABLE);
  batt_banner_lbl = lv_label_create(batt_banner);
  lv_obj_set_style_text_color(batt_banner_lbl, lv_color_white(), 0);
  lv_obj_center(batt_banner_lbl);
}

static void enter_battery_mode(int pct) {
  on_battery = true;
  log_fault("Power: external power lost, running on the battery (%d%%)", pct);

  /* a local display from here on */
  WiFi.disconnect(true, false);
  WiFi.mode(WIFI_OFF);
  /* Bluetooth stays on, but listens only one scan every 6 minutes (BATT_SCAN_S in
     ble.cpp), so the Victron and RuuviTag readings keep coming at little cost */
  ble_pause_scan(false);  // in case WiFi was joining and had paused it
  ble_scan_now();         // the first one now, then every 6 minutes
  logf("Power: Bluetooth now scans every %d minutes", BATT_SCAN_S / 60);

  /* dim straight away, as the screen saver: a tap brings the screen back at full
     brightness, and it dims again after 30 s without touch. (Dimming the main
     screen directly left it dark with nothing to bring it back: touches went to
     the dark screen, so the board looked switched off.) The CPU stays at 240 MHz:
     80 MHz froze the board. */
  saver_show_now();

  make_banner();
  lv_obj_clear_flag(batt_banner, LV_OBJ_FLAG_HIDDEN);
}

static void leave_battery_mode() {
  on_battery = false;
  logf("Power: external power is back - restarting to bring WiFi and Bluetooth up");
  if (batt_banner) lv_obj_add_flag(batt_banner, LV_OBJ_FLAG_HIDDEN);
  set_backlight(bl_normal);
  lv_refr_now(NULL);
  delay(500);
  ESP.restart();  // the cleanest way back: both radios start from scratch
}

/* Switch the board off. Releasing SYS_EN cuts the battery power, which is truly
   off (the power button starts it again). With USB power the board is still
   powered after that, so it sleeps instead, until the power button is pressed. */
static void switch_off(const char *banner) {
  make_banner();
  lv_label_set_text(batt_banner_lbl, banner);
  lv_obj_clear_flag(batt_banner, LV_OBJ_FLAG_HIDDEN);
  lv_refr_now(NULL);
  delay(1500);
  sd_log_unmount();  // flush and close the log first
  set_backlight(0);
  delay(200);
  board_release_power();
  delay(500);  // on battery the power is gone by now
  esp_sleep_enable_ext0_wakeup((gpio_num_t)POWER_KEY_GPIO, 0);  // still here: USB power
  esp_deep_sleep_start();
}

static void soft_shutdown(int pct) {
  log_fault("Power: battery at %d%% - shutting down", pct);
  switch_off(TR("Battery empty - switching off"));
}

/* The power button (BAT_PWR, Key1). It switches the battery power on in hardware;
   the firmware can read it on GPIO16 (SYS_OUT, low while pressed). As in
   Waveshare's own firmware, a double press switches the board off. A single press
   wakes the screen. */
void power_key_service() {
  static bool init = false, was_down = false;
  static uint32_t down_at = 0, last_release = 0;
  static int presses = 0;
  if (!init) {
    pinMode(POWER_KEY_GPIO, INPUT);  // R22 on the board pulls it up
    init = true;
    was_down = digitalRead(POWER_KEY_GPIO) == LOW;  // held from switching on: not a press
    return;
  }
  bool down = digitalRead(POWER_KEY_GPIO) == LOW;
  uint32_t now = millis();
  if (down && !was_down) down_at = now;
  if (!down && was_down && now - down_at > 30) {  // a press (longer than contact bounce)
    presses = (now - last_release < 600) ? presses + 1 : 1;
    last_release = now;
    if (presses == 1) {
      logf("Power: power button pressed");
      saver_wake();
    } else if (presses >= 2) {
      logf("Power: power button pressed twice - switching off");
      switch_off(TR("Switching off"));
    }
  }
  was_down = down;
}

/* Called from loop(); samples the cell every 5 s.
 * There is no "external power" signal on this board, so it is worked out. The
 * reading jumps by up to +-80 mV from one sample to the next, so the decisions use
 * the median of the last minute (12 samples), which ignores the odd wild reading.
 *  - unplugged from a computer: the USB host disappears - at once;
 *  - the median falls by more than 0.06 V within three minutes (a charger held the
 *    cell up, now the board's own load pulls it down);
 *  - the median is below BATT_ON_V (4.12 V) while the charger is idle. On USB power
 *    the charger starts charging again when the cell drops to about 4.1 V, and STAT
 *    then says so; a cell below 4.12 V that nothing charges is running the board.
 *    This also covers a board started on the battery alone (the power button),
 *    which has never seen external power go.
 * Never while STAT says charging: that needs USB power.
 * Back to external power: a USB host appears, STAT turns to charging (trusted only
 * if it read "idle" when battery mode began), or the median climbs clearly above
 * the lowest it reached on the battery (a charger pushes it up). */
void power_battery_service() {
  if (!feat_battmode) return;
  static uint32_t next = 0;
  if (next && (int32_t)(millis() - next) < 0) return;
  next = millis() + 5000;

  float v;
  int pct;
  bool charging;
  if (!board_battery(&v, &pct, &charging)) {  // no cell fitted, or no reading
    if (on_battery) log_fault("Power: lost the battery reading");
    return;
  }
  if (v < 3.0f || v > 4.6f) {  // implausible: don't act on a bad measurement
    log_fault("Power: ignoring a battery reading of %.2f V", v);
    return;
  }

  /* median of the last minute */
  static float last[12];
  static int n = 0, li = 0;
  last[li] = v;
  li = (li + 1) % 12;
  if (n < 12) n++;
  float sorted[12];
  memcpy(sorted, last, sizeof(float) * n);
  std::sort(sorted, sorted + n);
  float med = n % 2 ? sorted[n / 2] : (sorted[n / 2 - 1] + sorted[n / 2]) / 2;
  pct = board_lipo_percent(med);
  last_pct = pct;  // for power_source_text()

  /* the highest median over the last three minutes (36 samples) */
  static float meds[36];
  static int mi = 0;
  meds[mi] = med;
  mi = (mi + 1) % 36;
  float peak = 0;
  for (float m : meds) peak = m > peak ? m : peak;

  bool usb = (bool)USBSerial;  // a USB host is attached: external power, certainly
  static bool had_host = false;
  if (millis() < 30000 || n < 6) {  // let the readings settle after a start
    had_host |= usb;
    return;
  }

  /* the charger's STAT pin: low while it charges, which needs USB power. Trusted to
     end battery mode only if it read "not charging" when battery mode began, so a
     pin that never changes can't restart the board over and over. */
  static int stat_at_entry = -1, stat_on = 0;
  int stat = board_charger_stat();

  if (!on_battery) {
    const char *why = nullptr;
    if (had_host && !usb) why = "USB host gone";
    else if (usb || stat == 1) why = nullptr;  // a computer, or the charger working: USB power is there
    else if (peak - med > 0.06f) why = "voltage fell";
    else if (n >= 12 && med < BATT_ON_V && stat == 0) why = "below 4.12 V and not charging";
    had_host = usb;
    if (why) {
      logf("Power: on the battery (%s, median %.2f V, charger %s)", why, med, stat == 1 ? "charging" : stat == 0 ? "idle" : "unknown");
      batt_min = med;
      stat_at_entry = stat;
      stat_on = 0;
      enter_battery_mode(pct);
    }
  } else {
    if (med < batt_min) batt_min = med;
    stat_on = (stat_at_entry == 0 && stat == 1) ? stat_on + 1 : 0;
    if (usb || stat_on >= 2 || med - batt_min > 0.10f) {  // power is back
      logf("Power: external power again (%s, median %.2f V)", usb ? "USB host" : stat_on >= 2 ? "charger charging" : "voltage rose", med);
      leave_battery_mode();
      return;
    }
    static int low_count = 0;
    low_count = (pct <= batt_shutdown_pct) ? low_count + 1 : 0;
    if (low_count >= 3) {  // three readings below the threshold
      soft_shutdown(pct);
      return;
    }
    if (batt_banner_lbl) {
      char b[64];
      snprintf(b, sizeof(b), TR(LV_SYMBOL_BATTERY_2 "  Running on battery  -  %d%%  (%.2f V)"), pct, med);
      lv_label_set_text(batt_banner_lbl, b);
    }
  }
}

/* ---------- battery and USB status on the Serial Monitor ----------
 * One line every 5 s while "Log memory and CPU" is on in Settings -> Power, or
 * with DEBUG_LOG set. USB is detected through the CDC port: a connected host
 * means USB power, though a plain charger gives no CDC connection, so the
 * voltage and its trend are what really tell the story.
 */
void battery_monitor() {
  static uint32_t next = 0;
  if (next && (int32_t)(millis() - next) < 0) return;
  next = millis() + 5000;
  if (!DEBUG_LOG && !feat_perflog) return;

  /* finer watchdog stages: if this part ever hangs again, the restart message
     names the step (the I2C read from the CH32 chip, or writing the log line) */
  wd_stage("battery monitor: I2C read");
  float v = 0;
  uint16_t raw = 0;
  bool read_ok = WS_CH32_IO::readBatteryVoltage(Wire, &v, &raw, 4);
  wd_stage("battery monitor: USB check");
  bool usb = (bool)USBSerial;  // true while a USB host is attached
  wd_stage("battery monitor: log line");

  static float prev = 0;
  const char *trend = "steady";
  if (prev > 0) {
    if (v - prev > 0.005f) trend = "rising";
    else if (prev - v > 0.005f) trend = "falling";
  }
  prev = v;

  if (!read_ok) {
    log_fault("BATT: no reading from the CH32 (I2C problem?)  USB=%s", usb ? "yes" : "no");
    return;
  }
  if (!raw || v < 2.5f) {
    logf("BATT: no cell connected (raw=%u, %.3f V)  USB=%s", raw, v, usb ? "yes" : "no");
    return;
  }
  int stat = board_charger_stat();
  logf("BATT: %.3f V (raw=%u) %s%s  USB=%s  charger=%s  key=%s  mode=%s", v, raw, trend,
       v >= 4.15f ? ", full or charging" : "", usb ? "yes" : "no",
       stat == 1 ? "charging" : stat == 0 ? "idle" : "?", digitalRead(POWER_KEY_GPIO) == LOW ? "down" : "up",
       on_battery ? "battery" : "external");
}
