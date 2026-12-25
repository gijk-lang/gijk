#!/bin/sh
# Installs gijk and gijk-lsp on Linux and macOS, for this user only. Nothing here needs sudo.
#
#   curl -fsSL https://raw.githubusercontent.com/gijk-lang/gijk/main/packaging/install.sh | sh
#
# GIJK_VERSION=0.1.0     a certain version, otherwise the newest
# GIJK_BIN=/some/folder  where the programs go, otherwise ~/.local/bin
# GIJK_FROM=/a/folder    use the files in this folder instead of downloading them
set -eu

stop() { echo "install.sh: $1" >&2; exit 1; }
has() { command -v "$1" >/dev/null 2>&1; }

main() {
    case "$(uname -s)" in
        Linux) system=linux ;;
        Darwin) system=macos ;;
        *) stop "this script is for Linux and macOS. On Windows, use packaging/install.ps1" ;;
    esac
    case "$(uname -m)" in
        x86_64 | amd64) machine=x86_64 ;;
        arm64 | aarch64) machine=arm64 ;;
        *) stop "there is no ready program for $(uname -m). Build it from the source: https://github.com/gijk-lang/gijk" ;;
    esac
    if [ "$system" = macos ]; then machine=universal; fi # one file for both kinds of Mac
    name="gijk-$system-$machine.tar.gz"
    bin="${GIJK_BIN:-$HOME/.local/bin}"

    work=$(mktemp -d)
    trap 'rm -rf "$work"' EXIT
    if [ -n "${GIJK_FROM:-}" ]; then
        cp "$GIJK_FROM/$name" "$GIJK_FROM/SHA256SUMS" "$work/"
    else
        from=https://github.com/gijk-lang/gijk/releases
        if [ -n "${GIJK_VERSION:-}" ]; then from="$from/download/v$GIJK_VERSION"; else from="$from/latest/download"; fi
        for file in "$name" SHA256SUMS; do
            echo "downloading $from/$file"
            if has curl; then curl -fsSL -o "$work/$file" "$from/$file" || stop "the download failed"
            elif has wget; then wget -qO "$work/$file" "$from/$file" || stop "the download failed"
            else stop "it needs curl or wget"; fi
        done
    fi

    # The right file, and all of it?
    want=$(awk -v name="$name" '$2 == name || $2 == "*" name { print $1 }' "$work/SHA256SUMS")
    if has sha256sum; then got=$(sha256sum "$work/$name"); else got=$(shasum -a 256 "$work/$name"); fi
    [ -n "$want" ] && [ "${got%% *}" = "$want" ] || stop "$name does not match its checksum, so nothing was installed"

    tar -xzf "$work/$name" -C "$work"
    mkdir -p "$bin"
    for program in gijk gijk-lsp; do
        # A new file with a new name first, so that a gijk that is running is not disturbed.
        cp "$work/gijk/bin/$program" "$bin/$program.new"
        chmod 755 "$bin/$program.new"
        mv -f "$bin/$program.new" "$bin/$program"
    done
    echo "installed $("$bin/gijk" --version) in $bin"

    case ":$PATH:" in
        *":$bin:"*) ;;
        *)
            case "${SHELL:-}" in */zsh) file="$HOME/.zshrc" ;; *) file="$HOME/.bashrc" ;; esac
            echo
            echo "Your terminal does not look for programs in that folder yet. Type this once, and open a new terminal:"
            echo "  echo 'export PATH=\"$bin:\$PATH\"' >> $file"
            ;;
    esac

    # gijk needs a C compiler. When there is none, its message says what to type.
    printf 'pub fn main():\n    print("Gijk works. Your first program: https://github.com/gijk-lang/gijk/blob/main/docs/first-hour.md")\n' >"$work/hello.gijk"
    echo
    "$bin/gijk" run "$work/hello.gijk" || { echo; echo "gijk is installed, but it cannot make programs yet. The help line above says what is missing."; }
}

main # at the end, so that half a download does nothing
