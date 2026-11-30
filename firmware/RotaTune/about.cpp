// RotaTune About screen (v0.24.0). See about.h.
#include <Arduino.h>
#include <stdio.h>
#include "esp_heap_caps.h"
#include "esp_vfs_fat.h"
#include "arcade_internal.h"
#include "wifi_manager.h"
#include "about.h"

static constexpr uint16_t C_BG = 0x0000, C_TEXT = 0xFFFF, C_DIM = 0x8C71, C_FAINT = 0x4208;
static constexpr uint16_t C_TITLE = 0x07BF, C_LABEL = 0x8C71;
static const ArcadeButton BACK_BUTTON = { 135, 14, 90, 28 };
static constexpr int PAGES = 2;

static void sizeText(uint64_t bytes, char *out, size_t len) {
  double gb = bytes / 1073741824.0;
  if (gb >= 10) snprintf(out, len, "%.0f GB", gb);
  else if (gb >= 1) snprintf(out, len, "%.1f GB", gb);
  else snprintf(out, len, "%.0f MB", bytes / 1048576.0);
}

// "LABEL      value" on one row, centred as a pair.
static void row(int y, const char *label, const char *value) {
  int lw = Display.textWidth(label, 1), vw = Display.textWidth(value, 1);
  int gap = 12, x = 180 - (lw + gap + vw) / 2;
  Display.drawString(x, y, label, C_LABEL, C_BG, 1);
  Display.drawString(x + lw + gap, y, value, C_TEXT, C_BG, 1);
}

class AboutApp : public ArcadeGame {
public:
  AboutInfo info = {};
  void init() override {}
  void showStartScreen() override { _page = 0; _cardRead = false; draw(); }
  void update(uint32_t) override {}
  void onKnob(int steps) override { turn(steps > 0 ? 1 : -1); }
  void onSwipe(int dx, int dy) override { if (abs(dx) > abs(dy)) turn(dx < 0 ? 1 : -1); }
  void onTap(int x, int y) override { if (arcadeHit(BACK_BUTTON, x, y)) exitRequested = true; }
  void onLongPress() override { exitRequested = true; }
private:
  int _page = 0;
  bool _cardRead = false, _cardOk = false;

  void turn(int d) { _page = (_page + d + PAGES) % PAGES; draw(); }

  void draw() {
    Display.fillScreen(C_BG);
    arcadeDrawButton(BACK_BUTTON, "BACK", COLOR_TEXT_GRAY, false, 1);
    if (_page == 0) drawInfo();
    else drawCredits();
    for (int i = 0; i < PAGES; ++i) Display.fillCircle(173 + i * 14, 326, 4, i == _page ? C_TEXT : C_FAINT);
  }

  void drawInfo() {
    char buf[48], a[16], b[16];
    Display.drawCenteredString(54, "RotaTune", C_TITLE, C_BG, 5);
    snprintf(buf, sizeof(buf), "VERSION %s", info.version);
    Display.drawCenteredString(92, buf, C_TEXT, C_BG, 2);
    Display.drawCenteredString(118, "MP3 PLAYER FOR THE WAVESHARE", C_DIM, C_BG, 1);
    Display.drawCenteredString(136, "ESP32-S3 KNOB TOUCH LCD 1.8", C_DIM, C_BG, 1);
    int y = 160;
    row(y, "BUILT", info.built); y += 20;
    // The card's free space is worked out once per visit to this screen (on a
    // big card the first count after start-up can take a moment).
    static uint64_t total = 0, freeBytes = 0;
    if (!_cardRead) { _cardOk = esp_vfs_fat_info("/sdcard", &total, &freeBytes) == ESP_OK; _cardRead = true; }
    if (_cardOk) {
      sizeText(total, a, sizeof(a));
      sizeText(freeBytes, b, sizeof(b));
      snprintf(buf, sizeof(buf), "%s, %s FREE", a, b);
      row(y, "MEMORY CARD", buf);
      y += 20;
    }
    snprintf(buf, sizeof(buf), "%u", (unsigned)info.libraries);
    row(y, "MUSIC LIBRARIES", buf ); y += 20;
    row(y, "OUTPUT", info.bluetooth ? "BLUETOOTH" : "WIRED" ); y += 20;
    row(y, "WI-FI", wifiManagerConfigured() ? wifiManagerNetworkName() : "NOT SET UP" ); y += 20;
    snprintf(buf, sizeof(buf), "%u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    row(y, "FREE RAM", buf); y += 20;
    snprintf(buf, sizeof(buf), "%.1f MB", heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1048576.0);
    row(y, "FREE PSRAM", buf);
  }

  void drawCredits() {
    Display.drawCenteredString(54, "CREDITS", C_TITLE, C_BG, 3);
    static const char *const LINES[] = {
      "RotaTune is free software,",
      "GNU General Public License 3.0",
      "",
      "#BUILT WITH",
      "LVGL",
      "Arduino Audio Tools, LibHelix",
      "ESP32-A2DP, JPEGDEC",
      "Waveshare board support code",
      "",
      "#WEATHER DATA",
      "Open-Meteo.com (CC BY 4.0)",
    };
    int y = 92;
    for (const char *l : LINES) {
      if (!l[0]) { y += 8; continue; }
      bool head = l[0] == '#';                     // a heading
      Display.drawCenteredString(y, head ? l + 1 : l, head ? C_LABEL : C_TEXT, C_BG, 1);
      y += 20;
    }
  }
};

static AboutApp app;

void aboutOpen(const AboutInfo &info) {
  app.info = info;
  arcadeOpenApp(&app);
}
