#include "util.h"

#include "error.h"

#include <cerrno>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <system_error>
#include <unistd.h>

namespace so2a {

std::vector<std::uint8_t> read_file(const std::filesystem::path &path) {
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    if (!stream) {
        throw Error("cannot open '" + path.string() + "': " +
                    std::strerror(errno));
    }
    const auto end = stream.tellg();
    if (end < 0) {
        throw Error("cannot determine size of '" + path.string() + "'");
    }
    const auto size = static_cast<std::uintmax_t>(end);
    if (size > static_cast<std::uintmax_t>(SIZE_MAX)) {
        throw Error("file is too large to process: '" + path.string() + "'");
    }
    std::vector<std::uint8_t> data(static_cast<std::size_t>(size));
    stream.seekg(0);
    if (!data.empty()) {
        stream.read(reinterpret_cast<char *>(data.data()),
                    static_cast<std::streamsize>(data.size()));
        if (!stream) {
            throw Error("failed to read '" + path.string() + "'");
        }
    }
    return data;
}

void write_file(const std::filesystem::path &path, std::string_view contents) {
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream) {
        throw Error("cannot create '" + path.string() + "': " +
                    std::strerror(errno));
    }
    stream.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    if (!stream) {
        throw Error("failed to write '" + path.string() + "'");
    }
}

void write_binary_file(const std::filesystem::path &path,
                       const std::vector<std::uint8_t> &contents) {
    write_file(path, std::string_view(
                         reinterpret_cast<const char *>(contents.data()),
                         contents.size()));
}

std::string hex_bytes(const std::uint8_t *data, std::size_t size) {
    std::ostringstream out;
    out << std::hex << std::setfill('0');
    for (std::size_t i = 0; i < size; ++i) {
        out << std::setw(2) << static_cast<unsigned>(data[i]);
    }
    return out.str();
}

std::string shell_display(const std::vector<std::string> &args) {
    std::ostringstream out;
    bool first = true;
    for (const auto &arg : args) {
        if (!first) {
            out << ' ';
        }
        first = false;
        out << '\'';
        for (char ch : arg) {
            if (ch == '\'') {
                out << "'\\''";
            } else {
                out << ch;
            }
        }
        out << '\'';
    }
    return out.str();
}

std::string c_string_literal(std::string_view value) {
    std::ostringstream out;
    out << '"';
    for (const unsigned char ch : value) {
        switch (ch) {
        case '\\': out << "\\\\"; break;
        case '"': out << "\\\""; break;
        case '\n': out << "\\n"; break;
        case '\r': out << "\\r"; break;
        case '\t': out << "\\t"; break;
        default:
            if (ch >= 0x20 && ch <= 0x7e) {
                out << static_cast<char>(ch);
            } else {
                out << '\\' << std::oct << std::setw(3) << std::setfill('0')
                    << static_cast<unsigned>(ch) << std::dec;
            }
        }
    }
    out << '"';
    return out.str();
}

std::string asm_string_literal(std::string_view value) {
    return c_string_literal(value);
}

bool safe_elf_name(std::string_view value) {
    if (value.empty()) {
        return false;
    }
    for (const unsigned char ch : value) {
        const bool allowed = (ch >= 'a' && ch <= 'z') ||
                             (ch >= 'A' && ch <= 'Z') ||
                             (ch >= '0' && ch <= '9') || ch == '_' ||
                             ch == '.' || ch == '$';
        if (!allowed) {
            return false;
        }
    }
    return true;
}

std::string replace_all(std::string value, std::string_view from,
                        std::string_view to) {
    if (from.empty()) {
        return value;
    }
    std::size_t position = 0;
    while ((position = value.find(from, position)) != std::string::npos) {
        value.replace(position, from.size(), to);
        position += to.size();
    }
    return value;
}

TempDir::TempDir(bool keep) : keep_(keep) {
    std::string pattern =
        (std::filesystem::temp_directory_path() / "so2a-XXXXXX").string();
    std::vector<char> writable(pattern.begin(), pattern.end());
    writable.push_back('\0');
    char *created = ::mkdtemp(writable.data());
    if (created == nullptr) {
        throw Error("cannot create temporary directory: " +
                    std::string(std::strerror(errno)));
    }
    path_ = created;
}

TempDir::~TempDir() {
    if (keep_ || path_.empty()) {
        return;
    }
    std::error_code ignored;
    std::filesystem::remove_all(path_, ignored);
}

} // namespace so2a
