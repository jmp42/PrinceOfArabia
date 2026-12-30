// Sprites.h - minimal Arduboy2 Sprites class for the Gamebuino META port of Prince of Arabia.
//
// Only Font3x5.cpp uses it (debug text). Bitmaps are in the Arduboy2 format: width, height,
// then (height + 7) / 8 pages of width bytes per frame, one bit per pixel, bit 0 at the top.
#pragma once

#include "Arduboy2.h"

class Sprites {
  public:
    static void drawSelfMasked(int16_t x, int16_t y, const uint8_t* bitmap, uint8_t frame);
    static void drawErase(int16_t x, int16_t y, const uint8_t* bitmap, uint8_t frame);
};
