#pragma once

// The game draws, plays and saves on its own thread, while Windows' messages arrive on another. Everything which the
// messages ask for - a new window size, a pause, the end of the game - is done by the game's thread at its next pause
// point: when a picture is shown, or while it waits. There it holds no locks and is not writing any file.

enum PAUSE_REASON : unsigned long {
    PAUSE_INACTIVE = 1,
    PAUSE_QUESTION = 2,
    PAUSE_JOYSTICK = 4,
};

// All of these are called by the game's thread.
struct PAUSE_ACTIONS {
    void(*resize)(unsigned width, unsigned height);
    void(*redraw)();                // shows the last picture again, after a resize during a pause
    void(*sound)(bool on);          // stops or continues sounds and films
    void(*closing)();               // the last thing the game's thread does
};
void Pause_Setup(const PAUSE_ACTIONS& actions);

// To be called once by the game's thread, when it starts.
void Pause_Game_Thread();
bool Pause_Is_Game_Thread();

// By the game's thread. Does nothing on another thread.
void Pause_Point();

// By the window's thread. These do not wait.
void Pause_Set(PAUSE_REASON reason, bool on);
void Pause_Resize(unsigned width, unsigned height);
void Pause_Close();
// Waits until the game has paused. False if it has not after this time.
bool Pause_Wait(unsigned long milliseconds);
