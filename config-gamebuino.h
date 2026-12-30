// config-gamebuino.h - Gamebuino META library settings for Prince of Arabia.
//
// 160x128 in 16 colours (index mode): the game is drawn pixel for pixel, coloured by sprite sheet.
#define DISPLAY_MODE DISPLAY_MODE_INDEX

// The game has its own splash and title screens: skip the library title screen at boot.
#define AUTOSHOW_TITLESCREEN 0

#define SOUND_CHANNELS 4

// The emulator build script appends "#define POA_EMULATOR_BUILD" here: whole FX data in flash, no SD card.
