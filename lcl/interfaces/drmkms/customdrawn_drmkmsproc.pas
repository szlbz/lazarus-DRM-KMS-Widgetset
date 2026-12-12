{ Local modifications by Qiufeng, DRM/KMS Widgetset Maintainer (QQ: 315795176),
  2026-12-01. Upstream original copyright stays with its respective authors.
  See docs/04-Source-Provenance-and-Acknowledgment.md. }
unit customdrawn_drmkmsproc;

{ Per-window state and timer helper for the DRM/KMS CustomDrawn host. }

{$mode objfpc}{$H+}
{$I customdrawndefines.inc}

{$ifndef LINUX}
  {$error customdrawn_drmkmsproc targets Linux}
{$endif}

{$packrecords c}

interface

uses
  Types, Classes, SysUtils, ctypes,
  BaseUnix, Unix, Linux, Syscall,
  LCLType, LCLProc, Controls,
  customdrawnproc;

const
  { Height of the self-drawn title strip, in screen pixels. }
  DRM_CSD_HEIGHT = 30;
  DRM_RESIZE_BORDER = 5;

  TFD_CLOEXEC = $80000;

type
  TDRMTimerSpec = record
    ItIntervalSec, ItIntervalNSec: clong;
    ItValueSec, ItValueNSec: clong;
  end;

  TDRMTimerCallback = procedure of object;

  TDRMWindowInfo = class(TCDForm)
  public
    { Screen position of the *client* area; the decoration sits above it. }
    Left, Top: LongInt;
    DecorHeight: LongInt;       { 0 for popups / bsNone }
    MenuHeight: LongInt;        { self-drawn main menu strip }
    MenuRects: array of TRect;
    HoverMenuIndex: LongInt;
    Title: string;
    Maximized: Boolean;
    { True only when the user pressed the minimise button.  Distinguishes a
      minimised window (which gets a taskbar entry) from a form hidden by
      Hide/Close (which must disappear completely). }
    Minimized: Boolean;
    SavedLeft, SavedTop, SavedWidth, SavedHeight: LongInt;
    { SW_SHOWFULLSCREEN: the client area covers the whole framebuffer and
      the CSD strip (title bar and menu strip) is suppressed while the flag
      is set; SavedDecorHeight restores it on SW_RESTORE/SW_SHOWNORMAL. }
    Fullscreen: Boolean;
    SavedDecorHeight: LongInt;
    MinBtnRect, MaxBtnRect, CloseBtnRect: TRect;
    ParentWI: TDRMWindowInfo;
    PendingDraw: Boolean;
    ShouldClose: Boolean;
    Visible: Boolean;
    constructor Create; override;
  end;

  TDRMTimer = class
  public
    Fd: cint;
    IntervalMs: LongInt;
    Func: TDRMTimerCallback;
    constructor Create(AFd: cint; AIntervalMs: LongInt; AFunc: TDRMTimerCallback);
    destructor Destroy; override;
  end;

function DRMTimerfdCreate(ClockId, Flags: cint): cint;
function DRMTimerfdSettime(Fd, Flags: cint;
  const NewSpec: TDRMTimerSpec; OldSpec: Pointer): cint;

{ Optional frame dump for diagnostics: when the environment variable
  DRMKMS_DUMP holds a path prefix, the first frames are written as P6 PPM
  files (prefix-1.ppm ...).  Off by default and free when unset. }
function DRMDumpEnabled: Boolean;
procedure DRMDumpFrame(FirstLine: PByte; LineStride, AWidth, AHeight: Integer);

{ Number of extra composition passes still owed to a runtime palette/style
  switch. A switch invalidates the cached control images, but the first pass
  composites them before LCL has rebuilt them, so the old faces stay on
  screen until the widgetset paints once more. }
var
  DRExtraComposePasses: Integer;

implementation

constructor TDRMWindowInfo.Create;
begin
  inherited Create;
  DecorHeight := DRM_CSD_HEIGHT;
  MenuHeight := 0;
  HoverMenuIndex := -1;
  Visible := False;
  Minimized := False;
end;

function DRMTimerfdCreate(ClockId, Flags: cint): cint;
begin
  Result := cint(do_syscall(syscall_nr_timerfd_create,
    TSysParam(ClockId), TSysParam(Flags)));
end;

var
  DRMDumpPrefix: string;
  DRMDumpPrefixRead: Boolean = False;
  DRMDumpCount: Integer = 0;
  DRMDumpLimit: Integer = 0;
  DRMDumpLimitRead: Boolean = False;

function DRMDumpPrefixValue: string;
begin
  if not DRMDumpPrefixRead then
  begin
    DRMDumpPrefix := GetEnvironmentVariable('DRMKMS_DUMP');
    DRMDumpPrefixRead := True;
  end;
  Result := DRMDumpPrefix;
end;

{ Number of frames to capture.  The six frames of a plain start-up are
  enough for geometry/colour problems, but input tests need frames from
  later, so DRMKMS_DUMP_FRAMES=N keeps capturing and the six file names are
  reused round-robin: what stays on disk is always the most recent window
  of frames. }
function DRMDumpLimitValue: Integer;
begin
  if not DRMDumpLimitRead then
  begin
    DRMDumpLimit := StrToIntDef(GetEnvironmentVariable('DRMKMS_DUMP_FRAMES'), 6);
    if DRMDumpLimit < 1 then DRMDumpLimit := 6;
    DRMDumpLimitRead := True;
  end;
  Result := DRMDumpLimit;
end;

function DRMDumpEnabled: Boolean;
begin
  Result := (DRMDumpPrefixValue <> '') and (DRMDumpCount < DRMDumpLimitValue);
end;

procedure DRMDumpFrame(FirstLine: PByte; LineStride, AWidth, AHeight: Integer);
var
  F: TFileStream;
  Hdr: AnsiString;
  Buf: array of Byte;
  Row, Src: PByte;
  X, Y: Integer;
  Slot: Integer;
begin
  if not DRMDumpEnabled then Exit;
  if (FirstLine = nil) or (AWidth <= 0) or (AHeight <= 0) then Exit;
  Inc(DRMDumpCount);
  Slot := ((DRMDumpCount - 1) mod 6) + 1;
  F := TFileStream.Create(Format('%s-%d.ppm', [DRMDumpPrefixValue, Slot]),
    fmCreate);
  try
    Hdr := AnsiString(Format('P6'#10'%d %d'#10'255'#10, [AWidth, AHeight]));
    F.WriteBuffer(Hdr[1], Length(Hdr));
    SetLength(Buf, AWidth * 3);
    for Y := 0 to AHeight - 1 do
    begin
      Row := PByte(PtrUInt(FirstLine) + PtrUInt(Y) * PtrUInt(LineStride));
      for X := 0 to AWidth - 1 do
      begin
        Src := Row + X * 4;
        Buf[X * 3] := Src[2];
        Buf[X * 3 + 1] := Src[1];
        Buf[X * 3 + 2] := Src[0];
      end;
      F.WriteBuffer(Buf[0], AWidth * 3);
    end;
  finally
    F.Free;
  end;
  WriteLn(StdErr, 'DRM dump: ', DRMDumpPrefixValue, '-', DRMDumpCount, '.ppm ',
    AWidth, 'x', AHeight, ' stride=', LineStride);
end;

function DRMTimerfdSettime(Fd, Flags: cint;
  const NewSpec: TDRMTimerSpec; OldSpec: Pointer): cint;
begin
  Result := cint(do_syscall(syscall_nr_timerfd_settime,
    TSysParam(Fd), TSysParam(Flags),
    TSysParam(@NewSpec), TSysParam(OldSpec)));
end;

constructor TDRMTimer.Create(AFd: cint; AIntervalMs: LongInt;
  AFunc: TDRMTimerCallback);
begin
  inherited Create;
  Fd := AFd;
  IntervalMs := AIntervalMs;
  Func := AFunc;
end;

destructor TDRMTimer.Destroy;
begin
  if Fd >= 0 then FpClose(Fd);
  inherited Destroy;
end;

end.
