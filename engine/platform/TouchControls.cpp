// Iblis Engine: Viable Mobile ARPG Touch Controls for Android (and optional -touch testing on Linux).
//
// Covers all 4 pillars of Diablo II on phone screens (e.g. 20:9 high-DPI landscape):
//   1. Fights:
//      - Smart floating + anchored virtual thumbstick with 80% run ring and tap-through (quick taps on the left
//        side click the world instead of being swallowed by the stick).
//      - Large Attack medallion (LMB, hold-to-repeat) + 4 Quick Skill medallions in an ergonomic thumb arc with
//        Page I/II toggle (8 slots: F1-F8), hold-to-repeat casting, HOLD (Stand Still) toggle, and a paginated
//        8-slot Skill Assignment Sheet.
//      - 4 live Belt Potion flasks showing real potion colors (HP/MP/Rejuv/Stamina/Antidote/Thawing/Scroll/Empty)
//        and live stack counts.
//   2. NPC & World Interactions:
//      - Dynamic Contextual INTERACT medallion (TALK / USE / TAKE + target name + vector icon) whenever near an
//        NPC, Object (Stash, Waypoint, Chest, Shrine, Portal), or Ground Item — never accidentally swings at enemies.
//   3. Items (Ground Loot, Inventory, Stash, Cube, Shop, Trade, Mercenary):
//      - Auto-resets to TAP mode whenever a panel opens (never stuck in LOOK/USE).
//      - Top-right Panel Bar: TAP (LMB), USE (RMB), LOOK (hover-inspect with 52px upward finger-offset), SHIFT
//        modifier toggle (5x stats, move to belt, buy stack), CLOSE (ESC).
//      - In LOOK mode: Bottom-right Precision Action Dock (CLICK, USE, SHIFT+) clicks at the hovered cursor without
//        losing the tooltip, plus a Bottom-left Cell-Step D-Pad on grid panels for 1x1 rings/charms/shop items.
//      - Cursor-item banner when holding an item on cursor.
//   4. Menus (Skill Tree, Character, Quests, Mercenary, Automap, Escape, Main Menu):
//      - Level-up '+' badges on CHR and SKL pills when unspent points are available.
//      - Collapsible '...' drawer for QUEST (Q), MERC (O), RUN (R), SWAP (W) to keep the top bar uncluttered.
//      - KEYBOARD toggle on pre-game menus and in-game chat box.

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

template <typename T>
static inline T ClampVal(T v, T lo, T hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

extern "C" const char* IBLIS_CommandLine();
extern "C" void IBLIS_PadKey(int nVirtualKey, int bDown);
extern "C" void IBLIS_PadMouseButton(int bRight, int bDown);
#ifdef __ANDROID__
extern "C" SDL_Window* IblisWin_MainSdlWindow();
#endif

// Must match IblisPadButton in Gamepad.cpp
enum TouchPadButton : unsigned int
{
    TOUCH_PAD_A = 1u << 0,
    TOUCH_PAD_B = 1u << 1,
    TOUCH_PAD_X = 1u << 2,
    TOUCH_PAD_Y = 1u << 3,
    TOUCH_PAD_LB = 1u << 4,
    TOUCH_PAD_RB = 1u << 5,
    TOUCH_PAD_BACK = 1u << 6,
    TOUCH_PAD_START = 1u << 7,
    TOUCH_PAD_UP = 1u << 10,
    TOUCH_PAD_DOWN = 1u << 11,
    TOUCH_PAD_LEFT = 1u << 12,
    TOUCH_PAD_RIGHT = 1u << 13,
    TOUCH_PAD_LT = 1u << 14,
    TOUCH_PAD_RT = 1u << 15,
};

// Must match IBLIS_TOUCH_PANEL_* in Player.cpp
enum TouchPanelFlags : unsigned int
{
    TOUCH_PANEL_GRID        = 1u << 0,
    TOUCH_PANEL_NPC_MENU    = 1u << 1,
    TOUCH_PANEL_SKILL_TREE  = 1u << 2,
    TOUCH_PANEL_STAT_SCREEN = 1u << 3,
    TOUCH_PANEL_ESC_MENU    = 1u << 4,
    TOUCH_PANEL_CHAT_BOX    = 1u << 5,
    TOUCH_PANEL_CURSOR_ITEM = 1u << 6,
    TOUCH_PANEL_IN_TOWN     = 1u << 7,
    TOUCH_PANEL_NEW_STATS   = 1u << 8,
    TOUCH_PANEL_NEW_SKILLS  = 1u << 9,
};

// Must match IblisTouchSync in Player.cpp
struct IblisTouchSync
{
    int bPanelOpen;
    unsigned int nPanelFlags;
    int aHotkeySkills[8];
    int nLeftSkillId;
    int nRightSkillId;
    int aBeltType[4];
    int aBeltCount[4];
    int nInteractKind;
    char szInteractName[32];
    const int* pSkillIds;
    const char (*pSkillNames)[32];
    int nSkillCount;
    int nBindSlotOut;
    int nBindSkillIdOut;
    int bInteractOut;
    int bStandStillOut;
};

// Mouse action mode returned via *pOutMouseAction from IBLIS_TouchHandleEvent:
//   0 = left click, 1 = right click, 2 = hover-only, 3 = synthetic complete LMB tap-click
enum TouchMouseAction : int
{
    TOUCH_MOUSE_LEFT = 0,
    TOUCH_MOUSE_RIGHT = 1,
    TOUCH_MOUSE_HOVER = 2,
    TOUCH_MOUSE_TAP_CLICK = 3,
};

namespace
{
constexpr float kPi = 3.14159265f;
constexpr uint64_t kLongPressMs = 420;
constexpr uint64_t kTapThroughMaxMs = 260;
constexpr float kTapThroughMaxDist = 18.0f;
constexpr int kMaxLearntSkills = 64;

struct SkillEntry
{
    int nId;
    char szName[32];
};

enum class ButtonKind
{
    Attack,
    Interact,       // contextual TALK / USE / TAKE
    QuickSkill,     // index 0..3 -> F1..F4 (or F5..F8 on Page 2)
    SkillPage,      // toggle F1..F4 <-> F5..F8
    QuickBind,      // opens 8-slot Skill Assignment Sheet
    StandStill,     // HOLD (Shift-attack) toggle
    Potion,         // index 0..3 -> Belt 1..4
    UtilInv,
    UtilSkillTree,
    UtilChar,
    UtilMap,
    UtilAlt,
    UtilMore,
    UtilQuest,
    UtilMerc,
    UtilRunWalk,
    UtilSwap,
    UtilEsc,
    PanelModeTap,
    PanelModeUse,
    PanelModeLook,
    PanelShift,
    PanelActClick,      // LMB at current cursor (LOOK dock)
    PanelActUse,        // RMB at current cursor (LOOK dock)
    PanelActShiftClick, // Shift+LMB at current cursor (LOOK dock)
    CellUp,
    CellDown,
    CellLeft,
    CellRight,
    UtilKeyboard,
};

struct CircleBtn
{
    ButtonKind eKind;
    int nIndex;
    float cx, cy, r;
    const char* szLabel;
};

struct RectBtn
{
    ButtonKind eKind;
    int nIndex;
    SDL_FRect rect;
    const char* szLabel;
};

struct PickerItem
{
    int nSkillId;
    char szName[32];
    SDL_FRect rect;
};

struct TouchState
{
    std::mutex lock;
    int nEnabled = -1;

    float fScreenW = 1280.0f;
    float fScreenH = 720.0f;

    uint64_t nLastGameSyncMs = 0;
    bool bInGame = false;
    bool bPanelOpen = false;
    unsigned int nPanelFlags = 0;
    int aHotkeySkills[8] = { -1, -1, -1, -1, -1, -1, -1, -1 };
    int nLeftSkillId = -1;
    int nRightSkillId = -1;
    int aBeltType[4] = { 0, 0, 0, 0 };
    int aBeltCount[4] = { 0, 0, 0, 0 };
    int nInteractKind = 0;
    char szInteractName[32] = {};
    std::vector<SkillEntry> aLearntSkills;

    int nPendingBindSlot = -1;
    int nPendingBindSkillId = -1;
    bool bPendingInteract = false;

    // Virtual thumbstick + smart tap-through
    bool bStickActive = false;
    bool bStickPendingTap = false;
    SDL_FingerID nStickFinger = 0;
    uint64_t nStickDownMs = 0;
    float fStickOriginX = 0.0f, fStickOriginY = 0.0f;
    float fStickCurX = 0.0f, fStickCurY = 0.0f;
    float fStickRestX = 0.0f, fStickRestY = 0.0f;
    float fStickRadius = 110.0f;
    float fStickX = 0.0f, fStickY = 0.0f;

    struct HeldButton
    {
        SDL_FingerID nFinger;
        ButtonKind eKind;
        int nIndex;
        uint64_t nDownMs;
        bool bLongPressHandled;
    };
    std::vector<HeldButton> aHeld;

    bool bAltToggle = false;
    bool bSkillPage2 = false;
    bool bStandStill = false;
    bool bMoreOpen = false;
    bool bShiftToggle = false;
    int nPanelMouseMode = TOUCH_MOUSE_LEFT;   // 0=TAP, 1=USE(RMB), 2=LOOK(hover)
    unsigned int nPulseButtons = 0;

    // LOOK mode finger-offset reticle tracking
    bool bLookDragging = false;
    float fLookCursorX = 0.0f, fLookCursorY = 0.0f;

    // 8-slot paginated Skill Assignment Sheet
    bool bPickerOpen = false;
    int nPickerSlot = 0;       // 0..7
    int nPickerPage = 0;       // pagination page for learnt skills
    int nPickerTotalPages = 1;
    SDL_FRect aPickerTabs[4] = {};
    std::vector<PickerItem> aPickerItems;
    SDL_FRect tPickerPanel = {};
    SDL_FRect tPickerBarToggle = {};
    SDL_FRect tPickerPrev = {};
    SDL_FRect tPickerNext = {};
    SDL_FRect tPickerDone = {};
    SDL_FRect tPickerClear = {};

    // Direct touch -> mouse pass-through finger
    bool bMouseFingerActive = false;
    SDL_FingerID nMouseFinger = 0;
    int nMouseFingerAction = TOUCH_MOUSE_LEFT;

    std::vector<CircleBtn> aCircles;
    std::vector<RectBtn> aRects;
};

TouchState& State()
{
    static TouchState s;
    return s;
}

bool HasTouchFlag()
{
#ifdef __ANDROID__
    return true;
#else
    const char* sz = IBLIS_CommandLine();
    return sz && (std::strstr(sz, "-touch") != nullptr || std::strstr(sz, "/touch") != nullptr);
#endif
}

const char* SkillNameById(const TouchState& t, int nSkillId)
{
    if (nSkillId < 0)
        return nullptr;
    for (const auto& s : t.aLearntSkills)
        if (s.nId == nSkillId)
            return s.szName;
    return nullptr;
}

void SplitSkillLines(const char* szName, std::string& sLine1, std::string& sLine2)
{
    sLine1.clear();
    sLine2.clear();
    if (!szName || !*szName)
    {
        sLine1 = "+";
        return;
    }
    std::string s(szName);
    size_t sp = s.find(' ');
    if (sp != std::string::npos && sp + 1 < s.size())
    {
        sLine1 = s.substr(0, std::min<size_t>(sp, 7));
        sLine2 = s.substr(sp + 1, std::min<size_t>(s.size() - sp - 1, 7));
    }
    else if (s.size() <= 7)
    {
        sLine1 = s;
    }
    else
    {
        sLine1 = s.substr(0, 7);
    }
}

void SetShiftState(TouchState& t, bool bOn)
{
    if (t.bShiftToggle != bOn)
    {
        t.bShiftToggle = bOn;
        IBLIS_PadKey(0x10 /* VK_SHIFT */, bOn ? 1 : 0);
    }
}

void RebuildLayout(TouchState& t)
{
    t.aCircles.clear();
    t.aRects.clear();

    const float w = t.fScreenW;
    const float h = t.fScreenH;
    const float unit = std::min(w, h);
    const float safeX = ClampVal(w * 0.028f, 20.0f, 76.0f);
    const float safeTop = ClampVal(h * 0.024f, 14.0f, 34.0f);
    const float safeBot = ClampVal(h * 0.036f, 20.0f, 44.0f);

    t.fStickRadius = ClampVal(unit * 0.140f, 74.0f, 150.0f);
    t.fStickRestX = safeX + t.fStickRadius * 1.12f;
    t.fStickRestY = h - safeBot - t.fStickRadius * 1.05f;

    // Generous mobile-friendly top-right pill buttons
    const float pillH = ClampVal(unit * 0.068f, 42.0f, 74.0f);
    const float pillW = pillH * 1.42f;
    const float gap = pillH * 0.18f;
    float rx = w - safeX;

    auto AddPill = [&](ButtonKind k, const char* lbl, float widthMul = 1.0f) -> SDL_FRect {
        const float pw = pillW * widthMul;
        rx -= pw;
        SDL_FRect r = { rx, safeTop, pw, pillH };
        t.aRects.push_back({ k, 0, r, lbl });
        rx -= gap;
        return r;
    };

    if (!t.bInGame)
    {
#ifdef __ANDROID__
        AddPill(ButtonKind::UtilKeyboard, "KEYBOARD", 1.90f);
#endif
        return;
    }

    if (t.bPanelOpen)
    {
        // Panel open: clear top-right action bar
        AddPill(ButtonKind::UtilEsc, "CLOSE", 1.25f);
        AddPill(ButtonKind::PanelShift, "SHIFT", 1.15f);
        AddPill(ButtonKind::PanelModeLook, "LOOK", 1.15f);
        AddPill(ButtonKind::PanelModeUse, "USE", 1.08f);
        AddPill(ButtonKind::PanelModeTap, "TAP", 1.08f);
#ifdef __ANDROID__
        if (t.nPanelFlags & TOUCH_PANEL_CHAT_BOX)
            AddPill(ButtonKind::UtilKeyboard, "KEYB", 1.18f);
#endif

        // In LOOK (inspect) mode: Precision Action Dock on bottom-right + Cell-Step D-Pad on bottom-left (for grids)
        if (t.nPanelMouseMode == TOUCH_MOUSE_HOVER)
        {
            const float actR = ClampVal(unit * 0.088f, 48.0f, 94.0f);
            const float actX = w - safeX - actR * 1.10f;
            const float actY = h - safeBot - actR * 1.08f;
            t.aCircles.push_back({ ButtonKind::PanelActClick, 0, actX, actY, actR, "CLICK" });

            const float subR = actR * 0.74f;
            t.aCircles.push_back({ ButtonKind::PanelActUse, 0, actX - actR * 1.85f, actY + actR * 0.15f, subR, "USE" });
            t.aCircles.push_back({ ButtonKind::PanelActShiftClick, 0, actX - actR * 0.25f, actY - actR * 1.85f, subR, "SHIFT+" });

            if (t.nPanelFlags & TOUCH_PANEL_GRID)
            {
                const float dpBtn = ClampVal(unit * 0.080f, 44.0f, 82.0f);
                const float dpGap = dpBtn * 0.14f;
                const float dpCx = safeX + dpBtn * 1.65f;
                const float dpCy = h - safeBot - dpBtn * 1.60f;
                t.aRects.push_back({ ButtonKind::CellUp,    0, { dpCx - dpBtn * 0.5f, dpCy - dpBtn * 1.5f - dpGap, dpBtn, dpBtn }, "^" });
                t.aRects.push_back({ ButtonKind::CellDown,  0, { dpCx - dpBtn * 0.5f, dpCy + dpBtn * 0.5f + dpGap, dpBtn, dpBtn }, "v" });
                t.aRects.push_back({ ButtonKind::CellLeft,  0, { dpCx - dpBtn * 1.5f - dpGap, dpCy - dpBtn * 0.5f, dpBtn, dpBtn }, "<" });
                t.aRects.push_back({ ButtonKind::CellRight, 0, { dpCx + dpBtn * 0.5f + dpGap, dpCy - dpBtn * 0.5f, dpBtn, dpBtn }, ">" });
            }
        }
        return;
    }

    // In-game top-right utility bar
    AddPill(ButtonKind::UtilEsc, "MENU", 1.12f);
    SDL_FRect rMore = AddPill(ButtonKind::UtilMore, "...", 0.82f);
    AddPill(ButtonKind::UtilInv, "INV", 0.98f);
    AddPill(ButtonKind::UtilSkillTree, "SKL", 0.98f);
    AddPill(ButtonKind::UtilChar, "CHR", 0.98f);
    AddPill(ButtonKind::UtilMap, "MAP", 0.98f);
    AddPill(ButtonKind::UtilAlt, "LOOT", 1.08f);

    if (t.bMoreOpen)
    {
        const float dw = pillW * 1.32f;
        const float dh = pillH * 0.94f;
        const float dx = std::min(w - safeX - dw, rMore.x + rMore.w - dw);
        float dy = rMore.y + rMore.h + gap;
        auto AddDrop = [&](ButtonKind k, const char* lbl) {
            t.aRects.push_back({ k, 0, { dx, dy, dw, dh }, lbl });
            dy += dh + gap * 0.8f;
        };
        AddDrop(ButtonKind::UtilQuest, "QUEST");
        AddDrop(ButtonKind::UtilMerc, "MERC");
        AddDrop(ButtonKind::UtilRunWalk, "RUN");
        AddDrop(ButtonKind::UtilSwap, "SWAP");
    }

    // Right-side ARPG combat cluster
    const float atkR = ClampVal(unit * 0.106f, 56.0f, 114.0f);
    const float atkX = w - safeX - atkR * 1.10f;
    const float atkY = h - safeBot - atkR * 1.06f;
    t.aCircles.push_back({ ButtonKind::Attack, 0, atkX, atkY, atkR, "ATK" });

    // 4 Quick Skill medallions in a thumb-swept arc around Attack (F1..F4 or F5..F8)
    const float qR = atkR * 0.63f;
    const float arcR = atkR + qR * 1.30f;
    const float aAngles[4] = { 176.0f, 208.0f, 240.0f, 272.0f };
    static const char* kQuickP1[4] = { "F1", "F2", "F3", "F4" };
    static const char* kQuickP2[4] = { "F5", "F6", "F7", "F8" };
    for (int i = 0; i < 4; ++i)
    {
        const float rad = aAngles[i] * kPi / 180.0f;
        const float qx = atkX + std::cos(rad) * arcR;
        const float qy = atkY + std::sin(rad) * arcR;
        t.aCircles.push_back({ ButtonKind::QuickSkill, i, qx, qy, qR, t.bSkillPage2 ? kQuickP2[i] : kQuickP1[i] });
    }

    // Satellite combat buttons along the outer edge of the skill arc: Page (I/II), SET, HOLD
    const float satR = qR * 0.56f;
    const float satArc = arcR + qR * 1.15f + satR * 0.55f;
    auto AddSat = [&](ButtonKind k, float deg, const char* lbl) {
        const float rad = deg * kPi / 180.0f;
        t.aCircles.push_back({ k, 0, atkX + std::cos(rad) * satArc, atkY + std::sin(rad) * satArc, satR, lbl });
    };
    AddSat(ButtonKind::SkillPage, 254.0f, t.bSkillPage2 ? "II" : "I");
    AddSat(ButtonKind::QuickBind, 224.0f, "SET");
    AddSat(ButtonKind::StandStill, 194.0f, "HOLD");

    // Dynamic Contextual INTERACT medallion when near an NPC, Object (Stash/WP/Chest/Portal), or Ground Item
    if (t.nInteractKind > 0)
    {
        const float intR = atkR * 0.72f;
        const float intX = atkX - arcR * 1.12f;
        const float intY = atkY - atkR * 1.18f;
        const char* lbl = (t.nInteractKind == 1) ? "TALK" : (t.nInteractKind == 2) ? "USE" : "TAKE";
        t.aCircles.push_back({ ButtonKind::Interact, 0, intX, intY, intR, lbl });
    }

    // 4 Live Belt Potion flasks along the bottom, left of the skill arc
    const float potR = ClampVal(unit * 0.050f, 29.0f, 54.0f);
    const float potGap = potR * 2.26f;
    const float potY = h - safeBot - potR * 1.04f;
    const float rightEdgeOfPots = atkX - arcR - qR * 1.12f - potR * 0.55f;
    const float potStartX = std::max(w * 0.34f, rightEdgeOfPots - potGap * 3.0f);
    static const char* kPotLabels[4] = { "1", "2", "3", "4" };
    for (int i = 0; i < 4; ++i)
        t.aCircles.push_back({ ButtonKind::Potion, i, potStartX + i * potGap, potY, potR, kPotLabels[i] });
}

void RebuildPicker(TouchState& t)
{
    t.aPickerItems.clear();
    const float w = t.fScreenW;
    const float h = t.fScreenH;
    const float pw = std::min(w * 0.84f, 1220.0f);
    const float ph = std::min(h * 0.84f, 780.0f);
    t.tPickerPanel = { (w - pw) * 0.5f, (h - ph) * 0.5f, pw, ph };

    const float pad = ClampVal(ph * 0.030f, 14.0f, 26.0f);
    const float headerH = ClampVal(ph * 0.095f, 46.0f, 66.0f);
    const float tabH = ClampVal(ph * 0.098f, 46.0f, 66.0f);
    const float footerH = ClampVal(ph * 0.112f, 54.0f, 74.0f);

    // Bar toggle button (F1-F4 vs F5-F8) in top-right of modal header
    const float barBtnW = ClampVal(pw * 0.19f, 130.0f, 210.0f);
    const float barBtnH = headerH - 12.0f;
    t.tPickerBarToggle = { t.tPickerPanel.x + pw - pad - barBtnW, t.tPickerPanel.y + 6.0f, barBtnW, barBtnH };

    // 4 Slot Tabs for the active bar (F1..F4 or F5..F8)
    const float tabGap = 10.0f;
    const float tabW = (pw - pad * 2.0f - tabGap * 3.0f) / 4.0f;
    const float tabY = t.tPickerPanel.y + headerH;
    for (int i = 0; i < 4; ++i)
        t.aPickerTabs[i] = { t.tPickerPanel.x + pad + i * (tabW + tabGap), tabY, tabW, tabH };

    // Footer buttons: CLEAR, PREV, NEXT, DONE
    const float btnH = footerH - 12.0f;
    const float btnY = t.tPickerPanel.y + ph - footerH + 4.0f;
    const float btnW = ClampVal(pw * 0.20f, 128.0f, 210.0f);
    const float navW = ClampVal(pw * 0.13f, 92.0f, 140.0f);
    t.tPickerClear = { t.tPickerPanel.x + pad, btnY, btnW, btnH };
    t.tPickerDone = { t.tPickerPanel.x + pw - btnW - pad, btnY, btnW, btnH };
    const float midX = t.tPickerPanel.x + pw * 0.5f;
    t.tPickerPrev = { midX - navW - 8.0f, btnY, navW, btnH };
    t.tPickerNext = { midX + 8.0f, btnY, navW, btnH };

    // Paginated skill grid
    const int cols = 3;
    const float gridX = t.tPickerPanel.x + pad;
    const float gridY = tabY + tabH + pad * 0.65f;
    const float gridW = pw - pad * 2.0f;
    const float gridH = (btnY - pad * 0.55f) - gridY;
    const float cellGap = 10.0f;
    const float cellW = (gridW - cellGap * (cols - 1)) / cols;
    const float cellH = ClampVal(gridH / 5.0f - cellGap, 46.0f, 74.0f);

    int rows = std::max(1, static_cast<int>((gridH + cellGap) / (cellH + cellGap)));
    int perPage = std::max(1, cols * rows);
    int total = static_cast<int>(t.aLearntSkills.size());
    t.nPickerTotalPages = std::max(1, (total + perPage - 1) / perPage);
    t.nPickerPage = ClampVal(t.nPickerPage, 0, t.nPickerTotalPages - 1);

    int startIdx = t.nPickerPage * perPage;
    int endIdx = std::min(total, startIdx + perPage);
    for (int idx = startIdx; idx < endIdx; ++idx)
    {
        int i = idx - startIdx;
        int r = i / cols;
        int c = i % cols;
        PickerItem item = {};
        item.nSkillId = t.aLearntSkills[idx].nId;
        std::strncpy(item.szName, t.aLearntSkills[idx].szName, sizeof(item.szName) - 1);
        item.rect = { gridX + c * (cellW + cellGap), gridY + r * (cellH + cellGap), cellW, cellH };
        t.aPickerItems.push_back(item);
    }
}

bool PointInRect(float x, float y, const SDL_FRect& r)
{
    return x >= r.x && x <= r.x + r.w && y >= r.y && y <= r.y + r.h;
}

bool PointInCircle(float x, float y, float cx, float cy, float r)
{
    const float dx = x - cx;
    const float dy = y - cy;
    return dx * dx + dy * dy <= r * r;
}

unsigned int ButtonToPadBit(ButtonKind k, int idx)
{
    switch (k)
    {
    case ButtonKind::Attack: return TOUCH_PAD_A;
    case ButtonKind::QuickSkill:
        switch (idx)
        {
        case 0: return TOUCH_PAD_X;
        case 1: return TOUCH_PAD_Y;
        case 2: return TOUCH_PAD_LB;
        case 3: return TOUCH_PAD_RB;
        default: return 0;
        }
    case ButtonKind::Potion:
        switch (idx)
        {
        case 0: return TOUCH_PAD_UP;
        case 1: return TOUCH_PAD_RIGHT;
        case 2: return TOUCH_PAD_DOWN;
        case 3: return TOUCH_PAD_LEFT;
        default: return 0;
        }
    case ButtonKind::CellUp:    return TOUCH_PAD_UP;
    case ButtonKind::CellDown:  return TOUCH_PAD_DOWN;
    case ButtonKind::CellLeft:  return TOUCH_PAD_LEFT;
    case ButtonKind::CellRight: return TOUCH_PAD_RIGHT;
    case ButtonKind::UtilInv:   return TOUCH_PAD_BACK;
    case ButtonKind::UtilEsc:   return TOUCH_PAD_START;
    default: return 0;
    }
}

void DrawFilledCircle(SDL_Renderer* pR, float cx, float cy, float r, SDL_FColor col, int segs = 36)
{
    std::vector<SDL_Vertex> verts(segs + 1);
    std::vector<int> indices(segs * 3);
    verts[0].position = { cx, cy };
    verts[0].color = col;
    for (int i = 0; i < segs; ++i)
    {
        float a = (2.0f * kPi * i) / segs;
        verts[i + 1].position = { cx + std::cos(a) * r, cy + std::sin(a) * r };
        verts[i + 1].color = col;
        indices[i * 3 + 0] = 0;
        indices[i * 3 + 1] = i + 1;
        indices[i * 3 + 2] = (i + 1) % segs + 1;
    }
    SDL_RenderGeometry(pR, nullptr, verts.data(), static_cast<int>(verts.size()), indices.data(), static_cast<int>(indices.size()));
}

void DrawCircleRing(SDL_Renderer* pR, float cx, float cy, float rOuter, float thickness, SDL_FColor col, int segs = 40)
{
    const float rInner = std::max(1.0f, rOuter - thickness);
    std::vector<SDL_Vertex> verts(segs * 2);
    std::vector<int> indices(segs * 6);
    for (int i = 0; i < segs; ++i)
    {
        float a = (2.0f * kPi * i) / segs;
        float ca = std::cos(a), sa = std::sin(a);
        verts[i * 2 + 0].position = { cx + ca * rInner, cy + sa * rInner };
        verts[i * 2 + 0].color = col;
        verts[i * 2 + 1].position = { cx + ca * rOuter, cy + sa * rOuter };
        verts[i * 2 + 1].color = col;
        int n = (i + 1) % segs;
        indices[i * 6 + 0] = i * 2 + 0;
        indices[i * 6 + 1] = i * 2 + 1;
        indices[i * 6 + 2] = n * 2 + 1;
        indices[i * 6 + 3] = i * 2 + 0;
        indices[i * 6 + 4] = n * 2 + 1;
        indices[i * 6 + 5] = n * 2 + 0;
    }
    SDL_RenderGeometry(pR, nullptr, verts.data(), static_cast<int>(verts.size()), indices.data(), static_cast<int>(indices.size()));
}

void DrawTri(SDL_Renderer* pR, float x1, float y1, float x2, float y2, float x3, float y3, SDL_FColor col)
{
    SDL_Vertex v[3] = {};
    v[0].position = { x1, y1 }; v[0].color = col;
    v[1].position = { x2, y2 }; v[1].color = col;
    v[2].position = { x3, y3 }; v[2].color = col;
    int idx[3] = { 0, 1, 2 };
    SDL_RenderGeometry(pR, nullptr, v, 3, idx, 3);
}

void DrawQuad(SDL_Renderer* pR, float x1, float y1, float x2, float y2, float x3, float y3, float x4, float y4, SDL_FColor col)
{
    SDL_Vertex v[4] = {};
    v[0].position = { x1, y1 }; v[0].color = col;
    v[1].position = { x2, y2 }; v[1].color = col;
    v[2].position = { x3, y3 }; v[2].color = col;
    v[3].position = { x4, y4 }; v[3].color = col;
    int idx[6] = { 0, 1, 2, 0, 2, 3 };
    SDL_RenderGeometry(pR, nullptr, v, 4, idx, 6);
}

void DrawSwordIcon(SDL_Renderer* pR, float cx, float cy, float s, SDL_FColor blade, SDL_FColor hilt)
{
    const float b1x = cx - s * 0.20f, b1y = cy + s * 0.20f;
    const float b2x = cx + s * 0.42f, b2y = cy - s * 0.42f;
    const float w = s * 0.11f;
    DrawQuad(pR, b1x - w, b1y - w, b2x - w * 0.6f, b2y - w * 0.6f, b2x + w * 0.6f, b2y + w * 0.6f, b1x + w, b1y + w, blade);
    DrawTri(pR, b2x - w * 0.6f, b2y - w * 0.6f, cx + s * 0.56f, cy - s * 0.56f, b2x + w * 0.6f, b2y + w * 0.6f, blade);
    const float gx = cx - s * 0.22f, gy = cy + s * 0.22f;
    const float gw = s * 0.26f, gt = s * 0.06f;
    DrawQuad(pR, gx - gw - gt, gy - gw + gt, gx + gw - gt, gy + gw + gt, gx + gw + gt, gy + gw - gt, gx - gw + gt, gy - gw - gt, hilt);
    const float hx = cx - s * 0.46f, hy = cy + s * 0.46f;
    const float hw = s * 0.06f;
    DrawQuad(pR, gx - hw, gy - hw, hx - hw, hy - hw, hx + hw, hy + hw, gx + hw, gy + hw, hilt);
    DrawFilledCircle(pR, hx, hy, s * 0.10f, hilt, 12);
}

void DrawInteractIcon(SDL_Renderer* pR, float cx, float cy, float s, int nKind)
{
    SDL_FColor fg = { 0.98f, 0.94f, 0.82f, 0.95f };
    if (nKind == 1)
    {
        // Speech bubble for NPC
        DrawQuad(pR, cx - s * 0.38f, cy - s * 0.28f, cx + s * 0.38f, cy - s * 0.28f,
                 cx + s * 0.38f, cy + s * 0.14f, cx - s * 0.38f, cy + s * 0.14f, fg);
        DrawTri(pR, cx - s * 0.18f, cy + s * 0.12f, cx + s * 0.04f, cy + s * 0.12f, cx - s * 0.26f, cy + s * 0.36f, fg);
    }
    else if (nKind == 2)
    {
        // Chest / Portal / Object diamond with inner core
        DrawTri(pR, cx, cy - s * 0.38f, cx - s * 0.34f, cy, cx + s * 0.34f, cy, fg);
        DrawTri(pR, cx, cy + s * 0.38f, cx - s * 0.34f, cy, cx + s * 0.34f, cy, fg);
        DrawFilledCircle(pR, cx, cy, s * 0.13f, { 0.12f, 0.42f, 0.32f, 0.95f }, 12);
    }
    else
    {
        // Gem / Loot facet for Ground Item
        SDL_FColor gem = { 0.98f, 0.84f, 0.36f, 0.96f };
        DrawQuad(pR, cx - s * 0.24f, cy - s * 0.32f, cx + s * 0.24f, cy - s * 0.32f,
                 cx + s * 0.38f, cy - s * 0.04f, cx - s * 0.38f, cy - s * 0.04f, gem);
        DrawTri(pR, cx - s * 0.38f, cy - s * 0.04f, cx + s * 0.38f, cy - s * 0.04f, cx, cy + s * 0.38f, { 0.86f, 0.62f, 0.18f, 0.96f });
    }
}

void DrawFlaskIcon(SDL_Renderer* pR, float cx, float cy, float s, SDL_FColor liquid, bool bEmpty)
{
    DrawFilledCircle(pR, cx, cy + s * 0.14f, s * 0.36f, liquid, 20);
    DrawCircleRing(pR, cx, cy + s * 0.14f, s * 0.38f, 2.0f,
                   bEmpty ? SDL_FColor{ 0.45f, 0.42f, 0.36f, 0.55f } : SDL_FColor{ 0.90f, 0.84f, 0.70f, 0.85f }, 20);
    SDL_FColor glass = bEmpty ? SDL_FColor{ 0.45f, 0.42f, 0.36f, 0.50f } : SDL_FColor{ 0.85f, 0.80f, 0.68f, 0.85f };
    DrawQuad(pR, cx - s * 0.12f, cy - s * 0.42f, cx + s * 0.12f, cy - s * 0.42f,
             cx + s * 0.14f, cy - s * 0.14f, cx - s * 0.14f, cy - s * 0.14f, glass);
    DrawQuad(pR, cx - s * 0.18f, cy - s * 0.46f, cx + s * 0.18f, cy - s * 0.46f,
             cx + s * 0.18f, cy - s * 0.36f, cx - s * 0.18f, cy - s * 0.36f,
             bEmpty ? SDL_FColor{ 0.52f, 0.46f, 0.34f, 0.55f } : SDL_FColor{ 0.95f, 0.82f, 0.48f, 0.95f });
}

void DrawCenteredText(SDL_Renderer* pR, float cx, float cy, const char* szText, float fScale, Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
    if (!szText || !*szText)
        return;
    const size_t len = std::strlen(szText);
    const float charW = 8.0f * fScale;
    const float charH = 8.0f * fScale;
    const float x = (cx - (len * charW) * 0.5f) / fScale;
    const float y = (cy - charH * 0.5f) / fScale;
    SDL_SetRenderScale(pR, fScale, fScale);
    SDL_SetRenderDrawColor(pR, 0, 0, 0, static_cast<Uint8>(a * 0.9f));
    SDL_RenderDebugText(pR, x + 1.0f, y + 1.0f, szText);
    SDL_SetRenderDrawColor(pR, r, g, b, a);
    SDL_RenderDebugText(pR, x, y, szText);
    SDL_SetRenderScale(pR, 1.0f, 1.0f);
}

bool IsButtonHeld(const TouchState& t, ButtonKind k, int idx)
{
    for (const auto& h : t.aHeld)
        if (h.eKind == k && h.nIndex == idx)
            return true;
    return false;
}

SDL_FColor BeltLiquidColor(int nType)
{
    switch (nType)
    {
    case 1: return { 0.86f, 0.14f, 0.14f, 0.90f }; // Health
    case 2: return { 0.16f, 0.38f, 0.92f, 0.90f }; // Mana
    case 3: return { 0.68f, 0.22f, 0.84f, 0.90f }; // Rejuv
    case 4: return { 0.88f, 0.72f, 0.20f, 0.88f }; // Stamina
    case 5: return { 0.22f, 0.78f, 0.32f, 0.88f }; // Antidote
    case 6: return { 0.28f, 0.78f, 0.88f, 0.88f }; // Thawing
    case 7: return { 0.86f, 0.78f, 0.56f, 0.88f }; // Scroll
    case 8: return { 0.65f, 0.58f, 0.45f, 0.85f }; // Other
    default: return { 0.14f, 0.12f, 0.10f, 0.45f }; // Empty
    }
}
} // namespace

extern "C" int IBLIS_TouchEnabled()
{
    TouchState& t = State();
    if (t.nEnabled < 0)
        t.nEnabled = HasTouchFlag() ? 1 : 0;
    return t.nEnabled;
}

extern "C" void IBLIS_TouchSyncGameState(IblisTouchSync* pSync)
{
    if (!pSync)
        return;
    TouchState& t = State();
    std::lock_guard<std::mutex> guard(t.lock);

    const bool bWasPanelOpen = t.bPanelOpen;
    t.nLastGameSyncMs = SDL_GetTicks();
    t.bInGame = true;
    t.bPanelOpen = pSync->bPanelOpen != 0;
    t.nPanelFlags = pSync->nPanelFlags;

    // Auto-reset panel mode to TAP whenever a panel opens (never stay stuck in LOOK or USE!)
    if (t.bPanelOpen && !bWasPanelOpen)
    {
        t.nPanelMouseMode = TOUCH_MOUSE_LEFT;
        t.bMoreOpen = false;
        t.bLookDragging = false;
        SetShiftState(t, false);
    }
    else if (!t.bPanelOpen && bWasPanelOpen)
    {
        t.bLookDragging = false;
        SetShiftState(t, false);
    }

    for (int i = 0; i < 8; ++i)
        t.aHotkeySkills[i] = pSync->aHotkeySkills[i];
    t.nLeftSkillId = pSync->nLeftSkillId;
    t.nRightSkillId = pSync->nRightSkillId;
    for (int i = 0; i < 4; ++i)
    {
        t.aBeltType[i] = pSync->aBeltType[i];
        t.aBeltCount[i] = pSync->aBeltCount[i];
    }
    t.nInteractKind = pSync->nInteractKind;
    std::strncpy(t.szInteractName, pSync->szInteractName, sizeof(t.szInteractName) - 1);
    t.szInteractName[sizeof(t.szInteractName) - 1] = '\0';

    if (pSync->pSkillIds && pSync->pSkillNames && pSync->nSkillCount >= 0)
    {
        int n = std::min(pSync->nSkillCount, kMaxLearntSkills);
        t.aLearntSkills.resize(n);
        for (int i = 0; i < n; ++i)
        {
            t.aLearntSkills[i].nId = pSync->pSkillIds[i];
            std::strncpy(t.aLearntSkills[i].szName, pSync->pSkillNames[i], 31);
            t.aLearntSkills[i].szName[31] = '\0';
        }
    }

    pSync->nBindSlotOut = t.nPendingBindSlot;
    pSync->nBindSkillIdOut = t.nPendingBindSkillId;
    t.nPendingBindSlot = -1;
    t.nPendingBindSkillId = -1;

    pSync->bInteractOut = t.bPendingInteract ? 1 : 0;
    t.bPendingInteract = false;

    pSync->bStandStillOut = t.bStandStill ? 1 : 0;
}

extern "C" int IBLIS_TouchPollPad(float* pLeftX, float* pLeftY, unsigned int* pButtons)
{
    if (!IBLIS_TouchEnabled())
        return 0;
    TouchState& t = State();
    std::lock_guard<std::mutex> guard(t.lock);

    const uint64_t now = SDL_GetTicks();
    if (t.bInGame && now - t.nLastGameSyncMs > 300)
    {
        t.bInGame = false;
        t.bPanelOpen = false;
        t.bPickerOpen = false;
        t.bMoreOpen = false;
        t.bStickActive = false;
        t.bStickPendingTap = false;
        t.bLookDragging = false;
        t.fStickX = t.fStickY = 0.0f;
        t.aHeld.clear();
        SetShiftState(t, false);
    }

    if (t.bInGame && !t.bPanelOpen && !t.bPickerOpen)
    {
        for (auto& h : t.aHeld)
        {
            if (h.eKind == ButtonKind::QuickSkill && !h.bLongPressHandled && now - h.nDownMs >= kLongPressMs)
            {
                h.bLongPressHandled = true;
                t.bPickerOpen = true;
                t.nPickerSlot = h.nIndex + (t.bSkillPage2 ? 4 : 0);
                t.nPickerPage = 0;
                RebuildPicker(t);
            }
        }
    }

    unsigned int bits = t.nPulseButtons;
    t.nPulseButtons = 0;

    if (t.bAltToggle)
        bits |= TOUCH_PAD_LT;
    if (t.bSkillPage2)
        bits |= TOUCH_PAD_RT;

    for (const auto& h : t.aHeld)
    {
        if (h.eKind == ButtonKind::QuickSkill && h.bLongPressHandled)
            continue;
        bits |= ButtonToPadBit(h.eKind, h.nIndex);
    }

    if (pLeftX && pLeftY)
    {
        if (t.bStickActive && !t.bStickPendingTap && !t.bPickerOpen && !t.bPanelOpen)
        {
            *pLeftX = t.fStickX;
            *pLeftY = t.fStickY;
        }
    }
    if (pButtons)
        *pButtons |= bits;
    return 1;
}

// Returns 1 if consumed by virtual controls; 0 to pass through as mouse action.
extern "C" int IBLIS_TouchHandleEvent(const SDL_Event* pEvent, int* pOutMouseX, int* pOutMouseY, int* pOutMouseAction)
{
    if (!IBLIS_TouchEnabled() || !pEvent)
        return 0;
    if (pEvent->type != SDL_EVENT_FINGER_DOWN && pEvent->type != SDL_EVENT_FINGER_MOTION && pEvent->type != SDL_EVENT_FINGER_UP)
        return 0;

    TouchState& t = State();
    std::lock_guard<std::mutex> guard(t.lock);

    const float x = pEvent->tfinger.x * t.fScreenW;
    const float y = pEvent->tfinger.y * t.fScreenH;
    const SDL_FingerID fid = pEvent->tfinger.fingerID;

    if (pOutMouseX) *pOutMouseX = static_cast<int>(x);
    if (pOutMouseY) *pOutMouseY = static_cast<int>(y);
    if (pOutMouseAction) *pOutMouseAction = (t.bInGame && t.bPanelOpen) ? t.nPanelMouseMode : TOUCH_MOUSE_LEFT;

    RebuildLayout(t);

    // 1. 8-Slot Paginated Skill Assignment Sheet modal
    if (t.bPickerOpen)
    {
        RebuildPicker(t);
        if (pEvent->type == SDL_EVENT_FINGER_UP)
        {
            t.aHeld.erase(std::remove_if(t.aHeld.begin(), t.aHeld.end(), [fid](const auto& h) { return h.nFinger == fid; }), t.aHeld.end());
            if (PointInRect(x, y, t.tPickerDone) || !PointInRect(x, y, t.tPickerPanel))
            {
                t.bPickerOpen = false;
                return 1;
            }
            if (PointInRect(x, y, t.tPickerBarToggle))
            {
                t.nPickerSlot = (t.nPickerSlot < 4) ? (t.nPickerSlot + 4) : (t.nPickerSlot - 4);
                return 1;
            }
            if (t.nPickerTotalPages > 1 && PointInRect(x, y, t.tPickerPrev))
            {
                t.nPickerPage = (t.nPickerPage - 1 + t.nPickerTotalPages) % t.nPickerTotalPages;
                RebuildPicker(t);
                return 1;
            }
            if (t.nPickerTotalPages > 1 && PointInRect(x, y, t.tPickerNext))
            {
                t.nPickerPage = (t.nPickerPage + 1) % t.nPickerTotalPages;
                RebuildPicker(t);
                return 1;
            }
            if (PointInRect(x, y, t.tPickerClear))
            {
                t.nPendingBindSlot = t.nPickerSlot;
                t.nPendingBindSkillId = -1;
                t.aHotkeySkills[t.nPickerSlot] = -1;
                return 1;
            }
            const int barOffset = (t.nPickerSlot >= 4) ? 4 : 0;
            for (int i = 0; i < 4; ++i)
            {
                if (PointInRect(x, y, t.aPickerTabs[i]))
                {
                    t.nPickerSlot = barOffset + i;
                    return 1;
                }
            }
            for (const auto& item : t.aPickerItems)
            {
                if (PointInRect(x, y, item.rect))
                {
                    t.nPendingBindSlot = t.nPickerSlot;
                    t.nPendingBindSkillId = item.nSkillId;
                    t.aHotkeySkills[t.nPickerSlot] = item.nSkillId;
                    return 1;
                }
            }
        }
        return 1;
    }

    // 2. Active thumbstick tracking (with smart tap-through on quick taps outside resting ring)
    if (t.bStickActive && t.nStickFinger == fid)
    {
        if (pEvent->type == SDL_EVENT_FINGER_UP)
        {
            const bool bWasTap = t.bStickPendingTap && (SDL_GetTicks() - t.nStickDownMs <= kTapThroughMaxMs);
            t.bStickActive = false;
            t.bStickPendingTap = false;
            t.fStickX = t.fStickY = 0.0f;
            if (bWasTap)
            {
                if (pOutMouseX) *pOutMouseX = static_cast<int>(x);
                if (pOutMouseY) *pOutMouseY = static_cast<int>(y);
                if (pOutMouseAction) *pOutMouseAction = TOUCH_MOUSE_TAP_CLICK;
                return 0;
            }
            return 1;
        }
        float dx = x - t.fStickOriginX;
        float dy = y - t.fStickOriginY;
        float dist = std::sqrt(dx * dx + dy * dy);
        if (t.bStickPendingTap)
        {
            if (dist < kTapThroughMaxDist)
                return 1;
            t.bStickPendingTap = false;
        }
        if (dist > t.fStickRadius)
        {
            dx = dx / dist * t.fStickRadius;
            dy = dy / dist * t.fStickRadius;
            dist = t.fStickRadius;
        }
        t.fStickCurX = t.fStickOriginX + dx;
        t.fStickCurY = t.fStickOriginY + dy;
        const float norm = dist / t.fStickRadius;
        const float dead = 0.14f;
        if (norm <= dead)
        {
            t.fStickX = t.fStickY = 0.0f;
        }
        else
        {
            const float scaled = std::min(1.0f, (norm - dead) / (1.0f - dead));
            t.fStickX = (dx / dist) * scaled;
            t.fStickY = (dy / dist) * scaled;
        }
        return 1;
    }

    // 3. Active held button tracking
    for (size_t i = 0; i < t.aHeld.size(); ++i)
    {
        if (t.aHeld[i].nFinger == fid)
        {
            if (pEvent->type == SDL_EVENT_FINGER_UP)
            {
                const auto h = t.aHeld[i];
                t.aHeld.erase(t.aHeld.begin() + static_cast<ptrdiff_t>(i));
                if (h.eKind == ButtonKind::QuickBind)
                {
                    t.bPickerOpen = true;
                    t.nPickerSlot = t.bSkillPage2 ? 4 : 0;
                    t.nPickerPage = 0;
                    RebuildPicker(t);
                }
                else if (h.eKind == ButtonKind::QuickSkill && !h.bLongPressHandled)
                {
                    const int slot = h.nIndex + (t.bSkillPage2 ? 4 : 0);
                    if (t.aHotkeySkills[slot] < 0)
                    {
                        t.bPickerOpen = true;
                        t.nPickerSlot = slot;
                        t.nPickerPage = 0;
                        RebuildPicker(t);
                    }
                }
            }
            return 1;
        }
    }

    // 4. Direct mouse pass-through finger tracking
    if (t.bMouseFingerActive && t.nMouseFinger == fid)
    {
        int nAct = t.nMouseFingerAction;
        if (nAct == TOUCH_MOUSE_HOVER)
        {
            // Finger-offset hover cursor in LOOK mode so your fingertip never hides small items/tooltips
            const float fOffset = ClampVal(t.fScreenH * 0.055f, 36.0f, 64.0f);
            const float cy = std::max(8.0f, y - fOffset);
            t.fLookCursorX = x;
            t.fLookCursorY = cy;
            t.bLookDragging = (pEvent->type != SDL_EVENT_FINGER_UP);
            if (pOutMouseX) *pOutMouseX = static_cast<int>(x);
            if (pOutMouseY) *pOutMouseY = static_cast<int>(cy);
        }
        if (pOutMouseAction) *pOutMouseAction = nAct;
        if (pEvent->type == SDL_EVENT_FINGER_UP)
            t.bMouseFingerActive = false;
        return 0;
    }

    // 5. New finger down: hit-test pills, circular buttons, then left thumbstick zone
    if (pEvent->type == SDL_EVENT_FINGER_DOWN)
    {
        for (const auto& r : t.aRects)
        {
            if (PointInRect(x, y, r.rect))
            {
                switch (r.eKind)
                {
                case ButtonKind::UtilAlt:
                    t.bAltToggle = !t.bAltToggle;
                    break;
                case ButtonKind::UtilMore:
                    t.bMoreOpen = !t.bMoreOpen;
                    break;
                case ButtonKind::UtilQuest:
                    t.bMoreOpen = false;
                    IBLIS_PadKey('Q', 1); IBLIS_PadKey('Q', 0);
                    break;
                case ButtonKind::UtilMerc:
                    t.bMoreOpen = false;
                    IBLIS_PadKey('O', 1); IBLIS_PadKey('O', 0);
                    break;
                case ButtonKind::UtilRunWalk:
                    t.bMoreOpen = false;
                    IBLIS_PadKey('R', 1); IBLIS_PadKey('R', 0);
                    break;
                case ButtonKind::UtilSwap:
                    t.bMoreOpen = false;
                    IBLIS_PadKey('W', 1); IBLIS_PadKey('W', 0);
                    break;
                case ButtonKind::PanelModeTap:
                    t.nPanelMouseMode = TOUCH_MOUSE_LEFT;
                    t.bLookDragging = false;
                    break;
                case ButtonKind::PanelModeUse:
                    t.nPanelMouseMode = TOUCH_MOUSE_RIGHT;
                    t.bLookDragging = false;
                    break;
                case ButtonKind::PanelModeLook:
                    t.nPanelMouseMode = TOUCH_MOUSE_HOVER;
                    break;
                case ButtonKind::PanelShift:
                    SetShiftState(t, !t.bShiftToggle);
                    break;
                case ButtonKind::UtilSkillTree:
                    t.bMoreOpen = false;
                    IBLIS_PadKey('T', 1); IBLIS_PadKey('T', 0);
                    break;
                case ButtonKind::UtilChar:
                    t.bMoreOpen = false;
                    IBLIS_PadKey('C', 1); IBLIS_PadKey('C', 0);
                    break;
                case ButtonKind::UtilMap:
                    t.bMoreOpen = false;
                    IBLIS_PadKey(0x09 /* VK_TAB */, 1); IBLIS_PadKey(0x09 /* VK_TAB */, 0);
                    break;
                case ButtonKind::UtilKeyboard:
#ifdef __ANDROID__
                    if (SDL_Window* pWin = IblisWin_MainSdlWindow())
                    {
                        if (SDL_TextInputActive(pWin))
                            SDL_StopTextInput(pWin);
                        else
                            SDL_StartTextInput(pWin);
                    }
#endif
                    break;
                default:
                    t.nPulseButtons |= ButtonToPadBit(r.eKind, r.nIndex);
                    break;
                }
                t.aHeld.push_back({ fid, r.eKind, r.nIndex, SDL_GetTicks(), false });
                return 1;
            }
        }

        // Tapping outside the More drawer closes it
        if (t.bMoreOpen)
            t.bMoreOpen = false;

        for (const auto& c : t.aCircles)
        {
            if (PointInCircle(x, y, c.cx, c.cy, c.r * 1.15f))
            {
                if (c.eKind == ButtonKind::Interact)
                {
                    t.bPendingInteract = true;
                }
                else if (c.eKind == ButtonKind::SkillPage)
                {
                    t.bSkillPage2 = !t.bSkillPage2;
                }
                else if (c.eKind == ButtonKind::StandStill)
                {
                    t.bStandStill = !t.bStandStill;
                }
                else if (c.eKind == ButtonKind::PanelActClick)
                {
                    IBLIS_PadMouseButton(0, 1);
                    IBLIS_PadMouseButton(0, 0);
                }
                else if (c.eKind == ButtonKind::PanelActUse)
                {
                    IBLIS_PadMouseButton(1, 1);
                    IBLIS_PadMouseButton(1, 0);
                }
                else if (c.eKind == ButtonKind::PanelActShiftClick)
                {
                    const bool bWasShift = t.bShiftToggle;
                    if (!bWasShift) IBLIS_PadKey(0x10 /* VK_SHIFT */, 1);
                    IBLIS_PadMouseButton(0, 1);
                    IBLIS_PadMouseButton(0, 0);
                    if (!bWasShift) IBLIS_PadKey(0x10 /* VK_SHIFT */, 0);
                }
                t.aHeld.push_back({ fid, c.eKind, c.nIndex, SDL_GetTicks(), false });
                return 1;
            }
        }

        if (t.bInGame && !t.bPanelOpen && !t.bStickActive && x < t.fScreenW * 0.42f && y > t.fScreenH * 0.20f)
        {
            const bool bInsideRest = PointInCircle(x, y, t.fStickRestX, t.fStickRestY, t.fStickRadius * 1.12f);
            const float margin = t.fStickRadius * 0.88f;
            t.bStickActive = true;
            t.bStickPendingTap = !bInsideRest;
            t.nStickFinger = fid;
            t.nStickDownMs = SDL_GetTicks();
            t.fStickOriginX = bInsideRest ? t.fStickRestX : ClampVal(x, margin, t.fScreenW * 0.40f);
            t.fStickOriginY = bInsideRest ? t.fStickRestY : ClampVal(y, t.fScreenH * 0.26f, t.fScreenH - margin);
            t.fStickCurX = t.fStickOriginX;
            t.fStickCurY = t.fStickOriginY;
            t.fStickX = t.fStickY = 0.0f;
            return 1;
        }

        t.bMouseFingerActive = true;
        t.nMouseFinger = fid;
        t.nMouseFingerAction = (t.bInGame && t.bPanelOpen) ? t.nPanelMouseMode : TOUCH_MOUSE_LEFT;
        if (t.nMouseFingerAction == TOUCH_MOUSE_HOVER)
        {
            const float fOffset = ClampVal(t.fScreenH * 0.055f, 36.0f, 64.0f);
            const float cy = std::max(8.0f, y - fOffset);
            t.fLookCursorX = x;
            t.fLookCursorY = cy;
            t.bLookDragging = true;
            if (pOutMouseX) *pOutMouseX = static_cast<int>(x);
            if (pOutMouseY) *pOutMouseY = static_cast<int>(cy);
        }
        if (pOutMouseAction) *pOutMouseAction = t.nMouseFingerAction;
        return 0;
    }

    return 0;
}

extern "C" void IBLIS_TouchRender(SDL_Renderer* pRenderer)
{
    if (!IBLIS_TouchEnabled() || !pRenderer)
        return;

    int rw = 0, rh = 0;
    if (!SDL_GetRenderOutputSize(pRenderer, &rw, &rh) || rw <= 0 || rh <= 0)
        return;

    TouchState& t = State();
    std::lock_guard<std::mutex> guard(t.lock);

    const uint64_t now = SDL_GetTicks();
    if (t.bInGame && now - t.nLastGameSyncMs > 300)
    {
        t.bInGame = false;
        t.bPanelOpen = false;
        t.bPickerOpen = false;
        t.bMoreOpen = false;
    }

    t.fScreenW = static_cast<float>(rw);
    t.fScreenH = static_cast<float>(rh);
    RebuildLayout(t);

    SDL_SetRenderDrawBlendMode(pRenderer, SDL_BLENDMODE_BLEND);
    const float unit = std::min(t.fScreenW, t.fScreenH);
    const float txtScale = ClampVal(unit / 430.0f, 1.35f, 2.9f);

    // Menus / Character Select: only render the KEYBOARD pill
    if (!t.bInGame)
    {
        for (const auto& r : t.aRects)
        {
            SDL_SetRenderDrawColor(pRenderer, 20, 17, 14, 205);
            SDL_RenderFillRect(pRenderer, &r.rect);
            SDL_SetRenderDrawColor(pRenderer, 210, 172, 95, 235);
            SDL_RenderRect(pRenderer, &r.rect);
            DrawCenteredText(pRenderer, r.rect.x + r.rect.w * 0.5f, r.rect.y + r.rect.h * 0.5f,
                             r.szLabel, txtScale * 0.78f, 248, 234, 198, 250);
        }
        return;
    }

    // 1. Virtual thumbstick (when in-game and no panel open)
    if (!t.bPanelOpen)
    {
        const bool bShowActive = t.bStickActive && !t.bStickPendingTap;
        const float ox = bShowActive ? t.fStickOriginX : t.fStickRestX;
        const float oy = bShowActive ? t.fStickOriginY : t.fStickRestY;
        const float kx = bShowActive ? t.fStickCurX : ox;
        const float ky = bShowActive ? t.fStickCurY : oy;
        const float alpha = bShowActive ? 0.72f : 0.34f;

        DrawFilledCircle(pRenderer, ox, oy, t.fStickRadius, { 0.05f, 0.04f, 0.03f, alpha * 0.60f });
        DrawCircleRing(pRenderer, ox, oy, t.fStickRadius, 3.5f, { 0.82f, 0.67f, 0.36f, alpha });
        DrawCircleRing(pRenderer, ox, oy, t.fStickRadius * 0.80f, 1.5f, { 0.82f, 0.67f, 0.36f, alpha * 0.32f });

        const float chD = t.fStickRadius * 0.70f;
        const float chS = t.fStickRadius * 0.09f;
        SDL_FColor chCol = { 0.90f, 0.78f, 0.48f, alpha * 0.55f };
        DrawTri(pRenderer, ox, oy - chD - chS, ox - chS, oy - chD + chS * 0.6f, ox + chS, oy - chD + chS * 0.6f, chCol);
        DrawTri(pRenderer, ox, oy + chD + chS, ox - chS, oy + chD - chS * 0.6f, ox + chS, oy + chD - chS * 0.6f, chCol);
        DrawTri(pRenderer, ox - chD - chS, oy, ox - chD + chS * 0.6f, oy - chS, ox - chD + chS * 0.6f, oy + chS, chCol);
        DrawTri(pRenderer, ox + chD + chS, oy, ox + chD - chS * 0.6f, oy - chS, ox + chD - chS * 0.6f, oy + chS, chCol);

        const float knobR = t.fStickRadius * 0.38f;
        DrawFilledCircle(pRenderer, kx + 2.0f, ky + 3.0f, knobR, { 0.0f, 0.0f, 0.0f, alpha * 0.5f });
        DrawFilledCircle(pRenderer, kx, ky, knobR, { 0.28f, 0.22f, 0.14f, bShowActive ? 0.88f : 0.54f });
        DrawCircleRing(pRenderer, kx, ky, knobR, 3.0f, { 0.96f, 0.82f, 0.48f, bShowActive ? 0.95f : 0.58f });
        DrawFilledCircle(pRenderer, kx, ky, knobR * 0.42f, { 0.92f, 0.76f, 0.40f, bShowActive ? 0.85f : 0.40f });
    }

    // 2. Circular buttons (Combat medallions OR Panel LOOK-mode Action Dock)
    for (const auto& c : t.aCircles)
    {
        const bool held = IsButtonHeld(t, c.eKind, c.nIndex)
            || (c.eKind == ButtonKind::StandStill && t.bStandStill)
            || (c.eKind == ButtonKind::SkillPage && t.bSkillPage2);

        DrawFilledCircle(pRenderer, c.cx + 2.0f, c.cy + 4.0f, c.r, { 0.0f, 0.0f, 0.0f, 0.42f });

        SDL_FColor fill = { 0.09f, 0.08f, 0.07f, held ? 0.90f : 0.64f };
        SDL_FColor outerRing = { 0.82f, 0.67f, 0.36f, held ? 1.0f : 0.82f };
        SDL_FColor innerRing = { 0.42f, 0.32f, 0.18f, held ? 0.82f : 0.45f };

        if (c.eKind == ButtonKind::Attack || c.eKind == ButtonKind::PanelActClick)
        {
            fill = { held ? 0.62f : 0.38f, 0.09f, 0.07f, held ? 0.92f : 0.78f };
            outerRing = { 0.98f, 0.78f, 0.38f, 0.96f };
            innerRing = { 0.72f, 0.22f, 0.16f, 0.75f };
        }
        else if (c.eKind == ButtonKind::Interact)
        {
            fill = { 0.08f, held ? 0.52f : 0.34f, held ? 0.36f : 0.24f, 0.88f };
            outerRing = { 0.52f, 0.94f, 0.68f, 0.96f };
            innerRing = { 0.24f, 0.64f, 0.44f, 0.75f };
        }
        else if (c.eKind == ButtonKind::PanelActUse)
        {
            fill = { 0.10f, 0.24f, held ? 0.64f : 0.46f, 0.88f };
            outerRing = { 0.56f, 0.80f, 0.98f, 0.95f };
        }
        else if (c.eKind == ButtonKind::StandStill && t.bStandStill)
        {
            fill = { 0.52f, 0.36f, 0.10f, 0.92f };
            outerRing = { 1.0f, 0.86f, 0.42f, 1.0f };
        }
        else if (c.eKind == ButtonKind::QuickBind || c.eKind == ButtonKind::SkillPage || c.eKind == ButtonKind::StandStill)
        {
            fill = { 0.14f, 0.12f, 0.10f, held ? 0.90f : 0.68f };
            outerRing = { 0.75f, 0.66f, 0.46f, 0.85f };
        }

        DrawFilledCircle(pRenderer, c.cx, c.cy, c.r, fill);
        DrawCircleRing(pRenderer, c.cx, c.cy, c.r, held ? 4.0f : 3.0f, outerRing);
        DrawCircleRing(pRenderer, c.cx, c.cy, c.r - 5.0f, 1.5f, innerRing);

        if (c.eKind == ButtonKind::Attack)
        {
            DrawSwordIcon(pRenderer, c.cx, c.cy - c.r * 0.10f, c.r * 0.80f,
                          { 0.96f, 0.94f, 0.88f, 0.95f }, { 0.95f, 0.76f, 0.34f, 0.98f });
            const char* szL = SkillNameById(t, t.nLeftSkillId);
            if (szL && *szL)
            {
                std::string l1, l2;
                SplitSkillLines(szL, l1, l2);
                DrawCenteredText(pRenderer, c.cx, c.cy + c.r * 0.56f, l1.c_str(), txtScale * 0.52f, 250, 224, 152, 230);
            }
        }
        else if (c.eKind == ButtonKind::Interact)
        {
            DrawInteractIcon(pRenderer, c.cx, c.cy - c.r * 0.22f, c.r * 0.64f, t.nInteractKind);
            DrawCenteredText(pRenderer, c.cx, c.cy + c.r * 0.28f, c.szLabel, txtScale * 0.64f, 236, 255, 240, 255);
            if (t.szInteractName[0])
            {
                char szShort[13];
                std::strncpy(szShort, t.szInteractName, 12);
                szShort[12] = '\0';
                DrawCenteredText(pRenderer, c.cx, c.cy + c.r + txtScale * 6.0f, szShort, txtScale * 0.58f, 248, 240, 192, 245);
            }
        }
        else if (c.eKind == ButtonKind::Potion)
        {
            const int idx = c.nIndex & 3;
            const int cnt = t.aBeltCount[idx];
            const bool bEmpty = (cnt <= 0);
            DrawFlaskIcon(pRenderer, c.cx, c.cy - c.r * 0.04f, c.r * 0.90f, BeltLiquidColor(t.aBeltType[idx]), bEmpty);
            char szCnt[8];
            SDL_snprintf(szCnt, sizeof(szCnt), "%d", cnt);
            DrawCenteredText(pRenderer, c.cx, c.cy + c.r * 0.20f, szCnt, txtScale * 0.64f,
                             bEmpty ? 150 : 255, bEmpty ? 140 : 246, bEmpty ? 125 : 220, bEmpty ? 180 : 250);
        }
        else if (c.eKind == ButtonKind::QuickSkill)
        {
            const int slot = c.nIndex + (t.bSkillPage2 ? 4 : 0);
            const int nSkillId = t.aHotkeySkills[slot];
            const char* szSkill = SkillNameById(t, nSkillId);
            if (!szSkill && nSkillId < 0)
            {
                const float ps = c.r * 0.30f;
                const float pt = std::max(2.5f, c.r * 0.06f);
                SDL_FColor pCol = { 0.85f, 0.74f, 0.48f, 0.82f };
                DrawQuad(pRenderer, c.cx - ps, c.cy - pt, c.cx + ps, c.cy - pt, c.cx + ps, c.cy + pt, c.cx - ps, c.cy + pt, pCol);
                DrawQuad(pRenderer, c.cx - pt, c.cy - ps, c.cx + pt, c.cy - ps, c.cx + pt, c.cy + ps, c.cx - pt, c.cy + ps, pCol);
            }
            else
            {
                std::string l1, l2;
                if (szSkill) SplitSkillLines(szSkill, l1, l2);
                else l1 = "#" + std::to_string(nSkillId);
                if (l2.empty())
                {
                    DrawCenteredText(pRenderer, c.cx, c.cy - c.r * 0.06f, l1.c_str(), txtScale * 0.66f, 252, 238, 198, 250);
                }
                else
                {
                    DrawCenteredText(pRenderer, c.cx, c.cy - c.r * 0.22f, l1.c_str(), txtScale * 0.60f, 252, 238, 198, 250);
                    DrawCenteredText(pRenderer, c.cx, c.cy + c.r * 0.12f, l2.c_str(), txtScale * 0.60f, 252, 238, 198, 250);
                }
            }
            DrawCenteredText(pRenderer, c.cx, c.cy + c.r * 0.56f, c.szLabel, txtScale * 0.50f, 200, 172, 112, 215);
        }
        else
        {
            DrawCenteredText(pRenderer, c.cx, c.cy, c.szLabel, txtScale * 0.64f, 248, 236, 204, 248);
        }
    }

    // 3. Top-right utility / panel action pills + Cell-Step D-Pad
    for (const auto& r : t.aRects)
    {
        const bool bBadge = (r.eKind == ButtonKind::UtilChar && (t.nPanelFlags & TOUCH_PANEL_NEW_STATS))
                         || (r.eKind == ButtonKind::UtilSkillTree && (t.nPanelFlags & TOUCH_PANEL_NEW_SKILLS));
        const bool active = IsButtonHeld(t, r.eKind, r.nIndex)
            || (r.eKind == ButtonKind::UtilAlt && t.bAltToggle)
            || (r.eKind == ButtonKind::UtilMore && t.bMoreOpen)
            || (r.eKind == ButtonKind::PanelShift && t.bShiftToggle)
            || (r.eKind == ButtonKind::PanelModeTap && t.nPanelMouseMode == TOUCH_MOUSE_LEFT)
            || (r.eKind == ButtonKind::PanelModeUse && t.nPanelMouseMode == TOUCH_MOUSE_RIGHT)
            || (r.eKind == ButtonKind::PanelModeLook && t.nPanelMouseMode == TOUCH_MOUSE_HOVER);

        if (active)
            SDL_SetRenderDrawColor(pRenderer, 140, 96, 30, 238);
        else if (bBadge)
            SDL_SetRenderDrawColor(pRenderer, 92, 64, 18, 224);
        else
            SDL_SetRenderDrawColor(pRenderer, 22, 19, 16, 196);
        SDL_RenderFillRect(pRenderer, &r.rect);

        if (active || bBadge)
            SDL_SetRenderDrawColor(pRenderer, 254, 216, 116, 245);
        else
            SDL_SetRenderDrawColor(pRenderer, 198, 162, 92, 232);
        SDL_RenderRect(pRenderer, &r.rect);

        DrawCenteredText(pRenderer, r.rect.x + r.rect.w * 0.5f, r.rect.y + r.rect.h * 0.5f,
                         r.szLabel, txtScale * 0.74f, 252, 240, 208, 252);

        if (bBadge)
        {
            const float bx = r.rect.x + r.rect.w - 7.0f;
            const float by = r.rect.y + 7.0f;
            DrawFilledCircle(pRenderer, bx, by, ClampVal(r.rect.h * 0.19f, 6.0f, 11.0f), { 0.98f, 0.22f, 0.16f, 0.98f }, 14);
            DrawCenteredText(pRenderer, bx, by, "+", txtScale * 0.50f, 255, 250, 225, 255);
        }
    }

    // 4. Panel mode helpers: Cursor-Item Banner & LOOK Finger-Offset Reticle
    if (t.bPanelOpen)
    {
        if (t.nPanelFlags & TOUCH_PANEL_CURSOR_ITEM)
        {
            const float bw = std::min(t.fScreenW * 0.44f, 520.0f);
            const float bh = ClampVal(unit * 0.050f, 32.0f, 48.0f);
            SDL_FRect banner = { (t.fScreenW - bw) * 0.5f, ClampVal(t.fScreenH * 0.024f, 14.0f, 34.0f), bw, bh };
            SDL_SetRenderDrawColor(pRenderer, 120, 74, 18, 225);
            SDL_RenderFillRect(pRenderer, &banner);
            SDL_SetRenderDrawColor(pRenderer, 252, 206, 98, 245);
            SDL_RenderRect(pRenderer, &banner);
            DrawCenteredText(pRenderer, banner.x + banner.w * 0.5f, banner.y + banner.h * 0.5f,
                             "HOLDING ITEM - TAP SLOT TO PLACE", txtScale * 0.64f, 255, 244, 212, 255);
        }
        if (t.nPanelMouseMode == TOUCH_MOUSE_HOVER && t.bLookDragging)
        {
            DrawCircleRing(pRenderer, t.fLookCursorX, t.fLookCursorY, 18.0f, 2.5f, { 0.98f, 0.84f, 0.36f, 0.92f }, 24);
            DrawFilledCircle(pRenderer, t.fLookCursorX, t.fLookCursorY, 3.0f, { 1.0f, 0.95f, 0.72f, 0.95f }, 10);
        }
    }

    // 5. 8-Slot Paginated Skill Assignment Sheet modal
    if (t.bPickerOpen)
    {
        RebuildPicker(t);
        SDL_SetRenderDrawColor(pRenderer, 0, 0, 0, 178);
        SDL_FRect full = { 0, 0, t.fScreenW, t.fScreenH };
        SDL_RenderFillRect(pRenderer, &full);

        SDL_SetRenderDrawColor(pRenderer, 18, 15, 13, 248);
        SDL_RenderFillRect(pRenderer, &t.tPickerPanel);
        SDL_SetRenderDrawColor(pRenderer, 212, 174, 96, 245);
        SDL_RenderRect(pRenderer, &t.tPickerPanel);

        const int barOffset = (t.nPickerSlot >= 4) ? 4 : 0;
        DrawCenteredText(pRenderer, t.tPickerPanel.x + t.tPickerPanel.w * 0.44f,
                         t.tPickerPanel.y + (t.aPickerTabs[0].y - t.tPickerPanel.y) * 0.5f,
                         barOffset ? "ASSIGN QUICK SKILLS (BAR II: F5-F8)" : "ASSIGN QUICK SKILLS (BAR I: F1-F4)",
                         txtScale * 0.82f, 250, 218, 132, 255);

        // Bar I / II toggle button
        SDL_SetRenderDrawColor(pRenderer, 54, 42, 24, 235);
        SDL_RenderFillRect(pRenderer, &t.tPickerBarToggle);
        SDL_SetRenderDrawColor(pRenderer, 224, 186, 102, 240);
        SDL_RenderRect(pRenderer, &t.tPickerBarToggle);
        DrawCenteredText(pRenderer, t.tPickerBarToggle.x + t.tPickerBarToggle.w * 0.5f,
                         t.tPickerBarToggle.y + t.tPickerBarToggle.h * 0.5f,
                         barOffset ? "SWITCH F1-F4" : "SWITCH F5-F8", txtScale * 0.66f, 252, 236, 190, 255);

        // 4 Slot Tabs for the active bar
        for (int i = 0; i < 4; ++i)
        {
            const int slot = barOffset + i;
            const bool cur = (slot == t.nPickerSlot);
            const char* szBound = SkillNameById(t, t.aHotkeySkills[slot]);
            char szTab[32];
            SDL_snprintf(szTab, sizeof(szTab), "F%d: %s", slot + 1, szBound ? szBound : "(empty)");
            szTab[16] = '\0';
            SDL_SetRenderDrawColor(pRenderer, cur ? 128 : 34, cur ? 88 : 30, cur ? 30 : 26, 238);
            SDL_RenderFillRect(pRenderer, &t.aPickerTabs[i]);
            SDL_SetRenderDrawColor(pRenderer, cur ? 252 : 140, cur ? 212 : 116, cur ? 114 : 74, 238);
            SDL_RenderRect(pRenderer, &t.aPickerTabs[i]);
            DrawCenteredText(pRenderer, t.aPickerTabs[i].x + t.aPickerTabs[i].w * 0.5f,
                             t.aPickerTabs[i].y + t.aPickerTabs[i].h * 0.5f,
                             szTab, txtScale * 0.66f, 250, 238, 206, 255);
        }

        if (t.aPickerItems.empty())
        {
            DrawCenteredText(pRenderer, t.tPickerPanel.x + t.tPickerPanel.w * 0.5f,
                             t.tPickerPanel.y + t.tPickerPanel.h * 0.55f,
                             "No learnt active skills yet", txtScale * 0.84f, 210, 198, 180, 235);
        }
        else
        {
            const int nBound = t.aHotkeySkills[t.nPickerSlot];
            for (const auto& item : t.aPickerItems)
            {
                const bool sel = (item.nSkillId == nBound);
                SDL_SetRenderDrawColor(pRenderer, sel ? 118 : 36, sel ? 82 : 31, sel ? 28 : 26, 240);
                SDL_RenderFillRect(pRenderer, &item.rect);
                SDL_SetRenderDrawColor(pRenderer, sel ? 252 : 152, sel ? 214 : 128, sel ? 116 : 78, 235);
                SDL_RenderRect(pRenderer, &item.rect);
                DrawCenteredText(pRenderer, item.rect.x + item.rect.w * 0.5f,
                                 item.rect.y + item.rect.h * 0.5f,
                                 item.szName, txtScale * 0.72f, 250, 240, 212, 255);
            }
        }

        // Pagination buttons if > 1 page
        if (t.nPickerTotalPages > 1)
        {
            SDL_SetRenderDrawColor(pRenderer, 38, 34, 30, 235);
            SDL_RenderFillRect(pRenderer, &t.tPickerPrev);
            SDL_RenderFillRect(pRenderer, &t.tPickerNext);
            SDL_SetRenderDrawColor(pRenderer, 190, 158, 92, 235);
            SDL_RenderRect(pRenderer, &t.tPickerPrev);
            SDL_RenderRect(pRenderer, &t.tPickerNext);
            DrawCenteredText(pRenderer, t.tPickerPrev.x + t.tPickerPrev.w * 0.5f,
                             t.tPickerPrev.y + t.tPickerPrev.h * 0.5f, "< PREV", txtScale * 0.70f, 248, 236, 206, 255);
            DrawCenteredText(pRenderer, t.tPickerNext.x + t.tPickerNext.w * 0.5f,
                             t.tPickerNext.y + t.tPickerNext.h * 0.5f, "NEXT >", txtScale * 0.70f, 248, 236, 206, 255);
        }

        // Clear Slot & Done buttons
        SDL_SetRenderDrawColor(pRenderer, 86, 30, 26, 238);
        SDL_RenderFillRect(pRenderer, &t.tPickerClear);
        SDL_SetRenderDrawColor(pRenderer, 205, 115, 92, 238);
        SDL_RenderRect(pRenderer, &t.tPickerClear);
        DrawCenteredText(pRenderer, t.tPickerClear.x + t.tPickerClear.w * 0.5f,
                         t.tPickerClear.y + t.tPickerClear.h * 0.5f,
                         "CLEAR SLOT", txtScale * 0.74f, 250, 224, 212, 255);

        SDL_SetRenderDrawColor(pRenderer, 46, 92, 42, 238);
        SDL_RenderFillRect(pRenderer, &t.tPickerDone);
        SDL_SetRenderDrawColor(pRenderer, 145, 215, 128, 238);
        SDL_RenderRect(pRenderer, &t.tPickerDone);
        DrawCenteredText(pRenderer, t.tPickerDone.x + t.tPickerDone.w * 0.5f,
                         t.tPickerDone.y + t.tPickerDone.h * 0.5f,
                         "DONE", txtScale * 0.78f, 240, 255, 232, 255);
    }
}
