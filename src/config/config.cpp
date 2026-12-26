#include "config/config.h"

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace qs {

namespace {

std::string EscapeJson(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    return out;
}

void SkipWs(const std::string& s, size_t& pos) {
    while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos]))) ++pos;
}

bool ParseString(const std::string& s, size_t& pos, std::string& out) {
    SkipWs(s, pos);
    if (pos >= s.size() || s[pos] != '\"') return false;
    ++pos;
    out.clear();
    while (pos < s.size()) {
        char c = s[pos++];
        if (c == '\"') return true;
        if (c == '\\') {
            if (pos >= s.size()) return false;
            char esc = s[pos++];
            switch (esc) {
                case '\"': out += '\"'; break;
                case '\\': out += '\\'; break;
                case '/':  out += '/';  break;
                case 'b':  out += '\b'; break;
                case 'f':  out += '\f'; break;
                case 'n':  out += '\n'; break;
                case 'r':  out += '\r'; break;
                case 't':  out += '\t'; break;
                case 'u': {
                    if (pos + 4 > s.size()) return false;
                    std::string hex = s.substr(pos, 4);
                    pos += 4;
                    unsigned int cp = 0;
                    sscanf(hex.c_str(), "%4x", &cp);
                    if (cp < 0x80) {
                        out += static_cast<char>(cp);
                    } else if (cp < 0x800) {
                        out += static_cast<char>(0xC0 | (cp >> 6));
                        out += static_cast<char>(0x80 | (cp & 0x3F));
                    } else {
                        out += static_cast<char>(0xE0 | (cp >> 12));
                        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                        out += static_cast<char>(0x80 | (cp & 0x3F));
                    }
                    break;
                }
                default: out += esc; break;
            }
        } else {
            out += c;
        }
    }
    return false;
}

bool ParseInt(const std::string& s, size_t& pos, int& out) {
    SkipWs(s, pos);
    size_t start = pos;
    if (pos < s.size() && (s[pos] == '-' || s[pos] == '+')) ++pos;
    if (pos >= s.size() || !std::isdigit(static_cast<unsigned char>(s[pos]))) return false;
    while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) ++pos;
    out = std::atoi(s.substr(start, pos - start).c_str());
    return true;
}

bool ParseBool(const std::string& s, size_t& pos, bool& out) {
    SkipWs(s, pos);
    if (s.compare(pos, 4, "true") == 0) { pos += 4; out = true; return true; }
    if (s.compare(pos, 5, "false") == 0) { pos += 5; out = false; return true; }
    return false;
}

void SkipValue(const std::string& s, size_t& pos) {
    SkipWs(s, pos);
    if (pos >= s.size()) return;
    if (s[pos] == '\"') {
        std::string dummy;
        ParseString(s, pos, dummy);
    } else if (s[pos] == '{') {
        int depth = 1;
        ++pos;
        while (pos < s.size() && depth > 0) {
            if (s[pos] == '\"') {
                std::string dummy;
                ParseString(s, pos, dummy);
                continue;
            }
            if (s[pos] == '{') ++depth;
            else if (s[pos] == '}') --depth;
            ++pos;
        }
    } else if (s[pos] == '[') {
        int depth = 1;
        ++pos;
        while (pos < s.size() && depth > 0) {
            if (s[pos] == '\"') {
                std::string dummy;
                ParseString(s, pos, dummy);
                continue;
            }
            if (s[pos] == '[') ++depth;
            else if (s[pos] == ']') --depth;
            ++pos;
        }
    } else {
        while (pos < s.size() && s[pos] != ',' && s[pos] != '}' && s[pos] != ']') ++pos;
    }
}

bool ParseHotkeyObject(const std::string& s, size_t& pos, HotkeyBinding& hk) {
    SkipWs(s, pos);
    if (pos >= s.size() || s[pos] != '{') return false;
    ++pos;
    while (pos < s.size()) {
        SkipWs(s, pos);
        if (pos < s.size() && s[pos] == '}') { ++pos; return true; }
        std::string key;
        if (!ParseString(s, pos, key)) return false;
        SkipWs(s, pos);
        if (pos >= s.size() || s[pos] != ':') return false;
        ++pos;
        if (key == "modifiers") {
            int v = 0;
            if (ParseInt(s, pos, v)) hk.modifiers = static_cast<UINT>(v);
        } else if (key == "vk") {
            int v = 0;
            if (ParseInt(s, pos, v)) hk.vk = static_cast<UINT>(v);
        } else if (key == "enabled") {
            bool b = true;
            if (ParseBool(s, pos, b)) hk.enabled = b;
        } else {
            SkipValue(s, pos);
        }
        SkipWs(s, pos);
        if (pos < s.size() && s[pos] == ',') ++pos;
    }
    return false;
}

bool ParseRectObject(const std::string& s, size_t& pos, RectI& rc) {
    SkipWs(s, pos);
    if (pos >= s.size() || s[pos] != '{') return false;
    ++pos;
    while (pos < s.size()) {
        SkipWs(s, pos);
        if (pos < s.size() && s[pos] == '}') { ++pos; return true; }
        std::string key;
        if (!ParseString(s, pos, key)) return false;
        SkipWs(s, pos);
        if (pos >= s.size() || s[pos] != ':') return false;
        ++pos;
        if (key == "x") ParseInt(s, pos, rc.x);
        else if (key == "y") ParseInt(s, pos, rc.y);
        else if (key == "w") ParseInt(s, pos, rc.w);
        else if (key == "h") ParseInt(s, pos, rc.h);
        else SkipValue(s, pos);
        SkipWs(s, pos);
        if (pos < s.size() && s[pos] == ',') ++pos;
    }
    return false;
}

std::string WriteHotkey(const HotkeyBinding& hk) {
    char buf[128];
    snprintf(buf, sizeof(buf), "{\"modifiers\":%u,\"vk\":%u,\"enabled\":%s}",
             hk.modifiers, hk.vk, hk.enabled ? "true" : "false");
    return buf;
}

std::string WriteRect(const RectI& rc) {
    char buf[128];
    snprintf(buf, sizeof(buf), "{\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d}",
             rc.x, rc.y, rc.w, rc.h);
    return buf;
}

std::string ReadFileUtf8(const std::wstring& path) {
    HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return {};
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(hFile, &size) || size.QuadPart <= 0 || size.QuadPart > 1024 * 1024) {
        CloseHandle(hFile);
        return {};
    }
    std::string content(static_cast<size_t>(size.QuadPart), '\0');
    DWORD read = 0;
    ReadFile(hFile, content.data(), static_cast<DWORD>(content.size()), &read, nullptr);
    CloseHandle(hFile);
    content.resize(read);
    return content;
}

bool WriteFileUtf8(const std::wstring& path, const std::string& content) {
    HANDLE hFile = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(hFile, content.data(), static_cast<DWORD>(content.size()), &written, nullptr);
    CloseHandle(hFile);
    return ok && written == content.size();
}

} // namespace

AppConfig LoadConfig(const std::wstring& path) {
    AppConfig cfg;
    cfg.saveDir = GetDefaultSaveDir();

    std::wstring target = path.empty() ? GetConfigPath() : path;
    std::string text = ReadFileUtf8(target);
    if (text.empty()) return cfg;

    size_t pos = 0;
    SkipWs(text, pos);
    if (pos >= text.size() || text[pos] != '{') return cfg;
    ++pos;

    while (pos < text.size()) {
        SkipWs(text, pos);
        if (pos < text.size() && text[pos] == '}') break;
        std::string key;
        if (!ParseString(text, pos, key)) break;
        SkipWs(text, pos);
        if (pos >= text.size() || text[pos] != ':') break;
        ++pos;

        if (key == "hkScreenshot") ParseHotkeyObject(text, pos, cfg.hkScreenshot);
        else if (key == "hkRecordGif") ParseHotkeyObject(text, pos, cfg.hkRecordGif);
        else if (key == "hkFullscreen") ParseHotkeyObject(text, pos, cfg.hkFullscreen);
        else if (key == "gifFps") ParseInt(text, pos, cfg.gifFps);
        else if (key == "gifQuality") ParseInt(text, pos, cfg.gifQuality);
        else if (key == "gifScalePercent") ParseInt(text, pos, cfg.gifScalePercent);
        else if (key == "gifMaxDurationSec") ParseInt(text, pos, cfg.gifMaxDurationSec);
        else if (key == "captureCursor") ParseBool(text, pos, cfg.captureCursor);
        else if (key == "autoSaveCopy") ParseBool(text, pos, cfg.autoSaveCopy);
        else if (key == "saveDir") {
            std::string val;
            if (ParseString(text, pos, val) && !val.empty()) {
                cfg.saveDir = Utf8ToWide(val);
            }
        } else if (key == "cacheMaxFiles") ParseInt(text, pos, cfg.cacheMaxFiles);
        else if (key == "lastRecordRect") ParseRectObject(text, pos, cfg.lastRecordRect);
        else SkipValue(text, pos);

        SkipWs(text, pos);
        if (pos < text.size() && text[pos] == ',') ++pos;
    }

    cfg.gifFps = std::clamp(cfg.gifFps, 5, 30);
    cfg.gifQuality = std::clamp(cfg.gifQuality, 0, 2);
    if (cfg.gifScalePercent != 50 && cfg.gifScalePercent != 75 && cfg.gifScalePercent != 100) {
        cfg.gifScalePercent = 100;
    }
    cfg.gifMaxDurationSec = std::clamp(cfg.gifMaxDurationSec, 5, 600);
    cfg.cacheMaxFiles = std::clamp(cfg.cacheMaxFiles, 5, 500);
    if (cfg.saveDir.empty()) cfg.saveDir = GetDefaultSaveDir();
    return cfg;
}

bool SaveConfig(const AppConfig& cfg, const std::wstring& path) {
    std::wstring target = path.empty() ? GetConfigPath() : path;
    size_t slash = target.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        EnsureDirectory(target.substr(0, slash));
    }

    std::ostringstream os;
    os << "{\n";
    os << "  \"hkScreenshot\": " << WriteHotkey(cfg.hkScreenshot) << ",\n";
    os << "  \"hkRecordGif\": " << WriteHotkey(cfg.hkRecordGif) << ",\n";
    os << "  \"hkFullscreen\": " << WriteHotkey(cfg.hkFullscreen) << ",\n";
    os << "  \"gifFps\": " << cfg.gifFps << ",\n";
    os << "  \"gifQuality\": " << cfg.gifQuality << ",\n";
    os << "  \"gifScalePercent\": " << cfg.gifScalePercent << ",\n";
    os << "  \"gifMaxDurationSec\": " << cfg.gifMaxDurationSec << ",\n";
    os << "  \"captureCursor\": " << (cfg.captureCursor ? "true" : "false") << ",\n";
    os << "  \"autoSaveCopy\": " << (cfg.autoSaveCopy ? "true" : "false") << ",\n";
    os << "  \"saveDir\": \"" << EscapeJson(WideToUtf8(cfg.saveDir)) << "\",\n";
    os << "  \"cacheMaxFiles\": " << cfg.cacheMaxFiles << ",\n";
    os << "  \"lastRecordRect\": " << WriteRect(cfg.lastRecordRect) << "\n";
    os << "}\n";

    return WriteFileUtf8(target, os.str());
}

} // namespace qs
