#include "lsp/json.hpp"

#include "core/diag.hpp"

#include <charconv>

namespace gijk::lsp {

namespace {
const Json kNull;
const std::string kEmpty;
constexpr unsigned kMaxDepth = 100;

void append_utf8(std::string& out, char32_t c) {
    const auto byte = [&](char32_t b) { out += static_cast<char>(static_cast<unsigned char>(b)); };
    if (c < 0x80) return byte(c);
    if (c < 0x800) return byte(0xC0 | c >> 6), byte(0x80 | (c & 0x3F));
    if (c < 0x10000) return byte(0xE0 | c >> 12), byte(0x80 | (c >> 6 & 0x3F)), byte(0x80 | (c & 0x3F));
    byte(0xF0 | c >> 18), byte(0x80 | (c >> 12 & 0x3F)), byte(0x80 | (c >> 6 & 0x3F)), byte(0x80 | (c & 0x3F));
}
} // namespace

struct Json::Reader {
    std::string_view text;
    std::size_t at = 0;

    void space() {
        while (at < text.size() && (text[at] == ' ' || text[at] == '\t' || text[at] == '\n' || text[at] == '\r')) ++at;
    }
    bool take(char c) {
        space();
        if (at == text.size() || text[at] != c) return false;
        ++at;
        return true;
    }
    bool word(std::string_view w) {
        if (!text.substr(at).starts_with(w)) return false;
        at += w.size();
        return true;
    }
    std::optional<std::uint32_t> hex() {
        if (text.size() - at < 4) return std::nullopt;
        std::uint32_t out = 0;
        const char* end = text.data() + at + 4;
        const auto [stop, error] = std::from_chars(text.data() + at, end, out, 16);
        if (error != std::errc() || stop != end) return std::nullopt;
        at += 4;
        return out;
    }
    std::optional<std::string> string() {
        if (!take('"')) return std::nullopt;
        std::string out;
        while (at < text.size()) {
            const char c = text[at++];
            if (c == '"') return out;
            if (static_cast<unsigned char>(c) < 0x20) return std::nullopt;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (at == text.size()) return std::nullopt;
            switch (text[at++]) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                const std::optional<std::uint32_t> first = hex();
                if (!first) return std::nullopt;
                char32_t code = *first;
                if (code >= 0xD800 && code < 0xDC00 && word("\\u")) {
                    const std::optional<std::uint32_t> second = hex();
                    if (!second) return std::nullopt;
                    code = *second >= 0xDC00 && *second < 0xE000 ? 0x10000 + ((code - 0xD800) << 10) + (*second - 0xDC00) : 0xFFFD;
                }
                if (code >= 0xD800 && code < 0xE000) code = 0xFFFD; // half of a character
                append_utf8(out, code);
                break;
            }
            default: return std::nullopt;
            }
        }
        return std::nullopt;
    }
    std::optional<Json> value(unsigned depth) {
        space();
        if (at == text.size() || depth > kMaxDepth) return std::nullopt;
        switch (text[at]) {
        case 'n': return word("null") ? std::optional(Json()) : std::nullopt;
        case 't': return word("true") ? std::optional(boolean(true)) : std::nullopt;
        case 'f': return word("false") ? std::optional(boolean(false)) : std::nullopt;
        case '"': {
            std::optional<std::string> s = string();
            return s ? std::optional(Json::text(std::move(*s))) : std::nullopt;
        }
        case '[': {
            ++at;
            Json out = array();
            if (take(']')) return out;
            do {
                std::optional<Json> item = value(depth + 1);
                if (!item) return std::nullopt;
                out.add(std::move(*item));
            } while (take(','));
            return take(']') ? std::optional(std::move(out)) : std::nullopt;
        }
        case '{': {
            ++at;
            Json out = object();
            if (take('}')) return out;
            do {
                std::optional<std::string> name = string();
                if (!name || !take(':')) return std::nullopt;
                std::optional<Json> item = value(depth + 1);
                if (!item) return std::nullopt;
                out.set(std::move(*name), std::move(*item));
            } while (take(','));
            return take('}') ? std::optional(std::move(out)) : std::nullopt;
        }
        default: {
            const char* start = text.data() + at;
            if (*start != '-' && (*start < '0' || *start > '9')) return std::nullopt;
            std::size_t end = at;
            while (end < text.size() && std::string_view("0123456789+-.eE").find(text[end]) != std::string_view::npos) ++end;
            Json out(Kind::Number, std::string(text.substr(at, end - at)));
            at = end;
            return out;
        }
        }
    }
};

std::optional<Json> Json::parse(std::string_view text) {
    Reader r{text};
    std::optional<Json> out = r.value(0);
    r.space();
    return r.at == text.size() ? out : std::nullopt;
}

std::string Json::write() const {
    std::string out;
    write(out);
    return out;
}

void Json::write(std::string& out) const {
    switch (kind_) {
    case Kind::Null: out += "null"; break;
    case Kind::Bool: case Kind::Number: out += text_; break;
    case Kind::Text: json_string(out, text_); break;
    case Kind::Array: case Kind::Object: {
        const bool object = kind_ == Kind::Object;
        out += object ? '{' : '[';
        for (std::size_t i = 0; i < items_.size(); ++i) {
            if (i != 0) out += ',';
            if (object) {
                json_string(out, names_[i]);
                out += ':';
            }
            items_[i].write(out);
        }
        out += object ? '}' : ']';
    }
    }
}

const std::string& Json::str() const { return is_text() ? text_ : kEmpty; }

std::uint32_t Json::index() const {
    std::uint32_t out = 0;
    if (kind_ != Kind::Number) return 0;
    const auto [stop, error] = std::from_chars(text_.data(), text_.data() + text_.size(), out);
    return error == std::errc() && stop == text_.data() + text_.size() ? out : 0;
}

const Json& Json::operator[](std::string_view name) const {
    for (std::size_t i = 0; i < names_.size(); ++i)
        if (names_[i] == name) return items_[i];
    return kNull;
}

Json& Json::set(std::string name, Json value) {
    names_.push_back(std::move(name));
    items_.push_back(std::move(value));
    return *this;
}

Json& Json::add(Json value) {
    items_.push_back(std::move(value));
    return *this;
}

} // namespace gijk::lsp
