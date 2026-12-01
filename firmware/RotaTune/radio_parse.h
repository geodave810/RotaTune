// RotaTune internet radio: text parsing (v0.25.0)
//
// Plain C++ with no Arduino calls, so it can be tested on a computer.
// Used only by radio.cpp.
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <ctype.h>
#include <stdlib.h>

namespace radioparse {

static inline void copyText(char *out, size_t cap, const char *from, size_t len) {
  if (!cap) return;
  if (len >= cap) len = cap - 1;
  memcpy(out, from, len);
  out[len] = 0;
}

static inline void trim(char *s) {
  size_t len = strlen(s);
  while (len && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == '\r' || s[len - 1] == '\n')) s[--len] = 0;
  size_t start = 0;
  while (s[start] == ' ' || s[start] == '\t') ++start;
  if (start) memmove(s, s + start, len - start + 1);
}

static inline bool startsWithNoCase(const char *s, const char *prefix) {
  while (*prefix) {
    if (tolower((unsigned char)*s) != tolower((unsigned char)*prefix)) return false;
    ++s; ++prefix;
  }
  return true;
}

static inline const char *findNoCase(const char *haystack, const char *needle) {
  for (; *haystack; ++haystack) if (startsWithNoCase(haystack, needle)) return haystack;
  return nullptr;
}

// One line of the stations file. Accepts
//   Name = http://host/path        (the first '=' that comes before "http")
//   http://host/path               (name = host)
// Returns false for blank lines, comments and lines without a URL.
static inline bool parseStationLine(const char *line, char *name, size_t nameCap, char *url, size_t urlCap) {
  char work[384];
  copyText(work, sizeof(work), line, strlen(line));
  trim(work);
  if (!work[0] || work[0] == '#' || work[0] == ';') return false;
  const char *http = findNoCase(work, "http://");
  const char *https = findNoCase(work, "https://");
  const char *u = http;
  if (!u || (https && https < u)) u = https;
  if (!u) return false;
  // The URL runs to the end of the line (or the first space after it).
  size_t ulen = 0;
  while (u[ulen] && u[ulen] != ' ' && u[ulen] != '\t') ++ulen;
  copyText(url, urlCap, u, ulen);
  // Name: text before the URL, without the separating '=' (or '|').
  char before[256];
  copyText(before, sizeof(before), work, (size_t)(u - work));
  trim(before);
  size_t blen = strlen(before);
  if (blen && (before[blen - 1] == '=' || before[blen - 1] == '|')) { before[blen - 1] = 0; trim(before); }
  if (before[0]) {
    copyText(name, nameCap, before, strlen(before));
  } else {                                     // no name: use the host
    const char *h = strstr(url, "://");
    h = h ? h + 3 : url;
    size_t hl = 0;
    while (h[hl] && h[hl] != '/' && h[hl] != ':') ++hl;
    copyText(name, nameCap, h, hl);
  }
  return true;
}

struct Url {
  bool https;
  char host[128];
  uint16_t port;
  char path[256];
};

static inline bool parseUrl(const char *text, Url &out) {
  memset(&out, 0, sizeof(out));
  const char *p;
  if (startsWithNoCase(text, "http://")) { out.https = false; out.port = 80; p = text + 7; }
  else if (startsWithNoCase(text, "https://")) { out.https = true; out.port = 443; p = text + 8; }
  else return false;
  const char *hostEnd = p;
  while (*hostEnd && *hostEnd != '/' && *hostEnd != ':' && *hostEnd != '?') ++hostEnd;
  if (hostEnd == p) return false;
  copyText(out.host, sizeof(out.host), p, (size_t)(hostEnd - p));
  p = hostEnd;
  if (*p == ':') {
    ++p;
    long port = strtol(p, (char **)&p, 10);
    if (port <= 0 || port > 65535) return false;
    out.port = (uint16_t)port;
  }
  if (*p == 0) strcpy(out.path, "/");
  else if (*p == '/') copyText(out.path, sizeof(out.path), p, strlen(p));
  else { out.path[0] = '/'; copyText(out.path + 1, sizeof(out.path) - 1, p, strlen(p)); }
  return true;
}

// A relative "Location:" header is resolved against the current URL.
static inline void resolveLocation(const Url &current, const char *location, char *out, size_t cap) {
  if (startsWithNoCase(location, "http://") || startsWithNoCase(location, "https://")) {
    copyText(out, cap, location, strlen(location));
    return;
  }
  char base[200];
  if ((current.https && current.port == 443) || (!current.https && current.port == 80))
    snprintf(base, sizeof(base), "%s://%.128s", current.https ? "https" : "http", current.host);
  else
    snprintf(base, sizeof(base), "%s://%.128s:%u", current.https ? "https" : "http", current.host, (unsigned)current.port);
  if (!cap) return;
  out[0] = 0;
  size_t used = 0;
  auto add = [&](const char *s) {              // append, cutting off at cap
    size_t len = strlen(s);
    if (len > cap - 1 - used) len = cap - 1 - used;
    memcpy(out + used, s, len);
    used += len;
    out[used] = 0;
  };
  add(base);
  if (location[0] != '/') {                    // relative to the current folder
    char dir[256];
    copyText(dir, sizeof(dir), current.path, strlen(current.path));
    char *slash = strrchr(dir, '/');
    if (slash) slash[1] = 0;
    add(dir);
  }
  add(location);
}

// Status line: "HTTP/1.1 200 OK" or Shoutcast's "ICY 200 OK". Returns the code or -1.
static inline int parseStatusLine(const char *line) {
  const char *sp = strchr(line, ' ');
  if (!sp) return -1;
  if (!startsWithNoCase(line, "HTTP/") && !startsWithNoCase(line, "ICY")) return -1;
  int code = atoi(sp + 1);
  return (code >= 100 && code <= 599) ? code : -1;
}

// "Name: value" -> true and value (trimmed) when the name matches.
static inline bool headerValue(const char *line, const char *name, char *value, size_t cap) {
  size_t n = strlen(name);
  if (!startsWithNoCase(line, name) || line[n] != ':') return false;
  const char *v = line + n + 1;
  while (*v == ' ' || *v == '\t') ++v;
  copyText(value, cap, v, strlen(v));
  trim(value);
  return true;
}

enum ContentKind : uint8_t { CT_MP3, CT_AAC, CT_OGG, CT_PLAYLIST, CT_OTHER, CT_MP4 };

static inline ContentKind classifyContentType(const char *type) {
  if (!type || !type[0]) return CT_MP3;        // no header: try it as MP3
  if (findNoCase(type, "mpegurl") || findNoCase(type, "scpls") || findNoCase(type, "x-pls") ||
      findNoCase(type, "text/") || findNoCase(type, "html")) return CT_PLAYLIST;
  if (findNoCase(type, "mp4") || findNoCase(type, "m4a")) return CT_MP4;   // v0.26.0: AAC in an MP4 box: not a stream we can read
  if (findNoCase(type, "aac")) return CT_AAC;                                // audio/aac, audio/aacp, audio/x-aac
  if (findNoCase(type, "ogg") || findNoCase(type, "opus") || findNoCase(type, "flac")) return CT_OGG;
  if (findNoCase(type, "mpeg") || findNoCase(type, "mp3")) return CT_MP3;
  if (findNoCase(type, "octet-stream")) return CT_MP3;
  return CT_OTHER;
}

static inline bool validUtf8(const unsigned char *s) {
  while (*s) {
    unsigned char c = *s;
    int extra = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
    if (extra < 0) return false;
    ++s;
    for (int i = 0; i < extra; ++i, ++s) if ((*s & 0xC0) != 0x80) return false;
  }
  return true;
}

// StreamTitle='Artist - Song'; -> "Artist - Song". Titles may contain
// apostrophes, so the title ends at "';" (or the last quote).
static inline bool extractStreamTitle(const char *meta, char *out, size_t cap) {
  const char *p = strstr(meta, "StreamTitle='");
  if (!p) return false;
  p += 13;
  const char *end = strstr(p, "';");
  if (!end) end = strrchr(p, '\'');
  if (!end || end < p) end = p + strlen(p);
  char raw[256];
  copyText(raw, sizeof(raw), p, (size_t)(end - p));
  trim(raw);
  if (validUtf8((const unsigned char *)raw)) {
    copyText(out, cap, raw, strlen(raw));
  } else {                                     // Latin-1 from older servers
    size_t used = 0;
    for (const unsigned char *s = (const unsigned char *)raw; *s && used + 3 < cap; ++s) {
      if (*s < 0x80) out[used++] = (char)*s;
      else { out[used++] = (char)(0xC0 | (*s >> 6)); out[used++] = (char)(0x80 | (*s & 0x3F)); }
    }
    if (cap) out[used < cap ? used : cap - 1] = 0;
  }
  return true;
}

// Removes Icecast/Shoutcast metadata blocks from the byte stream.
// Every `metaint` audio bytes the server sends one length byte L and then
// L*16 bytes of text such as "StreamTitle='...';".
struct IcyDemux {
  uint32_t metaint = 0;      // 0 = the station sends no metadata
  uint32_t untilMeta = 0;    // audio bytes left before the next length byte
  uint16_t metaLeft = 0;     // metadata bytes still to come
  uint16_t metaUsed = 0;
  bool inMeta = false;
  bool titleReady = false;   // a complete metadata block with a title arrived
  char meta[4081];
  char title[200];

  void begin(uint32_t interval) {
    metaint = interval; untilMeta = interval; metaLeft = 0; metaUsed = 0;
    inMeta = false; titleReady = false; title[0] = 0;
  }

  // Strips metadata out of data[0..len) in place; returns the audio bytes left.
  size_t process(uint8_t *data, size_t len) {
    if (!metaint) return len;
    size_t out = 0;
    size_t i = 0;
    while (i < len) {
      if (inMeta) {
        if (metaLeft == 0xFFFF) {              // this byte is the length byte
          metaLeft = (uint16_t)data[i++] * 16;
          metaUsed = 0;
          if (metaLeft == 0) { inMeta = false; untilMeta = metaint; }
          continue;
        }
        size_t take = len - i < metaLeft ? len - i : metaLeft;
        if (metaUsed + take < sizeof(meta)) memcpy(meta + metaUsed, data + i, take);
        metaUsed = (uint16_t)(metaUsed + take);
        metaLeft = (uint16_t)(metaLeft - take);
        i += take;
        if (metaLeft == 0) {
          meta[metaUsed < sizeof(meta) ? metaUsed : sizeof(meta) - 1] = 0;
          char t[200];
          if (extractStreamTitle(meta, t, sizeof(t))) { strcpy(title, t); titleReady = true; }
          inMeta = false;
          untilMeta = metaint;
        }
        continue;
      }
      size_t take = len - i < untilMeta ? len - i : untilMeta;
      if (out != i) memmove(data + out, data + i, take);
      out += take; i += take; untilMeta -= (uint32_t)take;
      if (untilMeta == 0) { inMeta = true; metaLeft = 0xFFFF; }
    }
    return out;
  }
};

}  // namespace radioparse
