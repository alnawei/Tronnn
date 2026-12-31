; TronAddressGen Windows x64 Installer Script (Inno Setup 6)
; Builds TronAddressGen-Windows-x64-Setup.exe with Qt 6 runtime and official Microsoft vc_redist.x64.exe

#ifndef AppVersion
  #define AppVersion "2.1.0"
#endif
#ifndef DistDir
  #define DistDir "..\..\dist\portable"
#endif
#ifndef OutputDir
  #define OutputDir "..\..\dist"
#endif
#ifndef VcRedistPath
  #define VcRedistPath "..\..\dist\vc_redist.x64.exe"
#endif

[Setup]
AppId={{8D6B4F1C-2B6E-4D1A-9A7B-4C5E7A8D2F10}
AppName=TronAddressGen
AppVersion={#AppVersion}
AppVerName=TronAddressGen {#AppVersion} (Windows x64)
AppPublisher=TronAddressGen
DefaultDirName={autopf}\TronAddressGen
DefaultGroupName=TronAddressGen
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
OutputDir={#OutputDir}
OutputBaseFilename=TronAddressGen-Windows-x64-Setup
SetupIconFile=..\..\resources\TronAddressGen.ico
UninstallDisplayIcon={app}\TronAddressGen.exe
UninstallDisplayName=TronAddressGen {#AppVersion}
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "创建桌面快捷方式 (Create a desktop shortcut)"; GroupDescription: "附加任务:"

[Files]
; Deploy complete self-contained application directory (GUI + CLI + Qt6 DLLs/plugins + docs)
Source: "{#DistDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs; Excludes: "vc_redist.x64.exe"
; Bundle official Microsoft Visual C++ 2015-2022 x64 Redistributable (executed during install if needed)
Source: "{#VcRedistPath}"; DestDir: "{tmp}"; Flags: deleteafterinstall

[Icons]
Name: "{group}\TronAddressGen"; Filename: "{app}\TronAddressGen.exe"; WorkingDir: "{app}"
Name: "{group}\使用说明"; Filename: "{app}\使用说明.txt"
Name: "{group}\卸载 TronAddressGen"; Filename: "{uninstallexe}"
Name: "{autodesktop}\TronAddressGen"; Filename: "{app}\TronAddressGen.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
; Install official Microsoft VC++ x64 Redistributable silently if not already present (compliant deployment)
Filename: "{tmp}\vc_redist.x64.exe"; Parameters: "/install /quiet /norestart"; StatusMsg: "正在检查并安装 Microsoft Visual C++ x64 运行库..."; Check: NeedsVcRedist; Flags: waituntilterminated
Filename: "{app}\TronAddressGen.exe"; Description: "立即启动 TronAddressGen"; Flags: nowait postinstall skipifsilent

[Code]
function NeedsVcRedist: Boolean;
var
  Installed: Cardinal;
begin
  Result := True;
  if RegQueryDWordValue(HKEY_LOCAL_MACHINE, 'SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64', 'Installed', Installed) then
  begin
    if Installed = 1 then
      Result := False;
  end;
end;
