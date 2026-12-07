{ Local modifications by Qiufeng, DRM/KMS Widgetset Maintainer (QQ: 315795176),
  2026-12-01. Upstream original copyright stays with its respective authors.
  See docs/04-Source-Provenance-and-Acknowledgment.md. }

{ This copy of customdrawndefines.inc belongs to the drmkms interface
  directory.  The DRM/KMS backend is the only one compiled from here, so the
  backend is pinned unconditionally and the other backends' selection logic,
  default options and X11/Android switches are gone.  Every unit in this
  directory therefore takes the CD_DRMKMS branches regardless of the entry
  point (demo project, LCL package or make). }
{$DEFINE CD_DRMKMS}

// ==================
// Debug options
// ==================
{.$define VerboseCDPaintProfiler}
{.$define CD_Debug_TTF}
{.$define VerboseCDDrawing}
{.$define VerboseCDBitmap}
{.$define VerboseCDForms}
{.$define VerboseCDEvents}
{.$define VerboseCDAccessibility}
{.$define VerboseCDClipboard}
{.$define VerboseCDFocus}
{.$define VerboseCDKeyInput}
{.$define VerboseCDInjectedControlNames}
