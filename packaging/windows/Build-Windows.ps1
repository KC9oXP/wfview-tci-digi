# Build-Windows.ps1
# Builds wfview TCI Digi on a Windows PC from this source folder, runs the tests and makes both
# Windows packages (portable zip and installer). Nothing goes to GitHub.
#
# Needs: Visual Studio 2022 (C++), Qt 6.8.1 msvc2022_64, MSYS2 with gfortran and FFTW
# (see "Building" in README.md) and Inno Setup 6:
#   winget install --id JRSoftware.InnoSetup --exact
#
#   -Tests version,e2e   run only these tests (names without "test_")
#   -AllTests            run every test (what a release gets on GitHub)
#   -NoTests             run none
#   -E2eArgs --about     only one part of the end-to-end test
#   -Root <folder>       where build folders, logs and READY go (default: beside this source folder)
#   -OutDir <folder>     where the packages go (default: releases, beside Root)

param(
    [string]$Root = "",
    [string]$OutDir = "",
    [string]$QtDir = "",
    [string]$Msys2 = "C:\msys64",
    [string]$Iscc = "",
    [string[]]$Tests = @("version", "e2e"),
    [string[]]$E2eArgs = @(),
    [switch]$AllTests,
    [switch]$NoTests
)

$ErrorActionPreference = "Stop"
$Src = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
if ($Root -eq "") { $Root = Split-Path $Src -Parent }
if ($OutDir -eq "") { $OutDir = Join-Path (Split-Path $Root -Parent) "releases" }
$Version = (Select-String -Path (Join-Path $Src "wfview-tci-digi.pro") -Pattern '^VERSION = (.+)$').Matches[0].Groups[1].Value.Trim()
$Stamp = Get-Date -Format "yyyyMMdd-HHmmss"

function Say([string]$t) { Write-Host ""; Write-Host "=== $t ===" -ForegroundColor Cyan }
function Fail([string]$t) { Write-Host "ERROR: $t" -ForegroundColor Red; exit 1 }

function Run-Tool {
    param([string]$Exe, [string[]]$ToolArgs, [string]$What)
    $old = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    & $Exe @ToolArgs 2>&1 | ForEach-Object { Write-Host "  $_" }
    $code = $LASTEXITCODE
    $ErrorActionPreference = $old
    if ($code -ne 0) { Fail "$What failed (exit $code)" }
}

Say "wfview TCI Digi $Version - build $Stamp"
Set-Location $Root
$head = "unknown"
if (Get-Command git.exe -ErrorAction SilentlyContinue) { $head = (& git -C $Src rev-parse HEAD).Trim() }
Write-Host "  source: $Src ($head)"

# ---------------------------------------------------------------- toolchain
Say "Toolchain"
if ($QtDir -eq "") {
    $cands = @("E:\Software Projects\WFView TCI Digi\wfview-agc-build\Qt\6.8.1\msvc2022_64", "D:\wfbuild testing\wfview-agc-build\Qt\6.8.1\msvc2022_64", "C:\Qt\6.8.1\msvc2022_64", "D:\Qt\6.8.1\msvc2022_64", "C:\Qt6\6.8.1\msvc2022_64")
    foreach ($c in $cands) { if (Test-Path (Join-Path $c "bin\qmake.exe")) { $QtDir = $c; break } }
}
if ($QtDir -eq "" -or -not (Test-Path (Join-Path $QtDir "bin\qmake.exe"))) {
    Fail "Qt 6.8.1 msvc2022_64 not found. Run again with -QtDir 'C:\path\to\Qt\6.8.1\msvc2022_64'"
}
if (-not (Test-Path (Join-Path $QtDir "lib\Qt6WebSockets.lib"))) { Fail "Qt WebSockets module missing in $QtDir" }
if (-not (Test-Path (Join-Path $QtDir "lib\Qt6Network.lib"))) { Fail "Qt Network module missing in $QtDir" }
# lrelease compiles the translations into the program (Options > Language).
if (-not (Test-Path (Join-Path $QtDir "bin\lrelease.exe"))) { Fail "lrelease.exe missing in $QtDir\bin (Qt Linguist tools) - needed for the translations" }
Write-Host "  Qt: $QtDir"
$env:PATH = (Join-Path $QtDir "bin") + ";" + $env:PATH

if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) { Fail "vswhere.exe not found - is Visual Studio 2022 installed?" }
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    $vcvars = Join-Path $vs "VC\Auxiliary\Build\vcvars64.bat"
    if (-not (Test-Path $vcvars)) { Fail "vcvars64.bat not found under $vs" }
    Write-Host "  vcvars: $vcvars"
    $envDump = cmd /c "`"$vcvars`" >nul && set"
    foreach ($line in $envDump) {
        if ($line -match "^([^=]+)=(.*)$") { [Environment]::SetEnvironmentVariable($matches[1], $matches[2]) }
    }
} else {
    Write-Host "  cl.exe already on PATH (skipping vcvars)"
}
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) { Fail "cl.exe still not on PATH" }

# ---------------------------------------------------------------- FT8/FT4 library (WSJT-X Fortran)
Say "FT8/FT4 library (MSYS2 gfortran)"
$Bash = Join-Path $Msys2 "usr\bin\bash.exe"
if (-not (Test-Path $Bash)) {
    Fail "MSYS2 not found at $Msys2. Install it from https://www.msys2.org (or -Msys2 'D:\path\to\msys64')."
}
$env:MSYSTEM = "UCRT64"
$env:CHERE_INVOKING = "1"
$old = $ErrorActionPreference
$ErrorActionPreference = "Continue"
$pk = & $Bash -lc "pacman -Q mingw-w64-ucrt-x86_64-gcc-fortran mingw-w64-ucrt-x86_64-fftw" 2>&1
$code = $LASTEXITCODE
$ErrorActionPreference = $old
$pk | ForEach-Object { Write-Host "  $_" }
if ($code -ne 0) { Fail "gfortran / FFTW missing in MSYS2. In the MSYS2 UCRT64 shell run: pacman -S --needed mingw-w64-ucrt-x86_64-gcc-fortran mingw-w64-ucrt-x86_64-fftw" }
$FtxOut = Join-Path $Root "ftx-$Stamp"
$WsjtxDir = Join-Path $Src "engine\wsjtx"
# A small helper script (LF line endings) so no quotes have to survive PowerShell's argument passing.
$Helper = Join-Path $Root "ftx-build-$Stamp.sh"
$lines = @(
    '#!/usr/bin/env bash',
    'set -e',
    'src="$(cygpath -u "$1")"',
    'out="$(cygpath -u "$2")"',
    'cd "$src"',
    'bash ./build-ftx.sh "$out"',
    'echo "DLLs ftx.dll needs (Windows only expected):"',
    'objdump -p "$out/ftx.dll" | grep "DLL Name" || true'
)
[IO.File]::WriteAllText($Helper, (($lines -join "`n") + "`n"))
$old = $ErrorActionPreference
$ErrorActionPreference = "Continue"
& $Bash -l ($Helper -replace '\\', '/') ($WsjtxDir -replace '\\', '/') ($FtxOut -replace '\\', '/') 2>&1 | ForEach-Object { Write-Host "  $_" }
$code = $LASTEXITCODE
$ErrorActionPreference = $old
if ($code -ne 0) { Fail "build-ftx.sh failed (exit $code)" }
foreach ($n in @("ftx.dll", "ftx_tx.dll")) { if (-not (Test-Path (Join-Path $FtxOut $n))) { Fail "$FtxOut\$n was not built" } }
# ftx.dll, ftx_tx.dll and any MSYS2 DLLs copied beside them (only if MSYS2 had no static libraries).
$FtxDlls = @(Get-ChildItem -Path $FtxOut -Filter *.dll | ForEach-Object { $_.FullName })
Write-Host ("  built: " + (($FtxDlls | ForEach-Object { Split-Path $_ -Leaf }) -join ", "))

# ---------------------------------------------------------------- build app
Say "Build app"
$Build = Join-Path $Root "build-$Stamp"
New-Item -ItemType Directory -Path $Build | Out-Null
Set-Location $Build
Run-Tool "qmake.exe" @((Join-Path $Src "wfview-tci-digi.pro"), "CONFIG+=release") "qmake"
Run-Tool "nmake.exe" @("/nologo") "nmake (app)"
$Exe = Join-Path $Build "release\wfview-tci-digi.exe"
if (-not (Test-Path $Exe)) { Fail "wfview-tci-digi.exe was not built" }
Copy-Item $FtxDlls (Join-Path $Build "release")

# ---------------------------------------------------------------- tests
$TestLog = Join-Path $Root "tests-$Stamp.log"
function Want([string]$name) { return $AllTests -or ($Tests -contains $name) }
$AllTestNames = @("alerts", "ftxqso", "ftxclock", "workedb4", "ftengine", "txstall", "protocol", "cw", "psk", "pskmulti", "hell", "cwtx", "sstv", "sstvboxes", "hellcolours", "rstparse", "signoff", "squelch", "wefax", "navtex", "olivia", "wwv", "version", "txlevel", "autolevel", "freqdigits", "memories", "pskreporter", "gridtracker", "inputlevel", "stanagegg", "upload", "lookup", "rsid", "mt63", "wspr", "e2e")
if (-not $NoTests) {
    Say "Tests"
    if ($AllTests) { Write-Host "  running all tests" }
    else {
        Write-Host ("  running: " + ($Tests -join ", "))
        Write-Host ("  skipped (not changed in this build; -AllTests runs them): " + (($AllTestNames | Where-Object { $Tests -notcontains $_ }) -join ", "))
    }
    $TBuild = Join-Path $Root "build-tests-$Stamp"
    New-Item -ItemType Directory -Path $TBuild | Out-Null
    Set-Location $TBuild
    $inc = @("/I", (Join-Path $Src "src"), "/I", (Join-Path $Src "engine"), "/I", (Join-Path $Src "engine\ggmorse\include"))
    $flags = @("/nologo", "/std:c++17", "/O2", "/EHsc", "/utf-8", "/D_USE_MATH_DEFINES", "/DNOMINMAX")
    if (Want "protocol") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_protocol.cpp"), (Join-Path $Src "src\tciprotocol.cpp"), (Join-Path $Src "engine\rttycore.cpp"), (Join-Path $Src "engine\rttytxsource.cpp"), "/Fe:test_protocol.exe")) "cl test_protocol" }
    if (Want "cw") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_cw.cpp"), (Join-Path $Src "src\tciprotocol.cpp"), (Join-Path $Src "engine\ggmorse\src\ggmorse.cpp"), (Join-Path $Src "engine\ggmorse\src\resampler.cpp"), "/Fe:test_cw.exe")) "cl test_cw" }
    if (Want "psk") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_psk.cpp"), (Join-Path $Src "engine\pskcore.cpp"), "/Fe:test_psk.exe")) "cl test_psk" }
    if (Want "pskmulti") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_pskmulti.cpp"), (Join-Path $Src "engine\pskmultidecoder.cpp"), (Join-Path $Src "engine\pskcore.cpp"), (Join-Path $Src "engine\spectrum.cpp"), "/Fe:test_pskmulti.exe")) "cl test_pskmulti" }
    if (Want "hell") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_hell.cpp"), (Join-Path $Src "engine\hellcore.cpp"), "/Fe:test_hell.exe")) "cl test_hell" }
    if (Want "cwtx") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_cwtx.cpp"), (Join-Path $Src "engine\cwtxcore.cpp"), (Join-Path $Src "engine\modemtxsource.cpp"), (Join-Path $Src "engine\pskcore.cpp"), (Join-Path $Src "engine\hellcore.cpp"), (Join-Path $Src "engine\ggmorse\src\ggmorse.cpp"), (Join-Path $Src "engine\ggmorse\src\resampler.cpp"), "/Fe:test_cwtx.exe")) "cl test_cwtx" }
    if (Want "sstv") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_sstv.cpp"), (Join-Path $Src "engine\sstvcore.cpp"), "/Fe:test_sstv.exe")) "cl test_sstv" }
    if (Want "sstvboxes") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_sstvboxes.cpp"), "/Fe:test_sstvboxes.exe")) "cl test_sstvboxes" }
    if (Want "hellcolours") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_hellcolours.cpp"), "/Fe:test_hellcolours.exe")) "cl test_hellcolours" }
    if (Want "rstparse") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_rstparse.cpp"), "/Fe:test_rstparse.exe")) "cl test_rstparse" }
    if (Want "signoff") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_signoff.cpp"), "/Fe:test_signoff.exe")) "cl test_signoff" }
    if (Want "squelch") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_squelch.cpp"), (Join-Path $Src "engine\pskcore.cpp"), (Join-Path $Src "engine\rttycore.cpp"), (Join-Path $Src "engine\rttytxsource.cpp"), "/Fe:test_squelch.exe")) "cl test_squelch" }
    if (Want "wefax") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_wefax.cpp"), (Join-Path $Src "engine\wefaxcore.cpp"), "/Fe:test_wefax.exe")) "cl test_wefax" }
    if (Want "navtex") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_navtex.cpp"), (Join-Path $Src "engine\navtexcore.cpp"), "/Fe:test_navtex.exe")) "cl test_navtex" }
    if (Want "olivia") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_olivia.cpp"), (Join-Path $Src "engine\oliviacore.cpp"), "/Fe:test_olivia.exe")) "cl test_olivia" }
    if (Want "wwv") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_wwv.cpp"), (Join-Path $Src "engine\wwvcore.cpp"), "/Fe:test_wwv.exe")) "cl test_wwv" }
    if (Want "version") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_version.cpp"), "/Fe:test_version.exe")) "cl test_version" }
    if (Want "txlevel") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_txlevel.cpp"), "/Fe:test_txlevel.exe")) "cl test_txlevel" }
    if (Want "autolevel") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_autolevel.cpp"), "/Fe:test_autolevel.exe")) "cl test_autolevel" }
    if (Want "freqdigits") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_freqdigits.cpp"), "/Fe:test_freqdigits.exe")) "cl test_freqdigits" }
    if (Want "memories") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_memories.cpp"), "/Fe:test_memories.exe")) "cl test_memories" }
    if (Want "pskreporter") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_pskreporter.cpp"), "/Fe:test_pskreporter.exe")) "cl test_pskreporter" }
    if (Want "gridtracker") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_gridtracker.cpp"), "/Fe:test_gridtracker.exe")) "cl test_gridtracker" }
    if (Want "inputlevel") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_inputlevel.cpp"), "/Fe:test_inputlevel.exe")) "cl test_inputlevel" }
    if (Want "stanagegg") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_stanagegg.cpp"), (Join-Path $Src "engine\rttycore.cpp"), "/Fe:test_stanagegg.exe")) "cl test_stanagegg" }
    if (Want "upload") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_upload.cpp"), "/Fe:test_upload.exe")) "cl test_upload" }
    if (Want "rsid") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_rsid.cpp"), (Join-Path $Src "engine\rsidcore.cpp"), (Join-Path $Src "engine\spectrum.cpp"), (Join-Path $Src "engine\pskcore.cpp"), "/Fe:test_rsid.exe")) "cl test_rsid" }
    if (Want "mt63") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_mt63.cpp"), (Join-Path $Src "engine\mt63core.cpp"), (Join-Path $Src "engine\mt63\dsp.cxx"), (Join-Path $Src "engine\mt63\mt63base.cxx"), (Join-Path $Src "engine\oliviacore.cpp"), (Join-Path $Src "engine\pskcore.cpp"), "/Fe:test_mt63.exe")) "cl test_mt63" }
    if (Want "wspr") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_wspr.cpp"), (Join-Path $Src "engine\wsprcore.cpp"), (Join-Path $Src "engine\wsprd\fano.cpp"), (Join-Path $Src "engine\wsprd\nhash.cpp"), (Join-Path $Src "engine\wsprd\tab.cpp"), (Join-Path $Src "engine\wsprd\wsprd.cpp"), (Join-Path $Src "engine\wsprd\wsprd_utils.cpp"), (Join-Path $Src "engine\wsprd\wsprsim_utils.cpp"), "/Fe:test_wspr.exe")) "cl test_wspr" }
    if (Want "ftxqso") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_ftxqso.cpp"), "/Fe:test_ftxqso.exe")) "cl test_ftxqso" }
    if (Want "ftxclock") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_ftxclock.cpp"), "/Fe:test_ftxclock.exe")) "cl test_ftxclock" }
    if (Want "alerts") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_alerts.cpp"), "/Fe:test_alerts.exe")) "cl test_alerts" }
    if (Want "workedb4") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_workedb4.cpp"), "/Fe:test_workedb4.exe")) "cl test_workedb4" }
    if (Want "ftengine") {
        # Own folder: qmake writes a Makefile, as the end-to-end test does below.
        $FtT = Join-Path $TBuild "ft"
        New-Item -ItemType Directory -Path $FtT | Out-Null
        Push-Location $FtT
        Run-Tool "qmake.exe" @((Join-Path $Src "tests\test_ftengine.pro"), "CONFIG+=release") "qmake (test_ftengine)"
        Run-Tool "nmake.exe" @("/nologo") "nmake (test_ftengine)"
        Run-Tool "windeployqt.exe" @("--release", "--no-translations", "release\test_ftengine.exe") "windeployqt (test_ftengine)"
        Copy-Item $FtxDlls "release"
        Pop-Location
    }
    if (Want "txstall") {
        $StT = Join-Path $TBuild "stall"
        New-Item -ItemType Directory -Path $StT | Out-Null
        Push-Location $StT
        Run-Tool "qmake.exe" @((Join-Path $Src "tests\test_txstall.pro"), "CONFIG+=release") "qmake (test_txstall)"
        Run-Tool "nmake.exe" @("/nologo") "nmake (test_txstall)"
        Run-Tool "windeployqt.exe" @("--release", "--no-translations", "release\test_txstall.exe") "windeployqt (test_txstall)"
        Pop-Location
    }
    if (Want "lookup") { Run-Tool "cl.exe" ($flags + $inc + @((Join-Path $Src "tests\test_lookup.cpp"), "/Fe:test_lookup.exe")) "cl test_lookup" }
    # stand-in for TQSL, used by the end-to-end test (never your real TQSL or Credential Manager)
    if (Want "e2e") { Run-Tool "cl.exe" ($flags + @((Join-Path $Src "tests\fake_tqsl.cpp"), "/Fe:fake_tqsl.exe")) "cl fake_tqsl" }
    if (Want "e2e") { Run-Tool "qmake.exe" @((Join-Path $Src "tests\test_e2e.pro"), "CONFIG+=release") "qmake (tests)" }
    if (Want "e2e") { Run-Tool "nmake.exe" @("/nologo") "nmake (tests)" }
    if (Want "e2e") { Run-Tool "windeployqt.exe" @("--release", "--no-translations", "release\test_e2e.exe") "windeployqt (tests)" }
    if (Want "e2e") { Copy-Item $FtxDlls "release" }

    $old = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    $results = @()
    $run = $AllTestNames | Where-Object { Want $_ } | ForEach-Object { if ($_ -eq "e2e") { ".\release\test_e2e.exe" } elseif ($_ -eq "ftengine") { ".\ft\release\test_ftengine.exe" } elseif ($_ -eq "txstall") { ".\stall\release\test_txstall.exe" } else { ".\test_$_.exe" } }
    foreach ($t in $run) {
        Write-Host "  --- $t"
        if ($t -eq ".\test_workedb4.exe") {
            # reads resources\cty.dat and tests\data-wsjtx.ini from the source tree
            $out = & $t $Src 2>&1
        } elseif ($t -eq ".\test_memories.exe") {
            # also checks every row of the built-in memories list against the license-class rules
            $out = & $t (Join-Path $Src "resources\memories-builtin.csv") (Join-Path $Src "resources\memories-builtin-old.csv") 2>&1
        } elseif ($t -eq ".\release\test_e2e.exe" -and -not $AllTests -and $E2eArgs.Count -gt 0) {
            $out = & $t @E2eArgs 2>&1 # only the part asked for
        } else {
            $out = & $t 2>&1
        }
        $code = $LASTEXITCODE
        $out | ForEach-Object { Write-Host "    $_" }
        Add-Content -Path $TestLog -Value ("--- " + $t) -Encoding UTF8
        Add-Content -Path $TestLog -Value $out -Encoding UTF8
        $results += "$t exit $code"
    }
    $ErrorActionPreference = $old
    $results | ForEach-Object { Write-Host "  $_" }
    if ($results -match "exit [^0]") { Fail "a test failed - see $TestLog" }
    Write-Host "  all tests passed (log: $TestLog)" -ForegroundColor Green
}

# ---------------------------------------------------------------- package
Say "Package"
$Ready = Join-Path $Root "READY\wfview-tci-digi-$Version"
if (Test-Path $Ready) { $Ready = "$Ready-$Stamp" }
New-Item -ItemType Directory -Path $Ready -Force | Out-Null
Copy-Item $Exe $Ready
Copy-Item $FtxDlls $Ready
# Qt's own texts (Yes / No ...) for each translation go in READY\...\translations.
Run-Tool "windeployqt.exe" @("--release", "--translations", "cs,da,de,es,fi,fr,hu,it,ja,ko,nl,pl,pt_BR,ru,tr,uk,zh_CN", "--no-system-d3d-compiler", "--no-opengl-sw", (Join-Path $Ready "wfview-tci-digi.exe")) "windeployqt"
Copy-Item (Join-Path $Src "README.md"), (Join-Path $Src "LICENSE"), (Join-Path $Src "THIRD-PARTY-NOTICES.txt"), (Join-Path $Src "resources\sounds\LICENSE-Kokoro.txt") $Ready
Set-Content -Path (Join-Path $Ready "BUILD-INFO.txt") -Value @(
    "wfview TCI Digi $Version",
    "Commit: $head",
    "Built: $Stamp on $env:COMPUTERNAME",
    "Qt: $QtDir",
    "FT8/FT4 library: WSJT-X 3.0.2 Fortran, MSYS2 UCRT64 gfortran ($Msys2)"
) -Encoding ASCII
# Checks the program (version, WSJT-X notice, translations), then makes the zip and the installer.
& (Join-Path $PSScriptRoot "Package-Windows.ps1") -AppDir $Ready -Version $Version -OutDir $OutDir -Iscc $Iscc

Say "Done"
Write-Host "Run:      $Ready\wfview-tci-digi.exe"
Write-Host "Packages: $OutDir"
Write-Host "Nothing was pushed by this script."
exit 0
