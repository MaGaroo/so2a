#include "elf_file.h"

#include "error.h"
#include "sha256.h"
#include "util.h"

#include <algorithm>
#include <cstring>
#include <elf.h>
#include <limits>
#include <map>
#include <sstream>
#include <string_view>

#ifndef STT_GNU_IFUNC
#define STT_GNU_IFUNC 10
#endif

namespace so2a {
namespace {

template <typename T>
T object_at(const std::vector<std::uint8_t> &data, std::uint64_t offset,
            std::string_view description) {
    if (offset > data.size() || sizeof(T) > data.size() - offset) {
        throw Error("malformed ELF: " + std::string(description) +
                    " lies outside the file");
    }
    T value{};
    std::memcpy(&value, data.data() + offset, sizeof(value));
    return value;
}

void require_range(const std::vector<std::uint8_t> &data, std::uint64_t offset,
                   std::uint64_t size, std::string_view description) {
    if (offset > data.size() || size > data.size() - offset) {
        throw Error("malformed ELF: " + std::string(description) +
                    " lies outside the file");
    }
}

std::uint64_t checked_table_offset(std::uint64_t base, std::uint64_t index,
                                   std::uint64_t entry_size,
                                   std::string_view description) {
    if (entry_size != 0 && index >
                               (std::numeric_limits<std::uint64_t>::max() - base) /
                                   entry_size) {
        throw Error("malformed ELF: overflow locating " +
                    std::string(description));
    }
    return base + index * entry_size;
}

std::string string_at(const std::vector<std::uint8_t> &data,
                      const Elf64_Shdr &strings, std::uint64_t offset,
                      std::string_view description) {
    if (offset >= strings.sh_size) {
        throw Error("malformed ELF: invalid string offset for " +
                    std::string(description));
    }
    require_range(data, strings.sh_offset, strings.sh_size, "string table");
    const char *begin = reinterpret_cast<const char *>(
        data.data() + strings.sh_offset + offset);
    const auto available = static_cast<std::size_t>(strings.sh_size - offset);
    const void *end = std::memchr(begin, '\0', available);
    if (end == nullptr) {
        throw Error("malformed ELF: unterminated string for " +
                    std::string(description));
    }
    return std::string(begin, static_cast<const char *>(end));
}

std::map<std::uint16_t, std::string>
parse_version_definitions(const std::vector<std::uint8_t> &data,
                          const std::vector<Elf64_Shdr> &sections,
                          const Elf64_Shdr &section) {
    std::map<std::uint16_t, std::string> versions;
    if (section.sh_link >= sections.size()) {
        throw Error("malformed ELF: GNU version-definition string table is invalid");
    }
    const auto &strings = sections[section.sh_link];
    require_range(data, section.sh_offset, section.sh_size,
                  "GNU version definitions");
    std::uint64_t cursor = 0;
    std::size_t seen = 0;
    while (cursor < section.sh_size) {
        if (section.sh_size - cursor < sizeof(Elf64_Verdef)) {
            throw Error("malformed ELF: truncated GNU version definition");
        }
        if (++seen > section.sh_size / sizeof(Elf64_Verdef) + 1) {
            throw Error("malformed ELF: cyclic GNU version definitions");
        }
        const auto definition = object_at<Elf64_Verdef>(
            data, section.sh_offset + cursor, "GNU version definition");
        if (definition.vd_version != VER_DEF_CURRENT) {
            throw Error("malformed ELF: unsupported GNU version-definition format");
        }
        if (definition.vd_cnt == 0 || definition.vd_aux == 0) {
            throw Error("malformed ELF: GNU version definition has no name");
        }
        if (definition.vd_aux > section.sh_size - cursor ||
            sizeof(Elf64_Verdaux) >
                section.sh_size - cursor - definition.vd_aux) {
            throw Error("malformed ELF: GNU version auxiliary entry is invalid");
        }
        const auto auxiliary = object_at<Elf64_Verdaux>(
            data, section.sh_offset + cursor + definition.vd_aux,
            "GNU version name");
        versions[static_cast<std::uint16_t>(definition.vd_ndx & 0x7fffU)] =
            string_at(data, strings, auxiliary.vda_name, "GNU version name");
        if (definition.vd_next == 0) {
            break;
        }
        if (definition.vd_next > section.sh_size - cursor) {
            throw Error("malformed ELF: GNU version-definition chain is invalid");
        }
        cursor += definition.vd_next;
    }
    return versions;
}

std::string parse_build_id(const std::vector<std::uint8_t> &data,
                           const std::vector<Elf64_Shdr> &sections) {
    for (const auto &section : sections) {
        if (section.sh_type != SHT_NOTE || section.sh_size == 0) {
            continue;
        }
        require_range(data, section.sh_offset, section.sh_size, "note section");
        std::uint64_t cursor = 0;
        while (section.sh_size - cursor >= sizeof(Elf64_Nhdr)) {
            const auto note = object_at<Elf64_Nhdr>(
                data, section.sh_offset + cursor, "ELF note header");
            cursor += sizeof(Elf64_Nhdr);
            const auto align4 = [](std::uint64_t value) {
                return (value + 3U) & ~std::uint64_t{3U};
            };
            const std::uint64_t name_size = align4(note.n_namesz);
            const std::uint64_t desc_size = align4(note.n_descsz);
            if (name_size > section.sh_size - cursor) {
                throw Error("malformed ELF: note name lies outside its section");
            }
            const std::uint64_t name_offset = cursor;
            cursor += name_size;
            if (desc_size > section.sh_size - cursor) {
                throw Error("malformed ELF: note payload lies outside its section");
            }
            const std::uint64_t desc_offset = cursor;
            cursor += desc_size;
            if (note.n_type == NT_GNU_BUILD_ID && note.n_namesz >= 3 &&
                std::memcmp(data.data() + section.sh_offset + name_offset, "GNU",
                            3) == 0) {
                return hex_bytes(data.data() + section.sh_offset + desc_offset,
                                 note.n_descsz);
            }
        }
    }
    return {};
}

bool symbol_selected(const std::set<std::string> &names,
                     const DynamicSymbol &symbol) {
    return names.count(symbol.name) != 0 ||
           names.count(symbol_display_name(symbol)) != 0;
}

} // namespace

ElfReport parse_elf(const std::filesystem::path &path) {
    const auto data = read_file(path);
    if (data.size() < EI_NIDENT) {
        throw Error("'" + path.string() + "' is too small to be an ELF file");
    }
    if (std::memcmp(data.data(), ELFMAG, SELFMAG) != 0) {
        throw Error("'" + path.string() + "' is not an ELF file");
    }
    if (data[EI_CLASS] != ELFCLASS64) {
        throw Error("unsupported ELF class in '" + path.string() +
                    "': so2a currently supports only ELF64");
    }
    if (data[EI_DATA] != ELFDATA2LSB) {
        throw Error("unsupported ELF byte order in '" + path.string() +
                    "': so2a currently supports only little-endian ELF");
    }
    if (data[EI_VERSION] != EV_CURRENT) {
        throw Error("malformed ELF: invalid identification version");
    }
    const auto header = object_at<Elf64_Ehdr>(data, 0, "ELF header");
    if (header.e_ehsize != sizeof(Elf64_Ehdr)) {
        throw Error("malformed ELF: unexpected ELF header size");
    }
    if (header.e_machine != EM_X86_64) {
        throw Error("unsupported ELF machine in '" + path.string() +
                    "': expected x86-64 (EM_X86_64), found e_machine=" +
                    std::to_string(header.e_machine));
    }
    if (header.e_type != ET_DYN) {
        throw Error("unsupported ELF type in '" + path.string() +
                    "': expected an ET_DYN shared object");
    }

    Elf64_Shdr section_zero{};
    if (header.e_shoff != 0) {
        if (header.e_shentsize != sizeof(Elf64_Shdr)) {
            throw Error("malformed ELF: unexpected section-header entry size");
        }
        section_zero = object_at<Elf64_Shdr>(data, header.e_shoff,
                                             "section header zero");
    }
    std::uint64_t section_count = header.e_shnum;
    if (section_count == 0 && header.e_shoff != 0) {
        section_count = section_zero.sh_size;
    }
    if (section_count == 0) {
        throw Error("unsupported ELF: section headers are required to analyze .dynsym");
    }
    if (section_count > data.size() / sizeof(Elf64_Shdr)) {
        throw Error("malformed ELF: unreasonable section-header count");
    }
    std::vector<Elf64_Shdr> sections;
    sections.reserve(static_cast<std::size_t>(section_count));
    for (std::uint64_t i = 0; i < section_count; ++i) {
        sections.push_back(object_at<Elf64_Shdr>(
            data,
            checked_table_offset(header.e_shoff, i, header.e_shentsize,
                                 "section header"),
            "section header"));
        if (sections.back().sh_type != SHT_NOBITS) {
            require_range(data, sections.back().sh_offset, sections.back().sh_size,
                          "section contents");
        }
    }

    std::uint64_t program_count = header.e_phnum;
    if (program_count == PN_XNUM) {
        program_count = section_zero.sh_info;
    }
    bool has_tls = false;
    bool has_gnu_property = false;
    if (program_count != 0) {
        if (header.e_phentsize != sizeof(Elf64_Phdr)) {
            throw Error("malformed ELF: unexpected program-header entry size");
        }
        if (program_count > data.size() / sizeof(Elf64_Phdr)) {
            throw Error("malformed ELF: unreasonable program-header count");
        }
        for (std::uint64_t i = 0; i < program_count; ++i) {
            const auto program = object_at<Elf64_Phdr>(
                data,
                checked_table_offset(header.e_phoff, i, header.e_phentsize,
                                     "program header"),
                "program header");
            require_range(data, program.p_offset, program.p_filesz,
                          "program segment");
            if (program.p_filesz > program.p_memsz) {
                throw Error("malformed ELF: program segment file size exceeds memory size");
            }
            has_tls = has_tls || program.p_type == PT_TLS;
#ifdef PT_GNU_PROPERTY
            has_gnu_property = has_gnu_property || program.p_type == PT_GNU_PROPERTY;
#endif
        }
    }

    std::uint64_t shstr_index = header.e_shstrndx;
    if (shstr_index == SHN_XINDEX) {
        shstr_index = section_zero.sh_link;
    }
    if (shstr_index >= sections.size()) {
        throw Error("malformed ELF: invalid section-name string table");
    }
    const auto &section_names = sections[shstr_index];

    const Elf64_Shdr *dynsym = nullptr;
    const Elf64_Shdr *versym = nullptr;
    const Elf64_Shdr *verdef = nullptr;
    const Elf64_Shdr *dynamic = nullptr;
    for (const auto &section : sections) {
        const auto name = string_at(data, section_names, section.sh_name,
                                    "section name");
        if (section.sh_type == SHT_DYNSYM && dynsym == nullptr) {
            dynsym = &section;
        } else if (section.sh_type == SHT_GNU_versym && versym == nullptr) {
            versym = &section;
        } else if (section.sh_type == SHT_GNU_verdef && verdef == nullptr) {
            verdef = &section;
        } else if (section.sh_type == SHT_DYNAMIC && dynamic == nullptr) {
            dynamic = &section;
        }
        if (name == ".note.gnu.property") {
            has_gnu_property = true;
        }
    }
    if (dynsym == nullptr) {
        throw Error("unsupported ELF: no dynamic symbol table (.dynsym) was found");
    }
    if (dynsym->sh_link >= sections.size() ||
        dynsym->sh_entsize != sizeof(Elf64_Sym) ||
        dynsym->sh_size % sizeof(Elf64_Sym) != 0) {
        throw Error("malformed ELF: invalid dynamic symbol table");
    }
    const auto &dynstr = sections[dynsym->sh_link];
    if (dynstr.sh_type != SHT_STRTAB) {
        throw Error("malformed ELF: .dynsym does not reference a string table");
    }

    std::map<std::uint16_t, std::string> versions;
    if (verdef != nullptr) {
        versions = parse_version_definitions(data, sections, *verdef);
    }
    const auto symbol_count = dynsym->sh_size / sizeof(Elf64_Sym);
    if (versym != nullptr && versym->sh_size < symbol_count * sizeof(Elf64_Half)) {
        throw Error("malformed ELF: GNU version-symbol table is too short");
    }

    ElfReport report;
    report.path = path;
    report.file_size = data.size();
    report.sha256 = sha256_hex(data);
    report.build_id = parse_build_id(data, sections);
    report.elf_class = data[EI_CLASS];
    report.encoding = data[EI_DATA];
    report.type = header.e_type;
    report.machine = header.e_machine;
    report.program_header_count = static_cast<std::size_t>(program_count);
    report.section_count = sections.size();
    report.has_tls_segment = has_tls;
    report.has_gnu_property = has_gnu_property;
    report.symbols.reserve(static_cast<std::size_t>(symbol_count));
    for (std::uint64_t i = 0; i < symbol_count; ++i) {
        const auto raw = object_at<Elf64_Sym>(
            data, dynsym->sh_offset + i * sizeof(Elf64_Sym),
            "dynamic symbol");
        DynamicSymbol symbol;
        symbol.index = static_cast<std::size_t>(i);
        symbol.name = string_at(data, dynstr, raw.st_name, "dynamic symbol name");
        symbol.binding = ELF64_ST_BIND(raw.st_info);
        symbol.type = ELF64_ST_TYPE(raw.st_info);
        symbol.visibility = ELF64_ST_VISIBILITY(raw.st_other);
        symbol.section_index = raw.st_shndx;
        symbol.value = raw.st_value;
        symbol.size = raw.st_size;
        if (raw.st_shndx == SHN_XINDEX) {
            throw Error("unsupported ELF: extended dynamic-symbol section indices are not supported");
        }
        if (versym != nullptr) {
            const auto raw_version = object_at<Elf64_Half>(
                data, versym->sh_offset + i * sizeof(Elf64_Half),
                "GNU symbol version");
            const auto version_index =
                static_cast<std::uint16_t>(raw_version & 0x7fffU);
            symbol.version_default = (raw_version & 0x8000U) == 0;
            if (version_index > 1) {
                const auto found = versions.find(version_index);
                if (found == versions.end() && raw.st_shndx != SHN_UNDEF) {
                    throw Error("malformed ELF: defined symbol '" + symbol.name +
                                "' refers to an unknown GNU version index");
                }
                if (found != versions.end()) {
                    symbol.version = found->second;
                }
            }
        }
        report.symbols.push_back(std::move(symbol));
    }

    if (dynamic != nullptr) {
        if (dynamic->sh_link >= sections.size() ||
            dynamic->sh_entsize != sizeof(Elf64_Dyn) ||
            dynamic->sh_size % sizeof(Elf64_Dyn) != 0) {
            throw Error("malformed ELF: invalid dynamic section");
        }
        const auto &strings = sections[dynamic->sh_link];
        const auto count = dynamic->sh_size / sizeof(Elf64_Dyn);
        for (std::uint64_t i = 0; i < count; ++i) {
            const auto entry = object_at<Elf64_Dyn>(
                data, dynamic->sh_offset + i * sizeof(Elf64_Dyn),
                "dynamic entry");
            switch (entry.d_tag) {
            case DT_NEEDED:
                report.needed.push_back(string_at(data, strings, entry.d_un.d_val,
                                                  "DT_NEEDED"));
                break;
            case DT_SONAME:
                report.soname = string_at(data, strings, entry.d_un.d_val,
                                          "DT_SONAME");
                break;
            case DT_RPATH:
                report.rpath = string_at(data, strings, entry.d_un.d_val,
                                         "DT_RPATH");
                break;
            case DT_RUNPATH:
                report.runpath = string_at(data, strings, entry.d_un.d_val,
                                           "DT_RUNPATH");
                break;
            case DT_FLAGS: report.dynamic_flags = entry.d_un.d_val; break;
            case DT_FLAGS_1: report.dynamic_flags_1 = entry.d_un.d_val; break;
            case DT_INIT: report.has_init = entry.d_un.d_ptr != 0; break;
            case DT_FINI: report.has_fini = entry.d_un.d_ptr != 0; break;
            case DT_INIT_ARRAY: report.has_init_array = entry.d_un.d_ptr != 0; break;
            case DT_FINI_ARRAY: report.has_fini_array = entry.d_un.d_ptr != 0; break;
            default: break;
            }
        }
    }
    report.origin_search_path = report.rpath.find("$ORIGIN") != std::string::npos ||
                                report.runpath.find("$ORIGIN") != std::string::npos ||
                                report.rpath.find("${ORIGIN}") != std::string::npos ||
                                report.runpath.find("${ORIGIN}") != std::string::npos;
    if (report.origin_search_path) {
        report.warnings.push_back(
            "DT_RPATH/DT_RUNPATH contains $ORIGIN; loading from /proc/self/fd/N "
            "changes its origin directory");
    }
    return report;
}

void analyze_symbols(ElfReport &report, const AnalyzeOptions &options) {
    bool saw_ifunc = false;
    bool saw_protected = false;
    for (auto &symbol : report.symbols) {
        symbol.forced_function = symbol_selected(options.treat_as_function, symbol);
        if (symbol.index == 0 || symbol.name.empty()) {
            symbol.action = SymbolAction::IgnoreLocal;
            symbol.reason = "reserved or unnamed dynamic symbol";
        } else if (symbol_selected(options.exclude_symbols, symbol)) {
            symbol.action = SymbolAction::IgnoreExcluded;
            symbol.reason = "excluded by command-line override";
        } else if (symbol.section_index == SHN_UNDEF) {
            symbol.action = SymbolAction::IgnoreUndefined;
            symbol.reason = "undefined dependency, not an implementation export";
        } else if (symbol.binding != STB_GLOBAL && symbol.binding != STB_WEAK) {
            symbol.action = SymbolAction::IgnoreLocal;
            symbol.reason = "symbol binding is not GLOBAL or WEAK";
        } else if (symbol.visibility == STV_HIDDEN ||
                   symbol.visibility == STV_INTERNAL) {
            symbol.action = SymbolAction::IgnoreVisibility;
            symbol.reason = "HIDDEN or INTERNAL symbol is not externally usable";
        } else if (symbol.type == STT_OBJECT && symbol.section_index == SHN_ABS &&
                   !symbol.version.empty() && symbol.name == symbol.version) {
            symbol.action = SymbolAction::IgnoreLocal;
            symbol.reason = "absolute GNU version-definition marker, not data storage";
        } else if (symbol.type == STT_FUNC || symbol.type == STT_GNU_IFUNC ||
                   symbol.forced_function) {
            if (!safe_elf_name(symbol.name) ||
                (!symbol.version.empty() && !safe_elf_name(symbol.version))) {
                symbol.action = SymbolAction::Unsupported;
                symbol.reason = "symbol or version name cannot be represented safely in generated assembly";
            } else {
                symbol.action = SymbolAction::Trampoline;
                if (symbol.type == STT_GNU_IFUNC) {
                    symbol.reason = "GNU IFUNC resolved eagerly with dlsym/dlvsym (experimental)";
                    saw_ifunc = true;
                } else if (symbol.visibility == STV_PROTECTED) {
                    symbol.reason = "protected export proxied with known interposition differences";
                    saw_protected = true;
                } else if (symbol.forced_function) {
                    symbol.reason = "treated as a function by command-line override";
                } else {
                    symbol.reason = "supported x86-64 function export";
                }
            }
        } else if (symbol.type == STT_OBJECT) {
            if (options.allow_unsupported_data_symbols) {
                symbol.action = SymbolAction::IgnoreExcluded;
                symbol.reason = "unsupported data export omitted by explicit override";
            } else {
                symbol.action = SymbolAction::Unsupported;
                symbol.reason = "exported data cannot preserve shared storage semantics";
            }
        } else if (symbol.type == STT_TLS) {
            symbol.action = SymbolAction::Unsupported;
            symbol.reason = "TLS exports require TLS-specific ABI relocations";
        } else if (symbol.type == STT_NOTYPE) {
            symbol.action = SymbolAction::Unsupported;
            symbol.reason = "STT_NOTYPE cannot safely be assumed to be a function";
        } else {
            symbol.action = SymbolAction::Unsupported;
            symbol.reason = "unsupported public dynamic symbol type";
        }
    }
    const auto add_warning = [&](const std::string &warning) {
        if (std::find(report.warnings.begin(), report.warnings.end(), warning) ==
            report.warnings.end()) {
            report.warnings.push_back(warning);
        }
    };
    if (saw_ifunc) {
        add_warning("GNU IFUNC proxying is experimental; the resolver runs once during early initialization");
    }
    if (saw_protected) {
        add_warning("protected function exports have known symbol-preemption differences when proxied");
    }
}

std::vector<const DynamicSymbol *> proxy_symbols(const ElfReport &report) {
    std::vector<const DynamicSymbol *> result;
    for (const auto &symbol : report.symbols) {
        if (symbol.action == SymbolAction::Trampoline) {
            result.push_back(&symbol);
        }
    }
    return result;
}

std::vector<const DynamicSymbol *> unsupported_symbols(const ElfReport &report) {
    std::vector<const DynamicSymbol *> result;
    for (const auto &symbol : report.symbols) {
        if (symbol.action == SymbolAction::Unsupported) {
            result.push_back(&symbol);
        }
    }
    return result;
}

std::string symbol_type_name(std::uint8_t value) {
    switch (value) {
    case STT_NOTYPE: return "NOTYPE";
    case STT_OBJECT: return "OBJECT";
    case STT_FUNC: return "FUNC";
    case STT_SECTION: return "SECTION";
    case STT_FILE: return "FILE";
    case STT_COMMON: return "COMMON";
    case STT_TLS: return "TLS";
    case STT_GNU_IFUNC: return "GNU_IFUNC";
    default: return "TYPE(" + std::to_string(value) + ")";
    }
}

std::string symbol_binding_name(std::uint8_t value) {
    switch (value) {
    case STB_LOCAL: return "LOCAL";
    case STB_GLOBAL: return "GLOBAL";
    case STB_WEAK: return "WEAK";
    default: return "BIND(" + std::to_string(value) + ")";
    }
}

std::string symbol_visibility_name(std::uint8_t value) {
    switch (value) {
    case STV_DEFAULT: return "DEFAULT";
    case STV_INTERNAL: return "INTERNAL";
    case STV_HIDDEN: return "HIDDEN";
    case STV_PROTECTED: return "PROTECTED";
    default: return "VIS(" + std::to_string(value) + ")";
    }
}

std::string symbol_action_name(SymbolAction value) {
    switch (value) {
    case SymbolAction::Trampoline: return "trampoline";
    case SymbolAction::IgnoreUndefined: return "ignore-undefined";
    case SymbolAction::IgnoreLocal: return "ignore-local";
    case SymbolAction::IgnoreVisibility: return "ignore-visibility";
    case SymbolAction::IgnoreExcluded: return "ignore-explicit";
    case SymbolAction::Unsupported: return "unsupported";
    }
    return "unknown";
}

std::string symbol_display_name(const DynamicSymbol &symbol) {
    if (symbol.version.empty()) {
        return symbol.name;
    }
    return symbol.name + (symbol.version_default ? "@@" : "@") + symbol.version;
}

} // namespace so2a
