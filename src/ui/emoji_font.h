// The UI's fonts: LVGL's Montserrat with a colour emoji fallback (core/emoji.h). Use these instead of
// lv_font_montserrat_NN so emoji show wherever text does. emojiFontsInit() must run before the UI is built
// (and after st::emoji::load(), or the fonts just behave like plain Montserrat).
#pragma once
#include "lvgl.h"

extern lv_font_t mt_font_12, mt_font_14, mt_font_16, mt_font_18, mt_font_20, mt_font_24, mt_font_28;

namespace ui {
void emojiFontsInit();
}
