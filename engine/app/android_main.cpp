#if defined(__ANDROID__)

#include <android/configuration.h>
#include "audio/audio_engine.h"
#include "core/cvar.h"
#include "core/log.h"
#include "core/worker.h"
#include "game/warlok_xr_game.h"
#include "render/asset_io.h"
#include "render/mesh.h"
#include "render/renderer.h"
#include "render/texture.h"
#include "render/vk_context.h"
#include "rules/rules_cvars.h"
#include "xr/openxr_session.h"

#include <android/native_activity.h>
#include <android_native_app_glue.h>
#include <jni.h>
#include <sys/system_properties.h>

#include <atomic>
#include <thread>
#include <chrono>
#include <algorithm>
#include <cstdio>
#include <mutex>
#include <queue>
#include <string>

namespace {

std::mutex g_cmd_mutex;
std::queue<std::string> g_pending_cmds;
std::atomic<bool> g_app_resumed{false};
std::atomic<bool> g_hand_perm_granted{false};

void register_xr_cvars() {
    auto& reg = warlok::core::CVarRegistry::instance();
    reg.register_float("warlok.FigureRoughMin", 0.60f, "Minimum roughness clamp for monster figures");
    reg.register_float("warlok.FigureMetalScale", 0.25f, "Metallic scale clamp for monster figures");
    reg.register_float("warlok.XR.BoardCm", 40.0f, "XR tabletop board width in cm");
    reg.register_float("warlok.XR.RefreshHz", 72.0f, "Requested OpenXR display refresh rate");
    warlok::rules::register_balance_cvars();
}

void on_app_cmd(struct android_app* app, int32_t cmd) {
    switch (cmd) {
        case APP_CMD_RESUME:
            g_app_resumed.store(true);
            break;
        case APP_CMD_PAUSE:
            g_app_resumed.store(false);
            // The saves' file writes run on the file-writing thread (core/worker.h, E16): every save asked for so far is
            // on disk before the activity is paused, since a paused app can be killed without another word.
            warlok::core::io_worker().flush();
            break;
        default:
            break;
    }
    (void)app;
}

} // namespace

// JNI entrypoint called by WarlokXrActivity's BroadcastReceiver for live adb console commands
// (e.g. adb shell am broadcast -a com.crispcode.warlokchessxr.CMD --es cmd "csvprofile start")
extern "C" JNIEXPORT void JNICALL
Java_com_crispcode_warlokchessxr_WarlokXrActivity_nativeExecCommand(JNIEnv* env, jobject /*thiz*/, jstring jcmd) {
    if (!jcmd) return;
    const char* s = env->GetStringUTFChars(jcmd, nullptr);
    if (s) {
        std::lock_guard<std::mutex> lock(g_cmd_mutex);
        g_pending_cmds.emplace(s);
        env->ReleaseStringUTFChars(jcmd, s);
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_crispcode_warlokchessxr_WarlokXrActivity_nativeSetHandTrackingAllowed(JNIEnv* /*env*/, jobject /*thiz*/, jboolean granted) {
    g_hand_perm_granted.store(granted == JNI_TRUE);
    WARLOK_LOG_INFO("WARLOK_XR_PERMISSION jni_granted=%d", granted == JNI_TRUE ? 1 : 0);
}

void android_main(struct android_app* app) {
    WARLOK_LOG_INFO("=== Warlok Chess XR Native Android OpenXR + Vulkan Starting ===");
    app->onAppCmd = on_app_cmd;

    register_xr_cvars();

    std::string internal_dir = app->activity->internalDataPath ? app->activity->internalDataPath : "/data/local/tmp/warlok";
    warlok::io::init_android(app->activity->assetManager, internal_dir);

    // The log goes where pico-cli can pull it (Android/data/<pkg>/files, as Unreal's Saved/Logs did), and the last session's
    // stays as WarlokChess-prev.log. A release build's internal files can't be read from the host, and logcat on a PICO rolls
    // over within minutes (playtest 27: the duel's log was lost both ways).
    const std::string ext_dir = app->activity->externalDataPath ? app->activity->externalDataPath : internal_dir;
    const std::string log_path = ext_dir + "/WarlokChess.log";
    std::rename(log_path.c_str(), (ext_dir + "/WarlokChess-prev.log").c_str());
    FILE* log_fp = std::fopen(log_path.c_str(), "w");
    if (!log_fp) log_fp = std::fopen((internal_dir + "/WarlokChess.log").c_str(), "w");
    if (log_fp) warlok::log::set_file(log_fp);
    WARLOK_LOG_INFO("Log file: %s", log_fp ? log_path.c_str() : "(none)");

    warlok::render::VkContext vk_ctx;
    warlok::xr::OpenXrSession xr_session;
    // The eye images' subsampled layout (WARLOK_XR_FOVEATION subsampled in the log) is settled when the swapchain is made,
    // inside init_android, before the game and its console exist. Two switches reach it here, neither needing a rebuild:
    // the settings file's FoveationSubsampled (the console's "warlok.XR.FoveationSubsampled 0" writes it, for the next
    // launch), and the system property debug.warlok.foveation_subsampled=0 (setprop from a shell), for a headset on which
    // the app can't get as far as its console.
    constexpr VkSampleCountFlagBits kEyeSamples = VK_SAMPLE_COUNT_2_BIT;
    {
        warlok::save::UserSettings boot;
        warlok::save::SaveStore().load_settings(boot);
        char prop[PROP_VALUE_MAX] = { 0 };
        __system_property_get("debug.warlok.foveation_subsampled", prop);
        WARLOK_LOG_INFO("WARLOK_XR_FOVEATION subsampled switch: settings FoveationSubsampled=%d, debug.warlok.foveation_subsampled='%s'",
                        boot.foveation_subsampled ? 1 : 0, prop);
        xr_session.set_foveation_subsampled(boot.foveation_subsampled && prop[0] != '0', kEyeSamples);
    }
    if (!xr_session.init_android(app->activity->vm, app->activity->clazz, vk_ctx)) {
        WARLOK_LOG_ERROR("OpenXrSession::init_android failed — exiting cleanly");
        return;
    }

    warlok::render::TextureManager tex_mgr;
    warlok::render::MeshManager mesh_mgr;
    warlok::render::Renderer renderer;
    warlok::audio::AudioEngine audio;

    // Foveation (XR_FB_foveation_vulkan): the main pass takes the runtime's density maps when the swapchain has them, and
    // makes its own attachments subsampled when the swapchain's images are.
    renderer.set_fragment_density_map(xr_session.fragment_density_map(), xr_session.foveation_subsampled());
    if (!tex_mgr.init(&vk_ctx) ||
        !mesh_mgr.init(&vk_ctx, &tex_mgr) ||
        !renderer.init(&vk_ctx, &tex_mgr, &mesh_mgr, xr_session.color_format(),
                       xr_session.eye_width(), xr_session.eye_height(),
                       2, kEyeSamples)) {
        WARLOK_LOG_ERROR("Failed to initialize Vulkan multiview renderer on Android");
        xr_session.shutdown();
        return;
    }
    audio.init(false);

    warlok::game::WarlokXrGame game;
    {
        // The system's language and country ("zh" + "CN"), for the game's first launch.
        char lang[3] = { 0 }, country[3] = { 0 };
        if (app->config) { AConfiguration_getLanguage(app->config, lang); AConfiguration_getCountry(app->config, country); }
        std::string sys_lang = lang;
        if (country[0]) sys_lang += std::string("-") + country;
        game.set_system_language(sys_lang);
    }
    if (!game.init(&renderer, &tex_mgr, &mesh_mgr, &audio, &xr_session)) {
        WARLOK_LOG_ERROR("Failed to initialize WarlokXrGame on Android");
        renderer.shutdown();
        xr_session.shutdown();
        return;
    }

    warlok::xr::XrFrameInput fi{};
    while (app->destroyRequested == 0) {
        int events = 0;
        struct android_poll_source* source = nullptr;
        const int timeout_ms = g_app_resumed.load() ? 0 : 16;
        while (ALooper_pollOnce(timeout_ms, nullptr, &events, reinterpret_cast<void**>(&source)) >= 0) {
            if (source) source->process(app, source);
            if (app->destroyRequested != 0) break;
        }
        if (app->destroyRequested != 0) break;

        // Dispatch queued adb BroadcastReceiver console commands
        {
            std::lock_guard<std::mutex> lock(g_cmd_mutex);
            while (!g_pending_cmds.empty()) {
                game.exec_command(g_pending_cmds.front());
                g_pending_cmds.pop();
            }
        }

        if (g_hand_perm_granted.load()) {
            static bool s_synced = false;
            if (!s_synced) {
                xr_session.set_hand_tracking_allowed(true);
                s_synced = true;
            }
        }

        // The frame against the wall clock. The game's own dt is the runtime's predicted display time, which says nothing of
        // a stall: playtest 27's log had 5 s of game time take 10 s on the title, and 6 s with no frame as a duel loaded.
        // wait = xrWaitFrame, the poses and the swapchain image; game = the tick and its draws; submit = recording, the
        // queue and xrEndFrame.
        using wall_clock = std::chrono::steady_clock;
        auto ms_between = [](wall_clock::time_point a, wall_clock::time_point b) {
            return std::chrono::duration<float, std::milli>(b - a).count();
        };
        struct WallStats {
            wall_clock::time_point window_start = wall_clock::now(), last_end = wall_clock::now();
            int loops = 0, rendered = 0, stalls = 0, stall_lines = 0;
            double wait_sum = 0, game_sum = 0, submit_sum = 0;
            float wait_max = 0, game_max = 0, submit_max = 0, frame_max = 0;
        };
        static WallStats ws;
        const auto t0 = wall_clock::now();
        if (!xr_session.begin_frame(fi) || fi.quit_requested) break;
        const auto t1 = wall_clock::now();
        auto t2 = t1;
        if (fi.should_render) {
            game.tick_and_render(fi);
            t2 = wall_clock::now();
        }
        // A frame that was begun is always ended, drawn or not (with no layers when not): leaving it open makes the runtime
        // discard it at the next xrBeginFrame.
        xr_session.submit_and_end_frame(renderer);
        const auto t3 = wall_clock::now();
        if (!fi.session_running) std::this_thread::sleep_for(std::chrono::milliseconds(20));   // headset off: don't spin a core

        ++ws.loops;
        if (fi.should_render) {
            ++ws.rendered;
            const float wait_ms = ms_between(t0, t1), game_ms = ms_between(t1, t2), submit_ms = ms_between(t2, t3);
            const float frame_ms = ms_between(ws.last_end, t3);
            ws.wait_sum += wait_ms; ws.game_sum += game_ms; ws.submit_sum += submit_ms;
            ws.wait_max = std::max(ws.wait_max, wait_ms); ws.game_max = std::max(ws.game_max, game_ms);
            ws.submit_max = std::max(ws.submit_max, submit_ms); ws.frame_max = std::max(ws.frame_max, frame_ms);
            if (frame_ms > 60.0f && ws.rendered > 1) {
                ++ws.stalls;
                if (ws.stall_lines++ < 8) {
                    WARLOK_LOG_WARN("XR STALL %.0f ms on %s: wait %.0f, game %.0f, submit %.0f ms", frame_ms, game.screen_name(), wait_ms, game_ms, submit_ms);
                }
            }
        }
        ws.last_end = t3;
        const float window_ms = ms_between(ws.window_start, t3);
        if (window_ms >= 5000.0f) {
            const int n = std::max(1, ws.rendered);
            WARLOK_LOG_INFO("XR wall %.1f s on %s: %d frames drawn (%.1f fps real), %d loops not drawn; mean/max ms: wait %.1f/%.0f, game %.1f/%.0f, submit %.1f/%.0f; longest frame %.0f ms, %d stalls over 60 ms",
                            window_ms / 1000.0f, game.screen_name(), ws.rendered, ws.rendered * 1000.0f / window_ms, ws.loops - ws.rendered,
                            ws.wait_sum / n, ws.wait_max, ws.game_sum / n, ws.game_max, ws.submit_sum / n, ws.submit_max, ws.frame_max, ws.stalls);
            ws = WallStats{};
        }
    }

    WARLOK_LOG_INFO("=== Warlok Chess XR Shutting Down Cleanly ===");
    game.shutdown();
    audio.shutdown();
    renderer.shutdown();
    mesh_mgr.shutdown();
    tex_mgr.shutdown();
    xr_session.shutdown();
    if (log_fp) {
        warlok::log::set_file(nullptr);
        std::fclose(log_fp);
    }
    ANativeActivity_finish(app->activity);
}

#endif
