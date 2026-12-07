{ Local modifications by Qiufeng, DRM/KMS Widgetset Maintainer (QQ: 315795176),
  2026-12-01. Upstream original copyright stays with its respective authors.
  See docs/04-Source-Provenance-and-Acknowledgment.md. }
{ DRM/KMS form handling.  A "window" is an offscreen CustomDrawn image
  plus a rectangle on the single KMS framebuffer.  Z-order is the
  FWindowList order; the topmost window receives mouse input. }

var
  DRAdjustingWindow: Boolean = False;

{ Keep a window usable on the panel: the caption strip must stay on screen
  (it carries the only close/minimise/maximise controls there are), a form
  designed larger than the screen is shrunk to fit, and the window is never
  pushed past the right or bottom edge.  Re-entrant because resizing the
  form routes back through SetBounds. }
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
    finally
      DRAdjustingWindow := False;
    end;
  end;

  if WI.Left + WI.LCLForm.Width > SW then WI.Left := SW - WI.LCLForm.Width;
  if WI.Left < 0 then WI.Left := 0;
  if WI.Top + WI.MenuHeight + WI.LCLForm.Height > SH then
    WI.Top := SH - WI.LCLForm.Height - WI.MenuHeight;
  if WI.Top < WI.DecorHeight then WI.Top := WI.DecorHeight;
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
  CDWidgetset.FNeedRepaint := True;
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
  CDWidgetset.FNeedRepaint := True;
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
  if CDWidgetset.FKeyboardFocus = WI then CDWidgetset.FKeyboardFocus := nil;
  if CDWidgetset.FPointerFocus = WI then CDWidgetset.FPointerFocus := nil;
  if CDWidgetset.FDragWI = WI then CDWidgetset.FDragWI := nil;
  CDWidgetset.FocusedControl := nil;
  CDWidgetset.FocusedIntfControl := nil;
  Index := CDWidgetset.FWindowList.IndexOf(WI);
  if Index >= 0 then CDWidgetset.FWindowList.Delete(Index);
  WI.Free;
  CDWidgetset.FNeedRepaint := True;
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
  CDWidgetset.FNeedRepaint := True;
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
  CDWidgetset.FNeedRepaint := True;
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
  if WI.Visible then
  begin
    WI.Left := AWinControl.Left;
    WI.Top := AWinControl.Top;
    DRAdjustWindow(WI);
    WI.PendingDraw := True;
    CDWidgetset.DRRaiseWindow(WI);
  end;
  CDWidgetset.FNeedRepaint := True;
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
  CDWidgetset.FNeedRepaint := True;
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
