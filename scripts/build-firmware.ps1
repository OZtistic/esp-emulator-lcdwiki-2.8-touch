$ErrorActionPreference = 'Stop'
Remove-Item Env:MSYSTEM -ErrorAction SilentlyContinue
Remove-Item Env:MSYS -ErrorAction SilentlyContinue
. 'C:\esp\v6.1.1\esp-idf\export.ps1' | Out-Null
$proj = (Resolve-Path (Join-Path $PSScriptRoot '..\firmware\lcdwiki_es3c28p_demo')).Path
& python (Join-Path $PSScriptRoot 'make-screens-data.py')
if ($LASTEXITCODE -ne 0) { exit 1 }
Set-Location $proj
if (-not (Test-Path 'sdkconfig')) {
    idf.py set-target esp32s3
    if ($LASTEXITCODE -ne 0) { exit 1 }
}
idf.py build
if ($LASTEXITCODE -ne 0) { exit 1 }
if (-not (Test-Path 'build\lcdwiki_es3c28p_demo.bin')) { exit 1 }
idf.py merge-bin -o merged_flash.bin
if ($LASTEXITCODE -ne 0) { exit 1 }
if (-not (Test-Path 'build\merged_flash.bin')) { exit 1 }
Copy-Item 'build\merged_flash.bin' 'lcdwiki_es3c28p_demo.bin' -Force
Get-Item 'lcdwiki_es3c28p_demo.bin' | Select-Object Name, Length
