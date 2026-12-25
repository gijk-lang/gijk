// The part of the standard library that is written in Gijk. It is compiled together with every program.
#pragma once

#include <string_view>

namespace gijk {

// Names that every file knows.
inline constexpr std::string_view kStdCore = R"gijk(
// Why something with a file or a folder did not work.
pub enum FileError:
    NotFound(path: String)
    NotAllowed(path: String)
    // The file is not text in UTF-8.
    NotText(path: String)
    // Only empty folders can be removed.
    NotEmpty(path: String)
    DiskFull(path: String)
    Failed(path: String)

// Why a text could not become a number.
pub enum NumberError:
    // It is something else, such as "abc", or "1.5" for a whole number.
    NotNumber(text: String)
    // It is a number, but the type has no room for it, such as "300" for a `u8`.
    TooLarge(text: String)

// Why nothing could be read from the keyboard, or from the program that sends the input.
pub enum InputError:
    // There is no more input.
    Ended
    // The line is not text in UTF-8.
    NotText
    // The system could not read, or a line is larger than the memory.
    Failed

// There was not enough memory.
pub enum AllocError:
    OutOfMemory

// An error that is only a message for people. In a function that returns `T ! Error`, every other error turns into one.
// Good for scripts and for `main`. A library names its own error type, so that callers can tell errors apart.
pub struct Error:
    pub message: String

// A row of random numbers of its own. Good for games and samples, but not for secrets.
pub struct Random:
    state: i64

    // The same number always gives the same row, on every system.
    pub fn seeded(number: i64) -> Random:
        return Random.{ state: number }

    // A whole number from a to b. Both can come, and all are as likely as the others.
    pub fn between(self: inout Random, a: i64, b: i64) -> i64:
        return random_between(inout self.state, a, b)

    // A number from 0.0 up to, but not including, 1.0.
    pub fn float(self: inout Random) -> f64:
        return random_float(inout self.state)

    // One of the items, or `none` when there are none.
    pub fn pick<T>(self: inout Random, xs: view [T]) -> ?view T from xs:
        if xs.len == 0:
            return none
        return xs.get(usize(random_between(inout self.state, 0, i64(xs.len) - 1)))

    // Puts the items in a random order.
    pub fn shuffle<T>(self: inout Random, xs: inout List<T>):
        for i in 1..xs.len:
            xs.swap(i, usize(random_between(inout self.state, 0, i64(i))))

// Reads a whole file. `std.fs` and `std.io` offer it.
pub fn read_text_file(path: str) -> String ! FileError:
    var text = String.new()
    let status = read_file_into(path, inout text)
    if status == 0:
        return text
    return file_error(status, path)

pub fn file_error(status: i64, path: str) -> FileError:
    if status == 1:
        return FileError.NotFound(path.copy())
    if status == 2:
        return FileError.NotAllowed(path.copy())
    if status == 3:
        return FileError.NotText(path.copy())
    if status == 5:
        return FileError.NotEmpty(path.copy())
    if status == 6:
        return FileError.DiskFull(path.copy())
    return FileError.Failed(path.copy())
)gijk";

inline constexpr std::string_view kStdFs = R"gijk(
// The text of a whole file.
pub fn read_text(path: str) -> String ! FileError:
    return try read_text_file(path)

// Writes a file. What was in it before is gone.
pub fn write_text(path: str, text: str) -> void ! FileError:
    let status = write_file(path, text, false)
    if status != 0:
        return file_error(status, path)

// Adds to the end of a file, and makes the file when it is missing.
pub fn append_text(path: str, text: str) -> void ! FileError:
    let status = write_file(path, text, true)
    if status != 0:
        return file_error(status, path)

// Is there a file or a folder with this name?
pub fn exists(path: str) -> bool:
    return path_exists(path)

// Deletes a file or an empty folder, for good. A folder with something in it stays, and gives `NotEmpty`.
pub fn remove(path: str) -> void ! FileError:
    let status = remove_path(path)
    if status != 0:
        return file_error(status, path)

// Makes a folder, and the folders above it. It is fine when they are there already.
pub fn make_dir(path: str) -> void ! FileError:
    let status = make_folder(path)
    if status != 0:
        return file_error(status, path)

// The names in a folder, sorted.
pub fn list_dir(path: str) -> List<String> ! FileError:
    var out = List<String>.new()
    for entry in (try entries(path)).split("/"):
        if entry != "":
            out.append(entry[1..].copy())
    out.sort()
    return out

// The files and folders whose names fit a pattern, sorted. `*` stands for any letters, `?` for one letter, `[a-c]` for one
// of these, and `**` for any folders in between, as in `glob("src/**/*.gijk")`. Names that start with a `.` only fit a
// pattern that does so too.
pub fn glob(pattern: str) -> List<String> ! FileError:
    var parts = List<String>.new()
    for part in pattern.split("/"):
        if part != "" or parts.len == 0:
            parts.append(part.copy())
    var found = List<String>.new()
    try search("", parts[0..], inout found)
    found.sort()
    var out = List<String>.new()
    for path in found:
        if out.len == 0 or out[out.len - 1] != path: // several `**` can find a file twice
            out.append(path.copy())
    return out

// Adds what fits the parts of a pattern. `folder` is empty or ends with "/".
fn search(folder: str, parts: view [String], found: inout List<String>) -> void ! FileError:
    let part = parts[0].as_str()
    let rest = parts[1..]
    if part == "": // the pattern starts with "/", or it is empty
        if rest.len > 0:
            try search("/", rest, inout found)
        return
    if not (part.contains("*") or part.contains("?") or part.contains("[")):
        if rest.len > 0:
            try search("{folder}{part}/", rest, inout found)
        else if path_exists("{folder}{part}"):
            found.append("{folder}{part}")
        return
    var here = folder
    if here == "":
        here = "."
    let all = entries(here) catch |e|:
        match e:
            NotFound(_):
                return
            _:
                return e
    if part == "**" and rest.len > 0:
        try search(folder, rest, inout found)
    for entry in all.split("/"):
        if entry == "":
            continue
        let name = entry[1..]
        if name.starts_with(".") and not part.starts_with("."):
            continue
        if part == "**":
            if rest.len == 0:
                found.append("{folder}{name}")
            if entry.starts_with("d"): // not into links, which can lead back
                try search("{folder}{name}/", parts, inout found)
        else if name_fits(part, name):
            if rest.len == 0:
                found.append("{folder}{name}")
            else if not entry.starts_with("f"):
                try search("{folder}{name}/", rest, inout found)

// The names in a folder, each with a letter for its kind before it and a "/" after it.
fn entries(path: str) -> String ! FileError:
    var names = String.new()
    let status = list_folder_into(path, inout names)
    if status != 0:
        return file_error(status, path)
    return names
)gijk";

inline constexpr std::string_view kStdIo = R"gijk(
pub fn read_file(path: str) -> String ! FileError:
    return try read_text_file(path)

// Shows the question and gives the line that the user types.
pub fn ask(question: str) -> String ! InputError:
    show_question(question)
    let line = try read_line()
    if line == none:
        return InputError.Ended
    return line

// The next line of the input, without its end, or `none` when there are no more.
pub fn read_line() -> ?String ! InputError:
    var text = String.new()
    let status = read_line_into(inout text)
    if status == 0:
        return text
    if status == 1:
        return none
    if status == 2:
        return InputError.NotText
    return InputError.Failed
)gijk";

inline constexpr std::string_view kStdProcess = R"gijk(
// The words after the name of the program on the command line.
pub fn args() -> List<String>:
    var out = List<String>.new()
    for i in 0..argument_count():
        var word = String.new()
        argument_into(i, inout word)
        out.append(word)
    return out
)gijk";

inline constexpr std::string_view kStdTime = R"gijk(
// A date and a time of day in UTC. It shows as `2026-12-25 18:30:05 UTC`.
pub struct DateTime:
    pub year: i64
    pub month: i64
    pub day: i64
    pub hour: i64
    pub minute: i64
    pub second: i64

// The date and the time in UTC.
pub fn now() -> DateTime:
    return date_of(unix_time())

// Seconds after the start of 1970 as a date. Years start in March here, so that a leap day is the last one.
fn date_of(seconds: i64) -> DateTime:
    let time = seconds % 86400
    let days = seconds / 86400 + 719468 // from 0000-03-01
    let era = days / 146097             // of 400 years
    let day = days % 146097
    let year = (day - day / 1460 + day / 36524 - day / 146096) / 365
    let in_year = day - (365 * year + year / 4 - year / 100)
    let march = (5 * in_year + 2) / 153 // 0 is March
    var month = march + 3
    if month > 12:
        month -= 12
    var shown = era * 400 + year
    if month <= 2:
        shown += 1
    return DateTime.{ year: shown, month: month, day: in_year - (153 * march + 2) / 5 + 1, hour: time / 3600, minute: time / 60 % 60, second: time % 60 }

// Seconds on a clock that only goes forward. Take it twice: the difference is how long something took.
pub fn seconds() -> f64:
    return clock_seconds()

// Waits.
pub fn sleep(seconds: f64):
    wait_seconds(seconds)
)gijk";

inline constexpr std::string_view kStdRandom = R"gijk(
// A whole number from a to b. Both can come, and all are as likely as the others.
pub fn between(a: i64, b: i64) -> i64:
    var numbers = Random.seeded(random_start())
    return numbers.between(a, b)

// A number from 0.0 up to, but not including, 1.0.
pub fn float() -> f64:
    var numbers = Random.seeded(random_start())
    return numbers.float()

// One of the items, or `none` when there are none.
pub fn pick<T>(xs: view [T]) -> ?view T from xs:
    var numbers = Random.seeded(random_start())
    return numbers.pick(xs)

// Puts the items in a random order.
pub fn shuffle<T>(xs: inout List<T>):
    var state = random_start()
    for i in 1..xs.len:
        xs.swap(i, usize(random_between(inout state, 0, i64(i))))
)gijk";

// The compiler writes these checks at the place of the call, so that a failed one can name its line.
inline constexpr std::string_view kStdTest = R"gijk(
// Stops the test when x is not true.
pub fn is_true(x: bool):
    return

// Stops the test when the two are not equal, and shows both. For numbers, `bool`, texts and simple enums.
pub fn equal<T>(got: T, want: T):
    return

// Stops the test when two numbers with a decimal point are further apart than `distance`.
pub fn near<T>(got: T, want: T, distance: T):
    return
)gijk";

struct StdModule {
    std::string_view name, source;
};
inline constexpr StdModule kStdModules[] = {
    {"std.fs", kStdFs}, {"std.io", kStdIo}, {"std.process", kStdProcess}, {"std.random", kStdRandom}, {"std.test", kStdTest}, {"std.time", kStdTime}};

} // namespace gijk
