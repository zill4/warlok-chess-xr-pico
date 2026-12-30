#include "game/asset_loader.h"

#include "anim/figure_animator.h"
#include "core/cvar.h"
#include "core/log.h"
#include "render/library_textures.h"

#include <algorithm>

namespace warlok::game {

namespace {

using clock_type = std::chrono::steady_clock;

float ms_since(clock_type::time_point t0) {
    return std::chrono::duration<float, std::milli>(clock_type::now() - t0).count();
}

// Texture and face bytes committed in one frame, at most (one commit always goes): 8 MB is two card faces, or a dozen
// of the headset's ASTC textures; a desktop's 16 MB RGBA8 texture goes alone.
constexpr size_t kUploadBytesAFrame = 8u << 20;

} // namespace

AssetLoader::~AssetLoader() {
    shutdown();
}

void AssetLoader::init(const Setup& s) {
    if (started_) return;
    s_ = s;
    auto& reg = core::CVarRegistry::instance();
    if (!reg.find("warlok.Load.BudgetMs")) {
        reg.register_float("warlok.Load.BudgetMs", budget_ms_,
                           "Frame-thread milliseconds a frame spent committing assets the load worker finished", &budget_ms_);
    }
    {
        std::lock_guard<std::mutex> lock(m_);
        quit_ = false;
    }
    thread_ = std::thread([this] { worker_main(); });
    started_ = true;

    // The managers ask here about anything that is not in yet, and log a load they have to do themselves as late.
    if (s_.textures) s_.textures->set_miss_hook([this](const std::string& key) { return resolve_now("tex:" + key); });
    if (s_.meshes) s_.meshes->set_miss_hook([this](const std::string& path, bool anim) { return resolve_now((anim ? "anim:" : "mesh:") + path); });
    if (s_.faces) s_.faces->set_miss_hook([this](const std::string& key) { return resolve_now("face:" + key); });
    if (s_.fonts) s_.fonts->set_miss_hook([this](const std::string& path) { return resolve_now("img:" + path); });
    late_log_on_ = false;
    WARLOK_LOG_INFO("WARLOK_LOAD worker started: stage 2 budget %.1f ms a frame (warlok.Load.BudgetMs) and %zu MB of uploads a frame", budget_ms_,
                    kUploadBytesAFrame >> 20);
}

void AssetLoader::shutdown() {
    if (!started_) return;
    if (s_.textures) { s_.textures->set_miss_hook({}); s_.textures->set_late_log(false); }
    if (s_.meshes) { s_.meshes->set_miss_hook({}); s_.meshes->set_late_log(false); }
    if (s_.faces) { s_.faces->set_miss_hook({}); s_.faces->set_late_log(false); }
    if (s_.fonts) { s_.fonts->set_miss_hook({}); s_.fonts->set_late_log(false); }
    {
        std::lock_guard<std::mutex> lock(m_);
        quit_ = true;
    }
    cv_work_.notify_all();
    if (thread_.joinable()) thread_.join();
    started_ = false;
    const int n = std::max(1, committed_);
    WARLOK_LOG_INFO("WARLOK_LOAD total: %d requests committed (worker %.0f ms, frame thread %.1f ms, mean commit %.2f ms, longest %.2f ms, longest pump %.2f ms), "
                    "%d on demand, %d taken back, %d late, %zu never committed",
                    committed_, worker_ms_sum_, commit_ms_sum_, commit_ms_sum_ / n, commit_ms_max_, pump_ms_max_, on_demand_, taken_back_, late_count(), jobs_.size());
    std::lock_guard<std::mutex> lock(m_);
    for (auto& q : q_) q.clear();
    done_.clear();
    running_.reset();
    jobs_.clear();
    held_ = 0;
}

int AssetLoader::late_count() const {
    return log::late_load_count().load();
}

const char* AssetLoader::kind_name(Kind k) const {
    switch (k) {
        case Kind::Texture: return "texture";
        case Kind::Mesh:    return "mesh";
        case Kind::Anim:    return "anim";
        case Kind::Face:    return "face";
        case Kind::Image:   return "image";
    }
    return "?";
}

std::string AssetLoader::label(const Job& job) const {
    return std::string(kind_name(job.kind)) + " " + (job.kind == Kind::Face ? job.face.key : job.path);
}

// Already asked for (its priority and hold are raised to this request's) or known to have nothing to load.
bool AssetLoader::known(const std::string& id, Pri pri, bool hold) {
    if (failed_.count(id)) return true;
    auto it = jobs_.find(id);
    if (it == jobs_.end()) return false;
    Job& job = *it->second;
    if (hold && !job.hold) { job.hold = true; ++held_; }
    if (static_cast<int>(pri) < static_cast<int>(job.pri)) {
        std::lock_guard<std::mutex> lock(m_);
        auto& from = q_[static_cast<int>(job.pri)];
        job.pri = pri;
        if (job.state == State::Queued) {
            auto q = std::find(from.begin(), from.end(), it->second);
            if (q != from.end()) {
                from.erase(q);
                q_[static_cast<int>(pri)].push_back(it->second);
            }
        }
    }
    return true;
}

void AssetLoader::enqueue(JobPtr job, Pri pri, bool hold) {
    job->pri = pri;
    job->hold = hold;
    if (hold) ++held_;
    jobs_.emplace(job->id, job);
    {
        std::lock_guard<std::mutex> lock(m_);
        q_[static_cast<int>(pri)].push_back(std::move(job));
    }
    cv_work_.notify_one();
}

void AssetLoader::request_texture(const std::string& rel_path, bool srgb, Pri pri, bool hold) {
    if (!started_ || !s_.textures || rel_path.empty()) return;
    const std::string key = render::TextureManager::file_key(rel_path, srgb);
    if (s_.textures->find_cached(key) != render::kInvalidTexture) return;
    const std::string id = "tex:" + key;
    if (known(id, pri, hold)) return;
    auto job = std::make_shared<Job>();
    job->kind = Kind::Texture;
    job->id = id;
    job->path = rel_path;
    job->srgb = srgb;
    job->astc = s_.textures->astc_ok();
    enqueue(std::move(job), pri, hold);
}

void AssetLoader::request_material(int material, Pri pri, bool hold) {
    if (!started_ || !s_.materials || material < 0) return;
    const render::MaterialDef* def = s_.materials->get(material);
    if (!def) return;
    // Asked once at this priority or better: afterwards its textures are in, on their way, or not there.
    const size_t idx = static_cast<size_t>(material);
    if (material_asked_.size() <= idx) material_asked_.resize(std::max(idx + 1, s_.materials->size()), 0);
    const uint8_t level = pri == Pri::Now ? 2 : 1;   // bits 0-1: the best priority asked at; bit 2: asked with hold
    uint8_t& asked = material_asked_[idx];
    if ((asked & 3) >= level && (!hold || (asked & 4))) return;
    asked = static_cast<uint8_t>(std::max<uint8_t>(asked & 3, level) | (asked & 4) | (hold ? 4 : 0));
    std::vector<render::LibTextureRef> refs;
    render::library_material_textures(*def, refs);
    for (const auto& r : refs) request_texture(r.path, r.srgb, pri, hold);
}

void AssetLoader::request_mesh(const std::string& rel_path, Pri pri, bool hold, bool materials) {
    if (!started_ || !s_.meshes || rel_path.empty()) return;
    const std::vector<int>* slots = s_.materials ? s_.materials->mesh_slots(rel_path) : nullptr;
    if (s_.meshes->find_cached(rel_path) == render::kInvalidMesh) {
        const std::string id = "mesh:" + rel_path;
        if (!known(id, pri, hold)) {
            auto job = std::make_shared<Job>();
            job->kind = Kind::Mesh;
            job->id = id;
            job->path = rel_path;
            if (slots) { job->has_slots = true; job->slot_mats = *slots; }
            enqueue(std::move(job), pri, hold);
        }
    }
    // What Renderer::get_library_set would load at the mesh's first draw.
    if (slots && materials) for (int m : *slots) request_material(m, pri, hold);
}

void AssetLoader::request_mesh_materials(render::MeshId mesh, const std::vector<int>* overrides, Pri pri, bool hold) {
    if (!started_ || !s_.meshes || !s_.materials) return;
    const render::Mesh* m = s_.meshes->get(mesh);
    if (!m) return;
    for (size_t i = 0; i < m->submeshes.size(); ++i) {
        const int over = overrides && i < overrides->size() ? (*overrides)[i] : -1;
        request_material(over >= 0 ? over : m->submeshes[i].material, pri, hold);
    }
}

void AssetLoader::request_anim(const std::string& rel_path, Pri pri, bool hold) {
    if (!started_ || !s_.meshes || rel_path.empty()) return;
    if (s_.meshes->find_anim_clip(rel_path)) return;
    const std::string id = "anim:" + rel_path;
    if (known(id, pri, hold)) return;
    auto job = std::make_shared<Job>();
    job->kind = Kind::Anim;
    job->id = id;
    job->path = rel_path;
    enqueue(std::move(job), pri, hold);
}

void AssetLoader::request_rig(const std::string& rig_id, Pri pri, bool hold) {
    if (!started_ || rig_id.empty()) return;
    request_mesh("meshes/WarlokChess/Monsters/" + rig_id + "/SK_Mon_" + rig_id + ".glb", pri, hold);
    for (const std::string& clip : anim::monster_clip_paths(rig_id)) request_anim(clip, pri, hold);
}

void AssetLoader::request_card_face(const WarlokCore::FCard& card, Pri pri, bool hold) {
    if (!started_ || !s_.faces) return;
    const std::string key = ui::CardFaceCache::face_key(card);
    if (s_.faces->has_face(key)) return;
    const std::string id = "face:" + key;
    if (known(id, pri, hold)) return;
    auto job = std::make_shared<Job>();
    job->kind = Kind::Face;
    job->id = id;
    job->face = s_.faces->face_spec(card);   // the rules are read here, on the frame thread
    enqueue(std::move(job), pri, hold);
}

void AssetLoader::request_face(ui::CardFaceCache::FaceSpec spec, Pri pri, bool hold) {
    if (!started_ || !s_.faces || spec.key.empty()) return;
    if (s_.faces->has_face(spec.key)) return;
    const std::string id = "face:" + spec.key;
    if (known(id, pri, hold)) return;
    auto job = std::make_shared<Job>();
    job->kind = Kind::Face;
    job->id = id;
    job->face = std::move(spec);
    enqueue(std::move(job), pri, hold);
}

void AssetLoader::request_fusion_face(const TArray<WarlokCore::FCard>& cards, Pri pri, bool hold) {
    if (!started_ || !s_.faces) return;
    ui::CardFaceCache::FaceSpec spec;
    if (!s_.faces->fusion_face_spec(cards, spec)) return;
    if (s_.faces->has_face(spec.key)) return;
    const std::string id = "face:" + spec.key;
    if (known(id, pri, hold)) return;
    auto job = std::make_shared<Job>();
    job->kind = Kind::Face;
    job->id = id;
    job->face = std::move(spec);
    enqueue(std::move(job), pri, hold);
}

void AssetLoader::request_image(const std::string& rel_path, Pri pri, bool hold) {
    if (!started_ || !s_.fonts || rel_path.empty()) return;
    if (s_.fonts->has_cpu_image(rel_path)) return;
    const std::string id = "img:" + rel_path;
    if (known(id, pri, hold)) return;
    auto job = std::make_shared<Job>();
    job->kind = Kind::Image;
    job->id = id;
    job->path = rel_path;
    enqueue(std::move(job), pri, hold);
}

// ---- the worker ------------------------------------------------------------------------------------------------------

void AssetLoader::worker_main() {
    // The worker's own fonts and images: FreeType faces and the image cache are not safe to share with the frame thread.
    ui::FontBank bank;
    bool bank_ready = false, bank_tried = false;
    clock_type::time_point registered{};
    std::unique_lock<std::mutex> lock(m_);
    for (;;) {
        cv_work_.wait(lock, [this] { return quit_ || !q_[0].empty() || !q_[1].empty(); });
        if (quit_) break;
        auto& q = !q_[0].empty() ? q_[0] : q_[1];
        JobPtr job = std::move(q.front());
        q.pop_front();
        job->state = State::Running;
        running_ = job;
        lock.unlock();

        // The runtime is told this thread is application work, not the frame thread. It takes that only while the session
        // runs (it starts after this thread does, and stops and starts with the headset), so it is told again now and then.
        if (s_.xr && clock_type::now() - registered > std::chrono::seconds(2)) {
            s_.xr->register_worker_thread();
            registered = clock_type::now();
        }
        const auto t0 = clock_type::now();
        stage1(*job, bank, bank_ready, bank_tried);
        job->stage1_ms = ms_since(t0);

        lock.lock();
        job->state = State::Done;
        running_.reset();
        done_.push_back(std::move(job));
        cv_done_.notify_all();
    }
    lock.unlock();
    bank.shutdown();
}

// Stage 1: files, decoders, parsers and the CPU painter. No Vulkan object, no manager, no rules.
void AssetLoader::stage1(Job& job, ui::FontBank& bank, bool& bank_ready, bool& bank_tried) {
    switch (job.kind) {
        case Kind::Texture:
            job.ok = render::TextureManager::decode_file(job.path, job.srgb, job.astc, job.tex) && job.tex.valid();
            break;
        case Kind::Mesh:
            job.ok = render::MeshManager::parse_glb(job.path, job.has_slots ? &job.slot_mats : nullptr, job.mesh);
            break;
        case Kind::Anim:
            job.ok = render::MeshManager::parse_anim_clip(job.path, job.clip);
            break;
        case Kind::Face:
            if (!bank_tried) { bank_tried = true; bank_ready = bank.init(); }
            if (bank_ready) {
                job.image = ui::CardFaceCache::paint_face_image(job.face, bank);
                job.ok = job.image.w > 0 && !job.image.rgba.empty();
                // A card's own art is used by its face alone: it does not stay in this bank once the face is painted (the
                // frame, the wear and the icons, shared by every face, do). It goes to the frame thread's bank with the
                // face, where it has always been after a face was painted (a fusion's slam draws the art from there).
                for (const std::string* path : { &job.face.art, &job.face.art_fallback }) {
                    ui::CpuImage art;
                    if (!path->empty() && bank.take_cpu_image(*path, art)) job.side_images.emplace_back(*path, std::move(art));
                }
            }
            break;
        case Kind::Image:
            job.ok = ui::FontBank::decode_cpu_image(job.path, job.image);
            break;
    }
}

// ---- the frame thread ------------------------------------------------------------------------------------------------

// Stage 2: the result becomes the manager's own, exactly as its blocking call would have made it.
void AssetLoader::commit(const JobPtr& job, bool on_demand, float waited_ms) {
    const auto t0 = clock_type::now();
    const std::string what = label(*job);
    if (job->ok) {
        switch (job->kind) {
            case Kind::Texture:
                s_.textures->commit_decoded(render::TextureManager::file_key(job->path, job->srgb), std::move(job->tex));
                break;
            case Kind::Mesh:
                s_.meshes->commit_parsed(std::move(job->mesh));
                break;
            case Kind::Anim:
                s_.meshes->commit_anim_clip(job->path, std::move(job->clip));
                break;
            case Kind::Face:
                s_.faces->commit_face(job->face.key, std::move(job->image));
                if (s_.fonts) for (auto& si : job->side_images) s_.fonts->adopt_cpu_image(si.first, std::move(si.second));
                break;
            case Kind::Image:
                s_.fonts->adopt_cpu_image(job->path, std::move(job->image));
                break;
        }
    } else {
        // Nothing to load (no such file, or it would not decode). An image is kept as "looked for, not there", as
        // load_cpu_image keeps it; the rest are not asked for again, and a blocking call for one finds the same nothing.
        if (job->kind == Kind::Image) s_.fonts->adopt_cpu_image(job->path, ui::CpuImage{});
        failed_.insert(job->id);
    }
    const float commit_ms = ms_since(t0);
    if (job->hold && held_ > 0) --held_;
    jobs_.erase(job->id);

    ++committed_;
    worker_ms_sum_ += job->stage1_ms;
    commit_ms_sum_ += commit_ms;
    commit_ms_max_ = std::max(commit_ms_max_, commit_ms);
    if (waited_ms > 0.0f && late_log_on_) {
        WARLOK_LOG_LATE_LOAD("%s %.1f ms (asked for while the worker was on it: waited, then commit %.2f ms)", what.c_str(), waited_ms + commit_ms, commit_ms);
    } else if (!job->ok) {
        WARLOK_LOG_INFO("WARLOK_LOAD %s: worker %.1f ms, nothing to load", what.c_str(), job->stage1_ms);
    } else {
        if (on_demand) ++on_demand_;
        WARLOK_LOG_INFO("WARLOK_LOAD %s: worker %.1f ms, commit %.2f ms%s", what.c_str(), job->stage1_ms, commit_ms,
                        on_demand ? " (on demand: asked for before its turn in the frame budget)" : "");
    }
}

void AssetLoader::pump() {
    if (!started_) return;
    if (!late_log_on_ && s_.textures && s_.textures->frames_started()) {
        // The first frame has been recorded: start-up is over, and from here a load the frame thread has to do itself is
        // late (the managers log it).
        late_log_on_ = true;
        s_.textures->set_late_log(true);
        if (s_.meshes) s_.meshes->set_late_log(true);
        if (s_.faces) s_.faces->set_late_log(true);
        if (s_.fonts) s_.fonts->set_late_log(true);
    }
    const auto t0 = clock_type::now();
    bool any = false;
    size_t bytes = 0;
    for (;;) {
        JobPtr job;
        {
            std::lock_guard<std::mutex> lock(m_);
            if (done_.empty()) break;
            job = std::move(done_.front());
            done_.pop_front();
        }
        // What this commit sends to the GPU at the head of the frame's commands (a decoded texture, a painted face).
        bytes += job->kind == Kind::Texture ? job->tex.byte_size() : job->kind == Kind::Face ? job->image.rgba.size() : 0;
        commit(job, false, 0.0f);
        any = true;
        // The rest wait for the next frame: the frame thread's time is spent, or the frame's commands already carry
        // enough to upload (the GPU does those copies inside the same frame it draws).
        if (ms_since(t0) >= budget_ms_ || bytes >= kUploadBytesAFrame) break;
    }
    if (any) pump_ms_max_ = std::max(pump_ms_max_, ms_since(t0));
}

// A manager was asked for something that is not in. Done on the worker: committed now. On the worker right now: waited
// for (the rest of its stage 1 is shorter than starting over), then committed. Still queued: taken back, and the manager
// loads it the old blocking way and logs it.
bool AssetLoader::resolve_now(const std::string& id) {
    auto it = jobs_.find(id);
    if (it == jobs_.end()) return false;
    JobPtr job = it->second;
    float waited_ms = 0.0f;
    {
        std::unique_lock<std::mutex> lock(m_);
        if (job->state == State::Queued) {
            auto& q = q_[static_cast<int>(job->pri)];
            auto pos = std::find(q.begin(), q.end(), job);
            if (pos != q.end()) q.erase(pos);
            lock.unlock();
            if (job->hold && held_ > 0) --held_;
            jobs_.erase(it);
            ++taken_back_;
            return false;   // the manager's own blocking load follows, and logs the late line
        }
        if (job->state == State::Running) {
            const auto t0 = clock_type::now();
            cv_done_.wait(lock, [&] { return job->state == State::Done; });
            waited_ms = std::max(0.01f, ms_since(t0));
        }
        auto pos = std::find(done_.begin(), done_.end(), job);
        if (pos != done_.end()) done_.erase(pos);
    }
    commit(job, true, waited_ms);
    return true;
}

void AssetLoader::note_screen(const char* from, const char* to) {
    if (!started_) return;
    size_t queued = 0, done = 0;
    bool running = false;
    {
        std::lock_guard<std::mutex> lock(m_);
        queued = q_[0].size() + q_[1].size();
        done = done_.size();
        running = running_ != nullptr;
    }
    WARLOK_LOG_INFO("WARLOK_LOAD screen %s -> %s: %zu requests pending (%zu queued, %d on the worker, %zu waiting for their commit; %zu held for a screen), "
                    "%d committed so far (longest commit %.2f ms, longest pump %.2f ms), %d late",
                    from, to, jobs_.size(), queued, running ? 1 : 0, done, held_, committed_, commit_ms_max_, pump_ms_max_, late_count());
}

} // namespace warlok::game
