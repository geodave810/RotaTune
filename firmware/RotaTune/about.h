// RotaTune About screen (v0.24.0): version, the memory card, memory and
// credits. Two pages; the knob or a swipe turns the page.
#pragma once

#include <stdint.h>

struct AboutInfo {
  const char *version;      // "0.24.0"
  const char *built;        // date the firmware was compiled
  uint8_t libraries;        // music libraries found
  bool bluetooth;           // output is Bluetooth (else wired)
};

void aboutOpen(const AboutInfo &info);   // draws into the arcade picture; call arcadeBegin() first
