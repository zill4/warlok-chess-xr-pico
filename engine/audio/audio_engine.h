#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

struct OggOpusFile;

namespace warlok::audio {

// 48 kHz stereo mixer (miniaudio CoreAudio/AAudio) + 18 RAM-cached SFX WAVs +
// 7 streaming Ogg Opus music tracks with 1.5 s crossfade & 4.0 s self-overlap loop.
class AudioEngine {
public:
    AudioEngine() = default;
    ~AudioEngine();

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    bool init(bool silent_headless = false);
    void shutdown();

    // Load all 18 Warlok SFX into RAM ("audio/sfx/S_*.wav").
    void preload_sfx();

    // Fire a one-shot SFX by id (e.g. "S_Move", "S_CardPlace", "S_Clash", "S_UITick").
    void play_sfx(const std::string& sfx_id, float volume = 1.0f, float pitch = 1.0f);

    // Switch music track with exact 1.5 s crossfade ("MUS_Title", "MUS_Cashier", "MUS_DuelKeep",
    // "MUS_DuelChateau", "MUS_DuelTower", "MUS_Boss", "MUS_Match"). Empty stops music smoothly.
    void play_music(const std::string& track_id, float fade_sec = 1.5f);

    void set_master_volume(float v);
    void set_sfx_volume(float v);
    void set_music_volume(float v);
    float master_volume() const { return master_vol_.load(); }
    float sfx_volume() const { return sfx_vol_.load(); }
    float music_volume() const { return music_vol_.load(); }

    // Internal callback from miniaudio thread
    void mix_frames(float* out_stereo, uint32_t frame_count);

private:
    struct SfxBuffer {
        std::vector<float> samples; // 48 kHz mono float
    };

    struct ActiveVoice {
        const SfxBuffer* buf = nullptr;
        double cursor = 0.0;
        double rate = 1.0;
        float gain = 1.0f;
        bool active = false;
    };

    struct MusicStream {
        std::string track_id;
        std::vector<uint8_t> opus_bytes;
        OggOpusFile* opus = nullptr;
        int64_t total_pcm = 0;
        float gain = 0.0f;
        float target_gain = 0.0f;
        float fade_rate = 0.67f;
        bool active = false;
        bool loop_triggered = false;
        void close();
    };

    bool open_music_stream(MusicStream& ms, const std::string& track_id);

    void* ma_device_ = nullptr; // ma_device* heap-allocated to avoid exposing miniaudio.h in header
    bool initialized_ = false;
    bool headless_ = false;

    std::atomic<float> master_vol_{0.5f};
    std::atomic<float> sfx_vol_{0.90f};
    std::atomic<float> music_vol_{0.55f};

    std::unordered_map<std::string, SfxBuffer> sfx_bank_;
    std::mutex mix_mutex_;
    ActiveVoice voices_[32]{};
    MusicStream music_slots_[2]{};
    int active_music_slot_ = 0;
    std::string current_track_id_;
};

} // namespace warlok::audio
