#include "sema/literals.hpp"

#include <cstdlib>
#include <limits>

namespace gijk {
namespace {

int digit_of(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::uint64_t top(TypeId integer) {
    const unsigned bits = bits_of(integer) - (is_signed(integer) ? 1 : 0);
    return bits == 64 ? std::numeric_limits<std::uint64_t>::max() : (std::uint64_t{1} << bits) - 1;
}

} // namespace

ConstValue number_value(std::string_view text, Span at, DiagnosticEngine& diag) {
    std::string digits;
    for (const char c : text)
        if (c != '_') digits += c;
    const unsigned base = digits.starts_with("0x") ? 16 : digits.starts_with("0b") ? 2 : 10;
    if (base == 10 && digits.find_first_of(".eE") != std::string::npos) {
        ConstValue v;
        v.kind = ConstValue::Kind::Float;
        v.number = std::strtod(digits.c_str(), nullptr);
        if (v.number > std::numeric_limits<double>::max())
            diag.report(msg("E0255"), at, {std::string(text), "f64", "about -1.8e308", "1.8e308"});
        return v;
    }
    if (base != 10) digits.erase(0, 2);
    if (digits.empty()) {
        diag.report(msg("E0256"), at, {std::string(text)});
        return whole(0);
    }
    std::uint64_t value = 0;
    for (const char c : digits) {
        const auto d = static_cast<std::uint64_t>(digit_of(c));
        if (value > (std::numeric_limits<std::uint64_t>::max() - d) / base) {
            diag.report(msg("E0255"), at, {std::string(text), "u64", "0", highest(type::U64)});
            return whole(0);
        }
        value = value * base + d;
    }
    return whole(value);
}

std::string text_value(std::string_view part, bool raw, Span at, DiagnosticEngine& diag) {
    std::string out;
    if (raw) return std::string(part.substr(2, part.size() - 3)); // r"..."
    const std::size_t end = part.size() - 1;                      // a part begins with " or } and ends with " or {
    for (std::size_t i = 1; i < end; ++i) {
        const char c = part[i];
        if (c == '{' || c == '}') {
            out += c;
            ++i; // the lexer accepts only {{ and }}
            continue;
        }
        if (c != '\\') {
            out += c;
            continue;
        }
        const std::size_t start = i++;
        const auto wrong = [&](std::size_t stop) {
            const auto from = static_cast<std::uint32_t>(at.start + start);
            diag.report(msg("E0257"), {at.file, from, static_cast<std::uint32_t>(at.start + stop)},
                        {std::string(part.substr(start, stop - start))});
        };
        switch (part[i]) {
        case 'n': out += '\n'; break;
        case 't': out += '\t'; break;
        case 'r': out += '\r'; break;
        case '0': out += '\0'; break;
        case '\\': out += '\\'; break;
        case '"': out += '"'; break;
        default: {
            std::size_t stop = i + 1; // a character may have several bytes
            while (stop < end && (static_cast<unsigned char>(part[stop]) & 0xC0) == 0x80) ++stop;
            wrong(stop);
            i = stop - 1;
        }
        }
    }
    return out;
}

bool fits(const ConstValue& v, TypeId integer) {
    if (!v.negative) return v.magnitude <= top(integer);
    return is_signed(integer) && v.magnitude <= top(integer) + 1;
}

std::string lowest(TypeId integer) { return is_signed(integer) ? '-' + std::to_string(top(integer) + 1) : "0"; }
std::string highest(TypeId integer) { return std::to_string(top(integer)); }
std::string to_text(const ConstValue& v) { return (v.negative ? "-" : "") + std::to_string(v.magnitude); }

std::optional<ConstValue> calculate(Tok op, const ConstValue& a, const ConstValue& b) {
    constexpr std::uint64_t kMax = std::numeric_limits<std::uint64_t>::max();
    switch (op) {
    case Tok::Minus: return calculate(Tok::Plus, a, whole(b.magnitude, !b.negative));
    case Tok::Plus:
        if (a.negative == b.negative) {
            if (a.magnitude > kMax - b.magnitude) return std::nullopt;
            return whole(a.magnitude + b.magnitude, a.negative);
        }
        return a.magnitude >= b.magnitude ? whole(a.magnitude - b.magnitude, a.negative)
                                          : whole(b.magnitude - a.magnitude, b.negative);
    case Tok::Star:
        if (a.magnitude != 0 && b.magnitude > kMax / a.magnitude) return std::nullopt;
        return whole(a.magnitude * b.magnitude, a.negative != b.negative);
    case Tok::Slash:
        if (b.magnitude == 0) return std::nullopt;
        return whole(a.magnitude / b.magnitude, a.negative != b.negative);
    case Tok::Percent:
        if (b.magnitude == 0) return std::nullopt;
        return whole(a.magnitude % b.magnitude, a.negative);
    default: return std::nullopt;
    }
}

} // namespace gijk
