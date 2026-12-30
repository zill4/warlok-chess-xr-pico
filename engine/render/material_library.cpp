#include "render/material_library.h"

#include "core/log.h"
#include "render/asset_io.h"

#include "json.hpp"

namespace warlok::render {

using nlohmann::json;

float MaterialDef::scalar(const std::string& name, float def) const {
    auto it = scalars.find(name);
    return it == scalars.end() ? def : it->second;
}

glm::vec4 MaterialDef::vector(const std::string& name, const glm::vec4& def) const {
    auto it = vectors.find(name);
    return it == vectors.end() ? def : it->second;
}

const MatTexture* MaterialDef::texture(const std::string& name) const {
    auto it = textures.find(name);
    return it == textures.end() ? nullptr : &it->second;
}

MatFamily MaterialLibrary::family_of(const std::string& b) {
    if (b == "M_TileMarble") return MatFamily::TileMarble;
    if (b == "M_TileTopWorldV2" || b == "M_TileTopWorld") return MatFamily::TileTopWorld;
    if (b == "M_Tile3D") return MatFamily::Tile3D;
    if (b == "M_Tile3D_Emissive") return MatFamily::Tile3DEmissive;
    if (b == "M_FX_Water") return MatFamily::FxWater;
    if (b == "M_FX_Lava") return MatFamily::FxLava;
    if (b == "M_FX_AccretionDisk") return MatFamily::FxDisk;
    if (b == "M_FX_Void") return MatFamily::FxVoid;
    if (b == "M_FX_GlowPulse") return MatFamily::FxGlowPulse;
    if (b == "M_FX_BoardHighlight") return MatFamily::FxHighlight;
    if (b == "M_FX_StarGround") return MatFamily::FxStarGround;
    if (b == "M_XRSet" || b == "M_XRSetFade" || b == "M_XRSetFakeLit") return MatFamily::XRSet;
    if (b == "M_XRHallBaked" || b == "M_XRHallBakedMasked" || b == "M_XRHall") return MatFamily::HallBaked;
    if (b == "M_XRHallBakedRefl") return MatFamily::HallBakedRefl;
    if (b == "M_PR_DuelSmoke" || b == "M_XRDuelSmoke") return MatFamily::DuelSmoke;
    if (b == "M_XRDuelFloor") return MatFamily::DuelFloor;
    if (b == "M_XRHallVC") return MatFamily::HallVC;
    if (b == "M_XRHallGlass") return MatFamily::HallGlass;
    if (b == "M_XRHallGlow") return MatFamily::HallGlow;
    if (b == "M_FigureV3" || b == "M_FigureV4") return MatFamily::Figure;
    if (b == "M_WarlokGlow") return MatFamily::Glow;
    if (b == "M_XRRealmGlow" || b == "M_XRSpriteAdd" || b == "M_XRSprite") return MatFamily::AddGlow;
    if (b == "M_XRRealmLit") return MatFamily::RealmLit;
    if (b == "M_XRSetGlass") return MatFamily::Translucent;
    if (b.rfind("M_FX_", 0) == 0) return MatFamily::Fx;
    return MatFamily::Default;
}

static MatBlend blend_of(const std::string& s) {
    if (s == "masked") return MatBlend::Masked;
    if (s == "translucent") return MatBlend::Translucent;
    if (s == "additive") return MatBlend::Additive;
    return MatBlend::Opaque;
}

static MatTexture::Kind kind_of(const std::string& s) {
    if (s == "srgb") return MatTexture::Kind::Srgb;
    if (s == "linear") return MatTexture::Kind::Linear;
    if (s == "normal") return MatTexture::Kind::Normal;
    if (s == "flat_normal") return MatTexture::Kind::FlatNormal;
    return MatTexture::Kind::White;
}

static glm::vec3 vec3_of(const json& j, const glm::vec3& def) {
    if (!j.is_array() || j.size() < 3) return def;
    return {j[0].get<float>(), j[1].get<float>(), j[2].get<float>()};
}

bool MaterialLibrary::load(const std::string& rel_path) {
    std::string text;
    if (!io::read_asset_text(rel_path, text) || text.empty()) {
        WARLOK_LOG_WARN("MaterialLibrary: %s not found; meshes keep their glTF materials", rel_path.c_str());
        return false;
    }
    json root = json::parse(text, nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        WARLOK_LOG_WARN("MaterialLibrary: %s did not parse", rel_path.c_str());
        return false;
    }

    for (auto it = root["materials"].begin(); it != root["materials"].end(); ++it) {
        const json& m = it.value();
        MaterialDef d;
        d.path = it.key();
        d.family_name = m.value("family", "");
        d.family = family_of(d.family_name);
        d.blend = blend_of(m.value("blend", "opaque"));
        d.unlit = m.value("shading", "") == "unlit";
        d.two_sided = m.value("two_sided", false);
        d.mask_clip = m.value("mask_clip", 0.3333f);
        for (auto s = m["scalars"].begin(); s != m["scalars"].end(); ++s) d.scalars[s.key()] = s.value().get<float>();
        for (auto v = m["vectors"].begin(); v != m["vectors"].end(); ++v) {
            const json& a = v.value();
            d.vectors[v.key()] = glm::vec4(a[0].get<float>(), a[1].get<float>(), a[2].get<float>(), a.size() > 3 ? a[3].get<float>() : 1.0f);
        }
        for (auto t = m["textures"].begin(); t != m["textures"].end(); ++t) {
            MatTexture mt;
            mt.path = t.value().value("path", "");
            mt.kind = kind_of(t.value().value("kind", "white"));
            mt.clamp = t.value().value("address", "") == "TA_CLAMP";
            d.textures[t.key()] = std::move(mt);
        }
        if (m.contains("statics")) {
            for (auto s = m["statics"].begin(); s != m["statics"].end(); ++s) d.statics[s.key()] = s.value().get<bool>();
        }
        by_path_[d.path] = static_cast<int>(defs_.size());
        defs_.push_back(std::move(d));
    }

    for (auto it = root["mesh_slots"].begin(); it != root["mesh_slots"].end(); ++it) {
        std::vector<int> v;
        for (const auto& p : it.value()) v.push_back(find(p.get<std::string>()));
        mesh_slots_[it.key()] = std::move(v);
    }

    if (root.contains("mesh_slot_names")) {
        for (auto it = root["mesh_slot_names"].begin(); it != root["mesh_slot_names"].end(); ++it) {
            std::vector<std::string> v;
            for (const auto& p : it.value()) v.push_back(p.is_string() ? p.get<std::string>() : std::string());
            mesh_slot_names_[it.key()] = std::move(v);
        }
    }
    if (root.contains("mesh_sockets")) {
        for (auto it = root["mesh_sockets"].begin(); it != root["mesh_sockets"].end(); ++it) {
            auto& dst = mesh_sockets_[it.key()];
            for (auto so = it.value().begin(); so != it.value().end(); ++so) {
                UeSocket s;
                s.loc = vec3_of(so.value()["loc"], s.loc);
                const json& q = so.value()["quat"];
                if (q.is_array() && q.size() == 4) s.quat = glm::vec4(q[0].get<float>(), q[1].get<float>(), q[2].get<float>(), q[3].get<float>());
                s.scale = vec3_of(so.value()["scale"], s.scale);
                dst[so.key()] = s;
            }
        }
    }
    if (root.contains("mesh_bounds_ue")) {
        for (auto it = root["mesh_bounds_ue"].begin(); it != root["mesh_bounds_ue"].end(); ++it) {
            mesh_bounds_[it.key()] = { vec3_of(it.value()["min"], glm::vec3(0.0f)), vec3_of(it.value()["max"], glm::vec3(0.0f)) };
        }
    }

    const json& lv = root["level"];
    for (const auto& m : lv["meshes"]) {
        LevelMesh lm;
        lm.actor = m.value("actor", "");
        lm.mesh = m.value("mesh", "");
        const json& mm = m["model"];
        for (int i = 0; i < 16 && i < static_cast<int>(mm.size()); ++i) lm.model[i / 4][i % 4] = mm[i].get<float>();
        for (const auto& p : m["materials"]) lm.materials.push_back(p.is_string() ? find(p.get<std::string>()) : -1);
        lm.cast_shadow = m.value("cast_shadow", true);
        lm.visible = m.value("visible", true);
        level_meshes_.push_back(std::move(lm));
    }
    for (const auto& l : lv["lights"]) {
        LevelLight ll;
        ll.actor = l.value("actor", "");
        ll.cls = l.value("class", "");
        ll.pos = vec3_of(l["pos"], ll.pos);
        ll.dir = vec3_of(l["dir"], ll.dir);
        ll.color = vec3_of(l["color"], ll.color);
        ll.intensity = l.value("intensity", 0.0f);
        ll.intensity_1m = l.value("intensity_1m", 0.0f);
        ll.radius_m = l.value("radius_m", 0.0f);
        ll.inner_cone_deg = l.value("inner_cone_angle", 0.0f);
        ll.outer_cone_deg = l.value("outer_cone_angle", 44.0f);
        ll.cast_shadows = l.value("cast_shadows", false);
        ll.visible = l.value("visible", true);
        ll.cubemap = l.value("cubemap", "");
        level_lights_.push_back(std::move(ll));
    }

    loaded_ = true;
    WARLOK_LOG_INFO("MaterialLibrary: %zu materials, %zu meshes, %zu level meshes, %zu lights",
                    defs_.size(), mesh_slots_.size(), level_meshes_.size(), level_lights_.size());
    return true;
}

int MaterialLibrary::add_runtime_material(MaterialDef def) {
    def.family = family_of(def.family_name);
    by_path_[def.path] = static_cast<int>(defs_.size());
    defs_.push_back(std::move(def));
    return static_cast<int>(defs_.size()) - 1;
}

int MaterialLibrary::find(const std::string& unreal_path) const {
    auto it = by_path_.find(unreal_path);
    return it == by_path_.end() ? -1 : it->second;
}

const MaterialDef* MaterialLibrary::get(int index) const {
    return (index >= 0 && index < static_cast<int>(defs_.size())) ? &defs_[static_cast<size_t>(index)] : nullptr;
}

const std::vector<int>* MaterialLibrary::mesh_slots(const std::string& mesh_rel_path) const {
    auto it = mesh_slots_.find(mesh_rel_path);
    return it == mesh_slots_.end() ? nullptr : &it->second;
}

const std::vector<std::string>* MaterialLibrary::mesh_slot_names(const std::string& mesh_rel_path) const {
    auto it = mesh_slot_names_.find(mesh_rel_path);
    return it == mesh_slot_names_.end() ? nullptr : &it->second;
}

std::vector<std::string> MaterialLibrary::mesh_paths() const {
    std::vector<std::string> out;
    out.reserve(mesh_slots_.size());
    for (const auto& kv : mesh_slots_) out.push_back(kv.first);
    return out;
}

int MaterialLibrary::add_variant(int src, const std::string& name, const std::unordered_map<std::string, float>& scalars,
                                 const std::unordered_map<std::string, glm::vec4>& vectors) {
    const MaterialDef* s = get(src);
    if (!s) return -1;
    const std::string path = "runtime:" + name;
    if (int found = find(path); found >= 0) return found;
    MaterialDef d = *s;
    d.path = path;
    for (const auto& kv : scalars) d.scalars[kv.first] = kv.second;
    for (const auto& kv : vectors) d.vectors[kv.first] = kv.second;
    return add_runtime_material(std::move(d));
}

const UeSocket* MaterialLibrary::socket(const std::string& mesh_rel_path, const std::string& name) const {
    auto it = mesh_sockets_.find(mesh_rel_path);
    if (it == mesh_sockets_.end()) return nullptr;
    auto s = it->second.find(name);
    return s == it->second.end() ? nullptr : &s->second;
}

bool MaterialLibrary::ue_bounds(const std::string& mesh_rel_path, glm::vec3& out_min, glm::vec3& out_max) const {
    auto it = mesh_bounds_.find(mesh_rel_path);
    if (it == mesh_bounds_.end()) return false;
    out_min = it->second.first;
    out_max = it->second.second;
    return true;
}

const LevelLight* MaterialLibrary::level_light(const std::string& cls) const {
    for (const auto& l : level_lights_) {
        if (l.cls == cls) return &l;
    }
    return nullptr;
}

} // namespace warlok::render
