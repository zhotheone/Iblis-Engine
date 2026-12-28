// Iblis Engine: the touch interface's full screens and its drawing, shared by TouchUi.cpp and TouchControls.cpp
// (docs/TOUCH.md).
#pragma once
#include <SDL3/SDL.h>

#include <functional>
#include <string>

namespace touchui
{
using Str = std::u16string;

struct Color
{
    Uint8 r, g, b;
};
constexpr Color kWhite = { 236, 232, 220 }, kGold = { 214, 178, 104 }, kRed = { 230, 74, 62 }, kBlue = { 118, 134, 240 },
                kGrey = { 140, 136, 128 }, kInk = { 44, 30, 16 }, kGreen = { 60, 210, 70 }, kDark = { 10, 9, 8 };

enum Font
{
    FONT_BODY,    // font16, the game's text
    FONT_TITLE,   // font30, its headings
    FONT_PLAIN,   // fontformal11, small print
    FONT_COUNT
};

// What the game handed over at its last update (IBLIS_TouchUiInt / IBLIS_TouchUiText)
int Int(const char* szKey, int nIndex = 0, int nDefault = 0);
bool Has(const char* szKey);
const Str& Text(const char* szKey, int nIndex = 0);
Str Ascii(const char* sz);
Str Format(const char* szFormat, ...);

// Drawing. Sizes are the phone's pixels; U() is one 1080th of its height.
void BeginDraw(SDL_Renderer* pRenderer, float fWidth, float fHeight);
float U(float f);
void Fill(const SDL_FRect& r, Color c, Uint8 a = 255);
void Outline(const SDL_FRect& r, Color c, float fThick, Uint8 a = 255);
void Art(const char* szFile, int nFrame, const SDL_FRect& r, Color tMod = { 255, 255, 255 }, Uint8 a = 255);
void SkillIcon(int nClass, int nFrame, const SDL_FRect& r, bool bRound, Color tMod = { 255, 255, 255 });
void Stone(const SDL_FRect& r, Color tMod, bool bParchment = false);
void Panel(const SDL_FRect& r);
void Button(const SDL_FRect& r, const Str& s, Color tMod, bool bEnabled = true, bool bLit = false);
float TextWidth(Font eFont, float fSize, const Str& s);
float TextLine(Font eFont, float fSize);
// nAlign: -1 from x, 0 about it, 1 up to it; y is the line's middle
void Label(Font eFont, float fSize, float x, float y, const Str& s, Color c, int nAlign = -1);
void FrameCopy(float sx, float sy, float sw, float sh, const SDL_FRect& r);   // a part of the game's frame

// The full screens
bool ScreenOpen();
void DrawScreen(float fLeft, float fRight);   // the safe area's edges
bool Finger(Uint32 nType, SDL_FingerID nFinger, float x, float y);
void Tick();                                  // the queued clicks, each time the game polls the pad
bool HidesCursor();
void Ask(int nPanel);
void ToggleKeyboard();                        // the phone's own; nothing elsewhere
extern std::function<void(int nSkillId)> gfnQuickBind;
}
