// Source files, and the way from a byte offset to a line and column.
#pragma once

#include "core/utf8.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gijk {

using FileId = std::uint32_t;

// Bytes [start, end) of one file.
struct Span {
    FileId file = 0;
    std::uint32_t start = 0;
    std::uint32_t end = 0;

    friend bool operator==(const Span&, const Span&) = default;
};

// Both count from 1. A column is one Unicode character, not one byte.
struct LineCol {
    std::uint32_t line = 1;
    std::uint32_t column = 1;

    friend bool operator==(const LineCol&, const LineCol&) = default;
};

class SourceFile {
public:
    SourceFile(std::string name, std::string text) : name_(std::move(name)), text_(std::move(text)) {
        line_starts_.push_back(0);
        for (std::size_t at = text_.find('\n'); at != std::string::npos; at = text_.find('\n', at + 1))
            line_starts_.push_back(static_cast<std::uint32_t>(at + 1));
    }

    std::string_view name() const { return name_; }
    std::string_view text() const { return text_; }
    std::uint32_t size() const { return static_cast<std::uint32_t>(text_.size()); }
    std::uint32_t line_count() const { return static_cast<std::uint32_t>(line_starts_.size()); }

    // Line number of a byte. Offsets past the end count as the end.
    std::uint32_t line_of(std::uint32_t offset) const {
        const auto after = std::upper_bound(line_starts_.begin(), line_starts_.end(), std::min(offset, size()));
        return static_cast<std::uint32_t>(after - line_starts_.begin());
    }

    std::uint32_t line_start(std::uint32_t line) const {
        assert(line >= 1 && line <= line_count());
        return line_starts_[line - 1];
    }

    // The line without its "\n" or "\r\n".
    std::string_view line_text(std::uint32_t line) const {
        const std::uint32_t start = line_start(line);
        std::string_view rest = text().substr(start);
        if (line < line_count()) {
            rest = rest.substr(0, line_starts_[line] - 1 - start);
            if (rest.ends_with('\r')) rest.remove_suffix(1);
        }
        return rest;
    }

    LineCol line_col(std::uint32_t offset) const {
        offset = std::min(offset, size());
        const std::uint32_t line = line_of(offset);
        const std::string_view all = text();
        std::uint32_t column = 1;
        std::size_t at = line_start(line);
        while (at < offset) {
            at += utf8::decode(all, at).length;
            if (at <= offset) ++column; // an offset inside a character belongs to that character
        }
        return {line, column};
    }

private:
    std::string name_;
    std::string text_;
    std::vector<std::uint32_t> line_starts_;
};

class SourceManager {
public:
    // Offsets are 32-bit, and one value is kept free so that "one past the end" always fits.
    static constexpr std::size_t kMaxFileSize = std::numeric_limits<std::uint32_t>::max() - 1;
    static constexpr bool fits(std::size_t bytes) { return bytes <= kMaxFileSize; }

    // Empty when the file is too large.
    std::optional<FileId> add(std::string name, std::string text) {
        if (!fits(text.size())) return std::nullopt;
        files_.emplace_back(std::move(name), std::move(text));
        return static_cast<FileId>(files_.size() - 1);
    }

    // References stay valid when more files are added.
    const SourceFile& file(FileId id) const {
        assert(id < files_.size());
        return files_[id];
    }

    std::size_t size() const { return files_.size(); }

private:
    std::deque<SourceFile> files_;
};

} // namespace gijk
