# Installs gijk and gijk-lsp on Windows, for this user only.
#
#   irm https://raw.githubusercontent.com/gijk-lang/gijk/main/packaging/install.ps1 | iex
#
# $env:GIJK_VERSION = "0.1.0"    a certain version, otherwise the newest
# $env:GIJK_BIN = "C:\folder"    where the programs go
# $env:GIJK_FROM = "C:\folder"   use the files in this folder instead of downloading them

function Install-Gijk {
    $ErrorActionPreference = "Stop"
    $ProgressPreference = "SilentlyContinue"
    $name = "gijk-windows-x86_64.zip"
    $bin = if ($env:GIJK_BIN) { $env:GIJK_BIN } else { Join-Path $env:LOCALAPPDATA "Programs\gijk\bin" }
    $work = Join-Path ([IO.Path]::GetTempPath()) ("gijk-" + [Guid]::NewGuid())
    New-Item -ItemType Directory $work | Out-Null
    try {
        if ($env:GIJK_FROM) {
            Copy-Item (Join-Path $env:GIJK_FROM $name), (Join-Path $env:GIJK_FROM "SHA256SUMS") $work
        } else {
            $from = "https://github.com/gijk-lang/gijk/releases"
            $from = if ($env:GIJK_VERSION) { "$from/download/v$env:GIJK_VERSION" } else { "$from/latest/download" }
            foreach ($file in $name, "SHA256SUMS") {
                Write-Host "downloading $from/$file"
                Invoke-WebRequest "$from/$file" -OutFile (Join-Path $work $file) -UseBasicParsing
            }
        }

        # The right file, and all of it?
        $line = Get-Content (Join-Path $work "SHA256SUMS") | Where-Object { ($_ -split "\s+\*?")[1] -eq $name }
        $got = (Get-FileHash (Join-Path $work $name) -Algorithm SHA256).Hash
        if (-not $line -or ($line -split "\s+")[0] -ne $got) { throw "$name does not match its checksum, so nothing was installed" }

        Expand-Archive (Join-Path $work $name) $work
        New-Item -ItemType Directory -Force $bin | Out-Null
        Copy-Item (Join-Path $work "gijk\bin\*.exe") $bin -Force
        Write-Host "installed $(& (Join-Path $bin 'gijk.exe') --version) in $bin"

        $path = [Environment]::GetEnvironmentVariable("Path", "User")
        if (($path -split ";") -notcontains $bin) {
            [Environment]::SetEnvironmentVariable("Path", (@($path, $bin) | Where-Object { $_ }) -join ";", "User")
            Write-Host "Open a new terminal, so that it finds gijk."
        }
        $env:Path = "$env:Path;$bin"

        # gijk needs a C compiler. When there is none, its message says what to type.
        $hello = Join-Path $work "hello.gijk"
        [IO.File]::WriteAllText($hello, "pub fn main():`n    print(`"Gijk works. Your first program: https://github.com/gijk-lang/gijk/blob/main/docs/first-hour.md`")`n")
        & (Join-Path $bin "gijk.exe") run $hello
        if ($LASTEXITCODE -ne 0) { Write-Host "gijk is installed, but it cannot make programs yet. The help line above says what is missing." }
    } finally {
        Remove-Item -Recurse -Force $work
    }
}

Install-Gijk
