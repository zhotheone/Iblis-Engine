// The Linux build's Win32 library (docs/LINUX.md, L3): Kernel32's calls the game makes, on POSIX.
// Every function keeps Windows' contract as far as the game relies on it: return values, last errors, handles.
#include "win32_internal.h"

#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <condition_variable>
#include <deque>
#include <dirent.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <mutex>
#include <sched.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysinfo.h>
#include <sys/time.h>
#include <atomic>
#include <thread>
#include <unistd.h>
#include <unordered_set>
#include <vector>

using namespace iblis_win32;

namespace iblis_win32
{
namespace
{
thread_local DWORD tnLastError = 0;
std::mutex gHandleLock;
std::unordered_set<Object*> gHandles;
}

HANDLE NewHandle(Object* pObject)
{
    std::lock_guard<std::mutex> tLock(gHandleLock);
    gHandles.insert(pObject);
    return (HANDLE)pObject;
}

Object* GetObject(HANDLE h, Kind eKind)
{
    std::lock_guard<std::mutex> tLock(gHandleLock);
    Object* p = (Object*)h;
    if (!gHandles.count(p) || p->eKind != eKind)
        return nullptr;
    return p;
}

bool IsPseudo(HANDLE h)
{
    return h == (HANDLE)(LONG_PTR)-1 || h == (HANDLE)(LONG_PTR)-2;
}

void SetError(DWORD nError)
{
    tnLastError = nError;
}

DWORD ErrorFromErrno(int nErrno)
{
    switch (nErrno)
    {
    case 0: return ERROR_SUCCESS;
    case ENOENT: return ERROR_FILE_NOT_FOUND;
    case ENOTDIR: return ERROR_PATH_NOT_FOUND;
    case EACCES: case EPERM: case EROFS: return ERROR_ACCESS_DENIED;
    case EEXIST: return ERROR_ALREADY_EXISTS;
    case ENOMEM: return ERROR_NOT_ENOUGH_MEMORY;
    case EBADF: return ERROR_INVALID_HANDLE;
    case EINVAL: return ERROR_INVALID_PARAMETER;
    default: return ERROR_ACCESS_DENIED;
    }
}

// ---- Paths ----------------------------------------------------------------------------------------------------------

namespace
{
// The name in DIR that matches NAME ignoring case (the exact name first).
bool FindNoCase(const std::string& sDir, const std::string& sName, std::string& sFound)
{
    struct stat tStat;
    const std::string sExact = (sDir.empty() ? std::string(".") : sDir) + "/" + sName;
    if (lstat(sExact.c_str(), &tStat) == 0)
    {
        sFound = sName;
        return true;
    }
    DIR* pDir = opendir(sDir.empty() ? "." : sDir.c_str());
    if (!pDir)
        return false;
    bool bFound = false;
    while (dirent* p = readdir(pDir))
    {
        if (strcasecmp(p->d_name, sName.c_str()) == 0)
        {
            sFound = p->d_name;
            bFound = true;
            break;
        }
    }
    closedir(pDir);
    return bFound;
}
}

std::string ToUnix(const char* szWindows)
{
    if (!szWindows)
        return std::string();
    std::string s(szWindows);
    for (char& c : s)
        if (c == '\\')
            c = '/';
    bool bAbsolute = false;
    if (s.size() >= 2 && s[1] == ':')
    {
        // Z: is the Linux root (as in Wine); another drive letter is the root too (a Windows path from a setting)
        s = s.substr(2);
        bAbsolute = true;
        if (s.empty() || s[0] != '/')
            s = "/" + s;
    }
    else if (!s.empty() && s[0] == '/')
        bAbsolute = true;
    // Collapse repeated slashes; resolve each component ignoring case where the exact one isn't there.
    std::string sOut = bAbsolute ? "" : std::string();
    size_t i = bAbsolute ? 1 : 0;
    std::string sDir = bAbsolute ? "/" : "";
    std::string sResult = bAbsolute ? "/" : "";
    bool bMissing = false;
    while (i <= s.size())
    {
        size_t j = s.find('/', i);
        if (j == std::string::npos)
            j = s.size();
        std::string sPart = s.substr(i, j - i);
        i = j + 1;
        if (sPart.empty() || sPart == ".")
            continue;
        std::string sFound = sPart;
        if (!bMissing && sPart != ".." && !FindNoCase(sResult.empty() ? "" : sResult, sPart, sFound))
            bMissing = true, sFound = sPart;
        if (!sResult.empty() && sResult.back() != '/')
            sResult += '/';
        sResult += sFound;
    }
    if (sResult.empty())
        sResult = ".";
    return sResult;
}

std::string ToWindows(const std::string& sUnix)
{
    std::string s = sUnix;
    for (char& c : s)
        if (c == '/')
            c = '\\';
    if (!s.empty() && s[0] == '\\')
        s = "Z:" + s;
    return s;
}

// ---- Text -----------------------------------------------------------------------------------------------------------

namespace
{
// Windows-1252's 0x80-0x9F (the rest of the code page is Latin-1).
const char16_t gaCp1252High[32] = {
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
    0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178};
}

std::string Narrow(const WCHAR* wsz)
{
    std::string s;
    if (!wsz)
        return s;
    for (; *wsz; ++wsz)
    {
        unsigned int c = *wsz;
        if (c < 0x80) s += (char)c;
        else if (c < 0x800) { s += (char)(0xC0 | (c >> 6)); s += (char)(0x80 | (c & 0x3F)); }
        else { s += (char)(0xE0 | (c >> 12)); s += (char)(0x80 | ((c >> 6) & 0x3F)); s += (char)(0x80 | (c & 0x3F)); }
    }
    return s;
}

std::u16string Widen(const char* sz)
{
    std::u16string s;
    if (!sz)
        return s;
    const unsigned char* p = (const unsigned char*)sz;
    while (*p)
    {
        unsigned int c = *p;
        if (c < 0x80) { s += (char16_t)c; ++p; }
        else if ((c & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) { s += (char16_t)(((c & 0x1F) << 6) | (p[1] & 0x3F)); p += 2; }
        else if ((c & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80)
        { s += (char16_t)(((c & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F)); p += 3; }
        else { s += (char16_t)c; ++p; }
    }
    return s;
}

void UnixToFileTime(long long nSeconds, long nNanoseconds, FILETIME* pTime)
{
    const unsigned long long n = (unsigned long long)(nSeconds + 11644473600LL) * 10000000ULL + nNanoseconds / 100;
    pTime->dwLowDateTime = (DWORD)n;
    pTime->dwHighDateTime = (DWORD)(n >> 32);
}
}

namespace
{
long long FileTimeToUnix(const FILETIME* p)
{
    const unsigned long long n = ((unsigned long long)p->dwHighDateTime << 32) | p->dwLowDateTime;
    return (long long)(n / 10000000ULL) - 11644473600LL;
}

struct FileObject : Object
{
    int nFd;
    explicit FileObject(int n) : Object(Kind::File), nFd(n) {}
    ~FileObject() override { if (nFd >= 0) close(nFd); }
};

struct EventObject : Object
{
    std::mutex tLock;
    std::condition_variable tCond;
    bool bManual, bSet;
    EventObject(bool bM, bool bS) : Object(Kind::Event), bManual(bM), bSet(bS) {}
};

struct ThreadObject : Object
{
    std::mutex tLock;
    std::condition_variable tCond;
    bool bDone = false, bSuspended = false;
    DWORD nExitCode = 259;    // STILL_ACTIVE
    DWORD nId = 0;
    pthread_t tThread;
    LPTHREAD_START_ROUTINE pfStart = nullptr;
    void* pParam = nullptr;
    ThreadObject() : Object(Kind::Thread) {}
};

struct FindObject : Object
{
    std::string sDir, sPattern;
    std::vector<std::string> aNames;
    size_t nNext = 0;
    FindObject() : Object(Kind::Find) {}
};

struct MappingObject : Object
{
    int nFd;
    size_t nSize;
    MappingObject(int n, size_t s) : Object(Kind::Mapping), nFd(n), nSize(s) {}
};

thread_local ThreadObject* tpThisThread = nullptr;
std::atomic<DWORD> gnNextThreadId{1000};
}

extern "C" {

// ---- Errors ---------------------------------------------------------------------------------------------------------

DWORD GetLastError(void) { return iblis_win32::tnLastError; }
void SetLastError(DWORD nError) { iblis_win32::tnLastError = nError; }

// ---- Handles --------------------------------------------------------------------------------------------------------

BOOL CloseHandle(HANDLE h)
{
    if (IsPseudo(h) || !h)
        return TRUE;
    Object* p;
    {
        std::lock_guard<std::mutex> tLock(iblis_win32::gHandleLock);
        p = (Object*)h;
        if (!iblis_win32::gHandles.count(p))
        {
            SetError(ERROR_INVALID_HANDLE);
            return FALSE;
        }
        iblis_win32::gHandles.erase(p);
    }
    if (p->eKind == Kind::Thread)
    {
        ThreadObject* t = (ThreadObject*)p;
        std::unique_lock<std::mutex> tLock(t->tLock);
        if (!t->bDone)
        {
            pthread_detach(t->tThread);
            return TRUE;    // the running thread frees its record (leaked: a closed, running thread is rare)
        }
        tLock.unlock();
        pthread_join(t->tThread, nullptr);
    }
    delete p;
    return TRUE;
}

BOOL DuplicateHandle(HANDLE, HANDLE hSource, HANDLE, HANDLE* phTarget, DWORD, BOOL, DWORD)
{
    // The game duplicates only its own thread's pseudo handle (to wait on it or name it in crash reports).
    if (phTarget)
        *phTarget = hSource;
    return TRUE;
}

// ---- Files ----------------------------------------------------------------------------------------------------------

HANDLE CreateFileA(LPCSTR szName, DWORD nAccess, DWORD, SECURITY_ATTRIBUTES*, DWORD nCreation, DWORD, HANDLE)
{
    const std::string sPath = ToUnix(szName);
    int nFlags = (nAccess & GENERIC_WRITE) ? ((nAccess & GENERIC_READ) ? O_RDWR : O_WRONLY) : O_RDONLY;
    if (nAccess & FILE_APPEND_DATA)   // appending only: every write goes to the end, as Windows' does
        nFlags = ((nAccess & GENERIC_READ) ? O_RDWR : O_WRONLY) | O_APPEND;
    switch (nCreation)
    {
    case CREATE_NEW: nFlags |= O_CREAT | O_EXCL; break;
    case CREATE_ALWAYS: nFlags |= O_CREAT | O_TRUNC; break;
    case OPEN_ALWAYS: nFlags |= O_CREAT; break;
    case TRUNCATE_EXISTING: nFlags |= O_TRUNC; break;
    default: break;
    }
    struct stat tStat;
    if (stat(sPath.c_str(), &tStat) == 0 && S_ISDIR(tStat.st_mode))
    {
        SetError(ERROR_ACCESS_DENIED);
        return INVALID_HANDLE_VALUE;
    }
    const bool bExisted = access(sPath.c_str(), F_OK) == 0;
    const int nFd = open(sPath.c_str(), nFlags | O_CLOEXEC, 0644);
    if (nFd < 0)
    {
        SetError(errno == EEXIST ? ERROR_FILE_EXISTS : ErrorFromErrno(errno));
        return INVALID_HANDLE_VALUE;
    }
    SetError((nCreation == CREATE_ALWAYS || nCreation == OPEN_ALWAYS) && bExisted ? ERROR_ALREADY_EXISTS : 0);
    return NewHandle(new FileObject(nFd));
}

HANDLE CreateFileW(LPCWSTR wszName, DWORD nAccess, DWORD nShare, SECURITY_ATTRIBUTES* pSec, DWORD nCreation, DWORD nFlags,
                   HANDLE hTemplate)
{
    return CreateFileA(Narrow(wszName).c_str(), nAccess, nShare, pSec, nCreation, nFlags, hTemplate);
}

BOOL ReadFile(HANDLE h, void* pBuffer, DWORD nToRead, LPDWORD pRead, void*)
{
    FileObject* f = (FileObject*)GetObject(h, Kind::File);
    if (pRead)
        *pRead = 0;
    if (!f)
    {
        SetError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    size_t nDone = 0;
    while (nDone < nToRead)
    {
        const ssize_t n = read(f->nFd, (char*)pBuffer + nDone, nToRead - nDone);
        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            SetError(ErrorFromErrno(errno));
            return FALSE;
        }
        if (n == 0)
            break;
        nDone += (size_t)n;
    }
    if (pRead)
        *pRead = (DWORD)nDone;
    return TRUE;
}

BOOL WriteFile(HANDLE h, const void* pBuffer, DWORD nToWrite, LPDWORD pWritten, void*)
{
    FileObject* f = (FileObject*)GetObject(h, Kind::File);
    if (pWritten)
        *pWritten = 0;
    if (!f)
    {
        SetError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    size_t nDone = 0;
    while (nDone < nToWrite)
    {
        const ssize_t n = write(f->nFd, (const char*)pBuffer + nDone, nToWrite - nDone);
        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            SetError(ErrorFromErrno(errno));
            return FALSE;
        }
        nDone += (size_t)n;
    }
    if (pWritten)
        *pWritten = (DWORD)nDone;
    return TRUE;
}

DWORD SetFilePointer(HANDLE h, LONG nDistance, LONG* pHigh, DWORD nMethod)
{
    FileObject* f = (FileObject*)GetObject(h, Kind::File);
    if (!f)
    {
        SetError(ERROR_INVALID_HANDLE);
        return INVALID_SET_FILE_POINTER;
    }
    long long nOffset = pHigh ? (((long long)*pHigh << 32) | (DWORD)nDistance) : (long long)nDistance;
    const int nWhence = nMethod == FILE_CURRENT ? SEEK_CUR : nMethod == FILE_END ? SEEK_END : SEEK_SET;
    const off_t n = lseek(f->nFd, (off_t)nOffset, nWhence);
    if (n < 0)
    {
        SetError(ERROR_INVALID_PARAMETER);
        return INVALID_SET_FILE_POINTER;
    }
    if (pHigh)
        *pHigh = (LONG)((unsigned long long)n >> 32);
    SetError(0);
    return (DWORD)n;
}

DWORD GetFileSize(HANDLE h, LPDWORD pHigh)
{
    FileObject* f = (FileObject*)GetObject(h, Kind::File);
    struct stat tStat;
    if (!f || fstat(f->nFd, &tStat) != 0)
    {
        SetError(ERROR_INVALID_HANDLE);
        return INVALID_FILE_SIZE;
    }
    if (pHigh)
        *pHigh = (DWORD)((unsigned long long)tStat.st_size >> 32);
    SetError(0);
    return (DWORD)tStat.st_size;
}

BOOL SetFilePointerEx(HANDLE h, LARGE_INTEGER nDistance, LARGE_INTEGER* pNew, DWORD nMethod)
{
    FileObject* f = (FileObject*)GetObject(h, Kind::File);
    const int nWhence = nMethod == FILE_CURRENT ? SEEK_CUR : nMethod == FILE_END ? SEEK_END : SEEK_SET;
    const off_t n = f ? lseek(f->nFd, (off_t)nDistance.QuadPart, nWhence) : -1;
    if (n < 0)
    {
        SetError(f ? ERROR_INVALID_PARAMETER : ERROR_INVALID_HANDLE);
        return FALSE;
    }
    if (pNew)
        pNew->QuadPart = n;
    SetError(0);
    return TRUE;
}

BOOL GetFileSizeEx(HANDLE h, LARGE_INTEGER* pSize)
{
    FileObject* f = (FileObject*)GetObject(h, Kind::File);
    struct stat tStat;
    if (!f || fstat(f->nFd, &tStat) != 0)
    {
        SetError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    pSize->QuadPart = tStat.st_size;
    SetError(0);
    return TRUE;
}

DWORD GetFileType(HANDLE h)
{
    return GetObject(h, Kind::File) ? 1 /* FILE_TYPE_DISK */ : 0 /* FILE_TYPE_UNKNOWN */;
}

BOOL FlushFileBuffers(HANDLE h)
{
    FileObject* f = (FileObject*)GetObject(h, Kind::File);
    return f && fsync(f->nFd) == 0;
}

BOOL GetFileTime(HANDLE h, FILETIME* pCreation, FILETIME* pAccess, FILETIME* pWrite)
{
    FileObject* f = (FileObject*)GetObject(h, Kind::File);
    struct stat tStat;
    if (!f || fstat(f->nFd, &tStat) != 0)
        return FALSE;
    if (pCreation) UnixToFileTime(tStat.st_mtim.tv_sec, tStat.st_mtim.tv_nsec, pCreation);
    if (pAccess) UnixToFileTime(tStat.st_atim.tv_sec, tStat.st_atim.tv_nsec, pAccess);
    if (pWrite) UnixToFileTime(tStat.st_mtim.tv_sec, tStat.st_mtim.tv_nsec, pWrite);
    return TRUE;
}

BOOL SetFileTime(HANDLE h, const FILETIME*, const FILETIME* pAccess, const FILETIME* pWrite)
{
    FileObject* f = (FileObject*)GetObject(h, Kind::File);
    if (!f)
        return FALSE;
    struct timespec a[2];
    a[0].tv_nsec = a[1].tv_nsec = UTIME_OMIT;
    if (pAccess) { a[0].tv_sec = FileTimeToUnix(pAccess); a[0].tv_nsec = 0; }
    if (pWrite) { a[1].tv_sec = FileTimeToUnix(pWrite); a[1].tv_nsec = 0; }
    return futimens(f->nFd, a) == 0;
}

DWORD GetFileAttributesA(LPCSTR szName)
{
    struct stat tStat;
    if (stat(ToUnix(szName).c_str(), &tStat) != 0)
    {
        SetError(ErrorFromErrno(errno));
        return INVALID_FILE_ATTRIBUTES;
    }
    DWORD n = S_ISDIR(tStat.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_ARCHIVE;
    if (!(tStat.st_mode & S_IWUSR))
        n |= FILE_ATTRIBUTE_READONLY;
    return n;
}

DWORD GetFileAttributesW(LPCWSTR wszName) { return GetFileAttributesA(Narrow(wszName).c_str()); }

BOOL GetFileAttributesExA(LPCSTR szName, GET_FILEEX_INFO_LEVELS, void* pData)
{
    struct stat tStat;
    if (stat(ToUnix(szName).c_str(), &tStat) != 0)
    {
        SetError(ErrorFromErrno(errno));
        return FALSE;
    }
    WIN32_FILE_ATTRIBUTE_DATA* p = (WIN32_FILE_ATTRIBUTE_DATA*)pData;
    p->dwFileAttributes = S_ISDIR(tStat.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_ARCHIVE;
    if (!(tStat.st_mode & S_IWUSR))
        p->dwFileAttributes |= FILE_ATTRIBUTE_READONLY;
    UnixToFileTime(tStat.st_mtim.tv_sec, tStat.st_mtim.tv_nsec, &p->ftCreationTime);
    UnixToFileTime(tStat.st_atim.tv_sec, tStat.st_atim.tv_nsec, &p->ftLastAccessTime);
    UnixToFileTime(tStat.st_mtim.tv_sec, tStat.st_mtim.tv_nsec, &p->ftLastWriteTime);
    p->nFileSizeHigh = S_ISDIR(tStat.st_mode) ? 0 : (DWORD)((unsigned long long)tStat.st_size >> 32);
    p->nFileSizeLow = S_ISDIR(tStat.st_mode) ? 0 : (DWORD)tStat.st_size;
    SetError(0);
    return TRUE;
}

BOOL MoveFileExA(LPCSTR szFrom, LPCSTR szTo, DWORD nFlags)
{
    const std::string sTo = ToUnix(szTo);
    if (!(nFlags & MOVEFILE_REPLACE_EXISTING) && access(sTo.c_str(), F_OK) == 0)
    {
        SetError(ERROR_ALREADY_EXISTS);
        return FALSE;
    }
    if (rename(ToUnix(szFrom).c_str(), sTo.c_str()) != 0)
    {
        SetError(ErrorFromErrno(errno));
        return FALSE;
    }
    SetError(0);
    return TRUE;
}

BOOL CreateDirectoryA(LPCSTR szName, SECURITY_ATTRIBUTES*)
{
    if (mkdir(ToUnix(szName).c_str(), 0755) != 0)
    {
        SetError(errno == EEXIST ? ERROR_ALREADY_EXISTS : ErrorFromErrno(errno));
        return FALSE;
    }
    return TRUE;
}

BOOL CreateDirectoryW(LPCWSTR wszName, SECURITY_ATTRIBUTES* p) { return CreateDirectoryA(Narrow(wszName).c_str(), p); }
BOOL RemoveDirectoryA(LPCSTR szName) { return rmdir(ToUnix(szName).c_str()) == 0 || (SetError(ErrorFromErrno(errno)), FALSE); }
BOOL DeleteFileA(LPCSTR szName) { return unlink(ToUnix(szName).c_str()) == 0 || (SetError(ErrorFromErrno(errno)), FALSE); }

BOOL MoveFileA(LPCSTR szFrom, LPCSTR szTo)
{
    const std::string sTo = ToUnix(szTo);
    if (access(sTo.c_str(), F_OK) == 0)
    {
        SetError(ERROR_ALREADY_EXISTS);
        return FALSE;
    }
    return rename(ToUnix(szFrom).c_str(), sTo.c_str()) == 0 || (SetError(ErrorFromErrno(errno)), FALSE);
}

BOOL CopyFileW(LPCWSTR wszFrom, LPCWSTR wszTo, BOOL bFailIfExists)
{
    const std::string sFrom = ToUnix(Narrow(wszFrom).c_str()), sTo = ToUnix(Narrow(wszTo).c_str());
    if (bFailIfExists && access(sTo.c_str(), F_OK) == 0)
    {
        SetError(ERROR_FILE_EXISTS);
        return FALSE;
    }
    FILE* pIn = fopen(sFrom.c_str(), "rb");
    if (!pIn)
    {
        SetError(ErrorFromErrno(errno));
        return FALSE;
    }
    FILE* pOut = fopen(sTo.c_str(), "wb");
    if (!pOut)
    {
        fclose(pIn);
        SetError(ErrorFromErrno(errno));
        return FALSE;
    }
    char a[65536];
    size_t n;
    while ((n = fread(a, 1, sizeof(a), pIn)) > 0)
        fwrite(a, 1, n, pOut);
    fclose(pIn);
    fclose(pOut);
    return TRUE;
}

DWORD GetCurrentDirectoryA(DWORD nSize, LPSTR szBuffer)
{
    char a[PATH_MAX];
    if (!getcwd(a, sizeof(a)))
        return 0;
    const std::string s = ToWindows(a);
    if (s.size() + 1 > nSize)
        return (DWORD)s.size() + 1;
    memcpy(szBuffer, s.c_str(), s.size() + 1);
    return (DWORD)s.size();
}

BOOL SetCurrentDirectoryA(LPCSTR szPath)
{
    return chdir(ToUnix(szPath).c_str()) == 0 || (SetError(ErrorFromErrno(errno)), FALSE);
}

DWORD GetTempPathA(DWORD nSize, LPSTR szBuffer)
{
    const char* p = getenv("TMPDIR");
    const std::string s = ToWindows(p && *p ? p : "/tmp") + "\\";
    if (s.size() + 1 > nSize)
        return (DWORD)s.size() + 1;
    memcpy(szBuffer, s.c_str(), s.size() + 1);
    return (DWORD)s.size();
}

DWORD GetTempPathW(DWORD nSize, LPWSTR wszBuffer)
{
    char a[MAX_PATH];
    const DWORD n = GetTempPathA(sizeof(a), a);
    if (!n || n >= sizeof(a))
        return n;
    const std::u16string w = Widen(a);
    if (w.size() + 1 > nSize)
        return (DWORD)w.size() + 1;
    memcpy(wszBuffer, w.c_str(), (w.size() + 1) * 2);
    return (DWORD)w.size();
}

UINT GetTempFileNameA(LPCSTR szPath, LPCSTR szPrefix, UINT nUnique, LPSTR szOut)
{
    static std::atomic<unsigned> gnCount{1};
    const unsigned n = nUnique ? nUnique : ((unsigned)getpid() * 31u + gnCount++) & 0xFFFF;
    snprintf(szOut, MAX_PATH, "%s%s%.3s%X.tmp", szPath, (szPath[0] && szPath[strlen(szPath) - 1] != '\\') ? "\\" : "",
             szPrefix ? szPrefix : "", n);
    if (!nUnique)
    {
        const int nFd = open(ToUnix(szOut).c_str(), O_CREAT | O_WRONLY | O_CLOEXEC, 0644);
        if (nFd >= 0)
            close(nFd);
    }
    return n;
}

DWORD GetWindowsDirectoryA(LPSTR szBuffer, UINT nSize)
{
    const char* s = "C:\\windows";
    if (strlen(s) + 1 > nSize)
        return (DWORD)strlen(s) + 1;
    strcpy(szBuffer, s);
    return (DWORD)strlen(s);
}

BOOL GetDiskFreeSpaceA(LPCSTR szRoot, LPDWORD pSectorsPerCluster, LPDWORD pBytesPerSector, LPDWORD pFreeClusters,
                       LPDWORD pTotalClusters)
{
    struct statvfs t;
    const char* szData = getenv("IBLIS_DATA_DIR");
    const std::string sPath = (szData && *szData) ? std::string(szData) : (szRoot ? ToUnix(szRoot) : std::string("."));
    if (statvfs(sPath.c_str(), &t) != 0 && statvfs(".", &t) != 0)
        return FALSE;
    const unsigned long long nFree = (unsigned long long)t.f_bavail * t.f_frsize;
    const unsigned long long nTotal = (unsigned long long)t.f_blocks * t.f_frsize;
    if (pSectorsPerCluster) *pSectorsPerCluster = 8;
    if (pBytesPerSector) *pBytesPerSector = 512;
    if (pFreeClusters) *pFreeClusters = (DWORD)std::min<unsigned long long>(nFree / 4096, 0xFFFFFFFFu);
    if (pTotalClusters) *pTotalClusters = (DWORD)std::min<unsigned long long>(nTotal / 4096, 0xFFFFFFFFu);
    return TRUE;
}

UINT GetDriveTypeA(LPCSTR) { return 3; /* DRIVE_FIXED */ }

DWORD GetLogicalDriveStringsA(DWORD nSize, LPSTR szBuffer)
{
    static const char s[] = "C:\\\0Z:\\\0";
    if (nSize < sizeof(s))
        return sizeof(s);
    memcpy(szBuffer, s, sizeof(s));
    return sizeof(s) - 1;
}

BOOL GetVolumeInformationA(LPCSTR, LPSTR szName, DWORD nNameSize, LPDWORD pSerial, LPDWORD pMaxComponent, LPDWORD pFlags,
                           LPSTR szFs, DWORD nFsSize)
{
    if (szName && nNameSize) szName[0] = 0;
    if (pSerial) *pSerial = 0x1B1B5000;
    if (pMaxComponent) *pMaxComponent = 255;
    if (pFlags) *pFlags = 0;
    if (szFs && nFsSize) snprintf(szFs, nFsSize, "NTFS");
    return TRUE;
}

// ---- Finding files ---------------------------------------------------------------------------------------------------

namespace
{
bool FillFind(FindObject* f, WIN32_FIND_DATAA* pData)
{
    while (f->nNext < f->aNames.size())
    {
        const std::string& sName = f->aNames[f->nNext++];
        const std::string sFull = (f->sDir.empty() ? "." : f->sDir) + "/" + sName;
        struct stat tStat;
        if (stat(sFull.c_str(), &tStat) != 0)
            continue;
        memset(pData, 0, sizeof(*pData));
        pData->dwFileAttributes = S_ISDIR(tStat.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_ARCHIVE;
        UnixToFileTime(tStat.st_mtim.tv_sec, tStat.st_mtim.tv_nsec, &pData->ftCreationTime);
        UnixToFileTime(tStat.st_atim.tv_sec, tStat.st_atim.tv_nsec, &pData->ftLastAccessTime);
        UnixToFileTime(tStat.st_mtim.tv_sec, tStat.st_mtim.tv_nsec, &pData->ftLastWriteTime);
        pData->nFileSizeHigh = (DWORD)((unsigned long long)tStat.st_size >> 32);
        pData->nFileSizeLow = (DWORD)tStat.st_size;
        snprintf(pData->cFileName, MAX_PATH, "%s", sName.c_str());
        return true;
    }
    return false;
}
}

HANDLE FindFirstFileA(LPCSTR szPattern, WIN32_FIND_DATAA* pData)
{
    std::string s = szPattern ? szPattern : "";
    for (char& c : s)
        if (c == '\\')
            c = '/';
    const size_t nSlash = s.find_last_of('/');
    FindObject* f = new FindObject;
    f->sPattern = nSlash == std::string::npos ? s : s.substr(nSlash + 1);
    f->sDir = nSlash == std::string::npos ? std::string() : ToUnix(s.substr(0, nSlash + 1).c_str());
    if (f->sPattern == "*.*")
        f->sPattern = "*";
    DIR* pDir = opendir(f->sDir.empty() ? "." : f->sDir.c_str());
    if (pDir)
    {
        while (dirent* p = readdir(pDir))
            if (fnmatch(f->sPattern.c_str(), p->d_name, FNM_CASEFOLD) == 0)
                f->aNames.push_back(p->d_name);
        closedir(pDir);
    }
    if (!FillFind(f, pData))
    {
        delete f;
        SetError(ERROR_FILE_NOT_FOUND);
        return INVALID_HANDLE_VALUE;
    }
    return NewHandle(f);
}

BOOL FindNextFileA(HANDLE h, WIN32_FIND_DATAA* pData)
{
    FindObject* f = (FindObject*)GetObject(h, Kind::Find);
    if (!f || !FillFind(f, pData))
    {
        SetError(ERROR_NO_MORE_FILES);
        return FALSE;
    }
    return TRUE;
}

HANDLE FindFirstFileW(LPCWSTR wszPattern, WIN32_FIND_DATAW* pData)
{
    WIN32_FIND_DATAA t;
    HANDLE h = FindFirstFileA(Narrow(wszPattern).c_str(), &t);
    if (h == INVALID_HANDLE_VALUE)
        return h;
    memset(pData, 0, sizeof(*pData));
    memcpy(pData, &t, offsetof(WIN32_FIND_DATAA, cFileName));
    const std::u16string w = Widen(t.cFileName);
    memcpy(pData->cFileName, w.c_str(), std::min<size_t>(w.size(), MAX_PATH - 1) * 2);
    return h;
}

BOOL FindClose(HANDLE h)
{
    return GetObject(h, Kind::Find) ? CloseHandle(h) : FALSE;
}

// ---- File mappings ---------------------------------------------------------------------------------------------------

HANDLE CreateFileMappingA(HANDLE hFile, SECURITY_ATTRIBUTES*, DWORD, DWORD nHigh, DWORD nLow, LPCSTR)
{
    FileObject* f = (FileObject*)GetObject(hFile, Kind::File);
    if (!f)
    {
        SetError(ERROR_INVALID_HANDLE);
        return nullptr;
    }
    size_t n = ((size_t)nHigh << 32) | nLow;
    if (!n)
    {
        struct stat tStat;
        fstat(f->nFd, &tStat);
        n = (size_t)tStat.st_size;
    }
    return NewHandle(new MappingObject(dup(f->nFd), n));
}

void* MapViewOfFile(HANDLE hMapping, DWORD nAccess, DWORD nHigh, DWORD nLow, SIZE_T nBytes)
{
    MappingObject* m = (MappingObject*)GetObject(hMapping, Kind::Mapping);
    if (!m)
        return nullptr;
    const size_t nOffset = ((size_t)nHigh << 32) | nLow;
    const size_t n = nBytes ? nBytes : m->nSize - nOffset;
    void* p = mmap(nullptr, n, (nAccess & 2) ? PROT_READ | PROT_WRITE : PROT_READ, MAP_SHARED, m->nFd, (off_t)nOffset);
    return p == MAP_FAILED ? nullptr : p;
}

BOOL UnmapViewOfFile(const void* p)
{
    // The size isn't known here; the game unmaps only at exit. Leave the pages to the process's end.
    (void)p;
    return TRUE;
}

// ---- Time -----------------------------------------------------------------------------------------------------------

DWORD GetTickCount(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (DWORD)((unsigned long long)t.tv_sec * 1000ULL + (unsigned long long)t.tv_nsec / 1000000ULL);
}

DWORD timeGetTime(void) { return GetTickCount(); }

BOOL QueryPerformanceCounter(LARGE_INTEGER* p)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    p->QuadPart = (long long)t.tv_sec * 10000000LL + t.tv_nsec / 100;   // 10 MHz, as Windows 10 reports
    return TRUE;
}

BOOL QueryPerformanceFrequency(LARGE_INTEGER* p)
{
    p->QuadPart = 10000000LL;
    return TRUE;
}

void Sleep(DWORD nMilliseconds)
{
    if (!nMilliseconds)
    {
        sched_yield();
        return;
    }
    struct timespec t = {(time_t)(nMilliseconds / 1000), (long)(nMilliseconds % 1000) * 1000000L};
    while (nanosleep(&t, &t) != 0 && errno == EINTR) {}
}

static void TmToSystemTime(const struct tm* p, int nMs, SYSTEMTIME* s)
{
    s->wYear = (WORD)(p->tm_year + 1900);
    s->wMonth = (WORD)(p->tm_mon + 1);
    s->wDayOfWeek = (WORD)p->tm_wday;
    s->wDay = (WORD)p->tm_mday;
    s->wHour = (WORD)p->tm_hour;
    s->wMinute = (WORD)p->tm_min;
    s->wSecond = (WORD)p->tm_sec;
    s->wMilliseconds = (WORD)nMs;
}

void GetSystemTime(SYSTEMTIME* s)
{
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    struct tm tm;
    gmtime_r(&t.tv_sec, &tm);
    TmToSystemTime(&tm, (int)(t.tv_nsec / 1000000), s);
}

void GetLocalTime(SYSTEMTIME* s)
{
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    struct tm tm;
    localtime_r(&t.tv_sec, &tm);
    TmToSystemTime(&tm, (int)(t.tv_nsec / 1000000), s);
}

void GetSystemTimeAsFileTime(FILETIME* p)
{
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    UnixToFileTime(t.tv_sec, t.tv_nsec, p);
}

BOOL FileTimeToSystemTime(const FILETIME* p, SYSTEMTIME* s)
{
    const unsigned long long n = ((unsigned long long)p->dwHighDateTime << 32) | p->dwLowDateTime;
    const time_t nSec = (time_t)((long long)(n / 10000000ULL) - 11644473600LL);
    struct tm tm;
    gmtime_r(&nSec, &tm);
    TmToSystemTime(&tm, (int)((n / 10000ULL) % 1000ULL), s);
    return TRUE;
}

BOOL SystemTimeToFileTime(const SYSTEMTIME* s, FILETIME* p)
{
    struct tm tm = {};
    tm.tm_year = s->wYear - 1900;
    tm.tm_mon = s->wMonth - 1;
    tm.tm_mday = s->wDay;
    tm.tm_hour = s->wHour;
    tm.tm_min = s->wMinute;
    tm.tm_sec = s->wSecond;
    UnixToFileTime((long long)timegm(&tm), (long)s->wMilliseconds * 1000000L, p);
    return TRUE;
}

BOOL FileTimeToLocalFileTime(const FILETIME* pIn, FILETIME* pOut)
{
    const time_t nSec = (time_t)FileTimeToUnix(pIn);
    struct tm tm;
    localtime_r(&nSec, &tm);
    const unsigned long long n = ((unsigned long long)pIn->dwHighDateTime << 32) | pIn->dwLowDateTime;
    const unsigned long long m = n + (long long)tm.tm_gmtoff * 10000000LL;
    pOut->dwLowDateTime = (DWORD)m;
    pOut->dwHighDateTime = (DWORD)(m >> 32);
    return TRUE;
}

LONG CompareFileTime(const FILETIME* a, const FILETIME* b)
{
    const unsigned long long x = ((unsigned long long)a->dwHighDateTime << 32) | a->dwLowDateTime;
    const unsigned long long y = ((unsigned long long)b->dwHighDateTime << 32) | b->dwLowDateTime;
    return x < y ? -1 : x > y ? 1 : 0;
}

DWORD GetTimeZoneInformation(TIME_ZONE_INFORMATION* p)
{
    memset(p, 0, sizeof(*p));
    time_t n = time(nullptr);
    struct tm tm;
    localtime_r(&n, &tm);
    p->Bias = (LONG)(-tm.tm_gmtoff / 60);
    return 0;   // TIME_ZONE_ID_UNKNOWN
}

// ---- Critical sections, interlocked, events --------------------------------------------------------------------------

static_assert(sizeof(pthread_mutex_t) <= sizeof(CRITICAL_SECTION), "a mutex fits in Windows x64's CRITICAL_SECTION");

void InitializeCriticalSection(CRITICAL_SECTION* p)
{
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init((pthread_mutex_t*)p, &a);
    pthread_mutexattr_destroy(&a);
}

void DeleteCriticalSection(CRITICAL_SECTION* p) { pthread_mutex_destroy((pthread_mutex_t*)p); }
void EnterCriticalSection(CRITICAL_SECTION* p) { pthread_mutex_lock((pthread_mutex_t*)p); }
void LeaveCriticalSection(CRITICAL_SECTION* p) { pthread_mutex_unlock((pthread_mutex_t*)p); }

LONG InterlockedIncrement(volatile LONG* p) { return __atomic_add_fetch(p, 1, __ATOMIC_SEQ_CST); }
LONG InterlockedDecrement(volatile LONG* p) { return __atomic_sub_fetch(p, 1, __ATOMIC_SEQ_CST); }
LONG InterlockedExchange(volatile LONG* p, LONG n) { return __atomic_exchange_n(p, n, __ATOMIC_SEQ_CST); }
LONG InterlockedCompareExchange(volatile LONG* p, LONG nExchange, LONG nComparand)
{
    __atomic_compare_exchange_n(p, &nComparand, nExchange, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return nComparand;
}

HANDLE CreateEventA(SECURITY_ATTRIBUTES*, BOOL bManual, BOOL bInitial, LPCSTR)
{
    return NewHandle(new EventObject(bManual != 0, bInitial != 0));
}

HANDLE CreateEventW(SECURITY_ATTRIBUTES* p, BOOL bManual, BOOL bInitial, LPCWSTR) { return CreateEventA(p, bManual, bInitial, nullptr); }
HANDLE OpenEventA(DWORD, BOOL, LPCSTR) { SetError(ERROR_FILE_NOT_FOUND); return nullptr; }

BOOL SetEvent(HANDLE h)
{
    EventObject* e = (EventObject*)GetObject(h, Kind::Event);
    if (!e)
        return FALSE;
    std::lock_guard<std::mutex> tLock(e->tLock);
    e->bSet = true;
    e->tCond.notify_all();
    return TRUE;
}

BOOL ResetEvent(HANDLE h)
{
    EventObject* e = (EventObject*)GetObject(h, Kind::Event);
    if (!e)
        return FALSE;
    std::lock_guard<std::mutex> tLock(e->tLock);
    e->bSet = false;
    return TRUE;
}

DWORD WaitForSingleObject(HANDLE h, DWORD nMilliseconds)
{
    const auto tUntil = std::chrono::steady_clock::now() + std::chrono::milliseconds(nMilliseconds);
    if (EventObject* e = (EventObject*)GetObject(h, Kind::Event))
    {
        std::unique_lock<std::mutex> tLock(e->tLock);
        auto fnReady = [e] { return e->bSet; };
        if (nMilliseconds == INFINITE)
            e->tCond.wait(tLock, fnReady);
        else if (!e->tCond.wait_until(tLock, tUntil, fnReady))
            return WAIT_TIMEOUT;
        if (!e->bManual)
            e->bSet = false;
        return WAIT_OBJECT_0;
    }
    if (ThreadObject* t = (ThreadObject*)GetObject(h, Kind::Thread))
    {
        std::unique_lock<std::mutex> tLock(t->tLock);
        auto fnDone = [t] { return t->bDone; };
        if (nMilliseconds == INFINITE)
            t->tCond.wait(tLock, fnDone);
        else if (!t->tCond.wait_until(tLock, tUntil, fnDone))
            return WAIT_TIMEOUT;
        return WAIT_OBJECT_0;
    }
    SetError(ERROR_INVALID_HANDLE);
    return WAIT_FAILED;
}

DWORD WaitForMultipleObjects(DWORD nCount, const HANDLE* pHandles, BOOL bAll, DWORD nMilliseconds)
{
    const DWORD nStart = GetTickCount();
    for (;;)
    {
        DWORD nReady = 0;
        for (DWORD i = 0; i < nCount; ++i)
        {
            if (WaitForSingleObject(pHandles[i], 0) == WAIT_OBJECT_0)
            {
                if (!bAll)
                    return WAIT_OBJECT_0 + i;
                ++nReady;
            }
        }
        if (bAll && nReady == nCount)
            return WAIT_OBJECT_0;
        if (nMilliseconds != INFINITE && GetTickCount() - nStart >= nMilliseconds)
            return WAIT_TIMEOUT;
        Sleep(1);
    }
}

// ---- Threads and processes -------------------------------------------------------------------------------------------

static void* ThreadMain(void* pArg)
{
    ThreadObject* t = (ThreadObject*)pArg;
    tpThisThread = t;
    {
        std::unique_lock<std::mutex> tLock(t->tLock);
        t->tCond.wait(tLock, [t] { return !t->bSuspended; });
    }
    const DWORD n = t->pfStart(t->pParam);
    std::lock_guard<std::mutex> tLock(t->tLock);
    t->nExitCode = n;
    t->bDone = true;
    t->tCond.notify_all();
    return nullptr;
}

HANDLE CreateThread(SECURITY_ATTRIBUTES*, SIZE_T nStack, LPTHREAD_START_ROUTINE pfStart, void* pParam, DWORD nFlags, LPDWORD pId)
{
    ThreadObject* t = new ThreadObject;
    t->pfStart = pfStart;
    t->pParam = pParam;
    t->bSuspended = (nFlags & 4) != 0;   // CREATE_SUSPENDED
    t->nId = gnNextThreadId++;
    pthread_attr_t a;
    pthread_attr_init(&a);
    if (nStack)
        pthread_attr_setstacksize(&a, std::max<size_t>(nStack, 256 * 1024));
    HANDLE h = NewHandle(t);
    if (pthread_create(&t->tThread, &a, ThreadMain, t) != 0)
    {
        pthread_attr_destroy(&a);
        CloseHandle(h);
        SetError(ERROR_NOT_ENOUGH_MEMORY);
        return nullptr;
    }
    pthread_attr_destroy(&a);
    if (pId)
        *pId = t->nId;
    return h;
}

DWORD ResumeThread(HANDLE h)
{
    ThreadObject* t = (ThreadObject*)GetObject(h, Kind::Thread);
    if (!t)
        return (DWORD)-1;
    std::lock_guard<std::mutex> tLock(t->tLock);
    const DWORD n = t->bSuspended ? 1 : 0;
    t->bSuspended = false;
    t->tCond.notify_all();
    return n;
}

DWORD SuspendThread(HANDLE) { return (DWORD)-1; }   // only crash reports suspend threads
void ExitThread(DWORD nCode)
{
    if (ThreadObject* t = tpThisThread)
    {
        std::lock_guard<std::mutex> tLock(t->tLock);
        t->nExitCode = nCode;
        t->bDone = true;
        t->tCond.notify_all();
    }
    pthread_exit(nullptr);
}

HANDLE GetCurrentThread(void) { return (HANDLE)(LONG_PTR)-2; }
HANDLE GetCurrentProcess(void) { return (HANDLE)(LONG_PTR)-1; }
DWORD GetCurrentThreadId(void)
{
    static thread_local DWORD tnId = 0;
    if (!tnId)
        tnId = tpThisThread ? tpThisThread->nId : gnNextThreadId++;
    return tnId;
}
DWORD GetCurrentProcessId(void) { return (DWORD)getpid(); }
DWORD GetProcessId(HANDLE) { return (DWORD)getpid(); }
int GetThreadPriority(HANDLE) { return 0; }
BOOL SetThreadPriority(HANDLE, int) { return TRUE; }
HANDLE OpenThread(DWORD, BOOL, DWORD) { return nullptr; }
BOOL GetThreadContext(HANDLE, void*) { return FALSE; }
HANDLE OpenProcess(DWORD, BOOL, DWORD) { SetError(ERROR_ACCESS_DENIED); return nullptr; }
BOOL ReadProcessMemory(HANDLE, const void*, void*, SIZE_T, SIZE_T* pRead) { if (pRead) *pRead = 0; return FALSE; }
// A new process: the program (a Windows path, the application name or the command line's first word) run with the
// command line's words as its arguments. Windows' splitting: spaces separate words and double quotes group them (the
// game's command lines need no backslash rules). The new process gets none of this one's files (sockets, sound),
// which Windows' processes don't inherit unless asked, so a game restarting itself (Mods.cpp) can listen again.
// The handles are null (CloseHandle takes them); the ids are the process's.
static std::vector<std::string> SplitCommandLine(const char* sz)
{
    std::vector<std::string> aWords;
    std::string sWord;
    bool bWord = false, bQuoted = false;
    for (; sz && *sz; ++sz)
    {
        if (*sz == '"')
            bQuoted = !bQuoted, bWord = true;
        else if ((*sz == ' ' || *sz == '\t') && !bQuoted)
        {
            if (bWord)
                aWords.push_back(sWord);
            sWord.clear();
            bWord = false;
        }
        else
            sWord += *sz, bWord = true;
    }
    if (bWord)
        aWords.push_back(sWord);
    return aWords;
}

BOOL CreateProcessA(LPCSTR szApplication, LPSTR szCommandLine, void*, void*, BOOL, DWORD, void*, LPCSTR szDirectory,
                    void*, void* pInformation)
{
    std::vector<std::string> aArgs = SplitCommandLine(szCommandLine);
    const std::string sProgram = szApplication ? szApplication : (aArgs.empty() ? "" : aArgs[0]);
    if (sProgram.empty())
    {
        SetError(ERROR_FILE_NOT_FOUND);
        return FALSE;
    }
    if (aArgs.empty())
        aArgs.push_back(sProgram);
    aArgs[0] = ToUnix(sProgram.c_str());
    const std::string sDirectory = szDirectory ? ToUnix(szDirectory) : std::string();
    std::vector<char*> aArgv;
    for (std::string& s : aArgs)
        aArgv.push_back(&s[0]);
    aArgv.push_back(nullptr);

    // The child reports a failed exec through a pipe that closes on a successful one
    int aPipe[2];
    if (pipe2(aPipe, O_CLOEXEC) != 0)
    {
        SetError(ErrorFromErrno(errno));
        return FALSE;
    }
    const pid_t nPid = fork();
    if (nPid == 0)
    {
        // Only async-signal-safe calls here: every file but the standard ones and the pipe closes on exec
#ifdef SYS_close_range
        if (syscall(SYS_close_range, 3u, ~0u, 4u /* CLOSE_RANGE_CLOEXEC */) != 0)
#endif
            for (int i = 3; i < 4096; ++i)
                if (i != aPipe[1])
                    fcntl(i, F_SETFD, FD_CLOEXEC);
        if (sDirectory.empty() || chdir(sDirectory.c_str()) == 0)
            execv(aArgv[0], aArgv.data());
        const int nError = errno;
        (void)!write(aPipe[1], &nError, sizeof(nError));
        _exit(127);
    }
    close(aPipe[1]);
    int nError = nPid < 0 ? errno : 0;
    if (nPid > 0 && read(aPipe[0], &nError, sizeof(nError)) == (ssize_t)sizeof(nError))
        waitpid(nPid, nullptr, 0);
    else if (nPid > 0)
        nError = 0;
    close(aPipe[0]);
    if (nError)
    {
        SetError(ErrorFromErrno(nError));
        return FALSE;
    }
    if (pInformation)
    {
        PROCESS_INFORMATION* p = (PROCESS_INFORMATION*)pInformation;
        p->hProcess = p->hThread = nullptr;
        p->dwProcessId = p->dwThreadId = (DWORD)nPid;
    }
    return TRUE;
}
BOOL CreateProcessW(LPCWSTR, LPWSTR, void*, void*, BOOL, DWORD, void*, LPCWSTR, void*, void*) { SetError(ERROR_NOT_SUPPORTED); return FALSE; }
BOOL GetExitCodeProcess(HANDLE, LPDWORD pCode) { if (pCode) *pCode = 259; return TRUE; }
void ExitProcess(UINT nCode) { fflush(nullptr); _exit((int)nCode); }
BOOL TerminateProcess(HANDLE h, UINT nCode)
{
    if (h == GetCurrentProcess())
        ExitProcess(nCode);
    return FALSE;
}

// ---- Memory ---------------------------------------------------------------------------------------------------------

void* VirtualAlloc(void* pAddress, SIZE_T nSize, DWORD nType, DWORD nProtect)
{
    (void)nProtect;
    if (pAddress && !(nType & 0x2000))   // a commit of reserved pages: they are already usable
        return pAddress;
    void* p = mmap(pAddress, nSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED)
    {
        SetError(ERROR_NOT_ENOUGH_MEMORY);
        return nullptr;
    }
    return p;
}

BOOL VirtualFree(void* p, SIZE_T nSize, DWORD nType)
{
    if (nType & 0x8000)   // MEM_RELEASE: Windows wants size 0 and frees the whole reservation
    {
        // The size of the reservation isn't kept: callers in the game release only what they reserved whole, and
        // only at shutdown; the pages are left mapped.
        (void)p;
        return TRUE;
    }
    if (nSize)
        madvise(p, nSize, MADV_DONTNEED);
    return TRUE;
}

SIZE_T VirtualQuery(const void* p, MEMORY_BASIC_INFORMATION* pInfo, SIZE_T nSize)
{
    if (nSize < sizeof(*pInfo))
        return 0;
    memset(pInfo, 0, sizeof(*pInfo));
    pInfo->BaseAddress = (void*)((uintptr_t)p & ~(uintptr_t)4095);
    pInfo->AllocationBase = pInfo->BaseAddress;
    pInfo->RegionSize = 4096;
    pInfo->State = 0x1000;   // MEM_COMMIT
    pInfo->Protect = 4;      // PAGE_READWRITE
    pInfo->Type = 0x20000;   // MEM_PRIVATE
    return sizeof(*pInfo);
}

HANDLE GetProcessHeap(void) { return (HANDLE)(LONG_PTR)0x10000; }
void* HeapAlloc(HANDLE, DWORD nFlags, SIZE_T nSize) { return (nFlags & 8) ? calloc(1, nSize ? nSize : 1) : malloc(nSize ? nSize : 1); }
BOOL HeapFree(HANDLE, DWORD, void* p) { free(p); return TRUE; }
HGLOBAL GlobalAlloc(UINT nFlags, SIZE_T nSize) { return (nFlags & 0x40) ? calloc(1, nSize ? nSize : 1) : malloc(nSize ? nSize : 1); }
HGLOBAL GlobalFree(HGLOBAL p) { free(p); return nullptr; }
void* GlobalLock(HGLOBAL p) { return p; }
BOOL GlobalUnlock(HGLOBAL) { return TRUE; }
HLOCAL LocalAlloc(UINT nFlags, SIZE_T nSize) { return (nFlags & 0x40) ? calloc(1, nSize ? nSize : 1) : malloc(nSize ? nSize : 1); }
HLOCAL LocalFree(HLOCAL p) { free(p); return nullptr; }

void GlobalMemoryStatus(MEMORYSTATUS* p)
{
    struct sysinfo t;
    sysinfo(&t);
    memset(p, 0, sizeof(*p));
    p->dwLength = sizeof(*p);
    p->dwTotalPhys = (SIZE_T)t.totalram * t.mem_unit;
    p->dwAvailPhys = (SIZE_T)t.freeram * t.mem_unit;
    p->dwTotalPageFile = p->dwTotalPhys + (SIZE_T)t.totalswap * t.mem_unit;
    p->dwAvailPageFile = p->dwAvailPhys + (SIZE_T)t.freeswap * t.mem_unit;
    p->dwTotalVirtual = (SIZE_T)1 << 47;
    p->dwAvailVirtual = (SIZE_T)1 << 46;
    p->dwMemoryLoad = p->dwTotalPhys ? (DWORD)(100 - p->dwAvailPhys * 100 / p->dwTotalPhys) : 0;
}

BOOL IsBadReadPtr(const void* p, UINT_PTR) { return p == nullptr; }
BOOL IsBadCodePtr(void* p) { return p == nullptr; }
BOOL IsBadStringPtrA(LPCSTR p, UINT_PTR) { return p == nullptr; }

// ---- Modules and resources -------------------------------------------------------------------------------------------

static char gszExeBase;   // the "module" the game's own handle names

static char gszShell32;    // Shell32.dll, for the functions the game looks up in it (GetProcAddress)
HMODULE GetModuleHandleA(LPCSTR szName)
{
    if (!szName)
        return (HMODULE)&gszExeBase;
    return strcasecmp(szName, "shell32.dll") == 0 || strcasecmp(szName, "shell32") == 0 ? (HMODULE)&gszShell32 : nullptr;
}
HMODULE GetModuleHandleW(LPCWSTR wszName) { return wszName ? nullptr : (HMODULE)&gszExeBase; }

DWORD GetModuleFileNameA(HMODULE hModule, LPSTR szName, DWORD nSize)
{
    if (hModule && hModule != (HMODULE)&gszExeBase)
        return 0;
    std::string sUnix;
    if (const char* szData = getenv("IBLIS_DATA_DIR"); szData && *szData)
    {
        sUnix = std::string(szData) + "/IblisEngine";
    }
    else
    {
        char a[PATH_MAX];
        const ssize_t n = readlink("/proc/self/exe", a, sizeof(a) - 1);
        if (n <= 0)
            return 0;
        a[n] = 0;
        sUnix = a;
    }
    const std::string s = ToWindows(sUnix.c_str());
    if (!nSize)
        return 0;
    const size_t nCopy = std::min<size_t>(s.size(), nSize - 1);
    memcpy(szName, s.c_str(), nCopy);
    szName[nCopy] = 0;
    if (s.size() >= nSize)
    {
        SetError(122);   // ERROR_INSUFFICIENT_BUFFER
        return nSize;
    }
    return (DWORD)s.size();
}

DWORD GetModuleFileNameExA(HANDLE, HMODULE hModule, LPSTR szName, DWORD nSize) { return GetModuleFileNameA(hModule, szName, nSize); }
BOOL GetModuleInformation(HANDLE, HMODULE, void*, DWORD) { return FALSE; }
HMODULE LoadLibraryA(LPCSTR) { SetError(ERROR_FILE_NOT_FOUND); return nullptr; }
HMODULE LoadLibraryW(LPCWSTR) { SetError(ERROR_FILE_NOT_FOUND); return nullptr; }
// A file loaded as data (LOAD_LIBRARY_AS_DATAFILE: the game's language file, D2.LNG) is a module with no resources
// on Linux: there is no Windows library to load, but the file is there, as the game checks.
HMODULE LoadLibraryExA(LPCSTR szName, HANDLE, DWORD nFlags)
{
    struct stat tStat;
    if ((nFlags & 0x2) && szName && stat(ToUnix(szName).c_str(), &tStat) == 0 && S_ISREG(tStat.st_mode))
        return (HMODULE)NewHandle(new Object(Kind::Module));
    SetError(ERROR_FILE_NOT_FOUND);
    return nullptr;
}
HRESULT SHGetKnownFolderPath(const void* pId, DWORD nFlags, HANDLE hToken, WCHAR** ppPath);   // user32.cpp
void* GetProcAddress(HMODULE h, LPCSTR szName)
{
    // SHGetKnownFolderPath: the save folder (Fog's ERRORMANAGER_GetDefaultSavePath, "Saved Games\Diablo II")
    if (h == (HMODULE)&gszShell32 && (ULONG_PTR)szName > 0xFFFF && strcmp(szName, "SHGetKnownFolderPath") == 0)
        return (void*)&SHGetKnownFolderPath;
    return nullptr;
}
BOOL FreeLibrary(HMODULE h) { return GetObject(h, Kind::Module) ? CloseHandle(h) : TRUE; }
HRSRC FindResourceA(HMODULE, LPCSTR, LPCSTR) { return nullptr; }
HGLOBAL LoadResource(HMODULE, HRSRC) { return nullptr; }
void* LockResource(HGLOBAL) { return nullptr; }
DWORD SizeofResource(HMODULE, HRSRC) { return 0; }
BOOL FreeResource(HGLOBAL) { return TRUE; }
int LoadStringA(HINSTANCE, UINT, LPSTR szBuffer, int nSize) { if (szBuffer && nSize > 0) szBuffer[0] = 0; return 0; }

// ---- The system ------------------------------------------------------------------------------------------------------

void GetSystemInfo(SYSTEM_INFO* p)
{
    memset(p, 0, sizeof(*p));
    p->wProcessorArchitecture = 9;   // AMD64
    p->dwPageSize = 4096;
    p->lpMinimumApplicationAddress = (void*)0x10000;
    p->lpMaximumApplicationAddress = (void*)0x7FFFFFFEFFFFULL;
    const long n = sysconf(_SC_NPROCESSORS_ONLN);
    p->dwNumberOfProcessors = n > 0 ? (DWORD)n : 1;
    p->dwActiveProcessorMask = p->dwNumberOfProcessors >= 64 ? ~0ULL : ((1ULL << p->dwNumberOfProcessors) - 1);
    p->dwProcessorType = 8664;
    p->dwAllocationGranularity = 65536;
    p->wProcessorLevel = 6;
}

// Windows 10 (10.0.19041), as the Windows build reports where it runs (the game asks for NT 5 or later).
DWORD GetVersion(void) { return (19041u << 16) | (0u << 8) | 10u; }

BOOL GetVersionExA(OSVERSIONINFOA* p)
{
    const DWORD nSize = p->dwOSVersionInfoSize;
    memset((char*)p + 4, 0, (nSize > 4 ? nSize : sizeof(*p)) - 4);
    p->dwMajorVersion = 10;
    p->dwMinorVersion = 0;
    p->dwBuildNumber = 19041;
    p->dwPlatformId = 2;   // VER_PLATFORM_WIN32_NT
    return TRUE;
}

BOOL GetComputerNameA(LPSTR szBuffer, LPDWORD pSize)
{
    char a[256] = {};
    gethostname(a, sizeof(a) - 1);
    const size_t n = strlen(a);
    if (n + 1 > *pSize)
    {
        *pSize = (DWORD)n + 1;
        SetError(ERROR_MORE_DATA);
        return FALSE;
    }
    memcpy(szBuffer, a, n + 1);
    *pSize = (DWORD)n;
    return TRUE;
}

DWORD GetEnvironmentVariableA(LPCSTR szName, LPSTR szBuffer, DWORD nSize)
{
    const char* p = getenv(szName);
    if (!p)
    {
        SetError(203);   // ERROR_ENVVAR_NOT_FOUND
        return 0;
    }
    const size_t n = strlen(p);
    if (n + 1 > nSize)
        return (DWORD)n + 1;
    memcpy(szBuffer, p, n + 1);
    return (DWORD)n;
}

UINT GetACP(void) { return 1252; }
DWORD GetSystemDefaultLCID(void) { return 0x409; }
DWORD GetUserDefaultLCID(void) { return 0x409; }
WORD GetSystemDefaultLangID(void) { return 0x409; }
WORD GetUserDefaultLangID(void) { return 0x409; }

int GetLocaleInfoA(DWORD, DWORD nType, LPSTR szData, int nSize)
{
    const char* s = "";
    switch (nType & 0xFFFF)
    {
    case 0x3: s = "ENU"; break;       // LOCALE_SABBREVLANGNAME
    case 0x7: s = "USA"; break;       // LOCALE_SABBREVCTRYNAME
    case 0x59: s = "en"; break;       // LOCALE_SISO639LANGNAME
    case 0x5A: s = "US"; break;       // LOCALE_SISO3166CTRYNAME
    case 0x1004: s = "1252"; break;   // LOCALE_IDEFAULTANSICODEPAGE
    default: s = ""; break;
    }
    const int n = (int)strlen(s) + 1;
    if (!nSize)
        return n;
    if (nSize < n)
        return 0;
    memcpy(szData, s, n);
    return n;
}

int GetDateFormatA(DWORD, DWORD, const SYSTEMTIME* p, LPCSTR, LPSTR szDate, int nSize)
{
    SYSTEMTIME t;
    if (!p)
    {
        GetLocalTime(&t);
        p = &t;
    }
    char a[32];
    const int n = snprintf(a, sizeof(a), "%u/%u/%04u", p->wMonth, p->wDay, p->wYear) + 1;
    if (!nSize)
        return n;
    if (nSize < n)
        return 0;
    memcpy(szDate, a, n);
    return n;
}

void OutputDebugStringA(LPCSTR sz)
{
    static const bool bShow = getenv("IBLIS_DEBUGSTRING") != nullptr;
    if (bShow && sz)
        fputs(sz, stderr);
}

BOOL IsDebuggerPresent(void) { return FALSE; }
void RaiseException(DWORD nCode, DWORD, DWORD, const ULONG_PTR*)
{
    fprintf(stderr, "Iblis: exception 0x%08X raised\n", nCode);
    abort();
}
void* SetUnhandledExceptionFilter(void* pFilter)
{
    static void* gpFilter = nullptr;
    void* pOld = gpFilter;
    gpFilter = pFilter;
    return pOld;
}
void RtlCaptureContext(void* pContext) { memset(pContext, 0, 1232); /* sizeof(CONTEXT) on x64 */ }
WORD RtlCaptureStackBackTrace(DWORD, DWORD, void**, DWORD* pHash) { if (pHash) *pHash = 0; return 0; }

DWORD FormatMessageA(DWORD, const void*, DWORD nMessage, DWORD, LPSTR szBuffer, DWORD nSize, void*)
{
    if (!szBuffer || !nSize)
        return 0;
    const int n = snprintf(szBuffer, nSize, "Error %u", nMessage);
    return n > 0 ? (DWORD)n : 0;
}

int MultiByteToWideChar(UINT nCodePage, DWORD, LPCSTR szIn, int nIn, LPWSTR wszOut, int nOut)
{
    if (!szIn)
        return 0;
    const size_t nLen = nIn < 0 ? strlen(szIn) + 1 : (size_t)nIn;
    std::u16string w;
    if (nCodePage == 65001)
    {
        std::string s(szIn, nLen);
        w = Widen(s.c_str());
        if (nIn < 0 || (nLen && szIn[nLen - 1] == 0))
            w += u'\0';
    }
    else
    {
        for (size_t i = 0; i < nLen; ++i)
        {
            const unsigned char c = (unsigned char)szIn[i];
            w += (c >= 0x80 && c < 0xA0) ? gaCp1252High[c - 0x80] : (char16_t)c;
        }
    }
    if (!nOut)
        return (int)w.size();
    if ((int)w.size() > nOut)
    {
        SetError(122);
        return 0;
    }
    memcpy(wszOut, w.data(), w.size() * 2);
    return (int)w.size();
}

int WideCharToMultiByte(UINT nCodePage, DWORD, LPCWSTR wszIn, int nIn, LPSTR szOut, int nOut, LPCSTR szDefault, BOOL* pUsedDefault)
{
    if (!wszIn)
        return 0;
    size_t nLen = 0;
    if (nIn < 0)
    {
        while (wszIn[nLen])
            ++nLen;
        ++nLen;
    }
    else
        nLen = (size_t)nIn;
    std::string s;
    bool bDefault = false;
    for (size_t i = 0; i < nLen; ++i)
    {
        const unsigned int c = wszIn[i];
        if (nCodePage == 65001)
        {
            if (c < 0x80) s += (char)c;
            else if (c < 0x800) { s += (char)(0xC0 | (c >> 6)); s += (char)(0x80 | (c & 0x3F)); }
            else { s += (char)(0xE0 | (c >> 12)); s += (char)(0x80 | ((c >> 6) & 0x3F)); s += (char)(0x80 | (c & 0x3F)); }
            continue;
        }
        if (c < 0x80 || (c >= 0xA0 && c < 0x100))
        {
            s += (char)c;
            continue;
        }
        int nFound = -1;
        for (int k = 0; k < 32; ++k)
            if (gaCp1252High[k] == c)
                nFound = k;
        if (nFound >= 0)
            s += (char)(0x80 + nFound);
        else
        {
            s += szDefault ? szDefault[0] : '?';
            bDefault = true;
        }
    }
    if (pUsedDefault)
        *pUsedDefault = bDefault;
    if (!nOut)
        return (int)s.size();
    if ((int)s.size() > nOut)
    {
        SetError(122);
        return 0;
    }
    memcpy(szOut, s.data(), s.size());
    return (int)s.size();
}

int lstrlenA(LPCSTR s) { return s ? (int)strlen(s) : 0; }

// INI files (GetPrivateProfile*): the file read each time, as Windows does.
static bool IniFind(LPCSTR szSection, LPCSTR szKey, LPCSTR szFile, std::string& sValue)
{
    FILE* p = fopen(ToUnix(szFile).c_str(), "rb");
    if (!p)
        return false;
    char a[1024];
    bool bInSection = false, bFound = false;
    while (fgets(a, sizeof(a), p))
    {
        std::string s(a);
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '\t'))
            s.pop_back();
        size_t i = s.find_first_not_of(" \t");
        if (i == std::string::npos)
            continue;
        s = s.substr(i);
        if (s[0] == '[')
        {
            const size_t e = s.find(']');
            bInSection = e != std::string::npos && strcasecmp(s.substr(1, e - 1).c_str(), szSection) == 0;
            continue;
        }
        if (!bInSection || s[0] == ';')
            continue;
        const size_t e = s.find('=');
        if (e == std::string::npos)
            continue;
        std::string sName = s.substr(0, e);
        while (!sName.empty() && (sName.back() == ' ' || sName.back() == '\t'))
            sName.pop_back();
        if (strcasecmp(sName.c_str(), szKey) == 0)
        {
            sValue = s.substr(e + 1);
            const size_t f = sValue.find_first_not_of(" \t");
            sValue = f == std::string::npos ? std::string() : sValue.substr(f);
            bFound = true;
            break;
        }
    }
    fclose(p);
    return bFound;
}

UINT GetPrivateProfileIntA(LPCSTR szSection, LPCSTR szKey, int nDefault, LPCSTR szFile)
{
    std::string s;
    if (!szSection || !szKey || !IniFind(szSection, szKey, szFile, s))
        return (UINT)nDefault;
    return (UINT)strtol(s.c_str(), nullptr, 10);
}

DWORD GetPrivateProfileStringA(LPCSTR szSection, LPCSTR szKey, LPCSTR szDefault, LPSTR szOut, DWORD nSize, LPCSTR szFile)
{
    std::string s;
    if (!szSection || !szKey || !IniFind(szSection, szKey, szFile, s))
        s = szDefault ? szDefault : "";
    if (!nSize)
        return 0;
    const size_t n = std::min<size_t>(s.size(), nSize - 1);
    memcpy(szOut, s.data(), n);
    szOut[n] = 0;
    return (DWORD)n;
}

// IO completion ports (Fog's NT server, not used: the engine starts it with bDisableNt) and the tool help snapshots
// (crash reports).
HANDLE CreateIoCompletionPort(HANDLE, HANDLE, ULONG_PTR, DWORD) { SetError(ERROR_NOT_SUPPORTED); return nullptr; }
BOOL GetQueuedCompletionStatus(HANDLE, LPDWORD, ULONG_PTR*, void**, DWORD) { SetError(ERROR_NOT_SUPPORTED); return FALSE; }
HANDLE CreateToolhelp32Snapshot(DWORD, DWORD) { return INVALID_HANDLE_VALUE; }
BOOL Process32First(HANDLE, void*) { return FALSE; }
BOOL Process32Next(HANDLE, void*) { return FALSE; }
BOOL Process32FirstW(HANDLE, void*) { return FALSE; }
BOOL Process32NextW(HANDLE, void*) { return FALSE; }
BOOL Module32FirstW(HANDLE, void*) { return FALSE; }
BOOL Module32NextW(HANDLE, void*) { return FALSE; }
BOOL Thread32First(HANDLE, void*) { return FALSE; }
BOOL Thread32Next(HANDLE, void*) { return FALSE; }

} // extern "C"
