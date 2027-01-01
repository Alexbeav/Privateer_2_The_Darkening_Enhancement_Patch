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

#include <map>
#include <mutex>
#include <string>

#include "Display_DX11.h"
#include "modifications.h"
#include "memwrite.h"
#include "configTools.h"
#include "dark.h"
#include "ModPack.h"
#include "Mod_Effects.h"
#include "Mod_Guns.h"
#include "version.h"

UINT midi_device_id = 0;

const char* appPath = nullptr;


//________________________________
void Check_Optional_Enhancements() {
    
    midi_device_id = ConfigReadInt_InGame(L"MAIN", L"MIDI_DEVICE_ID", CONFIG_MAIN_MIDI_DEVICE_ID);

    Patch_Begin();
    Modifications_Run_Game_From_Any_DIR();
    if (!Patch_End())
        p2_error_message_box("This DARK.EXE is not a version the enhancement patch knows.");

    if (ConfigReadInt(L"MAIN", L"NO_CD", CONFIG_MAIN_NO_CD)) {
        Patch_Begin();
        Modifications_No_CD();
        Debug_Info(Patch_End() ? "Optional_Enhancement: NO-CD mode ENABLED" : "Optional_Enhancement: NO-CD mode does not fit this DARK.EXE");
    }

    if (ConfigReadInt(L"MAIN", L"ENABLE_CONTROLLER_ENHANCEMENTS", CONFIG_MAIN_ENABLE_CONTROLLER_ENHANCEMENTS))
    {
        Patch_Begin();
        Modifications_Controller_Enhancements();
        Patch_End();
    }
}


//___________________________
static void Save_Current_CD() {
    
    ConfigWriteInt_InGame(L"MAIN", L"CD_NUM", *p_p2_current_CD_loaded);
    Debug_Info("Update last CD in config file, %d", *p_p2_current_CD_loaded);
}


//___________________________
static void Load_Current_CD() {

    *p_p2_current_CD_loaded = (WORD)ConfigReadInt_InGame(L"MAIN", L"CD_NUM", CONFIG_MAIN_CD_NUM);
    Debug_Info("Get last CD from config file, %d", *p_p2_current_CD_loaded);
}


//______________________________________________
static void __declspec(naked) No_CD_set_cd(void) {
    //set the currently loaded cd number to the number called for on the EAX register.
    __asm {
        cmp ax, 0
        jne check_neg_1
        ret
        check_neg_1:
        cmp ax, -1
        jne set_cd_num
        mov ax, 1

        set_cd_num:
        push edx
        mov edx, p_p2_current_CD_loaded
        mov word ptr ds : [edx], ax
        pop edx

        pushad
        call Save_Current_CD
        popad
        ret
    }
}


//________________________________________________
static void __declspec(naked) No_CD_check_cd(void) {
    //skip opening cd.dat to get the currently loaded CD, if the currently loaded CD num is 0(no cd) than set cd to 1.
    __asm {
        pushad
        call Load_Current_CD
        popad
        
        mov eax, p_p2_current_CD_loaded
        cmp word ptr ds : [eax], 0
        jne exitfunc
        
        mov word ptr ds : [eax], 1

        exitfunc:

        ret
    }
}


// The game offers side missions one at a time, on landing, and lets an hour of play pass after each offer. Until the first one it is 40 minutes.
// Without the wait the next one comes at the first landing after the last was finished. The game itself makes no offer while one is open.
// Aunt Maria and Nelson Ramirez wait in a bar without a message, and count as open only once they are on board. The hour is kept while they wait,
// so that nobody else calls first. It is not left out for good, or a player who never finds them would get no other mission.
//________________________________________________________
static BOOL __cdecl Side_Mission_Is_Due(int minutes) {

    const int next = *(int*)0x4F1BF0;
    if (minutes >= next)
        return TRUE;
    const int after_an_offer = 60;
    if (next < after_an_offer)
        return FALSE;
    auto is_waiting = [](int variable, int offered) {
        return ((int*)0x52D240)[variable] == 1 && (((WORD*)0x52D1FC)[offered >> 4] >> (offered & 15) & 1);
    };
    return !is_waiting(38, 506) && !is_waiting(37, 505);
}


// eax = minutes played. The game's "jl" after this skips the offer.
//________________________________________________________
static void __declspec(naked) side_mission_wait_hook(void) {
    __asm {
        pushad
        push eax
        call Side_Mission_Is_Due
        add esp, 0x4
        cmp eax, 1
        popad
        ret
    }
}


//________________________
void Modifications_Side_Missions() {

    if (ConfigReadInt(L"MAIN", L"NO_SIDE_MISSION_WAITS", CONFIG_MAIN_NO_SIDE_MISSION_WAITS) != 1)
        return;
    MemWrite8(0x422B0E, 0x3B, 0xE8);
    FuncWrite32(0x422B0F, 0x4F1BF005, (DWORD)&side_mission_wait_hook);
    MemWrite8(0x422B13, 0x00, 0x90);
}


//________________________
void Modifications_No_CD() {
    
    //replace load cd function
    //set the currently loaded cd number to the number called for.
    MemWrite8(0x41CBC0, 0x53, 0xE9);
    FuncWrite32(0x41CBC1, 0x57565251, (DWORD)&No_CD_set_cd);

    //skip opening cd.dat to get the currently loaded CD, if the currently loaded CD num is 0(no cd) than set cd to 1.
    FuncReplace32(0x41D166, 0xFFFFBA12, (DWORD)&No_CD_check_cd);
    MemWrite16(0x41D16A, 0xC085, 0x53EB);//JMP SHORT 0041D1BF

    //prevent game from altering the current directory.
    MemWrite8(0x418B7C, 0x51, 0xC3);

    //in load movie function, set movies to load from a relative path.
    //set CD path to point to a NULL character.
    MemWrite32(0x41B191, 0x52D318, (DWORD)0x4A0223);
    //shift the movie path offset by one to remove the first backslash character, so that "\movies\" becomes "movies\".
    MemWrite32(0x41B1CE, 0x4A021B, 0x4A021C);

    if (ConfigReadInt(L"MAIN", L"NO_CD_UNRESTRICTED_MISSIONS", CONFIG_MAIN_NO_CD_UNRESTRICTED_MISSIONS)) {
        //skip current cd number check
        MemWrite16(0x422BA9, 0x1375, 0x9090);
        Debug_Info("Optional_Enhancement: NO-CD: Mission selection unrestricted by CD number.");
    }

}


//________________________________________
// Allows the game to be run from any DIR, rather than "C:\DARK".
void Modifications_Run_Game_From_Any_DIR() {

    //get the current directory from which the game executable was run from. 
    appPath = GetAppPathA();
    Debug_Info("Running game from: %s", appPath);

    //Disable function which gets the current directory than removes the drive letter and colon. It's purpose is vague and it's broken(the ECX register is supposed to contain the buffer size but it's not set).
    MemWrite8(0x418B94, 0x53, 0xC3);
    //These are used to set the current directory when the music is stopped. Their purpose is also vague.
    MemWrite32(0x41A172, 0x4F0474, (DWORD)appPath);
    MemWrite32(0x41A4A9, 0x4F0474, (DWORD)appPath);
    MemWrite32(0x41A696, 0x4F0474, (DWORD)appPath);
    MemWrite32(0x41A717, 0x4F0474, (DWORD)appPath);

    //These offsets are used to switch the current directory from the CD to install path.
    //They and are redundant when using the No_CD mod.
    //reroute the original install path pointer to that of the current directory.
    MemWrite32(0x41BB4F, 0x52D418, (DWORD)appPath);
    MemWrite32(0x41BC05, 0x52D418, (DWORD)appPath);
    MemWrite32(0x41BC89, 0x52D418, (DWORD)appPath);
    MemWrite32(0x41BD0D, 0x52D418, (DWORD)appPath);
    MemWrite32(0x41BD6A, 0x52D418, (DWORD)appPath);
    MemWrite32(0x41BDA2, 0x52D418, (DWORD)appPath);
    MemWrite32(0x41BDFF, 0x52D418, (DWORD)appPath);
    MemWrite32(0x41BEBE, 0x52D418, (DWORD)appPath);
    MemWrite32(0x41BF8F, 0x52D418, (DWORD)appPath);
    MemWrite32(0x41C0AD, 0x52D418, (DWORD)appPath);
    MemWrite32(0x41C0D2, 0x52D418, (DWORD)appPath);
    MemWrite32(0x41C234, 0x52D418, (DWORD)appPath);
    MemWrite32(0x41CAE7, 0x52D418, (DWORD)appPath);
    MemWrite32(0x41CBCF, 0x52D418, (DWORD)appPath);
    MemWrite32(0x41CC9E, 0x52D418, (DWORD)appPath);
    MemWrite32(0x41CF4B, 0x52D418, (DWORD)appPath);
    MemWrite32(0x41CF55, 0x52D418, (DWORD)appPath);
    MemWrite32(0x41CF87, 0x52D418, (DWORD)appPath);
    MemWrite32(0x41D0E1, 0x52D418, (DWORD)appPath);
    MemWrite32(0x41D0F3, 0x52D418, (DWORD)appPath);
    MemWrite32(0x41D10C, 0x52D418, (DWORD)appPath);
    MemWrite32(0x41F289, 0x52D418, (DWORD)appPath);
    MemWrite32(0x4210E3, 0x52D418, (DWORD)appPath);
    MemWrite32(0x421565, 0x52D418, (DWORD)appPath);
    //ignore when reading install path from dark.cfg
    //00421861  MOV EAX, OFFSET INSTALL_PATH ? ? ? ? ?
    //00421870  MOV EAX, OFFSET INSTALL_PATH ? ? ? ? ?
    MemWrite32(0x421EB6, 0x52D418, (DWORD)appPath);
    MemWrite32(0x4227A3, 0x52D418, (DWORD)appPath);
    MemWrite32(0x422A3B, 0x52D418, (DWORD)appPath);
    MemWrite32(0x422CE4, 0x52D418, (DWORD)appPath);
    MemWrite32(0x422D5E, 0x52D418, (DWORD)appPath);
    MemWrite32(0x436FED, 0x52D418, (DWORD)appPath);
    MemWrite32(0x4380C5, 0x52D418, (DWORD)appPath);
    MemWrite32(0x458CE9, 0x52D418, (DWORD)appPath);
    MemWrite32(0x45920D, 0x52D418, (DWORD)appPath);
    MemWrite32(0x4592BC, 0x52D418, (DWORD)appPath);
    MemWrite32(0x459398, 0x52D418, (DWORD)appPath);
    MemWrite32(0x45C4FB, 0x52D418, (DWORD)appPath);
    MemWrite32(0x45ED2C, 0x52D418, (DWORD)appPath);
    //ignore when writing install path to dark.cfg
    //0045ED5D  PUSH OFFSET INSTALL_PATH ? ?
    MemWrite32(0x46950E, 0x52D418, (DWORD)appPath);
    MemWrite32(0x4697A0, 0x52D418, (DWORD)appPath);
    MemWrite32(0x46994A, 0x52D418, (DWORD)appPath);
}


//_____________________________________________________
static void Log_Mods(bool is_error, const char* text) {
    if (is_error)
        Debug_Info_Error("%s", text);
    else
        Debug_Info("%s", text);
}


//_____________________________________________________________________
// Returns the path of a mod's copy of a game file, or nullptr if no mod changes it.
// Mods are read the first time the game opens a file, not while the DLL is still loading.
static MODPACK_FEATURES mod_features;

static std::map<std::string, std::wstring> mod_files;

static const wchar_t* Get_Mod_File(const char* file_name) {
    static std::once_flag once;

    std::call_once(once, [] {
        if (Is_Recovery_Start()) {
            Debug_Info_Error("Recovery start: original graphics, no mods. No setting is changed.");
            return;
        }
        std::wstring game = GetAppPath(), data = GetAppDataPath();
        std::wstring mods = game + L"\\mods";
        const DWORD attributes = GetFileAttributes(mods.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY))
            return;
        data = data.empty() ? mods : data + L"\\mods";
        CreateDirectory(data.c_str(), nullptr);
        // Each installation has its own folder, as several can share the same data folder.
        uint32_t place = 2166136261u;
        for (wchar_t c : game)
            place = (place ^ towlower(c)) * 16777619u;
        wchar_t cache[32];
        swprintf_s(cache, L"\\cache-%08x", place);
        CreateDirectory((data + cache).c_str(), nullptr);
        const uint64_t version = ((VERSION_MAJOR * 1000ull + VERSION_MINOR) * 1000 + VERSION_REVISION) * 1000 + VERSION_BUILD;
        try {
            mod_files = ModPack_Build(game, mods, data + L"\\mods.ini", data + cache, version, Log_Mods, &mod_features, ConfigReadInt(L"MODS", L"ALLOW_UNCHECKED_FILES", 0) == 1);
            auto permits = [](const char* name) {
                const auto pack = mod_features.find(name);
                if (pack == mod_features.end())
                    return true;
                const auto setting = pack->second.find("enabled");
                return setting == pack->second.end() || setting->second != "0";
            };
            Effects_Set_Weapon_Pack(permits("weapon-effects"));
            Guns_Set_Visible_Pack(permits("visible-weapons"));
        }
        catch (const std::exception& error) {
            Debug_Info_Error("Mods: loading failed, using the original files: %s", error.what());
            mod_files.clear();
            mod_features.clear();
        }
    });

    if (mod_files.empty() || !file_name)
        return nullptr;
    std::string name(file_name);
    for (char& c : name)
        c = (char)tolower((unsigned char)c);
    auto file = mod_files.find(name);
    return file == mod_files.end() ? nullptr : file->second.c_str();
}


//_______________________________________________________________
const MODPACK_SETTINGS* Get_Mod_Feature(const char* feature) {
    Get_Mod_File(nullptr);
    auto found = mod_features.find(feature);
    return found == mod_features.end() ? nullptr : &found->second;
}


//______________________________________________________
std::map<std::string, std::wstring> Get_Mod_Pictures() {
    Get_Mod_File(nullptr);
    std::map<std::string, std::wstring> pictures;
    for (const auto& file : mod_files)
        if (file.first.size() > 4 && !file.first.compare(file.first.size() - 4, 4, ".png"))
            pictures.insert(file);
    return pictures;
}


//______________________________________________________
std::wstring Get_Game_File_Path(const char* file_name) {
    if (const wchar_t* mod_file = Get_Mod_File(file_name))
        return mod_file;
    return GetAppPath() + std::wstring(L"\\") + std::wstring(file_name, file_name + strlen(file_name));
}


//____________________________________________________________________________________________________________________________________________________________________________________________________________________________
static HANDLE __stdcall CreateFile_UAC(LPCSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode, LPSECURITY_ATTRIBUTES lpSecurityAttributes, DWORD dwCreationDisposition, DWORD dwFlagsAndAttributes, HANDLE hTemplateFile) {

        //Debug_Info("CreateFile_UAC: %s, acc: %X, Disposition: %X", lpFileName, dwDesiredAccess, dwCreationDisposition);
        if (dwDesiredAccess == GENERIC_READ && dwCreationDisposition == OPEN_EXISTING) {
            if (const wchar_t* mod_file = Get_Mod_File(lpFileName)) {
                HANDLE handle = CreateFile(mod_file, dwDesiredAccess, dwShareMode, lpSecurityAttributes, dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);
                if (handle != INVALID_HANDLE_VALUE) {
                    Debug_Info("Mods: opened the changed copy of %s", lpFileName);
                    return handle;
                }
                Debug_Info_Error("Mods: cannot open the changed copy of %s, using the original", lpFileName);
            }
        }
        std::wstring path = GetAppDataPath();
        if (!path.empty()) {
            path.append(L"\\");
            HANDLE handle = INVALID_HANDLE_VALUE;
            
            size_t num_bytes = 0;
            wchar_t* wchar_buff = new wchar_t[13] {0};
            if (mbstowcs_s(&num_bytes, wchar_buff, 13, lpFileName, 13) == 0) {
                path.append(wchar_buff);
                Debug_Info("Load file from UAC folder path: %S", path);
                //if the file is being opened with write access and does not exist in the UAC data folder than copy the original to the UAC data folder.
                //dwCreationDisposition is generally set to OPEN_EXISTING or TRUNCATE_EXISTING, requiring these files to already exist.
                if (dwDesiredAccess & GENERIC_WRITE) {
                    DWORD attributes = GetFileAttributes(path.c_str());
                    if (attributes == INVALID_FILE_ATTRIBUTES) {
                        if (CopyFile(wchar_buff, path.c_str(), TRUE))
                            attributes = GetFileAttributes(path.c_str());
                    }
                }
                handle = CreateFile(path.c_str(), dwDesiredAccess, dwShareMode, lpSecurityAttributes, dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);
            }
            delete[] wchar_buff;
            if (handle != INVALID_HANDLE_VALUE)
                return handle;
        }
        Debug_Info("Load file from UAC folder failed, opening local lpFileName: %s instead.", lpFileName);
    return CreateFileA(lpFileName, dwDesiredAccess, dwShareMode, lpSecurityAttributes, dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);
}
void* p_create_file_uac = &CreateFile_UAC;


//_____________________________________________________
static BOOL __stdcall DeleteFile_UAC(LPCSTR lpFileName) {

    Debug_Info("DeleteFile_UAC: %s", lpFileName);
    std::wstring path = GetAppDataPath();
    if (!path.empty()) {
        path.append(L"\\");
        BOOL retVal = FALSE;
        size_t num_bytes = 0;
        wchar_t* wchar_buff = new wchar_t[13] {0};
        if (mbstowcs_s(&num_bytes, wchar_buff, 13, lpFileName, 13) == 0) {
            path.append(wchar_buff);
            retVal = DeleteFile(path.c_str());
        }
        delete[] wchar_buff;
        if (retVal)
            return retVal;
    }
    return DeleteFileA(lpFileName);
}
void* p_delete_file_uac = &DeleteFile_UAC;


//________________________________________________________________________________________________
static DWORD __stdcall AIL_midiOutOpen_Fix_Midi_ID(LPHMIDIOUT phmo, DWORD unknown, UINT uDeviceID) {
    UINT num_midi_devices = midiOutGetNumDevs();
    if (midi_device_id >= num_midi_devices) {
        Debug_Info_Error("AIL_midiOutOpen_Fix_Midi_ID: ID:%d out of bounds, num devices:%d.", midi_device_id, num_midi_devices);
        midi_device_id = 0;
    }
    return (*AIL_midiOutOpen)(phmo, unknown, midi_device_id);
}


//_____________________________________________________________
static void __declspec(naked) check_command_line_overides(void) {

    __asm {
        pushad
        call Check_Command_Line_Overrides
        popad

        mov eax, 1
        ret
    }
}


//__________________________________________________________________________________________
static int __stdcall MessageBox_Exit(HWND hWnd, LPCSTR lpText, LPCSTR lpCaption, UINT uType) {

    MessageBoxA(*p_p2_hWinMain, lpText, lpCaption, MB_ICONERROR | MB_SYSTEMMODAL);
    Display_Dx_Destroy();
    return IDOK;
}
void* p_message_box_exit = &MessageBox_Exit;


// All ships, their textures and BRender's work space share one fixed 2.7 MB block. Detailed models fill it, and the
// game does not check for that. This makes it 24 MB larger, and the game's main block, which it comes from, 27 MB.
//_______________________________
static void More_Model_Memory() {

    static const struct {
        DWORD address;
        DWORD original;
        DWORD before;       // the size in earlier builds, which some copies of the game have in their file
        DWORD larger;
    } sizes[]{
        { 0x4114AC, 0x900000, 0x1400000, 0x2400000 },
        { 0x4114E8, 0x900000, 0x1400000, 0x2400000 },
        { 0x411513, 0x900000, 0x1400000, 0x2400000 },
        { 0x411522, 0x900000, 0x1400000, 0x2400000 },
        { 0x41152C, 0x8FFFCC, 0x13FFFCC, 0x23FFFCC },
        { 0x438160, 0x2B8031, 0xAB8031, 0x1AB8031 },
        { 0x438193, 0x2B8031, 0xAB8031, 0x1AB8031 },
    };
    for (auto& size : sizes)
        if (*(DWORD*)size.address != size.larger)
            MemWrite32(size.address, *(DWORD*)size.address == size.before ? size.before : size.original, size.larger);
}


//__________________________
void Modifications_General() {

    More_Model_Memory();

    //-----------------------UAC-Patch---------------------------
    MemWrite32(0x497824, 0x57031C, (DWORD)&p_create_file_uac);
    MemWrite32(0x49777C, 0x57032C, (DWORD)&p_delete_file_uac);
    //__________________________________________________________

    //----------------change-the-midi-device-ID--------------------------
    MemWrite8(0x418D90, 0x2E, 0x90);
    MemWrite16(0x418D91, 0x15FF, 0xE890);
    FuncWrite32(0x418D93, 0x5704AC, (DWORD)&AIL_midiOutOpen_Fix_Midi_ID);
    MemWrite8(0x41917F, 0x2E, 0x90);
    MemWrite16(0x419180, 0x15FF, 0xE890);
    FuncWrite32(0x419182, 0x5704AC, (DWORD)&AIL_midiOutOpen_Fix_Midi_ID);
    //-------------------------------------------------------------------


    MemWrite8(0x4898EA, 0xB8, 0xE8);
    FuncWrite32(0x4898EB, 0x01, (DWORD)&check_command_line_overides);



    //0046B627 | .  2E:FF15 48015700    CALL DWORD PTR CS : [<&USER32.MessageBoxA>]
    MemWrite32(0x46B62A, 0x570148, (DWORD)&p_message_box_exit);
}
