// Portable play (docs/ENGINE_SETTINGS.md, "Portable play"; engine/patches/0453): with a folder named Save beside the
// program, everything the game keeps goes there: the characters and stashes (in place of Saved Games\Diablo II) and
// what 1.14d keeps in the registry (Settings.ini). Without the folder nothing here does anything.
// Storm reads the registry before the static constructors have run, so this file uses plain C only.
#include <windows.h>

#include <cstdio>
#include <cstring>

// The Save folder with its last backslash, or 0 when the game isn't portable
extern "C" const char* IBLIS_PortableFolder()
{
    static char szFolder[MAX_PATH];
    static int nState;   // 0 not looked yet, 1 portable, -1 not
    if (!nState)
    {
        char szPath[MAX_PATH] = {};
        const DWORD nLength = GetModuleFileNameA(nullptr, szPath, MAX_PATH);
        char* pSlash = nLength && nLength < MAX_PATH - 8 ? strrchr(szPath, '\\') : nullptr;
        nState = -1;
        if (pSlash)
        {
            strcpy(pSlash + 1, "Save");
            const DWORD nAttributes = GetFileAttributesA(szPath);
            if (nAttributes != INVALID_FILE_ATTRIBUTES && (nAttributes & FILE_ATTRIBUTE_DIRECTORY))
            {
                snprintf(szFolder, sizeof(szFolder), "%s\\", szPath);
                nState = 1;
            }
        }
    }
    return nState > 0 ? szFolder : nullptr;
}

// The registry's values in Save\Settings.ini: a section per key, "type:bytes in hex" per value. Get gives a Win32
// error code; Set gives 0 where the registry is to be used: not portable, or a value too long (or too odd) for the file.
#if defined(__linux__)
// The Linux build's registry is a file already, and it is in the Save folder (linux/win32/registry.cpp)
extern "C" int IBLIS_PortableGet(const char*, const char*, DWORD*, BYTE*, DWORD*) { return ERROR_FILE_NOT_FOUND; }
extern "C" int IBLIS_PortableSet(const char*, const char*, DWORD, const BYTE*, DWORD) { return 0; }
#else
static const int IBLIS_SETTING_BYTES = 4096;

static const char* SettingsFile(char (&szFile)[MAX_PATH + 16])
{
    const char* szFolder = IBLIS_PortableFolder();
    if (!szFolder)
        return nullptr;
    snprintf(szFile, sizeof(szFile), "%sSettings.ini", szFolder);
    return szFile;
}

extern "C" int IBLIS_PortableGet(const char* szKey, const char* szName, DWORD* pType, BYTE* pData, DWORD* pSize)
{
    char szFile[MAX_PATH + 16], szText[IBLIS_SETTING_BYTES * 2 + 32];
    if (!SettingsFile(szFile) || !GetPrivateProfileStringA(szKey, szName, "", szText, sizeof(szText), szFile))
        return ERROR_FILE_NOT_FOUND;
    unsigned int nType = 0;
    int nAt = 0;
    if (sscanf(szText, "%u:%n", &nType, &nAt) != 1 || !nAt)
        return ERROR_FILE_NOT_FOUND;
    const DWORD nSize = (DWORD)strlen(szText + nAt) / 2;
    const DWORD nRoom = pSize ? *pSize : 0;
    if (pType)
        *pType = nType;
    if (pSize)
        *pSize = nSize;
    if (!pData)
        return ERROR_SUCCESS;
    if (nRoom < nSize)
        return ERROR_MORE_DATA;
    for (DWORD i = 0; i < nSize; ++i)
    {
        unsigned int nByte = 0;
        if (sscanf(szText + nAt + 2 * i, "%2x", &nByte) != 1)
            return ERROR_FILE_NOT_FOUND;
        pData[i] = (BYTE)nByte;
    }
    return ERROR_SUCCESS;
}

// pData 0 takes the value out
extern "C" int IBLIS_PortableSet(const char* szKey, const char* szName, DWORD nType, const BYTE* pData, DWORD nSize)
{
    char szFile[MAX_PATH + 16], szText[IBLIS_SETTING_BYTES * 2 + 32];
    if (!SettingsFile(szFile) || nSize > IBLIS_SETTING_BYTES || !*szName || strpbrk(szName, "=;[]\r\n"))
        return 0;
    if (pData)
    {
        int nAt = snprintf(szText, sizeof(szText), "%u:", (unsigned int)nType);
        for (DWORD i = 0; i < nSize; ++i)
            nAt += snprintf(szText + nAt, sizeof(szText) - nAt, "%02x", pData[i]);
    }
    return WritePrivateProfileStringA(szKey, szName, pData ? szText : nullptr, szFile) != 0;
}
#endif
