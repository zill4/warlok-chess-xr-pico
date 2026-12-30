#include "WarlokArtMap.h"
#include "WarlokMonsterDecks.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/PackageName.h"

namespace
{
	// r4 (integration agent): Justin's Midjourney card art as the canonical art for the cards that have it.
	TAutoConsoleVariable<int32> CVarWarlokCardArtMJ(TEXT("warlok.CardArtMJ"), 1,
		TEXT("1 (default) = Justin's Midjourney card art (Art/CardsMJ, 22 cards: leaders Mira / Bram, number monsters, royals) ")
		TEXT("on the board card, hand, info bar, face-off and fusion reveal; 0 = the previous art (T_Mon / T_Card). Cards made ")
		TEXT("after the change pick it up (next duel)."), ECVF_Default);

	// Saved/concepts/card_art_mj/MANIFEST.json (lead, 2026-10-20), imported by Tools/setup_figures_content.py.
	const TCHAR* GMJCardArt[] = {
		TEXT("leader_bram"), TEXT("leader_mira"),
		TEXT("num_2c"), TEXT("num_3s"), TEXT("num_5s"), TEXT("num_6c"), TEXT("num_7d"), TEXT("num_8d"), TEXT("num_8h"), TEXT("num_9h"),
		// Oct 24 2026: every other number card shows its board figure's Midjourney concept (4:5 crop), so the card in your
		// hand and the figure on the board are the same creature. 10D keeps Justin's Ace Kunoichi (T_Card_AceKunoichi).
		TEXT("num_2s"), TEXT("num_4s"), TEXT("num_6s"), TEXT("num_7s"), TEXT("num_8s"), TEXT("num_9s"), TEXT("num_10s"),
		TEXT("num_2h"), TEXT("num_3h"), TEXT("num_4h"), TEXT("num_5h"), TEXT("num_6h"), TEXT("num_7h"), TEXT("num_10h"),
		TEXT("num_2d"), TEXT("num_3d"), TEXT("num_4d"), TEXT("num_5d"), TEXT("num_6d"), TEXT("num_9d"),
		TEXT("num_3c"), TEXT("num_4c"), TEXT("num_5c"), TEXT("num_7c"), TEXT("num_8c"), TEXT("num_9c"), TEXT("num_10c"),
		// Oct 24 2026 (overnight): the fusions and the two quick-duel leaders, made the same way from their figures.
		TEXT("fusion_pair_ember"), TEXT("fusion_pair_gale"), TEXT("fusion_pair_stone"), TEXT("fusion_pair_tide"), TEXT("fusion_two_pair"),
		TEXT("fusion_three"), TEXT("fusion_straight"), TEXT("fusion_flush"), TEXT("fusion_full_house"), TEXT("fusion_four"),
		TEXT("fusion_straight_flush"), TEXT("fusion_royal_flush"), TEXT("leader_ronin"), TEXT("leader_red_count"),
		// Oct 24 2026 (overnight, six tables): the court rivals Hana, Silas Marrow and Vesper, from their new Tripo figures.
		TEXT("leader_hana"), TEXT("leader_silas"), TEXT("leader_vesper"), TEXT("leader_ottilie"), TEXT("leader_celestine"),
		// Oct 24 2026 (overnight, more generations): the element versions of the fusion tiers (FusionFigureId).
		TEXT("fusion_two_pair_gale"), TEXT("fusion_two_pair_tide"), TEXT("fusion_two_pair_stone"),
		TEXT("fusion_three_tide"), TEXT("fusion_three_stone"), TEXT("fusion_three_ember"),
		TEXT("fusion_straight_gale"), TEXT("fusion_straight_tide"), TEXT("fusion_straight_stone"),
		TEXT("fusion_flush_gale"), TEXT("fusion_flush_stone"), TEXT("fusion_flush_ember"),
		TEXT("fusion_full_house_gale"), TEXT("fusion_full_house_tide"), TEXT("fusion_full_house_ember"),
		TEXT("fusion_four_tide"), TEXT("fusion_four_stone"), TEXT("fusion_four_ember"),
		TEXT("fusion_straight_flush_gale"), TEXT("fusion_straight_flush_stone"), TEXT("fusion_straight_flush_ember"),
		TEXT("royal_ad"), TEXT("royal_ah"), TEXT("royal_as"), TEXT("royal_jc"), TEXT("royal_jd"), TEXT("royal_jh"),
		TEXT("royal_kc"), TEXT("royal_kd"), TEXT("royal_kh"), TEXT("royal_qc"), TEXT("royal_qd"), TEXT("royal_qs") };

	bool UseMJCardArt()
	{
		static bool bParsed = false;
		if (!bParsed)
		{
			bParsed = true;
			int32 FromCmd = 1;
			if (FParse::Value(FCommandLine::Get(), TEXT("WarlokCardArtMJ="), FromCmd)) { CVarWarlokCardArtMJ->Set(FromCmd, ECVF_SetByCommandline); }
		}
		return CVarWarlokCardArtMJ.GetValueOnAnyThread() != 0;
	}
}

namespace WarlokArt
{
	using namespace WarlokCore;
	using WarlokCore::ESuit; // not the game module's global ::ESuit (unity builds)
	using WarlokCore::FCombatOutcome;

	// ranks 2..10 per suit, weak -> strong (S wind/mountain, H water/sea, D earth/wasteland, C fire/volcano)
	static const TCHAR* GMonster[4][9] = {
		{ TEXT("mon_29"), TEXT("mon_05"), TEXT("mon_22"), TEXT("mon_17"), TEXT("mon_27"), TEXT("mon_33"), TEXT("mon_21"), TEXT("mon_44"), TEXT("mon_28") },
		{ TEXT("mon_45"), TEXT("mon_01"), TEXT("mon_06"), TEXT("mon_11"), TEXT("mon_23"), TEXT("mon_14"), TEXT("mon_47"), TEXT("mon_08"), TEXT("mon_10") },
		// 10 of diamonds: Justin's own Ace Kunoichi card (r3 assumption, integration agent; T_Card_AceKunoichi is imported
		// from WarlokChess/Art/DS/art_ace_kunoichi.jpg by Tools/setup_figures_content.py). Revert: mon_38 (rock golem).
		{ TEXT("mon_43"), TEXT("mon_46"), TEXT("mon_25"), TEXT("mon_09"), TEXT("mon_42"), TEXT("mon_13"), TEXT("mon_37"), TEXT("mon_48"), TEXT("card_AceKunoichi") },
		{ TEXT("mon_39"), TEXT("mon_07"), TEXT("mon_49"), TEXT("mon_32"), TEXT("mon_41"), TEXT("mon_20"), TEXT("mon_51"), TEXT("mon_02"), TEXT("mon_03") },
	};
	// indexed by EHand (High, Pair, TwoPair, Three, Straight, Flush, FullHouse, Four, StraightFlush, RoyalFlush)
	static const TCHAR* GFusion[10] = {
		TEXT("card_21"), TEXT("card_21"), TEXT("card_14"), TEXT("card_05"), TEXT("card_16"),
		TEXT("card_04"), TEXT("card_24"), TEXT("card_06"), TEXT("card_31"), TEXT("card_01") };

	FString TexturePath(const FString& ArtId)
	{
		FString Kind, Num;
		if (!ArtId.Split(TEXT("_"), &Kind, &Num)) { return FString(); }
		const FString Name = (Kind == TEXT("mon") ? TEXT("T_Mon_") : TEXT("T_Card_")) + Num;
		const FString Folder = Kind == TEXT("mon") ? TEXT("Creatures") : TEXT("Cards");
		return FString::Printf(TEXT("/Game/WarlokChess/Art/%s/%s.%s"), *Folder, *Name, *Name);
	}

	FString CardBackPath() { return TEXT("/Game/WarlokChess/Art/T_CardBack_V1.T_CardBack_V1"); }

	FString CardArtId(const FCard& Card)
	{
		switch (Card.Rank)
		{
		case 11: return TEXT("card_11"); // J Power-Up: chrome gunslinger
		case 12: return TEXT("card_27"); // Q Heal: priestess
		case 13: return TEXT("card_28"); // K Spellbind: praying woman
		case 14: return TEXT("card_03"); // A Direct Strike: crimson bird on the skull
		default: return GMonster[static_cast<int32>(Card.Suit)][FMath::Clamp(Card.Rank, 2, 10) - 2];
		}
	}

	FString FusionArtId(EHand Hand, EElement Element)
	{
		if (Hand == EHand::Pair)
		{
			switch (Element)
			{
			case EElement::Wind:  return TEXT("card_20");
			case EElement::Water: return TEXT("card_17");
			case EElement::Earth: return TEXT("card_25");
			case EElement::Fire:  return TEXT("card_21");
			default: break;
			}
		}
		return GFusion[static_cast<int32>(Hand)];
	}

	FString LeaderArtId(int32 Player) { return Player == 0 ? TEXT("card_08") : TEXT("card_22"); }
	FString LeaderName(int32 Player) { return Player == 0 ? TEXT("The Ronin") : TEXT("The Red Count"); }

	FString PieceArtId(const FPiece& Piece)
	{
		if (Piece.Kind == EPieceKind::Leader) { return LeaderArtId(Piece.Owner); }
		if (Piece.bFusion) { return FusionArtId(Piece.FusionHand, Piece.Element); }
		return Piece.bHasCard ? CardArtId(Piece.Card) : FString();
	}

	FString TerrainTexturePath(ETerrainKind Terrain)
	{
		const TCHAR* Name = TEXT("Field");
		switch (Terrain)
		{
		case ETerrainKind::Mountain:  Name = TEXT("Mountain"); break;
		case ETerrainKind::Sea:       Name = TEXT("Sea"); break;
		case ETerrainKind::Wasteland: Name = TEXT("Desert"); break;
		case ETerrainKind::Volcano:   Name = TEXT("Volcano"); break;
		case ETerrainKind::Wall:      Name = TEXT("Crush"); break;
		// Backlog B6 PLACEHOLDER art: borrowed tiles (the board tints Forest/Meadow/Toon).
		case ETerrainKind::Dark:      Name = TEXT("Graveyard"); break;
		case ETerrainKind::Crush:     Name = TEXT("Crush"); break;
		case ETerrainKind::Toon:      Name = TEXT("Church"); break;
		default: break;
		}
		return FString::Printf(TEXT("/Game/WarlokChess/Terrain/T_Terrain_%s.T_Terrain_%s"), Name, Name);
	}

	// Oct 26 2026: a monster shows only where its content is in the build. /Game/WarlokChess/Monsters is not in
	// DirectoriesToAlwaysCook (about 2 GB of models and 2K textures, an XR memory question for Justin), so a packaged
	// build keeps the classic figures and art for monster-deck cards instead of blank cards.
	static bool MonsterContentPresent(const TCHAR* Rig)
	{
		static TMap<FString, bool> Cache;
		if (const bool* Hit = Cache.Find(Rig)) { return *Hit; }
		const bool bHas = FPackageName::DoesPackageExist(FString::Printf(TEXT("/Game/WarlokChess/Monsters/%s/SK_Mon_%s"), Rig, Rig));
		Cache.Add(Rig, bHas);
		return bHas;
	}

	FString CardFigureId(const FCard& Card)
	{
		// Oct 26 2026: a monster deck's number card is its monster ("drg_9c"): its own model, clips and card art.
		const FString Monster = WarlokMonsters::MonsterIdOfCard(Card);
		if (!Monster.IsEmpty())
		{
			const TCHAR* Rig = WarlokMonsters::RigId(Monster);
			if (Rig && MonsterContentPresent(Rig)) { return Monster; }
		}
		static const TCHAR* SuitLow[4] = { TEXT("s"), TEXT("h"), TEXT("d"), TEXT("c") };
		const int32 S = FMath::Clamp(static_cast<int32>(Card.Suit), 0, 3);
		switch (Card.Rank)
		{
		case 11: return FString::Printf(TEXT("royal_j%s"), SuitLow[S]);
		case 12: return FString::Printf(TEXT("royal_q%s"), SuitLow[S]);
		case 13: return FString::Printf(TEXT("royal_k%s"), SuitLow[S]);
		case 14: return FString::Printf(TEXT("royal_a%s"), SuitLow[S]);
		default: return FString::Printf(TEXT("num_%d%s"), FMath::Clamp(Card.Rank, 2, 10), SuitLow[S]);
		}
	}

	FString FusionFigureId(EHand Hand, EElement Element)
	{
		if (Hand == EHand::Pair || Hand == EHand::High)
		{
			switch (Element)
			{
			case EElement::Wind:  return TEXT("fusion_pair_gale");
			case EElement::Water: return TEXT("fusion_pair_tide");
			case EElement::Earth: return TEXT("fusion_pair_stone");
			default:              return TEXT("fusion_pair_ember");
			}
		}
		static const TCHAR* Tier[10] = { TEXT("fusion_pair_ember"), TEXT("fusion_pair_ember"), TEXT("fusion_two_pair"),
			TEXT("fusion_three"), TEXT("fusion_straight"), TEXT("fusion_flush"), TEXT("fusion_full_house"), TEXT("fusion_four"),
			TEXT("fusion_straight_flush"), TEXT("fusion_royal_flush") };
		// Oct 24 2026 (overnight, more generations): every tier from Two Pair to Straight Flush has a figure and card art
		// per element (fusion_<tier>_<gale|tide|stone|ember>). The tier's first figure stays the version of its own
		// element (Two Pair ember, Three gale, Straight ember, Flush tide, Full House stone, Four gale, Straight Flush
		// tide). The Royal Flush (Warlok) stays one figure.
		static const EElement Own[10] = { EElement::Fire, EElement::Fire, EElement::Fire, EElement::Wind, EElement::Fire,
			EElement::Water, EElement::Earth, EElement::Wind, EElement::Water, EElement::None };
		const int32 H = FMath::Clamp(static_cast<int32>(Hand), 0, 9);
		if (H >= static_cast<int32>(EHand::TwoPair) && H <= static_cast<int32>(EHand::StraightFlush) && Element != EElement::None && Element != Own[H])
		{
			const TCHAR* Suffix = Element == EElement::Wind ? TEXT("gale") : Element == EElement::Water ? TEXT("tide")
				: Element == EElement::Earth ? TEXT("stone") : TEXT("ember");
			return FString::Printf(TEXT("%s_%s"), Tier[H], Suffix);
		}
		return Tier[H];
	}

	FString LeaderFigureId(int32 Player) { return Player == 0 ? TEXT("leader_ronin") : TEXT("leader_red_count"); }

	FString RivalFigureId(const FString& NodeId)
	{
		// Oct 24: every run rival has their own figure (Midjourney concept from the cast portrait -> Tripo ->
		// Tools/figure_fit.py), Saved/concepts/figures/mj/leader_{hana,silas,vesper,ottilie,celestine}.png.
		if (NodeId == TEXT("c1")) { return TEXT("leader_hana"); }
		if (NodeId == TEXT("c2")) { return TEXT("leader_silas"); }
		if (NodeId == TEXT("c3")) { return TEXT("leader_vesper"); }
		if (NodeId == TEXT("n1")) { return TEXT("leader_mira"); }
		if (NodeId == TEXT("n2")) { return TEXT("leader_ottilie"); }   // Oct 24: her own figure (was Bram's)
		if (NodeId == TEXT("boss")) { return TEXT("leader_celestine"); } // Oct 24: her own figure (was the Red Count's)
		return TEXT("leader_red_count");
	}

	FString PieceFigureId(const FPiece& Piece)
	{
		if (Piece.Kind == EPieceKind::Leader) { return LeaderFigureId(Piece.Owner); }
		if (Piece.bFusion) { return FusionFigureId(Piece.FusionHand, Piece.Element); }
		return Piece.bHasCard ? CardFigureId(Piece.Card) : FString();
	}

	/** The rigged monster a fusion wears: its strongest number card's (on a tie, the card of its element); a fusion of royals
	 *  only wears its deck's 8, 9 or 10 (Pair, Two Pair, more) of its element. "" when no fused card is a monster deck's. */
	static FString FusionMonsterId(const FPiece& Piece)
	{
		const FCard* Top = nullptr;
		for (const FCard& C : Piece.FusionCards)
		{
			if (!IsNumber(C) || !WarlokMonsters::RigId(CardFigureId(C))) { continue; }
			// "The card of its element" is the card's own element (Playtest 4: a monster deck's card is its monster's, GElementFromMonster).
			const bool bOwn = CardElement(C) == Piece.Element;
			if (!Top || C.Rank > Top->Rank || (C.Rank == Top->Rank && bOwn && CardElement(*Top) != Piece.Element)) { Top = &C; }
		}
		if (Top) { return CardFigureId(*Top); }
		for (const FCard& C : Piece.FusionCards)
		{
			const WarlokMonsters::EDeck Deck = WarlokMonsters::DeckOfCard(C);
			if (Deck == WarlokMonsters::EDeck::None) { continue; }
			const int32 Rank = Piece.FusionHand <= EHand::Pair ? 8 : (Piece.FusionHand == EHand::TwoPair ? 9 : 10);
			const ESuit Suit = Piece.Element == EElement::Wind ? ESuit::S : Piece.Element == EElement::Water ? ESuit::H
				: Piece.Element == EElement::Earth ? ESuit::D : Piece.Element == EElement::Fire ? ESuit::C : C.Suit;
			const FString Id = WarlokMonsters::MonsterId(Deck, Rank, Suit);
			const TCHAR* Rig = WarlokMonsters::RigId(Id);
			if (Rig && MonsterContentPresent(Rig)) { return Id; }
		}
		return FString();
	}

	FString LeaderModelId(const FString& LeaderFigureId)
	{
		static const TCHAR* const Looks[][2] = {
			{ TEXT("leader_ronin"), TEXT("sam_5b") },     { TEXT("leader_hana"), TEXT("sam_5r") },
			{ TEXT("leader_ottilie"), TEXT("und_7r") },   { TEXT("leader_vesper"), TEXT("arc_7r") },
			{ TEXT("leader_celestine"), TEXT("arc_10h") }, { TEXT("leader_mira"), TEXT("arc_6r") },
			{ TEXT("leader_silas"), TEXT("arc_10s") },    { TEXT("leader_red_count"), TEXT("arc_8c") },
		};
		for (const auto& L : Looks)
		{
			if (!LeaderFigureId.Equals(L[0], ESearchCase::IgnoreCase)) { continue; }
			const TCHAR* Rig = WarlokMonsters::RigId(L[1]);
			return Rig && MonsterContentPresent(Rig) ? FString(L[1]) : FString();
		}
		return FString();
	}

	float LeaderModelScale(const FString& ModelId)
	{
		float H = 0.f;
		return WarlokMonsters::RigId(ModelId, &H) && H > 1.f ? FMath::Clamp(90.f / H, 0.5f, 2.f) : 1.f;
	}

	FString PieceModelId(const FPiece& Piece)
	{
		if (Piece.bFusion)
		{
			const FString Monster = FusionMonsterId(Piece);
			if (!Monster.IsEmpty()) { return Monster; }
		}
		if (Piece.Kind == EPieceKind::Leader)
		{
			const FString Look = LeaderModelId(LeaderFigureId(Piece.Owner)); // a run's rival: the game mode asks by its table
			if (!Look.IsEmpty()) { return Look; }
		}
		return PieceFigureId(Piece);
	}

	float PieceModelScale(const FPiece& Piece)
	{
		if (Piece.Kind == EPieceKind::Leader) { return LeaderModelScale(PieceModelId(Piece)); }
		if (!Piece.bFusion || FusionMonsterId(Piece).IsEmpty()) { return 1.f; }
		return 1.1f + 0.05f * FMath::Max(0, static_cast<int32>(Piece.FusionHand) - static_cast<int32>(EHand::Pair));
	}

	FString MJTexturePath(const FString& FigureId)
	{
		// Oct 26 2026: a monster's own card art (Midjourney, 1024x1280) next to its model; the Wraith Archer pilot keeps 7S's.
		if (const TCHAR* Rig = WarlokMonsters::RigId(FigureId))
		{
			if (FCString::Strcmp(Rig, TEXT("pilot_wraith_archer")) == 0) { return TEXT("/Game/WarlokChess/Art/CardsMJ/T_CardMJ_num_7s.T_CardMJ_num_7s"); }
			return FString::Printf(TEXT("/Game/WarlokChess/Monsters/%s/T_Card_%s.T_Card_%s"), Rig, Rig, Rig);
		}
		if (FigureId.IsEmpty() || !UseMJCardArt()) { return FString(); }
		for (const TCHAR* Id : GMJCardArt)
		{
			if (FigureId.Equals(Id, ESearchCase::IgnoreCase))
			{
				return FString::Printf(TEXT("/Game/WarlokChess/Art/CardsMJ/T_CardMJ_%s.T_CardMJ_%s"), Id, Id);
			}
		}
		return FString();
	}

	FString CardTexturePath(const FCard& Card)
	{
		const FString MJ = MJTexturePath(CardFigureId(Card));
		return MJ.IsEmpty() ? TexturePath(CardArtId(Card)) : MJ;
	}

	FString PieceTexturePath(const FPiece& Piece)
	{
		// Oct 30 2026 (Justin: match fusion card art): a fusion's card shows the monster it wears, so its card, its fusion
		// splash and its battle plate match the figure on the board. A fusion of classic cards keeps the fusion's own art.
		const FString Worn = Piece.bFusion ? FusionMonsterId(Piece) : FString();
		const FString MJ = MJTexturePath(Worn.IsEmpty() ? PieceFigureId(Piece) : Worn);
		return MJ.IsEmpty() ? TexturePath(PieceArtId(Piece)) : MJ;
	}

	TArray<FString> MJCardArtIds()
	{
		TArray<FString> Ids;
		for (const TCHAR* Id : GMJCardArt) { Ids.Add(Id); }
		return Ids;
	}

	TArray<FString> AllMappedArtIds()
	{
		TArray<FString> Ids;
		for (const auto& Row : GMonster) { for (const TCHAR* Id : Row) { Ids.AddUnique(Id); } }
		for (const TCHAR* Id : GFusion) { Ids.AddUnique(Id); }
		for (const TCHAR* Id : { TEXT("card_20"), TEXT("card_17"), TEXT("card_25"), TEXT("card_11"), TEXT("card_27"), TEXT("card_28"), TEXT("card_03"), TEXT("card_08"), TEXT("card_22") })
		{
			Ids.AddUnique(Id);
		}
		return Ids;
	}
}
