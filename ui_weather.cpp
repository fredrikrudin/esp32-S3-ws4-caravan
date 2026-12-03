// esp32-S3-ws4-caravan v1.2.0
/* Weather tab: the weather now with a large symbol and its description, then four
   day cards (today and three days ahead) with a symbol, high and low, rain and wind.
   Also moves WiFi/weather results from the network task into the UI. */
#include "app.h"

#define WX_DIM 0x9E9E9E   // secondary text
#define WX_RAIN 0x5DADE2  // rain amount, when there is some

static lv_obj_t *lbl_place, *now_icon, *lbl_temp, *lbl_cond, *lbl_hilo, *lbl_feels;
static lv_obj_t *lbl_wind, *lbl_hum, *lbl_sun, *lbl_updated;
static lv_obj_t *fc_day[4], *fc_icon[4], *fc_temp[4], *fc_rain[4], *fc_wind[4];
static Weather shown;  // what is on the tab, for the day/night symbol

/* a weather symbol label in one of the symbol fonts; set with set_icon() */
static lv_obj_t *make_icon(lv_obj_t *parent, const lv_font_t *font) {
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  (lv_label_set_text)(l, "");  // a symbol: never translated
  return l;
}

static void set_icon(lv_obj_t *l, int code, bool day) {
  uint32_t col;
  const char *sym = wx_symbol(code, day, &col);
  if (strcmp(lv_label_get_text(l), sym)) (lv_label_set_text)(l, sym);
  lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
}

/* a small symbol (wind, raindrop, sun) followed by its text, in a row */
static lv_obj_t *make_item(lv_obj_t *parent, const char *sym, uint32_t col) {
  lv_obj_t *row = make_row(parent, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_width(row, LV_SIZE_CONTENT);
  lv_obj_set_style_pad_column(row, 6, 0);
  lv_obj_t *ic = lv_label_create(row);
  lv_obj_set_style_text_font(ic, &font_weather_24, 0);
  lv_obj_set_style_text_color(ic, lv_color_hex(col), 0);
  (lv_label_set_text)(ic, sym);
  lv_obj_t *l = lv_label_create(row);
  (lv_label_set_text)(l, "");
  return l;
}

static lv_obj_t *small_label(lv_obj_t *parent, uint32_t col) {
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
  (lv_label_set_text)(l, "");
  return l;
}

void build_weather_tab() {
  lv_obj_set_flex_flow(tab_weather, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(tab_weather, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(tab_weather, 8, 0);
  lv_obj_set_style_pad_hor(tab_weather, 8, 0);

  lbl_place = make_grey_label(tab_weather);
  lv_label_set_text(lbl_place, g.has_loc ? g.place : "No location set");

  /* now: symbol, temperature, and the legend beside them */
  lv_obj_t *row = make_row(tab_weather, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(row, 16, 0);
  now_icon = make_icon(row, &font_weather_64);
  lbl_temp = lv_label_create(row);
  lv_obj_set_style_text_font(lbl_temp, FONT_BIG, 0);
  lv_label_set_text(lbl_temp, "--");
  lv_obj_t *leg = lv_obj_create(row);
  lv_obj_remove_style_all(leg);
  lv_obj_set_size(leg, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(leg, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(leg, 2, 0);
  lv_obj_clear_flag(leg, LV_OBJ_FLAG_CLICKABLE);
  lbl_cond = lv_label_create(leg);
  lv_label_set_text(lbl_cond, g.has_loc ? "Loading weather..." : "Set a location\nin Settings");
  lbl_hilo = small_label(leg, WX_DIM);
  lbl_feels = small_label(leg, WX_DIM);

  /* wind, humidity, sunrise and sunset */
  row = make_row(tab_weather, LV_FLEX_ALIGN_SPACE_EVENLY);
  lbl_wind = make_item(row, WX_WIND, 0xB0B8C0);
  lbl_hum = make_item(row, WX_DROP, WX_RAIN);
  lbl_sun = make_item(row, WX_SUN, 0xF5B32B);

  /* today and three days ahead */
  row = make_row(tab_weather, LV_FLEX_ALIGN_SPACE_BETWEEN);
  lv_obj_set_style_pad_column(row, 6, 0);
  lv_obj_set_style_pad_top(row, 4, 0);
  for (int i = 0; i < 4; i++) {
    lv_obj_t *card = lv_obj_create(row);
    lv_obj_set_flex_grow(card, 1);
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(card, 6, 0);
    lv_obj_set_style_pad_row(card, 3, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    fc_day[i] = lv_label_create(card);
    lv_label_set_text(fc_day[i], i ? "-" : "Today");
    fc_icon[i] = make_icon(card, &font_weather_40);
    fc_temp[i] = lv_label_create(card);
    lv_obj_set_style_text_font(fc_temp[i], ui_font(&lv_font_montserrat_20), 0);
    (lv_label_set_text)(fc_temp[i], "");
    fc_rain[i] = small_label(card, WX_DIM);
    fc_wind[i] = small_label(card, WX_DIM);
  }

  /* when it was fetched, and a button to fetch it now */
  row = make_row(tab_weather, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(row, 16, 0);
  lbl_updated = make_grey_label(row);
  lv_obj_t *btn = make_btn(row, LV_SYMBOL_REFRESH " Refresh", [](lv_event_t *e) {
    if (!g.has_loc) return;
    cmd_weather = true;  // the network task fetches it within a moment
    lv_label_set_text(lbl_updated, "Updating weather...");
  });
  lv_obj_set_height(btn, 36);
}

/* one day card: high (white) and low (grey) in one line, rain in blue when there is some */
static void show_day(int i, int code, float hi, float lo, float rain, float wind, int wdir) {
  char b[48];
  set_icon(fc_icon[i], code, true);
  snprintf(b, sizeof(b), "%.0f" DEG " #9E9E9E %.0f" DEG "#", hi, lo);
  lv_label_set_recolor(fc_temp[i], true);
  if (strcmp(lv_label_get_text(fc_temp[i]), b)) (lv_label_set_text)(fc_temp[i], b);
  snprintf(b, sizeof(b), rain >= 0.05f && rain < 10 ? "%.1f mm" : "%.0f mm", rain);
  if (strcmp(lv_label_get_text(fc_rain[i]), b)) (lv_label_set_text)(fc_rain[i], b);
  lv_obj_set_style_text_color(fc_rain[i], lv_color_hex(rain >= 0.05f ? WX_RAIN : WX_DIM), 0);
  snprintf(b, sizeof(b), "%.0f m/s %s", wind, wind_compass(wdir));
  if (strcmp(lv_label_get_text(fc_wind[i]), b)) (lv_label_set_text)(fc_wind[i], b);
}

static void show_weather(const Weather &w) {
  if (!w.valid) return;
  shown = w;
  char b[128];

  set_icon(now_icon, w.code, wx_daytime(w));
  snprintf(b, sizeof(b), "%.1f" DEG "C", w.temp);
  lv_label_set_text(lbl_temp, b);
  lv_label_set_text(lbl_cond, wmo_text(w.code));
  snprintf(b, sizeof(b), TR("H %.0f" DEG "  L %.0f" DEG), w.today_max, w.today_min);
  lv_label_set_text(lbl_hilo, b);
  snprintf(b, sizeof(b), TR("Feels %.1f" DEG), w.feels);
  lv_label_set_text(lbl_feels, b);

  snprintf(b, sizeof(b), "%.1f m/s %s", w.wind, wind_compass(w.wind_dir));
  (lv_label_set_text)(lbl_wind, b);
  snprintf(b, sizeof(b), "%d%%", w.humidity);
  (lv_label_set_text)(lbl_hum, b);
  snprintf(b, sizeof(b), LV_SYMBOL_UP " %02d:%02d  " LV_SYMBOL_DOWN " %02d:%02d", w.sunrise_min / 60, w.sunrise_min % 60,
           w.sunset_min / 60, w.sunset_min % 60);
  (lv_label_set_text)(lbl_sun, b);

  show_day(0, w.today_code, w.today_max, w.today_min, w.today_rain, w.today_wind, w.today_wdir);
  for (int i = 0; i < 3; i++) {
    lv_label_set_text(fc_day[i + 1], w.fc_day[i]);
    show_day(i + 1, w.fc_code[i], w.fc_max[i], w.fc_min[i], w.fc_rain[i], w.fc_wind[i], w.fc_wdir[i]);
  }

  if (w.fetched > 1700000000) {
    time_t t = w.fetched + g.utc_offset;
    struct tm tm;
    gmtime_r(&t, &tm);
    strftime(b, sizeof(b), TR("Updated %H:%M"), &tm);
    lv_label_set_text(lbl_updated, b);
  }
}

void format_local_time(char *tb, char *db) {
  time_t now = time(nullptr);
  if (now < 1700000000) {  // not synced yet
    strcpy(tb, "--:--");
    strcpy(db, TR("Waiting for time sync"));
    return;
  }
  time_t lt = now + g.utc_offset;
  struct tm tm;
  gmtime_r(&lt, &tm);
  strftime(tb, 16, "%H:%M", &tm);
  if (ui_translated)  // e.g. "onsdag 8 oktober 2026"
    snprintf(db, 64, "%s %d %s %d", tr_weekday(tm.tm_wday), tm.tm_mday, tr_month(tm.tm_mon), tm.tm_year + 1900);
  else
    strftime(db, 64, "%A %d %B %Y", &tm);
  if (!g.offset_valid) strlcat(db, TR("  (UTC)"), 64);
}

void clock_timer_cb(lv_timer_t *t) {
  /* the Weather tab has no clock of its own any more: this only turns the symbol
     for now from sun to moon (and back) at sunset and sunrise */
  if (!tab_visible(tab_weather) || !shown.valid) return;
  set_icon(now_icon, shown.code, wx_daytime(shown));
}

/* Moves WiFi/weather results from the network task into the UI */
void net_poll_cb(lv_timer_t *t) {
  if (xSemaphoreTake(g_mtx, 0) != pdTRUE) return;  // busy, try next time
  if (g.status_changed) {
    lv_label_set_text(lbl_wifi_status, g.wifi_status);
    g.status_changed = false;
  }
  bool picked = false;
  if (g.scan_ready) {
    lv_dropdown_set_options(dd_ssid, g.scan_list);
    lv_dropdown_set_selected(dd_ssid, g.scan_sel);
    g.scan_ready = false;
    picked = true;
  }
  static int wifis_shown = -1;
  bool wifis_changed = wifis_shown != g.wifis_ver;
  if (wifis_changed) wifis_shown = g.wifis_ver;
  if (g.loc_changed) {
    lv_label_set_text(lbl_loc, g.loc_status);
    lv_label_set_text(lbl_place, g.has_loc ? g.place : "No location set");
    g.loc_changed = false;
  }
  bool wx = g.weather_changed;
  Weather w;
  if (wx) {
    w = g.weather;
    g.weather_changed = false;
  }
  xSemaphoreGive(g_mtx);
  if (wx) show_weather(w);
  if (picked) wifi_ui_selected();  // a remembered network fills in its password
  if (wifis_changed) wifi_ui_refresh();  // a network was remembered or forgotten
}

/* ---------- weather symbols (start page) ----------
   WMO weather codes as Open-Meteo sends them, mapped to the Font Awesome glyphs in
   font_weather.c, each with a colour of its own */
const char *wx_symbol(int code, bool day, uint32_t *color) {
  if (code <= 1) { *color = day ? 0xF5B32B : 0xC8D2E0; return day ? "\uF185" : "\uF186"; }  // sun / moon
  if (code == 2) { *color = day ? 0xF5C04A : 0xC8D2E0; return day ? "\uF6C4" : "\uF6C3"; }  // cloud-sun / cloud-moon
  if (code == 3) { *color = 0xB0B8C0; return "\uF0C2"; }                                       // cloud
  if (code == 45 || code == 48) { *color = 0x9AA3AD; return "\uF75F"; }                        // fog, mist
  if ((code >= 71 && code <= 77) || code == 85 || code == 86) { *color = 0xE6F2FF; return "\uF2DC"; }  // snow
  if (code >= 95) { *color = 0xF39C12; return "\uF76C"; }                                      // thunder
  if (code == 65 || code == 67 || code == 82) { *color = 0x38A9F5; return "\uF740"; }          // heavy rain
  if (code == 80 || code == 81) { *color = 0x38A9F5; return day ? "\uF743" : "\uF73C"; }     // showers
  if (code >= 51 && code <= 67) { *color = 0x38A9F5; return "\uF73D"; }                        // drizzle, rain
  *color = 0xB0B8C0;
  return "\uF0C2";
}
