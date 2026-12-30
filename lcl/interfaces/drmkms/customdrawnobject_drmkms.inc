{%MainUnit customdrawnint.pas}
{ Local modifications by Qiufeng, DRM/KMS Widgetset Maintainer (QQ: 315795176),
  2026-12-01. Upstream original copyright stays with its respective authors.
  See docs/04-Source-Provenance-and-Acknowledgment.md. }
{ DRM/KMS backend: event loop, input dispatch, window composition. }

var
  DRMSuppressFullUntil: QWord = 0;

{ Active clip rectangle for the clipped region compose.  Only set while
  DRComposeRectsClipped redraws window chrome; the raw drawing helpers and
  the text path honour it, everything else is unclipped. }
var
  DRClipOn: Boolean = False;
  DRClipL, DRClipT, DRClipR, DRClipB: LongInt;

procedure DRClipSet(L, T, R, B: LongInt);
begin
  DRClipOn := True;
  DRClipL := L;
  DRClipT := T;
  DRClipR := R;
  DRClipB := B;
end;

procedure DRClipReset;
begin
  DRClipOn := False;
end;

const
  { A full RenderForm + screen compose costs ~120 ms on slow ARM CPUs.
    Hold off repeat full passes briefly so pointer motion always uses the
    sub-millisecond cursor path; PendingDraw stays queued for the next pass. }
  CURSOR_PRIORITY_MS = 200;

{ Optional profiling (set DRMKMS_PROF=1): accumulates microseconds spent in
  each stage of input, rendering and composition and prints a summary every
  two seconds to stderr.  Off by default; the check is a branch. }
var
  DRProfInited: Boolean = False;
  DRProfEnabled: Boolean = False;
  DRProfLast: QWord = 0;
  DRProfInUs, DRProfFullUs, DRProfDirtyUs, DRProfComposeUs,
  DRProfSnapUs, DRProfPresentUs, DRProfCursorUs, DRProfPartUs,
  DRProfRegUs: QWord;
  DRProfFullN, DRProfDirtyN, DRProfComposeN, DRProfCursorN,
  DRProfPartN, DRProfRegN: Integer;

function DRProfOn: Boolean;
begin
  if not DRProfInited then
  begin
    DRProfEnabled := GetEnvironmentVariable('DRMKMS_PROF') <> '';
    DRProfInited := True;
  end;
  Result := DRProfEnabled;
end;

function DRNowUs: QWord;
var
  TV: TTimeVal;
begin
  fpgettimeofday(@TV, nil);
  Result := QWord(TV.tv_sec) * QWord(1000000) + QWord(TV.tv_usec);
end;

procedure DRProfFlush;
var
  Now: QWord;
begin
  if not DRProfEnabled then Exit;
  Now := DRNowUs;
  if DRProfLast = 0 then
  begin
    DRProfLast := Now;
    Exit;
  end;
  if Now - DRProfLast < QWord(2000000) then Exit;
  WriteLn(StdErr, 'DRPROF ', (Now - DRProfLast) div 1000, 'ms: in=',
    DRProfInUs div 1000, ' comp=', DRProfComposeN,
    ' full=', DRProfFullN, '/', DRProfFullUs div 1000,
    ' dirty=', DRProfDirtyN, '/', DRProfDirtyUs div 1000,
    ' cmp=', DRProfComposeUs div 1000, ' snap=', DRProfSnapUs div 1000,
    ' pres=', DRProfPresentUs div 1000,
    ' cur=', DRProfCursorN, '/', DRProfCursorUs div 1000,
    ' part=', DRProfPartN, '/', DRProfPartUs div 1000,
    ' reg=', DRProfRegN, '/', DRProfRegUs div 1000);
  DRProfLast := Now;
  DRProfInUs := 0; DRProfFullUs := 0; DRProfDirtyUs := 0;
  DRProfComposeUs := 0; DRProfSnapUs := 0; DRProfPresentUs := 0;
  DRProfCursorUs := 0; DRProfPartUs := 0; DRProfRegUs := 0;
  DRProfFullN := 0; DRProfDirtyN := 0; DRProfComposeN := 0;
  DRProfCursorN := 0; DRProfPartN := 0; DRProfRegN := 0;
end;

{ ------------------------------------------------------------------
  Keyboard translation.  evdev codes are the same ones Wayland ships
  in wl_keyboard.key, so the table is intentionally shared with that
  backend; it covers the common US-QWERTY layout. }
function DREvdevToVK(Code: LongWord; NumLocked: Boolean): Word;
begin
  case Code of
    1: Result := VK_ESCAPE;
    2..10: Result := VK_1 + (Code - 2);
    11: Result := VK_0;
    12: Result := VK_OEM_MINUS;
    13: Result := VK_OEM_PLUS;
    14: Result := VK_BACK;
    15: Result := VK_TAB;
    16: Result := VK_Q;  17: Result := VK_W;  18: Result := VK_E;
    19: Result := VK_R;  20: Result := VK_T;  21: Result := VK_Y;
    22: Result := VK_U;  23: Result := VK_I;  24: Result := VK_O;
    25: Result := VK_P;
    26: Result := VK_OEM_4;
    27: Result := VK_OEM_6;
    28: Result := VK_RETURN;
    29: Result := VK_LCONTROL;
    30: Result := VK_A;  31: Result := VK_S;  32: Result := VK_D;
    33: Result := VK_F;  34: Result := VK_G;  35: Result := VK_H;
    36: Result := VK_J;  37: Result := VK_K;  38: Result := VK_L;
    39: Result := VK_OEM_1;
    40: Result := VK_OEM_7;
    41: Result := VK_OEM_3;
    42: Result := VK_LSHIFT;
    43: Result := VK_OEM_5;
    44: Result := VK_Z;  45: Result := VK_X;  46: Result := VK_C;
    47: Result := VK_V;  48: Result := VK_B;  49: Result := VK_N;
    50: Result := VK_M;
    51: Result := VK_OEM_COMMA;
    52: Result := VK_OEM_PERIOD;
    53: Result := VK_OEM_2;
    54: Result := VK_RSHIFT;
    56: Result := VK_LMENU;
    57: Result := VK_SPACE;
    58: Result := VK_CAPITAL;
    59..68: Result := VK_F1 + (Code - 59);
    87: Result := VK_F11;
    88: Result := VK_F12;
    97: Result := VK_RCONTROL;
    100: Result := VK_RMENU;
    102: Result := VK_HOME;
    103: Result := VK_UP;
    104: Result := VK_PRIOR;
    105: Result := VK_LEFT;
    106: Result := VK_RIGHT;
    107: Result := VK_END;
    108: Result := VK_DOWN;
    109: Result := VK_NEXT;
    110: Result := VK_INSERT;
    111: Result := VK_DELETE;
    125: Result := VK_LWIN;
    126: Result := VK_RWIN;
    { Numeric keypad: evdev 71..83, 96 (KP_Enter), 98 (KP_Equal). }
    71:  if NumLocked then Result := VK_NUMPAD7 else Result := VK_HOME;
    72:  if NumLocked then Result := VK_NUMPAD8 else Result := VK_UP;
    73:  if NumLocked then Result := VK_NUMPAD9 else Result := VK_PRIOR;
    74:  Result := VK_SUBTRACT;
    75:  if NumLocked then Result := VK_NUMPAD4 else Result := VK_LEFT;
    76:  if NumLocked then Result := VK_NUMPAD5 else Result := VK_CLEAR;
    77:  if NumLocked then Result := VK_NUMPAD6 else Result := VK_RIGHT;
    78:  Result := VK_ADD;
    79:  if NumLocked then Result := VK_NUMPAD1 else Result := VK_END;
    80:  if NumLocked then Result := VK_NUMPAD2 else Result := VK_DOWN;
    81:  if NumLocked then Result := VK_NUMPAD3 else Result := VK_NEXT;
    82:  if NumLocked then Result := VK_NUMPAD0 else Result := VK_INSERT;
    83:  if NumLocked then Result := VK_DECIMAL  else Result := VK_DELETE;
    96:  Result := VK_RETURN;
    98:  Result := VK_OEM_PLUS;
  else
    Result := 0;
  end;
end;

function DREvdevToChar(Code: LongWord; Shifted: Boolean): Char;
const
  Lower: array[0..127] of Char = (
    {0..15}    #0, #27, '1','2','3','4','5','6','7','8','9','0','-','=', #8, #9,
    {16..31}   'q','w','e','r','t','y','u','i','o','p','[',']', #13, #0, 'a','s',
    {32..47}   'd','f','g','h','j','k','l',';',#39, '`', #0, '\','z','x','c','v',
    {48..63}   'b','n','m',',','.','/', #0, '*', #0,' ', #0, #0, #0, #0, #0, #0,
    {64..79}   #0, #0, #0, #0, #0, #0, #0, '7','8','9','-','4','5','6','+','1',
    {80..95}   '2','3','0','.', #0, #0, #0, #0, #0, #0, #0, #0, #0, #0, #0, #0,
    {96..111}  #13, #0, '/', #0, #0, #0, #0, #0, #0, #0, #0, #0, #0, #0, #0, #0,
    {112..127} #0, #0, #0, #0, #0, #0, #0, #0, #0, #0, #0, #0, #0, #0, #0, #0
  );
  Upper: array[0..127] of Char = (
    {0..15}    #0, #27, '!','@','#','$','%','^','&','*','(',')','_','+', #8, #9,
    {16..31}   'Q','W','E','R','T','Y','U','I','O','P','{','}', #13, #0, 'A','S',
    {32..47}   'D','F','G','H','J','K','L',':','"','~', #0, '|','Z','X','C','V',
    {48..63}   'B','N','M','<','>','?', #0, '*', #0,' ', #0, #0, #0, #0, #0, #0,
    {64..79}   #0, #0, #0, #0, #0, #0, #0, '7','8','9','-','4','5','6','+','1',
    {80..95}   '2','3','0','.', #0, #0, #0, #0, #0, #0, #0, #0, #0, #0, #0, #0,
    {96..111}  #13, #0, '/', #0, #0, #0, #0, #0, #0, #0, #0, #0, #0, #0, #0, #0,
    {112..127} #0, #0, #0, #0, #0, #0, #0, #0, #0, #0, #0, #0, #0, #0, #0, #0
  );
begin
  if Code > 127 then Exit(#0);
  if Shifted then Result := Upper[Code] else Result := Lower[Code];
end;

{ Keys that still reach the LCL while the on-screen keyboard is up.

  The panel replaces the *text* keys only.  Navigation has to keep coming
  from the hardware keyboard, otherwise every caret move needs a mouse click
  and a dialog cannot be dismissed without finding the right soft key:
  Tab/Shift+Tab move the focus, arrows/Home/End/PgUp/PgDn move the caret and
  scroll, Esc cancels a composition or a modal.  The modifiers ride along so
  that Shift+Tab and Ctrl+arrows behave like they always did; they only
  update FShiftHeld/FCtrlHeld/FAltHeld, no text is produced by them.

  Codes are the Linux evdev numbers (see DREvdevToVK for the same list). }
function DRSoftPassthroughKey(Code: LongWord): Boolean;
begin
  case Code of
    1,    { KEY_ESC }
    15,   { KEY_TAB }
    102,  { KEY_HOME }
    103,  { KEY_UP }
    104,  { KEY_PAGEUP }
    105,  { KEY_LEFT }
    106,  { KEY_RIGHT }
    107,  { KEY_END }
    108,  { KEY_DOWN }
    109,  { KEY_PAGEDOWN }
    29, 97,    { KEY_LEFTCTRL / KEY_RIGHTCTRL }
    42, 54,    { KEY_LEFTSHIFT / KEY_RIGHTSHIFT }
    56, 100:   { KEY_LEFTALT / KEY_RIGHTALT }
      Result := True;
  else
    Result := False;
  end;
end;

function TCDWidgetSet.DRCurrentShiftState: TShiftState;
begin
  Result := [];
  if FShiftHeld then Include(Result, ssShift);
  if FCtrlHeld then Include(Result, ssCtrl);
  if FAltHeld then Include(Result, ssAlt);
end;

{ ------------------------------------------------------------------
  Window bookkeeping. }
procedure DRUpdatePointer;
begin
  if DRMPointerX >= DRM.Width then DRMPointerX := DRM.Width - 1;
  if DRMPointerY >= DRM.Height then DRMPointerY := DRM.Height - 1;
  if DRMPointerX < 0 then DRMPointerX := 0;
  if DRMPointerY < 0 then DRMPointerY := 0;
end;

function TCDWidgetSet.DRFindFormWindowInfo(LCLCtrl: TWinControl): TDRMWindowInfo;
var
  C: TWinControl;
  I: Integer;
  WI: TDRMWindowInfo;
begin
  Result := nil;
  C := LCLCtrl;
  while (C <> nil) and not (C is TCustomForm) do C := C.Parent;
  if (C = nil) or (FWindowList = nil) then Exit;
  for I := 0 to FWindowList.Count - 1 do
  begin
    WI := TDRMWindowInfo(FWindowList[I]);
    if (WI <> nil) and (WI.LCLForm = C) then Exit(WI);
  end;
end;

function TCDWidgetSet.DRTopMostWindow: TDRMWindowInfo;
var
  I: Integer;
  W: TDRMWindowInfo;
begin
  Result := nil;
  if FWindowList = nil then Exit;
  for I := FWindowList.Count - 1 downto 0 do
  begin
    W := TDRMWindowInfo(FWindowList[I]);
    if (W = nil) or not W.Visible or (W.LCLForm = nil) then Continue;
    if (W.LCLForm.BorderStyle = bsNone) or
       (fsModal in W.LCLForm.FormState) then
      Exit(W);
  end;
end;

function TCDWidgetSet.DRWindowAt(X, Y: LongInt): TDRMWindowInfo;
var
  I: Integer;
  WI: TDRMWindowInfo;
begin
  { A pop-up covers whatever is beneath it: hit-test it first, otherwise a
    raised owner window later in the list would swallow clicks and hover
    aimed at the still-open drop-down. }
  Result := DRPopupWindowAt(X, Y);
  if Result <> nil then Exit;
  Result := nil;
  if FWindowList = nil then Exit;
  for I := FWindowList.Count - 1 downto 0 do
  begin
    WI := TDRMWindowInfo(FWindowList[I]);
    if (WI = nil) or not WI.Visible then Continue;
    if (X >= WI.Left) and (X < WI.Left + WI.LCLForm.Width) and
       (Y >= WI.Top - WI.DecorHeight) and
       (Y < WI.Top + WI.LCLForm.Height) then
      Exit(WI);
  end;
end;

function TCDWidgetSet.DRResizeEdgesAt(WI: TDRMWindowInfo;
  X, Y: LongInt): LongWord;
var
  L, T, R, B: Boolean;
  W, H: LongInt;
begin
  Result := 0;
  if WI = nil then Exit;
  W := WI.LCLForm.Width;
  H := WI.LCLForm.Height;
  L := X < DRM_RESIZE_BORDER;
  R := X >= W - DRM_RESIZE_BORDER;
  T := Y < DRM_RESIZE_BORDER;
  B := Y >= H - DRM_RESIZE_BORDER;
  if T and L then Result := 7
  else if T and R then Result := 9
  else if B and L then Result := 1
  else if B and R then Result := 3
  else if T then Result := 8
  else if B then Result := 2
  else if L then Result := 4
  else if R then Result := 6;
end;

{ Reachability limits used by the interactive paths (drag, taskbar restore).
  DRAdjustWindow lives in another unit's implementation section, so this
  local copy keeps the two paths consistent without a cross-unit dependency.
  A window may sit partly off any edge -- off-screen pixels are clipped at
  draw time and never wrap to the other side -- but a strip must stay on
  screen so it can always be dragged back. }
const
  DR_MIN_VISIBLE_X = 80;
  DR_MIN_VISIBLE_Y = 12;

procedure DRClampWindowToScreen(WI: TDRMWindowInfo);
var
  SW, SH: LongInt;
begin
  if (WI = nil) or (WI.LCLForm = nil) or WI.Fullscreen then Exit;
  SW := CDWidgetset.ScreenBitmapWidth;
  SH := CDWidgetset.ScreenBitmapHeight;
  if (SW <= 0) or (SH <= 0) then Exit;
  if WI.Left + WI.LCLForm.Width <= DR_MIN_VISIBLE_X then
    WI.Left := DR_MIN_VISIBLE_X - WI.LCLForm.Width;
  if WI.Left >= SW - DR_MIN_VISIBLE_X then
    WI.Left := SW - DR_MIN_VISIBLE_X;
  if WI.Top <= DR_MIN_VISIBLE_Y then
    WI.Top := DR_MIN_VISIBLE_Y;
  if WI.Top - WI.DecorHeight >= SH - DR_MIN_VISIBLE_Y then
    WI.Top := SH - DR_MIN_VISIBLE_Y + WI.DecorHeight;
end;

procedure TCDWidgetSet.DRRaiseWindow(WI: TDRMWindowInfo);
var
  I: Integer;
begin
  if (WI = nil) or (FWindowList = nil) then Exit;
  I := FWindowList.IndexOf(WI);
  if I < 0 then Exit;
  if I = FWindowList.Count - 1 then Exit;
  FWindowList.Delete(I);
  FWindowList.Add(WI);
  FKeyboardFocus := WI;
  DRRequestFullRepaint;
end;

procedure TCDWidgetSet.DRRestoreFromTaskbar(WI: TDRMWindowInfo);
begin
  if (WI = nil) or (WI.LCLForm = nil) then Exit;
  WI.Minimized := False;
  if WI.LCLForm.Visible then
  begin
    { Minimised only at the widgetset layer: LCL still considers the form
      visible, so no ShowHide callback will fire. }
    WI.Visible := True;
    DRClampWindowToScreen(WI);
    WI.PendingDraw := True;
  end
  else
    { Hidden at the LCL layer: setting Visible goes through ShowHide, which
      re-syncs WI.Visible and clears the minimised flag. }
    WI.LCLForm.Visible := True;
  DRRequestFullRepaint;
end;

function TCDWidgetSet.DRPopupsOpen: Boolean;
var
  I: Integer;
  WI: TDRMWindowInfo;
begin
  Result := False;
  if FWindowList = nil then Exit;
  for I := 0 to FWindowList.Count - 1 do
  begin
    WI := TDRMWindowInfo(FWindowList[I]);
    if (WI = nil) or not WI.Visible or (WI.LCLForm = nil) then Continue;
    if WI.LCLForm.ClassNameIs('TCDPopUpMenuForm') then
      Exit(True);
  end;
end;

function TCDWidgetSet.DRPopupWindowAt(X, Y: LongInt): TDRMWindowInfo;
var
  I: Integer;
  WI: TDRMWindowInfo;
begin
  Result := nil;
  if FWindowList = nil then Exit;
  for I := FWindowList.Count - 1 downto 0 do
  begin
    WI := TDRMWindowInfo(FWindowList[I]);
    if (WI = nil) or not WI.Visible or (WI.LCLForm = nil) then Continue;
    if not WI.LCLForm.ClassNameIs('TCDPopUpMenuForm') then Continue;
    { The pop-up is a bsNone form: its window rect starts at WI.Top. }
    if (X >= WI.Left) and (X < WI.Left + WI.LCLForm.Width) and
       (Y >= WI.Top) and (Y < WI.Top + WI.LCLForm.Height) then
      Exit(WI);
  end;
end;

procedure TCDWidgetSet.DRClosePopups;
var
  I: Integer;
  WI: TDRMWindowInfo;
begin
  if FWindowList = nil then Exit;
  for I := FWindowList.Count - 1 downto 0 do
  begin
    WI := TDRMWindowInfo(FWindowList[I]);
    if (WI = nil) or not WI.Visible or (WI.LCLForm = nil) then Continue;
    if not WI.LCLForm.ClassNameIs('TCDPopUpMenuForm') then Continue;
    { Close hides the form (caHide); ShowHide then clears WI.Visible and
      requests a recompose, which erases the pop-up pixels.  The form is
      freed the next time a pop-up opens, so the input pump is never
      inside one of its event handlers here. }
    WI.LCLForm.Close;
    { Belt and braces: if the LCL hide path did not reach the widgetset,
      clear the compositor flag anyway -- the full-screen recompose then
      repaints the region the pop-up occupied and no residue remains. }
    if not WI.LCLForm.Visible then
      WI.Visible := False;
    FMenuPopupOpenFor := nil;
  end;
  DRRequestFullRepaint;
end;

{ Request a repaint that needs the full composer: the caller changed window
  geometry, chrome, overlays or theme state, so a partial dirty-rect
  compose would leave the rest of the screen stale. }
procedure TCDWidgetSet.DRRequestFullRepaint;
begin
  FNeedRepaint := True;
  FNeedFullCompose := True;
end;

{ ------------------------------------------------------------------
  Input pump.  The evdev queue is filled by AppWaitMessage (poll) and
  drained here, so input and paint stay on the LCL main thread. }
procedure TCDWidgetSet.DRHandleInput;
var
  E: TDRMInputEvent;
  WI, Hit: TDRMWindowInfo;
  X, Y: LongInt;
  Button: TMouseButton;
  VK: Word;
  Ch: Char;
  Shifted: Boolean;
  NIdx: Integer;
  AllowCursorOnly, SawRel: Boolean;
  ROld, RNew: TRect;
  ProfT0: QWord;

begin
  if (DRMInputQueue = nil) or (DRM = nil) then Exit;
  if DRProfEnabled then ProfT0 := DRNowUs;
  AllowCursorOnly := True;
  SawRel := False;
  while DRMInputQueue.Get(E) do
  begin
    if E.Kind = ikRel then
      SawRel := True
    else
    begin
      AllowCursorOnly := False;
      DRMSuppressFullUntil := 0;
    end;
    case E.Kind of
      ikRel:
        begin
          { DRMPointerX/Y already accumulates every REL_X/REL_Y as the
            evdev batch is read.  Collapsing a run of pointer-relative
            events into its last one avoids invoking LCL's
            CallbackMouseMove once per raw mouse count while keeping the
            final pointer position exact.  Wheel events are never folded. }
          if ((E.Code = REL_X) or (E.Code = REL_Y)) and
             DRMInputQueue.NextIsPointerRel then
            Continue;
          { The wheel arrives as EV_REL too, but it is not a pointer move:
            feeding it to the code below would only repaint the cursor. }
          if (E.Code = REL_WHEEL) or (E.Code = REL_HWHEEL) then
          begin
            AllowCursorOnly := False;
            DRHandleMouseWheel(E.Code, E.Value);
            Continue;
          end;
          DRUpdatePointer;
          FPointerX := DRMPointerX;
          FPointerY := DRMPointerY;
          if FSoftDragActive then
          begin
            AllowCursorOnly := False;
            FSoftPanelX := FPointerX - FSoftDragOffsetX;
            FSoftPanelY := FPointerY - FSoftDragOffsetY;
            FSoftPanelMoved := True;
            DRUpdateSoftKeyboardGeometry;
            DRRequestFullRepaint;
            Continue;
          end;
          if FSoftTogglePressed and (not FSoftToggleDragActive) then
            if (Abs(FPointerX - FSoftToggleDownX) > 4) or
               (Abs(FPointerY - FSoftToggleDownY) > 4) then
              FSoftToggleDragActive := True;
          if FSoftToggleDragActive then
          begin
            AllowCursorOnly := False;
            FSoftToggleX := FPointerX - FSoftToggleDragOffsetX;
            FSoftToggleY := FPointerY - FSoftToggleDragOffsetY;
            FSoftToggleMoved := True;
            DRUpdateSoftKeyboardGeometry;
            DRRequestFullRepaint;
            Continue;
          end;
          Hit := DRWindowAt(FPointerX, FPointerY);
          FPointerFocus := Hit;
          { The software cursor is part of the framebuffer, so every
            pointer movement must trigger a repaint even inside one window.
            Plain FNeedRepaint on purpose: pointer motion stays on the
            cursor fast path / partial compose instead of forcing a full
            frame. }
          FNeedRepaint := True;
          if (FDragWI <> nil) and (FDragMode = 1) then
          begin
            { A drop-down is anchored to screen coordinates; moving the
              owner leaves it floating over whatever the window reveals,
              so close it, like a native menu does. }
            if DRPopupsOpen then DRClosePopups;
            ROld := Rect(FDragWI.Left, FDragWI.Top - FDragWI.DecorHeight,
              FDragWI.Left + FDragWI.LCLForm.Width,
              FDragWI.Top + FDragWI.MenuHeight + FDragWI.LCLForm.Height);
            FDragWI.Left := FPointerX - FDragOffsetX;
            FDragWI.Top := FPointerY - FDragOffsetY + FDragWI.DecorHeight;
            DRClampWindowToScreen(FDragWI);
            RNew := Rect(FDragWI.Left, FDragWI.Top - FDragWI.DecorHeight,
              FDragWI.Left + FDragWI.LCLForm.Width,
              FDragWI.Top + FDragWI.MenuHeight + FDragWI.LCLForm.Height);
            DRAddRegionRect(ROld);
            DRAddRegionRect(RNew);
            AllowCursorOnly := False;
            FCursorOnlyRepaint := False;
            Exit;
          end;
          if Hit <> nil then
          begin
            { Highlight the menu entry under the pointer; the repaint is
              only requested when the entry actually changes, so ordinary
              mouse movement stays cheap. }
            NIdx := DRMenuBarItemAt(Hit, FPointerX, FPointerY);
            if NIdx <> Hit.HoverMenuIndex then
            begin
              Hit.HoverMenuIndex := NIdx;
              { Only the menu strip's highlight changed: recompose that
                strip instead of the whole frame. }
              if (Hit.LCLForm <> nil) and (Hit.MenuHeight > 0) then
                DRAddRegionRect(Rect(Hit.Left, Hit.Top,
                  Hit.Left + Hit.LCLForm.Width, Hit.Top + Hit.MenuHeight))
              else
                DRRequestFullRepaint;
              AllowCursorOnly := False;
            end;
            CallbackMouseMove(Hit, FPointerX - Hit.Left,
              FPointerY - Hit.Top - Hit.MenuHeight, DRCurrentShiftState);
          end;
        end;
      ikAbs:
        begin
          { A touch frame synthesises this event with the screen coordinate
            it was sampled at; multiple frames can be queued in one read,
            so restore it here instead of relying on the latest global. }
          if E.HasXY then
          begin
            DRMPointerX := E.X;
            DRMPointerY := E.Y;
          end;
          DRUpdatePointer;
          FPointerX := DRMPointerX;
          FPointerY := DRMPointerY;
          if FSoftDragActive then
          begin
            AllowCursorOnly := False;
            FSoftPanelX := FPointerX - FSoftDragOffsetX;
            FSoftPanelY := FPointerY - FSoftDragOffsetY;
            FSoftPanelMoved := True;
            DRUpdateSoftKeyboardGeometry;
            DRRequestFullRepaint;
            Continue;
          end;
          if FSoftTogglePressed and (not FSoftToggleDragActive) then
            if (Abs(FPointerX - FSoftToggleDownX) > 4) or
               (Abs(FPointerY - FSoftToggleDownY) > 4) then
              FSoftToggleDragActive := True;
          if FSoftToggleDragActive then
          begin
            AllowCursorOnly := False;
            FSoftToggleX := FPointerX - FSoftToggleDragOffsetX;
            FSoftToggleY := FPointerY - FSoftToggleDragOffsetY;
            FSoftToggleMoved := True;
            DRUpdateSoftKeyboardGeometry;
            DRRequestFullRepaint;
            Continue;
          end;
          { VMware's VMMouse delivers absolute events.  Without this branch
            a title-bar press starts the drag but no move event ever moves
            the window, while a relative mouse does. }
          if (FDragWI <> nil) and (FDragMode = 1) then
          begin
            if DRPopupsOpen then DRClosePopups;
            ROld := Rect(FDragWI.Left, FDragWI.Top - FDragWI.DecorHeight,
              FDragWI.Left + FDragWI.LCLForm.Width,
              FDragWI.Top + FDragWI.MenuHeight + FDragWI.LCLForm.Height);
            FDragWI.Left := FPointerX - FDragOffsetX;
            FDragWI.Top := FPointerY - FDragOffsetY + FDragWI.DecorHeight;
            DRClampWindowToScreen(FDragWI);
            RNew := Rect(FDragWI.Left, FDragWI.Top - FDragWI.DecorHeight,
              FDragWI.Left + FDragWI.LCLForm.Width,
              FDragWI.Top + FDragWI.MenuHeight + FDragWI.LCLForm.Height);
            DRAddRegionRect(ROld);
            DRAddRegionRect(RNew);
            AllowCursorOnly := False;
            FCursorOnlyRepaint := False;
            Continue;
          end;
          Hit := DRWindowAt(FPointerX, FPointerY);
          FPointerFocus := Hit;
          FNeedRepaint := True;
          if Hit <> nil then
          begin
            NIdx := DRMenuBarItemAt(Hit, FPointerX, FPointerY);
            if NIdx <> Hit.HoverMenuIndex then
            begin
              Hit.HoverMenuIndex := NIdx;
              { Only the menu strip's highlight changed: recompose that
                strip instead of the whole frame. }
              if (Hit.LCLForm <> nil) and (Hit.MenuHeight > 0) then
                DRAddRegionRect(Rect(Hit.Left, Hit.Top,
                  Hit.Left + Hit.LCLForm.Width, Hit.Top + Hit.MenuHeight))
              else
                DRRequestFullRepaint;
              AllowCursorOnly := False;
            end;
            CallbackMouseMove(Hit, FPointerX - Hit.Left,
              FPointerY - Hit.Top - Hit.MenuHeight, DRCurrentShiftState);
          end;
        end;
      ikKey:
        begin
          if (E.Code = BTN_LEFT) or (E.Code = BTN_RIGHT) or
             (E.Code = BTN_MIDDLE) then
          begin
            { Touch taps arrive as BTN_LEFT with their coordinate attached. }
            if E.HasXY then
            begin
              DRMPointerX := E.X;
              DRMPointerY := E.Y;
            end;
            DRHandleMouseButton(E.Code, E.Value);
            Continue;
          end;
          { Ctrl+Alt+K switches between the real keyboard and the on-screen
            keyboard.  It stays available while the soft keyboard is active,
            otherwise there would be no way back without a mouse. }
          case E.Code of
            29, 97: FCtrlHeld := E.Value <> 0;
            56, 100: FAltHeld := E.Value <> 0;
          end;
          if FCtrlHeld and FAltHeld and (E.Code = 37) then
          begin
            if E.Value <> 0 then
              DRSetSoftKeyboard(not FSoftKeyboardActive);
            Continue;
          end;
          { Soft-keyboard mode switches the *text* keys off; navigation and
            Esc keep working from the hardware keyboard.  Without this the
            panel was the only input device left, so moving the caret or
            leaving an edit needed a mouse click, and a dialog could only be
            cancelled by hitting the matching soft key. }
          if FSoftKeyboardActive and not DRSoftPassthroughKey(E.Code) then
            Continue;
          VK := DREvdevToVK(E.Code, FNumLocked);
          case E.Code of
            42, 54: FShiftHeld := E.Value <> 0;
            29, 97: FCtrlHeld := E.Value <> 0;
            56, 100: FAltHeld := E.Value <> 0;
            58: FCapsLocked := E.Value = 1;
            69: FNumLocked := E.Value = 1;
          end;
          if VK = 0 then Continue;
          WI := FKeyboardFocus;
          if (WI = nil) and (FWindowList <> nil) and (FWindowList.Count > 0) then
            WI := TDRMWindowInfo(FWindowList[FWindowList.Count - 1]);
          if (WI = nil) or (WI.LCLForm = nil) then Continue;

          if E.Value <> 0 then
          begin
            Shifted := FShiftHeld xor (FCapsLocked and
              ((E.Code >= 16) and (E.Code <= 50)));
            Ch := #0;
            if not (FCtrlHeld or FAltHeld) then
            begin
              { KP_1..KP_Dot produce digits/operators only with NumLock on. }
              if (E.Code >= 71) and (E.Code <= 83) and (not FNumLocked) then
                Ch := #0
              else
                Ch := DREvdevToChar(E.Code, Shifted);
              if (E.Code = 98) and (Ch = #0) then Ch := '=';  { KP_Equal }
            end;

            { Main-menu keyboard access runs before the IME and the focused
              control so Alt+<letter> opens the menu bar and arrow keys /
              Esc navigate the drop-down instead of editing the control
              underneath it. }
            if DRHandleMenuKey(WI, VK) then
            begin
              DRRequestFullRepaint;
              Continue;
            end;

            { The built-in IME gets first refusal: in Chinese mode the
              letters belong to a pinyin composition, not to the focused
              control. }
            if DRIMELog then
              WriteLn(StdErr, 'DRM key: code=', E.Code, ' val=', E.Value,
                ' vk=', VK, ' ch=', Ord(Ch), ' cn=', DRIMEChinese,
                ' pre="', DRIMEPreedit, '"');
            case DRIMEKey(VK, Ch, FCtrlHeld, FAltHeld) of
              ikHandled:
                begin
                  DRRequestFullRepaint;
                  Continue;
                end;
              ikCommit:
                begin
                  DRSendUTF8(WI, DRIMEPendingCommit);
                  DRRequestFullRepaint;
                  Continue;
                end;
              ikCommitPass:
                begin
                  DRSendUTF8(WI, DRIMEPendingCommit);
                  DRRequestFullRepaint;
                  { keep going: the key itself must also be delivered }
                end;
            end;

            CallbackKeyDown(WI, VK);
            if Ch <> #0 then CallbackKeyChar(WI, 0, Ch);
          end
          else
            CallbackKeyUp(WI, VK);
        end;
    end;
  end;
  FCursorOnlyRepaint := AllowCursorOnly and SawRel and FNeedRepaint;
  if DRProfEnabled then
  begin
    Inc(DRProfInUs, DRNowUs - ProfT0);
    DRProfFlush;
  end;
end;

function TCDWidgetSet.DRSendWheelMsg(ATarget: TControl; X, Y, Delta: Integer;
  Horizontal: Boolean): Boolean;
var
  Mess: TLMMouseEvent;
begin
  Result := False;
  if ATarget = nil then Exit;
  { LCLMessageGlue only wraps the vertical message and takes SmallInt
    coordinates; building both here keeps the horizontal axis (touchpads) on
    the same path.  TControl handles LM_MOUSEHWHEEL in WMMouseHWheel ->
    DoMouseWheelHorz. }
  FillChar(Mess, SizeOf(Mess), 0);
  if Horizontal then Mess.Msg := LM_MOUSEHWHEEL else Mess.Msg := LM_MOUSEWHEEL;
  Mess.X := X;
  Mess.Y := Y;
  Mess.WheelDelta := Delta;
  Mess.State := DRCurrentShiftState;
  { DeliverMessage returns Message.Result, which TControl.WMMouseWheel sets to
    1 only when the control (or its OnMouseWheel handler) took it. }
  Result := DeliverMessage(ATarget, Mess) <> 0;
end;

procedure TCDWidgetSet.DRHandleMouseWheel(Code: LongWord; Value: LongInt);
{ REL_WHEEL / REL_HWHEEL.  Positive evdev value = wheel away from the user,
  which is LCL's positive WHEEL_DELTA, so the sign carries straight over
  (unlike Wayland, whose axis is positive downwards). }
var
  WI: TDRMWindowInfo;
  X, Y, LX, LY, Step: Integer;
  Delta: SmallInt;
  Horizontal: Boolean;
  Target: TWinControl;
  C: TControl;
  Scrolled: TScrollingWinControl;
  P: TPoint;
begin
  if Value = 0 then Exit;
  if Code = REL_HWHEEL then Horizontal := True
  else if Code = REL_WHEEL then Horizontal := False
  else Exit;

  DRUpdatePointer;
  X := DRMPointerX;
  Y := DRMPointerY;
  { The soft keyboard floats above every window and has nothing to scroll.
    Only a notch over the panel itself is dropped; the rest of the screen
    still scrolls the window under the pointer, exactly like clicks. }
  if FSoftKeyboardActive and PtInRect(FSoftPanelRect, Point(X, Y)) then Exit;
  WI := DRWindowAt(X, Y);
  if (WI = nil) or (WI.LCLForm = nil) then Exit;
  LX := X - WI.Left;
  LY := Y - WI.Top - WI.MenuHeight;
  if (LX < 0) or (LY < 0)
     or (LX >= WI.LCLForm.Width) or (LY >= WI.LCLForm.Height) then Exit;

  if Value > 0 then Delta := 120 else Delta := -120;
  { Shift+wheel is the portable way to ask for horizontal scrolling on a
    plain wheel mouse; only touchpads report a real horizontal axis. }
  if (not Horizontal) and (ssShift in DRCurrentShiftState) then
    Horizontal := True;

  Target := FindControlWhichReceivedEvent(WI.LCLForm, WI.Children, LX, LY);
  if Target = nil then Target := WI.LCLForm;
  P := FormPosToControlPos(Target, LX, LY);
  if DRSendWheelMsg(Target, P.X, P.Y, Delta, Horizontal) then
  begin
    WriteLn(StdErr, '[WHEEL] consumed target=', Target.ClassName,
      ' at=', X, ',', Y, ' delta=', Delta);
    Flush(StdErr);
    Exit;
  end;
  WriteLn(StdErr, '[WHEEL] unconsumed target=', Target.ClassName,
    ' at=', X, ',', Y, ' delta=', Delta);
  Flush(StdErr);

  { Nothing consumed it.  TControl.WMMouseWheel calls `inherited` when
    DoMouseWheel returns False and the chain stops at TWinControl: the LCL
    does not bubble the wheel to the parent.  Native widgetsets do not need
    one -- GTK/Qt scroll the viewport inside their own widget -- but
    CustomDrawn has no native viewport, so a wheel over a TScrollBox item (or
    over its hosted scrollbar, which has no wheel handling either) would be
    dropped.  Walk up to the nearest scrolling container and move its bar. }
  C := Target;
  { Stop at the top-level form, never scroll it. TForm inherits
    TScrollingWinControl, so without this guard a wheel over any control that
    does not consume it (a panel, the tab row, a hosted grid scrollbar) walks
    up to the form and moves its VertScrollBar. CustomDrawn has no native
    viewport: LCL honours that Position by TranslateScroll + partial repaint,
    which shifts the whole client area, pushes the tab row off-screen and
    leaves status-bar lines stacked -- exactly the reported symptom. Native
    widgetsets never scroll the form itself for a wheel. }
  while (C <> nil) and (not (C is TScrollingWinControl)) and
        (not (C is TCustomForm)) do
    C := C.Parent;
  if (C = nil) or (C is TCustomForm) then Exit;
  Scrolled := TScrollingWinControl(C);
  WriteLn(StdErr, '[WHEEL] fallback scroll container=', Scrolled.ClassName,
    ' pos=', Scrolled.VertScrollBar.Position, ' range=', Scrolled.VertScrollBar.Range);
  Flush(StdErr);
  Step := Mouse.WheelScrollLines;
  if Step <= 0 then Step := 3;
  Step := Step * 16;  { ~WheelScrollLines text lines per notch at 96 dpi }
  if Delta > 0 then Step := -Step;  { wheel up = content moves back }
  if Horizontal then
    Scrolled.HorzScrollBar.Position := Scrolled.HorzScrollBar.Position + Step
  else
    Scrolled.VertScrollBar.Position := Scrolled.VertScrollBar.Position + Step;
  DRRequestFullRepaint;
end;

{ Replaced below by the full mouse-key handler; declared separately so
  button events can share the same hit-test path. }
procedure TCDWidgetSet.DRHandleMouseButton(Code: LongWord; Value: LongInt);
var
  WI, WI2: TDRMWindowInfo;
  X, Y, I: LongInt;
  Button: TMouseButton;
  Local: TPoint;
  Idx, N: Integer;
  TopItem: TMenuItem;
begin
  DRUpdatePointer;
  FPointerX := DRMPointerX;
  FPointerY := DRMPointerY;
  X := FPointerX;
  Y := FPointerY;

  { A press on the "键盘" toggle can end anywhere on screen when dragged.
    Finish it here, before the soft-keyboard branch, so a click (no real
    movement) still opens the panel while a drag only relocates the toggle. }
  if FSoftTogglePressed or FSoftToggleDragActive then
  begin
    if (Code = BTN_LEFT) and (Value = 0) then
    begin
      if (not FSoftToggleDragActive) and
         (Abs(X - FSoftToggleDownX) < 5) and
         (Abs(Y - FSoftToggleDownY) < 5) then
        DRSetSoftKeyboard(True);
      FSoftTogglePressed := False;
      FSoftToggleDragActive := False;
      DRRequestFullRepaint;
      Exit;
    end;
  end;

  { The soft keyboard is an overlay, so it owns the pixels it paints and no
    others.  Swallowing every click while it is up (the original behaviour)
    made the whole desktop dead: a click on a form control could not take
    focus, and since the physical keyboard is also disabled in this mode
    there was no way left to move the caret to another edit.  A click
    outside the panel therefore falls through to the window underneath. }
  if FSoftKeyboardActive then
  begin
    if Length(FSoftKeys) = 0 then DRUpdateSoftKeyboardGeometry;
    { Top strip is a grab handle, not a key.  Releasing the button anywhere
      ends the drag without activating the key under the pointer. }
    if Code = BTN_LEFT then
    begin
      if Value <> 0 then
      begin
        if PtInRect(FSoftDragHandleRect, Point(X, Y)) then
        begin
          FSoftDragActive := True;
          FSoftDragOffsetX := X - FSoftPanelX;
          FSoftDragOffsetY := Y - FSoftPanelY;
          Exit;
        end;
      end
      else if FSoftDragActive then
      begin
        FSoftDragActive := False;
        Exit;
      end;
    end;
    I := DRSoftKeyAt(X, Y);
    if I >= 0 then
    begin
      if Code = BTN_LEFT then
      begin
        if Value <> 0 then
          FSoftPressed := I
        else
        begin
          if FSoftPressed = I then DRSoftKeyClick(I);
          FSoftPressed := -1;
        end;
        DRRequestFullRepaint;
      end;
      Exit;
    end;
    if FSoftPressed >= 0 then
    begin
      { Release of a press that landed on a key.  Swallow it even when the
        pointer has left the panel in the meantime, otherwise the release
        activates whatever control ends up under the pointer. }
      FSoftPressed := -1;
      DRRequestFullRepaint;
      Exit;
    end;
    { Inside the panel the click belongs to the keyboard (key gaps, margins,
      the handle strip).  Outside it, break out to the normal window
      dispatch below. }
    if PtInRect(FSoftPanelRect, Point(X, Y)) then Exit;
  end
  else if DRSoftToggleAt(X, Y) then
  begin
    { Do not open the panel on press: the same gesture may turn into a
      drag.  Record the grab and let the release handler decide. }
    if (Code = BTN_LEFT) and (Value <> 0) then
    begin
      FSoftTogglePressed := True;
      FSoftToggleDragActive := False;
      FSoftToggleDownX := X;
      FSoftToggleDownY := Y;
      FSoftToggleDragOffsetX := X - FSoftToggleRect.Left;
      FSoftToggleDragOffsetY := Y - FSoftToggleRect.Top;
    end;
    Exit;
  end;

  { Taskbar hit test comes first: entries live over the background. }
  for I := 0 to High(FTaskRects) do
    if PtInRect(FTaskRects[I], Point(X, Y)) then
    begin
      if Value <> 0 then
      begin
        DRRestoreFromTaskbar(TDRMWindowInfo(FTaskWIs[I]));
        DRRaiseWindow(TDRMWindowInfo(FTaskWIs[I]));
        DRRequestFullRepaint;
      end;
      Exit;
    end;

  WI := DRWindowAt(X, Y);
  if not DRMDebugClickSeen then
  begin
    DRMDebugClickSeen := True;
    if (CDWidgetset.FWindowList <> nil) and
       (CDWidgetset.FWindowList.Count > 0) then
    begin
      WI2 := TDRMWindowInfo(CDWidgetset.FWindowList[0]);
      WriteLn(StdErr, 'DRM first click at ', X, ',', Y,
        ' win=', WI2.Left, ',', WI2.Top, ' size=', WI2.LCLForm.Width,
        'x', WI2.LCLForm.Height, ' decor=', WI2.DecorHeight,
        ' screen=', DRM.Width, 'x', DRM.Height, ' hit=', PtrUInt(WI));
    end
    else
      WriteLn(StdErr, 'DRM first click at ', X, ',', Y,
        ' screen=', DRM.Width, 'x', DRM.Height, ' hit=', PtrUInt(WI));
  end;
  { Menus are modal: a PRESS anywhere outside an open pop-up closes it.
    A press on a menu bar is allowed through -- it opens another entry,
    or toggles the open one off (see DRPopupSubMenu); a press on a title
    bar closes the pop-up and still starts the drag.  Everything else
    closes the pop-ups and swallows the press, exactly like a native
    menu; letting it through would raise the owner over the drop-down
    and/or click whatever happens to sit under the pop-up.  Releases are
    never dismissal triggers -- the release that ends the very press that
    opened a drop-down would otherwise close it again at once. }
  if Value <> 0 then
  begin
    FPopupSuppressUp := False;
    if (DRPopupWindowAt(X, Y) = nil) and DRPopupsOpen then
    begin
      if (WI <> nil) and (WI.DecorHeight > 0) and (Y < WI.Top) then
        DRClosePopups                      { title bar: close, keep the drag }
      else if not ((WI <> nil) and (WI.MenuHeight > 0) and
                   (Y >= WI.Top) and (Y < WI.Top + WI.MenuHeight)) then
      begin
        DRClosePopups;
        FPopupSuppressUp := True;
        Exit;
      end;
    end;
  end
  else if FPopupSuppressUp then
  begin
    FPopupSuppressUp := False;
    Exit;
  end;
  if WI = nil then Exit;
  case Code of
    BTN_LEFT: Button := mbLeft;
    BTN_RIGHT: Button := mbRight;
    BTN_MIDDLE: Button := mbMiddle;
  else
    Exit;
  end;

  if Value <> 0 then
  begin
    { Remember which window owns this press. A matching release must be
      delivered to this same window; if the press closed it, the release
      must be swallowed rather than re-hit-tested onto the window that is
      now underneath (see the Value=0 branch below). }
    FPressedWI := WI;
    { Never raise an ordinary window above a pop-up or a modal dialog.  A
      modal form disables its owner, so raising the owner over the dialog
      leaves a greyed-out window that swallows every click while the dialog
      that would accept them sits behind it -- the whole UI looks frozen. }
    if (DRTopMostWindow = nil) or (DRTopMostWindow = WI) then
      DRRaiseWindow(WI);
    { Menu strip: open the submenu of the clicked top-level entry.  The
      entries are laid out in DRUpdateMenuGeometry, which also ran while
      painting, so MenuRects matches the captions on screen. }
    if (WI.MenuHeight > 0) and (Y >= WI.Top) and
       (Y < WI.Top + WI.MenuHeight) then
    begin
      Idx := DRMenuBarItemAt(WI, X, Y);
      if Idx >= 0 then
      begin
        TopItem := nil;
        N := -1;
        for I := 0 to WI.LCLForm.Menu.Items.Count - 1 do
        begin
          if not WI.LCLForm.Menu.Items[I].Visible then Continue;
          Inc(N);
          if N = Idx then
          begin
            TopItem := WI.LCLForm.Menu.Items[I];
            Break;
          end;
        end;
        WI.HoverMenuIndex := Idx;
        DRRequestFullRepaint;
        if (TopItem <> nil) and TopItem.Enabled then
          { Anchor the drop-down at the entry's own left edge, the way every
            native menu bar does.  The click X was used here before, so the
            popup followed the cursor and opened somewhere under the middle
            of the neighbouring entry.  MenuRects is in screen coordinates,
            which is what TPopupMenu.PopUp expects. }
          DRPopupSubMenu(TopItem, WI.MenuRects[Idx].Left,
            WI.Top + WI.MenuHeight);
      end;
      Exit;
    end;
    if (Y < WI.Top) and (WI.DecorHeight > 0) then
    begin
      Local := Point(X - WI.Left, Y - (WI.Top - WI.DecorHeight));
      if PtInRect(WI.CloseBtnRect, Local) then
      begin
        if DRPopupsOpen then DRClosePopups;
        WI.Minimized := False;
        WI.LCLForm.Close;
        Exit;
      end;
      if PtInRect(WI.MaxBtnRect, Local) then
      begin
        { Toggle between the designed bounds and the whole screen. }
        if DRPopupsOpen then DRClosePopups;
        if not WI.Maximized then
        begin
          WI.SavedLeft := WI.Left;
          WI.SavedTop := WI.Top;
          WI.SavedWidth := WI.LCLForm.Width;
          WI.SavedHeight := WI.LCLForm.Height;
          WI.Maximized := True;
          WI.LCLForm.SetBounds(0, WI.DecorHeight + WI.MenuHeight,
            DRM.Width, DRM.Height - WI.DecorHeight - WI.MenuHeight);
        end
        else
        begin
          WI.Maximized := False;
          WI.LCLForm.SetBounds(WI.SavedLeft, WI.SavedTop,
            WI.SavedWidth, WI.SavedHeight);
        end;
        WI.PendingDraw := True;
        DRRequestFullRepaint;
        Exit;
      end;
      if PtInRect(WI.MinBtnRect, Local) then
      begin
        WI.Minimized := True;
        WI.Visible := False;
        DRRequestFullRepaint;
        Exit;
      end;
      FDragWI := WI;
      FDragMode := 1;
      FDragOffsetX := X - WI.Left;
      FDragOffsetY := Y - (WI.Top - WI.DecorHeight);
      Exit;
    end
    else if Y >= WI.Top then
      CallbackMouseDown(WI, X - WI.Left, Y - WI.Top - WI.MenuHeight,
        Button, DRCurrentShiftState);
  end
  else
  begin
    { A release must belong to the same window that took the press. When a
      press closed its window (title-bar X), hit-testing now finds the
      window underneath; delivering MouseUp there makes
      CallbackMouseUp's fallback pick a control by coordinates and fire an
      unrelated Click (e.g. the Quit button behind a closed dialog). Swallow
      such orphaned releases. Drag releases are exempt: the dragged window
      is still FPressedWI even if the pointer moved off it. }
    if (FPressedWI <> nil) and (WI <> FPressedWI) then
    begin
      FPressedWI := nil;
      if (FDragWI <> nil) and (FDragMode <> 0) then
      begin
        FDragWI := nil;
        FDragMode := 0;
        FNeedRepaint := True;
      end;
      Exit;
    end;
    FPressedWI := nil;
    if (FDragWI <> nil) and (FDragMode <> 0) then
    begin
      FDragWI := nil;
      FDragMode := 0;
      { Service control repaints deferred while the drag was in progress. }
      FNeedRepaint := True;
      Exit;
    end;
    CallbackMouseUp(WI, X - WI.Left, Y - WI.Top - WI.MenuHeight,
      Button, DRCurrentShiftState);
  end;
end;

{ ------------------------------------------------------------------
  Composition.  One framebuffer image is composited from all visible
  form images each time something is invalidated, then handed to DRM.

  The chrome is drawn with plain memory writes instead of through
  ScreenDC: TLazCanvas carries a window origin that the CustomDrawn
  drawers leave behind (drawing then lands offset by the last control
  origin), and its FPColor path does not round-trip RGB values on this
  backend, which turned the caption black and the desktop blue. }
procedure DRImageFillRect(AImg: TLazIntfImage; X1, Y1, X2, Y2: LongInt;
  R, G, B: Byte);
var
  Y: LongInt;
  Row: PByte;
  V: LongWord;
begin
  if AImg = nil then Exit;
  if X1 < 0 then X1 := 0;
  if Y1 < 0 then Y1 := 0;
  if X2 > AImg.Width then X2 := AImg.Width;
  if Y2 > AImg.Height then Y2 := AImg.Height;
  if DRClipOn then
  begin
    if X1 < DRClipL then X1 := DRClipL;
    if Y1 < DRClipT then Y1 := DRClipT;
    if X2 > DRClipR then X2 := DRClipR;
    if Y2 > DRClipB then Y2 := DRClipB;
  end;
  if (X1 >= X2) or (Y1 >= Y2) then Exit;
  V := LongWord(B) or (LongWord(G) shl 8) or (LongWord(R) shl 16) or $FF000000;
  for Y := Y1 to Y2 - 1 do
  begin
    Row := PByte(AImg.GetDataLineStart(Y));
    FillDWord(PLongWord(Row + X1 * 4)^, X2 - X1, V);
  end;
end;

procedure DRImageFrameRect(AImg: TLazIntfImage; X1, Y1, X2, Y2: LongInt;
  AThick: LongInt; R, G, B: Byte);
begin
  DRImageFillRect(AImg, X1, Y1, X2, Y1 + AThick, R, G, B);
  DRImageFillRect(AImg, X1, Y2 - AThick, X2, Y2, R, G, B);
  DRImageFillRect(AImg, X1, Y1, X1 + AThick, Y2, R, G, B);
  DRImageFillRect(AImg, X2 - AThick, Y1, X2, Y2, R, G, B);
end;

{ ------------------------------------------------------------------
  On-screen keyboard.  The panel is a compositor overlay, not an LCL form:
  it must work before a desktop, window manager or focus manager exists.
  Soft keys are delivered through the same IME/key callback path as real
  evdev keys, so pinyin/wubi composition and UTF-8 commit stay identical. }
procedure TCDWidgetSet.DRSetSoftKeyboard(AActive: Boolean);
begin
  if FSoftKeyboardActive = AActive then Exit;
  FSoftKeyboardActive := AActive;
  { A composition started on the physical keyboard must not survive the
    switch: the candidate strip would otherwise keep showing stale letters
    (e.g. "sd" with no match) at the new input device. }
  DRIMECancel;
  FSoftPressed := -1;
  FSoftShift := False;
  FSoftDragActive := False;
  if not AActive then
  begin
    FSoftPanelMoved := False;
    FSoftPanelTop := 0;
  end;
  DRUpdateSoftKeyboardGeometry;
  DRRequestFullRepaint;
end;

procedure TCDWidgetSet.DRUpdateSoftKeyboardGeometry;
type
  TSoftKeyDef = record
    Row, Col, Cols: Integer;
    Caption: string;
    VK: Word;
    Ch: Char;
    Kind: TDRMSoftKeyKind;
  end;
const
  GridCols = 16;
  GridRows = 5;
  Margin = 8;
  Gap = 4;
  HandleH = 24;
  Keys: array[0..60] of TSoftKeyDef = (
    (Row:0; Col:0;  Cols:1; Caption:'1'; VK:VK_1; Ch:'1'; Kind:skChar),
    (Row:0; Col:1;  Cols:1; Caption:'2'; VK:VK_2; Ch:'2'; Kind:skChar),
    (Row:0; Col:2;  Cols:1; Caption:'3'; VK:VK_3; Ch:'3'; Kind:skChar),
    (Row:0; Col:3;  Cols:1; Caption:'4'; VK:VK_4; Ch:'4'; Kind:skChar),
    (Row:0; Col:4;  Cols:1; Caption:'5'; VK:VK_5; Ch:'5'; Kind:skChar),
    (Row:0; Col:5;  Cols:1; Caption:'6'; VK:VK_6; Ch:'6'; Kind:skChar),
    (Row:0; Col:6;  Cols:1; Caption:'7'; VK:VK_7; Ch:'7'; Kind:skChar),
    (Row:0; Col:7;  Cols:1; Caption:'8'; VK:VK_8; Ch:'8'; Kind:skChar),
    (Row:0; Col:8;  Cols:1; Caption:'9'; VK:VK_9; Ch:'9'; Kind:skChar),
    (Row:0; Col:9;  Cols:1; Caption:'0'; VK:VK_0; Ch:'0'; Kind:skChar),
    (Row:0; Col:10; Cols:1; Caption:'-'; VK:VK_OEM_MINUS; Ch:'-'; Kind:skChar),
    (Row:0; Col:11; Cols:1; Caption:'='; VK:VK_OEM_PLUS; Ch:'='; Kind:skChar),
    (Row:0; Col:12; Cols:2; Caption:'Backspace'; VK:VK_BACK; Ch:#8; Kind:skChar),
    (Row:0; Col:14; Cols:1; Caption:'Esc'; VK:VK_ESCAPE; Ch:#27; Kind:skChar),
    (Row:0; Col:15; Cols:1; Caption:'关'; VK:0; Ch:#0; Kind:skClose),

    (Row:1; Col:0;  Cols:1; Caption:'Tab'; VK:VK_TAB; Ch:#9; Kind:skChar),
    (Row:1; Col:1;  Cols:1; Caption:'q'; VK:VK_Q; Ch:'q'; Kind:skChar),
    (Row:1; Col:2;  Cols:1; Caption:'w'; VK:VK_W; Ch:'w'; Kind:skChar),
    (Row:1; Col:3;  Cols:1; Caption:'e'; VK:VK_E; Ch:'e'; Kind:skChar),
    (Row:1; Col:4;  Cols:1; Caption:'r'; VK:VK_R; Ch:'r'; Kind:skChar),
    (Row:1; Col:5;  Cols:1; Caption:'t'; VK:VK_T; Ch:'t'; Kind:skChar),
    (Row:1; Col:6;  Cols:1; Caption:'y'; VK:VK_Y; Ch:'y'; Kind:skChar),
    (Row:1; Col:7;  Cols:1; Caption:'u'; VK:VK_U; Ch:'u'; Kind:skChar),
    (Row:1; Col:8;  Cols:1; Caption:'i'; VK:VK_I; Ch:'i'; Kind:skChar),
    (Row:1; Col:9;  Cols:1; Caption:'o'; VK:VK_O; Ch:'o'; Kind:skChar),
    (Row:1; Col:10; Cols:1; Caption:'p'; VK:VK_P; Ch:'p'; Kind:skChar),
    (Row:1; Col:11; Cols:1; Caption:'['; VK:VK_OEM_4; Ch:'['; Kind:skChar),
    (Row:1; Col:12; Cols:1; Caption:']'; VK:VK_OEM_6; Ch:']'; Kind:skChar),
    (Row:1; Col:13; Cols:3; Caption:'Enter'; VK:VK_RETURN; Ch:#13; Kind:skChar),

    (Row:2; Col:1;  Cols:1; Caption:'a'; VK:VK_A; Ch:'a'; Kind:skChar),
    (Row:2; Col:2;  Cols:1; Caption:'s'; VK:VK_S; Ch:'s'; Kind:skChar),
    (Row:2; Col:3;  Cols:1; Caption:'d'; VK:VK_D; Ch:'d'; Kind:skChar),
    (Row:2; Col:4;  Cols:1; Caption:'f'; VK:VK_F; Ch:'f'; Kind:skChar),
    (Row:2; Col:5;  Cols:1; Caption:'g'; VK:VK_G; Ch:'g'; Kind:skChar),
    (Row:2; Col:6;  Cols:1; Caption:'h'; VK:VK_H; Ch:'h'; Kind:skChar),
    (Row:2; Col:7;  Cols:1; Caption:'j'; VK:VK_J; Ch:'j'; Kind:skChar),
    (Row:2; Col:8;  Cols:1; Caption:'k'; VK:VK_K; Ch:'k'; Kind:skChar),
    (Row:2; Col:9;  Cols:1; Caption:'l'; VK:VK_L; Ch:'l'; Kind:skChar),
    (Row:2; Col:10; Cols:1; Caption:';'; VK:VK_OEM_1; Ch:';'; Kind:skChar),
    (Row:2; Col:11; Cols:1; Caption:''''; VK:VK_OEM_7; Ch:''''; Kind:skChar),
    (Row:2; Col:12; Cols:2; Caption:'\'; VK:VK_OEM_5; Ch:'\'; Kind:skChar),
    (Row:2; Col:14; Cols:1; Caption:'PgUp'; VK:VK_PRIOR; Ch:'-'; Kind:skChar),
    (Row:2; Col:15; Cols:1; Caption:'PgDn'; VK:VK_NEXT; Ch:'='; Kind:skChar),

    (Row:3; Col:0;  Cols:2; Caption:'Shift'; VK:VK_LSHIFT; Ch:#0; Kind:skShift),
    (Row:3; Col:2;  Cols:1; Caption:'z'; VK:VK_Z; Ch:'z'; Kind:skChar),
    (Row:3; Col:3;  Cols:1; Caption:'x'; VK:VK_X; Ch:'x'; Kind:skChar),
    (Row:3; Col:4;  Cols:1; Caption:'c'; VK:VK_C; Ch:'c'; Kind:skChar),
    (Row:3; Col:5;  Cols:1; Caption:'v'; VK:VK_V; Ch:'v'; Kind:skChar),
    (Row:3; Col:6;  Cols:1; Caption:'b'; VK:VK_B; Ch:'b'; Kind:skChar),
    (Row:3; Col:7;  Cols:1; Caption:'n'; VK:VK_N; Ch:'n'; Kind:skChar),
    (Row:3; Col:8;  Cols:1; Caption:'m'; VK:VK_M; Ch:'m'; Kind:skChar),
    (Row:3; Col:9;  Cols:1; Caption:','; VK:VK_OEM_COMMA; Ch:','; Kind:skChar),
    (Row:3; Col:10; Cols:1; Caption:'.'; VK:VK_OEM_PERIOD; Ch:'.'; Kind:skChar),
    (Row:3; Col:11; Cols:1; Caption:'/'; VK:VK_OEM_2; Ch:'/'; Kind:skChar),
    (Row:3; Col:12; Cols:4; Caption:'Space'; VK:VK_SPACE; Ch:' '; Kind:skChar),

    (Row:4; Col:0;  Cols:3; Caption:'中/英'; VK:0; Ch:#0; Kind:skIME),
    (Row:4; Col:3;  Cols:3; Caption:'拼/五'; VK:0; Ch:#0; Kind:skScheme),
    (Row:4; Col:6;  Cols:2; Caption:'清除'; VK:VK_ESCAPE; Ch:#27; Kind:skChar),
    (Row:4; Col:8;  Cols:2; Caption:'确认'; VK:VK_RETURN; Ch:#13; Kind:skChar),
    (Row:4; Col:10; Cols:3; Caption:'上一页'; VK:VK_PRIOR; Ch:'-'; Kind:skChar),
    (Row:4; Col:13; Cols:3; Caption:'下一页'; VK:VK_NEXT; Ch:'='; Kind:skChar)
  );
var
  PanelW, PanelH, X, Y, KeyW, KeyH: LongInt;
  I, L, T, R, B: LongInt;
begin
  SetLength(FSoftKeys, 0);
  FSoftToggleRect := Rect(0, 0, 0, 0);
  { Cleared here, not only when the panel is re-laid out: the hit tests that
    decide "is this click the keyboard's or the window's" rely on an empty
    rect meaning "no panel", so a stale rect must never survive. }
  FSoftPanelRect := Rect(0, 0, 0, 0);
  if DRM = nil then Exit;

  if not FSoftKeyboardActive then
  begin
    if DRM.Width > 150 then
    begin
      if FSoftToggleMoved then
      begin
        X := FSoftToggleX;
        Y := FSoftToggleY;
        if X < 4 then X := 4;
        if Y < 4 then Y := 4;
        if X + 112 > DRM.Width - 4 then X := DRM.Width - 116;
        if Y + 26 > DRM.Height - 4 then Y := DRM.Height - 30;
      end
      else
      begin
        X := DRM.Width - 150;
        Y := DRM.Height - 30;
        FSoftToggleX := X;
        FSoftToggleY := Y;
      end;
      FSoftToggleRect := Rect(X, Y, X + 112, Y + 26);
    end;
    Exit;
  end;

  PanelW := 960;
  if PanelW > DRM.Width - 16 then PanelW := DRM.Width - 16;
  PanelH := 240;
  if PanelH > DRM.Height - 40 then PanelH := DRM.Height - 40;
  if (PanelW < 320) or (PanelH < 120) then Exit;
  X := (DRM.Width - PanelW) div 2;
  { Dock the panel at the bottom edge, just above the taskbar.  A drag of
    the top handle stores a user position until the keyboard is closed. }
  Y := DRM.Height - PanelH - 34;
  if Y < 4 then Y := 4;
  if FSoftPanelMoved then
  begin
    X := FSoftPanelX;
    Y := FSoftPanelY;
    if X < 4 then X := 4;
    if Y < 4 then Y := 4;
    if X + PanelW > DRM.Width - 4 then X := DRM.Width - PanelW - 4;
    if Y + PanelH > DRM.Height - 4 then Y := DRM.Height - PanelH - 4;
  end
  else
  begin
    FSoftPanelX := X;
    FSoftPanelY := Y;
  end;
  FSoftPanelRect := Rect(X, Y, X + PanelW, Y + PanelH);
  FSoftPanelTop := Y;
  FSoftDragHandleRect := Rect(X, Y, X + PanelW, Y + HandleH);
  KeyW := (PanelW - 2 * Margin - (GridCols - 1) * Gap) div GridCols;
  KeyH := (PanelH - 2 * Margin - HandleH - (GridRows - 1) * Gap) div GridRows;
  if (KeyW < 8) or (KeyH < 8) then Exit;

  SetLength(FSoftKeys, Length(Keys));
  for I := 0 to High(Keys) do
  begin
    L := X + Margin + Keys[I].Col * (KeyW + Gap);
    T := Y + Margin + HandleH + Keys[I].Row * (KeyH + Gap);
    R := L + Keys[I].Cols * KeyW + (Keys[I].Cols - 1) * Gap;
    B := T + KeyH;
    FSoftKeys[I].R := Rect(L, T, R, B);
    FSoftKeys[I].VK := Keys[I].VK;
    FSoftKeys[I].Ch := Keys[I].Ch;
    FSoftKeys[I].Kind := Keys[I].Kind;
    FSoftKeys[I].Caption := Keys[I].Caption;
  end;
end;

function TCDWidgetSet.DRSoftKeyAt(X, Y: LongInt): Integer;
var
  I: Integer;
begin
  Result := -1;
  if Length(FSoftKeys) = 0 then Exit;
  for I := 0 to High(FSoftKeys) do
    if PtInRect(FSoftKeys[I].R, Point(X, Y)) then Exit(I);
end;

function TCDWidgetSet.DRSoftToggleAt(X, Y: LongInt): Boolean;
begin
  Result := PtInRect(FSoftToggleRect, Point(X, Y));
end;

procedure TCDWidgetSet.DRSoftInjectKey(AKey: Word; ACh: Char);
var
  WI: TDRMWindowInfo;
begin
  WI := FKeyboardFocus;
  if (WI = nil) and (FWindowList <> nil) and (FWindowList.Count > 0) then
    WI := TDRMWindowInfo(FWindowList[FWindowList.Count - 1]);
  if (WI = nil) or (WI.LCLForm = nil) then Exit;
  case DRIMEKey(AKey, ACh, False, False) of
    ikHandled:
      begin
        DRRequestFullRepaint;
        Exit;
      end;
    ikCommit:
      begin
        DRSendUTF8(WI, DRIMEPendingCommit);
        DRRequestFullRepaint;
        Exit;
      end;
    ikCommitPass:
      begin
        DRSendUTF8(WI, DRIMEPendingCommit);
        DRRequestFullRepaint;
      end;
  end;
  CallbackKeyDown(WI, AKey);
  if ACh <> #0 then CallbackKeyChar(WI, 0, ACh);
  CallbackKeyUp(WI, AKey);
end;

procedure TCDWidgetSet.DRSoftKeyClick(AIndex: Integer);
var
  Ch: Char;
begin
  if (AIndex < 0) or (AIndex >= Length(FSoftKeys)) then Exit;
  case FSoftKeys[AIndex].Kind of
    skShift: FSoftShift := not FSoftShift;
    skIME: DRIMEToggle;
    skScheme:
      begin
        if not DRIMEChinese then DRIMEChinese := True;
        if DRIMEScheme = imsPinyin then DRIMEScheme := imsWubi
        else DRIMEScheme := imsPinyin;
        DRIMECancel;
      end;
    skClose:
      begin
        DRSetSoftKeyboard(False);
        Exit;
      end;
    skChar:
      begin
        Ch := FSoftKeys[AIndex].Ch;
        if FSoftShift and (Ch >= 'a') and (Ch <= 'z') then
          Ch := Chr(Ord(Ch) - 32);
        DRSoftInjectKey(FSoftKeys[AIndex].VK, Ch);
      end;
  end;
  DRRequestFullRepaint;
end;

procedure TCDWidgetSet.DRDrawSoftKeyboard;
var
  LF: TLogFont;
  FontPath: string;
  Asc, I, R, G, B, TX, TY, TW, PanelL, PanelT, PanelR, PanelB,
  KeyH, TextH: LongInt;
  Caption: string;
begin
  if ScreenImage = nil then Exit;
  DRUpdateSoftKeyboardGeometry;
  FillChar(LF, SizeOf(LF), 0);
  LF.lfHeight := -11;
  StrPCopy(LF.lfFaceName, 'default');
  FontPath := BackendGetFontPath(LF, '');
  if FontPath <> '' then
  begin
    Asc := CDWLFontAscentOf(FontPath, 11);
    if Asc <= 0 then Asc := 9;
  end
  else Asc := 9;
  { WLDualTextOut takes a baseline, not the top of the text box.  Measure
    the real line height and centre the box in the button; the old fixed
    top + 3 + ascent parked every caption well above the key centre. }
  TextH := CDWLFontLineHeightOf(FontPath, 11);
  if TextH <= 0 then TextH := Asc + 3;

  if not FSoftKeyboardActive then
  begin
    if (FSoftToggleRect.Right <= FSoftToggleRect.Left) then Exit;
    DRImageFillRect(ScreenImage, FSoftToggleRect.Left, FSoftToggleRect.Top,
      FSoftToggleRect.Right, FSoftToggleRect.Bottom, 58, 92, 140);
    DRImageFrameRect(ScreenImage, FSoftToggleRect.Left, FSoftToggleRect.Top,
      FSoftToggleRect.Right, FSoftToggleRect.Bottom, 1, 20, 40, 70);
    if (ScreenDC <> nil) and (FontPath <> '') then
    begin
      TW := DRTextPixels('键盘', 8, 15);
      TX := FSoftToggleRect.Left +
        (FSoftToggleRect.Right - FSoftToggleRect.Left - TW) div 2;
      WLDualTextOut(ScreenDC, TX, FSoftToggleRect.Top +
        (FSoftToggleRect.Bottom - FSoftToggleRect.Top - TextH) div 2 + Asc,
        '键盘', FontPath, 11, colWhite);
    end;
    Exit;
  end;

  if Length(FSoftKeys) = 0 then Exit;
  PanelL := FSoftPanelRect.Left;
  PanelT := FSoftPanelRect.Top;
  PanelR := FSoftPanelRect.Right;
  PanelB := FSoftPanelRect.Bottom;
  if PanelR <= PanelL then Exit;
  DRImageFillRect(ScreenImage, PanelL, PanelT, PanelR, PanelB,
    210, 214, 220);
  DRImageFrameRect(ScreenImage, PanelL, PanelT, PanelR, PanelB,
    2, 40, 48, 60);

  { Grab handle: a distinct strip across the top of the panel. }
  DRImageFillRect(ScreenImage, FSoftDragHandleRect.Left,
    FSoftDragHandleRect.Top, FSoftDragHandleRect.Right,
    FSoftDragHandleRect.Bottom, 168, 176, 188);
  DRImageFrameRect(ScreenImage, FSoftDragHandleRect.Left,
    FSoftDragHandleRect.Top, FSoftDragHandleRect.Right,
    FSoftDragHandleRect.Bottom, 1, 40, 48, 60);
  if (ScreenDC <> nil) and (FontPath <> '') then
  begin
    Caption := '拖动软键盘';
    TW := DRTextPixels(Caption, 8, 15);
    TX := (FSoftDragHandleRect.Left + FSoftDragHandleRect.Right - TW) div 2;
    WLDualTextOut(ScreenDC, TX, FSoftDragHandleRect.Top +
      (FSoftDragHandleRect.Bottom - FSoftDragHandleRect.Top - TextH) div 2 + Asc,
      Caption, FontPath, 11, colWhite);
  end;

  for I := 0 to High(FSoftKeys) do
  begin
    R := 255; G := 255; B := 252;
    case FSoftKeys[I].Kind of
      skShift:
        if FSoftShift then begin R := 190; G := 218; B := 250; end;
      skIME:
        if DRIMEChinese then begin R := 58; G := 92; B := 140; end;
      skScheme:
        if DRIMEScheme = imsWubi then begin R := 40; G := 110; B := 62; end;
      skClose:
        begin R := 190; G := 80; B := 70; end;
    end;
    if I = FSoftPressed then
    begin
      R := 170; G := 205; B := 245;
      if FSoftKeys[I].Kind = skClose then begin R := 220; G := 100; B := 80; end;
    end;
    DRImageFillRect(ScreenImage, FSoftKeys[I].R.Left, FSoftKeys[I].R.Top,
      FSoftKeys[I].R.Right, FSoftKeys[I].R.Bottom, R, G, B);
    DRImageFrameRect(ScreenImage, FSoftKeys[I].R.Left, FSoftKeys[I].R.Top,
      FSoftKeys[I].R.Right, FSoftKeys[I].R.Bottom, 1, 80, 84, 92);

    Caption := FSoftKeys[I].Caption;
    if (ScreenDC <> nil) and (FontPath <> '') then
    begin
      TW := DRTextPixels(Caption, 8, 15);
      TX := FSoftKeys[I].R.Left +
        (FSoftKeys[I].R.Right - FSoftKeys[I].R.Left - TW) div 2;
      if TX < FSoftKeys[I].R.Left + 2 then TX := FSoftKeys[I].R.Left + 2;
      KeyH := FSoftKeys[I].R.Bottom - FSoftKeys[I].R.Top;
      TY := FSoftKeys[I].R.Top + (KeyH - TextH) div 2 + Asc;
      if (FSoftKeys[I].Kind = skIME) and DRIMEChinese then
        WLDualTextOut(ScreenDC, TX, TY, Caption, FontPath, 11, colWhite)
      else if (FSoftKeys[I].Kind = skScheme) and
              (DRIMEScheme = imsWubi) then
        WLDualTextOut(ScreenDC, TX, TY, Caption, FontPath, 11, colWhite)
      else if FSoftKeys[I].Kind = skClose then
        WLDualTextOut(ScreenDC, TX, TY, Caption, FontPath, 11, colWhite)
      else
        WLDualTextOut(ScreenDC, TX, TY, Caption, FontPath, 11, colBlack);
    end;
  end;
end;

{ ------------------------------------------------------------------
  Software cursor.  The scanout has no hardware cursor plane here, so the
  pointer is composited into the frame.  Shape data is the classic
  12x19 left-pointer arrow (the same geometry X11/Windows use): 'X' is
  the black outline, '#' the white core, everything else is transparent
  so the arrow does not punch a rectangle out of the desktop.  Row 0 /
  column 0 is the hot spot, i.e. the tip, exactly where the evdev
  coordinates point. }
const
  DRCursorArrow: array[0..18] of string = (
    'X           ',
    'XX          ',
    'X#X         ',
    'X##X        ',
    'X###X       ',
    'X####X      ',
    'X#####X     ',
    'X######X    ',
    'X#######X   ',
    'X########X  ',
    'X#########X ',
    'X#####XXXXX ',
    'X##X##X     ',
    'X#X X##X    ',
    'XX  X##X    ',
    'X    X##X   ',
    '     X##X   ',
    '      X##X  ',
    '      XXX   ');

procedure DRCursorDrawArrow(AImg: TLazIntfImage; X, Y: LongInt);
var
  Row, Col, N: LongInt;
  S: string;
  Ch: Char;
begin
  if AImg = nil then Exit;
  for Row := 0 to High(DRCursorArrow) do
  begin
    S := DRCursorArrow[Row];
    N := Length(S);
    for Col := 0 to N - 1 do
    begin
      Ch := S[Col + 1];
      if Ch = 'X' then
        DRImageFillRect(AImg, X + Col, Y + Row, X + Col + 1, Y + Row + 1,
          0, 0, 0)
      else if Ch = '#' then
        DRImageFillRect(AImg, X + Col, Y + Row, X + Col + 1, Y + Row + 1,
          255, 255, 255);
    end;
  end;
end;

{ Diagonal stroke of a caption glyph; AThick is the stroke width. }
procedure DRImageDiagonal(AImg: TLazIntfImage; X1, Y1, X2, Y2: LongInt;
  AThick: LongInt; R, G, B: Byte);
var
  I, N, X, Y: LongInt;
begin
  N := Abs(X2 - X1);
  if Abs(Y2 - Y1) > N then N := Abs(Y2 - Y1);
  if N <= 0 then Exit;
  for I := 0 to N do
  begin
    X := X1 + MulDiv(X2 - X1, I, N);
    Y := Y1 + MulDiv(Y2 - Y1, I, N);
    DRImageFillRect(AImg, X, Y, X + AThick, Y + AThick, R, G, B);
  end;
end;

{ ------------------------------------------------------------------
  Main menu strip.

  A DRM/KMS surface has no window manager, so nothing draws a menu bar:
  the LCL TMainMenu only owns a handle.  The top-level captions are
  painted into the same framebuffer as the caption strip, directly below
  it, and the client image is shifted down by MenuHeight.  Clicking an
  entry opens that TMenuItem's children through the normal TPopupMenu
  route (the entries are copied into a reusable TPopupMenu so the LCL's
  menu code, including OnClick dispatch, stays in charge).
  ------------------------------------------------------------------ }
const
  DRM_MENU_HEIGHT = 26;
  { The strip's colors come from the active drawer palette (see
    DRDrawMenuBar).  They used to be fixed light-theme constants, which is
    why a runtime palette switch left the menu bar white while the rest of
    the window turned dark. }

{ Geometry of the menu strip, in screen coordinates (MenuRects holds the
  hit boxes, so both drawing and hit-testing use one convention).  Called
  before painting and from the hit test; cheap enough to redo on demand. }
procedure TCDWidgetSet.DRUpdateMenuGeometry(WI: TDRMWindowInfo);
var
  M: TMainMenu;
  I, X, W: LongInt;
  Cap: string;
  R: TRect;
begin
  if WI = nil then Exit;
  WI.MenuHeight := 0;
  SetLength(WI.MenuRects, 0);
  if (WI.LCLForm = nil) or (WI.DecorHeight <= 0) then Exit;
  M := WI.LCLForm.Menu;
  if (M = nil) or (M.Items.Count = 0) then Exit;

  X := WI.Left + 4;
  for I := 0 to M.Items.Count - 1 do
  begin
    if not M.Items[I].Visible then Continue;
    Cap := M.Items[I].Caption;
    DeleteAmpersands(Cap);
    W := DRTextPixels(Cap, 8, 15) + 22;
    R := Rect(X, WI.Top, X + W, WI.Top + DRM_MENU_HEIGHT);
    SetLength(WI.MenuRects, Length(WI.MenuRects) + 1);
    WI.MenuRects[High(WI.MenuRects)] := R;
    Inc(X, W);
  end;

  if Length(WI.MenuRects) = 0 then
  begin
    WI.MenuHeight := 0;
    Exit;
  end;
  WI.MenuHeight := DRM_MENU_HEIGHT;
end;

procedure TCDWidgetSet.DRDrawMenuBar(WI: TDRMWindowInfo; AStripTop: LongInt);
var
  LF: TLogFont;
  FontPath: string;
  M: TMainMenu;
  I, N, Asc, TxtY: LongInt;
  Cap, Prefix: string;
  AccelPos, CharLen, X1, X2: LongInt;
  Hot: Boolean;
  lPal: TCDColorPalette;
  lBack, lLine, lHot, lText, lTextDis: TColor;
begin
  if (WI = nil) or (WI.LCLForm = nil) or (WI.MenuHeight <= 0) then Exit;
  if WI.Left + WI.LCLForm.Width <= 0 then Exit;
  M := WI.LCLForm.Menu;
  if M = nil then Exit;
  if Length(WI.MenuRects) <> 0 then
    { keep geometry in step with a caption that changed since layout }
    DRUpdateMenuGeometry(WI);

  { Palette-driven, so the strip follows a runtime theme switch like every
    other surface.  MenuBar/MenuHighlight/MenuText are the system colors the
    widgetset already resolves through GetSysColor. }
  lPal := GetDefaultDrawer().FallbackPalette;
  lBack := ColorToRGB(lPal.MenuBar);
  lLine := ColorToRGB(lPal.BtnShadow);
  lHot := ColorToRGB(lPal.MenuHighlight);
  lText := ColorToRGB(lPal.MenuText);
  lTextDis := ColorToRGB(lPal.GrayText);

  { Strip surface, then a hairline that separates it from the client
    area -- without it the menu bar and the form background merge. }
  DRImageFillRect(ScreenImage, WI.Left, AStripTop,
    WI.Left + WI.LCLForm.Width, AStripTop + WI.MenuHeight,
    Red(lBack), Green(lBack), Blue(lBack));
  DRImageFillRect(ScreenImage, WI.Left, AStripTop + WI.MenuHeight - 1,
    WI.Left + WI.LCLForm.Width, AStripTop + WI.MenuHeight,
    Red(lLine), Green(lLine), Blue(lLine));

  FillChar(LF, SizeOf(LF), 0);
  LF.lfHeight := -13;
  StrPCopy(LF.lfFaceName, 'default');
  FontPath := BackendGetFontPath(LF, '');
  Asc := CDWLFontAscentOf(FontPath, 11);
  if Asc <= 0 then Asc := 12;
  TxtY := AStripTop + (WI.MenuHeight + Asc) div 2 - 1;

  N := -1;
  for I := 0 to M.Items.Count - 1 do
  begin
    if not M.Items[I].Visible then Continue;
    Inc(N);
    if N > High(WI.MenuRects) then Break;
    Hot := (N = WI.HoverMenuIndex);
    if Hot then
      DRImageFillRect(ScreenImage, WI.MenuRects[N].Left + 1, AStripTop + 1,
        WI.MenuRects[N].Right - 1, AStripTop + WI.MenuHeight - 1,
        Red(lHot), Green(lHot), Blue(lHot));
    { '&' marks the accelerator in a Caption; the bar shows the letter
      without it and draws the customary 1px line under it. }
    Cap := M.Items[I].Caption;
    AccelPos := DeleteAmpersands(Cap);
    if M.Items[I].Enabled then
      WLDualTextOut(ScreenDC, WI.MenuRects[N].Left + 11, TxtY,
        Cap, FontPath, 11, TColorToFPColor(lText))
    else
      WLDualTextOut(ScreenDC, WI.MenuRects[N].Left + 11, TxtY,
        Cap, FontPath, 11, TColorToFPColor(lTextDis));
    { Underline the accelerator character.  The prefix is measured with the
      same dual-font path that just drew the caption, so the line lands under
      the letter for CJK captions as well as Latin ones (a fixed per-char
      estimate is ~12px off for "文件(F)").  TxtY is the baseline, so two
      pixels below it is clear of the descenders of the usual menu letters. }
    if AccelPos > 0 then
    begin
      Prefix := Copy(Cap, 1, AccelPos - 1);
      CharLen := 1;
      if Byte(Cap[AccelPos]) >= $F0 then CharLen := 4
      else if Byte(Cap[AccelPos]) >= $E0 then CharLen := 3
      else if Byte(Cap[AccelPos]) >= $C0 then CharLen := 2;
      X1 := WI.MenuRects[N].Left + 11 + CDWLTextWidthOf(FontPath, 11, Prefix);
      X2 := WI.MenuRects[N].Left + 11 +
        CDWLTextWidthOf(FontPath, 11, Copy(Cap, 1, AccelPos - 1 + CharLen));
      if X2 > X1 then
      begin
        if GetEnvironmentVariable('DRM_POPUP_LOG') <> '' then
        begin
          WriteLn(StdErr, 'DRM menu accel: cap=', Cap, ' pos=', AccelPos,
            ' x1=', X1, ' x2=', X2, ' y=', TxtY + 2, ' font=', FontPath);
          Flush(StdErr);
        end;
        if M.Items[I].Enabled then
          DRImageFillRect(ScreenImage, X1, TxtY + 2, X2, TxtY + 3,
            Red(lText), Green(lText), Blue(lText))
        else
          DRImageFillRect(ScreenImage, X1, TxtY + 2, X2, TxtY + 3,
            Red(lTextDis), Green(lTextDis), Blue(lTextDis));
      end;
    end;
  end;
end;

function TCDWidgetSet.DRMenuBarItemAt(WI: TDRMWindowInfo;
  X, Y: LongInt): Integer;
var
  I: Integer;
begin
  Result := -1;
  if (WI = nil) or (WI.MenuHeight <= 0) then Exit;
  if (Y < WI.Top) or (Y >= WI.Top + WI.MenuHeight) then Exit;
  for I := 0 to High(WI.MenuRects) do
    if PtInRect(WI.MenuRects[I], Point(X, Y)) then
      Exit(I);
end;

procedure TCDWidgetSet.DRMenuForwardClick(Sender: TObject);
var
  Original: TMenuItem;
  Owner: TDRMWindowInfo;
begin
  { The popup entries are copies: they carry the address of the TMenuItem
    they stand for in Tag, and clicking the copy must run the original
    action (the copy has no owner that knows about OnClick/actions). }
  if not (Sender is TMenuItem) then Exit;
  Original := TMenuItem(TMenuItem(Sender).Tag);
  if Original <> nil then
  begin
    { Clear the menu-bar highlight of the drop-down's owner now that the
      pick closed it (mouse and keyboard activation both end here). }
    Owner := DRMenuOwnerWindow;
    if Owner <> nil then
      Owner.HoverMenuIndex := -1;
    Original.Click;
  end;
end;

procedure TCDWidgetSet.DRPopupSubMenu(AMenuItem: TMenuItem; X, Y: LongInt);
var
  I, N: Integer;
  Sub, CopyItem: TMenuItem;
  WI: TDRMWindowInfo;
  Toggle: Boolean;
begin
  if AMenuItem = nil then Exit;
  { Pop-ups are never left behind: opening one closes whatever drop-down
    is currently up, and clicking the same top-level entry again toggles
    it closed -- the behaviour of every native menu bar.  Before this,
    each click created a new TCDPopUpMenuForm while the old ones stayed
    visible, so menus stacked up over the window. }
  Toggle := (FMenuPopupOpenFor = Pointer(AMenuItem)) and DRPopupsOpen;
  DRClosePopups;
  FMenuPopupOpenFor := nil;
  if Toggle then Exit;
  { Free the drop-down forms hidden by DRClosePopups and by item clicks;
    they are never reused and would otherwise accumulate for the life of
    the process.  Safe here: the input pump is not inside any of their
    event handlers. }
  if FWindowList <> nil then
    for I := FWindowList.Count - 1 downto 0 do
    begin
      WI := TDRMWindowInfo(FWindowList[I]);
      if (WI = nil) or WI.Visible or (WI.LCLForm = nil) then Continue;
      if not WI.LCLForm.ClassNameIs('TCDPopUpMenuForm') then Continue;
      WI.LCLForm.Free;
    end;
  if FMenuPopup = nil then
    FMenuPopup := TPopupMenu.Create(nil);
  FMenuPopup.Items.Clear;
  N := 0;
  for I := 0 to AMenuItem.Count - 1 do
  begin
    Sub := AMenuItem.Items[I];
    if not Sub.Visible then Continue;
    if Sub.Caption = '-' then Continue;
    CopyItem := TMenuItem.Create(FMenuPopup);
    CopyItem.Caption := Sub.Caption;
    CopyItem.Enabled := Sub.Enabled;
    CopyItem.Checked := Sub.Checked;
    CopyItem.ShortCut := Sub.ShortCut;
    CopyItem.Tag := PtrInt(Sub);
    CopyItem.OnClick := @DRMenuForwardClick;
    FMenuPopup.Items.Add(CopyItem);
    Inc(N);
  end;
  if N = 0 then
  begin
    FMenuPopupOpenFor := nil;
    Exit;
  end;
  FMenuPopup.PopUp(X, Y);
  FMenuPopupOpenFor := Pointer(AMenuItem);
end;

function DRMenuKeyIsMnemonic(AKey: Word): Boolean;
begin
  Result := ((AKey >= VK_A) and (AKey <= VK_Z)) or
            ((AKey >= VK_0) and (AKey <= VK_9));
end;

{ Index among the visible top-level menu entries of the one whose caption
  accelerator matches AKey, or -1.  Mirrors the layout order used by
  DRUpdateMenuGeometry/MenuRects. }
function DRMenuMnemonicIndex(M: TMainMenu; AKey: Word): Integer;
var
  I, Vis, Pos: Integer;
  Cap: string;
  Want: Char;
begin
  Result := -1;
  if (M = nil) or not DRMenuKeyIsMnemonic(AKey) then Exit;
  if (AKey >= VK_A) and (AKey <= VK_Z) then
    Want := Chr(Ord('A') + (AKey - VK_A))
  else
    Want := Chr(Ord('0') + (AKey - VK_0));
  Vis := 0;
  for I := 0 to M.Items.Count - 1 do
  begin
    if not M.Items[I].Visible then Continue;
    Cap := M.Items[I].Caption;
    Pos := DeleteAmpersands(Cap);
    if (Pos > 0) and (Pos <= Length(Cap)) and
       (UpCase(Cap[Pos]) = Want) and M.Items[I].Enabled then
      Exit(Vis);
    Inc(Vis);
  end;
end;

{ Window whose main menu contains the top-level entry whose drop-down is
  currently open.  While a drop-down is up the keyboard focus sits on the
  popup form, so this recovers the owner window for menu-bar navigation. }
function TCDWidgetSet.DRMenuOwnerWindow: TDRMWindowInfo;
var
  I, J: Integer;
  W: TDRMWindowInfo;
  M: TMainMenu;
  lTop: TMenuItem;
begin
  Result := nil;
  if (FWindowList = nil) or (FMenuPopupOpenFor = nil) then Exit;
  lTop := TMenuItem(FMenuPopupOpenFor);
  for I := FWindowList.Count - 1 downto 0 do
  begin
    W := TDRMWindowInfo(FWindowList[I]);
    if (W = nil) or (not W.Visible) or (W.LCLForm = nil) then Continue;
    if W.LCLForm.ClassNameIs('TCDPopUpMenuForm') then Continue;
    M := W.LCLForm.Menu;
    if M = nil then Continue;
    for J := 0 to M.Items.Count - 1 do
      if M.Items[J] = lTop then Exit(W);
  end;
end;

function TCDWidgetSet.DRHandleMenuKey(WI: TDRMWindowInfo; AKey: Word): Boolean;
var
  Owner: TDRMWindowInfo;
  PopupsOpen: Boolean;
  M: TMainMenu;
  I, J, Vis, CurVis, Count, NextVis, Idx: Integer;
  TopItem, NextItem, CurItem: TMenuItem;

  function VisibleItemAt(AIndex: Integer): TMenuItem;
  var
    K, V: Integer;
  begin
    Result := nil;
    V := 0;
    for K := 0 to M.Items.Count - 1 do
    begin
      if not M.Items[K].Visible then Continue;
      if V = AIndex then Exit(M.Items[K]);
      Inc(V);
    end;
  end;

begin
  Result := False;
  PopupsOpen := DRPopupsOpen;
  { Alt+<mnemonic> opens the matching top-level menu; while a drop-down is
    already open it switches to the requested top-level menu instead. }
  if FAltHeld and (not FCtrlHeld) and DRMenuKeyIsMnemonic(AKey) and
     ((not PopupsOpen) or (FMenuPopupOpenFor <> nil)) then
  begin
    if PopupsOpen then
      Owner := DRMenuOwnerWindow
    else
      Owner := WI;
    if (Owner <> nil) and (Owner.LCLForm <> nil) then
    begin
      M := Owner.LCLForm.Menu;
      Idx := DRMenuMnemonicIndex(M, AKey);
      if Idx >= 0 then
      begin
        DRUpdateMenuGeometry(Owner);
        TopItem := VisibleItemAt(Idx);
        if (TopItem <> nil) and (Idx <= High(Owner.MenuRects)) then
        begin
          Owner.HoverMenuIndex := Idx;
          DRRequestFullRepaint;
          DRPopupSubMenu(TopItem, Owner.MenuRects[Idx].Left,
            Owner.Top + Owner.MenuHeight);
          Exit(True);
        end;
      end;
    end;
  end;
  if (not PopupsOpen) or (FMenuPopupOpenFor = nil) then Exit;
  { Left/Right switch between neighbouring top-level menus.  Up/Down, Enter
    and item mnemonics are handled by the drop-down form's key handler. }
  if (AKey = VK_LEFT) or (AKey = VK_RIGHT) then
  begin
    Owner := DRMenuOwnerWindow;
    if (Owner <> nil) and (Owner.LCLForm <> nil) and
       (Owner.LCLForm.Menu <> nil) then
    begin
      M := Owner.LCLForm.Menu;
      DRUpdateMenuGeometry(Owner);
      CurItem := TMenuItem(FMenuPopupOpenFor);
      Count := 0;
      CurVis := -1;
      for I := 0 to M.Items.Count - 1 do
      begin
        if not M.Items[I].Visible then Continue;
        if M.Items[I] = CurItem then CurVis := Count;
        Inc(Count);
      end;
      if (CurVis >= 0) and (Count > 1) then
      begin
        NextVis := CurVis;
        NextItem := nil;
        for J := 1 to Count do
        begin
          if AKey = VK_RIGHT then
          begin
            Inc(NextVis);
            if NextVis >= Count then NextVis := 0;
          end
          else
          begin
            Dec(NextVis);
            if NextVis < 0 then NextVis := Count - 1;
          end;
          TopItem := VisibleItemAt(NextVis);
          if (TopItem <> nil) and (TopItem <> CurItem) and
             TopItem.Enabled and (TopItem.Count > 0) then
          begin
            NextItem := TopItem;
            Break;
          end;
        end;
        if NextItem <> nil then
        begin
          Owner.HoverMenuIndex := NextVis;
          DRRequestFullRepaint;
          if NextVis <= High(Owner.MenuRects) then
            DRPopupSubMenu(NextItem, Owner.MenuRects[NextVis].Left,
              Owner.Top + Owner.MenuHeight);
        end;
      end;
    end;
    Exit(True);
  end;
  { Escape closes the drop-down from here as well so it still works while
    an IME composition or the focused control would consume the key. }
  if AKey = VK_ESCAPE then
  begin
    Owner := DRMenuOwnerWindow;
    DRClosePopups;
    if Owner <> nil then
      Owner.HoverMenuIndex := -1;
    Exit(True);
  end;
end;

const
  DRM_CG_MIN = 0;
  DRM_CG_MAX = 1;
  DRM_CG_RESTORE = 2;
  DRM_CG_CLOSE = 3;

{ One caption button in flat style: no white box, the glyph sits straight on
  the title strip.  A light wash marks the button under the pointer and the
  close button turns red, matching every current desktop.  The glyph is a
  crisp 10x10 pixel shape with a 1px stroke -- the old 2px primitives were
  chunky and produced a non-square "maximise" box and an off-centre X. }
procedure DRDrawCaptionButton(AImg: TLazIntfImage; AWinLeft, ADecorTop: LongInt;
  const ARect: TRect; AKind: Integer; AActive, AHovered: Boolean;
  ABgR, ABgG, ABgB: Byte);
var
  L, T, R, B, GX, GY, I: LongInt;
  FR, FG, FB, GR, GG, GB: Byte;
begin
  if (AImg = nil) or (ARect.Right <= ARect.Left) or
     (ARect.Bottom <= ARect.Top) then Exit;
  L := AWinLeft + ARect.Left;
  T := ADecorTop + ARect.Top;
  R := AWinLeft + ARect.Right;
  B := ADecorTop + ARect.Bottom;

  FR := ABgR; FG := ABgG; FB := ABgB;
  if AHovered then
  begin
    if AKind = DRM_CG_CLOSE then
    begin
      FR := 232; FG := 17; FB := 35;
    end
    else if AActive then
    begin
      FR := 80; FG := 112; FB := 160;
    end
    else
    begin
      FR := 214; FG := 217; FB := 222;
    end;
    DRImageFillRect(AImg, L, T, R, B, FR, FG, FB);
  end;

  if AActive or (AHovered and (AKind = DRM_CG_CLOSE)) then
  begin
    GR := 255; GG := 255; GB := 255;
  end
  else
  begin
    GR := 64; GG := 68; GB := 74;
  end;

  { 10x10 glyph centred in the button (the rect is 22x22, so the margins
    come out even at 6px). }
  GX := L + (R - L - 10) div 2;
  GY := T + (B - T - 10) div 2;

  case AKind of
    DRM_CG_MIN:
      DRImageFillRect(AImg, GX, GY + 5, GX + 10, GY + 6, GR, GG, GB);
    DRM_CG_MAX:
      DRImageFrameRect(AImg, GX, GY, GX + 10, GY + 10, 1, GR, GG, GB);
    DRM_CG_RESTORE:
      begin
        { Back square, then the front square occludes its lower-right
          corner: fill the interior with the button face before outlining
          it, or the back edges show through. }
        DRImageFrameRect(AImg, GX, GY, GX + 8, GY + 8, 1, GR, GG, GB);
        DRImageFillRect(AImg, GX + 3, GY + 3, GX + 9, GY + 9, FR, FG, FB);
        DRImageFrameRect(AImg, GX + 2, GY + 2, GX + 10, GY + 10, 1, GR, GG, GB);
      end;
    DRM_CG_CLOSE:
      for I := 0 to 9 do
      begin
        DRImageFillRect(AImg, GX + I, GY + I, GX + I + 1, GY + I + 1,
          GR, GG, GB);
        DRImageFillRect(AImg, GX + 9 - I, GY + I, GX + 10 - I, GY + I + 1,
          GR, GG, GB);
      end;
  end;
end;

{ One-pixel window border in the caption colour, drawn over the outer edge
  of the client area.  A full or clipped compose ends with this after the
  client image; partial dirty repaints must redraw it too, otherwise the
  blitted client pixels wipe the edge the first time a control repaints
  (a dialog lost its frame right after appearing and regained it on drag). }
procedure DRDrawWindowBorder(WI: TDRMWindowInfo; AImg: TLazIntfImage;
  AActive: Boolean);
var
  CapL, CapT, CapR, WinBottom, R, G, B: LongInt;
begin
  if (WI = nil) or (WI.LCLForm = nil) or (AImg = nil) then Exit;
  CapL := WI.Left;
  CapT := WI.Top - WI.DecorHeight;
  CapR := WI.Left + WI.LCLForm.Width;
  WinBottom := WI.Top + WI.MenuHeight + WI.LCLForm.Height - 1;
  if AActive then
  begin
    R := 58; G := 92; B := 140;
  end
  else
  begin
    R := 196; G := 199; B := 204;
  end;
  DRImageFillRect(AImg, CapL, CapT, CapR, CapT + 1, R, G, B);
  DRImageFillRect(AImg, CapL, WinBottom - 1, CapR, WinBottom, R, G, B);
  DRImageFillRect(AImg, CapL, CapT, CapL + 1, WinBottom, R, G, B);
  DRImageFillRect(AImg, CapR - 1, CapT, CapR, WinBottom, R, G, B);
end;

procedure TCDWidgetSet.DRDrawWindow(WI: TDRMWindowInfo);
var
  LF: TLogFont;
  FontPath: string;
  W, H, Y, SrcX, DstX, SrcY, DstY: LongInt;
  BtnW, BtnH, BtnY, DecorTop, Asc, TxtY, BtnRight: LongInt;
  ShowMin, ShowMax, ShowClose: Boolean;
  TitleR, TitleG, TitleB: Byte;
  TitleColor: TFPColor;
  CapL, CapT, CapR, CapB: LongInt;
  ClientTop: LongInt;
  lFocusPos: TPoint;
  lFX, lFY, lFR, lFB: LongInt;
  lActive, lHoverWin: Boolean;
  lPointer: TPoint;
  lGlyph: Integer;
begin
  if (WI = nil) or (WI.LCLForm = nil) or (ScreenImage = nil) then Exit;

  CapL := WI.Left;
  CapT := WI.Top - WI.DecorHeight;
  CapR := WI.Left + WI.LCLForm.Width;
  CapB := WI.Top;

  { Menu strip, if the form carries a TMainMenu.  Re-laid out here because
    the caption set can change after the window was created. }
  if (WI.DecorHeight > 0) then
    DRUpdateMenuGeometry(WI);
  ClientTop := WI.Top + WI.MenuHeight;

  { Title strip. }
  if (WI.DecorHeight > 0) and (WI.LCLForm.Width > 0) then
  begin
    { Standard caption colours: an active blue-grey bar with white text,
      an inactive light bar with dark text. }
    if WI = FKeyboardFocus then
    begin
      TitleR := 58; TitleG := 92; TitleB := 140;
      TitleColor := colWhite;
    end
    else
    begin
      TitleR := 196; TitleG := 199; TitleB := 204;
      TitleColor := colBlack;
    end;
    DRImageFillRect(ScreenImage, CapL, CapT, CapR, CapB,
      TitleR, TitleG, TitleB);

    { Standard caption buttons, right to left: close, maximise, minimise.
      These live inside the strip, so they follow it when the window moves.
      A dialog (bsDialog/bsSingle) gets only the close button and no
      minimise/maximise, exactly like a native message box; hidden buttons
      keep an empty rect so the hit test in DRHandleInput cannot reach
      them. }
    BtnW := 22;
    BtnH := WI.DecorHeight - 8;
    if BtnH < 8 then BtnH := 8;
    BtnY := 4;
    DecorTop := CapT;

    ShowClose := biSystemMenu in WI.LCLForm.BorderIcons;
    ShowMin := ShowClose and (biMinimize in WI.LCLForm.BorderIcons) and
      (WI.LCLForm.BorderStyle in [bsSizeable, bsSizeToolWin]);
    ShowMax := ShowClose and (biMaximize in WI.LCLForm.BorderIcons) and
      (WI.LCLForm.BorderStyle in [bsSizeable, bsSizeToolWin]);

    WI.CloseBtnRect := Rect(0, 0, 0, 0);
    WI.MaxBtnRect := Rect(0, 0, 0, 0);
    WI.MinBtnRect := Rect(0, 0, 0, 0);
    BtnRight := WI.LCLForm.Width - 4;
    if ShowClose then
    begin
      WI.CloseBtnRect := Rect(BtnRight - BtnW, BtnY, BtnRight, BtnY + BtnH);
      Dec(BtnRight, BtnW + 2);
    end;
    if ShowMax then
    begin
      WI.MaxBtnRect := Rect(BtnRight - BtnW, BtnY, BtnRight, BtnY + BtnH);
      Dec(BtnRight, BtnW + 2);
    end;
    if ShowMin then
      WI.MinBtnRect := Rect(BtnRight - BtnW, BtnY, BtnRight, BtnY + BtnH);

    { Title text: the FreeType drawer takes a baseline, so drop the
      caption text from the vertical middle of the strip. }
    FillChar(LF, SizeOf(LF), 0);
    LF.lfHeight := -13;
    StrPCopy(LF.lfFaceName, 'default');
    FontPath := BackendGetFontPath(LF, '');
    if FontPath <> '' then
    begin
      Asc := CDWLFontAscentOf(FontPath, 11);
      if Asc <= 0 then Asc := 12;
      TxtY := DecorTop + (WI.DecorHeight + Asc) div 2;
      WLDualTextOut(ScreenDC, WI.Left + 8, TxtY, WI.Title, FontPath, 11,
        TitleColor);
    end;

    { Button faces and glyphs, drawn straight into the framebuffer.  Hover
      comes straight from the pointer cache: every pointer move already
      repaints, so no extra state is needed. }
    lActive := (WI = FKeyboardFocus);
    lPointer := Point(FPointerX - WI.Left, FPointerY - DecorTop);
    lHoverWin := (DRWindowAt(FPointerX, FPointerY) = WI);

    if ShowMin then
      DRDrawCaptionButton(ScreenImage, WI.Left, DecorTop, WI.MinBtnRect,
        DRM_CG_MIN, lActive,
        lHoverWin and PtInRect(WI.MinBtnRect, lPointer),
        TitleR, TitleG, TitleB);
    if ShowMax then
    begin
      if WI.Maximized then lGlyph := DRM_CG_RESTORE
      else lGlyph := DRM_CG_MAX;
      DRDrawCaptionButton(ScreenImage, WI.Left, DecorTop, WI.MaxBtnRect,
        lGlyph, lActive,
        lHoverWin and PtInRect(WI.MaxBtnRect, lPointer),
        TitleR, TitleG, TitleB);
    end;
    if ShowClose then
      DRDrawCaptionButton(ScreenImage, WI.Left, DecorTop, WI.CloseBtnRect,
        DRM_CG_CLOSE, lActive,
        lHoverWin and PtInRect(WI.CloseBtnRect, lPointer),
        TitleR, TitleG, TitleB);
  end;

  { Menu strip sits between the caption and the client image. }
  if WI.MenuHeight > 0 then
    DRDrawMenuBar(WI, CapB);

  { Client image: copy rows directly, honouring the window's screen origin.
    Both images are packed A8R8G8B8 (BGRA in memory), which matches DRM
    XRGB8888 on little-endian hosts.  The image starts below the caption
    strip *and* the menu strip, so its top row lands at ClientTop. }
  if (WI.Image <> nil) and (WI.Left < DRM.Width) and (ClientTop < DRM.Height) then
  begin
    { Clip both ends in screen space.  A negative WI.Left used to produce a
      negative destination pointer (writing before the framebuffer line) and
      took the source from column 0, so the visible part was the window's
      left edge while its right side vanished -- the reverse of what should
      be shown.  Skip the off-screen source columns instead. }
    SrcX := 0;
    DstX := WI.Left;
    if DstX < 0 then
    begin
      SrcX := -DstX;
      DstX := 0;
    end;
    W := WI.Image.Width - SrcX;
    if W < 0 then W := 0;
    if DstX + W > DRM.Width then W := DRM.Width - DstX;
    if W < 0 then W := 0;
    H := WI.Image.Height;
    if ClientTop + H > DRM.Height then H := DRM.Height - ClientTop;
    if DRClipOn then
    begin
      { Clip columns to the active region. }
      if DstX < DRClipL then
      begin
        Inc(SrcX, DRClipL - DstX);
        Dec(W, DRClipL - DstX);
        DstX := DRClipL;
      end;
      if DstX + W > DRClipR then W := DRClipR - DstX;
      { Row range: image row Y maps to screen row ClientTop + Y. }
      SrcY := 0;
      DstY := ClientTop;
      if DstY < DRClipT then
      begin
        Inc(SrcY, DRClipT - DstY);
        Dec(H, DRClipT - DstY);
        DstY := DRClipT;
      end;
      if DstY + H > DRClipB then H := DRClipB - DstY;
      if (W > 0) and (H > 0) then
        for Y := 0 to H - 1 do
          Move(PByte(PtrUInt(WI.Image.GetDataLineStart(SrcY + Y)) +
            PtrUInt(SrcX) * 4)^,
            PByte(PtrUInt(ScreenImage.GetDataLineStart(DstY + Y)) +
              PtrUInt(DstX) * 4)^,
            W * 4);
    end
    else if W > 0 then
      for Y := 0 to H - 1 do
        if ClientTop + Y >= 0 then
          Move(PByte(PtrUInt(WI.Image.GetDataLineStart(Y)) + PtrUInt(SrcX) * 4)^,
            PByte(PtrUInt(ScreenImage.GetDataLineStart(ClientTop + Y)) +
              PtrUInt(DstX) * 4)^,
            W * 4);
  end;

  { Keyboard (Tab) focus ring for a standard LCL button. Such buttons paint
    themselves, so neither the customdrawn drawer nor RenderWinControl sees
    them; draw the ring straight onto the composited screen image instead.
    Only CDFocusedButton (set by Tab navigation) qualifies -- a pointer click
    or Return/Space clears it, so the ring never lingers after a click. }
  if CDKeyboardNavFocus and (CDFocusedButton <> nil) and
     (GetParentForm(CDFocusedButton) = WI.LCLForm) and
     CDFocusedButton.Visible and CDFocusedButton.Enabled then
  begin
    lFocusPos := FindControlPositionRelativeToTheForm(CDFocusedButton);
    lFX := WI.Left + lFocusPos.X;
    lFY := ClientTop + lFocusPos.Y;
    lFR := lFX + CDFocusedButton.Width;   { DRImageFrameRect uses half-open bounds }
    lFB := lFY + CDFocusedButton.Height;
    { 2px accent orange ring, drawn straight into the composited frame. }
    DRImageFrameRect(ScreenImage, lFX, lFY, lFR, lFB, 2, 255, 132, 10);
  end;

  { One-pixel frame around the whole window -- caption strip included -- in
    the caption colour.  Without it the client area has no edge where it
    meets the desktop, so a dialog looks like a floating white rectangle
    and the title strip looks pasted on.  Drawn last so the client image
    cannot cover it. }
  DRDrawWindowBorder(WI, ScreenImage, WI = FKeyboardFocus);
end;

{ ------------------------------------------------------------------
  Built-in pinyin IME: candidate window and text delivery.

  A DRM/KMS widgetset has no display server, so there is no XIM or
  text-input protocol to carry an ibus/fcitx session, and no panel process
  to own the candidate list.  The widgetset therefore draws the candidate
  strip into the same framebuffer image as the title bar, and hands the
  chosen character to LCL through IntfUTF8KeyPress - the very entry point
  gtk2/win32 use for UTF-8 input, so the edit control treats it exactly
  like a keystroke (caret, selection and undo stay consistent). }

function TCDWidgetSet.DRTextPixels(const S: string; AAsciiW, ACjkW: LongInt): LongInt;
var
  I: Integer;
  B: Byte;
begin
  Result := 0;
  I := 1;
  while I <= Length(S) do
  begin
    B := Byte(S[I]);
    if B < $80 then
    begin
      Inc(Result, AAsciiW);
      Inc(I);
    end
    else if B >= $E0 then
    begin
      { Three-byte UTF-8: CJK, punctuation, most of what an IME commits. }
      Inc(Result, ACjkW);
      Inc(I, 3);
    end
    else
    begin
      Inc(Result, AAsciiW);
      Inc(I, 2);
    end;
  end;
end;

procedure TCDWidgetSet.DRSendUTF8(WI: TDRMWindowInfo; const S: string);
var
  Target, LCLTarget, IntfTarget: TWinControl;
  CDWin: TCDWinControl;
  Key: string;
  Ch: TUTF8Char;
  I, N: Integer;
begin
  if (WI = nil) or (WI.LCLForm = nil) or (S = '') then Exit;
  { Deliver through the same target the physical-key path uses. GetFocusedControl
    returns the injected TCDIntfEdit (which really inserts text); LCLForm.ActiveControl
    is the LCL TEdit wrapper, whose IntfUTF8KeyPress only fires OnUTF8KeyPress and
    does not modify the injected control's text. Sending a whole multi-character
    word to the wrapper lost everything after the first two characters. }
  Target := WI.GetFocusedControl;
  if Target = nil then Target := WI.LCLForm;
  LCLTarget := nil;
  IntfTarget := nil;
  if IsIntfControl(Target) then
  begin
    IntfTarget := Target;
    LCLTarget := Target.Parent;
  end
  else
  begin
    { The grid's in-place editor is a plain LCL TCustomEdit (TStringCellEditor)
      that the grid focuses from the LCL side, so FocusedIntfControl is never
      set and GetFocusedControl hands back the wrapper. Its text lives in the
      injected TCDIntfEdit hanging off the handle: deliver there, otherwise
      IntfUTF8KeyPress only fires OnUTF8KeyPress and the committed word never
      reaches the control -- in a cell it looked like the IME dropped the word,
      and the caret stayed where it was because no text was inserted. }
    LCLTarget := Target;
    if (Target is TCustomEdit) and Target.HandleAllocated then
    begin
      CDWin := TCDWinControl(Target.Handle);
      if CDWin <> nil then
        IntfTarget := CDWin.CDControl;
    end;
  end;
  if IntfTarget = nil then IntfTarget := Target;
  { IntfUTF8KeyPress takes a var TUTF8Char, which LCL declares as String[7].
    A whole committed word (e.g. 中国人 = 9 bytes) is truncated to 7 bytes on
    that assignment, so only the first two characters survived. Deliver one
    UTF-8 code point at a time; each is at most 4 bytes and fits intact. }
  Key := S;
  I := 1;
  while I <= Length(Key) do
  begin
    if Byte(Key[I]) < $80 then N := 1
    else if Byte(Key[I]) < $E0 then N := 2
    else if Byte(Key[I]) < $F0 then N := 3
    else N := 4;
    Ch := Copy(Key, I, N);
    IntfTarget.IntfUTF8KeyPress(Ch, 1, False);
    if (LCLTarget <> nil) and (LCLTarget <> IntfTarget) then
      LCLTarget.IntfUTF8KeyPress(Ch, 1, False);
    Inc(I, N);
  end;
end;

{ Is AControl a text input the IME can hang a candidate strip under?
  TCustomEdit covers TEdit, TMemo, TSpinEdit, TLabeledEdit and every other
  edit descendant.  An editable TCustomComboBox is a plain TWinControl in the
  LCL, but the widgetset backs it with an injected TCDIntfComboBox -- which is
  a TCDEdit -- so it takes text as well and the strip has to follow its caret
  instead of staying where it was last opened. }
function TCDWidgetSet.DRIMETextInput(AControl: TWinControl): Boolean;
begin
  Result := False;
  if AControl = nil then Exit;
  if AControl is TCustomEdit then Exit(True);
  Result := (AControl is TCustomComboBox)
    and TCustomComboBox(AControl).Style.HasEditBox;
end;

{ First focused text input inside AControl, depth first.  CustomDrawn does
  not always keep Form.ActiveControl in sync (the widgetset's SetFocus path
  is thin), so the caret anchor falls back to the control that actually has
  the focus flag. }
function TCDWidgetSet.DRFindFocusedTextInput(AControl: TWinControl): TWinControl;
var
  I: Integer;
  Child: TWinControl;
begin
  Result := nil;
  if AControl = nil then Exit;
  if AControl.Focused and DRIMETextInput(AControl) then Exit(AControl);
  for I := 0 to AControl.ControlCount - 1 do
  begin
    if not (AControl.Controls[I] is TWinControl) then Continue;
    Child := TWinControl(AControl.Controls[I]);
    Result := DRFindFocusedTextInput(Child);
    if Result <> nil then Exit;
  end;
end;

{ Text of the caret's line up to the caret, plus the caret's row, exactly as
  the injected control holds them.  The LCL keeps SelStart in sync for
  TCustomEdit, but not for TCustomComboBox: the combo's editing state lives
  only in the widgetset, so reading SelStart there left the strip at the start
  of the text.  Returns False when the control has no injected TCDEdit; the
  caller then falls back to the LCL caret properties. }
function TCDWidgetSet.DRIMECaretBefore(AControl: TWinControl;
  out AText: string; out ARow: Integer): Boolean;
var
  CD: TCDControl;
begin
  Result := False;
  AText := '';
  ARow := 0;
  if (AControl = nil) or not AControl.HandleAllocated then Exit;
  CD := TCDWinControl(AControl.Handle).CDControl;
  if not (CD is TCDEdit) then Exit;
  ARow := TCDEdit(CD).CaretPos.Y;
  AText := UTF8Copy(TCDEdit(CD).GetCurrentLine, 1, TCDEdit(CD).CaretPos.X);
  Result := True;
end;

{ Where the candidate window should hang: at the insertion point of the
  focused text control, so it follows what the user is editing rather than
  wherever the mouse happens to rest.  The caret is reconstructed from
  SelStart plus the measured width of the text before it - the same way the
  edit control places it - and returned in screen coordinates. }
function TCDWidgetSet.DRIMEAnchor(out P: TPoint): Boolean;
var
  WI, CandidateWI: TDRMWindowInfo;
  C, Probe: TWinControl;
  Before: string;
  Row, X, W, LineH, I: LongInt;
  CC: TControlCanvas;
  Pt: TPoint;
  Ctrl: TControl;
begin
  Result := False;
  P := Point(0, 0);
  WI := FKeyboardFocus;
  { Never pick the window under the mouse here: while the soft keyboard is
    up the pointer is over the overlay, and using its position made the
    candidate strip jump around with the cursor.  Walk the windows instead
    and take the topmost one that actually owns a text input. }
  if WI = nil then
  begin
    if FWindowList <> nil then
      for I := FWindowList.Count - 1 downto 0 do
      begin
        CandidateWI := TDRMWindowInfo(FWindowList[I]);
        if (CandidateWI = nil) or (CandidateWI.LCLForm = nil) or
           not CandidateWI.LCLForm.Visible then Continue;
        Probe := CandidateWI.LCLForm.ActiveControl;
        if not DRIMETextInput(Probe) then
          Probe := DRFindFocusedTextInput(CandidateWI.LCLForm);
        if DRIMETextInput(Probe) then
        begin
          WI := CandidateWI;
          Break;
        end;
      end;
  end;
  if (WI = nil) or (WI.LCLForm = nil) then Exit;

  C := WI.LCLForm.ActiveControl;
  if not DRIMETextInput(C) then C := DRFindFocusedTextInput(WI.LCLForm);
  if not DRIMETextInput(C) then
  begin
    if DRIMELog then
      WriteLn(StdErr, 'DRM ime anchor: no text input (active=',
        PtrUInt(WI.LCLForm.ActiveControl), ')');
    Exit;
  end;

  X := 4;                                  { edit border + inner padding }
  W := 0;
  Row := 0;
  Before := '';
  if not DRIMECaretBefore(C, Before, Row) then
  begin
    { Control without an injected edit: use the LCL caret, which every
      TCustomEdit maintains. }
    Row := 0;
    if C is TCustomEdit then
      Before := UTF8Copy(TCustomEdit(C).Text, 1, TCustomEdit(C).SelStart);
  end;
  LineH := 0;
  if (Before <> '') or (C is TCustomMemo) then
  begin
    CC := TControlCanvas.Create;
    try
      CC.Control := C;
      CC.Font.Assign(C.Font);
      if Before <> '' then W := CC.TextWidth(Before);
      if C is TCustomMemo then LineH := CC.TextHeight('Wg') + 2;
    finally
      CC.Free;
    end;
  end;
  if W > 0 then Inc(X, W);
  if LineH < 8 then LineH := Abs(C.Font.Height) + 2;

  { Walk Left/Top up to the form instead of asking ClientToScreen: on this
    backend the widgetset's screen mapping came back as plain client
    coordinates, which parked the candidate strip in the screen corner. }
  Pt := Point(0, 0);
  Ctrl := C;
  while (Ctrl <> nil) and (Ctrl <> WI.LCLForm) do
  begin
    Inc(Pt.X, Ctrl.Left);
    Inc(Pt.Y, Ctrl.Top);
    Ctrl := Ctrl.Parent;
  end;
  { ClientToScreen adds MenuHeight for the same form handle: the LCL client
    area starts below the self-drawn menu bar.  Leaving it out put the
    candidate strip MenuHeight pixels too high, overlapping the edit. }
  if C is TCustomMemo then
    { A memo writes several lines, so the strip belongs under the caret's
      line and not under the whole control. }
    P := Point(WI.Left + Pt.X + X,
      WI.Top + WI.MenuHeight + Pt.Y + 4 + (Row + 1) * LineH)
  else
    P := Point(WI.Left + Pt.X + X,
      WI.Top + WI.MenuHeight + Pt.Y + C.Height);
  { Remember the caret anchor. A click on the candidate strip itself takes
    focus off the edit control, after which this function fails; DRDrawIME
    then reuses the cached point instead of jumping to the pointer. }
  FLastIMEAnchor := P;
  FLastIMEAnchorValid := True;
  if DRIMELog then
    WriteLn(StdErr, 'DRM ime anchor: ctl=', C.ClassName, ' row=', Row,
      ' before="', Before, '" w=', W, ' -> ', P.X, ',', P.Y);
  Result := True;
end;

procedure TCDWidgetSet.DRDrawIME;
const
  PAD = 7;
  LINEH = 20;
var
  LF: TLogFont;
  FontPath: string;
  Asc, I, N, Pages, X, Y, W, H, LineW, PanelTop: LongInt;
  Line1, Line2, Num, Glyph: string;
  Anchor: TPoint;
begin
  if not DRIMEChinese then Exit;
  if ScreenImage = nil then Exit;

  FillChar(LF, SizeOf(LF), 0);
  LF.lfHeight := -15;
  StrPCopy(LF.lfFaceName, 'default');
  FontPath := BackendGetFontPath(LF, '');
  if FontPath = '' then Exit;
  Asc := CDWLFontAscentOf(FontPath, 11);
  if Asc <= 0 then Asc := 11;

  { Mode tag in the bottom-right corner: Chinese mode and the active scheme
    must be visible before the first key is pressed.  Blue for pinyin,
    green for wubi; distinct glyphs so it reads without colour too. }
  case DRIMEScheme of
    imsWubi:
      begin
        DRImageFillRect(ScreenImage, DRM.Width - 32, DRM.Height - 28,
          DRM.Width - 8, DRM.Height - 6, 40, 110, 62);
        Glyph := '五';
      end;
    else
      begin
        DRImageFillRect(ScreenImage, DRM.Width - 32, DRM.Height - 28,
          DRM.Width - 8, DRM.Height - 6, 58, 92, 140);
        Glyph := '拼';
      end;
  end;
  { Centre the glyph horizontally in the 24 px tag block: a CJK advance is
    15 px at 11 pt (DRTextPixels' metric), so the pen starts at
    (24 - 15) div 2 = 4 px from the block's left edge.  The old -27/+6 offset
    left 7 px on the left and only 3 px on the right. }
  if ScreenDC <> nil then
    WLDualTextOut(ScreenDC, DRM.Width - 28, DRM.Height - 11, Glyph,
      FontPath, 11, colWhite);

  if DRIMEPreedit = '' then Exit;

  Line1 := DRIMECurrentSyllable;
  if DRIMETail <> '' then
  begin
    if Line1 <> '' then Line1 := Line1 + ' ' + DRIMETail
    else Line1 := DRIMETail;
  end;
  if Line1 = '' then Line1 := DRIMEPreedit;

  N := DRIMEPageCount;
  Pages := (DRIMECandidates.Count + DRIME_PAGE_SIZE - 1) div DRIME_PAGE_SIZE;
  Line2 := '';
  for I := 0 to N - 1 do
  begin
    if I = 9 then Num := '0' else Num := IntToStr(I + 1);
    if Line2 <> '' then
    begin
      { The wubi scheme mixes pinyin in, so its candidates form one block
        inside the strip.  Vertical bars fence it off, so a numbered slot
        that would send a hanzi from the other table is recognisable at a
        glance. }
      if ((DRIMEWubiCount > 0) and
          (DRIMEPageStart + I = DRIMEWubiStart)) or
         ((DRIMEWubiCount > 0) and
          (DRIMEPageStart + I = DRIMEWubiStart + DRIMEWubiCount)) then
        Line2 := Line2 + ' |  '
      else
        Line2 := Line2 + '  ';
    end;
    Line2 := Line2 + Num + DRIMECandidates[DRIMEPageStart + I];
  end;
  if Line2 = '' then
  begin
    if DRIMEScheme = imsPinyin then Line2 := '(无此拼音)'
    else Line2 := '(无此五笔码)';
  end;
  if Pages > 1 then
    Line1 := Line1 + '   ' + IntToStr(DRIMEPage + 1) + '/' + IntToStr(Pages);

  LineW := DRTextPixels(Line1, 8, 15);
  I := DRTextPixels(Line2, 8, 15);
  if I > LineW then LineW := I;
  W := LineW + PAD * 2;
  if W < 130 then W := 130;
  { Room for the scheme tag painted at the right edge of the strip. }
  W := W + 30;
  H := PAD * 2 + LINEH * 2;

  { Under the caret of the control being edited; a cached caret is used if
    the control loses focus, and the strip is hidden (not hung off the
    pointer) while the soft keyboard is active.  Flips above when the
    screen ends.  The anchor sits on the edit's bottom edge, so keep a
    6 px gap: the strip must never cover the control it belongs to. }
  if DRIMEAnchor(Anchor) then
  begin
    X := Anchor.X + 2;
    Y := Anchor.Y + 6;
  end
  else if FLastIMEAnchorValid then
  begin
    { The candidate strip is not an LCL window: pressing it leaves keyboard
      focus on the form and DRIMEAnchor fails. Keep the strip over the caret
      it was opened at rather than letting it trail the mouse pointer. }
    X := FLastIMEAnchor.X + 2;
    Y := FLastIMEAnchor.Y + 6;
  end
  else if FSoftKeyboardActive then
  begin
    { Clicking a soft key moves LCL focus off the edit, so DRIMEAnchor can
      fail while the panel is up.  Hiding the strip here made pinyin look
      dead ("cannot type Chinese").  Pin it to the stretched-out area just
      above the panel instead: stable, never tied to the mouse pointer, and
      restored to the caret as soon as a text control regains focus. }
    X := FSoftPanelRect.Left + (FSoftPanelRect.Right - FSoftPanelRect.Left - W) div 2;
    Y := FSoftPanelRect.Top - H - 6;
  end
  else
  begin
    X := FPointerX + 18;
    Y := FPointerY + 22;
  end;
  if X + W > DRM.Width - 4 then X := DRM.Width - W - 4;
  if Y + H > DRM.Height - 4 then Y := Y - H - 30;
  if X < 4 then X := 4;
  if Y < 4 then Y := 4;

  { While the on-screen keyboard is up, keep the candidates above its panel
    wherever the user has dragged it. }
  if FSoftKeyboardActive and (FSoftPanelRect.Top > 0) then
  begin
    PanelTop := FSoftPanelRect.Top;
    if Y + H > PanelTop - 6 then
    begin
      Y := PanelTop - H - 6;
      if Y < 4 then Y := 4;
    end;
  end;

  DRImageFillRect(ScreenImage, X, Y, X + W, Y + H, 252, 252, 250);
  DRImageFrameRect(ScreenImage, X, Y, X + W, Y + H, 1, 70, 70, 74);

  { Scheme tag on the right edge of the strip: 拼 for pinyin, 五 for wubi,
    in the same colours as the always-on corner tag so the active scheme is
    readable at the point of typing, not only in the screen corner.  The
    glyph is centred in the block with a 3-5 px margin on every side. }
  case DRIMEScheme of
    imsWubi:
      begin
        DRImageFillRect(ScreenImage, X + W - 28, Y + 3, X + W - 4,
          Y + 3 + LINEH, 40, 110, 62);
        Glyph := '五';
      end;
    else
      begin
        DRImageFillRect(ScreenImage, X + W - 28, Y + 3, X + W - 4,
          Y + 3 + LINEH, 58, 92, 140);
        Glyph := '拼';
      end;
  end;

  if DRIMELog then
    WriteLn(StdErr, 'DRM ime: anchor=', Anchor.X, ',', Anchor.Y,
      ' box=', X, ',', Y, ' ', W, 'x', H, ' pre="', DRIMEPreedit,
      '" cand=', DRIMECandidates.Count);
  if ScreenDC <> nil then
  begin
    { The glyph's ink box is ~14 px high at 11 pt while the tag block is
      20 px; with the baseline at +6+Asc the ink touched the bottom edge.
      3 px above/below centres it in the block.  Horizontally the block is
      24 px wide and the CJK advance 15 px, so the pen sits 4 px in from the
      block's left edge for an even 5 px ink margin on both sides. }
    WLDualTextOut(ScreenDC, X + W - 24, Y + 3 + Asc, Glyph, FontPath, 11,
      colWhite);
    WLDualTextOut(ScreenDC, X + PAD, Y + PAD + Asc, Line1, FontPath, 11,
      TColorToFPColor(RGBToColor(0, 64, 160)));
    WLDualTextOut(ScreenDC, X + PAD, Y + PAD + LINEH + Asc, Line2, FontPath, 11,
      TColorToFPColor(RGBToColor(20, 20, 20)));
  end;
end;

procedure TCDWidgetSet.DRComposeAndPresent;
var
  I, Y, W, H, Asc: LongInt;
  WI, TopMost: TDRMWindowInfo;
  R: TRect;
  LF: TLOGFONT;
  FontPath: string;
  ProfT0: QWord;
begin
  if (DRM = nil) or (ScreenImage = nil) then Exit;
  if DRProfEnabled then ProfT0 := DRNowUs;

  { Any canvas state left behind by a previous form render (window origin,
    clip region) must not leak into the composition: reset it, then paint
    the desktop with a direct fill. }
  if ScreenDC <> nil then
  begin
    ScreenDC.WindowOrg := Point(0, 0);
    ScreenDC.BaseWindowOrg := Point(0, 0);
    ScreenDC.Clipping := False;
  end;
  DRImageFillRect(ScreenImage, 0, 0, DRM.Width, DRM.Height, 96, 112, 128);

  { Compose in two passes: ordinary windows in list order, then the window
    that owns the input (a bsNone pop-up or the modal form) last.  Drawing
    strictly in list order let a drop-down or a dialog end up underneath a
    window it had opened from -- see DRTopMostWindow. }
  if FWindowList <> nil then
  begin
    TopMost := DRTopMostWindow;
    for I := 0 to FWindowList.Count - 1 do
    begin
      WI := TDRMWindowInfo(FWindowList[I]);
      if (WI <> nil) and WI.Visible and (WI <> TopMost) then DRDrawWindow(WI);
    end;
    if (TopMost <> nil) and TopMost.Visible then DRDrawWindow(TopMost);
  end;

  { Taskbar: one entry per minimised window, along the bottom edge.
    ScreenDC.TextOut raises ENotImplemented on this backend, so the label
    must go through the same FreeType path as titles and menus. }
  FillChar(LF, SizeOf(LF), 0);
  LF.lfHeight := -11;
  StrPCopy(LF.lfFaceName, 'default');
  FontPath := BackendGetFontPath(LF, '');
  if FontPath <> '' then
  begin
    Asc := CDWLFontAscentOf(FontPath, 11);
    if Asc <= 0 then Asc := 9;
  end;
  SetLength(FTaskRects, 0);
  SetLength(FTaskWIs, 0);
  if FWindowList <> nil then
    for I := 0 to FWindowList.Count - 1 do
    begin
      WI := TDRMWindowInfo(FWindowList[I]);
      { Only minimise creates a taskbar entry.  A form hidden by Hide/Close
        must vanish completely -- showing it here was the "small Form2 box"
        in the lower-left corner after Close/Hide. }
      if (WI = nil) or WI.Visible or (not WI.Minimized) or
         (WI.LCLForm = nil) or (WI.DecorHeight = 0) then Continue;
      R := Rect(8 + Length(FTaskRects) * 168, DRM.Height - 30,
        8 + Length(FTaskRects) * 168 + 160, DRM.Height - 4);
      DRImageFillRect(ScreenImage, R.Left, R.Top, R.Right, R.Bottom,
        240, 240, 240);
      DRImageFrameRect(ScreenImage, R.Left, R.Top, R.Right, R.Bottom,
        1, 24, 24, 24);
      if (ScreenDC <> nil) and (FontPath <> '') then
        WLDualTextOut(ScreenDC, R.Left + 6, R.Top + 4 + Asc, WI.Title,
          FontPath, 11, colBlack);
      SetLength(FTaskRects, Length(FTaskRects) + 1);
      SetLength(FTaskWIs, Length(FTaskWIs) + 1);
      FTaskRects[High(FTaskRects)] := R;
      FTaskWIs[High(FTaskWIs)] := WI;
    end;

  { On-screen keyboard and its toggle button.  Drawn after taskbar/windows,
    before the cursor and the IME strip, so the panel stays clickable while
    the candidate window remains readable. }
  DRDrawSoftKeyboard;

  { Snapshot the composed frame before the software cursor is added.  A
    plain mouse move restores from this snapshot and redraws only the arrow,
    instead of recomposing and copying the whole framebuffer. }
  if (FCleanScreen <> nil) and (FCleanScreen.Width = ScreenImage.Width) and
     (FCleanScreen.Height = ScreenImage.Height) and (ScreenImage.Height > 1) then
  begin
    for Y := 0 to ScreenImage.Height - 1 do
      Move(PByte(ScreenImage.GetDataLineStart(Y))^,
        PByte(FCleanScreen.GetDataLineStart(Y))^,
        PtrUInt(ScreenImage.Width) * 4);
    FCleanScreenValid := True;
  end
  else
    FCleanScreenValid := False;

  { Software cursor: standard arrow pointer, hot spot on its tip.  Drawn
    last so it is never covered by window chrome.  Only shown while a
    mouse-class device is attached: touch-only panels get no arrow. }
  if FMousePresent then
    DRCursorDrawArrow(ScreenImage, FPointerX, FPointerY);

  { IME candidate window on top of everything: it follows the pointer, so
    the cursor must not end up on top of it. }
  DRDrawIME;

  { Diagnostics: dump the composed frame and the window geometry when
    DRMKMS_DUMP is set, so problems can be diagnosed from exact pixels
    instead of photographs of the panel. }
  if DRMDumpEnabled then
  begin
    WriteLn(StdErr, 'DRM frame: screen=', DRM.Width, 'x', DRM.Height,
      ' pointer=', FPointerX, ',', FPointerY,
      ' focus=', PtrUInt(FKeyboardFocus));
    if FWindowList <> nil then
      for I := 0 to FWindowList.Count - 1 do
      begin
        WI := TDRMWindowInfo(FWindowList[I]);
        if WI = nil then Continue;
        WriteLn(StdErr, '  win', I, ' left=', WI.Left, ' top=', WI.Top,
          ' w=', WI.LCLForm.Width, ' h=', WI.LCLForm.Height,
          ' decor=', WI.DecorHeight, ' vis=', WI.Visible,
          ' img=', WI.Image.Width, 'x', WI.Image.Height,
          ' min=', WI.MinBtnRect.Left, ',', WI.MinBtnRect.Top,
          ' max=', WI.MaxBtnRect.Left, ' close=', WI.CloseBtnRect.Left,
          ' title=', WI.Title);
      end;
    if ScreenImage.Height > 1 then
      DRMDumpFrame(PByte(ScreenImage.GetDataLineStart(0)),
        PtrUInt(ScreenImage.GetDataLineStart(1)) -
        PtrUInt(ScreenImage.GetDataLineStart(0)),
        ScreenImage.Width, ScreenImage.Height);
  end;

  DRM.Present(PByte(ScreenImage.GetDataLineStart(0)),
    DRM.Width * 4, DRM.Width, DRM.Height);
  FDrawnCursorX := FPointerX;
  FDrawnCursorY := FPointerY;
  FCursorOnlyRepaint := False;
  if DRProfEnabled then
  begin
    Inc(DRProfComposeUs, DRNowUs - ProfT0);
    Inc(DRProfComposeN);
  end;
end;

{ Fast path for pointer movement: restore the old cursor box from the clean
  snapshot, draw the arrow at the new position, and write back only the
  bounding box of the old and new cursor rectangles. }
function TCDWidgetSet.DRPresentCursorMove: Boolean;
const
  CURSOR_BOX = 20;
var
  OldX, OldY, NewX, NewY, ULeft, UTop, URight, UBottom,
  EraseL, EraseR, EraseT, EraseB, Row: LongInt;
  ProfT0: QWord;
begin
  Result := False;
  if DRProfEnabled then ProfT0 := DRNowUs;
  if (DRM = nil) or (ScreenImage = nil) or (FCleanScreen = nil) or
     (not FCleanScreenValid) or (not FMousePresent) or DRIMEChinese then
    Exit;
  OldX := FDrawnCursorX;
  OldY := FDrawnCursorY;
  NewX := FPointerX;
  NewY := FPointerY;
  if (OldX < 0) or (OldY < 0) then Exit;
  if (OldX = NewX) and (OldY = NewY) then Exit;

  { Erase the previous arrow from the composed image. }
  EraseL := OldX;
  EraseR := OldX + CURSOR_BOX;
  EraseT := OldY;
  EraseB := OldY + CURSOR_BOX;
  if EraseL < 0 then EraseL := 0;
  if EraseT < 0 then EraseT := 0;
  if EraseR > ScreenImage.Width then EraseR := ScreenImage.Width;
  if EraseB > ScreenImage.Height then EraseB := ScreenImage.Height;
  if (EraseL < EraseR) and (EraseT < EraseB) then
    for Row := EraseT to EraseB - 1 do
      Move(PByte(FCleanScreen.GetDataLineStart(Row) + EraseL * 4)^,
        PByte(ScreenImage.GetDataLineStart(Row) + EraseL * 4)^,
        PtrUInt(EraseR - EraseL) * 4);

  DRCursorDrawArrow(ScreenImage, NewX, NewY);

  { When the two boxes overlap, one bounding-box write is cheapest.
    For a fast jump they are separate: write each box instead of the wide
    rectangle spanning them. }
  if (Abs(NewX - OldX) < CURSOR_BOX) and
     (Abs(NewY - OldY) < CURSOR_BOX) then
  begin
    ULeft := OldX;
    UTop := OldY;
    URight := OldX + CURSOR_BOX;
    UBottom := OldY + CURSOR_BOX;
    if NewX < ULeft then ULeft := NewX;
    if NewY < UTop then UTop := NewY;
    if NewX + CURSOR_BOX > URight then URight := NewX + CURSOR_BOX;
    if NewY + CURSOR_BOX > UBottom then UBottom := NewY + CURSOR_BOX;
    if ULeft < 0 then ULeft := 0;
    if UTop < 0 then UTop := 0;
    if URight > DRM.Width then URight := DRM.Width;
    if UBottom > DRM.Height then UBottom := DRM.Height;
    if (ULeft < URight) and (UTop < UBottom) then
    begin
      DRM.PresentRect(PByte(ScreenImage.GetDataLineStart(0)),
        DRM.Width * 4, ULeft, UTop, URight - ULeft, UBottom - UTop);
      DRM.DirtyRect(ULeft, UTop, URight - ULeft, UBottom - UTop);
    end;
  end
  else
  begin
    ULeft := OldX;
    UTop := OldY;
    URight := OldX + CURSOR_BOX;
    UBottom := OldY + CURSOR_BOX;
    if ULeft < 0 then ULeft := 0;
    if UTop < 0 then UTop := 0;
    if URight > DRM.Width then URight := DRM.Width;
    if UBottom > DRM.Height then UBottom := DRM.Height;
    if (ULeft < URight) and (UTop < UBottom) then
    begin
      DRM.PresentRect(PByte(ScreenImage.GetDataLineStart(0)),
        DRM.Width * 4, ULeft, UTop, URight - ULeft, UBottom - UTop);
      DRM.DirtyRect(ULeft, UTop, URight - ULeft, UBottom - UTop);
    end;
    ULeft := NewX;
    UTop := NewY;
    URight := NewX + CURSOR_BOX;
    UBottom := NewY + CURSOR_BOX;
    if ULeft < 0 then ULeft := 0;
    if UTop < 0 then UTop := 0;
    if URight > DRM.Width then URight := DRM.Width;
    if UBottom > DRM.Height then UBottom := DRM.Height;
    if (ULeft < URight) and (UTop < UBottom) then
    begin
      DRM.PresentRect(PByte(ScreenImage.GetDataLineStart(0)),
        DRM.Width * 4, ULeft, UTop, URight - ULeft, UBottom - UTop);
      DRM.DirtyRect(ULeft, UTop, URight - ULeft, UBottom - UTop);
    end;
  end;
  FDrawnCursorX := NewX;
  FDrawnCursorY := NewY;
  if DRProfEnabled then
  begin
    Inc(DRProfCursorUs, DRNowUs - ProfT0);
    Inc(DRProfCursorN);
  end;
  Result := True;
end;

type
  TDRDirtyRectArray = array of TRect;

{ Walk the whole widgetset control tree (not just the top-level list) and
  collect the bounds of every control LCL marked with InvalidateCount > 0.
  Pre-order keeps parents before children so a later blit never wipes a
  child that was already painted. }
procedure DRCollectDirtyRects(ANode: TCDWinControl;
  var ADirty: TDRDirtyRectArray; var ACount: Integer;
  AWidth, AHeight: Integer);
var
  I: Integer;
  Child: TCDWinControl;
  P: TPoint;
  R: TRect;
begin
  if ANode = nil then Exit;
  if (ANode.InvalidateCount > 0) and (ANode.WinControl <> nil) and
     ANode.WinControl.Visible then
  begin
    P := FindControlPositionRelativeToTheForm(ANode.WinControl);
    R := Bounds(P.X, P.Y, ANode.WinControl.Width, ANode.WinControl.Height);
    if IntersectRect(R, R, Rect(0, 0, AWidth, AHeight)) then
    begin
      if ACount >= Length(ADirty) then
        SetLength(ADirty, Max(16, ACount * 2));
      ADirty[ACount] := R;
      Inc(ACount);
    end;
  end;
  if ANode.Children <> nil then
    for I := 0 to ANode.Children.Count - 1 do
    begin
      Child := TCDWinControl(ANode.Children[I]);
      if Child <> nil then
        DRCollectDirtyRects(Child, ADirty, ACount, AWidth, AHeight);
    end;
end;

function TCDWidgetSet.DRComposeDirty(const ARects: array of TRect;
  ACount: Integer): Boolean;
const
  CURSOR_BOX = 20;
var
  I, J, Row, ClientTop, ImgW, ImgH, X, Y, W, H: LongInt;
  WI, O, TopMost: TDRMWindowInfo;
  Owners: array of TDRMWindowInfo;
  Clipped: array of TRect;
  R, WR, Tmp, CR: TRect;
  Src, Dst, Clean: PByte;
  OldX, OldY, EL, ET, ER, EB: LongInt;
  ProfT0: QWord;
begin
  Result := False;
  if DRProfEnabled then ProfT0 := DRNowUs;
  if (DRM = nil) or (ScreenImage = nil) or (FCleanScreen = nil) or
     (not FCleanScreenValid) or (not FMousePresent) or DRIMEChinese then
    Exit;
  if FSoftKeyboardActive or (Length(FTaskRects) > 0) then Exit;
  if FDragWI <> nil then Exit;
  SetLength(Owners, ACount);
  SetLength(Clipped, ACount);
  TopMost := DRTopMostWindow;
  { Validate: clip every rect to the screen and to the client image of the
    topmost visible window covering it, and keep it clear of the
    soft-keyboard toggle. }
  for I := 0 to ACount - 1 do
  begin
    R := ARects[I];
    Owners[I] := nil;
    Clipped[I] := Rect(0, 0, 0, 0);
    if IsRectEmpty(R) then Continue;
    if not IntersectRect(R, R, Rect(0, 0, DRM.Width, DRM.Height)) then
      Continue;
    if (FSoftToggleRect.Right > FSoftToggleRect.Left) and
       IntersectRect(Tmp, FSoftToggleRect, R) then Exit;
    O := nil;
    for J := 0 to FWindowList.Count - 1 do
    begin
      WI := TDRMWindowInfo(FWindowList[J]);
      if (WI = nil) or (not WI.Visible) or (WI = TopMost) or
         (WI.LCLForm = nil) then Continue;
      WR := Rect(WI.Left, WI.Top - WI.DecorHeight,
        WI.Left + WI.LCLForm.Width, WI.Top + WI.MenuHeight + WI.LCLForm.Height);
      if IntersectRect(Tmp, WR, R) then O := WI;
    end;
    if (TopMost <> nil) and TopMost.Visible and (TopMost.LCLForm <> nil) then
    begin
      WI := TopMost;
      WR := Rect(WI.Left, WI.Top - WI.DecorHeight,
        WI.Left + WI.LCLForm.Width, WI.Top + WI.MenuHeight + WI.LCLForm.Height);
      if IntersectRect(Tmp, WR, R) then O := WI;
    end;
    if (O = nil) or (O.Image = nil) then Exit;
    ClientTop := O.Top + O.MenuHeight;
    ImgW := O.Image.Width;
    ImgH := O.Image.Height;
    CR := Rect(O.Left, ClientTop, O.Left + ImgW, ClientTop + ImgH);
    if not IntersectRect(R, R, CR) then Continue;
    Owners[I] := O;
    Clipped[I] := R;
  end;

  { Erase the previously drawn arrow; the clean snapshot holds the
    background under it. }
  OldX := FDrawnCursorX;
  OldY := FDrawnCursorY;
  if (OldX >= 0) and (OldY >= 0) then
  begin
    EL := OldX;
    ET := OldY;
    ER := OldX + CURSOR_BOX;
    EB := OldY + CURSOR_BOX;
    if EL < 0 then EL := 0;
    if ET < 0 then ET := 0;
    if ER > ScreenImage.Width then ER := ScreenImage.Width;
    if EB > ScreenImage.Height then EB := ScreenImage.Height;
    if (EL < ER) and (ET < EB) then
      for Row := ET to EB - 1 do
        Move(PByte(FCleanScreen.GetDataLineStart(Row) + EL * 4)^,
          PByte(ScreenImage.GetDataLineStart(Row) + EL * 4)^,
          PtrUInt(ER - EL) * 4);
  end;

  { Copy the changed client pixels into the frame and the clean snapshot. }
  for I := 0 to ACount - 1 do
  begin
    O := Owners[I];
    if O = nil then Continue;
    R := Clipped[I];
    ClientTop := O.Top + O.MenuHeight;
    X := R.Left - O.Left;
    Y := R.Top - ClientTop;
    W := R.Right - R.Left;
    H := R.Bottom - R.Top;
    for Row := 0 to H - 1 do
    begin
      Src := PByte(O.Image.GetDataLineStart(Y + Row)) + PtrUInt(X) * 4;
      Dst := PByte(ScreenImage.GetDataLineStart(R.Top + Row)) +
        PtrUInt(R.Left) * 4;
      Move(Src^, Dst^, PtrUInt(W) * 4);
      Clean := PByte(FCleanScreen.GetDataLineStart(R.Top + Row)) +
        PtrUInt(R.Left) * 4;
      Move(Src^, Clean^, PtrUInt(W) * 4);
    end;
  end;

  { Client pixels overwrite the 1px window border drawn over the edge of the
    client area; repaint it clipped to each dirty rectangle on both the
    screen frame and the clean snapshot. }
  for I := 0 to ACount - 1 do
  begin
    O := Owners[I];
    if O = nil then Continue;
    R := Clipped[I];
    DRClipSet(R.Left, R.Top, R.Right, R.Bottom);
    try
      DRDrawWindowBorder(O, ScreenImage, O = FKeyboardFocus);
      DRDrawWindowBorder(O, FCleanScreen, O = FKeyboardFocus);
    finally
      DRClipReset;
    end;
  end;

  if FMousePresent then
    DRCursorDrawArrow(ScreenImage, FPointerX, FPointerY);

  { Present the dirty rectangles. }
  for I := 0 to ACount - 1 do
  begin
    R := Clipped[I];
    if IsRectEmpty(R) then Continue;
    DRM.PresentRect(PByte(ScreenImage.GetDataLineStart(0)), DRM.Width * 4,
      R.Left, R.Top, R.Right - R.Left, R.Bottom - R.Top);
    DRM.DirtyRect(R.Left, R.Top, R.Right - R.Left, R.Bottom - R.Top);
  end;

  { If the pointer also moved, the old and new cursor boxes changed. }
  if (OldX <> FPointerX) or (OldY <> FPointerY) then
  begin
    EL := OldX;
    ET := OldY;
    ER := OldX + CURSOR_BOX;
    EB := OldY + CURSOR_BOX;
    if EL < 0 then EL := 0;
    if ET < 0 then ET := 0;
    if ER > DRM.Width then ER := DRM.Width;
    if EB > DRM.Height then EB := DRM.Height;
    if (OldX >= 0) and (OldY >= 0) and (EL < ER) and (ET < EB) then
    begin
      DRM.PresentRect(PByte(ScreenImage.GetDataLineStart(0)), DRM.Width * 4,
        EL, ET, ER - EL, EB - ET);
      DRM.DirtyRect(EL, ET, ER - EL, EB - ET);
    end;
    EL := FPointerX;
    ET := FPointerY;
    ER := FPointerX + CURSOR_BOX;
    EB := FPointerY + CURSOR_BOX;
    if EL < 0 then EL := 0;
    if ET < 0 then ET := 0;
    if ER > DRM.Width then ER := DRM.Width;
    if EB > DRM.Height then EB := DRM.Height;
    if (EL < ER) and (ET < EB) then
    begin
      DRM.PresentRect(PByte(ScreenImage.GetDataLineStart(0)), DRM.Width * 4,
        EL, ET, ER - EL, EB - ET);
      DRM.DirtyRect(EL, ET, ER - EL, EB - ET);
    end;
  end;

  FDrawnCursorX := FPointerX;
  FDrawnCursorY := FPointerY;
  if DRProfEnabled then
  begin
    Inc(DRProfPartUs, DRNowUs - ProfT0);
    Inc(DRProfPartN);
  end;
  Result := True;
end;

procedure TCDWidgetSet.DRAddRegionRect(const R: TRect);
var
  N: Integer;
  RR: TRect;
begin
  if IsRectEmpty(R) then Exit;
  RR := R;
  if DRM <> nil then
    if not IntersectRect(RR, RR, Rect(0, 0, DRM.Width, DRM.Height)) then Exit;
  N := Length(FRegionRects);
  SetLength(FRegionRects, N + 1);
  FRegionRects[N] := RR;
  FRegionCompose := True;
  FNeedRepaint := True;
end;

{ Clipped recompose of the queued screen rectangles: each rectangle is
  cleared to the desktop colour and every visible window intersecting it is
  redrawn in composition order with all drawing clipped to the rectangle
  (see DRClipSet / DRImageFillRect / DRDrawWindow / WLDualTextOut).  Used
  for window drags and menu-bar hover, where only the window chrome and
  its client region change.  Returns False when an overlay (soft keyboard,
  IME strip, taskbar) is present or a rectangle is off-screen, so the
  caller falls back to a full frame. }
function TCDWidgetSet.DRComposeRectsClipped: Boolean;
const
  CURSOR_BOX = 20;
var
  I, J, Row, N: LongInt;
  WI, TopMost: TDRMWindowInfo;
  R, WR, Tmp: TRect;
  OldX, OldY, EL, ET, ER, EB: LongInt;
  ProfT0: QWord;
begin
  Result := False;
  if DRProfEnabled then ProfT0 := DRNowUs;
  if (DRM = nil) or (ScreenImage = nil) or (FCleanScreen = nil) or
     (not FCleanScreenValid) or (not FMousePresent) then Exit;
  if FSoftKeyboardActive or DRIMEChinese or (Length(FTaskRects) > 0) then Exit;
  N := Length(FRegionRects);
  if N = 0 then Exit;
  for I := 0 to N - 1 do
  begin
    R := FRegionRects[I];
    if IsRectEmpty(R) then Continue;
    if (R.Left < 0) or (R.Top < 0) or (R.Right > DRM.Width) or
       (R.Bottom > DRM.Height) then Exit;
    if (FSoftToggleRect.Right > FSoftToggleRect.Left) and
       IntersectRect(Tmp, FSoftToggleRect, R) then Exit;
  end;
  { Coalesce overlapping rectangles into their bounding box, so a dragged
    window is not redrawn twice over its old/new overlap. }
  if N > 1 then
    for I := 0 to N - 2 do
      if not IsRectEmpty(FRegionRects[I]) then
        for J := I + 1 to N - 1 do
          if (not IsRectEmpty(FRegionRects[J])) and
             IntersectRect(Tmp, FRegionRects[I], FRegionRects[J]) then
          begin
            R := FRegionRects[I];
            if FRegionRects[J].Left < R.Left then R.Left := FRegionRects[J].Left;
            if FRegionRects[J].Top < R.Top then R.Top := FRegionRects[J].Top;
            if FRegionRects[J].Right > R.Right then R.Right := FRegionRects[J].Right;
            if FRegionRects[J].Bottom > R.Bottom then R.Bottom := FRegionRects[J].Bottom;
            FRegionRects[I] := R;
            FRegionRects[J] := Rect(0, 0, 0, 0);
          end;

  { Erase the previously drawn arrow; the clean snapshot holds the
    background under it. }
  OldX := FDrawnCursorX;
  OldY := FDrawnCursorY;
  if (OldX >= 0) and (OldY >= 0) then
  begin
    EL := OldX;
    ET := OldY;
    ER := OldX + CURSOR_BOX;
    EB := OldY + CURSOR_BOX;
    if EL < 0 then EL := 0;
    if ET < 0 then ET := 0;
    if ER > ScreenImage.Width then ER := ScreenImage.Width;
    if EB > ScreenImage.Height then EB := ScreenImage.Height;
    if (EL < ER) and (ET < EB) then
      for Row := ET to EB - 1 do
        Move(PByte(FCleanScreen.GetDataLineStart(Row) + EL * 4)^,
          PByte(ScreenImage.GetDataLineStart(Row) + EL * 4)^,
          PtrUInt(ER - EL) * 4);
  end;

  TopMost := DRTopMostWindow;
  for I := 0 to N - 1 do
  begin
    R := FRegionRects[I];
    if IsRectEmpty(R) then Continue;
    DRClipSet(R.Left, R.Top, R.Right, R.Bottom);
    try
      DRImageFillRect(ScreenImage, R.Left, R.Top, R.Right, R.Bottom,
        96, 112, 128);
      if FWindowList <> nil then
      begin
        for J := 0 to FWindowList.Count - 1 do
        begin
          WI := TDRMWindowInfo(FWindowList[J]);
          if (WI = nil) or (not WI.Visible) or (WI = TopMost) or
             (WI.LCLForm = nil) then Continue;
          WR := Rect(WI.Left, WI.Top - WI.DecorHeight,
            WI.Left + WI.LCLForm.Width,
            WI.Top + WI.MenuHeight + WI.LCLForm.Height);
          if IntersectRect(Tmp, WR, R) then DRDrawWindow(WI);
        end;
        if (TopMost <> nil) and TopMost.Visible and
           (TopMost.LCLForm <> nil) then
        begin
          WI := TopMost;
          WR := Rect(WI.Left, WI.Top - WI.DecorHeight,
            WI.Left + WI.LCLForm.Width,
            WI.Top + WI.MenuHeight + WI.LCLForm.Height);
          if IntersectRect(Tmp, WR, R) then DRDrawWindow(WI);
        end;
      end;
    finally
      DRClipReset;
    end;
    { Keep the clean snapshot in sync with the freshly composed region. }
    for Row := R.Top to R.Bottom - 1 do
      Move(PByte(ScreenImage.GetDataLineStart(Row) + R.Left * 4)^,
        PByte(FCleanScreen.GetDataLineStart(Row) + R.Left * 4)^,
        PtrUInt(R.Right - R.Left) * 4);
  end;

  if FMousePresent then
    DRCursorDrawArrow(ScreenImage, FPointerX, FPointerY);

  for I := 0 to N - 1 do
  begin
    R := FRegionRects[I];
    if IsRectEmpty(R) then Continue;
    DRM.PresentRect(PByte(ScreenImage.GetDataLineStart(0)), DRM.Width * 4,
      R.Left, R.Top, R.Right - R.Left, R.Bottom - R.Top);
    DRM.DirtyRect(R.Left, R.Top, R.Right - R.Left, R.Bottom - R.Top);
  end;

  if (OldX <> FPointerX) or (OldY <> FPointerY) then
  begin
    EL := OldX;
    ET := OldY;
    ER := OldX + CURSOR_BOX;
    EB := OldY + CURSOR_BOX;
    if EL < 0 then EL := 0;
    if ET < 0 then ET := 0;
    if ER > DRM.Width then ER := DRM.Width;
    if EB > DRM.Height then EB := DRM.Height;
    if (OldX >= 0) and (OldY >= 0) and (EL < ER) and (ET < EB) then
    begin
      DRM.PresentRect(PByte(ScreenImage.GetDataLineStart(0)), DRM.Width * 4,
        EL, ET, ER - EL, EB - ET);
      DRM.DirtyRect(EL, ET, ER - EL, EB - ET);
    end;
    EL := FPointerX;
    ET := FPointerY;
    ER := FPointerX + CURSOR_BOX;
    EB := FPointerY + CURSOR_BOX;
    if EL < 0 then EL := 0;
    if ET < 0 then ET := 0;
    if ER > DRM.Width then ER := DRM.Width;
    if EB > DRM.Height then EB := DRM.Height;
    if (EL < ER) and (ET < EB) then
    begin
      DRM.PresentRect(PByte(ScreenImage.GetDataLineStart(0)), DRM.Width * 4,
        EL, ET, ER - EL, EB - ET);
      DRM.DirtyRect(EL, ET, ER - EL, EB - ET);
    end;
  end;

  FDrawnCursorX := FPointerX;
  FDrawnCursorY := FPointerY;
  if DRProfEnabled then
  begin
    Inc(DRProfRegUs, DRNowUs - ProfT0);
    Inc(DRProfRegN);
  end;
  Result := True;
end;

procedure TCDWidgetSet.DRPaintAllPending;
var
  I, J, DirtyCount, OldW, OldH, SDCount, ClientTop: Integer;
  WI: TDRMWindowInfo;
  Any, CanFast, PartialOK: Boolean;
  List: TFPList;
  CD: TCDWinControl;
  DirtyRects, SDirty: TDRDirtyRectArray;
  R: TRect;
  ProfT0: QWord;
begin
  if (DRM = nil) or (FWindowList = nil) then Exit;
  { Cursor-priority window after a full pass: defer queued control repaints
    (hover / timer invalidation) so continuous pointer movement is never
    stalled by a ~120 ms RenderForm + compose.  PendingDraw is left intact
    and serviced by the next full pass.  Any non-REL event clears the window
    in DRHandleInput so clicks and keystrokes still paint immediately. }
  if (DRMSuppressFullUntil > 0) and
     (GetTickCount64 < DRMSuppressFullUntil) and FCursorOnlyRepaint then
  begin
    if FNeedRepaint and (DRExtraComposePasses = 0) and DRPresentCursorMove then
    begin
      FNeedRepaint := False;
      FCursorOnlyRepaint := False;
      Exit;
    end;
    FCursorOnlyRepaint := False;
    Exit;
  end;
  if FCursorOnlyRepaint and FNeedRepaint and (DRExtraComposePasses = 0) then
  begin
    CanFast := True;
    for I := 0 to FWindowList.Count - 1 do
    begin
      WI := TDRMWindowInfo(FWindowList[I]);
      if (WI <> nil) and WI.PendingDraw then
      begin
        CanFast := False;
        Break;
      end;
    end;
    if CanFast and DRPresentCursorMove then
    begin
      FNeedRepaint := False;
      FCursorOnlyRepaint := False;
      Exit;
    end;
  end;
  if FRegionCompose then
  begin
    CanFast := True;
    for I := 0 to FWindowList.Count - 1 do
    begin
      WI := TDRMWindowInfo(FWindowList[I]);
      if (WI <> nil) and WI.PendingDraw then
      begin
        { While a window is being dragged (caret ticks of a focused edit,
          hover invalidations) keep the cheap clipped chrome recompose and
          leave PendingDraw set for the pass after the drag ends; falling
          back to a full-frame compose here causes a hitch every 500 ms. }
        if FDragWI = nil then
        begin
          CanFast := False;
          Break;
        end;
      end;
    end;
    if CanFast and (not FNeedFullCompose) and (DRExtraComposePasses = 0) and
       (not CDForceDrawAllControlBackgrounds) and DRComposeRectsClipped then
    begin
      FRegionCompose := False;
      SetLength(FRegionRects, 0);
      FNeedRepaint := False;
      FCursorOnlyRepaint := False;
      Exit;
    end;
    { The clipped path could not be used: do a full frame instead. }
    FRegionCompose := False;
    SetLength(FRegionRects, 0);
    FNeedFullCompose := True;
    FNeedRepaint := True;
  end;
  FCursorOnlyRepaint := False;
  Any := FNeedRepaint;
  PartialOK := (not FNeedFullCompose) and (DRExtraComposePasses = 0) and
               (not CDForceDrawAllControlBackgrounds) and
               (FDragWI = nil);
  SDCount := 0;
  SetLength(SDirty, 0);
  for I := 0 to FWindowList.Count - 1 do
  begin
    WI := TDRMWindowInfo(FWindowList[I]);
    if WI = nil then Continue;
    if WI.Minimized and (not WI.Visible) then PartialOK := False;
    if not WI.PendingDraw then Continue;
    Any := True;
    WI.PendingDraw := False;
    if (WI.LCLForm = nil) or (WI.LCLForm.Width <= 0) or
       (WI.LCLForm.Height <= 0) then
    begin
      PartialOK := False;
      Continue;
    end;
      OldW := 0;
      OldH := 0;
      if WI.Image <> nil then
      begin
        OldW := WI.Image.Width;
        OldH := WI.Image.Height;
      end;
      UpdateControlLazImageAndCanvas(WI.Image, WI.Canvas,
        WI.LCLForm.Width, WI.LCLForm.Height, clfBGRA32);
      if (WI.Image = nil) or (WI.Canvas = nil) then Continue;
      { Collect rectangles of controls marked dirty by LCL InvalidateRect.
        When the form has no OnPaint and no palette rebuild is pending, only
        those rectangles need repainting; blitting all 40 cached control
        images on every timer tick is the main cost on ARM.  A freshly
        created or resized image (OldW/OldH mismatch) holds no previous
        frame yet, so it needs one full render to seed it. }
      DirtyCount := 0;
      SetLength(DirtyRects, 0);
      if (OldW = WI.Image.Width) and (OldH = WI.Image.Height) and
         (DRExtraComposePasses = 0) and
         (not CDForceDrawAllControlBackgrounds) and
         (WI.LCLForm.OnPaint = nil) then
      begin
        List := GetCDWinControlList(WI.LCLForm);
        if List <> nil then
          for J := 0 to List.Count - 1 do
          begin
            CD := TCDWinControl(List[J]);
            if CD <> nil then
              DRCollectDirtyRects(CD, DirtyRects, DirtyCount,
                WI.Image.Width, WI.Image.Height);
          end;
      end;
      if (OldW <> WI.Image.Width) or (OldH <> WI.Image.Height) then
        PartialOK := False;
      if DRProfEnabled then ProfT0 := DRNowUs;
      if DirtyCount > 0 then
      begin
        RenderFormDirty(WI.Image, WI.Canvas, WI.LCLForm,
          Copy(DirtyRects, 0, DirtyCount));
        if DRProfEnabled then
        begin
          Inc(DRProfDirtyUs, DRNowUs - ProfT0);
          Inc(DRProfDirtyN);
        end;
        { Screen-space rectangles for the partial compose path. }
        ClientTop := WI.Top + WI.MenuHeight;
        for J := 0 to DirtyCount - 1 do
        begin
          R := Bounds(WI.Left + DirtyRects[J].Left,
            ClientTop + DirtyRects[J].Top,
            DirtyRects[J].Right - DirtyRects[J].Left,
            DirtyRects[J].Bottom - DirtyRects[J].Top);
          if SDCount >= Length(SDirty) then
            SetLength(SDirty, Max(16, SDCount * 2));
          SDirty[SDCount] := R;
          Inc(SDCount);
        end;
      end
      else
      begin
        RenderForm(WI.Image, WI.Canvas, WI.LCLForm);
        if DRProfEnabled then
        begin
          Inc(DRProfFullUs, DRNowUs - ProfT0);
          Inc(DRProfFullN);
        end;
        { A full form render repaints the whole client image (used for forms
          with an OnPaint handler, e.g. popup menus whose hover highlight
          changes the entire list).  The changed screen region is therefore
          the whole client rectangle. }
        ClientTop := WI.Top + WI.MenuHeight;
        R := Rect(WI.Left, ClientTop, WI.Left + WI.Image.Width,
          ClientTop + WI.Image.Height);
        if SDCount >= Length(SDirty) then
          SetLength(SDirty, Max(16, SDCount * 2));
        SDirty[SDCount] := R;
        Inc(SDCount);
      end;
  end;
  if not Any then
  begin
    if DRProfEnabled then DRProfFlush;
    Exit;
  end;
  if PartialOK and (SDCount > 0) then
  begin
    if DRComposeDirty(SDirty, SDCount) then
    begin
      FNeedRepaint := False;
      Exit;
    end;
  end;
  FNeedFullCompose := False;
  FNeedRepaint := False;
  DRComposeAndPresent;
  DRMSuppressFullUntil := GetTickCount64 + CURSOR_PRIORITY_MS;
  { A palette/style switch needs one more composition pass: the pass above ran
    while the control images still held the previous colours, so the screen
    kept the old faces for every injected control. LCL rebuilds those images
    between frames, and this pass paints them. }
  if DRExtraComposePasses > 0 then
  begin
    Dec(DRExtraComposePasses);
    if DRExtraComposePasses = 0 then
      CDForceDrawAllControlBackgrounds := False;
    DRRequestFullRepaint;
    for I := 0 to FWindowList.Count - 1 do
    begin
      WI := TDRMWindowInfo(FWindowList[I]);
      if WI <> nil then WI.PendingDraw := True;
    end;
  end;
end;

{ ------------------------------------------------------------------
  Application lifecycle. }
function TCDWidgetSet.GetAppHandle: TLCLHandle;
begin
  Result := TLCLHandle(DRM);
end;

procedure TCDWidgetSet.BackendCreate;
begin
  DRProfOn;
  if Application.ApplicationType = atDefault then
    Application.ApplicationType := atDesktop;
  if Application.LayoutAdjustmentPolicy = lapDefault then
    Application.LayoutAdjustmentPolicy := lapFixedLayout;

  DRM := TDRMDevice.Create;
  if not DRM.Initialise then
  begin
    DRM.Free;
    DRM := nil;
    raise Exception.Create(
      'drmkms: no usable DRM/KMS connector and /dev/fb0 could not be used. ' +
      'Run as root (or with video group access) on a VT.');
  end;

  FWindowList := TFPList.Create;
  FTimerList := TFPList.Create;

  ScreenBitmapWidth := DRM.Width;
  ScreenBitmapHeight := DRM.Height;
  ScreenBitmapRawImage.Description.Init_BPP32_A8R8G8B8_BIO_TTB(
    ScreenBitmapWidth, ScreenBitmapHeight);
  ScreenBitmapRawImage.CreateData(True);
  ScreenImage := TLazIntfImage.Create(ScreenBitmapRawImage, True);
  ScreenDC := TLazCanvas.Create(ScreenImage);
  ScreenFormat := clfBGRA32;

  { Clean copy of the composed frame without the cursor, for the
    cursor-only fast path. }
  FCleanRawImage.Description.Init_BPP32_A8R8G8B8_BIO_TTB(
    ScreenBitmapWidth, ScreenBitmapHeight);
  FCleanRawImage.CreateData(True);
  FCleanScreen := TLazIntfImage.Create(FCleanRawImage, True);
  FCleanScreenValid := False;
  FCursorOnlyRepaint := False;
  FDrawnCursorX := -1;
  FDrawnCursorY := -1;

  DRMInputInitialise(DRM.Width, DRM.Height);
  { DRMInputInitialise centres the pointer in DRMPointerX/Y; mirror it
    into the widgetset fields so the first frame draws the cursor in the
    middle instead of at (0,0). }
  FPointerX := DRMPointerX;
  FPointerY := DRMPointerY;
  FMousePresent := DRMInputHasMouse;
  DRRequestFullRepaint;
end;

procedure TCDWidgetSet.BackendDestroy;
var
  I: Integer;
begin
  DRMInputFinalise;
  if Assigned(ScreenDC) then FreeAndNil(ScreenDC);
  if Assigned(ScreenImage) then FreeAndNil(ScreenImage);
  if Assigned(FCleanScreen) then FreeAndNil(FCleanScreen);
  if Assigned(FTimerList) then
  begin
    for I := 0 to FTimerList.Count - 1 do
      TDRMTimer(FTimerList[I]).Free;
    FreeAndNil(FTimerList);
  end;
  FreeAndNil(FWindowList);
  FreeAndNil(DRM);
end;

procedure TCDWidgetSet.AppInit(var ScreenInfo: TScreenInfo);
begin
  { Thread that runs the LCL; SendMessage delivers directly when called here. }
  FLCLThreadID := GetCurrentThreadID;
  ScreenInfo.PixelsPerInchX := 96;
  ScreenInfo.PixelsPerInchY := 96;
  ScreenInfo.ColorDepth := 32;
  GenericAppInit;
end;

procedure TCDWidgetSet.AppRun(const ALoop: TApplicationMainLoop);
begin
  while not (FTerminating or Application.Terminated) do
  begin
    AppProcessMessages;
    if FTerminating or Application.Terminated then Break;
    AppWaitMessage;
  end;
end;

procedure TCDWidgetSet.AppProcessMessages;
var
  Present: Boolean;
begin
  { Execute methods queued by TThread.Synchronize() on the main thread.
    Keep this before the DRM guard so a worker calling Synchronize() is
    never left blocked while the DRM device is unavailable. }
  CheckSynchronize();
  { Deliver PostMessage / cross-thread SendMessage requests. }
  CDDrainWindowMessages;
  if DRM = nil then Exit;
  { DRMInputRescan (in AppWaitMessage) adds/removes devices; when the
    mouse presence flips, recompose so the cursor appears or disappears. }
  Present := DRMInputHasMouse;
  if Present <> FMousePresent then
  begin
    FMousePresent := Present;
    if Present then
      WriteLn(StdErr, 'DRM input: mouse attached, cursor shown')
    else
      WriteLn(StdErr, 'DRM input: no mouse, cursor hidden');
    DRRequestFullRepaint;
  end;
  DRHandleInput;
  DRPaintAllPending;
end;

procedure TCDWidgetSet.AppWaitMessage;
var
  Fds: array of pollfd;
  Fire: array of TDRMTimer;
  I, J, Count, R: Integer;
  Timer: TDRMTimer;
  Buf: QWord;
begin
  if DRM = nil then Exit;

  { Rate-limited internally: picks up hot-plugged keyboards and mice before
    the poll set is rebuilt. }
  DRMInputRescan;

  SetLength(Fds, DRMInputFdCount + FTimerList.Count);
  Count := 0;
  for I := 0 to High(Fds) do
  begin
    Fds[I].fd := -1;
    Fds[I].events := POLLIN;
    Fds[I].revents := 0;
  end;
  for I := 0 to DRMInputFdCount - 1 do
  begin
    Fds[Count].fd := TDRMInputDevice(DRMInputDevices[I]).Fd;
    Inc(Count);
  end;
  for I := 0 to FTimerList.Count - 1 do
  begin
    Fds[Count].fd := TDRMTimer(FTimerList[I]).Fd;
    Inc(Count);
  end;
  if Count = 0 then
  begin
    { No input device and no timer: avoid a hot loop. }
    Sleep(10);
    Exit;
  end;

  R := FpPoll(@Fds[0], Count, 100);
  if R <= 0 then Exit;

  DRMInputReadAll;
  DRHandleInput;

  SetLength(Fire, 0);
  for I := 0 to FTimerList.Count - 1 do
  begin
    J := DRMInputFdCount + I;
    if (J >= Count) or ((Fds[J].revents and POLLIN) = 0) then Continue;
    Timer := TDRMTimer(FTimerList[I]);
    FpRead(Timer.Fd, Buf, SizeOf(Buf));
    SetLength(Fire, Length(Fire) + 1);
    Fire[High(Fire)] := Timer;
  end;
  for I := 0 to High(Fire) do
    if (FTimerList.IndexOf(Fire[I]) >= 0) and Assigned(Fire[I].Func) then
      Fire[I].Func();

  DRPaintAllPending;
  if DRProfEnabled then DRProfFlush;
end;

procedure TCDWidgetSet.AppTerminate;
begin
  if FTerminating then Exit;
  FTerminating := True;
end;

procedure TCDWidgetSet.AppMinimize;
begin
  { No window manager on a bare KMS console. }
end;

procedure TCDWidgetSet.AppRestore;
begin
end;

procedure TCDWidgetSet.AppBringToFront;
begin
  if (FWindowList <> nil) and (FWindowList.Count > 0) then
    DRRaiseWindow(TDRMWindowInfo(FWindowList[FWindowList.Count - 1]));
end;

procedure TCDWidgetSet.AppSetIcon(const Small, Big: HICON);
begin
end;

procedure TCDWidgetSet.AppSetTitle(const ATitle: string);
var
  I: Integer;
  WI: TDRMWindowInfo;
begin
  if FWindowList = nil then Exit;
  for I := 0 to FWindowList.Count - 1 do
  begin
    WI := TDRMWindowInfo(FWindowList[I]);
    if (WI <> nil) and (WI.DecorHeight > 0) then
    begin
      WI.Title := ATitle;
      DRRequestFullRepaint;
    end;
  end;
end;

procedure TCDWidgetSet.AppSetVisible(const AVisible: Boolean);
begin
end;

function TCDWidgetSet.AppRemoveStayOnTopFlags(const ASystemTopAlso: Boolean = False): Boolean;
begin
  Result := False;
end;

function TCDWidgetSet.AppRestoreStayOnTopFlags(const ASystemTopAlso: Boolean = False): Boolean;
begin
  Result := False;
end;

procedure TCDWidgetSet.AppSetMainFormOnTaskBar(const DoSet: Boolean);
begin
end;

function TCDWidgetSet.CreateTimer(Interval: integer; TimerFunc: TWSTimerProc): TLCLHandle;
var
  Fd: cint;
  Spec: TDRMTimerSpec;
  Timer: TDRMTimer;
begin
  Result := 0;
  if FTimerList = nil then Exit;
  Fd := DRMTimerfdCreate(1, TFD_CLOEXEC);
  if Fd < 0 then Exit;
  Spec.ItValueSec := Interval div 1000;
  Spec.ItValueNSec := (Interval mod 1000) * 1000000;
  Spec.ItIntervalSec := Spec.ItValueSec;
  Spec.ItIntervalNSec := Spec.ItValueNSec;
  if DRMTimerfdSettime(Fd, 0, Spec, nil) <> 0 then
  begin
    FpClose(Fd);
    Exit;
  end;
  Timer := TDRMTimer.Create(Fd, Interval, TimerFunc);
  FTimerList.Add(Timer);
  Result := TLCLHandle(Timer);
end;

function TCDWidgetSet.DestroyTimer(TimerHandle: TLCLHandle): boolean;
var
  Timer: TDRMTimer;
  Idx: Integer;
begin
  Result := False;
  if (TimerHandle = 0) or (FTimerList = nil) then Exit;
  Timer := TDRMTimer(TimerHandle);
  Idx := FTimerList.IndexOf(Timer);
  if Idx >= 0 then
  begin
    FTimerList.Delete(Idx);
    Timer.Free;
    Result := True;
  end;
end;
