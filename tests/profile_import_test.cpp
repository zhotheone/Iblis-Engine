// Linux game objects instead of entry.o, -Wl,--wrap=_Z15FOG_GetSavePathPci.
// Run in a scratch directory beside an empty Profiles/Target.txt.
#include <cassert>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

extern "C" int IBLIS_ModMenuOpen();
extern "C" void IBLIS_ModMenuSetProfile(int);
extern "C" int IBLIS_ModMenuCharacters();
extern "C" const char* IBLIS_ModMenuImport(int);
int FOG_ComputeChecksum(unsigned char*, int);

extern "C" int __wrap__Z15FOG_GetSavePathPci(char* path, int)
{
    std::strcpy(path, "Save\\");
    return 1;
}

int main()
{
    namespace fs = std::filesystem;
    assert(fs::create_directories("Save/Profiles/Orphan"));
    const std::string src = "Save/Profiles/Orphan/Demo";
    const std::string dst = "Save/Profiles/Target/Demo";
    unsigned char data[335] = {};
    unsigned header[] = {0xAA55AA55, 96, sizeof(data)};
    std::memcpy(data, header, sizeof(header));
    std::memcpy(data + 20, "Demo", 5);
    auto save = [&](int cls) {
        data[40] = cls;
        std::memset(data + 12, 0, 4);
        int checksum = FOG_ComputeChecksum(data, sizeof(data));
        std::memcpy(data + 12, &checksum, 4);
        std::ofstream(src + ".d2s", std::ios::binary).write((char*)data, sizeof(data));
    };
    save(7);
    std::ofstream(src + ".mods") << "old 1.0";
    std::ofstream(src + ".old.state") << "progress";
    std::ofstream(src + ".key") << "bindings";
    std::ofstream(src + ".bak") << "private";
    IBLIS_ModMenuOpen();
    IBLIS_ModMenuSetProfile(1);
    assert(IBLIS_ModMenuCharacters() == 1);
    assert(IBLIS_ModMenuImport(0)); // missing class provider
    save(0);
    std::fstream(src + ".d2s", std::ios::in | std::ios::out).seekp(99).put('X');
    assert(IBLIS_ModMenuImport(0)); // invalid checksum
    assert(!fs::exists(dst + ".d2s"));
    save(0);
    assert(!IBLIS_ModMenuImport(0));
    assert(fs::exists(src + ".d2s") && fs::exists(dst + ".old.state") && fs::exists(dst + ".mods"));
    assert(!fs::exists(dst + ".bak"));
    std::string bytes(sizeof(data), 0);
    std::ifstream(dst + ".d2s", std::ios::binary).read(bytes.data(), bytes.size());
    assert(!std::memcmp(bytes.data(), data, bytes.size()));
    std::ofstream(dst + ".key") << "keep";
    assert(IBLIS_ModMenuImport(0));
    std::string key;
    std::ifstream(dst + ".key") >> key;
    assert(key == "keep");
    IBLIS_ModMenuSetProfile(0);
    assert(IBLIS_ModMenuCharacters() == 2);
    assert(!IBLIS_ModMenuImport(0) && fs::exists("Save/Demo.d2s"));
}
