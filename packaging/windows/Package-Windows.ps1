# Package-Windows.ps1
# Makes the Windows packages from a folder that holds the finished program (exe, DLLs, licenses):
#   wfview-tci-digi-<version>-win64.zip         portable: unzip and run
#   wfview-tci-digi-<version>-win64-setup.exe   installer (Inno Setup 6)
#
# Used by GitHub's build and by Build-Windows.ps1. The names matter: the program's update check
# looks for them on the release page.
#
#   -TestInstall   also installs silently, starts the installed program and uninstalls it.
#                  Only for GitHub's machines: it would replace a copy installed on your own PC.

param(
    [Parameter(Mandatory = $true)][string]$AppDir,
    [Parameter(Mandatory = $true)][string]$Version,
    [Parameter(Mandatory = $true)][string]$OutDir,
    [string]$Iscc = "",
    [switch]$TestInstall
)

$ErrorActionPreference = "Stop"

# Runs the program with one switch and returns what it prints.
function Get-ProgramOutput([string]$Exe, [string]$Switch) {
    $out = Join-Path ([IO.Path]::GetTempPath()) ("wfview-tci-digi-" + [Guid]::NewGuid().ToString("N") + ".txt")
    $p = Start-Process -FilePath $Exe -ArgumentList $Switch -Wait -PassThru -NoNewWindow -RedirectStandardOutput $out
    $text = [IO.File]::ReadAllText($out)
    Remove-Item $out
    if ($p.ExitCode -ne 0) { throw "$Exe $Switch ended with exit code $($p.ExitCode)" }
    return $text
}

function Test-Program([string]$Exe) {
    $v = Get-ProgramOutput $Exe "--version"
    if ($v -notmatch ("(^|\s)" + [regex]::Escape($Version) + "(\s|$)")) { throw "$Exe says '$($v.Trim())', expected version $Version" }
    # The copyright notice WSJT-X requires must be in the program.
    if (-not (Get-ProgramOutput $Exe "--licenses").Contains("look-and-feel of WSJT-X")) { throw "The WSJT-X notice is missing from $Exe" }
    # The translations are built into the program.
    $langs = Get-ProgramOutput $Exe "--list-languages"
    foreach ($ts in Get-ChildItem (Join-Path $PSScriptRoot "..\..\translations\wfview_tci_digi_*.ts")) {
        $code = $ts.BaseName -replace '^wfview_tci_digi_', ''
        if ($langs -notmatch ("(?m)^" + [regex]::Escape($code) + " ")) { throw "Translation $code is missing from $Exe" }
    }
    Write-Host "  OK: $Exe"
}

$AppDir = (Resolve-Path $AppDir).Path
foreach ($f in @("wfview-tci-digi.exe", "ftx.dll", "ftx_tx.dll", "vc_redist.x64.exe", "platforms\qwindows.dll", "README.md", "LICENSE", "THIRD-PARTY-NOTICES.txt", "LICENSE-Kokoro.txt")) {
    if (-not (Test-Path (Join-Path $AppDir $f))) { throw "$f is missing in $AppDir" }
}
Test-Program (Join-Path $AppDir "wfview-tci-digi.exe")

if (-not (Test-Path $OutDir)) { New-Item -ItemType Directory -Path $OutDir | Out-Null }
$OutDir = (Resolve-Path $OutDir).Path
$Zip = Join-Path $OutDir "wfview-tci-digi-$Version-win64.zip"
$Setup = Join-Path $OutDir "wfview-tci-digi-$Version-win64-setup.exe"

# ---------------------------------------------------------------- portable zip
Compress-Archive -Path (Join-Path $AppDir "*") -DestinationPath $Zip -Force
Write-Host "  $Zip"

# ---------------------------------------------------------------- installer
if ($Iscc -eq "") {
    $cmd = Get-Command ISCC.exe -ErrorAction SilentlyContinue
    if ($cmd) { $Iscc = $cmd.Source }
    foreach ($d in @("${env:ProgramFiles(x86)}\Inno Setup 6", "$env:ProgramFiles\Inno Setup 6", "$env:LOCALAPPDATA\Programs\Inno Setup 6")) {
        if ($Iscc -eq "" -and (Test-Path (Join-Path $d "ISCC.exe"))) { $Iscc = Join-Path $d "ISCC.exe" }
    }
}
if ($Iscc -eq "" -or -not (Test-Path $Iscc)) {
    throw "Inno Setup 6 (free) is needed for the installer. Install it once with: winget install --id JRSoftware.InnoSetup --exact    then run this again. The zip is ready: $Zip"
}
& $Iscc /Qp "/DAppVersion=$Version" "/DSourceDir=$AppDir" "/DOutputDir=$OutDir" (Join-Path $PSScriptRoot "wfview-tci-digi.iss") | Out-Host
if ($LASTEXITCODE -ne 0) { throw "Inno Setup failed (exit $LASTEXITCODE)" }
if (-not (Test-Path $Setup)) { throw "$Setup was not made" }
Write-Host "  $Setup"

# ---------------------------------------------------------------- try both packages
if ($TestInstall) {
    $T = Join-Path ([IO.Path]::GetTempPath()) ("wfview-tci-digi-test-" + [Guid]::NewGuid().ToString("N"))
    Expand-Archive -Path $Zip -DestinationPath (Join-Path $T "zip")
    Test-Program (Join-Path $T "zip\wfview-tci-digi.exe")

    $inst = Join-Path $T "installed"
    $p = Start-Process -FilePath $Setup -ArgumentList "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/CURRENTUSER", "/DIR=`"$inst`"", "/LOG=`"$T\setup.log`"" -Wait -PassThru
    if ($p.ExitCode -ne 0) { Get-Content "$T\setup.log" -Tail 40 | Out-Host; throw "The installer ended with exit code $($p.ExitCode)" }
    Test-Program (Join-Path $inst "wfview-tci-digi.exe")
    if (-not (Test-Path (Join-Path $inst "unins000.exe"))) { throw "No uninstaller in $inst" }

    # The window must open and stay open.
    $run = Start-Process -FilePath (Join-Path $inst "wfview-tci-digi.exe") -PassThru
    Start-Sleep -Seconds 8
    if ($run.HasExited) { throw "The installed program ended by itself (exit $($run.ExitCode))" }
    Stop-Process -Id $run.Id -Force
    $run.WaitForExit()

    Start-Process -FilePath (Join-Path $inst "unins000.exe") -ArgumentList "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART" -Wait
    for ($i = 0; $i -lt 30 -and (Test-Path (Join-Path $inst "wfview-tci-digi.exe")); $i++) { Start-Sleep -Seconds 1 }
    if (Test-Path (Join-Path $inst "wfview-tci-digi.exe")) { throw "The uninstaller left the program behind" }
    Write-Host "  zip, install, start and uninstall: OK"
}
