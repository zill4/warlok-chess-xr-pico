#pragma once

// Unreal's materials, mesh slots and the XR set level, as cooked by engine/tools/cook_materials.py into
// assets_cooked/materials.json (2026-12-04). The renderer draws each glTF primitive with the material its Unreal
// slot uses, in the shader family of that material's base material (docs/VISUAL_PARITY_PLAN.md, phases 1-2).

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace warlok::render {

// One shader path per Unreal base material, matching its graph as the headset draws it (Config/DefaultEngine.ini:
// r.MobileHDR=False, so LDR with no tonemapper; the Android device profile's warlok.XR.SetLit 0 fake-lit set).
enum class MatFamily : int {
    Default = 0,      // anything unknown: lit PBR with the base texture
    Tile3D = 1,       // M_Tile3D: props, tile bodies and trim, the case
    XRSet = 2,        // M_XRSet (+ M_XRSetFade): the table set's mahogany, top, recess
    HallBaked = 3,    // M_XRHallBaked / M_XRHallBakedMasked: unlit, BaseTex(UV0) x Tint x LightTex(UV1) x LMScale
    HallBakedRefl = 4,// M_XRHallBakedRefl: the hall's baked light plus a cubemap reflection (marble, gold, wood)
    HallVC = 5,       // M_XRHallVC: unlit, BaseTex x Tint x vertex colour (the Tripo props)
    HallGlass = 6,    // M_XRHallGlass: glass and flames
    HallGlow = 7,     // M_XRHallGlow: additive candle glows
    Figure = 8,       // M_FigureV3 / M_FigureV4: never shiny (warlok.FigureRoughMin / FigureMetalScale)
    Glow = 9,         // M_WarlokGlow: unlit emissive (START button, stamps, rings)
    AddGlow = 10,     // M_XRRealmGlow / M_XRSpriteAdd: additive sprites
    RealmLit = 11,    // M_XRRealmLit
    Translucent = 12, // M_XRSetGlass and other translucent lit glass
    Fx = 13,          // M_FX_* animated terrain features
    DuelSmoke = 14,   // M_PR_DuelSmoke: the duel room's dome (two panning smoke layers over the backdrop)
    DuelFloor = 15,   // M_XRDuelFloor: the duel room's marble floor, fading to the smoke at its edge
    TileMarble = 16,  // M_TileMarble: procedural marble in Unreal world space (the terrain kit's square tops)
    TileTopWorld = 17,// M_TileTopWorldV2: ivory / nebula square tops mapped by Unreal world XY
    // The terrain tiles' animated slots (Tools/setup_fx_content.py), each a transcription of its graph:
    FxWater = 18,     // M_FX_Water: two panning ripple normals, depth tint, foam, fresnel sheen
    FxLava = 19,      // M_FX_Lava: emissive map through panning noise, crust and hot cores, pulse
    FxDisk = 20,      // M_FX_AccretionDisk: polar spiral bands round the hole, the rotating disk map
    FxVoid = 21,      // M_FX_Void: unlit black with a violet photon ring and star glints
    FxGlowPulse = 22, // M_FX_GlowPulse: emissive x pulse x lightning strobe x crawling noise
    FxHighlight = 23, // M_FX_BoardHighlight: additive square / ring frame with corner stars (move, target, select)
    FxStarGround = 24,// M_FX_StarGround: the Crush ground as space (nebula, twinkling stars)
    Tile3DEmissive = 25, // M_Tile3D_Emissive: M_Tile3D plus a panned, pulsed, noise-flowed emissive map
};

enum class MatBlend : int { Opaque = 0, Masked = 1, Translucent = 2, Additive = 3 };

struct MatTexture {
    enum class Kind : int { White = 0, FlatNormal = 1, Srgb = 2, Linear = 3, Normal = 4 };
    std::string path;  // cooked path, "" for the built-in white / flat normal
    Kind kind = Kind::White;
    bool clamp = false;
};

struct MaterialDef {
    std::string path;    // Unreal object path
    std::string family_name;
    MatFamily family = MatFamily::Default;
    MatBlend blend = MatBlend::Opaque;
    bool unlit = false;
    bool two_sided = false;
    float mask_clip = 0.3333f;
    std::unordered_map<std::string, float> scalars;
    std::unordered_map<std::string, glm::vec4> vectors;
    std::unordered_map<std::string, MatTexture> textures;
    std::unordered_map<std::string, bool> statics;

    float scalar(const std::string& name, float def) const;
    glm::vec4 vector(const std::string& name, const glm::vec4& def) const;
    const MatTexture* texture(const std::string& name) const;
};

// An Unreal socket in its mesh's space (cm, Z up, left-handed), as UStaticMeshSocket keeps it.
struct UeSocket {
    glm::vec3 loc{0.0f};
    glm::vec4 quat{0.0f, 0.0f, 0.0f, 1.0f}; // x, y, z, w
    glm::vec3 scale{1.0f};
};

struct LevelMesh {
    std::string actor;
    std::string mesh;                       // cooked mesh path
    glm::mat4 model{1.0f};                  // engine space
    std::vector<int> materials;             // per primitive, after the component's overrides (-1 = slot default)
    bool cast_shadow = true;
    bool visible = true;
};

struct LevelLight {
    std::string actor;
    std::string cls;                        // SpotLightComponent, PointLightComponent, SkyLightComponent, ...
    glm::vec3 pos{0.0f};
    glm::vec3 dir{0.0f, -1.0f, 0.0f};
    glm::vec3 color{1.0f};
    float intensity = 0.0f;                 // as Unreal has it (candelas for the spot)
    float intensity_1m = 0.0f;              // the engine's intensity at 1 m (Unreal's falloff in uu, see the cooker)
    float radius_m = 0.0f;
    float inner_cone_deg = 0.0f;
    float outer_cone_deg = 44.0f;
    bool cast_shadows = false;
    bool visible = true;
    std::string cubemap;                    // sky light: cooked lat-long .hdr
};

class MaterialLibrary {
public:
    bool load(const std::string& rel_path = "materials.json");
    bool loaded() const { return loaded_; }

    int find(const std::string& unreal_path) const;
    const MaterialDef* get(int index) const;
    size_t size() const { return defs_.size(); }

    // Material index per glTF primitive of a cooked mesh, or nullptr if the mesh has no record.
    const std::vector<int>* mesh_slots(const std::string& mesh_rel_path) const;
    // Unreal's slot names (Top, Trim, Body, Feature...) in the same order, or nullptr.
    const std::vector<std::string>* mesh_slot_names(const std::string& mesh_rel_path) const;
    // Every cooked mesh with a slot record.
    std::vector<std::string> mesh_paths() const;
    // A runtime copy of a material with some parameters changed (Unreal's MID), for set-up before
    // Renderer::set_material_library. Returns the new index, or -1 if src is unknown.
    int add_variant(int src, const std::string& name, const std::unordered_map<std::string, float>& scalars,
                    const std::unordered_map<std::string, glm::vec4>& vectors);

    // Unreal sockets and local bounds (cm) of a cooked mesh; nullptr / false when it has none.
    const UeSocket* socket(const std::string& mesh_rel_path, const std::string& name) const;
    bool ue_bounds(const std::string& mesh_rel_path, glm::vec3& out_min, glm::vec3& out_max) const;

    const std::vector<LevelMesh>& level_meshes() const { return level_meshes_; }
    const std::vector<LevelLight>& level_lights() const { return level_lights_; }
    const LevelLight* level_light(const std::string& cls) const;

    static MatFamily family_of(const std::string& base_material_name);

    // A material the game makes at runtime, as Unreal's code makes a MID (the START face's green M_WarlokGlow). Add before
    // Renderer::set_material_library, which sizes its tables.
    int add_runtime_material(MaterialDef def);

private:
    bool loaded_ = false;
    std::vector<MaterialDef> defs_;
    std::unordered_map<std::string, int> by_path_;
    std::unordered_map<std::string, std::vector<int>> mesh_slots_;
    std::unordered_map<std::string, std::vector<std::string>> mesh_slot_names_;
    std::unordered_map<std::string, std::unordered_map<std::string, UeSocket>> mesh_sockets_;
    std::unordered_map<std::string, std::pair<glm::vec3, glm::vec3>> mesh_bounds_;
    std::vector<LevelMesh> level_meshes_;
    std::vector<LevelLight> level_lights_;
};

} // namespace warlok::render
