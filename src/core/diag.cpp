#include "core/diag.hpp"

#include "core/utf8.hpp"

#include <algorithm>
#include <cassert>
#include <iterator>
#include <utility>

namespace gijk {
namespace {

constexpr std::string_view kReplacement = "\xEF\xBF\xBD"; // U+FFFD

// ---- Characters on screen ---------------------------------------------------------------------

struct Range {
    char32_t first, last;
};

template <std::size_t N>
constexpr bool in_any(const Range (&ranges)[N], char32_t c) {
    for (const Range& r : ranges)
        if (c >= r.first && c <= r.last) return true;
    return false;
}

// Characters that move the cursor or reorder text. Printing them could hide what the code says.
constexpr bool is_unsafe(char32_t c) {
    constexpr Range ranges[] = {{0x00, 0x1F},     {0x7F, 0x9F},     {0x061C, 0x061C}, {0x200E, 0x200F},
                                {0x2028, 0x202E}, {0x2066, 0x2069}};
    return in_any(ranges, c);
}

// An approximation of Unicode widths that covers combining marks, CJK and emoji.
constexpr std::uint32_t width_of(char32_t c) {
    constexpr Range zero[] = {{0x0300, 0x036F}, {0x200B, 0x200D}, {0x2060, 0x2064},
                              {0x20D0, 0x20FF}, {0xFE00, 0xFE0F}, {0xFEFF, 0xFEFF}};
    constexpr Range wide[] = {{0x1100, 0x115F},   {0x2E80, 0x303E},   {0x3041, 0xA4CF},   {0xAC00, 0xD7A3},
                              {0xF900, 0xFAFF},   {0xFE30, 0xFE6F},   {0xFF00, 0xFF60},   {0xFFE0, 0xFFE6},
                              {0x1F300, 0x1F64F}, {0x1F680, 0x1F6FF}, {0x1F900, 0x1F9FF}, {0x20000, 0x3FFFD}};
    if (c < 0x300) return 1;
    if (in_any(zero, c)) return 0;
    return in_any(wide, c) ? 2 : 1;
}

struct Cell {
    std::string_view text;
    std::uint32_t byte; // offset in the line
    std::uint32_t column;
    std::uint32_t width;
};

// One source line, split into what each character looks like on screen.
class ScreenLine {
public:
    explicit ScreenLine(std::string_view line) : bytes_(static_cast<std::uint32_t>(line.size())) {
        cells_.reserve(line.size());
        for (std::uint32_t at = 0; at < bytes_;) {
            const utf8::Decoded c = utf8::decode(line, at);
            Cell cell{line.substr(at, c.length), at, width_, width_of(c.value)};
            if (c.value == '\t') {
                cell.text = "    ";
                cell.width = 4;
            } else if (!c.valid || is_unsafe(c.value)) {
                cell.text = kReplacement;
                cell.width = 1;
            }
            cells_.push_back(cell);
            width_ += cell.width;
            at += c.length;
        }
    }

    std::uint32_t width() const { return width_; }

    // Where the character that contains this byte begins. Past the end: the width of the line.
    std::uint32_t column_of(std::uint32_t byte) const {
        if (byte >= bytes_) return width_;
        const auto next = std::upper_bound(cells_.begin(), cells_.end(), byte,
                                           [](std::uint32_t b, const Cell& c) { return b < c.byte; });
        return std::prev(next)->column;
    }

    // Where the last character of a range that ends before this byte ends.
    std::uint32_t column_after(std::uint32_t byte) const {
        const auto next = std::lower_bound(cells_.begin(), cells_.end(), byte,
                                           [](const Cell& c, std::uint32_t b) { return c.byte < b; });
        return next == cells_.end() ? width_ : next->column;
    }

    // The characters in columns [from, to). A wide character cut by an edge becomes spaces.
    std::string slice(std::uint32_t from, std::uint32_t to) const {
        std::string out;
        for (const Cell& c : cells_) {
            const std::uint32_t end = c.column + c.width;
            if (c.column >= from && end <= to) out += c.text;
            else if (c.column < to && end > from) out.append(std::min(end, to) - std::max(c.column, from), ' ');
        }
        return out;
    }

private:
    std::vector<Cell> cells_;
    std::uint32_t bytes_;
    std::uint32_t width_ = 0;
};

// The part of a line that is shown: columns [from, to), with "..." where something is left out.
struct Window {
    static constexpr std::string_view kCut = "...";

    std::uint32_t from, to;
    bool cut_left, cut_right;

    // Keeps [first, last) in view, or its beginning when it is wider than the window.
    static Window around(std::uint32_t line_width, std::uint32_t max, std::uint32_t first, std::uint32_t last) {
        if (line_width <= max) return {0, line_width, false, false};
        const std::uint32_t room = room_in(max);
        const std::uint32_t spare = last - first < room ? room - (last - first) : 0;
        const std::uint32_t from = std::min(first - std::min(first, spare / 2), line_width - room);
        return {from, from + room, from > 0, from + room < line_width};
    }

    static std::uint32_t room_in(std::uint32_t max) {
        return max - 2 * static_cast<std::uint32_t>(kCut.size());
    }

    std::uint32_t shift(std::uint32_t column) const {
        const std::uint32_t inside = std::clamp(column, from, to) - from;
        return inside + (cut_left ? static_cast<std::uint32_t>(kCut.size()) : 0);
    }

    std::string text(const ScreenLine& line) const {
        std::string out;
        if (cut_left) out += kCut;
        out += line.slice(from, to);
        if (cut_right) out += kCut;
        return out;
    }
};

// Text from the program or the file system, made safe to print on one line.
std::string clean(std::string_view text) {
    std::string out;
    for (std::size_t at = 0; at < text.size();) {
        const utf8::Decoded c = utf8::decode(text, at);
        if (c.value == '\n' || c.value == '\t') out += ' ';
        else if (!c.valid || is_unsafe(c.value)) out += kReplacement;
        else out += text.substr(at, c.length);
        at += c.length;
    }
    return out;
}

// ---- Message texts ----------------------------------------------------------------------------

// The first fixed line after its edits, for $F. Edits on other lines are left out.
std::string fixed_line(const SourceManager& sources, const Diagnostic& d) {
    assert(!d.fixes().empty() && "a help text with $F needs a fix");
    if (d.fixes().empty()) return {};
    const Span first = d.fixes().front().span;
    const SourceFile& file = sources.file(first.file);
    const std::uint32_t line = file.line_of(first.start);
    const std::uint32_t start = file.line_start(line);
    const std::string_view text = file.line_text(line);

    std::vector<FixIt> here;
    for (const FixIt& f : d.fixes()) {
        if (f.span.file != first.file || f.span.start < start || f.span.end > start + text.size()) continue;
        here.push_back({{first.file, f.span.start - start, f.span.end - start}, f.replacement});
    }
    std::string fixed = clean(apply_fixes(text, here).value_or(std::string(text)));
    const std::size_t code = std::min(fixed.find_first_not_of(' '), fixed.size());
    fixed.erase(0, code);
    fixed.erase(fixed.find_last_not_of(' ') + 1);

    const ScreenLine screen(fixed);
    const std::uint32_t at = static_cast<std::uint32_t>(std::min<std::size_t>(
        fixed.size(), first.start - start > code ? first.start - start - code : 0));
    const std::uint32_t column = screen.column_of(at);
    return Window::around(screen.width(), 80, column, column).text(screen);
}

std::string fill(std::string_view text, const SourceManager& sources, const Diagnostic& d) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char next = i + 1 < text.size() ? text[i + 1] : '\0';
        if (text[i] == '$' && next >= '0' && next <= '9') {
            const auto index = static_cast<std::size_t>(next - '0');
            assert(index < d.args().size() && "report() was given too few values");
            if (index < d.args().size()) out += clean(d.args()[index]);
            ++i;
        } else if (text[i] == '$' && next == 'F') {
            out += fixed_line(sources, d);
            ++i;
        } else {
            out += text[i];
        }
    }
    return out;
}

// ---- Terminal ---------------------------------------------------------------------------------

struct Mark {
    std::uint32_t first, last; // columns [first, last), never empty
    bool main;
    std::string label;
};

std::string trimmed(std::string row) {
    row.erase(row.find_last_not_of(' ') + 1);
    return row;
}

class Excerpt {
public:
    Excerpt(std::string& out, std::uint32_t max_columns, std::size_t number_width)
        : out_(out), max_columns_(max_columns), number_width_(number_width) {}

    void row(std::string_view number, std::string_view text) {
        std::string line(1 + number_width_ - number.size(), ' ');
        line += number;
        line += " | ";
        line += text;
        out_ += trimmed(std::move(line));
        out_ += '\n';
    }

    // One source line with its marks. Marks too far apart for one window get a row each.
    void source_line(const SourceFile& file, std::uint32_t line, std::vector<Mark> marks) {
        const ScreenLine screen(file.line_text(line));
        std::stable_sort(marks.begin(), marks.end(),
                         [](const Mark& a, const Mark& b) { return a.first < b.first; });
        for (std::size_t i = 0; i < marks.size();) {
            const std::uint32_t first = marks[i].first;
            std::uint32_t last = marks[i].last;
            std::size_t end = i + 1;
            while (end < marks.size() && (screen.width() <= max_columns_ ||
                                          marks[end].last - first <= Window::room_in(max_columns_))) {
                last = std::max(last, marks[end].last);
                ++end;
            }
            const Window window = Window::around(screen.width(), max_columns_, first, last);
            row(std::to_string(line), window.text(screen));

            std::vector<Mark> shown(marks.begin() + static_cast<std::ptrdiff_t>(i),
                                    marks.begin() + static_cast<std::ptrdiff_t>(end));
            for (Mark& m : shown) {
                m.first = window.shift(m.first);
                m.last = std::max(window.shift(m.last), m.first + 1);
            }
            underline(shown);
            i = end;
        }
    }

private:
    // `marks` are sorted by their first column.
    void underline(const std::vector<Mark>& marks) {
        std::uint32_t end = 0;
        for (const Mark& m : marks) end = std::max(end, m.last);
        std::string line(end, ' ');
        for (const bool main : {false, true}) // the main mark is drawn over the notes
            for (const Mark& m : marks)
                if (m.main == main)
                    std::fill(line.begin() + m.first, line.begin() + m.last, main ? '^' : '-');

        // The last label fits next to its mark, unless another mark reaches further.
        std::size_t left = marks.size();
        if (marks.back().last == end) {
            line += ' ';
            line += marks.back().label;
            --left;
        }
        row("", line);

        // The others go below, from right to left, so no label crosses a connecting line.
        while (left > 0) {
            row("", connectors(marks, left));
            --left;
            std::string label = connectors(marks, left);
            if (label.size() > marks[left].first) label.resize(marks[left].first);
            label.resize(marks[left].first, ' ');
            row("", label + marks[left].label);
        }
    }

    static std::string connectors(const std::vector<Mark>& marks, std::size_t count) {
        std::string line;
        for (std::size_t i = 0; i < count; ++i) {
            line.resize(marks[i].first, ' ');
            line += '|';
        }
        return line;
    }

    std::string& out_;
    std::uint32_t max_columns_;
    std::size_t number_width_;
};

struct Place {
    Span span;
    bool main;
    std::string label;
};

Mark mark_on_line(const SourceFile& file, std::uint32_t line, const Place& place) {
    const std::uint32_t start = file.line_start(line);
    const ScreenLine screen(file.line_text(line));
    // A span over several lines is marked to the end of its first line.
    const std::uint32_t first = screen.column_of(place.span.start - start);
    const std::uint32_t last = place.span.end > place.span.start ? screen.column_after(place.span.end - start) : first;
    return {first, std::max(last, first + 1), place.main, place.label};
}

void render(std::string& out, const SourceManager& sources, const Diagnostic& d, std::uint32_t max_columns) {
    const CodeInfo& info = d.info();
    out += info.is_error() ? "error[" : "warning[";
    out += info.code;
    out += "]: ";
    out += fill(info.title, sources, d);
    out += '\n';

    std::vector<Place> places;
    places.push_back({d.span(), true, fill(info.label, sources, d)});
    for (const Diagnostic::Note& n : d.notes())
        places.push_back({n.span, false, "note: " + fill(info.notes[n.index], sources, d)});

    // The file of the main span comes first, then the others in the order of their notes.
    std::vector<FileId> files;
    std::size_t number_width = 1;
    for (Place& p : places) {
        const SourceFile& file = sources.file(p.span.file);
        p.span.start = std::min(p.span.start, file.size());
        p.span.end = std::clamp(p.span.end, p.span.start, file.size());
        number_width = std::max(number_width, std::to_string(file.line_of(p.span.start)).size());
        if (std::find(files.begin(), files.end(), p.span.file) == files.end()) files.push_back(p.span.file);
    }

    Excerpt excerpt(out, max_columns, number_width);
    for (const FileId id : files) {
        const SourceFile& file = sources.file(id);
        std::vector<const Place*> here;
        for (const Place& p : places)
            if (p.span.file == id) here.push_back(&p);

        const LineCol at = file.line_col(here.front()->span.start);
        out.append(number_width + 1, ' ');
        out += id == d.span().file ? "--> " : "::: ";
        out += clean(file.name()) + ':' + std::to_string(at.line) + ':' + std::to_string(at.column) + '\n';
        excerpt.row("", "");

        std::stable_sort(here.begin(), here.end(), [&](const Place* a, const Place* b) {
            return file.line_of(a->span.start) < file.line_of(b->span.start);
        });
        for (std::size_t i = 0; i < here.size();) {
            const std::uint32_t line = file.line_of(here[i]->span.start);
            std::vector<Mark> marks;
            for (; i < here.size() && file.line_of(here[i]->span.start) == line; ++i)
                marks.push_back(mark_on_line(file, line, *here[i]));
            excerpt.source_line(file, line, std::move(marks));
        }
    }

    out.append(number_width + 2, ' ');
    out += "= help: " + fill(info.help, sources, d) + '\n';
}

// ---- JSON -------------------------------------------------------------------------------------

void json_field(std::string& out, std::string_view name, std::string_view value) {
    json_string(out, name);
    out += ':';
    json_string(out, value);
}

void json_position(std::string& out, const SourceFile& file, std::uint32_t offset) {
    offset = std::min(offset, file.size());
    const LineCol at = file.line_col(offset);
    out += "{\"byte\":" + std::to_string(offset) + ",\"line\":" + std::to_string(at.line) +
           ",\"column\":" + std::to_string(at.column) + '}';
}

void json_span(std::string& out, const SourceManager& sources, Span span) {
    const SourceFile& file = sources.file(span.file);
    out += "\"span\":{";
    json_field(out, "file", file.name());
    out += ",\"start\":";
    json_position(out, file, span.start);
    out += ",\"end\":";
    json_position(out, file, std::max(span.start, span.end));
    out += '}';
}

void json_diagnostic(std::string& out, const SourceManager& sources, const Diagnostic& d) {
    const CodeInfo& info = d.info();
    out += '{';
    json_field(out, "severity", info.is_error() ? "error" : "warning");
    out += ',';
    json_field(out, "code", info.code);
    out += ',';
    json_field(out, "message", fill(info.title, sources, d));
    out += ',';
    json_field(out, "label", fill(info.label, sources, d));
    out += ',';
    json_span(out, sources, d.span());
    out += ",\"notes\":[";
    for (const Diagnostic::Note& n : d.notes()) {
        if (&n != d.notes().data()) out += ',';
        out += '{';
        json_field(out, "message", fill(info.notes[n.index], sources, d));
        out += ',';
        json_span(out, sources, n.span);
        out += '}';
    }
    out += "],";
    json_field(out, "help", fill(info.help, sources, d));
    out += ",\"fixes\":[";
    for (const FixIt& f : d.fixes()) {
        if (&f != d.fixes().data()) out += ',';
        out += '{';
        json_span(out, sources, f.span);
        out += ',';
        json_field(out, "replacement", f.replacement);
        out += '}';
    }
    out += "]}";
}

} // namespace

// ---- Public interface -------------------------------------------------------------------------

void json_string(std::string& out, std::string_view text) {
    constexpr char hex[] = "0123456789abcdef";
    out += '"';
    for (std::size_t at = 0; at < text.size();) {
        const utf8::Decoded c = utf8::decode(text, at);
        if (!c.valid) {
            out += "\\ufffd";
        } else if (c.value == '"' || c.value == '\\') {
            out += '\\';
            out += static_cast<char>(c.value);
        } else if (c.value == '\n') {
            out += "\\n";
        } else if (c.value < 0x20 || c.value == 0x7F) {
            out += "\\u00";
            out += hex[c.value >> 4];
            out += hex[c.value & 15];
        } else {
            out += text.substr(at, c.length);
        }
        at += c.length;
    }
    out += '"';
}

std::optional<std::string> apply_fixes(std::string_view text, std::span<const FixIt> fixes) {
    std::vector<const FixIt*> order;
    for (const FixIt& f : fixes) order.push_back(&f);
    std::stable_sort(order.begin(), order.end(), [](const FixIt* a, const FixIt* b) {
        return a->span.start != b->span.start ? a->span.start < b->span.start : a->span.end < b->span.end;
    });

    std::string out;
    std::size_t done = 0;
    for (const FixIt* f : order) {
        if (f->span.start < done || f->span.end < f->span.start || f->span.end > text.size()) return std::nullopt;
        out += text.substr(done, f->span.start - done);
        out += f->replacement;
        done = f->span.end;
    }
    out += text.substr(done);
    return out;
}

Diagnostic& Diagnostic::note(std::size_t index, Span at) {
    assert(index < info_->notes.size() && !info_->notes[index].empty());
    notes_.push_back({at, index});
    return *this;
}

Diagnostic& Diagnostic::fix(Span at, std::string replacement) {
    fixes_.push_back({at, std::move(replacement)});
    return *this;
}

Diagnostic& DiagnosticEngine::report(const CodeInfo& info, Span at, std::vector<std::string> args) {
    if (info.is_error()) ++errors_;
    return diagnostics_.emplace_back(info, at, std::move(args));
}

std::string DiagnosticEngine::render_terminal(std::uint32_t max_columns) const {
    max_columns = std::max(max_columns, 20u); // a window needs room for "..." on both sides
    std::string out;
    for (const Diagnostic& d : diagnostics_) {
        if (!out.empty()) out += '\n';
        render(out, *sources_, d, max_columns);
    }
    return out;
}

std::string DiagnosticEngine::in_words(std::string_view text, const Diagnostic& d) const { return fill(text, *sources_, d); }

std::string DiagnosticEngine::render_json() const {
    std::string out = "{\"diagnostics\":[";
    for (const Diagnostic& d : diagnostics_) {
        if (&d != &diagnostics_.front()) out += ',';
        json_diagnostic(out, *sources_, d);
    }
    out += "],\"errors\":" + std::to_string(error_count()) + ",\"warnings\":" + std::to_string(warning_count()) + "}\n";
    return out;
}

} // namespace gijk
