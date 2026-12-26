#pragma once
// Checks models and textures the way the game reads them. The game trusts every number in these files, so a wrong one would
// write outside its memory. The layout is the one all of the game's own files have; anything else is refused.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct MODEL_INFO {
    unsigned vertices = 0, faces = 0, materials = 0;
    std::vector<std::string> textures;  // lower case, without an extension, each once
};

struct TEXTURE_INFO {
    unsigned width = 0, height = 0;
};

// These return what is wrong, or nullptr if the file is safe to give to the game.
const char* Check_Model(const uint8_t* data, size_t size, MODEL_INFO& info);
const char* Check_Texture(const uint8_t* data, size_t size, TEXTURE_INFO& info);
