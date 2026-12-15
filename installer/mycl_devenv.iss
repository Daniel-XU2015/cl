; mycl devenv installer - Inno Setup script
; Build with: ISCC.exe installer\mycl_devenv.iss
; This script installs the IDE, registers file associations with the requested
; icons, and creates Start Menu / desktop shortcuts at the end.

#define MyAppName "mycl devenv"
#define MyAppVersion "1.0"
#define MyAppPublisher "mycl"
#define MyAppExeName "devenv.exe"

[Setup]
AppId={{B8F7E6A1-9D42-4E36-9C51-6A2F8B1D7E44}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
DefaultDirName={autopf}\mycl devenv
DefaultGroupName={#MyAppName}
OutputDir=..\release
OutputBaseFilename=mycl-devenv-setup
SetupIconFile=..\icons\VS1.ico
UninstallDisplayIcon={app}\icons\VS1.ico
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
PrivilegesRequired=admin
ChangesAssociations=yes
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; GroupDescription: "Shortcuts:"; Flags: checked

[Files]
Source: "..\release\devenv.exe"; DestDir: "{app}\tools"; Flags: ignoreversion
Source: "..\release\mycl.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\release\toolchain\msvc-compat\*"; DestDir: "{app}\toolchain\msvc-compat"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\release\icons\*.ico"; DestDir: "{app}\icons"; Flags: ignoreversion
Source: "..\release\tools\ide_site\*"; DestDir: "{app}\tools\ide_site"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\release\mycl_ide.exe"; DestDir: "{app}\tools"; Flags: ignoreversion skipifsourcedoesntexist
Source: "..\release\README.md"; DestDir: "{app}"; Flags: ignoreversion

[Registry]
; VS1 - application ProgID (used by the shortcuts via SetupIconFile/IconFilename)
Root: HKCR; Subkey: "mycl.devenv"; ValueType: string; ValueName: ""; ValueData: "mycl devenv"; Flags: uninsdeletekey
Root: HKCR; Subkey: "mycl.devenv\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\icons\VS1.ico,0"; Flags: uninsdeletekey
Root: HKCR; Subkey: "mycl.devenv\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\tools\devenv.exe"" ""%1"""; Flags: uninsdeletekey

; VS2 - source files
Root: HKCR; Subkey: "mycl.source"; ValueType: string; ValueName: ""; ValueData: "mycl Source File"; Flags: uninsdeletekey
Root: HKCR; Subkey: "mycl.source\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\icons\VS2.ico,0"; Flags: uninsdeletekey
Root: HKCR; Subkey: "mycl.source\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\tools\devenv.exe"" ""%1"""; Flags: uninsdeletekey
Root: HKCR; Subkey: ".c"; ValueType: string; ValueName: ""; ValueData: "mycl.source"; Flags: uninsdeletevalue
Root: HKCR; Subkey: ".cc"; ValueType: string; ValueName: ""; ValueData: "mycl.source"; Flags: uninsdeletevalue
Root: HKCR; Subkey: ".cpp"; ValueType: string; ValueName: ""; ValueData: "mycl.source"; Flags: uninsdeletevalue
Root: HKCR; Subkey: ".cxx"; ValueType: string; ValueName: ""; ValueData: "mycl.source"; Flags: uninsdeletevalue
Root: HKCR; Subkey: ".h"; ValueType: string; ValueName: ""; ValueData: "mycl.source"; Flags: uninsdeletevalue
Root: HKCR; Subkey: ".hh"; ValueType: string; ValueName: ""; ValueData: "mycl.source"; Flags: uninsdeletevalue
Root: HKCR; Subkey: ".hpp"; ValueType: string; ValueName: ""; ValueData: "mycl.source"; Flags: uninsdeletevalue
Root: HKCR; Subkey: ".hxx"; ValueType: string; ValueName: ""; ValueData: "mycl.source"; Flags: uninsdeletevalue
Root: HKCR; Subkey: ".asm"; ValueType: string; ValueName: ""; ValueData: "mycl.source"; Flags: uninsdeletevalue
Root: HKCR; Subkey: ".idl"; ValueType: string; ValueName: ""; ValueData: "mycl.source"; Flags: uninsdeletevalue
Root: HKCR; Subkey: ".rc"; ValueType: string; ValueName: ""; ValueData: "mycl.source"; Flags: uninsdeletevalue
Root: HKCR; Subkey: ".manifest"; ValueType: string; ValueName: ""; ValueData: "mycl.source"; Flags: uninsdeletevalue

; VS3 - project / solution files
Root: HKCR; Subkey: "mycl.project"; ValueType: string; ValueName: ""; ValueData: "mycl Project"; Flags: uninsdeletekey
Root: HKCR; Subkey: "mycl.project\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\icons\VS3.ico,0"; Flags: uninsdeletekey
Root: HKCR; Subkey: "mycl.project\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\tools\devenv.exe"" ""%1"""; Flags: uninsdeletekey
Root: HKCR; Subkey: ".myclproj"; ValueType: string; ValueName: ""; ValueData: "mycl.project"; Flags: uninsdeletevalue
Root: HKCR; Subkey: ".sln"; ValueType: string; ValueName: ""; ValueData: "mycl.project"; Flags: uninsdeletevalue
Root: HKCR; Subkey: ".vcxproj"; ValueType: string; ValueName: ""; ValueData: "mycl.project"; Flags: uninsdeletevalue

; VS4 - build artifacts
Root: HKCR; Subkey: "mycl.build"; ValueType: string; ValueName: ""; ValueData: "mycl Build File"; Flags: uninsdeletekey
Root: HKCR; Subkey: "mycl.build\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\icons\VS4.ico,0"; Flags: uninsdeletekey
Root: HKCR; Subkey: "mycl.build\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\tools\devenv.exe"" ""%1"""; Flags: uninsdeletekey
Root: HKCR; Subkey: ".obj"; ValueType: string; ValueName: ""; ValueData: "mycl.build"; Flags: uninsdeletevalue
Root: HKCR; Subkey: ".lib"; ValueType: string; ValueName: ""; ValueData: "mycl.build"; Flags: uninsdeletevalue
Root: HKCR; Subkey: ".res"; ValueType: string; ValueName: ""; ValueData: "mycl.build"; Flags: uninsdeletevalue
Root: HKCR; Subkey: ".bsc"; ValueType: string; ValueName: ""; ValueData: "mycl.build"; Flags: uninsdeletevalue
Root: HKCR; Subkey: ".sbr"; ValueType: string; ValueName: ""; ValueData: "mycl.build"; Flags: uninsdeletevalue
Root: HKCR; Subkey: ".pdb"; ValueType: string; ValueName: ""; ValueData: "mycl.build"; Flags: uninsdeletevalue
Root: HKCR; Subkey: ".sys"; ValueType: string; ValueName: ""; ValueData: "mycl.build"; Flags: uninsdeletevalue
Root: HKCR; Subkey: ".dll"; ValueType: string; ValueName: ""; ValueData: "mycl.build"; Flags: uninsdeletevalue

[Icons]
Name: "{autoprograms}\{#MyAppName}"; Filename: "{app}\tools\{#MyAppExeName}"; IconFilename: "{app}\icons\VS1.ico"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\tools\{#MyAppExeName}"; IconFilename: "{app}\icons\VS1.ico"; Tasks: desktopicon
