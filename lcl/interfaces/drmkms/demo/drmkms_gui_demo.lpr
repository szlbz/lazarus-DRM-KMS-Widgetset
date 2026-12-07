{ Local modifications by Qiufeng, DRM/KMS Widgetset Maintainer (QQ: 315795176),
  2026-12-01. Upstream original copyright stays with its respective authors.
  See docs/04-Source-Provenance-and-Acknowledgment.md. }
program drmkms_gui_demo;

{ LCL CustomDrawn demo on a bare DRM/KMS framebuffer.

  Build (cross, from the Lazarus tree).  CPU may be x86_64, aarch64,
  riscv64 or loongarch64:
    lazbuild -B -r --cpu=x86_64 --os=linux --ws=drmkms drmkms_gui_demo.lpi

  Run on a Linux VT:
    sudo ./drmkms_gui_demo-x86_64-linux
  or grant access to /dev/dri/cardN and /dev/input/event* without root. }

{$mode objfpc}{$H+}
{$codepage utf8}

uses
  {$IFDEF UNIX}{$IFDEF UseCThreads}
  cthreads,
  {$ENDIF}{$ENDIF}
  Interfaces,
  Forms,
  SysUtils, LCLProc, LCLType,
  customdrawnint,
  wlgui_main;

begin
  WriteLn(StdErr, 'drmkms demo: initialize');
  try
    Application.Initialize;
    WriteLn(StdErr, 'drmkms demo: create form');
    Application.CreateForm(TDemoForm, DemoForm);
    Application.OnException := @DemoForm.AppException;
    WriteLn(StdErr, 'drmkms demo: run');
    Application.Run;
    WriteLn(StdErr, 'drmkms demo: exited normally');
  except
    on E: Exception do
    begin
      WriteLn(StdErr, 'drmkms demo FATAL: ', E.ClassName, ': ', E.Message);
      DumpExceptionBacktrace(StdErr);
      Halt(1);
    end;
  end;
end.
