param(
    [switch]$SkipTests,
    [switch]$Release
)

$ErrorActionPreference = "Stop"
$Root = $PSScriptRoot
$BuildDir = Join-Path $Root "build"
if (!(Test-Path $BuildDir)) {
    New-Item -ItemType Directory -Path $BuildDir | Out-Null
}

$IconPath = Join-Path $Root "assets\app.ico"
if (!(Test-Path $IconPath)) {
    Write-Host "[1/4] Generating app icon..."
    & (Join-Path $Root "assets\make_icon.ps1") -OutputPath $IconPath
}

Write-Host "[2/4] Compiling resources..."
& windres (Join-Path $Root "assets\app.rc") -O coff -o (Join-Path $BuildDir "app.res")
if ($LASTEXITCODE -ne 0) { throw "windres failed with exit code $LASTEXITCODE" }

$CommonFlags = @(
    "-std=c++20",
    "-O2",
    "-Wall",
    "-Wextra",
    "-Wno-unused-parameter",
    "-Wno-cast-function-type",
    "-DUNICODE",
    "-D_UNICODE",
    "-DWIN32_LEAN_AND_MEAN",
    "-DNOMINMAX",
    "-D_WIN32_WINNT=0x0A00",
    "-DNTDDI_VERSION=0x0A00000B",
    "-I$Root\src"
)

if ($Release) {
    $CommonFlags += "-s"
}

$StaticRuntime = @(
    "-static-libgcc",
    "-static-libstdc++",
    "-Wl,-Bstatic",
    "-lwinpthread",
    "-Wl,-Bdynamic"
)

$WinLibs = @(
    "-ld2d1",
    "-ldwrite",
    "-ld3d11",
    "-ldxgi",
    "-lwindowscodecs",
    "-ldwmapi",
    "-lcomctl32",
    "-lcomdlg32",
    "-lshell32",
    "-lole32",
    "-loleaut32",
    "-luuid",
    "-lgdi32",
    "-luser32",
    "-ladvapi32",
    "-lshlwapi",
    "-lmsimg32",
    "-luxtheme",
    "-lpsapi"
)

$AllSources = Get-ChildItem -Path (Join-Path $Root "src") -Recurse -Filter "*.cpp" | Sort-Object FullName | ForEach-Object { $_.FullName }
$CoreSources = $AllSources | Where-Object { $_ -notmatch '[\\/]src[\\/]app[\\/]main\.cpp$' }

Write-Host "[3/4] Compiling QuickSnap.exe ($($AllSources.Count) source files)..."
$AppArgs = $CommonFlags + $AllSources + @(
    (Join-Path $BuildDir "app.res"),
    "-mwindows",
    "-municode",
    "-o", (Join-Path $BuildDir "QuickSnap.exe")
) + $StaticRuntime + $WinLibs

& g++ @AppArgs
if ($LASTEXITCODE -ne 0) { throw "QuickSnap.exe build failed with exit code $LASTEXITCODE" }

$exeInfo = Get-Item (Join-Path $BuildDir "QuickSnap.exe")
Write-Host ("Built QuickSnap.exe ({0:N0} bytes)" -f $exeInfo.Length)

if (-not $SkipTests) {
    Write-Host "[4/4] Compiling quicksnap_tests.exe..."
    $TestSrc = Join-Path $Root "tests\test_main.cpp"
    if (Test-Path $TestSrc) {
        $TestArgs = $CommonFlags + $CoreSources + @(
            $TestSrc,
            "-municode",
            "-o", (Join-Path $BuildDir "quicksnap_tests.exe")
        ) + $StaticRuntime + $WinLibs

        & g++ @TestArgs
        if ($LASTEXITCODE -ne 0) { throw "quicksnap_tests.exe build failed with exit code $LASTEXITCODE" }
        Write-Host "Built quicksnap_tests.exe"
    } else {
        Write-Host "No tests/test_main.cpp yet, skipping tests."
    }
}

Write-Host "Build completed successfully."
