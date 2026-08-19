#include "archive.h"
#include "elf_file.h"
#include "error.h"
#include "generator.h"
#include "util.h"

#include <cstdlib>
#include <elf.h>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kVersion = "so2a 0.1.0";

void print_help(std::ostream &out) {
    out << R"HELP(Usage:
  so2a [options] SHARED_OBJECT -o ARCHIVE
  so2a inspect SHARED_OBJECT_OR_ARCHIVE
  so2a extract ARCHIVE [-o SHARED_OBJECT]

Create a static archive that embeds an x86-64 glibc ELF shared object and
exports ABI-transparent function trampolines into the memory-loaded original.

Conversion options:
  -o, --output PATH                  Output archive (required)
  -v, --verbose                      Show decisions and build commands
  --allow-unsupported-data-symbols  Omit public STT_OBJECT exports explicitly
  --treat-symbol-as-function NAME    Proxy a named STT_NOTYPE export
  --exclude-symbol NAME              Omit a named export explicitly
  --cc PATH                          C compiler driver (default: cc)
  --ld PATH                          relocatable linker (default: ld)
  --ar PATH                          deterministic archiver (default: ar)
  --keep-temp                        Keep generated build sources and objects
  -h, --help                         Show this help
  --version                          Show the version

Runtime callers normally link with -ldl. Set SO2A_DEBUG=1 for loader traces.
)HELP";
}

std::string option_value(int &index, int argc, char **argv,
                         const std::string &option) {
    if (index + 1 >= argc) {
        throw so2a::Error("option '" + option + "' requires an argument");
    }
    ++index;
    return argv[index];
}

bool is_archive(const std::filesystem::path &path) {
    const auto bytes = so2a::read_file(path);
    constexpr std::string_view magic = "!<arch>\n";
    return bytes.size() >= magic.size() &&
           std::string_view(reinterpret_cast<const char *>(bytes.data()),
                            magic.size()) == magic;
}

void print_report(const so2a::ElfReport &report, bool include_symbols) {
    const auto proxies = so2a::proxy_symbols(report);
    const auto unsupported = so2a::unsupported_symbols(report);
    std::cout << "File: " << report.path << '\n'
              << "Format: ELF64 little-endian x86-64 ET_DYN\n"
              << "Size: " << report.file_size << " bytes\n"
              << "SHA-256: " << report.sha256 << '\n'
              << "Build ID: "
              << (report.build_id.empty() ? "(none)" : report.build_id) << '\n'
              << "SONAME: " << (report.soname.empty() ? "(none)" : report.soname)
              << '\n'
              << "Program headers: " << report.program_header_count << '\n'
              << "Sections: " << report.section_count << '\n'
              << "RPATH: " << (report.rpath.empty() ? "(none)" : report.rpath)
              << '\n'
              << "RUNPATH: "
              << (report.runpath.empty() ? "(none)" : report.runpath) << '\n'
              << "Dynamic flags: 0x" << std::hex << report.dynamic_flags
              << ", flags_1: 0x" << report.dynamic_flags_1 << std::dec << '\n'
              << "TLS segment: " << (report.has_tls_segment ? "yes" : "no")
              << '\n'
              << "Constructors: "
              << ((report.has_init || report.has_init_array) ? "yes" : "no")
              << ", destructors: "
              << ((report.has_fini || report.has_fini_array) ? "yes" : "no")
              << '\n'
              << "GNU property note: "
              << (report.has_gnu_property ? "yes" : "no") << '\n';
    std::cout << "DT_NEEDED:";
    if (report.needed.empty()) {
        std::cout << " (none)\n";
    } else {
        std::cout << '\n';
        for (const auto &dependency : report.needed) {
            std::cout << "  " << dependency << '\n';
        }
    }
    std::cout << "Compatibility:\n"
              << "  x86-64 function exports: SUPPORTED (" << proxies.size()
              << " proxies)\n"
              << "  GNU symbol versions: SUPPORTED\n"
              << "  GNU IFUNC: EXPERIMENTAL\n"
              << "  exported STT_OBJECT/STT_TLS: UNSUPPORTED ("
              << unsupported.size() << " blocking symbols)\n"
              << "  glibc PIE/non-PIE executable: SUPPORTED\n"
              << "  fully static, musl, non-x86-64: UNSUPPORTED\n";
    for (const auto &warning : report.warnings) {
        std::cout << "Warning: " << warning << '\n';
    }
    if (!include_symbols) {
        return;
    }
    std::cout << "Symbols:\n";
    for (const auto &symbol : report.symbols) {
        std::cout << "  " << so2a::symbol_display_name(symbol)
                  << ": type=" << so2a::symbol_type_name(symbol.type)
                  << " binding=" << so2a::symbol_binding_name(symbol.binding)
                  << " visibility="
                  << so2a::symbol_visibility_name(symbol.visibility)
                  << " action=" << so2a::symbol_action_name(symbol.action)
                  << "\n    " << symbol.reason << '\n';
    }
}

int inspect_command(int argc, char **argv) {
    if (argc != 3) {
        throw so2a::Error("usage: so2a inspect SHARED_OBJECT_OR_ARCHIVE");
    }
    const std::filesystem::path path = argv[2];
    if (is_archive(path)) {
        std::cout << so2a::read_archive_manifest(path);
        return 0;
    }
    auto report = so2a::parse_elf(path);
    so2a::analyze_symbols(report, {});
    print_report(report, true);
    return 0;
}

int extract_command(int argc, char **argv) {
    std::filesystem::path archive;
    std::filesystem::path output;
    for (int i = 2; i < argc; ++i) {
        const std::string argument = argv[i];
        if (argument == "-o" || argument == "--output") {
            output = option_value(i, argc, argv, argument);
        } else if (!argument.empty() && argument[0] == '-') {
            throw so2a::Error("unknown extract option: '" + argument + "'");
        } else if (archive.empty()) {
            archive = argument;
        } else {
            throw so2a::Error("extract accepts exactly one archive");
        }
    }
    if (archive.empty()) {
        throw so2a::Error("usage: so2a extract ARCHIVE [-o SHARED_OBJECT]");
    }
    so2a::extract_archive_blob(archive, output.empty() ? nullptr : &output);
    return 0;
}

int generate_command(int argc, char **argv) {
    so2a::GeneratorOptions options;
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        if (argument == "-o" || argument == "--output") {
            options.output = option_value(i, argc, argv, argument);
        } else if (argument == "-v" || argument == "--verbose") {
            options.verbose = true;
        } else if (argument == "--allow-unsupported-data-symbols") {
            options.analysis.allow_unsupported_data_symbols = true;
        } else if (argument == "--treat-symbol-as-function") {
            options.analysis.treat_as_function.insert(
                option_value(i, argc, argv, argument));
        } else if (argument == "--exclude-symbol") {
            options.analysis.exclude_symbols.insert(
                option_value(i, argc, argv, argument));
        } else if (argument == "--cc") {
            options.compiler = option_value(i, argc, argv, argument);
        } else if (argument == "--ld") {
            options.linker = option_value(i, argc, argv, argument);
        } else if (argument == "--ar") {
            options.archiver = option_value(i, argc, argv, argument);
        } else if (argument == "--keep-temp") {
            options.keep_temporary = true;
        } else if (argument == "-h" || argument == "--help") {
            print_help(std::cout);
            return 0;
        } else if (argument == "--version") {
            std::cout << kVersion << '\n';
            return 0;
        } else if (!argument.empty() && argument[0] == '-') {
            throw so2a::Error("unknown option: '" + argument + "'");
        } else if (options.input.empty()) {
            options.input = argument;
        } else {
            throw so2a::Error("exactly one input shared object is required");
        }
    }
    if (options.input.empty() || options.output.empty()) {
        throw so2a::Error("usage: so2a [options] SHARED_OBJECT -o ARCHIVE");
    }
    const auto result = so2a::generate_archive(options);
    for (const auto &warning : result.report.warnings) {
        std::cerr << "so2a: warning: " << warning << '\n';
    }
    if (options.verbose) {
        print_report(result.report, true);
        std::cout << "Archive: " << options.output << '\n'
                  << "Internal ID: " << result.internal_id << '\n'
                  << "Force-load symbol: " << result.force_load_symbol << '\n';
    }
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    try {
        if (argc == 1) {
            print_help(std::cerr);
            return 2;
        }
        const std::string command = argv[1];
        if (command == "inspect") {
            return inspect_command(argc, argv);
        }
        if (command == "extract") {
            return extract_command(argc, argv);
        }
        if (command == "-h" || command == "--help") {
            print_help(std::cout);
            return 0;
        }
        if (command == "--version") {
            std::cout << kVersion << '\n';
            return 0;
        }
        return generate_command(argc, argv);
    } catch (const so2a::Error &error) {
        std::cerr << "so2a: error: " << error.what() << '\n';
        return 1;
    } catch (const std::exception &error) {
        std::cerr << "so2a: internal error: " << error.what() << '\n';
        return 1;
    }
}
