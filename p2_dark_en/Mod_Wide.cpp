// Optional widescreen space rendering. Switched on the options screen (Alt+O) or with WIDE in the [SPACE] section,
// at the size set by WIDE_WIDTH and WIDE_HEIGHT.
//
// The game renders space with BRender into a 640x480 8-bit pixelmap that is also used for the cockpit/HUD.
// Here BRender gets its own larger colour and depth buffers, while everything else keeps drawing to the
// original 640x480 buffer. Both are merged at present time. The vertical field of view is unchanged, so the
// centre 4:3 area of the wide view lines up with the original 640x480 screen coordinates.

#include "pch.h"

#include "Display_DX11.h"
#include "modifications.h"
#include "memwrite.h"
#include "configTools.h"
#include "dark.h"
#include "Mod_Wide.h"
#include "Mod_Sky.h"
#include "Mod_Smooth.h"
#include "Mod_Hud.h"
#include "Mod_Enemies.h"
#include "ModPack.h"
#include "Space3D.h"
#include "SpaceTexture.h"
#include "ModPack.h"

#ifndef EFFECTS_BUILD
#define EFFECTS_BUILD 51
#endif
#include "Mod_Effects.h"

// BRender refuses pixelmaps larger than this.
#define WIDE_MAX_DIMENSION 2048

// 1.33f
#define ORIGINAL_ASPECT_BITS 0x3FAA3D71

// The settings as shown on the options screen, and those now in use.
static bool option_wide = false;
static bool option_smooth = false;
static bool used_wide = false;
static bool used_smooth = false;
static bool option_to_screen = false;    // as many pictures as the screen can show
static bool used_to_screen = false;
static bool drawing_between = false;     // the scene is one between two updates
static bool option_3d = false;
static bool used_3d = false;
static bool option_short_waits = false;
static bool used_short_waits = false;
static UINT short_wait_updates = 0;
static UINT option_width = 0;
static UINT option_height = 0;

static bool want_surfaces = false;      // the pictures mods have for ships, still to be found

static bool in_flight = false;
static DWORD view_aspect = ORIGINAL_ASPECT_BITS;
static UINT buffer_width = 0;
static UINT buffer_height = 0;

static UINT wide_width = 0;
static UINT wide_height = 0;
static bool wide_active = false;

static BYTE* wide_colour = nullptr;
static WORD* wide_depth = nullptr;
static int* hud_x_map = nullptr;
static UINT hud_left = 0;
static UINT hud_width = 0;

// Stars, dust, target markers and lens flares are drawn by the game at 640x480 scale, positioned from the screen
// centre. They are redirected to this 480 line high layer, which is as wide as the wide view, and then merged.
#define LAYER_HEIGHT GUI_HEIGHT
static UINT layer_width = GUI_WIDTH;
static BYTE* layer = nullptr;
static BYTE* layer_scene = nullptr;
static bool layer_active = false;
static bool layer_has_scene = false;

static IMAGE_BUFFER saved_image = { 0 };
static LONG saved_rect_right = 0;
static BYTE* saved_rows[GUI_HEIGHT]{ nullptr };
static DWORD saved_dirty_points = 0;
static DWORD saved_dirty_rects = 0;

static BYTE** p_row_table = (BYTE**)0x521E88;
// Numbers of drawn points and areas the game has listed for erasing. Not needed here, as whole pictures are cleared.
static DWORD* p_dirty_points = (DWORD*)0x522E08;
static DWORD* p_dirty_rects = (DWORD*)0x522E04;
static IMAGE_BUFFER* p_main_image = (IMAGE_BUFFER*)0x4F1BFC;
static IMAGE_BUFFER_RECT* p_main_rect = (IMAGE_BUFFER_RECT*)0x4F1C60;

static void* p_draw_stars = (void*)0x44C18C;
static void* p_draw_dust = (void*)0x44C38C;
static void* p_draw_markers = (void*)0x453B00;
static void* p_draw_flares = (void*)0x445DF8;
static void* p_draw_line_continue = (void*)0x4661A7;

// The depth buffer allocated by the game, which it must free itself when leaving space.
static DWORD game_depth_pixels = 0;
static DWORD game_colour_pixels = 0;

static void* p_draw_shape = (void*)0x41305A;
static void* p_draw_text = (void*)0x4184EC;
static void* p_play_sample = (void*)0x41964C;

static void* p_draw_model_continue = (void*)0x46D08B;
static void* p_brender_set_bounds_callback = (void*)0x46D733;
static void* p_clear_dirty_depth = (void*)0x459B10;


//____________________________________
static DWORD Float_Bits(float value) {
    DWORD bits = 0;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}


//____________________
bool Wide_Is_Active() {
    return wide_active;
}


//____________________________
static void Wide_Clear_Depth() {
    if (!wide_active)
        return;
    memset(wide_depth, 0xFF, wide_width * wide_height * sizeof(WORD));
    Smooth_Clear_Depth();
}


//____________________
void Wide_Clear_All() {
    if (!wide_active)
        return;
    memset(wide_colour, 0, wide_width * wide_height);
    Smooth_Clear_Colour();
    Wide_Clear_Depth();
    Space3D_Clear();
}


//___________________
bool Wide_3D_Is_On() {
    return wide_active && used_3d && !Space3D_Has_Failed();
}


// The new graphics showed the last picture, so what they replace can be left out.
//___________________
bool Wide_3D_Is_Working() {
    return Wide_3D_Is_On() && Space3D_Is_Working();
}


// The game's own flares are blended with its picture of the ships, so it is still needed with those.
//___________________
bool Wide_3D_Is_Enough() {
    return EFFECTS_BUILD >= 40 && Wide_3D_Is_On() && Space3D_Is_Working() && Sky_Has_Sun();
}


// Finds the game texture behind each mod picture and hands them to the renderer.
//_________________________________________________________
static void Find_Surfaces() {

    static const char* const kinds[]{ ".color.png", ".normal.png", ".surface.png", ".glow.png" };
    std::vector<std::string> names;
    std::vector<SPACE3D_SURFACE> surfaces;
    for (const auto& picture : Get_Mod_Pictures()) {
        if (!picture.first.compare(0, strlen(MODPACK_PLANET), MODPACK_PLANET) ||
            !picture.first.compare(0, strlen(MODPACK_COCKPIT), MODPACK_COCKPIT))
            continue;
        const size_t dot = picture.first.find('.');
        const std::string name = picture.first.substr(0, dot);
        size_t which = std::find(names.begin(), names.end(), name) - names.begin();
        if (which == names.size()) {
            names.push_back(name);
            surfaces.push_back({});
        }
        for (int i = 0; i < _countof(kinds); i++)
            if (picture.first.substr(dot) == kinds[i])
                surfaces[which].files[i] = picture.second;
    }

    std::vector<std::vector<BYTE>> pixels(names.size());
    SpaceTexture_Read(Get_Game_File_Path("SPACETEX.IFF"), names, [&](size_t which, int width, int height, int row, const std::vector<BYTE>& from) {
        pixels[which] = from;
        surfaces[which].pixels = pixels[which].data();
        surfaces[which].row = row;
        surfaces[which].width = width;
        surfaces[which].height = height;
    });
    for (size_t i = names.size(); i-- > 0;) {
        if (!surfaces[i].pixels)
            Debug_Info_Error("Surfaces: no texture is called %s", names[i].c_str());
        else if (surfaces[i].files[0].empty())
            Debug_Info_Error("Surfaces: %s has no .color.png", names[i].c_str());
        else {
            Debug_Info("Surfaces: %s has pictures from a mod", names[i].c_str());
            continue;
        }
        surfaces.erase(surfaces.begin() + i);
    }
    Space3D_Set_Surfaces(surfaces);
}


//_________________________________________________________
void Wide_3D_Scene_Begin(bool is_main, bool in_between) {
    drawing_between = in_between;
    if (Wide_3D_Is_On() && want_surfaces) {
        want_surfaces = false;
        Find_Surfaces();
    }
    if (Wide_3D_Is_On())
        Space3D_Scene_Begin(in_between ? Smooth_Picture() : SPACE3D_NORMAL, is_main, in_between ? Smooth_Colour() : wide_colour, wide_width, wide_height);
}


//________________________________________
void Wide_3D_Scene_End(bool in_between) {
    if (!Wide_3D_Is_On())
        return;
    Effects_Scene_End(in_between);
    Space3D_Scene_End(in_between ? Smooth_Colour() : wide_colour);
}


//________________________________
void Wide_3D_Copy_To_In_Between() {
    if (Wide_3D_Is_On())
        Space3D_Copy_Picture(SPACE3D_NORMAL, Smooth_Picture());
}


// The HUD with what is moved to the sides of it: "side" units more on both, and where that is in the wide view.
//_________________________________________________________________________________________
static const BYTE* Wide_Hud(const BYTE* hud, int& side, float& left, float& width) {
    hud = Hud_Get_Picture(hud, side);
    const float unit = (float)hud_width / GUI_WIDTH;
    // A little to the left, so that no pixel is lost to rounding.
    left = side ? hud_left - side * unit - 0.01f : (float)hud_left;
    width = side ? hud_width + 2 * side * unit : (float)hud_width;
    return hud;
}


//____________________________________________________
bool Wide_3D_Show(const BYTE* hud, bool in_between) {

    Space3D_Tidy();
    if (!Wide_3D_Is_On() || !surface_space2D || !main_pal)
        return false;
    float left = 0.0f, width = 0.0f;
    int side = 0;
    const BYTE* const picture = Wide_Hud(hud, side, left, width);
    SPACE3D_LAYERS layers{ in_between ? Smooth_Colour() : wide_colour, wide_width, wide_height, picture, left, width, (UINT)(GUI_WIDTH + 2 * side) };
    static std::vector<DWORD> glass_picture;
    if (const HUD_GLASS* glass = Hud_Get_Glass()) {
        BYTE palette[768];
        Palette_Get_RGB(palette);
        std::vector<DWORD> colours;
        Hud_Glass_Colours(*glass, palette, colours);
        glass_picture.resize((GUI_WIDTH + 2 * glass->side) * GUI_HEIGHT);
        for (size_t i = 0; i < glass_picture.size(); i++)
            glass_picture[i] = colours[glass->pixels[i]];
        const float unit = (float)hud_width / GUI_WIDTH;
        layers.glass = glass_picture.data();
        layers.glass_units = GUI_WIDTH + 2 * glass->side;
        layers.glass_left = hud_left - glass->side * unit - (glass->side ? 0.01f : 0.0f);
        layers.glass_width = layers.glass_units * unit;
    }
    if (!Space3D_Render(GetD3dDevice(), GetD3dDeviceContext(), surface_space2D->GetTextureRenderTargetView(),
        main_pal->GetShaderResourceView(), in_between ? Smooth_Picture() : SPACE3D_NORMAL, layers))
        return false;
    // The game's own picture always covers the middle, so its left edge does not depend on what is at the sides.
    const float scale = (float)surface_space2D->GetWidth() / wide_width;
    Hud_Draw_Sharp(surface_space2D->GetTexture(), hud_left * scale, (float)hud_width / GUI_WIDTH * scale);
    return true;
}


//____________________________________________________
void Wide_3D_Get_View(SPACE3D_VIEW& view) {
    view.model_to_view = (const float*)0x55D6E8;
    view.model_to_screen = (const float*)0x55D668;
    view.lights[0] = (const BYTE*)0x55DAD8;
    view.lights[1] = (const BYTE*)0x55E018;
    view.light_count[0] = *(WORD*)0x55E558;
    view.light_count[1] = *(WORD*)0x55E55A;
    view.default_material = *(const BYTE**)0x55EAD0;
}


// Called for every model BRender is about to draw, with its camera and light values set. Returns TRUE if the game does not
// have to draw it as well: that picture is not shown, and takes most of the time in a busy place.
//_________________________________________________________________________________________
static BOOL __cdecl Wide_3D_Model(const BYTE* actor, const BYTE* model, const BYTE* material, BOOL use_custom) {

    // Models with their own drawing function come here again from inside it.
    if (!Wide_3D_Is_On() || (use_custom && (model[0x1C] & 0x20)))
        return FALSE;
    const BOOL is_enough = Wide_3D_Is_Enough();
    if (Effects_Draw_Shot(actor))
        return is_enough;
    SPACE3D_VIEW view;
    Wide_3D_Get_View(view);
    if (!Effects_Draw_Gate(model, view, drawing_between) && !Sky_Draw_Planet(actor, view))
        Space3D_Add_Model(model, material, view);
    return is_enough;
}


// eax = actor, edx = model, ebx = material, ecx = style, stack = on screen, use custom function.
//____________________________________________________
static void __declspec(naked) draw_model_hook(void) {
    __asm {
        pushad
        push dword ptr ss:[esp + 0x28]
        push ebx
        push edx
        push eax
        call Wide_3D_Model
        add esp, 0x10
        test eax, eax
        popad
        jz draw_it
        ret 0x8
        draw_it:

        //re-insert original code
        push esi
        push edi
        push ebp
        mov ebp, esp
        jmp p_draw_model_continue
    }
}


// Layer pixel edges in wide view coordinates. The layer is centred, at the same scale as the HUD.
//_____________________________________
static LONG Layer_To_Wide_X(LONG x) {
    LONG offset = (x * 2 - (LONG)layer_width) * (LONG)wide_height;
    LONG pos = (LONG)wide_width / 2 + (LONG)floor((double)offset / (LAYER_HEIGHT * 2));
    return max(0L, min(pos, (LONG)wide_width));
}


//_____________________________________
static LONG Layer_To_Wide_Y(LONG y) {
    return (y * (LONG)wide_height + LAYER_HEIGHT - 1) / LAYER_HEIGHT;
}


// with_scene: the layer starts as a copy of the current view, for drawing which reads or blends with it.
//_____________________________________________________________________
static void Layer_Begin(bool with_scene, const BYTE* from_colour) {

    if (!wide_active || layer_active)
        return;

    layer_has_scene = with_scene;
    if (layer_has_scene) {
        for (LONG y = 0; y < LAYER_HEIGHT; y++) {
            const BYTE* from = from_colour + ((Layer_To_Wide_Y(y) + Layer_To_Wide_Y(y + 1)) / 2) * wide_width;
            BYTE* to = layer_scene + y * layer_width;
            for (LONG x = 0; x < (LONG)layer_width; x++)
                to[x] = from[min((Layer_To_Wide_X(x) + Layer_To_Wide_X(x + 1)) / 2, (LONG)wide_width - 1)];
        }
        memcpy(layer, layer_scene, layer_width * LAYER_HEIGHT);
    }
    else
        memset(layer, 0, layer_width * LAYER_HEIGHT);

    saved_image = *p_main_image;
    saved_rect_right = p_main_rect->right;
    memcpy(saved_rows, p_row_table, sizeof(saved_rows));
    saved_dirty_points = *p_dirty_points;
    saved_dirty_rects = *p_dirty_rects;
    // The point list has a fixed size, and more stars are visible in the wide view.
    *p_dirty_points = 0;

    p_main_image->buff = layer;
    p_main_image->right = layer_width - 1;
    p_main_rect->right = layer_width - 1;
    for (UINT y = 0; y < LAYER_HEIGHT; y++)
        p_row_table[y] = layer + y * layer_width;

    layer_active = true;
}


//_______________________
static void Layer_End() {

    if (!layer_active)
        return;
    layer_active = false;

    *p_main_image = saved_image;
    p_main_rect->right = saved_rect_right;
    memcpy(p_row_table, saved_rows, sizeof(saved_rows));
    *p_dirty_points = saved_dirty_points;
    *p_dirty_rects = saved_dirty_rects;
}


// Copy what was drawn on the layer to a wide picture.
//________________________________________
static void Layer_Merge(BYTE* to_colour) {

    for (LONG y = 0; y < LAYER_HEIGHT; y++) {
        const BYTE* row = layer + y * layer_width;
        const BYTE* scene_row = layer_scene + y * layer_width;
        LONG top = Layer_To_Wide_Y(y);
        LONG bottom = Layer_To_Wide_Y(y + 1);

        for (LONG x = 0; x < (LONG)layer_width; x++) {
            if (layer_has_scene ? row[x] == scene_row[x] : row[x] == 0)
                continue;
            LONG left = Layer_To_Wide_X(x);
            LONG right = Layer_To_Wide_X(x + 1);
            if (right <= left)
                continue;
            for (LONG to_y = top; to_y < bottom; to_y++)
                memset(to_colour + to_y * wide_width + left, row[x], right - left);
        }
    }
}


static void __cdecl Layer_Line(LONG x1, LONG y1, LONG x2, LONG y2, LONG colour);

//_______________________________________________________________
static void Layer_Call_Routine(void* routine, BYTE* space) {
    __asm {
        pushad
        mov eax, space
        call routine
        popad
    }
}


// The renderer has its own dust and flares.
//_______________________________________________________________
static bool Layer_Is_Needed(LAYER_KIND kind) {
    return !(kind == LAYER_FLARES && Sky_Has_Sun()) && !(kind == LAYER_DUST && Effects_Has_Dust());
}


//_______________________________________________________________
static void Layer_Run(void* routine, BYTE* space, LAYER_KIND kind, bool in_between) {
    if (kind == LAYER_STARS)
        Sky_Before_Stars(space, in_between);
    if (kind == LAYER_MARKERS)
        Effects_Before_Markers(space, layer_width);
    if (Layer_Is_Needed(kind))
        Layer_Call_Routine(routine, space);
    if (kind == LAYER_STARS)
        Sky_After_Stars(space);
    if (kind == LAYER_MARKERS)
        Effects_After_Markers(space, layer_width, Layer_Line);
}


// Runs one of the game's drawing functions on the layer. When in-between frames are on it is run again for that
// picture, with everything it reads moved half way back.
//____________________________________________________________________________
static void __cdecl Layer_Draw(void* routine, BYTE* space, LAYER_KIND kind) {

    // The stars are the first thing drawn, after everything has moved.
    if (kind == LAYER_STARS) {
        Effects_Update(space);
        Contacts_Update(space);
        Hud_New_Update();
    }
    if (!wide_active) {
        Layer_Call_Routine(routine, space);
        return;
    }

    const bool with_scene = kind == LAYER_FLARES;
    if (Smooth_Colour())
        Smooth_Before_Draw(kind, space);
    if (!Layer_Is_Needed(kind))
        return;

    Layer_Begin(with_scene, wide_colour);
    Layer_Run(routine, space, kind, false);
    Layer_End();
    Layer_Merge(wide_colour);

    for (int i = 0; i < Smooth_Count(); i++) {
        Smooth_Select(i);
        BYTE* in_between = Smooth_Colour();
        if (Smooth_Replay_Begin(kind, space)) {
            if (kind == LAYER_STARS && !Sky_Needs_Game_Stars(space)) {
                Sky_Before_Stars(space, true);
                Sky_After_Stars(space);
                Smooth_Replay_End(kind, space);
                continue;
            }
            Layer_Begin(with_scene, in_between);
            Layer_Run(routine, space, kind, true);
            Layer_End();
            Smooth_Replay_End(kind, space);
        }
        Layer_Merge(in_between);
    }
}


//__________________________________________________________
static inline void Layer_Plot(LONG x, LONG y, BYTE colour) {
    if (x >= 0 && x < (LONG)layer_width && y >= 0 && y < LAYER_HEIGHT)
        layer[y * layer_width + x] = colour;
}


// Replaces the game's line drawing while a layer is active, as the original assumes 640 byte rows.
// Lines are smoothed the same way, using the 16 shades that end at "colour".
//____________________________________________________________________________________________
static void __cdecl Layer_Line(LONG x1, LONG y1, LONG x2, LONG y2, LONG colour) {

    LONG dx = x2 - x1;
    LONG dy = y2 - y1;
    LONG steps = max(abs(dx), abs(dy));
    if (steps > 4096)
        return;
    if (steps == 0) {
        Layer_Plot(x1, y1, (BYTE)colour);
        return;
    }

    bool steep = abs(dy) > abs(dx);
    bool straight = dx == 0 || dy == 0 || abs(dx) == abs(dy);
    for (LONG i = 0; i <= steps; i++) {
        double pos = steep ? x1 + (double)dx * i / steps : y1 + (double)dy * i / steps;
        LONG base = (LONG)floor(pos);
        LONG shade = straight ? 0 : (LONG)((pos - base) * 16.0);
        LONG along = steep ? y1 + (dy > 0 ? i : -i) : x1 + (dx > 0 ? i : -i);

        if (steep)
            Layer_Plot(base, along, (BYTE)(colour - shade));
        else
            Layer_Plot(along, base, (BYTE)(colour - shade));
        if (shade > 0) {
            if (steep)
                Layer_Plot(base + 1, along, (BYTE)(colour - (15 - shade)));
            else
                Layer_Plot(along, base + 1, (BYTE)(colour - (15 - shade)));
        }
    }
}


// Move the centre and the right hand limits used by the redirected drawing functions. Part of a group of changes.
//________________________________________
static void Layer_Patch_Limits(DWORD current, DWORD width) {

    static const struct {
        DWORD address;
        bool from_centre;
        int offset;
    } limits[]{
        // background stars
        { 0x44C1EB, false, 0 },
        { 0x44C23E, false, 100 },
        { 0x44C279, false, 0 },
        { 0x44C36B, true, 0 },
        // lens flare positions and visibility check
        { 0x445DAF, true, 0 },
        { 0x445E82, true, 0 },
        // dust
        { 0x44C742, true, 0 },
        { 0x44C752, false, -1 },
        // target and navigation markers
        { 0x45419B, false, 100 },
        { 0x4542A0, false, 0 },
        { 0x4543BC, true, 0 },
        { 0x454407, false, 100 },
        { 0x454434, true, -5 },
        { 0x45443C, true, 5 },
        { 0x4546ED, true, 0 },
        { 0x45474C, false, 100 },
        { 0x4547E6, false, 0 },
        { 0x4549C0, true, 0 },
        { 0x4549D4, true, 0 },
        { 0x454A59, true, 0 },
    };

    if (width == current)
        return;
    for (auto& limit : limits)
        MemWrite32(limit.address, (limit.from_centre ? current / 2 : current) + limit.offset, (limit.from_centre ? width / 2 : width) + limit.offset);
    MemWrite16(0x45412E, (WORD)(current / 2), (WORD)(width / 2));
    MemWrite32(0x4A0DDC, Float_Bits((float)(current / 2)), Float_Bits((float)(width / 2)));
}


// Sets the size of the 3D view and changes the game's code to match. 0 for the original drawing.
// All of it or nothing: when it is false, the size, the view and the code are what they were.
//__________________________________________________
static bool Wide_Set_Size(UINT width, UINT height) {

    DWORD aspect = ORIGINAL_ASPECT_BITS;
    UINT new_hud_width = hud_width, new_hud_left = hud_left, new_layer_width = GUI_WIDTH;

    width &= ~7u;
    if (width) {
        new_hud_width = min(height * 4 / 3, width);
        new_hud_left = (width - new_hud_width) / 2;
        // Even, so that it has an exact centre, and wide enough to reach both edges.
        new_layer_width = ((width * LAYER_HEIGHT + height - 1) / height + 1) & ~1u;
        // Scale the game's own 1.33 camera aspect, so the centre 4:3 area matches the original projection.
        if (width * 3 != height * 4)
            aspect = Float_Bits(1.33f * ((float)width / height) / (4.0f / 3.0f));
    }

    Patch_Begin();
    if (aspect != view_aspect) {
        MemWrite32(0x438CB7, view_aspect, aspect);
        MemWrite32(0x44B143, view_aspect, aspect);
    }
    Layer_Patch_Limits(layer_width, new_layer_width);
    if (!Patch_End())
        return false;

    view_aspect = aspect;
    layer_width = new_layer_width;
    hud_width = new_hud_width;
    hud_left = new_hud_left;
    wide_width = width;
    wide_height = height;
    return true;
}


// Smooth motion uses the same drawing, so without wide screen it runs at the original size.
//________________________________
static bool Wide_Choose_Size() {
    if (option_wide)
        return Wide_Set_Size(option_width, option_height);
    if (option_smooth || option_3d)
        return Wide_Set_Size(GUI_WIDTH, GUI_HEIGHT);
    return Wide_Set_Size(0, 0);
}


// What was in use before, while something new is tried.
static struct {
    BYTE* colour;
    WORD* depth;
    int* x_map;
    BYTE* layer;
    BYTE* scene;
    UINT width, height;
} buffers_before{};


//_______________________________
static void Wide_Free_Buffers() {
    delete[] wide_colour;
    delete[] wide_depth;
    delete[] hud_x_map;
    delete[] layer;
    delete[] layer_scene;
    wide_colour = nullptr;
    wide_depth = nullptr;
    hud_x_map = nullptr;
    layer = nullptr;
    layer_scene = nullptr;
    buffer_width = 0;
    buffer_height = 0;
}


// The new view is there as a whole, so what it replaced is no longer needed.
//________________________________
static void Wide_Keep_New() {
    delete[] buffers_before.colour;
    delete[] buffers_before.depth;
    delete[] buffers_before.x_map;
    delete[] buffers_before.layer;
    delete[] buffers_before.scene;
    buffers_before = {};
    Space2D_Surface_Keep();
}


// Back to what was in use. This needs no memory, and does nothing if nothing was replaced.
//________________________________
static void Wide_Take_Back() {
    if (buffers_before.colour) {
        Wide_Free_Buffers();
        wide_colour = buffers_before.colour;
        wide_depth = buffers_before.depth;
        hud_x_map = buffers_before.x_map;
        layer = buffers_before.layer;
        layer_scene = buffers_before.scene;
        buffer_width = buffers_before.width;
        buffer_height = buffers_before.height;
        buffers_before = {};
    }
    Space2D_Surface_Back();
}


// The buffers in use are kept until Wide_Keep_New.
//______________________________
static bool Wide_Get_Buffers() {

    if (wide_colour && buffer_width == wide_width && buffer_height == wide_height)
        return true;

    BYTE* const new_colour = new (std::nothrow) BYTE[wide_width * wide_height];
    WORD* const new_depth = new (std::nothrow) WORD[wide_width * wide_height];
    int* const new_x_map = new (std::nothrow) int[hud_width];
    BYTE* const new_layer = new (std::nothrow) BYTE[layer_width * LAYER_HEIGHT];
    BYTE* const new_scene = new (std::nothrow) BYTE[layer_width * LAYER_HEIGHT];
    if (!new_colour || !new_depth || !new_x_map || !new_layer || !new_scene) {
        delete[] new_colour;
        delete[] new_depth;
        delete[] new_x_map;
        delete[] new_layer;
        delete[] new_scene;
        return false;
    }
    if (buffers_before.colour)
        Wide_Free_Buffers();
    else
        buffers_before = { wide_colour, wide_depth, hud_x_map, layer, layer_scene, buffer_width, buffer_height };
    wide_colour = new_colour;
    wide_depth = new_depth;
    hud_x_map = new_x_map;
    layer = new_layer;
    layer_scene = new_scene;
    for (UINT x = 0; x < hud_width; x++)
        hud_x_map[x] = (int)(x * GUI_WIDTH / hud_width);
    buffer_width = wide_width;
    buffer_height = wide_height;
    return true;
}


// colour pixelmap: +0x04 pixels, +0x10 row_bytes, +0x18 width, +0x1A height
// depth pixelmap, same layout with 16-bit pixels
//_________________________________________________________________________________________
static void Set_BRender_Buffers(DWORD colour_pixels, DWORD depth_pixels, UINT width, UINT height) {
    *(DWORD*)0x51F9D4 = colour_pixels;
    *(WORD*)0x51F9E0 = (WORD)width;
    *(WORD*)0x51F9E8 = (WORD)width;
    *(WORD*)0x51F9EA = (WORD)height;

    *(DWORD*)0x51FA20 = depth_pixels;
    *(WORD*)0x51FA2C = (WORD)(width * sizeof(WORD));
    *(WORD*)0x51FA34 = (WORD)width;
    *(WORD*)0x51FA36 = (WORD)height;
}


static bool view_failed = false;     // this flight is not shown as the settings say
static bool smooth_failed = false;

// Stops drawing that way. The surface keeps its size until the next one is there.
//____________________________
static void Wide_Deactivate() {

    if (!wide_active)
        return;
    wide_active = false;
    Hud_Set_Picture(nullptr, 0);
    Smooth_End();
    Set_BRender_Buffers(game_colour_pixels, game_depth_pixels, GUI_WIDTH, GUI_HEIGHT);
    memset((void*)game_colour_pixels, 0, GUI_WIDTH * GUI_HEIGHT);
    memset((void*)game_depth_pixels, 0xFF, GUI_WIDTH * GUI_HEIGHT * sizeof(WORD));
}


// Starts drawing at the size that was set. False if there is no room for it: then nothing is drawn that way, and what was in use
// before is there again. When it is true, Wide_Keep_New has to follow, or Wide_Deactivate and Wide_Take_Back.
//__________________________
static bool Wide_Activate() {

    smooth_failed = false;
    try {
        if (!wide_width) {
            if (Space2D_Surface_Try(GUI_WIDTH, GUI_HEIGHT))
                return true;
        }
        else if (Wide_Get_Buffers() && Space2D_Surface_Try(wide_width, wide_height)) {
            Set_BRender_Buffers((DWORD)wide_colour, (DWORD)wide_depth, wide_width, wide_height);
            wide_active = true;
            static bool has_asked = false;
            if (EFFECTS_BUILD >= 43 && !has_asked) {
                const auto* cockpit = Get_Mod_Feature("cockpit");
                Hud_Set_Mod(Get_Mod_Feature("hud"), cockpit, cockpit ? Get_Mod_Pictures() : std::map<std::string, std::wstring>{});
                has_asked = true;
            }
            Hud_Set_Picture(p_p2_main_image_buffer->buff, (int)((hud_left * GUI_WIDTH + hud_width - 1) / hud_width));
            if (option_smooth)
                smooth_failed = !Smooth_Begin(wide_width, wide_height, wide_colour, option_to_screen);
            Wide_Clear_All();
            Debug_Info("Wide_Activate: %d x %d, smooth %d", wide_width, wide_height, option_smooth && !smooth_failed);
            return true;
        }
    }
    catch (const std::exception&) {
        // Lists and names in between need memory too.
    }
    Wide_Deactivate();
    Wide_Take_Back();
    Debug_Info_Error("Wide_Activate: no room for a view of %u x %u.", wide_width, wide_height);
    return false;
}


//________________________________
static void Wide_Stop_Game() {
    Debug_Info_Error("The view in space cannot be shown in any way. The game cannot go on.");
    MessageBoxW(nullptr, L"The view in space could neither be changed nor put back, so the game has to close.\n\nYour saved games are not affected.",
        L"Privateer 2 Enhancement Patch", MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
    TerminateProcess(GetCurrentProcess(), 1);
}


// The last resort: the game's own drawing for this flight. The settings stay, and are tried again later.
//________________________________
static void Wide_Use_Original() {

    view_failed = true;
    // The game's code has to be made for it, and there has to be a surface of just its size.
    if (!Wide_Set_Size(0, 0) || !Space2D_Surface_Recreate(GUI_WIDTH, GUI_HEIGHT)) {
        Wide_Stop_Game();
        return;
    }
    Debug_Info_Error("The view of the settings cannot be shown, so this flight uses the original drawing.");
    MessageBoxW(nullptr, L"The view in space that is set cannot be shown now, most likely because memory is short, so this flight uses the original one.\n\n"
        L"Your settings are not changed. They are tried again when you close the options screen (Alt+O) and in the next flight.",
        L"Privateer 2 Enhancement Patch", MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
}


// Many of the hooks add to lists while the game's own code waits for them, where running out of memory cannot be handled.
// So some is kept aside for that moment. Using it stops the new 3D graphics for this flight, which frees much more.
#define SPARE_MEMORY 0x3000000
static void* spare_memory = nullptr;

//________________________________
static void __cdecl On_No_Memory() {
    void* const spare = InterlockedExchangePointer(&spare_memory, nullptr);
    if (!spare)
        throw std::bad_alloc();
    VirtualFree(spare, 0, MEM_RELEASE);
    Space3D_Low_Memory();
    Debug_Info_Error("Out of memory: the new 3D graphics are off until the next flight");
}


//________________________________
static void Keep_Spare_Memory() {
    if (!spare_memory)
        spare_memory = VirtualAlloc(nullptr, SPARE_MEMORY, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    std::set_new_handler(On_No_Memory);
}


// While this exists the spare memory is left alone: it is there to keep the flight going, not for a larger picture.
struct WITHOUT_SPARE_MEMORY {
    const std::new_handler handler = std::set_new_handler(nullptr);
    ~WITHOUT_SPARE_MEMORY() { std::set_new_handler(handler); }
};


// Called just after the game has filled in its pixelmap structures on entering space.
//______________________
static void Wide_Begin() {
    game_colour_pixels = *(DWORD*)0x51F9D4;
    game_depth_pixels = *(DWORD*)0x51FA20;
    in_flight = true;
    Keep_Spare_Memory();
    Effects_New_Flight();
    Contacts_New_Flight();
    // After a flight without them, the settings are tried again. The game makes its cameras later than this.
    const bool is_set = !view_failed || Wide_Choose_Size();
    view_failed = false;
    if (!is_set || !Wide_Activate())
        Wide_Use_Original();
    else
        view_failed = smooth_failed;
    Wide_Keep_New();
}


// Called when leaving space, after the game has freed its own buffers.
//______________
void Wide_End() {
    in_flight = false;
    if (!wide_active)
        return;
    wide_active = false;
    Hud_Set_Picture(nullptr, 0);
    Smooth_End();
    Space2D_Surface_Recreate(GUI_WIDTH, GUI_HEIGHT);     // if not now, then before the next picture that needs it
    Space3D_End_Flight();
    Debug_Info("Wide_End");
}


// Change the drawing during a flight. False if it stays as it was. The new choice only counts once it can be drawn.
//_________________________________________
static bool Wide_Apply_Options(BYTE* space) {

    if (in_flight)
        Wide_Deactivate();

    bool is_changed = false;
    {
        const WITHOUT_SPARE_MEMORY without;
        is_changed = Wide_Choose_Size() && (!in_flight || (Wide_Activate() && !smooth_failed));
    }
    if (is_changed) {
        view_failed = false;
        used_wide = option_wide;
        used_smooth = option_smooth;
        used_to_screen = option_to_screen;
        used_3d = option_3d;
    }
    else {
        Debug_Info_Error("The view could not be changed. Going back to the one before.");
        if (in_flight) {
            Wide_Deactivate();
            Wide_Take_Back();
        }
        option_wide = used_wide;
        option_smooth = used_smooth;
        option_to_screen = used_to_screen;
        option_3d = used_3d;
        // What was in use is still there, so this needs no new memory, except for the pictures in between.
        const bool is_back = Wide_Choose_Size() && (!in_flight || Wide_Activate());
        view_failed = in_flight && smooth_failed;
        if (!is_back)
            Wide_Use_Original();
    }
    if (!in_flight)
        return is_changed;
    Wide_Keep_New();

    // Main and background cameras. The aspect is at +0x10 in the camera data, which the actor points to at +0x5C.
    for (DWORD offset : { 0x24428, 0x26860 }) {
        BYTE* camera = *(BYTE**)(space + offset);
        if (camera)
            *(DWORD*)(*(BYTE**)(camera + 0x5C) + 0x10) = view_aspect;
    }
    return is_changed;
}


// The added rows on the game's own options screen (Alt+O).
#define OPTION_ROW_X 210
#define OPTION_ROW_TEXT_X 240
static struct {
    const char* text;
    int y;
    bool* setting;
} option_rows[]{
    { "WIDESCREEN", 350, &option_wide },
    { "60 FPS", 370, &option_smooth },
    { "SHORT STORY WAITS", 390, &option_short_waits },
    { "NEW 3D GRAPHICS", 410, &option_3d },
};


//____________________________________________________________________________________________________
static void Options_Draw_Row(void* font, const char* text, int y, void* text_colours, int button_frame) {
    int button_y = y + 3;
    __asm {
        pushad
        push button_y
        push OPTION_ROW_X
        push button_frame
        mov eax, 0x51F9F4
        push dword ptr ds:[eax]
        push 0x4F1C60
        call p_draw_shape
        add esp, 0x14

        push 0
        push text_colours
        push text
        mov ecx, font
        mov ebx, y
        mov edx, OPTION_ROW_TEXT_X
        mov eax, 0x4F1C60
        call p_draw_text
        popad
    }
}


//_____________________________________________________________________________________________
static void __cdecl Options_Draw_Rows(BYTE* space, void* on_text_colours, void* off_text_colours) {
    for (auto& row : option_rows)
        Options_Draw_Row(*(void**)(space + 0x0C), row.setting == &option_smooth && option_smooth && option_to_screen ? "SCREEN FPS" : row.text, row.y, *row.setting ? on_text_colours : off_text_colours, *row.setting ? 0xD3 : 0xD4);
}


//______________________________
static void Options_Play_Click() {
    // Only when sound and space sound effects are both on, as the other rows do.
    if (!*(BYTE*)0x52E05A || !*(BYTE*)0x52E05D)
        return;
    __asm {
        pushad
        push 0
        push 0x40
        mov ecx, 1
        mov edx, 1
        mov ebx, 0x80
        mov eax, 0x51FA00
        mov eax, dword ptr ds:[eax]
        call p_play_sample
        popad
    }
}


// Returns TRUE if a row was clicked and the screen needs drawing again.
//_______________________________________________
static BOOL __cdecl Options_Check_Click(BYTE* space) {

    int mouse_x = *(short*)(space + 0x140);
    int mouse_y = *(short*)(space + 0x142);
    if (mouse_x <= OPTION_ROW_X || mouse_x >= OPTION_ROW_X + 28)
        return FALSE;

    for (auto& row : option_rows) {
        if (mouse_y > row.y && mouse_y < row.y + 15) {
            // This one goes from off to 60, then to the rate of the screen.
            if (row.setting == &option_smooth && option_smooth && !option_to_screen)
                option_to_screen = true;
            else {
                *row.setting = !*row.setting;
                if (row.setting == &option_smooth)
                    option_to_screen = false;
            }
            Options_Play_Click();
            return TRUE;
        }
    }
    return FALSE;
}


// The settings are used and saved once the options screen has closed.
//________________________________________
void __cdecl Wide_Options_Closed(BYTE* space) {

    if (option_short_waits != used_short_waits) {
        used_short_waits = option_short_waits;
        ConfigWriteInt(L"MAIN", L"SHORT_STORY_WAITS", option_short_waits);
    }

    const bool is_same = option_wide == used_wide && option_smooth == used_smooth && option_to_screen == used_to_screen && option_3d == used_3d;
    if (is_same && !view_failed)
        return;
    if (!Wide_Apply_Options(space) || is_same)
        return;
    // The game's own code called this, and cannot handle an exception.
    try {
        ConfigWriteInt(L"SPACE", L"NEW_3D", option_3d);
        ConfigWriteInt(L"SPACE", L"WIDE", option_wide);
        ConfigWriteInt(L"SPACE", L"SMOOTH", option_smooth);
        ConfigWriteInt(L"SPACE", L"SMOOTH_TO_SCREEN", option_to_screen);
    }
    catch (const std::exception&) {
        Debug_Info_Error("The view was changed, but the choice could not be saved.");
    }
}


// Between some main story steps the game waits, by counting down a hidden timer object while the player is in space.
// The count is read here at every take-off, so this also shortens a wait that is already running in a saved game.
// Mission slot 0 only ever holds the main story. Side missions keep their own timing.
//____________________________________________________________
static DWORD __cdecl Story_Wait_Updates(DWORD record_offset) {

    const BYTE* record = (const BYTE*)0x52F07C + record_offset;
    WORD updates = *(const WORD*)(record + 0x2E);
    bool story_timer = *(const WORD*)record == 0x86 && *(const WORD*)(record + 0x4A) == 0;

    if (!used_short_waits || !story_timer || updates <= short_wait_updates)
        return updates;
    Debug_Info("Story wait shortened from %d to %d updates", updates, short_wait_updates);
    return short_wait_updates;
}


//___________________________________________________
static void __declspec(naked) story_wait_hook(void) {
    __asm {
        push ecx
        push edx
        push eax
        call Story_Wait_Updates
        add esp, 0x4
        pop edx
        pop ecx
        ret
    }
}


// eax, ecx, edx and flags are free here. The text colour tables are on the options screen's stack.
//____________________________________________________
static void __declspec(naked) options_draw_hook(void) {
    __asm {
        pushad
        lea eax, [esp + 0x24 + 0x100]
        mov ecx, dword ptr ss:[esp + 0x24 + 0x268]
        push eax
        push ecx
        push esi
        call Options_Draw_Rows
        add esp, 0xC
        popad

        //re-insert original code
        pop eax
        push 0x1B1
        jmp eax
    }
}


// ebp is the options screen's "draw again" flag.
//_____________________________________________________
static void __declspec(naked) options_click_hook(void) {
    __asm {
        pushad
        push esi
        call Options_Check_Click
        add esp, 0x4
        test eax, eax
        popad
        jz not_clicked
        mov ebp, 1
        not_clicked:
        //re-insert original code
        mov eax, dword ptr ds:[esi + 0x13E]
        ret
    }
}


//___________________________________________________
static void __declspec(naked) wide_begin_hook(void) {
    __asm {
        pushad
        call Wide_Begin
        popad
        jmp p_brender_set_bounds_callback
    }
}


// The game clears depth between the background and main scene passes, but only inside its own 640x480 buffer.
//___________________________________________________
static void __declspec(naked) wide_depth_hook(void) {
    __asm {
        call p_clear_dirty_depth
        pushad
        call Wide_Clear_Depth
        popad
        ret
    }
}


//____________________________________________________
static void __declspec(naked) draw_stars_hook(void) {
    __asm {
        pushad
        push LAYER_STARS
        push eax
        push p_draw_stars
        call Layer_Draw
        add esp, 0xC
        popad
        ret
    }
}


//____________________________________________________
static void __declspec(naked) draw_dust_hook(void) {
    __asm {
        pushad
        push LAYER_DUST
        push eax
        push p_draw_dust
        call Layer_Draw
        add esp, 0xC
        popad
        ret
    }
}


//____________________________________________________
static void __declspec(naked) draw_markers_hook(void) {
    __asm {
        pushad
        push LAYER_MARKERS
        push eax
        push p_draw_markers
        call Layer_Draw
        add esp, 0xC
        popad
        ret
    }
}


//____________________________________________________
static void __declspec(naked) draw_flares_hook(void) {
    __asm {
        pushad
        push LAYER_FLARES
        push eax
        push p_draw_flares
        call Layer_Draw
        add esp, 0xC
        popad
        ret
    }
}


// eax = rect, edx = x1, ebx = y1, ecx = x2, stack = y2, colour, shades, shade bits, dash length.
//____________________________________________________
static void __declspec(naked) draw_line_hook(void) {
    __asm {
        cmp layer_active, 0
        jne layer_line

        //re-insert original code
        push esi
        push edi
        push ebp
        mov esi, dword ptr ss:[esp + 0x20]
        jmp p_draw_line_continue

        layer_line:
        pushad
        mov esi, dword ptr ss:[esp + 0x24]
        mov edi, dword ptr ss:[esp + 0x28]
        push edi
        push esi
        push ecx
        push ebx
        push edx
        call Layer_Line
        add esp, 0x14
        popad
        ret 0x14
    }
}


// Mixes the see-through parts of the HUD with the wide view.
//_______________________________________________________________
static void Wide_Compose_Glass(const HUD_GLASS& glass, BYTE* to_buff, LONG to_pitch) {

    const int units = GUI_WIDTH + 2 * glass.side;
    const float unit = (float)hud_width / GUI_WIDTH, left = hud_left - glass.side * unit - (glass.side ? 0.01f : 0.0f);
    for (UINT x = 0; x < wide_width; x++) {
        const int column = (int)floorf((x - left) / unit);
        if (column < 0 || column >= units)
            continue;
        for (UINT y = 0; y < wide_height; y++)
            if (const WORD mix = glass.pixels[(y * GUI_HEIGHT / wide_height) * units + column]) {
                BYTE& to = to_buff[(int)y * to_pitch + (int)x];
                to = glass.mixes[mix][to];
            }
    }
}


// Merge the wide 3D view with the 640x480 HUD. Colour index 0 in the HUD buffer is treated as see-through.
//_______________________________________________________________
void Wide_Compose(const BYTE* hud, BYTE* to_buff, LONG to_pitch, bool in_between) {

    const BYTE* scene = in_between ? Smooth_Colour() : wide_colour;
    float left = 0.0f, width = 0.0f;
    int side = 0;
    hud = Wide_Hud(hud, side, left, width);
    for (UINT y = 0; y < wide_height; y++)
        memcpy(to_buff + (int)y * to_pitch, scene + y * wide_width, wide_width);
    if (const HUD_GLASS* glass = Hud_Get_Glass())
        Wide_Compose_Glass(*glass, to_buff, to_pitch);
    if (side) {
        const int units = GUI_WIDTH + 2 * side;
        static std::vector<int> columns;
        columns.resize(wide_width);
        for (UINT x = 0; x < wide_width; x++)
            columns[x] = max(0, min((int)((x - left) * units / width), units - 1));
        for (UINT y = 0; y < wide_height; y++, to_buff += to_pitch) {
            const BYTE* row = hud + (y * GUI_HEIGHT / wide_height) * units;
            for (UINT x = 0; x < wide_width; x++)
                if (row[columns[x]])
                    to_buff[x] = row[columns[x]];
        }
        return;
    }

    for (UINT y = 0; y < wide_height; y++) {
        const BYTE* hud_row = hud + (y * GUI_HEIGHT / wide_height) * GUI_WIDTH;
        BYTE* to_hud = to_buff + hud_left;
        for (UINT x = 0; x < hud_width; x++) {
            BYTE pixel = hud_row[hud_x_map[x]];
            if (pixel)
                to_hud[x] = pixel;
        }
        to_buff += to_pitch;
    }
}


//________________________
void Modifications_Wide() {

    option_width = ConfigReadInt(L"SPACE", L"WIDE_WIDTH", CONFIG_SPACE_WIDE_WIDTH);
    option_height = ConfigReadInt(L"SPACE", L"WIDE_HEIGHT", CONFIG_SPACE_WIDE_HEIGHT);

    // Never narrower than 4:3.
    bool size_valid = option_width <= WIDE_MAX_DIMENSION && option_height <= WIDE_MAX_DIMENSION && option_height >= GUI_HEIGHT && option_width * 3 >= option_height * 4;
    if (!size_valid) {
        option_width = CONFIG_SPACE_WIDE_WIDTH;
        option_height = CONFIG_SPACE_WIDE_HEIGHT;
    }
    // Without a WIDE setting, having set a size means it is wanted.
    int wide_default = ConfigReadInt(L"SPACE", L"WIDE_WIDTH", 0) > 0 && size_valid ? 1 : CONFIG_SPACE_WIDE;
    option_wide = used_wide = ConfigReadInt(L"SPACE", L"WIDE", wide_default) == 1;
    option_smooth = used_smooth = ConfigReadInt(L"SPACE", L"SMOOTH", CONFIG_SPACE_SMOOTH) == 1;
    option_to_screen = used_to_screen = EFFECTS_BUILD >= 40 && ConfigReadInt(L"SPACE", L"SMOOTH_TO_SCREEN", CONFIG_SPACE_SMOOTH_TO_SCREEN) == 1;
    option_3d = used_3d = ConfigReadInt(L"SPACE", L"NEW_3D", CONFIG_SPACE_NEW_3D) == 1;
    const bool is_modern = EFFECTS_BUILD >= 21 && ConfigReadInt(L"SPACE", L"MODERN_LIGHT", CONFIG_SPACE_MODERN_LIGHT) == 1;
    Space3D_Set_Modern(is_modern);
    want_surfaces = EFFECTS_BUILD >= 22 && is_modern && ConfigReadInt(L"SPACE", L"SURFACE_MAPS", CONFIG_SPACE_SURFACE_MAPS) == 1;
    if (EFFECTS_BUILD >= 24)
        Modifications_Sky();
    Wide_Choose_Size();

    if (EFFECTS_BUILD >= 42) {
        Hud_Set_Layout((HUD_LAYOUT)ConfigReadInt(L"SPACE", L"HUD_LAYOUT", CONFIG_SPACE_HUD_LAYOUT));
        Hud_Set_Weapons_Panel(ConfigReadInt(L"SPACE", L"ONE_WEAPONS_PANEL", CONFIG_SPACE_ONE_WEAPONS_PANEL) == 1);
        Hud_Set_Nav_Panel(ConfigReadInt(L"SPACE", L"NAV_PANEL", CONFIG_SPACE_NAV_PANEL) == 1);
        Modifications_Hud();
    }

    // One minute at the rate the game updates in space.
    int space_hz = ConfigReadInt(L"SPACE", L"CYCLE_HZ_SPACE", CONFIG_SPACE_CYCLE_HZ_SPACE);
    short_wait_updates = 60 * (space_hz > 0 && space_hz <= 500 ? space_hz : CONFIG_SPACE_CYCLE_HZ_SPACE);
    option_short_waits = used_short_waits = ConfigReadInt(L"MAIN", L"SHORT_STORY_WAITS", CONFIG_MAIN_SHORT_STORY_WAITS) == 1;
    MemWrite8(0x43E023, 0x66, 0xE8);
    FuncWrite32(0x43E024, 0xF0AA808B, (DWORD)&story_wait_hook);
    MemWrite16(0x43E028, 0x0052, 0x9090);

    // The added rows on the options screen.
    MemWrite8(0x45D455, 0x68, 0xE8);
    FuncWrite32(0x45D456, 0x01B1, (DWORD)&options_draw_hook);
    MemWrite8(0x45D7B4, 0x8B, 0xE8);
    FuncWrite32(0x45D7B5, 0x00013E86, (DWORD)&options_click_hook);
    MemWrite8(0x45D7B9, 0x00, 0x90);

    FuncReplace32(0x4384D5, 0x03525A, (DWORD)&wide_begin_hook);
    FuncReplace32(0x439A71, 0x02009B, (DWORD)&wide_depth_hook);
    FuncReplace32(0x43BC28, 0x01DEE4, (DWORD)&wide_depth_hook);

    FuncReplace32(0x439A29, 0x01275F, (DWORD)&draw_stars_hook);
    FuncReplace32(0x43BBE0, 0x0105A8, (DWORD)&draw_stars_hook);
    FuncReplace32(0x439A7E, 0x01290A, (DWORD)&draw_dust_hook);
    FuncReplace32(0x43BC35, 0x010753, (DWORD)&draw_dust_hook);
    FuncReplace32(0x439AC4, 0x01A038, (DWORD)&draw_markers_hook);
    FuncReplace32(0x439ACC, 0x00C328, (DWORD)&draw_flares_hook);
    FuncReplace32(0x43BC73, 0x00A181, (DWORD)&draw_flares_hook);

    MemWrite8(0x46D086, 0x56, 0xE9);
    FuncWrite32(0x46D087, 0xE5895557, (DWORD)&draw_model_hook);

    MemWrite8(0x4661A0, 0x56, 0xE9);
    FuncWrite32(0x4661A1, 0x748B5557, (DWORD)&draw_line_hook);

    // On leaving space the game frees the buffer at 0x51FA20. Point it at the one it allocated.
    MemWrite32(0x43A761, 0x51FA20, (DWORD)&game_depth_pixels);

    Modifications_Smooth();
}
