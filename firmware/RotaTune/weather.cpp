// RotaTune weather screen (v0.23.0). See weather.h.
//
// The weather is fetched by a small task of its own (so the player keeps
// running while it waits for the network), into a WeatherData that the screen
// then draws. Three pages: NOW, NEXT HOURS, NEXT DAYS; the knob or a swipe
// turns the page.
#include <Arduino.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <algorithm>
#include "esp_heap_caps.h"
#include "arcade_internal.h"
#include "wifi_manager.h"
#include "weather.h"

static constexpr char SETTINGS_FILE[] = "/sdcard/Music_Library/weather.txt";
static constexpr uint32_t CONNECT_TIMEOUT_MS = 20000;
static constexpr uint32_t REFRESH_MS = 30UL * 60 * 1000;     // fetch again after 30 minutes
static constexpr int DAYS = 7, HOURS = 14, HOUR_ROWS = 6;

// ------------------------------------------------------------------- data
struct WeatherData {
  bool valid = false;
  bool metric = false;
  char place[100] = "";
  char updated[12] = "";                     // "7:15 AM"
  float temp = 0, feels = 0, wind = 0;
  int humidity = 0, windDir = 0, code = 0;
  bool isDay = true;
  int days = 0;
  char dayName[DAYS][6];
  int dayCode[DAYS], dayRain[DAYS];
  float dayHi[DAYS], dayLo[DAYS];
  int hours = 0;                             // from the current hour on
  char hourLabel[HOURS][8];
  int hourCode[HOURS], hourRain[HOURS];
  bool hourDay[HOURS];
  float hourTemp[HOURS];
};

static WeatherData shown;                    // on the screen
static WeatherData fetched;                  // filled by the task
static uint32_t shownAtMs = 0;

enum TaskState : uint8_t { TASK_IDLE, TASK_RUNNING, TASK_DONE, TASK_FAILED };
static volatile TaskState taskState = TASK_IDLE;
static char taskMessage[64] = "";            // what the task is doing / why it failed
static volatile uint32_t taskMessageCount = 0;

static void setMessage(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(taskMessage, sizeof(taskMessage), fmt, ap);
  va_end(ap);
  taskMessageCount = taskMessageCount + 1;
  Serial.printf("[WEATHER] %s\n", taskMessage);
}

// --------------------------------------------------------------- settings
struct WeatherSettings { char location[64]; bool metric; };

static void trim(char *s) {
  char *b = s;
  while (*b && isspace((unsigned char)*b)) ++b;
  memmove(s, b, strlen(b) + 1);
  size_t n = strlen(s);
  while (n && isspace((unsigned char)s[n - 1])) s[--n] = 0;
}

static void readSettings(WeatherSettings &ws) {
  ws.location[0] = 0;
  ws.metric = false;
  FILE *f = fopen(SETTINGS_FILE, "r");
  if (!f) {                                  // leave a file to fill in
    f = fopen(SETTINGS_FILE, "w");
    if (f) {
      fputs("# RotaTune weather settings\n"
            "# Put your town after location =, for example:\n"
            "#   location = Columbus, OH\n"
            "#   location = London, United Kingdom\n"
            "# or leave it empty to work it out from your internet address.\n"
            "location =\n"
            "# F for Fahrenheit and mph, C for Celsius and km/h\n"
            "units = F\n", f);
      fclose(f);
    }
    return;
  }
  char line[128];
  while (fgets(line, sizeof(line), f)) {
    trim(line);
    if (!line[0] || line[0] == '#') continue;
    char *eq = strchr(line, '=');
    if (!eq) continue;
    *eq = 0;
    char *key = line, *val = eq + 1;
    trim(key);
    trim(val);
    if (!strcasecmp(key, "location")) strlcpy(ws.location, val, sizeof(ws.location));
    else if (!strcasecmp(key, "units")) ws.metric = (toupper((unsigned char)val[0]) == 'C');
  }
  fclose(f);
}

// ------------------------------------------------------------ http + JSON
static bool httpGet(const String &url, String &body) {
  HTTPClient http;
  http.setTimeout(10000);
  http.setConnectTimeout(8000);
  if (!http.begin(url)) return false;
  int code = http.GET();
  bool ok = code == 200;
  if (ok) body = http.getString();
  else Serial.printf("[WEATHER] HTTP %d for %s\n", code, url.c_str());
  http.end();
  return ok && body.length() > 0;
}

static String urlEncode(const char *s) {
  String out;
  for (; *s; ++s) {
    unsigned char c = (unsigned char)*s;
    if (isalnum(c) || c == '-' || c == '_' || c == '.') out += (char)c;
    else { char b[4]; snprintf(b, sizeof(b), "%%%02X", c); out += b; }
  }
  return out;
}

// Finds "key": between from and to; returns the character after the colon.
static const char *findKey(const char *from, const char *to, const char *key) {
  char pat[48];
  snprintf(pat, sizeof(pat), "\"%s\":", key);
  size_t n = strlen(pat);
  for (const char *p = from; p && p + n <= to; ++p) {
    p = (const char *)memchr(p, '"', to - p);
    if (!p || p + n > to) return nullptr;
    if (!memcmp(p, pat, n)) return p + n;
  }
  return nullptr;
}

static bool getNumber(const char *from, const char *to, const char *key, float &out) {
  const char *p = findKey(from, to, key);
  if (!p) return false;
  while (p < to && isspace((unsigned char)*p)) ++p;
  if (p >= to || *p == 'n') return false;    // null
  out = strtof(p, nullptr);
  return true;
}

static bool getString(const char *from, const char *to, const char *key, char *out, size_t len) {
  const char *p = findKey(from, to, key);
  if (!p) return false;
  while (p < to && *p != '"') ++p;
  if (p >= to) return false;
  ++p;
  size_t i = 0;
  while (p < to && *p != '"' && i + 1 < len) {
    if (*p == '\\' && p + 1 < to) ++p;
    out[i++] = *p++;
  }
  out[i] = 0;
  return true;
}

// The object that follows "name":{ ... } (no nested objects inside).
static bool section(const char *body, const char *name, const char *&from, const char *&to) {
  const char *p = findKey(body, body + strlen(body), name);
  if (!p) return false;
  while (*p && *p != '{') ++p;
  if (!*p) return false;
  const char *e = strchr(p, '}');
  if (!e) return false;
  from = p;
  to = e;
  return true;
}

// Numbers from "key":[a,b,...]; null becomes NAN. Returns how many.
static int getNumbers(const char *from, const char *to, const char *key, float *out, int max) {
  const char *p = findKey(from, to, key);
  if (!p) return 0;
  while (p < to && *p != '[') ++p;
  int n = 0;
  ++p;
  while (p < to && *p != ']' && n < max) {
    while (p < to && (isspace((unsigned char)*p) || *p == ',')) ++p;
    if (*p == ']') break;
    if (*p == 'n') { out[n++] = NAN; p += 4; continue; }
    char *e;
    out[n++] = strtof(p, &e);
    if (e == p) break;
    p = e;
  }
  return n;
}

// Strings from "key":["a","b",...]. Returns how many.
static int getStrings(const char *from, const char *to, const char *key, char (*out)[20], int max) {
  const char *p = findKey(from, to, key);
  if (!p) return 0;
  while (p < to && *p != '[') ++p;
  int n = 0;
  while (p < to && *p != ']' && n < max) {
    p = (const char *)memchr(p, '"', to - p);
    if (!p) break;
    const char *e = (const char *)memchr(p + 1, '"', to - p - 1);
    if (!e) break;
    size_t len = e - p - 1;
    if (len > 19) len = 19;
    memcpy(out[n], p + 1, len);
    out[n++][len] = 0;
    p = e + 1;
    while (p < to && (*p == ',' || isspace((unsigned char)*p))) ++p;
  }
  return n;
}

// ---------------------------------------------------------------- location
static const char *const US_STATES[][2] = {
  {"AL","Alabama"},{"AK","Alaska"},{"AZ","Arizona"},{"AR","Arkansas"},{"CA","California"},{"CO","Colorado"},
  {"CT","Connecticut"},{"DE","Delaware"},{"DC","District of Columbia"},{"FL","Florida"},{"GA","Georgia"},
  {"HI","Hawaii"},{"ID","Idaho"},{"IL","Illinois"},{"IN","Indiana"},{"IA","Iowa"},{"KS","Kansas"},
  {"KY","Kentucky"},{"LA","Louisiana"},{"ME","Maine"},{"MD","Maryland"},{"MA","Massachusetts"},
  {"MI","Michigan"},{"MN","Minnesota"},{"MS","Mississippi"},{"MO","Missouri"},{"MT","Montana"},
  {"NE","Nebraska"},{"NV","Nevada"},{"NH","New Hampshire"},{"NJ","New Jersey"},{"NM","New Mexico"},
  {"NY","New York"},{"NC","North Carolina"},{"ND","North Dakota"},{"OH","Ohio"},{"OK","Oklahoma"},
  {"OR","Oregon"},{"PA","Pennsylvania"},{"RI","Rhode Island"},{"SC","South Carolina"},{"SD","South Dakota"},
  {"TN","Tennessee"},{"TX","Texas"},{"UT","Utah"},{"VT","Vermont"},{"VA","Virginia"},{"WA","Washington"},
  {"WV","West Virginia"},{"WI","Wisconsin"},{"WY","Wyoming"},{"PR","Puerto Rico"},
};

// Does one part of what you wrote ("OH", "Ohio", "USA") match this result?
static bool partMatches(const char *part, const char *admin1, const char *country, const char *cc) {
  if (!strcasecmp(part, admin1) || !strcasecmp(part, country) || !strcasecmp(part, cc)) return true;
  if (!strcasecmp(part, "USA") || !strcasecmp(part, "United States of America")) return !strcasecmp(cc, "US");
  if (!strcasecmp(part, "UK")) return !strcasecmp(cc, "GB");
  for (auto &st : US_STATES) if (!strcasecmp(part, st[0]) && !strcasecmp(admin1, st[1])) return true;
  return false;
}

// "Columbus, OH" -> coordinates, using Open-Meteo's place search. The town
// goes in the search; the rest picks among towns of that name.
static bool lookUpPlace(const char *query, float &lat, float &lon, char *place, size_t placeLen) {
  char buf[64];
  strlcpy(buf, query, sizeof(buf));
  char *parts[4];
  int nParts = 0;
  for (char *tok = strtok(buf, ","); tok && nParts < 4; tok = strtok(nullptr, ",")) { trim(tok); if (*tok) parts[nParts++] = tok; }
  if (!nParts) return false;
  String body;
  if (!httpGet(String("http://geocoding-api.open-meteo.com/v1/search?count=10&language=en&format=json&name=") + urlEncode(parts[0]), body))
    return false;
  const char *b = body.c_str(), *end = b + body.length();
  bool found = false;
  for (const char *p = strstr(b, "{\"id\":"); p; p = strstr(p + 1, "{\"id\":")) {
    const char *next = strstr(p + 1, "{\"id\":");
    const char *to = next ? next : end;
    char name[48] = "", admin1[48] = "", country[48] = "", cc[8] = "";
    float la, lo;
    if (!getNumber(p, to, "latitude", la) || !getNumber(p, to, "longitude", lo)) continue;
    getString(p, to, "name", name, sizeof(name));
    getString(p, to, "admin1", admin1, sizeof(admin1));
    getString(p, to, "country", country, sizeof(country));
    getString(p, to, "country_code", cc, sizeof(cc));
    bool all = true;
    for (int i = 1; i < nParts; ++i) if (!partMatches(parts[i], admin1, country, cc)) all = false;
    if (all || !found) {                       // the first result, unless a later one fits better
      lat = la;
      lon = lo;
      if (admin1[0]) snprintf(place, placeLen, "%s, %s", name, admin1);
      else strlcpy(place, name, placeLen);
      found = true;
      if (all) break;
    }
  }
  return found;
}

// Where are we, from the internet address.
static bool lookUpByAddress(float &lat, float &lon, char *place, size_t placeLen) {
  String body;
  if (!httpGet("http://ip-api.com/json/?fields=status,city,regionName,lat,lon", body)) return false;
  const char *b = body.c_str(), *end = b + body.length();
  char status[16] = "", city[48] = "", region[48] = "";
  getString(b, end, "status", status, sizeof(status));
  if (strcmp(status, "success") || !getNumber(b, end, "lat", lat) || !getNumber(b, end, "lon", lon)) return false;
  getString(b, end, "city", city, sizeof(city));
  getString(b, end, "regionName", region, sizeof(region));
  if (region[0]) snprintf(place, placeLen, "%s, %s", city, region);
  else strlcpy(place, city, placeLen);
  return true;
}

// ----------------------------------------------------------------- times
static int weekday(int y, int m, int d) {         // 0 = Sunday
  static const int t[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
  if (m < 3) y -= 1;
  return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

static void clockText(const char *iso, bool metric, char *out, size_t len, bool withMinutes) {
  const char *t = strchr(iso, 'T');
  int h = t ? atoi(t + 1) : 0, m = t ? atoi(t + 4) : 0;
  if (metric) {
    if (withMinutes) snprintf(out, len, "%02d:%02d", h, m);
    else snprintf(out, len, "%02d:00", h);
  } else {
    int h12 = h % 12 ? h % 12 : 12;
    if (withMinutes) snprintf(out, len, "%d:%02d %s", h12, m, h < 12 ? "AM" : "PM");
    else snprintf(out, len, "%d %s", h12, h < 12 ? "AM" : "PM");
  }
}

// ---------------------------------------------------------------- the task
static bool fetchForecast(float lat, float lon, bool metric, WeatherData &w) {
  char url[640];
  snprintf(url, sizeof(url),
           "http://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
           "&current=temperature_2m,apparent_temperature,relative_humidity_2m,weather_code,wind_speed_10m,wind_direction_10m,is_day"
           "&hourly=temperature_2m,precipitation_probability,weather_code,is_day"
           "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max"
           "&timezone=auto&forecast_days=7&past_hours=1&forecast_hours=%d%s",
           lat, lon, HOURS + 1, metric ? "" : "&temperature_unit=fahrenheit&wind_speed_unit=mph");
  String body;
  if (!httpGet(url, body)) return false;
  const char *b = body.c_str(), *from, *to;
  float v;
  // Now.
  if (!section(b, "current", from, to)) return false;
  char now[20] = "";
  getString(from, to, "time", now, sizeof(now));
  if (!getNumber(from, to, "temperature_2m", w.temp)) return false;
  if (!getNumber(from, to, "apparent_temperature", w.feels)) w.feels = w.temp;
  w.humidity = getNumber(from, to, "relative_humidity_2m", v) ? (int)lroundf(v) : 0;
  w.code = getNumber(from, to, "weather_code", v) ? (int)v : 0;
  w.wind = getNumber(from, to, "wind_speed_10m", v) ? v : 0;
  w.windDir = getNumber(from, to, "wind_direction_10m", v) ? (int)v : 0;
  w.isDay = getNumber(from, to, "is_day", v) ? v > 0.5f : true;
  clockText(now, w.metric, w.updated, sizeof(w.updated), true);
  // Next hours, from the current hour on.
  if (section(b, "hourly", from, to)) {
    static char times[HOURS + 2][20];
    float temp[HOURS + 2], rain[HOURS + 2], code[HOURS + 2], day[HOURS + 2];
    int n = getStrings(from, to, "time", times, HOURS + 2);
    int nt = getNumbers(from, to, "temperature_2m", temp, HOURS + 2);
    int nr = getNumbers(from, to, "precipitation_probability", rain, HOURS + 2);
    int nc = getNumbers(from, to, "weather_code", code, HOURS + 2);
    int nd = getNumbers(from, to, "is_day", day, HOURS + 2);
    int start = 0;
    while (start < n && strncmp(times[start], now, 13) < 0) ++start;   // same "YYYY-MM-DDTHH"
    w.hours = 0;
    for (int i = start; i < n && i < nt && w.hours < HOURS; ++i, ++w.hours) {
      clockText(times[i], w.metric, w.hourLabel[w.hours], sizeof(w.hourLabel[0]), false);
      w.hourTemp[w.hours] = temp[i];
      w.hourRain[w.hours] = (i < nr && !isnan(rain[i])) ? (int)rain[i] : 0;
      w.hourCode[w.hours] = (i < nc && !isnan(code[i])) ? (int)code[i] : 0;
      w.hourDay[w.hours] = (i < nd && !isnan(day[i])) ? day[i] > 0.5f : true;
    }
  }
  // Next days.
  if (section(b, "daily", from, to)) {
    static char dates[DAYS][20];
    float hi[DAYS], lo[DAYS], code[DAYS], rain[DAYS];
    int n = getStrings(from, to, "time", dates, DAYS);
    int nh = getNumbers(from, to, "temperature_2m_max", hi, DAYS);
    int nl = getNumbers(from, to, "temperature_2m_min", lo, DAYS);
    int nc = getNumbers(from, to, "weather_code", code, DAYS);
    int nr = getNumbers(from, to, "precipitation_probability_max", rain, DAYS);
    static const char *const NAMES[] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
    w.days = 0;
    for (int i = 0; i < n && i < nh && i < nl; ++i, ++w.days) {
      int y = atoi(dates[i]), m = atoi(dates[i] + 5), d = atoi(dates[i] + 8);
      strlcpy(w.dayName[i], i == 0 ? "TODAY" : NAMES[weekday(y, m, d)], sizeof(w.dayName[0]));
      w.dayHi[i] = hi[i];
      w.dayLo[i] = lo[i];
      w.dayCode[i] = (i < nc && !isnan(code[i])) ? (int)code[i] : 0;
      w.dayRain[i] = (i < nr && !isnan(rain[i])) ? (int)rain[i] : 0;
    }
  }
  return true;
}

static void weatherTask(void *) {
  WeatherSettings ws;
  readSettings(ws);
  WeatherData &w = fetched;
  w = WeatherData();
  w.metric = ws.metric;
  bool ok = false;
  if (!wifiStationBegin()) {
    setMessage("Wi-Fi not set up: add wifi_credentials.h");
  } else {
    setMessage("Connecting to Wi-Fi...");
    uint32_t t0 = millis();
    while (!wifiStationConnected() && millis() - t0 < CONNECT_TIMEOUT_MS) vTaskDelay(pdMS_TO_TICKS(100));
    if (!wifiStationConnected()) {
      setMessage("Could not join %s", wifiManagerNetworkName());
    } else {
      // Where: remembered from last time if the settings did not change.
      float lat = 0, lon = 0;
      bool haveLoc = false;
      Preferences prefs;
      prefs.begin("weather", false);
      String key = ws.location[0] ? String(ws.location) : String("(auto)");
      if (ws.location[0] && prefs.getString("query", "") == key) {
        lat = prefs.getFloat("lat", 0);
        lon = prefs.getFloat("lon", 0);
        strlcpy(w.place, prefs.getString("place", "").c_str(), sizeof(w.place));
        haveLoc = true;
      }
      if (!haveLoc) {
        setMessage("Finding %s...", ws.location[0] ? ws.location : "your location");
        haveLoc = ws.location[0] ? lookUpPlace(ws.location, lat, lon, w.place, sizeof(w.place))
                                 : lookUpByAddress(lat, lon, w.place, sizeof(w.place));
        if (haveLoc) {
          prefs.putString("query", key);
          prefs.putFloat("lat", lat);
          prefs.putFloat("lon", lon);
          prefs.putString("place", w.place);
        }
      }
      prefs.end();
      if (!haveLoc) {
        setMessage(ws.location[0] ? "Place not found: %s" : "Could not work out where you are%s", ws.location);
      } else {
        setMessage("Getting the weather...");
        ok = fetchForecast(lat, lon, ws.metric, w);
        if (!ok) setMessage("Weather service did not answer");
        else w.valid = true;
      }
    }
    wifiStationEnd();                         // Wi-Fi off again straight away
  }
  Serial.printf("[WEATHER] %s. Internal RAM free: %u\n", ok ? "Done" : "Failed",
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
  taskState = ok ? TASK_DONE : TASK_FAILED;
  vTaskDelete(nullptr);
}

static uint32_t lastAttemptMs = 0;

static void startFetch() {
  if (taskState == TASK_RUNNING) return;
  lastAttemptMs = millis();
  taskState = TASK_RUNNING;
  setMessage("Starting...");
  if (xTaskCreatePinnedToCore(weatherTask, "weather", 8192, nullptr, 1, nullptr, 0) != pdPASS) {
    setMessage("Not enough memory");
    Serial.printf("[WEATHER] Could not start: internal RAM free %u, largest block %u\n",   // v0.25.2
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    taskState = TASK_FAILED;
  }
}

bool weatherBusy() { return taskState == TASK_RUNNING; }

// ----------------------------------------------------------------- drawing
static constexpr uint16_t C_BG = 0x0000, C_TEXT = 0xFFFF, C_DIM = 0x8C71, C_FAINT = 0x4208;
static constexpr uint16_t C_SUN = 0xFE60, C_MOON = 0xEF7B, C_CLOUD = 0xCE79, C_DARK_CLOUD = 0x7BEF;
static constexpr uint16_t C_RAIN = 0x5D7F, C_SNOW = 0xFFFF, C_BOLT = 0xFFE0, C_HI = 0xFD20, C_LO = 0x5D7F;

static void fillTriangle(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c) {
  if (y0 > y1) { std::swap(x0, x1); std::swap(y0, y1); }
  if (y1 > y2) { std::swap(x1, x2); std::swap(y1, y2); }
  if (y0 > y1) { std::swap(x0, x1); std::swap(y0, y1); }
  for (int y = y0; y <= y2; ++y) {
    float xa = y2 == y0 ? x0 : x0 + (float)(x2 - x0) * (y - y0) / (y2 - y0);
    float xb = y < y1 ? (y1 == y0 ? x1 : x0 + (float)(x1 - x0) * (y - y0) / (y1 - y0))
                      : (y2 == y1 ? x1 : x1 + (float)(x2 - x1) * (y - y1) / (y2 - y1));
    if (xa > xb) std::swap(xa, xb);
    Display.fillRect((int)lroundf(xa), y, (int)lroundf(xb) - (int)lroundf(xa) + 1, 1, c);
  }
}

static void thickLine(float x0, float y0, float x1, float y1, int r, uint16_t c) {
  int steps = (int)(fmaxf(fabsf(x1 - x0), fabsf(y1 - y0))) + 1;
  for (int i = 0; i <= steps; ++i) {
    float t = (float)i / steps;
    Display.fillCircle((int)lroundf(x0 + (x1 - x0) * t), (int)lroundf(y0 + (y1 - y0) * t), r, c);
  }
}

static void drawSun(int cx, int cy, float s) {
  int r = (int)(17 * s);
  for (int i = 0; i < 8; ++i) {
    float a = i * (float)M_PI / 4;
    thickLine(cx + cosf(a) * 23 * s, cy + sinf(a) * 23 * s, cx + cosf(a) * 31 * s, cy + sinf(a) * 31 * s,
              s > 0.5f ? 2 : 1, C_SUN);
  }
  Display.fillCircle(cx, cy, r, C_SUN);
}

static void drawMoon(int cx, int cy, float s) {
  Display.fillCircle(cx, cy, (int)(20 * s), C_MOON);
  Display.fillCircle(cx + (int)(10 * s), cy - (int)(7 * s), (int)(17 * s), C_BG);
}

static void drawCloud(int cx, int cy, float s, uint16_t c) {
  Display.fillCircle(cx - (int)(17 * s), cy + (int)(5 * s), (int)(13 * s), c);
  Display.fillCircle(cx + (int)(2 * s), cy - (int)(5 * s), (int)(19 * s), c);
  Display.fillCircle(cx + (int)(20 * s), cy + (int)(6 * s), (int)(12 * s), c);
  Display.fillRect(cx - (int)(17 * s), cy + (int)(5 * s), (int)(37 * s), (int)(13 * s) + 1, c);
}

// A weather picture about 80 * s pixels across, centred on cx, cy.
static void drawIcon(int cx, int cy, float s, int code, bool day) {
  auto sky = [&](int dx, int dy, float k) { if (day) drawSun(cx + dx, cy + dy, s * k); else drawMoon(cx + dx, cy + dy, s * k); };
  int cloudY = cy - (int)(6 * s);
  if (code <= 1) {                                       // clear, mainly clear
    sky(0, 0, 1.15f);
    if (code == 1) drawCloud(cx + (int)(18 * s), cy + (int)(16 * s), s * 0.55f, C_CLOUD);
    return;
  }
  if (code == 2) {                                       // partly cloudy
    sky(-(int)(14 * s), -(int)(12 * s), 0.9f);
    drawCloud(cx + (int)(6 * s), cy + (int)(8 * s), s, C_CLOUD);
    return;
  }
  bool storm = code >= 95;
  drawCloud(cx, cloudY, s, storm ? C_DARK_CLOUD : code == 3 ? C_CLOUD : 0xB596);
  int base = cloudY + (int)(22 * s);
  if (code == 45 || code == 48) {                        // fog
    for (int i = 0; i < 3; ++i) Display.fillRect(cx - (int)(26 * s), base + (int)(i * 8 * s), (int)(52 * s), s > 0.5f ? 3 : 2, C_DIM);
  } else if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82)) {   // drizzle, rain, showers
    bool drizzle = code <= 57;
    bool freezing = code == 56 || code == 57 || code == 66 || code == 67;
    for (int i = -1; i <= 1; ++i) {
      int x = cx + (int)(i * 15 * s);
      if (drizzle) { Display.fillCircle(x, base + (int)(6 * s), s > 0.5f ? 3 : 1, freezing ? C_SNOW : C_RAIN); }
      else thickLine(x + 4 * s, base + 2 * s, x - 4 * s, base + 18 * s, s > 0.5f ? 2 : 1, freezing ? C_SNOW : C_RAIN);
    }
  } else if ((code >= 71 && code <= 77) || code == 85 || code == 86) {     // snow
    for (int i = -1; i <= 1; ++i)
      for (int j = 0; j < 2; ++j)
        Display.fillCircle(cx + (int)((i * 15 + j * 7) * s), base + (int)((4 + j * 11) * s), s > 0.5f ? 3 : 1, C_SNOW);
  } else if (storm) {                                    // thunderstorm
    int x = cx, y = base - (int)(4 * s);
    fillTriangle(x + (int)(4 * s), y, x - (int)(10 * s), y + (int)(16 * s), x + (int)(2 * s), y + (int)(16 * s), C_BOLT);
    fillTriangle(x - (int)(2 * s), y + (int)(12 * s), x + (int)(10 * s), y + (int)(12 * s), x - (int)(6 * s), y + (int)(32 * s), C_BOLT);
  }
}

static const char *describe(int code) {
  switch (code) {
    case 0: return "CLEAR";
    case 1: return "MOSTLY CLEAR";
    case 2: return "PARTLY CLOUDY";
    case 3: return "CLOUDY";
    case 45: case 48: return "FOG";
    case 51: case 53: case 55: return "DRIZZLE";
    case 56: case 57: return "FREEZING DRIZZLE";
    case 61: return "LIGHT RAIN";
    case 63: return "RAIN";
    case 65: return "HEAVY RAIN";
    case 66: case 67: return "FREEZING RAIN";
    case 71: return "LIGHT SNOW";
    case 73: return "SNOW";
    case 75: return "HEAVY SNOW";
    case 77: return "SNOW GRAINS";
    case 80: case 81: return "SHOWERS";
    case 82: return "HEAVY SHOWERS";
    case 85: case 86: return "SNOW SHOWERS";
    case 95: return "THUNDERSTORM";
    case 96: case 99: return "STORM AND HAIL";
    default: return "";
  }
}

static const char *compass(int deg) {
  static const char *const D[] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
  return D[((deg + 22) % 360) / 45];
}

// Text followed by a small degree ring. Returns the width used.
static int drawDegrees(int x, int y, float value, uint16_t color, uint8_t size) {
  char buf[12];
  snprintf(buf, sizeof(buf), "%d", (int)lroundf(value));
  int w = Display.drawString(x, y, buf, color, C_BG, size);
  int h = Display.textHeight(size);
  int r = size >= 6 ? 6 : size >= 3 ? 4 : 3;
  int cx = x + w + r + 1, cy = y + h / 4 + r / 2;
  Display.fillCircle(cx, cy, r, color);
  Display.fillCircle(cx, cy, r - (size >= 6 ? 3 : 2), C_BG);
  return w + 2 * r + 3;
}

static int degreesWidth(float value, uint8_t size) {
  char buf[12];
  snprintf(buf, sizeof(buf), "%d", (int)lroundf(value));
  int r = size >= 6 ? 6 : size >= 3 ? 4 : 3;
  return Display.textWidth(buf, size) + 2 * r + 3;
}

static const ArcadeButton BACK_BUTTON = { 135, 14, 90, 28 };
static constexpr int PAGES = 3;
static constexpr int FOOTER_W = 220;                  // widest footer text (pixels)

class WeatherApp : public ArcadeGame {
public:
  void init() override {}
  void showStartScreen() override {
    _page = 0;
    if (shown.valid) draw();
    if (!shown.valid || millis() - shownAtMs > REFRESH_MS) startFetch();
    _msgSeen = taskMessageCount;
    if (!shown.valid) draw();
  }
  void update(uint32_t) override {
    if (taskState == TASK_DONE) {
      shown = fetched;
      shownAtMs = millis();
      taskState = TASK_IDLE;
      _failed = false;
      draw();
    } else if (taskState == TASK_FAILED) {
      taskState = TASK_IDLE;
      _failed = true;
      draw();
    } else if (_msgSeen != taskMessageCount) {
      _msgSeen = taskMessageCount;
      if (!shown.valid) draw();
      else drawFooter();
    } else if (shown.valid && taskState == TASK_IDLE && millis() - shownAtMs > REFRESH_MS &&
               millis() - lastAttemptMs > 5UL * 60 * 1000) {      // after a failure, wait 5 minutes
      _failed = false;
      startFetch();
    }
  }
  void onKnob(int steps) override { turn(steps > 0 ? 1 : -1); }
  void onSwipe(int dx, int dy) override { if (abs(dx) > abs(dy)) turn(dx < 0 ? 1 : -1); }
  void onTap(int x, int y) override {
    if (arcadeHit(BACK_BUTTON, x, y)) { exitRequested = true; return; }
    if (y > 276 && taskState != TASK_RUNNING) { _failed = false; startFetch(); draw(); }   // tap the bottom line: update now
  }
  void onLongPress() override { exitRequested = true; }
private:
  int _page = 0;
  uint32_t _msgSeen = 0;
  bool _failed = false;

  void turn(int d) {
    if (!shown.valid) return;
    _page = (_page + d + PAGES) % PAGES;
    draw();
  }

  // v0.23.2: two short lines (the round screen is narrow down there):
  // "UPDATED 7:15 AM" and the data credit, then the page dots.
  void drawFooter() {
    Display.fillRect(40, 280, 280, 60, C_BG);
    char buf[80];
    if (taskState == TASK_RUNNING || _failed) strlcpy(buf, taskMessage, sizeof(buf));
    else snprintf(buf, sizeof(buf), "UPDATED %s", shown.updated);
    // Keep it inside the circle: shorten with "..." if needed.
    if (Display.textWidth(buf, 1) > FOOTER_W) {
      size_t n = strlen(buf);
      while (n > 4 && Display.textWidth(buf, 1) > FOOTER_W) { buf[--n] = 0; buf[n - 1] = buf[n - 2] = buf[n - 3] = '.'; }
    }
    Display.drawCenteredString(282, buf, _failed ? COLOR_TEXT_RED : C_FAINT | 0x2104, C_BG, 1);
    Display.drawCenteredString(300, "OPEN-METEO.COM", C_FAINT, C_BG, 1);   // data CC BY 4.0
    for (int i = 0; i < PAGES; ++i)                       // page dots
      Display.fillCircle(166 + i * 14, 328, 4, i == _page ? C_TEXT : C_FAINT);
  }

  void drawStatus() {
    Display.fillScreen(C_BG);
    arcadeDrawButton(BACK_BUTTON, "BACK", COLOR_TEXT_GRAY, false, 1);
    Display.drawCenteredString(110, "WEATHER", COLOR_TEXT_CYAN, C_BG, 4);
    drawIcon(180, 180, 0.7f, 2, true);
    const char *msg = taskMessage[0] ? taskMessage : "Starting...";
    // Long messages go on two lines.
    char a[64], b2[64] = "";
    strlcpy(a, msg, sizeof(a));
    if (Display.textWidth(a, 1) > 250) {
      char *sp = strrchr(a, ' ');
      while (sp && Display.textWidth(a, 1) > 250) { *sp = 0; strlcpy(b2, msg + (sp - a) + 1, sizeof(b2)); sp = strrchr(a, ' '); }
    }
    uint16_t c = _failed ? COLOR_TEXT_RED : C_TEXT;
    Display.drawCenteredString(232, a, c, C_BG, 1);
    if (b2[0]) Display.drawCenteredString(252, b2, c, C_BG, 1);
    if (_failed) Display.drawCenteredString(290, "TAP HERE TO TRY AGAIN", C_DIM, C_BG, 1);
  }

  void drawHeader(const char *title) {
    Display.fillScreen(C_BG);
    arcadeDrawButton(BACK_BUTTON, "BACK", COLOR_TEXT_GRAY, false, 1);
    char place[100];
    strlcpy(place, title, sizeof(place));
    while (strlen(place) > 4 && Display.textWidth(place, 2) > 250) place[strlen(place) - 1] = 0;
    Display.drawCenteredString(50, place, C_TEXT, C_BG, 2);
  }

  void drawNow() {
    const WeatherData &w = shown;
    drawHeader(w.place);
    drawIcon(112, 128, 1.0f, w.code, w.isDay);
    int tw = degreesWidth(w.temp, 6);
    int tx = 250 - tw / 2;
    if (tx + tw > 330) tx = 330 - tw;
    drawDegrees(tx, 84, w.temp, C_TEXT, 6);
    char buf[40];
    int fw = Display.textWidth("FEELS ", 1) + degreesWidth(w.feels, 1);
    int fx = 250 - fw / 2;
    fx += Display.drawString(fx, 150, "FEELS ", C_DIM, C_BG, 1);
    drawDegrees(fx, 150, w.feels, C_DIM, 1);
    Display.drawCenteredString(184, describe(w.code), C_TEXT, C_BG, 3);
    // Today's high and low.
    if (w.days) {
      int hw = Display.textWidth("HIGH ", 2) + degreesWidth(w.dayHi[0], 2) + 20 + Display.textWidth("LOW ", 2) + degreesWidth(w.dayLo[0], 2);
      int x = 180 - hw / 2;
      x += Display.drawString(x, 220, "HIGH ", C_DIM, C_BG, 2);
      x += drawDegrees(x, 220, w.dayHi[0], C_HI, 2) + 20;
      x += Display.drawString(x, 220, "LOW ", C_DIM, C_BG, 2);
      drawDegrees(x, 220, w.dayLo[0], C_LO, 2);
    }
    snprintf(buf, sizeof(buf), "WIND %d %s %s    HUMIDITY %d%%", (int)lroundf(w.wind), w.metric ? "KM/H" : "MPH",
             compass(w.windDir), w.humidity);
    Display.drawCenteredString(256, buf, C_DIM, C_BG, 1);
  }

  void drawHours() {
    const WeatherData &w = shown;
    drawHeader("NEXT 12 HOURS");
    int rows = 0;
    for (int i = 0; i < w.hours && rows < HOUR_ROWS; i += 2, ++rows) {
      int y = 78 + rows * 32;          // v0.23.2: a little tighter, to make room below
      Display.drawString(56, y + 4, w.hourLabel[i], C_DIM, C_BG, 2);
      drawIcon(156, y + 14, 0.38f, w.hourCode[i], w.hourDay[i]);
      drawDegrees(190, y + 1, w.hourTemp[i], C_TEXT, 3);
      char buf[8];
      snprintf(buf, sizeof(buf), "%d%%", w.hourRain[i]);
      Display.drawString(258, y + 4, buf, w.hourRain[i] >= 30 ? C_RAIN : C_FAINT | 0x2104, C_BG, 2);
    }
  }

  void drawDays() {
    const WeatherData &w = shown;
    drawHeader("NEXT 7 DAYS");
    for (int i = 0; i < w.days; ++i) {
      int y = 74 + i * 29;
      Display.drawString(48, y + 4, w.dayName[i], i == 0 ? C_TEXT : C_DIM, C_BG, 2);
      drawIcon(138, y + 14, 0.32f, w.dayCode[i], true);
      int x = 170;
      x += drawDegrees(x, y + 4, w.dayHi[i], C_HI, 2);
      drawDegrees(x + 6, y + 4, w.dayLo[i], C_LO, 2);
      char buf[8];
      snprintf(buf, sizeof(buf), "%d%%", w.dayRain[i]);
      Display.drawString(262, y + 4, buf, w.dayRain[i] >= 30 ? C_RAIN : C_FAINT | 0x2104, C_BG, 2);
    }
  }

  void draw() {
    if (!shown.valid) { drawStatus(); return; }
    if (_page == 0) drawNow();
    else if (_page == 1) drawHours();
    else drawDays();
    drawFooter();
  }
};

static WeatherApp app;

void weatherOpen() { arcadeOpenApp(&app); }
