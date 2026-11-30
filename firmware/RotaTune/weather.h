// RotaTune weather screen (v0.23.0)
//
// Shows the weather now, the next 12 hours and the next 7 days, from
// Open-Meteo (https://open-meteo.com, free, no account or key; data CC BY 4.0).
// Wi-Fi is switched on only to fetch the weather while this screen is open,
// and off again as soon as the fetch is done.
//
// Where: Music_Library/weather.txt on the SD card, for example
//     location = Columbus, OH
//     units = F
// Without a location there, the place is worked out from your internet
// address (ip-api.com), which is usually right to the nearest city or region.
#pragma once

#include <stdint.h>

void weatherOpen();      // draws into the arcade picture; call arcadeBegin() first
bool weatherBusy();      // still fetching (Wi-Fi on): don't start the file manager
