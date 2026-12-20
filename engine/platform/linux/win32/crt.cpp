// The Linux build's Win32 library (docs/LINUX.md, L3): Microsoft's C runtime where the game relies on it, and the C
// library functions whose Linux versions take other types or other paths (renamed to IblisCrt_* for the game files
// by engine/platform/linux/msvc_compat.h).
//
// - printf and scanf formats are Microsoft's: `l` is 32 bits (the game's longs are ints on Linux), `I64` is 64,
//   `%S`/`%ls` take 2-byte strings, and exponents have three digits (2005's legacy formatting).
// - Paths are Windows paths (fopen, _wfopen, _fullpath).
// - rand is Microsoft's (seed * 214013 + 2531011, bits 16-30), one seed per thread as in libcmt.
// - fseek and ldiv take Microsoft's 32-bit long.
#include "win32_internal.h"

#include <cctype>
#include <cerrno>
#include <climits>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>
#include <unistd.h>

using namespace iblis_win32;

namespace
{
size_t WLen(const char16_t* p)
{
    size_t n = 0;
    while (p && p[n])
        ++n;
    return n;
}

// Formats FORMAT with ARGS as Microsoft's printf does, into a string.
std::string Format(const char* szFormat, va_list args)
{
    std::string sOut;
    const char* p = szFormat;
    while (*p)
    {
        if (*p != '%')
        {
            sOut += *p++;
            continue;
        }
        const char* pStart = p++;
        if (*p == '%')
        {
            sOut += '%';
            ++p;
            continue;
        }
        std::string sSpec = "%";
        while (*p && strchr("-+ #0", *p))
            sSpec += *p++;
        // width and precision, '*' taken from the arguments
        auto takeNumber = [&](void) {
            if (*p == '*')
            {
                sSpec += std::to_string(va_arg(args, int));
                ++p;
            }
            else
                while (isdigit((unsigned char)*p))
                    sSpec += *p++;
        };
        takeNumber();
        if (*p == '.')
        {
            sSpec += *p++;
            takeNumber();
        }
        // Microsoft's size prefixes
        int nSize = 0;   // 0 int, 1 short, 2 char, 8 64-bit, 9 pointer-sized, 'w' wide
        bool bWide = false;
        for (;;)
        {
            if (p[0] == 'I' && p[1] == '6' && p[2] == '4') { nSize = 8; p += 3; }
            else if (p[0] == 'I' && p[1] == '3' && p[2] == '2') { nSize = 0; p += 3; }
            else if (p[0] == 'I') { nSize = 9; ++p; }
            else if (p[0] == 'l' && p[1] == 'l') { nSize = 8; p += 2; }
            else if (p[0] == 'l') { bWide = true; ++p; }      // a 32-bit long, or a wide character / string
            else if (p[0] == 'w') { bWide = true; ++p; }
            else if (p[0] == 'h' && p[1] == 'h') { nSize = 2; p += 2; }
            else if (p[0] == 'h') { nSize = 1; bWide = false; ++p; }
            else if (p[0] == 'z' || p[0] == 't' || p[0] == 'j') { nSize = 9; ++p; }
            else if (p[0] == 'L') { ++p; }
            else break;
        }
        const char c = *p ? *p++ : 0;
        char aBuffer[512];
        switch (c)
        {
        case 'd': case 'i': case 'u': case 'x': case 'X': case 'o':
        {
            if (nSize == 8 || nSize == 9)
            {
                const long long v = va_arg(args, long long);
                snprintf(aBuffer, sizeof(aBuffer), (sSpec + "ll" + c).c_str(), v);
            }
            else
            {
                int v = va_arg(args, int);
                if (nSize == 1) v = (c == 'd' || c == 'i') ? (int)(short)v : (int)(unsigned short)v;
                if (nSize == 2) v = (c == 'd' || c == 'i') ? (int)(signed char)v : (int)(unsigned char)v;
                snprintf(aBuffer, sizeof(aBuffer), (sSpec + c).c_str(), v);
            }
            sOut += aBuffer;
            break;
        }
        case 'c': case 'C':
        {
            const int v = va_arg(args, int);
            if (bWide || c == 'C')
            {
                char16_t w[2] = {(char16_t)v, 0};
                sOut += Narrow((const WCHAR*)w);
            }
            else
            {
                snprintf(aBuffer, sizeof(aBuffer), (sSpec + 'c').c_str(), v);
                sOut += aBuffer;
            }
            break;
        }
        case 's': case 'S':
        {
            const void* v = va_arg(args, const void*);
            std::string s;
            if (bWide || c == 'S')
                s = v ? Narrow((const WCHAR*)v) : std::string("(null)");
            else
                s = v ? (const char*)v : "(null)";
            const std::string sFmt = sSpec + 's';
            const int n = snprintf(nullptr, 0, sFmt.c_str(), s.c_str());
            std::string t(n > 0 ? (size_t)n : 0, '\0');
            if (n > 0)
                snprintf(&t[0], (size_t)n + 1, sFmt.c_str(), s.c_str());
            sOut += t;
            break;
        }
        case 'p':
        {
            const void* v = va_arg(args, const void*);
            snprintf(aBuffer, sizeof(aBuffer), "%016llX", (unsigned long long)(uintptr_t)v);   // Microsoft's %p
            sOut += aBuffer;
            break;
        }
        case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A':
        {
            const double v = va_arg(args, double);
            snprintf(aBuffer, sizeof(aBuffer), (sSpec + c).c_str(), v);
            std::string s(aBuffer);
            // three-digit exponents, as 2005's printf writes them
            const size_t e = s.find_first_of("eE");
            if (e != std::string::npos && (c == 'e' || c == 'E' || c == 'g' || c == 'G') && e + 2 < s.size() &&
                (s[e + 1] == '+' || s[e + 1] == '-') && s.size() - (e + 2) == 2)
                s.insert(e + 2, "0");
            sOut += s;
            break;
        }
        case 'n':
        {
            int* v = va_arg(args, int*);
            if (v)
                *v = (int)sOut.size();
            break;
        }
        default:
            sOut.append(pStart, p);   // an unknown conversion is written as it is
            break;
        }
    }
    return sOut;
}

// Microsoft's scanf format to glibc's: `l` on an integer conversion is 32 bits there, `I64` is `ll`.
std::string ScanFormat(const char* szFormat)
{
    std::string s;
    for (const char* p = szFormat; *p; ++p)
    {
        s += *p;
        if (*p != '%')
            continue;
        ++p;
        while (*p == '*' || isdigit((unsigned char)*p))
            s += *p++;
        if (p[0] == 'I' && p[1] == '6' && p[2] == '4') { s += "ll"; p += 3; }
        else if (p[0] == 'l' && strchr("diuxXo", p[1])) { ++p; }
        --p;
    }
    return s;
}

int CopyOut(const std::string& s, char* pDest, size_t nCount, bool bMicrosoft)
{
    // _snprintf: no terminator when the text fills the buffer, -1 when it doesn't fit
    if (bMicrosoft)
    {
        if (s.size() > nCount)
        {
            if (nCount)
                memcpy(pDest, s.data(), nCount);
            return -1;
        }
        memcpy(pDest, s.data(), s.size());
        if (s.size() < nCount)
            pDest[s.size()] = 0;
        return (int)s.size();
    }
    memcpy(pDest, s.c_str(), s.size() + 1);
    return (int)s.size();
}

thread_local unsigned int tnRandSeed = 1;
}

extern "C" {

// ---- printf -----------------------------------------------------------------------------------------------------------

int IblisCrt_vsprintf(char* szDest, const char* szFormat, va_list args) { return CopyOut(Format(szFormat, args), szDest, 0, false); }
int IblisCrt_vsprintf_ptr(char* szDest, const char* szFormat, va_list* pArgs) { return CopyOut(Format(szFormat, *pArgs), szDest, 0, false); }
int IblisCrt_vsnprintf_ptr(char* szDest, size_t nCount, const char* szFormat, va_list* pArgs) { return CopyOut(Format(szFormat, *pArgs), szDest, nCount, true); }

int IblisCrt_sprintf(char* szDest, const char* szFormat, ...)
{
    va_list a;
    va_start(a, szFormat);
    const int n = IblisCrt_vsprintf(szDest, szFormat, a);
    va_end(a);
    return n;
}

int _vsnprintf(char* szDest, size_t nCount, const char* szFormat, va_list args) { return CopyOut(Format(szFormat, args), szDest, nCount, true); }

int _snprintf(char* szDest, size_t nCount, const char* szFormat, ...)
{
    va_list a;
    va_start(a, szFormat);
    const int n = _vsnprintf(szDest, nCount, szFormat, a);
    va_end(a);
    return n;
}

int _snprintf_s(char* szDest, size_t nSize, size_t nCount, const char* szFormat, ...)
{
    va_list a;
    va_start(a, szFormat);
    const std::string s = Format(szFormat, a);
    va_end(a);
    if (!szDest || !nSize)
        return -1;
    const size_t nMax = (nCount == (size_t)-1 || nCount >= nSize) ? nSize - 1 : nCount;
    if (s.size() > nMax)
    {
        memcpy(szDest, s.data(), nMax);
        szDest[nMax] = 0;
        return (nCount == (size_t)-1) ? -1 : (szDest[0] = 0, -1);
    }
    memcpy(szDest, s.c_str(), s.size() + 1);
    return (int)s.size();
}

int wvsprintfA(char* szDest, const char* szFormat, va_list args)
{
    const std::string s = Format(szFormat, args);
    const size_t n = s.size() < 1023 ? s.size() : 1023;   // wsprintf writes at most 1024 bytes
    memcpy(szDest, s.data(), n);
    szDest[n] = 0;
    return (int)n;
}

int wsprintfA(char* szDest, const char* szFormat, ...)
{
    va_list a;
    va_start(a, szFormat);
    const int n = wvsprintfA(szDest, szFormat, a);
    va_end(a);
    return n;
}

int IblisCrt_vfprintf(FILE* pFile, const char* szFormat, va_list args)
{
    const std::string s = Format(szFormat, args);
    return fwrite(s.data(), 1, s.size(), pFile) == s.size() ? (int)s.size() : -1;
}

int IblisCrt_fprintf(FILE* pFile, const char* szFormat, ...)
{
    va_list a;
    va_start(a, szFormat);
    const int n = IblisCrt_vfprintf(pFile, szFormat, a);
    va_end(a);
    return n;
}

int IblisCrt_sscanf(const char* szIn, const char* szFormat, ...)
{
    va_list a;
    va_start(a, szFormat);
    const int n = vsscanf(szIn, ScanFormat(szFormat).c_str(), a);
    va_end(a);
    return n;
}

// ---- Strings --------------------------------------------------------------------------------------------------------

int _stricmp(const char* a, const char* b) { return strcasecmp(a, b); }
char* _strdup(const char* s) { return strdup(s); }
char* _strlwr(char* s) { for (char* p = s; *p; ++p) *p = (char)tolower((unsigned char)*p); return s; }
char* _strupr(char* s) { for (char* p = s; *p; ++p) *p = (char)toupper((unsigned char)*p); return s; }

char* _strrev(char* s)
{
    size_t n = strlen(s);
    for (size_t i = 0; i < n / 2; ++i)
    {
        const char c = s[i];
        s[i] = s[n - 1 - i];
        s[n - 1 - i] = c;
    }
    return s;
}

int strncpy_s(char* szDest, size_t nSize, const char* szSource, size_t nCount)
{
    if (!szDest || !nSize)
        return EINVAL;
    if (!szSource)
    {
        szDest[0] = 0;
        return EINVAL;
    }
    size_t n = 0;
    while (n < nCount && szSource[n])
        ++n;
    if (n >= nSize)
    {
        if (nCount == (size_t)-1)   // _TRUNCATE
        {
            memcpy(szDest, szSource, nSize - 1);
            szDest[nSize - 1] = 0;
            return 80;   // STRUNCATE
        }
        szDest[0] = 0;
        return ERANGE;
    }
    memcpy(szDest, szSource, n);
    szDest[n] = 0;
    return 0;
}

static char* ToRadix(unsigned long long v, bool bNegative, char* szOut, int nRadix)
{
    char a[72];
    int n = 0;
    do
    {
        const int d = (int)(v % (unsigned)nRadix);
        a[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        v /= (unsigned)nRadix;
    } while (v);
    char* p = szOut;
    if (bNegative)
        *p++ = '-';
    while (n)
        *p++ = a[--n];
    *p = 0;
    return szOut;
}

char* _itoa(int v, char* s, int r) { return ToRadix(r == 10 && v < 0 ? (unsigned long long)(-(long long)v) : (unsigned)v, r == 10 && v < 0, s, r); }
char* _ultoa(unsigned int v, char* s, int r) { return ToRadix(v, false, s, r); }
char* _i64toa(long long v, char* s, int r) { return ToRadix(r == 10 && v < 0 ? (unsigned long long)(-(v + 1)) + 1 : (unsigned long long)v, r == 10 && v < 0, s, r); }
char* _ui64toa(unsigned long long v, char* s, int r) { return ToRadix(v, false, s, r); }

char16_t* IblisCrt_wcsrchr(const char16_t* s, char16_t c)
{
    const char16_t* pFound = nullptr;
    for (;; ++s)
    {
        if (*s == c)
            pFound = s;
        if (!*s)
            break;
    }
    return (char16_t*)pFound;
}

// ---- Numbers --------------------------------------------------------------------------------------------------------

int IblisCrt_rand(void)
{
    tnRandSeed = tnRandSeed * 214013u + 2531011u;
    return (int)((tnRandSeed >> 16) & 0x7FFF);
}

void IblisCrt_srand(unsigned int nSeed) { tnRandSeed = nSeed; }

struct IblisLdiv { int quot, rem; };
IblisLdiv IblisCrt_ldiv(int a, int b) { IblisLdiv t = {a / b, a % b}; return t; }

// ---- Files and time --------------------------------------------------------------------------------------------------

FILE* IblisCrt_fopen(const char* szName, const char* szMode) { return fopen(ToUnix(szName).c_str(), szMode); }
int IblisCrt_fseek(FILE* p, int nOffset, int nOrigin) { return fseek(p, (long)nOffset, nOrigin); }

FILE* _wfopen(const char16_t* wszName, const char16_t* wszMode)
{
    return fopen(ToUnix(Narrow((const WCHAR*)wszName).c_str()).c_str(), Narrow((const WCHAR*)wszMode).c_str());
}

char* _fullpath(char* szAbsolute, const char* szRelative, size_t nMax)
{
    std::string s = szRelative ? szRelative : "";
    for (char& c : s)
        if (c == '/')
            c = '\\';
    if (!(s.size() >= 2 && s[1] == ':') && !(s.size() >= 1 && s[0] == '\\'))
    {
        char a[MAX_PATH];
        GetCurrentDirectoryA(sizeof(a), a);
        std::string sCwd(a);
        if (!sCwd.empty() && sCwd.back() != '\\')
            sCwd += '\\';
        s = sCwd + s;
    }
    else if (s[0] == '\\')
        s = "Z:" + s;
    // fold "." and ".."
    std::string sOut = s.substr(0, 2);
    size_t i = 3;
    std::string sRest;
    std::vector<std::string> aParts;
    while (i <= s.size())
    {
        size_t j = s.find('\\', i);
        if (j == std::string::npos)
            j = s.size();
        const std::string sPart = s.substr(i, j - i);
        i = j + 1;
        if (sPart.empty() || sPart == ".")
            continue;
        if (sPart == "..")
        {
            if (!aParts.empty())
                aParts.pop_back();
            continue;
        }
        aParts.push_back(sPart);
    }
    sOut += '\\';
    for (size_t k = 0; k < aParts.size(); ++k)
        sOut += (k ? "\\" : "") + aParts[k];
    if (!szAbsolute)
        return strdup(sOut.c_str());
    if (sOut.size() + 1 > nMax)
        return nullptr;
    memcpy(szAbsolute, sOut.c_str(), sOut.size() + 1);
    return szAbsolute;
}

int _time32(int* p) { const int n = (int)time(nullptr); if (p) *p = n; return n; }
long long _time64(long long* p) { const long long n = (long long)time(nullptr); if (p) *p = n; return n; }

int _localtime64_s(int* pTm, const long long* pTime)
{
    // Microsoft's struct tm is nine ints (glibc's is longer)
    if (!pTm || !pTime)
        return EINVAL;
    const time_t n = (time_t)*pTime;
    struct tm t;
    if (!localtime_r(&n, &t))
        return EINVAL;
    const int a[9] = {t.tm_sec, t.tm_min, t.tm_hour, t.tm_mday, t.tm_mon, t.tm_year, t.tm_wday, t.tm_yday, t.tm_isdst};
    memcpy(pTm, a, sizeof(a));
    return 0;
}

// ---- Threads ----------------------------------------------------------------------------------------------------------

HANDLE CreateThread(SECURITY_ATTRIBUTES*, SIZE_T, LPTHREAD_START_ROUTINE, void*, DWORD, LPDWORD);

uintptr_t _beginthreadex(void* pSecurity, unsigned nStack, unsigned (*pfStart)(void*), void* pArg, unsigned nFlags, unsigned* pId)
{
    DWORD nId = 0;
    HANDLE h = CreateThread((SECURITY_ATTRIBUTES*)pSecurity, nStack, (LPTHREAD_START_ROUTINE)pfStart, pArg, nFlags, &nId);
    if (pId)
        *pId = nId;
    return (uintptr_t)h;
}

void* _set_se_translator(void*) { return nullptr; }

} // extern "C"
