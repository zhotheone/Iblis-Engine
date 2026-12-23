// Portable play (engine/platform/Portable.cpp): run once in a folder without a Save folder ("off") and once with one
// ("on"). Windows: cl /std:c++17 /EHsc tests\portable_test.cpp engine\platform\Portable.cpp advapi32.lib
// Linux: with Portable.cpp and engine/platform/linux/win32's kernel32.cpp and registry.cpp.
#include <windows.h>
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

extern "C" const char* IBLIS_PortableFolder();
extern "C" int IBLIS_PortableGet(const char*, const char*, DWORD*, BYTE*, DWORD*);
extern "C" int IBLIS_PortableSet(const char*, const char*, DWORD, const BYTE*, DWORD);

int main(int argc, char** argv)
{
    const bool bOn = argc > 1 && !strcmp(argv[1], "on");
    const char* const szKey = "Software\\Iblis Engine portable test";
    const char* szFolder = IBLIS_PortableFolder();
    assert((szFolder != nullptr) == bOn);
#if defined(__linux__)
    HKEY hKey;
    const DWORD nValue = 7;
    assert(!RegCreateKeyExA(HKEY_CURRENT_USER, szKey, 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr));
    assert(!RegSetValueExA(hKey, "Seven", 0, REG_DWORD, (const BYTE*)&nValue, 4));
    RegCloseKey(hKey);
    assert((GetFileAttributesA("Save\\registry.txt") != INVALID_FILE_ATTRIBUTES) == bOn);
#else
    BYTE aIn[4096], aOut[4096];
    for (int i = 0; i < 4096; ++i)
        aIn[i] = (BYTE)(i * 7);
    DWORD nType = 0, nSize = sizeof(aOut);
    assert(IBLIS_PortableSet(szKey, "A Value", REG_BINARY, aIn, sizeof(aIn)) == (bOn ? 1 : 0));
    assert((IBLIS_PortableGet(szKey, "a value", &nType, aOut, &nSize) == ERROR_SUCCESS) == bOn);
    if (bOn)
    {
        assert(nType == REG_BINARY && nSize == sizeof(aIn) && !memcmp(aIn, aOut, sizeof(aIn)));
        nSize = 10;
        assert(IBLIS_PortableGet(szKey, "A Value", &nType, aOut, &nSize) == ERROR_MORE_DATA && nSize == sizeof(aIn));
        assert(IBLIS_PortableSet(szKey, "Empty", REG_SZ, aIn, 0) == 1);
        nSize = sizeof(aOut);
        assert(IBLIS_PortableGet(szKey, "Empty", &nType, aOut, &nSize) == ERROR_SUCCESS && nSize == 0 && nType == REG_SZ);
        assert(!IBLIS_PortableSet(szKey, "Long", REG_BINARY, aIn, sizeof(aIn) + 1));   // the registry's then
        assert(!IBLIS_PortableSet(szKey, "a=b", REG_BINARY, aIn, 4));
        assert(IBLIS_PortableSet(szKey, "A Value", 0, nullptr, 0) == 1);
        assert(IBLIS_PortableGet(szKey, "A Value", &nType, aOut, &nSize) == ERROR_FILE_NOT_FOUND);
    }
#endif
    std::puts("ok");
}
