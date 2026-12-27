/*
The MIT License (MIT)
Copyright © 2025 Matt Wells

Permission is hereby granted, free of charge, to any person obtaining a copy of this
software and associated documentation files (the “Software”), to deal in the
Software without restriction, including without limitation the rights to use, copy,
modify, merge, publish, distribute, sublicense, and/or sell copies of the Software,
and to permit persons to whom the Software is furnished to do so, subject to the
following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED “AS IS”, WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A
PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF
CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE
OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
*/

#include "pch.h"
#include <new>
#include <wrl/client.h>
#include <wincodec.h>

#include "Space3D.h"
#include "Display_DX11.h"

#include "modifications.h"
#include "memwrite.h"
#include "configTools.h"
#include "libvlc_Movies.h"
#include "dark.h"

using namespace DirectX;
using namespace DirectX::PackedVector;

using namespace std;
using Microsoft::WRL::ComPtr;

//vertex shaders
#include "shaders\compiled_h\VS_Basic.h"

//pixel shaders
#include "shaders\compiled_h\PS_Basic_Tex_32.h"
#include "shaders\compiled_h\PS_Basic_Tex_8.h"
#include "shaders\compiled_h\PS_Basic_Tex_8_masked.h"
#include "shaders\compiled_h\PS_Greyscale_Tex_32.h"
#include "shaders\compiled_h\PS_Brightness_Tex_32.h"
#include "shaders\compiled_h\PS_Basic_Tex_8_scan_lines.h"
#include "GamePause.h"
#include "HudDraw.h"
#include "NavMap.h"

#include <atomic>

// Films show their pictures from their own threads. Whoever draws, or changes the surfaces, holds this.
static CRITICAL_SECTION display_lock;
static const bool is_display_lock_made = (InitializeCriticalSection(&display_lock), true);

DISPLAY_LOCK::DISPLAY_LOCK() {
    EnterCriticalSection(&display_lock);
}
DISPLAY_LOCK::~DISPLAY_LOCK() {
    LeaveCriticalSection(&display_lock);
}

//Direct3D device and swap chain.
ID3D11Device* g_d3dDevice = nullptr;
ID3D11Device2* g_d3dDevice2 = nullptr;
ID3D11DeviceContext* g_d3dDeviceContext = nullptr;
ID3D11DeviceContext2* g_d3dDeviceContext2 = nullptr;
IDXGISwapChain* g_d3dSwapChain = nullptr;
IDXGISwapChain1* g_d3dSwapChain1 = nullptr;

//Render target view for the back buffer of the swap chain.
ID3D11RenderTargetView* g_d3dRenderTargetView = nullptr;
//Depth/stencil view for use as a depth buffer.
ID3D11DepthStencilView* g_d3dDepthStencilView = nullptr;
//A texture to associate to the depth stencil view.
ID3D11Texture2D* g_d3dDepthStencilBuffer = nullptr;

//Define the functionality of the depth/stencil stages.
ID3D11DepthStencilState* g_d3dDepthStencilState = nullptr;
//Define the functionality of the rasterizer stage.
ID3D11RasterizerState* g_d3dRasterizerState = nullptr;
D3D11_VIEWPORT g_Viewport = { 0 };


//max texture dimensions defined by driver
UINT max_texDim = 8192;


// Shader data
ID3D11VertexShader* pd3dVertexShader_Main = nullptr;
ID3D11InputLayout* pd3dVS_InputLayout_Main = nullptr;

ID3D11PixelShader* pd3d_PS_Basic_Tex_32 = nullptr;
ID3D11PixelShader* pd3d_PS_Basic_Tex_8 = nullptr;
ID3D11PixelShader* pd3d_PS_Basic_Tex_8_masked = nullptr;
ID3D11PixelShader* pd3d_PS_Greyscale_Tex_32 = nullptr;
ID3D11PixelShader* pd3d_PS_Brightness_Tex_32 = nullptr;
ID3D11PixelShader* pd3d_PS_Basic_Tex_8_scan_lines = nullptr;

ID3D11SamplerState* pd3dPS_SamplerState_Point = nullptr;
ID3D11SamplerState* pd3dPS_SamplerState_Linear = nullptr;

ID3D11BlendState* pBlendState_Zero = nullptr;
ID3D11BlendState* pBlendState_One = nullptr;
ID3D11BlendState* pBlendState_Two = nullptr;
ID3D11BlendState* pBlendState_Three = nullptr;
ID3D11BlendState* pBlendState_Four = nullptr;

//every texture is drawn to a basic quad so uses the same index buffer;
ID3D11Buffer* pVB_Quad_IndexBuffer = nullptr;
ID3D11Buffer* pVB_Quad_Line_IndexBuffer = nullptr;

BUFFER_DX* palette_buff_data = nullptr;
XMFLOAT4 pal_mask_movie_text = { 0.0f,0.0f,0.0f,0.0f };
XMFLOAT4 pal_mask_cockpit_hud = { 1.0f,0.0f,0.0f,0.0f };

BUFFER_DX* colour_options_buff_data = nullptr;
COLOUR_BUFF_DATA colour_options_buff;

PAL_DX* main_pal = nullptr;
DrawSurface8_RT* surface_gui = nullptr;
DrawSurface* surface_space3D = nullptr;
DrawSurface8_RT* surface_space2D = nullptr;
static DrawSurface8_RT* surface_space2D_before = nullptr;   // while a new one is tried
RenderTarget* surface_movieTGV = nullptr;

RenderTarget* rt_display = nullptr;
RenderTarget* rt_display2 = nullptr;

PRESENT_TYPE last_present_type = PRESENT_TYPE::gui;


//_______________________________
void Reset_DX11_Shader_Defaults() {
    //set vetex shader stuff
    g_d3dDeviceContext->VSSetShader(pd3dVertexShader_Main, nullptr, 0);
    g_d3dDeviceContext->IASetInputLayout(pd3dVS_InputLayout_Main);
    //set index buffer stuff
    g_d3dDeviceContext->IASetIndexBuffer(pVB_Quad_IndexBuffer, DXGI_FORMAT_R16_UINT, 0);
    g_d3dDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    //set blend state
    //g_d3dDeviceContext->PSSetSamplers(0, 1, &pd3dPS_SamplerState_Point);
    g_d3dDeviceContext->OMSetBlendState(pBlendState_One, nullptr, -1);

    if (main_pal) {
        ID3D11ShaderResourceView* palTex = main_pal->GetShaderResourceView();
        g_d3dDeviceContext->PSSetShaderResources(1, 1, &palTex);
        palette_buff_data->SetForRenderPS(g_d3dDeviceContext, 0, 0);
    }

}


//___________________________________________
void Shader_SetPaletteData(XMFLOAT4 pal_data) {

    if (palette_buff_data)
        palette_buff_data->UpdateData(g_d3dDeviceContext, 0, &pal_data);
}


//_________________________________________
static void Colour_Options_Buffer_Destroy() {

    if (colour_options_buff_data)
        delete colour_options_buff_data;
    colour_options_buff_data = nullptr;
    Debug_Info("Colour_Options_Buffer_Destroy Done");
}


//______________________________________
static void Colour_Options_Buffer_Init() {

    if (colour_options_buff_data == nullptr) {
        colour_options_buff_data = new BUFFER_DX(1, true, sizeof(COLOUR_BUFF_DATA));
        colour_options_buff_data->SetForRenderPS(g_d3dDeviceContext, 0, 1);
        colour_options_buff.colour_val = { 0,0,0  ,1.0f };
        colour_options_buff.colour_opt = { 1.0f, 1.0f,0,0 };
        colour_options_buff_data->UpdateData(g_d3dDeviceContext, 0, &colour_options_buff);
    }
}


//___________________________________
void Set_Brigtness_Level(float level) {

    if (level < 0.0f)
        level = 0.0f;
    else if (level > 1.0f)
        level = 1.0f;
    if (colour_options_buff_data == nullptr) {
        colour_options_buff_data = new BUFFER_DX(1, true, sizeof(COLOUR_BUFF_DATA));
        colour_options_buff_data->SetForRenderPS(g_d3dDeviceContext, 0, 1);
    }

    colour_options_buff.colour_opt.x = level;
    colour_options_buff_data->UpdateData(g_d3dDeviceContext, 0, &colour_options_buff);
}


//________________________________________
void Set_Scanline_Tex_Height(float height) {

    if (colour_options_buff_data == nullptr) {
        colour_options_buff_data = new BUFFER_DX(1, true, sizeof(COLOUR_BUFF_DATA));
        colour_options_buff_data->SetForRenderPS(g_d3dDeviceContext, 0, 1);
    }

    colour_options_buff.colour_opt.w = height;
    colour_options_buff_data->UpdateData(g_d3dDeviceContext, 0, &colour_options_buff);
}

//_________________________
static void Palette_Setup() {

    if (main_pal == nullptr)
        main_pal = new PAL_DX(256, true);

    if (main_pal) {
        ID3D11ShaderResourceView* palTex = main_pal->GetShaderResourceView();
        g_d3dDeviceContext->PSSetShaderResources(1, 1, &palTex);
    }
    palette_buff_data = new BUFFER_DX(1, true, sizeof(PALETTE_BUFF_DATA));
    palette_buff_data->SetForRenderPS(g_d3dDeviceContext, 0, 0);
    Debug_Info("Palette_Setup Done");
}


//___________________________
static void Palette_Destroy() {
    if (main_pal)
        delete main_pal;
    main_pal = nullptr;

    if (palette_buff_data)
        delete palette_buff_data;
    palette_buff_data = nullptr;
    Debug_Info("Palette_Destroy Done");
}


//__________________________________________________________________
void Palette_Clear_Colour3(BYTE* p_pal_buff, DWORD brightness_shift) {

    if (main_pal)
        main_pal->Clear_Colour(p_pal_buff, brightness_shift);
}


//___________________________________________________________________________________________________
void Palette_Set_Entries3(DWORD dwBase, DWORD dwNumEntries, BYTE* p_pal_buff, DWORD brightness_shift) {

    if (main_pal)
        main_pal->SetPalEntries( dwBase, dwNumEntries, p_pal_buff, brightness_shift);
}


//___________________________________________________________________________________________________
void Palette_Get_Entries(DWORD dwBase, DWORD dwNumEntries, DWORD* p_pal_buff, DWORD brightness_shift) {

    if (main_pal)
        main_pal->GetPalEntries(dwBase, dwNumEntries, p_pal_buff, brightness_shift);
}


//___________________________________________________________________________________________________
void Palette_Get_Entries3(DWORD dwBase, DWORD dwNumEntries, BYTE* p_pal_buff, DWORD brightness_shift) {

    if (main_pal)
        main_pal->GetPalEntries3(dwBase, dwNumEntries, p_pal_buff, brightness_shift);
}


//___________________________________________
void Set_Space2D_Surface_SamplerState_Point() {

    if (surface_space2D)
        surface_space2D->Set_Default_SamplerState(pd3dPS_SamplerState_Point);
    Debug_Info("Set Space2D Sampler State - Point");
}


//_________________________________________________
void Set_Space2D_Surface_SamplerState_From_Config() {

    if (!surface_space2D)
        return;
    
    ID3D11SamplerState* pd3dPS_SamplerState = pd3dPS_SamplerState_Linear;
    static BOOL is_linear_upcaling_hud = ConfigReadInt(L"MAIN", L"ENABLE_LINEAR_UPSCALING_HUD", CONFIG_MAIN_ENABLE_LINEAR_UPSCALING_HUD);
    
    if (!is_linear_upcaling_hud)
        pd3dPS_SamplerState = pd3dPS_SamplerState_Point;

    if (surface_space2D->Get_Default_SamplerState() != pd3dPS_SamplerState) {
        surface_space2D->Set_Default_SamplerState(pd3dPS_SamplerState);
        Debug_Info("Reset Space2D Sampler State - Default");
    }
}


// False if one of them could not be made as a whole. Nothing may be drawn with it then.
//_________________________________________________
static bool Surfaces_Setup(UINT width, UINT height) {

    if (surface_gui == nullptr) {
        surface_gui = new DrawSurface8_RT(0, 0, GUI_WIDTH, GUI_HEIGHT, 32, 0x00000000, true, 0);
        surface_gui->Keep_Copy();
        surface_gui->ScaleTo((float)width, (float)height, SCALE_TYPE::fit);
        if (!ConfigReadInt(L"MAIN", L"ENABLE_LINEAR_UPSCALING_GUI", CONFIG_MAIN_ENABLE_LINEAR_UPSCALING_GUI))
            surface_gui->Set_Default_SamplerState(pd3dPS_SamplerState_Point);
    }
    if (surface_space2D == nullptr) {
        surface_space2D = new DrawSurface8_RT(0, 0, GUI_WIDTH, GUI_HEIGHT, 32, 0x00000000, false, 0);
        surface_space2D->ScaleTo((float)width, (float)height, SCALE_TYPE::fit);
        if (!ConfigReadInt(L"MAIN", L"ENABLE_LINEAR_UPSCALING_HUD", CONFIG_MAIN_ENABLE_LINEAR_UPSCALING_HUD))
            surface_space2D->Set_Default_SamplerState(pd3dPS_SamplerState_Point);
    }
    if (surface_space3D == nullptr) {
        surface_space3D = new DrawSurface(0, 0, width, height, 8, 0x00000000);
    }
    if (!surface_gui->Is_Complete() || !surface_space2D->Is_Complete() || !surface_space3D->Is_Complete()) {
        Debug_Info_Error("Surfaces_Setup: the graphics card has no room for the pictures of the game");
        return false;
    }
    Debug_Info("Surfaces_Setup Done");
    return true;
}


//__________________________________________________
static void Surfaces_Resize(UINT width, UINT height) {

    if (surface_gui)
        surface_gui->ScaleTo((float)width, (float)height);

    if (surface_movieTGV)
        surface_movieTGV->ScaleTo((float)width, (float)height);

    if (pMovie_vlc)
        pMovie_vlc->SetScale();

    if (surface_space2D)
        surface_space2D->ScaleTo((float)width, (float)height);
    
    DrawSurface* const surface = Try_Surface<DrawSurface>(0.0f, 0.0f, width, height, 8, 0x00000000);
    if (surface) {
        delete surface_space3D;
        surface_space3D = surface;
    }
    else
        Debug_Info_Error("Surfaces_Resize: no surface of %u x %u", width, height);

    if (surface_space3D)
        Debug_Info("Surfaces_Resize Done - space w:%d, h:%d", surface_space3D->GetWidth(), surface_space3D->GetHeight());
}


//____________________________
static void Surfaces_Destroy() {

    if (surface_gui)
        delete surface_gui;
    surface_gui = nullptr;

    if (surface_movieTGV)
        delete surface_movieTGV;
    surface_movieTGV = nullptr;

    if (surface_space2D)
        delete surface_space2D;
    surface_space2D = nullptr;
    delete surface_space2D_before;
    surface_space2D_before = nullptr;

    if (surface_space3D)
        delete surface_space3D;
    surface_space3D = nullptr;

    Debug_Info("Surfaces_Destroy Done");
}


//_________________________________
static void RenderTargets_Destroy() {

    if (rt_display)
        delete rt_display;
    rt_display = nullptr;
    if (rt_display2)
        delete rt_display2;
    rt_display2 = nullptr;
}


//___________________________________________________
BOOL Space2D_Surface_Try(UINT width, UINT height) {

    if (!g_d3dDevice)
        return FALSE;
    // The right size alone means nothing: one that could not be made as a whole has it too.
    if (surface_space2D && surface_space2D->GetWidth() == width && surface_space2D->GetHeight() == height && surface_space2D->Is_Complete())
        return TRUE;

    DISPLAY_LOCK lock;
    DrawSurface8_RT* const surface = Try_Surface<DrawSurface8_RT>(0.0f, 0.0f, width, height, 32, 0x00000000, false, 0);
    static bool has_failed = false;         // said once, as this is also asked for at every picture
    if (!surface) {
        if (!has_failed)
            Debug_Info_Error("Space2D_Surface: no surface of %u x %u", width, height);
        has_failed = true;
        return FALSE;
    }
    has_failed = false;
    surface->ScaleTo((float)clientWidth, (float)clientHeight, SCALE_TYPE::fit);
    if (surface_space2D)
        surface->Set_Default_SamplerState(surface_space2D->Get_Default_SamplerState());
    // Of several tries only the first one replaced something that was in use.
    if (surface_space2D_before)
        delete surface_space2D;
    else
        surface_space2D_before = surface_space2D;
    surface_space2D = surface;
    return TRUE;
}


//____________________________
void Space2D_Surface_Keep() {

    DISPLAY_LOCK lock;
    delete surface_space2D_before;
    surface_space2D_before = nullptr;
}


//____________________________
void Space2D_Surface_Back() {

    DISPLAY_LOCK lock;
    if (!surface_space2D_before)
        return;
    delete surface_space2D;
    surface_space2D = surface_space2D_before;
    surface_space2D_before = nullptr;
    surface_space2D->ScaleTo((float)clientWidth, (float)clientHeight, SCALE_TYPE::fit);
}


//___________________________________________________
BOOL Space2D_Surface_Recreate(UINT width, UINT height) {

    const BOOL is_there = Space2D_Surface_Try(width, height);
    if (is_there)
        Space2D_Surface_Keep();
    return is_there;
}


//____________________________________
DrawSurface8_RT* Get_Space2D_Surface() {

    return surface_space2D;
}


RenderTarget* surface_nav_map = nullptr;

static std::atomic<bool> is_device_lost{ false };
static std::atomic<UINT> device_number{ 1 };
static HWND display_window = nullptr;

//________________________
bool Display_Dx_Is_Lost() {
    DISPLAY_LOCK lock;
    return is_device_lost || (g_d3dDevice && g_d3dDevice->GetDeviceRemovedReason() != S_OK);
}


//______________________________
UINT Display_Dx_Device_Number() {
    return device_number;
}


//________________________
bool Display_Dx_Recover() {

    if (!is_device_lost)
        return true;
    if (!Pause_Is_Game_Thread())
        return false;       // a film's picture is left out meanwhile

    if (pMovie_vlc)
        pMovie_vlc->Device_Lost();
    {
        DISPLAY_LOCK lock;
        std::vector<BYTE> gui;
        PAL_DX::CONTENT palette{};
        const bool has_palette = main_pal != nullptr;
        const COLOUR_BUFF_DATA colours = colour_options_buff;
        UINT space_width = GUI_WIDTH, space_height = GUI_HEIGHT;
        bool is_sharp = false;
        try {
            if (surface_gui)
                gui = surface_gui->Get_Copy();
        }
        catch (const std::bad_alloc&) {     // the menu is empty until the game draws it again
        }
        if (main_pal)
            main_pal->Get_Content(palette);
        if (surface_space2D) {
            space_width = surface_space2D->GetWidth();
            space_height = surface_space2D->GetHeight();
            is_sharp = surface_space2D->Get_Default_SamplerState() == pd3dPS_SamplerState_Point;
        }
        // The driver can need some seconds until it works again.
        bool is_good = false;
        for (int i = 0; i < 40 && !is_good; i++) {
            if (i)
                Sleep(250);
            HudDraw_Release_Target();
            NavMap_Release_Target();
            Display_Dx_Destroy();
            is_good = Display_Dx_Setup(display_window, clientWidth, clientHeight) != 0 && Space2D_Surface_Recreate(space_width, space_height);
        }
        if (!is_good) {
            Debug_Info_Error("The graphics device cannot be set up again");
            MessageBoxA(nullptr, "The graphics card does not work any more, so Privateer 2 has to close.\n\nYour saved games are not affected.", "Privateer 2", MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
            ExitProcess(1);
        }
        if (has_palette)
            main_pal->Set_Content(palette);
        colour_options_buff = colours;
        colour_options_buff_data->UpdateData(g_d3dDeviceContext, 0, &colour_options_buff);
        surface_gui->Set_Copy(gui);
        surface_space2D->Set_Default_SamplerState(is_sharp ? pd3dPS_SamplerState_Point : pd3dPS_SamplerState_Linear);
        device_number++;
        is_device_lost = false;
        Debug_Info_Error("The graphics device was set up again");
    }
    if (pMovie_vlc)
        pMovie_vlc->Pause(false);
    return true;
}

// False while the window's own picture buffers do not have the size of the window.
static bool is_window_ready = true;
// How long that lasts. Whatever makes the buffers whole again ends it, so that a later failure gets its own ten seconds.
static ULONGLONG window_failed_since, window_failed_last;
static void Window_Is_Whole() {
    is_window_ready = true;
    window_failed_since = window_failed_last = 0;
}
static bool Window_Targets_Setup();

// Tried again before each picture. If it does not work for ten seconds the game ends, with a message. Only time in which it was
// tried counts: while no pictures are drawn nobody knows whether it would work.
//___________________________________
static bool Window_Is_Ready_Again() {

    if (window_failed_last && GetTickCount64() - window_failed_last > 2000)
        window_failed_since = 0;
    if (Window_Targets_Setup())
        return true;
    if (is_device_lost) {
        window_failed_since = window_failed_last = 0;
        return false;       // all of it is set up again before the next picture
    }
    window_failed_last = GetTickCount64();
    if (!window_failed_since)
        window_failed_since = window_failed_last;
    if (window_failed_last - window_failed_since < 10000) {
        Sleep(20);
        return false;
    }
    Debug_Info_Error("The window has no picture buffers any more");
    MessageBoxA(nullptr, "The graphics card has no memory for the picture any more, so Privateer 2 has to close.\n\nYour saved games are not affected.", "Privateer 2", MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
    ExitProcess(1);
}


// Both pictures have the size of the window. The first is drawn to, the second gets a copy of it, which is shown with the brightness.
// With only one of them the copy is left out, which looks the same. With none the game draws to the window, without the brightness.
//________________________________________
static void RenderTargets_Setup() {

    static bool is_told = false;
    if (!rt_display)
        rt_display = Try_Surface<RenderTarget>(0.0f, 0.0f, clientWidth, clientHeight, 32, 0x00000000);
    if (!rt_display2)
        rt_display2 = Try_Surface<RenderTarget>(0.0f, 0.0f, clientWidth, clientHeight, 32, 0x00000000);
    if (rt_display && rt_display2) {
        is_told = false;
        return;
    }
    if (!is_told)
        Debug_Info_Error("Present: no memory for %s of the two pictures of %u x %u, tried again each time", rt_display || rt_display2 ? "one" : "both", clientWidth, clientHeight);
    is_told = true;
    if (!rt_display) {
        rt_display = rt_display2;
        rt_display2 = nullptr;
    }
}


//________________________________________________
void Display_Dx_Present(PRESENT_TYPE present_type) {
    Pause_Point();      // before anything is in use
    const UINT device = device_number;
    if (!Display_Dx_Recover() || (device != device_number && present_type == PRESENT_TYPE::nav_map))
        return;             // the map makes its surface again for the next picture
    DISPLAY_LOCK lock;
    if (!g_d3dDeviceContext || !clientWidth || !clientHeight)
        return;
    if (!is_window_ready && !Window_Is_Ready_Again())
        return;
    if (!g_d3dRenderTargetView)
        return;

    last_present_type = present_type;

    float colour[4]{ 0.0f,0.0f,0.0f,0.0f };
    g_d3dDeviceContext->ClearRenderTargetView(g_d3dRenderTargetView, colour);
    g_d3dDeviceContext->ClearDepthStencilView(g_d3dDepthStencilView, D3D11_CLEAR_DEPTH, 1.0f, 0);

    RenderTargets_Setup();
    if (rt_display) {
        rt_display->ClearRenderTarget(g_d3dDepthStencilView);
        rt_display->SetRenderTarget(g_d3dDepthStencilView);
    }
    else {
        g_d3dDeviceContext->OMSetRenderTargets(1, &g_d3dRenderTargetView, g_d3dDepthStencilView);
        Set_ViewPort((long)clientWidth, (long)clientHeight);
    }

    if (present_type == PRESENT_TYPE::space) {
        if (surface_space2D) 
            surface_space2D->Display();
    }
    else if (present_type == PRESENT_TYPE::nav_map) {
        if (surface_nav_map)
            surface_nav_map->Display(pd3d_PS_Basic_Tex_32);
    }
    else {
        if (present_type == PRESENT_TYPE::movie) {
            if (pMovie_vlc) {
#if LIBVLC_VERSION_INT >= LIBVLC_VERSION(4, 0, 0, 0)
                RenderTarget* surface = pMovie_vlc->Get_Currently_Playing_Surface();
                //For some strange reason I have to set the clipping rect to the movie surface dimensions when they are less than the display dimensions.
                //Not sure if this is vlc related.
                //To-Do - Check for this issue in later versions. Current version = vlc-4.0.0-dev-win32-3db080cb
                if (surface) {
                    UINT surface_w = surface->GetWidth();
                    UINT surface_h = surface->GetHeight();
                    if (surface_w < clientWidth)
                        surface_w = clientWidth;
                    if (surface_h < clientHeight)
                        surface_h = clientHeight;
                    D3D11_RECT rect{ 0,0,(LONG)surface_w ,(LONG)surface_h };
                    g_d3dDeviceContext->RSSetScissorRects(1, &rect);
                }
#else
                DrawSurface* surface = pMovie_vlc->Get_Surface();
#endif
                if (surface)
                    surface->Display();
            }
            else if (surface_movieTGV)
                surface_movieTGV->Display();

        }
        if (surface_gui) {
            surface_gui->Display();
        }
    }
    
    if (rt_display2) {
        rt_display2->ClearRenderTarget(g_d3dDepthStencilView);
        rt_display2->SetRenderTarget(g_d3dDepthStencilView);
        rt_display->Display(pd3d_PS_Basic_Tex_32);
    }
    if (rt_display) {
        g_d3dDeviceContext->OMSetRenderTargets(1, &g_d3dRenderTargetView, g_d3dDepthStencilView);
        g_d3dDeviceContext->OMSetDepthStencilState(g_d3dDepthStencilState, 0);
        (rt_display2 ? rt_display2 : rt_display)->Display(pd3d_PS_Brightness_Tex_32);
    }

    HRESULT hr = g_d3dSwapChain->Present(1, 0);
#ifdef TEST_DEVICE_LOST
    static int pictures = 0;
    if (++pictures % 200 == 0)
        hr = DXGI_ERROR_DEVICE_REMOVED;
#endif
    if (FAILED(hr)) {
        if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
            Debug_Info_Error("Present: the graphics device is lost: %X", g_d3dDevice->GetDeviceRemovedReason());
            is_device_lost = true;      // made again before the next picture
        }
        else
            Debug_Info_Critical_Error("Present Failed.");
    }
}


//_______________________
void Display_Dx_Present() {

    Display_Dx_Present(last_present_type);
}


ID3D11Device* GetD3dDevice() {

    return g_d3dDevice;
}
ID3D11DeviceContext* GetD3dDeviceContext() {

    return g_d3dDeviceContext;
}

ID3D11RenderTargetView* GetRenderTargetView() {

    return g_d3dRenderTargetView;
}
ID3D11DepthStencilView* GetDepthStencilView() {

    return g_d3dDepthStencilView;
}
ID3D11DepthStencilState* GetDepthStencilState() {

    return g_d3dDepthStencilState;
}


//________________________________________
void Set_ViewPort(long width, long height) {

    D3D11_VIEWPORT Viewport{};
    Viewport.Width = static_cast<float>(width);
    Viewport.Height = static_cast<float>(height);
    Viewport.TopLeftX = 0.0f;
    Viewport.TopLeftY = 0.0f;
    Viewport.MinDepth = 0.0f;
    Viewport.MaxDepth = 1.0f;
    g_d3dDeviceContext->RSSetViewports(1, &Viewport);

    D3D11_RECT rect{ 0,0,width ,height };
    g_d3dDeviceContext->RSSetScissorRects(1, &rect);
}


//____________________________________________________________
void Set_ViewPort(float x, float y, float width, float height) {

    D3D11_VIEWPORT Viewport{};
    Viewport.Width = width;
    Viewport.Height = height;
    Viewport.TopLeftX = x;
    Viewport.TopLeftY = y;
    Viewport.MinDepth = 0.0f;
    Viewport.MaxDepth = 1.0f;
    g_d3dDeviceContext->RSSetViewports(1, &Viewport);

    D3D11_RECT rect{ (LONG)x,(LONG)y, (LONG)x + (LONG)width , (LONG)y + (LONG)height };
    g_d3dDeviceContext->RSSetScissorRects(1, &rect);
}


//______________________
bool Shader_Main_Setup() {

    HRESULT hr = S_OK;

    if (!pd3dVertexShader_Main) {
        hr = g_d3dDevice->CreateVertexShader(pVS_Basic_mem, sizeof(pVS_Basic_mem), nullptr, &pd3dVertexShader_Main);
        if (FAILED(hr)) {
            Debug_Info_Error("CreateVertexShader Failed.");
            return false;
        }
    }
    if (!pd3dVS_InputLayout_Main) {
        // Create the input layout for the vertex shader.
        D3D11_INPUT_ELEMENT_DESC vertexLayoutDesc[] = {
            { "POSITION", 0,  DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 }
        };

        hr = g_d3dDevice->CreateInputLayout(vertexLayoutDesc, _countof(vertexLayoutDesc), pVS_Basic_mem, sizeof(pVS_Basic_mem), &pd3dVS_InputLayout_Main);
        if (FAILED(hr)) {
            Debug_Info_Error("CreateInputLayout Failed.");
            return false;
        }
    }
    if (!pVB_Quad_IndexBuffer) {
        WORD Indicies[6]{
        0,// Top left.
        1,// Bottom left.
        2,// Bottom right.
        3,// Top right.
        0,// Top left.
        2 };// Bottom right.
        
        D3D11_SUBRESOURCE_DATA InitData;
        ZeroMemory(&InitData, sizeof(D3D11_SUBRESOURCE_DATA));

        //Create and initialize the index buffer.
        D3D11_BUFFER_DESC indexBufferDesc;
        ZeroMemory(&indexBufferDesc, sizeof(D3D11_BUFFER_DESC));

        indexBufferDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
        indexBufferDesc.ByteWidth = sizeof(WORD) * _countof(Indicies);
        indexBufferDesc.CPUAccessFlags = 0;
        indexBufferDesc.Usage = D3D11_USAGE_DEFAULT;
        InitData.pSysMem = Indicies;

        HRESULT hr = g_d3dDevice->CreateBuffer(&indexBufferDesc, &InitData, &pVB_Quad_IndexBuffer);
        if (FAILED(hr)) {
            return false;
        }
    }

    if (!pVB_Quad_Line_IndexBuffer) {
        WORD Indicies[5] {
        0,// Bottom left.
        1,// Top left. 
        2,// Top right.
        3,// Bottom Right.
        4 };// Bottom left.
        
        D3D11_SUBRESOURCE_DATA InitData;
        ZeroMemory(&InitData, sizeof(D3D11_SUBRESOURCE_DATA));

        //Create and initialize the index buffer.
        D3D11_BUFFER_DESC indexBufferDesc;
        ZeroMemory(&indexBufferDesc, sizeof(D3D11_BUFFER_DESC));

        indexBufferDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
        indexBufferDesc.ByteWidth = sizeof(WORD) * _countof(Indicies);
        indexBufferDesc.CPUAccessFlags = 0;
        indexBufferDesc.Usage = D3D11_USAGE_DEFAULT;
        InitData.pSysMem = Indicies;

        HRESULT hr = g_d3dDevice->CreateBuffer(&indexBufferDesc, &InitData, &pVB_Quad_Line_IndexBuffer);
        if (FAILED(hr)) {
            return false;
        }
    }
    //set vetex shader stuff
    g_d3dDeviceContext->VSSetShader(pd3dVertexShader_Main, nullptr, 0);
    g_d3dDeviceContext->IASetInputLayout(pd3dVS_InputLayout_Main);
    //set index buffer stuff
    g_d3dDeviceContext->IASetIndexBuffer(pVB_Quad_IndexBuffer, DXGI_FORMAT_R16_UINT, 0);
    g_d3dDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);

    if (!pd3d_PS_Basic_Tex_32) {
        hr = g_d3dDevice->CreatePixelShader(pPS_Basic_Tex_32_mem, sizeof(pPS_Basic_Tex_32_mem), nullptr, &pd3d_PS_Basic_Tex_32);
        if (FAILED(hr))
            Debug_Info_Error("CreatePixelShader Failed - pd3d_PS_Basic_Tex_32.");
    }
    if (!pd3d_PS_Basic_Tex_8) {
        hr = g_d3dDevice->CreatePixelShader(pPS_Basic_Tex_8_mem, sizeof(pPS_Basic_Tex_8_mem), nullptr, &pd3d_PS_Basic_Tex_8);
        if (FAILED(hr))
            Debug_Info_Error("CreatePixelShader Failed - pd3d_PS_Basic_Tex_8.");
    }
    if (!pd3d_PS_Basic_Tex_8_masked) {
        hr = g_d3dDevice->CreatePixelShader(pPS_Basic_Tex_8_masked_mem, sizeof(pPS_Basic_Tex_8_masked_mem), nullptr, &pd3d_PS_Basic_Tex_8_masked);
        if (FAILED(hr))
            Debug_Info_Error("CreatePixelShader Failed - pd3d_PS_Basic_Tex_8_masked.");
    }
    if (!pd3d_PS_Greyscale_Tex_32) {
        hr = g_d3dDevice->CreatePixelShader(pPS_Greyscale_Tex_32_mem, sizeof(pPS_Greyscale_Tex_32_mem), nullptr, &pd3d_PS_Greyscale_Tex_32);
        if (FAILED(hr))
            Debug_Info_Error("CreatePixelShader Failed - pd3d_PS_Greyscale.");
    }
    if (!pd3d_PS_Brightness_Tex_32) {
        hr = g_d3dDevice->CreatePixelShader(pPS_Brightness_Tex_32_mem, sizeof(pPS_Brightness_Tex_32_mem), nullptr, &pd3d_PS_Brightness_Tex_32);
        if (FAILED(hr))
            Debug_Info_Error("CreatePixelShader Failed - pd3d_PS_Brightness_Tex_32.");
    }
    if (!pd3d_PS_Basic_Tex_8_scan_lines) {
        hr = g_d3dDevice->CreatePixelShader(pPS_Basic_Tex_8_scan_lines_mem, sizeof(pPS_Basic_Tex_8_scan_lines_mem), nullptr, &pd3d_PS_Basic_Tex_8_scan_lines);
        if (FAILED(hr))
            Debug_Info_Error("CreatePixelShader Failed - pd3d_PS_Basic_Tex_8_masked.");
    }

    //Create sampler states for texture sampling in the pixel shader.
    if (!pd3dPS_SamplerState_Point || !pd3dPS_SamplerState_Linear) {
        D3D11_SAMPLER_DESC samplerDesc;
        ZeroMemory(&samplerDesc, sizeof(D3D11_SAMPLER_DESC));

        samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        samplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        samplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        samplerDesc.MipLODBias = 0.0f;
        samplerDesc.MaxAnisotropy = 1;
        samplerDesc.ComparisonFunc = D3D11_COMPARISON_ALWAYS;
        samplerDesc.BorderColor[0] = 1.0f;
        samplerDesc.BorderColor[1] = 1.0f;
        samplerDesc.BorderColor[2] = 1.0f;
        samplerDesc.BorderColor[3] = 1.0f;
        samplerDesc.MinLOD = 0;
        samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;

        if (!pd3dPS_SamplerState_Point) {
            hr = g_d3dDevice->CreateSamplerState(&samplerDesc, &pd3dPS_SamplerState_Point);
            if (FAILED(hr)) {
                Debug_Info_Error("CreateSamplerState Point Failed: %X", hr);
                return false;
            }
        }
        if (!pd3dPS_SamplerState_Linear) {
            samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
            hr = g_d3dDevice->CreateSamplerState(&samplerDesc, &pd3dPS_SamplerState_Linear);
            if (FAILED(hr)) {
                Debug_Info_Error("CreateSamplerState Linear Failed: %X", hr);
                return false;
            }
        }
    }
    g_d3dDeviceContext->PSSetSamplers(0, 1, &pd3dPS_SamplerState_Point);

    //Create blend states.
    if (!pBlendState_Zero || !pBlendState_One || !pBlendState_Two || !pBlendState_Three || !pBlendState_Four) {
        D3D11_BLEND_DESC blendStateDesc;
        ZeroMemory(&blendStateDesc, sizeof(D3D11_BLEND_DESC));
        blendStateDesc.AlphaToCoverageEnable = FALSE;
        blendStateDesc.IndependentBlendEnable = FALSE;
        blendStateDesc.RenderTarget[0].BlendEnable = FALSE;
        blendStateDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
        blendStateDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        blendStateDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        blendStateDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        blendStateDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
        blendStateDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        blendStateDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

        if (!pBlendState_Zero)
            hr = g_d3dDevice->CreateBlendState(&blendStateDesc, &pBlendState_Zero);
        blendStateDesc.RenderTarget[0].BlendEnable = TRUE;
        if (!pBlendState_One)
            hr = g_d3dDevice->CreateBlendState(&blendStateDesc, &pBlendState_One);
        if (!pBlendState_Two) {
            blendStateDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_MAX;
            hr = g_d3dDevice->CreateBlendState(&blendStateDesc, &pBlendState_Two);
        }
        if (!pBlendState_Three) {
            //blendStateDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
            blendStateDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
            blendStateDesc.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
            blendStateDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
            blendStateDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
            blendStateDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
            hr = g_d3dDevice->CreateBlendState(&blendStateDesc, &pBlendState_Three);
        }
        if (!pBlendState_Four) {
            blendStateDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
            blendStateDesc.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
            blendStateDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
            hr = g_d3dDevice->CreateBlendState(&blendStateDesc, &pBlendState_Four);
        }
        g_d3dDeviceContext->OMSetBlendState(pBlendState_One, nullptr, -1);
    }

    if (hr != S_OK)
        return false;
    return true;
}


//________________________
void Shader_Main_Destroy() {

    if (pd3dVertexShader_Main)
        pd3dVertexShader_Main->Release();
    pd3dVertexShader_Main = nullptr;

    if (pd3dVS_InputLayout_Main)
        pd3dVS_InputLayout_Main->Release();
    pd3dVS_InputLayout_Main = nullptr;

    if (pd3d_PS_Basic_Tex_32)
        pd3d_PS_Basic_Tex_32->Release();
    pd3d_PS_Basic_Tex_32 = nullptr;

    if (pd3d_PS_Basic_Tex_8)
        pd3d_PS_Basic_Tex_8->Release();
    pd3d_PS_Basic_Tex_8 = nullptr;

    if (pd3d_PS_Basic_Tex_8_masked)
        pd3d_PS_Basic_Tex_8_masked->Release();
    pd3d_PS_Basic_Tex_8_masked = nullptr;

    if (pd3d_PS_Greyscale_Tex_32)
        pd3d_PS_Greyscale_Tex_32->Release();
    pd3d_PS_Greyscale_Tex_32 = nullptr;

    if (pd3d_PS_Brightness_Tex_32)
        pd3d_PS_Brightness_Tex_32->Release();
    pd3d_PS_Brightness_Tex_32 = nullptr;

    if (pd3d_PS_Basic_Tex_8_scan_lines)
        pd3d_PS_Basic_Tex_8_scan_lines->Release();
    pd3d_PS_Basic_Tex_8_scan_lines = nullptr;

    if (pd3dPS_SamplerState_Point)
        pd3dPS_SamplerState_Point->Release();
    pd3dPS_SamplerState_Point = nullptr;
    if (pd3dPS_SamplerState_Linear)
        pd3dPS_SamplerState_Linear->Release();
    pd3dPS_SamplerState_Linear = nullptr;

    if (pBlendState_Zero)
        pBlendState_Zero->Release();
    pBlendState_Zero = nullptr;
    if (pBlendState_One)
        pBlendState_One->Release();
    pBlendState_One = nullptr;
    if (pBlendState_Two)
        pBlendState_Two->Release();
    pBlendState_Two = nullptr;
    if (pBlendState_Three)
        pBlendState_Three->Release();
    pBlendState_Three = nullptr;
    if (pBlendState_Four)
        pBlendState_Four->Release();
    pBlendState_Four = nullptr;


    if (pVB_Quad_IndexBuffer)
        pVB_Quad_IndexBuffer->Release();
    pVB_Quad_IndexBuffer = nullptr;


    if (pVB_Quad_Line_IndexBuffer)
        pVB_Quad_Line_IndexBuffer->Release();
    pVB_Quad_Line_IndexBuffer = nullptr;

    Colour_Options_Buffer_Destroy();
}



//_______________________
void Display_Dx_Destroy() {

    DISPLAY_LOCK lock;

    Space3D_Destroy();
    Palette_Destroy();
    Surfaces_Destroy();
    RenderTargets_Destroy();

    if (g_d3dDeviceContext)
        g_d3dDeviceContext->ClearState();

    if (g_d3dDepthStencilView != nullptr) {
        g_d3dDepthStencilView->Release();
        g_d3dDepthStencilView = nullptr;
    }
    if (g_d3dRenderTargetView != nullptr) {
        g_d3dRenderTargetView->Release();
        g_d3dRenderTargetView = nullptr;
    }
    if (g_d3dDepthStencilBuffer != nullptr) {
        g_d3dDepthStencilBuffer->Release();
        g_d3dDepthStencilBuffer = nullptr;
    }
    if (g_d3dDepthStencilState != nullptr) {
        g_d3dDepthStencilState->Release();
        g_d3dDepthStencilState = nullptr;
    }
    if (g_d3dRasterizerState != nullptr) {
        g_d3dRasterizerState->Release();
        g_d3dRasterizerState = nullptr;
    }
    if (g_d3dSwapChain1 != nullptr) {
        g_d3dSwapChain1->Release();
        g_d3dSwapChain1 = nullptr;
    }
    if (g_d3dSwapChain != nullptr) {
        g_d3dSwapChain->Release();
        g_d3dSwapChain = nullptr;
        // The window can only have a new one once this one is really gone, which otherwise happens later.
        if (g_d3dDeviceContext)
            g_d3dDeviceContext->Flush();
    }
    if (g_d3dDeviceContext2 != nullptr) {
        g_d3dDeviceContext2->Release();
        g_d3dDeviceContext2 = nullptr;
    }
    if (g_d3dDeviceContext != nullptr) {
        g_d3dDeviceContext->Release();
        g_d3dDeviceContext = nullptr;
    }
    if (g_d3dDevice2 != nullptr) {
        g_d3dDevice2->Release();
        g_d3dDevice2 = nullptr;
    }
    if (g_d3dDevice != nullptr) {
        g_d3dDevice->Release();
        g_d3dDevice = nullptr;
    }

    Shader_Main_Destroy();

    Debug_Info("Display_Dx_Destroy Done");
}



//______________________________________________________________________________________________________
//Finds the refresh rate for the primary video card and monitor using the choosen screen width and height.
//This function utilizes code taken from a tutorial at http://www.rastertek.com/, http://www.rastertek.com/dx11s2tut03.html
static bool GetRefreshRate(DXGI_FORMAT format, UINT screenWidth, UINT screenHeight, DXGI_RATIONAL* refreshRate) {

    IDXGIFactory* factory = nullptr;
    IDXGIAdapter* adapter = nullptr;
    IDXGIOutput* adapterOutput = nullptr;

    //Create a DirectX graphics interface factory.
    HRESULT result = CreateDXGIFactory(__uuidof(IDXGIFactory), (void**)&factory);
    if (FAILED(result))
        return false;


    //Use the factory to create an adapter for the primary graphics interface (video card).
    result = factory->EnumAdapters(0, &adapter);
    if (FAILED(result))
        return false;

    //Enumerate the primary adapter output (monitor).
    result = adapter->EnumOutputs(0, &adapterOutput);
    if (FAILED(result))
        return false;

    UINT numModes = 0;
    //Get the number of modes that fit the DXGI_FORMAT_R8G8B8A8_UNORM display format for the adapter output (monitor).
    result = adapterOutput->GetDisplayModeList(format, DXGI_ENUM_MODES_INTERLACED, &numModes, nullptr);
    if (FAILED(result))
        return false;

    //Create a list to hold all the possible display modes for this monitor/video card combination.
    DXGI_MODE_DESC* displayModeList = new DXGI_MODE_DESC[numModes];


    // Now fill the display mode list structures.
    result = adapterOutput->GetDisplayModeList(format, DXGI_ENUM_MODES_INTERLACED, &numModes, displayModeList);
    if (FAILED(result))
        return false;


    // Now go through all the display modes and find the one that matches the screen width and height.
    // When a match is found store the numerator and denominator of the refresh rate for that monitor.
    bool matchFound = false;
    for (UINT i = 0; i < numModes; i++) {
        if (displayModeList[i].Width == screenWidth && displayModeList[i].Height == screenHeight) {
            refreshRate->Numerator = displayModeList[i].RefreshRate.Numerator;
            refreshRate->Denominator = displayModeList[i].RefreshRate.Denominator;
            matchFound = true;
        }
    }


     // Release the display mode list.
    delete[] displayModeList;
    displayModeList = nullptr;

    // Release the adapter output.
    adapterOutput->Release();
    adapterOutput = nullptr;

    // Release the adapter.
    adapter->Release();
    adapter = nullptr;

    // Release the factory.
    factory->Release();
    factory = nullptr;

    return matchFound;
}


//__________________________________________________________________
BOOL Get_Monitor_Refresh_Rate(HWND hwnd, DXGI_RATIONAL* refreshRate) {

    if (!refreshRate)
        return FALSE;
    HMONITOR hmon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO monInfo;
    ZeroMemory(&monInfo, sizeof(MONITORINFO));
    monInfo.cbSize = sizeof(MONITORINFO);
    if (GetMonitorInfoA(hmon, &monInfo)) {
        UINT scrWidth = monInfo.rcMonitor.right - monInfo.rcMonitor.left;
        UINT scrHeight = monInfo.rcMonitor.bottom - monInfo.rcMonitor.top;
        if (!GetRefreshRate(DXGI_FORMAT_B8G8R8A8_UNORM, scrWidth, scrHeight, refreshRate)) {
            refreshRate->Numerator = 60, refreshRate->Denominator = 1;
            return FALSE;
        }
        return TRUE;
    }
    refreshRate->Numerator = 60, refreshRate->Denominator = 1;
    return FALSE;
}


//_______________________________________________________
BOOL Display_Dx_Setup(HWND hwnd, UINT width, UINT height) {
    display_window = hwnd;

    HRESULT hr = S_OK;
    
    //HMONITOR hmon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);
    //MONITORINFO monInfo;
    //ZeroMemory(&monInfo, sizeof(MONITORINFO));
   // monInfo.cbSize = sizeof(MONITORINFO);
    //if (!GetMonitorInfoA(hmon, &monInfo))
    //    Debug_Info_Error("DxSetup - Failed to GetMonitorInfoA.");
   //UINT scrWidth = monInfo.rcMonitor.right - monInfo.rcMonitor.left;
    //UINT scrHeight = monInfo.rcMonitor.bottom - monInfo.rcMonitor.top;

    //Creates a device that supports BGRA formats (DXGI_FORMAT_B8G8R8A8_UNORM and DXGI_FORMAT_B8G8R8A8_UNORM_SRGB).
    UINT deviceFlags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;// | D3D11_CREATE_DEVICE_SINGLETHREADED;

#if defined(_DEBUG)
    // If the project is in a debug build, enable debugging via SDK Layers.
    deviceFlags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

    D3D_FEATURE_LEVEL featureLevels[] = {
        //To-Do DON'T FORGET TO TURN THESE BACK ON-------------------------------------------------------------------------------------------------------------------------------------------------------------------
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0,
        D3D_FEATURE_LEVEL_9_3,
        D3D_FEATURE_LEVEL_9_2,
        D3D_FEATURE_LEVEL_9_1
    };

    //Create the DX 11 device and context.
    hr = D3D11CreateDevice(
        nullptr, //use the default adapter.
        D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        deviceFlags,
        featureLevels,
        ARRAYSIZE(featureLevels),
        D3D11_SDK_VERSION,
        &g_d3dDevice, //The created device.
        nullptr,
        &g_d3dDeviceContext //The created device context.
    );
    if (FAILED(hr)) {
        Debug_Info_Critical_Error("DxSetup - Failed D3D11CreateDevice.");
        return 0;
    }

    //Get the maximum texture size of the supported feature level - large game map render targets are tiled to this limit. 
    D3D_FEATURE_LEVEL currentFeatureLevel = g_d3dDevice->GetFeatureLevel();

    if (currentFeatureLevel == D3D_FEATURE_LEVEL_9_1 || currentFeatureLevel == D3D_FEATURE_LEVEL_9_2)
        max_texDim = 2048;
    else if (currentFeatureLevel == D3D_FEATURE_LEVEL_9_3)
        max_texDim = 4096;
    else if (currentFeatureLevel == D3D_FEATURE_LEVEL_10_1 || currentFeatureLevel == D3D_FEATURE_LEVEL_10_0)
        max_texDim = 8192;
    else max_texDim = 16384;

    //testing
    //max_texDim = 512;


    // Get the DXGI factory from the device.
    IDXGIFactory1* dxgiFactory = nullptr;

    IDXGIDevice* dxgiDevice = nullptr;
    hr = g_d3dDevice->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgiDevice));
    if (SUCCEEDED(hr)) {
        IDXGIAdapter* adapter = nullptr;
        hr = dxgiDevice->GetAdapter(&adapter);
        if (SUCCEEDED(hr)) {
            hr = adapter->GetParent(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&dxgiFactory));
            adapter->Release();
        }
        dxgiDevice->Release();
    }

    if (FAILED(hr)) {
        Debug_Info_Critical_Error("DxSetup - Failed Obtain DXGI factory.");
        Display_Dx_Destroy();
        return 0;
    }

    UINT bufferCount = 2;
    //Create the swap chain.
    IDXGIFactory2* dxgiFactory2 = nullptr;
    hr = dxgiFactory->QueryInterface(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(&dxgiFactory2));
    if (dxgiFactory2) {
        //DirectX 11.1 or later
        hr = g_d3dDevice->QueryInterface(__uuidof(ID3D11Device2), reinterpret_cast<void**>(&g_d3dDevice2));
        if (SUCCEEDED(hr))
            (void)g_d3dDeviceContext->QueryInterface(__uuidof(ID3D11DeviceContext2), reinterpret_cast<void**>(&g_d3dDeviceContext2));


        DXGI_SWAP_CHAIN_DESC1 sd = {};
        sd.Width = width;
        sd.Height = height;
        sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.Stereo = false;
        sd.SampleDesc.Count = 1;
        sd.SampleDesc.Quality = 0;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.BufferCount = bufferCount;
        sd.Scaling = DXGI_SCALING_NONE;
        sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        sd.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;// DXGI_ALPHA_MODE_IGNORE;
        sd.Flags = 0;
        hr = dxgiFactory2->CreateSwapChainForHwnd(g_d3dDevice, hwnd, &sd, nullptr, nullptr, &g_d3dSwapChain1);
        if (SUCCEEDED(hr))
            hr = g_d3dSwapChain1->QueryInterface(__uuidof(IDXGISwapChain), reinterpret_cast<void**>(&g_d3dSwapChain));
        dxgiFactory2->Release();
    }
    else {
        //DirectX 11.0
        DXGI_SWAP_CHAIN_DESC sd = {};
        sd.BufferCount = bufferCount;
        sd.BufferDesc.Width = width;
        sd.BufferDesc.Height = height;
        sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        //GetRefreshRate(DXGI_FORMAT_R8G8B8A8_UNORM, scrWidth, scrHeight, &sd.BufferDesc.RefreshRate);
        Get_Monitor_Refresh_Rate(hwnd, &sd.BufferDesc.RefreshRate);
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        sd.OutputWindow = hwnd;
        sd.SampleDesc.Count = 1;
        sd.SampleDesc.Quality = 0;
        sd.Windowed = TRUE;

        hr = dxgiFactory->CreateSwapChain(g_d3dDevice, &sd, &g_d3dSwapChain);
    }

    //prevent DXGI from resizing the window when pressing Alt+Enter.
    dxgiFactory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_WINDOW_CHANGES | DXGI_MWA_NO_ALT_ENTER);

    dxgiFactory->Release();

    if (FAILED(hr)) {
        Debug_Info_Critical_Error("DxSetup - Failed CreateSwapChainForHwnd.");
        Display_Dx_Destroy();
        return 0;
    }

    /* The ID3D11Device must have multithread protection */
    ID3D10Multithread* pMultithread = nullptr;
    hr = g_d3dDevice->QueryInterface(__uuidof(ID3D10Multithread), (void**)&pMultithread);
    if (SUCCEEDED(hr)) {
        pMultithread->SetMultithreadProtected(TRUE);
        pMultithread->Release();
    }



    //Initialize the back buffer of the swap chain and associate it to a render target view.
    ID3D11Texture2D* backBuffer = nullptr;
    hr = g_d3dSwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (LPVOID*)&backBuffer);
    if (FAILED(hr)) {
        Debug_Info_Critical_Error("DxSetup - Failed GetBuffer.");
        Display_Dx_Destroy();
        return 0;
    }

    hr = g_d3dDevice->CreateRenderTargetView(backBuffer, nullptr, &g_d3dRenderTargetView);
    if (backBuffer != nullptr)
        backBuffer->Release();
    backBuffer = nullptr;
    if (FAILED(hr)) {
        Debug_Info_Critical_Error("DxSetup - Failed CreateRenderTargetView.");
        Display_Dx_Destroy();
        return 0;
    }

    //Create the depth buffer for use with the depth/stencil view.
    D3D11_TEXTURE2D_DESC depthStencilBufferDesc;
    ZeroMemory(&depthStencilBufferDesc, sizeof(D3D11_TEXTURE2D_DESC));

    depthStencilBufferDesc.ArraySize = 1;
    depthStencilBufferDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    depthStencilBufferDesc.CPUAccessFlags = 0;
    depthStencilBufferDesc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    depthStencilBufferDesc.Width = width;
    depthStencilBufferDesc.Height = height;
    depthStencilBufferDesc.MipLevels = 1;
    depthStencilBufferDesc.SampleDesc.Count = 1;
    depthStencilBufferDesc.SampleDesc.Quality = 0;
    depthStencilBufferDesc.Usage = D3D11_USAGE_DEFAULT;

    hr = g_d3dDevice->CreateTexture2D(&depthStencilBufferDesc, nullptr, &g_d3dDepthStencilBuffer);
    if (FAILED(hr)) {
        Debug_Info_Critical_Error("DxSetup - Create DepthStencilBuffer Failed");
        Display_Dx_Destroy();
        return 0;
    }

    hr = g_d3dDevice->CreateDepthStencilView(g_d3dDepthStencilBuffer, nullptr, &g_d3dDepthStencilView);
    if (FAILED(hr)) {
        Debug_Info_Critical_Error("DxSetup - Create DepthStencilView Failed");
        Display_Dx_Destroy();
        return 0;
    }

    //Setup depth/stencil state.
    D3D11_DEPTH_STENCIL_DESC depthStencilStateDesc;
    ZeroMemory(&depthStencilStateDesc, sizeof(D3D11_DEPTH_STENCIL_DESC));

    //Create a depth stencil state for 2D rendering.
    depthStencilStateDesc.DepthEnable = FALSE;
    depthStencilStateDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    depthStencilStateDesc.DepthFunc = D3D11_COMPARISON_LESS;
    depthStencilStateDesc.StencilEnable = TRUE;
    depthStencilStateDesc.StencilReadMask = 0xFF;
    depthStencilStateDesc.StencilWriteMask = 0xFF;
    depthStencilStateDesc.FrontFace.StencilFailOp = D3D11_STENCIL_OP_KEEP;
    depthStencilStateDesc.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_INCR;
    depthStencilStateDesc.FrontFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
    depthStencilStateDesc.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
    depthStencilStateDesc.BackFace.StencilFailOp = D3D11_STENCIL_OP_KEEP;
    depthStencilStateDesc.BackFace.StencilDepthFailOp = D3D11_STENCIL_OP_DECR;
    depthStencilStateDesc.BackFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
    depthStencilStateDesc.BackFace.StencilFunc = D3D11_COMPARISON_ALWAYS;

    hr = g_d3dDevice->CreateDepthStencilState(&depthStencilStateDesc, &g_d3dDepthStencilState);


    //Setup rasterizer state.
    D3D11_RASTERIZER_DESC RSDesc;
    memset(&RSDesc, 0, sizeof(D3D11_RASTERIZER_DESC));
    RSDesc.FillMode = D3D11_FILL_SOLID;
    RSDesc.CullMode = D3D11_CULL_BACK;
    RSDesc.FrontCounterClockwise = FALSE;
    RSDesc.DepthBias = 0;
    RSDesc.SlopeScaledDepthBias = 0.0f;
    RSDesc.DepthBiasClamp = 0;
    RSDesc.DepthClipEnable = TRUE;
    RSDesc.ScissorEnable = TRUE;
    RSDesc.AntialiasedLineEnable = FALSE;
    RSDesc.MultisampleEnable = FALSE;

    ID3D11RasterizerState* pRState = nullptr;
    hr = g_d3dDevice->CreateRasterizerState(&RSDesc, &pRState);
    if (FAILED(hr)) {
        Debug_Info_Critical_Error("DxSetup - Failed CreateRasterizerState.");
        Display_Dx_Destroy();
        return 0;
    }
    g_d3dDeviceContext->RSSetState(pRState);
    pRState->Release();

    Set_ViewPort(width, height);
    SetScreenProjectionMatrix_XM(width, height);

    if (!Shader_Main_Setup()) {
        Debug_Info_Critical_Error("DxSetup - Shader_Main_Setup Failed.");
        Display_Dx_Destroy();
        return 0;
    }

    bool is_complete = false;
    try {
        Colour_Options_Buffer_Init();
        Palette_Setup();
        is_complete = Surfaces_Setup(width, height) && main_pal->isTexture() && main_pal->GetShaderResourceView() && colour_options_buff_data->GetBuffer(0) && palette_buff_data->GetBuffer(0);
    }
    catch (const std::bad_alloc&) {
    }
    if (!is_complete) {
        Debug_Info_Error("DxSetup - no room for the surfaces.");
        Display_Dx_Destroy();
        return 0;
    }

    Window_Is_Whole();
    Debug_Info("Display_Dx_Setup Done");
    return 1;
}



//_____________________________________________
static bool Window_Targets_Setup() {

    g_d3dDeviceContext->OMSetRenderTargets(0, 0, 0);
    //Release all outstanding references to its back buffers.
    if (g_d3dRenderTargetView)
        g_d3dRenderTargetView->Release();
    g_d3dRenderTargetView = nullptr;

    static bool is_told = false;        // said once, as this is tried again before each picture
    auto say = [](const char* what, HRESULT result) {
        if (!is_told)
            Debug_Info_Error("Window_Targets_Setup - Failed %s: %X", what, result);
        is_told = true;
    };
    bool is_good = true;
    HRESULT hr;
    //Preserve the existing number of buffers in the swap chain and format.
    //Use the client windows width and height.
    hr = g_d3dSwapChain->ResizeBuffers(0, 0, 0, DXGI_FORMAT_UNKNOWN, 0);
    if (hr != S_OK) {
        say("ResizeBuffers", hr);
        is_good = false;
        if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
            is_device_lost = true;
    }

    //Get buffer and create a render-target-view.
    ID3D11Texture2D* pBuffer = nullptr;
    hr = g_d3dSwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&pBuffer);
    if (hr != S_OK)
        say("GetBuffer", hr);

    if (pBuffer != nullptr)
        hr = g_d3dDevice->CreateRenderTargetView(pBuffer, nullptr, &g_d3dRenderTargetView);
    if (hr != S_OK || !g_d3dRenderTargetView) {
        say("CreateRenderTargetView", hr);
        is_good = false;
    }
    if (pBuffer)
        pBuffer->Release();

    //Resize the stencil buffer
    if (g_d3dDepthStencilBuffer != nullptr) {
        g_d3dDepthStencilBuffer->Release();
        g_d3dDepthStencilBuffer = nullptr;
    }
    if (g_d3dDepthStencilView != nullptr) {
        g_d3dDepthStencilView->Release();
        g_d3dDepthStencilView = nullptr;
    }


    //Create the depth buffer for use with the depth/stencil view.
    D3D11_TEXTURE2D_DESC depthStencilBufferDesc;
    ZeroMemory(&depthStencilBufferDesc, sizeof(D3D11_TEXTURE2D_DESC));

    depthStencilBufferDesc.ArraySize = 1;
    depthStencilBufferDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    depthStencilBufferDesc.CPUAccessFlags = 0; // No CPU access required.
    depthStencilBufferDesc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    depthStencilBufferDesc.Width = clientWidth;
    depthStencilBufferDesc.Height = clientHeight;
    depthStencilBufferDesc.MipLevels = 1;
    depthStencilBufferDesc.SampleDesc.Count = 1;
    depthStencilBufferDesc.SampleDesc.Quality = 0;
    depthStencilBufferDesc.Usage = D3D11_USAGE_DEFAULT;

    hr = g_d3dDevice->CreateTexture2D(&depthStencilBufferDesc, nullptr, &g_d3dDepthStencilBuffer);
    if (FAILED(hr))
        say("Create DepthStencilBuffer", hr);
    if (g_d3dDepthStencilBuffer != nullptr)
        hr = g_d3dDevice->CreateDepthStencilView(g_d3dDepthStencilBuffer, nullptr, &g_d3dDepthStencilView);
    if (FAILED(hr) || !g_d3dDepthStencilView) {
        say("Create DepthStencilView", hr);
        is_good = false;
    }
    is_window_ready = is_good;
    if (is_good) {
        is_told = false;
        Window_Is_Whole();
    }
    return is_good;
}


//_____________________________________________
BOOL Display_Dx_Resize(UINT width, UINT height) {

    DISPLAY_LOCK lock;

    if (g_d3dDevice == nullptr) {
        return FALSE;
    }

    if (!g_d3dSwapChain) {
        Debug_Info_Critical_Error("Display_Dx_Resize - no g_d3dSwapChain");
        return FALSE;
    }

    clientWidth = width;
    clientHeight = height;

    // The old pictures go first, which leaves more room.
    RenderTargets_Destroy();
    Window_Targets_Setup();

    Set_ViewPort(width, height);
    SetScreenProjectionMatrix_XM(width, height);

    Surfaces_Resize(width, height);

    return TRUE;
}




//____________________________________________________________________________________________________
bool CreateQuadVB(ID3D11Device* pD3DDev, unsigned int width, unsigned int height, ID3D11Buffer** lpVB) {

    ID3D11Buffer* pVB = nullptr;

    float left = 0.0f;
    float top = 0.0f;
    float right = (float)width;
    float bottom = (float)height;

    VERTEX_BASE Vertices[4]{};

    Vertices[0].Position = XMFLOAT3(left, bottom, 0.0f);  // bottom left.
    Vertices[0].texUV = XMFLOAT2(0.0f, 1.0f);
    Vertices[0].Normal = XMFLOAT3(0.0f, 0.0f, -1.0f);

    Vertices[1].Position = XMFLOAT3(left, top, 0.0f);  // Top left.
    Vertices[1].texUV = XMFLOAT2(0.0f, 0.0f);
    Vertices[1].Normal = XMFLOAT3(0.0f, 0.0f, -1.0f);


    Vertices[2].Position = XMFLOAT3(right, bottom, 0.0f);  // bottom right.
    Vertices[2].texUV = XMFLOAT2(1.0f, 1.0f);
    Vertices[2].Normal = XMFLOAT3(0.0f, 0.0f, -1.0f);

    Vertices[3].Position = XMFLOAT3(right, top, 0.0f);  // top right.
    Vertices[3].texUV = XMFLOAT2(1.0f, 0.0f);
    Vertices[3].Normal = XMFLOAT3(0.0f, 0.0f, -1.0f);

    //Fill in a buffer description.
    D3D11_BUFFER_DESC bufferDesc;
    ZeroMemory(&bufferDesc, sizeof(D3D11_BUFFER_DESC));

    bufferDesc.Usage = D3D11_USAGE_DEFAULT;
    bufferDesc.ByteWidth = sizeof(VERTEX_BASE) * _countof(Vertices);
    bufferDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bufferDesc.CPUAccessFlags = 0;
    bufferDesc.MiscFlags = 0;

    //Fill in the subresource data.
    D3D11_SUBRESOURCE_DATA InitData;
    ZeroMemory(&InitData, sizeof(D3D11_SUBRESOURCE_DATA));
    InitData.pSysMem = Vertices;

    //Create the vertex buffer.
    HRESULT hr = pD3DDev->CreateBuffer(&bufferDesc, &InitData, &pVB);
    if (FAILED(hr))
        return false;

    *lpVB = pVB;
    pVB = nullptr;
    return true;
}



__declspec(align(16)) XMMATRIX Ortho2D_SCRN_XM;

//__________________________________________________________
bool SetScreenProjectionMatrix_XM(DWORD width, DWORD height) {

    Ortho2D_SCRN_XM = XMMatrixOrthographicOffCenterLH(0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, -1.0f, 1000.0f);
    return true;
};


//______________________________________
XMMATRIX* GetScreenProjectionMatrix_XM() {

    return &Ortho2D_SCRN_XM;
};
