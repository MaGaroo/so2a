#include "archive.h"

#include "error.h"
#include "util.h"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <elf.h>
#include <iostream>
#include <limits>
#include <string_view>

namespace so2a {
namespace {

template <typename T>
T object_at(const std::uint8_t *data, std::size_t size, std::size_t offset,
            std::string_view description) {
    if (offset > size || sizeof(T) > size - offset) {
        throw Error("malformed archive object: " + std::string(description) +
                    " lies outside the member");
    }
    T result{};
    std::memcpy(&result, data + offset, sizeof(result));
    return result;
}

std::size_t decimal_field(const char *begin, std::size_t size,
                          std::string_view description) {
    while (size != 0 && begin[size - 1] == ' ') {
        --size;
    }
    if (size == 0) {
        throw Error("malformed archive: empty " + std::string(description));
    }
    std::uint64_t value = 0;
    const auto parsed = std::from_chars(begin, begin + size, value, 10);
    if (parsed.ec != std::errc{} || parsed.ptr != begin + size ||
        value > std::numeric_limits<std::size_t>::max()) {
        throw Error("malformed archive: invalid " + std::string(description));
    }
    return static_cast<std::size_t>(value);
}

std::vector<EmbeddedSection>
elf_sections(const std::uint8_t *data, std::size_t size,
             const std::string &prefix) {
    std::vector<EmbeddedSection> result;
    if (size < EI_NIDENT || std::memcmp(data, ELFMAG, SELFMAG) != 0) {
        return result;
    }
    if (data[EI_CLASS] != ELFCLASS64 || data[EI_DATA] != ELFDATA2LSB) {
        throw Error("unsupported object in archive: expected little-endian ELF64");
    }
    const auto header = object_at<Elf64_Ehdr>(data, size, 0, "ELF header");
    if (header.e_shentsize != sizeof(Elf64_Shdr) || header.e_shoff > size) {
        throw Error("malformed archive object: invalid section-header table");
    }
    auto section_zero = object_at<Elf64_Shdr>(data, size, header.e_shoff,
                                              "section header zero");
    std::uint64_t section_count = header.e_shnum;
    if (section_count == 0) {
        section_count = section_zero.sh_size;
    }
    std::uint64_t names_index = header.e_shstrndx;
    if (names_index == SHN_XINDEX) {
        names_index = section_zero.sh_link;
    }
    if (section_count > size / sizeof(Elf64_Shdr) ||
        names_index >= section_count) {
        throw Error("malformed archive object: invalid section count");
    }
    const auto section_at = [&](std::uint64_t index) {
        if (index > (std::numeric_limits<std::uint64_t>::max() - header.e_shoff) /
                        header.e_shentsize) {
            throw Error("malformed archive object: section offset overflow");
        }
        const auto offset = header.e_shoff + index * header.e_shentsize;
        if (offset > std::numeric_limits<std::size_t>::max()) {
            throw Error("malformed archive object: section offset is too large");
        }
        return object_at<Elf64_Shdr>(data, size, static_cast<std::size_t>(offset),
                                     "section header");
    };
    const auto names = section_at(names_index);
    if (names.sh_offset > size || names.sh_size > size - names.sh_offset) {
        throw Error("malformed archive object: invalid section-name table");
    }
    for (std::uint64_t i = 0; i < section_count; ++i) {
        const auto section = section_at(i);
        if (section.sh_name >= names.sh_size) {
            throw Error("malformed archive object: invalid section name offset");
        }
        const char *name = reinterpret_cast<const char *>(
            data + names.sh_offset + section.sh_name);
        const auto available = static_cast<std::size_t>(names.sh_size - section.sh_name);
        const void *terminator = std::memchr(name, '\0', available);
        if (terminator == nullptr) {
            throw Error("malformed archive object: unterminated section name");
        }
        const std::string section_name(name, static_cast<const char *>(terminator));
        if (section_name.rfind(prefix, 0) != 0) {
            continue;
        }
        if (section.sh_type == SHT_NOBITS || section.sh_offset > size ||
            section.sh_size > size - section.sh_offset) {
            throw Error("malformed archive object: invalid embedded section");
        }
        EmbeddedSection found;
        found.name = section_name;
        found.data.assign(data + section.sh_offset,
                          data + section.sh_offset + section.sh_size);
        result.push_back(std::move(found));
    }
    return result;
}

} // namespace

std::vector<EmbeddedSection>
find_archive_sections(const std::filesystem::path &archive,
                      const std::string &section_prefix) {
    const auto bytes = read_file(archive);
    constexpr std::string_view magic = "!<arch>\n";
    if (bytes.size() < magic.size() ||
        std::memcmp(bytes.data(), magic.data(), magic.size()) != 0) {
        throw Error("'" + archive.string() + "' is not a System V archive");
    }
    std::vector<EmbeddedSection> result;
    std::size_t cursor = magic.size();
    while (cursor < bytes.size()) {
        constexpr std::size_t header_size = 60;
        if (header_size > bytes.size() - cursor) {
            throw Error("malformed archive: truncated member header");
        }
        const char *header = reinterpret_cast<const char *>(bytes.data() + cursor);
        if (header[58] != '`' || header[59] != '\n') {
            throw Error("malformed archive: invalid member trailer");
        }
        const auto member_size = decimal_field(header + 48, 10, "member size");
        cursor += header_size;
        if (member_size > bytes.size() - cursor) {
            throw Error("malformed archive: truncated member contents");
        }
        auto sections = elf_sections(bytes.data() + cursor, member_size,
                                     section_prefix);
        result.insert(result.end(),
                      std::make_move_iterator(sections.begin()),
                      std::make_move_iterator(sections.end()));
        cursor += member_size;
        if ((cursor & 1U) != 0) {
            if (cursor >= bytes.size()) {
                throw Error("malformed archive: missing member padding");
            }
            ++cursor;
        }
    }
    return result;
}

std::string read_archive_manifest(const std::filesystem::path &archive) {
    const auto sections = find_archive_sections(archive, ".so2a.manifest.");
    if (sections.empty()) {
        throw Error("archive contains no so2a manifest");
    }
    if (sections.size() != 1) {
        throw Error("archive contains multiple so2a manifests");
    }
    return std::string(reinterpret_cast<const char *>(sections.front().data.data()),
                       sections.front().data.size());
}

void extract_archive_blob(const std::filesystem::path &archive,
                          const std::filesystem::path *output) {
    const auto sections = find_archive_sections(archive, ".so2a.blob.");
    if (sections.empty()) {
        throw Error("archive contains no embedded so2a DSO blob");
    }
    if (sections.size() != 1) {
        throw Error("archive contains multiple embedded DSO blobs; extraction is ambiguous");
    }
    if (output != nullptr) {
        write_binary_file(*output, sections.front().data);
        return;
    }
    const auto &data = sections.front().data;
    std::cout.write(reinterpret_cast<const char *>(data.data()),
                    static_cast<std::streamsize>(data.size()));
    if (!std::cout) {
        throw Error("failed to write extracted DSO to standard output");
    }
}

} // namespace so2a
