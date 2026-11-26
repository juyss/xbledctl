#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include "gui_theme.h"

#include <d3d11.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <dbt.h>
#include <cfloat>
#include <cstdio>
#include <cstring>

#pragma comment(lib, "shlwapi.lib")

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

/* Embedded Roboto Flex instances (see res/app.rc). */
#define IDR_FONT_REGULAR  201
#define IDR_FONT_MEDIUM   202
#define IDR_FONT_SEMIBOLD 203
#define IDR_FONT_DISPLAY  204

extern "C" {
#include "xbox_led.h"
}

static ID3D11Device           *g_pd3dDevice          = nullptr;
static ID3D11DeviceContext    *g_pd3dDeviceContext    = nullptr;
static IDXGISwapChain         *g_pSwapChain          = nullptr;
static bool                    g_SwapChainOccluded   = false;
static UINT                    g_ResizeWidth = 0, g_ResizeHeight = 0;
static ID3D11RenderTargetView *g_mainRenderTargetView = nullptr;

static bool CreateDeviceD3D(HWND hWnd);
static void CleanupDeviceD3D();
static void CreateRenderTarget();
static void CleanupRenderTarget();
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

static char g_config_path[MAX_PATH] = {};
static const int MAX_CONTROLLERS = 8;
static const int MAX_PROFILES = 32;

struct ControllerProfile {
    uint64_t device_id;
    int brightness;
    int mode_idx;
};

static ControllerProfile g_profiles[MAX_PROFILES] = {};
static int g_profile_count = 0;
static uint64_t g_config_selected_device_id = 0;
static int g_default_brightness = LED_BRIGHTNESS_DEFAULT;
static int g_default_mode_idx = 1;

static int ClampBrightness(int value)
{
    if (value < LED_BRIGHTNESS_MIN) return LED_BRIGHTNESS_MIN;
    if (value > LED_BRIGHTNESS_MAX) return LED_BRIGHTNESS_MAX;
    return value;
}

static int ClampModeIdx(int value)
{
    if (value < 0 || value > 7) return 1;
    return value;
}

static int FindProfileIndex(uint64_t device_id)
{
    for (int i = 0; i < g_profile_count; i++) {
        if (g_profiles[i].device_id == device_id)
            return i;
    }
    return -1;
}

static void SetProfileValue(uint64_t device_id, int brightness, int mode_idx)
{
    if (device_id == 0)
        return;

    int idx = FindProfileIndex(device_id);
    if (idx < 0) {
        if (g_profile_count < MAX_PROFILES) {
            idx = g_profile_count++;
        } else {
            idx = MAX_PROFILES - 1;
        }
        g_profiles[idx].device_id = device_id;
    }

    g_profiles[idx].brightness = ClampBrightness(brightness);
    g_profiles[idx].mode_idx = ClampModeIdx(mode_idx);
}

static bool GetProfileValue(uint64_t device_id, int *brightness, int *mode_idx)
{
    int idx = FindProfileIndex(device_id);
    if (idx < 0)
        return false;

    if (brightness)
        *brightness = g_profiles[idx].brightness;
    if (mode_idx)
        *mode_idx = g_profiles[idx].mode_idx;
    return true;
}

static void InitConfigPath()
{
    GetModuleFileNameA(nullptr, g_config_path, MAX_PATH);
    PathRemoveFileSpecA(g_config_path);
    strcat_s(g_config_path, "\\xbledctl.ini");
}

static void SaveConfig(int brightness, int mode_idx, bool start_with_windows, bool minimize_to_tray, uint64_t selected_device_id)
{
    FILE *f = nullptr;
    fopen_s(&f, g_config_path, "w");
    if (!f)
        return;

    fprintf(f, "[xbledctl]\n");
    fprintf(f, "brightness=%d\n", ClampBrightness(brightness));
    fprintf(f, "mode=%d\n", ClampModeIdx(mode_idx));
    fprintf(f, "start_with_windows=%d\n", start_with_windows ? 1 : 0);
    fprintf(f, "minimize_to_tray=%d\n", minimize_to_tray ? 1 : 0);
    fprintf(f, "selected_controller_id=%016llX\n", (unsigned long long)selected_device_id);

    for (int i = 0; i < g_profile_count; i++) {
        fprintf(f, "profile=%016llX,%d,%d\n",
                (unsigned long long)g_profiles[i].device_id,
                ClampBrightness(g_profiles[i].brightness),
                ClampModeIdx(g_profiles[i].mode_idx));
    }

    fclose(f);
}

static void LoadConfig(int *brightness, int *mode_idx, bool *start_with_windows, bool *minimize_to_tray, uint64_t *selected_device_id)
{
    *brightness = LED_BRIGHTNESS_DEFAULT;
    *mode_idx = 1;
    *start_with_windows = true;
    *minimize_to_tray = true;
    if (selected_device_id)
        *selected_device_id = 0;
    g_profile_count = 0;

    FILE *f = nullptr;
    fopen_s(&f, g_config_path, "r");
    if (!f) return;

    char line[256];
    while (fgets(line, sizeof(line), f)) {
        int val;
        unsigned long long id = 0;
        int p_brightness = 0;
        int p_mode_idx = 0;
        if (sscanf_s(line, "brightness=%d", &val) == 1)
            *brightness = ClampBrightness(val);
        else if (sscanf_s(line, "mode=%d", &val) == 1)
            *mode_idx = ClampModeIdx(val);
        else if (sscanf_s(line, "start_with_windows=%d", &val) == 1)
            *start_with_windows = (val != 0);
        else if (sscanf_s(line, "minimize_to_tray=%d", &val) == 1)
            *minimize_to_tray = (val != 0);
        else if (sscanf_s(line, "selected_controller_id=%llx", &id) == 1) {
            if (selected_device_id)
                *selected_device_id = (uint64_t)id;
        } else if (sscanf_s(line, "profile=%llx,%d,%d", &id, &p_brightness, &p_mode_idx) == 3) {
            SetProfileValue((uint64_t)id, p_brightness, p_mode_idx);
        }
    }
    fclose(f);
}

static const char *AUTOSTART_KEY = "Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const char *AUTOSTART_VAL = "xbledctl";

static void SetAutoStart(bool enable)
{
    HKEY hKey;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, AUTOSTART_KEY, 0, KEY_SET_VALUE, &hKey) != ERROR_SUCCESS)
        return;

    if (enable) {
        char exe_path[MAX_PATH];
        GetModuleFileNameA(nullptr, exe_path, MAX_PATH);
        char cmd[MAX_PATH + 32];
        snprintf(cmd, sizeof(cmd), "\"%s\" --minimized", exe_path);
        RegSetValueExA(hKey, AUTOSTART_VAL, 0, REG_SZ, (BYTE *)cmd, (DWORD)strlen(cmd) + 1);
    } else {
        RegDeleteValueA(hKey, AUTOSTART_VAL);
    }
    RegCloseKey(hKey);
}

static bool IsAutoStartEnabled()
{
    HKEY hKey;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, AUTOSTART_KEY, 0, KEY_READ, &hKey) != ERROR_SUCCESS)
        return false;
    DWORD type, size = 0;
    bool exists = RegQueryValueExA(hKey, AUTOSTART_VAL, nullptr, &type, nullptr, &size) == ERROR_SUCCESS;
    RegCloseKey(hKey);
    return exists;
}

#define WM_TRAYICON (WM_USER + 1)
#define ID_TRAY_SHOW 1001
#define ID_TRAY_QUIT 1002

static NOTIFYICONDATAW g_nid = {};
static HWND g_hwnd = nullptr;
static bool g_minimized_to_tray = false;
static int  g_redraw_frames = 3;

static void AddTrayIcon(HWND hwnd)
{
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAYICON;
    g_nid.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    wcscpy_s(g_nid.szTip, L"Xbox LED Control");
    Shell_NotifyIconW(NIM_ADD, &g_nid);
}

static void RemoveTrayIcon()
{
    Shell_NotifyIconW(NIM_DELETE, &g_nid);
}

static void MinimizeToTray(HWND hwnd)
{
    ShowWindow(hwnd, SW_HIDE);
    g_minimized_to_tray = true;
}

static void RestoreFromTray(HWND hwnd)
{
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    g_minimized_to_tray = false;
    g_redraw_frames = 3;
}

static XboxController g_ctrl;
static uint64_t       g_device_ids[MAX_CONTROLLERS] = {};
static int            g_device_count = 0;
static int            g_selected_device_idx = 0;
static uint64_t       g_selected_device_id = 0;
static int            g_brightness = LED_BRIGHTNESS_DEFAULT;
static int            g_mode_idx   = 1;
static char           g_status[128] = "Plug in your controller with a USB cable";
static ImVec4         g_status_color;
static bool           g_start_with_windows = true;
static bool           g_minimize_to_tray = true;
static bool           g_device_change_pending = false;
static DWORD          g_device_change_tick = 0;
static bool           g_device_removed = false;
static bool           g_controller_present = false;

enum WorkerCmd { CMD_NONE, CMD_REFRESH, CMD_REFRESH_APPLY, CMD_APPLY };
static HANDLE         g_worker_thread = nullptr;
static HANDLE         g_worker_event = nullptr;
static volatile WorkerCmd g_worker_cmd = CMD_NONE;
static volatile bool  g_worker_busy = false;
static volatile int   g_worker_brightness = 0;
static volatile int   g_worker_mode = 0;
static volatile unsigned long long g_worker_device_id = 0;

struct ModeEntry {
    const char *label;
    uint8_t     value;
};

static const ModeEntry MODES[] = {
    { "Off",        LED_MODE_OFF           },
    { "Steady",     LED_MODE_ON            },
    { "Fast Blink", LED_MODE_BLINK_FAST    },
    { "Slow Blink", LED_MODE_BLINK_SLOW    },
    { "Charging",   LED_MODE_BLINK_CHARGE  },
    { "Fade Slow",  LED_MODE_FADE_SLOW     },
    { "Fade Fast",  LED_MODE_FADE_FAST     },
    { "Fade In",    LED_MODE_RAMP_TO_LEVEL },
};
static const int MODE_COUNT = sizeof(MODES) / sizeof(MODES[0]);

static int FindDeviceIndex(uint64_t device_id)
{
    for (int i = 0; i < g_device_count; i++) {
        if (g_device_ids[i] == device_id)
            return i;
    }
    return -1;
}

static void LoadSelectedProfile()
{
    int brightness = g_default_brightness;
    int mode_idx = g_default_mode_idx;

    if (g_selected_device_id != 0)
        GetProfileValue(g_selected_device_id, &brightness, &mode_idx);

    g_brightness = ClampBrightness(brightness);
    g_mode_idx = ClampModeIdx(mode_idx);
}

static void SetDiscoveredDevices(const uint64_t *device_ids, int count)
{
    if (count < 0)
        count = 0;
    if (count > MAX_CONTROLLERS)
        count = MAX_CONTROLLERS;

    g_device_count = count;
    for (int i = 0; i < count; i++)
        g_device_ids[i] = device_ids[i];
    for (int i = count; i < MAX_CONTROLLERS; i++)
        g_device_ids[i] = 0;

    if (count == 0) {
        g_selected_device_idx = 0;
        g_selected_device_id = 0;
        g_controller_present = false;
        return;
    }

    int idx = -1;
    if (g_selected_device_id != 0)
        idx = FindDeviceIndex(g_selected_device_id);
    if (idx < 0 && g_config_selected_device_id != 0)
        idx = FindDeviceIndex(g_config_selected_device_id);
    if (idx < 0)
        idx = 0;

    g_selected_device_idx = idx;
    g_selected_device_id = g_device_ids[idx];
    g_config_selected_device_id = g_selected_device_id;
    g_controller_present = true;
    LoadSelectedProfile();
}

static bool RefreshControllerList()
{
    uint64_t ids[MAX_CONTROLLERS] = {};
    int count = 0;
    if (!xbox_enumerate_devices(ids, MAX_CONTROLLERS, &count) || count <= 0) {
        SetDiscoveredDevices(ids, 0);
        return false;
    }

    SetDiscoveredDevices(ids, count);
    return true;
}

static void SetStatus(const char *msg, const ImVec4 &col)
{
    snprintf(g_status, sizeof(g_status), "%s", msg);
    g_status_color = col;
    g_redraw_frames = 3;
}

static void PostWorkerCmd(WorkerCmd cmd)
{
    if (g_worker_busy)
        return;
    if (cmd == CMD_APPLY) {
        g_worker_brightness = ClampBrightness(g_brightness);
        g_worker_mode = ClampModeIdx(g_mode_idx);
        g_worker_device_id = (unsigned long long)g_selected_device_id;
    }
    g_worker_cmd = cmd;
    g_worker_busy = true;
    SetEvent(g_worker_event);
}

static DWORD WINAPI WorkerThread(LPVOID /*unused*/)
{
    while (WaitForSingleObject(g_worker_event, INFINITE) == WAIT_OBJECT_0) {
        WorkerCmd cmd = g_worker_cmd;
        g_worker_cmd = CMD_NONE;

        if (cmd == CMD_REFRESH || cmd == CMD_REFRESH_APPLY) {
            if (RefreshControllerList()) {
                SetStatus("Ready - drag the slider or pick a mode", md3::P.success);
                if (cmd == CMD_REFRESH_APPLY) {
                    int applied = 0;
                    int failed = 0;

                    for (int i = 0; i < g_device_count; i++) {
                        uint64_t device_id = g_device_ids[i];
                        int mode_idx = g_default_mode_idx;
                        int bright = g_default_brightness;
                        GetProfileValue(device_id, &bright, &mode_idx);

                        mode_idx = ClampModeIdx(mode_idx);
                        bright = ClampBrightness(bright);
                        if (mode_idx == 0)
                            bright = 0;

                        if (!xbox_open_device(&g_ctrl, device_id)) {
                            failed++;
                            continue;
                        }

                        bool ok = xbox_set_led(&g_ctrl, (uint8_t)MODES[mode_idx].value, (uint8_t)bright);
                        xbox_close(&g_ctrl);

                        if (ok) {
                            applied++;
                        } else {
                            failed++;
                        }
                    }

                    if (applied > 0) {
                        if (failed == 0)
                            SetStatus("Controllers detected - settings applied", md3::P.success);
                        else
                            SetStatus("Some controllers applied - try Refresh", md3::P.warning);
                    } else {
                        SetStatus("Command failed - try Refresh to reconnect", md3::P.error);
                    }
                }
            } else {
                SetStatus("Plug in your controller with a USB cable", md3::P.onSurfaceVariant);
            }
        } else if (cmd == CMD_APPLY) {
            int mode_idx = ClampModeIdx(g_worker_mode);
            int mode_val = MODES[mode_idx].value;
            int bright = ClampBrightness(g_worker_brightness);
            uint64_t device_id = (uint64_t)g_worker_device_id;
            if (mode_idx == 0) bright = 0;

            if (device_id == 0) {
                SetStatus("No controller selected - click Refresh", md3::P.error);
            } else if (!xbox_open_device(&g_ctrl, device_id)) {
                RefreshControllerList();
                if (g_controller_present)
                    SetStatus("Selected controller unavailable - choose another", md3::P.warning);
                else
                    SetStatus("Cannot open controller - try Refresh", md3::P.error);
            } else {
                bool ok = xbox_set_led(&g_ctrl, (uint8_t)mode_val, (uint8_t)bright);
                xbox_close(&g_ctrl);
                if (ok) {
                    SetProfileValue(device_id, bright, mode_idx);
                    g_selected_device_id = device_id;
                    g_config_selected_device_id = device_id;
                    if (bright == 0 || mode_idx == 0) {
                        SetStatus("LED turned off", md3::P.success);
                    } else {
                        char buf[128];
                        snprintf(buf, sizeof(buf), "LED: %s at brightness %d/%d",
                                 MODES[mode_idx].label, bright, LED_BRIGHTNESS_MAX);
                        SetStatus(buf, md3::P.success);
                    }
                    SaveConfig(g_brightness, g_mode_idx, g_start_with_windows, g_minimize_to_tray, g_selected_device_id);
                } else {
                    SetStatus("Command failed - try Refresh to reconnect", md3::P.error);
                }
            }
        }
        g_worker_busy = false;
    }
    return 0;
}

static void ApplyLed()
{
    SetStatus("Sending command...", md3::P.onSurfaceVariant);
    PostWorkerCmd(CMD_APPLY);
}

static void RefreshController()
{
    SetStatus("Searching for controller...", md3::P.onSurfaceVariant);
    PostWorkerCmd(CMD_REFRESH);
}

static void TryAutoApply()
{
    SetStatus("Controller detected - applying settings...", md3::P.onSurfaceVariant);
    PostWorkerCmd(CMD_REFRESH_APPLY);
}

static LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
        return true;

    switch (msg) {
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_MOUSEWHEEL:
    case WM_KEYDOWN:
    case WM_KEYUP:
    case WM_CHAR:
    case WM_PAINT:
        g_redraw_frames = 3;
        break;
    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED) {
            if (g_minimize_to_tray) {
                MinimizeToTray(hWnd);
                return 0;
            }
        }
        g_ResizeWidth  = (UINT)LOWORD(lParam);
        g_ResizeHeight = (UINT)HIWORD(lParam);
        return 0;

    case WM_SYSCOMMAND:
        if ((wParam & 0xfff0) == SC_KEYMENU) return 0;
        if ((wParam & 0xfff0) == SC_CLOSE && g_minimize_to_tray) {
            MinimizeToTray(hWnd);
            return 0;
        }
        break;

    case WM_TRAYICON:
        if (lParam == WM_LBUTTONDBLCLK) {
            RestoreFromTray(hWnd);
        } else if (lParam == WM_RBUTTONUP) {
            POINT pt;
            GetCursorPos(&pt);
            HMENU menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING, ID_TRAY_SHOW, L"Show");
            AppendMenuW(menu, MF_STRING, ID_TRAY_QUIT, L"Quit");
            SetForegroundWindow(hWnd);
            TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hWnd, nullptr);
            DestroyMenu(menu);
        }
        return 0;

    case WM_COMMAND:
        if (LOWORD(wParam) == ID_TRAY_SHOW) RestoreFromTray(hWnd);
        if (LOWORD(wParam) == ID_TRAY_QUIT) {
            RemoveTrayIcon();
            DestroyWindow(hWnd);
        }
        return 0;

    case WM_DEVICECHANGE: {
        if (wParam == DBT_DEVICEARRIVAL) {
            g_device_change_pending = true;
            g_device_change_tick = GetTickCount();
        }
        if (wParam == DBT_DEVNODES_CHANGED) {
            if (!g_device_change_pending) {
                g_device_change_pending = true;
                g_device_change_tick = GetTickCount();
            }
        }
        if (wParam == DBT_DEVICEREMOVECOMPLETE) {
            g_device_removed = true;
        }
        return 0;
    }

    case WM_DESTROY:
        RemoveTrayIcon();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

/* ---------------------------------------------------------------- */
/*  Material 3 Expressive UI                                         */
/* ---------------------------------------------------------------- */

static md3::Spring g_seg_spring[MODE_COUNT];
static md3::Spring g_apply_spring;
static md3::Spring g_refresh_spring;
static md3::Spring g_autostart_spring;
static md3::Spring g_tray_spring;
static bool g_springs_ready = false;

static void InitUiSprings()
{
    if (g_springs_ready)
        return;

    for (int i = 0; i < MODE_COUNT; i++)
        md3::SpringInit(g_seg_spring[i], i == g_mode_idx ? 1.0f : 0.0f);

    md3::SpringInit(g_apply_spring, 1.0f);
    md3::SpringInit(g_refresh_spring, 1.0f);
    md3::SpringInit(g_autostart_spring, g_start_with_windows ? 1.0f : 0.0f);
    md3::SpringInit(g_tray_spring, g_minimize_to_tray ? 1.0f : 0.0f);
    g_springs_ready = true;
}

static void DrawHeader()
{
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    const float h = 50.0f;

    ImVec2 icon(p.x + 24.0f, p.y + h * 0.5f);
    dl->AddCircleFilled(icon, 24.0f, md3::U32(md3::P.primaryContainer), 48);
    md3::IconController(dl, icon, 23.0f, md3::U32(md3::P.onPrimaryContainer));

    ImFont *tf = md3::Fonts.title;
    dl->AddText(tf, tf->FontSize, ImVec2(p.x + 62.0f, p.y + 1.0f),
                md3::U32(md3::P.onSurface), "Xbox LED Control");

    ImFont *sf = md3::Fonts.body;
    dl->AddText(sf, sf->FontSize, ImVec2(p.x + 63.0f, p.y + 31.0f),
                md3::U32(md3::P.onSurfaceVariant), "Guide button LED");

    md3::ChipRight(ImVec2(p.x + w, p.y + h * 0.5f),
                   g_controller_present ? "CONNECTED" : "OFFLINE",
                   g_controller_present ? md3::P.success : md3::P.error);

    ImGui::Dummy(ImVec2(w, h));
}

static void DrawControllerCard()
{
    const float cardH = 98.0f;
    md3::CardBegin("##controller_card", cardH, md3::P.surfaceContainer);

    ImVec2 p = ImGui::GetCursorScreenPos();
    md3::LabelAt(p, "CONTROLLER", md3::P.onSurfaceVariant);

    if (g_device_count > 0) {
        const char *items[MAX_CONTROLLERS] = {};
        char labels[MAX_CONTROLLERS][96] = {};
        for (int i = 0; i < g_device_count; i++) {
            unsigned long long device_id = (unsigned long long)g_device_ids[i];
            snprintf(labels[i], sizeof(labels[i]), "Controller %d (%016llX)", i + 1, device_id);
            items[i] = labels[i];
        }

        int selected = g_selected_device_idx;
        if (selected < 0 || selected >= g_device_count)
            selected = 0;

        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + 26.0f));
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(14.0f, 12.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 10.0f));
        ImGui::BeginDisabled(g_worker_busy || g_device_count <= 1);
        if (ImGui::Combo("##controller_select", &selected, items, g_device_count)) {
            if (selected >= 0 && selected < g_device_count) {
                g_selected_device_idx = selected;
                g_selected_device_id = g_device_ids[selected];
                g_config_selected_device_id = g_selected_device_id;
                LoadSelectedProfile();
                SaveConfig(g_brightness, g_mode_idx, g_start_with_windows, g_minimize_to_tray, g_selected_device_id);
                SetStatus("Controller selected", md3::P.onSurfaceVariant);
            }
        }
        ImGui::EndDisabled();
        ImGui::PopStyleVar(2);
    } else {
        ImFont *f = md3::Fonts.body;
        ImGui::GetWindowDrawList()->AddText(
            f, f->FontSize, ImVec2(p.x, p.y + 34.0f),
            md3::U32(md3::P.onSurfaceVariant), "No controllers discovered");
    }

    md3::CardEnd();
}

static void DrawBrightnessCard()
{
    const float cardH = 136.0f;
    md3::CardBegin("##bright_card", cardH, md3::P.surfaceContainer);

    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    ImDrawList *dl = ImGui::GetWindowDrawList();

    md3::LabelAt(ImVec2(p.x, p.y + 24.0f), "BRIGHTNESS", md3::P.onSurfaceVariant);

    char num[16];
    snprintf(num, sizeof(num), "%d", g_brightness);

    ImFont *df = md3::Fonts.display;
    ImFont *lf = md3::Fonts.label;
    ImVec2 ns = df->CalcTextSizeA(df->FontSize, FLT_MAX, 0.0f, num);
    ImVec2 ps = lf->CalcTextSizeA(lf->FontSize, FLT_MAX, 0.0f, "%");
    float x = p.x + w - (ns.x + 4.0f + ps.x);
    dl->AddText(df, df->FontSize, ImVec2(x, p.y + 40.0f - df->FontSize),
                md3::U32(md3::P.onSurface), num);
    dl->AddText(lf, lf->FontSize, ImVec2(x + ns.x + 4.0f, p.y + 22.0f),
                md3::U32(md3::P.onSurfaceVariant), "%");

    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + 48.0f));
    if (md3::Slider("##brightness", &g_brightness, 0, LED_BRIGHTNESS_MAX, 40.0f))
        ApplyLed();

    char maxText[16];
    snprintf(maxText, sizeof(maxText), "%d%%", LED_BRIGHTNESS_MAX);
    ImVec2 mw = lf->CalcTextSizeA(lf->FontSize, FLT_MAX, 0.0f, maxText);
    dl->AddText(lf, lf->FontSize, ImVec2(p.x, p.y + 92.0f),
                md3::U32(md3::P.onSurfaceVariant), "0");
    dl->AddText(lf, lf->FontSize, ImVec2(p.x + w - mw.x, p.y + 92.0f),
                md3::U32(md3::P.onSurfaceVariant), maxText);

    md3::CardEnd();
}

static void DrawModeCard()
{
    const float cardH = 144.0f;
    md3::CardBegin("##mode_card", cardH, md3::P.surfaceContainer);

    ImVec2 p = ImGui::GetCursorScreenPos();
    md3::LabelAt(p, "LED MODE", md3::P.onSurfaceVariant);
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + 22.0f));

    const float gap = 8.0f;
    float segW = (ImGui::GetContentRegionAvail().x - gap * 3.0f) / 4.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, 8.0f));
    for (int i = 0; i < MODE_COUNT; i++) {
        if (i % 4)
            ImGui::SameLine(0.0f, gap);
        if (md3::SegmentButton(MODES[i].label, MODES[i].label, i == g_mode_idx,
                               &g_seg_spring[i], ImVec2(segW, 40.0f), true)) {
            g_mode_idx = i;
            if (!g_worker_busy)
                ApplyLed();
        }
    }
    ImGui::PopStyleVar();

    md3::CardEnd();
}

static void DrawActions()
{
    bool busy = g_worker_busy;
    const float refreshW = 136.0f;
    float applyW = ImGui::GetContentRegionAvail().x - refreshW - 10.0f;

    if (md3::Button("apply", busy ? "Applying..." : "Apply", ImVec2(applyW, 50.0f),
                    md3::ButtonFilled, !busy, &g_apply_spring))
        ApplyLed();

    ImGui::SameLine(0.0f, 10.0f);

    if (md3::Button("refresh", "Refresh", ImVec2(refreshW, 50.0f),
                    md3::ButtonTonal, !busy, &g_refresh_spring))
        RefreshController();
}

static void DrawPrefsCard()
{
    const float cardH = 138.0f;
    md3::CardBegin("##prefs_card", cardH, md3::P.surfaceContainer);

    ImVec2 p = ImGui::GetCursorScreenPos();
    md3::LabelAt(p, "PREFERENCES", md3::P.onSurfaceVariant);
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + 20.0f));

    if (md3::SwitchRow("autostart", "Start with Windows", &g_start_with_windows, &g_autostart_spring)) {
        SetAutoStart(g_start_with_windows);
        SaveConfig(g_brightness, g_mode_idx, g_start_with_windows, g_minimize_to_tray, g_selected_device_id);
    }
    if (md3::SwitchRow("tray", "Minimize to tray", &g_minimize_to_tray, &g_tray_spring)) {
        SaveConfig(g_brightness, g_mode_idx, g_start_with_windows, g_minimize_to_tray, g_selected_device_id);
    }

    md3::CardEnd();
}

static void RenderGui()
{
    ImGuiIO &io = ImGui::GetIO();

    md3::BeginFrame();
    InitUiSprings();

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::Begin("##main", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoScrollWithMouse);

    DrawHeader();
    DrawControllerCard();
    DrawBrightnessCard();
    DrawModeCard();
    DrawActions();
    md3::StatusLine(g_status, g_status_color, g_worker_busy);
    DrawPrefsCard();

    ImGui::End();
}

static bool CreateDeviceD3D(HWND hWnd)
{
    DXGI_SWAP_CHAIN_DESC sd = {};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hWnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;

    D3D_FEATURE_LEVEL featureLevel;
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    HRESULT res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
        levels, 2, D3D11_SDK_VERSION, &sd, &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    if (res == DXGI_ERROR_UNSUPPORTED)
        res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0,
            levels, 2, D3D11_SDK_VERSION, &sd, &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    if (res != S_OK)
        return false;
    CreateRenderTarget();
    return true;
}

static void CleanupDeviceD3D()
{
    CleanupRenderTarget();
    if (g_pSwapChain)        { g_pSwapChain->Release();        g_pSwapChain = nullptr; }
    if (g_pd3dDeviceContext)  { g_pd3dDeviceContext->Release();  g_pd3dDeviceContext = nullptr; }
    if (g_pd3dDevice)         { g_pd3dDevice->Release();         g_pd3dDevice = nullptr; }
}

static void CreateRenderTarget()
{
    ID3D11Texture2D *pBack;
    g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBack));
    g_pd3dDevice->CreateRenderTargetView(pBack, nullptr, &g_mainRenderTargetView);
    pBack->Release();
}

static void CleanupRenderTarget()
{
    if (g_mainRenderTargetView) { g_mainRenderTargetView->Release(); g_mainRenderTargetView = nullptr; }
}

static ImFont *LoadEmbeddedFont(int id, float size)
{
    HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(id), (LPCWSTR)RT_RCDATA);
    if (!res)
        return nullptr;

    HGLOBAL handle = LoadResource(nullptr, res);
    if (!handle)
        return nullptr;

    void *data = LockResource(handle);
    DWORD bytes = SizeofResource(nullptr, res);
    if (!data || bytes == 0)
        return nullptr;

    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false;
    cfg.OversampleH = 2;
    cfg.OversampleV = 1;
    cfg.PixelSnapH = true;

    return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(data, (int)bytes, size, &cfg);
}

static void LoadUiFonts()
{
    ImGuiIO &io = ImGui::GetIO();

    md3::Fonts.body = LoadEmbeddedFont(IDR_FONT_REGULAR, 15.0f);
    md3::Fonts.medium = LoadEmbeddedFont(IDR_FONT_MEDIUM, 14.0f);
    md3::Fonts.label = LoadEmbeddedFont(IDR_FONT_MEDIUM, 11.5f);
    md3::Fonts.title = LoadEmbeddedFont(IDR_FONT_SEMIBOLD, 25.0f);
    md3::Fonts.display = LoadEmbeddedFont(IDR_FONT_DISPLAY, 40.0f);

    if (md3::Fonts.body && md3::Fonts.medium && md3::Fonts.label &&
        md3::Fonts.title && md3::Fonts.display) {
        io.FontDefault = md3::Fonts.body;
        return;
    }

    /* Fallback: system Segoe UI if the embedded font resources are missing. */
    ImFont *regular = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeui.ttf", 15.0f);
    ImFont *bold = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeuib.ttf", 25.0f);
    if (!regular)
        regular = io.Fonts->AddFontDefault();
    if (!bold)
        bold = regular;

    if (!md3::Fonts.body) md3::Fonts.body = regular;
    if (!md3::Fonts.medium) md3::Fonts.medium = regular;
    if (!md3::Fonts.label) md3::Fonts.label = regular;
    if (!md3::Fonts.title) md3::Fonts.title = bold;
    if (!md3::Fonts.display) md3::Fonts.display = bold;

    io.FontDefault = md3::Fonts.body;
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR lpCmdLine, int)
{
    HANDLE hMutex = CreateMutexW(nullptr, TRUE, L"Global\\xbledctl_single_instance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(L"xbledctl", nullptr);
        if (existing) {
            PostMessageW(existing, WM_COMMAND, ID_TRAY_SHOW, 0);
        }
        return 0;
    }

    bool start_minimized = (strstr(lpCmdLine, "--minimized") != nullptr);

    /* Material You: derive the whole tonal palette from the Windows accent. */
    md3::BuildPalette(md3::SeedFromSystem());
    g_status_color = md3::P.onSurfaceVariant;

    xbox_init(&g_ctrl);
    g_worker_event = CreateEvent(nullptr, FALSE, FALSE, nullptr);
    g_worker_thread = CreateThread(nullptr, 0, WorkerThread, nullptr, 0, nullptr);

    InitConfigPath();
    LoadConfig(&g_brightness, &g_mode_idx, &g_start_with_windows, &g_minimize_to_tray, &g_config_selected_device_id);
    g_default_brightness = g_brightness;
    g_default_mode_idx = g_mode_idx;

    WNDCLASSEXW wc = { sizeof(wc), CS_CLASSDC, WndProc, 0L, 0L, hInstance,
        nullptr, nullptr, nullptr, nullptr, L"xbledctl", nullptr };
    RegisterClassExW(&wc);

    RECT wr = { 0, 0, 560, 736 };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRect(&wr, style, FALSE);

    g_hwnd = CreateWindowExW(0, wc.lpszClassName, L"Xbox LED Control",
        style, CW_USEDEFAULT, CW_USEDEFAULT,
        wr.right - wr.left, wr.bottom - wr.top,
        nullptr, nullptr, hInstance, nullptr);

    /* Dark native title bar to match the Material 3 surface. */
    BOOL useDarkTitle = TRUE;
    if (FAILED(DwmSetWindowAttribute(g_hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE,
                                     &useDarkTitle, sizeof(useDarkTitle))))
        DwmSetWindowAttribute(g_hwnd, 19, &useDarkTitle, sizeof(useDarkTitle));

    if (!CreateDeviceD3D(g_hwnd)) {
        CleanupDeviceD3D();
        UnregisterClassW(wc.lpszClassName, hInstance);
        return 1;
    }

    DEV_BROADCAST_DEVICEINTERFACE dbdi = {};
    dbdi.dbcc_size = sizeof(dbdi);
    dbdi.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
    RegisterDeviceNotification(g_hwnd, &dbdi, DEVICE_NOTIFY_WINDOW_HANDLE | DEVICE_NOTIFY_ALL_INTERFACE_CLASSES);

    AddTrayIcon(g_hwnd);

    if (start_minimized) {
        MinimizeToTray(g_hwnd);
    } else {
        ShowWindow(g_hwnd, SW_SHOWDEFAULT);
        UpdateWindow(g_hwnd);
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;

    md3::Apply();

    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);

    LoadUiFonts();

    TryAutoApply();

    g_start_with_windows = IsAutoStartEnabled();

    const float clear[4] = { md3::P.surface.x, md3::P.surface.y, md3::P.surface.z, 1.0f };

    bool done = false;
    while (!done) {
        if (g_minimized_to_tray && !g_device_change_pending && !g_device_removed) {
            WaitMessage();
        } else if (g_redraw_frames <= 0 && !g_device_change_pending && !g_device_removed) {
            MsgWaitForMultipleObjects(0, nullptr, FALSE, md3::IsAnimating() ? 8 : 100, QS_ALLINPUT);
        }

        MSG msg;
        while (PeekMessage(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
            if (msg.message == WM_QUIT)
                done = true;
        }
        if (done) break;

        if (g_device_removed) {
            g_device_removed = false;
            g_device_change_pending = true;
            g_device_change_tick = GetTickCount();
        }

        if (g_device_change_pending
            && (GetTickCount() - g_device_change_tick) >= 1000
            && !g_worker_busy) {
            g_device_change_pending = false;
            TryAutoApply();
        }

        if (g_minimized_to_tray)
            continue;

        if (g_SwapChainOccluded && g_pSwapChain->Present(0, DXGI_PRESENT_TEST) == DXGI_STATUS_OCCLUDED) {
            Sleep(100);
            continue;
        }
        g_SwapChainOccluded = false;

        if (g_ResizeWidth != 0 && g_ResizeHeight != 0) {
            CleanupRenderTarget();
            g_pSwapChain->ResizeBuffers(0, g_ResizeWidth, g_ResizeHeight, DXGI_FORMAT_UNKNOWN, 0);
            g_ResizeWidth = g_ResizeHeight = 0;
            CreateRenderTarget();
            g_redraw_frames = 3;
        }

        if (g_redraw_frames <= 0)
            continue;

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        RenderGui();

        ImGui::Render();
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
        g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        HRESULT hr = g_pSwapChain->Present(1, 0);
        g_SwapChainOccluded = (hr == DXGI_STATUS_OCCLUDED);
        if (md3::IsAnimating())
            g_redraw_frames = 2;
        g_redraw_frames--;
    }

    TerminateThread(g_worker_thread, 0);
    CloseHandle(g_worker_thread);
    CloseHandle(g_worker_event);
    xbox_cleanup(&g_ctrl);

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    CleanupDeviceD3D();
    DestroyWindow(g_hwnd);
    UnregisterClassW(wc.lpszClassName, hInstance);
    ReleaseMutex(hMutex);
    CloseHandle(hMutex);

    return 0;
}
