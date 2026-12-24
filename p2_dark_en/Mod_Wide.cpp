// Optional widescreen space rendering, set with WIDE_WIDTH and WIDE_HEIGHT in the [SPACE] section.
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
#include "Mod_Smooth.h"

// BRender refuses pixelmaps larger than this.
#define WIDE_MAX_DIMENSION 2048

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
static UINT layer_width = 0;
static BYTE* layer = nullptr;
static BYTE* layer_scene = nullptr;
static bool layer_active = false;
static bool layer_has_scene = false;
static bool layer_patches_done = false;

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

static void* p_brender_set_bounds_callback = (void*)0x46D733;
static void* p_clear_dirty_depth = (void*)0x459B10;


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


//_______________________________________________________________
static void Layer_Call_Routine(void* routine, BYTE* space) {
    __asm {
        pushad
        mov eax, space
        call routine
        popad
    }
}


// Runs one of the game's drawing functions on the layer. When in-between frames are on it is run again for that
// picture, with everything it reads moved half way back.
//____________________________________________________________________________
static void __cdecl Layer_Draw(void* routine, BYTE* space, LAYER_KIND kind) {

    if (!wide_active) {
        Layer_Call_Routine(routine, space);
        return;
    }

    const bool with_scene = kind == LAYER_FLARES;
    BYTE* in_between = Smooth_Colour();
    if (in_between)
        Smooth_Before_Draw(kind, space);

    Layer_Begin(with_scene, wide_colour);
    Layer_Call_Routine(routine, space);
    Layer_End();
    Layer_Merge(wide_colour);

    if (!in_between)
        return;
    if (Smooth_Replay_Begin(kind, space)) {
        Layer_Begin(with_scene, in_between);
        Layer_Call_Routine(routine, space);
        Layer_End();
        Smooth_Replay_End(kind, space);
    }
    Layer_Merge(in_between);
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


// Move the centre and the right hand limits used by the redirected drawing functions.
//________________________________
static void Layer_Patch_Limits() {

    if (layer_patches_done)
        return;
    layer_patches_done = true;

    const DWORD width = layer_width;
    const DWORD centre = layer_width / 2;

    // background stars
    MemWrite32(0x44C1EB, 0x280, width);
    MemWrite32(0x44C23E, 0x2E4, width + 100);
    MemWrite32(0x44C279, 0x280, width);
    MemWrite32(0x44C36B, 0x140, centre);

    // lens flare positions and visibility check
    MemWrite32(0x445DAF, 0x140, centre);
    MemWrite32(0x445E82, 0x140, centre);
    float f_centre = (float)centre;
    DWORD centre_bits = 0;
    memcpy(&centre_bits, &f_centre, sizeof(centre_bits));
    MemWrite32(0x4A0DDC, 0x43A00000, centre_bits);

    // dust
    MemWrite32(0x44C742, 0x140, centre);
    MemWrite32(0x44C752, 0x27F, width - 1);

    // target and navigation markers
    MemWrite16(0x45412E, 0x140, (WORD)centre);
    MemWrite32(0x45419B, 0x2E4, width + 100);
    MemWrite32(0x4542A0, 0x280, width);
    MemWrite32(0x4543BC, 0x140, centre);
    MemWrite32(0x454407, 0x2E4, width + 100);
    MemWrite32(0x454434, 0x13B, centre - 5);
    MemWrite32(0x45443C, 0x145, centre + 5);
    MemWrite32(0x4546ED, 0x140, centre);
    MemWrite32(0x45474C, 0x2E4, width + 100);
    MemWrite32(0x4547E6, 0x280, width);
    MemWrite32(0x4549C0, 0x140, centre);
    MemWrite32(0x4549D4, 0x140, centre);
    MemWrite32(0x454A59, 0x140, centre);
}


// Called just after the game has filled in its colour and depth pixelmap structures.
//_________________________
static void Wide_Begin() {

    game_depth_pixels = *(DWORD*)0x51FA20;

    if (!wide_colour) {
        wide_colour = new (std::nothrow) BYTE[wide_width * wide_height];
        wide_depth = new (std::nothrow) WORD[wide_width * wide_height];
        hud_x_map = new (std::nothrow) int[hud_width];
        layer = new (std::nothrow) BYTE[layer_width * LAYER_HEIGHT];
        layer_scene = new (std::nothrow) BYTE[layer_width * LAYER_HEIGHT];
        if (!wide_colour || !wide_depth || !hud_x_map || !layer || !layer_scene) {
            delete[] wide_colour;
            delete[] wide_depth;
            delete[] hud_x_map;
            delete[] layer;
            delete[] layer_scene;
            layer = nullptr;
            layer_scene = nullptr;
            wide_colour = nullptr;
            wide_depth = nullptr;
            hud_x_map = nullptr;
            Debug_Info_Error("Wide_Begin: out of memory, using the original resolution.");
            return;
        }
        for (UINT x = 0; x < hud_width; x++)
            hud_x_map[x] = (int)(x * GUI_WIDTH / hud_width);
    }

    if (!Space2D_Surface_Recreate(wide_width, wide_height)) {
        Debug_Info_Error("Wide_Begin: surface creation failed, using the original resolution.");
        return;
    }

    // colour pixelmap: +0x04 pixels, +0x10 row_bytes, +0x18 width, +0x1A height
    *(BYTE**)0x51F9D4 = wide_colour;
    *(WORD*)0x51F9E0 = (WORD)wide_width;
    *(WORD*)0x51F9E8 = (WORD)wide_width;
    *(WORD*)0x51F9EA = (WORD)wide_height;

    // depth pixelmap, same layout with 16-bit pixels
    *(WORD**)0x51FA20 = wide_depth;
    *(WORD*)0x51FA2C = (WORD)(wide_width * sizeof(WORD));
    *(WORD*)0x51FA34 = (WORD)wide_width;
    *(WORD*)0x51FA36 = (WORD)wide_height;

    Layer_Patch_Limits();
    wide_active = true;
    Smooth_Begin(wide_width, wide_height, wide_colour);
    Wide_Clear_All();
    Debug_Info("Wide_Begin: %d x %d", wide_width, wide_height);
}


//______________
void Wide_End() {
    if (!wide_active)
        return;
    wide_active = false;
    Smooth_End();
    Space2D_Surface_Recreate(GUI_WIDTH, GUI_HEIGHT);
    Debug_Info("Wide_End");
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


// Merge the wide 3D view with the 640x480 HUD. Colour index 0 in the HUD buffer is treated as see-through.
//_______________________________________________________________
void Wide_Compose(const BYTE* hud, BYTE* to_buff, LONG to_pitch, bool in_between) {

    const BYTE* scene = in_between ? Smooth_Colour() : wide_colour;

    for (UINT y = 0; y < wide_height; y++) {
        memcpy(to_buff, scene + y * wide_width, wide_width);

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

    UINT width = ConfigReadInt(L"SPACE", L"WIDE_WIDTH", CONFIG_SPACE_WIDE_WIDTH);
    UINT height = ConfigReadInt(L"SPACE", L"WIDE_HEIGHT", CONFIG_SPACE_WIDE_HEIGHT);

    // Off unless both are valid, and never narrower than 4:3.
    if (width > WIDE_MAX_DIMENSION || height > WIDE_MAX_DIMENSION || height < GUI_HEIGHT || width * 3 < height * 4)
        return;

    wide_width = width & ~7u;
    wide_height = height;
    hud_width = wide_height * 4 / 3;
    if (hud_width > wide_width)
        hud_width = wide_width;
    hud_left = (wide_width - hud_width) / 2;
    // Even, so that it has an exact centre, and wide enough to reach both edges.
    layer_width = ((wide_width * LAYER_HEIGHT + wide_height - 1) / wide_height + 1) & ~1u;

    // Scale the game's own 1.33 camera aspect, so the centre 4:3 area matches the original projection.
    float aspect = 1.33f * ((float)wide_width / wide_height) / (4.0f / 3.0f);
    DWORD aspect_bits = 0;
    memcpy(&aspect_bits, &aspect, sizeof(aspect_bits));
    MemWrite32(0x438CB7, 0x3FAA3D71, aspect_bits);
    MemWrite32(0x44B143, 0x3FAA3D71, aspect_bits);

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

    MemWrite8(0x4661A0, 0x56, 0xE9);
    FuncWrite32(0x4661A1, 0x748B5557, (DWORD)&draw_line_hook);

    // On leaving space the game frees the buffer at 0x51FA20. Point it at the one it allocated.
    MemWrite32(0x43A761, 0x51FA20, (DWORD)&game_depth_pixels);

    Modifications_Smooth();
}
