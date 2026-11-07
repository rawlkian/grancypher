#ifndef PublishDirectory
  #error PublishDirectory must point to a staged runtime package
#endif
#ifndef InstallerBaseFilename
  #define InstallerBaseFilename "Grancypher-Setup-win-x64"
#endif
#ifndef AppReleaseVersion
  #define AppReleaseVersion "1.0.0"
#endif
[Setup]
AppId={{E51AA2B3-2075-4AD1-BD9B-18E8EE8CA33C}
AppName=Grancypher
AppVersion={#AppReleaseVersion}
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
WizardImageFile=assets\wizard-voyage.bmp
WizardSmallImageFile=assets\wizard-icon.bmp
WizardImageStretch=yes
WizardImageBackColor=$422910
WizardSmallImageBackColor=$F7F3EF
WizardSizePercent=110
DisableWelcomePage=no
DisableDirPage=no
WizardBackColor=$F7F3EF
CloseApplications=yes
RestartApplications=no
DisableProgramGroupPage=yes
CreateUninstallRegKey=not IsSmokeTest
[Languages]
Name: "chinesesimp"; MessagesFile: "ChineseSimplified.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"
[Messages]
chinesesimp.WelcomeLabel1=欢迎登舰，启航天际
chinesesimp.WelcomeLabel2=欢迎使用 Grancypher。%n%n安装向导将为您准备专属的《碧蓝幻想》桌面浏览器。%n%n点击“下一步”，选择安装位置并准备启航。
chinesesimp.FinishedHeadingLabel=Grancypher 已准备就绪
chinesesimp.FinishedLabel=安装完成。愿每一次启航，都通往新的天空。%n%n点击“完成”退出安装向导。
english.WelcomeLabel1=Welcome aboard Grancypher
english.WelcomeLabel2=Your journey through the skies begins here.%n%nSetup will install Grancypher, your desktop browser for Granblue Fantasy.%n%nClick Next to choose where your voyage begins.
english.FinishedHeadingLabel=Ready to set sail
english.FinishedLabel=Grancypher is ready. A new sky awaits.%n%nClick Finish to close Setup.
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
procedure InitializeWizard;
begin
  WizardForm.Font.Name := 'Segoe UI';
  WizardForm.WelcomeLabel1.Font.Color := $704223;
  WizardForm.FinishedHeadingLabel.Font.Color := $704223;
  WizardForm.PageNameLabel.Font.Color := $704223;
end;

function IsSmokeTest: Boolean;
begin
  Result := ExpandConstant('{param:SMOKETEST|0}') = '1';
end;
