#include "pch.h"

#include <atomic>

#include "GamePause.h"

static PAUSE_ACTIONS actions{};
static std::atomic<DWORD> game_thread{ 0 };
static std::atomic<DWORD> reasons{ 0 };
static std::atomic<ULONGLONG> new_size{ 0 };    // width in the high half, 0: none
static std::atomic<bool> is_closing{ false };
static HANDLE wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
static HANDLE has_paused = CreateEventW(nullptr, TRUE, FALSE, nullptr);


//______________________________________________
void Pause_Setup(const PAUSE_ACTIONS& in_actions) {
    actions = in_actions;
}


//________________________
void Pause_Game_Thread() {
    game_thread = GetCurrentThreadId();
}


//________________________
bool Pause_Is_Game_Thread() {
    return GetCurrentThreadId() == game_thread;
}


//_________________________
static bool Apply_Resize() {
    const ULONGLONG size = new_size.exchange(0);
    if (!size)
        return false;
    actions.resize((unsigned)(size >> 32), (unsigned)size);
    return true;
}


//__________________
void Pause_Point() {

    static bool is_inside = false;      // only the game's thread gets past the first test
    if (GetCurrentThreadId() != game_thread || is_inside)
        return;
    is_inside = true;
    Apply_Resize();
    if (reasons || is_closing) {
        actions.sound(false);
        SetEvent(has_paused);
        while (reasons && !is_closing) {
            WaitForSingleObject(wake, INFINITE);
            if (Apply_Resize())
                actions.redraw();
        }
        if (is_closing) {
            actions.closing();
            Sleep(INFINITE);            // the end of the process ends this thread
        }
        ResetEvent(has_paused);
        actions.sound(true);
    }
    is_inside = false;
}


//________________________________________________
void Pause_Set(PAUSE_REASON reason, bool on) {
    if (on)
        reasons |= reason;
    else
        reasons &= ~(DWORD)reason;
    SetEvent(wake);
}


//________________________________________________
void Pause_Resize(unsigned width, unsigned height) {
    if (!width || !height)              // minimised
        return;
    new_size = (ULONGLONG)width << 32 | height;
    SetEvent(wake);
}


//__________________
void Pause_Close() {
    is_closing = true;
    SetEvent(wake);
}


// Messages which other threads send to this one are answered meanwhile: showing a picture can send some.
//______________________________________
bool Pause_Wait(unsigned long milliseconds) {
    const ULONGLONG end = GetTickCount64() + milliseconds;
    for (;;) {
        const ULONGLONG now = GetTickCount64();
        const DWORD result = MsgWaitForMultipleObjects(1, &has_paused, FALSE, now < end ? (DWORD)(end - now) : 0, QS_SENDMESSAGE);
        if (result == WAIT_OBJECT_0)
            return true;
        if (result != WAIT_OBJECT_0 + 1)
            return false;
        MSG message;
        PeekMessageW(&message, nullptr, WM_NULL, WM_NULL, PM_NOREMOVE);
    }
}
