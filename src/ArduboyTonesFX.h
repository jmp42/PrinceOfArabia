// ArduboyTonesFX.h - tone sequencer for the Gamebuino META port of Prince of Arabia.
//
// Replaces the ArduboyTonesFX library (Scott Allen / filmote) with the same data format and API:
// sequences of 16-bit pairs (frequency, duration in ms) read from the FX data, TONES_END and
// TONES_REPEAT markers, TONE_HIGH_VOLUME flag on the frequency. Notes are played through
// gb.sound.tone(); the sequence advances from the main loop (fillBufferFromFX), once per frame.
#pragma once

#include "../ArduboyFX.h"

#define TONES_END        0x8000
#define TONES_REPEAT     0x8001
#define TONE_HIGH_VOLUME 0x8000
#define NOTE_REST        0

#define VOLUME_IN_TONE       0
#define VOLUME_ALWAYS_NORMAL 1
#define VOLUME_ALWAYS_HIGH   2

class ArduboyTonesFX {

  public:

    ArduboyTonesFX(bool (*outEn)(), uint16_t* tonesArray);
    ArduboyTonesFX(bool (*outEn)(), uint16_t* tonesArray, uint8_t tonesArrayLen);

    static void tonesFromFX(uint24_t tones);
    static void fillBufferFromFX();
    static void noTone();
    static void volumeMode(uint8_t mode);
    static bool playing();

  private:

    static bool (*outputEnabled)();
    static uint24_t startAddr;
    static uint24_t curAddr;
    static bool     isPlaying;
    static uint32_t nextNoteMs;
    static int8_t   channel;
};
