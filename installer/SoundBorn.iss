#ifndef MyVersion
#error Supply MyVersion from CMake using installer/build.ps1
#endif
#ifndef Payload
#error Missing Payload
#endif
[Setup]
#ifdef QA
AppId={{016DBA92-5B0E-4EF9-972B-22BC063A933D}
#else
AppId={{8F078552-409C-4FBB-8A64-93E10BA9E439}
#endif
AppName=SoundBorn
AppVersion={#MyVersion}
AppVerName=SoundBorn {#MyVersion}
VersionInfoVersion={#MyVersion}.0
VersionInfoDescription=SoundBorn — установка музыкального плеера
DefaultDirName={localappdata}\Programs\SoundBorn
#ifdef QA
DefaultGroupName=SoundBorn QA 220
#else
DefaultGroupName=SoundBorn
#endif
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
MinVersion=10.0.17763
DisableProgramGroupPage=yes
DisableDirPage=no
DisableWelcomePage=no
LicenseFile=agreement.txt
DisableReadyPage=no
UsePreviousAppDir=yes
UninstallDisplayIcon={app}\SoundBorn.exe
SetupIconFile=..\assets\app.ico
WizardStyle=modern
WizardSizePercent=110
ShowLanguageDialog=no
#ifdef QA
OutputDir=..\work\qa-setup
Compression=none
#else
OutputDir=..\release
Compression=lzma2/normal
#endif
OutputBaseFilename=SoundBorn-Setup-{#MyVersion}-x64
SolidCompression=yes
SetupLogging=no
CloseApplications=yes
RestartApplications=no
AllowCancelDuringInstall=yes
ChangesAssociations=yes

[Languages]
Name: "ru"; MessagesFile: "compiler:Languages\Russian.isl"

[Messages]
WizardLicense=Пользовательское соглашение
LicenseLabel=Прочитайте условия установки SoundBorn.
LicenseLabel3=Чтобы продолжить установку, примите соглашение.
WelcomeLabel1=Установка SoundBorn {#MyVersion}
WelcomeLabel2=Мастер установит музыкальный плеер SoundBorn и все необходимые компоненты для текущего пользователя.%n%nВы сможете выбрать папку установки и создать ярлык на рабочем столе.%n%nДля продолжения нажмите «Далее».
FinishedHeadingLabel=SoundBorn установлен
FinishedLabel=Откройте плеер из меню «Пуск» или запустите его прямо сейчас.

[Tasks]
Name: "desktopicon"; Description: "Создать ярлык на рабочем столе"; GroupDescription: "Ярлыки"

[Files]
Source: "{#Payload}\recognizer.sha256"; Flags: dontcopy
Source: "{#Payload}\SoundBorn\Recognizer\*"; DestDir: "{app}\Recognizer"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Payload}\SoundBorn\SoundBorn.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Payload}\SoundBorn\*"; Excludes: "\Recognizer\*,\SoundBorn.exe"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\SoundBorn"; Filename: "{app}\SoundBorn.exe"; WorkingDir: "{app}"
#ifdef QA
Name: "{userdesktop}\SoundBorn QA 220"; Filename: "{app}\SoundBorn.exe"; WorkingDir: "{app}"; Tasks: desktopicon
#else
Name: "{userdesktop}\SoundBorn 2"; Filename: "{app}\SoundBorn.exe"; WorkingDir: "{app}"; Tasks: desktopicon

#endif

[Run]
Filename: "{app}\SoundBorn.exe"; WorkingDir: "{app}"; Description: "Запустить SoundBorn"; Flags: nowait postinstall skipifsilent

Filename: "{app}\SoundBorn.exe"; WorkingDir: "{app}"; Flags: nowait skipifnotsilent; Check: RestartAfterUpdate

[Code]
var
  SavedHelper, SavedPlayer: String;
  Completed: Boolean;

function UpgradingSoundBorn: Boolean;
begin
  Result := FileExists(ExpandConstant('{app}\SoundBorn.exe')) and
            FileExists(ExpandConstant('{app}\unins000.dat')) and
            FileExists(ExpandConstant('{app}\unins000.exe')) and
            FileExists(ExpandConstant('{app}\Recognizer\Recognizer.exe'));
end;

procedure VerifyRecognizer; forward;

procedure CurStepChanged(CurStep: TSetupStep);
var
  Root, Backup: String;
begin
  if CurStep = ssPostInstall then begin
    VerifyRecognizer;
    Completed := True;
  end;
  if CurStep <> ssInstall then Exit;
  ExtractTemporaryFile('recognizer.sha256');
  if not UpgradingSoundBorn then Exit;
  Root := ExpandConstant('{app}\');
  Backup := Root + 'Recognizer.rollback';
  if DirExists(Backup) or FileExists(Root + 'SoundBorn.exe.rollback') then
    RaiseException('Найдена резервная копия предыдущего обновления. Проверьте папку установки.');
  if not RenameFile(Root + 'Recognizer', Backup) then
    RaiseException('Закройте распознавание и повторите обновление.');
  SavedHelper := Backup;
  if not RenameFile(Root + 'SoundBorn.exe', Root + 'SoundBorn.exe.rollback') then
    RaiseException('Закройте SoundBorn и повторите обновление.');
  SavedPlayer := Root + 'SoundBorn.exe.rollback';
#ifdef QA
  if ExpandConstant('{param:QAFailure|}') = 'cancel' then Abort;
  if ExpandConstant('{param:QAFailure|}') = 'copy' then CreateDir(Root + 'SoundBorn.exe');
#endif
end;

procedure DeinitializeSetup;
var
  Root: String;
begin
  if SavedHelper = '' then Exit;
  if Completed then begin
    DelTree(SavedHelper, True, True, True);
    DeleteFile(SavedPlayer);
    Exit;
  end;
  Root := ExpandConstant('{app}\');
  if DirExists(Root + 'Recognizer') then DelTree(Root + 'Recognizer', True, True, True);
  if not RenameFile(SavedHelper, Root + 'Recognizer') then Log('Restore failed: ' + SavedHelper);
  if SavedPlayer <> '' then begin
#ifdef QA
    if ExpandConstant('{param:QAFailure|}') = 'copy' then RemoveDir(Root + 'SoundBorn.exe');
#endif
    DeleteFile(Root + 'SoundBorn.exe');
    if not RenameFile(SavedPlayer, Root + 'SoundBorn.exe') then Log('Restore failed: ' + SavedPlayer);
  end;
end;

procedure VerifyRecognizer;
var
  Lines: TArrayOfString;
  I: Integer;
  Path: String;
begin
  if not LoadStringsFromFile(ExpandConstant('{tmp}\recognizer.sha256'), Lines) then
    RaiseException('Не удалось прочитать список файлов распознавания.');
  if GetArrayLength(Lines) = 0 then RaiseException('Нет файлов распознавания.');
  for I := 0 to GetArrayLength(Lines) - 1 do begin
    Path := ExpandConstant('{app}\Recognizer\') + Copy(Lines[I], 67, Length(Lines[I]));
    if not FileExists(Path) or (CompareText(GetSHA256OfFile(Path), Copy(Lines[I], 1, 64)) <> 0) then
      RaiseException('Ошибка проверки файлов распознавания.');
  end;
end;

function RestartAfterUpdate: Boolean;
var
  I: Integer;
begin
  Result := False;
  for I := 1 to ParamCount do
    if CompareText(ParamStr(I), '/SOUNDBORNUPDATE') = 0 then Result := True;
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var
  Target: String;
  Entry: TFindRec;
begin
  Result := True;
  if CurPageID <> wpSelectDir then Exit;
  Target := AddBackslash(ExpandFileName(WizardDirValue));
  if CompareText(Target, AddBackslash(ExpandConstant('{localappdata}\SoundBorn'))) = 0 then
    Result := False
  else if DirExists(Target) and not (FileExists(Target + 'SoundBorn.exe') and FileExists(Target + 'unins000.dat')) then
  begin
    if FindFirst(Target + '*', Entry) then
    try
      repeat
        if (Entry.Name <> '.') and (Entry.Name <> '..') then
        begin
          Result := False;
          Break;
        end;
      until not FindNext(Entry);
    finally
      FindClose(Entry);
    end;
  end;
  if not Result then
    MsgBox('Выберите новую или пустую папку для установки SoundBorn.', mbInformation, MB_OK);
end;
