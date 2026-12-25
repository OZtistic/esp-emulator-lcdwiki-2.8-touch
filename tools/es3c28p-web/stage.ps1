param(
    [string]$ReleaseArchive = ""
)

$ErrorActionPreference = 'Stop'
$Version = '1.6.0'
$WebDir = (Resolve-Path $PSScriptRoot).Path
$ForkRoot = (Resolve-Path (Join-Path $WebDir '../..')).Path
$Stage = [System.IO.Path]::GetFullPath((Join-Path $WebDir 'www'))
$PartNames = @('ili9341', 'ft6336g', 'es8311', 'ws2812', 'battery')
$IsWin = [System.Environment]::OSVersion.Platform -eq [System.PlatformID]::Win32NT
$HomeDir = if ($env:USERPROFILE) { $env:USERPROFILE } else { $HOME }
$TempDir = if ($env:TEMP) { $env:TEMP } else { [System.IO.Path]::GetTempPath() }

function Get-Firmware {
    $firmware = Join-Path $ForkRoot 'firmware/lcdwiki_es3c28p_demo/lcdwiki_es3c28p_demo.bin'
    if (-not (Test-Path $firmware)) {
        if (-not $IsWin) {
            throw 'firmware image not found. Build it first, for example in the espressif/idf container.'
        }
        Write-Host 'Firmware image not found. Building it...'
        & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $ForkRoot 'scripts/build-firmware.ps1') | Out-Host
        if ($LASTEXITCODE -ne 0) { throw 'firmware build failed' }
    }
    return $firmware
}

function Get-Parts {
    foreach ($name in $PartNames) {
        $wasm = Join-Path $ForkRoot "examples/parts/$name/target/wasm32-unknown-unknown/release/$name.wasm"
        if (-not (Test-Path $wasm)) {
            Write-Host "Part $name not found. Building it..."
            Push-Location (Join-Path $ForkRoot "examples/parts/$name")
            try {
                cargo build --release --target wasm32-unknown-unknown | Out-Host
                if ($LASTEXITCODE -ne 0) { throw "part build failed: $name" }
            } finally {
                Pop-Location
            }
        }
    }
}

function Get-ReleaseArchive {
    if ($ReleaseArchive) {
        if (-not (Test-Path $ReleaseArchive)) { throw "release archive not found: $ReleaseArchive" }
        return (Resolve-Path $ReleaseArchive).Path
    }
    $candidates = @(
        (Join-Path $HomeDir "Downloads/esp-emu-$Version-wasm.tar.gz"),
        (Join-Path $TempDir "esp-emu-wasm-$Version/esp-emu-$Version-wasm.tar.gz")
    )
    $found = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
    if ($found) { return (Resolve-Path $found).Path }

    $downloadDir = Join-Path $TempDir "esp-emu-wasm-$Version"
    New-Item -ItemType Directory -Force $downloadDir | Out-Null
    $target = Join-Path $downloadDir "esp-emu-$Version-wasm.tar.gz"
    $url = "https://github.com/espressif/esp-emulator/releases/download/v$Version/esp-emu-$Version-wasm.tar.gz"
    Write-Host "Downloading $url"
    Invoke-WebRequest -Uri $url -OutFile $target
    return $target
}

$firmware = Get-Firmware
Get-Parts
$archive = Get-ReleaseArchive

$extract = Join-Path $TempDir "es3c28p-web-stage-$PID"
New-Item -ItemType Directory -Force $extract | Out-Null
try {
    $tar = 'tar'
    if ($IsWin) {
        $winTar = Join-Path $env:SystemRoot 'System32/tar.exe'
        if (Test-Path $winTar) { $tar = $winTar }
    }
    Write-Host "Unpacking $archive"
    & $tar -xzf $archive -C $extract
    if ($LASTEXITCODE -ne 0) { throw "could not unpack $archive" }

    $archiveWww = Join-Path $extract "esp-emu-$Version-wasm/www"
    if (-not (Test-Path $archiveWww)) { throw "archive has no esp-emu-$Version-wasm/www folder" }

    if (Test-Path $Stage) { Remove-Item -Recurse -Force $Stage }
    New-Item -ItemType Directory -Force $Stage | Out-Null

    $runtime = @(
        'pkg/esp_emu.js',
        'pkg/esp_emu_bg.wasm',
        'pkg/LICENSE',
        'cosim.js',
        'part-worker.js',
        'vendor/esp_cosim_pb.js'
    )
    foreach ($rel in $runtime) {
        $src = Join-Path $archiveWww $rel
        if (-not (Test-Path $src)) { throw "release archive is missing $rel" }
        $dst = Join-Path $Stage $rel
        New-Item -ItemType Directory -Force (Split-Path $dst) | Out-Null
        Copy-Item $src $dst
    }

    foreach ($file in @('index.html', 'es3c28p.html', 'es3c28p.js', 'es3c28p.css', 'serve.py')) {
        Copy-Item (Join-Path $WebDir $file) (Join-Path $Stage $file)
    }
    Copy-Item (Join-Path $ForkRoot 'examples/boards/lcdwiki_es3c28p/board.json') (Join-Path $Stage 'board.json')
    Copy-Item $firmware (Join-Path $Stage 'lcdwiki_es3c28p_demo.bin')

    foreach ($name in $PartNames) {
        $wasm = Join-Path $ForkRoot "examples/parts/$name/target/wasm32-unknown-unknown/release/$name.wasm"
        Copy-Item $wasm (Join-Path $Stage "$name.wasm")
    }

    $indexPage = Join-Path $Stage 'index.html'
    if (-not (Test-Path $indexPage)) { throw 'staged folder has no index.html' }
    if (-not (Select-String -Path $indexPage -Pattern 'es3c28p.html' -SimpleMatch -Quiet)) {
        throw 'staged index.html does not point to es3c28p.html'
    }

    Write-Host "Staged in $Stage"
    Write-Host "Run: python serve.py 8080 (in the staged folder)"
    Write-Host "Open: http://127.0.0.1:8080/es3c28p.html"
} finally {
    if (Test-Path $extract) { Remove-Item -Recurse -Force $extract }
}
