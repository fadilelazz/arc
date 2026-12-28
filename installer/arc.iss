; Per-user installer for arc (no administrator rights). Built in CI:
;   iscc /DVersion=0.4.0 /DSource=..\dist installer\arc.iss
#ifndef Version
  #define Version "0.4.0"
#endif
#ifndef Source
  #define Source "..\dist"
#endif

[Setup]
AppId={{5E2B7C0D-93A1-4E55-8E0B-7A2C44D1F9B6}
AppName=arc
AppVersion={#Version}
AppPublisher=arc project
DefaultDirName={autopf}\arc
DefaultGroupName=arc
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
OutputDir=..\installer-out
OutputBaseFilename=arc-{#Version}-setup
SetupIconFile=..\assets\arc.ico
UninstallDisplayIcon={app}\arc-gui.exe
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ChangesAssociations=yes

[Tasks]
Name: "menu"; Description: "Add arc to the right-click menu"
Name: "assoc"; Description: "Open archive files with arc"
Name: "desktop"; Description: "Create a desktop shortcut"; Flags: unchecked

[Files]
Source: "{#Source}\arc-gui.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Source}\arc.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Source}\7z.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Source}\7-Zip-License.txt"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#Source}\README.md"; DestDir: "{app}"; Flags: ignoreversion
; The version is part of the name: Explorer may still have the previous DLL loaded during an update.
Source: "{#Source}\arcshell.dll"; DestDir: "{app}"; DestName: "arcshell-{#Version}.dll"; Flags: ignoreversion

[Icons]
Name: "{group}\arc"; Filename: "{app}\arc-gui.exe"
Name: "{autodesktop}\arc"; Filename: "{app}\arc-gui.exe"; Tasks: desktop

[Registry]
; Settings written by the app itself; removed on uninstall.
Root: HKCU; Subkey: "Software\arc"; Flags: dontcreatekey uninsdeletekey

[Run]
Filename: "{app}\arc-gui.exe"; Parameters: "--register menu --quiet"; Tasks: menu; Flags: runhidden
Filename: "{app}\arc-gui.exe"; Parameters: "--register assoc --quiet"; Tasks: assoc; Flags: runhidden
Filename: "{app}\arc-gui.exe"; Description: "Start arc"; Flags: postinstall nowait skipifsilent unchecked

[UninstallRun]
Filename: "{app}\arc-gui.exe"; Parameters: "--unregister --quiet"; Flags: runhidden; RunOnceId: "unregister"
