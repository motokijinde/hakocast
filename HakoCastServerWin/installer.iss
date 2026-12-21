; HakoCast Server Windows 版 インストーラー定義（Inno Setup 6 / x64・ARM64 両対応）
; ビルドコマンド例:
;   ISCC.exe /DArch=x64   /DSourceDir="<publish出力先>" /DFfmpegDir="<ffmpeg出力先>" /O"<出力先>" installer.iss
;   ISCC.exe /DArch=arm64 /DSourceDir="<publish出力先>" /DFfmpegDir="<ffmpeg出力先>" /O"<出力先>" installer.iss

#ifndef Arch
  #define Arch "x64"
#endif
#ifndef SourceDir
  #define SourceDir "dist\" + Arch
#endif
#ifndef FfmpegDir
  #define FfmpegDir "FFmpeg\" + Arch
#endif
#ifndef AppVersion
  #define AppVersion "0.3"
#endif

[Setup]
AppId={{7E8B5F4A-9D42-4B61-A8C3-2D1E5B7A9F01}
AppName=HakoCast Server
AppVersion={#AppVersion}
AppPublisher=JINDE
AppPublisherURL=https://motokijinde.github.io/hakocast/
AppSupportURL=https://motokijinde.github.io/hakocast/
DefaultDirName={autopf}\HakoCast Server
DefaultGroupName=HakoCast Server
AllowNoIcons=yes
OutputBaseFilename=HakoCastServerSetup-{#AppVersion}-{#Arch}
SetupIconFile=Assets\app.ico
UninstallDisplayIcon={app}\HakoCastServer.exe
#if Arch == "arm64"
ArchitecturesAllowed=arm64
ArchitecturesInstallIn64BitMode=arm64
#else
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
#endif
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
PrivilegesRequired=admin
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "japanese"; MessagesFile: "compiler:Languages\Japanese.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Excludes: "Licenses\LICENSE.ffmpeg"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#FfmpegDir}\ffmpeg.exe"; DestDir: "{app}\ffmpeg"; Flags: ignoreversion
Source: "{#FfmpegDir}\ffprobe.exe"; DestDir: "{app}\ffmpeg"; Flags: ignoreversion
Source: "{#FfmpegDir}\LICENSE.ffmpeg"; DestDir: "{app}\Licenses"; Flags: ignoreversion
Source: "{#FfmpegDir}\LICENSE.dav1d"; DestDir: "{app}\Licenses"; Flags: ignoreversion
Source: "{#FfmpegDir}\LICENSE.zimg"; DestDir: "{app}\Licenses"; Flags: ignoreversion
Source: "{#FfmpegDir}\LICENSE.libiconv"; DestDir: "{app}\Licenses"; Flags: ignoreversion
Source: "{#FfmpegDir}\LICENSE.zlib"; DestDir: "{app}\Licenses"; Flags: ignoreversion
Source: "{#FfmpegDir}\LICENSE.bzip2"; DestDir: "{app}\Licenses"; Flags: ignoreversion

[Icons]
Name: "{group}\HakoCast Server"; Filename: "{app}\HakoCastServer.exe"

[Run]
; プライベートネットワーク（自宅 Wi-Fi 等）からの受信を許可するファイアウォールルールを登録
Filename: "netsh"; Parameters: "advfirewall firewall delete rule name=""HakoCast Server"""; Flags: runhidden; StatusMsg: "ファイアウォールを設定しています…"
Filename: "netsh"; Parameters: "advfirewall firewall add rule name=""HakoCast Server"" dir=in action=allow program=""{app}\HakoCastServer.exe"" profile=private enable=yes"; Flags: runhidden; StatusMsg: "ファイアウォールを設定しています…"
Filename: "{app}\HakoCastServer.exe"; Description: "HakoCast Server を起動する"; Flags: nowait postinstall skipifsilent

[UninstallRun]
Filename: "netsh"; Parameters: "advfirewall firewall delete rule name=""HakoCast Server"""; Flags: runhidden; RunOnceId: "RemoveFirewallRule"
