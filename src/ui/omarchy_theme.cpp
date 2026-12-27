#include "nova_riff_highway.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/stat.h>

namespace nova_riff {

namespace {

std::string trimToml(std::string_view sv) {
    size_t a = 0;
    while (a < sv.size() && std::isspace(static_cast<unsigned char>(sv[a]))) ++a;
    size_t b = sv.size();
    while (b > a && std::isspace(static_cast<unsigned char>(sv[b - 1]))) --b;
    return std::string(sv.substr(a, b - a));
}

int hexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool parseColorLiteral(std::string_view raw, ColorRGBA& out) {
    std::string s = trimToml(raw);
    if (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') || (s.front() == '\'' && s.back() == '\''))) {
        s = trimToml(std::string_view(s).substr(1, s.size() - 2));
    }
    if (s.empty()) return false;

    if (s[0] == '#') {
        if (s.size() >= 7) {
            int r1 = hexVal(s[1]), r2 = hexVal(s[2]);
            int g1 = hexVal(s[3]), g2 = hexVal(s[4]);
            int b1 = hexVal(s[5]), b2 = hexVal(s[6]);
            if (r1 < 0 || r2 < 0 || g1 < 0 || g2 < 0 || b1 < 0 || b2 < 0) return false;
            uint8_t a = 255;
            if (s.size() >= 9) {
                int a1 = hexVal(s[7]), a2 = hexVal(s[8]);
                if (a1 >= 0 && a2 >= 0) a = static_cast<uint8_t>((a1 << 4) | a2);
            }
            out = ColorRGBA{
                static_cast<uint8_t>((r1 << 4) | r2),
                static_cast<uint8_t>((g1 << 4) | g2),
                static_cast<uint8_t>((b1 << 4) | b2),
                a
            };
            return true;
        }
        return false;
    }

    if (s.rfind("rgba(", 0) == 0 && s.back() == ')') {
        int r = 0, g = 0, b = 0;
        float af = 1.0f;
        if (std::sscanf(s.c_str(), "rgba(%d,%d,%d,%f)", &r, &g, &b, &af) >= 3) {
            uint8_t a = (af <= 1.0f) ? static_cast<uint8_t>(std::clamp(af * 255.0f, 0.0f, 255.0f))
                                     : static_cast<uint8_t>(std::clamp(af, 0.0f, 255.0f));
            out = ColorRGBA{
                static_cast<uint8_t>(std::clamp(r, 0, 255)),
                static_cast<uint8_t>(std::clamp(g, 0, 255)),
                static_cast<uint8_t>(std::clamp(b, 0, 255)),
                a
            };
            return true;
        }
    }
    return false;
}

std::string defaultOmarchyColorsPath() {
    if (const char* xdg = std::getenv("XDG_STATE_HOME"); xdg && xdg[0]) {
        return std::string(xdg) + "/omarchy/current/theme/colors.toml";
    }
    if (const char* home = std::getenv("HOME"); home && home[0]) {
        return std::string(home) + "/.local/state/omarchy/current/theme/colors.toml";
    }
    return {};
}

} // namespace

bool OmarchyTheme::parseColorsToml(std::string_view toml_text, OmarchyTheme& io_theme) {
    bool parsed_any = false;
    size_t pos = 0;
    while (pos < toml_text.size()) {
        size_t nl = toml_text.find('\n', pos);
        std::string_view line = (nl == std::string_view::npos)
                                    ? toml_text.substr(pos)
                                    : toml_text.substr(pos, nl - pos);
        pos = (nl == std::string_view::npos) ? toml_text.size() : (nl + 1);

        // Strip trailing comments outside quotes
        bool in_q = false;
        size_t comment_pos = std::string_view::npos;
        for (size_t i = 0; i < line.size(); ++i) {
            if (line[i] == '"') in_q = !in_q;
            else if (line[i] == '#' && !in_q) {
                comment_pos = i;
                break;
            }
        }
        if (comment_pos != std::string_view::npos) {
            line = line.substr(0, comment_pos);
        }

        size_t eq = line.find('=');
        if (eq == std::string_view::npos) continue;
        std::string key = trimToml(line.substr(0, eq));
        std::string val = trimToml(line.substr(eq + 1));

        ColorRGBA col;
        if (!parseColorLiteral(val, col)) continue;
        parsed_any = true;

        if (key == "background") {
            io_theme.bg_deep = col.withAlpha(255);
        } else if (key == "foreground") {
            io_theme.fg_primary = col.withAlpha(255);
        } else if (key == "accent") {
            io_theme.accent = col.withAlpha(255);
        } else if (key == "cursor" || key == "color5") {
            io_theme.warm = col.withAlpha(255);
        } else if (key == "color0") {
            io_theme.bg_panel = col.withAlpha(235);
            io_theme.bg_panel_elev = ColorRGBA::lerp(col, ColorRGBA{60, 78, 110, 255}, 0.22f).withAlpha(242);
        } else if (key == "color8") {
            io_theme.border_subtle = col.withAlpha(200);
        } else if (key == "color7") {
            io_theme.fg_muted = ColorRGBA::lerp(col, ColorRGBA{120, 136, 160, 255}, 0.45f).withAlpha(255);
        } else if (key == "color1") {
            io_theme.danger = col.withAlpha(255);
        } else if (key == "color2") {
            io_theme.ok = col.withAlpha(255);
        } else if (key == "color3") {
            io_theme.warn = col.withAlpha(255);
        } else if (key == "color6") {
            io_theme.cyan = col.withAlpha(255);
        }
    }

    // Ensure dark highway readability even if user activates a light desktop theme
    int bg_luma = (static_cast<int>(io_theme.bg_deep.r) * 299 +
                   static_cast<int>(io_theme.bg_deep.g) * 587 +
                   static_cast<int>(io_theme.bg_deep.b) * 114) / 1000;
    if (bg_luma > 120) {
        io_theme.bg_deep = ColorRGBA::lerp(io_theme.bg_deep, ColorRGBA{9, 13, 22, 255}, 0.85f);
        io_theme.bg_panel = ColorRGBA{15, 23, 42, 235};
        io_theme.bg_panel_elev = ColorRGBA{24, 35, 58, 242};
        io_theme.fg_primary = ColorRGBA{248, 250, 252, 255};
        io_theme.fg_muted = ColorRGBA{154, 168, 188, 255};
    }

    return parsed_any;
}

OmarchyTheme OmarchyTheme::loadDefaultOrUser(const std::string& override_toml_path) {
    OmarchyTheme theme;
    std::string path = !override_toml_path.empty() ? override_toml_path : defaultOmarchyColorsPath();
    if (path.empty()) return theme;

    struct stat st {};
    if (stat(path.c_str(), &st) == 0) {
        theme.loaded_mtime = static_cast<int64_t>(st.st_mtime);
        std::ifstream f(path);
        if (f.good()) {
            std::ostringstream ss;
            ss << f.rdbuf();
            parseColorsToml(ss.str(), theme);
        }
    }
    return theme;
}

} // namespace nova_riff
