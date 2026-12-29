; Windows installer for wfview TCI Digi (Inno Setup 6). Run by Package-Windows.ps1:
;   ISCC.exe /DAppVersion=1.0.5 /DSourceDir=<folder with the finished program> /DOutputDir=<folder> wfview-tci-digi.iss
; Not code signed, so Windows SmartScreen asks before it runs.

#ifndef AppVersion
  #error AppVersion is not set
#endif
#ifndef SourceDir
  #error SourceDir is not set
#endif
#ifndef OutputDir
  #error OutputDir is not set
#endif

[Setup]
; Never change AppId: it is how a new version finds the installed one.
AppId={{8C0E6B1D-5B0B-4E0E-9C3B-7F7B4D1A6E52}
AppName=wfview TCI Digi
AppVersion={#AppVersion}
AppVerName=wfview TCI Digi {#AppVersion}
AppPublisher=KC9oXP
AppPublisherURL=https://github.com/KC9oXP/wfview-tci-digi
AppSupportURL=https://github.com/KC9oXP/wfview-tci-digi/issues
AppUpdatesURL=https://github.com/KC9oXP/wfview-tci-digi/releases
VersionInfoVersion={#AppVersion}
DefaultDirName={autopf}\wfview TCI Digi
DefaultGroupName=wfview TCI Digi
DisableProgramGroupPage=yes
LicenseFile={#SourceDir}\LICENSE
UninstallDisplayIcon={app}\wfview-tci-digi.exe
; For the current user without an administrator prompt; the first page offers "all users".
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog commandline
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
SetupIconFile=..\..\icons\wfview-tci-digi.ico
WizardStyle=modern
Compression=lzma2
SolidCompression=yes
OutputDir={#OutputDir}
OutputBaseFilename=wfview-tci-digi-{#AppVersion}-win64-setup

[Tasks]
Name: desktopicon; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Excludes: "vc_redist.x64.exe"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#SourceDir}\vc_redist.x64.exe"; DestDir: "{tmp}"; Flags: deleteafterinstall

[Icons]
Name: "{group}\wfview TCI Digi"; Filename: "{app}\wfview-tci-digi.exe"
Name: "{autodesktop}\wfview TCI Digi"; Filename: "{app}\wfview-tci-digi.exe"; Tasks: desktopicon

[Run]
Filename: "{tmp}\vc_redist.x64.exe"; Parameters: "/install /quiet /norestart"; StatusMsg: "Installing the Microsoft Visual C++ runtime..."; Check: RuntimeNeeded; Flags: waituntilterminated
Filename: "{app}\wfview-tci-digi.exe"; Description: "{cm:LaunchProgram,wfview TCI Digi}"; Flags: nowait postinstall skipifsilent

[Code]
{ True when Microsoft's C++ runtime is missing or older than the one that comes with this program. }
function RuntimeNeeded: Boolean;
var
  Key: String;
  Installed, Major, Minor, Bld, MS, LS: Cardinal;
begin
  Result := True;
  Key := 'SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64';
  if RegQueryDWordValue(HKLM64, Key, 'Installed', Installed) and (Installed = 1)
    and RegQueryDWordValue(HKLM64, Key, 'Major', Major)
    and RegQueryDWordValue(HKLM64, Key, 'Minor', Minor)
    and RegQueryDWordValue(HKLM64, Key, 'Bld', Bld)
    and GetVersionNumbers(ExpandConstant('{tmp}\vc_redist.x64.exe'), MS, LS) then
  begin
    if ((Major shl 16) or Minor) <> MS then
      Result := ((Major shl 16) or Minor) < MS
    else
      Result := Bld < (LS shr 16);
  end;
end;
