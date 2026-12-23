// The picture's effects, chosen on the Ctrl+O screen (docs/ENGINE_EFFECTS.md; engine/patches/0446): an upscaler made of
// RetroArch's slang shader presets (.slangp, in the Shaders folder beside the game), FXAA and a sharpening pass. They
// are OpenGL passes run between SDL's own drawing, on SDL's context, so they need its opengl or opengles2 renderer.
//
// The idea, FXAA and the sharpening are D2GL's (https://github.com/bayaraa/d2gl, Copyright (C) 2023 Bayaraa, GPL 3 or
// later; its graphic/upscaler.cpp and graphic/shaders/postfx.glsl). D2GL compiles slang with glslang; here it is
// rewritten as the plain GLSL it nearly is (Translate).
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

extern "C" int IBLIS_TouchEnabled();
extern "C" int IBLIS_PortableGet(const char*, const char*, DWORD*, BYTE*, DWORD*);   // Portable.cpp
extern "C" int IBLIS_PortableSet(const char*, const char*, DWORD, const BYTE*, DWORD);

namespace
{
// ---- the options ----

enum { FX_BLOOM, FX_VIGNETTE, FX_FXAA, FX_SHARPEN, FX_SHARPEN_LIMIT, FX_SHARPEN_RADIUS, FX_HD_TEXT, FX_HD_CURSOR, FX_COUNT };
struct Option
{
    const char* szName;
    const char* szKey;   // in the registry, beside the game's own video options
    int nMax, nDefault;
};
const Option gaOptions[FX_COUNT] = {
    { "Bloom", "Iblis Bloom", 100, 0 },
    { "Vignette", "Iblis Vignette", 100, 0 },
    { "FXAA", "Iblis FXAA", 3, 0 },
    { "Sharpen", "Iblis Sharpen", 100, 0 },
    { "Sharpen limit", "Iblis Sharpen Limit", 100, 35 },      // thousandths of full brightness, D2GL's 0.035
    { "Sharpen radius", "Iblis Sharpen Radius", 30, 10 },     // tenths of a pixel
    { "HD text", "Iblis HD Text", 1, 0 },
    { "HD cursor", "Iblis HD Cursor", 1, 0 },
};
int gaValues[FX_COUNT];
bool gbLoaded;
std::string gsPreset;        // the upscaler in use, as in gaPresets; "" for none
std::string gsStatus;        // why the upscaler isn't working, for the Ctrl+O screen
std::vector<std::string> gaPresets;
bool gbPresetsRead;

const char kRegistry[] = "Software\\Blizzard Entertainment\\Diablo II";
const char kPresetKey[] = "Iblis Upscaler";

void Save(const char* szKey, DWORD nType, const void* pData, DWORD nSize)
{
    if (IBLIS_PortableSet(kRegistry, szKey, nType, static_cast<const BYTE*>(pData), nSize))
        return;
    HKEY hKey;
    if (RegCreateKeyExA(HKEY_CURRENT_USER, kRegistry, 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) != ERROR_SUCCESS)
        return;
    RegSetValueExA(hKey, szKey, 0, nType, static_cast<const BYTE*>(pData), nSize);
    RegCloseKey(hKey);
}

// A value as Storm reads one (0453): portable play's file, else the registry, which the file then takes it over from
bool Fetch(const char* szKey, DWORD nType, void* pData, DWORD nSize)
{
    DWORD nFound = 0, nLength = nSize;
    if (IBLIS_PortableGet(kRegistry, szKey, &nFound, static_cast<BYTE*>(pData), &nLength) == ERROR_SUCCESS)
        return nFound == nType;
    HKEY hKey;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, kRegistry, 0, KEY_READ, &hKey) != ERROR_SUCCESS)
        return false;
    nLength = nSize;
    const LONG nResult = RegQueryValueExA(hKey, szKey, nullptr, &nFound, static_cast<BYTE*>(pData), &nLength);
    RegCloseKey(hKey);
    if (nResult != ERROR_SUCCESS || nFound != nType)
        return false;
    IBLIS_PortableSet(kRegistry, szKey, nType, static_cast<const BYTE*>(pData), nLength);
    return true;
}

void Load()
{
    if (gbLoaded)
        return;
    gbLoaded = true;
    for (int i = 0; i < FX_COUNT; ++i)
        gaValues[i] = gaOptions[i].nDefault;
    for (int i = 0; i < FX_COUNT; ++i)
    {
        DWORD nValue = 0;
        if (Fetch(gaOptions[i].szKey, REG_DWORD, &nValue, sizeof(nValue)) && nValue <= static_cast<DWORD>(gaOptions[i].nMax))
            gaValues[i] = static_cast<int>(nValue);
    }
    char szPreset[260] = {};
    if (Fetch(kPresetKey, REG_SZ, szPreset, sizeof(szPreset) - 1))
        gsPreset = szPreset;
}

// ---- files ----

std::string ShaderFolder()
{
    char szPath[MAX_PATH];
    const DWORD nLength = GetModuleFileNameA(nullptr, szPath, MAX_PATH);
    std::string sPath(szPath, nLength < MAX_PATH ? nLength : 0);
    sPath.resize(sPath.find_last_of("\\/") + 1);   // npos + 1 is 0
    return sPath + "Shaders\\";
}

bool ReadAll(const std::string& sPath, std::string* psOut)
{
    const HANDLE hFile = CreateFileA(sPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hFile == INVALID_HANDLE_VALUE)
        return false;
    const DWORD nSize = GetFileSize(hFile, nullptr);
    DWORD nRead = 0;
    psOut->assign(nSize < (32u << 20) ? nSize : 0, '\0');
    const bool bRead = psOut->empty() || (ReadFile(hFile, &(*psOut)[0], nSize, &nRead, nullptr) && nRead == nSize);
    CloseHandle(hFile);
    return bRead && !psOut->empty();
}

// A path named in a file, from that file's folder: "..\\x" steps up, "/" is "\\".
std::string Beside(const std::string& sFile, std::string sName)
{
    std::replace(sName.begin(), sName.end(), '/', '\\');
    std::string sFolder = sFile.substr(0, sFile.find_last_of("\\/") + 1);
    for (;;)
    {
        if (!sName.compare(0, 2, ".\\"))
            sName.erase(0, 2);
        else if (!sName.compare(0, 3, "..\\") && sFolder.size() > 1)
        {
            sName.erase(0, 3);
            sFolder.resize(sFolder.find_last_of("\\/", sFolder.size() - 2) + 1);
        }
        else
            return sFolder + sName;
    }
}

void FindPresets(const std::string& sRoot, const std::string& sFolder, int nDepth)
{
    WIN32_FIND_DATAA tFind;
    const HANDLE hFind = FindFirstFileA((sRoot + sFolder + "*").c_str(), &tFind);
    if (hFind == INVALID_HANDLE_VALUE)
        return;
    do
    {
        const std::string sName = tFind.cFileName;
        if (tFind.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            if (sName[0] != '.' && nDepth < 6)
                FindPresets(sRoot, sFolder + sName + "\\", nDepth + 1);
        }
        else if (sName.size() > 7 && !_stricmp(sName.c_str() + sName.size() - 7, ".slangp") && gaPresets.size() < 5000)
            gaPresets.push_back(sFolder + sName.substr(0, sName.size() - 7));
    } while (FindNextFileA(hFind, &tFind));
    FindClose(hFind);
}

const std::vector<std::string>& Presets()
{
    if (!gbPresetsRead)
    {
        gbPresetsRead = true;
        FindPresets(ShaderFolder(), "", 0);
        std::sort(gaPresets.begin(), gaPresets.end());
    }
    return gaPresets;
}

// ---- OpenGL ----

#define IBLIS_GL_FUNCTIONS(X) \
    X(const GLubyte*, GetString, (GLenum)) X(void, GetIntegerv, (GLenum, GLint*)) X(GLboolean, IsEnabled, (GLenum)) \
    X(void, Enable, (GLenum)) X(void, Disable, (GLenum)) X(void, Viewport, (GLint, GLint, GLsizei, GLsizei)) \
    X(void, ClearColor, (GLfloat, GLfloat, GLfloat, GLfloat)) X(void, Clear, (GLbitfield)) X(GLenum, GetError, ()) \
    X(void, ColorMask, (GLboolean, GLboolean, GLboolean, GLboolean)) \
    X(void, GenTextures, (GLsizei, GLuint*)) X(void, DeleteTextures, (GLsizei, const GLuint*)) X(void, BindTexture, (GLenum, GLuint)) \
    X(void, TexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*)) \
    X(void, PixelStorei, (GLenum, GLint)) X(void, TexParameteri, (GLenum, GLenum, GLint)) \
    X(void, DrawArrays, (GLenum, GLint, GLsizei)) X(void, ActiveTexture, (GLenum)) X(void, GenerateMipmap, (GLenum)) \
    X(void, GenSamplers, (GLsizei, GLuint*)) X(void, SamplerParameteri, (GLuint, GLenum, GLint)) X(void, BindSampler, (GLuint, GLuint)) \
    X(void, DeleteSamplers, (GLsizei, const GLuint*)) \
    X(void, GenFramebuffers, (GLsizei, GLuint*)) X(void, DeleteFramebuffers, (GLsizei, const GLuint*)) X(void, BindFramebuffer, (GLenum, GLuint)) \
    X(void, FramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint)) X(GLenum, CheckFramebufferStatus, (GLenum)) \
    X(void, GenVertexArrays, (GLsizei, GLuint*)) X(void, BindVertexArray, (GLuint)) \
    X(void, GenBuffers, (GLsizei, GLuint*)) X(void, BindBuffer, (GLenum, GLuint)) X(void, BufferData, (GLenum, GLsizeiptr, const void*, GLenum)) \
    X(void, EnableVertexAttribArray, (GLuint)) X(void, VertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void*)) \
    X(GLuint, CreateShader, (GLenum)) X(void, ShaderSource, (GLuint, GLsizei, const char* const*, const GLint*)) X(void, CompileShader, (GLuint)) \
    X(void, GetShaderiv, (GLuint, GLenum, GLint*)) X(void, GetShaderInfoLog, (GLuint, GLsizei, GLsizei*, char*)) X(void, DeleteShader, (GLuint)) \
    X(GLuint, CreateProgram, ()) X(void, AttachShader, (GLuint, GLuint)) X(void, LinkProgram, (GLuint)) X(void, DeleteProgram, (GLuint)) \
    X(void, GetProgramiv, (GLuint, GLenum, GLint*)) X(void, GetProgramInfoLog, (GLuint, GLsizei, GLsizei*, char*)) X(void, UseProgram, (GLuint)) \
    X(void, GetActiveUniform, (GLuint, GLuint, GLsizei, GLsizei*, GLint*, GLenum*, char*)) X(GLint, GetUniformLocation, (GLuint, const char*)) \
    X(void, Uniform1i, (GLint, GLint)) X(void, Uniform1ui, (GLint, GLuint)) X(void, Uniform1f, (GLint, GLfloat)) \
    X(void, Uniform4f, (GLint, GLfloat, GLfloat, GLfloat, GLfloat)) X(void, UniformMatrix4fv, (GLint, GLsizei, GLboolean, const GLfloat*))

struct GlFunctions
{
#define X(type, name, args) type (APIENTRY* name) args;
    IBLIS_GL_FUNCTIONS(X)
#undef X
} gl;

SDL_Renderer* gpOwner;    // the renderer the objects below belong to
bool gbGl, gbEs;
int gnGlVersion;          // 330, 450; for OpenGL ES 300, 310, 320
GLuint gnQuadArray, gnQuadBuffer;
GLuint gaSamplers[2][3];  // [linear][clamped, repeated, mirrored]
SDL_Texture* gpStages[2]; // the whole window's picture, for FXAA and the sharpening
SDL_Texture* gpUpscaled;
int gnStageWidth, gnStageHeight, gnUpscaledWidth, gnUpscaledHeight;
bool gbStage;
unsigned int gnFrames;

struct Uniform
{
    enum Kind { MVP, SIZE, OUTPUT_SIZE, VIEWPORT_SIZE, FRAME_COUNT, NUMBER, SAMPLER } nKind;
    GLint nLocation;
    GLenum nType;
    int nTexture;     // 0 the game's picture, 1 + n pass n's output, kUser + n the preset's own picture n
    float fValue;
    int nUnit;
};
const int kUser = 1000;

struct Pass
{
    std::string sFile, sAlias, sVertex, sFragment;
    bool bLinear = false, bMipmap = false, bFloat = false, bSrgb = false;
    int nWrap = 0;
    int anScaleType[2] = { 0, 0 };          // 0 the source's size times the scale, 1 the viewport's, 2 the scale itself
    float afScale[2] = { 1, 1 };
    std::string sFormat;
    std::map<std::string, float> aParameters;
    std::vector<Uniform> aUniforms;
    GLuint nProgram = 0, nTexture = 0, nFrame = 0;
    int nWidth = 0, nHeight = 0;
};
struct Picture
{
    std::string sName, sFile;
    bool bLinear = true, bMipmap = false;
    int nWrap = 0;
    GLuint nTexture = 0;
    int nWidth = 0, nHeight = 0;
};
struct Chain
{
    std::vector<Pass> aPasses;
    std::vector<Picture> aPictures;
    std::map<std::string, float> aValues;   // the preset's own values for the shaders' parameters
    int nSourceWidth = 0, nSourceHeight = 0, nViewWidth = 0, nViewHeight = 0;
} gtChain;
std::string gsChainOf;     // the preset gtChain is, or failed to be

struct PostProgram
{
    GLuint nProgram = 0;
    GLint nTexel = -1, nValues = -1;
    bool bTried = false;
} gtFxaa, gtSharpen;

std::string Trim(const std::string& s)
{
    const size_t nFirst = s.find_first_not_of(" \t\r\n\"");
    return nFirst == std::string::npos ? "" : s.substr(nFirst, s.find_last_not_of(" \t\r\n\"") - nFirst + 1);
}

bool IsWord(char c)
{
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

// Without comments, which may hold anything; a quoted text (a parameter's description) ends with its line.
std::string WithoutComments(const std::string& s)
{
    std::string sOut;
    bool bQuote = false;
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == '\n')
            bQuote = false;
        else if (s[i] == '"')
            bQuote = !bQuote;
        else if (!bQuote && s[i] == '/' && i + 1 < s.size() && s[i + 1] == '/')
        {
            i = s.find('\n', i);
            if (i == std::string::npos)
                break;
        }
        else if (!bQuote && s[i] == '/' && i + 1 < s.size() && s[i + 1] == '*')
        {
            const size_t nEnd = s.find("*/", i + 2);
            if (nEnd == std::string::npos)
                break;
            sOut += ' ';
            for (; i < nEnd + 1; ++i)
                if (s[i] == '\n')
                    sOut += '\n';
            continue;
        }
        sOut += s[i];
    }
    return sOut;
}

bool ReadShader(const std::string& sFile, int nDepth, std::string* psOut)
{
    std::string sText;
    if (nDepth > 16 || !ReadAll(sFile, &sText))
    {
        gsStatus = "Not found: " + sFile.substr(sFile.find_last_of("\\/") + 1);
        return false;
    }
    sText = WithoutComments(sText);
    for (size_t nAt = 0; nAt < sText.size(); )
    {
        size_t nEnd = sText.find('\n', nAt);
        if (nEnd == std::string::npos)
            nEnd = sText.size();
        const std::string sLine = sText.substr(nAt, nEnd - nAt);
        nAt = nEnd + 1;
        const size_t nFirst = sLine.find_first_not_of(" \t");
        if (nFirst != std::string::npos && !sLine.compare(nFirst, 8, "#include"))
        {
            if (!ReadShader(Beside(sFile, Trim(sLine.substr(nFirst + 8))), nDepth + 1, psOut))
                return false;
        }
        else
            *psOut += sLine + "\n";
    }
    return true;
}

// Slang (GLSL for Vulkan) as OpenGL's: the "layout" of a block or a sampler goes, and a block is a struct, whose members
// an ordinary program sets by name.
std::string Translate(const std::string& s)
{
    std::string sOut;
    size_t i = 0;
    const auto Skip = [&](size_t n) { while (n < s.size() && std::isspace(static_cast<unsigned char>(s[n]))) ++n; return n; };
    const auto Word = [&](size_t n) { size_t e = n; while (e < s.size() && IsWord(s[e])) ++e; return s.substr(n, e - n); };
    while (i < s.size())
    {
        if (!IsWord(s[i]) || (i && IsWord(s[i - 1])))
        {
            sOut += s[i++];
            continue;
        }
        const std::string sWord = Word(i);
        size_t n = Skip(i + sWord.size());
        std::string sLayout;
        if (sWord == "layout" && n < s.size() && s[n] == '(')
        {
            const size_t nEnd = s.find(')', n);
            if (nEnd == std::string::npos)
                break;
            sLayout = s.substr(n + 1, nEnd - n - 1);
            n = Skip(nEnd + 1);
        }
        else if (sWord != "uniform")
        {
            sOut += sWord;
            i += sWord.size();
            continue;
        }
        else
            n = i;
        if (Word(n) != "uniform")
        {
            // an input or an output keeps its place, which matches it between the two shaders
            const size_t nLocation = sLayout.find("location");
            if (nLocation != std::string::npos)
            {
                const size_t nNumber = sLayout.find_first_of("0123456789", nLocation);
                sOut += "layout(location = " + std::to_string(nNumber == std::string::npos ? 0 : std::atoi(sLayout.c_str() + nNumber)) + ") ";
            }
            i = n;
            continue;
        }
        n = Skip(n + 7);
        const std::string sName = Word(n);
        size_t nBody = Skip(n + sName.size());
        if (nBody >= s.size() || s[nBody] != '{')
        {
            sOut += "uniform ";
            i = n;
            continue;
        }
        const size_t nClose = s.find('}', nBody);
        if (nClose == std::string::npos)
            break;
        const size_t nInstance = Skip(nClose + 1);
        const std::string sInstance = Word(nInstance), sMembers = s.substr(nBody + 1, nClose - nBody - 1);
        if (!sInstance.empty())
            sOut += "struct Iblis_" + sName + " {" + sMembers + "};\nuniform Iblis_" + sName + " ";
        else
        {
            sOut += "uniform ";
            for (size_t k = 0; k < sMembers.size(); ++k)
            {
                sOut += sMembers[k];
                if (sMembers[k] == ';' && Trim(sMembers.substr(k + 1)) != "")
                    sOut += " uniform ";
            }
        }
        i = nInstance;
    }
    return sOut;
}

// One .slang file into the pass's two shaders, with its name, format and parameters.
bool PrepareShader(Pass& tPass)
{
    std::string sText;
    if (!ReadShader(tPass.sFile, 0, &sText))
        return false;
    int nStage = 0;
    for (size_t nAt = 0; nAt < sText.size(); )
    {
        const size_t nEnd = sText.find('\n', nAt);
        std::string sLine = sText.substr(nAt, nEnd - nAt);
        nAt = nEnd + 1;
        if (!sLine.empty() && sLine.back() == '\r')
            sLine.pop_back();
        const size_t nFirst = sLine.find_first_not_of(" \t");
        const std::string sStart = nFirst == std::string::npos ? "" : sLine.substr(nFirst);
        if (!sStart.compare(0, 8, "#version") || !sStart.compare(0, 10, "#extension"))
            continue;
        if (!sStart.compare(0, 7, "#pragma"))
        {
            char szWhat[64] = {}, szValue[128] = {};
            std::sscanf(sStart.c_str() + 7, "%63s %127s", szWhat, szValue);
            if (!std::strcmp(szWhat, "stage"))
                nStage = !std::strcmp(szValue, "vertex") ? 1 : 2;
            else if (!std::strcmp(szWhat, "name") && tPass.sAlias.empty())
                tPass.sAlias = szValue;
            else if (!std::strcmp(szWhat, "format"))
                tPass.sFormat = szValue;
            else if (!std::strcmp(szWhat, "parameter"))
            {
                const size_t nQuote = sStart.rfind('"');
                if (nQuote != std::string::npos)
                    tPass.aParameters[szValue] = std::strtof(sStart.c_str() + nQuote + 1, nullptr);
            }
            continue;
        }
        if (nStage != 2)
            tPass.sVertex += sLine + "\n";
        if (nStage != 1)
            tPass.sFragment += sLine + "\n";
    }
    tPass.sVertex = Translate(tPass.sVertex);
    tPass.sFragment = Translate(tPass.sFragment);
    return true;
}

// A .slangp preset's "name = value" lines; "#reference" reads another preset first.
bool ReadPreset(const std::string& sFile, int nDepth, std::map<std::string, std::pair<std::string, std::string>>* paLines)
{
    std::string sText;
    if (nDepth > 8 || !ReadAll(sFile, &sText))
    {
        gsStatus = "Not found: " + sFile.substr(sFile.find_last_of("\\/") + 1);
        return false;
    }
    for (size_t nAt = 0; nAt < sText.size(); )
    {
        size_t nEnd = sText.find('\n', nAt);
        if (nEnd == std::string::npos)
            nEnd = sText.size();
        std::string sLine = Trim(sText.substr(nAt, nEnd - nAt));
        nAt = nEnd + 1;
        if (!sLine.compare(0, 10, "#reference"))
        {
            if (!ReadPreset(Beside(sFile, Trim(sLine.substr(10))), nDepth + 1, paLines))
                return false;
            continue;
        }
        sLine = sLine.substr(0, std::min(sLine.find('#'), sLine.find("//")));
        const size_t nEquals = sLine.find('=');
        if (nEquals != std::string::npos)
            (*paLines)[Trim(sLine.substr(0, nEquals))] = { Trim(sLine.substr(nEquals + 1)), sFile };
    }
    return true;
}

int WrapOf(const std::string& s)
{
    return s == "repeat" ? 1 : s == "mirrored_repeat" ? 2 : 0;
}

bool ReadChain(const std::string& sPreset, Chain* pChain)
{
    std::map<std::string, std::pair<std::string, std::string>> aLines;
    if (!ReadPreset(ShaderFolder() + sPreset + ".slangp", 0, &aLines))
        return false;
    const auto Get = [&](const std::string& sKey) { const auto it = aLines.find(sKey); return it == aLines.end() ? std::string() : it->second.first; };
    const auto On = [&](const std::string& sKey) { const std::string s = Get(sKey); return s == "true" || s == "1"; };
    const int nPasses = std::atoi(Get("shaders").c_str());
    if (nPasses < 1 || nPasses > 64)
    {
        gsStatus = "Not a shader preset";
        return false;
    }
    for (int i = 0; i < nPasses; ++i)
    {
        const std::string sIndex = std::to_string(i);
        const auto itShader = aLines.find("shader" + sIndex);
        if (itShader == aLines.end())
        {
            gsStatus = "The preset lacks shader" + sIndex;
            return false;
        }
        Pass tPass;
        tPass.sFile = Beside(itShader->second.second, itShader->second.first);
        tPass.sAlias = Get("alias" + sIndex);
        tPass.bLinear = On("filter_linear" + sIndex);
        tPass.bMipmap = On("mipmap_input" + sIndex);
        tPass.bFloat = On("float_framebuffer" + sIndex);
        tPass.bSrgb = On("srgb_framebuffer" + sIndex);
        tPass.nWrap = WrapOf(Get("wrap_mode" + sIndex));
        for (int k = 0; k < 2; ++k)
        {
            const std::string sAxis = k ? "_y" : "_x";
            std::string sType = Get("scale_type" + sAxis + sIndex), sScale = Get("scale" + sAxis + sIndex);
            if (sType.empty())
                sType = Get("scale_type" + sIndex);
            if (sScale.empty())
                sScale = Get("scale" + sIndex);
            tPass.anScaleType[k] = sType == "viewport" ? 1 : sType == "absolute" ? 2 : 0;
            if (!sScale.empty())
                tPass.afScale[k] = std::strtof(sScale.c_str(), nullptr);
        }
        if (!PrepareShader(tPass))
            return false;
        pChain->aPasses.push_back(tPass);
    }
    std::string sTextures = Get("textures");
    for (size_t nAt = 0; nAt < sTextures.size(); )
    {
        const size_t nEnd = std::min(sTextures.find(';', nAt), sTextures.size());
        Picture t;
        t.sName = Trim(sTextures.substr(nAt, nEnd - nAt));
        nAt = nEnd + 1;
        const auto it = aLines.find(t.sName);
        if (it == aLines.end())
            continue;
        t.sFile = Beside(it->second.second, it->second.first);
        t.bLinear = On(t.sName + "_linear");
        t.bMipmap = On(t.sName + "_mipmap");
        t.nWrap = WrapOf(Get(t.sName + "_wrap_mode"));
        pChain->aPictures.push_back(t);
    }
    for (const auto& it : aLines)
        for (Pass& tPass : pChain->aPasses)
            if (tPass.aParameters.count(it.first))
                pChain->aValues[it.first] = std::strtof(it.second.first.c_str(), nullptr);
    return true;
}

std::string VersionLines()
{
    std::string s = "#version " + std::to_string(gnGlVersion) + (gbEs ? " es\n" : "\n");
    if (gbEs)
        // what the presets take from desktop GLSL, on drivers that have it
        return s + "#extension GL_EXT_shader_implicit_conversions : enable\n#extension GL_EXT_shader_non_constant_global_initializers : enable\n"
            "precision highp float;\nprecision highp int;\nprecision highp sampler2D;\n";
    if (gnGlVersion < 410)
        s += "#extension GL_ARB_separate_shader_objects : enable\n";
    return s;
}

GLuint Compile(const std::string& sVertex, const std::string& sFragment, const std::string& sName)
{
    const std::string asText[2] = { VersionLines() + sVertex, VersionLines() + sFragment };
    const GLuint nProgram = gl.CreateProgram();
    char szLog[1024] = {};
    GLint bOk = 1;
    for (int i = 0; i < 2 && bOk; ++i)
    {
        const GLuint nShader = gl.CreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
        const char* szText = asText[i].c_str();
        gl.ShaderSource(nShader, 1, &szText, nullptr);
        gl.CompileShader(nShader);
        gl.GetShaderiv(nShader, GL_COMPILE_STATUS, &bOk);
        if (!bOk)
            gl.GetShaderInfoLog(nShader, sizeof(szLog), nullptr, szLog);
        gl.AttachShader(nProgram, nShader);
        gl.DeleteShader(nShader);   // it goes with the program
    }
    if (bOk)
    {
        gl.LinkProgram(nProgram);
        gl.GetProgramiv(nProgram, GL_LINK_STATUS, &bOk);
        if (!bOk)
            gl.GetProgramInfoLog(nProgram, sizeof(szLog), nullptr, szLog);
    }
    if (bOk)
        return nProgram;
    gl.DeleteProgram(nProgram);
    SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Shader %s: %s", sName.c_str(), szLog);
    gsStatus = "This graphics driver can't compile " + sName;
    return 0;
}

void FreeChain()
{
    for (Pass& t : gtChain.aPasses)
    {
        if (t.nProgram)
            gl.DeleteProgram(t.nProgram);
        if (t.nTexture)
            gl.DeleteTextures(1, &t.nTexture);
        if (t.nFrame)
            gl.DeleteFramebuffers(1, &t.nFrame);
    }
    for (Picture& t : gtChain.aPictures)
        if (t.nTexture)
            gl.DeleteTextures(1, &t.nTexture);
    gtChain = Chain();
}

// What a program's uniform is, by its name (a struct's member by its own).
bool ResolveUniform(Pass& tPass, int nPass, const std::string& sFull, Uniform* p)
{
    const std::string sName = sFull.substr(sFull.rfind('.') + 1);   // npos + 1 is 0
    const auto Texture = [&](const std::string& s) -> int
    {
        if (s == "Original" || (s == "Source" && !nPass))
            return 0;
        if (s == "Source")
            return nPass;
        if (!s.compare(0, 10, "PassOutput") && s.size() > 10)
        {
            const int n = std::atoi(s.c_str() + 10);
            return n < nPass ? n + 1 : -1;
        }
        for (size_t i = 0; i < gtChain.aPictures.size(); ++i)
            if (gtChain.aPictures[i].sName == s)
                return kUser + static_cast<int>(i);
        for (int i = 0; i < nPass; ++i)
            if (gtChain.aPasses[i].sAlias == s)
                return i + 1;
        return -1;
    };
    p->nTexture = -1;
    p->fValue = 0;
    if (p->nType == GL_SAMPLER_2D)
    {
        p->nKind = Uniform::SAMPLER;
        p->nTexture = Texture(sName);
        if (p->nTexture < 0)
            gsStatus = "It needs " + sName + ", which isn't supported";
        return p->nTexture >= 0;
    }
    if (p->nType == GL_FLOAT_MAT4)
        p->nKind = Uniform::MVP;
    else if (sName == "OutputSize")
        p->nKind = Uniform::OUTPUT_SIZE;
    else if (sName == "FinalViewportSize")
        p->nKind = Uniform::VIEWPORT_SIZE;
    else if (sName == "FrameCount")
        p->nKind = Uniform::FRAME_COUNT;
    else if (p->nType == GL_FLOAT_VEC4)
    {
        p->nKind = Uniform::SIZE;
        // "AliasSize", or "PassOutputSize2"
        const size_t nSize = sName.find("Size");
        p->nTexture = nSize == std::string::npos ? -1 : Texture(sName.substr(0, nSize) + sName.substr(nSize + 4));
        return true;
    }
    else
    {
        p->nKind = Uniform::NUMBER;
        const auto itValue = gtChain.aValues.find(sName);
        const auto itOwn = tPass.aParameters.find(sName);
        p->fValue = itValue != gtChain.aValues.end() ? itValue->second : itOwn != tPass.aParameters.end() ? itOwn->second :
            sName == "FrameDirection" || sName == "TotalSubFrames" || sName == "CurrentSubFrame" ? 1.0f : 0.0f;
    }
    return true;
}

bool BuildChain(const std::string& sPreset)
{
    FreeChain();
    gsStatus.clear();
    if (!ReadChain(sPreset, &gtChain))
        return false;
    for (Picture& t : gtChain.aPictures)
    {
        std::string sData;
        SDL_Surface* pRead = ReadAll(t.sFile, &sData) ? SDL_LoadPNG_IO(SDL_IOFromConstMem(sData.data(), sData.size()), true) : nullptr;
        SDL_Surface* pSurface = pRead ? SDL_ConvertSurface(pRead, SDL_PIXELFORMAT_RGBA32) : nullptr;
        SDL_DestroySurface(pRead);
        if (!pSurface)
        {
            gsStatus = "Not a picture: " + t.sFile.substr(t.sFile.find_last_of("\\/") + 1);
            return false;
        }
        gl.GenTextures(1, &t.nTexture);
        gl.BindTexture(GL_TEXTURE_2D, t.nTexture);
        gl.PixelStorei(GL_UNPACK_ROW_LENGTH, pSurface->pitch / 4);
        gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, pSurface->w, pSurface->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pSurface->pixels);
        gl.PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        if (t.bMipmap)
            gl.GenerateMipmap(GL_TEXTURE_2D);
        t.nWidth = pSurface->w;
        t.nHeight = pSurface->h;
        SDL_DestroySurface(pSurface);
    }
    for (size_t i = 0; i < gtChain.aPasses.size(); ++i)
    {
        Pass& tPass = gtChain.aPasses[i];
        tPass.nProgram = Compile(tPass.sVertex, tPass.sFragment, tPass.sFile.substr(tPass.sFile.find_last_of("\\/") + 1));
        if (!tPass.nProgram)
            return false;
        GLint nUniforms = 0;
        gl.GetProgramiv(tPass.nProgram, GL_ACTIVE_UNIFORMS, &nUniforms);
        int nUnits = 0;
        for (GLint k = 0; k < nUniforms; ++k)
        {
            char szName[128] = {};
            GLint nSize = 0;
            Uniform t = {};
            gl.GetActiveUniform(tPass.nProgram, k, sizeof(szName), nullptr, &nSize, &t.nType, szName);
            t.nLocation = gl.GetUniformLocation(tPass.nProgram, szName);
            if (t.nLocation < 0)
                continue;
            if (!ResolveUniform(tPass, static_cast<int>(i), szName, &t))
                return false;
            if (t.nKind == Uniform::SAMPLER)
                t.nUnit = nUnits++;
            tPass.aUniforms.push_back(t);
        }
    }
    return true;
}

// The passes' pictures, for a picture of the game's size and the size it is shown at.
bool SizeChain(int nSourceWidth, int nSourceHeight, int nViewWidth, int nViewHeight)
{
    Chain& t = gtChain;
    if (t.nSourceWidth == nSourceWidth && t.nSourceHeight == nSourceHeight && t.nViewWidth == nViewWidth && t.nViewHeight == nViewHeight)
        return true;
    t.nSourceWidth = nSourceWidth;
    t.nSourceHeight = nSourceHeight;
    t.nViewWidth = nViewWidth;
    t.nViewHeight = nViewHeight;
    int anSize[2] = { nSourceWidth, nSourceHeight };
    const int anView[2] = { nViewWidth, nViewHeight };
    for (size_t i = 0; i < t.aPasses.size(); ++i)
    {
        Pass& tPass = t.aPasses[i];
        const bool bLast = i + 1 == t.aPasses.size();   // the last one fills the view, whatever the preset says
        for (int k = 0; k < 2; ++k)
        {
            const float f = tPass.anScaleType[k] == 2 ? tPass.afScale[k] : (tPass.anScaleType[k] ? anView[k] : anSize[k]) * tPass.afScale[k];
            anSize[k] = bLast ? anView[k] : std::max(1, std::min(8192, static_cast<int>(f + 0.5f)));
        }
        tPass.nWidth = anSize[0];
        tPass.nHeight = anSize[1];
        if (bLast)
            break;
        if (!tPass.nTexture)
            gl.GenTextures(1, &tPass.nTexture);
        if (!tPass.nFrame)
            gl.GenFramebuffers(1, &tPass.nFrame);
        GLint nInternal = GL_RGBA8;
        GLenum nType = GL_UNSIGNED_BYTE;
        if (tPass.bFloat || tPass.sFormat.find("SFLOAT") != std::string::npos)
        {
            const bool bWide = tPass.sFormat.find("R32") != std::string::npos;
            nInternal = bWide ? GL_RGBA32F : GL_RGBA16F;
            nType = bWide ? GL_FLOAT : GL_HALF_FLOAT;
        }
        else if (tPass.bSrgb || tPass.sFormat.find("SRGB") != std::string::npos)
            nInternal = GL_SRGB8_ALPHA8;
        gl.BindTexture(GL_TEXTURE_2D, tPass.nTexture);
        gl.TexImage2D(GL_TEXTURE_2D, 0, nInternal, tPass.nWidth, tPass.nHeight, 0, GL_RGBA, nType, nullptr);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        gl.BindFramebuffer(GL_FRAMEBUFFER, tPass.nFrame);
        gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tPass.nTexture, 0);
        if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        {
            gsStatus = "This graphics driver can't draw into the picture a pass needs";
            return false;
        }
    }
    return true;
}

// Around the passes: SDL's drawing so far is done, and what it expects of the context afterwards is put back (it sets
// everything it keeps track of again after a flush).
class Scope
{
    GLint m_nFrame = 0, m_nProgram = 0, m_nArray = 0, m_nBuffer = 0, m_nTexture = 0, m_nUnit = 0;
    GLint m_anViewport[4] = {};
    GLboolean m_bBlend, m_bScissor;

public:
    explicit Scope(SDL_Renderer* pRenderer)
    {
        SDL_FlushRenderer(pRenderer);
        gl.GetIntegerv(GL_FRAMEBUFFER_BINDING, &m_nFrame);
        gl.GetIntegerv(GL_CURRENT_PROGRAM, &m_nProgram);
        gl.GetIntegerv(GL_VERTEX_ARRAY_BINDING, &m_nArray);
        gl.GetIntegerv(GL_ARRAY_BUFFER_BINDING, &m_nBuffer);
        gl.GetIntegerv(GL_ACTIVE_TEXTURE, &m_nUnit);
        gl.ActiveTexture(GL_TEXTURE0);
        gl.GetIntegerv(GL_TEXTURE_BINDING_2D, &m_nTexture);
        gl.GetIntegerv(GL_VIEWPORT, m_anViewport);
        m_bBlend = gl.IsEnabled(GL_BLEND);
        m_bScissor = gl.IsEnabled(GL_SCISSOR_TEST);
        gl.Disable(GL_BLEND);
        gl.Disable(GL_SCISSOR_TEST);
        gl.BindVertexArray(gnQuadArray);
    }
    ~Scope()
    {
        for (int i = 15; i >= 0; --i)
        {
            gl.ActiveTexture(GL_TEXTURE0 + i);
            gl.BindTexture(GL_TEXTURE_2D, i ? 0 : m_nTexture);
            gl.BindSampler(i, 0);
        }
        gl.ActiveTexture(m_nUnit);
        gl.BindVertexArray(m_nArray);
        gl.BindBuffer(GL_ARRAY_BUFFER, m_nBuffer);
        gl.UseProgram(m_nProgram);
        gl.BindFramebuffer(GL_FRAMEBUFFER, m_nFrame);
        gl.Viewport(m_anViewport[0], m_anViewport[1], m_anViewport[2], m_anViewport[3]);
        if (m_bBlend)
            gl.Enable(GL_BLEND);
        if (m_bScissor)
            gl.Enable(GL_SCISSOR_TEST);
        while (gl.GetError() != GL_NO_ERROR) {}
    }
};

GLuint TextureOf(SDL_Texture* p)
{
    return static_cast<GLuint>(SDL_GetNumberProperty(SDL_GetTextureProperties(p),
        gbEs ? SDL_PROP_TEXTURE_OPENGLES2_TEXTURE_NUMBER : SDL_PROP_TEXTURE_OPENGL_TEXTURE_NUMBER, 0));
}

// Whether the passes can run on this renderer; its functions and objects, the first time.
bool Ready(SDL_Renderer* pRenderer)
{
    if (gpOwner == pRenderer)
        return gbGl;
    gpOwner = pRenderer;
    gbGl = false;
    gtChain = Chain();
    gsChainOf.clear();
    gtFxaa = gtSharpen = PostProgram();
    gpStages[0] = gpStages[1] = gpUpscaled = nullptr;
    const char* szName = SDL_GetRendererName(pRenderer);
    gbEs = szName && !std::strcmp(szName, "opengles2");
    if (!szName || (!gbEs && std::strcmp(szName, "opengl")))
        return false;
    SDL_FlushRenderer(pRenderer);   // makes SDL's context this thread's
    bool bAll = true;
#define X(type, name, args) bAll = (gl.name = reinterpret_cast<type (APIENTRY*) args>(SDL_GL_GetProcAddress("gl" #name))) != nullptr && bAll;
    IBLIS_GL_FUNCTIONS(X)
#undef X
    if (!bAll)
        return false;
    GLint nMajor = 0, nMinor = 0;
    gl.GetIntegerv(GL_MAJOR_VERSION, &nMajor);
    gl.GetIntegerv(GL_MINOR_VERSION, &nMinor);
    const int nVersion = nMajor * 100 + nMinor * 10;
    while (gl.GetError() != GL_NO_ERROR) {}
    if (nVersion < (gbEs ? 300 : 330))
        return false;
    gnGlVersion = gbEs ? std::min(nVersion, 320) : nVersion >= 450 ? 450 : 330;
    static const GLfloat aQuad[] = { 0, 0, 0, 1, 0, 0,  1, 0, 0, 1, 1, 0,  0, 1, 0, 1, 0, 1,  1, 1, 0, 1, 1, 1 };   // x y z w, u v
    GLint nArray = 0, nBuffer = 0;
    gl.GetIntegerv(GL_VERTEX_ARRAY_BINDING, &nArray);
    gl.GetIntegerv(GL_ARRAY_BUFFER_BINDING, &nBuffer);
    gl.GenVertexArrays(1, &gnQuadArray);
    gl.GenBuffers(1, &gnQuadBuffer);
    gl.BindVertexArray(gnQuadArray);
    gl.BindBuffer(GL_ARRAY_BUFFER, gnQuadBuffer);
    gl.BufferData(GL_ARRAY_BUFFER, sizeof(aQuad), aQuad, GL_STATIC_DRAW);
    gl.EnableVertexAttribArray(0);
    gl.VertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 6 * sizeof(GLfloat), nullptr);
    gl.EnableVertexAttribArray(1);
    gl.VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 6 * sizeof(GLfloat), reinterpret_cast<const void*>(4 * sizeof(GLfloat)));
    gl.BindVertexArray(nArray);
    gl.BindBuffer(GL_ARRAY_BUFFER, nBuffer);
    static const GLint anWraps[3] = { GL_CLAMP_TO_EDGE, GL_REPEAT, GL_MIRRORED_REPEAT };
    for (int nLinear = 0; nLinear < 2; ++nLinear)
        for (int nWrap = 0; nWrap < 3; ++nWrap)
        {
            GLuint& n = gaSamplers[nLinear][nWrap];
            gl.GenSamplers(1, &n);
            gl.SamplerParameteri(n, GL_TEXTURE_MIN_FILTER, nLinear ? GL_LINEAR : GL_NEAREST);
            gl.SamplerParameteri(n, GL_TEXTURE_MAG_FILTER, nLinear ? GL_LINEAR : GL_NEAREST);
            gl.SamplerParameteri(n, GL_TEXTURE_WRAP_S, anWraps[nWrap]);
            gl.SamplerParameteri(n, GL_TEXTURE_WRAP_T, anWraps[nWrap]);
        }
    gbGl = true;
    return true;
}

SDL_Texture* Target(SDL_Renderer* pRenderer, int nWidth, int nHeight)
{
    SDL_Texture* p = SDL_CreateTexture(pRenderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, nWidth, nHeight);
    if (p)
    {
        SDL_SetTextureScaleMode(p, SDL_SCALEMODE_NEAREST);
        SDL_SetTextureBlendMode(p, SDL_BLENDMODE_NONE);
    }
    return p;
}

// Draws the quad with what is bound into an SDL target texture.
void DrawInto(SDL_Texture* pTarget, int nWidth, int nHeight)
{
    static GLuint snFrame;
    static SDL_Renderer* spOf;
    if (spOf != gpOwner)
    {
        spOf = gpOwner;
        gl.GenFramebuffers(1, &snFrame);
    }
    gl.BindFramebuffer(GL_FRAMEBUFFER, snFrame);
    gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, TextureOf(pTarget), 0);
    gl.Viewport(0, 0, nWidth, nHeight);
    gl.DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void SetSize(GLint nLocation, int nWidth, int nHeight)
{
    gl.Uniform4f(nLocation, static_cast<float>(nWidth), static_cast<float>(nHeight), 1.0f / nWidth, 1.0f / nHeight);
}

void RunChain(GLuint nScene, SDL_Texture* pOut)
{
    static const GLfloat aMvp[16] = { 2, 0, 0, 0,  0, 2, 0, 0,  0, 0, 1, 0,  -1, -1, 0, 1 };   // 0..1 to the whole target
    Chain& t = gtChain;
    for (size_t i = 0; i < t.aPasses.size(); ++i)
    {
        Pass& tPass = t.aPasses[i];
        const bool bLast = i + 1 == t.aPasses.size();
        gl.UseProgram(tPass.nProgram);
        for (const Uniform& u : tPass.aUniforms)
        {
            int nWidth = t.nSourceWidth, nHeight = t.nSourceHeight;
            GLuint nTexture = nScene;
            bool bLinear = t.aPasses[0].bLinear;
            int nWrap = tPass.nWrap;
            if (u.nTexture >= kUser)
            {
                const Picture& tPicture = t.aPictures[u.nTexture - kUser];
                nWidth = tPicture.nWidth, nHeight = tPicture.nHeight, nTexture = tPicture.nTexture;
                bLinear = tPicture.bLinear, nWrap = tPicture.nWrap;
            }
            else if (u.nTexture > 0)
            {
                const Pass& tFrom = t.aPasses[u.nTexture - 1];
                nWidth = tFrom.nWidth, nHeight = tFrom.nHeight, nTexture = tFrom.nTexture;
                bLinear = t.aPasses[u.nTexture].bLinear;   // as the pass after it reads it
            }
            switch (u.nKind)
            {
            case Uniform::MVP: gl.UniformMatrix4fv(u.nLocation, 1, GL_FALSE, aMvp); break;
            case Uniform::SIZE: SetSize(u.nLocation, nWidth, nHeight); break;
            case Uniform::OUTPUT_SIZE: SetSize(u.nLocation, tPass.nWidth, tPass.nHeight); break;
            case Uniform::VIEWPORT_SIZE: SetSize(u.nLocation, t.nViewWidth, t.nViewHeight); break;
            case Uniform::FRAME_COUNT:
            case Uniform::NUMBER:
            {
                const float f = u.nKind == Uniform::FRAME_COUNT ? static_cast<float>(gnFrames & 0xFFFF) : u.fValue;
                if (u.nType == GL_UNSIGNED_INT)
                    gl.Uniform1ui(u.nLocation, static_cast<GLuint>(f));
                else if (u.nType == GL_FLOAT)
                    gl.Uniform1f(u.nLocation, f);
                else if (u.nType == GL_INT || u.nType == GL_BOOL)
                    gl.Uniform1i(u.nLocation, static_cast<GLint>(f));
                break;
            }
            case Uniform::SAMPLER:
                if (u.nUnit > 15)
                    break;
                gl.ActiveTexture(GL_TEXTURE0 + u.nUnit);
                gl.BindTexture(GL_TEXTURE_2D, nTexture);
                gl.BindSampler(u.nUnit, gaSamplers[bLinear][nWrap]);
                gl.Uniform1i(u.nLocation, u.nUnit);
                break;
            }
        }
        if (bLast)
        {
            DrawInto(pOut, tPass.nWidth, tPass.nHeight);
            break;
        }
        const bool bSrgb = !tPass.bFloat && (tPass.bSrgb || tPass.sFormat.find("SRGB") != std::string::npos);
        gl.BindFramebuffer(GL_FRAMEBUFFER, tPass.nFrame);
        gl.Viewport(0, 0, tPass.nWidth, tPass.nHeight);
        if (bSrgb)
            gl.Enable(GL_FRAMEBUFFER_SRGB);
        gl.DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        if (bSrgb)
            gl.Disable(GL_FRAMEBUFFER_SRGB);
    }
}

const char kPostVertex[] = R"(
layout(location = 0) in vec4 Position;
layout(location = 1) in vec2 TexCoord;
layout(location = 0) out vec2 vTexCoord;
void main() { gl_Position = vec4(Position.xy * 2.0 - 1.0, 0.0, 1.0); vTexCoord = TexCoord; }
)";

// D2GL's LumaSharpen: uValues is its strength, its limit and its radius.
const char kSharpen[] = R"(
layout(location = 0) in vec2 vTexCoord;
layout(location = 0) out vec4 FragColor;
uniform sampler2D uPicture;
uniform vec4 uTexel;
uniform vec4 uValues;
void main()
{
    vec3 rgb = texture(uPicture, vTexCoord).rgb;
    vec3 blur = (texture(uPicture, vTexCoord + uTexel.zw * uValues.z).rgb + texture(uPicture, vTexCoord - uTexel.zw * uValues.z).rgb) / 2.0;
    vec3 strength = vec3(0.2126, 0.7152, 0.0722) * uValues.x * 1.5;
    vec4 limit = vec4(strength * (0.5 / uValues.y), 0.5);
    float luma = (uValues.y * 2.0) * clamp(dot(vec4(rgb - blur, 1.0), limit), 0.0, 1.0) - uValues.y;
    FragColor = vec4(clamp(rgb + luma, 0.0, 1.0), 1.0);
}
)";

// FXAA by Timothy Lottes, Copyright (c) 2011 NVIDIA Corporation, provided as is, as D2GL has it: uValues.x is the steps
// searched along an edge, uValues.y the least contrast that is one.
const char kFxaa[] = R"(
layout(location = 0) in vec2 vTexCoord;
layout(location = 0) out vec4 FragColor;
uniform sampler2D uPicture;
uniform vec4 uTexel;
uniform vec4 uValues;
vec3 At(vec2 p) { return textureLod(uPicture, p, 0.0).rgb; }
vec3 Off(float x, float y) { return At(vTexCoord + vec2(x, y) * uTexel.zw); }
float Luma(vec3 rgb) { return rgb.y * (0.587 / 0.299) + rgb.x; }
void main()
{
    vec3 rgbN = Off(0.0, -1.0), rgbW = Off(-1.0, 0.0), rgbM = Off(0.0, 0.0), rgbE = Off(1.0, 0.0), rgbS = Off(0.0, 1.0);
    float lumaN = Luma(rgbN), lumaW = Luma(rgbW), lumaM = Luma(rgbM), lumaE = Luma(rgbE), lumaS = Luma(rgbS);
    float rangeMin = min(lumaM, min(min(lumaN, lumaW), min(lumaS, lumaE)));
    float rangeMax = max(lumaM, max(max(lumaN, lumaW), max(lumaS, lumaE)));
    float range = rangeMax - rangeMin;
    FragColor = vec4(rgbM, 1.0);
    if (range < max(uValues.y, rangeMax / 8.0))
        return;
    vec3 rgbL = rgbN + rgbW + rgbM + rgbE + rgbS;
    float rangeL = abs((lumaN + lumaW + lumaE + lumaS) * 0.25 - lumaM);
    float blendL = min(0.75, max(0.0, rangeL / range - 0.25) / 0.75);
    vec3 rgbNW = Off(-1.0, -1.0), rgbNE = Off(1.0, -1.0), rgbSW = Off(-1.0, 1.0), rgbSE = Off(1.0, 1.0);
    rgbL = (rgbL + rgbNW + rgbNE + rgbSW + rgbSE) / 9.0;
    float lumaNW = Luma(rgbNW), lumaNE = Luma(rgbNE), lumaSW = Luma(rgbSW), lumaSE = Luma(rgbSE);
    float edgeVert = abs(0.25 * lumaNW - 0.5 * lumaN + 0.25 * lumaNE) + abs(0.5 * lumaW - lumaM + 0.5 * lumaE) + abs(0.25 * lumaSW - 0.5 * lumaS + 0.25 * lumaSE);
    float edgeHorz = abs(0.25 * lumaNW - 0.5 * lumaW + 0.25 * lumaSW) + abs(0.5 * lumaN - lumaM + 0.5 * lumaS) + abs(0.25 * lumaNE - 0.5 * lumaE + 0.25 * lumaSE);
    bool horz = edgeHorz >= edgeVert;
    float side = horz ? -uTexel.w : -uTexel.z;
    if (!horz)
    {
        lumaN = lumaW;
        lumaS = lumaE;
    }
    float gradient = abs(lumaN - lumaM), gradientS = abs(lumaS - lumaM);
    lumaN = (lumaN + lumaM) * 0.5;
    if (gradient < gradientS)
    {
        lumaN = (lumaS + lumaM) * 0.5;
        gradient = gradientS;
        side = -side;
    }
    gradient *= 0.25;
    vec2 posN = vTexCoord + (horz ? vec2(0.0, side * 0.5) : vec2(side * 0.5, 0.0)), posP = posN;
    vec2 along = horz ? vec2(uTexel.z, 0.0) : vec2(0.0, uTexel.w);
    float endN = lumaN, endP = lumaN;
    bool doneN = false, doneP = false;
    posN -= along;
    posP += along;
    int steps = int(uValues.x);
    for (int i = 0; i < steps; ++i)
    {
        if (!doneN) endN = Luma(At(posN));
        if (!doneP) endP = Luma(At(posP));
        doneN = doneN || abs(endN - lumaN) >= gradient;
        doneP = doneP || abs(endP - lumaN) >= gradient;
        if (doneN && doneP) break;
        if (!doneN) posN -= along;
        if (!doneP) posP += along;
    }
    float dstN = horz ? vTexCoord.x - posN.x : vTexCoord.y - posN.y;
    float dstP = horz ? posP.x - vTexCoord.x : posP.y - vTexCoord.y;
    float end = dstN < dstP ? endN : endP;
    if ((lumaM - lumaN < 0.0) == (end - lumaN < 0.0))
        side = 0.0;
    float shift = (0.5 - min(dstN, dstP) / (dstP + dstN)) * side;
    vec3 rgbF = At(vTexCoord + (horz ? vec2(0.0, shift) : vec2(shift, 0.0)));
    FragColor = vec4(mix(rgbF, rgbL, blendL), 1.0);
}
)";

// One pass over the whole picture, from one stage into the other.
bool Post(PostProgram& t, const char* szFragment, const char* szName, float a, float b, float c)
{
    if (!t.bTried)
    {
        t.bTried = true;
        t.nProgram = Compile(kPostVertex, szFragment, szName);
        if (t.nProgram)
        {
            t.nTexel = gl.GetUniformLocation(t.nProgram, "uTexel");
            t.nValues = gl.GetUniformLocation(t.nProgram, "uValues");
        }
    }
    if (!t.nProgram)
        return false;
    gl.UseProgram(t.nProgram);
    SetSize(t.nTexel, gnStageWidth, gnStageHeight);
    gl.Uniform4f(t.nValues, a, b, c, 0);
    gl.ActiveTexture(GL_TEXTURE0);
    gl.BindTexture(GL_TEXTURE_2D, TextureOf(gpStages[0]));
    gl.BindSampler(0, gaSamplers[1][0]);
    DrawInto(gpStages[1], gnStageWidth, gnStageHeight);
    std::swap(gpStages[0], gpStages[1]);
    return true;
}
}

// ---- for the presenter (SdlVideo.cpp) ----

// The game's picture through the upscaler, onto the current target at pRect. False: it is off or can't, and the caller
// draws the picture itself. A picture that isn't enlarged has no use for it.
extern "C" int IBLIS_FxUpscale(SDL_Renderer* pRenderer, SDL_Texture* pScene, const SDL_FRect* pRect)
{
    Load();
    ++gnFrames;
    float fWidth = 0, fHeight = 0;
    if (gsPreset.empty() || !SDL_GetTextureSize(pScene, &fWidth, &fHeight) || pRect->w <= fWidth * 1.01f)
        return 0;
    if (!Ready(pRenderer))
    {
        gsStatus = "Upscalers need OpenGL 3.3";
        return 0;
    }
    const int nWidth = static_cast<int>(pRect->w + 0.5f), nHeight = static_cast<int>(pRect->h + 0.5f);
    if (!gpUpscaled || nWidth != gnUpscaledWidth || nHeight != gnUpscaledHeight)
    {
        if (gpUpscaled)
            SDL_DestroyTexture(gpUpscaled);
        gpUpscaled = Target(pRenderer, nWidth, nHeight);
        gnUpscaledWidth = nWidth;
        gnUpscaledHeight = nHeight;
        if (!gpUpscaled)
            return 0;
    }
    {
        Scope tScope(pRenderer);
        if (gsChainOf != gsPreset)
        {
            gsChainOf = gsPreset;
            if (!BuildChain(gsPreset))
                FreeChain();
        }
        if (gtChain.aPasses.empty())
            return 0;
        if (!SizeChain(static_cast<int>(fWidth), static_cast<int>(fHeight), nWidth, nHeight))
        {
            FreeChain();
            return 0;
        }
        RunChain(TextureOf(pScene), gpUpscaled);
    }
    SDL_RenderTexture(pRenderer, gpUpscaled, nullptr, pRect);
    return 1;
}

// Before the picture is drawn: with FXAA or the sharpening on, what is drawn until IBLIS_FxEnd goes through them.
extern "C" void IBLIS_FxBegin(SDL_Renderer* pRenderer)
{
    Load();
    gbStage = false;
    int nWidth = 0, nHeight = 0;
    if ((!gaValues[FX_FXAA] && !gaValues[FX_SHARPEN]) || !Ready(pRenderer) || !SDL_GetRenderOutputSize(pRenderer, &nWidth, &nHeight))
        return;
    if (!gpStages[0] || !gpStages[1] || nWidth != gnStageWidth || nHeight != gnStageHeight)
    {
        for (SDL_Texture*& p : gpStages)
        {
            if (p)
                SDL_DestroyTexture(p);
            p = Target(pRenderer, nWidth, nHeight);
        }
        gnStageWidth = nWidth;
        gnStageHeight = nHeight;
        if (!gpStages[0] || !gpStages[1])
            return;
    }
    gbStage = SDL_SetRenderTarget(pRenderer, gpStages[0]);
    if (gbStage)
        SDL_RenderClear(pRenderer);
}

extern "C" void IBLIS_FxEnd(SDL_Renderer* pRenderer)
{
    if (!gbStage)
        return;
    gbStage = false;
    {
        Scope tScope(pRenderer);
        if (const int nFxaa = gaValues[FX_FXAA])
            Post(gtFxaa, kFxaa, "FXAA", 8.0f + 8.0f * nFxaa, nFxaa == 1 ? 1.0f / 16 : 1.0f / 24, 0);
        if (gaValues[FX_SHARPEN])
            Post(gtSharpen, kSharpen, "sharpen", gaValues[FX_SHARPEN] / 50.0f, std::max(1, gaValues[FX_SHARPEN_LIMIT]) / 1000.0f, gaValues[FX_SHARPEN_RADIUS] / 10.0f);
    }
    SDL_SetRenderTarget(pRenderer, nullptr);
    SDL_RenderTexture(pRenderer, gpStages[0], nullptr, nullptr);
}

// The renderer is going, and the context with it.
extern "C" void IBLIS_FxClose()
{
    gpOwner = nullptr;
    gbGl = false;
}

// ---- for the Ctrl+O screen (D2Client/Unknown_004A6460.cpp) and the other effects ----

extern "C" int IBLIS_FxCount()
{
    return FX_COUNT;
}

extern "C" const char* IBLIS_FxName(int i)
{
    return i >= 0 && i < FX_COUNT ? gaOptions[i].szName : "";
}

extern "C" int IBLIS_FxMax(int i)
{
    return i >= 0 && i < FX_COUNT ? gaOptions[i].nMax : 0;
}

extern "C" int IBLIS_FxValue(int i)
{
    Load();
    return i >= 0 && i < FX_COUNT ? gaValues[i] : 0;
}

extern "C" void IBLIS_FxSet(int i, int nValue)
{
    Load();
    if (i < 0 || i >= FX_COUNT)
        return;
    gaValues[i] = std::max(0, std::min(gaOptions[i].nMax, nValue));
    const DWORD n = static_cast<DWORD>(gaValues[i]);
    Save(gaOptions[i].szKey, REG_DWORD, &n, sizeof(n));
}

extern "C" const char* IBLIS_FxText(int i)
{
    static char szText[16];
    const int n = IBLIS_FxValue(i);
    if (i == FX_SHARPEN_RADIUS)
        std::snprintf(szText, sizeof(szText), "%d.%d", n / 10, n % 10);
    else if (i == FX_SHARPEN_LIMIT)
        std::snprintf(szText, sizeof(szText), "%d", n);
    else if (i == FX_FXAA)
        return n == 0 ? "Off" : n == 1 ? "Low" : n == 2 ? "Medium" : "High";
    else if (!n || IBLIS_FxMax(i) == 1)
        return n ? "On" : "Off";
    else
        std::snprintf(szText, sizeof(szText), "%d%%", n);
    return szText;
}

// Everything off, as the game was
extern "C" void IBLIS_FxReset()
{
    for (int i = 0; i < FX_COUNT; ++i)
        IBLIS_FxSet(i, gaOptions[i].nDefault);
}

extern "C" float IBLIS_FxBloom()
{
    return IBLIS_FxValue(FX_BLOOM) / 100.0f;
}

extern "C" float IBLIS_FxVignette()
{
    return IBLIS_FxValue(FX_VIGNETTE) / 100.0f;
}

// The touch interface shows parts of the game's own frame enlarged, so its text stays in it.
extern "C" int IBLIS_FxHdText()
{
    return IBLIS_FxValue(FX_HD_TEXT) && !IBLIS_TouchEnabled();
}

extern "C" int IBLIS_FxHdCursor()
{
    return IBLIS_FxValue(FX_HD_CURSOR);
}

// The upscalers: 0 none, then the presets found. -1 selected: one that is no longer there.
extern "C" int IBLIS_FxPresetCount()
{
    return static_cast<int>(Presets().size()) + 1;
}

extern "C" const char* IBLIS_FxPresetName(int i)
{
    return i > 0 && i < IBLIS_FxPresetCount() ? Presets()[i - 1].c_str() + Presets()[i - 1].find_last_of('\\') + 1 : "None";
}

extern "C" int IBLIS_FxPreset()
{
    Load();
    if (gsPreset.empty())
        return 0;
    const auto it = std::find(Presets().begin(), Presets().end(), gsPreset);
    return it == Presets().end() ? -1 : static_cast<int>(it - Presets().begin()) + 1;
}

extern "C" void IBLIS_FxPresetSet(int i)
{
    Load();
    if (i < 0 || i >= IBLIS_FxPresetCount())
        return;
    gsPreset = i ? Presets()[i - 1] : "";
    gsStatus.clear();
    gsChainOf.clear();   // read again, so an edited shader shows
    Save(kPresetKey, REG_SZ, gsPreset.c_str(), static_cast<DWORD>(gsPreset.size() + 1));
}

extern "C" const char* IBLIS_FxStatus()
{
    return gsStatus.c_str();
}
