// Iblis Engine: Mobile ARPG touch controls for Android (and optional -touch testing on Linux).
//
// Design follows modern mobile ARPGs (Diablo Immortal / Torchlight Infinite / Titan Quest Mobile), tailored to
// Diablo II's existing D2R-style controller layer (engine/patches/0125-controller.patch):
//   - Left side: floating/anchored virtual movement thumbstick (walk < 80%, run >= 80%, auto-targets in aim cone).
//   - Right side: large Attack/Interact button (IBLIS_PAD_A) surrounded by an ergonomic arc of 4 Quick Skill buttons
//     (F1-F4 -> IBLIS_PAD_X, Y, LB, RB) + 4 compact Belt Potion buttons (1-4 -> D-Pad).
//   - Assigning skills: tap an unassigned '+' quick button, or long-press (400 ms) any quick button, to open the
//     Skill Assign Picker showing all of the character's learnt active/aura skills. Tapping a skill binds it directly
//     to that hotkey slot (persisted in the .d2s save).
//   - Top-right utility pills: INV, SKL, CHR, MAP, ALT (toggle loot labels), ESC.
//   - Context-aware: hides combat controls on menus and when panels (Inventory/Shop/Stash/Skill Tree) are open,
//     showing a clean LMB/RMB toggle pill + ESC close pill so direct finger taps work naturally on all UI panels.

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
    QuickSkill,   // index 0..3 -> F1..F4
    Potion,       // index 0..3 -> Belt 1..4
    UtilInv,
    UtilSkillTree,
    UtilChar,
    UtilMap,
    UtilAlt,
    UtilEsc,
    UtilRmbToggle,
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

    // Screen dimensions in renderer pixels
    float fScreenW = 1280.0f;
    float fScreenH = 720.0f;

    // Game state synced each frame from Player.cpp
    uint64_t nLastGameSyncMs = 0;
    bool bInGame = false;
    bool bPanelOpen = false;
    int aHotkeySkills[4] = { -1, -1, -1, -1 };
    std::vector<SkillEntry> aLearntSkills;

    // Pending skill bind request consumed by Player.cpp
    int nPendingBindSlot = -1;
    int nPendingBindSkillId = -1;

    // Virtual thumbstick
    bool bStickActive = false;
    SDL_FingerID nStickFinger = 0;
    float fStickOriginX = 0.0f, fStickOriginY = 0.0f;
    float fStickCurX = 0.0f, fStickCurY = 0.0f;
    float fStickRadius = 90.0f;
    float fStickX = 0.0f, fStickY = 0.0f;

    // Active finger bindings to buttons
    struct HeldButton
    {
        SDL_FingerID nFinger;
        ButtonKind eKind;
        int nIndex;
        uint64_t nDownMs;
        bool bLongPressHandled;
    };
    std::vector<HeldButton> aHeld;

    // Toggles & transient pulses
    bool bAltToggle = false;
    bool bRmbMode = false;
    unsigned int nPulseButtons = 0;

    // Skill assignment picker modal
    bool bPickerOpen = false;
    int nPickerSlot = 0;
    std::vector<PickerItem> aPickerItems;
    SDL_FRect tPickerPanel = {};
    SDL_FRect tPickerCancel = {};
    SDL_FRect tPickerClear = {};

    // Direct touch -> mouse pass-through finger
    bool bMouseFingerActive = false;
    SDL_FingerID nMouseFinger = 0;
    bool bMouseFingerRight = false;

    // Cached layout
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

// Shorten skill name to fit neatly inside a circular quick button (up to 8 chars)
std::string ShortLabel(const char* szName)
{
    if (!szName || !*szName)
        return "+";
    std::string s(szName);
    if (s.size() <= 8)
        return s;
    // Try initials + first word if two words (e.g. "Fire Bolt" -> "FireBlt", "Frozen Orb" -> "FrznOrb")
    size_t sp = s.find(' ');
    if (sp != std::string::npos && sp + 1 < s.size())
    {
        std::string a = s.substr(0, std::min<size_t>(sp, 4));
        std::string b = s.substr(sp + 1, std::min<size_t>(s.size() - sp - 1, 4));
        return a + " " + b;
    }
    return s.substr(0, 8);
}

void RebuildLayout(TouchState& t)
{
    t.aCircles.clear();
    t.aRects.clear();

    const float w = t.fScreenW;
    const float h = t.fScreenH;
    const float unit = std::min(w, h);

    t.fStickRadius = std::clamp(unit * 0.135f, 56.0f, 130.0f);

    // Top-right utility pills (always accessible in-game; when panel open, show RMB toggle + ESC)
    const float pillH = std::clamp(unit * 0.055f, 26.0f, 48.0f);
    const float pillW = pillH * 1.65f;
    const float gap = pillH * 0.22f;
    const float topY = std::clamp(h * 0.025f, 10.0f, 24.0f);
    float rx = w - std::clamp(w * 0.02f, 12.0f, 28.0f);

    auto AddPill = [&](ButtonKind k, const char* lbl, float widthMul = 1.0f) {
        const float pw = pillW * widthMul;
        rx -= pw;
        t.aRects.push_back({ k, 0, { rx, topY, pw, pillH }, lbl });
        rx -= gap;
    };

    if (!t.bInGame)
    {
        // Main menu / character select: pure direct touch + a small KBD toggle pill in top-right for text fields
#ifdef __ANDROID__
        AddPill(ButtonKind::UtilKeyboard, "KBD", 1.15f);
#endif
        return;
    }

    if (t.bPanelOpen)
    {
        // Panel open (Inventory / Shop / Skill Tree / Character): direct touch on UI, plus ESC + LMB/RMB toggle
        AddPill(ButtonKind::UtilEsc, "ESC");
        AddPill(ButtonKind::UtilRmbToggle, t.bRmbMode ? "RMB" : "LMB", 1.15f);
        return;
    }

    // In-game combat utility bar (top-right)
    AddPill(ButtonKind::UtilEsc, "ESC");
    AddPill(ButtonKind::UtilInv, "INV");
    AddPill(ButtonKind::UtilSkillTree, "SKL");
    AddPill(ButtonKind::UtilChar, "CHR");
    AddPill(ButtonKind::UtilMap, "MAP");
    AddPill(ButtonKind::UtilAlt, "ALT");

    // Primary Attack button (bottom-right)
    const float atkR = std::clamp(unit * 0.105f, 44.0f, 96.0f);
    const float atkX = w - atkR * 1.45f;
    const float atkY = h - atkR * 1.38f;
    t.aCircles.push_back({ ButtonKind::Attack, 0, atkX, atkY, atkR, "ATK" });

    // 4 Quick Skill buttons in a classic mobile ARPG arc around Attack (from left-below up to top-right)
    const float qR = atkR * 0.64f;
    const float arcR = atkR + qR * 1.28f;
    // Angles in degrees (0 = right, 90 = down, 180 = left, 270 = up):
    // Spread from 178 deg (left of Attack) around to 272 deg (above Attack)
    const float aAngles[4] = { 176.0f, 208.0f, 240.0f, 272.0f };
    static const char* kQuickDefault[4] = { "F1", "F2", "F3", "F4" };
    for (int i = 0; i < 4; ++i)
    {
        const float rad = aAngles[i] * kPi / 180.0f;
        const float qx = atkX + std::cos(rad) * arcR;
        const float qy = atkY + std::sin(rad) * arcR;
        t.aCircles.push_back({ ButtonKind::QuickSkill, i, qx, qy, qR, kQuickDefault[i] });
    }

    // 4 Belt Potion buttons neatly arranged along the bottom-center-right (to the left of Attack)
    const float potR = std::clamp(unit * 0.044f, 20.0f, 42.0f);
    const float potGap = potR * 2.35f;
    const float potY = h - potR * 1.35f;
    const float potStartX = atkX - arcR - qR * 0.35f - potGap * 3.0f;
    static const char* kPotLabels[4] = { "1", "2", "3", "4" };
    for (int i = 0; i < 4; ++i)
    {
        const float px = std::max(w * 0.40f + i * potGap, potStartX + i * potGap);
        t.aCircles.push_back({ ButtonKind::Potion, i, px, potY, potR, kPotLabels[i] });
    }
}

void RebuildPicker(TouchState& t)
{
    t.aPickerItems.clear();
    const float w = t.fScreenW;
    const float h = t.fScreenH;
    const float pw = std::min(w * 0.72f, 760.0f);
    const float ph = std::min(h * 0.72f, 480.0f);
    t.tPickerPanel = { (w - pw) * 0.5f, (h - ph) * 0.5f, pw, ph };

    const float pad = 16.0f;
    const float headerH = 44.0f;
    const float footerH = 48.0f;

    t.tPickerCancel = { t.tPickerPanel.x + pw - 120.0f - pad, t.tPickerPanel.y + ph - footerH + 6.0f, 120.0f, 34.0f };
    t.tPickerClear = { t.tPickerPanel.x + pad, t.tPickerPanel.y + ph - footerH + 6.0f, 120.0f, 34.0f };

    const int cols = 3;
    const float gridX = t.tPickerPanel.x + pad;
    const float gridY = t.tPickerPanel.y + headerH + 6.0f;
    const float gridW = pw - pad * 2.0f;
    const float gridH = ph - headerH - footerH - 12.0f;
    const float cellGap = 8.0f;
    const float cellW = (gridW - cellGap * (cols - 1)) / cols;
    const float cellH = std::clamp(gridH / 5.0f - cellGap, 34.0f, 54.0f);

    int maxVisible = cols * std::max(1, static_cast<int>((gridH + cellGap) / (cellH + cellGap)));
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

void DrawFilledCircle(SDL_Renderer* pR, float cx, float cy, float r, SDL_FColor col, int segs = 32)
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

void DrawCircleRing(SDL_Renderer* pR, float cx, float cy, float rOuter, float thickness, SDL_FColor col, int segs = 36)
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
    SDL_SetRenderDrawColor(pR, 0, 0, 0, static_cast<Uint8>(a * 0.85f));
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

// Called once per game tick from PLAYER_IblisControllerUpdate (Player.cpp).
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

// Called by Gamepad.cpp inside IBLIS_PadPoll to merge virtual stick + touch buttons into IblisPad.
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

    // Check long-press on quick skill buttons to open the skill assignment picker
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
        // Don't fire a quick skill while long-press picker just opened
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

// Returns 1 if the SDL touch event was consumed by the virtual controls; 0 if it should pass through as a tap/click.
// For pass-through touches, fills *pMouseX, *pMouseY (in window pixels) and *pRightButton.
extern "C" int IBLIS_TouchHandleEvent(const SDL_Event* pEvent, int* pOutMouseX, int* pOutMouseY, int* pOutRightButton)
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
    if (pOutRightButton) *pOutRightButton = (t.bInGame && t.bPanelOpen && t.bRmbMode) ? 1 : 0;

    RebuildLayout(t);

    // 1. If the Skill Assignment Picker modal is open, capture all touches
    if (t.bPickerOpen)
    {
        if (pEvent->type == SDL_EVENT_FINGER_UP)
        {
            // Release any held button for this finger
            t.aHeld.erase(std::remove_if(t.aHeld.begin(), t.aHeld.end(), [fid](const auto& h) { return h.nFinger == fid; }), t.aHeld.end());
            if (PointInRect(x, y, t.tPickerCancel) || !PointInRect(x, y, t.tPickerPanel))
            {
                t.bPickerOpen = false;
            }
            else if (PointInRect(x, y, t.tPickerClear))
            {
                t.nPendingBindSlot = t.nPickerSlot;
                t.nPendingBindSkillId = -1;
                t.bPickerOpen = false;
            }
            else
            {
                for (const auto& item : t.aPickerItems)
                {
                    if (PointInRect(x, y, item.rect))
                    {
                        t.nPendingBindSlot = t.nPickerSlot;
                        t.nPendingBindSkillId = item.nSkillId;
                        t.bPickerOpen = false;
                        break;
                    }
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
                // If quick skill button was unassigned and tapped, open skill picker!
                if (h.eKind == ButtonKind::QuickSkill && !h.bLongPressHandled && t.aHotkeySkills[h.nIndex] < 0)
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
        if (pOutRightButton) *pOutRightButton = t.bMouseFingerRight ? 1 : 0;
        if (pEvent->type == SDL_EVENT_FINGER_UP)
            t.bMouseFingerActive = false;
        return 0;
    }

    // 5. New finger down: hit-test utility pills, circular buttons, then left thumbstick zone
    if (pEvent->type == SDL_EVENT_FINGER_DOWN)
    {
        // Utility pills
        for (const auto& r : t.aRects)
        {
            if (PointInRect(x, y, r.rect))
            {
                switch (r.eKind)
                {
                case ButtonKind::UtilAlt:
                    t.bAltToggle = !t.bAltToggle;
                    break;
                case ButtonKind::UtilRmbToggle:
                    t.bRmbMode = !t.bRmbMode;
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

        // Circular combat buttons
        for (const auto& c : t.aCircles)
        {
            if (PointInCircle(x, y, c.cx, c.cy, c.r * 1.12f))
            {
                t.aHeld.push_back({ fid, c.eKind, c.nIndex, SDL_GetTicks(), false });
                return 1;
            }
        }

        // Floating left thumbstick zone (in-game, no panel open, left 42% of screen, lower 75%)
        if (t.bInGame && !t.bPanelOpen && !t.bStickActive && x < t.fScreenW * 0.42f && y > t.fScreenH * 0.25f)
        {
            const float margin = t.fStickRadius * 0.85f;
            t.bStickActive = true;
            t.nStickFinger = fid;
            t.fStickOriginX = std::clamp(x, margin, t.fScreenW * 0.40f);
            t.fStickOriginY = std::clamp(y, t.fScreenH * 0.35f, t.fScreenH - margin);
            t.fStickCurX = t.fStickOriginX;
            t.fStickCurY = t.fStickOriginY;
            t.fStickX = t.fStickY = 0.0f;
            return 1;
        }

        // Otherwise: pass through as direct tap/click on menus, panels, or world
        t.bMouseFingerActive = true;
        t.nMouseFinger = fid;
        t.bMouseFingerRight = (t.bInGame && t.bPanelOpen && t.bRmbMode);
        if (pOutRightButton) *pOutRightButton = t.bMouseFingerRight ? 1 : 0;
        return 0;
    }

    return 0;
}

// Called right before SDL_RenderPresent in SdlVideo.cpp.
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

    if (!t.bInGame)
    {
        // Still render the small KBD pill on menus/character creation on Android
        if (!t.aRects.empty())
        {
            SDL_SetRenderDrawBlendMode(pRenderer, SDL_BLENDMODE_BLEND);
            const float unit = std::min(t.fScreenW, t.fScreenH);
            const float txtScale = std::clamp(unit / 520.0f, 1.0f, 2.2f);
            for (const auto& r : t.aRects)
            {
                SDL_SetRenderDrawColor(pRenderer, 28, 24, 20, 175);
                SDL_RenderFillRect(pRenderer, &r.rect);
                SDL_SetRenderDrawColor(pRenderer, 195, 160, 90, 220);
                SDL_RenderRect(pRenderer, &r.rect);
                DrawCenteredText(pRenderer, r.rect.x + r.rect.w * 0.5f, r.rect.y + r.rect.h * 0.5f, r.szLabel, txtScale * 0.85f, 245, 232, 198, 240);
            }
        }
        return;
    }

    SDL_SetRenderDrawBlendMode(pRenderer, SDL_BLENDMODE_BLEND);

    const float unit = std::min(t.fScreenW, t.fScreenH);
    const float txtScale = std::clamp(unit / 520.0f, 1.0f, 2.2f);

    // 1. Virtual thumbstick (when in-game and no panel open)
    if (!t.bPanelOpen)
    {
        const float restX = t.fStickRadius * 1.45f;
        const float restY = t.fScreenH - t.fStickRadius * 1.38f;
        const float ox = t.bStickActive ? t.fStickOriginX : restX;
        const float oy = t.bStickActive ? t.fStickOriginY : restY;
        const float kx = t.bStickActive ? t.fStickCurX : ox;
        const float ky = t.bStickActive ? t.fStickCurY : oy;
        const float alpha = t.bStickActive ? 0.65f : 0.30f;

        DrawFilledCircle(pRenderer, ox, oy, t.fStickRadius, { 0.08f, 0.07f, 0.06f, alpha * 0.55f });
        DrawCircleRing(pRenderer, ox, oy, t.fStickRadius, 3.0f, { 0.78f, 0.64f, 0.36f, alpha });
        // Subtle 80% run threshold ring
        DrawCircleRing(pRenderer, ox, oy, t.fStickRadius * 0.80f, 1.5f, { 0.78f, 0.64f, 0.36f, alpha * 0.35f });
        // Thumb knob
        const float knobR = t.fStickRadius * 0.38f;
        DrawFilledCircle(pRenderer, kx, ky, knobR, { 0.82f, 0.68f, 0.38f, t.bStickActive ? 0.78f : 0.42f });
        DrawCircleRing(pRenderer, kx, ky, knobR, 2.5f, { 0.98f, 0.88f, 0.62f, t.bStickActive ? 0.92f : 0.50f });
    }

    // 2. Circular combat buttons (Attack, 4 Quick Skills, 4 Belt Potions)
    for (const auto& c : t.aCircles)
    {
        const bool held = IsButtonHeld(t, c.eKind, c.nIndex);
        SDL_FColor fill = { 0.10f, 0.09f, 0.08f, held ? 0.82f : 0.54f };
        SDL_FColor ring = { 0.78f, 0.64f, 0.36f, held ? 0.96f : 0.72f };

        if (c.eKind == ButtonKind::Attack)
        {
            fill = { held ? 0.55f : 0.32f, 0.10f, 0.08f, held ? 0.88f : 0.68f };
            ring = { 0.95f, 0.76f, 0.38f, 0.92f };
        }
        else if (c.eKind == ButtonKind::Potion)
        {
            // Classic D2 potion tint hints: red, red/blue, blue, purple
            static const SDL_FColor kPotFills[4] = {
                { 0.42f, 0.10f, 0.10f, 0.58f }, { 0.42f, 0.10f, 0.10f, 0.58f },
                { 0.10f, 0.18f, 0.44f, 0.58f }, { 0.30f, 0.12f, 0.40f, 0.58f },
            };
            fill = kPotFills[c.nIndex & 3];
            if (held) fill.a = 0.88f;
        }

        DrawFilledCircle(pRenderer, c.cx, c.cy, c.r, fill);
        DrawCircleRing(pRenderer, c.cx, c.cy, c.r, held ? 3.5f : 2.5f, ring);

        if (c.eKind == ButtonKind::QuickSkill)
        {
            const int nSkillId = t.aHotkeySkills[c.nIndex];
            const char* szSkill = SkillNameById(t, nSkillId);
            std::string sLbl = szSkill ? ShortLabel(szSkill) : (nSkillId >= 0 ? ("#" + std::to_string(nSkillId)) : "+");
            DrawCenteredText(pRenderer, c.cx, c.cy - c.r * 0.06f, sLbl.c_str(), txtScale * 0.85f, 245, 228, 185, 240);
            DrawCenteredText(pRenderer, c.cx, c.cy + c.r * 0.48f, c.szLabel, txtScale * 0.65f, 190, 165, 115, 200);
        }
        else
        {
            DrawCenteredText(pRenderer, c.cx, c.cy, c.szLabel, txtScale * (c.eKind == ButtonKind::Attack ? 1.15f : 0.9f), 245, 232, 198, 240);
        }
    }

    // 3. Top-right utility pills
    for (const auto& r : t.aRects)
    {
        const bool active = IsButtonHeld(t, r.eKind, r.nIndex)
            || (r.eKind == ButtonKind::UtilAlt && t.bAltToggle)
            || (r.eKind == ButtonKind::UtilRmbToggle && t.bRmbMode);
        SDL_SetRenderDrawColor(pRenderer, active ? 130 : 28, active ? 92 : 24, active ? 32 : 20, active ? 220 : 165);
        SDL_RenderFillRect(pRenderer, &r.rect);
        SDL_SetRenderDrawColor(pRenderer, active ? 245 : 195, active ? 205 : 160, active ? 110 : 90, 220);
        SDL_RenderRect(pRenderer, &r.rect);
        DrawCenteredText(pRenderer, r.rect.x + r.rect.w * 0.5f, r.rect.y + r.rect.h * 0.5f, r.szLabel, txtScale * 0.85f, 245, 232, 198, 240);
    }

    // 4. Skill Assignment Picker Modal
    if (t.bPickerOpen)
    {
        SDL_SetRenderDrawColor(pRenderer, 0, 0, 0, 160);
        SDL_FRect full = { 0, 0, t.fScreenW, t.fScreenH };
        SDL_RenderFillRect(pRenderer, &full);

        SDL_SetRenderDrawColor(pRenderer, 22, 19, 16, 242);
        SDL_RenderFillRect(pRenderer, &t.tPickerPanel);
        SDL_SetRenderDrawColor(pRenderer, 205, 168, 92, 240);
        SDL_RenderRect(pRenderer, &t.tPickerPanel);

        char szTitle[64];
        SDL_snprintf(szTitle, sizeof(szTitle), "Assign Skill to Quick Slot F%d", t.nPickerSlot + 1);
        DrawCenteredText(pRenderer, t.tPickerPanel.x + t.tPickerPanel.w * 0.5f, t.tPickerPanel.y + 22.0f, szTitle, txtScale * 1.05f, 245, 215, 130, 255);

        if (t.aPickerItems.empty())
        {
            DrawCenteredText(pRenderer, t.tPickerPanel.x + t.tPickerPanel.w * 0.5f, t.tPickerPanel.y + t.tPickerPanel.h * 0.5f,
                             "No learnt active skills yet", txtScale, 200, 190, 175, 230);
        }
        else
        {
            const int nBound = t.aHotkeySkills[t.nPickerSlot];
            for (const auto& item : t.aPickerItems)
            {
                const bool sel = (item.nSkillId == nBound);
                SDL_SetRenderDrawColor(pRenderer, sel ? 110 : 42, sel ? 78 : 36, sel ? 28 : 30, 230);
                SDL_RenderFillRect(pRenderer, &item.rect);
                SDL_SetRenderDrawColor(pRenderer, sel ? 250 : 150, sel ? 210 : 125, sel ? 110 : 75, 220);
                SDL_RenderRect(pRenderer, &item.rect);
                DrawCenteredText(pRenderer, item.rect.x + item.rect.w * 0.5f, item.rect.y + item.rect.h * 0.5f,
                                 item.szName, txtScale * 0.85f, 245, 235, 210, 255);
            }
        }

        // Clear & Cancel buttons
        SDL_SetRenderDrawColor(pRenderer, 70, 32, 28, 225);
        SDL_RenderFillRect(pRenderer, &t.tPickerClear);
        SDL_SetRenderDrawColor(pRenderer, 190, 110, 90, 220);
        SDL_RenderRect(pRenderer, &t.tPickerClear);
        DrawCenteredText(pRenderer, t.tPickerClear.x + t.tPickerClear.w * 0.5f, t.tPickerClear.y + t.tPickerClear.h * 0.5f,
                         "Clear", txtScale * 0.9f, 245, 220, 210, 255);

        SDL_SetRenderDrawColor(pRenderer, 48, 44, 40, 225);
        SDL_RenderFillRect(pRenderer, &t.tPickerCancel);
        SDL_SetRenderDrawColor(pRenderer, 170, 150, 115, 220);
        SDL_RenderRect(pRenderer, &t.tPickerCancel);
        DrawCenteredText(pRenderer, t.tPickerCancel.x + t.tPickerCancel.w * 0.5f, t.tPickerCancel.y + t.tPickerCancel.h * 0.5f,
                         "Cancel", txtScale * 0.9f, 240, 230, 210, 255);
    }
}
