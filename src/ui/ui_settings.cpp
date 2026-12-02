// SETTINGS tab: everything the phone settings page has, on the panel itself, so it can be set up without a
// phone. Changes apply as soon as they're made, through the same path as the phone page's Save.
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "core/servers.h"
#include "ui_int.h"

namespace ui {

using namespace st;

static lv_obj_t *setScreen, *setList;
static PanelConfig cfg;
static int32_t keepScroll = 0;
static bool rebuildQueued = false;

static const lv_font_t *F12 = &mt_font_12, *F14 = &mt_font_14, *F16 = &mt_font_16, *F18 = &mt_font_18;

static void settingsRebuild();

// Apply after the current event has finished: a theme change rebuilds the whole UI, this screen included.
static void commit() {
  keepScroll = setList ? lv_obj_get_scroll_y(setList) : 0;
  if (rebuildQueued) return;
  rebuildQueued = true;
  lv_async_call([](void *) {
    rebuildQueued = false;
    P->setPanelConfig(cfg);
    if (curScreen == S_SETTINGS) settingsRebuild();
  }, nullptr);
}

// ---------------------------------------------------------------- building blocks
static lv_obj_t *section(const char *title) {
  lv_obj_t *h = mkLabel(setList, F14, C_ACC, title);
  lv_obj_set_style_pad_top(h, 10, 0);
  lv_obj_t *card = mkBox(setList, C_PANEL);
  lv_obj_set_width(card, lv_pct(100));
  lv_obj_set_height(card, LV_SIZE_CONTENT);
  lv_obj_set_style_radius(card, 12, 0);
  lv_obj_set_style_border_width(card, 1, 0);
  lv_obj_set_style_border_color(card, lv_color_hex(C_LINE), 0);
  lv_obj_set_style_pad_hor(card, 14, 0);
  lv_obj_set_style_pad_ver(card, 6, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  return card;
}

// One line of a card: what it is (and a note under it) on the left, the control on the right.
static lv_obj_t *row(lv_obj_t *card, const char *label, const char *note = nullptr) {
  lv_obj_t *r = mkBox(card, C_PANEL, LV_OPA_TRANSP);
  lv_obj_set_width(r, lv_pct(100));
  lv_obj_set_height(r, LV_SIZE_CONTENT);
  lv_obj_set_style_pad_ver(r, 8, 0);
  lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(r, 12, 0);
  lv_obj_t *left = mkBox(r, C_PANEL, LV_OPA_TRANSP);
  lv_obj_set_height(left, LV_SIZE_CONTENT);
  lv_obj_set_flex_grow(left, 1);
  lv_obj_set_flex_flow(left, LV_FLEX_FLOW_COLUMN);
  lv_obj_t *l = mkLabel(left, F16, C_TEXT, label);
  lv_obj_set_width(l, lv_pct(100));
  lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  if (note) {
    lv_obj_t *n = mkLabel(left, F12, C_DIM, note);
    lv_obj_set_width(n, lv_pct(100));
    lv_label_set_long_mode(n, LV_LABEL_LONG_WRAP);
  }
  return r;
}

static void note(lv_obj_t *card, const char *text) {
  lv_obj_t *n = mkLabel(card, F12, C_DIM, text);
  lv_obj_set_width(n, lv_pct(100));
  lv_label_set_long_mode(n, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_pad_ver(n, 6, 0);
}

// on/off
static void switchRow(lv_obj_t *card, const char *label, bool *field, const char *noteText = nullptr) {
  lv_obj_t *r = row(card, label, noteText);
  lv_obj_t *sw = lv_switch_create(r);
  lv_obj_set_size(sw, 64, 34);
  lv_obj_set_style_bg_color(sw, lv_color_hex(C_BTN), LV_PART_MAIN);
  lv_obj_set_style_bg_color(sw, lv_color_hex(C_ACC), (lv_style_selector_t)LV_PART_INDICATOR | LV_STATE_CHECKED);
  if (*field) lv_obj_add_state(sw, LV_STATE_CHECKED);
  lv_obj_add_event_cb(sw, [](lv_event_t *e) {
    bool *f = (bool *)lv_event_get_user_data(e);
    *f = lv_obj_has_state((lv_obj_t *)lv_event_get_target(e), LV_STATE_CHECKED);
    commit();
  }, LV_EVENT_VALUE_CHANGED, field);
}

// one of a few choices, as a row of buttons
struct Choice {
  const char *value, *title;
};
struct ChoiceCtx {
  std::string *field;
  std::vector<Choice> opts;
};
static std::vector<ChoiceCtx *> choiceCtxs;  // freed on rebuild
static void choiceRow(lv_obj_t *card, const char *label, std::string *field, std::vector<Choice> opts, const char *noteText = nullptr) {
  lv_obj_t *r = row(card, label, noteText);
  auto *ctx = new ChoiceCtx{field, std::move(opts)};
  choiceCtxs.push_back(ctx);
  lv_obj_t *box = mkBox(r, C_PANEL, LV_OPA_TRANSP);
  lv_obj_set_size(box, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(box, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(box, 6, 0);
  for (size_t i = 0; i < ctx->opts.size(); i++) {
    bool on = *field == ctx->opts[i].value;
    lv_obj_t *b = mkBtn(box, ctx->opts[i].title, [](lv_event_t *e) {
      auto *c = (ChoiceCtx *)lv_event_get_user_data(e);
      lv_obj_t *btn = (lv_obj_t *)lv_event_get_current_target(e);
      *c->field = c->opts[lv_obj_get_index(btn)].value;
      commit();
    }, ctx, on ? C_ACC : C_BTN, on ? T.onAcc : C_TEXT, F14);
    lv_obj_set_height(b, 42);
  }
}

// a number with - and + (steps grow on bigger values)
struct NumCtx {
  int *field;
  int mn, mx, step;
};
static std::vector<NumCtx *> numCtxs;
static void numRow(lv_obj_t *card, const char *label, int *field, int mn, int mx, int step, const char *unit, const char *noteText = nullptr) {
  lv_obj_t *r = row(card, label, noteText);
  auto *ctx = new NumCtx{field, mn, mx, step};
  numCtxs.push_back(ctx);
  lv_obj_t *box = mkBox(r, C_PANEL, LV_OPA_TRANSP);
  lv_obj_set_size(box, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(box, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(box, 6, 0);
  lv_obj_t *minus = mkBtn(box, LV_SYMBOL_MINUS, [](lv_event_t *e) {
    auto *c = (NumCtx *)lv_event_get_user_data(e);
    *c->field = std::max(c->mn, *c->field - c->step);
    commit();
  }, ctx, C_BTN, C_TEXT, F16);
  lv_obj_set_size(minus, 52, 42);
  char b[48];
  snprintf(b, sizeof b, "%d%s%s", *field, unit[0] ? " " : "", unit);
  lv_obj_t *val = mkLabel(box, F16, C_TEXT, b);
  lv_obj_set_width(val, 110);
  lv_obj_set_style_text_align(val, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_t *plus = mkBtn(box, LV_SYMBOL_PLUS, [](lv_event_t *e) {
    auto *c = (NumCtx *)lv_event_get_user_data(e);
    *c->field = std::min(c->mx, *c->field + c->step);
    commit();
  }, ctx, C_BTN, C_TEXT, F16);
  lv_obj_set_size(plus, 52, 42);
}

// text, typed on the full-screen keyboard
struct TextCtx {
  std::string *field;
  std::string title, hint, fallback;
  int maxLen;
};
static std::vector<TextCtx *> textCtxs;
static void textRow(lv_obj_t *card, const char *label, std::string *field, const char *hint, int maxLen, const char *fallback = "") {
  lv_obj_t *r = row(card, label);
  auto *ctx = new TextCtx{field, label, hint, fallback, maxLen};
  textCtxs.push_back(ctx);
  std::string shown = field->empty() ? "(not set)" : *field;
  if (shown.size() > 34) shown = shown.substr(0, 32) + "...";
  lv_obj_t *b = mkBtn(r, (shown + "  " LV_SYMBOL_EDIT).c_str(), [](lv_event_t *e) {
    auto *c = (TextCtx *)lv_event_get_user_data(e);
    askText(c->title, c->hint, *c->field, c->maxLen, "Save", [c](const std::string &t) {
      *c->field = t.empty() ? c->fallback : t;
      commit();
      return true;
    });
  }, ctx, C_BTN, field->empty() ? C_DIM : C_TEXT, F14);
  lv_obj_set_height(b, 42);
  lv_obj_set_style_max_width(b, 380, 0);
  oneLine(lv_obj_get_child(b, 0));
}

static void freeCtxs() {
  for (auto *c : choiceCtxs) delete c;
  for (auto *c : numCtxs) delete c;
  for (auto *c : textCtxs) delete c;
  choiceCtxs.clear();
  numCtxs.clear();
  textCtxs.clear();
}

// ---------------------------------------------------------------- the page
static std::string dataSource;

static std::string shownKey;  // what the page was last built from: rebuilt only when this changes

static std::string pageKey(const PanelConfig &c) {
  const Settings &s = c.s;
  std::string k;
  for (const std::string *v : {&s.server, &s.area, &s.watchRepeater, &s.theme, &s.mapStyle, &s.myNodesText, &s.mentionNames,
                               &s.keywords, &s.radioName, &s.dimMode, &s.powerSave, &c.tz, &c.cartoKey})
    k += *v + '\x1f';
  for (int v : {s.radiusMi, s.quietMin, s.silentHours, s.radioPin, s.idleMin, c.brightness, (int)s.demo, (int)s.showControl,
                (int)s.alertMyNodes, (int)s.mentionMyNodes, (int)s.alertNewNodes, (int)s.alertSound, (int)s.chatsToSd,
                (int)s.phoneMode, (int)s.useCoreScope, (int)s.radioOn, (int)s.keepRoom, (int)s.roomChat, (int)s.roomRepeaters,
                (int)s.roomRooms})
    k += std::to_string(v) + ',';
  return k + (P->powerSaver() ? "ps" : "") + P->netInfo();
}

static void settingsRebuild() {
  if (!setList) return;
  cfg = P->panelConfig();
  shownKey = pageKey(cfg);
  freeCtxs();
  lv_obj_clean(setList);
  Settings &s = cfg.s;
  bool builtIn = P->builtInRadio();
  dataSource = !s.useCoreScope ? "radio" : s.radioOn ? "both" : "corescope";

  lv_obj_t *c = section("DATA SOURCE");
  choiceRow(c, "Show live data from", &dataSource,
            {{"both", builtIn ? "CoreScope + built-in radio" : "CoreScope + my radio"}, {"corescope", "CoreScope only"}, {"radio", "Radio only"}},
            "Radio only never contacts CoreScope. The map shows your radio's contacts and what it hears; FEED and CHATTER are hidden.");
  {
    // the data source choice writes into s.useCoreScope / s.radioOn when committed
    lv_obj_t *r = lv_obj_get_child(c, -1);
    lv_obj_t *box = lv_obj_get_child(r, -1);
    for (uint32_t i = 0; i < lv_obj_get_child_count(box); i++)
      lv_obj_add_event_cb(lv_obj_get_child(box, (int32_t)i), [](lv_event_t *) {
        cfg.s.useCoreScope = dataSource != "radio";
        cfg.s.radioOn = dataSource != "corescope";
      }, LV_EVENT_CLICKED, nullptr);
  }

  c = section("WHERE TO WATCH");
  {  // the analyzer: a list of the known ones, or type your own (the same list as the phone page)
    std::string cur = s.server;
    while (!cur.empty() && cur.back() == '/') cur.pop_back();
    int n = (int)(sizeof KNOWN_SERVERS / sizeof KNOWN_SERVERS[0]), sel = n;
    std::string opts;
    for (int i = 0; i < n; i++) {
      opts += KNOWN_SERVERS[i].name;
      opts += "\n";
      if (cur == KNOWN_SERVERS[i].url) sel = i;
    }
    opts += "Not listed: type its address";
    lv_obj_t *r = row(c, "Analyzer (CoreScope)",
                      sel == n ? ("Your own: " + s.server).c_str()
                               : "Your region's CoreScope. Not listed? Pick the last line and type its address.");
    lv_obj_t *dd = lv_dropdown_create(r);
    lv_dropdown_set_options(dd, opts.c_str());
    lv_dropdown_set_selected(dd, sel);
    lv_obj_set_width(dd, 440);
    lv_obj_set_style_text_font(dd, F14, 0);
    lv_obj_set_style_bg_color(dd, lv_color_hex(C_BTN), 0);
    lv_obj_set_style_text_color(dd, lv_color_hex(C_TEXT), 0);
    lv_obj_set_style_border_color(dd, lv_color_hex(C_LINE), 0);
    lv_obj_t *list = lv_dropdown_get_list(dd);
    lv_obj_set_style_text_font(list, F16, 0);
    lv_obj_set_style_bg_color(list, lv_color_hex(C_PANEL), 0);
    lv_obj_set_style_text_color(list, lv_color_hex(C_TEXT), 0);
    lv_obj_set_style_bg_color(list, lv_color_hex(C_ACC), (lv_style_selector_t)LV_PART_SELECTED | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(list, lv_color_hex(T.onAcc), (lv_style_selector_t)LV_PART_SELECTED | LV_STATE_CHECKED);
    lv_obj_add_event_cb(dd, [](lv_event_t *e) {
      uint32_t i = lv_dropdown_get_selected((lv_obj_t *)lv_event_get_target(e));
      if (i < sizeof KNOWN_SERVERS / sizeof KNOWN_SERVERS[0]) {
        cfg.s.server = KNOWN_SERVERS[i].url;
        commit();
        return;
      }
      askText("Analyzer address", "Your region's CoreScope, like https://analyzer.example.org. Ask your local mesh group.",
              cfg.s.server.rfind("http", 0) == 0 ? cfg.s.server : "https://", 120, "Save", [](const std::string &t) {
                if (t.size() < 10 || t.rfind("http", 0) != 0) return false;  // needs http:// or https://
                cfg.s.server = t;
                commit();
                return true;
              });
    }, LV_EVENT_VALUE_CHANGED, nullptr);
  }
  textRow(c, "Area", &s.area, "City, zip code, or \"lat, lon\". Example: Seattle, WA  or  47.61, -122.33", 60, Settings().area.c_str());
  numRow(c, "Radius", &s.radiusMi, 5, 300, 5, "mi");
  textRow(c, "Watch one repeater", &s.watchRepeater, "Repeater name. When set, only traffic through that repeater is shown. Leave empty for all.", 40);
  switchRow(c, "Demo mode", &s.demo, "Fake traffic, no network needed.");

  c = section("MAP + THEME");
  choiceRow(c, "Theme", &s.theme, {{"auto", "Auto"}, {"dark", "Dark"}, {"day", "Day"}}, "Auto: day mode from sunrise to sunset.");
  choiceRow(c, "Night map", &s.mapStyle, {{"dark", "Dark"}, {"light", "Light (dimmed)"}, {"none", "Grid only"}});
  textRow(c, "CARTO API key", &cfg.cartoKey, "Optional. Leave empty to use OpenStreetMap tiles, darkened on the panel.", 80);
  switchRow(c, "Show CONTROL packets", &s.showControl, "ACKs and other housekeeping.");

  c = section("MY NODES + ALERTS");
  textRow(c, "My Nodes", &s.myNodesText, "Names or key prefixes, comma separated. You can also tap a node on the map.", 200);
  switchRow(c, "Alert when My Nodes come back or go silent", &s.alertMyNodes);
  numRow(c, "Back on the air after quiet for", &s.quietMin, 5, 1440, 5, "min");
  numRow(c, "Gone silent after", &s.silentHours, 1, 72, 1, "h");
  textRow(c, "Watch @mentions of", &s.mentionNames, "Comma separated names. A pop-up shows when someone @'s them.", 120);
  switchRow(c, "Also watch @mentions of My Nodes", &s.mentionMyNodes);
  textRow(c, "Keyword alerts", &s.keywords, "Comma separated words to watch for in channel messages.", 120);
  switchRow(c, "Alert on new nodes inside the radius", &s.alertNewNodes);
  switchRow(c, "Beep on alerts", &s.alertSound);

  c = section("YOUR RADIO");
  if (builtIn) {
    note(c, "This panel has its own MeshCore radio: the SX1262 module in the wireless module slot, with the switches on the "
            "back set to WM (0 1). Frequency, power, name and channels are on the MESH tab, under MY RADIO.");
  } else {
    textRow(c, "Radio name", &s.radioName, "Part of your radio's Bluetooth name, e.g. MeshCore-Desk. Empty = the nearest MeshCore radio.", 40);
    numRow(c, "Bluetooth PIN", &s.radioPin, 0, 999999, 1, "");
    {  // a PIN is typed, not stepped
      lv_obj_t *r = lv_obj_get_child(c, -1);
      lv_obj_clean(lv_obj_get_child(r, -1));
      lv_obj_t *box = lv_obj_get_child(r, -1);
      char b[24];
      snprintf(b, sizeof b, "%06d  " LV_SYMBOL_EDIT, s.radioPin);
      lv_obj_t *pb = mkBtn(box, b, [](lv_event_t *) {
        char cur[12];
        snprintf(cur, sizeof cur, "%06d", cfg.s.radioPin);
        askText("Radio Bluetooth PIN", "The 6-digit PIN your radio shows, or the one set in the MeshCore app. Default is 123456.", cur, 6, "Save",
                [](const std::string &t) {
                  if (t.size() != 6 || t.find_first_not_of("0123456789") != std::string::npos) return false;
                  cfg.s.radioPin = atoi(t.c_str());
                  commit();
                  return true;
                });
      }, nullptr, C_BTN, C_TEXT, F14);
      lv_obj_set_height(pb, 42);
    }
    switchRow(c, "Keep my chats on the SD card", &s.chatsToSd, "They come back after a restart.");
    switchRow(c, "Leave messages for my phone", &s.phoneMode,
              "Received messages stay waiting on the radio, so the MeshCore phone app still gets them. Direct messages then only reach the phone.");
    lv_obj_t *r = row(c, "Paired with a different radio?");
    lv_obj_t *fb = mkBtn(r, "Forget radio", [](lv_event_t *) { P->radioForget(); }, nullptr, C_BTN, C_TEXT, F14);
    lv_obj_set_height(fb, 42);
  }
  switchRow(c, "Keep room for new contacts", &s.keepRoom,
            "When the radio's contact list is full, remove the 5 heard from in the longest time, so new ones can still be "
            "added. Favourites and My Nodes are never removed.");
  if (s.keepRoom) {
    switchRow(c, "   ...people (chat nodes)", &s.roomChat);
    switchRow(c, "   ...repeaters", &s.roomRepeaters);
    switchRow(c, "   ...room servers", &s.roomRooms);
  }

  c = section("DISPLAY");
  numRow(c, "Brightness", &cfg.brightness, 10, 100, 10, "%");
  numRow(c, "Back to the map when untouched for", &s.idleMin, 0, 240, 5, "min", "0 = never.");
  choiceRow(c, "Dim when untouched", &s.dimMode, {{"auto", "At night"}, {"always", "Always"}, {"off", "Never"}});
  choiceRow(c, "Power saver", &s.powerSave, {{"auto", "Auto"}, {"on", "On"}, {"off", "Off"}},
            P->powerSaver() ? "On now: dimmer screen, lower Wi-Fi and radio power. For batteries and weak power supplies. Auto turns it "
                              "on for a few starts after a power dip."
                            : "For batteries and weak power supplies: dimmer screen, lower Wi-Fi and radio power, so the panel doesn't "
                              "flicker or restart. Auto turns it on for a few starts after a power dip.");
  {
    static const Choice zones[] = {{"PST8PDT,M3.2.0,M11.1.0", "US Pacific"},     {"MST7MDT,M3.2.0,M11.1.0", "US Mountain"},
                                   {"MST7", "US Arizona"},                       {"CST6CDT,M3.2.0,M11.1.0", "US Central"},
                                   {"EST5EDT,M3.2.0,M11.1.0", "US Eastern"},     {"AKST9AKDT,M3.2.0,M11.1.0", "Alaska"},
                                   {"HST10", "Hawaii"},                          {"GMT0BST,M3.5.0/1,M10.5.0", "UK"},
                                   {"CET-1CEST,M3.5.0,M10.5.0/3", "Central Europe"}, {"AEST-10AEDT,M10.1.0,M4.1.0/3", "Australia East"},
                                   {"UTC0", "UTC"}};
    lv_obj_t *r = row(c, "Time zone");
    lv_obj_t *dd = lv_dropdown_create(r);
    std::string opts;
    int sel = 0, n = (int)(sizeof zones / sizeof zones[0]);
    for (int i = 0; i < n; i++) {
      if (i) opts += "\n";
      opts += zones[i].title;
      if (cfg.tz == zones[i].value) sel = i;
    }
    lv_dropdown_set_options(dd, opts.c_str());
    lv_dropdown_set_selected(dd, sel);
    lv_obj_set_width(dd, 220);
    lv_obj_set_style_text_font(dd, F16, 0);
    lv_obj_set_style_bg_color(dd, lv_color_hex(C_BTN), 0);
    lv_obj_set_style_text_color(dd, lv_color_hex(C_TEXT), 0);
    lv_obj_set_style_border_color(dd, lv_color_hex(C_LINE), 0);
    lv_obj_t *list = lv_dropdown_get_list(dd);
    lv_obj_set_style_text_font(list, F16, 0);
    lv_obj_set_style_bg_color(list, lv_color_hex(C_PANEL), 0);
    lv_obj_set_style_text_color(list, lv_color_hex(C_TEXT), 0);
    lv_obj_set_style_bg_color(list, lv_color_hex(C_ACC), (lv_style_selector_t)LV_PART_SELECTED | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(list, lv_color_hex(T.onAcc), (lv_style_selector_t)LV_PART_SELECTED | LV_STATE_CHECKED);
    lv_obj_add_event_cb(dd, [](lv_event_t *e) {
      static const char *vals[] = {"PST8PDT,M3.2.0,M11.1.0", "MST7MDT,M3.2.0,M11.1.0", "MST7", "CST6CDT,M3.2.0,M11.1.0",
                                   "EST5EDT,M3.2.0,M11.1.0", "AKST9AKDT,M3.2.0,M11.1.0", "HST10", "GMT0BST,M3.5.0/1,M10.5.0",
                                   "CET-1CEST,M3.5.0,M10.5.0/3", "AEST-10AEDT,M10.1.0,M4.1.0/3", "UTC0"};
      uint32_t i = lv_dropdown_get_selected((lv_obj_t *)lv_event_get_target(e));
      if (i < sizeof vals / sizeof vals[0]) cfg.tz = vals[i];
      commit();
    }, LV_EVENT_VALUE_CHANGED, nullptr);
  }

  c = section("WI-FI");
  note(c, P->netInfo().c_str());
  {
    lv_obj_t *r = row(c, "Join a different network", "Pick it from the list and type its password here on the panel.");
    lv_obj_t *b = mkBtn(r, LV_SYMBOL_WIFI "  Change", [](lv_event_t *) { showWifiSetup(); }, nullptr, C_BTN, C_TEXT, F14);
    lv_obj_set_height(b, 42);
    r = row(c, "Forget Wi-Fi", "Restarts the panel into setup, with the MESHtop-Setup hotspot.");
    b = mkBtn(r, "Forget", [](lv_event_t *) {
      askConfirm("Forget Wi-Fi?", "The panel forgets this network and restarts into Wi-Fi setup.", "Forget and restart", [] { P->wifiForget(); });
    }, nullptr, C_BTN, 0xFF7A59, F14);
    lv_obj_set_height(b, 42);
  }

  lv_obj_t *foot = mkLabel(setList, F12, C_DIM2, ("MESHtop " + P->version() + ". The same settings are on the phone page: STATUS > Settings QR code.").c_str());
  lv_obj_set_width(foot, lv_pct(100));
  lv_label_set_long_mode(foot, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_pad_ver(foot, 12, 0);

  lv_obj_update_layout(setList);
  lv_obj_scroll_to_y(setList, keepScroll, LV_ANIM_OFF);
}

void settingsBuild(lv_obj_t *s) {
  setScreen = s;
  lv_obj_t *h = mkLabel(s, F18, C_TEXT, "SETTINGS");
  lv_obj_set_pos(h, 14, 10);
  lv_obj_t *sub = mkLabel(s, F12, C_DIM, "Changes apply right away.");
  lv_obj_set_pos(sub, 130, 15);
  setList = mkBox(s, C_BG);
  lv_obj_set_pos(setList, 0, 40);
  lv_obj_set_size(setList, SCR_W, MAIN_H - 40);
  lv_obj_add_flag(setList, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(setList, LV_DIR_VER);
  lv_obj_set_flex_flow(setList, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_hor(setList, 14, 0);
  lv_obj_set_style_pad_bottom(setList, 20, 0);
  lv_obj_set_style_pad_row(setList, 6, 0);
}

void settingsShow() {
  if (!setList) return;
  if (lv_obj_get_child_count(setList) == 0) keepScroll = 0;
  // opening the tab again with nothing changed: keep the page as it is (rebuilding it took several times longer
  // than drawing any other tab)
  else if (pageKey(P->panelConfig()) == shownKey) return;
  else keepScroll = lv_obj_get_scroll_y(setList);
  settingsRebuild();
}

void settingsScrollForTest(int y) {
  if (!setList) return;
  lv_obj_update_layout(setList);
  lv_obj_scroll_to_y(setList, y, LV_ANIM_OFF);
}

void settingsReset() {  // the UI is being rebuilt (theme change): the old objects are gone
  shownKey.clear();
  setList = nullptr;
  setScreen = nullptr;
  freeCtxs();
}

}  // namespace ui
