{ Local modifications by Qiufeng, DRM/KMS Widgetset Maintainer (QQ: 315795176),
  2026-12-01. Upstream original copyright stays with its respective authors.
  See docs/04-Source-Provenance-and-Acknowledgment.md. }
unit drmkmscore;

{ Minimal DRM/KMS output backend for the LCL CustomDrawn drmkms widgetset.

  Design goal: zero external library dependencies.  Everything below is
  plain Linux ioctl + mmap against /dev/dri/cardN, with a /dev/fb0
  (fbdev) fallback when no usable KMS device is present.  No libdrm,
  no EGL, no X11, no Wayland.

  Presentation uses two dumb buffers and legacy SETCRTC to swap the
  front buffer.  SETCRTC is synchronous, so no DRM event/page-flip
  bookkeeping is required; the cost is one mode-set ioctl per frame,
  which is acceptable for a software-rendered UI. }

{$mode objfpc}{$H+}
{$packrecords c}

interface

uses
  SysUtils, Classes, ctypes, BaseUnix, Unix, Linux, Syscall;

const
  DRM_FORMAT_XRGB8888 = $34325258;  { fourcc 'XR24' }

  DRM_MODE_CONNECTED      = 1;
  DRM_MODE_DISCONNECTED   = 2;
  { DRM_MODE_TYPE_PREFERRED lives in drm_mode_modeinfo.Type, not Flags. }
  DRM_MODE_PREFERRED      = 1 shl 3;

  { fbdev ioctl numbers are hardcoded in <linux/fb.h> on all Linux arches. }
  FBIOGET_VSCREENINFO = $4600;
  { <linux/vt.h>: _IO('T', 0x3A) -- switch the active VT to graphics mode so
    the kernel console does not draw its blinking cursor or echoed keystrokes
    over the framebuffer while a full-screen fbdev app is running. }
  KDSETMODE = $4B3A;
  KD_TEXT = 0;
  KD_GRAPHICS = 1;
  FBIOGET_FSCREENINFO = $4602;

  { Syscall numbers come from the FPC RTL, which provides the correct
    values for every supported Linux CPU (native on x86_64, asm-generic
    on aarch64 / riscv64 / loongarch64).  No per-CPU hardcoding. }

type
  { Must match struct drm_mode_modeinfo in include/uapi/drm/drm_mode.h:
    68 bytes with C alignment on both 32-bit and 64-bit targets. }
  TDRMModeInfo = record
    Clock: cuint32;
    HDisplay, HSStart, HSEnd, HTotal, HSkew: cuint16;
    VDisplay, VSStart, VSEnd, VTotal, VScan: cuint16;
    VRefresh: cuint32;
    Flags, ModeType: cuint32;
    Name: array[0..31] of AnsiChar;
  end;

  { Pointer fields are __u64 in the kernel uapi (fixed 8 bytes on every
    architecture).  On ILP32 (armv6/armv7/i386) PtrUInt is only 4 bytes and
    shifted every following field of the record, so GETRESOURCES returned
    zero counts and the DRM path fell back to /dev/fb0. }
  TDRMCardRes = record
    FbIdPtr, CrtcIdPtr, ConnectorIdPtr, EncoderIdPtr: cuint64;
    CountFbs, CountCrtcs, CountConnectors, CountEncoders: cuint32;
    MinWidth, MaxWidth, MinHeight, MaxHeight: cuint32;
  end;

  TDRMEncoder = record
    EncoderId, EncoderType, CrtcId: cuint32;
    PossibleCrtcs, PossibleClones: cuint32;
  end;

  TDRMConnector = record
    EncodersPtr, ModesPtr, PropsPtr, PropValuesPtr: cuint64;
    CountModes, CountProps, CountEncoders: cuint32;
    EncoderId, ConnectorId, ConnectorType, ConnectorTypeId: cuint32;
    Connection, MmWidth, MmHeight, Subpixel: cuint32;
    Pad: cuint32;
  end;

  TDRMCrtc = record
    SetConnectorsPtr: cuint64;
    CountConnectors: cuint32;
    CrtcId, FbId, X, Y, GammaSize, ModeValid: cuint32;
    Mode: TDRMModeInfo;
  end;

  { struct drm_mode_create_dumb: handle and pitch are __u32, size is __u64. }
  TDRMCreateDumb = record
    Height, Width, Bpp, Flags: cuint32;
    Handle, Pitch: cuint32;
    Size: cuint64;
  end;

  TDRMMapDumb = record
    Handle, Pad: cuint32;
    Offset: cuint64;
  end;

  { struct drm_version: three ints, then len/pointer pairs. }
  TDRMVersion = record
    VersionMajor, VersionMinor, VersionPatchLevel: cint;
    NameLen: cint;
    Name: PAnsiChar;
    DateLen: cint;
    Date: PAnsiChar;
    DescLen: cint;
    Desc: PAnsiChar;
  end;

  TDRMDestroyDumb = record
    Handle: cuint32;
  end;

  TDRMFbCmd = record
    FbId, Width, Height, Pitch, Bpp, Depth, Handle: cuint32;
  end;

  { struct drm_mode_fb_dirty_cmd from <drm/drm_mode.h>: 24 bytes. }
  TDRMDirtyFB = record
    FbId, Flags, Color, NumClips: cuint32;
    ClipsPtr: cuint64;
  end;

  { struct drm_clip_rect: x1,y1,x2,y2 as unsigned short. }
  TDRMClipRect = record
    X1, Y1, X2, Y2: cuint16;
  end;

  { fbdev structures from <linux/fb.h>.  All fields in fb_var_screeninfo
    are __u32, so it has the same 160-byte layout on 32-bit and 64-bit;
    fb_fix_screeninfo uses unsigned long, matched by culong under C packing. }
  TFBBitfield = record
    Offset, Length, MsbRight: cuint32;
  end;

  TFBVarScreenInfo = record
    XRes, YRes, XResVirtual, YResVirtual, XOffset, YOffset: cuint32;
    BitsPerPixel, Grayscale: cuint32;
    Red, Green, Blue, Transp: TFBBitfield;
    NonStd, Activate, Height, Width, AccelFlags: cuint32;
    PixClock, LeftMargin, RightMargin, UpperMargin, LowerMargin: cuint32;
    HSyncLen, VSyncLen, Sync, VMode, Rotate, ColorSpace: cuint32;
    Reserved: array[0..3] of cuint32;
  end;

  TFBFixScreenInfo = record
    Id: array[0..15] of AnsiChar;
    SMemStart: culong;
    SMemLen: cuint32;
    FbType, TypeAux, Visual: cuint32;
    XPanStep, YPanStep, YWrapStep: cuint16;
    LineLength: cuint32;
    MMIOStart: culong;
    MMIOLen, Accel: cuint32;
    Capabilities: cuint16;
    Reserved: array[0..1] of cuint16;
  end;

const
  { Linux _IOC is not spelled the same way on every architecture: asm-generic
    (x86, arm, arm64, riscv, loongarch, s390) uses 2 direction bits at bit 30
    with NONE=0 / WRITE=1 / READ=2, while mips and powerpc use 3 bits at bit 29
    with NONE=1 / WRITE=4 / READ=2.  For the _IOWR requests below both spellings
    happen to produce the same number (3 shl 30 = 6 shl 29 = $C0000000), so the
    encoding is written out per platform instead of hard-coding the shift: it
    keeps the derivation checkable against <asm/ioctl.h> and stays correct if a
    read-only or write-only request is ever added. }
  {$if defined(CPUMIPS) or defined(CPUMIPS64) or defined(CPUPOWERPC) or defined(CPUPOWERPC64)}
  DRM_IOC_READWRITE = 6;  { _IOC_READ or _IOC_WRITE }
  DRM_IOC_DIRSHIFT  = 29;
  {$else}
  DRM_IOC_READWRITE = 3;
  DRM_IOC_DIRSHIFT  = 30;
  {$endif}

  { _IOWR('d', nr, size) -- size must match the C ABI of the record above. }
  DRM_IOCTL_GETRESOURCES = (DRM_IOC_READWRITE shl DRM_IOC_DIRSHIFT) or (SizeOf(TDRMCardRes) shl 16) or
                           (Ord('d') shl 8) or $A0;
  DRM_IOCTL_GETCRTC      = (DRM_IOC_READWRITE shl DRM_IOC_DIRSHIFT) or (SizeOf(TDRMCrtc) shl 16) or
                           (Ord('d') shl 8) or $A1;
  DRM_IOCTL_SETCRTC      = (DRM_IOC_READWRITE shl DRM_IOC_DIRSHIFT) or (SizeOf(TDRMCrtc) shl 16) or
                           (Ord('d') shl 8) or $A2;
  DRM_IOCTL_GETENCODER   = (DRM_IOC_READWRITE shl DRM_IOC_DIRSHIFT) or (SizeOf(TDRMEncoder) shl 16) or
                           (Ord('d') shl 8) or $A6;
  DRM_IOCTL_GETCONNECTOR = (DRM_IOC_READWRITE shl DRM_IOC_DIRSHIFT) or (SizeOf(TDRMConnector) shl 16) or
                           (Ord('d') shl 8) or $A7;
  DRM_IOCTL_ADDFB        = (DRM_IOC_READWRITE shl DRM_IOC_DIRSHIFT) or (SizeOf(TDRMFbCmd) shl 16) or
                           (Ord('d') shl 8) or $AE;
  DRM_IOCTL_RMFB         = (DRM_IOC_READWRITE shl DRM_IOC_DIRSHIFT) or (SizeOf(cuint32) shl 16) or
                           (Ord('d') shl 8) or $AF;
  DRM_IOCTL_CREATE_DUMB  = (DRM_IOC_READWRITE shl DRM_IOC_DIRSHIFT) or (SizeOf(TDRMCreateDumb) shl 16) or
                           (Ord('d') shl 8) or $B2;
  DRM_IOCTL_MAP_DUMB     = (DRM_IOC_READWRITE shl DRM_IOC_DIRSHIFT) or (SizeOf(TDRMMapDumb) shl 16) or
                           (Ord('d') shl 8) or $B3;
  DRM_IOCTL_DESTROY_DUMB = (DRM_IOC_READWRITE shl DRM_IOC_DIRSHIFT) or (SizeOf(TDRMDestroyDumb) shl 16) or
                           (Ord('d') shl 8) or $B4;
  { _IOWR('d', 0xB1, struct drm_mode_fb_dirty_cmd).  vmwgfx and other
    drivers that track CPU writes need this notification before a
    front-buffer memcpy becomes visible on the scanout. }
  DRM_IOCTL_MODE_DIRTYFB = (DRM_IOC_READWRITE shl DRM_IOC_DIRSHIFT) or (SizeOf(TDRMDirtyFB) shl 16) or
                           (Ord('d') shl 8) or $B1;
  { _IOWR('d', 0x00, struct drm_version) }
  DRM_IOCTL_VERSION      = (DRM_IOC_READWRITE shl DRM_IOC_DIRSHIFT) or (SizeOf(TDRMVersion) shl 16) or
                           (Ord('d') shl 8) or $00;
  { _IO('d', 0x1e) -- set DRM master }
  DRM_IOCTL_SETMASTER    = (Ord('d') shl 8) or $1E;
  DRM_IOCTL_DROPMASTER   = (Ord('d') shl 8) or $1F;

type
  TDRMDevice = class
  private
    FDevicePath: string;
    FWidth, FHeight, FPitch: LongInt;
    FCrtcId, FConnectorId: cuint32;
    FMode: TDRMModeInfo;
    FHandles: array[0..1] of cuint32;
    FFbIds: array[0..1] of cuint32;
    FMaps: array[0..1] of PByte;
    FMapSizes: array[0..1] of PtrUInt;
    FFront: Integer;
    FDirtyFailed: Boolean;
    FUseFB: Boolean;
    FFbMap: PByte;
    FFbMapSize: PtrUInt;
    FDirectCopy: Boolean;
    FRedShift, FGreenShift, FBlueShift: LongInt;
    FVtFd: cint;
    function Ioctl(Request: cuint32; Data: Pointer): Integer;
    function OpenCard: Boolean;
    function OpenFB: Boolean;
    procedure CloseDevice;
    function InitialiseDRI: Boolean;
    function FindMode: Boolean;
    function CreateBuffers: Boolean;
    procedure DestroyBuffers;
  public
    Fd: cint;
    constructor Create;
    destructor Destroy; override;

    { Try DRM/KMS first (connected connector + preferred mode); when no KMS
      device is usable, fall back to the /dev/fb0 framebuffer channel.
      Returns False only when neither output path is available. }
    function Initialise: Boolean;

    { Copy a 32-bit XRGB8888 image into the back buffer and switch to it.
      SrcPitch is the source row stride in bytes. }
    procedure Present(Src: PByte; SrcPitch, AWidth, AHeight: LongInt);
    { Copy a sub-rectangle of a 32-bit XRGB8888 image into the scanout
      buffer.  Used by the cursor-only fast path so mouse movement writes
      only a few kilobytes instead of the entire framebuffer. }
    procedure PresentRect(Src: PByte; SrcPitch, X, Y, AWidth, AHeight: LongInt);
    { Notify the driver that a rectangle of the scanout buffer changed
      (DRM_IOCTL_MODE_DIRTYFB with one clip).  No-op on the fbdev channel,
      which needs no notification. }
    procedure DirtyRect(X, Y, AWidth, AHeight: LongInt);

    property Width: LongInt read FWidth;
    property Height: LongInt read FHeight;
    property Pitch: LongInt read FPitch;
    property DevicePath: string read FDevicePath;
  end;

var
  DRM: TDRMDevice = nil;

function DRMActive: Boolean;

implementation

function DRMIoctlCall(Fd: cint; Request: cuint32; Data: Pointer): cint; inline;
begin
  Result := cint(do_syscall(syscall_nr_ioctl, TSysParam(Fd),
    TSysParam(Request), TSysParam(Data)));
end;

function DRMMMap(Size: PtrUInt; Fd: cint; Offset: cuint64): Pointer;
begin
  { Use BaseUnix.Fpmmap instead of a raw syscall: arm-linux EABI has no
    syscall_nr_mmap (only syscall_nr_mmap2 with a 4096-byte page offset),
    and Fpmmap selects the correct syscall per CPU automatically. }
  Result := Fpmmap(nil, Size, 3, 1, Fd, off_t(Offset));
  { 3 = PROT_READ or PROT_WRITE; 1 = MAP_SHARED }
end;

procedure DRMMUnmap(P: Pointer; Size: PtrUInt);
begin
  if (P = nil) or (Size = 0) then Exit;
  do_syscall(syscall_nr_munmap, TSysParam(P), TSysParam(Size));
end;

{ Kernel driver name behind the DRM fd (vc4, simpledrm, vgem, ...), or ''
  when the ioctl fails. Two-step drm_version: the first call with nil
  buffers only fills in the lengths; the kernel writes a field only when
  its pointer is non-NULL, so leaving date/desc as nil is safe. }
function DRMVersionName(Fd: cint): string;
var
  V: TDRMVersion;
  Buf: PAnsiChar;
begin
  Result := '';
  FillChar(V, SizeOf(V), 0);
  if DRMIoctlCall(Fd, DRM_IOCTL_VERSION, @V) < 0 then Exit;
  if V.NameLen <= 0 then Exit;
  Buf := GetMem(V.NameLen + 1);
  try
    FillChar(Buf^, V.NameLen + 1, 0);
    V.Name := Buf;
    if DRMIoctlCall(Fd, DRM_IOCTL_VERSION, @V) < 0 then Exit;
    Result := PAnsiChar(Buf);
  finally
    FreeMem(Buf);
  end;
end;

constructor TDRMDevice.Create;
begin
  inherited Create;
  Fd := -1;
  FFront := 0;
  FDirtyFailed := False;
  FUseFB := False;
  FFbMap := nil;
  FFbMapSize := 0;
  FDirectCopy := False;
  FRedShift := 16;
  FGreenShift := 8;
  FBlueShift := 0;
  FVtFd := -1;
end;

destructor TDRMDevice.Destroy;
begin
  CloseDevice;
  inherited Destroy;
end;

function TDRMDevice.Ioctl(Request: cuint32; Data: Pointer): Integer;
begin
  Result := DRMIoctlCall(Fd, Request, Data);
end;

function TDRMDevice.OpenCard: Boolean;
var
  I: Integer;
  Path, Drv: string;
  Res: TDRMCardRes;
  Err: LongInt;
begin
  Result := False;
  for I := 0 to 15 do
  begin
    Path := '/dev/dri/card' + IntToStr(I);
    Fd := FpOpen(Path, O_RDWR or $80000 { O_CLOEXEC });
    if Fd >= 0 then
    begin
      { Not every /dev/dri/cardN is a KMS device: render-only drivers
        (vgem on Raspberry Pi OS, some USB display adapters) also register
        primary nodes but reject every MODE_* ioctl with EOPNOTSUPP (95).
        Probe with GETRESOURCES -- it needs no master or auth -- and keep
        scanning when the card does not answer like a modeset driver.
        DRM_IOCTL_VERSION works on every DRM driver, so print the kernel
        driver name either way: it makes the diagnosis visible on site. }
      Drv := DRMVersionName(Fd);
      if Drv = '' then Drv := 'unknown';
      FillChar(Res, SizeOf(Res), 0);
      if DRMIoctlCall(Fd, DRM_IOCTL_GETRESOURCES, @Res) >= 0 then
      begin
        WriteLn(StdErr, 'DRM: using ', Path, ' (', Drv, ')');
        FDevicePath := Path;
        Result := True;
        Exit;
      end;
      Err := fpgeterrno;
      WriteLn(StdErr, 'DRM: ', Path, ' (', Drv,
        ') is not a KMS device (GETRESOURCES errno=', Err, '), trying next');
      FpClose(Fd);
      Fd := -1;
    end;
  end;
end;

procedure TDRMDevice.CloseDevice;
var
  WasFB: Boolean;
begin
  DestroyBuffers;
  WasFB := FUseFB;
  if WasFB and (FVtFd >= 0) then
  begin
    DRMIoctlCall(FVtFd, KDSETMODE, Pointer(PtrUInt(KD_TEXT)));
    FpClose(FVtFd);
    FVtFd := -1;
  end;
  if FFbMap <> nil then
  begin
    DRMMUnmap(FFbMap, FFbMapSize);
    FFbMap := nil;
    FFbMapSize := 0;
  end;
  FUseFB := False;
  if Fd >= 0 then
  begin
    if not WasFB then
      DRMIoctlCall(Fd, DRM_IOCTL_DROPMASTER, nil);
    FpClose(Fd);
    Fd := -1;
  end;
end;

{ Fallback output channel: /dev/fb0 via fbdev ioctl + mmap.  No mode is
  set here; fbdev inherits the mode configured by the kernel/firmware.
  LCL draws 32-bit XRGB8888 (memory bytes B,G,R,X), so any 32bpp RGB
  layout with 8-bit channels can be served, either by a direct row copy
  or by a per-pixel channel remap. }
function TDRMDevice.OpenFB: Boolean;
var
  VarInfo: TFBVarScreenInfo;
  FixInfo: TFBFixScreenInfo;
begin
  Result := False;
  Fd := FpOpen('/dev/fb0', O_RDWR or $80000 { O_CLOEXEC });
  if Fd < 0 then
  begin
    WriteLn(StdErr, 'DRM: /dev/fb0 open failed errno=', fpgeterrno);
    Exit;
  end;

  FillChar(VarInfo, SizeOf(VarInfo), 0);
  if DRMIoctlCall(Fd, FBIOGET_VSCREENINFO, @VarInfo) < 0 then
  begin
    WriteLn(StdErr, 'DRM: /dev/fb0 FBIOGET_VSCREENINFO failed errno=', fpgeterrno);
    CloseDevice;
    Exit;
  end;
  FillChar(FixInfo, SizeOf(FixInfo), 0);
  if DRMIoctlCall(Fd, FBIOGET_FSCREENINFO, @FixInfo) < 0 then
  begin
    WriteLn(StdErr, 'DRM: /dev/fb0 FBIOGET_FSCREENINFO failed errno=', fpgeterrno);
    CloseDevice;
    Exit;
  end;

  if (VarInfo.BitsPerPixel <> 32) or
     (VarInfo.Red.Length <> 8) or (VarInfo.Green.Length <> 8) or
     (VarInfo.Blue.Length <> 8) or (VarInfo.Red.MsbRight <> 0) or
     (VarInfo.Green.MsbRight <> 0) or (VarInfo.Blue.MsbRight <> 0) then
  begin
    WriteLn(StdErr, 'DRM: /dev/fb0 unsupported pixel format bpp=',
      VarInfo.BitsPerPixel, ' r=', VarInfo.Red.Offset, '/', VarInfo.Red.Length,
      ' g=', VarInfo.Green.Offset, '/', VarInfo.Green.Length,
      ' b=', VarInfo.Blue.Offset, '/', VarInfo.Blue.Length);
    CloseDevice;
    Exit;
  end;

  FWidth := VarInfo.XRes;
  FHeight := VarInfo.YRes;
  FPitch := FixInfo.LineLength;
  if (FWidth <= 0) or (FHeight <= 0) or (FPitch < FWidth * 4) then
  begin
    WriteLn(StdErr, 'DRM: /dev/fb0 invalid geometry ', FWidth, 'x', FHeight,
      ' pitch=', FPitch);
    CloseDevice;
    Exit;
  end;

  FFbMapSize := PtrUInt(FPitch) * PtrUInt(FHeight);
  FFbMap := DRMMMap(FFbMapSize, Fd, 0);
  if (FFbMap = nil) or (PtrUInt(FFbMap) = PtrUInt(-1)) then
  begin
    WriteLn(StdErr, 'DRM: /dev/fb0 mmap failed errno=', fpgeterrno);
    FFbMap := nil;
    CloseDevice;
    Exit;
  end;

  FRedShift := VarInfo.Red.Offset;
  FGreenShift := VarInfo.Green.Offset;
  FBlueShift := VarInfo.Blue.Offset;
  FDirectCopy := (FRedShift = 16) and (FGreenShift = 8) and (FBlueShift = 0);
  FUseFB := True;
  FDevicePath := '/dev/fb0';
  { Hide the kernel console on the active VT: in KD_TEXT mode it keeps
    painting its blinking cursor and echoed keys onto the shared fb0. }
  FVtFd := FpOpen('/dev/tty0', O_RDWR or $80000 { O_CLOEXEC });
  if FVtFd >= 0 then
    if DRMIoctlCall(FVtFd, KDSETMODE, Pointer(PtrUInt(KD_GRAPHICS))) < 0 then
    begin
      FpClose(FVtFd);
      FVtFd := -1;
    end;
  WriteLn(StdErr, 'DRM: using /dev/fb0 (fbdev ', FWidth, 'x', FHeight,
    ' bpp=', VarInfo.BitsPerPixel,
    ' rgb=', FRedShift, '/', FGreenShift, '/', FBlueShift, ')');
  Result := True;
end;

function TDRMDevice.FindMode: Boolean;
var
  Res: TDRMCardRes;
  Conn: TDRMConnector;
  Enc: TDRMEncoder;
  Crtc: TDRMCrtc;
  ConnIds, EncIds, CrtcIds, ConnEncIds: array of cuint32;
  Modes: array of TDRMModeInfo;
  I, J, K: Integer;
  BestIndex, BestArea: Integer;
  Area: Int64;
begin
  Result := False;
  FillChar(Res, SizeOf(Res), 0);
  if Ioctl(DRM_IOCTL_GETRESOURCES, @Res) < 0 then
  begin
    WriteLn(StdErr, 'DRM: ', FDevicePath,
      ' GETRESOURCES(1) failed errno=', fpgeterrno);
    Exit;
  end;
  if (Res.CountConnectors = 0) or (Res.CountCrtcs = 0) then Exit;

  SetLength(ConnIds, Res.CountConnectors);
  SetLength(EncIds, Res.CountEncoders);
  SetLength(CrtcIds, Res.CountCrtcs);
  Res.ConnectorIdPtr := cuint64(PtrUInt(@ConnIds[0]));
  Res.EncoderIdPtr := cuint64(PtrUInt(@EncIds[0]));
  Res.CrtcIdPtr := cuint64(PtrUInt(@CrtcIds[0]));
  if Ioctl(DRM_IOCTL_GETRESOURCES, @Res) < 0 then
  begin
    WriteLn(StdErr, 'DRM: ', FDevicePath,
      ' GETRESOURCES(2) failed errno=', fpgeterrno);
    Exit;
  end;

  BestIndex := -1;
  BestArea := 0;
  for I := 0 to Res.CountConnectors - 1 do
  begin
    FillChar(Conn, SizeOf(Conn), 0);
    Conn.ConnectorId := ConnIds[I];
    if Ioctl(DRM_IOCTL_GETCONNECTOR, @Conn) < 0 then
    begin
      WriteLn(StdErr, 'DRM: GETCONNECTOR id=', Conn.ConnectorId,
        ' failed errno=', fpgeterrno);
      Continue;
    end;
    if Conn.Connection <> DRM_MODE_CONNECTED then Continue;
    if (Conn.CountModes = 0) or (Conn.CountEncoders = 0) then Continue;
    { Props are not needed; a stale CountProps with NULL pointers makes
      the kernel write to address 0 (EFAULT) on the second ioctl. }
    Conn.CountProps := 0;
    Conn.PropsPtr := 0;
    Conn.PropValuesPtr := 0;
    SetLength(Modes, Conn.CountModes);
    Conn.ModesPtr := cuint64(PtrUInt(@Modes[0]));
    SetLength(ConnEncIds, Conn.CountEncoders);
    Conn.EncodersPtr := cuint64(PtrUInt(@ConnEncIds[0]));
    if Ioctl(DRM_IOCTL_GETCONNECTOR, @Conn) < 0 then
    begin
      WriteLn(StdErr, 'DRM: GETCONNECTOR(2) failed errno=', fpgeterrno);
      Continue;
    end;

    for J := 0 to Conn.CountModes - 1 do
    begin
      Area := Int64(Modes[J].HDisplay) * Modes[J].VDisplay;
      if ((Modes[J].ModeType and DRM_MODE_PREFERRED) <> 0) or
         (Area > BestArea) then
      begin
        BestArea := Area;
        BestIndex := J;
        FConnectorId := Conn.ConnectorId;
        if (Modes[J].ModeType and DRM_MODE_PREFERRED) <> 0 then Break;
        { keep looking for a preferred mode on this connector }
      end;
    end;
    if (BestIndex >= 0) and
       ((Modes[BestIndex].ModeType and DRM_MODE_PREFERRED) <> 0) then
    begin
      { Resolve the CRTC attached to one of this connector's encoders. }
      for K := 0 to Conn.CountEncoders - 1 do
      begin
        FillChar(Enc, SizeOf(Enc), 0);
        if Conn.EncodersPtr = 0 then Break;
        Enc.EncoderId := PCuint32(PtrUInt(Conn.EncodersPtr) + PtrUInt(K) * 4)^;
        if Ioctl(DRM_IOCTL_GETENCODER, @Enc) < 0 then
        begin
          WriteLn(StdErr, 'DRM: GETENCODER failed errno=', fpgeterrno);
          Continue;
        end;
        { Virtual GPUs (vmwgfx / virtio-gpu) may leave encoder.crtc_id at 0
          because CRTC binding is done through atomic properties.  Fall back
          to the first CRTC reported by GETRESOURCES for legacy SETCRTC. }
        if Enc.CrtcId <> 0 then
          FCrtcId := Enc.CrtcId
        else if Length(CrtcIds) > 0 then
          FCrtcId := CrtcIds[0];
        if FCrtcId <> 0 then
        begin
          FWidth := Modes[BestIndex].HDisplay;
          FHeight := Modes[BestIndex].VDisplay;
          FMode := Modes[BestIndex];
          Result := True;
          Exit;
        end;
      end;
    end;
  end;
end;

function TDRMDevice.CreateBuffers: Boolean;
var
  Dumb: TDRMCreateDumb;
  Map: TDRMMapDumb;
  DD: TDRMDestroyDumb;
  Fb: TDRMFbCmd;
  FbId: cuint32;
  I: Integer;
begin
  Result := False;
  FillChar(Dumb, SizeOf(Dumb), 0);
  Dumb.Width := FWidth;
  Dumb.Height := FHeight;
  Dumb.Bpp := 32;
  if Ioctl(DRM_IOCTL_CREATE_DUMB, @Dumb) < 0 then
  begin
    WriteLn(StdErr, 'DRM: CREATE_DUMB failed errno=', fpgeterrno,
      ' reqsize=', SizeOf(Dumb));
    Exit;
  end;
  FPitch := Dumb.Pitch;

  for I := 0 to 1 do
  begin
    if I > 0 then
    begin
      FillChar(Dumb, SizeOf(Dumb), 0);
      Dumb.Width := FWidth;
      Dumb.Height := FHeight;
      Dumb.Bpp := 32;
      if Ioctl(DRM_IOCTL_CREATE_DUMB, @Dumb) < 0 then Break;
    end;
    FHandles[I] := cuint32(Dumb.Handle);

    FillChar(Map, SizeOf(Map), 0);
    Map.Handle := FHandles[I];
    if Ioctl(DRM_IOCTL_MAP_DUMB, @Map) < 0 then
    begin
      WriteLn(StdErr, 'DRM: MAP_DUMB failed errno=', fpgeterrno);
      Break;
    end;
    FMaps[I] := DRMMMap(Dumb.Size, Fd, Map.Offset);
    if (FMaps[I] = nil) or (PtrUInt(FMaps[I]) = PtrUInt(-1)) then
    begin
      WriteLn(StdErr, 'DRM: mmap failed errno=', fpgeterrno);
      FMaps[I] := nil;
      Break;
    end;
    FMapSizes[I] := Dumb.Size;

    FillChar(Fb, SizeOf(Fb), 0);
    Fb.Width := FWidth;
    Fb.Height := FHeight;
    Fb.Pitch := FPitch;
    Fb.Bpp := 32;
    Fb.Depth := 24;
    Fb.Handle := FHandles[I];
    if Ioctl(DRM_IOCTL_ADDFB, @Fb) < 0 then
    begin
      WriteLn(StdErr, 'DRM: ADDFB failed errno=', fpgeterrno);
      Break;
    end;
    FFbIds[I] := Fb.FbId;
  end;

  if I < 2 then
  begin
    for I := 0 to 1 do
    begin
      if FMaps[I] <> nil then
      begin
        DRMMUnmap(FMaps[I], FMapSizes[I]);
        FMaps[I] := nil;
      end;
      if FFbIds[I] <> 0 then
      begin
        FbId := FFbIds[I];
        Ioctl(DRM_IOCTL_RMFB, @FbId);
        FFbIds[I] := 0;
      end;
      if FHandles[I] <> 0 then
      begin
        FillChar(DD, SizeOf(DD), 0);
        DD.Handle := FHandles[I];
        Ioctl(DRM_IOCTL_DESTROY_DUMB, @DD);
        FHandles[I] := 0;
      end;
    end;
    Exit;
  end;
  Result := True;
end;

procedure TDRMDevice.DestroyBuffers;
var
  I: Integer;
  FbId: cuint32;
  DD: TDRMDestroyDumb;
begin
  for I := 0 to 1 do
  begin
    if FMaps[I] <> nil then
    begin
      DRMMUnmap(FMaps[I], FMapSizes[I]);
      FMaps[I] := nil;
    end;
    if FFbIds[I] <> 0 then
    begin
      FbId := FFbIds[I];
      Ioctl(DRM_IOCTL_RMFB, @FbId);
      FFbIds[I] := 0;
    end;
    if FHandles[I] <> 0 then
    begin
      FillChar(DD, SizeOf(DD), 0);
      DD.Handle := FHandles[I];
      Ioctl(DRM_IOCTL_DESTROY_DUMB, @DD);
      FHandles[I] := 0;
    end;
  end;
end;

function TDRMDevice.InitialiseDRI: Boolean;
var
  Crtc: TDRMCrtc;
begin
  Result := False;
  if not OpenCard then
  begin
    WriteLn(StdErr, 'DRM: no /dev/dri/cardN could be opened');
    Exit;
  end;
  { Already-master is not an error when the process owns the VT,
    but EBUSY means a display server still holds DRM master. }
  if DRMIoctlCall(Fd, DRM_IOCTL_SETMASTER, nil) < 0 then
    WriteLn(StdErr, 'DRM: SET_MASTER failed errno=', fpgeterrno,
      ' - stop gdm/lightdm or run on a VT, and use sudo');
  if not FindMode then Exit;
  if not CreateBuffers then
  begin
    WriteLn(StdErr, 'DRM: dumb buffer creation failed');
    Exit;
  end;

  FillChar(Crtc, SizeOf(Crtc), 0);
  Crtc.CrtcId := FCrtcId;
  Crtc.FbId := FFbIds[0];
  Crtc.SetConnectorsPtr := cuint64(PtrUInt(@FConnectorId));
  Crtc.CountConnectors := 1;
  Crtc.Mode := FMode;
  Crtc.ModeValid := 1;
  Result := Ioctl(DRM_IOCTL_SETCRTC, @Crtc) >= 0;
  if not Result then
    WriteLn(StdErr, 'DRM: initial SETCRTC failed errno=', fpgeterrno,
      ' (a display server may still own DRM master)');
end;

function TDRMDevice.Initialise: Boolean;
begin
  Result := InitialiseDRI;
  if Result then Exit;
  { Release any partially opened /dev/dri/cardN before falling back. }
  CloseDevice;
  Result := OpenFB;
end;

procedure TDRMDevice.PresentRect(Src: PByte; SrcPitch, X, Y,
  AWidth, AHeight: LongInt);
var
  Dest, Source: PByte;
  CopyBytes, Row, Col: LongInt;
  Pixel: cuint32;
begin
  if (Src = nil) or (FPitch <= 0) then Exit;
  if (X < 0) or (Y < 0) or (AWidth <= 0) or (AHeight <= 0) then Exit;
  if (X >= FWidth) or (Y >= FHeight) then Exit;
  if X + AWidth > FWidth then AWidth := FWidth - X;
  if Y + AHeight > FHeight then AHeight := FHeight - Y;
  CopyBytes := AWidth * 4;
  if CopyBytes > FPitch - X * 4 then CopyBytes := FPitch - X * 4;
  if CopyBytes > SrcPitch - X * 4 then CopyBytes := SrcPitch - X * 4;
  if CopyBytes <= 0 then Exit;

  if FUseFB then
  begin
    { Write straight into the mmap'd /dev/fb0 framebuffer. }
    if FFbMap = nil then Exit;
    for Row := 0 to AHeight - 1 do
    begin
      Dest := FFbMap + PtrUInt(Y + Row) * PtrUInt(FPitch) + PtrUInt(X * 4);
      Source := Src + PtrUInt(Y + Row) * PtrUInt(SrcPitch) + PtrUInt(X * 4);
      if FDirectCopy then
        Move(Source^, Dest^, CopyBytes)
      else
        for Col := 0 to (CopyBytes div 4) - 1 do
        begin
          Pixel := PCuint32(Source + PtrUInt(Col) * 4)^;
          PCuint32(Dest + PtrUInt(Col) * 4)^ :=
            (((Pixel shr 16) and $FF) shl FRedShift) or
            (((Pixel shr 8) and $FF) shl FGreenShift) or
            ((Pixel and $FF) shl FBlueShift);
        end;
    end;
    Exit;
  end;

  { Write straight into the framebuffer that SETCRTC is scanning out.
    Some drivers (vmwgfx included) reject a ModeValid=0 SETCRTC used as a
    page flip with EINVAL, so double buffering via SETCRTC is not portable.
    Direct front-buffer writes are slower but work everywhere. }
  if (FFbIds[0] = 0) or (FMaps[0] = nil) then Exit;
  for Row := 0 to AHeight - 1 do
  begin
    Dest := FMaps[0] + PtrUInt(Y + Row) * PtrUInt(FPitch) + PtrUInt(X * 4);
    Source := Src + PtrUInt(Y + Row) * PtrUInt(SrcPitch) + PtrUInt(X * 4);
    Move(Source^, Dest^, CopyBytes);
  end;
end;

procedure TDRMDevice.DirtyRect(X, Y, AWidth, AHeight: LongInt);
var
  Dirty: TDRMDirtyFB;
  Clip: TDRMClipRect;
begin
  { A CPU memcpy into a dumb buffer is not enough on drivers that track
    dirty state (vmwgfx in particular): without DIRTYFB the scanout keeps
    showing the old buffer even though our own copy is correct.  The
    cursor-only fast path calls this for its two tiny rectangles so such
    drivers see the update too.  Report a failure once only so the log
    stays usable on drivers that do not implement this ioctl. }
  if FUseFB or FDirtyFailed or (FFbIds[0] = 0) then Exit;
  if (X < 0) or (Y < 0) or (AWidth <= 0) or (AHeight <= 0) then Exit;
  if X + AWidth > FWidth then AWidth := FWidth - X;
  if Y + AHeight > FHeight then AHeight := FHeight - Y;
  if (AWidth <= 0) or (AHeight <= 0) then Exit;
  Clip.X1 := X;
  Clip.Y1 := Y;
  Clip.X2 := X + AWidth;
  Clip.Y2 := Y + AHeight;
  FillChar(Dirty, SizeOf(Dirty), 0);
  Dirty.FbId := FFbIds[0];
  Dirty.NumClips := 1;
  Dirty.ClipsPtr := cuint64(PtrUInt(@Clip));
  if Ioctl(DRM_IOCTL_MODE_DIRTYFB, @Dirty) < 0 then
  begin
    FDirtyFailed := True;
    WriteLn(StdErr, 'DRM: DIRTYFB failed errno=', fpgeterrno,
      ' - front-buffer updates may not reach the display');
  end;
end;

procedure TDRMDevice.Present(Src: PByte; SrcPitch, AWidth, AHeight: LongInt);
begin
  PresentRect(Src, SrcPitch, 0, 0, AWidth, AHeight);
  if FUseFB then Exit;
  DirtyRect(0, 0, AWidth, AHeight);
end;

function DRMActive: Boolean;
begin
  Result := (DRM <> nil) and (DRM.Fd >= 0) and (DRM.Width > 0);
end;

end.
