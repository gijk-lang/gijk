// Every message the compiler can show, in one table. tests/test_messages.cpp reads all of them.
//
// In a text, $0 to $9 are the values given to report(), and $F is the source line after the fixes.
// Write for a Python user: plain words first, then the fixed line when it is known.
#pragma once

#include <array>
#include <cstdint>
#include <cstdlib>
#include <string_view>

namespace gijk {

// When a learner meets the feature (plan section 2.2). Messages of stages 1 and 2 never use a stage 3 word.
enum class Stage : std::uint8_t { FirstDay = 1, FirstWeeks = 2, WhenNeeded = 3 };

struct CodeInfo {
    std::string_view code; // "E0302" is an error, "W0001" is a warning
    Stage stage;
    std::string_view title;
    std::string_view label; // next to the main span
    std::array<std::string_view, 3> notes;
    std::string_view help;

    constexpr bool is_error() const { return code.starts_with('E'); }
};

inline constexpr std::array kMessages{
    // ---- Lexer: how the text of a file is written ----
    CodeInfo{
        "E0001",
        Stage::FirstDay,
        "this file is not saved as UTF-8 text",
        "this byte is not valid text",
        {},
        "choose UTF-8 as the encoding in your editor and save the file again",
    },
    CodeInfo{
        "E0002",
        Stage::FirstDay,
        "Gijk code uses spaces, not tabs",
        "this is a tab",
        {},
        "replace every tab with 4 spaces",
    },
    // $0 spaces found, $1 spaces expected
    CodeInfo{
        "E0003",
        Stage::FirstDay,
        "this line starts too far to the right",
        "found $0 spaces before it, but the block it belongs to has $1",
        {},
        "remove the extra spaces, or end the line above with `:` to start a new block",
    },
    CodeInfo{
        "E0004",
        Stage::FirstDay,
        "this line does not line up with any block above it",
        "found $0 spaces before it, and the nearest block has $1",
        {},
        "use $1 spaces, or line it up with the block it belongs to",
    },
    CodeInfo{
        "E0005",
        Stage::FirstDay,
        "this block is empty",
        "a block starts here, but the next line is not indented",
        {},
        "write at least one line below it, 4 spaces further to the right",
    },
    // $0 style of this block, $1 style of the first block
    CodeInfo{
        "E0006",
        Stage::FirstDay,
        "this file mixes `:` blocks and `{ }` blocks",
        "this block uses `$0`",
        {"the first block uses `$1`"},
        "use `$1` for every block in this file",
    },
    CodeInfo{
        "E0007",
        Stage::FirstDay,
        "a `:` block cannot be inside `{ }`",
        "this block starts with `:`",
        {"this `{` is still open"},
        "write `{` instead of `:`, and `}` after the last line of the block",
    },
    CodeInfo{
        "E0008",
        Stage::FirstDay,
        "this text has no closing quote",
        "the text starts here",
        {},
        "add `\"` where the text ends, on the same line",
    },
    CodeInfo{
        "E0009",
        Stage::FirstWeeks,
        "this raw text has no closing quote",
        "the text starts here",
        {},
        "add `\"` where the text ends",
    },
    CodeInfo{
        "E0010",
        Stage::FirstDay,
        "this `{` in a text is never closed",
        "a value starts here",
        {},
        "add `}` after the value, or write `{{` to show a plain brace",
    },
    CodeInfo{
        "E0011",
        Stage::FirstDay,
        "there is no value between these braces",
        "this is empty",
        {},
        "put a value inside, or write `{{}}` to show plain braces",
    },
    CodeInfo{
        "E0012",
        Stage::FirstDay,
        "this `}` in a text closes nothing",
        "there is no `{` before it",
        {},
        "write `}}` to show a plain brace: `$F`",
    },
    // $0 opening bracket, $1 closing bracket
    CodeInfo{
        "E0013",
        Stage::FirstDay,
        "this `$0` is never closed",
        "it opens here",
        {"the file ends here", "a new statement starts here"},
        "add the missing `$1`",
    },
    // $0 found, $1 opening bracket, $2 its closing bracket
    CodeInfo{
        "E0014",
        Stage::FirstDay,
        "`$0` cannot close `$1`",
        "expected `$2` here",
        {"this `$1` is still open"},
        "write `$2` first",
    },
    // $0 closing bracket, $1 its opening bracket
    CodeInfo{
        "E0015",
        Stage::FirstDay,
        "this `$0` closes nothing",
        "there is no open `$1` before it",
        {},
        "remove it, or add the missing `$1`",
    },
    CodeInfo{
        "E0016",
        Stage::FirstDay,
        "this comment is never closed",
        "it starts here",
        {},
        "add `*/` at its end; a comment inside a comment needs its own `*/`",
    },
    CodeInfo{
        "E0017",
        Stage::FirstDay,
        "a comment starts with `//` in Gijk",
        "`#` has no meaning here",
        {},
        "write it like this: `$F`",
    },
    CodeInfo{
        "E0018",
        Stage::FirstDay,
        "text uses double quotes in Gijk",
        "this is a single quote",
        {},
        "write `\"` on both sides of the text",
    },
    CodeInfo{
        "E0019",
        Stage::FirstDay,
        "`$0` cannot be used as a name",
        "it has a character that names cannot have",
        {},
        "use the letters a to z, digits and `_`; other letters are fine in text and comments",
    },
    CodeInfo{
        "E0020",
        Stage::FirstDay,
        "`$0` is not a number",
        "letters and digits are mixed here",
        {},
        "a name cannot start with a digit, and a number ends before the first letter",
    },
    CodeInfo{
        "E0021",
        Stage::FirstDay,
        "`$0` has no meaning in Gijk code",
        "this character is not allowed here",
        {},
        "remove it, or put it inside a text: `\"$0\"`",
    },

    // ---- Parser: how statements and declarations are built ----
    // $0 what is needed, $1 what is there
    CodeInfo{
        "E0101",
        Stage::FirstDay,
        "$0 is missing here",
        "found $1 instead",
        {},
        "look for something missing or left over just before this place",
    },
    CodeInfo{
        "E0102",
        Stage::FirstDay,
        "this line needs a `:` at its end",
        "add `:` here",
        {},
        "write it like this: `$F`",
    },
    CodeInfo{
        "E0103",
        Stage::FirstDay,
        "a block starts on its own line",
        "more code follows this `:`",
        {},
        "move the rest to the next line, 4 spaces further to the right",
    },
    // $0 the word
    CodeInfo{
        "E0104",
        Stage::FirstDay,
        "`$0` is a reserved word, so it cannot be a name",
        "a name is needed here",
        {},
        "choose another name, for example `$0_`",
    },
    CodeInfo{
        "E0105",
        Stage::FirstDay,
        "this line is outside every function",
        "only declarations such as `fn`, `struct` and `import` can be here",
        {},
        "put it inside a function: programs start in `pub fn main():`",
    },
    CodeInfo{
        "E0106",
        Stage::FirstDay,
        "only two values can be compared at a time",
        "this is a second comparison",
        {},
        "join two comparisons with `and`, as in `a < b and b < c`",
    },
    CodeInfo{
        "E0107",
        Stage::FirstDay,
        "a comparison has a space on both sides of `<`",
        "without a space, this starts a type, as in `List<i32>`",
        {},
        "write it like this: `$F`",
    },
    CodeInfo{
        "E0108",
        Stage::FirstDay,
        "there is no space between a function and its `(`",
        "remove the space before this",
        {},
        "write it like this: `$F`",
    },
    // $0 what is there
    CodeInfo{
        "E0109",
        Stage::FirstDay,
        "this statement should end here",
        "found $0 after it",
        {},
        "start a new line here, or look for a missing operator or comma",
    },
    CodeInfo{
        "E0110",
        Stage::FirstDay,
        "a line does not end with `;` in Gijk",
        "this is not needed",
        {},
        "write it like this: `$F`",
    },
    CodeInfo{
        "E0111",
        Stage::FirstDay,
        "a statement can change only one value",
        "this is a second assignment",
        {},
        "write two lines, one for each value",
    },
    CodeInfo{
        "E0112",
        Stage::FirstDay,
        "there is nothing inside this block",
        "at least one line is needed here",
        {},
        "write a line between `{` and `}`",
    },
    CodeInfo{
        "E0113",
        Stage::FirstDay,
        "`=` changes a value, and `==` compares two values",
        "a condition needs `==`",
        {},
        "write it like this: `$F`",
    },
    // $0 the limit
    CodeInfo{
        "E0114",
        Stage::FirstDay,
        "this code is nested too deeply",
        "there are more than $0 levels here",
        {},
        "split it into smaller functions or statements",
    },
    CodeInfo{
        "E0115",
        Stage::WhenNeeded,
        "an attribute belongs to a declaration outside every block",
        "it cannot be here",
        {},
        "move it to the line above a top-level `fn`, `struct`, `enum`, `contract`, `extern` or `let`",
    },
    // $0 the foreign word, $1 the Gijk word
    CodeInfo{
        "E0116",
        Stage::FirstDay,
        "Gijk uses `$1` instead of `$0`",
        "this word comes from another language",
        {},
        "write it like this: `$F`",
    },
    CodeInfo{
        "E0117",
        Stage::FirstDay,
        "every import starts with `import`",
        "`from` cannot start a line",
        {},
        "write `import std.fs`, and then `fs.read_text(...)` where you need it",
    },
    // $0 the name
    CodeInfo{
        "E0118",
        Stage::FirstWeeks,
        "`$0` must start with a capital letter",
        "this is the name of an enum case",
        {},
        "write it as in `Missing` or `NotFound`",
    },
    CodeInfo{
        "E0119",
        Stage::FirstDay,
        "`?` comes first in a type",
        "it cannot be after `view` or `inout`",
        {},
        "write `?view T` instead of `view ?T`",
    },
    CodeInfo{
        "E0120",
        Stage::FirstDay,
        "this `else` has no `if`",
        "there is no `if` block just before it",
        {},
        "line it up with its `if`, with nothing between the two blocks",
    },
    CodeInfo{
        "E0121",
        Stage::FirstDay,
        "two names in a `for` need brackets around them",
        "the second name starts after this",
        {},
        "write it like this: `$F`",
    },
    // $0 the name
    CodeInfo{
        "E0122",
        Stage::FirstWeeks,
        "`$0` must start with a small letter",
        "this names a value inside the enum case",
        {},
        "write a name such as `path` or `line`",
    },
    // $0 the foreign operator, $1 the Gijk word
    CodeInfo{
        "E0123",
        Stage::FirstDay,
        "Gijk uses `$1` instead of `$0`",
        "this comes from another language",
        {},
        "write it like this: `$F`",
    },
    CodeInfo{
        "E0124",
        Stage::FirstDay,
        "a text shows the value alone, without a format",
        "a `:` cannot follow the value",
        {},
        "write only the value, as in `{price}`, and format it before",
    },
    CodeInfo{
        "E0125",
        Stage::FirstDay,
        "a new value starts with `let` or `var`",
        "this name is not declared yet",
        {},
        "write it like this: `$F`",
    },
    CodeInfo{
        "E0126",
        Stage::FirstDay,
        "this `{` belongs at the end of the line above",
        "the block starts here, on a line of its own",
        {},
        "write `{` after the last word of the line above, or use `:` there and indent the block",
    },
    // $0 a word such as return
    CodeInfo{
        "E0127",
        Stage::FirstDay,
        "`$0` cannot stand behind `->`",
        "only a value can stand here",
        {},
        "write `:` instead of `->`, and put `$0` on the next line, indented",
    },
    CodeInfo{
        "E0128",
        Stage::FirstDay,
        "`not` before a comparison needs `( )`",
        "it is not clear what `not` belongs to here",
        {},
        "write it like this: `$F`",
    },
    // $0 name of the attribute
    CodeInfo{
        "E0129",
        Stage::WhenNeeded,
        "a function inside a struct cannot have an attribute",
        "`@$0` cannot be here",
        {},
        "write a function outside the struct with `@$0`, and call it from this one",
    },

    // ---- Memory rules ----
    // $0 value, $1 container, $2 region of the container, $3 region of the value, $4 fixed expression
    CodeInfo{
        "E0302",
        Stage::WhenNeeded,
        "`$0` may be stored in `$1`, which lives longer",
        "this value would be freed while `$1` still holds it",
        {"`$1` lives in region `$2`", "`$0` lives in region `$3`, which ends first", ""},
        "build it in the longer region: `$4`",
    },

    // ---- The gijk command ----
    CodeInfo{
        "E0901",
        Stage::FirstDay,
        "gijk fmt could not write this file in a safe way",
        "the new text would not mean the same, so the file was left as it is",
        {},
        "this is a mistake in gijk, not in your code; please report it with this file",
    },
    CodeInfo{
        "E0902",
        Stage::FirstDay,
        "`$0` is not a gijk command",
        "gijk does not know this word",
        {},
        "the only command so far is `gijk fmt`",
    },
    CodeInfo{
        "E0903",
        Stage::FirstDay,
        "`gijk fmt` has no option `$0`",
        "this option is not known",
        {},
        "the only option is `--check`, which shows the files that would change",
    },
    // $0 path, $1 what the system says
    CodeInfo{
        "E0904",
        Stage::FirstDay,
        "`$0` cannot be read",
        "$1",
        {},
        "check the name, and that the file is in this folder",
    },
    CodeInfo{
        "E0905",
        Stage::FirstDay,
        "`$0` cannot be written",
        "$1",
        {},
        "check that you may change the file and that the disk has free space",
    },
    CodeInfo{
        "E0906",
        Stage::FirstDay,
        "`$0` is too large",
        "a Gijk file can have up to 4 GB",
        {},
        "split it into smaller files",
    },
};

// msg("E0302") is looked up while the compiler is built, so an unknown code does not compile.
consteval const CodeInfo& msg(std::string_view code) {
    for (const CodeInfo& info : kMessages)
        if (info.code == code) return info;
    std::abort(); // not a constant expression: this code is missing from kMessages
}

} // namespace gijk
