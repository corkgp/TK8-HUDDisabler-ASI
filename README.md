# Tekken 8 HUD Disabler (ASI)

A standalone, client-side C++ `.asi` port of [Koenji's TK8-HudDisabler](https://github.com/koenjicode/TK8-HudDisabler) (UE4SS) for **Tekken 8** (loaded via Ultimate ASI Loader), expanded with per-player HUD element toggles, Loading Screen, Character Select, and Post-Match Screen options, announcer mutes, an ImGui overlay menu, and in-game update checking.

[![Tekken 8 HUD Disabler Showcase](assets/preview.png)](https://www.youtube.com/watch?v=G3JNiUMop-8)

*▶ Click the preview above or the hyperlink [here to watch the full showcase video on YouTube](https://www.youtube.com/watch?v=G3JNiUMop-8).*

<details>
<summary>Screenshots (Before & After)</summary>

#### Battle HUD
| ![Battle HUD Before](assets/battle_before.png) | ![Battle HUD After](assets/battle_after.png) |
| :---: | :---: |
| **Before** | **After**<br>*(Hidden: Replay Playback Icons, Guide Text, Character Portrait & Heat Chain, Character Name, Health Bar Customization)* |

#### Loading Screen (Makuai)
| ![Loading Screen Before](assets/loading_before.png) | ![Loading Screen After](assets/loading_after.png) |
| :---: | :---: |
| **Before** | **After**<br>*(Hidden: Guide Text, Character Loading Panel, Stylized Character Name, Player Info Panel Customization)* |

#### Character Select
| ![Character Select Before](assets/charselect_before.png) | ![Character Select After](assets/charselect_after.png) |
| :---: | :---: |
| **Before** | **After**<br>*(Hidden: Guide Text, Character Info for Both, Roster Grid)* |

</details>

## Features

All options can be toggled live in-game without restarting or requiring UE4SS, and turning the mod off restores hidden elements immediately.

### General HUD

* **Disable Battle HUD:** Hides the entire gameplay HUD (health bars, Heat gauges, timer, portraits, names, ranks, win streaks, and version info).

* **Disable Replay Playback Icons:** Hides replay playback status icons (play, pause, previous, next, etc.). *(Enabled by default)*

* **Disable Game Messages:** Hides Battle Messages (`Round 1`, `Fight`, `K.O.`, `You Win`, etc.), with an optional **Mute Announcer (Game Messages)** sub-toggle for the matching announcer voice lines.

* **Disable Guide Text:** Removes bottom button prompt guides. *(Enabled by default)*

* **Hide All HUD (Experimental):** Locked behind a confirmation checkbox; hides all HUD elements including menus. *(Not recommended — see Notes below.)*

### Battle HUD Elements

* **Hide Player Indicator *(P1 / P2 / Both)*:** Hides P1/P2, YOU, CPU, and Ghost indicator guides.

* **Hide Character Portrait *(P1 / P2 / Both)*:** Hides the character portrait (and the Heat Chain Indicator behind it) next to the health bar.

* **Hide Heat Chain Indicator *(P1 / P2 / Both)*:** Hides the chains behind the character portrait independently.

* **Hide Character Name (Battle Only) *(P1 / P2 / Both)*:** Hides the character name next to the health bar in Battle and Replays without affecting Character Select or the Loading Screen.

* **Hide Health Bar Customization *(P1 / P2 / Both)*:** Hides customized health gauge frame overlays while keeping the base health bar visible.

* **Disable HUD Damage Shake:** Disables the Battle HUD shake animation on hits and chip damage.

* **Hide HUD Damage Overlay:** Hides the red damage flash overlay on the health bar when taking hits.

* **In-Battle Status Indicators:** Collapsible sub-menu with independent toggles (affecting both players) for **Hide Combo Count** (e.g. `"3 Hit Combo"`), **Hide Combo Damage** (e.g. `"65 Damage"`), **Hide "PUNISH"**, **Hide "CLEAN"**, **Hide "COUNTER"**, and **Hide "TORNADO"**.

### Loading Screen (Makuai)

* **Hide Character Loading Panel *(P1 / P2 / Both)*:** Hides the character art panel on the Loading Screen.

* **Hide Stylized Character Name *(P1 / P2 / Both)*:** Hides the stylized background character name.

* **Hide Character Name (Loading Only) *(P1 / P2 / Both)*:** Hides the character name on the Loading Screen without affecting Battle or Character Select.

* **Hide "VS" Emblem:** Hides the center `VS` emblem on the Loading Screen.

* **Hide Stage Name:** Hides the stage name on the Loading Screen.

* **Hide Stage Preview:** Hides the stage preview image on the Loading Screen.

* **Hide Player Region *(P1 / P2 / Both)*:** Hides player region labels on the Loading Screen.

* **Hide Player Info Panel Customization *(P1 / P2 / Both)*:** Hides customized Player Information Panel frames.

### Character Select

* **Hide Character Info *(P1 / P2 / Both)*:** Hides the character name, rank icon, and bio panel.

* **Hide Roster Grid:** Hides the center character portrait grid.

* **Hide Preset Selection *(P1 / P2 / Both)*:** Hides the top costume preset selection panels.

* **Mute Announcer (Character Select):** Mutes the announcer character name callout when selecting a character.

### Post-Match Screen

* **Hide Post-Match Background:** Hides the post-match background overlay and greyscale/desaturation effect.

* **Hide Winner Character Name:** Hides the winning character's name on the post-match screen.

* **Hide Fight Money:** Hides the Fight Money display on the post-match screen.

* **Hide Fight Pass:** Hides the Fight Pass display on the post-match screen.

### In-Game Overlay, Notifications & Updates

* **Real-Time ImGui Menu:** Configure all options live via a Dear ImGui overlay saved automatically to `TekkenHudDisabler.ini` next to the `.asi`.

* **Customizable Notifications & Shortcuts:** Includes rebindable hotkeys, an optional startup confirmation badge, and an enable/disable status overlay with adjustable duration and corner or custom draggable positioning.

* **Built-In Update Checker:** Checks GitHub Releases on launch (or manually via **Check for Updates** in the **Updates** section), displays a changelog prompt when a newer version is available (reopenable anytime via **View Update**), and installs the updated `.asi` in place with optional `.old` backups (`TekkenHudDisabler_vX.Y.Z.asi.old` and `TekkenHudDisabler_vX.Y.Z.ini.old`) to apply on next game launch.

## Default Controls

* **Toggle Mod On/Off:** `F8`

* **Open/Close Settings Menu:** `L-Ctrl + F8`

*(Both shortcuts can be configured during the first-time setup prompt or rebound anytime inside the **Shortcuts** section of the overlay menu.)*

## Installation

1. Download `Ultimate-ASI-Loader-NoPDB_x64.zip` from the [Ultimate ASI Loader Releases](https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases) page, extract `dinput8.dll`, and place it into your Tekken 8 Win64 binaries folder (where `Polaris-Win64-Shipping.exe` is located):

   ```
   <SteamLibrary>\steamapps\common\TEKKEN 8\Polaris\Binaries\Win64
   ```

   *(If `dinput8.dll` is already used by another mod, it can be renamed to `version.dll`, `winmm.dll`, `dsound.dll`, `dxgi.dll`, `d3d12.dll`, or `xinput1_4.dll`.)*

2. Download the latest `TekkenHudDisabler.asi` from the **Releases** page and place it in the same `Win64` folder (or a `scripts` / `plugins` subfolder supported by Ultimate ASI Loader).

3. Launch **Tekken 8**. On first launch, follow the shortcut setup prompt and press your configured menu shortcut (default `L-Ctrl + F8`) to choose which HUD elements to hide, then press your toggle shortcut (default `F8`) to enable the mod.

## Notes

* **Client-Side Only:** All HUD and audio changes apply locally on your client only.

* **Default Startup State:** The mod starts disabled when the game launches until toggled on (`F8`) or configured to start automatically via **Enable Mod on Launch** in the menu. By default, **Disable Replay Playback Icons** and **Disable Guide Text** are pre-selected.

* **Hide All HUD (Experimental):** This option hides every UI element including menus and is **not recommended** for regular use, as it can leave UI/HUD elements stuck until you restart the game.

* **Update Checker Network Requests:** When **Check for Updates on Launch** is enabled (default), Tekken 8 HUD Disabler makes a single HTTPS GET request via Windows WinHTTP to `api.github.com` on startup to check for newer releases. You can disable automatic checks anytime under **Updates** in the overlay menu.

* **Tranquility Compatibility:** **Hide Character Name (Battle Only)** works alongside [**Tekken 8 Tranquility (ASI)**](https://github.com/corkgp/TK8-Tranquility-ASI). When both are active, the character name and player name plate stay hidden instead of swapping to the character name.

## Uninstallation

1. Delete `TekkenHudDisabler.asi` and the auto-generated `TekkenHudDisabler.ini` from your `Win64` (or `scripts` / `plugins`) folder.

2. Only remove `dinput8.dll` (or your renamed ASI loader DLL) if you do not have any other ASI mods installed.

## Building from Source

### Prerequisites

* [**Visual Studio 2022 or newer**](https://visualstudio.microsoft.com/downloads/) with the **Desktop development with C++** workload (`v143` toolset, Windows 10/11 SDK, **C++20** or newer — includes standard Windows SDK import libraries such as `d3d12.lib`, `dxgi.lib`, and `winhttp.lib`, which are linked automatically via `#pragma comment(lib, ...)`)

* [**Dumper-7**](https://github.com/Encryqed/Dumper-7) (to generate your own `CppSDK` headers for Tekken 8)

### Required Third-Party Dependencies

Place the following libraries in your project's include/library paths:

1. [**MinHook**](https://github.com/TsudaKageyu/minhook) — API hooking (`MinHook.h` + compiled `.lib`)

2. [**kiero**](https://github.com/Rebzzel/kiero) — DirectX 12 swapchain/command queue hooking (`kiero.h`, `kiero.cpp` with `KIERO_INCLUDE_D3D12` enabled)

3. [**Dear ImGui**](https://github.com/ocornut/imgui) — Overlay UI (`imgui.h`, `imgui*.cpp`, `backends/imgui_impl_win32.*`, `backends/imgui_impl_dx12.*`)

4. **Tekken 8 `CppSDK`** — Generate via Dumper-7 and place at `CppSDK/SDK/` (`Engine_classes.hpp`, `UMG_classes.hpp`, `Basic.cpp`, and `CoreUObject_functions.cpp` if required by your Dumper-7 build; `WBP_UI_Guide_Button_classes.hpp` and `WBP_UI_Replay_Info_classes.hpp` are optional and automatically detected if present)

### Build Steps

1. Create a new **Dynamic-Link Library (DLL)** project in **Visual Studio 2022 or newer** and add `dllmain.cpp` along with the required dependency source files (`kiero.cpp`, ImGui `.cpp` files, and `CppSDK/SDK/Basic.cpp`).

2. Add the include and library paths for `MinHook`, `kiero`, `Dear ImGui` (including its `backends/` folder so `imgui_impl_win32.h` and `imgui_impl_dx12.h` resolve directly), and `CppSDK` in **Project Properties -> C/C++ -> General -> Additional Include Directories** and **Linker -> General -> Additional Library Directories**.

3. Under **C/C++ -> Language**, set **C++ Language Standard** to **ISO C++20 Standard (`/std:c++20`)** (or newer).

4. Set the build configuration to **Release** and platform to **x64**.

5. Under **Configuration Properties -> General**, verify **Configuration Type** is **Dynamic Library (.dll)** and set **Target Extension** to `.asi`.

6. Press `Ctrl + Shift + B` to build `TekkenHudDisabler.asi`.

## Other Tekken 8 ASI Mods

* [**Tekken 8 Custom Player Title (ASI)**](https://github.com/corkgp/TK8-CustomTitle-ASI) — Customize P1 and P2 player titles in real time with up to 32 saved presets.
* [**Tekken 8 Tranquility (ASI)**](https://github.com/corkgp/TK8-Tranquility-ASI) — Hide player names, ranks, title plates, Tekken Prowess, win streaks, and post-match rank UI.
* [**Tekken 8 Welcome Announcer (ASI)**](https://github.com/corkgp/TK8-WelcomeAnnouncer-ASI) — Restores and plays the unused "Welcome to the King of Iron Fist Tournament" announcer voicelines on the Character Select screen.

## Credits

* [**Koenji**](https://github.com/koenjicode/TK8-HudDisabler) — Original *TK8-HudDisabler* UE4SS mod

* [**corkgp**](https://corkgp.carrd.co/) — Standalone C++ ASI port, expanded HUD/screen toggles, and ImGui menu *(built with AI assistance and tested in-game)*
