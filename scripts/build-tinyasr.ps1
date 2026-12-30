$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $PSScriptRoot
$PinFile = Join-Path $Root "third_party\tinyasr\PIN"
$OutDir = Join-Path $Root "build\tinyasr"
$SrcDir = Join-Path $Root "build\tinyasr-src"
$Pin = (Get-Content $PinFile -Raw).Trim()

$LibPath = Join-Path $OutDir "tinyasr.lib"
$Marker = Join-Path $OutDir ".built-pin"
if ((Test-Path $LibPath) -and (Test-Path $Marker) -and ((Get-Content $Marker -Raw).Trim() -eq $Pin)) {
    Write-Host "tinyasr already built at $Pin"
    exit 0
}

New-Item -ItemType Directory -Force -Path (Join-Path $Root "build"), (Join-Path $OutDir "include") | Out-Null

if (-not (Test-Path (Join-Path $SrcDir ".git"))) {
    New-Item -ItemType Directory -Force -Path $SrcDir | Out-Null
    git -C $SrcDir init -q
    git -C $SrcDir remote add origin https://github.com/dkaraush/tinyasr.git
}

git -C $SrcDir fetch --depth 1 origin $Pin
git -C $SrcDir checkout -q --detach $Pin

Push-Location $SrcDir
try {
    cargo build --release --features c-api
} finally {
    Pop-Location
}

Copy-Item (Join-Path $SrcDir "target\release\tinyasr.lib") $LibPath -Force
Copy-Item (Join-Path $SrcDir "include\tinyasr.h") (Join-Path $OutDir "include\tinyasr.h") -Force
Copy-Item (Join-Path $SrcDir "include\tinylid.h") (Join-Path $OutDir "include\tinylid.h") -Force
Set-Content -Path $Marker -Value $Pin -NoNewline
Write-Host "Built tinyasr.lib at $Pin -> $OutDir"
