#ifndef GUI_THEME_H
#define GUI_THEME_H

/*
 * Material 3 Expressive theme for xbledctl.
 *
 * - Material You style dynamic color: a full tonal palette is derived at runtime
 *   from a seed color (the Windows accent color, falling back to Xbox green).
 * - Flat surfaces layered by tone (surface / surface-container / high / highest).
 * - Large rounded corners, pill shaped controls.
 * - Spring driven motion for every state change.
 */

#include "imgui.h"

#include <windows.h>
#include <winreg.h>

#include <cfloat>
#include <cmath>
#include <cstdio>

namespace md3 {

/* ===================================================================== */
/*  Math helpers                                                          */
/* ===================================================================== */

static const float PI = 3.14159265358979f;
static const float DEG = PI / 180.0f;

static inline float Clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static inline float Maxf(float a, float b) { return a > b ? a : b; }
static inline float Saturate(float v) { return Clampf(v, 0.0f, 1.0f); }
static inline float Lerpf(float a, float b, float t) { return a + (b - a) * t; }

static inline ImVec4 V4(float r, float g, float b, float a = 1.0f) { return ImVec4(r, g, b, a); }

static inline ImVec4 Mix(const ImVec4 &a, const ImVec4 &b, float t)
{
    t = Saturate(t);
    return V4(Lerpf(a.x, b.x, t), Lerpf(a.y, b.y, t), Lerpf(a.z, b.z, t), Lerpf(a.w, b.w, t));
}

static inline ImU32 U32(const ImVec4 &c) { return ImGui::ColorConvertFloat4ToU32(c); }
static inline ImU32 U32a(const ImVec4 &c, float alpha)
{
    return ImGui::ColorConvertFloat4ToU32(V4(c.x, c.y, c.z, c.w * Saturate(alpha)));
}

/* ===================================================================== */
/*  sRGB <-> OkLab, used to build perceptually even tonal ramps           */
/* ===================================================================== */

static inline float SrgbToLin(float c)
{
    return (c <= 0.04045f) ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

static inline float LinToSrgb(float c)
{
    return (c <= 0.0031308f) ? 12.92f * c : 1.055f * powf(c, 1.0f / 2.4f) - 0.055f;
}

struct Lch {
    float l; /* lightness 0..1 */
    float c; /* chroma */
    float h; /* hue in radians */
};

static Lch SrgbToLch(const ImVec4 &col)
{
    float r = SrgbToLin(col.x), g = SrgbToLin(col.y), b = SrgbToLin(col.z);

    float l = 0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b;
    float m = 0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b;
    float s = 0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b;

    l = cbrtf(l);
    m = cbrtf(m);
    s = cbrtf(s);

    float L = 0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s;
    float A = 1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s;
    float B = 0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s;

    Lch out;
    out.l = L;
    out.c = sqrtf(A * A + B * B);
    out.h = atan2f(B, A);
    return out;
}

static void LchToLinear(float L, float C, float h, float &r, float &g, float &b)
{
    float A = C * cosf(h);
    float B = C * sinf(h);

    float l_ = L + 0.3963377774f * A + 0.2158037573f * B;
    float m_ = L - 0.1055613458f * A - 0.0638541728f * B;
    float s_ = L - 0.0894841775f * A - 1.2914855480f * B;

    float l = l_ * l_ * l_;
    float m = m_ * m_ * m_;
    float s = s_ * s_ * s_;

    r = 4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s;
    g = -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s;
    b = -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s;
}

/* Material tone (L* 0..100) -> sRGB color, chroma reduced until in gamut. */
static ImVec4 ToneColor(float tone, float chroma, float hueRad)
{
    float lstar = Clampf(tone, 0.0f, 100.0f);
    float fy = (lstar + 16.0f) / 116.0f;
    float y = (lstar > 8.0f) ? fy * fy * fy : lstar / 903.3f;
    float L = cbrtf(y); /* OkLab lightness of the neutral with that L* */

    float c = chroma;
    float r = 0.0f, g = 0.0f, b = 0.0f;
    for (int i = 0; i < 48; i++) {
        LchToLinear(L, c, hueRad, r, g, b);
        if (r >= -0.0005f && r <= 1.0005f &&
            g >= -0.0005f && g <= 1.0005f &&
            b >= -0.0005f && b <= 1.0005f)
            break;
        c *= 0.9f;
    }

    return V4(Saturate(LinToSrgb(Saturate(r))),
              Saturate(LinToSrgb(Saturate(g))),
              Saturate(LinToSrgb(Saturate(b))), 1.0f);
}

/* ===================================================================== */
/*  Palette                                                               */
/* ===================================================================== */

struct Palette {
    ImVec4 primary, onPrimary, primaryContainer, onPrimaryContainer;
    ImVec4 secondary, onSecondary, secondaryContainer, onSecondaryContainer;
    ImVec4 tertiary, tertiaryContainer, onTertiaryContainer;
    ImVec4 surface, surfaceLowest, surfaceLow, surfaceContainer, surfaceHigh, surfaceHighest;
    ImVec4 onSurface, onSurfaceVariant, outline, outlineVariant;
    ImVec4 error, errorContainer, onErrorContainer;
    ImVec4 success, warning;
};

static Palette P;

/* Neutral ramp is intentionally biased to a cool blue-gray: the UI stays a
 * low saturation dark surface no matter which accent color is in use. */
static const float NEUTRAL_HUE = 264.0f * DEG;

static void BuildPalette(const ImVec4 &seed)
{
    Lch s = SrgbToLch(seed);
    float h = s.h;
    float cPrimary = Clampf(s.c, 0.055f, 0.175f);
    float cSecondary = cPrimary * 0.42f;
    float cTertiary = cPrimary * 0.85f;
    float hTertiary = h + 58.0f * DEG;
    float cNeutral = 0.013f;
    float cNeutralVariant = 0.024f;

    P.primary = ToneColor(80.0f, cPrimary, h);
    P.onPrimary = ToneColor(20.0f, cPrimary * 0.55f, h);
    P.primaryContainer = ToneColor(30.0f, cPrimary, h);
    P.onPrimaryContainer = ToneColor(90.0f, cPrimary * 0.35f, h);

    P.secondary = ToneColor(80.0f, cSecondary, h);
    P.onSecondary = ToneColor(20.0f, cSecondary * 0.55f, h);
    P.secondaryContainer = ToneColor(30.0f, cSecondary, h);
    P.onSecondaryContainer = ToneColor(90.0f, cSecondary * 0.4f, h);

    P.tertiary = ToneColor(80.0f, cTertiary, hTertiary);
    P.tertiaryContainer = ToneColor(30.0f, cTertiary, hTertiary);
    P.onTertiaryContainer = ToneColor(90.0f, cTertiary * 0.4f, hTertiary);

    P.surface = ToneColor(7.0f, cNeutral, NEUTRAL_HUE);
    P.surfaceLowest = ToneColor(4.0f, cNeutral, NEUTRAL_HUE);
    P.surfaceLow = ToneColor(10.0f, cNeutral, NEUTRAL_HUE);
    P.surfaceContainer = ToneColor(12.0f, cNeutral, NEUTRAL_HUE);
    P.surfaceHigh = ToneColor(17.0f, cNeutral, NEUTRAL_HUE);
    P.surfaceHighest = ToneColor(22.0f, cNeutral, NEUTRAL_HUE);

    P.onSurface = ToneColor(92.0f, cNeutral * 0.55f, NEUTRAL_HUE);
    P.onSurfaceVariant = ToneColor(78.0f, cNeutralVariant, NEUTRAL_HUE);
    P.outline = ToneColor(58.0f, cNeutralVariant, NEUTRAL_HUE);
    P.outlineVariant = ToneColor(28.0f, cNeutralVariant, NEUTRAL_HUE);

    P.error = ToneColor(80.0f, 0.15f, 27.0f * DEG);
    P.errorContainer = ToneColor(30.0f, 0.14f, 27.0f * DEG);
    P.onErrorContainer = ToneColor(90.0f, 0.05f, 27.0f * DEG);

    P.success = ToneColor(82.0f, 0.12f, 150.0f * DEG);
    P.warning = ToneColor(82.0f, 0.13f, 78.0f * DEG);
}

/* Seed color: the Windows accent (Material You "dynamic color"). */
static ImVec4 SeedFromSystem()
{
    DWORD value = 0, size = sizeof(value), type = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM",
                     L"ColorizationColor", RRF_RT_REG_DWORD, &type, &value, &size) == ERROR_SUCCESS) {
        float r = (float)((value >> 16) & 0xFF) / 255.0f;
        float g = (float)((value >> 8) & 0xFF) / 255.0f;
        float b = (float)(value & 0xFF) / 255.0f;
        return V4(r, g, b, 1.0f);
    }
    return V4(0.063f, 0.486f, 0.063f, 1.0f); /* Xbox green */
}

/* ===================================================================== */
/*  Spring physics                                                        */
/* ===================================================================== */

struct Spring {
    float x;
    float v;
};

static bool g_animating = false;

static inline void SpringInit(Spring &s, float value) { s.x = value; s.v = 0.0f; }

static float SpringStep(Spring &s, float target, float dt,
                        float stiffness = 480.0f, float damping = 32.0f)
{
    float remaining = Clampf(dt, 0.0f, 0.05f);
    if (remaining <= 0.0f)
        remaining = 1.0f / 120.0f;

    const float h = 1.0f / 300.0f;
    int steps = (int)(remaining / h) + 1;
    float step = remaining / (float)steps;

    for (int i = 0; i < steps; i++) {
        float accel = stiffness * (target - s.x) - damping * s.v;
        s.v += accel * step;
        s.x += s.v * step;
    }

    if (fabsf(target - s.x) > 0.0015f || fabsf(s.v) > 0.015f) {
        g_animating = true;
    } else {
        s.x = target;
        s.v = 0.0f;
    }
    return s.x;
}

static inline void BeginFrame() { g_animating = false; }
static inline bool IsAnimating() { return g_animating; }
static inline void MarkAnimating() { g_animating = true; }

/* ===================================================================== */
/*  Fonts                                                                 */
/* ===================================================================== */

struct FontSet {
    ImFont *body;
    ImFont *medium;
    ImFont *label;
    ImFont *title;
    ImFont *display;
};

static FontSet Fonts;
static float LabelTracking = 1.15f;

/* ===================================================================== */
/*  Text / icon helpers                                                   */
/* ===================================================================== */

static void DrawTracked(ImDrawList *dl, ImVec2 pos, const char *text, ImFont *font,
                        ImU32 col, float tracking)
{
    if (!font || !text)
        return;
    float x = pos.x;
    for (const char *p = text; *p; ++p) {
        char ch[2] = { *p, 0 };
        dl->AddText(font, font->FontSize, ImVec2(x, pos.y), col, ch);
        x += font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, ch).x + tracking;
    }
}

static float TrackedWidth(const char *text, ImFont *font, float tracking)
{
    if (!font || !text)
        return 0.0f;
    float w = 0.0f;
    for (const char *p = text; *p; ++p) {
        char ch[2] = { *p, 0 };
        w += font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, ch).x + tracking;
    }
    return w > 0.0f ? w - tracking : 0.0f;
}

/* Uppercase section label with Material 3 letterspacing. */
static void LabelAt(ImVec2 pos, const char *text, const ImVec4 &col)
{
    ImFont *f = Fonts.label ? Fonts.label : ImGui::GetFont();
    DrawTracked(ImGui::GetWindowDrawList(), pos, text, f, U32(col), LabelTracking);
}

static void IconController(ImDrawList *dl, ImVec2 c, float s, ImU32 col)
{
    float w = s * 0.94f;
    float h = s * 0.62f;
    float th = Maxf(1.5f, s * 0.085f);
    dl->AddRect(ImVec2(c.x - w * 0.5f, c.y - h * 0.5f), ImVec2(c.x + w * 0.5f, c.y + h * 0.5f),
                col, h * 0.36f, 0, th);

    float dp = s * 0.105f;
    ImVec2 d(c.x - w * 0.21f, c.y);
    dl->AddLine(ImVec2(d.x - dp, d.y), ImVec2(d.x + dp, d.y), col, th);
    dl->AddLine(ImVec2(d.x, d.y - dp), ImVec2(d.x, d.y + dp), col, th);

    float br = Maxf(1.2f, s * 0.045f);
    dl->AddCircleFilled(ImVec2(c.x + w * 0.2f, c.y - h * 0.15f), br, col, 12);
    dl->AddCircleFilled(ImVec2(c.x + w * 0.2f, c.y + h * 0.2f), br, col, 12);
}

static void IconCheck(ImDrawList *dl, ImVec2 c, float s, ImU32 col)
{
    float th = Maxf(1.4f, s * 0.11f);
    dl->AddLine(ImVec2(c.x - s * 0.30f, c.y + s * 0.01f),
                ImVec2(c.x - s * 0.06f, c.y + s * 0.24f), col, th);
    dl->AddLine(ImVec2(c.x - s * 0.06f, c.y + s * 0.24f),
                ImVec2(c.x + s * 0.32f, c.y - s * 0.24f), col, th);
}

/* Small tonal pill with a status dot, right aligned to rightCenter. */
static void ChipRight(ImVec2 rightCenter, const char *text, const ImVec4 &dot)
{
    ImFont *f = Fonts.label ? Fonts.label : ImGui::GetFont();
    float tw = TrackedWidth(text, f, 0.6f);
    float h = 28.0f;
    float dotR = 4.0f;
    float pad = 12.0f;
    float gap = 7.0f;
    float w = pad * 2.0f + dotR * 2.0f + gap + tw;

    ImVec2 a(rightCenter.x - w, rightCenter.y - h * 0.5f);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, ImVec2(rightCenter.x, rightCenter.y + h * 0.5f), U32(P.surfaceHigh), h * 0.5f);
    dl->AddCircleFilled(ImVec2(a.x + pad + dotR, rightCenter.y), dotR, U32(dot), 16);
    DrawTracked(dl, ImVec2(a.x + pad + dotR * 2.0f + gap, rightCenter.y - f->FontSize * 0.5f),
                text, f, U32(P.onSurface), 0.6f);
}

/* ===================================================================== */
/*  Style                                                                 */
/* ===================================================================== */

static void Apply()
{
    ImGuiStyle &s = ImGui::GetStyle();

    s.WindowRounding = 0.0f;
    s.ChildRounding = 0.0f;
    s.FrameRounding = 14.0f;
    s.PopupRounding = 20.0f;
    s.ScrollbarRounding = 12.0f;
    s.GrabRounding = 12.0f;
    s.TabRounding = 12.0f;

    s.WindowPadding = ImVec2(20.0f, 18.0f);
    s.FramePadding = ImVec2(14.0f, 11.0f);
    s.ItemSpacing = ImVec2(10.0f, 10.0f);
    s.ItemInnerSpacing = ImVec2(8.0f, 6.0f);
    s.CellPadding = ImVec2(8.0f, 6.0f);
    s.ScrollbarSize = 10.0f;
    s.GrabMinSize = 18.0f;

    s.WindowBorderSize = 0.0f;
    s.ChildBorderSize = 0.0f;
    s.PopupBorderSize = 0.0f;
    s.FrameBorderSize = 0.0f;

    ImVec4 *c = s.Colors;
    c[ImGuiCol_Text] = P.onSurface;
    c[ImGuiCol_TextDisabled] = V4(P.onSurface.x, P.onSurface.y, P.onSurface.z, 0.38f);
    c[ImGuiCol_WindowBg] = P.surface;
    c[ImGuiCol_ChildBg] = V4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_PopupBg] = P.surfaceHigh;
    c[ImGuiCol_Border] = V4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_BorderShadow] = V4(0.0f, 0.0f, 0.0f, 0.0f);

    c[ImGuiCol_FrameBg] = P.surfaceHighest;
    c[ImGuiCol_FrameBgHovered] = Mix(P.surfaceHighest, P.onSurface, 0.05f);
    c[ImGuiCol_FrameBgActive] = Mix(P.surfaceHighest, P.onSurface, 0.09f);

    c[ImGuiCol_TitleBg] = P.surface;
    c[ImGuiCol_TitleBgActive] = P.surface;
    c[ImGuiCol_TitleBgCollapsed] = P.surface;
    c[ImGuiCol_MenuBarBg] = P.surface;

    c[ImGuiCol_ScrollbarBg] = V4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_ScrollbarGrab] = P.outlineVariant;
    c[ImGuiCol_ScrollbarGrabHovered] = P.outline;
    c[ImGuiCol_ScrollbarGrabActive] = P.outline;

    c[ImGuiCol_CheckMark] = P.primary;
    c[ImGuiCol_SliderGrab] = P.primary;
    c[ImGuiCol_SliderGrabActive] = P.primary;

    c[ImGuiCol_Button] = P.secondaryContainer;
    c[ImGuiCol_ButtonHovered] = Mix(P.secondaryContainer, P.onSecondaryContainer, 0.08f);
    c[ImGuiCol_ButtonActive] = Mix(P.secondaryContainer, P.onSecondaryContainer, 0.14f);

    c[ImGuiCol_Header] = P.secondaryContainer;
    c[ImGuiCol_HeaderHovered] = Mix(P.secondaryContainer, P.onSecondaryContainer, 0.08f);
    c[ImGuiCol_HeaderActive] = Mix(P.secondaryContainer, P.onSecondaryContainer, 0.14f);

    c[ImGuiCol_Separator] = P.outlineVariant;
    c[ImGuiCol_SeparatorHovered] = P.outline;
    c[ImGuiCol_SeparatorActive] = P.outline;

    c[ImGuiCol_ResizeGrip] = V4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_ResizeGripHovered] = V4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_ResizeGripActive] = V4(0.0f, 0.0f, 0.0f, 0.0f);

    c[ImGuiCol_TextSelectedBg] = V4(P.primary.x, P.primary.y, P.primary.z, 0.28f);
    c[ImGuiCol_NavCursor] = P.primary;
}

/* ===================================================================== */
/*  Containers                                                            */
/* ===================================================================== */

/* Tonal card. The background is painted into the parent window, the child
 * provides clipping + padding. No shadows: flat Material 3 layering. */
static void CardBegin(const char *id, float height, const ImVec4 &bg, float rounding = 26.0f)
{
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::GetWindowDrawList()->AddRectFilled(
        p, ImVec2(p.x + avail.x, p.y + height), U32(bg), rounding);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.0f, 16.0f));
    ImGui::BeginChild(id, ImVec2(avail.x, height),
                      ImGuiChildFlags_AlwaysUseWindowPadding,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
}

static void CardEnd()
{
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

/* ===================================================================== */
/*  Controls                                                              */
/* ===================================================================== */

enum ButtonStyle {
    ButtonFilled,
    ButtonTonal
};

static bool Button(const char *id, const char *label, ImVec2 size, ButtonStyle style,
                   bool enabled, Spring *press)
{
    ImGui::PushID(id);

    ImVec2 p = ImGui::GetCursorScreenPos();
    bool clicked = false;
    if (enabled)
        clicked = ImGui::InvisibleButton("##button", size);
    else
        ImGui::Dummy(size);

    bool hovered = enabled && ImGui::IsItemHovered();
    bool held = enabled && ImGui::IsItemActive();

    float scale = SpringStep(*press, held ? 0.965f : 1.0f, ImGui::GetIO().DeltaTime, 620.0f, 42.0f);

    ImVec4 bg = (style == ButtonFilled) ? P.primary : P.secondaryContainer;
    ImVec4 fg = (style == ButtonFilled) ? P.onPrimary : P.onSecondaryContainer;
    if (!enabled) {
        bg = V4(P.onSurface.x, P.onSurface.y, P.onSurface.z, 0.12f);
        fg = V4(P.onSurface.x, P.onSurface.y, P.onSurface.z, 0.38f);
    }

    ImVec2 c(p.x + size.x * 0.5f, p.y + size.y * 0.5f);
    ImVec2 half(size.x * 0.5f * scale, size.y * 0.5f * scale);
    ImVec2 a(c.x - half.x, c.y - half.y);
    ImVec2 b(c.x + half.x, c.y + half.y);
    float rounding = half.y;

    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, b, U32(bg), rounding);
    if (hovered)
        dl->AddRectFilled(a, b, U32a(fg, 0.07f), rounding);
    if (held)
        dl->AddRectFilled(a, b, U32a(fg, 0.11f), rounding);

    ImFont *f = Fonts.medium ? Fonts.medium : ImGui::GetFont();
    float fs = f->FontSize;
    ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0.0f, label);
    dl->AddText(f, fs, ImVec2(c.x - ts.x * 0.5f, c.y - fs * 0.5f), U32(fg), label);

    ImGui::PopID();
    return clicked;
}

/* Material 3 segmented button (one segment). */
static bool SegmentButton(const char *id, const char *label, bool selected,
                          Spring *anim, ImVec2 size, bool enabled)
{
    ImGui::PushID(id);

    ImVec2 p = ImGui::GetCursorScreenPos();
    bool clicked = false;
    if (enabled)
        clicked = ImGui::InvisibleButton("##seg", size);
    else
        ImGui::Dummy(size);

    bool hovered = enabled && ImGui::IsItemHovered();
    bool held = enabled && ImGui::IsItemActive();

    float t = SpringStep(*anim, selected ? 1.0f : 0.0f, ImGui::GetIO().DeltaTime, 460.0f, 30.0f);

    ImVec2 s(p.x, p.y);
    ImVec2 e(p.x + size.x, p.y + size.y);
    float rounding = size.y * 0.5f;
    ImDrawList *dl = ImGui::GetWindowDrawList();

    dl->AddRectFilled(s, e, U32(P.surfaceHigh), rounding);
    if (hovered)
        dl->AddRectFilled(s, e, U32a(P.onSurface, 0.07f), rounding);
    if (t > 0.002f)
        dl->AddRectFilled(s, e, U32a(P.secondaryContainer, t), rounding);
    if (held)
        dl->AddRectFilled(s, e, U32a(P.onSurface, 0.05f), rounding);

    ImFont *f = Fonts.medium ? Fonts.medium : ImGui::GetFont();
    float fs = f->FontSize;
    ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0.0f, label);

    float iconSize = 15.0f * t;
    float gap = 6.0f * t;
    float total = iconSize + gap + ts.x;
    float startX = p.x + (size.x - total) * 0.5f;
    float cy = p.y + size.y * 0.5f;

    if (t > 0.02f)
        IconCheck(dl, ImVec2(startX + iconSize * 0.5f, cy), iconSize, U32a(P.onSecondaryContainer, t));

    ImVec4 txt = Mix(P.onSurfaceVariant, P.onSecondaryContainer, t);
    dl->AddText(f, fs, ImVec2(startX + iconSize + gap, cy - fs * 0.5f), U32(txt), label);

    ImGui::PopID();
    return clicked;
}

/* Expressive slider: thick track, spring loaded handle, apply on release. */
static bool Slider(const char *id, int *value, int vmin, int vmax, float height)
{
    ImGui::PushID(id);

    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    bool clicked = ImGui::InvisibleButton("##track", ImVec2(w, height));
    bool hovered = ImGui::IsItemHovered();
    bool active = ImGui::IsItemActive();
    (void)clicked;

    static int dragStart = 0;
    static Spring handleW, handleH;
    static bool springsReady = false;

    if (!springsReady) {
        SpringInit(handleW, 4.0f);
        SpringInit(handleH, 28.0f);
        springsReady = true;
    }

    if (ImGui::IsItemActivated())
        dragStart = *value;

    const float inset = 10.0f;
    float usable = w - inset * 2.0f;

    if (active && usable > 1.0f) {
        float mx = ImGui::GetIO().MousePos.x - (p.x + inset);
        float t = Clampf(mx / usable, 0.0f, 1.0f);
        *value = vmin + (int)lroundf(t * (float)(vmax - vmin));
    }

    if (hovered && !active) {
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) && *value > vmin) (*value)--;
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow) && *value < vmax) (*value)++;
    }

    bool apply = false;
    if (ImGui::IsItemDeactivated() && *value != dragStart)
        apply = true;

    float t = (float)(*value - vmin) / (float)(vmax - vmin);
    float dt = ImGui::GetIO().DeltaTime;
    bool hot = hovered || active;
    float hw = SpringStep(handleW, hot ? 8.0f : 4.0f, dt, 520.0f, 34.0f);
    float hh = SpringStep(handleH, hot ? 40.0f : 28.0f, dt, 520.0f, 34.0f);

    float trackH = 16.0f;
    float cy = p.y + height * 0.5f;
    float hx = p.x + inset + t * usable;
    float x0 = p.x;
    float x1 = p.x + w;

    ImDrawList *dl = ImGui::GetWindowDrawList();
    float rounding = trackH * 0.5f;
    dl->AddRectFilled(ImVec2(x0, cy - rounding), ImVec2(x1, cy + rounding), U32(P.surfaceHighest), rounding);

    float activeEnd = hx - hw * 0.5f - 3.0f;
    if (activeEnd > x0 + 0.5f)
        dl->AddRectFilled(ImVec2(x0, cy - rounding), ImVec2(activeEnd, cy + rounding), U32(P.primary), rounding);

    if (hot)
        dl->AddCircleFilled(ImVec2(hx, cy), 20.0f, U32a(P.primary, 0.12f), 32);

    dl->AddRectFilled(ImVec2(hx - hw * 0.5f, cy - hh * 0.5f),
                      ImVec2(hx + hw * 0.5f, cy + hh * 0.5f),
                      U32(P.primary), hw * 0.5f);

    ImGui::PopID();
    return apply;
}

/* Label + switch row; the whole row is the hit target. */
static bool SwitchRow(const char *id, const char *label, bool *value, Spring *anim)
{
    ImGui::PushID(id);

    const float rowH = 38.0f;
    const float sw = 52.0f;
    const float sh = 32.0f;

    float w = ImGui::GetContentRegionAvail().x;
    ImVec2 p = ImGui::GetCursorScreenPos();

    bool clicked = ImGui::InvisibleButton("##row", ImVec2(w, rowH));
    bool hovered = ImGui::IsItemHovered();

    if (clicked)
        *value = !*value;

    float t = SpringStep(*anim, *value ? 1.0f : 0.0f, ImGui::GetIO().DeltaTime, 460.0f, 30.0f);

    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImFont *f = Fonts.body ? Fonts.body : ImGui::GetFont();
    dl->AddText(f, f->FontSize, ImVec2(p.x + 2.0f, p.y + (rowH - f->FontSize) * 0.5f),
                U32(P.onSurface), label);

    ImVec2 tp(p.x + w - sw, p.y + (rowH - sh) * 0.5f);
    ImVec2 tc(tp.x + sw * 0.5f, tp.y + sh * 0.5f);

    ImVec4 track = Mix(P.surfaceHighest, P.primary, t);
    dl->AddRectFilled(tp, ImVec2(tp.x + sw, tp.y + sh), U32(track), sh * 0.5f);
    if (t < 0.98f) {
        float outlineA = Saturate(1.0f - t * 1.6f);
        dl->AddRect(tp, ImVec2(tp.x + sw, tp.y + sh), U32a(P.outline, outlineA), sh * 0.5f, 0, 1.6f);
    }

    float cx = tp.x + 16.0f + t * 20.0f;
    if (hovered)
        dl->AddCircleFilled(ImVec2(cx, tc.y), 19.0f, U32a(P.onSurface, 0.08f), 24);

    ImVec4 thumb = Mix(P.outline, P.onPrimary, t);
    dl->AddCircleFilled(ImVec2(cx, tc.y), 11.0f, U32(thumb), 28);

    ImGui::PopID();
    return clicked;
}

/* ===================================================================== */
/*  Status line                                                          */
/* ===================================================================== */

static void StatusLine(const char *text, const ImVec4 &dotColor, bool busy)
{
    ImVec2 p = ImGui::GetCursorScreenPos();
    float cy = p.y + 10.0f;
    float pulse = 0.0f;
    if (busy) {
        MarkAnimating();
        pulse = 0.5f + 0.5f * sinf((float)ImGui::GetTime() * 5.0f);
    }

    ImDrawList *dl = ImGui::GetWindowDrawList();
    if (busy)
        dl->AddCircle(ImVec2(p.x + 5.0f, cy), 8.0f, U32a(dotColor, 0.18f + 0.22f * pulse), 24, 1.6f);
    dl->AddCircleFilled(ImVec2(p.x + 5.0f, cy), 4.0f, U32(dotColor), 16);

    ImFont *f = Fonts.body ? Fonts.body : ImGui::GetFont();
    dl->AddText(f, f->FontSize, ImVec2(p.x + 18.0f, cy - f->FontSize * 0.5f),
                U32(P.onSurfaceVariant), text);

    ImGui::Dummy(ImVec2(0.0f, 20.0f));
}

} /* namespace md3 */

#endif /* GUI_THEME_H */
