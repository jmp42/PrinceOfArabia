// PoaCompat_FX.cpp - ArduboyFX compatibility layer implementation (Gamebuino META port).
//
// Data model: FX addresses are byte offsets into fxdata-data.bin. Addresses covered by one of the
// FX_FLASH_RANGES are served from the copy kept in program flash, everything else is read from
// FXDATA.BIN in the game folder of the SD card.
#include "ArduboyFX.h"
#include "fx_flash_blob.h"

namespace {

    // Relative paths: gb.begin() creates the game folder on the SD card (/prince_of_arabia, from the
    // sketch name) and makes it the working directory, so the data and the save live there.
    const char* const FX_DATA_PATH = "FXDATA.BIN";
    const char* const FX_SAVE_PATH = "SAVE.BIN";

    File     fxFile;
    bool     fxReady = false;
    bool     renderEnabled = true;
    FxLayer  currentLayer = FxLayer::Default;
    FrameControl frameControl = { 0, 0, 0, 0 };

    // Sequential read cursor with a small read-ahead window for the SD card path.
    uint32_t rdAddr = 0;
    uint8_t  win[64];
    uint32_t winStart = 0xFFFFFFFF;
    uint16_t winLen = 0;

    // Whole sprite frame read in one go from the SD card (a 36x36 masked frame is 360 bytes).
    uint8_t frameBuf[1536];

    inline const uint8_t* flashPtr(uint32_t addr, uint32_t len) {
        for (uint8_t i = 0; i < FX_FLASH_RANGE_COUNT; i++) {
            const FxFlashRange& r = FX_FLASH_RANGES[i];
            if (addr >= r.base && addr + len <= r.base + r.size) return r.data + (addr - r.base);
        }
        return nullptr;
    }

    // Returns a pointer to len bytes at addr: directly into the flash copy, or read into tmp.
    const uint8_t* fetch(uint32_t addr, uint16_t len, uint8_t* tmp) {
        const uint8_t* p = flashPtr(addr, len);
        if (p) return p;
        uint32_t t0 = micros();
        int n = 0;
        if (fxReady && fxFile.seekSet(addr)) {
            n = fxFile.read(tmp, len);
            if (n < 0) n = 0;
        }
        if (n < (int)len) memset(tmp + n, 0, len - n);
        PoaStats::sdUs += micros() - t0;
        return tmp;
    }

    // ---------------------------------------------------------------------------------------
    // Colour table: default META palette index for each sprite sheet, by FX address.
    // Indices follow ColorIndex: 0 black, 1 darkblue, 2 purple, 3 green, 4 brown, 5 darkgray,
    // 6 gray, 7 white, 8 red, 9 orange, 10 yellow, 11 lightgreen, 12 lightblue, 13 blue,
    // 14 pink, 15 beige. TILE means "depends on the layer hint".
    // ---------------------------------------------------------------------------------------
    constexpr uint8_t TILE = 0xFF;
    constexpr uint8_t TILE_BACKGROUND = 5;
    constexpr uint8_t TILE_FOREGROUND = 6;

    struct ColorRule { uint32_t from; uint8_t color; };

    const ColorRule colorRules[] = {
        {      0,  7 },  // levels and sounds (never drawn)
        {  36626,  7 },  // PPOT logo
        {  37670, 15 },  // Title_PoP / Title_PoA logo
        {  40238,  6 },  // Title_Main castle
        {  45886,  7 },  // Title cursor, sound icon, credits
        {  47160,  7 },  // Saves, TimeRemaining, LevelNumber, PressA
        {  48268,  7 },  // TimeOut, IntroGame
        {  58684,  5 },  // Chambers_BG
        {  60872,  6 },  // Chambers_FG
        {  62924,  5 },  // Credits_BG
        {  63184,  7 },  // Eeek, LevelRect, Mouse, HourGlasses
        {  64350, 15 },  // Menu
        {  67042, 12 },  // Sword cursor
        {  67062,  7 },  // HUD background, numbers
        {  71782,  8 },  // Healths
        {  71796, 12 },  // Sword HUD, float potion HUD
        {  71814,  7 },  // HighScore
        {  71870, 12 },  // Sword on the floor
        {  71902, 15 },  // Skeleton bones
        {  71966,  4 },  // Gates
        {  72690, 12 },  // Blades
        {  73558,  4 },  // Exit doors
        {  75187,  8 },  // Small and large potions
        {  75291,  3 },  // Poison potion
        {  75439, 12 },  // Float potion
        {  75611,  4 },  // Decorative door
        {  75730,  6 },  // Collapsed and collapsing floors, floor buttons
        {  78914,  9 },  // Torches
        {  78978, 12 },  // Mirrors
        {  79078, 12 },  // Spikes
        {  80894,  9 },  // Sword fight flashes
        {  81426, TILE },// Dungeon tiles, collapsed tiles, torch tiles
        {  91646, 14 },  // Princess
        { 106630,  8 },  // Hearts
        { 106662,  2 },  // Jaffar
        { 113322,  7 },  // Prince
        { 256610,  2 },  // Mirror (shadow prince)
        { 336538, 10 },  // Guards
        { 363906, 15 },  // Skeletons
        { 391274,  3 },  // Space invaders
        { 394130,  7 },  // Invaders player, bullets, HUD, level numbers
        { 396335,  7 },  // Falling cut scene
        { 515583,  7 },  // Tables and title frame scripts
    };

    uint8_t colorFor(uint32_t address) {
        // The same sheet is drawn many times in a row (tiles): remember the last answer.
        static uint32_t lastAddress = 0xFFFFFFFF;
        static FxLayer  lastLayer = FxLayer::Default;
        static uint8_t  lastColor = 7;
        if (address == lastAddress && currentLayer == lastLayer) return lastColor;

        uint8_t color = 7;
        for (uint8_t i = 0; i < sizeof(colorRules) / sizeof(colorRules[0]); i++) {
            if (colorRules[i].from > address) break;
            color = colorRules[i].color;
        }
        if (color == TILE) {
            color = (currentLayer == FxLayer::TilesBackground) ? TILE_BACKGROUND : TILE_FOREGROUND;
        }
        lastAddress = address;
        lastLayer = currentLayer;
        lastColor = color;
        return color;
    }
}

// ---------------------------------------------------------------------------------------------
// Data access
// ---------------------------------------------------------------------------------------------
bool FX::begin(const char* path) {
    if (fxReady) return true;
#ifdef POA_EMULATOR_BUILD
    (void)path;
    fxReady = true;                     // the whole data file is in flash, no SD card
#else
    fxFile = SD.open(path, FILE_READ);
    fxReady = fxFile.isOpen();
#endif
    winStart = 0xFFFFFFFF;
    POA_LOG_BEGIN();
    POA_LOG("FX::begin ", path);
    POA_LOG("  SD initialised: ", gb.sdInited ? "yes" : "no");
    POA_LOG("  game folder /prince_of_arabia exists: ", SD.exists("/prince_of_arabia") ? "yes" : "no");
    POA_LOG("  file opened: ", fxReady ? "yes" : "no");
#ifndef POA_EMULATOR_BUILD
    if (fxReady) POA_LOG("  file size: ", fxFile.fileSize());
#endif
    return fxReady;
}

void FX::begin(uint16_t)                   { begin(FX_DATA_PATH); }
void FX::begin(uint16_t, uint16_t)         { begin(FX_DATA_PATH); }
bool FX::dataOk()                          { return fxReady; }
void FX::setLayer(FxLayer layer)           { currentLayer = layer; }
void FX::setRenderEnabled(bool enabled)    { renderEnabled = enabled; }
void FX::beginScene(uint32_t key)          { if (renderEnabled) PoaDisplay::beginScene(key); }

void FX::seekData(uint24_t address) {
    rdAddr = address;
}

void FX::seekDataArray(uint24_t address, uint8_t index, uint8_t offset, uint8_t elementSize) {
    seekData(address + (uint24_t)index * elementSize + offset);
}

uint8_t FX::readPendingUInt8() {
    uint8_t v = 0;
    const uint8_t* p = flashPtr(rdAddr, 1);
    if (p) {
        v = *p;
    }
    else {
        if (rdAddr < winStart || rdAddr >= winStart + winLen) {
            uint32_t t0 = micros();
            winStart = rdAddr;
            winLen = 0;
            if (fxReady && fxFile.seekSet(rdAddr)) {
                int n = fxFile.read(win, sizeof(win));
                winLen = (n > 0) ? (uint16_t)n : 0;
            }
            PoaStats::sdUs += micros() - t0;
        }
        if (winLen) v = win[rdAddr - winStart];
    }
    rdAddr++;
    return v;
}

uint8_t FX::readPendingLastUInt8() { return readPendingUInt8(); }
uint8_t FX::readEnd()              { return readPendingUInt8(); }

uint16_t FX::readPendingUInt16() {
    uint16_t hi = readPendingUInt8();
    uint16_t lo = readPendingUInt8();
    return (uint16_t)((hi << 8) | lo);
}

uint16_t FX::readPendingLastUInt16() { return readPendingUInt16(); }

uint24_t FX::readPendingUInt24() {
    uint24_t hi = readPendingUInt16();
    uint24_t lo = readPendingUInt8();
    return (hi << 8) | lo;
}

uint24_t FX::readPendingLastUInt24() { return readPendingUInt24(); }

uint32_t FX::readPendingUInt32() {
    uint32_t hi = readPendingUInt16();
    uint32_t lo = readPendingUInt16();
    return (hi << 16) | lo;
}

uint32_t FX::readPendingLastUInt32() { return readPendingUInt32(); }

void FX::readBytes(uint8_t* buffer, size_t length) {
    const uint8_t* p = flashPtr(rdAddr, length);
    if (p) {
        memcpy(buffer, p, length);
    }
    else {
        uint32_t t0 = micros();
        int n = 0;
        if (fxReady && fxFile.seekSet(rdAddr)) {
            n = fxFile.read(buffer, length);
            if (n < 0) n = 0;
        }
        if (n < (int)length) memset(buffer + n, 0, length - n);
        PoaStats::sdUs += micros() - t0;
    }
    rdAddr += length;
}

void FX::readBytesEnd(uint8_t* buffer, size_t length) { readBytes(buffer, length); }

void FX::readDataBytes(uint24_t address, uint8_t* buffer, size_t length) {
    seekData(address);
    readBytes(buffer, length);
}

uint8_t FX::readIndexedUInt8(uint24_t address, uint8_t index) {
    seekData(address + index);
    return readPendingLastUInt8();
}

uint16_t FX::readIndexedUInt16(uint24_t address, uint8_t index) {
    seekData(address + (uint24_t)index * 2);
    return readPendingLastUInt16();
}

uint24_t FX::readIndexedUInt24(uint24_t address, uint8_t index) {
    seekData(address + (uint24_t)index * 3);
    return readPendingLastUInt24();
}

// ---------------------------------------------------------------------------------------------
// Game state: SAVE.BIN in the game folder holds the raw Cookie structure.
// Like the FX library, the buffer is left untouched when there is no valid save.
// ---------------------------------------------------------------------------------------------
uint8_t FX::loadGameState(uint8_t* gameState, size_t size) {
#ifdef POA_EMULATOR_BUILD
    (void)gameState; (void)size;
    return 0;
#else
    File f = SD.open(FX_SAVE_PATH, FILE_READ);
    if (!f.isOpen()) return 0;
    uint8_t ok = 0;
    if (f.fileSize() == size) {
        if (f.read(gameState, size) == (int)size) ok = 1;
    }
    f.close();
    return ok;
#endif
}

void FX::saveGameState(const uint8_t* gameState, size_t size) {
#ifdef POA_EMULATOR_BUILD
    (void)gameState; (void)size;
#else
    File f = SD.open(FX_SAVE_PATH, O_RDWR | O_CREAT | O_TRUNC);
    if (!f.isOpen()) return;
    f.write(gameState, size);
    f.close();
#endif
}

// ---------------------------------------------------------------------------------------------
// Drawing. Same pixel semantics as the reference C implementation of FX::drawBitmap, expressed
// per pixel on the 16-colour buffer: where the mask bit is set, the pixel takes the sprite colour
// (bit 1) or the background (bit 0); in invert mode the bit is XOR-ed with the current pixel.
// ---------------------------------------------------------------------------------------------
void FX::drawBitmap(int16_t x, int16_t y, uint24_t address, uint8_t frame, uint8_t mode) {

    if (!renderEnabled) return;
    uint32_t t0 = micros();
    PoaStats::calls++;

    uint8_t hdr[4];
    const uint8_t* h = fetch(address, 4, hdr);
    int16_t width  = (int16_t)(((uint16_t)h[0] << 8) | h[1]);
    int16_t height = (int16_t)(((uint16_t)h[2] << 8) | h[3]);
    if (width <= 0 || height <= 0 || width > 256) return;
    if (x + width <= PoaDisplay::GX0 || x >= PoaDisplay::GX1 || y + height <= PoaDisplay::GY0 || y >= PoaDisplay::GY1) return;

    const bool masked  = mode & (1 << dbfMasked);
    const bool flip    = mode & (1 << dbfFlip);
    const bool invertM = mode & (1 << dbfInvert);
    const bool reverse = mode & (1 << dbfReverseBlack);
    const bool whiteBl = mode & (1 << dbfWhiteBlack);
    const bool black   = mode & (1 << dbfBlack);

    const uint8_t  color      = colorFor(address);
    const uint8_t  pages      = (uint8_t)((height + 7) >> 3);
    const uint16_t rowBytes   = masked ? (uint16_t)width * 2 : (uint16_t)width;
    const uint32_t frameBytes = (uint32_t)pages * rowBytes;
    const uint32_t base       = address + 4 + (uint32_t)frame * frameBytes;
    const uint8_t  lastmask   = (uint8_t)(0xFF >> ((8 - (height & 7)) & 7));

    // Static content (dungeon tile sheets drawn by the level renderer, HUD background) is only
    // redrawn in the dirty cells; everything else marks the cells it touches. The foreground tiles
    // and the HUD are drawn after the sprites, so they also use the cells dirtied in this frame.
    const bool isHud      = address >= 67062 && address < 67258;
    const bool staticTile = PoaDisplay::sceneActive && ((address >= 81426 && address < 91402) || isHud);
    const bool withNow    = (currentLayer == FxLayer::TilesForeground) || isHud;
    if (!staticTile) {
        PoaDisplay::markRect(x + PoaDisplay::OX, y + PoaDisplay::OY, x + width + PoaDisplay::OX, y + height + PoaDisplay::OY);
    }
    else {
        // Quick reject: most static tiles touch no cell that needs redrawing.
        int16_t sx0 = x + PoaDisplay::OX, sx1 = x + width + PoaDisplay::OX;
        int16_t sy0 = y + PoaDisplay::OY, sy1 = y + height + PoaDisplay::OY;
        if (sx0 < 0) sx0 = 0;
        if (sy0 < 0) sy0 = 0;
        if (sx1 > 160) sx1 = 160;
        if (sy1 > 128) sy1 = 128;
        const uint8_t  cx0 = (uint8_t)(sx0 >> 3), cx1 = (uint8_t)((sx1 - 1) >> 3);
        const uint8_t  cy0 = (uint8_t)(sy0 >> 3), cy1 = (uint8_t)((sy1 - 1) >> 3);
        const uint32_t colBits = ((2UL << cx1) - 1) & ~((1UL << cx0) - 1);
        uint32_t rowBits = 0;
        for (uint8_t r = cy0; r <= cy1; r++) {
            rowBits |= PoaDisplay::dirtyPrev[r];
            if (withNow) rowBits |= PoaDisplay::dirtyNow[r];
        }
        if (!(rowBits & colBits)) {
            PoaStats::drawUs += micros() - t0;
            return;
        }
    }

    // Whole frame in one read when it fits the buffer, otherwise one read per page row.
    const uint8_t* whole = nullptr;
    if (frameBytes <= sizeof(frameBuf)) whole = fetch(base, (uint16_t)frameBytes, frameBuf);
    else if (rowBytes > sizeof(frameBuf)) return;

    for (uint8_t page = 0; page < pages; page++) {

        const int16_t gy0 = y + (int16_t)page * 8;
        if (gy0 >= PoaDisplay::GY1) break;
        if (gy0 + 8 <= PoaDisplay::GY0) continue;

        const uint8_t  rowmask  = (page == pages - 1) ? lastmask : 0xFF;
        const uint8_t* src      = whole ? whole + (uint32_t)page * rowBytes
                                        : fetch(base + (uint32_t)page * rowBytes, rowBytes, frameBuf);
        const uint8_t  bitStart = (gy0 < PoaDisplay::GY0) ? (uint8_t)(PoaDisplay::GY0 - gy0) : 0;
        const uint8_t  bitEnd   = (gy0 + 8 > PoaDisplay::GY1) ? (uint8_t)(PoaDisplay::GY1 - gy0) : 8;
        uint8_t* const rowBase  = PoaDisplay::rowPtr(gy0 + bitStart);

        // Dirty cells covering this page row (two cell rows when the page straddles a boundary)
        uint32_t cellBits = PoaDisplay::CELLS_ALL;
        if (staticTile) {
            const uint8_t cyA = (uint8_t)((gy0 + bitStart + PoaDisplay::OY) >> 3);
            const uint8_t cyB = (uint8_t)((gy0 + bitEnd - 1 + PoaDisplay::OY) >> 3);
            cellBits = PoaDisplay::dirtyPrev[cyA] | PoaDisplay::dirtyPrev[cyB];
            if (withNow) cellBits |= PoaDisplay::dirtyNow[cyA] | PoaDisplay::dirtyNow[cyB];
            if (!cellBits) continue;
        }

        for (int16_t c = 0; c < width; c++) {

            const int16_t gx = flip ? (x + width - 1 - c) : (x + c);
            if (gx < PoaDisplay::GX0 || gx >= PoaDisplay::GX1) continue;
            const int16_t sx = gx + PoaDisplay::OX;              // META column, 0..159
            if (!(cellBits & (1UL << (sx >> 3)))) { PoaStats::staticSkipped++; continue; }
            PoaStats::columns++;

            uint8_t bitmapbyte = masked ? src[2 * c] : src[c];
            if (reverse) bitmapbyte ^= rowmask;
            uint8_t maskbyte = rowmask;
            if (whiteBl) maskbyte = bitmapbyte;
            if (black) bitmapbyte = 0;
            if (masked) {
                const uint8_t m = src[2 * c + 1];
                if (!whiteBl) maskbyte = m;
            }
            if (maskbyte == 0) continue;
            PoaStats::pixels += bitEnd - bitStart;

            const bool    odd    = sx & 1;
            const uint8_t keep   = odd ? 0xF0 : 0x0F;
            const uint8_t colNib = odd ? color : (uint8_t)(color << 4);
            const uint8_t nib[2] = { 0, colNib };
            uint8_t* p = rowBase + (sx >> 1);
            uint8_t m = maskbyte >> bitStart;
            uint8_t b = bitmapbyte >> bitStart;

            if (!invertM) {
                if (bitStart == 0 && bitEnd == 8) {
                    // Whole page inside the window: unrolled
                    #define POA_PIX(i) if (maskbyte & (1 << i)) p[80 * i] = (uint8_t)((p[80 * i] & keep) | ((bitmapbyte & (1 << i)) ? colNib : 0));
                    POA_PIX(0) POA_PIX(1) POA_PIX(2) POA_PIX(3) POA_PIX(4) POA_PIX(5) POA_PIX(6) POA_PIX(7)
                    #undef POA_PIX
                }
                else {
                    for (uint8_t n = bitEnd - bitStart; n; n--, m >>= 1, b >>= 1, p += 80) {
                        if (m & 1) *p = (uint8_t)((*p & keep) | nib[b & 1]);
                    }
                }
            }
            else {
                for (uint8_t n = bitEnd - bitStart; n; n--, m >>= 1, b >>= 1, p += 80) {
                    if (!(m & 1)) continue;
                    const uint8_t cur = odd ? (*p & 0x0F) : (*p >> 4);
                    *p = (uint8_t)((*p & keep) | nib[(b & 1) ^ (cur != 0 ? 1 : 0)]);
                }
            }
        }
    }

    PoaStats::drawUs += micros() - t0;
}

// Frame scripts: records of 9 bytes {int16 x, int16 y, uint24 bitmap, uint8 frame, uint8 mode}.
void FX::setFrame(uint24_t frame, uint8_t repeat) {
    frameControl.start   = frame;
    frameControl.current = frame;
    frameControl.repeat  = repeat;
    frameControl.count   = repeat;
}

uint8_t FX::drawFrame() {
    uint24_t frame = drawFrame(frameControl.current);
    uint8_t moreFrames = (uint8_t)((frame != 0) | frameControl.count);
    if (frameControl.count > 0) {
        frameControl.count--;
    }
    else {
        frameControl.count = frameControl.repeat;
        if (!moreFrames) frame = frameControl.start;
        frameControl.current = frame;
    }
    return moreFrames;
}

uint24_t FX::drawFrame(uint24_t address) {
    for (;;) {
        seekData(address);
        int16_t  fx    = (int16_t)readPendingUInt16();
        int16_t  fy    = (int16_t)readPendingUInt16();
        uint24_t bmp   = readPendingUInt24();
        uint8_t  frame = readPendingUInt8();
        uint8_t  mode  = readEnd();
        address += 9;
        drawBitmap(fx, fy, bmp, frame, mode);
        if (mode & dbmEndFrame) return address;
        if (mode & dbmLastFrame) return 0;
    }
}

void FX::display() {
    if (renderEnabled) PoaDisplay::endOfFrame();
    PoaDisplay::requestClear(false);
}

void FX::display(bool clear) {
    if (renderEnabled) PoaDisplay::endOfFrame();
    PoaDisplay::requestClear(clear);
}
