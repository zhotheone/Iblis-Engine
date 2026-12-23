// The Linux build's Windows API (docs/LINUX.md, L3): the types, records and functions the engine's own modern code
// (engine/platform: Settings.cpp, SdlVideo.cpp, and those of a project built on this one) and the Win32 library (engine/platform/linux/win32) use, at
// Windows x64's sizes and layouts. The game source doesn't include it: each game file declares what it calls itself.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define WINAPI
#define APIENTRY
#define CALLBACK
#ifndef __stdcall
#define __stdcall
#endif
#ifndef __int64
#define __int64 long long   // Microsoft's keyword, for code built without -fms-extensions (the same type with it)
#endif

typedef int BOOL;
typedef unsigned char BYTE;
typedef unsigned short WORD;
typedef unsigned int DWORD, UINT, ULONG;
typedef int LONG, INT;
typedef long long LONGLONG, LONG_PTR, INT_PTR, LPARAM, LRESULT;
typedef unsigned long long ULONGLONG, ULONG_PTR, UINT_PTR, DWORD_PTR, SIZE_T, WPARAM;
typedef char CHAR;
typedef char16_t WCHAR;
typedef void* HANDLE;
typedef void *HINSTANCE, *HMODULE, *HWND, *HDC, *HKEY, *HGLOBAL, *HLOCAL, *HRSRC, *HMENU, *HICON, *HCURSOR, *HBRUSH,
    *HFONT, *HBITMAP, *HPALETTE, *HGDIOBJ, *HMONITOR, *HACCEL, *HIMC;
typedef const char* LPCSTR;
typedef char* LPSTR;
typedef const WCHAR* LPCWSTR;
typedef WCHAR* LPWSTR;
typedef void* LPVOID;
typedef const void* LPCVOID;
typedef DWORD* LPDWORD;
typedef LONG HRESULT;
typedef DWORD (*LPTHREAD_START_ROUTINE)(void*);

#define TRUE 1
#define FALSE 0
#define MAX_PATH 260
#define INVALID_HANDLE_VALUE ((HANDLE)(LONG_PTR)-1)
#define INFINITE 0xFFFFFFFFu
#define WAIT_OBJECT_0 0
#define WAIT_TIMEOUT 258
#define WAIT_FAILED 0xFFFFFFFFu
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define FILE_SHARE_READ 1
#define FILE_SHARE_WRITE 2
#define CREATE_NEW 1
#define CREATE_ALWAYS 2
#define OPEN_EXISTING 3
#define OPEN_ALWAYS 4
#define TRUNCATE_EXISTING 5
#define FILE_BEGIN 0
#define FILE_CURRENT 1
#define FILE_END 2
#define INVALID_FILE_SIZE 0xFFFFFFFFu
#define INVALID_SET_FILE_POINTER 0xFFFFFFFFu
#define INVALID_FILE_ATTRIBUTES 0xFFFFFFFFu
#define FILE_ATTRIBUTE_READONLY 0x01
#define FILE_ATTRIBUTE_DIRECTORY 0x10
#define FILE_ATTRIBUTE_ARCHIVE 0x20
#define FILE_ATTRIBUTE_NORMAL 0x80
#define ERROR_SUCCESS 0
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_PATH_NOT_FOUND 3
#define ERROR_ACCESS_DENIED 5
#define ERROR_INVALID_HANDLE 6
#define ERROR_NOT_ENOUGH_MEMORY 8
#define ERROR_NO_MORE_FILES 18
#define ERROR_HANDLE_EOF 38
#define ERROR_NOT_SUPPORTED 50
#define ERROR_FILE_EXISTS 80
#define ERROR_INVALID_PARAMETER 87
#define ERROR_ALREADY_EXISTS 183
#define ERROR_MORE_DATA 234
#define ERROR_NO_MORE_ITEMS 259
#define ERROR_CALL_NOT_IMPLEMENTED 120
#define FILE_APPEND_DATA 0x0004
#define MOVEFILE_REPLACE_EXISTING 0x1
#define CP_ACP 0
#define CP_UTF8 65001
#define MB_OK 0x0
#define MB_OKCANCEL 0x1
#define MB_ICONERROR 0x10
#define MB_ICONWARNING 0x30
#define MB_SETFOREGROUND 0x10000
#define MB_TOPMOST 0x40000
#define IDOK 1
#define IDCANCEL 2

typedef struct _FILETIME { DWORD dwLowDateTime, dwHighDateTime; } FILETIME, *LPFILETIME;
typedef struct _SYSTEMTIME { WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; } SYSTEMTIME, *LPSYSTEMTIME;
typedef union _LARGE_INTEGER { struct { DWORD LowPart; LONG HighPart; }; LONGLONG QuadPart; } LARGE_INTEGER;
typedef struct _RECT { LONG left, top, right, bottom; } RECT, *LPRECT;
typedef struct _POINT { LONG x, y; } POINT, *LPPOINT;
typedef struct _SECURITY_ATTRIBUTES { DWORD nLength; void* lpSecurityDescriptor; BOOL bInheritHandle; } SECURITY_ATTRIBUTES;
typedef struct _CRITICAL_SECTION { unsigned char opaque[40]; } CRITICAL_SECTION;   // Windows x64's 40 bytes
typedef enum _GET_FILEEX_INFO_LEVELS { GetFileExInfoStandard } GET_FILEEX_INFO_LEVELS;
typedef struct _WIN32_FILE_ATTRIBUTE_DATA
{
    DWORD dwFileAttributes;
    FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
    DWORD nFileSizeHigh, nFileSizeLow;
} WIN32_FILE_ATTRIBUTE_DATA;
typedef struct _WIN32_FIND_DATAA
{
    DWORD dwFileAttributes;
    FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
    DWORD nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
    CHAR cFileName[MAX_PATH];
    CHAR cAlternateFileName[14];
} WIN32_FIND_DATAA;
typedef struct _WIN32_FIND_DATAW
{
    DWORD dwFileAttributes;
    FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
    DWORD nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
    WCHAR cFileName[MAX_PATH];
    WCHAR cAlternateFileName[14];
} WIN32_FIND_DATAW;
typedef struct _MEMORYSTATUS
{
    DWORD dwLength, dwMemoryLoad;
    SIZE_T dwTotalPhys, dwAvailPhys, dwTotalPageFile, dwAvailPageFile, dwTotalVirtual, dwAvailVirtual;
} MEMORYSTATUS;
typedef struct _SYSTEM_INFO
{
    WORD wProcessorArchitecture, wReserved;
    DWORD dwPageSize;
    void* lpMinimumApplicationAddress;
    void* lpMaximumApplicationAddress;
    DWORD_PTR dwActiveProcessorMask;
    DWORD dwNumberOfProcessors, dwProcessorType, dwAllocationGranularity;
    WORD wProcessorLevel, wProcessorRevision;
} SYSTEM_INFO;
typedef struct _OSVERSIONINFOA
{
    DWORD dwOSVersionInfoSize, dwMajorVersion, dwMinorVersion, dwBuildNumber, dwPlatformId;
    CHAR szCSDVersion[128];
} OSVERSIONINFOA;
typedef struct _TIME_ZONE_INFORMATION
{
    LONG Bias;
    WCHAR StandardName[32];
    SYSTEMTIME StandardDate;
    LONG StandardBias;
    WCHAR DaylightName[32];
    SYSTEMTIME DaylightDate;
    LONG DaylightBias;
} TIME_ZONE_INFORMATION;
typedef struct _MEMORY_BASIC_INFORMATION
{
    void* BaseAddress;
    void* AllocationBase;
    DWORD AllocationProtect;
    WORD PartitionId;
    SIZE_T RegionSize;
    DWORD State, Protect, Type;
} MEMORY_BASIC_INFORMATION;

// CreateProcessA's startup and process information (Mods.cpp's restart)
typedef struct _STARTUPINFOA
{
    DWORD cb;
    LPSTR lpReserved, lpDesktop, lpTitle;
    DWORD dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
    WORD wShowWindow, cbReserved2;
    BYTE* lpReserved2;
    HANDLE hStdInput, hStdOutput, hStdError;
} STARTUPINFOA;
typedef struct _PROCESS_INFORMATION
{
    HANDLE hProcess, hThread;
    DWORD dwProcessId, dwThreadId;
} PROCESS_INFORMATION;

#ifdef __cplusplus
extern "C" {
#endif
DWORD GetLastError(void);
void SetLastError(DWORD nError);
DWORD GetModuleFileNameA(HMODULE hModule, LPSTR szName, DWORD nSize);
LPSTR GetCommandLineA(void);
HANDLE CreateFileA(LPCSTR szName, DWORD nAccess, DWORD nShare, SECURITY_ATTRIBUTES* pSecurity, DWORD nCreation,
                   DWORD nFlags, HANDLE hTemplate);
BOOL ReadFile(HANDLE hFile, void* pBuffer, DWORD nToRead, LPDWORD pRead, void* pOverlapped);
BOOL WriteFile(HANDLE hFile, const void* pBuffer, DWORD nToWrite, LPDWORD pWritten, void* pOverlapped);
BOOL CloseHandle(HANDLE hObject);
DWORD GetTickCount(void);
DWORD GetCurrentDirectoryA(DWORD nSize, LPSTR szBuffer);
void Sleep(DWORD nMilliseconds);
BOOL SetFilePointerEx(HANDLE hFile, LARGE_INTEGER nDistance, LARGE_INTEGER* pNew, DWORD nMethod);
BOOL GetFileSizeEx(HANDLE hFile, LARGE_INTEGER* pSize);
DWORD GetFileSize(HANDLE hFile, LPDWORD pnHigh);
#define HKEY_CURRENT_USER ((HKEY)(ULONG_PTR)0x80000001u)   // registry.cpp
#define KEY_READ 0x20019
#define KEY_WRITE 0x20006
#define REG_SZ 1
#define REG_DWORD 4
LONG RegOpenKeyExA(HKEY hKey, LPCSTR szSubKey, DWORD, DWORD, HKEY* phKey);
LONG RegCreateKeyExA(HKEY hKey, LPCSTR szSubKey, DWORD, LPSTR, DWORD, DWORD, void*, HKEY* phKey, LPDWORD pDisposition);
LONG RegQueryValueExA(HKEY hKey, LPCSTR szName, LPDWORD, LPDWORD pType, BYTE* pData, LPDWORD pSize);
LONG RegSetValueExA(HKEY hKey, LPCSTR szName, DWORD, DWORD nType, const BYTE* pData, DWORD nSize);
LONG RegCloseKey(HKEY hKey);
DWORD GetFileAttributesA(LPCSTR szName);
BOOL GetFileAttributesExA(LPCSTR szName, GET_FILEEX_INFO_LEVELS eLevel, void* pData);
BOOL CreateDirectoryA(LPCSTR szName, SECURITY_ATTRIBUTES* pSecurity);
BOOL DeleteFileA(LPCSTR szName);
BOOL MoveFileExA(LPCSTR szFrom, LPCSTR szTo, DWORD nFlags);
HANDLE FindFirstFileA(LPCSTR szPattern, WIN32_FIND_DATAA* pData);
BOOL FindNextFileA(HANDLE hFind, WIN32_FIND_DATAA* pData);
BOOL FindClose(HANDLE hFind);
void GetSystemTimeAsFileTime(FILETIME* pTime);
DWORD GetEnvironmentVariableA(LPCSTR szName, LPSTR szBuffer, DWORD nSize);
int MultiByteToWideChar(UINT nCodePage, DWORD nFlags, LPCSTR szIn, int nIn, LPWSTR wszOut, int nOut);
void ExitProcess(UINT nCode);
DWORD GetCurrentThreadId(void);
// The startup and process information as void*, as the game's modules declare it for themselves (D2Win32StartupInfo.h)
BOOL CreateProcessA(LPCSTR szApplication, LPSTR szCommandLine, void* pProcessSecurity, void* pThreadSecurity,
                    BOOL bInherit, DWORD nFlags, void* pEnvironment, LPCSTR szDirectory, void* pStartup,
                    void* pInformation);
HMODULE LoadLibraryA(LPCSTR szName);
void* GetProcAddress(HMODULE hModule, LPCSTR szName);
int MessageBoxA(HWND hWnd, LPCSTR szText, LPCSTR szCaption, UINT nType);
int wsprintfA(char* szOut, const char* szFormat, ...);
// Microsoft's C library names the engine's code uses (the Win32 library's, engine/platform/linux/win32/crt.cpp)
int _stricmp(const char* szFirst, const char* szLast);
int _strnicmp(const char* szFirst, const char* szLast, size_t nCount);
char* _strdup(const char* szIn);
#ifdef __cplusplus
}
#endif

// ---- Windows and messages (engine/platform/linux/win32/window.cpp: the Linux build's windows are SDL's) ----------
typedef LRESULT (*WNDPROC)(HWND, UINT, WPARAM, LPARAM);
typedef unsigned short ATOM;
typedef struct tagMSG { HWND hwnd; UINT message; WPARAM wParam; LPARAM lParam; DWORD time; POINT pt; DWORD lPrivate; } MSG;
typedef struct tagWNDCLASSA
{
    UINT style;
    WNDPROC lpfnWndProc;
    int cbClsExtra, cbWndExtra;
    HINSTANCE hInstance;
    HICON hIcon;
    HCURSOR hCursor;
    HBRUSH hbrBackground;
    LPCSTR lpszMenuName, lpszClassName;
} WNDCLASSA;
typedef struct tagCREATESTRUCTA
{
    void* lpCreateParams;
    HINSTANCE hInstance;
    HMENU hMenu;
    HWND hwndParent;
    int cy, cx, y, x;
    LONG style;
    LPCSTR lpszName, lpszClass;
    DWORD dwExStyle;
} CREATESTRUCTA;
#define LOWORD(l) ((WORD)(((DWORD_PTR)(l)) & 0xffff))
#define HIWORD(l) ((WORD)((((DWORD_PTR)(l)) >> 16) & 0xffff))
#define MAKELPARAM(l, h) ((LPARAM)(DWORD)((WORD)(l) | ((DWORD)((WORD)(h))) << 16))
#define GET_X_LPARAM(lp) ((int)(short)LOWORD(lp))
#define GET_Y_LPARAM(lp) ((int)(short)HIWORD(lp))
#define GWLP_WNDPROC (-4)
#define GWL_STYLE (-16)
#define GWL_EXSTYLE (-20)
#define GWLP_USERDATA (-21)
#define WS_POPUP 0x80000000u
#define WS_VISIBLE 0x10000000u
#define CS_DBLCLKS 0x0008
#define PM_NOREMOVE 0
#define PM_REMOVE 1
#define WM_NULL 0x0000
#define WM_CREATE 0x0001
#define WM_DESTROY 0x0002
#define WM_MOVE 0x0003
#define WM_SIZE 0x0005
#define WM_ACTIVATE 0x0006
#define WM_SETFOCUS 0x0007
#define WM_KILLFOCUS 0x0008
#define WM_PAINT 0x000F
#define WM_CLOSE 0x0010
#define WM_QUIT 0x0012
#define WM_ACTIVATEAPP 0x001C
#define WM_GETMINMAXINFO 0x0024
#define WM_KEYDOWN 0x0100
#define WM_KEYUP 0x0101
#define WM_CHAR 0x0102
#define WM_SYSKEYDOWN 0x0104
#define WM_SYSKEYUP 0x0105
#define WM_SYSCHAR 0x0106
#define WM_MOUSEMOVE 0x0200
#define WM_LBUTTONDOWN 0x0201
#define WM_LBUTTONUP 0x0202
#define WM_LBUTTONDBLCLK 0x0203
#define WM_RBUTTONDOWN 0x0204
#define WM_RBUTTONUP 0x0205
#define WM_RBUTTONDBLCLK 0x0206
#define WM_MBUTTONDOWN 0x0207
#define WM_MBUTTONUP 0x0208
#define WM_MBUTTONDBLCLK 0x0209
#define WM_MOUSEWHEEL 0x020A
#define WM_XBUTTONDOWN 0x020B
#define WM_XBUTTONUP 0x020C
#define WM_XBUTTONDBLCLK 0x020D
#define MK_LBUTTON 0x0001
// SendInput's records, at Windows x64's layout (the engine's controller, engine/platform/Gamepad.cpp)
typedef struct tagMOUSEINPUT { LONG dx, dy; DWORD mouseData, dwFlags, time; ULONG_PTR dwExtraInfo; } MOUSEINPUT;
typedef struct tagKEYBDINPUT { WORD wVk, wScan; DWORD dwFlags, time; ULONG_PTR dwExtraInfo; } KEYBDINPUT;
typedef struct tagHARDWAREINPUT { DWORD uMsg; WORD wParamL, wParamH; } HARDWAREINPUT;
typedef struct tagINPUT { DWORD type; union { MOUSEINPUT mi; KEYBDINPUT ki; HARDWAREINPUT hi; }; } INPUT;
#define INPUT_MOUSE 0
#define INPUT_KEYBOARD 1
#define MOUSEEVENTF_LEFTDOWN 0x0002
#define MOUSEEVENTF_LEFTUP 0x0004
#define MOUSEEVENTF_RIGHTDOWN 0x0008
#define MOUSEEVENTF_RIGHTUP 0x0010
#define MOUSEEVENTF_MIDDLEDOWN 0x0020
#define MOUSEEVENTF_MIDDLEUP 0x0040
#define KEYEVENTF_KEYUP 0x0002
#define KEYEVENTF_UNICODE 0x0004
#define MAPVK_VK_TO_VSC 0
// Virtual-key codes
#define VK_LBUTTON 0x01
#define VK_RBUTTON 0x02
#define VK_MBUTTON 0x04
#define VK_BACK 0x08
#define VK_TAB 0x09
#define VK_RETURN 0x0D
#define VK_SHIFT 0x10
#define VK_CONTROL 0x11
#define VK_MENU 0x12
#define VK_PAUSE 0x13
#define VK_CAPITAL 0x14
#define VK_ESCAPE 0x1B
#define VK_SPACE 0x20
#define VK_PRIOR 0x21
#define VK_NEXT 0x22
#define VK_END 0x23
#define VK_HOME 0x24
#define VK_LEFT 0x25
#define VK_UP 0x26
#define VK_RIGHT 0x27
#define VK_DOWN 0x28
#define VK_SNAPSHOT 0x2C
#define VK_INSERT 0x2D
#define VK_DELETE 0x2E
#define VK_F1 0x70
#define VK_F10 0x79
#define VK_F12 0x7B
#define VK_NUMLOCK 0x90
#define VK_SCROLL 0x91
#define MK_RBUTTON 0x0002
#define MK_SHIFT 0x0004
#define MK_CONTROL 0x0008
#define MK_MBUTTON 0x0010

#ifdef __cplusplus
extern "C" {
#endif
LONG_PTR SetWindowLongPtrA(HWND hWnd, int nIndex, LONG_PTR nValue);
LONG_PTR GetWindowLongPtrA(HWND hWnd, int nIndex);
LRESULT CallWindowProcA(WNDPROC pfnProc, HWND hWnd, UINT nMessage, WPARAM wParam, LPARAM lParam);
LRESULT DefWindowProcA(HWND hWnd, UINT nMessage, WPARAM wParam, LPARAM lParam);
BOOL DestroyWindow(HWND hWnd);
HWND GetActiveWindow(void);
BOOL GetCursorPos(POINT* pPoint);
BOOL SetCursorPos(int x, int y);
UINT MapVirtualKeyA(UINT nCode, UINT nMapType);
UINT SendInput(UINT nInputs, INPUT* pInputs, int nSize);
typedef BOOL (*WNDENUMPROC)(HWND, LPARAM);
BOOL EnumThreadWindows(DWORD nThread, WNDENUMPROC pfnEnum, LPARAM lParam);
BOOL PostMessageA(HWND hWnd, UINT nMessage, WPARAM wParam, LPARAM lParam);
BOOL ClientToScreen(HWND hWnd, POINT* pPoint);
BOOL ScreenToClient(HWND hWnd, POINT* pPoint);
BOOL GetClientRect(HWND hWnd, RECT* pRect);
BOOL SetRect(RECT* pRect, int nLeft, int nTop, int nRight, int nBottom);
#ifdef __cplusplus
}
// The SDL window behind a window of the Linux build's (SdlVideo.cpp presents into it)
struct SDL_Window;
extern "C" SDL_Window* IblisWin_SdlWindow(HWND hWnd);
#endif
