{%MainUnit customdrawnint.pas}
{ Local modifications by Qiufeng, DRM/KMS Widgetset Maintainer (QQ: 315795176),
  2026-12-01. Upstream original copyright stays with its respective authors.
  See docs/04-Source-Provenance-and-Acknowledgment.md. }
{ DRM/KMS backend winapi shims.  Font section is shared verbatim with the CustomDrawn Wayland backend; platform methods below are rewritten for a bare KMS framebuffer. }

{ Run fc-match with a format that prints the matched font file and return
  its trimmed stdout. Use fontconfig here so pattern matching follows
  fontconfig configuration, aliases and substitutions. }

function CDWLFcMatch(const Pattern: string): string;
var
  P: TProcess;
  Buf: array[0..1023] of AnsiChar;
  N: LongInt;
  S: AnsiString;
begin
  Result := '';
  P := TProcess.Create(nil);
  try
    try
      P.Executable := 'fc-match';
      P.Parameters.Add('-f');
      P.Parameters.Add('%{file}');
      P.Parameters.Add(Pattern);
      P.Options := [poWaitOnExit, poUsePipes, poStderrToOutPut];
      P.Execute;
      S := '';
      while True do
      begin
        N := P.Output.Read(Buf, SizeOf(Buf));
        if N <= 0 then Break;
        SetString(Result, PAnsiChar(@Buf[0]), N);
        S := S + Result;
      end;
      Result := Trim(S);
      if (P.ExitStatus <> 0) or (not FileExists(Result)) then
        Result := '';
    except
      Result := '';   { fc-match not on PATH or any other failure -- skip. }
    end;
  finally
    P.Free;
  end;
end;

function CDWLFindAnyFont: string;

  function FirstTtfIn(const Dir: string): string;
  var
    SR: TSearchRec;
    R, I: Integer;
    Base: string;
    SubDirs: TStringList;
  begin
    Result := '';
    Base := IncludeTrailingPathDelimiter(Dir);
    if not DirectoryExists(Base) then Exit;
    { First the plain .ttf files in this directory itself ... }
    R := FindFirst(Base + '*.ttf', faAnyFile, SR);
    if R = 0 then
    begin
      try
        Result := Base + SR.Name;
      finally
        FindClose(SR);
      end;
      Exit;
    end;
    { ... then recurse into the subdirectories in sorted order.  Users
      typically drop fonts into /usr/share/fonts/truetype/manual/ or
      another nested folder; the old one-level scan never looked inside
      and reported "no .ttf font found" although a font was installed. }
    SubDirs := TStringList.Create;
    try
      SubDirs.Sorted := True;
      R := FindFirst(Base + '*', faDirectory, SR);
      while R = 0 do
      begin
        if ((SR.Attr and faDirectory) <> 0) and
           (SR.Name <> '.') and (SR.Name <> '..') then
          SubDirs.Add(SR.Name);
        R := FindNext(SR);
      end;
    finally
      FindClose(SR);
    end;
    for I := 0 to SubDirs.Count - 1 do
    begin
      Result := FirstTtfIn(Base + SubDirs[I]);
      if Result <> '' then Break;
    end;
  end;

const
  ScanDirs: array[0..7] of string = (
    '/usr/share/fonts/truetype/dejavu',
    '/usr/share/fonts/dejavu',
    '/usr/share/fonts/truetype/liberation',
    '/usr/share/fonts/liberation',
    '/usr/share/fonts/truetype',
    '/usr/share/fonts/TTF',
    '/usr/share/fonts',
    '/usr/share/fonts/opentype'
  );
var
  C: string;
  i: Integer;
begin
  { FPC's pure-Pascal FreeType reader only opens plain .ttf -- it
    fails on .ttc (collections) and .otf (CFF). On Loongnix/mips64el
    the "sans-serif" alias resolves to NotoSansCJK-Regular.ttc, so
    the old fallback fed a .ttc to LoadFace, which raised during
    widgetset init and left a nil global WidgetSet that later caused
    a SIGBUS/SIGSEGV loop in GetCapture. Prefer an fc-match result
    only when it is really a .ttf; otherwise scan the standard font
    directories for the first .ttf file, independent of fontconfig. }
  { Use generic fontconfig aliases only. No deployment-specific font
    family (such as a merged fallback face) and no distro-specific
    family name is hard-coded here: every machine resolves the same
    aliases through its own fontconfig, and the first plain .ttf wins. }
  C := CDWLFcMatch('sans-serif:lang=zh:fontformat=TrueType');
  if (C <> '') and (LowerCase(ExtractFileExt(C)) = '.ttf') then
    Exit(C);
  C := CDWLFcMatch('sans:spacing=proportional:charset=4e00:fontformat=TrueType');
  if (C <> '') and (LowerCase(ExtractFileExt(C)) = '.ttf') then
    Exit(C);
  C := CDWLFcMatch('sans-serif:fontformat=TrueType');
  if (C <> '') and (LowerCase(ExtractFileExt(C)) = '.ttf') then
    Exit(C);
  C := CDWLFcMatch('sans:fontformat=TrueType');
  if (C <> '') and (LowerCase(ExtractFileExt(C)) = '.ttf') then
    Exit(C);
  for i := 0 to High(ScanDirs) do
  begin
    C := FirstTtfIn(ScanDirs[i]);
    if C <> '' then Exit(C);
  end;
  Result := '';
end;

var
  CDWLCachedFontPath: string = '';
  CDWLFontPathSearched: Boolean = False;
  CDWLFamilyCache: TStringList = nil;   { family name -> resolved .ttf path }
  CDWLCachedAsciiFontPath: string = '';
  CDWLAsciiFontSearched: Boolean = False;

function CDWLTtfHasAscii(const APath: string): Boolean;
var
  TestFont: TFreeTypeFont;
begin
  Result := False;
  if (APath = '') or (LowerCase(ExtractFileExt(APath)) <> '.ttf') then Exit;
  TestFont := TFreeTypeFont.Create;
  try
    try
      TestFont.Name := APath;
      TestFont.SizeInPoints := 12;
      Result := TestFont.CharIndex[Ord('0')] <> 0;
    except
      Result := False;
    end;
  finally
    TestFont.Free;
  end;
end;

{ Many modern CJK TrueType faces store ASCII glyphs only in a format-12
  (UCS-4) cmap, which FPC's pure-Pascal TTF reader cannot use -- so digits
  and Latin letters render blank while Chinese is fine. Locate a western
  face that really maps ASCII in its BMP cmap. Generic fontconfig aliases
  are tried first; if none of them yields a usable face, scan the standard
  system font directories for any .ttf with a real ASCII glyph. No font
  family or file name is hard-coded. Result is cached for the process
  lifetime. }
function CDWLFindAsciiFontPath: string;

  { Rank a face by style suffixes encoded in its file name. Lower is better.
    Only the de-facto standard style markers used by font packages are
    interpreted (Oblique/Italic/Mono/Bold/Light/Regular/Book); no specific
    font family or file name is assumed, so this stays distro-independent.
    Without this ranking a plain "first .ttf with ASCII" scan can pick e.g.
    DejaVuSansMono-Oblique.ttf on machines whose directory order happens to
    list it first, making all Latin UI text italic. }
  function StylePenalty(const AName: string): Integer;
  var
    L: string;
  begin
    L := LowerCase(AName);
    if (Pos('oblique', L) > 0) or (Pos('italic', L) > 0) then
      Exit(1000);
    Result := 0;
    if Pos('mono', L) > 0 then Inc(Result, 100);
    if (Pos('bold', L) > 0) or (Pos('heavy', L) > 0) or (Pos('black', L) > 0) then
      Inc(Result, 20);
    if (Pos('light', L) > 0) or (Pos('thin', L) > 0) then
      Inc(Result, 30);
    if (Pos('regular', L) > 0) or (Pos('book', L) > 0) then
      Dec(Result, 10);
  end;

const
  Patterns: array[0..2] of string = (
    'sans-serif:lang=en:fontformat=TrueType:slant=0:weight=80',
    'sans:lang=en:fontformat=TrueType:slant=0:weight=80',
    'sans-serif:spacing=proportional:fontformat=TrueType:slant=0:weight=80'
  );
  ScanDirs: array[0..7] of string = (
    '/usr/share/fonts/truetype/dejavu',
    '/usr/share/fonts/dejavu',
    '/usr/share/fonts/truetype/liberation',
    '/usr/share/fonts/liberation',
    '/usr/share/fonts/truetype',
    '/usr/share/fonts/TTF',
    '/usr/share/fonts',
    '/usr/share/fonts/opentype'
  );
var
  Candidate: string;
  SR: TSearchRec;
  i, Penalty, BestPenalty: Integer;
begin
  if CDWLAsciiFontSearched then Exit(CDWLCachedAsciiFontPath);
  CDWLAsciiFontSearched := True;
  for i := Low(Patterns) to High(Patterns) do
  begin
    Candidate := CDWLFcMatch(Patterns[i]);
    if (Candidate = '') or (LowerCase(ExtractFileExt(Candidate)) <> '.ttf') then
      Continue;
    if Candidate = CDWLCachedFontPath then Continue;
    if StylePenalty(ExtractFileName(Candidate)) >= 1000 then Continue;
    if CDWLTtfHasAscii(Candidate) then
    begin
      CDWLCachedAsciiFontPath := Candidate;
      Break;
    end;
  end;

  { Generic aliases may resolve to a CJK-first .ttf whose ASCII only lives
    in a format-12 cmap. Fall back to a runtime-verified system-wide scan.
    Pick the best-ranked face rather than the first one, so directory order
    cannot turn the UI italic or monospaced. }
  if CDWLCachedAsciiFontPath = '' then
    for i := Low(ScanDirs) to High(ScanDirs) do
    begin
      if not DirectoryExists(ScanDirs[i]) then Continue;
      if FindFirst(IncludeTrailingPathDelimiter(ScanDirs[i]) + '*.ttf',
                   faAnyFile, SR) <> 0 then Continue;
      try
        BestPenalty := High(Integer);
        repeat
          Candidate := IncludeTrailingPathDelimiter(ScanDirs[i]) + SR.Name;
          if Candidate = CDWLCachedFontPath then Continue;
          Penalty := StylePenalty(SR.Name);
          if Penalty >= BestPenalty then Continue;
          if CDWLTtfHasAscii(Candidate) then
          begin
            CDWLCachedAsciiFontPath := Candidate;
            BestPenalty := Penalty;
          end;
        until FindNext(SR) <> 0;
      finally
        FindClose(SR);
      end;
      if CDWLCachedAsciiFontPath <> '' then Break;
    end;
  Result := CDWLCachedAsciiFontPath;
end;

var
  { One face per (path, point size). A single shared instance cannot be used:
    EasyLazFreeType keys its glyph cache by glyph index only, so when the same
    object is resized for the next control the previously rasterized outline
    is reused. Curved glyphs suffer most: "y" ends up as a solid triangle
    because its two contours are filled from stale coordinates. }
  CDWLAsciiFontCache: TStringList = nil;
  { Same idea for the main/CJK face.  WLDualTextOut used to create and free a
    TFreeTypeFont for every caption; opening the soft keyboard paints 61 keys
    in one frame, which meant 61 TTF loads and glyph-cache rebuilds.  One
    instance per (path, point size) is safe because the size is part of the
    key. }
  CDWLMainFontCache: TStringList = nil;

{ Return a western font instance whose BMP cmap covers ASCII, sized exactly
  for APointSize. }
function CDWLGetAsciiFontFor(APointSize: Integer): TFreeTypeFont;
var
  Path, Key: string;
  Idx: Integer;
  F: TFreeTypeFont;
begin
  Result := nil;
  Path := CDWLFindAsciiFontPath;
  if Path = '' then Exit;
  if APointSize <= 0 then APointSize := 10;
  if CDWLAsciiFontCache = nil then
    CDWLAsciiFontCache := TStringList.Create;
  Key := Path + '|' + IntToStr(APointSize);
  Idx := CDWLAsciiFontCache.IndexOf(Key);
  if Idx >= 0 then
  begin
    Result := TFreeTypeFont(CDWLAsciiFontCache.Objects[Idx]);
    Exit;
  end;
  F := TFreeTypeFont.Create;
  F.Name := Path;
  { Hinting off on purpose. EasyLazFreeType's TrueType bytecode interpreter
    mis-executes DejaVu's hinting for descender glyphs at some sizes: at 12pt
    "y" collapses into a solid triangle while 10pt is fine. Unhinted outlines
    are always correct and stay crisp at UI sizes. }
  F.Hinted := False;
  F.ClearType := False;
  F.Quality := grqHighQuality;
  F.SizeInPoints := APointSize;
  CDWLAsciiFontCache.AddObject(Key, F);
  Result := F;
end;

function CDWLGetAsciiFont: TFreeTypeFont;
begin
  Result := CDWLGetAsciiFontFor(10);
end;

{ Return the configured CJK/main face for AFontPath at APointSize.  The font
  object is owned by the cache and must NOT be freed by the caller. }
function CDWLGetMainFontFor(const AFontPath: string;
  APointSize: Integer): TFreeTypeFont;
var
  Key: string;
  Idx: Integer;
  F: TFreeTypeFont;
begin
  Result := nil;
  if (AFontPath = '') or (APointSize <= 0) then Exit;
  if CDWLMainFontCache = nil then
    CDWLMainFontCache := TStringList.Create;
  Key := AFontPath + '|' + IntToStr(APointSize);
  Idx := CDWLMainFontCache.IndexOf(Key);
  if Idx >= 0 then
  begin
    Result := TFreeTypeFont(CDWLMainFontCache.Objects[Idx]);
    Exit;
  end;
  F := TFreeTypeFont.Create;
  F.Name := AFontPath;
  F.SizeInPoints := APointSize;
  F.Hinted := False;
  F.ClearType := False;
  F.Quality := grqHighQuality;
  CDWLMainFontCache.AddObject(Key, F);
  Result := F;
end;

{ A face that carries CJK glyphs is "CJK-first": its Latin glyphs are spaced
  for full-width layout, so English UI text drawn with it looks wrong next to
  real Latin text (mismatched advances, odd letter shapes). Droid Sans
  Fallback, Noto Sans CJK and Adobe Source Han all fall in this category and
  all of them DO cover ASCII, so testing CharIndex('0') is not enough to pick
  a face. Detect CJK coverage instead and route Latin runs to the western
  face, which is exactly what GTK/Pango achieve through fontconfig fallback. }
function CDWLFontIsCJKFirst(AFont: TFreeTypeFont): Boolean;
begin
  Result := False;
  if AFont = nil then Exit;
  { A face whose file could not be loaded (Name='' -- e.g. a minimal
    Raspberry Pi OS Lite install without a single .ttf) crashes on the
    first cmap access with EAccessViolation instead of failing cleanly.
    The raise in CreateFontIndirectEx is the primary guard; this one only
    backstops stray fonts created elsewhere. }
  try
    Result := AFont.CharIndex[$4E00] <> 0;
  except
    Result := False;
  end;
end;

{ Draw S as maximal runs that share one face. Latin runs are handed to the
  western face as a whole so kerning and advance widths come from the font
  itself instead of being accumulated one character at a time. }
procedure CDWLDrawTextRuns(ADrawer: TIntfFreeTypeDrawer; X, Y: Single;
  const S: string; AMainFont, AAsciiFont: TFreeTypeFont;
  AColor: TFPColor; ASplitLatin: Boolean);
var
  P, RunStart: PChar;
  CharLen, Codepoint: Integer;
  PenX: Single;
  RunIsLatin, CurIsLatin: Boolean;
  Run: string;
begin
  if (S = '') or (AMainFont = nil) then Exit;
  if (not ASplitLatin) or (AAsciiFont = nil) then
  begin
    ADrawer.DrawText(S, AMainFont, X, Y, AColor);
    Exit;
  end;

  PenX := X;
  P := PChar(S);
  while P^ <> #0 do
  begin
    RunStart := P;
    Codepoint := UTF8CodepointToUnicode(P, CharLen);
    if CharLen <= 0 then Break;
    RunIsLatin := Codepoint < 128;
    Inc(P, CharLen);
    while P^ <> #0 do
    begin
      Codepoint := UTF8CodepointToUnicode(P, CharLen);
      if CharLen <= 0 then Break;
      CurIsLatin := Codepoint < 128;
      if CurIsLatin <> RunIsLatin then Break;
      Inc(P, CharLen);
    end;
    Run := '';
    SetString(Run, RunStart, Integer(P - RunStart));
    if Run = '' then Continue;
    if RunIsLatin then
    begin
      ADrawer.DrawText(Run, AAsciiFont, PenX, Y, AColor);
      PenX := PenX + AAsciiFont.TextWidth(Run);
    end
    else
    begin
      ADrawer.DrawText(Run, AMainFont, PenX, Y, AColor);
      PenX := PenX + AMainFont.TextWidth(Run);
    end;
  end;
end;

{ Text measurement must use the same font split as the drawing paths. Otherwise
  a CJK face with no ASCII cmap reports an almost-zero width for captions like
  "TabSheet2" and customdrawn lays tabs out too narrow; and a CJK-first face
  reports full-width advances for Latin, which over-measures English text. }
function CDWLTextWidth(AFont: TFreeTypeFont; const S: string): Single;
var
  AsciiFont: TFreeTypeFont;
  P, RunStart: PChar;
  CharLen, Codepoint: Integer;
  RunIsLatin, CurIsLatin: Boolean;
  Run: string;
begin
  if (AFont = nil) or (S = '') then Exit(0);
  AsciiFont := nil;
  if CDWLFontIsCJKFirst(AFont) then
    AsciiFont := CDWLGetAsciiFontFor(Round(AFont.SizeInPoints));
  if AsciiFont = nil then Exit(AFont.TextWidth(S));

  Result := 0;
  P := PChar(S);
  while P^ <> #0 do
  begin
    RunStart := P;
    Codepoint := UTF8CodepointToUnicode(P, CharLen);
    if CharLen <= 0 then Break;
    RunIsLatin := Codepoint < 128;
    Inc(P, CharLen);
    while P^ <> #0 do
    begin
      Codepoint := UTF8CodepointToUnicode(P, CharLen);
      if CharLen <= 0 then Break;
      CurIsLatin := Codepoint < 128;
      if CurIsLatin <> RunIsLatin then Break;
      Inc(P, CharLen);
    end;
    Run := '';
    SetString(Run, RunStart, Integer(P - RunStart));
    if Run = '' then Continue;
    if RunIsLatin then
      Result := Result + AsciiFont.TextWidth(Run)
    else
      Result := Result + AFont.TextWidth(Run);
  end;
end;

procedure WLDualTextOut(ACanvas: TLazCanvas; X, Y: Integer;
  const S: string; const AMainFontPath: string; APointSize: Integer;
  AColor: TFPColor);
var
  Drawer: TIntfFreeTypeDrawer;
  MainFont, AsciiFont: TFreeTypeFont;
  SplitLatin: Boolean;
begin
  if (S = '') or (AMainFontPath = '') or (ACanvas.Image = nil) then Exit;
  { Grayscale antialiasing instead of ClearType: the subpixel rasterizer
    in EasyLazFreeType occasionally emits a doubled-height stem for glyphs
    with wide outlines (capital W, y) at small sizes, which shows up as a
    stray diagonal stroke in the title bar. Grayscale AA renders those
    glyphs correctly and is visually indistinguishable at UI sizes. }
  MainFont := CDWLGetMainFontFor(AMainFontPath, APointSize);
  if MainFont = nil then Exit;
  Drawer := TIntfFreeTypeDrawer.Create(TLazIntfImage(ACanvas.Image));
  try
    SplitLatin := CDWLFontIsCJKFirst(MainFont);
    AsciiFont := nil;
    if SplitLatin then
    begin
      AsciiFont := CDWLGetAsciiFontFor(APointSize);
      SplitLatin := AsciiFont <> nil;
    end;
    CDWLDrawTextRuns(Drawer, X, Y, S, MainFont, AsciiFont, AColor, SplitLatin);
  finally
    Drawer.Free;
  end;
  { MainFont belongs to CDWLMainFontCache; do not free it here. }
end;

{ Half the pixel height of a caption line rendered with a font of
  APixelHeight, i.e. where the TCustomGroupBox top frame line has to run so
  that the caption is divided by it. Returns 0 when the face cannot be
  resolved, letting the drawer keep its own fallback. }
function CDWLCaptionMiddle(APixelHeight: Integer): Integer;
var
  LF: TLogFont;
  FontPath: string;
  MetricsFont: TFreeTypeFont;
begin
  Result := 0;
  if APixelHeight <= 0 then Exit;
  FillChar(LF, SizeOf(LF), 0);
  LF.lfHeight := -APixelHeight;
  StrPCopy(LF.lfFaceName, 'default');
  FontPath := CDWidgetSet.BackendGetFontPath(LF, '');
  if FontPath = '' then Exit;
  MetricsFont := CDWLGetMainFontFor(FontPath, MulDiv(APixelHeight, 72, 96));
  if MetricsFont <> nil then
    Result := Round(MetricsFont.TextHeight('Wg')) div 2;
end;

{ Ascent of a face at a given point size, in pixels, using the same
  rasterisation settings as WLDualTextOut. Used to convert the GDI-style
  top-of-text-box coordinates handed in by the customdrawn drawers into the
  baseline coordinates this canvas expects. }
function CDWLFontAscentOf(const AFontPath: string; APointSize: Integer): Integer;
var
  MetricsFont: TFreeTypeFont;
begin
  Result := 0;
  if (AFontPath = '') or (APointSize <= 0) then Exit;
  MetricsFont := CDWLGetMainFontFor(AFontPath, APointSize);
  if MetricsFont <> nil then
    Result := Round(MetricsFont.Ascent);
end;

{ Full line height (ascent + descent) of a face at APointSize, measured with
  the same rasterisation settings as WLDualTextOut.  Together with
  CDWLFontAscentOf this gives a real text box for vertical centring: the Y
  passed to WLDualTextOut is a baseline, so a caption must be placed at
  (box height - text height) div 2 + ascent, not at a fixed top + 3. }
function CDWLFontLineHeightOf(const AFontPath: string; APointSize: Integer): Integer;
var
  MetricsFont: TFreeTypeFont;
begin
  Result := 0;
  if (AFontPath = '') or (APointSize <= 0) then Exit;
  MetricsFont := CDWLGetMainFontFor(AFontPath, APointSize);
  if MetricsFont <> nil then
    Result := Round(MetricsFont.TextHeight('Wg'));
end;

{ Width in pixels of S in the face at AFontPath/APointSize, measured through
  the very same dual-font path WLDualTextOut draws with (CJK run in the main
  face, Latin run in the ASCII face).  Needed wherever a caption has to be
  split at a character boundary -- the accelerator underline below a menu
  letter is such a case: the estimator DRTextPixels is uniform per character
  and would put the line a dozen pixels off for "文件(F)". }
function CDWLTextWidthOf(const AFontPath: string; APointSize: Integer;
  const S: string): LongInt;
var
  MetricsFont: TFreeTypeFont;
begin
  Result := 0;
  if (AFontPath = '') or (S = '') or (APointSize <= 0) then Exit;
  MetricsFont := CDWLGetMainFontFor(AFontPath, APointSize);
  if MetricsFont <> nil then
    Result := Round(CDWLTextWidth(MetricsFont, S));
end;

{ Generic TextOut replacement for customdrawn drawer methods. Those methods
  receive TFPCustomCanvas and some call TextOut directly; on Wayland that
  bypasses TCDWidgetSet.ExtTextOut, so the CJK main font's missing ASCII
  glyphs render as tofu. Derive the active font path/size from the canvas and
  use the same dual-font helper. TCanvas and other widgetsets keep the
  original TextOut path. }
procedure CDWLTextOut(ACanvas: TFPCustomCanvas; X, Y: Integer; const S: string);
var
  LazCanvas: TLazCanvas;
  FontPath: string;
  PointSize: Integer;
  LF: TLogFont;
begin
  if not (ACanvas is TLazCanvas) then
  begin
    ACanvas.TextOut(X, Y, S);
    Exit;
  end;

  LazCanvas := TLazCanvas(ACanvas);
  if (S = '') or (LazCanvas.Image = nil) then Exit;

  FontPath := '';
  PointSize := 0;
  if LazCanvas.Font <> nil then
  begin
    FontPath := LazCanvas.Font.Name;
    PointSize := Abs(LazCanvas.Font.Size);
  end;
  if PointSize <= 0 then PointSize := 10;

  if (FontPath = '') or (LowerCase(ExtractFileExt(FontPath)) <> '.ttf') then
  begin
    FillChar(LF, SizeOf(LF), 0);
    LF.lfHeight := -PointSize;
    StrPCopy(LF.lfFaceName, 'default');
    FontPath := CDWidgetSet.BackendGetFontPath(LF, '');
  end;

  if FontPath = '' then
  begin
    LazCanvas.TextOut(X, Y, S);
    Exit;
  end;

  { The customdrawn drawers position text with GDI semantics: the Y they pass
    is the TOP of the text box (they compute it as (control height - text
    height) div 2). Both TFPCustomCanvas.TextOut and WLDualTextOut, however,
    take a BASELINE. Passing the top through unchanged sank every
    drawer-drawn caption by roughly one ascent -- most visible on radio and
    checkbox captions, whose vertical reference is the small circle drawn
    next to them. Shift by the real face ascent so the text lands exactly
    where the drawer measured it.

    (An earlier revision used 3/4 of the text height here, which is a guess
    that misses the face's real ascent and shifts with the font.) }
  Inc(Y, CDWLFontAscentOf(FontPath, PointSize));

  if LazCanvas.Font = nil then
    WLDualTextOut(LazCanvas, X, Y, S, FontPath, PointSize, colBlack)
  else
    WLDualTextOut(LazCanvas, X, Y, S, FontPath, PointSize,
      LazCanvas.Font.FPColor);
end;
procedure TCDWidgetSet.BackendListFontPaths(var AFontPaths: TStringList;
  var AFontList: THashedStringList);
const
  Candidates: array[0..7] of string = (
    '/run/current-system/profile/share/fonts',
    '/run/current-system/profile/share/fonts/truetype',
    '/usr/share/fonts',
    '/usr/share/fonts/truetype',
    '/usr/share/fonts/TTF',
    '/usr/share/fonts/dejavu',
    '/usr/share/fonts/liberation',
    '/usr/share/fonts/opentype'
  );
var
  i: Integer;
begin
  { FIXME: A real implementation would parse fontconfig to get the
    full search path AND would map font family names -> file paths
    (so that requesting "Liberation Sans" returns the right TTF).
    For now we register the standard locations as paths to scan;
    BackendGetFontPath does the actual file pick. }
  for i := 0 to High(Candidates) do
    if DirectoryExists(Candidates[i]) then
      AFontPaths.Add(IncludeTrailingPathDelimiter(Candidates[i]));
end;

function TCDWidgetSet.BackendGetFontPath(const LogFont: TLogFont;
  const LongFontName: string): string;
var
  Family: string;
  Idx: Integer;
begin
  { Resolve the requested family name through fc-match so that e.g.
    "Noto Sans CJK JP" actually picks the CJK .otf rather than
    falling back to a system sans-serif that may render hiragana /
    kanji as tofu. Empty / unknown families fall
    back to whatever fontconfig's "sans-serif" alias resolves to.
    Results are cached per family to keep the per-redraw cost a
    string lookup, not a child process. }
  Family := LongFontName;
  if Family = '' then
    Family := LogFont.lfFaceName;
  if Family = 'default' then
    Family := '';

  if CDWLFamilyCache = nil then
    CDWLFamilyCache := TStringList.Create;
  Idx := CDWLFamilyCache.IndexOfName(Family);
  if Idx >= 0 then
  begin
    Result := CDWLFamilyCache.ValueFromIndex[Idx];
    Exit;
  end;

  { FPC's pure-Pascal freetype reader only opens plain .ttf -- it fails
    on .otf (CFF outlines) and .ttc (font collections), even though
    fontconfig will happily return either as a "best match". Constrain
    the query to TrueType so we don't get back a file we can't load. }
  if Family <> '' then
  begin
    Result := CDWLFcMatch(Family + ':fontformat=TrueType');
    if (Result = '') or (LowerCase(ExtractFileExt(Result)) <> '.ttf') then
      Result := '';
  end
  else
    Result := '';

  { Prefer a proportional TrueType face with CJK coverage. Some
    distributions default to a CJK-first *monospace* face whose cmap
    subtable FPC's pure-Pascal TTF reader cannot use for Latin, so
    plain ASCII digits render blank while Chinese still works.
    Ask fontconfig for a proportional (non-mono) CJK face rather than
    naming any specific font file. If none is available, fall through
    to the ordinary fc-match / directory scan path. }
  if Result = '' then
  begin
    Result := CDWLFcMatch('sans:spacing=proportional:charset=4e00:fontformat=TrueType');
    if (Result = '') or (LowerCase(ExtractFileExt(Result)) <> '.ttf') then
      Result := '';
  end;

  if Result = '' then
  begin
    if not CDWLFontPathSearched then
    begin
      CDWLCachedFontPath := CDWLFindAnyFont;
      CDWLFontPathSearched := True;
      if CDWLCachedFontPath = '' then
        DebugLn('[WL BackendGetFontPath] no .ttf font found in any standard location')
      else
        DebugLn('[WL BackendGetFontPath] fallback ' + CDWLCachedFontPath);
    end;
    Result := CDWLCachedFontPath;
  end;
  CDWLFamilyCache.Add(Family + '=' + Result);
end;

{ Enumerate font *families* through fontconfig.  LCL's TScreen.GetFonts,
  TFontComboBox and the font dialog all funnel through here, so without it
  every font picker in the widgetset is empty.  fc-list prints one entry per
  font file; %{family} prints the family names of that file separated by
  commas (localised names included), which is exactly the flat family list
  the callback wants.  Result is cached: Screen.Fonts caches too, but font
  pickers created later ask again. }
var
  CDWLFontFamilyCache: TStringList = nil;

function CDWLListFontFamilies: TStringList;

  procedure AddFamily(const AName: string);
  var
    S: String;
  begin
    S := Trim(AName);
    if S = '' then Exit;
    CDWLFontFamilyCache.Add(S);   { sorted + dupIgnore => deduplicated }
  end;

var
  P: TProcess;
  Buf: array[0..4095] of AnsiChar;
  N: LongInt;
  Raw, Chunk: AnsiString;
  i: Integer;
  Cur: string;
begin
  if CDWLFontFamilyCache <> nil then Exit(CDWLFontFamilyCache);

  CDWLFontFamilyCache := TStringList.Create;
  CDWLFontFamilyCache.CaseSensitive := False;
  CDWLFontFamilyCache.Sorted := True;
  CDWLFontFamilyCache.Duplicates := dupIgnore;

  Raw := '';
  P := TProcess.Create(nil);
  try
    try
      P.Executable := 'fc-list';
      P.Parameters.Add('--format=%{family}\n');
      P.Options := [poWaitOnExit, poUsePipes, poStderrToOutPut];
      P.Execute;
      while True do
      begin
        N := P.Output.Read(Buf, SizeOf(Buf));
        if N <= 0 then Break;
        SetString(Chunk, PAnsiChar(@Buf[0]), N);
        Raw := Raw + Chunk;
      end;
    except
      Raw := '';   { fc-list not on PATH -- fall through to the scan below. }
    end;
  finally
    P.Free;
  end;

  { Split on newline and on the comma that separates several family names of
    one file.  Newlines are turned into commas first so a single scan pass
    handles both.  Note that the Pascal literal below is a real CR/LF pair --
    fc-list already expanded the \n it was given. }
  Cur := '';
  for i := 1 to Length(Raw) do
    if (Raw[i] = #10) or (Raw[i] = #13) or (Raw[i] = ',') then
    begin
      AddFamily(Cur);
      Cur := '';
    end
    else
      Cur := Cur + Char(Raw[i]);
  AddFamily(Cur);

  { No fontconfig on this system: at least offer the .ttf families we can
    resolve. BackendGetFontPath still maps them to a file. }
  if CDWLFontFamilyCache.Count = 0 then
  begin
    AddFamily('sans-serif');
    AddFamily('monospace');
    AddFamily('serif');
  end;

  Result := CDWLFontFamilyCache;
  DebugLn(Format('[WL EnumFontFamiliesEx] %d font families', [Result.Count]));
end;

function TCDWidgetSet.EnumFontFamiliesEx(DC: HDC; lpLogFont: PLogFont;
  Callback: FontEnumExProc; Lparam: LParam; Flags: dword): longint;
var
  EnumLogFont: TEnumLogFontEx;
  Metric: TNewTextMetricEx;
  Families: TStringList;
  i: Integer;
  FaceName: string;
begin
  Result := 0;
  if Callback = nil then Exit;

  FaceName := '';
  if lpLogFont <> nil then
    FaceName := lpLogFont^.lfFaceName;

  Families := CDWLListFontFamilies;
  for i := 0 to Families.Count - 1 do
  begin
    { A non-empty face name means "enumerate this one family only", which is
      how some LCL dialogs probe for the styles of a single font. }
    if (FaceName <> '') and
       (CompareText(FaceName, Families[i]) <> 0) then
      Continue;

    FillChar(EnumLogFont, SizeOf(EnumLogFont), 0);
    FillChar(Metric, SizeOf(Metric), 0);
    EnumLogFont.elfLogFont.lfCharSet := DEFAULT_CHARSET;
    StrPLCopy(@EnumLogFont.elfLogFont.lfFaceName[0], Families[i],
      LF_FACESIZE - 1);
    StrPLCopy(@EnumLogFont.elfFullName[0], Families[i], LF_FULLFACESIZE - 1);
    StrPLCopy(@EnumLogFont.elfStyle[0], 'Regular', LF_FACESIZE - 1);
    Result := Callback(EnumLogFont, Metric, TRUETYPE_FONTTYPE, LParam);
    if Result = 0 then Break;   { callback asked to stop }
  end;
end;


{ ------------------------------------------------------------------
  Internal clipboard.  A bare KMS console has no other clipboard
  owner, so selection is kept inside the process; this covers
  TEdit/TMemo cut/copy/paste and LCL dialogs. }
var
  DRMClipboardCallback: TClipboardRequestEvent = nil;
  DRMClipboardFormats: array of TClipboardFormat;

function TCDWidgetSet.ClientToScreen(Handle: HWND; var P: TPoint): Boolean;
var
  Obj: TObject;
  C: TWinControl;
  Pt: TPoint;
  WI: TDRMWindowInfo;
begin
  Result := False;
  if Handle = 0 then Exit;
  Obj := TObject(Handle);
  if Obj is TDRMWindowInfo then
  begin
    WI := TDRMWindowInfo(Obj);
    Inc(P.X, WI.Left);
    { The client area starts below the self-drawn menu strip: everything
      the form positions in screen coordinates -- the combobox drop-down
      anchor above all -- was MenuHeight pixels too high without this. }
    Inc(P.Y, WI.Top + WI.MenuHeight);
    Exit(True);
  end;
  { Non-form handles are TCDWinControl instances.  LCL asks this for every
    TWinControl.ClientOrigin, so the whole parent chain has to be added up:
    the form contributes its DRM window position (which is not its LCL
    Left/Top once the window has been clamped), each control its own
    Left/Top.  Returning False here made ClientToScreen report (0,0) and
    parked every screen-anchored popup -- the combobox drop-down -- in the
    top-left corner. }
  if not (Obj is TCDWinControl) then Exit;
  C := TCDWinControl(Obj).WinControl;
  if C = nil then Exit;
  Pt := Point(0, 0);
  while C <> nil do
  begin
    if C is TCustomForm then
    begin
      if C.Handle <> 0 then
      begin
        WI := TDRMWindowInfo(C.Handle);
        Inc(Pt.X, WI.Left);
        Inc(Pt.Y, WI.Top + WI.MenuHeight);
      end
      else
      begin
        Inc(Pt.X, C.Left);
        Inc(Pt.Y, C.Top);
      end;
      Break;
    end;
    Inc(Pt.X, C.Left);
    Inc(Pt.Y, C.Top);
    C := C.Parent;
  end;
  Inc(P.X, Pt.X);
  Inc(P.Y, Pt.Y);
  Result := True;
end;

{ TCustomForm.SetWindowState and TCustomForm.Show route here with
  ShowCommands[WindowState]: SW_SHOWNORMAL / SW_MINIMIZE / SW_SHOWMAXIMIZED /
  SW_SHOWFULLSCREEN. This is what makes the standard
  "WindowState := wsFullScreen" work. }
function TCDWidgetSet.ShowWindow(hWnd: HWND; nCmdShow: Integer): Boolean;
var
  WI: TDRMWindowInfo;
begin
  Result := True;
  if hWnd = 0 then Exit;
  WI := TDRMWindowInfo(hWnd);
  if WI = nil then Exit;

  case nCmdShow of
    { SW_MAXIMIZE is the same value (3), so only one label may appear here. }
    SW_SHOWMAXIMIZED, SW_SHOWFULLSCREEN:
      if (WI.LCLForm <> nil) and not WI.Maximized then
      begin
        WI.SavedLeft := WI.Left;
        WI.SavedTop := WI.Top;
        WI.SavedWidth := WI.LCLForm.Width;
        WI.SavedHeight := WI.LCLForm.Height;
        WI.Maximized := True;
        if nCmdShow = SW_SHOWFULLSCREEN then
        begin
          { Fullscreen: the client area covers the whole framebuffer. Zeroing
            DecorHeight also suppresses the menu strip (DRUpdateMenuGeometry
            leaves it at 0 when there is no title strip) and disables the
            clamp in DRAdjustWindow via the Fullscreen flag. }
          WI.Fullscreen := True;
          WI.SavedDecorHeight := WI.DecorHeight;
          WI.DecorHeight := 0;
          WI.LCLForm.SetBounds(0, 0, DRM.Width, DRM.Height);
        end
        else
          WI.LCLForm.SetBounds(0, WI.DecorHeight + WI.MenuHeight,
            DRM.Width, DRM.Height - WI.DecorHeight - WI.MenuHeight);
        WI.PendingDraw := True;
        CDWidgetset.FNeedRepaint := True;
      end;

    SW_RESTORE, SW_SHOWNORMAL:
      if (WI.LCLForm <> nil) and WI.Maximized then
      begin
        if WI.Fullscreen then
        begin
          WI.Fullscreen := False;
          WI.DecorHeight := WI.SavedDecorHeight;
        end;
        WI.Maximized := False;
        WI.LCLForm.SetBounds(WI.SavedLeft, WI.SavedTop,
          WI.SavedWidth, WI.SavedHeight);
        WI.PendingDraw := True;
        CDWidgetset.FNeedRepaint := True;
      end;

    SW_MINIMIZE:
      begin
        WI.Minimized := True;
        WI.Visible := False;
        CDWidgetset.FNeedRepaint := True;
      end;
  end;
end;

function TCDWidgetSet.ScreenToClient(Handle: HWND; var P: TPoint): Integer;
var
  Screen: TPoint;
begin
  Result := 0;
  Screen := Point(0, 0);
  if not ClientToScreen(Handle, Screen) then Exit;
  Dec(P.X, Screen.X);
  Dec(P.Y, Screen.Y);
  Result := 1;
end;

function TCDWidgetSet.ClipboardGetData(ClipboardType: TClipboardType;
  FormatID: TClipboardFormat; Stream: TStream): Boolean;
var
  Mem: TMemoryStream;
  I: Integer;
begin
  Result := False;
  if not Assigned(DRMClipboardCallback) then Exit;
  for I := 0 to High(DRMClipboardFormats) do
    if DRMClipboardFormats[I] = FormatID then
    begin
      Mem := TMemoryStream.Create;
      try
        DRMClipboardCallback(FormatID, Mem);
        Mem.Position := 0;
        Stream.CopyFrom(Mem, Mem.Size);
        Result := True;
      finally
        Mem.Free;
      end;
      Exit;
    end;
end;

function TCDWidgetSet.ClipboardGetOwnerShip(ClipboardType: TClipboardType;
  OnRequestProc: TClipboardRequestEvent; FormatCount: integer;
  Formats: PClipboardFormat): boolean;
var
  I: Integer;
begin
  DRMClipboardCallback := OnRequestProc;
  SetLength(DRMClipboardFormats, FormatCount);
  for I := 0 to FormatCount - 1 do
    DRMClipboardFormats[I] := Formats[I];
  Result := True;
end;

function TCDWidgetSet.BackendGetClientBounds(handle: HWND; var ARect: TRect): Boolean;
var
  WI: TDRMWindowInfo;
begin
  Result := False;
  if handle = 0 then Exit;
  WI := TDRMWindowInfo(handle);
  if (WI = nil) or (WI.LCLForm = nil) then Exit;
  ARect := Bounds(0, 0, WI.LCLForm.Width, WI.LCLForm.Height);
  Result := True;
end;

function TCDWidgetSet.GetCursorPos(var lpPoint: TPoint): Boolean;
begin
  lpPoint.X := FPointerX;
  lpPoint.Y := FPointerY;
  Result := True;
end;

function TCDWidgetSet.WindowFromPoint(APoint: TPoint): HWND;
var
  WI: TDRMWindowInfo;
begin
  WI := DRWindowAt(APoint.X, APoint.Y);
  if WI = nil then Result := 0 else Result := HWND(WI);
end;

function TCDWidgetSet.GetDeviceCaps(DC: HDC; Index: Integer): Integer;
begin
  case Index of
    HORZRES: Result := DRM.Width;
    VERTRES: Result := DRM.Height;
    HORZSIZE: Result := 0;
    VERTSIZE: Result := 0;
    LOGPIXELSX, LOGPIXELSY: Result := 96;
    BITSPIXEL: Result := 32;
    PLANES: Result := 1;
    NUMCOLORS: Result := -1;
  else
    Result := 0;
  end;
end;

function TCDWidgetSet.GetKeyState(nVirtKey: Integer): Smallint;
begin
  Result := 0;
  case nVirtKey of
    VK_SHIFT, VK_LSHIFT, VK_RSHIFT:
      if FShiftHeld then Result := SmallInt($8000);
    VK_CONTROL, VK_LCONTROL, VK_RCONTROL:
      if FCtrlHeld then Result := SmallInt($8000);
    VK_MENU, VK_LMENU, VK_RMENU:
      if FAltHeld then Result := SmallInt($8000);
    VK_CAPITAL:
      if FCapsLocked then Result := 1;
    VK_NUMLOCK:
      if FNumLocked then Result := 1;
  end;
end;

function TCDWidgetSet.GetSystemMetrics(nIndex: Integer): Integer;
begin
  Result := 0;
  case nIndex of
    SM_CXSCREEN, SM_CXFULLSCREEN, SM_CXVIRTUALSCREEN:
      Result := DRM.Width;
    SM_CYSCREEN, SM_CYFULLSCREEN, SM_CYVIRTUALSCREEN:
      Result := DRM.Height;
    SM_CMONITORS: Result := 1;
    SM_CXVSCROLL, SM_CYVSCROLL, SM_CXHSCROLL, SM_CYHSCROLL:
      Result := 16;
  end;
end;

function TCDWidgetSet.BackendGetWindowRelativePosition(Handle: hwnd;
  var Left, Top: Integer): boolean;
var
  WI: TDRMWindowInfo;
begin
  Result := False;
  if Handle = 0 then Exit;
  WI := TDRMWindowInfo(Handle);
  if (WI = nil) or (WI.LCLForm = nil) then Exit;
  Left := WI.Left;
  Top := WI.Top;
  Result := True;
end;

function TCDWidgetSet.BackendGetWindowSize(Handle: hwnd;
  var Width, Height: Integer): boolean;
var
  WI: TDRMWindowInfo;
begin
  Result := False;
  if Handle = 0 then Exit;
  WI := TDRMWindowInfo(Handle);
  if (WI = nil) or (WI.LCLForm = nil) then Exit;
  Width := WI.LCLForm.Width;
  Height := WI.LCLForm.Height;
  Result := True;
end;

function TCDWidgetSet.BackendInvalidateRect(aHandle: HWND; Rect: pRect;
  bErase: Boolean): Boolean;
var
  WI: TDRMWindowInfo;
  Ctrl: TWinControl;
begin
  Result := False;
  if aHandle = 0 then Exit;
  Ctrl := TCDBaseControl(aHandle).GetWinControl;
  if Ctrl = nil then Exit;
  if Ctrl is TCustomForm then
    WI := TDRMWindowInfo(TCustomForm(Ctrl).Handle)
  else
    WI := DRFindFormWindowInfo(Ctrl);
  if WI = nil then Exit;
  WI.PendingDraw := True;
  FNeedRepaint := True;
  Result := True;
end;

function TCDWidgetSet.MessageBox(hWnd: HWND; lpText, lpCaption: PChar;
  uType: Cardinal): integer;
begin
  Result := DefaultMessageBox(lpText, lpCaption, uType);
end;

function TCDWidgetSet.BackendSetFocus(hWnd: HWND): HWND;
var
  WI: TDRMWindowInfo;
begin
  Result := 0;
  if hWnd = 0 then Exit;
  WI := DRFindFormWindowInfo(TCDBaseControl(hWnd).GetWinControl);
  if WI <> nil then
  begin
    DRRaiseWindow(WI);
    Result := hWnd;
  end;
end;
