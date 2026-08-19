#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace so2a {

std::vector<std::uint8_t> read_file(const std::filesystem::path &path);
void write_file(const std::filesystem::path &path, std::string_view contents);
void write_binary_file(const std::filesystem::path &path,
                       const std::vector<std::uint8_t> &contents);
std::string hex_bytes(const std::uint8_t *data, std::size_t size);
std::string shell_display(const std::vector<std::string> &args);
std::string c_string_literal(std::string_view value);
std::string asm_string_literal(std::string_view value);
bool safe_elf_name(std::string_view value);
std::string replace_all(std::string value, std::string_view from,
                        std::string_view to);

class TempDir {
public:
    explicit TempDir(bool keep = false);
    ~TempDir();
    TempDir(const TempDir &) = delete;
    TempDir &operator=(const TempDir &) = delete;
    const std::filesystem::path &path() const { return path_; }
    void keep() { keep_ = true; }

private:
    std::filesystem::path path_;
    bool keep_;
};

} // namespace so2a
