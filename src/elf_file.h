#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace so2a {

enum class SymbolAction {
    Trampoline,
    IgnoreUndefined,
    IgnoreLocal,
    IgnoreVisibility,
    IgnoreExcluded,
    Unsupported,
};

struct DynamicSymbol {
    std::size_t index = 0;
    std::string name;
    std::string version;
    bool version_default = false;
    std::uint8_t binding = 0;
    std::uint8_t type = 0;
    std::uint8_t visibility = 0;
    std::uint16_t section_index = 0;
    std::uint64_t value = 0;
    std::uint64_t size = 0;
    SymbolAction action = SymbolAction::Unsupported;
    std::string reason;
    bool forced_function = false;
};

struct ElfReport {
    std::filesystem::path path;
    std::size_t file_size = 0;
    std::string sha256;
    std::string build_id;
    std::uint8_t elf_class = 0;
    std::uint8_t encoding = 0;
    std::uint16_t type = 0;
    std::uint16_t machine = 0;
    std::size_t program_header_count = 0;
    std::size_t section_count = 0;
    std::string soname;
    std::vector<std::string> needed;
    std::string rpath;
    std::string runpath;
    std::uint64_t dynamic_flags = 0;
    std::uint64_t dynamic_flags_1 = 0;
    bool has_tls_segment = false;
    bool has_init = false;
    bool has_fini = false;
    bool has_init_array = false;
    bool has_fini_array = false;
    bool has_gnu_property = false;
    bool origin_search_path = false;
    std::vector<DynamicSymbol> symbols;
    std::vector<std::string> warnings;
};

struct AnalyzeOptions {
    bool allow_unsupported_data_symbols = false;
    std::set<std::string> treat_as_function;
    std::set<std::string> exclude_symbols;
};

ElfReport parse_elf(const std::filesystem::path &path);
void analyze_symbols(ElfReport &report, const AnalyzeOptions &options);
std::vector<const DynamicSymbol *> proxy_symbols(const ElfReport &report);
std::vector<const DynamicSymbol *> unsupported_symbols(const ElfReport &report);

std::string symbol_type_name(std::uint8_t value);
std::string symbol_binding_name(std::uint8_t value);
std::string symbol_visibility_name(std::uint8_t value);
std::string symbol_action_name(SymbolAction value);
std::string symbol_display_name(const DynamicSymbol &symbol);

} // namespace so2a
