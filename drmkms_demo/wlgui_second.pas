{ Secondary form for the DRM/KMS window-management demo.

  Created on demand from the "扩展控件" page of the综合 demo.  It exercises
  Show / Hide / Close / minimise / maximise and dragging against the desktop
  edges, so the widgetset's window bookkeeping can be checked interactively. }
unit wlgui_second;

{$mode objfpc}{$H+}
{$codepage utf8}

interface

uses
  Classes, SysUtils, Forms, Controls, StdCtrls, ExtCtrls, Graphics;

type
  { TSecondForm }
  TSecondForm = class(TForm)
  private
    LblInfo: TLabel;
    LblState: TLabel;
    BtnHide: TButton;
    BtnClose: TButton;
    BtnMin: TButton;
    BtnMax: TButton;
    BtnEdgeLeft: TButton;
    BtnReset: TButton;
    Memo1: TMemo;
    procedure HideClick(Sender: TObject);
    procedure CloseClick(Sender: TObject);
    procedure MinClick(Sender: TObject);
    procedure MaxClick(Sender: TObject);
    procedure EdgeLeftClick(Sender: TObject);
    procedure ResetClick(Sender: TObject);
    procedure FormClose(Sender: TObject; var CloseAction: TCloseAction);
  public
    constructor Create(AOwner: TComponent); override;
  end;

var
  SecondForm: TSecondForm;

implementation

constructor TSecondForm.Create(AOwner: TComponent);
begin
  inherited Create(AOwner);
  Caption := 'Form2 - 多窗体演示';
  Position := poDesigned;
  Left := 360;
  Top := 120;
  Width := 520;
  Height := 380;
  BorderStyle := bsSizeable;

  LblInfo := TLabel.Create(Self);
  LblInfo.Parent := Self;
  LblInfo.Left := 16;
  LblInfo.Top := 14;
  LblInfo.Caption := '窗口二：测试 Show / Hide / Close / 最小化 / 越界';

  LblState := TLabel.Create(Self);
  LblState.Parent := Self;
  LblState.Left := 16;
  LblState.Top := 40;
  LblState.Caption := '用下面的按钮改变本窗口状态';

  BtnHide := TButton.Create(Self);
  BtnHide.Parent := Self;
  BtnHide.Left := 16;
  BtnHide.Top := 72;
  BtnHide.Width := 90;
  BtnHide.Height := 30;
  BtnHide.Caption := 'Hide';
  BtnHide.OnClick := @HideClick;

  BtnClose := TButton.Create(Self);
  BtnClose.Parent := Self;
  BtnClose.Left := 112;
  BtnClose.Top := 72;
  BtnClose.Width := 90;
  BtnClose.Height := 30;
  BtnClose.Caption := 'Close';
  BtnClose.OnClick := @CloseClick;

  BtnMin := TButton.Create(Self);
  BtnMin.Parent := Self;
  BtnMin.Left := 208;
  BtnMin.Top := 72;
  BtnMin.Width := 90;
  BtnMin.Height := 30;
  BtnMin.Caption := '最小化';
  BtnMin.OnClick := @MinClick;

  BtnMax := TButton.Create(Self);
  BtnMax.Parent := Self;
  BtnMax.Left := 304;
  BtnMax.Top := 72;
  BtnMax.Width := 90;
  BtnMax.Height := 30;
  BtnMax.Caption := '最大化/还原';
  BtnMax.OnClick := @MaxClick;

  BtnEdgeLeft := TButton.Create(Self);
  BtnEdgeLeft.Parent := Self;
  BtnEdgeLeft.Left := 16;
  BtnEdgeLeft.Top := 112;
  BtnEdgeLeft.Width := 150;
  BtnEdgeLeft.Height := 30;
  BtnEdgeLeft.Caption := '移到左边越界';
  BtnEdgeLeft.OnClick := @EdgeLeftClick;

  BtnReset := TButton.Create(Self);
  BtnReset.Parent := Self;
  BtnReset.Left := 176;
  BtnReset.Top := 112;
  BtnReset.Width := 130;
  BtnReset.Height := 30;
  BtnReset.Caption := '复位位置';
  BtnReset.OnClick := @ResetClick;

  Memo1 := TMemo.Create(Self);
  Memo1.Parent := Self;
  Memo1.Left := 16;
  Memo1.Top := 152;
  Memo1.Width := 488;
  Memo1.Height := 160;
  Memo1.ScrollBars := ssBoth;
  Memo1.Lines.Add('Form2 已创建。');
  Memo1.Lines.Add('点 Hide 后应从屏幕消失，且不应出现在左下角任务栏。');
  Memo1.Lines.Add('点 Close 同理；再点主窗体的 Show 应重新出现。');
end;

procedure TSecondForm.HideClick(Sender: TObject);
begin
  Hide;
end;

procedure TSecondForm.CloseClick(Sender: TObject);
begin
  Close;
end;

procedure TSecondForm.MinClick(Sender: TObject);
begin
  WindowState := wsMinimized;
end;

procedure TSecondForm.MaxClick(Sender: TObject);
begin
  if WindowState = wsMaximized then
    WindowState := wsNormal
  else
    WindowState := wsMaximized;
end;

procedure TSecondForm.EdgeLeftClick(Sender: TObject);
begin
  Left := -160;
  Top := 90;
end;

procedure TSecondForm.ResetClick(Sender: TObject);
begin
  Left := 360;
  Top := 120;
  WindowState := wsNormal;
end;

procedure TSecondForm.FormClose(Sender: TObject; var CloseAction: TCloseAction);
begin
  { Keep the instance alive so the demo can Show it again; caHide is the
    behaviour this window-management test wants to exercise. }
  CloseAction := caHide;
end;

end.
