#pragma once

void Modifications_Smooth();

enum LAYER_KIND { LAYER_STARS, LAYER_DUST, LAYER_MARKERS, LAYER_FLARES };

// For drawing one of the game's 2D layers a second time, for the in-between picture. Before_Draw goes before the
// normal drawing. If Replay_Begin returns true, draw again and then call Replay_End.
void Smooth_Before_Draw(LAYER_KIND kind, BYTE* space);
bool Smooth_Replay_Begin(LAYER_KIND kind, BYTE* space);
void Smooth_Replay_End(LAYER_KIND kind, BYTE* space);
void Smooth_Stat_Compose(double ms);
double Smooth_Now_Ms();

bool Smooth_Begin(UINT width, UINT height, BYTE* scene_colour);
void Smooth_End();
void Smooth_Clear_Colour();
void Smooth_Clear_Depth();
// The in-between picture, or nullptr when this is turned off.
BYTE* Smooth_Colour();
// True once for each game update which has an in-between picture to show.
bool Smooth_Take_Frame();
void Smooth_Wait(float Hz);
