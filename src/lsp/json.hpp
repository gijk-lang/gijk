// JSON, as much as the language server protocol needs.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gijk::lsp {

class Json {
public:
    enum class Kind : std::uint8_t { Null, Bool, Number, Text, Array, Object };

    Json() = default;
    static Json boolean(bool b) { return Json(Kind::Bool, b ? "true" : "false"); }
    static Json number(std::uint64_t n) { return Json(Kind::Number, std::to_string(n)); }
    static Json text(std::string s) { return Json(Kind::Text, std::move(s)); }
    static Json array() { return Json(Kind::Array, ""); }
    static Json object() { return Json(Kind::Object, ""); }

    // Empty when the text is not JSON.
    static std::optional<Json> parse(std::string_view text);
    std::string write() const;

    Kind kind() const { return kind_; }
    bool is_text() const { return kind_ == Kind::Text; }
    // The value of a text, or an empty one for everything else.
    const std::string& str() const;
    // A whole number that is not negative, otherwise 0.
    std::uint32_t index() const;
    const std::vector<Json>& items() const { return items_; }
    // A part of an object. A missing one is null, so that calls can be chained.
    const Json& operator[](std::string_view name) const;

    Json& set(std::string name, Json value); // gives this object back
    Json& add(Json value);                   // gives this array back

private:
    Json(Kind kind, std::string text) : kind_(kind), text_(std::move(text)) {}
    struct Reader;
    void write(std::string& out) const;

    Kind kind_ = Kind::Null;
    std::string text_;               // a text, or a number and a bool as they were written
    std::vector<std::string> names_; // of the items of an object
    std::vector<Json> items_;
};

} // namespace gijk::lsp
