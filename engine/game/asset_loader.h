#pragma once

// Loads off the frame thread (docs/XR_PORT_AUDIT.md E4, E7, E8). In XR the frame thread carries the player's head and
// hands, so it must never wait for a file, a decoder, a painter or the GPU. Every load here is in two stages:
//
//   Stage 1, on the loader's one worker thread, touching no Vulkan object and no manager: the file is read and parsed, its
//   textures decoded to memory (a KTX2 container as it is, PNG / JPG to RGBA8), vertex and index arrays built, animation
//   clips read, card faces painted on the CPU with the worker's own FontBank.
//
//   Stage 2, on the frame thread in pump(), short and never waiting: images and buffers are created, their copies queued
//   into the next frame's own command buffer (TextureManager::submit_upload) and the result registered in the manager it
//   belongs to. pump() stops committing once it has spent the frame's budget (warlok.Load.BudgetMs).
//
// A request returns at once. The managers' own calls (TextureManager::load, MeshManager::load_glb / load_anim_clip,
// CardFaceCache::get_card_face, FontBank::load_cpu_image) keep working whatever the loader is doing: on something asked for
// here and not in yet they call back (resolve_now), and the loader commits it if stage 1 is done, waits if the worker is
// in the middle of it, or hands it back to be loaded the old blocking way if it is still queued. Nothing is ever shown
// unready. Every blocking load once the game is up is logged "WARLOK_LOAD late: <what> <ms>": none in a normal run.

#include "render/material_library.h"
#include "render/mesh.h"
#include "render/texture.h"
#include "ui/card_face.h"
#include "ui/ui_canvas.h"
#include "xr/xr_session.h"

#include "WarlokRulesCore.h"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace warlok::game {

class AssetLoader {
public:
    struct Setup {
        render::TextureManager* textures = nullptr;
        render::MeshManager* meshes = nullptr;
        const render::MaterialLibrary* materials = nullptr;   // may be null: meshes then bring no material textures
        ui::CardFaceCache* faces = nullptr;
        ui::FontBank* fonts = nullptr;                         // the frame thread's bank: page images are kept in it
        xr::IXrSession* xr = nullptr;                          // the worker registers itself with the runtime
    };

    // Now: ahead of everything asked for with Soon (what the screen being opened, or the next move, shows). Soon: in the
    // order asked. Asking again with Now moves a queued request up.
    enum class Pri { Now, Soon };

    AssetLoader() = default;
    ~AssetLoader();
    AssetLoader(const AssetLoader&) = delete;
    AssetLoader& operator=(const AssetLoader&) = delete;

    // Starts the worker and takes the managers' "not in yet" calls. From here every blocking load is logged as late.
    void init(const Setup& s);
    void shutdown();
    bool running() const { return started_; }

    // Requests. Each returns at once; asking again, or for something already loaded, costs a lookup. `hold` marks what a
    // screen must have before it opens (the duel's first pieces and cards): held_pending() counts those still out.
    void request_texture(const std::string& rel_path, bool srgb, Pri pri = Pri::Soon, bool hold = false);
    void request_material(int material, Pri pri = Pri::Soon, bool hold = false);    // the files Renderer::get_library_set loads for it
    // The .glb and, with materials, the textures of its slot materials (what Renderer::get_library_set loads at the mesh's
    // first draw). Without: a mesh that is placed but never drawn with its own look (a set card's figure).
    void request_mesh(const std::string& rel_path, Pri pri = Pri::Soon, bool hold = false, bool materials = true);
    // A mesh already loaded: the textures of the materials it is drawn with. overrides is the draw's own list
    // (DrawItem::material_overrides: one entry a submesh, -1 keeps the slot's material), or null.
    void request_mesh_materials(render::MeshId mesh, const std::vector<int>* overrides = nullptr, Pri pri = Pri::Soon, bool hold = false);
    void request_anim(const std::string& rel_path, Pri pri = Pri::Soon, bool hold = false);
    void request_rig(const std::string& rig_id, Pri pri = Pri::Soon, bool hold = false);      // SK_Mon_<rig>, its textures, its five clips
    void request_card_face(const WarlokCore::FCard& card, Pri pri = Pri::Soon, bool hold = false);
    void request_fusion_face(const TArray<WarlokCore::FCard>& cards, Pri pri = Pri::Soon, bool hold = false);
    void request_face(ui::CardFaceCache::FaceSpec spec, Pri pri = Pri::Soon, bool hold = false);   // any face by its spec (a leader's)
    void request_image(const std::string& rel_path, Pri pri = Pri::Soon, bool hold = false);  // a page's image (FontBank::load_cpu_image)

    // Once a frame on the frame thread: stage 2 for what the worker has finished, within the budget.
    void pump();
    size_t pending() const { return jobs_.size(); }      // asked for and not yet committed
    size_t held_pending() const { return held_; }
    int late_count() const;                               // blocking loads since the game came up (the "WARLOK_LOAD late" lines)
    // One line at a screen change: what was still out.
    void note_screen(const char* from, const char* to);

private:
    enum class Kind { Texture, Mesh, Anim, Face, Image };
    enum class State { Queued, Running, Done };
    struct Job {
        Kind kind = Kind::Texture;
        std::string id;                    // unique here: kind and the manager's key
        std::string path;                  // texture / mesh / anim / image: the cooked file
        bool srgb = true, astc = false;    // texture
        bool has_slots = false;            // mesh: the library's slot record, looked up on the frame thread
        std::vector<int> slot_mats;
        ui::CardFaceCache::FaceSpec face;  // face
        Pri pri = Pri::Soon;
        bool hold = false;
        State state = State::Queued;       // under m_
        // Stage 1's result: written by the worker while Running, read by the frame thread once Done.
        bool ok = false;
        float stage1_ms = 0.0f;
        render::TextureData tex;
        render::MeshData mesh;
        render::AnimClip clip;
        ui::CpuImage image;
        std::vector<std::pair<std::string, ui::CpuImage>> side_images;   // face: the card's own art, for the frame thread's bank
    };
    using JobPtr = std::shared_ptr<Job>;

    void enqueue(JobPtr job, Pri pri, bool hold);
    bool known(const std::string& id, Pri pri, bool hold);   // already asked for (raises its priority / hold), or failed before
    void worker_main();
    void stage1(Job& job, ui::FontBank& bank, bool& bank_ready, bool& bank_tried);
    void commit(const JobPtr& job, bool on_demand, float waited_ms);
    bool resolve_now(const std::string& id);                 // a manager's "not in yet" call
    const char* kind_name(Kind k) const;
    std::string label(const Job& job) const;

    Setup s_{};
    bool started_ = false;
    bool late_log_on_ = false;                               // on from the first frame recorded: start-up's own loads are not late

    // Frame thread only.
    std::unordered_map<std::string, JobPtr> jobs_;           // asked for, not yet committed
    std::unordered_set<std::string> failed_;                 // stage 1 found nothing to load: not asked for again
    std::vector<uint8_t> material_asked_;
    size_t held_ = 0;
    int on_demand_ = 0, taken_back_ = 0, committed_ = 0;
    double worker_ms_sum_ = 0.0, commit_ms_sum_ = 0.0;
    float commit_ms_max_ = 0.0f, pump_ms_max_ = 0.0f;
    float budget_ms_ = 2.0f;

    // Shared with the worker, under m_.
    mutable std::mutex m_;
    std::condition_variable cv_work_, cv_done_;
    std::deque<JobPtr> q_[2], done_;                         // by Pri
    JobPtr running_;
    bool quit_ = false;
    std::thread thread_;
};

} // namespace warlok::game
