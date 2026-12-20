// The Linux build's Win32 library (docs/LINUX.md, L3): the window, drawing, input, registry, shell and media calls.
// Windows, messages and input are window.cpp's (SDL's, L6); the GDI renderer's frame is real memory, which
// engine/platform/SdlVideo.cpp presents. The rest does what a machine without the feature would: devices and media
// fail to open and queries answer nothing. The registry is registry.cpp's.
#include "win32_internal.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <sys/stat.h>
#include <unistd.h>

using namespace iblis_win32;

namespace
{
const long E_FAIL = (long)0x80004005;
}

extern "C" {

// ---- The command line (entry.cpp sets it) ---------------------------------------------------------------------------

std::string gsIblisCommandLine;
LPSTR GetCommandLineA(void) { return &gsIblisCommandLine[0]; }

// ---- Rectangles and strings ------------------------------------------------------------------------------------------

BOOL SetRect(RECT* p, int l, int t, int r, int b) { p->left = l; p->top = t; p->right = r; p->bottom = b; return TRUE; }
BOOL CopyRect(RECT* d, const RECT* s) { *d = *s; return TRUE; }
BOOL PtInRect(const RECT* p, POINT pt) { return pt.x >= p->left && pt.x < p->right && pt.y >= p->top && pt.y < p->bottom; }

BOOL IntersectRect(RECT* d, const RECT* a, const RECT* b)
{
    d->left = a->left > b->left ? a->left : b->left;
    d->top = a->top > b->top ? a->top : b->top;
    d->right = a->right < b->right ? a->right : b->right;
    d->bottom = a->bottom < b->bottom ? a->bottom : b->bottom;
    if (d->left >= d->right || d->top >= d->bottom)
    {
        d->left = d->top = d->right = d->bottom = 0;
        return FALSE;
    }
    return TRUE;
}

DWORD CharLowerBuffA(LPSTR s, DWORD n) { for (DWORD i = 0; i < n; ++i) s[i] = (char)tolower((unsigned char)s[i]); return n; }
LPSTR CharNextA(LPCSTR p) { return (LPSTR)(*p ? p + 1 : p); }

int MessageBoxA(HWND, LPCSTR szText, LPCSTR szCaption, UINT)
{
    fprintf(stderr, "%s: %s\n", szCaption ? szCaption : "Message", szText ? szText : "");
    return 1;   // IDOK
}

// ---- Windows, messages, input: the rest of window.cpp's (SDL's) --------------------------------------------------------

HACCEL LoadAcceleratorsA(HINSTANCE, LPCSTR) { return nullptr; }
int TranslateAcceleratorA(HWND, HACCEL, void*) { return 0; }
BOOL GetWindowPlacement(HWND, void*) { return FALSE; }
HWND FindWindowA(LPCSTR, LPCSTR) { return nullptr; }
HWND GetDesktopWindow(void) { return nullptr; }
BOOL SystemParametersInfoA(UINT, UINT, void*, UINT) { return FALSE; }
LONG ChangeDisplaySettingsA(void*, DWORD) { return 0; }
HMONITOR MonitorFromWindow(HWND, DWORD) { return nullptr; }
BOOL GetMonitorInfoA(HMONITOR, void*) { return FALSE; }
HCURSOR LoadCursorA(HINSTANCE, LPCSTR) { return nullptr; }
HANDLE LoadImageA(HINSTANCE, LPCSTR, UINT, int, int, UINT) { return nullptr; }
void* GetKeyboardLayout(DWORD) { return (void*)(LONG_PTR)0x04090409; }
BOOL TrackMouseEvent(void*) { return TRUE; }
BOOL OpenClipboard(HWND) { return FALSE; }
BOOL CloseClipboard(void) { return TRUE; }
BOOL EmptyClipboard(void) { return FALSE; }
HANDLE GetClipboardData(UINT) { return nullptr; }
HANDLE SetClipboardData(UINT, HANDLE) { return nullptr; }
BOOL IsClipboardFormatAvailable(UINT) { return FALSE; }

// ---- GDI: what the GDI renderer needs when the frame goes through SDL (SdlVideo.cpp) ----------------------------------
// Device contexts, palettes, fonts and stock objects are tokens; a DIB section is real memory, the frame the game draws
// into. Nothing is drawn through GDI itself: StretchBlt and DrawTextA do nothing.

namespace
{
char gaGdiToken[16];   // every DC, palette, font and stock object
struct DibSection
{
    unsigned int nMagic = 0x44494253;   // 'DIBS'
    std::vector<unsigned char> aBits;
};
}

HDC GetDC(HWND) { return (HDC)gaGdiToken; }
int ReleaseDC(HWND, HDC) { return 1; }
HDC CreateDCA(LPCSTR, LPCSTR, LPCSTR, const void*) { return (HDC)gaGdiToken; }
HDC CreateCompatibleDC(HDC) { return (HDC)gaGdiToken; }
BOOL DeleteDC(HDC) { return TRUE; }
HBITMAP CreateBitmap(int, int, UINT, UINT, const void*) { return nullptr; }
HBITMAP CreateCompatibleBitmap(HDC, int, int) { return nullptr; }

// A BITMAPINFOHEADER's width, height (negative: top-down) and bits per pixel give the size; the rows are 4-byte aligned
HBITMAP CreateDIBSection(HDC, const void* pInfo, UINT, void** ppBits, HANDLE, DWORD)
{
    const int* p = (const int*)pInfo;
    const int nWidth = p[1], nHeight = p[2] < 0 ? -p[2] : p[2];
    const int nBits = ((const unsigned short*)pInfo)[7];
    if (nWidth <= 0 || nHeight <= 0 || nBits <= 0)
    {
        if (ppBits)
            *ppBits = nullptr;
        return nullptr;
    }
    DibSection* d = new DibSection;
    d->aBits.assign((size_t)((nWidth * nBits + 31) / 32 * 4) * nHeight, 0);
    if (ppBits)
        *ppBits = d->aBits.data();
    return (HBITMAP)d;
}

HFONT CreateFontA(int, int, int, int, int, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, LPCSTR) { return (HFONT)gaGdiToken; }
HPALETTE CreatePalette(const void*) { return (HPALETTE)gaGdiToken; }
HGDIOBJ SelectObject(HDC, HGDIOBJ) { return (HGDIOBJ)gaGdiToken; }
HPALETTE SelectPalette(HDC, HPALETTE, BOOL) { return (HPALETTE)gaGdiToken; }
UINT RealizePalette(HDC) { return 0; }
UINT SetPaletteEntries(HPALETTE, UINT, UINT n, const void*) { return n; }
UINT SetDIBColorTable(HDC, UINT, UINT n, const void*) { return n; }

BOOL DeleteObject(HGDIOBJ h)
{
    if (h && h != (HGDIOBJ)gaGdiToken && ((DibSection*)h)->nMagic == 0x44494253)
    {
        ((DibSection*)h)->nMagic = 0;
        delete (DibSection*)h;
    }
    return TRUE;
}

HGDIOBJ GetStockObject(int) { return (HGDIOBJ)gaGdiToken; }
DWORD SetBkColor(HDC, DWORD) { return 0; }
int SetBkMode(HDC, int) { return 1; }
DWORD SetTextColor(HDC, DWORD) { return 0; }
int DrawTextA(HDC, LPCSTR, int, RECT*, UINT) { return 0; }
BOOL GetCharWidthA(HDC, UINT a, UINT b, int* p) { for (UINT i = a; p && i <= b; ++i) p[i - a] = 8; return TRUE; }
DWORD GetPixel(HDC, int, int) { return 0xFFFFFFFFu; }
BOOL StretchBlt(HDC, int, int, int, int, HDC, int, int, int, int, DWORD) { return TRUE; }
BOOL GdiFlush(void) { return TRUE; }
DWORD GdiSetBatchLimit(DWORD) { return 1; }

// ---- DirectDraw, the movie libraries (DirectSound is dsound.cpp's) -----------------------------------------------------

long DirectDrawCreate(void*, void** pp, void*) { if (pp) *pp = nullptr; return E_FAIL; }
long DirectDrawEnumerateA(void*, void*) { return E_FAIL; }
long DirectSoundEnumerateA(void*, void*) { return E_FAIL; }
void* BinkOpen(const char*, unsigned) { return nullptr; }
void BinkClose(void*) {}
int BinkDoFrame(void*) { return 0; }
void BinkNextFrame(void*) {}
int BinkWait(void*) { return 0; }
int BinkCopyToBuffer(void*, void*, int, unsigned, unsigned, unsigned, unsigned) { return 0; }
int BinkDDSurfaceType(void*) { return 0; }
void* BinkOpenDirectSound(unsigned long long) { return nullptr; }
int BinkSetSoundSystem(void*, unsigned long long) { return 0; }
void* SmackOpen(const char*, unsigned, unsigned) { return nullptr; }
void SmackClose(void*) {}
unsigned SmackDoFrame(void*) { return 0; }
void SmackNextFrame(void*) {}
unsigned SmackWait(void*) { return 0; }
void SmackToBuffer(void*, unsigned, unsigned, unsigned, unsigned, void*, unsigned) {}
int ijlInit(void*) { return -1; }
int ijlFree(void*) { return -1; }
int ijlWrite(void*, int) { return -1; }

// ---- IME (L6) ---------------------------------------------------------------------------------------------------------

HIMC ImmGetContext(HWND) { return nullptr; }
BOOL ImmReleaseContext(HWND, HIMC) { return TRUE; }
BOOL ImmIsIME(void*) { return FALSE; }
BOOL ImmGetOpenStatus(HIMC) { return FALSE; }
BOOL ImmSetOpenStatus(HIMC, BOOL) { return FALSE; }
BOOL ImmGetConversionStatus(HIMC, LPDWORD a, LPDWORD b) { if (a) *a = 0; if (b) *b = 0; return FALSE; }
BOOL ImmSetConversionStatus(HIMC, DWORD, DWORD) { return FALSE; }
LONG ImmGetCompositionStringA(HIMC, DWORD, void*, DWORD) { return 0; }
DWORD ImmGetCandidateListA(HIMC, DWORD, void*, DWORD) { return 0; }
DWORD ImmGetCandidateListCountA(HIMC, LPDWORD p) { if (p) *p = 0; return 0; }
BOOL ImmSimulateHotKey(HWND, DWORD) { return FALSE; }

// ---- The registry is registry.cpp's ------------------------------------------------------------------------------------


// ---- Security, services, certificates: absent --------------------------------------------------------------------------

BOOL GetUserNameA(LPSTR sz, LPDWORD pSize)
{
    const char* p = getenv("USER");
    const std::string s = p && *p ? p : "player";
    if (s.size() + 1 > *pSize)
    {
        *pSize = (DWORD)s.size() + 1;
        return FALSE;
    }
    memcpy(sz, s.c_str(), s.size() + 1);
    *pSize = (DWORD)s.size() + 1;
    return TRUE;
}

BOOL AllocateAndInitializeSid(const void*, BYTE, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, void** p) { if (p) *p = nullptr; return FALSE; }
void* FreeSid(void*) { return nullptr; }
BOOL CheckTokenMembership(HANDLE, void*, BOOL* p) { if (p) *p = FALSE; return FALSE; }
void* OpenSCManagerA(LPCSTR, LPCSTR, DWORD) { return nullptr; }
void* OpenServiceA(void*, LPCSTR, DWORD) { return nullptr; }
BOOL CloseServiceHandle(void*) { return TRUE; }
BOOL StartServiceCtrlDispatcherA(const void*) { return FALSE; }
void* RegisterServiceCtrlHandlerA(LPCSTR, void*) { return nullptr; }
BOOL SetServiceStatus(void*, void*) { return FALSE; }
LONG BNCLIENT_WinVerifyTrust(HWND, void*, void*) { return (LONG)0x800B0100; }   // TRUST_E_NOSIGNATURE
BOOL CryptQueryObject(DWORD, const void*, DWORD, DWORD, DWORD, LPDWORD, LPDWORD, LPDWORD, void**, void**, const void**) { return FALSE; }
BOOL CryptMsgGetParam(void*, DWORD, DWORD, void*, LPDWORD) { return FALSE; }
BOOL CryptMsgClose(void*) { return TRUE; }
void* CertFindCertificateInStore(void*, DWORD, DWORD, DWORD, const void*, const void*) { return nullptr; }
BOOL CertFreeCertificateContext(const void*) { return TRUE; }
BOOL CertCloseStore(void*, DWORD) { return TRUE; }
DWORD CertGetNameStringW(const void*, DWORD, DWORD, void*, char16_t* p, DWORD n) { if (p && n) p[0] = 0; return 1; }
BOOL VerQueryValueA(const void*, LPCSTR, void** pp, UINT* pn) { if (pp) *pp = nullptr; if (pn) *pn = 0; return FALSE; }
void CoTaskMemFree(void* p) { free(p); }

// ---- The shell ------------------------------------------------------------------------------------------------------------

HINSTANCE ShellExecuteA(HWND, LPCSTR, LPCSTR, LPCSTR, LPCSTR, int) { return (HINSTANCE)(LONG_PTR)2; }   // "not found"
UINT_PTR SHAppBarMessage(DWORD, void*) { return 0; }

// The folders: My Documents and the application data folders in the user's home (XDG's data folder for the latter).
// Every known folder the game asks for (its saves' folder, Saved Games) is the engine's own data folder:
// $XDG_DATA_HOME/IblisEngine (~/.local/share/IblisEngine); the game adds "Diablo II" to it
HRESULT SHGetKnownFolderPath(const void*, DWORD, HANDLE, WCHAR** ppPath)
{
    std::string s;
    if (const char* pAndroid = getenv("IBLIS_DATA_DIR"); pAndroid && *pAndroid)
    {
        s = pAndroid;
    }
    else
    {
        const char* pData = getenv("XDG_DATA_HOME");
        const char* pHome = getenv("HOME");
        s = pData && *pData ? std::string(pData) : std::string(pHome && *pHome ? pHome : "/tmp") + "/.local/share";
        mkdir(s.c_str(), 0755);
        s += "/IblisEngine";
    }
    mkdir(s.c_str(), 0755);
    const std::u16string w = Widen(ToWindows(s).c_str());
    WCHAR* p = (WCHAR*)malloc((w.size() + 1) * sizeof(WCHAR));
    memcpy(p, w.c_str(), (w.size() + 1) * sizeof(WCHAR));
    *ppPath = p;
    return 0;
}

HRESULT SHGetFolderPathA(HWND, int nFolder, HANDLE, DWORD, LPSTR szPath)
{
    if (const char* pAndroid = getenv("IBLIS_DATA_DIR"); pAndroid && *pAndroid)
    {
        mkdir(pAndroid, 0755);
        snprintf(szPath, MAX_PATH, "%s", ToWindows(pAndroid).c_str());
        return 0;
    }
    const char* pHome = getenv("HOME");
    std::string s = pHome && *pHome ? pHome : "/tmp";
    switch (nFolder & 0xFF)
    {
    case 0x05:   // CSIDL_PERSONAL (My Documents)
        break;
    case 0x1A:   // CSIDL_APPDATA
    case 0x1C:   // CSIDL_LOCAL_APPDATA
    case 0x23:   // CSIDL_COMMON_APPDATA
    {
        const char* pData = getenv("XDG_DATA_HOME");
        s = pData && *pData ? std::string(pData) : s + "/.local/share";
        break;
    }
    default:
        break;
    }
    mkdir(s.c_str(), 0755);
    snprintf(szPath, MAX_PATH, "%s", ToWindows(s).c_str());
    return 0;
}

} // extern "C"
