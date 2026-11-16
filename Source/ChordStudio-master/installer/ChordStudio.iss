; ChordStudio Windows installer (Inno Setup).
;
; Built by .github/workflows/release.yml. Defines passed on the ISCC command
; line: /DAppVersion=<ver> /DSourceDir=<built app dir> /DOutputDir=<dir>
; Optionally /DBundlePrereqs=1 to also ship the WebView2 + VC++ runtimes
; (the release workflow downloads them into /DPrereqDir).
;
; Signing is a follow-up: the workflow signs this output only if a code-signing
; certificate is configured (see docs/release-checklist.md).

#ifndef AppName
  #define AppName "Chord Studio"
#endif
#ifndef AppVersion
  #define AppVersion "1.0.0"
#endif
#ifndef SourceDir
  #define SourceDir "..\build\ChordStudio_artefacts\Release"
#endif
#ifndef OutputDir
  #define OutputDir "."
#endif
#ifndef PrereqDir
  #define PrereqDir ".\prereqs"
#endif
; /DVst3StageDir=<folder holding every built *.vst3 bundle> installs all 16
; stock plugins (Rompler, Chop Station, Orchestra, Percussion, Aero Amp,
; Mixology, SupaLevel, Temporal Delay, Nexus Reverb, VoxStudio Strip + 6 Overlay FX)
; to the standard VST3 folder. Stage the Release artefacts there before ISCC.
; /DVst3Dir=<one bundle> is the older single-plugin form; pass one or the other.
; Optional (single bundle): /DVst3Dir=<dir of the built Rompler.vst3 bundle> adds a task that
; installs it to the standard VST3 folder, where ChordStudio's own scanner and
; other DAWs find it.
#ifdef Vst3Dir
  #ifndef Vst3Name
    #define Vst3Name "Rompler.vst3"
  #endif
#endif

[Setup]
AppId={{9F2C1E7A-3B4D-4E6F-8A1B-2C3D4E5F6A7B}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher=Uplift
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
UninstallDisplayIcon={app}\Chord Studio.exe
OutputDir={#OutputDir}
OutputBaseFilename=ChordStudio-{#AppVersion}-Setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
; Windows 10 1809 (build 17763) x64 is the supported floor: it is the oldest
; build the evergreen WebView2 Runtime still supports, and 7/8.x would install
; a package the app cannot run at all. Keep this in step with README.md's
; Requirements section.
MinVersion=10.0.17763
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
#ifdef Vst3StageDir
Name: "vst3"; Description: "Install all 16 stock VST3 plugins (for ChordStudio and other DAWs)"; GroupDescription: "Plugins:"; Flags: unchecked
#endif
#ifdef Vst3Dir
Name: "vst3"; Description: "Install the Rompler VST3 instrument (for ChordStudio and other DAWs)"; GroupDescription: "Plugins:"; Flags: unchecked
#endif

[Files]
Source: "{#SourceDir}\Chord Studio.exe";       DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\ChordStudioScanner.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\data\*";                 DestDir: "{app}\data"; Flags: ignoreversion recursesubdirs createallsubdirs

#ifdef Vst3StageDir
Source: "{#Vst3StageDir}\*"; DestDir: "{commoncf64}\VST3"; Flags: ignoreversion recursesubdirs createallsubdirs; Tasks: vst3
#endif
#ifdef Vst3Dir
Source: "{#Vst3Dir}\*"; DestDir: "{commoncf64}\VST3\{#Vst3Name}"; Flags: ignoreversion recursesubdirs createallsubdirs; Tasks: vst3
#endif

#ifdef BundlePrereqs
Source: "{#PrereqDir}\MicrosoftEdgeWebview2Setup.exe"; DestDir: "{tmp}"; Flags: deleteafterinstall
Source: "{#PrereqDir}\vc_redist.x64.exe";              DestDir: "{tmp}"; Flags: deleteafterinstall
#endif

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\Chord Studio.exe"
Name: "{group}\Uninstall {#AppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\Chord Studio.exe"; Tasks: desktopicon

[Run]
#ifdef BundlePrereqs
Filename: "{tmp}\MicrosoftEdgeWebview2Setup.exe"; Parameters: "/silent /install"; StatusMsg: "Installing the WebView2 runtime..."; Flags: waituntilterminated
Filename: "{tmp}\vc_redist.x64.exe"; Parameters: "/install /quiet /norestart"; StatusMsg: "Installing the Visual C++ runtime..."; Flags: waituntilterminated
#endif
Filename: "{app}\Chord Studio.exe"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent
