{%MainUnit customdrawnint.pas}
{ Local modifications by Qiufeng, DRM/KMS Widgetset Maintainer (QQ: 315795176),
  2026-12-01. Upstream original copyright stays with its respective authors.
  See docs/04-Source-Provenance-and-Acknowledgment.md. }

{ DRM/KMS-specific LCLIntf shims.  No compositor IME and no system
  clipboard, so the virtual-keyboard hooks are intentionally inert. }

function TCDWidgetSet.AskUser(const DialogCaption, DialogMessage: string;
  DialogType: LongInt; Buttons: TDialogButtons; HelpCtx: Longint): LongInt;
begin
  Result := inherited AskUser(DialogCaption, DialogMessage, DialogType,
    Buttons, HelpCtx);
end;

procedure TCDWidgetSet.HideVirtualKeyboard;
begin
end;

procedure TCDWidgetSet.ShowVirtualKeyboard;
begin
end;

function TCDWidgetSet.IsMobilePlatform: Boolean;
begin
  Result := False;
end;

{ A bare KMS scanout has no cursor plane: the backend composites one fixed
  arrow pointer into the framebuffer itself (see DRCursorDrawArrow).  The LCL
  still asks the widgetset for a handle for every standard cursor shape, and
  when it gets back 0 it falls back to loading the shape out of the LCL's
  resource bundle -- which an ordinary application does not link.  The result
  was an EResNotFound ('cur_2' ...) the first time a TSplitter, TPairSplitter
  or any control with a non-default Cursor was shown.  A pseudo handle tells
  the LCL "handled, do not look for a resource"; the shape is not used
  because the drawn pointer is always the arrow. }
function TCDWidgetSet.CreateStandardCursor(ACursor: SmallInt): HCURSOR;
begin
  Result := HCURSOR(PtrInt(Abs(ACursor)) + 1);
end;

function TCDWidgetSet.PromptUser(const DialogCaption: string;
  const DialogMessage: string; DialogType: LongInt; Buttons: PLongInt;
  ButtonCount: LongInt; DefaultIndex: LongInt; EscapeResult: LongInt): LongInt;
begin
  Result := inherited PromptUser(DialogCaption, DialogMessage, DialogType,
    Buttons, ButtonCount, DefaultIndex, EscapeResult);
end;

function TCDWidgetSet.RawImage_FromDevice(out ARawImage: TRawImage; ADC: HDC;
  const ARect: TRect): Boolean;
begin
  FillChar(ARawImage, SizeOf(ARawImage), 0);
  Result := False;
end;
