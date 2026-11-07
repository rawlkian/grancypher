#ifndef PublishDirectory
  #error PublishDirectory must point to a staged runtime package
#endif
#ifndef InstallerBaseFilename
  #define InstallerBaseFilename "Grancypher-Setup-win-x64"
#endif
[Setup]
AppId={{E51AA2B3-2075-4AD1-BD9B-18E8EE8CA33C}
AppName=Grancypher
AppVersion=0.5.6
AppPublisher=Grancypher
DefaultDirName={localappdata}\Programs\Grancypher
DefaultGroupName=Grancypher
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
OutputDir=..\dist
OutputBaseFilename={#InstallerBaseFilename}
SetupIconFile=..\grancypher\host\assets\grancypher.ico
UninstallDisplayIcon={app}\Grancypher.exe
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
RestartApplications=no
DisableProgramGroupPage=yes
CreateUninstallRegKey=not IsSmokeTest
[Languages]
Name: "chinesesimp"; MessagesFile: "ChineseSimplified.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"
[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
[Files]
Source: "{#PublishDirectory}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs; Excludes: "portable.flag,使用说明.txt,SHA256SUMS.txt"
[InstallDelete]
; Installing over an accidentally copied portable package must not retain its marker.
Type: files; Name: "{app}\portable.flag"
[Icons]
Name: "{group}\Grancypher"; Filename: "{app}\Grancypher.exe"; Check: not IsSmokeTest
Name: "{autodesktop}\Grancypher"; Filename: "{app}\Grancypher.exe"; Tasks: desktopicon; Check: not IsSmokeTest
[Run]
Filename: "{app}\Grancypher.exe"; Description: "{cm:LaunchProgram,Grancypher}"; Flags: nowait postinstall skipifsilent; Check: not IsSmokeTest
[Code]
function IsSmokeTest: Boolean;
begin
  Result := ExpandConstant('{param:SMOKETEST|0}') = '1';
end;
