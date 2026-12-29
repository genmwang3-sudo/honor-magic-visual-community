#ifndef Payload
  #error Payload is required
#endif
#ifndef InstallFilesHash
  #error InstallFilesHash is required
#endif
#ifndef ReleaseVersion
  #error ReleaseVersion is required
#endif
#ifndef ProductDisplayVersion
  #define ProductDisplayVersion ReleaseVersion
#endif
#ifndef InstallerSuffix
  #define InstallerSuffix ""
#endif
[Setup]
AppId={{80B5D4B1-E952-4B68-B38A-368DC145B09F}
AppName=Magic 视界社区版
AppVersion={#ReleaseVersion}
AppVerName=Magic 视界社区版 {#ProductDisplayVersion}{#InstallerSuffix}
AppPublisher=Magic 视界社区版
AppPublisherURL=https://github.com/littletaro97-arch/honor-magic-visual-community
DefaultDirName={autopf}\MagicCommunityDesktop
DisableDirPage=auto
UsePreviousAppDir=yes
PrivilegesRequired=admin
SetupArchitecture=x64
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.19041
DefaultGroupName=Magic 视界社区版
DisableProgramGroupPage=yes
UninstallDisplayIcon={app}\MagicNativeEntry.exe
SetupIconFile={#Payload}\Assets\MagicCommunity.ico
OutputDir={#Output}
OutputBaseFilename=MagicCommunity-Setup-{#ProductDisplayVersion}-x64-unsigned{#InstallerSuffix}
; Generic new candidates opt in; no define preserves the historical fast profile.
#ifdef MagicReleaseUltra32
Compression=lzma2/ultra
#else
Compression=lzma2/fast
#endif
SolidCompression=yes
CloseApplications=no
RestartApplications=no
WizardStyle=modern
SetupLogging=yes
VersionInfoVersion={#ReleaseVersion}
Uninstallable=yes
SetupMutex=Global\MagicCommunity.Setup
[Languages]
Name: "chinesesimplified"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"
[Tasks]
Name: "desktopicon"; Description: "创建桌面快捷方式"; GroupDescription: "快捷方式："
[Files]
Source: "Win32Install.ps1"; Flags: dontcopy
Source: "Win32Install.Core.ps1"; Flags: dontcopy
Source: "Win32Install.Native.cs"; Flags: dontcopy
Source: "Win32Install.EarlyStartup.ps1"; Flags: dontcopy
Source: "EarlyStartup.Policy.cs"; Flags: dontcopy
Source: "EarlyStartup.Windows.cs"; Flags: dontcopy
Source: "{#Output}\install-files.sha256"; Flags: dontcopy
; Versioned TAPs are immutable: never overwrite a mapped same-name image.
; Check validates any existing same-name TAP against this embedded manifest.
Source: "{#Payload}\installed-desktop.json"; DestName: "payload-integrity.json"; Flags: dontcopy
Source: "{#Payload}\*"; DestDir: "{app}"; Excludes: "MagicWindowsStartStyleTap-*.dll"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Payload}\MagicWindowsStartStyleTap-*.dll"; DestDir: "{app}"; Flags: ignoreversion onlyifdoesntexist skipifsourcedoesntexist
Source: "Win32Install.ps1"; DestDir: "{app}\Setup"; Flags: ignoreversion
Source: "Win32Install.Core.ps1"; DestDir: "{app}\Setup"; Flags: ignoreversion
Source: "Win32Install.Native.cs"; DestDir: "{app}\Setup"; Flags: ignoreversion
Source: "Win32Install.EarlyStartup.ps1"; DestDir: "{app}\Setup"; Flags: ignoreversion
Source: "EarlyStartup.ps1"; DestDir: "{app}\Setup"; Flags: ignoreversion
Source: "EarlyStartup.Policy.cs"; DestDir: "{app}\Setup"; Flags: ignoreversion
Source: "EarlyStartup.Windows.cs"; DestDir: "{app}\Setup"; Flags: ignoreversion
Source: "Win32Install.Cleanup.ps1"; DestDir: "{app}\Setup"; Flags: ignoreversion
Source: "Win32ProfileCleanup.cs"; DestDir: "{app}\Setup"; Flags: ignoreversion
#ifdef MagicExplorerVersion
; Immutable version directories allow an active surrogate to keep its previous image.
; Never claim or replace a pre-existing file. These six files have a separate pinned inventory.
Source: "{#Output}\Explorer\MagicInterconnect.msix"; DestDir: "{app}\MagicExplorer\{#MagicExplorerVersion}"; Flags: onlyifdoesntexist ignoreversion
Source: "{#Output}\Explorer\MagicInterconnectIdentity.exe"; DestDir: "{app}\MagicExplorer\{#MagicExplorerVersion}"; Flags: onlyifdoesntexist ignoreversion uninsrestartdelete
Source: "{#Output}\Explorer\MagicInterconnectCommand.dll"; DestDir: "{app}\MagicExplorer\{#MagicExplorerVersion}"; Flags: onlyifdoesntexist ignoreversion uninsrestartdelete
Source: "{#Output}\Explorer\MagicInterconnect.png"; DestDir: "{app}\MagicExplorer\{#MagicExplorerVersion}"; Flags: onlyifdoesntexist ignoreversion
Source: "{#Output}\Explorer\extension.json"; DestDir: "{app}\MagicExplorer\{#MagicExplorerVersion}"; Flags: onlyifdoesntexist ignoreversion
Source: "{#Output}\Explorer\Win32Install.Explorer.ps1"; DestDir: "{app}\MagicExplorer\{#MagicExplorerVersion}"; Flags: onlyifdoesntexist ignoreversion
#endif
[UninstallDelete]
; The only non-payload file created by early startup; no wildcard directory removal.
Type: files; Name: "{app}\Setup\early-startup.lock"
[Icons]
Name: "{commonprograms}\Magic 视界社区版\{code:MainShortcut}"; Filename: "{app}\MagicNativeEntry.exe"; WorkingDir: "{app}"; IconFilename: "{app}\MagicNativeEntry.exe"; Check: NeedMainShortcut
Name: "{commonprograms}\Magic 视界社区版\{code:ConfigShortcut}"; Filename: "{app}\MagicNativeEntry.exe"; Parameters: "--configure"; WorkingDir: "{app}"; IconFilename: "{app}\MagicNativeEntry.exe"; Check: NeedConfigShortcut
Name: "{commondesktop}\{code:DesktopShortcut}"; Filename: "{app}\MagicNativeEntry.exe"; WorkingDir: "{app}"; IconFilename: "{app}\MagicNativeEntry.exe"; Tasks: desktopicon; Check: NeedDesktopShortcut
[Registry]
Root: HKLM; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "MagicCommunityDesktop"; ValueData: """{app}\MagicNativeEntry.exe"" --logon"; Flags: uninsdeletevalue
[Run]
Filename: "{sys}\WindowsPowerShell\v1.0\powershell.exe"; WorkingDir: "{app}"; Parameters: "-NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -Command ""$exe=Join-Path (Get-Location).ProviderPath 'MagicMemoryService.exe'; if (Test-Path -LiteralPath $exe) {{ if (Get-Service -Name 'MagicCommunityMemoryService' -ErrorAction SilentlyContinue) {{ sc.exe stop MagicCommunityMemoryService 2>$null | Out-Null; Start-Sleep -Milliseconds 500; sc.exe config MagicCommunityMemoryService binPath= ('""'+$exe+'""') start= auto | Out-Null } else {{ New-Service -Name 'MagicCommunityMemoryService' -BinaryPathName ('""'+$exe+'""') -DisplayName 'Magic Community Memory Service' -StartupType Automatic | Out-Null }; Start-Service -Name 'MagicCommunityMemoryService' -ErrorAction SilentlyContinue }"""; Flags: runhidden waituntilterminated; Check: CanLaunchDesktop
Filename: "{app}\MagicNativeEntry.exe"; Description: "进入 Magic 视界社区版（首次运行选择数据目录）"; Flags: postinstall skipifsilent nowait runasoriginaluser; Check: CanLaunchDesktop
[UninstallRun]
Filename: "{sys}\sc.exe"; Parameters: "stop MagicCommunityMemoryService"; Flags: runhidden waituntilterminated; RunOnceId: "MagicCommunity.MemoryService.Stop"
Filename: "{sys}\sc.exe"; Parameters: "delete MagicCommunityMemoryService"; Flags: runhidden waituntilterminated; RunOnceId: "MagicCommunity.MemoryService.Delete"
#ifdef MagicExplorerVersion
; Inno retains this pinned removal entry on subsequent upgrades without the add-on.
; The only substitutions below are validated version digits and uppercase hash literals.
; The full host path is supplied via WorkingDir, never interpolated into PowerShell code.
Filename: "{sys}\WindowsPowerShell\v1.0\powershell.exe"; WorkingDir: "{app}"; Parameters: "-NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -Command ""$ErrorActionPreference='Stop'; $r=(Get-Location).ProviderPath; $s=Join-Path $r 'MagicExplorer\{#MagicExplorerVersion}\Win32Install.Explorer.ps1'; if ((Get-FileHash -LiteralPath $s).Hash -cne '{#MagicExplorerPolicy}') {{exit 13}; & $s -ExplorerAction Remove -ExplorerRoot $r -ExplorerInventoryHash '{#MagicExplorerInventory}'"""; Flags: runhidden waituntilterminated skipifdoesntexist; RunOnceId: "MagicCommunity.InterconnectExplorer.CurrentUser"
#endif
[Code]
var Maintenance: NativeUInt; ShortcutMask: Integer;
    MainLink, ConfigLink, DesktopLink, ValidatedDirectory: String;
    InstallGateExtracted, InstallationVerified: Boolean;
    RetiredStartPaths: TArrayOfString;
function NativeCreateMutex(Attributes: NativeUInt; InitialOwner: Boolean; Name: String): NativeUInt;
  external 'CreateMutexW@kernel32.dll stdcall';
function NativeCloseHandle(Handle: NativeUInt): Boolean;
  external 'CloseHandle@kernel32.dll stdcall';
procedure ReleaseMaintenance;
begin
  if Maintenance <> 0 then begin NativeCloseHandle(Maintenance); Maintenance := 0; end;
end;
function CanLaunchDesktop: Boolean;
begin Result := InstallationVerified; end;
function InitializeSetup: Boolean;
begin
  Maintenance := NativeCreateMutex(0, False, 'Global\MagicCommunity.Desktop.Maintenance');
  Result := Maintenance <> 0;
end;
procedure InitializeWizard;
begin
  { Keep the checklist glyph inside the drawing area at high DPI. }
  WizardForm.TasksList.Offset := ScaleX(6);
end;
procedure DeinitializeSetup;
begin ReleaseMaintenance; end;
function UniqueShortcut(Base: String): String;
var Index: Integer;
begin
  Result := Base; Index := 2;
  while FileExists(Result + '.lnk') or DirExists(Result + '.lnk') do begin
    Result := Base + '（' + IntToStr(Index) + '）'; Index := Index + 1;
    if Index > 100 then RaiseException('快捷方式名称冲突过多，未覆盖已有文件。');
  end;
end;
function MainShortcut(Param: String): String; begin Result := ExtractFileName(MainLink); end;
function ConfigShortcut(Param: String): String; begin Result := ExtractFileName(ConfigLink); end;
function DesktopShortcut(Param: String): String; begin Result := ExtractFileName(DesktopLink); end;
function NeedMainShortcut: Boolean; begin Result := (ShortcutMask and 2) = 0; end;
function NeedConfigShortcut: Boolean; begin Result := (ShortcutMask and 4) = 0; end;
function NeedDesktopShortcut: Boolean; begin Result := (ShortcutMask and 1) = 0; end;
function RunGate(Path, Mode: String; Original: Boolean; var Code: Integer): Boolean;
var Params, ProgramPath: String;
begin
  Params := '-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File "' + Path + '" -Mode ' + Mode + ' -Version {#ReleaseVersion} -ExpectedInstallRoot "' + ExpandConstant('{app}') + '"';
  if (Mode = 'Check') or (Mode = 'PrepareDestination') then
    Params := Params + ' -PayloadManifest "' + ExpandConstant('{tmp}\payload-integrity.json') + '"';
  if Mode = 'Secure' then begin
    Params := Params + ' -PayloadManifest "' + ExpandConstant('{tmp}\install-files.sha256') + '" -InventoryHash {#InstallFilesHash}';
    if WizardSilent then Params := Params + ' -Quiet';
  end;
  { Directory validation runs only in Setup. WizardSilent is unavailable during uninstall. }
  if Mode = 'ValidateDestination' then
    if WizardSilent then Params := Params + ' -Quiet';
  if Mode = 'RemoveLogonTasks' then Params := Params + ' -Quiet';
  ProgramPath := ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe');
  Log('Maintenance helper: mode=' + Mode + ', expected target=' + ExpandConstant('{app}') + ', host=' + ProgramPath + ', original user=' + IntToStr(Ord(Original)));
  if Original then Result := ExecAsOriginalUser(ProgramPath, Params, '', SW_HIDE, ewWaitUntilTerminated, Code)
  else if Mode = 'Secure' then
    Result := ExecAndLogOutput(ProgramPath, Params, '', SW_HIDE, ewWaitUntilTerminated, Code, nil)
  else Result := Exec(ProgramPath, Params, '', SW_HIDE, ewWaitUntilTerminated, Code);
  Log('Maintenance helper result: mode=' + Mode + ', code=' + IntToStr(Code));
  if (Mode = 'ChooseDestination') and (not Result) then Code := 0;
  if (Mode = 'PrepareUser') and Result and (Code >= 72) and (Code < 80) then begin
    Log('Maintenance helper: interconnect recovered via authenticated local Stop. Original process exited.');
    Code := Code - 8;
  end;
  if (Mode = 'PrepareUser') or (Mode = 'ScanCommon') then begin
    Result := Result and (Code >= 64) and (Code < 72);
    if Result then Code := Code - 64;
  end else Result := Result and (Code = 0);
end;
function RetryGate(Path, Mode: String; Original: Boolean; var Code: Integer): Boolean;
begin
  repeat
    Result := RunGate(Path, Mode, Original, Code);
    if Result then Exit;
    if WizardSilent then Exit;
  until MsgBox('本次操作尚未完成。点击“重试”继续当前安装，无需关闭后重新安装。', mbError, MB_RETRYCANCEL) <> IDRETRY;
end;
function PrepareAndCheck(Path: String; var UserMask: Integer): Boolean;
var Code: Integer;
begin
  repeat
    Result := RunGate(Path, 'PrepareUser', True, UserMask);
    if Result then Result := RunGate(Path, 'Check', False, Code);
    if Result then Exit;
    if WizardSilent then Exit;
  until MsgBox('社区版尚未完成保存退出或安装检查。点击“重试”将重新请求正常退出并继续本次安装。', mbError, MB_RETRYCANCEL) <> IDRETRY;
end;
function ExtractInstallGate(): String;
begin
  Result := ExpandConstant('{tmp}\Win32Install.ps1');
  if not InstallGateExtracted then begin
    ExtractTemporaryFile('Win32Install.ps1');
    ExtractTemporaryFile('Win32Install.Core.ps1');
    ExtractTemporaryFile('Win32Install.Native.cs');
    ExtractTemporaryFile('Win32Install.EarlyStartup.ps1');
    ExtractTemporaryFile('EarlyStartup.Policy.cs');
    ExtractTemporaryFile('EarlyStartup.Windows.cs');
    ExtractTemporaryFile('payload-integrity.json');
    ExtractTemporaryFile('install-files.sha256');
    InstallGateExtracted := True;
  end;
end;
function NextButtonClick(CurPageID: Integer): Boolean;
var Code: Integer;
begin
  Result := True;
  if (CurPageID = wpSelectDir) and (not WizardSilent) then begin
    ValidatedDirectory := '';
    Result := RunGate(ExtractInstallGate(), 'ChooseDestination', False, Code);
    if Result then ValidatedDirectory := ExpandConstant('{app}')
    else if Code = 33 then WizardForm.DirEdit.Text := Copy(ExpandConstant('{app}'), 1, 3) + 'MagicCommunityDesktop'
    else if Code = 34 then WizardForm.DirEdit.Text := ExpandConstant('{autopf}\MagicCommunityDesktop');
  end;
end;
function PrepareToInstall(var NeedsRestart: Boolean): String;
var UserMask, CommonMask, CheckCode: Integer; Gate: String;
begin
  Gate := ExtractInstallGate();
  Result := '';
  if ValidatedDirectory <> ExpandConstant('{app}') then
    if not RunGate(Gate, 'ValidateDestination', False, CheckCode) then
    begin Result := '安装目录检查未通过。请选择管理员保护的本机目录。'; Exit; end;
  WizardForm.PreparingLabel.Caption := '正在请求社区版保存并正常退出，随后检查已有快捷方式…';
  if not PrepareAndCheck(Gate, UserMask) then
  begin Result := '正常退出或安装检查尚未完成，可重试本次安装；尚未替换文件。'; Exit; end;
  if not RetryGate(Gate, 'ScanCommon', False, CommonMask) then
  begin Result := '已有公共快捷方式尚未核验。'; Exit; end;
  ShortcutMask := UserMask or CommonMask;
  MainLink := UniqueShortcut(ExpandConstant('{commonprograms}\Magic 视界社区版\Magic 视界社区版'));
  ConfigLink := UniqueShortcut(ExpandConstant('{commonprograms}\Magic 视界社区版\启动与数据配置'));
  DesktopLink := UniqueShortcut(ExpandConstant('{commondesktop}\Magic 视界社区版'));
end;
#ifdef MagicExplorerVersion
procedure DeployExplorer;
var Folder, Script, Params, Host: String; Code: Integer; Started: Boolean;
begin
  try
    Folder := ExpandConstant('{app}\MagicExplorer\{#MagicExplorerVersion}');
    Script := Folder + '\Win32Install.Explorer.ps1';
    if (CompareText(GetSHA256OfFile(Script), '{#MagicExplorerPolicy}') <> 0) or
       (CompareText(GetSHA256OfFile(Folder + '\extension.json'), '{#MagicExplorerInventory}') <> 0) then
    begin Log('Optional Explorer skipped: integrity mismatch.'); Exit; end;
    Host := ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe');
    Params := '-NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -File "' +
      Script + '" -ExplorerAction Deploy -ExplorerRoot "' + ExpandConstant('{app}') +
      '" -ExplorerInventoryHash {#MagicExplorerInventory}';
    Started := ExecAsOriginalUser(Host, Params, Folder, SW_HIDE, ewWaitUntilTerminated, Code);
    if Started then Log('Optional Explorer deployment result: ' + IntToStr(Code))
    else Log('Optional Explorer helper unavailable, leaving registration unchanged.');
  except
    Log('Optional Explorer not serviced. Classic commands remain independent.');
  end;
end;
#endif
{ BeginR4ImageRetirement }
function MagicImageAttributes(Path: String): Cardinal;
  external 'GetFileAttributesW@kernel32.dll stdcall';

function OrdinaryImageDirectory(Path: String): Boolean;
var Attr: Cardinal;
begin
  Attr := MagicImageAttributes(Path);
  Result := (Attr <> $FFFFFFFF) and ((Attr and $410) = $10);
end;

procedure RetireImageModule(const Folder, Name, Digest: String);
var Path: String; Attr: Cardinal;
begin
  Path := Folder + '\' + Name;
  try
    Attr := MagicImageAttributes(Path);
    if (Attr = $FFFFFFFF) or ((Attr and $410) <> 0) then Exit;
    if CompareText(GetSHA256OfFile(Path), Digest) <> 0 then Exit;
    if not DeleteFile(Path) then Log('Retained in-use legacy image module: ' + Name);
  except
    Log('Could not verify old image module, leaving it intact: ' + Name);
  end;
end;

{ The secured installation directory has already passed post-copy verification.
  Only exact r4 module bytes are eligible. Unknown files and folders are kept. }
procedure RetireR4Images(const Root: String);
var Folder: String;
begin
  if not OrdinaryImageDirectory(Root) then Exit;
  Folder := Root + '\companions';
  if not OrdinaryImageDirectory(Folder) then Exit;
  Folder := Folder + '\bilibili';
  if not OrdinaryImageDirectory(Folder) then Exit;
  Folder := Folder + '\_internal';
  if not OrdinaryImageDirectory(Folder) then Exit;
  Folder := Folder + '\PIL';
  if not OrdinaryImageDirectory(Folder) then Exit;
  RetireImageModule(Folder, '_avif.cp313-win_amd64.pyd', '84C8ED0BD28F543FCA228EA5C8AE5AA250AAD6BF96731F68BB08702EF82113C4');
  RetireImageModule(Folder, '_imaging.cp313-win_amd64.pyd', '11B767175CAA89E296D45D3DC029C9F299DB5BE5DCCCC815BAEF97534937D762');
  RetireImageModule(Folder, '_imagingcms.cp313-win_amd64.pyd', '0E6A8060576CC0CA55B7116B7E35CA280DB9408A40379F92A9B7521581656A3A');
  RetireImageModule(Folder, '_imagingft.cp313-win_amd64.pyd', '948C9F338409979F34D4DDA544B4C178F41626DAED584E448287C68DE2EFA3B7');
  RetireImageModule(Folder, '_imagingmath.cp313-win_amd64.pyd', 'BA2FCCBFF2187B21D74DEF3ED60483F03996F28EC8BBCCE61790824B357E48B5');
  RetireImageModule(Folder, '_imagingtk.cp313-win_amd64.pyd', '12CC46D288B74CEC9CCEBF5196AA6C977F4125774780268B05282C2F69450FC5');
  RetireImageModule(Folder, '_webp.cp313-win_amd64.pyd', '236E7B8A77B7DFE5666DE14096A35B977E14D3DB0E88D010A98676799B162CEA');
end;
{ EndR4ImageRetirement }

procedure CurStepChanged(CurStep: TSetupStep);
var Code: Integer; Gate: String;
begin
  Gate := ExpandConstant('{tmp}\Win32Install.ps1');
#if (ReleaseVersion == "0.8.1.5") || (ReleaseVersion == "0.8.2") || (ReleaseVersion == "0.8.2.2") || (ReleaseVersion == "0.8.2.3") || (ReleaseVersion == "0.8.2.4") || (ReleaseVersion == "0.8.2.5") || (ReleaseVersion == "0.8.2.6") || (ReleaseVersion == "0.8.2.7")
  if (CurStep = ssDone) and InstallationVerified then
    RetireR4Images(ExpandConstant('{app}'));
#endif
  if CurStep = ssInstall then begin
    Exec(ExpandConstant('{sys}\sc.exe'), 'stop MagicCommunityMemoryService', '', SW_HIDE, ewWaitUntilTerminated, Code);
    if not PrepareAndCheck(Gate, Code) then RaiseException('仍有组件运行或安装检查未通过，未开始覆盖。');
    if not RetryGate(Gate, 'PrepareDestination', False, Code) then RaiseException('安装目录尚未准备完成，未开始覆盖。');
  end;
  if CurStep = ssPostInstall then begin
    WizardForm.StatusLabel.Caption := '正在核对社区版安装文件…';
    if not RetryGate(Gate, 'Secure', False, Code) then
      RaiseException('未通过安装权限或文件完整性检查。请保留用户数据，使用完整安装包覆盖修复。');
    if not RetryGate(Gate, 'VerifyEarlyStartup', False, Code) then RaiseException('早启动登记未完成升级核验；原启动入口保留，请重试。');
    if not RetryGate(Gate, 'SyncCommon', False, Code) then RaiseException('公共快捷方式尚未完成更新。');
    if not RetryGate(Gate, 'SyncUser', True, Code) then RaiseException('当前账户快捷方式尚未完成更新。');
#ifdef MagicExplorerVersion
    DeployExplorer;
#endif
    InstallationVerified := True;
    ReleaseMaintenance;
    if ExecAsOriginalUser(ExpandConstant('{app}\MagicNativeEntry.exe'), '--migrate-startup-task',
      ExpandConstant('{app}'), SW_HIDE, ewWaitUntilTerminated, Code) then
      Log('Current account startup migration result: ' + IntToStr(Code))
    else
      Log('Current account startup migration could not be invoked. Run remains available.');
  end;
end;
function InitializeUninstall(): Boolean;
var Code, Choice: Integer; Gate: String;
begin
  Choice := IDYES;
  if not UninstallSilent then
    Choice := MsgBox('卸载时是否保留各 Windows 账户的布局、卡片和反馈数据？' + #13#10 + #13#10 +
      '是：保留数据，重装继续沿用原位置。' + #13#10 +
      '否：删除经核验的社区版数据及数据位置记录，无法撤销。桌面原文件和收纳原文件保留。' + #13#10 +
      '取消：不卸载。', mbConfirmation, MB_YESNOCANCEL);
  Result := Choice <> IDCANCEL; if not Result then Exit;
  if Choice = IDNO then begin
    Result := MsgBox('将删除各账户的社区版布局、卡片内容、反馈及数据位置记录。确定删除并卸载？', mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES;
    if not Result then Exit;
  end;
  Maintenance := NativeCreateMutex(0, False, 'Global\MagicCommunity.Desktop.Maintenance');
  if Maintenance = 0 then begin Result := False; Exit; end;
  Gate := ExpandConstant('{app}\Setup\Win32Install.ps1');
  Result := RunGate(Gate, 'PrepareUser', False, Code);
  if Result then Result := RunGate(Gate, 'CheckUninstall', False, Code);
  if Result and (Choice = IDNO) then Result := RunGate(Gate, 'RemoveUserData', False, Code);
end;
{ BeginRetiredStartJournalReader: exercised by the non-installing Inno fixture. }
procedure ReadRetiredStartJournal(const Root, FileName: String; var Paths: TArrayOfString);
var Index, Separator, Digit, JournalBytes: Integer; Journal: TArrayOfString; Path, Prefix, Suffix: String; Raw: AnsiString;
begin
  SetArrayLength(Paths, 0);
  { Empty means zero bytes or exactly a BOM emitted by the current/legacy writer.
    Read the bytes too: never accept an arbitrary short or blank record as empty. }
  if not FileSize(FileName, JournalBytes) then
    RaiseException('无法读取开始菜单模块恢复记录。');
  if JournalBytes <= 3 then begin
    if not LoadStringFromFile(FileName, Raw) then
      RaiseException('无法读取开始菜单模块恢复记录。');
    case Length(Raw) of
      0: Exit;
      2: if ((Ord(Raw[1]) = 255) and (Ord(Raw[2]) = 254)) or
            ((Ord(Raw[1]) = 254) and (Ord(Raw[2]) = 255)) then Exit;
      3: if (Ord(Raw[1]) = 239) and (Ord(Raw[2]) = 187) and (Ord(Raw[3]) = 191) then Exit;
    end;
  end;
  if not LoadStringsFromFile(FileName, Journal) then
    RaiseException('无法读取开始菜单模块恢复记录。');
  if GetArrayLength(Journal) > 256 then RaiseException('开始菜单模块恢复记录过多。');
  SetArrayLength(Paths, GetArrayLength(Journal));
  Prefix := AddBackslash(Root) + '.magic-retired-start-';
  for Index := 0 to GetArrayLength(Journal) - 1 do begin
    { Pos can select byte-oriented indexing for the literal delimiter, while Copy/Length use String indices.
      Locate the separator with the same character indexing, including Chinese paths. }
    Separator := 1;
    while (Separator <= Length(Journal[Index])) and (Copy(Journal[Index], Separator, 1) <> '|') do
      Separator := Separator + 1;
    if Separator > Length(Journal[Index]) then RaiseException('开始菜单模块恢复记录无效。');
    Path := Copy(Journal[Index], Separator + 1, MaxInt);
    Suffix := Copy(Path, Length(Prefix) + 1, MaxInt);
    if (CompareText(Copy(Path, 1, Length(Prefix)), Prefix) <> 0) or
       (Length(Suffix) <> 36) or (CompareText(Copy(Suffix, 33, 4), '.tmp') <> 0) or
       (Pos('\', Suffix) <> 0) or (Pos('/', Suffix) <> 0) then
      RaiseException('开始菜单模块清理路径无法核验。');
    for Digit := 1 to 32 do
      if Pos(Lowercase(Copy(Suffix, Digit, 1)), '0123456789abcdef') = 0 then
        RaiseException('开始菜单模块清理路径无法核验。');
    Paths[Index] := Path;
  end;
end;
{ EndRetiredStartJournalReader }
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var Code, Index: Integer; Path, Failure: String;
begin
  if CurUninstallStep = usUninstall then begin
    try
      if not RunGate(ExpandConstant('{app}\Setup\Win32Install.ps1'), 'RetireStartTaps', False, Code) then
        RaiseException('开始菜单模块尚未完成安全准备，卸载尚未开始；不会结束 Windows 开始菜单。');
      ReadRetiredStartJournal(ExpandConstant('{app}'), ExpandConstant('{app}\Setup\retired-start.txt'), RetiredStartPaths);
      if not RunGate(ExpandConstant('{app}\Setup\Win32Install.ps1'), 'RemoveEarlyStartup', False, Code) then
        RaiseException('早启动服务尚未完成安全移除；卸载未开始，请重试。');
      if not RunGate(ExpandConstant('{app}\Setup\Win32Install.ps1'), 'RemoveLogonTasks', False, Code) then
        Log('Unable to remove one or more owned logon tasks. Uninstall will continue.');
    except
      Failure := GetExceptionMessage;
      if not RunGate(ExpandConstant('{app}\Setup\Win32Install.ps1'), 'RollbackStartTaps', False, Code) then
        Log('Start module rollback needs the retained recovery journal.');
      RaiseException(Failure);
    end;
  end;
  if CurUninstallStep = usPostUninstall then begin
    { Normal removal has committed. Keep the mapped image alive and only delete
      its unique tombstone, immediately or at a later Windows boot. }
    for Index := 0 to GetArrayLength(RetiredStartPaths) - 1 do begin
      Path := RetiredStartPaths[Index];
      if FileExists(Path) then
        if not DeleteFile(Path) then begin
          try
            RestartReplace(Path, '');
            Log('Retired Start module will be removed at the next Windows restart: ' + Path);
          except
            Log('Unable to queue retired Start module; unique file retained: ' + Path + ': ' + GetExceptionMessage);
          end;
        end;
    end;
    DeleteFile(ExpandConstant('{app}\Setup\retired-start.txt'));
    RemoveDir(ExpandConstant('{app}\Setup'));
    RemoveDir(ExpandConstant('{app}'));
  end;
end;
procedure DeinitializeUninstall;
begin ReleaseMaintenance; end;
