/* PS Play - a small Windows test program (64-bit, no C runtime): a window with animated GDI drawing, mouse, clicks and
 * keys, to check that Windows programs start and run inside PS Play. Built with clang + lld-link (tools/wintest/build.sh).
 * SPDX-License-Identifier: GPL-3.0-or-later */
typedef unsigned long long UINT_PTR, WPARAM;
typedef long long LONG_PTR, LPARAM, LRESULT;
typedef void *HANDLE, *HWND, *HINSTANCE, *HDC, *HBRUSH, *HCURSOR, *HICON, *HMENU, *HGDIOBJ, *HFONT;
typedef unsigned int UINT;
typedef unsigned long DWORD;
typedef int BOOL;
typedef long LONG;
typedef LRESULT(__stdcall *WNDPROC)(HWND, UINT, WPARAM, LPARAM);
typedef struct { LONG left, top, right, bottom; } RECT;
typedef struct { LONG x, y; } POINT;
typedef struct { HWND hwnd; UINT message; WPARAM wParam; LPARAM lParam; DWORD time; POINT pt; DWORD lPrivate; } MSG;
typedef struct { HDC hdc; BOOL fErase; RECT rcPaint; BOOL fRestore; BOOL fIncUpdate; unsigned char rgbReserved[32]; } PAINTSTRUCT;
typedef struct { UINT cbSize, style; WNDPROC lpfnWndProc; int cbClsExtra, cbWndExtra; HINSTANCE hInstance; HICON hIcon;
                 HCURSOR hCursor; HBRUSH hbrBackground; const char *lpszMenuName, *lpszClassName; HICON hIconSm; } WNDCLASSEXA;
#define WINAPI __stdcall
#define DECL __declspec(dllimport)
DECL HINSTANCE WINAPI GetModuleHandleA(const char *);
DECL void WINAPI ExitProcess(UINT);
DECL DWORD WINAPI GetTickCount(void);
DECL unsigned short WINAPI RegisterClassExA(const WNDCLASSEXA *);
DECL HWND WINAPI CreateWindowExA(DWORD, const char *, const char *, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, void *);
DECL BOOL WINAPI ShowWindow(HWND, int);
DECL BOOL WINAPI UpdateWindow(HWND);
DECL BOOL WINAPI GetMessageA(MSG *, HWND, UINT, UINT);
DECL BOOL WINAPI TranslateMessage(const MSG *);
DECL LRESULT WINAPI DispatchMessageA(const MSG *);
DECL LRESULT WINAPI DefWindowProcA(HWND, UINT, WPARAM, LPARAM);
DECL void WINAPI PostQuitMessage(int);
DECL HDC WINAPI BeginPaint(HWND, PAINTSTRUCT *);
DECL BOOL WINAPI EndPaint(HWND, const PAINTSTRUCT *);
DECL BOOL WINAPI InvalidateRect(HWND, const RECT *, BOOL);
DECL UINT_PTR WINAPI SetTimer(HWND, UINT_PTR, UINT, void *);
DECL HCURSOR WINAPI LoadCursorA(HINSTANCE, const char *);
DECL BOOL WINAPI GetClientRect(HWND, RECT *);
DECL int WINAPI FillRect(HDC, const RECT *, HBRUSH);
DECL int __cdecl wsprintfA(char *, const char *, ...);
DECL HBRUSH WINAPI CreateSolidBrush(DWORD);
DECL BOOL WINAPI DeleteObject(HGDIOBJ);
DECL BOOL WINAPI TextOutA(HDC, int, int, const char *, int);
DECL int WINAPI SetBkMode(HDC, int);
DECL DWORD WINAPI SetTextColor(HDC, DWORD);
DECL BOOL WINAPI Ellipse(HDC, int, int, int, int);
DECL HGDIOBJ WINAPI SelectObject(HDC, HGDIOBJ);
DECL HFONT WINAPI CreateFontA(int, int, int, int, int, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, const char *);

#define WM_DESTROY 0x0002
#define WM_PAINT 0x000F
#define WM_ERASEBKGND 0x0014
#define WM_KEYDOWN 0x0100
#define WM_TIMER 0x0113
#define WM_MOUSEMOVE 0x0200
#define WM_LBUTTONDOWN 0x0201
#define WM_RBUTTONDOWN 0x0204
#define RGB(r, g, b) ((DWORD)(((unsigned char)(r) | ((unsigned)(unsigned char)(g) << 8)) | ((unsigned)(unsigned char)(b) << 16)))

static int g_mx, g_my, g_left, g_right, g_key = -1, g_cx[16], g_cy[16], g_cn;
static HFONT g_big, g_small;

static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void text(HDC dc, int x, int y, const char *s) { TextOutA(dc, x, y, s, slen(s)); }

static void paint(HWND w)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(w, &ps);
    RECT rc;
    GetClientRect(w, &rc);
    const DWORD t = GetTickCount();
    const int bands = 24, bh = (rc.bottom - rc.top) / bands + 1;
    for (int i = 0; i < bands; i++) /* moving colour bands */
    {
        const int p = (int)((t / 20 + i * 18) % 512), v = p < 256 ? p : 511 - p;
        HBRUSH b = CreateSolidBrush(RGB(20 + v / 6, 40 + v / 3, 90 + v / 2));
        RECT r = {rc.left, rc.top + i * bh, rc.right, rc.top + (i + 1) * bh};
        FillRect(dc, &r, b);
        DeleteObject(b);
    }
    HBRUSH white = CreateSolidBrush(RGB(255, 255, 255)), dot = CreateSolidBrush(RGB(255, 200, 40));
    HGDIOBJ old = SelectObject(dc, dot);
    for (int i = 0; i < g_cn && i < 16; i++) Ellipse(dc, g_cx[i] - 14, g_cy[i] - 14, g_cx[i] + 14, g_cy[i] + 14);
    SelectObject(dc, white);
    Ellipse(dc, g_mx - 6, g_my - 6, g_mx + 6, g_my + 6); /* where Windows thinks the mouse is */
    SelectObject(dc, old);
    DeleteObject(white);
    DeleteObject(dot);
    SetBkMode(dc, 1);
    SetTextColor(dc, RGB(255, 255, 255));
    HGDIOBJ of = SelectObject(dc, g_big);
    text(dc, 40, 30, "PS Play - Windows test");
    SelectObject(dc, g_small);
    char b[160];
    wsprintfA(b, "Mouse: %d, %d    left clicks: %d    right clicks: %d", g_mx, g_my, g_left, g_right);
    text(dc, 40, 110, b);
    wsprintfA(b, "Last key: %d    running %d s", g_key, (int)(t / 1000));
    text(dc, 40, 150, b);
    text(dc, 40, 190, "Click to draw circles  -  Esc closes the program");
    SelectObject(dc, of);
    EndPaint(w, &ps);
}

static LRESULT WINAPI proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m)
    {
    case WM_PAINT: paint(w); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_TIMER: InvalidateRect(w, 0, 0); return 0;
    case WM_MOUSEMOVE: g_mx = (short)(lp & 0xffff); g_my = (short)((lp >> 16) & 0xffff); return 0;
    case WM_LBUTTONDOWN:
        g_left++;
        g_cx[g_cn % 16] = (short)(lp & 0xffff);
        g_cy[g_cn % 16] = (short)((lp >> 16) & 0xffff);
        g_cn++;
        return 0;
    case WM_RBUTTONDOWN: g_right++; return 0;
    case WM_KEYDOWN:
        g_key = (int)wp;
        if (wp == 0x1B) PostQuitMessage(0);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcA(w, m, wp, lp);
}

void start(void)
{
    HINSTANCE inst = GetModuleHandleA(0);
    WNDCLASSEXA wc = {sizeof(WNDCLASSEXA), 3, proc, 0, 0, inst, 0, LoadCursorA(0, (const char *)32512), 0, 0, "PSPlayTest", 0};
    RegisterClassExA(&wc);
    g_big = CreateFontA(52, 0, 0, 0, 700, 0, 0, 0, 0, 0, 0, 4, 0, "Arial");
    g_small = CreateFontA(26, 0, 0, 0, 400, 0, 0, 0, 0, 0, 0, 4, 0, "Arial");
    HWND w = CreateWindowExA(0, "PSPlayTest", "PS Play - Windows test", 0x10CF0000 /* overlapped window, visible */,
                             80, 60, 1100, 700, 0, 0, inst, 0);
    ShowWindow(w, 5);
    UpdateWindow(w);
    SetTimer(w, 1, 33, 0);
    MSG msg;
    while (GetMessageA(&msg, 0, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    ExitProcess(0);
}
