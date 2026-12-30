#include "render/asset_io.h"
#include "core/log.h"

#include <filesystem>
#include <fstream>

#if defined(__ANDROID__)
#include <android/asset_manager.h>
#endif

namespace warlok::io {

namespace {

std::string g_cooked_root;
std::string g_repo_root;
std::string g_save_root;
std::string g_cache_root;

#if defined(__ANDROID__)
AAssetManager* g_android_assets = nullptr;
#endif

bool read_disk(const std::filesystem::path& p, std::vector<uint8_t>& out) {
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const auto sz = f.tellg();
    if (sz < 0) return false;
    out.resize(static_cast<size_t>(sz));
    f.seekg(0, std::ios::beg);
    if (sz > 0 && !f.read(reinterpret_cast<char*>(out.data()), sz)) {
        out.clear();
        return false;
    }
    return true;
}

} // namespace

void init_desktop(const std::string& cooked_root, const std::string& repo_root, const std::string& save_root) {
    g_cooked_root = cooked_root;
    g_repo_root = repo_root;
    g_save_root = save_root;
    g_cache_root = (std::filesystem::path(save_root) / "cache").string();
    std::error_code ec;
    std::filesystem::create_directories(g_save_root, ec);
    std::filesystem::create_directories(g_cache_root, ec);
}

#if defined(__ANDROID__)
void init_android(AAssetManager* asset_mgr, const std::string& internal_files_dir) {
    g_android_assets = asset_mgr;
    g_save_root = internal_files_dir + "/saves";
    g_cache_root = internal_files_dir + "/cache";
    std::error_code ec;
    std::filesystem::create_directories(g_save_root, ec);
    std::filesystem::create_directories(g_cache_root, ec);
}
#endif

bool read_asset(const std::string& rel_path, std::vector<uint8_t>& out_bytes) {
    out_bytes.clear();
#if defined(__ANDROID__)
    if (g_android_assets) {
        AAsset* asset = AAssetManager_open(g_android_assets, rel_path.c_str(), AASSET_MODE_BUFFER);
        if (asset) {
            const off_t len = AAsset_getLength(asset);
            if (len > 0) {
                out_bytes.resize(static_cast<size_t>(len));
                const int got = AAsset_read(asset, out_bytes.data(), static_cast<size_t>(len));
                AAsset_close(asset);
                return got == len;
            }
            AAsset_close(asset);
            return true;
        }
        return false;
    }
#endif
    namespace fs = std::filesystem;
    if (!g_cooked_root.empty()) {
        fs::path p = fs::path(g_cooked_root) / rel_path;
        if (fs::exists(p) && read_disk(p, out_bytes)) return true;
    }
    if (!g_repo_root.empty()) {
        fs::path p1 = fs::path(g_repo_root) / "WarlokChess" / rel_path;
        if (fs::exists(p1) && read_disk(p1, out_bytes)) return true;
        fs::path p2 = fs::path(g_repo_root) / rel_path;
        if (fs::exists(p2) && read_disk(p2, out_bytes)) return true;
    }
    return false;
}

bool read_asset_text(const std::string& rel_path, std::string& out_text) {
    std::vector<uint8_t> bytes;
    if (!read_asset(rel_path, bytes)) return false;
    out_text.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return true;
}

bool asset_exists(const std::string& rel_path) {
#if defined(__ANDROID__)
    if (g_android_assets) {
        AAsset* asset = AAssetManager_open(g_android_assets, rel_path.c_str(), AASSET_MODE_UNKNOWN);
        if (asset) {
            AAsset_close(asset);
            return true;
        }
        return false;
    }
#endif
    namespace fs = std::filesystem;
    if (!g_cooked_root.empty() && fs::exists(fs::path(g_cooked_root) / rel_path)) return true;
    if (!g_repo_root.empty() && fs::exists(fs::path(g_repo_root) / "WarlokChess" / rel_path)) return true;
    return false;
}

std::string save_dir() { return g_save_root; }
std::string cache_dir() { return g_cache_root; }

bool write_file_atomic(const std::string& abs_path, const void* data, size_t size) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dst(abs_path);
    if (dst.has_parent_path()) fs::create_directories(dst.parent_path(), ec);
    fs::path tmp = dst;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        if (size > 0) f.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
        f.flush();
        if (!f.good()) return false;
    }
    fs::rename(tmp, dst, ec);
    if (ec) {
        fs::remove(dst, ec);
        ec.clear();
        fs::rename(tmp, dst, ec);
    }
    return !ec;
}

bool read_file_abs(const std::string& abs_path, std::vector<uint8_t>& out_bytes) {
    return read_disk(std::filesystem::path(abs_path), out_bytes);
}

} // namespace warlok::io
