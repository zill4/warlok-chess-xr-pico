#pragma once

#include <cstdint>
#include <string>
#include <vector>

#if defined(__ANDROID__)
struct AAssetManager;
#endif

namespace warlok::io {

// Initialize virtual asset roots. On desktop, searches cooked assets dir + repo loose assets.
// On Android, reads directly from the APK's AAssetManager (and writes saves to filesDir).
void init_desktop(const std::string& cooked_root, const std::string& repo_root, const std::string& save_root);

#if defined(__ANDROID__)
void init_android(AAssetManager* asset_mgr, const std::string& internal_files_dir);
#endif

// Read a cooked asset relative to assets_cooked/ (e.g. "meshes/WarlokChessXR/.../SM_XRTable.glb",
// "fonts/Poppins-SemiBold.ttf", "audio/sfx/S_Move.wav", "loc/zh-Hans.po").
bool read_asset(const std::string& rel_path, std::vector<uint8_t>& out_bytes);
bool read_asset_text(const std::string& rel_path, std::string& out_text);
bool asset_exists(const std::string& rel_path);

// Persistent user directory for saves, settings INI, pipeline cache, and telemetry CSVs.
std::string save_dir();
std::string cache_dir();
bool write_file_atomic(const std::string& abs_path, const void* data, size_t size);
bool read_file_abs(const std::string& abs_path, std::vector<uint8_t>& out_bytes);

} // namespace warlok::io
