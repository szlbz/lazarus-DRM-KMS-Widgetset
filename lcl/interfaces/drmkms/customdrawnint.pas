{ Local modifications by Qiufeng, DRM/KMS Widgetset Maintainer (QQ: 315795176),
  2026-12-01. Upstream original copyright stays with its respective authors.
  See docs/04-Source-Provenance-and-Acknowledgment.md. }
{
 /***************************************************************************
                CustomDrawnInt.pas -  CustomDrawn Interface Object
                             -------------------

 ***************************************************************************/

 *****************************************************************************
  This file is part of the Lazarus Component Library (LCL)

  See the file COPYING.modifiedLGPL.txt, included in this distribution,
  for details about the license.
 *****************************************************************************
}

unit CustomDrawnInt;

{$mode objfpc}{$H+}

{$I customdrawndefines.inc}

interface

uses
  // RTL
  Types, Classes, SysUtils, Math,
  fpimage, fpcanvas, fpimgcanv, ctypes, dateutils,
  // XML
  XMLRead, Dom,
  // Platform specific: the DRM/KMS backend talks to the kernel directly
  BaseUnix, Unix, Linux, Syscall, Process,
  drmkmscore, drmkmsinput, drmkmsime, customdrawn_drmkmsproc,
  // LazUtils
  LazFileUtils, lazutf8,
  // LazFreeType
  LazFreeTypeIntfDrawer, LazFreeType, EasyLazFreeType, IniFiles,
  // Widgetset
  customdrawnproc, customdrawnthemes,
  // LCL
  customdrawn_common, customdrawncontrols, customdrawndrawers,
  lazcanvas, lazregions, lazdeviceapis,
  LCLPlatformDef, InterfaceBase, Themes, Dialogs, Buttons,
  Controls, StdCtrls, ComCtrls, Forms, lclproc, IntfGraphics, GraphType,
  LCLType, LMessages, Graphics, LCLStrConsts, Menus, LazLoggerBase;

type
  // Return true to disable the form background drawing
  TDisableFormBackgroundDrawingProc = function (AForm: TCustomForm): Boolean of object;

  { TLazCDCustomFont }

  TLazCDCustomFont = class(TFPCustomFont)
  public
    {$ifndef CD_UseNativeText}
    FTFont: TFreeTypeFont;
    {$endif}
    constructor Create; override;
    destructor Destroy; override;
  end;

  { On-screen keyboard.  Soft keys are injected into the ordinary key
    dispatch path, so the IME still sees them exactly like evdev keys. }
  TDRMSoftKeyKind = (skChar, skShift, skIME, skScheme, skClose);

  TDRMSoftKey = record
    R: TRect;
    VK: Word;
    Ch: Char;
    Kind: TDRMSoftKeyKind;
    Caption: string;
  end;

  { TCDWidgetSet }

  TCDWidgetSet = class(TWidgetSet)
  private
    FTerminating: Boolean;

    // Clipboard support
    FClipBoardFormats: TStringList;

    { Posted messages and cross-thread SendMessage requests. FMsgQueue holds
      PCDWindowMessage entries: allocated by the producer thread, delivered
      and freed by CDDrainWindowMessages on the LCL thread. }
    FMsgQueue: TFPList;
    FMsgLock: TRTLCriticalSection;
    FLCLThreadID: TThreadID;
  public
    FWindowList:      TFPList;          { TDRMWindowInfo, bottom -> top }
    FTimerList:       TFPList;          { TDRMTimer }
    FPointerFocus:    TDRMWindowInfo;
    FKeyboardFocus:   TDRMWindowInfo;
    FPointerX:        LongInt;
    FPointerY:        LongInt;
    { Last caret anchor of the IME candidate strip. Clicking the strip can
      move LCL focus off the text control; without a cached anchor the strip
      falls back to the pointer and follows the mouse around the screen. }
    FLastIMEAnchor:   TPoint;
    FLastIMEAnchorValid: Boolean;
    { Screen keyboard.  FSoftKeyboardActive means the real keyboard is
      switched off (except the Ctrl+Alt+K hotkey); FSoftShift is a sticky
      shift owned by the on-screen keys. }
    FSoftKeyboardActive: Boolean;
    FSoftShift:       Boolean;
    FSoftPressed:     Integer;
    FSoftKeys:        array of TDRMSoftKey;
    FSoftToggleRect:  TRect;
    { The "键盘" toggle docks at the bottom right by default and can be
      dragged anywhere.  Pressed/Down track a click so releasing without
      movement still switches the keyboard on. }
    FSoftToggleX, FSoftToggleY: LongInt;
    FSoftToggleDownX, FSoftToggleDownY: LongInt;
    FSoftToggleMoved:  Boolean;
    FSoftTogglePressed: Boolean;
    FSoftToggleDragActive: Boolean;
    FSoftToggleDragOffsetX, FSoftToggleDragOffsetY: LongInt;
    { The panel is docked at the bottom by default; dragging its top handle
      stores a user position for this session. }
    FSoftPanelRect:   TRect;
    FSoftDragHandleRect: TRect;
    FSoftPanelX, FSoftPanelY: LongInt;
    FSoftPanelTop:    LongInt;
    FSoftPanelMoved:  Boolean;
    FSoftDragActive:  Boolean;
    FSoftDragOffsetX, FSoftDragOffsetY: LongInt;
    FShiftHeld:       Boolean;
    FCtrlHeld:        Boolean;
    FAltHeld:         Boolean;
    FCapsLocked:      Boolean;
    FNumLocked:       Boolean;
    { Active mouse grab: move or resize the window under the pointer. }
    FDragWI:          TDRMWindowInfo;
    FDragMode:        Integer;          { 0 none, 1 move, 2 resize }
    FDragOffsetX:     LongInt;
    FDragOffsetY:     LongInt;
    { Window that received the current button press. A release must go back
      to the same window; if that window closed on the press (e.g. clicking
      the title-bar X), the release must be swallowed instead of being
      re-routed by hit-testing to a control in the window now underneath --
      otherwise closing a dialog also clicks the button behind it. }
    FPressedWI:       TDRMWindowInfo;
    FNeedRepaint:     Boolean;
    { Set by structural repaint requests (window geometry or chrome,
      overlays, theme switch).  Cleared by a full composition; while set,
      DRPaintAllPending must not take the partial dirty-rect compose. }
    FNeedFullCompose: Boolean;
    { Screen rectangles queued for a clipped recompose of window chrome
      (window drag, menu-bar hover).  Consumed by the next paint pass. }
    FRegionRects:     array of TRect;
    FRegionCompose:   Boolean;
    { Clean composited frame without the software cursor and the state
      needed for the cursor-only fast path: a plain mouse move repaints
      just the old/new cursor boxes instead of composing and copying the
      whole framebuffer. }
    FCleanRawImage:    TRawImage;
    FCleanScreen:      TLazIntfImage;
    FCleanScreenValid: Boolean;
    FCursorOnlyRepaint: Boolean;
    FDrawnCursorX:     LongInt;
    FDrawnCursorY:     LongInt;
    { Whether a mouse-class evdev device is currently attached.  The
      software cursor is only composed while this is True; touch-only
      panels therefore show no arrow, and hot-plugging a mouse turns it on. }
    FMousePresent:    Boolean;
    { Reused container for submenus opened from the self-drawn menu bar.
      Kept alive across clicks: the popup form holds a reference while it
      is on screen, so freeing it on the next click would leave a dangling
      menu.  Entries are rebuilt in place instead. }
    FMenuPopup:       TPopupMenu;
    { The top-level TMenuItem whose drop-down is currently open; lets a
      second click on the same entry toggle it closed. }
    FMenuPopupOpenFor: Pointer;
    { Set when a press was swallowed by the pop-up dismissal logic, so the
      matching release is swallowed too and cannot act on whatever control
      now sits under the pointer. }
    FPopupSuppressUp: Boolean;
    { Taskbar entries for minimised windows, rebuilt every composition.
      Kept as Pointer to avoid a type dependency on TDRMWindowInfo. }
    FTaskRects:       array of TRect;
    FTaskWIs:         array of Pointer;
    procedure DRPaintAllPending;
    procedure DRDrawWindow(WI: TDRMWindowInfo);
    { Self-drawn TMainMenu strip.  A framebuffer backend has no window
      manager and no native menu bar, so the top-level items are painted
      under the caption strip and a click opens the corresponding submenu
      through the ordinary TPopupMenu path. }
    procedure DRUpdateMenuGeometry(WI: TDRMWindowInfo);
    procedure DRDrawMenuBar(WI: TDRMWindowInfo; AStripTop: LongInt);
    function  DRMenuBarItemAt(WI: TDRMWindowInfo; X, Y: LongInt): Integer;
    procedure DRPopupSubMenu(AMenuItem: TMenuItem; X, Y: LongInt);
    procedure DRMenuForwardClick(Sender: TObject);
    { Keyboard support for the self-drawn main menu: Alt+<mnemonic> opens
      or switches top-level menus, Left/Right move between them while a
      drop-down is open, Esc closes it.  Returns True when the key was
      consumed. }
    function  DRHandleMenuKey(WI: TDRMWindowInfo; AKey: Word): Boolean;
    function  DRMenuOwnerWindow: TDRMWindowInfo;
    { Pop-up windows (menu drop-downs, combobox lists) are TCDPopUpMenuForm
      instances created by TCDWSPopupMenu.Popup; the class lives in the
      implementation of CustomDrawnWSMenus, so they are recognised here by
      class name.  They are modal by convention: any click outside one
      closes it, a click on another menu entry switches, and moving or
      closing the owner window must not leave them floating. }
    function  DRPopupsOpen: Boolean;
    function  DRPopupWindowAt(X, Y: LongInt): TDRMWindowInfo;
    procedure DRClosePopups;
    procedure DRComposeAndPresent;
    function  DRPresentCursorMove: Boolean;
    { Ask for a repaint that needs the full composer (window moved/resized,
      chrome changed, overlay toggled, theme switched, ...). }
    procedure DRRequestFullRepaint;
    function  DRComposeDirty(const ARects: array of TRect;
      ACount: Integer): Boolean;
    { Queue a screen rectangle whose chrome/content must be recomposed
      without a full-frame pass (window drag, menu-bar hover). }
    procedure DRAddRegionRect(const R: TRect);
    function  DRComposeRectsClipped: Boolean;
    function  DRFindFormWindowInfo(LCLCtrl: TWinControl): TDRMWindowInfo;
    function  DRWindowAt(X, Y: LongInt): TDRMWindowInfo;
    function  DRResizeEdgesAt(WI: TDRMWindowInfo; X, Y: LongInt): LongWord;
    function  DRCurrentShiftState: TShiftState;
    procedure DRHandleInput;
    procedure DRHandleMouseButton(Code: LongWord; Value: LongInt);
    { Wheel. REL_WHEEL / REL_HWHEEL from the evdev queue; delivered as
      LM_MOUSEWHEEL / LM_MOUSEHWHEEL, with a fallback that scrolls the
      nearest TScrollingWinControl (see the implementation). }
    procedure DRHandleMouseWheel(Code: LongWord; Value: LongInt);
    function  DRSendWheelMsg(ATarget: TControl; X, Y, Delta: Integer;
      Horizontal: Boolean): Boolean;
    procedure DRUpdateSoftKeyboardGeometry;
    procedure DRDrawSoftKeyboard;
    function  DRSoftKeyAt(X, Y: LongInt): Integer;
    function  DRSoftToggleAt(X, Y: LongInt): Boolean;
    procedure DRSoftKeyClick(AIndex: Integer);
    procedure DRSoftInjectKey(AKey: Word; ACh: Char);
    procedure DRSetSoftKeyboard(AActive: Boolean);
    procedure DRRaiseWindow(WI: TDRMWindowInfo);
    { Restore a minimised window from the taskbar.  Goes through the LCL
      Visible property so the widgetset flag and LCL state stay in sync;
      setting WI.Visible alone left LCL believing the form was hidden, which
      made subsequent Close/Hide calls no-ops. }
    procedure DRRestoreFromTaskbar(WI: TDRMWindowInfo);
    { The window that must stay above every other one: a menu / combobox
      pop-up (bsNone) or the modal form.  Both own the input while they are
      up, so compositing them in list order put them behind their owner as
      soon as that owner was clicked. }
    function  DRTopMostWindow: TDRMWindowInfo;
    procedure DRDrawIME;
    function  DRIMEAnchor(out P: TPoint): Boolean;
    function  DRIMETextInput(AControl: TWinControl): Boolean;
    function  DRFindFocusedTextInput(AControl: TWinControl): TWinControl;
    function  DRIMECaretBefore(AControl: TWinControl; out AText: string;
      out ARow: Integer): Boolean;
    procedure DRSendUTF8(WI: TDRMWindowInfo; const S: string);
    function  DRTextPixels(const S: string; AAsciiW, ACjkW: LongInt): LongInt;
  // For generic methods added in customdrawn
  // They are used internally in LCL-CustomDrawn, LCL app should not use them
  public
    {$ifndef CD_UseNativeText}
    // Font Path List
    FFontPaths: TstringList;
    FFontList: THashedStringList;
    // default fonts availability
    LiberationFont: Boolean;
    LuxiFont: Boolean;
    {$endif}
    // Stock objects
    FStockBlackBrush: TFPCustomBrush;
    FStockDKGrayBrush: TFPCustomBrush;
    FStockGrayBrush: TFPCustomBrush;
    FStockLtGrayBrush: TFPCustomBrush;
    FStockNullBrush: TFPCustomBrush;
    FStockWhiteBrush: TFPCustomBrush;

    FStockBlackPen: TFPCustomPen;
    FStockNullPen: TFPCustomPen;
    FStockWhitePen: TFPCustomPen;

    DefaultFontSize: Integer;
    FDefaultGUIFont: TFPCustomFont;
    //
    AccumulatedStr: string;
    // The currently focused control
    FocusedControl: TWinControl;
    FocusedIntfControl: TWinControl;
    // Default Fonts
    DefaultFont: TFPCustomFont;
    DefaultFontAndroidSize: Integer;
    // Mobile emulator and mobile mode
    MobileMainForm: TLCLHandle;
    // For unusual implementations of DebugLn/DebugOut
    procedure AccumulatingDebugOut(ASender: TObject; AStr: string; var AHandled: Boolean;
      Target: TLazLoggerWriteTarget; Data: Pointer);
    //
    procedure CDSetFocusToControl(ALCLControl, AIntfControl: TWinControl);
  //
  protected
    function CreateThemeServices: TThemeServices; override;
    function GetAppHandle: TLCLHandle; override; //BackendSpecific
    //procedure SetAppHandle(const AValue: TLCLHandle); override;
    //
    procedure BackendCreate;
    procedure BackendDestroy;
    //
    procedure GenericAppInit;
  public
    // ScreenDC and Image for doing Canvas operations outside the Paint event
    // and also for text drawing operations
    ScreenDC: TLazCanvas;
    ScreenBitmapRawImage: TRawImage;
    ScreenBitmapHeight: Integer;
    ScreenBitmapWidth: Integer;
    ScreenImage: TLazIntfImage;
    ScreenFormat: TLazCanvasImageFormat;

    // Android Activity callbacks
    ActivityOnCreate: TProcedure;
    ActivityClassName: string;

    constructor Create; override;
    destructor Destroy; override;

    function LCLPlatform: TLCLPlatform; override;
    function GetLCLCapability(ACapability: TLCLCapability): PtrUInt; override;

    { Initialize the API }
    procedure AppInit(var ScreenInfo: TScreenInfo); override;
    procedure AppRun(const ALoop: TApplicationMainLoop); override;
    procedure AppWaitMessage; override;
    procedure AppProcessMessages; override;
    procedure AppTerminate; override;
    procedure AppMinimize; override;
    procedure AppRestore; override;
    procedure AppBringToFront; override;
    procedure AppSetIcon(const Small, Big: HICON); override;
    procedure AppSetTitle(const ATitle: string); override;
    procedure AppSetVisible(const AVisible: Boolean); override;
    function AppRemoveStayOnTopFlags(const ASystemTopAlso: Boolean = False): Boolean; override;
    function AppRestoreStayOnTopFlags(const ASystemTopAlso: Boolean = False): Boolean; override;
    procedure AppSetMainFormOnTaskBar(const DoSet: Boolean); override;

    //function  InitStockFont(AFont: TObject; AStockFont: TStockFont): Boolean; override;

    procedure DCSetPixel(CanvasHandle: HDC; X, Y: integer; AColor: TGraphicsColor); override;
    function  DCGetPixel(CanvasHandle: HDC; X, Y: integer): TGraphicsColor; override;
    procedure DCRedraw(CanvasHandle: HDC); override;
    procedure DCSetAntialiasing(CanvasHandle: HDC; AEnabled: Boolean); override;
    procedure SetDesigning(AComponent: TComponent); override;

    // create and destroy
    function CreateTimer(Interval: integer; TimerFunc: TWSTimerProc): TLCLHandle; override;
    function DestroyTimer(TimerHandle: TLCLHandle): boolean; override;

    {$I customdrawnwinapih.inc}
    {$I customdrawnlclintfh.inc}
  public
    { Variables to be set by the user }

    // This callback might be set to provide a routine which will select for
    // which forms the drawing of the background should be disabled
    // This is provided for speeding up the drawing
    //
    // Only use it if you are 100% sure that you are filling the entire buffer
    // in the form paint event. Note that the form might sometimes be smaller
    // then the buffer in Android so fill the entire Canvas area, not only the form size
    DisableFormBackgroundDrawingProc: TDisableFormBackgroundDrawingProc;
  end;

var
  CDWidgetSet: TCDWidgetSet absolute WidgetSet;

{ Defined in customdrawnwinapi_drmkms.inc }
function CDWLFindAsciiFontPath: string;
function CDWLGetAsciiFont: TFreeTypeFont;
function CDWLGetAsciiFontFor(APointSize: Integer): TFreeTypeFont;
function CDWLFontIsCJKFirst(AFont: TFreeTypeFont): Boolean;
function CDWLFtFontFor(const APath: string; APointSize: Integer): TFreeTypeFont;
function CDWLDrawTextCached(ADrawer: TIntfFreeTypeDrawer;
  const S: string; AFont: TFreeTypeFont; X, Y: Single; AColor: TFPColor): Single;
procedure CDWLDrawTextRuns(ADrawer: TIntfFreeTypeDrawer; X, Y: Single;
  const S: string; AMainFont, AAsciiFont: TFreeTypeFont;
  AColor: TFPColor; ASplitLatin: Boolean);
function CDWLTextWidth(AFont: TFreeTypeFont; const S: string): Single;
function CDWLClipToWidth(AFont: TFreeTypeFont; const S: string;
  AMaxWidth: Single): string;
function CDWLTextWidthOf(const AFontPath: string; APointSize: Integer;
  const S: string): LongInt;
function CDWLFontAscentOf(const AFontPath: string; APointSize: Integer): Integer;
function CDWLFontLineHeightOf(const AFontPath: string; APointSize: Integer): Integer;
procedure WLDualTextOut(ACanvas: TLazCanvas; X, Y: Integer;
  const S: string; const AMainFontPath: string; APointSize: Integer;
  AColor: TFPColor);

function CDMessageBoxFunction(Text, Caption : PChar; Flags : Longint) : Integer;

implementation

uses
  WsControls, lclintf,
  CustomDrawnWSFactory,
  CustomDrawnWSForms,
  customdrawnprivate,
  LCLMessageGlue;

type
  { One entry in TCDWidgetSet.FMsgQueue (PostMessage / cross-thread
    SendMessage). For SendMessage the producer blocks on DoneEvent until the
    LCL thread has delivered the message and stored MsgResult. }
  PCDWindowMessage = ^TCDWindowMessage;
  TCDWindowMessage = record
    Target: HWND;
    Msg: Cardinal;
    WParamData: WParam;
    LParamData: LParam;
    DoneEvent: PRTLEvent;
    MsgResult: LResult;
  end;

{ TLazCDCustomFont }

constructor TLazCDCustomFont.Create;
begin
  inherited Create;
  {$ifndef CD_UseNativeText}
  FTFont := TFreeTypeFont.Create;
  {$endif}
end;

destructor TLazCDCustomFont.Destroy;
begin
  {$ifndef CD_UseNativeText}
  FTFont.Free;
  {$endif}
  inherited Destroy;
end;

{$I customdrawnobject.inc}

{$I customdrawnwinapi.inc}
{$I customdrawnlclintf.inc}

{ Backend implementation: the DRM/KMS branches only. }
{$I customdrawnobject_drmkms.inc}
{$I customdrawnwinapi_drmkms.inc}
{$I customdrawnlclintf_drmkms.inc}

{ Force a complete framebuffer repaint, used when a runtime style/palette
  change occurs.  LCL Invalidate alone cannot refresh the cached window
  images, so set the global compose flag plus each window's PendingDraw to
  make DRPaintAllPending re-render every form and re-compose the screen. }
procedure CDDRMForceRepaint;
var
  i: Integer;
  WI: TDRMWindowInfo;
begin
  if (CDWidgetSet = nil) or (CDWidgetSet.FWindowList = nil) then Exit;
  CDForceDrawAllControlBackgrounds := True;
  CDWidgetSet.DRRequestFullRepaint;
  for i := 0 to CDWidgetSet.FWindowList.Count - 1 do
  begin
    WI := TDRMWindowInfo(CDWidgetSet.FWindowList.Items[i]);
    if WI = nil then Continue;
    WI.PendingDraw := True;
    { The framebuffer renderer rebuilds a control image only while its
      InvalidateCount is above zero, and it walks the widgetset child tree.
      Marking that tree is what makes a palette change reach controls nested
      in page controls; the LCL-side Invalidate walk cannot. The walk starts
      at GetCDWinControlList: a form handle is a TCDForm, a sibling of
      TCDWinControl, so it must never be cast to one. }
    if WI.LCLForm <> nil then
      CDMarkFormTreeInvalid(WI.LCLForm);
  end;
  { Two more composition passes.  A runtime palette switch invalidates the
    control images, and LCL rebuilds them while the next frame is prepared:
    the first extra pass still composites images captured a moment earlier,
    the second one shows the rebuilt ones.  One pass was enough most of the
    time, which is exactly why a stray light button could survive a switch. }
  DRExtraComposePasses := 2;
end;

initialization
  { CustomDrawnProc cannot use this unit directly (it is already used by it),
    so install the dual-font text callback from this side instead. }
  CDWLTextOutProc := @CDWLTextOut;
  CDWLCaptionMiddleProc := @CDWLCaptionMiddle;
  { Runtime style/palette changes need a full framebuffer repaint. }
  CDForceRepaintProc := @CDDRMForceRepaint;

end.
