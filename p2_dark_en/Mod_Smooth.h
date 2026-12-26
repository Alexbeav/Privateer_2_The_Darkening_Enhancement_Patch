#pragma once
#include <windows.h>
#include "Space3D.h"

void Modifications_Smooth();

enum LAYER_KIND { LAYER_STARS, LAYER_DUST, LAYER_MARKERS, LAYER_FLARES };

// For drawing one of the game's 2D layers a second time, for the in-between picture. Before_Draw goes before the
// normal drawing. If Replay_Begin returns true, draw again and then call Replay_End.
void Smooth_Before_Draw(LAYER_KIND kind, BYTE* space);
bool Smooth_Replay_Begin(LAYER_KIND kind, BYTE* space);
void Smooth_Replay_End(LAYER_KIND kind, BYTE* space);
void Smooth_Stat_Compose(double ms);
double Smooth_Now_Ms();

// With to_screen as many pictures as the screen can show, otherwise two for each update.
bool Smooth_Begin(UINT width, UINT height, BYTE* scene_colour, bool to_screen);
void Smooth_End();
void Smooth_Clear_Colour();
void Smooth_Clear_Depth();
// Each update has several in-between pictures, one of which is chosen at a time. Everything below is about that one.
int Smooth_Count();
void Smooth_Select(int which);
SPACE3D_PICTURE Smooth_Picture();
// How far it is from the update before (0) to this one (1).
float Smooth_Part();
// The in-between picture, or nullptr when this is turned off.
BYTE* Smooth_Colour();
// Once for each game update: how many in-between pictures there are to show, and if the normal one comes after them.
// is_timed: Smooth_Wait is used for all pictures of this update.
int Smooth_Take_Frame(bool& with_normal, bool& is_timed);
// Until it is time for the next picture.
void Smooth_Wait();
