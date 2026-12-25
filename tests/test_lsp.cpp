#include "lsp/server.hpp"

#include "check.hpp"

#include <algorithm>
#include <map>
#include <random>
#include <string>
#include <vector>

using namespace gijk;
using lsp::Json;

namespace {

using Files = std::map<std::string, std::string>;

// An editor with one folder, /p.
class Editor {
public:
    explicit Editor(Files disk = {}) : disk_(std::move(disk)), server_([this](const std::string& path) -> std::optional<std::string> {
        const auto it = disk_.find(path);
        return it == disk_.end() ? std::nullopt : std::optional(it->second);
    }, {}) {
        CHECK(ask("initialize", R"({"workspaceFolders":[{"uri":"file:///p","name":"p"}]})")["capabilities"]["hoverProvider"].write() == "true");
    }

    Json ask(const std::string& method, const std::string& params) {
        const std::vector<std::string> out = server_.handle(R"({"jsonrpc":"2.0","id":7,"method":")" + method + R"(","params":)" + params + "}");
        CHECK(out.size() == 1);
        const std::optional<Json> answer = out.empty() ? std::nullopt : Json::parse(out[0]);
        CHECK(answer && (*answer)["id"].index() == 7);
        return answer ? (*answer)["error"].kind() == Json::Kind::Null ? (*answer)["result"] : (*answer)["error"] : Json();
    }
    void tell(const std::string& method, const std::string& params) {
        for (const std::string& message : server_.handle(R"({"jsonrpc":"2.0","method":")" + method + R"(","params":)" + params + "}")) {
            const std::optional<Json> m = Json::parse(message);
            CHECK(m && (*m)["method"].str() == "textDocument/publishDiagnostics");
            if (!m) continue;
            std::string all;
            for (const Json& d : (*m)["params"]["diagnostics"].items())
                all += (all.empty() ? "" : " ") + d["code"].str() + '@' + place(d["range"]);
            shown[lsp::path_of((*m)["params"]["uri"].str())] = all;
        }
    }
    static std::string place(const Json& range) {
        const auto one = [](const Json& p) { return std::to_string(p["line"].index()) + ':' + std::to_string(p["character"].index()); };
        return one(range["start"]) + '-' + one(range["end"]);
    }
    static std::string quoted(const std::string& text) { return Json::text(text).write(); }
    static std::string document(const std::string& path) { return R"("textDocument":{"uri":)" + quoted(lsp::uri_of(path)) + "}"; }

    void open(const std::string& path, const std::string& text) {
        tell("textDocument/didOpen", R"({"textDocument":{"uri":)" + quoted(lsp::uri_of(path)) + R"(,"languageId":"gijk","version":1,"text":)" + quoted(text) + "}}");
    }
    void change(const std::string& path, const std::string& text) {
        tell("textDocument/didChange", "{" + document(path) + R"(,"contentChanges":[{"text":)" + quoted(text) + "}]}");
    }
    void close(const std::string& path) { tell("textDocument/didClose", "{" + document(path) + "}"); }
    Json at(const std::string& method, const std::string& path, std::size_t line, std::size_t character) {
        return ask(method, "{" + document(path) + R"(,"position":{"line":)" + std::to_string(line) + R"(,"character":)" + std::to_string(character) + "}}");
    }
    lsp::Server& server() { return server_; }

    std::map<std::string, std::string> shown; // the mistakes of each file, as the editor shows them now

private:
    Files disk_;
    lsp::Server server_;
};

const std::string kShapes =
    "// A flat shape.\n"            // 0
    "pub struct Box:\n"             // 1
    "    pub w: f64\n"              // 2
    "    h: f64\n"                  // 3
    "\n"                            // 4
    "    // Its size.\n"            // 5
    "    pub fn area(self) -> f64:\n" // 6
    "        return self.w * self.h\n" // 7
    "\n"
    "    pub fn new(w: f64) -> Box:\n" // 9
    "        return .{ w: w, h: w }\n"
    "\n"
    "pub enum Kind:\n"              // 12
    "    // Not large.\n"
    "    Small\n"
    "    Big(size: i64)\n"          // 15
    "\n"
    "// How many.\n"
    "pub let COUNT = 4\n";          // 18

const std::string kMain =
    "import shapes\n"                             // 0
    "import std.fs\n"                             // 1
    "\n"
    "// Adds a bit.\n"                            // 3
    "fn more(x, by: i64) -> i64:\n"               // 4
    "    return x + by\n"                         // 5
    "\n"
    "fn first<T>(xs: view List<T>) -> i64:\n"     // 7
    "    return i64(xs.len)\n"                    // 8
    "\n"
    "pub fn main():\n"                            // 10
    "    let b = shapes.Box.new(2.0)\n"           // 11
    "    var n = more(3, by = shapes.COUNT)\n"     // 12
    "    n += 1\n"                                // 13
    "    print(\"é😀 {b.area()} {b.w} {n}\")\n"   // 14
    "    let k = shapes.Kind.Big(n)\n"            // 15
    "    match k:\n"                              // 16
    "        Small -> print(1)\n"                 // 17
    "        Big(size) -> print(size)\n"          // 18
    "    let text = fs.read_text(\"a\") catch |e|:\n" // 19
    "        print(\"{e}\")\n"                    // 20
    "        return\n"                            // 21
    "    let names: List<String> = [text]\n"      // 22
    "    print(first(names))\n"                   // 23
    "    let maybe: ?i64 = n\n"                   // 24
    "    if maybe != none:\n"                     // 25
    "        print(maybe + 1)\n";                 // 26

// "code / comment / where it is declared" of the word at a place.
std::string word_at(Editor& e, const std::string& path, std::size_t line, std::size_t character) {
    std::string out = e.at("textDocument/hover", path, line, character)["contents"]["value"].str();
    constexpr std::string_view start = "```gijk\n", end = "\n```";
    if (out.starts_with(start)) out.erase(0, start.size());
    if (const std::size_t at = out.find(end); at != std::string::npos) out.erase(at, end.size());
    std::string flat;
    for (const char c : out) flat += c == '\n' ? '~' : c;
    const Json to = e.at("textDocument/definition", path, line, character);
    if (to["uri"].is_text()) flat += " @ " + lsp::path_of(to["uri"].str()) + ' ' + Editor::place(to["range"]);
    return flat;
}

void hover_and_definition() {
    Editor e({{"/p/shapes.gijk", kShapes}});
    const std::string m = "/p/main.gijk";
    e.open(m, kMain);
    CHECK_SAME(e.shown[m], "");
    const auto at = [&](std::size_t line, std::size_t character) { return word_at(e, m, line, character); };
    CHECK_SAME(at(0, 8), "import /p/shapes.gijk @ /p/shapes.gijk 0:0-0:0");
    CHECK_SAME(at(1, 12), "import std.fs");
    CHECK_SAME(at(4, 4), "fn more(x: i64, by: i64) -> i64~~Adds a bit. @ /p/main.gijk 4:3-4:7");
    CHECK_SAME(at(4, 8), "x: i64 @ /p/main.gijk 4:8-4:9"); // the calls decide its type
    CHECK_SAME(at(4, 16), "i64");
    CHECK_SAME(at(5, 11), "x: i64 @ /p/main.gijk 4:8-4:9");
    CHECK_SAME(at(7, 4), "fn first<T>(xs: view List<T>) -> i64 @ /p/main.gijk 7:3-7:8");
    CHECK_SAME(at(8, 18), "len: usize");
    CHECK_SAME(at(11, 8), "let b: Box @ /p/main.gijk 11:8-11:9");
    CHECK_SAME(at(11, 13), "import /p/shapes.gijk @ /p/shapes.gijk 0:0-0:0");
    CHECK_SAME(at(11, 20), "struct Box:~    w: f64~~A flat shape. @ /p/shapes.gijk 1:11-1:14"); // `h` is private
    CHECK_SAME(at(11, 23), "fn new(w: f64) -> Box @ /p/shapes.gijk 9:11-9:14");
    CHECK_SAME(at(12, 13), "fn more(x: i64, by: i64) -> i64~~Adds a bit. @ /p/main.gijk 4:3-4:7");
    CHECK_SAME(at(12, 20), "by: i64 @ /p/main.gijk 4:11-4:13");
    CHECK_SAME(at(12, 34), "let COUNT: i64 = 4~~How many. @ /p/shapes.gijk 18:8-18:13");
    CHECK_SAME(at(12, 18), "3: i64");
    CHECK_SAME(at(13, 4), "var n: i64 @ /p/main.gijk 12:8-12:9");
    CHECK_SAME(at(14, 16), "let b: Box @ /p/main.gijk 11:8-11:9"); // the smiley counts as two
    CHECK_SAME(at(14, 18), "fn area(self: view Box) -> f64~~Its size. @ /p/shapes.gijk 6:11-6:15");
    CHECK_SAME(at(14, 29), "Box.w: f64 @ /p/shapes.gijk 2:8-2:9");
    CHECK_SAME(at(15, 24), "Kind.Big(size: i64) @ /p/shapes.gijk 15:4-15:7");
    CHECK_SAME(at(17, 9), "Kind.Small~~Not large. @ /p/shapes.gijk 14:4-14:9");
    CHECK_SAME(at(18, 8), "Kind.Big(size: i64) @ /p/shapes.gijk 15:4-15:7");
    CHECK_SAME(at(18, 14), "let size: i64 @ /p/main.gijk 18:12-18:16");
    CHECK_SAME(at(19, 20), "fn read_text(path: str) -> String ! FileError~~The text of a whole file."); // the library has no file to go to
    CHECK_SAME(at(22, 16), "List");
    CHECK_SAME(at(22, 21), "String");
    CHECK_SAME(at(24, 8), "let maybe: ?i64 @ /p/main.gijk 24:8-24:13");
    CHECK_SAME(at(26, 14), "let maybe: i64 @ /p/main.gijk 24:8-24:13"); // cannot be none here
    CHECK_SAME(at(2, 0), "");
    CHECK_SAME(at(999, 999), "");
}

void mistakes() {
    Editor e({{"/p/shapes.gijk", kShapes}, {"/p/tools/math.gijk", "import shapes\npub fn count() -> i64:\n    return shapes.COUNT\n"}});
    const std::string m = "/p/main.gijk", s = "/p/shapes.gijk";
    // As the user types.
    e.open(m, "pub fn main():\n    let e = \"é\" + \"😀\" + 1\n");
    CHECK_SAME(e.shown[m], "E0231@1:12-1:22 E0210@1:25-1:26");
    e.change(m, "pub fn main():\n    print(\n");
    CHECK(e.shown[m].starts_with("E0"));
    CHECK_SAME(word_at(e, m, 0, 8), "");
    e.change(m, "import shapes\npub fn main():\n    print(shapes.COUNT)\n");
    CHECK_SAME(e.shown[m], "");
    // A mistake in a file that is not open is shown there, and goes away again.
    e.open(s, "pub let COUNT = \"a\" + 1\n");
    CHECK(!e.shown[s].empty());
    CHECK_SAME(e.shown[m], ""); // it stands in the other file only
    e.change(s, "pub let COUNTS = 1\n");
    CHECK_SAME(e.shown[s], "");
    CHECK_SAME(e.shown[m], "E0202@2:17-2:22"); // main uses the text that is not saved yet
    e.close(s);
    CHECK_SAME(e.shown[m], "");
    // An open file in a folder below: `import shapes` counts from the folder of the program.
    e.open("/p/tools/math.gijk", "import shapes\npub fn count() -> i64:\n    return shapes.COUNT\n");
    CHECK_SAME(e.shown["/p/tools/math.gijk"], "");
    e.open("/p/tools/lost.gijk", "import nowhere\n");
    CHECK_SAME(e.shown["/p/tools/lost.gijk"], "E0206@0:7-0:14");
    // The memory rules.
    e.change(m, "pub fn main():\n    var xs = [1]\n    let v = view xs\n    xs.append(2)\n    print(v.len)\n");
    CHECK(e.shown[m].starts_with("E0304@"));
    e.close(m);
    CHECK_SAME(e.shown[m], "");
}

void fixes_and_format() {
    Editor e;
    const std::string m = "/p/a b.gijk";
    e.open(m, "pub fn main():\n    let n = 1\n    n = 2\n    print(n)\n");
    CHECK(e.shown[m].starts_with("E0243@2:"));
    const auto actions = [&](std::size_t line, const std::string& context) {
        const std::string p = R"({"line":)" + std::to_string(line) + R"(,"character":4})";
        return e.ask("textDocument/codeAction", "{" + Editor::document(m) + R"(,"range":{"start":)" + p + R"(,"end":)" + p + R"(},"context":)" + context + "}");
    };
    const Json all = actions(2, "{}");
    CHECK(all.items().size() == 1);
    if (!all.items().empty()) {
        const Json& a = all.items()[0];
        CHECK(!a["title"].str().empty() && a["kind"].str() == "quickfix" && a["isPreferred"].write() == "true");
        const Json& edits = a["edit"]["changes"]["file:///p/a%20b.gijk"];
        CHECK(edits.items().size() == 1);
        if (!edits.items().empty()) CHECK_SAME(edits.items()[0].write(), R"({"range":{"start":{"line":1,"character":4},"end":{"line":1,"character":7}},"newText":"var"})");
    }
    CHECK(actions(3, "{}").items().empty());
    CHECK(actions(2, R"({"only":["refactor"]})").items().empty());
    CHECK(actions(2, R"({"only":["quickfix"]})").items().size() == 1);

    const std::string options = "{" + Editor::document(m) + R"(,"options":{"tabSize":4,"insertSpaces":true}})";
    CHECK(e.ask("textDocument/formatting", options).items().empty()); // it is neat already
    e.change(m, "pub fn main() {\n  print( 1 )\n}\n");
    const Json edits = e.ask("textDocument/formatting", options);
    CHECK(edits.items().size() == 1);
    if (!edits.items().empty()) {
        CHECK_SAME(edits.items()[0]["newText"].str(), "pub fn main():\n    print(1)\n");
        CHECK_SAME(Editor::place(edits.items()[0]["range"]), "0:0-3:0");
    }
    e.change(m, "pub fn main() {\n");
    CHECK(e.ask("textDocument/formatting", options).kind() == Json::Kind::Null);
}

void protocol() {
    const auto first = [](lsp::Server& s, const std::string& message) {
        const std::vector<std::string> out = s.handle(message);
        return out.empty() ? std::string() : out[0];
    };
    lsp::Server s([](const std::string&) { return std::nullopt; }, {});
    CHECK_SAME(first(s, "{"), R"({"jsonrpc":"2.0","id":null,"error":{"code":-32700,"message":"this message is not JSON"}})");
    CHECK(first(s, R"({"id":1,"method":"textDocument/hover"})").find("-32002") != std::string::npos);
    CHECK_SAME(first(s, R"({"method":"textDocument/didOpen","params":{}})"), "");
    CHECK(first(s, R"({"id":"a","method":"initialize","params":{}})").starts_with(R"({"jsonrpc":"2.0","id":"a","result":{)"));
    CHECK(first(s, R"({"id":1,"method":"nothing"})").find("-32601") != std::string::npos);
    CHECK_SAME(first(s, R"({"method":"$/nothing"})"), "");
    CHECK_SAME(first(s, R"({"id":2,"method":"textDocument/hover","params":{"textDocument":{"uri":"file:///x"},"position":{"line":0,"character":0}}})"), R"({"jsonrpc":"2.0","id":2,"result":null})");
    CHECK_SAME(first(s, R"({"id":3,"method":"shutdown"})"), R"({"jsonrpc":"2.0","id":3,"result":null})");
    CHECK(first(s, R"({"id":4,"method":"textDocument/hover"})").find("-32600") != std::string::npos);
    CHECK(!s.finished());
    s.handle(R"({"method":"exit"})");
    CHECK(s.finished() == 0);

    for (const char* wrong : {"", "[1,]", "{\"a\"}", "\"\\x\"", "\"\\u12\"", "tru", "1 2", "\"a", "{\"a\":1,}", "+1"}) CHECK(!Json::parse(wrong));
    CHECK(!Json::parse(std::string(100000, '[')));
    CHECK_SAME(Json::parse(R"( { "a" : [ 1 , -2.5e3, "\u00e9\ud83d\ude00\n\/\ud83d" , true, null ] } )")->write(), "{\"a\":[1,-2.5e3,\"é😀\\n/\xEF\xBF\xBD\",true,null]}");
    for (const auto& [uri, path] : Files{{"file:///p/a%20b.gijk", "/p/a b.gijk"}, {"file:///C%3A/%C3%A9/a.gijk", "C:/é/a.gijk"}, {"file://server/a.gijk", "//server/a.gijk"}, {"untitled:x", "untitled:x"}}) {
        CHECK_SAME(lsp::path_of(uri), path);
        CHECK_SAME(lsp::path_of(lsp::uri_of(path)), path);
    }
    CHECK_SAME(lsp::path_of("file:///c%3A/a.gijk"), "C:/a.gijk");
}

// Every place of broken programs must give an answer, not a crash.
void every_place() {
    std::mt19937 random(5);
    const auto letters = [&](std::string text) {
        for (int i = 0; i < 2; ++i) text[random() % text.size()] = "abc(){}:.,\"= \n1"[random() % 15];
        return text;
    };
    Editor e({{"/p/shapes.gijk", kShapes}});
    const std::string m = "/p/main.gijk";
    e.open(m, kMain);
    for (int round = 0; round < 40; ++round) {
        const std::string text = round == 0 ? kMain : letters(kMain);
        e.change(m, text);
        const auto lines = static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n'));
        for (std::size_t line = 0; line <= lines; ++line)
            for (std::size_t c = 0; c < 48; c += 3) {
                e.at("textDocument/hover", m, line, c);
                e.at("textDocument/definition", m, line, c);
            }
    }
}

} // namespace

int main() {
    hover_and_definition();
    mistakes();
    fixes_and_format();
    protocol();
    every_place();
    return check::result();
}
