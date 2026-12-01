// RotaTune internet radio (v0.25.0). See radio.h.
//
// Two tasks touch the buffer:
//   - the radio network task (here) is the only writer;
//   - the audio task reads it through radioInput() inside player.copy().
// The reader never blocks. While `gate` is set it reports no data, which is
// how the buffer is filled before playing and cleared between stations.
#include "radio.h"
#include "radio_parse.h"
#include "wifi_manager.h"

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/stream_buffer.h>
#include <esp_heap_caps.h>
#include "mbedtls/platform.h"       // v0.25.3: TLS memory in PSRAM
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <new>

using namespace radioparse;

// ------------------------------------------------------------------ settings
static constexpr size_t MAX_STATIONS = 48;
static constexpr uint32_t WIFI_JOIN_TIMEOUT_MS = 20000;
static constexpr uint32_t CONNECT_TIMEOUT_MS = 8000;
static constexpr uint32_t HEADER_TIMEOUT_MS = 8000;
static constexpr uint32_t NO_DATA_TIMEOUT_MS = 10000;
static constexpr uint32_t GOOD_RUN_MS = 60000;      // a connection this long resets the retry count
static constexpr int MAX_FAILURES = 8;              // in a row, then give up
static constexpr uint32_t RETRY_WAIT_MS[] = { 2000, 4000, 8000, 15000, 30000 };
static constexpr uint32_t TASK_STACK = 10240;       // https handshakes need the room

static const char DEFAULT_STATIONS[] =
  "# RotaTune internet radio stations (MP3 streams).\n"
  "# One station per line:   Name = http://address\n"
  "# Lines starting with # are ignored. Edit this file with the Wi-Fi file manager\n"
  "# or on a computer; it is read again each time you open INTERNET RADIO.\n"
  "# MP3 and AAC streams (not Ogg, MP4 or HLS .m3u8).\n"
  "# Short names fit the screen best.\n"
  "\n"
  "Classic Rock: The Eagle = http://listen.181fm.com/181-eagle_128k.mp3\n"
  "Rock: Rock 181 = http://listen.181fm.com/181-rock_128k.mp3\n"
  "Classical: 181.FM Classical = http://listen.181fm.com/181-classical_128k.mp3\n"
  "Classical: WCPE = http://playerservices.streamtheworld.com/api/livestream-redirect/WCPE_FM.mp3\n"
  "Classical Guitar: 181.FM = http://listen.181fm.com/181-classicalguitar_128k.mp3\n"
  "Celtic: ThistleRadio = http://ice1.somafm.com/thistle-128-mp3\n"
  "New Age: Drone Zone = http://ice1.somafm.com/dronezone-128-mp3\n"
  "New Age: Space Station Soma = http://ice1.somafm.com/spacestation-128-mp3\n";

// --------------------------------------------------------------------- state
static RadioStation *stations = nullptr;            // PSRAM
static size_t stationCount = 0;
static char stationsPath[96] = {};
static char agent[48] = "RotaTune";
static size_t bufferSize = 256 * 1024, prebufferSize = 64 * 1024;

static uint8_t *bufferStorage = nullptr;
static StaticStreamBuffer_t bufferStruct;
static StreamBufferHandle_t buffer = nullptr;
static TaskHandle_t task = nullptr;

static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static volatile int requested = -1;                 // station asked for (-1 = stop)
static volatile uint32_t requestSeq = 0;            // goes up on every play/stop
static char requestedUrl[sizeof(RadioStation::url)] = {};
static volatile int current = -1;
static volatile RadioState state = RADIO_OFF;
static volatile bool gate = true;                   // reader sees no data while set
static volatile bool wifiHeld = false;              // v0.25.2: switched on/off by the loop task only
static volatile bool inSession = false;
static volatile uint32_t finishedSeq = 0;           // a request the task gave up on
static volatile uint32_t changes = 1;
static volatile uint32_t bitrate = 0;
static volatile RadioCodec codec = RADIO_CODEC_NONE;   // v0.26.0
static volatile size_t playAt = 64 * 1024;             // v0.26.0: prebuffer for this station (about 4 s)
static char message[96] = {};
static char nowPlaying[200] = {};

static WiFiClient plainClient;
static WiFiClientSecure *secureClient = nullptr;     // made the first time an https station plays
static IcyDemux *demux = nullptr;                    // PSRAM (4 KB metadata buffer)
static uint8_t *chunk = nullptr;                     // network read buffer
static constexpr size_t CHUNK = 2048;

static void setState(RadioState s) {
  if (state != s) { state = s; ++changes; }
}

static void setMessage(const char *fmt, ...) {
  char text[sizeof(message)];
  va_list args;
  va_start(args, fmt);
  vsnprintf(text, sizeof(text), fmt, args);
  va_end(args);
  portENTER_CRITICAL(&mux);
  bool same = strcmp(text, message) == 0;
  if (!same) strcpy(message, text);
  portEXIT_CRITICAL(&mux);
  if (!same) { ++changes; Serial.printf("[RADIO] %s\n", text); }
}

static void setNowPlaying(const char *text) {
  portENTER_CRITICAL(&mux);
  bool same = strcmp(text, nowPlaying) == 0;
  if (!same) strlcpy(nowPlaying, text, sizeof(nowPlaying));
  portEXIT_CRITICAL(&mux);
  if (!same) { ++changes; Serial.printf("[RADIO] Now playing: %s\n", text); }
}

static inline bool requestChanged(uint32_t seq) { return seq != requestSeq; }

static void waitMs(uint32_t ms, uint32_t seq) {
  while (ms && !requestChanged(seq)) {
    uint32_t step = ms > 100 ? 100 : ms;
    vTaskDelay(pdMS_TO_TICKS(step));
    ms -= step;
  }
}

// ------------------------------------------------------------- audio reader
class RadioInput : public Stream {
public:
  int available() override {
    if (gate || !buffer) return 0;
    size_t n = xStreamBufferBytesAvailable(buffer);
    if (!n) { underrun(); return 0; }
    return n > 32767 ? 32767 : (int)n;
  }
  size_t readBytes(char *out, size_t len) override {
    if (gate || !buffer || !len) return 0;
    size_t n = xStreamBufferReceive(buffer, out, len, 0);   // never waits
    if (!n) underrun();
    return n;
  }
  size_t readBytes(uint8_t *out, size_t len) { return readBytes((char *)out, len); }
  int read() override {
    char c;
    return readBytes(&c, 1) == 1 ? (uint8_t)c : -1;
  }
  int peek() override { return -1; }
  void flush() override {}
  size_t write(uint8_t) override { return 0; }
  using Print::write;

private:
  static void underrun() {
    if (state == RADIO_PLAYING) {        // ran dry: hold playback until the buffer refills
      gate = true;
      state = RADIO_BUFFERING;
      ++changes;
    }
  }
};
static RadioInput input;

Stream &radioInput() { return input; }

// Writer side: open the gate once enough is waiting.
// v0.26.0: never for a request that has been replaced (the buffer still
// holds the old station's audio until the next session clears it).
static void updateGate(uint32_t seq) {
  if (seq != requestSeq) return;
  if (gate && buffer && xStreamBufferBytesAvailable(buffer) >= playAt) {
    gate = false;
    setState(RADIO_PLAYING);
  }
}

// ------------------------------------------------------------------ network
enum Result : uint8_t { R_STOPPED, R_TEMPORARY, R_PERMANENT };

static Client *client = nullptr;

// v0.25.3: an https connection needs about 40 KB for mbedTLS, which by
// default must come from internal RAM; with Wi-Fi on there isn't that much
// ("SSL - Memory allocation failed"). ESP-IDF builds mbedTLS so its
// allocator can be swapped at run time: put its memory in PSRAM, falling back
// to internal RAM. This applies to all mbedTLS use from then on, like
// ESP-IDF's own "External SPIRAM" setting.
#if defined(MBEDTLS_PLATFORM_MEMORY) && !defined(MBEDTLS_PLATFORM_CALLOC_MACRO)
static void *tlsCalloc(size_t count, size_t size) {
  void *p = heap_caps_calloc(count, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return p ? p : heap_caps_calloc(count, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}
static void tlsFree(void *p) { heap_caps_free(p); }
#endif

static void tlsUsePsram() {
  static bool done = false;
  if (done) return;
  done = true;
#if defined(MBEDTLS_PLATFORM_MEMORY) && !defined(MBEDTLS_PLATFORM_CALLOC_MACRO)
  mbedtls_platform_set_calloc_free(tlsCalloc, tlsFree);
  Serial.println("[RADIO] https: TLS memory now in PSRAM");
#else
  Serial.println("[RADIO] https: this build can't move TLS memory to PSRAM");
#endif
}

static void closeClient() {
  plainClient.stop();
  if (secureClient) secureClient->stop();
  client = nullptr;
}

// Reads one header line (without CR LF). False on timeout or a closed connection.
static bool readLine(char *out, size_t cap, uint32_t timeoutMs, uint32_t seq) {
  size_t used = 0;
  uint32_t start = millis();
  for (;;) {
    if (requestChanged(seq)) return false;
    int c = client->available() > 0 ? client->read() : -1;
    if (c < 0) {
      if (!client->connected()) return false;
      if (millis() - start > timeoutMs) return false;
      vTaskDelay(pdMS_TO_TICKS(5));
      continue;
    }
    if (c == '\n') break;
    if (c == '\r') continue;
    if (used + 1 < cap) out[used++] = (char)c;
  }
  out[used] = 0;
  return true;
}

// A playlist (.m3u / .pls) instead of a stream: read it and pick the first address.
// v0.26.0: returns 1 with an address, 0 if none, -1 for an HLS (.m3u8) playlist.
static int addressFromPlaylist(char *url, size_t cap, uint32_t seq) {
  size_t used = 0;
  uint32_t start = millis();
  char *text = (char *)chunk;
  while (used < CHUNK - 1 && millis() - start < 5000 && !requestChanged(seq)) {
    int n = client->available();
    if (n <= 0) {
      if (!client->connected()) break;
      vTaskDelay(pdMS_TO_TICKS(10));
      continue;
    }
    int got = client->read((uint8_t *)text + used, (size_t)n < CHUNK - 1 - used ? (size_t)n : CHUNK - 1 - used);
    if (got > 0) used += (size_t)got;
  }
  text[used] = 0;
  if (findNoCase(text, "#EXT-X-")) return -1;        // HLS: a list of short chunks, not one stream
  const char *a = findNoCase(text, "http://");
  const char *b = findNoCase(text, "https://");
  if (!a || (b && b < a)) a = b;
  if (!a) return 0;
  size_t len = 0;
  while (a[len] && a[len] != '\r' && a[len] != '\n' && a[len] != ' ' && a[len] != '\t') ++len;
  copyText(url, cap, a, len);
  return 1;
}

// One connection: follows redirects, then streams until it drops or the request changes.
static Result streamOnce(const char *stationUrl, uint32_t seq, uint32_t &streamedMs) {
  streamedMs = 0;
  char url[sizeof(RadioStation::url)];
  strlcpy(url, stationUrl, sizeof(url));
  char line[300];
  for (int hop = 0; hop < 6; ++hop) {
    Url u;
    if (!parseUrl(url, u)) { setMessage("BAD STATION ADDRESS"); return R_PERMANENT; }
    setMessage("CONNECTING TO %s", u.host);
    closeClient();
    bool ok;
    if (u.https) {
      tlsUsePsram();
      if (!secureClient) secureClient = new WiFiClientSecure();
      if (!secureClient) { setMessage("NOT ENOUGH MEMORY FOR HTTPS"); return R_PERMANENT; }
      secureClient->setInsecure();                   // radio audio: no certificate check
      client = secureClient;
      ok = secureClient->connect(u.host, u.port);
    } else {
      client = &plainClient;
      ok = plainClient.connect(u.host, u.port, CONNECT_TIMEOUT_MS);
    }
    if (requestChanged(seq)) return R_STOPPED;
    if (!ok) {
      setMessage(u.https ? "COULD NOT CONNECT (HTTPS) TO %s" : "COULD NOT CONNECT TO %s", u.host);
      return R_TEMPORARY;
    }
    client->printf("GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: %s\r\nIcy-MetaData: 1\r\n"
                   "Accept: */*\r\nConnection: close\r\n\r\n", u.path, u.host, agent);

    if (!readLine(line, sizeof(line), HEADER_TIMEOUT_MS, seq)) {
      if (requestChanged(seq)) return R_STOPPED;
      setMessage("NO ANSWER FROM %s", u.host);
      return R_TEMPORARY;
    }
    int status = parseStatusLine(line);
    char contentType[64] = {}, location[sizeof(url)] = {}, value[64];
    char encoding[32] = {};
    uint32_t metaint = 0;
    for (;;) {
      if (!readLine(line, sizeof(line), HEADER_TIMEOUT_MS, seq)) {
        if (requestChanged(seq)) return R_STOPPED;
        setMessage("STATION STOPPED ANSWERING");
        return R_TEMPORARY;
      }
      if (!line[0]) break;                           // end of the headers
      if (headerValue(line, "content-type", value, sizeof(value))) strlcpy(contentType, value, sizeof(contentType));
      else if (headerValue(line, "location", location, sizeof(location))) {}
      else if (headerValue(line, "icy-metaint", value, sizeof(value))) metaint = (uint32_t)strtoul(value, nullptr, 10);
      else if (headerValue(line, "icy-br", value, sizeof(value))) { uint32_t br = (uint32_t)strtoul(value, nullptr, 10); if (br) bitrate = br; }
      else if (headerValue(line, "transfer-encoding", value, sizeof(value))) strlcpy(encoding, value, sizeof(encoding));
    }
    if (status >= 300 && status < 400 && location[0]) {
      char next[sizeof(url)];
      resolveLocation(u, location, next, sizeof(next));
      Serial.printf("[RADIO] Redirected to %s\n", next);
      strlcpy(url, next, sizeof(url));
      continue;
    }
    if (status != 200) {
      setMessage(status < 0 ? "NOT A RADIO STREAM" : "STATION ANSWERED %d", status);
      return (status >= 400 && status < 500) ? R_PERMANENT : R_TEMPORARY;
    }
    if (findNoCase(encoding, "chunked")) { setMessage("STREAM FORMAT NOT SUPPORTED (CHUNKED)"); return R_PERMANENT; }
    ContentKind kind = classifyContentType(contentType);
    if (kind == CT_PLAYLIST) {
      int found = addressFromPlaylist(url, sizeof(url), seq);
      if (found < 0) { setMessage("HLS (.m3u8) STATION - NOT SUPPORTED"); return R_PERMANENT; }
      if (found == 0) { setMessage("NOT A RADIO STREAM"); return R_PERMANENT; }
      Serial.printf("[RADIO] Playlist points to %s\n", url);
      continue;
    }
    if (kind == CT_MP4) { setMessage("MP4 STATION - NOT SUPPORTED"); return R_PERMANENT; }
    if (kind == CT_OGG) { setMessage("OGG/FLAC STATION - NOT SUPPORTED"); return R_PERMANENT; }
    if (kind == CT_OTHER) { setMessage("NOT MP3 OR AAC (%s)", contentType); return R_PERMANENT; }
    // v0.26.0: the audio task picks the decoder from this before the gate opens.
    codec = kind == CT_AAC ? RADIO_CODEC_AAC : RADIO_CODEC_MP3;
    // About 4 seconds before playing, whatever the bitrate (64 KB if unknown).
    {
      size_t want = bitrate ? (size_t)bitrate * 125 * 4 : prebufferSize;   // kbps * 125 = bytes per second
      size_t lo = 16 * 1024, hi = bufferSize / 2;
      playAt = want < lo ? lo : want > hi ? hi : want;
    }

    // ------------------------------------------------------- streaming
    Serial.printf("[RADIO] Streaming %s (%s, %s, metadata every %lu bytes, %lu kbps, plays after %u KB)\n", url,
                  contentType[0] ? contentType : "no type", codec == RADIO_CODEC_AAC ? "AAC" : "MP3",
                  (unsigned long)metaint, (unsigned long)bitrate, (unsigned)(playAt / 1024));
    demux->begin(metaint);
    if (state != RADIO_PLAYING) setState(RADIO_BUFFERING);
    setMessage(state == RADIO_PLAYING ? "PLAYING" : "BUFFERING");
    uint32_t start = millis(), lastData = start;
    while (!requestChanged(seq)) {
      updateGate(seq);
      if (state == RADIO_PLAYING) setMessage("PLAYING");
      int avail = client->available();
      if (avail <= 0) {
        streamedMs = millis() - start;
        if (!client->connected()) { setMessage("STATION CLOSED THE CONNECTION"); return R_TEMPORARY; }
        if (millis() - lastData > NO_DATA_TIMEOUT_MS) { setMessage("NO DATA FROM STATION"); return R_TEMPORARY; }
        vTaskDelay(pdMS_TO_TICKS(10));
        continue;
      }
      int n = client->read(chunk, (size_t)avail < CHUNK ? (size_t)avail : CHUNK);
      if (n <= 0) { vTaskDelay(pdMS_TO_TICKS(5)); continue; }
      lastData = millis();
      size_t audio = demux->process(chunk, (size_t)n);
      if (demux->titleReady) { demux->titleReady = false; setNowPlaying(demux->title); }
      size_t sent = 0;
      while (sent < audio && !requestChanged(seq)) {   // waits while the buffer is full
        sent += xStreamBufferSend(buffer, chunk + sent, audio - sent, pdMS_TO_TICKS(50));
        updateGate(seq);
      }
    }
    streamedMs = millis() - start;
    return R_STOPPED;
  }
  setMessage("TOO MANY REDIRECTS");
  return R_PERMANENT;
}

// v0.25.2: the radio task's stack is in PSRAM, so it must never touch the
// flash. Starting and stopping Wi-Fi can (NVS), so the loop task does that:
// radioPlay() switches Wi-Fi on, radioService() switches it off.

// Plays one station until the request changes (returns true) or it gives up (false).
static bool runSession(uint32_t seq, const char *url) {
  gate = true;                           // the reader stops before the buffer is cleared
  vTaskDelay(pdMS_TO_TICKS(20));
  xStreamBufferReset(buffer);
  bitrate = 0;
  playAt = prebufferSize;
  setNowPlaying("");
  setState(RADIO_CONNECTING);
  int failures = 0;
  while (!requestChanged(seq)) {
    if (!wifiHeld) { setMessage("WI-FI IS NOT SET UP (wifi_credentials.h)"); setState(RADIO_FAILED); return false; }
    if (!wifiStationConnected()) {
      if (state != RADIO_PLAYING) setState(RADIO_CONNECTING);
      setMessage("JOINING WI-FI");
      uint32_t t0 = millis();
      while (!wifiStationConnected() && millis() - t0 < WIFI_JOIN_TIMEOUT_MS && !requestChanged(seq)) vTaskDelay(pdMS_TO_TICKS(100));
      if (requestChanged(seq)) return true;
    }
    Result r = R_TEMPORARY;
    uint32_t streamedMs = 0;
    if (wifiStationConnected()) {
      r = streamOnce(url, seq, streamedMs);
    } else {
      setMessage("COULD NOT JOIN WI-FI");
    }
    closeClient();
    if (r == R_STOPPED || requestChanged(seq)) return true;
    if (r == R_PERMANENT) { setState(RADIO_FAILED); return false; }
    if (streamedMs >= GOOD_RUN_MS) failures = 0;
    if (++failures >= MAX_FAILURES) {
      char last[sizeof(message)];
      portENTER_CRITICAL(&mux); strcpy(last, message); portEXIT_CRITICAL(&mux);
      setMessage("GAVE UP: %s", last);
      setState(RADIO_FAILED);
      return false;
    }
    // Whatever is still in the buffer keeps playing while we wait.
    if (state != RADIO_PLAYING) setState(RADIO_RETRYING);
    size_t waits = sizeof(RETRY_WAIT_MS) / sizeof(RETRY_WAIT_MS[0]);
    uint32_t wait = RETRY_WAIT_MS[(size_t)(failures - 1) < waits ? (size_t)(failures - 1) : waits - 1];
    Serial.printf("[RADIO] Trying again in %lu s (attempt %d of %d)\n", (unsigned long)(wait / 1000), failures + 1, MAX_FAILURES);
    waitMs(wait, seq);
  }
  return true;
}

static void radioTask(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
    for (;;) {
      char url[sizeof(requestedUrl)];
      portENTER_CRITICAL(&mux);
      uint32_t seq = requestSeq;
      int index = requested;
      memcpy(url, requestedUrl, sizeof(url));
      portEXIT_CRITICAL(&mux);
      if (index < 0) {
        closeClient();
        inSession = false;
        if (state != RADIO_OFF) setState(RADIO_OFF);
        break;
      }
      if (seq == finishedSeq) { inSession = false; break; }
      inSession = true;
      if (runSession(seq, url)) continue;            // the request changed: look again
      finishedSeq = seq;                             // gave up on this one
      closeClient();
      inSession = false;
      break;
    }
  }
}

static bool ensureStarted() {
  if (task) return true;
  if (!bufferStorage) bufferStorage = (uint8_t *)heap_caps_malloc(bufferSize + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!demux) {
    void *mem = heap_caps_malloc(sizeof(IcyDemux), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (mem) demux = new (mem) IcyDemux();
  }
  if (!chunk) chunk = (uint8_t *)heap_caps_malloc(CHUNK, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!bufferStorage || !demux || !chunk) { Serial.println("[RADIO] Not enough PSRAM for the radio buffer"); return false; }
  buffer = xStreamBufferCreateStatic(bufferSize, 1, bufferStorage, &bufferStruct);
  if (!buffer) return false;
  // v0.25.2: stack in PSRAM (internal RAM is short once Wi-Fi is on; the
  // weather needs some of it). The task control block stays in internal RAM.
  static StaticTask_t taskBlock;
  StackType_t *stack = (StackType_t *)heap_caps_malloc(TASK_STACK, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (stack) task = xTaskCreateStaticPinnedToCore(radioTask, "radio", TASK_STACK, nullptr, 2, stack, &taskBlock, 0);
  if (!task) {
    Serial.println("[RADIO] Could not start the radio task");
    return false;
  }
  Serial.printf("[RADIO] Started: %u KB buffer in PSRAM, playback after %u KB\n",
                (unsigned)(bufferSize / 1024), (unsigned)(prebufferSize / 1024));
  return true;
}

// --------------------------------------------------------------- stations
static void addStation(const char *name, const char *url) {
  if (stationCount >= MAX_STATIONS) return;
  strlcpy(stations[stationCount].name, name, sizeof(stations[stationCount].name));
  strlcpy(stations[stationCount].url, url, sizeof(stations[stationCount].url));
  ++stationCount;
}

static void parseText(const char *text) {
  const char *p = text;
  char line[384], name[sizeof(RadioStation::name)], url[sizeof(RadioStation::url)];
  while (*p) {
    size_t len = strcspn(p, "\n");
    copyText(line, sizeof(line), p, len);
    if (parseStationLine(line, name, sizeof(name), url, sizeof(url))) addStation(name, url);
    p += len;
    if (*p == '\n') ++p;
  }
}

size_t radioLoadStations() {
  if (!stations) {
    stations = (RadioStation *)heap_caps_malloc(sizeof(RadioStation) * MAX_STATIONS, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!stations) return 0;
  }
  stationCount = 0;
  FILE *f = stationsPath[0] ? fopen(stationsPath, "r") : nullptr;
  if (!f && stationsPath[0]) {                       // first time: write the starter list
    FILE *w = fopen(stationsPath, "w");
    if (w) {
      fputs(DEFAULT_STATIONS, w);
      fclose(w);
      Serial.printf("[RADIO] Created %s with a starter list\n", stationsPath);
      f = fopen(stationsPath, "r");
    }
  }
  if (f) {
    char line[384], name[sizeof(RadioStation::name)], url[sizeof(RadioStation::url)];
    while (fgets(line, sizeof(line), f)) {
      if (parseStationLine(line, name, sizeof(name), url, sizeof(url))) addStation(name, url);
    }
    fclose(f);
  } else {
    Serial.println("[RADIO] Stations file not available; using the starter list");
    parseText(DEFAULT_STATIONS);
  }
  Serial.printf("[RADIO] %u station(s)\n", (unsigned)stationCount);
  return stationCount;
}

size_t radioStationCount() { return stationCount; }
const RadioStation *radioStation(size_t index) { return index < stationCount ? &stations[index] : nullptr; }

// ------------------------------------------------------------------ public
void radioBegin(const char *path, size_t bufferBytes, size_t prebufferBytes, const char *userAgent) {
  strlcpy(stationsPath, path ? path : "", sizeof(stationsPath));
  if (userAgent) strlcpy(agent, userAgent, sizeof(agent));
  if (bufferBytes >= 32 * 1024) bufferSize = bufferBytes;
  prebufferSize = prebufferBytes < bufferSize / 2 ? prebufferBytes : bufferSize / 2;
  if (prebufferSize < 4096) prebufferSize = 4096;
}

void radioPlay(size_t index) {
  if (index >= stationCount || !ensureStarted()) return;
  if (!wifiHeld && wifiStationBegin()) {               // v0.25.2: Wi-Fi on, here in the loop task
    wifiHeld = true;
    WiFi.setSleep(false);                              // steadier streaming
    Serial.println("[RADIO] Wi-Fi on");
  }
  gate = true;                                       // the caller holds the player lock
  portENTER_CRITICAL(&mux);
  requested = (int)index;
  strlcpy(requestedUrl, stations[index].url, sizeof(requestedUrl));
  ++requestSeq;
  nowPlaying[0] = 0;
  message[0] = 0;
  codec = RADIO_CODEC_NONE;
  portEXIT_CRITICAL(&mux);
  current = (int)index;
  state = RADIO_CONNECTING;
  ++changes;
  Serial.printf("[RADIO] Station %u: %s\n  %s\n", (unsigned)index + 1, stations[index].name, stations[index].url);
  xTaskNotifyGive(task);
}

void radioStop() {
  if (!task) return;
  gate = true;
  portENTER_CRITICAL(&mux);
  requested = -1;
  ++requestSeq;
  portEXIT_CRITICAL(&mux);
  current = -1;
  ++changes;
  xTaskNotifyGive(task);
}

bool radioBusy() { return wifiHeld || inSession; }

// v0.25.2: from loop(). Wi-Fi goes off once the radio is stopped or has given up.
void radioService() {
  if (!wifiHeld || inSession) return;
  if (requested >= 0 && finishedSeq != requestSeq) return;   // a station is (about to be) playing
  WiFi.setSleep(true);
  wifiStationEnd();                                  // stays on if the weather is using it
  wifiHeld = false;
  Serial.println("[RADIO] Wi-Fi released");
}
int radioCurrentIndex() { return current; }
RadioState radioState() { return state; }

const char *radioStateWord() {
  switch (state) {
    case RADIO_CONNECTING:
    case RADIO_BUFFERING: return "LOADING";
    case RADIO_PLAYING: return "LIVE";
    case RADIO_RETRYING: return "RETRY";
    case RADIO_FAILED: return "FAILED";
    default: return "OFF";
  }
}

void radioMessage(char *out, size_t capacity) {
  portENTER_CRITICAL(&mux);
  strlcpy(out, message, capacity);
  portEXIT_CRITICAL(&mux);
}

void radioNowPlaying(char *out, size_t capacity) {
  portENTER_CRITICAL(&mux);
  strlcpy(out, nowPlaying, capacity);
  portEXIT_CRITICAL(&mux);
}

uint8_t radioBufferPercent() {
  if (!buffer) return 0;
  size_t n = xStreamBufferBytesAvailable(buffer);
  return (uint8_t)((n * 100) / bufferSize);
}

uint32_t radioChangeCount() { return changes; }
uint32_t radioBitrateKbps() { return bitrate; }
RadioCodec radioCodec() { return codec; }
