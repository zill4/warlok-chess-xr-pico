# Third-Party Libraries (`engine/third_party/`)

All runtime and build dependencies of the Warlok Chess XR native engine use permissive licenses compatible with shipping commercial Android/XR and desktop builds.

| Library | Version | License | Role |
|---|---|---|---|
| **volk** (`volk/`) | `vulkan-sdk-1.4.304.0` | MIT | Dynamic Vulkan 1.3 meta-loader |
| **VulkanMemoryAllocator** (`vma/`) | `v3.2.1` | MIT | GPU memory allocator |
| **cgltf** (`cgltf/`) | `v1.14` | MIT | glTF 2.0 / GLB mesh, skin, and animation loader |
| **stb_image / stb_image_write** (`stb/`) | pinned `nothings/stb` | MIT / Public Domain | PNG/JPG decoding & desktop screenshot writing |
| **miniaudio** (`miniaudio/`) | `0.11.22` | MIT-0 / Public Domain | Cross-platform 48 kHz audio mixer (AAudio on Android, CoreAudio on macOS) |
| **nlohmann/json** (`nlohmann/`) | `v3.11.3` | MIT | Asset manifest, material parameters, and replay/telemetry JSON |
| **OpenXR-SDK headers & Android Loader** (`openxr/` + Maven `openxr_loader_for_android`) | `1.1.43` | Apache-2.0 | Khronos OpenXR 1.0/1.1 API & universal/Galaxy XR Android runtime broker |
| **PICO OpenXR SDK Loader & Headers** (`pico_openxr/`) | `6.0.0` | Apache-2.0 OR MIT + PICO SDK (`pico_openxr/LICENSE`, `NOTICE.txt`) | Official PICO OpenXR SDK 6.0.0 loader (`libopenxr_loader.so`) and `XR_PICO_*` headers for the `pico` flavor |
| **GLM** | `1.0.1` / `1.0.3` | MIT | Vector, matrix, and quaternion math |
| **FreeType** | `2.13.3` / `2.15.0` | FreeType License (BSD-style) | Crisp runtime glyph rasterization for dynamic font atlas |
| **libogg / libopus / opusfile** | `1.3.5` / `1.5.2` / `0.12` | BSD-3-Clause | Streaming 48 kHz Ogg Opus music decoding |
| **SDL3** (desktop preview only) | `3.4.x` | Zlib | Desktop XR preview window & mouse/keyboard input |
| **MoltenVK** (macOS preview only) | `1.4.x` | Apache-2.0 | Vulkan-on-Metal portability layer for macOS preview |
| **Noto Sans Symbols 2 & Noto Sans SC** (cooked fonts) | Google Fonts | SIL OFL 1.1 | Card suit symbols (`♠♥♦♣★▲●`) and Simplified Chinese fallback (`zh-Hans.po`) |
| **ARM astc-encoder** (offline cook tool only, not shipped) | `5.3.0` | Apache-2.0 | Offline ASTC 4×4 / 6×6 KTX2 texture compression |
