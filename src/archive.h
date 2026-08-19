#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace so2a {

struct EmbeddedSection {
    std::string name;
    std::vector<std::uint8_t> data;
};

std::vector<EmbeddedSection>
find_archive_sections(const std::filesystem::path &archive,
                      const std::string &section_prefix);
std::string read_archive_manifest(const std::filesystem::path &archive);
void extract_archive_blob(const std::filesystem::path &archive,
                          const std::filesystem::path *output);

} // namespace so2a
