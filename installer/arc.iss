; Per-user installer for ARC (no administrator rights, no shortcuts). Built in CI:
;   iscc /DVersion=0.5.0 /DSource=..\dist installer\arc.iss
#ifndef Version
  #define Version "0.5.0"
#endif
#ifndef Source
  #define Source "..\dist"
#endif

[Setup]
; The AppId never changes: it is how an update finds the previous installation.
AppId={{5E2B7C0D-93A1-4E55-8E0B-7A2C44D1F9B6}
AppName=ARC
AppVersion={#Version}
AppVerName=ARC {#Version}
AppPublisher=ARC project
UninstallDisplayName=ARC
UninstallDisplayIcon={app}\ARC.exe
VersionInfoProductName=ARC
VersionInfoDescription=ARC Setup
VersionInfoVersion={#Version}
DefaultDirName={autopf}\ARC
; Just the folder, then the two options, then Install.
DisableWelcomePage=yes
DisableDirPage=no
DisableProgramGroupPage=yes
DisableReadyPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
OutputDir=..\installer-out
OutputBaseFilename=ARC-{#Version}-setup
SetupIconFile=..\assets\arc.ico
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ChangesAssociations=yes

[Tasks]
Name: "menu"; Description: "Add ARC to the right-click menu"
Name: "assoc"; Description: "Open archive files with ARC"

[InstallDelete]
; Left over from 0.4.0: old program names and the shortcuts it created.
Type: files; Name: "{app}\arc-gui.exe"
Type: files; Name: "{app}\arc.exe"
Type: files; Name: "{app}\arcshell-0.4.0.dll"
Type: filesandordirs; Name: "{userprograms}\arc"
Type: files; Name: "{userdesktop}\arc.lnk"

[Files]
Source: "{#Source}\ARC.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Source}\arc-cli.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Source}\7z.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Source}\7-Zip-License.txt"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#Source}\README.md"; DestDir: "{app}"; Flags: ignoreversion
; The version is part of the name: Explorer may still have the previous DLL loaded during an update.
Source: "{#Source}\arcshell.dll"; DestDir: "{app}"; DestName: "arcshell-{#Version}.dll"; Flags: ignoreversion

[Run]
; An option that is unticked during an update also switches that feature off.
Filename: "{app}\ARC.exe"; Parameters: "--register menu --quiet"; Tasks: menu; Flags: runhidden
Filename: "{app}\ARC.exe"; Parameters: "--unregister menu --quiet"; Tasks: not menu; Flags: runhidden
Filename: "{app}\ARC.exe"; Parameters: "--register assoc --quiet"; Tasks: assoc; Flags: runhidden
Filename: "{app}\ARC.exe"; Parameters: "--unregister assoc --quiet"; Tasks: not assoc; Flags: runhidden
; Rebuilds Explorer's icon cache, on top of the change notification.
Filename: "{sys}\ie4uinit.exe"; Parameters: "-show"; Flags: runhidden nowait skipifdoesntexist

[UninstallRun]
Filename: "{app}\ARC.exe"; Parameters: "--unregister --quiet"; Flags: runhidden; RunOnceId: "unregister"

[Code]
var
  KeepSettings, HadTheme, HadPriority: Boolean;
  Theme, Priority: Cardinal;

// The one choice on uninstall. Menu and file types are always removed: they would point nowhere.
// The values are put back afterwards because an uninstall log started by 0.4.0 deletes the key.
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
  begin
    KeepSettings := SuppressibleMsgBox('Keep your ARC settings (theme and priority) for next time?',
                                       mbConfirmation, MB_YESNO, IDNO) = IDYES;
    HadTheme := RegQueryDWordValue(HKEY_CURRENT_USER, 'Software\arc', 'Theme', Theme);
    HadPriority := RegQueryDWordValue(HKEY_CURRENT_USER, 'Software\arc', 'LowPriority', Priority);
  end;
  if CurUninstallStep = usPostUninstall then
  begin
    RegDeleteKeyIncludingSubkeys(HKEY_CURRENT_USER, 'Software\arc');
    if KeepSettings and HadTheme then
      RegWriteDWordValue(HKEY_CURRENT_USER, 'Software\arc', 'Theme', Theme);
    if KeepSettings and HadPriority then
      RegWriteDWordValue(HKEY_CURRENT_USER, 'Software\arc', 'LowPriority', Priority);
  end;
end;
