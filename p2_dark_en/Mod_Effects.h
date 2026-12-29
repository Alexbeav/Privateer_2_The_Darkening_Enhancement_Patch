#pragma once
#include <windows.h>

enum AIM_ASSIST { AIM_OFF, AIM_SMALL, AIM_MEDIUM, AIM_LARGE, AIM_LEVELS };

// Explosions in the wide view, damage shown on ships, and help with aiming.
void Modifications_Effects();
void Effects_Set_Weapon_Pack(bool on);
// Once per game update, after everything has moved and before anything is drawn.
void Effects_Update(BYTE* space);

// When a flight starts, after the game has thrown away what it had loaded.
void Effects_New_Flight();

// For the new 3D graphics. True if the object was a shot, which is then drawn.
bool Effects_Draw_Shot(const BYTE* actor);
// The square in the middle of a jump gate, drawn as light instead.
struct SPACE3D_VIEW;
bool Effects_Draw_Gate(const BYTE* model, const SPACE3D_VIEW& view, bool in_between);
// The dust is drawn by the renderer.
bool Effects_Has_Dust();
// Before the end of each 3D scene.
void Effects_Scene_End(bool in_between = false);

// Around the game's own drawing of the target markers. "width" is that of the picture they are drawn on.
void Effects_Before_Markers(BYTE* space, int width);
void Effects_After_Markers(const BYTE* space, int width, void(__cdecl* draw_line)(LONG x1, LONG y1, LONG x2, LONG y2, LONG colour));
