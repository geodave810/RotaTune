# RotaTune changelog

## 0.26.0
- **AAC radio stations** now play, including "AAC+" (HE-AAC). Very low-bitrate AAC+ stations may play in mono. HLS (`.m3u8`) and MP4 stations show a message.
- The headphone jack now follows the music's sample rate and plays mono as stereo. Before, 48 kHz or mono stations and files played at the wrong speed through the jack. Bluetooth was already right.
- The radio starts after about 4 seconds of audio whatever the bitrate, so low-bitrate stations start sooner and 320 kbps stations keep a bigger cushion.
- Fixed: changing station could briefly play a moment of the old station.

## 0.25.3
- Fixed: `https://` radio stations failed with "SSL - Memory allocation failed". The secure connection now keeps its memory in PSRAM.

## 0.25.2
- Fixed: the weather said "Not enough memory" when opened while the radio was playing. The radio now keeps its working memory in PSRAM, leaving room for the weather.

## 0.25.1
- Fixed: the internet radio skipped from station to station without playing. While the buffer was filling, the audio library kept asking for the next station; now only **|<** and **>|** change station.

## 0.25.0
- **Internet radio.** A new INTERNET RADIO row on the Select Music page lists your stations; tap one to play it over Wi-Fi, through the headphone jack or a Bluetooth speaker.
  - Stations are in `Music_Library/radio_stations.txt` (one `Name = http://address` per line), created the first time with a starter list of classic rock, classical, Celtic and new age stations.
  - About 16 seconds of the station are kept in memory, so short Wi-Fi gaps aren't heard. If the connection drops, the player reconnects by itself.
  - The playing screen shows the song title the station sends, the station number, how long you have been listening and **LIVE**. The progress bar shows how full the buffer is. **|<** and **>|** change station; **PAUSE** stops the station and turns Wi-Fi off.
  - MP3 stations only for now. `https://` addresses and `.m3u`/`.pls` links work.
  - The weather can update while the radio plays. Opening the Wi-Fi file manager stops the radio first.

## 0.24.3
- The list rows on the browse pages are centred (they sat slightly to the right), and the bottom two are narrower so their corners are no longer cut off by the round screen.

## 0.24.2
- The heading at the top of the browse pages (SELECT MUSIC, album names, PLAYLISTS, OUTPUT) has round ends, so it no longer gets cut off by the round screen.
- The settings screen title is now "APPEARANCE" and sits a little lower, so it is no longer cut off.

## 0.24.1
- **HOME** button between BACK and PLAYING on the browse pages: one tap goes straight back to Select Music, however deep you are.

## 0.24.0
- The name and version show for a moment at start-up. If there is no memory card, the start-up screen says so.
- **ABOUT** at the end of the Select Music page: version, build date, memory card size and free space, libraries, output, Wi-Fi network, free memory, and credits.

## 0.23.2
- Weather: the bottom line no longer gets cut off by the round screen. It is now two short lines, "UPDATED 7:15 AM" and the Open-Meteo credit.

## 0.23.0
- **Weather.** A new WEATHER row on the Select Music page shows the weather now, the next 12 hours and the next 7 days. Turn the knob or swipe to change page.
  - Wi-Fi is on only while the forecast is being fetched, and only while the weather screen is open. Music keeps playing.
  - Forecasts come from [Open-Meteo](https://open-meteo.com) (free, no account).
  - Your town and units go in `Music_Library/weather.txt`, which is created on first use. If no town is set, the player works out your location from your internet address.

## 0.20.3
- After the Wi-Fi file manager, only the libraries that changed are updated, and songs already indexed keep their entries, so it takes seconds rather than minutes. RESCAN still does a full rescan.
- Library scans skip a per-file check, so RESCAN is faster too.
- While the file manager is open, the Bluetooth speaker is released so it doesn't slow Wi-Fi; it reconnects after STOP.

## 0.20.2
- Wi-Fi uploads are sent in 1 MB pieces, and a piece that fails is retried, carrying on from what is already on the card. Large files (20 MB and more) now upload reliably.

## 0.20.1
- Fix: 0.20.0 ran out of internal memory at start-up (white screen, "allocate DMA buffer failed"). The track list and browser list now use PSRAM, freeing about 114 KB of internal RAM.

## 0.20.0
- **Wi-Fi file manager.** Tap **WI-FI FILE MANAGER** on the Select Music page. The player pauses the music, joins your Wi-Fi and shows an address (`http://rotatune.local` or its IP address) to open in a browser.
  - On the web page you can browse the SD card, upload files or whole folders (buttons or drag and drop), download, rename, delete and make new folders.
  - **STOP** turns Wi-Fi off again. If music was added, removed or renamed, the libraries are rescanned straight away.
- Your Wi-Fi name and password go in `wifi_credentials.h`; copy `wifi_credentials_example.h` to make it. It is excluded from Git.

## 0.19.1
- **Screen off after inactivity** to save battery: Never, 1, 2, 5, 10 (default), 15 or 30 minutes without a touch or knob turn.
  - Set it with the **SCREEN OFF** row on the Select Music page.
  - Music keeps playing while the screen is off.
  - A touch or knob turn wakes the screen; that first touch or turn does nothing else.

## 0.19.0
- **Album art.** The player looks for `folder.jpg`, `cover.jpg` or `front.jpg` (any capitalisation, `.jpg` or `.jpeg`) in the track's folder, and otherwise for a JPEG cover embedded in the MP3.
  - New **ALBUM ART** spectrum style: the cover in the spectrum area.
  - Tap the song title for a full-screen cover; tap it to close.
  - Press and hold the spectrum to put a dimmed cover behind the playing screen (remembered after a restart).
- Requires the **JPEGDEC** library from the Library Manager.
- Progressive JPEGs and PNG covers are not shown.

## 0.18.4
- Playing screen: the times and progress bar now sit above the |< PAUSE >| buttons. The bar is no longer cut off by the round screen, and it is wider (270 px).
- The playback buttons are slightly smaller (70 × 38) so they fit inside the circle lower down.

## 0.18.3
- Volume arc along the top edge of the playing screen, with a larger volume number under it.
- In Bluetooth mode the number shows `BT 45%`, or `WAITING` / `NO LINK` with a grey arc.
- `lv_conf.h`: `LV_COLOR_16_SWAP` set to 1. The display expects the two colour bytes the other way round; with 0, every colour was wrong (navy showed as mauve, blue as orange) and text and button edges had coloured fringes. Rebuild with the new `lv_conf.h`. Colours saved in SETTINGS with an older build may need SETTINGS → DEFAULT → SAVE.

## 0.18.2
- **Browse Albums** and **Browse Songs**: A–Z letter grids like Browse Artists, listing every album or song in the library that starts with the letter, as "Name (Artist)".
- Tapping a song plays it and continues through its album. In ADD TRACKS mode, a tap adds the song to the playlist.
- These lists have no length limit.
- The version number shown at start-up is correct again (it said 0.17.6).

## 0.18.0: first public release
- Project named RotaTune.
- Libraries are found on the SD card: each folder in `Music_Library` is a library (up to 8).
- SHUF/RPT buttons are labelled correctly at start-up.

## 0.17.x
- 0.17.7:
  - Shuffle starts off at power-up and is no longer saved.
  - Wider SHUF/RPT buttons with the same text size as SETTINGS.
  - Their OFF state uses the library colours.
- 0.17.6: SHUF and RPT moved beside SETTINGS; the label shows the current setting.
- 0.17.5: Shuffle and repeat (off / all / one).
- 0.17.4: Spectrum styles (Mirror, Bars, Radial, Scope, Levels, Off). Tap the spectrum to change.
- 0.17.3:
  - The knob turns pages in the browser.
  - RESCAN moved to the bottom and needs a second tap to confirm.
- 0.17.2:
  - M3U playlists: create, play, add tracks, delete.
  - Tap the volume line to open the Output page.

## 0.16.x
- 0.16.9:
  - Output page: wired or Bluetooth, find speakers, two saved speakers, forget.
  - Needs the ESP32 receiver v0.5.0.
- 0.16.8:
  - Bluetooth output through the board's ESP32: UART link protocol v3 with flow control, resampling to 44.1 kHz.
  - The knob sets the speaker's volume over AVRCP.
- 0.16.7:
  - MP3 decoding in its own task, so browsing no longer interrupts audio.
  - Spectrum drawn as a single object.
  - Library index kept in PSRAM.
  - PLAY FOLDER added.
  - Automatic advance to the next track.
