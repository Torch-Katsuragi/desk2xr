#ifndef MyAppVersion
  #define MyAppVersion "0.4.6"
#endif

[Setup]
AppId={{8D4F62E1-3C7A-4E9B-9F21-7D2C5E8A1B04}
AppName=Desk2XR Host
AppVersion={#MyAppVersion}
AppVerName=Desk2XR Host {#MyAppVersion}
AppPublisher=Torch-Katsuragi
AppPublisherURL=https://github.com/Torch-Katsuragi/desk2xr
AppSupportURL=https://github.com/Torch-Katsuragi/desk2xr/issues
AppUpdatesURL=https://github.com/Torch-Katsuragi/desk2xr/releases
DefaultDirName={autopf}\Desk2XR Host
DefaultGroupName=Desk2XR Host
AllowNoIcons=yes
LicenseFile=..\..\LICENSE
OutputDir=..\..\dist
OutputBaseFilename=Desk2XR-Host-Setup-v{#MyAppVersion}
SetupIconFile=..\res\desk2xr.ico
UninstallDisplayIcon={app}\desk2xr-host.exe
UninstallDisplayName=Desk2XR Host
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
PrivilegesRequired=admin
ChangesAssociations=yes
ArchitecturesAllowed=x64compatible arm64
ArchitecturesInstallIn64BitMode=x64compatible arm64
CloseApplications=yes
RestartApplications=no
VersionInfoVersion={#MyAppVersion}.0
VersionInfoCompany=Torch-Katsuragi
VersionInfoDescription=Desk2XR Host Setup
VersionInfoProductName=Desk2XR Host
VersionInfoProductVersion={#MyAppVersion}

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "japanese"; MessagesFile: "compiler:Languages\Japanese.isl"
Name: "korean"; MessagesFile: "compiler:Languages\Korean.isl"
Name: "german"; MessagesFile: "compiler:Languages\German.isl"
Name: "french"; MessagesFile: "compiler:Languages\French.isl"
Name: "spanish"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "italian"; MessagesFile: "compiler:Languages\Italian.isl"
Name: "portuguese"; MessagesFile: "compiler:Languages\Portuguese.isl"
Name: "dutch"; MessagesFile: "compiler:Languages\Dutch.isl"
Name: "russian"; MessagesFile: "compiler:Languages\Russian.isl"
Name: "ukrainian"; MessagesFile: "compiler:Languages\Ukrainian.isl"
Name: "polish"; MessagesFile: "compiler:Languages\Polish.isl"
Name: "czech"; MessagesFile: "compiler:Languages\Czech.isl"
Name: "slovak"; MessagesFile: "compiler:Languages\Slovak.isl"
Name: "hungarian"; MessagesFile: "compiler:Languages\Hungarian.isl"
Name: "bulgarian"; MessagesFile: "compiler:Languages\Bulgarian.isl"
Name: "slovenian"; MessagesFile: "compiler:Languages\Slovenian.isl"
Name: "swedish"; MessagesFile: "compiler:Languages\Swedish.isl"
Name: "danish"; MessagesFile: "compiler:Languages\Danish.isl"
Name: "finnish"; MessagesFile: "compiler:Languages\Finnish.isl"
Name: "norwegian"; MessagesFile: "compiler:Languages\Norwegian.isl"
Name: "turkish"; MessagesFile: "compiler:Languages\Turkish.isl"
Name: "arabic"; MessagesFile: "compiler:Languages\Arabic.isl"
Name: "thai"; MessagesFile: "compiler:Languages\Thai.isl"

[CustomMessages]
english.TaskAutoStart=Start automatically when Windows starts (Recommended)
japanese.TaskAutoStart=Windows 起動時に自動起動する（推奨）
english.TaskFirewall=Allow Desk2XR ports (TCP 49152 / UDP 49153) in Windows Firewall
japanese.TaskFirewall=Windows ファイアウォールで Desk2XR 通信 (TCP 49152 / UDP 49153) を許可する
english.TaskInstallVdd=Also install Virtual Display Driver (MttVDD) for virtual screens & AR-Only mode
japanese.TaskInstallVdd=仮想モニタードライバ (MttVDD) もセットアップする（AR専用モード・仮想画面追加用）
english.TaskInstallVigem=Also install ViGEmBus driver (v1.22.0) for Bluetooth gamepad passthrough
japanese.TaskInstallVigem=Bluetoothゲームパッド転送用ドライバ (ViGEmBus v1.22.0) もインストールする

[Tasks]
Name: "autostart"; Description: "{cm:TaskAutoStart}"; GroupDescription: "{cm:AdditionalIcons}"
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "firewall"; Description: "{cm:TaskFirewall}"; GroupDescription: "Network:"; Check: IsAdminInstallMode
Name: "installvdd"; Description: "{cm:TaskInstallVdd}"; GroupDescription: "Virtual Display:"; Flags: unchecked
Name: "installvigem"; Description: "{cm:TaskInstallVigem}"; GroupDescription: "Gamepad Support:"; Flags: unchecked

[InstallDelete]
Type: filesandordirs; Name: "{userpf}\Desk2XR Host"

[Files]
#if FileExists("..\build\desk2xr-host-arm64.exe")
Source: "..\build\desk2xr-host-arm64.exe"; DestDir: "{app}"; DestName: "desk2xr-host.exe"; Flags: ignoreversion; Check: IsArm64
Source: "..\build\desk2xr-host.exe"; DestDir: "{app}"; DestName: "desk2xr-host.exe"; Flags: ignoreversion; Check: not IsArm64
#else
Source: "..\build\desk2xr-host.exe"; DestDir: "{app}"; Flags: ignoreversion
#endif
#if FileExists("..\build\desk2xr-vcam-arm64.dll")
Source: "..\build\desk2xr-vcam-arm64.dll"; DestDir: "{app}"; DestName: "desk2xr-vcam.dll"; Flags: ignoreversion; Check: IsArm64
Source: "..\build\desk2xr-vcam.dll"; DestDir: "{app}"; DestName: "desk2xr-vcam.dll"; Flags: ignoreversion; Check: not IsArm64
#else
Source: "..\build\desk2xr-vcam.dll"; DestDir: "{app}"; Flags: ignoreversion
#endif
Source: "..\build\adb\adb.exe"; DestDir: "{app}\adb"; Flags: ignoreversion; Check: ShouldInstallBundledAdb
Source: "..\build\adb\AdbWinApi.dll"; DestDir: "{app}\adb"; Flags: ignoreversion; Check: ShouldInstallBundledAdb
Source: "..\build\adb\AdbWinUsbApi.dll"; DestDir: "{app}\adb"; Flags: ignoreversion; Check: ShouldInstallBundledAdb
#if FileExists("..\build\adb\NOTICE.txt")
Source: "..\build\adb\NOTICE.txt"; DestDir: "{app}\adb"; Flags: ignoreversion; Check: ShouldInstallBundledAdb
#endif
#if FileExists("..\build\tsbridge\desk2xr-tsbridge-arm64.exe")
Source: "..\build\tsbridge\desk2xr-tsbridge-arm64.exe"; DestDir: "{app}\tsbridge"; DestName: "desk2xr-tsbridge.exe"; Flags: ignoreversion; Check: IsArm64 and ShouldInstallBundledTsBridge
Source: "..\build\tsbridge\desk2xr-tsbridge.exe"; DestDir: "{app}\tsbridge"; DestName: "desk2xr-tsbridge.exe"; Flags: ignoreversion; Check: (not IsArm64) and ShouldInstallBundledTsBridge
#elif FileExists("..\build\tsbridge\desk2xr-tsbridge.exe")
Source: "..\build\tsbridge\desk2xr-tsbridge.exe"; DestDir: "{app}\tsbridge"; Flags: ignoreversion; Check: ShouldInstallBundledTsBridge
#endif
#if FileExists("..\build\tsbridge\NOTICE.txt")
Source: "..\build\tsbridge\NOTICE.txt"; DestDir: "{app}\tsbridge"; Flags: ignoreversion; Check: ShouldInstallBundledTsBridge
#endif
#if FileExists("..\build\vrdriver\desk2xr\bin\win64\driver_desk2xr.dll")
Source: "..\build\vrdriver\desk2xr\bin\win64\driver_desk2xr.dll"; DestDir: "{app}\vrdriver\desk2xr\bin\win64"; Flags: ignoreversion; Check: not IsArm64
Source: "..\build\vrdriver\desk2xr\driver.vrdrivermanifest"; DestDir: "{app}\vrdriver\desk2xr"; Flags: ignoreversion; Check: not IsArm64
Source: "..\build\vrdriver\desk2xr\resources\settings\default.vrsettings"; DestDir: "{app}\vrdriver\desk2xr\resources\settings"; Flags: ignoreversion; Check: not IsArm64
Source: "..\build\vrdriver\desk2xr\resources\rendermodels\desk2xr_hand\desk2xr_hand.obj"; DestDir: "{app}\vrdriver\desk2xr\resources\rendermodels\desk2xr_hand"; Flags: ignoreversion; Check: not IsArm64
Source: "..\build\vrdriver\desk2xr\resources\rendermodels\desk2xr_hand\desk2xr_hand.json"; DestDir: "{app}\vrdriver\desk2xr\resources\rendermodels\desk2xr_hand"; Flags: ignoreversion; Check: not IsArm64
#endif
Source: "..\..\scripts\Update-VirtualDisplayDriver.ps1"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\..\scripts\Install-ViGEmBusDriver.ps1"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "..\..\README.md"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\Desk2XR Host"; Filename: "{app}\desk2xr-host.exe"; Parameters: "--show-ui"; IconFilename: "{app}\desk2xr-host.exe"; AppUserModelID: "TorchKatsuragi.Desk2XR.Host"
Name: "{autodesktop}\Desk2XR Host"; Filename: "{app}\desk2xr-host.exe"; Parameters: "--show-ui"; IconFilename: "{app}\desk2xr-host.exe"; AppUserModelID: "TorchKatsuragi.Desk2XR.Host"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "Desk2XRHost"; ValueData: """{app}\desk2xr-host.exe"" --minimized"; Flags: uninsdeletevalue; Tasks: autostart

[Run]
Filename: "netsh.exe"; Parameters: "advfirewall firewall delete rule name=""Desk2XR Host TCP"""; Flags: runhidden; Tasks: firewall; Check: IsAdminInstallMode
Filename: "netsh.exe"; Parameters: "advfirewall firewall delete rule name=""Desk2XR Host UDP"""; Flags: runhidden; Tasks: firewall; Check: IsAdminInstallMode
Filename: "netsh.exe"; Parameters: "advfirewall firewall delete rule name=""Desk2XR Host App"""; Flags: runhidden; Tasks: firewall; Check: IsAdminInstallMode
Filename: "netsh.exe"; Parameters: "advfirewall firewall delete rule name=""Desk2XR Host ADB"""; Flags: runhidden; Tasks: firewall; Check: IsAdminInstallMode
Filename: "netsh.exe"; Parameters: "advfirewall firewall delete rule name=""Desk2XR Host TSBridge"""; Flags: runhidden; Tasks: firewall; Check: IsAdminInstallMode
Filename: "netsh.exe"; Parameters: "advfirewall firewall add rule name=""Desk2XR Host TCP"" dir=in action=allow protocol=TCP localport=49152"; Flags: runhidden; Tasks: firewall; Check: IsAdminInstallMode
Filename: "netsh.exe"; Parameters: "advfirewall firewall add rule name=""Desk2XR Host UDP"" dir=in action=allow protocol=UDP localport=49153"; Flags: runhidden; Tasks: firewall; Check: IsAdminInstallMode
Filename: "netsh.exe"; Parameters: "advfirewall firewall add rule name=""Desk2XR Host App"" dir=in action=allow program=""{app}\desk2xr-host.exe"""; Flags: runhidden; Tasks: firewall; Check: IsAdminInstallMode
Filename: "netsh.exe"; Parameters: "advfirewall firewall add rule name=""Desk2XR Host ADB"" dir=in action=allow program=""{app}\adb\adb.exe"""; Flags: runhidden; Tasks: firewall; Check: IsAdminInstallMode
Filename: "netsh.exe"; Parameters: "advfirewall firewall add rule name=""Desk2XR Host TSBridge"" dir=in action=allow program=""{app}\tsbridge\desk2xr-tsbridge.exe"""; Flags: runhidden; Tasks: firewall; Check: IsAdminInstallMode
Filename: "powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -File ""{app}\Update-VirtualDisplayDriver.ps1"""; Tasks: installvdd; StatusMsg: "Setting up Virtual Display Driver (MttVDD)..."
Filename: "powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -File ""{app}\Install-ViGEmBusDriver.ps1"""; Tasks: installvigem; StatusMsg: "Setting up ViGEmBus Gamepad Driver..."
Filename: "{app}\desk2xr-host.exe"; Parameters: "--install-service"; Flags: runhidden waituntilterminated; Check: IsAdminInstallMode
Filename: "{app}\desk2xr-host.exe"; Parameters: "--show-ui"; Description: "{cm:LaunchProgram,Desk2XR Host}"; Flags: nowait postinstall skipifsilent runasoriginaluser
Filename: "{app}\desk2xr-host.exe"; Parameters: "--launch-user-host --minimized"; Flags: runhidden waituntilterminated; Check: WizardSilent and IsAdminInstallMode
Filename: "{app}\desk2xr-host.exe"; Parameters: "--minimized"; Flags: nowait runasoriginaluser; Check: WizardSilent and (not IsAdminInstallMode)

[UninstallRun]
Filename: "{app}\adb\adb.exe"; Parameters: "kill-server"; Flags: runhidden waituntilterminated; RunOnceId: "KillDesk2XRAdb"
Filename: "taskkill.exe"; Parameters: "/IM desk2xr-tsbridge.exe /F"; Flags: runhidden; RunOnceId: "KillDesk2XRTsBridge"
Filename: "{app}\desk2xr-host.exe"; Parameters: "--uninstall-service"; Flags: runhidden waituntilterminated; Check: IsAdminInstallMode; RunOnceId: "UninstallSysService"
Filename: "taskkill.exe"; Parameters: "/IM desk2xr-host.exe /F"; Flags: runhidden; RunOnceId: "KillDesk2XRHost"
Filename: "taskkill.exe"; Parameters: "/IM Desk2XRHost.exe /F"; Flags: runhidden; RunOnceId: "KillDesk2XRHostLegacy"
Filename: "{app}\desk2xr-host.exe"; Parameters: "--unregister-vr-driver"; Flags: runhidden waituntilterminated; RunOnceId: "UnregisterVrDriver"
Filename: "{app}\desk2xr-host.exe"; Parameters: "--restore-displays"; Flags: runhidden; RunOnceId: "RestoreDisplays"
Filename: "netsh.exe"; Parameters: "advfirewall firewall delete rule name=""Desk2XR Host TCP"""; Flags: runhidden; Check: IsAdminInstallMode; RunOnceId: "DelFwTcp"
Filename: "netsh.exe"; Parameters: "advfirewall firewall delete rule name=""Desk2XR Host UDP"""; Flags: runhidden; Check: IsAdminInstallMode; RunOnceId: "DelFwUdp"
Filename: "netsh.exe"; Parameters: "advfirewall firewall delete rule name=""Desk2XR Host App"""; Flags: runhidden; Check: IsAdminInstallMode; RunOnceId: "DelFwApp"
Filename: "netsh.exe"; Parameters: "advfirewall firewall delete rule name=""Desk2XR Host ADB"""; Flags: runhidden; Check: IsAdminInstallMode; RunOnceId: "DelFwAdb"

[Code]
var
  gUpdateBundledAdb: Boolean;
  gUpdateBundledTsBridge: Boolean;
  gInstallCompleted: Boolean;

function InitializeSetup(): Boolean;
begin
  gUpdateBundledAdb := True;
  gUpdateBundledTsBridge := True;
  gInstallCompleted := False;
  Result := True;
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssDone then
    gInstallCompleted := True;
end;

function IsSelfUpdateTopologyPreserveActive(): Boolean;
begin
  Result := (ExpandConstant('{param:DESK2XR_SELF_UPDATE|0}') = '1');
end;

function ShouldInstallBundledAdb(): Boolean;
begin
  Result := gUpdateBundledAdb;
end;

function ShouldInstallBundledTsBridge(): Boolean;
begin
  Result := gUpdateBundledTsBridge;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  ResultCode: Integer;
  InstAdbPath: String;
  InstTsPath: String;
begin
  gUpdateBundledAdb := True;
  gUpdateBundledTsBridge := True;
  InstAdbPath := ExpandConstant('{app}\adb\adb.exe');
  if FileExists(InstAdbPath) and
     FileExists(ExpandConstant('{app}\adb\AdbWinApi.dll')) and
     FileExists(ExpandConstant('{app}\adb\AdbWinUsbApi.dll')) then
  begin
    try
      ExtractTemporaryFile('adb.exe');
      if SameText(GetSHA256OfFile(InstAdbPath), GetSHA256OfFile(ExpandConstant('{tmp}\adb.exe'))) then
        gUpdateBundledAdb := False;
    except
      gUpdateBundledAdb := True;
    end;
  end;

  InstTsPath := ExpandConstant('{app}\tsbridge\desk2xr-tsbridge.exe');
  if FileExists(InstTsPath) then
  begin
    try
      ExtractTemporaryFile('desk2xr-tsbridge.exe');
      if SameText(GetSHA256OfFile(InstTsPath), GetSHA256OfFile(ExpandConstant('{tmp}\desk2xr-tsbridge.exe'))) then
        gUpdateBundledTsBridge := False;
    except
      gUpdateBundledTsBridge := True;
    end;
  end;

  if gUpdateBundledAdb and FileExists(InstAdbPath) then
    Exec(InstAdbPath, 'kill-server', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  Exec('taskkill.exe', '/IM desk2xr-tsbridge.exe /F', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  if FileExists(ExpandConstant('{app}\desk2xr-host.exe')) then
    Exec(ExpandConstant('{app}\desk2xr-host.exe'), '--stop-service', '', SW_HIDE, ewWaitUntilTerminated, ResultCode)
  else
    Exec('sc.exe', 'stop Desk2XRHostService', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  Exec('taskkill.exe', '/IM desk2xr-host.exe /F', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  Exec('taskkill.exe', '/IM Desk2XRHost.exe /F', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  Exec('net.exe', 'stop FrameServer /y', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  if (not IsSelfUpdateTopologyPreserveActive()) and FileExists(ExpandConstant('{app}\desk2xr-host.exe')) then
  begin
    if not ExecAsOriginalUser(ExpandConstant('{app}\desk2xr-host.exe'), '--restore-displays', '', SW_HIDE, ewWaitUntilTerminated, ResultCode) then
      Exec(ExpandConstant('{app}\desk2xr-host.exe'), '--restore-displays', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  end;
  Result := '';
end;

procedure DeinitializeSetup();
var
  ResultCode: Integer;
  InstExe: String;
begin
  if not gInstallCompleted then
  begin
    InstExe := ExpandConstant('{app}\desk2xr-host.exe');
    if FileExists(InstExe) then
    begin
      RegDeleteValue(HKEY_CURRENT_USER, 'Software\Desk2XR', 'SelfUpdatePreserveUntilUnix');
      DeleteFile(ExpandConstant('{localappdata}\Desk2XRHost\self_update_preserve_topology.flag'));
      if not ExecAsOriginalUser(InstExe, '--restore-displays', '', SW_HIDE, ewWaitUntilTerminated, ResultCode) then
        Exec(InstExe, '--restore-displays', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
    end;
  end;
end;