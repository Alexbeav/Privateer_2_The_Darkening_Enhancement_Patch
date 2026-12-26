#pragma once

void Modifications_Wide();

bool Wide_Is_Active();
void Wide_End();
void __cdecl Wide_Options_Closed(BYTE* space);
void Wide_Clear_All();
void Wide_3D_Scene_Begin(bool is_main, bool in_between);
void Wide_3D_Scene_End(bool in_between);
void Wide_3D_Copy_To_In_Between();
bool Wide_3D_Is_On();
bool Wide_3D_Is_Working();
// BRender's matrices and lights for the model it is drawing.
struct SPACE3D_VIEW;
// The graphics card draws the ships, planets and stations, and the game does not have to.
bool Wide_3D_Is_Enough();
void Wide_3D_Get_View(SPACE3D_VIEW& view);
// Draws the finished picture with the graphics card. Returns false if Wide_Compose should be used.
bool Wide_3D_Show(const BYTE* hud, bool in_between);
void Wide_Compose(const BYTE* hud, BYTE* to_buff, LONG to_pitch, bool in_between = false);
