{ Local modifications by Qiufeng, DRM/KMS Widgetset Maintainer (QQ: 315795176),
  2026-12-01. Upstream original copyright stays with its respective authors.
  See docs/04-Source-Provenance-and-Acknowledgment.md. }
{ DRM/KMS form handling.  A "window" is an offscreen CustomDrawn image
  plus a rectangle on the single KMS framebuffer.  Z-order is the
  FWindowList order; the topmost window receives mouse input. }

var
  DRAdjustingWindow: Boolean = False;

const
  { A window may hang off any edge, just like on a normal desktop.  Keep a
    narrow strip on screen so the caption can always be grabbed and the
    window dragged back; it must never disappear completely. }
  DR_MIN_VISIBLE_X = 80;
  DR_MIN_VISIBLE_Y = 12;

{ Hand keyboard focus back to the topmost remaining visible form when the
  focused one is hidden or destroyed.  The caption colour is derived from
  FKeyboardFocus, so leaving it on a hidden form greys out the form the user
  returns to.  Pop-up menu forms are skipped: closing a drop-down must not
  steal focus from its owner. }
procedure DRRefocusVisibleForm(AHidden: TDRMWindowInfo);
var
  I: Integer;
  W: TDRMWindowInfo;
begin
  if CDWidgetset.FKeyboardFocus <> AHidden then Exit;
  CDWidgetset.FKeyboardFocus := nil;
  if CDWidgetset.FWindowList = nil then Exit;
  for I := CDWidgetset.FWindowList.Count - 1 downto 0 do
  begin
    W := TDRMWindowInfo(CDWidgetset.FWindowList[I]);
    if (W = nil) or (W = AHidden) or (not W.Visible) or (W.LCLForm = nil) then Continue;
    if W.LCLForm.ClassNameIs('TCDPopUpMenuForm') then Continue;
    CDWidgetset.FKeyboardFocus := W;
    Break;
  end;
end;

{ Keep a window usable on the panel.  Oversized forms are shrunk to fit,
  and at least a strip of the window stays reachable at every edge.
  Re-entrant because resizing the form routes back through SetBounds. }
procedure DRAdjustWindow(WI: TDRMWindowInfo);
var
  SW, SH, W, H: LongInt;
begin
  if (WI = nil) or (WI.LCLForm = nil) or DRAdjustingWindow or WI.Fullscreen then Exit;
  SW := CDWidgetset.ScreenBitmapWidth;
  SH := CDWidgetset.ScreenBitmapHeight;
  if (SW <= 0) or (SH <= 0) then Exit;

  W := WI.LCLForm.Width;
  H := WI.LCLForm.Height;
  { The caption strip and the menu strip both sit above the client area;
    a maximised window must leave room for both or it hangs off the panel. }
  if (W > SW) or (H > SH - WI.DecorHeight - WI.MenuHeight) then
  begin
    if W > SW then W := SW;
    if H > SH - WI.DecorHeight - WI.MenuHeight then
      H := SH - WI.DecorHeight - WI.MenuHeight;
    if (W < 64) or (H < 64) then Exit;
    DRAdjustingWindow := True;
    try
      WI.LCLForm.SetBounds(WI.LCLForm.Left, WI.LCLForm.Top, W, H);
      { A form designed for a larger desktop keeps its original Left after
        being shrunk to the panel width; its right edge would stay off-screen
        forever.  Re-anchor at the left edge once it fills the panel. }
      if (W >= SW) and (WI.LCLForm.Left > 0) then
      begin
        WI.LCLForm.Left := 0;
        WI.Left := 0;
      end;
      { Likewise lift the window so its bottom strip is not cut off when it
        was shrunk to the available panel height. }
      { WI.Top is the top of the menu strip; the caption sits DecorHeight
        above it and the client MenuHeight below it. }
      if (H >= SH - WI.DecorHeight - WI.MenuHeight) and
         (WI.LCLForm.Top + WI.MenuHeight + H > SH) then
      begin
        WI.LCLForm.Top := SH - WI.MenuHeight - H;
        WI.Top := SH - WI.MenuHeight - H;
      end;
    finally
      DRAdjustingWindow := False;
    end;
  end;

  { Off-screen parts are clipped at draw time, so they never wrap to the
    opposite edge.  Only the reachable-strip limits apply here: a window
    may be moved mostly out of the panel, but never entirely out of it. }
  if WI.Left + WI.LCLForm.Width <= DR_MIN_VISIBLE_X then
    WI.Left := DR_MIN_VISIBLE_X - WI.LCLForm.Width;
  if WI.Left >= SW - DR_MIN_VISIBLE_X then
    WI.Left := SW - DR_MIN_VISIBLE_X;
  if WI.Top <= DR_MIN_VISIBLE_Y then
    WI.Top := DR_MIN_VISIBLE_Y;
  if WI.Top - WI.DecorHeight >= SH - DR_MIN_VISIBLE_Y then
    WI.Top := SH - DR_MIN_VISIBLE_Y + WI.DecorHeight;
end;

class procedure TCDWSCustomForm.DRPaintForm(WI: TDRMWindowInfo);
begin
  if (WI = nil) or (WI.LCLForm = nil) then Exit;
  { LCL moves and sizes forms without knowing about the self-drawn caption
    strip or the panel bounds, so pull every window back into a usable
    position before it is rendered.
    The menu strip changes the usable height and its hit boxes follow the
    window, so recompute it first. }
  CDWidgetset.DRUpdateMenuGeometry(WI);
  DRAdjustWindow(WI);
  if (WI.LCLForm.Width <= 0) or (WI.LCLForm.Height <= 0) then Exit;
  UpdateControlLazImageAndCanvas(WI.Image, WI.Canvas,
    WI.LCLForm.Width, WI.LCLForm.Height, clfBGRA32);
  if (WI.Image = nil) or (WI.Canvas = nil) then Exit;
  RenderForm(WI.Image, WI.Canvas, WI.LCLForm);
  WI.PendingDraw := False;
  CDWidgetset.DRRequestFullRepaint;
end;

class function TCDWSCustomForm.DoCreateHandle(const AWinControl: TWinControl;
  const AParams: TCreateParams): TLCLHandle;
var
  WI: TDRMWindowInfo;
  F: TCustomForm;
begin
  F := TCustomForm(AWinControl);
  WI := TDRMWindowInfo.Create;
  WI.LCLForm := F;
  WI.Title := AWinControl.Caption;
  WI.HoverMenuIndex := -1;
  if F.BorderStyle = bsNone then
    WI.DecorHeight := 0
  else
    WI.DecorHeight := DRM_CSD_HEIGHT;

  if (F is THintWindow) or (F.ClassName = 'TCDPopUpMenuForm') or
     (F.ClassType.ClassName = 'TPopupMenuForm') then
  begin
    WI.DecorHeight := 0;
    WI.ParentWI := CDWidgetset.DRWindowAt(AWinControl.Left, AWinControl.Top);
    WI.Left := AWinControl.Left;
    WI.Top := AWinControl.Top;
  end
  else
  begin
    WI.Left := AWinControl.Left;
    WI.Top := AWinControl.Top;
    if (WI.Left = 0) and (WI.Top = 0) and (F.Position <> poDesigned) then
    begin
      WI.Left := (DRM.Width - AWinControl.Width) div 2;
      WI.Top := (DRM.Height - AWinControl.Height) div 2;
    end;
    { The decoration is drawn *above* the client area.  A form designed at
      Top=0 would put the whole title strip off-screen, hiding the
      minimise/maximise/close buttons, so keep room for it. }
    CDWidgetset.DRUpdateMenuGeometry(WI);
    DRAdjustWindow(WI);
  end;

  WI.PendingDraw := True;
  CDWidgetset.FWindowList.Add(WI);
  CDWidgetset.FKeyboardFocus := WI;
  CDWidgetset.DRRequestFullRepaint;
  WriteLn(StdErr, 'DRM window created: class=', F.ClassName,
    ' border=', Ord(F.BorderStyle), ' pos=', Ord(F.Position),
    ' client=', AWinControl.Left, ',', AWinControl.Top, ' ', WI.Left, ',',
    WI.Top, ' ', AWinControl.Width, 'x', AWinControl.Height,
    ' decor=', WI.DecorHeight);
  Result := TLCLHandle(WI);
end;

class procedure TCDWSCustomForm.DoShowHide(const AWinControl: TWinControl);
begin
end;

class function TCDWSCustomForm.CreateHandle(const AWinControl: TWinControl;
  const AParams: TCreateParams): TLCLHandle;
begin
  Result := DoCreateHandle(AWinControl, AParams);
end;

class procedure TCDWSCustomForm.DestroyHandle(const AWinControl: TWinControl);
var
  WI: TDRMWindowInfo;
  Index: Integer;
begin
  if AWinControl.Handle = 0 then Exit;
  WI := TDRMWindowInfo(AWinControl.Handle);
  { Hand focus back before removing WI from the list, so the search can
    skip it and pick the next visible form as the active caption. }
  DRRefocusVisibleForm(WI);
  if CDWidgetset.FPointerFocus = WI then CDWidgetset.FPointerFocus := nil;
  if CDWidgetset.FDragWI = WI then CDWidgetset.FDragWI := nil;
  CDWidgetset.FocusedControl := nil;
  CDWidgetset.FocusedIntfControl := nil;
  Index := CDWidgetset.FWindowList.IndexOf(WI);
  if Index >= 0 then CDWidgetset.FWindowList.Delete(Index);
  WI.Free;
  CDWidgetset.DRRequestFullRepaint;
end;

class procedure TCDWSCustomForm.SetBounds(const AWinControl: TWinControl;
  const ALeft, ATop, AWidth, AHeight: Integer);
var
  WI: TDRMWindowInfo;
begin
  if AWinControl.Handle = 0 then Exit;
  WI := TDRMWindowInfo(AWinControl.Handle);
  WI.Left := ALeft;
  WI.Top := ATop;
  { LCL re-centres and re-sizes forms without knowing about the caption
    strip, so the clamp has to run here as well as before painting. }
  DRAdjustWindow(WI);
  WI.PendingDraw := True;
  CDWidgetset.DRRequestFullRepaint;
end;

class procedure TCDWSCustomForm.SetBorderIcons(const AForm: TCustomForm;
  const ABorderIcons: TBorderIcons);
begin
end;

class procedure TCDWSCustomForm.SetFormBorderStyle(const AForm: TCustomForm;
  const AFormBorderStyle: TFormBorderStyle);
var
  WI: TDRMWindowInfo;
begin
  if AForm.Handle = 0 then Exit;
  WI := TDRMWindowInfo(AForm.Handle);
  if AFormBorderStyle = bsNone then WI.DecorHeight := 0
  else WI.DecorHeight := DRM_CSD_HEIGHT;
  WI.PendingDraw := True;
  CDWidgetset.DRRequestFullRepaint;
end;

class procedure TCDWSCustomForm.SetRealPopupParent(const ACustomForm: TCustomForm;
  const APopupParent: TCustomForm);
var
  WI: TDRMWindowInfo;
begin
  if (ACustomForm.Handle = 0) or (APopupParent = nil) or
     (APopupParent.Handle = 0) then Exit;
  WI := TDRMWindowInfo(ACustomForm.Handle);
  WI.ParentWI := TDRMWindowInfo(APopupParent.Handle);
end;

class procedure TCDWSCustomForm.SetIcon(const AForm: TCustomForm;
  const Small, Big: HICON);
begin
end;

class procedure TCDWSCustomForm.SetShowInTaskbar(const AForm: TCustomForm;
  const AValue: TShowInTaskbar);
begin
end;

class procedure TCDWSCustomForm.ShowModal(const ACustomForm: TCustomForm);
var
  WI: TDRMWindowInfo;
  ParentForm: TCustomForm;
begin
  if ACustomForm.Handle = 0 then Exit;
  WI := TDRMWindowInfo(ACustomForm.Handle);
  ParentForm := ACustomForm.GetRealPopupParent;
  if (ParentForm <> nil) and (ParentForm.Handle <> 0) then
    WI.ParentWI := TDRMWindowInfo(ParentForm.Handle);
  CDWidgetset.DRRaiseWindow(WI);
end;

class procedure TCDWSCustomForm.ShowHide(const AWinControl: TWinControl);
var
  WI: TDRMWindowInfo;
begin
  if AWinControl.Handle = 0 then Exit;
  WI := TDRMWindowInfo(AWinControl.Handle);
  WI.Visible := AWinControl.Visible;
  { Hide/Close is not a minimise: drop the taskbar flag so the window
    disappears completely instead of lingering as a taskbar button. }
  if not WI.Visible then
  begin
    WI.Minimized := False;
    { Hiding the focused form would leave its caption colour inactive on
      the form the user returns to. Move focus to the topmost visible one. }
    DRRefocusVisibleForm(WI);
  end;
  if WI.Visible then
  begin
    WI.Left := AWinControl.Left;
    WI.Top := AWinControl.Top;
    DRAdjustWindow(WI);
    WI.PendingDraw := True;
    CDWidgetset.DRRaiseWindow(WI);
  end;
  CDWidgetset.DRRequestFullRepaint;
end;

class function TCDWSCustomForm.GetText(const AWinControl: TWinControl;
  var AText: String): Boolean;
begin
  if AWinControl.Handle = 0 then Exit(False);
  AText := TDRMWindowInfo(AWinControl.Handle).Title;
  Result := True;
end;

class function TCDWSCustomForm.GetTextLen(const AWinControl: TWinControl;
  var ALength: Integer): Boolean;
var
  S: string;
begin
  Result := GetText(AWinControl, S);
  if Result then ALength := Length(S) else ALength := 0;
end;

class procedure TCDWSCustomForm.SetText(const AWinControl: TWinControl;
  const AText: String);
begin
  if AWinControl.Handle = 0 then Exit;
  TDRMWindowInfo(AWinControl.Handle).Title := AText;
  CDWidgetset.DRRequestFullRepaint;
end;

class function TCDWSCustomForm.GetClientBounds(const AWincontrol: TWinControl;
  var ARect: TRect): Boolean;
begin
  ARect := Bounds(0, 0, AWinControl.Width, AWinControl.Height);
  Result := True;
end;

class function TCDWSCustomForm.GetClientRect(const AWincontrol: TWinControl;
  var ARect: TRect): Boolean;
begin
  ARect := Bounds(0, 0, AWinControl.Width, AWinControl.Height);
  Result := True;
end;
