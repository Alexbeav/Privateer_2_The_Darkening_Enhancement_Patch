#pragma once
// The new navigation map: a full screen 3D map with search, drawn with Direct2D.
// Has no ties to the game, so it can be tested on its own. Mod_NavMap.cpp connects it.

#include <windows.h>
#include <d3d11.h>
#include <map>
#include <string>
#include <vector>

enum class NAVMAP_KIND : BYTE { nav, planet, minor, base, jump };

struct NAVMAP_POINT {
    float x, y, z;
    NAVMAP_KIND kind;
    std::wstring name;          // empty for a plain nav point
    int picture;                // index in NAVMAP_DATA::pictures, or -1
};

struct NAVMAP_PICTURE {         // surface of a planet, 0xFFRRGGBB
    int width, height;
    std::vector<DWORD> pixels;
};

struct NAVMAP_DATA {
    std::vector<NAVMAP_POINT> points;
    const BYTE* route;          // [from * number of points + to] = next point on the way
    const BYTE* links = nullptr; // the same without system jumps, for the lines between points. Null: use route
    int here;
    int destination;
    std::vector<NAVMAP_PICTURE> pictures;
    std::map<std::string, std::string> settings;    // colours and switches from the mod
    unsigned layers;            // which buttons are on. 0xFFFFFFFF = as the mod says
    bool chart;                 // start with the flat chart
};

enum class NAVMAP_EVENT : BYTE { left_down, left_up, right_down, right_up, wheel, key };

// Text typed in the search box which matches nothing. Returns true if it was a cheat code.
typedef bool (*NavMap_Code)(const char* text);

bool NavMap_Open(NAVMAP_DATA&& data, NavMap_Code code);
void NavMap_Close();
// Lets go of the surface it draws on.
void NavMap_Release_Target();
// key: value = virtual key. wheel: value = wheel movement.
void NavMap_Event(NAVMAP_EVENT type, int value, int x, int y);
void NavMap_Mouse(int x, int y);
// Draws on a B8G8R8A8 render target. Returns false on failure.
bool NavMap_Draw(ID3D11Texture2D* target, double seconds);
bool NavMap_Is_Finished();
int NavMap_Destination();
unsigned NavMap_Layers();
bool NavMap_Is_Chart();
