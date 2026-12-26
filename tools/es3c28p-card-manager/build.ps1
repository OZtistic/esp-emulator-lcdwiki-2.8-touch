$ErrorActionPreference = 'Stop'

function Convert-ToWslPath([string]$Path) {
    $full = [System.IO.Path]::GetFullPath($Path)
    if ($full -notmatch '^([A-Za-z]):\\(.*)$') {
        throw "Path is not on a Windows drive: $full"
    }
    $drive = $Matches[1].ToLowerInvariant()
    $rest = $Matches[2].Replace('\', '/')
    return "/mnt/$drive/$rest"
}

$qt = 'C:/Qt/6.8.3/msvc2022_64'
$cmake = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
if (-not (Test-Path $cmake)) {
    $found = Get-Command cmake -ErrorAction SilentlyContinue
    if (-not $found) { throw 'cmake not found' }
    $cmake = $found.Source
}
if (-not (Test-Path (Join-Path $qt 'lib/cmake/Qt6/Qt6Config.cmake'))) {
    throw "Qt 6 not found at $qt"
}

$src = $PSScriptRoot
$build = Join-Path $src 'build'

& $cmake -S $src -B $build -G 'Visual Studio 17 2022' -A x64 "-DCMAKE_PREFIX_PATH=$qt"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

& $cmake --build $build --config Release
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$exe = Join-Path $build 'Release\es3c28p-card-manager.exe'
if (-not (Test-Path $exe)) { throw "build output missing: $exe" }

if (-not $env:VCINSTALLDIR) {
    $vc = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC'
    if (Test-Path (Join-Path $vc 'Redist')) {
        $env:VCINSTALLDIR = "$vc\"
    }
}

$deploy = Join-Path $qt 'bin\windeployqt.exe'
if (Test-Path $deploy) {
    & $deploy --release --compiler-runtime --no-translations --no-opengl-sw --no-system-d3d-compiler --no-system-dxc-compiler $exe
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

$testExe = Join-Path $build 'Release\es3c28p-card-tests.exe'
if (-not (Test-Path $testExe)) { throw "test output missing: $testExe" }
$env:PATH = (Join-Path $qt 'bin') + ';' + $env:PATH
& $testExe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$checkImage = Join-Path ([System.IO.Path]::GetTempPath()) ("es3c28p-card-check-" + [Guid]::NewGuid().ToString('N').Substring(0, 8) + ".img")
try {
    & $testExe --write-check-image $checkImage
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    $wslImage = Convert-ToWslPath $checkImage
    $wslScript = Convert-ToWslPath (Join-Path $PSScriptRoot 'check-fat32-wsl.sh')
    & wsl.exe -d Debian -- bash $wslScript $wslImage
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
} finally {
    Remove-Item -LiteralPath $checkImage -Force -ErrorAction SilentlyContinue
}

Get-Item $exe | Select-Object Name, Length
