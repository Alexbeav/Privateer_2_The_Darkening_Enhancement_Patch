#pragma once
// Draws the flight display with sharp lines and text over the finished picture. Has no ties to the game, so it can be tested
// on its own. Units are those of the game's 640x480 picture.

#include <functional>
#include <map>
#include <string>
#include <vector>
#include "Mod_Hud.h"

struct ID3D11Texture2D;

struct HUD_BLIP {
    float x, y;
    float height;                       // above the plane of the radar
    BYTE colour;                        // in the game's palette
    bool is_target;
};

// Sides of a shield in the order of the game's records: front, then around.
struct HUD_SHIELD_STATE {
    float shield[4];                    // 0 to 1
    float armour[4];
};

// Guns or missiles of one kind.
struct HUD_WEAPON {
    std::string name;
    int count;
    bool is_armed;                      // goes off with the trigger
    bool is_selected;                   // the keys switch this one
};

struct HUD_FRAME {
    int number = 0;                     // changes with each update of the game
    std::vector<HUD_ITEM> items;
    struct { float x, y; bool is_hidden; } places[HUD_PARTS]{};
    std::vector<HUD_BLIP> blips;
    HUD_SHIELD_STATE own{}, target{};
    float burner = 0, heat = 0, jump = 0;
    int jump_state = 0;                 // 0 getting ready, 1 ready, 2 not with enemies near
    bool has_one_weapons_panel = false; // in place of the game's two
    std::vector<HUD_WEAPON> guns, missiles;
    bool has_nav_panel = false;
    std::string place, destination;     // no destination: nothing is set
    int jumps = 0;                      // left, -1 when there is no way
    int range = 0;                      // of the radar, 0 to 3
    bool is_round_radar = false;
    int ship = 0;                        // cockpit only in the forward flight view
    bool is_on_target = false;          // the guns would hit
};

// One of the game's pictures, colour 0 is see-through.
struct HUD_PIXELS {
    int left, top, width, height;       // where it goes from the place it is drawn at
    std::vector<BYTE> pixels;
};

typedef std::function<bool(int number, HUD_PIXELS& picture)> HUD_GET_PICTURE;

// "style" is classic or minimal, the rest are colours.
void HudDraw_Begin(const std::map<std::string, std::string>& settings, HUD_GET_PICTURE get_picture);
// "left" and "unit" are where the game's picture starts and how large its pixels are. "palette" is 256 times red, green, blue.
bool HudDraw_Show(ID3D11Texture2D* target, const HUD_FRAME& frame, float left, float unit, const BYTE* palette);
bool HudDraw_Cockpits(const std::map<std::string, std::wstring>& pictures, const std::map<std::string, std::string>& settings);
void HudDraw_Release();
// Lets go of the picture last drawn to.
void HudDraw_Release_Target();
