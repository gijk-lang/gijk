// Reads every message of the compiler and applies the rules of plan section 2.2.
#include "core/messages.hpp"

#include "check.hpp"

#include <cctype>
#include <set>

using namespace gijk;

namespace {

std::set<std::string> words_of(std::string_view text) {
    std::set<std::string> words;
    std::string word;
    for (const char c : std::string(text) + ' ') {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') {
            word += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        } else if (!word.empty()) {
            words.insert(word);
            if (word.size() > 3 && word.back() == 's') words.insert(word.substr(0, word.size() - 1));
            word.clear();
        }
    }
    return words;
}

// What is wrong with a message, or "" when it is fine.
std::string problem(const CodeInfo& m) {
    // Words of compiler writers. A Python user should not have to look them up.
    static constexpr std::string_view jargon[] = {"token",   "lexer",   "parser",     "parse",  "ast",
                                                  "lvalue",  "rvalue",  "identifier", "lexeme", "production",
                                                  "operand", "grammar", "nonterminal"};
    static constexpr std::string_view stage3[] = {
        "region",  "using",     "comptime",  "extern",    "effect",   "arena",     "lifetime",  "attribute",
        "vector",  "vec",       "simd",      "ffi",       "unsafe",   "baremetal", "receipt",   "hardware",
        "trusted", "constant_time", "c_import", "export_c", "unsafeffi", "unsafehw", "sandbox", "stackregion"};

    if (m.code.size() != 5 || (m.code[0] != 'E' && m.code[0] != 'W')) return "code is not E0xxx or W0xxx";
    if (m.code[1] != '0' || m.code.find_first_not_of("0123456789", 1) != std::string_view::npos)
        return "code is not E0xxx or W0xxx";
    if (m.title.empty() || m.label.empty()) return "title or label is missing";
    if (m.help.empty()) return "help is missing";

    for (const std::string_view text : {m.title, m.label, m.notes[0], m.notes[1], m.notes[2], m.help}) {
        if (text.empty()) continue;
        if (text.size() > 120) return "too long";
        if (text.back() == '.') return "ends with a full stop";
        for (std::size_t i = 0; i < text.size(); ++i)
            if (text[i] == '$' && (i + 1 == text.size() || !(std::isdigit(static_cast<unsigned char>(text[i + 1])) ||
                                                            text[i + 1] == 'F')))
                return "unknown placeholder";
        std::string own(text); // `.parse<i64>()` is a function that programs use, so its name may be there
        for (std::size_t at; (at = own.find(".parse<")) != std::string::npos;) own.erase(at, 7);
        for (std::size_t at; (at = own.find("`@test`")) != std::string::npos;) own.erase(at, 7); // everybody writes tests
        const std::set<std::string> words = words_of(own);
        for (const std::string_view w : jargon)
            if (words.contains(std::string(w))) return "compiler word: " + std::string(w);
        if (m.stage == Stage::WhenNeeded) continue;
        if (own.find('@') != std::string::npos) return "stage 3 word: @";
        for (const std::string_view w : stage3)
            if (words.contains(std::string(w))) return "stage 3 word: " + std::string(w);
    }
    return "";
}

void all_messages_follow_the_rules() {
    std::set<std::pair<std::string_view, std::string_view>> codes;
    for (const CodeInfo& m : kMessages) {
        const std::string found = problem(m);
        if (!found.empty()) std::printf("%.*s: ", static_cast<int>(m.code.size()), m.code.data());
        CHECK_SAME(found, "");
        CHECK(codes.emplace(m.code, m.variant).second); // no code twice
    }
}

// The scan itself must notice bad messages, or the test above would mean nothing.
void the_scan_finds_mistakes() {
    constexpr CodeInfo good{"E0001", Stage::FirstDay, "this text is never closed", "it starts here", {}, "add `\"`"};
    CHECK_SAME(problem(good), "");
    const auto with = [&](auto change) {
        CodeInfo m = good;
        change(m);
        return problem(m);
    };
    CHECK_SAME(with([](CodeInfo& m) { m.code = "X0001"; }), "code is not E0xxx or W0xxx");
    CHECK_SAME(with([](CodeInfo& m) { m.code = "E1001"; }), "code is not E0xxx or W0xxx");
    CHECK_SAME(with([](CodeInfo& m) { m.help = ""; }), "help is missing");
    CHECK_SAME(with([](CodeInfo& m) { m.title = "unexpected token"; }), "compiler word: token");
    CHECK_SAME(with([](CodeInfo& m) { m.notes[2] = "the Regions differ"; }), "stage 3 word: region");
    CHECK_SAME(with([](CodeInfo& m) { m.help = "add `@trusted`"; }), "stage 3 word: @");
    CHECK_SAME(with([](CodeInfo& m) { m.label = "costs $x"; }), "unknown placeholder");
    CHECK_SAME(with([](CodeInfo& m) { m.label = "ends."; }), "ends with a full stop");
    CHECK_SAME(with([](CodeInfo& m) { m.stage = Stage::FirstWeeks; m.help = "has an effect"; }),
               "stage 3 word: effect");
    CHECK_SAME(with([](CodeInfo& m) { m.stage = Stage::WhenNeeded; m.help = "use region `$0`"; }), "");
}

} // namespace

int main() {
    all_messages_follow_the_rules();
    the_scan_finds_mistakes();
    return check::result();
}
