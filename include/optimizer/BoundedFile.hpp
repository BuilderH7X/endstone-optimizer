#pragma once

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace eo {
inline std::string read_bounded(const std::filesystem::path &path, std::size_t maximum) {
    const auto status = std::filesystem::symlink_status(path);
    if (std::filesystem::is_symlink(status) || !std::filesystem::is_regular_file(status))
        throw std::runtime_error("Expected a regular input file");
    const auto size = std::filesystem::file_size(path);
    if (size > maximum) throw std::runtime_error("Input exceeds the size limit");
    std::ifstream in(path, std::ios::binary);
    std::string data(static_cast<std::size_t>(size), '\0');
    if (size > 0 && !in.read(data.data(), static_cast<std::streamsize>(data.size())))
        throw std::runtime_error("Could not read the complete input");
    if (in.peek() != std::char_traits<char>::eof() || in.bad())
        throw std::runtime_error("Could not read the complete input");
    return data;
}
} // namespace eo
