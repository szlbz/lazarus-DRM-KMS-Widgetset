{ Local modifications by Qiufeng, DRM/KMS Widgetset Maintainer (QQ: 315795176),
  2026-12-01. Upstream original copyright stays with its respective authors.
  See docs/04-Source-Provenance-and-Acknowledgment.md. }
{
 *****************************************************************************
 *                          CustomDrawnWSExtCtrls.pas                        *
 *                              ---------------                              * 
 *                                                                           *
 *                                                                           *
 *****************************************************************************

 *****************************************************************************
  This file is part of the Lazarus Component Library (LCL)

  See the file COPYING.modifiedLGPL.txt, included in this distribution,
  for details about the license.
 *****************************************************************************
}
unit CustomDrawnWSExtCtrls;

{$mode objfpc}{$H+}

{$I customdrawndefines.inc}

interface

//{$I qtdefines.inc}

uses
  // RTL
  Types,
  // LCL
  LCLProc, LCLIntf,
  SysUtils, Classes, Controls, Graphics, Forms, ExtCtrls, LCLType,
  ImgList, InterfaceBase,
  // Widgetset
  CustomDrawnInt, WSExtCtrls, WSProc, WSLCLClasses,
  customdrawncontrols, customdrawnwscontrols, customdrawnproc,
  customdrawnwsstdctrls;

type
  { TCDWSPage }

  TCDWSPage = class(TWSPage)
  published
  end;

  { TCDWSNotebook }

  TCDWSNotebook = class(TWSNotebook)
  published
  end;

  { TCDWSCustomShape }

  TCDWSCustomShape = class(TWSCustomShape)
  published
  end;

  { TCDWSCustomSplitter }

  TCDWSCustomSplitter = class(TWSCustomSplitter)
  published
  end;

  { TCDWSSplitter }

  TCDWSSplitter = class(TWSSplitter)
  published
  end;

  { TCDWSPaintBox }

  TCDWSPaintBox = class(TWSPaintBox)
  published
  end;

  { TCDWSCustomImage }

  TCDWSCustomImage = class(TWSCustomImage)
  published
  end;

  { TCDWSImage }

  TCDWSImage = class(TWSImage)
  published
  end;

  { TCDWSBevel }

  TCDWSBevel = class(TWSBevel)
  published
  end;

  { TCDWSCustomRadioGroup }

  TCDWSCustomRadioGroup = class(TCDWSCustomGroupBox)
  published
    { TCustomRadioGroup is a pure-LCL composite (it inherits from
      TCustomGroupBox and creates TRadioButton children itself), but it still
      needs a TCDWinControl handle: without one the control never enters the
      customdrawn render tree, so its frame, caption and background are never
      painted -- only its radio buttons, which own separate handles, show up.
      Inheriting TCDWSCustomGroupBox supplies that handle; CreateHandle also
      puts the caption band on the first item's BorderSpacing.Top, which is
      what ChildSizing actually honours. }
    class function CreateHandle(const AWinControl: TWinControl;
      const AParams: TCreateParams): TLCLHandle; override;
  end;

  { TCDWSRadioGroup }

  TCDWSRadioGroup = class(TWSRadioGroup)
  published
  end;

  { TCDWSCustomCheckGroup }

  TCDWSCustomCheckGroup = class(TCDWSCustomGroupBox)
  published
    { Same reason as TCDWSCustomRadioGroup: TWSWinControl.CreateHandle
      returns 0, so an unhandled TCheckGroup has no frame/background.
      Inherited from TCDWSCustomGroupBox for the handle; CreateHandle also
      puts the caption band on the first item's BorderSpacing.Top. }
    class function CreateHandle(const AWinControl: TWinControl;
      const AParams: TCreateParams): TLCLHandle; override;
  end;

  { TCDWSCheckGroup }

  TCDWSCheckGroup = class(TWSCheckGroup)
  published
  end;

  { TCDWSCustomLabeledEdit }

  TCDWSCustomLabeledEdit = class(TWSCustomLabeledEdit)
  published
  end;

  { TCDWSLabeledEdit }

  TCDWSLabeledEdit = class(TWSLabeledEdit)
  published
  end;

  { TCDWSCustomPanel }

  TCDWSCustomPanel = class(TWSCustomPanel)
  // TPanel draws itself, so there is no need to inject a sub-control
  published
    class function CreateHandle(const AWinControl: TWinControl;
          const AParams: TCreateParams): TLCLHandle; override;
  end;

  { TCDWSPanel }

  TCDWSPanel = class(TWSPanel)
  published
  end;

  { TCDWSCustomTrayIcon }

  TCDWSCustomTrayIcon = class(TWSCustomTrayIcon)
  published
    class function Hide(const ATrayIcon: TCustomTrayIcon): Boolean; override;
    class function Show(const ATrayIcon: TCustomTrayIcon): Boolean; override;
    class procedure InternalUpdate(const ATrayIcon: TCustomTrayIcon); override;
    class function ShowBalloonHint(const ATrayIcon: TCustomTrayIcon): Boolean; override;
    class function GetPosition(const ATrayIcon: TCustomTrayIcon): TPoint; override;
  end;

implementation

{ TCDWSCustomRadioGroup and TCDWSCustomCheckGroup: their CreateHandle is
  the inherited TCDWSCustomGroupBox.CreateHandle, which injects the control
  into the customdrawn render tree -- RenderWinControl recognises
  TCustomGroupBox descendants and calls DrawGroupBox for them, which paints
  the caption and the raised/sunken frame.

  ChildSizing starts at the client origin, which is under the caption, so the
  first item also gets the caption band as BorderSpacing.Top.  This shifts
  only the first row: the control keeps the exact Height the application set,
  and two rows still fit in a 72 px group. }
class function TCDWSCustomRadioGroup.CreateHandle(const AWinControl: TWinControl;
  const AParams: TCreateParams): TLCLHandle;
begin
  Result := inherited CreateHandle(AWinControl, AParams);
  if (AWinControl is TCustomRadioGroup) and (AWinControl.ControlCount > 0) then
    AWinControl.Controls[0].BorderSpacing.Top := GroupCaptionInset(AWinControl);
end;

class function TCDWSCustomCheckGroup.CreateHandle(const AWinControl: TWinControl;
  const AParams: TCreateParams): TLCLHandle;
begin
  Result := inherited CreateHandle(AWinControl, AParams);
  if (AWinControl is TCustomCheckGroup) and (AWinControl.ControlCount > 0) then
    AWinControl.Controls[0].BorderSpacing.Top := GroupCaptionInset(AWinControl);
end;

{ TCDWSCustomPanel }

{------------------------------------------------------------------------------
  Method: TCDWSCustomPanel.CreateHandle
  Params:  None
  Returns: Nothing

  Allocates memory and resources for the control and shows it
 ------------------------------------------------------------------------------}
class function TCDWSCustomPanel.CreateHandle(const AWinControl: TWinControl;
  const AParams: TCreateParams): TLCLHandle;
var
  lCDWinControl: TCDWinControl;
begin
  Result := TCDWSWinControl.CreateHandle(AWinControl, AParams);
  lCDWinControl := TCDWinControl(Result);
end;

{ TCDWSCustomTrayIcon }

{$I customdrawntrayicon_drmkms.inc}

end.
