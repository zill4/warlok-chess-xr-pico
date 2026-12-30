#include "save/save_store.h"
#include "render/asset_io.h"
#include "core/log.h"
#include "core/worker.h"

#include <cstring>
#include <filesystem>
#include <memory>
#include <sstream>
#include <vector>

namespace warlok::save {

namespace {

std::string settings_path() { return warlok::io::save_dir() + "/settings.ini"; }
std::string run_path()      { return warlok::io::save_dir() + "/WarlokRun.sav"; }
std::string records_path()  { return warlok::io::save_dir() + "/WarlokRunRecords.sav"; }

// The file write of a save, on the file-writing thread: the bytes were made by the caller. One thread and one queue, so
// two saves of the same file land in the order they were asked for, and write_file_atomic's .tmp is never shared.
void queue_write(std::string path, const void* data, size_t size) {
    auto bytes = std::make_shared<std::vector<uint8_t>>(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
    warlok::core::io_worker().post([path = std::move(path), bytes] {
        if (!warlok::io::write_file_atomic(path, bytes->data(), bytes->size())) {
            WARLOK_LOG_WARN("Save: writing %s failed", path.c_str());
        }
    });
}

} // namespace

void SaveStore::flush() const {
    warlok::core::io_worker().flush();
}

bool SaveStore::load_settings(UserSettings& out) const {
    flush();
    std::vector<uint8_t> bytes;
    if (!warlok::io::read_file_abs(settings_path(), bytes)) return false;
    std::string text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    std::istringstream ss(text);
    std::string line;
    while (std::getline(ss, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        if (!v.empty() && v.back() == '\r') v.pop_back();
        try {
            if (k == "MasterVol") out.master_vol = std::stof(v);
            else if (k == "SfxVol") out.sfx_vol = std::stof(v);
            else if (k == "MusicVol") out.music_vol = std::stof(v);
            else if (k == "VoiceVol") out.voice_vol = std::stof(v);
            else if (k == "BattleScenes") out.battle_scenes = (v == "1" || v == "true");
            else if (k == "GameSpeed") out.game_speed = std::stof(v);
            else if (k == "LargeText") out.large_text = (v == "1" || v == "true");
            else if (k == "LeftHanded") out.left_handed = (v == "1" || v == "true");
            else if (k == "TipsEnabled") out.tips_enabled = (v == "1" || v == "true");
            else if (k == "ReducedMotion") out.reduced_motion = (v == "1" || v == "true");
            else if (k == "Passthrough") out.passthrough = (v == "1" || v == "true");
            else if (k == "TutorialDone") out.tutorial_done = (v == "1" || v == "true");
            else if (k == "FirstLaunchDone") out.first_launch_done = (v == "1" || v == "true");
            else if (k == "CoachTurns") out.coach_turns = std::stoi(v);
            else if (k == "TipsSeen") out.tips_seen = std::stoi(v);
            else if (k == "StartHandShown") out.start_hand_shown = (v == "1" || v == "true");
            else if (k == "Language") out.language = v;
            else if (k == "SeatHeight") out.seat_height_m = std::stof(v);
            else if (k == "SeatDist") out.seat_dist_m = std::stof(v);
            else if (k == "TableOffX") out.table_offset.x = std::stof(v);
            else if (k == "TableOffY") out.table_offset.y = std::stof(v);
            else if (k == "TableOffZ") out.table_offset.z = std::stof(v);
            else if (k == "TableYaw") out.table_yaw_deg = std::stof(v);
            else if (k == "DeskFelt") out.desk_felt_m = std::stof(v);
            else if (k == "DeskBack") out.desk_back_m = std::stof(v);
            else if (k == "FoveationSubsampled") out.foveation_subsampled = (v == "1" || v == "true");
        } catch (...) {}
    }
    return true;
}

bool SaveStore::save_settings(const UserSettings& s) const {
    if (read_only_) return true;
    std::ostringstream ss;
    ss << "[Warlok]\n"
       << "MasterVol=" << s.master_vol << "\n"
       << "SfxVol=" << s.sfx_vol << "\n"
       << "MusicVol=" << s.music_vol << "\n"
       << "VoiceVol=" << s.voice_vol << "\n"
       << "BattleScenes=" << (s.battle_scenes ? 1 : 0) << "\n"
       << "GameSpeed=" << s.game_speed << "\n"
       << "LargeText=" << (s.large_text ? 1 : 0) << "\n"
       << "LeftHanded=" << (s.left_handed ? 1 : 0) << "\n"
       << "TipsEnabled=" << (s.tips_enabled ? 1 : 0) << "\n"
       << "ReducedMotion=" << (s.reduced_motion ? 1 : 0) << "\n"
       << "Passthrough=" << (s.passthrough ? 1 : 0) << "\n"
       << "TutorialDone=" << (s.tutorial_done ? 1 : 0) << "\n"
       << "FirstLaunchDone=" << (s.first_launch_done ? 1 : 0) << "\n"
       << "CoachTurns=" << s.coach_turns << "\n"
       << "TipsSeen=" << s.tips_seen << "\n"
       << "StartHandShown=" << (s.start_hand_shown ? 1 : 0) << "\n"
       << "Language=" << s.language << "\n"
       << "SeatHeight=" << s.seat_height_m << "\n"
       << "SeatDist=" << s.seat_dist_m << "\n"
       << "TableOffX=" << s.table_offset.x << "\n"
       << "TableOffY=" << s.table_offset.y << "\n"
       << "TableOffZ=" << s.table_offset.z << "\n"
       << "TableYaw=" << s.table_yaw_deg << "\n"
       << "DeskFelt=" << s.desk_felt_m << "\n"
       << "DeskBack=" << s.desk_back_m << "\n"
       << "FoveationSubsampled=" << (s.foveation_subsampled ? 1 : 0) << "\n";
    const std::string data = ss.str();
    queue_write(settings_path(), data.data(), data.size());
    return true;
}

bool SaveStore::has_saved_run() const {
    // The disk is asked once; after a save or a clear in this session the answer is known without it (the write may still
    // be queued).
    if (run_exists_ < 0) run_exists_ = std::filesystem::exists(run_path()) ? 1 : 0;
    return run_exists_ != 0;
}

bool SaveStore::load_run(WarlokRun::FRunSave& out_save) const {
    if (!run_bytes_known_) {
        // The first ask reads the file (after the writes before it); from then on its bytes are kept here.
        flush();
        run_bytes_.clear();
        if (!warlok::io::read_file_abs(run_path(), run_bytes_)) run_bytes_.clear();
        run_bytes_known_ = true;
    }
    if (run_bytes_.empty()) return false;
    TArray<uint8> arr;
    arr.SetNum(static_cast<int32>(run_bytes_.size()));
    std::memcpy(arr.GetData(), run_bytes_.data(), run_bytes_.size());
    return WarlokRun::ReadRunSave(arr, out_save);
}

bool SaveStore::save_run(const WarlokRun::FRunSave& save) const {
    if (read_only_) return true;
    TArray<uint8> arr;
    WarlokRun::WriteRunSave(save, arr);
    run_exists_ = 1;
    run_bytes_.assign(arr.GetData(), arr.GetData() + arr.Num());
    run_bytes_known_ = true;
    queue_write(run_path(), arr.GetData(), static_cast<size_t>(arr.Num()));
    return true;
}

void SaveStore::clear_run() const {
    if (read_only_) return;
    run_exists_ = 0;
    run_bytes_.clear();
    run_bytes_known_ = true;
    // After any save still queued, so a clear can't be undone by an older write landing late.
    warlok::core::io_worker().post([path = run_path()] {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    });
}

bool SaveStore::load_records(TArray<WarlokRun::FDeckRecord>& out_rec) const {
    flush();
    std::vector<uint8_t> bytes;
    if (!warlok::io::read_file_abs(records_path(), bytes) || bytes.empty()) return false;
    TArray<uint8> arr;
    arr.SetNum(static_cast<int32>(bytes.size()));
    std::memcpy(arr.GetData(), bytes.data(), bytes.size());
    return WarlokRun::ReadRecords(arr, out_rec);
}

bool SaveStore::save_records(const TArray<WarlokRun::FDeckRecord>& rec) const {
    if (read_only_) return true;
    TArray<uint8> arr;
    WarlokRun::WriteRecords(rec, arr);
    queue_write(records_path(), arr.GetData(), static_cast<size_t>(arr.Num()));
    return true;
}

} // namespace warlok::save
