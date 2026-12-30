// PoaCompat_Arduboy2.cpp - Arduboy2 compatibility layer implementation (Gamebuino META port).
#include "Arduboy2.h"
#include "Sprites.h"

uint16_t Arduboy2Base::frameCount = 0;
uint8_t Arduboy2Base::currentButtonState = 0;
uint8_t Arduboy2Base::previousButtonState = 0;
uint8_t Arduboy2Base::ledR = 0;
uint8_t Arduboy2Base::ledG = 0;
uint8_t Arduboy2Base::ledB = 0;

namespace PoaStats {
    uint32_t updateUs = 0;
    uint32_t drawUs = 0;
    uint32_t sdUs = 0;
    uint16_t fps = 0;
    uint16_t logicSteps = 0;
    uint16_t updateMs = 0;
    uint16_t drawMs = 0;
    uint16_t sdMs = 0;
    uint16_t logicMs = 0;
    uint32_t calls = 0;
    uint32_t columns = 0;
    uint32_t pixels = 0;
    uint32_t staticSkipped = 0;
}

namespace {

    bool g_clearPending = false;
    bool g_inverted = false;
    bool g_fullRedraw = true;
    uint32_t g_sceneKey = 0xFFFFFFFF;
    uint32_t g_lastFrameMs = 0;

    // Partial screen refresh: cells modified during the frame, sent to the TFT after the frame.
    uint32_t g_flushMask[PoaDisplay::CELLS_Y];
    bool     g_fullFlush = true;
    bool     g_displayCalled = false;       // FX::display() seen during this frame
    uint32_t g_lut[256];                    // frame buffer byte (2 pixels) -> 2 x RGB565, TFT byte order
    const Color* g_lutPalette = nullptr;
    uint32_t g_band[160 * 8 / 2];           // one cell row, converted (32-bit aligned: the Cortex-M0+ faults on unaligned words)

#ifdef POA_SERIAL_DEBUG
    // Remote control over the USB serial port (tools/console.py): one character per command.
    //   A B U D L R : press that button for 6 frames      a b u d l r : hold it for 45 frames (1 s)
    //   P : dump the frame buffer (screenshot)             F : toggle the on-screen statistics
    uint8_t  g_virtButtons = 0;
    uint16_t g_virtFrames = 0;
    bool     g_overlay = true;
    bool     g_dumpRequested = false;

    // Sent at the end of a drawn frame (see endOfFrame), so that the sprites are in the buffer.
    void dumpFrameBuffer() {
        SerialUSB.print("\nFB:");
        SerialUSB.write((const uint8_t*)gb.display._buffer, 80 * 128);
        SerialUSB.println(":FB");
    }

    void pollSerialCommands() {
        while (SerialUSB.available()) {
            int ch = SerialUSB.read();
            uint8_t mask = 0;
            uint16_t frames = 6;
            switch (ch) {
                case 'A': mask = A_BUTTON;     break;
                case 'B': mask = B_BUTTON;     break;
                case 'U': mask = UP_BUTTON;    break;
                case 'D': mask = DOWN_BUTTON;  break;
                case 'L': mask = LEFT_BUTTON;  break;
                case 'R': mask = RIGHT_BUTTON; break;
                case 'a': mask = A_BUTTON;     frames = 45; break;
                case 'b': mask = B_BUTTON;     frames = 45; break;
                case 'u': mask = UP_BUTTON;    frames = 45; break;
                case 'd': mask = DOWN_BUTTON;  frames = 45; break;
                case 'l': mask = LEFT_BUTTON;  frames = 45; break;
                case 'r': mask = RIGHT_BUTTON; frames = 45; break;
                case 'F': g_overlay = !g_overlay; break;
                case 'P': g_dumpRequested = true; break;
                default: break;
            }
            if (mask) { g_virtButtons = mask; g_virtFrames = frames; }
        }
        if (g_virtFrames) g_virtFrames--;
        else g_virtButtons = 0;
    }
#endif

    // Arduboy invert(): everything lit becomes black on a white background (sword hits, potions).
    const Color invertedPalette[16] = {
        Color::white, Color::black, Color::black, Color::black,
        Color::black, Color::black, Color::black, Color::black,
        Color::black, Color::black, Color::black, Color::black,
        Color::black, Color::black, Color::black, Color::black
    };
}

// ---------------------------------------------------------------------------------------------
// PoaDisplay
// ---------------------------------------------------------------------------------------------
namespace PoaDisplay {

    uint32_t dirtyPrev[CELLS_Y];
    uint32_t dirtyNow[CELLS_Y];
    bool sceneActive = false;

    void clearAll() {
        memset(gb.display._buffer, 0, 80 * 128);
    }

    void requestClear(bool clear) {
        g_clearPending = clear;
    }

    void invalidateAll() {
        g_fullRedraw = true;
    }

    void beginScene(uint32_t key) {
        sceneActive = true;
        if (key != g_sceneKey) {
            // The view or the map changed: nothing drawn yet in this frame, redraw everything now.
            g_sceneKey = key;
            clearAll();
            for (uint8_t r = 0; r < CELLS_Y; r++) dirtyPrev[r] = CELLS_ALL;
            g_fullFlush = true;
        }
    }

    void requestFullFlush() {
        g_fullFlush = true;
    }

    // Sends the cells modified during the last frame to the TFT, converting the 4-bit pixels with a
    // 256-entry table. Each run of contiguous cells in a cell row is one DMA transfer.
    void flush() {
        const Color* palette = gb.display.getPalette();
        if (palette != g_lutPalette) {
            g_lutPalette = palette;
            for (uint16_t b = 0; b < 256; b++) {
                uint16_t hi = (uint16_t)palette[b >> 4], lo = (uint16_t)palette[b & 0x0F];
                hi = (uint16_t)((hi << 8) | (hi >> 8));
                lo = (uint16_t)((lo << 8) | (lo >> 8));
                g_lut[b] = (uint32_t)hi | ((uint32_t)lo << 16);
            }
            g_fullFlush = true;
        }
        if (!g_displayCalled) g_fullFlush = true;
        g_displayCalled = false;

        for (uint8_t r = 0; r < CELLS_Y; r++) {
            uint32_t bits = g_fullFlush ? CELLS_ALL : g_flushMask[r];
            g_flushMask[r] = 0;
            if (!bits) continue;
            uint8_t c = 0;
            while (c < CELLS_X) {
                if (!(bits & (1UL << c))) { c++; continue; }
                uint8_t c0 = c;
                while (c < CELLS_X && (bits & (1UL << c))) c++;
                const uint16_t w = (uint16_t)(c - c0) * 8;
                const uint8_t* src = (const uint8_t*)gb.display._buffer + (uint16_t)r * 8 * 80 + c0 * 4;
                uint32_t* dst = g_band;
                for (uint8_t line = 0; line < 8; line++, src += 80) {
                    for (uint8_t i = 0; i < w / 2; i++) *dst++ = g_lut[src[i]];
                }
                gb.tft.drawBuffer(c0 * 8, r * 8, (uint16_t*)g_band, w, 8);
            }
        }
        g_fullFlush = false;
    }

    void markRect(int16_t sx0, int16_t sy0, int16_t sx1, int16_t sy1) {
        if (sx0 < 0) sx0 = 0;
        if (sy0 < 0) sy0 = 0;
        if (sx1 > 160) sx1 = 160;
        if (sy1 > 128) sy1 = 128;
        if (sx0 >= sx1 || sy0 >= sy1) return;
        uint8_t cx0 = sx0 >> 3, cx1 = (sx1 - 1) >> 3;
        uint8_t cy0 = sy0 >> 3, cy1 = (sy1 - 1) >> 3;
        uint32_t bits = ((2UL << cx1) - 1) & ~((1UL << cx0) - 1);
        for (uint8_t r = cy0; r <= cy1; r++) dirtyNow[r] |= bits;
    }

    // Start of a displayed frame: clear the cells that must be redrawn (or everything).
    void startFrame() {
        if (!g_clearPending) return;
        g_clearPending = false;
        uint32_t now = millis();
        if (now - g_lastFrameMs > 400) g_fullRedraw = true;     // long pause: home menu was open
        g_lastFrameMs = now;
        if (g_fullRedraw || !sceneActive) {
            g_fullRedraw = false;
            g_sceneKey = 0xFFFFFFFF;
            clearAll();
            for (uint8_t r = 0; r < CELLS_Y; r++) dirtyPrev[r] = CELLS_ALL;
            g_fullFlush = true;
        }
        else {
            for (uint8_t r = 0; r < CELLS_Y; r++) {
                uint32_t bits = dirtyPrev[r];
                if (!bits) continue;
                uint8_t* row = (uint8_t*)gb.display._buffer + (uint16_t)r * 8 * 80;
                for (uint8_t c = 0; c < CELLS_X; c++) {
                    if (!(bits & (1UL << c))) continue;
                    uint8_t* p = row + c * 4;
                    for (uint8_t i = 0; i < 8; i++, p += 80) { p[0] = 0; p[1] = 0; p[2] = 0; p[3] = 0; }
                }
            }
        }
        for (uint8_t r = 0; r < CELLS_Y; r++) dirtyNow[r] = 0;
        sceneActive = false;
    }

    void setInverted(bool inverted) {
        static const Color* normalPalette = nullptr;
        if (normalPalette == nullptr) normalPalette = gb.display.getPalette();   // library default palette
        if (inverted == g_inverted) return;
        g_inverted = inverted;
        gb.display.setPalette(inverted ? invertedPalette : normalPalette);
        g_fullFlush = true;                     // every pixel changes colour
    }

    // Left side of the fade keeps the even rows (Arduboy "&= 0x55"), right side the odd rows ("&= 0xAA").
    void maskColumn(int16_t x, bool keepEvenRows) {
        if (x < GX0 || x >= GX1) return;
        for (int16_t y = GY0; y < GY1; y++) {
            if (((y & 1) != 0) == keepEvenRows) putPixel(x, y, COLOR_BG);
        }
    }

    void endOfFrame() {
        #ifdef POA_SERIAL_DEBUG
        // fps, then milliseconds per frame: Gamebuino update, drawing, SD reads, game logic
        if (g_overlay) {
            // Frame rate only on screen (the detail is on the serial port): keeps the redraw small.
            gb.display.setFontSize(1);
            gb.display.setColor(ColorIndex::lightgreen);
            gb.display.setCursor(1, 122);
            gb.display.print(PoaStats::fps);
            markRect(0, 120, 16, 128);
        }
        if (g_dumpRequested) {
            g_dumpRequested = false;
            dumpFrameBuffer();
        }
        #endif
        // The cells cleared or drawn this frame are sent to the TFT; the cells touched this frame
        // are cleared and redrawn next frame.
        g_displayCalled = true;
        if (!sceneActive) g_fullRedraw = true;
        for (uint8_t r = 0; r < CELLS_Y; r++) {
            g_flushMask[r] = dirtyPrev[r] | dirtyNow[r];
            dirtyPrev[r] = dirtyNow[r];
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Audio: maps to the META mute setting
// ---------------------------------------------------------------------------------------------
bool Arduboy2Audio::enabled()  { return !gb.sound.isMute(); }
void Arduboy2Audio::begin()    {}
void Arduboy2Audio::on()       { gb.sound.unmute(); }
void Arduboy2Audio::off()      { gb.sound.mute(); }
void Arduboy2Audio::toggle()   { if (enabled()) off(); else on(); }
void Arduboy2Audio::saveOnOff() {}

// ---------------------------------------------------------------------------------------------
// Arduboy2Base
// ---------------------------------------------------------------------------------------------
void Arduboy2Base::boot() {
    PoaDisplay::clearAll();
}

void Arduboy2Base::setFrameRate(uint8_t rate) {
    gb.setFrameRate(rate);
}

// gb.update() ends the previous frame (home menu, sound, lights) and returns true when a new frame
// may start. Its full-screen transfer is skipped by giving the TFT a zero size during the call
// (Graphics::_width and _height are public in the META library); the modified cells are then sent
// by PoaDisplay::flush(). The real size is kept while HOME is pressed so that the home menu can draw.
bool Arduboy2Base::nextFrame() {
    uint32_t t0 = micros();
    const bool wasFrameEnd = gb.frameEndFlag;
    const bool homeHeld = gb.buttons.repeat(BUTTON_HOME, 0);
    const int16_t tw = gb.tft._width, th = gb.tft._height;
    if (!homeHeld) { gb.tft._width = 0; gb.tft._height = 0; }
    bool ready = gb.update();
    gb.tft._width = tw;
    gb.tft._height = th;
    if (!wasFrameEnd && gb.frameEndFlag) {
        if (homeHeld) PoaDisplay::requestFullFlush();
        PoaDisplay::flush();                    // end of frame work just ran: send our frame
    }
    PoaStats::updateUs += micros() - t0;
    if (!ready) return false;

    #ifdef POA_SERIAL_DEBUG
    {
        static uint32_t lastReport = 0;
        static uint16_t frames = 0;
        frames++;
        uint32_t now = millis();
        if (now - lastReport >= 5000) {
            if (lastReport) {
                PoaStats::fps = (uint16_t)((frames * 1000UL) / (now - lastReport));
                uint32_t frameUs = (now - lastReport) * 1000UL / frames;
                uint32_t upd = PoaStats::updateUs / frames;
                uint32_t drw = PoaStats::drawUs / frames;
                uint32_t sd  = PoaStats::sdUs / frames;
                PoaStats::updateMs = upd / 1000;
                PoaStats::drawMs   = (drw - sd) / 1000;
                PoaStats::sdMs     = sd / 1000;
                PoaStats::logicMs  = (frameUs > upd + drw) ? (frameUs - upd - drw) / 1000 : 0;
                SerialUSB.print("fps: "); SerialUSB.print(PoaStats::fps);
                SerialUSB.print("  frame "); SerialUSB.print(frameUs / 1000);
                SerialUSB.print(" ms = update "); SerialUSB.print(upd / 1000);
                SerialUSB.print(" + draw "); SerialUSB.print((drw - sd) / 1000);
                SerialUSB.print(" + sd "); SerialUSB.print(sd / 1000);
                SerialUSB.print(" + logic "); SerialUSB.print((frameUs - upd - drw) / 1000);
                SerialUSB.print("  (logic steps/frame x100: "); SerialUSB.print((PoaStats::logicSteps * 100UL) / frames);
                SerialUSB.print(")  per frame: draws "); SerialUSB.print(PoaStats::calls / frames);
                SerialUSB.print(" columns "); SerialUSB.print(PoaStats::columns / frames);
                SerialUSB.print(" pixels "); SerialUSB.print(PoaStats::pixels / frames);
                SerialUSB.print(" static columns skipped "); SerialUSB.println(PoaStats::staticSkipped / frames);
            }
            lastReport = now;
            frames = 0;
            PoaStats::updateUs = PoaStats::drawUs = PoaStats::sdUs = 0;
            PoaStats::logicSteps = 0;
            PoaStats::calls = PoaStats::columns = PoaStats::pixels = PoaStats::staticSkipped = 0;
        }
    }
    #endif

    PoaDisplay::startFrame();
    return true;
}

void Arduboy2Base::pollButtons() {
    previousButtonState = currentButtonState;
    uint8_t s = 0;
    if (gb.buttons.repeat(BUTTON_LEFT, 0))  s |= LEFT_BUTTON;
    if (gb.buttons.repeat(BUTTON_RIGHT, 0)) s |= RIGHT_BUTTON;
    if (gb.buttons.repeat(BUTTON_UP, 0))    s |= UP_BUTTON;
    if (gb.buttons.repeat(BUTTON_DOWN, 0))  s |= DOWN_BUTTON;
    if (gb.buttons.repeat(BUTTON_A, 0))     s |= A_BUTTON;
    if (gb.buttons.repeat(BUTTON_B, 0))     s |= B_BUTTON;
    if (gb.buttons.repeat(BUTTON_MENU, 0))  s |= MENU_BUTTON;
    #ifdef POA_SERIAL_DEBUG
    pollSerialCommands();
    s |= g_virtButtons;
    #endif
    currentButtonState = s;
}

void Arduboy2Base::settleButtons() {
    previousButtonState = currentButtonState;
}

void Arduboy2Base::tickFrameCount() {
    frameCount++;
    PoaStats::logicSteps++;
}

bool Arduboy2Base::pressed(uint8_t buttons) const      { return (currentButtonState & buttons) == buttons; }
bool Arduboy2Base::notPressed(uint8_t buttons) const   { return (currentButtonState & buttons) == 0; }
bool Arduboy2Base::justPressed(uint8_t button) const   { return (justPressedButtons() & button) != 0; }
bool Arduboy2Base::justReleased(uint8_t button) const  { return (justReleasedButtons() & button) != 0; }
uint8_t Arduboy2Base::buttonsState() const             { return currentButtonState; }

void Arduboy2Base::display()            { PoaDisplay::requestClear(false); }
void Arduboy2Base::display(bool clear)  { PoaDisplay::requestClear(clear); }
void Arduboy2Base::invert(bool inverse) { PoaDisplay::setInverted(inverse); }

void Arduboy2Base::drawPixel(int16_t x, int16_t y, uint8_t color) {
    if (!PoaDisplay::inWindow(x, y)) return;
    uint8_t c;
    switch (color) {
        case BLACK:  c = PoaDisplay::COLOR_BG; break;
        case INVERT: c = PoaDisplay::getPixel(x, y) ? PoaDisplay::COLOR_BG : PoaDisplay::COLOR_WHITE; break;
        default:     c = PoaDisplay::COLOR_WHITE; break;
    }
    PoaDisplay::putPixel(x, y, c);
}

void Arduboy2Base::fillRect(int16_t x, int16_t y, uint8_t w, uint8_t h, uint8_t color) {
    for (int16_t yy = y; yy < y + h; yy++) {
        for (int16_t xx = x; xx < x + w; xx++) {
            drawPixel(xx, yy, color);
        }
    }
}

void Arduboy2Base::fillScreen(uint8_t color) {
    fillRect(0, 0, WIDTH, HEIGHT, color);
}

void Arduboy2Base::clear() {
    PoaDisplay::clearAll();
    PoaDisplay::invalidateAll();
}

bool Arduboy2Base::collide(Point point, Rect rect) const {
    return point.x >= rect.x && point.x < rect.x + rect.width &&
           point.y >= rect.y && point.y < rect.y + rect.height;
}

bool Arduboy2Base::collide(Rect rect1, Rect rect2) const {
    return rect1.x < rect2.x + rect2.width  && rect1.x + rect1.width  > rect2.x &&
           rect1.y < rect2.y + rect2.height && rect1.y + rect1.height > rect2.y;
}

// The Arduboy RGB LED becomes the eight META NeoPixels.
void Arduboy2Base::updateLeds() {
    gb.lights.fill(gb.createColor(ledR, ledG, ledB));
}

void Arduboy2Base::setRGBled(uint8_t red, uint8_t green, uint8_t blue) {
    ledR = red; ledG = green; ledB = blue;
    updateLeds();
}

void Arduboy2Base::setRGBled(uint8_t color, uint8_t val) {
    switch (color) {
        case RED_LED:   ledR = val; break;
        case GREEN_LED: ledG = val; break;
        case BLUE_LED:  ledB = val; break;
        default: break;
    }
    updateLeds();
}

void Arduboy2Base::setRGBledRedOn()    { setRGBled(RED_LED, 255); }
void Arduboy2Base::setRGBledRedOff()   { setRGBled(RED_LED, 0); }
void Arduboy2Base::setRGBledGreenOn()  { setRGBled(GREEN_LED, 255); }
void Arduboy2Base::setRGBledGreenOff() { setRGBled(GREEN_LED, 0); }
void Arduboy2Base::setRGBledBlueOn()   { setRGBled(BLUE_LED, 255); }
void Arduboy2Base::setRGBledBlueOff()  { setRGBled(BLUE_LED, 0); }

// Arduboy2Ext ---------------------------------------------------------------------------------
uint8_t Arduboy2Base::justPressedButtons() const  { return (uint8_t)(~previousButtonState & currentButtonState); }
uint8_t Arduboy2Base::justReleasedButtons() const { return (uint8_t)(previousButtonState & ~currentButtonState); }
uint8_t Arduboy2Base::pressedButtons() const      { return currentButtonState; }
void Arduboy2Base::clearButtonState()             { currentButtonState = previousButtonState = 0; }
void Arduboy2Base::resetFrameCount()              { frameCount = 0; }
uint16_t Arduboy2Base::getFrameCount() const      { return frameCount; }
void Arduboy2Base::setFrameCount(uint16_t val) const { frameCount = val; }
uint8_t Arduboy2Base::getFrameCount(uint8_t mod, int8_t offset) const { return (frameCount + offset) % mod; }
bool Arduboy2Base::getFrameCountHalf(uint8_t mod) const { return getFrameCount(mod) > (mod / 2); }
bool Arduboy2Base::isFrameCount(uint8_t mod) const      { return (frameCount % mod) == 0; }
bool Arduboy2Base::isFrameCount(uint8_t mod, uint8_t val) const { return (frameCount % mod) == val; }

// Same LFSR as the original, the AVR timer register is replaced by the microsecond counter.
uint8_t Arduboy2Base::randomLFSR(uint8_t min, uint8_t max) {
    static uint16_t rnd = 0xACE1;
    uint16_t r = rnd;
    r ^= (uint16_t)micros();
    (r & 1) ? r = (r >> 1) ^ 0xB400 : r >>= 1;
    rnd = r;
    return r % (max - min) + min;
}

// ---------------------------------------------------------------------------------------------
// Sprites (debug font only)
// ---------------------------------------------------------------------------------------------
static void spriteDraw(int16_t x, int16_t y, const uint8_t* bitmap, uint8_t frame, bool erase) {
    uint8_t w = pgm_read_byte(bitmap);
    uint8_t h = pgm_read_byte(bitmap + 1);
    uint8_t pages = (h + 7) / 8;
    const uint8_t* data = bitmap + 2 + (uint16_t)frame * pages * w;
    for (uint8_t page = 0; page < pages; page++) {
        for (uint8_t c = 0; c < w; c++) {
            uint8_t b = pgm_read_byte(data + page * w + c);
            for (uint8_t bit = 0; bit < 8; bit++) {
                if (!(b & (1 << bit))) continue;
                int16_t py = y + page * 8 + bit;
                int16_t px = x + c;
                if (py >= y + h || !PoaDisplay::inWindow(px, py)) continue;
                PoaDisplay::putPixel(px, py, erase ? PoaDisplay::COLOR_BG : PoaDisplay::COLOR_WHITE);
            }
        }
    }
}

void Sprites::drawSelfMasked(int16_t x, int16_t y, const uint8_t* bitmap, uint8_t frame) { spriteDraw(x, y, bitmap, frame, false); }
void Sprites::drawErase(int16_t x, int16_t y, const uint8_t* bitmap, uint8_t frame)      { spriteDraw(x, y, bitmap, frame, true); }
