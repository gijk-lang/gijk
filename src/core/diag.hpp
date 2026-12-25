// Collects errors and warnings, and turns them into terminal text or JSON. Nothing here prints.
#pragma once

#include "core/messages.hpp"
#include "core/source.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gijk {

// Replace the bytes of `span` with `replacement`. An empty span inserts.
struct FixIt {
    Span span;
    std::string replacement;
};

// `text` after all edits. Empty when two edits overlap or one is outside the text.
std::optional<std::string> apply_fixes(std::string_view text, std::span<const FixIt> fixes);

class Diagnostic {
public:
    struct Note {
        Span span;
        std::size_t index; // which of CodeInfo::notes
    };

    Diagnostic(const CodeInfo& info, Span at, std::vector<std::string> args)
        : info_(&info), at_(at), args_(std::move(args)) {}

    // Both return the diagnostic, so calls can be chained.
    Diagnostic& note(std::size_t index, Span at);
    Diagnostic& fix(Span at, std::string replacement);
    // The fix works, but so would others: `gijk fix` leaves the choice to the programmer.
    Diagnostic& has_other_choices() { other_choices_ = true; return *this; }

    const CodeInfo& info() const { return *info_; }
    Span span() const { return at_; }
    std::span<const std::string> args() const { return args_; }
    std::span<const Note> notes() const { return notes_; }
    std::span<const FixIt> fixes() const { return fixes_; }
    bool other_choices() const { return other_choices_; }

private:
    const CodeInfo* info_;
    Span at_;
    std::vector<std::string> args_;
    std::vector<Note> notes_;
    std::vector<FixIt> fixes_;
    bool other_choices_ = false;
};

// Adds `text` with quotes, as JSON wants it.
void json_string(std::string& out, std::string_view text);

class DiagnosticEngine {
public:
    // `sources` must outlive the engine.
    explicit DiagnosticEngine(const SourceManager& sources) : sources_(&sources) {}

    // `info` must outlive the engine; use msg("E0302"). The result stays valid when more are reported.
    Diagnostic& report(const CodeInfo& info, Span at, std::vector<std::string> args = {});

    const std::deque<Diagnostic>& all() const { return diagnostics_; }
    std::size_t error_count() const { return errors_; }
    std::size_t warning_count() const { return diagnostics_.size() - errors_; }
    bool has_errors() const { return errors_ != 0; }

    // Source lines wider than `max_columns` are shown as a window around the marked part.
    std::string render_terminal(std::uint32_t max_columns = 100) const;
    std::string render_json() const;
    // One of the texts in `d.info()`, with its values filled in.
    std::string in_words(std::string_view text, const Diagnostic& d) const;

private:
    const SourceManager* sources_;
    std::deque<Diagnostic> diagnostics_;
    std::size_t errors_ = 0;
};

} // namespace gijk
