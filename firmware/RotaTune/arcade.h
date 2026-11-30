// RotaTune full-screen apps (v0.21.0 on): the weather and About screens, drawn
// into one picture and used with the knob and the touch screen. Called from the
// sketch; everything here runs in loop().
#pragma once

#include <stdint.h>
#include "lvgl.h"

bool arcadeBegin();                       // once, before the first app is opened
const lv_img_dsc_t *arcadeImage();        // the picture to show in an lv_img

// Input. The touch functions may be called from the LVGL task.
void arcadeTouchPressed(int x, int y);
void arcadeTouchMoved(int x, int y);
void arcadeTouchReleased(int x, int y);
void arcadeKnob(int steps);               // from loop()

// Call often from loop(). Draws into the picture and asks LVGL to show the
// changed parts of imageObj. Returns false when the player chose BACK.
bool arcadeLoop(lv_obj_t *imageObj);

// Whether the open app wants the music paused (saved setting of the optional
// extra apps; always false without them).
bool arcadePausesMusic();
