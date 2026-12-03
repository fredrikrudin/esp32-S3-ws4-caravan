// esp32-S3-ws4-caravan v1.2.1
/* Home tab: the start page, in the style of the Victron GX Boat Page.
   Straight gradient gauges along the left and right edges (battery and solar),
   the clock as the central figure, values beside each gauge, and a
   RuuviTag temperatures along the bottom, and the weather top left. */
#include "app.h"

#define COL_TRACK 0x10202C  // unlit part of a gauge
/* gauge gradients: deep shade at the bottom, bright at the top */
#define COL_BATT_DEEP 0x0B4A7A
#define COL_BATT_A 0x38A9F5  // battery blue
#define COL_SOLAR_DEEP 0x8A4D06
#define COL_SOLAR_A 0xF5B32B
#define COL_LOW_DEEP 0x6E1E16
#define COL_LOW 0xE74C3C  // below 20 %
#define CARD_BG 0x1B1F24

static lv_obj_t *bar_batt, *bar_solar;
static lv_obj_t *lbl_soc, *lbl_batt_sub, *lbl_ttg_cap, *lbl_ttg;
static lv_obj_t *lbl_solar, *lbl_solar_cap, *lbl_solar_sub;
static lv_obj_t *home_clock, *home_date, *lbl_charging;
static lv_obj_t *strip, *rv_col[MAX_RUUVI], *rv_temp[MAX_RUUVI], *rv_name[MAX_RUUVI];  // bottom strip
static lv_obj_t *spark_batt, *spark_solar;
static lv_obj_t *banner, *banner_lbl;
static lv_obj_t *wifi_icon, *wifi_bar[4];
static lv_obj_t *src_lbl, *wifi_box;  // what powers the board, just left of the WiFi indicator
static lv_obj_t *wx_icon, *wx_temp;  // weather, top left

static float solar_scale = 400;  // gauge top of scale, grows with the highest reading seen

/* WiFi indicator, top right: the WiFi symbol and four signal bars.
   Grey with no bars lit when not connected. */
static void make_wifi_indicator(lv_obj_t *parent) {
  lv_obj_t *box = wifi_box = lv_obj_create(parent);
  lv_obj_remove_style_all(box);
  lv_obj_set_size(box, 52, 20);
  lv_obj_align(box, LV_ALIGN_TOP_RIGHT, -40, 46);
  lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(box, LV_OBJ_FLAG_CLICKABLE);

  wifi_icon = lv_label_create(box);
  lv_label_set_text(wifi_icon, LV_SYMBOL_WIFI);
  lv_obj_set_style_text_color(wifi_icon, lv_color_hex(0x5A5A5A), 0);
  lv_obj_align(wifi_icon, LV_ALIGN_LEFT_MID, 0, 0);

  for (int i = 0; i < 4; i++) {
    lv_obj_t *b = lv_obj_create(box);
    lv_obj_remove_style_all(b);
    int h = 5 + i * 4;                       // 5, 9, 13, 17 px
    lv_obj_set_size(b, 4, h);
    lv_obj_align(b, LV_ALIGN_BOTTOM_LEFT, 28 + i * 6, -1);
    lv_obj_set_style_radius(b, 1, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x3A3A3A), 0);
    wifi_bar[i] = b;
  }
}

/* What powers the board: a flash and "12V" in grey on external power, a battery
   and its charge in orange on the LiPo (red below 20 %) */
static void update_power_source() {
  char b[24];
  bool low;
  bool lipo = power_source_text(b, sizeof(b), &low);
  if (strcmp(lv_label_get_text(src_lbl), b)) {
    (lv_label_set_text)(src_lbl, b);  // a symbol and a number: not translated
    lv_obj_update_layout(src_lbl);
    lv_obj_align_to(src_lbl, wifi_box, LV_ALIGN_OUT_LEFT_MID, -8, 0);  // right next to the WiFi symbol
  }
  lv_obj_set_style_text_color(src_lbl, lv_color_hex(!lipo ? 0x9E9E9E : low ? 0xE74C3C : 0xF39C12), 0);
}

static void update_wifi_indicator() {
  LOCK();
  bool up = g.wifi_up;
  int rssi = g.wifi_rssi;
  UNLOCK();
  int lit = !up ? 0 : rssi >= -55 ? 4 : rssi >= -65 ? 3 : rssi >= -75 ? 2 : 1;
  uint32_t col = lit >= 3 ? 0x2ECC71 : lit == 2 ? 0xF1C40F : 0xE74C3C;   // green, yellow, red
  static int last_lit = -1;
  if (lit == last_lit) return;
  last_lit = lit;
  lv_obj_set_style_text_color(wifi_icon, lv_color_hex(up ? 0xFFFFFF : 0x5A5A5A), 0);
  for (int i = 0; i < 4; i++)
    lv_obj_set_style_bg_color(wifi_bar[i], lv_color_hex(i < lit ? col : 0x3A3A3A), 0);
}

/* A straight gauge along one screen edge: fills from the bottom (0 %) upwards,
   with a gradient from a deep shade at the bottom to a bright one at the top */
static lv_obj_t *make_vbar(lv_obj_t *parent, bool left, uint32_t deep, uint32_t bright) {
  lv_obj_t *b = lv_bar_create(parent);
  lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(b, 16, 336);
  lv_obj_set_pos(b, left ? 14 : 450, 40);
  lv_bar_set_range(b, 0, 1000);
  lv_bar_set_value(b, 0, LV_ANIM_OFF);

  lv_obj_set_style_bg_color(b, lv_color_hex(COL_TRACK), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_radius(b, 8, LV_PART_MAIN);

  lv_obj_set_style_bg_color(b, lv_color_hex(bright), LV_PART_INDICATOR);       // top of the gradient
  lv_obj_set_style_bg_grad_color(b, lv_color_hex(deep), LV_PART_INDICATOR);    // bottom of the gradient
  lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_VER, LV_PART_INDICATOR);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_INDICATOR);
  lv_obj_set_style_radius(b, 8, LV_PART_INDICATOR);
  return b;
}

static lv_obj_t *make_value(lv_obj_t *parent, lv_align_t align, int x, int y, const lv_font_t *font, uint32_t color) {
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
  lv_obj_align(l, align, x, y);
  lv_label_set_text(l, "");
  return l;
}

void build_home_tab() {
  lv_obj_set_style_pad_all(tab_home, 0, 0);
  lv_obj_clear_flag(tab_home, LV_OBJ_FLAG_SCROLLABLE);

  bar_batt = make_vbar(tab_home, true, COL_BATT_DEEP, COL_BATT_A);
  bar_solar = make_vbar(tab_home, false, COL_SOLAR_DEEP, COL_SOLAR_A);

  /* warning/alarm banner across the top, hidden when all is well */
  banner = lv_obj_create(tab_home);
  lv_obj_remove_style_all(banner);
  lv_obj_set_pos(banner, 36, 8);
  lv_obj_set_size(banner, 408, 34);
  lv_obj_set_style_radius(banner, 8, 0);
  lv_obj_set_style_bg_opa(banner, LV_OPA_COVER, 0);
  lv_obj_clear_flag(banner, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(banner, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(banner, LV_OBJ_FLAG_HIDDEN);
  banner_lbl = lv_label_create(banner);
  lv_obj_set_width(banner_lbl, 390);
  lv_label_set_long_mode(banner_lbl, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(banner_lbl, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_center(banner_lbl);

  make_wifi_indicator(tab_home);

  /* what powers the board, left of the WiFi indicator */
  src_lbl = lv_label_create(tab_home);
  lv_obj_set_style_text_color(src_lbl, lv_color_hex(0x9E9E9E), 0);
  (lv_label_set_text)(src_lbl, "");

  /* weather, top left: opposite the WiFi indicator, beside the charging line */
  lv_obj_t *wx = lv_obj_create(tab_home);
  lv_obj_remove_style_all(wx);
  lv_obj_set_size(wx, LV_SIZE_CONTENT, 28);
  lv_obj_align(wx, LV_ALIGN_TOP_LEFT, 40, 40);
  lv_obj_set_flex_flow(wx, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(wx, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(wx, 8, 0);
  lv_obj_clear_flag(wx, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(wx, LV_OBJ_FLAG_CLICKABLE);
  wx_icon = lv_label_create(wx);
  lv_obj_set_style_text_font(wx_icon, &font_weather_24, 0);
  (lv_label_set_text)(wx_icon, "");  // a symbol: never translated
  wx_temp = lv_label_create(wx);
  lv_obj_set_style_text_color(wx_temp, lv_color_white(), 0);
  lv_label_set_text(wx_temp, "");

  /* centre: charging indicator, clock, date */
  lbl_charging = make_value(tab_home, LV_ALIGN_TOP_MID, 0, 44, FONT_UI, 0x2ECC71);
  home_clock = lv_label_create(tab_home);
  lv_obj_set_style_text_font(home_clock, FONT_SAVER, 0);
  lv_label_set_text(home_clock, "--:--");
  lv_obj_align(home_clock, LV_ALIGN_TOP_MID, 0, 68);
  home_date = make_value(tab_home, LV_ALIGN_TOP_MID, 0, 190, FONT_UI, 0x9E9E9E);

  /* left: battery */
  lbl_soc = make_value(tab_home, LV_ALIGN_TOP_LEFT, 40, 232, FONT_BIG, 0xFFFFFF);
  lbl_batt_sub = make_value(tab_home, LV_ALIGN_TOP_LEFT, 42, 274, FONT_UI, 0xC8C8C8);
  lbl_ttg_cap = make_value(tab_home, LV_ALIGN_TOP_LEFT, 42, 300, FONT_UI, 0x9E9E9E);
  lbl_ttg = make_value(tab_home, LV_ALIGN_TOP_LEFT, 42, 320, FONT_UI, 0xFFFFFF);

  /* right: solar */
  lbl_solar = make_value(tab_home, LV_ALIGN_TOP_RIGHT, -40, 232, FONT_BIG, 0xFFFFFF);
  lbl_solar_cap = make_value(tab_home, LV_ALIGN_TOP_RIGHT, -42, 274, FONT_UI, 0x9E9E9E);
  lbl_solar_sub = make_value(tab_home, LV_ALIGN_TOP_RIGHT, -42, 300, FONT_UI, 0xC8C8C8);

  /* the last ten minutes, under each column */
  spark_batt = make_sparkline(tab_home, COL_BATT_A, 150, 36, HIST_RECENT);
  lv_obj_set_pos(spark_batt, 40, 340);
  spark_solar = make_sparkline(tab_home, COL_SOLAR_A, 150, 36, HIST_RECENT);
  lv_obj_set_pos(spark_solar, 290, 340);

  /* bottom strip: the RuuviTags, one column each: temperature over the name */
  strip = lv_obj_create(tab_home);
  lv_obj_remove_style_all(strip);
  lv_obj_set_pos(strip, 50, 382);
  lv_obj_set_size(strip, 380, 46);
  lv_obj_set_style_bg_color(strip, lv_color_hex(CARD_BG), 0);
  lv_obj_set_style_bg_opa(strip, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(strip, 12, 0);
  lv_obj_set_flex_flow(strip, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(strip, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_clear_flag(strip, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(strip, LV_OBJ_FLAG_CLICKABLE);
  for (int i = 0; i < MAX_RUUVI; i++) {
    lv_obj_t *c = lv_obj_create(strip);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, 120, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(c, LV_OBJ_FLAG_CLICKABLE);
    rv_temp[i] = lv_label_create(c);
    lv_obj_set_style_text_font(rv_temp[i], ui_font(&lv_font_montserrat_16), 0);
    lv_obj_set_style_text_color(rv_temp[i], lv_color_white(), 0);
    lv_label_set_text(rv_temp[i], "");
    rv_name[i] = lv_label_create(c);
    lv_obj_set_style_text_color(rv_name[i], lv_color_hex(0x9E9E9E), 0);
    lv_obj_set_width(rv_name[i], 116);
    lv_obj_set_style_text_align(rv_name[i], LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(rv_name[i], LV_LABEL_LONG_DOT);
    (lv_label_set_text)(rv_name[i], "");  // the user's names: not translated
    rv_col[i] = c;
  }
}

void home_timer_cb(lv_timer_t *t) {
  char b[96], tb[16], db[64];
  uint32_t now = millis();
  if (!tab_visible(tab_home)) return;

  format_local_time(tb, db);
  set_label(home_clock, tb);
  set_label(home_date, db);
  update_wifi_indicator();
  update_power_source();

  /* ---- banner ---- */
  char msg[48];
  uint8_t level;
  if (alarms_top(msg, sizeof(msg), &level)) {
    lv_obj_set_style_bg_color(banner, lv_color_hex(level == ALARM_LEVEL_ALARM ? 0xC0392B : 0xB9770E), 0);
    snprintf(b, sizeof(b), LV_SYMBOL_WARNING "  %s", msg);
    set_label(banner_lbl, b);
    lv_obj_clear_flag(banner, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(banner, LV_OBJ_FLAG_HIDDEN);
  }

  /* ---- Victron ---- */
  static VicCfg cfg[MAX_VIC];
  static VicData dat[MAX_VIC];
  xSemaphoreTake(vic_mtx, portMAX_DELAY);
  memcpy(cfg, vic_cfg, sizeof(cfg));
  memcpy(dat, vic_data, sizeof(dat));
  xSemaphoreGive(vic_mtx);

  float pv_sum = 0, yield_sum = 0;
  bool pv_any = false;
  int bm = -1;
  for (int i = 0; i < MAX_VIC; i++) {
    if (!cfg[i].used || !vic_fresh(dat[i], now) || !dat[i].key_ok) continue;
    if (cfg[i].type == VIC_SOLAR) {
      if (!isnan(dat[i].pv_w)) {
        pv_sum += dat[i].pv_w;
        pv_any = true;
      }
      if (!isnan(dat[i].yield_kwh)) yield_sum += dat[i].yield_kwh;
    } else if (cfg[i].type == VIC_BATTMON && bm < 0) {
      bm = i;
    }
  }

  /* ---- battery: Victron monitor first, otherwise the BMS ---- */
  static BmsData bms;
  bms_get(&bms);
  bool bms_fresh = feat_bms && bms.valid && now - bms.updated < 30000;
  float soc = NAN, batt_w = NAN;
  int ttg = -1;
  if (bm >= 0 && !isnan(dat[bm].soc)) {
    const VicData &d = dat[bm];
    soc = d.soc;
    if (!isnan(d.batt_v) && !isnan(d.batt_i)) batt_w = d.batt_v * d.batt_i;
    ttg = d.remaining_min;
    if (!isnan(d.batt_v)) {
      if (!isnan(batt_w)) snprintf(b, sizeof(b), "%.2f V  %+.0f W", d.batt_v, batt_w);
      else snprintf(b, sizeof(b), "%.2f V", d.batt_v);
      set_label(lbl_batt_sub, b);
    }
  } else if (bms_fresh) {
    soc = bms.soc;
    if (!isnan(bms.curr)) batt_w = bms.volt * bms.curr;
    if (!isnan(batt_w)) snprintf(b, sizeof(b), "%.2f V  %+.0f W", bms.volt, batt_w);
    else snprintf(b, sizeof(b), "%.2f V", bms.volt);
    set_label(lbl_batt_sub, b);
  } else {
    set_label(lbl_batt_sub, "No data");
  }

  if (isnan(soc)) {
    set_label(lbl_soc, "--");
    lv_bar_set_value(bar_batt, 0, LV_ANIM_OFF);
  } else {
    snprintf(b, sizeof(b), LV_SYMBOL_BATTERY_FULL " %.0f%%", soc);
    set_label(lbl_soc, b);
    lv_bar_set_value(bar_batt, (int)(soc * 10), LV_ANIM_OFF);
    lv_obj_set_style_bg_color(bar_batt, lv_color_hex(soc < 20 ? COL_LOW : COL_BATT_A), LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_color(bar_batt, lv_color_hex(soc < 20 ? COL_LOW_DEEP : COL_BATT_DEEP), LV_PART_INDICATOR);
  }

  /* time to go, only while discharging */
  if (ttg >= 0 && !isnan(batt_w) && batt_w < 0) {
    set_label(lbl_ttg_cap, "Time To Go");
    snprintf(b, sizeof(b), "%dh %02dm", ttg / 60, ttg % 60);
    set_label(lbl_ttg, b);
  } else {
    set_label(lbl_ttg_cap, "");
    set_label(lbl_ttg, "");
  }

  /* charging indicator, like the boat page's status letter */
  if (!isnan(batt_w) && batt_w > 5) set_label(lbl_charging, LV_SYMBOL_CHARGE " Charging");
  else if (!isnan(batt_w) && batt_w < -5) set_label(lbl_charging, "");
  else set_label(lbl_charging, "");

  /* ---- solar ---- */
  if (pv_any) {
    if (pv_sum > solar_scale) solar_scale = pv_sum;  // gauge grows to fit the highest reading
    snprintf(b, sizeof(b), "%.0f W", pv_sum);
    set_label(lbl_solar, b);
    set_label(lbl_solar_cap, "Solar");
    snprintf(b, sizeof(b), TR("Today %.2f kWh"), yield_sum);
    set_label(lbl_solar_sub, b);
    lv_bar_set_value(bar_solar, (int)(pv_sum / solar_scale * 1000), LV_ANIM_OFF);
  } else {
    set_label(lbl_solar, "--");
    set_label(lbl_solar_cap, "Solar");
    set_label(lbl_solar_sub, "No data");
    lv_bar_set_value(bar_solar, 0, LV_ANIM_OFF);
  }

  /* ---- the small graphs ---- */
  const HistSample *rec = history_recent();
  if (rec) {
    static float buf[HIST_RECENT];
    for (int i = 0; i < HIST_RECENT; i++) buf[i] = rec[i].soc;
    set_sparkline(spark_batt, buf, HIST_RECENT, 5);
    for (int i = 0; i < HIST_RECENT; i++) buf[i] = rec[i].pv_w;
    set_sparkline(spark_solar, buf, HIST_RECENT, 20);
  }

  /* ---- bottom strip: one column per RuuviTag, temperature over the name ---- */
  static RuuviTag copy[MAX_TAGS];
  xSemaphoreTake(ruuvi_mtx, portMAX_DELAY);
  memcpy(copy, tags, sizeof(tags));
  xSemaphoreGive(ruuvi_mtx);
  int shown = 0;
  for (int s = 0; s < MAX_RUUVI; s++) {
    bool used = feat_ruuvi && ruuvi_cfg[s].used;
    if (!used) {
      lv_obj_add_flag(rv_col[s], LV_OBJ_FLAG_HIDDEN);
      continue;
    }
    lv_obj_clear_flag(rv_col[s], LV_OBJ_FLAG_HIDDEN);
    shown++;
    strcpy(b, "--");
    for (int i = 0; i < MAX_TAGS; i++)
      if (copy[i].used && !strcmp(copy[i].addr, ruuvi_cfg[s].mac) && copy[i].has_temp &&
          (power_on_battery() || now - copy[i].last_seen < sensor_stale_ms(600000UL))) {
        snprintf(b, sizeof(b), "%.1f" DEG "C", copy[i].temp);
        break;
      }
    set_label(rv_temp[s], b);
    if (strcmp(lv_label_get_text(rv_name[s]), ruuvi_cfg[s].name)) (lv_label_set_text)(rv_name[s], ruuvi_cfg[s].name);
  }
  if (shown) lv_obj_clear_flag(strip, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(strip, LV_OBJ_FLAG_HIDDEN);  // no tags added: nothing to show

  Weather w;
  LOCK();
  w = g.weather;
  UNLOCK();

  /* weather symbol and temperature, top left */
  if (w.valid) {
    uint32_t col;
    const char *sym = wx_symbol(w.code, wx_daytime(w), &col);
    if (strcmp(lv_label_get_text(wx_icon), sym)) (lv_label_set_text)(wx_icon, sym);
    static uint32_t last_col = 0xFFFFFFFF;
    if (col != last_col) {
      last_col = col;
      lv_obj_set_style_text_color(wx_icon, lv_color_hex(col), 0);
    }
    snprintf(b, sizeof(b), "%.0f" DEG "C", w.temp);
    set_label(wx_temp, b);
  } else {
    if (lv_label_get_text(wx_icon)[0]) (lv_label_set_text)(wx_icon, "");
    set_label(wx_temp, "");
  }
}
