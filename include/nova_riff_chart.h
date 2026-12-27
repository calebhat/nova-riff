#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace nova_riff {

// ============================================================================
// Lightweight RFC-8259 JSON DOM (zero external dependencies, deterministic)
// ============================================================================
struct JsonValue {
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type = Type::Null;
    bool bool_val = false;
    double num_val = 0.0;
    bool is_int_hint = false;
    int64_t int_val = 0;
    std::string str_val;
    std::vector<JsonValue> arr_val;
    std::vector<std::pair<std::string, JsonValue>> obj_val;

    static JsonValue makeNull() { return JsonValue{}; }
    static JsonValue makeBool(bool b) {
        JsonValue v;
        v.type = Type::Bool;
        v.bool_val = b;
        return v;
    }
    static JsonValue makeInt(int64_t n) {
        JsonValue v;
        v.type = Type::Number;
        v.num_val = static_cast<double>(n);
        v.int_val = n;
        v.is_int_hint = true;
        return v;
    }
    static JsonValue makeNumber(double d) {
        JsonValue v;
        v.type = Type::Number;
        v.num_val = std::isfinite(d) ? d : 0.0;
        return v;
    }
    static JsonValue makeString(std::string s) {
        JsonValue v;
        v.type = Type::String;
        v.str_val = std::move(s);
        return v;
    }
    static JsonValue makeArray() {
        JsonValue v;
        v.type = Type::Array;
        return v;
    }
    static JsonValue makeObject() {
        JsonValue v;
        v.type = Type::Object;
        return v;
    }

    bool isNull() const { return type == Type::Null; }
    bool isBool() const { return type == Type::Bool; }
    bool isNumber() const { return type == Type::Number; }
    bool isString() const { return type == Type::String; }
    bool isArray() const { return type == Type::Array; }
    bool isObject() const { return type == Type::Object; }

    double asDouble(double fallback = 0.0) const {
        if (type == Type::Number) return num_val;
        if (type == Type::String) {
            char* endp = nullptr;
            double v = std::strtod(str_val.c_str(), &endp);
            if (endp && endp != str_val.c_str()) return v;
        }
        return fallback;
    }

    int asInt(int fallback = 0) const {
        if (type == Type::Number) {
            if (is_int_hint) return static_cast<int>(int_val);
            return static_cast<int>(std::llround(num_val));
        }
        if (type == Type::String) {
            char* endp = nullptr;
            long v = std::strtol(str_val.c_str(), &endp, 10);
            if (endp && endp != str_val.c_str()) return static_cast<int>(v);
        }
        return fallback;
    }

    bool asBool(bool fallback = false) const {
        if (type == Type::Bool) return bool_val;
        if (type == Type::Number) return num_val != 0.0;
        return fallback;
    }

    std::string asString(std::string fallback = {}) const {
        if (type == Type::String) return str_val;
        return fallback;
    }

    const JsonValue* find(std::string_view key) const {
        if (type != Type::Object) return nullptr;
        for (const auto& kv : obj_val) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }

    JsonValue* findMut(std::string_view key) {
        if (type != Type::Object) return nullptr;
        for (auto& kv : obj_val) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }

    void set(std::string key, JsonValue val) {
        if (type != Type::Object) type = Type::Object;
        for (auto& kv : obj_val) {
            if (kv.first == key) {
                kv.second = std::move(val);
                return;
            }
        }
        obj_val.emplace_back(std::move(key), std::move(val));
    }

    void push(JsonValue val) {
        if (type != Type::Array) type = Type::Array;
        arr_val.push_back(std::move(val));
    }

    static void appendEscaped(std::string& out, std::string_view s) {
        out.push_back('"');
        for (unsigned char c : s) {
            switch (c) {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\b': out += "\\b"; break;
                case '\f': out += "\\f"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if (c < 0x20) {
                        char buf[8];
                        std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                        out += buf;
                    } else {
                        out.push_back(static_cast<char>(c));
                    }
                    break;
            }
        }
        out.push_back('"');
    }

    void dumpTo(std::string& out, bool pretty = false, int indent = 0) const {
        auto pad = [&](int lvl) {
            if (pretty) out.append(static_cast<size_t>(lvl * 2), ' ');
        };
        switch (type) {
            case Type::Null:
                out += "null";
                break;
            case Type::Bool:
                out += (bool_val ? "true" : "false");
                break;
            case Type::Number: {
                if (is_int_hint) {
                    out += std::to_string(int_val);
                } else if (!std::isfinite(num_val)) {
                    out += "0.0";
                } else {
                    char buf[64];
                    double rounded = std::round(num_val);
                    if (std::fabs(num_val - rounded) < 1e-9 && std::fabs(rounded) < 1e15) {
                        std::snprintf(buf, sizeof(buf), "%.1f", rounded);
                    } else {
                        std::snprintf(buf, sizeof(buf), "%.6g", num_val);
                    }
                    out += buf;
                }
                break;
            }
            case Type::String:
                appendEscaped(out, str_val);
                break;
            case Type::Array: {
                if (arr_val.empty()) {
                    out += "[]";
                    break;
                }
                out.push_back('[');
                bool compact_scalars = true;
                for (const auto& item : arr_val) {
                    if (item.isObject() || item.isArray()) {
                        compact_scalars = false;
                        break;
                    }
                }
                if (pretty && !compact_scalars) out.push_back('\n');
                for (size_t i = 0; i < arr_val.size(); ++i) {
                    if (pretty && !compact_scalars) pad(indent + 1);
                    arr_val[i].dumpTo(out, pretty && !compact_scalars, indent + 1);
                    if (i + 1 < arr_val.size()) {
                        out.push_back(',');
                        if (pretty && compact_scalars) out.push_back(' ');
                    }
                    if (pretty && !compact_scalars) out.push_back('\n');
                }
                if (pretty && !compact_scalars) pad(indent);
                out.push_back(']');
                break;
            }
            case Type::Object: {
                if (obj_val.empty()) {
                    out += "{}";
                    break;
                }
                out.push_back('{');
                if (pretty) out.push_back('\n');
                for (size_t i = 0; i < obj_val.size(); ++i) {
                    if (pretty) pad(indent + 1);
                    appendEscaped(out, obj_val[i].first);
                    out += (pretty ? ": " : ":");
                    obj_val[i].second.dumpTo(out, pretty, indent + 1);
                    if (i + 1 < obj_val.size()) out.push_back(',');
                    if (pretty) out.push_back('\n');
                }
                if (pretty) pad(indent);
                out.push_back('}');
                break;
            }
        }
    }

    std::string dump(bool pretty = false) const {
        std::string out;
        out.reserve(512);
        dumpTo(out, pretty, 0);
        return out;
    }

    struct Parser {
        std::string_view src;
        size_t pos = 0;
        std::string* err = nullptr;

        void skipWs() {
            while (pos < src.size()) {
                unsigned char c = static_cast<unsigned char>(src[pos]);
                if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                    ++pos;
                } else {
                    break;
                }
            }
        }

        bool fail(const char* msg) {
            if (err && err->empty()) {
                *err = std::string(msg) + " at offset " + std::to_string(pos);
            }
            return false;
        }

        bool parseHex4(uint32_t& out_cp) {
            if (pos + 4 > src.size()) return fail("truncated unicode escape");
            uint32_t v = 0;
            for (int i = 0; i < 4; ++i) {
                char c = src[pos++];
                v <<= 4;
                if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
                else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
                else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
                else return fail("invalid hex digit in unicode escape");
            }
            out_cp = v;
            return true;
        }

        static void appendUtf8(std::string& s, uint32_t cp) {
            if (cp <= 0x7Fu) {
                s.push_back(static_cast<char>(cp));
            } else if (cp <= 0x7FFu) {
                s.push_back(static_cast<char>(0xC0u | (cp >> 6)));
                s.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
            } else if (cp <= 0xFFFFu) {
                s.push_back(static_cast<char>(0xE0u | (cp >> 12)));
                s.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
                s.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
            } else {
                s.push_back(static_cast<char>(0xF0u | (cp >> 18)));
                s.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
                s.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
                s.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
            }
        }

        bool parseString(std::string& out_s) {
            if (pos >= src.size() || src[pos] != '"') return fail("expected '\"'");
            ++pos;
            out_s.clear();
            while (pos < src.size()) {
                char c = src[pos++];
                if (c == '"') return true;
                if (c == '\\') {
                    if (pos >= src.size()) return fail("truncated escape");
                    char e = src[pos++];
                    switch (e) {
                        case '"': out_s.push_back('"'); break;
                        case '\\': out_s.push_back('\\'); break;
                        case '/': out_s.push_back('/'); break;
                        case 'b': out_s.push_back('\b'); break;
                        case 'f': out_s.push_back('\f'); break;
                        case 'n': out_s.push_back('\n'); break;
                        case 'r': out_s.push_back('\r'); break;
                        case 't': out_s.push_back('\t'); break;
                        case 'u': {
                            uint32_t cp = 0;
                            if (!parseHex4(cp)) return false;
                            if (cp >= 0xD800u && cp <= 0xDBFFu && pos + 2 <= src.size() &&
                                src[pos] == '\\' && src[pos + 1] == 'u') {
                                pos += 2;
                                uint32_t low = 0;
                                if (!parseHex4(low)) return false;
                                if (low >= 0xDC00u && low <= 0xDFFFu) {
                                    cp = 0x10000u + (((cp - 0xD800u) << 10) | (low - 0xDC00u));
                                }
                            }
                            appendUtf8(out_s, cp);
                            break;
                        }
                        default:
                            out_s.push_back(e);
                            break;
                    }
                } else {
                    out_s.push_back(c);
                }
            }
            return fail("unterminated string");
        }

        bool parseValue(JsonValue& out, int depth = 0) {
            if (depth > 128) return fail("json nesting limit exceeded");
            skipWs();
            if (pos >= src.size()) return fail("unexpected end of json");
            char c = src[pos];
            if (c == 'n') {
                if (src.substr(pos, 4) != "null") return fail("invalid literal");
                pos += 4;
                out = makeNull();
                return true;
            }
            if (c == 't') {
                if (src.substr(pos, 4) != "true") return fail("invalid literal");
                pos += 4;
                out = makeBool(true);
                return true;
            }
            if (c == 'f') {
                if (src.substr(pos, 5) != "false") return fail("invalid literal");
                pos += 5;
                out = makeBool(false);
                return true;
            }
            if (c == '"') {
                std::string s;
                if (!parseString(s)) return false;
                out = makeString(std::move(s));
                return true;
            }
            if (c == '[') {
                ++pos;
                out = makeArray();
                skipWs();
                if (pos < src.size() && src[pos] == ']') {
                    ++pos;
                    return true;
                }
                while (pos < src.size()) {
                    JsonValue elem;
                    if (!parseValue(elem, depth + 1)) return false;
                    out.arr_val.push_back(std::move(elem));
                    skipWs();
                    if (pos < src.size() && src[pos] == ',') {
                        ++pos;
                        continue;
                    }
                    if (pos < src.size() && src[pos] == ']') {
                        ++pos;
                        return true;
                    }
                    return fail("expected ',' or ']'");
                }
                return fail("unterminated array");
            }
            if (c == '{') {
                ++pos;
                out = makeObject();
                skipWs();
                if (pos < src.size() && src[pos] == '}') {
                    ++pos;
                    return true;
                }
                while (pos < src.size()) {
                    skipWs();
                    std::string key;
                    if (!parseString(key)) return false;
                    skipWs();
                    if (pos >= src.size() || src[pos] != ':') return fail("expected ':'");
                    ++pos;
                    JsonValue val;
                    if (!parseValue(val, depth + 1)) return false;
                    out.set(std::move(key), std::move(val));
                    skipWs();
                    if (pos < src.size() && src[pos] == ',') {
                        ++pos;
                        continue;
                    }
                    if (pos < src.size() && src[pos] == '}') {
                        ++pos;
                        return true;
                    }
                    return fail("expected ',' or '}'");
                }
                return fail("unterminated object");
            }
            if (c == '-' || (c >= '0' && c <= '9')) {
                size_t start = pos;
                if (src[pos] == '-') ++pos;
                bool has_dot_or_exp = false;
                while (pos < src.size() && std::isdigit(static_cast<unsigned char>(src[pos]))) ++pos;
                if (pos < src.size() && src[pos] == '.') {
                    has_dot_or_exp = true;
                    ++pos;
                    while (pos < src.size() && std::isdigit(static_cast<unsigned char>(src[pos]))) ++pos;
                }
                if (pos < src.size() && (src[pos] == 'e' || src[pos] == 'E')) {
                    has_dot_or_exp = true;
                    ++pos;
                    if (pos < src.size() && (src[pos] == '+' || src[pos] == '-')) ++pos;
                    while (pos < src.size() && std::isdigit(static_cast<unsigned char>(src[pos]))) ++pos;
                }
                std::string token(src.substr(start, pos - start));
                char* endp = nullptr;
                if (!has_dot_or_exp && token.size() < 19) {
                    long long iv = std::strtoll(token.c_str(), &endp, 10);
                    if (endp && *endp == '\0') {
                        out = makeInt(static_cast<int64_t>(iv));
                        return true;
                    }
                }
                double dv = std::strtod(token.c_str(), &endp);
                if (!endp || *endp != '\0') return fail("invalid number");
                out = makeNumber(dv);
                return true;
            }
            return fail("unexpected character");
        }
    };

    static bool parse(std::string_view text, JsonValue& out, std::string* err = nullptr) {
        if (err) err->clear();
        Parser p{text, 0, err};
        if (!p.parseValue(out, 0)) return false;
        p.skipWs();
        if (p.pos != text.size()) {
            // Allow trailing NUL padding if reading from fixed char buffers
            while (p.pos < text.size() && text[p.pos] == '\0') ++p.pos;
            p.skipWs();
            if (p.pos != text.size()) return p.fail("trailing characters after JSON root");
        }
        return true;
    }
};

// ============================================================================
// FROZEN CONTRACT 3: nova.riff.chart.v1 Data Model
// ============================================================================
struct RiffSection {
    std::string name;
    double start_beat = 0.0;
    double end_beat = 16.0;
};

struct BarMasteryEntry {
    int bar_number = 1; // 1-based bar number matching Bitwig display ("9" -> Bar 9)
    double score_pct = 0.0;
    bool locked = false;
};

struct HandBox {
    double start_beat = 0.0;
    double end_beat = 8.0;
    int fret = 1;
    int span = 4;
};

struct RiffEvent {
    int id = 0;
    double beat = 0.0;
    double dur = 0.5;
    bool is_chord = false;
    std::string chord_name;
    std::vector<int> frets;   // size == strings (6 or 4); -1 = muted/unplayed, 0 = open, >=1 = fret
    std::vector<int> fingers; // size == strings; 0 = open/none, 1..4 = index..pinky
    std::vector<int> pitches; // sounding/written MIDI notes
    std::string tech = "normal"; // normal|palm_mute|hammer_on|pull_off|slide|bend|vibrato|harmonic
    int bend_cents = 0;
    int slide_to_fret = -1;

    // Runtime hit-tracking metadata (not serialized into chart_json)
    mutable bool judged = false;
    mutable int last_grade = -1; // -1=unjudged, 0=MISS, 1=OK, 2=GREAT, 3=PERFECT
    mutable int last_timing = 0; // 0=IN_POCKET, 1=EARLY, 2=LATE
    mutable int last_offset_ms = 0;

    int primaryString() const {
        for (int s = 0; s < static_cast<int>(frets.size()); ++s) {
            if (frets[s] >= 0) return s;
        }
        return 0;
    }

    int primaryFret() const {
        for (int f : frets) {
            if (f >= 0) return f;
        }
        return 0;
    }
};

struct RiffChart {
    std::string schema = "nova.riff.chart.v1";
    std::string title = "Untitled Riff";
    std::string instrument = "guitar"; // "guitar" | "bass"
    int strings = 6;                   // 6 | 4
    std::vector<int> tuning = {40, 45, 50, 55, 59, 64};
    double bpm = 128.0;
    int beats_per_bar = 4;
    std::string key = "F";
    int difficulty = 5; // 1..5
    int speed_pct = 100;
    double start_beat = 0.0;
    double end_beat = 16.0;
    std::vector<RiffSection> sections;
    std::map<int, BarMasteryEntry> bar_mastery;
    std::vector<HandBox> hand_boxes;
    std::vector<RiffEvent> events;

    // Cached full-difficulty events so live 1..5 switching is non-destructive
    std::vector<RiffEvent> full_difficulty_events;

    int beatToBarNumber(double beat) const {
        int bpb = std::max(1, beats_per_bar);
        return static_cast<int>(std::floor(std::max(0.0, beat) / static_cast<double>(bpb))) + 1;
    }

    std::string sectionNameAtBeat(double beat) const {
        for (const auto& sec : sections) {
            if (beat >= sec.start_beat - 1e-6 && beat < sec.end_beat - 1e-6) {
                return sec.name;
            }
        }
        if (!sections.empty() && beat >= sections.back().start_beat) {
            return sections.back().name;
        }
        return "Main Riff";
    }

    HandBox activeHandBoxAtBeat(double beat) const {
        for (const auto& hb : hand_boxes) {
            if (beat >= hb.start_beat - 0.25 && beat <= hb.end_beat + 0.25) {
                return hb;
            }
        }
        if (!hand_boxes.empty()) return hand_boxes.front();
        return HandBox{start_beat, end_beat, 1, 4};
    }

    void normalizeInstrumentDefaults() {
        if (instrument == "bass" || strings == 4) {
            instrument = "bass";
            strings = 4;
            if (tuning.size() != 4) {
                tuning = {40, 45, 50, 55};
            }
        } else {
            instrument = "guitar";
            strings = 6;
            if (tuning.size() != 6) {
                tuning = {40, 45, 50, 55, 59, 64};
            }
        }
        difficulty = std::clamp(difficulty, 1, 5);
        speed_pct = std::clamp(speed_pct, 25, 150);
        beats_per_bar = std::clamp(beats_per_bar, 1, 16);
        if (bpm < 20.0 || bpm > 400.0) bpm = 120.0;

        for (auto& ev : events) {
            if (static_cast<int>(ev.frets.size()) < strings) {
                ev.frets.resize(static_cast<size_t>(strings), -1);
            } else if (static_cast<int>(ev.frets.size()) > strings) {
                ev.frets.resize(static_cast<size_t>(strings));
            }
            if (static_cast<int>(ev.fingers.size()) < strings) {
                ev.fingers.resize(static_cast<size_t>(strings), 0);
            } else if (static_cast<int>(ev.fingers.size()) > strings) {
                ev.fingers.resize(static_cast<size_t>(strings));
            }
            if (ev.pitches.empty()) {
                for (int s = 0; s < strings; ++s) {
                    if (ev.frets[s] >= 0) {
                        ev.pitches.push_back(tuning[s] + ev.frets[s]);
                    }
                }
            }
        }
        std::sort(events.begin(), events.end(), [](const RiffEvent& a, const RiffEvent& b) {
            if (std::fabs(a.beat - b.beat) > 1e-6) return a.beat < b.beat;
            return a.id < b.id;
        });
        for (size_t i = 0; i < events.size(); ++i) {
            events[i].id = static_cast<int>(i);
        }
        if (end_beat <= start_beat) {
            if (!events.empty()) {
                double max_b = events.back().beat + std::max(1.0, events.back().dur);
                double bar_len = static_cast<double>(beats_per_bar);
                end_beat = std::ceil(max_b / bar_len) * bar_len;
                if (end_beat <= start_beat) end_beat = start_beat + bar_len * 4.0;
            } else {
                end_beat = start_beat + static_cast<double>(beats_per_bar * 4);
            }
        }
        if (hand_boxes.empty() && !events.empty()) {
            rebuildHandBoxes();
        }
        if (full_difficulty_events.empty() && difficulty == 5) {
            full_difficulty_events = events;
        }
    }

    void rebuildHandBoxes() {
        hand_boxes.clear();
        if (events.empty()) {
            hand_boxes.push_back(HandBox{start_beat, end_beat, 1, 4});
            return;
        }
        int cur_anchor = 1;
        double box_start = events.front().beat;
        double last_end = events.front().beat + events.front().dur;
        bool initialized = false;

        for (const auto& ev : events) {
            int min_f = 99;
            int max_f = 0;
            for (int f : ev.frets) {
                if (f > 0) {
                    min_f = std::min(min_f, f);
                    max_f = std::max(max_f, f);
                }
            }
            if (min_f == 99) {
                last_end = std::max(last_end, ev.beat + ev.dur);
                continue;
            }
            if (!initialized) {
                cur_anchor = std::max(1, min_f);
                box_start = ev.beat;
                last_end = ev.beat + ev.dur;
                initialized = true;
                continue;
            }
            if (min_f < cur_anchor || max_f > cur_anchor + 3) {
                hand_boxes.push_back(HandBox{box_start, std::max(box_start + 0.5, ev.beat), cur_anchor, 4});
                cur_anchor = std::max(1, min_f);
                box_start = ev.beat;
            }
            last_end = std::max(last_end, ev.beat + ev.dur);
        }
        hand_boxes.push_back(HandBox{box_start, std::max(box_start + 1.0, last_end), cur_anchor, 4});
    }

    JsonValue toJsonValue() const {
        JsonValue root = JsonValue::makeObject();
        root.set("schema", JsonValue::makeString("nova.riff.chart.v1"));
        root.set("title", JsonValue::makeString(title));
        root.set("instrument", JsonValue::makeString(instrument));
        root.set("strings", JsonValue::makeInt(strings));

        JsonValue tun = JsonValue::makeArray();
        for (int t : tuning) tun.push(JsonValue::makeInt(t));
        root.set("tuning", std::move(tun));

        root.set("bpm", JsonValue::makeNumber(bpm));
        root.set("beats_per_bar", JsonValue::makeInt(beats_per_bar));
        root.set("key", JsonValue::makeString(key));
        root.set("difficulty", JsonValue::makeInt(difficulty));
        root.set("speed_pct", JsonValue::makeInt(speed_pct));
        root.set("start_beat", JsonValue::makeNumber(start_beat));
        root.set("end_beat", JsonValue::makeNumber(end_beat));

        JsonValue secs = JsonValue::makeArray();
        for (const auto& s : sections) {
            JsonValue sv = JsonValue::makeObject();
            sv.set("name", JsonValue::makeString(s.name));
            sv.set("start_beat", JsonValue::makeNumber(s.start_beat));
            sv.set("end_beat", JsonValue::makeNumber(s.end_beat));
            secs.push(std::move(sv));
        }
        root.set("sections", std::move(secs));

        JsonValue bm = JsonValue::makeObject();
        for (const auto& kv : bar_mastery) {
            JsonValue entry = JsonValue::makeObject();
            entry.set("score_pct", JsonValue::makeNumber(kv.second.score_pct));
            entry.set("locked", JsonValue::makeBool(kv.second.locked));
            bm.set(std::to_string(kv.first), std::move(entry));
        }
        root.set("bar_mastery", std::move(bm));

        JsonValue hbs = JsonValue::makeArray();
        for (const auto& hb : hand_boxes) {
            JsonValue hv = JsonValue::makeObject();
            hv.set("start_beat", JsonValue::makeNumber(hb.start_beat));
            hv.set("end_beat", JsonValue::makeNumber(hb.end_beat));
            hv.set("fret", JsonValue::makeInt(hb.fret));
            hv.set("span", JsonValue::makeInt(hb.span));
            hbs.push(std::move(hv));
        }
        root.set("hand_boxes", std::move(hbs));

        JsonValue evs = JsonValue::makeArray();
        for (const auto& ev : events) {
            JsonValue obj = JsonValue::makeObject();
            obj.set("id", JsonValue::makeInt(ev.id));
            obj.set("beat", JsonValue::makeNumber(ev.beat));
            obj.set("dur", JsonValue::makeNumber(ev.dur));
            obj.set("is_chord", JsonValue::makeBool(ev.is_chord));
            obj.set("chord_name", JsonValue::makeString(ev.chord_name));

            JsonValue fr = JsonValue::makeArray();
            for (int f : ev.frets) fr.push(JsonValue::makeInt(f));
            obj.set("frets", std::move(fr));

            JsonValue fg = JsonValue::makeArray();
            for (int f : ev.fingers) fg.push(JsonValue::makeInt(f));
            obj.set("fingers", std::move(fg));

            JsonValue pi = JsonValue::makeArray();
            for (int p : ev.pitches) pi.push(JsonValue::makeInt(p));
            obj.set("pitches", std::move(pi));

            obj.set("tech", JsonValue::makeString(ev.tech.empty() ? "normal" : ev.tech));
            obj.set("bend_cents", JsonValue::makeInt(ev.bend_cents));
            obj.set("slide_to_fret", JsonValue::makeInt(ev.slide_to_fret));
            evs.push(std::move(obj));
        }
        root.set("events", std::move(evs));
        return root;
    }

    std::string toJsonString(bool pretty = false) const {
        return toJsonValue().dump(pretty);
    }

    static bool fromJsonValue(const JsonValue& root, RiffChart& out, std::string* err = nullptr) {
        if (!root.isObject()) {
            if (err) *err = "chart JSON root must be an object";
            return false;
        }
        // Unwrap {"chart": {...}} envelope if received directly from get_riff_chart
        const JsonValue* chart_node = &root;
        if (const JsonValue* wrapped = root.find("chart"); wrapped && wrapped->isObject()) {
            chart_node = wrapped;
        }

        RiffChart c;
        if (const auto* v = chart_node->find("schema")) c.schema = v->asString("nova.riff.chart.v1");
        if (const auto* v = chart_node->find("title")) c.title = v->asString("Untitled Riff");
        if (const auto* v = chart_node->find("instrument")) c.instrument = v->asString("guitar");
        if (const auto* v = chart_node->find("strings")) c.strings = v->asInt(c.instrument == "bass" ? 4 : 6);
        if (const auto* v = chart_node->find("tuning"); v && v->isArray() && !v->arr_val.empty()) {
            c.tuning.clear();
            for (const auto& item : v->arr_val) c.tuning.push_back(item.asInt(40));
        }
        if (const auto* v = chart_node->find("bpm")) c.bpm = v->asDouble(128.0);
        if (const auto* v = chart_node->find("beats_per_bar")) c.beats_per_bar = v->asInt(4);
        if (const auto* v = chart_node->find("key")) c.key = v->asString("C");
        if (const auto* v = chart_node->find("difficulty")) c.difficulty = v->asInt(5);
        if (const auto* v = chart_node->find("speed_pct")) c.speed_pct = v->asInt(100);
        if (const auto* v = chart_node->find("start_beat")) c.start_beat = v->asDouble(0.0);
        if (const auto* v = chart_node->find("end_beat")) c.end_beat = v->asDouble(0.0);

        if (const auto* v = chart_node->find("sections"); v && v->isArray()) {
            for (const auto& sv : v->arr_val) {
                if (!sv.isObject()) continue;
                RiffSection s;
                if (const auto* n = sv.find("name")) s.name = n->asString("Section");
                if (const auto* sb = sv.find("start_beat")) s.start_beat = sb->asDouble(0.0);
                if (const auto* eb = sv.find("end_beat")) s.end_beat = eb->asDouble(s.start_beat + 16.0);
                c.sections.push_back(std::move(s));
            }
        }

        if (const auto* v = chart_node->find("bar_mastery"); v && v->isObject()) {
            for (const auto& kv : v->obj_val) {
                int bar_num = std::atoi(kv.first.c_str());
                if (bar_num <= 0) continue;
                BarMasteryEntry e;
                e.bar_number = bar_num;
                if (kv.second.isObject()) {
                    if (const auto* sp = kv.second.find("score_pct")) e.score_pct = sp->asDouble(0.0);
                    else if (const auto* sb = kv.second.find("score_bp")) e.score_pct = sb->asDouble(0.0) / 100.0;
                    if (const auto* lk = kv.second.find("locked")) e.locked = lk->asBool(e.score_pct >= 95.0);
                } else if (kv.second.isNumber()) {
                    e.score_pct = kv.second.asDouble(0.0);
                    e.locked = e.score_pct >= 95.0;
                }
                c.bar_mastery[bar_num] = e;
            }
        }

        if (const auto* v = chart_node->find("hand_boxes"); v && v->isArray()) {
            for (const auto& hv : v->arr_val) {
                if (!hv.isObject()) continue;
                HandBox hb;
                if (const auto* sb = hv.find("start_beat")) hb.start_beat = sb->asDouble(0.0);
                if (const auto* eb = hv.find("end_beat")) hb.end_beat = eb->asDouble(hb.start_beat + 8.0);
                if (const auto* fr = hv.find("fret")) hb.fret = std::max(1, fr->asInt(1));
                if (const auto* sp = hv.find("span")) hb.span = std::max(3, sp->asInt(4));
                c.hand_boxes.push_back(hb);
            }
        }

        if (const auto* v = chart_node->find("events"); v && v->isArray()) {
            for (const auto& ev_node : v->arr_val) {
                if (!ev_node.isObject()) continue;
                RiffEvent ev;
                if (const auto* id = ev_node.find("id")) ev.id = id->asInt(0);
                if (const auto* bt = ev_node.find("beat")) ev.beat = bt->asDouble(0.0);
                if (const auto* dr = ev_node.find("dur")) ev.dur = std::max(0.0625, dr->asDouble(0.5));
                if (const auto* ic = ev_node.find("is_chord")) ev.is_chord = ic->asBool(false);
                if (const auto* cn = ev_node.find("chord_name")) ev.chord_name = cn->asString("");
                if (const auto* fr = ev_node.find("frets"); fr && fr->isArray()) {
                    for (const auto& f : fr->arr_val) ev.frets.push_back(f.asInt(-1));
                }
                if (const auto* fg = ev_node.find("fingers"); fg && fg->isArray()) {
                    for (const auto& f : fg->arr_val) ev.fingers.push_back(f.asInt(0));
                }
                if (const auto* pi = ev_node.find("pitches"); pi && pi->isArray()) {
                    for (const auto& p : pi->arr_val) ev.pitches.push_back(p.asInt(60));
                }
                if (const auto* tc = ev_node.find("tech")) ev.tech = tc->asString("normal");
                if (const auto* bc = ev_node.find("bend_cents")) ev.bend_cents = bc->asInt(0);
                if (const auto* sf = ev_node.find("slide_to_fret")) ev.slide_to_fret = sf->asInt(-1);
                c.events.push_back(std::move(ev));
            }
        }

        c.normalizeInstrumentDefaults();
        c.full_difficulty_events = c.events;
        out = std::move(c);
        return true;
    }

    static bool parseFromJson(std::string_view text, RiffChart& out, std::string* err = nullptr) {
        JsonValue root;
        if (!JsonValue::parse(text, root, err)) return false;
        return fromJsonValue(root, out, err);
    }

    static bool loadFromFile(const std::string& path, RiffChart& out, std::string* err = nullptr) {
        std::ifstream f(path, std::ios::binary);
        if (!f.good()) {
            if (err) *err = "failed to open chart file: " + path;
            return false;
        }
        std::ostringstream ss;
        ss << f.rdbuf();
        return parseFromJson(ss.str(), out, err);
    }
};

// ============================================================================
// FROZEN CONTRACT 4: Blood Brain C-ABI Bridge + Complete C++20 Fallback
// ============================================================================
#ifdef HAVE_NOVA_RIFF_BRAIN_STATIC
extern "C" {
uint64_t nova_riff_compile_chart(const uint8_t* req_ptr, size_t req_len, uint8_t* out_ptr, size_t out_len);
uint64_t nova_riff_score_pass(const uint8_t* req_ptr, size_t req_len, uint8_t* out_ptr, size_t out_len);
uint64_t nova_riff_select_comp(const uint8_t* req_ptr, size_t req_len, uint8_t* out_ptr, size_t out_len);
int32_t nova_riff_grade_hit_raw(int32_t expected_midi, int32_t detected_midi, int32_t cents_err,
                                int32_t onset_err_ms, int32_t is_chord, int32_t chord_score_x1000);
int32_t blood_thread_enter(void);
void blood_thread_leave(void);
}
#endif

class BrainBridge {
public:
    using CompileFn = uint64_t (*)(const uint8_t*, size_t, uint8_t*, size_t);
    using ScorePassFn = uint64_t (*)(const uint8_t*, size_t, uint8_t*, size_t);
    using SelectCompFn = uint64_t (*)(const uint8_t*, size_t, uint8_t*, size_t);
    using GradeHitRawFn = int32_t (*)(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t);
    using ThreadEnterFn = int32_t (*)(void);
    using ThreadLeaveFn = void (*)(void);

    static BrainBridge& instance() {
        static BrainBridge b;
        return b;
    }

    bool usingNativeBlood() const {
        if (isBloodDisabled()) return false;
        return compile_fn_ != nullptr && grade_hit_fn_ != nullptr;
    }

    // Low 2 bits = grade (3=PERFECT, 2=GREAT, 1=OK, 0=MISS), bits 2..3 = timing (0=IN_POCKET, 1=EARLY, 2=LATE)
    int32_t gradeHitRaw(int32_t expected_midi, int32_t detected_midi, int32_t cents_err,
                        int32_t onset_err_ms, int32_t is_chord, int32_t chord_score_x1000) {
        if (!isBloodDisabled() && grade_hit_fn_) {
            ensureThreadEntered();
            return grade_hit_fn_(expected_midi, detected_midi, cents_err, onset_err_ms, is_chord, chord_score_x1000);
        }
        return fallbackGradeHitRaw(expected_midi, detected_midi, cents_err, onset_err_ms, is_chord, chord_score_x1000);
    }

    static int32_t fallbackGradeHitRaw(int32_t expected_midi, int32_t detected_midi, int32_t cents_err,
                                       int32_t onset_err_ms, int32_t is_chord, int32_t chord_score_x1000) {
        int32_t abs_ms = std::abs(onset_err_ms);
        int32_t timing = 0;
        if (onset_err_ms < -14) timing = 1;      // EARLY
        else if (onset_err_ms > 14) timing = 2;  // LATE

        int32_t grade = 0;
        if (is_chord != 0) {
            if (chord_score_x1000 >= 840 && abs_ms <= 22) grade = 3;
            else if (chord_score_x1000 >= 700 && abs_ms <= 42) grade = 2;
            else if (chord_score_x1000 >= 550 && abs_ms <= 70) grade = 1;
            else grade = 0;
        } else {
            bool pitch_ok = (detected_midi == expected_midi);
            int32_t abs_c = std::abs(cents_err);
            if (!pitch_ok && std::abs(detected_midi - expected_midi) == 1 && abs_c > 60) {
                pitch_ok = false;
            }
            if (pitch_ok) {
                if (abs_c <= 22 && abs_ms <= 18) grade = 3;
                else if (abs_c <= 38 && abs_ms <= 38) grade = 2;
                else if (abs_c <= 55 && abs_ms <= 68) grade = 1;
            }
        }
        return (grade & 0x3) | ((timing & 0x3) << 2);
    }

    // Non-destructive 5-level Rocksmith Dynamic Difficulty compiler
    static void applyDynamicDifficulty(RiffChart& chart, int level) {
        level = std::clamp(level, 1, 5);
        if (chart.full_difficulty_events.empty()) {
            chart.full_difficulty_events = chart.events;
        }
        chart.difficulty = level;
        if (level == 5) {
            chart.events = chart.full_difficulty_events;
            chart.rebuildHandBoxes();
            return;
        }

        // Fallback / deterministic 5-tier Rocksmith Dynamic Difficulty reducer over full_difficulty_events:
        // 1 = downbeat bar roots only
        // 2 = half-bar / quarter roots & power-5th dyads
        // 3 = core groove eighth notes + 2-note power chords
        // 4 = triads + most melodic notes (filters 16th ornaments/bends)
        std::vector<RiffEvent> filtered;
        filtered.reserve(chart.full_difficulty_events.size());
        double bpb = static_cast<double>(std::max(1, chart.beats_per_bar));

        for (const auto& src : chart.full_difficulty_events) {
            double beat_in_bar = std::fmod(std::max(0.0, src.beat), bpb);
            double frac_beat = std::fmod(std::max(0.0, src.beat), 1.0);
            bool on_downbeat = (beat_in_bar < 0.08 || std::fabs(beat_in_bar - bpb) < 0.08);
            bool on_half_bar = on_downbeat || std::fabs(beat_in_bar - bpb * 0.5) < 0.08;
            bool on_quarter = (frac_beat < 0.08 || frac_beat > 0.92);
            bool on_eighth = on_quarter || std::fabs(frac_beat - 0.5) < 0.08;

            if (level == 1 && !on_downbeat) continue;
            if (level == 2 && !(on_half_bar || (on_quarter && src.is_chord))) continue;
            if (level == 3 && !on_eighth) continue;
            if (level == 4 && (!on_eighth && src.dur < 0.20)) continue;

            RiffEvent dst = src;
            int max_notes = (level == 1) ? 1 : (level == 2 ? 1 : (level == 3 ? 2 : 3));
            if (level == 2 && src.is_chord && on_downbeat) max_notes = 2;

            int kept = 0;
            std::vector<int> new_pitches;
            for (int s = 0; s < chart.strings; ++s) {
                if (dst.frets[s] >= 0) {
                    if (kept < max_notes) {
                        new_pitches.push_back(chart.tuning[s] + dst.frets[s]);
                        ++kept;
                    } else {
                        dst.frets[s] = -1;
                        dst.fingers[s] = 0;
                    }
                }
            }
            dst.pitches = std::move(new_pitches);
            dst.is_chord = (kept >= 2);
            if (!dst.is_chord && level <= 2) {
                if (dst.tech == "bend" || dst.tech == "harmonic") {
                    dst.tech = "normal";
                    dst.bend_cents = 0;
                }
            }
            filtered.push_back(std::move(dst));
        }
        for (size_t i = 0; i < filtered.size(); ++i) {
            filtered[i].id = static_cast<int>(i);
        }
        chart.events = std::move(filtered);
        chart.rebuildHandBoxes();
    }

    struct BarPassMetrics {
        int bar_number = 1;
        double accuracy_pct = 100.0;
        double pocket_pct = 92.0;
        double mean_offset_ms = 0.0;
        double snr_db = 24.0;
        bool clipped = false;
    };

    struct CompSelectionResult {
        std::vector<int> winners;
        std::vector<double> bar_scores_pct;
        bool all_bars_locked = false;
        double comp_score_pct = 0.0;
    };

    CompSelectionResult selectComp(const std::vector<std::vector<BarPassMetrics>>& passes_by_pass) {
        CompSelectionResult res;
        if (passes_by_pass.empty() || passes_by_pass[0].empty()) return res;

        const size_t num_passes = passes_by_pass.size();
        const size_t num_bars = passes_by_pass[0].size();

        // Try native Blood nova_riff_select_comp first if loaded
        if (!isBloodDisabled() && select_comp_fn_) {
            ensureThreadEntered();
            JsonValue req = JsonValue::makeObject();
            req.set("num_passes", JsonValue::makeInt(static_cast<int64_t>(num_passes)));
            req.set("num_bars", JsonValue::makeInt(static_cast<int64_t>(num_bars)));
            JsonValue p_arr = JsonValue::makeArray();
            for (const auto& pass : passes_by_pass) {
                JsonValue b_arr = JsonValue::makeArray();
                for (const auto& bm : pass) {
                    JsonValue obj = JsonValue::makeObject();
                    obj.set("pitch_chord", JsonValue::makeNumber(bm.accuracy_pct));
                    obj.set("accuracy_pct", JsonValue::makeNumber(bm.accuracy_pct));
                    obj.set("pocket", JsonValue::makeNumber(bm.pocket_pct));
                    obj.set("pocket_pct", JsonValue::makeNumber(bm.pocket_pct));
                    obj.set("snr", JsonValue::makeNumber(std::clamp(bm.snr_db * 3.33, 0.0, 100.0)));
                    obj.set("boundary_continuity", JsonValue::makeNumber(95.0));
                    obj.set("clipped", JsonValue::makeBool(bm.clipped));
                    b_arr.push(std::move(obj));
                }
                p_arr.push(std::move(b_arr));
            }
            req.set("passes", std::move(p_arr));
            std::string req_str = req.dump(false);
            std::vector<uint8_t> out_buf(65536, 0);
            uint64_t written = select_comp_fn_(
                reinterpret_cast<const uint8_t*>(req_str.data()), req_str.size(),
                out_buf.data(), out_buf.size());
            if (written > 0 && written < out_buf.size()) {
                JsonValue parsed;
                if (JsonValue::parse(std::string_view(reinterpret_cast<const char*>(out_buf.data()), written), parsed)) {
                    if (const auto* w = parsed.find("winners"); w && w->isArray() && w->arr_val.size() == num_bars) {
                        for (const auto& wi : w->arr_val) {
                            res.winners.push_back(std::clamp(wi.asInt(0), 0, static_cast<int>(num_passes - 1)));
                        }
                        if (const auto* bs = parsed.find("bar_scores_pct"); bs && bs->isArray()) {
                            for (const auto& s : bs->arr_val) res.bar_scores_pct.push_back(s.asDouble(0.0));
                        }
                        if (const auto* al = parsed.find("all_bars_locked")) res.all_bars_locked = al->asBool(false);
                        if (const auto* cs = parsed.find("comp_score_pct")) res.comp_score_pct = cs->asDouble(0.0);
                        if (res.bar_scores_pct.size() == num_bars) return res;
                    }
                }
            }
            res = CompSelectionResult{};
        }

        // Exact Contract 4 formula fallback: 0.45*pitch_chord + 0.35*pocket + 0.12*snr + 0.08*boundary_continuity
        res.winners.resize(num_bars, 0);
        res.bar_scores_pct.resize(num_bars, 0.0);
        int prev_winner = -1;
        double sum_scores = 0.0;
        bool all_locked = true;

        for (size_t b = 0; b < num_bars; ++b) {
            int best_p = 0;
            double best_val = -1e9;
            for (size_t p = 0; p < num_passes; ++p) {
                if (b >= passes_by_pass[p].size()) continue;
                const auto& m = passes_by_pass[p][b];
                double snr_norm = std::clamp(m.snr_db * 3.333, 0.0, 100.0);
                double cont = (prev_winner < 0 || prev_winner == static_cast<int>(p)) ? 100.0 : 88.0;
                double score = 0.45 * m.accuracy_pct + 0.35 * m.pocket_pct + 0.12 * snr_norm + 0.08 * cont;
                double effective = m.clipped ? (score - 500.0) : score;
                if (effective > best_val) {
                    best_val = effective;
                    best_p = static_cast<int>(p);
                }
            }
            res.winners[b] = best_p;
            const auto& win_m = passes_by_pass[static_cast<size_t>(best_p)][b];
            double bar_score = std::clamp(0.60 * win_m.accuracy_pct + 0.40 * win_m.pocket_pct, 0.0, 100.0);
            res.bar_scores_pct[b] = bar_score;
            if (bar_score < 95.0 || win_m.clipped) all_locked = false;
            sum_scores += bar_score;
            prev_winner = best_p;
        }
        res.all_bars_locked = all_locked;
        res.comp_score_pct = sum_scores / static_cast<double>(num_bars);
        return res;
    }

private:
    CompileFn compile_fn_ = nullptr;
    ScorePassFn score_pass_fn_ = nullptr;
    SelectCompFn select_comp_fn_ = nullptr;
    GradeHitRawFn grade_hit_fn_ = nullptr;
    ThreadEnterFn thread_enter_fn_ = nullptr;
    ThreadLeaveFn thread_leave_fn_ = nullptr;
    void* dl_handle_ = nullptr;

    static bool isBloodDisabled() {
        const char* env = std::getenv("NOVA_DISABLE_BLOOD");
        return env && (std::strcmp(env, "1") == 0 || std::strcmp(env, "true") == 0);
    }

    void ensureThreadEntered() {
        if (!thread_enter_fn_) return;
        struct ThreadGuard {
            ThreadLeaveFn leave_fn = nullptr;
            bool entered = false;
            ~ThreadGuard() {
                if (entered && leave_fn) leave_fn();
            }
        };
        thread_local ThreadGuard guard;
        if (!guard.entered) {
            thread_enter_fn_();
            guard.leave_fn = thread_leave_fn_;
            guard.entered = true;
        }
    }

    BrainBridge() {
#ifdef HAVE_NOVA_RIFF_BRAIN_STATIC
        compile_fn_ = &nova_riff_compile_chart;
        score_pass_fn_ = &nova_riff_score_pass;
        select_comp_fn_ = &nova_riff_select_comp;
        grade_hit_fn_ = &nova_riff_grade_hit_raw;
        thread_enter_fn_ = &blood_thread_enter;
        thread_leave_fn_ = &blood_thread_leave;
#else
        if (isBloodDisabled()) return;
        std::vector<std::string> candidates;
        if (const char* env_so = std::getenv("NOVA_RIFF_BRAIN_SO"); env_so && env_so[0]) {
            candidates.emplace_back(env_so);
        }
        candidates.emplace_back("bin/libnova_riff_brain.so");
        candidates.emplace_back("../bin/libnova_riff_brain.so");
        candidates.emplace_back("../../bin/libnova_riff_brain.so");
        candidates.emplace_back("./libnova_riff_brain.so");

        for (const auto& path : candidates) {
            dl_handle_ = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
            if (dl_handle_) break;
        }
        if (dl_handle_) {
            compile_fn_ = reinterpret_cast<CompileFn>(dlsym(dl_handle_, "nova_riff_compile_chart"));
            score_pass_fn_ = reinterpret_cast<ScorePassFn>(dlsym(dl_handle_, "nova_riff_score_pass"));
            select_comp_fn_ = reinterpret_cast<SelectCompFn>(dlsym(dl_handle_, "nova_riff_select_comp"));
            grade_hit_fn_ = reinterpret_cast<GradeHitRawFn>(dlsym(dl_handle_, "nova_riff_grade_hit_raw"));
            thread_enter_fn_ = reinterpret_cast<ThreadEnterFn>(dlsym(dl_handle_, "blood_thread_enter"));
            thread_leave_fn_ = reinterpret_cast<ThreadLeaveFn>(dlsym(dl_handle_, "blood_thread_leave"));
        }
#endif
    }

    ~BrainBridge() {
        if (dl_handle_) {
            dlclose(dl_handle_);
            dl_handle_ = nullptr;
        }
    }
};

// ============================================================================
// Rich Musical Demo / Preview Charts (Guitar 6-String & Bass 4-String)
// ============================================================================
inline RiffChart makeShowcaseGuitarChart() {
    RiffChart c;
    c.schema = "nova.riff.chart.v1";
    c.title = "Midnight Horizon — Chorus Wall & Lead Hook";
    c.instrument = "guitar";
    c.strings = 6;
    c.tuning = {40, 45, 50, 55, 59, 64}; // E A D G B e
    c.bpm = 134.0;
    c.beats_per_bar = 4;
    c.key = "F";
    c.difficulty = 5;
    c.speed_pct = 100;
    c.start_beat = 32.0; // Bars 9..12 (beats 32..48)
    c.end_beat = 48.0;

    c.sections = {
        {"Verse 1", 0.0, 32.0},
        {"Chorus 1", 32.0, 48.0},
        {"Post-Chorus", 48.0, 64.0},
    };

    c.bar_mastery[9] = {9, 98.2, true};
    c.bar_mastery[10] = {10, 95.4, true};
    c.bar_mastery[11] = {11, 72.0, false};
    c.bar_mastery[12] = {12, 97.1, true};

    c.hand_boxes = {
        {32.0, 38.0, 1, 4},
        {38.0, 44.0, 5, 4},
        {44.0, 48.0, 3, 4},
    };

    auto add = [&](double beat, double dur, bool chord, const char* cname,
                   std::array<int, 6> fr, std::array<int, 6> fg,
                   const char* tech = "normal", int bend = 0, int slide_to = -1) {
        RiffEvent e;
        e.id = static_cast<int>(c.events.size());
        e.beat = beat;
        e.dur = dur;
        e.is_chord = chord;
        e.chord_name = cname;
        e.frets.assign(fr.begin(), fr.end());
        e.fingers.assign(fg.begin(), fg.end());
        e.tech = tech;
        e.bend_cents = bend;
        e.slide_to_fret = slide_to;
        for (int s = 0; s < 6; ++s) {
            if (fr[s] >= 0) e.pitches.push_back(c.tuning[s] + fr[s]);
        }
        c.events.push_back(std::move(e));
    };

    // Bar 9 (beats 32..36): F5 power chord punch + palm-muted chugs + fingerpicked Am/E arpeggio
    add(32.0, 1.0, true, "F5", {1, 3, 3, -1, -1, -1}, {1, 3, 4, 0, 0, 0}, "normal");
    add(33.0, 0.5, false, "", {1, -1, -1, -1, -1, -1}, {1, 0, 0, 0, 0, 0}, "palm_mute");
    add(33.5, 0.5, false, "", {1, -1, -1, -1, -1, -1}, {1, 0, 0, 0, 0, 0}, "palm_mute");
    add(34.0, 0.75, true, "Am/E", {0, 0, 2, 2, 1, -1}, {0, 0, 2, 3, 1, 0}, "arpeggio");
    add(35.0, 0.5, false, "", {-1, 3, -1, -1, -1, -1}, {0, 2, 0, 0, 0, 0}, "hammer_on");
    add(35.5, 0.5, false, "", {-1, -1, 3, -1, -1, -1}, {0, 0, 1, 0, 0, 0}, "slide", 0, 5);

    // Bar 10 (beats 36..40): Dm7 -> lead melodic hook with +200ct bend & vibrato
    add(36.0, 1.0, true, "Dm7", {-1, 5, 7, 5, 6, -1}, {0, 1, 3, 1, 2, 0}, "normal");
    add(37.0, 1.0, false, "", {-1, -1, -1, -1, 8, -1}, {0, 0, 0, 0, 4, 0}, "bend", 200);
    add(38.0, 0.5, false, "", {-1, -1, -1, 5, -1, -1}, {0, 0, 0, 1, 0, 0}, "hammer_on");
    add(38.5, 0.5, false, "", {-1, -1, -1, 7, -1, -1}, {0, 0, 0, 3, 0, 0}, "pull_off");
    add(39.0, 1.0, false, "", {-1, -1, -1, -1, 8, -1}, {0, 0, 0, 0, 4, 0}, "vibrato");

    // Bar 11 (beats 40..44): Bbadd9 shimmer chord + high-e melodic run
    add(40.0, 1.5, true, "Bbadd9", {-1, 1, 3, 5, 1, -1}, {0, 1, 2, 4, 1, 0}, "normal");
    add(41.5, 0.5, false, "", {-1, -1, -1, -1, -1, 5}, {0, 0, 0, 0, 0, 1}, "pull_off");
    add(42.0, 0.75, false, "", {-1, -1, -1, -1, 6, -1}, {0, 0, 0, 0, 2, 0}, "vibrato");
    add(43.0, 1.0, false, "", {-1, -1, -1, 5, -1, -1}, {0, 0, 0, 1, 0, 0}, "slide", 0, 7);

    // Bar 12 (beats 44..48): C5 -> Csus4 turnaround
    add(44.0, 1.5, true, "C5", {-1, 3, 5, 5, -1, -1}, {0, 1, 3, 4, 0, 0}, "normal");
    add(45.5, 0.5, false, "", {-1, 3, -1, -1, -1, -1}, {0, 1, 0, 0, 0, 0}, "palm_mute");
    add(46.0, 1.0, true, "Csus4", {-1, 3, 5, 5, 6, -1}, {0, 1, 3, 3, 4, 0}, "normal");
    add(47.0, 1.0, false, "", {-1, -1, -1, -1, -1, 8}, {0, 0, 0, 0, 0, 4}, "harmonic");

    c.normalizeInstrumentDefaults();
    c.full_difficulty_events = c.events;
    return c;
}

inline RiffChart makeShowcaseBassChart() {
    RiffChart c;
    c.schema = "nova.riff.chart.v1";
    c.title = "Midnight Horizon — Pocket Bass Groove";
    c.instrument = "bass";
    c.strings = 4;
    c.tuning = {40, 45, 50, 55}; // E A D G (4-string Bass)
    c.bpm = 134.0;
    c.beats_per_bar = 4;
    c.key = "F";
    c.difficulty = 5;
    c.speed_pct = 100;
    c.start_beat = 32.0;
    c.end_beat = 48.0;

    c.sections = {
        {"Verse 1", 0.0, 32.0},
        {"Chorus 1", 32.0, 48.0},
    };

    c.bar_mastery[9] = {9, 99.0, true};
    c.bar_mastery[10] = {10, 96.5, true};
    c.bar_mastery[11] = {11, 84.0, false};
    c.bar_mastery[12] = {12, 97.8, true};

    c.hand_boxes = {
        {32.0, 40.0, 1, 4},
        {40.0, 48.0, 3, 4},
    };

    auto add = [&](double beat, double dur, int str_idx, int fret, int finger,
                   const char* tech = "normal", int slide_to = -1) {
        RiffEvent e;
        e.id = static_cast<int>(c.events.size());
        e.beat = beat;
        e.dur = dur;
        e.is_chord = false;
        e.frets = {-1, -1, -1, -1};
        e.fingers = {0, 0, 0, 0};
        e.frets[str_idx] = fret;
        e.fingers[str_idx] = finger;
        e.pitches = {c.tuning[str_idx] + fret};
        e.tech = tech;
        e.slide_to_fret = slide_to;
        c.events.push_back(std::move(e));
    };

    // Bar 9: F root pocket + octave D-string pop + walkup
    add(32.0, 1.0, 0, 1, 1, "normal");
    add(33.0, 0.5, 0, 1, 1, "palm_mute");
    add(33.5, 0.5, 2, 3, 3, "normal");
    add(34.0, 1.0, 0, 0, 0, "normal");
    add(35.0, 0.5, 0, 3, 2, "slide", 5);
    add(35.5, 0.5, 1, 3, 2, "normal");

    // Bar 10: D root groove + fifth + G-string melodic fill
    add(36.0, 1.25, 1, 5, 3, "vibrato");
    add(37.5, 0.5, 1, 5, 3, "normal");
    add(38.0, 0.5, 2, 5, 2, "hammer_on");
    add(38.5, 0.5, 2, 7, 4, "normal");
    add(39.0, 1.0, 3, 5, 1, "slide", 7);

    // Bar 11: Bb root drive
    add(40.0, 1.0, 1, 1, 1, "normal");
    add(41.0, 0.5, 1, 1, 1, "palm_mute");
    add(41.5, 0.5, 3, 3, 3, "normal");
    add(42.0, 1.0, 1, 1, 1, "normal");
    add(43.0, 1.0, 1, 3, 3, "normal");

    // Bar 12: C turnaround
    add(44.0, 1.5, 1, 3, 1, "normal");
    add(45.5, 0.5, 2, 5, 3, "normal");
    add(46.0, 1.0, 3, 5, 3, "vibrato");
    add(47.0, 1.0, 1, 3, 1, "slide", 1);

    c.normalizeInstrumentDefaults();
    c.full_difficulty_events = c.events;
    return c;
}

} // namespace nova_riff
