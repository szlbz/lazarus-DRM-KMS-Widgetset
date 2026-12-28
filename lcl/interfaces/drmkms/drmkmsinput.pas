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

  { Multi-touch axes (linux/input-event-codes.h).  Capacitive panels such
    as the Waveshare DSI touch screens report contact data through these
    (protocol B: slot + tracking id; protocol A: position only). }
  ABS_MT_SLOT = $2F;
  ABS_MT_POSITION_X = $35;
  ABS_MT_POSITION_Y = $36;
  ABS_MT_TRACKING_ID = $39;

  SYN_MT_REPORT = $02;

  BTN_TOUCH = $14A;
  BTN_LEFT = $110;
  BTN_RIGHT = $111;
  BTN_MIDDLE = $112;

  SYN_REPORT = $00;

  { EVIOCGPROP(len) = _IOR('E', 0x09, len): input device properties.
    INPUT_PROP_DIRECT marks direct-input panels (touchscreens, digitizers)
    whose coordinates map to the screen; such a device must never enable
    a software cursor even if it also advertises BTN_LEFT or REL_X/Y. }
  INPUT_PROP_DIRECT = $01;
  EVIOCGPROP_NR = $09;

  { Maximum simultaneous contacts tracked for a touchscreen.  Kernel
    touchscreens use up to 10; 16 leaves headroom without growing the
    per-device state noticeably. }
  DRM_MAX_TOUCH_SLOTS = 16;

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
    { Touch-synthesised pointer/button events carry the screen coordinate
      they were produced at.  A read batch can hold several touch frames,
      and DRMPointerX/Y already reflects the last one by the time the queue
      is drained, so without these fields a tap would click at the wrong
      spot.  Mouse/key events leave HasXY False. }
    HasXY: Boolean;
    X, Y: LongInt;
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
    HasMTPosX, HasMTPosY: Boolean;
    MTMinX, MTMaxX, MTMinY, MTMaxY: LongInt;
    HasBtnTouch: Boolean;
    { A mouse (or touchpad / absolute pointing device) rather than a
      touchscreen.  The software cursor is only drawn while one of these is
      attached, so a touch-only panel has no arrow stuck on screen. }
    IsMouse: Boolean;
    HasPropDirect: Boolean;
    HasMouseBtn: Boolean;
    { MultiTouch: the device reports ABS_MT_POSITION_X/Y; UsesSlotTracking:
      protocol B with ABS_MT_TRACKING_ID; TouchCapable: this device is
      driven through the touch state machine instead of the plain ABS
      pointer path. }
    MultiTouch, UsesSlotTracking, TouchCapable: Boolean;
    { Touch frame state, updated by DRMInputReadAll as raw events arrive
      and evaluated once per SYN_REPORT. }
    CurSlot: Integer;
    PrimarySlot: Integer;
    SlotActive, SlotHasX, SlotHasY: array[0..DRM_MAX_TOUCH_SLOTS - 1] of Boolean;
    SlotX, SlotY: array[0..DRM_MAX_TOUCH_SLOTS - 1] of LongInt;
    BtnTouchDown: Boolean;
    FrameMTXValid, FrameMTYValid: Boolean;
    FrameMTX, FrameMTY: LongInt;
    AbsCurX, AbsCurY: LongInt;
    AbsCurHasX, AbsCurHasY: Boolean;
    TouchDown: Boolean;
    LastTouchX, LastTouchY: LongInt;
    LastEmittedX, LastEmittedY: LongInt;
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
    procedure Add(Kind: TDRMInputKind; Code: LongWord; Value: LongInt;
      AHasXY: Boolean = False; AX: LongInt = 0; AY: LongInt = 0);
    function Get(out E: TDRMInputEvent): Boolean;
    function NextIsPointerRel: Boolean;
    function Count: Integer;
  end;

var
  DRMInputDevices: TFPList = nil;   { TDRMInputDevice }
  DRMInputQueue: TDRMInputQueue = nil;
  DRMInputRestricted: Boolean = False;
  DRMInputLastScan: QWord = 0;
  DRMPointerX: LongInt = 0;
  DRMPointerY: LongInt = 0;
  { Raw evdev REL counts are 1:1 with pixels, which feels about half as fast
    as a desktop Xorg pointer that applies acceleration.  Scale pointer
    movement by DRMMouseScale (DRMKMS_MOUSE_SCALE, default 2, 1..8); wheel
    events are never scaled. }
  DRMMouseScale: LongInt = 2;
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
function DRMInputHasMouse: Boolean;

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

{ EVIOCGBIT(ev, len) = _IOC(_IOC_READ, 'E', 0x20 + ev, len).  Used to tell
  a real touchscreen from a plain absolute pointer (e.g. VMware's VMMouse):
  only devices advertising BTN_TOUCH or ABS_MT_POSITION_* take the touch
  path. }
function DRMInputEvdevHasBitNr(Fd: cint; Nr, Bit: LongWord): Boolean;
var
  Bits: array[0..63] of Byte;
  Req: cuint32;
  N: cint;
begin
  Result := False;
  if Fd < 0 then Exit;
  if (Bit shr 3) >= SizeOf(Bits) then Exit;
  FillChar(Bits, SizeOf(Bits), 0);
  Req := cuint32($80000000) or cuint32(SizeOf(Bits) shl 16) or
         (cuint32(Ord('E')) shl 8) or Nr;
  N := DRMInputIoctl(Fd, Req, @Bits);
  if N < 0 then Exit;
  Result := (Bits[Bit shr 3] and (1 shl (Bit and 7))) <> 0;
end;

function DRMInputEvdevHasBit(Fd: cint; EvType, Bit: LongWord): Boolean; inline;
begin
  Result := DRMInputEvdevHasBitNr(Fd, $20 + EvType, Bit);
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
  HasMTPosX := False;
  HasMTPosY := False;
  MTMinX := 0;
  MTMaxX := 0;
  MTMinY := 0;
  MTMaxY := 0;
  HasBtnTouch := False;
  IsMouse := False;
  HasMouseBtn := False;
  HasPropDirect := False;
  MultiTouch := False;
  UsesSlotTracking := False;
  TouchCapable := False;
  CurSlot := 0;
  PrimarySlot := -1;
  BtnTouchDown := False;
  FrameMTXValid := False;
  FrameMTYValid := False;
  FrameMTX := 0;
  FrameMTY := 0;
  AbsCurX := 0;
  AbsCurY := 0;
  AbsCurHasX := False;
  AbsCurHasY := False;
  TouchDown := False;
  LastTouchX := 0;
  LastTouchY := 0;
  LastEmittedX := -1;
  LastEmittedY := -1;
  FillChar(SlotActive, SizeOf(SlotActive), 0);
  FillChar(SlotHasX, SizeOf(SlotHasX), 0);
  FillChar(SlotHasY, SizeOf(SlotHasY), 0);
  FillChar(SlotX, SizeOf(SlotX), 0);
  FillChar(SlotY, SizeOf(SlotY), 0);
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

  { Multi-touch panels (Goodix / FT5x06 etc. on DSI panels) expose the
    MT axes even when ABS_X/ABS_Y are absent or only carry single-touch
    legacy values. }
  HasMTPosX := DRMInputEvdevHasBit(Fd, EV_ABS, ABS_MT_POSITION_X);
  HasMTPosY := DRMInputEvdevHasBit(Fd, EV_ABS, ABS_MT_POSITION_Y);
  if HasMTPosX then
  begin
    FillChar(AI, SizeOf(AI), 0);
    if DRMInputIoctl(Fd, EVIOCGABS_BASE + ABS_MT_POSITION_X, @AI) >= 0 then
    begin
      MTMinX := AI.Minimum;
      MTMaxX := AI.Maximum;
    end
    else
      HasMTPosX := False;
  end;
  if HasMTPosY then
  begin
    FillChar(AI, SizeOf(AI), 0);
    if DRMInputIoctl(Fd, EVIOCGABS_BASE + ABS_MT_POSITION_Y, @AI) >= 0 then
    begin
      MTMinY := AI.Minimum;
      MTMaxY := AI.Maximum;
    end
    else
      HasMTPosY := False;
  end;
  HasBtnTouch := DRMInputEvdevHasBit(Fd, EV_KEY, BTN_TOUCH);
  HasPropDirect := DRMInputEvdevHasBitNr(Fd, EVIOCGPROP_NR, INPUT_PROP_DIRECT);
  MultiTouch := HasMTPosX and HasMTPosY;
  UsesSlotTracking := MultiTouch and
    DRMInputEvdevHasBit(Fd, EV_ABS, ABS_MT_TRACKING_ID);
  HasMouseBtn :=
    DRMInputEvdevHasBit(Fd, EV_KEY, BTN_LEFT) or
    DRMInputEvdevHasBit(Fd, EV_KEY, BTN_RIGHT) or
    DRMInputEvdevHasBit(Fd, EV_KEY, BTN_MIDDLE);
  TouchCapable := MultiTouch or HasBtnTouch;
  { Mouse-class device: relative pointer (USB mouse, touchpad) or an
    absolute pointer that is not a touch panel (e.g. VMMouse).  Must
    advertise at least one mouse button: HDMI-CEC receivers (vc4-hdmi)
    declare REL_X/REL_Y without any BTN_MOUSE key and must not count as
    a mouse.  Excluded as well:
    (a) TouchCapable devices (BTN_TOUCH / MT axes), and
    (b) INPUT_PROP_DIRECT devices (kernel-declared direct-input panels)
        even when the driver also advertises BTN_LEFT or REL_X/Y for
        legacy pointer emulation.  Touchpads set INPUT_PROP_POINTER
        instead, so they still count as mouse devices. }
  IsMouse :=
    (not HasPropDirect) and (not TouchCapable) and HasMouseBtn and
    ((DRMInputEvdevHasBit(Fd, EV_REL, REL_X) and
      DRMInputEvdevHasBit(Fd, EV_REL, REL_Y))
     or (HasAbsX and HasAbsY));
  if TouchCapable then
    WriteLn(StdErr, 'DRM input: touch device ', Path, ' MT=', MultiTouch,
      ' slotTracking=', UsesSlotTracking, ' btnTouch=', HasBtnTouch,
      ' direct=', HasPropDirect,
      ' MT=', MTMinX, '..', MTMaxX, 'x', MTMinY, '..', MTMaxY)
  else if IsMouse then
    WriteLn(StdErr, 'DRM input: mouse device ', Path)
  else if HasPropDirect then
    WriteLn(StdErr, 'DRM input: direct-input device (no cursor) ', Path)
  else if (not HasMouseBtn) and
    DRMInputEvdevHasBit(Fd, EV_REL, REL_X) and
    DRMInputEvdevHasBit(Fd, EV_REL, REL_Y) then
    WriteLn(StdErr, 'DRM input: relative device without mouse button (ignored) ', Path);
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

procedure TDRMInputQueue.Add(Kind: TDRMInputKind; Code: LongWord; Value: LongInt;
  AHasXY: Boolean; AX: LongInt; AY: LongInt);
var
  N: Integer;
begin
  N := Length(FItems);
  SetLength(FItems, N + 1);
  FItems[N].Kind := Kind;
  FItems[N].Code := Code;
  FItems[N].Value := Value;
  FItems[N].HasXY := AHasXY;
  FItems[N].X := AX;
  FItems[N].Y := AY;
end;

function TDRMInputQueue.Get(out E: TDRMInputEvent): Boolean;
begin
  Result := FHead < Length(FItems);
  if not Result then Exit;
  E := FItems[FHead];
  Inc(FHead);
  if FHead >= Length(FItems) then Clear;
end;

function TDRMInputQueue.NextIsPointerRel: Boolean;
begin
  Result := (FHead < Length(FItems)) and
    (FItems[FHead].Kind = ikRel) and
    (FItems[FHead].Code <> REL_WHEEL) and
    (FItems[FHead].Code <> REL_HWHEEL);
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
  DRMMouseScale := StrToIntDef(GetEnvironmentVariable('DRMKMS_MOUSE_SCALE'), 2);
  if DRMMouseScale < 1 then DRMMouseScale := 1;
  if DRMMouseScale > 8 then DRMMouseScale := 8;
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

{ Evaluate one touch frame at SYN_REPORT and turn the primary contact into
  the same pointer movement / BTN_LEFT events a mouse produces, so every
  existing click, drag and hit-test path works unchanged. }
procedure DRMInputTouchFrame(Dev: TDRMInputDevice);
var
  DesiredDown, HasPos: Boolean;
  RawX, RawY, SX, SY: LongInt;
  I: Integer;
begin
  DesiredDown := False;
  HasPos := False;
  RawX := 0;
  RawY := 0;

  if Dev.UsesSlotTracking then
  begin
    { Protocol B: tracking ids mark which slots hold a contact.  If the
      current primary lifted while another finger is still down, promote
      the lowest remaining active slot instead of waiting for a new id. }
    if Dev.PrimarySlot < 0 then
      for I := 0 to DRM_MAX_TOUCH_SLOTS - 1 do
        if Dev.SlotActive[I] then
        begin
          Dev.PrimarySlot := I;
          Break;
        end;
    if (Dev.PrimarySlot >= 0) and Dev.SlotHasX[Dev.PrimarySlot] and
       Dev.SlotHasY[Dev.PrimarySlot] then
    begin
      DesiredDown := True;
      RawX := Dev.SlotX[Dev.PrimarySlot];
      RawY := Dev.SlotY[Dev.PrimarySlot];
      HasPos := True;
    end;
  end
  else if Dev.MultiTouch then
  begin
    { Protocol A (or a single-slot MT driver): contact state comes from
      BTN_TOUCH, coordinates from the first contact of the frame. }
    DesiredDown := Dev.BtnTouchDown;
    if Dev.FrameMTXValid and Dev.FrameMTYValid then
    begin
      RawX := Dev.FrameMTX;
      RawY := Dev.FrameMTY;
      HasPos := True;
    end;
    Dev.FrameMTXValid := False;
    Dev.FrameMTYValid := False;
  end
  else
  begin
    { Single-touch panel: ABS_X/ABS_Y plus BTN_TOUCH. }
    DesiredDown := Dev.BtnTouchDown;
    if Dev.AbsCurHasX and Dev.AbsCurHasY then
    begin
      RawX := Dev.AbsCurX;
      RawY := Dev.AbsCurY;
      HasPos := True;
    end;
  end;

  if HasPos then
  begin
    if Dev.MultiTouch then
    begin
      SX := DRMScaleAbs(RawX, Dev.MTMinX, Dev.MTMaxX, DRMScreenWidth);
      SY := DRMScaleAbs(RawY, Dev.MTMinY, Dev.MTMaxY, DRMScreenHeight);
    end
    else
    begin
      SX := DRMScaleAbs(RawX, Dev.AbsMinX, Dev.AbsMaxX, DRMScreenWidth);
      SY := DRMScaleAbs(RawY, Dev.AbsMinY, Dev.AbsMaxY, DRMScreenHeight);
    end;
    Dev.LastTouchX := SX;
    Dev.LastTouchY := SY;
  end;

  if DesiredDown then
  begin
    if HasPos then
    begin
      DRMPointerX := SX;
      DRMPointerY := SY;
      if (not Dev.TouchDown) or (Dev.LastEmittedX <> SX) or
         (Dev.LastEmittedY <> SY) then
      begin
        DRMInputQueue.Add(ikAbs, 0, 0, True, SX, SY);
        Dev.LastEmittedX := SX;
        Dev.LastEmittedY := SY;
      end;
      if not Dev.TouchDown then
      begin
        Dev.TouchDown := True;
        DRMInputQueue.Add(ikKey, BTN_LEFT, 1, True, SX, SY);
      end;
    end;
  end
  else if Dev.TouchDown then
  begin
    Dev.TouchDown := False;
    DRMInputQueue.Add(ikKey, BTN_LEFT, 0, True,
      Dev.LastTouchX, Dev.LastTouchY);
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
      N := FpRead(Dev.Fd, Buf, SizeOf(Buf));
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
            ' value=', E.Value, ' device=', Dev.Path);
        end;
        if (not DRMDebugFirstBtn) and (E.EvType = EV_KEY) and
           (E.Code = BTN_LEFT) then
        begin
          DRMDebugFirstBtn := True;
          WriteLn(StdErr, 'DRM input: first BTN_LEFT value=', E.Value,
            ' device=', Dev.Path);
        end;
        if DRMDebugKeys and (E.EvType = EV_KEY) then
          WriteLn(StdErr, 'DRM input: key code=', E.Code, ' value=', E.Value,
            ' device=', Dev.Path);
        case E.EvType of
          EV_SYN:
            if (E.Code = SYN_REPORT) and Dev.TouchCapable then
              DRMInputTouchFrame(Dev);
          EV_KEY:
            { BTN_TOUCH is the contact state of single-touch/protocol A
              panels, not a keyboard key.  Protocol B panels are driven by
              ABS_MT_TRACKING_ID instead.  Either way it must not reach the
              key mapper. }
            if E.Code = BTN_TOUCH then
              Dev.BtnTouchDown := E.Value <> 0
            else
              DRMInputQueue.Add(ikKey, E.Code, E.Value);
          EV_REL:
            begin
              Scaled := E.Value;
              if (E.Code = REL_X) or (E.Code = REL_Y) then
                Scaled := Scaled * DRMMouseScale;
              DRMInputQueue.Add(ikRel, E.Code, Scaled);
              case E.Code of
                REL_X: Inc(DRMPointerX, Scaled);
                REL_Y: Inc(DRMPointerY, Scaled);
              end;
            end;
          EV_ABS:
            if Dev.MultiTouch then
            begin
              case E.Code of
                ABS_MT_SLOT:
                  if (E.Value >= 0) and (E.Value < DRM_MAX_TOUCH_SLOTS) then
                    Dev.CurSlot := E.Value;
                ABS_MT_TRACKING_ID:
                  if Dev.UsesSlotTracking then
                  begin
                    if E.Value >= 0 then
                    begin
                      Dev.SlotActive[Dev.CurSlot] := True;
                      Dev.SlotHasX[Dev.CurSlot] := False;
                      Dev.SlotHasY[Dev.CurSlot] := False;
                      if Dev.PrimarySlot < 0 then
                        Dev.PrimarySlot := Dev.CurSlot;
                    end
                    else
                    begin
                      Dev.SlotActive[Dev.CurSlot] := False;
                      Dev.SlotHasX[Dev.CurSlot] := False;
                      Dev.SlotHasY[Dev.CurSlot] := False;
                      if Dev.PrimarySlot = Dev.CurSlot then
                        Dev.PrimarySlot := -1;
                    end;
                  end;
                ABS_MT_POSITION_X:
                  if Dev.UsesSlotTracking then
                  begin
                    Dev.SlotX[Dev.CurSlot] := E.Value;
                    Dev.SlotHasX[Dev.CurSlot] := True;
                  end
                  else if not Dev.FrameMTXValid then
                  begin
                    Dev.FrameMTX := E.Value;
                    Dev.FrameMTXValid := True;
                  end;
                ABS_MT_POSITION_Y:
                  if Dev.UsesSlotTracking then
                  begin
                    Dev.SlotY[Dev.CurSlot] := E.Value;
                    Dev.SlotHasY[Dev.CurSlot] := True;
                  end
                  else if not Dev.FrameMTYValid then
                  begin
                    Dev.FrameMTY := E.Value;
                    Dev.FrameMTYValid := True;
                  end;
              end;
            end
            else if Dev.TouchCapable then
            begin
              case E.Code of
                ABS_X:
                  begin
                    Dev.AbsCurX := E.Value;
                    Dev.AbsCurHasX := True;
                  end;
                ABS_Y:
                  begin
                    Dev.AbsCurY := E.Value;
                    Dev.AbsCurHasY := True;
                  end;
              end;
            end
            else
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

function DRMInputHasMouse: Boolean;
var
  I: Integer;
begin
  Result := False;
  if DRMInputDevices = nil then Exit;
  for I := 0 to DRMInputDevices.Count - 1 do
    if TDRMInputDevice(DRMInputDevices[I]).IsMouse then
      Exit(True);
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
