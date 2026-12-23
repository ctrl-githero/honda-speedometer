#include <pebble.h>

// Honda Speedometer v0.15.4
// emery (Time 2): native 200x228. gabbro (Round 2): native 260x260
//   circular re-layout (divider4 background, steps calibration, date top).
//   Speedometer source selectable in settings:
//   heart rate 40-200 bpm (emery default) or daily steps 0-15000
//   (gabbro default, no HR sensor).

#ifdef PBL_PLATFORM_GABBRO
#define OX 48
#define OY 36
#define SC 82
#else
#define OX 0
#define OY 0
#define SC 100
#endif
#define TX(v) (OX + ((v) * SC) / 100)
#define TY(v) (OY + ((v) * SC) / 100)
#define TS(v) (((v) * SC) / 100 > 0 ? ((v) * SC) / 100 : 1)

static Window *s_window;
static Layer *s_canvas;
static GBitmap *s_bg;
static GBitmap *s_bg_notify;  // obstructed (peek) background, Jay定版 2026-12-21

// Regional redraw (Jay 2026-12-21): the face is split into horizontal
// bands matching the compositor's row-band flush. A change marks only
// the bands it touches; canvas_update restores the background patch +
// theme for those bands and redraws only their elements, so the
// framebuffer dirty rect (single bounding box, flushed by row band)
// shrinks to the changed rows. Safety rules: settings/obstructed/
// focus/stop paths mark FULL; a redraw the system initiates with no
// bands marked (popup return, window appear) falls back to FULL;
// elements spanning bands (fuel needle) mark every band they touch.
enum { BAND_TOP = 1, BAND_GAUGE = 2, BAND_LOW = 4, BAND_LOGO = 8,
       BAND_FULL = 15 };
static int s_dirty_bands = BAND_FULL;
static GBitmap *s_bg_band[4];
#ifdef PBL_PLATFORM_GABBRO
static const GRect BAND_RECTS[4] = {{{0,0},{260,70}},{{0,70},{260,90}},
                                    {{0,160},{260,37}},{{0,197},{260,63}}};
#else
static const GRect BAND_RECTS[4] = {{{0,0},{200,52}},{{0,52},{200,86}},
                                    {{0,138},{200,44}},{{0,182},{200,46}}};
#endif
static void mark_dirty_bands(int bands) {
  // GAUGE and LOW are inseparable: fuel needle and clock span the
  // boundary, and stroke/text edge blending is not idempotent --
  // overdrawing them into a band that was not restored darkens edge
  // pixels (gabbro fuel ghost, caught in emulator diff 2026-12-21).
  if (bands & (BAND_GAUGE | BAND_LOW)) bands |= BAND_GAUGE | BAND_LOW;
  s_dirty_bands |= bands;
  if (s_canvas) layer_mark_dirty(s_canvas);
}
static int s_hr = 72;
static bool s_hr_ever = false;  // true once any real HR reading exists (persisted last value counts)
static time_t s_hr_last_time = 0;
static int s_steps = 0;
static int s_battery = 100;
static bool s_obstructed = false;
static int s_unob_h = 228;  // unobstructed height; emery quick view = 169
// Obstructed layout offsets (Jay定版 2026-12-21, mockup region4 /
// border4fix): emery first region compressed (divider y41-43, lamps/
// tiles -4), speedo+pointer+readout+BT -10, fuel -11, time -11
// (y127-161), 3px frame line at unob_h-3 (y166-168 at 169).
// Gabbro: original layout unchanged, 4px closing line at unob_h-4
// (y197-200 at assumed 201; Round has no Quick View yet).
// Set at the top of canvas_update; 0 when not obstructed.
static int s_dy_top = 0, s_dy_gauge = 0, s_dy_fuel = 0, s_dy_time = 0;

// Settings (persisted)
static int s_cfg_blink = 1;    // blink enabled
static int s_cfg_delay = 3;    // seconds before blinking
static int s_cfg_count = 8;    // flashes
static int s_cfg_pattern = 0;  // 0 both together, 1 alternate L/R
static int s_cfg_src = 0;      // 0 popup return, 1 plugin notifications
static int s_theme_ind = 0;    // indicator area background style
static int s_theme_frame = 0;  // frame line color
static int s_theme_gauge = 0;  // gauge area background style
static int s_theme_stripe = 0; // HONDA stripe color
static int s_theme_honda = 0;  // HONDA area background style
static int s_theme_clock = 0;  // LCD clock color
static char s_logo_text[25] = "";  // custom logo text; empty = HONDA logo image
static int s_hour_fmt = 0;  // 0 system, 1 12h, 2 24h
static int s_cfg_bt = 1;    // bluetooth icon on/off
static int s_cfg_jitter = 1;  // pointer jitter when backlight turns on (default on)
static int s_cfg_startup_anim = 1;  // startup self-test sweep (default on)
static int s_cfg_anim_wake = 0;     // sub-option: also sweep on every backlight-on (default off)
static int s_top_mode = 0;  // TOP GEAR slot: 0 original, 1 temperature+weather, 2 date+weekday
static int s_weather_temp_x10 = 9999;  // plugin value x10 in plugin unit, 9999 = no data yet
static int s_weather_unit = 0;  // 0 = C, 1 = F; follows the weather plugin unit automatically
static int s_weather_cond = 0;  // plugin interface: 0 unknown,1 sun,2 cloudy,3 overcast,4 rain,5 snow,6 fog,7 storm,8 wind
static int s_steps_right_mode = 0;  // legacy: steps right tile 0 %, 1 k (migration)
// Tile modes (v0.15.0, Jay 2026-12-21): left and right share one set.
// 0 original lamp (static), 1 gear indicator N (static), 2 weather,
// 3 HR zone, 4 steps %, 5 steps k. Right -1 = follow speed source.
static int s_left_mode = 2;
static int s_right_mode = -1;
static int s_step_goal = 10000;     // daily step goal for % / progress bar
static int s_max_hr = 190;          // max HR for Z1-Z5 zone thresholds (% of max)
#ifdef PBL_PLATFORM_GABBRO
static int s_speed_src = 1;    // 0 heart rate, 1 steps (gabbro default steps)
#else
static int s_speed_src = 0;    // 0 heart rate, 1 steps (emery default HR)
#endif
static int resolved_right_mode(void) {
  if (s_right_mode >= 0) return s_right_mode;
  return (s_speed_src == 0) ? 3 : (s_steps_right_mode ? 5 : 4);
}

enum {
  PERSIST_BLINK = 1, PERSIST_DELAY, PERSIST_COUNT, PERSIST_PATTERN, PERSIST_SRC,
  PERSIST_T_IND, PERSIST_T_FRAME, PERSIST_T_GAUGE, PERSIST_T_STRIPE, PERSIST_T_HONDA, PERSIST_T_CLOCK, PERSIST_SPEED_SRC, PERSIST_LOGO_TEXT, PERSIST_HOUR_FMT, PERSIST_BT, PERSIST_JITTER, PERSIST_STARTUP_ANIM, PERSIST_ANIM_WAKE, PERSIST_TOP_MODE, PERSIST_WEATHER_TEMP, PERSIST_WEATHER_COND, PERSIST_WEATHER_UNIT, PERSIST_STEPS_RIGHT_MODE, PERSIST_STEP_GOAL, PERSIST_MAX_HR, PERSIST_LEFT_MODE, PERSIST_RIGHT_MODE, PERSIST_LAST_HR, PERSIST_LEFT_MODE2, PERSIST_RIGHT_MODE2
};

static void load_settings(void) {
  if (persist_exists(PERSIST_BLINK)) s_cfg_blink = persist_read_int(PERSIST_BLINK);
  if (persist_exists(PERSIST_DELAY)) s_cfg_delay = persist_read_int(PERSIST_DELAY);
  if (persist_exists(PERSIST_COUNT)) s_cfg_count = persist_read_int(PERSIST_COUNT);
  if (persist_exists(PERSIST_PATTERN)) s_cfg_pattern = persist_read_int(PERSIST_PATTERN);
  if (persist_exists(PERSIST_SRC)) s_cfg_src = persist_read_int(PERSIST_SRC);
  if (persist_exists(PERSIST_T_IND)) s_theme_ind = persist_read_int(PERSIST_T_IND);
  if (persist_exists(PERSIST_T_FRAME)) s_theme_frame = persist_read_int(PERSIST_T_FRAME);
  if (persist_exists(PERSIST_T_GAUGE)) s_theme_gauge = persist_read_int(PERSIST_T_GAUGE);
  if (persist_exists(PERSIST_T_STRIPE)) s_theme_stripe = persist_read_int(PERSIST_T_STRIPE);
  if (persist_exists(PERSIST_T_HONDA)) s_theme_honda = persist_read_int(PERSIST_T_HONDA);
  if (persist_exists(PERSIST_T_CLOCK)) s_theme_clock = persist_read_int(PERSIST_T_CLOCK);
  if (persist_exists(PERSIST_SPEED_SRC)) s_speed_src = persist_read_int(PERSIST_SPEED_SRC) ? 1 : 0;
  if (persist_exists(PERSIST_LOGO_TEXT)) persist_read_string(PERSIST_LOGO_TEXT, s_logo_text, sizeof(s_logo_text));
  if (persist_exists(PERSIST_HOUR_FMT)) s_hour_fmt = persist_read_int(PERSIST_HOUR_FMT);
  if (persist_exists(PERSIST_BT)) s_cfg_bt = persist_read_int(PERSIST_BT) ? 1 : 0;
  if (persist_exists(PERSIST_JITTER)) s_cfg_jitter = persist_read_int(PERSIST_JITTER) ? 1 : 0;
  if (persist_exists(PERSIST_STARTUP_ANIM)) s_cfg_startup_anim = persist_read_int(PERSIST_STARTUP_ANIM) ? 1 : 0;
  if (persist_exists(PERSIST_ANIM_WAKE)) s_cfg_anim_wake = persist_read_int(PERSIST_ANIM_WAKE) ? 1 : 0;
  if (persist_exists(PERSIST_TOP_MODE)) { s_top_mode = persist_read_int(PERSIST_TOP_MODE); if (s_top_mode < 0 || s_top_mode > 2) s_top_mode = 0; }
  if (persist_exists(PERSIST_WEATHER_TEMP)) s_weather_temp_x10 = persist_read_int(PERSIST_WEATHER_TEMP);
  if (persist_exists(PERSIST_WEATHER_COND)) s_weather_cond = persist_read_int(PERSIST_WEATHER_COND);
  if (persist_exists(PERSIST_WEATHER_UNIT)) s_weather_unit = persist_read_int(PERSIST_WEATHER_UNIT) ? 1 : 0;
  if (persist_exists(PERSIST_STEPS_RIGHT_MODE)) s_steps_right_mode = persist_read_int(PERSIST_STEPS_RIGHT_MODE) ? 1 : 0;
  if (persist_exists(PERSIST_STEP_GOAL)) { s_step_goal = persist_read_int(PERSIST_STEP_GOAL); if (s_step_goal < 1000) s_step_goal = 1000; if (s_step_goal > 30000) s_step_goal = 30000; }
  if (persist_exists(PERSIST_MAX_HR)) { s_max_hr = persist_read_int(PERSIST_MAX_HR); if (s_max_hr < 150) s_max_hr = 150; if (s_max_hr > 220) s_max_hr = 220; }
  // Tile migration: new keys hold the 0..5 set; old keys map across
  // (left 0->0 lamp, 1->2 weather; right 0->3 zone, 1->4 %, 2->5 k).
  if (persist_exists(PERSIST_LEFT_MODE2)) { s_left_mode = persist_read_int(PERSIST_LEFT_MODE2); if (s_left_mode < 0 || s_left_mode > 5) s_left_mode = 2; }
  else if (persist_exists(PERSIST_LEFT_MODE)) s_left_mode = persist_read_int(PERSIST_LEFT_MODE) ? 2 : 0;
  if (persist_exists(PERSIST_RIGHT_MODE2)) { s_right_mode = persist_read_int(PERSIST_RIGHT_MODE2); if (s_right_mode < -1 || s_right_mode > 5) s_right_mode = -1; }
  else if (persist_exists(PERSIST_RIGHT_MODE)) { int old = persist_read_int(PERSIST_RIGHT_MODE); s_right_mode = (old < 0 || old > 2) ? -1 : old + 3; }
  if (persist_exists(PERSIST_LAST_HR)) { int last = persist_read_int(PERSIST_LAST_HR); if (last > 0) { s_hr = last; s_hr_ever = true; } }
}
static void persist_write_int_if_changed(int key, int val) {
  if (!persist_exists(key) || persist_read_int(key) != val) persist_write_int(key, val);
}
static void save_settings(void) {
  // Power/flash: only write keys whose value actually changed. Weather
  // updates arrive often and previously rewrote all 27 keys each time.
  persist_write_int_if_changed(PERSIST_BLINK, s_cfg_blink);
  persist_write_int_if_changed(PERSIST_DELAY, s_cfg_delay);
  persist_write_int_if_changed(PERSIST_COUNT, s_cfg_count);
  persist_write_int_if_changed(PERSIST_PATTERN, s_cfg_pattern);
  persist_write_int_if_changed(PERSIST_SRC, s_cfg_src);
  persist_write_int_if_changed(PERSIST_T_IND, s_theme_ind);
  persist_write_int_if_changed(PERSIST_T_FRAME, s_theme_frame);
  persist_write_int_if_changed(PERSIST_T_GAUGE, s_theme_gauge);
  persist_write_int_if_changed(PERSIST_T_STRIPE, s_theme_stripe);
  persist_write_int_if_changed(PERSIST_T_HONDA, s_theme_honda);
  persist_write_int_if_changed(PERSIST_T_CLOCK, s_theme_clock);
  persist_write_int_if_changed(PERSIST_SPEED_SRC, s_speed_src);
  char old_logo[25] = "";
  if (persist_exists(PERSIST_LOGO_TEXT)) persist_read_string(PERSIST_LOGO_TEXT, old_logo, sizeof(old_logo));
  if (strcmp(old_logo, s_logo_text) != 0) persist_write_string(PERSIST_LOGO_TEXT, s_logo_text);
  persist_write_int_if_changed(PERSIST_HOUR_FMT, s_hour_fmt);
  persist_write_int_if_changed(PERSIST_BT, s_cfg_bt);
  persist_write_int_if_changed(PERSIST_JITTER, s_cfg_jitter);
  persist_write_int_if_changed(PERSIST_STARTUP_ANIM, s_cfg_startup_anim);
  persist_write_int_if_changed(PERSIST_ANIM_WAKE, s_cfg_anim_wake);
  persist_write_int_if_changed(PERSIST_TOP_MODE, s_top_mode);
  persist_write_int_if_changed(PERSIST_WEATHER_TEMP, s_weather_temp_x10);
  persist_write_int_if_changed(PERSIST_WEATHER_COND, s_weather_cond);
  persist_write_int_if_changed(PERSIST_WEATHER_UNIT, s_weather_unit);
  persist_write_int_if_changed(PERSIST_STEPS_RIGHT_MODE, s_steps_right_mode);
  persist_write_int_if_changed(PERSIST_STEP_GOAL, s_step_goal);
  persist_write_int_if_changed(PERSIST_MAX_HR, s_max_hr);
  persist_write_int_if_changed(PERSIST_LEFT_MODE2, s_left_mode);
  persist_write_int_if_changed(PERSIST_RIGHT_MODE2, s_right_mode);
  // Legacy keys kept in sync so a downgrade keeps a sane tile choice.
  persist_write_int_if_changed(PERSIST_LEFT_MODE, s_left_mode == 2 ? 1 : 0);
  int rm = resolved_right_mode();
  persist_write_int_if_changed(PERSIST_RIGHT_MODE, rm >= 3 ? rm - 3 : 0);
}

// ---- Theme palettes: every value is a Pebble 64-color channel (0/85/170/255) ----
typedef struct { uint8_t r, g, b; } RGB;
// background styles: {base, noise/accent}
static const RGB IND_STYLES[5][2] = {
  {{0,0,0},{0,0,85}},       // original black / navy noise
  {{0,0,85},{0,85,170}},    // midnight blue
  {{85,85,85},{0,0,0}},     // carbon grey
  {{0,85,0},{0,170,85}},    // racing green
  {{85,0,0},{170,0,0}},     // burgundy
};
static const RGB GAUGE_STYLES[5][2] = {
  {{0,0,0},{0,85,0}},       // original black / green noise
  {{0,0,85},{0,85,170}},    // midnight blue
  {{85,85,85},{0,0,0}},     // carbon grey
  {{85,0,0},{170,0,0}},     // burgundy
  {{0,85,85},{0,170,170}},  // teal
};
static const RGB FRAME_COLORS[5] = {
  {255,170,0},   // gold (original)
  {170,170,170}, // silver
  {255,0,0},     // red
  {0,255,255},   // cyan
  {255,255,255}, // white
};
static const RGB STRIPE_COLORS[5] = {
  {255,170,0},  // gold (original)
  {255,0,0},    // red
  {0,85,255},   // blue
  {0,170,85},   // green
  {0,0,0},      // black
};
static const RGB HONDA_BG[5] = {
  {255,255,255}, // white (original)
  {170,170,170}, // light grey
  {255,255,170}, // pale yellow
  {170,255,255}, // pale cyan
  {255,170,170}, // pale pink
};
static const RGB CLOCK_COLORS[5] = {  // lit segments only, no ghost/unlit segments
  {85,255,85},   // LCD green (original)
  {0,255,255},   // cyan
  {255,170,0},   // amber
  {255,255,255}, // white
  {255,85,85},   // red
};
static int clamp_idx(int v) { return v < 0 ? 0 : (v > 4 ? 4 : v); }
static uint8_t fb_byte(RGB c) {
  return (uint8_t)(0xC0 | ((c.r / 85) << 4) | ((c.g / 85) << 2) | (c.b / 85));
}

// Recolor background regions in the framebuffer right after drawing the
// background bitmap, before pointers/time are drawn on top.
// Source colors in background.png: frame/stripe gold (255,170,0),
// indicator bg black + (0,0,85) noise, gauge bg black + (0,85,0) noise,
// HONDA bg white. The white highlight line inside the stripe and its black
// shadow are never touched (highlight = white pixel next to stripe gold).
static void apply_theme(GContext *ctx, int bands) {
  if (s_theme_ind == 0 && s_theme_frame == 0 && s_theme_gauge == 0 &&
      s_theme_stripe == 0 && s_theme_honda == 0) return;
  GBitmap *fb = graphics_capture_frame_buffer(ctx);
  if (!fb) return;
  GBitmapFormat fmt = gbitmap_get_format(fb);
  if (fmt != GBitmapFormat8Bit && fmt != GBitmapFormat8BitCircular) {
    graphics_release_frame_buffer(ctx, fb);
    return;
  }
  GRect bounds = gbitmap_get_bounds(fb);
  const uint8_t GOLD = fb_byte((RGB){255,170,0});
  const uint8_t BLACK = fb_byte((RGB){0,0,0});
  const uint8_t NAVY = fb_byte((RGB){0,0,85});
  const uint8_t DGREEN = fb_byte((RGB){0,85,0});
  const uint8_t WHITE = fb_byte((RGB){255,255,255});
  uint8_t ind_base = fb_byte(IND_STYLES[clamp_idx(s_theme_ind)][0]);
  uint8_t ind_acc  = fb_byte(IND_STYLES[clamp_idx(s_theme_ind)][1]);
  uint8_t gau_base = fb_byte(GAUGE_STYLES[clamp_idx(s_theme_gauge)][0]);
  uint8_t gau_acc  = fb_byte(GAUGE_STYLES[clamp_idx(s_theme_gauge)][1]);
  uint8_t frame_c  = fb_byte(FRAME_COLORS[clamp_idx(s_theme_frame)]);
  uint8_t stripe_c = fb_byte(STRIPE_COLORS[clamp_idx(s_theme_stripe)]);
  uint8_t honda_c  = fb_byte(HONDA_BG[clamp_idx(s_theme_honda)]);
#ifdef PBL_PLATFORM_GABBRO
  // Native 260x260: indicator y<66 (deep-blue base), gauge 70..192,
  // HONDA y>196, gold dividers y66-69 / y193-196, gold ring r124.5-128.5.
  for (int y = 0; y < bounds.size.h; y++) {
    // Regional: only freshly restored band rows may be recolored;
    // re-running the source-color match on themed rows could corrupt.
    bool in_band = false;
    for (int b = 0; b < 4; b++)
      if ((bands & (1 << b)) && y >= BAND_RECTS[b].origin.y &&
          y < BAND_RECTS[b].origin.y + BAND_RECTS[b].size.h) in_band = true;
    if (!in_band) continue;
    GBitmapDataRowInfo info = gbitmap_get_data_row_info(fb, y);
    uint8_t *row = info.data;
    for (int x = info.min_x; x <= info.max_x; x++) {
      int ddx = x - 130, ddy = y - 130;
      int dist2 = ddx * ddx + ddy * ddy;
      uint8_t px = row[x];
      // Obstructed bg: y193-196 restored to gauge bg, closing line is
      // drawn dynamically; gauge range extends to y200, HONDA below.
      int gauge_end = s_obstructed ? 200 : 192;
      int honda_top = s_obstructed ? 200 : 196;
      bool is_divider = (y >= 66 && y <= 69) ||
                        (!s_obstructed && y >= 193 && y <= 196);
      if (px == GOLD) {
        if (is_divider || dist2 > 124 * 124) row[x] = frame_c;
        else if (y > honda_top) row[x] = stripe_c;
      } else if (y < 66 && dist2 < 124 * 124) {
        if (px == NAVY) row[x] = ind_base;
        else if (px == BLACK) row[x] = ind_acc;
      } else if (y >= 70 && y <= gauge_end && dist2 < 124 * 124) {
        if (px == BLACK) row[x] = gau_base;
        else if (px == DGREEN) row[x] = gau_acc;
      } else if (y > honda_top && px == WHITE) {
        bool near_stripe =
          (x > info.min_x && (row[x-1] == GOLD || row[x-1] == stripe_c)) ||
          (x < info.max_x && (row[x+1] == GOLD || row[x+1] == stripe_c));
        if (!near_stripe) row[x] = honda_c;
      }
    }
  }
  graphics_release_frame_buffer(ctx, fb);
  return;
#endif
  for (int y = 0; y < bounds.size.h; y++) {
    bool in_band = false;
    for (int b = 0; b < 4; b++)
      if ((bands & (1 << b)) && y >= BAND_RECTS[b].origin.y &&
          y < BAND_RECTS[b].origin.y + BAND_RECTS[b].size.h) in_band = true;
    if (!in_band) continue;
    int dy = (y - OY) * 100 / SC;
    if (dy < 0 || dy >= 228) continue;
    GBitmapDataRowInfo info = gbitmap_get_data_row_info(fb, y);
    uint8_t *row = info.data;
    for (int x = info.min_x; x <= info.max_x; x++) {
      int dx = (x - OX) * 100 / SC;
      if (dx < 0 || dx >= 200) continue;
      uint8_t px = row[x];
      // Obstructed bg (region4): divider y41-43, indicator y3-40,
      // gauge y44-165, no HONDA area (peek covers it).
      int div_y = s_obstructed ? 41 : 49;
      int ind_end = s_obstructed ? 40 : 48;
      int gau_start = s_obstructed ? 44 : 52;
      int gau_end = s_obstructed ? 165 : 178;
      bool is_frame = (dy < 3 || dy > 224 || dx < 3 || dx > 196 ||
                       (dy >= div_y && dy <= div_y + 2) ||
                       (!s_obstructed && dy >= 179 && dy <= 181));
      if (px == GOLD) {
        if (is_frame) row[x] = frame_c;
        else if (!s_obstructed && dy > 181) row[x] = stripe_c;
      } else if (dy >= 3 && dy <= ind_end && dx >= 3 && dx <= 196) {
        if (px == BLACK) row[x] = ind_base;
        else if (px == NAVY) row[x] = ind_acc;
      } else if (dy >= gau_start && dy <= gau_end && dx >= 3 && dx <= 196) {
        if (px == BLACK) row[x] = gau_base;
        else if (px == DGREEN) row[x] = gau_acc;
      } else if (dy > 181 && dy <= 224 && px == WHITE) {
        bool near_stripe =
          (x > info.min_x && (row[x-1] == GOLD || row[x-1] == stripe_c)) ||
          (x < info.max_x && (row[x+1] == GOLD || row[x+1] == stripe_c));
        if (!near_stripe) row[x] = honda_c;
      }
    }
  }
  graphics_release_frame_buffer(ctx, fb);
}


// Exact turn-signal lamp masks for the v10 indicator redraw
// (Jay-approved 2026-12-20, redraw_indicators.py): gold lamp + grey
// outline row spans {y, x_start, x_end}. Blink off-phase paints ONLY
// these spans with the indicator-area base colour, then restores the
// background speckle dots inside the lamp shape (same deterministic
// speckle positions/density the redraw script lays under the lamps),
// so the off shape keeps the background texture, never flat colour.
#ifdef PBL_PLATFORM_GABBRO
// Round 2 wedge lamps 26x22, x37-62 / x197-222, y39-60, 1px chamfer,
// moved 2px toward centre axis (v8); gold arc frame untouched.
static const int16_t LAMP_L[][3] = {{39,55,61},{40,53,62},{41,52,62},{42,51,62},{43,50,62},{44,49,62},{45,48,62},{46,47,62},{47,45,62},{48,44,62},{49,43,62},{50,42,62},{51,41,62},{52,40,62},{53,39,62},{54,38,62},{55,37,62},{56,37,62},{57,37,62},{58,37,62},{59,37,62},{60,38,61}};
static const int16_t LAMP_R[][3] = {{39,198,204},{40,197,206},{41,197,207},{42,197,208},{43,197,209},{44,197,210},{45,197,211},{46,197,212},{47,197,214},{48,197,215},{49,197,216},{50,197,217},{51,197,218},{52,197,219},{53,197,220},{54,197,221},{55,197,222},{56,197,222},{57,197,222},{58,197,222},{59,197,222},{60,198,221}};
static const int16_t LAMP_L_SPECKLE[][2] = {{56,41},{53,47},{52,50},{62,51},{54,52},{56,56},{38,60}};
static const int16_t LAMP_R_SPECKLE[][2] = {{198,39},{207,42},{202,45},{210,45},{211,57},{202,58}};
#else
// Time 2 quadrilateral lamps 26x22, x10-35 / x164-189, y15-36:
// top edge drop 2px (inner high, outer low), outer slant upright
// (~20 deg from vertical), 1px chamfer at all four corners.
static const int16_t LAMP_L[][3] = {{15,30,34},{16,22,35},{17,18,35},{18,16,35},{19,16,35},{20,16,35},{21,15,35},{22,15,35},{23,15,35},{24,14,35},{25,14,35},{26,14,35},{27,13,35},{28,13,35},{29,12,35},{30,12,35},{31,12,35},{32,11,35},{33,11,35},{34,11,35},{35,10,35},{36,11,34}};
static const int16_t LAMP_R[][3] = {{15,165,169},{16,164,177},{17,164,181},{18,164,183},{19,164,183},{20,164,183},{21,164,184},{22,164,184},{23,164,184},{24,164,185},{25,164,185},{26,164,185},{27,164,186},{28,164,186},{29,164,187},{30,164,187},{31,164,187},{32,164,188},{33,164,188},{34,164,188},{35,164,189},{36,165,188}};
static const int16_t LAMP_L_SPECKLE[][2] = {{26,19},{34,21},{17,22},{32,22},{31,23},{15,24},{31,24},{16,26},{34,26},{19,28},{27,30},{24,31},{31,33},{12,34},{29,36}};
static const int16_t LAMP_R_SPECKLE[][2] = {{175,17},{167,18},{180,19},{165,22},{166,22},{175,22},{164,23},{167,24},{176,24},{182,24},{183,24},{178,26},{170,31},{179,31},{187,32},{187,33},{186,35},{173,36}};
#endif
static void draw_lamp_off(GContext *ctx, const int16_t spans[][3], int n,
                          const int16_t speckles[][2], int n_speckles) {
  RGB base = IND_STYLES[clamp_idx(s_theme_ind)][0];
  RGB acc = IND_STYLES[clamp_idx(s_theme_ind)][1];
#ifdef PBL_PLATFORM_GABBRO
  if (s_theme_ind == 0) { base = (RGB){0,0,85}; acc = (RGB){0,0,0}; }
#endif
  graphics_context_set_fill_color(ctx, GColorFromRGB(base.r, base.g, base.b));
  for (int i = 0; i < n; i++) {
    int y = spans[i][0], x0 = spans[i][1], x1 = spans[i][2];
#ifdef PBL_PLATFORM_GABBRO
    int px0 = x0, px1 = x1 + 1;
    int py0 = y, py1 = y + 1;
#else
    int px0 = TX(x0), px1 = TX(x1 + 1);
    int py0 = TY(y + s_dy_top), py1 = TY(y + s_dy_top + 1);
#endif
    graphics_fill_rect(ctx, GRect(px0, py0, px1 - px0 > 0 ? px1 - px0 : 1,
                                  py1 - py0 > 0 ? py1 - py0 : 1), 0, GCornerNone);
  }
  graphics_context_set_fill_color(ctx, GColorFromRGB(acc.r, acc.g, acc.b));
  for (int i = 0; i < n_speckles; i++) {
#ifdef PBL_PLATFORM_GABBRO
    graphics_fill_rect(ctx, GRect(speckles[i][0], speckles[i][1], 1, 1), 0, GCornerNone);
#else
    graphics_fill_rect(ctx, GRect(TX(speckles[i][0]), TY(speckles[i][1] + s_dy_top), 1, 1), 0, GCornerNone);
#endif
  }
}

// ---- Blink state machine ----
static AppTimer *s_blink_timer = NULL;
static int s_blink_remaining = 0;  // off-phases left
static bool s_blink_off_phase = false;
static int s_blink_side = 0;       // alternate pattern: 0 left, 1 right

static void blink_cb(void *data);
static void start_blink(void) {
  if (!s_cfg_blink || s_blink_remaining > 0 || s_blink_timer) return;
  s_blink_remaining = s_cfg_count > 0 ? s_cfg_count : 1;
  if (s_cfg_pattern == 1) s_blink_remaining *= 2;  // count per side
  s_blink_side = 0;
  s_blink_off_phase = false;  // lamps stay lit during the delay
  int delay_ms = s_cfg_delay * 1000;
  s_blink_timer = app_timer_register(delay_ms > 0 ? delay_ms : 1, blink_cb, NULL);
}
static void blink_cb(void *data) {
  s_blink_timer = NULL;
  if (!s_blink_off_phase) {
    // enter off phase
    s_blink_off_phase = true;
    mark_dirty_bands(BAND_TOP);
    s_blink_timer = app_timer_register(300, blink_cb, NULL);
  } else {
    // back on; one off-phase consumed
    s_blink_off_phase = false;
    s_blink_remaining--;
    if (s_cfg_pattern == 1) s_blink_side ^= 1;
    mark_dirty_bands(BAND_TOP);
    if (s_blink_remaining > 0) {
      s_blink_timer = app_timer_register(300, blink_cb, NULL);
    }
  }
}

// ---- Pointer jitter on backlight-on (wrist raise / button) ----
// Jay 2026-12-20: tremble 1-2 degrees for 5 seconds when backlight turns on.
// Offset unit = 0.1 bpm (steps mode: 1 unit = 10 steps). Peak +/-2.5 bpm
// is ~1.1-2.0 degrees of needle travel on both dials (measured from the
// calibration tip angles). 125ms/frame x 40 frames = 5s, then settle at 0.
// Backlight off stops plain jitter immediately. Exception: jitter handed
// over after a wake-triggered self-test runs the full 5s (keepalive below),
// otherwise the sweep would consume the backlight window and hide it.
static AppTimer *s_jitter_timer = NULL;
static bool s_anim_active = false;  // startup sweep running (defined below)
static bool s_anim_settling = false;  // sweep in final 0 -> value phase
static bool s_anim_from_wake = false;  // sweep triggered by backlight-on
static bool s_jitter_keepalive = false;  // wake-sweep jitter: ignore backlight-off
static void anim_start(bool from_wake);
static int s_jitter_offset = 0;  // in 0.1 bpm units
static int s_jitter_frame = 0;
static const int JITTER_SEQ[] = {18, 25, 18, 0, -18, -25, -18, 0};
#define JITTER_SEQ_LEN 8
#define JITTER_FRAMES 40
#define JITTER_FRAME_MS 125
static void jitter_stop(void) {
  s_jitter_keepalive = false;
  if (s_jitter_timer) { app_timer_cancel(s_jitter_timer); s_jitter_timer = NULL; }
  if (s_jitter_offset != 0) { s_jitter_offset = 0; mark_dirty_bands(BAND_GAUGE); }
}
static void jitter_cb(void *data) {
  s_jitter_timer = NULL;
  s_jitter_frame++;
  if (s_jitter_frame >= JITTER_FRAMES) { s_jitter_offset = 0; s_jitter_keepalive = false; mark_dirty_bands(BAND_GAUGE); return; }
  s_jitter_offset = JITTER_SEQ[s_jitter_frame % JITTER_SEQ_LEN];
  mark_dirty_bands(BAND_GAUGE);
  s_jitter_timer = app_timer_register(JITTER_FRAME_MS, jitter_cb, NULL);
}
static void jitter_start_ex(bool keepalive) {
  if (!s_cfg_jitter || s_obstructed || s_jitter_timer || s_anim_active) return;
  s_jitter_keepalive = keepalive;
  s_jitter_frame = 0;
  s_jitter_offset = JITTER_SEQ[0];
  mark_dirty_bands(BAND_GAUGE);
  s_jitter_timer = app_timer_register(JITTER_FRAME_MS, jitter_cb, NULL);
}
static void backlight_handler(bool on) {
  // Wake-sweep jitter (keepalive) runs its full 5s even after the
  // backlight auto-off: with the old 2.57s sweep and default 3s timeout,
  // killing jitter here left only ~0.4s / 4 frames, all on the positive
  // side -- no visible tremble (Jay 2026-12-20, v0.13.2). The sweep is
  // now ~2.04s, but the exception stays so the post-self-test tremble
  // always completes. The transflective screen stays readable unlit.
  if (!on) { if (!s_jitter_keepalive) jitter_stop(); return; }
  // Wake during a sweep (e.g. startup sweep still running): queue the
  // normal tremble for when the sweep lands (see anim_cb end).
  if (s_anim_active) { s_anim_from_wake = true; return; }
  // Sub-option (Jay 2026-12-20): run the self-test sweep on every
  // backlight-on instead of only at watchface start. The settle phase
  // trembles, and when the sweep lands the normal 5s jitter takes
  // over for the rest of this wake (Jay 2026-12-20: v0.13.1 returned
  // here and never started the jitter timer, so no tremble was seen).
  if (s_cfg_startup_anim && s_cfg_anim_wake && !s_obstructed) {
    anim_start(true);
    return;
  }
  jitter_start_ex(false);
}


// ---- Startup self-test sweep (Jay 2026-12-20) ----
// On watchface start (and when the setting is switched off->on, as a
// preview): needle sweeps 0 -> 100% -> 0 -> actual value, ~2.04s total,
// smoothstep easing, brief holds at full scale and at zero. The numeric
// readout on the right follows the needle (steps rounded to nearest 100,
// HR mapped over its 40-200 gauge range), then settles on the exact
// reading. Works in BPM and steps modes on emery and gabbro: the sweep
// is a normalised gauge fraction (permille), each dial maps it through
// its own calibration. Plain jitter is suppressed while the sweep
// runs; the settle phase trembles and a wake-triggered sweep hands
// over to the normal 5s jitter when it lands.
static AppTimer *s_anim_timer = NULL;
static int s_anim_permille = 0;   // current gauge fraction 0..1000
static int s_anim_elapsed_ms = 0;
#define ANIM_FRAME_MS 40
#define ANIM_UP_MS 720
#define ANIM_HOLD_FULL_MS 120
#define ANIM_DOWN_MS 560
#define ANIM_HOLD_ZERO_MS 80
#define ANIM_SETTLE_MS 560
#define ANIM_TOTAL_MS (ANIM_UP_MS + ANIM_HOLD_FULL_MS + ANIM_DOWN_MS + \
                       ANIM_HOLD_ZERO_MS + ANIM_SETTLE_MS)
static int anim_ease(int t_permille) {  // smoothstep 3t^2-2t^3, integer
  if (t_permille <= 0) return 0;
  if (t_permille >= 1000) return 1000;
  return (t_permille * t_permille / 1000) * (3000 - 2 * t_permille) / 1000;
}
static int anim_target_permille(void) {
  if (s_speed_src == 1) {
    int v = s_steps < 0 ? 0 : (s_steps > 15000 ? 15000 : s_steps);
    return v * 1000 / 15000;
  }
  int hr = s_hr < 40 ? 40 : (s_hr > 200 ? 200 : s_hr);
  return (hr - 40) * 1000 / 160;
}
static void anim_stop(void) {
  if (s_anim_timer) { app_timer_cancel(s_anim_timer); s_anim_timer = NULL; }
  if (s_anim_active) { s_anim_active = false; s_anim_settling = false; s_anim_from_wake = false; s_jitter_offset = 0; mark_dirty_bands(BAND_FULL); }
}
static void anim_cb(void *data) {
  s_anim_timer = NULL;
  int prev_permille = s_anim_permille;
  s_anim_elapsed_ms += ANIM_FRAME_MS;
  int t = s_anim_elapsed_ms;
  if (t >= ANIM_TOTAL_MS) {  // settle exactly on the real reading
    s_anim_active = false;
    s_anim_settling = false;
    s_anim_from_wake = false;
    s_jitter_offset = 0;
    mark_dirty_bands(BAND_TOP | BAND_GAUGE);
    // Jay 2026-12-20 sequence, unconditional: self-test first, then
    // immediately the 5s jitter (jitter toggle permitting) -- for
    // EVERY sweep (startup, wake, settings preview). The old gate
    // (only wake-triggered sweeps handed over) meant a startup sweep
    // landed and went still, which is what Jay kept seeing.
    // keepalive: backlight auto-off during/after the sweep must not
    // kill the tremble; plain backlight jitter still stops at once.
    jitter_start_ex(true);
    // Refresh the backlight auto-off timer once so the tremble is lit.
    // Only when already on, so no off->on transition can re-enter
    // backlight_handler and restart the wake sweep.
    if (s_cfg_jitter && light_is_on()) light_enable_interaction();
    return;
  }
  if (t < ANIM_UP_MS) {
    s_anim_permille = anim_ease(t * 1000 / ANIM_UP_MS);
  } else if (t < ANIM_UP_MS + ANIM_HOLD_FULL_MS) {
    s_anim_permille = 1000;
  } else if (t < ANIM_UP_MS + ANIM_HOLD_FULL_MS + ANIM_DOWN_MS) {
    int dt = t - ANIM_UP_MS - ANIM_HOLD_FULL_MS;
    s_anim_permille = 1000 - anim_ease(dt * 1000 / ANIM_DOWN_MS);
  } else if (t < ANIM_UP_MS + ANIM_HOLD_FULL_MS + ANIM_DOWN_MS + ANIM_HOLD_ZERO_MS) {
    s_anim_permille = 0;
  } else {
    int dt = t - ANIM_UP_MS - ANIM_HOLD_FULL_MS - ANIM_DOWN_MS - ANIM_HOLD_ZERO_MS;
    s_anim_permille = anim_target_permille() * anim_ease(dt * 1000 / ANIM_SETTLE_MS) / 1000;
    // No tremble overlay during settle: jitter is a separate phase
    // that starts the moment the sweep lands (see anim end above).
    s_jitter_offset = 0;
  }
  // Power: hold phases keep the same permille; skip the full redraw.
  if (s_anim_permille != prev_permille) mark_dirty_bands(BAND_TOP | BAND_GAUGE);
  s_anim_timer = app_timer_register(ANIM_FRAME_MS, anim_cb, NULL);
}
static void anim_start(bool from_wake) {
  if (!s_cfg_startup_anim || s_obstructed || !s_canvas) return;
  if (s_anim_timer) { app_timer_cancel(s_anim_timer); s_anim_timer = NULL; }
  jitter_stop();
  s_anim_from_wake = from_wake;
  s_anim_active = true;
  s_anim_settling = false;
  s_anim_permille = 0;
  s_anim_elapsed_ms = 0;
  mark_dirty_bands(BAND_TOP | BAND_GAUGE);
  s_anim_timer = app_timer_register(ANIM_FRAME_MS, anim_cb, NULL);
}
// Display values: during the sweep both needle and numeric readout show
// the animated value; otherwise the real reading (needle adds jitter,
// numeric stays exact).
static int display_steps_num(void) {
  if (s_anim_active) return ((s_anim_permille * 15) + 50) / 100 * 100;
  return s_steps;
}
static int display_hr_num(void) {
  if (s_anim_active) return 40 + s_anim_permille * 160 / 1000;
  return s_hr;
}

// Bluetooth icon: exact pixel spans of Jay's final 16x21 image
// (blue ellipse + white rune, unaltered). {y,x_start,x_end,white?}
static const int8_t BT_SPANS[][4] = {{0,6,9,0},{1,4,11,0},{2,3,6,0},{2,7,8,1},{2,9,12,0},{3,2,6,0},{3,7,9,1},{3,10,13,0},{4,2,6,0},{4,7,10,1},{4,11,13,0},{5,1,3,0},{5,4,4,1},{5,5,6,0},{5,7,11,1},{5,12,14,0},{6,1,2,0},{6,3,5,1},{6,6,6,0},{6,7,8,1},{6,9,9,0},{6,10,12,1},{6,13,14,0},{7,0,3,0},{7,4,8,1},{7,9,10,0},{7,11,13,1},{7,14,15,0},{8,0,4,0},{8,5,12,1},{8,13,15,0},{9,0,5,0},{9,6,10,1},{9,11,15,0},{10,0,6,0},{10,7,8,1},{10,9,15,0},{11,0,5,0},{11,6,10,1},{11,11,15,0},{12,0,4,0},{12,5,12,1},{12,13,15,0},{13,0,3,0},{13,4,8,1},{13,9,10,0},{13,11,13,1},{13,14,15,0},{14,1,2,0},{14,3,5,1},{14,6,6,0},{14,7,8,1},{14,9,9,0},{14,10,12,1},{14,13,14,0},{15,1,3,0},{15,4,4,1},{15,5,6,0},{15,7,11,1},{15,12,14,0},{16,2,6,0},{16,7,10,1},{16,11,13,0},{17,2,6,0},{17,7,9,1},{17,10,13,0},{18,3,6,0},{18,7,8,1},{18,9,12,0},{19,4,11,0},{20,6,9,0}};
static bool s_bt_connected = true;
static void draw_bt(GContext *ctx) {
  // Do not rely only on the connection callback: on current PebbleOS the
  // disconnect event may not reach the watchface (reproduced in emulator
  // with emu-bt-connection --connected no, icon stayed blue). Peek the
  // live state on every redraw so the next minute tick / focus / health
  // redraw always shows the real state.
  // Power: peek at most every 2s (animation frames redraw far more
  // often); the connection callback still updates state immediately.
  static time_t last_peek = 0;
  time_t now_s = time(NULL);
  if (now_s - last_peek >= 2) {
    last_peek = now_s;
    s_bt_connected = connection_service_peek_pebble_app_connection();
  }
#ifdef PBL_PLATFORM_GABBRO
  // Icon is baked into gabbro background at (226,84); cover it first so
  // off/disconnected states are real, then redraw exact spans if enabled.
  RGB gb = GAUGE_STYLES[clamp_idx(s_theme_gauge)][0];
  graphics_context_set_fill_color(ctx, GColorFromRGB(gb.r, gb.g, gb.b));
  graphics_fill_rect(ctx, GRect(226, 84, 16, 21), 0, GCornerNone);
#endif
  if (!s_cfg_bt) return;
  for (unsigned i = 0; i < sizeof(BT_SPANS)/sizeof(BT_SPANS[0]); i++) {
    int y = BT_SPANS[i][0], x0 = BT_SPANS[i][1], x1 = BT_SPANS[i][2];
    if (BT_SPANS[i][3]) graphics_context_set_fill_color(ctx, s_bt_connected ? GColorWhite : GColorLightGray);
    else graphics_context_set_fill_color(ctx, s_bt_connected ? GColorFromRGB(0,85,170) : GColorDarkGray);
#ifdef PBL_PLATFORM_GABBRO
    int px0 = 226 + x0, px1 = 226 + x1 + 1;
    int py0 = 84 + y, py1 = 84 + y + 1;
#else
    int px0 = TX(177 + x0), px1 = TX(177 + x1 + 1);
    int py0 = TY(56 + s_dy_gauge + y), py1 = TY(56 + s_dy_gauge + y + 1);
#endif
    graphics_fill_rect(ctx, GRect(px0, py0, px1-px0 > 0 ? px1-px0 : 1, py1-py0 > 0 ? py1-py0 : 1), 0, GCornerNone);
  }
}
static void bt_handler(bool connected) {
  if (connected == s_bt_connected) return;
  s_bt_connected = connected;
  mark_dirty_bands(BAND_GAUGE);
}
// PebbleKit events only trigger a redraw; draw_bt peeks the Pebble-app
// connection, so an iOS companion event can never overwrite BT state.
static void bt_kit_handler(bool connected) {
  (void)connected;
  bool live = connection_service_peek_pebble_app_connection();
  if (live != s_bt_connected) { s_bt_connected = live; mark_dirty_bands(BAND_GAUGE); }
}


// Shorten needle far end by 7px along its direction (Jay 2026-12-20:
// tip must not cover scale label numerals). Calibration direction kept.
static void shorten_tip(int cx, int cy, int *tx, int *ty) {
  int dx = *tx - cx, dy = *ty - cy;
  int len2 = dx*dx + dy*dy, len = 0;
  while ((len+1)*(len+1) <= len2) len++;
  if (len > 14) { *tx = cx + dx * (len - 7) / len; *ty = cy + dy * (len - 7) / len; }
}
static void draw_pointer(GContext *ctx, int hr_x10) {
  if (hr_x10 < 400) hr_x10 = 400;
  if (hr_x10 > 2000) hr_x10 = 2000;
  static const int pts[5][3] = {{400,0,106},{800,20,80},{1200,60,70},{1600,100,70},{2000,145,70}};
  int hr = hr_x10;
  int tx = 0, ty = 106;
  for (int i = 0; i < 4; i++) {
    if (hr >= pts[i][0] && hr <= pts[i+1][0]) {
      int span = pts[i+1][0] - pts[i][0];
      tx = pts[i][1] + (pts[i+1][1] - pts[i][1]) * (hr - pts[i][0]) / span;
      ty = pts[i][2] + (pts[i+1][2] - pts[i][2]) * (hr - pts[i][0]) / span;
      break;
    }
  }
  ty += s_dy_gauge;
  int cx = 75, cy = 150 + s_dy_gauge;
  shorten_tip(cx, cy, &tx, &ty);
  int x0 = cx + (tx - cx) / 2, y0 = cy + (ty - cy) / 2;  // rear half transparent
  graphics_context_set_stroke_color(ctx, GColorRed);
  graphics_context_set_stroke_width(ctx, TS(4));
  graphics_draw_line(ctx, GPoint(TX(x0), TY(y0)), GPoint(TX(tx), TY(ty)));
}

// Time 2 steps pointer calibration (Jay 2026-12-20): needle tip points
// exactly at each scale label centre, piecewise-linear between labels.
// The "0" label itself is erased, but its position is kept and moved to
// (0,100) per Jay (was tip (0,106) / glyph centre (8,97) via the old
// HR-equivalent mapping 40+steps*160/15000, whose tips were 2-3px off
// every label). HR mode keeps draw_pointer unchanged.
static void draw_steps_pointer(GContext *ctx, int steps) {
  static const int pts[6][3] = {{0,0,100},{3000,19,82},{6000,47,71},
                                {9000,79,71},{12000,111,71},{15000,147,71}};
  int val = steps;  // caller adds jitter / sweep value
  if (val < 0) val = 0;
  if (val > 15000) val = 15000;
  int tx = pts[5][1], ty = pts[5][2];
  for (int i = 0; i < 5; i++) {
    if (val >= pts[i][0] && val <= pts[i+1][0]) {
      int span = pts[i+1][0] - pts[i][0];
      tx = pts[i][1] + (pts[i+1][1] - pts[i][1]) * (val - pts[i][0]) / span;
      ty = pts[i][2] + (pts[i+1][2] - pts[i][2]) * (val - pts[i][0]) / span;
      break;
    }
  }
  ty += s_dy_gauge;
  int cx = 75, cy = 150 + s_dy_gauge;
  shorten_tip(cx, cy, &tx, &ty);
  int x0 = cx + (tx - cx) / 2, y0 = cy + (ty - cy) / 2;  // rear half transparent
  graphics_context_set_stroke_color(ctx, GColorRed);
  graphics_context_set_stroke_width(ctx, TS(4));
  graphics_draw_line(ctx, GPoint(TX(x0), TY(y0)), GPoint(TX(tx), TY(ty)));
}

static void draw_digit(GContext *ctx, int x, int y, int d) {
  static const int segs[10] = {0x3F,0x06,0x5B,0x4F,0x66,0x6D,0x7D,0x07,0x7F,0x6F};
#ifdef PBL_PLATFORM_GABBRO
  int w = 20, h = 40, t = 4;
#else
  int w = TS(21), h = TS(35), t = TS(4);
#endif
  int rects[7][4] = {{x+t,y,w-2*t,t},{x+w-t,y+t,t,h/2-t},{x+w-t,y+h/2,t,h/2-t},
                     {x+t,y+h-t,w-2*t,t},{x,y+h/2,t,h/2-t},{x,y+t,t,h/2-t},
                     {x+t,y+h/2-t/2,w-2*t,t}};
  RGB cc = CLOCK_COLORS[clamp_idx(s_theme_clock)];
  graphics_context_set_fill_color(ctx, GColorFromRGB(cc.r, cc.g, cc.b));
  for (int i = 0; i < 7; i++) {
    if (!((segs[d] >> i) & 1)) continue;  // unlit segments: draw nothing
    graphics_fill_rect(ctx, GRect(rects[i][0], rects[i][1], rects[i][2], rects[i][3]), 0, GCornerNone);
  }
}
static void draw_time_lcd(GContext *ctx, int x, int y) {
  time_t now = time(NULL);
  struct tm *tm = localtime(&now);
  bool use_12h = (s_hour_fmt == 1) || (s_hour_fmt == 0 && !clock_is_24h_style());
  int hour = tm->tm_hour;
  bool is_pm = hour >= 12;
  if (use_12h) { hour = hour % 12; if (hour == 0) hour = 12; }
#ifdef PBL_PLATFORM_GABBRO
  int adv = 26, colon_x = 52, min_x = 60;
#else
  int adv = TS(28), colon_x = TS(56), min_x = TS(65);
#endif
  draw_digit(ctx, x, y, hour / 10);
  draw_digit(ctx, x + adv, y, hour % 10);
  RGB colon = CLOCK_COLORS[clamp_idx(s_theme_clock)];
  graphics_context_set_fill_color(ctx, GColorFromRGB(colon.r, colon.g, colon.b));
#ifdef PBL_PLATFORM_GABBRO
  graphics_fill_rect(ctx, GRect(x + colon_x, y + 12, 5, 5), 0, GCornerNone);
  graphics_fill_rect(ctx, GRect(x + colon_x, y + 28, 5, 5), 0, GCornerNone);
#else
  graphics_fill_rect(ctx, GRect(x + colon_x, y + TS(11), TS(5), TS(5)), 0, GCornerNone);
  graphics_fill_rect(ctx, GRect(x + colon_x, y + TS(27), TS(5), TS(5)), 0, GCornerNone);
#endif
  draw_digit(ctx, x + min_x, y, tm->tm_min / 10);
  draw_digit(ctx, x + min_x + adv, y, tm->tm_min % 10);
  if (use_12h) {
    graphics_context_set_text_color(ctx, GColorFromRGB(colon.r, colon.g, colon.b));
    graphics_draw_text(ctx, is_pm ? "PM" : "AM", fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
#ifdef PBL_PLATFORM_GABBRO
                       GRect(x + 108, y + 22, 26, 18),
#else
                       GRect(x + TS(115), y + TS(20), TS(24), TS(18)),
#endif
                       GTextOverflowModeFill, GTextAlignmentLeft, NULL);
  }
}

#ifdef PBL_PLATFORM_GABBRO
// Round 2 calibration (Jay-confirmed 2026-12-18): steps pivot (100,180),
// tips 0(26,118) 3k(56,90) 6k(96,88) 9k(125,88) 12k(159,88) 15k(194,88);
// red segment starts 51px from pivot (transparent rear, does not cover time).
// Fuel pivot (198,183), 0% tip (169,140), 100% tip (228,140).
static void draw_gabbro_speed_pointer(GContext *ctx) {
  static const int pts[6][3] = {{0,26,118},{3000,56,90},{6000,96,88},
                                {9000,125,88},{12000,159,88},{15000,194,88}};
  int val;
  if (s_anim_active) {
    val = s_anim_permille * 15 + (s_anim_settling ? s_jitter_offset * 10 : 0);  // sweep fraction (+ settle tremble)
  } else if (s_speed_src == 1) {
    val = s_steps + s_jitter_offset * 10;
    val = val < 0 ? 0 : (val > 15000 ? 15000 : val);
  } else {
    int hr_x10 = s_hr * 10 + s_jitter_offset;
    hr_x10 = hr_x10 < 400 ? 400 : (hr_x10 > 2000 ? 2000 : hr_x10);
    val = (hr_x10 - 400) * 15000 / 1600;
  }
  int tx = pts[5][1], ty = pts[5][2];
  for (int i = 0; i < 5; i++) {
    if (val >= pts[i][0] && val <= pts[i+1][0]) {
      int span = pts[i+1][0] - pts[i][0];
      tx = pts[i][1] + (pts[i+1][1] - pts[i][1]) * (val - pts[i][0]) / span;
      ty = pts[i][2] + (pts[i+1][2] - pts[i][2]) * (val - pts[i][0]) / span;
      break;
    }
  }
  int cx = 100, cy = 180;
  int dx = tx - cx, dy = ty - cy;
  int len2 = dx * dx + dy * dy;
  int len = 1;
  while ((len + 1) * (len + 1) <= len2) len++;
  int x0 = cx + dx * 51 / len, y0 = cy + dy * 51 / len;
  graphics_context_set_stroke_color(ctx, GColorRed);
  graphics_context_set_stroke_width(ctx, 4);
  graphics_draw_line(ctx, GPoint(x0, y0), GPoint(tx, ty));  // pivot hidden
}
// Date glyphs: B monospace (DejaVu Sans Mono Bold 14px, thresholded),
// 8x10 cells, exact pixel match to the approved sim at x92, y17-26
// (down-5 position). Char order: 0-9 - A D E F H I M N O R S T U W
static const uint8_t DATE_GLYPHS[][10] = {
  {0x3C,0x26,0x66,0x62,0x6B,0x6B,0x62,0x66,0x26,0x3C},  // 0
  {0x18,0x18,0x08,0x08,0x08,0x08,0x08,0x08,0x08,0x7F},  // 1
  {0x3C,0x46,0x06,0x06,0x0E,0x0C,0x18,0x30,0x60,0x7E},  // 2
  {0x3C,0x46,0x06,0x06,0x1C,0x06,0x06,0x02,0x46,0x3C},  // 3
  {0x0E,0x1E,0x1E,0x36,0x66,0x66,0x7F,0x06,0x06,0x06},  // 4
  {0x7E,0x60,0x60,0x7C,0x46,0x06,0x06,0x06,0x46,0x3C},  // 5
  {0x1C,0x32,0x60,0x7C,0x76,0x63,0x63,0x63,0x36,0x1C},  // 6
  {0x7E,0x06,0x06,0x0E,0x0C,0x0C,0x18,0x18,0x38,0x30},  // 7
  {0x3C,0x66,0x66,0x66,0x3C,0x66,0x62,0x62,0x66,0x3C},  // 8
  {0x3C,0x66,0x66,0x66,0x67,0x66,0x3E,0x06,0x06,0x3C},  // 9
  {0x00,0x00,0x00,0x00,0x00,0x3C,0x3C,0x00,0x00,0x00},  // -
  {0x1C,0x1C,0x3C,0x34,0x36,0x66,0x7E,0x63,0x63,0xC3},  // A
  {0x7C,0x66,0x66,0x63,0x63,0x63,0x63,0x66,0x66,0x7C},  // D
  {0x7E,0x60,0x60,0x60,0x7E,0x60,0x60,0x60,0x60,0x7E},  // E
  {0x7F,0x60,0x60,0x60,0x7E,0x60,0x60,0x60,0x60,0x60},  // F
  {0x66,0x66,0x66,0x66,0x7E,0x66,0x66,0x66,0x66,0x66},  // H
  {0x7E,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x7E},  // I
  {0x67,0x67,0x77,0x7F,0x5B,0x5B,0x43,0x43,0x43,0x43},  // M
  {0x63,0x73,0x73,0x73,0x7B,0x6B,0x6F,0x6F,0x67,0x67},  // N
  {0x3C,0x66,0x66,0x63,0x63,0x63,0x63,0x66,0x66,0x3C},  // O
  {0x7C,0x66,0x66,0x66,0x66,0x7C,0x6E,0x66,0x67,0x63},  // R
  {0x3C,0x62,0x60,0x70,0x7C,0x1E,0x07,0x07,0x46,0x3C},  // S
  {0x7F,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x18},  // T
  {0x63,0x63,0x63,0x63,0x63,0x63,0x63,0x63,0x66,0x3C},  // U
  {0xC1,0xC1,0xC3,0xDB,0x5B,0x5F,0x77,0x77,0x66,0x66},  // W
};
static int date_glyph_idx(char ch) {
  if (ch >= '0' && ch <= '9') return ch - '0';
  const char *rest = "-ADEFHIMNORSTUW";
  for (int i = 0; rest[i]; i++) if (rest[i] == ch) return 10 + i;
  return -1;
}
static void draw_gabbro_date(GContext *ctx) {
  time_t now = time(NULL);
  struct tm *tm = localtime(&now);
  static const char *WD[7] = {"SUN","MON","TUE","WED","THU","FRI","SAT"};
  char buf[16];
  snprintf(buf, sizeof(buf), "%02d-%02d %s", tm->tm_mon + 1, tm->tm_mday,
           WD[tm->tm_wday % 7]);
  // advance 8.421875px/char from x=92 (rounded), glyph top y=17
  static const int8_t XOFF[9] = {0, 8, 17, 25, 34, 42, 51, 59, 67};
  graphics_context_set_fill_color(ctx, GColorWhite);
  for (int i = 0; i < 9 && buf[i]; i++) {
    int gi = date_glyph_idx(buf[i]);
    if (gi < 0) continue;
    for (int y = 0; y < 10; y++) {
      uint8_t row = DATE_GLYPHS[gi][y];
      int x = 0;
      while (x < 8) {
        if (!(row & (1 << (7 - x)))) { x++; continue; }
        int x0 = x;
        while (x < 8 && (row & (1 << (7 - x)))) x++;
        graphics_fill_rect(ctx, GRect(92 + XOFF[i] + x0, 17 + y, x - x0, 1),
                           0, GCornerNone);
      }
    }
  }
}
#endif

// Jay 2026-12-20: cover fills must not be flat colour. These are the exact
// dark-green speckle pixels from background.png inside the steps-mode cover
// rects (label band + STEPS/bpm area), redrawn after the solid cover so the
// background noise texture is restored pixel-for-pixel.
static const uint16_t SPECKLES[] = {2366,5182,11582,16190,27198,37438,39486,14399,15167,28223,30015,32831,41023,1856,18240,21312,29248,33600,34112,38464,1345,2113,19009,29761,9026,35394,41794,6979,7235,8771,11587,20803,22083,24131,25667,27971,39235,3140,3396,12100,13892,20548,21572,25412,26692,32324,34116,42052,15173,20037,28741,31557,31813,38213,40773,3398,4422,27206,34118,35654,1607,8519,8775,9031,10567,10823,14151,16455,25671,31303,31559,33863,6984,15688,19784,20552,25672,35400,37448,2889,3401,12361,27209,27465,8010,12106,20042,22346,30794,32074,32330,32842,35658,38474,4939,6219,6484,14923,16971,23115,23371,25675,29259,32075,35403,38731,41291,1870,4430,5969,4692,1366,2902,5206,1111,1623,4951,38740,43604,43861,41814,42070,43862,44374,43095,48471,47961,48217,42330,42586,45402,47962,42587,43611,37468,46173,42846,41055,42591,42847,48991,40032,48736,48992,40033,36962,36963,48740,47974,48230,48231,37992,37737,37993,38507,38763,49259,37228,38508,38764,36973,36974};
static void restore_speckles(GContext *ctx, unsigned from, unsigned to) {
  graphics_context_set_fill_color(ctx, GColorDarkGreen);
  for (unsigned i = from; i < to; i++)
    graphics_fill_rect(ctx, GRect(TX(SPECKLES[i] >> 8), TY((SPECKLES[i] & 0xff) + s_dy_gauge), 1, 1),
                       0, GCornerNone);
}



// Overall indicator scheme (Jay approved 2026-12-20): left 32x22 tile =
// car tell-tale weather icon, centre = TOP GEAR slot (3-way setting),
// right 32x22 tile follows speedometer mode (HR zone / steps progress).
// Weather icons are the approved separated icon files, latest revisions:
// engine check (no data) v18 (T cap/bar ends -1px), partly/overcast/storm cloud = Jay hand-edit 2026-12-21 (sun/bolt unchanged), hot v4, snow thin v5, sun thin-ray +
// wind narrow sock v6, fog centred v7, wiper/cold(<0C) v10, storm v14 (bolt lower-side +1px, 1px shorter, +1 yellow px below right corner). Packed 4bpp,
// palette index 15 = chamfer corner (keep background pixel).
// Order: 0 engine check (no data),1 sun,2 partly,3 overcast,4 rain,5 snow,6 fog,
// 7 storm,8 wind,9 hot coolant,10 cold coolant.
static const RGB WX_PAL[7] = {{0,0,170},{170,170,170},{255,255,0},{255,255,255},{0,255,255},{0,255,0},{255,0,0}};
static const uint8_t WX_ICONS[11][352] = {
{15,0,0,0,0,0,0,0,0,0,0,0,0,0,0,240,0,0,0,96,102,102,102,102,102,6,0,0,0,0,0,0,0,0,0,96,102,102,102,102,102,6,0,0,0,0,0,0,0,0,0,0,0,0,102,0,0,0,0,0,0,0,0,0,0,0,0,96,102,102,102,102,102,6,0,0,0,0,0,0,0,0,0,102,102,102,102,102,102,102,0,0,0,0,0,0,102,96,102,102,0,0,0,0,0,102,6,0,0,0,0,0,102,96,6,0,0,0,0,0,0,96,102,102,0,102,102,0,102,96,6,0,0,0,0,0,0,0,0,102,0,102,102,0,102,96,6,0,0,0,0,0,0,0,0,102,102,102,102,0,102,102,6,0,0,0,0,0,0,0,0,102,102,102,102,0,102,102,6,0,0,0,0,0,0,0,0,0,0,0,102,0,102,96,6,0,0,0,0,0,0,0,0,0,0,0,102,0,102,96,6,0,0,0,0,0,0,0,0,102,102,102,102,0,102,96,6,0,0,0,0,0,0,0,0,102,102,102,102,0,102,96,6,0,0,0,0,0,0,0,0,102,0,102,102,0,0,0,102,6,0,0,0,0,0,0,0,102,0,102,102,0,0,0,0,102,6,0,0,0,0,0,0,102,0,0,0,0,0,0,0,0,102,102,102,102,102,102,102,102,0,0,0,0,0,0,0,0,96,102,102,102,102,102,102,6,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,15,0,0,0,0,0,0,0,0,0,0,0,0,0,0,240},
{15,0,0,0,0,0,0,0,0,0,0,0,0,0,0,240,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,2,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,2,0,0,0,0,0,0,0,0,0,0,0,0,2,0,0,2,0,0,2,0,0,0,0,0,0,0,0,0,32,0,0,0,0,32,0,0,0,0,0,0,0,0,0,0,0,2,34,34,2,2,0,0,0,0,0,0,0,0,0,0,0,32,34,34,34,0,0,0,0,0,0,0,0,0,0,0,0,34,34,34,34,2,0,0,0,0,0,0,0,0,0,0,0,34,34,34,34,2,0,0,0,0,0,0,0,0,0,34,2,34,34,34,34,2,34,2,0,0,0,0,0,0,0,0,0,34,34,34,34,2,0,0,0,0,0,0,0,0,0,0,0,34,34,34,34,2,0,0,0,0,0,0,0,0,0,0,0,32,34,34,34,0,0,0,0,0,0,0,0,0,0,0,0,2,34,34,2,2,0,0,0,0,0,0,0,0,0,0,32,0,0,0,0,32,0,0,0,0,0,0,0,0,0,0,2,0,0,2,0,0,2,0,0,0,0,0,0,0,0,0,0,0,0,2,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,2,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,15,0,0,0,0,0,0,0,0,0,0,0,0,0,0,240},
{15,0,0,0,0,0,0,0,0,0,0,0,0,0,0,240,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,32,34,2,0,16,17,1,0,0,0,0,0,0,0,0,0,34,34,34,0,17,17,17,0,0,0,0,0,0,0,0,32,34,34,34,18,17,17,17,1,0,0,0,0,0,0,0,32,34,34,34,18,17,17,17,17,0,0,0,0,0,0,0,32,34,34,34,18,17,17,17,17,1,0,0,0,0,0,0,32,34,34,34,18,17,17,17,17,1,0,0,0,0,0,0,0,34,34,17,17,17,17,17,17,1,0,0,0,0,0,0,16,33,17,17,17,17,17,17,17,17,0,0,0,0,0,0,16,17,17,17,17,17,17,17,17,17,1,0,0,0,0,0,16,17,17,17,17,17,17,17,17,17,1,0,0,0,0,0,16,17,17,17,17,17,17,17,17,17,1,0,0,0,0,0,16,17,17,17,17,17,17,17,17,17,1,0,0,0,0,0,0,17,17,17,17,17,17,17,17,17,0,0,0,0,0,0,0,0,17,17,17,17,17,17,17,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,15,0,0,0,0,0,0,0,0,0,0,0,0,0,0,240},
{15,0,0,0,0,0,0,0,0,0,0,0,0,0,0,240,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,17,17,0,0,0,0,0,0,0,0,0,0,0,0,0,16,17,17,1,0,0,0,0,0,0,0,0,0,0,0,0,17,17,17,17,0,0,0,0,0,0,0,0,0,0,0,16,17,17,17,17,1,0,0,0,0,0,0,0,0,16,17,16,17,17,17,17,17,0,0,0,0,0,0,0,0,17,17,17,17,17,17,17,17,0,0,0,0,0,0,0,16,17,17,17,17,17,17,17,17,0,0,0,0,0,0,0,17,17,17,17,17,17,17,17,17,1,0,0,0,0,0,0,17,17,17,17,17,17,17,17,17,17,0,0,0,0,0,0,17,17,17,17,17,17,17,17,17,17,0,0,0,0,0,0,17,17,17,17,17,17,17,17,17,17,0,0,0,0,0,0,17,17,17,17,17,17,17,17,17,17,0,0,0,0,0,0,16,17,17,17,17,17,17,17,17,1,0,0,0,0,0,0,0,16,17,17,17,17,17,17,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,15,0,0,0,0,0,0,0,0,0,0,0,0,0,0,240},
{15,0,0,0,0,0,0,0,0,0,0,0,0,0,0,240,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,51,51,51,51,51,51,51,51,3,0,0,0,0,0,0,48,0,0,0,0,0,0,0,0,48,0,0,0,0,0,0,3,0,0,3,0,0,0,0,0,0,3,0,0,0,0,48,0,0,0,3,0,0,0,0,0,0,48,0,0,0,0,48,0,0,0,48,0,0,0,0,0,0,48,0,0,0,0,0,3,0,0,48,0,0,0,0,0,0,3,0,0,0,0,0,3,0,0,48,0,0,0,0,0,0,3,0,0,0,0,0,3,0,0,48,3,0,0,0,0,0,3,0,0,0,0,0,48,0,0,0,3,0,0,0,0,48,0,0,0,0,0,0,48,0,0,51,51,51,51,3,0,48,0,0,0,0,0,0,0,3,51,0,48,0,0,48,3,3,0,0,0,0,0,0,0,51,0,0,0,3,0,0,48,3,0,0,0,0,0,0,0,0,0,0,0,3,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,51,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,51,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,51,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,15,0,0,0,0,0,0,0,0,0,0,0,0,0,0,240},
{15,0,0,0,0,0,0,0,0,0,0,0,0,0,0,240,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,64,64,0,64,64,0,0,0,0,0,0,0,0,0,0,0,64,68,0,64,68,0,0,0,0,0,0,0,0,0,0,0,68,68,0,64,68,4,0,0,0,0,0,0,0,0,0,0,0,68,0,64,4,0,0,0,0,0,0,0,0,0,0,0,0,64,0,64,0,0,0,0,0,0,0,0,0,0,0,4,0,0,4,4,0,0,4,0,0,0,0,0,0,0,0,68,0,0,68,4,0,64,4,0,0,0,0,0,0,0,68,68,68,68,52,68,68,68,68,4,0,0,0,0,0,0,0,68,0,0,68,4,0,64,4,0,0,0,0,0,0,0,0,4,0,0,4,4,0,0,4,0,0,0,0,0,0,0,0,0,0,64,0,64,0,0,0,0,0,0,0,0,0,0,0,0,0,68,0,64,4,0,0,0,0,0,0,0,0,0,0,0,68,68,0,64,68,4,0,0,0,0,0,0,0,0,0,0,64,68,0,64,68,0,0,0,0,0,0,0,0,0,0,0,64,64,0,64,64,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,15,0,0,0,0,0,0,0,0,0,0,0,0,0,0,240},
{15,0,0,0,0,0,0,0,0,0,0,0,0,0,0,240,0,0,0,0,0,0,0,0,0,5,0,0,0,0,0,0,0,0,0,80,5,0,0,0,80,85,85,0,0,0,0,0,0,0,0,80,5,85,0,0,80,85,85,85,0,0,0,0,0,0,0,80,85,85,0,0,85,0,0,85,85,0,0,0,0,0,85,85,85,5,0,0,85,0,0,0,85,5,0,0,0,85,85,85,85,0,0,0,85,0,0,0,80,85,0,0,0,85,0,0,5,0,0,0,85,0,0,0,0,85,5,0,0,0,0,80,5,85,0,0,85,0,0,0,0,80,5,0,0,0,0,85,85,85,0,0,85,0,0,0,0,80,5,0,0,0,85,85,85,5,0,0,85,0,0,0,0,80,85,0,0,85,85,85,0,0,0,0,85,0,0,0,0,80,85,0,0,85,80,5,0,0,0,0,85,0,0,0,0,80,5,0,0,0,80,5,0,85,0,0,85,0,0,0,0,80,5,0,0,0,80,85,85,85,0,0,85,0,0,0,0,85,5,0,0,0,85,85,85,5,0,0,85,0,0,0,80,85,0,0,0,85,85,85,0,0,0,0,85,0,0,0,85,5,0,0,0,85,0,85,0,0,0,0,85,0,0,85,85,0,0,0,0,0,0,85,0,0,0,0,80,85,85,85,0,0,0,0,0,0,0,80,5,0,0,0,80,85,85,0,0,0,0,0,0,0,0,0,0,0,0,0,0,5,0,0,0,0,0,0,15,0,0,0,0,0,0,0,0,0,0,0,0,0,0,240},
{15,0,0,0,0,0,0,0,0,0,0,0,0,0,0,240,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,17,17,0,0,0,0,0,0,0,0,0,0,0,0,0,16,17,17,1,0,0,0,0,0,0,0,0,0,0,0,0,17,17,17,17,0,0,0,0,0,0,0,0,0,0,0,16,17,17,17,17,1,0,0,0,0,0,0,0,0,16,17,16,17,17,17,17,17,0,0,0,0,0,0,0,0,17,17,17,17,17,17,17,17,0,0,0,0,0,0,0,16,17,17,17,17,17,17,17,17,0,0,0,0,0,0,0,17,17,17,17,17,17,17,17,17,1,0,0,0,0,0,0,17,17,17,17,17,17,17,17,17,17,0,0,0,0,0,0,17,17,17,17,17,17,34,17,17,17,0,0,0,0,0,0,17,17,17,17,17,33,18,17,17,17,0,0,0,0,0,0,17,17,17,17,17,34,17,17,17,17,0,0,0,0,0,0,16,17,17,17,33,34,34,18,17,1,0,0,0,0,0,0,0,16,17,17,34,34,34,17,1,0,0,0,0,0,0,0,0,0,0,0,0,34,2,0,0,0,0,0,0,0,0,0,0,0,0,0,32,34,0,0,0,0,0,0,0,0,0,0,0,0,0,0,34,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,15,0,0,0,0,0,0,0,0,0,0,0,0,0,0,240},
{15,0,0,0,0,0,0,0,0,0,0,0,0,0,0,240,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,48,3,0,0,0,0,0,0,0,0,0,0,0,0,0,0,48,3,0,0,0,0,0,0,0,0,0,0,0,0,0,0,48,3,0,0,0,0,0,0,0,0,0,0,0,0,0,0,48,99,102,102,51,51,6,0,0,0,0,0,0,0,0,0,48,99,102,102,51,51,102,102,54,0,0,0,0,0,0,0,48,99,102,102,51,51,102,102,54,51,51,51,0,0,0,0,48,99,102,102,51,51,102,102,54,51,51,51,0,0,0,0,48,99,102,102,51,51,102,102,54,51,51,51,0,0,0,0,48,99,102,102,51,51,102,102,54,51,51,51,0,0,0,0,48,99,102,102,51,51,102,102,54,51,51,51,0,0,0,0,48,99,102,102,51,51,102,102,54,51,51,51,0,0,0,0,48,99,102,102,51,51,6,0,0,0,0,0,0,0,0,0,48,99,0,0,0,0,0,0,0,0,0,0,0,0,0,0,48,3,0,0,0,0,0,0,0,0,0,0,0,0,0,0,48,3,0,0,0,0,0,0,0,0,0,0,0,0,0,0,48,3,0,0,0,0,0,0,0,0,0,0,0,0,0,0,48,3,0,0,0,0,0,0,0,0,0,0,0,0,0,0,48,3,0,0,0,0,0,0,0,0,0,0,0,0,15,0,0,0,0,0,0,0,0,0,0,0,0,0,0,240},
{15,0,0,0,0,0,0,0,0,0,0,0,0,0,0,240,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,102,102,0,0,0,0,0,0,0,0,0,0,0,0,0,0,102,102,0,0,0,0,0,0,0,0,0,0,0,0,0,0,102,102,0,0,0,0,0,0,0,0,0,0,0,0,0,0,102,102,0,102,102,102,0,0,0,0,0,0,0,0,0,0,102,102,0,102,102,102,0,0,0,0,0,0,0,0,0,0,102,102,0,0,0,0,0,0,0,0,0,0,0,0,0,0,102,102,0,102,102,102,0,0,0,0,0,0,0,0,0,0,102,102,0,102,102,102,0,0,0,0,0,0,0,0,0,0,102,102,0,0,0,0,0,0,0,0,0,0,0,0,0,0,102,102,0,102,102,102,0,0,0,0,0,0,0,0,0,96,102,102,6,102,102,102,0,0,0,0,0,0,0,0,0,96,6,96,6,0,0,0,0,0,0,0,0,0,0,0,0,102,0,0,102,0,0,0,0,0,0,0,0,0,0,0,0,102,0,0,102,0,0,0,0,0,0,0,0,0,0,0,0,102,0,0,102,0,0,0,0,0,0,0,0,0,0,0,0,96,6,96,6,0,0,0,0,0,0,0,0,0,0,0,0,96,102,102,6,0,0,0,0,0,0,0,0,96,102,102,96,102,102,102,102,102,96,102,102,0,0,0,96,102,102,102,102,102,102,102,102,102,102,102,102,6,0,15,96,102,0,96,102,0,96,102,0,96,102,0,96,6,240},
{15,0,0,0,0,0,0,0,0,0,0,0,0,0,0,240,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,64,68,0,0,0,0,0,0,0,0,0,0,0,0,0,0,64,68,0,0,0,0,0,0,0,0,0,0,0,0,0,0,64,68,0,0,0,0,0,0,0,0,0,0,0,0,0,0,64,68,0,0,0,0,0,0,0,0,0,0,0,0,0,0,64,68,0,0,0,0,0,0,0,0,0,0,0,0,0,0,64,68,0,0,0,0,3,48,51,0,48,51,3,0,0,0,64,68,0,0,0,48,3,3,0,3,3,0,0,0,0,0,64,68,0,0,0,51,0,3,0,3,3,0,0,0,0,0,64,68,0,0,48,3,0,3,0,3,3,0,0,0,0,0,64,68,0,0,0,51,0,3,0,3,3,0,0,0,0,0,68,68,4,0,0,48,3,3,0,3,3,0,0,0,0,64,0,0,64,0,0,0,3,48,51,0,48,51,3,0,0,64,64,68,64,0,0,0,0,0,0,0,0,0,0,0,0,64,64,68,64,0,0,0,0,0,0,0,0,0,0,0,0,64,64,68,64,0,0,0,0,0,0,0,0,0,0,0,0,0,68,68,4,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,4,0,68,4,0,68,4,0,0,0,0,0,0,0,0,0,68,68,68,68,68,68,68,0,0,0,0,0,0,0,0,15,64,68,0,64,68,0,64,0,0,0,0,0,0,0,240}
};
static int weather_icon_index(void) {
  if (s_weather_temp_x10 != 9999) {
    // Coolant warnings take priority: >35C / >95F hot, <0C / <32F cold.
    if (s_weather_unit ? (s_weather_temp_x10 > 950) : (s_weather_temp_x10 > 350)) return 9;
    if (s_weather_unit ? (s_weather_temp_x10 < 320) : (s_weather_temp_x10 < 0)) return 10;
  }
  int c = s_weather_cond;
  return (c >= 0 && c <= 8) ? c : 0;
}
static void draw_weather_tile(GContext *ctx, int x, int y) {
  GBitmap *fb = graphics_capture_frame_buffer(ctx);
  if (!fb) return;
  GBitmapFormat fmt = gbitmap_get_format(fb);
  if (fmt != GBitmapFormat8Bit && fmt != GBitmapFormat8BitCircular) {
    graphics_release_frame_buffer(ctx, fb); return;
  }
  const uint8_t *icon = WX_ICONS[weather_icon_index()];
  for (int yy = 0; yy < 22; yy++) {
    GBitmapDataRowInfo info = gbitmap_get_data_row_info(fb, y + yy);
    for (int xx = 0; xx < 32; xx++) {
      int i = yy * 32 + xx;
      int idx = (i & 1) ? (icon[i >> 1] >> 4) : (icon[i >> 1] & 0x0F);
      if (idx == 15) continue;  // chamfer corner: keep background
      int px = x + xx;
      if (px >= info.min_x && px <= info.max_x) info.data[px] = fb_byte(WX_PAL[idx]);
    }
  }
  graphics_release_frame_buffer(ctx, fb);
}
static void fill_tile(GContext *ctx, int x, int y, RGB col) {
  graphics_context_set_fill_color(ctx, GColorFromRGB(col.r, col.g, col.b));
  graphics_fill_rect(ctx, GRect(x + 1, y, 30, 1), 0, GCornerNone);
  graphics_fill_rect(ctx, GRect(x, y + 1, 32, 20), 0, GCornerNone);
  graphics_fill_rect(ctx, GRect(x + 1, y + 21, 30, 1), 0, GCornerNone);
}
// Dynamic tile contents shared by both sides: mode 3 zone, 4 steps %,
// 5 steps k. Static modes 0/1 and weather 2 are handled in
// draw_indicator_tiles below.
static void draw_dynamic_tile(GContext *ctx, int x, int y, int mode) {
  char buf[16];
  if (mode == 3) {
    // HR zone by % of max HR: Z1 <60, Z2 60-70, Z3 70-80, Z4 80-90, Z5 >=90.
    static const RGB zone_col[5] = {{0,0,170},{0,170,85},{255,170,0},{255,85,0},{255,0,0}};
    // Jay 2026-12-20: no new reading -> zone from the last HR value
    // (persisted across restarts); -- only if never measured.
    if (!s_hr_ever && !s_anim_active) {
      fill_tile(ctx, x, y, (RGB){85,85,85});
      graphics_context_set_text_color(ctx, GColorWhite);
      graphics_draw_text(ctx, "--", fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                         GRect(x, y - 2, 32, 18), GTextOverflowModeFill, GTextAlignmentCenter, NULL);
      return;
    }
    int hr = display_hr_num();
    int pct = s_max_hr > 0 ? hr * 100 / s_max_hr : 0;
    int zone = pct < 60 ? 0 : (pct < 70 ? 1 : (pct < 80 ? 2 : (pct < 90 ? 3 : 4)));
    fill_tile(ctx, x, y, zone_col[zone]);
    snprintf(buf, sizeof(buf), "Z%d", zone + 1);
    graphics_context_set_text_color(ctx, zone == 2 ? GColorBlack : GColorWhite);
    // Measured (Jay 2026-12-20): Gothic 18 glyph ink is 11px tall in the
    // 22px tile. Box y-1 puts ink at tile y6..16 (gaps 6 top / 5 bottom,
    // centred); same for steps % digits and steps k below. -- ink is 2px
    // at box+12, so box y-2 puts it at tile y10..11 (gaps 10/10).
    graphics_draw_text(ctx, buf, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                       GRect(x, y - 1, 32, 18), GTextOverflowModeFill, GTextAlignmentCenter, NULL);
    return;
  }
  int steps = display_steps_num();
  if (steps < 0) steps = 0;
  int goal = s_step_goal > 0 ? s_step_goal : 10000;
  int pct = steps * 100 / goal;
  if (mode == 4) {
    // Completion %: solid green tile, % at ~60% size, bottom-aligned.
    fill_tile(ctx, x, y, (RGB){0,170,85});
    int shown = pct > 999 ? 999 : pct;
    snprintf(buf, sizeof(buf), "%d", shown);
    GFont big = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
    GFont small = fonts_get_system_font(FONT_KEY_GOTHIC_09);
    GSize ns = graphics_text_layout_get_content_size(buf, big, GRect(0, 0, 32, 18),
                                                     GTextOverflowModeFill, GTextAlignmentLeft);
    GSize ps = graphics_text_layout_get_content_size("%", small, GRect(0, 0, 16, 14),
                                                     GTextOverflowModeFill, GTextAlignmentLeft);
    int total = ns.w + 1 + ps.w;
    int tx = x + (32 - total) / 2;
    if (tx < x) tx = x;
    graphics_context_set_text_color(ctx, GColorWhite);
    graphics_draw_text(ctx, buf, big, GRect(tx, y - 1, ns.w + 2, 18),
                       GTextOverflowModeFill, GTextAlignmentLeft, NULL);
    graphics_draw_text(ctx, "%", small, GRect(tx + ns.w + 1, y + 5, ps.w + 2, 10),
                       GTextOverflowModeFill, GTextAlignmentLeft, NULL);
  } else {
    // Steps k: <1000 raw, thousands one decimal (6.2k), ten-thousands
    // integer (12k), truncated; thin progress bar at tile bottom.
    fill_tile(ctx, x, y, (RGB){0,85,0});
    if (steps < 1000) snprintf(buf, sizeof(buf), "%d", steps);
    else if (steps < 10000) snprintf(buf, sizeof(buf), "%d.%dk", steps / 1000, (steps % 1000) / 100);
    else snprintf(buf, sizeof(buf), "%dk", steps / 1000);
    graphics_context_set_text_color(ctx, GColorWhite);
    graphics_draw_text(ctx, buf, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                       GRect(x, y - 1, 32, 18), GTextOverflowModeFill, GTextAlignmentCenter, NULL);
    graphics_context_set_fill_color(ctx, GColorDarkGray);
    graphics_fill_rect(ctx, GRect(x + 3, y + 18, 26, 2), 0, GCornerNone);
    int fill = pct > 100 ? 26 : 26 * pct / 100;
    if (fill > 0) {
      graphics_context_set_fill_color(ctx, GColorYellow);
      graphics_fill_rect(ctx, GRect(x + 3, y + 18, fill, 2), 0, GCornerNone);
    }
  }
}
static void draw_indicator_tiles(GContext *ctx) {
  // Both tiles accept the full mode set (Jay 2026-12-21):
  // 0 original lamp, 1 gear indicator N, 2 weather, 3 zone, 4 %, 5 k.
  // The lamp is baked into the left tile and the gear N into the right
  // tile of the background. A static choice on its home side draws
  // nothing; on the other side the exact themed pixels are copied
  // across. Both source tiles are snapshotted first so a dynamic tile
  // on one side can never corrupt the static copy for the other.
#ifdef PBL_PLATFORM_GABBRO
  const int lx = 72, ly = 36, rx = 156, ry = 36;
#else
  const int lx = 44, ly = 15 + s_dy_top, rx = 124, ry = 15 + s_dy_top;
#endif
  int lm = s_left_mode, rm = resolved_right_mode();
  if (lm == 0 || lm == 1 || rm == 0 || rm == 1) {
    static uint8_t snap[2][22][32];  // [0]=lamp (left), [1]=gear (right)
    GBitmap *fb = graphics_capture_frame_buffer(ctx);
    if (fb) {
      GBitmapFormat fmt = gbitmap_get_format(fb);
      if (fmt == GBitmapFormat8Bit || fmt == GBitmapFormat8BitCircular) {
        for (int yy = 0; yy < 22; yy++) {
          GBitmapDataRowInfo li = gbitmap_get_data_row_info(fb, ly + yy);
          GBitmapDataRowInfo ri = gbitmap_get_data_row_info(fb, ry + yy);
          for (int xx = 0; xx < 32; xx++) {
            if (lx + xx >= li.min_x && lx + xx <= li.max_x) snap[0][yy][xx] = li.data[lx + xx];
            if (rx + xx >= ri.min_x && rx + xx <= ri.max_x) snap[1][yy][xx] = ri.data[rx + xx];
          }
        }
        // Write swapped statics only; home-side statics already show.
        struct { int mode, x, y, home; } sides[2] = {{lm, lx, ly, 0}, {rm, rx, ry, 1}};
        for (int i = 0; i < 2; i++) {
          int m = sides[i].mode;
          if ((m != 0 && m != 1) || m == sides[i].home) continue;
          for (int yy = 0; yy < 22; yy++) {
            GBitmapDataRowInfo di = gbitmap_get_data_row_info(fb, sides[i].y + yy);
            for (int xx = 0; xx < 32; xx++) {
              int px = sides[i].x + xx;
              if (px >= di.min_x && px <= di.max_x) di.data[px] = snap[m][yy][xx];
            }
          }
        }
      }
      graphics_release_frame_buffer(ctx, fb);
    }
  }
  if (lm == 2) draw_weather_tile(ctx, lx, ly);
  else if (lm >= 3) draw_dynamic_tile(ctx, lx, ly, lm);
  if (rm == 2) draw_weather_tile(ctx, rx, ry);
  else if (rm >= 3) draw_dynamic_tile(ctx, rx, ry, rm);
}

// TOP GEAR slot replacement (Jay 2026-12-20): settings choose original
// TOP GEAR, temperature+weather (current weather from the Pebble app
// weather plugin), or two-line date+weekday in smaller Gothic 14 bold.
// Jay 2026-12-20: line spacing tightened by 4px (16->12, block centred).
// (mockup font was too big). v10: replacement lives inside the
// redrawn centre tile (36x22, 1px chamfer); cover keeps chamfer
// corners and the speckled background around the tile.
static void draw_top_slot(GContext *ctx) {
  if (s_top_mode == 0) return;
  char line1[16], line2[16];
  if (s_top_mode == 2) {
    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    static const char *WD[7] = {"SUN","MON","TUE","WED","THU","FRI","SAT"};
    snprintf(line1, sizeof(line1), "%02d-%02d", tm->tm_mon + 1, tm->tm_mday);
    snprintf(line2, sizeof(line2), "%s", WD[tm->tm_wday % 7]);
  } else {
    static const char *COND[9] = {"WX","SUN","CLD","OVC","RAIN","SNOW","FOG","STM","WIND"};
    char unit = s_weather_unit ? 'F' : 'C';
    if (s_weather_temp_x10 == 9999) snprintf(line1, sizeof(line1), "--%c", unit);
    else snprintf(line1, sizeof(line1), "%d%c", (s_weather_temp_x10 + (s_weather_temp_x10 >= 0 ? 5 : -5)) / 10, unit);
    int c = s_weather_cond; if (c < 0 || c > 8) c = 0;
    snprintf(line2, sizeof(line2), "%s", COND[c]);
  }
#ifdef PBL_PLATFORM_GABBRO
  // v10 centre tile x112-147, y33-54 (black on navy, 1px chamfer).
  // Cover only the tile, keeping its chamfered corners; the tile fill
  // is the indicator accent after apply_theme (black at theme 0).
  // Two Gothic-14 lines at 12px spacing fit the 22px tile exactly
  // (glyph rows y34-42 / y46-54). STM = thunderstorm (settings guide explains) a few
  // px onto the navy surround, same 48px slot width as before.
  RGB tile = (s_theme_ind == 0) ? (RGB){0,0,0} : IND_STYLES[clamp_idx(s_theme_ind)][1];
  graphics_context_set_fill_color(ctx, GColorFromRGB(tile.r, tile.g, tile.b));
  graphics_fill_rect(ctx, GRect(113, 33, 34, 1), 0, GCornerNone);
  graphics_fill_rect(ctx, GRect(112, 34, 36, 20), 0, GCornerNone);
  graphics_fill_rect(ctx, GRect(113, 54, 34, 1), 0, GCornerNone);
  graphics_context_set_text_color(ctx, GColorWhite);
  graphics_draw_text(ctx, line1, fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
                     GRect(104, 29, 48, 16), GTextOverflowModeFill, GTextAlignmentCenter, NULL);
  graphics_draw_text(ctx, line2, fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
                     GRect(104, 41, 48, 16), GTextOverflowModeFill, GTextAlignmentCenter, NULL);
#else
  // v10 centre tile x82-117, y15-36 (navy on black, 1px chamfer).
  // Cover only the tile, keeping its chamfered corners and the
  // speckled background around it; tile fill is the indicator accent
  // after apply_theme (navy at theme 0). Glyph rows y16-24 / y28-36.
  RGB tile = IND_STYLES[clamp_idx(s_theme_ind)][1];
  graphics_context_set_fill_color(ctx, GColorFromRGB(tile.r, tile.g, tile.b));
  graphics_fill_rect(ctx, GRect(TX(83), TY(15 + s_dy_top), TS(34), 1), 0, GCornerNone);
  graphics_fill_rect(ctx, GRect(TX(82), TY(16 + s_dy_top), TS(36), TS(20)), 0, GCornerNone);
  graphics_fill_rect(ctx, GRect(TX(83), TY(36 + s_dy_top), TS(34), 1), 0, GCornerNone);
  graphics_context_set_text_color(ctx, GColorWhite);
  graphics_draw_text(ctx, line1, fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
                     GRect(TX(76), TY(11 + s_dy_top), TS(48), TS(16)), GTextOverflowModeFill, GTextAlignmentCenter, NULL);
  graphics_draw_text(ctx, line2, fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
                     GRect(TX(76), TY(23 + s_dy_top), TS(48), TS(16)), GTextOverflowModeFill, GTextAlignmentCenter, NULL);
#endif
}

static void canvas_update(Layer *layer, GContext *ctx) {
  // No bands marked = system-initiated redraw (popup return, appear):
  // framebuffer contents cannot be trusted, fall back to full.
  int bands = s_dirty_bands ? s_dirty_bands : BAND_FULL;
  s_dirty_bands = 0;
  if (s_obstructed) bands = BAND_FULL;  // peek layout: always full
  // Obstructed offsets (Jay定版 2026-12-21): emery region4, gabbro none.
#ifdef PBL_PLATFORM_GABBRO
  s_dy_top = s_dy_gauge = s_dy_fuel = s_dy_time = 0;
#else
  if (s_obstructed) { s_dy_top = -4; s_dy_gauge = -10; s_dy_fuel = -11; s_dy_time = -11; }
  else s_dy_top = s_dy_gauge = s_dy_fuel = s_dy_time = 0;
#endif
  if (bands == BAND_FULL) {
    graphics_context_set_fill_color(ctx, GColorBlack);
    graphics_fill_rect(ctx, layer_get_bounds(layer), 0, GCornerNone);
    GBitmap *bg = s_obstructed ? s_bg_notify : s_bg;
#ifdef PBL_PLATFORM_GABBRO
    graphics_draw_bitmap_in_rect(ctx, bg, GRect(0, 0, 260, 260));
#else
    graphics_draw_bitmap_in_rect(ctx, bg, GRect(TX(0), TY(0), TS(200), TS(228)));
#endif
  } else {
    // Restore only the changed bands' background patches.
    for (int b = 0; b < 4; b++) {
      if (!(bands & (1 << b))) continue;
      if (s_bg_band[b])
        graphics_draw_bitmap_in_rect(ctx, s_bg_band[b], BAND_RECTS[b]);
    }
  }
  apply_theme(ctx, bands);

  if ((bands & BAND_TOP) && s_blink_off_phase) {
    if (s_cfg_pattern == 0 || s_blink_side == 0)
      draw_lamp_off(ctx, LAMP_L, (int)(sizeof(LAMP_L) / sizeof(LAMP_L[0])),
                      LAMP_L_SPECKLE, (int)(sizeof(LAMP_L_SPECKLE) / sizeof(LAMP_L_SPECKLE[0])));
    if (s_cfg_pattern == 0 || s_blink_side == 1)
      draw_lamp_off(ctx, LAMP_R, (int)(sizeof(LAMP_R) / sizeof(LAMP_R[0])),
                      LAMP_R_SPECKLE, (int)(sizeof(LAMP_R_SPECKLE) / sizeof(LAMP_R_SPECKLE[0])));
  }

#ifdef PBL_PLATFORM_GABBRO
  if (bands & BAND_TOP) {
    if (s_top_mode == 0) draw_gabbro_date(ctx);
    draw_indicator_tiles(ctx);
    draw_top_slot(ctx);
  }
  if (bands & BAND_GAUGE) draw_gabbro_speed_pointer(ctx);
  // numeric value above baked STEPS label (or BPM if HR selected)
  if (bands & BAND_GAUGE) {
    RGB gb = GAUGE_STYLES[clamp_idx(s_theme_gauge)][0];
    char vbuf[16];
    if (s_speed_src == 1) {
      snprintf(vbuf, sizeof(vbuf), "%d", display_steps_num());
    } else {
      graphics_context_set_fill_color(ctx, GColorFromRGB(gb.r, gb.g, gb.b));
      graphics_fill_rect(ctx, GRect(195, 119, 42, 12), 0, GCornerNone);
      graphics_context_set_text_color(ctx, GColorWhite);
      graphics_draw_text(ctx, "BPM", fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
                         GRect(195, 117, 42, 16), GTextOverflowModeFill,
                         GTextAlignmentCenter, NULL);
      snprintf(vbuf, sizeof(vbuf), "%d", display_hr_num());
    }
    graphics_context_set_text_color(ctx, GColorWhite);
    graphics_draw_text(ctx, vbuf, fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
                       GRect(190, 104, 52, 16), GTextOverflowModeFill,
                       GTextAlignmentCenter, NULL);  // above STEPS label
  }
  // fuel = battery, linear tip interpolation 0% (169,140) -> 100% (228,140)
  // Fuel needle spans GAUGE (tip y140) and LOW (pivot y183): redraw
  // whenever either band was restored, else its segment is erased.
  if (bands & (BAND_GAUGE | BAND_LOW)) {
    int batt = s_battery < 0 ? 0 : (s_battery > 100 ? 100 : s_battery);
    int fx = 169 + (228 - 169) * batt / 100;
    graphics_context_set_stroke_color(ctx, GColorRed);
    graphics_context_set_stroke_width(ctx, 3);
    graphics_draw_line(ctx, GPoint(198, 183), GPoint(fx, 140));  // pivot hidden
  }
  if (bands & (BAND_GAUGE | BAND_LOW)) draw_time_lcd(ctx, 32, 145);  // spans both
  if (bands & BAND_GAUGE) draw_bt(ctx);
  if (!s_obstructed && (bands & BAND_LOGO) && s_logo_text[0]) {
    RGB hb = HONDA_BG[clamp_idx(s_theme_honda)];
    graphics_context_set_fill_color(ctx, GColorFromRGB(hb.r, hb.g, hb.b));
    graphics_fill_rect(ctx, GRect(110, 209, 102, 28), 0, GCornerNone);
    graphics_context_set_text_color(ctx, GColorBlack);
    graphics_draw_text(ctx, s_logo_text,
                       fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                       GRect(110, 213, 102, 22),
                       GTextOverflowModeTrailingEllipsis,
                       GTextAlignmentCenter, NULL);
  }
  if (s_obstructed) {
    // 4px closing frame line flush with peek top (border4fix定版):
    // y197-200 at unob_h 201, interior chord only, ring already gold.
    RGB fc = FRAME_COLORS[clamp_idx(s_theme_frame)];
    graphics_context_set_fill_color(ctx, GColorFromRGB(fc.r, fc.g, fc.b));
    int by = s_unob_h - 4;
    if (by < 0) by = 0;
    for (int y = by; y < by + 4 && y < 260; y++) {
      int dy = y - 130, dx = 0;
      while ((dx + 1) * (dx + 1) + dy * dy <= 125 * 125) dx++;
      graphics_fill_rect(ctx, GRect(130 - dx, y, 2 * dx, 1), 0, GCornerNone);
    }
  }
  return;
#endif
  if (bands & BAND_TOP) {
    draw_indicator_tiles(ctx);
    draw_top_slot(ctx);
  }
  if (!(bands & BAND_GAUGE)) {
    // gauge band untouched: needle/labels/numeric keep their pixels
  } else if (s_speed_src == 1) {
    int clamped = s_steps < 0 ? 0 : (s_steps > 15000 ? 15000 : s_steps);
    // Steps scale labels aligned with Round 2: 0/3k/6k/9k/12k/15k,
    // covering the baked HR numbers 80/120/160/200. Pointer tips are
    // calibrated to the label centres in draw_steps_pointer (0=(0,100)).
    {
      RGB gb0 = GAUGE_STYLES[clamp_idx(s_theme_gauge)][0];
      graphics_context_set_fill_color(ctx, GColorFromRGB(gb0.r, gb0.g, gb0.b));
      graphics_fill_rect(ctx, GRect(TX(3), TY(62 + s_dy_gauge), TS(162), TS(14)), 0, GCornerNone);
      graphics_fill_rect(ctx, GRect(TX(3), TY(74 + s_dy_gauge), TS(24), TS(14)), 0, GCornerNone);  // w24: also erase baked HR "120" 1-stroke x24-25, else it merges with 3k -> "3H" (Jay diff 2026-12-20)
      restore_speckles(ctx, 0, 117);  // label band texture (Jay 2026-12-20)
      static const char *labels[6] = {"0", "3k", "6k", "9k", "12k", "15k"};
      static const int centers[6] = {8, 20, 48, 80, 112, 148};
      // Jay-corrected static image 2026-12-20: 3k glyph x14-24,y78-86
      // (exactly 11px below the other top labels, same x as before).
      static const int label_y[6] = {88, 73, 62, 62, 62, 62};
      graphics_context_set_text_color(ctx, GColorWhite);
      // Jay 2026-12-20: erase the lower-left "0" (glyph x6-11,y93-101).
      // No cover rect: background.png has no baked glyph there, so not
      // drawing it restores the original background incl. its dark-green
      // speckle pixels (10 in x3-14,y90-104) pixel-for-pixel.
      for (int i = 1; i < 6; i++) {
        graphics_draw_text(ctx, labels[i],
                           fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
                           GRect(TX(centers[i] - 17), TY(label_y[i] + s_dy_gauge), TS(34), TS(14)),
                           GTextOverflowModeFill, GTextAlignmentCenter, NULL);
      }
    }
    draw_steps_pointer(ctx, s_anim_active
        ? s_anim_permille * 15 + (s_anim_settling ? s_jitter_offset * 10 : 0)
        : clamped + s_jitter_offset * 10);  // tips at label centres, 0=(0,100)
    // cover "bpm" label with gauge-area base color; steps in two lines
    // like Round 2 (value above STEPS), right edge 5px clear of the
    // border line so 5-digit counts never touch/overflow it.
    RGB gb = GAUGE_STYLES[clamp_idx(s_theme_gauge)][0];
    graphics_context_set_fill_color(ctx, GColorFromRGB(gb.r, gb.g, gb.b));
    graphics_fill_rect(ctx, GRect(TX(143), TY(84 + s_dy_gauge), TS(50), TS(27)), 0, GCornerNone);
    restore_speckles(ctx, 117, 162);  // STEPS area texture (Jay 2026-12-20)
    char sbuf[16];
    snprintf(sbuf, sizeof(sbuf), "%d", display_steps_num());
    graphics_context_set_text_color(ctx, GColorWhite);
    graphics_draw_text(ctx, sbuf, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                       GRect(TX(143), TY(84 + s_dy_gauge), TS(50), TS(18)),
                       GTextOverflowModeFill, GTextAlignmentRight, NULL);
    graphics_draw_text(ctx, "STEPS", fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
                       GRect(TX(143), TY(100 + s_dy_gauge), TS(50), TS(14)),
                       GTextOverflowModeFill, GTextAlignmentRight, NULL);
  } else {
    draw_pointer(ctx, s_anim_active
        ? 400 + s_anim_permille * 8 / 5 + (s_anim_settling ? s_jitter_offset : 0)
        : s_hr * 10 + s_jitter_offset);
    // Jay 2026-12-20: precise HR number above BPM, same two-line layout
    // and position as steps mode (value Gothic 18 right-aligned over the
    // label Gothic 14, right edge 5px clear of the border). The baked
    // lowercase "bpm" (x157-184,y102-110) is covered and redrawn as BPM
    // so value/label positions are identical when switching modes.
    // Number shows s_hr without jitter offset (exact reading).
    RGB gb = GAUGE_STYLES[clamp_idx(s_theme_gauge)][0];
    graphics_context_set_fill_color(ctx, GColorFromRGB(gb.r, gb.g, gb.b));
    graphics_fill_rect(ctx, GRect(TX(143), TY(84 + s_dy_gauge), TS(50), TS(27)), 0, GCornerNone);
    restore_speckles(ctx, 117, 162);  // same area as STEPS: texture, not flat
    char hbuf[16];
    snprintf(hbuf, sizeof(hbuf), "%d", display_hr_num());
    graphics_context_set_text_color(ctx, GColorWhite);
    graphics_draw_text(ctx, hbuf, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                       GRect(TX(143), TY(84 + s_dy_gauge), TS(50), TS(18)),
                       GTextOverflowModeFill, GTextAlignmentRight, NULL);
    graphics_draw_text(ctx, "BPM", fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
                       GRect(TX(143), TY(100 + s_dy_gauge), TS(50), TS(14)),
                       GTextOverflowModeFill, GTextAlignmentRight, NULL);
  }

  // Fuel needle spans GAUGE (tip y130-138) and LOW (pivot y170).
  if (bands & (BAND_GAUGE | BAND_LOW)) {
    int32_t fangle = TRIG_MAX_ANGLE * (-38 + 76 * s_battery / 100) / 360;
    int fx1 = 158 + 40 * sin_lookup(fangle) / TRIG_MAX_RATIO;
    int fy1 = 170 + s_dy_fuel - 40 * cos_lookup(fangle) / TRIG_MAX_RATIO;
    graphics_context_set_stroke_color(ctx, GColorRed);
    graphics_context_set_stroke_width(ctx, TS(3));
    graphics_draw_line(ctx, GPoint(TX(158), TY(170 + s_dy_fuel)), GPoint(TX(fx1), TY(fy1)));
  }
  if (bands & (BAND_GAUGE | BAND_LOW)) draw_time_lcd(ctx, TX(6), TY(138 + s_dy_time));
  if (bands & BAND_GAUGE) draw_bt(ctx);

  if (!s_obstructed && (bands & BAND_LOGO) && s_logo_text[0]) {
    // Fully cover the HONDA logo (actual glyphs x102-181, y197-208) with a
    // generous plate matching the Honda-area background theme color.
    RGB hb = HONDA_BG[clamp_idx(s_theme_honda)];
    graphics_context_set_fill_color(ctx, GColorFromRGB(hb.r, hb.g, hb.b));
    graphics_fill_rect(ctx, GRect(TX(98), TY(182), TS(99), TS(43)), 0, GCornerNone);
    graphics_context_set_text_color(ctx, GColorBlack);
#ifdef PBL_PLATFORM_GABBRO
    GFont logo_font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
#else
    GFont logo_font = fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);
#endif
    graphics_draw_text(ctx, s_logo_text, logo_font,
                       GRect(TX(98), TY(190), TS(99), TS(28)),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
  }
  if (s_obstructed) {
    // 3px frame line flush with peek top (region4定版): y166-168 at
    // unob_h 169. Other peek heights (51px medium/small -> 177) keep
    // the定版 top layout and move only this closing line to the edge.
    RGB fc = FRAME_COLORS[clamp_idx(s_theme_frame)];
    graphics_context_set_fill_color(ctx, GColorFromRGB(fc.r, fc.g, fc.b));
    int by = s_unob_h - 3;
    if (by < 0) by = 0;
    graphics_fill_rect(ctx, GRect(TX(0), by, TS(200), TS(3)), 0, GCornerNone);
  }
}

static void focus_handler(bool in_focus) {
  if (in_focus) {
    mark_dirty_bands(BAND_FULL);  // popup may have covered the face
    if (s_cfg_src == 0) start_blink();
  }
}
static void unobstructed_change(AnimationProgress progress, void *context) {
  GRect area = layer_get_unobstructed_bounds(s_canvas);
  s_unob_h = area.size.h;
  s_obstructed = area.size.h < layer_get_bounds(s_canvas).size.h - 20;
  if (s_obstructed) anim_stop();
  mark_dirty_bands(BAND_FULL);
}
static void health_update(int force_bands);
static void tick_handler(struct tm *tm, TimeUnits units) {
  // Minute changed: clock (LOW) redraws; date displays (TOP) refresh
  // for midnight rollover. BT disconnect events can be missed, so
  // peek once a minute here (draw_bt no longer runs every tick).
#ifdef PBL_PLATFORM_GABBRO
  int bands = BAND_GAUGE | BAND_LOW;  // gabbro clock spans both bands
  if (s_top_mode == 0 || s_top_mode == 2) bands |= BAND_TOP;
#else
  int bands = BAND_LOW;
  if (s_top_mode == 2) bands |= BAND_TOP;
#endif
  bool live = connection_service_peek_pebble_app_connection();
  if (live != s_bt_connected) { s_bt_connected = live; bands |= BAND_GAUGE; }
  health_update(bands);
}
static void battery_handler(BatteryChargeState state) {
  if (state.charge_percent == s_battery && s_canvas) return;
  s_battery = state.charge_percent;
  mark_dirty_bands(BAND_GAUGE | BAND_LOW);  // fuel needle spans both
}
// Jay 2026-12-20: Zone must not sit at --. peek_current_value only
// returns a filtered HR at most ~15 min old (0 after that), and the
// persisted last value only exists after this version has seen one
// live reading -- so a fresh install showed -- indefinitely at rest
// (system sampling slows when idle). The watch itself caches bpm in
// minute history: seed Zone (and the gauge) from the most recent
// cached minute record, then keep it as the persisted last value.
static int cached_hr_from_history(void) {
  static HealthMinuteData rec[240];  // last 4 hours, minute by minute
  time_t end = time(NULL);
  time_t start = end - 240 * 60;
  uint32_t n = health_service_get_minute_history(rec, 240, &start, &end);
  for (int i = (int)n - 1; i >= 0; i--) {
    if (!rec[i].is_invalid && rec[i].heart_rate_bpm > 0)
      return rec[i].heart_rate_bpm;
  }
  return 0;
}
static void health_handler(HealthEventType event, void *ctx) { health_update(0); }
// Power (Jay 2026-12-21, no feature cut): query only the metrics the
// current layout displays, redraw only when a displayed value changed,
// throttle the history scan and the last-HR flash write.
static void health_update(int force_bands) {
  int lm = s_left_mode, rm = resolved_right_mode();
  bool need_steps = (s_speed_src == 1) || lm >= 4 || rm >= 4;
  bool need_hr = (s_speed_src == 0) || lm == 3 || rm == 3;
  int bands = force_bands;
  if (need_steps) {
    HealthValue steps = health_service_sum_today(HealthMetricStepCount);
    if (steps >= 0 && (int)steps != s_steps) {
      // Redraw if the needle/number (steps speed source) or a tile
      // bucket (% value, k text, progress fill) actually changes.
      if (s_speed_src == 1) bands |= BAND_GAUGE;  // needle + number
      if (lm >= 4 || rm >= 4) {
        int goal = s_step_goal > 0 ? s_step_goal : 10000;
        int old_pct = s_steps * 100 / goal, new_pct = (int)steps * 100 / goal;
        if (old_pct != new_pct) bands |= BAND_TOP;  // % / progress tile
        if ((lm == 5 || rm == 5) && (s_steps < 1000 || s_steps / 100 != (int)steps / 100)) bands |= BAND_TOP;  // k text
      }
      s_steps = (int)steps;
    }
  }
  if (need_hr) {
    HealthValue v = health_service_peek_current_value(HealthMetricHeartRateBPM);
    if (v <= 0 && !s_hr_ever) {
      static time_t last_scan = 0;
      time_t now_s = time(NULL);
      if (last_scan == 0 || now_s - last_scan >= 900) {
        last_scan = now_s;
        v = cached_hr_from_history();
      }
    }
    if (v > 0 && ((int)v != s_hr || !s_hr_ever)) {
      bool first = !s_hr_ever;
      int old_zone = s_max_hr > 0 ? s_hr * 100 / s_max_hr : 0;
      int new_zone = s_max_hr > 0 ? (int)v * 100 / s_max_hr : 0;
      // Persist on first reading, zone change, or every 5 minutes.
      static time_t last_persist = 0;
      time_t now_s = time(NULL);
      if (first || old_zone / 10 != new_zone / 10 || now_s - last_persist >= 300) {
        persist_write_int(PERSIST_LAST_HR, (int)v);
        last_persist = now_s;
      }
      s_hr = (int)v; s_hr_ever = true; s_hr_last_time = now_s;
      // Redraw bands: HR needle/number (GAUGE), first reading or
      // zone bucket change (TOP tile); same-zone HR wiggle needs no
      // redraw when the speed source is steps.
      if (s_speed_src == 0) bands |= BAND_GAUGE;
      if (first || old_zone / 10 != new_zone / 10) bands |= BAND_TOP;
    }
  }
  if (bands && s_canvas) mark_dirty_bands(bands);
}

static void inbox_received(DictionaryIterator *iter, void *context) {
  Tuple *t;
  bool settings_changed = false;
  if ((t = dict_find(iter, MESSAGE_KEY_blink)))    { s_cfg_blink = t->value->int32; settings_changed = true; }
  if ((t = dict_find(iter, MESSAGE_KEY_delay)))    { s_cfg_delay = t->value->int32; settings_changed = true; }
  if ((t = dict_find(iter, MESSAGE_KEY_count)))    { s_cfg_count = t->value->int32; settings_changed = true; }
  if ((t = dict_find(iter, MESSAGE_KEY_pattern)))  { s_cfg_pattern = t->value->int32; settings_changed = true; }
  if ((t = dict_find(iter, MESSAGE_KEY_src)))      { s_cfg_src = t->value->int32; settings_changed = true; }
  if ((t = dict_find(iter, MESSAGE_KEY_themeInd)))    { s_theme_ind = t->value->int32; settings_changed = true; }
  if ((t = dict_find(iter, MESSAGE_KEY_themeFrame)))  { s_theme_frame = t->value->int32; settings_changed = true; }
  if ((t = dict_find(iter, MESSAGE_KEY_themeGauge)))  { s_theme_gauge = t->value->int32; settings_changed = true; }
  if ((t = dict_find(iter, MESSAGE_KEY_themeStripe))) { s_theme_stripe = t->value->int32; settings_changed = true; }
  if ((t = dict_find(iter, MESSAGE_KEY_themeHonda)))  { s_theme_honda = t->value->int32; settings_changed = true; }
  if ((t = dict_find(iter, MESSAGE_KEY_themeClock)))  { s_theme_clock = t->value->int32; settings_changed = true; }
  if ((t = dict_find(iter, MESSAGE_KEY_speedSrc)))    { s_speed_src = t->value->int32 ? 1 : 0; settings_changed = true; }
  if ((t = dict_find(iter, MESSAGE_KEY_logoText))) {
    strncpy(s_logo_text, t->value->cstring, sizeof(s_logo_text) - 1);
    s_logo_text[sizeof(s_logo_text) - 1] = '\0';
    settings_changed = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_hourFmt))) { s_hour_fmt = t->value->int32; settings_changed = true; }
  if ((t = dict_find(iter, MESSAGE_KEY_btIcon))) { s_cfg_bt = t->value->int32 ? 1 : 0; settings_changed = true; }
  if ((t = dict_find(iter, MESSAGE_KEY_jitter))) { s_cfg_jitter = t->value->int32 ? 1 : 0; if (!s_cfg_jitter) jitter_stop(); settings_changed = true; }
  if ((t = dict_find(iter, MESSAGE_KEY_startupAnim))) {
    int v = t->value->int32 ? 1 : 0;
    if (v && !s_cfg_startup_anim) { s_cfg_startup_anim = 1; anim_start(false); }  // off->on previews the sweep
    else { s_cfg_startup_anim = v; if (!v) anim_stop(); }
    settings_changed = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_startupAnimWake))) {
    s_cfg_anim_wake = t->value->int32 ? 1 : 0;
    settings_changed = true;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_topMode))) {
    s_top_mode = t->value->int32; if (s_top_mode < 0 || s_top_mode > 2) s_top_mode = 0;
    settings_changed = true;
  }
  // Weather plugin interface (source lands later): temp Celsius x10
  // (9999 = no data), condition code per s_weather_cond comment.
  if ((t = dict_find(iter, MESSAGE_KEY_weatherTemp))) { s_weather_temp_x10 = t->value->int32; settings_changed = true; }
  if ((t = dict_find(iter, MESSAGE_KEY_weatherCond))) { s_weather_cond = t->value->int32; settings_changed = true; }
  if ((t = dict_find(iter, MESSAGE_KEY_weatherUnit))) { s_weather_unit = t->value->int32 ? 1 : 0; settings_changed = true; }
  if ((t = dict_find(iter, MESSAGE_KEY_stepsRightMode))) { s_steps_right_mode = t->value->int32 ? 1 : 0; settings_changed = true; }
  if ((t = dict_find(iter, MESSAGE_KEY_leftMode))) { s_left_mode = t->value->int32; if (s_left_mode < 0 || s_left_mode > 5) s_left_mode = 2; settings_changed = true; }
  if ((t = dict_find(iter, MESSAGE_KEY_rightMode))) { s_right_mode = t->value->int32; if (s_right_mode < -1 || s_right_mode > 5) s_right_mode = -1; settings_changed = true; }
  if ((t = dict_find(iter, MESSAGE_KEY_stepGoal))) { s_step_goal = t->value->int32; if (s_step_goal < 1000) s_step_goal = 1000; if (s_step_goal > 30000) s_step_goal = 30000; settings_changed = true; }
  if ((t = dict_find(iter, MESSAGE_KEY_maxHr))) { s_max_hr = t->value->int32; if (s_max_hr < 150) s_max_hr = 150; if (s_max_hr > 220) s_max_hr = 220; settings_changed = true; }
  APP_LOG(APP_LOG_LEVEL_INFO, "inbox changed=%d speedSrc=%d clock=%d hourFmt=%d", settings_changed, s_speed_src, s_theme_clock, s_hour_fmt);
  if (settings_changed) {
    save_settings();
    mark_dirty_bands(BAND_FULL);  // settings can touch any band
  }
  if (dict_find(iter, MESSAGE_KEY_notify) && s_cfg_src == 1) {
    start_blink();
  }
}

static void window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  s_bg = gbitmap_create_with_resource(RESOURCE_ID_IMAGE_BACKGROUND);
  s_bg_notify = gbitmap_create_with_resource(RESOURCE_ID_IMAGE_BACKGROUND_NOTIFY);
  for (int b = 0; b < 4; b++)
    s_bg_band[b] = gbitmap_create_as_sub_bitmap(s_bg, BAND_RECTS[b]);
  s_canvas = layer_create(layer_get_bounds(root));
  s_unob_h = layer_get_unobstructed_bounds(s_canvas).size.h;
  s_obstructed = s_unob_h < layer_get_bounds(s_canvas).size.h - 20;
  layer_set_update_proc(s_canvas, canvas_update);
  layer_add_child(root, s_canvas);
  battery_handler(battery_state_service_peek());
  health_update(0);  // initial FULL already marked
  anim_start(false);  // startup self-test sweep if enabled
}
static void window_unload(Window *window) {
  anim_stop();
  jitter_stop();
  layer_destroy(s_canvas);
  for (int b = 0; b < 4; b++) gbitmap_destroy(s_bg_band[b]);
  gbitmap_destroy(s_bg_notify);
  gbitmap_destroy(s_bg);
}
int main(void) {
  load_settings();
  s_window = window_create();
  // Regional redraw: the root layer must not fill the window
  // background (default white) every render, or it would erase the
  // retained framebuffer outside the changed band and expand the
  // dirty rect to full screen.
  window_set_background_color(s_window, GColorClear);
  window_set_window_handlers(s_window, (WindowHandlers){.load = window_load, .unload = window_unload});
  window_stack_push(s_window, true);
  tick_timer_service_subscribe(MINUTE_UNIT, tick_handler);
  battery_state_service_subscribe(battery_handler);
  s_bt_connected = connection_service_peek_pebble_app_connection();
  connection_service_subscribe((ConnectionHandlers){
    .pebble_app_connection_handler = bt_handler,
    .pebblekit_connection_handler = bt_kit_handler});
  health_service_events_subscribe(health_handler, NULL);
  app_focus_service_subscribe(focus_handler);
  backlight_service_subscribe(backlight_handler);
  unobstructed_area_service_subscribe((UnobstructedAreaHandlers){.change = unobstructed_change}, NULL);
  app_message_register_inbox_received(inbox_received);
  app_message_open(1024, 64);
  app_event_loop();
  window_destroy(s_window);
}
