// prince_of_arabia.ino - Gamebuino META port of "Prince of Arabia" (Press Play On Tape, Arduboy FX, 2023).
//
// Original game: https://github.com/Press-Play-On-Tape/PrinceOfArabia  (version 1.4)
//   Concept:  Jordan Mechner (Prince of Persia, 1989)
//   Code:     filmote, Mr.Blinky, acedent
//   Graphics: clintonium-119, vampirics
//   Music:    raspberrybrain
//
// This file replaces PrinceOfArabia.ino. The game logic (PrinceOfArabia_*.ino, src/) is the original
// code; Arduboy2.h, ArduboyFX.h, Sprites.h and src/ArduboyTonesFX.h are the META compatibility layer.
// The FX data file must be on the SD card as /prince_of_arabia/FXDATA.BIN (see README.md).
//
// Timing: the game logic runs at the original 45 steps per second whatever the display rate; when a
// frame takes longer than one step, the extra steps run without drawing (FX::setRenderEnabled).

#include "src/utils/Arduboy2Ext.h"
#include "src/ArduboyTonesFX.h"
#include "ArduboyFX.h"

#include "src/utils/Constants.h"
#include "src/utils/Enums.h"
#include "src/utils/Stack.h"
#include "src/utils/FadeEffects.h"
#include "src/entities/Entities.h"
#include "src/fonts/Font3x5.h"
#include "src/utils/EEPROM_Utils.h"

#if DISPLAY_MODE != DISPLAY_MODE_INDEX
#error "config-gamebuino.h was not picked up by the Gamebuino META library: the display must be in index mode"
#endif

#ifdef SAVE_MEMORY_USB
ARDUBOY_NO_USB
#endif

Arduboy2Ext arduboy;

#ifndef SAVE_MEMORY_SOUND

    uint16_t buffer[16];

    ArduboyTonesFX sound(arduboy.audio.enabled, buffer);

#endif

#if (defined(DEBUG) && defined(DEBUG_ONSCREEN_DETAILS)) or (defined(DEBUG) && defined(DEBUG_ONSCREEN_DETAILS_MIN))
    Font3x5 font3x5 = Font3x5();
#endif

#ifdef DEBUG_LEVELS
uint8_t startLevel = STARTING_LEVEL;
#endif

Cookie cookie;
Stack <int16_t, Constants::StackSize> princeStack;
Prince &prince = cookie.prince;
Stack <int16_t, Constants::StackSize> enemyStack;
Mouse mouse;
uint8_t bCounter = 0;

#ifndef SAVE_MEMORY_ENEMY
Enemy &enemy = cookie.enemy;
#endif

Level &level = cookie.level;
GamePlay &gamePlay = cookie.gamePlay;
TitleScreenVars titleScreenVars;
MenuItem menu;

#ifndef SAVE_MEMORY_OTHER
    FadeEffects fadeEffect;
#endif

// META port: credits page shown once at start-up, before the original splash screen.
static bool     creditsDone  = false;
static uint16_t creditsTimer = 0;

// META port: game logic clock, 45 steps per second, at most 3 steps per displayed frame.
static const uint32_t LOGIC_STEP_US = 1000000UL / Constants::FrameRate;
static const uint8_t  LOGIC_MAX_STEPS = 3;
static uint32_t logicAccumUs = 0;
static uint32_t lastStepMicros = 0;


// ----------------------------------------------------------------------------
//  META port: the FX data file is missing on the SD card.
//
static void fxDataMissing() {

    bool sdOk   = gb.sdInited;
    bool dirOk  = SD.exists("/prince_of_arabia");
    bool fileOk = SD.exists("FXDATA.BIN");            // relative: the game folder is the working directory

    while (true) {

        while (!gb.update());

        gb.display.clear();
        gb.display.setFontSize(1);
        gb.display.setColor(ColorIndex::red);
        gb.display.setCursor(4, 20);
        gb.display.print("/prince_of_arabia/FXDATA.BIN absent");
        gb.display.setColor(ColorIndex::white);
        gb.display.setCursor(12, 36);
        gb.display.print("Copiez FXDATA.BIN dans le dossier");
        gb.display.setCursor(12, 44);
        gb.display.print("prince_of_arabia de la carte SD,");
        gb.display.setCursor(12, 52);
        gb.display.print("puis redemarrez la console.");

        gb.display.setColor(ColorIndex::lightblue);
        gb.display.setCursor(12, 72);
        gb.display.print(sdOk ? "Carte SD   : initialisee" : "Carte SD   : NON INITIALISEE");
        gb.display.setCursor(12, 80);
        gb.display.print(dirOk ? "Dossier    : present" : "Dossier    : ABSENT");
        gb.display.setCursor(12, 88);
        gb.display.print(fileOk ? "FXDATA.BIN : present" : "FXDATA.BIN : ABSENT");
        gb.display.setCursor(12, 104);
        gb.display.setColor(ColorIndex::gray);
        gb.display.print("Traces : port serie USB 115200");

    }

}


// ----------------------------------------------------------------------------
//  META port: credits of the original Arduboy game.
//
static void creditsScreen() {

    gb.display.clear();

    gb.display.setFontSize(2);
    gb.display.setColor(ColorIndex::beige);
    gb.display.setCursor(16, 6);
    gb.display.print("PRINCE OF ARABIA");

    gb.display.setFontSize(1);
    gb.display.setColor(ColorIndex::white);
    gb.display.setCursor(20, 24);
    gb.display.print("Jeu original Arduboy FX - 2023");
    gb.display.setColor(ColorIndex::yellow);
    gb.display.setCursor(44, 32);
    gb.display.print("Press Play On Tape");

    gb.display.setColor(ColorIndex::white);
    gb.display.setCursor(6, 46);
    gb.display.print("Code      filmote, Mr.Blinky, acedent");
    gb.display.setCursor(6, 54);
    gb.display.print("Graphisme clintonium-119, vampirics");
    gb.display.setCursor(6, 62);
    gb.display.print("Musique   raspberrybrain");
    gb.display.setCursor(6, 70);
    gb.display.print("Concept   Jordan Mechner,");
    gb.display.setCursor(6, 78);
    gb.display.print("          Prince of Persia (1989)");

    gb.display.setColor(ColorIndex::lightblue);
    gb.display.setCursor(22, 94);
    gb.display.print("Portage Gamebuino META - 2026");

    gb.display.setColor(ColorIndex::gray);
    gb.display.setCursor(62, 114);
    gb.display.print("A : jouer");

    creditsTimer++;

    bool skip = (creditsTimer > Constants::FrameRate) && (arduboy.justPressedButtons() & (A_BUTTON | B_BUTTON));
    bool timeout = creditsTimer > (uint16_t)Constants::FrameRate * 12;

    if (skip || timeout) {

        creditsDone = true;
        arduboy.clearButtonState();
        PoaDisplay::clearAll();
        FX::display(CLEAR_BUFFER);

    }

}


void setup() {

    gb.begin();                                 // META hardware: display, SD card, sound, buttons

    arduboy.boot();
    FX::display(CLEAR_BUFFER);
    #ifndef SAVE_MEMORY_SYSTEM_BUTTONS
    arduboy.systemButtons();
    #endif

    #ifdef USE_LED
    #ifndef MICROCADE
    arduboy.setRGBled(0, 0, 0);
    #endif
    #endif

    #ifndef SAVE_MEMORY_SOUND
        arduboy.audio.begin();
    #endif

    arduboy.setFrameRate(Constants::FrameRate);

  #ifdef SAVE_TO_FX

    FX::begin(FX_DATA_PAGE, FX_SAVE_PAGE);      // META: opens FXDATA.BIN in the game folder of the SD card
    if (!FX::dataOk()) fxDataMissing();         // never returns
    FX::loadGameState((uint8_t*)&cookie, sizeof(cookie));

  #else

    FX::begin(FX_DATA_PAGE);
    if (!FX::dataOk()) fxDataMissing();
    EEPROM_Utils::loadCookie(cookie);

  #endif

    prince.setStack(&princeStack);

    #ifndef SAVE_MEMORY_ENEMY
        enemy.setStack(&enemyStack);
    #endif

    #ifdef SAVE_MEMORY_OTHER
        gamePlay.gameState = GameState::Game_Init;
    #else
        #ifdef SAVE_MEMORY_PPOT
            gamePlay.gameState = GameState::Title_Init;
        #else
            gamePlay.gameState = GameState::SplashScreen_Init;
        #endif
    #endif

}


// ----------------------------------------------------------------------------
//  One step of the original game loop (logic and drawing).
//
static void gameFrame() {

    #ifndef SAVE_MEMORY_SOUND
        sound.fillBufferFromFX();
    #endif

    switch (gamePlay.gameState) {

        #ifndef SAVE_MEMORY_PPOT

            case GameState::SplashScreen_Init:

                splashScreen_Init();
                titleScreenVars.counter = 0;
                [[fallthrough]];

            case GameState::SplashScreen:

                splashScreen();
                break;
        #endif

        #ifndef SAVE_MEMORY_OTHER

            case GameState::Title_Init:

                #ifndef SAVE_MEMORY_SOUND
                    setSound(SoundIndex::Theme);
                #endif

                #ifndef SAVE_MEMORY_OTHER
                    fadeEffect.complete();
                #endif

                gamePlay.gameState = GameState::Title;

                title_Init();
                [[fallthrough]];

            case GameState::Title:

                title();
                break;

        #endif

        case GameState::Game_Init:

            #ifndef SAVE_MEMORY_SOUND
                sound.noTone();
            #endif

            game_Init();
            [[fallthrough]];

        case GameState::Game_StartLevel:
            game_StartLevel();
            game();
            break;

        case GameState::Game:
        #ifndef SAVE_MEMORY_OTHER
        case GameState::Menu:
        #endif

            game();
            break;


        default: break;

    }

    // Invert screen during play ?

    {

        bool invert = false;

        switch (prince.getStance()) {

            case Stance::Pickup_Sword_3:
            case Stance::Pickup_Sword_5:
            case Stance::Drink_Tonic_Small_12:
            case Stance::Drink_Tonic_Small_14:
            case Stance::Drink_Tonic_Large_12:
            case Stance::Drink_Tonic_Large_14:
            case Stance::Drink_Tonic_Poison_12:
            case Stance::Drink_Tonic_Poison_14:
            case Stance::Drink_Tonic_Float_12:
            case Stance::Drink_Tonic_Float_14:
                invert = true;
                break;

        }


        // Invert screen when striking player / enemy in sword fight ?

        Flash &flash = level.getFlash();

        #ifndef SAVE_MEMORY_ENEMY

            if (flash.frame == 1 && flash.type == FlashType::MirrorLevel12) {
                enemy.setStatus(Status::Dormant);
            }

        #endif

        if ((flash.frame == 2 || flash.frame == 4) && (flash.type == FlashType::SwordFight || flash.type == FlashType::MirrorLevel12)) {

            invert = true;

        }

        FX::enableOLED();
        arduboy.invert(invert);

    }


    // Handle fade effects ..

    #ifndef SAVE_MEMORY_OTHER

        if (!fadeEffect.isComplete()) {

            fadeEffect.draw(arduboy);
            fadeEffect.update();

        }

    #endif

    FX::display(CLEAR_BUFFER);

}


void loop() {

    if (!arduboy.nextFrame()) return;
    arduboy.pollButtons();

    if (!creditsDone) {                         // META port
        arduboy.tickFrameCount();
        creditsScreen();
        return;
    }

    // META port: how many 45 Hz logic steps are due for this displayed frame
    uint32_t now = micros();
    if (lastStepMicros == 0) lastStepMicros = now;
    logicAccumUs += now - lastStepMicros;
    lastStepMicros = now;

    uint8_t steps = 0;
    while (logicAccumUs >= LOGIC_STEP_US && steps < LOGIC_MAX_STEPS) {
        logicAccumUs -= LOGIC_STEP_US;
        steps++;
    }
    if (logicAccumUs >= LOGIC_STEP_US) logicAccumUs = 0;      // too far behind: drop the backlog
    if (steps == 0) steps = 1;

    for (uint8_t s = 0; s < steps; s++) {
        FX::setRenderEnabled(s == steps - 1);               // only the last step draws
        if (s > 0) arduboy.settleButtons();                 // no repeated "just pressed"
        arduboy.tickFrameCount();
        gameFrame();
    }
    FX::setRenderEnabled(true);

}
