// Connects the new navigation map (NavMap.cpp) to the game. It is off unless a mod has the feature "navmap-3d".
//
// The game's own map screen hands back one number, the destination of the player's ship. So does this one.
// The game runs on its own thread, apart from the window. Keys and mouse buttons cross over in a small queue without
// locks, because the window's thread suspends the game's thread when the player switches to another program.

#include "pch.h"

#include <atomic>
#include <memory>

#include "dark.h"
#include "Display_DX11.h"
#include "configTools.h"
#include "modifications.h"
#include "ModPack.h"
#include "Mod_NavMap.h"
#include "NavMap.h"
#include "SpaceTexture.h"
#include "Mod_Route.h"

#define NAV_POINTS 226
#define NAV_POINT_TABLE 0x4CC728    // 20 bytes each: x, y, z and other data
#define NAV_ROUTE_TABLE 0x4CDADC
#define NAV_PLANETS 18
#define NAV_PLANET_TABLE 0x4CC3C4   // 16 bytes each, starting with the point number
#define NAV_BASES 29
#define NAV_BASE_TABLE 0x4CC4E4     // 20 bytes each: type, unused, point number
#define NAV_BASE_TYPE_JUMP 0x12
#define NAV_CURRENT_POINT 0x52E2FC
#define NAV_TEXT 0x52D51C
#define NAV_TEXT_PLANETS 0x6A4
#define NAV_TEXT_BASES 0x6F4

#define SPACE_PLAYER 0x2785C
#define SPACE_SHIP_SIZE 0x3A0
#define SPACE_SHIP_DESTINATION 0x13B4

struct WINDOW_EVENT {
    NAVMAP_EVENT type;
    int value, x, y;
};
static WINDOW_EVENT window_events[256];
static std::atomic<unsigned> events_written{ 0 }, events_read{ 0 };
static std::atomic<bool> is_open{ false };
static BYTE* space_data = nullptr;


//_____________________________________________________________________________________________
bool NavMap_Window_Message(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {

    if (!is_open)
        return false;
    WINDOW_EVENT event{ NAVMAP_EVENT::key, 0, (short)LOWORD(lParam), (short)HIWORD(lParam) };
    switch (message) {
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        event.type = NAVMAP_EVENT::left_down;
        SetCapture(hwnd);
        break;
    case WM_LBUTTONUP:
        event.type = NAVMAP_EVENT::left_up;
        ReleaseCapture();
        break;
    case WM_RBUTTONDOWN:
    case WM_RBUTTONDBLCLK:
        event.type = NAVMAP_EVENT::right_down;
        SetCapture(hwnd);
        break;
    case WM_RBUTTONUP:
        event.type = NAVMAP_EVENT::right_up;
        ReleaseCapture();
        break;
    case WM_MOUSEWHEEL: {
        POINT point{ event.x, event.y };
        ScreenToClient(hwnd, &point);
        event = { NAVMAP_EVENT::wheel, GET_WHEEL_DELTA_WPARAM(wParam), point.x, point.y };
        break;
    }
    case WM_KEYDOWN:
        event.value = (int)wParam;
        break;
    default:
        return false;
    }
    const unsigned at = events_written.load(std::memory_order_relaxed);
    if (at - events_read.load(std::memory_order_acquire) < _countof(window_events)) {
        window_events[at % _countof(window_events)] = event;
        events_written.store(at + 1, std::memory_order_release);
    }
    // Let the game see buttons being released, so none stays down.
    return message != WM_LBUTTONUP && message != WM_RBUTTONUP;
}


// The codes the original map's search box takes.
//_________________________________________
static bool Enter_Code(const char* text) {

    auto is = [text](DWORD code) { return !_stricmp(text, (const char*)code); };
    if (is(0x4A12C5)) {         // REP ME UP
        for (int i = 0; i < 7; i++)
            *(WORD*)(space_data + 0x27896 + i * 2) = 0xFF;
        BYTE* ship = space_data + *(int*)(space_data + SPACE_PLAYER) * SPACE_SHIP_SIZE;
        const int type = *(short*)(ship + 0x11E8);
        for (int i = 0; i < 4; i++) {
            *(WORD*)(ship + 0x12DE + i * 2) = *(WORD*)(0x4C694E + type * 0x48);
            *(WORD*)(ship + 0x12E6 + i * 2) = *(WORD*)(0x4C6952 + type * 0x48);
        }
    }
    else if (is(0x4A12CF))      // PETY PETY
        *(DWORD*)(space_data + 0x278BC) = 0xA00;
    else if (is(0x4A12D9))      // NAPALM
        *(DWORD*)(space_data + 0x27A10) = 10;
    else if (is(0x4A12E0))      // CHILL OUT
        *(DWORD*)(space_data + 0x278B4) = 0;
    else if (is(0x4A12EA))      // NO TALENT
        *(DWORD*)(space_data + 0x27D0C) = 0;
    else
        return false;
    return true;
}


// Reads the planets' surfaces from SPACETEX.IFF, or a mod's copy of it. A planet that cannot be read is drawn without one.
//____________________________________________________________________________________
static void Read_Planets(NAVMAP_DATA& data, int picture_of_planet[NAV_PLANETS + 1]) {

    static const std::vector<std::string> files{ "pkar", "phep", "pbex", "pjan", "pcri", "pher", "phad", "panh", "mpet" };
    std::fill_n(picture_of_planet, NAV_PLANETS + 1, -1);
    BYTE palette[768];
    Palette_Get_RGB(palette);

    SpaceTexture_Read(Get_Game_File_Path("SPACETEX.IFF"), files, [&](size_t which, int width, int height, int row, const std::vector<BYTE>& pixels) {
        NAVMAP_PICTURE picture{ width, height };
        picture.pixels.reserve((size_t)width * height);
        for (int y = 0; y < height; y++)
            for (int x = 0; x < width; x++) {
                const BYTE* colour = &palette[pixels[y * row + x] * 3];
                picture.pixels.push_back(0xFF000000 | colour[0] << 16 | colour[1] << 8 | colour[2]);
            }
        picture_of_planet[which] = (int)data.pictures.size();
        data.pictures.push_back(std::move(picture));
    });
}


//__________________________________
static bool Open_Map(BYTE* space) {

    const MODPACK_SETTINGS* settings = Get_Mod_Feature("navmap-3d");
    if (!settings || !GetD3dDevice())
        return false;
    space_data = space;
    const BYTE* ship = space + *(int*)(space + SPACE_PLAYER) * SPACE_SHIP_SIZE;
    NAVMAP_DATA data{};
    data.settings = *settings;
    data.route = Route_Table();
    data.links = (const BYTE*)NAV_ROUTE_TABLE;
    data.here = *(short*)NAV_CURRENT_POINT;
    data.destination = *(short*)(ship + SPACE_SHIP_DESTINATION);
    if (data.destination < 0 || data.destination >= NAV_POINTS)
        data.destination = data.here;
    data.layers = ConfigReadInt(L"SPACE", L"NAV_MAP_LAYERS", -1);
    data.chart = ConfigReadInt(L"SPACE", L"NAV_MAP_CHART", 0) == 1;

    for (int i = 0; i < NAV_POINTS; i++) {
        const int* p = (const int*)(NAV_POINT_TABLE + i * 20);
        // The original map has x growing to the left.
        data.points.push_back({ (float)-p[0], (float)p[1], (float)p[2], NAVMAP_KIND::nav, L"", -1 });
    }
    const char* text = *(const char**)NAV_TEXT;
    auto name = [&](int point, NAVMAP_KIND kind, int entry) {
        if (point < 0 || point >= NAV_POINTS)
            return;
        data.points[point].kind = kind;
        for (const char* c = text + *(int*)(text + entry); *c && data.points[point].name.size() < 40; c++)
            data.points[point].name += (wchar_t)(BYTE)*c;
    };
    int pictures[NAV_PLANETS + 1];
    Read_Planets(data, pictures);
    for (int i = 0; i < NAV_PLANETS; i++) {
        const int point = *(short*)(NAV_PLANET_TABLE + i * 16);
        name(point, i < 8 ? NAVMAP_KIND::planet : NAVMAP_KIND::minor, NAV_TEXT_PLANETS + i * 4);
        if (point >= 0 && point < NAV_POINTS)       // The main planets are points 0 to 7, in the order of the files.
            data.points[point].picture = pictures[point < 8 ? point : 8];
    }
    for (int i = 0; i < NAV_BASES; i++) {
        const short* base = (const short*)(NAV_BASE_TABLE + i * 20);
        name(base[2], base[0] == NAV_BASE_TYPE_JUMP ? NAVMAP_KIND::jump : NAVMAP_KIND::base, NAV_TEXT_BASES + i * 4);
    }
    return NavMap_Open(std::move(data), Enter_Code);
}


// The voice which confirms a new destination. The original map says it when another point is chosen.
//______________________________________
static void Say_Destination(BYTE* space) {
    if (!*(const BYTE*)0x52E05A || !*(const BYTE*)0x52E05F)     // sound, voices
        return;
    __asm {
        pushad
        mov eax, space
        lea edx, [eax + 0x27CCC]
        mov ebx, 7
        xor ecx, ecx
        mov esi, 0x43C6A7
        call esi
        popad
    }
}


//______________________________________
BOOL __cdecl NavMap_Show(BYTE* space) {

    bool is_drawn = false;
    RenderTarget* surface = nullptr;
    UINT device = 0;
    try {
        if (!Open_Map(space))
            return FALSE;
        events_read = events_written.load();
        is_open = true;
        LARGE_INTEGER frequency, start, now;
        QueryPerformanceFrequency(&frequency);
        QueryPerformanceCounter(&start);

        while (!NavMap_Is_Finished()) {
            while (events_read.load(std::memory_order_relaxed) != events_written.load(std::memory_order_acquire)) {
                const WINDOW_EVENT event = window_events[events_read.load(std::memory_order_relaxed) % _countof(window_events)];
                events_read.fetch_add(1, std::memory_order_release);
                NavMap_Event(event.type, event.value, event.x, event.y);
            }
            POINT mouse;
            if (GetCursorPos(&mouse) && ScreenToClient(*p_p2_hWinMain, &mouse))
                NavMap_Mouse(mouse.x, mouse.y);

            if (!clientWidth || !clientHeight) {    // minimised
                Sleep(20);
                continue;
            }
            if (!surface || surface->GetWidth() != clientWidth || surface->GetHeight() != clientHeight || device != Display_Dx_Device_Number()) {
                NavMap_Release_Target();
                delete surface;
                surface = Try_Surface<RenderTarget>(0.0f, 0.0f, clientWidth, clientHeight, 32, 0x00000000);
                device = Display_Dx_Device_Number();
                if (!surface) {
                    if (Display_Dx_Is_Lost()) {
                        Display_Dx_Present(PRESENT_TYPE::nav_map);      // sets it up again
                        continue;
                    }
                    Debug_Info_Error("Navigation map: no memory for a picture of %u x %u, using the original map", clientWidth, clientHeight);
                    break;
                }
            }
            QueryPerformanceCounter(&now);
            if (!NavMap_Draw(surface->GetTexture(), (double)(now.QuadPart - start.QuadPart) / frequency.QuadPart)) {
                if (Display_Dx_Is_Lost()) {
                    Display_Dx_Present(PRESENT_TYPE::nav_map);      // sets it up again
                    continue;
                }
                Debug_Info_Error("Navigation map: drawing failed, using the original map");
                break;
            }
            is_drawn = true;
            surface_nav_map = surface;
            Display_Dx_Present(PRESENT_TYPE::nav_map);
            surface_nav_map = nullptr;
            Sleep(1);
        }
    }
    catch (const std::exception& error) {
        Debug_Info_Error("Navigation map: %s, using the original map", error.what());
        is_drawn = false;
    }
    is_open = false;
    const bool is_done = is_drawn && NavMap_Is_Finished();
    if (is_done) {
        const int destination = NavMap_Destination();
        if (destination >= 0 && destination < NAV_POINTS) {
            short& course = *(short*)(space + *(int*)(space + SPACE_PLAYER) * SPACE_SHIP_SIZE + SPACE_SHIP_DESTINATION);
            if (course != destination)
                Say_Destination(space);
            course = (short)destination;
        }
        ConfigWriteInt(L"SPACE", L"NAV_MAP_LAYERS", (int)NavMap_Layers());
        ConfigWriteInt(L"SPACE", L"NAV_MAP_CHART", NavMap_Is_Chart());
        // As the original does: have the whole screen redrawn, and put the mouse in the middle.
        int& count = *(int*)0x522E04;
        int* rect = (int*)(0x522E10 + count++ * 16);
        rect[0] = rect[1] = 0;
        rect[2] = 640;
        rect[3] = 480;
        __asm {
            pushad
            mov eax, 320
            mov edx, 240
            mov ecx, 0x4189C4
            call ecx
            popad
        }
    }
    NavMap_Close();
    delete surface;
    return is_done;
}
