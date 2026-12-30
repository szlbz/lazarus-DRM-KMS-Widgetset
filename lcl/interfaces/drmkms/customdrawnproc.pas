{ Local modifications by Qiufeng, DRM/KMS Widgetset Maintainer (QQ: 315795176),
  2026-12-01. Upstream original copyright stays with its respective authors.
  See docs/04-Source-Provenance-and-Acknowledgment.md. }
unit customdrawnproc;

{$mode objfpc}{$H+}
{$include customdrawndefines.inc}

interface

uses
  // rtl+ftl
  Types, Classes, SysUtils,
  fpimage, fpcanvas, ftfont, Math,
  // LazUtils
  LazFileUtils, LazUTF8,
  {$ifndef CD_UseNativeText}
  // LazFreeType
  TTTypes, LazFreeTypeIntfDrawer, LazFreeType, EasyLazFreeType, IniFiles,
  {$endif}
  // Custom Drawn Canvas
  IntfGraphics, lazcanvas, lazregions, customdrawndrawers, customdrawncontrols,
  // LCL
  GraphType, Controls, LCLMessageGlue, WSControls, LCLType, LCLProc,
  StdCtrls, ExtCtrls, Forms, Graphics, ComCtrls, LMessages,
  InterfaceBase, LCLIntf;

type
  { TCDBaseControl }

  TCDBaseControl = class
  private
    FProps: TStringList;
    function GetProps(AnIndex: String): pointer;
    procedure SetProps(AnIndex: String; AValue: pointer);
  protected
    FWinControl: TWinControl;
  public
    Children: TFPList; // of TCDWinControl;
    // For scrolling a control
    // The initial values are x=0, y=0 After scrolling downwards (by dragging upwards)
    // it will be for example x=0, y=+27
    ScrollX, ScrollY: Integer;
    LastMousePos: TPoint;
    IsScrolling: Boolean;
    // Counter to keep track of when we requested Invalidate
    // Some systems like X11 and Win32 will keep sending unnecessary paint messages
    // so for them we just throw the previously painted image
    InvalidateCount: Integer;
    // painting objects
    ControlImage: TLazIntfImage;
    ControlCanvas: TLazCanvas;
    constructor Create; virtual;
    destructor Destroy; override;
    procedure IncInvalidateCount;
    function AdjustCoordinatesForScrolling(AX, AY: Integer): TPoint;
    procedure UpdateImageAndCanvas; virtual;
    function IsControlBackgroundVisible: Boolean; virtual;
    function GetWinControl: TWinControl; virtual;
    property Props[AnIndex:String]:pointer read GetProps write SetProps;
  end;

  { TCDWinControl }

  // WARNING: TCDWinControl and TCDForm are SIBLING classes under
  // TCDBaseControl, not parent-child. Never cast a TCDForm to a
  // TCDWinControl (or vice versa): the field layouts differ past
  // TCDBaseControl, so e.g. TCDWinControl(form.Handle).Region would
  // type-pun TCDForm.LCLForm into a region pointer, and writing through
  // .Region.Childs lands inside TComponent.FComponents of the form.
  // To branch on form-vs-non-form, test AWinControl.Parent against
  // TCustomForm at the LCL level (see TCDWSWinControl.CreateHandle for
  // the canonical pattern).
  TCDWinControl = class(TCDBaseControl)
  public
    Region: TLazRegionWithChilds;
    WinControl: TWinControl;
    CDControl: TCDControl;
    CDControlInjected: Boolean;
    procedure UpdateImageAndCanvas; override;
    function IsControlBackgroundVisible: Boolean; override;
    function GetWinControl: TWinControl; override;
  end;

  { TCDForm }

  // See WARNING on TCDWinControl: do not cross-cast.
  TCDForm = class(TCDBaseControl)
  public
    LCLForm: TCustomForm;
    NativeHandle: HWND;
    //
    LastMouseDownControl: TWinControl; // Stores the control which should receive the next MouseUp
    { Injected controls are children of real LCL controls. LCL's
      Application.FMouseControl tracks the LCL parent, so the injected CD
      control only gets CM_MOUSEENTER/LEAVE when the backend delivers them
      explicitly. Track the last one here so switching targets sends a LEAVE
      to the old control and an ENTER to the new one -- without this the
      csfMouseOver flag accumulates and hover colours never clear. }
    HoverCDControl: TWinControl;
    { Double-click synthesis. This backend delivers LM_LBUTTONDOWN only;
      LCL relies on LM_LBUTTONDBLCLK for OnDblClick (file dialogs, list
      boxes, ...). Keep the previous press so a second press on the same
      control within the system double-click interval can be reported. }
    LastClickControl: TWinControl;
    LastClickTime: LongWord;
    LastClickX, LastClickY: Integer;
    FocusedControl: TWinControl; // The control focused in the form
    FocusedIntfControl: TWinControl; // The intf control focused in the form
    LayoutAutoAdjusted: Boolean; // Indicates if the form layout was already auto-adjusted once
    { Form-level input gate. Toggled by TCDWidgetSet.EnableWindow. The
      LCL's TCustomForm.ShowModal calls Screen.DisableForms before the
      modal pump (when GetLCLCapability(lcModalWindow) = NO), which
      walks every form and EnableWindow(handle, False)s it. The
      mouse / keyboard callbacks check this flag and drop events that
      target a disabled form -- without that, modal dialogs are
      cosmetic only on customdrawn-Wayland (no compositor-side input
      blocking exists for same-process windows). }
    InputDisabled: Boolean;
    // For merging invalidate requests, currently utilized in X11
    InvalidateRequestedInAnyControl: Boolean;
    // painting objects which represent the composed form image, don't confuse with ControlImage/ControlCanvas
    Image: TLazIntfImage;
    Canvas: TLazCanvas;
    constructor Create; virtual;
    function GetFocusedControl: TWinControl;
    function GetFormVirtualHeight(AScreenHeight: Integer): Integer;
    procedure SanityCheckScrollPos();
    procedure UpdateImageAndCanvas; override;
    function IsControlBackgroundVisible: Boolean; override;
    function GetWinControl: TWinControl; override;
  end;

  TCDNonNativeForm = class(TCDForm)
  public
    Visible: Boolean;
  end;

  { TCDBitmap }

  TCDBitmap = class
  public
    Image: TLazIntfImage;
    destructor Destroy; override;
  end;

  TCDTimer = class
  public
    NativeHandle: PtrInt; // The X11 timer uses this to store the current time which is summed up to the next interval
    NativeGlobalReference: PtrInt; // Utilized in Android to store the global JNI reference
    Interval: integer;
    TimerFunc: TWSTimerProc;
  end;

  { TCDScrollBars -- bridges the LCLIntf scrollbar API (ShowScrollBar,
    SetScrollInfo, GetScrollInfo) for non-windowed clients (TCustomGrid
    etc.) to a pair of LCL TScrollBar children of the owning control.
    Customdrawn has no native non-client area, so the scrollbars live
    as children inside the owner; the owner is expected to track its
    own client-area shrinkage (TCustomGrid does this via its FGCache).

    Scrollbar children are only materialised when ShowScrollBar(*,True)
    is first called. Range / page / pos arrive earlier (TCustomGrid
    calls SetScrollInfo before ShowScrollBar in UpdateScrollBarRange);
    we cache them here and apply them on first creation. Creating the
    child in the middle of the owner's CreateWnd would re-enter the
    grid's own scrollbar bookkeeping, so deferral is the safer order.

    Stored on the owner's TCDBaseControl as Props['cdScrollBars']. }
  TCDScrollBars = class
  private
    FOwner: TWinControl;
    FHSB: TScrollBar;
    FVSB: TScrollBar;
    FInset: TPoint;               // client-area band currently reserved
    FUpdatingInset: Boolean;
    FHParams, FVParams: TScrollInfo; // pending values when the bar isn't yet created
    function BarThickness(ABar: TScrollBar; AHorizontal: Boolean): Integer;
    procedure UpdateClientInset;
    procedure HSBScroll(Sender: TObject; ScrollCode: TScrollCode; var ScrollPos: Integer);
    procedure VSBScroll(Sender: TObject; ScrollCode: TScrollCode; var ScrollPos: Integer);
    procedure DispatchScroll(LMMsg: Cardinal; ABar: TScrollBar;
      ScrollCode: TScrollCode; ScrollPos: Integer);
    function CreateBar(Kind: TScrollBarKind): TScrollBar;
    procedure ApplyParams(Bar: TScrollBar; const Info: TScrollInfo);
  public
    constructor Create(AOwner: TWinControl);
    destructor Destroy; override;
    function GetBar(SBStyle: Integer): TScrollBar;       // SB_HORZ / SB_VERT, may return nil
    procedure StoreParams(SBStyle: Integer; const Info: TScrollInfo); // updates pending + live
    procedure ReadParams(SBStyle: Integer; var Info: TScrollInfo);
    procedure SetVisibility(SBStyle: Integer; bShow: Boolean);  // SB_HORZ / VERT / BOTH
    procedure UpdateBarBounds;
    { Width/height the visible bars take away from the owner's client area.
      TCDWidgetSet.GetClientRect subtracts this, so LCL lays out content in
      the space the bars do not cover. }
    function ClientInset: TPoint;
  end;

// Returns the TCDScrollBars helper attached to AHandle, creating it on first
// access. AHandle must be a TCDBaseControl whose WinControl is non-nil.
function GetOrCreateScrollBars(AHandle: HWND): TCDScrollBars;
// Returns the helper, or nil if none was ever created. Doesn't allocate.
function FindScrollBars(AHandle: HWND): TCDScrollBars;

{ True only while a runtime palette/style change is being propagated.
  IsControlBackgroundVisible() normally skips a parent whose alClient child
  covers it; that optimization leaves TPageControl / TTabSheet cached images
  blitting the previous palette's background forever. During a switch the
  optimization must be bypassed so those images are rebuilt too. }
var
  CDForceDrawAllControlBackgrounds: Boolean = False;
  { Non-empty only during a dirty-rect repaint pass (RenderFormDirty).
    RenderWinControl skips controls whose clipped bounds miss every rectangle
    and blits only the dirty intersections, so a single tree walk suffices. }
  CDRenderDirtyRects: array of TRect = nil;

// Routines for form managing (both native and non-native)

procedure AddCDWinControlToForm(const AForm: TCustomForm; ACDWinControl: TCDWinControl);
function GetCDWinControlList(const AForm: TCustomForm): TFPList;

// Routines for non-native form managing
procedure InitNonNativeForms();
function GetCurrentForm(): TCDNonNativeForm;
function GetForm(AIndex: Integer): TCDNonNativeForm;
function GetFormCount(): Integer;
function AddNewForm(AForm: TCustomForm): TCDNonNativeForm;
procedure AddFormWithCDHandle(AHandle: TCDForm);
function FindFormWithNativeHandle(AHandle: HWND): TCDForm;
procedure ShowForm(ACDForm: TCDNonNativeForm);
procedure HideForm(ACDForm: TCDNonNativeForm);
procedure BringFormToFront(ACDForm: TCDNonNativeForm);
procedure SendFormToBack(ACDForm: TCDNonNativeForm);
function FindTopMostVisibleForm: TCDNonNativeForm;

// Routines for non-native wincontrol

procedure UpdateControlLazImageAndCanvas(var AImage: TLazIntfImage;
  var ACanvas: TLazCanvas; AWidth, AHeight: Integer; AFormat: TLazCanvasImageFormat;
  AData: Pointer = nil; AForceUpdate: Boolean = False;
  AFreeImageOnUpdate: Boolean = True; ADataOwner: Boolean = True);
procedure DrawFormBackground(var AImage: TLazIntfImage; var ACanvas: TLazCanvas; AForm: TCustomForm);
procedure RenderChildWinControls(var AImage: TLazIntfImage;
  var ACanvas: TLazCanvas; ACDControlsList: TFPList; ACDForm: TCDForm;
  const AParentClip: TRect);
function RenderWinControl(var AImage: TLazIntfImage;
  var ACanvas: TLazCanvas; ACDWinControl: TCDWinControl; ACDForm: TCDForm;
  const AParentClip: TRect): Boolean;
procedure RenderWinControlAndChildren(var AImage: TLazIntfImage;
  var ACanvas: TLazCanvas; ACDWinControl: TCDWinControl; ACDForm: TCDForm;
  const AParentClip: TRect);
procedure RenderForm(var AImage: TLazIntfImage;
  var ACanvas: TLazCanvas; AForm: TCustomForm);
{ Repaint only the given rectangles instead of blitting every control on the
  form.  Used by the DRM/KMS backend for small timer/hover invalidations. }
procedure RenderFormDirty(var AImage: TLazIntfImage;
  var ACanvas: TLazCanvas; AForm: TCustomForm;
  const ADirtyRects: array of TRect);
{ Marks every control image in the widgetset tree as needing a rebuild.
  The tree mirrors what RenderForm walks, so it also reaches controls nested
  in page controls, which the LCL-side TWinControl walk misses (their parent
  link goes through the injected TCDTabSheet). Used by runtime style and
  palette switches: without it those controls keep blitting the old image. }
procedure CDMarkControlTreeInvalid(ACDWinControl: TCDWinControl);
{ Marks every control image of one form, starting from the very list the
  renderer walks (GetCDWinControlList). A form handle is a TCDForm, which is a
  SIBLING of TCDWinControl, so a form cannot be passed to
  CDMarkControlTreeInvalid directly -- that cast would type-pun LCLForm into
  WinControl and the walk would dereference a form as if it were a control. }
procedure CDMarkFormTreeInvalid(AForm: TCustomForm);
{ TWinControl keeps a cached brush for the erase-background pass and only
  refreshes it when the Color value really changes (TWinControl.SetColor).
  Re-assigning the same symbolic colour is a no-op, so the control keeps
  erasing with the previous palette. Toggling through clNone and back
  refreshes that brush while the control keeps its symbolic colour, which is
  what makes a second and third palette switch work as well. }
procedure CDRefreshControlEraseBrush(AWinControl: TWinControl);
function FindControlWhichReceivedEvent(AForm: TCustomForm;
  AControlsList: TFPList; AX, AY: Integer): TWinControl;
function IsHostScrollBarOf(AControl, AParent: TWinControl): Boolean;
function FindControlPositionRelativeToTheForm(ALCLControl: TWinControl; AConsiderScrolling: Boolean = False): TPoint;
function FormPosToControlPos(ALCLControl: TWinControl; AX, AY: Integer): TPoint;

// Other routines

function DateTimeToMilliseconds(aDateTime: TDateTime): Int64;
function IsValidDC(ADC: HDC): Boolean;
function IsValidGDIObject(AGDIObj: HGDIOBJ): Boolean;
function IsValidBitmap(ABitmap: HBITMAP): Boolean;
function RemoveAccelChars(AStr: string): string;

{ Diagnostic only: how many times a form's paint message has been sent. A
  label painted twice without a background fill in between comes out visibly
  bolder, and alternating bold/normal frames are exactly the "text flickers
  while typing" symptom. Comparing this counter before and after RenderForm
  separates "labels painted twice inside one render" from "the LCL repaints
  on its own somewhere else". }
var
  CDFormPaintCount: LongInt = 0;
  CDTextOutCount: LongInt = 0;

// Timers list management (for platforms that need it)

procedure InitTimersList();
procedure AddTimer(ATimer: TCDTimer);
function GetTimer(AIndex: Integer): TCDTimer;
function GetTimerCount(): Integer;
function GetSmallestTimerInterval(): Integer;
procedure RemoveTimer(ATimer: TCDTimer);
function FindTimerWithNativeHandle(ANativeHandle: PtrInt): TCDTimer;

// Font choosing routines

{$ifndef CD_UseNativeText}
procedure VerifyAndCleanUpFontDirectories(AFontDirectories: TStringList);
procedure FontsScanForTTF(APath: string; var AFontTable: THashedStringList);
procedure FontsScanDir(APath: string; var AFontPaths: TStringList; var AFontList: THashedStringList);
{$endif}

implementation

uses customdrawnint;

var
  // List with the Z-order of non-native forms, index=0 is the bottom-most form
  NonNativeForms: TFPList = nil;
  lCurrentForm: TCDNonNativeForm = nil;

  // List of timers
  TimersList: TFPList = nil;

procedure AddCDWinControlToForm(const AForm: TCustomForm; ACDWinControl: TCDWinControl);
var
  lWindowInfo: TCDForm;
begin
  lWindowInfo := TCDForm(AForm.Handle);
  if lWindowInfo.Children = nil then lWindowInfo.Children := TFPList.Create;
  lWindowInfo.Children.Add(ACDWinControl);
end;

function GetCDWinControlList(const AForm: TCustomForm): TFPList;
var
  lWindowInfo: TCDForm;
begin
  lWindowInfo := TCDForm(AForm.Handle);
  if lWindowInfo.Children = nil then lWindowInfo.Children := TFPList.Create;
  Result := lWindowInfo.Children;
end;

procedure InitNonNativeForms();
begin
  if NonNativeForms <> nil then Exit;
  NonNativeForms := TFPList.Create;
end;

function GetCurrentForm(): TCDNonNativeForm;
begin
  {$IFDEF VerboseCDForms}
    DebugLn('GetCurrentForm');
  {$ENDIF}
  Result := lCurrentForm;
end;

function GetForm(AIndex: Integer): TCDNonNativeForm;
begin
  InitNonNativeForms();
  Result := TCDNonNativeForm(NonNativeForms.Items[AIndex]);
end;

function GetFormCount: Integer;
begin
  InitNonNativeForms();
  Result := NonNativeForms.Count;
end;

function AddNewForm(AForm: TCustomForm): TCDNonNativeForm;
var
  lFormInfo: TCDNonNativeForm;
begin
  {$IFDEF VerboseCDForms}
    DebugLn('AddNewForm');
  {$ENDIF}
  lFormInfo := TCDNonNativeForm.Create;
  lFormInfo.LCLForm := AForm;
  AddFormWithCDHandle(lFormInfo);
  Result := lFormInfo;
end;

procedure AddFormWithCDHandle(AHandle: TCDForm);
begin
  InitNonNativeForms();
  NonNativeForms.Insert(0, AHandle);
end;

function FindFormWithNativeHandle(AHandle: HWND): TCDForm;
var
  lCDForm: TCDForm;
  i: Integer;
begin
  Result := nil;
  InitNonNativeForms();
  for i := 0 to NonNativeForms.Count - 1 do
  begin
    lCDForm := TCDForm(NonNativeForms.Items[i]);
    if lCDForm.NativeHandle = AHandle then
    begin
      Result := lCDForm;
      Exit;
    end;
  end;
end;

procedure ShowForm(ACDForm: TCDNonNativeForm);
begin
  {$IFDEF VerboseCDForms}
    DebugLn(Format('ShowForm LCLForm=%s:%s', [ACDForm.LCLForm.Name, ACDForm.LCLForm.ClassName]));
  {$ENDIF}
  ACDForm.Visible := True;
  BringFormToFront(ACDForm);
  lCurrentForm := ACDForm;
end;

procedure HideForm(ACDForm: TCDNonNativeForm);
begin
  ACDForm.Visible := False;
  // update the Current Form if required, and invalidate too
  if lCurrentForm = ACDForm then
  begin
    lCurrentForm := FindTopMostVisibleForm();
    LCLIntf.InvalidateRect(HWND(lCurrentForm), nil, True);
  end;
  // Warn the LCL that the form was hidden
  LCLSendCloseQueryMsg(ACDForm.LCLForm);
end;

procedure BringFormToFront(ACDForm: TCDNonNativeForm);
var
  lCount, lCurIndex: Integer;
begin
  InitNonNativeForms();
  lCount := NonNativeForms.Count;
  lCurIndex := NonNativeForms.IndexOf(ACDForm);
  {$IFDEF VerboseCDForms}
    DebugLn(Format('BringFormToFront lOldIndex=%d lNewIndex=%d', [lCurIndex, lCount-1]));
  {$ENDIF}
  NonNativeForms.Move(lCurIndex, lCount-1);
end;

procedure SendFormToBack(ACDForm: TCDNonNativeForm);
var
  lCurIndex: Integer;
begin
  // Hide the form
  ACDForm.Visible := False;

  InitNonNativeForms();
  lCurIndex := NonNativeForms.IndexOf(ACDForm);
  {$IFDEF VerboseCDForms}
    DebugLn(Format('SendFormToBack lOldIndex=%d lNewIndex=0', [lCurIndex]));
  {$ENDIF}
  NonNativeForms.Move(lCurIndex, 0);
end;

function FindTopMostVisibleForm: TCDNonNativeForm;
var
  lCount: Integer;
  lForm: TCDNonNativeForm;
  i: Integer;
begin
  Result := nil;
  InitNonNativeForms();
  // Iterate starting from Count to zero until we find a visible form
  lCount := NonNativeForms.Count;

  for i := lCount-1 downto 0 do
  begin
    lForm := TCDNonNativeForm(NonNativeForms.Items[i]);
    if lForm.Visible then
    begin
      Result := lForm;
      Break;
    end;
  end;
  {$IFDEF VerboseCDForms}
    DebugLn(Format('FindTopMostVisibleForm FoundIndex=%d FoundForm=%s:%s',
      [i, Result.LCLForm.Name, Result.LCLForm.ClassName]));
  {$ENDIF}
end;

// If AForceUpdate=True then it will update even if the width and height remain the same
procedure UpdateControlLazImageAndCanvas(var AImage: TLazIntfImage;
  var ACanvas: TLazCanvas; AWidth, AHeight: Integer; AFormat: TLazCanvasImageFormat;
  AData: Pointer = nil; AForceUpdate: Boolean = False;
  AFreeImageOnUpdate: Boolean = True; ADataOwner: Boolean = True);
var
  lRawImage: TRawImage;
  lPixelSize: Byte;
begin
  {$IFDEF VerboseCDLazCanvas}
    DebugLn(Format(':>[UpdateControlLazImageAndCanvas] Input Image: %x Canvas: %x',
      [PtrInt(AImage), PtrInt(ACanvas)]));
  {$ENDIF}
  // Check if the image needs update
  if (AImage = nil) or (AWidth <> AImage.Width) or (AHeight <> AImage.Height)
    or AForceUpdate then
  begin
    if (AImage <> nil) and AFreeImageOnUpdate then AImage.Free;
    // Free the canvas and create a new one if it is a dummy Canvas created for text metrics reading by GetDC(control)
    if (ACanvas <> nil) and ACanvas.HasNoImage then
    begin
      ACanvas.Free;
      ACanvas := nil;
    end;

    lRawImage.Init;
    case AFormat of
    clfRGB16_R5G6B5:  lRawImage.Description.Init_BPP16_R5G6B5(AWidth, AHeight);
    clfRGB24:  lRawImage.Description.Init_BPP24_R8G8B8_BIO_TTB(AWidth, AHeight);
    clfRGB24UpsideDown: lRawImage.Description.Init_BPP24_R8G8B8_BIO_TTB_UpsideDown(AWidth, AHeight);
    clfBGR24:  lRawImage.Description.Init_BPP24_B8G8R8_BIO_TTB(AWidth, AHeight);
    clfBGRA32: lRawImage.Description.Init_BPP32_B8G8R8A8_BIO_TTB(AWidth, AHeight);
    clfRGBA32: lRawImage.Description.Init_BPP32_R8G8B8A8_BIO_TTB(AWidth, AHeight);
    clfARGB32: lRawImage.Description.Init_BPP32_A8R8G8B8_BIO_TTB(AWidth, AHeight);
    end;

    // Now connect the pixel buffer or create one
    if AData = nil then lRawImage.CreateData(True)
    else
    begin
      case AFormat of
      clfRGB16_R5G6B5:
        lPixelSize := 2;
      clfRGB24, clfRGB24UpsideDown, clfBGR24:
        lPixelSize := 3;
      clfBGRA32, clfRGBA32, clfARGB32:
        lPixelSize := 4;
      end;

      lRawImage.Data := AData;
      lRawImage.DataSize := AWidth * lPixelSize * AHeight;
    end;

    AImage := TLazIntfImage.Create(AWidth, AHeight);
    AImage.SetRawImage(lRawImage, ADataOwner);

    if (ACanvas <> nil) then ACanvas.Free;
    ACanvas := TLazCanvas.Create(AImage);
    ACanvas.ImageFormat := AFormat;
  end;
  {$IFDEF VerboseCDLazCanvas}
    DebugLn(Format(':<[UpdateControlLazImageAndCanvas] Output Image: %x Canvas: %x',
      [PtrInt(AImage), PtrInt(ACanvas)]));
  {$ENDIF}
end;

procedure DrawFormBackground(var AImage: TLazIntfImage; var ACanvas: TLazCanvas; AForm: TCustomForm);
var
  lColor: TColor;
begin
  ACanvas.SaveState;
  ACanvas.ResetCanvasState;
  lColor := AForm.Color;
  if (lColor <> clForm) and (lColor <> clDefault) then
    lColor := ColorToRGB(lColor)
  else
    lColor := ColorToRGB(clForm);
  ACanvas.Brush.FPColor := TColorToFPColor(lColor);
  ACanvas.Pen.FPColor := TColorToFPColor(lColor);
  ACanvas.Rectangle(0, 0, AImage.Width, AImage.Height);
  ACanvas.RestoreState(-1);
end;

// This does not render the win control itself, only it's children
// The WinControls themselves will render child TControls not descending from TWinControl
procedure RenderChildWinControls(var AImage: TLazIntfImage;
  var ACanvas: TLazCanvas; ACDControlsList: TFPList; ACDForm: TCDForm;
  const AParentClip: TRect);
var
  i, lChildrenCount: Integer;
  lCDWinControl: TCDWinControl;
begin
  lChildrenCount := ACDControlsList.Count;
  {$ifdef VerboseCDWinControl}
  DebugLn(Format('[RenderChildWinControls] ACanvas=%x ACDControlsList=%x lChildrenCount=%d',
    [PtrInt(ACanvas), PtrInt(ACDControlsList), lChildrenCount]));
  {$endif}

  for i := 0 to lChildrenCount-1 do
  begin
    {$ifdef VerboseCDWinControl}
    DebugLn(Format('[RenderChildWinControls] i=%d', [i]));
    {$endif}

    lCDWinControl := TCDWinControl(ACDControlsList.Items[i]);

    RenderWinControlAndChildren(AImage, ACanvas, lCDWinControl, ACDForm, AParentClip);
  end;
end;

// Renders a WinControl, but not it's children
// Returns if the control is visible and therefore if its children should be rendered
{ Ascent and descent, in pixels, of a face at APoints. Control text is
  positioned from them instead of a fraction of the line height, so a
  machine that resolves 'default' to a different family still gets the
  same optical placement. }
procedure CDFontMetrics(const APath: string; APoints: Integer;
  out AAscent, ADescent: Integer);
{$ifndef CD_UseNativeText}
var
  Font: EasyLazFreeType.TFreeTypeFont;
{$endif}
begin
  {$ifndef CD_UseNativeText}
  Font := EasyLazFreeType.TFreeTypeFont.Create;
  try
    Font.Name := APath;
    Font.SizeInPoints := APoints;
    AAscent := Round(Font.Ascent);
    ADescent := Round(Font.Descent);
  finally
    Font.Free;
  end;
  if (AAscent <= 0) or (ADescent < 0) then
  begin
    AAscent := Round(APoints * 96 / 72 * 0.8);
    ADescent := Round(APoints * 96 / 72 * 0.2);
  end;
  {$else}
  AAscent := Round(APoints * 96 / 72 * 0.8);
  ADescent := Round(APoints * 96 / 72 * 0.2);
  {$endif}
end;

{ A group caption is secondary to the controls inside the group, so it is
  rendered a little smaller than the control font (as GTK / Windows native
  group boxes do). Both painting sites -- the cached DrawGroupBox frame and
  the WLDualTextOut glyphs -- go through this single helper so the caption
  size, the frame notch and the erase rectangle always stay in sync. }
const
  CDGroupCaptionFontPercent = 88;

function CDGroupCaptionHeight(AFont: TFont): Integer;
var
  lH: Integer;
begin
  lH := Abs(AFont.Height);
  if lH = 0 then lH := MulDiv(AFont.Size, 96, 72);
  if lH = 0 then lH := 12;
  Result := MulDiv(lH, CDGroupCaptionFontPercent, 100);
  if Result < 8 then Result := 8;
end;

{ Fill a control's cached BGRA32 image with a solid colour in one tight pass.
  Used for the TPanel/TabSheet background instead of TLazCanvas.Rectangle,
  which walks the brush through the FPU per pixel and cost ~6 ms for a full
  800x360 page on ARM32.  Returns False when the image layout is not the
  packed BGRA32 the widgetset normally allocates, so the caller can fall
  back to the canvas path. }
function CDFastFillControlImage(AImage: TLazIntfImage; AColor: TColor): Boolean;
var
  D: TRawImageDescription;
  V: LongWord;
  Y: Integer;
begin
  Result := False;
  if (AImage = nil) or (AImage.Width <= 0) or (AImage.Height <= 0) then Exit;
  D := AImage.DataDescription;
  if not ((D.BitsPerPixel = 32) and (D.Format = ricfRGBA) and
          (D.RedShift = 16) and (D.GreenShift = 8) and (D.BlueShift = 0) and
          (D.AlphaPrec = 8)) then
    Exit;
  V := ((LongWord(AColor) shr 16) and $FF) or
       (((LongWord(AColor) shr 8) and $FF) shl 8) or
       ((LongWord(AColor) and $FF) shl 16) or $FF000000;
  for Y := 0 to AImage.Height - 1 do
    FillDWord(PLongWord(AImage.GetDataLineStart(Y))^, AImage.Width, V);
  Result := True;
end;

function RenderWinControl(var AImage: TLazIntfImage; var ACanvas: TLazCanvas;
  ACDWinControl: TCDWinControl; ACDForm: TCDForm;
  const AParentClip: TRect): Boolean;
var
  lWinControl, lParentControl: TWinControl;
  struct : TPaintStruct;
  lCanvas: TCanvas;
  lControlCanvas: TLazCanvas;
  lBaseWindowOrg: TPoint;
  lControlStateEx: TCDControlStateEx;
  lDrawControl: Boolean;
  lRegion:TLazRegionWithChilds;
  lFontPath: String;
  lLF: TLogFont;
  lWasClipping: Boolean;
  lGroupPoints: Integer;
  lGroupAscent, lGroupDescent: Integer;
  lGroupCaptionMiddle: Integer;
  lGroupCaptionW: Integer;
  lCaptionFont: TFont;
  lClipRect, lParentClipRect: TRect;
  lBlitDest: TRect;
  K: Integer;
  DirtyHit: Boolean;
begin
  Result := False;

  lWinControl := ACDWinControl.WinControl;

  {$ifdef VerboseCDWinControl}
  DebugLn(Format('[RenderWinControl] lWinControl=%x Name=%s:%s Left=%d'
    + ' Top=%d Width=%d Height=%d', [PtrInt(lWinControl), lWinControl.Name, lWinControl.ClassName,
    lWinControl.Left, lWinControl.Top, lWinControl.Width, lWinControl.Height]));
  {$endif}

  if lWinControl.Visible = False then Exit;

  { A zero-sized control would create a zero-dimension TLazIntfImage
    in UpdateImageAndCanvas, whose FLineStarts table is never built --
    a subsequent CanvasCopyRect then crashes in GetDataLineStart on
    the nil positions array. There's nothing meaningful to render
    here. }
  if (lWinControl.Width <= 0) or (lWinControl.Height <= 0) then Exit;

  // Disable the drawing itself, but keep the window org and region operations
  // or else clicking and other things are broken
  lDrawControl := ACDWinControl.IsControlBackgroundVisible() or
                  CDForceDrawAllControlBackgrounds;

  // Save the Canvas state
  ACanvas.SaveState;
  ACanvas.ResetCanvasState;

  // lBaseWindowOrg makes debugging easier
  // Iterate to find the appropriate BaseWindowOrg relative to the parent control
  lBaseWindowOrg := FindControlPositionRelativeToTheForm(lWinControl);
  ACanvas.BaseWindowOrg := Point(lBaseWindowOrg.X, lBaseWindowOrg.Y - ACDForm.ScrollY);
  ACanvas.WindowOrg := Point(0, 0);

  // Prepare the clippping relative to the form
  ACanvas.Clipping := True;
  ACDWinControl.Region.Rect := Bounds(lBaseWindowOrg.X, lBaseWindowOrg.Y - ACDForm.ScrollY,
    lWinControl.Width, lWinControl.Height);
  { A child must never paint outside its parent. RenderWinControl replaces
    the canvas region with the child's own bounds, so without this
    intersection a button scrolled below a TScrollBox keeps drawing over
    the form background (and its glyphs cover the next sibling). All
    clipping travels as plain TRects: TFPCustomCanvas.SetClipRegion frees
    the region object it holds on the next assignment, so no region object
    may be kept around or passed down the render tree -- only rectangles. }
  lClipRect := ACDWinControl.Region.Rect;
  if (AParentClip.Right > AParentClip.Left) and
     (AParentClip.Bottom > AParentClip.Top) then
    if not IntersectRect(lClipRect, lClipRect, AParentClip) then
    begin
      { The control lies completely outside its parent (e.g. an item of a
        TScrollBox scrolled past the bottom). Skip the whole subtree: the
        injected TCDIntf* child below would otherwise receive an empty
        parent clip and paint itself at full bounds, outside the parent. }
      ACanvas.RestoreState(-1);
      Exit(False);
    end;
  { Dirty-rect pass: skip the whole subtree when none of the dirty rectangles
    touch this control's clipped bounds. }
  if Length(CDRenderDirtyRects) > 0 then
  begin
    DirtyHit := False;
    for K := 0 to High(CDRenderDirtyRects) do
      if IntersectRect(lBlitDest, lClipRect, CDRenderDirtyRects[K]) then
      begin
        DirtyHit := True;
        Break;
      end;
    if not DirtyHit then
    begin
      ACanvas.RestoreState(-1);
      Exit(False);
    end;
  end;
  lRegion := TLazRegionWithChilds.Create;
  lRegion.SetAsSimpleRectRegion(lClipRect);
  ACanvas.ClipRegion := lRegion;

  lControlCanvas := ACanvas;

  {$ifdef WLDIAG_TEXTSHAKE}
  if (GetEnvironmentVariable('WLDBG_GB') <> '') and (lWinControl is TCustomGroupBox) then
    WriteLn(StdErr, Format('[gb] %s.%s inval=%d drawbg=%s children=%s w=%d h=%d',
      [lWinControl.Name, lWinControl.ClassName, ACDWinControl.InvalidateCount,
       BoolToStr(lDrawControl, True),
       IntToStr(Ord(ACDWinControl.Children <> nil)) + '/' +
         IntToStr(IfThen(ACDWinControl.Children <> nil, ACDWinControl.Children.Count, 0)),
       lWinControl.Width, lWinControl.Height]));
  {$endif}

  if ACDWinControl.InvalidateCount > 0 then
  begin
    if lDrawControl then
    begin
    ACDWinControl.UpdateImageAndCanvas();
    lControlCanvas := ACDWinControl.ControlCanvas;
    { The control canvas is reused across paints and keeps whatever window
      origin the last drawer left behind.  LCL paints the control and its
      graphic children (labels, paint boxes) through this canvas, so a stale
      origin shifts every one of them out of the cached image -- which is why
      nested TLabel/TPaintBox came out blank while windowed controls (drawn
      by the drawers at the blit stage) were fine. }
    lControlCanvas.WindowOrg := Point(0, 0);
    lControlCanvas.BaseWindowOrg := Point(0, 0);
    ACDWinControl.InvalidateCount := 0;

    // Special drawing for some native controls
    if (lWinControl is TCustomPanel) or (lWinControl is TTabSheet)
     or (lWinControl is TCustomPage) or (lWinControl is TNotebook)  then
    begin
      // Erase the background of TPanel controls, since it can draw it's own border, but fails to draw it's own background
      // and also erase the background for TTabSheet (children of TPageControl) and TCustomPage (children of TNotebook)
      if not CDFastFillControlImage(ACDWinControl.ControlImage,
        lWinControl.GetRGBColorResolvingParent()) then
      begin
        lControlCanvas.SaveState;
        lControlCanvas.Brush.FPColor := TColorToFPColor(lWinControl.GetRGBColorResolvingParent());
        lControlCanvas.Pen.FPColor := lControlCanvas.Brush.FPColor;
        lControlCanvas.Rectangle(Bounds(0, 0, lWinControl.Width, lWinControl.Height));
        lControlCanvas.RestoreState(-1);
      end;
    end;

    // Send the drawing message
    {$ifdef VerboseCDWinControl}
    DebugLn('[RenderWinControl] before LCLSendPaintMsg');
    {$endif}
    FillChar(struct, SizeOf(TPaintStruct), 0);
    struct.hdc := HDC(lControlCanvas);
    LCLSendEraseBackgroundMsg(lWinControl, struct.hdc);
    LCLSendPaintMsg(lWinControl, struct.hdc, @struct);
    {$ifdef VerboseCDWinControl}
    DebugLn('[RenderWinControl] after LCLSendPaintMsg');
    {$endif}

    { The GroupBox frame and caption are painted AFTER the LCL erase/paint
      messages above: the erase-background handler fills the whole client
      area and wipes anything painted before it, which is why the frame
      never showed up. TCustomGroupBox paints nothing itself (it has no
      Paint override), so the frame must come entirely from the widgetset. }
    if lWinControl is TCustomGroupBox then
    begin
      lControlCanvas.SaveState;
      lControlStateEx := TCDControlStateEx.Create;
      lCaptionFont := TFont.Create;
      try
        { Shrink the caption font relative to the group's own font so the
          title reads as secondary to the controls inside. DrawGroupBox uses
          AStateEx.Font both for the frame notch (via CDWLCaptionMiddleProc)
          and for CDTextOutSafe, so scaling here keeps the notch, the frame
          line and the cached caption glyphs aligned. The glyphs painted on
          the form canvas further down use CDGroupCaptionHeight too. }
        lCaptionFont.Assign(lWinControl.Font);
        lCaptionFont.Height := -CDGroupCaptionHeight(lWinControl.Font);
        lControlStateEx.Font := lCaptionFont;
        { Leave the cached control image caption-free: the title straddles the
          frame line and is painted on the form canvas below. Drawing it here
          too left stale glyphs behind the notch whenever the notch/erase
          width disagreed with the cached text extent, which showed up as a
          doubled last character after a partial repaint (e.g. closing a
          ComboBox drop-down). }
        lControlStateEx.Caption := '';
        lControlStateEx.ParentRGBColor := lWinControl.GetRGBColorResolvingParent();
        { TCDControlStateEx's fields are plain data with no setter linkage:
          DrawGroupBox fills the background with FPParentRGBColor, which
          stays zeroed (black) unless set explicitly. Before the reorder
          the black fill was hidden underneath the erase-background pass;
          now that the frame is drawn last it must be correct. }
        lControlStateEx.FPParentRGBColor :=
          TColorToFPColor(lControlStateEx.ParentRGBColor);
        GetDefaultDrawer().DrawGroupBox(lControlCanvas, Point(0,0),
          Size(lWinControl.Width, lWinControl.Height), [], lControlStateEx);
      finally
        lControlStateEx.Free;
        lCaptionFont.Free;
        lControlCanvas.RestoreState(-1);
      end;
    end;

    end;
    { A control that is completely covered by a child has lDrawControl
      false: nothing is painted or blitted for it, but its pending
      invalidation must still be cleared.  Leaving the count set kept the
      control in every subsequent dirty-rect collection, so the whole active
      page was repainted and re-blitted on every timer tick. }
    ACDWinControl.InvalidateCount := 0;
  end;

  // Here we actually blit the control to the form canvas
  if lDrawControl then
  begin
    { CanvasCopyRect moves raw scanlines and IGNORES the canvas clip region,
      so the intersection computed above would have no effect on the blit
      and a control scrolled below its parent (TScrollBox) would still
      paint through. Apply the clip here: shrink the blit to the part of
      the control that survives the clip rectangle. }
    lBlitDest := Bounds(lBaseWindowOrg.X, lBaseWindowOrg.Y - ACDForm.ScrollY,
      lWinControl.Width, lWinControl.Height);
    if Length(CDRenderDirtyRects) > 0 then
    begin
      for K := 0 to High(CDRenderDirtyRects) do
        if IntersectRect(lBlitDest, lClipRect, CDRenderDirtyRects[K]) then
          ACanvas.CanvasCopyRect(ACDWinControl.ControlCanvas,
            lBlitDest.Left - lBaseWindowOrg.X,
            lBlitDest.Top - (lBaseWindowOrg.Y - ACDForm.ScrollY),
            lBlitDest.Left - lBaseWindowOrg.X,
            lBlitDest.Top - (lBaseWindowOrg.Y - ACDForm.ScrollY),
            lBlitDest.Right - lBlitDest.Left,
            lBlitDest.Bottom - lBlitDest.Top);
    end
    else if IntersectRect(lBlitDest, lBlitDest, lClipRect) then
      ACanvas.CanvasCopyRect(ACDWinControl.ControlCanvas,
        lBlitDest.Left - lBaseWindowOrg.X,
        lBlitDest.Top - (lBaseWindowOrg.Y - ACDForm.ScrollY),
        lBlitDest.Left - lBaseWindowOrg.X,
        lBlitDest.Top - (lBaseWindowOrg.Y - ACDForm.ScrollY),
        lBlitDest.Right - lBlitDest.Left,
        lBlitDest.Bottom - lBlitDest.Top);
  end;
  { Group captions straddle the frame line -- half of the text height above
    the line, half below, the way GTK and Win32 draw them. The upper half
    falls outside the control rect, and the control canvas is only
    Width x Height, so the glyphs cannot be cached there: the blit would cut
    them. They are painted here instead, every time the control is blitted.

    Painting them must NOT be tied to InvalidateCount. Only the first render
    of a control enters the invalidation branch above; every later repaint
    re-blits the cached control image over the form, so a caption drawn once
    would be wiped by the next frame -- which is exactly what made the group
    titles vanish.

    WLDualTextOut rasterises straight into ACanvas.Image and works in
    absolute image pixels; it does not apply BaseWindowOrg the way TextOut
    does, so the control offset is added by hand. }
  if lDrawControl and (lWinControl is TCustomGroupBox) and (lWinControl.Caption <> '') then
  begin
    FillChar(lLF, SizeOf(lLF), 0);
    { Same reduced size as the cached caption above; otherwise the glyphs
      painted here would be larger than the notch/frame drawn by the drawer. }
    lLF.lfHeight := -CDGroupCaptionHeight(lWinControl.Font);
    StrPCopy(lLF.lfFaceName, 'default');
    lFontPath := CDWidgetSet.BackendGetFontPath(lLF, '');
    if lFontPath <> '' then
    begin
      lGroupPoints := MulDiv(Abs(lLF.lfHeight), 72, 96);
      if lGroupPoints < 7 then lGroupPoints := 7;
      { Both offsets come from the face's ascent/descent, so the caption keeps
        its optical position on a machine whose 'default' font differs. The
        frame line sits at half the glyph height, matching the value
        TCDDrawerCommon.DrawGroupBox uses for the top border. }
      CDFontMetrics(lFontPath, lGroupPoints, lGroupAscent, lGroupDescent);
      { Same value DrawGroupBox uses for its top border, so the caption really
        straddles the line that was drawn. }
      lGroupCaptionMiddle := 0;
      if Assigned(CDWLCaptionMiddleProc) then
        lGroupCaptionMiddle := CDWLCaptionMiddleProc(Abs(lLF.lfHeight));
      if lGroupCaptionMiddle <= 0 then
        lGroupCaptionMiddle := (lGroupAscent + lGroupDescent) div 2;
      lWasClipping := ACanvas.Clipping;
      ACanvas.Clipping := False;
      try
        { Notch: clear the frame line behind the caption before the glyphs go
          down, otherwise the line runs through the text. }
        ACanvas.Pen.Style := psClear;
        ACanvas.Brush.Style := bsSolid;
        ACanvas.Brush.FPColor :=
          TColorToFPColor(lWinControl.GetRGBColorResolvingParent());
        { Erase width must cover the measured caption: CJK glyphs advance
          wider than lGroupPoints, so the old UTF8Length * point-size estimate
          cut off the tail of the last character and left the frame line
          crossing it. }
        lGroupCaptionW := CDWLTextWidthOf(lFontPath, lGroupPoints, lWinControl.Caption);
        if lGroupCaptionW <= 0 then
          lGroupCaptionW := UTF8Length(lWinControl.Caption) * lGroupPoints;
        ACanvas.Rectangle(Bounds(3, 0, lGroupCaptionW + 12,
          lGroupCaptionMiddle * 2));
        ACanvas.Brush.Style := bsClear;
        { Resolve the symbolic colour through the widgetset so group captions
          follow the active palette. TColorToFPColor(clBtnText) bakes in the
          light-theme black and survives palette switches, leaving the title
          unreadable on a dark group box. }
        WLDualTextOut(ACanvas, 6 + lBaseWindowOrg.X,
          lGroupCaptionMiddle + (lGroupAscent - lGroupDescent) div 2
            + lBaseWindowOrg.Y - ACDForm.ScrollY,
          lWinControl.Caption, lFontPath, lGroupPoints,
          TColorToFPColor(ColorToRGB(clBtnText)));
      finally
        ACanvas.Clipping := lWasClipping;
      end;
    end;
  end;

  // Now restore it
  ACanvas.RestoreState(-1);

  Result := True;
end;

procedure CDRefreshControlEraseBrush(AWinControl: TWinControl);
var
  lColor, lResolved: TColor;
begin
  if AWinControl = nil then Exit;
  lColor := AWinControl.Color;
  if lColor = clNone then Exit;

  { GetRGBColorResolvingParent walks the parent chain and resolves clDefault
    through GetSysColor (current palette), while TWinControl.SetColor leaves
    the cached FBrush.Color untouched when Color is clDefault. LCL TPanel.Paint
    then erases with that stale RGB on top of our freshly filled rectangle --
    which is why an alClient panel kept the first palette's background after
    every runtime switch. Re-assign the Colour to fire its normal refresh for
    symbolic colours, then write the resolved value into the brush as well. }
  lResolved := AWinControl.GetRGBColorResolvingParent;
  AWinControl.Color := clNone;
  AWinControl.Color := lColor;
  AWinControl.Brush.Color := lResolved;
end;

procedure CDMarkControlTreeInvalid(ACDWinControl: TCDWinControl);
var
  i: Integer;
  lInjected: TCDWinControl;
  lWinControl: TWinControl;
begin
  if ACDWinControl = nil then Exit;
  if ACDWinControl.InvalidateCount < 1 then ACDWinControl.InvalidateCount := 1;
  lWinControl := ACDWinControl.WinControl;
  CDRefreshControlEraseBrush(lWinControl);
  { Standard LCL controls are painted through their injected CD counterpart,
    which owns its own cached image; InvalidateRect marks both for the same
    reason. }
  if ACDWinControl.CDControlInjected and (ACDWinControl.CDControl <> nil) and
     (ACDWinControl.CDControl.Handle <> 0) then
  begin
    lInjected := TCDWinControl(ACDWinControl.CDControl.Handle);
    if (lInjected <> nil) and (lInjected <> ACDWinControl) then
    begin
      if lInjected.InvalidateCount < 1 then lInjected.InvalidateCount := 1;
      CDRefreshControlEraseBrush(lInjected.WinControl);
    end;
  end;
  if ACDWinControl.Children <> nil then
    for i := 0 to ACDWinControl.Children.Count - 1 do
      CDMarkControlTreeInvalid(TCDWinControl(ACDWinControl.Children.Items[i]));
end;

procedure CDMarkFormTreeInvalid(AForm: TCustomForm);
var
  lList: TFPList;
  lNode: TCDWinControl;
  i: Integer;
begin
  if (AForm = nil) or (not AForm.HandleAllocated) then Exit;
  lList := GetCDWinControlList(AForm);
  if lList = nil then Exit;
  for i := 0 to lList.Count - 1 do
  begin
    lNode := TCDWinControl(lList.Items[i]);
    if lNode = nil then Continue;
    CDMarkControlTreeInvalid(lNode);
  end;
end;

// Render a WinControl and all it's children
procedure RenderWinControlAndChildren(var AImage: TLazIntfImage;
  var ACanvas: TLazCanvas; ACDWinControl: TCDWinControl; ACDForm: TCDForm;
  const AParentClip: TRect);
var
  ChildClip: TRect;
begin
  if not RenderWinControl(AImage, ACanvas, ACDWinControl, ACDForm, AParentClip) then Exit;

  { RenderWinControl installed the child's (already intersected) clip on the
    canvas. Pass its rectangle down by VALUE: TFPCustomCanvas.SetClipRegion
    frees the region object it holds on every new assignment, so region
    OBJECTS must never travel through the render tree -- only rectangles.
    (OHOS learned this the hard way too; see its RenderWinControl comment.) }
  ChildClip := TLazRegion(ACanvas.ClipRegion).Rect;
  // Now Draw all sub-controls
  if ACDWinControl.Children <> nil then
    RenderChildWinControls(AImage, ACanvas, ACDWinControl.Children,
      ACDForm, ChildClip);
end;

// Draws a form and all of its child controls
procedure RenderForm(var AImage: TLazIntfImage; var ACanvas: TLazCanvas;
  AForm: TCustomForm);
var
  struct : TPaintStruct;
  lWindowHandle: TCDForm;
  lFormCanvas: TLazCanvas;
  lDrawControl: Boolean;
begin
  lWindowHandle := TCDForm(AForm.Handle);

  { Drop any clipping region left behind by the previous frame's last child.
    TLazCanvas.SaveState/RestoreState copy the Clipping *flag* but not the
    region itself, so the region assigned by the last rendered TCDWinControl
    survives into the next frame. With it in force, DrawFormBackground's fill
    is confined to that stale rectangle: everything outside it -- the labels,
    typically -- is not erased, so their glyphs get composited on top of the
    previous frame's glyphs and come out roughly twice as dark. Because the
    leak only takes effect on the frame after a control repaints, the text
    alternates between normal and bold: exactly the "TLabel flickers while
    typing in the edit" symptom. The form-level paint is by definition a
    whole-surface operation, so clipping must be off here. }
  ACanvas.Clipping := False;

  { Same class of leak for the origin: while painting a graphic control the
    LCL moves the canvas origin to that control's position, and
    TLazCanvas.ResetCanvasState only resets pen and brush. DrawFormBackground
    would then paint its (0,0,W,H) rectangle displaced by whatever offset the
    previous frame ended on, so the real background was never erased. What is
    left behind is the previous frame's glyphs, and the new text is composited
    on top of them: one frame of visibly bolder labels per caption change.
    Clear the origin before the erase. }
  ACanvas.BaseWindowOrg := Point(0, 0);
  ACanvas.WindowOrg := Point(0, 0);

  // Disable the drawing itself, but keep the window org and region operations
  // or else clicking and other things are broken, specially in Android
  //
  // If the form is smaller then the buffer (this might happen in Android)
  // then we need to force drawing the background to erase old contents of the buffer
  //
  // Consider also if the user wants to manually disable the background drawing
  lDrawControl := lWindowHandle.IsControlBackgroundVisible() or
                  (AForm.Height < AImage.Height) or
                  CDForceDrawAllControlBackgrounds;
  if Assigned(CDWidgetset.DisableFormBackgroundDrawingProc) then
  begin
    if not CDWidgetset.DisableFormBackgroundDrawingProc(AForm) then
      if lDrawControl then
        DrawFormBackground(AImage, ACanvas, AForm);
  end
  else if lDrawControl then
    DrawFormBackground(AImage, ACanvas, AForm);

  // Consider the form scrolling
  // ToDo: Figure out why this "div 2" factor is necessary for drawing non-windows controls and remove this factor
  // If you remove this factor then the wincontrols are fine,
  // but graphiccontrols scroll with a different speed which is a huge problem
  ACanvas.BaseWindowOrg := Point(0, - lWindowHandle.ScrollY div 2);
  ACanvas.WindowOrg := Point(0, 0);

  lFormCanvas := ACanvas;

  if lDrawControl then
  begin
    // Send the paint message to the LCL
    {$IFDEF VerboseCDForms}
      DebugLn(Format('[RenderForm] OnPaint event started context: %x', [struct.hdc]));
    {$ENDIF}
    FillChar(struct, SizeOf(TPaintStruct), 0);
    struct.hdc := HDC(lFormCanvas);
    Inc(CDFormPaintCount);
    LCLSendPaintMsg(AForm, struct.hdc, @struct);
    {$IFDEF VerboseCDForms}
      DebugLn('[RenderForm] OnPaint event ended');
    {$ENDIF}
  end;

  // Now paint all child win controls
  RenderChildWinControls(AImage, ACanvas, GetCDWinControlList(AForm), lWindowHandle,
    Rect(0, 0, AImage.Width, AImage.Height));
end;

{ Repaint only the rectangles whose controls were invalidated.  RenderForm
  blits every control's cached image on every pass, which costs ~150-330 ms
  per frame for a 40-control form on ARM even when a single label changed.
  Here each dirty rect is erased with the form background and the child
  control walk is clipped to it, so controls outside the dirty rects are
  never blitted (RenderWinControl intersects its blit with the clip).
  Used only for forms without their own OnPaint handler. }
procedure RenderFormDirty(var AImage: TLazIntfImage; var ACanvas: TLazCanvas;
  AForm: TCustomForm; const ADirtyRects: array of TRect);
var
  lWindowHandle: TCDForm;
  lColor: TColor;
  R: TRect;
  I: Integer;
begin
  lWindowHandle := TCDForm(AForm.Handle);
  ACanvas.Clipping := False;
  ACanvas.BaseWindowOrg := Point(0, 0);
  ACanvas.WindowOrg := Point(0, 0);
  lColor := AForm.Color;
  if (lColor <> clForm) and (lColor <> clDefault) then
    lColor := ColorToRGB(lColor)
  else
    lColor := ColorToRGB(clForm);
  { Erase every dirty rect first, then repaint controls.  Interleaving erase
    and paint would let a later large rect (e.g. a tab sheet) wipe controls
    already painted for an earlier small rect. }
  for I := 0 to High(ADirtyRects) do
  begin
    R := ADirtyRects[I];
    if IsRectEmpty(R) then Continue;
    ACanvas.SaveState;
    ACanvas.ResetCanvasState;
    ACanvas.Brush.FPColor := TColorToFPColor(lColor);
    ACanvas.Pen.FPColor := TColorToFPColor(lColor);
    ACanvas.Rectangle(R.Left, R.Top, R.Right, R.Bottom);
    ACanvas.RestoreState(-1);
  end;
  SetLength(CDRenderDirtyRects, Length(ADirtyRects));
  for I := 0 to High(ADirtyRects) do
    CDRenderDirtyRects[I] := ADirtyRects[I];
  try
    ACanvas.BaseWindowOrg := Point(0, - lWindowHandle.ScrollY div 2);
    ACanvas.WindowOrg := Point(0, 0);
    RenderChildWinControls(AImage, ACanvas, GetCDWinControlList(AForm),
      lWindowHandle, Rect(0, 0, AImage.Width, AImage.Height));
  finally
    SetLength(CDRenderDirtyRects, 0);
  end;
  ACanvas.Clipping := False;
  ACanvas.BaseWindowOrg := Point(0, 0);
  ACanvas.WindowOrg := Point(0, 0);
end;

function FindControlWhichReceivedEvent(AForm: TCustomForm;
  AControlsList: TFPList; AX, AY: Integer): TWinControl;
var
  i: Integer;
  lRegionOfEvent: TLazRegionWithChilds;
  lCurCDControl: TCDWinControl;
  lEventPos: TPoint; // local, already adjusted for the scrolling
begin
  Result := AForm;
  lEventPos := Point(AX, AY); // Don't adjust for the scrolling because the regions are scrolled too

  // The order of this loop is important to respect the Z-order of controls
  for i := AControlsList.Count-1 downto 0 do
  begin
    lCurCDControl := TCDWinControl(AControlsList.Items[i]);
    if lCurCDControl.Region = nil then Continue;
    if not lCurCDControl.WinControl.HandleObjectShouldBeVisible then Continue;
    lRegionOfEvent := lCurCDControl.Region.IsPointInRegion(lEventPos.X, lEventPos.Y);
    if lRegionOfEvent <> nil then
    begin
      if lRegionOfEvent.UserData = nil then
        raise Exception.Create('[FindControlWhichReceivedEvent] Malformed tree of regions');
      Result := TWinControl(lRegionOfEvent.UserData);

      { Redirect to the injected CDControl only when the hit was on the
        outer control itself (not on one of its child sub-regions). For a
        click that landed on a real LCL child (e.g. a TUpDown nested
        inside an injected TCDIntfSpinEdit), the inner region's
        UserData IS the actual target -- redirecting to the parent's
        CDControl would swallow the click and lose the inner control.
        (Region-tree consistency for invisible controls is maintained
        in TCDWSWinControl.ShowHide; if a control is hidden its region
        is taken out of the parent's region tree, so IsPointInRegion
        never descends through it.) }
      if (lCurCDControl.CDControl <> nil)
        and (lRegionOfEvent = lCurCDControl.Region) then
        Result := lCurCDControl.CDControl;

      { 禁用控件（含其注入子控件）不接收鼠标：命中无效时继续查 Z 序
        更低的兄弟，最终落到父容器或窗体，与原生窗口系统的行为一致。 }
      if not Result.IsEnabled then Continue;

      Exit;
    end;
  end;
end;

function IsHostScrollBarOf(AControl, AParent: TWinControl): Boolean;
{ True when AControl is one of the scrollbars TCDScrollBars hosts inside
  AParent's client area. Those bars are pinned to the client edges: they
  neither move with AParent's scroll offset nor count as content. }
var
  Bars: TCDScrollBars;
begin
  Result := False;
  if (AControl = nil) or (AParent = nil) then Exit;
  if not AParent.HandleAllocated then Exit;
  Bars := FindScrollBars(AParent.Handle);
  if Bars = nil then Exit;
  Result := (AControl = Bars.GetBar(SB_HORZ)) or (AControl = Bars.GetBar(SB_VERT));
end;

function FindControlPositionRelativeToTheForm(ALCLControl: TWinControl; AConsiderScrolling: Boolean = False): TPoint;
var
  lParentControl: TWinControl;
  lParentHandle: TCDBaseControl;
  lScroll, lParentPos: TPoint;
begin
  lParentControl := ALCLControl.Parent;
  if lParentControl = nil then Exit(Point(0, 0));
  // Iterate to find the appropriate BaseWindowOrg relative to the parent control
  Result := Point(ALCLControl.Left, ALCLControl.Top);
  repeat
    if AConsiderScrolling and lParentControl.HandleAllocated then
    begin
      lParentHandle := TCDBaseControl(lParentControl.Handle);
      lScroll := Point(lParentHandle.ScrollX, lParentHandle.ScrollY);
    end
    else lScroll := Point(0, 0);

    if (lParentControl is TCustomForm) then lParentPos := Point(0, 0)
    else lParentPos := Point(lParentControl.Left, lParentControl.Top);

    Result.X := Result.X + lParentPos.X - lScroll.X;
    Result.Y := Result.Y + lParentPos.Y - lScroll.Y;
    lParentControl := lParentControl.Parent;
  until lParentControl = nil;
end;

function FormPosToControlPos(ALCLControl: TWinControl; AX, AY: Integer): TPoint;
var
  lControlPos: TPoint;
begin
  lControlPos := FindControlPositionRelativeToTheForm(ALCLControl, True);
  Result.X := AX - lControlPos.X;
  Result.Y := AY - lControlPos.Y;
end;

function DateTimeToMilliseconds(aDateTime: TDateTime): Int64;
var
  TimeStamp: TTimeStamp;
begin
  {Call DateTimeToTimeStamp to convert DateTime to TimeStamp:}
  TimeStamp:= DateTimeToTimeStamp (aDateTime);
  {Multiply and add to complete the conversion:}
  Result:= TimeStamp.Time;
end;

function IsValidDC(ADC: HDC): Boolean;
begin
  Result := ADC <> 0;
end;

function IsValidGDIObject(AGDIObj: HGDIOBJ): Boolean;
begin
  Result := AGDIObj <> 0;
end;

function IsValidBitmap(ABitmap: HBITMAP): Boolean;
begin
  Result := ABitmap <> 0;
end;

function RemoveAccelChars(AStr: string): string;
begin
  // ToDo convert && to & and keep it
  Result := StringReplace(AStr, '&', '', [rfReplaceAll]);
end;

procedure InitTimersList;
begin
  if TimersList = nil then TimersList := TFPList.Create;
end;

procedure AddTimer(ATimer: TCDTimer);
begin
  InitTimersList();
  TimersList.Add(ATimer);
end;

function GetTimer(AIndex: Integer): TCDTimer;
begin
  InitTimersList();
  Result := TCDTimer(TimersList.Items[AIndex]);
end;

function GetTimerCount: Integer;
begin
  InitTimersList();
  Result := TimersList.Count;
end;

function GetSmallestTimerInterval: Integer;
var
  i: Integer;
  lTimer: TCDTimer;
begin
  Result := High(Integer);
  for i := 0 to GetTimerCount()-1 do
  begin
    lTimer := GetTimer(i);
    Result := Min(Result, lTimer.Interval);
  end;
  if Result = High(Integer) then Result := -1;
end;

procedure RemoveTimer(ATimer: TCDTimer);
begin
  InitTimersList();
  TimersList.Remove(ATimer);
end;

function FindTimerWithNativeHandle(ANativeHandle: PtrInt): TCDTimer;
var
  lTimer: TCDTimer;
  i: Integer;
begin
  Result := nil;
  InitTimersList();
  for i := 0 to TimersList.Count - 1 do
  begin
    lTimer := TCDTimer(TimersList.Items[i]);
    if lTimer.NativeHandle = ANativeHandle then
      Exit(lTimer);
  end;
end;

{$ifndef CD_UseNativeText}
procedure VerifyAndCleanUpFontDirectories(AFontDirectories: TStringList);
var
  i, j: Integer;
begin
  // Add path delimitiers to the end of all paths
  for i := 0 to AFontDirectories.Count -1 do
  begin
    AFontDirectories.Strings[i] := IncludeTrailingPathDelimiter(AFontDirectories.Strings[i]);
  end;

  // remove all duplicates
  i := 0;
  while i < AFontDirectories.Count do
  begin
    j := i+1;
    while j < AFontDirectories.Count do
    begin
      if AFontDirectories.Strings[i] = AFontDirectories.Strings[j] then
        AFontDirectories.Delete(j)
      else
        Inc(j);
    end;
    Inc(i);
  end;

  // Now remove all directories which don't exist
  i := 0;
  while i < AFontDirectories.Count do
  begin
    if not DirectoryExistsUTF8(AFontDirectories.Strings[i]) then
      AFontDirectories.Delete(i)
    else
      Inc(i);
  end;

  // Raise an exception if there are no font directories
  if AFontDirectories.Count = 0 then
    raise Exception.Create('[VerifyAndCleanUpFontDirectories] After cleaning up no font directories were found.');
end;

{------------------------------------------------------------------------------
 Procedure: BackendScanForTTF - Scope=local
 Params: APath - path for a font directory
         AFontTable - Font name to Font path Hashed List

 Scan a directory for ttf fonts and updates the FontTable
------------------------------------------------------------------------------}
procedure FontsScanForTTF(APath: string; var AFontTable: THashedStringList);
var
  Rslt: TSearchRec;
  AFace: TT_Face;
  ErrNum: TT_Error;
  SearchResult, J: Integer;
  FontPath: String;
  NameCount: Integer;
  NameString: Pchar;
  NameLen: Integer;
  Platform,Encoding,Language: Integer;
  NameID: Integer;
  AName: String;
{$ifdef CD_Debug_TTF}
  DebugList: TstringList;
{$endif}
begin
  SearchResult := FindFirstUTF8(APath+'*.ttf', faAnyFile, Rslt);
{$ifdef CD_Debug_TTF}
  DebugList:= TStringList.Create;
{$endif}
  while SearchResult = 0 do
  begin
    FontPath:= APath+Rslt.Name;

    {$ifdef CD_Debug_TTF}
      DebugLn(Format('[FontsScanForTTF] font=%s', [FontPath]));
    {$endif}

    // Work around for fonts which cause errors. See bug 21456
    if Rslt.Name = 'tunga.ttf' then
    begin
      SearchResult := FindNextUTF8(Rslt);
      Continue;
    end;

    ErrNum:= TT_Open_Face(FontPath, AFace);
    if ErrNum = TT_Err_Ok then
    begin
      NameCount:= TT_Get_Name_Count(AFace);
      for J:= 0 to NameCount-1 do
      begin
        ErrNum:= TT_Get_Name_ID(AFace, J, Platform, Encoding, Language, NameID);
        { -------------------------------------------------------------------
            NameID: 0= Copyright
                    1= Font Family (e.g. Arial, Times, Liberation )
                    2= Font Subfamily (e.g. Bold, Italic, Condensed)
                    3= Unique Font Identifier
                    4= Full Name - Human readable - the one used by the IDE
        -----------------------------------------------------------------------}
        {$ifdef CD_Debug_TTF}
        if ErrNum = TT_Err_Ok then
        begin
          ErrNum:= TT_Get_Name_String(AFace,J,NameString,NameLen);
          AName:= NameString;
          if NameString <> '' then //DBG
          begin
            SetLength(AName,NameLen);
            DebugList.Add('ID='+IntToStr(NameID)+' Path='+FontPath+' Name='+AName);
          end
          else DebugList.Add('ID='+IntToStr(NameID)+' Path='+FontPath+' Name=<Empty String>');
        end;
        {$endif}
        if (ErrNum = TT_Err_Ok) and (NameID = 4) then begin
          ErrNum:= TT_Get_Name_String(AFace,J,NameString,NameLen);
          AName:= NameString;
          // Skip empty entries
          if NameString <> '' then begin
            SetLength(AName,NameLen);
            AFontTable.Add(AName+'='+FontPath);
          end;
        end;
      end;
    end;
    {$ifdef CD_Debug_TTF}
    DebugList.Add('------');
    {$endif}
    ErrNum:= TT_Close_Face(AFace);
    SearchResult := FindNextUTF8(Rslt);
  end;
  FindCloseUTF8(Rslt);
{$ifdef CD_Debug_TTF}
  AName:= ExtractFileDir(Apath);
  AName:= ExtractFileName(AName) + '.txt';
  DebugList.SaveToFile({$ifdef UNIX}'/tmp/'+{$endif}{$ifdef Windows}'C:\'+{$endif}AName);
  DebugList.Free;
{$endif}
end;

{------------------------------------------------------------------------------
 Procedure: BackendScanDir - Scope=Local
 Params: APath - path for a font directory
         AFontPaths - Font path List

 Recursively scans font directories to find the ones populated only
by fonts
------------------------------------------------------------------------------}
procedure FontsScanDir(APath: string; var AFontPaths: TStringList; var AFontList: THashedStringList);
var
  NextPath: string;
  Rslt: TSearchRec;
  I: Integer;
  DirFound,DirEmpty: Boolean;
  TmpList: THashedStringList;
begin
  DirFound:= False;
  DirEmpty:= True;
  I:= FindFirstUTF8(APath+'*',faAnyFile,Rslt);
  while I >= 0 do begin
    if (Rslt.Name <> '.') and (Rslt.Name <> '..') then
    begin
      DirEmpty:= False;
      if (Rslt.Attr and faDirectory) <> 0 then
      begin
        NextPath:= APath + Rslt.Name + PathDelim;
        DirFound:= true;
        FontsScanDir(NextPath,AFontPaths,AFontList);
      end;
    end;
    I:= FindNextUTF8(Rslt);
  end;
  FindCloseUTF8(Rslt);
  if (not DirFound) and (not DirEmpty) then
    AFontPaths.Add(APath);
end;

{$endif}

{ TCDWinControl }

procedure TCDWinControl.UpdateImageAndCanvas;
begin
  UpdateControlLazImageAndCanvas(ControlImage, ControlCanvas,
    WinControl.Width, WinControl.Height, {$ifdef CD_Support_Alpha_Controls}clfARGB32{$else}CDWidgetset.ScreenFormat{$endif});
end;

function TCDWinControl.IsControlBackgroundVisible: Boolean;
begin
  FWinControl := WinControl;
  Result:=inherited IsControlBackgroundVisible;
end;

function TCDWinControl.GetWinControl: TWinControl;
begin
  Result := WinControl;
end;

{ TCDBitmap }

destructor TCDBitmap.Destroy;
begin
  if Image <> nil then Image.Free;
  inherited Destroy;
end;

{ TCDBaseControl }

function TCDBaseControl.GetProps(AnIndex: String): pointer;
var
  i: Integer;
begin
  i:=Fprops.IndexOf(AnIndex);
  if i>=0 then
  begin
    result:=Fprops.Objects[i];
    exit;
  end;
  result := nil;
end;

function TCDBaseControl.GetWinControl: TWinControl;
begin
  Result := FWinControl;
end;

procedure TCDBaseControl.SetProps(AnIndex: String; AValue: pointer);
var
  i: Integer;
begin
  i := Fprops.IndexOf(AnIndex);
  if i < 0 then
    i := FProps.Add(AnIndex);
  Fprops.Objects[i] := TObject(AValue);
end;

constructor TCDBaseControl.Create;
begin
  inherited Create;
  FProps := TStringList.Create;
  //FProps.CaseSensitive:=false; commented as in the qt widgetset
  FProps.Sorted:=true;
  IncInvalidateCount(); // Always starts needing an invalidate

  Children := TFPList.Create;
end;

{ TCDScrollBars }

constructor TCDScrollBars.Create(AOwner: TWinControl);
begin
  inherited Create;
  FOwner := AOwner;
  FHParams.cbSize := SizeOf(FHParams);
  FVParams.cbSize := SizeOf(FVParams);
  FHParams.fMask := SIF_RANGE or SIF_PAGE or SIF_POS;
  FVParams.fMask := SIF_RANGE or SIF_PAGE or SIF_POS;
end;

destructor TCDScrollBars.Destroy;
begin
  { Bars are LCL children of FOwner; freed by the owner's
    destruction. Clear these references here. }
  FHSB := nil;
  FVSB := nil;
  inherited Destroy;
end;

function TCDScrollBars.CreateBar(Kind: TScrollBarKind): TScrollBar;
var
  Bar: TScrollBar;
begin
  Bar := TScrollBar.Create(FOwner);
  Bar.Visible := False;        { keep hidden until caller enables -- avoids
                                 a zero-sized control entering the form's
                                 paint pipeline before AlignControls runs }
  Bar.Kind := Kind;
  { Do NOT use Align=alRight/alBottom here. TScrollingWinControl aligns
    children against GetLogicalClientRect, whose bottom/right is the scroll
    *range* (content height), not the visible client height. A scrollbar
    aligned that way grows to the content height: on a 460-high TScrollBox
    with 702 pixels of buttons the bar became 702 high, pushing its down
    arrow below the form where it could neither be seen nor clicked. Native
    backends keep the bar in the non-client area sized to the physical
    client rect; here we place it explicitly instead. }
  Bar.Align := alNone;
  if Kind = sbHorizontal then
    Bar.OnScroll := @HSBScroll
  else
    Bar.OnScroll := @VSBScroll;
  Bar.Parent := FOwner;          { handle is allocated here; ApplyParams
                                   then has the inner TCDIntfScrollBar to
                                   push SmallChange/LargeChange into. }
  if Kind = sbHorizontal then ApplyParams(Bar, FHParams)
                         else ApplyParams(Bar, FVParams);
  Result := Bar;
end;

function TCDScrollBars.BarThickness(ABar: TScrollBar;
  AHorizontal: Boolean): Integer;
begin
  { Width/Height of a TScrollBar defaults to 17 once it has bounds; before
    that the value is still valid because TScrollBar's constructor sets it.
    Never report 0: a zero inset would silently disable the reservation. }
  Result := 0;
  if ABar = nil then Exit;
  if AHorizontal then Result := ABar.Height else Result := ABar.Width;
  if Result <= 0 then Result := 17;
end;

function TCDScrollBars.ClientInset: TPoint;
var
  VBar, HBar: TScrollBar;
begin
  Result := Point(0, 0);
  VBar := GetBar(SB_VERT);
  if (VBar <> nil) and VBar.Visible then
    Result.X := BarThickness(VBar, False);
  HBar := GetBar(SB_HORZ);
  if (HBar <> nil) and HBar.Visible then
    Result.Y := BarThickness(HBar, True);
end;

{ The client-area band the bars occupy is not part of the owner's client
  rect. Tell the LCL, so TCustomGrid/TMemo/TScrollBox lay their content out
  in the remaining space and compute their scroll ranges against it.

  Without this the grid keeps using the full control size: the last visible
  column/row is painted underneath the bars and the scroll range tops out
  one bar thickness short, so it can never be scrolled into view. }
procedure TCDScrollBars.UpdateClientInset;
var
  lNew: TPoint;
begin
  if (FOwner = nil) or FUpdatingInset then Exit;
  lNew := ClientInset;
  if (lNew.X = FInset.X) and (lNew.Y = FInset.Y) then Exit;
  FInset := lNew;
  { Re-entrancy: invalidating the client rect cache makes the LCL ask the
    widgetset for the client rect, which calls ClientInset again, and can end
    in a layout pass that shows/hides bars once more. }
  FUpdatingInset := True;
  try
    FOwner.InvalidateClientRectCache(False);
    FOwner.Invalidate;
  finally
    FUpdatingInset := False;
  end;
end;

procedure TCDScrollBars.UpdateBarBounds;
var
  VBar, HBar: TScrollBar;
  CW, CH, InsW, InsH: Integer;
begin
  if FOwner = nil then Exit;
  VBar := GetBar(SB_VERT);
  HBar := GetBar(SB_HORZ);
  { The bars sit in the physical box of the owner, but the client rect the
    owner sees is reduced by ClientInset -- so add the reserved band back
    here, or the bar would be placed one thickness inside its own slot.
    FInset is the inset currently reflected in FOwner.ClientWidth/Height
    (SetVisibility updates it first), so this is the exact physical size. }
  InsW := FInset.X;
  InsH := FInset.Y;
  CW := FOwner.ClientWidth + InsW;
  CH := FOwner.ClientHeight + InsH;
  if (VBar <> nil) and VBar.Visible then
  begin
    if VBar.Width <= 0 then VBar.Width := 17;
    if (HBar <> nil) and HBar.Visible then
      VBar.SetBounds(CW - VBar.Width, 0, VBar.Width, Max(1, CH - HBar.Height))
    else
      VBar.SetBounds(CW - VBar.Width, 0, VBar.Width, Max(1, CH));
  end;
  if (HBar <> nil) and HBar.Visible then
  begin
    if HBar.Height <= 0 then HBar.Height := 17;
    { Full width on purpose: the client rect no longer includes the vertical
      bar, so stopping the horizontal bar at CW - VBar.Width would leave an
      unpainted square in the bottom-right corner. }
    HBar.SetBounds(0, CH - HBar.Height, Max(1, CW), HBar.Height);
  end;
end;

procedure TCDScrollBars.ApplyParams(Bar: TScrollBar; const Info: TScrollInfo);
var
  PageSz, SmallC, LargeC: Integer;
  Inner: TCDScrollBar;
begin
  if Bar = nil then Exit;
  if (Info.fMask and SIF_RANGE) <> 0 then
  begin
    Bar.Min := Info.nMin;
    Bar.Max := Info.nMax;
  end;
  if (Info.fMask and SIF_PAGE) <> 0 then
  begin
    PageSz := Integer(Info.nPage);
    if PageSz < 1 then PageSz := 1;
    Bar.PageSize := PageSz;
    { TCustomGrid (and other clients that don't manage SmallChange /
      LargeChange explicitly) need a useful trough-click step. Native
      backends get this from the OS scrollbar; here we derive
      sensible values from the page size. The actual scroll amounts
      are determined by the host's WMVScroll handler from the SB_*
      code (TCDIntfScrollBar.HandleChangeByUser dispatches LINEUP /
      PAGEUP / etc); FLargeChange has to be distinct from the
      thumb-drag deltas so detection works. }
    LargeC := PageSz;
    SmallC := PageSz div 10;
    if SmallC < 1 then SmallC := 1;
    Bar.LargeChange := LargeC;
    Bar.SmallChange := SmallC;
  end;
  if (Info.fMask and SIF_POS) <> 0 then
    Bar.Position := Info.nPos;
  { Mirror to the inner customdrawn drawer. TCDWSScrollBar.SetParams is
    a no-op stub, so the LCL setters above don't reach the drawer; we
    have to walk to it ourselves. Without this the thumb visualisation
    and the trough hit-test ignore the host's range. }
  if Bar.HandleAllocated then
  begin
    Inner := TCDScrollBar(TCDWinControl(Bar.Handle).CDControl);
    if Inner <> nil then
    begin
      if (Info.fMask and SIF_RANGE) <> 0 then
      begin
        Inner.Min := Bar.Min;
        Inner.Max := Bar.Max;
      end;
      if (Info.fMask and SIF_PAGE) <> 0 then
      begin
        Inner.PageSize := Bar.PageSize;
        Inner.SetIncrements(Bar.SmallChange, Bar.LargeChange);
      end;
      if (Info.fMask and SIF_POS) <> 0 then
        Inner.Position := Bar.Position;
    end;
  end;
end;

function TCDScrollBars.GetBar(SBStyle: Integer): TScrollBar;
begin
  case SBStyle of
    SB_HORZ: Result := FHSB;
    SB_VERT: Result := FVSB;
  else
    Result := nil;
  end;
end;

procedure TCDScrollBars.StoreParams(SBStyle: Integer; const Info: TScrollInfo);
  procedure MergeInto(var Dst: TScrollInfo; const Src: TScrollInfo);
  begin
    if (Src.fMask and SIF_RANGE) <> 0 then
    begin
      Dst.nMin := Src.nMin;
      Dst.nMax := Src.nMax;
      Dst.fMask := Dst.fMask or SIF_RANGE;
    end;
    if (Src.fMask and SIF_PAGE) <> 0 then
    begin
      Dst.nPage := Src.nPage;
      Dst.fMask := Dst.fMask or SIF_PAGE;
    end;
    if (Src.fMask and SIF_POS) <> 0 then
    begin
      Dst.nPos := Src.nPos;
      Dst.fMask := Dst.fMask or SIF_POS;
    end;
  end;
begin
  case SBStyle of
    SB_HORZ:
    begin
      MergeInto(FHParams, Info);
      if FHSB <> nil then ApplyParams(FHSB, Info);
    end;
    SB_VERT:
    begin
      MergeInto(FVParams, Info);
      if FVSB <> nil then ApplyParams(FVSB, Info);
    end;
  end;
end;

procedure TCDScrollBars.ReadParams(SBStyle: Integer; var Info: TScrollInfo);
var
  Bar: TScrollBar;
  Src: TScrollInfo;
begin
  Bar := GetBar(SBStyle);
  if Bar <> nil then
  begin
    if (Info.fMask and SIF_RANGE) <> 0 then
    begin
      Info.nMin := Bar.Min;
      Info.nMax := Bar.Max;
    end;
    if (Info.fMask and SIF_PAGE) <> 0 then
      Info.nPage := Bar.PageSize;
    if (Info.fMask and SIF_POS) <> 0 then
      Info.nPos := Bar.Position;
    if (Info.fMask and SIF_TRACKPOS) <> 0 then
      Info.nTrackPos := Bar.Position;
    Exit;
  end;
  case SBStyle of
    SB_HORZ: Src := FHParams;
    SB_VERT: Src := FVParams;
  else
    Exit;
  end;
  if (Info.fMask and SIF_RANGE) <> 0 then
  begin
    Info.nMin := Src.nMin;
    Info.nMax := Src.nMax;
  end;
  if (Info.fMask and SIF_PAGE) <> 0 then
    Info.nPage := Src.nPage;
  if (Info.fMask and SIF_POS) <> 0 then
    Info.nPos := Src.nPos;
end;

procedure TCDScrollBars.SetVisibility(SBStyle: Integer; bShow: Boolean);
  procedure ApplyOne(Style: Integer);
  var
    Existing: TScrollBar;
  begin
    Existing := GetBar(Style);
    if Existing = nil then
    begin
      if not bShow then Exit;  // hide-without-bar is a no-op
      if Style = SB_HORZ then FHSB := CreateBar(sbHorizontal)
      else FVSB := CreateBar(sbVertical);
      Existing := GetBar(Style);
    end;
    if Existing <> nil then Existing.Visible := bShow;
  end;
begin
  if SBStyle in [SB_HORZ, SB_BOTH] then ApplyOne(SB_HORZ);
  if SBStyle in [SB_VERT, SB_BOTH] then ApplyOne(SB_VERT);
  { Recompute the client inset BEFORE positioning the bars. UpdateClientInset
    invalidates the owner's cached client rect, so the ClientWidth/Height read
    by UpdateBarBounds already exclude the bar band and adding FInset back
    yields the physical box. The old order (bounds first, inset second) used
    the pre-inset client width and added the bar thickness on top: the
    vertical bar landed one thickness past the control's right edge (clipped
    away entirely) and the horizontal bar became one thickness too wide (its
    right arrow clipped off) on the one ShowScrollBar call that made the bar
    visible, unless a later call happened to correct it. }
  UpdateClientInset;
  UpdateBarBounds;
end;

procedure TCDScrollBars.DispatchScroll(LMMsg: Cardinal; ABar: TScrollBar;
  ScrollCode: TScrollCode; ScrollPos: Integer);
var
  Msg: TLMScroll;
begin
  if FOwner = nil then Exit;
  FillChar(Msg, SizeOf(Msg), 0);
  Msg.Msg := LMMsg;
  Msg.ScrollCode := SmallInt(Ord(ScrollCode));
  Msg.SmallPos := SmallInt(ScrollPos);
  Msg.Pos := ScrollPos;
  if (ABar <> nil) and ABar.HandleAllocated then
    Msg.ScrollBar := ABar.Handle;
  FOwner.Dispatch(Msg);
end;

procedure TCDScrollBars.HSBScroll(Sender: TObject; ScrollCode: TScrollCode;
  var ScrollPos: Integer);
begin
  DispatchScroll(LM_HSCROLL, TScrollBar(Sender), ScrollCode, ScrollPos);
end;

procedure TCDScrollBars.VSBScroll(Sender: TObject; ScrollCode: TScrollCode;
  var ScrollPos: Integer);
begin
  DispatchScroll(LM_VSCROLL, TScrollBar(Sender), ScrollCode, ScrollPos);
end;

const
  CDScrollBarsKey = 'cdScrollBars';

function FindScrollBars(AHandle: HWND): TCDScrollBars;
var
  Base: TCDBaseControl;
begin
  Result := nil;
  if AHandle = 0 then Exit;
  Base := TCDBaseControl(AHandle);
  Result := TCDScrollBars(Base.Props[CDScrollBarsKey]);
end;

function GetOrCreateScrollBars(AHandle: HWND): TCDScrollBars;
var
  Base: TCDBaseControl;
  WC: TWinControl;
begin
  Result := nil;
  if AHandle = 0 then Exit;
  Base := TCDBaseControl(AHandle);
  Result := TCDScrollBars(Base.Props[CDScrollBarsKey]);
  if Result <> nil then Exit;

  WC := Base.GetWinControl;
  if WC = nil then Exit;

  Result := TCDScrollBars.Create(WC);
  Base.Props[CDScrollBarsKey] := Result;
end;

destructor TCDBaseControl.Destroy;
begin
  FProps.Free;
  Children.Free;

  // Free the Canvas and Image if required
  // Dont free for the Form because elsewhere this is taken care of
  if ControlCanvas <> nil then ControlCanvas.Free;
  if ControlImage <> nil then ControlImage.Free;

  inherited Destroy;
end;

procedure TCDBaseControl.IncInvalidateCount;
begin
  Inc(InvalidateCount);
end;

function TCDBaseControl.AdjustCoordinatesForScrolling(AX, AY: Integer): TPoint;
begin
  DebugLn(Format('AX=%d AY=%d ScrollX=%d ScrollY=%d', [AX, AY, ScrollX, ScrollY]));
  Result := Point(AX + ScrollX, AY + ScrollY);
end;

procedure TCDBaseControl.UpdateImageAndCanvas;
begin

end;

// This is utilized for optimizing the painting. If we figure out that there is
// nothing visible from a control, just give up drawing it completely
//
// What usually happens is that child controls might completely cover their
// parent controls
//
// We should watch out for alpha-blending, however
function TCDBaseControl.IsControlBackgroundVisible: Boolean;
var
  i: Integer;
  lChild: TControl;
  lWinChild: TWinControl;
begin
  Result := True;
  if FWinControl = nil then Exit;
  for i := 0 to FWinControl.ControlCount-1 do
  begin
    lChild := FWinControl.Controls[i];
    if not (lChild is TWinControl) then Continue;
    lWinChild := TWinControl(lChild);

    // Ignore invisible controls
    if not lWinChild.Visible then Continue;

    // ToDo: Ignore alpha blended controls

    // Basic case: alClient, but watch out for borders!!!
    // An alClient child does not necessarily fill the whole parent: containers
    // like TToolBar (WrapButtons) or controls with aligned siblings only give
    // it the remaining area. Skipping the parent then loses every graphic
    // child painted by the parent (e.g. TToolButton icons). Only skip when the
    // child really covers the complete client area.
    if (lWinChild.Align = alClient) and
      (lWinChild.BorderSpacing.Around = 0) and
      (lWinChild.BorderSpacing.Bottom = 0) and
      (lWinChild.BorderSpacing.Left = 0) and
      (lWinChild.BorderSpacing.Right = 0) and
      (lWinChild.BorderSpacing.Top = 0) and
      (lWinChild.Left <= 0) and (lWinChild.Top <= 0) and
      (lWinChild.Left + lWinChild.Width >= FWinControl.ClientWidth) and
      (lWinChild.Top + lWinChild.Height >= FWinControl.ClientHeight) then
      Exit(False);

    // Another case: coordinates match
    if (lWinChild.Left = 0) and (lWinChild.Top = 0) and
       (lWinChild.Width = FWinControl.Width) and (lWinChild.Height = FWinControl.Height) then
       Exit(False);
  end;
end;

{ TCDForm }

constructor TCDForm.Create;
begin
  inherited Create;
  InvalidateCount := 1;
end;

function TCDForm.GetFocusedControl: TWinControl;
begin
  if FocusedIntfControl <> nil then Result := FocusedIntfControl
  else if FocusedControl <> nil then Result := FocusedControl
  else Result := LCLForm;
end;

function TCDForm.GetFormVirtualHeight(AScreenHeight: Integer): Integer;
var
  i, lControlRequiredHeight: Integer;
  lControl: TControl;
begin
  Result := AScreenHeight;
  for i := 0 to LCLForm.ControlCount-1 do
  begin
    lControl := LCLForm.Controls[i];
    lControlRequiredHeight := lControl.Top + lControl.Height;
    Result := Max(lControlRequiredHeight, Result);
  end;
end;

procedure TCDForm.SanityCheckScrollPos;
begin
  ScrollY := Max(ScrollY, 0);
  ScrollY := Min(ScrollY, GetFormVirtualHeight(Image.Height) - Image.Height);
end;

procedure TCDForm.UpdateImageAndCanvas;
begin
  UpdateControlLazImageAndCanvas(ControlImage, ControlCanvas,
    LCLForm.ClientWIdth, LCLForm.ClientHeight, clfARGB32);
end;

function TCDForm.IsControlBackgroundVisible: Boolean;
begin
  FWinControl := LCLForm;
  Result:=inherited IsControlBackgroundVisible;
end;

function TCDForm.GetWinControl: TWinControl;
begin
  Result := LCLForm;
end;

end.

