// RotaTune album art (v0.19.0)
//
// Finds the cover for the playing track and decodes it in a background task:
//   1. folder.jpg, cover.jpg or front.jpg (any capitalisation, .jpg or .jpeg)
//      in the track's folder;
//   2. otherwise a JPEG picture embedded in the MP3's ID3v2 tag (front cover
//      preferred).
// Three images are produced in PSRAM, in LVGL's colour format:
//   full  360 x 360  (centre-cropped square)  - full-screen view
//   bg    360 x 360  darkened copy            - background behind the playing screen
//   thumb 112 x 112                           - ART spectrum style
// Needs the JPEGDEC library (Larry Bank / bitbank2) from the Library Manager.
#pragma once

#include <stdint.h>
#include "lvgl.h"

static constexpr int ALBUM_ART_FULL  = 360;
static constexpr int ALBUM_ART_THUMB = 112;

// Allocate the buffers and start the decoder task. Call once from setup().
bool albumArtBegin();

// Ask for the cover of this track (any task; returns at once). A track in the
// same folder as the last one with a folder image does not decode again.
void albumArtRequest(const char *trackPath);

// Changes each time the images below change (new cover or no cover).
uint32_t albumArtGeneration();

// True when the current track has a cover.
bool albumArtAvailable();

// Image descriptors for lv_img_set_src(). Their pixel data is swapped under the
// LVGL lock, so they are always safe to draw.
const lv_img_dsc_t *albumArtFullImage();
const lv_img_dsc_t *albumArtBackgroundImage();
const lv_img_dsc_t *albumArtThumbImage();
