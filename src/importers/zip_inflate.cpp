#include "importers/zip_inflate.h"
#include "importers/compressed_detail.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace lab::importers {
namespace {
using namespace detail;

// RFC 1951 bit-order helper for ZIP DEFLATE (LSB-first bits, MSB-first Huffman codes)
struct DeflateBits {
    Bytes data;
    std::size_t offset = 0;
    std::uint32_t buf = 0;
    unsigned count = 0;

    explicit DeflateBits(Bytes in) : data(in) {}

    unsigned get(unsigned n) {
        check(n <= 16, "Invalid DEFLATE bit width");
        while (count < n) {
            check(offset < data.size(), "Truncated DEFLATE stream");
            buf |= static_cast<std::uint32_t>(data[offset++]) << count;
            count += 8;
        }
        const unsigned v = buf & ((1u << n) - 1u);
        buf >>= n;
        count -= n;
        return v;
    }

    void alignByte() {
        const unsigned drop = count & 7u;
        buf >>= drop;
        count -= drop;
    }

    std::uint8_t readAlignedByte() {
        check(count == 0 || (count & 7u) == 0, "Unaligned byte read");
        if (count >= 8) {
            const auto b = static_cast<std::uint8_t>(buf & 0xFFu);
            buf >>= 8;
            count -= 8;
            return b;
        }
        check(offset < data.size(), "Truncated stored DEFLATE block");
        return data[offset++];
    }
};

struct HuffTree {
    std::array<unsigned, 16> counts{};
    std::array<unsigned, 16> first{};
    std::array<unsigned, 16> start{};
    std::array<unsigned, 320> symbols{};
    unsigned maxLen = 0;

    explicit HuffTree(std::span<const unsigned> lengths, bool allowEmpty = false) {
        check(lengths.size() <= symbols.size(), "DEFLATE alphabet overflow");
        for (unsigned len : lengths) {
            check(len < counts.size(), "DEFLATE invalid code length");
            if (len) {
                ++counts[len];
                maxLen = std::max(maxLen, len);
            }
        }
        if (maxLen == 0) {
            check(allowEmpty, "DEFLATE empty Huffman tree");
            return;
        }
        for (unsigned i = 1; i <= maxLen; ++i) {
            first[i] = (first[i - 1] + counts[i - 1]) << 1;
            start[i] = start[i - 1] + counts[i - 1];
            check(first[i] + counts[i] <= (1u << i), "DEFLATE oversubscribed Huffman tree");
        }
        auto next = start;
        for (unsigned sym = 0; sym < lengths.size(); ++sym) {
            if (lengths[sym]) symbols[next[lengths[sym]]++] = sym;
        }
    }

    unsigned decode(DeflateBits& bits) const {
        check(maxLen > 0, "DEFLATE decoding with empty tree");
        unsigned code = 0;
        for (unsigned len = 1; len <= maxLen; ++len) {
            code = (code << 1) | bits.get(1);
            const unsigned rank = code - first[len];
            if (rank < counts[len]) return symbols[start[len] + rank];
        }
        throw std::runtime_error("DEFLATE invalid Huffman symbol");
    }
};

const HuffTree& fixedLitTree() {
    static const HuffTree tree = [] {
        std::array<unsigned, 288> lens{};
        for (unsigned i = 0; i <= 143; ++i) lens[i] = 8;
        for (unsigned i = 144; i <= 255; ++i) lens[i] = 9;
        for (unsigned i = 256; i <= 279; ++i) lens[i] = 7;
        for (unsigned i = 280; i <= 287; ++i) lens[i] = 8;
        return HuffTree(lens);
    }();
    return tree;
}

const HuffTree& fixedDistTree() {
    static const HuffTree tree = [] {
        std::array<unsigned, 32> lens{};
        lens.fill(5);
        return HuffTree(lens);
    }();
    return tree;
}

void decodeHuffmanBlock(DeflateBits& bits,
                        const HuffTree& litTree,
                        const HuffTree& distTree,
                        Buffer& out,
                        std::size_t limit) {
    static constexpr std::array<unsigned, 29> kLenBase = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
    };
    static constexpr std::array<unsigned, 29> kLenExtra = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
    };
    static constexpr std::array<unsigned, 30> kDistBase = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
    };
    static constexpr std::array<unsigned, 30> kDistExtra = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
    };

    for (;;) {
        const unsigned sym = litTree.decode(bits);
        if (sym < 256) {
            check(out.size() < limit, "DEFLATE output exceeds maxOutputBytes");
            out.push_back(static_cast<std::uint8_t>(sym));
        } else if (sym == 256) {
            return;
        } else {
            check(sym <= 285, "DEFLATE invalid length symbol");
            const unsigned li = sym - 257;
            const unsigned length = kLenBase[li] + (kLenExtra[li] ? bits.get(kLenExtra[li]) : 0u);
            const unsigned dsym = distTree.decode(bits);
            check(dsym < 30, "DEFLATE invalid distance symbol");
            const unsigned dist = kDistBase[dsym] + (kDistExtra[dsym] ? bits.get(kDistExtra[dsym]) : 0u);
            backref(out, dist, length, limit);
        }
    }
}

void inflateStream(Bytes input, Buffer& out, std::size_t limit) {
    DeflateBits bits(input);
    unsigned bfinal = 0;
    do {
        bfinal = bits.get(1);
        const unsigned btype = bits.get(2);
        if (btype == 0) {
            bits.alignByte();
            const unsigned len = static_cast<unsigned>(bits.readAlignedByte())
                               | (static_cast<unsigned>(bits.readAlignedByte()) << 8);
            const unsigned nlen = static_cast<unsigned>(bits.readAlignedByte())
                                | (static_cast<unsigned>(bits.readAlignedByte()) << 8);
            check(((len ^ 0xFFFFu) & 0xFFFFu) == nlen, "DEFLATE corrupt stored block length");
            check(len <= limit - out.size(), "DEFLATE stored block exceeds limit");
            for (unsigned i = 0; i < len; ++i) {
                out.push_back(bits.readAlignedByte());
            }
        } else if (btype == 1) {
            decodeHuffmanBlock(bits, fixedLitTree(), fixedDistTree(), out, limit);
        } else if (btype == 2) {
            static constexpr std::array<unsigned, 19> kOrder = {
                16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
            };
            const unsigned hlit = bits.get(5) + 257;
            const unsigned hdist = bits.get(5) + 1;
            const unsigned hclen = bits.get(4) + 4;
            check(hlit <= 286 && hdist <= 30, "DEFLATE invalid dynamic table sizes");
            std::array<unsigned, 19> clLens{};
            for (unsigned i = 0; i < hclen; ++i) clLens[kOrder[i]] = bits.get(3);
            HuffTree clTree(clLens);
            std::vector<unsigned> allLens;
            allLens.reserve(hlit + hdist);
            while (allLens.size() < hlit + hdist) {
                const unsigned sym = clTree.decode(bits);
                if (sym < 16) {
                    allLens.push_back(sym);
                } else if (sym == 16) {
                    check(!allLens.empty(), "DEFLATE repeat without previous length");
                    const unsigned rep = bits.get(2) + 3;
                    const unsigned prev = allLens.back();
                    check(allLens.size() + rep <= hlit + hdist, "DEFLATE length repeat overflow");
                    allLens.insert(allLens.end(), rep, prev);
                } else if (sym == 17) {
                    const unsigned rep = bits.get(3) + 3;
                    check(allLens.size() + rep <= hlit + hdist, "DEFLATE zero repeat overflow");
                    allLens.insert(allLens.end(), rep, 0u);
                } else if (sym == 18) {
                    const unsigned rep = bits.get(7) + 11;
                    check(allLens.size() + rep <= hlit + hdist, "DEFLATE long zero repeat overflow");
                    allLens.insert(allLens.end(), rep, 0u);
                } else {
                    throw std::runtime_error("DEFLATE invalid code-length symbol");
                }
            }
            HuffTree litTree(std::span<const unsigned>(allLens.data(), hlit));
            HuffTree distTree(std::span<const unsigned>(allLens.data() + hlit, hdist), true);
            decodeHuffmanBlock(bits, litTree, distTree, out, limit);
        } else {
            throw std::runtime_error("DEFLATE reserved block type 3");
        }
    } while (!bfinal);
}

} // namespace

std::uint32_t computeCrc32(std::span<const std::uint8_t> data) {
    static const std::array<std::uint32_t, 256> kTable = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            t[i] = c;
        }
        return t;
    }();
    std::uint32_t crc = 0xFFFFFFFFu;
    for (std::uint8_t b : data) {
        crc = kTable[(crc ^ b) & 0xFFu] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

BytesResult deflateInflate(std::span<const std::uint8_t> input, std::size_t maxOutputBytes) {
    try {
        Buffer out;
        inflateStream(input, out, maxOutputBytes);
        return out;
    } catch (const std::exception& e) {
        return std::unexpected(e.what());
    }
}

bool ZipArchive::has(std::string_view name) const {
    return find(name) != nullptr;
}

std::vector<std::string> ZipArchive::names() const {
    std::vector<std::string> out;
    out.reserve(entries.size());
    for (const auto& e : entries) out.push_back(e.name);
    return out;
}

const ZipEntry* ZipArchive::find(std::string_view name) const {
    for (const auto& e : entries) {
        if (e.name == name) return &e;
    }
    return nullptr;
}

BytesResult ZipArchive::readEntry(std::string_view name, std::size_t maxOutputBytes) const {
    if (!ok) return std::unexpected(error.empty() ? "ZIP archive not open" : error);
    const ZipEntry* e = find(name);
    if (!e) return std::unexpected("ZIP entry not found: " + std::string(name));
    try {
        check(e->uncompressedSize <= maxOutputBytes, "ZIP entry uncompressedSize exceeds limit");
        const Bytes buf(raw.data(), raw.size());
        const std::size_t lh = e->localHeaderOffset;
        check(le32(buf, lh) == 0x04034B50u, "Invalid ZIP local file header signature");
        const std::size_t nameLen = le16(buf, lh + 26);
        const std::size_t extraLen = le16(buf, lh + 28);
        const std::size_t dataOff = lh + 30 + nameLen + extraLen;
        const Bytes comp = part(buf, dataOff, e->compressedSize);

        Buffer out;
        if (e->method == 0) {
            check(comp.size() == e->uncompressedSize, "ZIP stored entry size mismatch");
            out.assign(comp.begin(), comp.end());
        } else if (e->method == 8) {
            out.reserve(std::min<std::size_t>(e->uncompressedSize, maxOutputBytes));
            inflateStream(comp, out, maxOutputBytes);
            check(out.size() == e->uncompressedSize, "ZIP inflated size mismatch");
        } else {
            throw std::runtime_error("Unsupported ZIP compression method: " + std::to_string(e->method));
        }
        const std::uint32_t crc = computeCrc32(out);
        check(crc == e->crc32, "ZIP entry CRC-32 mismatch");
        return out;
    } catch (const std::exception& ex) {
        return std::unexpected(ex.what());
    }
}

std::expected<std::string, std::string> ZipArchive::readText(std::string_view name,
                                                             std::size_t maxOutputBytes) const {
    auto bytes = readEntry(name, maxOutputBytes);
    if (!bytes) return std::unexpected(bytes.error());
    return std::string(bytes->begin(), bytes->end());
}

ZipArchive openZipBytes(std::span<const std::uint8_t> data, std::size_t maxEntries) {
    ZipArchive z;
    try {
        check(data.size() >= 22, "ZIP file too small");
        // Buscar End of Central Directory (EOCD 0x06054B50) desde el final
        const std::size_t maxBack = std::min<std::size_t>(data.size(), 65557);
        std::size_t eocd = data.size();
        for (std::size_t back = 22; back <= maxBack; ++back) {
            const std::size_t pos = data.size() - back;
            if (le32(data, pos) == 0x06054B50u) {
                eocd = pos;
                break;
            }
        }
        check(eocd < data.size(), "Missing ZIP EOCD signature");
        const std::size_t entryCount = le16(data, eocd + 10);
        const std::size_t cdSize = le32(data, eocd + 12);
        const std::size_t cdOffset = le32(data, eocd + 16);
        check(entryCount <= maxEntries, "ZIP entry count exceeds limit");
        check(cdOffset <= data.size() && cdSize <= data.size() - cdOffset, "ZIP central directory out of bounds");

        std::size_t cur = cdOffset;
        z.entries.reserve(entryCount);
        for (std::size_t i = 0; i < entryCount; ++i) {
            check(cur + 46 <= cdOffset + cdSize, "ZIP central directory truncated");
            check(le32(data, cur) == 0x02014B50u, "Invalid ZIP central directory signature");
            ZipEntry e;
            e.method = static_cast<std::uint16_t>(le16(data, cur + 10));
            e.crc32 = le32(data, cur + 16);
            e.compressedSize = le32(data, cur + 20);
            e.uncompressedSize = le32(data, cur + 24);
            const std::size_t nameLen = le16(data, cur + 28);
            const std::size_t extraLen = le16(data, cur + 30);
            const std::size_t commentLen = le16(data, cur + 32);
            e.localHeaderOffset = le32(data, cur + 42);
            check(cur + 46 + nameLen + extraLen + commentLen <= cdOffset + cdSize, "ZIP entry metadata truncated");
            const Bytes nm = part(data, cur + 46, nameLen);
            e.name.assign(reinterpret_cast<const char*>(nm.data()), nm.size());
            // Normalizar separadores '\' a '/'
            std::replace(e.name.begin(), e.name.end(), '\\', '/');
            z.entries.push_back(std::move(e));
            cur += 46 + nameLen + extraLen + commentLen;
        }
        z.raw.assign(data.begin(), data.end());
        z.ok = true;
    } catch (const std::exception& ex) {
        z.ok = false;
        z.error = ex.what();
    }
    return z;
}

ZipArchive openZipFile(const std::filesystem::path& path,
                       std::size_t maxFileBytes,
                       std::size_t maxEntries) {
    try {
        auto bytes = readBounded(path, maxFileBytes);
        return openZipBytes(bytes, maxEntries);
    } catch (const std::exception& ex) {
        ZipArchive z;
        z.ok = false;
        z.error = ex.what();
        return z;
    }
}

} // namespace lab::importers
