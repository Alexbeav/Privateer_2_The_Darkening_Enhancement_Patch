#include "GameDataCheck.h"
#include "miniz/miniz.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

const unsigned VERTEX_SIZE = 40, FACE_SIZE = 36, FACE_MATERIAL_SIZE = 32;
// The 3D library numbers the vertices of a finished model with 16 bits, and may need three for each face.
const unsigned MAX_VERTICES = 21845, MAX_FACES = 21845;
const unsigned MAX_MATERIALS = 64;
const unsigned MAX_TEXTURE_SIZE = 1024;
const unsigned SHADES = 64;
// The game copies names into 36 bytes and texture names into 16, where it adds ".iff".
const size_t MATERIAL_NAME = 32, MAX_TEXTURE_NAME = 32, MAX_TEXTURE_BASE = 11;

struct Chunk {
    const uint8_t* data;
    size_t size;
};

uint32_t Big32(const uint8_t* p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

uint32_t Little32(const uint8_t* p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

unsigned Little16(const uint8_t* p) {
    return p[0] | (unsigned)p[1] << 8;
}

// Takes the next chunk, which must have this name and lie within "left".
bool Next(Chunk& left, const char* name, Chunk& out) {
    if (left.size < 8 || memcmp(left.data, name, 4))
        return false;
    const uint32_t size = Big32(left.data + 4);
    if (size > left.size - 8)
        return false;
    out = { left.data + 8, size };
    const size_t used = (std::min)(left.size, 8 + (size_t)size + (size & 1));
    left = { left.data + used, left.size - used };
    return true;
}

// The same for a FORM of this type.
bool Next_Form(Chunk& left, const char* type, Chunk& out) {
    if (!Next(left, "FORM", out) || out.size < 4 || memcmp(out.data, type, 4))
        return false;
    out = { out.data + 4, out.size - 4 };
    return true;
}

// "Def!", the unpacked size, the packed size, packed data. It must unpack to exactly "wanted" bytes and use all of its data.
bool Unpack(const Chunk& chunk, size_t wanted, std::vector<uint8_t>& out) {
    if (chunk.size < 12 || memcmp(chunk.data, "Def!", 4) || Little32(chunk.data + 4) != wanted || Little32(chunk.data + 8) != chunk.size - 12)
        return false;
    out.resize(wanted);
    mz_ulong unpacked = (mz_ulong)wanted, packed = (mz_ulong)(chunk.size - 12);
    return mz_uncompress2(out.data(), &unpacked, chunk.data + 12, &packed) == MZ_OK && unpacked == wanted && packed == chunk.size - 12;
}

// Text which ends within its space. The game compares names as text, and the 3D library reads * and ? as wildcards.
bool Read_Name(const uint8_t* data, size_t size, std::string& out) {
    const void* end = memchr(data, 0, size);
    if (!end)
        return false;
    out.assign((const char*)data, (const uint8_t*)end - data);
    for (char c : out)
        if (c < 0x20 || c > 0x7E || strchr("*?/\\:\"<>|", c))
            return false;
    return true;
}

// A texture name with an extension, as "name.pix". Gives the name alone, lower case.
bool Read_Texture_Name(const Chunk& chunk, std::string& out) {
    if (!chunk.size || chunk.size > MAX_TEXTURE_NAME || !Read_Name(chunk.data, chunk.size, out))
        return false;
    const size_t dot = out.find('.');
    if (dot == std::string::npos || !dot || dot > MAX_TEXTURE_BASE)
        return false;
    out.resize(dot);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    return true;
}

bool All_Finite(const uint8_t* data, size_t count) {
    for (size_t i = 0; i < count; i++) {
        float value;
        memcpy(&value, data + i * 4, 4);
        if (!std::isfinite(value))
            return false;
    }
    return true;
}

} // namespace


//____________________________________________________________________________________
const char* Check_Model(const uint8_t* data, size_t size, MODEL_INFO& info) {

    Chunk file{ data, size }, form, name, pivot, vertex_count, face_count, flags, vertices, faces, face_materials, material_count;
    if (!Next_Form(file, "BR3D", form) || file.size)
        return "is not a model";
    if (!Next(form, "3DNM", name) || !Next(form, "3PVT", pivot) || !Next(form, "3VTS", vertex_count) || !Next(form, "3FCS", face_count) || !Next(form, "3FLG", flags) ||
        !Next(form, "VERS", vertices) || !Next(form, "FACS", faces) || !Next(form, "FMTS", face_materials) || !Next(form, "MATS", material_count))
        return "has parts missing or in another order than the game's models";

    std::string text;
    if (!name.size || name.size > MATERIAL_NAME || !Read_Name(name.data, name.size, text))
        return "has a name the game cannot hold";
    if (pivot.size != 12 || vertex_count.size != 2 || face_count.size != 2 || flags.size != 2 || material_count.size != 4)
        return "has a part of the wrong size";
    info.vertices = Little16(vertex_count.data);
    info.faces = Little16(face_count.data);
    info.materials = Little32(material_count.data);
    if (!info.vertices || info.vertices > MAX_VERTICES || !info.faces || info.faces > MAX_FACES)
        return "has no points or too many";
    if (!info.materials || info.materials > MAX_MATERIALS)
        return "has no materials or too many";

    std::vector<uint8_t> unpacked;
    if (!Unpack(vertices, (size_t)info.vertices * VERTEX_SIZE, unpacked))
        return "has point data which does not match its number of points";
    for (unsigned i = 0; i < info.vertices; i++)
        if (!All_Finite(&unpacked[(size_t)i * VERTEX_SIZE], 5))
            return "has a point without a position";
    if (!Unpack(faces, (size_t)info.faces * FACE_SIZE, unpacked))
        return "has surface data which does not match its number of surfaces";
    for (unsigned i = 0; i < info.faces; i++)
        for (unsigned k = 0; k < 3; k++)
            if (Little16(&unpacked[(size_t)i * FACE_SIZE + k * 2]) >= info.vertices)
                return "has a surface with a point that does not exist";
    if (!Unpack(face_materials, (size_t)info.faces * FACE_MATERIAL_SIZE, unpacked))
        return "has a list of materials which does not match its number of surfaces";

    std::vector<std::string> materials;
    info.textures.clear();
    for (unsigned i = 0; i < info.materials; i++) {
        Chunk material, part;
        if (!Next_Form(form, "BMAT", material) || !Next(material, "MNAM", part) || part.size != MATERIAL_NAME || !Read_Name(part.data, part.size, text) || text.empty())
            return "has a damaged material";
        materials.push_back(text);
        if (!Next(material, "MINF", part) || part.size != 50 || part.data[48] + part.data[49] > SHADES)
            return "has a damaged material";
        for (const char* kind : { "MSNM", "MBNM", "MCMP" }) {
            if (!material.size || memcmp(material.data, kind, (std::min)(material.size, (size_t)4)))
                continue;
            if (!Next(material, kind, part) || !Read_Texture_Name(part, text))
                return "has a material with a bad texture name";
            if (std::find(info.textures.begin(), info.textures.end(), text) == info.textures.end())
                info.textures.push_back(text);
        }
        if (material.size)
            return "has a damaged material";
    }
    if (form.size)
        return "has unknown parts at its end";
    for (unsigned i = 0; i < info.faces; i++)
        if (!Read_Name(&unpacked[(size_t)i * FACE_MATERIAL_SIZE], FACE_MATERIAL_SIZE, text) || std::find(materials.begin(), materials.end(), text) == materials.end())
            return "has a surface with a material that does not exist";
    return nullptr;
}


//____________________________________________________________________________________
const char* Check_Texture(const uint8_t* data, size_t size, TEXTURE_INFO& info) {

    Chunk file{ data, size }, form, head, pixels;
    if (!Next_Form(file, "BRPM", form) || file.size || !Next(form, "PMIF", head) || !Next(form, "PMDT", pixels) || form.size || head.size != 14)
        return "is not a texture";
    // Bytes per line, kind, flags, start, width, height, middle.
    const unsigned row = Little16(head.data);
    info.width = Little16(head.data + 6);
    info.height = Little16(head.data + 8);
    if (head.data[2] != 3 || head.data[3] != 2 || Little16(head.data + 4) || row != info.width)
        return "is not a texture with 256 colours";
    if (!info.width || info.width > MAX_TEXTURE_SIZE || !info.height || info.height > MAX_TEXTURE_SIZE)
        return "is a texture larger than 1024 x 1024, or empty";
    std::vector<uint8_t> unpacked;
    if (!Unpack(pixels, (size_t)row * info.height, unpacked))
        return "is a texture whose data does not match its size";
    return nullptr;
}
