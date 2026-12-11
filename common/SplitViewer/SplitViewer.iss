; Build with Inno Setup 6.3+; UTF-8 without BOM.
; sh setup.sh packages the product beside the script, using matching installed SDKs.
; The installer reads the product release files from this directory.

#if Ver < 0x06030000
  #error Use Inno Setup 6.3 or newer.
#endif
#ifndef AppVersion
  #define AppVersion "1.1"
#endif
#ifndef ProductDir
  #define ProductDir SourcePath
#endif
#ifndef QtDir
  #define QtDir GetEnv("QTDIR")
  #if QtDir == ""
    #define QtDir GetEnv("SystemDrive") + "/Qt/Qt5.5.1_64_2013/5.5/msvc2013_64"
  #endif
#endif
#if !FileExists(QtDir + "\bin\Qt5Core.dll")
  #error Set QTDIR or pass /DQtDir=<Qt 5.5.1 MSVC2013 x64 SDK>.
#endif
#ifndef VC120Dir
  #define VC120Dir GetEnv("VC120DIR")
  #if VC120Dir == ""
    #if GetEnv("VS120COMNTOOLS") != ""
      #define VC120Dir GetEnv("VS120COMNTOOLS") + "/../../VC/redist/x64/Microsoft.VC120.CRT"
    #else
      #define VC120Dir GetEnv("SystemDrive") + "/Program Files (x86)/Microsoft Visual Studio 12.0/VC/redist/x64/Microsoft.VC120.CRT"
    #endif
  #endif
#endif
#if !FileExists(VC120Dir + "\msvcp120.dll") || !FileExists(VC120Dir + "\msvcr120.dll")
  #error Set VC120DIR or pass /DVC120Dir=<VS2013 x64 Microsoft.VC120.CRT directory>.
#endif
#ifndef ToolsDir
  #define ToolsDir GetEnv("SPLITVIEWER_TOOLS_DIR")
  #if ToolsDir == ""
    #if FileExists(SourcePath + "\..\..\tools\protobuf-3.3.0\LICENSE")
      #define ToolsDir SourcePath + "\..\..\tools"
    #elif FileExists(SourcePath + "\..\tools\protobuf-3.3.0\LICENSE")
      #define ToolsDir SourcePath + "\..\tools"
    #elif FileExists(SourcePath + "\..\..\..\tools\protobuf-3.3.0\LICENSE")
      #define ToolsDir SourcePath + "\..\..\..\tools"
    #else
      #define ToolsDir GetEnv("XUEYELINGSHUANG") + "\tools"
    #endif
  #endif
#endif
#if !FileExists(ToolsDir + "\protobuf-3.3.0\LICENSE")
  #error Set SPLITVIEWER_TOOLS_DIR or pass /DToolsDir=<repository tools directory>.
#endif
#ifndef InstallerOutputDir
  #define InstallerOutputDir GetEnv("SPLITVIEWER_INSTALLER_OUTPUT_DIR")
  #if InstallerOutputDir == ""
    #define InstallerOutputDir SourcePath
  #endif
#endif
#ifndef CompressionDictionarySize
  #define CompressionDictionarySize 262144
#endif

[Setup]
AppId={{B59158D8-0871-4F27-ACEC-0099F825EE5C}
AppName=分屏看图
AppVersion={#AppVersion}
AppVerName=分屏看图 {#AppVersion}
DefaultDirName={localappdata}\Programs\SplitViewer
DefaultGroupName=分屏看图
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible and not arm64
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=6.1
OutputDir={#InstallerOutputDir}
OutputBaseFilename=SplitViewer-{#AppVersion}-Windows-x64-Setup
Compression=lzma2/ultra64
SolidCompression=yes
LZMADictionarySize={#CompressionDictionarySize}
LZMANumFastBytes=273
LZMAUseSeparateProcess=yes
WizardStyle=modern
UninstallDisplayIcon={app}\SplitViewer1.1.exe
CloseApplications=yes
CloseApplicationsFilter=SplitViewer1.1.exe,*.dll
RestartApplications=no

[Languages]
#if FileExists(CompilerPath + "\Languages\ChineseSimplified.isl")
Name: "chinesesimplified"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"
#else
Name: "english"; MessagesFile: "compiler:Default.isl"
#endif

[Tasks]
Name: "desktopicon"; Description: "创建桌面快捷方式"; GroupDescription: "快捷方式："; Flags: unchecked

[Files]
; Explicit release inputs exclude Test, symbols, reports, logs and documents.
Source: "{#ProductDir}\SplitViewer1.1.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\Account.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\NetSender.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\NetInterface.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\NetChannel.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\ProcessWork.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\SharedMemory.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\CEncodeDecode.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\Compress.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\CorrespondParam.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\ProtoMessageManager.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\Variant.dll"; DestDir: "{app}"; Flags: ignoreversion
; NetClientManager is deployed separately in the shared sibling directory.
Source: "{#ProductDir}\SplitViewerCore.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\CStringManager.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\CSystem.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\CTaskThreadManager.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\Semaphore.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\LockFreeMap.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\LockFreeHashMap.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\LockFreeQueue.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\ManagerBase.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\IntDateTime.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\LogManager.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\CDump.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\QssString.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\QtControls.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\DialogManager.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\EO_XmlSax2Parser.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\res\*"; DestDir: "{app}\res"; Flags: ignoreversion recursesubdirs createallsubdirs

; Official Qt libraries and plugins remain outside common and are read from the SDK.
Source: "{#QtDir}\bin\Qt5Core.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#QtDir}\bin\Qt5Gui.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#QtDir}\bin\Qt5Widgets.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#QtDir}\bin\libEGL.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#QtDir}\bin\libGLESv2.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#QtDir}\bin\opengl32sw.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#QtDir}\bin\D3Dcompiler_47.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#QtDir}\plugins\platforms\qwindows.dll"; DestDir: "{app}\plugins\platforms"; Flags: ignoreversion
Source: "{#QtDir}\plugins\imageformats\qgif.dll"; DestDir: "{app}\plugins\imageformats"; Flags: ignoreversion
Source: "{#QtDir}\plugins\imageformats\qico.dll"; DestDir: "{app}\plugins\imageformats"; Flags: ignoreversion
Source: "{#QtDir}\plugins\imageformats\qjpeg.dll"; DestDir: "{app}\plugins\imageformats"; Flags: ignoreversion
Source: "{#QtDir}\plugins\imageformats\qtiff.dll"; DestDir: "{app}\plugins\imageformats"; Flags: ignoreversion
Source: "{#QtDir}\plugins\imageformats\qwebp.dll"; DestDir: "{app}\plugins\imageformats"; Flags: ignoreversion
Source: "{#VC120Dir}\msvcp120.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#VC120Dir}\msvcr120.dll"; DestDir: "{app}"; Flags: ignoreversion

Source: "{#ToolsDir}\平台库\Qt5.5.1\licenses\Qt-LICENSE.LGPLv21.txt"; DestDir: "{app}\licenses\Qt"; DestName: "LICENSE.LGPLv21"; Flags: ignoreversion
Source: "{#ToolsDir}\平台库\Qt5.5.1\licenses\Qt-LICENSE.LGPLv3.txt"; DestDir: "{app}\licenses\Qt"; DestName: "LICENSE.LGPLv3"; Flags: ignoreversion
Source: "{#ToolsDir}\平台库\Qt5.5.1\licenses\Qt-LGPL_EXCEPTION.txt"; DestDir: "{app}\licenses\Qt"; DestName: "LGPL_EXCEPTION.txt"; Flags: ignoreversion
Source: "{#ToolsDir}\平台库\Qt5.5.1\licenses\libjpeg\README"; DestDir: "{app}\licenses\Qt\libjpeg"; Flags: ignoreversion
Source: "{#ToolsDir}\平台库\Qt5.5.1\licenses\libtiff\COPYRIGHT"; DestDir: "{app}\licenses\Qt\libtiff"; Flags: ignoreversion
Source: "{#ToolsDir}\平台库\Qt5.5.1\licenses\libwebp\COPYING"; DestDir: "{app}\licenses\Qt\libwebp"; Flags: ignoreversion
Source: "{#ToolsDir}\平台库\Qt5.5.1\licenses\angle\LICENSE"; DestDir: "{app}\licenses\Qt\angle"; Flags: ignoreversion
Source: "{#ToolsDir}\平台库\Qt5.5.1\licenses\libpng\LICENSE"; DestDir: "{app}\licenses\Qt\libpng"; Flags: ignoreversion
Source: "{#ToolsDir}\平台库\Qt5.5.1\licenses\zlib\README"; DestDir: "{app}\licenses\Qt\zlib"; Flags: ignoreversion
Source: "{#ToolsDir}\平台库\Qt5.5.1\licenses\pcre\LICENCE"; DestDir: "{app}\licenses\Qt\pcre"; Flags: ignoreversion
Source: "{#ToolsDir}\平台库\Qt5.5.1\licenses\freetype\FTL.TXT"; DestDir: "{app}\licenses\Qt\freetype"; Flags: ignoreversion
Source: "{#ToolsDir}\平台库\Qt5.5.1\licenses\harfbuzz\COPYING"; DestDir: "{app}\licenses\Qt\harfbuzz"; Flags: ignoreversion
Source: "{#ToolsDir}\平台库\Qt5.5.1\licenses\harfbuzz-ng\COPYING"; DestDir: "{app}\licenses\Qt\harfbuzz-ng"; Flags: ignoreversion
Source: "{#ToolsDir}\..\LICENSE"; DestDir: "{app}\licenses"; DestName: "SplitViewer-LICENSE"; Flags: ignoreversion
Source: "{#ToolsDir}\protobuf-3.3.0\LICENSE"; DestDir: "{app}\licenses\protobuf-3.3.0"; Flags: ignoreversion
Source: "{#ToolsDir}\mbedtls\LICENSE"; DestDir: "{app}\licenses\mbedtls"; Flags: ignoreversion
Source: "{#ToolsDir}\mbedtls\NOTICE.txt"; DestDir: "{app}\licenses\mbedtls"; Flags: ignoreversion
Source: "{#ToolsDir}\libuv\LICENSE"; DestDir: "{app}\licenses\libuv"; Flags: ignoreversion
Source: "{#ToolsDir}\zlib\LICENSE"; DestDir: "{app}\licenses\zlib"; Flags: ignoreversion
Source: "{#ToolsDir}\zstandard\LICENSE"; DestDir: "{app}\licenses\zstandard"; Flags: ignoreversion
Source: "{#ToolsDir}\libuv\LICENSE-extra"; DestDir: "{app}\licenses\libuv"; Flags: ignoreversion

[InstallDelete]
Type: files; Name: "{app}\network-third-party.txt"

[INI]
Filename: "{app}\qt.conf"; Section: "Paths"; Key: "Plugins"; String: "plugins"; Flags: uninsdeleteentry uninsdeletesectionifempty

[Icons]
Name: "{autoprograms}\分屏看图"; Filename: "{app}\SplitViewer1.1.exe"; WorkingDir: "{app}"; IconFilename: "{app}\SplitViewer1.1.exe"
Name: "{autodesktop}\分屏看图"; Filename: "{app}\SplitViewer1.1.exe"; WorkingDir: "{app}"; IconFilename: "{app}\SplitViewer1.1.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\SplitViewer1.1.exe"; WorkingDir: "{app}"; Description: "启动分屏看图"; Flags: nowait postinstall skipifsilent unchecked