// RotaTune full-screen apps (v0.21.0 on): drawing surface, input, buttons and
// settings. Optional extra apps plug in through arcade_games.h when present.
#include <Arduino.h>
#include <Preferences.h>
#include <math.h>
#include "esp_heap_caps.h"
#include "arcade.h"
#include "arcade_internal.h"
#if ROTATUNE_HAS_GAMES
#include "arcade_games.h"
#endif
#include "lcd_bsp.h"

ArcadeCanvas Display;

// ===================================================================== canvas
static inline lv_color_t toLv(uint16_t c) {
  uint8_t r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
  return lv_color_make((uint8_t)((r << 3) | (r >> 2)), (uint8_t)((g << 2) | (g >> 4)), (uint8_t)((b << 3) | (b >> 2)));
}

bool ArcadeCanvas::begin() {
  if (_px) return true;
  _px = (lv_color_t *)heap_caps_malloc((size_t)ARCADE_W * ARCADE_H * sizeof(lv_color_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!_px) return false;
  memset(&_dsc, 0, sizeof(_dsc));
  _dsc.header.cf = LV_IMG_CF_TRUE_COLOR;
  _dsc.header.w = ARCADE_W;
  _dsc.header.h = ARCADE_H;
  _dsc.data_size = (uint32_t)ARCADE_W * ARCADE_H * sizeof(lv_color_t);
  _dsc.data = (const uint8_t *)_px;
  fillScreen(COLOR_BG);
  return true;
}

void ArcadeCanvas::markDirty(int x, int y, int w, int h) {
  if (_dirtyAll) return;
  int x2 = x + w - 1, y2 = y + h - 1;
  if (x < 0) x = 0;
  if (y < 0) y = 0;
  if (x2 >= ARCADE_W) x2 = ARCADE_W - 1;
  if (y2 >= ARCADE_H) y2 = ARCADE_H - 1;
  if (x > x2 || y > y2) return;
  for (int i = 0; i < _dirtyCount; ++i) {            // grow a rectangle it touches
    lv_area_t &a = _dirty[i];
    if (x <= a.x2 + 1 && x2 + 1 >= a.x1 && y <= a.y2 + 1 && y2 + 1 >= a.y1) {
      if (x < a.x1) a.x1 = x;
      if (y < a.y1) a.y1 = y;
      if (x2 > a.x2) a.x2 = x2;
      if (y2 > a.y2) a.y2 = y2;
      return;
    }
  }
  if (_dirtyCount == MAX_DIRTY) { _dirtyAll = true; return; }
  _dirty[_dirtyCount++] = { (lv_coord_t)x, (lv_coord_t)y, (lv_coord_t)x2, (lv_coord_t)y2 };
}

void ArcadeCanvas::fillScreen(uint16_t color) {
  if (!_px) return;
  lv_color_t c = toLv(color);
  for (int i = 0; i < ARCADE_W * ARCADE_H; ++i) _px[i] = c;
  _dirtyAll = true;
}

void ArcadeCanvas::fillRect(int x, int y, int w, int h, uint16_t color) {
  if (!_px || w <= 0 || h <= 0) return;
  int x1 = x < 0 ? 0 : x, y1 = y < 0 ? 0 : y;
  int x2 = x + w > ARCADE_W ? ARCADE_W : x + w, y2 = y + h > ARCADE_H ? ARCADE_H : y + h;
  if (x1 >= x2 || y1 >= y2) return;
  lv_color_t c = toLv(color);
  for (int yy = y1; yy < y2; ++yy) {
    lv_color_t *row = _px + (size_t)yy * ARCADE_W;
    for (int xx = x1; xx < x2; ++xx) row[xx] = c;
  }
  markDirty(x1, y1, x2 - x1, y2 - y1);
}

void ArcadeCanvas::drawRect(int x, int y, int w, int h, uint16_t color) {
  fillRect(x, y, w, 1, color);
  fillRect(x, y + h - 1, w, 1, color);
  fillRect(x, y, 1, h, color);
  fillRect(x + w - 1, y, 1, h, color);
}

void ArcadeCanvas::fillCircle(int cx, int cy, int r, uint16_t color) {
  for (int dy = -r; dy <= r; ++dy) {
    int half = (int)sqrtf((float)(r * r - dy * dy));
    fillRect(cx - half, cy + dy, 2 * half + 1, 1, color);
  }
}

static const lv_font_t *fontFor(uint8_t size) {
  switch (size) {
    case 1: return &lv_font_montserrat_14;
    case 2: return &lv_font_montserrat_18;
    case 3: return &lv_font_montserrat_24;
    default: return &lv_font_montserrat_28;   // 4, 5, and 6 (drawn twice the size)
  }
}
static int scaleFor(uint8_t size) { return size >= 6 ? 2 : 1; }   // v0.23.0

int ArcadeCanvas::textWidth(const char *s, uint8_t size) {
  const lv_font_t *f = fontFor(size);
  int w = 0;
  for (const char *p = s; *p; ++p) {
    lv_font_glyph_dsc_t g;
    uint32_t c = (unsigned char)*p < 0x80 ? (unsigned char)*p : '?';
    if (lv_font_get_glyph_dsc(f, &g, c, (unsigned char)p[1])) w += g.adv_w;
  }
  return w * scaleFor(size);
}

int ArcadeCanvas::textHeight(uint8_t size) { return fontFor(size)->line_height * scaleFor(size); }

// v0.23.0: one glyph pixel's coverage (0..255), 0 outside the glyph.
static uint32_t glyphAlpha(const uint8_t *bmp, const lv_font_glyph_dsc_t &g, int gx, int gy) {
  if (gx < 0 || gy < 0 || gx >= g.box_w || gy >= g.box_h) return 0;
  const uint32_t mask = (1u << g.bpp) - 1;
  uint32_t bit = ((uint32_t)gy * g.box_w + gx) * g.bpp;
  return ((bmp[bit >> 3] >> (8 - g.bpp - (bit & 7))) & mask) * 255 / mask;
}

int ArcadeCanvas::drawString(int x, int y, const char *s, uint16_t color, uint16_t bg, uint8_t size) {
  if (!_px) return 0;
  const lv_font_t *f = fontFor(size);
  const int sc = scaleFor(size);
  int width = textWidth(s, size);
  fillRect(x, y, width, f->line_height * sc, bg);
  uint8_t fr = (color >> 11) << 3, fg = ((color >> 5) & 0x3F) << 2, fb = (color & 0x1F) << 3;
  uint8_t br = (bg >> 11) << 3, bgc = ((bg >> 5) & 0x3F) << 2, bb = (bg & 0x1F) << 3;
  int pen = x;
  for (const char *p = s; *p; ++p) {
    uint32_t c = (unsigned char)*p < 0x80 ? (unsigned char)*p : '?';
    lv_font_glyph_dsc_t g;
    if (!lv_font_get_glyph_dsc(f, &g, c, (unsigned char)p[1])) continue;
    const uint8_t *bmp = lv_font_get_glyph_bitmap(f, c);
    if (bmp && g.box_w && g.box_h && sc == 2 && (g.bpp == 1 || g.bpp == 2 || g.bpp == 4 || g.bpp == 8)) {
      // v0.23.0: double size, smoothed (each output pixel blends 2 x 2 glyph pixels).
      int top = y + ((f->line_height - f->base_line) - g.box_h - g.ofs_y) * 2;
      int left = pen + g.ofs_x * 2;
      for (int oy = -1; oy < g.box_h * 2 + 1; ++oy)
        for (int ox = -1; ox < g.box_w * 2 + 1; ++ox) {
          int px = left + ox, py = top + oy;
          if (px < 0 || py < 0 || px >= ARCADE_W || py >= ARCADE_H) continue;
          // Sample at ((ox - 0.5) / 2): the two nearest glyph pixels in each direction.
          int gx0 = (ox - 1) >> 1, gy0 = (oy - 1) >> 1;
          int wx = (ox & 1) ? 1 : 3, wy = (oy & 1) ? 1 : 3;   // weight of the second pixel, in quarters
          uint32_t a = (glyphAlpha(bmp, g, gx0, gy0) * (4 - wx) * (4 - wy) + glyphAlpha(bmp, g, gx0 + 1, gy0) * wx * (4 - wy) +
                        glyphAlpha(bmp, g, gx0, gy0 + 1) * (4 - wx) * wy + glyphAlpha(bmp, g, gx0 + 1, gy0 + 1) * wx * wy) / 16;
          if (!a) continue;
          _px[(size_t)py * ARCADE_W + px] = lv_color_make((uint8_t)((fr * a + br * (255 - a)) / 255),
                                                          (uint8_t)((fg * a + bgc * (255 - a)) / 255),
                                                          (uint8_t)((fb * a + bb * (255 - a)) / 255));
        }
    } else if (bmp && g.box_w && g.box_h && (g.bpp == 1 || g.bpp == 2 || g.bpp == 4 || g.bpp == 8)) {
      int top = y + (f->line_height - f->base_line) - g.box_h - g.ofs_y;
      int left = pen + g.ofs_x;
      const uint32_t mask = (1u << g.bpp) - 1;
      uint32_t bit = 0;
      for (int gy = 0; gy < g.box_h; ++gy) {
        for (int gx = 0; gx < g.box_w; ++gx, bit += g.bpp) {
          uint32_t v = (bmp[bit >> 3] >> (8 - g.bpp - (bit & 7))) & mask;
          if (!v) continue;
          int px = left + gx, py = top + gy;
          if (px < 0 || py < 0 || px >= ARCADE_W || py >= ARCADE_H) continue;
          uint32_t a = v * 255 / mask;
          _px[(size_t)py * ARCADE_W + px] = lv_color_make((uint8_t)((fr * a + br * (255 - a)) / 255),
                                                          (uint8_t)((fg * a + bgc * (255 - a)) / 255),
                                                          (uint8_t)((fb * a + bb * (255 - a)) / 255));
        }
      }
    }
    pen += g.adv_w * sc;
  }
  return width;
}

void ArcadeCanvas::drawCenteredStringAt(int cx, int y, const char *s, uint16_t color, uint16_t bg, uint8_t size) {
  drawString(cx - textWidth(s, size) / 2, y, s, color, bg, size);
}

void ArcadeCanvas::drawCenteredString(int y, const char *s, uint16_t color, uint16_t bg, uint8_t size) {
  drawCenteredStringAt(ARCADE_W / 2, y, s, color, bg, size);
}


// ---- v0.22.0: background copy, sprites
bool ArcadeCanvas::saveBackground() {
  if (!_px) return false;
  if (!_bg) {
    _bg = (lv_color_t *)heap_caps_malloc((size_t)ARCADE_W * ARCADE_H * sizeof(lv_color_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!_bg) return false;
  }
  memcpy(_bg, _px, (size_t)ARCADE_W * ARCADE_H * sizeof(lv_color_t));
  return true;
}

static bool clipRect(int &x, int &y, int &w, int &h) {
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  if (x + w > ARCADE_W) w = ARCADE_W - x;
  if (y + h > ARCADE_H) h = ARCADE_H - y;
  return w > 0 && h > 0;
}

void ArcadeCanvas::commitBackground(int x, int y, int w, int h) {
  if (!_px || !_bg || !clipRect(x, y, w, h)) return;
  for (int yy = y; yy < y + h; ++yy)
    memcpy(_bg + (size_t)yy * ARCADE_W + x, _px + (size_t)yy * ARCADE_W + x, (size_t)w * sizeof(lv_color_t));
}

void ArcadeCanvas::restoreRect(int x, int y, int w, int h) {
  if (!_px || !clipRect(x, y, w, h)) return;
  if (!_bg) { fillRect(x, y, w, h, COLOR_BG); return; }
  for (int yy = y; yy < y + h; ++yy)
    memcpy(_px + (size_t)yy * ARCADE_W + x, _bg + (size_t)yy * ARCADE_W + x, (size_t)w * sizeof(lv_color_t));
  markDirty(x, y, w, h);
}

// v0.22.2: part of a ring (a curved bar), drawn straight into the
// picture. angleDeg is the middle, halfDeg each side; pixels within
// edgeWidth of the inner radius get edge. Returns the box it covers.
ArcadeRect ArcadeCanvas::fillArc(int cx, int cy, float rIn, float rOut, float angleDeg, float halfDeg,
                                 uint16_t color, uint16_t edge, float edgeWidth) {
  const float k = 3.14159265f / 180.0f;
  float ux = cosf(angleDeg * k), uy = sinf(angleDeg * k), c = cosf(halfDeg * k), c2 = c * c;
  int x0 = cx - (int)rOut - 1, x1 = cx + (int)rOut + 1, y0 = cy - (int)rOut - 1, y1 = cy + (int)rOut + 1;
  // Narrow the box to the arc: corners of the arc at both radii, plus the
  // outermost points of the circle if the arc passes them.
  float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
  for (int i = 0; i <= 8; ++i) {
    float t = (angleDeg - halfDeg + i * halfDeg / 4) * k;
    for (int j = 0; j < 2; ++j) {
      float r = j ? rOut : rIn, x = cx + cosf(t) * r, y = cy + sinf(t) * r;
      if (x < minX) minX = x;
      if (x > maxX) maxX = x;
      if (y < minY) minY = y;
      if (y > maxY) maxY = y;
    }
  }
  x0 = (int)minX - 2; x1 = (int)maxX + 2; y0 = (int)minY - 2; y1 = (int)maxY + 2;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 >= ARCADE_W) x1 = ARCADE_W - 1;
  if (y1 >= ARCADE_H) y1 = ARCADE_H - 1;
  if (!_px || x0 > x1 || y0 > y1) return { 0, 0, 0, 0 };
  lv_color_t lc = toLv(color), le = toLv(edge);
  float in2 = rIn * rIn, out2 = rOut * rOut, e2 = (rIn + edgeWidth) * (rIn + edgeWidth);
  for (int y = y0; y <= y1; ++y) {
    float dy = y - cy + 0.5f;
    lv_color_t *row = _px + (size_t)y * ARCADE_W;
    for (int x = x0; x <= x1; ++x) {
      float dx = x - cx + 0.5f, d2 = dx * dx + dy * dy;
      if (d2 < in2 || d2 > out2) continue;
      float dot = dx * ux + dy * uy;                 // inside the angle range?
      if (dot <= 0 || dot * dot < d2 * c2) continue;
      row[x] = d2 < e2 ? le : lc;
    }
  }
  markDirty(x0, y0, x1 - x0 + 1, y1 - y0 + 1);
  return { (int16_t)x0, (int16_t)y0, (int16_t)(x1 - x0 + 1), (int16_t)(y1 - y0 + 1) };
}

void ArcadeCanvas::setPixel(int x, int y, uint16_t color) {
  if (!_px || x < 0 || y < 0 || x >= ARCADE_W || y >= ARCADE_H) return;
  _px[(size_t)y * ARCADE_W + x] = toLv(color);
  markDirty(x, y, 1, 1);
}

void ArcadeCanvas::drawSprite(const ArcadeSprite &s, int x, int y, int scale) {
  if (!_px) return;
  for (int r = 0; r < s.h; ++r) {
    const char *row = s.rows[r];
    for (int c = 0; c < s.w; ++c) {
      char k = row[c];
      if (k == '.' || k == 0) continue;
      const char *at = strchr(s.keys, k);
      if (!at) continue;
      lv_color_t col = toLv(s.colors[at - s.keys]);
      for (int dy = 0; dy < scale; ++dy) {
        int py = y + r * scale + dy;
        if (py < 0 || py >= ARCADE_H) continue;
        for (int dx = 0; dx < scale; ++dx) {
          int px = x + c * scale + dx;
          if (px >= 0 && px < ARCADE_W) _px[(size_t)py * ARCADE_W + px] = col;
        }
      }
    }
  }
  markDirty(x, y, s.w * scale, s.h * scale);
}

// v0.22.2: called with the LVGL lock already held (see arcadeLoop).
void ArcadeCanvas::flush(lv_obj_t *obj) {
  if (!obj || (!_dirtyAll && _dirtyCount == 0)) return;
  if (_dirtyAll) lv_obj_invalidate(obj);
  else for (int i = 0; i < _dirtyCount; ++i) lv_obj_invalidate_area(obj, &_dirty[i]);
  _dirtyAll = false;
  _dirtyCount = 0;
}

// ==================================================================== helpers
static lv_obj_t *currentImageObj = nullptr;
static Preferences arcadePrefs;


uint32_t arcadeLoadHighScore(const char *key) {
  arcadePrefs.begin("arcade", false);
  uint32_t v = arcadePrefs.getUInt(key, 0);
  arcadePrefs.end();
  return v;
}
void arcadeSaveHighScore(const char *key, uint32_t score) {
  arcadePrefs.begin("arcade", false);
  arcadePrefs.putUInt(key, score);
  arcadePrefs.end();
}
Difficulty arcadeLoadDifficulty(const char *key) {
  arcadePrefs.begin("arcade", false);
  uint8_t v = arcadePrefs.getUChar(key, DIFF_MEDIUM);
  arcadePrefs.end();
  return v <= DIFF_HARD ? (Difficulty)v : DIFF_MEDIUM;
}
void arcadeSaveDifficulty(const char *key, Difficulty d) {
  arcadePrefs.begin("arcade", false);
  arcadePrefs.putUChar(key, (uint8_t)d);
  arcadePrefs.end();
}

// Layout for the round 360 x 360 screen (every button stays inside the circle).
const ArcadeButton ARCADE_BACK_BUTTON   = { 135, 16, 90, 30 };
const ArcadeButton ARCADE_DIFF_BUTTONS[3] = { { 60, 104, 240, 36 }, { 60, 146, 240, 36 }, { 60, 188, 240, 36 } };
const ArcadeButton ARCADE_START_BUTTON  = { 90, 280, 180, 40 };
const ArcadeButton ARCADE_AGAIN_BUTTON  = { 80, 222, 200, 42 };
const ArcadeButton ARCADE_MENU_BUTTON   = { 100, 274, 160, 38 };

bool arcadeHit(const ArcadeButton &b, int x, int y) {
  return x >= b.x - 6 && x < b.x + b.w + 6 && y >= b.y - 4 && y < b.y + b.h + 4;
}

void arcadeDrawButton(const ArcadeButton &b, const char *label, uint16_t color, bool filled, uint8_t size) {
  uint16_t bg = filled ? color : COLOR_BG;
  uint16_t fg = filled ? COLOR_BG : color;
  Display.fillRect(b.x, b.y, b.w, b.h, bg);
  Display.drawRect(b.x, b.y, b.w, b.h, color);
  Display.drawRect(b.x + 1, b.y + 1, b.w - 2, b.h - 2, color);
  Display.drawCenteredStringAt(b.x + b.w / 2, b.y + (b.h - Display.textHeight(size)) / 2, label, fg, bg, size);
}

void arcadeDrawDifficultyButtons(Difficulty d, const char *easy, const char *medium, const char *hard) {
  arcadeDrawButton(ARCADE_DIFF_BUTTONS[0], easy, COLOR_TEXT_GREEN, d == DIFF_EASY);
  arcadeDrawButton(ARCADE_DIFF_BUTTONS[1], medium, COLOR_TEXT_AMBER, d == DIFF_MEDIUM);
  arcadeDrawButton(ARCADE_DIFF_BUTTONS[2], hard, COLOR_TEXT_RED, d == DIFF_HARD);
}

int arcadeDifficultyAt(int x, int y) {
  for (int i = 0; i < 3; ++i) if (arcadeHit(ARCADE_DIFF_BUTTONS[i], x, y)) return i;
  return -1;
}

// ============================================================ apps
static ArcadeGame *current = nullptr;               // the app on screen (nullptr = arcade menu)
static bool appMode = false;                        // an app opened on its own (weather)
static bool leaveRequested = false;

bool arcadeBegin() {
  if (!Display.begin()) return false;
#if ROTATUNE_HAS_GAMES
  arcadeHubBegin();
#endif
  return true;
}

bool arcadePausesMusic() {
#if ROTATUNE_HAS_GAMES
  return arcadeHubPausesMusic();
#else
  return false;
#endif
}

const lv_img_dsc_t *arcadeImage() { return Display.image(); }

// v0.23.0: open one app (the weather screen) straight away, without the menu.
void arcadeOpenApp(ArcadeGame *app) {
  appMode = true;
  current = app;
  leaveRequested = false;
  app->exitRequested = false;
  app->showStartScreen();
}

void arcadeSetCurrent(ArcadeGame *game) {
  appMode = false;
  current = game;
  leaveRequested = false;
  if (game) { game->exitRequested = false; game->showStartScreen(); }
}

void arcadeRequestLeave() { leaveRequested = true; }

// ====================================================================== input
// Touch events arrive from the LVGL task; a tiny queue hands them to loop().
enum TouchKind : uint8_t { T_PRESS, T_MOVE, T_RELEASE };
struct TouchEvent { TouchKind kind; int16_t x, y; };
static portMUX_TYPE touchMux = portMUX_INITIALIZER_UNLOCKED;
static TouchEvent touchQueue[16];
static volatile uint8_t touchHead = 0, touchTail = 0;
static int knobSteps = 0;

static void pushTouch(TouchKind k, int x, int y) {
  portENTER_CRITICAL(&touchMux);
  uint8_t next = (uint8_t)((touchHead + 1) % 16);
  if (k == T_MOVE && touchHead != touchTail) {        // keep only the latest move
    uint8_t last = (uint8_t)((touchHead + 15) % 16);
    if (touchQueue[last].kind == T_MOVE) { touchQueue[last].x = x; touchQueue[last].y = y; portEXIT_CRITICAL(&touchMux); return; }
  }
  if (next != touchTail) { touchQueue[touchHead] = { k, (int16_t)x, (int16_t)y }; touchHead = next; }
  portEXIT_CRITICAL(&touchMux);
}
void arcadeTouchPressed(int x, int y) { pushTouch(T_PRESS, x, y); }
void arcadeTouchMoved(int x, int y) { pushTouch(T_MOVE, x, y); }
void arcadeTouchReleased(int x, int y) { pushTouch(T_RELEASE, x, y); }
void arcadeKnob(int steps) { knobSteps += steps; }

static void onTap(int x, int y) {
  if (current) { current->onTap(x, y); return; }
#if ROTATUNE_HAS_GAMES
  arcadeHubTap(x, y);
#else
  (void)x; (void)y;
#endif
}

// v0.22.2: all drawing into the picture happens with the LVGL lock held, so
// the screen never shows a half-drawn frame (something erased but not yet
// redrawn), which made moving things flicker.
static bool pressed = false, longFired = false;
static int sx = 0, sy = 0, cx = 0, cy = 0;
static uint32_t pressMs = 0, lastMs = 0;

static void arcadeStep(lv_obj_t *imageObj, uint32_t now);

bool arcadeLoop(lv_obj_t *imageObj) {
  currentImageObj = imageObj;
  uint32_t now = millis();
  portENTER_CRITICAL(&touchMux);
  bool haveTouch = touchTail != touchHead;
  portEXIT_CRITICAL(&touchMux);
  bool frameDue = !lastMs || now - lastMs >= 28;   // apps update in ~30 ms frames
  bool holdCheck = pressed && !longFired && now - pressMs >= 900;
  if ((haveTouch || knobSteps || frameDue || holdCheck) && lcd_lvgl_lock(50)) {
    arcadeStep(imageObj, now);
    lcd_lvgl_unlock();
  }
  if (leaveRequested) { leaveRequested = false; lastMs = 0; return false; }
  return true;
}

static void arcadeStep(lv_obj_t *imageObj, uint32_t now) {

  for (;;) {                                           // touch gestures
    TouchEvent ev;
    portENTER_CRITICAL(&touchMux);
    bool have = touchTail != touchHead;
    if (have) { ev = touchQueue[touchTail]; touchTail = (uint8_t)((touchTail + 1) % 16); }
    portEXIT_CRITICAL(&touchMux);
    if (!have) break;
    if (ev.kind == T_PRESS) {
      pressed = true; longFired = false; sx = cx = ev.x; sy = cy = ev.y; pressMs = now;
      if (current) current->onPress(ev.x, ev.y);
    } else if (ev.kind == T_MOVE) {
      cx = ev.x; cy = ev.y;
      if (current && pressed) current->onDrag(ev.x, ev.y);
    } else if (pressed) {
      pressed = false;
      if (!longFired) {
        int dx = ev.x - sx, dy = ev.y - sy;
        if (abs(dx) + abs(dy) > 40) { if (current) current->onSwipe(dx, dy); }
        else onTap(sx, sy);
      }
    }
  }
  if (pressed && !longFired && now - pressMs >= 900 && abs(cx - sx) + abs(cy - sy) < 25) {
    longFired = true;                                  // hold still for 0.9 s
    if (current) current->onLongPress();
  }

  if (knobSteps) {
    int steps = knobSteps;
    knobSteps = 0;
    if (current) current->onKnob(steps);
  }

  // v0.22.0: apps update in frames of about 30 ms (the screen refreshes every
  // 30 ms), so the screen gets one set of changes per refresh.
  if (lastMs && now - lastMs < 28) { Display.flush(imageObj); return; }
  uint32_t dt = lastMs ? now - lastMs : 0;
  if (dt > 100) dt = 100;                              // after a pause, don't jump ahead
  lastMs = now;
  if (current) {
    current->update(dt);
    if (current->exitRequested) {
      current->exitRequested = false;
      if (appMode) { leaveRequested = true; return; }   // v0.23.0: an app goes straight back to the player
      current = nullptr;
#if ROTATUNE_HAS_GAMES
      arcadeHubDraw();
#endif
    }
  }

  Display.flush(imageObj);
}
