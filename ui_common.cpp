// esp32-S3-ws4-caravan v1.1.0
/* UI core: tabview, on-screen keyboard, widget helpers, timers.
   All LVGL code runs in the Arduino loop task only. */
#include "app.h"

static lv_obj_t *tabview;
lv_obj_t *tab_home, *tab_power, *tab_battery, *tab_relays, *tab_shelly, *tab_temp, *tab_weather, *tab_settings, *kb;
static lv_coord_t settings_pad_bottom = 0;

/* Hex keypad for the Victron encryption key */
static const char *hex_kb_map[] = { "1", "2", "3", "4", "5", "6", "\n",
                                    "7", "8", "9", "0", "A", "B", "\n",
                                    "C", "D", "E", "F", LV_SYMBOL_BACKSPACE, "\n",
                                    LV_SYMBOL_KEYBOARD, LV_SYMBOL_OK, "" };
static const lv_btnmatrix_ctrl_t hex_kb_ctrl[] = {
  1, 1, 1, 1, 1, 1,
  1, 1, 1, 1, 1, 1,
  1, 1, 1, 1, LV_KEYBOARD_CTRL_BTN_FLAGS | 2,
  LV_KEYBOARD_CTRL_BTN_FLAGS | 2, LV_KEYBOARD_CTRL_BTN_FLAGS | 2
};

/* ---------- keyboard ---------- */
/* The settings page now has sub-pages, so pad the one that really scrolls */
static lv_obj_t *kb_pad_target = NULL;

static lv_obj_t *scrolling_parent(lv_obj_t *o) {
  for (lv_obj_t *p = lv_obj_get_parent(o); p; p = lv_obj_get_parent(p))
    if (lv_obj_has_flag(p, LV_OBJ_FLAG_SCROLLABLE)) return p;
  return tab_settings;
}

void kb_show(lv_obj_t *ta) {
  // text areas made with hex = true get the hex keypad
  lv_keyboard_set_mode(kb, lv_obj_has_flag(ta, LV_OBJ_FLAG_USER_1) ? LV_KEYBOARD_MODE_USER_1 : LV_KEYBOARD_MODE_TEXT_LOWER);
  lv_keyboard_set_textarea(kb, ta);
  lv_obj_clear_flag(kb, LV_OBJ_FLAG_HIDDEN);
  kb_pad_target = scrolling_parent(ta);
  lv_obj_set_style_pad_bottom(kb_pad_target, KB_H, 0);  // room to scroll above the keyboard
  lv_obj_update_layout(kb_pad_target);
  lv_obj_scroll_to_view_recursive(ta, LV_ANIM_ON);
}

void kb_hide() {
  lv_keyboard_set_textarea(kb, NULL);
  lv_obj_add_flag(kb, LV_OBJ_FLAG_HIDDEN);
  if (kb_pad_target) lv_obj_set_style_pad_bottom(kb_pad_target, 16, 0);
  kb_pad_target = NULL;
}

/* The OK key calls the on_ready function given to make_ta() */
static void ta_event_cb(lv_event_t *e) {
  lv_event_code_t code = lv_event_get_code(e);
  lv_obj_t *ta = lv_event_get_target(e);
  /* only on a real tap: LVGL focuses a field as soon as a finger lands on it, also
     when the finger then scrolls the page, but sends CLICKED only when it didn't */
  if (code == LV_EVENT_CLICKED) {
    kb_show(ta);
  } else if (code == LV_EVENT_DEFOCUSED) {
    kb_hide();
  } else if (code == LV_EVENT_READY || code == LV_EVENT_CANCEL) {
    kb_hide();
    lv_obj_clear_state(ta, LV_STATE_FOCUSED);
    if (code == LV_EVENT_READY) {
      void (*on_ready)() = reinterpret_cast<void (*)()>(lv_event_get_user_data(e));
      if (on_ready) on_ready();
    }
  }
}

/* ---------- widget helpers ---------- */
lv_obj_t *make_row(lv_obj_t *parent, lv_flex_align_t main_align) {
  lv_obj_t *r = lv_obj_create(parent);
  lv_obj_remove_style_all(r);
  lv_obj_set_size(r, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(r, main_align, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(r, 10, 0);
  lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);
  return r;
}

lv_obj_t *make_btn(lv_obj_t *parent, const char *txt, lv_event_cb_t cb) {
  lv_obj_t *b = lv_btn_create(parent);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
  lv_obj_t *l = lv_label_create(b);
  lv_label_set_text(l, txt);
  lv_obj_center(l);
  return b;
}

lv_obj_t *make_ta(lv_obj_t *parent, const char *placeholder, void (*on_ready)(), bool hex) {
  lv_obj_t *ta = lv_textarea_create(parent);
  lv_textarea_set_one_line(ta, true);
  lv_textarea_set_placeholder_text(ta, placeholder);
  if (hex) lv_obj_add_flag(ta, LV_OBJ_FLAG_USER_1);
  lv_obj_add_event_cb(ta, ta_event_cb, LV_EVENT_ALL, reinterpret_cast<void *>(on_ready));
  return ta;
}

lv_obj_t *make_heading(lv_obj_t *parent, const char *txt) {
  lv_obj_t *l = lv_label_create(parent);
  lv_label_set_text(l, txt);
  lv_obj_set_style_text_color(l, lv_palette_main(LV_PALETTE_BLUE), 0);
  return l;
}

/* A Settings section: a card with a heading, so the page reads as groups */
/* A Settings card: a heading that folds the card open and shut, and a body for the
   rows. Cards start folded, so a page is a short list of headings; a tap on a
   heading shows that card. Returns the body: callers add their rows to it, and
   whatever they hide themselves stays hidden when the card opens. */
bool sections_start_open = false;  // the screenshot tool opens them all

static void section_toggle_cb(lv_event_t *e) {
  lv_obj_t *head = lv_event_get_current_target(e);
  lv_obj_t *body = (lv_obj_t *)lv_event_get_user_data(e);
  lv_obj_t *arrow = lv_obj_get_child(head, 1);
  bool open = lv_obj_has_flag(body, LV_OBJ_FLAG_HIDDEN);
  if (open) lv_obj_clear_flag(body, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(body, LV_OBJ_FLAG_HIDDEN);
  (lv_label_set_text)(arrow, open ? LV_SYMBOL_UP : LV_SYMBOL_DOWN);
  if (open) lv_obj_scroll_to_view(lv_obj_get_parent(head), LV_ANIM_ON);  // the opened card comes into view
}

lv_obj_t *make_section(lv_obj_t *parent, const char *title) {
  lv_obj_t *card = lv_obj_create(parent);
  lv_obj_set_size(card, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_all(card, 14, 0);
  lv_obj_set_style_pad_row(card, 10, 0);
  lv_obj_set_style_radius(card, 8, 0);
  lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

  /* heading: the title, and an arrow on the right; the whole line is the button */
  lv_obj_t *head = lv_obj_create(card);
  lv_obj_remove_style_all(head);
  lv_obj_set_size(head, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_ext_click_area(head, 14);  // the card's padding counts too
  lv_obj_add_flag(head, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(head, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_t *h = lv_label_create(head);
  lv_label_set_text(h, title);
  lv_obj_set_style_text_color(h, lv_palette_main(LV_PALETTE_BLUE), 0);
  lv_obj_t *arrow = lv_label_create(head);
  (lv_label_set_text)(arrow, sections_start_open ? LV_SYMBOL_UP : LV_SYMBOL_DOWN);
  lv_obj_set_style_text_color(arrow, lv_palette_main(LV_PALETTE_BLUE), 0);

  lv_obj_t *body = lv_obj_create(card);
  lv_obj_remove_style_all(body);
  lv_obj_set_size(body, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(body, 10, 0);
  lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
  if (!sections_start_open) lv_obj_add_flag(body, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_event_cb(head, section_toggle_cb, LV_EVENT_CLICKED, body);
  return body;
}

/* Label on the left, switch on the right */
lv_obj_t *make_switch_row(lv_obj_t *parent, const char *text, bool on, lv_event_cb_t cb) {
  lv_obj_t *row = make_row(parent, LV_FLEX_ALIGN_SPACE_BETWEEN);
  lv_obj_t *l = lv_label_create(row);
  lv_obj_set_flex_grow(l, 1);
  lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  lv_label_set_text(l, text);
  lv_obj_t *sw = lv_switch_create(row);
  if (on) lv_obj_add_state(sw, LV_STATE_CHECKED);
  lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, NULL);
  return sw;
}

lv_obj_t *make_grey_label(lv_obj_t *parent) {
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_color(l, lv_palette_main(LV_PALETTE_GREY), 0);
  lv_label_set_text(l, "");
  return l;
}

lv_obj_t *make_slider(lv_obj_t *parent, int min, int max, int val, lv_event_cb_t cb) {
  lv_obj_t *row = make_row(parent, LV_FLEX_ALIGN_START);
  lv_obj_set_style_pad_hor(row, 14, 0);  // room for the knob at both ends
  lv_obj_set_style_pad_ver(row, 8, 0);
  lv_obj_t *sl = lv_slider_create(row);
  lv_obj_set_flex_grow(sl, 1);
  lv_slider_set_range(sl, min, max);
  lv_slider_set_value(sl, val, LV_ANIM_OFF);
  lv_obj_clear_flag(sl, LV_OBJ_FLAG_SCROLL_CHAIN);  // dragging must not swipe the tabs
  lv_obj_add_event_cb(sl, cb, LV_EVENT_ALL, NULL);
  return sl;
}

/* Segmented Off | On control, in the style of the Victron switch pane.
   The caller gets the button matrix; use set_segment() to show the state. */
static const char *seg_map[3];  // filled in make_segment(), translated

/* The chosen half shows the state at a glance: green for On, grey for Off */
static void segment_draw_cb(lv_event_t *e) {
  lv_obj_draw_part_dsc_t *dsc = lv_event_get_draw_part_dsc(e);
  if (dsc->class_p != &lv_btnmatrix_class || dsc->type != LV_BTNMATRIX_DRAW_PART_BTN || !dsc->rect_dsc) return;
  lv_obj_t *bm = lv_event_get_target(e);
  if (!lv_btnmatrix_has_btn_ctrl(bm, dsc->id, LV_BTNMATRIX_CTRL_CHECKED)) return;
  dsc->rect_dsc->bg_color = dsc->id == 1 ? lv_color_hex(0x2E9E4F) : lv_color_hex(0x4A525C);
  dsc->rect_dsc->border_color = dsc->rect_dsc->bg_color;
}

lv_obj_t *make_segment(lv_obj_t *parent, lv_event_cb_t cb, void *user_data) {
  lv_obj_t *bm = lv_btnmatrix_create(parent);
  seg_map[0] = TR("Off");
  seg_map[1] = TR("On");
  seg_map[2] = "";
  lv_btnmatrix_set_map(bm, seg_map);
  lv_obj_set_size(bm, LV_PCT(100), 52);
  lv_btnmatrix_set_btn_ctrl_all(bm, LV_BTNMATRIX_CTRL_CHECKABLE | LV_BTNMATRIX_CTRL_NO_REPEAT);
  lv_btnmatrix_set_one_checked(bm, true);

  lv_obj_set_style_bg_opa(bm, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(bm, 0, 0);
  lv_obj_set_style_pad_all(bm, 0, 0);
  lv_obj_set_style_pad_column(bm, 0, 0);

  lv_obj_set_style_radius(bm, 8, LV_PART_ITEMS);
  lv_obj_set_style_bg_color(bm, lv_color_hex(0x0E2233), LV_PART_ITEMS);
  lv_obj_set_style_bg_opa(bm, LV_OPA_COVER, LV_PART_ITEMS);
  lv_obj_set_style_border_width(bm, 1, LV_PART_ITEMS);
  lv_obj_set_style_border_color(bm, lv_color_hex(0x2F6FB5), LV_PART_ITEMS);
  lv_obj_set_style_text_color(bm, lv_color_white(), LV_PART_ITEMS);
  lv_obj_set_style_bg_color(bm, lv_color_hex(0x2F6FB5), LV_PART_ITEMS | LV_STATE_CHECKED);

  lv_obj_add_event_cb(bm, cb, LV_EVENT_VALUE_CHANGED, user_data);
  lv_obj_add_event_cb(bm, segment_draw_cb, LV_EVENT_DRAW_PART_BEGIN, NULL);
  return bm;
}

void set_segment(lv_obj_t *seg, bool on) {
  lv_btnmatrix_clear_btn_ctrl(seg, on ? 0 : 1, LV_BTNMATRIX_CTRL_CHECKED);
  lv_btnmatrix_set_btn_ctrl(seg, on ? 1 : 0, LV_BTNMATRIX_CTRL_CHECKED);
}

/* A small graph with no axes, for the background of a tile or card.
   Returns the chart; the series is the first one. */
lv_obj_t *make_sparkline(lv_obj_t *parent, uint32_t color, int w, int h, int points) {
  lv_obj_t *c = lv_chart_create(parent);
  lv_obj_set_size(c, w, h);
  lv_chart_set_type(c, LV_CHART_TYPE_LINE);
  lv_chart_set_point_count(c, points);
  lv_chart_set_div_line_count(c, 0, 0);
  lv_obj_set_style_bg_opa(c, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(c, 0, 0);
  lv_obj_set_style_pad_all(c, 0, 0);
  lv_obj_set_style_size(c, 0, LV_PART_INDICATOR);  // no dots
  lv_obj_set_style_line_width(c, 2, LV_PART_ITEMS);
  lv_obj_clear_flag(c, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE);
  lv_chart_add_series(c, lv_color_hex(color), LV_CHART_AXIS_PRIMARY_Y);
  return c;
}

/* Fills a sparkline from an array, scaling itself; NAN leaves a gap */
void set_sparkline(lv_obj_t *chart, const float *values, int n, float floor_max) {
  lv_chart_series_t *s = lv_chart_get_series_next(chart, NULL);
  if (!s) return;
  float mn = 1e9f, mx = -1e9f;
  for (int i = 0; i < n; i++) {
    if (isnan(values[i])) continue;
    if (values[i] < mn) mn = values[i];
    if (values[i] > mx) mx = values[i];
  }
  if (mn > mx) {  // nothing to show
    for (int i = 0; i < n; i++) lv_chart_set_value_by_id(chart, s, i, LV_CHART_POINT_NONE);
    return;
  }
  if (mx < floor_max) mx = floor_max;  // keep a flat line from filling the whole height
  if (mx - mn < 1) mn = mx - 1;
  lv_chart_set_range(chart, LV_CHART_AXIS_PRIMARY_Y, (int)mn, (int)(mx + 1));
  for (int i = 0; i < n; i++)
    lv_chart_set_value_by_id(chart, s, i, isnan(values[i]) ? LV_CHART_POINT_NONE : (int)values[i]);
}

/* True when this tab is the one on screen and the screen saver isn't showing.
   Timers use it to skip formatting nobody can see, which is most of the work. */
bool tab_visible(lv_obj_t *tab) {
  if (!tabview || !tab) return true;
  if (lv_scr_act() != lv_obj_get_screen(tabview)) return false;  // screen saver or history
  return lv_tabview_get_tab_act(tabview) == lv_obj_get_index(tab);
}

void set_label(lv_obj_t *l, const char *txt) {
  txt = tr(txt);
  if (strcmp(lv_label_get_text(l), txt)) (lv_label_set_text)(l, txt);
}

/* Tabs of switched-off features are hidden: their button is not drawn and is
   squeezed to a sliver, and if you were on such a tab you land on Home. */
void ui_update_tabs() {
  if (!tabview) return;
  lv_obj_t *btns = lv_tabview_get_tab_btns(tabview);
  const struct {
    uint16_t id;
    volatile bool *feature;
  } tabs[] = {
    { 2, &feat_ruuvi },   // Temp
    { 4, &feat_bms },     // Battery
    { 5, NULL },  // Shelly: see below
    { 6, NULL },  // Relays: see below
  };
  const bool wanted[] = { feat_ruuvi, feat_bms, shelly_present(), relays_present() };

  /* nothing to do unless something actually changed */
  static int last_mask = -1;
  int mask = 0;
  for (unsigned i = 0; i < sizeof(wanted) / sizeof(wanted[0]); i++) mask |= wanted[i] << i;
  if (mask == last_mask) return;
  last_mask = mask;

  uint16_t act = lv_tabview_get_tab_act(tabview);
  bool act_hidden = false;
  int idx = -1;
  for (auto &t : tabs) {
    idx++;
    if (wanted[idx]) {
      lv_btnmatrix_clear_btn_ctrl(btns, t.id, LV_BTNMATRIX_CTRL_HIDDEN);
      lv_btnmatrix_clear_btn_ctrl(btns, t.id, LV_BTNMATRIX_CTRL_DISABLED);
      lv_btnmatrix_set_btn_width(btns, t.id, 10);
    } else {
      lv_btnmatrix_set_btn_ctrl(btns, t.id, LV_BTNMATRIX_CTRL_HIDDEN);
      lv_btnmatrix_set_btn_ctrl(btns, t.id, LV_BTNMATRIX_CTRL_DISABLED);
      lv_btnmatrix_set_btn_width(btns, t.id, 1);  // a sliver instead of a full-width gap
      if (act == t.id) act_hidden = true;
    }
  }
  const uint16_t always_on[] = { 0, 1, 3, 7 };  // Start, Power, Weather, Settings
  for (uint16_t id : always_on) lv_btnmatrix_set_btn_width(btns, id, 10);

  if (act_hidden) lv_tabview_set_act(tabview, 0, LV_ANIM_OFF);
}

/* ---------- starting screen ---------- */
static lv_obj_t *splash = NULL;

/* The built-in Montserrat fonts; see lv_conf.h for which are enabled */
const lv_font_t *splash_font(uint8_t size) {
  switch (size) {
    case 20: return ui_font(&lv_font_montserrat_20);
    case 28: return ui_font(&lv_font_montserrat_28);
    case 32: return ui_font(&lv_font_montserrat_32);
    default: return ui_font(&lv_font_montserrat_48);
  }
}

/* Drawn on the top layer, so the rest of the UI is built underneath it */
void splash_show() {
  if (!splash_cfg.seconds) return;  // switched off

  ui_font_apply(lv_layer_top());
  splash = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(splash);
  lv_obj_set_size(splash, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_color(splash, lv_color_hex(0x15171A), 0);
  lv_obj_set_style_bg_opa(splash, LV_OPA_COVER, 0);
  lv_obj_clear_flag(splash, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t *name = lv_label_create(splash);
  lv_label_set_text(name, splash_cfg.text);
  lv_obj_set_style_text_font(name, splash_font(splash_cfg.size), 0);
  lv_obj_set_style_text_color(name, lv_color_make(splash_cfg.r, splash_cfg.g, splash_cfg.b), 0);
  lv_obj_set_style_text_letter_space(name, 6, 0);
  lv_obj_align(name, LV_ALIGN_CENTER, 0, -20);

  lv_obj_t *sub = lv_label_create(splash);
  lv_label_set_text(sub, "starting...");
  lv_obj_set_style_text_color(sub, lv_color_hex(0x9E9E9E), 0);
  lv_obj_align(sub, LV_ALIGN_CENTER, 0, 30);

  lv_timer_handler();  // on screen before the slow parts of setup begin
}

/* Keeps it up for the chosen number of seconds from power-on */
void splash_finish() {
  uint32_t until = splash_cfg.seconds * 1000UL;
  while (millis() < until) {
    lv_timer_handler();
    delay(5);
  }
  if (splash) {
    lv_obj_del(splash);
    splash = NULL;
  }
}

/* ---------- build everything ---------- */
void build_ui() {
  lv_disp_t *disp = lv_disp_get_default();
  lv_theme_t *th = lv_theme_default_init(disp,
                                         lv_palette_main(LV_PALETTE_BLUE),
                                         lv_palette_main(LV_PALETTE_RED),
                                         true,  // dark mode
                                         FONT_UI);
  lv_disp_set_theme(disp, th);
  /* the theme already exists (made when the display was registered) and keeps
     its font, so give the translated font to the screen and layers instead */
  ui_font_apply(lv_scr_act());
  ui_font_apply(lv_layer_top());
  ui_font_apply(lv_layer_sys());

  lv_obj_t *tv = lv_tabview_create(lv_scr_act(), LV_DIR_TOP, 50);
  tabview = tv;
  /* tab ids are used by ui_update_tabs():
     0 Start, 1 Power, 2 Temp, 3 Weather, 4 Battery, 5 Shelly, 6 Relays, 7 Settings */
  tab_home = lv_tabview_add_tab(tv, LV_SYMBOL_HOME);  // start page
  tab_power = lv_tabview_add_tab(tv, "Power");
  tab_temp = lv_tabview_add_tab(tv, "Temp");
  tab_weather = lv_tabview_add_tab(tv, "Weather");
  tab_battery = lv_tabview_add_tab(tv, "Battery");
  tab_shelly = lv_tabview_add_tab(tv, "Shelly");
  tab_relays = lv_tabview_add_tab(tv, "Relays");
  tab_settings = lv_tabview_add_tab(tv, LV_SYMBOL_SETTINGS);  // gear icon
  settings_pad_bottom = lv_obj_get_style_pad_bottom(tab_settings, LV_PART_MAIN);

  build_home_tab();
  build_power_tab();
  build_temp_tab();
  build_weather_tab();
  build_battery_tab();
  build_shelly_tab();
  build_relays_tab();
  build_settings_tab();

  kb = lv_keyboard_create(lv_scr_act());
  lv_obj_set_size(kb, LV_PCT(100), KB_H);
  lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_obj_add_flag(kb, LV_OBJ_FLAG_HIDDEN);
  lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_USER_1, hex_kb_map, hex_kb_ctrl);

  ui_update_tabs();  // hide the tabs of features that are switched off

  build_saver();  // must come after the main screen is complete

  lv_timer_create(clock_timer_cb, 500, NULL);
  lv_timer_create(net_poll_cb, 200, NULL);
  lv_timer_create(ruuvi_timer_cb, 1000, NULL);
  lv_timer_create([](lv_timer_t *t) {
    alarms_check();
    ui_update_tabs();  // a relay board or Shelly device appearing shows its tab
  }, 1000, NULL);
  lv_timer_create(home_timer_cb, 1000, NULL);
  lv_timer_create(power_timer_cb, 1000, NULL);
  lv_timer_create(battery_timer_cb, 1000, NULL);
  lv_timer_create(shelly_timer_cb, 1000, NULL);
  lv_timer_create(saver_timer_cb, 500, NULL);
  lv_timer_create(history_timer_cb, 5000, NULL);
}
