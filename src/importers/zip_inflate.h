#pragma once
// zip_inflate — lector ZIP + descompresor RFC 1951 DEFLATE en C++23 STL puro
// (sin dependencias externas, con verificación CRC-32 y límites anti-zip-bomb).
#include "importers/pkware_blast.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace lab::importers {

struct ZipEntry {
    std::string name;
    std::uint16_t method = 0; // 0 = stored, 8 = deflate
    std::uint32_t crc32 = 0;
    std::uint32_t compressedSize = 0;
    std::uint32_t uncompressedSize = 0;
    std::size_t localHeaderOffset = 0;
};

struct ZipArchive {
    bool ok = false;
    std::string error;
    std::vector<ZipEntry> entries;
    std::vector<std::uint8_t> raw;

    bool has(std::string_view name) const;
    std::vector<std::string> names() const;
    const ZipEntry* find(std::string_view name) const;
    BytesResult readEntry(std::string_view name, std::size_t maxOutputBytes = 16u << 20) const;
    std::expected<std::string, std::string> readText(std::string_view name,
                                                     std::size_t maxOutputBytes = 16u << 20) const;
};

std::uint32_t computeCrc32(std::span<const std::uint8_t> data);

BytesResult deflateInflate(std::span<const std::uint8_t> input,
                           std::size_t maxOutputBytes = 16u << 20);

ZipArchive openZipBytes(std::span<const std::uint8_t> data,
                        std::size_t maxEntries = 4096);

ZipArchive openZipFile(const std::filesystem::path& path,
                       std::size_t maxFileBytes = 64u << 20,
                       std::size_t maxEntries = 4096);

} // namespace lab::importers
