#pragma once

#include "ui/ui_canvas.h"
#include "WarlokRulesCore.h"
#include "WarlokMonsterDecks.h"

#include <functional>
#include <string>
#include <unordered_map>

namespace warlok::ui {

// UTF-8 helper for UE-shim FString
std::string fstr_to_utf8(const FString& fs);
FString utf8_to_fstr(const std::string& s);

// Renders and caches authentic W1 worn poker card faces (today's ruleset) + card back.
class CardFaceCache {
public:
    bool init(render::TextureManager* tex_mgr, FontBank* fonts);
    void shutdown();

    render::TextureId get_card_face(const WarlokCore::FCard& card);
    // A fusion's face (WarlokDS::FaceFromFusion / FaceFromPiece): the fused monster on the W1 fusion frame, F in the corners
    // with its first card's suit, its hand on the type line, its burst as the text. Invalid if the cards make no fusion.
    render::TextureId get_fusion_face(const TArray<WarlokCore::FCard>& cards);
    render::TextureId card_back() const { return card_back_tex_; }
    // The same faces as CPU images, for the lid screen's canvas (its pages draw cards on the glass).
    const CpuImage* get_card_face_image(const WarlokCore::FCard& card);
    const CpuImage* card_back_image() const { return card_back_img_.w > 0 ? &card_back_img_ : nullptr; }

    // A face in three steps, so its painting can run off the frame thread (docs/XR_PORT_AUDIT.md E4). get_card_face and
    // get_fusion_face are the three in a row on the calling thread.
    //   1. face_spec / fusion_face_spec, on the frame thread: everything the painter needs from the rules, as plain text
    //      and numbers (the rules keep lazily built tables that are not safe to read from two threads).
    //   2. paint_face_image, on any thread with that thread's own FontBank: the CPU painter, no texture, no cache.
    //   3. commit_face, on the frame thread: makes the face's texture without waiting on the GPU and keeps it, with the
    //      CPU copy the lid's pages draw.
    struct FaceSpec {
        std::string key;                  // the cache key (card id, rank and suit; a fusion's name, suit and stats)
        bool fusion = false, is_num = false, is_trap = false, red = false;
        int suit = 0;                     // WarlokCore::ESuit
        std::string role;                 // the emblem before the type line: pawn, knight, bishop, rook, queen, king
        std::string art, art_fallback;    // cooked images ("" none): the card's art, then its monster's own card art
        std::string rank;                 // the corner index
        std::string name, type_line, atk, def, body, kind_label;
    };
    static std::string face_key(const WarlokCore::FCard& card);
    FaceSpec face_spec(const WarlokCore::FCard& card) const;
    bool fusion_face_spec(const TArray<WarlokCore::FCard>& cards, FaceSpec& out) const;
    // A leader's card for a battle's face-off (WarlokDS::FaceFromPiece for a piece without a card, as MakeFaceOff fills it,
    // WarlokDuelGameMode.cpp:2403-2408): K in the corners, LEADER on the type line, the leader's name and art.
    FaceSpec leader_face_spec(const std::string& name, const FString& art_game_path, int atk, int def) const;
    // A face's texture if it is in already (kInvalidTexture otherwise): never paints.
    render::TextureId face_if_ready(const std::string& key) const {
        const auto it = face_cache_.find(key);
        return it == face_cache_.end() ? render::kInvalidTexture : it->second;
    }
    static CpuImage paint_face_image(const FaceSpec& spec, FontBank& fonts);
    render::TextureId commit_face(const std::string& key, CpuImage&& img);
    bool has_face(const std::string& key) const { return face_cache_.find(key) != face_cache_.end(); }
    // A face that is not in yet asks the hook first (the asset loader commits a finished request, waits for one being
    // painted, or drops a queued one and returns false). With late logging on, a face then painted on the calling
    // thread is logged as "WARLOK_LOAD late: face <key> <ms>".
    void set_miss_hook(std::function<bool(const std::string& key)> hook) { miss_hook_ = std::move(hook); }
    void set_late_log(bool on) { late_log_ = on; }

private:
    render::TextureId resolve_face(const FaceSpec& spec);
    std::function<bool(const std::string&)> miss_hook_;
    bool late_log_ = false;
    render::TextureManager* tex_mgr_ = nullptr;
    FontBank* fonts_ = nullptr;
    render::TextureId card_back_tex_ = render::kInvalidTexture;
    std::unordered_map<std::string, render::TextureId> face_cache_;
    std::unordered_map<std::string, CpuImage> face_img_cache_;
    CpuImage card_back_img_;
};

// Maps a Warlok card or piece to its cooked rigged monster folder id (e.g. "sam_10s", "pilot_wraith_archer")
// and board height in meters (0.50m..0.78m scaled onto the 40cm tabletop).
std::string monster_rig_id_for_card(const WarlokCore::FCard& card, float* out_height_cm = nullptr);
std::string monster_rig_id_for_piece(const WarlokCore::FPiece& piece, float* out_height_cm = nullptr);

} // namespace warlok::ui
