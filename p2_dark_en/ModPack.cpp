// Mod files (.p2mod): a zip holding mod.json and files\. Mod expressions are evaluated internally, never executed by the OS.
//   files/NAME.EXT          replaces a game file
//   files/ARCHIVE/name.iff  replaces or adds one file inside ARCHIVE.IFF or ARCHIVE.BIG
//   files/PLANETS/NAME.KIND.png  the same four kinds for a planet of the space view, laid out as longitude x latitude
//   files/HD/TEXTURE.KIND.png  full-colour surface for a texture. KIND is color, normal, surface or glow
// Original game files are only read. Merged copies go to the cache folder.
// The game believes every number in its files. So only models and textures are taken, which can be checked in full (GameDataCheck.cpp).

#include <windows.h>
#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <set>
#include <vector>
#include "GameDataCheck.h"
#include "ModPack.h"
#include "P2Script.h"
#include "miniz/miniz.h"

using std::map;
using std::string;
using std::vector;
using std::wstring;

typedef vector<uint8_t> Bytes;

namespace {

const size_t MAX_MOD_FILE = 256u << 20;
const uint64_t MAX_UNPACKED = 256u << 20;       // of one mod
const uint64_t MAX_GAME_DATA = 64u << 20;       // game files of all mods together
const uint64_t MAX_PICTURES = 1u << 30;         // pictures of all mods together, on the disk
const uint64_t MAX_PICTURE_FILE = 32u << 20;
const uint64_t MAX_ARCHIVE = 256u << 20;
const uint64_t MAX_INFO = 64u << 10;
const uint64_t MAX_COMPONENTS_FILE = 1u << 20;
const unsigned MAX_COMPONENTS = 4096, MAX_COMPONENT_ROWS = 16384;
const unsigned MAX_ENTRIES = 4096;
const unsigned MAX_MODS = 256;
const unsigned MAX_INI = 1u << 20;
// The game reads the list of files in an archive into one block of this size.
const size_t MAX_ARCHIVE_INDEX = 0x4000 - 16;
const size_t MAX_SHOWN = 80;
// The game copies texture names into a 16 byte buffer and adds ".iff".
const size_t MAX_TEXTURE_BASE = 11;
const size_t MAX_MEMBER_NAME = 31;
const uint32_t MAX_PICTURE_SIZE = 2048;

ModPack_Log g_log = nullptr;

void Log(bool is_error, const char* format, ...) {
    char text[1024];
    va_list args;
    va_start(args, format);
    _vsnprintf_s(text, _TRUNCATE, format, args);
    va_end(args);
    if (g_log)
        g_log(is_error, text);
}

string Lower(string text) {
    for (char& c : text)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    return text;
}

string Narrow(const wstring& text) {
    int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    string out(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), &out[0], size, nullptr, nullptr);
    return out;
}

wstring Widen(const string& text) {
    int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0);
    wstring out(size, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), (int)text.size(), &out[0], size);
    return out;
}

bool Read_File(const wstring& path, Bytes& out, uint64_t max_size) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(file, &size) && size.QuadPart >= 0 && (ULONGLONG)size.QuadPart <= max_size;
    if (ok) {
        try {
            out.resize((size_t)size.QuadPart);
        }
        catch (const std::bad_alloc&) {
            CloseHandle(file);
            return false;
        }
        DWORD done = 0;
        ok = out.empty() || (ReadFile(file, out.data(), (DWORD)out.size(), &done, nullptr) && done == out.size());
    }
    CloseHandle(file);
    return ok;
}

bool Write_File(const wstring& path, const Bytes& data) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    DWORD done = 0;
    bool ok = data.empty() || (WriteFile(file, data.data(), (DWORD)data.size(), &done, nullptr) && done == data.size());
    CloseHandle(file);
    if (!ok)
        DeleteFileW(path.c_str());
    return ok;
}

bool File_Exists(const wstring& path) {
    DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

// Text from a mod, for the log and messages: short, on one line.
string Shown(const string& text) {
    string out;
    for (char c : text.substr(0, MAX_SHOWN))
        out += (unsigned char)c < 0x20 || c == 0x7F ? ' ' : c;
    return text.size() > MAX_SHOWN ? out + "..." : out;
}

uint32_t Get32(const Bytes& data, size_t pos) {
    return (uint32_t)data[pos] << 24 | (uint32_t)data[pos + 1] << 16 | (uint32_t)data[pos + 2] << 8 | data[pos + 3];
}

void Put32(Bytes& data, uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8)
        data.push_back((uint8_t)(value >> shift));
}

//---------------------------------- mod.json -----------------------------------
// Keeps the top level text and number values, those in "settings", and the entries of "features". Everything else is checked and passed over.
class Json {
public:
    map<string, string> values;
    map<string, string> settings;
    vector<string> features;
    vector<string> conflicts;

    bool Parse(const Bytes& data) {
        p = (const char*)data.data();
        end = p + data.size();
        if (data.size() >= 3 && !memcmp(p, "\xEF\xBB\xBF", 3))
            p += 3;
        if (!Object(0))
            return false;
        Space();
        return p == end;
    }

private:
    const char* p = nullptr;
    const char* end = nullptr;
    map<string, string>* store = &values;

    void Space() {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n'))
            ++p;
    }
    bool Is(char c) {
        Space();
        if (p >= end || *p != c)
            return false;
        ++p;
        return true;
    }
    bool Text(string& out) {
        if (!Is('"'))
            return false;
        out.clear();
        while (p < end && *p != '"') {
            char c = *p++;
            if ((unsigned char)c < 0x20)
                return false;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (p >= end)
                return false;
            c = *p++;
            if (c == 'u') {
                wchar_t code = 0;
                for (int i = 0; i < 4; ++i, ++p) {
                    if (p >= end || !isxdigit((unsigned char)*p))
                        return false;
                    code = (wchar_t)(code * 16 + (*p <= '9' ? *p - '0' : (*p | 0x20) - 'a' + 10));
                }
                out += Narrow(wstring(1, code));
            }
            else if (c == 'n' || c == 't' || c == 'r' || c == 'b' || c == 'f')
                out += ' ';
            else if (c == '"' || c == '\\' || c == '/')
                out += c;
            else
                return false;
        }
        return Is('"');
    }
    bool Value(int depth, const string* key) {
        Space();
        if (p >= end || depth > 16)
            return false;
        if (*p == '{') {
            map<string, string>* outer = store;
            store = depth == 0 && key && *key == "settings" ? &settings : nullptr;
            const bool is_good = Object(depth + 1);
            store = outer;
            return is_good;
        }
        if (*p == '[')
            return Array(depth + 1, depth || !key ? nullptr : *key == "features" ? &features : *key == "conflicts" ? &conflicts : nullptr);
        string text;
        if (*p == '"') {
            if (!Text(text))
                return false;
        }
        else {
            while (p < end && (isalnum((unsigned char)*p) || *p == '-' || *p == '+' || *p == '.'))
                text += *p++;
            if (text.empty() || !(isdigit((unsigned char)text[0]) || text[0] == '-' || text == "true" || text == "false" || text == "null"))
                return false;
        }
        if (key)
            (*store)[*key] = text;
        return true;
    }
    bool Array(int depth, vector<string>* list) {
        ++p;
        if (Is(']'))
            return true;
        do {
            Space();
            if (list) {
                string text;
                if (!Text(text))
                    return false;
                list->push_back(text);
            }
            else if (!Value(depth, nullptr))
                return false;
        } while (Is(','));
        return Is(']');
    }
    bool Object(int depth) {
        if (!Is('{'))
            return false;
        if (Is('}'))
            return true;
        do {
            string key;
            if (!Text(key) || !Is(':') || !Value(depth, store ? &key : nullptr))
                return false;
        } while (Is(','));
        return Is('}');
    }
};

//---------------------------------- archives -----------------------------------
struct Member {
    string name;
    size_t offset;
    size_t size;
    const Bytes* replacement;
};

// "BIGF", total size, file count, index size, then for each file: offset, size, name. All numbers big-endian.
// Files which overlap or have the same name are refused.
bool Read_Archive(const Bytes& data, vector<Member>& members) {
    uint64_t used = 0;
    std::set<string> names;
    if (data.size() < 16 || memcmp(data.data(), "BIGF", 4))
        return false;
    size_t count = Get32(data, 8), index_size = Get32(data, 12), pos = 16;
    if (index_size > data.size())
        return false;
    for (size_t i = 0; i < count; ++i) {
        if (pos + 9 > index_size)
            return false;
        Member member{ "", Get32(data, pos), Get32(data, pos + 4), nullptr };
        pos += 8;
        while (pos < index_size && data[pos])
            member.name += (char)data[pos++];
        ++pos;
        if (pos > index_size || member.offset > data.size() || member.size > data.size() - member.offset)
            return false;
        used += member.size;
        if (member.name.empty() || used > data.size() || !names.insert(Lower(member.name)).second)
            return false;
        members.push_back(member);
    }
    return true;
}

// Returns false if the game could not hold the result.
bool Write_Archive(const Bytes& original, const vector<Member>& members, Bytes& out) {
    uint64_t index_size = 16;
    for (const Member& member : members)
        index_size += 9 + member.name.size();
    uint64_t offset = index_size, total = index_size;
    for (const Member& member : members)
        total += member.replacement ? member.replacement->size() : member.size;
    if (index_size > MAX_ARCHIVE_INDEX || total > MAX_ARCHIVE)
        return false;

    out.clear();
    out.reserve((size_t)total);
    out.insert(out.end(), { 'B', 'I', 'G', 'F' });
    Put32(out, (uint32_t)total);
    Put32(out, (uint32_t)members.size());
    Put32(out, (uint32_t)index_size);
    for (const Member& member : members) {
        size_t size = member.replacement ? member.replacement->size() : member.size;
        Put32(out, (uint32_t)offset);
        Put32(out, (uint32_t)size);
        out.insert(out.end(), member.name.begin(), member.name.end());
        out.push_back(0);
        offset += size;
    }
    for (const Member& member : members) {
        if (member.replacement)
            out.insert(out.end(), member.replacement->begin(), member.replacement->end());
        else
            out.insert(out.end(), original.begin() + member.offset, original.begin() + member.offset + member.size);
    }
    return true;
}

//------------------------------------ mods -------------------------------------
struct Replacement {
    Bytes data;
    string mod;
};

const std::set<string> known_features{ "navmap-3d", "strafe", "flight-script", "cockpit", "hud", "weapon-effects", "visible-weapons" };

const char MODELS[] = "spacegeo.iff", TEXTURES[] = "spacetex.iff";

struct Loaded_Mod {
    vector<string> features;
    map<string, string> settings;
    string name;
    map<string, Bytes> files; // lower case, "name.ext" or "archive.ext/member"
};

string Extension(const string& name) {
    size_t dot = name.rfind('.');
    return dot == string::npos ? "" : name.substr(dot + 1);
}

bool Is_Plain_Name(const string& name) {
    if (name.empty() || name.size() > 63 || name[0] == '.' || name.back() == '.')
        return false;
    for (char c : name)
        if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && c != '_' && c != '-' && c != '.')
            return false;
    return name.find("..") == string::npos;
}

bool Is_Save_Game(const string& name) {
    return name.size() == 10 && !name.compare(0, 4, "game") && isdigit((unsigned char)name[4]) && isdigit((unsigned char)name[5]);
}

// A FORM's stated size must fit in the file. The game itself does not check.
bool Is_Form(const Bytes& data) {
    return data.size() >= 12 && !memcmp(data.data(), "FORM", 4) && Get32(data, 4) <= data.size() - 8;
}

// "1.2.3.4" as 1002003004. A part above 999 counts as 999, or it would run into the next one.
uint64_t Version_Number(const string& text) {
    unsigned part[4]{}, at = 0;
    for (char c : text) {
        if (c == '.' && at < 3)
            at++;
        else if (c >= '0' && c <= '9')
            part[at] = (std::min)(part[at] * 10 + (c - '0'), 999u);
        else
            break;
    }
    return ((part[0] * 1000ull + part[1]) * 1000 + part[2]) * 1000 + part[3];
}

// What is wrong with a changed game file, or nullptr.
const char* Check_Game_File(const string& key, const Bytes& data, bool allow_unchecked) {
    const size_t slash = key.find('/');
    const string archive = key.substr(0, slash);
    const bool is_model = archive == MODELS, is_texture = archive == TEXTURES;
    auto check = [&](const uint8_t* at, size_t size) {
        MODEL_INFO model;
        TEXTURE_INFO texture;
        return is_model ? Check_Model(at, size, model) : Check_Texture(at, size, texture);
    };
    vector<Member> members;
    if (!is_model && !is_texture) {
        if (!allow_unchecked)
            return "is a kind of game file this patch cannot check, so it is not used";
        const string kind = slash == string::npos ? Extension(key) : "iff";
        const bool is_archive = slash == string::npos && (kind == "iff" || kind == "big") && Read_Archive(data, members);
        return kind == "shp" || kind == "adp" || is_archive || (kind == "iff" && Is_Form(data)) ? nullptr : "is not a valid game file";
    }
    if (slash != string::npos)
        return check(data.data(), data.size());
    if (!Read_Archive(data, members))
        return "is not a valid game archive";
    for (const Member& member : members)
        if (const char* reason = check(data.data() + member.offset, member.size))
            return reason;
    return nullptr;
}

bool Is_Picture(const Bytes& data) {
    if (data.size() < 33 || memcmp(data.data(), "\x89PNG\r\n\x1A\n\0\0\0\rIHDR", 16))
        return false;
    const uint32_t width = Get32(data, 16), height = Get32(data, 20);
    return width && height && width <= MAX_PICTURE_SIZE && height <= MAX_PICTURE_SIZE;
}

// Turns "files/..." into the name used in Loaded_Mod::files. Returns an error text, or nullptr.
const char* Resolve_Name(const string& entry, const wstring& game_dir, string& key) {
    string path = entry.substr(6);
    size_t slash = path.find('/');
    string file = path.substr(0, slash);
    if (slash == string::npos) {
        string extension = Extension(file);
        if (!Is_Plain_Name(file) || (extension != "iff" && extension != "big" && extension != "shp" && extension != "adp"))
            return "is not a kind of game file that mods may replace";
        if (Is_Save_Game(file))
            return "is a saved game";
        if (!File_Exists(game_dir + L"\\" + Widen(file)))
            return "does not match any game file";
        key = file;
        return nullptr;
    }
    string member = path.substr(slash + 1);
    if (!Is_Plain_Name(file) || !Is_Plain_Name(member) || member.size() > MAX_MEMBER_NAME || Extension(member) != (file == "hd" || file == "planets" || file == "cockpit" ? "png" : "iff"))
        return "has a name that is not allowed";
    if (file == "cockpit") {
        const auto id = member.substr(0, member.size() - 4);
        if (id != "default" && (id.empty() || id.size() > 3 || id[0] == '0' ||
            id.find_first_not_of("0123456789") != string::npos || atoi(id.c_str()) >= 0x8F))
            return "needs default.png or a ship type from 1 to 142";
        key = MODPACK_COCKPIT + member;
        return nullptr;
    }
    if (file == "spacetex" && member.size() - 4 > MAX_TEXTURE_BASE)
        return "has a name longer than 11 letters, the game's limit for textures";
    if (file == "hd" || file == "planets") {
        const size_t dot = member.find('.');
        const string kind = dot == string::npos ? "" : member.substr(dot);
        if (kind != ".color.png" && kind != ".normal.png" && kind != ".surface.png" && kind != ".glow.png")
            return "should end in .color.png, .normal.png, .surface.png or .glow.png";
        if (dot > MAX_TEXTURE_BASE)
            return "has a name longer than 11 letters, the game's limit for textures";
        key = file == "hd" ? member : MODPACK_PLANET + member;
        return nullptr;
    }
    for (const char* extension : { ".iff", ".big" }) {
        if (File_Exists(game_dir + L"\\" + Widen(file + extension))) {
            key = file + extension + "/" + member;
            return nullptr;
        }
    }
    return "does not match any game archive";
}

// Why this patch cannot use a mod, or empty.
string Why_Not(Json& info, uint64_t patch_version) {
    if (info.values["format"] != "1")
        return "it uses mod format " + Shown(info.values["format"]) + ", and this patch reads format 1";
    if (Version_Number(info.values["needs_patch"]) > patch_version)
        return "it needs patch version " + Shown(info.values["needs_patch"]);
    // Mods for other games may use the same format. One which names no game is for this one.
    if (info.values.count("game") && Lower(info.values["game"]) != "privateer2")
        return "it is for another game: " + Shown(info.values["game"]);
    for (const string& feature : info.features)
        if (!known_features.count(feature))
            return "this patch does not have the feature " + Shown(feature);
    return "";
}

// An open mod file. The zip stays on the disk and is read a file at a time.
class Mod_Zip {
public:
    mz_zip_archive zip{};
    vector<mz_zip_archive_file_stat> entries;
    string error;

    Mod_Zip() = default;
    Mod_Zip(const Mod_Zip&) = delete;
    Mod_Zip& operator=(const Mod_Zip&) = delete;
    ~Mod_Zip() {
        if (is_open)
            mz_zip_reader_end(&zip);
        if (file)
            fclose(file);
    }

    bool Open(const wstring& path) {
        if (_wfopen_s(&file, path.c_str(), L"rbS") || !file || _fseeki64(file, 0, SEEK_END) || (uint64_t)_ftelli64(file) > MAX_MOD_FILE) {
            error = "the file cannot be read or is too large";
            return false;
        }
        rewind(file);
        if (!mz_zip_reader_init_cfile(&zip, file, 0, 0)) {
            error = "it is not a valid zip file";
            return false;
        }
        is_open = true;
        const unsigned count = mz_zip_reader_get_num_files(&zip);
        if (count > MAX_ENTRIES) {
            error = "it holds too many files";
            return false;
        }
        entries.resize(count);
        uint64_t unpacked = 0;
        std::set<string> names;
        vector<std::pair<uint64_t, uint64_t>> places;
        for (unsigned i = 0; i < count; ++i) {
            mz_zip_archive_file_stat& entry = entries[i];
            if (!mz_zip_reader_file_stat(&zip, i, &entry)) {
                error = "its file list is damaged";
                return false;
            }
            if (!names.insert(Lower(entry.m_filename)).second) {
                error = Shown(Lower(entry.m_filename)) + " is in the mod twice";
                return false;
            }
            // Added up one by one, so that no size can make the sum start again from 0.
            if (entry.m_uncomp_size > MAX_UNPACKED || (unpacked += entry.m_uncomp_size) > MAX_UNPACKED) {
                error = "it unpacks to too much data";
                return false;
            }
            const uint64_t start = entry.m_local_header_ofs, size = 30 + (uint64_t)strlen(entry.m_filename) + entry.m_comp_size;
            if (entry.m_comp_size > MAX_MOD_FILE || start > MAX_MOD_FILE || start + size > zip.m_central_directory_file_ofs) {
                error = "its file list is damaged";
                return false;
            }
            places.push_back({ start, start + size });
        }
        std::sort(places.begin(), places.end());
        for (size_t i = 1; i < places.size(); ++i)
            if (places[i].first < places[i - 1].second) {
                error = "files in it overlap";
                return false;
            }
        return true;
    }

    bool Extract(unsigned at, Bytes& data) {
        data.resize((size_t)entries[at].m_uncomp_size);
        return data.empty() || mz_zip_reader_extract_to_mem(&zip, at, data.data(), data.size(), 0);
    }

    // mod.json, which every mod needs.
    bool Read_Info(Json& info) {
        Bytes data;
        for (unsigned i = 0; i < entries.size(); ++i) {
            if (Lower(entries[i].m_filename) != "mod.json")
                continue;
            if (entries[i].m_uncomp_size > MAX_INFO || !Extract(i, data) || !info.Parse(data)) {
                error = "mod.json is not valid";
                return false;
            }
            if (!info.values["name"].empty())
                return true;
            break;
        }
        error = "mod.json is missing or has no name";
        return false;
    }

private:
    FILE* file = nullptr;
    bool is_open = false;
};

// A manifest only selects files already in this zip. No name from it becomes a disk path.
// The launcher writes disabled ids in mods.ini, keyed by the archive's file name.
using Disabled = map<string, std::set<string>>;

bool Component_Id(const string& id) {
    if (id.empty() || id.size() > 64)
        return false;
    for (char c : id)
        if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && c != '_' && c != '-')
            return false;
    return true;
}

bool Omitted_Files(Mod_Zip& zip, const wstring& path, const Disabled& disabled, std::set<string>& omit) {
    unsigned at = 0;
    while (at < zip.entries.size() && Lower(zip.entries[at].m_filename) != "components.tsv")
        ++at;
    if (at == zip.entries.size())
        return true;
    Bytes data;
    if (zip.entries[at].m_uncomp_size > MAX_COMPONENTS_FILE || !zip.Extract(at, data) || data.empty() ||
        !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char*)data.data(), (int)data.size(), nullptr, 0))
        return false;
    const string text(data.begin(), data.end());
    const auto off = disabled.find(Lower(Narrow(path.substr(path.find_last_of(L"\\/") + 1))));
    std::set<string> names;
    for (const auto& entry : zip.entries)
        if (!entry.m_is_directory)
            names.insert(Lower(entry.m_filename));
    map<string, string> labels;
    map<string, bool> selected;
    std::set<std::pair<string, string>> rows;
    for (size_t pos = 0; pos < text.size();) {
        size_t end = text.find('\n', pos);
        if (end == string::npos)
            end = text.size();
        string line = text.substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        const size_t tab = line.find('\t'), next = line.find('\t', tab + 1);
        if (tab == string::npos || next == string::npos || line.find('\t', next + 1) != string::npos)
            return false;
        const string id = line.substr(0, tab), label = line.substr(tab + 1, next - tab - 1), name = Lower(line.substr(next + 1));
        if (!Component_Id(id) || label.empty() || label.size() > 100 || label.front() == ' ' || label.back() == ' ' ||
            std::any_of(label.begin(), label.end(), [](unsigned char c) { return c < 32 || c == 127; }) ||
            name.compare(0, 6, "files/") || !names.count(name) || !rows.emplace(id, name).second || rows.size() > MAX_COMPONENT_ROWS)
            return false;
        auto added = labels.emplace(id, label);
        if (labels.size() > MAX_COMPONENTS || added.first->second != label)
            return false;
        // A shared texture survives until the last component that needs it is turned off.
        selected[name] |= off == disabled.end() || !off->second.count(id);
    }
    for (const auto& owner : selected)
        if (!owner.second)
            omit.insert(owner.first);
    return true;
}

struct Rules {
    wstring game_dir, mods_dir;
    uint64_t patch_version;
    bool allow_unchecked;
    const Disabled& disabled;
};

bool Load_Mod_File(const wstring& path, const Rules& rules, Loaded_Mod& mod, string& error) {
    Mod_Zip zip;
    Json info;
    if (!zip.Open(path) || !zip.Read_Info(info)) {
        error = zip.error;
        return false;
    }
    error = Why_Not(info, rules.patch_version);
    if (!error.empty())
        return false;
    std::set<string> omit, resolved;
    if (!Omitted_Files(zip, path, rules.disabled, omit)) {
        error = "components.tsv is invalid or names a missing file";
        return false;
    }
    mod.features = info.features;
    mod.settings = info.settings;
    // Reserved fields can only come from independently bounded, compiled entries.
    mod.settings.erase(".flight");
    mod.settings.erase(".cockpit");
    auto has = [&](const char* key) { return std::find(mod.features.begin(), mod.features.end(), key) != mod.features.end(); };
    const bool flight = has("flight-script"), cockpit = has("cockpit");
    bool has_frame = false;
    if (flight && has("strafe")) {
        error = "choose flight-script or legacy strafe";
        return false;
    }
    mod.name = Shown(info.values["name"]);
    if (!info.values["version"].empty())
        mod.name += " " + Shown(info.values["version"]);

    static const std::set<string> programs{ "exe", "dll", "com", "bat", "cmd", "ps1", "vbs", "vbe", "js", "jse", "wsf", "scr", "msi", "lnk", "hta", "pif", "cpl", "sys" };
    for (unsigned i = 0; i < zip.entries.size(); ++i) {
        if (zip.entries[i].m_is_directory)
            continue;
        const string name = Lower(zip.entries[i].m_filename), shown = Shown(name);
        if (programs.count(Extension(name))) {
            error = "it contains a program or script: " + shown;
            return false;
        }
        if (Extension(name) == "p2s") {
            const bool control = name == "flight.p2s";
            const string field = control ? ".flight" : ".cockpit";
            Bytes data;
            if (!(control ? flight : cockpit && name == "cockpit.p2s") || mod.settings.count(field)
                || zip.entries[i].m_uncomp_size > P2Script::MaxBytes || !zip.Extract(i, data)) {
                error = "invalid, undeclared or oversized script: " + shown;
                return false;
            }
            const string source(data.begin(), data.end());
            P2Script::Program program;
            if (!program.compile(source, control ? P2Script::Event::Flight : P2Script::Event::Cockpit, error)) {
                error = shown + ", " + error;
                return false;
            }
            mod.settings[field] = source;
            continue;
        }
        if (name.compare(0, 6, "files/"))
            continue;
        if (!name.compare(0, 14, "files/cockpit/")) {
            if (!cockpit) {
                error = "cockpit pictures need the cockpit feature";
                return false;
            }
            has_frame = true;
        }
        string key;
        if (const char* reason = Resolve_Name(name, rules.game_dir, key)) {
            error = shown + " " + reason;
            return false;
        }
        const bool is_picture = Extension(key) == "png";
        if (is_picture && zip.entries[i].m_uncomp_size > MAX_PICTURE_FILE) {
            error = shown + " is larger than a picture may be";
            return false;
        }
        Bytes data;
        if (!zip.Extract(i, data)) {
            error = shown + " is damaged";
            return false;
        }
        if (is_picture && !Is_Picture(data)) {
            error = shown + " is not a PNG picture of at most 2048 x 2048";
            return false;
        }
        if (!is_picture)
            if (const char* reason = Check_Game_File(key, data, rules.allow_unchecked)) {
                error = shown + " " + reason;
                return false;
            }
        if (!resolved.insert(key).second) {
            error = shown + " is in the mod twice";
            return false;
        }
        // Even a disabled entry must pass the same checks as a selected one.
        if (!omit.count(name))
            mod.files.emplace(key, std::move(data));
    }
    if ((flight && !mod.settings.count(".flight")) || (cockpit && !has_frame)) {
        error = flight && !mod.settings.count(".flight") ? "missing flight.p2s" : "missing cockpit picture";
        return false;
    }
    return true;
}

// The same, for when there is no memory for it.
bool Load_Mod(const wstring& path, const Rules& rules, Loaded_Mod& mod, string& error) {
    try {
        return Load_Mod_File(path, rules, mod, error);
    }
    catch (const std::bad_alloc&) {
        mod = Loaded_Mod();
        error = "there is not enough memory for it";
        return false;
    }
}

// Mods of the same "group", and those which name each other under "conflicts", cannot be on together. The lower one stays,
// but only if it is really used: one that is broken, or for which there is no room left, pushes nobody out.
// The launcher has the same rule, in ModList.Settle.
void Drop_Rivals(vector<wstring>& mods, const Rules& rules, Disabled& effective) {
    const size_t count = mods.size(), NOBODY = SIZE_MAX;
    enum : char { BAD, UNCHECKED, GOOD };
    vector<Json> infos(count);
    vector<char> state(count), too_much(count);
    vector<uint64_t> game_data(count);
    vector<map<string, uint64_t>> pictures(count);
    vector<size_t> winner(count);               // the mod which pushes this one out
    for (size_t i = 0; i < count; i++) {
        Mod_Zip zip;
        const wstring path = rules.mods_dir + L"\\" + mods[i];
        std::set<string> omit;
        state[i] = zip.Open(path) && zip.Read_Info(infos[i]) && Why_Not(infos[i], rules.patch_version).empty() &&
            Omitted_Files(zip, path, rules.disabled, omit) ? UNCHECKED : BAD;
        bool any = false;
        for (const auto& entry : zip.entries) {
            const string name = Lower(entry.m_filename);
            if (state[i] == BAD || entry.m_is_directory || name.compare(0, 6, "files/") || omit.count(name))
                continue;
            any = true;
            if (Extension(name) == "png")
                pictures[i][name] = entry.m_uncomp_size;
            else
                game_data[i] += entry.m_uncomp_size;
        }
        // An empty selection still gets validated, but cannot push a rival out.
        if (!omit.empty() && !any && infos[i].features.empty())
            state[i] = BAD;
    }
    auto names = [](Json& a, Json& b) {
        const string id = Lower(b.values["id"]);
        return !id.empty() && std::any_of(a.conflicts.begin(), a.conflicts.end(), [&](const string& c) { return Lower(c) == id; });
    };
    auto are_rivals = [&](size_t a, size_t b) {
        const string group = Lower(infos[a].values["group"]);
        return (!group.empty() && group == Lower(infos[b].values["group"])) || names(infos[a], infos[b]) || names(infos[b], infos[a]);
    };
    auto is_good = [&](size_t i) {
        if (state[i] == UNCHECKED) {
            Loaded_Mod mod;
            string error;
            state[i] = Load_Mod(rules.mods_dir + L"\\" + mods[i], rules, mod, error) ? GOOD : BAD;
        }
        return state[i] == GOOD;
    };
    auto takes_part = [&](size_t i) { return state[i] != BAD && !too_much[i] && winner[i] == NOBODY; };

    // A pack may yield one part to a standalone alternative, in either load order.
    // Only the yielding pack opts in. A rejected or empty alternative cannot hide a part.
    std::set<string> alternatives;
    for (size_t i = 0; i < count; ++i)
        if (state[i] != BAD && Component_Id(infos[i].values["defer_part"]) && !infos[i].values["defer_to"].empty())
            alternatives.insert(Lower(infos[i].values["defer_to"]));
    auto alternative = [&](size_t i) {
        return infos[i].values["defer_part"].empty() && alternatives.count(Lower(infos[i].values["id"]));
    };

    // The first winner for which there is no room, or NOBODY. The room is given out in load order, as ModPack_Build does it.
    auto find_too_much = [&]() {
        uint64_t data = 0, picture_data = 0;
        bool has_winner = !alternatives.empty();
        for (size_t i = 0; i < count; i++) {
            has_winner |= winner[i] != NOBODY;
            if (takes_part(i)) {
                data += game_data[i];
                for (const auto& picture : pictures[i])
                    picture_data += picture.second;
            }
        }
        if (!has_winner || (data <= MAX_GAME_DATA && picture_data <= MAX_PICTURES))
            return NOBODY;
        map<string, uint64_t> used;
        data = picture_data = 0;
        for (size_t i = 0; i < count; i++) {
            if (!takes_part(i) || !is_good(i))
                continue;
            uint64_t new_pictures = picture_data;
            for (const auto& picture : pictures[i]) {
                const auto old = used.find(picture.first);
                new_pictures += picture.second - (old == used.end() ? 0 : old->second);
            }
            if (data + game_data[i] > MAX_GAME_DATA || new_pictures > MAX_PICTURES) {
                if (alternative(i) || std::find(winner.begin(), winner.end(), i) != winner.end())
                    return i;
                continue;
            }
            data += game_data[i];
            picture_data = new_pictures;
            for (const auto& picture : pictures[i])
                used[picture.first] = picture.second;
        }
        return NOBODY;
    };

    // Each round takes one more mod out, so this ends.
    for (;;) {
        winner.assign(count, NOBODY);
        for (size_t i = count; i-- > 0;)
            for (size_t k = i + 1; k < count && takes_part(i); k++)
                if (takes_part(k) && are_rivals(i, k) && is_good(k))
                    winner[i] = k;
        const size_t loser = find_too_much();
        if (loser == NOBODY)
            break;
        too_much[loser] = true;
    }
    for (size_t i = 0; i < count; ++i) {
        const string& part = infos[i].values["defer_part"];
        const string id = Lower(infos[i].values["defer_to"]);
        if (!takes_part(i) || !Component_Id(part) || id.empty())
            continue;
        for (size_t k = 0; k < count; ++k)
            if (takes_part(k) && alternative(k) && Lower(infos[k].values["id"]) == id && is_good(k)) {
                effective[Lower(Narrow(mods[i]))].insert(part);
                Log(false, "Mods: %s part %s disabled by %s", Narrow(mods[i]).c_str(), part.c_str(), Narrow(mods[k]).c_str());
                break;
            }
    }
    for (size_t i = 0; i < count; i++)
        if (too_much[i])
            Log(true, "Mods: skipped %s because all mods together change too much", Narrow(mods[i]).c_str());
        else if (winner[i] != NOBODY)
            Log(false, "Mods: %s is left out because it cannot be on together with %s", Narrow(mods[i]).c_str(), Narrow(mods[winner[i]]).c_str());
    vector<wstring> left;
    for (size_t i = 0; i < count; i++)
        if (!too_much[i] && winner[i] == NOBODY)
            left.push_back(mods[i]);
    mods = left;
}

// mods.ini: one "file name=1" or "file name=0" line per mod, in load order. New mods load last unless the author requests a first start switched off.
// If the file is there but cannot be read, no mod is on: one that was switched off must not come back by itself.
vector<wstring> Enabled_Mods(const wstring& mods_dir, const wstring& mods_ini, Disabled& disabled,
    uint64_t patch_version, MODPACK_FEATURES* features) {
    vector<wstring> found, enabled;
    WIN32_FIND_DATAW item;
    HANDLE search = FindFirstFileW((mods_dir + L"\\*.p2mod").c_str(), &item);
    if (search != INVALID_HANDLE_VALUE) {
        do {
            if (!(item.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                found.push_back(item.cFileName);
        } while (FindNextFileW(search, &item));
        FindClose(search);
    }
    std::sort(found.begin(), found.end(), [](const wstring& a, const wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });

    if (found.size() > MAX_MODS) {
        Log(true, "Mods: only the first %u of %u mods are used", MAX_MODS, (unsigned)found.size());
        found.resize(MAX_MODS);
    }

    Bytes ini;
    if (!Read_File(mods_ini, ini, MAX_INI) && GetFileAttributesW(mods_ini.c_str()) != INVALID_FILE_ATTRIBUTES) {
        Log(true, "Mods: all mods are off, because mods.ini cannot be read");
        return enabled;
    }
    // Before packaged switches existed, these two effects followed the Video page.
    // Keep that behaviour without the pack. An installed, disabled pack can veto it.
    std::set<string> switched_off;
    auto manifest = [&](const wstring& name, Json& info) {
        Mod_Zip zip;
        return zip.Open(mods_dir + L"\\" + name) && zip.Read_Info(info) && Why_Not(info, patch_version).empty();
    };
    auto remember_off = [&](const Json& info) {
        for (const string& feature : info.features)
            if (feature == "weapon-effects" || feature == "visible-weapons")
                switched_off.insert(feature);
    };
    string text(ini.begin(), ini.end());
    if (!text.compare(0, 3, "\xEF\xBB\xBF"))
        text.erase(0, 3);
    for (size_t pos = 0; pos < text.size();) {
        size_t line_end = text.find_first_of("\r\n", pos);
        if (line_end == string::npos)
            line_end = text.size();
        string line = text.substr(pos, line_end - pos);
        pos = line_end + 1;
        if (!line.compare(0, 5, ";off\t")) {
            const size_t tab = line.find('\t', 5);
            if (tab == string::npos || tab == 5 || tab + 1 == line.size()) {
                Log(true, "Mods: all mods are off, because the component list in mods.ini is damaged");
                return {};
            }
            auto& ids = disabled[Lower(line.substr(5, tab - 5))];
            size_t start = tab + 1;
            for (;;) {
                const size_t comma = line.find(',', start);
                const string id = line.substr(start, comma - start);
                if (!Component_Id(id)) {
                    Log(true, "Mods: all mods are off, because the component list in mods.ini is damaged");
                    return {};
                }
                ids.insert(id);
                if (comma == string::npos)
                    break;
                start = comma + 1;
            }
            continue;
        }
        size_t equals = line.rfind('=');
        // A comment or a [title] is passed over below, as no mod has that name. A mod's name may start with ; or [ too.
        if (equals == string::npos)
            continue;
        wstring name = Widen(line.substr(0, equals));
        name.erase(name.find_last_not_of(L" \t") + 1);
        auto match = std::find_if(found.begin(), found.end(), [&](const wstring& f) { return !_wcsicmp(f.c_str(), name.c_str()); });
        if (match == found.end())
            continue;
        if (atoi(line.c_str() + equals + 1))
            enabled.push_back(*match);
        else {
            Json info;
            if (features && manifest(*match, info))
                remember_off(info);
            Log(false, "Mods: %s is switched off", Narrow(*match).c_str());
        }
        found.erase(match);
    }
    for (const auto& file : found) {
        Json info;
        if (manifest(file, info) && info.values["default"] == "off") {
            remember_off(info);
            Log(false, "Mods: %s is off by default", Narrow(file).c_str());
        } else
            enabled.push_back(file);
    }
    if (features)
        for (const string& feature : switched_off)
            (*features)[feature] = { { "enabled", "0" } }; // an active provider replaces this below
    return enabled;
}

// The cache folder has a list of the files this loader put there. Nothing else in it is ever removed or written over.
const wchar_t CACHE_LIST[] = L"\\files.txt";

class Cache {
public:
    // Removes the files from last time. False if the folder cannot be used.
    bool Open(const wstring& folder) {
        dir = folder;
        const DWORD attributes = GetFileAttributesW(dir.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
            return false;
        Bytes data;
        if (Read_File(dir + CACHE_LIST, data, 1u << 20)) {
            const string text(data.begin(), data.end());
            for (size_t pos = 0; pos < text.size();) {
                const size_t end = (std::min)(text.find('\n', pos), text.size());
                const string name = text.substr(pos, end - pos);
                pos = end + 1;
                if (Is_Plain_Name(name) && name != "files.txt" && Is_Own_File(dir + L"\\" + Widen(name)) && !DeleteFileW((dir + L"\\" + Widen(name)).c_str()))
                    left.insert(name);
            }
        }
        return Save_List();
    }

    // Writes a file and gives its path. The name goes on the list first, so a crash cannot leave a file nobody knows.
    bool Write(const string& name, const Bytes& data, wstring& path) {
        path = dir + L"\\" + Widen(name);
        if (!left.count(name)) {
            if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES)
                return false;
            left.insert(name);
            if (!Save_List())
                return false;
        }
        return Is_Own_File(path) && Write_File(path, data);
    }

    // For many files at once.
    bool Announce(const vector<string>& names) {
        for (const string& name : names)
            if (!left.count(name) && GetFileAttributesW((dir + L"\\" + Widen(name)).c_str()) == INVALID_FILE_ATTRIBUTES)
                left.insert(name);
        return Save_List();
    }

private:
    wstring dir;
    std::set<string> left;

    static bool Is_Own_File(const wstring& path) {
        const DWORD attributes = GetFileAttributesW(path.c_str());
        return attributes == INVALID_FILE_ATTRIBUTES || !(attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
    }
    bool Save_List() const {
        Bytes data;
        for (const string& name : left) {
            data.insert(data.end(), name.begin(), name.end());
            data.push_back('\n');
        }
        return Write_File(dir + CACHE_LIST, data);
    }
};

} // namespace

//_____________________________________________________________________________________________________________
map<string, wstring> ModPack_Build(const wstring& game_dir, const wstring& mods_dir, const wstring& mods_ini,
    const wstring& cache_dir, uint64_t patch_version, ModPack_Log log, MODPACK_FEATURES* features, bool allow_unchecked) {

    g_log = log;
    map<string, wstring> redirects;
    map<string, Replacement> files;                 // whole game files
    map<string, map<string, Replacement>> archives; // archive -> member, on top of "files"
    map<string, std::pair<string, uint64_t>> pictures; // picture -> the mod it is from, its size
    uint64_t game_data_left = MAX_GAME_DATA, pictures_size = 0;

    Disabled disabled;
    const vector<wstring> all = Enabled_Mods(mods_dir, mods_ini, disabled, patch_version, features);
    Cache cache;
    if (!cache.Open(cache_dir)) {
        if (!all.empty())
            Log(true, "Mods: all mods are off, because the folder for changed files cannot be used: %s", Narrow(cache_dir).c_str());
        return redirects;
    }
    const Rules rules{ game_dir, mods_dir, patch_version, allow_unchecked, disabled };
    vector<wstring> enabled = all;
    Drop_Rivals(enabled, rules, disabled);
    for (const wstring& file_name : enabled) {
        Loaded_Mod mod;
        string error;
        const string shown = Narrow(file_name);
        uint64_t game_data = 0, new_pictures = pictures_size;
        bool is_good = Load_Mod(mods_dir + L"\\" + file_name, rules, mod, error);
        for (const auto& file : mod.files) {
            if (Extension(file.first) != "png")
                game_data += file.second.size();
            else {
                const auto old = pictures.find(file.first);
                new_pictures += file.second.size() - (old == pictures.end() ? 0 : old->second.second);
            }
        }
        if (is_good && (game_data > game_data_left || new_pictures > MAX_PICTURES)) {
            error = "all mods together change too much";
            is_good = false;
        }
        if (!is_good) {
            Log(true, "Mods: skipped %s because %s", shown.c_str(), error.c_str());
            continue;
        }
        game_data_left -= game_data;
        pictures_size = new_pictures;
        if (features)
            for (const string& feature : mod.features) {
                (*features)[feature] = mod.settings;
                // Old and new flight programs compete for the same control channel.
                if (feature == "strafe")
                    (*features)["flight-script"] = mod.settings;
            }
        Log(false, "Mods: loaded %s (%s), %u file(s)", mod.name.c_str(), shown.c_str(), (unsigned)mod.files.size());

        vector<string> names;
        for (const auto& file : mod.files)
            if (Extension(file.first) == "png")
                names.push_back(file.first);
        if (!names.empty())
            cache.Announce(names);
        // Pictures are not merged with anything. They go out at once, as all of them together can take more memory than there is.
        for (const string& name : names) {
            Bytes& data = mod.files[name];
            auto& from = pictures[name];
            if (!from.first.empty())
                Log(false, "Mods: %s from %s is replaced by %s", name.c_str(), from.first.c_str(), mod.name.c_str());
            from = { mod.name, data.size() };
            wstring path;
            if (cache.Write(name, data, path))
                redirects[name] = path;
            else {
                redirects.erase(name);
                Log(true, "Mods: cannot write %s, so the original is used", Narrow(path).c_str());
            }
            mod.files.erase(name);
        }
        // Whole files first, so that a mod's own parts go on top. A whole file also ends what earlier mods changed inside it.
        for (const bool is_whole : { true, false })
            for (auto& file : mod.files) {
                const size_t slash = file.first.find('/');
                if ((slash == string::npos) != is_whole)
                    continue;
                if (is_whole) {
                    const auto parts = archives.find(file.first);
                    if (parts != archives.end()) {
                        for (const auto& part : parts->second)
                            Log(false, "Mods: %s/%s from %s is replaced by %s", file.first.c_str(), part.first.c_str(), part.second.mod.c_str(), mod.name.c_str());
                        archives.erase(parts);
                    }
                }
                Replacement& slot = is_whole ? files[file.first] : archives[file.first.substr(0, slash)][file.first.substr(slash + 1)];
                if (!slot.mod.empty())
                    Log(false, "Mods: %s from %s is replaced by %s", file.first.c_str(), slot.mod.c_str(), mod.name.c_str());
                slot.data = std::move(file.second);
                slot.mod = mod.name;
            }
    }

    // Textures before models: a model needs its textures.
    vector<string> changed;
    for (const auto& file : files)
        changed.push_back(file.first);
    for (const auto& archive : archives)
        if (!files.count(archive.first))
            changed.push_back(archive.first);
    std::sort(changed.begin(), changed.end(), [](const string& a, const string& b) { return std::make_pair(a != TEXTURES, a) < std::make_pair(b != TEXTURES, b); });
    std::set<string> textures;
    auto names_of = [&](const string& name) {
        Bytes data;
        vector<Member> members;
        std::set<string> out;
        if (Read_File(game_dir + L"\\" + Widen(name), data, MAX_ARCHIVE) && Read_Archive(data, members))
            for (const Member& member : members)
                out.insert(Lower(member.name));
        return out;
    };

    for (const string& name : changed) {
        const auto whole = files.find(name);
        const auto parts = archives.find(name);
        const bool is_models = name == MODELS, is_textures = name == TEXTURES;
        std::set<string> new_textures;
        Bytes out;
        if (parts == archives.end() && !is_models && !is_textures)
            out = std::move(whole->second.data);
        else {
            Bytes original;
            vector<Member> members;
            if (whole != files.end())
                original = std::move(whole->second.data);
            else
                Read_File(game_dir + L"\\" + Widen(name), original, MAX_ARCHIVE);
            if (!Read_Archive(original, members)) {
                Log(true, "Mods: %s cannot be read as an archive, so changes to it are skipped", name.c_str());
                continue;
            }
            // The game stops if a file it asks for is not there.
            bool is_complete = true;
            if (whole != files.end())
                for (const string& needed : names_of(name))
                    is_complete &= std::any_of(members.begin(), members.end(), [&](const Member& m) { return Lower(m.name) == needed; });
            if (!is_complete) {
                Log(true, "Mods: %s from %s lacks files the game needs, so changes to it are skipped", name.c_str(), whole->second.mod.c_str());
                continue;
            }
            if (is_models && textures.empty())
                textures = names_of(TEXTURES);
            auto lacks_texture = [&](const uint8_t* data, size_t size) {
                MODEL_INFO info;
                if (Check_Model(data, size, info))
                    return true;
                return std::any_of(info.textures.begin(), info.textures.end(), [&](const string& t) { return !textures.count(t + ".iff"); });
            };
            if (is_models && whole != files.end() && std::any_of(members.begin(), members.end(), [&](const Member& m) { return lacks_texture(original.data() + m.offset, m.size); })) {
                Log(true, "Mods: %s from %s has a model whose texture is missing, so changes to it are skipped", name.c_str(), whole->second.mod.c_str());
                continue;
            }
            if (parts != archives.end())
                for (auto& item : parts->second) {
                    if (is_models && lacks_texture(item.second.data.data(), item.second.data.size())) {
                        Log(true, "Mods: the model %s from %s is not used, because its texture is missing", item.first.c_str(), item.second.mod.c_str());
                        continue;
                    }
                    auto match = std::find_if(members.begin(), members.end(), [&](const Member& m) { return Lower(m.name) == item.first; });
                    if (match != members.end())
                        match->replacement = &item.second.data;
                    else
                        members.push_back(Member{ item.first, 0, 0, &item.second.data });
                }
            if (!Write_Archive(original, members, out)) {
                Log(true, "Mods: %s would be too large for the game, so changes to it are skipped", name.c_str());
                continue;
            }
            if (is_textures)
                for (const Member& member : members)
                    new_textures.insert(Lower(member.name));
        }
        wstring path;
        if (cache.Write(name, out, path)) {
            redirects[name] = path;
            // Only now can a model count on them. If they were not written, the game has its own.
            if (is_textures)
                textures = std::move(new_textures);
        }
        else
            Log(true, "Mods: cannot write %s, so the original is used", Narrow(path).c_str());
    }
    return redirects;
}
