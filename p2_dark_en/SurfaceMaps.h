#pragma once
// Reads the pictures a mod gives a ship's surface, on a thread of its own, ready for the graphics card.

#include <windows.h>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

enum { SURFACE_COLOUR, SURFACE_NORMAL, SURFACE_SURFACE, SURFACE_GLOW, SURFACE_MAPS };

#define SURFACE_MAX_SIZE 2048

struct SURFACE_PICTURE {
    UINT width = 0;
    UINT height = 0;
    std::vector<std::vector<BYTE>> sizes;   // 4 bytes per pixel, red first. Each half as large as the one before.
};

struct SURFACE_FILES {
    std::wstring path[SURFACE_MAPS];        // empty for a map the mod does not have
    SURFACE_PICTURE picture[SURFACE_MAPS];
    std::atomic<bool> is_read{ false };     // the pictures may be used once this is set
};

void SurfaceMaps_Read(std::vector<std::shared_ptr<SURFACE_FILES>> files);
