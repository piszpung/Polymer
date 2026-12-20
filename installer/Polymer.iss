; Windows installer for Polymer (built by GitHub Actions with Inno Setup)
#define MyVersion GetEnv("POLY_VERSION")
#if MyVersion == ""
  #define MyVersion "1.0.0"
#endif

[Setup]
AppId={{6F1B2C4A-5D7E-4E8B-9A31-0C2D4F6A8B10}
AppName=Polymer
AppVersion={#MyVersion}
AppPublisher=piszpung
AppVerName=Polymer {#MyVersion}
DefaultDirName={commonpf64}\Polymer
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableReadyPage=no
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
OutputDir=..\dist
OutputBaseFilename=Polymer-Setup-Windows
UninstallDisplayName=Polymer (VST3)
WizardStyle=modern
Compression=lzma2
SolidCompression=yes

[Languages]
Name: "polish"; MessagesFile: "compiler:Languages\Polish.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[InstallDelete]
; an older Polymer is replaced completely
Type: filesandordirs; Name: "{commoncf64}\VST3\Polymer.vst3"

[Files]
Source: "..\build\Polymer_artefacts\Release\VST3\Polymer.vst3\*"; DestDir: "{commoncf64}\VST3\Polymer.vst3"; Flags: ignoreversion recursesubdirs createallsubdirs

[UninstallDelete]
Type: filesandordirs; Name: "{commoncf64}\VST3\Polymer.vst3"

[Messages]
polish.FinishedLabel=Polymer jest zainstalowany w C:\Program Files\Common Files\VST3. W FL Studio otwórz Options > Manage plugins i kliknij Find plugins.
english.FinishedLabel=Polymer is installed in C:\Program Files\Common Files\VST3. In FL Studio open Options > Manage plugins and click Find plugins.
