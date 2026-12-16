#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>
#include <stdexcept>
#include <vector>

namespace lab::importers::detail {
using Bytes = std::span<const std::uint8_t>;
using Buffer = std::vector<std::uint8_t>;

inline void check(bool valid, const char* reason) {
    if (!valid) throw std::runtime_error(reason);
}
inline Buffer readBounded(const std::filesystem::path& path, std::size_t limit) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const std::streamoff n = file.tellg();
    check(n >= 0 && static_cast<std::uintmax_t>(n) <= limit, "Input inaccessible or over limit");
    Buffer data(static_cast<std::size_t>(n));
    file.seekg(0);
    if (n) file.read(reinterpret_cast<char*>(data.data()), n);
    check(file.good() && file.peek() == std::char_traits<char>::eof(), "Input changed while reading");
    return data;
}
inline Bytes part(Bytes data, std::size_t offset, std::size_t len) {
    check(offset <= data.size() && len <= data.size() - offset, "Truncated record");
    return data.subspan(offset,len);
}
inline unsigned le16(Bytes data, std::size_t off) {
    const auto b = part(data,off,2);
    return unsigned(b[0]) + (unsigned(b[1])<<8);
}
inline std::uint32_t le32(Bytes data, std::size_t off) {
    return le16(data,off) | (le16(data,off+2)<<16);
}

class Bits {
    Bytes data;
    std::size_t offset{};
    unsigned buffered{}, count{};
public:
    explicit Bits(Bytes in): data(in) {}
    unsigned get(unsigned n) {
        check(n <= 16, "Invalid bit width");
        while (count < n) {
            check(offset < data.size(), "Truncated compressed stream");
            buffered |= unsigned(data[offset++]) << count;
            count += 8;
        }
        const auto v = buffered & ((1u<<n)-1u);
        buffered >>= n;
        count -= n;
        return v;
    }
    void align() { buffered = count = 0; }
    bool done() const { return offset == data.size(); }
};

// Canonical prefix tree. DCL encodes each branch inverted; DEFLATE does not.
class Prefix {
    std::array<unsigned,16> counts{}, first{}, start{};
    std::array<unsigned,288> symbols{};
    unsigned width{};
public:
    explicit Prefix(std::span<const unsigned> lengths, bool allowEmpty=false,
                    bool allowSingleton=true) {
        check(lengths.size() <= symbols.size(), "Too many codes");
        for (const auto n : lengths) {
            check(n < counts.size(), "Invalid code length");
            if (n) ++counts[n];
            width = std::max(width,n);
        }
        check(width || allowEmpty, "Empty code tree");
        for (unsigned i=1; i<=width; ++i) {
            first[i] = (first[i-1] + counts[i-1]) << 1;
            start[i] = start[i-1] + counts[i-1];
            check(first[i]+counts[i] <= (1u<<i), "Oversubscribed code tree");
        }
        check(!width || (allowSingleton && width == 1) ||
              first[width]+counts[width] == (1u<<width), "Incomplete code tree");
        auto next = start;
        for (unsigned i=0; i<lengths.size(); ++i)
            if (lengths[i]) symbols[next[lengths[i]]++] = i;
    }
    unsigned read(Bits& bits, bool inverted=false) const {
        unsigned code = 0;
        for (unsigned n=1; n<=width; ++n) {
            code = (code<<1) | (bits.get(1)^unsigned(inverted));
            const auto rank = code-first[n];
            if (rank < counts[n]) return symbols[start[n]+rank];
        }
        throw std::runtime_error("Invalid prefix");
    }
};
inline void backref(Buffer& out, unsigned distance, unsigned n, std::size_t limit) {
    check(distance && distance<=out.size(), "Invalid back reference");
    check(n<=limit-out.size(), "Expansion exceeds limit");
    while (n--) {
        const auto value = out[out.size()-distance];
        out.push_back(value);
    }
}
}
