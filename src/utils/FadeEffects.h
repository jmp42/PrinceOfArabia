// FadeEffects.h - META port of the original fade effect.
//
// The original ANDs the Arduboy screen buffer columns with 0x55 (left side) and 0xAA (right side),
// which removes every other pixel row; here the same pattern is applied to the whole META window.
#pragma once

#include "Arduboy2Ext.h"

class FadeEffects {

    private:
        uint8_t fadeWidth = WIDTH;

    public:

        void complete(void) {
            this->fadeWidth = 0;
        }

        void reset(void) {
            this->fadeWidth = WIDTH;
        }

        bool isComplete(void) const {
            return (this->fadeWidth == 0);
        }

        void update(void) {

            if (this->fadeWidth >= 3){
                this->fadeWidth = this->fadeWidth - 3;
            }
            else {
                this->fadeWidth = 0;
            }

        }

        void draw(Arduboy2Ext & arduboy) const {

            (void)arduboy;

            PoaDisplay::invalidateAll();     // the masked pixels must be redrawn next frame

            // fadeWidth counts up to 128 columns on each side: enough to cover the 160 px window.
            for (uint8_t i = 0; i < this->fadeWidth; i++) {
                PoaDisplay::maskColumn(PoaDisplay::GX0 + i, true);
                PoaDisplay::maskColumn(PoaDisplay::GX1 - 1 - i, false);
            }

        }

};
