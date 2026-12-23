# Safe flash tool for the LCDWIKI ES3C28P board (ESP32-S3, 16 MB flash).
#
# Default (no switches): check only. Validate the image and the board, read a
# full 16 MB backup of the current flash, then print the write command. No
# flash write happens.
#
#   -Flash: run the checks and the backup, write the merged image at 0x0,
#           verify the flash against the file, then reset. Stop on any error.
#   -Restore <backup.bin>: write a 16 MB backup back at 0x0 and verify it.
#
# The script stops if the port is not the Espressif USB Serial/JTAG device
# (VID_303A PID_1001), if the chip is not ESP32-S3, if the flash is not 16 MB,
# if the image is not an ESP32-S3 16 MB image, or if the backup size is wrong.
# It never erases the whole flash and never writes to a COM port it cannot
# identify. See FLASH-SAFETY.md at the workspace root for the physical checks.

param(
    [string]$Port,
    [string]$Firmware,
    [switch]$Flash,
    [string]$Restore,
    [string]$BackupDir
)

$ErrorActionPreference = 'Stop'

if ($Flash -and $Restore) {
    Write-Host 'STOPPED: use -Flash or -Restore, not both.'
    exit 1
}

$forkRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$workspaceRoot = (Resolve-Path (Join-Path $forkRoot '..')).Path
if (-not $Firmware) {
    $Firmware = Join-Path $forkRoot 'firmware\lcdwiki_es3c28p_demo\lcdwiki_es3c28p_demo.bin'
}
if (-not $BackupDir) {
    $BackupDir = Join-Path $workspaceRoot 'flash-backups'
}

$FlashBytes = 16MB
$backupPath = $null

function Find-BoardPort {
    param([string]$Wanted)
    $devices = @(Get-CimInstance Win32_PnPEntity | Where-Object {
        $_.Name -match '\((COM\d+)\)' -and $_.DeviceID -match 'VID_303A&PID_1001'
    })
    if ($Wanted) {
        $match = @($devices | Where-Object { $_.Name -match "\($([regex]::Escape($Wanted))\)" })
        if ($match.Count -ne 1) {
            throw "Port $Wanted is not the Espressif USB Serial/JTAG device (VID_303A PID_1001)."
        }
        return ($match[0].Name -replace '^.*\((COM\d+)\).*$', '$1')
    }
    if ($devices.Count -eq 0) {
        throw 'No Espressif USB Serial/JTAG port found. Connect the board with a data USB cable.'
    }
    if ($devices.Count -gt 1) {
        $names = ($devices | ForEach-Object { $_.Name }) -join ', '
        throw "More than one Espressif USB port found: $names. Pass -Port COMx."
    }
    return ($devices[0].Name -replace '^.*\((COM\d+)\).*$', '$1')
}

function Invoke-Esptool {
    param([string[]]$Arguments)
    $ErrorActionPreference = 'Continue'
    $lines = & python -m esptool @Arguments 2>&1
    $code = $LASTEXITCODE
    $lines | ForEach-Object { Write-Host ("  esptool> " + $_) }
    if ($code -ne 0) {
        throw "esptool failed with exit code $code"
    }
    return (($lines | ForEach-Object { "$_" }) -join "`n")
}

function Test-FirmwareImage {
    param([string]$Path)
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        throw "Firmware file not found: $Path"
    }
    $item = Get-Item -LiteralPath $Path
    if ($item.Length -le 0 -or $item.Length -gt $FlashBytes) {
        throw "Firmware size $($item.Length) is not valid for a 16 MB flash."
    }
    $info = Invoke-Esptool -Arguments @('image-info', $Path)
    if ($info -notmatch '(?i)Detected image type:\s*ESP32-S3') {
        throw 'Firmware is not an ESP32-S3 image.'
    }
    if ($info -notmatch '(?i)Chip ID:\s*9\s*\(ESP32-S3\)') {
        throw 'Firmware header chip ID is not ESP32-S3 (ID 9).'
    }
    if ($info -notmatch '(?i)Flash size:\s*16MB') {
        throw 'Firmware was not built for 16 MB flash.'
    }
    $sha = (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLower()
    $md5 = (Get-FileHash -LiteralPath $Path -Algorithm MD5).Hash.ToLower()
    Write-Host "Image OK: $Path"
    Write-Host "  size=$($item.Length) md5=$md5 sha256=$sha"
}

function Test-Board {
    param([string]$PortName)
    $base = @('--chip', 'esp32s3', '--port', $PortName, '--baud', '921600')
    Write-Host "Port OK: $PortName (Espressif USB Serial/JTAG)"
    $info = Invoke-Esptool -Arguments ($base + @('flash-id'))
    if ($info -notmatch '(?i)ESP32-S3') {
        throw 'Chip is not ESP32-S3.'
    }
    if ($info -notmatch '(?i)flash size:\s*16MB') {
        throw 'Flash size is not 16 MB.'
    }
    Write-Host 'Board OK: ESP32-S3, 16 MB flash'
}

function Read-Backup {
    param([string]$PortName)
    if (-not (Test-Path -LiteralPath $BackupDir)) {
        New-Item -ItemType Directory -Path $BackupDir -Force | Out-Null
    }
    $stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $path = Join-Path $BackupDir "es3c28p-flash-$stamp.bin"
    if (Test-Path -LiteralPath $path) {
        throw "Backup file already exists: $path"
    }
    Write-Host "Reading full 16 MB flash backup to $path ..."
    $base = @('--chip', 'esp32s3', '--port', $PortName, '--baud', '921600')
    Invoke-Esptool -Arguments ($base + @('read-flash', '0x0', '0x1000000', $path)) | Out-Null
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw 'Backup file was not created.'
    }
    $len = (Get-Item -LiteralPath $path).Length
    if ($len -ne $FlashBytes) {
        throw "Backup size is $len bytes, expected $FlashBytes bytes."
    }
    $sha = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLower()
    Write-Host "Backup OK: size=$len sha256=$sha"
    return $path
}

function Write-VerifyImage {
    param(
        [string]$PortName,
        [string]$Path,
        [switch]$RawRestore
    )
    $base = @('--chip', 'esp32s3', '--port', $PortName, '--baud', '921600')
    $mode = @('--flash-mode', 'dio', '--flash-freq', '80m', '--flash-size', '16MB')
    if ($RawRestore) {
        $mode = @('--flash-mode', 'keep', '--flash-freq', 'keep', '--flash-size', 'keep')
    }
    Write-Host "Writing $Path at 0x0 ..."
    Invoke-Esptool -Arguments ($base + @('write-flash') + $mode + @('0x0', $Path)) | Out-Null
    Write-Host 'Verifying flash against the file ...'
    Invoke-Esptool -Arguments ($base + @('verify-flash') + $mode + @('0x0', $Path)) | Out-Null
    Write-Host 'Verify OK.'
}

function Show-RestoreCommand {
    param([string]$Path)
    Write-Host 'To put the old flash back, run:'
    Write-Host "  powershell.exe -NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -Restore `"$Path`""
}

try {
    Remove-Item Env:MSYSTEM -ErrorAction SilentlyContinue
    Remove-Item Env:MSYS -ErrorAction SilentlyContinue
    . 'C:\esp\v6.1.1\esp-idf\export.ps1' | Out-Null

    $boardPort = Find-BoardPort -Wanted $Port
    Test-Board -PortName $boardPort

    if ($Restore) {
        $restorePath = (Resolve-Path -LiteralPath $Restore).Path
        $len = (Get-Item -LiteralPath $restorePath).Length
        if ($len -ne $FlashBytes) {
            throw "Restore file size is $len bytes, expected $FlashBytes bytes (full 16 MB dump)."
        }
        $sha = (Get-FileHash -LiteralPath $restorePath -Algorithm SHA256).Hash.ToLower()
        Write-Host "Restore file OK: $restorePath sha256=$sha"
        Write-VerifyImage -PortName $boardPort -Path $restorePath -RawRestore
        Write-Host 'Restore complete. The board was reset by esptool.'
        exit 0
    }

    $firmwarePath = (Resolve-Path -LiteralPath $Firmware).Path
    Test-FirmwareImage -Path $firmwarePath

    $backupPath = Read-Backup -PortName $boardPort

    if (-not $Flash) {
        Write-Host ''
        Write-Host 'Check and backup complete. No flash write was done.'
        Write-Host 'The write command this script will run with -Flash:'
        Write-Host "  python -m esptool --chip esp32s3 --port $boardPort --baud 921600 write-flash --flash-mode dio --flash-freq 80m --flash-size 16MB 0x0 `"$firmwarePath`""
        Show-RestoreCommand -Path $backupPath
        exit 0
    }

    Write-Host ''
    Write-Host "Flashing $firmwarePath to $boardPort ..."
    Write-VerifyImage -PortName $boardPort -Path $firmwarePath
    Write-Host 'Flash complete and verified. The board was reset by esptool.'
    Show-RestoreCommand -Path $backupPath
    exit 0
}
catch {
    Write-Host ''
    Write-Host "STOPPED: $($_.Exception.Message)"
    if ($backupPath -and (Test-Path -LiteralPath $backupPath)) {
        Write-Host "A full backup exists: $backupPath"
        Show-RestoreCommand -Path $backupPath
    }
    exit 1
}
