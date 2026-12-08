# Nap ban build san (build\your-eyes-esp32-firmware.ino.merged.bin) vao board, roi nap token tu .env.
# Khong can bien dich lai — dung khi ban build duoc lam tren may khac (server).
#
#   powershell -ExecutionPolicy Bypass -File tools\nap_firmware.ps1 -Port COM10
#
# Nap khong vao (bao "Wrong boot mode"): giu BOOT, bam-nha RST, nha BOOT, chay lai.
param(
  [string]$Port = "COM10",
  [int]$Baud    = 115200,
  [string]$Bin  = (Join-Path $PSScriptRoot "..\build\your-eyes-esp32-firmware.ino.merged.bin")
)
$ErrorActionPreference = "Stop"

if (-not (Test-Path $Bin)) { throw "Khong thay file build: $Bin" }

# esptool di kem core esp32 cua Arduino IDE — lay ban moi nhat co san.
$root = Join-Path $env:LOCALAPPDATA "Arduino15\packages\esp32\tools\esptool_py"
$esptool = Get-ChildItem $root -Recurse -Filter esptool.exe -ErrorAction SilentlyContinue |
           Sort-Object FullName -Descending | Select-Object -First 1
if (-not $esptool) { throw "Khong thay esptool.exe trong $root (cai core esp32 trong Arduino IDE truoc)" }

Write-Host "Nap $Bin vao $Port bang $($esptool.FullName)"
& $esptool.FullName --chip esp32s3 --port $Port --baud $Baud write_flash -z 0x0 $Bin
if ($LASTEXITCODE -ne 0) { throw "Nap firmware that bai (ma $LASTEXITCODE)" }

# Cho board khoi dong lai va mo lai cong USB CDC truoc khi gui token.
Start-Sleep -Seconds 6
& (Join-Path $PSScriptRoot "nap_token.ps1") -Port $Port
