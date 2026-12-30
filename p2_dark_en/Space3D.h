#pragma once
// Draws the 3D part of the space view with the graphics card, in full colour.
// Knows BRender's structures but no game addresses, so it can be tested on its own.

#include <windows.h>
#include <d3d11_1.h>
#include <string>
#include <vector>

// Pointers to BRender's own values at the moment a model is drawn.
struct SPACE3D_VIEW {
    const float* model_to_view;     // 4 rows of 3
    const float* model_to_screen;   // 4 x 4
    const BYTE* lights[2];          // active lights, 0x54 bytes each
    int light_count[2];
    const BYTE* default_material;
};

// The 8-bit picture with everything the game itself has drawn, and the 640x480 cockpit picture.
struct SPACE3D_LAYERS {
    const BYTE* scene;
    UINT width;
    UINT height;
    const BYTE* hud;
    float hud_left;
    float hud_width;
    UINT hud_units = 640;   // how many pixels "hud" is wide
    // Goes under "hud": red, green and blue to add, and in the highest byte how much of the view stays. May be nullptr.
    const DWORD* glass = nullptr;
    float glass_left = 0;
    float glass_width = 0;
    UINT glass_units = 0;
};

// Two pictures can be built side by side: the normal one and the one in between.
// The normal picture of an update, and up to 6 between the update before and that one.
enum SPACE3D_PICTURE { SPACE3D_NORMAL, SPACE3D_BETWEEN, SPACE3D_PICTURES = 7 };

void Space3D_Scene_Begin(SPACE3D_PICTURE picture, bool is_main, const BYTE* scene, UINT width, UINT height);
void Space3D_Scene_End(const BYTE* scene);
// is_part: belongs to the model before it, and shares its shadow.
void Space3D_Add_Model(const BYTE* model, const BYTE* material, const SPACE3D_VIEW& view, bool is_part = false);
// light: how strongly it lights what is near it, 0 for not at all.
// A flat picture facing the camera. One unit is one of its pixels, with "left" and "top" from the point where it is.
void Space3D_Add_Sprite(int number, const BYTE* pixels, UINT width, UINT height, float left, float top, const float to_screen[16], float light = 0.0f);

// The flame of one engine. "place" is the middle of its opening in the model's axes, "eye" the camera in them.
struct SPACE3D_FLAME {
    const float* model_to_screen;
    float eye[3];
    float place[3];
    float size[2];
    float thrust;                   // 0 to 1
    float burner;                   // 0 to 1
    float seed;                     // 0 to 1, differs per engine
    float tint[3];
    bool is_main;                   // a small one is left out when far away, and lights nothing
};
// The last two only for smoke: distance from a fixed point on its way, and age from 0 to 1.
struct SPACE3D_TRAIL_POINT { float place[3]; float width; float strength; float along; float age; };
// A laser bolt in the axes of its model, z backwards along its flight.
struct SPACE3D_BOLT {
    float radius;                   // of the hot core
    float half;                     // half its length
    float gap;                      // half the distance between the two of a twin bolt, 0 for a single one
    float style;                    // 0 bolt, 1 crackling, 2 plasma
    float tint[3];
};
enum SPACE3D_FLASH_STYLE { SPACE3D_FLASH_HULL, SPACE3D_FLASH_SHIELD, SPACE3D_FLASH_MUZZLE, SPACE3D_FLASH_WARHEAD };
struct SPACE3D_FLASH {
    float place[3];
    float out[3];                   // away from what was hit, any length
    float radius;
    float age;                      // 0 to 1
    SPACE3D_FLASH_STYLE style;
    float tint[3];
    float seed;                     // 0 to 1
};
// An explosion. Everything in the axes of the world.
struct SPACE3D_BLAST {
    float place[3];
    float radius;                   // of what blew up
    float age;                      // in seconds
    float seed;                     // 0 to 1
    bool is_missile;
    float sun[3];                   // towards the sun, length 1
};
// Add the farthest first.
// A ship jumping away. "along" is where it goes, length 1. Needs the modern look for the bending of what is behind.
struct SPACE3D_WARP {
    float place[3];
    float radius;                   // of the ship
    float age;                      // in seconds
    float seed;                     // 0 to 1
    float along[3];
};
#define SPACE3D_WARP_LIFE 0.8f
void Space3D_Add_Warp(const float to_screen[16], const float eye[3], const SPACE3D_WARP& warp);
// The surface inside a jump gate, flat in the model's x and y.
void Space3D_Add_Gate(const SPACE3D_VIEW& view, float radius, float time);
// The player has just jumped: 1, down to 0 when that is over.
void Space3D_Set_Arrival(float amount);
void Space3D_Add_Blast(const float to_screen[16], const float eye[3], const SPACE3D_BLAST& blast);
struct SPACE3D_SPECK { float place[3]; float strength; float tint[3]; };
// Dust: a short streak for each speck, all in the same direction (length 1). "length" is that of the streaks.
void Space3D_Add_Dust(const float to_screen[16], const float eye[3], const SPACE3D_SPECK* specks, int count, const float direction[3], float length);
bool Space3D_Is_Main();             // between the start and end of the main scene
void Space3D_Add_Bolt(const float model_to_screen[16], const float eye[3], const SPACE3D_BOLT& bolt, float seed, bool gives_light);
void Space3D_Add_Flash(const float model_to_screen[16], const float eye[3], const SPACE3D_FLASH& flash);
void Space3D_Add_Smoke(const float to_screen[16], const float eye[3], const SPACE3D_TRAIL_POINT* points, int count, float seed);
void Space3D_Eye(const float* model_to_view, float eye[3]);
void Space3D_Add_Flame(const SPACE3D_FLAME& flame);
void Space3D_Add_Trail(const float model_to_screen[16], const float eye[3], const SPACE3D_TRAIL_POINT* points, int count, const float tint[3]);
void Space3D_Copy_Picture(SPACE3D_PICTURE from, SPACE3D_PICTURE to);
void Space3D_Clear();
// Shadows, softer dark sides, darker corners and glow.
void Space3D_Set_Modern(bool on);

// Full-colour pictures from a mod for one of the game's textures, which is known by its pixels.
struct SPACE3D_SURFACE {
    const BYTE* pixels;
    int row;
    UINT width;
    UINT height;
    std::wstring files[4];          // colour, normal, surface, glow. Empty for one the mod does not have.
};
// Also makes cockpit glass mirror its surroundings. Both need the modern look.
void Space3D_Set_Surfaces(const std::vector<SPACE3D_SURFACE>& surfaces);

// The planets of the distant scene, by number. Colour, normal, surface and glow of each, longitude x latitude.
struct SPACE3D_PLANET_FILES { std::wstring path[4]; };
void Space3D_Set_Planets(const std::vector<SPACE3D_PLANET_FILES>& files);
struct SPACE3D_PLANET {
    int number;
    float light[3];                 // towards the sun, in the planet's axes
    float cloud_turn;               // in radians, on top of the planet's own turn
    float air[3];
    float air_strength;
    float air_height;
    float cloud_colour[3];
    float glow_by_day;              // 0 for city lights, 1 for lava
};
// False if the model should be drawn instead, also while the pictures are being read.
bool Space3D_Add_Planet(const SPACE3D_VIEW& view, const SPACE3D_PLANET& planet);

// The sky behind everything: stars, the Milky Way and clouds. Made again when "key" changes. Key 0 is no sky.
#define SPACE3D_CLOUDS 3
struct SPACE3D_CLOUD {
    float direction[3];
    float edge;                     // cosine of how far it reaches around its direction
    float inside;                   // 0 to 1, how much of it is all around
    float strength;
    float seed;
    float colour[2][3];
};
struct SPACE3D_SKY { UINT key; int count; SPACE3D_CLOUD clouds[SPACE3D_CLOUDS]; };
void Space3D_Set_Sky(const SPACE3D_SKY& sky);
// The camera's axes in the world, right, up and back, 9 numbers. Null: the picture shows no new sky.
void Space3D_Set_Sky_View(SPACE3D_PICTURE picture, const float* axes, float focal);
// Where the sun is in the world, null for none, and how strong its glare is. Needs the new sky. The game still draws
// its own sun in the 8-bit picture, which is then only used to see whether something covers it.
void Space3D_Set_Sun(SPACE3D_PICTURE picture, const float* direction, float glare);

bool Space3D_Has_Picture(SPACE3D_PICTURE picture);
// The last picture was drawn here, so the game's own drawing of the same things is not needed.
bool Space3D_Is_Working();
// Nothing can be drawn until the next flight: the graphics card refused, or memory ran out.
bool Space3D_Has_Failed();
// Memory ran out somewhere. New 3D stops for this flight, which frees much of it.
void Space3D_Low_Memory();
void Space3D_End_Flight();
// Frees the pictures at once, if it has failed.
void Space3D_Tidy();
struct SPACE3D_MEMORY { size_t vertices, layers, images, image_count, seen_count; UINT64 surfaces, surface_budget; };
SPACE3D_MEMORY Space3D_Get_Memory();
// Returns false if nothing was drawn and the caller should show the original picture.
bool Space3D_Render(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11RenderTargetView* target,
    ID3D11ShaderResourceView* palette, SPACE3D_PICTURE picture, const SPACE3D_LAYERS& layers);
void Space3D_Destroy();
const char* Space3D_Stats();
