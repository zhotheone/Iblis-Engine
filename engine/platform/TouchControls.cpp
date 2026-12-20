// Iblis Engine: Mobile ARPG touch UI for Android (and optional -touch testing on Linux).
//
// Designed for phone screens (e.g. 20:9 high-DPI landscape):
//   - Left: floating/anchored translucent Diablo-gold movement thumbstick with directional chevrons and 80% run ring.
//   - Right: large Attack/Interact medallion (sword icon, IBLIS_PAD_A) surrounded by a thumb-swept arc of 4 Quick
//     Skill medallions (F1-F4 -> IBLIS_PAD_X, Y, LB, RB) + dedicated "SET" button to open the multi-slot Skill
//     Assignment Sheet (also opens on tapping an unassigned '+' slot or long-pressing any slot).
//   - Belt: 4 flask-icon potion buttons (1-4 -> Belt columns 1-4) positioned cleanly beside the right arc.
//   - Top-right bar: generously sized mobile pills for ALT (loot labels), MAP, CHR, SKL, INV, ESC.
//   - Panel mode (Inventory / Stash / Shop / Skill Tree / Character): combat controls auto-hide and a large 4-pill
//     bar appears: TAP (left-click), USE (right-click), LOOK (hover-only to inspect tooltips!), and CLOSE (ESC).
//   - Menus / Character Creation: clean direct touch + prominent KEYBOARD toggle pill in top-right.

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

extern "C" const char* IBLIS_CommandLine();
extern "C" void IBLIS_PadKey(int nVirtualKey, int bDown);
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
};

// Mouse action mode returned via *pOutMouseAction from IBLIS_TouchHandleEvent:
//   0 = left click, 1 = right click, 2 = hover-only (no button press, for reading tooltips)
enum TouchMouseAction : int
{
    TOUCH_MOUSE_LEFT = 0,
    TOUCH_MOUSE_RIGHT = 1,
    TOUCH_MOUSE_HOVER = 2,
};

namespace
{
constexpr float kPi = 3.14159265f;
constexpr uint64_t kLongPressMs = 420;
constexpr int kMaxLearntSkills = 64;

struct SkillEntry
{
    int nId;
    char szName[32];
};

enum class ButtonKind
{
    Attack,
    QuickSkill,    // index 0..3 -> F1..F4
    QuickBind,     // opens multi-slot Skill Assignment Sheet
    Potion,        // index 0..3 -> Belt 1..4
    UtilInv,
    UtilSkillTree,
    UtilChar,
    UtilMap,
    UtilAlt,
    UtilEsc,
    PanelModeTap,
    PanelModeUse,
    PanelModeLook,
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
    int aHotkeySkills[4] = { -1, -1, -1, -1 };
    std::vector<SkillEntry> aLearntSkills;

    int nPendingBindSlot = -1;
    int nPendingBindSkillId = -1;

    // Virtual thumbstick
    bool bStickActive = false;
    SDL_FingerID nStickFinger = 0;
    float fStickOriginX = 0.0f, fStickOriginY = 0.0f;
    float fStickCurX = 0.0f, fStickCurY = 0.0f;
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
    int nPanelMouseMode = TOUCH_MOUSE_LEFT;   // 0=TAP, 1=USE(RMB), 2=LOOK(hover)
    unsigned int nPulseButtons = 0;

    // Multi-slot Skill Assignment Sheet
    bool bPickerOpen = false;
    int nPickerSlot = 0;
    SDL_FRect aPickerTabs[4] = {};
    std::vector<PickerItem> aPickerItems;
    SDL_FRect tPickerPanel = {};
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

// Split a skill name into 1 or 2 compact lines that fit neatly inside a skill medallion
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

void RebuildLayout(TouchState& t)
{
    t.aCircles.clear();
    t.aRects.clear();

    const float w = t.fScreenW;
    const float h = t.fScreenH;
    const float unit = std::min(w, h);
    const float safeX = std::clamp(w * 0.032f, 24.0f, 84.0f);
    const float safeTop = std::clamp(h * 0.028f, 16.0f, 36.0f);
    const float safeBot = std::clamp(h * 0.040f, 22.0f, 48.0f);

    t.fStickRadius = std::clamp(unit * 0.145f, 76.0f, 155.0f);

    // Generous mobile-friendly top-right pill buttons (>= 64px tall on 1080p)
    const float pillH = std::clamp(unit * 0.072f, 44.0f, 78.0f);
    const float pillW = pillH * 1.48f;
    const float gap = pillH * 0.20f;
    float rx = w - safeX;

    auto AddPill = [&](ButtonKind k, const char* lbl, float widthMul = 1.0f) {
        const float pw = pillW * widthMul;
        rx -= pw;
        t.aRects.push_back({ k, 0, { rx, safeTop, pw, pillH }, lbl });
        rx -= gap;
    };

    if (!t.bInGame)
    {
#ifdef __ANDROID__
        AddPill(ButtonKind::UtilKeyboard, "KEYBOARD", 1.85f);
#endif
        return;
    }

    if (t.bPanelOpen)
    {
        // Panel open: big, crystal-clear touch action bar for Inventory / Shop / Stash / Skill Tree
        AddPill(ButtonKind::UtilEsc, "CLOSE", 1.35f);
        AddPill(ButtonKind::PanelModeLook, "LOOK", 1.22f);
        AddPill(ButtonKind::PanelModeUse, "USE", 1.15f);
        AddPill(ButtonKind::PanelModeTap, "TAP", 1.15f);
        return;
    }

    // In-game top-right utility bar
    AddPill(ButtonKind::UtilEsc, "MENU", 1.18f);
    AddPill(ButtonKind::UtilInv, "INV", 1.02f);
    AddPill(ButtonKind::UtilSkillTree, "SKL", 1.02f);
    AddPill(ButtonKind::UtilChar, "CHR", 1.02f);
    AddPill(ButtonKind::UtilMap, "MAP", 1.02f);
    AddPill(ButtonKind::UtilAlt, "LOOT", 1.12f);

    // Right-side ARPG combat cluster (ergonomic thumb arc)
    const float atkR = std::clamp(unit * 0.110f, 58.0f, 118.0f);
    const float atkX = w - safeX - atkR * 1.12f;
    const float atkY = h - safeBot - atkR * 1.08f;
    t.aCircles.push_back({ ButtonKind::Attack, 0, atkX, atkY, atkR, "ATK" });

    // 4 Quick Skill medallions in a natural quarter-circle arc around Attack
    const float qR = atkR * 0.65f;
    const float arcR = atkR + qR * 1.32f;
    const float aAngles[4] = { 176.0f, 208.0f, 240.0f, 272.0f };
    static const char* kQuickDefault[4] = { "F1", "F2", "F3", "F4" };
    for (int i = 0; i < 4; ++i)
    {
        const float rad = aAngles[i] * kPi / 180.0f;
        const float qx = atkX + std::cos(rad) * arcR;
        const float qy = atkY + std::sin(rad) * arcR;
        t.aCircles.push_back({ ButtonKind::QuickSkill, i, qx, qy, qR, kQuickDefault[i] });
    }

    // Dedicated small "SET" button just above Q4/Q3 so skill assignment is immediately discoverable
    const float setR = qR * 0.56f;
    const float setX = atkX - arcR * 0.92f;
    const float setY = atkY - arcR * 0.88f;
    t.aCircles.push_back({ ButtonKind::QuickBind, 0, setX, setY, setR, "SET" });

    // 4 Belt Potion flasks arranged cleanly along the bottom, to the left of the skill arc
    const float potR = std::clamp(unit * 0.052f, 30.0f, 56.0f);
    const float potGap = potR * 2.28f;
    const float potY = h - safeBot - potR * 1.05f;
    const float rightEdgeOfPots = atkX - arcR - qR * 1.15f - potR * 0.6f;
    const float potStartX = std::max(w * 0.34f, rightEdgeOfPots - potGap * 3.0f);
    static const char* kPotLabels[4] = { "1", "2", "3", "4" };
    for (int i = 0; i < 4; ++i)
    {
        t.aCircles.push_back({ ButtonKind::Potion, i, potStartX + i * potGap, potY, potR, kPotLabels[i] });
    }
}

void RebuildPicker(TouchState& t)
{
    t.aPickerItems.clear();
    const float w = t.fScreenW;
    const float h = t.fScreenH;
    const float pw = std::min(w * 0.82f, 1180.0f);
    const float ph = std::min(h * 0.82f, 760.0f);
    t.tPickerPanel = { (w - pw) * 0.5f, (h - ph) * 0.5f, pw, ph };

    const float pad = std::clamp(ph * 0.032f, 16.0f, 28.0f);
    const float headerH = std::clamp(ph * 0.09f, 44.0f, 64.0f);
    const float tabH = std::clamp(ph * 0.10f, 48.0f, 68.0f);
    const float footerH = std::clamp(ph * 0.11f, 54.0f, 74.0f);

    // 4 Slot Tabs (F1..F4) across the top so you can bind all 4 quick buttons in one visit
    const float tabGap = 10.0f;
    const float tabW = (pw - pad * 2.0f - tabGap * 3.0f) / 4.0f;
    const float tabY = t.tPickerPanel.y + headerH;
    for (int i = 0; i < 4; ++i)
        t.aPickerTabs[i] = { t.tPickerPanel.x + pad + i * (tabW + tabGap), tabY, tabW, tabH };

    const float btnW = std::clamp(pw * 0.22f, 140.0f, 220.0f);
    const float btnH = footerH - 12.0f;
    const float btnY = t.tPickerPanel.y + ph - footerH + 4.0f;
    t.tPickerClear = { t.tPickerPanel.x + pad, btnY, btnW, btnH };
    t.tPickerDone = { t.tPickerPanel.x + pw - btnW - pad, btnY, btnW, btnH };

    // Big touch-friendly skill grid
    const int cols = 3;
    const float gridX = t.tPickerPanel.x + pad;
    const float gridY = tabY + tabH + pad * 0.7f;
    const float gridW = pw - pad * 2.0f;
    const float gridH = (btnY - pad * 0.6f) - gridY;
    const float cellGap = 10.0f;
    const float cellW = (gridW - cellGap * (cols - 1)) / cols;
    const float cellH = std::clamp(gridH / 5.0f - cellGap, 48.0f, 76.0f);

    int rows = std::max(1, static_cast<int>((gridH + cellGap) / (cellH + cellGap)));
    int maxVisible = cols * rows;
    int count = std::min<int>(static_cast<int>(t.aLearntSkills.size()), maxVisible);
    for (int i = 0; i < count; ++i)
    {
        int r = i / cols;
        int c = i % cols;
        PickerItem item = {};
        item.nSkillId = t.aLearntSkills[i].nId;
        std::strncpy(item.szName, t.aLearntSkills[i].szName, sizeof(item.szName) - 1);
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
    case ButtonKind::UtilInv: return TOUCH_PAD_BACK;
    case ButtonKind::UtilEsc: return TOUCH_PAD_START;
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

// Vector diagonal sword icon for the Attack button
void DrawSwordIcon(SDL_Renderer* pR, float cx, float cy, float s, SDL_FColor blade, SDL_FColor hilt)
{
    // Diagonal blade from bottom-left to top-right
    const float b1x = cx - s * 0.20f, b1y = cy + s * 0.20f;
    const float b2x = cx + s * 0.42f, b2y = cy - s * 0.42f;
    const float w = s * 0.11f;
    DrawQuad(pR, b1x - w, b1y - w, b2x - w * 0.6f, b2y - w * 0.6f, b2x + w * 0.6f, b2y + w * 0.6f, b1x + w, b1y + w, blade);
    // Tip
    DrawTri(pR, b2x - w * 0.6f, b2y - w * 0.6f, cx + s * 0.56f, cy - s * 0.56f, b2x + w * 0.6f, b2y + w * 0.6f, blade);
    // Crossguard
    const float gx = cx - s * 0.22f, gy = cy + s * 0.22f;
    const float gw = s * 0.26f, gt = s * 0.06f;
    DrawQuad(pR, gx - gw - gt, gy - gw + gt, gx + gw - gt, gy + gw + gt, gx + gw + gt, gy + gw - gt, gx - gw + gt, gy - gw - gt, hilt);
    // Grip + pommel
    const float hx = cx - s * 0.46f, hy = cy + s * 0.46f;
    const float hw = s * 0.06f;
    DrawQuad(pR, gx - hw, gy - hw, hx - hw, hy - hw, hx + hw, hy + hw, gx + hw, gy + hw, hilt);
    DrawFilledCircle(pR, hx, hy, s * 0.10f, hilt, 12);
}

// Vector potion flask icon for belt slots 1..4
void DrawFlaskIcon(SDL_Renderer* pR, float cx, float cy, float s, SDL_FColor liquid)
{
    // Flask body
    DrawFilledCircle(pR, cx, cy + s * 0.14f, s * 0.36f, liquid, 20);
    DrawCircleRing(pR, cx, cy + s * 0.14f, s * 0.38f, 2.0f, { 0.90f, 0.84f, 0.70f, 0.85f }, 20);
    // Neck & rim
    SDL_FColor glass = { 0.85f, 0.80f, 0.68f, 0.85f };
    DrawQuad(pR, cx - s * 0.12f, cy - s * 0.42f, cx + s * 0.12f, cy - s * 0.42f,
             cx + s * 0.14f, cy - s * 0.14f, cx - s * 0.14f, cy - s * 0.14f, glass);
    DrawQuad(pR, cx - s * 0.18f, cy - s * 0.46f, cx + s * 0.18f, cy - s * 0.46f,
             cx + s * 0.18f, cy - s * 0.36f, cx - s * 0.18f, cy - s * 0.36f, { 0.95f, 0.82f, 0.48f, 0.95f });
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
} // namespace

extern "C" int IBLIS_TouchEnabled()
{
    TouchState& t = State();
    if (t.nEnabled < 0)
        t.nEnabled = HasTouchFlag() ? 1 : 0;
    return t.nEnabled;
}

extern "C" void IBLIS_TouchSyncGameState(int bPanelOpen, const int aHotkeySkills[4],
                                         const int* pSkillIds, const char (*pSkillNames)[32], int nSkillCount,
                                         int* pBindSlotOut, int* pBindSkillIdOut)
{
    TouchState& t = State();
    std::lock_guard<std::mutex> guard(t.lock);
    t.nLastGameSyncMs = SDL_GetTicks();
    t.bInGame = true;
    t.bPanelOpen = bPanelOpen != 0;
    if (aHotkeySkills)
    {
        for (int i = 0; i < 4; ++i)
            t.aHotkeySkills[i] = aHotkeySkills[i];
    }
    if (pSkillIds && pSkillNames && nSkillCount >= 0)
    {
        int n = std::min(nSkillCount, kMaxLearntSkills);
        t.aLearntSkills.resize(n);
        for (int i = 0; i < n; ++i)
        {
            t.aLearntSkills[i].nId = pSkillIds[i];
            std::strncpy(t.aLearntSkills[i].szName, pSkillNames[i], 31);
            t.aLearntSkills[i].szName[31] = '\0';
        }
    }
    if (pBindSlotOut && pBindSkillIdOut)
    {
        *pBindSlotOut = t.nPendingBindSlot;
        *pBindSkillIdOut = t.nPendingBindSkillId;
        t.nPendingBindSlot = -1;
        t.nPendingBindSkillId = -1;
    }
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
        t.fStickX = t.fStickY = 0.0f;
        t.aHeld.clear();
    }

    if (t.bInGame && !t.bPanelOpen && !t.bPickerOpen)
    {
        for (auto& h : t.aHeld)
        {
            if (h.eKind == ButtonKind::QuickSkill && !h.bLongPressHandled && now - h.nDownMs >= kLongPressMs)
            {
                h.bLongPressHandled = true;
                t.bPickerOpen = true;
                t.nPickerSlot = h.nIndex;
                RebuildPicker(t);
            }
        }
    }

    unsigned int bits = t.nPulseButtons;
    t.nPulseButtons = 0;

    if (t.bAltToggle)
        bits |= TOUCH_PAD_LT;

    for (const auto& h : t.aHeld)
    {
        if (h.eKind == ButtonKind::QuickSkill && h.bLongPressHandled)
            continue;
        bits |= ButtonToPadBit(h.eKind, h.nIndex);
    }

    if (pLeftX && pLeftY)
    {
        if (t.bStickActive && !t.bPickerOpen && !t.bPanelOpen)
        {
            *pLeftX = t.fStickX;
            *pLeftY = t.fStickY;
        }
    }
    if (pButtons)
        *pButtons |= bits;
    return 1;
}

// Returns 1 if consumed by virtual controls; 0 to pass through as mouse action (*pOutMouseAction: 0=LMB, 1=RMB, 2=HOVER).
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

    // 1. Multi-slot Skill Assignment Sheet modal
    if (t.bPickerOpen)
    {
        if (pEvent->type == SDL_EVENT_FINGER_UP)
        {
            t.aHeld.erase(std::remove_if(t.aHeld.begin(), t.aHeld.end(), [fid](const auto& h) { return h.nFinger == fid; }), t.aHeld.end());
            if (PointInRect(x, y, t.tPickerDone) || !PointInRect(x, y, t.tPickerPanel))
            {
                t.bPickerOpen = false;
                return 1;
            }
            if (PointInRect(x, y, t.tPickerClear))
            {
                t.nPendingBindSlot = t.nPickerSlot;
                t.nPendingBindSkillId = -1;
                t.aHotkeySkills[t.nPickerSlot] = -1;
                return 1;
            }
            for (int i = 0; i < 4; ++i)
            {
                if (PointInRect(x, y, t.aPickerTabs[i]))
                {
                    t.nPickerSlot = i;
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

    // 2. Active thumbstick tracking
    if (t.bStickActive && t.nStickFinger == fid)
    {
        if (pEvent->type == SDL_EVENT_FINGER_UP)
        {
            t.bStickActive = false;
            t.fStickX = t.fStickY = 0.0f;
        }
        else
        {
            float dx = x - t.fStickOriginX;
            float dy = y - t.fStickOriginY;
            float dist = std::sqrt(dx * dx + dy * dy);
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
                    RebuildPicker(t);
                }
                else if (h.eKind == ButtonKind::QuickSkill && !h.bLongPressHandled && t.aHotkeySkills[h.nIndex] < 0)
                {
                    t.bPickerOpen = true;
                    t.nPickerSlot = h.nIndex;
                    RebuildPicker(t);
                }
            }
            return 1;
        }
    }

    // 4. Direct mouse pass-through finger tracking
    if (t.bMouseFingerActive && t.nMouseFinger == fid)
    {
        if (pOutMouseAction) *pOutMouseAction = t.nMouseFingerAction;
        if (pEvent->type == SDL_EVENT_FINGER_UP)
            t.bMouseFingerActive = false;
        return 0;
    }

    // 5. New finger down: hit-test utility pills, circular buttons, then left thumbstick zone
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
                case ButtonKind::PanelModeTap:
                    t.nPanelMouseMode = TOUCH_MOUSE_LEFT;
                    break;
                case ButtonKind::PanelModeUse:
                    t.nPanelMouseMode = TOUCH_MOUSE_RIGHT;
                    break;
                case ButtonKind::PanelModeLook:
                    t.nPanelMouseMode = TOUCH_MOUSE_HOVER;
                    break;
                case ButtonKind::UtilSkillTree:
                    IBLIS_PadKey('T', 1);
                    IBLIS_PadKey('T', 0);
                    break;
                case ButtonKind::UtilChar:
                    IBLIS_PadKey('C', 1);
                    IBLIS_PadKey('C', 0);
                    break;
                case ButtonKind::UtilMap:
                    IBLIS_PadKey(0x09 /* VK_TAB */, 1);
                    IBLIS_PadKey(0x09 /* VK_TAB */, 0);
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

        for (const auto& c : t.aCircles)
        {
            if (PointInCircle(x, y, c.cx, c.cy, c.r * 1.15f))
            {
                t.aHeld.push_back({ fid, c.eKind, c.nIndex, SDL_GetTicks(), false });
                return 1;
            }
        }

        if (t.bInGame && !t.bPanelOpen && !t.bStickActive && x < t.fScreenW * 0.42f && y > t.fScreenH * 0.22f)
        {
            const float margin = t.fStickRadius * 0.90f;
            t.bStickActive = true;
            t.nStickFinger = fid;
            t.fStickOriginX = std::clamp(x, margin, t.fScreenW * 0.40f);
            t.fStickOriginY = std::clamp(y, t.fScreenH * 0.30f, t.fScreenH - margin);
            t.fStickCurX = t.fStickOriginX;
            t.fStickCurY = t.fStickOriginY;
            t.fStickX = t.fStickY = 0.0f;
            return 1;
        }

        t.bMouseFingerActive = true;
        t.nMouseFinger = fid;
        t.nMouseFingerAction = (t.bInGame && t.bPanelOpen) ? t.nPanelMouseMode : TOUCH_MOUSE_LEFT;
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
    }

    t.fScreenW = static_cast<float>(rw);
    t.fScreenH = static_cast<float>(rh);
    RebuildLayout(t);

    SDL_SetRenderDrawBlendMode(pRenderer, SDL_BLENDMODE_BLEND);
    const float unit = std::min(t.fScreenW, t.fScreenH);
    const float txtScale = std::clamp(unit / 420.0f, 1.4f, 3.0f);

    // Menus / Character Select: only render the KEYBOARD pill
    if (!t.bInGame)
    {
        for (const auto& r : t.aRects)
        {
            SDL_SetRenderDrawColor(pRenderer, 20, 17, 14, 200);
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
        const float safeX = std::clamp(t.fScreenW * 0.032f, 24.0f, 84.0f);
        const float safeBot = std::clamp(t.fScreenH * 0.040f, 22.0f, 48.0f);
        const float restX = safeX + t.fStickRadius * 1.15f;
        const float restY = t.fScreenH - safeBot - t.fStickRadius * 1.05f;
        const float ox = t.bStickActive ? t.fStickOriginX : restX;
        const float oy = t.bStickActive ? t.fStickOriginY : restY;
        const float kx = t.bStickActive ? t.fStickCurX : ox;
        const float ky = t.bStickActive ? t.fStickCurY : oy;
        const float alpha = t.bStickActive ? 0.72f : 0.36f;

        // Soft backdrop + double gold ring + 80% run ring
        DrawFilledCircle(pRenderer, ox, oy, t.fStickRadius, { 0.05f, 0.04f, 0.03f, alpha * 0.62f });
        DrawCircleRing(pRenderer, ox, oy, t.fStickRadius, 3.5f, { 0.82f, 0.67f, 0.36f, alpha });
        DrawCircleRing(pRenderer, ox, oy, t.fStickRadius * 0.80f, 1.5f, { 0.82f, 0.67f, 0.36f, alpha * 0.32f });

        // 4 subtle directional chevrons (N/S/E/W)
        const float chD = t.fStickRadius * 0.70f;
        const float chS = t.fStickRadius * 0.09f;
        SDL_FColor chCol = { 0.90f, 0.78f, 0.48f, alpha * 0.55f };
        DrawTri(pRenderer, ox, oy - chD - chS, ox - chS, oy - chD + chS * 0.6f, ox + chS, oy - chD + chS * 0.6f, chCol);
        DrawTri(pRenderer, ox, oy + chD + chS, ox - chS, oy + chD - chS * 0.6f, ox + chS, oy + chD - chS * 0.6f, chCol);
        DrawTri(pRenderer, ox - chD - chS, oy, ox - chD + chS * 0.6f, oy - chS, ox - chD + chS * 0.6f, oy + chS, chCol);
        DrawTri(pRenderer, ox + chD + chS, oy, ox + chD - chS * 0.6f, oy - chS, ox + chD - chS * 0.6f, oy + chS, chCol);

        // Beveled thumb knob
        const float knobR = t.fStickRadius * 0.38f;
        DrawFilledCircle(pRenderer, kx + 2.0f, ky + 3.0f, knobR, { 0.0f, 0.0f, 0.0f, alpha * 0.5f });
        DrawFilledCircle(pRenderer, kx, ky, knobR, { 0.28f, 0.22f, 0.14f, t.bStickActive ? 0.88f : 0.56f });
        DrawCircleRing(pRenderer, kx, ky, knobR, 3.0f, { 0.96f, 0.82f, 0.48f, t.bStickActive ? 0.95f : 0.60f });
        DrawFilledCircle(pRenderer, kx, ky, knobR * 0.42f, { 0.92f, 0.76f, 0.40f, t.bStickActive ? 0.85f : 0.42f });
    }

    // 2. Circular combat medallions (Attack, 4 Quick Skills, SET, 4 Belt Flasks)
    for (const auto& c : t.aCircles)
    {
        const bool held = IsButtonHeld(t, c.eKind, c.nIndex);
        // Subtle drop shadow
        DrawFilledCircle(pRenderer, c.cx + 2.0f, c.cy + 4.0f, c.r, { 0.0f, 0.0f, 0.0f, 0.42f });

        SDL_FColor fill = { 0.09f, 0.08f, 0.07f, held ? 0.88f : 0.62f };
        SDL_FColor outerRing = { 0.82f, 0.67f, 0.36f, held ? 1.0f : 0.82f };
        SDL_FColor innerRing = { 0.42f, 0.32f, 0.18f, held ? 0.80f : 0.45f };

        if (c.eKind == ButtonKind::Attack)
        {
            fill = { held ? 0.62f : 0.38f, 0.09f, 0.07f, held ? 0.92f : 0.76f };
            outerRing = { 0.98f, 0.78f, 0.38f, 0.96f };
            innerRing = { 0.72f, 0.22f, 0.16f, 0.75f };
        }
        else if (c.eKind == ButtonKind::QuickBind)
        {
            fill = { 0.14f, 0.12f, 0.10f, held ? 0.90f : 0.68f };
            outerRing = { 0.75f, 0.66f, 0.46f, 0.85f };
        }

        DrawFilledCircle(pRenderer, c.cx, c.cy, c.r, fill);
        DrawCircleRing(pRenderer, c.cx, c.cy, c.r, held ? 4.0f : 3.0f, outerRing);
        DrawCircleRing(pRenderer, c.cx, c.cy, c.r - 5.0f, 1.5f, innerRing);

        if (c.eKind == ButtonKind::Attack)
        {
            DrawSwordIcon(pRenderer, c.cx, c.cy - c.r * 0.06f, c.r * 0.88f,
                          { 0.96f, 0.94f, 0.88f, 0.95f }, { 0.95f, 0.76f, 0.34f, 0.98f });
        }
        else if (c.eKind == ButtonKind::Potion)
        {
            static const SDL_FColor kFlaskColors[4] = {
                { 0.82f, 0.14f, 0.14f, 0.88f },
                { 0.82f, 0.14f, 0.14f, 0.88f },
                { 0.16f, 0.36f, 0.88f, 0.88f },
                { 0.64f, 0.22f, 0.78f, 0.88f },
            };
            DrawFlaskIcon(pRenderer, c.cx, c.cy - c.r * 0.04f, c.r * 0.92f, kFlaskColors[c.nIndex & 3]);
            DrawCenteredText(pRenderer, c.cx, c.cy + c.r * 0.22f, c.szLabel, txtScale * 0.65f, 255, 245, 220, 245);
        }
        else if (c.eKind == ButtonKind::QuickSkill)
        {
            const int nSkillId = t.aHotkeySkills[c.nIndex];
            const char* szSkill = SkillNameById(t, nSkillId);
            if (!szSkill && nSkillId < 0)
            {
                // Clean vector '+' for unassigned quick slot
                const float ps = c.r * 0.30f;
                const float pt = std::max(2.5f, c.r * 0.06f);
                SDL_FColor pCol = { 0.85f, 0.74f, 0.48f, 0.82f };
                DrawQuad(pRenderer, c.cx - ps, c.cy - pt, c.cx + ps, c.cy - pt, c.cx + ps, c.cy + pt, c.cx - ps, c.cy + pt, pCol);
                DrawQuad(pRenderer, c.cx - pt, c.cy - ps, c.cx + pt, c.cy - ps, c.cx + pt, c.cy + ps, c.cx - pt, c.cy + ps, pCol);
            }
            else
            {
                std::string l1, l2;
                if (szSkill)
                    SplitSkillLines(szSkill, l1, l2);
                else
                    l1 = "#" + std::to_string(nSkillId);
                if (l2.empty())
                {
                    DrawCenteredText(pRenderer, c.cx, c.cy - c.r * 0.06f, l1.c_str(), txtScale * 0.68f, 252, 238, 198, 250);
                }
                else
                {
                    DrawCenteredText(pRenderer, c.cx, c.cy - c.r * 0.22f, l1.c_str(), txtScale * 0.62f, 252, 238, 198, 250);
                    DrawCenteredText(pRenderer, c.cx, c.cy + c.r * 0.12f, l2.c_str(), txtScale * 0.62f, 252, 238, 198, 250);
                }
            }
            DrawCenteredText(pRenderer, c.cx, c.cy + c.r * 0.56f, c.szLabel, txtScale * 0.52f, 200, 172, 112, 215);
        }
        else
        {
            DrawCenteredText(pRenderer, c.cx, c.cy, c.szLabel, txtScale * 0.65f, 245, 232, 198, 240);
        }
    }

    // 3. Top-right utility / panel action pills
    for (const auto& r : t.aRects)
    {
        const bool active = IsButtonHeld(t, r.eKind, r.nIndex)
            || (r.eKind == ButtonKind::UtilAlt && t.bAltToggle)
            || (r.eKind == ButtonKind::PanelModeTap && t.nPanelMouseMode == TOUCH_MOUSE_LEFT)
            || (r.eKind == ButtonKind::PanelModeUse && t.nPanelMouseMode == TOUCH_MOUSE_RIGHT)
            || (r.eKind == ButtonKind::PanelModeLook && t.nPanelMouseMode == TOUCH_MOUSE_HOVER);

        SDL_SetRenderDrawColor(pRenderer, active ? 138 : 22, active ? 96 : 19, active ? 32 : 16, active ? 235 : 190);
        SDL_RenderFillRect(pRenderer, &r.rect);
        SDL_SetRenderDrawColor(pRenderer, active ? 252 : 200, active ? 212 : 164, active ? 114 : 92, 235);
        SDL_RenderRect(pRenderer, &r.rect);
        DrawCenteredText(pRenderer, r.rect.x + r.rect.w * 0.5f, r.rect.y + r.rect.h * 0.5f,
                         r.szLabel, txtScale * 0.76f, 250, 238, 205, 250);
    }

    // 4. Multi-slot Skill Assignment Sheet modal
    if (t.bPickerOpen)
    {
        SDL_SetRenderDrawColor(pRenderer, 0, 0, 0, 175);
        SDL_FRect full = { 0, 0, t.fScreenW, t.fScreenH };
        SDL_RenderFillRect(pRenderer, &full);

        SDL_SetRenderDrawColor(pRenderer, 18, 15, 13, 246);
        SDL_RenderFillRect(pRenderer, &t.tPickerPanel);
        SDL_SetRenderDrawColor(pRenderer, 212, 174, 96, 245);
        SDL_RenderRect(pRenderer, &t.tPickerPanel);

        DrawCenteredText(pRenderer, t.tPickerPanel.x + t.tPickerPanel.w * 0.5f,
                         t.tPickerPanel.y + (t.aPickerTabs[0].y - t.tPickerPanel.y) * 0.5f,
                         "ASSIGN QUICK SKILLS", txtScale * 0.92f, 250, 218, 132, 255);

        // 4 Slot Tabs (F1..F4)
        for (int i = 0; i < 4; ++i)
        {
            const bool cur = (i == t.nPickerSlot);
            const char* szBound = SkillNameById(t, t.aHotkeySkills[i]);
            char szTab[32];
            SDL_snprintf(szTab, sizeof(szTab), "F%d: %s", i + 1, szBound ? szBound : "(empty)");
            szTab[16] = '\0';
            SDL_SetRenderDrawColor(pRenderer, cur ? 128 : 34, cur ? 88 : 30, cur ? 30 : 26, 235);
            SDL_RenderFillRect(pRenderer, &t.aPickerTabs[i]);
            SDL_SetRenderDrawColor(pRenderer, cur ? 252 : 140, cur ? 212 : 116, cur ? 114 : 74, 235);
            SDL_RenderRect(pRenderer, &t.aPickerTabs[i]);
            DrawCenteredText(pRenderer, t.aPickerTabs[i].x + t.aPickerTabs[i].w * 0.5f,
                             t.aPickerTabs[i].y + t.aPickerTabs[i].h * 0.5f,
                             szTab, txtScale * 0.68f, 250, 238, 206, 255);
        }

        if (t.aPickerItems.empty())
        {
            DrawCenteredText(pRenderer, t.tPickerPanel.x + t.tPickerPanel.w * 0.5f,
                             t.tPickerPanel.y + t.tPickerPanel.h * 0.55f,
                             "No learnt active skills yet", txtScale * 0.85f, 210, 198, 180, 235);
        }
        else
        {
            const int nBound = t.aHotkeySkills[t.nPickerSlot];
            for (const auto& item : t.aPickerItems)
            {
                const bool sel = (item.nSkillId == nBound);
                SDL_SetRenderDrawColor(pRenderer, sel ? 118 : 36, sel ? 82 : 31, sel ? 28 : 26, 238);
                SDL_RenderFillRect(pRenderer, &item.rect);
                SDL_SetRenderDrawColor(pRenderer, sel ? 252 : 152, sel ? 214 : 128, sel ? 116 : 78, 230);
                SDL_RenderRect(pRenderer, &item.rect);
                DrawCenteredText(pRenderer, item.rect.x + item.rect.w * 0.5f,
                                 item.rect.y + item.rect.h * 0.5f,
                                 item.szName, txtScale * 0.74f, 250, 240, 212, 255);
            }
        }

        // Clear Slot & Done buttons
        SDL_SetRenderDrawColor(pRenderer, 86, 30, 26, 235);
        SDL_RenderFillRect(pRenderer, &t.tPickerClear);
        SDL_SetRenderDrawColor(pRenderer, 205, 115, 92, 235);
        SDL_RenderRect(pRenderer, &t.tPickerClear);
        DrawCenteredText(pRenderer, t.tPickerClear.x + t.tPickerClear.w * 0.5f,
                         t.tPickerClear.y + t.tPickerClear.h * 0.5f,
                         "CLEAR SLOT", txtScale * 0.76f, 250, 224, 212, 255);

        SDL_SetRenderDrawColor(pRenderer, 46, 92, 42, 235);
        SDL_RenderFillRect(pRenderer, &t.tPickerDone);
        SDL_SetRenderDrawColor(pRenderer, 145, 215, 128, 235);
        SDL_RenderRect(pRenderer, &t.tPickerDone);
        DrawCenteredText(pRenderer, t.tPickerDone.x + t.tPickerDone.w * 0.5f,
                         t.tPickerDone.y + t.tPickerDone.h * 0.5f,
                         "DONE", txtScale * 0.80f, 240, 255, 232, 255);
    }
}
