#pragma once
// Reads textures from SPACETEX.IFF, or a mod's copy of it.

#include <windows.h>
#include <functional>
#include <string>
#include <vector>

// Whether an archive holds all of the files.
bool SpaceTexture_Has(const std::wstring& archive_path, const std::vector<std::string>& files);

// Calls "found" for each of the textures (lower case, without ".iff") that can be read. One byte per pixel, "row" bytes per line.
void SpaceTexture_Read(const std::wstring& archive_path, const std::vector<std::string>& names,
    const std::function<void(size_t which, int width, int height, int row, const std::vector<BYTE>& pixels)>& found);
