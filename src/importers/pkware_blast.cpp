#include "pkware_blast.h"
#include "compressed_detail.h"
#include <string_view>

namespace lab::importers {
namespace {
using namespace detail;

// Fixed DCL code lengths (format constants, also tabulated in Mark Adler's
// blast and the local .ms14 proof of concept). High nibble = run minus one.
Prefix dclTree(std::initializer_list<unsigned> runs) {
    std::vector<unsigned> lengths;
    for (const auto v : runs) lengths.insert(lengths.end(), 1+(v>>4), v&15);
    return Prefix(lengths);
}
void decode(Bytes encoded, Buffer& out, std::size_t limit) {
    static const auto literals = dclTree({
        11,124,8,7,28,7,188,13,76,4,10,8,12,10,12,10,8,23,8,9,7,6,7,8,7,6,55,8,23,24,12,11,
        7,9,11,12,6,7,22,5,7,24,6,11,9,6,7,22,7,11,38,7,9,8,25,11,8,11,9,12,8,12,5,38,
        5,38,5,11,7,5,6,21,6,10,53,8,7,24,10,27,44,253,253,253,252,252,252,13,12,45,12,
        45,12,61,12,45,44,173});
    static const auto lengths = dclTree({2,35,36,53,38,23});
    static const auto distances = dclTree({2,20,53,230,247,151,248});
    constexpr unsigned bases[] = {3,2,4,5,6,7,8,9,10,12,16,24,40,72,136,264};

    Bits stream(encoded);
    const unsigned mode=stream.get(8), dict=stream.get(8);
    check(mode<=1 && dict>=4 && dict<=6, "Invalid DCL header");
    const auto origin=out.size();
    for (;;) {
        if (!stream.get(1)) {
            check(out.size()<limit, "DCL literal exceeds limit");
            const auto c=mode ? literals.read(stream,true) : stream.get(8);
            out.push_back(static_cast<std::uint8_t>(c));
            continue;
        }
        const auto symbol=lengths.read(stream,true);
        const auto n=bases[symbol]+stream.get(symbol>7 ? symbol-7 : 0);
        if (n==519) break;
        const auto bits=n==2 ? 2u : dict;
        const auto high=distances.read(stream,true);
        const auto distance=(high<<bits)+stream.get(bits)+1;
        check(distance<=out.size()-origin, "DCL cross-block reference");
        backref(out,distance,n,limit);
    }
    check(stream.done(), "Trailing DCL bytes");
}
}
BytesResult pkwareBlast(detail::Bytes data, std::size_t limit) {
    try {
        detail::Buffer out;
        decode(data,out,limit);
        return out;
    } catch (const std::exception& e) { return std::unexpected(e.what()); }
}

BytesResult ms14Xml(detail::Bytes data, std::size_t limit) {
    using namespace detail;
    try {
        constexpr std::string_view signature="MSMCompressedElectronicsWorkbenchXML";
        check(data.size()>=44 && std::equal(signature.begin(),signature.end(),data.begin()),
              "Not an MS14 container");
        const auto total = le32(data,36) | (std::uint64_t(le32(data,40))<<32);
        check(total && total<=limit && total<=(256u<<20), "Invalid MS14 output size");
        Buffer out;
        out.reserve(static_cast<std::size_t>(total));
        std::size_t offset=44;
        while (out.size()<total) {
            const auto raw=le32(data,offset), packed=le32(data,offset+4);
            check(raw && raw<=total-out.size() && packed, "Invalid MS14 block size");
            offset+=8;
            const auto end=out.size()+raw;
            decode(part(data,offset,packed),out,end);
            check(out.size()==end, "MS14 block size mismatch");
            offset+=packed;
        }
        check(offset==data.size(), "Trailing MS14 bytes");
        return out;
    } catch (const std::exception& e) { return std::unexpected(e.what()); }
}

std::vector<std::uint8_t> pkwarePackLiterals(std::span<const std::uint8_t> raw) {
    // Valid PKWARE DCL Implode stream: mode=0 (unencoded 8-bit literals), dict=4 (1024-byte window).
    // Each literal is 1 zero bit + 8 LSB-first byte bits; EOS is bit 1 + inverted 7-bit length symbol 15
    // (canonical 0b1111111 -> inverted 0b0000000) + 8 extra bits = 255 (bases[15]+255 = 519).
    std::vector<std::uint8_t> out;
    out.reserve(2 + (raw.size() * 9) / 8 + 4);
    out.push_back(0u); // mode = 0
    out.push_back(4u); // dict = 4
    unsigned bitBuf = 0;
    unsigned bitCount = 0;
    auto putBits = [&](unsigned val, unsigned n) {
        bitBuf |= (val & ((1u << n) - 1u)) << bitCount;
        bitCount += n;
        while (bitCount >= 8) {
            out.push_back(static_cast<std::uint8_t>(bitBuf & 0xFFu));
            bitBuf >>= 8;
            bitCount -= 8;
        }
    };
    for (std::uint8_t b : raw) {
        putBits(0u, 1);
        putBits(b, 8);
    }
    putBits(1u, 1);     // length-distance token
    putBits(0u, 7);     // inverted symbol 15 (7 zero bits)
    putBits(0xFFu, 8);  // extra bits = 255 -> n = 264 + 255 = 519 (EOS)
    if (bitCount > 0) {
        out.push_back(static_cast<std::uint8_t>(bitBuf & 0xFFu));
    }
    return out;
}

std::vector<std::uint8_t> ms14PackXml(std::span<const std::uint8_t> xml) {
    constexpr std::string_view sig = "MSMCompressedElectronicsWorkbenchXML";
    std::vector<std::uint8_t> out;
    auto pushU32 = [&](std::uint32_t v) {
        out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
        out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
        out.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
        out.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
    };
    out.insert(out.end(), sig.begin(), sig.end());
    const std::uint64_t total = xml.size();
    pushU32(static_cast<std::uint32_t>(total & 0xFFFFFFFFu));
    pushU32(static_cast<std::uint32_t>(total >> 32));
    // Emit 32 KiB chunks matching Multisim block framing
    constexpr std::size_t kChunk = 32768;
    std::size_t off = 0;
    while (off < xml.size()) {
        const std::size_t n = std::min(kChunk, xml.size() - off);
        auto packed = pkwarePackLiterals(xml.subspan(off, n));
        pushU32(static_cast<std::uint32_t>(n));
        pushU32(static_cast<std::uint32_t>(packed.size()));
        out.insert(out.end(), packed.begin(), packed.end());
        off += n;
    }
    return out;
}
}
