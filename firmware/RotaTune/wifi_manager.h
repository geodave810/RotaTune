// RotaTune Wi-Fi file manager (v0.20.0)
//
// Joins your home Wi-Fi and serves a web page for the SD card:
// browse, upload files or whole folders, download, rename, delete, new folder.
// Open http://rotatune.local (or the IP address shown on the player).
//
// Your network name and password go in wifi_credentials.h in the sketch folder
// (copy wifi_credentials_example.h and fill it in). Without that file the
// player still builds, and the Wi-Fi page says it isn't set up.
#pragma once

#include <stdint.h>

enum WifiManagerState : uint8_t { WFM_OFF, WFM_CONNECTING, WFM_READY, WFM_FAILED };

bool wifiManagerConfigured();      // a network name was compiled in
void wifiManagerStart();           // starts connecting; returns at once
void wifiManagerStop();            // web server and Wi-Fi off
void wifiManagerLoop();            // call from loop() while not WFM_OFF

WifiManagerState wifiManagerState();
const char *wifiManagerNetworkName();
const char *wifiManagerAddress();  // "192.168.1.23" once connected
const char *wifiManagerStatusLine();   // last thing that happened, for the player's screen
uint32_t wifiManagerChangeCount();     // goes up on every status change
bool wifiManagerLibraryChanged();      // music added/removed/renamed since start (rescan needed)
bool wifiManagerFolderChanged(const char *libraryFolder);   // v0.20.3: this library changed

// v0.23.0: join the network only (no web server), for the weather screen.
// v0.25.0: also used by the internet radio; counted, so Wi-Fi goes off only
// when the last user calls wifiStationEnd(). The file manager and these must
// not be used at the same time.
bool wifiStationBegin();               // false if no network is set up
bool wifiStationConnected();
void wifiStationEnd();                 // Wi-Fi off once nobody is using it
int wifiStationUsers();
