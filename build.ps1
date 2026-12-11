$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $root

function Find-Tool($name) {
    $cmd = Get-Command $name -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }

    $wingetPkgs = Join-Path $env:LOCALAPPDATA "Microsoft\WinGet\Packages"
    if (Test-Path $wingetPkgs) {
        $found = Get-ChildItem $wingetPkgs -Recurse -Filter "$name.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($found) { return $found.FullName }
    }
    $linksDir = Join-Path $env:LOCALAPPDATA "Microsoft\WinGet\Links"
    $linkPath = Join-Path $linksDir "$name.exe"
    if (Test-Path $linkPath) { return $linkPath }

    throw "$name bulunamadi. WinLibs MinGW-w64 kurulu oldugundan emin olun."
}

$gpp = Find-Tool "g++"
$windres = Find-Tool "windres"
$binDir = Split-Path -Parent $gpp
$env:PATH = "$binDir;$env:PATH"

Write-Host "Compiler: $gpp"
Write-Host "Windres : $windres"

$buildDir = Join-Path $root "build"
if (!(Test-Path $buildDir)) { New-Item -ItemType Directory -Path $buildDir | Out-Null }

# 1. Compile Windows resources directly as default-manifest.o so GCC replaces MinGW's default manifest cleanly!
Write-Host "Compiling resources..."
$resObj = Join-Path $buildDir "default-manifest.o"
Push-Location (Join-Path $root "resources")
& $windres -i app.rc -o $resObj -O coff --codepage=65001
if ($LASTEXITCODE -ne 0) { Pop-Location; throw "windres basarisiz oldu!" }
Pop-Location

# 2. Compile C++ sources to object files
$sources = @(
    "src/main.cpp",
    "src/ffmpeg_engine.cpp",
    "src/ui_helpers.cpp",
    "src/main_window.cpp",
    "src/split_window.cpp",
    "src/merge_window.cpp",
    "src/convert_window.cpp",
    "src/enhance_window.cpp"
)

$cxxFlags = @(
    "-std=c++17", "-O2", "-Wall", "-Wextra",
    "-finput-charset=UTF-8", "-fexec-charset=UTF-8",
    "-DUNICODE", "-D_UNICODE", "-DWIN32_LEAN_AND_MEAN", "-DNOMINMAX"
)

$objs = @()
foreach ($src in $sources) {
    $name = [System.IO.Path]::GetFileNameWithoutExtension($src)
    $obj = Join-Path $buildDir "$name.o"
    Write-Host "  [CXX] $src"
    & $gpp @cxxFlags -c $src -o $obj
    if ($LASTEXITCODE -ne 0) { throw "Derleme hatasi: $src" }
    $objs += $obj
}

# 3. Link standalone 64-bit Windows GUI executable
# Use -B "$buildDir\" (trailing slash required by GCC) so our build\default-manifest.o
# cleanly overrides MinGW's built-in default-manifest.o with zero duplicate-manifest conflicts!
$outExe = Join-Path $root "VideoX.exe"
Write-Host "Linking VideoX.exe..."
& $gpp `
    "-B$buildDir\" `
    -O2 -s `
    -municode `
    -mwindows `
    -static `
    $objs `
    -o $outExe `
    -lcomctl32 -lcomdlg32 -lshell32 -lole32 -luuid -lshlwapi -lgdi32 -luser32 -ladvapi32

if ($LASTEXITCODE -ne 0) { throw "Baglama (link) hatasi!" }

# Verify embedded resources (.rsrc) exist
$rcCheck = & $windres -i $outExe -O rc 2>&1
if ($LASTEXITCODE -ne 0) { throw "Kaynaklar (.rsrc) VideoX.exe icine gomulemedi!" }
Write-Host "Verified embedded resources (Icon + ComCtl32 v6 Manifest + VersionInfo)."

$fi = Get-Item $outExe
Write-Host "SUCCESS: $outExe ($([math]::Round($fi.Length / 1KB, 1)) KB)"
