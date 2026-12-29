#pragma once

// Planet pictures get this in front of their name.
#define MODPACK_PLANET "planet_"
#define MODPACK_COCKPIT "cockpit_frame_"
// Reads .p2mod files and builds the replacement game files. Has no ties to the game, so it can be tested on its own.

#include <map>
#include <string>

// Features built into the patch which a mod can switch on, with the settings from that mod.
typedef std::map<std::string, std::string> MODPACK_SETTINGS;
typedef std::map<std::string, MODPACK_SETTINGS> MODPACK_FEATURES;

typedef void (*ModPack_Log)(bool is_error, const char* text);

// Reads mods_dir\*.p2mod in the order given by mods_ini and writes merged files to cache_dir.
// Returns lower-case game file name -> full path of the file to open in its place.
// allow_unchecked also takes kinds of game files which cannot be checked. A mistake in one can crash the game or worse.
std::map<std::string, std::wstring> ModPack_Build(const std::wstring& game_dir, const std::wstring& mods_dir,
    const std::wstring& mods_ini, const std::wstring& cache_dir, unsigned long long patch_version, ModPack_Log log, MODPACK_FEATURES* features = nullptr, bool allow_unchecked = false);

// In Mod_General.cpp:
// The settings for a feature, or nullptr if no mod has switched it on.
const MODPACK_SETTINGS* Get_Mod_Feature(const char* feature);
// Where to open a game file from: a mod's copy of it, or the original.
std::wstring Get_Game_File_Path(const char* file_name);
// The surface pictures of all mods: lower-case "texture.kind.png" -> path.
std::map<std::string, std::wstring> Get_Mod_Pictures();
