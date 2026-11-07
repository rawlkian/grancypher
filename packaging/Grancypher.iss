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
Name: "chinesetrad"; MessagesFile: "ChineseTraditional.isl"
Name: "japanese"; MessagesFile: "compiler:Languages\Japanese.isl"
[Messages]
chinesesimp.WelcomeLabel1=欢迎使用 Grancypher 安装向导
chinesesimp.WelcomeLabel2=此向导将引导您在计算机上安装 Grancypher。%n%n建议在继续安装前关闭正在运行的 Grancypher。
chinesesimp.FinishedHeadingLabel=Grancypher 安装完成
chinesesimp.FinishedLabel=Grancypher 已成功安装到您的计算机。%n%n点击“完成”退出安装向导。
english.WelcomeLabel1=Welcome to the Grancypher Setup Wizard
english.WelcomeLabel2=This wizard will guide you through the installation of Grancypher on your computer.%n%nPlease close any running instances of Grancypher before continuing.
english.FinishedHeadingLabel=Grancypher installation complete
english.FinishedLabel=Grancypher has been successfully installed on your computer.%n%nClick Finish to exit Setup.
chinesetrad.WelcomeLabel1=歡迎使用 Grancypher 安裝精靈
chinesetrad.WelcomeLabel2=此精靈將引導您在電腦上安裝 Grancypher。%n%n建議在繼續安裝前關閉正在執行的 Grancypher。
chinesetrad.FinishedHeadingLabel=Grancypher 安裝完成
chinesetrad.FinishedLabel=Grancypher 已成功安裝到您的電腦。%n%n按一下「完成」結束安裝精靈。
japanese.WelcomeLabel1=Grancypher セットアップへようこそ
japanese.WelcomeLabel2=このウィザードでは、コンピューターに Grancypher をインストールします。%n%n続行する前に、実行中の Grancypher を終了してください。
japanese.FinishedHeadingLabel=Grancypher のインストールが完了しました
japanese.FinishedLabel=Grancypher は正常にインストールされました。%n%n「完了」をクリックしてセットアップを終了してください。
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
