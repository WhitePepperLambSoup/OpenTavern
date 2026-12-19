// Between the two halves of the iOS build: ios/Shell.mm talks to the system, src/main_ios.cpp runs the game.
// Apple's headers and the game's cannot meet in one file (both know a type called Fixed), so only plain C goes through here.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { PAD_A = 1, PAD_B = 2, PAD_X = 4, PAD_Y = 8, PAD_L = 16, PAD_R = 32, PAD_ZL = 64, PAD_ZR = 128, PAD_PLUS = 256, PAD_MINUS = 512, PAD_LS = 1024, PAD_RS = 2048,
       PAD_LEFT = 4096, PAD_RIGHT = 8192, PAD_UP = 16384, PAD_DOWN = 32768 };

// The shell calls these, on the main thread except tavernMix.
void tavernStart(const char *documents, const char *bundle, const char *args, const char *about);
void tavernWindow(int wide, int high);                  // the layer has this many pixels now
void tavernAway(int yes);                               // yes: returns once nothing is drawn any more, or after two seconds
void tavernTouch(int what, int id, float x, float y);   // 0 down, 1 moved, 2 up, 3 all of them taken away; in pixels of the layer
void tavernPad(int buttons, const float *axes);         // both sticks (down is positive), the cross, both triggers
void tavernTick(void);                                  // the screen is ready for the next picture
void tavernMix(int16_t *out, int frames);               // the sound's own thread: stereo, 48 kHz
void tavernNote(const char *text);                      // a line for the log

// The game calls these, on its own thread.
int shellContext(void);                                 // makes the graphics context and makes it current here
int shellStorage(unsigned renderbuffer, int *wide, int *high);     // gives the renderbuffer the memory of the layer
int shellPresent(unsigned renderbuffer);
void shellSound(int on);
int shellHeat(void);                                    // 0 cool to 3 critical, as the system judges it
void shellSorry(const char *title, const char *text);   // a message with one button, which ends the app
void shellLeave(void);
int shellSoundGaps(void);                               // how often the sound output skipped ahead since the last call
void shellLines(int most);                              // at most this many lines of pixels from now on, 0: as many as the screen has

#ifdef __cplusplus
}
#endif
