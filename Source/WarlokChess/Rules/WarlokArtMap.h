// Art mapping for the duel: Justin-approved art only (2026-10-18): the 32 repo card illustrations
// (no Hatsune Miku, no gold T_CardFrame), the 55 October Midjourney creatures, card_back.png and the
// terrain tiles. Same mapping as the Obsidian "Warlok Chess - Cards" note (Art mapping section) and the
// frozen web build (web/src/ui/art.ts). Returns content paths only: no UObject dependency.
#pragma once

#include "CoreMinimal.h"
#include "WarlokRulesCore.h"

namespace WarlokArt
{
	/** "mon_29" -> /Game/WarlokChess/Art/Creatures/T_Mon_29.T_Mon_29 ; "card_08" -> .../Art/Cards/T_Card_08 */
	WARLOKCHESS_API FString TexturePath(const FString& ArtId);
	WARLOKCHESS_API FString CardBackPath();

	/** Number monster (2-10 by suit) or royal (J/Q/K/A) art id for a hand card. */
	WARLOKCHESS_API FString CardArtId(const WarlokCore::FCard& Card);
	/** Fusion monster art id: per-element art for Pairs, else one per poker-hand tier. */
	WARLOKCHESS_API FString FusionArtId(WarlokCore::EHand Hand, WarlokCore::EElement Element);
	/** Art id for any piece on the board (leader, number monster or fusion). */
	WARLOKCHESS_API FString PieceArtId(const WarlokCore::FPiece& Piece);
	WARLOKCHESS_API FString LeaderArtId(int32 Player);
	/** Placeholder leader names ("The Ronin" / "The Red Count"): open question in the Cards note. */
	WARLOKCHESS_API FString LeaderName(int32 Player);
	/** Terrain tile texture path (walls use the Crush tile, as on the web). */
	WARLOKCHESS_API FString TerrainTexturePath(WarlokCore::ETerrainKind Terrain);

	/** Per-card 3D figure id (r3, integration agent): the card-catalog id (Saved/pipeline/cards/manifest.json) that names
	 *  /Game/WarlokChess/Figures/SM_Fig_<id>: "num_10s" (rank + suit letter), "royal_qh", "fusion_pair_gale",
	 *  "fusion_full_house", "leader_ronin", "leader_red_count", "leader_mira", "leader_bram". Presentation only. */
	WARLOKCHESS_API FString CardFigureId(const WarlokCore::FCard& Card);
	WARLOKCHESS_API FString FusionFigureId(WarlokCore::EHand Hand, WarlokCore::EElement Element);
	/** Quick-duel leaders: 0 = The Ronin, 1 = The Red Count. */
	WARLOKCHESS_API FString LeaderFigureId(int32 Player);
	/** Run rival leader by run node id (n1 Mira, n2 Bram, boss The Red Count). */
	WARLOKCHESS_API FString RivalFigureId(const FString& NodeId);
	/** Figure id for a board piece (leaders: LeaderFigureId(Owner); callers with run context use RivalFigureId). */
	WARLOKCHESS_API FString PieceFigureId(const WarlokCore::FPiece& Piece);
	/** Oct 30 2026 (Justin: "using our pieces that are animated. even for the fusions"): the model a board piece wears. A fusion
	 *  wears the rigged monster of its strongest number card (on a tie, the card of the fusion's element), and a fusion of royals
	 *  only its deck's 8, 9 or 10 of its element, so it walks, strikes and falls like the others; its card shows that monster too
	 *  (PieceTexturePath). Otherwise PieceFigureId, so a fusion of classic cards (no monster deck) keeps its statue. */
	WARLOKCHESS_API FString PieceModelId(const WarlokCore::FPiece& Piece);
	/** The height that model stands at, times its own: a fusion's grows with its hand, 1.1 for a Pair to 1.5 for a Royal Flush. */
	WARLOKCHESS_API float PieceModelScale(const WarlokCore::FPiece& Piece);
	/** Oct 30 2026 (Justin: animate the leaders): the rigged monster a leader wears, by its figure id (LeaderFigureId,
	 *  RivalFigureId), picked for likeness to its portrait: The Ronin the Ronin Duelist, Hana the Naginata Maiden, Ottilie the
	 *  Vampire Lady, Vesper the Flame Enchantress, Celestine the Moon Sorceress, Mira the Crystal Oracle, Silas the Astral
	 *  Magician, The Red Count the Fire Magus. "" when it has none or its content is missing (the leader keeps its statue). */
	WARLOKCHESS_API FString LeaderModelId(const FString& LeaderFigureId);
	/** That monster's height times its own so a leader stands at a captain's 90 cm, taller than the monsters round it. */
	WARLOKCHESS_API float LeaderModelScale(const FString& ModelId);

	/** r4 (integration agent): Justin's Midjourney card art (Saved/concepts/card_art_mj/MANIFEST.json, lead picks, 4:5 art
	 *  windows) by card-catalog id (the figure ids above: "num_2c", "royal_qh", "leader_mira"). Returns
	 *  /Game/WarlokChess/Art/CardsMJ/T_CardMJ_<id>.T_CardMJ_<id> for the 22 ids that have one while warlok.CardArtMJ is 1
	 *  (default; -WarlokCardArtMJ=0 or the console 0 = the previous art), else empty. Presentation only. */
	WARLOKCHESS_API FString MJTexturePath(const FString& FigureId);
	/** The one image per card (r3) every surface shows: the MJ art when there is one, else TexturePath(CardArtId(Card)). */
	WARLOKCHESS_API FString CardTexturePath(const WarlokCore::FCard& Card);
	/** Same for a board piece: MJ art by PieceFigureId, else TexturePath(PieceArtId(Piece)). A fusion that wears a monster
	 *  (PieceModelId) shows that monster's card art (Oct 30). */
	WARLOKCHESS_API FString PieceTexturePath(const WarlokCore::FPiece& Piece);
	/** Card ids with MJ art (for content checks). */
	WARLOKCHESS_API TArray<FString> MJCardArtIds();

	/** Every art id the mapping uses (for content checks). */
	WARLOKCHESS_API TArray<FString> AllMappedArtIds();
}
