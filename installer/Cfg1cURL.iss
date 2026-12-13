#ifndef ReleaseVersion
  #error ReleaseVersion is required. Run build.ps1.
#endif

[Setup]
AppId=PythonOfJungle.Cfg1cURL
AppName=Cfg1cURL
AppVersion={#ReleaseVersion}
VersionInfoVersion={#ReleaseVersion}.0
AppPublisher=PythonOfJungle
AppPublisherURL=https://github.com/PythonOfJungle/Cfg1cURL
AppSupportURL=https://github.com/PythonOfJungle/Cfg1cURL/issues
AppUpdatesURL=https://github.com/PythonOfJungle/Cfg1cURL/releases
DefaultDirName={autopf}\Cfg1cURL
DisableDirPage=yes
DisableProgramGroupPage=yes
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=dialog
UsePreviousPrivileges=no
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

[Files]
Source: "..\dist\Cfg1cURL.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\MANUAL.md"; DestDir: "{app}"; Flags: ignoreversion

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

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if (CurUninstallStep = usUninstall) and IsOurHandler then
    if not RegDeleteKeyIncludingSubkeys(HKA, ProtocolKey) then
      RaiseException('Не удалось снять регистрацию cfg1c://.');
end;
