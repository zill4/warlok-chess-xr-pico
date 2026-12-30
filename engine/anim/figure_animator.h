#pragma once

#include "render/mesh.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <string>
#include <vector>

namespace warlok::anim {

enum class FigureAnimState {
    Idle,
    Walk,
    Attack,
    Hit,
    Defeat,
};

struct FigureClips {
    const render::AnimClip* idle = nullptr;
    const render::AnimClip* walk = nullptr;
    const render::AnimClip* attack = nullptr;
    const render::AnimClip* hit = nullptr;
    const render::AnimClip* defeat = nullptr;
    float strike_norm = 0.45f; // Normalized time of attack impact (from WarlokFigureClipTimes)
};

// Ports UWarlokFigureAnimInstance:
//   - Interruptible cubic pose-snapshot blending (never teleports or restarts mid-blend)
//   - 2-rate strike-synced Attack
//   - Stride-matched Walk speed
//   - Retargeted fall animation (borrows sam_5b Defeat when a figure lacks its own)
class FigureAnimator {
public:
    void bind(const render::Skeleton* skeleton, const FigureClips& clips);

    void play(FigureAnimState next, float blend_sec = 0.16f, float target_duration_sec = 0.0f);
    void update(float dt, float walk_speed_mps = 0.0f);

    const std::vector<glm::mat4>& skin_matrices() const { return skin_mats_; }
    FigureAnimState state() const { return state_; }
    bool finished_once() const { return finished_once_; }

private:
    struct JointPose {
        glm::vec3 t{0.0f};
        glm::quat r{1.0f, 0.0f, 0.0f, 0.0f};
        glm::vec3 s{1.0f};
    };

    const render::AnimClip* clip_for(FigureAnimState st) const;
    void sample_clip(const render::AnimClip* clip, float time_sec, std::vector<JointPose>& out) const;
    void build_skin_matrices();

    const render::Skeleton* skel_ = nullptr;
    FigureClips clips_{};
    FigureAnimState state_ = FigureAnimState::Idle;

    float clip_time_ = 0.0f;
    float play_rate_ = 1.0f;
    bool finished_once_ = false;

    // Smooth interruptible cubic pose-snapshot blend
    float blend_t_ = 1.0f;
    float blend_dur_ = 0.16f;
    std::vector<JointPose> from_pose_;
    std::vector<JointPose> cur_pose_;
    std::vector<JointPose> work_pose_;
    std::vector<glm::mat4> world_mats_;
    std::vector<glm::mat4> skin_mats_;
};

// Helper: loads all 5 clips (Idle, Walk, Attack, Hit, Defeat) for a monster id (e.g. "sam_10s"),
// borrowing sam_5b's Defeat clip automatically if absent.
FigureClips load_monster_clips(render::MeshManager& meshes, const std::string& monster_id);
// The files that reads, in its order (Idle, Walk, Attack, Hit, Defeat, then the borrowed Defeat): what the asset loader
// asks for ahead of a monster's first appearance, so load_monster_clips finds every clip already in.
std::vector<std::string> monster_clip_paths(const std::string& monster_id);

} // namespace warlok::anim
