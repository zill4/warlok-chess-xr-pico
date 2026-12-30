#include "anim/figure_animator.h"
#include "core/motion.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace warlok::anim {

namespace {

template <typename T, typename LerpFn>
T sample_channel(const std::vector<float>& times, const std::vector<T>& vals, float t, const T& fallback, LerpFn lerp_fn) {
    if (times.empty() || vals.empty()) return fallback;
    if (times.size() == 1 || t <= times.front()) return vals.front();
    if (t >= times.back()) return vals.back();

    auto it = std::upper_bound(times.begin(), times.end(), t);
    size_t i1 = static_cast<size_t>(it - times.begin());
    size_t i0 = i1 - 1;
    const float span = std::max(times[i1] - times[i0], 1e-5f);
    const float u = std::clamp((t - times[i0]) / span, 0.0f, 1.0f);
    return lerp_fn(vals[i0], vals[i1], u);
}

} // namespace

void FigureAnimator::bind(const render::Skeleton* skeleton, const FigureClips& clips) {
    skel_ = skeleton;
    clips_ = clips;
    state_ = FigureAnimState::Idle;
    clip_time_ = 0.0f;
    play_rate_ = 1.0f;
    blend_t_ = 1.0f;
    finished_once_ = false;

    if (!skel_) return;
    const size_t n = skel_->joints.size();
    from_pose_.resize(n);
    cur_pose_.resize(n);
    work_pose_.resize(n);
    world_mats_.resize(n, glm::mat4(1.0f));
    skin_mats_.resize(n, glm::mat4(1.0f));
    for (size_t i = 0; i < n; ++i) {
        cur_pose_[i] = { skel_->joints[i].bind_t, skel_->joints[i].bind_r, skel_->joints[i].bind_s };
        from_pose_[i] = cur_pose_[i];
    }
    sample_clip(clip_for(FigureAnimState::Idle), 0.0f, cur_pose_);
    build_skin_matrices();
}

const render::AnimClip* FigureAnimator::clip_for(FigureAnimState st) const {
    switch (st) {
        case FigureAnimState::Idle:   return clips_.idle;
        case FigureAnimState::Walk:   return clips_.walk ? clips_.walk : clips_.idle;
        case FigureAnimState::Attack: return clips_.attack ? clips_.attack : clips_.idle;
        case FigureAnimState::Hit:    return clips_.hit ? clips_.hit : clips_.idle;
        case FigureAnimState::Defeat: return clips_.defeat ? clips_.defeat : clips_.hit;
    }
    return clips_.idle;
}

void FigureAnimator::play(FigureAnimState next, float blend_sec, float target_duration_sec) {
    if (!skel_) return;
    // Snapshot live pose so interrupting mid-blend NEVER pops or snaps!
    from_pose_ = cur_pose_;
    state_ = next;
    clip_time_ = 0.0f;
    finished_once_ = false;
    blend_dur_ = std::max(blend_sec, 0.01f);
    blend_t_ = 0.0f;

    const render::AnimClip* clip = clip_for(next);
    if (clip && target_duration_sec > 0.05f && clip->duration > 0.05f) {
        play_rate_ = clip->duration / target_duration_sec;
    } else {
        play_rate_ = 1.0f;
    }
}

void FigureAnimator::sample_clip(const render::AnimClip* clip, float time_sec, std::vector<JointPose>& out) const {
    if (!skel_) return;
    const size_t n = skel_->joints.size();
    out.resize(n);
    for (size_t i = 0; i < n; ++i) {
        const auto& j = skel_->joints[i];
        out[i] = { j.bind_t, j.bind_r, j.bind_s };
        if (!clip) continue;
        auto it = clip->track_by_joint.find(j.name);
        if (it == clip->track_by_joint.end()) continue;
        const auto& tr = clip->tracks[it->second];
        if (!tr.t_times.empty()) {
            out[i].t = sample_channel(tr.t_times, tr.t_vals, time_sec, j.bind_t,
                                      [](const glm::vec3& a, const glm::vec3& b, float u) { return glm::mix(a, b, u); });
        }
        if (!tr.r_times.empty()) {
            out[i].r = sample_channel(tr.r_times, tr.r_vals, time_sec, j.bind_r,
                                      [](const glm::quat& a, const glm::quat& b, float u) { return glm::slerp(a, b, u); });
        }
        if (!tr.s_times.empty()) {
            out[i].s = sample_channel(tr.s_times, tr.s_vals, time_sec, j.bind_s,
                                      [](const glm::vec3& a, const glm::vec3& b, float u) { return glm::mix(a, b, u); });
        }
    }
}

void FigureAnimator::update(float dt, float walk_speed_mps) {
    if (!skel_ || skel_->joints.empty()) return;

    const render::AnimClip* clip = clip_for(state_);
    float rate = play_rate_;
    if (state_ == FigureAnimState::Walk && walk_speed_mps > 0.01f) {
        // Stride-matched walk speed
        rate = std::clamp(walk_speed_mps / 0.14f, 0.65f, 2.2f);
    } else if (state_ == FigureAnimState::Attack && clip && clip->duration > 0.1f) {
        // 2-rate strike-synced attack: brisk windup into impact, smooth settle
        const float norm = clip_time_ / clip->duration;
        rate = (norm < clips_.strike_norm) ? (play_rate_ * 1.18f) : (play_rate_ * 0.90f);
    }

    const float dur = (clip && clip->duration > 0.01f) ? clip->duration : 1.0f;
    clip_time_ += dt * rate;
    const bool looping = (state_ == FigureAnimState::Idle || state_ == FigureAnimState::Walk);
    if (looping) {
        clip_time_ = std::fmod(clip_time_, dur);
        if (clip_time_ < 0.0f) clip_time_ += dur;
    } else if (clip_time_ >= dur) {
        clip_time_ = dur;
        finished_once_ = true;
    }

    sample_clip(clip, clip_time_, work_pose_);

    if (blend_t_ < 1.0f) {
        blend_t_ = std::min(1.0f, blend_t_ + dt / blend_dur_);
        // Cubic fast-start soft-landing ease (AGENTS.md motion language)
        const float w = warlok::motion::evaluate(warlok::motion::Ease::OutCubic, blend_t_);
        for (size_t i = 0; i < cur_pose_.size(); ++i) {
            cur_pose_[i].t = glm::mix(from_pose_[i].t, work_pose_[i].t, w);
            cur_pose_[i].r = glm::slerp(from_pose_[i].r, work_pose_[i].r, w);
            cur_pose_[i].s = glm::mix(from_pose_[i].s, work_pose_[i].s, w);
        }
    } else {
        cur_pose_ = work_pose_;
    }

    build_skin_matrices();
}

void FigureAnimator::build_skin_matrices() {
    const size_t n = skel_->joints.size();
    for (size_t i = 0; i < n; ++i) {
        const auto& p = cur_pose_[i];
        glm::mat4 local = glm::translate(glm::mat4(1.0f), p.t) *
                          glm::mat4_cast(p.r) *
                          glm::scale(glm::mat4(1.0f), p.s);
        const int parent = skel_->joints[i].parent;
        if (parent >= 0 && static_cast<size_t>(parent) < i) {
            world_mats_[i] = world_mats_[parent] * local;
        } else {
            world_mats_[i] = local;
        }
        skin_mats_[i] = world_mats_[i] * skel_->joints[i].inv_bind;
    }
}

namespace {
const char* const kBorrowedDefeat = "meshes/WarlokChess/Monsters/sam_5b/A_Mon_sam_5b_Defeat.glb";
}

std::vector<std::string> monster_clip_paths(const std::string& monster_id) {
    const std::string base = "meshes/WarlokChess/Monsters/" + monster_id + "/A_Mon_" + monster_id + "_";
    return { base + "Idle.glb", base + "Walk.glb", base + "Attack.glb", base + "Hit.glb", base + "Defeat.glb", kBorrowedDefeat };
}

FigureClips load_monster_clips(render::MeshManager& meshes, const std::string& monster_id) {
    const std::vector<std::string> paths = monster_clip_paths(monster_id);
    FigureClips c;
    c.idle   = meshes.load_anim_clip(paths[0]);
    c.walk   = meshes.load_anim_clip(paths[1]);
    c.attack = meshes.load_anim_clip(paths[2]);
    c.hit    = meshes.load_anim_clip(paths[3]);
    c.defeat = meshes.load_anim_clip(paths[4]);
    if (!c.defeat) {
        // Borrow Ronin's fall clip (matching Unreal WarlokFigureAnimInstance)
        c.defeat = meshes.load_anim_clip(paths[5]);
    }
    return c;
}

} // namespace warlok::anim
