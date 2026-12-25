$ErrorActionPreference = 'Stop'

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

$exe = Join-Path $build 'Release\es3c28p-gui.exe'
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

$testExe = Join-Path $build 'Release\es3c28p-gui-tests.exe'
if (-not (Test-Path $testExe)) { throw "test output missing: $testExe" }
$env:PATH = (Join-Path $qt 'bin') + ';' + $env:PATH
& $testExe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$smokeExe = Join-Path $build 'Release\es3c28p-gui-smoke.exe'
if (-not (Test-Path $smokeExe)) { throw "smoke test output missing: $smokeExe" }
& $smokeExe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Get-Item $exe | Select-Object Name, Length
