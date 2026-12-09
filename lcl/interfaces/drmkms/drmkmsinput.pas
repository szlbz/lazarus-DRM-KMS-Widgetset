{ Local modifications by Qiufeng, DRM/KMS Widgetset Maintainer (QQ: 315795176),
  2026-12-01. Upstream original copyright stays with its respective authors.
  See docs/04-Source-Provenance-and-Acknowledgment.md. }
unit drmkmsinput;

{ Raw evdev input for the drmkms widgetset.

  No libinput, no udev, no XKB: devices are opened from /dev/input/event*
  and input_event records are decoded directly.  Key codes are the Linux
  evdev codes, which the widgetset maps to LCL VK_* values. }

{$mode objfpc}{$H+}
{$packrecords c}

interface

uses
  SysUtils, Classes, ctypes, BaseUnix, Unix, Linux, Syscall;

const
  EV_SYN = $00;
  EV_KEY = $01;
  EV_REL = $02;
  EV_ABS = $03;

  REL_X = $00;
  REL_Y = $01;
  REL_WHEEL = $08;
  REL_HWHEEL = $06;

  ABS_X = $00;
  ABS_Y = $01;

  BTN_LEFT = $110;
  BTN_RIGHT = $111;
  BTN_MIDDLE = $112;

  SYN_REPORT = $00;

  { _IOR('E', 0x40 + axis, struct input_absinfo) }
  EVIOCGABS_BASE = cuint32($80000000) or cuint32(24 shl 16) or
                   (cuint32(Ord('E')) shl 8) or cuint32($40);

type
  TDRMTimeVal = record
    Sec, USec: clong;
  end;

  TInputEventRaw = record
    Time: TDRMTimeVal;
    EvType, Code: cuint16;
    Value: cint32;
  end;

  TDRMInputKind = (ikKey, ikRel, ikAbs);

  TDRMInputEvent = record
    Kind: TDRMInputKind;
    Code: LongWord;
    Value: LongInt;
  end;

  TDRMAbsInfo = record
    Value, Minimum, Maximum, Fuzz, Flat, Resolution: cint32;
  end;

  TDRMInputDevice = class
  public
    Fd: cint;
    Path: string;
    HasAbsX, HasAbsY: Boolean;
    AbsMinX, AbsMaxX, AbsMinY, AbsMaxY: LongInt;
    constructor Create(const APath: string; AFd: cint);
    destructor Destroy; override;
    procedure ReadAbsInfo;
  end;

  TDRMInputQueue = class
  private
    FItems: array of TDRMInputEvent;
    FHead: Integer;
  public
    procedure Clear;
    procedure Add(Kind: TDRMInputKind; Code: LongWord; Value: LongInt);
    function Get(out E: TDRMInputEvent): Boolean;
    function Count: Integer;
  end;

var
  DRMInputDevices: TFPList = nil;   { TDRMInputDevice }
  DRMInputQueue: TDRMInputQueue = nil;
  DRMInputRestricted: Boolean = False;
  DRMInputLastScan: QWord = 0;
  DRMPointerX: LongInt = 0;
  DRMPointerY: LongInt = 0;
  DRMDebugFirstRel: Boolean = False;
  DRMDebugFirstBtn: Boolean = False;
  { DRMKMS_INPUT_LOG=1 traces every key event as it leaves the kernel, which
    separates "the key never arrived" from "the handler swallowed it". }
  DRMDebugKeys: Boolean = False;
  DRMDebugClickSeen: Boolean = False;
  DRMLastPointerX: LongInt = -1;
  DRMLastPointerY: LongInt = -1;

procedure DRMInputInitialise(AScreenWidth, AScreenHeight: LongInt);
procedure DRMInputFinalise;
procedure DRMInputReadAll;
{ Re-scans /dev/input once a second: devices plugged in after start-up are
  opened, vanished ones are dropped.  Without this a keyboard or mouse
  connected later stays dead until the application is restarted. }
procedure DRMInputRescan;
function DRMInputFdCount: Integer;
procedure DRMInputGetFds(var Fds: array of cint; var Count: Integer);

implementation

var
  DRMScreenWidth: LongInt = 1280;
  DRMScreenHeight: LongInt = 800;

function DRMInputIoctl(Fd: cint; Request: cuint32; Data: Pointer): cint; inline;
begin
  Result := cint(do_syscall(syscall_nr_ioctl, TSysParam(Fd),
    TSysParam(Request), TSysParam(Data)));
end;

{ EVIOCGRAB = _IOW('E', 0x90, int): exclusively grab the device.  While held,
  the kernel routes the events only to this fd and NOT to the tty layer, so
  characters typed in the application no longer leak into the shell behind
  it and appear on the command line after exit.  The grab is released
  automatically when the fd closes -- including after a crash. }
const
  EVIOCGRAB = $40044590;  { _IOC(WRITE=1, 'E', 0x90, 4) }

procedure DRMInputGrab(AFd: cint);
var
  Grab: cint;
begin
  if AFd < 0 then Exit;
  Grab := 1;
  DRMInputIoctl(AFd, EVIOCGRAB, @Grab);
end;

function DRMScaleAbs(AValue, AMin, AMax, AScreenSize: LongInt): LongInt;
var
  Range, Span: Int64;
begin
  if (AMax <= AMin) or (AScreenSize <= 0) then
  begin
    Result := AValue;
    Exit;
  end;
  Span := Int64(AMax) - Int64(AMin);
  Range := Int64(AValue) - Int64(AMin);
  Result := LongInt((Range * Int64(AScreenSize - 1)) div Span);
  if Result < 0 then Result := 0;
  if Result >= AScreenSize then Result := AScreenSize - 1;
end;

procedure TDRMInputDevice.ReadAbsInfo;
var
  AI: TDRMAbsInfo;
begin
  HasAbsX := False;
  HasAbsY := False;
  AbsMinX := 0;
  AbsMaxX := 0;
  AbsMinY := 0;
  AbsMaxY := 0;
  if Fd < 0 then Exit;
  FillChar(AI, SizeOf(AI), 0);
  if DRMInputIoctl(Fd, EVIOCGABS_BASE + ABS_X, @AI) >= 0 then
  begin
    HasAbsX := AI.Maximum > AI.Minimum;
    AbsMinX := AI.Minimum;
    AbsMaxX := AI.Maximum;
  end;
  FillChar(AI, SizeOf(AI), 0);
  if DRMInputIoctl(Fd, EVIOCGABS_BASE + ABS_Y, @AI) >= 0 then
  begin
    HasAbsY := AI.Maximum > AI.Minimum;
    AbsMinY := AI.Minimum;
    AbsMaxY := AI.Maximum;
  end;
end;

constructor TDRMInputDevice.Create(const APath: string; AFd: cint);
begin
  inherited Create;
  Path := APath;
  Fd := AFd;
  { Take the device away from the tty layer: without the grab every key
    press reaches both this backend and the console input queue, so text
    typed inside the application shows up in the shell after it exits. }
  DRMInputGrab(Fd);
  ReadAbsInfo;
end;

destructor TDRMInputDevice.Destroy;
var
  Ungrab: cint;
begin
  if Fd >= 0 then
  begin
    { Explicit release for tidiness; the kernel also drops the grab when
      the descriptor closes. }
    Ungrab := 0;
    DRMInputIoctl(Fd, EVIOCGRAB, @Ungrab);
    FpClose(Fd);
  end;
  inherited Destroy;
end;

procedure TDRMInputQueue.Clear;
begin
  SetLength(FItems, 0);
  FHead := 0;
end;

procedure TDRMInputQueue.Add(Kind: TDRMInputKind; Code: LongWord; Value: LongInt);
var
  N: Integer;
begin
  N := Length(FItems);
  SetLength(FItems, N + 1);
  FItems[N].Kind := Kind;
  FItems[N].Code := Code;
  FItems[N].Value := Value;
end;

function TDRMInputQueue.Get(out E: TDRMInputEvent): Boolean;
begin
  Result := FHead < Length(FItems);
  if not Result then Exit;
  E := FItems[FHead];
  Inc(FHead);
  if FHead >= Length(FItems) then Clear;
end;

function TDRMInputQueue.Count: Integer;
begin
  Result := Length(FItems) - FHead;
end;

procedure DRMInputInitialise(AScreenWidth, AScreenHeight: LongInt);
var
  SearchRec: TSearchRec;
  Path, Only: string;
  Fd: cint;
begin
  DRMInputFinalise;
  DRMDebugKeys := GetEnvironmentVariable('DRMKMS_INPUT_LOG') <> '';
  DRMInputDevices := TFPList.Create;
  DRMInputQueue := TDRMInputQueue.Create;
  DRMScreenWidth := AScreenWidth;
  DRMScreenHeight := AScreenHeight;
  DRMPointerX := AScreenWidth div 2;
  DRMPointerY := AScreenHeight div 2;

  { DRMKMS_INPUT=/dev/input/eventN restricts the backend to a single device.
    Machines whose firmware emits stray key events (and scripted input
    tests, which have to ignore everything but their own uinput keyboard)
    can then pin the source. }
  Only := GetEnvironmentVariable('DRMKMS_INPUT');
  if Only <> '' then
  begin
    DRMInputRestricted := True;
    Fd := FpOpen(Only, O_RDONLY or O_NONBLOCK or $80000);
    if Fd >= 0 then
      DRMInputDevices.Add(TDRMInputDevice.Create(Only, Fd));
    WriteLn(StdErr, 'DRM input: restricted to ', Only, ' (',
      DRMInputDevices.Count, ' device)');
    Exit;
  end;
  DRMInputRestricted := False;

  if FindFirst('/dev/input/event*', faAnyFile, SearchRec) = 0 then
  try
    repeat
      Path := '/dev/input/' + SearchRec.Name;
      Fd := FpOpen(Path, O_RDONLY or O_NONBLOCK or $80000);
      if Fd >= 0 then
        DRMInputDevices.Add(TDRMInputDevice.Create(Path, Fd));
    until FindNext(SearchRec) <> 0;
  finally
    FindClose(SearchRec);
  end;
  WriteLn(StdErr, 'DRM input: opened ', DRMInputDevices.Count,
    ' evdev devices');
end;

procedure DRMInputFinalise;
var
  I: Integer;
begin
  DRMInputRestricted := False;
  DRMInputLastScan := 0;
  if DRMInputDevices <> nil then
  begin
    for I := 0 to DRMInputDevices.Count - 1 do
      TObject(DRMInputDevices[I]).Free;
    FreeAndNil(DRMInputDevices);
  end;
  FreeAndNil(DRMInputQueue);
end;

const
  DRM_INPUT_RESCAN_MS = 1000;

procedure DRMInputRescan;
var
  SearchRec: TSearchRec;
  Path: string;
  Fd: cint;
  Now: QWord;
  I: Integer;
  Known: Boolean;
begin
  if (DRMInputDevices = nil) or DRMInputRestricted then Exit;
  Now := GetTickCount64;
  if Now - DRMInputLastScan < DRM_INPUT_RESCAN_MS then Exit;
  DRMInputLastScan := Now;

  { Unplugged devices leave no node behind; drop them so the poll set and the
    device list stay in step.  Walking backwards allows in-place deletion. }
  for I := DRMInputDevices.Count - 1 downto 0 do
    if not FileExists(TDRMInputDevice(DRMInputDevices[I]).Path) then
    begin
      WriteLn(StdErr, 'DRM input: removed ',
        TDRMInputDevice(DRMInputDevices[I]).Path);
      TObject(DRMInputDevices[I]).Free;
      DRMInputDevices.Delete(I);
    end;

  { Devices that appeared after start-up (USB hot-plug, uinput tests). }
  if FindFirst('/dev/input/event*', faAnyFile, SearchRec) = 0 then
  try
    repeat
      Path := '/dev/input/' + SearchRec.Name;
      Known := False;
      for I := 0 to DRMInputDevices.Count - 1 do
        if TDRMInputDevice(DRMInputDevices[I]).Path = Path then
        begin
          Known := True;
          Break;
        end;
      if Known then Continue;
      Fd := FpOpen(Path, O_RDONLY or O_NONBLOCK or $80000);
      if Fd >= 0 then
      begin
        DRMInputDevices.Add(TDRMInputDevice.Create(Path, Fd));
        WriteLn(StdErr, 'DRM input: hotplug ', Path);
      end;
    until FindNext(SearchRec) <> 0;
  finally
    FindClose(SearchRec);
  end;
end;

procedure DRMInputReadAll;
var
  Buf: array[0..63] of TInputEventRaw;
  N, I: ssize_t;
  J: Integer;
  E: TInputEventRaw;
  Dev: TDRMInputDevice;
  Scaled: LongInt;
begin
  if (DRMInputDevices = nil) or (DRMInputQueue = nil) then Exit;
  for J := 0 to DRMInputDevices.Count - 1 do
  begin
    Dev := TDRMInputDevice(DRMInputDevices[J]);
    repeat
      N := FpRead(TDRMInputDevice(DRMInputDevices[J]).Fd, Buf, SizeOf(Buf));
      if N <= 0 then Break;
      I := 0;
      while (I + SizeOf(TInputEventRaw)) <= N do
      begin
        E := Buf[I div SizeOf(TInputEventRaw)];
        if (not DRMDebugFirstRel) and (E.EvType = EV_REL) and
           ((E.Code = REL_X) or (E.Code = REL_Y)) then
        begin
          DRMDebugFirstRel := True;
          WriteLn(StdErr, 'DRM input: first REL code=', E.Code,
            ' value=', E.Value, ' device=', TDRMInputDevice(DRMInputDevices[J]).Path);
        end;
        if (not DRMDebugFirstBtn) and (E.EvType = EV_KEY) and
           (E.Code = BTN_LEFT) then
        begin
          DRMDebugFirstBtn := True;
          WriteLn(StdErr, 'DRM input: first BTN_LEFT value=', E.Value,
            ' device=', TDRMInputDevice(DRMInputDevices[J]).Path);
        end;
        if DRMDebugKeys and (E.EvType = EV_KEY) then
          WriteLn(StdErr, 'DRM input: key code=', E.Code, ' value=', E.Value,
            ' device=', TDRMInputDevice(DRMInputDevices[J]).Path);
        case E.EvType of
          EV_KEY: DRMInputQueue.Add(ikKey, E.Code, E.Value);
          EV_REL:
            begin
              DRMInputQueue.Add(ikRel, E.Code, E.Value);
              case E.Code of
                REL_X: Inc(DRMPointerX, E.Value);
                REL_Y: Inc(DRMPointerY, E.Value);
              end;
            end;
          EV_ABS:
            begin
              DRMInputQueue.Add(ikAbs, E.Code, E.Value);
              case E.Code of
                ABS_X:
                  begin
                    Scaled := E.Value;
                    if Dev.HasAbsX then
                      Scaled := DRMScaleAbs(E.Value, Dev.AbsMinX, Dev.AbsMaxX,
                        DRMScreenWidth);
                    if DRMDebugKeys then
                      WriteLn(StdErr, 'DRM input: ABS code=', E.Code,
                        ' raw=', E.Value, ' scaled=', Scaled,
                        ' device=', Dev.Path);
                    DRMPointerX := Scaled;
                  end;
                ABS_Y:
                  begin
                    Scaled := E.Value;
                    if Dev.HasAbsY then
                      Scaled := DRMScaleAbs(E.Value, Dev.AbsMinY, Dev.AbsMaxY,
                        DRMScreenHeight);
                    if DRMDebugKeys then
                      WriteLn(StdErr, 'DRM input: ABS code=', E.Code,
                        ' raw=', E.Value, ' scaled=', Scaled,
                        ' device=', Dev.Path);
                    DRMPointerY := Scaled;
                  end;
              end;
            end;
        end;
        Inc(I, SizeOf(TInputEventRaw));
      end;
    until N < SizeOf(TInputEventRaw);
  end;
  if DRMPointerX < 0 then DRMPointerX := 0;
  if DRMPointerY < 0 then DRMPointerY := 0;
end;

function DRMInputFdCount: Integer;
begin
  if DRMInputDevices = nil then Result := 0
  else Result := DRMInputDevices.Count;
end;

procedure DRMInputGetFds(var Fds: array of cint; var Count: Integer);
var
  I: Integer;
begin
  if DRMInputDevices = nil then Exit;
  for I := 0 to DRMInputDevices.Count - 1 do
  begin
    if Count >= Length(Fds) then Break;
    Fds[Count] := TDRMInputDevice(DRMInputDevices[I]).Fd;
    Inc(Count);
  end;
end;

end.
