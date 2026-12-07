{ Local modifications by Qiufeng, DRM/KMS Widgetset Maintainer (QQ: 315795176),
  2026-12-01. Upstream original copyright stays with its respective authors.
  See docs/04-Source-Provenance-and-Acknowledgment.md. }
{ This unit was automatically created by update_allunits }

{ This directory is only on the unit/include path when LCL is being built for
  the drmkms widgetset, so the backend selector macro is implied by being
  here. Defining it locally means lazbuild / the IDE can build the LCL package
  without passing -dCD_DRMKMS on the command line. }
{$IFNDEF CD_DRMKMS}
  {$DEFINE CD_DRMKMS}
{$ENDIF}

unit AllLCLIntfUnits;
{$HINTS OFF}
interface
uses
  interfaces,
  customdrawnwscontrols,
  customdrawnwsfactory,
  customdrawnint,
  customdrawnwsforms;
implementation
end.
