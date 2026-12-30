#include "pch.h"
#include "Utils.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <fstream>

namespace utils {
static HMODULE g_hModule = NULL;
static std::filesystem::path g_curDirPath;
static std::filesystem::path g_osuDirPath;

void SetMyModuleHandle(HMODULE hModule) {
    g_hModule = hModule;
}

HMODULE GetMyModuleHandle() {
    return g_hModule;
}

void SetCurrentDirPath(const std::filesystem::path &path) {
    g_curDirPath = path;
}

std::filesystem::path GetModulePath(HMODULE *hModule) {
    wchar_t pathOut[MAX_PATH] = {0};
    GetModuleFileNameW(*hModule, pathOut, MAX_PATH);
    return {pathOut};
}

void SetOsuDirPath(const std::filesystem::path &path) {
    g_osuDirPath = path;
}

std::filesystem::path GetCurrentDirPath() {
    return g_curDirPath;
}

std::filesystem::path GetOsuDirPath() {
    return g_osuDirPath;
}

template <typename T>
static T zipField(const char *data) {
    T value;
    std::memcpy(&value, data, sizeof(value));
    return value;
}

bool IsOszArchive(const std::filesystem::path &path) {
    std::ifstream fs(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = fs.tellg();
    constexpr size_t endSize = 22;
    if (size < 30 + 46 + static_cast<std::streamoff>(endSize))
        return false;

    fs.seekg(0);
    char signature[4];
    if (!fs.read(signature, sizeof(signature)) || std::memcmp(signature, "PK\x03\x04", 4) != 0)
        return false;

    // The end record can be followed by up to 65535 bytes of ZIP comment.
    std::string tail(static_cast<size_t>((std::min<std::streamoff>)(size, endSize + UINT16_MAX)), '\0');
    fs.seekg(size - tail.size());
    if (!fs.read(tail.data(), tail.size()))
        return false;

    auto pos = tail.rfind("PK\x05\x06", tail.size() - endSize);
    while (pos != std::string::npos && pos + endSize + zipField<uint16_t>(&tail[pos + 20]) != tail.size())
        pos = pos ? tail.rfind("PK\x05\x06", pos - 1) : std::string::npos;
    if (pos == std::string::npos)
        return false;

    const char *end = tail.data() + pos;
    const auto entries = zipField<uint16_t>(end + 10);
    const auto bytes = zipField<uint32_t>(end + 12);
    const std::streamoff offset = zipField<uint32_t>(end + 16);
    if (zipField<uint32_t>(end + 4) != 0 || !entries || zipField<uint16_t>(end + 8) != entries ||
        offset < 30 || offset + bytes != size - tail.size() + pos)
        return false;

    fs.seekg(offset);
    uint32_t remaining = bytes;
    for (unsigned i = 0; i < entries; ++i) {
        char header[46];
        if (remaining < sizeof(header) || !fs.read(header, sizeof(header)) ||
            std::memcmp(header, "PK\x01\x02", 4) != 0 || zipField<uint32_t>(header + 42) > offset - 30)
            return false;

        const unsigned extra = zipField<uint16_t>(header + 28) + zipField<uint16_t>(header + 30) + zipField<uint16_t>(header + 32);
        if (sizeof(header) + extra > remaining)
            return false;
        fs.ignore(extra);
        remaining -= sizeof(header) + extra;
    }
    return fs && remaining == 0;
}

std::wstring s2ws(const std::string &s) {
    int len;
    int slength = (int)s.length() + 1;
    len = MultiByteToWideChar(CP_ACP, 0, s.c_str(), slength, 0, 0);
    wchar_t *buf = new wchar_t[len];
    MultiByteToWideChar(CP_ACP, 0, s.c_str(), slength, buf, len);
    std::wstring r(buf);
    delete[] buf;
    return r;
}

std::string ws2s(const std::wstring &s) {
    int len;
    int slength = (int)s.length() + 1;
    len = WideCharToMultiByte(CP_ACP, 0, s.c_str(), slength, 0, 0, 0, 0);
    char *buf = new char[len];
    WideCharToMultiByte(CP_ACP, 0, s.c_str(), slength, buf, len, 0, 0);
    std::string r(buf);
    delete[] buf;
    return r;
}

std::string &trim_end(std::string &str) {
    str.erase(std::find_if(str.rbegin(), str.rend(), [](unsigned char ch) {
        return !std::isspace(ch);
    }).base(), str.end());

    return str;
}

std::string &trim_begin(std::string &str) {
    str.erase(str.begin(), std::find_if(str.begin(), str.end(), [](unsigned char ch) {
        return !std::isspace(ch);
    }));
    return str;
}

std::string &trim(std::string &str) {
    return trim_begin(trim_end(str));
}

std::string UrlEncode(const std::string &s) {
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size());
    for (const unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 0x0F]);
        }
    }
    return out;
}

std::vector<std::string> split(std::string res, const char split) {
    std::vector<std::string> result;
    if (res.empty())
        return result;

    std::string::size_type pos;
    while ((pos = res.find(split)) != std::string::npos) {
        auto r = res.substr(0, pos);
        result.push_back(r);
        res.erase(0, pos + 1);
    }

    result.push_back(res);
    return result;
}

std::vector<std::string> split(std::string res, const std::string &split) {
    std::vector<std::string> result;
    if (res.empty())
        return result;

    std::string::size_type pos;
    while ((pos = res.find(split)) != std::string::npos) {
        auto r = res.substr(0, pos);
        result.push_back(r);
        res.erase(0, pos + split.length());
    }

    result.push_back(res);
    return result;
}
}
