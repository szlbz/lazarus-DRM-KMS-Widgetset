{ Local modifications by Qiufeng, DRM/KMS Widgetset Maintainer (QQ: 315795176),
  2026-12-01. Upstream original copyright stays with its respective authors.
  See docs/04-Source-Provenance-and-Acknowledgment.md. }
unit drmkmsime;

{$mode objfpc}{$H+}

{ Built-in pinyin input method for the DRM/KMS widgetset.

  Why an in-process IME is needed here: ibus and fcitx deliver text to an
  application through the display server (XIM on X11, text-input-v3 on
  Wayland).  A DRM/KMS widgetset owns the scanout directly, so there is no
  display server to carry the protocol, and no panel window for the
  candidate list.  Rather than link a D-Bus stack and a panel toolkit, the
  widgetset implements the smallest useful substitute itself:

  - type pinyin letters, the widgetset draws the candidate strip in its own
    chrome (same direct-pixel path as the title bar and the cursor);
  - the chosen character goes to LCL through
    TWinControl.IntfUTF8KeyPress, which is the exact entry point the GTK,
    Win32 and Carbon widgetsets use for UTF-8 keyboard input.

  Two schemes:

  - pinyin   syllables over a..z, greedy-longest split so "zhong" is not
             read as "zho"+"ng";
  - wubi     the 86 layout: 1..4 letters, level-1/2 short codes offered
             before full codes, and 'z' as the wildcard (万能键) for a
             letter one has forgotten.  Pinyin is mixed in: letters that
             read as a pinyin syllable lead the strip and the wubi prefix
             matches wait behind a separator; letters that read as nothing
             ("wq", "ytsm") go the wubi way.  This is what 极点/QQ 五笔
             call 五笔拼音混输, and it is why "ni" finds 你 through pinyin
             even though "ni" is also the level-2 short code of 悄.

  Words: both schemes share a 48 000 entry word list (2..4 characters) with
  its pinyin and its wubi86 code, so "nihao" offers 你好 and "trwu" offers
  我们.  A word is one candidate and is committed in one go; the single
  character tables remain the fallback and fill the rest of the strip.

  Deliberate limits: no sentence-level input, no user dictionary, and each
  pinyin syllable is still confirmed on its own when no word matches -
  typing "nihao" asks for 你 first and 好 second if 你好 is not taken.

  Keys: Ctrl+Space toggles Chinese mode, Ctrl+Shift switches between
  pinyin and wubi, a..z compose, 1..9/0 pick a candidate, Space
  picks the first, Backspace deletes a letter, Enter commits the raw
  letters as English, Esc cancels. }

interface

uses
  SysUtils, Classes, LCLType, LazUTF8;

type
  TDRIMEKeyResult = (
    ikPass,       { not ours: let the normal key path run }
    ikHandled,    { consumed: LCL must not see this key }
    ikCommit,     { consumed, and DRIMEPendingCommit must be delivered as text }
    ikCommitPass  { deliver DRIMEPendingCommit, then let the key run as usual }
  );

  { Chinese input scheme.  English is not a scheme: it is simply the state
    with DRIMEChinese off, where every key goes straight to the control. }
  TDRIMEScheme = (imsPinyin, imsWubi);

const
  DRIME_PAGE_SIZE = 9;
  { Wubi86 is a four-key layout: a fifth letter means the user is typing
    pinyin behind the code, not extending it. }
  CD_WUBI_MAXCODE = 4;

var
  { Chinese mode is active; letters are captured instead of typed through. }
  DRIMEChinese: Boolean = False;
  { Pinyin or wubi, remembered across Chinese/English toggles. }
  DRIMEScheme: TDRIMEScheme = imsPinyin;
  { Trace every key the IME sees (DRMKMS_IME_LOG=1); used to check the
    evdev -> character mapping on new hardware. }
  DRIMELog: Boolean = False;
  { Lowercase ASCII letters typed for the composition in progress. }
  DRIMEPreedit: string = '';
  { Candidate characters for the current syllable, one per entry. }
  DRIMECandidates: TStringList = nil;
  { 0-based candidate page. }
  DRIMEPage: Integer = 0;
  { Where the wubi candidates sit inside the strip and how many there are.
    Only the wubi scheme fills this in - the renderer puts a separator
    around the group so the user can see which numbered slot came from
    which table.  DRIMEWubiStart is -1 when the strip holds no wubi
    candidates. }
  DRIMEWubiStart: Integer = -1;
  DRIMEWubiCount: Integer = 0;
  { Valid when DRIMEKey returns ikCommit. }
  DRIMEPendingCommit: string = '';

procedure DRIMEInit;
procedure DRIMEFinalise;
procedure DRIMEToggle;
procedure DRIMECancel;

{ Feed one key event.  ACh is the ASCII character the key would produce
  (0 for keys that produce none). }
function DRIMEKey(AVK: Word; ACh: Char; ACtrl, AAlt: Boolean): TDRIMEKeyResult;

{ Syllable currently being looked up, e.g. 'ni'. }
function DRIMECurrentSyllable: string;
{ Letters already typed but not part of the current syllable. }
function DRIMETail: string;
{ How many letters candidate AIndex consumes when it is committed.  The
  wubi entries eat the whole code, the pinyin entries only their syllable,
  which is what makes mixing them in one strip possible. }
function DRIMECandidateLen(AIndex: Integer): Integer;
{ Candidate range visible on the current page. }
function DRIMEPageStart: Integer;
function DRIMEPageCount: Integer;
{ Human readable scheme name, for the demo's status line and the log. }
function DRIMESchemeName: string;

implementation

uses
  drmkmspinyin, drmkmswubi, drmkmsphrase;

var
  FSyllable: string = '';
  FConsumed: Integer = 0;
  { Letters consumed by each entry of DRIMECandidates, in parallel. }
  FCandLens: array of Integer;
  { Scratch list for the phrase lookups; reused so a keystroke allocates
    nothing. }
  FPhraseBuf: TStringList = nil;

procedure DRIMEClearCandidates;
begin
  if DRIMECandidates = nil then
    DRIMECandidates := TStringList.Create;
  DRIMECandidates.Clear;
  SetLength(FCandLens, 0);
end;

{ Append whole words, each consuming AConsumed letters.  A word is one
  candidate: it goes to the strip as typed and is committed in one go. }
procedure DRIMEAddWords(AWords: TStrings; AConsumed: Integer);
var
  I: Integer;
begin
  if (AWords = nil) or (DRIMECandidates = nil) then Exit;
  for I := 0 to AWords.Count - 1 do
    if DRIMECandidates.IndexOf(AWords[I]) < 0 then
    begin
      DRIMECandidates.Add(AWords[I]);
      SetLength(FCandLens, DRIMECandidates.Count);
      FCandLens[DRIMECandidates.Count - 1] := AConsumed;
    end;
end;

{ Append the characters of AChars, each consuming AConsumed letters.

  The same character can be reachable through both tables - wubi "wq" and
  pinyin "wo" both lead to 我 in some codes - so an entry that repeats a
  character already offered for the very same number of letters is dropped:
  it would only take up a numbered slot without giving a new choice. }
procedure DRIMEAddCandidates(const AChars: string; AConsumed: Integer);
var
  I, J, N: Integer;
  C: string;
begin
  if DRIMECandidates = nil then
    DRIMECandidates := TStringList.Create;
  N := UTF8Length(AChars);
  for I := 1 to N do
  begin
    C := UTF8Copy(AChars, I, 1);
    J := DRIMECandidates.IndexOf(C);
    if (J >= 0) and (J < Length(FCandLens)) and (FCandLens[J] = AConsumed) then
      Continue;
    DRIMECandidates.Add(C);
    SetLength(FCandLens, DRIMECandidates.Count);
    FCandLens[DRIMECandidates.Count - 1] := AConsumed;
  end;
end;

{ Append everything the wubi tables know about APreedit: the characters
  whose code starts with it, then words whose code starts with it.  The word
  lookup is a prefix match for every code length, not just a full four-letter
  code: an incomplete "klw" must offer 别人/中国人/跨国公司/... rather than
  "(无此五笔码)".  The external 五笔外挂输入法 does the same thing with
  Copy(code, 1, Length(typed)).  Single characters lead so a valid short code
  still types its character with Space; the words follow and take the
  numbered slots the user asked to reserve for phrases. }
procedure DRIMEAddWubiPart(const APreedit: string);
var
  Chars: string;
begin
  if DRWubiPrefix(APreedit, Chars, 60) then
    DRIMEAddCandidates(Chars, Length(APreedit));
  FPhraseBuf.Clear;
  if DRPhraseByWubiPrefix(APreedit, FPhraseBuf, DRIME_PAGE_SIZE) then
    DRIMEAddWords(FPhraseBuf, Length(APreedit));
end;

{ The pinyin side: a word that is spelled exactly like this, then the
  characters of the syllable the string starts with, then - so a bare prefix
  is never shown as "无此拼音" - one character from every other syllable
  that begins with the typed letters.  Returns the number of letters the
  exact syllable takes (0 when the string starts with no complete syllable). }
function DRIMEAddPinyinPart(const APreedit: string): Integer;
var
  Chars, PrefixChars: string;
begin
  FPhraseBuf.Clear;
  if DRPhraseByPinyin(APreedit, FPhraseBuf, DRIME_PAGE_SIZE) then
    DRIMEAddWords(FPhraseBuf, Length(APreedit));
  Result := 0;
  if DRPinyinPrefix(APreedit, Result, Chars) then
    DRIMEAddCandidates(Chars, Result)
  else
    Result := 0;
  { Prefix matching: "f" offers fa/fan/fang/fei/fen/... leading characters
    instead of an empty strip.  Each such candidate consumes the whole
    preedit, because the user did type all of those letters. }
  PrefixChars := DRPinyinPrefixChars(APreedit,
    DRIME_PAGE_SIZE - DRIMECandidates.Count);
  if PrefixChars <> '' then
    DRIMEAddCandidates(PrefixChars, Length(APreedit));
end;

{ Recompute syllable + candidates from DRIMEPreedit. }
procedure DRIMERefresh;
var
  Consumed: Integer;
  Chars: string;
  WubiFirst: Boolean;
begin
  FSyllable := '';
  FConsumed := 0;
  DRIMEWubiStart := -1;
  DRIMEWubiCount := 0;
  DRIMEClearCandidates;
  if DRIMEPreedit = '' then Exit;

  case DRIMEScheme of
    imsWubi:
      begin
        { Wubi with pinyin mixed in (五笔拼音混输).  The order decides what
          the space bar picks, so it follows what the typist is most likely
          doing.  When the letters read as a pinyin syllable the pinyin
          candidates lead and the wubi prefix matches wait behind the
          separator; when they read as nothing ("wq", "ytsm") or are a full
          four-key code the wubi candidates lead.  Plain "wubi first" would
          be worse: "ni" is the level-2 short code of 悄, so it would send
          悄 before 你. }
        FConsumed := Length(DRIMEPreedit);
        FSyllable := DRIMEPreedit;
        WubiFirst := (Length(DRIMEPreedit) = CD_WUBI_MAXCODE) or
          (not DRPinyinPrefix(DRIMEPreedit, Consumed, Chars));
        if WubiFirst then
        begin
          DRIMEWubiStart := 0;
          DRIMEAddWubiPart(DRIMEPreedit);
          DRIMEWubiCount := DRIMECandidates.Count;
          DRIMEAddPinyinPart(DRIMEPreedit);
        end
        else
        begin
          DRIMEAddPinyinPart(DRIMEPreedit);
          DRIMEWubiStart := DRIMECandidates.Count;
          DRIMEAddWubiPart(DRIMEPreedit);
          DRIMEWubiCount := DRIMECandidates.Count - DRIMEWubiStart;
          if DRIMEWubiCount = 0 then DRIMEWubiStart := -1;
        end;
        FConsumed := Length(DRIMEPreedit);
      end;

    else { imsPinyin }
      begin
        { The whole string is looked up as one word first: "nihao" must
          offer 你好 before it falls back to 你 + a second syllable. }
        FConsumed := Length(DRIMEPreedit);
        FSyllable := DRIMEPreedit;
        Consumed := DRIMEAddPinyinPart(DRIMEPreedit);
        if Consumed > 0 then
        begin
          FConsumed := Consumed;
          FSyllable := Copy(DRIMEPreedit, 1, Consumed);
        end;
      end;
  end;
end;

procedure DRIMEInit;
begin
  if DRIMECandidates = nil then
    DRIMECandidates := TStringList.Create;
  if FPhraseBuf = nil then
    FPhraseBuf := TStringList.Create;
  DRIMEPreedit := '';
  FSyllable := '';
  FConsumed := 0;
  DRIMEPage := 0;
  DRIMEPendingCommit := '';
  DRIMERefresh;
end;

procedure DRIMEFinalise;
begin
  FreeAndNil(DRIMECandidates);
  FreeAndNil(FPhraseBuf);
  SetLength(FCandLens, 0);
  DRIMEPreedit := '';
  FSyllable := '';
  FConsumed := 0;
  DRIMEWubiStart := -1;
  DRIMEWubiCount := 0;
  DRIMEPendingCommit := '';
end;

procedure DRIMEToggle;
begin
  { Any mode switch discards an unfinished composition.  Otherwise the
    candidate strip would still show letters typed in the old mode, e.g.
    "sd" after pressing the soft keyboard's 中/英 key. }
  DRIMECancel;
  DRIMEChinese := not DRIMEChinese;
end;

procedure DRIMECancel;
begin
  DRIMEPreedit := '';
  DRIMEPage := 0;
  DRIMERefresh;
end;

function DRIMECurrentSyllable: string;
begin
  Result := FSyllable;
end;

function DRIMECandidateLen(AIndex: Integer): Integer;
begin
  if (AIndex >= 0) and (AIndex < Length(FCandLens)) then
    Result := FCandLens[AIndex]
  else
    Result := FConsumed;
  if Result <= 0 then Result := FConsumed;
end;

function DRIMESchemeName: string;
begin
  case DRIMEScheme of
    imsWubi: Result := '五笔86';
    else Result := '拼音';
  end;
end;

{ Longest accepted composition.  A wubi code is at most four letters, but
  the scheme mixes pinyin in, and a pinyin word like "nihao" runs five -
  so the cap stays high for both schemes and the four-key decision is left
  to the WubiFirst test in DRIMERefresh: at four letters the wubi
  candidates lead, beyond it the letters can only be pinyin (or a stale
  composition the user is backing out of). }
function DRIMEMaxCode: Integer;
begin
  Result := 24;
end;

function DRIMETail: string;
begin
  Result := Copy(DRIMEPreedit, FConsumed + 1, MaxInt);
end;

function DRIMEPageStart: Integer;
begin
  Result := DRIMEPage * DRIME_PAGE_SIZE;
end;

function DRIMEPageCount: Integer;
begin
  if DRIMECandidates = nil then Exit(0);
  Result := DRIMECandidates.Count - DRIMEPageStart;
  if Result < 0 then Result := 0;
  if Result > DRIME_PAGE_SIZE then Result := DRIME_PAGE_SIZE;
end;

{ Commit candidate AIndex (0-based, absolute) and drop the letters it
  consumed.  In pinyin that is one syllable, so "nihao" turns into 你
  followed by a fresh candidate list for "hao"; in wubi it is the whole
  code.  The length is read from the candidate entry itself, which is how
  a wubi pick and a pinyin pick can live in the same strip. }
function DRIMECommitIndex(AIndex: Integer): Boolean;
var
  Ch: string;
  N: Integer;
begin
  Result := False;
  if (DRIMECandidates = nil) or (AIndex < 0) or
     (AIndex >= DRIMECandidates.Count) then Exit;
  Ch := DRIMECandidates[AIndex];
  N := DRIMECandidateLen(AIndex);
  DRIMEPendingCommit := Ch;
  DRIMEPreedit := Copy(DRIMEPreedit, N + 1, MaxInt);
  DRIMEPage := 0;
  DRIMERefresh;
  Result := True;
end;

function DRIMECommitFirst: Boolean;
begin
  Result := DRIMECommitIndex(DRIMEPageStart);
end;

function DRIMEKey(AVK: Word; ACh: Char; ACtrl, AAlt: Boolean): TDRIMEKeyResult;
var
  Wanted: Integer;
begin
  Result := ikHandled;
  DRIMEPendingCommit := '';

  { Ctrl+Space toggles the mode, also mid-composition. }
  if ACtrl and (AVK = VK_SPACE) then
  begin
    DRIMEToggle;
    Exit;
  end;

  { Ctrl+Shift switches between the two schemes while Chinese mode is on;
    in English mode it is an ordinary application shortcut. }
  if ACtrl and ((AVK = VK_SHIFT) or (AVK = VK_LSHIFT) or (AVK = VK_RSHIFT)) then
  begin
    if not DRIMEChinese then Exit(ikPass);
    if DRIMEScheme = imsPinyin then DRIMEScheme := imsWubi
    else DRIMEScheme := imsPinyin;
    DRIMECancel;
    Exit;
  end;

  { Every other accelerator belongs to the application.  Drop the pending
    composition first so the shortcut cannot run on stale state. }
  if ACtrl or AAlt then
  begin
    if DRIMEPreedit <> '' then DRIMECancel;
    Exit(ikPass);
  end;

  { Not composing yet. }
  if DRIMEPreedit = '' then
  begin
    if DRIMEChinese then
    begin
      if (ACh >= 'a') and (ACh <= 'z') then
      begin
        DRIMEPreedit := ACh;
        DRIMEPage := 0;
        DRIMERefresh;
        Exit;
      end;
      if (ACh >= 'A') and (ACh <= 'Z') then
      begin
        DRIMEPreedit := LowerCase(ACh);
        DRIMEPage := 0;
        DRIMERefresh;
        Exit;
      end;
    end;
    Exit(ikPass);
  end;

  { Composing. }
  case AVK of
    VK_ESCAPE:
      begin
        DRIMECancel;
        Exit;
      end;
    VK_BACK:
      begin
        if DRIMEPreedit <> '' then
          Delete(DRIMEPreedit, Length(DRIMEPreedit), 1);
        DRIMEPage := 0;
        DRIMERefresh;
        Exit;
      end;
    VK_RETURN:
      begin
        { Enter takes the letters literally: the user wants English. }
        DRIMEPendingCommit := DRIMEPreedit;
        DRIMEPreedit := '';
        DRIMERefresh;
        Exit(ikCommit);
      end;
    VK_SPACE:
      begin
        if DRIMECommitFirst then Exit(ikCommit);
        Exit;
      end;
    VK_PRIOR:
      begin
        if DRIMEPage > 0 then Dec(DRIMEPage);
        Exit;
      end;
    VK_NEXT:
      begin
        if (DRIMEPage + 1) * DRIME_PAGE_SIZE < DRIMECandidates.Count then
          Inc(DRIMEPage);
        Exit;
      end;
  end;

  { Page with '-' / '=' as well; cheaper than reaching for PageUp/Down. }
  if ACh = '-' then
  begin
    if DRIMEPage > 0 then Dec(DRIMEPage);
    Exit;
  end;
  if ACh = '=' then
  begin
    if (DRIMEPage + 1) * DRIME_PAGE_SIZE < DRIMECandidates.Count then
      Inc(DRIMEPage);
    Exit;
  end;

  { Digits pick a candidate off the current page; 0 is the tenth. }
  if (ACh >= '1') and (ACh <= '9') then
  begin
    Wanted := DRIMEPageStart + (Ord(ACh) - Ord('1'));
    if (Wanted < DRIMEPageStart + DRIMEPageCount) and
       DRIMECommitIndex(Wanted) then Exit(ikCommit);
    Exit;
  end;
  if ACh = '0' then
  begin
    Wanted := DRIMEPageStart + 9;
    if DRIMECommitIndex(Wanted) then Exit(ikCommit);
    Exit;
  end;

  { More letters: extend the composition. }
  if (ACh >= 'a') and (ACh <= 'z') then
  begin
    if Length(DRIMEPreedit) < DRIMEMaxCode then
    begin
      DRIMEPreedit := DRIMEPreedit + ACh;
      DRIMEPage := 0;
      DRIMERefresh;
    end;
    Exit;
  end;
  if (ACh >= 'A') and (ACh <= 'Z') then
  begin
    if Length(DRIMEPreedit) < DRIMEMaxCode then
    begin
      DRIMEPreedit := DRIMEPreedit + LowerCase(ACh);
      DRIMEPage := 0;
      DRIMERefresh;
    end;
    Exit;
  end;

  { Anything else (punctuation, function keys): flush the composition with
    its first candidate, then let the key itself run, so "ni," produces
    你, instead of swallowing the comma. }
  if (DRIMECandidates.Count > 0) and DRIMECommitFirst then
    Exit(ikCommitPass);
  DRIMECancel;
  Result := ikPass;
end;

initialization
  DRIMELog := GetEnvironmentVariable('DRMKMS_IME_LOG') <> '';
  DRIMEInit;
end.
