#include "lsp/server.hpp"

#include "cimport/read_header.hpp"
#include "core/diag.hpp"
#include "core/interner.hpp"
#include "core/source.hpp"
#include "core/utf8.hpp"
#include "fmt/printer.hpp"
#include "frontend/lexer.hpp"
#include "frontend/parser.hpp"
#include "lsp/lookup.hpp"
#include "sema/checker.hpp"
#include "verify/check_program.hpp"

#include <algorithm>
#include <cctype>
#include <set>

namespace gijk::lsp {

namespace {

// Lines and characters count from 0, and a character outside of the first 65536 counts twice (UTF-16).
Json position(const SourceFile& file, std::uint32_t offset) {
    offset = std::min(offset, file.size());
    const std::uint32_t line = file.line_of(offset);
    std::uint32_t column = 0;
    for (std::size_t at = file.line_start(line); at < offset;) {
        const utf8::Decoded d = utf8::decode(file.text(), at);
        column += d.value >= 0x10000 ? 2 : 1;
        at += d.length;
    }
    Json out = Json::object();
    out.set("line", Json::number(line - 1)).set("character", Json::number(column));
    return out;
}

std::uint32_t offset(const SourceFile& file, const Json& position) {
    const std::uint32_t line = position["line"].index();
    if (line >= file.line_count()) return file.size();
    const std::string_view text = file.line_text(line + 1);
    std::uint32_t left = position["character"].index();
    std::size_t at = 0;
    while (at < text.size() && left > 0) {
        const utf8::Decoded d = utf8::decode(text, at);
        const std::uint32_t units = d.value >= 0x10000 ? 2 : 1;
        if (left < units) break;
        left -= units;
        at += d.length;
    }
    return file.line_start(line + 1) + static_cast<std::uint32_t>(at);
}

Json range(const SourceFile& file, Span s) {
    Json out = Json::object();
    out.set("start", position(file, s.start)).set("end", position(file, std::max(s.start, s.end)));
    return out;
}

Json location(const SourceFile& file, Span s) {
    Json out = Json::object();
    out.set("uri", Json::text(uri_of(file.name()))).set("range", range(file, s));
    return out;
}

std::string folder_of(std::string_view path) {
    const std::size_t slash = path.rfind('/');
    return std::string(path.substr(0, slash == std::string_view::npos ? 0 : slash + 1));
}

} // namespace

std::string path_of(std::string_view uri) {
    std::string out;
    for (std::size_t i = 0; i < uri.size(); ++i) {
        const auto digit = [&](std::size_t at) {
            const char c = at < uri.size() ? uri[at] : ' ';
            return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        };
        if (uri[i] == '%' && digit(i + 1) >= 0 && digit(i + 2) >= 0) {
            out += static_cast<char>(static_cast<unsigned char>(digit(i + 1) * 16 + digit(i + 2)));
            i += 2;
        } else {
            out += uri[i];
        }
    }
    if (!out.starts_with("file://")) return out;
    out.erase(0, 7);
    // file:///C:/a.gijk: Windows. The letter of a drive can come as "c%3A", so it is always made large.
    if (out.size() > 2 && out[0] == '/' && std::isalpha(static_cast<unsigned char>(out[1])) != 0 && out[2] == ':') {
        out.erase(0, 1);
        out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
    } else if (!out.starts_with('/')) {
        out.insert(0, "//"); // a computer in the network
    }
    return out;
}

std::string uri_of(std::string_view path) {
    const bool drive = path.size() > 1 && path[1] == ':';
    if (!path.starts_with('/') && !drive) return std::string(path); // not from a file
    std::string out = path.starts_with("//") ? "file:" : drive ? "file:///" : "file://";
    constexpr std::string_view hex = "0123456789ABCDEF";
    for (const char c : path) {
        const auto byte = static_cast<unsigned char>(c);
        if (std::isalnum(byte) != 0 || std::string_view("/-._~").find(c) != std::string_view::npos) {
            out += c;
        } else {
            out += '%';
            out += hex[byte >> 4];
            out += hex[byte & 15];
        }
    }
    return out;
}

struct Server::Document {
    std::string path, text;
    // Made new by every check, because names and files never leave them.
    struct Checked {
        SourceManager sources;
        Interner names;
        DiagnosticEngine diag{sources};
        FileId main = 0;
        Program program;
    };
    std::unique_ptr<Checked> now;
    std::set<std::string> read;  // the files of the program, and those that were looked for
    std::set<std::string> shown; // files whose mistakes this one has sent to the editor
};

Server::Server(FileReader disk, std::vector<std::string> folders) : disk_(std::move(disk)), folders_(std::move(folders)) {}
Server::~Server() = default;

// ---- Messages ----

void Server::send(Json message) {
    Json all = Json::object();
    all.set("jsonrpc", Json::text("2.0"));
    std::string text = all.write(), rest = message.write();
    text.back() = ',';
    out_.push_back(text + rest.substr(1));
}

std::vector<std::string> Server::handle(std::string_view message) {
    out_.clear();
    const std::optional<Json> read = Json::parse(message);
    const auto fail = [&](Json id, const char* code, const char* words) {
        Json error = Json::object();
        error.set("code", *Json::parse(code)).set("message", Json::text(words));
        Json all = Json::object();
        all.set("id", std::move(id)).set("error", std::move(error));
        send(std::move(all));
    };
    if (!read) {
        fail(Json(), "-32700", "this message is not JSON");
        return out_;
    }
    const Json& id = (*read)["id"];
    const std::string& method = (*read)["method"].str();
    const Json& params = (*read)["params"];
    if (method.empty()) return out_; // an answer to a question that was never asked
    if (id.kind() == Json::Kind::Null) {
        notification(method, params);
    } else if (!started_ && method != "initialize") {
        fail(id, "-32002", "`initialize` must come first");
    } else if (stopping_) {
        fail(id, "-32600", "the server is stopping");
    } else if (std::optional<Json> result = request(method, params)) {
        Json all = Json::object();
        all.set("id", id).set("result", std::move(*result));
        send(std::move(all));
    } else {
        fail(id, "-32601", "gijk-lsp does not know this request");
    }
    return out_;
}

void Server::notification(const std::string& method, const Json& params) {
    if (method == "exit") {
        finished_ = stopping_ ? 0 : 1;
        return;
    }
    if (!started_) return;
    const std::string path = path_of(params["textDocument"]["uri"].str());
    if (method == "textDocument/didOpen") {
        auto document = std::make_unique<Document>();
        document->path = path;
        document->text = params["textDocument"]["text"].str();
        if (const auto old = open_.find(path); old != open_.end()) document->shown = old->second->shown;
        open_[path] = std::move(document);
        changed(path);
    } else if (method == "textDocument/didChange") {
        const auto it = open_.find(path);
        const std::vector<Json>& changes = params["contentChanges"].items();
        if (it == open_.end() || changes.empty()) return;
        it->second->text = changes.back()["text"].str(); // always the whole text, as `initialize` asks for
        changed(path);
    } else if (method == "textDocument/didClose") {
        const auto it = open_.find(path);
        if (it == open_.end()) return;
        const std::set<std::string> shown = it->second->shown;
        open_.erase(it);
        for (const std::string& file : shown) show(file, Json::array());
        changed(path); // others see the file on the disk again
    } else if (method == "textDocument/didSave" || method == "workspace/didChangeWatchedFiles") {
        headers_.clear();
        for (const auto& [name, document] : open_) check(*document);
        for (const auto& [name, document] : open_) publish(*document);
    }
}

std::optional<Json> Server::request(const std::string& method, const Json& params) {
    if (method == "initialize") return initialize(params);
    if (method == "shutdown") {
        stopping_ = true;
        return Json();
    }
    if (method == "textDocument/hover") return hover(params);
    if (method == "textDocument/definition") return definition(params);
    if (method == "textDocument/formatting") return formatting(params);
    if (method == "textDocument/codeAction") return actions(params);
    return std::nullopt;
}

Json Server::initialize(const Json& params) {
    started_ = true;
    if (const std::vector<Json>& all = params["workspaceFolders"].items(); !all.empty()) workspace_ = path_of(all[0]["uri"].str());
    else if (params["rootUri"].is_text()) workspace_ = path_of(params["rootUri"].str());
    if (!workspace_.empty() && !workspace_.ends_with('/')) workspace_ += '/';
    for (const Json& folder : params["initializationOptions"]["includeFolders"].items()) folders_.push_back(folder.str());

    Json sync = Json::object();
    sync.set("openClose", Json::boolean(true)).set("change", Json::number(1)).set("save", Json::boolean(true));
    Json kinds = Json::array();
    kinds.add(Json::text("quickfix"));
    Json can = Json::object();
    can.set("textDocumentSync", std::move(sync)).set("hoverProvider", Json::boolean(true)).set("definitionProvider", Json::boolean(true));
    can.set("documentFormattingProvider", Json::boolean(true)).set("codeActionProvider", Json::object().set("codeActionKinds", std::move(kinds)));
    Json out = Json::object();
    out.set("capabilities", std::move(can)).set("serverInfo", Json::object().set("name", Json::text("gijk-lsp")));
    return out;
}

// ---- Checking ----

std::optional<std::string> Server::read(const std::string& path) const {
    if (const auto it = open_.find(path); it != open_.end()) return it->second->text;
    return disk_(path);
}

// A program starts in one folder, and `import tools.math` counts from there. When tools/math.gijk itself is open, that is
// the nearest folder above it, inside the workspace, where all its imports can be found.
std::string Server::root_for(const std::string& path, const std::string& text) const {
    const std::string own = folder_of(path);
    SourceManager sources;
    Interner names;
    DiagnosticEngine diag(sources);
    const std::optional<FileId> file = sources.add(path, text);
    if (!file) return own;
    const TokenList tokens = lex(sources, *file, names, diag);
    const Ast ast = parse(sources, *file, tokens, diag);
    std::vector<std::string> imports;
    for (const NodeIdx n : ast.children(ast.root)) {
        if (ast.kind(n) != NodeKind::Import || ast.kind(ast.child(n, 0)) != NodeKind::Path) continue;
        std::string file_name;
        for (const NodeIdx part : ast.children(ast.child(n, 0))) file_name += (file_name.empty() ? "" : "/") + std::string(names.text(ast.name(part)));
        if (file_name != "std" && !file_name.starts_with("std/")) imports.push_back(file_name + ".gijk");
    }
    for (std::string root = own; root.starts_with(workspace_) && !workspace_.empty();) {
        if (std::all_of(imports.begin(), imports.end(), [&](const std::string& i) { return read(root + i).has_value(); })) return root;
        const std::string above = folder_of(std::string_view(root).substr(0, root.size() - 1));
        if (above.size() >= root.size() || above.empty()) break;
        root = above;
    }
    return own;
}

void Server::check(Document& document) {
    auto now = std::make_unique<Document::Checked>();
    document.read = {document.path};
    document.now = nullptr;
    const std::optional<FileId> main = now->sources.add(document.path, document.text);
    if (!main) return;
    now->main = *main;
    const FileReader reader = [&](const std::string& path) {
        document.read.insert(path);
        return read(path);
    };
    const HeaderReader headers = [&](const std::string& name, const std::string& folder) {
        const auto [it, fresh] = headers_.try_emplace({name, folder});
        if (fresh) it->second = read_header(name, folder, folders_);
        return it->second;
    };
    now->program = analyze(now->sources, now->main, now->names, now->diag, reader, false, headers, root_for(document.path, document.text));
    if (!now->diag.has_errors()) verify::check_program(now->program, now->sources, now->names, now->diag);
    document.now = std::move(now);
}

// Checks every open program that uses this file.
void Server::changed(const std::string& path) {
    std::vector<Document*> all;
    for (const auto& [name, document] : open_)
        if (name == path || document->read.contains(path)) all.push_back(document.get());
    for (Document* d : all) check(*d);
    for (Document* d : all) publish(*d);
}

void Server::show(const std::string& path, Json diagnostics) {
    Json params = Json::object();
    params.set("uri", Json::text(uri_of(path))).set("diagnostics", std::move(diagnostics));
    Json all = Json::object();
    all.set("method", Json::text("textDocument/publishDiagnostics")).set("params", std::move(params));
    send(std::move(all));
}

namespace {

std::string sentence(std::string text) {
    if (!text.empty()) text[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])));
    return text;
}

Json diagnostic(const SourceManager& sources, const DiagnosticEngine& diag, const Diagnostic& d) {
    const CodeInfo& info = d.info();
    std::string message = diag.in_words(info.title, d);
    if (const std::string label = diag.in_words(info.label, d); !label.empty()) message += "\n" + label;
    if (const std::string help = diag.in_words(info.help, d); !help.empty()) message += "\nhelp: " + help;
    Json notes = Json::array();
    for (const Diagnostic::Note& n : d.notes()) {
        Json note = Json::object();
        note.set("location", location(sources.file(n.span.file), n.span)).set("message", Json::text(diag.in_words(info.notes[n.index], d)));
        notes.add(std::move(note));
    }
    Json out = Json::object();
    out.set("range", range(sources.file(d.span().file), d.span())).set("severity", Json::number(info.is_error() ? 1 : 2));
    out.set("code", Json::text(std::string(info.code))).set("source", Json::text("gijk")).set("message", Json::text(std::move(message)));
    out.set("relatedInformation", std::move(notes));
    return out;
}

} // namespace

// Sends the mistakes of a program. Those of another file that is open come from that file itself.
void Server::publish(Document& document) {
    if (document.now == nullptr) return;
    const Document::Checked& now = *document.now;
    std::map<std::string, Json> found{{document.path, Json::array()}};
    for (const std::string& old : document.shown)
        if (old == document.path || !open_.contains(old)) found.try_emplace(old, Json::array());
    document.shown.clear();
    for (const Diagnostic& d : now.diag.all()) {
        const std::string file(now.sources.file(d.span().file).name());
        if (!document.read.contains(file) || (file != document.path && open_.contains(file))) continue;
        found.try_emplace(file, Json::array()).first->second.add(diagnostic(now.sources, now.diag, d));
    }
    for (auto& [file, all] : found) {
        if (!all.items().empty()) document.shown.insert(file);
        show(file, std::move(all));
    }
}

// ---- Requests ----

Server::Document* Server::find(const Json& params) {
    const auto it = open_.find(path_of(params["textDocument"]["uri"].str()));
    return it == open_.end() || it->second->now == nullptr ? nullptr : it->second.get();
}

Json Server::hover(const Json& params) {
    const Document* d = find(params);
    if (d == nullptr) return Json();
    const Document::Checked& now = *d->now;
    const SourceFile& file = now.sources.file(now.main);
    const std::optional<Found> found = look_up(now.program, now.sources, now.names, 0, offset(file, params["position"]));
    if (!found) return Json();
    Json words = Json::object();
    words.set("kind", Json::text("markdown")).set("value", Json::text("```gijk\n" + found->code + "\n```" + (found->about.empty() ? "" : "\n\n" + found->about)));
    Json out = Json::object();
    out.set("contents", std::move(words)).set("range", range(file, found->at));
    return out;
}

Json Server::definition(const Json& params) {
    const Document* d = find(params);
    if (d == nullptr) return Json();
    const Document::Checked& now = *d->now;
    const std::optional<Found> found = look_up(now.program, now.sources, now.names, 0, offset(now.sources.file(now.main), params["position"]));
    if (!found || !found->defined) return Json();
    return location(now.sources.file(found->defined->file), *found->defined);
}

Json Server::formatting(const Json& params) {
    const Document* d = find(params);
    if (d == nullptr) return Json();
    SourceManager sources;
    Interner names;
    DiagnosticEngine diag(sources);
    const std::optional<FileId> file = sources.add(d->path, d->text);
    if (!file) return Json();
    const std::optional<std::string> neat = format(sources, *file, names, diag);
    if (!neat) return Json(); // a file with mistakes stays as it is, and the mistakes are shown already
    Json out = Json::array();
    if (*neat != d->text) {
        Json edit = Json::object();
        edit.set("range", range(sources.file(*file), {*file, 0, sources.file(*file).size()})).set("newText", Json::text(*neat));
        out.add(std::move(edit));
    }
    return out;
}

Json Server::actions(const Json& params) {
    Json out = Json::array();
    const Document* d = find(params);
    if (d == nullptr) return out;
    const std::vector<Json>& only = params["context"]["only"].items();
    if (!only.empty() && std::none_of(only.begin(), only.end(), [](const Json& k) { return k.str() == "quickfix" || k.str().empty(); })) return out;
    const Document::Checked& now = *d->now;
    const SourceFile& file = now.sources.file(now.main);
    const std::uint32_t from = offset(file, params["range"]["start"]), to = offset(file, params["range"]["end"]);
    for (const Diagnostic& m : now.diag.all()) {
        if (m.fixes().empty() || m.span().file != now.main || m.span().start > to || m.span().end < from) continue;
        std::map<std::string, Json> files;
        for (const FixIt& f : m.fixes()) {
            const SourceFile& other = now.sources.file(f.span.file);
            Json edit = Json::object();
            edit.set("range", range(other, f.span)).set("newText", Json::text(f.replacement));
            files.try_emplace(uri_of(other.name()), Json::array()).first->second.add(std::move(edit));
        }
        Json changes = Json::object();
        for (auto& [uri, edits] : files) changes.set(uri, std::move(edits));
        Json action = Json::object();
        action.set("title", Json::text(sentence(now.diag.in_words(m.info().help, m)))).set("kind", Json::text("quickfix"));
        action.set("diagnostics", Json::array().add(diagnostic(now.sources, now.diag, m)));
        action.set("isPreferred", Json::boolean(!m.other_choices())).set("edit", Json::object().set("changes", std::move(changes)));
        out.add(std::move(action));
    }
    return out;
}

} // namespace gijk::lsp
