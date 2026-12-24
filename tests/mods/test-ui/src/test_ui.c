/* Two screens on the public interface alone, with sample data: Ctrl+K shows every control of the framed panel,
 * Ctrl+L the stone screen's. */
#include "IblisModApi.h"
#include <string.h>

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

typedef struct Note
{
    int tab;
    const char* name;
    const char* picture;
    int found, marked;
} Note;

static Note notes[] = {
    { 0, "Ash pike", "invpik", 1, 0 }, { 0, "Barrow spear", "invspr", 0, 0 }, { 0, "Marsh trident", "invtri", 1, 1 },
    { 0, "Pilgrim's last brandistock", "invbrn", 0, 0 }, { 0, "Pale spetum", "invspt", 0, 1 },
    { 0, "Penitent sword", "invssd", 1, 0 }, { 0, "Watcher's bow", "invlbw", 0, 0 },
    { 1, "Dusk buckler", "invbuc", 0, 0 }, { 1, "Hollow cap", "invskp", 1, 0 },
    { 2, "Cinder ring", "invrin", 1, 0 }, { 2, "Moon clasp", "invamu", 0, 1 }
};

static int Has(const char* name, const char* search)   /* the field gives lower case */
{
    char lower[64];
    int n = 0;
    for (; name[n] && n < 63; ++n)
        lower[n] = name[n] >= 'A' && name[n] <= 'Z' ? (char)(name[n] + 32) : name[n];
    lower[n] = 0;
    return strstr(lower, search) != 0;
}

static int Panel(const IblisUi* ui)
{
    static const char* const tabs[] = { "Weapons", "Armor", "Relics" };
    static const char* const letters[] = { "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L",
                                           "M", "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X" };
    static int tab, page, letter = -1, foundOnly;
    static char search[39];
    int shown[COUNT(notes)], count = 0, found = 0, total = 0, i, hit, open = 1;

    hit = ui->SideTabs(12, tabs, COUNT(tabs), tab);
    if (hit >= 0) {
        tab = hit;
        page = 0;
        letter = -1;
    }
    hit = ui->Cells(16, 21, 12, letters, COUNT(letters), letter);
    if (hit >= 0) {
        letter = hit == letter ? -1 : hit;
        page = 0;
    }
    if (ui->Search(72, 480, 177, search, sizeof(search), "Search"))
        page = 0;

    for (i = 0; i < COUNT(notes); ++i) {
        if (notes[i].tab != tab)
            continue;
        ++total;
        found += notes[i].found;
        if ((letter < 0 || notes[i].name[0] == 'A' + letter) && (!foundOnly || notes[i].found) && Has(notes[i].name, search))
            shown[count++] = i;
    }

    ui->Pane(15, 71, 290, 354);
    page = ui->Pages(203, 429, page, count ? (count + 5) / 6 : 1);
    for (i = page * 6; i < count && i < page * 6 + 6; ++i) {
        Note* note = &notes[shown[i]];
        const IblisUiCard card = { sizeof(IblisUiCard), note->name, note->picture, note->found, note->marked };
        if (ui->Card(20 + i % 3 * 95, 78 + i % 6 / 3 * 158, &card))
            note->found = !note->found;
    }
    if (ui->Icon(18, 398, IBLIS_UI_FILTER, foundOnly)) {
        foundOnly = !foundOnly;
        page = 0;
    }
    if (ui->Icon(18, 429, IBLIS_UI_GEM, found == total))
        for (i = 0; i < COUNT(notes); ++i)
            if (notes[i].tab == tab)
                notes[i].marked = notes[i].found;
    ui->Progress(41, 429, 88, found, total);
    ui->Field(72, 461, 177, IBLIS_UI_COIN, "25000000");
    if (ui->Icon(15, 461, IBLIS_UI_ACCEPT, 0))
        for (i = 0; i < count; ++i)
            notes[shown[i]].found = 1;
    if (ui->Icon(271, 461, IBLIS_UI_CANCEL, 0))
        open = 0;
    return open;
}

static int Journal(const IblisUi* ui)
{
    static const char* const entries[2][12] = {
        { "ash hound", "barrow king", "blind seer", "bone spider", "burning shade", "crypt keeper",
          "drowned archer", "ember scout", "glass serpent", "horned watcher", "iron wraith", "marsh fiend" },
        { "amber seal", "black candle", "blood locket", "broken crown", "cinder shard", "dawnstone",
          "ember blade", "hollow mask", "ivory idol", "moon clasp", "night bell", "thorn ring" }
    };
    static int tab, page, selected = -1;
    static char search[39];
    const char* matches[12];
    int count = 0;
    ui->Title("Field journal");
    for (int i = 0; i < 2; ++i)
    {
        if (ui->Tab(184 + i * 144, 48, i ? "Relics" : "Monsters", tab == i)) {
            tab = i;
            search[0] = 0;
            page = 0;
            selected = -1;
        }
    }
    ui->Label(40, 110, 120, "Find entry", 4);
    if (ui->Input(168, 106, search, sizeof(search), "Search...")) {
        page = 0;
        selected = -1;
    }
    if (ui->Button(472, 102, "Clear")) {
        search[0] = 0;
        page = 0;
        selected = -1;
    }
    for (int i = 0; i < 12; ++i)
        if (strstr(entries[tab][i], search))
            matches[count++] = entries[tab][i];
    if (count) {
        page = ui->Pager(128, 334, page, (count + 7) / 8);
        const int first = page * 8;
        const int visible = count - first < 8 ? count - first : 8;
        const int hit = ui->Grid(40, 160, 282, 2, matches + first, visible, selected - first);
        if (hit >= 0)
            selected = first + hit;
        ui->Label(40, 296, 560, selected < 0 ? "Choose an entry" : matches[selected], 4);
    } else {
        ui->Label(40, 160, 560, "No entries found. Clear the search to see all entries.", 0);
    }
    return !ui->Button(256, 409, "Close");
}

IBLIS_MOD_EXPORT int IblisModInit(const IblisEngine* engine)
{
    return engine->Register("ui.panel", "K", (void*)&Panel) && engine->Register("ui.screen", "L", (void*)&Journal)
        ? IBLIS_MOD_INTERFACE : 0;
}
