#pragma once

#include "render/material_library.h"
#include "render/texture.h"
#include "render/vk_context.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace warlok::render {

using MeshId = uint32_t;
constexpr MeshId kInvalidMesh = 0;

struct Vertex {
    glm::vec3 pos{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    glm::vec2 uv0{0.0f};
    glm::vec2 uv1{0.0f};
    glm::vec4 color{1.0f};
    uint16_t joints[4]{0, 0, 0, 0};
    float weights[4]{0.0f, 0.0f, 0.0f, 0.0f};
    glm::vec4 tangent{1.0f, 0.0f, 0.0f, 1.0f}; // xyz + bitangent sign (glTF TANGENT), for normal maps
};

struct SubMesh {
    uint32_t first_index = 0;
    uint32_t index_count = 0;
    int32_t vertex_offset = 0;
    TextureId albedo_tex = kInvalidTexture;
    TextureId orm_tex = kInvalidTexture;
    glm::vec4 base_color{1.0f};
    float roughness = 0.7f;
    float metallic = 0.0f;
    std::string material_name;
    int material = -1; // MaterialLibrary index of this primitive's Unreal slot material, -1 = none
    // Its winding can be trusted for back-face culling (MeshManager::create_mesh): its triangles are counter-clockwise
    // seen from the side their vertex normals point to. The renderer culls a one-sided material's back faces only then.
    bool cull_ok = false;
};

struct SkeletonJoint {
    std::string name;
    int parent = -1;
    glm::vec3 bind_t{0.0f};
    glm::quat bind_r{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 bind_s{1.0f};
    glm::mat4 inv_bind{1.0f};
};

struct Skeleton {
    std::vector<SkeletonJoint> joints;
    std::unordered_map<std::string, int> name_to_index;
    int pelvis_joint = -1;
};

struct AnimTrack {
    std::string joint_name;
    std::vector<float> t_times;
    std::vector<glm::vec3> t_vals;
    std::vector<float> r_times;
    std::vector<glm::quat> r_vals;
    std::vector<float> s_times;
    std::vector<glm::vec3> s_vals;
};

struct AnimClip {
    std::string name;
    float duration = 1.0f;
    std::vector<AnimTrack> tracks;
    std::unordered_map<std::string, size_t> track_by_joint;
};

struct Mesh {
    GpuBuffer vertex_buf;
    GpuBuffer index_buf;
    uint32_t vertex_count = 0;
    uint32_t index_count = 0;
    std::vector<SubMesh> submeshes;
    Skeleton skeleton;
    glm::vec3 bounds_min{0.0f};
    glm::vec3 bounds_max{0.0f};
    bool is_skinned = false;
    bool is_dynamic = false;
};

// A .glb read and parsed with no GPU object yet: what load_glb has in hand just before it makes buffers and textures.
// Made on any thread by MeshManager::parse_glb, which touches no manager state; the frame thread turns it into the mesh
// load_glb makes with commit_parsed (docs/XR_PORT_AUDIT.md E4, E8).
struct MeshData {
    std::string rel_path;
    std::vector<Vertex> verts;
    std::vector<uint32_t> indices;
    std::vector<SubMesh> submeshes;        // albedo_tex / orm_tex are set at commit, from `images`
    struct Image { std::string key; TextureData data; };   // an embedded image, decoded once, under load_from_memory's key
    std::vector<Image> images;
    std::vector<int> sub_albedo, sub_orm;  // per submesh: index into images, -1 none
    Skeleton skeleton;
    bool is_skinned = false;
    bool valid() const { return !verts.empty() && !indices.empty(); }
};

class MeshManager {
public:
    bool init(const VkContext* ctx, TextureManager* tex_mgr);
    void shutdown();

    // Unreal's slot materials for cooked meshes (assets_cooked/materials.json); set before loading meshes.
    void set_material_library(const MaterialLibrary* lib) { mat_lib_ = lib; }
    const MaterialLibrary* material_library() const { return mat_lib_; }

    // Load .glb/.gltf mesh from cooked assets (caches by path).
    MeshId load_glb(const std::string& rel_path);

    // Load animation clip from a standalone animation .glb (e.g. A_Mon_sam_10s_Attack.glb).
    const AnimClip* load_anim_clip(const std::string& rel_path);

    // The two halves of load_glb and of load_anim_clip, for a load whose reading and parsing run on a worker thread.
    // parse_* is the file read, the cgltf parse, the vertex / index arrays and the embedded images decoded (any thread;
    // slot_mats is the library's record for the mesh, looked up by the caller on the frame thread). commit_* makes the
    // buffers and textures and registers the result, on the frame thread; load_glb / load_anim_clip are the two in a row.
    static bool parse_glb(const std::string& rel_path, const std::vector<int>* slot_mats, MeshData& out);
    MeshId commit_parsed(MeshData&& d);
    MeshId find_cached(const std::string& rel_path) const;          // kInvalidMesh when not loaded
    static bool parse_anim_clip(const std::string& rel_path, AnimClip& out);
    const AnimClip* commit_anim_clip(const std::string& rel_path, AnimClip&& clip);
    const AnimClip* find_anim_clip(const std::string& rel_path) const;   // nullptr when not loaded

    // load_glb / load_anim_clip on something that is not in yet ask the hook first (the asset loader: it commits a
    // finished request now, waits for one being parsed, or drops a queued one and returns false). With late logging on,
    // a file they then read and parse on the calling thread is logged as "WARLOK_LOAD late: mesh|anim <path> <ms>".
    void set_miss_hook(std::function<bool(const std::string& rel_path, bool anim)> hook) { miss_hook_ = std::move(hook); }
    void set_late_log(bool on) { late_log_ = on; }

    // Upload custom vertex/index arrays (procedural meshes, dynamic glass hands).
    MeshId create_mesh(const std::vector<Vertex>& verts,
                       const std::vector<uint32_t>& indices,
                       const std::vector<SubMesh>& submeshes = {},
                       bool dynamic = false);
    bool update_dynamic_mesh(MeshId id, const std::vector<Vertex>& verts, const std::vector<uint32_t>& indices);
    // Once a frame, by the renderer when a frame has gone to the GPU: the next update of a dynamic mesh writes other
    // buffers (see dyn_rings_).
    void next_dynamic_frame() { ++dyn_frame_; }

    // Built-in unit procedural primitives
    MeshId unit_quad() const { return quad_id_; }       // XY plane [-0.5..0.5], normal +Z
    MeshId unit_xz_quad() const { return xz_quad_id_; } // XZ plane [-0.5..0.5], normal +Y
    MeshId unit_box() const { return box_id_; }         // [-0.5..0.5]^3
    MeshId unit_cylinder() const { return cyl_id_; }    // radius 0.5, height 1.0 along Y
    MeshId unit_sphere() const { return sphere_id_; }   // radius 0.5
    MeshId unit_cone() const { return cone_id_; }       // base radius 0.5 at y=0, tip y=1

    const Mesh* get(MeshId id) const;
    size_t mesh_count() const { return meshes_.size(); }   // ids run 1 .. mesh_count() - 1

private:
    const VkContext* ctx_ = nullptr;
    TextureManager* tex_mgr_ = nullptr;
    const MaterialLibrary* mat_lib_ = nullptr;
    // index 0 unused. A deque: a mesh keeps its address when later ones are added (a figure's animator holds a pointer
    // to its mesh's skeleton, and meshes now arrive while a duel is being played).
    std::deque<Mesh> meshes_;
    std::unordered_map<std::string, MeshId> cache_;
    std::unordered_map<std::string, AnimClip> anim_cache_;
    std::function<bool(const std::string&, bool)> miss_hook_;
    bool late_log_ = false;
    // A dynamic mesh (a glass hand, rebuilt from its joints every frame) has three sets of buffers and writes the next one
    // each frame. With one set, the CPU wrote the next frame's hand into the buffer the GPU might still be drawing the last
    // frame's from (two frames are in flight), and a hand could come out part old pose, part new. Three, because the game
    // writes before the renderer has waited for the frame two back. The mesh's own vertex_buf / index_buf are the set
    // written last, which is the one this frame's draw binds.
    static constexpr uint32_t kDynRing = 3;
    struct DynRing { GpuBuffer vb[kDynRing], ib[kDynRing]; };
    std::unordered_map<MeshId, DynRing> dyn_rings_;
    uint32_t dyn_frame_ = 0;

    MeshId quad_id_ = kInvalidMesh;
    MeshId xz_quad_id_ = kInvalidMesh;
    MeshId box_id_ = kInvalidMesh;
    MeshId cyl_id_ = kInvalidMesh;
    MeshId sphere_id_ = kInvalidMesh;
    MeshId cone_id_ = kInvalidMesh;
};

// Generates a smooth, articulated 26-joint glass hand mesh from XR_EXT_hand_tracking poses
// (clean procedural geometry owned by Warlok — zero UE EULA mannequin assets).
void build_procedural_hand_mesh(const std::array<glm::vec3, 26>& joint_pos,
                                const std::array<float, 26>& joint_radius,
                                std::vector<Vertex>& out_verts,
                                std::vector<uint32_t>& out_indices);

} // namespace warlok::render
