// RotaTune full-screen apps (v0.21.0 on).
//
// A 360 x 360 picture in PSRAM, shown by one LVGL image, that an app (such as
// the weather screen) draws into. Touch and knob input, buttons, text in the
// LVGL fonts, small pixel pictures. If arcade_games.h is in the sketch folder,
// the extra apps it lists are built in too.
#pragma once

#include <Arduino.h>
#include "lvgl.h"

static constexpr int ARCADE_W = 360;
static constexpr int ARCADE_H = 360;

enum Difficulty : uint8_t { DIFF_EASY = 0, DIFF_MEDIUM, DIFF_HARD };

// Colours are RGB565.
#define COLOR_BG          0x0000
#define COLOR_TEXT_CYAN   0x07BF
#define COLOR_TEXT_GREEN  0x07E0
#define COLOR_TEXT_WHITE  0xFFFF
#define COLOR_TEXT_RED    0xF800
#define COLOR_TEXT_AMBER  0xFBE0
#define COLOR_TEXT_GRAY   0x8C71

struct ArcadeSprite;
struct ArcadeRect { int16_t x, y, w, h; };

// Drawing surface: a 360 x 360 picture in PSRAM shown by one LVGL image.
// Only the parts that changed are redrawn on the screen.
class ArcadeCanvas {
public:
  bool begin();                                   // allocates the picture
  const lv_img_dsc_t *image() const { return &_dsc; }
  void fillScreen(uint16_t color);
  void fillRect(int x, int y, int w, int h, uint16_t color);
  void drawRect(int x, int y, int w, int h, uint16_t color);
  void fillCircle(int cx, int cy, int r, uint16_t color);
  // size 1..5 picks Montserrat 14 / 18 / 24 / 28 / 28, 6 is 28 at twice the
  // size (v0.23.0). The text's own box is
  // filled with bg first. Returns the text width in pixels.
  int drawString(int x, int y, const char *s, uint16_t color, uint16_t bg, uint8_t size = 1);
  void drawCenteredString(int y, const char *s, uint16_t color, uint16_t bg, uint8_t size = 1);
  void drawCenteredStringAt(int cx, int y, const char *s, uint16_t color, uint16_t bg, uint8_t size = 1);
  int textWidth(const char *s, uint8_t size);
  int textHeight(uint8_t size);
  // v0.22.0: a second picture holds an app's background, so moving things can
  // be erased by copying the background back.
  bool saveBackground();                          // whole screen -> background
  void commitBackground(int x, int y, int w, int h);   // part of the screen -> background
  void restoreRect(int x, int y, int w, int h);   // background -> screen
  void drawSprite(const ArcadeSprite &s, int x, int y, int scale = 2);   // x, y = top left
  void setPixel(int x, int y, uint16_t color);
  struct ArcadeRect fillArc(int cx, int cy, float rIn, float rOut, float angleDeg, float halfDeg,
                            uint16_t color, uint16_t edge, float edgeWidth);   // v0.22.2
  // Show what changed. obj is the image object. Call with the LVGL lock held.
  void flush(lv_obj_t *obj);
private:
  void markDirty(int x, int y, int w, int h);
  lv_color_t *_px = nullptr;
  lv_color_t *_bg = nullptr;                      // v0.22.0: background copy (PSRAM)
  lv_img_dsc_t _dsc = {};
  static constexpr int MAX_DIRTY = 24;
  lv_area_t _dirty[MAX_DIRTY];
  int _dirtyCount = 0;
  bool _dirtyAll = false;
};

extern ArcadeCanvas Display;

// Provided by arcade.cpp.
uint32_t arcadeLoadHighScore(const char *key);
void arcadeSaveHighScore(const char *key, uint32_t score);
Difficulty arcadeLoadDifficulty(const char *key);
void arcadeSaveDifficulty(const char *key, Difficulty d);

// Shared screen pieces (arcade.cpp).
struct ArcadeButton { int x, y, w, h; };
void arcadeDrawButton(const ArcadeButton &b, const char *label, uint16_t color, bool filled, uint8_t size = 2);
bool arcadeHit(const ArcadeButton &b, int x, int y);
void arcadeDrawDifficultyButtons(Difficulty d, const char *easy, const char *medium, const char *hard);
int arcadeDifficultyAt(int x, int y);             // -1, or the Difficulty touched
extern const ArcadeButton ARCADE_DIFF_BUTTONS[3];
extern const ArcadeButton ARCADE_START_BUTTON, ARCADE_BACK_BUTTON;
extern const ArcadeButton ARCADE_AGAIN_BUTTON, ARCADE_MENU_BUTTON;

// v0.22.0: small pixel pictures. rows are h strings of w characters; '.' is
// clear, any other character is looked up in keys and drawn in that colour.
struct ArcadeSprite {
  uint8_t w, h;
  const char *const *rows;
  const char *keys;
  const uint16_t *colors;
};


// Every full-screen app is one of these. It goes back by setting
// exitRequested.
class ArcadeGame {
public:
  virtual ~ArcadeGame() {}
  virtual void init() = 0;
  virtual void showStartScreen() = 0;
  virtual void update(uint32_t deltaMs) = 0;
  virtual void onKnob(int steps) = 0;
  virtual void onTap(int x, int y) = 0;
  virtual void onSwipe(int dx, int dy) = 0;
  virtual void onLongPress() = 0;
  virtual void onPress(int x, int y) { (void)x; (void)y; }     // finger down
  virtual void onDrag(int x, int y) { (void)x; (void)y; }      // finger moved
  bool exitRequested = false;
};


void arcadeOpenApp(ArcadeGame *app);              // v0.23.0: e.g. the weather screen

#if __has_include("arcade_games.h")
#define ROTATUNE_HAS_GAMES 1
#else
#define ROTATUNE_HAS_GAMES 0
#endif
