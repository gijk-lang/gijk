# Gijk in your editor

`gijk-lsp` is a program that editors start in the background. While you type, it shows the mistakes that `gijk check` finds,
and it offers the fixes that gijk is sure about. It also shows types, goes to where a name is declared, and formats files.
You get it together with `gijk`.

## VS Code

There is no page in the VS Code marketplace yet, so make the extension yourself. You need [Node.js](https://nodejs.org) 22 or
newer:

```
cd editors/vscode
npm ci
npx vsce package
code --install-extension gijk-0.1.0.vsix
```

Open a `.gijk` file. If VS Code says that `gijk-lsp` could not be started, put its full path into the setting
`gijk.serverPath`.

If you see colours but no mistakes, look for `Restricted Mode` at the top or at the bottom left. Click
it, and trust the folder. VS Code starts no programs in a folder before that. If mistakes still do not show, open the
command list with Ctrl, Shift and P, and choose `Developer: Reload Window`.

When VS Code runs on Windows and Gijk in WSL, install the WSL extension of Microsoft first
(`ms-vscode-remote.remote-wsl`). Then type `code .` in the WSL terminal, in the folder with your programs, and install the
extension from the terminal of the window that opens. Without the WSL extension, the last command ends with
`ERR_UNC_HOST_NOT_ALLOWED`.

| To | do this |
| --- | --- |
| see a type or the comment of a function | hold the mouse over it |
| go to a declaration | F12, or Ctrl and a click |
| use a fix | the light bulb, or Ctrl and `.` |
| format | save the file. Set `editor.formatOnSave` to `false` under `[gijk]` to turn this off |

For C headers in other folders, add the folders to the setting `gijk.includeFolders`.

## Other editors

Every editor with support for the language server protocol can start `gijk-lsp` for files that end with `.gijk`. It talks over
its standard input and output. In Neovim 0.11 or newer:

```lua
vim.filetype.add({ extension = { gijk = "gijk" } })
vim.lsp.config("gijk", { cmd = { "gijk-lsp" }, filetypes = { "gijk" }, root_markers = { ".git" } })
vim.lsp.enable("gijk")
```

Helix, in `languages.toml`:

```toml
[language-server.gijk-lsp]
command = "gijk-lsp"

[[language]]
name = "gijk"
scope = "source.gijk"
file-types = ["gijk"]
comment-token = "//"
indent = { tab-width = 4, unit = "    " }
language-servers = ["gijk-lsp"]
```

`editors/tree-sitter-gijk` is a grammar for [Tree-sitter](https://tree-sitter.github.io), which these editors use for colours.

## What it does not do yet

- It does not complete names while you type.
- While a file has a mistake in its form, such as a missing bracket, types and declarations are not shown.
- It cannot open the standard library, which is inside the compiler.
