// Draws the 3D part of the space view with the graphics card, in full colour.
//
// The game's own renderer still runs. Its 8-bit picture is only used for what is drawn before, between and after the
// ships: stars, dust, target markers, lens flares. Comparing the picture before and after each step finds those
// pixels. The ships, planets and stations in it are left out and drawn again here from the same models, materials,
// lights and camera.

#include "Space3D.h"

#include <dxgi1_4.h>
#include "SurfaceMaps.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <future>
#include <memory>
#include <unordered_map>
#include <vector>

#include "shaders\compiled_h\VS_Space3D.h"
#include "shaders\compiled_h\PS_Space3D.h"
#include "shaders\compiled_h\VS_Space3D_Layer.h"
#include "shaders\compiled_h\PS_Space3D_Layer.h"
#include "shaders\compiled_h\PS_Space3D_Glass.h"
#include "shaders\compiled_h\VS_Space3D_Shadow.h"
#include "shaders\compiled_h\PS_Space3D_Modern.h"
#include "shaders\compiled_h\PS_Space3D_Surface.h"
#include "shaders\compiled_h\VS_Space3D_Flame.h"
#include "shaders\compiled_h\PS_Space3D_Flame.h"
#include "shaders\compiled_h\VS_Space3D_Trail.h"
#include "shaders\compiled_h\PS_Space3D_Trail.h"
#include "shaders\compiled_h\PS_Space3D_Planet.h"
#include "shaders\compiled_h\PS_Space3D_Bolt.h"
#include "shaders\compiled_h\PS_Space3D_Flash.h"
#include "shaders\compiled_h\PS_Space3D_Smoke.h"
#include "shaders\compiled_h\VS_Space3D_Blast.h"
#include "shaders\compiled_h\PS_Space3D_Explosion.h"
#include "shaders\compiled_h\PS_Space3D_Warp.h"
#include "shaders\compiled_h\PS_Space3D_Debris_Smoke.h"
#include "Blast.h"
#include "shaders\compiled_h\PS_Space3D_Sky_Bake.h"
#include "shaders\compiled_h\PS_Space3D_Sky.h"
#include "shaders\compiled_h\VS_Space3D_Star.h"
#include "shaders\compiled_h\PS_Space3D_Star.h"
#include "shaders\compiled_h\PS_Space3D_Sun.h"
#include "shaders\compiled_h\PS_Space3D_Glare.h"
#include "shaders\compiled_h\PS_Space3D_Occlusion.h"
#include "shaders\compiled_h\PS_Space3D_Darken.h"
#include "shaders\compiled_h\PS_Space3D_Shrink.h"
#include "shaders\compiled_h\PS_Space3D_Grow.h"
#include "shaders\compiled_h\PS_Space3D_Finish.h"

// br_model
#define MODEL_VERTICES 0x4C
#define MODEL_VERTEX_COUNT 0x44
#define MODEL_GROUP_COUNT 0x50
#define MODEL_GROUPS 0x54
// br_face_group, 12 bytes: material, faces, face count
#define GROUP_SIZE 12
#define FACE_SIZE 0x24
#define VERTEX_SIZE 0x28
#define VERTEX_UV 0x0C
#define VERTEX_NORMAL 0x1C
// br_material
#define MATERIAL_SURFACE 0x0C
#define MATERIAL_FLAGS 0x1C
#define MATERIAL_MAP_TRANSFORM 0x20
#define MATERIAL_INDEX_BASE 0x38
#define MATERIAL_INDEX_RANGE 0x39
#define MATERIAL_COLOUR_MAP 0x3C
#define MATERIAL_SHADE_TABLE 0x44
#define MATERIAL_LIT 0x1
#define MATERIAL_TWO_SIDED 0x1000
#define MATERIAL_ALWAYS_VISIBLE 0x800
// br_pixelmap
#define MAP_PIXELS 0x04
#define MAP_ROW_BYTES 0x10
#define MAP_TYPE 0x12
#define MAP_BASE_X 0x14
#define MAP_BASE_Y 0x16
#define MAP_WIDTH 0x18
#define MAP_HEIGHT 0x1A
#define MAP_TYPE_INDEX_8 3
// br_active_light, and the br_light it points to at +0x50
#define LIGHT_SIZE 0x54
#define LIGHT_TYPE 0x4C
#define LIGHT_SOURCE 0x50

#define MAX_LIGHTS 8
#define MAX_VERTICES 2000000        // of one picture, 64 MB
#define MAX_ALL_VERTICES 5000000    // of all pictures together, 160 MB
#define KEPT_FRAMES 1200            // how long a texture is kept without being drawn
#define PLANET_RADIUS 5.0f
#define MAX_PLANET_MAPS 3           // about 45 MB each
#define SAMPLES 4
#define GLASS_LAYER 4
// The shadow map holds one ship in its first quarter and 12 smaller ones in the rest.
#define SHADOW_SIZE 4096
#define SHADOW_SHIPS 13
#define GLOW_SIZES 5
#define MAX_POINT_LIGHTS 8
#define SKY_SIZE 1280       // each side of the cube
#define STAR_COUNT 9000

namespace {

struct Vertex {
    float position[3];
    float uv[2];
    float normal[3];
};

struct Light {
    float position[3];
    float type;
    float direction[3];
    float intensity;
    float attenuation[3];
    float pad;
    float cos_outer;
    float cos_inner;
    float pad2[2];
};

// Same layout as the Draw buffer in Space3D.hlsli
struct Constants {
    float to_screen[16];
    float to_view[4][4];
    float surface[4];
    float texture_size[2];
    float shade_base;
    float shade_range;
    float map_u[4];
    float map_v[4];
    UINT has_texture;
    UINT has_shade;
    UINT is_lit;
    UINT light_count;
    Light lights[MAX_LIGHTS];
    float shadow_u[4];
    float shadow_v[4];
    float shadow_z[4];
    float shadow_area[4];
    float shadow_texel;
    UINT has_shadow;
    UINT main_light;
    UINT is_main;
};

struct Point_Light {
    float position[3];
    float reach;
    float colour[3];
    float pad;
};

struct Scene_Constants {
    Point_Light points[MAX_POINT_LIGHTS];
    UINT point_count;
    UINT has_mirrors;
    UINT pad[2];
};

// Same layout as Space3D_Screen.hlsli
struct Screen_Constants {
    float size[2];
    float source_texel[2];
    float scale[2];
    float depth_a;
    float depth_b;
    float amount;
    UINT is_first;
    float pad[2];
};

#define MAX_BENDS 4

// What a jump does to the picture behind it: place on the screen and sizes from 0 to 1, of the width and height.
struct Bend { float x, y, front, strength; };

struct Bend_Constants {
    float bends[MAX_BENDS][4];
    UINT count;
    float arrival;
    float pad[2];
};

// How the camera turns view into screen: x * scale[0], y * scale[1], z * depth_a + depth_b.
struct Lens {
    float scale[2];
    float depth_a;
    float depth_b;
};

// One model the game drew, for its shadows.
struct Ship {
    float centre[3];
    float radius;
    float to_light[3];
    UINT first_draw;
    UINT last_draw;
};

struct Layer_Constants {
    float left_top[2];
    float scale[2];
    float layer_size[2];
    UINT is_bottom;
    UINT keeps_glow;
};

// Same layout as the Flame buffer in PS_Space3D_Flame.hlsl
struct Flame {
    float to_screen[16];
    float eye[3];
    float time;
    float size[2];
    float thrust;
    float burner;
    float box_low[3];
    float seed;
    float box_high[3];
    float pad0;
    float tint[3];
    float pad1;
};

// Same layout as in PS_Space3D_Planet.hlsl. The first part is that of Flame.
struct Planet {
    float to_screen[16];
    float eye[3];
    float time;
    float size[2];
    float cloud_turn;
    float glow_by_day;
    float box_low[3];
    float seed;
    float box_high[3];
    float air_height;
    float air[3];
    float air_strength;
    float light[3];
    float pad;
    float cloud_colour[3];
    float pad2;
};

struct Planet_Draw {
    Planet constants;
    int maps;
};

// Same layout as Space3D_Sky.hlsli
struct Sky_Constants {
    float right[4];
    float up[4];
    float back[4];
    float focal[2];
    float size[2];
    UINT face;
    UINT cloud_count;
    float pad[2];
    float cloud_place[SPACE3D_CLOUDS][4];
    float cloud_info[SPACE3D_CLOUDS][4];
    float cloud_colour[SPACE3D_CLOUDS * 2][4];
    float sun[4];
    float sun_screen[4];
};

struct Sky_View {
    bool is_set = false;
    float axes[9];
    float focal;
    bool has_sun = false;
    float sun[3];
    float glare;
};

struct Trail {
    float to_screen[16];
    UINT first;
    UINT count;
    bool is_smoke;
};

struct Image {
    std::vector<BYTE> pixels;
    UINT width = 0;
    UINT height = 0;
    UINT last_used = 0;
    ID3D11ShaderResourceView* view = nullptr;
};

// The pictures a mod gives one texture.
struct Surface {
    std::shared_ptr<SURFACE_FILES> files;
    ID3D11ShaderResourceView* view[SURFACE_MAPS]{};
    int next = 0;                   // the next one to give to the graphics card
    bool is_asked = false;          // being read, or done
    UINT last_used = 0;             // when something with this texture was drawn, 0: never
    UINT64 bytes = 0;               // on the graphics card
};

// The pictures of one planet, only in memory while it is seen.
struct Planet_Maps {
    std::wstring path[SURFACE_MAPS];
    std::shared_ptr<SURFACE_FILES> files;       // null until they are wanted
    ID3D11ShaderResourceView* view[SURFACE_MAPS]{};
    int next = 0;
    UINT last_used = 0;
};

struct Draw {
    Constants constants;
    UINT first;
    UINT count;
    uint64_t texture;
    uint64_t shade;
    bool two_sided;
    bool mirrored;
    bool is_main;
    bool is_sprite;
};

// The last one found, for pictures with nothing but explosions.
Lens last_lens{};

struct Picture {
    std::vector<Vertex> vertices;
    std::vector<Draw> draws;
    std::vector<Ship> ships;
    std::vector<Planet_Draw> planets;   // in the distant scene
    std::vector<Flame> flames;
    std::vector<Flame> bolts;           // these two give the numbers in Flame another meaning, see Space3D_Weapon.hlsli
    std::vector<Flame> flashes;
    std::vector<Flame> blasts;
    std::vector<Flame> warps;           // and gates, with "burner" 1
    std::vector<Bend> bends;
    float arrival = 0.0f;
    std::vector<Trail> blast_smoke;
    std::vector<Trail> splinters;
    int bolt_lights = 0;
    std::vector<Trail> trails;
    std::vector<Point_Light> points;    // position still on the screen: x, y, w
    Lens lens{};
    bool has_lens = false;          // found in this picture
    // The 8-bit picture before and after the distant scene, and before and after the main one.
    std::vector<BYTE> step[4];
    bool has_distant = false;
    bool has_main = false;
    UINT width = 0;
    UINT height = 0;
    UINT little_used = 0;           // how many times most of the room for vertices was not needed
    bool is_short = false;          // something did not fit

    void Clear() {
        little_used = vertices.size() * 4 < vertices.capacity() ? little_used + 1 : 0;
        if (little_used > 300 && vertices.capacity() > 100000) {
            std::vector<Vertex>().swap(vertices);
            little_used = 0;
        }
        is_short = false;
        vertices.clear();
        draws.clear();
        ships.clear();
        points.clear();
        flames.clear();
        planets.clear();
        bolts.clear();
        flashes.clear();
        blasts.clear();
        warps.clear();
        bends.clear();
        arrival = 0.0f;
        blast_smoke.clear();
        splinters.clear();
        bolt_lights = 0;
        trails.clear();
        has_lens = false;
        lens = last_lens;
        has_distant = has_main = false;
    }
};

struct Seen_Map {
    uint64_t key;
    UINT frame;
};

Picture pictures[SPACE3D_PICTURES];
Sky_View sky_views[SPACE3D_PICTURES];
SPACE3D_SKY sky{};
std::vector<Planet_Maps> planet_maps;

//_________________________________________________
void Let_Go(Planet_Maps& maps) {
    for (auto& view : maps.view) {
        if (view)
            view->Release();
        view = nullptr;
    }
    maps.files = nullptr;
    maps.next = 0;
}

Picture* current = nullptr;
bool current_is_main = false;

std::unordered_map<uint64_t, Image> images;
std::unordered_map<const BYTE*, Seen_Map> seen_maps;
UINT frame_number = 1;
bool modern = false;
bool has_surfaces = false;
std::unordered_map<uint64_t, Surface> surfaces;     // by the texture they replace
UINT64 surface_bytes = 0;           // of all surfaces on the graphics card
bool has_low_memory = false;

UINT stat_pictures = 0;
UINT stat_skipped = 0;
double stat_ms = 0.0;

template <typename T> T Read(const BYTE* from, int offset) {
    T value;
    memcpy(&value, from + offset, sizeof(T));
    return value;
}

template <typename T> void Free(T*& object) {
    if (object)
        object->Release();
    object = nullptr;
}

struct Gpu {
    ID3D11Device* device = nullptr;
    ID3DDeviceContextState* state = nullptr;
    ID3D11VertexShader* vs_model = nullptr;
    ID3D11PixelShader* ps_model = nullptr;
    ID3D11VertexShader* vs_layer = nullptr;
    ID3D11PixelShader* ps_layer = nullptr;
    ID3D11PixelShader* ps_glass = nullptr;
    ID3D11BlendState* glass_blend = nullptr;
    ID3D11InputLayout* input = nullptr;
    ID3D11Buffer* constants = nullptr;
    ID3D11Buffer* layer_constants = nullptr;
    ID3D11Buffer* vertices = nullptr;
    UINT vertex_capacity = 0;
    ID3D11RasterizerState* cull[2]{};
    ID3D11RasterizerState* no_cull = nullptr;
    ID3D11DepthStencilState* depth_on = nullptr;
    ID3D11DepthStencilState* depth_off = nullptr;
    ID3D11Texture2D* colour = nullptr;
    ID3D11RenderTargetView* colour_view = nullptr;
    ID3D11Texture2D* depth = nullptr;
    ID3D11DepthStencilView* depth_view = nullptr;
    D3D11_TEXTURE2D_DESC target{};
    ID3D11Texture2D* layer[5]{};    // the last one is the glass of the flight display, in full colour
    ID3D11ShaderResourceView* layer_view[5]{};
    UINT layer_width[5]{};
    UINT layer_height[5]{};
    bool failed = false;
    UINT64 surface_budget = 0;      // the most the surfaces may take of the graphics card's memory
    bool is_working = false;        // the last picture was drawn

    // For engine flames and trails.
    bool has_engines = false;
    ID3D11VertexShader* vs_flame = nullptr;
    ID3D11PixelShader* ps_flame = nullptr;
    ID3D11VertexShader* vs_trail = nullptr;
    ID3D11PixelShader* ps_trail = nullptr;
    ID3D11PixelShader* ps_bolt = nullptr;
    ID3D11PixelShader* ps_flash = nullptr;
    ID3D11PixelShader* ps_smoke = nullptr;
    // For explosions.
    ID3D11VertexShader* vs_blast = nullptr;
    ID3D11PixelShader* ps_blast = nullptr;
    ID3D11PixelShader* ps_blast_smoke = nullptr;
    ID3D11PixelShader* ps_warp = nullptr;
    ID3D11Buffer* bend_constants = nullptr;
    ID3D11BlendState* blast_blend[2]{};     // the shader itself says how much of what is behind still shows
    ID3D11SamplerState* noise_sampler = nullptr;
    ID3D11ShaderResourceView* noise = nullptr;
    bool has_blasts = false;
    ID3D11Buffer* flame_constants = nullptr;
    ID3D11BlendState* flame_blend[2]{};     // without and with the glow that alpha feeds
    ID3D11BlendState* trail_blend[2]{};
    ID3D11DepthStencilState* depth_read = nullptr;
    ID3D11RasterizerState* no_clip = nullptr;

    // For the sky.
    bool has_planets = false;
    ID3D11PixelShader* ps_planet = nullptr;
    ID3D11Buffer* planet_constants = nullptr;
    ID3D11BlendState* planet_blend = nullptr;
    ID3D11SamplerState* planet_sampler = nullptr;

    bool has_sky = false;
    UINT sky_key = 0;                       // the sky the cube holds
    ID3D11PixelShader* ps_sky_bake = nullptr;
    ID3D11PixelShader* ps_sky = nullptr;
    ID3D11VertexShader* vs_star = nullptr;
    ID3D11PixelShader* ps_star = nullptr;
    ID3D11PixelShader* ps_sun = nullptr;
    ID3D11PixelShader* ps_glare = nullptr;
    ID3D11Buffer* sky_constants = nullptr;
    ID3D11SamplerState* sky_sampler = nullptr;
    ID3D11BlendState* sky_blend = nullptr;
    ID3D11RenderTargetView* sky_side[6]{};
    ID3D11ShaderResourceView* sky_view = nullptr;

    // For the newer lighting.
    bool has_modern = false;
    ID3D11VertexShader* vs_shadow = nullptr;
    ID3D11PixelShader* ps_modern = nullptr;
    ID3D11PixelShader* ps_surface = nullptr;
    ID3D11PixelShader* ps_occlusion = nullptr;
    ID3D11PixelShader* ps_darken = nullptr;
    ID3D11PixelShader* ps_shrink = nullptr;
    ID3D11PixelShader* ps_grow = nullptr;
    ID3D11PixelShader* ps_finish = nullptr;
    ID3D11Buffer* scene_constants = nullptr;
    ID3D11Buffer* screen_constants = nullptr;
    ID3D11SamplerState* samplers[3]{};
    ID3D11BlendState* multiply = nullptr;
    ID3D11BlendState* add = nullptr;
    ID3D11Texture2D* shadow = nullptr;
    ID3D11DepthStencilView* shadow_depth = nullptr;
    ID3D11ShaderResourceView* shadow_view = nullptr;
    ID3D11ShaderResourceView* depth_picture = nullptr;
    ID3D11Texture2D* resolved = nullptr;
    ID3D11ShaderResourceView* resolved_view = nullptr;
    ID3D11Texture2D* closed = nullptr;
    ID3D11RenderTargetView* closed_target = nullptr;
    ID3D11ShaderResourceView* closed_view = nullptr;
    ID3D11Texture2D* glow[GLOW_SIZES]{};
    ID3D11RenderTargetView* glow_target[GLOW_SIZES]{};
    ID3D11ShaderResourceView* glow_view[GLOW_SIZES]{};
} gpu;


// Room for more vertices in the current picture. All vertices are added after this, so adding them cannot fail.
//_____________________________________________________________________________________
bool Has_Room(size_t more) {

    std::vector<Vertex>& vertices = current->vertices;
    const size_t need = vertices.size() + more;
    if (need <= vertices.capacity())
        return true;
    size_t others = 0;
    for (const Picture& picture : pictures)
        if (&picture != current)
            others += picture.vertices.capacity();
    const size_t most = others < MAX_ALL_VERTICES ? min((size_t)MAX_ALL_VERTICES - others, (size_t)MAX_VERTICES) : 0;
    if (need <= most) {
        for (size_t size : { min(most, max(need, vertices.capacity() * 3 / 2)), need })
            try {
                vertices.reserve(size);
                return true;
            }
            catch (const std::bad_alloc&) {
                has_low_memory = true;
            }
    }
    current->is_short = true;
    return false;
}


//_____________________________________________________________________________________
uint64_t Hash_Pixels(const BYTE* pixels, int row_bytes, UINT width, UINT height) {

    uint64_t hash = 0x9E3779B97F4A7C15ull ^ ((uint64_t)width << 32 | height);
    for (UINT y = 0; y < height; y++) {
        const BYTE* row = pixels + (int)y * row_bytes;
        UINT x = 0;
        for (; x + 8 <= width; x += 8)
            hash = (hash ^ Read<uint64_t>(row, (int)x)) * 0x100000001B3ull, hash ^= hash >> 29;
        for (; x < width; x++)
            hash = (hash ^ row[x]) * 0x100000001B3ull;
    }
    return hash | 1;
}


//_____________________________________________________________________________________
// Keeps a copy of a pixelmap, found again by its contents. The game reuses memory and swaps pixels for animations.
uint64_t Get_Image(const BYTE* map) {

    if (!map || map[MAP_TYPE] != MAP_TYPE_INDEX_8)
        return 0;
    const int row_bytes = Read<short>(map, MAP_ROW_BYTES);
    const UINT width = Read<WORD>(map, MAP_WIDTH), height = Read<WORD>(map, MAP_HEIGHT);
    const BYTE* pixels = Read<const BYTE*>(map, MAP_PIXELS);
    if (!pixels || !width || !height || width > 4096 || height > 4096)
        return 0;
    pixels += row_bytes * Read<WORD>(map, MAP_BASE_Y) + Read<WORD>(map, MAP_BASE_X);

    auto seen = seen_maps.find(pixels);
    if (seen != seen_maps.end() && seen->second.frame == frame_number) {
        images[seen->second.key].last_used = frame_number;
        return seen->second.key;
    }

    const uint64_t hash = Hash_Pixels(pixels, row_bytes, width, height);
    Image& image = images[hash];
    image.last_used = frame_number;
    if (image.pixels.empty()) {
        image.width = width;
        image.height = height;
        image.pixels.resize(width * height);
        for (UINT y = 0; y < height; y++)
            memcpy(&image.pixels[y * width], pixels + (int)y * row_bytes, width);
    }
    seen_maps[pixels] = { hash, frame_number };
    return hash;
}


// Textures which were not drawn for a while are let go of. They are found again when they are.
//_____________________________________________________________________________________
void Let_Go_Of_Images(UINT kept) {
    for (auto item = images.begin(); item != images.end();)
        if (frame_number - item->second.last_used > kept) {
            Free(item->second.view);
            item = images.erase(item);
        }
        else
            ++item;
    for (auto item = seen_maps.begin(); item != seen_maps.end();)
        item = frame_number - item->second.frame > kept ? seen_maps.erase(item) : std::next(item);
}


// The strongest light from one direction, the only kind with shadows. MAX_LIGHTS if there is none.
//____________________________________________________________
UINT Main_Light(const Constants& c) {
    UINT best = MAX_LIGHTS;
    for (UINT i = 0; i < c.light_count; i++)
        if (c.lights[i].type == 1.0f && c.lights[i].intensity > 0.0f && (best == MAX_LIGHTS || c.lights[i].intensity > c.lights[best].intensity))
            best = i;
    return best;
}


//____________________________________________________________
int Read_Lights(const SPACE3D_VIEW& view, Light* lights) {

    int count = 0;
    for (int list = 0; list < 2; list++) {
        for (int i = 0; i < view.light_count[list] && count < MAX_LIGHTS; i++) {
            const BYTE* from = view.lights[list] + i * LIGHT_SIZE;
            const BYTE* source = Read<const BYTE*>(from, LIGHT_SOURCE);
            if (!source)
                continue;
            Light& light = lights[count++];
            light.intensity = Read<float>(from, 0);
            memcpy(light.position, from + 4, 12);
            memcpy(light.direction, from + 16, 12);
            light.type = (float)Read<UINT>(from, LIGHT_TYPE);
            memcpy(light.attenuation, source + 0x0C, 12);
            light.cos_outer = Read<float>(from, 0x40);
            light.cos_inner = Read<float>(from, 0x44);
        }
    }
    return count;
}


//_____________________________________________________________________________________________
bool Create_Buffer(UINT size, UINT bind, ID3D11Buffer** out) {
    D3D11_BUFFER_DESC desc{ size, D3D11_USAGE_DYNAMIC, bind, D3D11_CPU_ACCESS_WRITE, 0, 0 };
    return SUCCEEDED(gpu.device->CreateBuffer(&desc, nullptr, out));
}


//___________________________________________________________________________
bool Fill_Buffer(ID3D11DeviceContext* context, ID3D11Buffer* buffer, const void* data, size_t size) {
    D3D11_MAPPED_SUBRESOURCE mapped;
    if (FAILED(context->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
        return false;
    memcpy(mapped.pData, data, size);
    context->Unmap(buffer, 0);
    return true;
}


//____________________________________
bool Create_Glass_Blend(ID3D11Device* device) {

    D3D11_BLEND_DESC blend{};
    D3D11_RENDER_TARGET_BLEND_DESC& to = blend.RenderTarget[0];
    to.BlendEnable = TRUE;
    to.BlendOp = to.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    to.SrcBlend = D3D11_BLEND_ONE;
    to.DestBlend = D3D11_BLEND_SRC_ALPHA;
    to.SrcBlendAlpha = D3D11_BLEND_ZERO;
    to.DestBlendAlpha = D3D11_BLEND_ONE;
    to.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    return SUCCEEDED(device->CreateBlendState(&blend, &gpu.glass_blend));
}


//_____________________________________________
bool Create_Modern_Objects(ID3D11Device* device) {

    if (FAILED(device->CreateVertexShader(pVS_Space3D_Shadow_mem, sizeof(pVS_Space3D_Shadow_mem), nullptr, &gpu.vs_shadow)) ||
        FAILED(device->CreatePixelShader(pPS_Space3D_Modern_mem, sizeof(pPS_Space3D_Modern_mem), nullptr, &gpu.ps_modern)) ||
        FAILED(device->CreatePixelShader(pPS_Space3D_Surface_mem, sizeof(pPS_Space3D_Surface_mem), nullptr, &gpu.ps_surface)) ||
        FAILED(device->CreatePixelShader(pPS_Space3D_Occlusion_mem, sizeof(pPS_Space3D_Occlusion_mem), nullptr, &gpu.ps_occlusion)) ||
        FAILED(device->CreatePixelShader(pPS_Space3D_Darken_mem, sizeof(pPS_Space3D_Darken_mem), nullptr, &gpu.ps_darken)) ||
        FAILED(device->CreatePixelShader(pPS_Space3D_Shrink_mem, sizeof(pPS_Space3D_Shrink_mem), nullptr, &gpu.ps_shrink)) ||
        FAILED(device->CreatePixelShader(pPS_Space3D_Grow_mem, sizeof(pPS_Space3D_Grow_mem), nullptr, &gpu.ps_grow)) ||
        FAILED(device->CreatePixelShader(pPS_Space3D_Finish_mem, sizeof(pPS_Space3D_Finish_mem), nullptr, &gpu.ps_finish)) ||
        !Create_Buffer(sizeof(Scene_Constants), D3D11_BIND_CONSTANT_BUFFER, &gpu.scene_constants) ||
        !Create_Buffer(sizeof(Bend_Constants), D3D11_BIND_CONSTANT_BUFFER, &gpu.bend_constants) ||
        !Create_Buffer(sizeof(Screen_Constants), D3D11_BIND_CONSTANT_BUFFER, &gpu.screen_constants))
        return false;

    D3D11_SAMPLER_DESC sampler{};
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.MaxLOD = D3D11_FLOAT32_MAX;
    sampler.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    sampler.ComparisonFunc = D3D11_COMPARISON_GREATER_EQUAL;
    if (FAILED(device->CreateSamplerState(&sampler, &gpu.samplers[0])))
        return false;
    sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
    if (FAILED(device->CreateSamplerState(&sampler, &gpu.samplers[1])))
        return false;
    sampler.AddressU = sampler.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
    sampler.Filter = D3D11_FILTER_ANISOTROPIC;
    sampler.MaxAnisotropy = 8;
    if (FAILED(device->CreateSamplerState(&sampler, &gpu.samplers[2])))
        return false;

    D3D11_BLEND_DESC blend{};
    D3D11_RENDER_TARGET_BLEND_DESC& to = blend.RenderTarget[0];
    to.BlendEnable = TRUE;
    to.BlendOp = to.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    to.SrcBlend = D3D11_BLEND_ZERO;
    to.DestBlend = D3D11_BLEND_SRC_COLOR;
    to.SrcBlendAlpha = D3D11_BLEND_ZERO;
    to.DestBlendAlpha = D3D11_BLEND_ONE;
    to.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(device->CreateBlendState(&blend, &gpu.multiply)))
        return false;
    to.SrcBlend = to.DestBlend = D3D11_BLEND_ONE;
    if (FAILED(device->CreateBlendState(&blend, &gpu.add)))
        return false;

    D3D11_TEXTURE2D_DESC desc{ SHADOW_SIZE, SHADOW_SIZE, 1, 1, DXGI_FORMAT_R16_TYPELESS, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE, 0, 0 };
    D3D11_DEPTH_STENCIL_VIEW_DESC depth{ DXGI_FORMAT_D16_UNORM, D3D11_DSV_DIMENSION_TEXTURE2D };
    D3D11_SHADER_RESOURCE_VIEW_DESC view{ DXGI_FORMAT_R16_UNORM, D3D11_SRV_DIMENSION_TEXTURE2D };
    view.Texture2D.MipLevels = 1;
    return SUCCEEDED(device->CreateTexture2D(&desc, nullptr, &gpu.shadow)) &&
        SUCCEEDED(device->CreateDepthStencilView(gpu.shadow, &depth, &gpu.shadow_depth)) &&
        SUCCEEDED(device->CreateShaderResourceView(gpu.shadow, &view, &gpu.shadow_view));
}


//______________________________________________________________________
bool Create_Sky_Objects(ID3D11Device* device) {

    if (FAILED(device->CreatePixelShader(pPS_Space3D_Sky_Bake_mem, sizeof(pPS_Space3D_Sky_Bake_mem), nullptr, &gpu.ps_sky_bake)) ||
        FAILED(device->CreatePixelShader(pPS_Space3D_Sky_mem, sizeof(pPS_Space3D_Sky_mem), nullptr, &gpu.ps_sky)) ||
        FAILED(device->CreateVertexShader(pVS_Space3D_Star_mem, sizeof(pVS_Space3D_Star_mem), nullptr, &gpu.vs_star)) ||
        FAILED(device->CreatePixelShader(pPS_Space3D_Star_mem, sizeof(pPS_Space3D_Star_mem), nullptr, &gpu.ps_star)) ||
        FAILED(device->CreatePixelShader(pPS_Space3D_Sun_mem, sizeof(pPS_Space3D_Sun_mem), nullptr, &gpu.ps_sun)) ||
        FAILED(device->CreatePixelShader(pPS_Space3D_Glare_mem, sizeof(pPS_Space3D_Glare_mem), nullptr, &gpu.ps_glare)) ||
        !Create_Buffer(sizeof(Sky_Constants), D3D11_BIND_CONSTANT_BUFFER, &gpu.sky_constants))
        return false;

    D3D11_SAMPLER_DESC sampler{};
    sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.MaxLOD = D3D11_FLOAT32_MAX;
    // Over the sun, which is already there, the sky adds almost nothing.
    D3D11_BLEND_DESC blend{};
    D3D11_RENDER_TARGET_BLEND_DESC& to = blend.RenderTarget[0];
    to.BlendEnable = TRUE;
    to.BlendOp = to.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    to.SrcBlend = D3D11_BLEND_INV_DEST_COLOR;
    to.DestBlend = to.SrcBlendAlpha = to.DestBlendAlpha = D3D11_BLEND_ONE;
    to.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(device->CreateSamplerState(&sampler, &gpu.sky_sampler)) || FAILED(device->CreateBlendState(&blend, &gpu.sky_blend)))
        return false;

    const D3D11_TEXTURE2D_DESC desc{ SKY_SIZE, SKY_SIZE, 1, 6, DXGI_FORMAT_R16G16B16A16_FLOAT, { 1, 0 }, D3D11_USAGE_DEFAULT,
        D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, D3D11_RESOURCE_MISC_TEXTURECUBE };
    ID3D11Texture2D* cube = nullptr;
    if (FAILED(device->CreateTexture2D(&desc, nullptr, &cube)))
        return false;
    bool is_made = SUCCEEDED(device->CreateShaderResourceView(cube, nullptr, &gpu.sky_view));
    for (UINT i = 0; i < 6; i++) {
        D3D11_RENDER_TARGET_VIEW_DESC side{ desc.Format, D3D11_RTV_DIMENSION_TEXTURE2DARRAY };
        side.Texture2DArray.FirstArraySlice = i;
        side.Texture2DArray.ArraySize = 1;
        is_made = is_made && SUCCEEDED(device->CreateRenderTargetView(cube, &side, &gpu.sky_side[i]));
    }
    cube->Release();
    return is_made;
}


//______________________________________________________________________
bool Create_Planet_Objects(ID3D11Device* device) {

    // The air lets through what is behind it. Alpha feeds the glow, which a planet only covers.
    D3D11_BLEND_DESC blend{};
    D3D11_RENDER_TARGET_BLEND_DESC& to = blend.RenderTarget[0];
    to.BlendEnable = TRUE;
    to.BlendOp = to.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    to.SrcBlend = D3D11_BLEND_ONE;
    to.SrcBlendAlpha = D3D11_BLEND_ZERO;
    to.DestBlend = to.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    to.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

    D3D11_SAMPLER_DESC sampler{};
    sampler.Filter = D3D11_FILTER_ANISOTROPIC;
    sampler.MaxAnisotropy = 8;
    sampler.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
    sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.MaxLOD = D3D11_FLOAT32_MAX;

    return SUCCEEDED(device->CreatePixelShader(pPS_Space3D_Planet_mem, sizeof(pPS_Space3D_Planet_mem), nullptr, &gpu.ps_planet)) &&
        SUCCEEDED(device->CreateBlendState(&blend, &gpu.planet_blend)) &&
        SUCCEEDED(device->CreateSamplerState(&sampler, &gpu.planet_sampler)) &&
        Create_Buffer(sizeof(Planet), D3D11_BIND_CONSTANT_BUFFER, &gpu.planet_constants);
}


//______________________________________________________________________
bool Create_Engine_Objects(ID3D11Device* device) {

    if (FAILED(device->CreateVertexShader(pVS_Space3D_Flame_mem, sizeof(pVS_Space3D_Flame_mem), nullptr, &gpu.vs_flame)) ||
        FAILED(device->CreatePixelShader(pPS_Space3D_Flame_mem, sizeof(pPS_Space3D_Flame_mem), nullptr, &gpu.ps_flame)) ||
        FAILED(device->CreateVertexShader(pVS_Space3D_Trail_mem, sizeof(pVS_Space3D_Trail_mem), nullptr, &gpu.vs_trail)) ||
        FAILED(device->CreatePixelShader(pPS_Space3D_Trail_mem, sizeof(pPS_Space3D_Trail_mem), nullptr, &gpu.ps_trail)) ||
        FAILED(device->CreatePixelShader(pPS_Space3D_Bolt_mem, sizeof(pPS_Space3D_Bolt_mem), nullptr, &gpu.ps_bolt)) ||
        FAILED(device->CreatePixelShader(pPS_Space3D_Flash_mem, sizeof(pPS_Space3D_Flash_mem), nullptr, &gpu.ps_flash)) ||
        FAILED(device->CreatePixelShader(pPS_Space3D_Smoke_mem, sizeof(pPS_Space3D_Smoke_mem), nullptr, &gpu.ps_smoke)) ||
        !Create_Buffer(sizeof(Flame), D3D11_BIND_CONSTANT_BUFFER, &gpu.flame_constants))
        return false;

    D3D11_DEPTH_STENCIL_DESC depth{};
    depth.DepthEnable = TRUE;
    depth.DepthFunc = D3D11_COMPARISON_GREATER_EQUAL;
    if (FAILED(device->CreateDepthStencilState(&depth, &gpu.depth_read)))
        return false;

    // Without the near limit, which would cut a flame's box open close to the camera.
    D3D11_RASTERIZER_DESC raster{};
    raster.FillMode = D3D11_FILL_SOLID;
    raster.CullMode = D3D11_CULL_NONE;
    raster.MultisampleEnable = TRUE;
    if (FAILED(device->CreateRasterizerState(&raster, &gpu.no_clip)))
        return false;

    D3D11_BLEND_DESC blend{};
    D3D11_RENDER_TARGET_BLEND_DESC& to = blend.RenderTarget[0];
    to.BlendEnable = TRUE;
    to.BlendOp = to.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    to.SrcBlend = to.SrcBlendAlpha = D3D11_BLEND_ONE;
    for (int i = 0; i < 2; i++) {
        to.RenderTargetWriteMask = i ? D3D11_COLOR_WRITE_ENABLE_ALL : D3D11_COLOR_WRITE_ENABLE_ALL & ~D3D11_COLOR_WRITE_ENABLE_ALPHA;
        to.DestBlend = to.DestBlendAlpha = D3D11_BLEND_ONE;
        if (FAILED(device->CreateBlendState(&blend, &gpu.flame_blend[i])))
            return false;
        // Trails over each other never add up to more than full brightness.
        to.DestBlend = D3D11_BLEND_INV_SRC_COLOR;
        to.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        if (FAILED(device->CreateBlendState(&blend, &gpu.trail_blend[i])))
            return false;
    }
    return true;
}


// The noise takes a moment to make, so that is done aside. Never freed: its end must not wait for a thread while the game closes.
//______________________________________________________________________
const std::vector<uint8_t>& Blast_Noise(bool only_start) {
    static auto* noise = new std::shared_future<std::vector<uint8_t>>(std::async(std::launch::async, Blast::Noise));
    static const std::vector<uint8_t> none;
    return only_start ? none : noise->get();
}


//______________________________________________________________________
bool Create_Blast_Objects(ID3D11Device* device) {

    Blast_Noise(true);
    D3D11_SAMPLER_DESC sampler{};
    sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sampler.MaxLOD = D3D11_FLOAT32_MAX;
    D3D11_BLEND_DESC blend{};
    D3D11_RENDER_TARGET_BLEND_DESC& to = blend.RenderTarget[0];
    to.BlendEnable = TRUE;
    to.BlendOp = to.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    to.SrcBlend = to.SrcBlendAlpha = D3D11_BLEND_ONE;
    to.DestBlend = D3D11_BLEND_SRC1_COLOR;
    to.DestBlendAlpha = D3D11_BLEND_SRC1_ALPHA;
    for (int i = 0; i < 2; i++) {
        to.RenderTargetWriteMask = i ? D3D11_COLOR_WRITE_ENABLE_ALL : D3D11_COLOR_WRITE_ENABLE_ALL & ~D3D11_COLOR_WRITE_ENABLE_ALPHA;
        if (FAILED(device->CreateBlendState(&blend, &gpu.blast_blend[i])))
            return false;
    }
    return SUCCEEDED(device->CreateVertexShader(pVS_Space3D_Blast_mem, sizeof(pVS_Space3D_Blast_mem), nullptr, &gpu.vs_blast)) &&
        SUCCEEDED(device->CreatePixelShader(pPS_Space3D_Explosion_mem, sizeof(pPS_Space3D_Explosion_mem), nullptr, &gpu.ps_blast)) &&
        SUCCEEDED(device->CreatePixelShader(pPS_Space3D_Warp_mem, sizeof(pPS_Space3D_Warp_mem), nullptr, &gpu.ps_warp)) &&
        SUCCEEDED(device->CreatePixelShader(pPS_Space3D_Debris_Smoke_mem, sizeof(pPS_Space3D_Debris_Smoke_mem), nullptr, &gpu.ps_blast_smoke)) &&
        SUCCEEDED(device->CreateSamplerState(&sampler, &gpu.noise_sampler));
}


//______________________________________________________________________
bool Upload_Noise(ID3D11DeviceContext* context) {

    if (gpu.noise)
        return true;
    const UINT size = Blast::NOISE_SIZE;
    const D3D11_TEXTURE3D_DESC desc{ size, size, size, 0, DXGI_FORMAT_R8G8_UNORM, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, 0, D3D11_RESOURCE_MISC_GENERATE_MIPS };
    ID3D11Texture3D* volume = nullptr;
    if (FAILED(gpu.device->CreateTexture3D(&desc, nullptr, &volume)))
        return false;
    if (SUCCEEDED(gpu.device->CreateShaderResourceView(volume, nullptr, &gpu.noise))) {
        context->UpdateSubresource(volume, 0, nullptr, Blast_Noise(false).data(), size * 2, size * size * 2);
        context->GenerateMips(gpu.noise);
    }
    volume->Release();
    return gpu.noise != nullptr;
}


//____________________________________
bool Create_Device_Objects(ID3D11Device* device) {

    gpu.device = device;
    // A third of what Windows lets this program have of the card, at most 2 GB.
    gpu.surface_budget = 512ull << 20;
    IDXGIDevice* dxgi = nullptr;
    IDXGIAdapter* adapter = nullptr;
    IDXGIAdapter3* adapter3 = nullptr;
    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
    if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) && SUCCEEDED(dxgi->GetAdapter(&adapter)) &&
        SUCCEEDED(adapter->QueryInterface(IID_PPV_ARGS(&adapter3))) &&
        SUCCEEDED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)) && info.Budget)
        gpu.surface_budget = min(max(info.Budget / 3, 256ull << 20), 2048ull << 20);
    Free(adapter3);
    Free(adapter);
    Free(dxgi);
    ID3D11Device1* device1 = nullptr;
    if (FAILED(device->QueryInterface(__uuidof(ID3D11Device1), (void**)&device1)))
        return false;
    // Its own set of drawing states, so the patch's other drawing is not disturbed.
    const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    HRESULT result = device1->CreateDeviceContextState(device->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED ? D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED : 0,
        &level, 1, D3D11_SDK_VERSION, __uuidof(ID3D11Device1), nullptr, &gpu.state);
    device1->Release();
    if (FAILED(result))
        return false;

    const D3D11_INPUT_ELEMENT_DESC elements[]{
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 20, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    if (FAILED(device->CreateVertexShader(pVS_Space3D_mem, sizeof(pVS_Space3D_mem), nullptr, &gpu.vs_model)) ||
        FAILED(device->CreatePixelShader(pPS_Space3D_mem, sizeof(pPS_Space3D_mem), nullptr, &gpu.ps_model)) ||
        FAILED(device->CreateVertexShader(pVS_Space3D_Layer_mem, sizeof(pVS_Space3D_Layer_mem), nullptr, &gpu.vs_layer)) ||
        FAILED(device->CreatePixelShader(pPS_Space3D_Layer_mem, sizeof(pPS_Space3D_Layer_mem), nullptr, &gpu.ps_layer)) ||
        FAILED(device->CreatePixelShader(pPS_Space3D_Glass_mem, sizeof(pPS_Space3D_Glass_mem), nullptr, &gpu.ps_glass)) ||
        !Create_Glass_Blend(device) ||
        FAILED(device->CreateInputLayout(elements, 3, pVS_Space3D_mem, sizeof(pVS_Space3D_mem), &gpu.input)) ||
        !Create_Buffer(sizeof(Constants), D3D11_BIND_CONSTANT_BUFFER, &gpu.constants) ||
        !Create_Buffer(sizeof(Layer_Constants), D3D11_BIND_CONSTANT_BUFFER, &gpu.layer_constants))
        return false;

    D3D11_RASTERIZER_DESC raster{};
    raster.FillMode = D3D11_FILL_SOLID;
    raster.DepthClipEnable = TRUE;
    raster.MultisampleEnable = TRUE;
    raster.FrontCounterClockwise = TRUE;
    raster.CullMode = D3D11_CULL_NONE;
    if (FAILED(device->CreateRasterizerState(&raster, &gpu.no_cull)))
        return false;
    // A mirrored model turns its faces the other way round.
    raster.CullMode = D3D11_CULL_BACK;
    if (FAILED(device->CreateRasterizerState(&raster, &gpu.cull[0])))
        return false;
    raster.FrontCounterClockwise = FALSE;
    if (FAILED(device->CreateRasterizerState(&raster, &gpu.cull[1])))
        return false;

    D3D11_DEPTH_STENCIL_DESC depth{};
    depth.DepthFunc = D3D11_COMPARISON_GREATER_EQUAL;
    if (FAILED(device->CreateDepthStencilState(&depth, &gpu.depth_off)))
        return false;
    depth.DepthEnable = TRUE;
    depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    if (FAILED(device->CreateDepthStencilState(&depth, &gpu.depth_on)))
        return false;
    gpu.has_modern = Create_Modern_Objects(device);
    gpu.has_engines = Create_Engine_Objects(device);
    gpu.has_blasts = gpu.has_engines && Create_Blast_Objects(device);
    gpu.has_planets = gpu.has_engines && Create_Planet_Objects(device);
    gpu.has_sky = Create_Sky_Objects(device);
    return true;
}


//_____________________________________________________
bool Create_Picture(UINT width, UINT height, DXGI_FORMAT format, ID3D11Texture2D** texture, ID3D11RenderTargetView** target, ID3D11ShaderResourceView** view) {
    D3D11_TEXTURE2D_DESC desc{ width, height, 1, 1, format, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, 0 };
    return SUCCEEDED(gpu.device->CreateTexture2D(&desc, nullptr, texture)) &&
        (!target || SUCCEEDED(gpu.device->CreateRenderTargetView(*texture, nullptr, target))) &&
        SUCCEEDED(gpu.device->CreateShaderResourceView(*texture, nullptr, view));
}


//_____________________________________________________
void Free_Pictures() {
    Free(gpu.colour_view);
    Free(gpu.colour);
    Free(gpu.depth_picture);
    Free(gpu.depth_view);
    Free(gpu.depth);
    Free(gpu.resolved_view);
    Free(gpu.resolved);
    Free(gpu.closed_view);
    Free(gpu.closed_target);
    Free(gpu.closed);
    for (int i = 0; i < GLOW_SIZES; i++) {
        Free(gpu.glow_view[i]);
        Free(gpu.glow_target[i]);
        Free(gpu.glow[i]);
    }
}


//_____________________________________________________
bool Prepare_Target(const D3D11_TEXTURE2D_DESC& target) {

    if (gpu.colour && gpu.target.Width == target.Width && gpu.target.Height == target.Height && gpu.target.Format == target.Format)
        return true;
    Free_Pictures();

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = target.Width;
    desc.Height = target.Height;
    desc.MipLevels = desc.ArraySize = 1;
    desc.Format = target.Format;
    desc.SampleDesc.Count = SAMPLES;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (FAILED(gpu.device->CreateTexture2D(&desc, nullptr, &gpu.colour)) ||
        FAILED(gpu.device->CreateRenderTargetView(gpu.colour, nullptr, &gpu.colour_view)))
        return false;
    desc.Format = DXGI_FORMAT_R32_TYPELESS;
    desc.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    D3D11_DEPTH_STENCIL_VIEW_DESC depth{ DXGI_FORMAT_D32_FLOAT, D3D11_DSV_DIMENSION_TEXTURE2DMS };
    D3D11_SHADER_RESOURCE_VIEW_DESC view{ DXGI_FORMAT_R32_FLOAT, D3D11_SRV_DIMENSION_TEXTURE2DMS };
    if (FAILED(gpu.device->CreateTexture2D(&desc, nullptr, &gpu.depth)) ||
        FAILED(gpu.device->CreateDepthStencilView(gpu.depth, &depth, &gpu.depth_view)))
        return false;

    if (gpu.has_modern) {
        bool ok = SUCCEEDED(gpu.device->CreateShaderResourceView(gpu.depth, &view, &gpu.depth_picture)) &&
            Create_Picture(target.Width, target.Height, target.Format, &gpu.resolved, nullptr, &gpu.resolved_view) &&
            Create_Picture(target.Width, target.Height, DXGI_FORMAT_R16G16_FLOAT, &gpu.closed, &gpu.closed_target, &gpu.closed_view);
        for (int i = 0; ok && i < GLOW_SIZES; i++)
            ok = Create_Picture(max(target.Width >> (i + 1), 1u), max(target.Height >> (i + 1), 1u), DXGI_FORMAT_R16G16B16A16_FLOAT, &gpu.glow[i], &gpu.glow_target[i], &gpu.glow_view[i]);
        gpu.has_modern = ok;
    }
    gpu.target = target;
    return true;
}


//________________________________________________________________________________________________
// Uploads "now". With "before", only what differs from it.
bool Upload_Layer(ID3D11DeviceContext* context, int slot, const BYTE* now, const BYTE* before, UINT width, UINT height, DXGI_FORMAT format = DXGI_FORMAT_R8_UNORM) {

    if (!gpu.layer[slot] || gpu.layer_width[slot] != width || gpu.layer_height[slot] != height) {
        Free(gpu.layer_view[slot]);
        Free(gpu.layer[slot]);
        D3D11_TEXTURE2D_DESC desc{ width, height, 1, 1, format, { 1, 0 }, D3D11_USAGE_DYNAMIC, D3D11_BIND_SHADER_RESOURCE, D3D11_CPU_ACCESS_WRITE, 0 };
        if (FAILED(gpu.device->CreateTexture2D(&desc, nullptr, &gpu.layer[slot])) ||
            FAILED(gpu.device->CreateShaderResourceView(gpu.layer[slot], nullptr, &gpu.layer_view[slot])))
            return false;
        gpu.layer_width[slot] = width;
        gpu.layer_height[slot] = height;
    }

    D3D11_MAPPED_SUBRESOURCE mapped;
    if (FAILED(context->Map(gpu.layer[slot], 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
        return false;
    const UINT bytes = format == DXGI_FORMAT_R8_UNORM ? 1 : 4;
    for (UINT y = 0; y < height; y++) {
        BYTE* to = (BYTE*)mapped.pData + y * mapped.RowPitch;
        const BYTE* from = now + y * width * bytes;
        if (!before) {
            memcpy(to, from, width * bytes);
            continue;
        }
        const BYTE* old = before + y * width;
        for (UINT x = 0; x < width; x++)
            to[x] = from[x] & (BYTE)-(from[x] != old[x]);
    }
    context->Unmap(gpu.layer[slot], 0);
    return true;
}


//______________________________________________________________________________________________________________
void Draw_Layer(ID3D11DeviceContext* context, int slot, bool is_bottom, float left, float width, bool keeps_glow = false) {

    Layer_Constants constants{};
    constants.left_top[0] = left;
    constants.scale[0] = (float)gpu.layer_width[slot] / width;
    constants.scale[1] = (float)gpu.layer_height[slot] / gpu.target.Height;
    constants.layer_size[0] = (float)gpu.layer_width[slot];
    constants.layer_size[1] = (float)gpu.layer_height[slot];
    constants.is_bottom = is_bottom;
    constants.keeps_glow = keeps_glow;
    if (!Fill_Buffer(context, gpu.layer_constants, &constants, sizeof(constants)))
        return;

    context->IASetInputLayout(nullptr);
    context->VSSetShader(gpu.vs_layer, nullptr, 0);
    context->PSSetShader(slot == GLASS_LAYER ? gpu.ps_glass : gpu.ps_layer, nullptr, 0);
    context->PSSetConstantBuffers(0, 1, &gpu.layer_constants);
    context->PSSetShaderResources(0, 1, &gpu.layer_view[slot]);
    context->RSSetState(gpu.no_cull);
    context->OMSetDepthStencilState(gpu.depth_off, 0);
    context->Draw(3, 0);
}


// The flight display of the game: first what the view is seen through, then the rest.
//______________________________________________________________________________________________________________
void Draw_Hud(ID3D11DeviceContext* context, const SPACE3D_LAYERS& layers, UINT width) {

    const float scale = (float)gpu.target.Width / width;
    if (layers.glass) {
        context->OMSetBlendState(gpu.glass_blend, nullptr, 0xFFFFFFFF);
        Draw_Layer(context, GLASS_LAYER, false, layers.glass_left * scale, layers.glass_width * scale);
        context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
    }
    Draw_Layer(context, 3, false, layers.hud_left * scale, layers.hud_width * scale);
}


//_________________________________________________
ID3D11ShaderResourceView* Get_View(uint64_t key) {

    auto found = images.find(key);
    if (found == images.end())
        return nullptr;
    Image& image = found->second;
    if (!image.view) {
        D3D11_TEXTURE2D_DESC desc{ image.width, image.height, 1, 1, DXGI_FORMAT_R8_UNORM, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0 };
        D3D11_SUBRESOURCE_DATA data{ image.pixels.data(), image.width, 0 };
        ID3D11Texture2D* texture = nullptr;
        if (SUCCEEDED(gpu.device->CreateTexture2D(&desc, &data, &texture))) {
            gpu.device->CreateShaderResourceView(texture, nullptr, &image.view);
            texture->Release();
        }
    }
    return image.view;
}


//_________________________________________________
ID3D11ShaderResourceView* Create_Surface_View(const SURFACE_PICTURE& picture, DXGI_FORMAT format) {

    D3D11_TEXTURE2D_DESC desc{ picture.width, picture.height, (UINT)picture.sizes.size(), 1, format, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0 };
    std::vector<D3D11_SUBRESOURCE_DATA> data;
    UINT width = picture.width;
    for (const auto& size : picture.sizes) {
        data.push_back({ size.data(), width * 4, 0 });
        width = max(width / 2, 1u);
    }
    ID3D11Texture2D* texture = nullptr;
    ID3D11ShaderResourceView* view = nullptr;
    if (SUCCEEDED(gpu.device->CreateTexture2D(&desc, data.data(), &texture))) {
        gpu.device->CreateShaderResourceView(texture, nullptr, &view);
        texture->Release();
    }
    return view;
}


// Off the graphics card. Its pictures are read again when they are wanted.
//______________________________________________________________________
void Let_Go(Surface& surface) {

    for (auto& view : surface.view)
        Free(view);
    surface_bytes -= surface.bytes;
    surface.bytes = 0;
    if (!surface.is_asked)
        return;
    // One which is being read now finishes on its own.
    auto files = std::make_shared<SURFACE_FILES>();
    for (int i = 0; i < SURFACE_MAPS; i++)
        files->path[i] = surface.files->path[i];
    surface.files = files;
    surface.next = 0;
    surface.is_asked = false;
}


//______________________________________________________________________
bool Is_Wanted(const Surface& surface) {
    return surface.last_used && frame_number - surface.last_used < KEPT_FRAMES;
}


// One texture at a time: its pictures take 90 MB until they are on the graphics card. What is in sight goes first.
//______________________________________________________________________
void Read_Next_Surface() {
    static const UINT64 most_for_one = 4ull * 2048 * 2048 * 4 * 4 / 3;
    Surface* next = nullptr;
    Surface* oldest = nullptr;
    for (auto& item : surfaces) {
        Surface& surface = item.second;
        if (!surface.is_asked && (!next || (Is_Wanted(surface) && !Is_Wanted(*next))))
            next = &surface;
        if (surface.next == SURFACE_MAPS && surface.bytes && !Is_Wanted(surface) && (!oldest || surface.last_used < oldest->last_used))
            oldest = &surface;
    }
    if (!next)
        return;
    if (gpu.surface_budget && surface_bytes + most_for_one > gpu.surface_budget) {
        // Only what is in sight, in the place of what is not.
        if (!Is_Wanted(*next) || !oldest)
            return;
        Let_Go(*oldest);
        return;
    }
    next->is_asked = true;
    SurfaceMaps_Read({ next->files });
}


// Gives at most one picture to the graphics card for each picture drawn, so the game does not stop for them.
//_________________________________________________
void Upload_Surfaces() {

    bool is_busy = false;
    for (auto& item : surfaces) {
        Surface& surface = item.second;
        if (!surface.is_asked || surface.next == SURFACE_MAPS)
            continue;
        is_busy = true;
        if (!surface.files->is_read.load(std::memory_order_acquire))
            continue;
        SURFACE_PICTURE& picture = surface.files->picture[surface.next];
        const bool is_colour = surface.next == SURFACE_COLOUR || surface.next == SURFACE_GLOW;
        const DXGI_FORMAT format = is_colour ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
        if (picture.sizes.empty() && surface.next != SURFACE_COLOUR) {
            // Flat, fairly rough, no metal and no lights.
            static const BYTE plain[SURFACE_MAPS][4]{ {}, { 128, 128, 255, 255 }, { 255, 140, 0, 255 }, { 0, 0, 0, 255 } };
            picture.width = picture.height = 1;
            picture.sizes.push_back(std::vector<BYTE>(plain[surface.next], plain[surface.next] + 4));
        }
        if (!picture.sizes.empty() && (surface.view[surface.next] = Create_Surface_View(picture, format)) != nullptr)
            for (const auto& size : picture.sizes) {
                surface.bytes += size.size();
                surface_bytes += size.size();
            }
        picture = {};
        surface.next++;
        return;
    }
    if (!is_busy)
        Read_Next_Surface();
}


// One picture of one planet at a time, as above.
//_________________________________________________
void Upload_Planets() {

    for (Planet_Maps& maps : planet_maps) {
        if (!gpu.has_planets || !maps.files || maps.next == SURFACE_MAPS || !maps.files->is_read.load(std::memory_order_acquire))
            continue;
        SURFACE_PICTURE& picture = maps.files->picture[maps.next];
        if (!picture.sizes.empty())
            maps.view[maps.next] = Create_Surface_View(picture, DXGI_FORMAT_R8G8B8A8_UNORM);
        picture = {};
        maps.next++;
        return;
    }
}


//_________________________________________________
bool Is_Ready(const Planet_Maps& maps) {
    for (ID3D11ShaderResourceView* view : maps.view)
        if (!view)
            return false;
    return true;
}


// The surface for a texture, once all of it is on the graphics card.
//_________________________________________________
const Surface* Get_Surface(uint64_t texture) {

    auto found = has_surfaces ? surfaces.find(texture) : surfaces.end();
    if (found == surfaces.end())
        return nullptr;
    found->second.last_used = frame_number;
    for (ID3D11ShaderResourceView* view : found->second.view)
        if (!view)
            return nullptr;
    return &found->second;
}


// Where the shadow of one ship is in the shadow map, and how to get there from the view.
struct Shadow_Place {
    float u[4], v[4], z[4];
    UINT left, top, size;
    float step_off;
    UINT first_draw, last_draw;
};


//______________________________________________________________________
void Set_Shadow(Constants& c, const Shadow_Place& place) {

    memcpy(c.shadow_u, place.u, sizeof(c.shadow_u));
    memcpy(c.shadow_v, place.v, sizeof(c.shadow_v));
    memcpy(c.shadow_z, place.z, sizeof(c.shadow_z));
    c.shadow_area[0] = (float)place.left / SHADOW_SIZE;
    c.shadow_area[1] = (float)place.top / SHADOW_SIZE;
    c.shadow_area[2] = (float)place.size / SHADOW_SIZE;
    c.shadow_area[3] = place.step_off;
    c.shadow_texel = 1.0f / SHADOW_SIZE;
    c.has_shadow = 1;
    c.main_light = Main_Light(c);
}


// The ships which are largest on the screen.
//______________________________________________________________________
std::vector<Shadow_Place> Place_Shadows(const Picture& picture) {

    std::vector<std::pair<float, const Ship*>> order;
    for (const Ship& ship : picture.ships) {
        const float distance = max(-ship.centre[2], ship.radius * 0.5f);
        const float pixels = ship.radius / distance * picture.lens.scale[1] * gpu.target.Height * 0.5f;
        if (ship.centre[2] < ship.radius && pixels > 10.0f)
            order.push_back({ -pixels, &ship });
    }
    std::sort(order.begin(), order.end());
    std::vector<Shadow_Place> places;
    for (size_t i = 0; i < order.size() && i < SHADOW_SHIPS; i++) {
        const Ship& ship = *order[i].second;
        Shadow_Place place{};
        const UINT tile = SHADOW_SIZE / 4;
        if (i == 0)
            place.size = tile * 2;
        else {
            // The rows of 4 x 4 tiles which are not in the first quarter.
            static const BYTE free_tiles[SHADOW_SHIPS - 1]{ 2, 3, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
            place.size = tile;
            place.left = free_tiles[i - 1] % 4 * tile;
            place.top = free_tiles[i - 1] / 4 * tile;
        }
        const float* z = ship.to_light;
        // Any two directions across the light.
        float u[3]{ z[1], -z[0], 0.0f };
        if (fabsf(z[2]) > 0.9f)
            u[0] = 0.0f, u[1] = z[2], u[2] = -z[1];
        const float length = sqrtf(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
        for (float& value : u)
            value /= length;
        const float v[3]{ z[1] * u[2] - z[2] * u[1], z[2] * u[0] - z[0] * u[2], z[0] * u[1] - z[1] * u[0] };
        const float size = ship.radius * 1.02f;
        place.z[3] = 0.5f;
        for (int k = 0; k < 3; k++) {
            place.u[k] = u[k] / size;
            place.v[k] = v[k] / size;
            place.z[k] = z[k] * 0.5f / size;
            place.u[3] -= place.u[k] * ship.centre[k];
            place.v[3] -= place.v[k] * ship.centre[k];
            place.z[3] -= place.z[k] * ship.centre[k];
        }
        place.step_off = size * 2.0f / place.size * 1.8f;
        place.first_draw = ship.first_draw;
        place.last_draw = ship.last_draw;
        places.push_back(place);
    }
    return places;
}


//______________________________________________________________________
void Draw_Shadows(ID3D11DeviceContext* context, const Picture& picture, const std::vector<Shadow_Place>& places) {

    context->OMSetRenderTargets(0, nullptr, gpu.shadow_depth);
    context->ClearDepthStencilView(gpu.shadow_depth, D3D11_CLEAR_DEPTH, 0.0f, 0);
    const UINT stride = sizeof(Vertex), offset = 0;
    context->IASetInputLayout(gpu.input);
    context->IASetVertexBuffers(0, 1, &gpu.vertices, &stride, &offset);
    context->VSSetShader(gpu.vs_shadow, nullptr, 0);
    context->PSSetShader(nullptr, nullptr, 0);
    context->VSSetConstantBuffers(0, 1, &gpu.constants);
    context->OMSetDepthStencilState(gpu.depth_on, 0);
    context->RSSetState(gpu.no_cull);
    for (const Shadow_Place& place : places) {
        const D3D11_VIEWPORT viewport{ (float)place.left, (float)place.top, (float)place.size, (float)place.size, 0.0f, 1.0f };
        context->RSSetViewports(1, &viewport);
        // Draws with the same matrix share everything the shadow needs.
        const Draw* last_set = nullptr;
        for (UINT i = place.first_draw; i < place.last_draw; i++) {
            const Draw& draw = picture.draws[i];
            if (!draw.constants.is_lit)
                continue;
            if (!last_set || memcmp(last_set->constants.to_view, draw.constants.to_view, sizeof(draw.constants.to_view))) {
                Constants constants = draw.constants;
                Set_Shadow(constants, place);
                if (!Fill_Buffer(context, gpu.constants, &constants, sizeof(constants)))
                    break;
                last_set = &draw;
            }
            context->Draw(draw.count, draw.first);
        }
    }
}


//______________________________________________________________________
void Draw_Screen(ID3D11DeviceContext* context, ID3D11PixelShader* shader, const Screen_Constants& constants, ID3D11RenderTargetView* target, ID3D11ShaderResourceView* const (&views)[2], ID3D11BlendState* blend) {

    ID3D11ShaderResourceView* const none[2]{};
    context->PSSetShaderResources(0, 2, none);
    context->OMSetRenderTargets(1, &target, nullptr);
    if (!Fill_Buffer(context, gpu.screen_constants, &constants, sizeof(constants)))
        return;
    const D3D11_VIEWPORT viewport{ 0.0f, 0.0f, constants.size[0], constants.size[1], 0.0f, 1.0f };
    context->RSSetViewports(1, &viewport);
    context->IASetInputLayout(nullptr);
    context->VSSetShader(gpu.vs_layer, nullptr, 0);
    context->PSSetShader(shader, nullptr, 0);
    context->PSSetConstantBuffers(0, 1, &gpu.screen_constants);
    context->PSSetShaderResources(0, 2, views);
    context->RSSetState(gpu.no_cull);
    context->OMSetDepthStencilState(gpu.depth_off, 0);
    context->OMSetBlendState(blend, nullptr, 0xFFFFFFFF);
    context->Draw(3, 0);
    context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
    context->PSSetShaderResources(0, 2, none);
}


//______________________________________________________________________
void Draw_Occlusion(ID3D11DeviceContext* context, const Picture& picture) {

    Screen_Constants constants{ { (float)gpu.target.Width, (float)gpu.target.Height } };
    memcpy(constants.scale, picture.lens.scale, sizeof(constants.scale));
    constants.depth_a = picture.lens.depth_a;
    constants.depth_b = picture.lens.depth_b;
    constants.amount = 2.6f;
    Draw_Screen(context, gpu.ps_occlusion, constants, gpu.closed_target, { gpu.depth_picture, nullptr }, nullptr);
    Draw_Screen(context, gpu.ps_darken, constants, gpu.colour_view, { gpu.closed_view, nullptr }, gpu.multiply);
}


//______________________________________________________________________
void Draw_Glow(ID3D11DeviceContext* context, const Picture& picture, ID3D11RenderTargetView* target) {

    UINT width[GLOW_SIZES + 1]{ gpu.target.Width }, height[GLOW_SIZES + 1]{ gpu.target.Height };
    for (int i = 0; i < GLOW_SIZES; i++) {
        width[i + 1] = max(gpu.target.Width >> (i + 1), 1u);
        height[i + 1] = max(gpu.target.Height >> (i + 1), 1u);
        const Screen_Constants constants{ { (float)width[i + 1], (float)height[i + 1] }, { 1.0f / width[i], 1.0f / height[i] }, {}, 0.0f, 0.0f, 1.0f, i == 0 };
        Draw_Screen(context, gpu.ps_shrink, constants, gpu.glow_target[i], { i ? gpu.glow_view[i - 1] : gpu.resolved_view, nullptr }, nullptr);
    }
    for (int i = GLOW_SIZES - 1; i > 0; i--) {
        const Screen_Constants constants{ { (float)width[i], (float)height[i] }, { 1.0f / width[i + 1], 1.0f / height[i + 1] }, {}, 0.0f, 0.0f, 0.85f };
        Draw_Screen(context, gpu.ps_grow, constants, gpu.glow_target[i - 1], { gpu.glow_view[i], nullptr }, gpu.add);
    }
    Bend_Constants bends{};
    bends.arrival = picture.arrival;
    for (const Bend& bend : picture.bends) {
        if (bends.count == MAX_BENDS)
            break;
        float* to = bends.bends[bends.count++];
        to[0] = bend.x * width[0];
        to[1] = bend.y * height[0];
        to[2] = bend.front * width[0];
        to[3] = bend.strength * width[0];
    }
    if (!Fill_Buffer(context, gpu.bend_constants, &bends, sizeof(bends)))
        return;
    context->PSSetConstantBuffers(1, 1, &gpu.bend_constants);
    const Screen_Constants constants{ { (float)width[0], (float)height[0] }, {}, {}, 0.0f, 0.0f, 0.65f };
    Draw_Screen(context, gpu.ps_finish, constants, target, { gpu.resolved_view, gpu.glow_view[0] }, nullptr);
}


//______________________________________________________________________
bool Fill_Point_Lights(ID3D11DeviceContext* context, const Picture& picture) {

    Scene_Constants scene{};
    scene.has_mirrors = has_surfaces;
    std::vector<Point_Light> points = picture.points;
    std::sort(points.begin(), points.end(), [](const Point_Light& a, const Point_Light& b) { return a.reach / max(a.position[2], 1.0f) > b.reach / max(b.position[2], 1.0f); });
    for (const Point_Light& from : points) {
        if (scene.point_count == MAX_POINT_LIGHTS)
            break;
        Point_Light& to = scene.points[scene.point_count++];
        to = from;
        to.position[0] = from.position[0] / picture.lens.scale[0];
        to.position[1] = from.position[1] / picture.lens.scale[1];
        to.position[2] = -from.position[2];
        to.reach = from.reach / fabsf(picture.lens.scale[0]);
    }
    return Fill_Buffer(context, gpu.scene_constants, &scene, sizeof(scene));
}


//______________________________________________________________________
void Draw_Models(ID3D11DeviceContext* context, const Picture& picture, bool is_main, const std::vector<Shadow_Place>* shadows = nullptr, bool sprites = true, bool models = true) {

    const UINT stride = sizeof(Vertex), offset = 0;
    context->IASetInputLayout(gpu.input);
    context->IASetVertexBuffers(0, 1, &gpu.vertices, &stride, &offset);
    context->VSSetShader(gpu.vs_model, nullptr, 0);
    context->PSSetShader(shadows ? gpu.ps_modern : gpu.ps_model, nullptr, 0);
    if (shadows)
        context->PSSetConstantBuffers(1, 1, &gpu.scene_constants);
    context->VSSetConstantBuffers(0, 1, &gpu.constants);
    context->PSSetConstantBuffers(0, 1, &gpu.constants);
    context->OMSetDepthStencilState(gpu.depth_on, 0);

    for (UINT i = 0; i < picture.draws.size(); i++) {
        const Draw& draw = picture.draws[i];
        if (draw.is_main != is_main || !(draw.is_sprite ? sprites : models))
            continue;
        Constants constants = draw.constants;
        constants.is_main = is_main;
        constants.main_light = MAX_LIGHTS;
        if (shadows)
            for (const Shadow_Place& place : *shadows)
                if (i >= place.first_draw && i < place.last_draw)
                    Set_Shadow(constants, place);
        if (!Fill_Buffer(context, gpu.constants, &constants, sizeof(constants)))
            continue;
        ID3D11ShaderResourceView* views[2]{ Get_View(draw.texture), Get_View(draw.shade) };
        context->PSSetShaderResources(0, 2, views);
        const Surface* surface = shadows && is_main && constants.is_lit && constants.has_texture ? Get_Surface(draw.texture) : nullptr;
        if (surface)
            context->PSSetShaderResources(4, SURFACE_MAPS, surface->view);
        if (shadows)
            context->PSSetShader(surface ? gpu.ps_surface : gpu.ps_modern, nullptr, 0);
        context->RSSetState(draw.two_sided ? gpu.no_cull : gpu.cull[draw.mirrored]);
        context->Draw(draw.count, draw.first);
    }
}


// After the other models of the distant scene: the air lies over what is behind it.
//______________________________________________________________________
void Draw_Planets(ID3D11DeviceContext* context, const Picture& picture) {

    if (!gpu.has_planets || picture.planets.empty())
        return;
    std::vector<const Planet_Draw*> order;
    for (const Planet_Draw& planet : picture.planets)
        order.push_back(&planet);
    std::sort(order.begin(), order.end(), [](const Planet_Draw* a, const Planet_Draw* b) { return a->constants.to_screen[15] > b->constants.to_screen[15]; });

    ID3D11ShaderResourceView* old_views[SURFACE_MAPS]{};
    ID3D11SamplerState* old_sampler = nullptr;
    context->PSGetShaderResources(0, SURFACE_MAPS, old_views);
    context->PSGetSamplers(0, 1, &old_sampler);
    context->IASetInputLayout(nullptr);
    context->RSSetState(gpu.no_clip);
    context->OMSetDepthStencilState(gpu.depth_on, 0);
    context->OMSetBlendState(gpu.planet_blend, nullptr, 0xFFFFFFFF);
    context->VSSetShader(gpu.vs_flame, nullptr, 0);
    context->PSSetShader(gpu.ps_planet, nullptr, 0);
    context->VSSetConstantBuffers(0, 1, &gpu.planet_constants);
    context->PSSetConstantBuffers(0, 1, &gpu.planet_constants);
    context->PSSetSamplers(0, 1, &gpu.planet_sampler);
    for (const Planet_Draw* planet : order) {
        if ((size_t)planet->maps >= planet_maps.size() || !Is_Ready(planet_maps[planet->maps]))
            continue;
        context->PSSetShaderResources(0, SURFACE_MAPS, planet_maps[planet->maps].view);
        if (Fill_Buffer(context, gpu.planet_constants, &planet->constants, sizeof(planet->constants)))
            context->Draw(36, 0);
    }
    context->PSSetShaderResources(0, SURFACE_MAPS, old_views);
    context->PSSetSamplers(0, 1, &old_sampler);
    for (ID3D11ShaderResourceView* view : old_views)
        if (view)
            view->Release();
    Free(old_sampler);
    context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
}


// How much of the sun is not covered by a ship, station or planet. x and y are its place on the screen, from -1 to 1.
//______________________________________________________________________
float Sun_Visible(const Picture& picture, float x, float y) {

    const float high = 1.0f / 30.0f, wide = high * picture.height / picture.width;
    float planets = 1.0f;
    for (const Planet_Draw& draw : picture.planets) {
        const Planet& planet = draw.constants;
        float along = 0.0f, eye = 0.0f;
        for (int k = 0; k < 3; k++) {
            along -= planet.eye[k] * planet.light[k];
            eye += planet.eye[k] * planet.eye[k];
        }
        const float focal = fabsf(picture.lens.scale[1]);
        if (along <= 0.0f || !(focal > 0.0f))
            continue;
        const float aside = sqrtf(max(eye - along * along, 0.0f)), sun = max(along * high / focal, 0.001f);
        planets *= min(max((aside - PLANET_RADIUS) / (2.0f * sun) + 0.5f, 0.0f), 1.0f);
    }
    if (planets <= 0.0f)
        return 0.0f;

    struct Point { float x, y; };
    std::vector<Point> points;
    for (int row = -4; row <= 4; row++)
        for (int column = -4; column <= 4; column++)
            if (row * row + column * column <= 18)
                points.push_back({ x + column * wide * 0.25f, y + row * high * 0.25f });
    const size_t all = points.size();
    for (const Draw& draw : picture.draws) {
        if (draw.is_sprite)
            continue;
        const float* s = draw.constants.to_screen;
        for (UINT i = 0; i + 2 < draw.count && !points.empty(); i += 3) {
            float v[3][3];
            for (int k = 0; k < 3; k++) {
                const float* p = picture.vertices[draw.first + i + k].position;
                v[k][0] = p[0] * s[0] + p[1] * s[4] + p[2] * s[8] + s[12];
                v[k][1] = p[0] * s[1] + p[1] * s[5] + p[2] * s[9] + s[13];
                v[k][2] = p[0] * s[3] + p[1] * s[7] + p[2] * s[11] + s[15];
            }
            // All of it on one side of the sun, or behind the camera.
            auto outside = [&](int axis, float edge, float sign) {
                for (const auto& corner : v)
                    if ((corner[axis] - edge * corner[2]) * sign < 0.0f)
                        return false;
                return true;
            };
            if ((v[0][2] <= 0.0f && v[1][2] <= 0.0f && v[2][2] <= 0.0f) || outside(0, x + wide * 1.1f, 1.0f) || outside(0, x - wide * 1.1f, -1.0f) ||
                outside(1, y + high * 1.1f, 1.0f) || outside(1, y - high * 1.1f, -1.0f))
                continue;
            float edges[3][3];
            for (int k = 0; k < 3; k++) {
                const float* a = v[(k + 1) % 3];
                const float* b = v[(k + 2) % 3];
                edges[k][0] = a[1] * b[2] - a[2] * b[1];
                edges[k][1] = a[2] * b[0] - a[0] * b[2];
                edges[k][2] = a[0] * b[1] - a[1] * b[0];
            }
            const float turn = v[0][0] * edges[0][0] + v[0][1] * edges[0][1] + v[0][2] * edges[0][2];
            if (turn == 0.0f)
                continue;
            points.erase(std::remove_if(points.begin(), points.end(), [&](const Point& at) {
                for (const auto& edge : edges)
                    if ((at.x * edge[0] + at.y * edge[1] + edge[2]) * turn < 0.0f)
                        return false;
                return true;
            }), points.end());
        }
    }
    return planets * points.size() / all;
}


// Over the finished picture, under the cockpit.
//______________________________________________________________________
void Draw_Glare(ID3D11DeviceContext* context, const Picture& picture, const Sky_View& view, ID3D11RenderTargetView* target) {

    if (!gpu.has_sky || !view.is_set || !sky.key || !view.has_sun || !(view.glare > 0.0f))
        return;
    float at[3]{};
    for (int axis = 0; axis < 3; axis++)
        for (int k = 0; k < 3; k++)
            at[axis] += view.sun[k] * view.axes[axis * 3 + k];
    if (at[2] > -0.05f)
        return;
    const float aspect = (float)gpu.target.Width / gpu.target.Height;
    const float x = -at[0] / at[2] * view.focal, y = -at[1] / at[2] * view.focal;       // x as wide as y is high
    const float visible = Sun_Visible(picture, x / aspect, y);
    if (visible <= 0.0f)
        return;

    Sky_Constants constants{};
    constants.size[0] = (float)gpu.target.Width;
    constants.size[1] = (float)gpu.target.Height;
    constants.sun_screen[0] = x;
    constants.sun_screen[1] = y;
    constants.sun_screen[2] = visible * view.glare;
    if (!Fill_Buffer(context, gpu.sky_constants, &constants, sizeof(constants)))
        return;
    context->OMSetRenderTargets(1, &target, nullptr);
    context->IASetInputLayout(nullptr);
    context->RSSetState(gpu.no_cull);
    context->OMSetDepthStencilState(gpu.depth_off, 0);
    context->OMSetBlendState(gpu.sky_blend, nullptr, 0xFFFFFFFF);
    context->VSSetShader(gpu.vs_layer, nullptr, 0);
    context->PSSetShader(gpu.ps_glare, nullptr, 0);
    context->PSSetConstantBuffers(0, 1, &gpu.sky_constants);
    context->Draw(3, 0);
    context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
}


// Behind everything, over the bottom layer.
//______________________________________________________________________
void Draw_Sky(ID3D11DeviceContext* context, const Sky_View& view) {

    if (!gpu.has_sky || !view.is_set || !sky.key)
        return;
    Sky_Constants constants{};
    for (int k = 0; k < 3; k++) {
        constants.right[k] = view.axes[k];
        constants.up[k] = view.axes[3 + k];
        constants.back[k] = view.axes[6 + k];
    }
    constants.focal[0] = view.focal * gpu.target.Height / gpu.target.Width;
    constants.focal[1] = view.focal;
    constants.cloud_count = sky.count;
    for (int i = 0; i < sky.count; i++) {
        const SPACE3D_CLOUD& cloud = sky.clouds[i];
        for (int k = 0; k < 3; k++) {
            constants.cloud_place[i][k] = cloud.direction[k];
            constants.cloud_colour[i * 2][k] = cloud.colour[0][k];
            constants.cloud_colour[i * 2 + 1][k] = cloud.colour[1][k];
        }
        constants.cloud_place[i][3] = cloud.edge;
        constants.cloud_info[i][0] = cloud.inside;
        constants.cloud_info[i][1] = cloud.strength;
        constants.cloud_info[i][2] = cloud.seed;
    }

    context->IASetInputLayout(nullptr);
    context->RSSetState(gpu.no_cull);
    context->OMSetDepthStencilState(gpu.depth_off, 0);
    context->VSSetShader(gpu.vs_layer, nullptr, 0);
    context->VSSetConstantBuffers(0, 1, &gpu.sky_constants);
    context->PSSetConstantBuffers(0, 1, &gpu.sky_constants);
    ID3D11ShaderResourceView* none = nullptr;
    context->PSSetShaderResources(0, 1, &none);

    if (gpu.sky_key != sky.key) {
        const D3D11_VIEWPORT side{ 0.0f, 0.0f, (float)SKY_SIZE, (float)SKY_SIZE, 0.0f, 1.0f };
        context->RSSetViewports(1, &side);
        context->PSSetShader(gpu.ps_sky_bake, nullptr, 0);
        constants.size[0] = constants.size[1] = (float)SKY_SIZE;
        for (UINT i = 0; i < 6; i++) {
            constants.face = i;
            if (!Fill_Buffer(context, gpu.sky_constants, &constants, sizeof(constants)))
                return;
            context->OMSetRenderTargets(1, &gpu.sky_side[i], nullptr);
            context->Draw(3, 0);
        }
        gpu.sky_key = sky.key;
        const D3D11_VIEWPORT viewport{ 0.0f, 0.0f, (float)gpu.target.Width, (float)gpu.target.Height, 0.0f, 1.0f };
        context->RSSetViewports(1, &viewport);
        context->OMSetRenderTargets(1, &gpu.colour_view, gpu.depth_view);
    }

    memcpy(constants.sun, view.sun, sizeof(view.sun));
    constants.size[0] = (float)gpu.target.Width;
    constants.size[1] = (float)gpu.target.Height;
    if (!Fill_Buffer(context, gpu.sky_constants, &constants, sizeof(constants)))
        return;
    ID3D11SamplerState* previous = nullptr;
    context->PSGetSamplers(0, 1, &previous);
    context->OMSetBlendState(gpu.sky_blend, nullptr, 0xFFFFFFFF);
    context->PSSetShaderResources(0, 1, &gpu.sky_view);
    context->PSSetSamplers(0, 1, &gpu.sky_sampler);
    context->PSSetShader(gpu.ps_sky, nullptr, 0);
    context->Draw(3, 0);

    context->VSSetShaderResources(0, 1, &gpu.sky_view);
    context->VSSetSamplers(0, 1, &gpu.sky_sampler);
    context->VSSetShader(gpu.vs_star, nullptr, 0);
    context->PSSetShader(gpu.ps_star, nullptr, 0);
    context->Draw(STAR_COUNT * 6, 0);

    if (view.has_sun && view.sun[0] * view.axes[6] + view.sun[1] * view.axes[7] + view.sun[2] * view.axes[8] < 0.5f) {
        context->VSSetShader(gpu.vs_layer, nullptr, 0);
        context->PSSetShader(gpu.ps_sun, nullptr, 0);
        context->Draw(3, 0);
    }

    context->VSSetShaderResources(0, 1, &none);
    context->PSSetShaderResources(0, 1, &none);
    context->PSSetSamplers(0, 1, &previous);
    Free(previous);
    context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
}


// Jump gates and jumps.
//______________________________________________________________________
void Draw_Warps(ID3D11DeviceContext* context, const Picture& picture, bool feeds_glow) {

    if (!gpu.has_blasts || picture.warps.empty() || !Upload_Noise(context))
        return;
    ID3D11ShaderResourceView* old_view = nullptr;
    ID3D11SamplerState* old_sampler = nullptr;
    context->PSGetShaderResources(0, 1, &old_view);
    context->PSGetSamplers(0, 1, &old_sampler);
    context->PSSetShaderResources(0, 1, &gpu.noise);
    context->PSSetSamplers(0, 1, &gpu.noise_sampler);
    context->RSSetState(gpu.no_clip);
    context->IASetInputLayout(nullptr);
    context->PSSetShader(gpu.ps_warp, nullptr, 0);
    context->OMSetBlendState(gpu.blast_blend[feeds_glow], nullptr, 0xFFFFFFFF);
    for (const Flame& box : picture.warps) {
        context->VSSetShader(box.burner > 0.5f ? gpu.vs_flame : gpu.vs_blast, nullptr, 0);
        if (Fill_Buffer(context, gpu.flame_constants, &box, sizeof(box)))
            context->Draw(36, 0);
    }
    context->PSSetShaderResources(0, 1, &old_view);
    context->PSSetSamplers(0, 1, &old_sampler);
    Free(old_view);
    Free(old_sampler);
}


// Burning pieces, then fire and smoke, then splinters.
//______________________________________________________________________
void Draw_Blasts(ID3D11DeviceContext* context, const Picture& picture, bool feeds_glow) {

    if (!gpu.has_blasts || picture.blasts.empty() || !Upload_Noise(context))
        return;
    ID3D11ShaderResourceView* old_view = nullptr;
    ID3D11SamplerState* old_sampler = nullptr;
    context->PSGetShaderResources(0, 1, &old_view);
    context->PSGetSamplers(0, 1, &old_sampler);
    context->PSSetShaderResources(0, 1, &gpu.noise);
    context->PSSetSamplers(0, 1, &gpu.noise_sampler);
    context->RSSetState(gpu.no_clip);
    const auto draw_ribbons = [&](const std::vector<Trail>& ribbons, ID3D11PixelShader* shader) {
        context->IASetInputLayout(gpu.input);
        context->VSSetShader(gpu.vs_trail, nullptr, 0);
        context->PSSetShader(shader, nullptr, 0);
        context->OMSetBlendState(gpu.trail_blend[feeds_glow], nullptr, 0xFFFFFFFF);
        for (const Trail& ribbon : ribbons)
            if (Fill_Buffer(context, gpu.flame_constants, ribbon.to_screen, sizeof(ribbon.to_screen)))
                context->Draw(ribbon.count, ribbon.first);
    };
    draw_ribbons(picture.blast_smoke, gpu.ps_blast_smoke);

    context->IASetInputLayout(nullptr);
    context->VSSetShader(gpu.vs_blast, nullptr, 0);
    context->PSSetShader(gpu.ps_blast, nullptr, 0);
    context->OMSetBlendState(gpu.blast_blend[feeds_glow], nullptr, 0xFFFFFFFF);
    for (const Flame& box : picture.blasts)
        if (Fill_Buffer(context, gpu.flame_constants, &box, sizeof(box)))
            context->Draw(36, 0);

    draw_ribbons(picture.splinters, gpu.ps_trail);
    context->PSSetShaderResources(0, 1, &old_view);
    context->PSSetSamplers(0, 1, &old_sampler);
    Free(old_view);
    Free(old_sampler);
}


//______________________________________________________________________
void Draw_Engines(ID3D11DeviceContext* context, const Picture& picture, bool feeds_glow) {

    if (!gpu.has_engines || (picture.flames.empty() && picture.trails.empty() && picture.bolts.empty() && picture.flashes.empty() && picture.blasts.empty() && picture.warps.empty()))
        return;
    context->OMSetDepthStencilState(gpu.depth_read, 0);
    context->RSSetState(gpu.no_cull);

    const UINT stride = sizeof(Vertex), offset = 0;
    context->IASetInputLayout(gpu.input);
    context->IASetVertexBuffers(0, 1, &gpu.vertices, &stride, &offset);
    context->VSSetShader(gpu.vs_trail, nullptr, 0);
    context->PSSetShader(gpu.ps_trail, nullptr, 0);
    context->VSSetConstantBuffers(0, 1, &gpu.flame_constants);
    context->PSSetConstantBuffers(0, 1, &gpu.flame_constants);
    context->OMSetBlendState(gpu.trail_blend[feeds_glow], nullptr, 0xFFFFFFFF);
    for (bool is_smoke : { false, true }) {
        if (is_smoke)
            context->PSSetShader(gpu.ps_smoke, nullptr, 0);
        for (const Trail& trail : picture.trails)
            if (trail.is_smoke == is_smoke && Fill_Buffer(context, gpu.flame_constants, trail.to_screen, sizeof(trail.to_screen)))
                context->Draw(trail.count, trail.first);
    }
    Draw_Warps(context, picture, feeds_glow);
    Draw_Blasts(context, picture, feeds_glow);

    context->RSSetState(gpu.no_clip);
    context->IASetInputLayout(nullptr);
    context->VSSetShader(gpu.vs_flame, nullptr, 0);
    context->OMSetBlendState(gpu.flame_blend[feeds_glow], nullptr, 0xFFFFFFFF);
    const std::pair<ID3D11PixelShader*, const std::vector<Flame>*> boxes[]{ { gpu.ps_flame, &picture.flames }, { gpu.ps_bolt, &picture.bolts }, { gpu.ps_flash, &picture.flashes } };
    for (const auto& kind : boxes) {
        context->PSSetShader(kind.first, nullptr, 0);
        for (const Flame& flame : *kind.second)
            if (Fill_Buffer(context, gpu.flame_constants, &flame, sizeof(flame)))
                context->Draw(36, 0);
    }
    context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
}


//_____________________________________________________________________________________________________________________
bool Render(ID3D11DeviceContext* context, ID3D11RenderTargetView* target, ID3D11Texture2D* target_texture,
    ID3D11ShaderResourceView* palette, const Picture& picture, const Sky_View& sky_view, const SPACE3D_LAYERS& layers) {

    const UINT width = picture.width, height = picture.height;
    // Without a distant scene, the picture before the main scene is the bottom layer.
    const BYTE* bottom = picture.has_distant ? picture.step[0].data() : picture.step[2].data();
    // With the new sky and sun nothing is left to show of it, but the sun the game itself drew.
    std::vector<BYTE> empty;
    if (picture.has_distant && gpu.has_sky && sky_view.is_set && sky_view.has_sun && sky.key) {
        empty.resize((size_t)width * height);
        bottom = empty.data();
    }
    if (!Upload_Layer(context, 0, bottom, nullptr, width, height) ||
        !Upload_Layer(context, 2, layers.scene, picture.step[3].data(), width, height) ||
        !Upload_Layer(context, 3, layers.hud, nullptr, layers.hud_units, 480))
        return false;
    if (layers.glass && !Upload_Layer(context, GLASS_LAYER, (const BYTE*)layers.glass, nullptr, layers.glass_units, 480, DXGI_FORMAT_R8G8B8A8_UNORM))
        return false;
    if (picture.has_distant && !Upload_Layer(context, 1, picture.step[2].data(), picture.step[1].data(), width, height))
        return false;

    if (!picture.vertices.empty()) {
        if (gpu.vertex_capacity < picture.vertices.size()) {
            Free(gpu.vertices);
            gpu.vertex_capacity = (UINT)picture.vertices.size() * 3 / 2;
            if (!Create_Buffer(gpu.vertex_capacity * sizeof(Vertex), D3D11_BIND_VERTEX_BUFFER, &gpu.vertices)) {
                gpu.vertex_capacity = 0;
                return false;
            }
        }
        if (!Fill_Buffer(context, gpu.vertices, picture.vertices.data(), picture.vertices.size() * sizeof(Vertex)))
            return false;
    }

    const D3D11_VIEWPORT viewport{ 0.0f, 0.0f, (float)gpu.target.Width, (float)gpu.target.Height, 0.0f, 1.0f };
    Upload_Planets();
    context->RSSetViewports(1, &viewport);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->PSSetShaderResources(2, 1, &palette);
    context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
    context->OMSetRenderTargets(1, &gpu.colour_view, gpu.depth_view);

    if (modern && gpu.has_modern && picture.lens.scale[0] != 0.0f && Fill_Point_Lights(context, picture)) {
        const std::vector<Shadow_Place> shadows = Place_Shadows(picture);
        Draw_Shadows(context, picture, shadows);

        context->RSSetViewports(1, &viewport);
        context->OMSetRenderTargets(1, &gpu.colour_view, gpu.depth_view);
        context->PSSetShaderResources(3, 1, &gpu.shadow_view);
        context->PSSetSamplers(0, 3, gpu.samplers);
        Upload_Surfaces();
        context->ClearDepthStencilView(gpu.depth_view, D3D11_CLEAR_DEPTH, 0.0f, 0);
        Draw_Layer(context, 0, true, 0, (float)gpu.target.Width, true);
        Draw_Sky(context, sky_view);
        if (picture.has_distant) {
            Draw_Models(context, picture, false, &shadows);
            Draw_Planets(context, picture);
            Draw_Layer(context, 1, false, 0, (float)gpu.target.Width, true);
            context->ClearDepthStencilView(gpu.depth_view, D3D11_CLEAR_DEPTH, 0.0f, 0);
        }
        Draw_Models(context, picture, true, &shadows, false, true);
        Draw_Occlusion(context, picture);
        context->OMSetRenderTargets(1, &gpu.colour_view, gpu.depth_view);
        Draw_Models(context, picture, true, &shadows, true, false);
        Draw_Engines(context, picture, true);

        context->OMSetRenderTargets(0, nullptr, nullptr);
        context->ResolveSubresource(gpu.resolved, 0, gpu.colour, 0, gpu.target.Format);
        Draw_Glow(context, picture, target);
        context->RSSetViewports(1, &viewport);
        Draw_Glare(context, picture, sky_view, target);
        Draw_Layer(context, 2, false, 0, (float)gpu.target.Width);
        Draw_Hud(context, layers, width);
        return true;
    }

    context->ClearDepthStencilView(gpu.depth_view, D3D11_CLEAR_DEPTH, 0.0f, 0);
    Draw_Layer(context, 0, true, 0, (float)gpu.target.Width);
    Draw_Sky(context, sky_view);
    if (picture.has_distant) {
        Draw_Models(context, picture, false);
        Draw_Planets(context, picture);
        Draw_Layer(context, 1, false, 0, (float)gpu.target.Width);
        context->ClearDepthStencilView(gpu.depth_view, D3D11_CLEAR_DEPTH, 0.0f, 0);
    }
    Draw_Models(context, picture, true);
    Draw_Engines(context, picture, false);

    context->OMSetRenderTargets(1, &target, nullptr);
    context->ResolveSubresource(target_texture, 0, gpu.colour, 0, gpu.target.Format);
    Draw_Glare(context, picture, sky_view, target);
    Draw_Layer(context, 2, false, 0, (float)gpu.target.Width);
    Draw_Hud(context, layers, width);
    return true;
}

//_____________________________
void Destroy_Device_Objects() {

    for (auto& image : images)
        Free(image.second.view);
    for (auto& item : surfaces)
        Let_Go(item.second);
    for (int i = 0; i <= GLASS_LAYER; i++) {
        Free(gpu.layer_view[i]);
        Free(gpu.layer[i]);
    }
    Free(gpu.state);
    Free(gpu.vs_model);
    Free(gpu.ps_model);
    Free(gpu.vs_layer);
    Free(gpu.ps_layer);
    Free(gpu.ps_glass);
    Free(gpu.glass_blend);
    Free(gpu.input);
    Free(gpu.constants);
    Free(gpu.layer_constants);
    Free(gpu.vertices);
    Free(gpu.cull[0]);
    Free(gpu.cull[1]);
    Free(gpu.no_cull);
    Free(gpu.depth_on);
    Free(gpu.depth_off);
    Free_Pictures();
    Free(gpu.vs_flame);
    Free(gpu.ps_flame);
    Free(gpu.vs_trail);
    Free(gpu.ps_trail);
    Free(gpu.ps_planet);
    Free(gpu.planet_constants);
    Free(gpu.planet_blend);
    Free(gpu.planet_sampler);
    for (Planet_Maps& maps : planet_maps)
        Let_Go(maps);
    Free(gpu.ps_bolt);
    Free(gpu.ps_flash);
    Free(gpu.ps_smoke);
    Free(gpu.vs_blast);
    Free(gpu.ps_blast);
    Free(gpu.ps_blast_smoke);
    Free(gpu.ps_warp);
    Free(gpu.bend_constants);
    Free(gpu.blast_blend[0]);
    Free(gpu.blast_blend[1]);
    Free(gpu.noise_sampler);
    Free(gpu.noise);
    Free(gpu.flame_constants);
    for (int i = 0; i < 2; i++) {
        Free(gpu.flame_blend[i]);
        Free(gpu.trail_blend[i]);
    }
    Free(gpu.depth_read);
    Free(gpu.no_clip);
    Free(gpu.ps_sky_bake);
    Free(gpu.ps_sky);
    Free(gpu.vs_star);
    Free(gpu.ps_star);
    Free(gpu.ps_sun);
    Free(gpu.ps_glare);
    Free(gpu.sky_constants);
    Free(gpu.sky_sampler);
    Free(gpu.sky_blend);
    for (auto& side : gpu.sky_side)
        Free(side);
    Free(gpu.sky_view);
    Free(gpu.vs_shadow);
    Free(gpu.ps_modern);
    Free(gpu.ps_surface);
    Free(gpu.ps_occlusion);
    Free(gpu.ps_darken);
    Free(gpu.ps_shrink);
    Free(gpu.ps_grow);
    Free(gpu.ps_finish);
    Free(gpu.scene_constants);
    Free(gpu.screen_constants);
    Free(gpu.samplers[0]);
    Free(gpu.samplers[1]);
    Free(gpu.samplers[2]);
    Free(gpu.multiply);
    Free(gpu.add);
    Free(gpu.shadow_view);
    Free(gpu.shadow_depth);
    Free(gpu.shadow);
    gpu = Gpu{};
}

} // namespace


//____________________________________________________________________________________________________________________
void Space3D_Scene_Begin(SPACE3D_PICTURE which, bool is_main, const BYTE* scene, UINT width, UINT height) {

    Picture& picture = pictures[which];
    if (!is_main || picture.has_main || picture.width != width || picture.height != height) {
        picture.Clear();
        picture.width = width;
        picture.height = height;
        if (which == SPACE3D_NORMAL)
            if (++frame_number % 256 == 0)
                Let_Go_Of_Images(KEPT_FRAMES);
    }
    current = &picture;
    current_is_main = is_main;
    picture.step[is_main ? 2 : 0].assign(scene, scene + width * height);
}


//___________________________________________
void Space3D_Scene_End(const BYTE* scene) {

    if (!current)
        return;
    current->step[current_is_main ? 3 : 1].assign(scene, scene + current->width * current->height);
    (current_is_main ? current->has_main : current->has_distant) = true;
    current = nullptr;
}


// Works out the camera's lens from a model's two matrices.
//____________________________________________________________________________________________________
static void Find_Lens(const SPACE3D_VIEW& view) {

    if (current->has_lens)
        return;
    const float* m = view.model_to_view;
    const float* s = view.model_to_screen;
    int best[3]{};
    for (int row = 1; row < 3; row++)
        for (int k = 0; k < 3; k++)
            if (fabsf(m[row * 3 + k]) > fabsf(m[best[k] * 3 + k]))
                best[k] = row;
    if (!m[best[0] * 3] || !m[best[1] * 3 + 1] || !m[best[2] * 3 + 2])
        return;
    Lens& lens = current->lens;
    lens.scale[0] = s[best[0] * 4] / m[best[0] * 3];
    lens.scale[1] = s[best[1] * 4 + 1] / m[best[1] * 3 + 1];
    lens.depth_a = s[best[2] * 4 + 2] / m[best[2] * 3 + 2];
    lens.depth_b = s[14] - lens.depth_a * m[11];
    current->has_lens = fabsf(lens.scale[0]) > 0.001f && fabsf(lens.scale[1]) > 0.001f;
    lens = last_lens = current->has_lens ? lens : last_lens;
}


//____________________________________________________________________________________________________
void Space3D_Add_Model(const BYTE* model, const BYTE* model_material, const SPACE3D_VIEW& view, bool is_part) {

    if (!current || !model)
        return;
    const BYTE* vertices = Read<const BYTE*>(model, MODEL_VERTICES);
    const BYTE* group = Read<const BYTE*>(model, MODEL_GROUPS);
    const UINT vertex_count = Read<WORD>(model, MODEL_VERTEX_COUNT);
    if (!vertices || !group)
        return;

    Constants base{};
    memcpy(base.to_screen, view.model_to_screen, sizeof(base.to_screen));
    const float* m = view.model_to_view;
    for (int row = 0; row < 4; row++)
        memcpy(base.to_view[row], m + row * 3, 12);
    base.light_count = Read_Lights(view, base.lights);
    const bool mirrored = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]) < 0.0f;

    if (current_is_main)
        Find_Lens(view);
    const UINT first_draw = (UINT)current->draws.size();

    for (UINT g = Read<WORD>(model, MODEL_GROUP_COUNT); g > 0; g--, group += GROUP_SIZE) {
        const BYTE* material = Read<const BYTE*>(group, 0);
        const BYTE* face = Read<const BYTE*>(group, 4);
        const UINT face_count = Read<WORD>(group, 8);
        if (!material)
            material = model_material ? model_material : view.default_material;
        if (!material || !face || !face_count || !Has_Room(face_count * 3))
            continue;

        Draw draw{};
        draw.constants = base;
        Constants& c = draw.constants;
        const BYTE* map = Read<const BYTE*>(material, MATERIAL_COLOUR_MAP);
        const BYTE* shade = Read<const BYTE*>(material, MATERIAL_SHADE_TABLE);
        const UINT flags = Read<UINT>(material, MATERIAL_FLAGS);
        draw.texture = Get_Image(map);
        draw.shade = Get_Image(shade);
        memcpy(c.surface, material + MATERIAL_SURFACE, sizeof(c.surface));
        c.has_texture = draw.texture != 0;
        c.has_shade = draw.shade != 0;
        c.is_lit = flags & MATERIAL_LIT;
        if (c.has_texture) {
            c.texture_size[0] = Read<WORD>(map, MAP_WIDTH);
            c.texture_size[1] = Read<WORD>(map, MAP_HEIGHT);
        }
        if (c.has_shade && c.has_texture) {
            c.shade_range = (float)Read<WORD>(shade, MAP_HEIGHT) - 1.0f;
            c.shade_base = c.is_lit ? 0.0f : material[MATERIAL_INDEX_BASE];
        }
        else {
            c.shade_base = material[MATERIAL_INDEX_BASE];
            c.shade_range = material[MATERIAL_INDEX_RANGE];
        }
        for (int i = 0; i < 3; i++) {
            c.map_u[i] = Read<float>(material, MATERIAL_MAP_TRANSFORM + i * 8);
            c.map_v[i] = Read<float>(material, MATERIAL_MAP_TRANSFORM + i * 8 + 4);
        }

        draw.two_sided = (flags & (MATERIAL_TWO_SIDED | MATERIAL_ALWAYS_VISIBLE)) != 0;
        draw.mirrored = mirrored;
        draw.is_main = current_is_main;
        draw.first = (UINT)current->vertices.size();
        for (UINT f = 0; f < face_count; f++, face += FACE_SIZE) {
            WORD corners[3];
            memcpy(corners, face, sizeof(corners));
            if (corners[0] >= vertex_count || corners[1] >= vertex_count || corners[2] >= vertex_count)
                continue;
            for (WORD corner : corners) {
                const BYTE* from = vertices + corner * VERTEX_SIZE;
                Vertex to;
                memcpy(to.position, from, sizeof(to.position));
                memcpy(to.uv, from + VERTEX_UV, sizeof(to.uv));
                memcpy(to.normal, from + VERTEX_NORMAL, sizeof(to.normal));
                current->vertices.push_back(to);
            }
        }
        draw.count = (UINT)current->vertices.size() - draw.first;
        if (draw.count)
            current->draws.push_back(draw);
    }

    const UINT main_light = Main_Light(base);
    if (!current_is_main || current->draws.size() == first_draw || main_light == MAX_LIGHTS)
        return;
    // A ball around the model, in view.
    float low[3], high[3];
    for (UINT i = 0; i < vertex_count; i++) {
        float p[3];
        memcpy(p, vertices + i * VERTEX_SIZE, sizeof(p));
        for (int k = 0; k < 3; k++) {
            low[k] = i ? min(low[k], p[k]) : p[k];
            high[k] = i ? max(high[k], p[k]) : p[k];
        }
    }
    Ship ship{};
    float middle[3], largest = 0.0f;
    for (int k = 0; k < 3; k++) {
        middle[k] = (low[k] + high[k]) * 0.5f;
        largest = max(largest, sqrtf(m[k * 3] * m[k * 3] + m[k * 3 + 1] * m[k * 3 + 1] + m[k * 3 + 2] * m[k * 3 + 2]));
    }
    for (UINT i = 0; i < vertex_count; i++) {
        float p[3], sum = 0.0f;
        memcpy(p, vertices + i * VERTEX_SIZE, sizeof(p));
        for (int k = 0; k < 3; k++)
            sum += (p[k] - middle[k]) * (p[k] - middle[k]);
        ship.radius = max(ship.radius, sqrtf(sum));
    }
    ship.radius *= largest;
    const float* light = base.lights[main_light].direction;
    const float length = sqrtf(light[0] * light[0] + light[1] * light[1] + light[2] * light[2]);
    if (!(ship.radius > 0.0f) || !(length > 0.0f))
        return;
    for (int k = 0; k < 3; k++) {
        ship.centre[k] = middle[0] * m[k] + middle[1] * m[3 + k] + middle[2] * m[6 + k] + m[9 + k];
        ship.to_light[k] = light[k] / length;
    }
    if (is_part) {
        // Unless the model before it was left out.
        if (current->ships.empty() || current->ships.back().last_draw != first_draw)
            return;
        Ship& whole = current->ships.back();
        float distance = 0.0f;
        for (int k = 0; k < 3; k++)
            distance += (ship.centre[k] - whole.centre[k]) * (ship.centre[k] - whole.centre[k]);
        whole.radius = max(whole.radius, sqrtf(distance) + ship.radius);
        whole.last_draw = (UINT)current->draws.size();
        return;
    }
    ship.first_draw = first_draw;
    ship.last_draw = (UINT)current->draws.size();
    current->ships.push_back(ship);
}


//____________________________________________________________________________________________________
void Space3D_Add_Sprite(int number, const BYTE* pixels, UINT width, UINT height, float left, float top, const float to_screen[16], float light) {

    if (!current || !pixels || !width || !height || !Has_Room(6))
        return;
    // The game's pictures never change, so the number is enough to find them again.
    const uint64_t key = 0x5350524954450000ull | (WORD)number;
    Image& image = images[key];
    image.last_used = frame_number;
    if (image.pixels.empty()) {
        image.width = width;
        image.height = height;
        image.pixels.assign(pixels, pixels + width * height);
    }

    Draw draw{};
    Constants& c = draw.constants;
    memcpy(c.to_screen, to_screen, sizeof(c.to_screen));
    c.has_texture = 1;
    c.texture_size[0] = (float)width;
    c.texture_size[1] = (float)height;
    c.map_u[0] = c.map_v[1] = 1.0f;
    draw.texture = key;
    draw.two_sided = true;
    draw.is_sprite = true;
    draw.is_main = current_is_main;
    if (light > 0.0f && current_is_main && to_screen[15] > 0.0f) {
        const float size = sqrtf(to_screen[0] * to_screen[0] + to_screen[4] * to_screen[4]) * width;
        current->points.push_back({ { to_screen[12], to_screen[13], to_screen[15] }, size * 2.5f, { light, light * 0.62f, light * 0.28f } });
    }
    draw.first = (UINT)current->vertices.size();
    draw.count = 6;
    for (int corner : { 0, 1, 2, 2, 1, 3 }) {
        Vertex to{};
        to.uv[0] = (float)(corner & 1);
        to.uv[1] = (float)(corner >> 1);
        to.position[0] = left + to.uv[0] * width;
        to.position[1] = top - to.uv[1] * height;
        to.normal[2] = 1.0f;
        current->vertices.push_back(to);
    }
    current->draws.push_back(draw);
}


// The camera in a model's own axes. The matrix may mirror, but its axes stay at right angles.
//____________________________________________________________________________________________________
void Space3D_Eye(const float* model_to_view, float eye[3]) {

    for (int row = 0; row < 3; row++) {
        const float* axis = model_to_view + row * 3;
        const float* at = model_to_view + 9;
        const float size = axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2];
        eye[row] = size > 0.0f ? -(axis[0] * at[0] + axis[1] * at[1] + axis[2] * at[2]) / size : 0.0f;
    }
}


// How much of the model's space half the screen's width covers at a point.
//____________________________________________________________________________________________________
static float Half_Screen_At(const float s[16], const float place[3]) {

    const float w = place[0] * s[3] + place[1] * s[7] + place[2] * s[11] + s[15];
    const float across = sqrtf(s[0] * s[0] + s[4] * s[4] + s[8] * s[8]);
    return across > 0.0f ? max(w, 0.0f) / across : 0.0f;
}


//____________________________________________________________________________________________________
static float Seconds() {

    static LARGE_INTEGER rate{};
    if (!rate.QuadPart)
        QueryPerformanceFrequency(&rate);
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (float)(now.QuadPart % (rate.QuadPart * 600)) / (float)rate.QuadPart;
}


// What one pixel covers at a place in a model's axes.
//____________________________________________________________________________________________________
static float Pixel_At(const float s[16], const float place[3]) {
    return Half_Screen_At(s, place) * 2.0f / max((float)current->width, 640.0f);
}


// "reach" in model units.
//____________________________________________________________________________________________________
static bool Add_Light(const float s[16], const float place[3], float reach, const float colour[3], float strength) {

    const float half_screen = Half_Screen_At(s, place);
    const float w = place[0] * s[3] + place[1] * s[7] + place[2] * s[11] + s[15];
    if (!(w > 1.0f) || !(half_screen > 0.0f) || !(strength > 0.02f))
        return false;
    current->points.push_back({ { place[0] * s[0] + place[1] * s[4] + place[2] * s[8] + s[12], place[0] * s[1] + place[1] * s[5] + place[2] * s[9] + s[13], w },
        reach * w / half_screen, { colour[0] * strength, colour[1] * strength, colour[2] * strength } });
    return true;
}


//____________________________________________________________________________________________________
void Space3D_Set_Planets(const std::vector<SPACE3D_PLANET_FILES>& files) {

    for (Planet_Maps& maps : planet_maps)
        Let_Go(maps);
    planet_maps.assign(files.size(), {});
    for (size_t i = 0; i < files.size(); i++)
        for (int k = 0; k < SURFACE_MAPS; k++)
            planet_maps[i].path[k] = files[i].path[k];
}


//____________________________________________________________________________________________________
bool Space3D_Add_Planet(const SPACE3D_VIEW& view, const SPACE3D_PLANET& from) {

    if (!current || current_is_main || from.number < 0 || (size_t)from.number >= planet_maps.size() || planet_maps[from.number].path[0].empty())
        return false;
    Planet_Maps& maps = planet_maps[from.number];
    static const float middle[3]{};
    const float half_screen = Half_Screen_At(view.model_to_screen, middle);
    maps.last_used = frame_number;
    if (!Is_Ready(maps)) {
        // The old model does until the pictures are there, and for a planet which is only a dot.
        if (!maps.files && half_screen > 0.0f && PLANET_RADIUS / half_screen * current->width * 0.5f > 4.0f) {
            Planet_Maps* oldest = nullptr;
            int count = 0;
            for (Planet_Maps& other : planet_maps)
                if (other.files) {
                    count++;
                    if (frame_number - other.last_used > 60 && (!oldest || other.last_used < oldest->last_used))
                        oldest = &other;
                }
            if (count >= MAX_PLANET_MAPS) {
                if (!oldest)
                    return false;
                Let_Go(*oldest);
            }
            maps.files = std::make_shared<SURFACE_FILES>();
            for (int k = 0; k < SURFACE_MAPS; k++)
                maps.files->path[k] = maps.path[k];
            SurfaceMaps_Read({ maps.files });
        }
        return false;
    }

    Find_Lens(view);
    Planet_Draw draw{};
    Planet& planet = draw.constants;
    draw.maps = from.number;
    memcpy(planet.to_screen, view.model_to_screen, sizeof(planet.to_screen));
    Space3D_Eye(view.model_to_view, planet.eye);
    planet.size[0] = PLANET_RADIUS;
    planet.size[1] = 0.045f;
    planet.cloud_turn = from.cloud_turn;
    planet.glow_by_day = from.glow_by_day;
    planet.air_height = from.air_height;
    planet.air_strength = from.air_strength;
    memcpy(planet.air, from.air, sizeof(planet.air));
    memcpy(planet.cloud_colour, from.cloud_colour, sizeof(planet.cloud_colour));
    const float length = sqrtf(from.light[0] * from.light[0] + from.light[1] * from.light[1] + from.light[2] * from.light[2]);
    for (int k = 0; k < 3; k++) {
        planet.light[k] = length > 0.0f ? from.light[k] / length : 0.0f;
        planet.box_high[k] = PLANET_RADIUS + from.air_height * 6.0f;
        planet.box_low[k] = -planet.box_high[k];
    }
    current->planets.push_back(draw);
    return true;
}


//____________________________________________________________________________________________________
bool Space3D_Is_Main() {
    return current && current_is_main;
}


//____________________________________________________________________________________________________
void Space3D_Add_Bolt(const float model_to_screen[16], const float eye[3], const SPACE3D_BOLT& bolt, float seed, bool gives_light) {

    if (!current || !current_is_main)
        return;
    static const float middle[3]{};
    Flame box{};
    memcpy(box.to_screen, model_to_screen, sizeof(box.to_screen));
    memcpy(box.eye, eye, sizeof(box.eye));
    memcpy(box.tint, bolt.tint, sizeof(box.tint));
    box.time = Seconds();
    box.size[0] = bolt.radius;
    box.size[1] = bolt.half;
    box.thrust = bolt.gap;
    box.burner = bolt.style;
    box.seed = seed;
    box.pad0 = 1.0f;
    const float edge = bolt.radius * 8.0f + Pixel_At(model_to_screen, middle) * 3.0f;
    const float reach[3]{ edge, edge + bolt.gap, edge + bolt.half };
    for (int i = 0; i < 3; i++) {
        box.box_low[i] = -reach[i];
        box.box_high[i] = reach[i];
    }
    current->bolts.push_back(box);
    if (gives_light && current->bolt_lights < 3 && Add_Light(model_to_screen, middle, 3.0f, bolt.tint, 0.55f))
        current->bolt_lights++;
}


//____________________________________________________________________________________________________
void Space3D_Add_Flash(const float model_to_screen[16], const float eye[3], const SPACE3D_FLASH& flash) {

    const float* out = flash.out;
    const float length = sqrtf(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
    if (!current || !current_is_main || flash.age < 0.0f || flash.age >= 1.0f || !(length > 0.0f))
        return;
    float axes[3][3];
    for (int k = 0; k < 3; k++)
        axes[2][k] = out[k] / length;
    const float* z = axes[2];
    const float helper[3]{ fabsf(z[1]) < 0.9f ? 0.0f : 1.0f, fabsf(z[1]) < 0.9f ? 1.0f : 0.0f, 0.0f };
    float side = 0.0f;
    for (int k = 0; k < 3; k++) {
        axes[0][k] = helper[(k + 1) % 3] * z[(k + 2) % 3] - helper[(k + 2) % 3] * z[(k + 1) % 3];
        side += axes[0][k] * axes[0][k];
    }
    for (int k = 0; k < 3; k++)
        axes[0][k] /= sqrtf(side);
    for (int k = 0; k < 3; k++)
        axes[1][k] = z[(k + 1) % 3] * axes[0][(k + 2) % 3] - z[(k + 2) % 3] * axes[0][(k + 1) % 3];

    const float* s = model_to_screen;
    Flame box{};
    for (int column = 0; column < 4; column++) {
        for (int row = 0; row < 3; row++)
            box.to_screen[row * 4 + column] = axes[row][0] * s[column] + axes[row][1] * s[4 + column] + axes[row][2] * s[8 + column];
        box.to_screen[12 + column] = flash.place[0] * s[column] + flash.place[1] * s[4 + column] + flash.place[2] * s[8 + column] + s[12 + column];
    }
    for (int row = 0; row < 3; row++)
        for (int k = 0; k < 3; k++)
            box.eye[row] += (eye[k] - flash.place[k]) * axes[row][k];
    memcpy(box.tint, flash.tint, sizeof(box.tint));
    const float pixel = Pixel_At(s, flash.place);
    const float radius = max(flash.radius, pixel * 6.0f);
    // One depth for the whole flash, that of its nearest point. The sides of the box reach back behind what was hit,
    // which would cut the flash off along the box's edge.
    float* m = box.to_screen;
    const float steep = m[3] * m[3] + m[7] * m[7] + m[11] * m[11];
    if (steep > 0.0f) {
        const float a = (m[2] * m[3] + m[6] * m[7] + m[10] * m[11]) / steep, b = m[14] - a * m[15];
        const float depth = a + b / max(m[15] - radius * sqrtf(steep), 1.0f);
        for (int row = 0; row < 4; row++)
            m[row * 4 + 2] = m[row * 4 + 3] * depth;
    }
    box.time = Seconds();
    box.size[0] = radius;
    box.thrust = flash.age;
    box.burner = (float)flash.style;
    box.seed = flash.seed;
    box.pad0 = 1.0f;
    for (int i = 0; i < 3; i++) {
        box.box_high[i] = radius + pixel * 3.0f;
        box.box_low[i] = -box.box_high[i];
    }
    current->flashes.push_back(box);

    static const float fire[3]{ 1.0f, 0.6f, 0.3f };
    const float left = 1.0f - flash.age;
    const float lamp[3]{ flash.place[0] + z[0] * flash.radius * 0.3f, flash.place[1] + z[1] * flash.radius * 0.3f, flash.place[2] + z[2] * flash.radius * 0.3f };
    Add_Light(s, lamp, flash.radius * 2.5f, flash.style == SPACE3D_FLASH_SHIELD ? flash.tint : fire, 1.3f * left * left);
}


//____________________________________________________________________________________________________
void Space3D_Add_Flame(const SPACE3D_FLAME& from) {

    if (!current || !current_is_main || !(from.size[0] > 0.0f) || !(from.size[1] > 0.0f))
        return;
    Flame flame{};
    const float* s = from.model_to_screen;
    memcpy(flame.to_screen, s, sizeof(flame.to_screen));
    for (int i = 0; i < 4; i++)
        flame.to_screen[12 + i] += from.place[0] * s[i] + from.place[1] * s[4 + i] + from.place[2] * s[8 + i];
    for (int i = 0; i < 3; i++) {
        flame.eye[i] = from.eye[i] - from.place[i];
        flame.tint[i] = from.tint[i];
    }
    flame.time = Seconds();
    flame.size[0] = from.size[0];
    flame.size[1] = from.size[1];
    flame.thrust = from.thrust;
    flame.burner = from.burner;
    flame.seed = from.seed;

    // The shader draws a far engine at least about two pixels wide, so the box has to hold that.
    const float half_screen = Half_Screen_At(s, from.place);
    const float width = sqrtf(from.size[0] * from.size[1]);
    const float pixel = half_screen * 2.0f / max((float)current->width, 640.0f);
    if (!from.is_main && width < pixel * 3.0f)
        return;
    for (int i = 0; i < 2; i++) {
        flame.box_high[i] = from.size[i] * 0.9f + pixel * 3.0f;
        flame.box_low[i] = -flame.box_high[i];
    }
    flame.box_low[2] = -pixel;
    flame.box_high[2] = width * (0.9f + 2.2f * from.thrust + 4.0f * from.burner) * 1.06f + pixel * 2.0f;
    current->flames.push_back(flame);

    // The flame lights the hull around it.
    const float light = 0.35f * from.thrust + 1.25f * from.burner;
    const float reach = width * (3.0f + 7.0f * from.burner);
    const float back = width * (0.6f + 1.4f * from.burner);
    const float w = flame.to_screen[15] + back * flame.to_screen[11];
    if (from.is_main && light > 0.05f && w > 1.0f && half_screen > 0.0f)
        current->points.push_back({ { flame.to_screen[12] + back * flame.to_screen[8], flame.to_screen[13] + back * flame.to_screen[9], w },
            reach * w / half_screen, { light, light * 0.5f, light * 0.18f } });
}


// A streak through the points, turned to the camera everywhere.
//____________________________________________________________________________________________________
static void Add_Ribbon(const float model_to_screen[16], const float eye[3], const SPACE3D_TRAIL_POINT* points, int count, const float tint[3], bool is_smoke) {

    if (!current || !current_is_main || count < 2 || !Has_Room(count * 6))
        return;
    Trail trail{};
    memcpy(trail.to_screen, model_to_screen, sizeof(trail.to_screen));
    trail.first = (UINT)current->vertices.size();
    trail.is_smoke = is_smoke;

    Vertex left[2], right[2];
    for (int i = 0; i < count; i++) {
        const float* at = points[i].place;
        const float* from = points[max(i - 1, 0)].place;
        const float* to = points[min(i + 1, count - 1)].place;
        const float along[3]{ to[0] - from[0], to[1] - from[1], to[2] - from[2] };
        const float ray[3]{ at[0] - eye[0], at[1] - eye[1], at[2] - eye[2] };
        float side[3]{ along[1] * ray[2] - along[2] * ray[1], along[2] * ray[0] - along[0] * ray[2], along[0] * ray[1] - along[1] * ray[0] };
        const float size = sqrtf(side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
        // Never thinner than about four soft pixels at 2560 across.
        const float half = max(points[i].width * 0.5f, Half_Screen_At(model_to_screen, at) * 0.0016f);
        left[1] = Vertex{};
        left[1].uv[0] = -1.0f;
        // Thins out close to the camera, which may fly inside it.
        const float distance = sqrtf(ray[0] * ray[0] + ray[1] * ray[1] + ray[2] * ray[2]);
        left[1].uv[1] = points[i].strength * min(distance / max(points[i].width * 20.0f, 0.001f), 1.0f);
        right[1] = left[1];
        right[1].uv[0] = 1.0f;
        for (int k = 0; k < 3; k++) {
            const float step = size > 0.0f ? side[k] / size * half : 0.0f;
            left[1].position[k] = at[k] - step;
            right[1].position[k] = at[k] + step;
            left[1].normal[k] = right[1].normal[k] = tint[k];
        }
        if (is_smoke) {
            left[1].normal[0] = right[1].normal[0] = points[i].along;
            left[1].normal[1] = right[1].normal[1] = points[i].age;
        }
        if (i)
            for (const Vertex& vertex : { left[0], right[0], left[1], left[1], right[0], right[1] })
                current->vertices.push_back(vertex);
        left[0] = left[1];
        right[0] = right[1];
    }
    trail.count = (UINT)current->vertices.size() - trail.first;
    current->trails.push_back(trail);
}


//____________________________________________________________________________________________________
void Space3D_Add_Trail(const float model_to_screen[16], const float eye[3], const SPACE3D_TRAIL_POINT* points, int count, const float tint[3]) {
    Add_Ribbon(model_to_screen, eye, points, count, tint, false);
}


//____________________________________________________________________________________________________
void Space3D_Add_Smoke(const float to_screen[16], const float eye[3], const SPACE3D_TRAIL_POINT* points, int count, float seed) {
    const float numbers[3]{ 0.0f, 0.0f, seed };
    Add_Ribbon(to_screen, eye, points, count, numbers, true);
}


//____________________________________________________________________________________________________
static Trail Add_Corners(const float to_screen[16], const float centre[3], const std::vector<float>& from) {

    Trail trail{};
    memcpy(trail.to_screen, to_screen, sizeof(trail.to_screen));
    trail.first = (UINT)current->vertices.size();
    if (!Has_Room(from.size() / 8))
        return trail;
    for (size_t i = 0; i + 8 <= from.size(); i += 8)
        current->vertices.push_back({ { from[i] + centre[0], from[i + 1] + centre[1], from[i + 2] + centre[2] }, { from[i + 3], from[i + 4] }, { from[i + 5], from[i + 6], from[i + 7] } });
    trail.count = (UINT)current->vertices.size() - trail.first;
    return trail;
}


//____________________________________________________________________________________________________
void Space3D_Add_Warp(const float to_screen[16], const float eye[3], const SPACE3D_WARP& warp) {

    if (!current || !current_is_main || !(warp.radius > 0.0f) || warp.age < 0.0f || warp.age > SPACE3D_WARP_LIFE)
        return;
    const float* s = to_screen;
    Flame box{};
    memcpy(box.to_screen, s, sizeof(box.to_screen));
    for (int k = 0; k < 4; k++)
        box.to_screen[12 + k] += warp.place[0] * s[k] + warp.place[1] * s[4 + k] + warp.place[2] * s[8 + k];
    for (int k = 0; k < 3; k++) {
        box.eye[k] = eye[k] - warp.place[k];
        box.box_high[k] = warp.radius * 24.0f;
        box.box_low[k] = -box.box_high[k];
    }
    box.time = warp.age;
    box.size[0] = warp.radius;
    box.seed = warp.seed;
    box.pad0 = 1.0f;
    memcpy(box.tint, warp.along, sizeof(box.tint));
    current->warps.push_back(box);

    const float left = 1.0f - warp.age / SPACE3D_WARP_LIFE;
    const float blue[3]{ 0.45f * left * left, 0.70f * left * left, 1.1f * left * left };
    Add_Light(to_screen, warp.place, warp.radius * 14.0f, blue, 1.0f);

    const float* m = box.to_screen;
    if (m[15] > warp.radius * 0.5f) {
        const float across = sqrtf(s[0] * s[0] + s[4] * s[4] + s[8] * s[8]) / m[15] * 0.5f * warp.radius;
        const float run = 1.0f - left;
        const float strength = min(across * 0.4f * left * left, 0.03f);
        if (strength * current->width > 0.3f)
            current->bends.push_back({ m[12] / m[15] * 0.5f + 0.5f, 0.5f - m[13] / m[15] * 0.5f, across * (0.4f + 3.2f * (1.0f - (1.0f - run) * (1.0f - run))), strength });
    }
}


//____________________________________________________________________________________________________
void Space3D_Add_Gate(const SPACE3D_VIEW& view, float radius, float time) {

    if (!current || !current_is_main)
        return;
    Flame box{};
    memcpy(box.to_screen, view.model_to_screen, sizeof(box.to_screen));
    Space3D_Eye(view.model_to_view, box.eye);
    box.time = time;
    box.size[0] = radius;
    box.burner = 1.0f;
    box.pad0 = 1.0f;
    for (int k = 0; k < 3; k++) {
        box.box_high[k] = k < 2 ? radius : 0.05f;
        box.box_low[k] = -box.box_high[k];
    }
    current->warps.push_back(box);
}


//____________________________________________________________________________________________________
void Space3D_Set_Arrival(float amount) {
    if (current && current_is_main)
        current->arrival = amount;
}


//____________________________________________________________________________________________________
void Space3D_Add_Blast(const float to_screen[16], const float eye[3], const SPACE3D_BLAST& blast) {

    if (!current || !current_is_main || !(blast.radius > 0.0f) || blast.age < 0.0f)
        return;
    const float* s = to_screen;
    const float across = sqrtf(s[0] * s[0] + s[4] * s[4] + s[8] * s[8]), ahead = sqrtf(s[3] * s[3] + s[7] * s[7] + s[11] * s[11]);
    if (!(across > 0.0f))
        return;
    const float pixel = 2.0f * ahead / (across * max((float)current->width, 640.0f));      // at distance 1
    for (const Blast::Part& part : Blast::Parts(blast.radius, blast.is_missile, blast.seed)) {
        const float age = blast.age - part.start;
        if (age < 0.0f || age > Blast::Life(part.radius, blast.is_missile))
            continue;
        const float centre[3]{ blast.place[0] + part.at.x, blast.place[1] + part.at.y, blast.place[2] + part.at.z };
        const Blast::Vec from{ eye[0] - centre[0], eye[1] - centre[1], eye[2] - centre[2] };
        if (part.is_first) {
            std::vector<float> corners;
            if (!blast.is_missile) {
                Blast::Smoking_Pieces(corners, part.radius, part.seed, age, from);
                current->blast_smoke.push_back(Add_Corners(to_screen, centre, corners));
                corners.clear();
            }
            Blast::Splinters(corners, part.radius, blast.is_missile, part.seed, age, from, pixel);
            current->splinters.push_back(Add_Corners(to_screen, centre, corners));
        }
        Flame box{};
        memcpy(box.to_screen, to_screen, sizeof(box.to_screen));
        for (int k = 0; k < 4; k++)
            box.to_screen[12 + k] += centre[0] * s[k] + centre[1] * s[4 + k] + centre[2] * s[8 + k];
        box.eye[0] = from.x;
        box.eye[1] = from.y;
        box.eye[2] = from.z;
        box.time = age;
        box.size[0] = part.radius;
        box.size[1] = Blast::Pace(part.radius);
        box.thrust = blast.is_missile ? 1.0f : 0.0f;
        box.burner = part.is_first ? 0.0f : 1.0f;
        box.seed = part.seed;
        box.pad0 = 1.0f;
        memcpy(box.tint, blast.sun, sizeof(box.tint));
        for (int k = 0; k < 3; k++) {
            box.box_high[k] = Blast::Box(part.radius);
            box.box_low[k] = -box.box_high[k];
        }
        current->blasts.push_back(box);
        const Blast::Glow glow = Blast::Light(part.radius, age);
        Add_Light(to_screen, centre, glow.reach, glow.colour, 1.0f);
    }
}


//____________________________________________________________________________________________________
void Space3D_Add_Dust(const float to_screen[16], const float eye[3], const SPACE3D_SPECK* specks, int count, const float direction[3], float length) {

    if (!current || !current_is_main || count < 1 || !Has_Room(count * 12))
        return;
    Trail trail{};
    memcpy(trail.to_screen, to_screen, sizeof(trail.to_screen));
    trail.first = (UINT)current->vertices.size();
    for (int i = 0; i < count; i++) {
        const SPACE3D_SPECK& speck = specks[i];
        const float* at = speck.place;
        if (!(Half_Screen_At(to_screen, at) > 0.0f))
            continue;       // behind the camera
        const float pixel = Pixel_At(to_screen, at);
        const float half = max(0.018f, pixel * 1.1f), reach = max(length, pixel * 2.5f) * 0.5f;
        const float ray[3]{ at[0] - eye[0], at[1] - eye[1], at[2] - eye[2] };
        const float* d = direction;
        float side[3]{ d[1] * ray[2] - d[2] * ray[1], d[2] * ray[0] - d[0] * ray[2], d[0] * ray[1] - d[1] * ray[0] };
        const float size = sqrtf(side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
        if (!(size > 0.0f))
            continue;
        Vertex corner[3][2]{};
        for (int along = 0; along < 3; along++)
            for (int across = 0; across < 2; across++) {
                Vertex& vertex = corner[along][across];
                for (int k = 0; k < 3; k++) {
                    vertex.position[k] = at[k] + d[k] * reach * (along - 1) + side[k] / size * half * (across * 2 - 1);
                    vertex.normal[k] = speck.tint[k];
                }
                vertex.uv[0] = across * 2.0f - 1.0f;
                vertex.uv[1] = along == 1 ? speck.strength : 0.0f;
            }
        for (int k = 0; k < 2; k++)
            for (const Vertex& vertex : { corner[k][0], corner[k][1], corner[k + 1][0], corner[k + 1][0], corner[k][1], corner[k + 1][1] })
                current->vertices.push_back(vertex);
    }
    trail.count = (UINT)current->vertices.size() - trail.first;
    if (trail.count)
        current->trails.push_back(trail);
}


//_______________________________________________________________________
void Space3D_Copy_Picture(SPACE3D_PICTURE from, SPACE3D_PICTURE to) {
    if (to == from)
        return;
    current = &pictures[to];
    current->Clear();
    if (!Has_Room(pictures[from].vertices.size())) {
        current = nullptr;
        return;
    }
    current = nullptr;
    pictures[to] = pictures[from];
}


// After a flight: what the pictures and textures took is needed elsewhere.
//____________________________
void Space3D_End_Flight() {
    for (Picture& picture : pictures) {
        picture = Picture{};
    }
    current = nullptr;
    frame_number++;
    Let_Go_Of_Images(0);
    has_low_memory = false;
}


//____________________________
void Space3D_Tidy() {
    if (!Space3D_Has_Failed())
        return;
    for (Picture& picture : pictures)
        if (picture.vertices.capacity() || picture.step[0].capacity() || picture.step[2].capacity())
            picture = Picture{};
    current = nullptr;
}


//____________________________
void Space3D_Low_Memory() {
    has_low_memory = true;
}


//__________________
void Space3D_Clear() {
    for (Picture& picture : pictures)
        picture.Clear();
    current = nullptr;
}


//____________________________________________________________________________________________________
void Space3D_Set_Sky(const SPACE3D_SKY& to) {
    sky = to;
}


//____________________________________________________________________________________________________
void Space3D_Set_Sky_View(SPACE3D_PICTURE which, const float* axes, float focal) {

    sky_views[which].is_set = axes != nullptr;
    if (axes)
        memcpy(sky_views[which].axes, axes, sizeof(sky_views[which].axes));
    sky_views[which].focal = focal;
}


//____________________________________________________________________________________________________
void Space3D_Set_Sun(SPACE3D_PICTURE which, const float* direction, float glare) {

    Sky_View& view = sky_views[which];
    view.has_sun = false;
    if (!direction)
        return;
    const float size = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
    if (!(size > 0.0f))
        return;
    for (int k = 0; k < 3; k++)
        view.sun[k] = direction[k] / size;
    view.glare = glare;
    view.has_sun = true;
}


//________________________________________________
void Space3D_Set_Modern(bool on) {
    modern = on;
}


//________________________________________________
void Space3D_Set_Surfaces(const std::vector<SPACE3D_SURFACE>& list) {

    for (auto& item : surfaces)
        Let_Go(item.second);
    surfaces.clear();
    for (const SPACE3D_SURFACE& from : list) {
        Surface& surface = surfaces[Hash_Pixels(from.pixels, from.row, from.width, from.height)];
        surface.files = std::make_shared<SURFACE_FILES>();
        for (int i = 0; i < SURFACE_MAPS; i++)
            surface.files->path[i] = from.files[i];
    }
    has_surfaces = true;
    Read_Next_Surface();
}


//________________________________________________
bool Space3D_Is_Working() {
    return gpu.is_working && !Space3D_Has_Failed();
}


// The game's own drawing has to do until the next flight, or until the graphics card is set up again.
//________________________________________________
bool Space3D_Has_Failed() {
    return gpu.failed || has_low_memory;
}


//____________________________________________________________________________________________________
bool Space3D_Has_Picture(SPACE3D_PICTURE which) {
    return pictures[which].has_main && !Space3D_Has_Failed();
}


//_____________________________________________________________________________________________________________________
bool Space3D_Render(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11RenderTargetView* target,
    ID3D11ShaderResourceView* palette, SPACE3D_PICTURE which, const SPACE3D_LAYERS& layers) {

    // An in-between picture with something missing would flicker. The whole one is a moment ahead instead.
    if (which != SPACE3D_NORMAL && pictures[which].is_short && pictures[SPACE3D_NORMAL].has_main)
        which = SPACE3D_NORMAL;
    const Picture& picture = pictures[which];
    if (!device || !context || !target || !palette || !Space3D_Has_Picture(which) || picture.width != layers.width || picture.height != layers.height)
        return false;

    LARGE_INTEGER start, end, frequency;
    QueryPerformanceCounter(&start);

    if (gpu.device != device) {
        Destroy_Device_Objects();
        if (!Create_Device_Objects(device)) {
            Destroy_Device_Objects();
            gpu.failed = device->GetDeviceRemovedReason() == S_OK;      // a lost card is set up again
            return false;
        }
    }

    ID3D11Resource* resource = nullptr;
    ID3D11Texture2D* texture = nullptr;
    target->GetResource(&resource);
    resource->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&texture);
    resource->Release();
    if (!texture)
        return false;
    D3D11_TEXTURE2D_DESC desc;
    texture->GetDesc(&desc);

    ID3D11DeviceContext1* context1 = nullptr;
    bool done = false;
    if (Prepare_Target(desc) && SUCCEEDED(context->QueryInterface(__uuidof(ID3D11DeviceContext1), (void**)&context1))) {
        ID3DDeviceContextState* previous = nullptr;
        context1->SwapDeviceContextState(gpu.state, &previous);
        done = Render(context, target, texture, palette, picture, sky_views[which], layers);
        // Let go of the shared picture and palette before the patch's own states come back.
        context->ClearState();
        context1->SwapDeviceContextState(previous, nullptr);
        Free(previous);
        Free(context1);
    }
    texture->Release();

    QueryPerformanceCounter(&end);
    QueryPerformanceFrequency(&frequency);
    stat_ms += (double)(end.QuadPart - start.QuadPart) * 1000.0 / frequency.QuadPart;
    done ? stat_pictures++ : stat_skipped++;
    gpu.is_working = done;
    return done;
}


//____________________
void Space3D_Destroy() {
    Destroy_Device_Objects();
    images.clear();
    seen_maps.clear();
    Space3D_Clear();
}


//____________________________________
SPACE3D_MEMORY Space3D_Get_Memory() {

    SPACE3D_MEMORY memory{};
    for (const Picture& picture : pictures) {
        memory.vertices += picture.vertices.capacity() * sizeof(Vertex);
        for (const auto& step : picture.step)
            memory.layers += step.capacity();
    }
    for (const auto& image : images)
        memory.images += image.second.pixels.capacity();
    memory.image_count = images.size();
    memory.seen_count = seen_maps.size();
    memory.surfaces = surface_bytes;
    memory.surface_budget = gpu.surface_budget;
    return memory;
}


//_________________________
const char* Space3D_Stats() {

    static char text[256];
    size_t triangles = pictures[SPACE3D_NORMAL].vertices.size() / 3;
    snprintf(text, sizeof(text), "Space3D: %u pictures, %u not drawn, %.2f ms each, last had %u parts and %u triangles, %u textures",
        stat_pictures, stat_skipped, stat_pictures ? stat_ms / stat_pictures : 0.0, (UINT)pictures[SPACE3D_NORMAL].draws.size(), (UINT)triangles, (UINT)images.size());
    stat_pictures = stat_skipped = 0;
    stat_ms = 0.0;
    return text;
}
