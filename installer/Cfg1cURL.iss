#ifndef ReleaseVersion
  #error ReleaseVersion is required. Run build.ps1.
#endif

[Setup]
AppId=PythonOfJungle.Cfg1cURL
AppName=Cfg1cURL
AppVersion={#ReleaseVersion}
VersionInfoVersion={#ReleaseVersion}.0
AppPublisher=Python of Jungle
AppPublisherURL=https://github.com/PythonOfJungle/Cfg1cURL
AppSupportURL=https://github.com/PythonOfJungle/Cfg1cURL/issues
AppUpdatesURL=https://github.com/PythonOfJungle/Cfg1cURL/releases
DefaultDirName={autopf}\Cfg1cURL
DisableDirPage=yes
DisableProgramGroupPage=yes
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=dialog
UsePreviousPrivileges=no
UsePreviousTasks=no
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
ChangesAssociations=yes
UninstallDisplayIcon={app}\Cfg1cURL.exe
OutputDir=..\dist
OutputBaseFilename=Cfg1cURL-Setup
Compression=lzma2/fast
SolidCompression=yes
WizardStyle=modern
SetupLogging=no
CloseApplications=no

[Languages]
Name: "russian"; MessagesFile: "compiler:Languages\Russian.isl"

[Tasks]
Name: "codex"; Description: "Зарегистрировать в Codex (обработчик и навык для текущего пользователя)"; Check: CodexDetected

[Files]
Source: "..\dist\Cfg1cURL.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\MANUAL.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\dist\THIRD-PARTY.txt"; DestDir: "{app}"; Flags: ignoreversion

[Run]
Filename: "{app}\Cfg1cURL.exe"; Description: "Запустить Cfg1cURL"; Flags: nowait postinstall skipifsilent runasoriginaluser

[Icons]
Name: "{autoprograms}\Cfg1cURL"; Filename: "{app}\Cfg1cURL.exe"; WorkingDir: "{app}"

[Registry]
Root: HKA; Subkey: "Software\Classes\cfg1c"; ValueType: string; ValueName: ""; ValueData: "URL:Cfg1cURL"
Root: HKA; Subkey: "Software\Classes\cfg1c"; ValueType: string; ValueName: "URL Protocol"; ValueData: ""
Root: HKA; Subkey: "Software\Classes\cfg1c"; ValueType: string; ValueName: "InstalledBy"; ValueData: "Cfg1cURL Setup"
Root: HKA; Subkey: "Software\Classes\cfg1c\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\Cfg1cURL.exe"" --url ""%1"""

[Code]
const
  ProtocolKey = 'Software\Classes\cfg1c';
var
  CodexChecked, CodexAvailable, CodexConnected, CodexFailed: Boolean;

function CodexDetected: Boolean;
var
  Code: Integer;
  Probe: String;
begin
  if not CodexChecked then
  begin
    CodexChecked := True;
    { The elevated installer may belong to a different user. Probe in the same context as registration. }
    Probe := '-NoLogo -NoProfile -NonInteractive -Command "' +
      '$dir=$env:CODEX_HOME; if (!$dir) { $dir=$env:USERPROFILE+''\.codex'' }; ' +
      'if ([IO.File]::Exists($dir+''\config.toml'') -or ' +
      '[IO.Directory]::Exists($env:LOCALAPPDATA+''\Packages\OpenAI.Codex_2p2nqsd0c76g0'') -or ' +
      '[IO.File]::Exists($env:LOCALAPPDATA+''\Microsoft\WindowsApps\codex.exe'') -or ' +
      '[IO.File]::Exists($env:LOCALAPPDATA+''\Programs\Codex\Codex.exe'') -or ' +
      '[IO.File]::Exists($env:APPDATA+''\npm\codex.cmd'')) {exit 0}; exit 1"';
    CodexAvailable := ExecAsOriginalUser(ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'),
      Probe, ExpandConstant('{sys}'), SW_HIDE, ewWaitUntilTerminated, Code) and (Code = 0);
  end;
  Result := CodexAvailable;
end;

function IsExpectedKey(const Key: String; Children, Values: Integer): Boolean;
var
  Names: TArrayOfString;
begin
  Result := RegGetSubkeyNames(HKA, Key, Names) and (GetArrayLength(Names) = Children)
    and RegGetValueNames(HKA, Key, Names) and (GetArrayLength(Names) = Values);
end;

function Matches(const Key, Name, Expected: String): Boolean;
var
  Value: String;
begin
  Result := RegQueryStringValue(HKA, Key, Name, Value) and (CompareText(Value, Expected) = 0);
end;

function IsOurHandler: Boolean;
begin
  Result := IsExpectedKey(ProtocolKey, 1, 3)
    and Matches(ProtocolKey, '', 'URL:Cfg1cURL')
    and Matches(ProtocolKey, 'URL Protocol', '')
    and Matches(ProtocolKey, 'InstalledBy', 'Cfg1cURL Setup')
    and IsExpectedKey(ProtocolKey + '\shell', 1, 0)
    and IsExpectedKey(ProtocolKey + '\shell\open', 1, 0)
    and IsExpectedKey(ProtocolKey + '\shell\open\command', 0, 1)
    and Matches(ProtocolKey + '\shell\open\command', '',
      ExpandConstant('"{app}\Cfg1cURL.exe" --url "%1"'));
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Existing: String;
  OldVersion, NewVersion: Int64;
begin
  Result := '';
  if Pos('%', ExpandConstant('{app}')) > 0 then
    Result := 'Укажите каталог без символа % в пути.'
  else if RegKeyExists(HKA, ProtocolKey) and not IsOurHandler then
    Result := 'В выбранной области уже зарегистрирован другой обработчик cfg1c://. Снимите его регистрацию перед установкой.'
  else if GetVersionNumbersString(ExpandConstant('{app}\Cfg1cURL.exe'), Existing)
    and StrToVersion(Existing, OldVersion)
    and StrToVersion('{#ReleaseVersion}.0', NewVersion)
    and (ComparePackedVersion(OldVersion, NewVersion) > 0) then
    Result := 'Уже установлена более новая версия Cfg1cURL.';
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  ResultCode: Integer;
begin
  if (CurStep = ssPostInstall) and WizardIsTaskSelected('codex') then
  begin
    CodexConnected := ExecAsOriginalUser(ExpandConstant('{app}\Cfg1cURL.exe'), '--register-codex',
      ExpandConstant('{app}'), SW_HIDE, ewWaitUntilTerminated, ResultCode) and (ResultCode = 0);
    if not CodexConnected then
    begin
      CodexFailed := True;
      Log('Cfg1cURL: Codex registration failed, result ' + IntToStr(ResultCode));
      SuppressibleMsgBox('Программа установлена. Не удалось подключить Codex. Откройте вкладку «Codex» в Cfg1cURL и повторите подключение.',
        mbInformation, MB_OK, IDOK);
    end;
  end;
end;

function GetCustomSetupExitCode: Integer;
begin
  if CodexFailed then Result := 20 else Result := 0;
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  if (CurPageID = wpFinished) and CodexConnected then
    WizardForm.FinishedLabel.Caption := 'Cfg1cURL установлен. Перезапустите Codex, чтобы он загрузил обработчик и навык. Полностью закройте приложение и откройте его снова.';
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  App: String;
  Code, Choice: Integer;
begin
  if CurUninstallStep <> usUninstall then Exit;
  App := ExpandConstant('{app}\Cfg1cURL.exe');
  if FileExists(App) then
    repeat
      if Exec(App, '--unregister-codex', ExpandConstant('{app}'), SW_HIDE, ewWaitUntilTerminated, Code)
        and (Code = 0) then Break;
      Choice := SuppressibleMsgBox('Не удалось отключить Cfg1cURL в Codex. Проверьте доступ к config.toml и папке skills. ' +
        'Повторите попытку или прервите удаление. Если продолжить без отключения, в Codex могут остаться ссылки на удалённую программу.',
        mbError, MB_ABORTRETRYIGNORE, IDABORT);
      if Choice = IDABORT then Abort;
    until Choice = IDIGNORE;
  if IsOurHandler then
    if not RegDeleteKeyIncludingSubkeys(HKA, ProtocolKey) then
      RaiseException('Не удалось снять регистрацию cfg1c://.');
end;
