#include "nova_riff_gp.h"

#include <pugixml.hpp>
#include <zip.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace nova_riff {

namespace {

std::string trimCopy(std::string_view sv) {
    size_t a = 0;
    while (a < sv.size() && std::isspace(static_cast<unsigned char>(sv[a]))) ++a;
    size_t b = sv.size();
    while (b > a && std::isspace(static_cast<unsigned char>(sv[b - 1]))) --b;
    return std::string(sv.substr(a, b - a));
}

std::string lowerCopy(std::string_view sv) {
    std::string out(sv);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::vector<int> splitInts(std::string_view sv) {
    std::vector<int> res;
    std::string s(sv);
    std::istringstream iss(s);
    int v = 0;
    while (iss >> v) res.push_back(v);
    return res;
}

std::string keyFromFifths(int fifths, bool is_minor) {
    static const char* kMajorFlats[] = {"C", "F", "Bb", "Eb", "Ab", "Db", "Gb", "Cb"};
    static const char* kMajorSharps[] = {"C", "G", "D", "A", "E", "B", "F#", "C#"};
    static const char* kMinorFlats[] = {"Am", "Dm", "Gm", "Cm", "Fm", "Bbm", "Ebm", "Abm"};
    static const char* kMinorSharps[] = {"Am", "Em", "Bm", "F#m", "C#m", "G#m", "D#m", "A#m"};

    int idx = std::clamp(std::abs(fifths), 0, 7);
    if (is_minor) {
        return (fifths < 0) ? kMinorFlats[idx] : kMinorSharps[idx];
    }
    return (fifths < 0) ? kMajorFlats[idx] : kMajorSharps[idx];
}

std::string inferChordName(const std::vector<int>& pitches) {
    if (pitches.size() < 2) return "";
    static const char* kNames[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
    std::vector<int> sorted = pitches;
    std::sort(sorted.begin(), sorted.end());
    int root_pc = ((sorted[0] % 12) + 12) % 12;

    std::set<int> intervals;
    for (int p : sorted) {
        intervals.insert((((p % 12) + 12) % 12 - root_pc + 12) % 12);
    }

    std::string root = kNames[root_pc];
    bool has_m3 = intervals.count(3) > 0;
    bool has_M3 = intervals.count(4) > 0;
    bool has_5 = intervals.count(7) > 0;
    bool has_b7 = intervals.count(10) > 0;
    bool has_M7 = intervals.count(11) > 0;
    bool has_4 = intervals.count(5) > 0;
    bool has_2 = intervals.count(2) > 0;

    if (!has_m3 && !has_M3 && has_5 && intervals.size() <= 2) {
        return root + "5";
    }
    if (has_m3) {
        if (has_b7) return root + "m7";
        return root + "m";
    }
    if (has_M3) {
        if (has_M7) return root + "maj7";
        if (has_b7) return root + "7";
        if (has_2) return root + "add9";
        return root;
    }
    if (has_4 && has_5) return root + "sus4";
    if (has_2 && has_5) return root + "sus2";
    return root + "5";
}

void assignErgonomicFingersAndNormalize(RiffChart& chart, int target_difficulty) {
    chart.normalizeInstrumentDefaults();
    chart.rebuildHandBoxes();

    // Fill missing finger numbers ergonomically from active hand-box anchor fret
    for (auto& ev : chart.events) {
        HandBox hb = chart.activeHandBoxAtBeat(ev.beat);
        bool any_finger = false;
        for (int f : ev.fingers) {
            if (f > 0) {
                any_finger = true;
                break;
            }
        }
        if (!any_finger) {
            for (int s = 0; s < chart.strings; ++s) {
                int fret = ev.frets[s];
                if (fret <= 0) {
                    ev.fingers[s] = 0;
                } else {
                    ev.fingers[s] = std::clamp(fret - hb.fret + 1, 1, 4);
                }
            }
        }
        if (ev.is_chord && ev.chord_name.empty()) {
            ev.chord_name = inferChordName(ev.pitches);
        }
    }

    chart.full_difficulty_events = chart.events;
    if (target_difficulty >= 1 && target_difficulty < 5) {
        BrainBridge::applyDynamicDifficulty(chart, target_difficulty);
    }
}

// ============================================================================
// GP6 BCFZ / BCFS Decompressor (extracts score.gpif XML from .gpx containers)
// ============================================================================
bool decompressBcfz(const uint8_t* data, size_t len, std::vector<uint8_t>& out) {
    if (len < 8 || std::memcmp(data, "BCFZ", 4) != 0) return false;
    uint32_t expected_len = static_cast<uint32_t>(data[4]) |
                            (static_cast<uint32_t>(data[5]) << 8) |
                            (static_cast<uint32_t>(data[6]) << 16) |
                            (static_cast<uint32_t>(data[7]) << 24);
    if (expected_len == 0 || expected_len > 64 * 1024 * 1024) return false;

    out.clear();
    out.reserve(expected_len);

    size_t byte_pos = 8;
    int bit_pos = 0;

    auto readBit = [&]() -> int {
        if (byte_pos >= len) return -1;
        int b = (data[byte_pos] >> (7 - bit_pos)) & 1;
        if (++bit_pos == 8) {
            bit_pos = 0;
            ++byte_pos;
        }
        return b;
    };

    auto readBitsBE = [&](int count) -> int {
        int v = 0;
        for (int i = 0; i < count; ++i) {
            int b = readBit();
            if (b < 0) return -1;
            v = (v << 1) | b;
        }
        return v;
    };

    auto readBitsLE = [&](int count) -> int {
        int v = 0;
        for (int i = 0; i < count; ++i) {
            int b = readBit();
            if (b < 0) return -1;
            v |= (b << i);
        }
        return v;
    };

    while (out.size() < expected_len && byte_pos < len) {
        int flag = readBit();
        if (flag < 0) break;
        if (flag == 0) {
            int literal = readBitsLE(8);
            if (literal < 0) break;
            out.push_back(static_cast<uint8_t>(literal));
        } else {
            int word_size = readBitsBE(4);
            if (word_size <= 0) break;
            int offset = readBitsLE(word_size);
            int copy_len = readBitsLE(word_size);
            if (offset <= 0 || copy_len < 0 || static_cast<size_t>(offset) > out.size()) break;
            size_t src_idx = out.size() - static_cast<size_t>(offset);
            for (int i = 0; i < copy_len && out.size() < expected_len; ++i) {
                out.push_back(out[src_idx + static_cast<size_t>(i)]);
            }
        }
    }
    return !out.empty();
}

bool extractGpifFromBcfs(const uint8_t* data, size_t len, std::string& xml_out) {
    // Fast scan for <GPIF ... </GPIF> inside BCFS or raw sector blocks
    std::string_view sv(reinterpret_cast<const char*>(data), len);
    size_t start = sv.find("<GPIF");
    if (start == std::string_view::npos) return false;
    size_t end = sv.find("</GPIF>", start);
    if (end == std::string_view::npos) return false;

    // In BCFS with 0x1000-byte sectors, if score.gpif spans multiple non-contiguous sectors,
    // parse the BCFS sector table cleanly first when magic "BCFS" is present.
    if (len >= 0x2000 && std::memcmp(data, "BCFS", 4) == 0) {
        constexpr size_t kSector = 0x1000;
        for (size_t off = kSector; off + kSector <= len; off += kSector) {
            uint32_t entry_type = static_cast<uint32_t>(data[off]) |
                                  (static_cast<uint32_t>(data[off + 1]) << 8) |
                                  (static_cast<uint32_t>(data[off + 2]) << 16) |
                                  (static_cast<uint32_t>(data[off + 3]) << 24);
            if (entry_type == 2) {
                std::string fname(reinterpret_cast<const char*>(data + off + 4));
                if (fname.find("score.gpif") != std::string::npos) {
                    uint32_t fsize = static_cast<uint32_t>(data[off + 0x8C]) |
                                     (static_cast<uint32_t>(data[off + 0x8D]) << 8) |
                                     (static_cast<uint32_t>(data[off + 0x8E]) << 16) |
                                     (static_cast<uint32_t>(data[off + 0x8F]) << 24);
                    std::string assembled;
                    assembled.reserve(fsize);
                    for (size_t idx_off = off + 0x94; idx_off + 4 <= off + kSector; idx_off += 4) {
                        uint32_t block = static_cast<uint32_t>(data[idx_off]) |
                                         (static_cast<uint32_t>(data[idx_off + 1]) << 8) |
                                         (static_cast<uint32_t>(data[idx_off + 2]) << 16) |
                                         (static_cast<uint32_t>(data[idx_off + 3]) << 24);
                        if (block == 0) break;
                        size_t b_off = static_cast<size_t>(block) * kSector;
                        if (b_off >= len) break;
                        size_t take = std::min(kSector, std::min(len - b_off, static_cast<size_t>(fsize) - assembled.size()));
                        assembled.append(reinterpret_cast<const char*>(data + b_off), take);
                        if (assembled.size() >= fsize) break;
                    }
                    if (assembled.find("<GPIF") != std::string::npos) {
                        xml_out = std::move(assembled);
                        return true;
                    }
                }
            }
        }
    }

    // Contiguous XML slice fallback
    std::string raw(sv.substr(start, (end + 7) - start));
    // Strip embedded NULs if any
    raw.erase(std::remove(raw.begin(), raw.end(), '\0'), raw.end());
    xml_out = std::move(raw);
    return true;
}

bool extractGpifFromZipMemory(const uint8_t* data, size_t len, std::string& xml_out, std::string* err) {
    zip_error_t zerr;
    zip_error_init(&zerr);
    zip_source_t* src = zip_source_buffer_create(data, len, 0, &zerr);
    if (!src) {
        if (err) *err = std::string("libzip buffer error: ") + zip_error_strerror(&zerr);
        zip_error_fini(&zerr);
        return false;
    }

    zip_t* za = zip_open_from_source(src, ZIP_RDONLY, &zerr);
    if (!za) {
        if (err) *err = std::string("libzip open error: ") + zip_error_strerror(&zerr);
        zip_source_free(src);
        zip_error_fini(&zerr);
        return false;
    }
    zip_error_fini(&zerr);

    zip_int64_t target_idx = zip_name_locate(za, "Content/score.gpif", ZIP_FL_NOCASE);
    if (target_idx < 0) {
        target_idx = zip_name_locate(za, "score.gpif", ZIP_FL_NOCASE);
    }
    if (target_idx < 0) {
        zip_int64_t num = zip_get_num_entries(za, 0);
        for (zip_int64_t i = 0; i < num; ++i) {
            const char* name = zip_get_name(za, static_cast<zip_uint64_t>(i), 0);
            if (name) {
                std::string sname = lowerCopy(name);
                if (sname.size() >= 5 && sname.substr(sname.size() - 5) == ".gpif") {
                    target_idx = i;
                    break;
                }
            }
        }
    }

    if (target_idx < 0) {
        if (err) *err = "ZIP archive does not contain Content/score.gpif";
        zip_close(za);
        return false;
    }

    zip_stat_t st;
    zip_stat_init(&st);
    if (zip_stat_index(za, static_cast<zip_uint64_t>(target_idx), 0, &st) != 0) {
        if (err) *err = "failed to stat score.gpif in ZIP archive";
        zip_close(za);
        return false;
    }

    zip_file_t* zf = zip_fopen_index(za, static_cast<zip_uint64_t>(target_idx), 0);
    if (!zf) {
        if (err) *err = "failed to open score.gpif in ZIP archive";
        zip_close(za);
        return false;
    }

    xml_out.clear();
    if (st.valid & ZIP_STAT_SIZE) {
        xml_out.reserve(static_cast<size_t>(st.size));
    }
    char buf[8192];
    zip_int64_t n = 0;
    while ((n = zip_fread(zf, buf, sizeof(buf))) > 0) {
        xml_out.append(buf, static_cast<size_t>(n));
    }
    zip_fclose(zf);
    zip_close(za);

    if (xml_out.empty()) {
        if (err) *err = "score.gpif inside ZIP archive is empty";
        return false;
    }
    return true;
}

// ============================================================================
// Binary Guitar Pro (.gp3 / .gp4 / .gp5) Reader
// ============================================================================
struct GpBinaryReader {
    const uint8_t* data = nullptr;
    size_t len = 0;
    size_t pos = 0;
    bool ok = true;

    bool has(size_t n) const { return ok && (pos + n <= len); }

    void skip(size_t n) {
        if (!has(n)) {
            ok = false;
            pos = len;
            return;
        }
        pos += n;
    }

    uint8_t u8() {
        if (!has(1)) {
            ok = false;
            return 0;
        }
        return data[pos++];
    }

    int8_t i8() { return static_cast<int8_t>(u8()); }

    uint16_t u16() {
        if (!has(2)) {
            ok = false;
            return 0;
        }
        uint16_t v = static_cast<uint16_t>(data[pos]) |
                     (static_cast<uint16_t>(data[pos + 1]) << 8);
        pos += 2;
        return v;
    }

    int16_t i16() { return static_cast<int16_t>(u16()); }

    int32_t i32() {
        if (!has(4)) {
            ok = false;
            return 0;
        }
        uint32_t v = static_cast<uint32_t>(data[pos]) |
                     (static_cast<uint32_t>(data[pos + 1]) << 8) |
                     (static_cast<uint32_t>(data[pos + 2]) << 16) |
                     (static_cast<uint32_t>(data[pos + 3]) << 24);
        pos += 4;
        return static_cast<int32_t>(v);
    }

    double f64() {
        if (!has(8)) {
            ok = false;
            return 0.0;
        }
        double d = 0.0;
        std::memcpy(&d, data + pos, 8);
        pos += 8;
        return d;
    }

    std::string byteSizeFixedString(size_t fixed_len) {
        uint8_t slen = u8();
        if (!has(fixed_len)) {
            ok = false;
            return {};
        }
        size_t actual = std::min(static_cast<size_t>(slen), fixed_len);
        std::string s(reinterpret_cast<const char*>(data + pos), actual);
        pos += fixed_len;
        return trimCopy(s);
    }

    std::string intSizeString() {
        int32_t slen = i32();
        if (slen <= 0) return {};
        if (slen > 16 * 1024 * 1024 || !has(static_cast<size_t>(slen))) {
            ok = false;
            return {};
        }
        std::string s(reinterpret_cast<const char*>(data + pos), static_cast<size_t>(slen));
        pos += static_cast<size_t>(slen);
        return s;
    }

    std::string intByteSizeString() {
        int32_t total = i32();
        if (!ok) return {};
        if (total <= 0) {
            // Some encoders write total == 0 followed by 1 byte length 0
            uint8_t slen = u8();
            if (slen > 0 && has(slen)) {
                std::string s(reinterpret_cast<const char*>(data + pos), slen);
                pos += slen;
                return s;
            }
            return {};
        }
        uint8_t slen = u8();
        int32_t payload = total - 1;
        if (payload < 0 || !has(static_cast<size_t>(payload))) {
            ok = false;
            return {};
        }
        size_t actual = std::min(static_cast<size_t>(slen), static_cast<size_t>(payload));
        std::string s(reinterpret_cast<const char*>(data + pos), actual);
        pos += static_cast<size_t>(payload);
        return s;
    }
};

struct GpMeasureMeta {
    int numerator = 4;
    int denominator = 4;
    std::string marker;
    int key_fifths = 0;
    int key_mode = 0;
    bool has_key = false;
    double start_beat = 0.0;
    double length_beats = 4.0;
};

struct GpTrackMeta {
    std::string name;
    bool is_drums = false;
    int midi_channel = 1;
    int string_count = 6;
    std::vector<int> tuning_low_to_high;
    int capo = 0;
};

std::string readGpChordDiagramName(GpBinaryReader& r, int version) {
    if (version < 400) {
        uint8_t header = r.u8();
        if ((header & 0x01) == 0) {
            std::string name = r.intByteSizeString();
            int32_t first_fret = r.i32();
            if (first_fret != 0) r.skip(6 * 4);
            return trimCopy(name);
        }
        r.skip(25);
        std::string name = r.byteSizeFixedString(34);
        r.skip(4 + 6 * 4 + 36);
        return name;
    }

    uint8_t header = r.u8();
    if ((header & 0x01) == 0) {
        std::string name = r.intByteSizeString();
        int32_t first_fret = r.i32();
        if (first_fret != 0) r.skip(6 * 4);
        return trimCopy(name);
    }
    r.skip(16);
    std::string name = r.byteSizeFixedString(21);
    r.skip(4 + 7 * 4 + 32);
    return name;
}

void readGpBeatEffects(GpBinaryReader& r, int version, bool& out_vibrato) {
    if (version < 400) {
        uint8_t fx = r.u8();
        if ((fx & 0x01) || (fx & 0x02)) out_vibrato = true;
        if (fx & 0x20) {
            uint8_t slap = r.u8();
            if (slap == 0) {
                r.i32(); // tremolo bar value
            } else {
                r.i32();
            }
        }
        if (fx & 0x40) {
            r.u8();
            r.u8();
        }
        return;
    }

    uint8_t fx1 = r.u8();
    uint8_t fx2 = r.u8();
    if (fx1 & 0x02) out_vibrato = true;
    if (fx1 & 0x20) r.u8(); // slap/tap/pop
    if (fx2 & 0x04) {       // tremolo bar points
        r.i8();
        r.i32();
        int32_t pts = r.i32();
        if (pts > 0 && pts < 1024) r.skip(static_cast<size_t>(pts) * 9);
    }
    if (fx1 & 0x40) {
        r.u8();
        r.u8();
    }
    if (fx2 & 0x02) r.i8(); // pickstroke
}

void readGpMixTableChange(GpBinaryReader& r, int version, double& io_bpm) {
    int8_t instr = r.i8();
    if (version >= 500) {
        r.skip(16); // RSE instrument 4x int32
        if (version == 500) r.skip(1);
    }
    int8_t vol = r.i8();
    int8_t pan = r.i8();
    int8_t cho = r.i8();
    int8_t rev = r.i8();
    int8_t pha = r.i8();
    int8_t tre = r.i8();
    if (version >= 500) {
        r.intByteSizeString(); // tempoName
    }
    int32_t tempo = r.i32();

    if (vol >= 0) r.u8();
    if (pan >= 0) r.u8();
    if (cho >= 0) r.u8();
    if (rev >= 0) r.u8();
    if (pha >= 0) r.u8();
    if (tre >= 0) r.u8();
    if (tempo >= 0) {
        r.u8();
        if (version > 500) r.u8(); // hideTempo
        if (tempo >= 20 && tempo <= 400) io_bpm = static_cast<double>(tempo);
    }
    if (version >= 400) {
        r.u8(); // apply to all tracks flags
    }
    if (version >= 500) {
        r.u8(); // wah icon/state
        if (version > 500) {
            r.intByteSizeString(); // RSE effect name
            r.intByteSizeString(); // RSE effect category
        }
    }
    (void)instr;
}

bool importGp3To5Binary(const uint8_t* data,
                        size_t len,
                        RiffChart& out_chart,
                        const GpImportOptions& opts,
                        std::string* err) {
    GpBinaryReader r{data, len, 0, true};
    std::string hdr = r.byteSizeFixedString(30);
    if (!r.ok || hdr.find("FICHIER GUITAR PRO v") == std::string::npos) {
        if (err) *err = "invalid GP3/GP4/GP5 file header";
        return false;
    }

    int version = 500;
    size_t vpos = hdr.find('v');
    if (vpos != std::string::npos && vpos + 4 <= hdr.size()) {
        int maj = hdr[vpos + 1] - '0';
        int min1 = (vpos + 3 < hdr.size() && std::isdigit(static_cast<unsigned char>(hdr[vpos + 3]))) ? (hdr[vpos + 3] - '0') : 0;
        int min2 = (vpos + 4 < hdr.size() && std::isdigit(static_cast<unsigned char>(hdr[vpos + 4]))) ? (hdr[vpos + 4] - '0') : 0;
        version = maj * 100 + min1 * 10 + min2;
    }
    if (version < 300 || version >= 600) {
        if (err) *err = "unsupported binary Guitar Pro version: " + hdr;
        return false;
    }

    std::string title = trimCopy(r.intByteSizeString());
    std::string subtitle = trimCopy(r.intByteSizeString());
    std::string artist = trimCopy(r.intByteSizeString());
    /*album*/ r.intByteSizeString();
    /*words*/ r.intByteSizeString();
    if (version >= 500) {
        /*music*/ r.intByteSizeString();
    }
    /*copyright*/ r.intByteSizeString();
    /*tab*/ r.intByteSizeString();
    /*instructions*/ r.intByteSizeString();

    int32_t notice_count = r.i32();
    if (notice_count < 0 || notice_count > 4096) {
        if (err) *err = "corrupt notice count in GP binary";
        return false;
    }
    for (int32_t i = 0; i < notice_count; ++i) r.intByteSizeString();

    if (version < 500) {
        /*tripletFeel*/ r.u8();
    }

    if (version >= 400) {
        /*lyricTrack*/ r.i32();
        for (int i = 0; i < 5; ++i) {
            r.i32();
            r.intSizeString();
        }
    }

    if (version > 500) {
        // GP5.10 RSE Master Effect (volume, reverb, 11-band EQ)
        r.skip(4 + 4 + 11);
    }

    if (version >= 500) {
        // Page setup: 7 int32s + uint16 flags + 10 template strings
        r.skip(7 * 4 + 2);
        for (int i = 0; i < 10; ++i) r.intByteSizeString();
        /*tempoName*/ r.intByteSizeString();
    }

    int32_t initial_tempo = r.i32();
    if (version > 500) {
        /*hideTempo*/ r.u8();
    }
    int8_t initial_key_fifths = r.i8();
    if (version >= 400) {
        /*octave*/ r.i32();
    }

    // 64 MIDI channels x 12 bytes
    r.skip(64 * 12);

    if (version >= 500) {
        // 19 musical direction int16s + master reverb int32
        r.skip(19 * 2 + 4);
    }

    int32_t measure_count = r.i32();
    int32_t track_count = r.i32();
    if (!r.ok || measure_count <= 0 || measure_count > 8192 || track_count <= 0 || track_count > 128) {
        if (err) *err = "invalid measure/track count in GP binary";
        return false;
    }

    std::vector<GpMeasureMeta> measures(static_cast<size_t>(measure_count));
    int cur_num = 4;
    int cur_den = 4;
    double accum_beat = 0.0;

    for (int32_t m = 0; m < measure_count; ++m) {
        if (version >= 500 && m > 0) {
            r.u8(); // GP5 measure separator byte
        }
        uint8_t flags = r.u8();
        if (flags & 0x01) cur_num = std::max<int>(1, r.i8());
        if (flags & 0x02) cur_den = std::max<int>(1, r.i8());
        if (flags & 0x08) r.i8(); // repeat close count

        std::string marker_title;
        if (version < 500) {
            if (flags & 0x10) r.u8();
            if (flags & 0x20) {
                marker_title = trimCopy(r.intByteSizeString());
                r.skip(4);
            }
        } else {
            if (flags & 0x20) {
                marker_title = trimCopy(r.intByteSizeString());
                r.skip(4);
            }
            if (flags & 0x10) r.u8();
        }

        auto& mm = measures[static_cast<size_t>(m)];
        if (flags & 0x40) {
            mm.key_fifths = r.i8();
            mm.key_mode = r.i8();
            mm.has_key = true;
        }
        if (version >= 500) {
            if (flags & 0x03) r.skip(4); // beamEighthNotes
            if ((flags & 0x10) == 0) r.u8();
            /*tripletFeel*/ r.u8();
        }

        mm.numerator = cur_num;
        mm.denominator = cur_den;
        mm.marker = std::move(marker_title);
        mm.start_beat = accum_beat;
        mm.length_beats = static_cast<double>(cur_num) * (4.0 / static_cast<double>(cur_den));
        accum_beat += mm.length_beats;
    }

    std::vector<GpTrackMeta> tracks(static_cast<size_t>(track_count));
    for (int32_t t = 0; t < track_count; ++t) {
        if (version >= 500 && (t == 0 || version == 500)) {
            r.u8();
        }
        uint8_t tflags = r.u8();
        GpTrackMeta tm;
        tm.is_drums = (tflags & 0x01) != 0;
        tm.name = r.byteSizeFixedString(40);
        int32_t s_count = std::clamp(r.i32(), 1, 7);
        tm.string_count = s_count;
        int32_t raw_tunings[7] = {0};
        for (int i = 0; i < 7; ++i) raw_tunings[i] = r.i32();
        // GP3/4/5 stores string 1 (highest pitch) at index 0 down to lowest pitch at s_count-1
        for (int i = s_count - 1; i >= 0; --i) {
            tm.tuning_low_to_high.push_back(raw_tunings[i]);
        }
        /*port*/ r.i32();
        tm.midi_channel = r.i32();
        if (tm.midi_channel == 10) tm.is_drums = true;
        /*effectChannel*/ r.i32();
        /*fretCount*/ r.i32();
        tm.capo = std::max(0, r.i32());
        /*color*/ r.skip(4);

        if (version >= 500) {
            /*flags2*/ r.u16();
            /*autoAccent*/ r.u8();
            /*bank*/ r.u8();
            /*humanize*/ r.u8();
            r.skip(3 * 4 + 12);
            // RSE Instrument
            r.skip(3 * 4); // instrument, unknown, soundBank
            if (version == 500) {
                r.i16();
                r.skip(1);
            } else {
                r.i32();
                r.skip(4); // RSE 3-band EQ + gain
                r.intByteSizeString(); // effect name
                r.intByteSizeString(); // effect category
            }
        }
        tracks[static_cast<size_t>(t)] = std::move(tm);
    }

    if (version >= 500) {
        r.skip(version == 500 ? 2 : 1);
    }

    if (!r.ok) {
        if (err) *err = "truncated GP binary before measure data";
        return false;
    }

    // Select target track
    int chosen_track = opts.track_index;
    if (chosen_track < 0 || chosen_track >= track_count) {
        chosen_track = 0;
        std::string pref = lowerCopy(opts.preferred_instrument);
        for (int32_t t = 0; t < track_count; ++t) {
            const auto& tm = tracks[static_cast<size_t>(t)];
            if (tm.is_drums) continue;
            bool looks_bass = (tm.string_count == 4 || tm.string_count == 5 ||
                               lowerCopy(tm.name).find("bass") != std::string::npos);
            if (pref == "bass" && looks_bass) {
                chosen_track = t;
                break;
            }
            if (pref == "guitar" && !looks_bass) {
                chosen_track = t;
                break;
            }
            if (pref.empty()) {
                chosen_track = t;
                break;
            }
        }
    }

    const GpTrackMeta& sel_tm = tracks[static_cast<size_t>(chosen_track)];
    bool is_bass = (opts.preferred_instrument == "bass") ||
                   (opts.preferred_instrument.empty() &&
                    (sel_tm.string_count == 4 || lowerCopy(sel_tm.name).find("bass") != std::string::npos));

    RiffChart chart;
    chart.schema = "nova.riff.chart.v1";
    chart.title = !title.empty() ? title : (!sel_tm.name.empty() ? sel_tm.name : "Guitar Pro Riff");
    if (!artist.empty() && !title.empty()) {
        chart.title = artist + " — " + title;
    }
    chart.instrument = is_bass ? "bass" : "guitar";
    chart.strings = is_bass ? 4 : 6;
    chart.bpm = (initial_tempo >= 20 && initial_tempo <= 400) ? static_cast<double>(initial_tempo) : 120.0;
    chart.beats_per_bar = std::clamp(measures[0].numerator, 1, 16);
    chart.key = measures[0].has_key
                    ? keyFromFifths(measures[0].key_fifths, measures[0].key_mode != 0)
                    : keyFromFifths(initial_key_fifths, false);
    chart.difficulty = std::clamp(opts.difficulty, 1, 5);
    chart.speed_pct = 100;
    chart.start_beat = 0.0;
    chart.end_beat = accum_beat;

    // Normalize tuning to Contract 3 (4 strings for bass, 6 strings for guitar)
    chart.tuning.clear();
    for (int i = 0; i < chart.strings; ++i) {
        if (i < static_cast<int>(sel_tm.tuning_low_to_high.size())) {
            chart.tuning.push_back(sel_tm.tuning_low_to_high[static_cast<size_t>(i)] + sel_tm.capo);
        } else {
            static const int kDefaultGuitar[6] = {40, 45, 50, 55, 59, 64};
            chart.tuning.push_back(kDefaultGuitar[i]);
        }
    }
    if (is_bass && !chart.tuning.empty() && chart.tuning[0] < 34) {
        for (int& pitch : chart.tuning) pitch += 12;
    }

    // Build sections from GP markers
    for (size_t m = 0; m < measures.size(); ++m) {
        if (!measures[m].marker.empty()) {
            if (!chart.sections.empty()) {
                chart.sections.back().end_beat = measures[m].start_beat;
            }
            chart.sections.push_back(RiffSection{measures[m].marker, measures[m].start_beat, accum_beat});
        }
    }
    if (chart.sections.empty()) {
        chart.sections.push_back(RiffSection{"Main Riff", 0.0, accum_beat});
    }

    // Track last event index per string for ties and slide_to_fret lookback
    std::array<int, 7> last_event_on_string;
    last_event_on_string.fill(-1);
    std::array<bool, 7> pending_slide_on_string;
    pending_slide_on_string.fill(false);
    std::array<bool, 7> pending_legato_on_string;
    pending_legato_on_string.fill(false);

    int voices_per_measure = (version >= 500) ? 2 : 1;
    double live_bpm = chart.bpm;

    for (int32_t m = 0; m < measure_count && r.ok; ++m) {
        const auto& mm = measures[static_cast<size_t>(m)];
        for (int32_t t = 0; t < track_count && r.ok; ++t) {
            const auto& tm = tracks[static_cast<size_t>(t)];
            for (int v = 0; v < voices_per_measure && r.ok; ++v) {
                int32_t beat_count = r.i32();
                if (!r.ok || beat_count < 0 || beat_count > 2048) {
                    r.ok = false;
                    break;
                }
                double beat_cursor = mm.start_beat;

                for (int32_t b = 0; b < beat_count && r.ok; ++b) {
                    uint8_t bflags = r.u8();
                    uint8_t status = 1;
                    if (bflags & 0x40) status = r.u8();

                    int8_t dur_code = r.i8();
                    double dur_beats = 4.0 * std::pow(2.0, -static_cast<double>(dur_code + 2));
                    if (bflags & 0x01) dur_beats *= 1.5;
                    if (bflags & 0x20) {
                        int32_t tup = r.i32();
                        if (tup == 3) dur_beats *= (2.0 / 3.0);
                        else if (tup == 5) dur_beats *= (4.0 / 5.0);
                        else if (tup == 6) dur_beats *= (4.0 / 6.0);
                        else if (tup == 7) dur_beats *= (4.0 / 7.0);
                        else if (tup > 1) dur_beats *= (2.0 / static_cast<double>(tup));
                    }

                    std::string chord_name;
                    if (bflags & 0x02) chord_name = readGpChordDiagramName(r, version);
                    if (bflags & 0x04) /*text*/ r.intByteSizeString();

                    bool beat_vibrato = false;
                    if (bflags & 0x08) readGpBeatEffects(r, version, beat_vibrato);
                    if (bflags & 0x10) {
                        double prev_bpm = live_bpm;
                        readGpMixTableChange(r, version, live_bpm);
                        if (m == 0 && b == 0 && live_bpm != prev_bpm) chart.bpm = live_bpm;
                    }

                    uint8_t string_bits = r.u8();

                    RiffEvent ev;
                    ev.beat = beat_cursor;
                    ev.dur = std::max(0.0625, dur_beats);
                    ev.chord_name = chord_name;
                    ev.frets.assign(static_cast<size_t>(chart.strings), -1);
                    ev.fingers.assign(static_cast<size_t>(chart.strings), 0);
                    int active_notes = 0;

                    for (int bit = 6; bit >= 0 && r.ok; --bit) {
                        if ((string_bits & (1u << bit)) == 0) continue;
                        int gp_top_idx = 6 - bit; // 0 = highest string in GP

                        uint8_t nflags = r.u8();
                        uint8_t note_type = 1;
                        if (nflags & 0x20) note_type = r.u8();
                        if (version < 500 && (nflags & 0x01)) {
                            r.i8();
                            r.i8();
                        }
                        if (nflags & 0x10) /*dynamic*/ r.i8();

                        int fret = 0;
                        if (nflags & 0x20) fret = r.i8();

                        int left_finger = 0;
                        if (nflags & 0x80) {
                            int8_t lf = r.i8();
                            /*rf*/ r.i8();
                            if (lf >= 1 && lf <= 4) left_finger = lf;
                        }
                        if (version >= 500) {
                            if (nflags & 0x01) r.f64();
                            /*nflags2*/ r.u8();
                        }

                        std::string note_tech = beat_vibrato ? "vibrato" : "normal";
                        int bend_cents = 0;
                        bool has_legato_origin = false;
                        bool has_slide_origin = false;

                        if (nflags & 0x08) {
                            if (version < 400) {
                                uint8_t fx1 = r.u8();
                                if (fx1 & 0x01) {
                                    /*type*/ r.i8();
                                    int32_t bval = r.i32();
                                    int32_t pts = r.i32();
                                    int max_pt = bval;
                                    for (int32_t p = 0; p < pts && p < 1024; ++p) {
                                        /*pos*/ r.i32();
                                        int32_t pv = r.i32();
                                        /*vib*/ r.u8();
                                        max_pt = std::max<int>(max_pt, pv);
                                    }
                                    note_tech = "bend";
                                    bend_cents = std::clamp(max_pt * 2, 50, 400);
                                }
                                if (fx1 & 0x02) has_legato_origin = true;
                                if (fx1 & 0x04) has_slide_origin = true;
                                if (fx1 & 0x10) r.skip(4);
                            } else {
                                uint8_t fx1 = r.u8();
                                uint8_t fx2 = r.u8();
                                if (fx1 & 0x01) {
                                    /*type*/ r.i8();
                                    int32_t bval = r.i32();
                                    int32_t pts = r.i32();
                                    int max_pt = bval;
                                    for (int32_t p = 0; p < pts && p < 1024; ++p) {
                                        /*pos*/ r.i32();
                                        int32_t pv = r.i32();
                                        /*vib*/ r.u8();
                                        max_pt = std::max<int>(max_pt, pv);
                                    }
                                    note_tech = "bend";
                                    bend_cents = std::clamp(max_pt * 2, 50, 400);
                                }
                                if (fx1 & 0x02) has_legato_origin = true;
                                if (fx1 & 0x10) r.skip(version >= 500 ? 5 : 4);
                                if (fx2 & 0x02) note_tech = "palm_mute";
                                if (fx2 & 0x04) r.u8();
                                if (fx2 & 0x08) {
                                    r.i8();
                                    has_slide_origin = true;
                                }
                                if (fx2 & 0x10) {
                                    int8_t htype = r.i8();
                                    if (version >= 500) {
                                        if (htype == 2) r.skip(3);
                                        else if (htype == 3) r.skip(1);
                                    }
                                    note_tech = "harmonic";
                                }
                                if (fx2 & 0x20) r.skip(2);
                                if (fx2 & 0x40 && note_tech == "normal") note_tech = "vibrato";
                            }
                        }

                        if (t != chosen_track || v != 0 || status == 0 || status == 2) continue;
                        if (gp_top_idx < 0 || gp_top_idx >= tm.string_count) continue;
                        int nova_str = (tm.string_count - 1) - gp_top_idx;
                        if (nova_str < 0 || nova_str >= chart.strings) continue;

                        if (note_type == 2) {
                            // Tied note extends previous event on same string
                            int prev_idx = last_event_on_string[static_cast<size_t>(nova_str)];
                            if (prev_idx >= 0 && prev_idx < static_cast<int>(chart.events.size())) {
                                chart.events[static_cast<size_t>(prev_idx)].dur += ev.dur;
                            }
                            continue;
                        }
                        if (note_type == 3 && note_tech == "normal") {
                            note_tech = "palm_mute";
                        }

                        fret = std::clamp(fret, 0, 24);
                        ev.frets[static_cast<size_t>(nova_str)] = fret;
                        ev.fingers[static_cast<size_t>(nova_str)] = left_finger;
                        ev.pitches.push_back(chart.tuning[static_cast<size_t>(nova_str)] + fret);
                        ++active_notes;

                        // Resolve pending slide or legato from previous event on this string
                        int prev_idx = last_event_on_string[static_cast<size_t>(nova_str)];
                        if (prev_idx >= 0 && prev_idx < static_cast<int>(chart.events.size())) {
                            auto& prev_ev = chart.events[static_cast<size_t>(prev_idx)];
                            int prev_fret = prev_ev.frets[static_cast<size_t>(nova_str)];
                            if (pending_slide_on_string[static_cast<size_t>(nova_str)] && prev_fret >= 0) {
                                prev_ev.tech = "slide";
                                prev_ev.slide_to_fret = fret;
                            } else if (pending_legato_on_string[static_cast<size_t>(nova_str)] && prev_fret >= 0) {
                                note_tech = (fret >= prev_fret) ? "hammer_on" : "pull_off";
                            }
                        }
                        pending_slide_on_string[static_cast<size_t>(nova_str)] = has_slide_origin;
                        pending_legato_on_string[static_cast<size_t>(nova_str)] = has_legato_origin;

                        if (note_tech != "normal") ev.tech = note_tech;
                        if (bend_cents > 0) {
                            ev.tech = "bend";
                            ev.bend_cents = std::max(ev.bend_cents, bend_cents);
                        }
                    }

                    if (t == chosen_track && v == 0 && active_notes > 0) {
                        ev.id = static_cast<int>(chart.events.size());
                        ev.is_chord = (active_notes >= 2);
                        int pushed_idx = static_cast<int>(chart.events.size());
                        for (int s = 0; s < chart.strings; ++s) {
                            if (ev.frets[static_cast<size_t>(s)] >= 0) {
                                last_event_on_string[static_cast<size_t>(s)] = pushed_idx;
                            }
                        }
                        chart.events.push_back(std::move(ev));
                    }

                    if (status != 0) {
                        beat_cursor += dur_beats;
                    }
                }
            }
            if (version >= 500) {
                /*lineBreak*/ r.u8();
            }
        }
    }

    if (!r.ok && chart.events.empty()) {
        if (err) *err = "failed to decode GP3/4/5 binary measure stream";
        return false;
    }

    assignErgonomicFingersAndNormalize(chart, opts.difficulty);
    out_chart = std::move(chart);
    return true;
}

} // namespace

// ============================================================================
// GPIF XML Importer (.gp / .gpx score.gpif)
// ============================================================================
bool GuitarProImporter::importGpifXml(std::string_view xml_text,
                                      RiffChart& out_chart,
                                      const GpImportOptions& opts,
                                      std::string* err) {
    pugi::xml_document doc;
    pugi::xml_parse_result pres = doc.load_buffer(xml_text.data(), xml_text.size());
    if (!pres) {
        if (err) *err = std::string("GPIF XML parse error: ") + pres.description();
        return false;
    }

    pugi::xml_node gpif = doc.child("GPIF");
    if (!gpif) {
        if (err) *err = "missing <GPIF> root element";
        return false;
    }

    std::string score_title = trimCopy(gpif.child("Score").child_value("Title"));
    std::string score_artist = trimCopy(gpif.child("Score").child_value("Artist"));

    double initial_bpm = 120.0;
    for (pugi::xml_node aut : gpif.child("MasterTrack").child("Automations").children("Automation")) {
        if (trimCopy(aut.child_value("Type")) == "Tempo") {
            std::string val = trimCopy(aut.child_value("Value"));
            if (!val.empty()) {
                std::istringstream iss(val);
                double bpm_val = 120.0;
                int unit = 2;
                iss >> bpm_val;
                if (iss >> unit) {
                    if (unit == 1) bpm_val *= 0.5;
                    else if (unit == 3) bpm_val *= 1.5;
                    else if (unit == 4) bpm_val *= 2.0;
                }
                if (bpm_val >= 20.0 && bpm_val <= 400.0) {
                    initial_bpm = bpm_val;
                    break;
                }
            }
        }
    }

    // Parse Tracks
    struct XmlTrackInfo {
        int id = 0;
        std::string name;
        std::vector<int> pitches;
        int capo = 0;
        std::unordered_map<int, std::string> chord_names;
    };
    std::vector<XmlTrackInfo> tracks;

    for (pugi::xml_node tr : gpif.child("Tracks").children("Track")) {
        XmlTrackInfo ti;
        ti.id = tr.attribute("id").as_int(static_cast<int>(tracks.size()));
        ti.name = trimCopy(tr.child_value("Name"));

        auto parseProps = [&](pugi::xml_node props_parent) {
            for (pugi::xml_node prop : props_parent.child("Properties").children("Property")) {
                std::string pname = prop.attribute("name").as_string();
                if (pname == "Tuning" && ti.pitches.empty()) {
                    ti.pitches = splitInts(prop.child_value("Pitches"));
                } else if (pname == "CapoFret") {
                    ti.capo = prop.child("Fret").text().as_int(0);
                } else if (pname == "DiagramCollection") {
                    for (pugi::xml_node item : prop.child("Items").children("Item")) {
                        int cid = item.attribute("id").as_int(-1);
                        std::string cname = item.attribute("name").as_string();
                        if (cname.empty()) cname = trimCopy(item.child_value("Name"));
                        if (cid >= 0 && !cname.empty()) ti.chord_names[cid] = cname;
                    }
                }
            }
        };
        parseProps(tr);
        for (pugi::xml_node staff : tr.child("Staves").children("Staff")) {
            parseProps(staff);
        }
        tracks.push_back(std::move(ti));
    }

    if (tracks.empty()) {
        if (err) *err = "GPIF XML contains no <Track> elements";
        return false;
    }

    // Choose target track
    int sel_track_pos = opts.track_index;
    if (sel_track_pos < 0 || sel_track_pos >= static_cast<int>(tracks.size())) {
        sel_track_pos = 0;
        std::string pref = lowerCopy(opts.preferred_instrument);
        for (size_t i = 0; i < tracks.size(); ++i) {
            const auto& ti = tracks[i];
            std::string lname = lowerCopy(ti.name);
            if (lname.find("drum") != std::string::npos || lname.find("perc") != std::string::npos) continue;
            bool is_b = (ti.pitches.size() == 4 || lname.find("bass") != std::string::npos);
            if (pref == "bass" && is_b) {
                sel_track_pos = static_cast<int>(i);
                break;
            }
            if (pref == "guitar" && !is_b && !ti.pitches.empty()) {
                sel_track_pos = static_cast<int>(i);
                break;
            }
            if (pref.empty() && !ti.pitches.empty()) {
                sel_track_pos = static_cast<int>(i);
                break;
            }
        }
    }

    const XmlTrackInfo& sel_tr = tracks[static_cast<size_t>(sel_track_pos)];
    bool is_bass = (opts.preferred_instrument == "bass") ||
                   (opts.preferred_instrument.empty() &&
                    (sel_tr.pitches.size() == 4 || lowerCopy(sel_tr.name).find("bass") != std::string::npos));

    // Index Rhythms
    std::unordered_map<int, double> rhythm_dur;
    for (pugi::xml_node rh : gpif.child("Rhythms").children("Rhythm")) {
        int rid = rh.attribute("id").as_int(-1);
        std::string nv = trimCopy(rh.child_value("NoteValue"));
        double dur = 1.0;
        if (nv == "Whole") dur = 4.0;
        else if (nv == "Half") dur = 2.0;
        else if (nv == "Quarter") dur = 1.0;
        else if (nv == "Eighth") dur = 0.5;
        else if (nv == "16th") dur = 0.25;
        else if (nv == "32nd") dur = 0.125;
        else if (nv == "64th") dur = 0.0625;

        if (pugi::xml_node dot = rh.child("AugmentationDot")) {
            int cnt = dot.attribute("count").as_int(1);
            if (cnt == 1) dur *= 1.5;
            else if (cnt >= 2) dur *= 1.75;
        }
        if (pugi::xml_node tup = rh.child("PrimaryTuplet")) {
            int num = tup.attribute("num").as_int(1);
            int den = tup.attribute("den").as_int(1);
            if (num > 0 && den > 0) dur *= (static_cast<double>(den) / static_cast<double>(num));
        }
        rhythm_dur[rid] = dur;
    }

    // Index Notes
    struct XmlNoteData {
        int string_idx = 0;
        int fret = 0;
        int finger = 0;
        bool tie_dest = false;
        bool legato_origin = false;
        bool palm_mute = false;
        bool vibrato = false;
        bool harmonic = false;
        bool slide = false;
        bool bended = false;
        int bend_cents = 0;
    };
    std::unordered_map<int, XmlNoteData> notes_map;
    for (pugi::xml_node nd : gpif.child("Notes").children("Note")) {
        int nid = nd.attribute("id").as_int(-1);
        XmlNoteData xn;
        if (pugi::xml_node tie = nd.child("Tie")) {
            std::string dst = lowerCopy(tie.attribute("destination").as_string());
            if (dst == "true") xn.tie_dest = true;
        }
        if (pugi::xml_node leg = nd.child("Legato")) {
            std::string orig = lowerCopy(leg.attribute("origin").as_string());
            if (orig == "true") xn.legato_origin = true;
        }
        if (nd.child("HammerOn")) xn.legato_origin = true;
        if (!trimCopy(nd.child_value("Vibrato")).empty()) xn.vibrato = true;
        if (nd.child("PalmMuted")) xn.palm_mute = true;
        if (pugi::xml_node lhf = nd.child("LeftHandFinger")) {
            xn.finger = std::clamp(lhf.text().as_int(0), 0, 4);
        }

        double bend_dest_val = 0.0;
        double bend_mid_val = 0.0;
        for (pugi::xml_node prop : nd.child("Properties").children("Property")) {
            std::string pname = prop.attribute("name").as_string();
            if (pname == "String") {
                xn.string_idx = prop.child("String").text().as_int(0);
            } else if (pname == "Fret") {
                xn.fret = prop.child("Fret").text().as_int(0);
            } else if (pname == "PalmMuted") {
                if (prop.child("Enable") || prop.text().as_bool(true)) xn.palm_mute = true;
            } else if (pname == "Harmonic") {
                if (prop.child("Enable") || !prop.children().empty()) xn.harmonic = true;
            } else if (pname == "HType") {
                std::string ht = trimCopy(prop.child_value("HType"));
                if (!ht.empty() && ht != "NoHarmonic") xn.harmonic = true;
            } else if (pname == "Slide") {
                int sflags = prop.child("Flags").text().as_int(0);
                if (sflags != 0 || prop.child("Enable")) xn.slide = true;
            } else if (pname == "Bended") {
                if (prop.child("Enable") || prop.text().as_bool(true)) xn.bended = true;
            } else if (pname == "BendDestinationValue") {
                bend_dest_val = prop.child("Float").text().as_double(0.0);
            } else if (pname == "BendMiddleValue") {
                bend_mid_val = prop.child("Float").text().as_double(0.0);
            }
        }
        if (xn.bended) {
            double gp_units = std::max(bend_dest_val, bend_mid_val);
            xn.bend_cents = std::clamp(static_cast<int>(std::llround(gp_units * 2.0)), 50, 400);
        }
        notes_map[nid] = xn;
    }

    // Index Beats
    struct XmlBeatData {
        int rhythm_ref = -1;
        std::vector<int> note_ids;
        int chord_id = -1;
        bool has_chord_str = false;
        std::string chord_str;
        bool palm_mute = false;
        bool vibrato = false;
    };
    std::unordered_map<int, XmlBeatData> beats_map;
    for (pugi::xml_node bd : gpif.child("Beats").children("Beat")) {
        int bid = bd.attribute("id").as_int(-1);
        XmlBeatData xb;
        xb.rhythm_ref = bd.child("Rhythm").attribute("ref").as_int(-1);
        xb.note_ids = splitInts(bd.child_value("Notes"));
        if (pugi::xml_node ch = bd.child("Chord")) {
            std::string ctxt = trimCopy(ch.text().as_string());
            if (!ctxt.empty()) {
                char* endp = nullptr;
                long cid = std::strtol(ctxt.c_str(), &endp, 10);
                if (endp && *endp == '\0') {
                    xb.chord_id = static_cast<int>(cid);
                } else {
                    xb.has_chord_str = true;
                    xb.chord_str = ctxt;
                }
            }
        }
        if (!trimCopy(bd.child_value("Vibrato")).empty()) xb.vibrato = true;
        if (bd.child("PalmMuted")) xb.palm_mute = true;
        for (pugi::xml_node prop : bd.child("Properties").children("Property")) {
            std::string pname = prop.attribute("name").as_string();
            if (pname == "PalmMuted" && (prop.child("Enable") || prop.text().as_bool(true))) {
                xb.palm_mute = true;
            }
        }
        beats_map[bid] = std::move(xb);
    }

    // Index Voices & Bars
    std::unordered_map<int, std::vector<int>> voice_beats;
    for (pugi::xml_node vd : gpif.child("Voices").children("Voice")) {
        int vid = vd.attribute("id").as_int(-1);
        voice_beats[vid] = splitInts(vd.child_value("Beats"));
    }

    std::unordered_map<int, std::vector<int>> bar_voices;
    for (pugi::xml_node br : gpif.child("Bars").children("Bar")) {
        int brid = br.attribute("id").as_int(-1);
        bar_voices[brid] = splitInts(br.child_value("Voices"));
    }

    RiffChart chart;
    chart.schema = "nova.riff.chart.v1";
    chart.title = !score_title.empty() ? score_title : (!sel_tr.name.empty() ? sel_tr.name : "Guitar Pro Riff");
    if (!score_artist.empty() && !score_title.empty()) {
        chart.title = score_artist + " — " + score_title;
    }
    chart.instrument = is_bass ? "bass" : "guitar";
    chart.strings = is_bass ? 4 : 6;
    chart.bpm = initial_bpm;
    chart.difficulty = std::clamp(opts.difficulty, 1, 5);
    chart.speed_pct = 100;

    if (!sel_tr.pitches.empty()) {
        chart.tuning.clear();
        for (int i = 0; i < chart.strings; ++i) {
            if (i < static_cast<int>(sel_tr.pitches.size())) {
                chart.tuning.push_back(sel_tr.pitches[static_cast<size_t>(i)] + sel_tr.capo);
            } else {
                static const int kDefaultGtr[6] = {40, 45, 50, 55, 59, 64};
                chart.tuning.push_back(kDefaultGtr[i]);
            }
        }
    } else {
        chart.tuning = is_bass ? std::vector<int>{40, 45, 50, 55}
                               : std::vector<int>{40, 45, 50, 55, 59, 64};
    }
    if (is_bass && !chart.tuning.empty() && chart.tuning[0] < 34) {
        for (int& p : chart.tuning) p += 12;
    }

    double accum_beat = 0.0;
    bool key_set = false;
    bool bpb_set = false;

    std::array<int, 7> last_event_on_string;
    last_event_on_string.fill(-1);
    std::array<bool, 7> pending_slide_on_string;
    pending_slide_on_string.fill(false);
    std::array<bool, 7> pending_legato_on_string;
    pending_legato_on_string.fill(false);

    for (pugi::xml_node mb : gpif.child("MasterBars").children("MasterBar")) {
        int num = 4;
        int den = 4;
        std::string tstr = trimCopy(mb.child_value("Time"));
        if (!tstr.empty()) {
            size_t slash = tstr.find('/');
            if (slash != std::string::npos) {
                num = std::max(1, std::atoi(tstr.substr(0, slash).c_str()));
                den = std::max(1, std::atoi(tstr.substr(slash + 1).c_str()));
            }
        }
        if (!bpb_set) {
            chart.beats_per_bar = std::clamp(num, 1, 16);
            bpb_set = true;
        }
        if (!key_set && mb.child("Key")) {
            int acc = mb.child("Key").child("AccidentalCount").text().as_int(0);
            std::string mode = lowerCopy(trimCopy(mb.child("Key").child_value("Mode")));
            chart.key = keyFromFifths(acc, mode == "minor");
            key_set = true;
        }

        if (pugi::xml_node sec = mb.child("Section")) {
            std::string stext = trimCopy(sec.child_value("Text"));
            std::string slet = trimCopy(sec.child_value("Letter"));
            std::string label = !stext.empty() ? stext : slet;
            if (!label.empty()) {
                if (!chart.sections.empty()) chart.sections.back().end_beat = accum_beat;
                chart.sections.push_back(RiffSection{label, accum_beat, accum_beat + 16.0});
            }
        }

        double bar_len = static_cast<double>(num) * (4.0 / static_cast<double>(den));
        std::vector<int> bar_ids = splitInts(mb.child_value("Bars"));
        if (sel_track_pos < static_cast<int>(bar_ids.size())) {
            int bar_id = bar_ids[static_cast<size_t>(sel_track_pos)];
            auto bv_it = bar_voices.find(bar_id);
            if (bv_it != bar_voices.end() && !bv_it->second.empty()) {
                int primary_voice = bv_it->second[0];
                auto vb_it = voice_beats.find(primary_voice);
                if (vb_it != voice_beats.end()) {
                    double beat_cursor = accum_beat;
                    for (int beat_id : vb_it->second) {
                        auto bt_it = beats_map.find(beat_id);
                        if (bt_it == beats_map.end()) continue;
                        const auto& xb = bt_it->second;
                        double dur = 1.0;
                        auto rh_it = rhythm_dur.find(xb.rhythm_ref);
                        if (rh_it != rhythm_dur.end()) dur = rh_it->second;

                        if (!xb.note_ids.empty()) {
                            RiffEvent ev;
                            ev.beat = beat_cursor;
                            ev.dur = std::max(0.0625, dur);
                            ev.frets.assign(static_cast<size_t>(chart.strings), -1);
                            ev.fingers.assign(static_cast<size_t>(chart.strings), 0);
                            if (xb.has_chord_str) {
                                ev.chord_name = xb.chord_str;
                            } else if (xb.chord_id >= 0) {
                                auto cn_it = sel_tr.chord_names.find(xb.chord_id);
                                if (cn_it != sel_tr.chord_names.end()) ev.chord_name = cn_it->second;
                            }

                            int active_notes = 0;
                            for (int nid : xb.note_ids) {
                                auto nt_it = notes_map.find(nid);
                                if (nt_it == notes_map.end()) continue;
                                const auto& xn = nt_it->second;
                                if (xn.string_idx < 0 || xn.string_idx >= chart.strings) continue;
                                size_t s = static_cast<size_t>(xn.string_idx);

                                if (xn.tie_dest) {
                                    int prev_idx = last_event_on_string[s];
                                    if (prev_idx >= 0 && prev_idx < static_cast<int>(chart.events.size())) {
                                        chart.events[static_cast<size_t>(prev_idx)].dur += ev.dur;
                                    }
                                    continue;
                                }

                                int fret = std::clamp(xn.fret, 0, 24);
                                ev.frets[s] = fret;
                                ev.fingers[s] = xn.finger;
                                ev.pitches.push_back(chart.tuning[s] + fret);
                                ++active_notes;

                                std::string tech = "normal";
                                if (xb.palm_mute || xn.palm_mute) tech = "palm_mute";
                                if (xb.vibrato || xn.vibrato) tech = "vibrato";
                                if (xn.harmonic) tech = "harmonic";

                                int prev_idx = last_event_on_string[s];
                                if (prev_idx >= 0 && prev_idx < static_cast<int>(chart.events.size())) {
                                    auto& prev_ev = chart.events[static_cast<size_t>(prev_idx)];
                                    int prev_fret = prev_ev.frets[s];
                                    if (pending_slide_on_string[s] && prev_fret >= 0) {
                                        prev_ev.tech = "slide";
                                        prev_ev.slide_to_fret = fret;
                                    } else if (pending_legato_on_string[s] && prev_fret >= 0) {
                                        tech = (fret >= prev_fret) ? "hammer_on" : "pull_off";
                                    }
                                }
                                pending_slide_on_string[s] = xn.slide;
                                pending_legato_on_string[s] = xn.legato_origin;

                                if (xn.bended && xn.bend_cents > 0) {
                                    tech = "bend";
                                    ev.bend_cents = std::max(ev.bend_cents, xn.bend_cents);
                                }
                                if (tech != "normal") ev.tech = tech;
                            }

                            if (active_notes > 0) {
                                ev.id = static_cast<int>(chart.events.size());
                                ev.is_chord = (active_notes >= 2);
                                int pushed_idx = static_cast<int>(chart.events.size());
                                for (int s = 0; s < chart.strings; ++s) {
                                    if (ev.frets[static_cast<size_t>(s)] >= 0) {
                                        last_event_on_string[static_cast<size_t>(s)] = pushed_idx;
                                    }
                                }
                                chart.events.push_back(std::move(ev));
                            }
                        }
                        beat_cursor += dur;
                    }
                }
            }
        }
        accum_beat += bar_len;
    }

    chart.start_beat = 0.0;
    chart.end_beat = std::max(accum_beat, static_cast<double>(chart.beats_per_bar));
    if (!chart.sections.empty()) {
        chart.sections.back().end_beat = chart.end_beat;
    } else {
        chart.sections.push_back(RiffSection{"Main Riff", 0.0, chart.end_beat});
    }

    assignErgonomicFingersAndNormalize(chart, opts.difficulty);
    out_chart = std::move(chart);
    return true;
}

bool GuitarProImporter::importMemory(const uint8_t* data,
                                     size_t len,
                                     RiffChart& out_chart,
                                     const GpImportOptions& opts,
                                     std::string* err) {
    if (!data || len < 8) {
        if (err) *err = "input buffer is empty or too short";
        return false;
    }

    // 1. PK ZIP archive (.gp / GP7 / GP8)
    if (len >= 4 && data[0] == 'P' && data[1] == 'K' && data[2] == 0x03 && data[3] == 0x04) {
        std::string xml;
        if (!extractGpifFromZipMemory(data, len, xml, err)) return false;
        return importGpifXml(xml, out_chart, opts, err);
    }

    // 2. GP6 BCFZ compressed container (.gpx)
    if (len >= 8 && std::memcmp(data, "BCFZ", 4) == 0) {
        std::vector<uint8_t> bcfs;
        if (!decompressBcfz(data, len, bcfs)) {
            if (err) *err = "failed to decompress GP6 BCFZ container";
            return false;
        }
        std::string xml;
        if (!extractGpifFromBcfs(bcfs.data(), bcfs.size(), xml)) {
            if (err) *err = "failed to locate score.gpif inside GP6 BCFS container";
            return false;
        }
        return importGpifXml(xml, out_chart, opts, err);
    }

    // 3. Uncompressed BCFS container (.gpx)
    if (len >= 8 && std::memcmp(data, "BCFS", 4) == 0) {
        std::string xml;
        if (!extractGpifFromBcfs(data, len, xml)) {
            if (err) *err = "failed to locate score.gpif inside BCFS image";
            return false;
        }
        return importGpifXml(xml, out_chart, opts, err);
    }

    // 4. Raw GPIF XML
    std::string_view head(reinterpret_cast<const char*>(data), std::min<size_t>(len, 256));
    if (head.find("<?xml") != std::string_view::npos || head.find("<GPIF") != std::string_view::npos) {
        return importGpifXml(std::string_view(reinterpret_cast<const char*>(data), len), out_chart, opts, err);
    }

    // 5. Binary Guitar Pro 3 / 4 / 5 ("FICHIER GUITAR PRO v3..5")
    if (len >= 31 && std::string_view(reinterpret_cast<const char*>(data + 1), 18) == "FICHIER GUITAR PRO") {
        return importGp3To5Binary(data, len, out_chart, opts, err);
    }

    if (err) *err = "unrecognized Guitar Pro file signature";
    return false;
}

bool GuitarProImporter::importFile(const std::string& path,
                                   RiffChart& out_chart,
                                   const GpImportOptions& opts,
                                   std::string* err) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f.good()) {
        if (err) *err = "failed to open Guitar Pro file: " + path;
        return false;
    }
    std::streamsize sz = f.tellg();
    if (sz <= 0 || sz > 128 * 1024 * 1024) {
        if (err) *err = "invalid Guitar Pro file size: " + path;
        return false;
    }
    f.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    if (!f.read(reinterpret_cast<char*>(buf.data()), sz)) {
        if (err) *err = "failed reading Guitar Pro file: " + path;
        return false;
    }
    return importMemory(buf.data(), buf.size(), out_chart, opts, err);
}

} // namespace nova_riff
