{ Local modifications by Qiufeng, DRM/KMS Widgetset Maintainer (QQ: 315795176),
  2026-12-01. Upstream original copyright stays with its respective authors.
  See docs/04-Source-Provenance-and-Acknowledgment.md. }
{ =============================================================================
  Minimal SQLite 3 wrapper for the DRM/KMS demo.

  The FPC sqlite3 unit links against -lsqlite3, which cannot be satisfied
  when cross-compiling from a Windows host (no target sysroot), and the
  sqlite3dyn helper refused to load the runtime soname on the test machine.
  This unit therefore dlopen()s libsqlite3 itself and binds only the eight
  entry points the demo needs.  A target without SQLite reports an error
  instead of failing to load the demo.
  ============================================================================= }
unit wlgui_sqlite;

{$mode objfpc}{$H+}
{$codepage utf8}

interface

uses
  Classes, SysUtils, dynlibs;

const
  SQLITE_OK = 0;
  SQLITE_ROW = 100;
  SQLITE_NULL = 5;

type
  TDRDB = class
  private
    FDb: Pointer;
    FOpen: Boolean;
    FLib: TLibHandle;
    FLastError: string;
    FSqliteOpen: function(FileName: PAnsiChar; Db: PPointer): LongInt; cdecl;
    FSqliteClose: function(Db: Pointer): LongInt; cdecl;
    FSqliteExec: function(Db: Pointer; SQL: PAnsiChar; Cb, Arg: Pointer;
      ErrMsg: PPAnsiChar): LongInt; cdecl;
    FSqlitePrepare: function(Db: Pointer; SQL: PAnsiChar; N: LongInt;
      Stmt: PPointer; Tail: PPAnsiChar): LongInt; cdecl;
    FSqliteStep: function(Stmt: Pointer): LongInt; cdecl;
    FSqliteFinalize: function(Stmt: Pointer): LongInt; cdecl;
    FSqliteColumnCount: function(Stmt: Pointer): LongInt; cdecl;
    FSqliteColumnText: function(Stmt: Pointer; Col: LongInt): PAnsiChar; cdecl;
    FSqliteColumnType: function(Stmt: Pointer; Col: LongInt): LongInt; cdecl;
    FSqliteErrMsg: function(Db: Pointer): PAnsiChar; cdecl;
    FSqliteLastID: function(Db: Pointer): Int64; cdecl;
    FSqliteFree: procedure(P: Pointer); cdecl;
    function LoadSqlite: Boolean;
  public
    destructor Destroy; override;
    function Open(const AFileName: string): Boolean;
    procedure Close;
    function Exec(const ASQL: string): Boolean;
    { Runs a SELECT and appends one ' | '-joined line per row.  Returns the
      number of rows, or -1 on error. }
    function Query(const ASQL: string; ARows: TStrings): Integer;
    function LastInsertID: Int64;
    property IsOpen: Boolean read FOpen;
    property LastError: string read FLastError;
  end;

implementation

destructor TDRDB.Destroy;
begin
  Close;
  if FLib <> NilHandle then
  begin
    UnloadLibrary(FLib);
    FLib := NilHandle;
  end;
  inherited Destroy;
end;

function TDRDB.LoadSqlite: Boolean;
const
  Names: array[0..2] of string = ('libsqlite3.so.0', 'libsqlite3.so',
    'libsqlite3.so.0.8.6');
var
  I: Integer;
  L: TLibHandle;
  Missing: string;
begin
  Result := False;
  if FLib <> NilHandle then Exit(True);
  for I := 0 to High(Names) do
  begin
    L := dynlibs.LoadLibrary(Names[I]);
    if L = NilHandle then Continue;
    Missing := '';
    Pointer(FSqliteOpen) := GetProcedureAddress(L, 'sqlite3_open');
    Pointer(FSqliteClose) := GetProcedureAddress(L, 'sqlite3_close');
    Pointer(FSqliteExec) := GetProcedureAddress(L, 'sqlite3_exec');
    Pointer(FSqlitePrepare) := GetProcedureAddress(L, 'sqlite3_prepare_v2');
    Pointer(FSqliteStep) := GetProcedureAddress(L, 'sqlite3_step');
    Pointer(FSqliteFinalize) := GetProcedureAddress(L, 'sqlite3_finalize');
    Pointer(FSqliteColumnCount) := GetProcedureAddress(L, 'sqlite3_column_count');
    Pointer(FSqliteColumnText) := GetProcedureAddress(L, 'sqlite3_column_text');
    Pointer(FSqliteColumnType) := GetProcedureAddress(L, 'sqlite3_column_type');
    Pointer(FSqliteErrMsg) := GetProcedureAddress(L, 'sqlite3_errmsg');
    Pointer(FSqliteLastID) := GetProcedureAddress(L, 'sqlite3_last_insert_rowid');
    Pointer(FSqliteFree) := GetProcedureAddress(L, 'sqlite3_free');
    if (Pointer(FSqliteOpen) = nil) or (Pointer(FSqliteClose) = nil) or
       (Pointer(FSqliteExec) = nil) or (Pointer(FSqlitePrepare) = nil) or
       (Pointer(FSqliteStep) = nil) or (Pointer(FSqliteFinalize) = nil) or
       (Pointer(FSqliteColumnCount) = nil) or
       (Pointer(FSqliteColumnText) = nil) or (Pointer(FSqliteColumnType) = nil) or
       (Pointer(FSqliteErrMsg) = nil) then
    begin
      UnloadLibrary(L);
      Continue;
    end;
    FLib := L;
    Exit(True);
  end;
  FLastError := 'libsqlite3.so.0 / libsqlite3.so 均无法加载';
end;

function TDRDB.Open(const AFileName: string): Boolean;
var
  rc: LongInt;
begin
  Result := False;
  FLastError := '';
  if FOpen then Close;
  if not LoadSqlite then Exit(False);
  FDb := nil;
  rc := FSqliteOpen(PAnsiChar(AnsiString(AFileName)), @FDb);
  if rc <> SQLITE_OK then
  begin
    if FDb <> nil then
    begin
      FLastError := string(FSqliteErrMsg(FDb));
      FSqliteClose(FDb);
      FDb := nil;
    end
    else
      FLastError := 'sqlite3_open 失败 rc=' + IntToStr(rc);
    Exit(False);
  end;
  FOpen := True;
  Result := True;
end;

procedure TDRDB.Close;
begin
  if FOpen and (FDb <> nil) then
  begin
    FSqliteClose(FDb);
    FDb := nil;
    FOpen := False;
  end;
end;

function TDRDB.Exec(const ASQL: string): Boolean;
var
  rc: LongInt;
  ErrMsg: PAnsiChar;
begin
  Result := False;
  if not FOpen then Exit;
  ErrMsg := nil;
  rc := FSqliteExec(FDb, PAnsiChar(AnsiString(ASQL)), nil, nil, @ErrMsg);
  if rc <> SQLITE_OK then
  begin
    if ErrMsg <> nil then
    begin
      FLastError := string(ErrMsg);
      if Pointer(FSqliteFree) <> nil then FSqliteFree(ErrMsg);
    end
    else
      FLastError := string(FSqliteErrMsg(FDb));
    Exit;
  end;
  FLastError := '';
  Result := True;
end;

function TDRDB.Query(const ASQL: string; ARows: TStrings): Integer;
var
  Stmt: Pointer;
  rc, I, N: LongInt;
  Line: string;
  P: PAnsiChar;
begin
  Result := -1;
  if not FOpen then Exit;
  Stmt := nil;
  rc := FSqlitePrepare(FDb, PAnsiChar(AnsiString(ASQL)), -1, @Stmt, nil);
  if rc <> SQLITE_OK then
  begin
    FLastError := string(FSqliteErrMsg(FDb));
    Exit;
  end;
  Result := 0;
  try
    while FSqliteStep(Stmt) = SQLITE_ROW do
    begin
      N := FSqliteColumnCount(Stmt);
      Line := '';
      for I := 0 to N - 1 do
      begin
        if I > 0 then Line := Line + ' | ';
        if FSqliteColumnType(Stmt, I) = SQLITE_NULL then
          Line := Line + 'NULL'
        else
        begin
          P := FSqliteColumnText(Stmt, I);
          if P <> nil then Line := Line + string(P);
        end;
      end;
      ARows.Add(Line);
      Inc(Result);
    end;
  finally
    FSqliteFinalize(Stmt);
  end;
end;

function TDRDB.LastInsertID: Int64;
begin
  if FOpen and (Pointer(FSqliteLastID) <> nil) then
    Result := FSqliteLastID(FDb)
  else
    Result := 0;
end;

end.
