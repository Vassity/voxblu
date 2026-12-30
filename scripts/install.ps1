$ErrorActionPreference = "Stop"

$Prefix = Join-Path $env:LOCALAPPDATA "Programs\VoxBlu"
$Here = Split-Path -Parent $MyInvocation.MyCommand.Path

if (-not (Test-Path (Join-Path $Here "voxblu.exe"))) {
    throw "Expected voxblu.exe alongside install.ps1"
}

New-Item -ItemType Directory -Force -Path $Prefix | Out-Null
Copy-Item (Join-Path $Here "voxblu.exe") (Join-Path $Prefix "voxblu.exe") -Force
foreach ($doc in @("LICENSE", "THIRD-PARTY-NOTICES.md", "README.md")) {
    $src = Join-Path $Here $doc
    if (Test-Path $src) { Copy-Item $src (Join-Path $Prefix $doc) -Force }
}

$UserPath = [Environment]::GetEnvironmentVariable("Path", "User")
if (-not $UserPath) { $UserPath = "" }
if ($UserPath -notlike "*$Prefix*") {
    [Environment]::SetEnvironmentVariable("Path", "$UserPath;$Prefix", "User")
}

Write-Host "Installed VoxBlu to $Prefix\voxblu.exe"
Write-Host "Restart your terminal, then run 'voxblu' or bind 'voxblu toggle --launch' to a hotkey."
