#pragma once

#include "nova_riff_chart.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nova_riff {

struct GpImportOptions {
    // Optional override: "guitar", "bass", or "" (auto-detect from track tuning/name)
    std::string preferred_instrument;
    // Optional explicit 0-based track index (-1 = auto-select best guitar/bass track)
    int track_index = -1;
    // Initial Dynamic Difficulty (1..5)
    int difficulty = 5;
};

class GuitarProImporter {
public:
    // Auto-detects format from file contents/extension:
    // - .gp (GP7/GP8 ZIP archive containing Content/score.gpif XML)
    // - .gpx (GP6 BCFZ/BCFS container, ZIP, or raw GPIF XML)
    // - .gp3 / .gp4 / .gp5 (Guitar Pro 3, 4, 5 binary format)
    static bool importFile(const std::string& path,
                           RiffChart& out_chart,
                           const GpImportOptions& opts = {},
                           std::string* err = nullptr);

    // Direct in-memory buffer import (auto-detects PK ZIP, GPIF XML, BCFZ/BCFS, or FICHIER GUITAR PRO v3..5)
    static bool importMemory(const uint8_t* data,
                             size_t len,
                             RiffChart& out_chart,
                             const GpImportOptions& opts = {},
                             std::string* err = nullptr);

    // Direct GPIF XML string parser (exposed for unit tests & .gp/.gpx extraction)
    static bool importGpifXml(std::string_view xml_text,
                              RiffChart& out_chart,
                              const GpImportOptions& opts = {},
                              std::string* err = nullptr);
};

} // namespace nova_riff
