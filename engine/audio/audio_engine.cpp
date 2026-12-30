#include "audio/audio_engine.h"
#include "render/asset_io.h"
#include "core/log.h"

#include "miniaudio/miniaudio.h"
#include <opusfile.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace warlok::audio {

namespace {

constexpr uint32_t kSampleRate = 48000;

void ma_data_cb(ma_device* dev, void* output, const void* /*input*/, ma_uint32 frame_count) {
    auto* eng = static_cast<AudioEngine*>(dev->pUserData);
    float* out = static_cast<float*>(output);
    std::memset(out, 0, sizeof(float) * frame_count * 2);
    if (eng) eng->mix_frames(out, frame_count);
}

// Simple PCM16 WAV parser (48 kHz mono/stereo cooked WAVs)
bool decode_wav_mono_f32(const std::vector<uint8_t>& bytes, std::vector<float>& out) {
    if (bytes.size() < 44) return false;
    if (std::memcmp(bytes.data(), "RIFF", 4) != 0 || std::memcmp(bytes.data() + 8, "WAVE", 4) != 0) return false;

    uint16_t channels = 1;
    uint16_t bits = 16;
    size_t pos = 12;
    while (pos + 8 <= bytes.size()) {
        const char* id = reinterpret_cast<const char*>(bytes.data() + pos);
        uint32_t sz = 0;
        std::memcpy(&sz, bytes.data() + pos + 4, 4);
        pos += 8;
        if (pos + sz > bytes.size()) break;
        if (std::memcmp(id, "fmt ", 4) == 0 && sz >= 16) {
            std::memcpy(&channels, bytes.data() + pos + 2, 2);
            std::memcpy(&bits, bytes.data() + pos + 14, 2);
        } else if (std::memcmp(id, "data", 4) == 0 && bits == 16 && channels >= 1) {
            const size_t frames = sz / (2 * channels);
            out.resize(frames);
            const int16_t* pcm = reinterpret_cast<const int16_t*>(bytes.data() + pos);
            for (size_t i = 0; i < frames; ++i) {
                float sum = 0.0f;
                for (uint16_t c = 0; c < channels; ++c) sum += pcm[i * channels + c] / 32768.0f;
                out[i] = sum / channels;
            }
            return true;
        }
        pos += (sz + 1u) & ~1u;
    }
    return false;
}

} // namespace

void AudioEngine::MusicStream::close() {
    if (opus) {
        op_free(opus);
        opus = nullptr;
    }
    opus_bytes.clear();
    track_id.clear();
    total_pcm = 0;
    gain = 0.0f;
    target_gain = 0.0f;
    active = false;
    loop_triggered = false;
}

AudioEngine::~AudioEngine() {
    shutdown();
}

bool AudioEngine::init(bool silent_headless) {
    headless_ = silent_headless;
    if (headless_) {
        initialized_ = true;
        preload_sfx();
        return true;
    }

    auto* dev = new ma_device{};
    ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
    cfg.playback.format = ma_format_f32;
    cfg.playback.channels = 2;
    cfg.sampleRate = kSampleRate;
    cfg.dataCallback = ma_data_cb;
    cfg.pUserData = this;

    if (ma_device_init(nullptr, &cfg, dev) != MA_SUCCESS) {
        delete dev;
        WARLOK_LOG_WARN("AudioEngine: could not open playback device; continuing muted");
        headless_ = true;
        initialized_ = true;
        preload_sfx();
        return true;
    }
    if (ma_device_start(dev) != MA_SUCCESS) {
        ma_device_uninit(dev);
        delete dev;
        headless_ = true;
        initialized_ = true;
        preload_sfx();
        return true;
    }

    ma_device_ = dev;
    initialized_ = true;
    preload_sfx();
    WARLOK_LOG_INFO("AudioEngine initialized (48 kHz stereo, %zu SFX loaded)", sfx_bank_.size());
    return true;
}

void AudioEngine::shutdown() {
    if (!initialized_) return;
    if (ma_device_) {
        auto* dev = static_cast<ma_device*>(ma_device_);
        ma_device_uninit(dev);
        delete dev;
        ma_device_ = nullptr;
    }
    std::lock_guard<std::mutex> lock(mix_mutex_);
    music_slots_[0].close();
    music_slots_[1].close();
    sfx_bank_.clear();
    initialized_ = false;
}

void AudioEngine::preload_sfx() {
    static const char* kSfxIds[] = {
        "S_Bind", "S_CardPlace", "S_Clash", "S_Coin", "S_Damage", "S_Defeat",
        "S_Fusion", "S_Heal", "S_Move", "S_SlotsSpin", "S_SlotsStop", "S_Summon",
        "S_Trap", "S_TurnChange", "S_UIBack", "S_UIConfirm", "S_UITick", "S_Victory"
    };
    for (const char* id : kSfxIds) {
        std::vector<uint8_t> bytes;
        if (!warlok::io::read_asset(std::string("audio/sfx/") + id + ".wav", bytes)) {
            if (!warlok::io::read_asset(std::string("Art/Audio/") + id + ".wav", bytes)) continue;
        }
        SfxBuffer sb;
        if (decode_wav_mono_f32(bytes, sb.samples)) {
            sfx_bank_[id] = std::move(sb);
        }
    }
}

void AudioEngine::play_sfx(const std::string& sfx_id, float volume, float pitch) {
    if (!initialized_) return;
    auto it = sfx_bank_.find(sfx_id);
    if (it == sfx_bank_.end() || it->second.samples.empty()) return;

    std::lock_guard<std::mutex> lock(mix_mutex_);
    for (auto& v : voices_) {
        if (!v.active) {
            v.buf = &it->second;
            v.cursor = 0.0;
            v.rate = std::clamp(pitch, 0.5f, 2.0f);
            v.gain = std::clamp(volume, 0.0f, 2.0f);
            v.active = true;
            return;
        }
    }
    // Steal voice 0 if all 32 busy
    voices_[0] = { &it->second, 0.0, std::clamp(pitch, 0.5f, 2.0f), std::clamp(volume, 0.0f, 2.0f), true };
}

bool AudioEngine::open_music_stream(MusicStream& ms, const std::string& track_id) {
    ms.close();
    if (!warlok::io::read_asset("audio/music/" + track_id + ".opus", ms.opus_bytes) || ms.opus_bytes.empty()) {
        return false;
    }
    int err = 0;
    ms.opus = op_open_memory(ms.opus_bytes.data(), ms.opus_bytes.size(), &err);
    if (!ms.opus) {
        ms.opus_bytes.clear();
        return false;
    }
    ms.track_id = track_id;
    ms.total_pcm = static_cast<int64_t>(op_pcm_total(ms.opus, -1));
    ms.loop_triggered = false;
    ms.active = true;
    return true;
}

void AudioEngine::play_music(const std::string& track_id, float fade_sec) {
    if (!initialized_) return;
    if (track_id == current_track_id_) return;
    current_track_id_ = track_id;

    std::lock_guard<std::mutex> lock(mix_mutex_);
    const float rate = 1.0f / std::max(fade_sec, 0.05f);
    // Fade out current slot
    music_slots_[active_music_slot_].target_gain = 0.0f;
    music_slots_[active_music_slot_].fade_rate = rate;

    if (track_id.empty()) return;

    const int next_slot = 1 - active_music_slot_;
    if (open_music_stream(music_slots_[next_slot], track_id)) {
        music_slots_[next_slot].gain = 0.0f;
        music_slots_[next_slot].target_gain = 1.0f;
        music_slots_[next_slot].fade_rate = rate;
        active_music_slot_ = next_slot;
    }
}

void AudioEngine::set_master_volume(float v) { master_vol_.store(std::clamp(v, 0.0f, 1.0f)); }
void AudioEngine::set_sfx_volume(float v) { sfx_vol_.store(std::clamp(v, 0.0f, 1.0f)); }
void AudioEngine::set_music_volume(float v) { music_vol_.store(std::clamp(v, 0.0f, 1.0f)); }

void AudioEngine::mix_frames(float* out_stereo, uint32_t frame_count) {
    std::lock_guard<std::mutex> lock(mix_mutex_);
    const float mvol = master_vol_.load();
    const float svol = sfx_vol_.load() * mvol;
    const float muvol = music_vol_.load() * mvol;
    const float dt_per_frame = 1.0f / static_cast<float>(kSampleRate);

    // 1. Mix streaming Opus music slots (1.5 s track crossfade + 4.0 s self-overlap seamless loop!)
    float tmp[1024];
    for (int s = 0; s < 2; ++s) {
        auto& ms = music_slots_[s];
        if (!ms.active || !ms.opus) continue;

        // Trigger 4.0 s self-overlap crossfade onto the other slot when approaching track end
        constexpr int64_t kLoopOverlapSamples = static_cast<int64_t>(kSampleRate) * 4;
        if (s == active_music_slot_ && !ms.loop_triggered && ms.target_gain > 0.5f &&
            ms.total_pcm > kLoopOverlapSamples * 2) {
            const int64_t pos = static_cast<int64_t>(op_pcm_tell(ms.opus));
            if (pos >= ms.total_pcm - kLoopOverlapSamples) {
                const int other = 1 - s;
                if (!music_slots_[other].active && open_music_stream(music_slots_[other], ms.track_id)) {
                    ms.loop_triggered = true;
                    ms.target_gain = 0.0f;
                    ms.fade_rate = 1.0f / 4.0f;
                    music_slots_[other].gain = 0.0f;
                    music_slots_[other].target_gain = 1.0f;
                    music_slots_[other].fade_rate = 1.0f / 4.0f;
                    active_music_slot_ = other;
                }
            }
        }

        uint32_t done = 0;
        while (done < frame_count) {
            const uint32_t chunk = std::min<uint32_t>(frame_count - done, 512);
            int got = op_read_float_stereo(ms.opus, tmp, static_cast<int>(chunk * 2));
            if (got == 0) {
                if (ms.loop_triggered) {
                    ms.close();
                    break;
                }
                op_pcm_seek(ms.opus, 0);
                got = op_read_float_stereo(ms.opus, tmp, static_cast<int>(chunk * 2));
                if (got <= 0) break;
            } else if (got < 0) {
                break;
            }
            for (int i = 0; i < got; ++i) {
                if (ms.gain < ms.target_gain) {
                    ms.gain = std::min(ms.target_gain, ms.gain + ms.fade_rate * dt_per_frame);
                } else if (ms.gain > ms.target_gain) {
                    ms.gain = std::max(ms.target_gain, ms.gain - ms.fade_rate * dt_per_frame);
                }
                const float g = ms.gain * muvol;
                out_stereo[(done + i) * 2 + 0] += tmp[i * 2 + 0] * g;
                out_stereo[(done + i) * 2 + 1] += tmp[i * 2 + 1] * g;
            }
            done += static_cast<uint32_t>(got);
        }
        if (ms.active && ms.target_gain <= 0.0001f && ms.gain <= 0.0001f) {
            ms.close();
        }
    }

    // 2. Mix active one-shot SFX voices
    for (auto& v : voices_) {
        if (!v.active || !v.buf) continue;
        const auto& smp = v.buf->samples;
        const double max_idx = static_cast<double>(smp.size());
        const float g = v.gain * svol;
        for (uint32_t i = 0; i < frame_count; ++i) {
            const size_t i0 = static_cast<size_t>(v.cursor);
            if (i0 >= smp.size()) {
                v.active = false;
                break;
            }
            const size_t i1 = std::min(i0 + 1, smp.size() - 1);
            const float frac = static_cast<float>(v.cursor - static_cast<double>(i0));
            const float sample = (smp[i0] + (smp[i1] - smp[i0]) * frac) * g;
            out_stereo[i * 2 + 0] += sample;
            out_stereo[i * 2 + 1] += sample;
            v.cursor += v.rate;
            if (v.cursor >= max_idx) {
                v.active = false;
                break;
            }
        }
    }

    // Soft limiter
    for (uint32_t i = 0; i < frame_count * 2; ++i) {
        out_stereo[i] = std::clamp(out_stereo[i], -0.98f, 0.98f);
    }
}

} // namespace warlok::audio
