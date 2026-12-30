#pragma once
#include <array>
#include <map>
#include <memory>
#include <string>
#include <vector>

// The game draws its flight display (HUD) as one picture of 640x480. Here each part of it is taken out as soon as it is drawn,
// and put back where "hud.ini" wants it. Units are those of the 640x480 picture.

struct ID3D11Texture2D;

enum HUD_PART {
    HUD_MESSAGE, HUD_RETICLE, HUD_WARNING, HUD_LIGHTS, HUD_SPEED, HUD_HEAT, HUD_COMMS, HUD_MISSILES, HUD_GUNS, HUD_MINES,
    HUD_DAMAGE, HUD_SHIELD, HUD_RADAR, HUD_ARROW, HUD_TARGET_SHIELD, HUD_TARGET, HUD_VOICE, HUD_PARTS
};

// One of the game's pictures, colour 0 is see-through.
struct HUD_PIXELS {
    int left, top, width, height;       // where it goes from the place it is drawn at
    std::vector<BYTE> pixels;
};

// One thing the game draws in its flight display. A photo is a picture from a file of its own, such as the face of a pilot.
enum HUD_ITEM_KIND { HUD_TEXT, HUD_PICTURE, HUD_LINE, HUD_PHOTO };
struct HUD_ITEM {
    HUD_ITEM_KIND kind;
    HUD_PART part;
    int x, y;                           // of a text its left end, after centring
    int number;                         // of the picture, or 1 for the large letters
    int width;                          // of a text, or where a line ends
    int height;                         // where a line ends, or 0 left 1 centre 2 right for a text
    BYTE colour;                        // of a text or line, in the game's palette
    std::string text;
    std::shared_ptr<const HUD_PIXELS> photo;
};

enum HUD_LAYOUT { HUD_ORIGINAL, HUD_EDGES, HUD_OWN };

void Modifications_Hud();
// HUD_EDGES has the panels at the sides of a wide screen. HUD_OWN is as "hud.ini" says, which is read again when it changes.
void Hud_Set_Layout(HUD_LAYOUT layout);
// Guns and missiles share one panel in the displays of mods, at the place of the missiles.
void Hud_Set_Weapons_Panel(bool is_one);
// Where the ship is, its destination and the jumps left, in the displays of mods.
void Hud_Set_Nav_Panel(bool is_on);
// The wide view has "side" units to the left and to the right of the picture. 0, or no picture: the game's own drawing stays.
void Hud_Set_Picture(BYTE* pixels, int side);
// A new update of a flight.
void Hud_New_Update();
// The settings of a mod which draws the display with sharp lines, or nullptr. Works with the new 3D graphics only.
void Hud_Set_Mod(const std::map<std::string, std::string>* settings, const std::map<std::string, std::string>* cockpit = nullptr,
    const std::map<std::string, std::wstring>& pictures = {});
// Draws it over a finished picture. The game's picture starts at "left" and has pixels of size "unit".
void Hud_Draw_Sharp(ID3D11Texture2D* target, float left, float unit);
// The picture to show, 640 + 2 * side units wide. "side" becomes 0 when nothing is outside the game's picture.
const BYTE* Hud_Get_Picture(const BYTE* pixels, int& side);

// The parts of the game's own display which show what is behind them, 640 + 2 * side pixels wide and 480 high.
struct HUD_GLASS {
    const WORD* pixels;                 // which mix, 0 is nothing
    int side;
    std::vector<std::array<BYTE, 256>> mixes;   // the colour to show for each colour behind
};
// To go under the picture, or nullptr when there is none. Call it once for each picture shown.
const HUD_GLASS* Hud_Get_Glass();
// The same for a view in full colour: red, green and blue to add, and in the highest byte how much of the view stays.
void Hud_Glass_Colours(const HUD_GLASS& glass, const BYTE* palette, std::vector<DWORD>& colours);
