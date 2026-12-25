#include "SpaceTexture.h"
#include "miniz/miniz.h"

#include <cstdio>
#include <cstring>
#include <algorithm>
#include <memory>

//__________________________________
static DWORD Big32(const BYTE* p) {
    return (DWORD)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}


//____________________________________________________________________________________
static bool Read_Index(FILE* file, BYTE head[16], std::vector<BYTE>& index) {
    if (fread(head, 1, 16, file) != 16 || memcmp(head, "BIGF", 4))
        return false;
    index.resize((std::min)(Big32(head + 12), (DWORD)1 << 20));
    if (index.size() < 9 || fread(index.data(), 1, index.size(), file) == 0)
        return false;
    index.back() = 0;
    return true;
}


//____________________________________________________________________________________
bool SpaceTexture_Has(const std::wstring& archive_path, const std::vector<std::string>& files) {

    FILE* file = nullptr;
    if (_wfopen_s(&file, archive_path.c_str(), L"rb") || !file)
        return false;
    std::unique_ptr<FILE, int(*)(FILE*)> closer(file, fclose);
    BYTE head[16];
    std::vector<BYTE> index;
    if (!Read_Index(file, head, index))
        return false;
    std::vector<std::string> left = files;
    size_t at = 0;
    for (DWORD i = Big32(head + 8); i && at + 9 < index.size(); i--) {
        const char* name = (const char*)&index[at + 8];
        left.erase(std::remove_if(left.begin(), left.end(), [&](const std::string& one) { return !_stricmp(one.c_str(), name); }), left.end());
        at += 9 + strlen(name);
    }
    return left.empty();
}


//____________________________________________________________________________________
void SpaceTexture_Read(const std::wstring& archive_path, const std::vector<std::string>& names,
    const std::function<void(size_t which, int width, int height, int row, const std::vector<BYTE>& pixels)>& found) {

    FILE* file = nullptr;
    if (names.empty() || _wfopen_s(&file, archive_path.c_str(), L"rb") || !file)
        return;
    std::unique_ptr<FILE, int(*)(FILE*)> closer(file, fclose);
    BYTE head[16];
    std::vector<BYTE> index;
    if (!Read_Index(file, head, index))
        return;

    size_t at = 0;
    for (DWORD i = Big32(head + 8); i && at + 9 < index.size(); i--) {
        const DWORD offset = Big32(&index[at]), size = Big32(&index[at + 4]);
        const char* name = (const char*)&index[at + 8];
        at += 9 + strlen(name);
        size_t which = 0;
        while (which < names.size() && _stricmp((names[which] + ".iff").c_str(), name))
            which++;
        if (which == names.size() || size < 20 || size > 1u << 24)
            continue;
        std::vector<BYTE> form(size), pixels;
        if (fseek(file, offset, SEEK_SET) || fread(form.data(), 1, size, file) != size)
            continue;
        int width = 0, height = 0, row = 0;
        for (size_t pos = 12; pos + 8 <= size;) {
            const DWORD length = Big32(&form[pos + 4]);
            const BYTE* chunk = &form[pos] + 8;
            if (length > size - pos - 8)
                break;
            if (!memcmp(&form[pos], "PMIF", 4) && length >= 10) {
                row = *(const WORD*)chunk;
                width = *(const WORD*)(chunk + 6);
                height = *(const WORD*)(chunk + 8);
            }
            else if (!memcmp(&form[pos], "PMDT", 4)) {
                // Either plain, or "Def!", two sizes and packed data.
                if (length > 12 && !memcmp(chunk, "Def!", 4)) {
                    mz_ulong unpacked = 1 << 24;
                    pixels.resize(unpacked);
                    if (mz_uncompress(pixels.data(), &unpacked, chunk + 12, length - 12) != MZ_OK)
                        unpacked = 0;
                    pixels.resize(unpacked);
                }
                else
                    pixels.assign(chunk, chunk + length);
            }
            pos += 8 + length + (length & 1);
        }
        if (width < 8 || height < 8 || row < width || pixels.size() < (size_t)row * height)
            continue;
        found(which, width, height, row, pixels);
    }
}
