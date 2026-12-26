// Mod files (.p2mod): a zip holding mod.json and files\. Mods hold data only.
//   files/NAME.EXT          replaces a game file
//   files/ARCHIVE/name.iff  replaces or adds one file inside ARCHIVE.IFF or ARCHIVE.BIG
//   files/PLANETS/NAME.KIND.png  the same four kinds for a planet of the space view, laid out as longitude x latitude
//   files/HD/TEXTURE.KIND.png  full-colour surface for a texture. KIND is color, normal, surface or glow
// Original game files are only read. Merged copies go to the cache folder.

#include <windows.h>
#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <set>
#include <vector>
#include "ModPack.h"
#include "miniz/miniz.h"

using std::map;
using std::string;
using std::vector;
using std::wstring;

typedef vector<uint8_t> Bytes;

namespace {

const size_t MAX_MOD_FILE = 256u << 20;
const size_t MAX_UNPACKED = 256u << 20;         // of one mod, and of the game files of all mods together
const unsigned MAX_ENTRIES = 4096;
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

bool Read_File(const wstring& path, Bytes& out, size_t max_size) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(file, &size) && size.QuadPart >= 0 && (ULONGLONG)size.QuadPart <= max_size;
    if (ok) {
        out.resize((size_t)size.QuadPart);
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
bool Read_Archive(const Bytes& data, vector<Member>& members) {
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
        members.push_back(member);
    }
    return true;
}

Bytes Write_Archive(const Bytes& original, const vector<Member>& members) {
    size_t offset = 16, total;
    for (const Member& member : members)
        offset += 9 + member.name.size();
    const size_t index_size = offset;
    total = offset;
    for (const Member& member : members)
        total += member.replacement ? member.replacement->size() : member.size;

    Bytes out;
    out.reserve(total);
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
    return out;
}

//------------------------------------ mods -------------------------------------
struct Replacement {
    Bytes data;
    string mod;
};

const std::set<string> known_features{ "navmap-3d", "strafe", "hud" };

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

unsigned Version_Number(const string& text) {
    unsigned part[3]{};
    sscanf_s(text.c_str(), "%u.%u.%u", &part[0], &part[1], &part[2]);
    return part[0] * 1000000 + part[1] * 1000 + part[2];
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
    if (!Is_Plain_Name(file) || !Is_Plain_Name(member) || member.size() > MAX_MEMBER_NAME || Extension(member) != (file == "hd" || file == "planets" ? "png" : "iff"))
        return "has a name that is not allowed";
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
string Why_Not(Json& info, unsigned patch_version) {
    if (info.values["format"] != "1")
        return "it uses mod format " + info.values["format"] + ", and this patch reads format 1";
    if (Version_Number(info.values["needs_patch"]) > patch_version)
        return "it needs patch version " + info.values["needs_patch"];
    // Mods for other games may use the same format. One which names no game is for this one.
    if (info.values.count("game") && Lower(info.values["game"]) != "privateer2")
        return "it is for another game: " + info.values["game"];
    for (const string& feature : info.features)
        if (!known_features.count(feature))
            return "this patch does not have the feature " + feature;
    return "";
}

// Reads mod.json only.
bool Read_Info(const wstring& path, Json& info) {
    FILE* file = nullptr;
    if (_wfopen_s(&file, path.c_str(), L"rb") || !file)
        return false;
    mz_zip_archive zip{};
    bool is_good = false;
    if (mz_zip_reader_init_cfile(&zip, file, 0, 0)) {
        const int at = mz_zip_reader_locate_file(&zip, "mod.json", nullptr, 0);
        mz_zip_archive_file_stat stat;
        if (at >= 0 && mz_zip_reader_file_stat(&zip, at, &stat) && stat.m_uncomp_size <= 1u << 20) {
            Bytes data((size_t)stat.m_uncomp_size);
            is_good = !data.empty() && mz_zip_reader_extract_to_mem(&zip, at, data.data(), data.size(), 0) && info.Parse(data);
        }
        mz_zip_reader_end(&zip);
    }
    fclose(file);
    return is_good;
}

// Mods of the same "group", and those which name each other under "conflicts", cannot be on together. The lower one stays.
void Drop_Rivals(vector<wstring>& mods, const wstring& mods_dir, unsigned patch_version) {
    vector<Json> infos(mods.size());
    vector<char> is_usable(mods.size());
    for (size_t i = 0; i < mods.size(); i++)
        is_usable[i] = Read_Info(mods_dir + L"\\" + mods[i], infos[i]) && Why_Not(infos[i], patch_version).empty();
    auto names = [](Json& a, Json& b) {
        const string id = Lower(b.values["id"]);
        return !id.empty() && std::any_of(a.conflicts.begin(), a.conflicts.end(), [&](const string& c) { return Lower(c) == id; });
    };
    for (size_t i = mods.size(); i-- > 0;)
        for (size_t k = i + 1; k < mods.size() && is_usable[i]; k++) {
            const string group = Lower(infos[i].values["group"]);
            if (!is_usable[k] || !((!group.empty() && group == Lower(infos[k].values["group"])) || names(infos[i], infos[k]) || names(infos[k], infos[i])))
                continue;
            Log(false, "Mods: %s is left out because it cannot be on together with %s", Narrow(mods[i]).c_str(), Narrow(mods[k]).c_str());
            is_usable[i] = 0;
            mods[i].clear();
        }
    mods.erase(std::remove(mods.begin(), mods.end(), wstring()), mods.end());
}

bool Load_Mod(const wstring& path, const wstring& game_dir, unsigned patch_version, size_t& budget, Loaded_Mod& mod, string& error) {
    Bytes zip_data;
    if (!Read_File(path, zip_data, MAX_MOD_FILE)) {
        error = "the file cannot be read or is too large";
        return false;
    }
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_mem(&zip, zip_data.data(), zip_data.size(), 0)) {
        error = "it is not a valid zip file";
        return false;
    }
    struct Closer {
        mz_zip_archive* zip;
        ~Closer() { mz_zip_reader_end(zip); }
    } closer{ &zip };

    unsigned count = mz_zip_reader_get_num_files(&zip);
    if (count > MAX_ENTRIES) {
        error = "it holds too many files";
        return false;
    }

    static const std::set<string> programs{ "exe", "dll", "com", "bat", "cmd", "ps1", "vbs", "vbe", "js", "jse", "wsf", "scr", "msi", "lnk", "hta", "pif", "cpl", "sys" };
    bool has_info = false;
    for (unsigned i = 0; i < count; ++i) {
        mz_zip_archive_file_stat stat;
        if (!mz_zip_reader_file_stat(&zip, i, &stat)) {
            error = "its file list is damaged";
            return false;
        }
        if (stat.m_is_directory)
            continue;
        string name = Lower(stat.m_filename);
        if (programs.count(Extension(name))) {
            error = "it contains a program or script: " + name;
            return false;
        }
        const bool is_info = name == "mod.json", is_file = !name.compare(0, 6, "files/");
        if (!is_info && !is_file)
            continue;

        string key;
        if (is_file) {
            if (const char* reason = Resolve_Name(name, game_dir, key)) {
                error = name + " " + reason;
                return false;
            }
        }
        if (stat.m_uncomp_size > (is_info ? 1u << 20 : budget)) {
            error = "it unpacks to too much data";
            return false;
        }
        Bytes data((size_t)stat.m_uncomp_size);
        if (!data.empty() && !mz_zip_reader_extract_to_mem(&zip, i, data.data(), data.size(), 0)) {
            error = name + " is damaged";
            return false;
        }
        if (is_file) {
            vector<Member> members;
            if (Extension(name) == "iff" && !Is_Form(data) && (key.find('/') != string::npos || !Read_Archive(data, members))) {
                error = name + " is not a valid game file";
                return false;
            }
            if (Extension(name) == "png" && !Is_Picture(data)) {
                error = name + " is not a PNG picture of at most 2048 x 2048";
                return false;
            }
            budget -= data.size();
            if (!mod.files.emplace(key, std::move(data)).second) {
                error = name + " is in the mod twice";
                return false;
            }
            continue;
        }

        Json info;
        if (!info.Parse(data)) {
            error = "mod.json is not valid";
            return false;
        }
        has_info = true;
        error = Why_Not(info, patch_version);
        if (!error.empty())
            return false;
        mod.features = info.features;
        mod.settings = info.settings;
        mod.name = info.values["name"];
        if (!info.values["version"].empty())
            mod.name += " " + info.values["version"];
    }
    if (!has_info || mod.name.empty()) {
        error = "mod.json is missing or has no name";
        return false;
    }
    return true;
}

// mods.ini: one "file name=1" or "file name=0" line per mod, in load order. Mods it does not list are on and load last.
vector<wstring> Enabled_Mods(const wstring& mods_dir, const wstring& mods_ini) {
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

    Bytes ini;
    Read_File(mods_ini, ini, 1u << 20);
    string text(ini.begin(), ini.end());
    if (!text.compare(0, 3, "\xEF\xBB\xBF"))
        text.erase(0, 3);
    for (size_t pos = 0; pos < text.size();) {
        size_t line_end = text.find_first_of("\r\n", pos);
        if (line_end == string::npos)
            line_end = text.size();
        string line = text.substr(pos, line_end - pos);
        pos = line_end + 1;
        size_t equals = line.rfind('=');
        if (line.empty() || line[0] == ';' || line[0] == '[' || equals == string::npos)
            continue;
        wstring name = Widen(line.substr(0, equals));
        name.erase(name.find_last_not_of(L" \t") + 1);
        auto match = std::find_if(found.begin(), found.end(), [&](const wstring& f) { return !_wcsicmp(f.c_str(), name.c_str()); });
        if (match == found.end())
            continue;
        if (atoi(line.c_str() + equals + 1))
            enabled.push_back(*match);
        else
            Log(false, "Mods: %s is switched off", Narrow(*match).c_str());
        found.erase(match);
    }
    enabled.insert(enabled.end(), found.begin(), found.end());
    return enabled;
}

void Clear_Cache(const wstring& cache_dir) {
    WIN32_FIND_DATAW item;
    HANDLE search = FindFirstFileW((cache_dir + L"\\*.*").c_str(), &item);
    if (search == INVALID_HANDLE_VALUE)
        return;
    do {
        if (!(item.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            DeleteFileW((cache_dir + L"\\" + item.cFileName).c_str());
    } while (FindNextFileW(search, &item));
    FindClose(search);
}

} // namespace

//_____________________________________________________________________________________________________________
map<string, wstring> ModPack_Build(const wstring& game_dir, const wstring& mods_dir, const wstring& mods_ini,
    const wstring& cache_dir, unsigned patch_version, ModPack_Log log, MODPACK_FEATURES* features) {

    g_log = log;
    map<string, wstring> redirects;
    map<string, Replacement> files;                 // whole game files
    map<string, map<string, Replacement>> archives; // archive -> member
    map<string, string> pictures;                   // picture -> the mod it is from
    size_t budget = MAX_UNPACKED;

    Clear_Cache(cache_dir);
    vector<wstring> enabled = Enabled_Mods(mods_dir, mods_ini);
    Drop_Rivals(enabled, mods_dir, patch_version);
    for (const wstring& file_name : enabled) {
        Loaded_Mod mod;
        string error, shown = Narrow(file_name);
        size_t left = MAX_UNPACKED;
        if (!Load_Mod(mods_dir + L"\\" + file_name, game_dir, patch_version, left, mod, error)) {
            Log(true, "Mods: skipped %s because %s", shown.c_str(), error.c_str());
            continue;
        }
        size_t game_files = 0;
        for (const auto& file : mod.files)
            game_files += Extension(file.first) == "png" ? 0 : file.second.size();
        if (game_files > budget) {
            Log(true, "Mods: skipped %s because %s", shown.c_str(), "all mods together change too much");
            continue;
        }
        budget -= game_files;
        if (features)
            for (const string& feature : mod.features)
                (*features)[feature] = mod.settings;
        Log(false, "Mods: loaded %s (%s), %u file(s)", mod.name.c_str(), shown.c_str(), (unsigned)mod.files.size());
        for (auto& file : mod.files) {
            // Pictures are not merged with anything. They go out at once, as all of them together can take more memory than there is.
            if (Extension(file.first) == "png") {
                const wstring path = cache_dir + L"\\" + Widen(file.first);
                string& from = pictures[file.first];
                if (!from.empty())
                    Log(false, "Mods: %s from %s is replaced by %s", file.first.c_str(), from.c_str(), mod.name.c_str());
                from = mod.name;
                if (Write_File(path, file.second))
                    redirects[file.first] = path;
                else {
                    redirects.erase(file.first);
                    Log(true, "Mods: cannot write %s, so the original is used", Narrow(path).c_str());
                }
                Bytes().swap(file.second);
                continue;
            }
            size_t slash = file.first.find('/');
            Replacement& slot = slash == string::npos ? files[file.first] : archives[file.first.substr(0, slash)][file.first.substr(slash + 1)];
            if (!slot.mod.empty())
                Log(false, "Mods: %s from %s is replaced by %s", file.first.c_str(), slot.mod.c_str(), mod.name.c_str());
            slot.data = std::move(file.second);
            slot.mod = mod.name;
        }
    }

    for (auto& archive : archives) {
        Bytes original;
        vector<Member> members;
        auto whole = files.find(archive.first);
        if (whole != files.end())
            original = std::move(whole->second.data);
        else
            Read_File(game_dir + L"\\" + Widen(archive.first), original, MAX_UNPACKED);
        if (!Read_Archive(original, members)) {
            Log(true, "Mods: %s cannot be read as an archive, so changes to it are skipped", archive.first.c_str());
            if (whole != files.end())
                whole->second.data = std::move(original);
            continue;
        }
        for (auto& item : archive.second) {
            auto match = std::find_if(members.begin(), members.end(), [&](const Member& m) { return Lower(m.name) == item.first; });
            if (match != members.end())
                match->replacement = &item.second.data;
            else
                members.push_back(Member{ item.first, 0, 0, &item.second.data });
        }
        files[archive.first].data = Write_Archive(original, members);
    }

    for (auto& file : files) {
        wstring path = cache_dir + L"\\" + Widen(file.first);
        if (Write_File(path, file.second.data))
            redirects[file.first] = path;
        else
            Log(true, "Mods: cannot write %s, so the original is used", Narrow(path).c_str());
    }
    return redirects;
}
