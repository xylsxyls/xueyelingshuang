; UTF-8, Inno Setup 6.3+. Release files are read from ProductDir; Qt comes from the installed SDK.
#if Ver < 0x06030000
  #error Inno Setup 6.3 or newer is required.
#endif
#ifndef ProductDir
  #if FileExists(AddBackslash(SourcePath) + "BatchPrinter1.1.exe")
    #define ProductDir SourcePath
  #else
    #define ProductDir AddBackslash(SourcePath) + "..\..\..\lib"
  #endif
#endif
#ifndef ToolsDir
  #define ToolsDir GetEnv("BATCHPRINTER_TOOLS_DIR")
  #if ToolsDir == ""
    #if FileExists(ProductDir + "\..\..\tools\pdfium\LICENSE")
      #define ToolsDir ProductDir + "\..\..\tools"
    #elif FileExists(ProductDir + "\..\tools\pdfium\LICENSE")
      #define ToolsDir ProductDir + "\..\tools"
    #elif FileExists(ProductDir + "\..\..\..\tools\pdfium\LICENSE")
      #define ToolsDir ProductDir + "\..\..\..\tools"
    #else
      #define ToolsDir AddBackslash(GetEnv("XUEYELINGSHUANG")) + "tools"
    #endif
  #endif
#endif
#if !FileExists(ToolsDir + "\pdfium\LICENSE")
  #error Set BATCHPRINTER_TOOLS_DIR or /DToolsDir to the repository tools directory.
#endif
#ifndef QtDir
  #define QtDir GetEnv("QTDIR")
  #if QtDir == ""
    #define QtDir GetEnv("SystemDrive") + "/Qt/Qt5.5.1_64_2013/5.5/msvc2013_64"
  #endif
#endif
#ifndef VC120Dir
  #define VC120Dir GetEnv("VC120DIR")
  #if VC120Dir == ""
    #define VC120Dir GetEnv("SystemDrive") + "/Program Files (x86)/Microsoft Visual Studio 12.0/VC/redist/x64/Microsoft.VC120.CRT"
  #endif
#endif
#ifndef VC14Dir
  #define VC14Dir GetEnv("VC14DIR")
  #if VC14Dir == ""
    #define VC14Dir ToolsDir + "\平台库\v14\x64"
  #endif
#endif
#ifndef InstallerOutputDir
  #define InstallerOutputDir GetEnv("BATCHPRINTER_INSTALLER_OUTPUT_DIR")
  #if InstallerOutputDir == ""
    #define InstallerOutputDir SourcePath
  #endif
#endif

[Setup]
AppId={{66D487BB-DA84-47AB-8971-6CBEC8AC4E93}
AppName=批量打印
AppVersion=1.1
AppPublisher=BatchPrinter
DefaultDirName={autopf}\BatchPrinter
DefaultGroupName=批量打印
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
OutputDir={#InstallerOutputDir}
OutputBaseFilename=BatchPrinter-1.1-Windows-x64-Setup
Compression=lzma2/ultra64
SolidCompression=yes
LZMADictionarySize=65536
LZMANumFastBytes=273
WizardStyle=modern
UninstallDisplayIcon={app}\BatchPrinter1.1.exe
CloseApplications=yes
CloseApplicationsFilter=BatchPrinter1.0.exe,BatchPrinter1.1.exe,*.dll
RestartApplications=no

[Languages]
#if FileExists(CompilerPath + "\Languages\ChineseSimplified.isl")
Name: "chinesesimplified"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"
#else
Name: "english"; MessagesFile: "compiler:Default.isl"
#endif

[Tasks]
Name: "desktopicon"; Description: "创建桌面快捷方式"; GroupDescription: "快捷方式："; Flags: unchecked

[InstallDelete]
; Version 1.0 used a versioned executable and a Start Menu group shortcut.
Type: files; Name: "{app}\BatchPrinter1.0.exe"
Type: files; Name: "{group}\批量打印.lnk"
Type: dirifempty; Name: "{group}"

[Files]
Source: "{#ProductDir}\Account.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\BatchPrinter1.1.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\BatchPrinterCore.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\CDump.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\DialogManager.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\CEncodeDecode.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\CStringManager.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\CSystem.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\CTaskThreadManager.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\Compress.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\EO_XmlSax2Parser.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\IntDateTime.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\LogManager.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\NetChannel.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\NetInterface.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\NetSender.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\PdfEngine.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\ProcessWork.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\ProtoMessageManager.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\QssString.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\QtControls.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\Semaphore.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\SharedMemory.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\Variant.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProductDir}\pdfium.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ToolsDir}\protobuf-3.3.0\LICENSE"; DestDir: "{app}\licenses\protobuf-3.3.0"; Flags: ignoreversion
Source: "{#ToolsDir}\mbedtls\LICENSE"; DestDir: "{app}\licenses\mbedtls"; Flags: ignoreversion
Source: "{#ToolsDir}\mbedtls\NOTICE.txt"; DestDir: "{app}\licenses\mbedtls"; Flags: ignoreversion
Source: "{#ToolsDir}\zstandard\LICENSE"; DestDir: "{app}\licenses\zstandard"; Flags: ignoreversion
Source: "{#ToolsDir}\pdfium\LICENSE"; DestDir: "{app}\licenses\pdfium"; Flags: ignoreversion
Source: "{#ToolsDir}\pdfium\licenses\*"; DestDir: "{app}\licenses\pdfium\upstream"; Flags: ignoreversion recursesubdirs
Source: "{#ToolsDir}\平台库\Qt5.5.1\licenses\*"; DestDir: "{app}\licenses\Qt-5.5.1"; Flags: ignoreversion recursesubdirs
Source: "{#ToolsDir}\zlib\LICENSE"; DestDir: "{app}\licenses\zlib"; Flags: ignoreversion
; Qt official components are read from the SDK at packaging time, never from common.
Source: "{#QtDir}\bin\Qt5Core.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#QtDir}\bin\Qt5Gui.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#QtDir}\bin\Qt5Widgets.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#QtDir}\bin\d3dcompiler_47.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#QtDir}\bin\libEGL.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#QtDir}\bin\libGLESv2.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#QtDir}\bin\opengl32sw.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#QtDir}\plugins\platforms\qwindows.dll"; DestDir: "{app}\plugins\platforms"; Flags: ignoreversion
Source: "{#QtDir}\plugins\imageformats\qico.dll"; DestDir: "{app}\plugins\imageformats"; Flags: ignoreversion
Source: "{#QtDir}\plugins\imageformats\qjpeg.dll"; DestDir: "{app}\plugins\imageformats"; Flags: ignoreversion
Source: "{#VC120Dir}\msvcp120.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#VC120Dir}\msvcr120.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#VC14Dir}\msvcp140.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#VC14Dir}\msvcp140_1.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#VC14Dir}\vcruntime140.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#VC14Dir}\vcruntime140_1.dll"; DestDir: "{app}"; Flags: ignoreversion

[INI]
Filename: "{app}\qt.conf"; Section: "Paths"; Key: "Plugins"; String: "plugins"; Flags: uninsdeleteentry uninsdeletesectionifempty

[Icons]
Name: "{autoprograms}\批量打印"; Filename: "{app}\BatchPrinter1.1.exe"; WorkingDir: "{app}"
Name: "{autodesktop}\批量打印"; Filename: "{app}\BatchPrinter1.1.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\BatchPrinter1.1.exe"; WorkingDir: "{app}"; Description: "启动批量打印"; Flags: nowait postinstall skipifsilent unchecked

[Code]
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  QtConfig: String;
  Contents: AnsiString;
begin
  if CurUninstallStep = usPostUninstall then
  begin
    QtConfig := ExpandConstant('{app}\qt.conf');
    if LoadStringFromFile(QtConfig, Contents) and (Length(Contents) = 0) then
    begin
      DeleteFile(QtConfig);
      RemoveDir(ExpandConstant('{app}'));
    end;
  end;
end;
