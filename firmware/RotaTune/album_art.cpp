// RotaTune album art (v0.19.0). See album_art.h.
#include <Arduino.h>
#include <new>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <sys/stat.h>
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <JPEGDEC.h>
#include "album_art.h"
#include "lcd_bsp.h"

static constexpr size_t ART_MAX_FILE = 3 * 1024 * 1024;   // larger pictures are ignored
static constexpr size_t ART_READ_CHUNK = 16 * 1024;       // SD reads in small pieces, so the
                                                          // audio task is never kept waiting
static constexpr unsigned ART_BG_DIM = 90;                // background brightness, /256 (35 %)
static constexpr size_t ART_PATH = 320;

struct ArtSet { lv_color_t *full, *bg, *thumb; };
static ArtSet artSets[2];
static int activeSet = 0;
static lv_img_dsc_t dscFull, dscBg, dscThumb;
static volatile bool artAvailable = false;
static volatile uint32_t artGeneration = 0;

static TaskHandle_t artTaskHandle = nullptr;
static portMUX_TYPE artRequestMux = portMUX_INITIALIZER_UNLOCKED;
static char artRequestPath[ART_PATH];
static volatile bool artRequestPending = false;

static JPEGDEC *jpeg = nullptr;                // ~18 KB, kept in PSRAM

// Remembered between requests (art task only).
static char lastSource[ART_PATH] = "";        // image file or MP3 the current picture came from
static bool lastHadArt = false;
static char scannedDir[ART_PATH] = "";        // folder last searched for folder.jpg etc.
static char scannedDirImage[ART_PATH] = "";   // what was found there ("" = none)

// ----------------------------------------------------------------- helpers
static bool newerRequestWaiting() { return artRequestPending; }

static uint8_t *psramAlloc(size_t bytes) {
  return (uint8_t *)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

// Read len bytes from offset into a new PSRAM buffer, a piece at a time.
static uint8_t *readFilePart(FILE *f, long offset, size_t len) {
  if (len == 0 || len > ART_MAX_FILE) return nullptr;
  uint8_t *buf = psramAlloc(len);
  if (!buf) return nullptr;
  if (fseek(f, offset, SEEK_SET) != 0) { heap_caps_free(buf); return nullptr; }
  size_t done = 0;
  while (done < len) {
    size_t want = len - done < ART_READ_CHUNK ? len - done : ART_READ_CHUNK;
    size_t got = fread(buf + done, 1, want, f);
    if (got == 0) break;
    done += got;
    vTaskDelay(1);                             // let the audio task at the card
  }
  if (done != len) { heap_caps_free(buf); return nullptr; }
  return buf;
}

static bool hasJpegExtension(const char *name, size_t *stemLen) {
  const char *dot = strrchr(name, '.');
  if (!dot) return false;
  if (strcasecmp(dot, ".jpg") != 0 && strcasecmp(dot, ".jpeg") != 0) return false;
  *stemLen = (size_t)(dot - name);
  return true;
}

// folder.jpg, then cover.jpg, then front.jpg (any capitalisation, .jpg or .jpeg).
static bool findFolderImage(const char *dir, char *out, size_t outSize) {
  if (strcmp(dir, scannedDir) == 0) {          // same folder as last time
    strlcpy(out, scannedDirImage, outSize);
    return out[0] != 0;
  }
  static const char *const NAMES[3] = { "folder", "cover", "front" };
  int bestRank = 3;
  char best[ART_PATH] = "";
  DIR *d = opendir(dir);
  if (d) {
    struct dirent *e;
    while ((e = readdir(d)) != nullptr) {
      size_t stem;
      if (!hasJpegExtension(e->d_name, &stem)) continue;
      for (int rank = 0; rank < bestRank; ++rank) {
        if (stem == strlen(NAMES[rank]) && strncasecmp(e->d_name, NAMES[rank], stem) == 0) {
          bestRank = rank;
          snprintf(best, sizeof(best), "%s/%s", dir, e->d_name);
          break;
        }
      }
      if (bestRank == 0) break;
    }
    closedir(d);
  }
  strlcpy(scannedDir, dir, sizeof(scannedDir));
  strlcpy(scannedDirImage, best, sizeof(scannedDirImage));
  strlcpy(out, best, outSize);
  return best[0] != 0;
}

static uint8_t *loadWholeFile(const char *path, size_t *len) {
  FILE *f = fopen(path, "rb");
  if (!f) return nullptr;
  uint8_t *buf = nullptr;
  if (fseek(f, 0, SEEK_END) == 0) {
    long size = ftell(f);
    if (size > 0) { buf = readFilePart(f, 0, (size_t)size); if (buf) *len = (size_t)size; }
  }
  fclose(f);
  return buf;
}

static uint32_t syncsafe32(const uint8_t *b) {
  return ((uint32_t)(b[0] & 0x7F) << 21) | ((uint32_t)(b[1] & 0x7F) << 14) |
         ((uint32_t)(b[2] & 0x7F) << 7) | (uint32_t)(b[3] & 0x7F);
}
static uint32_t be32(const uint8_t *b) {
  return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
}

// JPEG picture from the ID3v2 tag (APIC, or PIC in ID3v2.2). Front cover preferred.
static uint8_t *loadEmbeddedJpeg(const char *mp3, size_t *len) {
  FILE *f = fopen(mp3, "rb");
  if (!f) return nullptr;
  uint8_t h[10];
  if (fread(h, 1, 10, f) != 10 || memcmp(h, "ID3", 3) != 0) { fclose(f); return nullptr; }
  const int ver = h[3];
  const uint8_t tagFlags = h[5];
  if (ver < 2 || ver > 4 || (tagFlags & 0x80)) { fclose(f); return nullptr; }  // unsynchronised tags not handled
  const long end = 10 + (long)syncsafe32(h + 6);
  long pos = 10;
  if (ver >= 3 && (tagFlags & 0x40)) {         // extended header
    uint8_t x[4];
    if (fread(x, 1, 4, f) != 4) { fclose(f); return nullptr; }
    pos += ver == 4 ? (long)syncsafe32(x) : (long)be32(x) + 4;
  }
  const int hdrLen = ver == 2 ? 6 : 10;
  long bestOff = -1; size_t bestLen = 0; int bestType = -1;
  while (pos + hdrLen < end) {
    uint8_t fh[10];
    if (fseek(f, pos, SEEK_SET) != 0 || fread(fh, 1, hdrLen, f) != (size_t)hdrLen) break;
    if (fh[0] == 0) break;                      // padding
    uint32_t size;
    bool isPicture;
    uint8_t formatFlags = 0;
    if (ver == 2) {
      size = ((uint32_t)fh[3] << 16) | ((uint32_t)fh[4] << 8) | fh[5];
      isPicture = memcmp(fh, "PIC", 3) == 0;
    } else {
      size = ver == 4 ? syncsafe32(fh + 4) : be32(fh + 4);
      isPicture = memcmp(fh, "APIC", 4) == 0;
      formatFlags = fh[9];
    }
    if (size == 0 || pos + hdrLen + (long)size > end) break;
    if (isPicture) {
      long dataStart = pos + hdrLen;
      long frameLen = (long)size;
      bool usable = true;
      if (ver == 4) {
        if (formatFlags & 0x0E) usable = false;          // compressed / encrypted / unsynchronised
        else if (formatFlags & 0x01) { dataStart += 4; frameLen -= 4; }   // data length indicator
      } else if (ver == 3 && (formatFlags & 0xC0)) usable = false;
      uint8_t b[320];
      size_t n = frameLen < (long)sizeof(b) ? (size_t)frameLen : sizeof(b);
      if (usable && n > 8 && fseek(f, dataStart, SEEK_SET) == 0 && fread(b, 1, n, f) == n) {
        const uint8_t enc = b[0];
        size_t i = 1;
        if (ver == 2) i = 4;                   // 3-character image format
        else { while (i < n && b[i]) ++i; ++i; }   // MIME type
        int picType = i < n ? b[i] : -1;
        ++i;
        if (enc == 1 || enc == 2) {            // UTF-16 description, ends with 00 00
          while (i + 1 < n && !(b[i] == 0 && b[i + 1] == 0)) i += 2;
          i += 2;
        } else {
          while (i < n && b[i]) ++i;
          ++i;
        }
        if (i + 3 <= n && b[i] == 0xFF && b[i + 1] == 0xD8 && b[i + 2] == 0xFF &&
            (bestOff < 0 || (picType == 3 && bestType != 3))) {
          bestOff = dataStart + (long)i;
          bestLen = (size_t)(frameLen - (long)i);
          bestType = picType;
        }
      }
    }
    pos += hdrLen + (long)size;
  }
  uint8_t *buf = bestOff >= 0 ? readFilePart(f, bestOff, bestLen) : nullptr;
  if (buf) *len = bestLen;
  fclose(f);
  return buf;
}

// ----------------------------------------------------------------- decoding
struct DecodeTarget { uint16_t *pixels; int w, h; };
static DecodeTarget decodeTarget;

static int jpegDraw(JPEGDRAW *d) {
  DecodeTarget &t = decodeTarget;
  for (int row = 0; row < d->iHeight; ++row) {
    int y = d->y + row;
    if (y < 0 || y >= t.h) continue;
    int count = d->iWidth;
    if (d->x + count > t.w) count = t.w - d->x;
    if (count <= 0) continue;
    memcpy(t.pixels + (size_t)y * t.w + d->x, d->pPixels + (size_t)row * d->iWidth, (size_t)count * 2);
  }
  return 1;
}

// Average each block of the centre square of src into an n x n image.
// dimmed (optional) receives the same image at ART_BG_DIM brightness.
static void resampleSquare(const uint16_t *src, int sw, int sh, lv_color_t *dst, lv_color_t *dimmed, int n) {
  const int side = sw < sh ? sw : sh;
  const int ox = (sw - side) / 2, oy = (sh - side) / 2;
  for (int y = 0; y < n; ++y) {
    int y0 = oy + y * side / n, y1 = oy + (y + 1) * side / n;
    if (y1 <= y0) y1 = y0 + 1;
    for (int x = 0; x < n; ++x) {
      int x0 = ox + x * side / n, x1 = ox + (x + 1) * side / n;
      if (x1 <= x0) x1 = x0 + 1;
      uint32_t r = 0, g = 0, b = 0, count = 0;
      for (int yy = y0; yy < y1; ++yy) {
        const uint16_t *p = src + (size_t)yy * sw;
        for (int xx = x0; xx < x1; ++xx) {
          uint16_t c = p[xx];
          r += c >> 11; g += (c >> 5) & 0x3F; b += c & 0x1F; ++count;
        }
      }
      uint8_t r8 = (uint8_t)(r * 255 / (31 * count));
      uint8_t g8 = (uint8_t)(g * 255 / (63 * count));
      uint8_t b8 = (uint8_t)(b * 255 / (31 * count));
      dst[(size_t)y * n + x] = lv_color_make(r8, g8, b8);
      if (dimmed) dimmed[(size_t)y * n + x] = lv_color_make((uint8_t)(r8 * ART_BG_DIM >> 8),
                                                            (uint8_t)(g8 * ART_BG_DIM >> 8),
                                                            (uint8_t)(b8 * ART_BG_DIM >> 8));
    }
    if ((y & 31) == 31) vTaskDelay(1);
  }
}

static bool decodeInto(uint8_t *data, size_t len, ArtSet &set) {
  if (!jpeg->openRAM(data, (int)len, jpegDraw)) return false;
  jpeg->setPixelType(RGB565_LITTLE_ENDIAN);
  const int w = jpeg->getWidth(), h = jpeg->getHeight();
  const int shortSide = w < h ? w : h;
  int scale = 1, option = 0;                   // shrink while decoding, keeping >= 360 px
  if (shortSide >= ALBUM_ART_FULL * 8)      { scale = 8; option = JPEG_SCALE_EIGHTH; }
  else if (shortSide >= ALBUM_ART_FULL * 4) { scale = 4; option = JPEG_SCALE_QUARTER; }
  else if (shortSide >= ALBUM_ART_FULL * 2) { scale = 2; option = JPEG_SCALE_HALF; }
  const int sw = w / scale, sh = h / scale;
  if (sw < 8 || sh < 8) { jpeg->close(); return false; }
  uint16_t *pixels = (uint16_t *)psramAlloc((size_t)sw * sh * 2);
  if (!pixels) { jpeg->close(); return false; }
  memset(pixels, 0, (size_t)sw * sh * 2);
  decodeTarget = { pixels, sw, sh };
  uint32_t t0 = millis();
  int ok = jpeg->decode(0, 0, option);
  int err = jpeg->getLastError();
  jpeg->close();
  if (!ok) {
    Serial.printf("[ART] Cannot decode %dx%d JPEG (error %d; progressive JPEGs are not supported)\n", w, h, err);
    heap_caps_free(pixels);
    return false;
  }
  uint32_t t1 = millis();
  resampleSquare(pixels, sw, sh, set.full, set.bg, ALBUM_ART_FULL);
  resampleSquare(pixels, sw, sh, set.thumb, nullptr, ALBUM_ART_THUMB);
  heap_caps_free(pixels);
  Serial.printf("[ART] %dx%d JPEG decoded at 1/%d in %lu ms, resized in %lu ms\n", w, h, scale,
                (unsigned long)(t1 - t0), (unsigned long)(millis() - t1));
  return true;
}

static void publish(bool available, int newSet) {
  while (!lcd_lvgl_lock(200)) vTaskDelay(1);
  if (available) {
    activeSet = newSet;
    dscFull.data = (const uint8_t *)artSets[newSet].full;
    dscBg.data = (const uint8_t *)artSets[newSet].bg;
    dscThumb.data = (const uint8_t *)artSets[newSet].thumb;
  }
  artAvailable = available;
  lcd_lvgl_unlock();
  ++artGeneration;
}

static void handleRequest(const char *trackPath) {
  char dir[ART_PATH];
  strlcpy(dir, trackPath, sizeof(dir));
  char *slash = strrchr(dir, '/');
  if (slash) *slash = 0; else strlcpy(dir, ".", sizeof(dir));

  char source[ART_PATH];
  bool fromFolder = findFolderImage(dir, source, sizeof(source));
  if (!fromFolder) strlcpy(source, trackPath, sizeof(source));
  if (strcmp(source, lastSource) == 0) return;       // already showing this one (or its absence)

  size_t len = 0;
  uint8_t *data = fromFolder ? loadWholeFile(source, &len) : loadEmbeddedJpeg(source, &len);
  if (newerRequestWaiting()) { if (data) heap_caps_free(data); return; }
  bool ok = false;
  int target = activeSet ^ 1;
  if (data) {
    ok = decodeInto(data, len, artSets[target]);
    heap_caps_free(data);
  }
  if (newerRequestWaiting()) return;                 // the next track wins; nothing shown changes
  strlcpy(lastSource, source, sizeof(lastSource));
  if (ok) {
    Serial.printf("[ART] %s\n", fromFolder ? source : "embedded in the MP3");
    publish(true, target);
  } else if (lastHadArt || artAvailable) {
    Serial.println(data ? "[ART] Picture could not be shown" : "[ART] No cover art");
    publish(false, activeSet);
  } else if (!data) {
    Serial.println("[ART] No cover art");
  }
  lastHadArt = ok;
}

static void artTask(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    for (;;) {
      char path[ART_PATH];
      bool have;
      portENTER_CRITICAL(&artRequestMux);
      have = artRequestPending;
      artRequestPending = false;
      memcpy(path, artRequestPath, sizeof(path));
      portEXIT_CRITICAL(&artRequestMux);
      if (!have) break;
      handleRequest(path);
    }
  }
}

// ----------------------------------------------------------------- public
static void initDsc(lv_img_dsc_t &d, int size, lv_color_t *data) {
  memset(&d, 0, sizeof(d));
  d.header.cf = LV_IMG_CF_TRUE_COLOR;
  d.header.w = size;
  d.header.h = size;
  d.data_size = (uint32_t)size * size * sizeof(lv_color_t);
  d.data = (const uint8_t *)data;
}

bool albumArtBegin() {
  const size_t fullBytes = (size_t)ALBUM_ART_FULL * ALBUM_ART_FULL * sizeof(lv_color_t);
  const size_t thumbBytes = (size_t)ALBUM_ART_THUMB * ALBUM_ART_THUMB * sizeof(lv_color_t);
  for (int i = 0; i < 2; ++i) {
    artSets[i].full = (lv_color_t *)psramAlloc(fullBytes);
    artSets[i].bg = (lv_color_t *)psramAlloc(fullBytes);
    artSets[i].thumb = (lv_color_t *)psramAlloc(thumbBytes);
    if (!artSets[i].full || !artSets[i].bg || !artSets[i].thumb) {
      Serial.println("[ART] Not enough PSRAM; album art disabled");
      return false;
    }
    memset(artSets[i].full, 0, fullBytes);
    memset(artSets[i].bg, 0, fullBytes);
    memset(artSets[i].thumb, 0, thumbBytes);
  }
  void *mem = heap_caps_malloc(sizeof(JPEGDEC), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!mem) { Serial.println("[ART] No memory for the decoder"); return false; }
  jpeg = new (mem) JPEGDEC();
  initDsc(dscFull, ALBUM_ART_FULL, artSets[0].full);
  initDsc(dscBg, ALBUM_ART_FULL, artSets[0].bg);
  initDsc(dscThumb, ALBUM_ART_THUMB, artSets[0].thumb);
  // Core 1, priority 1: below the audio task (3), so decoding never starves playback.
  if (xTaskCreatePinnedToCore(artTask, "art", 8192, nullptr, 1, &artTaskHandle, 1) != pdPASS) {
    Serial.println("[ART] Cannot start the album art task");
    return false;
  }
  Serial.printf("[ART] Ready (%u KB PSRAM)\n", (unsigned)((4 * fullBytes + 2 * thumbBytes + sizeof(JPEGDEC)) / 1024));
  return true;
}

void albumArtRequest(const char *trackPath) {
  if (!artTaskHandle || !trackPath) return;
  portENTER_CRITICAL(&artRequestMux);
  strlcpy(artRequestPath, trackPath, sizeof(artRequestPath));
  artRequestPending = true;
  portEXIT_CRITICAL(&artRequestMux);
  xTaskNotifyGive(artTaskHandle);
}

uint32_t albumArtGeneration() { return artGeneration; }
bool albumArtAvailable() { return artAvailable; }
const lv_img_dsc_t *albumArtFullImage() { return &dscFull; }
const lv_img_dsc_t *albumArtBackgroundImage() { return &dscBg; }
const lv_img_dsc_t *albumArtThumbImage() { return &dscThumb; }
