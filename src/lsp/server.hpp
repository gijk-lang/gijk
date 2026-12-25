// The language server: gets messages of an editor and answers them. It knows nothing about how they travel.
// Protocol: https://microsoft.github.io/language-server-protocol
#pragma once

#include "lsp/json.hpp"
#include "sema/c_header.hpp"
#include "sema/resolver.hpp"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gijk::lsp {

// "file:///home/ada/a%20b.gijk" and "/home/ada/a b.gijk". Paths use "/" on every system.
std::string path_of(std::string_view uri);
std::string uri_of(std::string_view path);

class Server {
public:
    // `disk` reads files that are not open in the editor. `folders` are for C headers.
    Server(FileReader disk, std::vector<std::string> folders);
    ~Server();
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    // Takes one message and gives all messages that go back.
    std::vector<std::string> handle(std::string_view message);

    // Set after the last message. The program should end with this exit code.
    std::optional<int> finished() const { return finished_; }

private:
    struct Document; // one open file, and what gijk found out about the program that starts there

    void notification(const std::string& method, const Json& params);
    std::optional<Json> request(const std::string& method, const Json& params); // empty: no such method
    Json initialize(const Json& params);
    Json hover(const Json& params);
    Json definition(const Json& params);
    Json formatting(const Json& params);
    Json actions(const Json& params);

    void changed(const std::string& path);
    void check(Document& document);
    void publish(Document& document);
    void show(const std::string& path, Json diagnostics);
    std::optional<std::string> read(const std::string& path) const;
    std::string root_for(const std::string& path, const std::string& text) const;
    Document* find(const Json& params);
    void send(Json message);

    FileReader disk_;
    std::vector<std::string> folders_;
    std::map<std::string, std::unique_ptr<Document>> open_; // by path
    std::map<std::pair<std::string, std::string>, CHeader> headers_; // name and folder
    std::string workspace_; // the folder that is open in the editor, or empty
    std::vector<std::string> out_;
    bool started_ = false, stopping_ = false;
    std::optional<int> finished_;
};

} // namespace gijk::lsp
