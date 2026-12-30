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

  { True when the face really maps a CJK ideograph (U+4E00). A machine may
    carry an alphabet-only package (e.g. DejaVu in .../truetype/dejavu) next
    to a copied CJK font; picking the first .ttf in scan order then yields a
    face without Chinese glyphs and all CJK text renders blank. }
  function TtfHasCjk(const APath: string): Boolean;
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
        Result := TestFont.CharIndex[$4E00] <> 0;
      except
        Result := False;
      end;
    finally
      TestFont.Free;
    end;
  end;

  function FirstTtfIn(const Dir: string; ARequireCjk: Boolean): string;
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
        repeat
          if (not ARequireCjk) or TtfHasCjk(Base + SR.Name) then
          begin
            Result := Base + SR.Name;
            Exit;
          end;
        until FindNext(SR) <> 0;
      finally
        FindClose(SR);
      end;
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
      Result := FirstTtfIn(Base + SubDirs[I], ARequireCjk);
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
  { Prefer a .ttf that actually carries CJK glyphs, so an alphabet-only
    package in an earlier directory cannot mask a CJK font installed in a
    later one. Only when no CJK-capable .ttf exists anywhere fall back to
    the first .ttf found (previous behaviour). }
  for i := 0 to High(ScanDirs) do
  begin
    C := FirstTtfIn(ScanDirs[i], True);
    if C <> '' then Exit(C);
  end;
  for i := 0 to High(ScanDirs) do
  begin
    C := FirstTtfIn(ScanDirs[i], False);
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
var
  { Last few (point size -> western face) lookups.  The string key + linear
    TStringList.IndexOf below cost ~0.2 ms per call on ARM32, and every text
    measurement asks for the same one or two sizes again and again. }
  CDAsciiSizes: array[0..3] of Integer = (-1, -1, -1, -1);
  CDAsciiFonts: array[0..3] of TFreeTypeFont = (nil, nil, nil, nil);

function CDWLGetAsciiFontFor(APointSize: Integer): TFreeTypeFont;
var
  Path, Key: string;
  Idx, J: Integer;
  F: TFreeTypeFont;
begin
  Result := nil;
  if APointSize <= 0 then APointSize := 10;
  for J := 0 to High(CDAsciiSizes) do
    if (CDAsciiSizes[J] = APointSize) and (CDAsciiFonts[J] <> nil) then
      Exit(CDAsciiFonts[J]);
  Path := CDWLFindAsciiFontPath;
  if Path = '' then Exit;
  if CDWLAsciiFontCache = nil then
    CDWLAsciiFontCache := TStringList.Create;
  Key := Path + '|' + IntToStr(APointSize);
  Idx := CDWLAsciiFontCache.IndexOf(Key);
  if Idx >= 0 then
  begin
    Result := TFreeTypeFont(CDWLAsciiFontCache.Objects[Idx]);
    for J := High(CDAsciiSizes) downto 1 do
    begin
      CDAsciiSizes[J] := CDAsciiSizes[J - 1];
      CDAsciiFonts[J] := CDAsciiFonts[J - 1];
    end;
    CDAsciiSizes[0] := APointSize;
    CDAsciiFonts[0] := Result;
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
  for J := High(CDAsciiSizes) downto 1 do
  begin
    CDAsciiSizes[J] := CDAsciiSizes[J - 1];
    CDAsciiFonts[J] := CDAsciiFonts[J - 1];
  end;
  CDAsciiSizes[0] := APointSize;
  CDAsciiFonts[0] := F;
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

{ ExtTextOut used to construct and destroy a TFreeTypeFont on every single
  text draw, which loads and parses the TTF face each time (~10 ms/call on
  ARM32). EasyLazFreeType's own glyph cache is keyed by glyph index only, so
  sharing one face across different point sizes is unsafe; key this cache by
  both file path and point size instead. Cached faces are owned by the cache. }
var
  CDWLFtFontCache: TStringList = nil;

function CDWLFtFontFor(const APath: string; APointSize: Integer): TFreeTypeFont;
var
  Key: string;
  Idx: Integer;
  F: TFreeTypeFont;
begin
  if CDWLFtFontCache = nil then
  begin
    CDWLFtFontCache := TStringList.Create;
    CDWLFtFontCache.Sorted := True;
    CDWLFtFontCache.Duplicates := dupIgnore;
  end;
  Key := APath + '/' + IntToStr(APointSize);
  Idx := CDWLFtFontCache.IndexOf(Key);
  if Idx >= 0 then
    Exit(TFreeTypeFont(CDWLFtFontCache.Objects[Idx]));
  F := TFreeTypeFont.Create;
  F.Name := APath;
  F.Hinted := False;
  F.ClearType := False;
  F.Quality := grqHighQuality;
  F.SizeInPoints := APointSize;
  CDWLFtFontCache.AddObject(Key, F);
  Result := F;
end;

{ ---------------------------------------------------------------------------
  Cached glyph rasterisation for the DRM/KMS framebuffer.

  TFreeTypeFont.RenderText re-rasterises every glyph on every DrawText call and
  pushes each alpha pixel through a per-pixel procedure pointer. On ARM32 a
  status line with ~40 CJK/Latin characters costs ~150 ms, and a SCADA page
  with 9 gauge readouts costs ~200 ms on every 500 ms timer tick.

  A glyph's alpha bitmap depends only on (face, codepoint, pixel size,
  quality, hinting, orientation, ClearType), so rasterise each distinct glyph
  once with the exact same TIntfFreeTypeDrawer.DrawText call into a transparent
  scratch image, capture its alpha coverage, then blend the cached alpha rows
  straight into the destination BGRA32 TLazIntfImage. Advance and kerning are
  reproduced verbatim; any uncommon font setting falls back to DrawText.
  --------------------------------------------------------------------------- }
type
  TCDGlyphCacheEntry = class
  public
    Left, Top, Width, Height: Integer;
    Advance: Single;
    Alpha: array of Byte;
  end;

  TCDGlyphSlot = record
    Codepoint: LongWord;
    Entry: TCDGlyphCacheEntry;
  end;

  TCDAdvanceSlot = record
    Codepoint: LongWord;
    Advance: Single;
  end;

  { Per-face open-addressed codepoint -> glyph table.  The old string-keyed
    TStringList allocated and compared strings for every character of every
    text draw; on ARM32 that overhead alone was a noticeable part of a
    timer-tick repaint. }
  TCDGlyphFontCache = class
  public
    Slots: array of TCDGlyphSlot;
    Count: Integer;
    { codepoint -> advance widths, filled lazily without rasterising the
      glyph.  Measuring a clipped caption used to call TFreeTypeFont.TextWidth
      per character, which walks CharIndex/Glyph/Kerning for every char and
      allocates the run strings again.  Widths here are the exact Advance
      values CDGlyphBuild uses, so layout and drawing agree. }
    AdvSlots: array of TCDAdvanceSlot;
    AdvCount: Integer;
    constructor Create;
    destructor Destroy; override;
    function Find(ACodepoint: LongWord): TCDGlyphCacheEntry;
    procedure Add(ACodepoint: LongWord; AEntry: TCDGlyphCacheEntry);
    function FindAdvance(ACodepoint: LongWord; out AAdvance: Single): Boolean;
    procedure AddAdvance(ACodepoint: LongWord; AAdvance: Single);
  end;

const
  CDGLYPH_CAP_SIZE = 128;
  CDGLYPH_CAP_HALF = CDGLYPH_CAP_SIZE div 2;
  CDGLYPH_SLOT_COUNT = 1024;
  CDGLYPH_SLOTS_MASK = CDGLYPH_SLOT_COUNT - 1;

var
  CDGlyphFonts: TStringList = nil;
  CDGlyphTotal: Integer = 0;
  CDBucketFonts: array[0..3] of TFreeTypeFont = (nil, nil, nil, nil);
  CDBucketList: array[0..3] of TCDGlyphFontCache = (nil, nil, nil, nil);
  CDGlyphScratch: TLazIntfImage = nil;
  CDGlyphScratchDrawer: TIntfFreeTypeDrawer = nil;

function CDFTDirectPixelAccess(AImage: TLazIntfImage): Boolean;
var
  D: TRawImageDescription;
begin
  D := AImage.DataDescription;
  Result := (D.BitsPerPixel = 32) and (D.Format = ricfRGBA) and
    (D.RedPrec = 8) and (D.GreenPrec = 8) and (D.BluePrec = 8) and
    (D.AlphaPrec = 8);
end;

function CDGlyphSlotOf(ACodepoint: LongWord): Integer; inline;
begin
  Result := Integer(((ACodepoint * 40503) xor (ACodepoint shr 7)) and
    CDGLYPH_SLOTS_MASK);
end;

constructor TCDGlyphFontCache.Create;
begin
  inherited Create;
  SetLength(Slots, CDGLYPH_SLOT_COUNT);
  Count := 0;
  SetLength(AdvSlots, 256);
  AdvCount := 0;
end;

destructor TCDGlyphFontCache.Destroy;
var
  I: Integer;
begin
  for I := 0 to High(Slots) do
    if Slots[I].Entry <> nil then
      Slots[I].Entry.Free;
  inherited Destroy;
end;

function TCDGlyphFontCache.Find(ACodepoint: LongWord): TCDGlyphCacheEntry;
var
  H: Integer;
begin
  Result := nil;
  H := CDGlyphSlotOf(ACodepoint);
  while Slots[H].Entry <> nil do
  begin
    if Slots[H].Codepoint = ACodepoint then
      Exit(Slots[H].Entry);
    H := (H + 1) and CDGLYPH_SLOTS_MASK;
  end;
end;

procedure TCDGlyphFontCache.Add(ACodepoint: LongWord; AEntry: TCDGlyphCacheEntry);
var
  H: Integer;
begin
  if Count >= CDGLYPH_SLOT_COUNT - 1 then
  begin
    AEntry.Free;
    Exit;
  end;
  H := CDGlyphSlotOf(ACodepoint);
  while Slots[H].Entry <> nil do
  begin
    if Slots[H].Codepoint = ACodepoint then
    begin
      Slots[H].Entry.Free;
      Slots[H].Entry := AEntry;
      Exit;
    end;
    H := (H + 1) and CDGLYPH_SLOTS_MASK;
  end;
  Slots[H].Codepoint := ACodepoint;
  Slots[H].Entry := AEntry;
  Inc(Count);
end;

function TCDGlyphFontCache.FindAdvance(ACodepoint: LongWord;
  out AAdvance: Single): Boolean;
var
  H, Mask: Integer;
begin
  Result := False;
  AAdvance := 0;
  if (AdvSlots = nil) or (ACodepoint = 0) then Exit;
  Mask := Length(AdvSlots) - 1;
  H := Integer(((ACodepoint * 40503) xor (ACodepoint shr 7)) and LongWord(Mask));
  while AdvSlots[H].Codepoint <> 0 do
  begin
    if AdvSlots[H].Codepoint = ACodepoint then
    begin
      AAdvance := AdvSlots[H].Advance;
      Exit(True);
    end;
    H := (H + 1) and Mask;
  end;
end;

procedure TCDGlyphFontCache.AddAdvance(ACodepoint: LongWord; AAdvance: Single);
var
  H, Mask, I, NewCap: Integer;
  Old: array of TCDAdvanceSlot;
begin
  if ACodepoint = 0 then Exit;
  if (AdvCount + 1) * 2 >= Length(AdvSlots) then
  begin
    Old := AdvSlots;
    NewCap := Length(Old) * 2;
    AdvSlots := nil;
    SetLength(AdvSlots, NewCap);
    AdvCount := 0;
    Mask := NewCap - 1;
    for I := 0 to High(Old) do
      if Old[I].Codepoint <> 0 then
      begin
        H := Integer(((Old[I].Codepoint * 40503) xor
          (Old[I].Codepoint shr 7)) and LongWord(Mask));
        while AdvSlots[H].Codepoint <> 0 do
          H := (H + 1) and Mask;
        AdvSlots[H] := Old[I];
        Inc(AdvCount);
      end;
  end;
  Mask := Length(AdvSlots) - 1;
  H := Integer(((ACodepoint * 40503) xor (ACodepoint shr 7)) and LongWord(Mask));
  while AdvSlots[H].Codepoint <> 0 do
  begin
    if AdvSlots[H].Codepoint = ACodepoint then
    begin
      AdvSlots[H].Advance := AAdvance;
      Exit;
    end;
    H := (H + 1) and Mask;
  end;
  AdvSlots[H].Codepoint := ACodepoint;
  AdvSlots[H].Advance := AAdvance;
  Inc(AdvCount);
end;

function CDGlyphBuild(AFont: TFreeTypeFont; const ACharStr: string;
  AGlyphIndex: Integer): TCDGlyphCacheEntry;
var
  E: TCDGlyphCacheEntry;
  Raw: TRawImage;
  X, Y, MinX, MinY, MaxX, MaxY, AOff: Integer;
  P: PByte;
begin
  Result := nil;
  if CDGlyphScratch = nil then
  begin
    Raw.Init;
    Raw.Description.Init_BPP32_B8G8R8A8_BIO_TTB(CDGLYPH_CAP_SIZE,
      CDGLYPH_CAP_SIZE);
    Raw.CreateData(True);
    CDGlyphScratch := TLazIntfImage.Create(0, 0);
    CDGlyphScratch.SetRawImage(Raw);
    CDGlyphScratchDrawer := TIntfFreeTypeDrawer.Create(CDGlyphScratch);
  end;
  for Y := 0 to CDGLYPH_CAP_SIZE - 1 do
    FillChar(PByte(CDGlyphScratch.GetDataLineStart(Y))^, CDGLYPH_CAP_SIZE * 4, 0);
  CDGlyphScratchDrawer.DrawText(ACharStr, AFont, CDGLYPH_CAP_HALF,
    CDGLYPH_CAP_HALF, FPColor($FFFF, $FFFF, $FFFF, $FFFF));
  AOff := CDGlyphScratch.DataDescription.AlphaShift div 8;
  MinX := CDGLYPH_CAP_SIZE; MinY := CDGLYPH_CAP_SIZE;
  MaxX := 0; MaxY := 0;
  for Y := 0 to CDGLYPH_CAP_SIZE - 1 do
  begin
    P := PByte(CDGlyphScratch.GetDataLineStart(Y));
    for X := 0 to CDGLYPH_CAP_SIZE - 1 do
      if P[X * 4 + AOff] <> 0 then
      begin
        if X < MinX then MinX := X;
        if X >= MaxX then MaxX := X + 1;
        if Y < MinY then MinY := Y;
        if Y >= MaxY then MaxY := Y + 1;
      end;
  end;
  E := TCDGlyphCacheEntry.Create;
  if AGlyphIndex >= 0 then
    E.Advance := AFont.Glyph[AGlyphIndex].Advance
  else
    E.Advance := 0;
  if MaxX <= MinX then
  begin
    E.Width := 0; E.Height := 0;
    E.Left := 0; E.Top := 0;
  end
  else
  begin
    E.Left := MinX - CDGLYPH_CAP_HALF;
    E.Top := MinY - CDGLYPH_CAP_HALF;
    E.Width := MaxX - MinX;
    E.Height := MaxY - MinY;
    SetLength(E.Alpha, E.Width * E.Height);
    for Y := 0 to E.Height - 1 do
    begin
      P := PByte(CDGlyphScratch.GetDataLineStart(MinY + Y));
      for X := 0 to E.Width - 1 do
        E.Alpha[Y * E.Width + X] := P[(MinX + X) * 4 + AOff];
    end;
  end;
  Result := E;
end;

{ Exact floor(V / 255) for 0 <= V <= 65025 without a hardware division. }
function CDDiv255(V: LongInt): LongInt; inline;
begin
  Result := (V + 1 + (V shr 8)) shr 8;
end;

function CDDiv255Round(V: LongInt): LongInt; inline;
var
  W: LongInt;
begin
  W := V + 128;
  Result := (W + (W shr 8)) shr 8;
end;

procedure CDGlyphBlit(ADrawer: TIntfFreeTypeDrawer; E: TCDGlyphCacheEntry;
  AX, AY: Integer; const AColor: TFPColor);
var
  D: TRawImageDescription;
  Dst, Src, P: PByte;
  R8, G8, B8, A8, Ca, Inv, Gx, Gy, DX, DY, SX, SY, W, H: Integer;
  ROff, GOff, BOff, AOff: Integer;
  FastLayout, HasAlpha: Boolean;
begin
  if (E = nil) or (E.Width <= 0) or (E.Height <= 0) then Exit;
  D := ADrawer.Destination.DataDescription;
  ROff := D.RedShift div 8;
  GOff := D.GreenShift div 8;
  BOff := D.BlueShift div 8;
  AOff := D.AlphaShift div 8;
  FastLayout := False;
  R8 := AColor.red shr 8;
  G8 := AColor.green shr 8;
  B8 := AColor.blue shr 8;
  A8 := AColor.alpha shr 8;
  SX := 0; SY := 0;
  W := E.Width; H := E.Height;
  DX := AX; DY := AY;
  if DX < 0 then begin SX := -DX; Dec(W, -DX); DX := 0; end;
  if DY < 0 then begin SY := -DY; Dec(H, -DY); DY := 0; end;
  if DX + W > ADrawer.Destination.Width then
    W := ADrawer.Destination.Width - DX;
  if DY + H > ADrawer.Destination.Height then
    H := ADrawer.Destination.Height - DY;
  if (W <= 0) or (H <= 0) then Exit;
  { Fast path for the widgetset's BGRA32 canvases: byte order B,G,R,A,
    no per-channel index indirection. }
  FastLayout := (D.BitsPerPixel = 32) and (D.Format = ricfRGBA) and
    (ROff = 2) and (GOff = 1) and (BOff = 0) and (AOff = 3) and
    (D.AlphaPrec = 8);
  if FastLayout then
  begin
    if A8 = 255 then
    begin
      for Gy := 0 to H - 1 do
      begin
        Src := @E.Alpha[(SY + Gy) * E.Width + SX];
        P := PByte(ADrawer.Destination.GetDataLineStart(DY + Gy)) + DX * 4;
        for Gx := 0 to W - 1 do
        begin
          Ca := Src[Gx];
          if Ca = 255 then
          begin
            P[0] := B8; P[1] := G8; P[2] := R8; P[3] := 255;
          end
          else if Ca <> 0 then
          begin
            Inv := 255 - Ca;
            P[0] := CDDiv255Round(P[0] * Inv + B8 * Ca);
            P[1] := CDDiv255Round(P[1] * Inv + G8 * Ca);
            P[2] := CDDiv255Round(P[2] * Inv + R8 * Ca);
            P[3] := 255;
          end;
          Inc(P, 4);
        end;
      end;
      Exit;
    end;
    for Gy := 0 to H - 1 do
    begin
      Src := @E.Alpha[(SY + Gy) * E.Width + SX];
      P := PByte(ADrawer.Destination.GetDataLineStart(DY + Gy)) + DX * 4;
      for Gx := 0 to W - 1 do
      begin
        Ca := CDDiv255(Src[Gx] * A8);
        if Ca <> 0 then
        begin
          if Ca >= 255 then
          begin
            P[0] := B8; P[1] := G8; P[2] := R8;
          end
          else
          begin
            Inv := 255 - Ca;
            P[0] := CDDiv255Round(P[0] * Inv + B8 * Ca);
            P[1] := CDDiv255Round(P[1] * Inv + G8 * Ca);
            P[2] := CDDiv255Round(P[2] * Inv + R8 * Ca);
          end;
          P[3] := 255;
        end;
        Inc(P, 4);
      end;
    end;
    Exit;
  end;
  HasAlpha := D.AlphaPrec = 8;
  for Gy := 0 to H - 1 do
  begin
    Src := @E.Alpha[(SY + Gy) * E.Width + SX];
    Dst := PByte(ADrawer.Destination.GetDataLineStart(DY + Gy)) + DX * 4;
    for Gx := 0 to W - 1 do
    begin
      Ca := CDDiv255(Src[Gx] * A8);
      if Ca <> 0 then
      begin
        P := Dst + Gx * 4;
        if Ca >= 255 then
        begin
          P[ROff] := R8; P[GOff] := G8; P[BOff] := B8;
          if HasAlpha then P[AOff] := 255;
        end
        else
        begin
          Inv := 255 - Ca;
          P[ROff] := CDDiv255Round(P[ROff] * Inv + R8 * Ca);
          P[GOff] := CDDiv255Round(P[GOff] * Inv + G8 * Ca);
          P[BOff] := CDDiv255Round(P[BOff] * Inv + B8 * Ca);
          if HasAlpha then P[AOff] := 255;
        end;
      end;
    end;
  end;
end;

function CDWLFontBucket(AFont: TFreeTypeFont): TCDGlyphFontCache;
const
  BUCKET_CACHE = 4;
var
  FontPrefix: string;
  I, J: Integer;
begin
  { The font objects live in the process-wide font caches, so a small
    pointer-keyed memo keeps the common case (same face+size painted over and
    over) free of the string key construction and TStringList lookup: those
    cost ~0.24 ms each on ARM32. }
  for J := 0 to BUCKET_CACHE - 1 do
    if (CDBucketFonts[J] = AFont) and (CDBucketList[J] <> nil) then
      Exit(CDBucketList[J]);
  if CDGlyphFonts = nil then
  begin
    CDGlyphFonts := TStringList.Create;
    CDGlyphFonts.Sorted := True;
    CDGlyphFonts.Duplicates := dupIgnore;
  end;
  FontPrefix := AFont.Name + '/' + IntToStr(Round(AFont.SizeInPixels * 10)) +
    '/' + IntToStr(Ord(AFont.Quality)) + '/' + IntToStr(Ord(AFont.Hinted));
  I := CDGlyphFonts.IndexOf(FontPrefix);
  if I >= 0 then
    Result := TCDGlyphFontCache(CDGlyphFonts.Objects[I])
  else
  begin
    Result := TCDGlyphFontCache.Create;
    CDGlyphFonts.AddObject(FontPrefix, Result);
  end;
  for J := BUCKET_CACHE - 1 downto 1 do
  begin
    CDBucketFonts[J] := CDBucketFonts[J - 1];
    CDBucketList[J] := CDBucketList[J - 1];
  end;
  CDBucketFonts[0] := AFont;
  CDBucketList[0] := Result;
end;

function CDWLIsLatinLetter(C: Integer): Boolean; inline;
begin
  Result := ((C >= Ord('A')) and (C <= Ord('Z'))) or
    ((C >= Ord('a')) and (C <= Ord('z')));
end;

{ Advance width of one codepoint, cached per face bucket.  Reading the
  metrics through AFont.Glyph avoids the per-character string allocations and
  kerning lookups of TFreeTypeFont.TextWidth. }
function CDWLAdvanceOf(AFont: TFreeTypeFont; ABucket: TCDGlyphFontCache;
  ACodepoint: Integer): Single;
var
  GlyphIndex: Integer;
  G: TFreeTypeGlyph;
begin
  if ABucket.FindAdvance(LongWord(ACodepoint), Result) then Exit;
  Result := 0;
  try
    GlyphIndex := AFont.CharIndex[ACodepoint];
    if GlyphIndex >= 0 then
    begin
      G := AFont.Glyph[GlyphIndex];
      if G <> nil then
        Result := G.Advance;
    end;
  except
    Result := 0;
  end;
  ABucket.AddAdvance(LongWord(ACodepoint), Result);
end;

function CDWLDrawTextCached(ADrawer: TIntfFreeTypeDrawer;
  const S: string; AFont: TFreeTypeFont; X, Y: Single; AColor: TFPColor): Single;
var
  P: PChar;
  CharLen, Codepoint, GlyphIndex, Left, I: Integer;
  PenX, CorrX: Single;
  PrevCharcode: Integer;
  E: TCDGlyphCacheEntry;
  CharStr: string;
  FC: TCDGlyphFontCache;
begin
  Result := 0;
  if (S = '') or (AFont = nil) then Exit;
  if AFont.ClearType or (AFont.Orientation <> 0) or
     (AFont.SizeInPixels > 96) or
     AFont.UnderlineDecoration or AFont.StrikeOutDecoration or
     Assigned(AFont.OnRenderText) or
     (ADrawer.Destination = nil) or
     (not CDFTDirectPixelAccess(ADrawer.Destination)) then
  begin
    ADrawer.DrawText(S, AFont, X, Y, AColor);
    Result := AFont.TextWidth(S);
    Exit;
  end;
  if CDGlyphTotal > 4096 then
  begin
    for I := 0 to CDGlyphFonts.Count - 1 do
      CDGlyphFonts.Objects[I].Free;
    CDGlyphFonts.Clear;
    CDGlyphTotal := 0;
    for I := 0 to High(CDBucketFonts) do
    begin
      CDBucketFonts[I] := nil;
      CDBucketList[I] := nil;
    end;
  end;
  FC := CDWLFontBucket(AFont);
  PenX := X;
  PrevCharcode := -1;
  P := @S[1];
  Left := Length(S);
  while Left > 0 do
  begin
    Codepoint := UTF8CodepointToUnicode(P, CharLen);
    if CharLen <= 0 then Break;
    Dec(Left, CharLen);
    E := FC.Find(LongWord(Codepoint));
    if E = nil then
    begin
      GlyphIndex := AFont.CharIndex[Codepoint];
      SetString(CharStr, P, CharLen);
      E := CDGlyphBuild(AFont, CharStr, GlyphIndex);
      if E = nil then
      begin
        { Uncached glyph (e.g. oversized): fall back for the whole run. }
        ADrawer.DrawText(S, AFont, X, Y, AColor);
        Result := AFont.TextWidth(S);
        Exit;
      end;
      FC.Add(LongWord(Codepoint), E);
      Inc(CDGlyphTotal);
    end;
    CDGlyphBlit(ADrawer, E, Round(PenX) + E.Left, Round(Y) + E.Top, AColor);
    CorrX := E.Advance;
    { Kerning only matters between Latin letters; skipping the lookup for
      CJK/digits/punctuation avoids EasyLazFreeType's large fallback tables
      on every character of every timer-tick caption. }
    if AFont.KerningEnabled and (PrevCharcode >= 0) and
       (PrevCharcode < 128) and (Codepoint < 128) and
       CDWLIsLatinLetter(PrevCharcode) and CDWLIsLatinLetter(Codepoint) then
      CorrX := CorrX + Round(AFont.CharKerning[PrevCharcode, Codepoint].Kerning.x);
    PenX := PenX + CorrX;
    PrevCharcode := Codepoint;
    Inc(P, CharLen);
  end;
  Result := PenX - X;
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
    CDWLDrawTextCached(ADrawer, S, AMainFont, X, Y, AColor);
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
      PenX := PenX + CDWLDrawTextCached(ADrawer, Run, AAsciiFont, PenX, Y, AColor)
    else
      PenX := PenX + CDWLDrawTextCached(ADrawer, Run, AMainFont, PenX, Y, AColor);
  end;
end;

{ Text measurement must use the same font split as the drawing paths. Otherwise
  a CJK face with no ASCII cmap reports an almost-zero width for captions like
  "TabSheet2" and customdrawn lays tabs out too narrow; and a CJK-first face
  reports full-width advances for Latin, which over-measures English text.
  Advances come from the same per-face cache the renderer uses, so measuring
  a caption no longer walks FreeType's kerning tables for every character. }
function CDWLTextWidth(AFont: TFreeTypeFont; const S: string): Single;
var
  AsciiFont: TFreeTypeFont;
  MainBucket, AsciiBucket: TCDGlyphFontCache;
  P: PChar;
  CharLen, Codepoint, PrevCharcode: Integer;
  IsLatin: Boolean;
  W: Single;
begin
  Result := 0;
  if (AFont = nil) or (S = '') then Exit;
  MainBucket := CDWLFontBucket(AFont);
  AsciiFont := nil;
  AsciiBucket := nil;
  if CDWLFontIsCJKFirst(AFont) then
  begin
    AsciiFont := CDWLGetAsciiFontFor(Round(AFont.SizeInPoints));
    if AsciiFont <> nil then
      AsciiBucket := CDWLFontBucket(AsciiFont);
  end;
  P := PChar(S);
  PrevCharcode := -1;
  while P^ <> #0 do
  begin
    Codepoint := UTF8CodepointToUnicode(P, CharLen);
    if CharLen <= 0 then Break;
    Inc(P, CharLen);
    IsLatin := Codepoint < 128;
    if (AsciiFont <> nil) and IsLatin then
    begin
      W := CDWLAdvanceOf(AsciiFont, AsciiBucket, Codepoint);
      if AsciiFont.KerningEnabled and (PrevCharcode >= 0) and
         (PrevCharcode < 128) and CDWLIsLatinLetter(PrevCharcode) and
         CDWLIsLatinLetter(Codepoint) then
        W := W + Round(AsciiFont.CharKerning[PrevCharcode, Codepoint].Kerning.x);
    end
    else
    begin
      W := CDWLAdvanceOf(AFont, MainBucket, Codepoint);
      if (AsciiFont = nil) and AFont.KerningEnabled and (PrevCharcode >= 0) and
         (PrevCharcode < 128) and (Codepoint < 128) and
         CDWLIsLatinLetter(PrevCharcode) and CDWLIsLatinLetter(Codepoint) then
        W := W + Round(AFont.CharKerning[PrevCharcode, Codepoint].Kerning.x);
    end;
    Result := Result + W;
    PrevCharcode := Codepoint;
  end;
end;

{ Longest prefix of S whose width stays within AMaxWidth, walked once over
  the codepoints with the cached advances instead of measuring each character
  through CDWLTextWidth (which allocated a string per glyph). }
function CDWLClipToWidth(AFont: TFreeTypeFont; const S: string;
  AMaxWidth: Single): string;
var
  AsciiFont: TFreeTypeFont;
  MainBucket, AsciiBucket: TCDGlyphFontCache;
  P, Base, Cut: PChar;
  CharLen, Codepoint, PrevCharcode: Integer;
  IsLatin: Boolean;
  W, Total: Single;
begin
  Result := '';
  if (AFont = nil) or (S = '') or (AMaxWidth <= 0) then Exit;
  MainBucket := CDWLFontBucket(AFont);
  AsciiFont := nil;
  AsciiBucket := nil;
  if CDWLFontIsCJKFirst(AFont) then
  begin
    AsciiFont := CDWLGetAsciiFontFor(Round(AFont.SizeInPoints));
    if AsciiFont <> nil then
      AsciiBucket := CDWLFontBucket(AsciiFont);
  end;
  Base := PChar(S);
  P := Base;
  Cut := Base;
  PrevCharcode := -1;
  Total := 0;
  while P^ <> #0 do
  begin
    Codepoint := UTF8CodepointToUnicode(P, CharLen);
    if CharLen <= 0 then Break;
    IsLatin := Codepoint < 128;
    if (AsciiFont <> nil) and IsLatin then
    begin
      W := CDWLAdvanceOf(AsciiFont, AsciiBucket, Codepoint);
      if AsciiFont.KerningEnabled and (PrevCharcode >= 0) and
         (PrevCharcode < 128) and CDWLIsLatinLetter(PrevCharcode) and
         CDWLIsLatinLetter(Codepoint) then
        W := W + Round(AsciiFont.CharKerning[PrevCharcode, Codepoint].Kerning.x);
    end
    else
    begin
      W := CDWLAdvanceOf(AFont, MainBucket, Codepoint);
      if (AsciiFont = nil) and AFont.KerningEnabled and (PrevCharcode >= 0) and
         (PrevCharcode < 128) and (Codepoint < 128) and
         CDWLIsLatinLetter(PrevCharcode) and CDWLIsLatinLetter(Codepoint) then
        W := W + Round(AFont.CharKerning[PrevCharcode, Codepoint].Kerning.x);
    end;
    Inc(P, CharLen);
    if Total + W > AMaxWidth then Break;
    Total := Total + W;
    Cut := P;
    PrevCharcode := Codepoint;
  end;
  if Cut > Base then
    SetString(Result, Base, Integer(Cut - Base));
end;

procedure WLDualTextOut(ACanvas: TLazCanvas; X, Y: Integer;
  const S: string; const AMainFontPath: string; APointSize: Integer;
  AColor: TFPColor);
var
  Drawer: TIntfFreeTypeDrawer;
  MainFont, AsciiFont: TFreeTypeFont;
  SplitLatin: Boolean;
  Raw: TRawImage;
  Temp, DstImg: TLazIntfImage;
  TxtW, Asc, Desc, Bl, Bt, Br, Bb, Al, At, Ar, Ab, Row: Integer;
begin
  if (S = '') or (AMainFontPath = '') or (ACanvas.Image = nil) then Exit;
  { Grayscale antialiasing instead of ClearType: the subpixel rasterizer
    in EasyLazFreeType occasionally emits a doubled-height stem for glyphs
    with wide outlines (capital W, y) at small sizes, which shows up as a
    stray diagonal stroke in the title bar. Grayscale AA renders those
    glyphs correctly and is visually indistinguishable at UI sizes. }
  MainFont := CDWLGetMainFontFor(AMainFontPath, APointSize);
  if MainFont = nil then Exit;
  if DRClipOn then
  begin
    { Clipped text (window drag / menu-bar hover compose): rasterise into a
      small temporary image holding the destination pixels inside the clip
      rectangle, so glyphs are only blended where they remain visible. }
    TxtW := CDWLTextWidthOf(AMainFontPath, APointSize, S);
    Asc := CDWLFontAscentOf(AMainFontPath, APointSize);
    if Asc <= 0 then Asc := APointSize * 2;
    Desc := CDWLFontLineHeightOf(AMainFontPath, APointSize) - Asc;
    if Desc < 0 then Desc := 4;
    Bl := X - 2;
    Bt := Y - Asc - 2;
    Br := X + TxtW + 4;
    Bb := Y + Desc + 2;
    Al := Bl;
    if Al < DRClipL then Al := DRClipL;
    At := Bt;
    if At < DRClipT then At := DRClipT;
    Ar := Br;
    if Ar > DRClipR then Ar := DRClipR;
    Ab := Bb;
    if Ab > DRClipB then Ab := DRClipB;
    DstImg := TLazIntfImage(ACanvas.Image);
    if Al < 0 then Al := 0;
    if At < 0 then At := 0;
    if Ar > DstImg.Width then Ar := DstImg.Width;
    if Ab > DstImg.Height then Ab := DstImg.Height;
    if (Al >= Ar) or (At >= Ab) then Exit;
    Raw.Init;
    Raw.Description.Init_BPP32_B8G8R8A8_BIO_TTB(Ar - Al, Ab - At);
    Raw.CreateData(True);
    Temp := TLazIntfImage.Create(Raw, True);
    try
      for Row := At to Ab - 1 do
        Move(PByte(PtrUInt(DstImg.GetDataLineStart(Row)) + PtrUInt(Al) * 4)^,
          PByte(Temp.GetDataLineStart(Row - At))^, (Ar - Al) * 4);
      Drawer := TIntfFreeTypeDrawer.Create(Temp);
      try
        SplitLatin := CDWLFontIsCJKFirst(MainFont);
        AsciiFont := nil;
        if SplitLatin then
        begin
          AsciiFont := CDWLGetAsciiFontFor(APointSize);
          SplitLatin := AsciiFont <> nil;
        end;
        CDWLDrawTextRuns(Drawer, X - Al, Y - At, S, MainFont, AsciiFont,
          AColor, SplitLatin);
      finally
        Drawer.Free;
      end;
      for Row := At to Ab - 1 do
        Move(PByte(Temp.GetDataLineStart(Row - At))^,
          PByte(PtrUInt(DstImg.GetDataLineStart(Row)) + PtrUInt(Al) * 4)^,
          (Ar - Al) * 4);
    finally
      Temp.Free;
    end;
    Exit;
  end;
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
        CDWidgetset.DRRequestFullRepaint;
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
        CDWidgetset.DRRequestFullRepaint;
      end;

    SW_MINIMIZE:
      begin
        WI.Minimized := True;
        WI.Visible := False;
        CDWidgetset.DRRequestFullRepaint;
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
