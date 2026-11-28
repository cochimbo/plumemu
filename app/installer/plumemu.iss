; Instalador de Windows de plumemu, el emulador de Sega (Mega Drive, 32X, Mega CD, Master
; System, Game Gear) y Nintendo (Game Boy, Game Boy Color, NES, Super Nintendo).
; Se compila con Inno Setup 6:
;   iscc /DAppVersion=0.0.1-alpha /DSourceDir=..\..\dist app\installer\plumemu.iss
; SourceDir debe contener el ejecutable (AppExeName) y SDL2.dll.

#ifndef AppName
  #define AppName "plumemu"
#endif
#ifndef AppVersion
  #define AppVersion "0.0.0-dev"
#endif
#ifndef AppExeName
  #define AppExeName "plumemu.exe"
#endif
#ifndef SourceDir
  #define SourceDir "..\..\dist"
#endif
#ifndef OutputDir
  #define OutputDir "..\..\dist-installer"
#endif
#define AppPublisher "cochimbo"
#define AppURL "https://github.com/cochimbo/plumemu"

[Setup]
; AppId identifica la instalación para actualizaciones y desinstalación: no cambiar.
AppId={{46A41677-3054-4966-A626-E8A3B967F68E}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
AppPublisherURL={#AppURL}
AppSupportURL={#AppURL}/issues
AppUpdatesURL={#AppURL}/releases
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
UninstallDisplayIcon={app}\{#AppExeName}
OutputDir={#OutputDir}
OutputBaseFilename={#AppName}-{#AppVersion}-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
; La ciruela y la marquesina en la columna izquierda de las páginas de bienvenida y final,
; y la ciruela arriba a la derecha en las demás (100% y 200%).
WizardImageFile=wizard.bmp,wizard-2x.bmp
WizardSmallImageFile=wizard-small.bmp,wizard-small-2x.bmp
; El icono del propio instalador (plumemu-<versión>-setup.exe).
SetupIconFile=..\src\frontend\assets\plumemu.ico
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; Permite instalar sin permisos de administrador (en el perfil del usuario).
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ChangesAssociations=yes

[Languages]
Name: "spanish"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[CustomMessages]
spanish.AssocRom=Añadir {#AppName} a "Abrir con" para las ROMs de Sega y Nintendo (.md, .gen, .smd, .32x, .sms, .gg, .gb, .gbc, .nes, .sfc, .smc, .bin, .cue, .chd, .zip)
english.AssocRom=Add {#AppName} to "Open with" for Sega and Nintendo ROMs (.md, .gen, .smd, .32x, .sms, .gg, .gb, .gbc, .nes, .sfc, .smc, .bin, .cue, .chd, .zip)
spanish.RomFileDesc=ROM de consola Sega o Nintendo
english.RomFileDesc=Sega or Nintendo console ROM

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "assocrom"; Description: "{cm:AssocRom}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#SourceDir}\{#AppExeName}"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\SDL2.dll"; DestDir: "{app}"; Flags: ignoreversion
; Cualquier otra DLL o recurso que acompañe al ejecutable.
Source: "{#SourceDir}\*"; DestDir: "{app}"; Excludes: "{#AppExeName},SDL2.dll,*.pdb,*.ilk,*.lib,*.exp"; Flags: ignoreversion recursesubdirs createallsubdirs skipifsourcedoesntexist

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\{#AppExeName}"
Name: "{group}\{cm:UninstallProgram,{#AppName}}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExeName}"; Tasks: desktopicon

[Registry]
; Las extensiones solo se añaden a "Abrir con", sin quitar el programa que las abre por
; defecto (.md también son documentos Markdown; .bin, .cue y .zip, muchas otras cosas). Se
; escriben en HKCU o HKLM según el modo de instalación.
Root: HKA; Subkey: "Software\Classes\.md\OpenWithProgids"; ValueType: string; ValueName: "plumemu.rom"; ValueData: ""; Flags: uninsdeletevalue; Tasks: assocrom
Root: HKA; Subkey: "Software\Classes\.gen\OpenWithProgids"; ValueType: string; ValueName: "plumemu.rom"; ValueData: ""; Flags: uninsdeletevalue; Tasks: assocrom
Root: HKA; Subkey: "Software\Classes\.smd\OpenWithProgids"; ValueType: string; ValueName: "plumemu.rom"; ValueData: ""; Flags: uninsdeletevalue; Tasks: assocrom
Root: HKA; Subkey: "Software\Classes\.32x\OpenWithProgids"; ValueType: string; ValueName: "plumemu.rom"; ValueData: ""; Flags: uninsdeletevalue; Tasks: assocrom
Root: HKA; Subkey: "Software\Classes\.sms\OpenWithProgids"; ValueType: string; ValueName: "plumemu.rom"; ValueData: ""; Flags: uninsdeletevalue; Tasks: assocrom
Root: HKA; Subkey: "Software\Classes\.gg\OpenWithProgids"; ValueType: string; ValueName: "plumemu.rom"; ValueData: ""; Flags: uninsdeletevalue; Tasks: assocrom
Root: HKA; Subkey: "Software\Classes\.gb\OpenWithProgids"; ValueType: string; ValueName: "plumemu.rom"; ValueData: ""; Flags: uninsdeletevalue; Tasks: assocrom
Root: HKA; Subkey: "Software\Classes\.gbc\OpenWithProgids"; ValueType: string; ValueName: "plumemu.rom"; ValueData: ""; Flags: uninsdeletevalue; Tasks: assocrom
Root: HKA; Subkey: "Software\Classes\.nes\OpenWithProgids"; ValueType: string; ValueName: "plumemu.rom"; ValueData: ""; Flags: uninsdeletevalue; Tasks: assocrom
Root: HKA; Subkey: "Software\Classes\.sfc\OpenWithProgids"; ValueType: string; ValueName: "plumemu.rom"; ValueData: ""; Flags: uninsdeletevalue; Tasks: assocrom
Root: HKA; Subkey: "Software\Classes\.smc\OpenWithProgids"; ValueType: string; ValueName: "plumemu.rom"; ValueData: ""; Flags: uninsdeletevalue; Tasks: assocrom
Root: HKA; Subkey: "Software\Classes\.bin\OpenWithProgids"; ValueType: string; ValueName: "plumemu.rom"; ValueData: ""; Flags: uninsdeletevalue; Tasks: assocrom
Root: HKA; Subkey: "Software\Classes\.cue\OpenWithProgids"; ValueType: string; ValueName: "plumemu.rom"; ValueData: ""; Flags: uninsdeletevalue; Tasks: assocrom
Root: HKA; Subkey: "Software\Classes\.chd\OpenWithProgids"; ValueType: string; ValueName: "plumemu.rom"; ValueData: ""; Flags: uninsdeletevalue; Tasks: assocrom
Root: HKA; Subkey: "Software\Classes\.zip\OpenWithProgids"; ValueType: string; ValueName: "plumemu.rom"; ValueData: ""; Flags: uninsdeletevalue; Tasks: assocrom
Root: HKA; Subkey: "Software\Classes\plumemu.rom"; ValueType: string; ValueName: ""; ValueData: "{cm:RomFileDesc}"; Flags: uninsdeletekey; Tasks: assocrom
Root: HKA; Subkey: "Software\Classes\plumemu.rom\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\{#AppExeName},0"; Tasks: assocrom
Root: HKA; Subkey: "Software\Classes\plumemu.rom\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#AppExeName}"" ""%1"""; Tasks: assocrom

[Run]
Filename: "{app}\{#AppExeName}"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent
