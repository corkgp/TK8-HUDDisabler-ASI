#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <shellapi.h>
#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <mutex>
#include <new>
#include <string>
#include <unordered_map>
#include <utility>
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

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "winhttp.lib")

// ------------------------- Mod Metadata -------------------------

static constexpr const char* kModName = "Tekken 8 HUD Disabler";
static constexpr const char* kModVersion = "1.3.0"; // Update this for each release
static constexpr bool kIsTestBuild = false;           // Set to true for internal test builds, false for public release
static constexpr const char* kDefaultUpdateApiUrl = "https://api.github.com/repos/corkgp/TK8-HUDDisabler-ASI/releases/latest";
static constexpr const char* kDefaultReleasePageUrl = "https://github.com/corkgp/TK8-HUDDisabler-ASI/releases/latest";
static constexpr const char* kReleaseAssetName = "TekkenHudDisabler.asi";
static constexpr const char* kBackupPrefix = "TekkenHudDisabler";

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
    bool disableHudDamageShake = false;
    bool hideHudDamageOverlay = false;

    // In-Battle Status Indicator options
    bool hideStatusComboCount = false;
    bool hideStatusComboDamage = false;
    bool hideStatusPunish = false;
    bool hideStatusClean = false;
    bool hideStatusCounter = false;
    bool hideStatusTornado = false;

    // Loading Screen (Makuai) options
    bool hideMakuaiPanel = false;
    int targetMakuaiPanel = 3;
    bool hideMakuaiName = false;
    int targetMakuaiName = 3;
    bool hideMakuaiCharName = false;
    int targetMakuaiCharName = 3;
    bool hideMakuaiVS = false;
    bool hideMakuaiStageName = false;
    bool hideMakuaiStageBg = false;
    bool hideMakuaiInfoPanel = false;
    int targetMakuaiInfoPanel = 3;
    bool hideMakuaiPlayerArea = false;
    int targetMakuaiPlayerArea = 3;

    // Character Select options (Target values: 1=Left/P1, 2=Right/P2, 3=Both)
    bool hideCharSelectInfo = false;
    int targetCharSelectInfo = 3;
    bool hideCharSelectRoster = false;
    bool hideCharSelectPreset = false;
    int targetCharSelectPreset = 3;
    bool muteCharSelectAnnouncer = false;

    // Post-Match Screen options
    bool hidePostMatchBg = false;
    bool hidePostMatchWinnerName = false;
    bool hidePostMatchFightMoney = false;
    bool hidePostMatchFightPass = false;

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

    // In-game update checker
    bool checkForUpdatesOnLaunch = true;
    bool keepOldBackups = true;
    std::string customUpdateUrl; // Optional [Updates] UpdateUrl= override for local testing (kIsTestBuild only)
};

static std::wstring g_modulePathW;
static std::wstring g_iniPathW;
static std::mutex g_cfgMutex;
static std::mutex g_diskWriteMutex;
static HudConfig g_cfg;

static std::atomic<void*> g_peHookAddr{ nullptr };
static std::atomic<bool> g_peIsHost{ false };
static std::atomic<bool> g_peGameThreadSeen{ false };
static std::atomic<bool> g_peRecoverRunning{ false };
static std::atomic<bool> g_shuttingDown{ false };

static void TriggerProcessEventRecoveryAsync();

static std::atomic<bool> g_isHidden{ false };
static std::atomic<bool> g_applyRequested{ false };
static std::atomic<bool> g_fastToggleDirty{ false };
static std::atomic<bool> g_urgentHideSweep{ false };
static HANDLE g_configSaveEvent = nullptr;
static std::atomic<bool> g_configDirty{ false };
static std::atomic<bool> g_menuOpen{ false };
static std::atomic<bool> g_firstTimeSetupOpen{ false };
static std::atomic<bool> g_imguiReady{ false };
static std::atomic<int> g_rebindTarget{ static_cast<int>(RebindTarget::None) };

static std::atomic<DWORD> g_gameThreadId{ 0 };
static std::atomic<HWND> g_unrealHwnd{ nullptr };
static std::atomic<uint64_t> g_statusToastSeq{ 0 };
static std::atomic<bool> g_showStartupBadgeFast{ true };
static std::atomic<uint64_t> g_cfgVersion{ 1 };
static std::atomic<uint64_t> g_menuBindPacked{ 0 };
static std::atomic<uint64_t> g_toggleBindPacked{ 0 };
static std::atomic<bool> g_enableToggleKeybindFast{ true };

static uint32_t g_lastSharedTranqFlags = STF_None;
static ULONGLONG g_lastTranqFlagCheckTick = 0;
static bool g_unlockExperimentalHideAll = false;

static inline uint64_t PackKeyBind(const KeyBind& kb) {
    return static_cast<uint64_t>(static_cast<uint32_t>(kb.vk)) |
        (static_cast<uint64_t>(kb.mods) << 32);
}

static inline int UnpackKeyBindVk(uint64_t packed) {
    return static_cast<int>(static_cast<uint32_t>(packed & 0xFFFFFFFFULL));
}

static inline uint32_t UnpackKeyBindMods(uint64_t packed) {
    return static_cast<uint32_t>(packed >> 32);
}

static void SyncFastConfigAtomicsLocked(const HudConfig& cfg) {
    g_showStartupBadgeFast.store(cfg.showStartupBadge, std::memory_order_relaxed);
    g_menuBindPacked.store(PackKeyBind(cfg.menuBind), std::memory_order_relaxed);
    g_toggleBindPacked.store(PackKeyBind(cfg.toggleBind), std::memory_order_relaxed);
    g_enableToggleKeybindFast.store(cfg.enableToggleKeybind, std::memory_order_relaxed);
    g_cfgVersion.fetch_add(1, std::memory_order_release);
}

enum HudHideFastFlags : uint64_t {
    HF_None = 0,
    HF_BattleHud = 1ull << 0,
    HF_ReplayInfo = 1ull << 1,
    HF_GameMessages = 1ull << 2,
    HF_GuideText = 1ull << 3,
    HF_HideAll = 1ull << 4,
    HF_IndicatorL = 1ull << 5,
    HF_IndicatorR = 1ull << 6,
    HF_PortraitL = 1ull << 7,
    HF_PortraitR = 1ull << 8,
    HF_CharNameL = 1ull << 9,
    HF_CharNameR = 1ull << 10,
    HF_GaugeL = 1ull << 11,
    HF_GaugeR = 1ull << 12,
    HF_MakuaiPanelL = 1ull << 13,
    HF_MakuaiPanelR = 1ull << 14,
    HF_MakuaiNameL = 1ull << 15,
    HF_MakuaiNameR = 1ull << 16,
    HF_MakuaiInfoPanelL = 1ull << 17,
    HF_MakuaiInfoPanelR = 1ull << 18,
    HF_HeatChainL = 1ull << 19,
    HF_HeatChainR = 1ull << 20,
    HF_MuteGameMessageAudio = 1ull << 21,
    HF_CharSelectInfoL = 1ull << 22,
    HF_CharSelectInfoR = 1ull << 23,
    HF_CharSelectRoster = 1ull << 24,
    HF_CharSelectPresetL = 1ull << 25,
    HF_CharSelectPresetR = 1ull << 26,
    HF_CharSelectMuteAnnouncer = 1ull << 27,
    HF_MakuaiVS = 1ull << 28,
    HF_MakuaiCharNameL = 1ull << 29,
    HF_MakuaiCharNameR = 1ull << 30,
    HF_MakuaiStageName = 1ull << 31,
    HF_MakuaiStageBg = 1ull << 32,
    HF_PostMatchBg = 1ull << 33,
    HF_PostMatchWinnerName = 1ull << 34,
    HF_PostMatchFightMoney = 1ull << 35,
    HF_PostMatchFightPass = 1ull << 36,
    HF_MakuaiPlayerAreaL = 1ull << 37,
    HF_MakuaiPlayerAreaR = 1ull << 38,
    HF_StatusComboCount = 1ull << 39,
    HF_StatusComboDamage = 1ull << 40,
    HF_StatusPunish = 1ull << 41,
    HF_StatusClean = 1ull << 42,
    HF_StatusCounter = 1ull << 43,
    HF_StatusTornado = 1ull << 44,
    HF_DisableHudDamageShake = 1ull << 45,
    HF_HudDamageOverlay = 1ull << 46
};

static constexpr uint64_t HF_BattleGranularMask =
HF_IndicatorL | HF_IndicatorR | HF_PortraitL | HF_PortraitR |
HF_GaugeL | HF_GaugeR | HF_HeatChainL | HF_HeatChainR | HF_HudDamageOverlay;
static constexpr uint64_t HF_BattleStatusMask =
HF_StatusComboCount | HF_StatusComboDamage |
HF_StatusPunish | HF_StatusClean |
HF_StatusCounter | HF_StatusTornado;
static constexpr uint64_t HF_MakuaiGranularMask =
HF_MakuaiPanelL | HF_MakuaiPanelR | HF_MakuaiNameL | HF_MakuaiNameR |
HF_MakuaiCharNameL | HF_MakuaiCharNameR | HF_MakuaiVS | HF_MakuaiStageName |
HF_MakuaiStageBg | HF_MakuaiInfoPanelL | HF_MakuaiInfoPanelR |
HF_MakuaiPlayerAreaL | HF_MakuaiPlayerAreaR;
static constexpr uint64_t HF_AnyTextureMask =
HF_BattleGranularMask | HF_MakuaiGranularMask;
static constexpr uint64_t HF_CharSelectMask =
HF_CharSelectInfoL | HF_CharSelectInfoR | HF_CharSelectRoster |
HF_CharSelectPresetL | HF_CharSelectPresetR;
static constexpr uint64_t HF_PostMatchMask =
HF_PostMatchBg | HF_PostMatchWinnerName | HF_PostMatchFightMoney | HF_PostMatchFightPass;

static std::atomic<uint64_t> g_hideFlagsFast{ HF_None };

static inline uint32_t GetSharedTranqFlagsFast() {
    HWND hwnd = g_unrealHwnd.load(std::memory_order_relaxed);
    if (!hwnd) return STF_None;
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(GetPropW(hwnd, kTranqFlagsPropName)));
}

static std::mutex g_hudFlagsMutex;
static uint32_t g_lastPublishedHudFlags = UINT32_MAX;
static HWND g_lastPublishedHudHwnd = nullptr;

static void PublishSharedHudFlags(const HudConfig& cfg, bool enabled) {
    HWND hwnd = g_unrealHwnd.load(std::memory_order_relaxed);
    if (!hwnd) return;

    uint32_t shared = SHF_None;
    if (enabled && cfg.hideBattleCharName) {
        if (cfg.targetBattleCharName == 1 || cfg.targetBattleCharName == 3) shared |= SHF_HideCharNameL;
        if (cfg.targetBattleCharName == 2 || cfg.targetBattleCharName == 3) shared |= SHF_HideCharNameR;
    }

    std::lock_guard<std::mutex> lock(g_hudFlagsMutex);
    if (g_lastPublishedHudFlags == shared && g_lastPublishedHudHwnd == hwnd) return;
    g_lastPublishedHudFlags = shared;
    g_lastPublishedHudHwnd = hwnd;

    if (shared == SHF_None) {
        RemovePropW(hwnd, kHudFlagsPropName);
    }
    else {
        SetPropW(hwnd, kHudFlagsPropName, reinterpret_cast<HANDLE>(static_cast<uintptr_t>(shared)));
    }
}

static void SyncHideFlagsFast(const HudConfig& cfg, bool enabled) {
    uint64_t flags = HF_None;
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
        if (cfg.disableHudDamageShake)  flags |= HF_DisableHudDamageShake;
        if (cfg.hideHudDamageOverlay)   flags |= HF_HudDamageOverlay;
        if (cfg.hideStatusComboCount)   flags |= HF_StatusComboCount;
        if (cfg.hideStatusComboDamage)  flags |= HF_StatusComboDamage;
        if (cfg.hideStatusPunish)       flags |= HF_StatusPunish;
        if (cfg.hideStatusClean)        flags |= HF_StatusClean;
        if (cfg.hideStatusCounter)      flags |= HF_StatusCounter;
        if (cfg.hideStatusTornado)      flags |= HF_StatusTornado;
        if (cfg.hideMakuaiPanel) {
            if (cfg.targetMakuaiPanel == 1 || cfg.targetMakuaiPanel == 3) flags |= HF_MakuaiPanelL;
            if (cfg.targetMakuaiPanel == 2 || cfg.targetMakuaiPanel == 3) flags |= HF_MakuaiPanelR;
        }
        if (cfg.hideMakuaiName) {
            if (cfg.targetMakuaiName == 1 || cfg.targetMakuaiName == 3) flags |= HF_MakuaiNameL;
            if (cfg.targetMakuaiName == 2 || cfg.targetMakuaiName == 3) flags |= HF_MakuaiNameR;
        }
        if (cfg.hideMakuaiCharName) {
            if (cfg.targetMakuaiCharName == 1 || cfg.targetMakuaiCharName == 3) flags |= HF_MakuaiCharNameL;
            if (cfg.targetMakuaiCharName == 2 || cfg.targetMakuaiCharName == 3) flags |= HF_MakuaiCharNameR;
        }
        if (cfg.hideMakuaiVS)        flags |= HF_MakuaiVS;
        if (cfg.hideMakuaiStageName) flags |= HF_MakuaiStageName;
        if (cfg.hideMakuaiStageBg)   flags |= HF_MakuaiStageBg;
        if (cfg.hideMakuaiInfoPanel) {
            if (cfg.targetMakuaiInfoPanel == 1 || cfg.targetMakuaiInfoPanel == 3) flags |= HF_MakuaiInfoPanelL;
            if (cfg.targetMakuaiInfoPanel == 2 || cfg.targetMakuaiInfoPanel == 3) flags |= HF_MakuaiInfoPanelR;
        }
        if (cfg.hideMakuaiPlayerArea) {
            if (cfg.targetMakuaiPlayerArea == 1 || cfg.targetMakuaiPlayerArea == 3) flags |= HF_MakuaiPlayerAreaL;
            if (cfg.targetMakuaiPlayerArea == 2 || cfg.targetMakuaiPlayerArea == 3) flags |= HF_MakuaiPlayerAreaR;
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
        if (cfg.hidePostMatchBg) {
            flags |= (HF_PostMatchBg | HF_PostMatchWinnerName);
        }
        if (cfg.hidePostMatchWinnerName) {
            flags |= HF_PostMatchWinnerName;
        }
        if (cfg.hidePostMatchFightMoney) {
            flags |= HF_PostMatchFightMoney;
        }
        if (cfg.hidePostMatchFightPass) {
            flags |= HF_PostMatchFightPass;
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
static HANDLE g_updateSlotHandle = nullptr;
static int g_updateSlotIndex = -1;
static std::mutex g_rebindMutex;
static HANDLE g_rebindLockHandle = nullptr;

static bool g_wasMenuOpen = false;
static bool g_wasSetupOpen = false;
static bool g_wasUpdatePopupOpen = false;
static bool g_applyBadgeCustomPosOnce = true;
static bool g_badgePosDirty = false;
static bool g_applyToastCustomPosOnce = true;
static bool g_toastPosDirty = false;

static std::string TrimWhitespace(const char* raw) {
    if (!raw) return {};
    size_t start = 0;
    size_t end = std::strlen(raw);
    while (start < end && std::isspace(static_cast<unsigned char>(raw[start]))) ++start;
    while (end > start && std::isspace(static_cast<unsigned char>(raw[end - 1]))) --end;
    return std::string(raw + start, end - start);
}

static std::string ToLowerAscii(std::string s) {
    for (char& c : s) {
        if (static_cast<unsigned char>(c) < 0x80) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
    }
    return s;
}

static std::wstring Utf8ToWide(const char* s) {
    if (!s || !*s) return {};
    const int len = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (len <= 1) return {};
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, out.data(), len);
    return out;
}

static std::wstring Utf8ToWide(const std::string& s) {
    return Utf8ToWide(s.c_str());
}

static std::string WideToUtf8(const wchar_t* s, int len = -1) {
    if (!s || (len == 0) || (len < 0 && !*s)) return {};
    const int outLen = WideCharToMultiByte(CP_UTF8, 0, s, len, nullptr, 0, nullptr, nullptr);
    if (outLen <= 0) return {};
    const size_t resultLen = (len < 0) ? static_cast<size_t>(outLen - 1) : static_cast<size_t>(outLen);
    std::string out(resultLen, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s, len, out.data(), outLen, nullptr, nullptr);
    return out;
}

static bool IsHttpOrHttpsUrl(const std::string& url, bool allowHttp = true) {
    if (url.size() >= 8 && ToLowerAscii(url.substr(0, 8)) == "https://") return true;
    if (allowHttp && url.size() >= 7 && ToLowerAscii(url.substr(0, 7)) == "http://") return true;
    return false;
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

static void ReleaseBadgeSlot() { ReleaseSlotHandle(g_badgeSlotHandle, g_badgeSlotIndex, g_badgeSlotCorner); }
static int AcquireBadgeSlot(int corner) { return AcquireSlotHandle(corner, g_badgeSlotHandle, g_badgeSlotIndex, g_badgeSlotCorner); }
static void ReleaseToastSlot() { ReleaseSlotHandle(g_toastSlotHandle, g_toastSlotIndex, g_toastSlotCorner); }
static int AcquireToastSlot(int corner) { return AcquireSlotHandle(corner, g_toastSlotHandle, g_toastSlotIndex, g_toastSlotCorner); }

static void ReleaseNamedSlot(HANDLE& handle, int& slotIndex) {
    if (handle) {
        CloseHandle(handle);
        handle = nullptr;
    }
    slotIndex = -1;
}

static int AcquireNamedSlot(const wchar_t* prefix, HANDLE& handle, int& slotIndex) {
    if (handle && slotIndex >= 0) {
        return slotIndex;
    }
    const DWORD pid = GetCurrentProcessId();
    for (int slot = 0; slot < 16; ++slot) {
        wchar_t evName[128]{};
        std::swprintf(evName, sizeof(evName) / sizeof(evName[0]),
            L"Local\\%ls_%lu_%d", prefix, pid, slot);

        SetLastError(0);
        HANDLE h = CreateEventW(nullptr, TRUE, FALSE, evName);
        if (h) {
            if (GetLastError() != ERROR_ALREADY_EXISTS) {
                handle = h;
                slotIndex = slot;
                return slot;
            }
            CloseHandle(h);
        }
    }
    slotIndex = 0;
    return 0;
}

static void ReleaseSetupSlot() { ReleaseNamedSlot(g_setupSlotHandle, g_setupSlotIndex); }
static int AcquireSetupSlot() { return AcquireNamedSlot(L"TK8_ASI_SetupSlot", g_setupSlotHandle, g_setupSlotIndex); }
static void ReleaseUpdateSlot() { ReleaseNamedSlot(g_updateSlotHandle, g_updateSlotIndex); }
static int AcquireUpdateSlot() { return AcquireNamedSlot(L"TK8_ASI_UpdateSlot", g_updateSlotHandle, g_updateSlotIndex); }

static void SetRebindTarget(RebindTarget target) {
    std::lock_guard<std::mutex> lock(g_rebindMutex);
    g_rebindTarget.store(static_cast<int>(target), std::memory_order_release);
    if (target != RebindTarget::None) {
        if (!g_rebindLockHandle) {
            wchar_t evName[96]{};
            std::swprintf(evName, sizeof(evName) / sizeof(evName[0]),
                L"Local\\TK8_ASI_Rebinding_%lu", GetCurrentProcessId());
            SetLastError(0);
            HANDLE h = CreateEventW(nullptr, TRUE, FALSE, evName);
            if (h) {
                if (GetLastError() != ERROR_ALREADY_EXISTS) {
                    g_rebindLockHandle = h;
                }
                else {
                    CloseHandle(h);
                }
            }
        }
    }
    else if (g_rebindLockHandle) {
        CloseHandle(g_rebindLockHandle);
        g_rebindLockHandle = nullptr;
    }
}

static bool IsAnotherModRebinding() {
    {
        std::lock_guard<std::mutex> lock(g_rebindMutex);
        if (g_rebindLockHandle) return false;
    }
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

static uint32_t GetCurrentModifiers(bool useMessageQueueState = false) {
    auto isDown = [useMessageQueueState](int vk) -> bool {
        return ((useMessageQueueState ? GetKeyState(vk) : GetAsyncKeyState(vk)) & 0x8000) != 0;
        };
    uint32_t m = MOD_NONE;
    if (isDown(VK_LCONTROL)) m |= MOD_LCTRL;
    if (isDown(VK_RCONTROL)) m |= MOD_RCTRL;
    if (isDown(VK_LSHIFT))   m |= MOD_LSHIFT;
    if (isDown(VK_RSHIFT))   m |= MOD_RSHIFT;
    if (isDown(VK_LMENU))    m |= MOD_LALT;
    if (isDown(VK_RMENU))    m |= MOD_RALT;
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
    if (cfg.disableHudDamageShake)                             ++count;
    if (cfg.hideHudDamageOverlay)                              ++count;
    if (cfg.hideMakuaiPanel)                                   ++count;
    if (cfg.hideMakuaiName)                                    ++count;
    if (cfg.hideMakuaiCharName)                                ++count;
    if (cfg.hideMakuaiVS)                                      ++count;
    if (cfg.hideMakuaiStageName)                               ++count;
    if (cfg.hideMakuaiStageBg)                                 ++count;
    if (cfg.hideMakuaiInfoPanel)                               ++count;
    if (cfg.hideMakuaiPlayerArea)                              ++count;
    if (cfg.hideCharSelectInfo)                                ++count;
    if (cfg.hideCharSelectRoster)                              ++count;
    if (cfg.hideCharSelectPreset)                              ++count;
    if (cfg.muteCharSelectAnnouncer)                           ++count;
    if (cfg.hidePostMatchBg)                                   ++count;
    if (cfg.hidePostMatchWinnerName)                           ++count;
    if (cfg.hidePostMatchFightMoney)                           ++count;
    if (cfg.hidePostMatchFightPass)                            ++count;
    return count;
}

static std::string BuildEnabledStatusText(const HudConfig& cfg) {
    const int count = CountEnabledOptions(cfg);
    if (count == 0) return "ENABLED | None";
    if (count == 1) return "ENABLED (1 option active)";
    return "ENABLED (" + std::to_string(count) + " options active)";
}

static void InitIniPath(HMODULE mod) {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD len = GetModuleFileNameW(mod, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0) {
            g_modulePathW.clear();
            g_iniPathW.clear();
            return;
        }
        if (len < buf.size() - 1) {
            buf.resize(len);
            break;
        }
        if (buf.size() >= 32768) {
            buf.resize(len);
            break;
        }
        buf.resize(buf.size() * 2);
    }

    g_modulePathW = buf;
    std::wstring wbase = buf;
    const size_t wdot = wbase.find_last_of(L'.');
    const size_t wslash = wbase.find_last_of(L"\\/");
    if (wdot != std::wstring::npos && (wslash == std::wstring::npos || wdot > wslash)) {
        wbase.resize(wdot);
    }
    g_iniPathW = wbase + L".ini";
}

static void LoadConfig() {
    if (g_iniPathW.empty()) return;
    const wchar_t* p = g_iniPathW.c_str();
    std::lock_guard<std::mutex> lock(g_cfgMutex);

    const int cfgFlag = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"KeybindsConfigured", -1, p));
    const int savedToggleKey = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"ToggleKey", -1, p));
    const int savedMenuKey = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"MenuKey", -1, p));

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
    g_cfg.toggleBind.mods = static_cast<uint32_t>(GetPrivateProfileIntW(L"Settings", L"ToggleMods", 0, p));
    g_cfg.menuBind.vk = (savedMenuKey != -1) ? savedMenuKey : VK_F8;
    g_cfg.menuBind.mods = static_cast<uint32_t>(GetPrivateProfileIntW(L"Settings", L"MenuMods", (savedMenuKey == -1) ? static_cast<int>(MOD_LCTRL) : 0, p));
    g_cfg.enableToggleKeybind = GetPrivateProfileIntW(L"Settings", L"EnableToggleKeybind", 1, p) != 0;
    g_cfg.enableOnLaunch = GetPrivateProfileIntW(L"Settings", L"EnableOnLaunch", 0, p) != 0;

    g_cfg.disableBattleHud = GetPrivateProfileIntW(L"Settings", L"DisableBattleHud", 0, p) != 0;
    g_cfg.disableReplayInfo = GetPrivateProfileIntW(L"Settings", L"DisableReplayInfo", 1, p) != 0;
    g_cfg.disableGameMessages = GetPrivateProfileIntW(L"Settings", L"DisableGameMessages", 0, p) != 0;
    g_cfg.muteGameMessageAudio = GetPrivateProfileIntW(L"Settings", L"MuteGameMessageAudio", 0, p) != 0;
    g_cfg.disableGuideText = GetPrivateProfileIntW(L"Settings", L"DisableGuideText", 1, p) != 0;
    g_cfg.hideAllHud = GetPrivateProfileIntW(L"Settings", L"HideAllHud", 0, p) != 0;

    g_cfg.hidePlayerIndicator = GetPrivateProfileIntW(L"Settings", L"HidePlayerIndicator", 0, p) != 0;
    g_cfg.targetPlayerIndicator = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"TargetPlayerIndicator", 3, p));
    g_cfg.hideCharPortrait = GetPrivateProfileIntW(L"Settings", L"HideCharPortrait", 0, p) != 0;
    g_cfg.targetCharPortrait = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"TargetCharPortrait", 3, p));
    g_cfg.hideHeatChain = GetPrivateProfileIntW(L"Settings", L"HideHeatChain", 0, p) != 0;
    g_cfg.targetHeatChain = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"TargetHeatChain", 3, p));
    g_cfg.hideBattleCharName = GetPrivateProfileIntW(L"Settings", L"HideBattleCharName", 0, p) != 0;
    g_cfg.targetBattleCharName = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"TargetBattleCharName", 3, p));
    g_cfg.hideHealthGaugeCustom = GetPrivateProfileIntW(L"Settings", L"HideHealthGaugeCustom", 0, p) != 0;
    g_cfg.targetHealthGaugeCustom = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"TargetHealthGaugeCustom", 3, p));
    g_cfg.disableHudDamageShake = GetPrivateProfileIntW(L"Settings", L"DisableHudDamageShake", 0, p) != 0;
    g_cfg.hideHudDamageOverlay = GetPrivateProfileIntW(L"Settings", L"HideHudDamageOverlay", 0, p) != 0;

    g_cfg.hideStatusComboCount = GetPrivateProfileIntW(L"Settings", L"HideStatusComboCount", 0, p) != 0;
    g_cfg.hideStatusComboDamage = GetPrivateProfileIntW(L"Settings", L"HideStatusComboDamage", 0, p) != 0;
    g_cfg.hideStatusPunish = GetPrivateProfileIntW(L"Settings", L"HideStatusPunish", 0, p) != 0;
    g_cfg.hideStatusClean = GetPrivateProfileIntW(L"Settings", L"HideStatusClean", 0, p) != 0;
    g_cfg.hideStatusCounter = GetPrivateProfileIntW(L"Settings", L"HideStatusCounter", 0, p) != 0;
    g_cfg.hideStatusTornado = GetPrivateProfileIntW(L"Settings", L"HideStatusTornado", 0, p) != 0;

    g_cfg.hideMakuaiPanel = GetPrivateProfileIntW(L"Settings", L"HideMakuaiPanel", 0, p) != 0;
    g_cfg.targetMakuaiPanel = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"TargetMakuaiPanel", 3, p));
    g_cfg.hideMakuaiName = GetPrivateProfileIntW(L"Settings", L"HideMakuaiName", 0, p) != 0;
    g_cfg.targetMakuaiName = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"TargetMakuaiName", 3, p));
    g_cfg.hideMakuaiCharName = GetPrivateProfileIntW(L"Settings", L"HideMakuaiCharName", 0, p) != 0;
    g_cfg.targetMakuaiCharName = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"TargetMakuaiCharName", 3, p));
    g_cfg.hideMakuaiVS = GetPrivateProfileIntW(L"Settings", L"HideMakuaiVS", 0, p) != 0;
    g_cfg.hideMakuaiStageName = GetPrivateProfileIntW(L"Settings", L"HideMakuaiStageName", 0, p) != 0;
    g_cfg.hideMakuaiStageBg = GetPrivateProfileIntW(L"Settings", L"HideMakuaiStageBg", 0, p) != 0;
    g_cfg.hideMakuaiInfoPanel = GetPrivateProfileIntW(L"Settings", L"HideMakuaiInfoPanel", 0, p) != 0;
    g_cfg.targetMakuaiInfoPanel = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"TargetMakuaiInfoPanel", 3, p));
    g_cfg.hideMakuaiPlayerArea = GetPrivateProfileIntW(L"Settings", L"HideMakuaiPlayerArea", 0, p) != 0;
    g_cfg.targetMakuaiPlayerArea = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"TargetMakuaiPlayerArea", 3, p));

    g_cfg.hideCharSelectInfo = GetPrivateProfileIntW(L"Settings", L"HideCharSelectInfo", 0, p) != 0;
    g_cfg.targetCharSelectInfo = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"TargetCharSelectInfo", 3, p));
    g_cfg.hideCharSelectRoster = GetPrivateProfileIntW(L"Settings", L"HideCharSelectRoster", 0, p) != 0;
    g_cfg.hideCharSelectPreset = GetPrivateProfileIntW(L"Settings", L"HideCharSelectPreset", 0, p) != 0;
    g_cfg.targetCharSelectPreset = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"TargetCharSelectPreset", 3, p));
    g_cfg.muteCharSelectAnnouncer = GetPrivateProfileIntW(L"Settings", L"MuteCharSelectAnnouncer", 0, p) != 0;

    g_cfg.hidePostMatchBg = GetPrivateProfileIntW(L"Settings", L"HidePostMatchBg", 0, p) != 0;
    g_cfg.hidePostMatchWinnerName = GetPrivateProfileIntW(L"Settings", L"HidePostMatchWinnerName", 0, p) != 0;
    g_cfg.hidePostMatchFightMoney = GetPrivateProfileIntW(L"Settings", L"HidePostMatchFightMoney", 0, p) != 0;
    g_cfg.hidePostMatchFightPass = GetPrivateProfileIntW(L"Settings", L"HidePostMatchFightPass", 0, p) != 0;

    g_cfg.showStartupBadge = GetPrivateProfileIntW(L"Settings", L"ShowStartupBadge", 1, p) != 0;
    g_cfg.startupBadgeSeconds = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"StartupBadgeSeconds", 5, p));
    g_cfg.badgeAnchor = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"BadgeAnchor", static_cast<int>(BadgeAnchor::BottomLeft), p));
    g_cfg.badgeCustomX = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"BadgePosX", -1, p));
    g_cfg.badgeCustomY = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"BadgePosY", -1, p));

    g_cfg.showStatusToast = GetPrivateProfileIntW(L"Settings", L"ShowStatusToast", 1, p) != 0;
    g_cfg.statusToastSeconds = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"StatusToastSeconds", 3, p));
    g_cfg.statusToastAnchor = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"StatusToastAnchor", static_cast<int>(StatusToastAnchor::SameAsStartupBadge), p));
    g_cfg.statusToastCustomX = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"StatusToastPosX", -1, p));
    g_cfg.statusToastCustomY = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"StatusToastPosY", -1, p));

    g_cfg.checkForUpdatesOnLaunch = GetPrivateProfileIntW(L"Settings", L"CheckForUpdatesOnLaunch", 1, p) != 0;
    g_cfg.keepOldBackups = GetPrivateProfileIntW(L"Settings", L"KeepOldBackups", 1, p) != 0;
    wchar_t customUrlBuf[512]{};
    GetPrivateProfileStringW(L"Updates", L"UpdateUrl", L"", customUrlBuf, 512, p);
    g_cfg.customUpdateUrl = TrimWhitespace(WideToUtf8(customUrlBuf).c_str());

    auto clampTarget = [](int& v) { if (v < 1 || v > 3) v = 3; };
    clampTarget(g_cfg.targetPlayerIndicator);
    clampTarget(g_cfg.targetCharPortrait);
    clampTarget(g_cfg.targetHeatChain);
    clampTarget(g_cfg.targetBattleCharName);
    clampTarget(g_cfg.targetHealthGaugeCustom);
    clampTarget(g_cfg.targetMakuaiPanel);
    clampTarget(g_cfg.targetMakuaiName);
    clampTarget(g_cfg.targetMakuaiCharName);
    clampTarget(g_cfg.targetMakuaiInfoPanel);
    clampTarget(g_cfg.targetMakuaiPlayerArea);
    clampTarget(g_cfg.targetCharSelectInfo);
    clampTarget(g_cfg.targetCharSelectPreset);

    g_cfg.startupBadgeSeconds = std::clamp(g_cfg.startupBadgeSeconds, 1, 15);
    if (g_cfg.badgeAnchor < 0 || g_cfg.badgeAnchor > static_cast<int>(BadgeAnchor::Custom)) {
        g_cfg.badgeAnchor = static_cast<int>(BadgeAnchor::BottomLeft);
    }
    g_cfg.statusToastSeconds = std::clamp(g_cfg.statusToastSeconds, 1, 15);
    if (g_cfg.statusToastAnchor < 0 || g_cfg.statusToastAnchor > static_cast<int>(StatusToastAnchor::Custom)) {
        g_cfg.statusToastAnchor = static_cast<int>(StatusToastAnchor::SameAsStartupBadge);
    }

    g_isHidden.store(g_cfg.enableOnLaunch, std::memory_order_relaxed);
    g_firstTimeSetupOpen.store(!g_cfg.keybindsConfigured, std::memory_order_relaxed);
    SyncFastConfigAtomicsLocked(g_cfg);
    SyncHideFlagsFast(g_cfg, g_cfg.enableOnLaunch);
}

static bool AtomicWriteUtf16Ini(const std::wstring& path, const std::wstring& content) {
    if (path.empty()) return false;
    const std::wstring tmpPath = path + L".tmp";
    HANDLE hFile = CreateFileW(tmpPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    const WORD bom = 0xFEFF;
    DWORD written = 0;
    bool ok = (WriteFile(hFile, &bom, sizeof(bom), &written, nullptr) && written == sizeof(bom));
    if (ok && !content.empty()) {
        const BYTE* ptr = reinterpret_cast<const BYTE*>(content.data());
        size_t remaining = content.size() * sizeof(wchar_t);
        while (remaining > 0) {
            const DWORD chunk = static_cast<DWORD>((std::min)(remaining, static_cast<size_t>(1024 * 1024)));
            DWORD chunkWritten = 0;
            if (!WriteFile(hFile, ptr, chunk, &chunkWritten, nullptr) || chunkWritten != chunk) {
                ok = false;
                break;
            }
            ptr += chunkWritten;
            remaining -= chunkWritten;
        }
    }
    if (ok) FlushFileBuffers(hFile);
    CloseHandle(hFile);

    if (!ok) {
        DeleteFileW(tmpPath.c_str());
        return false;
    }
    if (!MoveFileExW(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmpPath.c_str());
        return false;
    }
    return true;
}

static std::wstring SerializeConfigToIni(const HudConfig& snap) {
    std::wstring out;
    out.reserve(2048);

    auto appendKV = [&out](const wchar_t* key, const std::wstring& val) {
        out.append(key);
        out.push_back(L'=');
        out.append(val);
        out.append(L"\r\n");
        };
    auto appendBool = [&appendKV](const wchar_t* key, bool v) {
        appendKV(key, v ? L"1" : L"0");
        };
    auto appendInt = [&appendKV](const wchar_t* key, int v) {
        appendKV(key, std::to_wstring(v));
        };
    auto appendUInt = [&appendKV](const wchar_t* key, uint32_t v) {
        appendKV(key, std::to_wstring(v));
        };

    out.append(L"[Settings]\r\n");
    appendBool(L"KeybindsConfigured", snap.keybindsConfigured);
    appendBool(L"EnableToggleKeybind", snap.enableToggleKeybind);
    appendBool(L"EnableOnLaunch", snap.enableOnLaunch);
    appendInt(L"ToggleKey", snap.toggleBind.vk);
    appendUInt(L"ToggleMods", snap.toggleBind.mods);
    appendInt(L"MenuKey", snap.menuBind.vk);
    appendUInt(L"MenuMods", snap.menuBind.mods);

    appendBool(L"DisableBattleHud", snap.disableBattleHud);
    appendBool(L"DisableReplayInfo", snap.disableReplayInfo);
    appendBool(L"DisableGameMessages", snap.disableGameMessages);
    appendBool(L"MuteGameMessageAudio", snap.muteGameMessageAudio);
    appendBool(L"DisableGuideText", snap.disableGuideText);
    appendBool(L"HideAllHud", snap.hideAllHud);

    appendBool(L"HidePlayerIndicator", snap.hidePlayerIndicator);
    appendInt(L"TargetPlayerIndicator", snap.targetPlayerIndicator);
    appendBool(L"HideCharPortrait", snap.hideCharPortrait);
    appendInt(L"TargetCharPortrait", snap.targetCharPortrait);
    appendBool(L"HideHeatChain", snap.hideHeatChain);
    appendInt(L"TargetHeatChain", snap.targetHeatChain);
    appendBool(L"HideBattleCharName", snap.hideBattleCharName);
    appendInt(L"TargetBattleCharName", snap.targetBattleCharName);
    appendBool(L"HideHealthGaugeCustom", snap.hideHealthGaugeCustom);
    appendInt(L"TargetHealthGaugeCustom", snap.targetHealthGaugeCustom);
    appendBool(L"DisableHudDamageShake", snap.disableHudDamageShake);
    appendBool(L"HideHudDamageOverlay", snap.hideHudDamageOverlay);

    appendBool(L"HideStatusComboCount", snap.hideStatusComboCount);
    appendBool(L"HideStatusComboDamage", snap.hideStatusComboDamage);
    appendBool(L"HideStatusPunish", snap.hideStatusPunish);
    appendBool(L"HideStatusClean", snap.hideStatusClean);
    appendBool(L"HideStatusCounter", snap.hideStatusCounter);
    appendBool(L"HideStatusTornado", snap.hideStatusTornado);

    appendBool(L"HideMakuaiPanel", snap.hideMakuaiPanel);
    appendInt(L"TargetMakuaiPanel", snap.targetMakuaiPanel);
    appendBool(L"HideMakuaiName", snap.hideMakuaiName);
    appendInt(L"TargetMakuaiName", snap.targetMakuaiName);
    appendBool(L"HideMakuaiCharName", snap.hideMakuaiCharName);
    appendInt(L"TargetMakuaiCharName", snap.targetMakuaiCharName);
    appendBool(L"HideMakuaiVS", snap.hideMakuaiVS);
    appendBool(L"HideMakuaiStageName", snap.hideMakuaiStageName);
    appendBool(L"HideMakuaiStageBg", snap.hideMakuaiStageBg);
    appendBool(L"HideMakuaiInfoPanel", snap.hideMakuaiInfoPanel);
    appendInt(L"TargetMakuaiInfoPanel", snap.targetMakuaiInfoPanel);
    appendBool(L"HideMakuaiPlayerArea", snap.hideMakuaiPlayerArea);
    appendInt(L"TargetMakuaiPlayerArea", snap.targetMakuaiPlayerArea);

    appendBool(L"HideCharSelectInfo", snap.hideCharSelectInfo);
    appendInt(L"TargetCharSelectInfo", snap.targetCharSelectInfo);
    appendBool(L"HideCharSelectRoster", snap.hideCharSelectRoster);
    appendBool(L"HideCharSelectPreset", snap.hideCharSelectPreset);
    appendInt(L"TargetCharSelectPreset", snap.targetCharSelectPreset);
    appendBool(L"MuteCharSelectAnnouncer", snap.muteCharSelectAnnouncer);

    appendBool(L"HidePostMatchBg", snap.hidePostMatchBg);
    appendBool(L"HidePostMatchWinnerName", snap.hidePostMatchWinnerName);
    appendBool(L"HidePostMatchFightMoney", snap.hidePostMatchFightMoney);
    appendBool(L"HidePostMatchFightPass", snap.hidePostMatchFightPass);

    appendBool(L"ShowStartupBadge", snap.showStartupBadge);
    appendInt(L"StartupBadgeSeconds", snap.startupBadgeSeconds);
    appendInt(L"BadgeAnchor", snap.badgeAnchor);
    appendInt(L"BadgePosX", snap.badgeCustomX);
    appendInt(L"BadgePosY", snap.badgeCustomY);

    appendBool(L"ShowStatusToast", snap.showStatusToast);
    appendInt(L"StatusToastSeconds", snap.statusToastSeconds);
    appendInt(L"StatusToastAnchor", snap.statusToastAnchor);
    appendInt(L"StatusToastPosX", snap.statusToastCustomX);
    appendInt(L"StatusToastPosY", snap.statusToastCustomY);

    appendBool(L"CheckForUpdatesOnLaunch", snap.checkForUpdatesOnLaunch);
    appendBool(L"KeepOldBackups", snap.keepOldBackups);

    if (!snap.customUpdateUrl.empty()) {
        out.append(L"\r\n[Updates]\r\n");
        appendKV(L"UpdateUrl", Utf8ToWide(snap.customUpdateUrl));
    }

    return out;
}

static void SnapshotAndWriteConfigLocked() {
    if (g_iniPathW.empty()) return;
    std::lock_guard<std::mutex> diskLock(g_diskWriteMutex);
    HudConfig snap{};
    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        snap = g_cfg;
    }
    AtomicWriteUtf16Ini(g_iniPathW, SerializeConfigToIni(snap));
}

static DWORD WINAPI ConfigWriterThread(LPVOID) {
    while (g_configSaveEvent && WaitForSingleObject(g_configSaveEvent, INFINITE) == WAIT_OBJECT_0) {
        if (g_shuttingDown.load(std::memory_order_acquire)) {
            if (g_configDirty.exchange(false, std::memory_order_acq_rel)) {
                SnapshotAndWriteConfigLocked();
            }
            break;
        }
        Sleep(200); // Coalesce rapid clicks into a single off-thread disk write
        ResetEvent(g_configSaveEvent);
        if (!g_configDirty.exchange(false, std::memory_order_acq_rel)) continue;
        SnapshotAndWriteConfigLocked();
    }
    return 0;
}

static void SaveConfig() {
    HudConfig snap{};
    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        SyncFastConfigAtomicsLocked(g_cfg);
        snap = g_cfg;
    }
    SyncHideFlagsFast(snap, g_isHidden.load(std::memory_order_relaxed));

    if (g_configSaveEvent) {
        g_configDirty.store(true, std::memory_order_release);
        SetEvent(g_configSaveEvent);
        return;
    }
    SnapshotAndWriteConfigLocked();
}

static void FlushPendingConfigSync() {
    if (!g_configDirty.exchange(false, std::memory_order_acq_rel)) return;
    SnapshotAndWriteConfigLocked();
}

// ------------------------- In-Game GitHub Releases Update Checker -------------------------

enum class UpdateState : int {
    Idle = 0,
    Checking = 1,
    UpToDate = 2,
    Available = 3,
    Downloading = 4,
    Installed = 5,
    Error = 6
};

struct UpdateInfo {
    UpdateState state = UpdateState::Idle;
    std::string latestVersion;
    std::string changelog;
    std::string downloadUrl;
    std::string releasePageUrl;
    std::string statusMessage;
    std::string backupAsiName;
    std::string backupIniName;
    uint64_t bytesDownloaded = 0;
    uint64_t totalBytes = 0;
};

static std::mutex g_updateMutex;
static UpdateInfo g_updateInfo;
static std::atomic<bool> g_updatePopupOpen{ false };
static std::atomic<bool> g_updateWorkerRunning{ false };
static std::atomic<bool> g_updateInstalledInSession{ false };
static std::atomic<uint64_t> g_updateInfoVersion{ 1 };

static std::wstring GetParentDirW(const std::wstring& fullPath) {
    const size_t slash = fullPath.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return L"";
    return fullPath.substr(0, slash + 1);
}

static std::string NormalizeVersionTag(const std::string& raw) {
    std::string s = TrimWhitespace(raw.c_str());
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) {
        s.erase(s.begin());
    }
    return s;
}

static bool ParseSemVer(const std::string& raw, int outParts[3], bool* outHasPrerelease = nullptr) {
    outParts[0] = outParts[1] = outParts[2] = 0;
    if (outHasPrerelease) *outHasPrerelease = false;
    const std::string s = NormalizeVersionTag(raw);
    if (s.empty()) return false;

    int part = 0;
    bool hasDigitsInPart = false;
    bool anyDigits = false;
    for (size_t i = 0; i < s.size() && part < 3; ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (std::isdigit(c)) {
            if (outParts[part] > 100000000) return false; // Prevent signed overflow
            outParts[part] = outParts[part] * 10 + static_cast<int>(c - '0');
            hasDigitsInPart = true;
            anyDigits = true;
        }
        else if (c == '.') {
            if (!hasDigitsInPart) return false;
            ++part;
            hasDigitsInPart = false;
        }
        else if (c == '-') {
            if (outHasPrerelease) *outHasPrerelease = true;
            break;
        }
        else {
            break;
        }
    }
    return anyDigits && hasDigitsInPart;
}

static bool IsRemoteVersionNewer(const std::string& remoteVer, const std::string& localVer) {
    int r[3]{}, l[3]{};
    bool rPre = false, lPre = false;
    if (!ParseSemVer(remoteVer, r, &rPre) || !ParseSemVer(localVer, l, &lPre)) return false;
    for (int i = 0; i < 3; ++i) {
        if (r[i] != l[i]) return r[i] > l[i];
    }
    // Stable release (e.g. 1.2.0) is newer than prerelease (e.g. 1.2.0-beta)
    return lPre && !rPre;
}

static bool ParseHex4(const std::string& s, size_t pos, size_t end, uint32_t& outVal) {
    if (pos + 4 > end) return false;
    uint32_t code = 0;
    for (int k = 0; k < 4; ++k) {
        const char hc = s[pos + static_cast<size_t>(k)];
        code <<= 4;
        if (hc >= '0' && hc <= '9') code |= static_cast<uint32_t>(hc - '0');
        else if (hc >= 'a' && hc <= 'f') code |= static_cast<uint32_t>(10 + hc - 'a');
        else if (hc >= 'A' && hc <= 'F') code |= static_cast<uint32_t>(10 + hc - 'A');
        else return false;
    }
    outVal = code;
    return true;
}

static void AppendUtf8Codepoint(std::string& out, uint32_t cp) {
    if (cp < 0x80u) {
        out.push_back(static_cast<char>(cp));
    }
    else if (cp < 0x800u) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
    else if (cp < 0x10000u) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
    else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

static bool ExtractJsonStringAt(const std::string& json, size_t startPos, size_t endPos, std::string& outVal, size_t* outEndPos = nullptr) {
    const size_t limit = (endPos < json.size()) ? endPos : json.size();
    if (startPos >= limit || json[startPos] != '"') return false;
    std::string res;
    size_t i = startPos + 1;
    while (i < limit) {
        const char c = json[i++];
        if (c == '"') {
            outVal = std::move(res);
            if (outEndPos) *outEndPos = i;
            return true;
        }
        if (c == '\\' && i < limit) {
            const char esc = json[i++];
            switch (esc) {
            case '"':  res.push_back('"'); break;
            case '\\': res.push_back('\\'); break;
            case '/':  res.push_back('/'); break;
            case 'b':  res.push_back('\b'); break;
            case 'f':  res.push_back('\f'); break;
            case 'n':  res.push_back('\n'); break;
            case 'r':  break; // Normalize CRLF to LF for ImGui display
            case 't':  res.push_back('\t'); break;
            case 'u': {
                uint32_t code = 0;
                if (ParseHex4(json, i, limit, code)) {
                    i += 4;
                    // Decode UTF-16 surrogate pairs (e.g. emojis in GitHub release notes)
                    if (code >= 0xD800u && code <= 0xDBFFu &&
                        i + 6 <= limit && json[i] == '\\' && json[i + 1] == 'u') {
                        uint32_t low = 0;
                        if (ParseHex4(json, i + 2, limit, low) && low >= 0xDC00u && low <= 0xDFFFu) {
                            i += 6;
                            code = 0x10000u + (((code - 0xD800u) << 10) | (low - 0xDC00u));
                        }
                    }
                    if (code < 0xD800u || code > 0xDFFFu) {
                        AppendUtf8Codepoint(res, code);
                    }
                }
                break;
            }
            default:
                res.push_back(esc);
                break;
            }
        }
        else if (c != '\r') {
            res.push_back(c);
        }
    }
    return false;
}

static size_t SkipJsonWhitespace(const std::string& json, size_t pos, size_t end) {
    while (pos < end && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
    return pos;
}

static size_t SkipJsonString(const std::string& json, size_t pos, size_t end) {
    if (pos >= end || json[pos] != '"') return pos;
    ++pos;
    while (pos < end) {
        const char c = json[pos++];
        if (c == '\\') {
            if (pos < end) ++pos;
        }
        else if (c == '"') {
            return pos;
        }
    }
    return end;
}

static size_t SkipJsonValue(const std::string& json, size_t pos, size_t end) {
    pos = SkipJsonWhitespace(json, pos, end);
    if (pos >= end) return end;

    const char c = json[pos];
    if (c == '"') {
        return SkipJsonString(json, pos, end);
    }
    if (c == '{' || c == '[') {
        int depth = 0;
        while (pos < end) {
            const char ch = json[pos];
            if (ch == '"') {
                pos = SkipJsonString(json, pos, end);
                continue;
            }
            if (ch == '{' || ch == '[') ++depth;
            else if (ch == '}' || ch == ']') {
                --depth;
                ++pos;
                if (depth == 0) return pos;
                continue;
            }
            ++pos;
        }
        return end;
    }
    while (pos < end && json[pos] != ',' && json[pos] != '}' && json[pos] != ']' &&
        !std::isspace(static_cast<unsigned char>(json[pos]))) {
        ++pos;
    }
    return pos;
}

static bool FindJsonObjectFieldValue(
    const std::string& json,
    size_t objStart,
    size_t objEnd,
    const char* targetKey,
    size_t& outValStart,
    size_t& outValEnd
) {
    size_t p = SkipJsonWhitespace(json, objStart, objEnd);
    if (p >= objEnd || json[p] != '{') return false;
    ++p;

    while (p < objEnd) {
        p = SkipJsonWhitespace(json, p, objEnd);
        if (p >= objEnd || json[p] == '}') return false;
        if (json[p] != '"') return false;

        std::string key;
        size_t afterKey = 0;
        if (!ExtractJsonStringAt(json, p, objEnd, key, &afterKey)) return false;

        p = SkipJsonWhitespace(json, afterKey, objEnd);
        if (p >= objEnd || json[p] != ':') return false;
        p = SkipJsonWhitespace(json, p + 1, objEnd);

        const size_t valStart = p;
        const size_t valEnd = SkipJsonValue(json, valStart, objEnd);
        if (key == targetKey) {
            outValStart = valStart;
            outValEnd = valEnd;
            return true;
        }

        p = SkipJsonWhitespace(json, valEnd, objEnd);
        if (p < objEnd && json[p] == ',') ++p;
    }
    return false;
}

static bool ExtractJsonObjectFieldString(
    const std::string& json,
    size_t objStart,
    size_t objEnd,
    const char* key,
    std::string& outVal
) {
    size_t valStart = 0, valEnd = 0;
    if (!FindJsonObjectFieldValue(json, objStart, objEnd, key, valStart, valEnd)) return false;
    if (valStart >= valEnd || json[valStart] != '"') return false;
    return ExtractJsonStringAt(json, valStart, valEnd, outVal);
}

static std::string ExtractReleaseAssetDownloadUrl(const std::string& json) {
    size_t assetsStart = 0, assetsEnd = 0;
    if (!FindJsonObjectFieldValue(json, 0, json.size(), "assets", assetsStart, assetsEnd)) return {};
    if (assetsStart >= assetsEnd || json[assetsStart] != '[') return {};

    const std::string wantedLower = ToLowerAscii(kReleaseAssetName);
    std::string fallbackAsiUrl;
    size_t p = assetsStart + 1;

    while (p < assetsEnd) {
        p = SkipJsonWhitespace(json, p, assetsEnd);
        if (p >= assetsEnd || json[p] == ']') break;

        const size_t itemStart = p;
        const size_t itemEnd = SkipJsonValue(json, itemStart, assetsEnd);
        if (itemStart < itemEnd && json[itemStart] == '{') {
            std::string assetName;
            std::string dlUrl;
            if (ExtractJsonObjectFieldString(json, itemStart, itemEnd, "name", assetName) &&
                ExtractJsonObjectFieldString(json, itemStart, itemEnd, "browser_download_url", dlUrl) &&
                IsHttpOrHttpsUrl(dlUrl, kIsTestBuild)) {
                const std::string nameLower = ToLowerAscii(assetName);
                if (nameLower == wantedLower) {
                    return dlUrl;
                }
                if (fallbackAsiUrl.empty() && nameLower.size() >= 4 &&
                    nameLower.compare(nameLower.size() - 4, 4, ".asi") == 0) {
                    fallbackAsiUrl = dlUrl;
                }
            }
        }

        p = SkipJsonWhitespace(json, itemEnd, assetsEnd);
        if (p < assetsEnd && json[p] == ',') ++p;
    }
    return fallbackAsiUrl;
}

static void SetUpdateErrorState(bool isManual, const std::string& err) {
    {
        std::lock_guard<std::mutex> lock(g_updateMutex);
        if (isManual) {
            g_updateInfo.state = UpdateState::Error;
            g_updateInfo.statusMessage = err;
        }
        else {
            g_updateInfo.state = UpdateState::Idle;
            g_updateInfo.statusMessage.clear();
        }
        g_updateInfoVersion.fetch_add(1, std::memory_order_release);
    }
    g_updateWorkerRunning.store(false, std::memory_order_release);
}

// Uses https:// for GitHub Releases (and allows http:// only when kIsTestBuild is true)
static bool WinHttpRequestToMemoryOrFile(
    const std::string& urlUtf8,
    std::string* outBody,
    const std::wstring* outFilePath,
    bool trackDownloadProgress,
    std::string& outError
) {
    if (!IsHttpOrHttpsUrl(urlUtf8, kIsTestBuild)) {
        outError = "Unsupported or invalid update URL scheme.";
        return false;
    }
    const std::wstring urlW = Utf8ToWide(urlUtf8);
    if (urlW.empty()) {
        outError = "Invalid URL.";
        return false;
    }

    URL_COMPONENTSW uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t hostBuf[256]{};
    wchar_t pathBuf[2048]{};
    wchar_t extraBuf[2048]{};
    uc.lpszHostName = hostBuf;
    uc.dwHostNameLength = static_cast<DWORD>(sizeof(hostBuf) / sizeof(hostBuf[0]));
    uc.lpszUrlPath = pathBuf;
    uc.dwUrlPathLength = static_cast<DWORD>(sizeof(pathBuf) / sizeof(pathBuf[0]));
    uc.lpszExtraInfo = extraBuf;
    uc.dwExtraInfoLength = static_cast<DWORD>(sizeof(extraBuf) / sizeof(extraBuf[0]));

    if (!WinHttpCrackUrl(urlW.c_str(), static_cast<DWORD>(urlW.size()), 0, &uc)) {
        outError = "Failed to parse update URL.";
        return false;
    }
    if (uc.nScheme != INTERNET_SCHEME_HTTPS && !(kIsTestBuild && uc.nScheme == INTERNET_SCHEME_HTTP)) {
        outError = "Unsupported URL scheme.";
        return false;
    }

    const bool isHttps = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring path(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (path.empty()) path = L"/";
    if (uc.dwExtraInfoLength > 0) {
        path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    }

    const std::wstring userAgent = L"TK8-CustomTitle-ASI/" + Utf8ToWide(kModVersion);
    HINTERNET hSession = WinHttpOpen(
        userAgent.c_str(),
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0
    );
    if (!hSession) {
        outError = "WinHTTP session failed.";
        return false;
    }

    WinHttpSetTimeouts(hSession, 6000, 8000, 10000, 20000);
    DWORD redirectPolicy = kIsTestBuild
        ? WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS
        : WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    WinHttpSetOption(hSession, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));

    bool ok = false;
    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), uc.nPort, 0);
    if (hConnect) {
        const DWORD reqFlags = isHttps ? WINHTTP_FLAG_SECURE : 0;
        HINTERNET hRequest = WinHttpOpenRequest(
            hConnect,
            L"GET",
            path.c_str(),
            nullptr,
            WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES,
            reqFlags
        );
        if (hRequest) {
            const wchar_t* headers = outFilePath
                ? L"Accept: application/octet-stream\r\n"
                : L"Accept: application/vnd.github+json\r\n";

            if (WinHttpSendRequest(hRequest, headers, static_cast<DWORD>(-1), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                WinHttpReceiveResponse(hRequest, nullptr)) {
                DWORD statusCode = 0;
                DWORD statusSize = sizeof(statusCode);
                WinHttpQueryHeaders(
                    hRequest,
                    WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                    WINHTTP_HEADER_NAME_BY_INDEX,
                    &statusCode,
                    &statusSize,
                    WINHTTP_NO_HEADER_INDEX
                );

                if (statusCode == 200) {
                    wchar_t lenBuf[64]{};
                    DWORD lenBufBytes = sizeof(lenBuf);
                    uint64_t contentLen = 0;
                    if (WinHttpQueryHeaders(
                        hRequest,
                        WINHTTP_QUERY_CONTENT_LENGTH,
                        WINHTTP_HEADER_NAME_BY_INDEX,
                        lenBuf,
                        &lenBufBytes,
                        WINHTTP_NO_HEADER_INDEX
                    )) {
                        contentLen = std::wcstoull(lenBuf, nullptr, 10);
                    }
                    constexpr uint64_t kMaxDiskDownloadBytes = 64ull * 1024ull * 1024ull;
                    if (outFilePath && contentLen > kMaxDiskDownloadBytes) {
                        outError = "Update file exceeds maximum allowed size.";
                    }
                    else {
                        if (trackDownloadProgress) {
                            std::lock_guard<std::mutex> lock(g_updateMutex);
                            g_updateInfo.bytesDownloaded = 0;
                            g_updateInfo.totalBytes = contentLen;
                            g_updateInfoVersion.fetch_add(1, std::memory_order_release);
                        }

                        HANDLE hFile = INVALID_HANDLE_VALUE;
                        if (outFilePath) {
                            hFile = CreateFileW(
                                outFilePath->c_str(),
                                GENERIC_WRITE,
                                0,
                                nullptr,
                                CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL,
                                nullptr
                            );
                        }

                        if (!outFilePath || hFile != INVALID_HANDLE_VALUE) {
                            bool readOk = true;
                            uint64_t totalRead = 0;
                            std::vector<char> chunk(16384);

                            while (!g_shuttingDown.load(std::memory_order_acquire)) {
                                DWORD avail = 0;
                                if (!WinHttpQueryDataAvailable(hRequest, &avail)) {
                                    readOk = false;
                                    break;
                                }
                                if (avail == 0) break;

                                DWORD toRead = (avail > chunk.size()) ? static_cast<DWORD>(chunk.size()) : avail;
                                DWORD didRead = 0;
                                if (!WinHttpReadData(hRequest, chunk.data(), toRead, &didRead)) {
                                    readOk = false;
                                    break;
                                }
                                if (didRead == 0) break;

                                totalRead += didRead;
                                if (outBody) {
                                    if (totalRead > 2u * 1024u * 1024u) {
                                        readOk = false;
                                        outError = "Release response too large.";
                                        break;
                                    }
                                    outBody->append(chunk.data(), didRead);
                                }
                                if (hFile != INVALID_HANDLE_VALUE) {
                                    if (totalRead > kMaxDiskDownloadBytes) {
                                        readOk = false;
                                        outError = "Update download exceeded maximum allowed size.";
                                        break;
                                    }
                                    DWORD written = 0;
                                    if (!WriteFile(hFile, chunk.data(), didRead, &written, nullptr) || written != didRead) {
                                        readOk = false;
                                        outError = "Failed writing temporary update file.";
                                        break;
                                    }
                                }
                                if (trackDownloadProgress) {
                                    std::lock_guard<std::mutex> lock(g_updateMutex);
                                    g_updateInfo.bytesDownloaded = totalRead;
                                    g_updateInfoVersion.fetch_add(1, std::memory_order_release);
                                }
                            }

                            if (hFile != INVALID_HANDLE_VALUE) {
                                if (readOk) FlushFileBuffers(hFile);
                                CloseHandle(hFile);
                            }
                            if (g_shuttingDown.load(std::memory_order_acquire)) {
                                outError = "Download cancelled on shutdown.";
                            }
                            else if (readOk && totalRead > 0 && (contentLen == 0 || totalRead == contentLen)) {
                                ok = true;
                            }
                            else if (outError.empty()) {
                                outError = (contentLen > 0 && totalRead != contentLen)
                                    ? "Download truncated before completion."
                                    : "Download interrupted or empty response.";
                            }
                        }
                        else {
                            outError = "Could not create temporary update file.";
                        }
                    }
                }
                else {
                    char msg[64]{};
                    std::snprintf(msg, sizeof(msg), "Server returned HTTP %lu.", statusCode);
                    outError = msg;
                }
            }
            else {
                outError = "Unable to reach update server.";
            }
            WinHttpCloseHandle(hRequest);
        }
        else {
            outError = "Failed to create HTTP request.";
        }
        WinHttpCloseHandle(hConnect);
    }
    else {
        outError = "Failed to connect to update server.";
    }

    WinHttpCloseHandle(hSession);
    return ok;
}

static void CleanupStaleUpdateFilesOnLaunch() {
    if (g_modulePathW.empty()) return;

    DeleteFileW((g_modulePathW + L".tmp").c_str());
    DeleteFileW((g_modulePathW + L".old_tmp").c_str());

    bool keepBackups = true;
    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        keepBackups = g_cfg.keepOldBackups;
    }
    if (keepBackups) return;

    const std::wstring dir = GetParentDirW(g_modulePathW);
    const std::wstring prefixW = Utf8ToWide(kBackupPrefix);
    const std::wstring patterns[2] = {
        dir + prefixW + L"_v*.asi.old",
        dir + prefixW + L"_v*.ini.old"
    };
    for (const auto& pat : patterns) {
        WIN32_FIND_DATAW fd{};
        HANDLE hFind = FindFirstFileW(pat.c_str(), &fd);
        if (hFind != INVALID_HANDLE_VALUE) {
            do {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
                    DeleteFileW((dir + fd.cFileName).c_str());
                }
            } while (FindNextFileW(hFind, &fd));
            FindClose(hFind);
        }
    }
}

static DWORD WINAPI UpdateCheckThread(LPVOID param) {
    const bool isManual = (param != nullptr);

    if (g_updateInstalledInSession.load(std::memory_order_acquire)) {
        {
            std::lock_guard<std::mutex> lock(g_updateMutex);
            g_updateInfo.state = UpdateState::Installed;
            g_updateInfo.statusMessage = "Update already installed (v" + g_updateInfo.latestVersion + "). Restart Tekken 8 to apply.";
            g_updateInfoVersion.fetch_add(1, std::memory_order_release);
        }
        g_updateWorkerRunning.store(false, std::memory_order_release);
        return 0;
    }

    std::string targetUrl = kDefaultUpdateApiUrl;
    if constexpr (kIsTestBuild) {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        if (!g_cfg.customUpdateUrl.empty()) {
            targetUrl = g_cfg.customUpdateUrl;
        }
    }

    std::string body;
    std::string err;
    if (!WinHttpRequestToMemoryOrFile(targetUrl, &body, nullptr, false, err)) {
        SetUpdateErrorState(isManual, err);
        return 0;
    }

    std::string tagName;
    if (!ExtractJsonObjectFieldString(body, 0, body.size(), "tag_name", tagName) || tagName.empty()) {
        SetUpdateErrorState(isManual, "Invalid release metadata (missing tag_name).");
        return 0;
    }

    std::string changelog;
    ExtractJsonObjectFieldString(body, 0, body.size(), "body", changelog);
    if (changelog.empty()) changelog = "No changelog provided for this release.";

    std::string htmlUrl;
    if (!ExtractJsonObjectFieldString(body, 0, body.size(), "html_url", htmlUrl) ||
        !IsHttpOrHttpsUrl(htmlUrl, kIsTestBuild)) {
        htmlUrl = kDefaultReleasePageUrl;
    }

    const std::string assetUrl = ExtractReleaseAssetDownloadUrl(body);
    const std::string cleanRemote = NormalizeVersionTag(tagName);

    if (IsRemoteVersionNewer(cleanRemote, kModVersion)) {
        {
            std::lock_guard<std::mutex> lock(g_updateMutex);
            g_updateInfo.state = UpdateState::Available;
            g_updateInfo.latestVersion = cleanRemote;
            g_updateInfo.changelog = changelog;
            g_updateInfo.downloadUrl = assetUrl;
            g_updateInfo.releasePageUrl = htmlUrl;
            g_updateInfo.statusMessage = "Update available: v" + cleanRemote;
            g_updateInfo.bytesDownloaded = 0;
            g_updateInfo.totalBytes = 0;
            g_updateInfoVersion.fetch_add(1, std::memory_order_release);
        }
        g_updatePopupOpen.store(true, std::memory_order_release);
    }
    else {
        std::lock_guard<std::mutex> lock(g_updateMutex);
        g_updateInfo.state = UpdateState::UpToDate;
        g_updateInfo.latestVersion = cleanRemote;
        g_updateInfo.statusMessage = "Up to date (v" + std::string(kModVersion) + ")";
        g_updateInfoVersion.fetch_add(1, std::memory_order_release);
    }

    g_updateWorkerRunning.store(false, std::memory_order_release);
    return 0;
}

static bool VerifyDownloadedBinaryHeader(const std::wstring& tmpPath, std::string& outError) {
    HANDLE h = CreateFileW(tmpPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        outError = "Could not open downloaded file for verification.";
        return false;
    }

    LARGE_INTEGER fileSize{};
    const bool gotSize = GetFileSizeEx(h, &fileSize) != 0;
    unsigned char buf[4096]{};
    DWORD bytesRead = 0;
    const bool readOk = ReadFile(h, buf, sizeof(buf), &bytesRead, nullptr) != 0;
    CloseHandle(h);

    const LONGLONG minBytes = kIsTestBuild ? 2 : 4096;
    if (!gotSize || fileSize.QuadPart < minBytes || !readOk || bytesRead < 2 || buf[0] != 'M' || buf[1] != 'Z') {
        outError = "Downloaded file failed PE (MZ) verification.";
        return false;
    }

    if constexpr (!kIsTestBuild) {
        if (bytesRead < sizeof(IMAGE_DOS_HEADER)) {
            outError = "Downloaded file has truncated DOS header.";
            return false;
        }
        IMAGE_DOS_HEADER dos{};
        std::memcpy(&dos, buf, sizeof(dos));
        if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0 ||
            static_cast<size_t>(dos.e_lfanew) + sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER) > bytesRead) {
            outError = "Downloaded file failed PE header layout verification.";
            return false;
        }
        DWORD ntSig = 0;
        IMAGE_FILE_HEADER fileHdr{};
        std::memcpy(&ntSig, buf + dos.e_lfanew, sizeof(ntSig));
        std::memcpy(&fileHdr, buf + dos.e_lfanew + sizeof(DWORD), sizeof(fileHdr));
        if (ntSig != IMAGE_NT_SIGNATURE ||
            fileHdr.Machine != IMAGE_FILE_MACHINE_AMD64 ||
            (fileHdr.Characteristics & IMAGE_FILE_DLL) == 0) {
            outError = "Downloaded file is not a valid x64 DLL/ASI binary.";
            return false;
        }
    }

    return true;
}

static DWORD WINAPI UpdateDownloadThread(LPVOID) {
    if (g_updateInstalledInSession.load(std::memory_order_acquire)) {
        g_updateWorkerRunning.store(false, std::memory_order_release);
        return 0;
    }

    std::string dlUrl;
    std::string targetVer;
    {
        std::lock_guard<std::mutex> lock(g_updateMutex);
        dlUrl = g_updateInfo.downloadUrl;
        targetVer = g_updateInfo.latestVersion;
        g_updateInfo.state = UpdateState::Downloading;
        g_updateInfo.statusMessage = "Downloading v" + targetVer + "...";
        g_updateInfo.bytesDownloaded = 0;
        g_updateInfo.totalBytes = 0;
        g_updateInfoVersion.fetch_add(1, std::memory_order_release);
    }

    if (dlUrl.empty() || g_modulePathW.empty()) {
        SetUpdateErrorState(true, "Release asset download URL not found.");
        return 0;
    }

    const std::wstring tmpPath = g_modulePathW + L".tmp";
    std::string err;
    if (!WinHttpRequestToMemoryOrFile(dlUrl, nullptr, &tmpPath, true, err)) {
        DeleteFileW(tmpPath.c_str());
        SetUpdateErrorState(true, err);
        return 0;
    }

    if (!VerifyDownloadedBinaryHeader(tmpPath, err)) {
        DeleteFileW(tmpPath.c_str());
        SetUpdateErrorState(true, err);
        return 0;
    }

    bool keepBackups = true;
    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        keepBackups = g_cfg.keepOldBackups;
    }

    FlushPendingConfigSync();

    const std::wstring dir = GetParentDirW(g_modulePathW);
    const std::string verTag = NormalizeVersionTag(kModVersion);
    const std::string backupAsiUtf8 = std::string(kBackupPrefix) + "_v" + verTag + ".asi.old";
    const std::string backupIniUtf8 = std::string(kBackupPrefix) + "_v" + verTag + ".ini.old";

    const std::wstring backupAsiPath = keepBackups
        ? (dir + Utf8ToWide(backupAsiUtf8))
        : (g_modulePathW + L".old_tmp");

    if (!MoveFileExW(g_modulePathW.c_str(), backupAsiPath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmpPath.c_str());
        SetUpdateErrorState(true, "Failed to rename active .asi (check folder permissions).");
        return 0;
    }

    if (!MoveFileExW(tmpPath.c_str(), g_modulePathW.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        MoveFileExW(backupAsiPath.c_str(), g_modulePathW.c_str(), MOVEFILE_REPLACE_EXISTING);
        DeleteFileW(tmpPath.c_str());
        SetUpdateErrorState(true, "Failed to install downloaded .asi; original restored.");
        return 0;
    }

    bool iniBackedUp = false;
    if (keepBackups && !g_iniPathW.empty()) {
        const std::wstring backupIniPath = dir + Utf8ToWide(backupIniUtf8);
        std::lock_guard<std::mutex> diskLock(g_diskWriteMutex);
        iniBackedUp = (CopyFileW(g_iniPathW.c_str(), backupIniPath.c_str(), FALSE) != 0);
    }

    g_updateInstalledInSession.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(g_updateMutex);
        g_updateInfo.state = UpdateState::Installed;
        g_updateInfo.statusMessage = "Update installed (v" + targetVer + "). Restart Tekken 8 to apply.";
        g_updateInfo.backupAsiName = keepBackups ? backupAsiUtf8 : "";
        g_updateInfo.backupIniName = (keepBackups && iniBackedUp) ? backupIniUtf8 : "";
        g_updateInfoVersion.fetch_add(1, std::memory_order_release);
    }

    g_updateWorkerRunning.store(false, std::memory_order_release);
    return 0;
}

static void StartUpdateCheckAsync(bool isManual) {
    if (g_shuttingDown.load(std::memory_order_acquire)) return;
    if (g_updateWorkerRunning.exchange(true, std::memory_order_acq_rel)) return;
    {
        std::lock_guard<std::mutex> lock(g_updateMutex);
        g_updateInfo.state = UpdateState::Checking;
        g_updateInfo.statusMessage = "Checking for updates...";
        g_updateInfoVersion.fetch_add(1, std::memory_order_release);
    }
    HANDLE h = CreateThread(nullptr, 0, UpdateCheckThread, isManual ? reinterpret_cast<LPVOID>(1) : nullptr, 0, nullptr);
    if (h) CloseHandle(h);
    else SetUpdateErrorState(isManual, "Failed to start update check thread.");
}

static void StartUpdateDownloadAsync() {
    if (g_shuttingDown.load(std::memory_order_acquire)) return;
    if (g_updateInstalledInSession.load(std::memory_order_acquire)) return;
    if (g_updateWorkerRunning.exchange(true, std::memory_order_acq_rel)) return;
    HANDLE h = CreateThread(nullptr, 0, UpdateDownloadThread, nullptr, 0, nullptr);
    if (h) CloseHandle(h);
    else SetUpdateErrorState(true, "Failed to start update download thread.");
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
static SDK::UClass* g_imageClass = nullptr;
static SDK::UClass* g_matInstDynamicClass = nullptr;
static SDK::UClass* g_makuaiClass = nullptr;
static SDK::UClass* g_resultNewClass = nullptr;
static SDK::UClass* g_retainerBoxClass = nullptr;
static SDK::UClass* g_textBlockClass = nullptr;
static SDK::UClass* g_akAudioEventClass = nullptr;
static SDK::UClass* g_practiceClass = nullptr;
static SDK::UClass* g_ms2DTransformSectionClass = nullptr;
static SDK::UClass* g_msMarginSectionClass = nullptr;

static SDK::UObject* g_kismetStringLibCDO = nullptr;
static SDK::UObject* g_kismetTextLibCDO = nullptr;
static SDK::UFunction* g_getVisibilityFunc = nullptr;
static SDK::UFunction* g_setVisibilityFunc = nullptr;
static SDK::UFunction* g_setRenderOpacityFunc = nullptr;
static SDK::UFunction* g_playAnimationFunc = nullptr;
static SDK::UFunction* g_getParentFunc = nullptr;
static SDK::UFunction* g_k2GetTexParamFunc = nullptr;
static SDK::UFunction* g_convStringToNameFunc = nullptr;
static SDK::UFunction* g_textBlockGetTextFunc = nullptr;
static SDK::UFunction* g_convTextToStringFunc = nullptr;
static SDK::UFunction* g_akLoadDataFunc = nullptr;
static SDK::UFunction* g_akUnloadDataFunc = nullptr;
static SDK::UFunction* g_setScalarParamFunc = nullptr;
static SDK::UFunction* g_k2GetScalarParamFunc = nullptr;
static SDK::UFunction* g_setVectorParamFunc = nullptr;
static SDK::UFunction* g_k2GetVectorParamFunc = nullptr;
static SDK::UFunction* g_setTexParamFunc = nullptr;
static SDK::UFunction* g_retainerRequestRenderFunc = nullptr;

static std::atomic<uint32_t> g_constructNameIdx{ 0 };
static std::atomic<uint32_t> g_destructNameIdx{ 0 };
static std::atomic<uint32_t> g_makuaiOnSetPlayerInfoNameIdx{ 0 };
static std::atomic<uint32_t> g_replayInfoNameIdx{ 0 };
static std::atomic<uint32_t> g_setZoneChainVisNameIdx{ 0 };
static std::atomic<uint32_t> g_csSetPlayerInfoVisNameIdx{ 0 };
static std::atomic<uint32_t> g_csShowSlotPanelNameIdx{ 0 };
static std::atomic<uint32_t> g_csOnCharacterEntryNameIdx{ 0 };
static std::atomic<uint32_t> g_csOnSelected1PNameIdx{ 0 };
static std::atomic<uint32_t> g_csOnSelected2PNameIdx{ 0 };
static std::atomic<uint32_t> g_csOnSelected1P2PNameIdx{ 0 };
static std::atomic<uint32_t> g_csOnSelectedCPUNameIdx{ 0 };
static std::atomic<uint32_t> g_setTextureNameIdx{ 0 };
static std::atomic<uint32_t> g_tickNameIdx{ 0 };

static std::atomic<uint32_t> g_onComboInNameIdx{ 0 };
static std::atomic<uint32_t> g_onComboCountNameIdx{ 0 };
static std::atomic<uint32_t> g_onComboDamageInNameIdx{ 0 };
static std::atomic<uint32_t> g_onComboDamageCountNameIdx{ 0 };
static std::atomic<uint32_t> g_onPunishInMsgNameIdx{ 0 };
static std::atomic<uint32_t> g_onPunishInMsgFuncNameIdx{ 0 };
static std::atomic<uint32_t> g_onCleanHitInMsgNameIdx{ 0 };
static std::atomic<uint32_t> g_onCleanInMsgFuncNameIdx{ 0 };
static std::atomic<uint32_t> g_onCounterHitInMsgNameIdx{ 0 };
static std::atomic<uint32_t> g_onCounterInMsgFuncNameIdx{ 0 };
static std::atomic<uint32_t> g_onTornadoInNameIdx{ 0 };
static std::atomic<uint32_t> g_onTornadoInMsgNameIdx{ 0 };
static std::atomic<uint32_t> g_onTornadeInMsgFuncNameIdx{ 0 };
static std::atomic<uint32_t> g_onTornadoInMsgFuncNameIdx{ 0 };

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
    for (uint32_t n = 0; n < 64u; ++n) {
        if (g_gameMsgAudioTable[slot] == 0 || g_gameMsgAudioTable[slot] == compIdx) {
            g_gameMsgAudioTable[slot] = compIdx;
            return;
        }
        slot = (slot + 1u) & 63u;
    }
}

static inline bool IsGameMsgAudioCompIdx(uint32_t compIdx) {
    if (compIdx == 0) return false;
    uint32_t slot = (compIdx * 2654435761u) & 63u;
    for (uint32_t n = 0; n < 64u; ++n) {
        if (g_gameMsgAudioTable[slot] == 0) return false;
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
    WT_HudDamageOverlay,
    WT_CSInfoL, WT_CSInfoR,
    WT_CSRoster,
    WT_CSPresetL, WT_CSPresetR,
    WT_MakuaiVS,
    WT_MakuaiCharNameL, WT_MakuaiCharNameR,
    WT_MakuaiStageName,
    WT_MakuaiStageBg,
    WT_MakuaiPlayerArea,
    WT_PostMatchBg,
    WT_PostMatchWinnerName,
    WT_PostMatchFightMoney,
    WT_PostMatchFightPass,
    WT_ResultCaptureOverlay,
    WT_ResultCaptureChar,
    WT_StatusCombo,
    WT_StatusComboDamage,
    WT_StatusPunish,
    WT_StatusClean,
    WT_StatusCounter,
    WT_StatusTornado,
    WT_StatusSuccess
};

struct NameIdSlot {
    uint32_t compIdx = 0;
    uint8_t tag = WT_None;
};

static NameIdSlot g_widgetNameTable[256]{};

static bool g_gobjectsMatchedStatic = false;
static std::atomic<bool> g_resolverReady{ false };
static std::atomic<bool> g_resolverDone{ false };
static std::mutex g_resolverStatusMutex;
static char g_resolverStatus[256] = "Initializing...";

static void SetResolverStatus(const char* text) {
    std::lock_guard<std::mutex> lock(g_resolverStatusMutex);
    std::snprintf(g_resolverStatus, sizeof(g_resolverStatus), "%s", text ? text : "");
}

static std::string GetResolverStatusCopy() {
    std::lock_guard<std::mutex> lock(g_resolverStatusMutex);
    return std::string(g_resolverStatus);
}

using ProcessEventFn = void(__fastcall*)(SDK::UObject*, SDK::UFunction*, void*);
static ProcessEventFn oProcessEvent = nullptr;

static inline void CallEngineFunc(SDK::UObject* obj, SDK::UFunction* fn, void* params) {
    if (!obj || !fn || !oProcessEvent) return;
    oProcessEvent(obj, fn, params);
}

// Used ONLY during one-time startup discovery / bus validation (never in hot ProcessEvent / sweep loops)
static bool IsReadableMemory(const void* ptr, size_t size) {
    if (!ptr || size == 0) return false;
    const uintptr_t start = reinterpret_cast<uintptr_t>(ptr);
    if (start < 0x10000 || start > UINTPTR_MAX - size) return false;
    const uintptr_t end = start + size;

    const DWORD readableMask = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
        PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;

    uintptr_t cur = start;
    while (cur < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<const void*>(cur), &mbi, sizeof(mbi)) == 0) return false;
        if (mbi.State != MEM_COMMIT) return false;
        if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
        if ((mbi.Protect & readableMask) == 0) return false;

        const uintptr_t regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (regionEnd <= cur) return false;
        cur = regionEnd;
    }
    return true;
}

static inline bool IsLikelyValidPtr(const void* ptr) {
    const uintptr_t p = reinterpret_cast<uintptr_t>(ptr);
    return p >= 0x10000 && p < 0x00007FFFFFFFFFFFULL;
}

static constexpr uint32_t kDestroyedObjFlags = 0x00008000u | 0x00010000u; // RF_BeginDestroyed | RF_FinishDestroyed

static inline bool IsLikelyValidUObjectPtr(const void* ptr) {
    const uintptr_t p = reinterpret_cast<uintptr_t>(ptr);
    return p >= 0x10000 && p < 0x00007FFFFFFFFFFFULL && (p & 0x7u) == 0;
}

// Pure-POD SEH read helper (no C++ objects with destructors -> MSVC C2712 safe)
static bool SafeReadUObjectMetaSEH(const SDK::UObject* obj, int32_t* outIndex, uint32_t* outFlags, const SDK::UClass** outClass) {
    __try {
        *outIndex = obj->Index;
        *outFlags = static_cast<uint32_t>(obj->Flags);
        *outClass = obj->Class;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool SafeReadPtrSEH(const void* addr, void** outPtr) {
    __try {
        *outPtr = *reinterpret_cast<void* const*>(addr);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        *outPtr = nullptr;
        return false;
    }
}

static inline bool IsLiveUObjectFast(const SDK::UObject* obj) {
    if (!IsLikelyValidUObjectPtr(obj) || !g_gobjects) return false;
    int32_t idx = -1;
    uint32_t flags = 0;
    const SDK::UClass* cls = nullptr;
    if (!SafeReadUObjectMetaSEH(obj, &idx, &flags, &cls)) return false;
    if (idx < 0 || idx >= g_gobjects->Num()) return false;
    if (g_gobjects->GetByIndex(idx) != obj) return false;
    if ((flags & kDestroyedObjFlags) != 0) return false;
    return IsLikelyValidUObjectPtr(cls);
}

static bool IsValidGObjectsCandidate(uintptr_t addr, bool headerAlreadyVerified = false) {
    if (!headerAlreadyVerified && !IsReadableMemory(reinterpret_cast<void*>(addr), sizeof(FChunkedArrayHeader))) return false;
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

static bool IsValidFNamePoolCandidate(uintptr_t addr, bool headerAlreadyVerified = false) {
    if (!headerAlreadyVerified && !IsReadableMemory(reinterpret_cast<void*>(addr), 0x18)) return false;
    const auto* hdr = reinterpret_cast<const FNamePoolHeader*>(addr);

    if (hdr->CurrentBlock >= 8192) return false;
    if (hdr->CurrentByteCursor == 0 || hdr->CurrentByteCursor > 0x20000) return false;

    const uint8_t* block0 = hdr->Blocks[0];
    if (!IsLikelyValidPtr(block0) || !IsReadableMemory(block0, 32)) return false;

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

template <typename Predicate>
static uintptr_t ScanWritableSections(size_t minSectionSize, size_t headerSize, Predicate&& pred) {
    const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    if (!base) return 0;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;

    const DWORD readableMask = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
        PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;

    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
        if ((sec->Characteristics & IMAGE_SCN_MEM_WRITE) == 0) continue;
        const size_t size = sec->Misc.VirtualSize ? sec->Misc.VirtualSize : sec->SizeOfRawData;
        if (size < minSectionSize || size < headerSize) continue;

        const uintptr_t secStart = base + sec->VirtualAddress;
        const uintptr_t secEnd = secStart + size;

        // Query memory protection once per VirtualQuery region instead of per 8-byte step
        uintptr_t regionCur = secStart;
        while (regionCur < secEnd) {
            MEMORY_BASIC_INFORMATION mbi{};
            if (VirtualQuery(reinterpret_cast<const void*>(regionCur), &mbi, sizeof(mbi)) == 0) break;
            const uintptr_t regionEnd = (std::min)(
                secEnd,
                reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize
                );
            if (regionEnd <= regionCur) break;

            const bool readable = (mbi.State == MEM_COMMIT) &&
                ((mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) == 0) &&
                ((mbi.Protect & readableMask) != 0);

            if (readable && (regionEnd - regionCur) >= headerSize) {
                const uintptr_t scanStart = (regionCur + 7u) & ~static_cast<uintptr_t>(7u);
                const uintptr_t scanEnd = regionEnd - headerSize;
                for (uintptr_t cur = scanStart; cur <= scanEnd; cur += 8) {
                    if (pred(cur)) return cur;
                }
            }
            regionCur = regionEnd;
        }
    }
    return 0;
}

static GObjectsPtr FindGObjects() {
    const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    const uintptr_t staticAddr = base + static_cast<uintptr_t>(SDK::Offsets::GObjects);
    if (IsValidGObjectsCandidate(staticAddr)) {
        g_gobjectsMatchedStatic = true;
        return reinterpret_cast<GObjectsPtr>(staticAddr);
    }

    g_gobjectsMatchedStatic = false;
    const uintptr_t found = ScanWritableSections(
        sizeof(FChunkedArrayHeader),
        sizeof(FChunkedArrayHeader),
        [](uintptr_t cur) { return IsValidGObjectsCandidate(cur, true); }
    );
    return reinterpret_cast<GObjectsPtr>(found);
}

static FNamePoolHeader* FindFNamePool() {
    const uintptr_t found = ScanWritableSections(
        0x100,
        0x18,
        [](uintptr_t cur) { return IsValidFNamePoolCandidate(cur, true); }
    );
    return reinterpret_cast<FNamePoolHeader*>(found);
}

static inline uint32_t GetFNameCompIdx(const SDK::FName& name) {
    uint32_t compIdx = 0;
    std::memcpy(&compIdx, &name, sizeof(uint32_t));
    return compIdx;
}

static inline uint32_t GetFNameNumber(const SDK::FName& name) {
    uint32_t num = 0;
    std::memcpy(&num, reinterpret_cast<const uint8_t*>(&name) + sizeof(uint32_t), sizeof(uint32_t));
    return num;
}

struct FNameEntryView {
    const uint8_t* data = nullptr;
    uint16_t len = 0;
    bool isWide = false;
};

static inline bool ReadFNameEntry(const SDK::FName& name, FNameEntryView* out) {
    if (!g_namePool || !out) return false;

    const uint32_t compIdx = GetFNameCompIdx(name);
    const uint32_t blockIdx = compIdx >> 16;
    const uint32_t byteOffset = (compIdx & 0xFFFFu) * 2u;
    const uint32_t curBlock = g_namePool->CurrentBlock;
    if (blockIdx >= 8192 || blockIdx > curBlock) return false;

    const uint32_t maxBlockBytes = (blockIdx == curBlock) ? g_namePool->CurrentByteCursor : 0x20000u;
    if (byteOffset + 2u > maxBlockBytes) return false;

    const uint8_t* block = g_namePool->Blocks[blockIdx];
    if (!IsLikelyValidPtr(block)) return false;

    const uint8_t* entry = block + byteOffset;
    const uint16_t header = *reinterpret_cast<const uint16_t*>(entry);
    const bool isWide = (header & 1u) != 0;
    const uint16_t len = header >> 6;
    const uint32_t byteLen = static_cast<uint32_t>(len) * (isWide ? 2u : 1u);
    if (byteOffset + 2u + byteLen > maxBlockBytes) return false;

    out->data = entry + 2;
    out->len = len;
    out->isWide = isWide;
    return true;
}

static bool FNameEquals(const SDK::FName& name, const char* target, size_t targetLen) {
    FNameEntryView view{};
    if (!ReadFNameEntry(name, &view) || view.len != targetLen) return false;
    if (!view.isWide) return std::memcmp(view.data, target, targetLen) == 0;

    const auto* wideChars = reinterpret_cast<const wchar_t*>(view.data);
    for (size_t i = 0; i < targetLen; ++i) {
        if (wideChars[i] != static_cast<wchar_t>(static_cast<unsigned char>(target[i]))) return false;
    }
    return true;
}

static bool FNameEqualsIgnoreCase(const SDK::FName& name, const char* targetLower, size_t targetLen) {
    FNameEntryView view{};
    if (!ReadFNameEntry(name, &view) || view.len != targetLen) return false;

    if (!view.isWide) {
        const auto* chars = reinterpret_cast<const unsigned char*>(view.data);
        for (size_t i = 0; i < targetLen; ++i) {
            if (static_cast<char>(std::tolower(chars[i])) != targetLower[i]) return false;
        }
        return true;
    }

    const auto* wideChars = reinterpret_cast<const wchar_t*>(view.data);
    for (size_t i = 0; i < targetLen; ++i) {
        if (static_cast<uint32_t>(wideChars[i]) > 0x7Fu) return false;
        if (static_cast<char>(std::tolower(static_cast<unsigned char>(wideChars[i]))) != targetLower[i]) return false;
    }
    return true;
}

static bool FNameStartsWith(const SDK::FName& name, const char* prefix, size_t prefixLen) {
    FNameEntryView view{};
    if (!ReadFNameEntry(name, &view) || view.len < prefixLen) return false;
    if (!view.isWide) return std::memcmp(view.data, prefix, prefixLen) == 0;

    const auto* wideChars = reinterpret_cast<const wchar_t*>(view.data);
    for (size_t i = 0; i < prefixLen; ++i) {
        if (wideChars[i] != static_cast<wchar_t>(static_cast<unsigned char>(prefix[i]))) return false;
    }
    return true;
}

static std::string ResolveFName(const SDK::FName& name) {
    FNameEntryView view{};
    if (!ReadFNameEntry(name, &view) || view.len == 0 || view.len > 1024) return {};
    if (!view.isWide) return std::string(reinterpret_cast<const char*>(view.data), view.len);
    return WideToUtf8(reinterpret_cast<const wchar_t*>(view.data), static_cast<int>(view.len));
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
static bool ObjNameEqualsIgnoreCase(const SDK::UObject* obj, const char(&literalLower)[N]) {
    if (!obj) return false;
    if (g_namePool) return FNameEqualsIgnoreCase(obj->Name, literalLower, N - 1);
    if (g_gobjectsMatchedStatic) return ToLowerAscii(obj->GetName()) == literalLower;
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
    uint32_t slot = (compIdx * 2654435761u) & 255u;
    for (uint32_t n = 0; n < 256u; ++n) {
        if (g_widgetNameTable[slot].compIdx == 0 || g_widgetNameTable[slot].compIdx == compIdx) {
            g_widgetNameTable[slot].compIdx = compIdx;
            g_widgetNameTable[slot].tag = tag;
            return;
        }
        slot = (slot + 1u) & 255u;
    }
}

static inline uint8_t LookupWidgetNameTag(uint32_t compIdx) {
    if (compIdx == 0) return WT_None;
    uint32_t slot = (compIdx * 2654435761u) & 255u;
    for (uint32_t n = 0; n < 256u; ++n) {
        if (g_widgetNameTable[slot].compIdx == 0) return WT_None;
        if (g_widgetNameTable[slot].compIdx == compIdx) return g_widgetNameTable[slot].tag;
        slot = (slot + 1u) & 255u;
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
            uint8_t ExtraPad[0x20];
        } params{};
        params.InString = SDK::FString(s);
        CallEngineFunc(g_kismetStringLibCDO, g_convStringToNameFunc, &params);
        return GetFNameCompIdx(params.ReturnValue);
        };

    g_constructNameIdx.store(resolveIdx(L"Construct"), std::memory_order_relaxed);
    g_destructNameIdx.store(resolveIdx(L"Destruct"), std::memory_order_relaxed);
    g_makuaiOnSetPlayerInfoNameIdx.store(resolveIdx(L"OnSetPlayerInformation"), std::memory_order_relaxed);
    g_replayInfoNameIdx.store(resolveIdx(L"WBP_UI_Replay_Info_C"), std::memory_order_relaxed);
    g_setZoneChainVisNameIdx.store(resolveIdx(L"SetZoneChainVisibility"), std::memory_order_relaxed);
    g_csSetPlayerInfoVisNameIdx.store(resolveIdx(L"SetPlayerInfoVisibility"), std::memory_order_relaxed);
    g_csShowSlotPanelNameIdx.store(resolveIdx(L"OnShowSlotPanelUMG"), std::memory_order_relaxed);
    g_csOnCharacterEntryNameIdx.store(resolveIdx(L"OnCharacterEntry"), std::memory_order_relaxed);
    g_csOnSelected1PNameIdx.store(resolveIdx(L"OnSelected1P"), std::memory_order_relaxed);
    g_csOnSelected2PNameIdx.store(resolveIdx(L"OnSelected2P"), std::memory_order_relaxed);
    g_csOnSelected1P2PNameIdx.store(resolveIdx(L"OnSelected1P2P"), std::memory_order_relaxed);
    g_csOnSelectedCPUNameIdx.store(resolveIdx(L"OnSelectedCPU"), std::memory_order_relaxed);
    g_setTextureNameIdx.store(resolveIdx(L"SetTexture"), std::memory_order_relaxed);
    g_tickNameIdx.store(resolveIdx(L"Tick"), std::memory_order_relaxed);

    g_onComboInNameIdx.store(resolveIdx(L"OnComboIn"), std::memory_order_relaxed);
    g_onComboCountNameIdx.store(resolveIdx(L"OnComboCount"), std::memory_order_relaxed);
    g_onComboDamageInNameIdx.store(resolveIdx(L"OnComboDamageIn"), std::memory_order_relaxed);
    g_onComboDamageCountNameIdx.store(resolveIdx(L"OnComboDamageCount"), std::memory_order_relaxed);
    g_onPunishInMsgNameIdx.store(resolveIdx(L"OnPunishInMessage"), std::memory_order_relaxed);
    g_onPunishInMsgFuncNameIdx.store(resolveIdx(L"OnPunishInMessageFunc"), std::memory_order_relaxed);
    g_onCleanHitInMsgNameIdx.store(resolveIdx(L"OnCleanHitInMessage"), std::memory_order_relaxed);
    g_onCleanInMsgFuncNameIdx.store(resolveIdx(L"OnCleanInMessageFunc"), std::memory_order_relaxed);
    g_onCounterHitInMsgNameIdx.store(resolveIdx(L"OnCounterHitInMessage"), std::memory_order_relaxed);
    g_onCounterInMsgFuncNameIdx.store(resolveIdx(L"OnCounterInMessageFunc"), std::memory_order_relaxed);
    g_onTornadoInNameIdx.store(resolveIdx(L"OnTornadoIn"), std::memory_order_relaxed);
    g_onTornadoInMsgNameIdx.store(resolveIdx(L"OnTornadoInMessage"), std::memory_order_relaxed);
    g_onTornadeInMsgFuncNameIdx.store(resolveIdx(L"OnTornadeInMessageFunc"), std::memory_order_relaxed);
    g_onTornadoInMsgFuncNameIdx.store(resolveIdx(L"OnTornadoInMessageFunc"), std::memory_order_relaxed);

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
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_L2_anim"), WT_HeatChainL);
    InsertWidgetNameId(resolveIdx(L"CanvasChainDust_L"), WT_HeatChainL);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_chain_L1"), WT_HeatChainL);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_chain_L1front"), WT_HeatChainL);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_chain_L2_1"), WT_HeatChainL);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_chain_L3_1"), WT_HeatChainL);

    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_R2"), WT_HeatChainR);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_R2_anim"), WT_HeatChainR);
    InsertWidgetNameId(resolveIdx(L"CanvasChainDust_R"), WT_HeatChainR);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_chain_R1"), WT_HeatChainR);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_chain_R1front"), WT_HeatChainR);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_chain_R2_1"), WT_HeatChainR);
    InsertWidgetNameId(resolveIdx(L"Zone_Icon_Enable_chain_R3_1"), WT_HeatChainR);
    InsertWidgetNameId(resolveIdx(L"Gauge_Damage_Blink_L"), WT_HudDamageOverlay);
    InsertWidgetNameId(resolveIdx(L"Gauge_Damage_Blink_R"), WT_HudDamageOverlay);
    InsertWidgetNameId(resolveIdx(L"Eff_hitLine_LB"), WT_HudDamageOverlay);
    InsertWidgetNameId(resolveIdx(L"Eff_hitLine_LT"), WT_HudDamageOverlay);
    InsertWidgetNameId(resolveIdx(L"Eff_hitLine_RB"), WT_HudDamageOverlay);
    InsertWidgetNameId(resolveIdx(L"Eff_hitLine_RT"), WT_HudDamageOverlay);
    InsertWidgetNameId(resolveIdx(L"Damage_Niagara_L"), WT_HudDamageOverlay);
    InsertWidgetNameId(resolveIdx(L"Damage_Niagara_R"), WT_HudDamageOverlay);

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

    // Loading Screen (Makuai) exact JSON widget FNames
    InsertWidgetNameId(resolveIdx(L"Canvas_VS"), WT_MakuaiVS);
    InsertWidgetNameId(resolveIdx(L"Img_VS_Drawing"), WT_MakuaiVS);
    InsertWidgetNameId(resolveIdx(L"Img_VS_Glow"), WT_MakuaiVS);
    InsertWidgetNameId(resolveIdx(L"CanvasPanel_Name_L"), WT_MakuaiCharNameL);
    InsertWidgetNameId(resolveIdx(L"CanvasPanel_Name_R"), WT_MakuaiCharNameR);
    InsertWidgetNameId(resolveIdx(L"RetainerBox_Name"), WT_MakuaiStageName);
    InsertWidgetNameId(resolveIdx(L"Rep_T_UI_Makuai_Stage_BG"), WT_MakuaiStageBg);
    InsertWidgetNameId(resolveIdx(L"TB_Area"), WT_MakuaiPlayerArea);
    InsertWidgetNameId(resolveIdx(L"TB_Area_data"), WT_MakuaiPlayerArea);
    InsertWidgetNameId(resolveIdx(L"BG_Area"), WT_MakuaiPlayerArea);

    // Post-Match Screen (WBP_UI_Result_New / WBP_UI_Result_S3) exact JSON widget FNames
    // Do NOT register CanvasPanel_293 / CanvasPanel_59 (FName strips _<number> to "CanvasPanel")
    // Do NOT register child images inside WBP_ResultSceneCapture_C's RetainerBox_234; WBP_ResultSceneCapture_C is patched via MID/RetainerBox
    InsertWidgetNameId(resolveIdx(L"BG_Fade"), WT_PostMatchBg);
    InsertWidgetNameId(resolveIdx(L"BG_Base"), WT_PostMatchBg);
    InsertWidgetNameId(resolveIdx(L"img_BG"), WT_PostMatchBg);
    InsertWidgetNameId(resolveIdx(L"img_Screen_Flare"), WT_PostMatchBg);
    InsertWidgetNameId(resolveIdx(L"img_Screen_Flare_B"), WT_PostMatchBg);
    InsertWidgetNameId(resolveIdx(L"img_Screen_Flare_R"), WT_PostMatchBg);
    InsertWidgetNameId(resolveIdx(L"Screen_Flare_B"), WT_PostMatchBg);
    InsertWidgetNameId(resolveIdx(L"Screen_Flare_R"), WT_PostMatchBg);
    InsertWidgetNameId(resolveIdx(L"Screen_dust_B"), WT_PostMatchBg);
    InsertWidgetNameId(resolveIdx(L"Screen_dust_R"), WT_PostMatchBg);
    InsertWidgetNameId(resolveIdx(L"Screen_Light"), WT_PostMatchBg);
    InsertWidgetNameId(resolveIdx(L"Screen_Light_B"), WT_PostMatchBg);
    InsertWidgetNameId(resolveIdx(L"Screen_Light_R"), WT_PostMatchBg);
    InsertWidgetNameId(resolveIdx(L"WBP_UI_Result_New_Name"), WT_PostMatchWinnerName);
    InsertWidgetNameId(resolveIdx(L"WBP_UI_Result_S3_Name"), WT_PostMatchWinnerName);
    InsertWidgetNameId(resolveIdx(L"Result_New_Name"), WT_PostMatchWinnerName);
    InsertWidgetNameId(resolveIdx(L"CanvasBonus1"), WT_PostMatchFightMoney);
    InsertWidgetNameId(resolveIdx(L"CanvasBonus2"), WT_PostMatchFightPass);
    InsertWidgetNameId(resolveIdx(L"Image_ScreenCapture_overlay"), WT_ResultCaptureOverlay);
    InsertWidgetNameId(resolveIdx(L"Image_ScreenCapture_character"), WT_ResultCaptureChar);

    // In-Battle Status Indicators (WBP_UI_Practice_Info_L_S2 / WBP_UI_Practice_Info_R_S2)
    InsertWidgetNameId(resolveIdx(L"TB_Combo"), WT_StatusCombo);
    InsertWidgetNameId(resolveIdx(L"TB_Combo_P1"), WT_StatusCombo);
    InsertWidgetNameId(resolveIdx(L"TB_combo_damage"), WT_StatusComboDamage);
    InsertWidgetNameId(resolveIdx(L"TB_Punish"), WT_StatusPunish);
    InsertWidgetNameId(resolveIdx(L"TB_Punish_P1"), WT_StatusPunish);
    InsertWidgetNameId(resolveIdx(L"imgL_Text_Punish_Glow"), WT_StatusPunish);
    InsertWidgetNameId(resolveIdx(L"TB_Clean"), WT_StatusClean);
    InsertWidgetNameId(resolveIdx(L"TB_Clean_P1"), WT_StatusClean);
    InsertWidgetNameId(resolveIdx(L"imgL_Text_Clean_Glow"), WT_StatusClean);
    InsertWidgetNameId(resolveIdx(L"TB_counter"), WT_StatusCounter);
    InsertWidgetNameId(resolveIdx(L"TB_Counter_P1"), WT_StatusCounter);
    InsertWidgetNameId(resolveIdx(L"imgL_Text_Counter_Glow"), WT_StatusCounter);
    InsertWidgetNameId(resolveIdx(L"TB_Tornado"), WT_StatusTornado);
    InsertWidgetNameId(resolveIdx(L"TB_Tornado_P1"), WT_StatusTornado);
    InsertWidgetNameId(resolveIdx(L"imgL_Text_Tornado_Glow"), WT_StatusTornado);
    InsertWidgetNameId(resolveIdx(L"TB_Success"), WT_StatusSuccess);
    InsertWidgetNameId(resolveIdx(L"TB_Success_P1"), WT_StatusSuccess);

    g_nameIdsInitialized = true;
}

static inline bool IsCachedFuncName(const SDK::UFunction* fn, const std::atomic<uint32_t>& cachedIdx) {
    if (!fn) return false;
    const uint32_t cached = cachedIdx.load(std::memory_order_relaxed);
    return cached != 0 && GetFNameCompIdx(fn->Name) == cached;
}

static inline bool IsSetZoneChainVisFunc(const SDK::UFunction* fn) { return IsCachedFuncName(fn, g_setZoneChainVisNameIdx); }
static inline bool IsCharSelectSetPlayerInfoVisFunc(const SDK::UFunction* fn) { return IsCachedFuncName(fn, g_csSetPlayerInfoVisNameIdx); }
static inline bool IsCharSelectShowSlotPanelFunc(const SDK::UFunction* fn) { return IsCachedFuncName(fn, g_csShowSlotPanelNameIdx); }
static inline bool IsConstructFunc(const SDK::UFunction* fn) { return IsCachedFuncName(fn, g_constructNameIdx); }
static inline bool IsDestructFunc(const SDK::UFunction* fn) { return IsCachedFuncName(fn, g_destructNameIdx); }
static inline bool IsMakuaiOnSetPlayerInfoFunc(const SDK::UFunction* fn) { return IsCachedFuncName(fn, g_makuaiOnSetPlayerInfoNameIdx); }
static inline bool IsSetTextureFunc(const SDK::UFunction* fn) { return IsCachedFuncName(fn, g_setTextureNameIdx); }
static inline bool IsTickFunc(const SDK::UFunction* fn) { return IsCachedFuncName(fn, g_tickNameIdx); }

static inline uint64_t ClassifyPracticeStatusEventFlag(const SDK::UFunction* fn, int32_t side) {
    if (!fn || (side != 0 && side != 1)) return HF_None;
    const uint32_t idx = GetFNameCompIdx(fn->Name);
    if (idx == 0) return HF_None;

    if (idx == g_onComboInNameIdx.load(std::memory_order_relaxed) ||
        idx == g_onComboCountNameIdx.load(std::memory_order_relaxed)) {
        return HF_StatusComboCount;
    }
    if (idx == g_onComboDamageInNameIdx.load(std::memory_order_relaxed) ||
        idx == g_onComboDamageCountNameIdx.load(std::memory_order_relaxed)) {
        return HF_StatusComboDamage;
    }
    if (idx == g_onPunishInMsgNameIdx.load(std::memory_order_relaxed) ||
        idx == g_onPunishInMsgFuncNameIdx.load(std::memory_order_relaxed)) {
        return HF_StatusPunish;
    }
    if (idx == g_onCleanHitInMsgNameIdx.load(std::memory_order_relaxed) ||
        idx == g_onCleanInMsgFuncNameIdx.load(std::memory_order_relaxed)) {
        return HF_StatusClean;
    }
    if (idx == g_onCounterHitInMsgNameIdx.load(std::memory_order_relaxed) ||
        idx == g_onCounterInMsgFuncNameIdx.load(std::memory_order_relaxed)) {
        return HF_StatusCounter;
    }
    if (idx == g_onTornadoInNameIdx.load(std::memory_order_relaxed) ||
        idx == g_onTornadoInMsgNameIdx.load(std::memory_order_relaxed) ||
        idx == g_onTornadeInMsgFuncNameIdx.load(std::memory_order_relaxed) ||
        idx == g_onTornadoInMsgFuncNameIdx.load(std::memory_order_relaxed)) {
        return HF_StatusTornado;
    }
    return HF_None;
}

static inline uint64_t ClassifyPracticeStatusAnimFlag(const SDK::UObject* animObj, bool /*isLeft*/) {
    if (!animObj) return HF_None;
    if (ObjNameStartsWith(animObj, "Anim_Combo_Damage_In") ||
        ObjNameStartsWith(animObj, "Anim_Damage_Count")) {
        return HF_StatusComboDamage;
    }
    if (ObjNameStartsWith(animObj, "Anim_Combo_In") ||
        ObjNameStartsWith(animObj, "Anim_Combo_Count")) {
        return HF_StatusComboCount;
    }
    if (ObjNameStartsWith(animObj, "Anim_Punish_In")) {
        return HF_StatusPunish;
    }
    if (ObjNameStartsWith(animObj, "Anim_Clean_In")) {
        return HF_StatusClean;
    }
    if (ObjNameStartsWith(animObj, "Anim_Counter_In")) {
        return HF_StatusCounter;
    }
    if (ObjNameStartsWith(animObj, "Anim_Tornado_In") ||
        ObjNameStartsWith(animObj, "Anim_Tornade_In")) {
        return HF_StatusTornado;
    }
    return HF_None;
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

    uint8_t kind = AKP_None;
    if (idx == g_akPostEventNameIdx.load(std::memory_order_relaxed) ||
        idx == g_akPostAkEventNameIdx.load(std::memory_order_relaxed) ||
        idx == g_akPostEventAtLocNameIdx.load(std::memory_order_relaxed) ||
        idx == g_akPostAkEventWaitNameIdx.load(std::memory_order_relaxed) ||
        idx == g_akPostAkEventWaitAsyncNameIdx.load(std::memory_order_relaxed)) {
        kind = AKP_EventAt0x00;
    }
    else if (idx == g_akPostEventAsyncNameIdx.load(std::memory_order_relaxed) ||
        idx == g_akPostAkEventAsyncNameIdx.load(std::memory_order_relaxed)) {
        kind = AKP_EventAt0x08;
    }
    else if (idx == g_akPostEventByNameIdx.load(std::memory_order_relaxed) ||
        idx == g_akPostEventAtLocByNameIdx.load(std::memory_order_relaxed)) {
        kind = AKP_EventNameAt0x00;
    }
    if (kind == AKP_None) return AKP_None;

    // Verify owning class is Wwise/Ak/Polaris sound class so unrelated UObject::PostEvent is never touched
    if (!IsLikelyValidUObjectPtr(fn->Outer)) return AKP_None;
    if (!ObjNameStartsWith(fn->Outer, "Ak") && !ObjNameStartsWith(fn->Outer, "Polaris")) {
        return AKP_None;
    }
    return kind;
}

static bool IsGameMsgAudioEventObj(const SDK::UObject* evObj);
static bool IsCharSelectAnnouncerEventObj(const SDK::UObject* evObj);

static uint8_t MatchBlockedAudioCall(const SDK::UFunction* fn, void* params, bool checkGameMsg, bool checkCharSelect) {
    if ((!checkGameMsg && !checkCharSelect) || !params || !IsLikelyValidPtr(params)) return AKP_None;
    const uint8_t kind = ClassifyAkPostFunc(fn);
    if (kind == AKP_None) return AKP_None;

    if (kind == AKP_EventAt0x00 || kind == AKP_EventAt0x08) {
        if (!g_akAudioEventClass) return AKP_None;
        const size_t offset = (kind == AKP_EventAt0x08) ? sizeof(void*) : 0;
        void* rawEvPtr = nullptr;
        if (!SafeReadPtrSEH(reinterpret_cast<const uint8_t*>(params) + offset, &rawEvPtr)) return AKP_None;
        auto* evObj = reinterpret_cast<SDK::UObject*>(rawEvPtr);
        if (!IsLiveUObjectFast(evObj) || evObj->IsDefaultObject()) return AKP_None;
        if (!evObj->IsA(g_akAudioEventClass)) return AKP_None;
        if ((checkGameMsg && IsGameMsgAudioEventObj(evObj)) ||
            (checkCharSelect && IsCharSelectAnnouncerEventObj(evObj))) {
            return kind;
        }
        return AKP_None;
    }

    if (kind == AKP_EventNameAt0x00) {
        struct RawFString { const wchar_t* Data; int32_t Num; int32_t Max; } raw{};
        std::memcpy(&raw, params, sizeof(RawFString));
        if (!IsLikelyValidPtr(raw.Data) || raw.Num <= 1 || raw.Num > 256) return AKP_None;
        int wlen = raw.Num;
        while (wlen > 0 && raw.Data[wlen - 1] == L'\0') --wlen;
        if (wlen <= 0) return AKP_None;

        const std::string narrow = WideToUtf8(raw.Data, wlen);
        if ((checkGameMsg && IsGameMsgAudioNameStr(narrow)) ||
            (checkCharSelect && IsCharSelectAnnouncerNameStr(narrow))) {
            return kind;
        }
    }

    return AKP_None;
}

static bool HasMissingRuntimeRefs() {
    return !g_widgetClass || !g_imageClass || !g_matInstDynamicClass ||
        !g_makuaiClass || !g_resultNewClass || !g_retainerBoxClass ||
        !g_textBlockClass || !g_akAudioEventClass || !g_practiceClass ||
        !g_ms2DTransformSectionClass || !g_msMarginSectionClass ||
        !g_kismetStringLibCDO || !g_kismetTextLibCDO ||
        !g_getVisibilityFunc || !g_setVisibilityFunc || !g_setRenderOpacityFunc ||
        !g_playAnimationFunc || !g_getParentFunc ||
        !g_k2GetTexParamFunc || !g_convStringToNameFunc ||
        !g_textBlockGetTextFunc || !g_convTextToStringFunc ||
        !g_akLoadDataFunc || !g_akUnloadDataFunc ||
        !g_setScalarParamFunc || !g_k2GetScalarParamFunc ||
        !g_setVectorParamFunc || !g_k2GetVectorParamFunc || !g_setTexParamFunc ||
        !g_retainerRequestRenderFunc;
}

static ULONGLONG g_lastRuntimeRefRetryTick = 0;
static int g_runtimeRefRetryCount = 0;
static constexpr int kMaxRuntimeRefRetries = 10;

static void RefreshMissingRuntimeRefs() {
    if (!g_gobjects || !HasMissingRuntimeRefs()) return;

    const int32_t total = g_gobjects->Num();
    for (int32_t i = 0; i < total; ++i) {
        SDK::UObject* obj = g_gobjects->GetByIndex(i);
        if (!IsLikelyValidPtr(obj) || !IsLikelyValidPtr(obj->Class)) continue;

        if (ObjNameEquals(obj->Class, "Class")) {
            if (!g_widgetClass && ObjNameEquals(obj, "Widget")) g_widgetClass = static_cast<SDK::UClass*>(obj);
            else if (!g_imageClass && ObjNameEquals(obj, "Image")) g_imageClass = static_cast<SDK::UClass*>(obj);
            else if (!g_matInstDynamicClass && ObjNameEquals(obj, "MaterialInstanceDynamic")) g_matInstDynamicClass = static_cast<SDK::UClass*>(obj);
            else if (!g_makuaiClass && ObjNameEquals(obj, "PolarisUMGMakuai")) g_makuaiClass = static_cast<SDK::UClass*>(obj);
            else if (!g_resultNewClass && ObjNameEquals(obj, "PolarisUMGResultNew")) g_resultNewClass = static_cast<SDK::UClass*>(obj);
            else if (!g_retainerBoxClass && ObjNameEquals(obj, "RetainerBox")) g_retainerBoxClass = static_cast<SDK::UClass*>(obj);
            else if (!g_textBlockClass && ObjNameEquals(obj, "TextBlock")) g_textBlockClass = static_cast<SDK::UClass*>(obj);
            else if (!g_akAudioEventClass && ObjNameEquals(obj, "AkAudioEvent")) {
                g_akAudioEventClass = static_cast<SDK::UClass*>(obj);
            }
            else if (!g_practiceClass && ObjNameEquals(obj, "PolarisUMGPractice")) {
                g_practiceClass = static_cast<SDK::UClass*>(obj);
            }
            else if (!g_ms2DTransformSectionClass && ObjNameEquals(obj, "MovieScene2DTransformSection")) {
                g_ms2DTransformSectionClass = static_cast<SDK::UClass*>(obj);
            }
            else if (!g_msMarginSectionClass && ObjNameEquals(obj, "MovieSceneMarginSection")) {
                g_msMarginSectionClass = static_cast<SDK::UClass*>(obj);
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
            else if (!g_playAnimationFunc && ObjNameEquals(obj, "PlayAnimation") && ObjNameEquals(obj->Outer, "UserWidget")) {
                g_playAnimationFunc = static_cast<SDK::UFunction*>(obj);
            }
            else if (!g_getParentFunc && ObjNameEquals(obj, "GetParent") && ObjNameEquals(obj->Outer, "Widget")) {
                g_getParentFunc = static_cast<SDK::UFunction*>(obj);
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
            else if (!g_setScalarParamFunc && ObjNameEquals(obj, "SetScalarParameterValue") && ObjNameEquals(obj->Outer, "MaterialInstanceDynamic")) {
                g_setScalarParamFunc = static_cast<SDK::UFunction*>(obj);
            }
            else if (!g_k2GetScalarParamFunc && ObjNameEquals(obj, "K2_GetScalarParameterValue") &&
                (ObjNameEquals(obj->Outer, "MaterialInstanceDynamic") || ObjNameEquals(obj->Outer, "MaterialInstance"))) {
                g_k2GetScalarParamFunc = static_cast<SDK::UFunction*>(obj);
            }
            else if (!g_setVectorParamFunc && ObjNameEquals(obj, "SetVectorParameterValue") && ObjNameEquals(obj->Outer, "MaterialInstanceDynamic")) {
                g_setVectorParamFunc = static_cast<SDK::UFunction*>(obj);
            }
            else if (!g_k2GetVectorParamFunc && ObjNameEquals(obj, "K2_GetVectorParameterValue") &&
                (ObjNameEquals(obj->Outer, "MaterialInstanceDynamic") || ObjNameEquals(obj->Outer, "MaterialInstance"))) {
                g_k2GetVectorParamFunc = static_cast<SDK::UFunction*>(obj);
            }
            else if (!g_setTexParamFunc && ObjNameEquals(obj, "SetTextureParameterValue") && ObjNameEquals(obj->Outer, "MaterialInstanceDynamic")) {
                g_setTexParamFunc = static_cast<SDK::UFunction*>(obj);
            }
            else if (!g_retainerRequestRenderFunc && ObjNameEquals(obj, "RequestRender") && ObjNameEquals(obj->Outer, "RetainerBox")) {
                g_retainerRequestRenderFunc = static_cast<SDK::UFunction*>(obj);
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

        if (!HasMissingRuntimeRefs()) break;
    }
}

static bool ResolveUnrealRuntime(void** outProcessEventAddr) {
    if (!g_gobjects) g_gobjects = FindGObjects();
    if (!g_gobjects) {
        SetResolverStatus("Failed: GObjects not found");
        return false;
    }

    if (!g_namePool) g_namePool = FindFNamePool();
    if (!g_namePool && !g_gobjectsMatchedStatic) {
        SetResolverStatus("Failed: FNamePool not found");
        return false;
    }

    g_widgetClass = nullptr;
    g_imageClass = nullptr;
    g_matInstDynamicClass = nullptr;
    g_makuaiClass = nullptr;
    g_resultNewClass = nullptr;
    g_retainerBoxClass = nullptr;
    g_textBlockClass = nullptr;
    g_akAudioEventClass = nullptr;
    g_practiceClass = nullptr;
    g_ms2DTransformSectionClass = nullptr;
    g_msMarginSectionClass = nullptr;
    g_kismetStringLibCDO = nullptr;
    g_kismetTextLibCDO = nullptr;
    g_getVisibilityFunc = nullptr;
    g_setVisibilityFunc = nullptr;
    g_setRenderOpacityFunc = nullptr;
    g_playAnimationFunc = nullptr;
    g_getParentFunc = nullptr;
    g_k2GetTexParamFunc = nullptr;
    g_convStringToNameFunc = nullptr;
    g_textBlockGetTextFunc = nullptr;
    g_convTextToStringFunc = nullptr;
    g_akLoadDataFunc = nullptr;
    g_akUnloadDataFunc = nullptr;
    g_setScalarParamFunc = nullptr;
    g_k2GetScalarParamFunc = nullptr;
    g_setVectorParamFunc = nullptr;
    g_k2GetVectorParamFunc = nullptr;
    g_setTexParamFunc = nullptr;
    g_retainerRequestRenderFunc = nullptr;
    g_lastRuntimeRefRetryTick = 0;
    g_runtimeRefRetryCount = 0;

    RefreshMissingRuntimeRefs();

    if (!g_widgetClass || !g_setVisibilityFunc || !g_setRenderOpacityFunc) {
        SetResolverStatus("Failed: Core UMG classes/functions not found");
        return false;
    }

    void** vtable = *reinterpret_cast<void***>(g_widgetClass);
    if (!IsReadableMemory(vtable, (static_cast<size_t>(SDK::Offsets::ProcessEventIdx) + 1) * sizeof(void*))) {
        SetResolverStatus("Failed: ProcessEvent vtable invalid");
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

    const LONG count = ReadAcquire(&bus->callbackCount);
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
    bool locked = false;
    if (hInitMutex) {
        const DWORD wr = WaitForSingleObject(hInitMutex, 15000);
        if (wr == WAIT_OBJECT_0 || wr == WAIT_ABANDONED) locked = true;
        else return false;
    }

    bool ok = false;
    bool isHost = false;
    MH_STATUS st = MH_OK;

    auto* bus = reinterpret_cast<SharedProcessEventBus*>(GetPropW(hwnd, kPeBusPropName));
    const bool validExisting = bus && IsReadableMemory(bus, sizeof(SharedProcessEventBus)) &&
        bus->magic == kPeBusMagic && bus->version == kPeBusVersion && bus->originalProcessEvent != nullptr;

    if (!validExisting) {
        bus = static_cast<SharedProcessEventBus*>(
            HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(SharedProcessEventBus))
            );
        if (bus) {
            bus->magic = kPeBusMagic;
            bus->version = kPeBusVersion;
            g_peBus = bus;

            bool hookCreated = false;
            st = MH_CreateHook(peAddr, reinterpret_cast<void*>(&SharedProcessEventDispatch),
                reinterpret_cast<void**>(&bus->originalProcessEvent));
            if (st == MH_OK) {
                hookCreated = true;
                st = MH_EnableHook(peAddr);
            }

            if (st == MH_OK && SetPropW(hwnd, kPeBusPropName, reinterpret_cast<HANDLE>(bus))) {
                isHost = true;
                ok = true;
            }
            else {
                if (hookCreated) {
                    MH_DisableHook(peAddr);
                    MH_RemoveHook(peAddr);
                }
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
        const LONG count = ReadAcquire(&bus->callbackCount);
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

    if (locked) ReleaseMutex(hInitMutex);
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
    if (!IsLikelyValidUObjectPtr(ref.ptr) || ref.index < 0 || !g_gobjects) return false;
    if (ref.index >= g_gobjects->Num()) return false;
    if (g_gobjects->GetByIndex(ref.index) != ref.ptr) return false;
    if (!IsLikelyValidUObjectPtr(ref.ptr->Class)) return false;
    const SDK::UObject* cur = ref.ptr;
    for (int d = 0; d < 8 && cur; ++d) {
        if (!IsLikelyValidUObjectPtr(cur)) return false;
        if ((static_cast<uint32_t>(cur->Flags) & kDestroyedObjFlags) != 0) return false;
        cur = cur->Outer;
    }
    return true;
}

static bool IsArchetypeOrCDOFast(const SDK::UObject* obj) {
    const SDK::UObject* cur = obj;
    for (int d = 0; d < 8 && cur; ++d) {
        if (!IsLikelyValidUObjectPtr(cur)) return true;
        if (cur->IsDefaultObject()) return true;
        if ((static_cast<uint32_t>(cur->Flags) & kDestroyedObjFlags) != 0) return true;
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
    SC_CharSelectSlotCus,
    SC_PostMatch,
    SC_PostMatchName,
    SC_ResultCapture,
    SC_Practice,
    SC_PracticeInfoL,
    SC_PracticeInfoR
};

struct ClassInfoSlot {
    SDK::UClass* cls = nullptr;
    uint8_t scTag = SC_Other;
    uint8_t flags = 0; // bit 0: isWidget, bit 1: isImage, bit 2: isAkAudioEvent
};

static ClassInfoSlot g_classInfoCache[1024]{};

static inline const ClassInfoSlot& GetClassInfoFast(SDK::UObject* obj) {
    static const ClassInfoSlot kEmptySlot{};
    if (!IsLikelyValidUObjectPtr(obj) || !IsLikelyValidUObjectPtr(obj->Class)) {
        return kEmptySlot;
    }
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
        else if (ObjNameStartsWith(cls, "WBP_UI_GameMessage")) scTag = SC_GameMessage;
        else if (ObjNameEquals(cls, "WBP_UI_CharSelect_C")) scTag = SC_CharSelect;
        else if (ObjNameEquals(cls, "WBP_UI_CharSelect_SlotCUS_C")) scTag = SC_CharSelectSlotCus;
        else if (ObjNameEquals(cls, "WBP_UI_Result_New_Name_C") || ObjNameEquals(cls, "WBP_UI_Result_S3_Name_C")) scTag = SC_PostMatchName;
        else if (ObjNameEquals(cls, "WBP_UI_Makuai_C") || (g_makuaiClass && obj->IsA(g_makuaiClass))) scTag = SC_Makuai;
        else if (ObjNameEquals(cls, "WBP_UI_Result_New_C") || ObjNameEquals(cls, "WBP_UI_Result_S3_C") ||
            (g_resultNewClass && obj->IsA(g_resultNewClass))) scTag = SC_PostMatch;
        else if (ObjNameStartsWith(cls, "WBP_UI_Practice_Info_L")) scTag = SC_PracticeInfoL;
        else if (ObjNameStartsWith(cls, "WBP_UI_Practice_Info_R")) scTag = SC_PracticeInfoR;
        else if (ObjNameEquals(cls, "WBP_UI_Practice_S2_C") || ObjNameEquals(cls, "WBP_UI_Practice_S3_C") ||
            ObjNameEquals(cls, "WBP_UI_Practice_C") || (g_practiceClass && obj->IsA(g_practiceClass))) scTag = SC_Practice;
    }
    else if (ObjNameStartsWith(cls, "WBP_ResultSceneCapture")) {
        scTag = SC_ResultCapture;
    }
    else if (g_makuaiClass && obj->IsA(g_makuaiClass)) {
        scTag = SC_Makuai;
    }
    else if (g_resultNewClass && obj->IsA(g_resultNewClass)) {
        scTag = SC_PostMatch;
    }
    else if (g_practiceClass && obj->IsA(g_practiceClass)) {
        scTag = SC_Practice;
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
    else if (g_ms2DTransformSectionClass && obj->IsA(g_ms2DTransformSectionClass)) {
        flags |= 8u;
    }
    else if (g_msMarginSectionClass && obj->IsA(g_msMarginSectionClass)) {
        flags |= 16u;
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
    if (!obj) return nullptr;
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

static SDK::UObject* FindPostMatchAncestorFast(const SDK::UObject* obj) {
    if (!obj) return nullptr;
    SDK::UObject* cur = obj->Outer;
    for (int d = 0; d < 12 && IsLikelyValidPtr(cur); ++d) {
        if (IsLikelyValidPtr(cur->Class) && !cur->IsDefaultObject() &&
            ClassifyScreenClass(cur) == SC_PostMatch) {
            return cur;
        }
        cur = cur->Outer;
    }
    return nullptr;
}

static bool IsInsidePostMatchNameFast(const SDK::UObject* obj) {
    const SDK::UObject* cur = obj;
    for (int d = 0; d < 10 && IsLikelyValidPtr(cur); ++d) {
        if (IsLikelyValidPtr(cur->Class) && !cur->IsDefaultObject() &&
            ClassifyScreenClass(const_cast<SDK::UObject*>(cur)) == SC_PostMatchName) {
            return true;
        }
        cur = cur->Outer;
    }
    return false;
}

static SDK::UObject* FindResultCaptureAncestorFast(const SDK::UObject* obj) {
    if (!obj) return nullptr;
    SDK::UObject* cur = obj->Outer;
    for (int d = 0; d < 12 && IsLikelyValidPtr(cur); ++d) {
        if (IsLikelyValidPtr(cur->Class) && !cur->IsDefaultObject() &&
            ClassifyScreenClass(cur) == SC_ResultCapture) {
            return cur;
        }
        cur = cur->Outer;
    }
    return nullptr;
}

static SDK::UObject* FindPracticeInfoAncestorFast(const SDK::UObject* obj, int* outSide) {
    if (outSide) *outSide = -1;
    if (!obj) return nullptr;
    SDK::UObject* cur = obj->Outer;
    for (int d = 0; d < 12 && IsLikelyValidPtr(cur); ++d) {
        if (IsLikelyValidPtr(cur->Class) && !cur->IsDefaultObject()) {
            const uint8_t sc = ClassifyScreenClass(cur);
            if (sc == SC_PracticeInfoL) {
                if (outSide) *outSide = 0;
                return cur;
            }
            if (sc == SC_PracticeInfoR) {
                if (outSide) *outSide = 1;
                return cur;
            }
            if (sc == SC_Practice || ObjNameStartsWith(cur->Class, "WBP_UI_Practice_Info_S")) return nullptr;
        }
        cur = cur->Outer;
    }
    return nullptr;
}

static int FindPracticeInfoSideFast(const SDK::UObject* obj) {
    int side = -1;
    FindPracticeInfoAncestorFast(obj, &side);
    return side;
}

static std::string ReadTextBlockUtf8(SDK::UObject* textBlock) {
    if (!IsLikelyValidPtr(textBlock) || !g_textBlockClass || !g_textBlockGetTextFunc ||
        !g_kismetTextLibCDO || !g_convTextToStringFunc || !oProcessEvent) {
        return {};
    }
    if (!IsLikelyValidPtr(textBlock->Class) || textBlock->IsDefaultObject() || !textBlock->IsA(g_textBlockClass)) {
        return {};
    }

    struct GetTextParams { SDK::FText ReturnValue; uint8_t ExtraPad[0x20]; } getParams{};
    CallEngineFunc(textBlock, g_textBlockGetTextFunc, &getParams);

    struct ConvTextToStringParams { SDK::FText InText; SDK::FString ReturnValue; uint8_t ExtraPad[0x20]; } convParams{};
    convParams.InText = getParams.ReturnValue;
    CallEngineFunc(g_kismetTextLibCDO, g_convTextToStringFunc, &convParams);

    struct RawFString { const wchar_t* Data; int32_t Num; int32_t Max; } raw{};
    std::memcpy(&raw, &convParams.ReturnValue, sizeof(RawFString));
    if (!IsLikelyValidPtr(raw.Data) || raw.Num <= 1 || raw.Num > 512) return {};
    int wlen = raw.Num;
    while (wlen > 0 && raw.Data[wlen - 1] == L'\0') --wlen;
    if (wlen <= 0) return {};

    return TrimWhitespace(WideToUtf8(raw.Data, wlen).c_str());
}

static bool EnsureMainTextureFName() {
    if (g_mainTexFNameCached) return true;
    if (!g_kismetStringLibCDO || !g_convStringToNameFunc || !oProcessEvent) return false;

    struct ConvStringToNameParams {
        SDK::FString InString;
        SDK::FName ReturnValue;
        uint8_t ExtraPad[0x20];
    } params{};
    params.InString = SDK::FString(L"MainTexture");

    CallEngineFunc(g_kismetStringLibCDO, g_convStringToNameFunc, &params);

    g_mainTexFName = params.ReturnValue;
    g_mainTexFNameCached = true;
    return true;
}

static SDK::UObject* GetTextureFromImageWidget(SDK::UObject* imgObj) {
    if (!IsLiveUObjectFast(imgObj) || !g_imageClass) return nullptr;
    if (imgObj->IsDefaultObject() || !IsImageFast(imgObj)) return nullptr;

    auto* img = static_cast<SDK::UImage*>(imgObj);
    SDK::UObject* resObj = img->Brush.ResourceObject;
    if (!IsLiveUObjectFast(resObj)) return nullptr;

    if (g_matInstDynamicClass &&
        resObj->IsA(g_matInstDynamicClass) && g_k2GetTexParamFunc && oProcessEvent && EnsureMainTextureFName()) {
        struct K2GetTexParamParams {
            SDK::FName ParameterName;
            SDK::UObject* ReturnValue;
            uint8_t ExtraPad[0x20];
        } params{};
        params.ParameterName = g_mainTexFName;

        CallEngineFunc(resObj, g_k2GetTexParamFunc, &params);

        return IsLiveUObjectFast(params.ReturnValue) ? params.ReturnValue : nullptr;
    }
    return resObj;
}

static CachedObjRef g_whiteDummyTexRef{};
static ULONGLONG g_lastWhiteDummyScanTick = 0;
static CachedObjRef g_rcGlobalOrigStencil{};
static CachedObjRef g_rcGlobalOrigSceneDepth{};
static CachedObjRef g_rcGlobalOrigCustomDepth{};

static SDK::UObject* GetWhiteDummyTexture() {
    if (IsCachedRefLive(g_whiteDummyTexRef)) {
        return g_whiteDummyTexRef.ptr;
    }
    g_whiteDummyTexRef.Clear();
    if (!g_gobjects) return nullptr;

    const ULONGLONG now = GetTickCount64();
    if (g_lastWhiteDummyScanTick != 0 && (now - g_lastWhiteDummyScanTick) < 1000) {
        return nullptr;
    }
    g_lastWhiteDummyScanTick = now;

    const int32_t total = g_gobjects->Num();
    for (int32_t i = 0; i < total; ++i) {
        SDK::UObject* obj = g_gobjects->GetByIndex(i);
        if (!IsLikelyValidPtr(obj) || !IsLikelyValidPtr(obj->Class) || obj->IsDefaultObject()) continue;
        if (ObjNameEqualsIgnoreCase(obj, "t_white_dummy") && ObjNameEquals(obj->Class, "Texture2D")) {
            g_whiteDummyTexRef = MakeCachedObjRef(obj);
            return obj;
        }
    }
    return nullptr;
}

static bool IsValidResultCaptureTexture(SDK::UObject* tex, SDK::UObject* whiteDummyTex) {
    if (!IsLiveUObjectFast(tex)) return false;
    if (whiteDummyTex && tex == whiteDummyTex) return false;
    if (ObjNameEqualsIgnoreCase(tex, "t_white_dummy")) return false;
    return true;
}

static void RecordResultCaptureTextureOrigin(
    SDK::UObject* curTex,
    SDK::UObject* whiteDummyTex,
    CachedObjRef& localOrigRef,
    bool& hasLocalOrig,
    CachedObjRef& globalFallbackRef
) {
    if (IsValidResultCaptureTexture(curTex, whiteDummyTex)) {
        const CachedObjRef validRef = MakeCachedObjRef(curTex);
        localOrigRef = validRef;
        hasLocalOrig = true;
        globalFallbackRef = validRef;
        return;
    }

    if (hasLocalOrig && IsCachedRefLive(localOrigRef) &&
        IsValidResultCaptureTexture(localOrigRef.ptr, whiteDummyTex)) {
        globalFallbackRef = localOrigRef;
        return;
    }

    if (IsCachedRefLive(globalFallbackRef) &&
        IsValidResultCaptureTexture(globalFallbackRef.ptr, whiteDummyTex)) {
        localOrigRef = globalFallbackRef;
        hasLocalOrig = true;
    }
    else {
        localOrigRef.Clear();
        hasLocalOrig = false;
    }
}

static SDK::UObject* ResolveResultCaptureRestoreTexture(
    bool hasLocalOrig,
    const CachedObjRef& localOrigRef,
    const CachedObjRef& globalFallbackRef,
    SDK::UObject* whiteDummyTex
) {
    if (hasLocalOrig && IsCachedRefLive(localOrigRef) &&
        IsValidResultCaptureTexture(localOrigRef.ptr, whiteDummyTex)) {
        return localOrigRef.ptr;
    }
    if (IsCachedRefLive(globalFallbackRef) &&
        IsValidResultCaptureTexture(globalFallbackRef.ptr, whiteDummyTex)) {
        return globalFallbackRef.ptr;
    }
    return nullptr;
}

struct ResultCaptureParamFNames {
    bool initialized = false;
    SDK::FName useOverlay{};
    SDK::FName useMask{};
    SDK::FName edgeWidth{};
    SDK::FName fadeWidth{};
    SDK::FName white{};
    SDK::FName saturation{};
    SDK::FName bgColorScale{};
    SDK::FName contrast{};
    SDK::FName gamma{};
    SDK::FName edgeColor{};
    SDK::FName colorAdd{};
    SDK::FName stencil{};
    SDK::FName sceneDepth{};
    SDK::FName customDepth{};
};

static ResultCaptureParamFNames g_rcParamNames;

static bool EnsureResultCaptureParamFNames() {
    if (g_rcParamNames.initialized) return true;
    if (!g_kismetStringLibCDO || !g_convStringToNameFunc || !oProcessEvent) return false;

    auto toFName = [](const wchar_t* s) -> SDK::FName {
        struct ConvStringToNameParams {
            SDK::FString InString;
            SDK::FName ReturnValue;
        } params{};
        params.InString = SDK::FString(s);
        CallEngineFunc(g_kismetStringLibCDO, g_convStringToNameFunc, &params);
        return params.ReturnValue;
        };

    g_rcParamNames.useOverlay = toFName(L"bUseOverlay");
    g_rcParamNames.useMask = toFName(L"bUseMask");
    g_rcParamNames.edgeWidth = toFName(L"EdgeWidth");
    g_rcParamNames.fadeWidth = toFName(L"FadeWidth");
    g_rcParamNames.white = toFName(L"White");
    g_rcParamNames.saturation = toFName(L"Saturation");
    g_rcParamNames.bgColorScale = toFName(L"BackgroundColorScale");
    g_rcParamNames.contrast = toFName(L"Contrast");
    g_rcParamNames.gamma = toFName(L"Gamma");
    g_rcParamNames.edgeColor = toFName(L"EdgeColor");
    g_rcParamNames.colorAdd = toFName(L"ColorAdd");
    g_rcParamNames.stencil = toFName(L"Stencil");
    g_rcParamNames.sceneDepth = toFName(L"SceneDepth");
    g_rcParamNames.customDepth = toFName(L"CustomDepth");
    g_rcParamNames.initialized = true;
    return true;
}

static SDK::UObject* GetImageDynamicMaterial(SDK::UObject* imgObj) {
    if (!IsLiveUObjectFast(imgObj) || !g_imageClass || !g_matInstDynamicClass) return nullptr;
    if (imgObj->IsDefaultObject() || !IsImageFast(imgObj)) return nullptr;

    auto* img = static_cast<SDK::UImage*>(imgObj);
    SDK::UObject* resObj = img->Brush.ResourceObject;
    if (!IsLiveUObjectFast(resObj)) return nullptr;
    if (!resObj->IsA(g_matInstDynamicClass)) return nullptr;
    return resObj;
}

static bool GetMaterialScalarParam(SDK::UObject* mid, const SDK::FName& paramName, float* outVal) {
    if (!IsLikelyValidPtr(mid) || !g_k2GetScalarParamFunc || !oProcessEvent) return false;
    struct K2GetScalarParamParams {
        SDK::FName ParameterName;
        float ReturnValue;
        uint8_t ExtraPad[0x10]{};
    } params{};
    params.ParameterName = paramName;

    CallEngineFunc(mid, g_k2GetScalarParamFunc, &params);

    if (outVal) *outVal = params.ReturnValue;
    return true;
}

static void SetMaterialScalarParam(SDK::UObject* mid, const SDK::FName& paramName, float value) {
    if (!IsLikelyValidPtr(mid) || !g_setScalarParamFunc || !oProcessEvent) return;
    struct SetScalarParamParams {
        SDK::FName ParameterName;
        float Value;
        uint8_t ExtraPad[0x10]{};
    } params{};
    params.ParameterName = paramName;
    params.Value = value;

    CallEngineFunc(mid, g_setScalarParamFunc, &params);
}

struct MatLinearColor {
    float R = 0.0f;
    float G = 0.0f;
    float B = 0.0f;
    float A = 0.0f;
};

static bool GetMaterialVectorParam(SDK::UObject* mid, const SDK::FName& paramName, MatLinearColor* outVal) {
    if (!IsLikelyValidPtr(mid) || !g_k2GetVectorParamFunc || !oProcessEvent) return false;
    struct K2GetVectorParamParams {
        SDK::FName ParameterName;
        MatLinearColor ReturnValue;
        uint8_t ExtraPad[0x10]{};
    } params{};
    params.ParameterName = paramName;

    CallEngineFunc(mid, g_k2GetVectorParamFunc, &params);

    if (outVal) *outVal = params.ReturnValue;
    return true;
}

static void SetMaterialVectorParam(SDK::UObject* mid, const SDK::FName& paramName, const MatLinearColor& value) {
    if (!IsLikelyValidPtr(mid) || !g_setVectorParamFunc || !oProcessEvent) return;
    struct SetVectorParamParams {
        SDK::FName ParameterName;
        MatLinearColor Value;
        uint8_t ExtraPad[0x10]{};
    } params{};
    params.ParameterName = paramName;
    params.Value = value;

    CallEngineFunc(mid, g_setVectorParamFunc, &params);
}

static SDK::UObject* GetMaterialTextureParam(SDK::UObject* mid, const SDK::FName& paramName) {
    if (!IsLikelyValidPtr(mid) || !g_k2GetTexParamFunc || !oProcessEvent) return nullptr;
    struct K2GetTexParamParams {
        SDK::FName ParameterName;
        SDK::UObject* ReturnValue;
        uint8_t ExtraPad[0x10]{};
    } params{};
    params.ParameterName = paramName;

    CallEngineFunc(mid, g_k2GetTexParamFunc, &params);

    return params.ReturnValue;
}

static void SetMaterialTextureParam(SDK::UObject* mid, const SDK::FName& paramName, SDK::UObject* value) {
    if (!IsLikelyValidPtr(mid) || !g_setTexParamFunc || !oProcessEvent) return;
    struct SetTexParamParams {
        SDK::FName ParameterName;
        SDK::UObject* Value;
        uint8_t ExtraPad[0x10]{};
    } params{};
    params.ParameterName = paramName;
    params.Value = value;

    CallEngineFunc(mid, g_setTexParamFunc, &params);
}

static void CallRetainerRequestRender(SDK::UObject* retainerBox) {
    if (!IsLikelyValidPtr(retainerBox) || !g_retainerRequestRenderFunc || !oProcessEvent) return;
    if (!IsLikelyValidPtr(retainerBox->Class) || retainerBox->IsDefaultObject()) return;

    CallEngineFunc(retainerBox, g_retainerRequestRenderFunc, nullptr);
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

static uint64_t ClassifyWidgetTagFlag(uint8_t tag, bool inBattleHud, bool inPlayerHud, bool inMakuai, const SDK::UObject* obj) {
    if (inBattleHud) {
        switch (tag) {
        case WT_CharIconL:  return HF_PortraitL;
        case WT_CharIconR:  return HF_PortraitR;
        case WT_HeatChainL: return inPlayerHud ? HF_HeatChainL : HF_None;
        case WT_HeatChainR: return inPlayerHud ? HF_HeatChainR : HF_None;
        case WT_HudDamageOverlay: return HF_HudDamageOverlay;
        default: break;
        }
    }
    if (inMakuai) {
        switch (tag) {
        case WT_MakuaiPanelL:      return HF_MakuaiPanelL;
        case WT_MakuaiPanelR:      return HF_MakuaiPanelR;
        case WT_MakuaiNameL:       return HF_MakuaiNameL;
        case WT_MakuaiNameR:       return HF_MakuaiNameR;
        case WT_MakuaiVS:          return HF_MakuaiVS;
        case WT_MakuaiCharNameL:   return HF_MakuaiCharNameL;
        case WT_MakuaiCharNameR:   return HF_MakuaiCharNameR;
        case WT_MakuaiStageName:   return HF_MakuaiStageName;
        case WT_MakuaiStageBg:     return HF_MakuaiStageBg;
        case WT_MakuaiPlayerArea: {
            const int side = DetectSideFromHierarchy(obj);
            if (side == 0) return HF_MakuaiPlayerAreaL;
            if (side == 1) return HF_MakuaiPlayerAreaR;
            return HF_MakuaiPlayerAreaL | HF_MakuaiPlayerAreaR;
        }
        default: break;
        }
    }
    return HF_None;
}

static uint64_t ClassifyCharSelectTagFlag(uint8_t tag, uint8_t ancestorSc) {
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

static uint64_t ClassifyBattleStatusTagFlag(uint8_t tag, int side, const SDK::UObject* obj) {
    if (side != 0 && side != 1) return HF_None;
    switch (tag) {
    case WT_StatusCombo:       return HF_StatusComboCount;
    case WT_StatusComboDamage: return HF_StatusComboDamage;
    case WT_StatusPunish:      return HF_StatusPunish;
    case WT_StatusClean:       return HF_StatusClean;
    case WT_StatusCounter:
        // On WBP_UI_Practice_Info_R_S2_C, Tornado's glow image is named imgL_Text_Counter_Glow_1 (FName Number == 2)
        if (side == 1 && obj && GetFNameNumber(obj->Name) == 2u) {
            return HF_StatusTornado;
        }
        return HF_StatusCounter;
    case WT_StatusTornado:     return HF_StatusTornado;
    default:                   return HF_None;
    }
}

static int ClassifyBattleStatusCategory(uint8_t tag, int side, const SDK::UObject* obj) {
    if (side != 0 && side != 1) return -1;
    switch (tag) {
    case WT_StatusCombo:       return 0;
    case WT_StatusComboDamage: return 1;
    case WT_StatusPunish:      return 2;
    case WT_StatusClean:       return 3;
    case WT_StatusCounter:
        if (side == 1 && obj && GetFNameNumber(obj->Name) == 2u) {
            return 5; // imgL_Text_Counter_Glow_1 on R is Tornado's glow
        }
        return 4;
    case WT_StatusTornado:     return 5;
    case WT_StatusSuccess:     return 6; // Landmark only (never hidden)
    default:                   return -1;
    }
}

static uint64_t ClassifyPostMatchWidgetFlag(SDK::UObject* obj, uint8_t tag, uint8_t scTag, bool isImg) {
    if (scTag == SC_PostMatchName || tag == WT_PostMatchWinnerName) {
        return HF_PostMatchWinnerName;
    }
    if (tag == WT_PostMatchFightMoney) {
        return HF_PostMatchFightMoney;
    }
    if (tag == WT_PostMatchFightPass) {
        return HF_PostMatchFightPass;
    }
    if (IsInsidePostMatchNameFast(obj)) {
        return HF_None;
    }
    if (tag == WT_PostMatchBg) {
        return HF_PostMatchBg;
    }

    const std::string nameLower = ToLowerAscii(GetObjName(obj));
    if (!nameLower.empty()) {
        if (nameLower == "canvasbonus1") {
            return HF_PostMatchFightMoney;
        }
        if (nameLower == "canvasbonus2") {
            return HF_PostMatchFightPass;
        }
        if (nameLower.find("menu") != std::string::npos ||
            nameLower.find("button") != std::string::npos ||
            nameLower.find("btn") != std::string::npos ||
            nameLower.find("guide") != std::string::npos ||
            nameLower.find("list") != std::string::npos ||
            nameLower.find("scroll") != std::string::npos ||
            nameLower.find("cursor") != std::string::npos ||
            nameLower.find("selector") != std::string::npos) {
            return HF_None;
        }
        if (nameLower.find("result_new_name") != std::string::npos ||
            nameLower.find("result_s3_name") != std::string::npos) {
            return HF_PostMatchWinnerName;
        }
        if (nameLower.find("flare") != std::string::npos ||
            nameLower.find("screen_dust") != std::string::npos ||
            nameLower.find("screen_light") != std::string::npos ||
            nameLower.find("bg_fade") != std::string::npos ||
            nameLower.find("result_bg") != std::string::npos ||
            nameLower.find("screen_bg") != std::string::npos ||
            nameLower.find("screen_ef") != std::string::npos) {
            return HF_PostMatchBg;
        }
    }

    if (isImg) {
        SDK::UObject* texObj = GetTextureFromImageWidget(obj);
        if (IsLikelyValidPtr(texObj)) {
            const std::string texLower = ToLowerAscii(GetObjName(texObj));
            if (!texLower.empty() &&
                (texLower.find("flare") != std::string::npos ||
                    texLower.find("screen_dust") != std::string::npos ||
                    texLower.find("screen_light") != std::string::npos ||
                    texLower.find("bg_fade") != std::string::npos ||
                    texLower.find("result_bg") != std::string::npos ||
                    texLower.find("screen_ef") != std::string::npos)) {
                return HF_PostMatchBg;
            }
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
static uint64_t ClassifyImageTextureFlag(SDK::UObject* imgObj, bool inBattleHud, bool inMakuai) {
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

        // 7. Makuai Stage Preview fallback: T_UI_Makuai_Stage_BG*
        if (texLower.rfind("t_ui_makuai_stage_bg", 0) == 0) {
            return HF_MakuaiStageBg;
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

    CallEngineFunc(obj, g_getVisibilityFunc, &params);

    *outVis = params.ReturnValue;
    return true;
}

static SDK::UObject* GetWidgetParent(SDK::UObject* obj) {
    if (!IsLiveUObjectFast(obj) || !g_widgetClass || !g_getParentFunc || !oProcessEvent) return nullptr;
    if (obj->IsDefaultObject() || !IsWidgetFast(obj)) return nullptr;

    struct GetParentParams {
        SDK::UObject* ReturnValue;
        uint8_t ExtraPad[0x18]{};
    } params{};

    CallEngineFunc(obj, g_getParentFunc, &params);
    return IsLiveUObjectFast(params.ReturnValue) ? params.ReturnValue : nullptr;
}

struct SetVisParams {
    SDK::ESlateVisibility Vis;
    uint8_t ExtraPad[0x1F]{};
};

struct SetOpacityParams {
    float Opacity;
    uint8_t ExtraPad[0x1C]{};
};

static void SetWidgetVisRaw(SDK::UObject* obj, SDK::ESlateVisibility vis) {
    if (!IsLikelyValidPtr(obj) || !g_widgetClass || !g_setVisibilityFunc || !oProcessEvent) return;
    if (!IsLikelyValidPtr(obj->Class) || obj->IsDefaultObject() || !IsWidgetFast(obj)) return;

    SetVisParams params{ vis };
    CallEngineFunc(obj, g_setVisibilityFunc, &params);
}

static void SetWidgetOpacity(SDK::UObject* obj, float opacity) {
    if (!IsLikelyValidPtr(obj) || !g_widgetClass || !g_setRenderOpacityFunc || !oProcessEvent) return;
    if (!IsLikelyValidPtr(obj->Class) || obj->IsDefaultObject() || !IsWidgetFast(obj)) return;

    SetOpacityParams params{ opacity };
    CallEngineFunc(obj, g_setRenderOpacityFunc, &params);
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

    CallEngineFunc(evObj, g_akUnloadDataFunc, &params);
}

static void CallAkAudioLoadData(SDK::UObject* evObj) {
    if (!IsLikelyValidPtr(evObj) || !g_akLoadDataFunc || !oProcessEvent) return;
    if (!IsLikelyValidPtr(evObj->Class) || evObj->IsDefaultObject()) return;

    CallEngineFunc(evObj, g_akLoadDataFunc, nullptr);
}

// ------------------------- Cached Hide Trackers & Delayed Tasks -------------------------

struct CachedHideEntry {
    CachedObjRef ref;
    uint64_t flagBit = HF_None;
    bool isReplayInfo = false;
    bool currentlyHidden = false;
    bool useOpacity = true;
    bool useVisibility = true;
};

struct CachedCharNameHudWidgets {
    CachedObjRef hudRef;
    CachedObjRef name1[2]{};
    CachedObjRef name2[2]{};
    CachedObjRef namePlate2[2]{};
    CachedObjRef tbChName[2]{};
    CachedObjRef onlineBase[2]{};
    CachedObjRef onlineIdText[2]{};
    SDK::UObject* cachedOnlineIdPtr[2]{ nullptr, nullptr };
    int32_t cachedOnlineIdIdx[2]{ -1, -1 };
    bool cachedIsOnlineSide[2]{ false, false };
};

static std::unordered_map<uintptr_t, SDK::ESlateVisibility> g_generalSavedVis;
static std::unordered_map<uintptr_t, SDK::ESlateVisibility> g_granularSavedVis;
static std::unordered_map<uintptr_t, SDK::ESlateVisibility> g_makuaiSavedVis;
static std::unordered_map<uintptr_t, SDK::ESlateVisibility> g_charSelectSavedVis;
static std::unordered_map<uintptr_t, SDK::ESlateVisibility> g_postMatchSavedVis;
static std::unordered_map<uintptr_t, SDK::ESlateVisibility> g_battleStatusSavedVis;

static std::unordered_map<uintptr_t, CachedHideEntry> g_cachedGeneralHides;
static std::unordered_map<uintptr_t, CachedHideEntry> g_cachedGranularHides;
static std::unordered_map<uintptr_t, CachedHideEntry> g_cachedMakuaiHides;
static std::unordered_map<uintptr_t, CachedHideEntry> g_cachedCharSelectHides;
static std::unordered_map<uintptr_t, CachedHideEntry> g_cachedPostMatchHides;
static std::unordered_map<uintptr_t, CachedHideEntry> g_cachedBattleStatusHides;
static std::unordered_map<uintptr_t, CachedObjRef> g_cachedPostMatchRoots;
static std::unordered_map<uintptr_t, CachedHideEntry> g_cachedCharNameHides;
static std::unordered_map<uintptr_t, CachedCharNameHudWidgets> g_cachedCharNameHuds;
static std::unordered_map<uintptr_t, uint8_t> g_charNameSideActive;

struct SavedFloatChannel {
    bool hasOrig = false;
    float origDefault = 0.0f;
    std::vector<SDK::FMovieSceneFloatValue> origValues;
};

struct CachedDamageShakeSection {
    CachedObjRef ref;
    bool isMargin = false;
    bool currentlyPatched = false;
    SavedFloatChannel ch[4]{}; // 2DTransform: [0]=TransX, [1]=TransY, [2]=Rot; Margin: [0]=Top, [1]=Left, [2]=Right, [3]=Bottom
};

static std::unordered_map<uintptr_t, CachedDamageShakeSection> g_cachedDamageShakeSections;

static bool IsHudDamageShakeSection(const SDK::UObject* obj) {
    if (!obj) return false;
    bool foundDamageAnim = false;
    bool foundHudOwner = false;
    const SDK::UObject* cur = obj->Outer;
    for (int d = 0; d < 8 && IsLikelyValidPtr(cur); ++d) {
        if (ObjNameStartsWith(cur, "Anim_Damage")) {
            foundDamageAnim = true;
        }
        if (ObjNameStartsWith(cur, "WBP_UI_HUD_") ||
            (IsLikelyValidPtr(cur->Class) && ObjNameStartsWith(cur->Class, "WBP_UI_HUD_"))) {
            foundHudOwner = true;
        }
        if (foundDamageAnim && foundHudOwner) return true;
        cur = cur->Outer;
    }
    return false;
}

static void FlattenFloatChannel(SDK::FMovieSceneFloatChannel& ch, SavedFloatChannel& saved) {
    struct RawFloatValArray {
        SDK::FMovieSceneFloatValue* Data;
        int32_t Num;
        int32_t Max;
    } raw{};
    std::memcpy(&raw, &ch.Values, sizeof(raw));
    if (raw.Num <= 0 || raw.Num > 4096 || !IsLikelyValidPtr(raw.Data)) return;

    if (!saved.hasOrig) {
        saved.origDefault = ch.DefaultValue;
        saved.origValues.assign(raw.Data, raw.Data + raw.Num);
        saved.hasOrig = true;
    }

    const float restVal = saved.origValues.back().Value;
    for (int32_t i = 0; i < raw.Num; ++i) {
        raw.Data[i].Value = restVal;
        raw.Data[i].Tangent.ArriveTangent = 0.0f;
        raw.Data[i].Tangent.LeaveTangent = 0.0f;
        raw.Data[i].Tangent.ArriveTangentWeight = 0.0f;
        raw.Data[i].Tangent.LeaveTangentWeight = 0.0f;
    }
    ch.DefaultValue = restVal;
}

static void RestoreFloatChannel(SDK::FMovieSceneFloatChannel& ch, SavedFloatChannel& saved) {
    if (!saved.hasOrig) return;
    struct RawFloatValArray {
        SDK::FMovieSceneFloatValue* Data;
        int32_t Num;
        int32_t Max;
    } raw{};
    std::memcpy(&raw, &ch.Values, sizeof(raw));
    if (raw.Num == static_cast<int32_t>(saved.origValues.size()) && IsLikelyValidPtr(raw.Data)) {
        std::memcpy(raw.Data, saved.origValues.data(), saved.origValues.size() * sizeof(SDK::FMovieSceneFloatValue));
    }
    ch.DefaultValue = saved.origDefault;
}

static void ApplyDamageShakeSectionState(CachedDamageShakeSection& entry, bool flatten) {
    if (!IsCachedRefLive(entry.ref)) return;
    SDK::UObject* obj = entry.ref.ptr;
    if (!entry.isMargin) {
        auto* sec = static_cast<SDK::UMovieScene2DTransformSection*>(obj);
        if (flatten) {
            FlattenFloatChannel(sec->Translation[0], entry.ch[0]);
            FlattenFloatChannel(sec->Translation[1], entry.ch[1]);
            FlattenFloatChannel(sec->Rotation, entry.ch[2]);
            entry.currentlyPatched = true;
        }
        else if (entry.currentlyPatched) {
            RestoreFloatChannel(sec->Translation[0], entry.ch[0]);
            RestoreFloatChannel(sec->Translation[1], entry.ch[1]);
            RestoreFloatChannel(sec->Rotation, entry.ch[2]);
            entry.currentlyPatched = false;
        }
    }
    else {
        auto* sec = static_cast<SDK::UMovieSceneMarginSection*>(obj);
        if (flatten) {
            FlattenFloatChannel(sec->TopCurve, entry.ch[0]);
            FlattenFloatChannel(sec->LeftCurve, entry.ch[1]);
            FlattenFloatChannel(sec->RightCurve, entry.ch[2]);
            FlattenFloatChannel(sec->BottomCurve, entry.ch[3]);
            entry.currentlyPatched = true;
        }
        else if (entry.currentlyPatched) {
            RestoreFloatChannel(sec->TopCurve, entry.ch[0]);
            RestoreFloatChannel(sec->LeftCurve, entry.ch[1]);
            RestoreFloatChannel(sec->RightCurve, entry.ch[2]);
            RestoreFloatChannel(sec->BottomCurve, entry.ch[3]);
            entry.currentlyPatched = false;
        }
    }
}

static void RecordAndFlattenDamageShakeSection(SDK::UObject* obj, bool isMargin) {
    if (!IsLiveUObjectFast(obj)) return;
    const auto key = reinterpret_cast<uintptr_t>(obj);
    auto& entry = g_cachedDamageShakeSections[key];
    if (entry.ref.ptr != obj || entry.ref.index != obj->Index) {
        entry = CachedDamageShakeSection{};
        entry.ref = MakeCachedObjRef(obj);
        entry.isMargin = isMargin;
    }
    if (!entry.currentlyPatched) {
        ApplyDamageShakeSectionState(entry, true);
    }
}

static void SyncDamageShakeSectionsFast(bool wantDisabled, bool hideOnlyPass) {
    if (g_cachedDamageShakeSections.empty()) return;
    for (auto it = g_cachedDamageShakeSections.begin(); it != g_cachedDamageShakeSections.end(); ) {
        if (!IsCachedRefLive(it->second.ref)) {
            it = g_cachedDamageShakeSections.erase(it);
            continue;
        }
        if (wantDisabled) {
            if (!it->second.currentlyPatched) {
                ApplyDamageShakeSectionState(it->second, true);
            }
        }
        else if (!hideOnlyPass && it->second.currentlyPatched) {
            ApplyDamageShakeSectionState(it->second, false);
        }
        ++it;
    }
}

static std::atomic<bool> g_discoveryNeeded{ true };
static uint64_t g_lastDiscoveredFlags = HF_None;
static int32_t g_lastScannedGObjectsNum = 0;
static ULONGLONG g_lastSweepTick = 0;
static ULONGLONG g_lastFullScanTick = 0;
static ULONGLONG g_lastUrgentSweepTick = 0;
static ULONGLONG g_lastFastGuardTick = 0;
static ULONGLONG g_lastPostMatchEventScanTick = 0;
static ULONGLONG g_pendingDelayedSweepTick = 0;
static constexpr ULONGLONG kMinFullScanIntervalMs = 300;
static constexpr ULONGLONG kUrgentSweepCoalesceMs = 16;
static constexpr ULONGLONG kFallbackSweepIntervalMs = 2500;
static constexpr ULONGLONG kFullFallbackSweepIntervalMs = 10000;

struct CachedGameMsgAudioEntry {
    CachedObjRef ref;
    bool isUnloaded = false;
};

static std::unordered_map<uintptr_t, CachedGameMsgAudioEntry> g_cachedGameMsgAudioEvents;
static ULONGLONG g_lastAudioSyncTick = 0;
static ULONGLONG g_pendingAudioSyncTick = 0;
static bool g_gameMsgAudioNeedsReunload = false;
static ULONGLONG g_lastGameMsgAudioReunloadTick = 0;
static constexpr ULONGLONG kAudioSyncCooldownMs = 250;

static void RecordAndMuteGameMsgAudio(SDK::UObject* evObj, bool forceReunload = false) {
    if (!IsLikelyValidPtr(evObj)) return;
    const auto key = reinterpret_cast<uintptr_t>(evObj);
    auto& entry = g_cachedGameMsgAudioEvents[key];
    const bool sameLiveObj = (entry.ref.ptr == evObj && entry.ref.index == evObj->Index);
    if (!sameLiveObj) {
        entry.ref = MakeCachedObjRef(evObj);
        entry.isUnloaded = false;
    }
    if ((!entry.isUnloaded || forceReunload) && g_akUnloadDataFunc) {
        CallAkAudioUnloadData(evObj, false);
        entry.isUnloaded = true;
    }
}

// O(1) toggle/restore over cached UAkAudioEvent pointers (debounced for zero-lag rapid toggling)
static void SyncCachedAudioMapFast(
    std::unordered_map<uintptr_t, CachedGameMsgAudioEntry>& events,
    ULONGLONG& lastSyncTick,
    ULONGLONG& pendingSyncTick,
    bool wantMuted,
    ULONGLONG now,
    bool forceImmediate,
    bool forceReunload = false
) {
    if (events.empty()) return;

    bool anyNeedsChange = false;
    for (auto it = events.begin(); it != events.end(); ) {
        if (!IsCachedRefLive(it->second.ref)) {
            it = events.erase(it);
            continue;
        }
        if (it->second.isUnloaded != wantMuted || (wantMuted && forceReunload)) {
            anyNeedsChange = true;
        }
        ++it;
    }
    if (!anyNeedsChange) {
        pendingSyncTick = 0;
        return;
    }

    if (!forceImmediate && lastSyncTick != 0 && (now - lastSyncTick) < kAudioSyncCooldownMs) {
        const ULONGLONG due = lastSyncTick + kAudioSyncCooldownMs;
        if (pendingSyncTick == 0 || due < pendingSyncTick) {
            pendingSyncTick = due;
        }
        return;
    }

    for (auto& kv : events) {
        if (!IsCachedRefLive(kv.second.ref)) continue;
        if (wantMuted && (!kv.second.isUnloaded || forceReunload) && g_akUnloadDataFunc) {
            CallAkAudioUnloadData(kv.second.ref.ptr, false);
            kv.second.isUnloaded = true;
        }
        else if (!wantMuted && kv.second.isUnloaded && g_akLoadDataFunc) {
            CallAkAudioLoadData(kv.second.ref.ptr);
            kv.second.isUnloaded = false;
        }
    }
    lastSyncTick = now;
    pendingSyncTick = 0;
}

static void SyncCachedGameMsgAudioFast(bool wantMuted, ULONGLONG now, bool forceImmediate = false, bool forceReunload = false) {
    const bool doForceReunload = wantMuted && (forceReunload || g_gameMsgAudioNeedsReunload);
    if (!wantMuted) {
        g_gameMsgAudioNeedsReunload = false;
    }
    SyncCachedAudioMapFast(
        g_cachedGameMsgAudioEvents,
        g_lastAudioSyncTick,
        g_pendingAudioSyncTick,
        wantMuted,
        now,
        forceImmediate,
        doForceReunload
    );
    if (doForceReunload && g_pendingAudioSyncTick == 0) {
        g_gameMsgAudioNeedsReunload = false;
        g_lastGameMsgAudioReunloadTick = now;
    }
}

static void ScheduleGameMsgAudioReunload(ULONGLONG now, ULONGLONG delayMs) {
    g_gameMsgAudioNeedsReunload = true;
    const ULONGLONG due = now + delayMs;
    if (g_pendingAudioSyncTick == 0 || due < g_pendingAudioSyncTick) {
        g_pendingAudioSyncTick = due;
    }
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
    SyncCachedAudioMapFast(g_cachedCharSelectAudioEvents, g_lastCharSelectAudioSyncTick, g_pendingCharSelectAudioSyncTick, wantMuted, now, forceImmediate);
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

static void ClearBattleStatusCache() {
    g_cachedBattleStatusHides.clear();
    g_battleStatusSavedVis.clear();
    g_lastDiscoveredFlags &= ~HF_BattleStatusMask;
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
    constexpr uint64_t kPresetMask = HF_CharSelectPresetL | HF_CharSelectPresetR;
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

struct CachedResultCaptureState {
    CachedObjRef captureRef;
    CachedObjRef overlayImg;
    CachedObjRef characterImg;
    CachedObjRef retainerBox;
    CachedObjRef patchedMid;
    bool savedOrig = false;
    float origUseOverlay = 1.0f;
    float origUseMask = 0.0f;
    float origEdgeWidth = 1.0f;
    float origFadeWidth = 0.0f;
    float origSaturation = 0.7f;
    float origBgColorScale = 0.9f;
    float origContrast = 0.0f;
    float origGamma = 1.0f;
    MatLinearColor origEdgeColor{ 1.0f, 1.0f, 1.0f, 1.0f };
    MatLinearColor origColorAdd{ 0.0f, 0.0f, 0.0f, 0.0f };
    CachedObjRef origStencil;
    CachedObjRef origSceneDepth;
    CachedObjRef origCustomDepth;
    bool hasOrigStencil = false;
    bool hasOrigSceneDepth = false;
    bool hasOrigCustomDepth = false;
    bool currentlyPatched = false;
    ULONGLONG lastScanTick = 0;
};

static std::unordered_map<uintptr_t, CachedResultCaptureState> g_cachedResultCaptures;

static CachedResultCaptureState& EnsureResultCaptureEntryPopulated(SDK::UObject* captureWidget) {
    const auto capKey = reinterpret_cast<uintptr_t>(captureWidget);
    auto& st = g_cachedResultCaptures[capKey];
    st.captureRef = MakeCachedObjRef(captureWidget);

    const bool hasOverlay = IsCachedRefLive(st.overlayImg);
    const bool hasChar = IsCachedRefLive(st.characterImg);
    const bool hasRetainer = IsCachedRefLive(st.retainerBox);
    if ((hasOverlay && hasChar && hasRetainer) || !g_gobjects) {
        return st;
    }

    const ULONGLONG now = GetTickCount64();
    if (st.lastScanTick != 0 && (now - st.lastScanTick) < 500) {
        return st;
    }
    st.lastScanTick = now;

    const int32_t total = g_gobjects->Num();
    for (int32_t i = 0; i < total; ++i) {
        SDK::UObject* obj = g_gobjects->GetByIndex(i);
        if (!IsLikelyValidPtr(obj) || !IsLikelyValidPtr(obj->Class) || obj->IsDefaultObject()) continue;
        if ((GetClassInfoFast(obj).flags & 1u) == 0) continue;

        const uint8_t tag = LookupWidgetNameTag(GetFNameCompIdx(obj->Name));
        const bool isRetainer = (g_retainerBoxClass && obj->IsA(g_retainerBoxClass));
        if (tag != WT_ResultCaptureOverlay && tag != WT_ResultCaptureChar && !isRetainer) continue;
        if (IsArchetypeOrCDOFast(obj)) continue;

        if (FindResultCaptureAncestorFast(obj) == captureWidget) {
            if (tag == WT_ResultCaptureOverlay) st.overlayImg = MakeCachedObjRef(obj);
            else if (tag == WT_ResultCaptureChar) st.characterImg = MakeCachedObjRef(obj);
            else st.retainerBox = MakeCachedObjRef(obj);
        }
    }
    return st;
}

static bool SaveAndPatchResultCaptureMid(CachedResultCaptureState& st, SDK::UObject* mid) {
    if (!IsLikelyValidPtr(mid) || !EnsureResultCaptureParamFNames()) return false;

    bool changed = false;
    const bool isNewMid = (!st.savedOrig || !IsCachedRefLive(st.patchedMid) || st.patchedMid.ptr != mid);
    if (isNewMid) {
        st.patchedMid = MakeCachedObjRef(mid);
    }

    SDK::UObject* whiteDummyTex = GetWhiteDummyTexture();
    float curUseOverlay = 1.0f;
    float curWhite = 0.0f;
    GetMaterialScalarParam(mid, g_rcParamNames.useOverlay, &curUseOverlay);
    GetMaterialScalarParam(mid, g_rcParamNames.white, &curWhite);
    SDK::UObject* curStencil = GetMaterialTextureParam(mid, g_rcParamNames.stencil);

    float curUseMask = 0.0f, curEdgeWidth = 1.0f, curFadeWidth = 0.0f;
    float curSaturation = 1.0f, curBgScale = 0.9f;
    float curContrast = 0.0f, curGamma = 1.0f;
    GetMaterialScalarParam(mid, g_rcParamNames.useMask, &curUseMask);
    GetMaterialScalarParam(mid, g_rcParamNames.edgeWidth, &curEdgeWidth);
    GetMaterialScalarParam(mid, g_rcParamNames.fadeWidth, &curFadeWidth);
    GetMaterialScalarParam(mid, g_rcParamNames.saturation, &curSaturation);
    GetMaterialScalarParam(mid, g_rcParamNames.bgColorScale, &curBgScale);
    GetMaterialScalarParam(mid, g_rcParamNames.contrast, &curContrast);
    GetMaterialScalarParam(mid, g_rcParamNames.gamma, &curGamma);

    MatLinearColor curEdgeColor{}, curColorAdd{};
    GetMaterialVectorParam(mid, g_rcParamNames.edgeColor, &curEdgeColor);
    GetMaterialVectorParam(mid, g_rcParamNames.colorAdd, &curColorAdd);

    SDK::UObject* curSceneDepth = GetMaterialTextureParam(mid, g_rcParamNames.sceneDepth);
    SDK::UObject* curCustomDepth = GetMaterialTextureParam(mid, g_rcParamNames.customDepth);

    const bool hasAnyValidTex =
        IsValidResultCaptureTexture(curStencil, whiteDummyTex) ||
        IsValidResultCaptureTexture(curSceneDepth, whiteDummyTex) ||
        IsValidResultCaptureTexture(curCustomDepth, whiteDummyTex);
    const bool hasAnyDummyTex =
        (whiteDummyTex != nullptr) &&
        (curStencil == whiteDummyTex || curSceneDepth == whiteDummyTex || curCustomDepth == whiteDummyTex);
    const bool midAlreadyPatched =
        hasAnyDummyTex || (!hasAnyValidTex && curUseOverlay <= 0.001f && curEdgeWidth <= 0.001f);

    if (isNewMid) {
        if (!midAlreadyPatched) {
            st.origUseOverlay = (curUseOverlay > 0.001f) ? curUseOverlay : 1.0f;
            st.origUseMask = curUseMask;
            st.origEdgeWidth = (curEdgeWidth > 0.001f) ? curEdgeWidth : 1.0f;
            st.origFadeWidth = curFadeWidth;
            st.origSaturation = (curSaturation > 0.001f && std::fabs(curSaturation - 1.0f) > 0.001f) ? curSaturation : 0.7f;
            st.origBgColorScale = (curBgScale > 0.001f) ? curBgScale : 0.9f;
            st.origContrast = curContrast;
            st.origGamma = (curGamma > 0.001f) ? curGamma : 1.0f;
            st.origEdgeColor = curEdgeColor;
            st.origColorAdd = curColorAdd;
        }
        else {
            st.origUseOverlay = 1.0f;
            st.origUseMask = 0.0f;
            st.origEdgeWidth = 1.0f;
            st.origFadeWidth = 0.0f;
            st.origSaturation = 0.7f;
            st.origBgColorScale = 0.9f;
            st.origContrast = 0.0f;
            st.origGamma = 1.0f;
            st.origEdgeColor = MatLinearColor{ 1.0f, 1.0f, 1.0f, 1.0f };
            st.origColorAdd = MatLinearColor{ 0.0f, 0.0f, 0.0f, 0.0f };
        }
        st.savedOrig = true;
        changed = true;
    }
    else if (!midAlreadyPatched) {
        if (curUseOverlay > 0.001f) st.origUseOverlay = curUseOverlay;
        st.origUseMask = curUseMask;
        if (curEdgeWidth > 0.001f) st.origEdgeWidth = curEdgeWidth;
        st.origFadeWidth = curFadeWidth;
        if (curSaturation > 0.001f && std::fabs(curSaturation - 1.0f) > 0.001f) st.origSaturation = curSaturation;
        if (curBgScale > 0.001f) st.origBgColorScale = curBgScale;
        st.origContrast = curContrast;
        if (curGamma > 0.001f) st.origGamma = curGamma;
        st.origEdgeColor = curEdgeColor;
        st.origColorAdd = curColorAdd;
    }

    RecordResultCaptureTextureOrigin(curStencil, whiteDummyTex, st.origStencil, st.hasOrigStencil, g_rcGlobalOrigStencil);
    RecordResultCaptureTextureOrigin(curSceneDepth, whiteDummyTex, st.origSceneDepth, st.hasOrigSceneDepth, g_rcGlobalOrigSceneDepth);
    RecordResultCaptureTextureOrigin(curCustomDepth, whiteDummyTex, st.origCustomDepth, st.hasOrigCustomDepth, g_rcGlobalOrigCustomDepth);

    auto isColorNonZero = [](const MatLinearColor& c) -> bool {
        return std::fabs(c.R) > 0.001f || std::fabs(c.G) > 0.001f ||
            std::fabs(c.B) > 0.001f || std::fabs(c.A) > 0.001f;
        };

    const bool drifted =
        !st.currentlyPatched || changed ||
        curUseOverlay > 0.001f ||
        curUseMask > 0.001f ||
        curEdgeWidth > 0.001f ||
        curFadeWidth > 0.001f ||
        curWhite > 0.001f ||
        std::fabs(curSaturation - 1.0f) > 0.001f ||
        std::fabs(curBgScale - 1.0f) > 0.001f ||
        std::fabs(curContrast) > 0.001f ||
        std::fabs(curGamma - 1.0f) > 0.001f ||
        isColorNonZero(curEdgeColor) ||
        isColorNonZero(curColorAdd) ||
        curStencil != whiteDummyTex ||
        curSceneDepth != whiteDummyTex ||
        curCustomDepth != whiteDummyTex;

    if (drifted) {
        const MatLinearColor zeroColor{ 0.0f, 0.0f, 0.0f, 0.0f };
        SetMaterialScalarParam(mid, g_rcParamNames.useOverlay, 0.0f);
        SetMaterialScalarParam(mid, g_rcParamNames.useMask, 0.0f);
        SetMaterialScalarParam(mid, g_rcParamNames.edgeWidth, 0.0f);
        SetMaterialScalarParam(mid, g_rcParamNames.fadeWidth, 0.0f);
        SetMaterialScalarParam(mid, g_rcParamNames.white, 0.0f);
        SetMaterialScalarParam(mid, g_rcParamNames.saturation, 1.0f);
        SetMaterialScalarParam(mid, g_rcParamNames.bgColorScale, 1.0f);
        SetMaterialScalarParam(mid, g_rcParamNames.contrast, 0.0f);
        SetMaterialScalarParam(mid, g_rcParamNames.gamma, 1.0f);
        SetMaterialVectorParam(mid, g_rcParamNames.edgeColor, zeroColor);
        SetMaterialVectorParam(mid, g_rcParamNames.colorAdd, zeroColor);
        SetMaterialTextureParam(mid, g_rcParamNames.stencil, whiteDummyTex);
        SetMaterialTextureParam(mid, g_rcParamNames.sceneDepth, whiteDummyTex);
        SetMaterialTextureParam(mid, g_rcParamNames.customDepth, whiteDummyTex);
        changed = true;
    }

    st.currentlyPatched = true;
    return changed;
}

static void ApplyResultCapturePatch(CachedResultCaptureState& st) {
    if (IsCachedRefLive(st.captureRef) &&
        (!IsCachedRefLive(st.overlayImg) || !IsCachedRefLive(st.characterImg) || !IsCachedRefLive(st.retainerBox))) {
        EnsureResultCaptureEntryPopulated(st.captureRef.ptr);
    }

    bool changed = false;

    if (IsCachedRefLive(st.characterImg)) {
        SDK::ESlateVisibility curVis = SDK::ESlateVisibility::Visible;
        if (!GetWidgetVis(st.characterImg.ptr, &curVis) || !IsVisHiddenOrCollapsed(curVis)) {
            HideWidgetPreservingOrigVis(st.characterImg.ptr, g_postMatchSavedVis, false);
            changed = true;
        }
    }

    if (IsCachedRefLive(st.overlayImg)) {
        SDK::UObject* mid = GetImageDynamicMaterial(st.overlayImg.ptr);
        if (mid && SaveAndPatchResultCaptureMid(st, mid)) {
            changed = true;
        }
    }

    if (changed && IsCachedRefLive(st.retainerBox)) {
        CallRetainerRequestRender(st.retainerBox.ptr);
    }
}

static void RestoreResultCapturePatch(CachedResultCaptureState& st, bool isTeardown = false) {
    if (!st.currentlyPatched) {
        if (isTeardown && st.characterImg.ptr) {
            g_postMatchSavedVis.erase(reinterpret_cast<uintptr_t>(st.characterImg.ptr));
        }
        return;
    }

    if (isTeardown) {
        if (st.characterImg.ptr) {
            g_postMatchSavedVis.erase(reinterpret_cast<uintptr_t>(st.characterImg.ptr));
        }
    }
    else if (IsCachedRefLive(st.characterImg)) {
        RestoreWidgetOrigVis(st.characterImg.ptr, g_postMatchSavedVis);
    }

    if (EnsureResultCaptureParamFNames()) {
        SDK::UObject* mid = nullptr;
        if (isTeardown) {
            if (IsCachedRefLive(st.patchedMid)) {
                mid = st.patchedMid.ptr;
            }
        }
        else {
            mid = IsCachedRefLive(st.overlayImg) ? GetImageDynamicMaterial(st.overlayImg.ptr) : nullptr;
            if (!mid && IsCachedRefLive(st.patchedMid)) {
                mid = st.patchedMid.ptr;
            }
        }
        if (mid) {
            SDK::UObject* whiteDummyTex = GetWhiteDummyTexture();
            const float restoreUseOverlay = (st.savedOrig && st.origUseOverlay > 0.001f) ? st.origUseOverlay : 1.0f;
            const float restoreUseMask = st.savedOrig ? st.origUseMask : 0.0f;
            const float restoreEdgeWidth = (st.savedOrig && st.origEdgeWidth > 0.001f) ? st.origEdgeWidth : 1.0f;
            const float restoreFadeWidth = st.savedOrig ? st.origFadeWidth : 0.0f;
            const float restoreBgColorScale = (st.savedOrig && st.origBgColorScale > 0.001f && std::fabs(st.origBgColorScale - 1.0f) > 0.001f)
                ? st.origBgColorScale : 0.9f;
            const float restoreSaturation = (st.savedOrig && st.origSaturation > 0.001f && std::fabs(st.origSaturation - 1.0f) > 0.001f)
                ? st.origSaturation : 0.7f;
            const float restoreContrast = st.savedOrig ? st.origContrast : 0.0f;
            const float restoreGamma = (st.savedOrig && st.origGamma > 0.001f) ? st.origGamma : 1.0f;

            const bool hasNonZeroEdgeColor = st.savedOrig &&
                (std::fabs(st.origEdgeColor.R) > 0.001f || std::fabs(st.origEdgeColor.G) > 0.001f ||
                    std::fabs(st.origEdgeColor.B) > 0.001f || std::fabs(st.origEdgeColor.A) > 0.001f);
            const MatLinearColor restoreEdgeColor = hasNonZeroEdgeColor
                ? st.origEdgeColor
                : MatLinearColor{ 1.0f, 1.0f, 1.0f, 1.0f };
            const MatLinearColor restoreColorAdd = st.savedOrig
                ? st.origColorAdd
                : MatLinearColor{ 0.0f, 0.0f, 0.0f, 0.0f };

            SDK::UObject* restoreStencil = ResolveResultCaptureRestoreTexture(
                st.hasOrigStencil, st.origStencil, g_rcGlobalOrigStencil, whiteDummyTex);
            SDK::UObject* restoreSceneDepth = ResolveResultCaptureRestoreTexture(
                st.hasOrigSceneDepth, st.origSceneDepth, g_rcGlobalOrigSceneDepth, whiteDummyTex);
            SDK::UObject* restoreCustomDepth = ResolveResultCaptureRestoreTexture(
                st.hasOrigCustomDepth, st.origCustomDepth, g_rcGlobalOrigCustomDepth, whiteDummyTex);

            SetMaterialScalarParam(mid, g_rcParamNames.useOverlay, restoreUseOverlay);
            SetMaterialScalarParam(mid, g_rcParamNames.useMask, restoreUseMask);
            SetMaterialScalarParam(mid, g_rcParamNames.edgeWidth, restoreEdgeWidth);
            SetMaterialScalarParam(mid, g_rcParamNames.fadeWidth, restoreFadeWidth);
            SetMaterialScalarParam(mid, g_rcParamNames.bgColorScale, restoreBgColorScale);
            SetMaterialScalarParam(mid, g_rcParamNames.contrast, restoreContrast);
            SetMaterialScalarParam(mid, g_rcParamNames.gamma, restoreGamma);
            SetMaterialScalarParam(mid, g_rcParamNames.white, 0.0f);
            SetMaterialScalarParam(mid, g_rcParamNames.saturation, restoreSaturation);
            SetMaterialVectorParam(mid, g_rcParamNames.edgeColor, restoreEdgeColor);
            SetMaterialVectorParam(mid, g_rcParamNames.colorAdd, restoreColorAdd);
            SetMaterialTextureParam(mid, g_rcParamNames.stencil, restoreStencil);
            SetMaterialTextureParam(mid, g_rcParamNames.sceneDepth, restoreSceneDepth);
            SetMaterialTextureParam(mid, g_rcParamNames.customDepth, restoreCustomDepth);
        }
    }

    st.currentlyPatched = false;

    if (!isTeardown && IsCachedRefLive(st.retainerBox)) {
        CallRetainerRequestRender(st.retainerBox.ptr);
    }
}

static void SyncResultCaptureStatesFast(bool wantHide, bool hideOnlyPass) {
    for (auto it = g_cachedResultCaptures.begin(); it != g_cachedResultCaptures.end(); ) {
        if (!IsCachedRefLive(it->second.captureRef)) {
            RestoreResultCapturePatch(it->second, true);
            it = g_cachedResultCaptures.erase(it);
            continue;
        }
        if (wantHide) {
            ApplyResultCapturePatch(it->second);
        }
        else if (!hideOnlyPass) {
            RestoreResultCapturePatch(it->second, false);
        }
        ++it;
    }
}

static void ClearPostMatchCache() {
    for (auto& kv : g_cachedResultCaptures) {
        RestoreResultCapturePatch(kv.second, true);
    }
    g_cachedResultCaptures.clear();
    g_cachedPostMatchHides.clear();
    g_cachedPostMatchRoots.clear();
    g_postMatchSavedVis.clear();
    if (!IsCachedRefLive(g_rcGlobalOrigStencil)) g_rcGlobalOrigStencil.Clear();
    if (!IsCachedRefLive(g_rcGlobalOrigSceneDepth)) g_rcGlobalOrigSceneDepth.Clear();
    if (!IsCachedRefLive(g_rcGlobalOrigCustomDepth)) g_rcGlobalOrigCustomDepth.Clear();
    g_lastPostMatchEventScanTick = 0;
    g_lastDiscoveredFlags &= ~HF_PostMatchMask;
    g_discoveryNeeded.store(true, std::memory_order_release);
}

static bool TryInterceptResultCaptureMidParam(SDK::UObject* mid, SDK::UFunction* fn, void* params, ProcessEventFn origPE) {
    if (!params || !IsLikelyValidPtr(params) || g_cachedResultCaptures.empty() || !EnsureResultCaptureParamFNames()) {
        return false;
    }

    CachedResultCaptureState* matched = nullptr;
    for (auto& kv : g_cachedResultCaptures) {
        if (kv.second.patchedMid.ptr == mid && kv.second.patchedMid.index == mid->Index) {
            matched = &kv.second;
            break;
        }
    }
    if (!matched) return false;

    const uint32_t paramIdx = GetFNameCompIdx(*reinterpret_cast<const SDK::FName*>(params));
    if (fn == g_setScalarParamFunc) {
        struct SetScalarParamParams {
            SDK::FName ParameterName;
            float Value;
            uint8_t ExtraPad[0x10]{};
        };
        const auto* inP = reinterpret_cast<const SetScalarParamParams*>(params);
        float neutralVal = 0.0f;
        bool overrideParam = false;

        if (paramIdx == GetFNameCompIdx(g_rcParamNames.useOverlay)) {
            if (inP->Value > 0.001f) matched->origUseOverlay = inP->Value;
            neutralVal = 0.0f;
            overrideParam = true;
        }
        else if (paramIdx == GetFNameCompIdx(g_rcParamNames.useMask)) {
            matched->origUseMask = inP->Value;
            neutralVal = 0.0f;
            overrideParam = true;
        }
        else if (paramIdx == GetFNameCompIdx(g_rcParamNames.edgeWidth)) {
            if (inP->Value > 0.001f) matched->origEdgeWidth = inP->Value;
            neutralVal = 0.0f;
            overrideParam = true;
        }
        else if (paramIdx == GetFNameCompIdx(g_rcParamNames.fadeWidth)) {
            matched->origFadeWidth = inP->Value;
            neutralVal = 0.0f;
            overrideParam = true;
        }
        else if (paramIdx == GetFNameCompIdx(g_rcParamNames.white)) {
            neutralVal = 0.0f;
            overrideParam = true;
        }
        else if (paramIdx == GetFNameCompIdx(g_rcParamNames.saturation)) {
            if (inP->Value > 0.001f && std::fabs(inP->Value - 1.0f) > 0.001f) matched->origSaturation = inP->Value;
            neutralVal = 1.0f;
            overrideParam = true;
        }
        else if (paramIdx == GetFNameCompIdx(g_rcParamNames.bgColorScale)) {
            if (inP->Value > 0.001f && std::fabs(inP->Value - 1.0f) > 0.001f) matched->origBgColorScale = inP->Value;
            neutralVal = 1.0f;
            overrideParam = true;
        }
        else if (paramIdx == GetFNameCompIdx(g_rcParamNames.contrast)) {
            matched->origContrast = inP->Value;
            neutralVal = 0.0f;
            overrideParam = true;
        }
        else if (paramIdx == GetFNameCompIdx(g_rcParamNames.gamma)) {
            if (inP->Value > 0.001f) matched->origGamma = inP->Value;
            neutralVal = 1.0f;
            overrideParam = true;
        }

        if (overrideParam && std::fabs(inP->Value - neutralVal) > 0.001f) {
            SetScalarParamParams patched{};
            patched.ParameterName = inP->ParameterName;
            patched.Value = neutralVal;
            origPE(mid, fn, &patched);
            matched->currentlyPatched = true;
            return true;
        }
        return false;
    }

    if (fn == g_setVectorParamFunc) {
        struct SetVectorParamParams {
            SDK::FName ParameterName;
            MatLinearColor Value;
            uint8_t ExtraPad[0x10]{};
        };
        const auto* inP = reinterpret_cast<const SetVectorParamParams*>(params);
        bool overrideParam = false;
        if (paramIdx == GetFNameCompIdx(g_rcParamNames.edgeColor)) {
            matched->origEdgeColor = inP->Value;
            overrideParam = true;
        }
        else if (paramIdx == GetFNameCompIdx(g_rcParamNames.colorAdd)) {
            matched->origColorAdd = inP->Value;
            overrideParam = true;
        }

        if (overrideParam &&
            (std::fabs(inP->Value.R) > 0.001f || std::fabs(inP->Value.G) > 0.001f ||
                std::fabs(inP->Value.B) > 0.001f || std::fabs(inP->Value.A) > 0.001f)) {
            SetVectorParamParams patched{};
            patched.ParameterName = inP->ParameterName;
            patched.Value = MatLinearColor{ 0.0f, 0.0f, 0.0f, 0.0f };
            origPE(mid, fn, &patched);
            matched->currentlyPatched = true;
            return true;
        }
        return false;
    }

    if (fn == g_setTexParamFunc) {
        struct SetTexParamParams {
            SDK::FName ParameterName;
            SDK::UObject* Value;
            uint8_t ExtraPad[0x10]{};
        };
        const auto* inP = reinterpret_cast<const SetTexParamParams*>(params);
        SDK::UObject* whiteDummyTex = GetWhiteDummyTexture();
        bool overrideParam = false;
        if (paramIdx == GetFNameCompIdx(g_rcParamNames.stencil)) {
            RecordResultCaptureTextureOrigin(inP->Value, whiteDummyTex, matched->origStencil, matched->hasOrigStencil, g_rcGlobalOrigStencil);
            overrideParam = true;
        }
        else if (paramIdx == GetFNameCompIdx(g_rcParamNames.sceneDepth)) {
            RecordResultCaptureTextureOrigin(inP->Value, whiteDummyTex, matched->origSceneDepth, matched->hasOrigSceneDepth, g_rcGlobalOrigSceneDepth);
            overrideParam = true;
        }
        else if (paramIdx == GetFNameCompIdx(g_rcParamNames.customDepth)) {
            RecordResultCaptureTextureOrigin(inP->Value, whiteDummyTex, matched->origCustomDepth, matched->hasOrigCustomDepth, g_rcGlobalOrigCustomDepth);
            overrideParam = true;
        }

        if (overrideParam && inP->Value != whiteDummyTex) {
            SetTexParamParams patched{};
            patched.ParameterName = inP->ParameterName;
            patched.Value = whiteDummyTex;
            origPE(mid, fn, &patched);
            matched->currentlyPatched = true;
            return true;
        }
        return false;
    }

    return false;
}

static void RecordAndHideGeneral(SDK::UObject* obj, uint64_t flagBit, bool isReplayInfo, bool opacityOnly = false) {
    if (!IsLikelyValidPtr(obj)) return;
    const auto key = reinterpret_cast<uintptr_t>(obj);
    auto& entry = g_cachedGeneralHides[key];
    entry.ref = MakeCachedObjRef(obj);
    entry.flagBit |= flagBit;
    entry.isReplayInfo = entry.isReplayInfo || isReplayInfo;
    entry.currentlyHidden = true;
    entry.useOpacity = !isReplayInfo;
    entry.useVisibility = isReplayInfo || !opacityOnly || ((entry.flagBit & ~HF_GameMessages) != 0);

    if (isReplayInfo) {
        ApplyReplayInfoState(obj, true);
    }
    else {
        SetWidgetOpacity(obj, 0.0f);
        if (entry.useVisibility) {
            HideWidgetPreservingOrigVis(obj, g_generalSavedVis, false);
        }
    }
}

static void RecordAndHideGranular(
    SDK::UObject* obj,
    uint64_t flagBit,
    std::unordered_map<uintptr_t, CachedHideEntry>& cacheMap,
    std::unordered_map<uintptr_t, SDK::ESlateVisibility>& savedVisMap,
    bool touchOpacity = true,
    bool touchVisibility = true
) {
    if (!IsLikelyValidPtr(obj)) return;
    const auto key = reinterpret_cast<uintptr_t>(obj);
    auto& entry = cacheMap[key];
    entry.ref = MakeCachedObjRef(obj);
    entry.flagBit |= flagBit;
    entry.currentlyHidden = true;
    entry.useOpacity = touchOpacity;
    entry.useVisibility = touchVisibility;

    if (touchOpacity) {
        SetWidgetOpacity(obj, 0.0f);
    }
    if (touchVisibility) {
        HideWidgetPreservingOrigVis(obj, savedVisMap, false);
    }
}

static void EnforcePostMatchWidgetsImmediate(uint64_t hf) {
    if ((hf & HF_PostMatchMask) == 0) return;

    for (auto it = g_cachedPostMatchHides.begin(); it != g_cachedPostMatchHides.end(); ) {
        if (!IsCachedRefLive(it->second.ref)) {
            g_postMatchSavedVis.erase(it->first);
            it = g_cachedPostMatchHides.erase(it);
            continue;
        }
        if ((it->second.flagBit & hf) != 0) {
            SDK::UObject* obj = it->second.ref.ptr;
            if (it->second.useOpacity) {
                SetWidgetOpacity(obj, 0.0f);
            }
            if (it->second.useVisibility) {
                HideWidgetPreservingOrigVis(obj, g_postMatchSavedVis, false);
            }
            it->second.currentlyHidden = true;
        }
        ++it;
    }

    if ((hf & HF_PostMatchBg) != 0 && !g_cachedResultCaptures.empty()) {
        SyncResultCaptureStatesFast(true, true);
    }
}

static void ReconcileCachedCharNamesFast(uint64_t hf, bool hideOnlyPass) {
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
        CachedCharNameHudWidgets& cw = it->second;
        uint8_t& activeMask = g_charNameSideActive[hudKey];

        for (int s = 0; s < 2; ++s) {
            const uint8_t sideBit = static_cast<uint8_t>(1u << s);
            const uint64_t sideFlag = (s == 0) ? HF_CharNameL : HF_CharNameR;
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
            bool isOnlineSide = false;
            if (onlineIdText) {
                if (cw.cachedOnlineIdPtr[s] != onlineIdText ||
                    cw.cachedOnlineIdIdx[s] != onlineIdText->Index ||
                    !cw.cachedIsOnlineSide[s]) {
                    cw.cachedOnlineIdPtr[s] = onlineIdText;
                    cw.cachedOnlineIdIdx[s] = onlineIdText->Index;
                    cw.cachedIsOnlineSide[s] = !ReadTextBlockUtf8(onlineIdText).empty();
                }
                isOnlineSide = cw.cachedIsOnlineSide[s];
            }
            else {
                cw.cachedOnlineIdPtr[s] = nullptr;
                cw.cachedOnlineIdIdx[s] = -1;
                cw.cachedIsOnlineSide[s] = false;
            }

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
                // Always restore OnlineID_Base background plate (Tranquility keeps it visible behind character names)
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
static void SyncCachedHidesFast(uint64_t hf, bool hideOnlyPass) {
    auto syncMap = [hf, hideOnlyPass](
        std::unordered_map<uintptr_t, CachedHideEntry>& cacheMap,
        std::unordered_map<uintptr_t, SDK::ESlateVisibility>& savedVisMap,
        bool allowReplayRestore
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
                        if (it->second.useOpacity) SetWidgetOpacity(obj, 0.0f);
                        if (it->second.useVisibility) HideWidgetPreservingOrigVis(obj, savedVisMap, false);
                    }
                    it->second.currentlyHidden = true;
                }
                else if (!hideOnlyPass && it->second.currentlyHidden) {
                    if (allowReplayRestore && it->second.isReplayInfo) {
                        ApplyReplayInfoState(obj, false);
                    }
                    else {
                        if (it->second.useOpacity) SetWidgetOpacity(obj, 1.0f);
                        if (it->second.useVisibility) RestoreWidgetOrigVis(obj, savedVisMap);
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

    syncMap(g_cachedGeneralHides, g_generalSavedVis, true);
    syncMap(g_cachedGranularHides, g_granularSavedVis, false);
    syncMap(g_cachedBattleStatusHides, g_battleStatusSavedVis, false);
    syncMap(g_cachedMakuaiHides, g_makuaiSavedVis, false);
    syncMap(g_cachedCharSelectHides, g_charSelectSavedVis, false);
    syncMap(g_cachedPostMatchHides, g_postMatchSavedVis, false);
    SyncResultCaptureStatesFast((hf & HF_PostMatchBg) != 0, hideOnlyPass);
    SyncDamageShakeSectionsFast((hf & HF_DisableHudDamageShake) != 0, hideOnlyPass);
    ReconcileCachedCharNamesFast(hf, hideOnlyPass);
}

// O(1) bounded per-frame anti-flicker guard over cached live pointers (zero GObjects scan)
static void EnforceCachedHidesFast(ULONGLONG now) {
    const uint64_t hf = g_hideFlagsFast.load(std::memory_order_relaxed);
    if (hf == HF_None) return;

    if (now - g_lastFastGuardTick < 50) return;
    g_lastFastGuardTick = now;

    if ((hf & HF_PostMatchMask) != 0 &&
        (!g_cachedPostMatchHides.empty() || !g_cachedResultCaptures.empty() || !g_cachedPostMatchRoots.empty())) {
        EnforcePostMatchWidgetsImmediate(hf);
    }

    auto enforceMap = [hf](std::unordered_map<uintptr_t, CachedHideEntry>& map,
        std::unordered_map<uintptr_t, SDK::ESlateVisibility>& savedMap) {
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
                        if (it->second.useOpacity) SetWidgetOpacity(obj, 0.0f);
                        if (it->second.useVisibility) HideWidgetPreservingOrigVis(obj, savedMap, false);
                    }
                    it->second.currentlyHidden = true;
                }
                ++it;
            }
        };

    enforceMap(g_cachedGranularHides, g_granularSavedVis);
    enforceMap(g_cachedBattleStatusHides, g_battleStatusSavedVis);
    enforceMap(g_cachedMakuaiHides, g_makuaiSavedVis);
    enforceMap(g_cachedCharSelectHides, g_charSelectSavedVis);

    for (auto it = g_cachedCharNameHides.begin(); it != g_cachedCharNameHides.end(); ) {
        if (!IsCachedRefLive(it->second.ref)) {
            g_granularSavedVis.erase(it->first);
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
        enforceMap(g_cachedGeneralHides, g_generalSavedVis);
    }
}

static inline void ScheduleDelayedSweep(ULONGLONG dueTick) {
    if (g_pendingDelayedSweepTick == 0 || dueTick < g_pendingDelayedSweepTick) {
        g_pendingDelayedSweepTick = dueTick;
    }
}

static void RunFullDiscoverySweepOnGameThread(uint64_t hf) {
    if (!g_gobjects || !g_widgetClass || !oProcessEvent || hf == HF_None) return;

    const bool hideAll = (hf & HF_HideAll) != 0;
    const bool hideBattle = (hf & HF_BattleHud) != 0;
    const bool hideReplayInfo = (hf & HF_ReplayInfo) != 0;
    const bool hideMessages = (hf & HF_GameMessages) != 0;
    const bool muteGameMsgAudio = (hf & HF_MuteGameMessageAudio) != 0;
    const bool muteCharSelectAudio = (hf & HF_CharSelectMuteAnnouncer) != 0;
    const bool hideGuide = (hf & HF_GuideText) != 0;
    const bool disableHudDamageShake = (hf & HF_DisableHudDamageShake) != 0;
    const bool needCharNameWork = (hf & (HF_CharNameL | HF_CharNameR)) != 0;
    const uint64_t battleGranularFlags = hf & HF_BattleGranularMask;
    const uint64_t battleStatusFlags = hf & HF_BattleStatusMask;
    const uint64_t makuaiGranularFlags = hf & HF_MakuaiGranularMask;
    const uint64_t charSelectFlags = hf & HF_CharSelectMask;
    const uint64_t postMatchFlags = hf & HF_PostMatchMask;

    // Refresh class-info cache on full discovery sweeps so recycled UClass* pointers cannot go stale
    std::memset(g_classInfoCache, 0, sizeof(g_classInfoCache));
    const int32_t total = g_gobjects->Num();
    g_lastScannedGObjectsNum = total;

    struct BattleStatusSeed {
        SDK::UObject* obj = nullptr;
        int cat = -1;
        uint64_t flagBit = HF_None;
    };
    std::unordered_map<uintptr_t, std::vector<BattleStatusSeed>> battleStatusGroups;

    const bool forceReunloadAudio = muteGameMsgAudio && g_gameMsgAudioNeedsReunload;
    for (int32_t i = 0; i < total; ++i) {
        SDK::UObject* obj = g_gobjects->GetByIndex(i);
        if (!IsLikelyValidPtr(obj) || !IsLikelyValidPtr(obj->Class) || obj->IsDefaultObject()) continue;

        const ClassInfoSlot& ci = GetClassInfoFast(obj);
        if ((ci.flags & 4u) != 0) {
            if (!IsArchetypeOrCDOFast(obj)) {
                if (muteGameMsgAudio && IsGameMsgAudioEventObj(obj)) {
                    RecordAndMuteGameMsgAudio(obj, forceReunloadAudio);
                }
                else if (muteCharSelectAudio && IsCharSelectAnnouncerEventObj(obj)) {
                    TrackCharSelectAudioEvent(obj);
                }
            }
            continue;
        }
        if ((ci.flags & (8u | 16u)) != 0) {
            if (disableHudDamageShake && !hideAll && IsHudDamageShakeSection(obj)) {
                RecordAndFlattenDamageShakeSection(obj, (ci.flags & 16u) != 0);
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
                if (IsLiveUObjectFast(guide->HorizontalBox_206)) {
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
                RecordAndHideGeneral(obj, HF_GameMessages, false, true);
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
                    const uint64_t matchedFlag = ClassifyCharSelectTagFlag(csTag, csAncestor);
                    if (matchedFlag != HF_None && (matchedFlag & hf) != 0) {
                        RecordAndHideGranular(obj, matchedFlag, g_cachedCharSelectHides, g_charSelectSavedVis, false, true);
                    }
                }
                continue;
            }
        }

        // Post-Match screen element discovery (WBP_UI_Result_New_C / WBP_UI_Result_S3_C / WBP_UI_Result_New_Name_C / WBP_ResultSceneCapture)
        if (postMatchFlags != 0) {
            if (ci.scTag == SC_PostMatch && !IsArchetypeOrCDOFast(obj)) {
                g_cachedPostMatchRoots[reinterpret_cast<uintptr_t>(obj)] = MakeCachedObjRef(obj);
                continue;
            }
            const uint8_t pmTag = LookupWidgetNameTag(GetFNameCompIdx(obj->Name));
            const bool isImg = (ci.flags & 2u) != 0;
            if ((hf & HF_PostMatchBg) != 0 &&
                (pmTag == WT_ResultCaptureOverlay || pmTag == WT_ResultCaptureChar ||
                    (g_retainerBoxClass && obj->IsA(g_retainerBoxClass)))) {
                if (!IsArchetypeOrCDOFast(obj)) {
                    SDK::UObject* capAncestor = FindResultCaptureAncestorFast(obj);
                    if (capAncestor) {
                        auto& st = g_cachedResultCaptures[reinterpret_cast<uintptr_t>(capAncestor)];
                        st.captureRef = MakeCachedObjRef(capAncestor);
                        if (pmTag == WT_ResultCaptureOverlay) st.overlayImg = MakeCachedObjRef(obj);
                        else if (pmTag == WT_ResultCaptureChar) st.characterImg = MakeCachedObjRef(obj);
                        else st.retainerBox = MakeCachedObjRef(obj);
                        continue;
                    }
                }
            }
            const auto pmKey = reinterpret_cast<uintptr_t>(obj);
            const auto pmIt = g_cachedPostMatchHides.find(pmKey);
            if (pmIt != g_cachedPostMatchHides.end() && pmIt->second.ref.index == obj->Index && (pmIt->second.flagBit & hf) != 0) {
                continue;
            }
            if (!IsArchetypeOrCDOFast(obj) &&
                (ci.scTag == SC_PostMatchName || FindPostMatchAncestorFast(obj) != nullptr)) {
                const uint64_t matchedFlag = ClassifyPostMatchWidgetFlag(obj, pmTag, ci.scTag, isImg);
                if (matchedFlag != HF_None && (matchedFlag & hf) != 0) {
                    const bool isOpacityOnly = (matchedFlag == HF_PostMatchWinnerName ||
                        matchedFlag == HF_PostMatchFightMoney ||
                        matchedFlag == HF_PostMatchFightPass);
                    RecordAndHideGranular(
                        obj,
                        matchedFlag,
                        g_cachedPostMatchHides,
                        g_postMatchSavedVis,
                        isOpacityOnly,
                        !isOpacityOnly
                    );
                }
                continue;
            }
        }

        // In-Battle Status Indicator discovery (WBP_UI_Practice_Info_L_S2 / WBP_UI_Practice_Info_R_S2)
        // Collect all 7 indicator seed categories so we can resolve each indicator's exclusive parent container panel
        // (hides sibling "Hit Combo" / "Damage" / "(chip)" labels and colored underline bars together with the text/glow)
        if (battleStatusFlags != 0) {
            const uint8_t bsTag = LookupWidgetNameTag(GetFNameCompIdx(obj->Name));
            if (bsTag >= WT_StatusCombo && bsTag <= WT_StatusSuccess) {
                if (!IsArchetypeOrCDOFast(obj)) {
                    int side = -1;
                    SDK::UObject* practiceInfo = FindPracticeInfoAncestorFast(obj, &side);
                    if (practiceInfo && (side == 0 || side == 1)) {
                        const int cat = ClassifyBattleStatusCategory(bsTag, side, obj);
                        if (cat >= 0) {
                            const uint64_t matchedFlag = ClassifyBattleStatusTagFlag(bsTag, side, obj);
                            battleStatusGroups[reinterpret_cast<uintptr_t>(practiceInfo)].push_back({ obj, cat, matchedFlag });
                        }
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

        uint64_t matchedFlag = ClassifyWidgetTagFlag(tag, inBattleHud, inPlayerHud, inMakuai, obj);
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

    if (!battleStatusGroups.empty() && !hideAll) {
        auto isStopPanel = [](SDK::UObject* p) -> bool {
            if (!p) return true;
            if (ObjNameEquals(p, "Combo_Info")) return true;
            const uint8_t psc = ClassifyScreenClass(p);
            return psc == SC_PracticeInfoL || psc == SC_PracticeInfoR || psc == SC_Practice;
            };

        for (const auto& groupKv : battleStatusGroups) {
            const auto& seeds = groupKv.second;
            std::unordered_map<uintptr_t, uint32_t> panelCatMask;

            if (g_getParentFunc) {
                for (const auto& s : seeds) {
                    const uint32_t catBit = 1u << static_cast<uint32_t>(s.cat);
                    SDK::UObject* p = GetWidgetParent(s.obj);
                    for (int d = 0; d < 10 && p; ++d) {
                        if (isStopPanel(p)) break;
                        SDK::UObject* grandParent = GetWidgetParent(p);
                        if (!grandParent) break; // Never hide the UserWidget's root WidgetTree panel
                        panelCatMask[reinterpret_cast<uintptr_t>(p)] |= catBit;
                        p = grandParent;
                    }
                }
            }

            for (const auto& s : seeds) {
                if (s.flagBit == HF_None) continue;

                SDK::UObject* bestExclusive = nullptr;
                if (g_getParentFunc) {
                    const uint32_t catBit = 1u << static_cast<uint32_t>(s.cat);
                    SDK::UObject* p = GetWidgetParent(s.obj);
                    for (int d = 0; d < 10 && p; ++d) {
                        if (isStopPanel(p)) break;
                        SDK::UObject* grandParent = GetWidgetParent(p);
                        if (!grandParent) break;
                        const auto it = panelCatMask.find(reinterpret_cast<uintptr_t>(p));
                        if (it != panelCatMask.end() && it->second == catBit) {
                            bestExclusive = p;
                        }
                        p = grandParent;
                    }
                }

                const bool activeNow = (s.flagBit & hf) != 0;
                auto registerTarget = [&](SDK::UObject* targetObj) {
                    if (!targetObj) return;
                    if (activeNow) {
                        RecordAndHideGranular(targetObj, s.flagBit, g_cachedBattleStatusHides, g_battleStatusSavedVis, false, true);
                    }
                    else {
                        const auto tKey = reinterpret_cast<uintptr_t>(targetObj);
                        auto& entry = g_cachedBattleStatusHides[tKey];
                        if (entry.ref.ptr != targetObj || entry.ref.index != targetObj->Index) {
                            entry.ref = MakeCachedObjRef(targetObj);
                            entry.currentlyHidden = false;
                        }
                        entry.flagBit |= s.flagBit;
                        entry.useOpacity = false;
                        entry.useVisibility = true;
                    }
                    };

                if (bestExclusive) {
                    registerTarget(bestExclusive);
                }
                registerTarget(s.obj);
            }
        }
    }

    if (needCharNameWork && !hideAll) {
        ReconcileCachedCharNamesFast(hf, true);
    }

    if ((hf & HF_PostMatchMask) != 0 && !hideAll) {
        EnforcePostMatchWidgetsImmediate(hf);
    }

    if (muteCharSelectAudio) {
        SyncCachedCharSelectAudioFast(IsCharSelectScreenActive(), GetTickCount64(), true);
    }

    if (forceReunloadAudio) {
        g_gameMsgAudioNeedsReunload = false;
        g_lastGameMsgAudioReunloadTick = GetTickCount64();
    }

    // Only mark flags that were actually discovered; HideAll early-continues past per-feature discovery
    if (hideAll) {
        g_lastDiscoveredFlags |= (HF_HideAll | HF_ReplayInfo |
            (muteGameMsgAudio ? HF_MuteGameMessageAudio : HF_None) |
            (muteCharSelectAudio ? HF_CharSelectMuteAnnouncer : HF_None));
    }
    else {
        g_lastDiscoveredFlags = (g_lastDiscoveredFlags & ~HF_HideAll) | hf;
    }
    g_discoveryNeeded.store(false, std::memory_order_release);
    g_lastFullScanTick = GetTickCount64();
}

static void ApplyStateChangeOnGameThread(ULONGLONG now) {
    if (!g_gobjects || !g_widgetClass || !oProcessEvent) return;

    const uint64_t hf = g_hideFlagsFast.load(std::memory_order_relaxed);

    // If HideAll was just disabled, clear HF_HideAll from discovered flags so individual options are re-discovered
    if ((hf & HF_HideAll) == 0 && (g_lastDiscoveredFlags & HF_HideAll) != 0) {
        g_lastDiscoveredFlags &= ~HF_HideAll;
    }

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
        ScheduleDelayedSweep(g_lastFullScanTick + kMinFullScanIntervalMs);
        return;
    }

    RunFullDiscoverySweepOnGameThread(hf);
}

static thread_local bool t_inHudHook = false;

static bool OnHudDisablerProcessEventBody(SDK::UObject* obj, SDK::UFunction* fn, void* params, ProcessEventFn origPE) {
    if (!g_nameIdsInitialized) {
        EnsureCachedNameIds();
    }

    const uint64_t hf = g_hideFlagsFast.load(std::memory_order_relaxed);

    // 0a. Drop cached widget pointers before UMG teardown / GC on screen transitions
    const bool isDestruct = (fn != nullptr) && IsDestructFunc(fn);
    if (isDestruct && obj && obj->Class && !obj->IsDefaultObject()) {
        const auto key = reinterpret_cast<uintptr_t>(obj);
        const uint8_t scTag = ClassifyScreenClass(obj);
        if (scTag == SC_HudPlayer || scTag == SC_HudRoot) {
            ClearBattleGranularCache();
        }
        else if (scTag == SC_Practice || scTag == SC_PracticeInfoL || scTag == SC_PracticeInfoR) {
            ClearBattleStatusCache();
        }
        else if (scTag == SC_Makuai) {
            ClearMakuaiCache();
        }
        else if (scTag == SC_CharSelect) {
            if (g_activeCharSelectRef.ptr == obj || !g_activeCharSelectRef.IsSet()) {
                g_activeCharSelectRef.Clear();
                ClearCharSelectCache();
                SyncCachedCharSelectAudioFast(false, GetTickCount64(), true);
            }
        }
        else if (scTag == SC_CharSelectSlotCus) {
            ClearCharSelectPresetCache();
        }
        else if (scTag == SC_ResultCapture) {
            const auto capIt = g_cachedResultCaptures.find(key);
            if (capIt != g_cachedResultCaptures.end()) {
                RestoreResultCapturePatch(capIt->second, true);
                g_cachedResultCaptures.erase(capIt);
            }
            for (auto it = g_cachedPostMatchRoots.begin(); it != g_cachedPostMatchRoots.end(); ) {
                if (!IsCachedRefLive(it->second)) it = g_cachedPostMatchRoots.erase(it);
                else ++it;
            }
            if (g_cachedPostMatchRoots.empty()) {
                ClearPostMatchCache();
            }
            else {
                g_discoveryNeeded.store(true, std::memory_order_release);
            }
        }
        else if (scTag == SC_PostMatch) {
            g_cachedPostMatchRoots.erase(key);
            g_cachedPostMatchHides.erase(key);
            g_postMatchSavedVis.erase(key);
            for (auto it = g_cachedPostMatchRoots.begin(); it != g_cachedPostMatchRoots.end(); ) {
                if (!IsCachedRefLive(it->second)) it = g_cachedPostMatchRoots.erase(it);
                else ++it;
            }
            if (g_cachedPostMatchRoots.empty()) {
                ClearPostMatchCache();
            }
            else {
                g_discoveryNeeded.store(true, std::memory_order_release);
            }
        }
        else if (scTag == SC_PostMatchName) {
            g_cachedPostMatchHides.erase(key);
            g_postMatchSavedVis.erase(key);
        }
        else if (g_cachedPostMatchHides.find(key) != g_cachedPostMatchHides.end()) {
            g_cachedPostMatchHides.erase(key);
            g_postMatchSavedVis.erase(key);
        }
        if (scTag == SC_HudRoot || scTag == SC_ReplayInfo || scTag == SC_GuideButton || scTag == SC_GameMessage) {
            g_cachedGeneralHides.erase(key);
            g_generalSavedVis.erase(key);
            g_discoveryNeeded.store(true, std::memory_order_release);
        }
        if ((hf & HF_MuteGameMessageAudio) != 0 &&
            (scTag == SC_HudPlayer || scTag == SC_HudRoot || scTag == SC_ReplayInfo || scTag == SC_GameMessage)) {
            g_gameMsgAudioNeedsReunload = true;
        }
    }

    // Fast idle early-out when mod is disabled and no pending work remains
    if (hf == HF_None &&
        !g_applyRequested.load(std::memory_order_acquire) &&
        !g_fastToggleDirty.load(std::memory_order_acquire) &&
        !g_urgentHideSweep.load(std::memory_order_acquire) &&
        g_pendingAudioSyncTick == 0 &&
        g_pendingCharSelectAudioSyncTick == 0) {
        return false;
    }

    // 0b. Intercept Replay Info / Game Message animations & events + SetVisibility/SetRenderOpacity on hidden widgets (zero flicker)
    if (!isDestruct && hf != HF_None && obj && fn && obj->Class && !obj->IsDefaultObject()) {
        // Mute Battle Message / Character Select announcer narration when enabled
        const uint8_t blockedAkKind = MatchBlockedAudioCall(
            fn,
            params,
            (hf & HF_MuteGameMessageAudio) != 0,
            (hf & HF_CharSelectMuteAnnouncer) != 0 && IsCharSelectScreenActive()
        );
        if (blockedAkKind != AKP_None) {
            return true;
        }

        const bool isVisOrOp = (fn == g_setVisibilityFunc || fn == g_setRenderOpacityFunc);
        const bool isSetTex = IsSetTextureFunc(fn);
        const bool isConstruct = IsConstructFunc(fn);
        const bool isTick = IsTickFunc(fn);

        uint8_t cachedObjScTag = SC_Other;
        bool hasObjScTag = false;
        auto getObjScTag = [&]() -> uint8_t {
            if (!hasObjScTag) {
                cachedObjScTag = ClassifyScreenClass(obj);
                hasObjScTag = true;
            }
            return cachedObjScTag;
            };

        const bool postMatchActive =
            !g_cachedPostMatchRoots.empty() || !g_cachedPostMatchHides.empty() || !g_cachedResultCaptures.empty();

        // Zero-frame intercept of In-Battle Status events (WBP_UI_Practice_S2) and PlayAnimation calls (WBP_UI_Practice_Info_L/R_S2)
        if ((hf & HF_BattleStatusMask) != 0 && !isConstruct && !isTick && params && IsLikelyValidPtr(params)) {
            const uint8_t bsScTag = getObjScTag();
            if (bsScTag == SC_Practice && !IsArchetypeOrCDOFast(obj)) {
                int32_t side = -1;
                std::memcpy(&side, params, sizeof(int32_t));
                const uint64_t matchedStatusFlag = ClassifyPracticeStatusEventFlag(fn, side);
                if (matchedStatusFlag != HF_None && (matchedStatusFlag & hf) != 0) {
                    return true;
                }
            }
            else if ((bsScTag == SC_PracticeInfoL || bsScTag == SC_PracticeInfoR) &&
                g_playAnimationFunc && fn == g_playAnimationFunc && !IsArchetypeOrCDOFast(obj)) {
                void* rawAnimPtr = nullptr;
                if (SafeReadPtrSEH(params, &rawAnimPtr)) {
                    auto* animObj = reinterpret_cast<SDK::UObject*>(rawAnimPtr);
                    if (IsLiveUObjectFast(animObj)) {
                        const uint64_t matchedAnimFlag = ClassifyPracticeStatusAnimFlag(animObj, bsScTag == SC_PracticeInfoL);
                        if (matchedAnimFlag != HF_None && (matchedAnimFlag & hf) != 0) {
                            void* nullPlayer = nullptr;
                            std::memcpy(reinterpret_cast<uint8_t*>(params) + 0x20, &nullPlayer, sizeof(void*));
                            return true;
                        }
                    }
                }
            }
        }

        // Zero-frame intercept of material parameter writes on any cached Post-Match ResultCapture MID
        if ((hf & HF_PostMatchBg) != 0 && !g_cachedResultCaptures.empty() &&
            (fn == g_setScalarParamFunc || fn == g_setVectorParamFunc || fn == g_setTexParamFunc)) {
            if (TryInterceptResultCaptureMidParam(obj, fn, params, origPE)) {
                return true;
            }
        }

        // Re-patch ResultCapture immediately on SetTexture, Tick, or any animation/Blueprint event (zero-frame desaturation prevention)
        if ((hf & HF_PostMatchBg) != 0 && (isSetTex || !isConstruct) && getObjScTag() == SC_ResultCapture && !IsArchetypeOrCDOFast(obj)) {
            CachedResultCaptureState& st = EnsureResultCaptureEntryPopulated(obj);
            origPE(obj, fn, params);
            if (IsCachedRefLive(st.captureRef)) {
                ApplyResultCapturePatch(st);
            }
            return true;
        }

        // Opacity-only hiding on WBP_UI_Result_New_Name so UMG animations/visibility stay intact without flashing
        if (postMatchActive && (hf & HF_PostMatchWinnerName) != 0 && getObjScTag() == SC_PostMatchName && !IsArchetypeOrCDOFast(obj)) {
            RecordAndHideGranular(obj, HF_PostMatchWinnerName, g_cachedPostMatchHides, g_postMatchSavedVis, true, false);
            if (fn == g_setVisibilityFunc) {
                return false;
            }
            if (fn == g_setRenderOpacityFunc && params && IsLikelyValidPtr(params)) {
                const float reqOp = *reinterpret_cast<const float*>(params);
                if (reqOp > 0.0f) {
                    SetOpacityParams zero{ 0.0f };
                    origPE(obj, fn, &zero);
                    return true;
                }
                return false;
            }
            origPE(obj, fn, params);
            SetWidgetOpacity(obj, 0.0f);
            return true;
        }

        // Re-enforce hidden Post-Match flares/backdrop/winner name/Fight Money/Fight Pass immediately on any Post-Match event or Tick
        if (postMatchActive && (hf & HF_PostMatchMask) != 0 && !isConstruct && getObjScTag() == SC_PostMatch && !IsArchetypeOrCDOFast(obj)) {
            if (isTick) {
                if ((hf & HF_PostMatchBg) != 0 && !g_cachedResultCaptures.empty()) {
                    SyncResultCaptureStatesFast(true, true);
                }
            }
            else {
                const auto pmRootKey = reinterpret_cast<uintptr_t>(obj);
                const bool isNewRoot = (g_cachedPostMatchRoots.find(pmRootKey) == g_cachedPostMatchRoots.end());
                g_cachedPostMatchRoots[pmRootKey] = MakeCachedObjRef(obj);
                EnforcePostMatchWidgetsImmediate(hf);
                const ULONGLONG evNow = GetTickCount64();
                if ((isNewRoot || g_discoveryNeeded.load(std::memory_order_acquire)) &&
                    (g_lastPostMatchEventScanTick == 0 || (evNow - g_lastPostMatchEventScanTick) >= 500)) {
                    g_lastPostMatchEventScanTick = evNow;
                    g_urgentHideSweep.store(true, std::memory_order_release);
                }
            }
        }

        if ((hf & HF_ReplayInfo) != 0 && getObjScTag() == SC_ReplayInfo) {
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
                    SetVisParams collapsed{ SDK::ESlateVisibility::Collapsed };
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

        // Opacity-only hiding on WBP_UI_GameMessage_* so animations keep ticking normally while invisible
        // (avoids queued game messages bursting all at once when the option is unchecked)
        if ((hf & HF_GameMessages) != 0 && getObjScTag() == SC_GameMessage && !IsArchetypeOrCDOFast(obj)) {
            if ((hf & HF_MuteGameMessageAudio) != 0) {
                const ULONGLONG gmNow = GetTickCount64();
                if (g_lastGameMsgAudioReunloadTick == 0 || (gmNow - g_lastGameMsgAudioReunloadTick) >= 500) {
                    ScheduleGameMsgAudioReunload(gmNow, 0);
                }
            }
            if (fn == g_setVisibilityFunc) {
                RecordAndHideGeneral(obj, HF_GameMessages, false, true);
                return false;
            }
            if (fn == g_setRenderOpacityFunc && params && IsLikelyValidPtr(params)) {
                const auto key = reinterpret_cast<uintptr_t>(obj);
                auto& entry = g_cachedGeneralHides[key];
                entry.ref = MakeCachedObjRef(obj);
                entry.flagBit |= HF_GameMessages;
                entry.isReplayInfo = false;
                entry.currentlyHidden = true;
                entry.useOpacity = true;
                entry.useVisibility = ((entry.flagBit & ~HF_GameMessages) != 0);

                const float reqOp = *reinterpret_cast<const float*>(params);
                if (reqOp > 0.0f) {
                    SetOpacityParams zero{ 0.0f };
                    origPE(obj, fn, &zero);
                    return true;
                }
                return false;
            }
            if (!isConstruct && !isTick) {
                origPE(obj, fn, params);
                RecordAndHideGeneral(obj, HF_GameMessages, false, true);
                return true;
            }
        }

        if (isVisOrOp && params && IsLikelyValidPtr(params)) {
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
                    uint64_t cnFlag = HF_None;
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
                        SetVisParams hiddenVis{ SDK::ESlateVisibility::Hidden };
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
                        SetOpacityParams zero{ 0.0f };
                        origPE(obj, fn, &zero);
                        return true;
                    }
                }
            }

            std::unordered_map<uintptr_t, SDK::ESlateVisibility>* targetSavedMap = nullptr;
            bool shouldBlock = false;
            bool touchOpacity = true;
            bool touchVisibility = true;

            auto checkCache = [&](std::unordered_map<uintptr_t, CachedHideEntry>& cache,
                std::unordered_map<uintptr_t, SDK::ESlateVisibility>& saved) -> bool {
                    const auto it = cache.find(key);
                    if (it != cache.end() && it->second.ref.index == obj->Index && (it->second.flagBit & hf) != 0) {
                        it->second.currentlyHidden = true;
                        targetSavedMap = &saved;
                        touchOpacity = it->second.useOpacity;
                        touchVisibility = it->second.useVisibility;
                        return true;
                    }
                    return false;
                };

            if (checkCache(g_cachedGranularHides, g_granularSavedVis) ||
                checkCache(g_cachedBattleStatusHides, g_battleStatusSavedVis) ||
                checkCache(g_cachedMakuaiHides, g_makuaiSavedVis) ||
                checkCache(g_cachedPostMatchHides, g_postMatchSavedVis) ||
                checkCache(g_cachedGeneralHides, g_generalSavedVis) ||
                checkCache(g_cachedCharSelectHides, g_charSelectSavedVis)) {
                shouldBlock = true;
            }

            if (!shouldBlock && fn == g_setVisibilityFunc && (hf & HF_BattleStatusMask) != 0) {
                const SDK::ESlateVisibility reqVis = *reinterpret_cast<const SDK::ESlateVisibility*>(params);
                if (!IsVisHiddenOrCollapsed(reqVis)) {
                    const uint8_t tag = LookupWidgetNameTag(GetFNameCompIdx(obj->Name));
                    if (tag >= WT_StatusCombo && tag <= WT_StatusTornado && !IsArchetypeOrCDOFast(obj)) {
                        const int side = FindPracticeInfoSideFast(obj);
                        const uint64_t matchedFlag = ClassifyBattleStatusTagFlag(tag, side, obj);
                        if (matchedFlag != HF_None && (matchedFlag & hf) != 0) {
                            targetSavedMap = &g_battleStatusSavedVis;
                            auto& entry = g_cachedBattleStatusHides[key];
                            entry.ref = MakeCachedObjRef(obj);
                            entry.flagBit |= matchedFlag;
                            entry.currentlyHidden = true;
                            entry.useOpacity = false;
                            entry.useVisibility = true;
                            shouldBlock = true;
                            touchOpacity = false;
                            touchVisibility = true;
                        }
                    }
                }
            }

            if (!shouldBlock && fn == g_setVisibilityFunc && (hf & HF_CharSelectMask) != 0) {
                const SDK::ESlateVisibility reqVis = *reinterpret_cast<const SDK::ESlateVisibility*>(params);
                if (!IsVisHiddenOrCollapsed(reqVis)) {
                    const uint8_t tag = LookupWidgetNameTag(GetFNameCompIdx(obj->Name));
                    if (tag >= WT_CSInfoL && tag <= WT_CSPresetR && !IsArchetypeOrCDOFast(obj)) {
                        const uint8_t csAncestor = FindCharSelectAncestorTagFast(obj);
                        const uint64_t matchedFlag = ClassifyCharSelectTagFlag(tag, csAncestor);
                        if (matchedFlag != HF_None && (matchedFlag & hf) != 0) {
                            targetSavedMap = &g_charSelectSavedVis;
                            auto& entry = g_cachedCharSelectHides[key];
                            entry.ref = MakeCachedObjRef(obj);
                            entry.flagBit |= matchedFlag;
                            entry.currentlyHidden = true;
                            entry.useOpacity = false;
                            entry.useVisibility = true;
                            shouldBlock = true;
                            touchOpacity = false;
                            touchVisibility = true;
                        }
                    }
                }
            }

            if (!shouldBlock && (hf & HF_PostMatchMask) != 0 && !IsArchetypeOrCDOFast(obj)) {
                const uint8_t pmScTag = getObjScTag();
                if (pmScTag == SC_PostMatchName || FindPostMatchAncestorFast(obj) != nullptr) {
                    bool triggersPostMatchClassify = false;
                    if (fn == g_setVisibilityFunc) {
                        const SDK::ESlateVisibility reqVis = *reinterpret_cast<const SDK::ESlateVisibility*>(params);
                        triggersPostMatchClassify = !IsVisHiddenOrCollapsed(reqVis);
                    }
                    else if (fn == g_setRenderOpacityFunc) {
                        const float reqOp = *reinterpret_cast<const float*>(params);
                        triggersPostMatchClassify = (reqOp > 0.0f);
                    }

                    if (triggersPostMatchClassify) {
                        const uint8_t tag = LookupWidgetNameTag(GetFNameCompIdx(obj->Name));
                        const bool isImg = IsImageFast(obj);
                        const uint64_t matchedFlag = ClassifyPostMatchWidgetFlag(obj, tag, pmScTag, isImg);
                        if (matchedFlag != HF_None && (matchedFlag & hf) != 0) {
                            const bool isOpacityOnly = (matchedFlag == HF_PostMatchWinnerName ||
                                matchedFlag == HF_PostMatchFightMoney ||
                                matchedFlag == HF_PostMatchFightPass);
                            targetSavedMap = &g_postMatchSavedVis;
                            auto& entry = g_cachedPostMatchHides[key];
                            entry.ref = MakeCachedObjRef(obj);
                            entry.flagBit |= matchedFlag;
                            entry.currentlyHidden = true;
                            entry.useOpacity = isOpacityOnly;
                            entry.useVisibility = !isOpacityOnly;
                            touchOpacity = entry.useOpacity;
                            touchVisibility = entry.useVisibility;
                            shouldBlock = true;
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
                            uint64_t matchedFlag = ClassifyWidgetTagFlag(tag, inBattle, inPlayerHud, inMakuai, obj);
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
                if (fn == g_setVisibilityFunc && touchVisibility) {
                    const SDK::ESlateVisibility reqVis = *reinterpret_cast<const SDK::ESlateVisibility*>(params);
                    if (!IsVisHiddenOrCollapsed(reqVis)) {
                        (*targetSavedMap)[key] = reqVis;
                        if (touchOpacity) {
                            SetWidgetOpacity(obj, 0.0f);
                        }
                        SetVisParams hiddenVis{ SDK::ESlateVisibility::Hidden };
                        origPE(obj, fn, &hiddenVis);
                        return true;
                    }
                    else {
                        targetSavedMap->erase(key);
                    }
                }
                else if (fn == g_setRenderOpacityFunc && touchOpacity) {
                    const float reqOp = *reinterpret_cast<const float*>(params);
                    if (reqOp > 0.0f) {
                        SetOpacityParams zero{ 0.0f };
                        origPE(obj, fn, &zero);
                        return true;
                    }
                }
            }
        }
    }

    const ULONGLONG now = GetTickCount64();

    // 0c. Detect Tranquility Hide Player Names flag changes (throttled to 50 ms)
    if (((hf & (HF_CharNameL | HF_CharNameR)) != 0 || !g_charNameSideActive.empty()) &&
        (g_lastTranqFlagCheckTick == 0 || (now - g_lastTranqFlagCheckTick >= 50))) {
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
            (fn && ObjNameStartsWith(fn, "OnAnimation"));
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
            if ((hf & HF_HideAll) == 0 && (g_lastDiscoveredFlags & HF_HideAll) != 0) {
                g_lastDiscoveredFlags &= ~HF_HideAll;
            }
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
            if ((hf & HF_MuteGameMessageAudio) != 0) {
                g_gameMsgAudioNeedsReunload = true;
            }
            RunFullDiscoverySweepOnGameThread(hf);
            g_lastSweepTick = now;
        }
    }

    // 2b. Coalesced Game Message & Character Select audio unload/load sync (runs even when hf == HF_None so restore is never skipped)
    if (g_pendingAudioSyncTick != 0 && now >= g_pendingAudioSyncTick && !isSequenceCallback()) {
        g_pendingAudioSyncTick = 0;
        SyncCachedGameMsgAudioFast((hf & HF_MuteGameMessageAudio) != 0, now, g_gameMsgAudioNeedsReunload, g_gameMsgAudioNeedsReunload);
    }
    if (g_pendingCharSelectAudioSyncTick != 0 && now >= g_pendingCharSelectAudioSyncTick && !isSequenceCallback()) {
        g_pendingCharSelectAudioSyncTick = 0;
        SyncCachedCharSelectAudioFast((hf & HF_CharSelectMuteAnnouncer) != 0 && IsCharSelectScreenActive(), now, false);
    }

    // 3. O(1) cached-pointer anti-flicker guard (check 50 ms throttle BEFORE calling isSequenceCallback())
    if (!isDestruct && hf != HF_None && (now - g_lastFastGuardTick >= 50) && !isSequenceCallback()) {
        EnforceCachedHidesFast(now);
    }

    // 4. Low-frequency fallback sweep + self-healing runtime refs
    if ((now - g_lastSweepTick >= kFallbackSweepIntervalMs) && !isSequenceCallback()) {
        g_lastSweepTick = now;
        if (HasMissingRuntimeRefs() &&
            g_runtimeRefRetryCount < kMaxRuntimeRefRetries &&
            (g_lastRuntimeRefRetryTick == 0 || (now - g_lastRuntimeRefRetryTick) >= kFullFallbackSweepIntervalMs)) {
            g_lastRuntimeRefRetryTick = now;
            ++g_runtimeRefRetryCount;
            const bool hadAk = (g_akAudioEventClass != nullptr);
            const bool hadRes = (g_resultNewClass != nullptr);
            const bool hadRet = (g_retainerBoxClass != nullptr);
            const bool hadMak = (g_makuaiClass != nullptr);
            const bool hadPrac = (g_practiceClass != nullptr);
            const bool hadMs2D = (g_ms2DTransformSectionClass != nullptr);
            const bool hadMsMargin = (g_msMarginSectionClass != nullptr);
            RefreshMissingRuntimeRefs();
            if ((!hadAk && g_akAudioEventClass) || (!hadRes && g_resultNewClass) ||
                (!hadRet && g_retainerBoxClass) || (!hadMak && g_makuaiClass) ||
                (!hadPrac && g_practiceClass) ||
                (!hadMs2D && g_ms2DTransformSectionClass) ||
                (!hadMsMargin && g_msMarginSectionClass)) {
                std::memset(g_classInfoCache, 0, sizeof(g_classInfoCache));
            }
            if (!g_nameIdsInitialized) EnsureCachedNameIds();
        }
        if (hf != HF_None && (now - g_lastFullScanTick) >= kFullFallbackSweepIntervalMs &&
            (g_discoveryNeeded.load(std::memory_order_acquire) || (g_gobjects && g_gobjects->Num() != g_lastScannedGObjectsNum))) {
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
                if (HasMissingRuntimeRefs() && g_runtimeRefRetryCount < kMaxRuntimeRefRetries) {
                    const bool hadAk = (g_akAudioEventClass != nullptr);
                    const bool hadPrac = (g_practiceClass != nullptr);
                    RefreshMissingRuntimeRefs();
                    g_lastRuntimeRefRetryTick = now;
                    ++g_runtimeRefRetryCount;
                    if ((!hadAk && g_akAudioEventClass) || (!hadPrac && g_practiceClass)) {
                        std::memset(g_classInfoCache, 0, sizeof(g_classInfoCache));
                    }
                    if (!g_nameIdsInitialized) EnsureCachedNameIds();
                }
                g_discoveryNeeded.store(true, std::memory_order_release);
                if (scTag == SC_GameMessage && (hf & HF_GameMessages) != 0 && !IsArchetypeOrCDOFast(obj)) {
                    RecordAndHideGeneral(obj, HF_GameMessages, false, true);
                }
                if ((hf & HF_MuteGameMessageAudio) != 0) {
                    ScheduleGameMsgAudioReunload(now, 0);
                }
                if (hf != HF_None) {
                    g_urgentHideSweep.store(true, std::memory_order_release);
                    ScheduleDelayedSweep(now + 120);
                }
            }
            else if (scTag == SC_Practice || scTag == SC_PracticeInfoL || scTag == SC_PracticeInfoR) {
                g_discoveryNeeded.store(true, std::memory_order_release);
                if ((hf & HF_BattleStatusMask) != 0 || (hf & HF_HideAll) != 0) {
                    g_urgentHideSweep.store(true, std::memory_order_release);
                    ScheduleDelayedSweep(now + 120);
                }
            }
            else if (scTag == SC_Makuai) {
                if (HasMissingRuntimeRefs() && g_runtimeRefRetryCount < kMaxRuntimeRefRetries) {
                    const bool hadMak = (g_makuaiClass != nullptr);
                    const bool hadAk = (g_akAudioEventClass != nullptr);
                    RefreshMissingRuntimeRefs();
                    g_lastRuntimeRefRetryTick = now;
                    ++g_runtimeRefRetryCount;
                    if ((!hadMak && g_makuaiClass) || (!hadAk && g_akAudioEventClass)) {
                        std::memset(g_classInfoCache, 0, sizeof(g_classInfoCache));
                    }
                }
                ClearBattleGranularCache();
                ClearBattleStatusCache();
                g_discoveryNeeded.store(true, std::memory_order_release);
                if ((hf & HF_MuteGameMessageAudio) != 0) {
                    ScheduleGameMsgAudioReunload(now, 0);
                }
                if ((hf & HF_MakuaiGranularMask) != 0 || (hf & HF_HideAll) != 0 || (hf & HF_MuteGameMessageAudio) != 0) {
                    g_urgentHideSweep.store(true, std::memory_order_release);
                    ScheduleDelayedSweep(now + 200);
                }
            }
            else if (scTag == SC_CharSelect || scTag == SC_CharSelectSlotCus) {
                if (scTag == SC_CharSelect) {
                    g_activeCharSelectRef = MakeCachedObjRef(obj);
                }
                g_discoveryNeeded.store(true, std::memory_order_release);
                if ((hf & HF_CharSelectMask) != 0 || (hf & HF_CharSelectMuteAnnouncer) != 0 || (hf & HF_HideAll) != 0) {
                    g_urgentHideSweep.store(true, std::memory_order_release);
                    ScheduleDelayedSweep(now + 150);
                }
            }
            else if (scTag == SC_PostMatch || scTag == SC_PostMatchName || scTag == SC_ResultCapture) {
                if (HasMissingRuntimeRefs() && g_runtimeRefRetryCount < kMaxRuntimeRefRetries) {
                    const bool hadRes = (g_resultNewClass != nullptr);
                    const bool hadRet = (g_retainerBoxClass != nullptr);
                    RefreshMissingRuntimeRefs();
                    g_lastRuntimeRefRetryTick = now;
                    ++g_runtimeRefRetryCount;
                    if ((!hadRes && g_resultNewClass) || (!hadRet && g_retainerBoxClass)) {
                        std::memset(g_classInfoCache, 0, sizeof(g_classInfoCache));
                    }
                }
                g_discoveryNeeded.store(true, std::memory_order_release);
                if ((hf & HF_PostMatchMask) != 0 || (hf & HF_HideAll) != 0) {
                    if (scTag == SC_ResultCapture && (hf & HF_PostMatchBg) != 0 && !IsArchetypeOrCDOFast(obj)) {
                        origPE(obj, fn, params);
                        CachedResultCaptureState& st = EnsureResultCaptureEntryPopulated(obj);
                        if (IsCachedRefLive(st.captureRef)) {
                            ApplyResultCapturePatch(st);
                        }
                        g_urgentHideSweep.store(true, std::memory_order_release);
                        ScheduleDelayedSweep(now + 50);
                        return true;
                    }
                    else if (scTag == SC_PostMatchName && (hf & HF_PostMatchWinnerName) != 0 && !IsArchetypeOrCDOFast(obj)) {
                        RecordAndHideGranular(obj, HF_PostMatchWinnerName, g_cachedPostMatchHides, g_postMatchSavedVis, true, false);
                    }
                    else if (scTag == SC_PostMatch && !IsArchetypeOrCDOFast(obj)) {
                        g_cachedPostMatchRoots[reinterpret_cast<uintptr_t>(obj)] = MakeCachedObjRef(obj);
                    }
                    g_urgentHideSweep.store(true, std::memory_order_release);
                    ScheduleDelayedSweep(now + 50);
                }
            }
            else if ((hf & (HF_PostMatchFightMoney | HF_PostMatchFightPass)) != 0 && !IsArchetypeOrCDOFast(obj) &&
                FindPostMatchAncestorFast(obj) != nullptr) {
                const uint8_t pmTag = LookupWidgetNameTag(GetFNameCompIdx(obj->Name));
                const bool isImg = IsImageFast(obj);
                const uint64_t matchedFlag = ClassifyPostMatchWidgetFlag(obj, pmTag, scTag, isImg);
                if ((matchedFlag == HF_PostMatchFightMoney || matchedFlag == HF_PostMatchFightPass) &&
                    (matchedFlag & hf) != 0) {
                    RecordAndHideGranular(obj, matchedFlag, g_cachedPostMatchHides, g_postMatchSavedVis, true, false);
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

static bool OnHudDisablerProcessEventSEH(SDK::UObject* obj, SDK::UFunction* fn, void* params, ProcessEventFn origPE) {
    __try {
        return OnHudDisablerProcessEventBody(obj, fn, params, origPE);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        g_discoveryNeeded.store(true, std::memory_order_release);
        return false;
    }
}

static bool __fastcall OnHudDisablerProcessEvent(SDK::UObject* obj, SDK::UFunction* fn, void* params, ProcessEventFn origPE) {
    if (t_inHudHook) return false;

    const DWORD curTid = GetCurrentThreadId();
    const DWORD gameTid = g_gameThreadId.load(std::memory_order_acquire);
    if (gameTid != 0 && curTid != gameTid) {
        bool expectedSeen = false;
        if (!g_peGameThreadSeen.load(std::memory_order_acquire) &&
            g_widgetClass && IsLiveUObjectFast(obj) && obj->IsA(g_widgetClass) &&
            g_peGameThreadSeen.compare_exchange_strong(expectedSeen, true, std::memory_order_acq_rel)) {
            g_gameThreadId.store(curTid, std::memory_order_release);
        }
        else {
            return false;
        }
    }
    else if (!g_peGameThreadSeen.load(std::memory_order_acquire)) {
        if (gameTid == 0) {
            bool expectedSeen = false;
            if (g_widgetClass && IsLiveUObjectFast(obj) && obj->IsA(g_widgetClass) &&
                g_peGameThreadSeen.compare_exchange_strong(expectedSeen, true, std::memory_order_acq_rel)) {
                g_gameThreadId.store(curTid, std::memory_order_release);
            }
            else {
                return false;
            }
        }
        else {
            g_peGameThreadSeen.store(true, std::memory_order_release);
        }
    }

    t_inHudHook = true;
    const bool handled = OnHudDisablerProcessEventSEH(obj, fn, params, origPE);
    t_inHudHook = false;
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
        if (!g_peGameThreadSeen.load(std::memory_order_relaxed)) {
            TriggerProcessEventRecoveryAsync();
        }
        if (newState) {
            g_discoveryNeeded.store(true, std::memory_order_release);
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
    UINT capacity = 0;
    std::vector<UINT> freeIndices;
    std::vector<uint8_t> allocated;

    void Create(ID3D12Device* device, ID3D12DescriptorHeap* srvHeap, UINT cap) {
        heap = srvHeap;
        cpuStart = heap->GetCPUDescriptorHandleForHeapStart();
        gpuStart = heap->GetGPUDescriptorHandleForHeapStart();
        incSize = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        capacity = cap;
        freeIndices.clear();
        freeIndices.reserve(cap);
        allocated.assign(cap, 0);
        for (UINT i = cap; i > 0; --i) freeIndices.push_back(i - 1);
    }

    void Alloc(D3D12_CPU_DESCRIPTOR_HANDLE* outCpu, D3D12_GPU_DESCRIPTOR_HANDLE* outGpu) {
        if (!outCpu || !outGpu) return;
        if (freeIndices.empty()) {
            outCpu->ptr = 0;
            outGpu->ptr = 0;
            return;
        }
        const UINT idx = freeIndices.back();
        freeIndices.pop_back();
        if (idx < allocated.size()) allocated[idx] = 1;
        outCpu->ptr = cpuStart.ptr + static_cast<SIZE_T>(idx) * incSize;
        outGpu->ptr = gpuStart.ptr + static_cast<UINT64>(idx) * incSize;
    }

    void Free(D3D12_CPU_DESCRIPTOR_HANDLE cpu) {
        if (incSize == 0 || capacity == 0 || cpu.ptr < cpuStart.ptr) return;
        const SIZE_T diff = cpu.ptr - cpuStart.ptr;
        if ((diff % incSize) != 0) return;
        const SIZE_T idx = diff / incSize;
        if (idx >= capacity || !allocated[idx]) return;
        allocated[idx] = 0;
        freeIndices.push_back(static_cast<UINT>(idx));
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

// Lock order invariant: always acquire g_dxMutex BEFORE g_imguiMutex if both are needed.
static std::recursive_mutex g_dxMutex;
static std::recursive_mutex g_imguiMutex;
static std::atomic<ID3D12Device*> g_device{ nullptr };
static std::atomic<ID3D12CommandQueue*> g_commandQueue{ nullptr };
static IDXGISwapChain* g_swapChain = nullptr;
static DXGI_FORMAT g_rtvFormat = DXGI_FORMAT_UNKNOWN;
static UINT g_numFramesInFlight = 0;
static ID3D12DescriptorHeap* g_rtvHeap = nullptr;
static ID3D12DescriptorHeap* g_srvHeap = nullptr;
static ID3D12GraphicsCommandList* g_cmdList = nullptr;
static ID3D12Fence* g_fence = nullptr;
static HANDLE g_fenceEvent = nullptr;
static UINT64 g_fenceValue = 0;
static SrvHeapAllocator g_srvAllocator;
static std::vector<FrameContext> g_frames;
static HWND g_hwnd = nullptr;
static bool g_recreateTargets = false;
static bool g_reinitImGui = false;
static int g_imguiInitTries = 0;
static std::string g_pendingShellUrl;

static void WaitForGpuIdle() {
    ID3D12CommandQueue* queue = g_commandQueue.load(std::memory_order_acquire);
    if (!queue || !g_fence || !g_fenceEvent) return;
    if (g_fence->GetCompletedValue() == UINT64_MAX) return; // Device removed
    const UINT64 target = ++g_fenceValue;
    if (SUCCEEDED(queue->Signal(g_fence, target))) {
        const UINT64 completed = g_fence->GetCompletedValue();
        if (completed != UINT64_MAX && completed < target) {
            if (SUCCEEDED(g_fence->SetEventOnCompletion(target, g_fenceEvent))) {
                WaitForSingleObject(g_fenceEvent, 2000);
            }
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
    g_fenceValue = 0;
}

static void ShutdownImGuiDX12() {
    std::lock_guard<std::recursive_mutex> imguiLock(g_imguiMutex);
    if (g_imguiReady.exchange(false, std::memory_order_acq_rel)) {
        ImGui_ImplDX12_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
    }
    CleanupPartialImGuiInit();
    g_swapChain = nullptr;
    g_rtvFormat = DXGI_FORMAT_UNKNOWN;
    g_numFramesInFlight = 0;
    g_recreateTargets = false;
    g_reinitImGui = false;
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
                ReleaseRenderTargets();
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

static inline bool AnyOverlayUiOpen() {
    return g_menuOpen.load(std::memory_order_relaxed) ||
        g_firstTimeSetupOpen.load(std::memory_order_relaxed) ||
        g_updatePopupOpen.load(std::memory_order_relaxed);
}

static inline uint8_t MouseMsgButtonMask(UINT msg, WPARAM wParam, bool* outIsDown, bool* outIsUp) {
    *outIsDown = false;
    *outIsUp = false;
    switch (msg) {
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: *outIsDown = true; return 1u << 0;
    case WM_LBUTTONUP:                          *outIsUp = true; return 1u << 0;
    case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: *outIsDown = true; return 1u << 1;
    case WM_RBUTTONUP:                          *outIsUp = true; return 1u << 1;
    case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: *outIsDown = true; return 1u << 2;
    case WM_MBUTTONUP:                          *outIsUp = true; return 1u << 2;
    case WM_XBUTTONDOWN: case WM_XBUTTONDBLCLK:
        *outIsDown = true;
        return (GET_XBUTTON_WPARAM(wParam) == XBUTTON2) ? (1u << 4) : (1u << 3);
    case WM_XBUTTONUP:
        *outIsUp = true;
        return (GET_XBUTTON_WPARAM(wParam) == XBUTTON2) ? (1u << 4) : (1u << 3);
    default:
        return 0;
    }
}

static LRESULT CALLBACK hkWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    static bool s_swallowedKey[256]{};
    static uint8_t s_swallowedMouseBtn = 0;

    if (msg == WM_CLOSE || msg == WM_DESTROY) {
        g_shuttingDown.store(true, std::memory_order_release);
        FlushPendingConfigSync();
    }
    else if (msg == WM_KILLFOCUS || (msg == WM_ACTIVATEAPP && wParam == FALSE)) {
        SetRebindTarget(RebindTarget::None);
        std::memset(s_swallowedKey, 0, sizeof(s_swallowedKey));
        s_swallowedMouseBtn = 0;
    }

    const bool anyUiOpen = AnyOverlayUiOpen();
    const bool imguiReady = g_imguiReady.load(std::memory_order_acquire);

    if ((msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) && !(lParam & 0x40000000)) {
        const int target = g_rebindTarget.load(std::memory_order_relaxed);
        if (target != static_cast<int>(RebindTarget::None)) {
            if (wParam < 256) s_swallowedKey[wParam] = true;
            if (wParam == VK_ESCAPE) {
                SetRebindTarget(RebindTarget::None);
                return 0;
            }
            if (IsModifierKey(wParam)) return 0;

            const KeyBind newBind{ static_cast<int>(wParam), GetCurrentModifiers(true) };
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
                if (updated) SyncFastConfigAtomicsLocked(g_cfg);
                shouldSave = updated && g_cfg.keybindsConfigured;
            }
            if (shouldSave) SaveConfig();
            SetRebindTarget(RebindTarget::None);
            return 0;
        }

        if (!g_firstTimeSetupOpen.load(std::memory_order_relaxed) &&
            !IsModifierKey(wParam)) {
            const int pressedVk = static_cast<int>(wParam);
            const uint64_t menuPacked = g_menuBindPacked.load(std::memory_order_relaxed);
            const uint64_t togglePacked = g_toggleBindPacked.load(std::memory_order_relaxed);
            const bool allowToggleKey = g_enableToggleKeybindFast.load(std::memory_order_relaxed);

            const bool vkMatchesMenu = (pressedVk == UnpackKeyBindVk(menuPacked));
            const bool vkMatchesToggle = allowToggleKey && (pressedVk == UnpackKeyBindVk(togglePacked));

            if ((vkMatchesMenu || vkMatchesToggle) && !IsAnotherModRebinding()) {
                const uint32_t mods = GetCurrentModifiers(true);
                if (vkMatchesMenu && mods == UnpackKeyBindMods(menuPacked)) {
                    const bool nextOpen = !g_menuOpen.load(std::memory_order_relaxed);
                    g_menuOpen.store(nextOpen, std::memory_order_relaxed);
                    if (!nextOpen) SetRebindTarget(RebindTarget::None);
                    if (wParam < 256) s_swallowedKey[wParam] = true;
                    return 0;
                }
                if (vkMatchesToggle && mods == UnpackKeyBindMods(togglePacked) &&
                    g_resolverReady.load(std::memory_order_acquire)) {
                    static ULONGLONG s_lastToggleKeyTick = 0;
                    const ULONGLONG nowTick = GetTickCount64();
                    if (nowTick - s_lastToggleKeyTick >= 250) {
                        s_lastToggleKeyTick = nowTick;
                        SetModEnabledState(!g_isHidden.load(std::memory_order_relaxed));
                    }
                    if (wParam < 256) s_swallowedKey[wParam] = true;
                    return 0;
                }
            }
        }
    }

    bool isMouseDown = false;
    bool isMouseUp = false;
    const uint8_t mouseBtnMask = MouseMsgButtonMask(msg, wParam, &isMouseDown, &isMouseUp);
    const bool isMouseWheel = (msg == WM_MOUSEWHEEL || msg == WM_MOUSEHWHEEL);
    const bool matchingSwallowedUp = isMouseUp && ((s_swallowedMouseBtn & mouseBtnMask) != 0);

    bool wantCaptureMouseNow = false;
    if (imguiReady && (anyUiOpen || matchingSwallowedUp)) {
        std::lock_guard<std::recursive_mutex> lock(g_imguiMutex);
        if (g_imguiReady.load(std::memory_order_acquire)) {
            ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam);
            wantCaptureMouseNow = anyUiOpen && ImGui::GetIO().WantCaptureMouse;
        }
    }

    if (isMouseDown && wantCaptureMouseNow) {
        s_swallowedMouseBtn |= mouseBtnMask;
        return 0;
    }
    if (matchingSwallowedUp) {
        s_swallowedMouseBtn &= static_cast<uint8_t>(~mouseBtnMask);
        return 0;
    }
    if (isMouseWheel && wantCaptureMouseNow) {
        return 0;
    }

    if ((msg == WM_KEYUP || msg == WM_SYSKEYUP) && wParam < 256 && s_swallowedKey[wParam]) {
        s_swallowedKey[wParam] = false;
        return 0;
    }

    WNDPROC prev = g_origWndProc.load(std::memory_order_acquire);
    return prev ? CallWindowProcW(prev, hwnd, msg, wParam, lParam)
        : DefWindowProcW(hwnd, msg, wParam, lParam);
}

static DWORD WINAPI OpenUrlWorkerThread(LPVOID param) {
    std::string* url = static_cast<std::string*>(param);
    if (url) {
        if (IsHttpOrHttpsUrl(*url, kIsTestBuild)) {
            ShellExecuteA(nullptr, "open", url->c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        delete url;
    }
    return 0;
}

static void OpenUrlAsync(const std::string& url) {
    if (!IsHttpOrHttpsUrl(url, kIsTestBuild)) return;
    auto* copy = new (std::nothrow) std::string(url);
    if (!copy) return;
    HANDLE t = CreateThread(nullptr, 0, OpenUrlWorkerThread, copy, 0, nullptr);
    if (t) CloseHandle(t);
    else delete copy;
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

static void DrawRebindButton(
    const char* actionName,
    RebindTarget targetKind,
    int currentTarget,
    const std::string& heldMods,
    const std::string& bindStr,
    const char* suffix
) {
    if (currentTarget == static_cast<int>(targetKind)) {
        std::string prompt = std::string(actionName) + ": " + heldMods + "Press key... (ESC to cancel)";
        ImGui::Button(prompt.c_str());
    }
    else {
        std::string label = std::string(actionName) + " Shortcut: " + bindStr + " " + suffix;
        if (ImGui::Button(label.c_str())) SetRebindTarget(targetKind);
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
    const float maxX = (std::max)(0.0f, io.DisplaySize.x - 40.0f);
    const float maxY = (std::max)(0.0f, io.DisplaySize.y - 20.0f);
    if (anchor == BadgeAnchor::Custom) {
        if (customX < 0 || customY < 0) {
            customX = static_cast<int>(kMargin);
            customY = static_cast<int>(std::clamp(io.DisplaySize.y - 52.0f, kMargin, (std::max)(kMargin, maxY)));
            applyCustomPosOnce = true;
        }
        if (!draggableNow || applyCustomPosOnce) {
            const float cx = std::clamp(static_cast<float>(customX), 0.0f, maxX);
            const float cy = std::clamp(static_cast<float>(customY), 0.0f, maxY);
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

struct ChangelogSegment {
    bool isLink = false;
    std::string text;
    std::string url;
};

static std::vector<ChangelogSegment> ParseChangelogSegments(const std::string& raw) {
    std::vector<ChangelogSegment> out;
    size_t pos = 0;

    while (pos < raw.size()) {
        const size_t openBracket = raw.find('[', pos);
        if (openBracket == std::string::npos) {
            out.push_back({ false, raw.substr(pos), {} });
            break;
        }

        const size_t closeBracket = raw.find(']', openBracket + 1);
        if (closeBracket == std::string::npos) {
            out.push_back({ false, raw.substr(pos), {} });
            break;
        }

        const bool hasParen = (closeBracket + 1 < raw.size() && raw[closeBracket + 1] == '(');
        const size_t closeParen = hasParen ? raw.find(')', closeBracket + 2) : std::string::npos;

        if (!hasParen || closeParen == std::string::npos) {
            out.push_back({ false, raw.substr(pos, closeBracket - pos + 1), {} });
            pos = closeBracket + 1;
            continue;
        }

        if (openBracket > pos) {
            out.push_back({ false, raw.substr(pos, openBracket - pos), {} });
        }

        const std::string label = raw.substr(openBracket + 1, closeBracket - (openBracket + 1));
        const std::string url = raw.substr(closeBracket + 2, closeParen - (closeBracket + 2));
        if (!label.empty() && IsHttpOrHttpsUrl(url, kIsTestBuild)) {
            out.push_back({ true, label, url });
        }
        else {
            out.push_back({ false, raw.substr(openBracket, closeParen - openBracket + 1), {} });
        }

        pos = closeParen + 1;
    }

    return out;
}

static void DrawChangelogWithLinks(const std::string& rawChangelog, float wrapWidth) {
    static std::string s_cachedRawChangelog;
    static std::vector<ChangelogSegment> s_cachedSegments;
    if (rawChangelog != s_cachedRawChangelog) {
        s_cachedSegments = ParseChangelogSegments(rawChangelog);
        s_cachedRawChangelog = rawChangelog;
    }

    const float maxRight = ImGui::GetCursorPosX() + wrapWidth;
    const float leftPad = ImGui::GetStyle().WindowPadding.x;
    int idCounter = 0;

    for (const auto& seg : s_cachedSegments) {
        if (!seg.isLink) {
            const char* base = seg.text.data();
            const size_t textLen = seg.text.size();
            size_t lineStart = 0;
            while (lineStart <= textLen) {
                const size_t nl = seg.text.find('\n', lineStart);
                const bool hasNewline = (nl != std::string::npos);
                const size_t lineEnd = hasNewline ? nl : textLen;

                size_t wordStart = lineStart;
                while (wordStart < lineEnd) {
                    size_t spacePos = seg.text.find(' ', wordStart);
                    if (spacePos == std::string::npos || spacePos >= lineEnd) {
                        spacePos = lineEnd;
                    }
                    else {
                        ++spacePos; // Include trailing space
                    }

                    const char* tokBegin = base + wordStart;
                    const char* tokEnd = base + spacePos;
                    const float tokenW = ImGui::CalcTextSize(tokBegin, tokEnd).x;
                    if (ImGui::GetCursorPosX() > leftPad &&
                        ImGui::GetCursorPosX() + tokenW > maxRight) {
                        ImGui::NewLine();
                    }

                    ImGui::PushID(idCounter++);
                    ImGui::TextUnformatted(tokBegin, tokEnd);
                    ImGui::PopID();
                    ImGui::SameLine(0.0f, 0.0f);

                    wordStart = spacePos;
                }

                if (hasNewline) {
                    ImGui::NewLine();
                    lineStart = nl + 1;
                }
                else {
                    break;
                }
            }
        }
        else {
            const float linkW = ImGui::CalcTextSize(seg.text.c_str()).x;
            if (ImGui::GetCursorPosX() > leftPad &&
                ImGui::GetCursorPosX() + linkW > maxRight) {
                ImGui::NewLine();
            }

            ImGui::PushID(idCounter++);
            TextLink(seg.text.c_str(), seg.url.c_str());
            ImGui::PopID();
            ImGui::SameLine(0.0f, 0.0f);
        }
    }

    ImGui::NewLine();
}

static const UpdateInfo& GetCachedUpdateInfo() {
    static UpdateInfo s_cached{};
    static uint64_t s_cachedVer = 0;
    const uint64_t curVer = g_updateInfoVersion.load(std::memory_order_acquire);
    if (curVer != s_cachedVer) {
        std::lock_guard<std::mutex> lock(g_updateMutex);
        s_cached = g_updateInfo;
        s_cachedVer = curVer;
    }
    return s_cached;
}

static void DrawOverlays() {
    ImGuiIO& io = ImGui::GetIO();
    const bool menuOpen = g_menuOpen.load(std::memory_order_relaxed);
    const bool setupOpen = g_firstTimeSetupOpen.load(std::memory_order_relaxed);
    const bool updatePopupOpen = g_updatePopupOpen.load(std::memory_order_relaxed);
    const bool modEnabled = g_isHidden.load(std::memory_order_relaxed);
    const bool resolverReady = g_resolverReady.load(std::memory_order_acquire);
    const bool resolverDone = g_resolverDone.load(std::memory_order_acquire);
    const bool validDisplaySize = (io.DisplaySize.x >= 100.0f && io.DisplaySize.y >= 100.0f);
    io.MouseDrawCursor = (menuOpen || setupOpen || updatePopupOpen);
    const char* displayModTitle = kIsTestBuild ? "Tekken 8 HUD Disabler [TEST]" : kModName;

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
    g_wasSetupOpen = setupOpen;
    g_wasUpdatePopupOpen = updatePopupOpen;

    static HudConfig s_uiSnap{};
    static uint64_t s_uiSnapVersion = 0;
    static std::string s_cachedToggleBindStr;
    static std::string s_cachedMenuBindStr;
    static std::string s_cachedStatusText;
    static bool s_cachedStatusModEnabled = false;

    const uint64_t curCfgVer = g_cfgVersion.load(std::memory_order_acquire);
    if (s_uiSnapVersion != curCfgVer) {
        {
            std::lock_guard<std::mutex> lock(g_cfgMutex);
            s_uiSnap = g_cfg;
        }
        s_cachedToggleBindStr = FormatKeyBind(s_uiSnap.toggleBind);
        s_cachedMenuBindStr = FormatKeyBind(s_uiSnap.menuBind);
        s_cachedStatusText = modEnabled ? BuildEnabledStatusText(s_uiSnap) : std::string("DISABLED");
        s_cachedStatusModEnabled = modEnabled;
        s_uiSnapVersion = curCfgVer;
    }
    else if (s_cachedStatusModEnabled != modEnabled) {
        s_cachedStatusText = modEnabled ? BuildEnabledStatusText(s_uiSnap) : std::string("DISABLED");
        s_cachedStatusModEnabled = modEnabled;
    }
    HudConfig& snap = s_uiSnap;
    const std::string& statusText = s_cachedStatusText;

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
        if (validDisplaySize) {
            PositionBadgeWindow(io, anchor, slot, slotStride,
                badgeX, badgeY, draggableNow, g_applyBadgeCustomPosOnce);
            if (badgeX != snap.badgeCustomX || badgeY != snap.badgeCustomY) {
                {
                    std::lock_guard<std::mutex> lock(g_cfgMutex);
                    g_cfg.badgeCustomX = badgeX;
                    g_cfg.badgeCustomY = badgeY;
                }
                snap.badgeCustomX = badgeX;
                snap.badgeCustomY = badgeY;
            }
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
                ImGui::Text("%s: Initializing...", displayModTitle);
            }
            else if (resolverReady) {
                if (draggableNow) {
                    ImGui::Text("%s: %s | [%s] Toggle | [%s] Menu  (Drag to move)",
                        displayModTitle,
                        statusText.c_str(),
                        s_cachedToggleBindStr.c_str(),
                        s_cachedMenuBindStr.c_str());
                }
                else {
                    ImGui::Text("%s: %s | [%s] Toggle | [%s] Menu",
                        displayModTitle,
                        statusText.c_str(),
                        s_cachedToggleBindStr.c_str(),
                        s_cachedMenuBindStr.c_str());
                }
            }
            else {
                const std::string statusCopy = GetResolverStatusCopy();
                ImGui::Text("%s Error: %s", displayModTitle, statusCopy.c_str());
            }

            if (draggableNow && validDisplaySize) {
                const ImVec2 curPos = ImGui::GetWindowPos();
                const float maxX = (std::max)(0.0f, io.DisplaySize.x - 40.0f);
                const float maxY = (std::max)(0.0f, io.DisplaySize.y - 20.0f);
                const int nx = static_cast<int>(std::clamp(curPos.x, 0.0f, maxX));
                const int ny = static_cast<int>(std::clamp(curPos.y, 0.0f, maxY));
                if (nx != snap.badgeCustomX || ny != snap.badgeCustomY) {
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
        if (validDisplaySize) {
            PositionBadgeWindow(io, effectiveAnchor, slot, slotStride,
                curX, curY, draggableNow, *applyOncePtr);
            if (curX != origX || curY != origY) {
                {
                    std::lock_guard<std::mutex> lock(g_cfgMutex);
                    if (toastSharesBadgePos) {
                        g_cfg.badgeCustomX = curX;
                        g_cfg.badgeCustomY = curY;
                    }
                    else {
                        g_cfg.statusToastCustomX = curX;
                        g_cfg.statusToastCustomY = curY;
                    }
                }
                if (toastSharesBadgePos) {
                    snap.badgeCustomX = curX;
                    snap.badgeCustomY = curY;
                }
                else {
                    snap.statusToastCustomX = curX;
                    snap.statusToastCustomY = curY;
                }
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
            if (draggableNow) {
                ImGui::Text("%s: %s  (Drag to move)", displayModTitle, statusText.c_str());
            }
            else {
                ImGui::Text("%s: %s", displayModTitle, statusText.c_str());
            }

            if (draggableNow && validDisplaySize) {
                const ImVec2 winPos = ImGui::GetWindowPos();
                const float maxX = (std::max)(0.0f, io.DisplaySize.x - 40.0f);
                const float maxY = (std::max)(0.0f, io.DisplaySize.y - 20.0f);
                const int nx = static_cast<int>(std::clamp(winPos.x, 0.0f, maxX));
                const int ny = static_cast<int>(std::clamp(winPos.y, 0.0f, maxY));
                bool& dirtyRef = toastSharesBadgePos ? g_badgePosDirty : g_toastPosDirty;
                if (nx != curX || ny != curY) {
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
                    if (toastSharesBadgePos) {
                        snap.badgeCustomX = nx;
                        snap.badgeCustomY = ny;
                    }
                    else {
                        snap.statusToastCustomX = nx;
                        snap.statusToastCustomY = ny;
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
                ? FormatModifiers(GetCurrentModifiers(false)) : "";

            DrawRebindButton("Enable/Disable Mod", RebindTarget::ToggleHud, target, heldMods, s_cachedToggleBindStr, "(Click to Rebind)");
            HelpMarker("The key or shortcut pressed to toggle your selected HUD options.");
            DrawRebindButton("Overlay Menu", RebindTarget::ToggleMenu, target, heldMods, s_cachedMenuBindStr, "(Click to Rebind)");

            ImGui::Separator();

            if (ImGui::Button("Save & Continue")) {
                SetRebindTarget(RebindTarget::None);
                {
                    std::lock_guard<std::mutex> lock(g_cfgMutex);
                    g_cfg.keybindsConfigured = true;
                    SyncFastConfigAtomicsLocked(g_cfg);
                }
                snap.keybindsConfigured = true;
                SaveConfig();
                g_firstTimeSetupOpen.store(false, std::memory_order_relaxed);
                ReleaseSetupSlot();
            }
            ImGui::SameLine();
            if (ImGui::Button("Reset Defaults (F8 / L-Ctrl + F8)")) {
                std::lock_guard<std::mutex> lock(g_cfgMutex);
                g_cfg.toggleBind = { VK_F8, MOD_NONE };
                g_cfg.menuBind = { VK_F8, MOD_LCTRL };
                SyncFastConfigAtomicsLocked(g_cfg);
            }
        }
        ImGui::End();
    }
    else {
        ReleaseSetupSlot();
    }

    // 3b. New Update Available popup (non-forced, with changelog & restart reminder)
    if (updatePopupOpen) {
        const UpdateInfo& updSnap = GetCachedUpdateInfo();

        const int slot = AcquireUpdateSlot();
        const float offset = static_cast<float>(slot) * 40.0f;
        ImGui::SetNextWindowPos(
            ImVec2(io.DisplaySize.x * 0.5f + offset, io.DisplaySize.y * 0.5f + offset),
            ImGuiCond_FirstUseEver,
            ImVec2(0.5f, 0.5f)
        );
        ImGui::SetNextWindowSize(ImVec2(480.0f, 0.0f), ImGuiCond_FirstUseEver);

        bool popupKeepOpen = true;
        const char* popupTitle = kIsTestBuild
            ? "Tekken 8 HUD Disabler [TEST] - New Update Available"
            : "Tekken 8 HUD Disabler - New Update Available";
        if (ImGui::Begin(popupTitle, &popupKeepOpen, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse)) {
            if (kIsTestBuild) {
                ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.25f, 1.0f), "[TEST BUILD]");
                ImGui::SameLine();
            }
            ImGui::Text("Current: v%s  ->  Latest: v%s", kModVersion, updSnap.latestVersion.c_str());
            ImGui::Separator();

            ImGui::TextDisabled("Changelog:");
            ImGui::BeginChild("##HudDisablerChangelogScroll", ImVec2(455.0f, 150.0f), ImGuiChildFlags_Borders);
            const float wrapWidth = ImGui::GetContentRegionAvail().x;
            DrawChangelogWithLinks(updSnap.changelog, wrapWidth);
            ImGui::EndChild();

            ImGui::Separator();

            const bool workerBusy = g_updateWorkerRunning.load(std::memory_order_relaxed);
            const bool installedThisSession = g_updateInstalledInSession.load(std::memory_order_relaxed);
            if (updSnap.state == UpdateState::Checking) {
                ImGui::TextDisabled("%s", updSnap.statusMessage.empty() ? "Checking for updates..." : updSnap.statusMessage.c_str());
                if (ImGui::Button("Close")) {
                    popupKeepOpen = false;
                }
            }
            else if (updSnap.state == UpdateState::Downloading) {
                float frac = 0.0f;
                if (updSnap.totalBytes > 0) {
                    frac = std::clamp(static_cast<float>(updSnap.bytesDownloaded) / static_cast<float>(updSnap.totalBytes), 0.0f, 1.0f);
                }
                ImGui::ProgressBar(frac, ImVec2(-1.0f, 0.0f));
                ImGui::TextDisabled("%s", updSnap.statusMessage.c_str());
            }
            else if (updSnap.state == UpdateState::Installed) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.45f, 0.95f, 0.45f, 1.0f));
                ImGui::TextWrapped("Update installed (v%s). Restart Tekken 8 to apply the new version.", updSnap.latestVersion.c_str());
                ImGui::PopStyleColor();

                if (!updSnap.backupAsiName.empty()) {
                    ImGui::TextDisabled("Backup saved: %s%s%s",
                        updSnap.backupAsiName.c_str(),
                        updSnap.backupIniName.empty() ? "" : " & ",
                        updSnap.backupIniName.c_str());
                }
                ImGui::TextDisabled("You can keep using the mod normally during this session.");

                if (ImGui::Button("Close")) {
                    popupKeepOpen = false;
                }
            }
            else if (updSnap.state == UpdateState::UpToDate) {
                ImGui::TextDisabled("%s", updSnap.statusMessage.empty() ? "Up to date." : updSnap.statusMessage.c_str());
                if (ImGui::Button("Close")) {
                    popupKeepOpen = false;
                }
            }
            else if (updSnap.state == UpdateState::Error) {
                ImGui::TextColored(ImVec4(1.0f, 0.38f, 0.38f, 1.0f), "Update failed: %s", updSnap.statusMessage.c_str());
                ImGui::BeginDisabled(workerBusy || installedThisSession);
                if (ImGui::Button("Retry")) {
                    if (updSnap.downloadUrl.empty()) StartUpdateCheckAsync(true);
                    else StartUpdateDownloadAsync();
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (ImGui::Button("Open Release Page") && IsHttpOrHttpsUrl(updSnap.releasePageUrl, kIsTestBuild)) {
                    g_pendingShellUrl = updSnap.releasePageUrl;
                }
                ImGui::SameLine();
                if (ImGui::Button("Close")) {
                    popupKeepOpen = false;
                }
            }
            else {
                ImGui::TextDisabled("Your settings will be preserved. The new version applies on next launch.");
                ImGui::BeginDisabled(workerBusy || updSnap.downloadUrl.empty() || installedThisSession);
                if (ImGui::Button("Update Now")) {
                    StartUpdateDownloadAsync();
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (ImGui::Button("Later")) {
                    popupKeepOpen = false;
                }
                ImGui::SameLine();
                if (ImGui::Button("Don't Show Again")) {
                    {
                        std::lock_guard<std::mutex> lock(g_cfgMutex);
                        g_cfg.checkForUpdatesOnLaunch = false;
                        SyncFastConfigAtomicsLocked(g_cfg);
                    }
                    snap.checkForUpdatesOnLaunch = false;
                    SaveConfig();
                    popupKeepOpen = false;
                }
            }
        }
        ImGui::End();

        if (!popupKeepOpen) {
            g_updatePopupOpen.store(false, std::memory_order_relaxed);
            ReleaseUpdateSlot();
        }
    }
    else {
        ReleaseUpdateSlot();
    }

    // 4. Settings GUI window (with progressive disclosure)
    if (menuOpen) {
        bool open = true;
        ImGui::SetNextWindowSizeConstraints(
            ImVec2(420.0f, 0.0f),
            ImVec2(620.0f, (std::max)(300.0f, io.DisplaySize.y - 40.0f))
        );
        ImGui::SetNextWindowSize(ImVec2(430.0f, 0.0f), ImGuiCond_FirstUseEver);
        if (ImGui::Begin(displayModTitle, &open, ImGuiWindowFlags_AlwaysAutoResize)) {
            bool hudOptionsChanged = false;
            bool configChanged = false;
            bool resetBadgePos = false;
            bool resetToastPos = false;
            bool resetShortcuts = false;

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

                if (ImGui::Checkbox("Disable HUD Damage Shake", &snap.disableHudDamageShake)) hudOptionsChanged = true;
                HelpMarker("Disables the Battle HUD shake animation on hits and chip damage.");

                if (ImGui::Checkbox("Hide HUD Damage Overlay", &snap.hideHudDamageOverlay)) hudOptionsChanged = true;
                HelpMarker("Hides the red damage flash overlay on the health bar when taking hits.");

                if (ImGui::TreeNode("In-Battle Status Indicators")) {
                    if (ImGui::Checkbox("Hide Combo Count", &snap.hideStatusComboCount)) hudOptionsChanged = true;
                    HelpMarker("Hides the combo hit counter indicator (e.g. \"3 Hit Combo\") in Battle.");

                    if (ImGui::Checkbox("Hide Combo Damage", &snap.hideStatusComboDamage)) hudOptionsChanged = true;
                    HelpMarker("Hides the combo damage indicator (e.g. \"65 Damage\") in Battle.");

                    if (ImGui::Checkbox("Hide \"PUNISH\"", &snap.hideStatusPunish)) hudOptionsChanged = true;
                    HelpMarker("Hides the \"PUNISH\" in-battle status indicator.");

                    if (ImGui::Checkbox("Hide \"CLEAN\"", &snap.hideStatusClean)) hudOptionsChanged = true;
                    HelpMarker("Hides the \"CLEAN\" in-battle status indicator.");

                    if (ImGui::Checkbox("Hide \"COUNTER\"", &snap.hideStatusCounter)) hudOptionsChanged = true;
                    HelpMarker("Hides the \"COUNTER\" in-battle status indicator.");

                    if (ImGui::Checkbox("Hide \"TORNADO\"", &snap.hideStatusTornado)) hudOptionsChanged = true;
                    HelpMarker("Hides the \"TORNADO\" in-battle status indicator.");

                    ImGui::TreePop();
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

                if (ImGui::Checkbox("Hide Character Name (Loading Only)", &snap.hideMakuaiCharName)) hudOptionsChanged = true;
                HelpMarker("Hides the character name text above each player's info panel on the Loading Screen.");
                if (snap.hideMakuaiCharName) {
                    drawTargetCombo("Target Player", "MakuaiCharName", snap.targetMakuaiCharName,
                        "Choose which player side's character name to hide on the Loading Screen.");
                }

                if (ImGui::Checkbox("Hide \"VS\" Emblem", &snap.hideMakuaiVS)) hudOptionsChanged = true;
                HelpMarker("Hides the center \"VS\" emblem and its animated glow/flares on the Loading Screen.");

                if (ImGui::Checkbox("Hide Stage Name", &snap.hideMakuaiStageName)) hudOptionsChanged = true;
                HelpMarker("Hides the \"STAGE\" header, stage name, and stage nameplate on the Loading Screen.");

                if (ImGui::Checkbox("Hide Stage Preview", &snap.hideMakuaiStageBg)) hudOptionsChanged = true;
                HelpMarker("Hides the stage preview image behind the bottom player info panels on the Loading Screen.");

                if (ImGui::Checkbox("Hide Player Region", &snap.hideMakuaiPlayerArea)) hudOptionsChanged = true;
                HelpMarker("Hides the player's matchmaking region label and icon on the Loading Screen.");
                if (snap.hideMakuaiPlayerArea) {
                    drawTargetCombo("Target Player", "MakuaiPlayerArea", snap.targetMakuaiPlayerArea,
                        "Choose which player side's region to hide on the Loading Screen.");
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

            // --- Collapsible Section 5: Post-Match Screen ---
            if (ImGui::CollapsingHeader("Post-Match Screen")) {
                if (ImGui::Checkbox("Hide Post-Match Background", &snap.hidePostMatchBg)) hudOptionsChanged = true;
                HelpMarker("Hides the red/blue post-match backdrop, entry flash, white character outline, and winning character name while keeping the Rematch menu visible.");

                if (ImGui::Checkbox("Hide Winner Character Name", &snap.hidePostMatchWinnerName)) hudOptionsChanged = true;
                HelpMarker("Hides the winning character's name and slide-in animation on the Post-Match screen. Also hidden automatically when Hide Post-Match Background is enabled.");

                if (ImGui::Checkbox("Hide Fight Money", &snap.hidePostMatchFightMoney)) hudOptionsChanged = true;
                HelpMarker("Hides the Fight Money earned display on the Post-Match screen.");

                if (ImGui::Checkbox("Hide Fight Pass", &snap.hidePostMatchFightPass)) hudOptionsChanged = true;
                HelpMarker("Hides the Fight Pass progress panel on the Post-Match screen.");
            }

            // --- Collapsible Section 6: Notifications ---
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
                        const float maxY = (std::max)(12.0f, io.DisplaySize.y - 20.0f);
                        snap.badgeCustomX = 12;
                        snap.badgeCustomY = static_cast<int>(std::clamp(io.DisplaySize.y - 52.0f, 12.0f, maxY));
                        g_applyBadgeCustomPosOnce = true;
                        resetBadgePos = true;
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
                        const float maxY = (std::max)(12.0f, io.DisplaySize.y - 20.0f);
                        snap.statusToastCustomX = 12;
                        snap.statusToastCustomY = static_cast<int>(std::clamp(io.DisplaySize.y - 92.0f, 12.0f, maxY));
                        g_applyToastCustomPosOnce = true;
                        resetToastPos = true;
                        configChanged = true;
                    }
                }
            }

            // --- Collapsible Section 7: Shortcuts ---
            if (ImGui::CollapsingHeader("Shortcuts")) {
                if (ImGui::Checkbox("Enable Mod Toggle Keybind", &snap.enableToggleKeybind)) configChanged = true;

                const int target = g_rebindTarget.load(std::memory_order_relaxed);
                const std::string heldMods = (target != static_cast<int>(RebindTarget::None))
                    ? FormatModifiers(GetCurrentModifiers(false)) : "";

                DrawRebindButton("Enable/Disable Mod", RebindTarget::ToggleHud, target, heldMods, s_cachedToggleBindStr, "(Rebind)");
                HelpMarker("The key or shortcut pressed to toggle your selected HUD options.");
                DrawRebindButton("Overlay Menu", RebindTarget::ToggleMenu, target, heldMods, s_cachedMenuBindStr, "(Rebind)");

                if (ImGui::Button("Reset Shortcuts (F8 / L-Ctrl + F8)")) {
                    snap.toggleBind = { VK_F8, MOD_NONE };
                    snap.menuBind = { VK_F8, MOD_LCTRL };
                    resetShortcuts = true;
                    configChanged = true;
                }
            }

            // --- Collapsible Section 8: Updates ---
            if (ImGui::CollapsingHeader("Updates")) {
                const UpdateInfo& updSnap = GetCachedUpdateInfo();

                ImGui::TextDisabled("Current Version: v%s", kModVersion);
                if (kIsTestBuild) {
                    ImGui::SameLine();
                    ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.25f, 1.0f), "[TEST]");
                    if (!snap.customUpdateUrl.empty()) {
                        ImGui::SameLine();
                        ImGui::TextDisabled("(Custom UpdateUrl)");
                    }
                }

                if (ImGui::Checkbox("Check for Updates on Launch", &snap.checkForUpdatesOnLaunch)) configChanged = true;
                HelpMarker("Automatically checks GitHub Releases on startup and opens a prompt if a newer version is available.");

                if (ImGui::Checkbox("Keep Old Version Backups (.old)", &snap.keepOldBackups)) configChanged = true;
                HelpMarker("Saves your previous .asi and .ini as TekkenHudDisabler_vX.Y.Z.asi.old and TekkenHudDisabler_vX.Y.Z.ini.old when updating so you can manually revert if needed. Uncheck to automatically remove old backups on next launch.");

                const bool workerBusy = g_updateWorkerRunning.load(std::memory_order_relaxed);
                ImGui::BeginDisabled(workerBusy);
                if (ImGui::Button("Check for Updates")) {
                    StartUpdateCheckAsync(true);
                }
                ImGui::EndDisabled();

                if (updSnap.state == UpdateState::Available && !updatePopupOpen) {
                    ImGui::SameLine();
                    if (ImGui::Button("View Update")) {
                        g_updatePopupOpen.store(true, std::memory_order_relaxed);
                    }
                }

                if (!updSnap.statusMessage.empty()) {
                    if (updSnap.state == UpdateState::Error) {
                        ImGui::TextColored(ImVec4(1.0f, 0.38f, 0.38f, 1.0f), "%s", updSnap.statusMessage.c_str());
                    }
                    else if (updSnap.state == UpdateState::Installed || updSnap.state == UpdateState::Available) {
                        ImGui::TextColored(ImVec4(0.45f, 0.90f, 0.45f, 1.0f), "%s", updSnap.statusMessage.c_str());
                    }
                    else {
                        ImGui::TextDisabled("%s", updSnap.statusMessage.c_str());
                    }
                }
            }

            // --- Footer (Error state, Credits & Version) ---
            if (resolverDone && !resolverReady) {
                ImGui::Separator();
                const std::string statusCopy = GetResolverStatusCopy();
                ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "Error: %s", statusCopy.c_str());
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

            // Version number in footer (right-aligned on the same row)
            {
                char verText[32]{};
                std::snprintf(verText, sizeof(verText), kIsTestBuild ? "v%s [TEST]" : "v%s", kModVersion);
                const float verWidth = ImGui::CalcTextSize(verText).x;
                const float targetX = ImGui::GetWindowContentRegionMax().x - verWidth;
                if (targetX > ImGui::GetCursorPosX() + 12.0f) {
                    ImGui::SameLine();
                    ImGui::SetCursorPosX(targetX);
                }
                if (kIsTestBuild) {
                    ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.25f, 1.0f), "%s", verText);
                }
                else {
                    ImGui::TextDisabled("%s", verText);
                }
            }

            if (hudOptionsChanged || configChanged) {
                {
                    std::lock_guard<std::mutex> lock(g_cfgMutex);
                    if (!resetShortcuts) {
                        snap.toggleBind = g_cfg.toggleBind;
                        snap.menuBind = g_cfg.menuBind;
                    }
                    if (!resetBadgePos) {
                        snap.badgeCustomX = g_cfg.badgeCustomX;
                        snap.badgeCustomY = g_cfg.badgeCustomY;
                    }
                    if (!resetToastPos) {
                        snap.statusToastCustomX = g_cfg.statusToastCustomX;
                        snap.statusToastCustomY = g_cfg.statusToastCustomY;
                    }
                    snap.keybindsConfigured = g_cfg.keybindsConfigured;
                    snap.customUpdateUrl = g_cfg.customUpdateUrl;
                    g_cfg = snap;
                    SyncFastConfigAtomicsLocked(g_cfg);
                }
                SaveConfig();
                s_cachedToggleBindStr = FormatKeyBind(snap.toggleBind);
                s_cachedMenuBindStr = FormatKeyBind(snap.menuBind);
                s_cachedStatusText = modEnabled ? BuildEnabledStatusText(snap) : std::string("DISABLED");
                s_cachedStatusModEnabled = modEnabled;
                s_uiSnapVersion = g_cfgVersion.load(std::memory_order_acquire);
                if (hudOptionsChanged && modEnabled && resolverReady) {
                    if (!g_peGameThreadSeen.load(std::memory_order_acquire)) {
                        TriggerProcessEventRecoveryAsync();
                    }
                    g_fastToggleDirty.store(true, std::memory_order_release);
                    g_applyRequested.store(true, std::memory_order_release);
                }
            }
        }
        ImGui::End();

        if (!open) {
            SetRebindTarget(RebindTarget::None);
            g_menuOpen.store(false, std::memory_order_relaxed);
        }
    }
}

static void EnsureWndProcHooked(HWND hwnd) {
    if (!hwnd || g_origWndProc.load(std::memory_order_acquire)) return;
    WNDPROC curProc = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(hwnd, GWLP_WNDPROC));
    if (curProc && curProc != hkWndProc) {
        g_origWndProc.store(curProc, std::memory_order_release);
        SetLastError(0);
        WNDPROC prevProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(hkWndProc))
            );
        if (prevProc == nullptr && GetLastError() != 0) {
            // Subclassing failed; clear so a future Present can retry
            g_origWndProc.store(nullptr, std::memory_order_release);
            return;
        }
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
    if (!g_peGameThreadSeen.load(std::memory_order_acquire)) {
        const DWORD hwndTid = GetWindowThreadProcessId(g_hwnd, nullptr);
        if (hwndTid != 0) {
            g_gameThreadId.store(hwndTid, std::memory_order_relaxed);
        }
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

    std::lock_guard<std::recursive_mutex> imguiLock(g_imguiMutex);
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
    g_rtvFormat = sd.BufferDesc.Format;
    g_numFramesInFlight = sd.BufferCount;
    g_reinitImGui = false;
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
            if ((newFormat != DXGI_FORMAT_UNKNOWN && g_rtvFormat != DXGI_FORMAT_UNKNOWN && newFormat != g_rtvFormat) ||
                (bufferCount != 0 && g_numFramesInFlight != 0 && bufferCount != g_numFramesInFlight)) {
                g_reinitImGui = true;
            }
        }
    }
    return oResizeBuffers(swapChain, bufferCount, width, height, newFormat, flags);
}

static HRESULT __stdcall hkPresent(IDXGISwapChain3* swapChain, UINT syncInterval, UINT flags) {
    if ((flags & DXGI_PRESENT_TEST) != 0) {
        return oPresent(swapChain, syncInterval, flags);
    }
    HWND hwndToHook = nullptr;
    std::string urlToOpen;
    if (!g_shuttingDown.load(std::memory_order_acquire)) {
        std::lock_guard<std::recursive_mutex> lock(g_dxMutex);

        bool targetSwapChain = (!g_swapChain || swapChain == g_swapChain);
        if (!targetSwapChain && g_hwnd) {
            DXGI_SWAP_CHAIN_DESC sd{};
            if (SUCCEEDED(swapChain->GetDesc(&sd)) && sd.OutputWindow == g_hwnd) {
                // Main swapchain was recreated on UnrealWindow (e.g. display mode / HDR switch)
                WaitForGpuIdle();
                ShutdownImGuiDX12();
                g_imguiInitTries = 0;
                targetSwapChain = true;
            }
        }

        if (targetSwapChain) {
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

            if (g_reinitImGui && g_imguiReady.load(std::memory_order_acquire)) {
                WaitForGpuIdle();
                ShutdownImGuiDX12();
                g_imguiInitTries = 0;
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
                    !g_updatePopupOpen.load(std::memory_order_relaxed) &&
                    !g_wasMenuOpen &&
                    !g_wasSetupOpen &&
                    !g_wasUpdatePopupOpen &&
                    !g_toastActive &&
                    (g_badgeExpired || !g_showStartupBadgeFast.load(std::memory_order_relaxed)) &&
                    (g_statusToastSeq.load(std::memory_order_acquire) == g_lastHandledToastSeq);

                if (!uiIdle) {
                    const UINT idx = swapChain->GetCurrentBackBufferIndex();
                    if (idx < g_frames.size() && g_frames[idx].renderTarget && g_frames[idx].allocator) {
                        FrameContext& ctx = g_frames[idx];
                        // Wait on GPU fence BEFORE taking g_imguiMutex so hkWndProc never stalls on GPU waits
                        const UINT64 completedBefore = g_fence->GetCompletedValue();
                        if (completedBefore != UINT64_MAX && ctx.fenceValue != 0 && completedBefore < ctx.fenceValue) {
                            if (SUCCEEDED(g_fence->SetEventOnCompletion(ctx.fenceValue, g_fenceEvent))) {
                                WaitForSingleObject(g_fenceEvent, 2000);
                            }
                        }

                        const UINT64 completedAfter = g_fence->GetCompletedValue();
                        const bool gpuReady = (completedAfter != UINT64_MAX) &&
                            (ctx.fenceValue == 0 || completedAfter >= ctx.fenceValue);

                        bool submitted = false;
                        {
                            std::lock_guard<std::recursive_mutex> imguiLock(g_imguiMutex);
                            ImGui_ImplDX12_NewFrame();
                            ImGui_ImplWin32_NewFrame();
                            ImGui::NewFrame();

                            DrawOverlays();

                            ImGui::Render();
                            ImDrawData* drawData = ImGui::GetDrawData();

                            if (!g_pendingShellUrl.empty()) {
                                urlToOpen.swap(g_pendingShellUrl);
                            }

                            if (gpuReady && drawData && drawData->CmdListsCount > 0 &&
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
                                if (SUCCEEDED(g_cmdList->Close())) {
                                    submitted = true;
                                }
                            }
                        }

                        if (submitted) {
                            ID3D12CommandList* cmdLists[] = { g_cmdList };
                            if (oExecuteCommandLists) oExecuteCommandLists(queue, 1, cmdLists);
                            else queue->ExecuteCommandLists(1, cmdLists);

                            const UINT64 sig = ++g_fenceValue;
                            if (SUCCEEDED(queue->Signal(g_fence, sig))) {
                                ctx.fenceValue = sig;
                            }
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
        OpenUrlAsync(urlToOpen);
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

static void RunProcessEventRecoverySync() {
    if (g_peRecoverRunning.exchange(true, std::memory_order_acq_rel)) return;

    HWND liveHwnd = nullptr;
    DWORD liveTid = 0;
    if (FindGameWindowAndThread(&liveHwnd, &liveTid)) {
        g_unrealHwnd.store(liveHwnd, std::memory_order_relaxed);
        if (!g_peGameThreadSeen.load(std::memory_order_acquire)) {
            g_gameThreadId.store(liveTid, std::memory_order_relaxed);
        }
    }
    else {
        liveHwnd = g_unrealHwnd.load(std::memory_order_relaxed);
    }

    void* peAddr = g_peHookAddr.load(std::memory_order_acquire);
    if (liveHwnd && peAddr) {
        HANDLE hInitMutex = OpenHookInitMutex();
        if (g_peIsHost.load(std::memory_order_acquire)) {
            bool locked = false;
            if (hInitMutex) {
                const DWORD w = WaitForSingleObject(hInitMutex, 15000);
                locked = (w == WAIT_OBJECT_0 || w == WAIT_ABANDONED);
            }
            MH_STATUS enSt = MH_EnableHook(peAddr);
            if (enSt != MH_OK && enSt != MH_ERROR_ENABLED && g_peBus) {
                ProcessEventFn newOrig = nullptr;
                MH_STATUS crSt = MH_CreateHook(
                    peAddr,
                    reinterpret_cast<void*>(&SharedProcessEventDispatch),
                    reinterpret_cast<void**>(&newOrig)
                );
                if (crSt == MH_OK) {
                    if (newOrig) g_peBus->originalProcessEvent = newOrig;
                    if (MH_EnableHook(peAddr) != MH_OK) {
                        MH_RemoveHook(peAddr);
                    }
                }
            }
            if (locked) ReleaseMutex(hInitMutex);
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
}

static DWORD WINAPI RecoverProcessEventHookThread(LPVOID) {
    RunProcessEventRecoverySync();
    return 0;
}

static void TriggerProcessEventRecoveryAsync() {
    if (g_peRecoverRunning.load(std::memory_order_acquire)) return;
    HANDLE t = CreateThread(nullptr, 0, RecoverProcessEventHookThread, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
}

static DWORD WINAPI MainThread(LPVOID param) {
    HMODULE hModule = static_cast<HMODULE>(param);
    InitIniPath(hModule);
    LoadConfig();
    CleanupStaleUpdateFilesOnLaunch();

    g_configSaveEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (g_configSaveEvent) {
        HANDLE cfgThread = CreateThread(nullptr, 0, ConfigWriterThread, nullptr, 0, nullptr);
        if (cfgThread) CloseHandle(cfgThread);
    }

    if (MH_Initialize() != MH_OK) return 1;

    HWND gameHwnd = nullptr;
    DWORD gameTid = 0;
    while (!g_shuttingDown.load(std::memory_order_acquire) && !FindGameWindowAndThread(&gameHwnd, &gameTid)) {
        Sleep(200);
    }
    if (g_shuttingDown.load(std::memory_order_acquire)) return 0;
    g_unrealHwnd.store(gameHwnd, std::memory_order_relaxed);
    g_gameThreadId.store(gameTid, std::memory_order_relaxed);

    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        PublishSharedHudFlags(g_cfg, g_isHidden.load(std::memory_order_relaxed));
    }

    // Wait until UnrealWindow is visible with a real client area (avoids early-boot DX12 hook races)
    for (int wait = 0; wait < 150 && !g_shuttingDown.load(std::memory_order_acquire); ++wait) {
        RECT rc{};
        if (IsWindowVisible(gameHwnd) && GetClientRect(gameHwnd, &rc) &&
            (rc.right - rc.left) > 0 && (rc.bottom - rc.top) > 0) {
            break;
        }
        Sleep(100);
    }
    if (g_shuttingDown.load(std::memory_order_acquire)) return 0;
    if (FindGameWindowAndThread(&gameHwnd, &gameTid)) {
        g_unrealHwnd.store(gameHwnd, std::memory_order_relaxed);
        g_gameThreadId.store(gameTid, std::memory_order_relaxed);
    }

    // Wait for UE5 GObjects/FNamePool readiness before creating dummy DX12 objects or installing hooks
    void* peAddr = nullptr;
    for (int attempt = 0; attempt < 120 && !g_shuttingDown.load(std::memory_order_acquire); ++attempt) {
        if (TryResolveUnrealRuntimeSEH(&peAddr)) break;
        Sleep(250);
    }
    if (g_shuttingDown.load(std::memory_order_acquire)) return 0;

    // Brief settle window so any early-boot third-party DX12 overlay finishes hooking before kiero::init runs
    Sleep(1500);

    HANDLE hInitMutex = OpenHookInitMutex();

    bool dxHooked = false;
    for (int attempt = 0; attempt < 30 && !dxHooked && !g_shuttingDown.load(std::memory_order_acquire); ++attempt) {
        bool locked = false;
        if (hInitMutex) {
            const DWORD w = WaitForSingleObject(hInitMutex, 15000);
            locked = (w == WAIT_OBJECT_0 || w == WAIT_ABANDONED);
        }
        if (kiero::init(kiero::RenderType::D3D12) == kiero::Status::Success) {
            auto* methods = kiero::getMethodsTable();
            if (methods) {
                void* execAddr = reinterpret_cast<void*>(methods[54]);
                void* presentAddr = reinterpret_cast<void*>(methods[140]);
                void* resizeAddr = reinterpret_cast<void*>(methods[145]);

                auto hookDx = [](void* target, void* detour, void** orig) {
                    if (!target) return;
                    MH_STATUS st = MH_CreateHook(target, detour, orig);
                    if (st != MH_OK && st != MH_ERROR_ALREADY_CREATED) return;
                    MH_STATUS en = MH_EnableHook(target);
                    if (en != MH_OK && en != MH_ERROR_ENABLED && st == MH_OK) {
                        MH_RemoveHook(target);
                    }
                    };

                hookDx(execAddr, reinterpret_cast<void*>(&hkExecuteCommandLists), reinterpret_cast<void**>(&oExecuteCommandLists));
                hookDx(presentAddr, reinterpret_cast<void*>(&hkPresent), reinterpret_cast<void**>(&oPresent));
                hookDx(resizeAddr, reinterpret_cast<void*>(&hkResizeBuffers), reinterpret_cast<void**>(&oResizeBuffers));
            }
            dxHooked = true;
        }
        if (locked) ReleaseMutex(hInitMutex);
        if (!dxHooked) Sleep(500);
    }
    if (g_shuttingDown.load(std::memory_order_acquire)) {
        if (hInitMutex) CloseHandle(hInitMutex);
        return 0;
    }

    for (int wait = 0; wait < 100 && !g_imguiReady.load(std::memory_order_acquire) && !g_shuttingDown.load(std::memory_order_acquire); ++wait) {
        Sleep(100);
    }

    if (peAddr) {
        bool isHost = false;
        MH_STATUS st = MH_OK;
        if (AttachToSharedProcessEventBus(gameHwnd, peAddr, hInitMutex, &OnHudDisablerProcessEvent, &isHost, &st)) {
            g_peHookAddr.store(peAddr, std::memory_order_release);
            g_peIsHost.store(isHost, std::memory_order_release);
            g_resolverReady.store(true, std::memory_order_release);
            char statusBuf[256]{};
            std::snprintf(
                statusBuf,
                sizeof(statusBuf),
                "OK (GObjects:%s | Names:%s | PE:%s)",
                g_gobjectsMatchedStatic ? "Static" : "AutoScan",
                g_namePool ? "FNamePool" : "SDK",
                isHost ? "SharedHost" : "SharedClient"
            );
            SetResolverStatus(statusBuf);
            if (g_isHidden.load(std::memory_order_relaxed)) {
                g_applyRequested.store(true, std::memory_order_release);
            }
        }
        else {
            char statusBuf[256]{};
            std::snprintf(statusBuf, sizeof(statusBuf),
                "Failed: PE Bus (%s)", MH_StatusToString(st));
            SetResolverStatus(statusBuf);
        }
    }

    if (hInitMutex) CloseHandle(hInitMutex);
    g_resolverDone.store(true, std::memory_order_release);

    // Trigger silent GitHub Releases check on launch if enabled
    bool checkUpdatesOnLaunch = true;
    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        checkUpdatesOnLaunch = g_cfg.checkForUpdatesOnLaunch;
    }
    if (checkUpdatesOnLaunch && !g_shuttingDown.load(std::memory_order_acquire)) {
        StartUpdateCheckAsync(false);
    }

    // Self-healing watchdog: if ProcessEvent never fired within 4s of attaching, re-sync HWND/TID & hook
    if (g_resolverReady.load(std::memory_order_acquire) && !g_shuttingDown.load(std::memory_order_acquire)) {
        Sleep(4000);
        if (!g_shuttingDown.load(std::memory_order_acquire) && !g_peGameThreadSeen.load(std::memory_order_acquire)) {
            RunProcessEventRecoverySync();
        }
    }
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        HANDLE thread = CreateThread(nullptr, 0, &MainThread, hModule, 0, nullptr);
        if (thread) CloseHandle(thread);
    }
    else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        g_shuttingDown.store(true, std::memory_order_release);
        if (g_configSaveEvent) SetEvent(g_configSaveEvent);
    }
    return TRUE;
}