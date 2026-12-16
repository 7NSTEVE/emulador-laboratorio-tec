#pragma once
// sha256 — pure C++23 FIPS 180-4 SHA-256 hasher (zero external dependencies).
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <expected>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <string_view>

namespace lab::curriculum {

class Sha256 {
public:
    Sha256() { reset(); }

    void reset() {
        h_ = {
            0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
            0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
        };
        totalBytes_ = 0;
        bufLen_ = 0;
    }

    void update(std::span<const std::uint8_t> data) {
        totalBytes_ += data.size();
        std::size_t off = 0;
        if (bufLen_ > 0) {
            const std::size_t take = std::min(64 - bufLen_, data.size());
            std::memcpy(buf_.data() + bufLen_, data.data(), take);
            bufLen_ += take;
            off += take;
            if (bufLen_ == 64) {
                compress(buf_.data());
                bufLen_ = 0;
            }
        }
        while (off + 64 <= data.size()) {
            compress(data.data() + off);
            off += 64;
        }
        if (off < data.size()) {
            bufLen_ = data.size() - off;
            std::memcpy(buf_.data(), data.data() + off, bufLen_);
        }
    }

    void update(std::string_view sv) {
        update(std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(sv.data()), sv.size()));
    }

    std::array<std::uint8_t, 32> finalize() {
        const std::uint64_t totalBits = totalBytes_ * 8ULL;
        std::uint8_t pad = 0x80;
        update(std::span<const std::uint8_t>(&pad, 1));
        std::array<std::uint8_t, 64> zeros{};
        if (bufLen_ > 56) {
            update(std::span<const std::uint8_t>(zeros.data(), 64 - bufLen_));
        }
        if (bufLen_ < 56) {
            update(std::span<const std::uint8_t>(zeros.data(), 56 - bufLen_));
        }
        std::array<std::uint8_t, 8> lenBe{};
        for (int i = 0; i < 8; ++i) {
            lenBe[7 - i] = static_cast<std::uint8_t>((totalBits >> (i * 8)) & 0xFFu);
        }
        std::memcpy(buf_.data() + 56, lenBe.data(), 8);
        compress(buf_.data());
        bufLen_ = 0;

        std::array<std::uint8_t, 32> out{};
        for (std::size_t i = 0; i < 8; ++i) {
            out[i * 4 + 0] = static_cast<std::uint8_t>((h_[i] >> 24) & 0xFFu);
            out[i * 4 + 1] = static_cast<std::uint8_t>((h_[i] >> 16) & 0xFFu);
            out[i * 4 + 2] = static_cast<std::uint8_t>((h_[i] >> 8) & 0xFFu);
            out[i * 4 + 3] = static_cast<std::uint8_t>(h_[i] & 0xFFu);
        }
        return out;
    }

    std::string finalizeHex() {
        const auto digest = finalize();
        static constexpr char kHex[] = "0123456789abcdef";
        std::string s;
        s.reserve(64);
        for (std::uint8_t b : digest) {
            s.push_back(kHex[(b >> 4) & 0x0Fu]);
            s.push_back(kHex[b & 0x0Fu]);
        }
        return s;
    }

    static std::string hashBytes(std::span<const std::uint8_t> data) {
        Sha256 ctx;
        ctx.update(data);
        return ctx.finalizeHex();
    }

    static std::string hashString(std::string_view sv) {
        Sha256 ctx;
        ctx.update(sv);
        return ctx.finalizeHex();
    }

    static std::expected<std::string, std::string> hashFile(const std::filesystem::path& path) {
        std::ifstream f(path, std::ios::binary);
        if (!f) {
            auto u8 = path.u8string();
            std::string s(reinterpret_cast<const char*>(u8.data()), u8.size());
            return std::unexpected("No se pudo abrir el archivo para SHA-256: " + s);
        }
        Sha256 ctx;
        std::array<std::uint8_t, 65536> buf{};
        while (f) {
            f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
            const std::streamsize n = f.gcount();
            if (n > 0) {
                ctx.update(std::span<const std::uint8_t>(buf.data(), static_cast<std::size_t>(n)));
            }
        }
        return ctx.finalizeHex();
    }

private:
    static constexpr std::uint32_t rotr(std::uint32_t x, unsigned n) noexcept {
        return (x >> n) | (x << (32u - n));
    }

    void compress(const std::uint8_t* block) {
        static constexpr std::array<std::uint32_t, 64> K = {
            0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
            0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
            0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
            0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
            0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
            0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
            0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
            0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
        };
        std::array<std::uint32_t, 64> w{};
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<std::uint32_t>(block[i * 4 + 0]) << 24) |
                   (static_cast<std::uint32_t>(block[i * 4 + 1]) << 16) |
                   (static_cast<std::uint32_t>(block[i * 4 + 2]) << 8) |
                   static_cast<std::uint32_t>(block[i * 4 + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            const std::uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const std::uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3];
        std::uint32_t e = h_[4], f = h_[5], g = h_[6], hh = h_[7];
        for (int i = 0; i < 64; ++i) {
            const std::uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t temp1 = hh + S1 + ch + K[i] + w[i];
            const std::uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temp2 = S0 + maj;
            hh = g; g = f; f = e; e = d + temp1;
            d = c; c = b; b = a; a = temp1 + temp2;
        }
        h_[0] += a; h_[1] += b; h_[2] += c; h_[3] += d;
        h_[4] += e; h_[5] += f; h_[6] += g; h_[7] += hh;
    }

    std::array<std::uint32_t, 8> h_{};
    std::array<std::uint8_t, 64> buf_{};
    std::size_t bufLen_ = 0;
    std::uint64_t totalBytes_ = 0;
};

inline std::expected<std::string, std::string> sha256File(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        auto u8 = path.u8string();
        std::string s(reinterpret_cast<const char*>(u8.data()), u8.size());
        return std::unexpected("No se pudo abrir el archivo para SHA-256: " + s);
    }
    Sha256 ctx;
    std::array<std::uint8_t, 65536> buf{};
    while (f) {
        f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
        const std::streamsize n = f.gcount();
        if (n > 0) {
            ctx.update(std::span<const std::uint8_t>(buf.data(), static_cast<std::size_t>(n)));
        }
    }
    if (f.bad() || !f.eof()) return std::unexpected("Lectura incompleta al calcular SHA-256.");
    return ctx.finalizeHex();
}

} // namespace lab::curriculum
