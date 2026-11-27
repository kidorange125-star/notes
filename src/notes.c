/*
 * notes - a tiny plain-text notes app for Windows.
 *
 * One native Win32 window: a searchable list on the left, a plain editor on
 * the right. Every note is a UTF-8 .txt file in Documents\Notes, saved
 * automatically about a second after you stop typing. Only the list titles
 * and the open note are kept in memory.
 */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "../resource.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")

#define CLS        L"notes_main"
#define APP_TITLE  L"notes"
#define SIDEBAR_W  264
#define ITEM_H     54
#define FONT_DEF   12
#define FONT_MIN   8
#define FONT_MAX   48
#define SAVE_DELAY 800

enum { ID_SEARCH = 100, ID_LIST, ID_EDIT, ID_NEW };
enum { T_SAVE = 1, T_FILTER };
enum { CM_NEW = 200, CM_DELETE, CM_REVEAL, CM_FOLDER };

typedef struct {
    WCHAR   *file;       /* file name inside the notes folder */
    WCHAR    title[64];  /* first non-blank line */
    WCHAR    snip[64];   /* second non-blank line */
    FILETIME mtime;
    BOOL     onDisk;     /* FALSE for a new note nobody has typed into yet */
} Note;

typedef struct {
    COLORREF side, sideText, sideDim, sel, edit, editText, search, border;
} Theme;

static HINSTANCE g_inst;
static HWND  g_hwnd, g_search, g_list, g_edit, g_new, g_lastFocus;
static HFONT g_fUI, g_fTitle, g_fSmall, g_fEdit;
static int   g_uiH, g_titleH;
static UINT  g_dpi = 96;
static int   g_fontPt = FONT_DEF;
static BOOL  g_dark;
static Theme T;
static HBRUSH g_brSide, g_brEdit, g_brSearch;
static RECT  g_searchBox;

static Note *g_notes;
static int   g_n, g_cap;
static int  *g_view;      /* indices into g_notes that pass the filter */
static int   g_nv;
static int   g_cur = -1;  /* index of the open note */
static BOOL  g_dirty, g_loading, g_saveFailed;
static WCHAR g_dir[MAX_PATH];
static WCHAR g_filter[128];

static int Sx(int v) { return MulDiv(v, (int)g_dpi, 96); }

/* ---------------------------------------------------------------- dark mode */

typedef int  (WINAPI *SetPreferredAppMode_t)(int);
typedef BOOL (WINAPI *AllowDarkModeForWindow_t)(HWND, BOOL);
typedef void (WINAPI *FlushMenuThemes_t)(void);
static AllowDarkModeForWindow_t pAllowDarkModeForWindow;
static FlushMenuThemes_t        pFlushMenuThemes;

static void InitDarkApi(void)
{
    typedef LONG (WINAPI *RtlGetVersion_t)(OSVERSIONINFOW *);
    OSVERSIONINFOW vi = { sizeof vi };
    RtlGetVersion_t rgv = (RtlGetVersion_t)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    if (!rgv || rgv(&vi) != 0 || vi.dwBuildNumber < 18362) return;
    HMODULE ux = LoadLibraryExW(L"uxtheme.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!ux) return;
    SetPreferredAppMode_t spam = (SetPreferredAppMode_t)GetProcAddress(ux, MAKEINTRESOURCEA(135));
    pAllowDarkModeForWindow = (AllowDarkModeForWindow_t)GetProcAddress(ux, MAKEINTRESOURCEA(133));
    pFlushMenuThemes = (FlushMenuThemes_t)GetProcAddress(ux, MAKEINTRESOURCEA(136));
    if (spam) spam(1); /* AllowDark: follow the system setting */
}

static void LoadTheme(void)
{
    DWORD v = 1, sz = sizeof v;
    g_dark = RegGetValueW(HKEY_CURRENT_USER,
                 L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, NULL, &v, &sz) == ERROR_SUCCESS && v == 0;
    if (g_dark) {
        Theme d = { RGB(32,32,32), RGB(236,236,236), RGB(150,150,150), RGB(56,56,56),
                    RGB(25,25,25), RGB(230,230,230), RGB(44,44,44),    RGB(62,62,62) };
        T = d;
    } else {
        Theme l = { RGB(243,243,243), RGB(26,26,26),  RGB(112,112,112), RGB(222,222,222),
                    RGB(255,255,255), RGB(26,26,26),  RGB(255,255,255), RGB(216,216,216) };
        T = l;
    }
    if (g_brSide)   DeleteObject(g_brSide);
    if (g_brEdit)   DeleteObject(g_brEdit);
    if (g_brSearch) DeleteObject(g_brSearch);
    g_brSide   = CreateSolidBrush(T.side);
    g_brEdit   = CreateSolidBrush(T.edit);
    g_brSearch = CreateSolidBrush(T.search);
}

static void ApplyTheme(void)
{
    LoadTheme();
    BOOL d = g_dark;
    DwmSetWindowAttribute(g_hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &d, sizeof d);
    HWND themed[] = { g_edit, g_list };
    for (int i = 0; i < 2; i++) {
        if (pAllowDarkModeForWindow) pAllowDarkModeForWindow(themed[i], g_dark);
        SetWindowTheme(themed[i], g_dark ? L"DarkMode_Explorer" : L"Explorer", NULL);
    }
    if (pFlushMenuThemes) pFlushMenuThemes();
    RedrawWindow(g_hwnd, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
}

/* -------------------------------------------------------------------- fonts */

static HFONT MkFont(int tenthsPt, int weight)
{
    return CreateFontW(-MulDiv(tenthsPt, (int)g_dpi, 720), 0, 0, 0, weight, 0, 0, 0,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
}

static int FontHeight(HFONT f)
{
    HDC dc = GetDC(NULL);
    HGDIOBJ old = SelectObject(dc, f);
    TEXTMETRICW tm;
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    ReleaseDC(NULL, dc);
    return tm.tmHeight;
}

static void SetEditRect(void)
{
    RECT r;
    GetClientRect(g_edit, &r);
    r.left += Sx(28); r.right -= Sx(28); r.top += Sx(20); r.bottom -= Sx(8);
    if (r.right < r.left + Sx(40)) r.right = r.left + Sx(40);
    if (r.bottom < r.top + Sx(20)) r.bottom = r.top + Sx(20);
    SendMessageW(g_edit, EM_SETRECT, 0, (LPARAM)&r);
}

static void MakeEditFont(void)
{
    HFONT old = g_fEdit;
    g_fEdit = MkFont(g_fontPt * 10, FW_NORMAL);
    if (g_edit) { SendMessageW(g_edit, WM_SETFONT, (WPARAM)g_fEdit, TRUE); SetEditRect(); }
    if (old) DeleteObject(old);
}

static void MakeFonts(void)
{
    HFONT a = g_fUI, b = g_fTitle, c = g_fSmall;
    g_fUI    = MkFont(100, FW_NORMAL);
    g_fTitle = MkFont(105, FW_SEMIBOLD);
    g_fSmall = MkFont(90,  FW_NORMAL);
    g_uiH    = FontHeight(g_fUI);
    g_titleH = FontHeight(g_fTitle);
    if (g_search) SendMessageW(g_search, WM_SETFONT, (WPARAM)g_fUI, TRUE);
    MakeEditFont();
    if (a) DeleteObject(a);
    if (b) DeleteObject(b);
    if (c) DeleteObject(c);
}

/* ------------------------------------------------------------------- layout */

static void Layout(void)
{
    if (!g_edit) return;
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    int sw = Sx(SIDEBAR_W), pad = Sx(12), bh = Sx(34);
    g_searchBox.left = pad;
    g_searchBox.top = pad;
    g_searchBox.right = sw - pad - bh - Sx(6);
    g_searchBox.bottom = pad + bh;
    int eh = g_uiH + Sx(2);
    MoveWindow(g_search, g_searchBox.left + Sx(10), g_searchBox.top + (bh - eh) / 2,
               g_searchBox.right - g_searchBox.left - Sx(16), eh, TRUE);
    MoveWindow(g_new, sw - pad - bh, pad, bh, bh, TRUE);
    int ly = pad + bh + Sx(10);
    SendMessageW(g_list, LB_SETITEMHEIGHT, 0, Sx(ITEM_H));
    MoveWindow(g_list, 0, ly, sw, rc.bottom - ly > 0 ? rc.bottom - ly : 0, TRUE);
    MoveWindow(g_edit, sw + 1, 0, rc.right - sw - 1 > 0 ? rc.right - sw - 1 : 0, rc.bottom, TRUE);
    SetEditRect();
    InvalidateRect(g_hwnd, NULL, TRUE);
}

/* ------------------------------------------------------------------ storage */

static void PathOf(const Note *n, WCHAR *out)
{
    swprintf(out, MAX_PATH, L"%s\\%s", g_dir, n->file);
}

/* Reads a text file as UTF-16 with CRLF line endings. maxBytes 0 = whole file. */
static WCHAR *ReadText(const WCHAR *path, DWORD maxBytes)
{
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER size;
    if (!GetFileSizeEx(h, &size) || size.QuadPart > 0x7FFFFFF0) { CloseHandle(h); return NULL; }
    DWORD want = (DWORD)size.QuadPart;
    BOOL partial = maxBytes && want > maxBytes;
    if (partial) want = maxBytes;
    char *b = (char *)malloc(want + 2);
    DWORD got = 0;
    if (!b || !ReadFile(h, b, want, &got, NULL)) { CloseHandle(h); free(b); return NULL; }
    CloseHandle(h);

    WCHAR *w = NULL;
    int wl = 0;
    if (got >= 2 && (BYTE)b[0] == 0xFF && (BYTE)b[1] == 0xFE) {          /* UTF-16 LE */
        wl = (int)(got - 2) / 2;
        w = (WCHAR *)malloc((wl + 1) * sizeof(WCHAR));
        if (w) memcpy(w, b + 2, wl * sizeof(WCHAR));
    } else {
        char *p = b;
        int n = (int)got;
        if (n >= 3 && (BYTE)p[0] == 0xEF && (BYTE)p[1] == 0xBB && (BYTE)p[2] == 0xBF) { p += 3; n -= 3; }
        if (partial) {               /* don't cut a UTF-8 sequence in half */
            int k = n;
            while (k > 0 && n - k < 3 && ((BYTE)p[k - 1] & 0xC0) == 0x80) k--;
            if (k > 0 && ((BYTE)p[k - 1] & 0xC0) == 0xC0) n = k - 1;
        }
        UINT cp = CP_UTF8;
        wl = n ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, p, n, NULL, 0) : 0;
        if (n && !wl) { cp = CP_ACP; wl = MultiByteToWideChar(CP_ACP, 0, p, n, NULL, 0); }
        w = (WCHAR *)malloc((wl + 1) * sizeof(WCHAR));
        if (w && wl) MultiByteToWideChar(cp, 0, p, n, w, wl);
    }
    free(b);
    if (!w) return NULL;
    w[wl] = 0;

    /* the EDIT control needs CRLF: fix lone LF / CR */
    int extra = 0;
    for (int i = 0; i < wl; i++) {
        if (w[i] == L'\n' && (i == 0 || w[i - 1] != L'\r')) extra++;
        else if (w[i] == L'\r' && w[i + 1] != L'\n') extra++;
    }
    if (!extra) return w;
    WCHAR *o = (WCHAR *)malloc((wl + extra + 1) * sizeof(WCHAR));
    if (!o) return w;
    int j = 0;
    for (int i = 0; i < wl; i++) {
        WCHAR c = w[i];
        if (c == L'\n' && (i == 0 || w[i - 1] != L'\r')) { o[j++] = L'\r'; o[j++] = L'\n'; }
        else if (c == L'\r' && w[i + 1] != L'\n')       { o[j++] = L'\r'; o[j++] = L'\n'; }
        else o[j++] = c;
    }
    o[j] = 0;
    free(w);
    return o;
}

static BOOL IsBlank(const WCHAR *s)
{
    for (; *s; s++) if (!iswspace(*s)) return FALSE;
    return TRUE;
}

static void MakeTitle(const WCHAR *s, Note *n)
{
    int got = 0;
    n->title[0] = n->snip[0] = 0;
    while (*s && got < 2) {
        const WCHAR *e = s;
        while (*e && *e != L'\r' && *e != L'\n') e++;
        const WCHAR *a = s, *b = e;
        while (a < b && iswspace(*a)) a++;
        while (b > a && iswspace(b[-1])) b--;
        if (b > a) {
            WCHAR *dst = got ? n->snip : n->title;
            int len = (int)(b - a);
            if (len > 63) len = 63;
            for (int i = 0; i < len; i++) dst[i] = (a[i] == L'\t') ? L' ' : a[i];
            dst[len] = 0;
            got++;
        }
        s = e;
        while (*s == L'\r' || *s == L'\n') s++;
    }
}

static Note *InsertNote(int at)
{
    if (g_n == g_cap) {
        int cap = g_cap ? g_cap * 2 : 64;
        Note *p = (Note *)realloc(g_notes, cap * sizeof(Note));
        if (!p) return NULL;
        g_notes = p;
        g_cap = cap;
    }
    memmove(&g_notes[at + 1], &g_notes[at], (g_n - at) * sizeof(Note));
    g_n++;
    if (g_cur >= at) g_cur++;
    ZeroMemory(&g_notes[at], sizeof(Note));
    return &g_notes[at];
}

static void RemoveNote(int i)
{
    free(g_notes[i].file);
    memmove(&g_notes[i], &g_notes[i + 1], (g_n - i - 1) * sizeof(Note));
    g_n--;
    if (g_cur == i) g_cur = -1;
    else if (g_cur > i) g_cur--;
}

static void MoveToFront(int i)
{
    if (i <= 0) return;
    Note t = g_notes[i];
    memmove(&g_notes[1], &g_notes[0], i * sizeof(Note));
    g_notes[0] = t;
    if (g_cur == i) g_cur = 0;
    else if (g_cur >= 0 && g_cur < i) g_cur++;
}

static int FindByFile(const WCHAR *file)
{
    for (int i = 0; i < g_n; i++) if (g_notes[i].file == file) return i;
    return -1;
}

static int CmpNote(const void *a, const void *b)
{
    return CompareFileTime(&((const Note *)b)->mtime, &((const Note *)a)->mtime);
}

static void Scan(void)
{
    WIN32_FIND_DATAW fd;
    WCHAR pat[MAX_PATH], path[MAX_PATH];
    swprintf(pat, MAX_PATH, L"%s\\*.txt", g_dir);
    HANDLE h = FindFirstFileExW(pat, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        size_t len = wcslen(fd.cFileName);
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || len < 5 ||
            _wcsicmp(fd.cFileName + len - 4, L".txt") != 0) continue;
        Note *n = InsertNote(g_n);
        if (!n) break;
        n->file = _wcsdup(fd.cFileName);
        n->mtime = fd.ftLastWriteTime;
        n->onDisk = TRUE;
        swprintf(path, MAX_PATH, L"%s\\%s", g_dir, fd.cFileName);
        WCHAR *s = ReadText(path, 2048);
        if (s) { MakeTitle(s, n); free(s); }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    if (g_n > 1) qsort(g_notes, g_n, sizeof(Note), CmpNote);
}

static BOOL WriteAtomic(const WCHAR *path, const char *data, int len)
{
    WCHAR tmp[MAX_PATH + 8];
    swprintf(tmp, MAX_PATH + 8, L"%s.tmp", path);
    HANDLE h = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    DWORD wr = 0;
    BOOL ok = WriteFile(h, data, (DWORD)len, &wr, NULL) && wr == (DWORD)len;
    if (ok) ok = FlushFileBuffers(h);
    CloseHandle(h);
    if (ok) {
        ok = FALSE;
        for (int tries = 0; tries < 4 && !ok; tries++) {   /* sync clients sometimes hold a lock */
            ok = MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
            if (!ok) Sleep(40);
        }
    }
    if (!ok) DeleteFileW(tmp);
    return ok;
}

static WCHAR *EditorText(int *outLen)
{
    int len = GetWindowTextLengthW(g_edit);
    WCHAR *w = (WCHAR *)malloc((len + 1) * sizeof(WCHAR));
    if (!w) return NULL;
    len = GetWindowTextW(g_edit, w, len + 1);
    w[len] = 0;
    if (outLen) *outLen = len;
    return w;
}

/* ------------------------------------------------------------- list / view */

static BOOL Contains(const WCHAR *hay, const WCHAR *needle)
{
    return FindNLSStringEx(LOCALE_NAME_USER_DEFAULT,
                           FIND_FROMSTART | LINGUISTIC_IGNORECASE | LINGUISTIC_IGNOREDIACRITIC,
                           hay, -1, needle, -1, NULL, NULL, NULL, 0) >= 0;
}

static void BuildView(void)
{
    int *v = (int *)realloc(g_view, (g_n + 1) * sizeof(int));
    if (!v) return;
    g_view = v;
    g_nv = 0;
    WCHAR *cur = (g_filter[0] && g_cur >= 0) ? EditorText(NULL) : NULL;
    for (int i = 0; i < g_n; i++) {
        BOOL ok = TRUE;
        if (g_filter[0]) {
            Note *n = &g_notes[i];
            ok = Contains(n->title, g_filter);
            if (!ok && i == g_cur) ok = cur && Contains(cur, g_filter);
            else if (!ok && n->onDisk) {
                WCHAR path[MAX_PATH];
                PathOf(n, path);
                WCHAR *s = ReadText(path, 0);
                ok = s && Contains(s, g_filter);
                free(s);
            }
        }
        if (ok) g_view[g_nv++] = i;
    }
    free(cur);
}

static void RefreshList(void)
{
    int top = (int)SendMessageW(g_list, LB_GETTOPINDEX, 0, 0);
    int sel = -1;
    for (int k = 0; k < g_nv; k++) if (g_view[k] == g_cur) { sel = k; break; }
    SendMessageW(g_list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(g_list, LB_SETCOUNT, g_nv, 0);
    if (top >= 0 && top < g_nv) SendMessageW(g_list, LB_SETTOPINDEX, top, 0);
    SendMessageW(g_list, LB_SETCURSEL, sel, 0);
    SendMessageW(g_list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_list, NULL, TRUE);
}

/* ---------------------------------------------------------- note lifecycle */

static void SetSaveError(BOOL failed)
{
    if (failed == g_saveFailed) return;
    g_saveFailed = failed;
    SetWindowTextW(g_hwnd, failed ? L"notes  \x2014  couldn't save, retrying" : APP_TITLE);
}

static BOOL SaveCurrent(BOOL refresh)
{
    if (g_cur < 0) { g_dirty = FALSE; return TRUE; }
    KillTimer(g_hwnd, T_SAVE);
    Note *n = &g_notes[g_cur];
    int len;
    WCHAR *w = EditorText(&len);
    if (!w) return FALSE;
    WCHAR path[MAX_PATH];
    PathOf(n, path);
    BOOL ok = TRUE;
    if (IsBlank(w)) {
        /* nothing worth keeping: an emptied note goes away instead of piling up */
        if (n->onDisk && DeleteFileW(path)) n->onDisk = FALSE;
        MakeTitle(w, n);
    } else {
        int bl = WideCharToMultiByte(CP_UTF8, 0, w, len, NULL, 0, NULL, NULL);
        char *b = (char *)malloc(bl ? bl : 1);
        ok = b != NULL;
        if (ok) {
            WideCharToMultiByte(CP_UTF8, 0, w, len, b, bl, NULL, NULL);
            ok = WriteAtomic(path, b, bl);
            free(b);
        }
        if (ok) {
            n->onDisk = TRUE;
            MakeTitle(w, n);
            GetSystemTimeAsFileTime(&n->mtime);
            MoveToFront(g_cur);
        }
    }
    free(w);
    if (ok) g_dirty = FALSE;
    else SetTimer(g_hwnd, T_SAVE, 3000, NULL);
    SetSaveError(!ok);
    if (refresh) { BuildView(); RefreshList(); }
    return ok;
}

/* Saves the open note and drops it if it was never typed into. */
static BOOL LeaveCurrent(void)
{
    if (g_cur < 0) return TRUE;
    if (g_dirty && !SaveCurrent(FALSE)) {
        MessageBoxW(g_hwnd, L"This note couldn't be saved, so it's staying open.\n\n"
                            L"Check that the Documents\\Notes folder is writable.",
                    APP_TITLE, MB_OK | MB_ICONWARNING);
        return FALSE;
    }
    if (!g_notes[g_cur].onDisk) RemoveNote(g_cur);
    return TRUE;
}

static void OpenNote(int i)
{
    g_cur = i;
    WCHAR *s = NULL;
    if (i >= 0 && g_notes[i].onDisk) {
        WCHAR path[MAX_PATH];
        PathOf(&g_notes[i], path);
        s = ReadText(path, 0);
    }
    g_loading = TRUE;
    SetWindowTextW(g_edit, s ? s : L"");
    g_loading = FALSE;
    free(s);
    SendMessageW(g_edit, EM_EMPTYUNDOBUFFER, 0, 0);
    SendMessageW(g_edit, EM_SETSEL, 0, 0);
    SendMessageW(g_edit, EM_SCROLLCARET, 0, 0);
    g_dirty = FALSE;
}

static void SwitchTo(int i)
{
    if (i == g_cur || i < 0 || i >= g_n) return;
    const WCHAR *target = g_notes[i].file;
    if (LeaveCurrent()) OpenNote(FindByFile(target));
    BuildView();
    RefreshList();
}

static BOOL NameTaken(const WCHAR *name)
{
    for (int i = 0; i < g_n; i++) if (_wcsicmp(g_notes[i].file, name) == 0) return TRUE;
    WCHAR path[MAX_PATH];
    swprintf(path, MAX_PATH, L"%s\\%s", g_dir, name);
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

static void NewNote(void)
{
    if (g_cur >= 0 && !g_notes[g_cur].onDisk && GetWindowTextLengthW(g_edit) == 0) {
        SetFocus(g_edit);              /* already sitting on a fresh note */
        return;
    }
    if (!LeaveCurrent()) return;
    if (g_filter[0] || GetWindowTextLengthW(g_search)) {
        g_filter[0] = 0;
        SetWindowTextW(g_search, L"");
        KillTimer(g_hwnd, T_FILTER);
    }
    SYSTEMTIME st;
    GetLocalTime(&st);
    WCHAR name[64];
    for (int k = 1; k < 1000; k++) {
        if (k == 1) swprintf(name, 64, L"%04d-%02d-%02d %02d%02d%02d.txt", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        else        swprintf(name, 64, L"%04d-%02d-%02d %02d%02d%02d (%d).txt", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, k);
        if (!NameTaken(name)) break;
    }
    Note *n = InsertNote(0);
    if (!n) return;
    n->file = _wcsdup(name);
    GetSystemTimeAsFileTime(&n->mtime);
    OpenNote(0);
    BuildView();
    RefreshList();
    SetFocus(g_edit);
}

static BOOL Recycle(const WCHAR *path)
{
    WCHAR from[MAX_PATH + 2] = { 0 };
    lstrcpynW(from, path, MAX_PATH);          /* list must end in a double NUL */
    SHFILEOPSTRUCTW op = { 0 };
    op.hwnd = g_hwnd;
    op.wFunc = FO_DELETE;
    op.pFrom = from;
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
}

static void DeleteCurrent(void)
{
    if (g_cur < 0) return;
    KillTimer(g_hwnd, T_SAVE);
    if (g_dirty) SaveCurrent(FALSE);   /* so the Recycle Bin copy is complete */
    if (g_cur < 0) return;
    int pos = 0;
    for (int k = 0; k < g_nv; k++) if (g_view[k] == g_cur) { pos = k; break; }
    if (g_notes[g_cur].onDisk) {
        WCHAR path[MAX_PATH];
        PathOf(&g_notes[g_cur], path);
        if (!Recycle(path)) {
            MessageBoxW(g_hwnd, L"Couldn't move this note to the Recycle Bin.", APP_TITLE, MB_OK | MB_ICONWARNING);
            return;
        }
    }
    RemoveNote(g_cur);
    g_dirty = FALSE;
    BuildView();
    if (g_nv > 0) {
        OpenNote(g_view[pos < g_nv ? pos : g_nv - 1]);
        RefreshList();
    } else {
        OpenNote(-1);
        NewNote();
    }
}

/* ------------------------------------------------------------------- zoom */

static void SetFontSize(int pt)
{
    if (pt < FONT_MIN) pt = FONT_MIN;
    if (pt > FONT_MAX) pt = FONT_MAX;
    if (pt == g_fontPt) return;
    g_fontPt = pt;
    MakeEditFont();
}

/* -------------------------------------------------------- editor helpers */

static BOOL IsWordChar(WCHAR c) { return c == L'_' || IsCharAlphaNumericW(c); }

/* Ctrl+Backspace: delete the previous word instead of inserting a box glyph. */
static void DeleteWordBack(HWND h)
{
    DWORD s = 0, e = 0;
    SendMessageW(h, EM_GETSEL, (WPARAM)&s, (LPARAM)&e);
    if (s != e) { SendMessageW(h, EM_REPLACESEL, TRUE, (LPARAM)L""); return; }
    if (s == 0) return;
    int len = GetWindowTextLengthW(h);
    WCHAR *t = (WCHAR *)malloc((len + 1) * sizeof(WCHAR));
    if (!t) return;
    GetWindowTextW(h, t, len + 1);
    int i = (int)s;
    if (i > len) i = len;
    if (t[i - 1] == L'\n') {
        i -= (i >= 2 && t[i - 2] == L'\r') ? 2 : 1;
    } else {
        while (i > 0 && (t[i - 1] == L' ' || t[i - 1] == L'\t')) i--;
        if (i > 0 && IsWordChar(t[i - 1])) {
            while (i > 0 && IsWordChar(t[i - 1])) i--;
        } else {
            while (i > 0 && !IsWordChar(t[i - 1]) && !iswspace(t[i - 1])) i--;
        }
    }
    free(t);
    SendMessageW(h, EM_SETSEL, i, s);
    SendMessageW(h, EM_REPLACESEL, TRUE, (LPARAM)L"");
}

static LRESULT CALLBACK EditSubclass(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR ref)
{
    (void)ref;
    switch (m) {
    case WM_CHAR:
        if (w == 1)    { SendMessageW(h, EM_SETSEL, 0, -1); return 0; }   /* Ctrl+A */
        if (w == 0x7F) { DeleteWordBack(h); return 0; }                    /* Ctrl+Backspace */
        if (w == 10)   { if (h == g_edit) return DefSubclassProc(h, m, 13, l); return 0; }
        /* swallow stray control chars; keep Backspace, Tab, Enter and Ctrl+C/V/X/Z */
        if (w < 32 && w != 8 && w != 9 && w != 13 && w != 3 && w != 22 && w != 24 && w != 26) return 0;
        if (w == 9 && h != g_edit) return 0;
        break;
    case WM_MOUSEWHEEL:
        if (h == g_edit && (GET_KEYSTATE_WPARAM(w) & MK_CONTROL)) {
            SetFontSize(g_fontPt + (GET_WHEEL_DELTA_WPARAM(w) > 0 ? 1 : -1));
            return 0;
        }
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(h, EditSubclass, id);
        break;
    }
    return DefSubclassProc(h, m, w, l);
}

/* --------------------------------------------------------------- drawing */

static void FormatWhen(FILETIME ft, WCHAR *out, int cap)
{
    SYSTEMTIME utc, st, now;
    FileTimeToSystemTime(&ft, &utc);
    SystemTimeToTzSpecificLocalTime(NULL, &utc, &st);
    GetLocalTime(&now);
    SYSTEMTIME d1 = st, d2 = now;
    d1.wHour = d1.wMinute = d1.wSecond = d1.wMilliseconds = 0;
    d2.wHour = d2.wMinute = d2.wSecond = d2.wMilliseconds = 0;
    FILETIME f1, f2;
    SystemTimeToFileTime(&d1, &f1);
    SystemTimeToFileTime(&d2, &f2);
    LONGLONG days = ((((LONGLONG)f2.dwHighDateTime << 32) | f2.dwLowDateTime) -
                     (((LONGLONG)f1.dwHighDateTime << 32) | f1.dwLowDateTime)) / 864000000000LL;
    if (days <= 0)      GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &st, NULL, out, cap);
    else if (days == 1) lstrcpynW(out, L"Yesterday", cap);
    else if (days < 7)  GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &st, L"dddd", out, cap, NULL);
    else if (st.wYear == now.wYear) GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &st, L"MMM d", out, cap, NULL);
    else                GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &st, L"MMM d, yyyy", out, cap, NULL);
}

static void FillRound(HDC dc, const RECT *r, int radius, COLORREF fill, COLORREF line)
{
    HGDIOBJ ob = SelectObject(dc, GetStockObject(DC_BRUSH));
    HGDIOBJ op = SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, fill);
    SetDCPenColor(dc, line);
    RoundRect(dc, r->left, r->top, r->right, r->bottom, radius, radius);
    SelectObject(dc, ob);
    SelectObject(dc, op);
}

static void DrawListItem(const DRAWITEMSTRUCT *d)
{
    if (d->itemAction == ODA_FOCUS) return;
    HDC dc = d->hDC;
    RECT r = d->rcItem;
    FillRect(dc, &r, g_brSide);
    int k = (int)d->itemID;
    if (k < 0 || k >= g_nv) return;
    const Note *n = &g_notes[g_view[k]];
    if (d->itemState & ODS_SELECTED) {
        RECT s = { r.left + Sx(8), r.top + Sx(2), r.right - Sx(8), r.bottom - Sx(2) };
        FillRound(dc, &s, Sx(8), T.sel, T.sel);
    }
    SetBkMode(dc, TRANSPARENT);
    RECT tr = { r.left + Sx(20), r.top + Sx(8), r.right - Sx(16), r.top + Sx(8) + g_titleH };
    HGDIOBJ of = SelectObject(dc, g_fTitle);
    SetTextColor(dc, T.sideText);
    DrawTextW(dc, n->title[0] ? n->title : L"New note", -1, &tr, DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    WCHAR line[160], when[48];
    FormatWhen(n->mtime, when, 48);
    swprintf(line, 160, n->snip[0] ? L"%s   %s" : L"%s", when, n->snip);
    RECT br = { tr.left, tr.bottom + Sx(3), tr.right, r.bottom };
    SelectObject(dc, g_fSmall);
    SetTextColor(dc, T.sideDim);
    DrawTextW(dc, line, -1, &br, DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(dc, of);
}

static void DrawNewButton(const DRAWITEMSTRUCT *d)
{
    HDC dc = d->hDC;
    RECT r = d->rcItem;
    FillRect(dc, &r, g_brSide);
    BOOL down = (d->itemState & ODS_SELECTED) != 0;
    FillRound(dc, &r, Sx(8), down ? T.sel : T.search, T.border);
    int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2, a = Sx(6);
    HPEN pen = CreatePen(PS_SOLID, Sx(2) > 1 ? Sx(2) : 2, T.sideText);
    HGDIOBJ op = SelectObject(dc, pen);
    MoveToEx(dc, cx - a, cy, NULL); LineTo(dc, cx + a + 1, cy);
    MoveToEx(dc, cx, cy - a, NULL); LineTo(dc, cx, cy + a + 1);
    SelectObject(dc, op);
    DeleteObject(pen);
}

/* -------------------------------------------------------------- settings */

#define REG_KEY L"Software\\notes"

static BOOL LoadSettings(WINDOWPLACEMENT *wp)
{
    HKEY k;
    BOOL have = FALSE;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REG_KEY, 0, KEY_READ, &k) != ERROR_SUCCESS) return FALSE;
    DWORD sz = sizeof *wp, v = 0, vs = sizeof v;
    have = RegQueryValueExW(k, L"Window", NULL, NULL, (BYTE *)wp, &sz) == ERROR_SUCCESS && sz == sizeof *wp;
    if (RegQueryValueExW(k, L"FontSize", NULL, NULL, (BYTE *)&v, &vs) == ERROR_SUCCESS && v >= FONT_MIN && v <= FONT_MAX)
        g_fontPt = (int)v;
    RegCloseKey(k);
    return have;
}

static void SaveSettings(void)
{
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REG_KEY, 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) != ERROR_SUCCESS) return;
    WINDOWPLACEMENT wp = { sizeof wp };
    if (GetWindowPlacement(g_hwnd, &wp)) RegSetValueExW(k, L"Window", 0, REG_BINARY, (const BYTE *)&wp, sizeof wp);
    DWORD v = (DWORD)g_fontPt;
    RegSetValueExW(k, L"FontSize", 0, REG_DWORD, (const BYTE *)&v, sizeof v);
    RegCloseKey(k);
}

/* ------------------------------------------------------------ main window */

static void ApplyFilterNow(void)
{
    KillTimer(g_hwnd, T_FILTER);
    GetWindowTextW(g_search, g_filter, 128);
    BuildView();
    RefreshList();
}

static void ShowListMenu(LPARAM l)
{
    POINT pt = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
    if (pt.x == -1 && pt.y == -1) {
        RECT r = { 0 };
        int sel = (int)SendMessageW(g_list, LB_GETCURSEL, 0, 0);
        if (sel >= 0) SendMessageW(g_list, LB_GETITEMRECT, sel, (LPARAM)&r);
        pt.x = r.left + Sx(20);
        pt.y = r.bottom;
        ClientToScreen(g_list, &pt);
    } else {
        POINT c = pt;
        ScreenToClient(g_list, &c);
        DWORD hit = (DWORD)SendMessageW(g_list, LB_ITEMFROMPOINT, 0, MAKELPARAM(c.x, c.y));
        int k = LOWORD(hit);
        if (!HIWORD(hit) && k < g_nv && g_view[k] != g_cur) SwitchTo(g_view[k]);
    }
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, CM_NEW, L"New note\tCtrl+N");
    if (g_cur >= 0) {
        AppendMenuW(m, MF_STRING | (g_notes[g_cur].onDisk ? 0 : MF_GRAYED), CM_REVEAL, L"Show in folder");
        AppendMenuW(m, MF_STRING, CM_DELETE, L"Delete note\tDel");
    }
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, CM_FOLDER, L"Open notes folder");
    TrackPopupMenu(m, TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hwnd, NULL);
    DestroyMenu(m);
}

static void RevealCurrent(void)
{
    if (g_cur < 0 || !g_notes[g_cur].onDisk) return;
    if (g_dirty) SaveCurrent(TRUE);
    WCHAR exe[MAX_PATH], args[MAX_PATH + 16], path[MAX_PATH];
    GetWindowsDirectoryW(exe, MAX_PATH);
    wcscat(exe, L"\\explorer.exe");
    PathOf(&g_notes[g_cur], path);
    swprintf(args, MAX_PATH + 16, L"/select,\"%s\"", path);
    ShellExecuteW(g_hwnd, NULL, exe, args, NULL, SW_SHOWNORMAL);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_CREATE: {
        g_hwnd = hwnd;
        g_dpi = GetDpiForWindow(hwnd);
        MakeFonts();
        g_search = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                   0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)ID_SEARCH, g_inst, NULL);
        g_new    = CreateWindowExW(0, L"BUTTON", L"New note", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                   0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)ID_NEW, g_inst, NULL);
        g_list   = CreateWindowExW(0, L"LISTBOX", NULL,
                                   WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY | LBS_NODATA |
                                   LBS_OWNERDRAWFIXED | LBS_NOINTEGRALHEIGHT,
                                   0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)ID_LIST, g_inst, NULL);
        g_edit   = CreateWindowExW(0, L"EDIT", L"",
                                   WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN,
                                   0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)ID_EDIT, g_inst, NULL);
        SendMessageW(g_search, WM_SETFONT, (WPARAM)g_fUI, FALSE);
        SendMessageW(g_search, EM_SETCUEBANNER, TRUE, (LPARAM)L"Search");
        SendMessageW(g_search, EM_SETLIMITTEXT, 127, 0);
        SendMessageW(g_edit, WM_SETFONT, (WPARAM)g_fEdit, FALSE);
        SendMessageW(g_edit, EM_SETLIMITTEXT, 0, 0);   /* lift the ~30k character cap */
        SetWindowSubclass(g_edit, EditSubclass, 1, 0);
        SetWindowSubclass(g_search, EditSubclass, 2, 0);
        ApplyTheme();
        return 0;
    }
    case WM_MEASUREITEM:
        ((MEASUREITEMSTRUCT *)l)->itemHeight = Sx(ITEM_H);
        return TRUE;
    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT *d = (const DRAWITEMSTRUCT *)l;
        if (d->CtlID == ID_LIST) DrawListItem(d);
        else if (d->CtlID == ID_NEW) DrawNewButton(d);
        return TRUE;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        int sw = Sx(SIDEBAR_W);
        RECT side = { 0, 0, sw, rc.bottom }, edge = { sw, 0, sw + 1, rc.bottom }, rest = { sw + 1, 0, rc.right, rc.bottom };
        FillRect(dc, &side, g_brSide);
        SetDCBrushColor(dc, T.border);
        FillRect(dc, &edge, (HBRUSH)GetStockObject(DC_BRUSH));
        FillRect(dc, &rest, g_brEdit);
        FillRound(dc, &g_searchBox, Sx(8), T.search, T.border);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)w;
        if ((HWND)l == g_search) {
            SetTextColor(dc, T.sideText);
            SetBkColor(dc, T.search);
            return (LRESULT)g_brSearch;
        }
        SetTextColor(dc, T.editText);
        SetBkColor(dc, T.edit);
        return (LRESULT)g_brEdit;
    }
    case WM_CTLCOLORLISTBOX:
        return (LRESULT)g_brSide;
    case WM_COMMAND: {
        int id = LOWORD(w), code = HIWORD(w);
        if (id == ID_EDIT && code == EN_CHANGE && !g_loading) {
            g_dirty = TRUE;
            SetTimer(hwnd, T_SAVE, SAVE_DELAY, NULL);
        } else if (id == ID_SEARCH && code == EN_CHANGE) {
            SetTimer(hwnd, T_FILTER, 120, NULL);
        } else if (id == ID_LIST && code == LBN_SELCHANGE) {
            int k = (int)SendMessageW(g_list, LB_GETCURSEL, 0, 0);
            if (k >= 0 && k < g_nv) SwitchTo(g_view[k]);
        } else if (id == ID_NEW || id == CM_NEW) {
            NewNote();
        } else if (id == CM_DELETE) {
            DeleteCurrent();
        } else if (id == CM_REVEAL) {
            RevealCurrent();
        } else if (id == CM_FOLDER) {
            ShellExecuteW(hwnd, L"open", g_dir, NULL, NULL, SW_SHOWNORMAL);
        }
        return 0;
    }
    case WM_CONTEXTMENU:
        if ((HWND)w == g_list) { ShowListMenu(l); return 0; }
        break;
    case WM_TIMER:
        if (w == T_SAVE) { KillTimer(hwnd, T_SAVE); if (g_dirty) SaveCurrent(TRUE); }
        else if (w == T_FILTER) ApplyFilterNow();
        return 0;
    case WM_SIZE:
        if (w == SIZE_MINIMIZED) {
            if (g_dirty) SaveCurrent(TRUE);
            SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
        } else {
            Layout();
        }
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mm = (MINMAXINFO *)l;
        mm->ptMinTrackSize.x = Sx(520);
        mm->ptMinTrackSize.y = Sx(320);
        return 0;
    }
    case WM_DPICHANGED: {
        g_dpi = HIWORD(w);
        MakeFonts();
        const RECT *r = (const RECT *)l;
        SetWindowPos(hwnd, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        Layout();
        return 0;
    }
    case WM_SETTINGCHANGE:
        if (l && lstrcmpW((const WCHAR *)l, L"ImmersiveColorSet") == 0) ApplyTheme();
        break;
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE) {
            HWND f = GetFocus();
            if (f && IsChild(hwnd, f)) g_lastFocus = f;
        } else {
            SetFocus(g_lastFocus ? g_lastFocus : g_edit);
        }
        return 0;
    case WM_QUERYENDSESSION:
        if (g_dirty) SaveCurrent(FALSE);
        SaveSettings();
        return TRUE;
    case WM_CLOSE:
        if (g_dirty && !SaveCurrent(FALSE) &&
            MessageBoxW(hwnd, L"The open note couldn't be saved. Close anyway and lose the latest changes?",
                        APP_TITLE, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
            return 0;
        SaveSettings();
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, m, w, l);
}

/* Global shortcuts, checked before the focused control sees the key. */
static BOOL HandleKey(const MSG *msg)
{
    if (msg->message != WM_KEYDOWN) return FALSE;
    BOOL ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    WPARAM k = msg->wParam;
    if (ctrl && !shift) {
        switch (k) {
        case 'N': NewNote(); return TRUE;
        case 'F': SetFocus(g_search); SendMessageW(g_search, EM_SETSEL, 0, -1); return TRUE;
        case 'S': if (g_dirty) SaveCurrent(TRUE); return TRUE;
        case VK_OEM_PLUS:  case VK_ADD:      SetFontSize(g_fontPt + 1); return TRUE;
        case VK_OEM_MINUS: case VK_SUBTRACT: SetFontSize(g_fontPt - 1); return TRUE;
        case '0': case VK_NUMPAD0:           SetFontSize(FONT_DEF); return TRUE;
        }
    }
    if (msg->hwnd == g_search) {
        if (k == VK_ESCAPE) {
            if (GetWindowTextLengthW(g_search)) SetWindowTextW(g_search, L"");
            else SetFocus(g_edit);
            return TRUE;
        }
        if (k == VK_RETURN || k == VK_TAB) {
            ApplyFilterNow();
            if (g_nv > 0 && g_view[0] != g_cur) SwitchTo(g_view[0]);
            SetFocus(g_edit);
            return TRUE;
        }
        if (k == VK_DOWN) {
            ApplyFilterNow();
            SetFocus(g_list);
            if (SendMessageW(g_list, LB_GETCURSEL, 0, 0) < 0 && g_nv > 0) SwitchTo(g_view[0]);
            return TRUE;
        }
    }
    if (msg->hwnd == g_list) {
        if (k == VK_DELETE) { DeleteCurrent(); return TRUE; }
        if (k == VK_RETURN || k == VK_TAB || k == VK_RIGHT) { SetFocus(g_edit); return TRUE; }
    }
    return FALSE;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, PWSTR cmd, int nShow)
{
    (void)hPrev; (void)cmd;
    g_inst = hInst;

    /* one window only: a second launch just brings the first one forward */
    CreateMutexW(NULL, TRUE, L"notes-single-instance-7d2f");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND other = FindWindowW(CLS, NULL);
        if (other) {
            if (IsIconic(other)) ShowWindow(other, SW_RESTORE);
            SetForegroundWindow(other);
        }
        return 0;
    }

    INITCOMMONCONTROLSEX icc = { sizeof icc, ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);
    InitDarkApi();

    PWSTR docs = NULL;
    if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_Documents, 0, NULL, &docs))) {
        swprintf(g_dir, MAX_PATH, L"%s\\Notes", docs);
        CoTaskMemFree(docs);
    } else {
        GetEnvironmentVariableW(L"USERPROFILE", g_dir, MAX_PATH - 16);
        wcscat(g_dir, L"\\Notes");
    }
    CreateDirectoryW(g_dir, NULL);

    WINDOWPLACEMENT wp = { sizeof wp };
    BOOL haveWp = LoadSettings(&wp);
    LoadTheme();
    Scan();

    WNDCLASSEXW wc = { sizeof wc };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = CLS;
    LoadIconMetric(hInst, MAKEINTRESOURCEW(IDI_APP), LIM_LARGE, &wc.hIcon);
    LoadIconMetric(hInst, MAKEINTRESOURCEW(IDI_APP), LIM_SMALL, &wc.hIconSm);
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(0, CLS, APP_TITLE, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                CW_USEDEFAULT, CW_USEDEFAULT, 960, 640, NULL, NULL, hInst, NULL);
    if (!hwnd) return 1;

    if (g_n > 0) OpenNote(0);
    else NewNote();
    BuildView();
    RefreshList();

    if (haveWp && MonitorFromRect(&wp.rcNormalPosition, MONITOR_DEFAULTTONULL)) {
        if (wp.showCmd != SW_SHOWMAXIMIZED) wp.showCmd = SW_SHOWNORMAL;
        wp.flags = 0;
        SetWindowPlacement(hwnd, &wp);
    } else {
        SetWindowPos(hwnd, NULL, 0, 0, Sx(960), Sx(640), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        ShowWindow(hwnd, nShow);
    }
    UpdateWindow(hwnd);
    SetFocus(g_edit);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (HandleKey(&msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
}
