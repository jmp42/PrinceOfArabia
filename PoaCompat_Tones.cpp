// PoaCompat_Tones.cpp - tone sequencer implementation (Gamebuino META port).
#include "src/ArduboyTonesFX.h"

bool (*ArduboyTonesFX::outputEnabled)() = nullptr;
uint24_t ArduboyTonesFX::startAddr = 0;
uint24_t ArduboyTonesFX::curAddr = 0;
bool     ArduboyTonesFX::isPlaying = false;
uint32_t ArduboyTonesFX::nextNoteMs = 0;
int8_t   ArduboyTonesFX::channel = -1;

ArduboyTonesFX::ArduboyTonesFX(bool (*outEn)(), uint16_t*) {
    outputEnabled = outEn;
}

ArduboyTonesFX::ArduboyTonesFX(bool (*outEn)(), uint16_t*, uint8_t) {
    outputEnabled = outEn;
}

void ArduboyTonesFX::tonesFromFX(uint24_t tones) {
    noTone();
    startAddr = curAddr = tones;
    nextNoteMs = millis();
    isPlaying = true;
    fillBufferFromFX();
}

void ArduboyTonesFX::noTone() {
    if (channel >= 0) {
        gb.sound.stop(channel);
        channel = -1;
    }
    isPlaying = false;
}

void ArduboyTonesFX::volumeMode(uint8_t) {}

bool ArduboyTonesFX::playing() {
    return isPlaying;
}

// Called once per frame: starts the next note when the current one has elapsed.
void ArduboyTonesFX::fillBufferFromFX() {

    if (!isPlaying) return;

    uint32_t now = millis();
    if ((int32_t)(now - nextNoteMs) < 0) return;

    if (channel >= 0) {
        gb.sound.stop(channel);
        channel = -1;
    }

    for (uint8_t guard = 0; guard < 64; guard++) {

        FX::seekData(curAddr);
        uint16_t freq = FX::readPendingUInt16();

        if (freq == TONES_END) {
            isPlaying = false;
            return;
        }

        if (freq == TONES_REPEAT) {
            curAddr = startAddr;
            continue;
        }

        uint16_t dur = FX::readPendingLastUInt16();
        curAddr += 4;
        freq &= ~TONE_HIGH_VOLUME;
        if (dur == 0) dur = 0xFFFF;             // ArduboyTones: duration 0 plays until the next tone

        if (freq != NOTE_REST && (outputEnabled == nullptr || outputEnabled())) {
            channel = gb.sound.tone(freq, dur);
        }

        nextNoteMs += dur;
        if ((int32_t)(now - nextNoteMs) < 0) return;    // note still running at the next frame
    }
}
