#include "core/source.hpp"

#include "check.hpp"

using namespace gijk;

static void line_and_column() {
    const SourceFile file("a.gijk", "ab\ncd\r\n\nlast");
    CHECK(file.line_count() == 4);
    CHECK((file.line_col(0) == LineCol{1, 1}));
    CHECK((file.line_col(2) == LineCol{1, 3})); // the newline belongs to the line it ends
    CHECK((file.line_col(3) == LineCol{2, 1}));
    CHECK((file.line_col(7) == LineCol{3, 1}));
    CHECK((file.line_col(12) == LineCol{4, 5}));
    CHECK((file.line_col(4'000'000) == LineCol{4, 5})); // past the end counts as the end
    CHECK(file.line_text(1) == "ab");
    CHECK(file.line_text(2) == "cd");
    CHECK(file.line_text(3).empty());
    CHECK(file.line_text(4) == "last");
}

static void odd_files() {
    const SourceFile empty("empty", "");
    CHECK(empty.line_count() == 1);
    CHECK((empty.line_col(0) == LineCol{1, 1}));
    CHECK(empty.line_text(1).empty());

    const SourceFile newline("newline", "\n");
    CHECK(newline.line_count() == 2);
    CHECK((newline.line_col(1) == LineCol{2, 1}));
}

static void characters_not_bytes() {
    // "ў" is 2 bytes, "日" is 3, "😀" is 4.
    const SourceFile file("u.gijk", "ў日😀x");
    CHECK((file.line_col(2) == LineCol{1, 2}));
    CHECK((file.line_col(5) == LineCol{1, 3}));
    CHECK((file.line_col(9) == LineCol{1, 4}));
    CHECK((file.line_col(3) == LineCol{1, 2})); // inside "日"
}

static void decoder() {
    CHECK(utf8::decode("\xD1\x9E", 0).value == 0x45E);
    CHECK(utf8::decode("\xF4\x8F\xBF\xBF", 0).value == 0x10FFFF);
    for (const std::string_view bad : {"\x80", "\xC0\xAF", "\xE0\x80\xAF", "\xED\xA0\x80", "\xF4\x90\x80\x80",
                                       "\xF8\x88\x80\x80", "\xE6\x97", "\xE6x"}) {
        const utf8::Decoded c = utf8::decode(bad, 0);
        CHECK(!c.valid && c.length == 1 && c.value == 0xFFFD);
    }
}

static void manager() {
    SourceManager sources;
    const auto a = sources.add("a", "one");
    CHECK(a.has_value());
    const SourceFile& first = sources.file(*a);
    for (int i = 0; i < 100; ++i) sources.add("more", "text");
    CHECK(first.text() == "one" && sources.size() == 101);
    CHECK(SourceManager::fits(0xFFFF'FFFE));
    CHECK(!SourceManager::fits(0xFFFF'FFFF));
}

int main() {
    line_and_column();
    odd_files();
    characters_not_bytes();
    decoder();
    manager();
    return check::result();
}
