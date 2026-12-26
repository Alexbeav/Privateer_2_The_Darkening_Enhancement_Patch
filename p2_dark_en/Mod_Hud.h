#pragma once

// The game draws its flight display (HUD) as one picture of 640x480. Here each part of it is taken out as soon as it is drawn,
// and put back where "hud.ini" wants it. Units are those of the 640x480 picture.

enum HUD_PART {
    HUD_MESSAGE, HUD_RETICLE, HUD_WARNING, HUD_LIGHTS, HUD_SPEED, HUD_HEAT, HUD_COMMS, HUD_MISSILES, HUD_GUNS, HUD_MINES,
    HUD_DAMAGE, HUD_SHIELD, HUD_RADAR, HUD_ARROW, HUD_TARGET_SHIELD, HUD_TARGET, HUD_VOICE, HUD_PARTS
};

enum HUD_LAYOUT { HUD_ORIGINAL, HUD_EDGES, HUD_OWN };

void Modifications_Hud();
// HUD_EDGES has the panels at the sides of a wide screen. HUD_OWN is as "hud.ini" says, which is read again when it changes.
void Hud_Set_Layout(HUD_LAYOUT layout);
// The wide view has "side" units to the left and to the right of the picture. 0, or no picture: the game's own drawing stays.
void Hud_Set_Picture(BYTE* pixels, int side);
// A new update of a flight.
void Hud_New_Update();
// The picture to show, 640 + 2 * side units wide. "side" becomes 0 when nothing is outside the game's picture.
const BYTE* Hud_Get_Picture(const BYTE* pixels, int& side);
