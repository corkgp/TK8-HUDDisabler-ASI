#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <shellapi.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <mutex>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "MinHook.h"
#include "kiero.h"
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx12.h"

#include "CppSDK/SDK/Engine_classes.hpp"
#include "CppSDK/SDK/UMG_classes.hpp"

#if __has_include("CppSDK/SDK/WBP_UI_Guide_Button_classes.hpp")
#include "CppSDK/SDK/WBP_UI_Guide_Button_classes.hpp"
#define HAS_GUIDE_BUTTON_HEADER 1
#else
#define HAS_GUIDE_BUTTON_HEADER 0
#endif

#if __has_include("CppSDK/SDK/WBP_UI_Replay_Info_classes.hpp")
#include "CppSDK/SDK/WBP_UI_Replay_Info_classes.hpp"
#define HAS_REPLAY_INFO_HEADER 1
#else
#define HAS_REPLAY_INFO_HEADER 0
#endif

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "shell32.lib")

// ------------------------- Mod Metadata -------------------------

static constexpr const char* kModName = "Tekken 8 HUD Disabler";

// Cross-ASI UnrealWindow properties for bidirectional Tranquility coordination
static constexpr wchar_t kHudFlagsPropName[] = L"TK8_ASI_HUD_FLAGS_V1";
enum SharedHudFlags : uint32_t {
    SHF_None = 0,
    SHF_HideCharNameL = 1u << 0,
    SHF_HideCharNameR = 1u << 1
};

static constexpr wchar_t kTranqFlagsPropName[] = L"TK8_ASI_TRANQ_FLAGS_V1";
enum SharedTranqFlags : uint32_t {
    STF_None = 0,
    STF_StreamerL = 1u << 0,
    STF_StreamerR = 1u << 1
};

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

// ------------------------- Keybinds, Configuration & INI -------------------------

enum ModFlags : uint32_t {
    MOD_NONE = 0,
    MOD_LCTRL = 1u << 0,
    MOD_RCTRL = 1u << 1,
    MOD_LSHIFT = 1u << 2,
    MOD_RSHIFT = 1u << 3,
    MOD_LALT = 1u << 4,
    MOD_RALT = 1u << 5
};

enum class BadgeAnchor : int {
    BottomLeft = 0,
    BottomRight = 1,
    TopLeft = 2,
    TopRight = 3,
    Custom = 4
};

enum class StatusToastAnchor : int {
    SameAsStartupBadge = 0,
    BottomLeft = 1,
    BottomRight = 2,
    TopLeft = 3,
    TopRight = 4,
    Custom = 5
};

struct KeyBind {
    int vk = 0;
    uint32_t mods = MOD_NONE;

    bool operator==(const KeyBind& o) const { return vk == o.vk && mods == o.mods; }
    bool operator!=(const KeyBind& o) const { return !(*this == o); }
};

enum class RebindTarget : int {
    None = 0,
    ToggleHud = 1,
    ToggleMenu = 2
};

struct HudConfig {
    KeyBind toggleBind{ VK_F8, MOD_NONE };
    KeyBind menuBind{ VK_F8, MOD_LCTRL };
    bool keybindsConfigured = false;
    bool enableToggleKeybind = true;
    bool enableOnLaunch = false;

    // General HUD options
    bool disableBattleHud = false;
    bool disableReplayInfo = true;
    bool disableGameMessages = false;
    bool muteGameMessageAudio = false;
    bool disableGuideText = true;
    bool hideAllHud = false;

    // Granular Battle HUD element options (Target values: 1=Left/P1, 2=Right/P2, 3=Both)
    bool hidePlayerIndicator = false;
    int targetPlayerIndicator = 3;
    bool hideCharPortrait = false;
    int targetCharPortrait = 3;
    bool hideHeatChain = false;
    int targetHeatChain = 3;
    bool hideBattleCharName = false;
    int targetBattleCharName = 3;
    bool hideHealthGaugeCustom = false;
    int targetHealthGaugeCustom = 3;

    // Loading Screen (Makuai) options
    bool hideMakuaiPanel = false;
    int targetMakuaiPanel = 3;
    bool hideMakuaiName = false;
    int targetMakuaiName = 3;
    bool hideMakuaiInfoPanel = false;
    int targetMakuaiInfoPanel = 3;

    // Character Select options (Target values: 1=Left/P1, 2=Right/P2, 3=Both)
    bool hideCharSelectInfo = false;
    int targetCharSelectInfo = 3;
    bool hideCharSelectRoster = false;
    bool hideCharSelectPreset = false;
    int targetCharSelectPreset = 3;
    bool muteCharSelectAnnouncer = false;

    // Startup confirmation badge
    bool showStartupBadge = true;
    int startupBadgeSeconds = 5;
    int badgeAnchor = static_cast<int>(BadgeAnchor::BottomLeft);
    int badgeCustomX = -1;
    int badgeCustomY = -1;

    // Enable/Disable status notification overlay
    bool showStatusToast = true;
    int statusToastSeconds = 3;
    int statusToastAnchor = static_cast<int>(StatusToastAnchor::SameAsStartupBadge);
    int statusToastCustomX = -1;
    int statusToastCustomY = -1;
};

static HMODULE g_hModule = nullptr;
static std::string g_iniPath;
static std::mutex g_cfgMutex;
static HudConfig g_cfg;

static std::atomic<void*> g_peHookAddr{ nullptr };
static std::atomic<bool> g_peIsHost{ false };
static std::atomic<uint64_t> g_peAnyThreadHits{ 0 };
static std::atomic<uint64_t> g_peGameThreadHits{ 0 };
static std::atomic<bool> g_peRecoverRunning{ false };

static void TriggerProcessEventRecoveryAsync();

static std::atomic<bool> g_isHidden{ false };
static std::atomic<bool> g_applyRequested{ false };
static std::atomic<bool> g_fastToggleDirty{ false };
static std::atomic<bool> g_urgentHideSweep{ false };
static HANDLE g_configSaveEvent = nullptr;
static std::atomic<bool> g_configDirty{ false };
static std::atomic<bool> g_menuOpen{ false };
static std::atomic<bool> g_firstTimeSetupOpen{ false };
static std::atomic<int> g_rebindTarget{ static_cast<int>(RebindTarget::None) };
static std::atomic<DWORD> g_gameThreadId{ 0 };
static std::atomic<HWND> g_unrealHwnd{ nullptr };
static std::atomic<uint64_t> g_statusToastSeq{ 0 };
static std::atomic<bool> g_showStartupBadgeFast{ true };

static uint32_t g_lastSharedTranqFlags = STF_None;
static ULONGLONG g_lastTranqFlagCheckTick = 0;
static bool g_unlockExperimentalHideAll = false;

enum HudHideFastFlags : uint32_t {
    HF_None = 0,
    HF_BattleHud = 1u << 0,
    HF_ReplayInfo = 1u << 1,
    HF_GameMessages = 1u << 2,
    HF_GuideText = 1u << 3,
    HF_HideAll = 1u << 4,
    HF_IndicatorL = 1u << 5,
    HF_IndicatorR = 1u << 6,
    HF_PortraitL = 1u << 7,
    HF_PortraitR = 1u << 8,
    HF_CharNameL = 1u << 9,
    HF_CharNameR = 1u << 10,
    HF_GaugeL = 1u << 11,
    HF_GaugeR = 1u << 12,
    HF_MakuaiPanelL = 1u << 13,
    HF_MakuaiPanelR = 1u << 14,
    HF_MakuaiNameL = 1u << 15,
    HF_MakuaiNameR = 1u << 16,
    HF_MakuaiInfoPanelL = 1u << 17,
    HF_MakuaiInfoPanelR = 1u << 18,
    HF_HeatChainL = 1u << 19,
    HF_HeatChainR = 1u << 20,
    HF_MuteGameMessageAudio = 1u << 21,
    HF_CharSelectInfoL = 1u << 22,
    HF_CharSelectInfoR = 1u << 23,
    HF_CharSelectRoster = 1u << 24,
    HF_CharSelectPresetL = 1u << 25,
    HF_CharSelectPresetR = 1u << 26,
    HF_CharSelectMuteAnnouncer = 1u << 27
};

static constexpr uint32_t HF_BattleGranularMask =
HF_IndicatorL | HF_IndicatorR | HF_PortraitL | HF_PortraitR |
HF_GaugeL | HF_GaugeR | HF_HeatChainL | HF_HeatChainR;
static constexpr uint32_t HF_MakuaiGranularMask =
HF_MakuaiPanelL | HF_MakuaiPanelR | HF_MakuaiNameL | HF_MakuaiNameR |
HF_MakuaiInfoPanelL | HF_MakuaiInfoPanelR;
static constexpr uint32_t HF_AnyTextureMask =
HF_BattleGranularMask | HF_MakuaiGranularMask;
static constexpr uint32_t HF_CharSelectMask =
HF_CharSelectInfoL | HF_CharSelectInfoR | HF_CharSelectRoster |
HF_CharSelectPresetL | HF_CharSelectPresetR;

static std::atomic<uint32_t> g_hideFlagsFast{ HF_None };

static inline uint32_t GetSharedTranqFlagsFast() {
    HWND hwnd = g_unrealHwnd.load(std::memory_order_relaxed);
    if (!hwnd) return STF_None;
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(GetPropW(hwnd, kTranqFlagsPropName)));
}

static uint32_t g_lastPublishedHudFlags = UINT32_MAX;

static void PublishSharedHudFlags(const HudConfig& cfg, bool enabled) {
    HWND hwnd = g_unrealHwnd.load(std::memory_order_relaxed);
    if (!hwnd) return;

    uint32_t shared = SHF_None;
    if (enabled && cfg.hideBattleCharName) {
        if (cfg.targetBattleCharName == 1 || cfg.targetBattleCharName == 3) shared |= SHF_HideCharNameL;
        if (cfg.targetBattleCharName == 2 || cfg.targetBattleCharName == 3) shared |= SHF_HideCharNameR;
    }

    if (shared == g_lastPublishedHudFlags) return;
    g_lastPublishedHudFlags = shared;

    if (shared == SHF_None) {
        RemovePropW(hwnd, kHudFlagsPropName);
    }
    else {
        SetPropW(hwnd, kHudFlagsPropName, reinterpret_cast<HANDLE>(static_cast<uintptr_t>(shared)));
    }
}

static void SyncHideFlagsFast(const HudConfig& cfg, bool enabled) {
    uint32_t flags = HF_None;
    if (enabled) {
        if (cfg.disableBattleHud)    flags |= HF_BattleHud;
        if (cfg.disableReplayInfo)   flags |= HF_ReplayInfo;
        if (cfg.disableGameMessages) {
            flags |= HF_GameMessages;
            if (cfg.muteGameMessageAudio) flags |= HF_MuteGameMessageAudio;
        }
        if (cfg.disableGuideText)    flags |= HF_GuideText;
        if (cfg.hideAllHud)          flags |= (HF_HideAll | HF_ReplayInfo);

        if (cfg.hidePlayerIndicator) {
            if (cfg.targetPlayerIndicator == 1 || cfg.targetPlayerIndicator == 3) flags |= HF_IndicatorL;
            if (cfg.targetPlayerIndicator == 2 || cfg.targetPlayerIndicator == 3) flags |= HF_IndicatorR;
        }
        if (cfg.hideCharPortrait) {
            if (cfg.targetCharPortrait == 1 || cfg.targetCharPortrait == 3) flags |= (HF_PortraitL | HF_HeatChainL);
            if (cfg.targetCharPortrait == 2 || cfg.targetCharPortrait == 3) flags |= (HF_PortraitR | HF_HeatChainR);
        }
        if (cfg.hideHeatChain) {
            if (cfg.targetHeatChain == 1 || cfg.targetHeatChain == 3) flags |= HF_HeatChainL;
            if (cfg.targetHeatChain == 2 || cfg.targetHeatChain == 3) flags |= HF_HeatChainR;
        }
        if (cfg.hideBattleCharName) {
            if (cfg.targetBattleCharName == 1 || cfg.targetBattleCharName == 3) flags |= HF_CharNameL;
            if (cfg.targetBattleCharName == 2 || cfg.targetBattleCharName == 3) flags |= HF_CharNameR;
        }
        if (cfg.hideHealthGaugeCustom) {
            if (cfg.targetHealthGaugeCustom == 1 || cfg.targetHealthGaugeCustom == 3) flags |= HF_GaugeL;
            if (cfg.targetHealthGaugeCustom == 2 || cfg.targetHealthGaugeCustom == 3) flags |= HF_GaugeR;
        }
        if (cfg.hideMakuaiPanel) {
            if (cfg.targetMakuaiPanel == 1 || cfg.targetMakuaiPanel == 3) flags |= HF_MakuaiPanelL;
            if (cfg.targetMakuaiPanel == 2 || cfg.targetMakuaiPanel == 3) flags |= HF_MakuaiPanelR;
        }
        if (cfg.hideMakuaiName) {
            if (cfg.targetMakuaiName == 1 || cfg.targetMakuaiName == 3) flags |= HF_MakuaiNameL;
            if (cfg.targetMakuaiName == 2 || cfg.targetMakuaiName == 3) flags |= HF_MakuaiNameR;
        }
        if (cfg.hideMakuaiInfoPanel) {
            if (cfg.targetMakuaiInfoPanel == 1 || cfg.targetMakuaiInfoPanel == 3) flags |= HF_MakuaiInfoPanelL;
            if (cfg.targetMakuaiInfoPanel == 2 || cfg.targetMakuaiInfoPanel == 3) flags |= HF_MakuaiInfoPanelR;
        }
        if (cfg.hideCharSelectInfo) {
            if (cfg.targetCharSelectInfo == 1 || cfg.targetCharSelectInfo == 3) flags |= HF_CharSelectInfoL;
            if (cfg.targetCharSelectInfo == 2 || cfg.targetCharSelectInfo == 3) flags |= HF_CharSelectInfoR;
        }
        if (cfg.hideCharSelectRoster) {
            flags |= HF_CharSelectRoster;
        }
        if (cfg.hideCharSelectPreset) {
            if (cfg.targetCharSelectPreset == 1 || cfg.targetCharSelectPreset == 3) flags |= HF_CharSelectPresetL;
            if (cfg.targetCharSelectPreset == 2 || cfg.targetCharSelectPreset == 3) flags |= HF_CharSelectPresetR;
        }
        if (cfg.muteCharSelectAnnouncer) {
            flags |= HF_CharSelectMuteAnnouncer;
        }
    }
    g_hideFlagsFast.store(flags, std::memory_order_relaxed);
    PublishSharedHudFlags(cfg, enabled);
}

// Cross-ASI coordination handles (badge/toast stacking, setup cascade, rebind lock)
static ULONGLONG g_badgeStartTick = 0;
static bool g_badgeExpired = false;
static HANDLE g_badgeSlotHandle = nullptr;
static int g_badgeSlotIndex = -1;
static int g_badgeSlotCorner = -1;

static uint64_t g_lastHandledToastSeq = 0;
static ULONGLONG g_toastStartTick = 0;
static bool g_toastActive = false;
static HANDLE g_toastSlotHandle = nullptr;
static int g_toastSlotIndex = -1;
static int g_toastSlotCorner = -1;

static HANDLE g_setupSlotHandle = nullptr;
static int g_setupSlotIndex = -1;
static HANDLE g_rebindLockHandle = nullptr;

static bool g_wasMenuOpen = false;
static bool g_applyBadgeCustomPosOnce = true;
static bool g_badgePosDirty = false;
static bool g_applyToastCustomPosOnce = true;
static bool g_toastPosDirty = false;

static float ClampFloat(float val, float lo, float hi) {
    if (val < lo) return lo;
    if (val > hi) return hi;
    return val;
}

static std::string ToLowerAscii(std::string s) {
    for (char& c : s) {
        if (static_cast<unsigned char>(c) < 0x80) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
    }
    return s;
}

static void ReleaseSlotHandle(HANDLE& handle, int& slotIndex, int& slotCorner) {
    if (handle) {
        CloseHandle(handle);
        handle = nullptr;
    }
    slotIndex = -1;
    slotCorner = -1;
}

static int AcquireSlotHandle(int corner, HANDLE& handle, int& slotIndex, int& slotCorner) {
    if (handle && slotCorner == corner && slotIndex >= 0) {
        return slotIndex;
    }
    ReleaseSlotHandle(handle, slotIndex, slotCorner);

    const DWORD pid = GetCurrentProcessId();
    for (int slot = 0; slot < 16; ++slot) {
        wchar_t evName[128]{};
        std::swprintf(evName, sizeof(evName) / sizeof(evName[0]),
            L"Local\\TK8_ASI_BadgeSlot_%lu_%d_%d", pid, corner, slot);

        SetLastError(0);
        HANDLE h = CreateEventW(nullptr, TRUE, FALSE, evName);
        if (h) {
            if (GetLastError() != ERROR_ALREADY_EXISTS) {
                handle = h;
                slotIndex = slot;
                slotCorner = corner;
                return slot;
            }
            CloseHandle(h);
        }
    }

    slotIndex = 0;
    slotCorner = corner;
    return 0;
}

static void ReleaseBadgeSlot() {
    ReleaseSlotHandle(g_badgeSlotHandle, g_badgeSlotIndex, g_badgeSlotCorner);
}

static int AcquireBadgeSlot(int corner) {
    return AcquireSlotHandle(corner, g_badgeSlotHandle, g_badgeSlotIndex, g_badgeSlotCorner);
}

static void ReleaseToastSlot() {
    ReleaseSlotHandle(g_toastSlotHandle, g_toastSlotIndex, g_toastSlotCorner);
}

static int AcquireToastSlot(int corner) {
    return AcquireSlotHandle(corner, g_toastSlotHandle, g_toastSlotIndex, g_toastSlotCorner);
}

static void ReleaseSetupSlot() {
    if (g_setupSlotHandle) {
        CloseHandle(g_setupSlotHandle);
        g_setupSlotHandle = nullptr;
    }
    g_setupSlotIndex = -1;
}

static int AcquireSetupSlot() {
    if (g_setupSlotHandle && g_setupSlotIndex >= 0) {
        return g_setupSlotIndex;
    }
    const DWORD pid = GetCurrentProcessId();
    for (int slot = 0; slot < 16; ++slot) {
        wchar_t evName[128]{};
        std::swprintf(evName, sizeof(evName) / sizeof(evName[0]),
            L"Local\\TK8_ASI_SetupSlot_%lu_%d", pid, slot);

        SetLastError(0);
        HANDLE h = CreateEventW(nullptr, TRUE, FALSE, evName);
        if (h) {
            if (GetLastError() != ERROR_ALREADY_EXISTS) {
                g_setupSlotHandle = h;
                g_setupSlotIndex = slot;
                return slot;
            }
            CloseHandle(h);
        }
    }
    g_setupSlotIndex = 0;
    return 0;
}

static void SetRebindTarget(RebindTarget target) {
    g_rebindTarget.store(static_cast<int>(target), std::memory_order_relaxed);
    if (target != RebindTarget::None) {
        if (!g_rebindLockHandle) {
            wchar_t evName[96]{};
            std::swprintf(evName, sizeof(evName) / sizeof(evName[0]),
                L"Local\\TK8_ASI_Rebinding_%lu", GetCurrentProcessId());
            g_rebindLockHandle = CreateEventW(nullptr, TRUE, FALSE, evName);
        }
    }
    else if (g_rebindLockHandle) {
        CloseHandle(g_rebindLockHandle);
        g_rebindLockHandle = nullptr;
    }
}

static bool IsAnotherModRebinding() {
    if (g_rebindLockHandle) return false;
    wchar_t evName[96]{};
    std::swprintf(evName, sizeof(evName) / sizeof(evName[0]),
        L"Local\\TK8_ASI_Rebinding_%lu", GetCurrentProcessId());
    HANDLE h = OpenEventW(SYNCHRONIZE, FALSE, evName);
    if (h) {
        CloseHandle(h);
        return true;
    }
    return false;
}

static bool IsModifierKey(WPARAM vk) {
    return vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
        vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT ||
        vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU;
}

static uint32_t GetCurrentModifiers() {
    uint32_t m = MOD_NONE;
    if (GetAsyncKeyState(VK_LCONTROL) & 0x8000) m |= MOD_LCTRL;
    if (GetAsyncKeyState(VK_RCONTROL) & 0x8000) m |= MOD_RCTRL;
    if (GetAsyncKeyState(VK_LSHIFT) & 0x8000) m |= MOD_LSHIFT;
    if (GetAsyncKeyState(VK_RSHIFT) & 0x8000) m |= MOD_RSHIFT;
    if (GetAsyncKeyState(VK_LMENU) & 0x8000) m |= MOD_LALT;
    if (GetAsyncKeyState(VK_RMENU) & 0x8000) m |= MOD_RALT;
    return m;
}

static std::string GetKeyName(int vk) {
    UINT sc = MapVirtualKeyA(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
    switch (vk) {
    case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END:
    case VK_PRIOR: case VK_NEXT: case VK_LEFT: case VK_RIGHT:
    case VK_UP: case VK_DOWN: case VK_DIVIDE: case VK_NUMLOCK:
        sc |= 0x100;
        break;
    default:
        break;
    }
    char name[64]{};
    if (GetKeyNameTextA(static_cast<LONG>(sc << 16), name, sizeof(name)) > 0) {
        return std::string(name);
    }
    char fallback[16]{};
    std::snprintf(fallback, sizeof(fallback), "VK_%02X", vk);
    return std::string(fallback);
}

static std::string FormatModifiers(uint32_t mods) {
    std::string s;
    if (mods & MOD_LCTRL)  s += "L-Ctrl + ";
    if (mods & MOD_RCTRL)  s += "R-Ctrl + ";
    if (mods & MOD_LSHIFT) s += "L-Shift + ";
    if (mods & MOD_RSHIFT) s += "R-Shift + ";
    if (mods & MOD_LALT)   s += "L-Alt + ";
    if (mods & MOD_RALT)   s += "R-Alt + ";
    return s;
}

static std::string FormatKeyBind(const KeyBind& kb) {
    return FormatModifiers(kb.mods) + GetKeyName(kb.vk);
}

static int CountEnabledOptions(const HudConfig& cfg) {
    int count = 0;
    if (cfg.disableBattleHud)                                  ++count;
    if (cfg.disableReplayInfo)                                 ++count;
    if (cfg.disableGameMessages)                               ++count;
    if (cfg.disableGameMessages && cfg.muteGameMessageAudio)   ++count;
    if (cfg.disableGuideText)                                  ++count;
    if (cfg.hideAllHud)                                        ++count;
    if (cfg.hidePlayerIndicator)                               ++count;
    if (cfg.hideCharPortrait)                                  ++count;
    if (cfg.hideHeatChain)                                     ++count;
    if (cfg.hideBattleCharName)                                ++count;
    if (cfg.hideHealthGaugeCustom)                             ++count;
    if (cfg.hideMakuaiPanel)                                   ++count;
    if (cfg.hideMakuaiName)                                    ++count;
    if (cfg.hideMakuaiInfoPanel)                               ++count;
    if (cfg.hideCharSelectInfo)                                ++count;
    if (cfg.hideCharSelectRoster)                              ++count;
    if (cfg.hideCharSelectPreset)                              ++count;
    if (cfg.muteCharSelectAnnouncer)                           ++count;
    return count;
}

static std::string BuildEnabledStatusText(const HudConfig& cfg) {
    const int count = CountEnabledOptions(cfg);
    if (count == 0) return "ENABLED | None";
    if (count == 1) return "ENABLED (1 option active)";
    return "ENABLED (" + std::to_string(count) + " options active)";
}

static void InitIniPath(HMODULE mod) {
    char path[MAX_PATH]{};
    GetModuleFileNameA(mod, path, MAX_PATH);
    std::string dir(path);
    const size_t slash = dir.find_last_of("\\/");
    if (slash != std::string::npos) {
        dir.resize(slash + 1);
    }
    g_iniPath = dir + "TekkenHudDisabler.ini";
}

static void LoadConfig() {
    if (g_iniPath.empty()) return;
    const char* p = g_iniPath.c_str();
    std::lock_guard<std::mutex> lock(g_cfgMutex);

    const int cfgFlag = GetPrivateProfileIntA("Settings", "KeybindsConfigured", -1, p);
    const int savedToggleKey = GetPrivateProfileIntA("Settings", "ToggleKey", -1, p);
    const int savedMenuKey = GetPrivateProfileIntA("Settings", "MenuKey", -1, p);

    if (cfgFlag == 1) {
        g_cfg.keybindsConfigured = true;
    }
    else if (cfgFlag == 0) {
        g_cfg.keybindsConfigured = false;
    }
    else {
        g_cfg.keybindsConfigured = (savedToggleKey != -1 && savedMenuKey != -1);
    }

    g_cfg.toggleBind.vk = (savedToggleKey != -1) ? savedToggleKey : VK_F8;
    g_cfg.toggleBind.mods = static_cast<uint32_t>(GetPrivateProfileIntA("Settings", "ToggleMods", 0, p));
    g_cfg.menuBind.vk = (savedMenuKey != -1) ? savedMenuKey : VK_F8;
    g_cfg.menuBind.mods = static_cast<uint32_t>(GetPrivateProfileIntA("Settings", "MenuMods", (savedMenuKey == -1) ? static_cast<int>(MOD_LCTRL) : 0, p));
    g_cfg.enableToggleKeybind = GetPrivateProfileIntA("Settings", "EnableToggleKeybind", 1, p) != 0;
    g_cfg.enableOnLaunch = GetPrivateProfileIntA("Settings", "EnableOnLaunch", 0, p) != 0;

    g_cfg.disableBattleHud = GetPrivateProfileIntA("Settings", "DisableBattleHud", 0, p) != 0;
    g_cfg.disableReplayInfo = GetPrivateProfileIntA("Settings", "DisableReplayInfo", 1, p) != 0;
    g_cfg.disableGameMessages = GetPrivateProfileIntA("Settings", "DisableGameMessages", 0, p) != 0;
    g_cfg.muteGameMessageAudio = GetPrivateProfileIntA("Settings", "MuteGameMessageAudio", 0, p) != 0;
    g_cfg.disableGuideText = GetPrivateProfileIntA("Settings", "DisableGuideText", 1, p) != 0;
    g_cfg.hideAllHud = GetPrivateProfileIntA("Settings", "HideAllHud", 0, p) != 0;

    g_cfg.hidePlayerIndicator = GetPrivateProfileIntA("Settings", "HidePlayerIndicator", 0, p) != 0;
    g_cfg.targetPlayerIndicator = GetPrivateProfileIntA("Settings", "TargetPlayerIndicator", 3, p);
    g_cfg.hideCharPortrait = GetPrivateProfileIntA("Settings", "HideCharPortrait", 0, p) != 0;
    g_cfg.targetCharPortrait = GetPrivateProfileIntA("Settings", "TargetCharPortrait", 3, p);
    g_cfg.hideHeatChain = GetPrivateProfileIntA("Settings", "HideHeatChain", 0, p) != 0;
    g_cfg.targetHeatChain = GetPrivateProfileIntA("Settings", "TargetHeatChain", 3, p);
    g_cfg.hideBattleCharName = GetPrivateProfileIntA("Settings", "HideBattleCharName", 0, p) != 0;
    g_cfg.targetBattleCharName = GetPrivateProfileIntA("Settings", "TargetBattleCharName", 3, p);
    g_cfg.hideHealthGaugeCustom = GetPrivateProfileIntA("Settings", "HideHealthGaugeCustom", 0, p) != 0;
    g_cfg.targetHealthGaugeCustom = GetPrivateProfileIntA("Settings", "TargetHealthGaugeCustom", 3, p);

    g_cfg.hideMakuaiPanel = GetPrivateProfileIntA("Settings", "HideMakuaiPanel", 0, p) != 0;
    g_cfg.targetMakuaiPanel = GetPrivateProfileIntA("Settings", "TargetMakuaiPanel", 3, p);
    g_cfg.hideMakuaiName = GetPrivateProfileIntA("Settings", "HideMakuaiName", 0, p) != 0;
    g_cfg.targetMakuaiName = GetPrivateProfileIntA("Settings", "TargetMakuaiName", 3, p);
    g_cfg.hideMakuaiInfoPanel = GetPrivateProfileIntA("Settings", "HideMakuaiInfoPanel", 0, p) != 0;
    g_cfg.targetMakuaiInfoPanel = GetPrivateProfileIntA("Settings", "TargetMakuaiInfoPanel", 3, p);

    g_cfg.hideCharSelectInfo = GetPrivateProfileIntA("Settings", "HideCharSelectInfo", 0, p) != 0;
    g_cfg.targetCharSelectInfo = GetPrivateProfileIntA("Settings", "TargetCharSelectInfo", 3, p);
    g_cfg.hideCharSelectRoster = GetPrivateProfileIntA("Settings", "HideCharSelectRoster", 0, p) != 0;
    g_cfg.hideCharSelectPreset = GetPrivateProfileIntA("Settings", "HideCharSelectPreset", 0, p) != 0;
    g_cfg.targetCharSelectPreset = GetPrivateProfileIntA("Settings", "TargetCharSelectPreset", 3, p);
    g_cfg.muteCharSelectAnnouncer = GetPrivateProfileIntA("Settings", "MuteCharSelectAnnouncer", 0, p) != 0;

    g_cfg.showStartupBadge = GetPrivateProfileIntA("Settings", "ShowStartupBadge", 1, p) != 0;
    g_cfg.startupBadgeSeconds = GetPrivateProfileIntA("Settings", "StartupBadgeSeconds", 5, p);
    g_cfg.badgeAnchor = GetPrivateProfileIntA("Settings", "BadgeAnchor", static_cast<int>(BadgeAnchor::BottomLeft), p);
    g_cfg.badgeCustomX = GetPrivateProfileIntA("Settings", "BadgePosX", -1, p);
    g_cfg.badgeCustomY = GetPrivateProfileIntA("Settings", "BadgePosY", -1, p);

    g_cfg.showStatusToast = GetPrivateProfileIntA("Settings", "ShowStatusToast", 1, p) != 0;
    g_cfg.statusToastSeconds = GetPrivateProfileIntA("Settings", "StatusToastSeconds", 3, p);
    g_cfg.statusToastAnchor = GetPrivateProfileIntA("Settings", "StatusToastAnchor", static_cast<int>(StatusToastAnchor::SameAsStartupBadge), p);
    g_cfg.statusToastCustomX = GetPrivateProfileIntA("Settings", "StatusToastPosX", -1, p);
    g_cfg.statusToastCustomY = GetPrivateProfileIntA("Settings", "StatusToastPosY", -1, p);

    auto clampTarget = [](int& v) { if (v < 1 || v > 3) v = 3; };
    clampTarget(g_cfg.targetPlayerIndicator);
    clampTarget(g_cfg.targetCharPortrait);
    clampTarget(g_cfg.targetHeatChain);
    clampTarget(g_cfg.targetBattleCharName);
    clampTarget(g_cfg.targetHealthGaugeCustom);
    clampTarget(g_cfg.targetMakuaiPanel);
    clampTarget(g_cfg.targetMakuaiName);
    clampTarget(g_cfg.targetMakuaiInfoPanel);
    clampTarget(g_cfg.targetCharSelectInfo);
    clampTarget(g_cfg.targetCharSelectPreset);

    if (g_cfg.startupBadgeSeconds < 1) g_cfg.startupBadgeSeconds = 1;
    if (g_cfg.startupBadgeSeconds > 15) g_cfg.startupBadgeSeconds = 15;
    if (g_cfg.badgeAnchor < 0 || g_cfg.badgeAnchor > static_cast<int>(BadgeAnchor::Custom)) {
        g_cfg.badgeAnchor = static_cast<int>(BadgeAnchor::BottomLeft);
    }
    if (g_cfg.statusToastSeconds < 1) g_cfg.statusToastSeconds = 1;
    if (g_cfg.statusToastSeconds > 15) g_cfg.statusToastSeconds = 15;
    if (g_cfg.statusToastAnchor < 0 || g_cfg.statusToastAnchor > static_cast<int>(StatusToastAnchor::Custom)) {
        g_cfg.statusToastAnchor = static_cast<int>(StatusToastAnchor::SameAsStartupBadge);
    }

    g_isHidden.store(g_cfg.enableOnLaunch, std::memory_order_relaxed);
    g_firstTimeSetupOpen.store(!g_cfg.keybindsConfigured, std::memory_order_relaxed);
    g_showStartupBadgeFast.store(g_cfg.showStartupBadge, std::memory_order_relaxed);
    SyncHideFlagsFast(g_cfg, g_cfg.enableOnLaunch);
}

static void WriteConfigToDisk(const HudConfig& snap) {
    if (g_iniPath.empty()) return;
    const char* p = g_iniPath.c_str();

    char buf[32]{};
    WritePrivateProfileStringA("Settings", "KeybindsConfigured", snap.keybindsConfigured ? "1" : "0", p);
    WritePrivateProfileStringA("Settings", "EnableToggleKeybind", snap.enableToggleKeybind ? "1" : "0", p);
    WritePrivateProfileStringA("Settings", "EnableOnLaunch", snap.enableOnLaunch ? "1" : "0", p);

    std::snprintf(buf, sizeof(buf), "%d", snap.toggleBind.vk);
    WritePrivateProfileStringA("Settings", "ToggleKey", buf, p);
    std::snprintf(buf, sizeof(buf), "%u", snap.toggleBind.mods);
    WritePrivateProfileStringA("Settings", "ToggleMods", buf, p);

    std::snprintf(buf, sizeof(buf), "%d", snap.menuBind.vk);
    WritePrivateProfileStringA("Settings", "MenuKey", buf, p);
    std::snprintf(buf, sizeof(buf), "%u", snap.menuBind.mods);
    WritePrivateProfileStringA("Settings", "MenuMods", buf, p);

    WritePrivateProfileStringA("Settings", "DisableBattleHud", snap.disableBattleHud ? "1" : "0", p);
    WritePrivateProfileStringA("Settings", "DisableReplayInfo", snap.disableReplayInfo ? "1" : "0", p);
    WritePrivateProfileStringA("Settings", "DisableGameMessages", snap.disableGameMessages ? "1" : "0", p);
    WritePrivateProfileStringA("Settings", "MuteGameMessageAudio", snap.muteGameMessageAudio ? "1" : "0", p);
    WritePrivateProfileStringA("Settings", "DisableGuideText", snap.disableGuideText ? "1" : "0", p);
    WritePrivateProfileStringA("Settings", "HideAllHud", snap.hideAllHud ? "1" : "0", p);

    WritePrivateProfileStringA("Settings", "HidePlayerIndicator", snap.hidePlayerIndicator ? "1" : "0", p);
    std::snprintf(buf, sizeof(buf), "%d", snap.targetPlayerIndicator);
    WritePrivateProfileStringA("Settings", "TargetPlayerIndicator", buf, p);

    WritePrivateProfileStringA("Settings", "HideCharPortrait", snap.hideCharPortrait ? "1" : "0", p);
    std::snprintf(buf, sizeof(buf), "%d", snap.targetCharPortrait);
    WritePrivateProfileStringA("Settings", "TargetCharPortrait", buf, p);

    WritePrivateProfileStringA("Settings", "HideHeatChain", snap.hideHeatChain ? "1" : "0", p);
    std::snprintf(buf, sizeof(buf), "%d", snap.targetHeatChain);
    WritePrivateProfileStringA("Settings", "TargetHeatChain", buf, p);

    WritePrivateProfileStringA("Settings", "HideBattleCharName", snap.hideBattleCharName ? "1" : "0", p);
    std::snprintf(buf, sizeof(buf), "%d", snap.targetBattleCharName);
    WritePrivateProfileStringA("Settings", "TargetBattleCharName", buf, p);

    WritePrivateProfileStringA("Settings", "HideHealthGaugeCustom", snap.hideHealthGaugeCustom ? "1" : "0", p);
    std::snprintf(buf, sizeof(buf), "%d", snap.targetHealthGaugeCustom);
    WritePrivateProfileStringA("Settings", "TargetHealthGaugeCustom", buf, p);

    WritePrivateProfileStringA("Settings", "HideMakuaiPanel", snap.hideMakuaiPanel ? "1" : "0", p);
    std::snprintf(buf, sizeof(buf), "%d", snap.targetMakuaiPanel);
    WritePrivateProfileStringA("Settings", "TargetMakuaiPanel", buf, p);

    WritePrivateProfileStringA("Settings", "HideMakuaiName", snap.hideMakuaiName ? "1" : "0", p);
    std::snprintf(buf, sizeof(buf), "%d", snap.targetMakuaiName);
    WritePrivateProfileStringA("Settings", "TargetMakuaiName", buf, p);

    WritePrivateProfileStringA("Settings", "HideMakuaiInfoPanel", snap.hideMakuaiInfoPanel ? "1" : "0", p);
    std::snprintf(buf, sizeof(buf), "%d", snap.targetMakuaiInfoPanel);
    WritePrivateProfileStringA("Settings", "TargetMakuaiInfoPanel", buf, p);

    WritePrivateProfileStringA("Settings", "HideCharSelectInfo", snap.hideCharSelectInfo ? "1" : "0", p);
    std::snprintf(buf, sizeof(buf), "%d", snap.targetCharSelectInfo);
    WritePrivateProfileStringA("Settings", "TargetCharSelectInfo", buf, p);

    WritePrivateProfileStringA("Settings", "HideCharSelectRoster", snap.hideCharSelectRoster ? "1" : "0", p);

    WritePrivateProfileStringA("Settings", "HideCharSelectPreset", snap.hideCharSelectPreset ? "1" : "0", p);
    std::snprintf(buf, sizeof(buf), "%d", snap.targetCharSelectPreset);
    WritePrivateProfileStringA("Settings", "TargetCharSelectPreset", buf, p);

    WritePrivateProfileStringA("Settings", "MuteCharSelectAnnouncer", snap.muteCharSelectAnnouncer ? "1" : "0", p);

    WritePrivateProfileStringA("Settings", "ShowStartupBadge", snap.showStartupBadge ? "1" : "0", p);
    std::snprintf(buf, sizeof(buf), "%d", snap.startupBadgeSeconds);
    WritePrivateProfileStringA("Settings", "StartupBadgeSeconds", buf, p);
    std::snprintf(buf, sizeof(buf), "%d", snap.badgeAnchor);
    WritePrivateProfileStringA("Settings", "BadgeAnchor", buf, p);
    std::snprintf(buf, sizeof(buf), "%d", snap.badgeCustomX);
    WritePrivateProfileStringA("Settings", "BadgePosX", buf, p);
    std::snprintf(buf, sizeof(buf), "%d", snap.badgeCustomY);
    WritePrivateProfileStringA("Settings", "BadgePosY", buf, p);

    WritePrivateProfileStringA("Settings", "ShowStatusToast", snap.showStatusToast ? "1" : "0", p);
    std::snprintf(buf, sizeof(buf), "%d", snap.statusToastSeconds);
    WritePrivateProfileStringA("Settings", "StatusToastSeconds", buf, p);
    std::snprintf(buf, sizeof(buf), "%d", snap.statusToastAnchor);
    WritePrivateProfileStringA("Settings", "StatusToastAnchor", buf, p);
    std::snprintf(buf, sizeof(buf), "%d", snap.statusToastCustomX);
    WritePrivateProfileStringA("Settings", "StatusToastPosX", buf, p);
    std::snprintf(buf, sizeof(buf), "%d", snap.statusToastCustomY);
    WritePrivateProfileStringA("Settings", "StatusToastPosY", buf, p);
}

static DWORD WINAPI ConfigWriterThread(LPVOID) {
    while (g_configSaveEvent && WaitForSingleObject(g_configSaveEvent, INFINITE) == WAIT_OBJECT_0) {
        Sleep(200); // Coalesce rapid clicks into a single off-thread disk write
        ResetEvent(g_configSaveEvent);
        if (!g_configDirty.exchange(false, std::memory_order_acq_rel)) continue;
        HudConfig snap{};
        {
            std::lock_guard<std::mutex> lock(g_cfgMutex);
            snap = g_cfg;
        }
        WriteConfigToDisk(snap);
    }
    return 0;
}

static void SaveConfig() {
    HudConfig snap{};
    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        snap = g_cfg;
    }
    g_showStartupBadgeFast.store(snap.showStartupBadge, std::memory_order_relaxed);
    SyncHideFlagsFast(snap, g_isHidden.load(std::memory_order_relaxed));

    if (g_configSaveEvent) {
        g_configDirty.store(true, std::memory_order_release);
        SetEvent(g_configSaveEvent);
    }
    else {
        WriteConfigToDisk(snap);
    }
}

static void FlushPendingConfigSync() {
    if (!g_configDirty.exchange(false, std::memory_order_acq_rel)) return;
    HudConfig snap{};
    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        snap = g_cfg;
    }
    WriteConfigToDisk(snap);
}

// ------------------------- Patch-Resistant UE5 Runtime Resolver -------------------------

template <typename T>
struct GObjectsPtrTraits { using PtrType = decltype(std::declval<T&>().operator->()); };

template <typename T>
struct GObjectsPtrTraits<T*> { using PtrType = T*; };

using GObjectsPtr = typename GObjectsPtrTraits<decltype(SDK::UObject::GObjects)>::PtrType;

struct FChunkedArrayHeader {
    uintptr_t Objects;
    uintptr_t PreAllocated;
    int32_t MaxElements;
    int32_t NumElements;
    int32_t MaxChunks;
    int32_t NumChunks;
};

struct FNamePoolHeader {
    uint64_t Lock;
    uint32_t CurrentBlock;
    uint32_t CurrentByteCursor;
    uint8_t* Blocks[1];
};

static GObjectsPtr g_gobjects = nullptr;
static FNamePoolHeader* g_namePool = nullptr;

static SDK::UClass* g_widgetClass = nullptr;
static SDK::UClass* g_userWidgetClass = nullptr;
static SDK::UClass* g_imageClass = nullptr;
static SDK::UClass* g_matInstDynamicClass = nullptr;
static SDK::UClass* g_makuaiClass = nullptr;
static SDK::UClass* g_textBlockClass = nullptr;
static SDK::UClass* g_akAudioEventClass = nullptr;

static SDK::UObject* g_kismetStringLibCDO = nullptr;
static SDK::UObject* g_kismetTextLibCDO = nullptr;
static SDK::UFunction* g_getVisibilityFunc = nullptr;
static SDK::UFunction* g_setVisibilityFunc = nullptr;
static SDK::UFunction* g_setRenderOpacityFunc = nullptr;
static SDK::UFunction* g_stopAllAnimationsFunc = nullptr;
static SDK::UFunction* g_k2GetTexParamFunc = nullptr;
static SDK::UFunction* g_convStringToNameFunc = nullptr;
static SDK::UFunction* g_textBlockGetTextFunc = nullptr;
static SDK::UFunction* g_convTextToStringFunc = nullptr;
static SDK::UFunction* g_akLoadDataFunc = nullptr;
static SDK::UFunction* g_akUnloadDataFunc = nullptr;

static std::atomic<uint32_t> g_constructNameIdx{ 0 };
static std::atomic<uint32_t> g_destructNameIdx{ 0 };
static std::atomic<uint32_t> g_makuaiOnSetPlayerInfoNameIdx{ 0 };
static std::atomic<uint32_t> g_playInAnimNameIdx{ 0 };
static std::atomic<uint32_t> g_playOnAnimNameIdx{ 0 };
static std::atomic<uint32_t> g_playOffAnimNameIdx{ 0 };
static std::atomic<uint32_t> g_playOutAnimNameIdx{ 0 };
static std::atomic<uint32_t> g_replayInfoNameIdx{ 0 };
static std::atomic<uint32_t> g_setZoneChainVisNameIdx{ 0 };
static std::atomic<uint32_t> g_csSetPlayerInfoVisNameIdx{ 0 };
static std::atomic<uint32_t> g_csShowSlotPanelNameIdx{ 0 };
static std::atomic<uint32_t> g_csOnCharacterEntryNameIdx{ 0 };
static std::atomic<uint32_t> g_csOnSelected1PNameIdx{ 0 };
static std::atomic<uint32_t> g_csOnSelected2PNameIdx{ 0 };
static std::atomic<uint32_t> g_csOnSelected1P2PNameIdx{ 0 };
static std::atomic<uint32_t> g_csOnSelectedCPUNameIdx{ 0 };

enum AkPostKind : uint8_t {
    AKP_None = 0,
    AKP_EventAt0x00,      // PostEvent, PostAkEvent, PostEventAtLocation, PostAkEventAndWaitForEnd, PostAkEventAndWaitForEndAsync
    AKP_EventAt0x08,      // PostEventAsync, PostAkEventAsync (WorldContextObject at 0x00, AkEvent at 0x08)
    AKP_EventNameAt0x00   // PostEventByName, PostEventAtLocationByName (FString EventName at 0x00)
};

static std::atomic<uint32_t> g_akPostEventNameIdx{ 0 };
static std::atomic<uint32_t> g_akPostAkEventNameIdx{ 0 };
static std::atomic<uint32_t> g_akPostEventAsyncNameIdx{ 0 };
static std::atomic<uint32_t> g_akPostAkEventAsyncNameIdx{ 0 };
static std::atomic<uint32_t> g_akPostEventAtLocNameIdx{ 0 };
static std::atomic<uint32_t> g_akPostAkEventWaitNameIdx{ 0 };
static std::atomic<uint32_t> g_akPostAkEventWaitAsyncNameIdx{ 0 };
static std::atomic<uint32_t> g_akPostEventByNameIdx{ 0 };
static std::atomic<uint32_t> g_akPostEventAtLocByNameIdx{ 0 };

static uint32_t g_gameMsgAudioTable[64]{};

static void InsertGameMsgAudioId(uint32_t compIdx) {
    if (compIdx == 0) return;
    uint32_t slot = (compIdx * 2654435761u) & 63u;
    while (g_gameMsgAudioTable[slot] != 0 && g_gameMsgAudioTable[slot] != compIdx) {
        slot = (slot + 1u) & 63u;
    }
    g_gameMsgAudioTable[slot] = compIdx;
}

static inline bool IsGameMsgAudioCompIdx(uint32_t compIdx) {
    if (compIdx == 0) return false;
    uint32_t slot = (compIdx * 2654435761u) & 63u;
    while (g_gameMsgAudioTable[slot] != 0) {
        if (g_gameMsgAudioTable[slot] == compIdx) return true;
        slot = (slot + 1u) & 63u;
    }
    return false;
}

static bool IsGameMsgAudioNameStr(const std::string& raw) {
    if (raw.empty()) return false;
    std::string s = ToLowerAscii(raw);
    const size_t dot = s.find_last_of('.');
    if (dot != std::string::npos) s = s.substr(dot + 1);
    const size_t slash = s.find_last_of('/');
    if (slash != std::string::npos) s = s.substr(slash + 1);

    static constexpr const char* kEvents[] = {
        "play_round1", "play_round2", "play_round3", "play_round4", "play_round5",
        "play_round6", "play_round7", "play_round8", "play_round9", "play_finalround",
        "play_fight", "play_ko", "play_doubleko", "play_great", "play_perfect",
        "play_timeup", "play_draw", "play_youwin", "play_win", "play_wins",
        "play_youlose", "play_lose", "play_loses"
    };
    for (const char* ev : kEvents) {
        if (s == ev) return true;
    }
    return false;
}

static bool IsCharSelectAnnouncerNameStr(const std::string& raw) {
    if (raw.empty()) return false;
    std::string s = ToLowerAscii(raw);
    const size_t dot = s.find_last_of('.');
    if (dot != std::string::npos) s = s.substr(dot + 1);
    const size_t slash = s.find_last_of('/');
    if (slash != std::string::npos) s = s.substr(slash + 1);
    return s.rfind("play_syvo_name_", 0) == 0 && s.size() > 15;
}

static bool g_nameIdsInitialized = false;

static bool g_mainTexFNameCached = false;
static SDK::FName g_mainTexFName{};

enum WidgetNameTag : uint8_t {
    WT_None = 0,
    WT_CharIconL, WT_CharIconR,
    WT_Name1L, WT_Name2L, WT_Name1R, WT_Name2R,
    WT_NamePlate2L, WT_NamePlate2R,
    WT_TbChNameL, WT_TbChNameR,
    WT_OnlineBaseL, WT_OnlineBaseR,
    WT_OnlineIdTextL, WT_OnlineIdTextR,
    WT_MakuaiPanelL, WT_MakuaiPanelR,
    WT_MakuaiNameL, WT_MakuaiNameR,
    WT_HeatChainL, WT_HeatChainR,
    WT_CSInfoL, WT_CSInfoR,
    WT_CSRoster,
    WT_CSPresetL, WT_CSPresetR
};

struct NameIdSlot {
    uint32_t compIdx = 0;
    uint8_t tag = WT_None;
};

static NameIdSlot g_widgetNameTable[128]{};

static bool g_gobjectsMatchedStatic = false;
static std::atomic<bool> g_resolverReady{ false };
static std::atomic<bool> g_resolverDone{ false };
static char g_resolverStatus[128] = "Initializing...";

using ProcessEventFn = void(__fastcall*)(SDK::UObject*, SDK::UFunction*, void*);
static ProcessEventFn oProcessEvent = nullptr;

// Used ONLY during one-time startup discovery (never in hot ProcessEvent / sweep loops)
static bool IsReadableMemory(const void* ptr, size_t size) {
    if (!ptr || reinterpret_cast<uintptr_t>(ptr) < 0x10000) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(ptr, &mbi, sizeof(mbi)) == 0) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;

    const DWORD readableMask = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
        PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    if ((mbi.Protect & readableMask) == 0) return false;

    const uintptr_t start = reinterpret_cast<uintptr_t>(ptr);
    const uintptr_t regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    return (start + size) <= regionEnd;
}

static inline bool IsLikelyValidPtr(const void* ptr) {
    const uintptr_t p = reinterpret_cast<uintptr_t>(ptr);
    return p >= 0x10000 && p < 0x00007FFFFFFFFFFFULL;
}

static bool IsValidGObjectsCandidate(uintptr_t addr) {
    if (!IsReadableMemory(reinterpret_cast<void*>(addr), sizeof(FChunkedArrayHeader))) return false;
    const auto* hdr = reinterpret_cast<const FChunkedArrayHeader*>(addr);

    if (hdr->MaxElements < 0x10000 || hdr->MaxElements > 0x2000000) return false;
    if ((hdr->MaxElements % 0x10000) != 0) return false;
    if (hdr->NumElements < 5000 || hdr->NumElements > hdr->MaxElements) return false;
    if (hdr->MaxChunks != (hdr->MaxElements / 0x10000)) return false;
    if (hdr->NumChunks <= 0 || hdr->NumChunks > hdr->MaxChunks) return false;
    if (hdr->NumChunks != ((hdr->NumElements + 0xFFFF) / 0x10000)) return false;

    const size_t ptrTableBytes = static_cast<size_t>(hdr->MaxChunks) * sizeof(uintptr_t);
    if (!IsReadableMemory(reinterpret_cast<void*>(hdr->Objects), ptrTableBytes)) return false;

    const auto* chunks = reinterpret_cast<const uintptr_t*>(hdr->Objects);
    if (!IsReadableMemory(reinterpret_cast<void*>(chunks[0]), 64)) return false;
    if (!IsReadableMemory(reinterpret_cast<void*>(chunks[hdr->NumChunks - 1]), 64)) return false;
    if (hdr->NumChunks < hdr->MaxChunks && chunks[hdr->NumChunks] != 0) return false;

    auto* candidate = reinterpret_cast<GObjectsPtr>(addr);
    SDK::UObject* o0 = candidate->GetByIndex(0);
    if (!IsReadableMemory(o0, sizeof(SDK::UObject))) return false;
    if (!IsReadableMemory(o0->Class, sizeof(SDK::UObject))) return false;
    return true;
}

static bool IsValidFNamePoolCandidate(uintptr_t addr) {
    if (!IsReadableMemory(reinterpret_cast<void*>(addr), 0x18)) return false;
    const auto* hdr = reinterpret_cast<const FNamePoolHeader*>(addr);

    if (hdr->CurrentBlock >= 8192) return false;
    if (hdr->CurrentByteCursor == 0 || hdr->CurrentByteCursor > 0x20000) return false;

    const uint8_t* block0 = hdr->Blocks[0];
    if (!IsReadableMemory(block0, 32)) return false;

    const uint16_t h0 = *reinterpret_cast<const uint16_t*>(block0);
    if ((h0 & 1) != 0 || (h0 >> 6) != 4) return false;
    if (std::memcmp(block0 + 2, "None", 4) != 0) return false;

    const uint16_t h1 = *reinterpret_cast<const uint16_t*>(block0 + 6);
    if ((h1 & 1) != 0 || (h1 >> 6) != 12) return false;
    if (std::memcmp(block0 + 8, "ByteProperty", 12) != 0) return false;

    if (hdr->CurrentBlock > 0) {
        const size_t blocksEndOffset = offsetof(FNamePoolHeader, Blocks) +
            (static_cast<size_t>(hdr->CurrentBlock) + 1) * sizeof(uint8_t*);
        if (!IsReadableMemory(reinterpret_cast<void*>(addr), blocksEndOffset)) return false;
        if (!IsReadableMemory(hdr->Blocks[hdr->CurrentBlock], 16)) return false;
    }
    return true;
}

static GObjectsPtr FindGObjects() {
    const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    const uintptr_t staticAddr = base + static_cast<uintptr_t>(SDK::Offsets::GObjects);
    if (IsValidGObjectsCandidate(staticAddr)) {
        g_gobjectsMatchedStatic = true;
        return reinterpret_cast<GObjectsPtr>(staticAddr);
    }

    g_gobjectsMatchedStatic = false;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;

    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
        if ((sec->Characteristics & IMAGE_SCN_MEM_WRITE) == 0) continue;
        const size_t size = sec->Misc.VirtualSize ? sec->Misc.VirtualSize : sec->SizeOfRawData;
        if (size < sizeof(FChunkedArrayHeader)) continue;

        const uintptr_t start = base + sec->VirtualAddress;
        const uintptr_t end = start + size - sizeof(FChunkedArrayHeader);
        for (uintptr_t cur = start; cur <= end; cur += 8) {
            if (IsValidGObjectsCandidate(cur)) return reinterpret_cast<GObjectsPtr>(cur);
        }
    }
    return nullptr;
}

static FNamePoolHeader* FindFNamePool() {
    const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;

    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
        if ((sec->Characteristics & IMAGE_SCN_MEM_WRITE) == 0) continue;
        const size_t size = sec->Misc.VirtualSize ? sec->Misc.VirtualSize : sec->SizeOfRawData;
        if (size < 0x100) continue;

        const uintptr_t start = base + sec->VirtualAddress;
        const uintptr_t end = start + size - 0x18;
        for (uintptr_t cur = start; cur <= end; cur += 8) {
            if (IsValidFNamePoolCandidate(cur)) return reinterpret_cast<FNamePoolHeader*>(cur);
        }
    }
    return nullptr;
}

static inline uint32_t GetFNameCompIdx(const SDK::FName& name) {
    uint32_t compIdx = 0;
    std::memcpy(&compIdx, &name, sizeof(uint32_t));
    return compIdx;
}

static bool FNameEquals(const SDK::FName& name, const char* target, size_t targetLen) {
    if (!g_namePool) return false;

    const uint32_t compIdx = GetFNameCompIdx(name);
    const uint32_t blockIdx = compIdx >> 16;
    const uint32_t byteOffset = (compIdx & 0xFFFFu) * 2u;
    if (blockIdx >= 8192 || blockIdx > g_namePool->CurrentBlock) return false;

    const uint8_t* block = g_namePool->Blocks[blockIdx];
    if (!IsLikelyValidPtr(block)) return false;

    const uint8_t* entry = block + byteOffset;
    const uint16_t header = *reinterpret_cast<const uint16_t*>(entry);
    const bool isWide = (header & 1u) != 0;
    const uint16_t len = header >> 6;
    if (len != targetLen) return false;

    if (!isWide) return std::memcmp(entry + 2, target, targetLen) == 0;

    const auto* wideChars = reinterpret_cast<const wchar_t*>(entry + 2);
    for (size_t i = 0; i < targetLen; ++i) {
        if (static_cast<char>(wideChars[i] & 0xFF) != target[i]) return false;
    }
    return true;
}

static bool FNameStartsWith(const SDK::FName& name, const char* prefix, size_t prefixLen) {
    if (!g_namePool) return false;

    const uint32_t compIdx = GetFNameCompIdx(name);
    const uint32_t blockIdx = compIdx >> 16;
    const uint32_t byteOffset = (compIdx & 0xFFFFu) * 2u;
    if (blockIdx >= 8192 || blockIdx > g_namePool->CurrentBlock) return false;

    const uint8_t* block = g_namePool->Blocks[blockIdx];
    if (!IsLikelyValidPtr(block)) return false;

    const uint8_t* entry = block + byteOffset;
    const uint16_t header = *reinterpret_cast<const uint16_t*>(entry);
    const bool isWide = (header & 1u) != 0;
    const uint16_t len = header >> 6;
    if (len < prefixLen) return false;

    if (!isWide) return std::memcmp(entry + 2, prefix, prefixLen) == 0;

    const auto* wideChars = reinterpret_cast<const wchar_t*>(entry + 2);
    for (size_t i = 0; i < prefixLen; ++i) {
        if (static_cast<char>(wideChars[i] & 0xFF) != prefix[i]) return false;
    }
    return true;
}

static std::string ResolveFName(const SDK::FName& name) {
    if (!g_namePool) return {};
    const uint32_t compIdx = GetFNameCompIdx(name);

    const uint32_t blockIdx = compIdx >> 16;
    const uint32_t byteOffset = (compIdx & 0xFFFFu) * 2u;
    if (blockIdx >= 8192 || blockIdx > g_namePool->CurrentBlock) return {};

    const uint8_t* block = g_namePool->Blocks[blockIdx];
    if (!IsLikelyValidPtr(block)) return {};

    const uint8_t* entry = block + byteOffset;
    const uint16_t header = *reinterpret_cast<const uint16_t*>(entry);
    const bool isWide = (header & 1u) != 0;
    const uint16_t len = header >> 6;
    if (len == 0 || len > 1024) return {};

    if (!isWide) return std::string(reinterpret_cast<const char*>(entry + 2), len);

    std::string narrow;
    narrow.reserve(len);
    const auto* wideChars = reinterpret_cast<const wchar_t*>(entry + 2);
    for (uint16_t i = 0; i < len; ++i) narrow.push_back(static_cast<char>(wideChars[i] & 0xFF));
    return narrow;
}

static std::string GetObjName(const SDK::UObject* obj) {
    if (!obj) return {};
    if (g_namePool) return ResolveFName(obj->Name);
    if (g_gobjectsMatchedStatic) return obj->GetName();
    return {};
}

template <size_t N>
static bool ObjNameEquals(const SDK::UObject* obj, const char(&literal)[N]) {
    if (!obj) return false;
    if (g_namePool) return FNameEquals(obj->Name, literal, N - 1);
    if (g_gobjectsMatchedStatic) return obj->GetName() == literal;
    return false;
}

template <size_t N>
static bool ObjNameStartsWith(const SDK::UObject* obj, const char(&prefix)[N]) {
    if (!obj) return false;
    if (g_namePool) return FNameStartsWith(obj->Name, prefix, N - 1);
    if (g_gobjectsMatchedStatic) return obj->GetName().rfind(prefix, 0) == 0;
    return false;
}

static void InsertWidgetNameId(uint32_t compIdx, uint8_t tag) {
    if (compIdx == 0) return;
    uint32_t slot = (compIdx * 2654435761u) & 127u;
    while (g_widgetNameTable[slot].compIdx != 0 && g_widgetNameTable[slot].compIdx != compIdx) {
        slot = (slot + 1u) & 127u;
    }
    g_widgetNameTable[slot].compIdx = compIdx;
    g_widgetNameTable[slot].tag = tag;
}

static inline uint8_t LookupWidgetNameTag(uint32_t compIdx) {
    if (compIdx == 0) return WT_None;
    uint32_t slot = (compIdx * 2654435761u) & 127u;
    while (g_widgetNameTable[slot].compIdx != 0) {
        if (g_widgetNameTable[slot].compIdx == compIdx) return g_widgetNameTable[slot].tag;
        slot = (slot + 1u) & 127u;
    }
    return WT_None;
}

static void EnsureCachedNameIds() {
    if (g_nameIdsInitialized) return;
    if (!g_kismetStringLibCDO || !g_convStringToNameFunc || !oProcessEvent) return;

    auto resolveIdx = [](const wchar_t* s) -> uint32_t {
        struct ConvStringToNameParams {
            SDK::FString InString;
            SDK::FName ReturnValue;
        } params{};
        params.InString = SDK::FString(s);
        const auto origFlags = g_convStringToNameFunc->FunctionFlags;
        g_convStringToNameFunc->FunctionFlags |= 0x400;
        oProcessEvent(g_kismetStringLibCDO, g_convStringToNameFunc, &params);
        g_convStringToNameFunc->FunctionFlags = origFlags;
        return GetFNameCompIdx(params.ReturnValue);
        };

    g_constructNameIdx.store(resolveIdx(L"Construct"), std::memory_order_relaxed);
    g_destructNameIdx.store(resolveIdx(L"Destruct"), std::memory_order_relaxed);
    g_makuaiOnSetPlayerInfoNameIdx.store(resolveIdx(L"OnSetPlayerInformation"), std::memory_order_relaxed);
    g_playInAnimNameIdx.store(resolveIdx(L"PlayInAnimation"), std::memory_order_relaxed);
    g_playOnAnimNameIdx.store(resolveIdx(L"PlayOnAnimation"), std::memory_order_relaxed);
    g_playOffAnimNameIdx.store(resolveIdx(L"PlayOffAnimation"), std::memory_order_relaxed);
    g_playOutAnimNameIdx.store(resolveIdx(L"PlayOutAnimation"), std::memory_order_relaxed);
    g_replayInfoNameIdx.store(resolveIdx(L"WBP_UI_Replay_Info_C"), std::memory_order_relaxed);
    g_setZoneChainVisNameIdx.store(resolveIdx(L"SetZoneChainVisibility"), std::memory_order_relaxed);
    g_csSetPlayerInfoVisNameIdx.store(resolveIdx(L"SetPlayerInfoVisibility"), std::memory_order_relaxed);
    g_csShowSlotPanelNameIdx.store(resolveIdx(L"OnShowSlotPanelUMG"), std::memory_order_relaxed);
    g_csOnCharacterEntryNameIdx.store(resolveIdx(L"OnCharacterEntry"), std::memory_order_relaxed);
    g_csOnSelected1PNameIdx.store(resolveIdx(L"OnSelected1P"), std::memory_order_relaxed);
    g_csOnSelected2PNameIdx.store(resolveIdx(L"OnSelected2P"), std::memory_order_relaxed);
    g_csOnSelected1P2PNameIdx.store(resolveIdx(L"OnSelected1P2P"), std::memory_order_relaxed);
    g_csOnSelectedCPUNameIdx.store(resolveIdx(L"OnSelectedCPU"), std::memory_order_relaxed);

    g_akPostEventNameIdx.store(resolveIdx(L"PostEvent"), std::memory_order_relaxed);
    g_akPostAkEventNameIdx.store(resolveIdx(L"PostAkEvent"), std::memory_order_relaxed);
    g_akPostEventAsyncNameIdx.store(resolveIdx(L"PostEventAsync"), std::memory_order_relaxed);
    g_akPostAkEventAsyncNameIdx.store(resolveIdx(L"PostAkEventAsync"), std::memory_order_relaxed);
    g_akPostEventAtLocNameIdx.store(resolveIdx(L"PostEventAtLocation"), std::memory_order_relaxed);
    g_akPostAkEventWaitNameIdx.store(resolveIdx(L"PostAkEventAndWaitForEnd"), std::memory_order_relaxed);
    g_akPostAkEventWaitAsyncNameIdx.store(resolveIdx(L"PostAkEventAndWaitForEndAsync"), std::memory_order_relaxed);
    g_akPostEventByNameIdx.store(resolveIdx(L"PostEventByName"), std::memory_order_relaxed);
    g_akPostEventAtLocByNameIdx.store(resolveIdx(L"PostEventAtLocationByName"), std::memory_order_relaxed);

    std::memset(g_gameMsgAudioTable, 0, sizeof(g_gameMsgAudioTable));
    InsertGameMsgAudioId(resolveIdx(L"Play_Round1"));
    InsertGameMsgAudioId(resolveIdx(L"Play_Round2"));
    InsertGameMsgAudioId(resolveIdx(L"Play_Round3"));
    InsertGameMsgAudioId(resolveIdx(L"Play_Round4"));
    InsertGameMsgAudioId(resolveIdx(L"Play_Round5"));
    InsertGameMsgAudioId(resolveIdx(L"Play_Round6"));
    InsertGameMsgAudioId(resolveIdx(L"Play_Round7"));
    InsertGameMsgAudioId(resolveIdx(L"Play_Round8"));
    InsertGameMsgAudioId(resolveIdx(L"Play_Round9"));
    InsertGameMsgAudioId(resolveIdx(L"Play_FinalRound"));
    InsertGameMsgAudioId(resolveIdx(L"Play_Fight"));
    InsertGameMsgAudioId(resolveIdx(L"Play_KO"));
    InsertGameMsgAudioId(resolveIdx(L"Play_DoubleKO"));
    InsertGameMsgAudioId(resolveIdx(L"Play_Great"));
    InsertGameMsgAudioId(resolveIdx(L"Play_Perfect"));
    InsertGameMsgAudioId(resolveIdx(L"Play_TimeUp"));
    InsertGameMsgAudioId(resolveIdx(L"Play_Draw"));
    InsertGameMsgAudioId(resolveIdx(L"Play_YouWin"));
    InsertGameMsgAudioId(resolveIdx(L"Play_Win"));
    InsertGameMsgAudioId(resolveIdx(L"Play_Wins"));
    InsertGameMsgAudioId(resolveIdx(L"Play_YouLose"));
    InsertGameMsgAudioId(resolveIdx(L"Play_Lose"));
    InsertGameMsgAudioId(resolveIdx(L"Play_Loses"));

    std::memset(g_widgetNameTable, 0, sizeof(g_widgetNameTable));
    InsertWidgetNameId(resolveIdx(L"Rep_T_UI_HUD_CH_ICON_L"), WT_CharIconL);
    InsertWidgetNameId(resolveIdx(L"Rep_T_UI_HUD_CH_ICON_R"), WT_CharIconR);
    InsertWidgetNameId(resolveIdx(L"Rep_T_UI_HUD_Character_Name_L"), WT_Name1L);
    InsertWidgetNameId(resolveIdx(L"Rep_T_UI_HUD_Character_Name_L2"), WT_Name2L);
    InsertWidgetNameId(resolveIdx(L"Rep_T_UI_HUD_Character_Name_R"), WT_Name1R);
    InsertWidgetNameId(resolveIdx(L"Rep_T_UI_HUD_Character_Name_R2"), WT_Name2R);
    InsertWidgetNameId(resolveIdx(L"CH_Name_Plate2_L"), WT_NamePlate2L);
    InsertWidgetNameId(resolveIdx(L"CH_Name_Plate2_R"), WT_NamePlate2R);
    InsertWidgetNameId(resolveIdx(L"TB_CH_Name_L"), WT_TbChNameL);
    InsertWidgetNameId(resolveIdx(L"TB_CH_Name_R"), WT_TbChNameR);
    InsertWidgetNameId(resolveIdx(L"OnlineID_Base_L"), WT_OnlineBaseL);
    InsertWidgetNameId(resolveIdx(L"OnlineID_Base_R"), WT_OnlineBaseR);
    InsertWidgetNameId(resolveIdx(L"TB_OnlIneID_L2"), WT_OnlineIdTextL);
    InsertWidgetNameId(resolveIdx(L"TB_OnlIneID_R2"), WT_OnlineIdTextR);
    InsertWidgetNameId(resolveIdx(L"Rep_T_UI_Makuai_Character_L"), WT_MakuaiPanelL);
    InsertWidgetNameId(resolveIdx(L"Rep_T_UI_Makuai_Character_R"), WT_MakuaiPanelR);
    InsertWidgetNameId(resolveIdx(L"Rep_T_UI_Makuai_Character_Name_L"), WT_MakuaiNameL);
    InsertWidgetNameId(resolveIdx(L"Rep_T_UI_Makuai_Character_Name_R"), WT_MakuaiNameR);

    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_L2"), WT_HeatChainL);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_L2_1"), WT_HeatChainL);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_L2_anim"), WT_HeatChainL);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_L2_anim_1"), WT_HeatChainL);
    InsertWidgetNameId(resolveIdx(L"CanvasChainDust_L"), WT_HeatChainL);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_chain_L1"), WT_HeatChainL);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_chain_L1front"), WT_HeatChainL);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_chain_L1_1"), WT_HeatChainL);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_chain_L2_1"), WT_HeatChainL);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_chain_L3_1"), WT_HeatChainL);

    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_R2"), WT_HeatChainR);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_R2_1"), WT_HeatChainR);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_R2_anim"), WT_HeatChainR);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_R2_anim_1"), WT_HeatChainR);
    InsertWidgetNameId(resolveIdx(L"CanvasChainDust_R"), WT_HeatChainR);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_chain_R1"), WT_HeatChainR);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_chain_R1front"), WT_HeatChainR);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_chain_R1_1"), WT_HeatChainR);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_chain_R2_1"), WT_HeatChainR);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_chain_R3_1"), WT_HeatChainR);

    InsertWidgetNameId(resolveIdx(L"Border_Info_L"), WT_CSInfoL);
    InsertWidgetNameId(resolveIdx(L"Border_Info_R"), WT_CSInfoR);
    InsertWidgetNameId(resolveIdx(L"GridPanel_Face"), WT_CSRoster);
    InsertWidgetNameId(resolveIdx(L"GridPanel_Frame"), WT_CSRoster);
    InsertWidgetNameId(resolveIdx(L"GridPanel_Red"), WT_CSRoster);
    InsertWidgetNameId(resolveIdx(L"SyncImage"), WT_CSRoster);
    InsertWidgetNameId(resolveIdx(L"Canvas_L"), WT_CSPresetL);
    InsertWidgetNameId(resolveIdx(L"WBP_UI_CharSelect_SlotCUS_3lineL"), WT_CSPresetL);
    InsertWidgetNameId(resolveIdx(L"Canvas_R"), WT_CSPresetR);
    InsertWidgetNameId(resolveIdx(L"WBP_UI_CharSelect_SlotCUS_3lineR"), WT_CSPresetR);

    g_nameIdsInitialized = true;
}

static inline bool IsSetZoneChainVisFunc(const SDK::UFunction* fn) {
    if (!fn) return false;
    const uint32_t cached = g_setZoneChainVisNameIdx.load(std::memory_order_relaxed);
    return cached != 0 && GetFNameCompIdx(fn->Name) == cached;
}

static inline bool IsCharSelectSetPlayerInfoVisFunc(const SDK::UFunction* fn) {
    if (!fn) return false;
    const uint32_t cached = g_csSetPlayerInfoVisNameIdx.load(std::memory_order_relaxed);
    return cached != 0 && GetFNameCompIdx(fn->Name) == cached;
}

static inline bool IsCharSelectShowSlotPanelFunc(const SDK::UFunction* fn) {
    if (!fn) return false;
    const uint32_t cached = g_csShowSlotPanelNameIdx.load(std::memory_order_relaxed);
    return cached != 0 && GetFNameCompIdx(fn->Name) == cached;
}

static inline bool IsCharSelectAudioTriggerFunc(const SDK::UFunction* fn) {
    if (!fn) return false;
    const uint32_t idx = GetFNameCompIdx(fn->Name);
    if (idx == 0) return false;
    return idx == g_csOnCharacterEntryNameIdx.load(std::memory_order_relaxed) ||
        idx == g_csOnSelected1PNameIdx.load(std::memory_order_relaxed) ||
        idx == g_csOnSelected2PNameIdx.load(std::memory_order_relaxed) ||
        idx == g_csOnSelected1P2PNameIdx.load(std::memory_order_relaxed) ||
        idx == g_csOnSelectedCPUNameIdx.load(std::memory_order_relaxed);
}

static inline uint8_t ClassifyAkPostFunc(const SDK::UFunction* fn) {
    if (!fn) return AKP_None;
    const uint32_t idx = GetFNameCompIdx(fn->Name);
    if (idx == 0) return AKP_None;

    if (idx == g_akPostEventNameIdx.load(std::memory_order_relaxed) ||
        idx == g_akPostAkEventNameIdx.load(std::memory_order_relaxed) ||
        idx == g_akPostEventAtLocNameIdx.load(std::memory_order_relaxed) ||
        idx == g_akPostAkEventWaitNameIdx.load(std::memory_order_relaxed) ||
        idx == g_akPostAkEventWaitAsyncNameIdx.load(std::memory_order_relaxed)) {
        return AKP_EventAt0x00;
    }
    if (idx == g_akPostEventAsyncNameIdx.load(std::memory_order_relaxed) ||
        idx == g_akPostAkEventAsyncNameIdx.load(std::memory_order_relaxed)) {
        return AKP_EventAt0x08;
    }
    if (idx == g_akPostEventByNameIdx.load(std::memory_order_relaxed) ||
        idx == g_akPostEventAtLocByNameIdx.load(std::memory_order_relaxed)) {
        return AKP_EventNameAt0x00;
    }
    return AKP_None;
}

static bool IsGameMsgAudioEventObj(const SDK::UObject* evObj);
static bool IsCharSelectAnnouncerEventObj(const SDK::UObject* evObj);

static bool ShouldBlockGameMessageAudioCall(const SDK::UFunction* fn, void* params) {
    if (!params || !IsLikelyValidPtr(params)) return false;
    const uint8_t kind = ClassifyAkPostFunc(fn);
    if (kind == AKP_None) return false;

    if (kind == AKP_EventAt0x00 || kind == AKP_EventAt0x08) {
        if (!g_akAudioEventClass) return false;
        const size_t offset = (kind == AKP_EventAt0x08) ? sizeof(void*) : 0;
        SDK::UObject* evObj = *reinterpret_cast<SDK::UObject* const*>(
            reinterpret_cast<const uint8_t*>(params) + offset
            );
        if (!IsLikelyValidPtr(evObj) || !IsLikelyValidPtr(evObj->Class) || evObj->IsDefaultObject()) {
            return false;
        }
        if (!evObj->IsA(g_akAudioEventClass)) return false;
        return IsGameMsgAudioEventObj(evObj);
    }

    if (kind == AKP_EventNameAt0x00) {
        struct RawFString { const wchar_t* Data; int32_t Num; int32_t Max; } raw{};
        std::memcpy(&raw, params, sizeof(RawFString));
        if (!IsLikelyValidPtr(raw.Data) || raw.Num <= 1 || raw.Num > 256) return false;
        int wlen = raw.Num;
        while (wlen > 0 && raw.Data[wlen - 1] == L'\0') --wlen;
        if (wlen <= 0) return false;

        std::string narrow;
        narrow.reserve(static_cast<size_t>(wlen));
        for (int i = 0; i < wlen; ++i) narrow.push_back(static_cast<char>(raw.Data[i] & 0xFF));
        return IsGameMsgAudioNameStr(narrow);
    }

    return false;
}

static bool ShouldBlockCharSelectAudioCall(const SDK::UFunction* fn, void* params) {
    if (!params || !IsLikelyValidPtr(params)) return false;
    const uint8_t kind = ClassifyAkPostFunc(fn);
    if (kind == AKP_None) return false;

    if (kind == AKP_EventAt0x00 || kind == AKP_EventAt0x08) {
        if (!g_akAudioEventClass) return false;
        const size_t offset = (kind == AKP_EventAt0x08) ? sizeof(void*) : 0;
        SDK::UObject* evObj = *reinterpret_cast<SDK::UObject* const*>(
            reinterpret_cast<const uint8_t*>(params) + offset
            );
        if (!IsLikelyValidPtr(evObj) || !IsLikelyValidPtr(evObj->Class) || evObj->IsDefaultObject()) {
            return false;
        }
        if (!evObj->IsA(g_akAudioEventClass)) return false;
        return IsCharSelectAnnouncerEventObj(evObj);
    }

    if (kind == AKP_EventNameAt0x00) {
        struct RawFString { const wchar_t* Data; int32_t Num; int32_t Max; } raw{};
        std::memcpy(&raw, params, sizeof(RawFString));
        if (!IsLikelyValidPtr(raw.Data) || raw.Num <= 1 || raw.Num > 256) return false;
        int wlen = raw.Num;
        while (wlen > 0 && raw.Data[wlen - 1] == L'\0') --wlen;
        if (wlen <= 0) return false;

        std::string narrow;
        narrow.reserve(static_cast<size_t>(wlen));
        for (int i = 0; i < wlen; ++i) narrow.push_back(static_cast<char>(raw.Data[i] & 0xFF));
        return IsCharSelectAnnouncerNameStr(narrow);
    }

    return false;
}

static inline bool IsConstructFunc(const SDK::UFunction* fn) {
    if (!fn) return false;
    const uint32_t cached = g_constructNameIdx.load(std::memory_order_relaxed);
    return cached != 0 && GetFNameCompIdx(fn->Name) == cached;
}

static inline bool IsDestructFunc(const SDK::UFunction* fn) {
    if (!fn) return false;
    const uint32_t cached = g_destructNameIdx.load(std::memory_order_relaxed);
    return cached != 0 && GetFNameCompIdx(fn->Name) == cached;
}

static inline bool IsMakuaiOnSetPlayerInfoFunc(const SDK::UFunction* fn) {
    if (!fn) return false;
    const uint32_t cached = g_makuaiOnSetPlayerInfoNameIdx.load(std::memory_order_relaxed);
    return cached != 0 && GetFNameCompIdx(fn->Name) == cached;
}

static inline bool IsReplayInfoClass(const SDK::UClass* cls) {
    if (!cls) return false;
    const uint32_t idx = GetFNameCompIdx(cls->Name);
    const uint32_t cached = g_replayInfoNameIdx.load(std::memory_order_relaxed);
    if (cached != 0) return idx == cached;

    if (ObjNameEquals(cls, "WBP_UI_Replay_Info_C")) {
        if (idx != 0) g_replayInfoNameIdx.store(idx, std::memory_order_relaxed);
        return true;
    }
    return false;
}

static inline bool IsReplayInfoAnimFunc(const SDK::UFunction* fn) {
    if (!fn) return false;
    const uint32_t idx = GetFNameCompIdx(fn->Name);
    if (idx == 0) return false;
    return idx == g_playInAnimNameIdx.load(std::memory_order_relaxed) ||
        idx == g_playOnAnimNameIdx.load(std::memory_order_relaxed) ||
        idx == g_playOffAnimNameIdx.load(std::memory_order_relaxed) ||
        idx == g_playOutAnimNameIdx.load(std::memory_order_relaxed);
}

static bool HasMissingRuntimeRefs() {
    return !g_widgetClass || !g_userWidgetClass || !g_imageClass || !g_matInstDynamicClass ||
        !g_makuaiClass || !g_textBlockClass || !g_akAudioEventClass ||
        !g_kismetStringLibCDO || !g_kismetTextLibCDO ||
        !g_getVisibilityFunc || !g_setVisibilityFunc || !g_setRenderOpacityFunc ||
        !g_stopAllAnimationsFunc || !g_k2GetTexParamFunc || !g_convStringToNameFunc ||
        !g_textBlockGetTextFunc || !g_convTextToStringFunc ||
        !g_akLoadDataFunc || !g_akUnloadDataFunc;
}

static void RefreshMissingRuntimeRefs() {
    if (!g_gobjects || !HasMissingRuntimeRefs()) return;

    const int32_t total = g_gobjects->Num();
    for (int32_t i = 0; i < total; ++i) {
        SDK::UObject* obj = g_gobjects->GetByIndex(i);
        if (!IsLikelyValidPtr(obj) || !IsLikelyValidPtr(obj->Class)) continue;

        if (ObjNameEquals(obj->Class, "Class")) {
            if (!g_widgetClass && ObjNameEquals(obj, "Widget")) g_widgetClass = static_cast<SDK::UClass*>(obj);
            else if (!g_userWidgetClass && ObjNameEquals(obj, "UserWidget")) g_userWidgetClass = static_cast<SDK::UClass*>(obj);
            else if (!g_imageClass && ObjNameEquals(obj, "Image")) g_imageClass = static_cast<SDK::UClass*>(obj);
            else if (!g_matInstDynamicClass && ObjNameEquals(obj, "MaterialInstanceDynamic")) g_matInstDynamicClass = static_cast<SDK::UClass*>(obj);
            else if (!g_makuaiClass && ObjNameEquals(obj, "PolarisUMGMakuai")) g_makuaiClass = static_cast<SDK::UClass*>(obj);
            else if (!g_textBlockClass && ObjNameEquals(obj, "TextBlock")) g_textBlockClass = static_cast<SDK::UClass*>(obj);
            else if (!g_akAudioEventClass && ObjNameEquals(obj, "AkAudioEvent")) {
                g_akAudioEventClass = static_cast<SDK::UClass*>(obj);
            }
        }
        else if (IsLikelyValidPtr(obj->Outer) && ObjNameEquals(obj->Class, "Function")) {
            if (!g_getVisibilityFunc && ObjNameEquals(obj, "GetVisibility") && ObjNameEquals(obj->Outer, "Widget")) {
                g_getVisibilityFunc = static_cast<SDK::UFunction*>(obj);
            }
            else if (!g_setVisibilityFunc && ObjNameEquals(obj, "SetVisibility") && ObjNameEquals(obj->Outer, "Widget")) {
                g_setVisibilityFunc = static_cast<SDK::UFunction*>(obj);
            }
            else if (!g_setRenderOpacityFunc && ObjNameEquals(obj, "SetRenderOpacity") && ObjNameEquals(obj->Outer, "Widget")) {
                g_setRenderOpacityFunc = static_cast<SDK::UFunction*>(obj);
            }
            else if (!g_stopAllAnimationsFunc && ObjNameEquals(obj, "StopAllAnimations") && ObjNameEquals(obj->Outer, "UserWidget")) {
                g_stopAllAnimationsFunc = static_cast<SDK::UFunction*>(obj);
            }
            else if (!g_k2GetTexParamFunc && ObjNameEquals(obj, "K2_GetTextureParameterValue") &&
                (ObjNameEquals(obj->Outer, "MaterialInstanceDynamic") || ObjNameEquals(obj->Outer, "MaterialInstance"))) {
                g_k2GetTexParamFunc = static_cast<SDK::UFunction*>(obj);
            }
            else if (!g_convStringToNameFunc && ObjNameEquals(obj, "Conv_StringToName") && ObjNameEquals(obj->Outer, "KismetStringLibrary")) {
                g_convStringToNameFunc = static_cast<SDK::UFunction*>(obj);
            }
            else if (!g_textBlockGetTextFunc && ObjNameEquals(obj, "GetText") && ObjNameEquals(obj->Outer, "TextBlock")) {
                g_textBlockGetTextFunc = static_cast<SDK::UFunction*>(obj);
            }
            else if (!g_convTextToStringFunc && ObjNameEquals(obj, "Conv_TextToString") && ObjNameEquals(obj->Outer, "KismetTextLibrary")) {
                g_convTextToStringFunc = static_cast<SDK::UFunction*>(obj);
            }
            else if (!g_akLoadDataFunc && ObjNameEquals(obj, "LoadData") && ObjNameEquals(obj->Outer, "AkAudioType")) {
                g_akLoadDataFunc = static_cast<SDK::UFunction*>(obj);
            }
            else if (!g_akUnloadDataFunc && ObjNameEquals(obj, "UnloadData") && ObjNameEquals(obj->Outer, "AkAudioType")) {
                g_akUnloadDataFunc = static_cast<SDK::UFunction*>(obj);
            }
        }
        else if (obj->IsDefaultObject()) {
            if (!g_kismetStringLibCDO && ObjNameEquals(obj->Class, "KismetStringLibrary")) {
                g_kismetStringLibCDO = obj;
            }
            else if (!g_kismetTextLibCDO && ObjNameEquals(obj->Class, "KismetTextLibrary")) {
                g_kismetTextLibCDO = obj;
            }
        }
    }
}

static bool ResolveUnrealRuntime(void** outProcessEventAddr) {
    if (!g_gobjects) g_gobjects = FindGObjects();
    if (!g_gobjects) {
        std::snprintf(g_resolverStatus, sizeof(g_resolverStatus), "Failed: GObjects not found");
        return false;
    }

    if (!g_namePool) g_namePool = FindFNamePool();
    if (!g_namePool && !g_gobjectsMatchedStatic) {
        std::snprintf(g_resolverStatus, sizeof(g_resolverStatus), "Failed: FNamePool not found");
        return false;
    }

    g_widgetClass = nullptr;
    g_userWidgetClass = nullptr;
    g_imageClass = nullptr;
    g_matInstDynamicClass = nullptr;
    g_makuaiClass = nullptr;
    g_textBlockClass = nullptr;
    g_akAudioEventClass = nullptr;
    g_kismetStringLibCDO = nullptr;
    g_kismetTextLibCDO = nullptr;
    g_getVisibilityFunc = nullptr;
    g_setVisibilityFunc = nullptr;
    g_setRenderOpacityFunc = nullptr;
    g_stopAllAnimationsFunc = nullptr;
    g_k2GetTexParamFunc = nullptr;
    g_convStringToNameFunc = nullptr;
    g_textBlockGetTextFunc = nullptr;
    g_convTextToStringFunc = nullptr;
    g_akLoadDataFunc = nullptr;
    g_akUnloadDataFunc = nullptr;

    RefreshMissingRuntimeRefs();

    if (!g_widgetClass || !g_setVisibilityFunc || !g_setRenderOpacityFunc) {
        std::snprintf(g_resolverStatus, sizeof(g_resolverStatus), "Failed: Core UMG classes/functions not found");
        return false;
    }

    void** vtable = *reinterpret_cast<void***>(g_widgetClass);
    if (!IsReadableMemory(vtable, (static_cast<size_t>(SDK::Offsets::ProcessEventIdx) + 1) * sizeof(void*))) {
        std::snprintf(g_resolverStatus, sizeof(g_resolverStatus), "Failed: ProcessEvent vtable invalid");
        return false;
    }

    *outProcessEventAddr = vtable[SDK::Offsets::ProcessEventIdx];
    return true;
}

static bool TryResolveUnrealRuntimeSEH(void** outProcessEventAddr) {
    __try {
        return ResolveUnrealRuntime(outProcessEventAddr);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ------------------------- Shared ProcessEvent Bus -------------------------

static constexpr wchar_t kPeBusPropName[] = L"TK8_ASI_PE_BUS_V1";
static constexpr uint32_t kPeBusMagic = 0x544B3850u; // 'TK8P'
static constexpr uint32_t kPeBusVersion = 1u;

using SharedPeCallbackFn = bool(__fastcall*)(SDK::UObject*, SDK::UFunction*, void*, ProcessEventFn);

struct SharedProcessEventBus {
    uint32_t magic;
    uint32_t version;
    ProcessEventFn originalProcessEvent;
    volatile LONG callbackCount;
    SharedPeCallbackFn callbacks[32];
};

static SharedProcessEventBus* g_peBus = nullptr;

static void __fastcall SharedProcessEventDispatch(SDK::UObject* obj, SDK::UFunction* fn, void* params) {
    SharedProcessEventBus* bus = g_peBus;
    if (!bus || !bus->originalProcessEvent) return;

    const LONG count = InterlockedCompareExchange(&bus->callbackCount, 0, 0);
    for (LONG i = 0; i < count && i < 32; ++i) {
        SharedPeCallbackFn cb = bus->callbacks[i];
        if (cb && cb(obj, fn, params, bus->originalProcessEvent)) {
            return;
        }
    }
    bus->originalProcessEvent(obj, fn, params);
}

static bool AttachToSharedProcessEventBus(
    HWND hwnd,
    void* peAddr,
    HANDLE hInitMutex,
    SharedPeCallbackFn cb,
    bool* outIsHost,
    MH_STATUS* outStatus
) {
    if (!hwnd || !peAddr || !cb) return false;
    if (hInitMutex) WaitForSingleObject(hInitMutex, INFINITE);

    bool ok = false;
    bool isHost = false;
    MH_STATUS st = MH_OK;

    auto* bus = reinterpret_cast<SharedProcessEventBus*>(GetPropW(hwnd, kPeBusPropName));
    if (!bus || bus->magic != kPeBusMagic || bus->version != kPeBusVersion) {
        bus = static_cast<SharedProcessEventBus*>(
            HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(SharedProcessEventBus))
            );
        if (bus) {
            bus->magic = kPeBusMagic;
            bus->version = kPeBusVersion;
            g_peBus = bus;

            st = MH_CreateHook(peAddr, &SharedProcessEventDispatch,
                reinterpret_cast<void**>(&bus->originalProcessEvent));
            if (st == MH_OK) {
                st = MH_EnableHook(peAddr);
            }

            if (st == MH_OK) {
                SetPropW(hwnd, kPeBusPropName, reinterpret_cast<HANDLE>(bus));
                isHost = true;
                ok = true;
            }
            else {
                g_peBus = nullptr;
                HeapFree(GetProcessHeap(), 0, bus);
                bus = nullptr;
            }
        }
    }
    else {
        g_peBus = bus;
        ok = true;
    }

    if (ok && bus) {
        oProcessEvent = bus->originalProcessEvent;
        const LONG count = bus->callbackCount;
        bool alreadyRegistered = false;
        for (LONG i = 0; i < count && i < 32; ++i) {
            if (bus->callbacks[i] == cb) {
                alreadyRegistered = true;
                break;
            }
        }
        if (!alreadyRegistered) {
            if (count >= 0 && count < 32) {
                bus->callbacks[count] = cb;
                MemoryBarrier();
                InterlockedIncrement(&bus->callbackCount);
            }
            else {
                ok = false;
            }
        }
    }

    if (hInitMutex) ReleaseMutex(hInitMutex);
    if (outIsHost) *outIsHost = isHost;
    if (outStatus) *outStatus = st;
    return ok;
}

static bool FindGameWindowAndThread(HWND* outHwnd, DWORD* outTid) {
    struct FindData { DWORD pid; HWND hwnd; DWORD tid; } data{ GetCurrentProcessId(), nullptr, 0 };
    EnumWindows([](HWND hwnd, LPARAM lParam) -> BOOL {
        auto* d = reinterpret_cast<FindData*>(lParam);
        DWORD pid = 0;
        DWORD tid = GetWindowThreadProcessId(hwnd, &pid);
        if (pid == d->pid) {
            char cls[64]{};
            if (GetClassNameA(hwnd, cls, sizeof(cls)) > 0 && std::strcmp(cls, "UnrealWindow") == 0) {
                d->hwnd = hwnd;
                d->tid = tid;
                return FALSE;
            }
        }
        return TRUE;
        }, reinterpret_cast<LPARAM>(&data));
    if (data.hwnd && data.tid != 0) {
        *outHwnd = data.hwnd;
        *outTid = data.tid;
        return true;
    }
    return false;
}

// ------------------------- Fast UE5 Widget, Texture & Side Helpers -------------------------

struct CachedObjRef {
    SDK::UObject* ptr = nullptr;
    int32_t index = -1;

    void Clear() { ptr = nullptr; index = -1; }
    bool IsSet() const { return ptr != nullptr && index >= 0; }
};

static inline CachedObjRef MakeCachedObjRef(SDK::UObject* obj) {
    CachedObjRef ref{};
    if (!IsLikelyValidPtr(obj)) return ref;
    ref.ptr = obj;
    ref.index = obj->Index;
    return ref;
}

static inline bool IsCachedRefLive(const CachedObjRef& ref) {
    if (!ref.ptr || ref.index < 0 || !g_gobjects) return false;
    if (ref.index >= g_gobjects->Num()) return false;
    return g_gobjects->GetByIndex(ref.index) == ref.ptr;
}

static bool IsArchetypeOrCDOFast(const SDK::UObject* obj) {
    const SDK::UObject* cur = obj;
    for (int d = 0; d < 8 && cur; ++d) {
        if (!IsLikelyValidPtr(cur)) return true;
        if (cur->IsDefaultObject()) return true;
        cur = cur->Outer;
    }
    return false;
}

enum ScreenClassTag : uint8_t {
    SC_Other = 0,
    SC_HudPlayer,
    SC_HudRoot,
    SC_ReplayInfo,
    SC_GuideButton,
    SC_GameMessage,
    SC_Makuai,
    SC_CharSelect,
    SC_CharSelectSlotCus
};

struct ClassInfoSlot {
    SDK::UClass* cls = nullptr;
    uint8_t scTag = SC_Other;
    uint8_t flags = 0; // bit 0: isWidget, bit 1: isImage, bit 2: isAkAudioEvent
};

static ClassInfoSlot g_classInfoCache[1024]{};
static int32_t g_lastGObjectsTotal = 0;

static inline const ClassInfoSlot& GetClassInfoFast(SDK::UObject* obj) {
    SDK::UClass* cls = obj->Class;
    const uint32_t slot = static_cast<uint32_t>((reinterpret_cast<uintptr_t>(cls) * 11400714819323198485ull) >> 54);
    ClassInfoSlot& entry = g_classInfoCache[slot];
    if (entry.cls == cls) {
        return entry;
    }

    uint8_t scTag = SC_Other;
    if (ObjNameStartsWith(cls, "WBP_UI_")) {
        if (ObjNameStartsWith(cls, "WBP_UI_HUD_Player")) scTag = SC_HudPlayer;
        else if (ObjNameEquals(cls, "WBP_UI_HUD_S2_C") || ObjNameEquals(cls, "WBP_UI_HUD_C")) scTag = SC_HudRoot;
        else if (ObjNameEquals(cls, "WBP_UI_Replay_Info_C")) scTag = SC_ReplayInfo;
        else if (ObjNameEquals(cls, "WBP_UI_Guide_Button_C")) scTag = SC_GuideButton;
        else if (ObjNameEquals(cls, "WBP_UI_GameMessage_C")) scTag = SC_GameMessage;
        else if (ObjNameEquals(cls, "WBP_UI_CharSelect_C")) scTag = SC_CharSelect;
        else if (ObjNameEquals(cls, "WBP_UI_CharSelect_SlotCUS_C")) scTag = SC_CharSelectSlotCus;
        else if (g_makuaiClass && obj->IsA(g_makuaiClass)) scTag = SC_Makuai;
    }
    else if (g_makuaiClass && obj->IsA(g_makuaiClass)) {
        scTag = SC_Makuai;
    }

    uint8_t flags = 0;
    if (g_widgetClass && obj->IsA(g_widgetClass)) {
        flags |= 1u;
        if (g_imageClass && obj->IsA(g_imageClass)) {
            flags |= 2u;
        }
    }
    else if (g_akAudioEventClass && obj->IsA(g_akAudioEventClass)) {
        flags |= 4u;
    }

    entry.cls = cls;
    entry.scTag = scTag;
    entry.flags = flags;
    return entry;
}

static inline bool IsWidgetFast(SDK::UObject* obj) {
    return obj && obj->Class && (GetClassInfoFast(obj).flags & 1u) != 0;
}

static inline bool IsImageFast(SDK::UObject* obj) {
    return obj && obj->Class && (GetClassInfoFast(obj).flags & 2u) != 0;
}

static inline uint8_t ClassifyScreenClass(SDK::UObject* obj) {
    return (obj && obj->Class) ? GetClassInfoFast(obj).scTag : SC_Other;
}

static SDK::UObject* FindBattleHudAncestorFast(const SDK::UObject* obj) {
    if (!obj) return nullptr;
    SDK::UObject* cur = obj->Outer;
    for (int d = 0; d < 12 && IsLikelyValidPtr(cur); ++d) {
        if (IsLikelyValidPtr(cur->Class) && !cur->IsDefaultObject() &&
            ObjNameStartsWith(cur->Class, "WBP_UI_HUD")) {
            return cur;
        }
        cur = cur->Outer;
    }
    return nullptr;
}

static SDK::UObject* FindMakuaiAncestorFast(const SDK::UObject* obj) {
    if (!obj || !g_makuaiClass) return nullptr;
    SDK::UObject* cur = obj->Outer;
    for (int d = 0; d < 12 && IsLikelyValidPtr(cur); ++d) {
        if (IsLikelyValidPtr(cur->Class) && !cur->IsDefaultObject() &&
            ClassifyScreenClass(cur) == SC_Makuai) {
            return cur;
        }
        cur = cur->Outer;
    }
    return nullptr;
}

static uint8_t FindCharSelectAncestorTagFast(const SDK::UObject* obj) {
    if (!obj) return SC_Other;
    SDK::UObject* cur = obj->Outer;
    for (int d = 0; d < 12 && IsLikelyValidPtr(cur); ++d) {
        if (IsLikelyValidPtr(cur->Class) && !cur->IsDefaultObject()) {
            const uint8_t sc = ClassifyScreenClass(cur);
            if (sc == SC_CharSelect || sc == SC_CharSelectSlotCus) {
                return sc;
            }
        }
        cur = cur->Outer;
    }
    return SC_Other;
}

static void CallNativeStatic(SDK::UObject* cdo, SDK::UFunction* fn, void* params) {
    if (!cdo || !fn || !oProcessEvent) return;
    const auto origFlags = fn->FunctionFlags;
    fn->FunctionFlags |= 0x400; // FUNC_Native
    oProcessEvent(cdo, fn, params);
    fn->FunctionFlags = origFlags;
}

static std::string ReadTextBlockUtf8(SDK::UObject* textBlock) {
    if (!IsLikelyValidPtr(textBlock) || !g_textBlockClass || !g_textBlockGetTextFunc ||
        !g_kismetTextLibCDO || !g_convTextToStringFunc || !oProcessEvent) {
        return {};
    }
    if (!IsLikelyValidPtr(textBlock->Class) || textBlock->IsDefaultObject() || !textBlock->IsA(g_textBlockClass)) {
        return {};
    }

    struct GetTextParams { SDK::FText ReturnValue; } getParams{};
    const auto origFlags = g_textBlockGetTextFunc->FunctionFlags;
    g_textBlockGetTextFunc->FunctionFlags |= 0x400;
    oProcessEvent(textBlock, g_textBlockGetTextFunc, &getParams);
    g_textBlockGetTextFunc->FunctionFlags = origFlags;

    struct ConvTextToStringParams { SDK::FText InText; SDK::FString ReturnValue; } convParams{};
    convParams.InText = getParams.ReturnValue;
    CallNativeStatic(g_kismetTextLibCDO, g_convTextToStringFunc, &convParams);

    struct RawFString { const wchar_t* Data; int32_t Num; int32_t Max; } raw{};
    std::memcpy(&raw, &convParams.ReturnValue, sizeof(RawFString));
    if (!IsLikelyValidPtr(raw.Data) || raw.Num <= 1 || raw.Num > 512) return {};
    int wlen = raw.Num;
    while (wlen > 0 && raw.Data[wlen - 1] == L'\0') --wlen;
    if (wlen <= 0) return {};

    const int needed = WideCharToMultiByte(CP_UTF8, 0, raw.Data, wlen, nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, raw.Data, wlen, out.data(), needed, nullptr, nullptr);
    size_t start = 0;
    while (start < out.size() && std::isspace(static_cast<unsigned char>(out[start]))) ++start;
    size_t end = out.size();
    while (end > start && std::isspace(static_cast<unsigned char>(out[end - 1]))) --end;
    return out.substr(start, end - start);
}

static bool EnsureMainTextureFName() {
    if (g_mainTexFNameCached) return true;
    if (!g_kismetStringLibCDO || !g_convStringToNameFunc || !oProcessEvent) return false;

    struct ConvStringToNameParams {
        SDK::FString InString;
        SDK::FName ReturnValue;
    } params{};
    params.InString = SDK::FString(L"MainTexture");

    CallNativeStatic(g_kismetStringLibCDO, g_convStringToNameFunc, &params);

    g_mainTexFName = params.ReturnValue;
    g_mainTexFNameCached = true;
    return true;
}

static SDK::UObject* GetTextureFromImageWidget(SDK::UObject* imgObj) {
    if (!IsLikelyValidPtr(imgObj) || !g_imageClass) return nullptr;
    if (!IsLikelyValidPtr(imgObj->Class) || imgObj->IsDefaultObject() || !IsImageFast(imgObj)) return nullptr;

    auto* img = static_cast<SDK::UImage*>(imgObj);
    SDK::UObject* resObj = img->Brush.ResourceObject;
    if (!IsLikelyValidPtr(resObj)) return nullptr;

    if (g_matInstDynamicClass && IsLikelyValidPtr(resObj->Class) &&
        resObj->IsA(g_matInstDynamicClass) && g_k2GetTexParamFunc && oProcessEvent && EnsureMainTextureFName()) {
        struct K2GetTexParamParams {
            SDK::FName ParameterName;
            SDK::UObject* ReturnValue;
        } params{};
        params.ParameterName = g_mainTexFName;

        const auto origFlags = g_k2GetTexParamFunc->FunctionFlags;
        g_k2GetTexParamFunc->FunctionFlags |= 0x400;
        oProcessEvent(resObj, g_k2GetTexParamFunc, &params);
        g_k2GetTexParamFunc->FunctionFlags = origFlags;

        return params.ReturnValue;
    }
    return resObj;
}

static bool EndsWithStr(const std::string& s, const char* suffix) {
    const size_t slen = std::strlen(suffix);
    return s.size() >= slen && s.compare(s.size() - slen, slen, suffix) == 0;
}

// Returns 0 for Left/P1, 1 for Right/P2, or -1 if side cannot be determined from hierarchy
static int DetectSideFromHierarchy(const SDK::UObject* obj) {
    const SDK::UObject* cur = obj;
    for (int d = 0; d < 12 && IsLikelyValidPtr(cur); ++d) {
        uint8_t sc = SC_Other;
        if (IsLikelyValidPtr(cur->Class) && !cur->IsDefaultObject()) {
            sc = ClassifyScreenClass(const_cast<SDK::UObject*>(cur));
            if (sc == SC_HudRoot || sc == SC_Makuai) break;
        }
        const std::string name = GetObjName(cur);
        if (!name.empty()) {
            if (EndsWithStr(name, "_L") || EndsWithStr(name, "_L2") ||
                EndsWithStr(name, "_1P") || EndsWithStr(name, "_1p") ||
                EndsWithStr(name, "_P1") || EndsWithStr(name, "_Left") ||
                name.find("_L_") != std::string::npos || name.find("_1P_") != std::string::npos ||
                name.find("_1p_") != std::string::npos || name.find("_P1_") != std::string::npos ||
                name.find("PlayerInfo_L") != std::string::npos ||
                name.find("Char_Icon_1P") != std::string::npos) {
                return 0;
            }
            if (EndsWithStr(name, "_R") || EndsWithStr(name, "_R2") ||
                EndsWithStr(name, "_2P") || EndsWithStr(name, "_2p") ||
                EndsWithStr(name, "_P2") || EndsWithStr(name, "_Right") ||
                name.find("_R_") != std::string::npos || name.find("_2P_") != std::string::npos ||
                name.find("_2p_") != std::string::npos || name.find("_P2_") != std::string::npos ||
                name.find("PlayerInfo_R") != std::string::npos ||
                name.find("Char_Icon_2P") != std::string::npos) {
                return 1;
            }
        }
        if (sc == SC_HudPlayer) break;
        cur = cur->Outer;
    }
    return -1;
}

static uint32_t ClassifyWidgetTagFlag(uint8_t tag, bool inBattleHud, bool inPlayerHud, bool inMakuai) {
    if (inBattleHud) {
        switch (tag) {
        case WT_CharIconL:  return HF_PortraitL;
        case WT_CharIconR:  return HF_PortraitR;
        case WT_HeatChainL: return inPlayerHud ? HF_HeatChainL : HF_None;
        case WT_HeatChainR: return inPlayerHud ? HF_HeatChainR : HF_None;
        default: break;
        }
    }
    if (inMakuai) {
        switch (tag) {
        case WT_MakuaiPanelL: return HF_MakuaiPanelL;
        case WT_MakuaiPanelR: return HF_MakuaiPanelR;
        case WT_MakuaiNameL:  return HF_MakuaiNameL;
        case WT_MakuaiNameR:  return HF_MakuaiNameR;
        default: break;
        }
    }
    return HF_None;
}

static uint32_t ClassifyCharSelectTagFlag(uint8_t tag, uint8_t ancestorSc) {
    if (ancestorSc == SC_CharSelect) {
        switch (tag) {
        case WT_CSInfoL:  return HF_CharSelectInfoL;
        case WT_CSInfoR:  return HF_CharSelectInfoR;
        case WT_CSRoster: return HF_CharSelectRoster;
        default: break;
        }
    }
    else if (ancestorSc == SC_CharSelectSlotCus) {
        switch (tag) {
        case WT_CSPresetL: return HF_CharSelectPresetL;
        case WT_CSPresetR: return HF_CharSelectPresetR;
        default: break;
        }
    }
    return HF_None;
}

static bool IsCustomNumericIdAfterPrefix(const std::string& texLower, size_t prefixLen) {
    if (texLower.size() <= prefixLen) return false;
    size_t i = prefixLen;
    while (i < texLower.size() && std::isdigit(static_cast<unsigned char>(texLower[i]))) {
        ++i;
    }
    const size_t digitCount = i - prefixLen;
    if (digitCount == 0) return false;
    if (i < texLower.size() && texLower[i] != '_') return false;

    const std::string id = texLower.substr(prefixLen, digitCount);
    if (id == "0000" || id == "9999") return false;
    return true;
}

// Classifies UImage widgets by their live Brush / MainTexture prefix inside Battle HUD or Makuai
static uint32_t ClassifyImageTextureFlag(SDK::UObject* imgObj, bool inBattleHud, bool inMakuai) {
    SDK::UObject* texObj = GetTextureFromImageWidget(imgObj);
    if (!IsLikelyValidPtr(texObj)) return HF_None;

    const std::string texLower = ToLowerAscii(GetObjName(texObj));
    if (texLower.empty()) return HF_None;

    if (inBattleHud) {
        // 1. Player Indicator: T_UI_OperationCH_Guide_{CPU_L/R, GHOST_L/R, P1/P2, YOU_Blue/Red}
        if (texLower.rfind("t_ui_operationch_guide_", 0) == 0) {
            int side = DetectSideFromHierarchy(imgObj);
            if (side < 0) {
                if (texLower.find("_cpu_l") != std::string::npos ||
                    texLower.find("_ghost_l") != std::string::npos ||
                    EndsWithStr(texLower, "_p1") ||
                    texLower.find("_p1_") != std::string::npos ||
                    texLower.find("_you_blue") != std::string::npos) {
                    side = 0;
                }
                else if (texLower.find("_cpu_r") != std::string::npos ||
                    texLower.find("_ghost_r") != std::string::npos ||
                    EndsWithStr(texLower, "_p2") ||
                    texLower.find("_p2_") != std::string::npos ||
                    texLower.find("_you_red") != std::string::npos) {
                    side = 1;
                }
            }
            if (side == 0) return HF_IndicatorL;
            if (side == 1) return HF_IndicatorR;
            return HF_IndicatorL | HF_IndicatorR;
        }

        // 2. Character Portrait (+ Rim): T_UI_HUD_Character_Icon_{L, R, L_Rim, R_Rim}
        if (texLower.rfind("t_ui_hud_character_icon_", 0) == 0) {
            int side = DetectSideFromHierarchy(imgObj);
            if (side < 0) {
                const std::string tail = texLower.substr(24);
                if (tail == "l" || tail.rfind("l_", 0) == 0 || tail.rfind("rim_l", 0) == 0) side = 0;
                else if (tail == "r" || tail.rfind("r_", 0) == 0 || tail.rfind("rim_r", 0) == 0) side = 1;
            }
            if (side == 0) return HF_PortraitL;
            if (side == 1) return HF_PortraitR;
            return HF_PortraitL | HF_PortraitR;
        }

        // 3. Health Gauge Customization: strictly T_UI_HUD_Gauge_L_<digits> / T_UI_HUD_Gauge_R_<digits> (excluding 0000 & 9999)
        constexpr char kGaugeLPrefix[] = "t_ui_hud_gauge_l_";
        constexpr char kGaugeRPrefix[] = "t_ui_hud_gauge_r_";
        constexpr size_t kGaugePrefixLen = sizeof(kGaugeLPrefix) - 1;

        if (texLower.rfind(kGaugeLPrefix, 0) == 0 && IsCustomNumericIdAfterPrefix(texLower, kGaugePrefixLen)) {
            return HF_GaugeL;
        }
        if (texLower.rfind(kGaugeRPrefix, 0) == 0 && IsCustomNumericIdAfterPrefix(texLower, kGaugePrefixLen)) {
            return HF_GaugeR;
        }
    }

    if (inMakuai) {
        // 4. Makuai Stylized Name (Harukaze BG): T_UI_Makuai_Character_Name_*
        if (texLower.rfind("t_ui_makuai_character_name", 0) == 0) {
            int side = DetectSideFromHierarchy(imgObj);
            if (side < 0) {
                if (texLower.find("_l_") != std::string::npos || EndsWithStr(texLower, "_l")) side = 0;
                else if (texLower.find("_r_") != std::string::npos || EndsWithStr(texLower, "_r")) side = 1;
            }
            if (side == 0) return HF_MakuaiNameL;
            if (side == 1) return HF_MakuaiNameR;
            return HF_MakuaiNameL | HF_MakuaiNameR;
        }

        // 5. Makuai Character Loading Panel: T_UI_Makuai_Character_L* / T_UI_Makuai_Character_R*
        if (texLower.rfind("t_ui_makuai_character_", 0) == 0) {
            int side = DetectSideFromHierarchy(imgObj);
            if (side < 0) {
                if (texLower.rfind("t_ui_makuai_character_l", 0) == 0) side = 0;
                else if (texLower.rfind("t_ui_makuai_character_r", 0) == 0) side = 1;
            }
            if (side == 0) return HF_MakuaiPanelL;
            if (side == 1) return HF_MakuaiPanelR;
            return HF_MakuaiPanelL | HF_MakuaiPanelR;
        }

        // 6. Makuai Player Information Panel Customization: strictly T_UI_CUS_PL_InfoPanel_<digits> (excluding 0000 & 9999)
        constexpr char kInfoPanelPrefix[] = "t_ui_cus_pl_infopanel_";
        constexpr size_t kInfoPanelPrefixLen = sizeof(kInfoPanelPrefix) - 1;

        if (texLower.rfind(kInfoPanelPrefix, 0) == 0 && IsCustomNumericIdAfterPrefix(texLower, kInfoPanelPrefixLen)) {
            const int side = DetectSideFromHierarchy(imgObj);
            if (side == 0) return HF_MakuaiInfoPanelL;
            if (side == 1) return HF_MakuaiInfoPanelR;
            return HF_MakuaiInfoPanelL | HF_MakuaiInfoPanelR;
        }
    }

    return HF_None;
}

static bool IsVisHiddenOrCollapsed(SDK::ESlateVisibility vis) {
    return vis == SDK::ESlateVisibility::Hidden || vis == SDK::ESlateVisibility::Collapsed;
}

static bool GetWidgetVis(SDK::UObject* obj, SDK::ESlateVisibility* outVis) {
    if (!outVis || !IsLikelyValidPtr(obj) || !g_widgetClass || !g_getVisibilityFunc || !oProcessEvent) return false;
    if (!IsLikelyValidPtr(obj->Class) || obj->IsDefaultObject() || !IsWidgetFast(obj)) return false;

    struct GetVisParams {
        SDK::ESlateVisibility ReturnValue;
        uint8_t Pad[7]{};
    } params{};

    const auto origFlags = g_getVisibilityFunc->FunctionFlags;
    g_getVisibilityFunc->FunctionFlags |= 0x400;
    oProcessEvent(obj, g_getVisibilityFunc, &params);
    g_getVisibilityFunc->FunctionFlags = origFlags;

    *outVis = params.ReturnValue;
    return true;
}

static void SetWidgetVisRaw(SDK::UObject* obj, SDK::ESlateVisibility vis) {
    if (!IsLikelyValidPtr(obj) || !g_widgetClass || !g_setVisibilityFunc || !oProcessEvent) return;
    if (!IsLikelyValidPtr(obj->Class) || obj->IsDefaultObject() || !IsWidgetFast(obj)) return;

    const auto origFlags = g_setVisibilityFunc->FunctionFlags;
    g_setVisibilityFunc->FunctionFlags |= 0x400;
    oProcessEvent(obj, g_setVisibilityFunc, &vis);
    g_setVisibilityFunc->FunctionFlags = origFlags;
}

static void SetWidgetOpacity(SDK::UObject* obj, float opacity) {
    if (!IsLikelyValidPtr(obj) || !g_widgetClass || !g_setRenderOpacityFunc || !oProcessEvent) return;
    if (!IsLikelyValidPtr(obj->Class) || obj->IsDefaultObject() || !IsWidgetFast(obj)) return;

    const auto origFlags = g_setRenderOpacityFunc->FunctionFlags;
    g_setRenderOpacityFunc->FunctionFlags |= 0x400;
    oProcessEvent(obj, g_setRenderOpacityFunc, &opacity);
    g_setRenderOpacityFunc->FunctionFlags = origFlags;
}

static void StopWidgetAnimations(SDK::UObject* obj) {
    if (!IsLikelyValidPtr(obj) || !g_userWidgetClass || !g_stopAllAnimationsFunc || !oProcessEvent) return;
    if (!IsLikelyValidPtr(obj->Class) || obj->IsDefaultObject() || !obj->IsA(g_userWidgetClass)) return;

    const auto origFlags = g_stopAllAnimationsFunc->FunctionFlags;
    g_stopAllAnimationsFunc->FunctionFlags |= 0x400;
    oProcessEvent(obj, g_stopAllAnimationsFunc, nullptr);
    g_stopAllAnimationsFunc->FunctionFlags = origFlags;
}

static void HideWidgetPreservingOrigVis(
    SDK::UObject* obj,
    std::unordered_map<uintptr_t, SDK::ESlateVisibility>& savedMap,
    bool collapse = false
) {
    if (!IsLikelyValidPtr(obj)) return;
    SDK::ESlateVisibility curVis = SDK::ESlateVisibility::Visible;
    if (GetWidgetVis(obj, &curVis)) {
        if (IsVisHiddenOrCollapsed(curVis)) {
            return;
        }
        const auto key = reinterpret_cast<uintptr_t>(obj);
        if (savedMap.find(key) == savedMap.end()) {
            savedMap[key] = curVis;
        }
    }
    SetWidgetVisRaw(obj, collapse ? SDK::ESlateVisibility::Collapsed : SDK::ESlateVisibility::Hidden);
}

static void RestoreWidgetOrigVis(
    SDK::UObject* obj,
    std::unordered_map<uintptr_t, SDK::ESlateVisibility>& savedMap
) {
    if (!IsLikelyValidPtr(obj)) return;
    const auto key = reinterpret_cast<uintptr_t>(obj);
    const auto it = savedMap.find(key);
    if (it == savedMap.end()) return;
    SetWidgetVisRaw(obj, it->second);
    savedMap.erase(it);
}

static bool IsGameMsgAudioEventObj(const SDK::UObject* evObj) {
    if (!IsLikelyValidPtr(evObj)) return false;
    if (!IsGameMsgAudioCompIdx(GetFNameCompIdx(evObj->Name))) return false;

    if (IsLikelyValidPtr(evObj->Outer)) {
        const std::string pkgLower = ToLowerAscii(GetObjName(evObj->Outer));
        if (pkgLower.rfind("/game/", 0) == 0 &&
            pkgLower.rfind("/game/sound/battlecom/battlenarration/", 0) != 0) {
            return false;
        }
    }
    return true;
}

static bool IsCharSelectAnnouncerEventObj(const SDK::UObject* evObj) {
    if (!IsLikelyValidPtr(evObj)) return false;
    const std::string nameLower = ToLowerAscii(GetObjName(evObj));
    if (nameLower.rfind("play_syvo_name_", 0) != 0 || nameLower.size() <= 15) return false;

    if (IsLikelyValidPtr(evObj->Outer)) {
        const std::string pkgLower = ToLowerAscii(GetObjName(evObj->Outer));
        if (pkgLower.rfind("/game/", 0) == 0 &&
            pkgLower.rfind("/game/sound/", 0) != 0) {
            return false;
        }
    }
    return true;
}

static void CallAkAudioUnloadData(SDK::UObject* evObj, bool bAsync) {
    if (!IsLikelyValidPtr(evObj) || !g_akUnloadDataFunc || !oProcessEvent) return;
    if (!IsLikelyValidPtr(evObj->Class) || evObj->IsDefaultObject()) return;

    struct UnloadDataParams {
        bool bAsync;
        uint8_t Pad[7]{};
    } params{};
    params.bAsync = bAsync;

    const auto origFlags = g_akUnloadDataFunc->FunctionFlags;
    g_akUnloadDataFunc->FunctionFlags |= 0x400;
    oProcessEvent(evObj, g_akUnloadDataFunc, &params);
    g_akUnloadDataFunc->FunctionFlags = origFlags;
}

static void CallAkAudioLoadData(SDK::UObject* evObj) {
    if (!IsLikelyValidPtr(evObj) || !g_akLoadDataFunc || !oProcessEvent) return;
    if (!IsLikelyValidPtr(evObj->Class) || evObj->IsDefaultObject()) return;

    const auto origFlags = g_akLoadDataFunc->FunctionFlags;
    g_akLoadDataFunc->FunctionFlags |= 0x400;
    oProcessEvent(evObj, g_akLoadDataFunc, nullptr);
    g_akLoadDataFunc->FunctionFlags = origFlags;
}

// ------------------------- Cached Hide Trackers & Delayed Tasks -------------------------

struct CachedHideEntry {
    CachedObjRef ref;
    uint32_t flagBit = HF_None;
    bool isReplayInfo = false;
    bool currentlyHidden = false;
};

struct CachedCharNameHudWidgets {
    CachedObjRef hudRef;
    CachedObjRef name1[2]{};
    CachedObjRef name2[2]{};
    CachedObjRef namePlate2[2]{};
    CachedObjRef tbChName[2]{};
    CachedObjRef onlineBase[2]{};
    CachedObjRef onlineIdText[2]{};
};

static std::unordered_map<uintptr_t, SDK::ESlateVisibility> g_generalSavedVis;
static std::unordered_map<uintptr_t, SDK::ESlateVisibility> g_granularSavedVis;
static std::unordered_map<uintptr_t, SDK::ESlateVisibility> g_makuaiSavedVis;
static std::unordered_map<uintptr_t, SDK::ESlateVisibility> g_charSelectSavedVis;

static std::unordered_map<uintptr_t, CachedHideEntry> g_cachedGeneralHides;
static std::unordered_map<uintptr_t, CachedHideEntry> g_cachedGranularHides;
static std::unordered_map<uintptr_t, CachedHideEntry> g_cachedMakuaiHides;
static std::unordered_map<uintptr_t, CachedHideEntry> g_cachedCharSelectHides;
static std::unordered_map<uintptr_t, CachedHideEntry> g_cachedCharNameHides;
static std::unordered_map<uintptr_t, CachedCharNameHudWidgets> g_cachedCharNameHuds;
static std::unordered_map<uintptr_t, uint8_t> g_charNameSideActive;

static std::atomic<bool> g_discoveryNeeded{ true };
static uint32_t g_lastDiscoveredFlags = HF_None;
static ULONGLONG g_lastSweepTick = 0;
static ULONGLONG g_lastFullScanTick = 0;
static ULONGLONG g_lastUrgentSweepTick = 0;
static ULONGLONG g_lastFastGuardTick = 0;
static ULONGLONG g_pendingDelayedSweepTick = 0;
static constexpr ULONGLONG kMinFullScanIntervalMs = 300;
static constexpr ULONGLONG kUrgentSweepCoalesceMs = 16;
static constexpr ULONGLONG kFallbackSweepIntervalMs = 2500;

struct CachedGameMsgAudioEntry {
    CachedObjRef ref;
    bool isUnloaded = false;
};

static std::unordered_map<uintptr_t, CachedGameMsgAudioEntry> g_cachedGameMsgAudioEvents;
static ULONGLONG g_lastAudioSyncTick = 0;
static ULONGLONG g_pendingAudioSyncTick = 0;
static constexpr ULONGLONG kAudioSyncCooldownMs = 250;

static void RecordAndMuteGameMsgAudio(SDK::UObject* evObj) {
    if (!IsLikelyValidPtr(evObj)) return;
    const auto key = reinterpret_cast<uintptr_t>(evObj);
    auto& entry = g_cachedGameMsgAudioEvents[key];
    const bool sameLiveObj = (entry.ref.ptr == evObj && entry.ref.index == evObj->Index);
    if (!sameLiveObj) {
        entry.ref = MakeCachedObjRef(evObj);
        entry.isUnloaded = false;
    }
    if (!entry.isUnloaded && g_akUnloadDataFunc) {
        CallAkAudioUnloadData(evObj, false);
        entry.isUnloaded = true;
    }
}

// O(1) toggle/restore over cached BattleNarration UAkAudioEvent pointers (debounced for zero-lag rapid toggling)
static void SyncCachedGameMsgAudioFast(bool wantMuted, ULONGLONG now) {
    if (g_cachedGameMsgAudioEvents.empty()) return;

    bool anyNeedsChange = false;
    for (auto it = g_cachedGameMsgAudioEvents.begin(); it != g_cachedGameMsgAudioEvents.end(); ) {
        if (!IsCachedRefLive(it->second.ref)) {
            it = g_cachedGameMsgAudioEvents.erase(it);
            continue;
        }
        if (it->second.isUnloaded != wantMuted) {
            anyNeedsChange = true;
        }
        ++it;
    }
    if (!anyNeedsChange) {
        g_pendingAudioSyncTick = 0;
        return;
    }

    if (g_lastAudioSyncTick != 0 && (now - g_lastAudioSyncTick) < kAudioSyncCooldownMs) {
        const ULONGLONG due = g_lastAudioSyncTick + kAudioSyncCooldownMs;
        if (g_pendingAudioSyncTick == 0 || due < g_pendingAudioSyncTick) {
            g_pendingAudioSyncTick = due;
        }
        return;
    }

    for (auto& kv : g_cachedGameMsgAudioEvents) {
        if (!IsCachedRefLive(kv.second.ref)) continue;
        if (wantMuted && !kv.second.isUnloaded && g_akUnloadDataFunc) {
            CallAkAudioUnloadData(kv.second.ref.ptr, false);
            kv.second.isUnloaded = true;
        }
        else if (!wantMuted && kv.second.isUnloaded && g_akLoadDataFunc) {
            CallAkAudioLoadData(kv.second.ref.ptr);
            kv.second.isUnloaded = false;
        }
    }
    g_lastAudioSyncTick = now;
    g_pendingAudioSyncTick = 0;
}

static CachedObjRef g_activeCharSelectRef{};
static std::unordered_map<uintptr_t, CachedGameMsgAudioEntry> g_cachedCharSelectAudioEvents;
static ULONGLONG g_lastCharSelectAudioSyncTick = 0;
static ULONGLONG g_pendingCharSelectAudioSyncTick = 0;

static inline bool IsCharSelectScreenActive() {
    if (!g_activeCharSelectRef.IsSet()) return false;
    if (!IsCachedRefLive(g_activeCharSelectRef)) {
        g_activeCharSelectRef.Clear();
        return false;
    }
    return true;
}

static void TrackCharSelectAudioEvent(SDK::UObject* evObj) {
    if (!IsLikelyValidPtr(evObj)) return;
    const auto key = reinterpret_cast<uintptr_t>(evObj);
    auto& entry = g_cachedCharSelectAudioEvents[key];
    const bool sameLiveObj = (entry.ref.ptr == evObj && entry.ref.index == evObj->Index);
    if (!sameLiveObj) {
        entry.ref = MakeCachedObjRef(evObj);
        entry.isUnloaded = false;
    }
}

// Screen-scoped O(1) toggle/restore for Character Select Play_syvo_name_* SoundBanks
static void SyncCachedCharSelectAudioFast(bool wantMuted, ULONGLONG now, bool forceImmediate = false) {
    if (g_cachedCharSelectAudioEvents.empty()) return;

    bool anyNeedsChange = false;
    for (auto it = g_cachedCharSelectAudioEvents.begin(); it != g_cachedCharSelectAudioEvents.end(); ) {
        if (!IsCachedRefLive(it->second.ref)) {
            it = g_cachedCharSelectAudioEvents.erase(it);
            continue;
        }
        if (it->second.isUnloaded != wantMuted) {
            anyNeedsChange = true;
        }
        ++it;
    }
    if (!anyNeedsChange) {
        g_pendingCharSelectAudioSyncTick = 0;
        return;
    }

    if (!forceImmediate && g_lastCharSelectAudioSyncTick != 0 && (now - g_lastCharSelectAudioSyncTick) < kAudioSyncCooldownMs) {
        const ULONGLONG due = g_lastCharSelectAudioSyncTick + kAudioSyncCooldownMs;
        if (g_pendingCharSelectAudioSyncTick == 0 || due < g_pendingCharSelectAudioSyncTick) {
            g_pendingCharSelectAudioSyncTick = due;
        }
        return;
    }

    for (auto& kv : g_cachedCharSelectAudioEvents) {
        if (!IsCachedRefLive(kv.second.ref)) continue;
        if (wantMuted && !kv.second.isUnloaded && g_akUnloadDataFunc) {
            CallAkAudioUnloadData(kv.second.ref.ptr, false);
            kv.second.isUnloaded = true;
        }
        else if (!wantMuted && kv.second.isUnloaded && g_akLoadDataFunc) {
            CallAkAudioLoadData(kv.second.ref.ptr);
            kv.second.isUnloaded = false;
        }
    }
    g_lastCharSelectAudioSyncTick = now;
    g_pendingCharSelectAudioSyncTick = 0;
}

static void ApplyReplayInfoState(SDK::UObject* obj, bool hide) {
    if (!IsLikelyValidPtr(obj)) return;
    if (hide) {
        HideWidgetPreservingOrigVis(obj, g_generalSavedVis, true);
    }
    else {
        RestoreWidgetOrigVis(obj, g_generalSavedVis);
    }
}

static void ClearBattleGranularCache() {
    g_cachedGranularHides.clear();
    g_granularSavedVis.clear();
    g_cachedCharNameHides.clear();
    g_cachedCharNameHuds.clear();
    g_charNameSideActive.clear();
    g_lastDiscoveredFlags &= ~(HF_BattleGranularMask | HF_CharNameL | HF_CharNameR);
    g_discoveryNeeded.store(true, std::memory_order_release);
}

static void ClearMakuaiCache() {
    g_cachedMakuaiHides.clear();
    g_makuaiSavedVis.clear();
    g_lastDiscoveredFlags &= ~HF_MakuaiGranularMask;
    g_discoveryNeeded.store(true, std::memory_order_release);
}

static void ClearCharSelectCache() {
    g_cachedCharSelectHides.clear();
    g_charSelectSavedVis.clear();
    g_lastDiscoveredFlags &= ~(HF_CharSelectMask | HF_CharSelectMuteAnnouncer);
    g_discoveryNeeded.store(true, std::memory_order_release);
}

static void ClearCharSelectPresetCache() {
    constexpr uint32_t kPresetMask = HF_CharSelectPresetL | HF_CharSelectPresetR;
    for (auto it = g_cachedCharSelectHides.begin(); it != g_cachedCharSelectHides.end(); ) {
        if ((it->second.flagBit & kPresetMask) != 0) {
            g_charSelectSavedVis.erase(it->first);
            it = g_cachedCharSelectHides.erase(it);
        }
        else {
            ++it;
        }
    }
    g_lastDiscoveredFlags &= ~kPresetMask;
    g_discoveryNeeded.store(true, std::memory_order_release);
}

static void RecordAndHideGeneral(SDK::UObject* obj, uint32_t flagBit, bool isReplayInfo) {
    if (!IsLikelyValidPtr(obj)) return;
    const auto key = reinterpret_cast<uintptr_t>(obj);
    auto& entry = g_cachedGeneralHides[key];
    entry.ref = MakeCachedObjRef(obj);
    entry.flagBit |= flagBit;
    entry.isReplayInfo = entry.isReplayInfo || isReplayInfo;
    entry.currentlyHidden = true;

    if (isReplayInfo) {
        ApplyReplayInfoState(obj, true);
    }
    else {
        SetWidgetOpacity(obj, 0.0f);
        HideWidgetPreservingOrigVis(obj, g_generalSavedVis, false);
    }
}

static void RecordAndHideGranular(
    SDK::UObject* obj,
    uint32_t flagBit,
    std::unordered_map<uintptr_t, CachedHideEntry>& cacheMap,
    std::unordered_map<uintptr_t, SDK::ESlateVisibility>& savedVisMap,
    bool touchOpacity = true
) {
    if (!IsLikelyValidPtr(obj)) return;
    const auto key = reinterpret_cast<uintptr_t>(obj);
    auto& entry = cacheMap[key];
    entry.ref = MakeCachedObjRef(obj);
    entry.flagBit |= flagBit;
    entry.currentlyHidden = true;

    if (touchOpacity) {
        SetWidgetOpacity(obj, 0.0f);
    }
    HideWidgetPreservingOrigVis(obj, savedVisMap, false);
}

static void ReconcileCachedCharNamesFast(uint32_t hf, bool hideOnlyPass) {
    if (g_cachedCharNameHuds.empty()) return;

    const uint32_t tranqFlags = GetSharedTranqFlagsFast();
    auto livePtr = [](const CachedObjRef& r) -> SDK::UObject* {
        return IsCachedRefLive(r) ? r.ptr : nullptr;
        };

    for (auto it = g_cachedCharNameHuds.begin(); it != g_cachedCharNameHuds.end(); ) {
        if (!IsCachedRefLive(it->second.hudRef)) {
            g_charNameSideActive.erase(it->first);
            it = g_cachedCharNameHuds.erase(it);
            continue;
        }

        const auto hudKey = it->first;
        const CachedCharNameHudWidgets& cw = it->second;
        uint8_t& activeMask = g_charNameSideActive[hudKey];

        for (int s = 0; s < 2; ++s) {
            const uint8_t sideBit = static_cast<uint8_t>(1u << s);
            const uint32_t sideFlag = (s == 0) ? HF_CharNameL : HF_CharNameR;
            const bool wantHide = (hf & sideFlag) != 0;
            const bool isActive = (activeMask & sideBit) != 0;

            if (!wantHide && (hideOnlyPass || !isActive)) continue;

            SDK::UObject* name1 = livePtr(cw.name1[s]);
            SDK::UObject* name2 = livePtr(cw.name2[s]);
            SDK::UObject* namePlate2 = livePtr(cw.namePlate2[s]);
            SDK::UObject* tbChName = livePtr(cw.tbChName[s]);
            SDK::UObject* onlineBase = livePtr(cw.onlineBase[s]);
            SDK::UObject* onlineIdText = livePtr(cw.onlineIdText[s]);

            const bool tranqStreamerOn = (tranqFlags & ((s == 0) ? STF_StreamerL : STF_StreamerR)) != 0;
            const bool isOnlineSide = onlineIdText && !ReadTextBlockUtf8(onlineIdText).empty();

            auto trackHide = [&](SDK::UObject* w) {
                if (!w) return;
                auto& e = g_cachedCharNameHides[reinterpret_cast<uintptr_t>(w)];
                e.ref = MakeCachedObjRef(w);
                e.flagBit = sideFlag;
                e.currentlyHidden = true;
                SetWidgetOpacity(w, 0.0f);
                SetWidgetVisRaw(w, SDK::ESlateVisibility::Hidden);
                };
            auto untrackWidget = [&](SDK::UObject* w) {
                if (w) g_cachedCharNameHides.erase(reinterpret_cast<uintptr_t>(w));
                };

            if (wantHide) {
                trackHide(name1);
                trackHide(name2);
                trackHide(namePlate2);
                if (tbChName) {
                    auto& e = g_cachedCharNameHides[reinterpret_cast<uintptr_t>(tbChName)];
                    e.ref = MakeCachedObjRef(tbChName);
                    e.flagBit = sideFlag;
                    e.currentlyHidden = true;
                    SetWidgetOpacity(tbChName, 0.0f);
                    HideWidgetPreservingOrigVis(tbChName, g_granularSavedVis, false);
                }

                if (!isOnlineSide || tranqStreamerOn) {
                    trackHide(onlineBase);
                }
                else if (onlineBase) {
                    untrackWidget(onlineBase);
                    SetWidgetOpacity(onlineBase, 1.0f);
                    SetWidgetVisRaw(onlineBase, SDK::ESlateVisibility::Visible);
                }
                activeMask |= sideBit;
            }
            else if (!hideOnlyPass && isActive) {
                untrackWidget(name1);
                untrackWidget(name2);
                untrackWidget(namePlate2);
                untrackWidget(tbChName);
                untrackWidget(onlineBase);

                if (tbChName) {
                    SetWidgetOpacity(tbChName, 1.0f);
                    RestoreWidgetOrigVis(tbChName, g_granularSavedVis);
                }
                if (onlineBase) {
                    SetWidgetOpacity(onlineBase, 1.0f);
                    SetWidgetVisRaw(onlineBase, SDK::ESlateVisibility::Visible);
                }
                if (!isOnlineSide || tranqStreamerOn) {
                    if (name1) {
                        SetWidgetOpacity(name1, 1.0f);
                        SetWidgetVisRaw(name1, SDK::ESlateVisibility::Visible);
                    }
                    if (name2) SetWidgetVisRaw(name2, SDK::ESlateVisibility::Hidden);
                    if (namePlate2) SetWidgetVisRaw(namePlate2, SDK::ESlateVisibility::Hidden);
                }
                else {
                    if (name1) SetWidgetVisRaw(name1, SDK::ESlateVisibility::Hidden);
                    if (name2) {
                        SetWidgetOpacity(name2, 1.0f);
                        SetWidgetVisRaw(name2, SDK::ESlateVisibility::Visible);
                    }
                    if (namePlate2) {
                        SetWidgetOpacity(namePlate2, 1.0f);
                        SetWidgetVisRaw(namePlate2, SDK::ESlateVisibility::Visible);
                    }
                }
                activeMask &= static_cast<uint8_t>(~sideBit);
            }
        }

        if (activeMask == 0) g_charNameSideActive.erase(hudKey);
        ++it;
    }
}

// O(1) instant toggle/restore over cached live pointers (keeps discovered entries alive; zero GObjects scan)
static void SyncCachedHidesFast(uint32_t hf, bool hideOnlyPass) {
    auto syncMap = [hf, hideOnlyPass](
        std::unordered_map<uintptr_t, CachedHideEntry>& cacheMap,
        std::unordered_map<uintptr_t, SDK::ESlateVisibility>& savedVisMap,
        bool allowReplayRestore,
        bool touchOpacity
        ) {
            for (auto it = cacheMap.begin(); it != cacheMap.end(); ) {
                if (!IsCachedRefLive(it->second.ref)) {
                    savedVisMap.erase(it->first);
                    it = cacheMap.erase(it);
                    continue;
                }

                SDK::UObject* obj = it->second.ref.ptr;
                const bool wantHide = (it->second.flagBit & hf) != 0;

                if (wantHide) {
                    if (it->second.isReplayInfo) {
                        ApplyReplayInfoState(obj, true);
                    }
                    else {
                        if (touchOpacity) SetWidgetOpacity(obj, 0.0f);
                        HideWidgetPreservingOrigVis(obj, savedVisMap, false);
                    }
                    it->second.currentlyHidden = true;
                }
                else if (!hideOnlyPass && it->second.currentlyHidden) {
                    if (allowReplayRestore && it->second.isReplayInfo) {
                        ApplyReplayInfoState(obj, false);
                    }
                    else {
                        if (touchOpacity) SetWidgetOpacity(obj, 1.0f);
                        RestoreWidgetOrigVis(obj, savedVisMap);
                    }
                    it->second.currentlyHidden = false;

                    // Drop experimental HideAll-only entries when turned off to keep cache tiny
                    if (it->second.flagBit == HF_HideAll) {
                        it = cacheMap.erase(it);
                        continue;
                    }
                }
                ++it;
            }
        };

    syncMap(g_cachedGeneralHides, g_generalSavedVis, true, true);
    syncMap(g_cachedGranularHides, g_granularSavedVis, false, true);
    syncMap(g_cachedMakuaiHides, g_makuaiSavedVis, false, true);
    syncMap(g_cachedCharSelectHides, g_charSelectSavedVis, false, false);
    ReconcileCachedCharNamesFast(hf, hideOnlyPass);
}

// O(1) bounded per-frame anti-flicker guard over cached live pointers (zero GObjects scan)
static void EnforceCachedHidesFast(ULONGLONG now) {
    const uint32_t hf = g_hideFlagsFast.load(std::memory_order_relaxed);
    if (hf == HF_None) return;

    if (now - g_lastFastGuardTick < 16) return;
    g_lastFastGuardTick = now;

    auto enforceMap = [hf](std::unordered_map<uintptr_t, CachedHideEntry>& map,
        std::unordered_map<uintptr_t, SDK::ESlateVisibility>& savedMap,
        bool touchOpacity) {
            for (auto it = map.begin(); it != map.end(); ) {
                if (!IsCachedRefLive(it->second.ref)) {
                    savedMap.erase(it->first);
                    it = map.erase(it);
                    continue;
                }
                if ((it->second.flagBit & hf) != 0) {
                    SDK::UObject* obj = it->second.ref.ptr;
                    if (it->second.isReplayInfo) {
                        ApplyReplayInfoState(obj, true);
                    }
                    else {
                        if (touchOpacity) SetWidgetOpacity(obj, 0.0f);
                        HideWidgetPreservingOrigVis(obj, savedMap, false);
                    }
                    it->second.currentlyHidden = true;
                }
                ++it;
            }
        };

    enforceMap(g_cachedGranularHides, g_granularSavedVis, true);
    enforceMap(g_cachedMakuaiHides, g_makuaiSavedVis, true);
    enforceMap(g_cachedCharSelectHides, g_charSelectSavedVis, false);

    for (auto it = g_cachedCharNameHides.begin(); it != g_cachedCharNameHides.end(); ) {
        if (!IsCachedRefLive(it->second.ref)) {
            it = g_cachedCharNameHides.erase(it);
            continue;
        }
        if ((it->second.flagBit & hf) != 0) {
            SetWidgetOpacity(it->second.ref.ptr, 0.0f);
            SetWidgetVisRaw(it->second.ref.ptr, SDK::ESlateVisibility::Hidden);
        }
        ++it;
    }

    if ((hf & HF_HideAll) == 0 && !g_cachedGeneralHides.empty()) {
        enforceMap(g_cachedGeneralHides, g_generalSavedVis, true);
    }
}

static void RunFullDiscoverySweepOnGameThread(uint32_t hf) {
    if (!g_gobjects || !g_widgetClass || !oProcessEvent || hf == HF_None) return;

    const bool hideAll = (hf & HF_HideAll) != 0;
    const bool hideBattle = (hf & HF_BattleHud) != 0;
    const bool hideReplayInfo = (hf & HF_ReplayInfo) != 0;
    const bool hideMessages = (hf & HF_GameMessages) != 0;
    const bool muteGameMsgAudio = (hf & HF_MuteGameMessageAudio) != 0;
    const bool muteCharSelectAudio = (hf & HF_CharSelectMuteAnnouncer) != 0;
    const bool hideGuide = (hf & HF_GuideText) != 0;
    const bool needCharNameWork = (hf & (HF_CharNameL | HF_CharNameR)) != 0;
    const uint32_t battleGranularFlags = hf & HF_BattleGranularMask;
    const uint32_t makuaiGranularFlags = hf & HF_MakuaiGranularMask;
    const uint32_t charSelectFlags = hf & HF_CharSelectMask;

    const int32_t total = g_gobjects->Num();
    if (total < g_lastGObjectsTotal) {
        std::memset(g_classInfoCache, 0, sizeof(g_classInfoCache));
    }
    g_lastGObjectsTotal = total;

    for (int32_t i = 0; i < total; ++i) {
        SDK::UObject* obj = g_gobjects->GetByIndex(i);
        if (!IsLikelyValidPtr(obj) || !IsLikelyValidPtr(obj->Class) || obj->IsDefaultObject()) continue;

        const ClassInfoSlot& ci = GetClassInfoFast(obj);
        if ((ci.flags & 4u) != 0) {
            if (!IsArchetypeOrCDOFast(obj)) {
                if (muteGameMsgAudio && IsGameMsgAudioEventObj(obj)) {
                    RecordAndMuteGameMsgAudio(obj);
                }
                else if (muteCharSelectAudio && IsCharSelectAnnouncerEventObj(obj)) {
                    TrackCharSelectAudioEvent(obj);
                }
            }
            continue;
        }
        if ((ci.flags & 1u) == 0) continue; // Not a UWidget

        if (ci.scTag == SC_CharSelect && !IsArchetypeOrCDOFast(obj)) {
            g_activeCharSelectRef = MakeCachedObjRef(obj);
        }

        if (hideAll) {
            if (!IsArchetypeOrCDOFast(obj)) {
                const bool isReplayInfo = (ci.scTag == SC_ReplayInfo);
                RecordAndHideGeneral(obj, HF_HideAll | (isReplayInfo ? HF_ReplayInfo : HF_None), isReplayInfo);
            }
            continue;
        }

        // General screen-level HUD toggles
        if (ci.scTag != SC_Other) {
            if (ci.scTag == SC_GuideButton && hideGuide && !IsArchetypeOrCDOFast(obj)) {
#if HAS_GUIDE_BUTTON_HEADER
                auto* guide = static_cast<SDK::UWBP_UI_Guide_Button_C*>(obj);
                if (IsLikelyValidPtr(guide->HorizontalBox_206)) {
                    RecordAndHideGeneral(guide->HorizontalBox_206, HF_GuideText, false);
                }
                else {
                    RecordAndHideGeneral(obj, HF_GuideText, false);
                }
#else
                RecordAndHideGeneral(obj, HF_GuideText, false);
#endif
                continue;
            }
            if (ci.scTag == SC_GameMessage && hideMessages && !IsArchetypeOrCDOFast(obj)) {
                RecordAndHideGeneral(obj, HF_GameMessages, false);
                continue;
            }
            if (ci.scTag == SC_HudRoot && hideBattle && !IsArchetypeOrCDOFast(obj)) {
                RecordAndHideGeneral(obj, HF_BattleHud, false);
                continue;
            }
            if (ci.scTag == SC_ReplayInfo && hideReplayInfo && !IsArchetypeOrCDOFast(obj)) {
                RecordAndHideGeneral(obj, HF_ReplayInfo, true);
                continue;
            }
        }

        // Deterministic Battle Character Name discovery (cached for O(1) toggle/restore)
        if (needCharNameWork) {
            const uint8_t cnTag = LookupWidgetNameTag(GetFNameCompIdx(obj->Name));
            if (cnTag >= WT_Name1L && cnTag <= WT_OnlineIdTextR && !IsArchetypeOrCDOFast(obj)) {
                SDK::UObject* ownerHud = FindBattleHudAncestorFast(obj);
                if (ownerHud) {
                    const auto hudKey = reinterpret_cast<uintptr_t>(ownerHud);
                    auto& cw = g_cachedCharNameHuds[hudKey];
                    cw.hudRef = MakeCachedObjRef(ownerHud);
                    const CachedObjRef ref = MakeCachedObjRef(obj);
                    switch (cnTag) {
                    case WT_Name1L:        cw.name1[0] = ref; break;
                    case WT_Name1R:        cw.name1[1] = ref; break;
                    case WT_Name2L:        cw.name2[0] = ref; break;
                    case WT_Name2R:        cw.name2[1] = ref; break;
                    case WT_NamePlate2L:   cw.namePlate2[0] = ref; break;
                    case WT_NamePlate2R:   cw.namePlate2[1] = ref; break;
                    case WT_TbChNameL:     cw.tbChName[0] = ref; break;
                    case WT_TbChNameR:     cw.tbChName[1] = ref; break;
                    case WT_OnlineBaseL:   cw.onlineBase[0] = ref; break;
                    case WT_OnlineBaseR:   cw.onlineBase[1] = ref; break;
                    case WT_OnlineIdTextL: cw.onlineIdText[0] = ref; break;
                    case WT_OnlineIdTextR: cw.onlineIdText[1] = ref; break;
                    default: break;
                    }
                    continue;
                }
            }
        }

        // Character Select screen element discovery (WBP_UI_CharSelect_C & WBP_UI_CharSelect_SlotCUS_C only)
        if (charSelectFlags != 0) {
            const uint8_t csTag = LookupWidgetNameTag(GetFNameCompIdx(obj->Name));
            if (csTag >= WT_CSInfoL && csTag <= WT_CSPresetR) {
                const auto key = reinterpret_cast<uintptr_t>(obj);
                const auto it = g_cachedCharSelectHides.find(key);
                if (it != g_cachedCharSelectHides.end() && it->second.ref.index == obj->Index && (it->second.flagBit & hf) != 0) {
                    continue;
                }
                if (!IsArchetypeOrCDOFast(obj)) {
                    const uint8_t csAncestor = FindCharSelectAncestorTagFast(obj);
                    const uint32_t matchedFlag = ClassifyCharSelectTagFlag(csTag, csAncestor);
                    if (matchedFlag != HF_None && (matchedFlag & hf) != 0) {
                        RecordAndHideGranular(obj, matchedFlag, g_cachedCharSelectHides, g_charSelectSavedVis, false);
                    }
                }
                continue;
            }
        }

        // Granular Battle HUD & Makuai element discovery
        if (battleGranularFlags == 0 && makuaiGranularFlags == 0) continue;

        const uint8_t tag = LookupWidgetNameTag(GetFNameCompIdx(obj->Name));
        const bool isImg = (ci.flags & 2u) != 0;
        if (tag == WT_None && !isImg) continue;

        // Skip expensive texture/hierarchy classification if already cached for an active flag
        const auto key = reinterpret_cast<uintptr_t>(obj);
        if (battleGranularFlags != 0) {
            const auto it = g_cachedGranularHides.find(key);
            if (it != g_cachedGranularHides.end() && it->second.ref.index == obj->Index && (it->second.flagBit & hf) != 0) {
                continue;
            }
        }
        if (makuaiGranularFlags != 0) {
            const auto it = g_cachedMakuaiHides.find(key);
            if (it != g_cachedMakuaiHides.end() && it->second.ref.index == obj->Index && (it->second.flagBit & hf) != 0) {
                continue;
            }
        }

        if (IsArchetypeOrCDOFast(obj)) continue;

        SDK::UObject* battleHudAncestor = (battleGranularFlags != 0) ? FindBattleHudAncestorFast(obj) : nullptr;
        const bool inBattleHud = (battleHudAncestor != nullptr);
        const bool inPlayerHud = inBattleHud && (ClassifyScreenClass(battleHudAncestor) == SC_HudPlayer);
        const bool inMakuai = (!inBattleHud && makuaiGranularFlags != 0) && (FindMakuaiAncestorFast(obj) != nullptr);
        if (!inBattleHud && !inMakuai) continue;

        uint32_t matchedFlag = ClassifyWidgetTagFlag(tag, inBattleHud, inPlayerHud, inMakuai);
        if (matchedFlag == HF_None && isImg) {
            matchedFlag = ClassifyImageTextureFlag(obj, inBattleHud, inMakuai);
        }

        if (matchedFlag != HF_None && (matchedFlag & hf) != 0) {
            if (inBattleHud) {
                RecordAndHideGranular(obj, matchedFlag, g_cachedGranularHides, g_granularSavedVis);
            }
            else {
                RecordAndHideGranular(obj, matchedFlag, g_cachedMakuaiHides, g_makuaiSavedVis);
            }
        }
    }

    if (needCharNameWork) {
        ReconcileCachedCharNamesFast(hf, true);
    }

    if (muteCharSelectAudio) {
        SyncCachedCharSelectAudioFast(IsCharSelectScreenActive(), GetTickCount64(), true);
    }

    g_lastDiscoveredFlags |= hf;
    g_discoveryNeeded.store(false, std::memory_order_release);
    g_lastFullScanTick = GetTickCount64();
}

static void ApplyStateChangeOnGameThread(ULONGLONG now) {
    if (!g_gobjects || !g_widgetClass || !oProcessEvent) return;

    const uint32_t hf = g_hideFlagsFast.load(std::memory_order_relaxed);

    // 1. Instant O(1) toggle/restore on all cached widgets + debounced narration audio sync
    SyncCachedHidesFast(hf, false);
    SyncCachedGameMsgAudioFast((hf & HF_MuteGameMessageAudio) != 0, now);
    SyncCachedCharSelectAudioFast((hf & HF_CharSelectMuteAnnouncer) != 0 && IsCharSelectScreenActive(), now, false);

    // 2. Disabling mod requires zero GObjects scanning
    if (hf == HF_None) {
        g_pendingDelayedSweepTick = 0;
        return;
    }

    // 3. Only scan GObjects if new screen/widgets spawned or newly enabled flags haven't been discovered yet
    const bool needScan = g_discoveryNeeded.load(std::memory_order_acquire) ||
        ((hf & ~g_lastDiscoveredFlags) != 0);
    if (!needScan) {
        return;
    }

    // 4. Coalesce back-to-back discovery scans during rapid option toggling
    if (g_lastFullScanTick != 0 && (now - g_lastFullScanTick) < kMinFullScanIntervalMs) {
        const ULONGLONG due = g_lastFullScanTick + kMinFullScanIntervalMs;
        if (g_pendingDelayedSweepTick == 0 || due < g_pendingDelayedSweepTick) {
            g_pendingDelayedSweepTick = due;
        }
        return;
    }

    RunFullDiscoverySweepOnGameThread(hf);
}

static thread_local bool t_inHudHook = false;

static bool OnHudDisablerProcessEventBody(SDK::UObject* obj, SDK::UFunction* fn, void* params, ProcessEventFn origPE) {
    if (!g_nameIdsInitialized) {
        EnsureCachedNameIds();
    }

    const uint32_t hf = g_hideFlagsFast.load(std::memory_order_relaxed);

    // 0a. Drop cached widget pointers before UMG teardown / GC on screen transitions
    const bool isDestruct = (fn != nullptr) && IsDestructFunc(fn);
    if (isDestruct && obj && obj->Class && !obj->IsDefaultObject()) {
        const auto key = reinterpret_cast<uintptr_t>(obj);
        const uint8_t scTag = ClassifyScreenClass(obj);
        if (scTag == SC_HudPlayer || scTag == SC_HudRoot) {
            ClearBattleGranularCache();
        }
        else if (scTag == SC_Makuai) {
            ClearMakuaiCache();
        }
        else if (scTag == SC_CharSelect) {
            if (g_activeCharSelectRef.ptr == obj) {
                g_activeCharSelectRef.Clear();
            }
            ClearCharSelectCache();
            SyncCachedCharSelectAudioFast(false, GetTickCount64(), true);
        }
        else if (scTag == SC_CharSelectSlotCus) {
            ClearCharSelectPresetCache();
        }
        if (scTag == SC_HudRoot || scTag == SC_ReplayInfo || scTag == SC_GuideButton || scTag == SC_GameMessage) {
            g_cachedGeneralHides.erase(key);
            g_generalSavedVis.erase(key);
            g_discoveryNeeded.store(true, std::memory_order_release);
        }
    }

    // 0b. Intercept Replay Info animations/events + SetVisibility/SetRenderOpacity on hidden widgets (zero flicker)
    if (!isDestruct && hf != HF_None && obj && fn && obj->Class && !obj->IsDefaultObject()) {
        // Mute Battle Message / Character Select announcer narration when enabled
        if (((hf & HF_MuteGameMessageAudio) != 0 && ShouldBlockGameMessageAudioCall(fn, params)) ||
            ((hf & HF_CharSelectMuteAnnouncer) != 0 && IsCharSelectScreenActive() && ShouldBlockCharSelectAudioCall(fn, params))) {
            return true;
        }

        if ((hf & HF_ReplayInfo) != 0 && IsReplayInfoClass(obj->Class)) {
            if (fn == g_setVisibilityFunc && params && IsLikelyValidPtr(params)) {
                const auto key = reinterpret_cast<uintptr_t>(obj);
                auto& entry = g_cachedGeneralHides[key];
                entry.ref = MakeCachedObjRef(obj);
                entry.flagBit |= HF_ReplayInfo;
                entry.isReplayInfo = true;
                entry.currentlyHidden = true;

                const SDK::ESlateVisibility reqVis = *reinterpret_cast<const SDK::ESlateVisibility*>(params);
                if (!IsVisHiddenOrCollapsed(reqVis)) {
                    g_generalSavedVis[key] = reqVis;
                    SDK::ESlateVisibility collapsed = SDK::ESlateVisibility::Collapsed;
                    origPE(obj, fn, &collapsed);
                    return true;
                }
                else {
                    g_generalSavedVis.erase(key);
                    return false;
                }
            }
            origPE(obj, fn, params);
            RecordAndHideGeneral(obj, HF_ReplayInfo, true);
            return true;
        }

        if ((fn == g_setVisibilityFunc || fn == g_setRenderOpacityFunc) && params && IsLikelyValidPtr(params)) {
            const auto key = reinterpret_cast<uintptr_t>(obj);

            bool blockedByCharName = false;
            {
                const auto cnIt = g_cachedCharNameHides.find(key);
                if (cnIt != g_cachedCharNameHides.end() &&
                    cnIt->second.ref.index == obj->Index &&
                    (cnIt->second.flagBit & hf) != 0) {
                    blockedByCharName = true;
                }
            }
            if (!blockedByCharName && fn == g_setVisibilityFunc && (hf & (HF_CharNameL | HF_CharNameR)) != 0) {
                const SDK::ESlateVisibility reqVis = *reinterpret_cast<const SDK::ESlateVisibility*>(params);
                if (!IsVisHiddenOrCollapsed(reqVis)) {
                    const uint8_t cnTag = LookupWidgetNameTag(GetFNameCompIdx(obj->Name));
                    uint32_t cnFlag = HF_None;
                    if (cnTag == WT_Name1L || cnTag == WT_Name2L || cnTag == WT_NamePlate2L || cnTag == WT_TbChNameL) {
                        cnFlag = HF_CharNameL;
                    }
                    else if (cnTag == WT_Name1R || cnTag == WT_Name2R || cnTag == WT_NamePlate2R || cnTag == WT_TbChNameR) {
                        cnFlag = HF_CharNameR;
                    }
                    if (cnFlag != HF_None && (hf & cnFlag) != 0 && !IsArchetypeOrCDOFast(obj) && FindBattleHudAncestorFast(obj) != nullptr) {
                        auto& e = g_cachedCharNameHides[key];
                        e.ref = MakeCachedObjRef(obj);
                        e.flagBit = cnFlag;
                        e.currentlyHidden = true;
                        blockedByCharName = true;
                    }
                }
            }
            if (blockedByCharName) {
                if (fn == g_setVisibilityFunc) {
                    const SDK::ESlateVisibility reqVis = *reinterpret_cast<const SDK::ESlateVisibility*>(params);
                    const uint8_t cnTag = LookupWidgetNameTag(GetFNameCompIdx(obj->Name));
                    const bool isTbChName = (cnTag == WT_TbChNameL || cnTag == WT_TbChNameR);
                    if (!IsVisHiddenOrCollapsed(reqVis)) {
                        if (isTbChName) {
                            g_granularSavedVis[key] = reqVis;
                        }
                        SetWidgetOpacity(obj, 0.0f);
                        SDK::ESlateVisibility hiddenVis = SDK::ESlateVisibility::Hidden;
                        origPE(obj, fn, &hiddenVis);
                        return true;
                    }
                    else if (isTbChName) {
                        g_granularSavedVis.erase(key);
                    }
                }
                else {
                    const float reqOp = *reinterpret_cast<const float*>(params);
                    if (reqOp > 0.0f) {
                        float zero = 0.0f;
                        origPE(obj, fn, &zero);
                        return true;
                    }
                }
            }

            std::unordered_map<uintptr_t, SDK::ESlateVisibility>* targetSavedMap = nullptr;
            bool shouldBlock = false;
            bool touchOpacity = true;

            auto checkCache = [&](std::unordered_map<uintptr_t, CachedHideEntry>& cache,
                std::unordered_map<uintptr_t, SDK::ESlateVisibility>& saved) -> bool {
                    const auto it = cache.find(key);
                    if (it != cache.end() && it->second.ref.index == obj->Index && (it->second.flagBit & hf) != 0) {
                        it->second.currentlyHidden = true;
                        targetSavedMap = &saved;
                        return true;
                    }
                    return false;
                };

            if (checkCache(g_cachedGranularHides, g_granularSavedVis) ||
                checkCache(g_cachedMakuaiHides, g_makuaiSavedVis) ||
                checkCache(g_cachedGeneralHides, g_generalSavedVis)) {
                shouldBlock = true;
            }
            else if (checkCache(g_cachedCharSelectHides, g_charSelectSavedVis)) {
                shouldBlock = true;
                touchOpacity = false;
            }

            if (!shouldBlock && fn == g_setVisibilityFunc && (hf & HF_CharSelectMask) != 0) {
                const SDK::ESlateVisibility reqVis = *reinterpret_cast<const SDK::ESlateVisibility*>(params);
                if (!IsVisHiddenOrCollapsed(reqVis)) {
                    const uint8_t tag = LookupWidgetNameTag(GetFNameCompIdx(obj->Name));
                    if (tag >= WT_CSInfoL && tag <= WT_CSPresetR && !IsArchetypeOrCDOFast(obj)) {
                        const uint8_t csAncestor = FindCharSelectAncestorTagFast(obj);
                        const uint32_t matchedFlag = ClassifyCharSelectTagFlag(tag, csAncestor);
                        if (matchedFlag != HF_None && (matchedFlag & hf) != 0) {
                            targetSavedMap = &g_charSelectSavedVis;
                            auto& entry = g_cachedCharSelectHides[key];
                            entry.ref = MakeCachedObjRef(obj);
                            entry.flagBit |= matchedFlag;
                            entry.currentlyHidden = true;
                            shouldBlock = true;
                            touchOpacity = false;
                        }
                    }
                }
            }

            if (!shouldBlock && fn == g_setVisibilityFunc && (hf & HF_AnyTextureMask) != 0) {
                const SDK::ESlateVisibility reqVis = *reinterpret_cast<const SDK::ESlateVisibility*>(params);
                if (!IsVisHiddenOrCollapsed(reqVis)) {
                    const uint8_t tag = LookupWidgetNameTag(GetFNameCompIdx(obj->Name));
                    const bool isImg = IsImageFast(obj);
                    if ((tag != WT_None || isImg) && !IsArchetypeOrCDOFast(obj)) {
                        SDK::UObject* battleHudAncestor = ((hf & HF_BattleGranularMask) != 0) ? FindBattleHudAncestorFast(obj) : nullptr;
                        const bool inBattle = (battleHudAncestor != nullptr);
                        const bool inPlayerHud = inBattle && (ClassifyScreenClass(battleHudAncestor) == SC_HudPlayer);
                        const bool inMakuai = (!inBattle && (hf & HF_MakuaiGranularMask) != 0) && (FindMakuaiAncestorFast(obj) != nullptr);
                        if (inBattle || inMakuai) {
                            uint32_t matchedFlag = ClassifyWidgetTagFlag(tag, inBattle, inPlayerHud, inMakuai);
                            if (matchedFlag == HF_None && isImg) {
                                matchedFlag = ClassifyImageTextureFlag(obj, inBattle, inMakuai);
                            }
                            if (matchedFlag != HF_None && (matchedFlag & hf) != 0) {
                                auto& targetCache = inBattle ? g_cachedGranularHides : g_cachedMakuaiHides;
                                targetSavedMap = inBattle ? &g_granularSavedVis : &g_makuaiSavedVis;
                                auto& entry = targetCache[key];
                                entry.ref = MakeCachedObjRef(obj);
                                entry.flagBit |= matchedFlag;
                                entry.currentlyHidden = true;
                                shouldBlock = true;
                            }
                        }
                    }
                }
            }

            if (shouldBlock && targetSavedMap) {
                if (fn == g_setVisibilityFunc) {
                    const SDK::ESlateVisibility reqVis = *reinterpret_cast<const SDK::ESlateVisibility*>(params);
                    if (!IsVisHiddenOrCollapsed(reqVis)) {
                        (*targetSavedMap)[key] = reqVis;
                        if (touchOpacity) {
                            SetWidgetOpacity(obj, 0.0f);
                        }
                        SDK::ESlateVisibility hiddenVis = SDK::ESlateVisibility::Hidden;
                        origPE(obj, fn, &hiddenVis);
                        return true;
                    }
                    else {
                        targetSavedMap->erase(key);
                    }
                }
                else if (touchOpacity) {
                    const float reqOp = *reinterpret_cast<const float*>(params);
                    if (reqOp > 0.0f) {
                        float zero = 0.0f;
                        origPE(obj, fn, &zero);
                        return true;
                    }
                }
            }
        }
    }

    const ULONGLONG now = GetTickCount64();

    // 0c. Detect Tranquility Hide Player Names flag changes (throttled to 50 ms)
    if (g_lastTranqFlagCheckTick == 0 || (now - g_lastTranqFlagCheckTick >= 50)) {
        g_lastTranqFlagCheckTick = now;
        const uint32_t curTranqFlags = GetSharedTranqFlagsFast();
        if (curTranqFlags != g_lastSharedTranqFlags) {
            g_lastSharedTranqFlags = curTranqFlags;
            g_fastToggleDirty.store(true, std::memory_order_release);
            g_applyRequested.store(true, std::memory_order_release);
        }
    }

    auto isSequenceCallback = [&]() -> bool {
        return (obj && obj->Class && (ObjNameStartsWith(obj->Class, "UMGSequence") || ObjNameStartsWith(obj->Class, "MovieScene"))) ||
            (fn && (fn == g_stopAllAnimationsFunc || ObjNameStartsWith(fn, "OnAnimation")));
        };

    // 1. Instant O(1) toggle/restore + coalesced full/urgent discovery (deferred out of UMGSequence/MovieScene callbacks)
    const bool applyPending = g_applyRequested.load(std::memory_order_acquire);
    const bool urgentPending = g_urgentHideSweep.load(std::memory_order_acquire);
    const bool fastDirty = g_fastToggleDirty.load(std::memory_order_acquire);
    if ((applyPending || urgentPending || fastDirty) && !isSequenceCallback()) {
        if (applyPending && (g_lastFullScanTick == 0 || (now - g_lastFullScanTick >= kMinFullScanIntervalMs))) {
            g_applyRequested.store(false, std::memory_order_release);
            g_urgentHideSweep.store(false, std::memory_order_release);
            g_fastToggleDirty.store(false, std::memory_order_release);
            ApplyStateChangeOnGameThread(now);
            g_lastUrgentSweepTick = now;
            g_lastSweepTick = now;
        }
        else if (fastDirty && g_fastToggleDirty.exchange(false, std::memory_order_acq_rel)) {
            SyncCachedHidesFast(hf, false);
            SyncCachedGameMsgAudioFast((hf & HF_MuteGameMessageAudio) != 0, now);
            SyncCachedCharSelectAudioFast((hf & HF_CharSelectMuteAnnouncer) != 0 && IsCharSelectScreenActive(), now, false);
            if (hf == HF_None) {
                g_applyRequested.store(false, std::memory_order_release);
                g_urgentHideSweep.store(false, std::memory_order_release);
                g_pendingDelayedSweepTick = 0;
            }
            else if (!g_discoveryNeeded.load(std::memory_order_acquire) &&
                ((hf & ~g_lastDiscoveredFlags) == 0)) {
                g_applyRequested.store(false, std::memory_order_release);
            }
        }
        else if (urgentPending && (g_lastUrgentSweepTick == 0 || (now - g_lastUrgentSweepTick >= kUrgentSweepCoalesceMs))) {
            g_urgentHideSweep.store(false, std::memory_order_release);
            if (hf != HF_None) {
                RunFullDiscoverySweepOnGameThread(hf);
            }
            g_lastUrgentSweepTick = now;
            g_lastSweepTick = now;
        }
    }

    // 2. Scheduled post-Construct or coalesced delayed discovery sweep
    if (g_pendingDelayedSweepTick != 0 && now >= g_pendingDelayedSweepTick && !isSequenceCallback()) {
        g_pendingDelayedSweepTick = 0;
        if (hf != HF_None) {
            RunFullDiscoverySweepOnGameThread(hf);
            g_lastSweepTick = now;
        }
    }

    // 2b. Coalesced Game Message & Character Select audio unload/load sync (runs even when hf == HF_None so restore is never skipped)
    if (g_pendingAudioSyncTick != 0 && now >= g_pendingAudioSyncTick && !isSequenceCallback()) {
        g_pendingAudioSyncTick = 0;
        SyncCachedGameMsgAudioFast((hf & HF_MuteGameMessageAudio) != 0, now);
    }
    if (g_pendingCharSelectAudioSyncTick != 0 && now >= g_pendingCharSelectAudioSyncTick && !isSequenceCallback()) {
        g_pendingCharSelectAudioSyncTick = 0;
        SyncCachedCharSelectAudioFast((hf & HF_CharSelectMuteAnnouncer) != 0 && IsCharSelectScreenActive(), now, false);
    }

    // 3. O(1) cached-pointer anti-flicker guard
    EnforceCachedHidesFast(now);

    // 4. Low-frequency fallback sweep (every 2500 ms) + self-healing runtime refs
    if ((now - g_lastSweepTick >= kFallbackSweepIntervalMs) && !isSequenceCallback()) {
        g_lastSweepTick = now;
        if (HasMissingRuntimeRefs()) {
            const bool hadAkEventClass = (g_akAudioEventClass != nullptr);
            RefreshMissingRuntimeRefs();
            if (!hadAkEventClass && g_akAudioEventClass != nullptr) {
                std::memset(g_classInfoCache, 0, sizeof(g_classInfoCache));
            }
            if (!g_nameIdsInitialized) EnsureCachedNameIds();
        }
        if (hf != HF_None && (now - g_lastFullScanTick) >= kFallbackSweepIntervalMs) {
            RunFullDiscoverySweepOnGameThread(hf);
        }
    }

    // 5. Event-driven Construct & screen-update triggers (coalesced at 16 ms via g_urgentHideSweep)
    if (fn && obj && obj->Class && !obj->IsDefaultObject()) {
        if (IsConstructFunc(fn)) {
            const uint8_t scTag = ClassifyScreenClass(obj);
            if (scTag == SC_HudPlayer || scTag == SC_HudRoot ||
                scTag == SC_ReplayInfo || scTag == SC_GuideButton ||
                scTag == SC_GameMessage) {
                g_discoveryNeeded.store(true, std::memory_order_release);
                if (hf != HF_None) {
                    g_urgentHideSweep.store(true, std::memory_order_release);
                    g_pendingDelayedSweepTick = now + 120;
                }
            }
            else if (scTag == SC_Makuai) {
                ClearBattleGranularCache();
                g_discoveryNeeded.store(true, std::memory_order_release);
                if ((hf & HF_MakuaiGranularMask) != 0 || (hf & HF_HideAll) != 0 || (hf & HF_MuteGameMessageAudio) != 0) {
                    g_urgentHideSweep.store(true, std::memory_order_release);
                    g_pendingDelayedSweepTick = now + 200;
                }
            }
            else if (scTag == SC_CharSelect || scTag == SC_CharSelectSlotCus) {
                if (scTag == SC_CharSelect) {
                    g_activeCharSelectRef = MakeCachedObjRef(obj);
                }
                g_discoveryNeeded.store(true, std::memory_order_release);
                if ((hf & HF_CharSelectMask) != 0 || (hf & HF_CharSelectMuteAnnouncer) != 0 || (hf & HF_HideAll) != 0) {
                    g_urgentHideSweep.store(true, std::memory_order_release);
                    g_pendingDelayedSweepTick = now + 150;
                }
            }
        }
        else if (hf != HF_None && IsMakuaiOnSetPlayerInfoFunc(fn) && ClassifyScreenClass(obj) == SC_Makuai &&
            ((hf & HF_MakuaiGranularMask) != 0 || (hf & HF_HideAll) != 0)) {
            g_discoveryNeeded.store(true, std::memory_order_release);
            g_urgentHideSweep.store(true, std::memory_order_release);
        }
        else if ((hf & (HF_HeatChainL | HF_HeatChainR)) != 0 &&
            IsSetZoneChainVisFunc(fn) && ClassifyScreenClass(obj) == SC_HudPlayer) {
            g_urgentHideSweep.store(true, std::memory_order_release);
        }
        else if ((hf & (HF_CharSelectInfoL | HF_CharSelectInfoR)) != 0 &&
            IsCharSelectSetPlayerInfoVisFunc(fn) && ClassifyScreenClass(obj) == SC_CharSelect) {
            g_urgentHideSweep.store(true, std::memory_order_release);
        }
        else if ((hf & (HF_CharSelectPresetL | HF_CharSelectPresetR)) != 0 &&
            IsCharSelectShowSlotPanelFunc(fn) && ClassifyScreenClass(obj) == SC_CharSelectSlotCus) {
            g_discoveryNeeded.store(true, std::memory_order_release);
            g_urgentHideSweep.store(true, std::memory_order_release);
        }
        else if ((hf & HF_CharSelectMuteAnnouncer) != 0 &&
            IsCharSelectAudioTriggerFunc(fn) && ClassifyScreenClass(obj) == SC_CharSelect) {
            g_activeCharSelectRef = MakeCachedObjRef(obj);
            g_discoveryNeeded.store(true, std::memory_order_release);
            g_urgentHideSweep.store(true, std::memory_order_release);
        }
    }

    return false;
}

static bool __fastcall OnHudDisablerProcessEvent(SDK::UObject* obj, SDK::UFunction* fn, void* params, ProcessEventFn origPE) {
    if (t_inHudHook) return false;
    g_peAnyThreadHits.fetch_add(1, std::memory_order_relaxed);

    const DWORD curTid = GetCurrentThreadId();
    const DWORD gameTid = g_gameThreadId.load(std::memory_order_relaxed);
    if (gameTid != 0 && curTid != gameTid) {
        // Self-heal if g_gameThreadId latched onto a transient boot/overlay window thread:
        // UMG widgets only dispatch ProcessEvent on the true UE GameThread.
        if (g_peGameThreadHits.load(std::memory_order_relaxed) == 0 &&
            IsLikelyValidPtr(obj) && g_widgetClass && IsLikelyValidPtr(obj->Class) && obj->IsA(g_widgetClass)) {
            g_gameThreadId.store(curTid, std::memory_order_relaxed);
        }
        else {
            return false;
        }
    }

    g_peGameThreadHits.fetch_add(1, std::memory_order_relaxed);

    bool handled = false;
    t_inHudHook = true;
    __try {
        handled = OnHudDisablerProcessEventBody(obj, fn, params, origPE);
    }
    __finally {
        t_inHudHook = false;
    }
    return handled;
}

static void SetModEnabledState(bool newState) {
    g_isHidden.store(newState, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        SyncHideFlagsFast(g_cfg, newState);
    }
    g_statusToastSeq.fetch_add(1, std::memory_order_release);
    if (g_resolverReady.load(std::memory_order_acquire)) {
        if (g_peGameThreadHits.load(std::memory_order_relaxed) == 0) {
            TriggerProcessEventRecoveryAsync();
        }
        g_fastToggleDirty.store(true, std::memory_order_release);
        g_applyRequested.store(true, std::memory_order_release);
    }
}

// ------------------------- DirectX 12 + ImGui -------------------------

struct SrvHeapAllocator {
    ID3D12DescriptorHeap* heap = nullptr;
    D3D12_CPU_DESCRIPTOR_HANDLE cpuStart{};
    D3D12_GPU_DESCRIPTOR_HANDLE gpuStart{};
    UINT incSize = 0;
    std::vector<UINT> freeIndices;

    void Create(ID3D12Device* device, ID3D12DescriptorHeap* srvHeap, UINT capacity) {
        heap = srvHeap;
        cpuStart = heap->GetCPUDescriptorHandleForHeapStart();
        gpuStart = heap->GetGPUDescriptorHandleForHeapStart();
        incSize = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        freeIndices.clear();
        freeIndices.reserve(capacity);
        for (UINT i = capacity; i > 0; --i) freeIndices.push_back(i - 1);
    }

    void Alloc(D3D12_CPU_DESCRIPTOR_HANDLE* outCpu, D3D12_GPU_DESCRIPTOR_HANDLE* outGpu) {
        if (freeIndices.empty()) return;
        const UINT idx = freeIndices.back();
        freeIndices.pop_back();
        outCpu->ptr = cpuStart.ptr + static_cast<SIZE_T>(idx) * incSize;
        outGpu->ptr = gpuStart.ptr + static_cast<UINT64>(idx) * incSize;
    }

    void Free(D3D12_CPU_DESCRIPTOR_HANDLE cpu) {
        if (incSize == 0 || cpu.ptr < cpuStart.ptr) return;
        freeIndices.push_back(static_cast<UINT>((cpu.ptr - cpuStart.ptr) / incSize));
    }
};

struct FrameContext {
    ID3D12CommandAllocator* allocator = nullptr;
    ID3D12Resource* renderTarget = nullptr;
    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle{};
    UINT64 fenceValue = 0;
};

using PresentFn = HRESULT(__stdcall*)(IDXGISwapChain3*, UINT, UINT);
using ResizeBuffersFn = HRESULT(__stdcall*)(IDXGISwapChain3*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using ExecuteCommandListsFn = void(__stdcall*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);

static PresentFn oPresent = nullptr;
static ResizeBuffersFn oResizeBuffers = nullptr;
static ExecuteCommandListsFn oExecuteCommandLists = nullptr;
static std::atomic<WNDPROC> g_origWndProc{ nullptr };

static std::recursive_mutex g_dxMutex;
static std::atomic<ID3D12Device*> g_device{ nullptr };
static std::atomic<ID3D12CommandQueue*> g_commandQueue{ nullptr };
static IDXGISwapChain* g_swapChain = nullptr;
static ID3D12DescriptorHeap* g_rtvHeap = nullptr;
static ID3D12DescriptorHeap* g_srvHeap = nullptr;
static ID3D12GraphicsCommandList* g_cmdList = nullptr;
static ID3D12Fence* g_fence = nullptr;
static HANDLE g_fenceEvent = nullptr;
static UINT64 g_fenceValue = 0;
static SrvHeapAllocator g_srvAllocator;
static std::vector<FrameContext> g_frames;
static HWND g_hwnd = nullptr;
static std::atomic<bool> g_imguiReady{ false };
static bool g_recreateTargets = false;
static int g_imguiInitTries = 0;
static std::string g_pendingShellUrl;

static void WaitForGpuIdle() {
    ID3D12CommandQueue* queue = g_commandQueue.load(std::memory_order_acquire);
    if (!queue || !g_fence || !g_fenceEvent) return;
    const UINT64 target = ++g_fenceValue;
    if (SUCCEEDED(queue->Signal(g_fence, target))) {
        if (g_fence->GetCompletedValue() < target) {
            g_fence->SetEventOnCompletion(target, g_fenceEvent);
            WaitForSingleObject(g_fenceEvent, INFINITE);
        }
    }
}

static void ReleaseRenderTargets() {
    for (auto& f : g_frames) {
        if (f.renderTarget) {
            f.renderTarget->Release();
            f.renderTarget = nullptr;
        }
    }
}

static void CleanupPartialImGuiInit() {
    ReleaseRenderTargets();
    for (auto& f : g_frames) {
        if (f.allocator) {
            f.allocator->Release();
            f.allocator = nullptr;
        }
    }
    g_frames.clear();
    if (g_cmdList) { g_cmdList->Release();    g_cmdList = nullptr; }
    if (g_rtvHeap) { g_rtvHeap->Release();    g_rtvHeap = nullptr; }
    if (g_fence) { g_fence->Release();      g_fence = nullptr; }
    if (g_fenceEvent) { CloseHandle(g_fenceEvent); g_fenceEvent = nullptr; }
    if (g_srvHeap) { g_srvHeap->Release();    g_srvHeap = nullptr; }
}

static bool CreateRenderTargets(IDXGISwapChain3* swapChain) {
    ID3D12Device* dev = g_device.load(std::memory_order_acquire);
    if (!dev || !swapChain) return false;

    DXGI_SWAP_CHAIN_DESC sd{};
    if (FAILED(swapChain->GetDesc(&sd)) || sd.BufferCount == 0) return false;
    const UINT count = sd.BufferCount;

    ReleaseRenderTargets();

    if (g_frames.size() != count || !g_rtvHeap) {
        for (auto& f : g_frames) {
            if (f.allocator) {
                f.allocator->Release();
                f.allocator = nullptr;
            }
        }
        g_frames.clear();
        if (g_rtvHeap) {
            g_rtvHeap->Release();
            g_rtvHeap = nullptr;
        }

        D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{};
        rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        rtvDesc.NumDescriptors = count;
        rtvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        if (FAILED(dev->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&g_rtvHeap))) || !g_rtvHeap) {
            return false;
        }

        g_frames.resize(count);
        for (UINT i = 0; i < count; ++i) {
            if (FAILED(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&g_frames[i].allocator))) ||
                !g_frames[i].allocator) {
                for (auto& f : g_frames) {
                    if (f.allocator) { f.allocator->Release(); f.allocator = nullptr; }
                }
                g_frames.clear();
                g_rtvHeap->Release();
                g_rtvHeap = nullptr;
                return false;
            }
        }
    }

    const UINT rtvStep = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = g_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    for (UINT i = 0; i < count; ++i) {
        g_frames[i].rtvHandle = rtvHandle;
        if (FAILED(swapChain->GetBuffer(i, IID_PPV_ARGS(&g_frames[i].renderTarget))) || !g_frames[i].renderTarget) {
            ReleaseRenderTargets();
            return false;
        }
        dev->CreateRenderTargetView(g_frames[i].renderTarget, nullptr, rtvHandle);
        rtvHandle.ptr += rtvStep;
    }

    g_recreateTargets = false;
    return true;
}

static LRESULT CALLBACK hkWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_CLOSE || msg == WM_DESTROY) {
        FlushPendingConfigSync();
    }

    const bool anyUiOpen = g_menuOpen.load(std::memory_order_relaxed) ||
        g_firstTimeSetupOpen.load(std::memory_order_relaxed);
    const bool imguiReady = g_imguiReady.load(std::memory_order_acquire);

    bool typingInTextBox = false;
    if (anyUiOpen && imguiReady) {
        std::lock_guard<std::recursive_mutex> lock(g_dxMutex);
        typingInTextBox = ImGui::GetIO().WantTextInput;
    }

    if ((msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) && !(lParam & 0x40000000)) {
        const int target = g_rebindTarget.load(std::memory_order_relaxed);
        if (target != static_cast<int>(RebindTarget::None)) {
            if (wParam == VK_ESCAPE) {
                SetRebindTarget(RebindTarget::None);
                return 0;
            }
            if (IsModifierKey(wParam)) return 0;

            const KeyBind newBind{ static_cast<int>(wParam), GetCurrentModifiers() };
            bool updated = false;
            bool shouldSave = false;
            {
                std::lock_guard<std::mutex> lock(g_cfgMutex);
                if (target == static_cast<int>(RebindTarget::ToggleHud) && newBind != g_cfg.menuBind) {
                    g_cfg.toggleBind = newBind;
                    updated = true;
                }
                else if (target == static_cast<int>(RebindTarget::ToggleMenu) && newBind != g_cfg.toggleBind) {
                    g_cfg.menuBind = newBind;
                    updated = true;
                }
                shouldSave = updated && g_cfg.keybindsConfigured;
            }
            if (shouldSave) SaveConfig();
            SetRebindTarget(RebindTarget::None);
            return 0;
        }

        if (!g_firstTimeSetupOpen.load(std::memory_order_relaxed) &&
            !IsAnotherModRebinding() &&
            !typingInTextBox &&
            !IsModifierKey(wParam)) {
            const KeyBind pressed{ static_cast<int>(wParam), GetCurrentModifiers() };
            KeyBind menuBind{};
            KeyBind toggleBind{};
            bool allowToggleKey = true;
            {
                std::lock_guard<std::mutex> lock(g_cfgMutex);
                menuBind = g_cfg.menuBind;
                toggleBind = g_cfg.toggleBind;
                allowToggleKey = g_cfg.enableToggleKeybind;
            }

            if (pressed == menuBind) {
                g_menuOpen.store(!g_menuOpen.load(std::memory_order_relaxed), std::memory_order_relaxed);
                return 0;
            }
            if (allowToggleKey && pressed == toggleBind && g_resolverReady.load(std::memory_order_acquire)) {
                SetModEnabledState(!g_isHidden.load(std::memory_order_relaxed));
                return 0;
            }
        }
    }

    if (anyUiOpen && imguiReady) {
        bool captureMouse = false;
        bool captureKeyboard = false;
        {
            std::lock_guard<std::recursive_mutex> lock(g_dxMutex);
            ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam);
            const ImGuiIO& io = ImGui::GetIO();
            captureMouse = io.WantCaptureMouse;
            captureKeyboard = io.WantCaptureKeyboard;
        }
        switch (msg) {
        case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MBUTTONDBLCLK:
        case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: case WM_MOUSEMOVE:
            if (captureMouse) return TRUE;
            break;
        case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP:
        case WM_CHAR: case WM_SYSCHAR:
            if (captureKeyboard) return TRUE;
            break;
        default:
            break;
        }
    }

    WNDPROC prev = g_origWndProc.load(std::memory_order_acquire);
    return prev ? CallWindowProcW(prev, hwnd, msg, wParam, lParam)
        : DefWindowProcW(hwnd, msg, wParam, lParam);
}

static void HelpMarker(const char* desc) {
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    if (ImGui::BeginItemTooltip()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 35.0f);
        ImGui::TextUnformatted(desc);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

static void TextLink(const char* label, const char* url) {
    const ImVec4 linkCol = ImVec4(0.40f, 0.72f, 1.00f, 1.00f);
    const ImVec4 hoverCol = ImVec4(0.60f, 0.85f, 1.00f, 1.00f);

    ImGui::TextColored(linkCol, "%s", label);
    if (ImGui::IsItemHovered()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 max = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddLine(
            ImVec2(min.x, max.y),
            ImVec2(max.x, max.y),
            ImGui::GetColorU32(hoverCol)
        );
        if (ImGui::BeginItemTooltip()) {
            ImGui::TextUnformatted(url);
            ImGui::EndTooltip();
        }
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            g_pendingShellUrl = url;
        }
    }
}

static void PositionBadgeWindow(
    const ImGuiIO& io,
    BadgeAnchor anchor,
    int slot,
    float slotStride,
    int& customX,
    int& customY,
    bool draggableNow,
    bool& applyCustomPosOnce
) {
    constexpr float kMargin = 12.0f;
    if (anchor == BadgeAnchor::Custom) {
        if (customX < 0 || customY < 0) {
            customX = static_cast<int>(kMargin);
            customY = static_cast<int>(ClampFloat(io.DisplaySize.y - 52.0f, kMargin, io.DisplaySize.y - 20.0f));
            applyCustomPosOnce = true;
        }
        if (!draggableNow || applyCustomPosOnce) {
            const float cx = ClampFloat(static_cast<float>(customX), 0.0f, ClampFloat(io.DisplaySize.x - 40.0f, 0.0f, io.DisplaySize.x));
            const float cy = ClampFloat(static_cast<float>(customY), 0.0f, ClampFloat(io.DisplaySize.y - 20.0f, 0.0f, io.DisplaySize.y));
            ImGui::SetNextWindowPos(ImVec2(cx, cy), ImGuiCond_Always, ImVec2(0.0f, 0.0f));
            applyCustomPosOnce = false;
        }
        return;
    }

    const float stackOffset = static_cast<float>(slot) * slotStride;
    ImVec2 pos{};
    ImVec2 pivot{};
    switch (anchor) {
    case BadgeAnchor::BottomLeft:
        pos = ImVec2(kMargin, io.DisplaySize.y - kMargin - stackOffset);
        pivot = ImVec2(0.0f, 1.0f);
        break;
    case BadgeAnchor::BottomRight:
        pos = ImVec2(io.DisplaySize.x - kMargin, io.DisplaySize.y - kMargin - stackOffset);
        pivot = ImVec2(1.0f, 1.0f);
        break;
    case BadgeAnchor::TopLeft:
        pos = ImVec2(kMargin, kMargin + stackOffset);
        pivot = ImVec2(0.0f, 0.0f);
        break;
    case BadgeAnchor::TopRight:
        pos = ImVec2(io.DisplaySize.x - kMargin, kMargin + stackOffset);
        pivot = ImVec2(1.0f, 0.0f);
        break;
    default:
        break;
    }
    ImGui::SetNextWindowPos(pos, ImGuiCond_Always, pivot);
}

static void DrawOverlays() {
    ImGuiIO& io = ImGui::GetIO();
    const bool menuOpen = g_menuOpen.load(std::memory_order_relaxed);
    const bool setupOpen = g_firstTimeSetupOpen.load(std::memory_order_relaxed);
    const bool modEnabled = g_isHidden.load(std::memory_order_relaxed);
    const bool resolverReady = g_resolverReady.load(std::memory_order_acquire);
    const bool resolverDone = g_resolverDone.load(std::memory_order_acquire);
    io.MouseDrawCursor = menuOpen || setupOpen;

    if (menuOpen != g_wasMenuOpen) {
        g_applyBadgeCustomPosOnce = true;
        g_applyToastCustomPosOnce = true;
        if (!menuOpen) {
            g_unlockExperimentalHideAll = false;
            if (g_badgePosDirty || g_toastPosDirty) {
                SaveConfig();
                g_badgePosDirty = false;
                g_toastPosDirty = false;
            }
        }
        g_wasMenuOpen = menuOpen;
    }

    HudConfig snap{};
    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        snap = g_cfg;
    }

    const float slotStride = ImGui::GetTextLineHeight() + ImGui::GetStyle().WindowPadding.y * 2.0f + 8.0f;

    const uint64_t currentToastSeq = g_statusToastSeq.load(std::memory_order_acquire);
    if (currentToastSeq != g_lastHandledToastSeq) {
        g_lastHandledToastSeq = currentToastSeq;
        if (snap.showStatusToast) {
            g_toastStartTick = GetTickCount64();
            g_toastActive = true;
            if (snap.statusToastAnchor == static_cast<int>(StatusToastAnchor::SameAsStartupBadge)) {
                g_badgeExpired = true;
            }
        }
    }

    // 1. Startup confirmation badge
    float badgeAlpha = 1.0f;
    if (snap.showStartupBadge && !g_badgeExpired && resolverDone) {
        const ULONGLONG now = GetTickCount64();
        if (g_badgeStartTick == 0) g_badgeStartTick = now;
        const ULONGLONG totalMs = static_cast<ULONGLONG>(snap.startupBadgeSeconds) * 1000ULL;
        const ULONGLONG elapsed = now - g_badgeStartTick;
        if (elapsed >= totalMs) {
            g_badgeExpired = true;
        }
        else if (totalMs - elapsed < 1000ULL) {
            badgeAlpha = static_cast<float>(totalMs - elapsed) / 1000.0f;
        }
    }

    const bool toastSharesBadgePos = (snap.statusToastAnchor == static_cast<int>(StatusToastAnchor::SameAsStartupBadge));
    const bool showBadgePreview = menuOpen && snap.showStartupBadge && !(g_toastActive && toastSharesBadgePos);
    const bool showBadge = snap.showStartupBadge && (!g_badgeExpired || showBadgePreview);
    if (showBadgePreview) badgeAlpha = 1.0f;

    if (showBadge) {
        const auto anchor = static_cast<BadgeAnchor>(snap.badgeAnchor);
        const bool isCustom = (anchor == BadgeAnchor::Custom);
        const bool draggableNow = isCustom && menuOpen;

        int slot = 0;
        if (isCustom) ReleaseBadgeSlot();
        else slot = AcquireBadgeSlot(snap.badgeAnchor);

        int badgeX = snap.badgeCustomX;
        int badgeY = snap.badgeCustomY;
        PositionBadgeWindow(io, anchor, slot, slotStride,
            badgeX, badgeY, draggableNow, g_applyBadgeCustomPosOnce);
        if (badgeX != snap.badgeCustomX || badgeY != snap.badgeCustomY) {
            std::lock_guard<std::mutex> lock(g_cfgMutex);
            g_cfg.badgeCustomX = badgeX;
            g_cfg.badgeCustomY = badgeY;
            snap.badgeCustomX = badgeX;
            snap.badgeCustomY = badgeY;
        }

        ImGuiWindowFlags badgeFlags =
            ImGuiWindowFlags_NoDecoration |
            ImGuiWindowFlags_AlwaysAutoResize |
            ImGuiWindowFlags_NoSavedSettings |
            ImGuiWindowFlags_NoFocusOnAppearing |
            ImGuiWindowFlags_NoNav;
        if (!draggableNow) badgeFlags |= ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoMove;

        ImGui::SetNextWindowBgAlpha(0.72f * badgeAlpha);
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, badgeAlpha);
        if (ImGui::Begin("##HudDisablerStartupBadge", nullptr, badgeFlags)) {
            if (!resolverDone) {
                ImGui::Text("%s: Initializing...", kModName);
            }
            else if (resolverReady) {
                const std::string statusText = modEnabled ? BuildEnabledStatusText(snap) : std::string("DISABLED");
                if (draggableNow) {
                    ImGui::Text("%s: %s | [%s] Toggle | [%s] Menu  (Drag to move)",
                        kModName,
                        statusText.c_str(),
                        FormatKeyBind(snap.toggleBind).c_str(),
                        FormatKeyBind(snap.menuBind).c_str());
                }
                else {
                    ImGui::Text("%s: %s | [%s] Toggle | [%s] Menu",
                        kModName,
                        statusText.c_str(),
                        FormatKeyBind(snap.toggleBind).c_str(),
                        FormatKeyBind(snap.menuBind).c_str());
                }
            }
            else {
                ImGui::Text("%s Error: %s", kModName, g_resolverStatus);
            }

            if (draggableNow) {
                const ImVec2 curPos = ImGui::GetWindowPos();
                const int nx = static_cast<int>(ClampFloat(curPos.x, 0.0f, ClampFloat(io.DisplaySize.x - 40.0f, 0.0f, io.DisplaySize.x)));
                const int ny = static_cast<int>(ClampFloat(curPos.y, 0.0f, ClampFloat(io.DisplaySize.y - 20.0f, 0.0f, io.DisplaySize.y)));
                if (std::fabs(static_cast<float>(nx - snap.badgeCustomX)) >= 1.0f ||
                    std::fabs(static_cast<float>(ny - snap.badgeCustomY)) >= 1.0f) {
                        {
                            std::lock_guard<std::mutex> lock(g_cfgMutex);
                            g_cfg.badgeCustomX = nx;
                            g_cfg.badgeCustomY = ny;
                        }
                        snap.badgeCustomX = nx;
                        snap.badgeCustomY = ny;
                        g_badgePosDirty = true;
                }
                if (g_badgePosDirty && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    SaveConfig();
                    g_badgePosDirty = false;
                }
            }
        }
        ImGui::End();
        ImGui::PopStyleVar();
    }
    else {
        ReleaseBadgeSlot();
    }

    // 2. Enable/Disable status notification overlay
    float toastAlpha = 1.0f;
    if (g_toastActive) {
        const ULONGLONG now = GetTickCount64();
        const ULONGLONG totalMs = static_cast<ULONGLONG>(snap.statusToastSeconds) * 1000ULL;
        const ULONGLONG elapsed = now - g_toastStartTick;
        if (elapsed >= totalMs) {
            g_toastActive = false;
        }
        else if (totalMs - elapsed < 750ULL) {
            toastAlpha = static_cast<float>(totalMs - elapsed) / 750.0f;
        }
    }

    const bool showSeparateToastPreview = menuOpen && snap.showStatusToast && !toastSharesBadgePos;
    const bool showToast = snap.showStatusToast && (g_toastActive || showSeparateToastPreview);
    if (showSeparateToastPreview && !g_toastActive) toastAlpha = 1.0f;

    if (showToast) {
        BadgeAnchor effectiveAnchor = BadgeAnchor::BottomLeft;
        int curX = -1;
        int curY = -1;
        bool* applyOncePtr = nullptr;
        bool draggableNow = false;
        int slot = 0;

        if (toastSharesBadgePos) {
            effectiveAnchor = static_cast<BadgeAnchor>(snap.badgeAnchor);
            curX = snap.badgeCustomX;
            curY = snap.badgeCustomY;
            applyOncePtr = &g_applyBadgeCustomPosOnce;
            draggableNow = (effectiveAnchor == BadgeAnchor::Custom) && menuOpen;
            if (effectiveAnchor == BadgeAnchor::Custom) ReleaseToastSlot();
            else slot = AcquireToastSlot(static_cast<int>(effectiveAnchor));
        }
        else {
            effectiveAnchor = static_cast<BadgeAnchor>(snap.statusToastAnchor - 1);
            curX = snap.statusToastCustomX;
            curY = snap.statusToastCustomY;
            applyOncePtr = &g_applyToastCustomPosOnce;
            draggableNow = (effectiveAnchor == BadgeAnchor::Custom) && menuOpen;
            if (effectiveAnchor == BadgeAnchor::Custom) ReleaseToastSlot();
            else slot = AcquireToastSlot(static_cast<int>(effectiveAnchor));
        }

        const int origX = curX;
        const int origY = curY;
        PositionBadgeWindow(io, effectiveAnchor, slot, slotStride,
            curX, curY, draggableNow, *applyOncePtr);
        if (curX != origX || curY != origY) {
            std::lock_guard<std::mutex> lock(g_cfgMutex);
            if (toastSharesBadgePos) {
                g_cfg.badgeCustomX = curX;
                g_cfg.badgeCustomY = curY;
                snap.badgeCustomX = curX;
                snap.badgeCustomY = curY;
            }
            else {
                g_cfg.statusToastCustomX = curX;
                g_cfg.statusToastCustomY = curY;
                snap.statusToastCustomX = curX;
                snap.statusToastCustomY = curY;
            }
        }

        ImGuiWindowFlags toastFlags =
            ImGuiWindowFlags_NoDecoration |
            ImGuiWindowFlags_AlwaysAutoResize |
            ImGuiWindowFlags_NoSavedSettings |
            ImGuiWindowFlags_NoFocusOnAppearing |
            ImGuiWindowFlags_NoNav;
        if (!draggableNow) toastFlags |= ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoMove;

        ImGui::SetNextWindowBgAlpha(0.76f * toastAlpha);
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, toastAlpha);
        if (ImGui::Begin("##HudDisablerStatusToast", nullptr, toastFlags)) {
            if (modEnabled) {
                const std::string statusText = BuildEnabledStatusText(snap);
                if (draggableNow) {
                    ImGui::Text("%s: %s  (Drag to move)", kModName, statusText.c_str());
                }
                else {
                    ImGui::Text("%s: %s", kModName, statusText.c_str());
                }
            }
            else {
                if (draggableNow) ImGui::Text("%s: DISABLED  (Drag to move)", kModName);
                else ImGui::Text("%s: DISABLED", kModName);
            }

            if (draggableNow) {
                const ImVec2 winPos = ImGui::GetWindowPos();
                const int nx = static_cast<int>(ClampFloat(winPos.x, 0.0f, ClampFloat(io.DisplaySize.x - 40.0f, 0.0f, io.DisplaySize.x)));
                const int ny = static_cast<int>(ClampFloat(winPos.y, 0.0f, ClampFloat(io.DisplaySize.y - 20.0f, 0.0f, io.DisplaySize.y)));
                bool& dirtyRef = toastSharesBadgePos ? g_badgePosDirty : g_toastPosDirty;
                if (std::fabs(static_cast<float>(nx - curX)) >= 1.0f ||
                    std::fabs(static_cast<float>(ny - curY)) >= 1.0f) {
                        {
                            std::lock_guard<std::mutex> lock(g_cfgMutex);
                            if (toastSharesBadgePos) {
                                g_cfg.badgeCustomX = nx;
                                g_cfg.badgeCustomY = ny;
                            }
                            else {
                                g_cfg.statusToastCustomX = nx;
                                g_cfg.statusToastCustomY = ny;
                            }
                        }
                        dirtyRef = true;
                }
                if (dirtyRef && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    SaveConfig();
                    dirtyRef = false;
                }
            }
        }
        ImGui::End();
        ImGui::PopStyleVar();
    }
    else {
        ReleaseToastSlot();
    }

    // 3. First-Time Keybind Setup popup
    if (setupOpen) {
        const int slot = AcquireSetupSlot();
        const float offset = static_cast<float>(slot) * 40.0f;
        ImGui::SetNextWindowPos(
            ImVec2(io.DisplaySize.x * 0.5f + offset, io.DisplaySize.y * 0.5f + offset),
            ImGuiCond_FirstUseEver,
            ImVec2(0.5f, 0.5f)
        );
        ImGui::SetNextWindowSize(ImVec2(450.0f, 0.0f), ImGuiCond_FirstUseEver);

        if (ImGui::Begin("Tekken 8 HUD Disabler - First-Time Setup", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse)) {
            ImGui::TextWrapped("Set your shortcuts for Tekken 8 HUD Disabler. Supports single keys or modifier + key combinations (e.g. L-Ctrl + F8).");
            ImGui::TextDisabled("Use distinct shortcuts if multiple ASI mods are installed.");
            ImGui::Separator();

            const int target = g_rebindTarget.load(std::memory_order_relaxed);
            const std::string heldMods = (target != static_cast<int>(RebindTarget::None))
                ? FormatModifiers(GetCurrentModifiers()) : "";

            if (target == static_cast<int>(RebindTarget::ToggleHud)) {
                std::string prompt = "Enable/Disable Mod: " + heldMods + "Press key... (ESC to cancel)";
                ImGui::Button(prompt.c_str());
            }
            else {
                std::string label = "Enable/Disable Mod Shortcut: " + FormatKeyBind(snap.toggleBind) + " (Click to Rebind)";
                if (ImGui::Button(label.c_str())) SetRebindTarget(RebindTarget::ToggleHud);
            }
            HelpMarker("The key or shortcut pressed to toggle your selected HUD options.");

            if (target == static_cast<int>(RebindTarget::ToggleMenu)) {
                std::string prompt = "Overlay Menu: " + heldMods + "Press key... (ESC to cancel)";
                ImGui::Button(prompt.c_str());
            }
            else {
                std::string label = "Overlay Menu Shortcut: " + FormatKeyBind(snap.menuBind) + " (Click to Rebind)";
                if (ImGui::Button(label.c_str())) SetRebindTarget(RebindTarget::ToggleMenu);
            }

            ImGui::Separator();

            if (ImGui::Button("Save & Continue")) {
                SetRebindTarget(RebindTarget::None);
                {
                    std::lock_guard<std::mutex> lock(g_cfgMutex);
                    g_cfg.keybindsConfigured = true;
                }
                SaveConfig();
                g_firstTimeSetupOpen.store(false, std::memory_order_relaxed);
                ReleaseSetupSlot();
            }
            ImGui::SameLine();
            if (ImGui::Button("Reset Defaults (F8 / L-Ctrl + F8)")) {
                std::lock_guard<std::mutex> lock(g_cfgMutex);
                g_cfg.toggleBind = { VK_F8, MOD_NONE };
                g_cfg.menuBind = { VK_F8, MOD_LCTRL };
            }
        }
        ImGui::End();
    }
    else {
        ReleaseSetupSlot();
    }

    // 4. Settings GUI window (with progressive disclosure)
    if (menuOpen) {
        bool open = true;
        ImGui::SetNextWindowSize(ImVec2(430.0f, 0.0f), ImGuiCond_FirstUseEver);
        if (ImGui::Begin(kModName, &open, ImGuiWindowFlags_AlwaysAutoResize)) {
            bool hudOptionsChanged = false;
            bool configChanged = false;

            static constexpr const char* kTargetLabels[] = {
                "Left Player (P1)",
                "Right Player (P2)",
                "Both Players"
            };

            auto drawTargetCombo = [&](const char* label, const char* id, int& targetVal, const char* tip) {
                ImGui::Indent(16.0f);
                int idx = targetVal - 1;
                ImGui::SetNextItemWidth(180.0f);
                std::string fullLabel = std::string(label) + "##" + id;
                if (ImGui::Combo(fullLabel.c_str(), &idx, kTargetLabels, 3)) {
                    targetVal = idx + 1;
                    hudOptionsChanged = true;
                }
                HelpMarker(tip);
                ImGui::Unindent(16.0f);
                };

            // --- Primary Controls ---
            bool enabledBox = modEnabled;
            ImGui::BeginDisabled(!resolverReady);
            if (ImGui::Checkbox("Enable Mod", &enabledBox)) {
                SetModEnabledState(enabledBox);
            }
            ImGui::EndDisabled();
            HelpMarker("Enables or disables hiding your selected HUD elements.");

            if (ImGui::Checkbox("Enable Mod on Launch", &snap.enableOnLaunch)) configChanged = true;
            HelpMarker("Automatically enables HUD Disabler when Tekken 8 starts.");

            ImGui::Separator();

            // --- Collapsible Section 1: General HUD (Open by default) ---
            if (ImGui::CollapsingHeader("General HUD", ImGuiTreeNodeFlags_DefaultOpen)) {
                if (ImGui::Checkbox("Disable Battle HUD", &snap.disableBattleHud)) hudOptionsChanged = true;
                HelpMarker("Hides the main gameplay HUD (health bars, Heat gauges, timer, portraits, names, ranks, win streaks, and version info).");

                if (ImGui::Checkbox("Disable Replay Playback Icons", &snap.disableReplayInfo)) hudOptionsChanged = true;
                HelpMarker("Hides the replay playback status icons shown during replays (such as play, pause, previous, next).");

                if (ImGui::Checkbox("Disable Game Messages", &snap.disableGameMessages)) hudOptionsChanged = true;
                HelpMarker("Hides Battle Messages (Round 1, Round 2, You Win, etc).");
                if (snap.disableGameMessages) {
                    ImGui::Indent(16.0f);
                    if (ImGui::Checkbox("Mute Announcer (Game Messages)", &snap.muteGameMessageAudio)) hudOptionsChanged = true;
                    HelpMarker("Mutes the announcer voice lines tied to Battle Messages (Round, Fight, KO, Great, Perfect, Time Up, Draw, You Win/Lose).");
                    ImGui::Unindent(16.0f);
                }

                if (ImGui::Checkbox("Disable Guide Text", &snap.disableGuideText)) hudOptionsChanged = true;
                HelpMarker("Removes guide text info (button prompts at the bottom).");

                if (ImGui::TreeNode("Experimental (Not Recommended)")) {
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.72f, 0.28f, 1.0f));
                    ImGui::TextWrapped("Warning: Enabling Hide All HUD can leave UI/HUD elements stuck until you restart the game.");
                    ImGui::PopStyleColor();

                    ImGui::Checkbox("Unlock Hide All HUD", &g_unlockExperimentalHideAll);
                    ImGui::BeginDisabled(!g_unlockExperimentalHideAll && !snap.hideAllHud);
                    if (ImGui::Checkbox("Hide All HUD (Experimental)", &snap.hideAllHud)) hudOptionsChanged = true;
                    ImGui::EndDisabled();
                    HelpMarker("Not recommended. Hides every HUD element including menus. Restart the game if any UI/HUD elements fail to show or hide properly afterward.");
                    ImGui::TreePop();
                }
            }

            // --- Collapsible Section 2: Battle HUD Elements (Open by default) ---
            if (ImGui::CollapsingHeader("Battle HUD Elements", ImGuiTreeNodeFlags_DefaultOpen)) {
                if (ImGui::Checkbox("Hide Player Indicator", &snap.hidePlayerIndicator)) hudOptionsChanged = true;
                HelpMarker("Hides the P1/P2, YOU, CPU, and Ghost indicator guides in Battle.");
                if (snap.hidePlayerIndicator) {
                    drawTargetCombo("Target Player", "PlayerIndicator", snap.targetPlayerIndicator,
                        "Choose which player side's indicator guide to hide.");
                }

                if (ImGui::Checkbox("Hide Character Portrait", &snap.hideCharPortrait)) hudOptionsChanged = true;
                HelpMarker("Hides the character portrait (and the Heat Chain Indicator behind it) next to the health bar in Battle.");
                if (snap.hideCharPortrait) {
                    drawTargetCombo("Target Player", "CharPortrait", snap.targetCharPortrait,
                        "Choose which player side's character portrait to hide.");
                }

                if (ImGui::Checkbox("Hide Heat Chain Indicator", &snap.hideHeatChain)) hudOptionsChanged = true;
                HelpMarker("Hides the chains behind the character portrait on the health bar. Also hidden automatically when Hide Character Portrait is enabled.");
                if (snap.hideHeatChain) {
                    drawTargetCombo("Target Player", "HeatChain", snap.targetHeatChain,
                        "Choose which player side's Heat Chain Indicator to hide.");
                }

                if (ImGui::Checkbox("Hide Character Name (Battle Only)", &snap.hideBattleCharName)) hudOptionsChanged = true;
                HelpMarker("Hides the character name next to the health bar in Battle/Replays only (does not affect Character Select or Loading Screen).");
                if (snap.hideBattleCharName) {
                    drawTargetCombo("Target Player", "BattleCharName", snap.targetBattleCharName,
                        "Choose which player side's character name to hide in Battle.");
                }

                if (ImGui::Checkbox("Hide Health Bar Customization", &snap.hideHealthGaugeCustom)) hudOptionsChanged = true;
                HelpMarker("Hides customized health gauge frame overlays in Battle.");
                if (snap.hideHealthGaugeCustom) {
                    drawTargetCombo("Target Player", "HealthGauge", snap.targetHealthGaugeCustom,
                        "Choose which player side's health gauge customization to hide.");
                }
            }

            // --- Collapsible Section 3: Loading Screen (Makuai) (Open by default) ---
            if (ImGui::CollapsingHeader("Loading Screen (Makuai)", ImGuiTreeNodeFlags_DefaultOpen)) {
                if (ImGui::Checkbox("Hide Character Loading Panel", &snap.hideMakuaiPanel)) hudOptionsChanged = true;
                HelpMarker("Hides the character art panel on the Loading Screen.");
                if (snap.hideMakuaiPanel) {
                    drawTargetCombo("Target Player", "MakuaiPanel", snap.targetMakuaiPanel,
                        "Choose which player side's loading panel to hide.");
                }

                if (ImGui::Checkbox("Hide Stylized Character Name", &snap.hideMakuaiName)) hudOptionsChanged = true;
                HelpMarker("Hides the stylized Harukaze background character name on the Loading Screen.");
                if (snap.hideMakuaiName) {
                    drawTargetCombo("Target Player", "MakuaiName", snap.targetMakuaiName,
                        "Choose which player side's stylized loading screen name to hide.");
                }

                if (ImGui::Checkbox("Hide Player Info Panel Customization", &snap.hideMakuaiInfoPanel)) hudOptionsChanged = true;
                HelpMarker("Hides customized Player Information Panel frames on the Loading Screen.");
                if (snap.hideMakuaiInfoPanel) {
                    drawTargetCombo("Target Player", "MakuaiInfoPanel", snap.targetMakuaiInfoPanel,
                        "Choose which player side's Player Info Panel customization to hide.");
                }
            }

            // --- Collapsible Section 4: Character Select ---
            if (ImGui::CollapsingHeader("Character Select")) {
                if (ImGui::Checkbox("Hide Character Info", &snap.hideCharSelectInfo)) hudOptionsChanged = true;
                HelpMarker("Hides the character name, rank icon, and bio panel on the Character Select screen.");
                if (snap.hideCharSelectInfo) {
                    drawTargetCombo("Target Player", "CharSelectInfo", snap.targetCharSelectInfo,
                        "Choose which player side's character info panel to hide on Character Select.");
                }

                if (ImGui::Checkbox("Hide Roster Grid", &snap.hideCharSelectRoster)) hudOptionsChanged = true;
                HelpMarker("Hides the center character portrait grid on the Character Select screen.");

                if (ImGui::Checkbox("Hide Preset Selection", &snap.hideCharSelectPreset)) hudOptionsChanged = true;
                HelpMarker("Hides the top costume preset selection panels on the Character Select screen.");
                if (snap.hideCharSelectPreset) {
                    drawTargetCombo("Target Player", "CharSelectPreset", snap.targetCharSelectPreset,
                        "Choose which player side's preset selection panel to hide on Character Select.");
                }

                if (ImGui::Checkbox("Mute Announcer (Character Select)", &snap.muteCharSelectAnnouncer)) hudOptionsChanged = true;
                HelpMarker("Mutes the announcer character name callout when selecting a character on the Character Select screen.");
            }

            // --- Collapsible Section 5: Notifications ---
            if (ImGui::CollapsingHeader("Notifications")) {
                ImGui::TextDisabled("Startup Confirmation Badge");

                if (ImGui::Checkbox("Show Startup Badge", &snap.showStartupBadge)) configChanged = true;
                if (ImGui::SliderInt("Badge Duration (sec)", &snap.startupBadgeSeconds, 1, 15)) configChanged = true;

                static constexpr const char* kAnchorLabels[] = {
                    "Bottom-Left (Auto-Stack)",
                    "Bottom-Right (Auto-Stack)",
                    "Top-Left (Auto-Stack)",
                    "Top-Right (Auto-Stack)",
                    "Custom (Draggable)"
                };
                if (ImGui::Combo("Badge Position", &snap.badgeAnchor, kAnchorLabels, 5)) {
                    ReleaseBadgeSlot();
                    if (snap.badgeAnchor == static_cast<int>(BadgeAnchor::Custom)) g_applyBadgeCustomPosOnce = true;
                    configChanged = true;
                }

                if (snap.badgeAnchor == static_cast<int>(BadgeAnchor::Custom)) {
                    if (ImGui::Button("Reset Custom Badge Position")) {
                        snap.badgeCustomX = 12;
                        snap.badgeCustomY = static_cast<int>(ClampFloat(io.DisplaySize.y - 52.0f, 12.0f, io.DisplaySize.y - 20.0f));
                        g_applyBadgeCustomPosOnce = true;
                        configChanged = true;
                    }
                }

                ImGui::Separator();
                ImGui::TextDisabled("Enable/Disable Status Overlay");

                if (ImGui::Checkbox("Show Status on Enable/Disable", &snap.showStatusToast)) configChanged = true;
                if (ImGui::SliderInt("Status Duration (sec)", &snap.statusToastSeconds, 1, 15)) configChanged = true;

                static constexpr const char* kToastAnchorLabels[] = {
                    "Same as Startup Badge",
                    "Bottom-Left (Auto-Stack)",
                    "Bottom-Right (Auto-Stack)",
                    "Top-Left (Auto-Stack)",
                    "Top-Right (Auto-Stack)",
                    "Custom (Draggable)"
                };
                if (ImGui::Combo("Status Position", &snap.statusToastAnchor, kToastAnchorLabels, 6)) {
                    ReleaseToastSlot();
                    if (snap.statusToastAnchor == static_cast<int>(StatusToastAnchor::Custom)) g_applyToastCustomPosOnce = true;
                    configChanged = true;
                }
                HelpMarker("Follows the Startup Badge position by default, or select an independent corner/custom draggable position.");

                if (snap.statusToastAnchor == static_cast<int>(StatusToastAnchor::Custom)) {
                    if (ImGui::Button("Reset Custom Status Position")) {
                        snap.statusToastCustomX = 12;
                        snap.statusToastCustomY = static_cast<int>(ClampFloat(io.DisplaySize.y - 92.0f, 12.0f, io.DisplaySize.y - 20.0f));
                        g_applyToastCustomPosOnce = true;
                        configChanged = true;
                    }
                }
            }

            // --- Collapsible Section 6: Shortcuts ---
            if (ImGui::CollapsingHeader("Shortcuts")) {
                if (ImGui::Checkbox("Enable Mod Toggle Keybind", &snap.enableToggleKeybind)) configChanged = true;

                const int target = g_rebindTarget.load(std::memory_order_relaxed);
                const std::string heldMods = (target != static_cast<int>(RebindTarget::None))
                    ? FormatModifiers(GetCurrentModifiers()) : "";

                if (target == static_cast<int>(RebindTarget::ToggleHud)) {
                    std::string prompt = "Enable/Disable Mod: " + heldMods + "Press key... (ESC to cancel)";
                    ImGui::Button(prompt.c_str());
                }
                else {
                    std::string label = "Enable/Disable Mod Shortcut: " + FormatKeyBind(snap.toggleBind) + " (Rebind)";
                    if (ImGui::Button(label.c_str())) SetRebindTarget(RebindTarget::ToggleHud);
                }
                HelpMarker("The key or shortcut pressed to toggle your selected HUD options.");

                if (target == static_cast<int>(RebindTarget::ToggleMenu)) {
                    std::string prompt = "Overlay Menu: " + heldMods + "Press key... (ESC to cancel)";
                    ImGui::Button(prompt.c_str());
                }
                else {
                    std::string label = "Overlay Menu Shortcut: " + FormatKeyBind(snap.menuBind) + " (Rebind)";
                    if (ImGui::Button(label.c_str())) SetRebindTarget(RebindTarget::ToggleMenu);
                }

                if (ImGui::Button("Reset Shortcuts (F8 / L-Ctrl + F8)")) {
                    snap.toggleBind = { VK_F8, MOD_NONE };
                    snap.menuBind = { VK_F8, MOD_LCTRL };
                    configChanged = true;
                }
            }

            // --- Footer (Error state & Credits) ---
            if (resolverDone && !resolverReady) {
                ImGui::Separator();
                ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "Error: %s", g_resolverStatus);
            }

            ImGui::Separator();
            ImGui::TextDisabled("Credits:");
            ImGui::SameLine(0.0f, 4.0f);
            TextLink("Koenji", "https://github.com/koenjicode/TK8-HudDisabler");
            ImGui::SameLine(0.0f, 4.0f);
            ImGui::TextDisabled("(Original)");
            ImGui::SameLine(0.0f, 6.0f);
            {
                const ImVec2 p = ImGui::GetCursorScreenPos();
                const float r = 1.8f;
                const float cy = p.y + ImGui::GetTextLineHeight() * 0.5f;
                ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x + r, cy), r, ImGui::GetColorU32(ImGuiCol_TextDisabled));
                ImGui::Dummy(ImVec2(r * 2.0f, ImGui::GetTextLineHeight()));
            }
            ImGui::SameLine(0.0f, 6.0f);
            TextLink("corkgp", "https://corkgp.carrd.co/");
            ImGui::SameLine(0.0f, 4.0f);
            ImGui::TextDisabled("(ASI Port)");

            if (hudOptionsChanged || configChanged) {
                {
                    std::lock_guard<std::mutex> lock(g_cfgMutex);
                    g_cfg = snap;
                }
                SaveConfig();
                if (hudOptionsChanged && modEnabled && resolverReady) {
                    if (g_peGameThreadHits.load(std::memory_order_relaxed) == 0) {
                        TriggerProcessEventRecoveryAsync();
                    }
                    g_fastToggleDirty.store(true, std::memory_order_release);
                    g_applyRequested.store(true, std::memory_order_release);
                }
            }
        }
        ImGui::End();

        if (!open) g_menuOpen.store(false, std::memory_order_relaxed);
    }
}

static void EnsureWndProcHooked(HWND hwnd) {
    if (!hwnd || g_origWndProc.load(std::memory_order_acquire)) return;
    WNDPROC curProc = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(hwnd, GWLP_WNDPROC));
    if (curProc && curProc != hkWndProc) {
        g_origWndProc.store(curProc, std::memory_order_release);
        WNDPROC prevProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(hkWndProc))
            );
        if (prevProc && prevProc != hkWndProc) {
            g_origWndProc.store(prevProc, std::memory_order_release);
        }
    }
}

static bool InitImGuiDX12(IDXGISwapChain3* swapChain) {
    ID3D12Device* dev = g_device.load(std::memory_order_acquire);
    ID3D12CommandQueue* queue = g_commandQueue.load(std::memory_order_acquire);
    if (!dev || !queue || g_imguiInitTries >= 5) return false;

    DXGI_SWAP_CHAIN_DESC sd{};
    if (FAILED(swapChain->GetDesc(&sd)) || sd.BufferCount == 0 || !sd.OutputWindow) return false;

    HWND expectedHwnd = g_unrealHwnd.load(std::memory_order_relaxed);
    if (expectedHwnd && sd.OutputWindow != expectedHwnd) return false;

    ++g_imguiInitTries;

    g_hwnd = sd.OutputWindow;
    const DWORD hwndTid = GetWindowThreadProcessId(g_hwnd, nullptr);
    if (hwndTid != 0) {
        g_gameThreadId.store(hwndTid, std::memory_order_relaxed);
    }

    D3D12_DESCRIPTOR_HEAP_DESC srvDesc{};
    srvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvDesc.NumDescriptors = 64;
    srvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(dev->CreateDescriptorHeap(&srvDesc, IID_PPV_ARGS(&g_srvHeap))) || !g_srvHeap) {
        CleanupPartialImGuiInit();
        return false;
    }
    g_srvAllocator.Create(dev, g_srvHeap, 64);

    if (!CreateRenderTargets(swapChain) || g_frames.empty() || !g_frames[0].allocator) {
        CleanupPartialImGuiInit();
        return false;
    }

    if (FAILED(dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_frames[0].allocator, nullptr, IID_PPV_ARGS(&g_cmdList))) || !g_cmdList) {
        CleanupPartialImGuiInit();
        return false;
    }
    g_cmdList->Close();

    if (FAILED(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g_fence))) || !g_fence) {
        CleanupPartialImGuiInit();
        return false;
    }
    g_fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!g_fenceEvent) {
        CleanupPartialImGuiInit();
        return false;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    ImGui::GetIO().IniFilename = nullptr;

    if (!ImGui_ImplWin32_Init(g_hwnd)) {
        ImGui::DestroyContext();
        CleanupPartialImGuiInit();
        return false;
    }

    ImGui_ImplDX12_InitInfo initInfo{};
    initInfo.Device = dev;
    initInfo.CommandQueue = queue;
    initInfo.NumFramesInFlight = static_cast<int>(sd.BufferCount);
    initInfo.RTVFormat = sd.BufferDesc.Format;
    initInfo.DSVFormat = DXGI_FORMAT_UNKNOWN;
    initInfo.SrvDescriptorHeap = g_srvHeap;
    initInfo.UserData = &g_srvAllocator;
    initInfo.SrvDescriptorAllocFn = [](ImGui_ImplDX12_InitInfo* info, D3D12_CPU_DESCRIPTOR_HANDLE* outCpu, D3D12_GPU_DESCRIPTOR_HANDLE* outGpu) {
        static_cast<SrvHeapAllocator*>(info->UserData)->Alloc(outCpu, outGpu);
        };
    initInfo.SrvDescriptorFreeFn = [](ImGui_ImplDX12_InitInfo* info, D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE) {
        static_cast<SrvHeapAllocator*>(info->UserData)->Free(cpu);
        };

    if (!ImGui_ImplDX12_Init(&initInfo)) {
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        CleanupPartialImGuiInit();
        return false;
    }

    g_swapChain = swapChain;
    g_imguiReady.store(true, std::memory_order_release);
    return true;
}

static void __stdcall hkExecuteCommandLists(ID3D12CommandQueue* queue, UINT numLists, ID3D12CommandList* const* lists) {
    ID3D12Device* dev = g_device.load(std::memory_order_acquire);
    if (!g_commandQueue.load(std::memory_order_acquire) && dev && queue &&
        queue->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT) {
        ID3D12Device* qDev = nullptr;
        if (SUCCEEDED(queue->GetDevice(IID_PPV_ARGS(&qDev)))) {
            bool sameDev = (qDev == dev);
            if (!sameDev) {
                IUnknown* unkA = nullptr;
                IUnknown* unkB = nullptr;
                if (SUCCEEDED(qDev->QueryInterface(IID_PPV_ARGS(&unkA))) &&
                    SUCCEEDED(dev->QueryInterface(IID_PPV_ARGS(&unkB)))) {
                    sameDev = (unkA == unkB);
                }
                if (unkA) unkA->Release();
                if (unkB) unkB->Release();
            }
            if (sameDev) {
                ID3D12CommandQueue* expected = nullptr;
                if (g_commandQueue.compare_exchange_strong(expected, queue, std::memory_order_release)) {
                    queue->AddRef();
                }
            }
            qDev->Release();
        }
    }
    oExecuteCommandLists(queue, numLists, lists);
}

static HRESULT __stdcall hkResizeBuffers(IDXGISwapChain3* swapChain, UINT bufferCount, UINT width, UINT height, DXGI_FORMAT newFormat, UINT flags) {
    {
        std::lock_guard<std::recursive_mutex> lock(g_dxMutex);
        if (g_imguiReady.load(std::memory_order_acquire) && (!g_swapChain || swapChain == g_swapChain)) {
            WaitForGpuIdle();
            ReleaseRenderTargets();
            g_recreateTargets = true;
        }
    }
    return oResizeBuffers(swapChain, bufferCount, width, height, newFormat, flags);
}

static HRESULT __stdcall hkPresent(IDXGISwapChain3* swapChain, UINT syncInterval, UINT flags) {
    HWND hwndToHook = nullptr;
    std::string urlToOpen;
    {
        std::lock_guard<std::recursive_mutex> lock(g_dxMutex);

        if (!g_swapChain || swapChain == g_swapChain) {
            if (!g_device.load(std::memory_order_acquire)) {
                DXGI_SWAP_CHAIN_DESC sd{};
                HWND expectedHwnd = g_unrealHwnd.load(std::memory_order_relaxed);
                if (SUCCEEDED(swapChain->GetDesc(&sd)) && (!expectedHwnd || sd.OutputWindow == expectedHwnd)) {
                    ID3D12Device* dev = nullptr;
                    if (SUCCEEDED(swapChain->GetDevice(IID_PPV_ARGS(&dev))) && dev) {
                        ID3D12Device* expectedDev = nullptr;
                        if (!g_device.compare_exchange_strong(expectedDev, dev, std::memory_order_release)) {
                            dev->Release();
                        }
                    }
                }
            }

            if (!g_imguiReady.load(std::memory_order_acquire)) {
                if (g_device.load(std::memory_order_acquire) && g_commandQueue.load(std::memory_order_acquire)) {
                    InitImGuiDX12(swapChain);
                }
            }
            else if (g_recreateTargets) {
                CreateRenderTargets(swapChain);
            }

            if (g_imguiReady.load(std::memory_order_acquire) && g_hwnd && !g_origWndProc.load(std::memory_order_acquire)) {
                hwndToHook = g_hwnd;
            }

            ID3D12CommandQueue* queue = g_commandQueue.load(std::memory_order_acquire);
            if (g_imguiReady.load(std::memory_order_acquire) && queue && !g_frames.empty() && g_cmdList && g_fence && g_fenceEvent) {
                const bool uiIdle =
                    !g_menuOpen.load(std::memory_order_relaxed) &&
                    !g_firstTimeSetupOpen.load(std::memory_order_relaxed) &&
                    !g_wasMenuOpen &&
                    !g_toastActive &&
                    (g_badgeExpired || !g_showStartupBadgeFast.load(std::memory_order_relaxed)) &&
                    (g_statusToastSeq.load(std::memory_order_acquire) == g_lastHandledToastSeq);

                if (!uiIdle) {
                    const UINT idx = swapChain->GetCurrentBackBufferIndex();
                    if (idx < g_frames.size() && g_frames[idx].renderTarget && g_frames[idx].allocator) {
                        ImGui_ImplDX12_NewFrame();
                        ImGui_ImplWin32_NewFrame();
                        ImGui::NewFrame();

                        DrawOverlays();

                        ImGui::Render();

                        ImDrawData* drawData = ImGui::GetDrawData();
                        if (drawData && drawData->CmdListsCount > 0) {
                            FrameContext& ctx = g_frames[idx];
                            if (ctx.fenceValue != 0 && g_fence->GetCompletedValue() < ctx.fenceValue) {
                                g_fence->SetEventOnCompletion(ctx.fenceValue, g_fenceEvent);
                                WaitForSingleObject(g_fenceEvent, 2000);
                            }

                            if ((ctx.fenceValue == 0 || g_fence->GetCompletedValue() >= ctx.fenceValue) &&
                                SUCCEEDED(ctx.allocator->Reset()) &&
                                SUCCEEDED(g_cmdList->Reset(ctx.allocator, nullptr))) {
                                D3D12_RESOURCE_BARRIER barrier{};
                                barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                                barrier.Transition.pResource = ctx.renderTarget;
                                barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                                barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
                                barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
                                g_cmdList->ResourceBarrier(1, &barrier);

                                g_cmdList->OMSetRenderTargets(1, &ctx.rtvHandle, FALSE, nullptr);
                                ID3D12DescriptorHeap* heaps[] = { g_srvHeap };
                                g_cmdList->SetDescriptorHeaps(1, heaps);

                                ImGui_ImplDX12_RenderDrawData(drawData, g_cmdList);

                                barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
                                barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
                                g_cmdList->ResourceBarrier(1, &barrier);
                                g_cmdList->Close();

                                ID3D12CommandList* cmdLists[] = { g_cmdList };
                                oExecuteCommandLists(queue, 1, cmdLists);

                                const UINT64 sig = ++g_fenceValue;
                                if (SUCCEEDED(queue->Signal(g_fence, sig))) {
                                    ctx.fenceValue = sig;
                                }
                            }
                        }

                        if (!g_pendingShellUrl.empty()) {
                            urlToOpen.swap(g_pendingShellUrl);
                        }
                    }
                }
            }
        }
    }

    if (hwndToHook) {
        EnsureWndProcHooked(hwndToHook);
    }
    if (!urlToOpen.empty()) {
        ShellExecuteA(nullptr, "open", urlToOpen.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    return oPresent(swapChain, syncInterval, flags);
}

// ------------------------- Initialization -------------------------

static HANDLE OpenHookInitMutex() {
    wchar_t name[96]{};
    std::swprintf(name, sizeof(name) / sizeof(name[0]),
        L"Local\\TK8_ASI_HookInitMutex_%lu", GetCurrentProcessId());
    return CreateMutexW(nullptr, FALSE, name);
}

static DWORD WINAPI RecoverProcessEventHookThread(LPVOID) {
    HWND liveHwnd = nullptr;
    DWORD liveTid = 0;
    if (FindGameWindowAndThread(&liveHwnd, &liveTid)) {
        g_unrealHwnd.store(liveHwnd, std::memory_order_relaxed);
        g_gameThreadId.store(liveTid, std::memory_order_relaxed);
    }
    else {
        liveHwnd = g_unrealHwnd.load(std::memory_order_relaxed);
    }

    void* peAddr = g_peHookAddr.load(std::memory_order_acquire);
    if (!peAddr) {
        TryResolveUnrealRuntimeSEH(&peAddr);
        if (peAddr) g_peHookAddr.store(peAddr, std::memory_order_release);
    }

    if (liveHwnd && peAddr) {
        HANDLE hInitMutex = OpenHookInitMutex();
        if (g_peIsHost.load(std::memory_order_acquire)) {
            if (hInitMutex) WaitForSingleObject(hInitMutex, INFINITE);
            MH_EnableHook(peAddr);
            if (hInitMutex) ReleaseMutex(hInitMutex);
        }
        else {
            bool isHost = false;
            MH_STATUS st = MH_OK;
            if (AttachToSharedProcessEventBus(liveHwnd, peAddr, hInitMutex, &OnHudDisablerProcessEvent, &isHost, &st)) {
                if (isHost) g_peIsHost.store(true, std::memory_order_release);
            }
        }
        if (hInitMutex) CloseHandle(hInitMutex);
    }

    g_discoveryNeeded.store(true, std::memory_order_release);
    g_applyRequested.store(true, std::memory_order_release);
    g_peRecoverRunning.store(false, std::memory_order_release);
    return 0;
}

static void TriggerProcessEventRecoveryAsync() {
    if (g_peRecoverRunning.exchange(true, std::memory_order_acq_rel)) return;
    HANDLE t = CreateThread(nullptr, 0, RecoverProcessEventHookThread, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
    else g_peRecoverRunning.store(false, std::memory_order_release);
}

static DWORD WINAPI MainThread(HMODULE hModule) {
    g_hModule = hModule;
    InitIniPath(hModule);
    LoadConfig();

    g_configSaveEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (g_configSaveEvent) {
        HANDLE cfgThread = CreateThread(nullptr, 0, ConfigWriterThread, nullptr, 0, nullptr);
        if (cfgThread) CloseHandle(cfgThread);
    }

    if (MH_Initialize() != MH_OK) return 1;

    HWND gameHwnd = nullptr;
    DWORD gameTid = 0;
    while (!FindGameWindowAndThread(&gameHwnd, &gameTid)) {
        Sleep(200);
    }
    g_unrealHwnd.store(gameHwnd, std::memory_order_relaxed);
    g_gameThreadId.store(gameTid, std::memory_order_relaxed);

    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        PublishSharedHudFlags(g_cfg, g_isHidden.load(std::memory_order_relaxed));
    }

    // Wait until UnrealWindow is visible with a real client area (avoids early-boot DX12 hook races)
    for (int wait = 0; wait < 150; ++wait) {
        RECT rc{};
        if (IsWindowVisible(gameHwnd) && GetClientRect(gameHwnd, &rc) &&
            (rc.right - rc.left) > 0 && (rc.bottom - rc.top) > 0) {
            break;
        }
        Sleep(100);
    }
    if (FindGameWindowAndThread(&gameHwnd, &gameTid)) {
        g_unrealHwnd.store(gameHwnd, std::memory_order_relaxed);
        g_gameThreadId.store(gameTid, std::memory_order_relaxed);
    }

    // Wait for UE5 GObjects/FNamePool readiness before creating dummy DX12 objects or installing hooks
    void* peAddr = nullptr;
    for (int attempt = 0; attempt < 120; ++attempt) {
        if (TryResolveUnrealRuntimeSEH(&peAddr)) break;
        Sleep(250);
    }

    // Brief settle window so any early-boot third-party DX12 overlay finishes hooking before kiero::init runs
    Sleep(1500);

    HANDLE hInitMutex = OpenHookInitMutex();

    bool dxHooked = false;
    while (!dxHooked) {
        if (hInitMutex) WaitForSingleObject(hInitMutex, INFINITE);
        if (kiero::init(kiero::RenderType::D3D12) == kiero::Status::Success) {
            auto* methods = kiero::getMethodsTable();
            void* execAddr = reinterpret_cast<void*>(methods[54]);
            void* presentAddr = reinterpret_cast<void*>(methods[140]);
            void* resizeAddr = reinterpret_cast<void*>(methods[145]);

            if (MH_CreateHook(execAddr, &hkExecuteCommandLists, reinterpret_cast<void**>(&oExecuteCommandLists)) == MH_OK) MH_EnableHook(execAddr);
            if (MH_CreateHook(presentAddr, &hkPresent, reinterpret_cast<void**>(&oPresent)) == MH_OK) MH_EnableHook(presentAddr);
            if (MH_CreateHook(resizeAddr, &hkResizeBuffers, reinterpret_cast<void**>(&oResizeBuffers)) == MH_OK) MH_EnableHook(resizeAddr);
            dxHooked = true;
        }
        if (hInitMutex) ReleaseMutex(hInitMutex);
        if (!dxHooked) Sleep(500);
    }

    for (int wait = 0; wait < 100 && !g_imguiReady.load(std::memory_order_acquire); ++wait) {
        Sleep(100);
    }

    if (peAddr) {
        bool isHost = false;
        MH_STATUS st = MH_OK;
        if (AttachToSharedProcessEventBus(gameHwnd, peAddr, hInitMutex, &OnHudDisablerProcessEvent, &isHost, &st)) {
            g_peHookAddr.store(peAddr, std::memory_order_release);
            g_peIsHost.store(isHost, std::memory_order_release);
            g_resolverReady.store(true, std::memory_order_release);
            std::snprintf(
                g_resolverStatus,
                sizeof(g_resolverStatus),
                "OK (GObjects:%s | Names:%s | PE:%s)",
                g_gobjectsMatchedStatic ? "Static" : "AutoScan",
                g_namePool ? "FNamePool" : "SDK",
                isHost ? "SharedHost" : "SharedClient"
            );
            if (g_isHidden.load(std::memory_order_relaxed)) {
                g_applyRequested.store(true, std::memory_order_release);
            }
        }
        else {
            std::snprintf(g_resolverStatus, sizeof(g_resolverStatus),
                "Failed: PE Bus (%s)", MH_StatusToString(st));
        }
    }

    if (hInitMutex) CloseHandle(hInitMutex);
    g_resolverDone.store(true, std::memory_order_release);

    // Self-healing watchdog: if ProcessEvent never fired within 4s of attaching, re-sync HWND/TID & hook
    if (g_resolverReady.load(std::memory_order_acquire)) {
        Sleep(4000);
        if (g_peGameThreadHits.load(std::memory_order_relaxed) == 0) {
            TriggerProcessEventRecoveryAsync();
        }
    }
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        HANDLE thread = CreateThread(nullptr, 0, reinterpret_cast<LPTHREAD_START_ROUTINE>(MainThread), hModule, 0, nullptr);
        if (thread) CloseHandle(thread);
    }
    return TRUE;
}