#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
namespace lab::digital {
struct VcdChange {
    std::uint64_t time{};
    std::string value; // binary MSB first, including x/z or a real number
};
struct VcdSignal {
    std::string name;
    unsigned width{1};
    std::vector<VcdChange> changes;
    std::string type{"wire"}, id, range;
    std::string at(std::uint64_t time) const;
    // An unobserved, real, X/Z or wider-than-64-bit signal is not integer zero.
    std::optional<std::uint64_t> lastUnsigned() const;
    void record(std::uint64_t time, const std::string &value);
};
struct VcdTrace {
    std::string timescale{"1ns"};
    std::vector<VcdSignal> channels;
    std::uint64_t endTime{};
    const VcdSignal &find(const std::string &name) const;
    std::string serialize() const;
};
VcdTrace parseVcd(const std::string &text);
std::string binary(std::uint64_t value, unsigned width);
} // namespace lab::digital
