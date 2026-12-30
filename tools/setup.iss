; Build with Inno Setup 6 (Unicode). No elevated privileges are required.
; Pass /DLite=1 to build the GitHub-uploadable Lite installer (excludes cuda/ and llm/).
#define Version "2.6.6"
#ifndef Lite
#define Lite 0
#endif
[Setup]
AppId=FelixSolomonLiu.YiBan.Native
#if Lite
AppName=译伴 {#Version} 轻量版
OutputBaseFilename=YiBan-{#Version}-Windows-x64-Lite-Setup
#else
AppName=译伴 {#Version}
OutputBaseFilename=YiBan-{#Version}-Windows-x64-Setup
#endif
AppVersion={#Version}
AppPublisher=FelixSolomonLiu
AppPublisherURL=https://github.com/FelixSolomonLiu/YiBan
AppSupportURL=https://github.com/FelixSolomonLiu/YiBan/issues
DefaultDirName={localappdata}\Programs\YiBan2
DefaultGroupName=译伴 2.6
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.19041
DisableProgramGroupPage=yes
DisableDirPage=no
DisableReadyPage=no
OutputDir=..\dist
SetupIconFile=..\assets\brand.ico
UninstallDisplayIcon={app}\译伴.exe
Uninstallable=not Portable
CreateUninstallRegKey=not Portable
Compression=lzma2/fast
SolidCompression=yes
WizardStyle=modern
CloseApplications=no
RestartApplications=no

[Tasks]
Name: desktopicon; Description: "在桌面创建译伴快捷方式"; Check: not Portable

[Files]
#if Lite
Source: "..\build\YiBan\*"; DestDir: "{app}"; Excludes: "llm\*,cuda\*"; Flags: ignoreversion recursesubdirs createallsubdirs
#else
Source: "..\build\YiBan\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
#endif

[Icons]
Name: "{group}\译伴 2.6"; Filename: "{app}\译伴.exe"; Check: not Portable
Name: "{group}\快速上手"; Filename: "{app}\快速上手.html"; Check: not Portable
Name: "{userdesktop}\译伴 2.6"; Filename: "{app}\译伴.exe"; Tasks: desktopicon; Check: not Portable

[Run]
Filename: "{app}\译伴.exe"; Description: "打开译伴"; Flags: postinstall nowait skipifsilent

[Messages]
SetupAppTitle=安装译伴
SetupWindowTitle=安装 %1
ButtonBack=< 上一步(&B)
ButtonNext=下一步(&N) >
ButtonCancel=取消
ButtonInstall=安装(&I)
ButtonFinish=完成(&F)
ButtonBrowse=浏览(&B)…
WizardSelectDir=选择安装位置
SelectDirDesc=将 [name] 安装到哪个文件夹？
SelectDirLabel3=安装程序会把 [name] 和离线模型保存到下方文件夹。
SelectDirBrowseLabel=单击“下一步”继续，或单击“浏览”选择其他位置。
DiskSpaceMBLabel=至少需要 [mb] MB 可用磁盘空间。
WizardSelectTasks=选择快捷方式
SelectTasksDesc=是否需要桌面快捷方式？
SelectTasksLabel2=选好后，单击“下一步”继续。
WizardReady=准备安装
ReadyLabel1=现在可以将 [name] 安装到本机。
ReadyLabel2a=单击“安装”开始，或返回上一步修改选项。
ReadyMemoDir=安装文件夹
ReadyMemoTasks=快捷方式
WizardInstalling=正在安装
InstallingLabel=正在复制 [name] 和离线翻译模型，请稍候。
FinishedHeadingLabel=[name] 已安装
FinishedLabel=播放英文视频时按 Ctrl + F8，翻译网页时按 Ctrl + F9。
FinishedLabelNoIcons=播放英文视频时按 Ctrl + F8，翻译网页时按 Ctrl + F9。

[Code]
function Portable: Boolean;
begin
  Result := ExpandConstant('{param:PORTABLE|0}') = '1';
end;
