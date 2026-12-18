#include <pebble.h>

// Honda Speedometer v0.12.3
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
static int s_hr = 72;
static int s_steps = 0;
static int s_battery = 100;
static bool s_obstructed = false;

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
#ifdef PBL_PLATFORM_GABBRO
static int s_speed_src = 1;    // 0 heart rate, 1 steps (gabbro default steps)
#else
static int s_speed_src = 0;    // 0 heart rate, 1 steps (emery default HR)
#endif

enum {
  PERSIST_BLINK = 1, PERSIST_DELAY, PERSIST_COUNT, PERSIST_PATTERN, PERSIST_SRC,
  PERSIST_T_IND, PERSIST_T_FRAME, PERSIST_T_GAUGE, PERSIST_T_STRIPE, PERSIST_T_HONDA, PERSIST_T_CLOCK, PERSIST_SPEED_SRC, PERSIST_LOGO_TEXT, PERSIST_HOUR_FMT, PERSIST_BT, PERSIST_JITTER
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
}
static void save_settings(void) {
  persist_write_int(PERSIST_BLINK, s_cfg_blink);
  persist_write_int(PERSIST_DELAY, s_cfg_delay);
  persist_write_int(PERSIST_COUNT, s_cfg_count);
  persist_write_int(PERSIST_PATTERN, s_cfg_pattern);
  persist_write_int(PERSIST_SRC, s_cfg_src);
  persist_write_int(PERSIST_T_IND, s_theme_ind);
  persist_write_int(PERSIST_T_FRAME, s_theme_frame);
  persist_write_int(PERSIST_T_GAUGE, s_theme_gauge);
  persist_write_int(PERSIST_T_STRIPE, s_theme_stripe);
  persist_write_int(PERSIST_T_HONDA, s_theme_honda);
  persist_write_int(PERSIST_T_CLOCK, s_theme_clock);
  persist_write_int(PERSIST_SPEED_SRC, s_speed_src);
  persist_write_string(PERSIST_LOGO_TEXT, s_logo_text);
  persist_write_int(PERSIST_HOUR_FMT, s_hour_fmt);
  persist_write_int(PERSIST_BT, s_cfg_bt);
  persist_write_int(PERSIST_JITTER, s_cfg_jitter);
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
static void apply_theme(GContext *ctx) {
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
    GBitmapDataRowInfo info = gbitmap_get_data_row_info(fb, y);
    uint8_t *row = info.data;
    for (int x = info.min_x; x <= info.max_x; x++) {
      int ddx = x - 130, ddy = y - 130;
      int dist2 = ddx * ddx + ddy * ddy;
      uint8_t px = row[x];
      bool is_divider = (y >= 66 && y <= 69) || (y >= 193 && y <= 196);
      if (px == GOLD) {
        if (is_divider || dist2 > 124 * 124) row[x] = frame_c;
        else if (y > 196) row[x] = stripe_c;
      } else if (y < 66 && dist2 < 124 * 124) {
        if (px == NAVY) row[x] = ind_base;
        else if (px == BLACK) row[x] = ind_acc;
      } else if (y >= 70 && y <= 192 && dist2 < 124 * 124) {
        if (px == BLACK) row[x] = gau_base;
        else if (px == DGREEN) row[x] = gau_acc;
      } else if (y > 196 && px == WHITE) {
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
    int dy = (y - OY) * 100 / SC;
    if (dy < 0 || dy >= 228) continue;
    GBitmapDataRowInfo info = gbitmap_get_data_row_info(fb, y);
    uint8_t *row = info.data;
    for (int x = info.min_x; x <= info.max_x; x++) {
      int dx = (x - OX) * 100 / SC;
      if (dx < 0 || dx >= 200) continue;
      uint8_t px = row[x];
      bool is_frame = (dy < 3 || dy > 224 || dx < 3 || dx > 196 ||
                       (dy >= 49 && dy <= 51) || (dy >= 179 && dy <= 181));
      if (px == GOLD) {
        if (is_frame) row[x] = frame_c;
        else if (dy > 181) row[x] = stripe_c;
      } else if (dy >= 3 && dy <= 48 && dx >= 3 && dx <= 196) {
        if (px == BLACK) row[x] = ind_base;
        else if (px == NAVY) row[x] = ind_acc;
      } else if (dy >= 52 && dy <= 178 && dx >= 3 && dx <= 196) {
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


// Exact turn-signal lamp masks extracted pixel-by-pixel from background.png
// (orange trapezoid + grey outline, rows y17-37). Blink off-phase paints
// ONLY these spans with the indicator-area base color, so the black shape
// is the lamp trapezoid itself, not a rectangle. {y, x_start, x_end}
#ifdef PBL_PLATFORM_GABBRO
// gabbro masks: exact spans honda-round2-turnadapt-y60-masks.json (bottom y=60)
static const int16_t LAMP_L[][3] = {{40,57,60},{41,47,60},{42,43,60},{43,43,60},{44,42,60},{45,41,60},{46,40,60},{47,40,60},{48,39,60},{49,38,60},{50,37,60},{51,37,60},{52,37,60},{53,36,60},{54,36,60},{55,36,60},{56,35,60},{57,35,60},{58,35,60},{59,35,60},{60,35,60}};
static const int16_t LAMP_R[][3] = {{40,199,202},{41,199,212},{42,199,216},{43,199,216},{44,199,217},{45,199,218},{46,199,219},{47,199,219},{48,199,220},{49,199,221},{50,199,222},{51,199,222},{52,199,222},{53,199,223},{54,199,223},{55,199,223},{56,199,224},{57,199,224},{58,199,224},{59,199,224},{60,199,224}};
#else
static const int16_t LAMP_L[][3] = {{17,27,35},{18,17,35},{19,14,35},{20,14,35},{21,14,35},{22,13,35},{23,13,35},{24,13,35},{25,13,35},{26,12,35},{27,12,35},{28,12,35},{29,12,35},{30,11,35},{31,11,35},{32,11,35},{33,10,35},{34,10,35},{35,10,35},{36,10,35},{37,10,35}};
static const int16_t LAMP_R[][3] = {{17,165,175},{18,165,183},{19,165,185},{20,165,186},{21,165,186},{22,165,186},{23,165,186},{24,165,187},{25,165,187},{26,165,187},{27,165,188},{28,165,188},{29,165,188},{30,165,188},{31,165,189},{32,165,189},{33,165,189},{34,165,190},{35,165,190},{36,165,190},{37,166,190}};

#endif
static void draw_lamp_off(GContext *ctx, const int16_t spans[][3], int n) {
  RGB base = IND_STYLES[clamp_idx(s_theme_ind)][0];
#ifdef PBL_PLATFORM_GABBRO
  if (s_theme_ind == 0) base = (RGB){0,0,85};  // native deep-blue indicator bg
#endif
  graphics_context_set_fill_color(ctx, GColorFromRGB(base.r, base.g, base.b));
  for (int i = 0; i < n; i++) {
    int y = spans[i][0], x0 = spans[i][1], x1 = spans[i][2];
#ifdef PBL_PLATFORM_GABBRO
    int px0 = x0, px1 = x1 + 1;
    int py0 = y, py1 = y + 1;
#else
    int px0 = TX(x0), px1 = TX(x1 + 1);
    int py0 = TY(y), py1 = TY(y + 1);
#endif
    graphics_fill_rect(ctx, GRect(px0, py0, px1 - px0 > 0 ? px1 - px0 : 1,
                                  py1 - py0 > 0 ? py1 - py0 : 1), 0, GCornerNone);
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
    layer_mark_dirty(s_canvas);
    s_blink_timer = app_timer_register(300, blink_cb, NULL);
  } else {
    // back on; one off-phase consumed
    s_blink_off_phase = false;
    s_blink_remaining--;
    if (s_cfg_pattern == 1) s_blink_side ^= 1;
    layer_mark_dirty(s_canvas);
    if (s_blink_remaining > 0) {
      s_blink_timer = app_timer_register(300, blink_cb, NULL);
    }
  }
}

// ---- Pointer jitter on backlight-on (wrist raise / button) ----
// Jay 2026-12-18: tremble 1-2 degrees for 10 seconds while backlight is on.
// Offset unit = 0.1 bpm (steps mode: 1 unit = 10 steps). Peak +/-2.5 bpm
// is ~1.1-2.0 degrees of needle travel on both dials (measured from the
// calibration tip angles). 125ms/frame x 80 frames = 10s, then settle at 0.
// Backlight off stops it immediately (invisible anyway, saves redraws).
static AppTimer *s_jitter_timer = NULL;
static int s_jitter_offset = 0;  // in 0.1 bpm units
static int s_jitter_frame = 0;
static const int JITTER_SEQ[] = {18, 25, 18, 0, -18, -25, -18, 0};
#define JITTER_SEQ_LEN 8
#define JITTER_FRAMES 80
#define JITTER_FRAME_MS 125
static void jitter_stop(void) {
  if (s_jitter_timer) { app_timer_cancel(s_jitter_timer); s_jitter_timer = NULL; }
  if (s_jitter_offset != 0) { s_jitter_offset = 0; if (s_canvas) layer_mark_dirty(s_canvas); }
}
static void jitter_cb(void *data) {
  s_jitter_timer = NULL;
  s_jitter_frame++;
  if (s_jitter_frame >= JITTER_FRAMES) { s_jitter_offset = 0; layer_mark_dirty(s_canvas); return; }
  s_jitter_offset = JITTER_SEQ[s_jitter_frame % JITTER_SEQ_LEN];
  layer_mark_dirty(s_canvas);
  s_jitter_timer = app_timer_register(JITTER_FRAME_MS, jitter_cb, NULL);
}
static void backlight_handler(bool on) {
  if (!on) { jitter_stop(); return; }
  if (!s_cfg_jitter || s_obstructed || s_jitter_timer) return;
  s_jitter_frame = 0;
  s_jitter_offset = JITTER_SEQ[0];
  layer_mark_dirty(s_canvas);
  s_jitter_timer = app_timer_register(JITTER_FRAME_MS, jitter_cb, NULL);
}


// Bluetooth icon: exact pixel spans of Jay's final 16x21 image
// (blue ellipse + white rune, unaltered). {y,x_start,x_end,white?}
static const int8_t BT_SPANS[][4] = {{0,6,9,0},{1,4,11,0},{2,3,6,0},{2,7,8,1},{2,9,12,0},{3,2,6,0},{3,7,9,1},{3,10,13,0},{4,2,6,0},{4,7,10,1},{4,11,13,0},{5,1,3,0},{5,4,4,1},{5,5,6,0},{5,7,11,1},{5,12,14,0},{6,1,2,0},{6,3,5,1},{6,6,6,0},{6,7,8,1},{6,9,9,0},{6,10,12,1},{6,13,14,0},{7,0,3,0},{7,4,8,1},{7,9,10,0},{7,11,13,1},{7,14,15,0},{8,0,4,0},{8,5,12,1},{8,13,15,0},{9,0,5,0},{9,6,10,1},{9,11,15,0},{10,0,6,0},{10,7,8,1},{10,9,15,0},{11,0,5,0},{11,6,10,1},{11,11,15,0},{12,0,4,0},{12,5,12,1},{12,13,15,0},{13,0,3,0},{13,4,8,1},{13,9,10,0},{13,11,13,1},{13,14,15,0},{14,1,2,0},{14,3,5,1},{14,6,6,0},{14,7,8,1},{14,9,9,0},{14,10,12,1},{14,13,14,0},{15,1,3,0},{15,4,4,1},{15,5,6,0},{15,7,11,1},{15,12,14,0},{16,2,6,0},{16,7,10,1},{16,11,13,0},{17,2,6,0},{17,7,9,1},{17,10,13,0},{18,3,6,0},{18,7,8,1},{18,9,12,0},{19,4,11,0},{20,6,9,0}};
static bool s_bt_connected = true;
static void draw_bt(GContext *ctx) {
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
    int py0 = TY(56 + y), py1 = TY(56 + y + 1);
#endif
    graphics_fill_rect(ctx, GRect(px0, py0, px1-px0 > 0 ? px1-px0 : 1, py1-py0 > 0 ? py1-py0 : 1), 0, GCornerNone);
  }
}
static void bt_handler(bool connected) { s_bt_connected = connected; if (s_canvas) layer_mark_dirty(s_canvas); }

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
  int cx = 75, cy = 150;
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
  if (s_speed_src == 1) {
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

static void canvas_update(Layer *layer, GContext *ctx) {
  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_rect(ctx, layer_get_bounds(layer), 0, GCornerNone);
#ifdef PBL_PLATFORM_GABBRO
  graphics_draw_bitmap_in_rect(ctx, s_bg, GRect(0, 0, 260, 260));
#else
  graphics_draw_bitmap_in_rect(ctx, s_bg, GRect(TX(0), TY(0), TS(200), TS(228)));
#endif
  apply_theme(ctx);

  if (s_obstructed) {
#ifdef PBL_PLATFORM_GABBRO
    // Partial display: keep indicator zone + date + blink, centered time
    // in the visible gauge area, black dotted fill below.
    graphics_context_set_fill_color(ctx, GColorBlack);
    graphics_fill_rect(ctx, GRect(0, 70, 260, 190), 0, GCornerNone);
    graphics_context_set_fill_color(ctx, GColorDarkGreen);
    for (int yy = 76; yy < 256; yy += 6)
      for (int xx = 6; xx < 256; xx += 6) {
        int ddx = xx - 130, ddy = yy - 130;
        if (ddx * ddx + ddy * ddy < 124 * 124)
          graphics_fill_rect(ctx, GRect(xx, yy, 1, 1), 0, GCornerNone);
      }
    if (s_blink_off_phase) {
      if (s_cfg_pattern == 0 || s_blink_side == 0)
        draw_lamp_off(ctx, LAMP_L, (int)(sizeof(LAMP_L) / sizeof(LAMP_L[0])));
      if (s_cfg_pattern == 0 || s_blink_side == 1)
        draw_lamp_off(ctx, LAMP_R, (int)(sizeof(LAMP_R) / sizeof(LAMP_R[0])));
    }
    draw_gabbro_date(ctx);
    draw_time_lcd(ctx, 77, 82);
    RGB fc2 = FRAME_COLORS[clamp_idx(s_theme_frame)];
    graphics_context_set_fill_color(ctx, GColorFromRGB(fc2.r, fc2.g, fc2.b));
    graphics_fill_rect(ctx, GRect(0, 66, 260, 4), 0, GCornerNone);
    return;
#endif
    graphics_context_set_fill_color(ctx, GColorBlack);
    graphics_fill_rect(ctx, GRect(TX(3), TY(52), TS(194), TS(173)), 0, GCornerNone);
    graphics_context_set_fill_color(ctx, GColorDarkGreen);
    for (int yy = 56; yy < 224; yy += 6)
      for (int xx = 6; xx < 196; xx += 6)
        graphics_fill_rect(ctx, GRect(TX(xx), TY(yy), 1, 1), 0, GCornerNone);
    draw_time_lcd(ctx, TX(44), TY(65));
    RGB fc = FRAME_COLORS[clamp_idx(s_theme_frame)];
    graphics_context_set_fill_color(ctx, GColorFromRGB(fc.r, fc.g, fc.b));
    graphics_fill_rect(ctx, GRect(TX(0), TY(111), TS(200), TS(3)), 0, GCornerNone);
    return;
  }

  if (s_blink_off_phase) {
    if (s_cfg_pattern == 0 || s_blink_side == 0)
      draw_lamp_off(ctx, LAMP_L, (int)(sizeof(LAMP_L) / sizeof(LAMP_L[0])));
    if (s_cfg_pattern == 0 || s_blink_side == 1)
      draw_lamp_off(ctx, LAMP_R, (int)(sizeof(LAMP_R) / sizeof(LAMP_R[0])));
  }

#ifdef PBL_PLATFORM_GABBRO
  draw_gabbro_date(ctx);
  draw_gabbro_speed_pointer(ctx);
  // numeric value above baked STEPS label (or BPM if HR selected)
  {
    RGB gb = GAUGE_STYLES[clamp_idx(s_theme_gauge)][0];
    char vbuf[16];
    if (s_speed_src == 1) {
      snprintf(vbuf, sizeof(vbuf), "%d", s_steps);
    } else {
      graphics_context_set_fill_color(ctx, GColorFromRGB(gb.r, gb.g, gb.b));
      graphics_fill_rect(ctx, GRect(195, 119, 42, 12), 0, GCornerNone);
      graphics_context_set_text_color(ctx, GColorWhite);
      graphics_draw_text(ctx, "BPM", fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
                         GRect(195, 117, 42, 16), GTextOverflowModeFill,
                         GTextAlignmentCenter, NULL);
      snprintf(vbuf, sizeof(vbuf), "%d", s_hr);
    }
    graphics_context_set_text_color(ctx, GColorWhite);
    graphics_draw_text(ctx, vbuf, fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
                       GRect(190, 104, 52, 16), GTextOverflowModeFill,
                       GTextAlignmentCenter, NULL);  // above STEPS label
  }
  // fuel = battery, linear tip interpolation 0% (169,140) -> 100% (228,140)
  {
    int batt = s_battery < 0 ? 0 : (s_battery > 100 ? 100 : s_battery);
    int fx = 169 + (228 - 169) * batt / 100;
    graphics_context_set_stroke_color(ctx, GColorRed);
    graphics_context_set_stroke_width(ctx, 3);
    graphics_draw_line(ctx, GPoint(198, 183), GPoint(fx, 140));  // pivot hidden
  }
  draw_time_lcd(ctx, 32, 145);
  draw_bt(ctx);
  if (s_logo_text[0]) {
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
  return;
#endif
  if (s_speed_src == 1) {
    int clamped = s_steps < 0 ? 0 : (s_steps > 15000 ? 15000 : s_steps);
    draw_pointer(ctx, (40 + clamped * 160 / 15000) * 10 + s_jitter_offset);
    // cover "bpm" label with gauge-area base color, show actual steps
    RGB gb = GAUGE_STYLES[clamp_idx(s_theme_gauge)][0];
    graphics_context_set_fill_color(ctx, GColorFromRGB(gb.r, gb.g, gb.b));
    graphics_fill_rect(ctx, GRect(TX(148), TY(92), TS(50), TS(20)), 0, GCornerNone);
    char sbuf[16];
    snprintf(sbuf, sizeof(sbuf), "%d st", s_steps);
    graphics_context_set_text_color(ctx, GColorWhite);
    graphics_draw_text(ctx, sbuf, fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
                       GRect(TX(148), TY(92), TS(50), TS(20)),
                       GTextOverflowModeFill, GTextAlignmentRight, NULL);
  } else {
    draw_pointer(ctx, s_hr * 10 + s_jitter_offset);  // background carries "bpm" label
  }

  int32_t fangle = TRIG_MAX_ANGLE * (-38 + 76 * s_battery / 100) / 360;
  int fx1 = 158 + 40 * sin_lookup(fangle) / TRIG_MAX_RATIO;
  int fy1 = 170 - 40 * cos_lookup(fangle) / TRIG_MAX_RATIO;
  graphics_context_set_stroke_color(ctx, GColorRed);
  graphics_context_set_stroke_width(ctx, TS(3));
  graphics_draw_line(ctx, GPoint(TX(158), TY(170)), GPoint(TX(fx1), TY(fy1)));
  draw_time_lcd(ctx, TX(6), TY(138));
  draw_bt(ctx);

  if (s_logo_text[0]) {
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
}

static void focus_handler(bool in_focus) {
  if (in_focus && s_cfg_src == 0) start_blink();
}
static void unobstructed_change(AnimationProgress progress, void *context) {
  GRect area = layer_get_unobstructed_bounds(s_canvas);
  s_obstructed = area.size.h < layer_get_bounds(s_canvas).size.h - 20;
  layer_mark_dirty(s_canvas);
}
static void health_handler(HealthEventType event, void *ctx);
static void tick_handler(struct tm *tm, TimeUnits units) { health_handler(HealthEventMovementUpdate, NULL); }
static void battery_handler(BatteryChargeState state) {
  s_battery = state.charge_percent;
  layer_mark_dirty(s_canvas);
}
static void health_handler(HealthEventType event, void *ctx) {
  HealthValue steps = health_service_sum_today(HealthMetricStepCount);
  if (steps >= 0) s_steps = (int)steps;
  HealthValue v = health_service_peek_current_value(HealthMetricHeartRateBPM);
  if (v > 0) s_hr = (int)v;
  layer_mark_dirty(s_canvas);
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
  APP_LOG(APP_LOG_LEVEL_INFO, "inbox changed=%d speedSrc=%d clock=%d hourFmt=%d", settings_changed, s_speed_src, s_theme_clock, s_hour_fmt);
  if (settings_changed) {
    save_settings();
    layer_mark_dirty(s_canvas);
  }
  if (dict_find(iter, MESSAGE_KEY_notify) && s_cfg_src == 1) {
    start_blink();
  }
}

static void window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  s_bg = gbitmap_create_with_resource(RESOURCE_ID_IMAGE_BACKGROUND);
  s_canvas = layer_create(layer_get_bounds(root));
  layer_set_update_proc(s_canvas, canvas_update);
  layer_add_child(root, s_canvas);
  battery_handler(battery_state_service_peek());
  health_handler(HealthEventHeartRateUpdate, NULL);
}
static void window_unload(Window *window) {
  layer_destroy(s_canvas);
  gbitmap_destroy(s_bg);
}
int main(void) {
  load_settings();
  s_window = window_create();
  window_set_window_handlers(s_window, (WindowHandlers){.load = window_load, .unload = window_unload});
  window_stack_push(s_window, true);
  tick_timer_service_subscribe(MINUTE_UNIT, tick_handler);
  battery_state_service_subscribe(battery_handler);
  s_bt_connected = connection_service_peek_pebble_app_connection();
  connection_service_subscribe((ConnectionHandlers){.pebble_app_connection_handler = bt_handler});
  health_service_events_subscribe(health_handler, NULL);
  app_focus_service_subscribe(focus_handler);
  backlight_service_subscribe(backlight_handler);
  unobstructed_area_service_subscribe((UnobstructedAreaHandlers){.change = unobstructed_change}, NULL);
  app_message_register_inbox_received(inbox_received);
  app_message_open(1024, 64);
  app_event_loop();
  window_destroy(s_window);
}
