#pragma once

// Minimal zero-dependency INI configuration parser for SkipIntro v1.2.0.
// Pure C++14 (no Windows API calls) for clean offline unit testing.

#include <cctype>
#include <string>

namespace skip_intro {

struct Config {
    bool        skipLogos      = true;
    bool        verboseLog     = true;
    bool        hasOutdatedIni = false;
    std::string outdatedDetail;
};

namespace detail {

inline std::string TrimAscii(const std::string& s) {
    std::size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) {
        ++a;
    }
    std::size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) {
        --b;
    }
    return s.substr(a, b - a);
}

inline std::string ToLowerAscii(const std::string& s) {
    std::string out = s;
    for (std::size_t i = 0; i < out.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(out[i]);
        if (c >= 'A' && c <= 'Z') {
            out[i] = static_cast<char>(c + ('a' - 'A'));
        }
    }
    return out;
}

inline bool ParseBoolValue(const std::string& val, bool fallback) {
    const std::string lo = ToLowerAscii(TrimAscii(val));
    if (lo == "1" || lo == "true" || lo == "yes" || lo == "on")  return true;
    if (lo == "0" || lo == "false" || lo == "no" || lo == "off") return false;
    return fallback;
}

inline void RecordOutdated(Config& cfg, const char* note) {
    cfg.hasOutdatedIni = true;
    if (cfg.outdatedDetail.find(note) != std::string::npos) {
        return;
    }
    if (!cfg.outdatedDetail.empty()) {
        cfg.outdatedDetail += ", ";
    }
    cfg.outdatedDetail += note;
}

} // namespace detail

inline void ParseIniText(const std::string& text, Config& cfg) {
    std::string section;
    std::size_t pos = 0;
    if (text.size() >= 3
        && static_cast<unsigned char>(text[0]) == 0xEF
        && static_cast<unsigned char>(text[1]) == 0xBB
        && static_cast<unsigned char>(text[2]) == 0xBF)
    {
        pos = 3;
    }

    while (pos < text.size()) {
        std::size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) {
            nl = text.size();
        }
        std::string line = text.substr(pos, nl - pos);
        pos = (nl < text.size()) ? (nl + 1) : text.size();

        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const std::size_t c1 = line.find(';');
        const std::size_t c2 = line.find('#');
        const std::size_t cut = (c1 < c2) ? c1 : c2;
        if (cut != std::string::npos) {
            line.resize(cut);
        }
        line = detail::TrimAscii(line);
        if (line.empty()) {
            continue;
        }
        if (line.front() == '[' && line.back() == ']') {
            section = detail::ToLowerAscii(detail::TrimAscii(line.substr(1, line.size() - 2)));
            if (section == "skipintro") {
                detail::RecordOutdated(cfg, "[SkipIntro] (renamed to [General])");
            }
            continue;
        }
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string key = detail::ToLowerAscii(detail::TrimAscii(line.substr(0, eq)));
        const std::string val = detail::TrimAscii(line.substr(eq + 1));
        if (key.empty()) {
            continue;
        }

        if (section == "general" || section.empty()) {
            if (key == "skiplogos") {
                cfg.skipLogos = detail::ParseBoolValue(val, cfg.skipLogos);
            } else if (key == "verboselog") {
                cfg.verboseLog = detail::ParseBoolValue(val, cfg.verboseLog);
            } else if (key == "verboselogging") {
                detail::RecordOutdated(cfg, "VerboseLogging (renamed to VerboseLog)");
            }
        } else if (section == "skipintro") {
            if (key == "verboselogging") {
                detail::RecordOutdated(cfg, "VerboseLogging (renamed to VerboseLog)");
            }
        }
    }
}

} // namespace skip_intro
