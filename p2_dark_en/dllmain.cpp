/*
The MIT License (MIT)
Copyright © 2025 Matt Wells

Permission is hereby granted, free of charge, to any person obtaining a copy of this
software and associated documentation files (the “Software”), to deal in the
Software without restriction, including without limitation the rights to use, copy,
modify, merge, publish, distribute, sublicense, and/or sell copies of the Software,
and to permit persons to whom the Software is furnished to do so, subject to the
following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED “AS IS”, WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A
PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF
CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE
OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
*/

#include "pch.h"

#include <string>

#include "dark.h"
#include "memwrite.h"
#include "Mod_Strafe.h"
#include "Mod_Landing.h"
#include "Mod_Guns.h"
#include "Mod_Models.h"
#include "Mod_Effects.h"
#include "Mod_Enemies.h"
#include "Mod_Route.h"
#include "Mod_Saves.h"
#include "modifications.h"
#include "Mod_Wide.h"

HINSTANCE phinstDLL;

//______________________
static void Initialize() {
    // The game has not run yet, so if one change does not fit its version, none is left behind.
    Patch_Begin();
    Modifications_Joystick();
    Modifications_Mouse();
    Modifications_KeyBoard();
    Modifications_Display();
    Modifications_Wide();
    Modifications_General();
    Modifications_Strafe();
    Modifications_Landing();
    Modifications_Guns();
    Modifications_Models();
    Modifications_Effects();
    Modifications_Enemies();
    Modifications_Route();
    Modifications_Saves();
    Modifications_Side_Missions();
    Modifications_Movies();
    if (!Patch_End()) {
        std::wstring text = L"This DARK.EXE is not a version the enhancement patch knows, so the game was not started. Nothing was changed.\n\n"
            L"The patch is for the English Windows version of Privateer 2, with the DARK.EXE it was installed with.\n\nFound: ";
        for (const char* c = Patch_Fault(); *c; c++)
            text += (wchar_t)*c;
        MessageBoxW(nullptr, text.c_str(), L"Privateer 2 Enhancement Patch", MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
        TerminateProcess(GetCurrentProcess(), 1);
    }
    DARK_Setup();

}

//__________________________________________________________________________________
BOOL APIENTRY DllMain(HMODULE hModule, DWORD  ul_reason_for_call, LPVOID lpReserved) {

    phinstDLL = hModule;
    switch (ul_reason_for_call) {
    case DLL_PROCESS_ATTACH:
        Initialize();
        break;
    case DLL_THREAD_ATTACH:
    case DLL_THREAD_DETACH:
    case DLL_PROCESS_DETACH:
        break;
    }
    return TRUE;
}
