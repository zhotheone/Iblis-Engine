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
//      - The bottom bar: level, gold, run, weapon swap, hold, the skill sheet and the belt, over the game's own panel.
//      - KEYBOARD toggle on pre-game menus and in-game chat box.
// The panels' full screens are TouchUi.cpp's (docs/TOUCH.md); the Panel Bar serves the panels it has no screen for.

#include "TouchUi.h"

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
extern "C" void IBLIS_SDL_FrameToWindow(int* pX, int* pY);   // SdlVideo.cpp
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
    Bar,            // the bottom bar itself: takes the touches between its cells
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
    float fSafeX = 0.0f;   // a notch's width, kept clear at both sides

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
    };
    std::vector<HeldButton> aHeld;

    // The skill button in use: held, let go of (kept until the game reads it), dragged to aim
    struct SkillAim
    {
        bool bHeld = false, bPressed = false, bReleased = false, bDragged = false;
        SDL_FingerID nFinger = 0;
        int nSlot = -1;
        float cx = 0, cy = 0, r = 1, x = 0, y = 0;
        uint64_t nDownMs = 0;
    } tAim;

    bool bAltToggle = false;
    bool bSkillPage2 = false;
    bool bStandStill = false;
    bool bShiftToggle = false;
    int nPanelMouseMode = TOUCH_MOUSE_LEFT;   // 0=TAP, 1=USE(RMB), 2=LOOK(hover)
    unsigned int nPulseButtons = 0;

    // LOOK mode finger-offset reticle tracking
    bool bLookDragging = false;
    float fLookCursorX = 0.0f, fLookCursorY = 0.0f;

    // 8-slot paginated Skill Assignment Sheet
    bool bPickerOpen = false;
    int nQuickBind = -1;       // the skill tree's Quick Bind: the skill the next slot tapped takes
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

// In the game's language (the names in the sync record are plain ASCII)
touchui::Str SkillName(int nSkillId, const char* szNone)
{
    const touchui::Str& s = touchui::Text("skill.name", nSkillId);
    return nSkillId < 0 || s.empty() ? touchui::Ascii(szNone) : s;
}

// A skill's own icon, in a disc for the medallions
void DrawSkill(int nSkillId, float cx, float cy, float r)
{
    touchui::SkillIcon(touchui::Int("skill.class", nSkillId, 7), touchui::Int("skill.icon", nSkillId, -1), { cx - r, cy - r, r * 2, r * 2 }, true);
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
    const float safeX = std::max(t.fSafeX, ClampVal(w * 0.018f, 16.0f, 76.0f));
    const float safeTop = ClampVal(h * 0.024f, 14.0f, 34.0f);
    const float safeBot = ClampVal(h * 0.036f, 20.0f, 44.0f);

    t.fStickRadius = ClampVal(unit * 0.140f, 74.0f, 150.0f);
    t.fStickRestX = safeX + t.fStickRadius * 1.12f;
    t.fStickRestY = h - safeBot - t.fStickRadius * 1.05f;

    // Generous mobile-friendly top-right pill buttons
    const float pillH = ClampVal(unit * 0.088f, 42.0f, 128.0f);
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
        AddPill(ButtonKind::UtilKeyboard, "KEYS", 1.90f);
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

    // In-game top-right utility bar: square buttons with the game's own mini panel icons
    auto AddIcon = [&](ButtonKind k, const char* lbl) { return AddPill(k, lbl, 0.92f); };
    AddIcon(ButtonKind::UtilEsc, "MENU");
    AddIcon(ButtonKind::UtilInv, "INV");   // its screen's tabs lead to the others
    AddIcon(ButtonKind::UtilMap, "MAP");
    AddIcon(ButtonKind::UtilAlt, "LOOT");
    if (t.nPanelFlags & TOUCH_PANEL_NEW_SKILLS)
        AddIcon(ButtonKind::UtilSkillTree, "SKL");
    if (t.nPanelFlags & TOUCH_PANEL_NEW_STATS)
        AddIcon(ButtonKind::UtilChar, "CHR");

    // Right-side ARPG combat cluster
    const float atkR = ClampVal(unit * 0.106f, 56.0f, 114.0f);
    const float atkX = w - safeX - atkR * 1.10f;
    const float atkY = h - safeBot - atkR * 1.06f;
    t.aCircles.push_back({ ButtonKind::Attack, 0, atkX, atkY, atkR, "ATK" });

    // 4 Quick Skill medallions in a thumb-swept arc around Attack (F1..F4 or F5..F8)
    const float qR = atkR * 0.56f;
    const float arcR = atkR * 1.98f;   // the medallions clear of each other
    const float aAngles[4] = { 172.0f, 207.3f, 242.7f, 278.0f };
    static const char* kQuickP1[4] = { "F1", "F2", "F3", "F4" };
    static const char* kQuickP2[4] = { "F5", "F6", "F7", "F8" };
    for (int i = 0; i < 4; ++i)
    {
        const float rad = aAngles[i] * kPi / 180.0f;
        const float qx = atkX + std::cos(rad) * arcR;
        const float qy = atkY + std::sin(rad) * arcR;
        t.aCircles.push_back({ ButtonKind::QuickSkill, i, qx, qy, qR, t.bSkillPage2 ? kQuickP2[i] : kQuickP1[i] });
    }

    // the other four, in the hollow outside the middle two
    const float fPage = 225.0f * kPi / 180.0f;
    t.aCircles.push_back({ ButtonKind::SkillPage, 0, atkX + std::cos(fPage) * atkR * 2.64f, atkY + std::sin(fPage) * atkR * 2.64f, atkR * 0.34f, t.bSkillPage2 ? "II" : "I" });

    // Dynamic Contextual INTERACT medallion when near an NPC, Object (Stash/WP/Chest/Portal), or Ground Item
    if (t.nInteractKind > 0)
    {
        const float intR = atkR * 0.72f;
        const float intX = atkX - atkR * 3.41f;
        const float intY = atkY - atkR * 1.30f;
        const char* lbl = (t.nInteractKind == 1) ? "TALK" : (t.nInteractKind == 2) ? "USE" : "TAKE";
        t.aCircles.push_back({ ButtonKind::Interact, 0, intX, intY, intR, lbl });
    }

    // One bar between the orbs, over the middle of the game's own control panel (all 800 pixels of it are centred)
    int nX0 = touchui::Int("frame", 0) / 2 - 283, nY0 = 524, nX1 = touchui::Int("frame", 0) / 2 + 283, nY1 = touchui::Int("frame", 1);
    if (nX0 > 0 && touchui::Has("belt"))
    {
        nY0 = nY1 - 600 + nY0;
        IBLIS_SDL_FrameToWindow(&nX0, &nY0);
        IBLIS_SDL_FrameToWindow(&nX1, &nY1);
        const SDL_FRect bar = { float(nX0), float(nY0), float(nX1 - nX0), h - nY0 };
        const float u = bar.w / 1020;   // the parts below are measured on a bar of 1020 x 137
        const float cy = bar.y + 14 * u, ch = bar.h - 24 * u;
        float cx = bar.x + 12 * u;
        auto AddCell = [&](ButtonKind k, int n, float cw, float fGap, const char* lbl) {
            t.aRects.push_back({ k, n, { cx, cy, cw * u, ch }, lbl });
            cx += (cw + fGap) * u;
        };
        AddCell(ButtonKind::UtilRunWalk, 0, 262, 18, "");
        AddCell(ButtonKind::UtilSwap, 0, 86, 8, "Swap");
        AddCell(ButtonKind::StandStill, 0, 86, 8, "Hold");
        AddCell(ButtonKind::QuickBind, 0, 86, 18, "Skills");
        for (int i = 0; i < 4; ++i)
            AddCell(ButtonKind::Potion, i, 100, 8, "");
        t.aRects.push_back({ ButtonKind::Bar, 0, bar, "" });   // last: its cells come first
    }
}

void RebuildPicker(TouchState& t)
{
    t.aPickerItems.clear();
    const float w = t.fScreenW;
    const float h = t.fScreenH;
    const float pw = std::min(w * 0.84f, h * 1.6f);
    const float ph = h * 0.90f;
    t.tPickerPanel = { (w - pw) * 0.5f, (h - ph) * 0.5f, pw, ph };

    const float pad = ph * 0.040f;
    const float headerH = ph * 0.125f;
    const float tabH = ph * (t.nQuickBind >= 0 ? 0.30f : 0.110f);
    const float footerH = ph * 0.145f;

    // Bar toggle button (F1-F4 vs F5-F8) in top-right of modal header
    const float barBtnW = pw * 0.19f;
    const float barBtnH = headerH * 0.72f;
    t.tPickerBarToggle = { t.tPickerPanel.x + pw - pad - barBtnW, t.tPickerPanel.y + headerH * 0.2f, barBtnW, barBtnH };

    // 4 Slot Tabs for the active bar (F1..F4 or F5..F8)
    const float tabGap = 10.0f;
    const float tabW = (pw - pad * 2.0f - tabGap * 3.0f) / 4.0f;
    const float tabY = t.tPickerPanel.y + headerH;
    for (int i = 0; i < 4; ++i)
        t.aPickerTabs[i] = { t.tPickerPanel.x + pad + i * (tabW + tabGap), tabY, tabW, tabH };

    // Footer buttons: CLEAR, PREV, NEXT, DONE
    const float btnH = footerH * 0.74f;
    const float btnY = t.tPickerPanel.y + ph - footerH + 4.0f;
    const float btnW = pw * 0.20f;
    const float navW = pw * 0.13f;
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
    const float cellH = std::max(46.0f, gridH / 5.0f - cellGap);

    int rows = std::max(1, static_cast<int>((gridH + cellGap) / (cellH + cellGap)));
    int perPage = std::max(1, cols * rows);
    int total = static_cast<int>(t.aLearntSkills.size());
    t.nPickerTotalPages = std::max(1, (total + perPage - 1) / perPage);
    t.nPickerPage = ClampVal(t.nPickerPage, 0, t.nPickerTotalPages - 1);

    if (t.nQuickBind >= 0)   // the skill is chosen: only its slot is asked for
    {
        t.nPickerTotalPages = 1;
        return;
    }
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

void DrawCenteredText(SDL_Renderer* pR, float cx, float cy, const char* szText, float fScale, Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
    if (!szText || !*szText)
        return;
    (void)pR;
    (void)a;
    touchui::Label(touchui::FONT_BODY, 11.5f * fScale, cx, cy, touchui::Ascii(szText), { r, g, b }, 0);
}

bool IsButtonHeld(const TouchState& t, ButtonKind k, int idx)
{
    for (const auto& h : t.aHeld)
        if (h.eKind == k && h.nIndex == idx)
            return true;
    return false;
}

// The player's own icon beside the pets' (whose row the game starts further right for it, 0452), the quest in hand
// under the buttons, and the gold carried
void DrawStatus(const TouchState& t)
{
    using namespace touchui;
    static const char* const kClasses[7] = { "Amazon", "Sorceress", "Necromancer", "Paladin", "Barbarian", "Druid", "Assassin" };
    int nX = 15, nY = 24, nX1 = 61, nY1 = 65;   // where the game draws a pet's
    IBLIS_SDL_FrameToWindow(&nX, &nY);
    IBLIS_SDL_FrameToWindow(&nX1, &nY1);
    const SDL_FRect r = { std::max(float(nX), t.fSafeX), float(nY), float(nX1 - nX), float(nY1 - nY) };
    const int nClass = Int("char.class", 0, -1), nLife = Int("char.life"), nMax = std::max(1, Int("char.life", 1));
    if (nClass >= 0 && nClass < 7)
        Art((std::string("Hireables\\") + kClasses[nClass] + "Icon").c_str(), 0, r);
    const float f = ClampVal(float(nLife) / nMax, 0.0f, 1.0f);
    Fill({ r.x, r.y - U(18), r.w, U(12) }, { 0, 0, 0 }, 200);
    Fill({ r.x, r.y - U(18), r.w * f, U(12) }, f > 0.5f ? Color{ 30, 170, 30 } : f > 0.25f ? Color{ 214, 170, 30 } : Color{ 210, 30, 24 });
    Outline(r, { 122, 104, 66 }, U(3));
    Label(FONT_BODY, 22, r.x + r.w / 2, r.y + r.h + U(18), Text("char.name"), kWhite, 0);

    float fRight = t.fScreenW, fTop = 0;
    for (const RectBtn& b : t.aRects)
        if (b.eKind == ButtonKind::UtilEsc)
            fRight = b.rect.x + b.rect.w, fTop = b.rect.y + b.rect.h;
    const float fLeft = fRight - U(560);
    if (!Text("quest").empty())
    {
        Label(FONT_BODY, 26, fRight, fTop + U(36), Text("quest"), kGold, 1);
        Str sLine, sWord;
        float y = fTop + U(74);
        int nLines = 0;
        for (char16_t c : Text("quest", 1) + u' ')
        {
            if (c != u' ' && c != u'\n')
            {
                sWord += c;
                continue;
            }
            if (!sLine.empty() && TextWidth(FONT_BODY, 22, sLine + u' ' + sWord) > fRight - fLeft)
            {
                Label(FONT_BODY, 22, fRight, y, sLine, kWhite, 1);
                y += U(32);
                sLine.clear();
                if (++nLines == 3)
                    break;
            }
            sLine += (sLine.empty() ? Str() : Str(u" ")) + sWord;
            sWord.clear();
        }
        Label(FONT_BODY, 22, fRight, y, sLine, kWhite, 1);
    }
}

// The bottom bar's parts (RebuildLayout). True if the button is one of them
bool DrawBarPart(SDL_Renderer* pR, const TouchState& t, const RectBtn& b, bool bLit)
{
    using namespace touchui;
    const SDL_FRect& r = b.rect;
    const float u = r.h / 113;
    const Color kEdge = bLit ? Color{ 255, 214, 120 } : Color{ 122, 104, 66 };
    if (b.eKind == ButtonKind::Potion)
    {
        // the game's own belt box, larger: its potion and its look
        const int nLeft = Int("belt", 0), nTop = Int("belt", 1);
        const float fBox = (Int("belt", 2) - nLeft) / 4.0f;
        const SDL_FRect d = { r.x, r.y + (r.h - r.w) / 2, r.w, r.w };
        FrameCopy(nLeft + fBox * b.nIndex, float(nTop), fBox, float(Int("belt", 3) - nTop), d);
        Outline(d, kEdge, 4 * u);
        if (t.aBeltCount[b.nIndex & 3] > 1)
            Label(FONT_BODY, 26, d.x + d.w - 8 * u, d.y + 20 * u, Format("%d", t.aBeltCount[b.nIndex & 3]), kWhite, 1);
        return true;
    }
    if (b.eKind == ButtonKind::UtilRunWalk)
    {
        // level and gold over the game's own run button and stamina
        Label(FONT_BODY, 22, r.x + 4 * u, r.y + 24 * u, Format("Lvl %d", Int("char.level")), kWhite);
        const Str sGold = Format("%d", Int("inv.gold"));
        Label(FONT_BODY, 22, r.x + r.w - 4 * u, r.y + 24 * u, sGold, kGold, 1);
        const float c = r.h * 0.28f;
        if (sGold.size() < 6)   // no room beside a longer sum
            Art("panel\\goldcoinbtn", 0, { r.x + r.w - 12 * u - TextWidth(FONT_BODY, 22, sGold) - c, r.y + 24 * u - c / 2, c, c });
        const SDL_FRect d = { r.x, r.y + 50 * u, r.w, 48 * u };
        FrameCopy(Int("frame", 0) / 2 - 146.0f, Int("frame", 1) - 28.0f, 122, 20, d);
        Outline(d, kEdge, 3 * u);
        return true;
    }
    if (b.eKind == ButtonKind::UtilSwap || b.eKind == ButtonKind::StandStill || b.eKind == ButtonKind::QuickBind)
    {
        Stone(r, bLit ? Color{ 255, 206, 128 } : Color{ 150, 146, 140 });
        Outline(r, kEdge, 4 * u);
        const float cx = r.x + r.w / 2, cy = r.y + 42 * u, a = 27 * u;
        if (b.eKind == ButtonKind::UtilSwap)
            Label(FONT_BODY, 44, cx, cy, Ascii(Int("inv.swap") ? "II" : "I"), { 255, 220, 140 }, 0);
        else if (b.eKind == ButtonKind::QuickBind)
            Art("panel\\minipanelbtn", bLit ? 5 : 4, { cx - a, cy - a, a * 2, a * 2 });
        else
            DrawCircleRing(pR, cx, cy, a * 0.9f, 5 * u, { 0.84f, 0.70f, 0.41f, 1 }), DrawFilledCircle(pR, cx, cy, a * 0.3f, { 0.84f, 0.70f, 0.41f, 1 });
        Label(FONT_BODY, 22, cx, r.y + r.h - 20 * u, Ascii(b.szLabel), kWhite, 0);
        return true;
    }
    return b.eKind == ButtonKind::Bar;
}

// Where a placed skill will land (PLAYER_IblisTouchSkill, 0452), and the way there
void DrawAim(SDL_Renderer* pR)
{
    using namespace touchui;
    const int nOn = Int("aim.on");
    if (!nOn)
        return;
    int nX = Int("aim.at", 0), nY = Int("aim.at", 1), nFromX = Int("aim.from", 0), nFromY = Int("aim.from", 1);
    IBLIS_SDL_FrameToWindow(&nX, &nY);
    IBLIS_SDL_FrameToWindow(&nFromX, &nFromY);
    const SDL_FColor c = nOn == 1 ? SDL_FColor{ 1.0f, 0.82f, 0.42f, 0.9f } : SDL_FColor{ 0.92f, 0.20f, 0.14f, 0.9f };
    for (int i = 2; i < 10; ++i)
        DrawFilledCircle(pR, nFromX + (nX - nFromX) * i / 10.0f, nFromY + (nY - nFromY) * i / 10.0f, U(8), { c.r, c.g, c.b, 0.3f + i * 0.06f }, 12);
    const float rx = U(64), ry = U(32), w = U(6);   // a circle lying on the ground
    for (int i = 0; i < 40; ++i)
    {
        const float a = 2 * kPi * i / 40, b = 2 * kPi * (i + 1) / 40;
        const float ca = std::cos(a), sa = std::sin(a), cb = std::cos(b), sb = std::sin(b);
        DrawQuad(pR, nX + ca * rx, nY + sa * ry, nX + cb * rx, nY + sb * ry, nX + cb * (rx - w), nY + sb * (ry - w), nX + ca * (rx - w), nY + sa * (ry - w), c);
    }
    DrawFilledCircle(pR, float(nX), float(nY), U(8), c, 12);
}

// The bar's stone and, along its top, the experience towards the next level
void DrawBar(const TouchState& t)
{
    using namespace touchui;
    for (const RectBtn& b : t.aRects)
        if (b.eKind == ButtonKind::Bar)
        {
            Stone(b.rect, { 172, 168, 160 });
            Outline(b.rect, { 104, 86, 52 }, U(4));
            const float fFrom = float(unsigned(Int("char.exp", 2))), fTo = float(unsigned(Int("char.exp", 1)));
            const float f = fTo > fFrom ? ClampVal((float(unsigned(Int("char.exp"))) - fFrom) / (fTo - fFrom), 0.0f, 1.0f) : 1.0f;
            const SDL_FRect r = { b.rect.x + U(4), b.rect.y + U(4), b.rect.w - U(8), U(7) };
            Fill(r, { 12, 10, 8 });
            Fill({ r.x, r.y, r.w * f, r.h }, { 206, 164, 84 });
        }
}

} // namespace

extern "C" int IBLIS_TouchEnabled()
{
    TouchState& t = State();
    if (t.nEnabled < 0)
    {
        t.nEnabled = HasTouchFlag() ? 1 : 0;
        touchui::gfnQuickBind = [](int nSkillId) {   // called from a touch, which holds the lock
            TouchState& s = State();
            s.nQuickBind = nSkillId;
            s.bPickerOpen = true;
            s.nPickerPage = 0;
            RebuildPicker(s);
        };
    }
    return t.nEnabled;
}

int TouchInteractKind()   // for TouchScript.cpp
{
    return State().nInteractKind;
}

extern "C" int IBLIS_TouchHidesCursor()   // all but an item it holds
{
    return IBLIS_TouchEnabled() && (!State().bInGame || touchui::HidesCursor());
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

// The skill button in use, for PLAYER_IblisTouchSkill (0452): IBLIS_TOUCH_SKILL_*, the slot and the drag, -1..1 each way
extern "C" int IBLIS_TouchSkill(int* pnSlot, float* pfX, float* pfY)
{
    TouchState& t = State();
    std::lock_guard<std::mutex> guard(t.lock);
    TouchState::SkillAim& a = t.tAim;
    if (!a.bHeld && !a.bReleased)
        return 0;
    const float dx = a.x - a.cx, dy = a.y - a.cy, d = std::sqrt(dx * dx + dy * dy);
    const float fDead = a.r * 0.6f, fFull = a.r * 2.4f;
    const bool bOut = a.bDragged && d > fDead;
    *pnSlot = a.nSlot;
    if (bOut)
    {
        const float f = std::min(1.0f, (d - fDead) / (fFull - fDead));
        *pfX = dx / d * f;
        *pfY = dy / d * f;
    }
    const int nState = (a.bHeld ? 1 : 2) | (a.bDragged && !bOut ? 4 : 0) | (a.bPressed ? 8 : 0) | (SDL_GetTicks() - a.nDownMs > 180 ? 16 : 0);
    a.bPressed = a.bReleased = false;
    return nState;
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
        t.bStickActive = false;
        t.bStickPendingTap = false;
        t.bLookDragging = false;
        t.fStickX = t.fStickY = 0.0f;
        t.aHeld.clear();
        t.tAim = {};
        SetShiftState(t, false);
    }
    if (t.bPanelOpen || t.bPickerOpen)
        t.tAim = {};

    touchui::Tick();

    unsigned int bits = t.nPulseButtons;
    t.nPulseButtons = 0;

    if (t.bAltToggle)
        bits |= TOUCH_PAD_LT;
    if (t.bSkillPage2)
        bits |= TOUCH_PAD_RT;

    for (const auto& h : t.aHeld)
    {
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

    if (pEvent->type == SDL_EVENT_FINGER_UP && touchui::ScreenOpen())   // the button that opened the screen, let go of over it
        t.aHeld.erase(std::remove_if(t.aHeld.begin(), t.aHeld.end(), [fid](const auto& h) { return h.nFinger == fid; }), t.aHeld.end());
    if (!t.bPickerOpen && touchui::Finger(pEvent->type, fid, x, y))   // a full screen takes every touch
        return 1;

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
                t.nQuickBind = -1;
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
            if (t.nQuickBind < 0 && PointInRect(x, y, t.tPickerClear))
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
                    if (t.nQuickBind >= 0)   // the skill tree's Quick Bind: this slot takes the skill
                    {
                        t.nPendingBindSlot = t.nPickerSlot;
                        t.nPendingBindSkillId = t.aHotkeySkills[t.nPickerSlot] = t.nQuickBind;
                        t.nQuickBind = -1;
                        t.bPickerOpen = false;
                    }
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
            if (t.tAim.bHeld && t.tAim.nFinger == fid)
            {
                TouchState::SkillAim& a = t.tAim;
                a.x = x, a.y = y;
                a.bDragged = a.bDragged || !PointInCircle(x, y, a.cx, a.cy, a.r * 0.75f);
                a.bReleased = pEvent->type == SDL_EVENT_FINGER_UP;
                a.bHeld = !a.bReleased;
            }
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
                else if (h.eKind == ButtonKind::QuickSkill)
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
                case ButtonKind::UtilRunWalk:
                    IBLIS_PadKey('R', 1); IBLIS_PadKey('R', 0);
                    break;
                case ButtonKind::UtilSwap:
                    IBLIS_PadKey('W', 1); IBLIS_PadKey('W', 0);
                    break;
                case ButtonKind::StandStill:
                    t.bStandStill = !t.bStandStill;
                    break;
                case ButtonKind::Bar:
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
                    touchui::Ask(4);
                    break;
                case ButtonKind::UtilChar:
                    touchui::Ask(2);
                    break;
                case ButtonKind::UtilInv:
                    touchui::Ask(1);
                    break;
                case ButtonKind::UtilMap:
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
                t.aHeld.push_back({ fid, r.eKind, r.nIndex, SDL_GetTicks() });
                return 1;
            }
        }


        for (const auto& c : t.aCircles)
        {
            if (PointInCircle(x, y, c.cx, c.cy, c.r * 1.15f))
            {
                if (c.eKind == ButtonKind::Interact)
                {
                    t.bPendingInteract = true;
                }
                else if (c.eKind == ButtonKind::QuickSkill)
                {
                    const int slot = c.nIndex + (t.bSkillPage2 ? 4 : 0);
                    if (t.aHotkeySkills[slot] >= 0)   // the drag counts from where the thumb landed
                        t.tAim = { true, true, false, false, fid, slot, x, y, c.r, x, y, SDL_GetTicks() };
                }
                else if (c.eKind == ButtonKind::SkillPage)
                {
                    t.bSkillPage2 = !t.bSkillPage2;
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
                t.aHeld.push_back({ fid, c.eKind, c.nIndex, SDL_GetTicks() });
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

void TouchScriptStep(SDL_Renderer* pRenderer);   // TouchScript.cpp

extern "C" void IBLIS_TouchRender(SDL_Renderer* pRenderer)
{
    if (!IBLIS_TouchEnabled() || !pRenderer)
        return;
    struct Script { SDL_Renderer* p; ~Script() { TouchScriptStep(p); } } tScript{ pRenderer };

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
    }

    t.fScreenW = static_cast<float>(rw);
    t.fScreenH = static_cast<float>(rh);

    SDL_Rect tSafe = { 0, 0, rw, rh };   // clear of a notch or a rounded corner
    SDL_GetRenderSafeArea(pRenderer, &tSafe);
    touchui::BeginDraw(pRenderer, t.fScreenW, t.fScreenH);
    t.fSafeX = static_cast<float>(std::max(tSafe.x, rw - tSafe.x - tSafe.w));
    RebuildLayout(t);
    if (t.bInGame)
        touchui::DrawScreen(static_cast<float>(tSafe.x), static_cast<float>(tSafe.x + tSafe.w));
    if (t.bInGame && touchui::ScreenOpen() && !t.bPickerOpen)
        return;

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

    if (!t.bPanelOpen && !t.bPickerOpen)
    {
        DrawAim(pRenderer);
        DrawStatus(t);
        DrawBar(t);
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
            fill = { held ? 0.40f : 0.22f, held ? 0.28f : 0.15f, 0.06f, 0.92f };
            outerRing = { 0.98f, 0.78f, 0.38f, 0.96f };
        }
        else if (c.eKind == ButtonKind::PanelActUse)
        {
            fill = { 0.10f, 0.24f, held ? 0.64f : 0.46f, 0.88f };
            outerRing = { 0.56f, 0.80f, 0.98f, 0.95f };
        }
        else if (c.eKind == ButtonKind::SkillPage)
        {
            fill = { 0.14f, 0.12f, 0.10f, held ? 0.90f : 0.68f };
            outerRing = { 0.75f, 0.66f, 0.46f, 0.85f };
        }

        if (c.eKind == ButtonKind::QuickSkill && t.aHotkeySkills[c.nIndex + (t.bSkillPage2 ? 4 : 0)] < 0)   // an empty slot keeps back
        {
            fill.a *= 0.55f;
            outerRing.a *= 0.45f;
            innerRing.a = 0;
        }
        DrawFilledCircle(pRenderer, c.cx, c.cy, c.r, fill);
        DrawCircleRing(pRenderer, c.cx, c.cy, c.r, held ? 4.0f : 3.0f, outerRing);
        DrawCircleRing(pRenderer, c.cx, c.cy, c.r - 5.0f, 1.5f, innerRing);

        if (c.eKind == ButtonKind::Attack)
        {
            if (touchui::Int("skill.icon", t.nLeftSkillId, -1) >= 0)
                DrawSkill(t.nLeftSkillId, c.cx, c.cy, c.r - 6.0f);
            else
                DrawSwordIcon(pRenderer, c.cx, c.cy, c.r * 0.80f, { 0.96f, 0.94f, 0.88f, 0.95f }, { 0.95f, 0.76f, 0.34f, 0.98f });
            DrawCircleRing(pRenderer, c.cx, c.cy, c.r, c.r * (held ? 0.10f : 0.07f), outerRing, 56);
        }
        else if (c.eKind == ButtonKind::Interact)
        {
            DrawInteractIcon(pRenderer, c.cx, c.cy - c.r * 0.22f, c.r * 0.64f, t.nInteractKind);
            DrawCenteredText(pRenderer, c.cx, c.cy + c.r * 0.28f, c.szLabel, txtScale * 0.64f, 236, 255, 240, 255);
            const touchui::Str& sName = touchui::Text("interact");
            touchui::Label(touchui::FONT_BODY, 24, c.cx, c.cy + c.r + touchui::U(16), sName.empty() ? touchui::Ascii(t.szInteractName) : sName, touchui::kWhite, 0);
        }
        else if (c.eKind == ButtonKind::QuickSkill)
        {
            const int slot = c.nIndex + (t.bSkillPage2 ? 4 : 0);
            const int nSkillId = t.aHotkeySkills[slot];
            if (nSkillId < 0)
            {
                const float ps = c.r * 0.30f;
                const float pt = std::max(2.5f, c.r * 0.06f);
                SDL_FColor pCol = { 0.85f, 0.74f, 0.48f, 0.45f };
                DrawQuad(pRenderer, c.cx - ps, c.cy - pt, c.cx + ps, c.cy - pt, c.cx + ps, c.cy + pt, c.cx - ps, c.cy + pt, pCol);
                DrawQuad(pRenderer, c.cx - pt, c.cy - ps, c.cx + pt, c.cy - ps, c.cx + pt, c.cy + ps, c.cx - pt, c.cy + ps, pCol);
            }
            else
            {
                DrawSkill(nSkillId, c.cx, c.cy, c.r - 5.0f);
                DrawCircleRing(pRenderer, c.cx, c.cy, c.r, c.r * (held ? 0.13f : 0.08f), outerRing, 48);
            }
        }
        else
        {
            DrawCenteredText(pRenderer, c.cx, c.cy, c.szLabel, txtScale * 0.64f, 248, 236, 204, 248);
        }
    }

    // 3. Top-right utility / panel action pills + Cell-Step D-Pad
    for (const auto& r : t.aRects)
    {
        if (t.bPickerOpen)
            break;
        const bool bBadge = (r.eKind == ButtonKind::UtilChar && (t.nPanelFlags & TOUCH_PANEL_NEW_STATS))
                         || (r.eKind == ButtonKind::UtilSkillTree && (t.nPanelFlags & TOUCH_PANEL_NEW_SKILLS));
        const bool active = IsButtonHeld(t, r.eKind, r.nIndex)
            || (r.eKind == ButtonKind::UtilAlt && t.bAltToggle)
            || (r.eKind == ButtonKind::StandStill && t.bStandStill)
            || (r.eKind == ButtonKind::PanelShift && t.bShiftToggle)
            || (r.eKind == ButtonKind::PanelModeTap && t.nPanelMouseMode == TOUCH_MOUSE_LEFT)
            || (r.eKind == ButtonKind::PanelModeUse && t.nPanelMouseMode == TOUCH_MOUSE_RIGHT)
            || (r.eKind == ButtonKind::PanelModeLook && t.nPanelMouseMode == TOUCH_MOUSE_HOVER);

        if (DrawBarPart(pRenderer, t, r, active))
            continue;

        const int nIcon = t.bPanelOpen ? -1 : r.eKind == ButtonKind::UtilChar ? 0 : r.eKind == ButtonKind::UtilInv ? 2 : r.eKind == ButtonKind::UtilSkillTree ? 4
                        : r.eKind == ButtonKind::UtilMap ? 8 : r.eKind == ButtonKind::UtilEsc ? 14 : -1;
        if (nIcon < 0 && r.eKind != ButtonKind::UtilAlt)
            touchui::Button(r.rect, touchui::Ascii(r.szLabel), active ? touchui::Color{ 255, 206, 120 } : touchui::Color{ 214, 208, 198 });
        else
        {
            touchui::Stone(r.rect, active || bBadge ? touchui::Color{ 255, 206, 128 } : touchui::Color{ 150, 146, 140 });
            touchui::Outline(r.rect, active || bBadge ? touchui::kGold : touchui::Color{ 92, 78, 52 }, touchui::U(4));
            const float fIcon = r.rect.h * 0.62f, ix = r.rect.x + (r.rect.w - fIcon) * 0.5f, iy = r.rect.y + (r.rect.h - fIcon) * 0.5f;
            if (nIcon >= 0)
                touchui::Art("panel\\minipanelbtn", nIcon + (active ? 1 : 0), { ix, iy, fIcon, fIcon });
            else   // the names of what lies on the ground
                touchui::Art("panel\\goldcoinbtn", t.bAltToggle ? 1 : 0, { ix, iy, fIcon, fIcon });
        }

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
        using namespace touchui;
        const Color kLit = { 255, 214, 140 }, kPlain = { 200, 196, 188 };
        Fill({ 0, 0, t.fScreenW, t.fScreenH }, { 0, 0, 0 }, 178);
        Panel(t.tPickerPanel);

        const int barOffset = (t.nPickerSlot >= 4) ? 4 : 0;
        Label(FONT_TITLE, 36, t.aPickerTabs[0].x + U(56), (t.tPickerPanel.y + t.aPickerTabs[0].y) * 0.5f,
              t.nQuickBind >= 0 ? Ascii("Tap a slot for ") + SkillName(t.nQuickBind, "this skill")
                                : Ascii(barOffset ? "Quick skills, bar II" : "Quick skills, bar I"), kGold);
        Button(t.tPickerBarToggle, Ascii(barOffset ? "Show bar I" : "Show bar II"), kPlain);

        // a name beside its icon, as large as fits
        auto Skill = [&](const SDL_FRect& r, int nSkillId, const Str& s, bool bLit) {
            Stone(r, bLit ? kLit : Color{ 120, 116, 110 });
            Outline(r, bLit ? kGold : Color{ 92, 78, 52 }, U(3));
            const float fIcon = std::min(r.h * 0.40f, U(48)), fRoom = r.w - fIcon * 2 - U(36);
            if (nSkillId >= 0)
                DrawSkill(nSkillId, r.x + fIcon + U(12), r.y + r.h * 0.5f, fIcon);
            float fSize = 26;
            while (fSize > 14 && TextWidth(FONT_BODY, fSize, s) > fRoom)
                fSize -= 1;
            Label(FONT_BODY, fSize, r.x + fIcon * 2 + U(24), r.y + r.h * 0.5f, s, kWhite);
        };
        for (int i = 0; i < 4; ++i)
        {
            const int slot = barOffset + i;
            Skill(t.aPickerTabs[i], t.aHotkeySkills[slot], Format("%d: ", slot + 1) + SkillName(t.aHotkeySkills[slot], "empty"), slot == t.nPickerSlot && t.nQuickBind < 0);
        }
        for (const auto& item : t.aPickerItems)
            Skill(item.rect, item.nSkillId, SkillName(item.nSkillId, item.szName), item.nSkillId == t.aHotkeySkills[t.nPickerSlot]);
        if (t.nPickerTotalPages > 1)
        {
            Button(t.tPickerPrev, Ascii("Back"), kPlain);
            Button(t.tPickerNext, Ascii("Next"), kPlain);
        }
        if (t.nQuickBind < 0)
            Button(t.tPickerClear, Ascii("Clear slot"), { 255, 130, 110 });
        Button(t.tPickerDone, Ascii(t.nQuickBind >= 0 ? "Cancel" : "Done"), kLit);
    }
}
