{ Local modifications by Qiufeng, DRM/KMS Widgetset Maintainer (QQ: 315795176),
  2026-12-01. Upstream original copyright stays with its respective authors.
  See docs/04-Source-Provenance-and-Acknowledgment.md. }
{ =============================================================================
  DRM/KMS Widgetset -- demonstration form.

  Five pages exercise the backend end to end:
    1. standard LCL controls (edit, list, combo, check/radio, progress, tabs)
    2. an industrial panel drawn with plain TCanvas primitives (gauges, LEDs)
    3. SQLite 3 create/read/update/delete through sqlite3dyn
    4. freehand drawing: live trend chart and a shape/text demo
    5. extension controls: tree view, list view, calendar, dialogs
    6. control census: every visual control the LCL ships, instantiated side
       by side so that backend gaps show up as one empty cell instead of a
       missing feature nobody notices

  The static UI lives in wlgui_main.lfm: open it in the IDE to see and edit
  the real form layout.  Only runtime state, data and the fault-tolerant
  control census stay in code.
  ============================================================================= }
unit wlgui_main;

{$mode objfpc}{$H+}
{$codepage utf8}

interface

uses
  Classes, SysUtils, Forms, Controls, Graphics, Dialogs, StdCtrls, ExtCtrls,
  ComCtrls, Menus, Clipbrd, LCLType, LCLProc, Math, Calendar, Grids,
  Spin, CheckLst, Buttons, PairSplitter, ColorBox, DB, DBGrids, BufDataset,
  wlgui_sqlite;

type
  { TDemoForm }

  TDemoForm = class(TForm)
  published
    { ---------- components loaded from wlgui_main.lfm ----------
      Every object named in the .lfm must have a published field of the
      same name: the LCL streaming reader binds objects through RTTI. }
    MainMenu1: TMainMenu;
    MenuFile, MenuNew, MenuSave, MenuSep1, MenuExit: TMenuItem;
    MenuPageMenu, MenuPage0, MenuPage1, MenuPage2, MenuPage3,
      MenuPage4, MenuPage5: TMenuItem;
    MenuDbMenu, MenuDbRefresh, MenuDbClear, MenuDbArchive: TMenuItem;
    MenuHelp, MenuAbout: TMenuItem;

    Status, StatusMsg, StatusLive: TPanel;
    Pages: TPageControl;
    TabBasic, TabScada, TabDb, TabDraw, TabExt, TabCensus: TTabSheet;
    PageBasic, PageScada, PageDb, PageDraw, PageExt, PageCensus: TPanel;

    { page 1 -- standard controls }
    LabelInput: TStaticText;
    FEdit: TEdit;
    BtnClick, BtnShowMsg, BtnCopy, BtnPaste, BtnClear: TButton;
    GroupList: TGroupBox;
    LabelCombo: TStaticText;
    FCombo: TComboBox;
    FList: TListBox;
    FRadioGroup: TRadioGroup;
    GroupSelect: TGroupBox;
    FCheck: TCheckBox;
    FRadio1, FRadio2: TRadioButton;
    LabelProgress, LabelSetValue: TStaticText;
    FProgress: TProgressBar;
    FTrack: TTrackBar;
    LabelEvent: TStaticText;
    FMemo: TMemo;

    { page 2 -- industrial panel }
    FBtnStart, FBtnStop: TButton;
    LabelCycle: TStaticText;
    FCycleCombo: TComboBox;
    LabelTemp, LabelPress, LabelFlow: TStaticText;
    FTempGauge, FPressGauge, FFlowGauge: TPaintBox;
    FLedRun, FLedAlarm, FLedComm, FLedFault: TPaintBox;
    LabelRun, LabelAlarmLed, LabelComm, LabelFault: TStaticText;
    FLblTemp, FLblPress, FLblFlow: TPanel;
    LabelAlarmList, LabelScadaLog: TStaticText;
    FAlarmList: TListBox;
    FScadaLog: TMemo;

    { page 3 -- SQLite }
    LabelTag, LabelValue, LabelNote: TStaticText;
    FDbTag, FDbValue, FDbNote: TEdit;
    BtnInsert, BtnUpdate, BtnDelete, BtnRefresh, BtnClearTable,
      BtnArchive: TButton;
    FDbStatus: TPanel;
    FDbList: TListBox;

    { page 4 -- drawing }
    FTrend, FGeom: TPaintBox;
    BtnPause, BtnRandom: TButton;
    LabelHint: TStaticText;

    { page 5 -- extension controls }
    LabelTree, LabelLV, LabelCal: TStaticText;
    FTree: TTreeView;
    FLV: TListView;
    FCal: TCalendar;
    BtnOpenFile, BtnSaveFile, BtnColor, BtnFont, BtnHint, BtnTask: TButton;
    FExtStatus: TPanel;
    FGrid: TStringGrid;

    FTimer: TTimer;

    { ---------- events bound by the .lfm ----------
      Event handlers must also be published for the streaming reader. }
    procedure FormActivate(Sender: TObject);
    procedure ExitClick(Sender: TObject);
    procedure AboutClick(Sender: TObject);
    procedure MenuPageClick(Sender: TObject);
    procedure MenuDbRefreshClick(Sender: TObject);
    procedure MenuDbClearClick(Sender: TObject);
    procedure MenuDbArchiveClick(Sender: TObject);
    procedure ButtonClick(Sender: TObject);
    procedure ShowMessageClick(Sender: TObject);
    procedure MessageDlgClick(Sender: TObject);
    procedure InputBoxClick(Sender: TObject);
    procedure CopyClick(Sender: TObject);
    procedure PasteClick(Sender: TObject);
    procedure ClearClick(Sender: TObject);
    procedure OpenFileClick(Sender: TObject);
    procedure SaveFileClick(Sender: TObject);
    procedure ColorDlgClick(Sender: TObject);
    procedure FontDlgClick(Sender: TObject);
    procedure HintClick(Sender: TObject);
    procedure TaskDlgClick(Sender: TObject);
    procedure CalChange(Sender: TObject);
    procedure TreeClick(Sender: TObject);
    procedure ListClick(Sender: TObject);
    procedure ComboChange(Sender: TObject);
    procedure CheckChange(Sender: TObject);
    procedure RadioClick(Sender: TObject);
    procedure EditChange(Sender: TObject);
    procedure StartClick(Sender: TObject);
    procedure StopClick(Sender: TObject);
    procedure CycleChange(Sender: TObject);
    procedure TimerTick(Sender: TObject);
    procedure GaugePaint(Sender: TObject);
    procedure LedPaint(Sender: TObject);
    procedure TrendPaint(Sender: TObject);
    procedure GeomPaint(Sender: TObject);
    procedure DbInsertClick(Sender: TObject);
    procedure DbUpdateClick(Sender: TObject);
    procedure DbDeleteClick(Sender: TObject);
    procedure DbRefreshClick(Sender: TObject);
    procedure DbClearClick(Sender: TObject);
    procedure DbSelectClick(Sender: TObject);
    procedure DbArchiveClick(Sender: TObject);
    procedure TrendPauseClick(Sender: TObject);
    procedure TrendRandomClick(Sender: TObject);
  private
    { runtime state (not streamed) }
    FClickCount: Integer;
    FCollecting: Boolean;
    FHasAlarm: Boolean;
    FTemp, FPress, FFlow: Double;
    FTick: Integer;
    FLastAlarmTick: Integer;
    FLastArchiveTick: Integer;
    FSelectedID: Integer;
    FDbPath: string;
    FDB: TDRDB;
    FTrendData: array[0..239] of Double;
    FTrendCount: Integer;
    FTrendPaused: Boolean;
    FFocusedOnce: Boolean;
    { page 6 -- control census is still created in code: each control is
      wrapped in try/except so a backend gap shows up as one blank cell. }
    FCensusIndex: Integer;
    FCensusTotal: Integer;
    FCensusFailed: Integer;
    FCensusCell: TRect;
    FCensusDS: TBufDataset;
    FCensusSrc: TDataSource;
    CensusPages: TPageControl;
    FCensusPage: TPanel;

    procedure PopulateData;
    procedure BuildCensusPage;
    procedure CensusBeginPage(APage: TPanel);
    function  CensusTry(AClass: TControlClass; const ACap: string;
      AHeight: Integer = 64): TControl;
    procedure CensusPaintBoxPaint(Sender: TObject);
    procedure Log(const AMessage: string);
    procedure SetStatus(const AMessage: string);
    procedure ShowPage(AIndex: Integer);
    procedure OpenDatabase;
    procedure RefreshDb(const AFilter: string = '');
    procedure DbClearFields;
    function  DbQuoted(const S: string): string;
    function  DbRowField(const ARow: string; AIndex: Integer): string;
    procedure SampleOnce;
    procedure ArchiveSample;
    procedure UpdateScadaLabels;
    procedure InvalidateScada;
    procedure RunScriptedAction;
  public
    constructor Create(AOwner: TComponent); override;
    procedure AppException(Sender: TObject; E: Exception);
  end;

var
  DemoForm: TDemoForm;

implementation

{$R *.lfm}

const
  clPanelBg   = TColor($00F2F2F2);
  clPanelLine = TColor($00C0C0C0);
  clInk       = TColor($00202020);
  clSteel     = TColor($00C05000);

  { Alarm limits.  The simulated signals swing far enough to cross them a few
    times per minute, so the panel has something to report. }
  AlarmTemp   = 80.0;
  AlarmPress  = 1.30;
  AlarmFlow   = 430.0;

function AccentOf(AAlarm: Boolean; ANormal: TColor): TColor;
begin
  if AAlarm then Result := clRed else Result := ANormal;
end;

{ ------------------------------------------------------------------ }
{ drawing helpers (plain TCanvas: lines, rectangles, ellipses, text)  }
{ ------------------------------------------------------------------ }

{ Every engine drawing below goes through TPaintBox.OnPaint, i.e. the plain
  CustomDrawn canvas -- Line / Rectangle / Ellipse / TextOut only.  Arc, Pie
  and Chord are not reliable there, which is why the gauge is built from 60
  short lines.  The paint box gets its own cached image per control, so a
  redraw only costs that rectangle. }

procedure FillAt(C: TCanvas; OX, OY, AW, AH: Integer; AColor: TColor);
begin
  C.Brush.Color := AColor;
  C.Brush.Style := bsSolid;
  C.FillRect(OX, OY, OX + AW, OY + AH);
end;

procedure FrameAt(C: TCanvas; OX, OY, AW, AH: Integer; AColor: TColor);
begin
  C.Brush.Style := bsClear;
  C.Pen.Color := AColor;
  C.Pen.Width := 1;
  C.Rectangle(OX, OY, OX + AW, OY + AH);
end;

{ A 240-degree gauge: arc, ticks, needle, numeric readout.  Built from
  Line/Ellipse/TextOut only: the plain CustomDrawn canvas has no reliable
  Arc/Pie/Chord, and every primitive used here is exercised elsewhere. }
procedure DrawGauge(C: TCanvas; OX, OY, AW, AH: Integer;
  AValue, AMin, AMax: Double; const AUnitStr: string; AAccent: TColor);
const
  SEG = 60;
  START_DEG = 150.0;
  SWEEP_DEG = 240.0;
var
  cx, cy, r, i, VX, VY: Integer;
  a, frac: Double;
  S: string;

  procedure Ln(X1, Y1, X2, Y2: Integer);
  begin
    C.Line(OX + X1, OY + Y1, OX + X2, OY + Y2);
  end;
  procedure Tx(X, Y: Integer; const ATxt: string);
  begin
    C.TextOut(OX + X, OY + Y, ATxt);
  end;

begin
  FillAt(C, OX, OY, AW, AH, clPanelBg);
  FrameAt(C, OX, OY, AW, AH, clPanelLine);

  cx := AW div 2;
  cy := (AH * 62) div 100;
  r := (AW div 2) - 16;
  if r < 20 then Exit;

  C.Pen.Width := 2;
  C.Pen.Color := clPanelLine;
  for i := 0 to SEG - 1 do
  begin
    a := DegToRad(START_DEG + SWEEP_DEG * i / SEG);
    Ln(cx + Round(r * Cos(a)), cy + Round(r * Sin(a)),
      cx + Round(r * Cos(DegToRad(START_DEG + SWEEP_DEG * (i + 1) / SEG))),
      cy + Round(r * Sin(DegToRad(START_DEG + SWEEP_DEG * (i + 1) / SEG))));
  end;

  for i := 0 to 10 do
  begin
    a := DegToRad(START_DEG + SWEEP_DEG * i / 10);
    C.Pen.Width := 2;
    C.Pen.Color := clInk;
    Ln(cx + Round((r - 10) * Cos(a)), cy + Round((r - 10) * Sin(a)),
      cx + Round(r * Cos(a)), cy + Round(r * Sin(a)));
  end;
  for i := 0 to 39 do
    if (i mod 4) <> 0 then
    begin
      a := DegToRad(START_DEG + SWEEP_DEG * i / 40);
      C.Pen.Width := 1;
      C.Pen.Color := TColor($00808080);
      Ln(cx + Round((r - 5) * Cos(a)), cy + Round((r - 5) * Sin(a)),
        cx + Round(r * Cos(a)), cy + Round(r * Sin(a)));
    end;

  if AMax > AMin then
    frac := (AValue - AMin) / (AMax - AMin)
  else
    frac := 0;
  if frac < 0 then frac := 0;
  if frac > 1 then frac := 1;
  a := DegToRad(START_DEG + SWEEP_DEG * frac);
  C.Pen.Width := 3;
  C.Pen.Color := AAccent;
  VX := cx + Round((r - 16) * Cos(a));
  VY := cy + Round((r - 16) * Sin(a));
  Ln(cx, cy, VX, VY);

  C.Brush.Color := clInk;
  C.Brush.Style := bsSolid;
  C.Pen.Color := clInk;
  C.Ellipse(OX + cx - 5, OY + cy - 5, OX + cx + 5, OY + cy + 5);

  S := FormatFloat('0.0', AValue) + ' ' + AUnitStr;
  C.Font.Size := 12;
  C.Font.Color := AAccent;
  Tx(cx - (C.TextWidth(S) div 2), cy + 26, S);

  C.Font.Size := 8;
  C.Font.Color := TColor($00606060);
  S := FormatFloat('0', AMin);
  Tx(cx - r - (C.TextWidth(S) div 2) + 6,
    cy + Round((r - 2) * Sin(DegToRad(START_DEG))) + 4, S);
  S := FormatFloat('0', AMax);
  Tx(cx + r - (C.TextWidth(S) div 2) - 6,
    cy + Round((r - 2) * Sin(DegToRad(START_DEG + SWEEP_DEG))) + 4, S);
end;

procedure DrawLed(C: TCanvas; OX, OY, AW, AH: Integer; AOn: Boolean;
  AColor: TColor);
var
  d: Integer;
begin
  FillAt(C, OX, OY, AW, AH, clPanelBg);
  d := Min(AW, AH) - 6;
  if AOn then
  begin
    C.Brush.Color := AColor;
    C.Pen.Color := AColor;
  end
  else
  begin
    C.Brush.Color := TColor($00A0A0A0);
    C.Pen.Color := TColor($00707070);
  end;
  C.Brush.Style := bsSolid;
  C.Pen.Width := 1;
  C.Ellipse(OX + 3, OY + 3, OX + 3 + d, OY + 3 + d);
  if AOn then
  begin
    C.Brush.Color := clWhite;
    C.Pen.Color := clWhite;
    C.Ellipse(OX + 6, OY + 6, OX + 6 + (d div 4), OY + 6 + (d div 4));
  end;
end;

{ Live trend: grid, horizontal guides, running polyline, newest value. }
procedure DrawTrend(C: TCanvas; OX, OY, AW, AH, ACount: Integer;
  const AData: array of Double; AMin, AMax: Double; const ATitle: string);
var
  L, R, T, B, I, X, Y, PrevX, PrevY: Integer;
  V, Span: Double;
  S: string;

  procedure Ln(X1, Y1, X2, Y2: Integer);
  begin
    C.Line(OX + X1, OY + Y1, OX + X2, OY + Y2);
  end;
  procedure Tx(X, Y: Integer; const ATxt: string);
  begin
    C.TextOut(OX + X, OY + Y, ATxt);
  end;

begin
  FillAt(C, OX, OY, AW, AH, clWhite);
  FrameAt(C, OX, OY, AW, AH, clPanelLine);

  C.Font.Size := 10;
  C.Font.Color := clInk;
  Tx(10, 6, ATitle);

  L := 52; R := AW - 14; T := 34; B := AH - 26;
  if (R <= L) or (B <= T) then Exit;

  C.Pen.Width := 1;
  C.Pen.Color := TColor($00E0E0E0);
  for I := 0 to 5 do
    Ln(L, T + (B - T) * I div 5, R, T + (B - T) * I div 5);
  for I := 0 to 8 do
    Ln(L + (R - L) * I div 8, T, L + (R - L) * I div 8, B);

  C.Brush.Style := bsClear;
  C.Pen.Color := clPanelLine;
  C.Rectangle(OX + L, OY + T, OX + R, OY + B);

  C.Font.Size := 8;
  C.Font.Color := TColor($00505050);
  Span := AMax - AMin;
  if Span <= 0 then Span := 1;
  for I := 0 to 5 do
  begin
    V := AMax - Span * I / 5;
    S := FormatFloat('0', V);
    Tx(L - 8 - C.TextWidth(S), T + (B - T) * I div 5 - 7, S);
  end;

  if (ACount > 0) and (R > L) then
  begin
    C.Pen.Width := 2;
    C.Pen.Color := clSteel;
    PrevX := -1;
    PrevY := -1;
    for I := 0 to ACount - 1 do
    begin
      X := L + (R - L) * I div Max(1, ACount - 1);
      V := AData[I];
      if V < AMin then V := AMin;
      if V > AMax then V := AMax;
      Y := B - Round((V - AMin) / Span * (B - T));
      if PrevX >= 0 then
        Ln(PrevX, PrevY, X, Y);
      PrevX := X;
      PrevY := Y;
    end;
    C.Brush.Color := clSteel;
    C.Pen.Color := clSteel;
    C.Ellipse(OX + PrevX - 3, OY + PrevY - 3, OX + PrevX + 3, OY + PrevY + 3);
    S := FormatFloat('0.0', AData[ACount - 1]);
    C.Font.Size := 10;
    Tx(R - C.TextWidth(S) - 4, T + 4, S);
  end;
  C.Brush.Style := bsSolid;
end;

{ Shape / text capability demo. }
procedure DrawShapes(C: TCanvas; OX, OY, AW, AH: Integer);
var
  I, X, Y, W, H: Integer;
  Pts: array[0..4] of TPoint;

  procedure Ln(X1, Y1, X2, Y2: Integer);
  begin
    C.Line(OX + X1, OY + Y1, OX + X2, OY + Y2);
  end;
  procedure Tx(X, Y: Integer; const ATxt: string);
  begin
    C.TextOut(OX + X, OY + Y, ATxt);
  end;

begin
  FillAt(C, OX, OY, AW, AH, clWhite);
  FrameAt(C, OX, OY, AW, AH, clPanelLine);
  C.Font.Size := 10;
  C.Font.Color := clInk;
  Tx(10, 6, '基本图形 / 文本 / 填充');

  C.Brush.Color := TColor($00E8D8C0);
  C.Brush.Style := bsSolid;
  C.Pen.Color := TColor($00806040);
  C.Pen.Width := 2;
  C.Rectangle(OX + 20, OY + 34, OX + 140, OY + 104);

  C.Brush.Color := TColor($00D0E8D0);
  C.Pen.Color := TColor($00408040);
  C.Ellipse(OX + 160, OY + 34, OX + 280, OY + 104);

  W := 70; H := 64;
  X := 310; Y := 70;
  for I := 0 to 4 do
    Pts[I] := Point(OX + X + Round(W * Cos(DegToRad(-90 + 72 * I))),
                    OY + Y + Round(H * Sin(DegToRad(-90 + 72 * I))));
  C.Brush.Color := TColor($00E0D0F0);
  C.Pen.Color := TColor($006040A0);
  C.Polygon(Pts);

  C.Pen.Color := TColor($00404040);
  C.Pen.Width := 2;
  X := 20;
  while X < AW - 30 do
  begin
    Ln(X, 130, X + 8, 130);
    Inc(X, 16);
  end;

  for I := 0 to 7 do
  begin
    C.Brush.Color := RGBToColor(32 + I * 28, 200 - I * 20, 80 + I * 18);
    C.Pen.Color := C.Brush.Color;
    C.Rectangle(OX + 20 + I * 44, OY + 150, OX + 20 + I * 44 + 40, OY + 190);
  end;

  C.Font.Color := clInk;
  C.Font.Size := 9;
  Tx(20, 206, '9pt 中文文本渲染：温度 / 压力 / 流量');
  C.Font.Size := 12;
  Tx(20, 228, '12pt 中文文本渲染');
  C.Font.Size := 16;
  Tx(20, 254, '16pt 大字');

  C.Pen.Color := TColor($00808080);
  C.Pen.Width := 1;
  for I := 0 to 5 do
  begin
    C.Brush.Style := bsClear;
    C.Rectangle(OX + 20 + I * 8, OY + 300 + I * 6,
      OX + AW - 20 - I * 8, OY + AH - 20 - I * 6);
  end;
  C.Brush.Style := bsSolid;
end;

{ ------------------------------------------------------------------ }
{ form construction                                                   }
{ ------------------------------------------------------------------ }

constructor TDemoForm.Create(AOwner: TComponent);
var
  P: Integer;
  B: TButton;
begin
  inherited Create(AOwner);
  { The form, menu, all six pages and every static control now come from
    wlgui_main.lfm -- the IDE opens the real layout directly.  Only runtime
    state, data and the fault-tolerant control census stay in code. }
  FClickCount := 0;
  { Runtime verification entries for MessageDlg / InputBox next to BtnHint. }
  if BtnHint <> nil then
  begin
    B := TButton.Create(Self);
    B.Parent := BtnHint.Parent;
    B.SetBounds(640, 400, 105, 36);
    B.Caption := '消息对话框';
    B.OnClick := @MessageDlgClick;
    B := TButton.Create(Self);
    B.Parent := BtnHint.Parent;
    B.SetBounds(755, 400, 105, 36);
    B.Caption := '输入框';
    B.OnClick := @InputBoxClick;
  end;
  FTick := 0;
  FLastAlarmTick := -10;
  FLastArchiveTick := -10;
  FTemp := 62.0;
  FPress := 0.62;
  FFlow := 210.0;
  { The panel is alive from the first frame: a kiosk demo that needs a
    click before anything moves looks broken.  Stop/Start still work. }
  FCollecting := True;
  Randomize;

  PopulateData;
  BuildCensusPage;
  OpenDatabase;

  { Handy for automated capture: DRDEMO_PAGE picks the start page. }
  P := StrToIntDef(GetEnvironmentVariable('DRDEMO_PAGE'), 0);
  if (P >= 0) and (P < Pages.PageCount) then
    Pages.ActivePageIndex := P;

  Log('DRM/KMS LCL 综合演示已启动');
  { Focus cannot be set from the constructor: the handle is still being
    created.  TimerTick does it on the first tick, once the form is shown. }
end;


procedure TDemoForm.FormActivate(Sender: TObject);
begin
  FEdit.SetFocus;
end;

procedure TDemoForm.AppException(Sender: TObject; E: Exception);
begin
  WriteLn(StdErr, 'EXCEPTION=', E.ClassName, ': ', E.Message);
  DumpExceptionBacktrace(StdErr);
end;

procedure TDemoForm.PopulateData;
var
  N, C: TTreeNode;
  Col: TListColumn;
  It: TListItem;
begin
  { Static captions, bounds, combo/list items and event bindings all live
    in wlgui_main.lfm.  The three controls below keep their data in code:
    LCL has no streamable property for tree nodes, list-view rows or
    string-grid cells on this backend. }
  N := FTree.Items.AddChild(nil, '1号车间');
  C := FTree.Items.AddChild(N, '1号泵站');
  FTree.Items.AddChild(C, '泵 A（运行）');
  FTree.Items.AddChild(C, '泵 B（待机）');
  FTree.Items.AddChild(C, '泵 C（故障）');
  C := FTree.Items.AddChild(N, '2号泵站');
  FTree.Items.AddChild(C, '泵 D（运行）');
  FTree.Items.AddChild(N, '流量计');
  N.Expand(True);
  N := FTree.Items.AddChild(nil, '2号车间');
  C := FTree.Items.AddChild(N, '空压机');
  FTree.Items.AddChild(C, '空压机 1（运行）');
  FTree.Items.AddChild(C, '空压机 2（停机）');
  N.Expand(True);

  Col := FLV.Columns.Add;
  Col.Caption := '位号';
  Col.Width := 120;
  Col := FLV.Columns.Add;
  Col.Caption := '数值';
  Col.Width := 100;
  Col := FLV.Columns.Add;
  Col.Caption := '单位';
  Col.Width := 80;
  Col := FLV.Columns.Add;
  Col.Caption := '状态';
  Col.Width := 140;
  It := FLV.Items.Add; It.Caption := 'TI-1001'; It.SubItems.Add('64.2');
    It.SubItems.Add('℃'); It.SubItems.Add('正常');
  It := FLV.Items.Add; It.Caption := 'PI-2001'; It.SubItems.Add('1.121');
    It.SubItems.Add('MPa'); It.SubItems.Add('正常');
  It := FLV.Items.Add; It.Caption := 'FI-3001'; It.SubItems.Add('432');
    It.SubItems.Add('m3/h'); It.SubItems.Add('正常');
  It := FLV.Items.Add; It.Caption := 'LI-4001'; It.SubItems.Add('78.5');
    It.SubItems.Add('%'); It.SubItems.Add('高报警');
  It := FLV.Items.Add; It.Caption := 'AI-5001'; It.SubItems.Add('3.7');
    It.SubItems.Add('pH'); It.SubItems.Add('正常');

  FGrid.Cells[0, 0] := 'A';
  FGrid.Cells[1, 0] := 'B';
  FGrid.Cells[2, 0] := 'C';
  FGrid.Cells[0, 1] := '1';
  FGrid.Cells[1, 1] := '2';
  FGrid.Cells[2, 1] := '3';
end;


procedure TDemoForm.TreeClick(Sender: TObject);
begin
  if FTree.Selected <> nil then
    SetStatus('树节点：' + FTree.Selected.Text);
end;

{ ------------------------------------------------------------------ }
{ page 6 -- control census                                            }
{ ------------------------------------------------------------------ }

procedure TDemoForm.CensusPaintBoxPaint(Sender: TObject);
var
  P: TPaintBox;
begin
  P := TPaintBox(Sender);
  with P.Canvas do
  begin
    Brush.Color := TColor($00FFF8F0);
    FillRect(0, 0, P.Width, P.Height);
    Pen.Color := clRed;
    Pen.Width := 2;
    MoveTo(4, P.Height - 6);
    LineTo(P.Width - 4, 8);
    Pen.Color := clNavy;
    Rectangle(6, 6, P.Width div 2, P.Height div 2);
    Brush.Color := clGreen;
    Ellipse(P.Width div 2, P.Height div 2, P.Width - 6, P.Height - 6);
  end;
end;

procedure TDemoForm.CensusBeginPage(APage: TPanel);
begin
  FCensusPage := APage;
  FCensusIndex := 0;
end;

function TDemoForm.CensusTry(AClass: TControlClass; const ACap: string;
  AHeight: Integer): TControl;
var
  Col, Row, X, Y: Integer;
  L: TStaticText;
begin
  { Fixed 6-column grid with a constant row pitch: cell heights vary (a
    TPageControl needs more room than a TButton), so the pitch must not be
    derived from the current cell or later rows would overlap earlier ones.
    The first row starts at 30, not 8: its caption is painted 20 px above
    the control, and inside a tab sheet that negative offset landed on the
    tab bar itself.  The 130 px pitch keeps the rows apart. }
  Col := FCensusIndex mod 6;
  Row := FCensusIndex div 6;
  Inc(FCensusIndex);
  Inc(FCensusTotal);
  X := 10 + Col * 180;
  Y := 30 + Row * 130;

  L := TStaticText.Create(Self);
  L.Parent := FCensusPage;
  L.SetBounds(X, Y - 20, 168, 18);
  L.Caption := ACap;
  L.Font.Size := 8;
  L.Font.Color := clGray;

  Result := nil;
  try
    Result := AClass.Create(Self);
    { Parenting is what creates the handle on this backend, so it has to be
      inside the guarded block as well. }
    Result.Parent := FCensusPage;
    Result.SetBounds(X, Y, 168, AHeight);
  except
    on E: Exception do
    begin
      Inc(FCensusFailed);
      WriteLn(StdErr, 'CENSUS-FAIL ', ACap, ' (', AClass.ClassName, ') ',
        E.ClassName, ': ', E.Message);
      FreeAndNil(Result);
      L.Caption := ACap + ' [失败]';
      L.Font.Color := clRed;
    end;
  end;
  FCensusCell := Rect(X, Y, X + 168, Y + AHeight);
end;

procedure TDemoForm.BuildCensusPage;
var
  C: TControl;
  Host, P1, P2: TPanel;
  Sp: TSplitter;
  PS: TPairSplitter;
  SB: TScrollBox;
  PC: TPageControl;
  T1, T2: TTabSheet;
  Bmp: TBitmap;
  Btn: TButton;
  Ed: TEdit;
  UD: TUpDown;
  Sec: THeaderSection;
  Bar: TPanel;
  S1, S2, S3: TTabSheet;
  G1, G2, G3: TPanel;
begin
  FCensusIndex := 0;
  FCensusTotal := 0;
  FCensusFailed := 0;

  { 40 controls on a single page meant 7 rows of 100 px: every caption sat
    on the row above.  A nested page control splits them into three themed
    pages of at most three rows, keeping the same 6-column grid so the
    comparison stays readable.  The captions are deliberately short: this
    backend measures a tab from the per-character text-width estimate (15 px
    per CJK glyph) but draws the real face (~18 px), so a five-character
    caption leaves no right padding at all. }
  Bar := TPanel.Create(Self);
  Bar.Parent := PageCensus;
  Bar.Align := alBottom;
  Bar.Height := 24;
  Bar.BevelOuter := bvNone;

  CensusPages := TPageControl.Create(Self);
  CensusPages.Parent := PageCensus;
  CensusPages.Align := alClient;

  S1 := TTabSheet.Create(CensusPages);
  S1.PageControl := CensusPages;
  S1.Caption := '输入';
  G1 := TPanel.Create(Self);
  G1.Parent := S1;
  G1.Align := alClient;
  G1.BevelOuter := bvNone;

  S2 := TTabSheet.Create(CensusPages);
  S2.PageControl := CensusPages;
  S2.Caption := '列表';
  G2 := TPanel.Create(Self);
  G2.Parent := S2;
  G2.Align := alClient;
  G2.BevelOuter := bvNone;

  S3 := TTabSheet.Create(CensusPages);
  S3.PageControl := CensusPages;
  S3.Caption := '图形';
  G3 := TPanel.Create(Self);
  G3.Parent := S3;
  G3.Align := alClient;
  G3.BevelOuter := bvNone;

  { ---- sub-page 1: buttons and text input ---- }
  CensusBeginPage(G1);

  { ---- row 0: buttons ---- }
  C := CensusTry(TButton, 'TButton');
  if C <> nil then TButton(C).Caption := '确定';

  C := CensusTry(TBitBtn, 'TBitBtn');
  if C <> nil then TBitBtn(C).Caption := '位图按钮';

  C := CensusTry(TSpeedButton, 'TSpeedButton');
  if C <> nil then TSpeedButton(C).Caption := '速度按钮';

  C := CensusTry(TCheckBox, 'TCheckBox');
  if C <> nil then
  begin
    TCheckBox(C).Caption := '复选框';
    TCheckBox(C).Checked := True;
  end;

  C := CensusTry(TRadioButton, 'TRadioButton');
  if C <> nil then TCheckBox(C).Caption := '单选钮';

  C := CensusTry(TToggleBox, 'TToggleBox');
  if C <> nil then TToggleBox(C).Caption := '开关';

  { ---- row 1: edits and spin ---- }
  C := CensusTry(TEdit, 'TEdit');
  if C <> nil then TEdit(C).Text := '可编辑文本';

  C := CensusTry(TMemo, 'TMemo', 84);
  if C <> nil then
  begin
    TMemo(C).Lines.Add('第一行');
    TMemo(C).Lines.Add('第二行');
  end;

  C := CensusTry(TSpinEdit, 'TSpinEdit');
  if C <> nil then
  begin
    TSpinEdit(C).MinValue := 0;
    TSpinEdit(C).MaxValue := 999;
    TSpinEdit(C).Value := 42;
  end;

  C := CensusTry(TFloatSpinEdit, 'TFloatSpinEdit');
  if C <> nil then TFloatSpinEdit(C).Value := 3.14;

  P1 := TPanel(CensusTry(TPanel, 'TUpDown + TEdit'));
  if P1 <> nil then
  begin
    { The spinner is a pair of arrows only; the number lives in an
      associated edit, exactly as the LCL expects.  Built under its own
      guard so a backend gap cannot take the page down. }
    P1.BevelOuter := bvNone;
    Ed := TEdit.Create(Self);
    Ed.Parent := P1;
    Ed.SetBounds(0, 0, 140, 26);
    Ed.Text := '5';
    try
      UD := TUpDown.Create(Self);
      UD.Parent := P1;
      UD.SetBounds(140, 0, 26, 26);
      UD.Associate := Ed;
      UD.Min := 0;
      UD.Max := 100;
      UD.Position := 5;
    except
      on E: Exception do
      begin
        Inc(FCensusFailed);
        WriteLn(StdErr, 'CENSUS-FAIL TUpDown ', E.ClassName, ': ', E.Message);
      end;
    end;
  end;

  C := CensusTry(TLabeledEdit, 'TLabeledEdit');
  if C <> nil then
  begin
    TLabeledEdit(C).EditLabel.Caption := '标签';
    TLabeledEdit(C).Text := 'abc';
  end;

  { ---- sub-page 2: lists and continuous controls ---- }
  CensusBeginPage(G2);

  { ---- row 0: lists and continuous controls ---- }
  C := CensusTry(TComboBox, 'TComboBox');
  if C <> nil then
  begin
    TComboBox(C).Items.Add('温度');
    TComboBox(C).Items.Add('压力');
    TComboBox(C).Items.Add('流量');
    TComboBox(C).ItemIndex := 0;
  end;

  C := CensusTry(TListBox, 'TListBox', 84);
  if C <> nil then
  begin
    TListBox(C).Items.Add('条目一');
    TListBox(C).Items.Add('条目二');
    TListBox(C).Items.Add('条目三');
    TListBox(C).ItemIndex := 1;
  end;

  C := CensusTry(TCheckListBox, 'TCheckListBox', 84);
  if C <> nil then
  begin
    TCheckListBox(C).Items.Add('启用');
    TCheckListBox(C).Items.Add('记录');
    TCheckListBox(C).Items.Add('报警');
    TCheckListBox(C).Checked[1] := True;
  end;

  C := CensusTry(TScrollBar, 'TScrollBar', 26);
  if C <> nil then
  begin
    TScrollBar(C).Kind := sbHorizontal;
    TScrollBar(C).Max := 100;
    TScrollBar(C).Position := 40;
  end;

  C := CensusTry(TTrackBar, 'TTrackBar', 40);
  if C <> nil then
  begin
    TTrackBar(C).Max := 100;
    TTrackBar(C).Position := 40;
  end;

  C := CensusTry(TProgressBar, 'TProgressBar');
  if C <> nil then
  begin
    TProgressBar(C).Max := 100;
    TProgressBar(C).Position := 60;
  end;

  { ---- row 1: frames and static ---- }
  C := CensusTry(TStaticText, 'TStaticText');
  if C <> nil then TStaticText(C).Caption := '静态文本 TStaticText';

  C := CensusTry(TGroupBox, 'TGroupBox');
  if C <> nil then
  begin
    TGroupBox(C).Caption := '分组框';
    Btn := TButton.Create(Self);
    Btn.Parent := TGroupBox(C);
    Btn.SetBounds(10, 22, 100, 26);
    Btn.Caption := '子按钮';
  end;

  C := CensusTry(TRadioGroup, 'TRadioGroup', 84);
  if C <> nil then
  begin
    TRadioGroup(C).Items.Add('选项 A');
    TRadioGroup(C).Items.Add('选项 B');
    TRadioGroup(C).ItemIndex := 0;
  end;

  C := CensusTry(TCheckGroup, 'TCheckGroup', 84);
  if C <> nil then
  begin
    TCheckGroup(C).Items.Add('甲');
    TCheckGroup(C).Items.Add('乙');
    TCheckGroup(C).Items.Add('丙');
  end;

  C := CensusTry(TShape, 'TShape');
  if C <> nil then
  begin
    TShape(C).Shape := stCircle;
    TShape(C).Brush.Color := TColor($00F0C080);
    TShape(C).Pen.Color := clNavy;
    TShape(C).SetBounds(FCensusCell.Left + 44, FCensusCell.Top, 80, 64);
  end;

  C := CensusTry(TBevel, 'TBevel');
  if C <> nil then
  begin
    TBevel(C).Shape := bsTopLine;
    TBevel(C).Style := bsLowered;
    TBevel(C).SetBounds(FCensusCell.Left, FCensusCell.Top + 28, 168, 6);
  end;

  { ---- sub-page 3: graphics, grids and the rest ---- }
  CensusBeginPage(G3);

  { ---- row 0: graphic controls and containers ---- }
  C := CensusTry(TPaintBox, 'TPaintBox');
  if C <> nil then TPaintBox(C).OnPaint := @CensusPaintBoxPaint;

  C := CensusTry(TImage, 'TImage');
  if C <> nil then
  begin
    Bmp := TBitmap.Create;
    try
      Bmp.SetSize(160, 60);
      Bmp.Canvas.Brush.Color := TColor($00E8F4FF);
      Bmp.Canvas.FillRect(0, 0, 160, 60);
      Bmp.Canvas.Pen.Color := clNavy;
      Bmp.Canvas.Ellipse(8, 8, 58, 52);
      Bmp.Canvas.Brush.Color := clYellow;
      Bmp.Canvas.FillRect(66, 16, 150, 44);
      Bmp.Canvas.Font.Color := clBlack;
      Bmp.Canvas.TextOut(72, 24, 'IMAGE');
      TImage(C).Picture.Assign(Bmp);
      TImage(C).Stretch := True;
    finally
      Bmp.Free;
    end;
  end;

  Host := TPanel(CensusTry(TPanel, 'TSplitter + 双面板'));
  if Host <> nil then
  begin
    Host.BevelOuter := bvNone;
    P1 := TPanel.Create(Self);
    P1.Parent := Host;
    P1.Align := alLeft;
    P1.Width := 54;
    P1.Caption := 'A';
    Sp := TSplitter.Create(Self);
    Sp.Parent := Host;
    Sp.Align := alLeft;
    Sp.Width := 6;
    P2 := TPanel.Create(Self);
    P2.Parent := Host;
    P2.Align := alClient;
    P2.Caption := 'B';
  end;

  PS := TPairSplitter(CensusTry(TPairSplitter, 'TPairSplitter'));
  if PS <> nil then
  begin
    { TCustomPairSplitter builds its two sides in its constructor; adding
      more trips the LCL's "no free side left" guard.  Only reposition. }
    PS.Sides[0].Color := TColor($00E8F4FF);
    PS.Position := 80;
  end;

  SB := TScrollBox(CensusTry(TScrollBox, 'TScrollBox'));
  if SB <> nil then
  begin
    Btn := TButton.Create(Self);
    Btn.Parent := SB;
    Btn.SetBounds(14, 110, 130, 28);
    Btn.Caption := '滚动子控件';
  end;

  C := CensusTry(TTabControl, 'TTabControl');
  if C <> nil then
  begin
    TTabControl(C).Tabs.Add('第一页');
    TTabControl(C).Tabs.Add('第二页');
  end;

  { ---- row 1: grids and pickers ---- }
  C := CensusTry(TStringGrid, 'TStringGrid', 84);
  if C <> nil then
  begin
    TStringGrid(C).ColCount := 4;
    TStringGrid(C).RowCount := 4;
    TStringGrid(C).Cells[0, 0] := '位号';
    TStringGrid(C).Cells[1, 0] := '数值';
    TStringGrid(C).Cells[0, 1] := 'TI-1';
    TStringGrid(C).Cells[1, 1] := '64.2';
    TStringGrid(C).Cells[2, 1] := '℃';
  end;

  C := CensusTry(TDrawGrid, 'TDrawGrid', 84);
  if C <> nil then
  begin
    TDrawGrid(C).ColCount := 4;
    TDrawGrid(C).RowCount := 4;
    TDrawGrid(C).DefaultColWidth := 38;
  end;

  { A DB grid needs a dataset; BufDataset keeps the demo free of a real
    database connection while still exercising the data-aware paint path. }
  FCensusDS := TBufDataset.Create(Self);
  FCensusDS.FieldDefs.Add('Tag', ftString, 10);
  FCensusDS.FieldDefs.Add('Value', ftFloat);
  FCensusDS.CreateDataset;
  FCensusDS.AppendRecord(['TI-1', 64.2]);
  FCensusDS.AppendRecord(['FI-2', 432.0]);
  FCensusDS.AppendRecord(['PI-3', 1.12]);
  FCensusDS.First;
  FCensusSrc := TDataSource.Create(Self);
  FCensusSrc.DataSet := FCensusDS;

  C := CensusTry(TDBGrid, 'TDBGrid', 84);
  if C <> nil then TDBGrid(C).DataSource := FCensusSrc;

  C := CensusTry(TColorBox, 'TColorBox');
  if C <> nil then TColorBox(C).Selected := clNavy;

  C := CensusTry(TColorListBox, 'TColorListBox', 84);
  if C <> nil then TColorListBox(C).Selected := clTeal;

  PC := TPageControl(CensusTry(TPageControl, 'TPageControl', 84));
  if PC <> nil then
  begin
    T1 := TTabSheet.Create(PC);
    T1.PageControl := PC;
    T1.Caption := '页 1';
    T2 := TTabSheet.Create(PC);
    T2.PageControl := PC;
    T2.Caption := '页 2';
  end;

  { ---- row 2: leftovers ---- }
  C := CensusTry(THeaderControl, 'THeaderControl', 36);
  if C <> nil then
  begin
    Sec := THeaderControl(C).Sections.Add;
    Sec.Text := '列 A';
    Sec.Width := 60;
    Sec := THeaderControl(C).Sections.Add;
    Sec.Text := '列 B';
    Sec.Width := 80;
  end;

  C := CensusTry(TLabel, 'TLabel');
  if C <> nil then
  begin
    TLabel(C).Caption := '透明标签 TLabel';
    TLabel(C).Font.Size := 10;
  end;

  C := CensusTry(TPanel, 'TPanel');
  if C <> nil then TPanel(C).Caption := 'TPanel';

  { A calendar needs seven day rows plus the month header: at 84 px the rows
    were compressed onto each other.  It is the last cell of the row, so the
    two empty columns to its right are borrowed to give it a usable size. }
  C := CensusTry(TCalendar, 'TCalendar', 160);
  if C <> nil then TCalendar(C).SetBounds(FCensusCell.Left, FCensusCell.Top,
    340, 160);

  { Summary line: the number of cells that had to be written off.  It sits
    below the nested page control, so it stays visible on all three pages
    and counts the census as a whole, not one sub-page. }
  Bar.Caption := Format('控件总览：%d 个控件，失败 %d 个' +
    '（失败项在 stderr 以 CENSUS-FAIL 记录）', [FCensusTotal, FCensusFailed]);
  Bar.Font.Size := 9;
  CensusPages.ActivePageIndex := 0;
  WriteLn(StdErr, 'CENSUS total=', FCensusTotal, ' failed=', FCensusFailed);
end;

procedure TDemoForm.CalChange(Sender: TObject);
begin
  SetStatus('日期：' + FCal.Date);
end;

procedure TDemoForm.OpenFileClick(Sender: TObject);
var
  D: TOpenDialog;
begin
  D := TOpenDialog.Create(Self);
  try
    D.Filter := '所有文件|*.*';
    if D.Execute then
      FExtStatus.Caption := '已选择：' + D.FileName
    else
      FExtStatus.Caption := '打开对话框返回 False（未实现或已取消）';
  finally
    D.Free;
  end;
end;

procedure TDemoForm.SaveFileClick(Sender: TObject);
var
  D: TSaveDialog;
begin
  D := TSaveDialog.Create(Self);
  try
    D.Filter := '文本文件|*.txt';
    if D.Execute then
      FExtStatus.Caption := '保存到：' + D.FileName
    else
      FExtStatus.Caption := '保存对话框返回 False（未实现或已取消）';
  finally
    D.Free;
  end;
end;

procedure TDemoForm.ColorDlgClick(Sender: TObject);
var
  D: TColorDialog;
begin
  D := TColorDialog.Create(Self);
  try
    if D.Execute then
    begin
      PageExt.Color := D.Color;
      FExtStatus.Caption := Format('颜色：$%.6x', [D.Color]);
    end
    else
      FExtStatus.Caption := '颜色对话框返回 False（未实现或已取消）';
  finally
    D.Free;
  end;
end;

procedure TDemoForm.FontDlgClick(Sender: TObject);
var
  D: TFontDialog;
begin
  D := TFontDialog.Create(Self);
  try
    if D.Execute then
    begin
      FExtStatus.Font.Assign(D.Font);
      FExtStatus.Caption := Format('字体：%s %d', [D.Font.Name, D.Font.Size]);
    end
    else
      FExtStatus.Caption := '字体对话框返回 False（未实现或已取消）';
  finally
    D.Free;
  end;
end;

procedure TDemoForm.TaskDlgClick(Sender: TObject);
var
  D: TTaskDialog;
begin
  D := TTaskDialog.Create(Self);
  try
    D.Caption := '任务对话框';
    D.Title := '备份完成';
    D.Text := '已归档 128 条采样记录。';
    D.CommonButtons := [tcbOk, tcbCancel];
    if D.Execute then
      FExtStatus.Caption := '任务对话框：确定'
    else
      FExtStatus.Caption := '任务对话框：取消或未实现';
  finally
    D.Free;
  end;
end;

procedure TDemoForm.HintClick(Sender: TObject);
var
  H: THintWindow;
  R: TRect;
  S: string;
begin
  { Drive THintWindow directly: Application.ActivateHint needs a control
    under the mouse, which a keyboard-only session cannot produce, so it
    would only ever report "nothing to show". }
  S := '悬浮提示：THintWindow 自绘窗口';
  H := THintWindow.Create(Self);
  R := H.CalcHintRect(420, S, nil);
  OffsetRect(R, 660, 430);
  H.ActivateHint(R, S);
  FExtStatus.Caption := '已创建 THintWindow 并显示提示';
end;

{ ------------------------------------------------------------------ }
{ status / log                                                        }
{ ------------------------------------------------------------------ }
procedure TDemoForm.Log(const AMessage: string);
begin
  if FMemo <> nil then
  begin
    FMemo.Lines.Add(FormatDateTime('hh:nn:ss', Now) + ' ' + AMessage);
    if FMemo.Lines.Count > 400 then
      FMemo.Lines.Delete(0);
  end;
  if FScadaLog <> nil then
  begin
    FScadaLog.Lines.Add(FormatDateTime('hh:nn:ss', Now) + ' ' + AMessage);
    if FScadaLog.Lines.Count > 200 then
      FScadaLog.Lines.Delete(0);
  end;
end;

procedure TDemoForm.SetStatus(const AMessage: string);
begin
  if StatusMsg <> nil then
    StatusMsg.Caption := ' ' + AMessage;
end;

procedure TDemoForm.ShowPage(AIndex: Integer);
begin
  if (AIndex >= 0) and (AIndex < Pages.PageCount) then
    Pages.ActivePageIndex := AIndex;
end;

{ ------------------------------------------------------------------ }
{ page 1 handlers                                                     }
{ ------------------------------------------------------------------ }

procedure TDemoForm.ButtonClick(Sender: TObject);
begin
  Inc(FClickCount);
  SetStatus('按钮点击次数：' + IntToStr(FClickCount));
  Log('按钮点击，共 ' + IntToStr(FClickCount) + ' 次');
  FProgress.Position := FClickCount mod 101;
end;

procedure TDemoForm.ShowMessageClick(Sender: TObject);
begin
  ShowMessage('编辑框内容：' + FEdit.Text);
  Log('已显示消息对话框');
end;

procedure TDemoForm.MessageDlgClick(Sender: TObject);
var
  R: TModalResult;
begin
  R := MessageDlg('验证 MessageDlg',
    '这是一个 MessageDlg 测试。' + LineEnding + '请选择“是”或“否”。',
    mtConfirmation, [mbYes, mbNo], 0);
  FExtStatus.Caption := 'MessageDlg 返回：' + IntToStr(Ord(R));
  Log('MessageDlg 返回：' + IntToStr(Ord(R)));
end;

procedure TDemoForm.InputBoxClick(Sender: TObject);
var
  V: string;
begin
  V := InputBox('验证 InputBox', '请输入内容：', FEdit.Text);
  FExtStatus.Caption := 'InputBox 返回：' + V;
  Log('InputBox 返回：' + V);
end;

procedure TDemoForm.CopyClick(Sender: TObject);
begin
  Clipboard.AsText := FEdit.Text;
  SetStatus('已复制到剪贴板：' + FEdit.Text);
  Log('剪贴板复制成功');
end;

procedure TDemoForm.PasteClick(Sender: TObject);
begin
  FEdit.Text := Clipboard.AsText;
  SetStatus('已从剪贴板粘贴');
  Log('剪贴板粘贴成功');
end;

procedure TDemoForm.ClearClick(Sender: TObject);
begin
  FEdit.Text := '';
  FEdit.SetFocus;
  SetStatus('编辑框已清空');
  Log('编辑框已清空');
end;

procedure TDemoForm.ListClick(Sender: TObject);
begin
  if FList.ItemIndex >= 0 then
  begin
    SetStatus('列表选择：' + FList.Items[FList.ItemIndex]);
    Log('列表选择：' + FList.Items[FList.ItemIndex]);
  end;
end;

procedure TDemoForm.ComboChange(Sender: TObject);
begin
  SetStatus('下拉框内容：' + FCombo.Text);
  Log('下拉框变化：' + FCombo.Text);
end;

procedure TDemoForm.CheckChange(Sender: TObject);
begin
  if FCheck.Checked then
    Log('复选框：启用中文输入（Ctrl+Space 切换中英文）')
  else
    Log('复选框：关闭中文输入');
end;

procedure TDemoForm.RadioClick(Sender: TObject);
begin
  if FRadio1.Checked then
    SetStatus('输入方式：内置 IME')
  else
    SetStatus('输入方式：剪贴板');
end;

procedure TDemoForm.EditChange(Sender: TObject);
begin
  SetStatus('当前文本：' + FEdit.Text);
end;

{ ------------------------------------------------------------------ }
{ page 2 -- industrial panel                                          }
{ ------------------------------------------------------------------ }

procedure TDemoForm.StartClick(Sender: TObject);
begin
  FCollecting := True;
  SetStatus('采集已启动');
  Log('采集启动');
end;

procedure TDemoForm.StopClick(Sender: TObject);
begin
  FCollecting := False;
  FHasAlarm := False;
  SetStatus('采集已停止');
  Log('采集停止');
end;

procedure TDemoForm.CycleChange(Sender: TObject);
const
  ms: array[0..2] of Integer = (500, 1000, 2000);
begin
  if (FCycleCombo.ItemIndex >= 0) and (FCycleCombo.ItemIndex <= 2) then
  begin
    FTimer.Interval := ms[FCycleCombo.ItemIndex];
    Log('采集周期：' + FCycleCombo.Text);
  end;
end;

procedure TDemoForm.UpdateScadaLabels;
begin
  FLblTemp.Caption := Format('温度 %.1f C （量程 0-120）', [FTemp]);
  FLblPress.Caption := Format('压力 %.3f MPa （量程 0-1.6）', [FPress]);
  FLblFlow.Caption := Format('流量 %.0f m3/h （量程 0-500）', [FFlow]);
  FLblTemp.Font.Color := clBlack;
  FLblPress.Font.Color := clBlack;
  FLblFlow.Font.Color := clBlack;
  if FTemp > AlarmTemp then FLblTemp.Font.Color := clRed;
  if FPress > AlarmPress then FLblPress.Font.Color := clRed;
  if FFlow > AlarmFlow then FLblFlow.Font.Color := clRed;
end;

procedure TDemoForm.InvalidateScada;
begin
  if FTempGauge <> nil then FTempGauge.Invalidate;
  if FPressGauge <> nil then FPressGauge.Invalidate;
  if FFlowGauge <> nil then FFlowGauge.Invalidate;
  if FLedRun <> nil then FLedRun.Invalidate;
  if FLedAlarm <> nil then FLedAlarm.Invalidate;
  if FLedComm <> nil then FLedComm.Invalidate;
  if FLedFault <> nil then FLedFault.Invalidate;
end;

procedure TDemoForm.SampleOnce;
var
  T: Double;
begin
  T := FTick * 0.5;
  FTemp := 62 + 24 * Sin(T / 7.0) + Random * 1.5;
  if FTemp < 0 then FTemp := 0;
  FPress := 0.65 + 0.62 * Sin(T / 11.0 + 0.8) + Random * 0.02;
  if FPress < 0 then FPress := 0;
  FFlow := 230 + 195 * Sin(T / 13.0 + 1.6) + Random * 12;
  if FFlow < 0 then FFlow := 0;
  Inc(FTick);

  if (FTemp > AlarmTemp) and (FTick - FLastAlarmTick > 4) then
  begin
    FLastAlarmTick := FTick;
    FAlarmList.Items.Insert(0, FormatDateTime('hh:nn:ss', Now) +
      Format(' 温度高高限报警：%.1f C', [FTemp]));
    Log(Format('报警：温度 %.1f 超过 %.0f C', [FTemp, AlarmTemp]));
    FHasAlarm := True;
  end;
  if (FPress > AlarmPress) and (FTick - FLastAlarmTick > 4) then
  begin
    FLastAlarmTick := FTick;
    FAlarmList.Items.Insert(0, FormatDateTime('hh:nn:ss', Now) +
      Format(' 压力高高限报警：%.3f MPa', [FPress]));
    Log(Format('报警：压力 %.3f 超过 %.2f MPa', [FPress, AlarmPress]));
    FHasAlarm := True;
  end;
  while FAlarmList.Items.Count > 100 do
    FAlarmList.Items.Delete(FAlarmList.Items.Count - 1);

  if FTrendCount < Length(FTrendData) then
    Inc(FTrendCount)
  else
    Move(FTrendData[1], FTrendData[0],
      (Length(FTrendData) - 1) * SizeOf(Double));
  FTrendData[FTrendCount - 1] := FTemp;

  if FDB.IsOpen and (FTick - FLastArchiveTick >= 10) then
  begin
    FLastArchiveTick := FTick;
    ArchiveSample;
  end;
end;

procedure TDemoForm.ArchiveSample;
var
  SQL: string;
begin
  if not FDB.IsOpen then Exit;
  SQL := Format('INSERT INTO taglog(tag,value,note,ts) VALUES(''%s'',%.2f,''%s'',''%s'')',
    ['TIC-101', FTemp, '温度归档 压力=' + FormatFloat('0.000', FPress),
     FormatDateTime('yyyy-mm-dd hh:nn:ss', Now)]);
  if not FDB.Exec(SQL) then
    if FDbStatus <> nil then
      FDbStatus.Caption := '写入失败：' + FDB.LastError;
end;

procedure TDemoForm.GaugePaint(Sender: TObject);
var
  B: TPaintBox;
begin
  B := TPaintBox(Sender);
  if B = FTempGauge then
    DrawGauge(B.Canvas, 0, 0, B.Width, B.Height,
      FTemp, 0, 120, 'C', AccentOf(FTemp > AlarmTemp, clSteel))
  else if B = FPressGauge then
    DrawGauge(B.Canvas, 0, 0, B.Width, B.Height,
      FPress, 0, 1.6, 'MPa', AccentOf(FPress > AlarmPress, TColor($00A05000)))
  else if B = FFlowGauge then
    DrawGauge(B.Canvas, 0, 0, B.Width, B.Height,
      FFlow, 0, 500, 'm3/h', AccentOf(FFlow > AlarmFlow, TColor($000080C0)));
end;

procedure TDemoForm.LedPaint(Sender: TObject);
var
  B: TPaintBox;
begin
  B := TPaintBox(Sender);
  if B = FLedRun then
    DrawLed(B.Canvas, 0, 0, B.Width, B.Height, FCollecting,
      TColor($0000C000))
  else if B = FLedAlarm then
    DrawLed(B.Canvas, 0, 0, B.Width, B.Height, FHasAlarm and ((FTick mod 2) = 0), clRed)
  else if B = FLedComm then
    DrawLed(B.Canvas, 0, 0, B.Width, B.Height,
      FCollecting and ((FTick mod 2) = 0), TColor($00FF8000))
  else if B = FLedFault then
    DrawLed(B.Canvas, 0, 0, B.Width, B.Height, FTemp > AlarmTemp + 15,
      TColor($0000A0FF));
end;

procedure TDemoForm.TrendPaint(Sender: TObject);
begin
  DrawTrend(FTrend.Canvas, 0, 0, FTrend.Width, FTrend.Height, FTrendCount,
    FTrendData, 0, 120, '温度趋势（0-120 C，240 点滚动）');
end;

procedure TDemoForm.GeomPaint(Sender: TObject);
begin
  DrawShapes(FGeom.Canvas, 0, 0, FGeom.Width, FGeom.Height);
end;

{ Automated verification hook: DRDEMO_ACTION opens a dialog (or fires an
  action) once the form is up, so a headless capture can photograph it
  without synthesising pointer events. }
procedure TDemoForm.RunScriptedAction;
var
  A: string;
begin
  A := LowerCase(GetEnvironmentVariable('DRDEMO_ACTION'));
  if A = '' then Exit;
  if A = 'open' then OpenFileClick(nil)
  else if A = 'save' then SaveFileClick(nil)
  else if A = 'color' then ColorDlgClick(nil)
  else if A = 'font' then FontDlgClick(nil)
  else if A = 'hint' then HintClick(nil)
  else if A = 'task' then TaskDlgClick(nil);
end;

procedure TDemoForm.TimerTick(Sender: TObject);
begin
  if not FFocusedOnce then
  begin
    FFocusedOnce := True;
    try
      FEdit.SetFocus;
    except
      { the form may still be without a handle on the very first tick }
    end;
    RunScriptedAction;
  end;
  if FCollecting then
    SampleOnce;
  UpdateScadaLabels;
  StatusLive.Caption := Format('采集 %d 点   T=%.1f C   P=%.3f MPa   F=%.0f m3/h   ',
    [FTrendCount, FTemp, FPress, FFlow]);
  InvalidateScada;
  if not FTrendPaused then
  begin
    if FTrend <> nil then FTrend.Invalidate;
    if FGeom <> nil then FGeom.Invalidate;
  end;
end;

{ ------------------------------------------------------------------ }
{ page 3 -- SQLite                                                    }
{ ------------------------------------------------------------------ }

procedure TDemoForm.OpenDatabase;
begin
  try
    FDB := TDRDB.Create;
    FDbPath := ExtractFilePath(ExpandFileName(ParamStr(0))) + 'drmkms_demo.db';
    if not FDB.Open(FDbPath) then
    begin
      WriteLn(StdErr, 'SQLite 不可用: ', FDB.LastError);
      if FDbStatus <> nil then
        FDbStatus.Caption := 'SQLite 不可用：' + FDB.LastError;
      Log('SQLite 打开失败：' + FDB.LastError);
      Exit;
    end;
    FDB.Exec('CREATE TABLE IF NOT EXISTS taglog(' +
      'id INTEGER PRIMARY KEY AUTOINCREMENT, tag TEXT, value REAL, ' +
      'note TEXT, ts TEXT)');
    if FDbStatus <> nil then
      FDbStatus.Caption := '数据库：' + FDbPath;
    WriteLn(StdErr, 'SQLite 已打开: ', FDbPath);
    Log('SQLite 已打开：' + FDbPath);
    RefreshDb;
  except
    on E: Exception do
    begin
      if FDbStatus <> nil then
        FDbStatus.Caption := 'SQLite 初始化异常：' + E.Message;
      Log('SQLite 异常：' + E.Message);
    end;
  end;
end;

function TDemoForm.DbQuoted(const S: string): string;
begin
  Result := StringReplace(S, '''', '''''', [rfReplaceAll]);
end;

procedure TDemoForm.RefreshDb(const AFilter: string);
var
  N: Integer;
  SQL: string;
begin
  if (FDB = nil) or (not FDB.IsOpen) or (FDbList = nil) then Exit;
  SQL := 'SELECT id, tag, value, note, ts FROM taglog';
  if AFilter <> '' then
    SQL := SQL + ' WHERE tag LIKE ''%' + DbQuoted(AFilter) + '%''';
  SQL := SQL + ' ORDER BY id DESC LIMIT 300';
  FDbList.Items.BeginUpdate;
  try
    FDbList.Items.Clear;
    N := FDB.Query(SQL, FDbList.Items);
  finally
    FDbList.Items.EndUpdate;
  end;
  if N < 0 then
  begin
    if FDbStatus <> nil then FDbStatus.Caption := '查询失败：' + FDB.LastError;
    Exit;
  end;
  if FDbStatus <> nil then
    FDbStatus.Caption := Format('数据库：%s   （%d 条记录）', [FDbPath, N]);
end;

function TDemoForm.DbRowField(const ARow: string; AIndex: Integer): string;
var
  Rest: string;
  P, I: Integer;
begin
  { Row layout from TDRDB.Query: 'id | tag | value | note | ts'.  Walk past
    AIndex separators, then hand back the text up to the next one -- the
    former version returned the whole remainder, so field 1 came out as
    'TIC-101 | 62.5 | demo record | ...'. }
  Rest := ARow;
  for I := 0 to AIndex - 1 do
  begin
    P := Pos(' | ', Rest);
    if P = 0 then Exit('');
    Rest := Copy(Rest, P + 3, MaxInt);
  end;
  P := Pos(' | ', Rest);
  if P > 0 then
    Result := Trim(Copy(Rest, 1, P - 1))
  else
    Result := Trim(Rest);
end;

procedure TDemoForm.DbClearFields;
begin
  FDbTag.Text := '';
  FDbValue.Text := '';
  FDbNote.Text := '';
  FSelectedID := 0;
end;

procedure TDemoForm.DbInsertClick(Sender: TObject);
var
  SQL: string;
  V: Double;
begin
  if not FDB.IsOpen then Exit;
  if Trim(FDbTag.Text) = '' then
  begin
    SetStatus('请先填写位号');
    Exit;
  end;
  V := StrToFloatDef(FDbValue.Text, 0);
  SQL := Format('INSERT INTO taglog(tag,value,note,ts) VALUES(''%s'',%.3f,''%s'',''%s'')',
    [DbQuoted(Trim(FDbTag.Text)), V, DbQuoted(FDbNote.Text),
     FormatDateTime('yyyy-mm-dd hh:nn:ss', Now)]);
  if FDB.Exec(SQL) then
  begin
    SetStatus('已新增记录，ID=' + IntToStr(FDB.LastInsertID));
    Log('SQLite 新增：' + Trim(FDbTag.Text) + ' = ' + FDbValue.Text);
    RefreshDb;
  end
  else
    SetStatus('新增失败：' + FDB.LastError);
end;

procedure TDemoForm.DbUpdateClick(Sender: TObject);
var
  SQL: string;
  V: Double;
begin
  if not FDB.IsOpen then Exit;
  if FSelectedID <= 0 then
  begin
    SetStatus('请先在列表中选中一条记录');
    Exit;
  end;
  V := StrToFloatDef(FDbValue.Text, 0);
  SQL := Format('UPDATE taglog SET tag=''%s'', value=%.3f, note=''%s'' WHERE id=%d',
    [DbQuoted(Trim(FDbTag.Text)), V, DbQuoted(FDbNote.Text), FSelectedID]);
  if FDB.Exec(SQL) then
  begin
    SetStatus('已更新记录 ID=' + IntToStr(FSelectedID));
    Log('SQLite 更新 ID=' + IntToStr(FSelectedID));
    RefreshDb;
  end
  else
    SetStatus('更新失败：' + FDB.LastError);
end;

procedure TDemoForm.DbDeleteClick(Sender: TObject);
begin
  if not FDB.IsOpen then Exit;
  if FSelectedID <= 0 then
  begin
    SetStatus('请先在列表中选中一条记录');
    Exit;
  end;
  if not FDB.Exec(Format('DELETE FROM taglog WHERE id=%d', [FSelectedID])) then
  begin
    SetStatus('删除失败：' + FDB.LastError);
    Exit;
  end;
  Log('SQLite 删除 ID=' + IntToStr(FSelectedID));
  SetStatus('已删除记录 ID=' + IntToStr(FSelectedID));
  DbClearFields;
  RefreshDb;
end;

procedure TDemoForm.DbRefreshClick(Sender: TObject);
begin
  RefreshDb(Trim(FDbTag.Text));
  SetStatus('已刷新列表');
end;

procedure TDemoForm.DbClearClick(Sender: TObject);
begin
  if not FDB.IsOpen then Exit;
  if not FDB.Exec('DELETE FROM taglog') then
  begin
    SetStatus('清空失败：' + FDB.LastError);
    Exit;
  end;
  FDB.Exec('DELETE FROM sqlite_sequence WHERE name=''taglog''');
  DbClearFields;
  RefreshDb;
  Log('SQLite 表已清空');
  SetStatus('表已清空');
end;

procedure TDemoForm.DbSelectClick(Sender: TObject);
var
  Row: string;
begin
  if FDbList.ItemIndex < 0 then Exit;
  Row := FDbList.Items[FDbList.ItemIndex];
  FSelectedID := StrToIntDef(DbRowField(Row, 0), 0);
  FDbTag.Text := DbRowField(Row, 1);
  FDbValue.Text := DbRowField(Row, 2);
  FDbNote.Text := DbRowField(Row, 3);
  SetStatus(Format('已选中 ID=%d（%s）', [FSelectedID, DbRowField(Row, 4)]));
end;

procedure TDemoForm.DbArchiveClick(Sender: TObject);
begin
  ArchiveSample;
  RefreshDb;
  SetStatus('已归档一条采样记录');
  Log('手动归档采样：温度 ' + FormatFloat('0.0', FTemp));
end;

{ ------------------------------------------------------------------ }
{ page 4 -- drawing                                                   }
{ ------------------------------------------------------------------ }

procedure TDemoForm.TrendPauseClick(Sender: TObject);
begin
  FTrendPaused := not FTrendPaused;
  if FTrendPaused then
    SetStatus('绘图已暂停')
  else
    SetStatus('绘图已继续');
end;

procedure TDemoForm.TrendRandomClick(Sender: TObject);
var
  I: Integer;
begin
  for I := 0 to Length(FTrendData) - 1 do
    FTrendData[I] := 20 + Random * 95;
  FTrendCount := Length(FTrendData);
  if FTrend <> nil then FTrend.Invalidate;
  SetStatus('趋势数据已随机重置');
end;

{ ------------------------------------------------------------------ }
{ menu handlers                                                       }
{ ------------------------------------------------------------------ }

procedure TDemoForm.MenuPageClick(Sender: TObject);
begin
  if Sender is TMenuItem then
    ShowPage(TMenuItem(Sender).Tag);
end;

procedure TDemoForm.MenuDbRefreshClick(Sender: TObject);
begin
  RefreshDb;
  ShowPage(2);
end;

procedure TDemoForm.MenuDbClearClick(Sender: TObject);
begin
  DbClearClick(nil);
end;

procedure TDemoForm.MenuDbArchiveClick(Sender: TObject);
begin
  DbArchiveClick(nil);
end;

procedure TDemoForm.AboutClick(Sender: TObject);
begin
  ShowMessage('DRM/KMS LCL 综合演示' + LineEnding +
    '裸 DRM/KMS ioctl + customdrawn 自绘' + LineEnding +
    '含主菜单、工控面板、SQLite 增删改查与画图' + LineEnding +
    'Ctrl+Space 中英文，Ctrl+Shift 拼音/五笔');
end;

procedure TDemoForm.ExitClick(Sender: TObject);
begin
  Close;
end;

end.
