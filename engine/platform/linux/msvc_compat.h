// Forced into every game source file of the Linux build, after runtime2005.h (docs/LINUX.md): what MSVC gives the
// 2005 code without a header, and Clang for Linux doesn't.
#pragma once

// No C library headers here: like the Windows build, a game file sees only the declarations it makes itself
// (with its own FILE, va_list, SOCKET ...). The Linux build's Win32 library and the renames below meet them.
#ifdef __cplusplus
#ifdef __ANDROID__
// On Android (libc++), <typeinfo> pulls in <cstdint> and <type_traits> which fail under -fms-compatibility.
namespace std {
class type_info {
public:
    virtual ~type_info();
    const char* name() const noexcept { return __type_name; }
    bool operator==(const type_info& o) const noexcept { return __type_name == o.__type_name; }
    bool operator!=(const type_info& o) const noexcept { return __type_name != o.__type_name; }
protected:
    const char* __type_name;
};
}
#else
#include <typeinfo>     // typeid
#endif
#endif

// Structured exception handling: Linux has none. A __try block runs once (its __leave leaves it), an __except
// handler never runs, a __finally block always does. The game's __try blocks guard against faults in Windows
// calls (crash reports, DirectSound, certificate checks), none of which a Linux build makes the same way.
#define __try for (int iblis_seh_once = 1; iblis_seh_once; iblis_seh_once = 0)
#define __leave break
#define __except(filter) if (0)
#define __finally

// Winsock's functions, which the game declares itself with Winsock's types (its fd_set, SOCKET, sockaddr): the
// Linux build's Win32 library gives them under these names, on the C library's sockets.
#define accept IblisWin_accept
#define bind IblisWin_bind
#define connect IblisWin_connect
#define freeaddrinfo IblisWin_freeaddrinfo
#define getaddrinfo IblisWin_getaddrinfo
#define gethostbyname IblisWin_gethostbyname
#define gethostname IblisWin_gethostname
#define getpeername IblisWin_getpeername
#define getsockname IblisWin_getsockname
#define getsockopt IblisWin_getsockopt
#define htonl IblisWin_htonl
#define htons IblisWin_htons
#define inet_addr IblisWin_inet_addr
#define inet_ntoa IblisWin_inet_ntoa
#define listen IblisWin_listen
#define ntohl IblisWin_ntohl
#define ntohs IblisWin_ntohs
#define recv IblisWin_recv
#define recvfrom IblisWin_recvfrom
#define select IblisWin_select
#define send IblisWin_send
#define sendto IblisWin_sendto
#define setsockopt IblisWin_setsockopt
#define shutdown IblisWin_shutdown
#define socket IblisWin_socket

// An `inline` function defined in one file and called from others: MSVC still emits it where it is defined; Clang
// emits an inline function only where it is used. `used` makes Clang emit it (as a weak definition) wherever it is
// defined, as MSVC does.
#define inline __attribute__((used)) inline
#define __inline __attribute__((used)) inline
#define __forceinline __attribute__((used)) inline

// The C library functions whose Linux versions differ from Microsoft's where the game relies on them: printf and
// scanf formats (Microsoft's `l` is 32 bits, `I64`, 2-byte `%S`), Windows paths (fopen), Microsoft's rand, and the
// 32-bit long of fseek and ldiv. The Linux build's Win32 library gives them (engine/platform/linux/win32/crt.cpp).
#define fopen IblisCrt_fopen
#define fseek IblisCrt_fseek
#define fprintf IblisCrt_fprintf
#define ldiv IblisCrt_ldiv
#define rand IblisCrt_rand
#define sprintf IblisCrt_sprintf
#define srand IblisCrt_srand
#define sscanf IblisCrt_sscanf
#define vfprintf IblisCrt_vfprintf
#define vsprintf IblisCrt_vsprintf
#define wcsrchr IblisCrt_wcsrchr

// ARM64 (aarch64) equivalents for the x86 MSVC intrinsics the game sources call directly (Fog/ErrorManager.cpp,
// D2Client/UI/automap.cpp, D2CMP/SRC/CelCmp.cpp).
#ifdef __aarch64__
#ifdef __cplusplus
extern "C" {
#endif
static inline void __cpuid(int aRegs[4], int nLeaf)
{
    aRegs[0] = aRegs[1] = aRegs[2] = aRegs[3] = 0;
    if (nLeaf == 0)
    {
        // "GenuineIntel" (ebx, edx, ecx)
        aRegs[0] = 1;
        aRegs[1] = 0x756e6547;
        aRegs[3] = 0x49656e69;
        aRegs[2] = 0x6c65746e;
    }
    else if (nLeaf == 1)
    {
        aRegs[0] = 0x00000600;   // family 6
        aRegs[3] = (1 << 4) | (1 << 23) | (1 << 25) | (1 << 26);   // TSC, MMX, SSE, SSE2
    }
}
static inline unsigned long long __rdtsc(void)
{
    unsigned long long nVal;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(nVal));
    return nVal;
}
static inline void _mm_pause(void)
{
    __asm__ volatile("yield" ::: "memory");
}
int IblisCrt_vsprintf_ptr(char*, const char*, __builtin_va_list*);
int IblisCrt_vsnprintf_ptr(char*, unsigned long, const char*, __builtin_va_list*);
#ifdef __cplusplus
}
#endif
#endif
