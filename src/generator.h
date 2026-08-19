#pragma once

#include "elf_file.h"

#include <filesystem>
#include <string>

namespace so2a {

struct GeneratorOptions {
    std::filesystem::path input;
    std::filesystem::path output;
    std::string compiler = "cc";
    std::string linker = "ld";
    std::string archiver = "ar";
    bool verbose = false;
    bool keep_temporary = false;
    AnalyzeOptions analysis;
};

struct GenerationResult {
    ElfReport report;
    std::string internal_id;
    std::string force_load_symbol;
    std::size_t proxy_count = 0;
};

GenerationResult generate_archive(const GeneratorOptions &options);
std::string make_manifest(const ElfReport &report, const std::string &internal_id,
                          const std::string &force_load_symbol);

} // namespace so2a
