#include "render/mesh.h"
#include "render/asset_io.h"
#include "core/log.h"

#include "cgltf/cgltf.h"
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>

namespace warlok::render {

namespace {

constexpr float kPi = 3.14159265358979323846f;

glm::mat4 node_local_matrix(const cgltf_node* node) {
    if (node->has_matrix) {
        return glm::make_mat4(node->matrix);
    }
    glm::vec3 t(0.0f);
    glm::quat r(1.0f, 0.0f, 0.0f, 0.0f);
    glm::vec3 s(1.0f);
    if (node->has_translation) t = glm::vec3(node->translation[0], node->translation[1], node->translation[2]);
    if (node->has_rotation) r = glm::quat(node->rotation[3], node->rotation[0], node->rotation[1], node->rotation[2]);
    if (node->has_scale) s = glm::vec3(node->scale[0], node->scale[1], node->scale[2]);
    return glm::translate(glm::mat4(1.0f), t) * glm::mat4_cast(r) * glm::scale(glm::mat4(1.0f), s);
}

glm::mat4 node_world_matrix(const cgltf_node* node) {
    glm::mat4 m = node_local_matrix(node);
    const cgltf_node* p = node->parent;
    while (p) {
        m = node_local_matrix(p) * m;
        p = p->parent;
    }
    return m;
}

// An embedded image a primitive uses, decoded into the mesh's own list: once per image, under the key
// TextureManager::load_from_memory kept it by (the .glb's path and the image's offset), so commit_parsed registers the
// same texture. The first use's colour space stands, as it did. Returns its index in out.images, or -1.
int decode_gltf_image(const cgltf_image* img, const std::string& glb_path, bool srgb, MeshData& out) {
    if (!img) return -1;
    if (img->buffer_view && img->buffer_view->buffer && img->buffer_view->buffer->data) {
        const uint8_t* ptr = static_cast<const uint8_t*>(img->buffer_view->buffer->data) + img->buffer_view->offset;
        const size_t sz = img->buffer_view->size;
        const std::string key = glb_path + "#bv" + std::to_string(img->buffer_view->offset);
        for (size_t i = 0; i < out.images.size(); ++i) {
            if (out.images[i].key == key) return out.images[i].data.valid() ? static_cast<int>(i) : -1;
        }
        MeshData::Image im;
        im.key = key;
        const bool ok = TextureManager::decode_memory(ptr, sz, srgb, im.data);
        out.images.push_back(std::move(im));
        return ok ? static_cast<int>(out.images.size() - 1) : -1;
    }
    return -1;
}

float ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

void append_capsule(const glm::vec3& a, const glm::vec3& b, float ra, float rb,
                    std::vector<Vertex>& verts, std::vector<uint32_t>& indices, int segs = 8) {
    glm::vec3 axis = b - a;
    const float len = glm::length(axis);
    if (len < 1e-4f) return;
    glm::vec3 dir = axis / len;
    glm::vec3 up = (std::fabs(dir.y) < 0.9f) ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
    glm::vec3 right = glm::normalize(glm::cross(up, dir));
    glm::vec3 fwd = glm::cross(dir, right);

    const uint32_t base = static_cast<uint32_t>(verts.size());
    for (int ring = 0; ring < 2; ++ring) {
        const glm::vec3 c = (ring == 0) ? a : b;
        const float r = (ring == 0) ? ra : rb;
        for (int i = 0; i < segs; ++i) {
            const float ang = (2.0f * kPi * i) / segs;
            glm::vec3 n = right * std::cos(ang) + fwd * std::sin(ang);
            Vertex v{};
            v.pos = c + n * r;
            v.normal = glm::normalize(n);
            v.uv0 = { static_cast<float>(i) / segs, static_cast<float>(ring) };
            verts.push_back(v);
        }
    }
    for (int i = 0; i < segs; ++i) {
        const uint32_t i0 = base + i;
        const uint32_t i1 = base + ((i + 1) % segs);
        const uint32_t i2 = base + segs + i;
        const uint32_t i3 = base + segs + ((i + 1) % segs);
        indices.push_back(i0); indices.push_back(i2); indices.push_back(i1);
        indices.push_back(i1); indices.push_back(i2); indices.push_back(i3);
    }
}

void append_icosphere_blob(const glm::vec3& c, float r, std::vector<Vertex>& verts, std::vector<uint32_t>& indices, int stacks = 4, int slices = 8) {
    const uint32_t base = static_cast<uint32_t>(verts.size());
    for (int y = 0; y <= stacks; ++y) {
        const float v = static_cast<float>(y) / stacks;
        const float phi = v * kPi;
        for (int x = 0; x <= slices; ++x) {
            const float u = static_cast<float>(x) / slices;
            const float theta = u * 2.0f * kPi;
            glm::vec3 n(std::sin(phi) * std::cos(theta), std::cos(phi), std::sin(phi) * std::sin(theta));
            Vertex vert{};
            vert.pos = c + n * r;
            vert.normal = n;
            vert.uv0 = { u, v };
            verts.push_back(vert);
        }
    }
    const int row = slices + 1;
    for (int y = 0; y < stacks; ++y) {
        for (int x = 0; x < slices; ++x) {
            const uint32_t a = base + y * row + x;
            const uint32_t b = a + 1;
            const uint32_t d = a + row;
            const uint32_t e = d + 1;
            indices.push_back(a); indices.push_back(d); indices.push_back(b);
            indices.push_back(b); indices.push_back(d); indices.push_back(e);
        }
    }
}

} // namespace

bool MeshManager::init(const VkContext* ctx, TextureManager* tex_mgr) {
    ctx_ = ctx;
    tex_mgr_ = tex_mgr;
    meshes_.clear();
    meshes_.push_back({}); // 0 = kInvalidMesh

    // 1. Unit XY Quad ([-0.5..0.5], normal +Z)
    {
        std::vector<Vertex> v(4);
        v[0].pos = {-0.5f, -0.5f, 0.0f}; v[0].normal = {0, 0, 1}; v[0].uv0 = {0, 1};
        v[1].pos = { 0.5f, -0.5f, 0.0f}; v[1].normal = {0, 0, 1}; v[1].uv0 = {1, 1};
        v[2].pos = { 0.5f,  0.5f, 0.0f}; v[2].normal = {0, 0, 1}; v[2].uv0 = {1, 0};
        v[3].pos = {-0.5f,  0.5f, 0.0f}; v[3].normal = {0, 0, 1}; v[3].uv0 = {0, 0};
        quad_id_ = create_mesh(v, {0, 1, 2, 0, 2, 3});
    }

    // 2. Unit XZ Quad ([-0.5..0.5], normal +Y)
    {
        std::vector<Vertex> v(4);
        v[0].pos = {-0.5f, 0.0f,  0.5f}; v[0].normal = {0, 1, 0}; v[0].uv0 = {0, 1};
        v[1].pos = { 0.5f, 0.0f,  0.5f}; v[1].normal = {0, 1, 0}; v[1].uv0 = {1, 1};
        v[2].pos = { 0.5f, 0.0f, -0.5f}; v[2].normal = {0, 1, 0}; v[2].uv0 = {1, 0};
        v[3].pos = {-0.5f, 0.0f, -0.5f}; v[3].normal = {0, 1, 0}; v[3].uv0 = {0, 0};
        xz_quad_id_ = create_mesh(v, {0, 1, 2, 0, 2, 3});
    }

    // 3. Unit Box ([-0.5..0.5]^3)
    {
        std::vector<Vertex> v;
        std::vector<uint32_t> idx;
        auto add_face = [&](glm::vec3 n, glm::vec3 p0, glm::vec3 p1, glm::vec3 p2, glm::vec3 p3) {
            uint32_t b = static_cast<uint32_t>(v.size());
            Vertex a0{}, a1{}, a2{}, a3{};
            a0.pos = p0; a0.normal = n; a0.uv0 = {0, 1};
            a1.pos = p1; a1.normal = n; a1.uv0 = {1, 1};
            a2.pos = p2; a2.normal = n; a2.uv0 = {1, 0};
            a3.pos = p3; a3.normal = n; a3.uv0 = {0, 0};
            v.push_back(a0); v.push_back(a1); v.push_back(a2); v.push_back(a3);
            idx.insert(idx.end(), {b, b+1, b+2, b, b+2, b+3});
        };
        add_face({ 0, 0, 1}, {-0.5f,-0.5f, 0.5f}, { 0.5f,-0.5f, 0.5f}, { 0.5f, 0.5f, 0.5f}, {-0.5f, 0.5f, 0.5f});
        add_face({ 0, 0,-1}, { 0.5f,-0.5f,-0.5f}, {-0.5f,-0.5f,-0.5f}, {-0.5f, 0.5f,-0.5f}, { 0.5f, 0.5f,-0.5f});
        add_face({ 1, 0, 0}, { 0.5f,-0.5f, 0.5f}, { 0.5f,-0.5f,-0.5f}, { 0.5f, 0.5f,-0.5f}, { 0.5f, 0.5f, 0.5f});
        add_face({-1, 0, 0}, {-0.5f,-0.5f,-0.5f}, {-0.5f,-0.5f, 0.5f}, {-0.5f, 0.5f, 0.5f}, {-0.5f, 0.5f,-0.5f});
        add_face({ 0, 1, 0}, {-0.5f, 0.5f, 0.5f}, { 0.5f, 0.5f, 0.5f}, { 0.5f, 0.5f,-0.5f}, {-0.5f, 0.5f,-0.5f});
        add_face({ 0,-1, 0}, {-0.5f,-0.5f,-0.5f}, { 0.5f,-0.5f,-0.5f}, { 0.5f,-0.5f, 0.5f}, {-0.5f,-0.5f, 0.5f});
        box_id_ = create_mesh(v, idx);
    }

    // 4. Unit Cylinder (radius 0.5, y in [-0.5..0.5], 24 segments)
    {
        const int segs = 24;
        std::vector<Vertex> v;
        std::vector<uint32_t> idx;
        // Side wall
        for (int i = 0; i <= segs; ++i) {
            float u = static_cast<float>(i) / segs;
            float a = u * 2.0f * kPi;
            float cx = std::cos(a), cz = std::sin(a);
            Vertex vb{}, vt{};
            vb.pos = {cx * 0.5f, -0.5f, cz * 0.5f}; vb.normal = {cx, 0, cz}; vb.uv0 = {u, 1};
            vt.pos = {cx * 0.5f,  0.5f, cz * 0.5f}; vt.normal = {cx, 0, cz}; vt.uv0 = {u, 0};
            v.push_back(vb); v.push_back(vt);
        }
        for (int i = 0; i < segs; ++i) {
            uint32_t b = i * 2;
            idx.insert(idx.end(), {b, b+2, b+1, b+1, b+2, b+3});
        }
        // Top & bottom caps
        uint32_t tc = static_cast<uint32_t>(v.size());
        Vertex ctop{}; ctop.pos = {0, 0.5f, 0}; ctop.normal = {0, 1, 0}; ctop.uv0 = {0.5f, 0.5f};
        v.push_back(ctop);
        for (int i = 0; i <= segs; ++i) {
            float a = (2.0f * kPi * i) / segs;
            Vertex vp{}; vp.pos = {std::cos(a)*0.5f, 0.5f, std::sin(a)*0.5f}; vp.normal = {0, 1, 0};
            vp.uv0 = {0.5f + 0.5f * std::cos(a), 0.5f + 0.5f * std::sin(a)};
            v.push_back(vp);
        }
        for (int i = 0; i < segs; ++i) {
            idx.insert(idx.end(), {tc, tc + 1 + i + 1, tc + 1 + i});
        }
        uint32_t bc = static_cast<uint32_t>(v.size());
        Vertex cbot{}; cbot.pos = {0, -0.5f, 0}; cbot.normal = {0, -1, 0}; cbot.uv0 = {0.5f, 0.5f};
        v.push_back(cbot);
        for (int i = 0; i <= segs; ++i) {
            float a = (2.0f * kPi * i) / segs;
            Vertex vp{}; vp.pos = {std::cos(a)*0.5f, -0.5f, std::sin(a)*0.5f}; vp.normal = {0, -1, 0};
            vp.uv0 = {0.5f + 0.5f * std::cos(a), 0.5f + 0.5f * std::sin(a)};
            v.push_back(vp);
        }
        for (int i = 0; i < segs; ++i) {
            idx.insert(idx.end(), {bc, bc + 1 + i, bc + 1 + i + 1});
        }
        cyl_id_ = create_mesh(v, idx);
    }

    // 5. Unit Sphere (radius 0.5)
    {
        std::vector<Vertex> v;
        std::vector<uint32_t> idx;
        append_icosphere_blob({0, 0, 0}, 0.5f, v, idx, 10, 18);
        sphere_id_ = create_mesh(v, idx);
    }

    // 6. Unit Cone (base radius 0.5 at y=0, tip at y=1)
    {
        const int segs = 16;
        std::vector<Vertex> v;
        std::vector<uint32_t> idx;
        Vertex tip{}; tip.pos = {0, 1.0f, 0}; tip.normal = {0, 1, 0}; tip.uv0 = {0.5f, 0.0f};
        v.push_back(tip);
        for (int i = 0; i <= segs; ++i) {
            float a = (2.0f * kPi * i) / segs;
            glm::vec3 p(std::cos(a)*0.5f, 0.0f, std::sin(a)*0.5f);
            glm::vec3 n = glm::normalize(glm::vec3(std::cos(a), 0.5f, std::sin(a)));
            Vertex vp{}; vp.pos = p; vp.normal = n; vp.uv0 = {static_cast<float>(i)/segs, 1.0f};
            v.push_back(vp);
        }
        for (int i = 0; i < segs; ++i) {
            idx.insert(idx.end(), {0, static_cast<uint32_t>(1 + i + 1), static_cast<uint32_t>(1 + i)});
        }
        cone_id_ = create_mesh(v, idx);
    }

    return quad_id_ != kInvalidMesh && box_id_ != kInvalidMesh && cyl_id_ != kInvalidMesh;
}

void MeshManager::shutdown() {
    if (!ctx_) return;
    // A dynamic mesh's buffers are its ring's (the mesh's own two are one set of the three).
    for (auto& [id, ring] : dyn_rings_) {
        for (uint32_t k = 0; k < kDynRing; ++k) { ctx_->destroy_buffer(ring.vb[k]); ctx_->destroy_buffer(ring.ib[k]); }
        if (id < meshes_.size()) { meshes_[id].vertex_buf = GpuBuffer{}; meshes_[id].index_buf = GpuBuffer{}; }
    }
    dyn_rings_.clear();
    for (size_t i = 1; i < meshes_.size(); ++i) {
        ctx_->destroy_buffer(meshes_[i].vertex_buf);
        ctx_->destroy_buffer(meshes_[i].index_buf);
    }
    meshes_.clear();
    cache_.clear();
    anim_cache_.clear();
}

const Mesh* MeshManager::get(MeshId id) const {
    if (id == kInvalidMesh || id >= meshes_.size()) return nullptr;
    return &meshes_[id];
}

MeshId MeshManager::create_mesh(const std::vector<Vertex>& verts,
                                const std::vector<uint32_t>& indices,
                                const std::vector<SubMesh>& submeshes,
                                bool dynamic) {
    if (verts.empty() || indices.empty()) return kInvalidMesh;

    Mesh m;
    m.vertex_count = static_cast<uint32_t>(verts.size());
    m.index_count = static_cast<uint32_t>(indices.size());
    m.is_dynamic = dynamic;
    m.bounds_min = glm::vec3(std::numeric_limits<float>::max());
    m.bounds_max = glm::vec3(std::numeric_limits<float>::lowest());
    for (const auto& v : verts) {
        m.bounds_min = glm::min(m.bounds_min, v.pos);
        m.bounds_max = glm::max(m.bounds_max, v.pos);
    }

    if (submeshes.empty()) {
        SubMesh sm;
        sm.first_index = 0;
        sm.index_count = m.index_count;
        m.submeshes.push_back(sm);
    } else {
        m.submeshes = submeshes;
    }

    // Whether each primitive's winding can be trusted for back-face culling: by area, at least 99 % of its triangles are
    // counter-clockwise seen from the side their vertex normals point to (what the cook writes for a one-sided Unreal mesh)
    // and no more than 0.01 % are wound clearly the other way (over 120 degrees from their normals). A mirrored node baked
    // into the vertices (load_glb keeps the index order) or faces modelled inside out fail this, and the renderer goes on
    // drawing both sides of them. Of the 1119 cooked primitives none is wound the wrong way round as a whole; the
    // generated terrain features have a few stray inside-out triangles and stay two-sided.
    if (!dynamic) {
        constexpr double kMinAgree = 0.99, kMaxAgainst = 0.0001;
        for (SubMesh& sm : m.submeshes) {
            // A two-sided slot material (every figure) is never culled: its triangles needn't be walked.
            const MaterialDef* slot = (mat_lib_ && sm.material >= 0) ? mat_lib_->get(sm.material) : nullptr;
            if (slot && slot->two_sided) continue;
            double total = 0.0, agree = 0.0, against = 0.0;
            const size_t end = std::min(indices.size(), static_cast<size_t>(sm.first_index) + sm.index_count);
            for (size_t i = sm.first_index; i + 2 < end; i += 3) {
                const int64_t ia = static_cast<int64_t>(indices[i]) + sm.vertex_offset, ib = static_cast<int64_t>(indices[i + 1]) + sm.vertex_offset,
                              ic = static_cast<int64_t>(indices[i + 2]) + sm.vertex_offset;
                const int64_t vc = static_cast<int64_t>(verts.size());
                if (ia < 0 || ib < 0 || ic < 0 || ia >= vc || ib >= vc || ic >= vc) continue;
                const glm::vec3 g = glm::cross(verts[ib].pos - verts[ia].pos, verts[ic].pos - verts[ia].pos);   // 2 x area, along the face
                const glm::vec3 n = verts[ia].normal + verts[ib].normal + verts[ic].normal;
                const float area = glm::length(g), nl = glm::length(n);
                if (!(area > 0.0f) || !(nl > 0.0f)) continue;
                const float c = glm::dot(g, n) / (area * nl);
                total += area;
                if (c > 0.0f) agree += area;
                if (c < -0.5f) against += area;
            }
            sm.cull_ok = total > 0.0 && agree >= kMinAgree * total && against <= kMaxAgainst * total;
        }
    }

    const VkDeviceSize vb_sz = verts.size() * sizeof(Vertex);
    const VkDeviceSize ib_sz = indices.size() * sizeof(uint32_t);

    if (dynamic) {
        if (!ctx_->create_buffer(vb_sz, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, VMA_MEMORY_USAGE_AUTO_PREFER_HOST, true, m.vertex_buf) ||
            !ctx_->create_buffer(ib_sz, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, VMA_MEMORY_USAGE_AUTO_PREFER_HOST, true, m.index_buf)) {
            ctx_->destroy_buffer(m.vertex_buf);
            ctx_->destroy_buffer(m.index_buf);
            return kInvalidMesh;
        }
        std::memcpy(m.vertex_buf.mapped, verts.data(), static_cast<size_t>(vb_sz));
        std::memcpy(m.index_buf.mapped, indices.data(), static_cast<size_t>(ib_sz));
    } else {
        GpuBuffer vs, is;
        if (!ctx_->create_buffer(vb_sz, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VMA_MEMORY_USAGE_AUTO_PREFER_HOST, true, vs) ||
            !ctx_->create_buffer(ib_sz, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VMA_MEMORY_USAGE_AUTO_PREFER_HOST, true, is) ||
            !ctx_->create_buffer(vb_sz, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE, false, m.vertex_buf) ||
            !ctx_->create_buffer(ib_sz, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT, VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE, false, m.index_buf)) {
            ctx_->destroy_buffer(vs); ctx_->destroy_buffer(is);
            ctx_->destroy_buffer(m.vertex_buf); ctx_->destroy_buffer(m.index_buf);
            return kInvalidMesh;
        }
        std::memcpy(vs.mapped, verts.data(), static_cast<size_t>(vb_sz));
        std::memcpy(is.mapped, indices.data(), static_cast<size_t>(ib_sz));
        const VkBuffer vsrc = vs.buffer, isrc = is.buffer, vdst = m.vertex_buf.buffer, idst = m.index_buf.buffer;
        auto record = [vsrc, isrc, vdst, idst, vb_sz, ib_sz](VkCommandBuffer cmd) {
            VkBufferCopy cv{0, 0, vb_sz};
            VkBufferCopy ci{0, 0, ib_sz};
            vkCmdCopyBuffer(cmd, vsrc, vdst, 1, &cv);
            vkCmdCopyBuffer(cmd, isrc, idst, 1, &ci);
        };
        if (tex_mgr_) {
            // Submitted and waited for at start-up; once frames are running, recorded at the head of the next frame's own
            // commands, ahead of every draw, with the staging freed when that frame has finished (E7).
            tex_mgr_->submit_upload(record, { vs, is });
        } else {
            ctx_->immediate_submit(record);
            ctx_->destroy_buffer(vs);
            ctx_->destroy_buffer(is);
        }
    }

    MeshId id = static_cast<MeshId>(meshes_.size());
    meshes_.push_back(std::move(m));
    return id;
}

bool MeshManager::update_dynamic_mesh(MeshId id, const std::vector<Vertex>& verts, const std::vector<uint32_t>& indices) {
    if (id == kInvalidMesh || id >= meshes_.size()) return false;
    Mesh& m = meshes_[id];
    if (!m.is_dynamic) return false;
    const VkDeviceSize vb_sz = verts.size() * sizeof(Vertex);
    const VkDeviceSize ib_sz = indices.size() * sizeof(uint32_t);
    // This frame's set of the three (dyn_rings_): never the one a frame still in flight draws from. The buffers the mesh
    // was made with become set 0.
    auto ring_it = dyn_rings_.find(id);
    if (ring_it == dyn_rings_.end()) {
        ring_it = dyn_rings_.emplace(id, DynRing{}).first;
        ring_it->second.vb[0] = m.vertex_buf;
        ring_it->second.ib[0] = m.index_buf;
    }
    const uint32_t slot = dyn_frame_ % kDynRing;
    GpuBuffer& vb = ring_it->second.vb[slot];
    GpuBuffer& ib = ring_it->second.ib[slot];
    if (vb.buffer == VK_NULL_HANDLE || ib.buffer == VK_NULL_HANDLE || vb_sz > vb.size || ib_sz > ib.size) {
        // (this set was last drawn three frames ago, and that frame has finished: it can go)
        ctx_->destroy_buffer(vb);
        ctx_->destroy_buffer(ib);
        const VkDeviceSize want_v = std::max<VkDeviceSize>({ vb_sz, m.vertex_buf.size, 256 });
        const VkDeviceSize want_i = std::max<VkDeviceSize>({ ib_sz, m.index_buf.size, 256 });
        if (!ctx_->create_buffer(want_v, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, VMA_MEMORY_USAGE_AUTO_PREFER_HOST, true, vb) ||
            !ctx_->create_buffer(want_i, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, VMA_MEMORY_USAGE_AUTO_PREFER_HOST, true, ib)) {
            ctx_->destroy_buffer(vb);
            ctx_->destroy_buffer(ib);
            return false;   // the mesh keeps the set it drew last
        }
    }
    m.vertex_buf = vb;
    m.index_buf = ib;
    if (!verts.empty()) std::memcpy(m.vertex_buf.mapped, verts.data(), static_cast<size_t>(vb_sz));
    if (!indices.empty()) std::memcpy(m.index_buf.mapped, indices.data(), static_cast<size_t>(ib_sz));
    m.vertex_count = static_cast<uint32_t>(verts.size());
    m.index_count = static_cast<uint32_t>(indices.size());
    if (!m.submeshes.empty()) m.submeshes[0].index_count = m.index_count;
    return true;
}

MeshId MeshManager::find_cached(const std::string& rel_path) const {
    auto it = cache_.find(rel_path);
    return it != cache_.end() ? it->second : kInvalidMesh;
}

MeshId MeshManager::load_glb(const std::string& rel_path) {
    auto it = cache_.find(rel_path);
    if (it != cache_.end()) return it->second;
    // Asked for on the loader's worker and not in yet: it commits the finished request now or waits for the one being
    // parsed (true), or takes a queued one back so the blocking load below does it (false).
    if (miss_hook_ && miss_hook_(rel_path, false)) {
        it = cache_.find(rel_path);
        if (it != cache_.end()) return it->second;
    }

    const auto t0 = std::chrono::steady_clock::now();
    MeshData d;
    // Unreal slot materials for this mesh, one per glTF primitive in order (engine/tools/cook_materials.py).
    if (!parse_glb(rel_path, mat_lib_ ? mat_lib_->mesh_slots(rel_path) : nullptr, d)) return kInvalidMesh;
    const MeshId id = commit_parsed(std::move(d));
    if (late_log_ && id != kInvalidMesh) WARLOK_LOG_LATE_LOAD("mesh %s %.1f ms", rel_path.c_str(), ms_since(t0));
    return id;
}

// load_glb's second half, on the frame thread: the embedded images become textures, the arrays become buffers.
MeshId MeshManager::commit_parsed(MeshData&& d) {
    auto it = cache_.find(d.rel_path);
    if (it != cache_.end()) return it->second;
    if (!d.valid()) return kInvalidMesh;

    std::vector<TextureId> tex(d.images.size(), kInvalidTexture);
    if (tex_mgr_) {
        for (size_t i = 0; i < d.images.size(); ++i) {
            if (d.images[i].data.valid()) tex[i] = tex_mgr_->commit_decoded(d.images[i].key, std::move(d.images[i].data));
        }
    }
    for (size_t i = 0; i < d.submeshes.size(); ++i) {
        const int a = i < d.sub_albedo.size() ? d.sub_albedo[i] : -1;
        const int o = i < d.sub_orm.size() ? d.sub_orm[i] : -1;
        if (a >= 0) d.submeshes[i].albedo_tex = tex[static_cast<size_t>(a)];
        if (o >= 0) d.submeshes[i].orm_tex = tex[static_cast<size_t>(o)];
    }

    MeshId id = create_mesh(d.verts, d.indices, d.submeshes, false);
    if (id != kInvalidMesh) {
        meshes_[id].skeleton = std::move(d.skeleton);
        meshes_[id].is_skinned = d.is_skinned;
        cache_[d.rel_path] = id;
    }
    return id;
}

// load_glb's first half. Any thread: it reads the asset, parses it and decodes its embedded images, and touches nothing
// of the manager's.
bool MeshManager::parse_glb(const std::string& rel_path, const std::vector<int>* slot_mats, MeshData& out) {
    out = MeshData{};
    out.rel_path = rel_path;

    std::vector<uint8_t> bytes;
    if (!warlok::io::read_asset(rel_path, bytes) || bytes.empty()) {
        return false;
    }

    cgltf_options opts{};
    cgltf_data* data = nullptr;
    if (cgltf_parse(&opts, bytes.data(), bytes.size(), &data) != cgltf_result_success) {
        WARLOK_LOG_WARN("cgltf_parse failed for %s", rel_path.c_str());
        return false;
    }
    if (cgltf_load_buffers(&opts, data, rel_path.c_str()) != cgltf_result_success) {
        cgltf_free(data);
        WARLOK_LOG_WARN("cgltf_load_buffers failed for %s", rel_path.c_str());
        return false;
    }

    std::vector<Vertex>& all_verts = out.verts;
    std::vector<uint32_t>& all_indices = out.indices;
    std::vector<SubMesh>& submeshes = out.submeshes;
    Skeleton& skel = out.skeleton;
    bool has_skin = false;

    // Parse first skin if present
    if (data->skins_count > 0) {
        has_skin = true;
        const cgltf_skin& skin = data->skins[0];
        skel.joints.resize(skin.joints_count);
        std::unordered_map<const cgltf_node*, int> node_to_joint;
        for (cgltf_size j = 0; j < skin.joints_count; ++j) {
            node_to_joint[skin.joints[j]] = static_cast<int>(j);
        }
        std::vector<float> ibm_floats;
        if (skin.inverse_bind_matrices) {
            ibm_floats.resize(skin.joints_count * 16);
            cgltf_accessor_unpack_floats(skin.inverse_bind_matrices, ibm_floats.data(), ibm_floats.size());
        }
        for (cgltf_size j = 0; j < skin.joints_count; ++j) {
            const cgltf_node* jn = skin.joints[j];
            SkeletonJoint& sj = skel.joints[j];
            sj.name = jn->name ? jn->name : ("joint_" + std::to_string(j));
            skel.name_to_index[sj.name] = static_cast<int>(j);
            if (jn->parent && node_to_joint.count(jn->parent)) {
                sj.parent = node_to_joint[jn->parent];
            }
            if (jn->has_translation) sj.bind_t = {jn->translation[0], jn->translation[1], jn->translation[2]};
            if (jn->has_rotation) sj.bind_r = glm::quat(jn->rotation[3], jn->rotation[0], jn->rotation[1], jn->rotation[2]);
            if (jn->has_scale) sj.bind_s = {jn->scale[0], jn->scale[1], jn->scale[2]};
            if (ibm_floats.size() >= (j + 1) * 16) {
                sj.inv_bind = glm::make_mat4(&ibm_floats[j * 16]);
            }
            std::string low = sj.name;
            std::transform(low.begin(), low.end(), low.begin(), ::tolower);
            if (skel.pelvis_joint < 0 && (low.find("pelvis") != std::string::npos || low.find("hips") != std::string::npos)) {
                skel.pelvis_joint = static_cast<int>(j);
            }
        }
    }

    size_t prim_counter = 0;

    auto process_mesh = [&](const cgltf_mesh* cm, const glm::mat4& world_m, bool apply_xform) {
        glm::mat3 norm_m = apply_xform ? glm::transpose(glm::inverse(glm::mat3(world_m))) : glm::mat3(1.0f);
        for (cgltf_size pi = 0; pi < cm->primitives_count; ++pi) {
            const size_t prim_index = prim_counter++;
            const cgltf_primitive& prim = cm->primitives[pi];
            if (prim.type != cgltf_primitive_type_triangles) continue;

            const cgltf_accessor* pos_acc = nullptr;
            const cgltf_accessor* norm_acc = nullptr;
            const cgltf_accessor* uv0_acc = nullptr;
            const cgltf_accessor* uv1_acc = nullptr;
            const cgltf_accessor* col_acc = nullptr;
            const cgltf_accessor* jnt_acc = nullptr;
            const cgltf_accessor* wgt_acc = nullptr;
            const cgltf_accessor* tan_acc = nullptr;

            for (cgltf_size ai = 0; ai < prim.attributes_count; ++ai) {
                const auto& attr = prim.attributes[ai];
                switch (attr.type) {
                    case cgltf_attribute_type_position: pos_acc = attr.data; break;
                    case cgltf_attribute_type_normal: norm_acc = attr.data; break;
                    case cgltf_attribute_type_tangent: tan_acc = attr.data; break;
                    case cgltf_attribute_type_texcoord:
                        if (attr.index == 0) uv0_acc = attr.data;
                        else if (attr.index == 1) uv1_acc = attr.data;
                        break;
                    case cgltf_attribute_type_color:
                        if (attr.index == 0) col_acc = attr.data;
                        break;
                    case cgltf_attribute_type_joints:
                        if (attr.index == 0) jnt_acc = attr.data;
                        break;
                    case cgltf_attribute_type_weights:
                        if (attr.index == 0) wgt_acc = attr.data;
                        break;
                    default: break;
                }
            }
            if (!pos_acc || pos_acc->count == 0) continue;

            const uint32_t vbase = static_cast<uint32_t>(all_verts.size());
            const uint32_t ibase = static_cast<uint32_t>(all_indices.size());
            const size_t vc = pos_acc->count;
            all_verts.resize(vbase + vc);

            for (size_t i = 0; i < vc; ++i) {
                Vertex& v = all_verts[vbase + i];
                float tmp[4] = {0, 0, 0, 1};
                cgltf_accessor_read_float(pos_acc, i, tmp, 3);
                glm::vec3 p(tmp[0], tmp[1], tmp[2]);
                v.pos = apply_xform ? glm::vec3(world_m * glm::vec4(p, 1.0f)) : p;

                if (norm_acc) {
                    cgltf_accessor_read_float(norm_acc, i, tmp, 3);
                    glm::vec3 n(tmp[0], tmp[1], tmp[2]);
                    v.normal = glm::normalize(apply_xform ? (norm_m * n) : n);
                }
                if (tan_acc) {
                    tmp[3] = 1.0f;
                    cgltf_accessor_read_float(tan_acc, i, tmp, 4);
                    glm::vec3 t(tmp[0], tmp[1], tmp[2]);
                    if (apply_xform) t = glm::mat3(world_m) * t;
                    const float len = glm::length(t);
                    v.tangent = len > 1e-6f ? glm::vec4(t / len, tmp[3] < 0.0f ? -1.0f : 1.0f) : glm::vec4(1, 0, 0, 1);
                }
                if (uv0_acc) {
                    cgltf_accessor_read_float(uv0_acc, i, tmp, 2);
                    v.uv0 = {tmp[0], tmp[1]};
                }
                if (uv1_acc) {
                    cgltf_accessor_read_float(uv1_acc, i, tmp, 2);
                    v.uv1 = {tmp[0], tmp[1]};
                } else {
                    v.uv1 = v.uv0;
                }
                if (col_acc) {
                    tmp[0] = tmp[1] = tmp[2] = tmp[3] = 1.0f;
                    cgltf_accessor_read_float(col_acc, i, tmp, 4);
                    v.color = {tmp[0], tmp[1], tmp[2], tmp[3]};
                }
                if (jnt_acc) {
                    cgltf_uint jtmp[4] = {0, 0, 0, 0};
                    cgltf_accessor_read_uint(jnt_acc, i, jtmp, 4);
                    for (int k = 0; k < 4; ++k) v.joints[k] = static_cast<uint16_t>(jtmp[k]);
                }
                if (wgt_acc) {
                    cgltf_accessor_read_float(wgt_acc, i, v.weights, 4);
                }
            }

            if (prim.indices) {
                all_indices.reserve(all_indices.size() + prim.indices->count);
                for (size_t i = 0; i < prim.indices->count; ++i) {
                    all_indices.push_back(vbase + static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, i)));
                }
            } else {
                for (size_t i = 0; i < vc; ++i) all_indices.push_back(vbase + static_cast<uint32_t>(i));
            }

            SubMesh sm;
            int albedo_img = -1, orm_img = -1;
            sm.first_index = ibase;
            sm.index_count = static_cast<uint32_t>(all_indices.size()) - ibase;
            if (slot_mats && prim_index < slot_mats->size()) sm.material = (*slot_mats)[prim_index];
            if (prim.material) {
                const cgltf_material* mat = prim.material;
                if (mat->name) sm.material_name = mat->name;
                if (mat->has_pbr_metallic_roughness) {
                    const auto& pbr = mat->pbr_metallic_roughness;
                    sm.base_color = {pbr.base_color_factor[0], pbr.base_color_factor[1], pbr.base_color_factor[2], pbr.base_color_factor[3]};
                    sm.roughness = pbr.roughness_factor;
                    sm.metallic = pbr.metallic_factor;
                    if (pbr.base_color_texture.texture && pbr.base_color_texture.texture->image) {
                        albedo_img = decode_gltf_image(pbr.base_color_texture.texture->image, rel_path, true, out);
                    }
                    if (pbr.metallic_roughness_texture.texture && pbr.metallic_roughness_texture.texture->image) {
                        orm_img = decode_gltf_image(pbr.metallic_roughness_texture.texture->image, rel_path, false, out);
                    }
                }
            }
            submeshes.push_back(std::move(sm));
            out.sub_albedo.push_back(albedo_img);
            out.sub_orm.push_back(orm_img);
        }
    };

    if (data->nodes_count > 0) {
        for (cgltf_size ni = 0; ni < data->nodes_count; ++ni) {
            const cgltf_node* node = &data->nodes[ni];
            if (!node->mesh) continue;
            // For skinned meshes, vertices are in mesh space transformed by joints; don't bake node matrix.
            process_mesh(node->mesh, node_world_matrix(node), !has_skin);
        }
    } else {
        for (cgltf_size mi = 0; mi < data->meshes_count; ++mi) {
            process_mesh(&data->meshes[mi], glm::mat4(1.0f), false);
        }
    }

    cgltf_free(data);
    out.is_skinned = has_skin;
    return out.valid();
}

const AnimClip* MeshManager::find_anim_clip(const std::string& rel_path) const {
    auto it = anim_cache_.find(rel_path);
    return it != anim_cache_.end() ? &it->second : nullptr;
}

const AnimClip* MeshManager::commit_anim_clip(const std::string& rel_path, AnimClip&& clip) {
    auto it = anim_cache_.find(rel_path);
    if (it != anim_cache_.end()) return &it->second;
    auto [ins, _] = anim_cache_.emplace(rel_path, std::move(clip));
    return &ins->second;
}

const AnimClip* MeshManager::load_anim_clip(const std::string& rel_path) {
    auto it = anim_cache_.find(rel_path);
    if (it != anim_cache_.end()) return &it->second;
    if (miss_hook_ && miss_hook_(rel_path, true)) {
        it = anim_cache_.find(rel_path);
        if (it != anim_cache_.end()) return &it->second;
    }

    const auto t0 = std::chrono::steady_clock::now();
    AnimClip clip;
    if (!parse_anim_clip(rel_path, clip)) return nullptr;
    const AnimClip* kept = commit_anim_clip(rel_path, std::move(clip));
    if (late_log_) WARLOK_LOG_LATE_LOAD("anim %s %.1f ms", rel_path.c_str(), ms_since(t0));
    return kept;
}

// load_anim_clip's first half. Any thread.
bool MeshManager::parse_anim_clip(const std::string& rel_path, AnimClip& clip) {
    clip = AnimClip{};
    std::vector<uint8_t> bytes;
    if (!warlok::io::read_asset(rel_path, bytes) || bytes.empty()) return false;

    cgltf_options opts{};
    cgltf_data* data = nullptr;
    if (cgltf_parse(&opts, bytes.data(), bytes.size(), &data) != cgltf_result_success) return false;
    if (cgltf_load_buffers(&opts, data, rel_path.c_str()) != cgltf_result_success) {
        cgltf_free(data);
        return false;
    }

    clip.name = rel_path;
    clip.duration = 0.0f;

    if (data->animations_count > 0) {
        const cgltf_animation& anim = data->animations[0];
        for (cgltf_size ci = 0; ci < anim.channels_count; ++ci) {
            const cgltf_animation_channel& ch = anim.channels[ci];
            if (!ch.target_node || !ch.target_node->name || !ch.sampler || !ch.sampler->input || !ch.sampler->output) {
                continue;
            }
            const std::string jname = ch.target_node->name;
            auto tit = clip.track_by_joint.find(jname);
            size_t tidx = 0;
            if (tit == clip.track_by_joint.end()) {
                tidx = clip.tracks.size();
                clip.track_by_joint[jname] = tidx;
                AnimTrack tr;
                tr.joint_name = jname;
                clip.tracks.push_back(std::move(tr));
            } else {
                tidx = tit->second;
            }
            AnimTrack& tr = clip.tracks[tidx];
            const size_t n = ch.sampler->input->count;
            std::vector<float> times(n);
            for (size_t i = 0; i < n; ++i) {
                cgltf_accessor_read_float(ch.sampler->input, i, &times[i], 1);
                if (times[i] > clip.duration) clip.duration = times[i];
            }

            if (ch.target_path == cgltf_animation_path_type_translation) {
                tr.t_times = std::move(times);
                tr.t_vals.resize(n);
                for (size_t i = 0; i < n; ++i) {
                    float v[3]{};
                    cgltf_accessor_read_float(ch.sampler->output, i, v, 3);
                    tr.t_vals[i] = {v[0], v[1], v[2]};
                }
            } else if (ch.target_path == cgltf_animation_path_type_rotation) {
                tr.r_times = std::move(times);
                tr.r_vals.resize(n);
                for (size_t i = 0; i < n; ++i) {
                    float v[4]{0, 0, 0, 1};
                    cgltf_accessor_read_float(ch.sampler->output, i, v, 4);
                    tr.r_vals[i] = glm::normalize(glm::quat(v[3], v[0], v[1], v[2]));
                }
            } else if (ch.target_path == cgltf_animation_path_type_scale) {
                tr.s_times = std::move(times);
                tr.s_vals.resize(n);
                for (size_t i = 0; i < n; ++i) {
                    float v[3]{1, 1, 1};
                    cgltf_accessor_read_float(ch.sampler->output, i, v, 3);
                    tr.s_vals[i] = {v[0], v[1], v[2]};
                }
            }
        }
    }

    cgltf_free(data);
    if (clip.duration <= 0.001f) clip.duration = 1.0f;
    return true;
}

void build_procedural_hand_mesh(const std::array<glm::vec3, 26>& jp,
                                const std::array<float, 26>& jr,
                                std::vector<Vertex>& out_verts,
                                std::vector<uint32_t>& out_indices) {
    out_verts.clear();
    out_indices.clear();

    // XR_EXT_hand_tracking 26-joint bone chains (palm=0, wrist=1, thumb 2..5, index 6..10, middle 11..15, ring 16..20, little 21..25)
    static constexpr int kBones[][2] = {
        // Palm fan
        {1, 0}, {1, 2}, {1, 6}, {1, 11}, {1, 16}, {1, 21},
        {0, 7}, {0, 12}, {0, 17}, {0, 22},
        {7, 12}, {12, 17}, {17, 22},
        // Thumb
        {2, 3}, {3, 4}, {4, 5},
        // Index
        {6, 7}, {7, 8}, {8, 9}, {9, 10},
        // Middle
        {11, 12}, {12, 13}, {13, 14}, {14, 15},
        // Ring
        {16, 17}, {17, 18}, {18, 19}, {19, 20},
        // Little
        {21, 22}, {22, 23}, {23, 24}, {24, 25},
    };

    for (const auto& b : kBones) {
        const float ra = std::max(jr[b[0]], 0.006f);
        const float rb = std::max(jr[b[1]], 0.005f);
        append_capsule(jp[b[0]], jp[b[1]], ra, rb, out_verts, out_indices, 8);
    }
    // Knuckles & fingertips rounded caps
    static constexpr int kTips[] = {0, 3, 4, 5, 7, 8, 9, 10, 12, 13, 14, 15, 17, 18, 19, 20, 22, 23, 24, 25};
    for (int j : kTips) {
        append_icosphere_blob(jp[j], std::max(jr[j] * 1.05f, 0.006f), out_verts, out_indices, 3, 6);
    }
}

} // namespace warlok::render
