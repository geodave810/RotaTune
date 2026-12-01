// RotaTune internet radio (v0.25.0)
//
// Plays MP3 internet radio stations (Icecast / Shoutcast style "http://..."
// streams). A network task joins your Wi-Fi (the same network as the Wi-Fi
// file manager, from wifi_credentials.h), connects to the station and puts
// the MP3 data into a large buffer in PSRAM. The audio task reads that buffer
// through radioInput(), exactly like it reads an MP3 file.
//
// Stations come from /sdcard/Music_Library/radio_stations.txt, one per line:
//     Classic Rock: The Eagle = http://listen.181fm.com/181-eagle_128k.mp3
// Lines starting with # are comments. If the file is missing it is created
// with a starter list. A line that is only a URL uses the server's name.
//
// MP3 streams only for now (AAC and Ogg streams are refused with a message).
// http:// and https:// both work; https needs more memory while connecting.
#pragma once

#include <Arduino.h>

enum RadioState : uint8_t {
  RADIO_OFF,          // no station
  RADIO_CONNECTING,   // joining Wi-Fi or connecting to the station
  RADIO_BUFFERING,    // connected, filling the buffer before playing
  RADIO_PLAYING,      // audio is flowing
  RADIO_RETRYING,     // the connection dropped; trying again shortly
  RADIO_FAILED        // gave up; radioMessage() says why
};

struct RadioStation {
  char name[64];
  char url[224];
};

// Call once from setup(). bufferBytes of PSRAM are taken the first time a
// station plays. Playback starts (and restarts after the buffer runs dry)
// once prebufferBytes are waiting.
void radioBegin(const char *stationsPath, size_t bufferBytes, size_t prebufferBytes, const char *userAgent);

size_t radioLoadStations();                    // (re)reads the stations file; returns the count
size_t radioStationCount();
const RadioStation *radioStation(size_t index);

void radioPlay(size_t index);                  // returns at once; the network task does the work
void radioStop();                              // returns at once; Wi-Fi is released shortly after
bool radioBusy();                              // the network task is still using Wi-Fi
void radioService();                           // call from loop(): turns Wi-Fi off when the radio is done
int radioCurrentIndex();                       // -1 = none
RadioState radioState();
const char *radioStateWord();                  // short word for the play screen: LOADING, LIVE...
void radioMessage(char *out, size_t capacity); // last error or status in words
void radioNowPlaying(char *out, size_t capacity);   // StreamTitle from the station ("" if none)
uint8_t radioBufferPercent();                  // how full the buffer is, 0-100
uint32_t radioChangeCount();                   // goes up when the state, station or title changes
uint32_t radioBitrateKbps();                   // from the station's icy-br header (0 = unknown)

Stream &radioInput();                          // what the audio player reads
