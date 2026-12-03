// esp32-S3-ws4-caravan v1.2.0
/* Board hardware: IO expander, touch, RGB display, LVGL driver setup, backlight */
#include "app.h"
#include <type_traits>
#include "Arduino_GFX_Library.h"
#include "TouchDrvGT911.hpp"
#include "WS_CH32_IO.h"  // after TouchDrvGT911 (it clears SensorLib's DEFAULT_SDA/SCL macros)

#define LVGL_TICK_PERIOD_MS 2

HWCDC USBSerial;

static TouchDrvGT911 GT911;
static int16_t touch_x[5], touch_y[5];
static uint8_t gt911_i2c_addr = 0;
static bool gt911_available = false;

static lv_disp_draw_buf_t draw_buf;

static Arduino_DataBus *bus = new Arduino_SWSPI(
  GFX_NOT_DEFINED /* DC */, 42 /* CS */,
  2 /* SCK */, 1 /* MOSI */, GFX_NOT_DEFINED /* MISO */);

/* Bounce buffers: the display is fed from two small buffers in internal RAM,
   refilled from the framebuffer in PSRAM, so the picture holds steady when
   WiFi, Bluetooth and the SD card also use PSRAM.
   GFX Library for Arduino 1.5.x always takes 40 lines for them: 2 x 38.4 kB =
   77 kB of internal RAM, the single biggest user of it on this board. From
   1.6 the size is ours to choose: 10 lines (2 x 9.6 kB, as in Espressif's own
   RGB panel example) gives back about 58 kB. 0 turns them off. */
#define BOUNCE_LINES 10

/* The same panel settings for either library version: 1.6 and later take the
   bounce buffer size as one more argument, 1.5 doesn't */
static int bounce_lines = 40;  // for the boot log

template <typename P, typename... A>
static P *make_panel(A... a) {
  if constexpr (std::is_constructible<P, A..., size_t>::value) {
    bounce_lines = BOUNCE_LINES;
    return new P(a..., (size_t)(BOUNCE_LINES * 480));
  } else {
    return new P(a...);
  }
}

static Arduino_ESP32RGBPanel *rgbpanel = make_panel<Arduino_ESP32RGBPanel>(
  (int8_t)40 /* DE */, (int8_t)39 /* VSYNC */, (int8_t)38 /* HSYNC */, (int8_t)41 /* PCLK */,
  (int8_t)46 /* R0 */, (int8_t)3 /* R1 */, (int8_t)8 /* R2 */, (int8_t)18 /* R3 */, (int8_t)17 /* R4 */,
  (int8_t)14 /* G0 */, (int8_t)13 /* G1 */, (int8_t)12 /* G2 */, (int8_t)11 /* G3 */, (int8_t)10 /* G4 */, (int8_t)9 /* G5 */,
  (int8_t)5 /* B0 */, (int8_t)45 /* B1 */, (int8_t)48 /* B2 */, (int8_t)47 /* B3 */, (int8_t)21 /* B4 */,
  (uint16_t)1 /* hsync_polarity */, (uint16_t)10 /* hsync_front_porch */, (uint16_t)8 /* hsync_pulse_width */, (uint16_t)50 /* hsync_back_porch */,
  (uint16_t)1 /* vsync_polarity */, (uint16_t)10 /* vsync_front_porch */, (uint16_t)8 /* vsync_pulse_width */, (uint16_t)20 /* vsync_back_porch */,
  /* A lower pixel clock needs less PSRAM bandwidth, which stops the panel from
     losing sync (the whole image shifted down) when WiFi, Bluetooth, the SD card
     and the log buffer are all using PSRAM. 10 MHz is about 47 frames/s. */
  (uint16_t)0 /* pclk_active_neg */, (int32_t)10000000 /* prefer_speed */, false /* useBigEndian */,
  (uint16_t)0 /* de_idle_high */, (uint16_t)0 /* pclk_idle_high */);

static Arduino_RGB_Display *gfx = new Arduino_RGB_Display(
  480 /* width */, 480 /* height */, rgbpanel, 2 /* rotation */, true /* auto_flush */,
  bus, GFX_NOT_DEFINED /* RST */, st7701_type1_init_operations, sizeof(st7701_type1_init_operations));

#if LV_USE_LOG != 0
static void my_print(const char *buf) {
  USBSerial.printf("%s", buf);
  USBSerial.flush();
}
#endif

static void my_disp_flush(lv_disp_drv_t *disp, const lv_area_t *area, lv_color_t *color_p) {
  uint32_t w = (area->x2 - area->x1 + 1);
  uint32_t h = (area->y2 - area->y1 + 1);
#if (LV_COLOR_16_SWAP != 0)
  gfx->draw16bitBeRGBBitmap(area->x1, area->y1, (uint16_t *)&color_p->full, w, h);
#else
  gfx->draw16bitRGBBitmap(area->x1, area->y1, (uint16_t *)&color_p->full, w, h);
#endif
  lv_disp_flush_ready(disp);
}

static void lvgl_tick(void *arg) {
  lv_tick_inc(LVGL_TICK_PERIOD_MS);
}

static void my_touchpad_read(lv_indev_drv_t *indev_driver, lv_indev_data_t *data) {
  if (!gt911_available) {
    data->state = LV_INDEV_STATE_REL;
    return;
  }
  uint8_t touched = GT911.getPoint(touch_x, touch_y, GT911.getSupportTouchPoint());
  if (touched > 0) {
    for (int i = 0; i < touched; ++i) {
      int16_t tx = touch_x[i];
      int16_t ty = touch_y[i];
      switch (gfx->getRotation()) {
        case 0: break;
        case 1:
          tx = touch_y[i];
          ty = gfx->height() - touch_x[i];
          break;
        case 2:
          tx = gfx->width() - touch_x[i];
          ty = gfx->height() - touch_y[i];
          break;
        case 3:
          tx = gfx->width() - touch_y[i];
          ty = touch_x[i];
          break;
      }
      data->state = LV_INDEV_STATE_PR;
      data->point.x = tx;
      data->point.y = ty;
    }
  } else {
    data->state = LV_INDEV_STATE_REL;
  }
}

static void boot_i2c_scan() {
  serln("Scanning I2C bus...");
  int n = 0;
  for (uint8_t address = 1; address < 127; address++) {
    Wire.beginTransmission(address);
    if (Wire.endTransmission() == 0) {
      serf("I2C device found at address 0x%02X\n", address);
      n++;
      if (address == GT911_SLAVE_ADDRESS_L || address == GT911_SLAVE_ADDRESS_H) gt911_i2c_addr = address;
    }
  }
  serln(n ? "I2C scan completed" : "No I2C devices found");
}

/* ---------- the CH32V003 helper chip (I2C 0x24) ----------
   From Waveshare's V4.0 schematic: EXIO0 charger status (ETA6098 STAT), EXIO1 touch
   reset, EXIO2 touch INT, EXIO3 LCD reset, EXIO4 SD chip select, EXIO5 SYS_EN (holds
   the battery power switch on), EXIO6 buzzer, EXIO7 RTC alarm. Direction bit 1 =
   output. SYS_EN must stay high: on battery, clearing it switches the board off. */
#define CH32_STAT (1 << 0)
#define CH32_TP_INT (1 << 2)
#define CH32_SD_CS (1 << 4)
#define CH32_DIR (0xFF & ~CH32_STAT & ~WS_CH32_IO::PIN_RTC_INT)  // STAT and the RTC alarm are inputs

static uint8_t ch32_out = WS_CH32_IO::OUT_DISPLAY_ON;  // what the output register holds

static bool ch32_write_out(uint8_t v) {
  bool ok = WS_CH32_IO::writeRegister(Wire, WS_CH32_IO::REG_OUTPUT, v);
  if (ok) ch32_out = v;
  return ok;
}

/* Charger status from the ETA6098's STAT pin (open drain, low while charging).
   1 = charging, 0 = not charging (no USB power, or the cell is full), -1 = no reading */
int board_charger_stat() {
  uint8_t in = 0;
  if (!WS_CH32_IO::readRegister(Wire, WS_CH32_IO::REG_INPUT, &in, WS_CH32_IO::I2C_ADDRESS, 2)) return -1;
  return (in & CH32_STAT) ? 0 : 1;
}

/* Switch the board off as the power button's double press does: release SYS_EN.
   On battery that cuts the power at once. With USB power the board stays powered,
   so the caller goes to deep sleep afterwards. */
void board_release_power() {
  ch32_write_out(ch32_out & ~WS_CH32_IO::PIN_SYS_EN);
}

/* Is the GT911's configuration loaded? It can come up with an empty one (version 0,
   resolution 0x0) when its INT line was let go too soon after reset, and then never
   reports a touch (ESPHome issue 23642). Config version at 0x8047, X/Y at 0x8048. */
static bool gt911_config_ok(uint8_t addr, uint8_t *ver, uint16_t *w, uint16_t *h) {
  Wire.beginTransmission(addr);
  Wire.write(0x80);
  Wire.write(0x47);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)addr, 5) != 5) return false;
  uint8_t b[5];
  for (auto &x : b) x = Wire.read();
  *ver = b[0];
  *w = b[1] | (b[2] << 8);
  *h = b[3] | (b[4] << 8);
  return *ver != 0 && *w != 0 && *h != 0;
}

/* The touch chip's reset as Waveshare's board package does it: reset low for 200 ms
   with INT held low (which picks address 0x5D), then 300 ms before anything talks to it. */
static void gt911_reset() {
  ch32_write_out((ch32_out & ~WS_CH32_IO::PIN_LCD_TOUCH_RST & ~CH32_TP_INT) | WS_CH32_IO::PIN_SYS_EN);
  delay(200);
  ch32_write_out(ch32_out | WS_CH32_IO::PIN_LCD_TOUCH_RST);
  delay(300);
}

static bool init_gt911(int sda_pin, int scl_pin) {
  Wire.begin(sda_pin, scl_pin);
  delay(100);
  boot_i2c_scan();
  for (int attempt = 1; attempt <= 3; attempt++) {
    if (gt911_i2c_addr) {
      uint8_t ver = 0;
      uint16_t w = 0, h = 0;
      bool cfg = gt911_config_ok(gt911_i2c_addr, &ver, &w, &h);
      serf("GT911 at 0x%02X: config version %u, %ux%u%s\n", gt911_i2c_addr, ver, w, h, cfg ? "" : " (empty)");
      if (cfg) break;
    }
    if (attempt == 3) break;
    USBSerial.printf("GT911: %s - resetting it again (%d of 2)\n", gt911_i2c_addr ? "empty configuration" : "not found", attempt);
    gt911_reset();
    gt911_i2c_addr = 0;
    boot_i2c_scan();
  }
  if (gt911_i2c_addr == 0) {
    USBSerial.println("GT911 not found in I2C scan");
    return false;
  }
  GT911.setPins(-1, -1);
  if (GT911.begin(Wire, gt911_i2c_addr, sda_pin, scl_pin)) {
    serf("GT911 initialized at 0x%02X\n", gt911_i2c_addr);
    return true;
  }
  USBSerial.printf("Failed to initialize GT911 at 0x%02X\n", gt911_i2c_addr);
  return false;
}

void board_init() {
  if (!WS_CH32_IO::begin(Wire, WS_CH32_IO::DEFAULT_I2C_SDA, WS_CH32_IO::DEFAULT_I2C_SCL,
                         WS_CH32_IO::DEFAULT_I2C_FREQ, &USBSerial)) {
    USBSerial.println("CH32V003 IO expander init failed");
  }
  /* charger status and RTC alarm as inputs; everything else stays an output */
  WS_CH32_IO::writeRegister(Wire, WS_CH32_IO::REG_DIRECTION, CH32_DIR);
  ch32_out = WS_CH32_IO::OUT_DISPLAY_ON;  // what begin() left in the output register

  gt911_available = init_gt911(WS_CH32_IO::DEFAULT_I2C_SDA, WS_CH32_IO::DEFAULT_I2C_SCL);
  if (gt911_available) {
    GT911.setHomeButtonCallback([](void *user_data) {
      serln("Home button pressed!");
    },
                                NULL);
    GT911.setMaxTouchPoint(1);
  } else {
    USBSerial.println("GT911 not found; LVGL will run without touch input.");
  }

  gfx->begin();
  delay(50);  // let the panel settle before the rest of the system wakes up
  uint32_t screen_w = gfx->width();
  uint32_t screen_h = gfx->height();

  lv_init();
  serf("Internal heap after display init: %u (bounce buffers %d lines%s)\n", heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
       bounce_lines, bounce_lines == 40 ? ", fixed by GFX Library 1.5: 1.6 or later saves ~58 kB" : "");

  /* LVGL draw buffers in PSRAM, so internal RAM stays free for WiFi and BLE */
  size_t buf_px = screen_w * 60;
  lv_color_t *buf1 = (lv_color_t *)heap_caps_malloc(buf_px * sizeof(lv_color_t), MALLOC_CAP_SPIRAM);
  lv_color_t *buf2 = (lv_color_t *)heap_caps_malloc(buf_px * sizeof(lv_color_t), MALLOC_CAP_SPIRAM);
  if (!buf1 || !buf2) USBSerial.println("LVGL buffer allocation failed!");

#if LV_USE_LOG != 0
  lv_log_register_print_cb(my_print);
#endif

  lv_disp_draw_buf_init(&draw_buf, buf1, buf2, buf_px);

  static lv_disp_drv_t disp_drv;
  lv_disp_drv_init(&disp_drv);
  disp_drv.hor_res = screen_w;
  disp_drv.ver_res = screen_h;
  disp_drv.flush_cb = my_disp_flush;
  disp_drv.draw_buf = &draw_buf;
  disp_drv.sw_rotate = 1;
  lv_disp_drv_register(&disp_drv);

  if (gt911_available) {
    static lv_indev_drv_t indev_drv;
    lv_indev_drv_init(&indev_drv);
    indev_drv.type = LV_INDEV_TYPE_POINTER;
    indev_drv.read_cb = my_touchpad_read;
    lv_indev_drv_register(&indev_drv);
  }

  const esp_timer_create_args_t tick_args = {
    .callback = &lvgl_tick,
    .name = "lvgl_tick"
  };
  esp_timer_handle_t tick_timer = NULL;
  esp_timer_create(&tick_args, &tick_timer);
  esp_timer_start_periodic(tick_timer, LVGL_TICK_PERIOD_MS * 1000);
}

/* Backlight PWM comes from the CH32V003 chip. Inverted on this board: 0 = full, 255 = off */
void set_backlight(uint8_t pct) {
  uint8_t pwm = 255 - (uint16_t)pct * 255 / 100;
  /* 255 is fully off (Waveshare issue 14). The dimmest steps just below it are
     kept to 247, as the ESPHome V4 board file does, so a low level stays steady. */
  if (pct > 0 && pwm > 247) pwm = 247;
  static int last = -1;
  if (pwm == last) return;  // skip repeated I2C writes
  if (WS_CH32_IO::setPwm(Wire, pwm)) last = pwm;
  else USBSerial.printf("Backlight: setPwm(%u) failed\n", pwm);
}

/* ---------- onboard LiPo ----------
   The CH32 chip measures the battery through a divider (REG_ADC).
   There is no charge-status line, so "charging" is inferred from the voltage:
   a single LiPo cell sits at 4.15 V or above only while on charge or just off it. */
bool board_battery(float *volts, int *percent, bool *charging) {
  float v = 0;
  uint16_t raw = 0;  // always pass this: the library writes to it without checking for null
  if (!WS_CH32_IO::readBatteryVoltage(Wire, &v, &raw, 4)) return false;
  if (!raw) return false;  // no reading at all means nothing is connected
  if (v < 2.5f) return false;  // nothing connected (or far too flat to be a cell)

  if (volts) *volts = v;
  /* the charger says so itself (STAT low); the voltage is the fallback */
  if (charging) {
    int st = board_charger_stat();
    *charging = st == 1 || (st < 0 && v >= 4.15f);
  }
  if (percent) {
    /* rough LiPo curve: 3.30 V empty, 3.70 nominal, 4.15 full */
    static const float curve[][2] = { { 3.30f, 0 }, { 3.50f, 10 }, { 3.65f, 30 }, { 3.75f, 50 }, { 3.87f, 70 }, { 4.00f, 85 }, { 4.15f, 100 } };
    float p = 100;
    if (v <= curve[0][0]) {
      p = 0;
    } else {
      for (unsigned i = 1; i < sizeof(curve) / sizeof(curve[0]); i++) {
        if (v <= curve[i][0]) {
          float span = curve[i][0] - curve[i - 1][0];
          p = curve[i - 1][1] + (v - curve[i - 1][0]) / span * (curve[i][1] - curve[i - 1][1]);
          break;
        }
      }
    }
    *percent = (int)(p + 0.5f);
  }
  return true;
}
