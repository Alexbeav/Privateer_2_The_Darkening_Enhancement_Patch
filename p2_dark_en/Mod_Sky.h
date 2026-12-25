#pragma once
#include <windows.h>

void Modifications_Sky();
bool Sky_Is_On();
// Around the game's own drawing of the stars. Leaves only the sun to it, and tells the renderer where the camera looks.
void Sky_Before_Stars(BYTE* space, bool in_between);
void Sky_After_Stars(BYTE* space);
