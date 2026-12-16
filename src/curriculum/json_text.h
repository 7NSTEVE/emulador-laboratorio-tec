#pragma once
#include <charconv>
#include <cmath>
#include <string>
#include <string_view>
namespace lab::curriculum::detail {
inline std::string q(std::string_view s) {
    static constexpr char hex[] = "0123456789abcdef";
    std::string out{"\""};
    for (const unsigned char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        if (c < 32) { out += "\\u00"; out += hex[c >> 4]; out += hex[c & 15]; }
        else out += static_cast<char>(c);
    }
    return out + '"';
}
inline std::string num(double v) {
    if (!std::isfinite(v)) return "null";
    char s[64];
    return {s, std::to_chars(s, s + sizeof(s), v).ptr};
}
inline const char* boolean(bool b) { return b ? "true" : "false"; }
template<class R, class Fn>
std::string array(const R& values, Fn stringify) {
    std::string out = "[";
    for (const auto& item : values) {
        if (out.size() > 1) out += ',';
        out += stringify(item);
    }
    return out + ']';
}
} // namespace lab::curriculum::detail
