// MSVC x64: compile /std:c++17 /EHsc /MT and link with the game's Release objects and libraries, /SUBSYSTEM:CONSOLE.
#include <cassert>
#include "../engine/platform/Mods.cpp"

int main()
{
    MenuChecking() = true; // Fail throws instead of displaying a dialog.
    Mod mod;
    mod.sId = "drops";
    std::map<std::string, FieldSet> fields;
    std::string conflicts;
    auto header = SplitTabs("Treasure Class\tgroup\tPicks\tNoDrop\tItem1");
    std::vector<std::vector<std::string>> rows = {SplitTabs("Common\t1\t1\t80\tgold")};
    ApplyPatch(mod, "base", "treasureclassex",
        "Treasure Class\t*copy\tgroup\t*add:Picks\t*pct:NoDrop\n"
        "Uncommon\tcommon\t*clear\t1\t50\nRare\tUncommon\t\t\t50",
        header, rows, fields, conflicts);
    assert(rows.size() == 3 && rows[0] == SplitTabs("Common\t1\t1\t80\tgold"));
    assert(rows[1] == SplitTabs("Uncommon\t\t2\t40\tgold"));
    assert(rows[2] == SplitTabs("Rare\t\t2\t20\tgold"));
    mod.sId = "balance";
    ApplyPatch(mod, "update", "treasureclassex", "Treasure Class\t*add:NoDrop\nRare\t-5", header, rows, fields, conflicts);
    assert(rows[2][3] == "15" && conflicts.find("balance wins") != std::string::npos);

    header = SplitTabs("Id\thcIdx\tminHP\tTreasureClass1");
    rows = {SplitTabs("Scout\t8\t21\tCommon")};
    ApplyPatch(mod, "base", "monstats", "Id\t*copy\t*pct:minHP\tTreasureClass1\nGuard\tScout\t150\tRare",
               header, rows, fields, conflicts);
    NumberAddedRows("monstats", header, rows);
    assert(rows[1] == SplitTabs("Guard\t9\t31\tRare"));
    assert(rows[0] == SplitTabs("Scout\t8\t21\tCommon"));

    const auto Reject = [&](const char* patch) {
        auto copy = rows;
        try {
            ApplyPatch(mod, "base", "monstats", patch, header, copy, fields, conflicts);
            assert(false);
        } catch (const ModProblem& error) {
            assert(error.sMessage.find("monstats.patch.txt, line 2") != std::string::npos);
        }
    };
    Reject("Id\t*copy\nGuard\tScout");
    Reject("Id\t*copy\nNew\tMissing");
    Reject("Id\t*copy\t*remove\nNew\tScout\t1");
    Reject("Id\t*add:minHP\nScout\t2147483647");
    Reject("Id\t*pct:minHP\nScout\t150x");
    Reject("Id\t*add:TreasureClass1\nScout\t1");
    Reject("Id\t*add:minHP\nMissing\t1");
    rows.push_back(rows.front());
    Reject("Id\t*copy\nNew\tScout");
    return 0;
}
