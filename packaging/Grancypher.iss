#define AppName "Grancypher"
#define AppVersion "0.1.1"
#define Publisher "Grancypher"
#ifndef PublishDirectory
  #define PublishDirectory "..\artifacts\release\Grancypher-portable"
#endif
#ifndef InstallerBaseFilename
  #define InstallerBaseFilename "Grancypher-Setup-win-x64"
#endif

[Setup]
AppId={{E51AA2B3-2075-4AD1-BD9B-18E8EE8CA33C}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher={#Publisher}
DefaultDirName={localappdata}\Programs\{#AppName}
DefaultGroupName={#AppName}
PrivilegesRequired=lowest
OutputDir=..\artifacts\release
OutputBaseFilename={#InstallerBaseFilename}
SetupIconFile=..\src\GranblueBrowser\Assets\GranblueLogo.ico
InfoBeforeFile=Prerequisites.txt
UninstallDisplayIcon={app}\Grancypher.exe
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
RestartApplications=no
DisableProgramGroupPage=yes

[Languages]
Name: "chinesesimp"; MessagesFile: "ChineseSimplified.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#PublishDirectory}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs; Excludes: "*.pdb"

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\Grancypher.exe"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\Grancypher.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\Grancypher.exe"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent
