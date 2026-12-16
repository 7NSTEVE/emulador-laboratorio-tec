#pragma once
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

namespace lab::importers {
using BytesResult = std::expected<std::vector<std::uint8_t>,std::string>;
BytesResult pkwareBlast(std::span<const std::uint8_t> input, std::size_t maxOutputBytes);
BytesResult ms14Xml(std::span<const std::uint8_t> input,
                    std::size_t maxOutputBytes = 64u << 20);
std::vector<std::uint8_t> pkwarePackLiterals(std::span<const std::uint8_t> raw);
std::vector<std::uint8_t> ms14PackXml(std::span<const std::uint8_t> xml);
}
