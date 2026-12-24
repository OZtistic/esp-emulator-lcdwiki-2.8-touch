param(
    [ValidateRange(0, 1000000000)]
    [int]$Iterations = 0
)
$ErrorActionPreference = 'Stop'
Remove-Item Env:MSYSTEM -ErrorAction SilentlyContinue
Remove-Item Env:MSYS -ErrorAction SilentlyContinue
. 'C:\esp\v6.1.1\esp-idf\export.ps1' | Out-Null
$proj = (Resolve-Path (Join-Path $PSScriptRoot '..\firmware\coremark_es3c28p')).Path
Set-Location $proj
if (-not (Test-Path 'sdkconfig')) {
    idf.py set-target esp32s3
    if ($LASTEXITCODE -ne 0) { exit 1 }
}
idf.py "-DCOREMARK_ITERATIONS=$Iterations" build
if ($LASTEXITCODE -ne 0) { exit 1 }
if (-not (Test-Path 'build\coremark_es3c28p.bin')) { exit 1 }
if (-not (Test-Path 'build\coremark_es3c28p.elf')) { exit 1 }
idf.py merge-bin -o merged_flash.bin
if ($LASTEXITCODE -ne 0) { exit 1 }
if (-not (Test-Path 'build\merged_flash.bin')) { exit 1 }
Copy-Item 'build\merged_flash.bin' 'coremark_es3c28p.bin' -Force
Get-Item 'coremark_es3c28p.bin', 'build\coremark_es3c28p.elf' | Select-Object Name, Length
