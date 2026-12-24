#requires -Version 5.1
<#
.SYNOPSIS
One-command verification for the LCDWIKI ES3C28P board demo.

.DESCRIPTION
Builds and tests the five virtual parts, builds the firmware, makes a test
SD card image in a temporary folder, then runs esp-emu in WSL with the
scripted control checks. It fails if a part or firmware build fails, a
STAGE: line is missing or out of order, an LCD frame is wrong, or the
recorded melody WAV is missing or wrong.

Run from the fork root:
  powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts\verify-es3c28p.ps1

The ESP-IDF path is C:\esp\v6.1.1\esp-idf, the same as build-firmware.ps1.
WSL Debian must have python3 and esp-emu.
#>
[CmdletBinding()]
param(
    [string]$Distro = 'Debian',
    [ValidateRange(5, 120)]
    [int]$RunTimeout = 20
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$idfPath = 'C:\esp\v6.1.1\esp-idf'
$parts = @('ili9341', 'ft6336g', 'es8311', 'ws2812', 'battery')
$stage = $null

function Convert-ToWslPath([string]$Path) {
    $full = [System.IO.Path]::GetFullPath($Path)
    if ($full -notmatch '^([A-Za-z]):\\(.*)$') {
        throw "Path is not on a Windows drive: $full"
    }
    $drive = $Matches[1].ToLowerInvariant()
    $rest = $Matches[2].Replace('\', '/')
    return "/mnt/$drive/$rest"
}

$exitCode = 0
try {
    foreach ($tool in @('cargo', 'wsl.exe')) {
        if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) {
            throw "$tool was not found in PATH"
        }
    }

    Write-Host "== Checking WSL distro '$Distro'"
    & wsl.exe -d $Distro -- bash -lc 'python3 --version'
    if ($LASTEXITCODE -ne 0) {
        throw "WSL distro '$Distro' is not usable"
    }
    & wsl.exe -d $Distro -- bash -lc 'test -x "$HOME/.local/bin/esp-emu" || command -v esp-emu >/dev/null'
    if ($LASTEXITCODE -ne 0) {
        throw "esp-emu was not found in WSL distro '$Distro'"
    }

    $wasmFiles = @{}
    foreach ($part in $parts) {
        $partDir = Join-Path $root "examples\parts\$part"
        if (-not (Test-Path -LiteralPath (Join-Path $partDir 'Cargo.toml'))) {
            throw "part source folder is missing: $partDir"
        }
        Write-Host "== [$part] cargo test"
        Push-Location $partDir
        try {
            & cargo test
            if ($LASTEXITCODE -ne 0) {
                throw "cargo test failed for part '$part' (exit code $LASTEXITCODE)"
            }
            Write-Host "== [$part] cargo build --release --target wasm32-unknown-unknown"
            & cargo build --release --target wasm32-unknown-unknown
            if ($LASTEXITCODE -ne 0) {
                throw "cargo build failed for part '$part' (exit code $LASTEXITCODE)"
            }
        } finally {
            Pop-Location
        }
        $wasm = Join-Path $partDir "target\wasm32-unknown-unknown\release\$part.wasm"
        if (-not (Test-Path -LiteralPath $wasm)) {
            throw "part build did not make $wasm"
        }
        $wasmFiles[$part] = $wasm
    }

    Write-Host '== Firmware build'
    $buildScript = Join-Path $PSScriptRoot 'build-firmware.ps1'
    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $buildScript
    if ($LASTEXITCODE -ne 0) {
        throw "firmware build failed (exit code $LASTEXITCODE)"
    }
    $firmware = Join-Path $root 'firmware\lcdwiki_es3c28p_demo\lcdwiki_es3c28p_demo.bin'
    if (-not (Test-Path -LiteralPath $firmware)) {
        throw "firmware output is missing: $firmware"
    }

    $stage = Join-Path ([System.IO.Path]::GetTempPath()) ("es3c28p-verify-" + [Guid]::NewGuid().ToString('N').Substring(0, 8))
    New-Item -ItemType Directory -Path $stage -Force | Out-Null
    Write-Host "== Staging run files in $stage"
    Copy-Item -LiteralPath (Join-Path $root 'examples\boards\lcdwiki_es3c28p\board.json') -Destination (Join-Path $stage 'board.json')
    Copy-Item -LiteralPath $firmware -Destination (Join-Path $stage 'lcdwiki_es3c28p_demo.bin')
    $screenHashes = Join-Path $root 'firmware\lcdwiki_es3c28p_demo\main\screens.sha256'
    if (-not (Test-Path -LiteralPath $screenHashes)) {
        throw "screen hash list is missing: $screenHashes"
    }
    Copy-Item -LiteralPath $screenHashes -Destination (Join-Path $stage 'screens.sha256')
    foreach ($part in $parts) {
        Copy-Item -LiteralPath $wasmFiles[$part] -Destination (Join-Path $stage "$part.wasm")
    }

    Write-Host '== Making card.img'
    $cardRoot = Join-Path $stage 'card-root'
    New-Item -ItemType Directory -Path $cardRoot -Force | Out-Null
    Set-Content -LiteralPath (Join-Path $cardRoot 'hello.txt') -Value 'hello from the ES3C28P card' -Encoding ascii
    $fatfsgen = Join-Path $idfPath 'components\fatfs\fatfsgen.py'
    if (-not (Test-Path -LiteralPath $fatfsgen)) {
        throw "fatfsgen.py is missing: $fatfsgen"
    }
    $pythonEnvRoot = Join-Path $env:USERPROFILE '.espressif\python_env'
    $idfPython = Get-ChildItem -LiteralPath $pythonEnvRoot -Directory -ErrorAction SilentlyContinue |
        Where-Object { $_.Name -like 'idf*_env' } |
        Sort-Object Name -Descending |
        ForEach-Object { Join-Path $_.FullName 'Scripts\python.exe' } |
        Where-Object { Test-Path -LiteralPath $_ } |
        Select-Object -First 1
    if (-not $idfPython) {
        throw "ESP-IDF Python environment not found under $pythonEnvRoot"
    }
    $cardImage = Join-Path $stage 'card.img'
    & $idfPython $fatfsgen --long_name_support --sector_size 512 --partition_size 4194304 --output_file $cardImage $cardRoot
    if ($LASTEXITCODE -ne 0) {
        throw "fatfsgen.py failed (exit code $LASTEXITCODE)"
    }
    if (-not (Test-Path -LiteralPath $cardImage) -or
        (Get-Item -LiteralPath $cardImage).Length -ne 4194304) {
        throw 'card.img was not created correctly'
    }

    $wslStage = Convert-ToWslPath $stage
    $wslCheck = Convert-ToWslPath (Join-Path $PSScriptRoot 'check-es3c28p-emu.py')
    $wslCmd = "cd '$wslStage' && python3 '$wslCheck' --run-timeout $RunTimeout"
    Write-Host "== Emulator end-to-end checks (WSL $Distro)"
    & wsl.exe -d $Distro -- bash -lc $wslCmd
    if ($LASTEXITCODE -ne 0) {
        throw "emulator checks failed (exit code $LASTEXITCODE)"
    }

    Write-Host '== VERIFY PASSED'
} catch {
    Write-Host "VERIFY FAILED: $($_.Exception.Message)" -ForegroundColor Red
    $exitCode = 1
} finally {
    if ($stage -and (Test-Path -LiteralPath $stage)) {
        Remove-Item -LiteralPath $stage -Recurse -Force -ErrorAction SilentlyContinue
    }
}

exit $exitCode
