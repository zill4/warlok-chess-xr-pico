# Warlok Chess XR — Native OpenXR + Vulkan Engine (`engine/`)

Purpose-built C++20 native XR engine for **Warlok Chess XR** targeting **Samsung Galaxy XR** (Android XR) and **PICO 4 Ultra** from a single shared `arm64-v8a` OpenXR + Vulkan 1.3 binary, plus a macOS/Windows/Linux desktop XR preview (`warlok_xr_desktop`).

## Architecture

- **`engine/core/`**: Structured logging (desktop + Android logcat), typed CVar registry, and first-class silky cubic motion system (`motion.h`: 140 ms select/lift, 240 ms slides, fast-start soft-landing `OutCubic`, interruptible retarget, `ReducedMotion` support).
- **`engine/rules/`**: Compiles `Source/WarlokChess/Rules/*.cpp` directly unmodified behind a minimal C++20 UE Core shim — single source of truth shared with Unreal, pinned by golden hash `0xb37ea882` and all 155 rules/save/motion tests.
- **`engine/render/`**: Direct Vulkan 1.3 (`volk` + `VMA`) multiview forward renderer with embedded SPIR-V shaders (compiled via NDK `glslc`), 1-cascade 1024×1024 piece shadow pass, 2× transient MSAA + `VK_EXT_fragment_density_map` foveation, hardware ASTC 6×6 KTX2 texture loader, `cgltf` static & GPU-skinned mesh loader, `VkPipelineCache` persistence, and strict monster matte clamp (`warlok.FigureRoughMin=0.6`, `warlok.FigureMetalScale=0.25`).
- **`engine/xr/`**: Unified `IXrSession` implemented by `DesktopXrSession` (SDL3 + Vulkan) and `OpenXrSession` (Khronos OpenXR 1.0/1.1 + `XR_KHR_vulkan_enable2` + `XR_EXT_hand_tracking` 26 joints + `XR_EXT_hand_interaction` + `XR_FB_display_refresh_rate` + `XR_FB_foveation` + `ALPHA_BLEND` passthrough + 1.0 s non-fatal swapchain wait). Shared `HandTrackerFilter` runs tracking-space One Euro filtering, 15 cm glitch rejection, 0.40 s occlusion coast, PICO palm fallback, and pinch/grasp release debounce. Procedural 26-joint articulated glass hands replace UE EULA mannequins.
- **`engine/anim/`**: `FigureAnimator` with interruptible cubic pose-snapshot blending, 2-rate strike-synced attacks, stride-matched walks, and Ronin (`sam_5b`) fall retargeting.
- **`engine/audio/`**: `miniaudio` 48 kHz stereo mixer + 18 RAM-cached WAV SFX + 7 streaming Ogg Opus music tracks with 1.5 s crossfade.
- **`engine/ui/` & `engine/save/`**: FreeType retained dirty-flagged `UiCanvas` (0 GPU work when static, SIL OFL fonts + Symbols2 + `NotoSansSC` CJK fallback), `WarlokLoc` `.po` parser (`zh-Hans.po`), W1 worn poker card renderer, and byte-compatible `WRSV`/`WREC` v5 atomic run saves.
- **`engine/game/`**: Full today's-ruleset XR flow (`Title` -> `DeckPick` -> `Map` -> `Dialogue` -> `Duel` -> `Cashier` -> `PackReveal` -> `Summary`/`Defeat`, plus `DeckView`, `Settings`, `Credits`, `Pause`, `TablePlacement`), 5 s `XR tick` telemetry, and automated `HandSim` audit.
- **`engine/android/`**: Gradle + NDK `28.2.13676358` project bundling `libwarlok_xr.so` + Khronos `openxr_loader_for_android:1.1.43` into `universal`, `galaxyxr`, and `pico` arm64 APKs.

## Commands

```bash
# 1. Desktop build + full rules/replay/HandSim test suite
cmake -S engine -B engine/build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build engine/build
ctest --test-dir engine/build --output-on-failure

# 2. Interactive desktop XR preview (WASD lean, mouse aim, left-click pinch, Space end turn, Tab pause, F12 shot)
./engine/build/app/warlok_xr_desktop

# 3. Headless screenshot capture of all 6 XR screens
./engine/build/app/warlok_xr_desktop --capture-all engine/build/captures

# 4. Build native Android arm64 OpenXR + Vulkan APKs (universal, galaxyxr, pico)
chmod +x engine/tools/build_android.sh
engine/tools/build_android.sh all
```
