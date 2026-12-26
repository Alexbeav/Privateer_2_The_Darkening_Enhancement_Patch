#pragma once
#include <windows.h>

void Modifications_Sky();
bool Sky_Is_On();
// The sun, its glare and the rings in the lens are drawn by the renderer.
bool Sky_Has_Sun();
struct SPACE3D_VIEW;
bool Sky_Draw_Planet(const BYTE* actor, const SPACE3D_VIEW& view);
// Around the game's own drawing of the stars. Leaves only the sun to it, and tells the renderer where the camera looks.
void Sky_Before_Stars(BYTE* space, bool in_between);
void Sky_After_Stars(BYTE* space);
bool Sky_Needs_Game_Stars(const BYTE* space);
