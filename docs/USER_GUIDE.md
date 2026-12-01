# RotaTune User Guide

*An MP3 music player for the Waveshare ESP32-S3-Knob-Touch-LCD-1.8*

This guide explains how to use the player day to day. To install the firmware, see the [README](../README.md).

*The screen images show the default colours and made-up music. Your screen will show your own music, and the colours may look a little different on the real display.*

## Contents
1. [The controls](#1-the-controls)
2. [First start and library scan](#2-first-start-and-library-scan)
3. [Browsing music](#3-browsing-music)
4. [The playing screen](#4-the-playing-screen)
5. [Shuffle and repeat](#5-shuffle-and-repeat)
6. [Playlists](#6-playlists)
7. [Bluetooth speakers and earbuds](#7-bluetooth-speakers-and-earbuds)
8. [Changing colours and text size](#8-changing-colours-and-text-size)
9. [Adding or changing music](#9-adding-or-changing-music)
10. [Weather](#10-weather)
11. [Internet radio](#11-internet-radio)
12. [About](#12-about)
13. [Troubleshooting](#13-troubleshooting)

---

## 1. The controls

You use the player with the **touchscreen** and the **knob**.

- **Touchscreen:** tap a button or a row to select it.
- **Knob, on the browse screens:** turns the pages of a list, one page per click. The knob doesn't press in, so you still tap the screen to choose an item.
- **Knob, on the playing screen and in Settings:** sets the volume.

Most browse screens have the same controls along the top:

| Button | What it does |
|---|---|
| **BACK** | Goes back one level. |
| **HOME** | Goes straight back to the Select Music page, however deep you are. It appears between BACK and PLAYING on every page except Select Music itself. |
| **PLAYING** | Returns to the playing screen. This only works once something is playing. |
| **SHUF** | Turns shuffle on or off (see [section 5](#5-shuffle-and-repeat)). |
| **SETTINGS** | Opens the colour and text-size settings. |
| **RPT** | Changes the repeat setting. |

A list shows 5 rows at a time. **PREV** and **NEXT** at the bottom change the page, or you can turn the knob. The number between them, for example `1 / 3`, is the page you're on and the number of pages.

## 2. First start and library scan

![Select Music](images/01_select_music.png)

When the player starts, it shows its name and version for a moment. If there is no memory card, it says so there.

It then looks at the folders inside `Music_Library` on the SD card. Each folder is a **library**: for example, one for each family member, or one for music and one for audiobooks.

The first time it sees a library, the player reads every song in it and saves an **index**, a list of artists, albums and tracks. The screen shows `COUNTING ... FILES` and then `SCANNING ...`, with a progress bar. A large library takes several minutes. After that the player uses the saved index and starts quickly.

The **Select Music** page lists:
- The libraries, shown as `LIBRARY  name`.
- **PLAYLISTS**.
- **INTERNET RADIO** (see [Internet radio](#11-internet-radio)).
- The current output, **OUTPUT  WIRED** or **OUTPUT  BLUETOOTH**.
- **SCREEN OFF**, the screen-off time (see below).
- **WEATHER** (see [Weather](#10-weather)).
- **WI-FI FILE MANAGER** (see [section 9](#9-adding-or-changing-music)).
- **ABOUT** (see [About](#12-about)).

The list is longer than one page, so the last rows are on the next pages.

### Screen off

To save battery, the screen turns off when you haven't touched it or turned the knob for a while. The music keeps playing. Touch the screen or turn the knob to turn it back on. That first touch or turn only wakes the screen, so you can't press a button or change the volume by accident.

The **SCREEN OFF** row on the Select Music page shows the current time. Each tap moves to the next choice: **NEVER**, **1**, **2**, **5**, **10** (the default), **15** and **30 MIN**. The player remembers your choice.

**RESCAN** at the bottom rebuilds all the indexes; [section 9](#9-adding-or-changing-music) explains when to use it.

## 3. Browsing music

![Library menu](images/02_library_menu.png)

Tap a library, then choose how to browse it:

- **MUSIC  Browse Artists:** browse by artist, then album, then track.
- **MUSIC  Browse Albums:** every album in the library, from A to Z.
- **MUSIC  Browse Songs:** every song in the library, from A to Z.
- **FILES  Browse Folders:** browse the folders exactly as they are on the card.

Artists, Albums and Songs use the song tags (title, artist, album, track number).

### By artist

![Browse artists](images/03_browse_artists.png) ![Albums](images/04_albums.png)

1. Tap the first letter of the artist's name. **#** covers names that start with a number or symbol.
2. Tap the artist to see their albums.
3. Tap an album to see its tracks.

![Album tracks](images/05_album_tracks.png)

On the track list:
- **PLAY  ALBUM** plays the whole album from the first track. With shuffle on, it starts on a random track instead.
- **Tapping a track** plays it, then carries on through the rest of the album.

### By album

![Browse albums](images/16_browse_albums_M.png)

1. Tap **Browse Albums**, then the first letter of the album name.
2. Every album starting with that letter is listed as *Album (Artist)*. An album that appears under two artists, such as a "Greatest Hits", gets one row for each artist.
3. Tap an album to see its tracks, with **PLAY  ALBUM** at the top. **BACK** returns to the same page of the album list.

### By song

![Browse songs](images/17_browse_songs_L.png)

1. Tap **Browse Songs**, then the first letter of the song title.
2. Every song starting with that letter is listed as *Title (Artist)*. A long letter can have many pages; turn the knob to move through them quickly.
3. Tap a song to play it. The player then carries on through the rest of that song's album.

Titles that start with a number or a symbol are under **#**. Titles starting with "The" are under **T**.

### By folder

Folders appear as `FOLDER  name` and songs as `TRACK  name`.
- Tap a folder to open it.
- **PLAY  FOLDER** at the top plays every song in that folder.
- Tapping a track plays it and then carries on through the rest of the folder.

## 4. The playing screen

![Now playing](images/06_now_playing.png)

| Part | What it does |
|---|---|
| **Volume arc and number** (top) | The arc along the top edge fills from left to right as the volume goes up, and the number under it shows the volume. **Tap the number** to open the Output page. |
| **Spectrum** | Moves with the music. **Tap it** to change the style. |
| **Title** | The song title, from its tags or file name. |
| **TRACK n OF m** | Where you are in the current album, folder or playlist. |
| **BROWSE** | Goes back to the browser. The music keeps playing. |
| **\|<** / **>\|** | Previous and next track. |
| **PAUSE / PLAY** | Pauses or resumes the music. |
| **Progress bar** | Shows how far into the song you are. **Touch and slide** along it to jump to another point; the song continues from where you let go. |
| **Times** | Time played (left) and the song's length (right). |
| **Status** (bottom) | PLAYING, PAUSED, STOPPED or READY. |

Turn the knob to change the volume. It moves 2% per click.

When the current album, folder or playlist ends, playback stops. If RPT is set to ALL, it starts again from the beginning instead.

### Spectrum styles

| ![Bars](images/07_spectrum_bars.png) | ![Radial](images/08_spectrum_radial.png) |
|---|---|
| ![Scope](images/09_spectrum_scope.png) | ![Levels](images/10_spectrum_levels.png) |

Each tap on the spectrum moves to the next style, and its name shows for a moment:

| Style | What it shows |
|---|---|
| **MIRROR** | 32 frequency bars, from bass on the left to treble on the right, mirrored above and below a centre line. This is the default. |
| **BARS** | The same 32 bars, rising from the bottom. |
| **RADIAL** | The bars arranged in a circle. |
| **SCOPE** | The sound wave itself. |
| **LEVELS** | Left and right loudness meters, from green through yellow to red. |
| **ALBUM ART** | The album cover (see below). Shows NO COVER ART when the album has none. |
| **SPECTRUM OFF** | Nothing is drawn. This saves a little battery. |

The player remembers your choice after a restart.

### Album art

The player shows the album cover when it can find one. It looks in the song's folder for a picture called **folder.jpg**, **cover.jpg** or **front.jpg**, in that order. Capital letters don't matter, and `.jpeg` works too. If there isn't one, it uses a cover stored inside the MP3 file.

There are three ways to see it:
- **In the spectrum area:** tap the spectrum until **ALBUM ART** appears.
- **Full screen:** tap the song title. Tap the picture to go back.
- **Behind the playing screen:** press and hold the spectrum for about half a second. The cover appears, darkened, behind everything; do the same again to turn it off. The player remembers this setting after a restart.

The cover appears a moment after a song starts, and only changes when you move to a different album or a song with its own cover.

Some pictures can't be shown:
- "Progressive" JPEGs. Many pictures saved from websites are this type.
- PNG pictures.
- Pictures larger than 3 MB.

For these, re-save the picture as an ordinary (baseline) JPEG on a computer and name it `folder.jpg`. Most image editors have this option. Around 500–1000 pixels square is plenty.

## 5. Shuffle and repeat

The **SHUF** and **RPT** buttons are at the top of the browse screens. When a setting is on, the button turns bright green.

- **SHUF OFF / SHUF ON:**
  - Shuffle plays the current album, folder or playlist in random order.
  - If you turn it on while a song is playing, that song finishes and the rest follow in random order.
  - With shuffle on, PLAY ALBUM, PLAY FOLDER and PLAY ALL start on a random track.
  - Shuffle is always **off** when the player starts.
- **RPT** changes each time you tap it:
  - **RPT OFF:** playback stops after the last track.
  - **RPT ALL:** after the last track, it starts again from the first.
  - **RPT 1:** the current song repeats. **>|** and **|<** still move to other songs.
  - The player remembers the repeat setting after a restart.

## 6. Playlists

![Playlists](images/12_playlists.png)

Tap **PLAYLISTS** on the Select Music page to see your playlists, listed in alphabetical order.

### Creating a playlist
1. Tap **NEW PLAYLIST**. A keyboard appears.
2. Type a name of up to 40 characters, using letters, numbers, spaces, `-` and `_`, then press the keyboard's ✓ key.
3. The new, empty playlist opens.

If a playlist with that name already exists, it opens instead.

### Inside a playlist

![A playlist](images/13_playlist.png)

| Row | What it does |
|---|---|
| **PLAY  ALL** | Plays the whole playlist. With shuffle on, it starts on a random track. |
| **ADD TRACKS** | Lets you browse your music and add songs (see below). |
| **DELETE PLAYLIST** | Deletes the playlist. Tap once and it changes to **TAP AGAIN TO DELETE PLAYLIST**; tap it again to delete. Tapping anything else cancels. |
| *Track names* | Tap a track to play the playlist from that track. |

### Adding tracks
1. Open the playlist and tap **ADD TRACKS**. The heading changes to **ADD TO** *playlist name*.
2. Browse your music as usual, by artist or by folder.
3. Add music:
   - Tap a **track** to add it. This also works in Browse Songs.
   - Tap **ADD  ALBUM** or **ADD  FOLDER** to add every track in that album or folder.
   - The heading briefly shows `ADDED n: name` to confirm.
4. When you're finished, tap **PLAYING**, or **DONE ADDING** on the Select Music page. Either one takes you back to the playlist.

Playlists are ordinary `.m3u` files in `Music_Library/Playlists`, so you can also make or edit them on a computer. The player understands playlists that use Windows paths (`E:\Music_Library\...`) and relative paths (`../Rock/...`).

## 7. Bluetooth speakers and earbuds

![Output page](images/14_output.png)

To open the **Output** page, tap the volume number on the playing screen, or tap the **OUTPUT** row on the Select Music page.

| Row | What it does |
|---|---|
| **USE  WIRED** / **USING  WIRED** | Plays through the 3.5 mm jack. **USING** marks the current output. |
| **USE  BLUETOOTH** / **USING  BLUETOOTH** | Plays through the Bluetooth speaker. |
| **SPEAKER  name** | One of your saved speakers (up to 2). Tap it to switch to that speaker. The active one shows its state: playing, connected, connecting or not connected. |
| **FIND SPEAKERS** | Searches for speakers nearby. |
| **FOUND  name  -60 dB** | A speaker the search found, with its signal strength (closer to 0 is stronger). Tap it to connect and save it. |
| **FORGET  name** | Removes a saved speaker. |

### Connecting a new speaker for the first time
1. Put the speaker in pairing mode.
2. On the Output page, tap **FIND SPEAKERS**. The Bluetooth chip restarts to search, which takes a few seconds, and the row shows **(scanning)**.
3. When the speaker appears as a **FOUND** row, tap it.

The speaker is now saved. Next time, choose **USE BLUETOOTH** and the player reconnects to it by itself. With two speakers already saved, a new one replaces the one that isn't in use.

### Volume with Bluetooth
In Bluetooth mode, the knob sets the **speaker's own volume**, and the number under the arc shows `BT n%`. If you change the volume on the speaker, the display follows it.

| Number under the arc | Meaning |
|---|---|
| `BT 40%` | Connected and playing. |
| `WAITING` (grey arc) | No speaker is connected yet, or it's out of range. The player keeps going and reconnects when it can. |
| `NO LINK` (grey arc) | The player can't talk to its Bluetooth chip. Check that the Bluetooth firmware is installed (see the README). |

Switching back to wired is instant. Reconnecting to Bluetooth takes a few seconds. Bluetooth range is shorter than a phone's, so keep the speaker within a few metres.

## 8. Changing colours and text size

![Settings](images/15_settings.png)

Tap **SETTINGS** on any browse screen to open the settings. You can change 9 parts of the display:

> Library header · Library choices · Browser list · PREV / NEXT · Page highlight · Browser controls · Playback screen · Playback buttons · Playback status

1. Use **< PREV** and **NEXT >** to choose a part. The box in the middle shows a preview.
2. Tap **BACKGROUND** or **TEXT** to choose which colour to change.
3. Move the **R**, **G** and **B** sliders (red, green, blue). The colour code is shown below the sliders.
4. Use **A-** and **A+** to change the text size, from 12 to 28.
5. Tap **SAVE**, then **restart the player** to see the changes everywhere.
6. Tap **BACK** to leave without saving.

**DEFAULT** puts back the original colours and sizes. Tap **SAVE** afterwards to keep them.

The settings are stored on the SD card in `player_colors.txt`.

**Tip:** the SHUF and RPT buttons use the **Library choices** colours when they're off. If your text is hard to read, a lighter background with dark text, or a darker one with white text, helps.

## 9. Adding or changing music

### Over Wi-Fi

![Wi-Fi file manager](images/18_wifi_file_manager.png)

1. On the Select Music page, tap **WI-FI FILE MANAGER**. The music pauses and the player connects to your Wi-Fi. If you use a Bluetooth speaker, the player lets go of it while Wi-Fi is on, because the two share the same radio band and Bluetooth slows uploads down. It reconnects when you press STOP.
2. When it says **Connected**, open the address it shows in a web browser on a computer or phone on the same network. That's **rotatune.local**, or the number shown below it, for example `192.168.1.23`. If `rotatune.local` doesn't open, use the number.
3. On the web page:
   - **Click a folder** to open it.
   - **Upload files** or **Upload folder**, or drag files and folders onto the dashed box, to copy them into the folder you're in. A whole album folder keeps its name and contents.
   - **Click a file** to download it.
   - **Rename** or **Delete** a file or folder. Deleting a folder deletes everything in it.
   - **New folder** makes a folder, for example a new library inside `Music_Library`.
4. When you're finished, tap **STOP** on the player. Wi-Fi turns off. If you added, removed or renamed music, the player updates those libraries straight away. Songs it already knew are kept as they are, so this usually takes seconds rather than the minutes a full **RESCAN** takes.

Uploads are slower than a card reader, typically a few hundred KB to about 1 MB per second, so a full album takes a minute or two.

The Wi-Fi network name and password are set when the firmware is built (see the README).

### With a card reader

1. Turn the player off and take out the microSD card.
2. On a computer, copy music into a library folder, for example `Music_Library/Rock/Artist/Album/`. To add a new library, create a new folder directly inside `Music_Library`. You can have up to 8 libraries.
3. Put the card back and turn the player on.
4. On the Select Music page, tap **RESCAN**. It changes to **CONFIRM?** for 3 seconds; tap it again to start.

Rescanning reads every library again, which takes a while for large collections. New library folders are also found automatically at start-up.

**Song information:** browsing by artist uses the song tags. Songs with missing tags are easier to find with Browse Folders. Tidying the tags on a computer (artist, album, track number) gives the best results.

## 10. Weather

Tap **WEATHER** on the Select Music page. The player joins your Wi-Fi just long enough to fetch the forecast, then turns Wi-Fi off again (if the internet radio is playing, it uses the radio's connection and leaves Wi-Fi on). Music keeps playing. The weather comes from [Open-Meteo](https://open-meteo.com), which is free and needs no account. You need the same `wifi_credentials.h` as the Wi-Fi file manager (see [Adding or changing music](#9-adding-or-changing-music)).

Turn the knob, or swipe left or right, to move between three pages:

| Page | Shows |
|---|---|
| Now | Temperature, feels-like, conditions, today's high and low, wind and humidity |
| Next 12 hours | Every two hours: time, conditions, temperature and chance of rain |
| Next 7 days | Day, conditions, high and low, and chance of rain |

![Weather now](images/25_weather_now.png)
![Next 12 hours](images/26_weather_hours.png)
![Next 7 days](images/27_weather_days.png)

- The bottom line shows when the forecast was updated. Tap it to update now.
- If you open the weather again within 30 minutes, it shows the last forecast straight away without using Wi-Fi. While the screen stays open, it updates itself every 30 minutes.
- **BACK**, or pressing and holding the screen, returns to the player.
- The weather can't be fetched while the Wi-Fi file manager is on, and the file manager waits until a weather update has finished.

### Setting your town and units

The first time you open the weather, the player creates `Music_Library/weather.txt` on the memory card:

```
location =
units = F
```

- **location** is your town, for example `Columbus, OH`, `Springfield, Illinois` or `London, United Kingdom`. A state, region or country after the comma helps pick the right town when several share a name. If you leave it empty, the player works out roughly where you are from your internet address. That is usually right to the nearest city or region, but not always.
- **units** is `F` for °F and mph, or `C` for °C and km/h.

To change it, download `weather.txt` with the Wi-Fi file manager, edit it on your computer, and upload it again. The player looks up the town once and remembers it until you change the file.

## 11. Internet radio

Tap **INTERNET RADIO** on the Select Music page to see the list of stations, then tap one to play it. The player joins your Wi-Fi, connects to the station and switches to the playing screen. You need the same `wifi_credentials.h` as the Wi-Fi file manager (see [Adding or changing music](#9-adding-or-changing-music)). The radio plays through the headphone jack or your Bluetooth speaker, whichever output is selected.

![Internet radio stations](images/29_internet_radio.png)
![Radio on the playing screen](images/30_radio_playing.png)

The playing screen works a little differently for radio:

| What | For radio |
|---|---|
| Title | The song the station says is playing. Some stations don't send it; then the station's name is shown. |
| `STATION 1 OF 8` | Which station in your list is playing. |
| Times | How long you have been listening, and **LIVE**. |
| Progress bar | How full the radio buffer is (see below). You can't seek in a live station. |
| **\|<** and **>\|** | The previous or next station in your list. |
| **PAUSE** | Stops the station and turns Wi-Fi off. **PLAY** connects again, so it takes a few seconds and carries on from what is playing now. |
| Status at the bottom | **LOADING** while connecting and filling the buffer, **LIVE** while playing, **RETRY** if the connection dropped and the player is trying again, **FAILED** if it gave up. When it fails, the reason is shown under the station's name. |

On the station list, the station that is on shows **LIVE**, **LOADING**, **PAUSED**, **RETRY** or **FAILED** in front of its name. **STOP RADIO** at the top turns the radio off. Choosing any song or playlist also stops the radio.

**The buffer.** The player saves up about 16 seconds of a 128 kbps station in its memory (less for higher bitrates, more for lower ones) and starts playing when about 4 seconds are waiting. If Wi-Fi or the station has a short gap, the music carries on from the buffer and you don't hear it. If the connection drops, the player keeps playing what it has and connects again, waiting a little longer each time; after 8 failures in a row it gives up and shows **FAILED**.

**Wi-Fi.** Wi-Fi is on only while the radio plays. The weather can update while the radio plays. Opening the Wi-Fi file manager stops the radio first (press **PLAY** afterwards to start it again).

### Choosing your stations

The first time you open INTERNET RADIO, the player creates `Music_Library/radio_stations.txt` on the memory card with a starter list: classic rock, classical, Celtic and new age stations. Each line is a name and the station's address:

```
Classic Rock: The Eagle = http://listen.181fm.com/181-eagle_128k.mp3
Celtic: ThistleRadio = http://ice1.somafm.com/thistle-128-mp3
```

- Lines starting with `#` are ignored. Short names fit the screen best.
- The station must send **MP3** or **AAC** (including "AAC+"). Ogg, Opus, FLAC and MP4 stations show "NOT SUPPORTED". So do HLS stations, whose address usually ends in `.m3u8`; many stations also offer an ordinary MP3 or AAC address, so look for that one.
- Very low-bitrate AAC+ stations (about 48 kbps and below) may play in mono.
- Both `http://` and `https://` addresses work. A link to a `.m3u` or `.pls` playlist also works: the player opens it and uses the first station address in it.
- Good places to find addresses: the station's own website (look for "listen links", "stream URLs" or "other players"), or a directory such as [radio-browser.info](https://www.radio-browser.info).

To change the list, download `radio_stations.txt` with the Wi-Fi file manager, edit it on your computer, and upload it again. The list is read again every time you open INTERNET RADIO.

## 12. About

Tap **ABOUT**, the last row on the Select Music page, to see:

- The version number and the date the firmware was built.
- The memory card's size and free space.
- How many music libraries there are, the current output, and the Wi-Fi network the player is set up for.
- How much memory is free (useful if something goes wrong).

Turn the knob or swipe to see the second page, the credits. **BACK**, or pressing and holding the screen, returns to the player.

![About](images/28_about.png)

## 13. Troubleshooting

| Problem | What to try |
|---|---|
| No sound from the headphone jack | Check that **USING  WIRED** is selected on the Output page. The Bluetooth chip's firmware must be installed even for wired sound, because it turns the audio chip on (see the README). |
| No sound from the Bluetooth speaker | Check that the volume number doesn't say WAITING. Turn the speaker off and on, then tap its **SPEAKER** row. If that doesn't work, use **FORGET**, then **FIND SPEAKERS** again. |
| "No MP3 files found" | Make sure the music is in folders inside `Music_Library`, and the files are MP3. |
| A library or new songs don't appear | Tap **RESCAN** twice (see section 9). |
| An artist is missing from Browse Artists | The songs may have no artist tag. Try **Browse Folders**. |
| PLAYING does nothing | Nothing has been played yet since start-up. Choose some music first. |
| Colours didn't change after SAVE | Restart the player. |
| The screen is hard to read | Change the colours in **SETTINGS** (see section 8). |
| Playlist says "NO PLAYABLE TRACKS" | The songs in it were moved or renamed. Delete the playlist and make it again, or fix the paths on a computer. |
| A radio station shows FAILED | Read the reason under the station name. "NOT SUPPORTED" means the station isn't MP3 or AAC: look for its MP3 or AAC address. "WI-FI IS NOT SET UP" means `wifi_credentials.h` is missing. For other reasons, check the address in `radio_stations.txt` in a web browser on your computer. |
| The radio keeps stopping (LOADING or RETRY) | The Wi-Fi signal may be weak where the player is. Move it closer to the router, or choose a lower-bitrate (for example 64k) MP3 stream of the station. |
