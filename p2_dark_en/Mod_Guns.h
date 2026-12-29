#pragma once
#include <windows.h>

void Modifications_Guns();
void Guns_Set_Visible_Pack(bool on);
// Draws the guns a ship has, right after its own model. BRender's matrices must still be the ship's.
void Guns_Draw(const BYTE* space, int ship);
