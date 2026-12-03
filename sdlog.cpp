// esp32-S3-ws4-caravan v1.1.0
/* Logging to the Serial Monitor, to a ring buffer in PSRAM (readable at /log in
   the browser) and, if switched on, to the TF card.
   The card uses SDMMC in 1-bit mode: GPIO2 clock, GPIO1 command, GPIO4 data,
   so no chip-select pin is needed. Those pins are shared with the display's
   configuration SPI, which is only used while the panel starts up. */
#include "app.h"
#include <SD_MMC.h>
#include <Wire.h>
#include <SPI.h>
#include <SD.h>
#include "WS_CH32_IO.h"
#include <esp_log.h>

#define SD_CLK 2  // also LCD_SCL: the panel only uses it while starting up
#define SD_CMD 1  // also LCD_SDA
#define SD_D0 4
/* SPI mode: SCK=2, MOSI=1, MISO=4. Waveshare's own description for this board
   says the card's chip select is pulled low by the I2C expander, so the SD
   library is handed a pin it can toggle harmlessly (GPIO44, RS485 TX, unused). */
#define SD_SPI_CS 44
#define LOG_RING 12288  // bytes kept for the web view (smaller = less PSRAM traffic)
#define SD_FLUSH_MS 5000  // how often the file is flushed

static SemaphoreHandle_t log_mtx;
static char *ring = nullptr;  // in PSRAM
static size_t ring_len = 0;   // bytes used (grows to LOG_RING, then wraps)
static size_t ring_pos = 0;
static bool ring_wrapped = false;

static bool sd_mounted = false;
static bool sd_spi = false;  // true = mounted over SPI, false = SD (SDMMC) mode
static char sd_msg[64] = N_("Not started");
static File log_file;
static char log_name[32] = "/caravan.log";
static uint32_t last_flush = 0;
static uint32_t dropped = 0;

static void ring_write(const char *s, size_t n) {
  if (!ring) return;
  for (size_t i = 0; i < n; i++) {
    ring[ring_pos++] = s[i];
    if (ring_pos >= LOG_RING) {
      ring_pos = 0;
      ring_wrapped = true;
    }
  }
  ring_len = ring_wrapped ? LOG_RING : ring_pos;
}

/* Waveshare's own SD demo sets the three pins and mounts in 1-bit mode, but it
   also waits 3 s after starting the CH32 chip, which powers parts of the board.
   Mounting too early is the most likely reason a card is not found, so the same
   wait is honoured here, and slower bus speeds are tried before giving up. */
/* One mount attempt at a given speed; 0 = library default.
   GPIO2 and GPIO1 are also the display's setup bus (SCK and MOSI). Once the
   panel has started they stay configured as plain outputs, which stops the
   card's answers on the command line from getting through - so the pins are
   released and given pull-ups first, as an SD bus needs. */
static void release_pins() {
  gpio_reset_pin((gpio_num_t)SD_CLK);
  gpio_reset_pin((gpio_num_t)SD_CMD);
  gpio_reset_pin((gpio_num_t)SD_D0);
  delay(5);
}

/* SPI attempt that leaves the expander alone */
static bool try_mount_spi_raw(uint32_t freq) {
  release_pins();
  SPI.end();
  SPI.begin(SD_CLK, SD_D0, SD_CMD, -1);  // SCK, MISO, MOSI
  if (SD.begin(SD_SPI_CS, SPI, freq) && SD.cardType() != CARD_NONE) {
    sd_spi = true;
    return true;
  }
  SD.end();
  sd_spi = false;
  return false;
}

/* SPI mode, with the expander bit that holds chip select pulled LOW */
static bool try_mount_spi(uint8_t cs_bits, uint32_t freq) {
  uint8_t out = (WS_CH32_IO::OUT_DISPLAY_ON & ~cs_bits) | WS_CH32_IO::PIN_SYS_EN;  // chip select low; display and power kept
  WS_CH32_IO::writeRegister(Wire, WS_CH32_IO::REG_OUTPUT, out);
  release_pins();
  SPI.end();
  SPI.begin(SD_CLK, SD_D0, SD_CMD, -1);  // SCK, MISO, MOSI
  if (SD.begin(SD_SPI_CS, SPI, freq) && SD.cardType() != CARD_NONE) {
    sd_spi = true;
    return true;
  }
  SD.end();
  return false;
}

static bool try_mount(int freq) {
  sd_spi = false;
  gpio_reset_pin((gpio_num_t)SD_CLK);
  gpio_reset_pin((gpio_num_t)SD_CMD);
  gpio_reset_pin((gpio_num_t)SD_D0);
  pinMode(SD_CMD, INPUT_PULLUP);
  pinMode(SD_D0, INPUT_PULLUP);
  delay(5);

  SD_MMC.setPins(SD_CLK, SD_CMD, SD_D0);
  bool ok = freq ? SD_MMC.begin("/sdcard", true, false, freq) : SD_MMC.begin("/sdcard", true);
  if (ok && SD_MMC.cardType() != CARD_NONE) return true;
  SD_MMC.end();
  return false;
}

/* The card's D3 line doubles as chip select: if it is low at power-up the card
   starts in SPI mode and ignores SD-mode commands (error 0x107, send_op_cond
   timeout). On this board that line goes to the CH32 chip, and which bit it is
   differs between revisions - so read the registers and try the possibilities. */
bool sd_log_probe() {
  uint8_t dir = 0, out = 0;
  bool have_dir = WS_CH32_IO::readRegister(Wire, WS_CH32_IO::REG_DIRECTION, &dir);
  bool have_out = WS_CH32_IO::readRegister(Wire, WS_CH32_IO::REG_OUTPUT, &out);
  logf("SD probe: CH32 direction=0x%02X (%s), output=0x%02X (%s)",
       dir, have_dir ? "read" : "read failed", out, have_out ? "read" : "read failed");

  /* The V4.0 schematic puts chip select on EXIO4 (0x10), so that is tried first.
     A direction bit of 1 is an output (Waveshare's driver). SYS_EN (0x20) is never
     touched and always stays an output: on battery, letting it go switches the
     board off - this probe used to try every bit and both directions. */
  const uint8_t bits[] = { 0x10, 0x02, 0x04, 0x08, 0x40, 0x80, 0x01 };
  const uint8_t dirs[] = { 0xFF };  // written as 0x7E: the charger status and RTC alarm stay inputs
  bool found = false;

  esp_log_level_set("sdmmc_common", ESP_LOG_NONE);
  esp_log_level_set("sdmmc_sd", ESP_LOG_NONE);
  esp_log_level_set("vfs_fat_sdmmc", ESP_LOG_NONE);
  logf("SD probe: starting (SPI first; direction register included this time)");

  /* nothing touched at all, in case the board handles it itself */
  if (try_mount_spi_raw(400000)) {
    logf("SD probe: >>> SPI works with the expander untouched <<<");
    found = true;
  }

  for (uint8_t dir : dirs) {
    if (found) break;
    WS_CH32_IO::writeRegister(Wire, WS_CH32_IO::REG_DIRECTION, dir & 0x7E);  // charger status and RTC alarm stay inputs
    delay(20);
    for (uint8_t b : bits) {
      wd_beat();  // the probe takes a while: tell the watchdog we're fine
      /* SPI mode wants chip select low */
      WS_CH32_IO::writeRegister(Wire, WS_CH32_IO::REG_OUTPUT, (WS_CH32_IO::OUT_DISPLAY_ON & ~b) | WS_CH32_IO::PIN_SYS_EN);
      delay(30);
      if (try_mount_spi_raw(400000)) {
        logf("SD probe: >>> SPI works: direction 0x%02X, bit 0x%02X low <<<", dir, b);
        found = true;
        break;
      }
      /* SD mode wants it high */
      WS_CH32_IO::writeRegister(Wire, WS_CH32_IO::REG_OUTPUT, WS_CH32_IO::OUT_DISPLAY_ON | b | WS_CH32_IO::PIN_SYS_EN);
      delay(30);
      if (try_mount(SDMMC_FREQ_PROBING)) {
        logf("SD probe: >>> SD mode works: direction 0x%02X, bit 0x%02X high <<<", dir, b);
        found = true;
        break;
      }
      logf("SD probe: direction 0x%02X, bit 0x%02X -> no card either way", dir, b);
    }
  }

  logf("SD probe: finished - %s", found ? "card found" : "no card in any combination");
  esp_log_level_set("sdmmc_common", ESP_LOG_ERROR);
  esp_log_level_set("sdmmc_sd", ESP_LOG_ERROR);
  esp_log_level_set("vfs_fat_sdmmc", ESP_LOG_ERROR);

  if (!found) {  // put the expander back as it was
    if (have_dir) WS_CH32_IO::writeRegister(Wire, WS_CH32_IO::REG_DIRECTION, dir | WS_CH32_IO::PIN_SYS_EN);
    WS_CH32_IO::writeRegister(Wire, WS_CH32_IO::REG_OUTPUT, (have_out && out ? out : WS_CH32_IO::OUT_DISPLAY_ON) | WS_CH32_IO::PIN_SYS_EN);
  }
  if (found) {
    uint64_t mb = (sd_spi ? SD.cardSize() : SD_MMC.cardSize()) / (1024 * 1024);
    log_file = sd_fs().open(log_name, FILE_APPEND);
    sd_mounted = (bool)log_file;
    snprintf(sd_msg, sizeof(sd_msg), sd_mounted ? TR("Logging to %s (card %llu MB)") : TR("Card found but cannot write"),
             log_name, (unsigned long long)mb);
  } else {
    strlcpy(sd_msg, TR("No card found (see the log)"), sizeof(sd_msg));
  }
  return found;
}

/* The V4 board wires the card for SPI (SCK 2, MOSI 1, MISO 4) with chip select
   handled on the board, which is what the probe found. SD (SDMMC) mode, as in
   Waveshare's own example, does not work here, so it is only a fallback. */
bool sd_log_mount() {
  if (sd_mounted) return true;

  if (millis() < 3200) {  // as in Waveshare's example: let the board settle
    logf("SD: waiting for the board to settle before mounting");
    delay(3200 - millis());
  }

  const uint32_t speeds[] = { 20000000, 4000000, 400000 };
  bool ok = false;
  for (uint32_t f : speeds) {
    if (try_mount_spi_raw(f)) {
      logf("SD: mounted over SPI at %lu kHz", (unsigned long)(f / 1000));
      ok = true;
      break;
    }
  }
  if (!ok) {  // just in case a future board revision uses SD mode
    for (int f : { 0, SDMMC_FREQ_PROBING }) {
      if (try_mount(f)) {
        logf("SD: mounted in SD mode");
        ok = true;
        break;
      }
    }
  }

  if (!ok) {
    strlcpy(sd_msg, TR("No card found (retrying every minute)"), sizeof(sd_msg));
    log_fault("SD: no card found - retrying every minute; use Probe card in Settings if it stays away");
    return false;
  }

  uint64_t mb = (sd_spi ? SD.cardSize() : SD_MMC.cardSize()) / (1024 * 1024);
  log_file = sd_fs().open(log_name, FILE_APPEND);
  if (!log_file) {
    if (sd_spi) SD.end();
    else SD_MMC.end();
    strlcpy(sd_msg, TR("Card found, but cannot write"), sizeof(sd_msg));
    log_fault("SD: card found (%llu MB) but the file could not be opened - FAT32?", (unsigned long long)mb);
    return false;
  }
  sd_mounted = true;
  snprintf(sd_msg, sizeof(sd_msg), TR("Logging to %s (card %llu MB, %s)"), log_name, (unsigned long long)mb,
           sd_spi ? TR("SPI") : TR("SD mode"));
  logf("SD: mounted, card %llu MB (%s)", (unsigned long long)mb, sd_spi ? "SPI" : "SD mode");
  static bool header_written = false;  // once per boot, not once per mount
  if (!header_written) {
    log_file.printf("\n--- board started, %lu ms ---\n", (unsigned long)millis());
    header_written = true;
  }
  return true;
}

fs::FS &sd_fs() {
  return sd_spi ? (fs::FS &)SD : (fs::FS &)SD_MMC;
}

void sd_log_unmount() {
  if (!sd_mounted) return;
  log_file.close();
  if (sd_spi) SD.end();
  else SD_MMC.end();
  sd_mounted = false;
  strlcpy(sd_msg, TR("Card not in use"), sizeof(sd_msg));
}

bool sd_log_ok() {
  return sd_mounted;
}

const char *sd_log_status() {
  return sd_msg;
}

size_t sd_log_size() {
  return sd_mounted ? log_file.size() : 0;
}

void log_begin() {
  log_mtx = xSemaphoreCreateMutex();
  ring = (char *)heap_caps_malloc(LOG_RING, MALLOC_CAP_SPIRAM);
  if (!ring) USBSerial.println("Log ring buffer allocation failed");
}

/* One log line to USB serial (if wanted), the ring buffer behind /log and the card */
/* Every line starts with the local date and time ("2026-10-11 19:12:05"), or
   with the time since start ("+0:00:12") until the clock is set from the internet */
static int log_stamp(char *out, size_t len) {
  time_t now = time(nullptr);
  /* the local offset is known once the settings are loaded (or the weather has
     come); before that the clock may be set (it survives a restart) but the time
     would show as UTC */
  if (now > 1700000000 && g.offset_valid) {
    time_t lt = now + g.utc_offset;  // read without the lock: logf may be called while it is held
    struct tm tm;
    gmtime_r(&lt, &tm);
    return (int)strftime(out, len, "%Y-%m-%d %H:%M:%S ", &tm);
  }
  uint32_t s = millis() / 1000;
  return snprintf(out, len, "+%lu:%02lu:%02lu ", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
}

static void log_line(bool to_serial, const char *fmt, va_list ap) {
  char buf[224];
  int st = log_stamp(buf, 24);
  if (st < 0 || st >= 24) st = 0;
  int n = vsnprintf(buf + st, sizeof(buf) - 1 - st, fmt, ap);
  if (n < 0) return;
  n += st;
  if (n > (int)sizeof(buf) - 2) n = sizeof(buf) - 2;
  if (n && buf[n - 1] != '\n') {  // every entry is one line
    buf[n++] = '\n';
    buf[n] = 0;
  }

  if (to_serial) USBSerial.print(buf);
  if (!log_mtx) return;

  if (xSemaphoreTake(log_mtx, pdMS_TO_TICKS(50)) != pdTRUE) {
    dropped++;
    return;
  }
  ring_write(buf, n);
  if (feat_sdlog) {
    /* a missing card must not mean a full mount attempt per log line */
    static uint32_t next_try = 0;
    if (!sd_mounted && (int32_t)(millis() - next_try) >= 0) {
      next_try = millis() + 60000;  // try again in a minute
      xSemaphoreGive(log_mtx);      // mounting is slow: don't hold the log lock
      wd_beat();                    // a mount can take several seconds: not a hang
      sd_log_mount();
      wd_beat();
      xSemaphoreTake(log_mtx, portMAX_DELAY);
    }
    if (sd_mounted) {
      uint32_t t0 = millis();
      log_file.print(buf);
      if (millis() - last_flush > SD_FLUSH_MS) {
        log_file.flush();
        last_flush = millis();
      }
      uint32_t took = millis() - t0;
      if (took > 2000) {  // a card that answers this slowly is worth knowing about (said without the card)
        static char note[64];
        snprintf(note, sizeof(note), "SD: writing one log line took %lu ms\n", (unsigned long)took);
        ring_write(note, strlen(note));
      }
    }
  } else if (sd_mounted) {
    sd_log_unmount();
  }
  xSemaphoreGive(log_mtx);
}

/* Normal log lines: always kept in /log and on the card, on USB serial only
   when the serial monitor is switched on (Settings -> Device -> Debug) */
void logf(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  log_line(feat_serial, fmt, ap);
  va_end(ap);
}

/* Errors and warnings: on USB serial too, even with the serial monitor off */
void log_fault(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  log_line(true, fmt, ap);
  va_end(ap);
}

/* Diagnostics for USB serial only (boot figures, BLE frames): serial monitor on */
void serf(const char *fmt, ...) {
  if (!feat_serial) return;
  char buf[200];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  USBSerial.print(buf);
}

void serln(const char *s) {
  if (feat_serial) USBSerial.println(s);
}

/* ESP-IDF's own messages (WiFi, SD driver ...): errors only unless the monitor is on */
void serial_apply() {
  esp_log_level_set("*", feat_serial ? ESP_LOG_WARN : ESP_LOG_ERROR);
}

/* Copies the ring buffer, oldest first, into the caller's String */
void log_dump(String &out) {
  if (!ring || !log_mtx) return;
  xSemaphoreTake(log_mtx, portMAX_DELAY);
  out.reserve(ring_len + 64);
  if (ring_wrapped) out.concat(ring + ring_pos, LOG_RING - ring_pos);
  out.concat(ring, ring_pos);
  xSemaphoreGive(log_mtx);
}

/* ---------- card management (all called from the UI) ---------- */
const char *sd_log_name() {
  return log_name;
}

/* Card type, size and how much is used */
void sd_card_info(char *out, size_t n) {
  if (!sd_mounted) {
    snprintf(out, n, TR("No card mounted"));
    return;
  }
  const char *type = "unknown";
  switch (sd_spi ? SD.cardType() : SD_MMC.cardType()) {
    case CARD_MMC: type = "MMC"; break;
    case CARD_SD: type = "SDSC"; break;
    case CARD_SDHC: type = "SDHC"; break;
    default: break;
  }
  uint64_t total = (sd_spi ? SD.totalBytes() : SD_MMC.totalBytes()) / (1024 * 1024);
  uint64_t used = (sd_spi ? SD.usedBytes() : SD_MMC.usedBytes()) / (1024 * 1024);
  snprintf(out, n, TR("%s card, %llu MB used of %llu MB"), type, (unsigned long long)used, (unsigned long long)total);
}

/* Starts a new file: caravan.log, caravan-1.log, caravan-2.log ... */
bool sd_log_new_file() {
  if (!sd_mounted) return false;
  xSemaphoreTake(log_mtx, portMAX_DELAY);
  log_file.close();
  for (int i = 1; i < 100; i++) {
    char name[32];
    snprintf(name, sizeof(name), "/caravan-%d.log", i);
    if (!sd_fs().exists(name)) {
      strlcpy(log_name, name, sizeof(log_name));
      break;
    }
  }
  log_file = sd_fs().open(log_name, FILE_WRITE);
  bool ok = (bool)log_file;
  snprintf(sd_msg, sizeof(sd_msg), ok ? TR("Logging to %s") : TR("Could not create %s"), log_name);
  xSemaphoreGive(log_mtx);
  return ok;
}

/* Deletes every log file except the one being written */
int sd_log_delete_old() {
  if (!sd_mounted) return 0;
  int n = 0;
  xSemaphoreTake(log_mtx, portMAX_DELAY);
  File root = sd_fs().open("/");
  for (File f = root.openNextFile(); f; f = root.openNextFile()) {
    String name = String("/") + f.name();
    bool is_log = name.endsWith(".log");
    f.close();
    if (is_log && name != String(log_name)) {
      if (sd_fs().remove(name.c_str())) n++;
    }
  }
  root.close();
  xSemaphoreGive(log_mtx);
  return n;
}

/* Files on the card, one per line, for the web page */
void sd_list_files(String &out) {
  if (!sd_mounted) {
    out = "No card mounted";
    return;
  }
  File root = sd_fs().open("/");
  for (File f = root.openNextFile(); f; f = root.openNextFile()) {
    out += f.name();
    out += '\t';
    out += String((uint32_t)f.size());
    out += '\n';
    f.close();
  }
  root.close();
}

/* One line per start, plus a warning when the build environment looks wrong.
   LVGL's pool silently moving back into internal RAM (an updated lv_conf.h)
   starved the UI and crashed it inside build_ui(); this makes that visible. */
void log_boot_banner() {
  logf("esp32-S3-ws4-caravan %s, built " __DATE__ " " __TIME__, FW_VERSION);
  logf("LVGL %d.%d.%d, pool %u kB, internal free %u, psram free %u",
       LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR, LVGL_VERSION_PATCH,
       (unsigned)(LV_MEM_SIZE / 1024),
       heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
       heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
#ifndef LV_MEM_POOL_ALLOC
  log_fault("WARNING: LVGL's pool is in internal RAM. Put these in lv_conf.h:");
  log_fault("  #define LV_MEM_POOL_INCLUDE <esp32-hal-psram.h>");
  log_fault("  #define LV_MEM_POOL_ALLOC ps_malloc");
  log_fault("  (without them the UI can run out of memory and crash in build_ui)");
#endif
  if (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < 1000000)
    log_fault("WARNING: little or no PSRAM. Set Tools -> PSRAM to OPI PSRAM.");
}
