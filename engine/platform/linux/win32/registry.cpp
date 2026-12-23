// The Linux build's registry (docs/LINUX.md, L6): Win32's registry calls over a file, so what the game writes it
// reads back, in this run and the next, as on Windows (the gateway list, the last character, the options the game
// keeps there). The file is $IBLIS_REGISTRY, or registry.txt in the engine's folder under $XDG_CONFIG_HOME
// (~/.config/IblisEngine/); in portable play it is in the Save folder beside the program (engine/platform/Portable.cpp).
// Names are compared without case, as Windows does. Each line of the file is a key in
// brackets, or a value under the last key: its name, its type and its bytes in hex, split by tabs.
#include "win32_internal.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <strings.h>
#include <sys/stat.h>
#include <vector>

extern "C" const char* IBLIS_PortableFolder();

namespace
{
struct NoCase
{
    bool operator()(const std::string& a, const std::string& b) const { return strcasecmp(a.c_str(), b.c_str()) < 0; }
};
struct Value
{
    DWORD nType;
    std::vector<unsigned char> aData;
};
typedef std::map<std::string, Value, NoCase> Values;

// The game reads the registry from its static constructors (Storm's allocator, SMemInitialize), which may run before
// this file's: the keys are made on first use, and the lock and flag need no constructor
std::mutex gLock;
bool gbLoaded = false;
std::map<std::string, Values, NoCase>& Keys()   // by full path: "HKEY_CURRENT_USER\Software\..."
{
    static std::map<std::string, Values, NoCase>* p = new std::map<std::string, Values, NoCase>;
    return *p;
}

struct OpenKey
{
    unsigned int nMagic = 0x4B474552;   // 'REGK'
    std::string sPath;
};

std::string FilePath()
{
    if (const char* sz = getenv("IBLIS_REGISTRY"))
        return sz;
    if (const char* szSave = IBLIS_PortableFolder())
        return iblis_win32::ToUnix((std::string(szSave) + "registry.txt").c_str());
    const char* szConfig = getenv("XDG_CONFIG_HOME");
    std::string s = szConfig && *szConfig ? szConfig : std::string(getenv("HOME") ? getenv("HOME") : ".") + "/.config";
    mkdir(s.c_str(), 0755);
    s += "/IblisEngine";
    mkdir(s.c_str(), 0755);
    return s + "/registry.txt";
}

void Load()
{
    if (gbLoaded)
        return;
    gbLoaded = true;
    FILE* f = fopen(FilePath().c_str(), "r");
    if (!f)
        return;
    char aLine[65536];
    Values* pKey = nullptr;
    while (fgets(aLine, sizeof(aLine), f))
    {
        std::string s = aLine;
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
            s.pop_back();
        if (s.size() > 2 && s[0] == '[' && s.back() == ']')
            pKey = &Keys()[s.substr(1, s.size() - 2)];
        else if (pKey)
        {
            const size_t a = s.find('\t'), b = a == std::string::npos ? a : s.find('\t', a + 1);
            if (b == std::string::npos)
                continue;
            Value& t = (*pKey)[s.substr(0, a)];
            t.nType = (DWORD)strtoul(s.substr(a + 1, b - a - 1).c_str(), nullptr, 10);
            t.aData.clear();
            for (size_t i = b + 1; i + 1 < s.size(); i += 2)
                t.aData.push_back((unsigned char)strtoul(s.substr(i, 2).c_str(), nullptr, 16));
        }
    }
    fclose(f);
}

void Save()
{
    const std::string sPath = FilePath(), sTemp = sPath + ".new";
    FILE* f = fopen(sTemp.c_str(), "w");
    if (!f)
        return;
    for (const auto& k : Keys())
    {
        fprintf(f, "[%s]\n", k.first.c_str());
        for (const auto& v : k.second)
        {
            fprintf(f, "%s\t%u\t", v.first.c_str(), v.second.nType);
            for (unsigned char c : v.second.aData)
                fprintf(f, "%02x", c);
            fprintf(f, "\n");
        }
    }
    fclose(f);
    rename(sTemp.c_str(), sPath.c_str());
}

// A key's full path: a predefined key's name, or an open key's path, then the subkey
bool Path(HKEY h, LPCSTR szSub, std::string& s)
{
    switch ((unsigned int)(ULONG_PTR)h)
    {
    case 0x80000000u: s = "HKEY_CLASSES_ROOT"; break;
    case 0x80000001u: s = "HKEY_CURRENT_USER"; break;
    case 0x80000002u: s = "HKEY_LOCAL_MACHINE"; break;
    case 0x80000003u: s = "HKEY_USERS"; break;
    default:
        if (!h || ((OpenKey*)h)->nMagic != 0x4B474552)
            return false;
        s = ((OpenKey*)h)->sPath;
        break;
    }
    if (szSub && *szSub)
    {
        std::string sSub = szSub;
        while (!sSub.empty() && sSub.back() == '\\')
            sSub.pop_back();
        if (!sSub.empty())
            s += "\\" + sSub;
    }
    return true;
}

LONG Open(HKEY h, LPCSTR szSub, HKEY* ph, bool bCreate)
{
    if (ph)
        *ph = nullptr;
    std::string s;
    std::lock_guard<std::mutex> tGuard(gLock);
    Load();
    if (!Path(h, szSub, s))
        return ERROR_INVALID_HANDLE;
    if (!Keys().count(s))
    {
        if (!bCreate)
            return ERROR_FILE_NOT_FOUND;
        Keys()[s];
        Save();
    }
    OpenKey* p = new OpenKey;
    p->sPath = s;
    if (ph)
        *ph = (HKEY)p;
    return ERROR_SUCCESS;
}

Values* Key(HKEY h)
{
    std::string s;
    if (!Path(h, nullptr, s))
        return nullptr;
    Load();
    auto it = Keys().find(s);
    return it == Keys().end() ? nullptr : &it->second;
}
}

extern "C" {

LONG RegOpenKeyA(HKEY h, LPCSTR szSub, HKEY* ph) { return Open(h, szSub, ph, false); }
LONG RegOpenKeyExA(HKEY h, LPCSTR szSub, DWORD, DWORD, HKEY* ph) { return Open(h, szSub, ph, false); }
LONG RegCreateKeyA(HKEY h, LPCSTR szSub, HKEY* ph) { return Open(h, szSub, ph, true); }

LONG RegCreateKeyExA(HKEY h, LPCSTR szSub, DWORD, LPSTR, DWORD, DWORD, void*, HKEY* ph, LPDWORD pDisposition)
{
    std::string s;
    bool bExisted;
    {
        std::lock_guard<std::mutex> tGuard(gLock);
        Load();
        bExisted = Path(h, szSub, s) && Keys().count(s);
    }
    if (pDisposition)
        *pDisposition = bExisted ? 2 : 1;   // REG_OPENED_EXISTING_KEY, REG_CREATED_NEW_KEY
    return Open(h, szSub, ph, true);
}

LONG RegCloseKey(HKEY h)
{
    if (h && (unsigned int)(ULONG_PTR)h < 0x80000000u && ((OpenKey*)h)->nMagic == 0x4B474552)
    {
        ((OpenKey*)h)->nMagic = 0;
        delete (OpenKey*)h;
    }
    return ERROR_SUCCESS;
}

LONG RegQueryValueExA(HKEY h, LPCSTR szName, LPDWORD, LPDWORD pType, BYTE* pData, LPDWORD pSize)
{
    std::lock_guard<std::mutex> tGuard(gLock);
    Values* p = Key(h);
    if (!p)
        return ERROR_INVALID_HANDLE;
    auto it = p->find(szName ? szName : "");
    if (it == p->end())
        return ERROR_FILE_NOT_FOUND;
    if (pType)
        *pType = it->second.nType;
    const DWORD nSize = (DWORD)it->second.aData.size();
    if (!pData)
    {
        if (pSize)
            *pSize = nSize;
        return ERROR_SUCCESS;
    }
    if (!pSize || *pSize < nSize)
    {
        if (pSize)
            *pSize = nSize;
        return ERROR_MORE_DATA;
    }
    memcpy(pData, it->second.aData.data(), nSize);
    *pSize = nSize;
    return ERROR_SUCCESS;
}

LONG RegSetValueExA(HKEY h, LPCSTR szName, DWORD, DWORD nType, const BYTE* pData, DWORD nSize)
{
    std::lock_guard<std::mutex> tGuard(gLock);
    Values* p = Key(h);
    if (!p)
        return ERROR_INVALID_HANDLE;
    Value& t = (*p)[szName ? szName : ""];
    t.nType = nType;
    t.aData.assign(pData, pData + (pData ? nSize : 0));
    Save();
    return ERROR_SUCCESS;
}

LONG RegDeleteKeyA(HKEY h, LPCSTR szSub)
{
    std::string s;
    std::lock_guard<std::mutex> tGuard(gLock);
    Load();
    if (!Path(h, szSub, s))
        return ERROR_INVALID_HANDLE;
    if (!Keys().erase(s))
        return ERROR_FILE_NOT_FOUND;
    Save();
    return ERROR_SUCCESS;
}

LONG RegDeleteValueA(HKEY h, LPCSTR szName)
{
    std::lock_guard<std::mutex> tGuard(gLock);
    Values* p = Key(h);
    if (!p)
        return ERROR_INVALID_HANDLE;
    if (!p->erase(szName ? szName : ""))
        return ERROR_FILE_NOT_FOUND;
    Save();
    return ERROR_SUCCESS;
}

LONG RegEnumValueA(HKEY h, DWORD nIndex, LPSTR szName, LPDWORD pNameSize, LPDWORD, LPDWORD pType, BYTE* pData, LPDWORD pSize)
{
    std::lock_guard<std::mutex> tGuard(gLock);
    Values* p = Key(h);
    if (!p)
        return ERROR_INVALID_HANDLE;
    if (nIndex >= p->size())
        return ERROR_NO_MORE_ITEMS;
    auto it = p->begin();
    std::advance(it, nIndex);
    if (szName && pNameSize)
    {
        if (*pNameSize <= it->first.size())
            return ERROR_MORE_DATA;
        strcpy(szName, it->first.c_str());
        *pNameSize = (DWORD)it->first.size();
    }
    if (pType)
        *pType = it->second.nType;
    const DWORD nSize = (DWORD)it->second.aData.size();
    if (pData && pSize)
    {
        if (*pSize < nSize)
            return ERROR_MORE_DATA;
        memcpy(pData, it->second.aData.data(), nSize);
    }
    if (pSize)
        *pSize = nSize;
    return ERROR_SUCCESS;
}

LONG RegFlushKey(HKEY) { return ERROR_SUCCESS; }

} // extern "C"
