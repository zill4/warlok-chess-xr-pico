#include "WarlokMonsterDecks.h"

namespace
{
	struct FMonsterRow
	{
		const TCHAR* Id;     // "drg_9c"
		const TCHAR* RigId;  // folder under /Game/WarlokChess/Monsters
		const TCHAR* Name;
		float HeightCm;
		WarlokCore::EElement Element; // the monster's own element (MonsterElement), whatever its suit
	};

	// Generated from the Monster Review roster (Oct 26 2026, Justin's v1 picks for the Forge Titan and the Volcano Dragon Lord).
	// The elements: Playtest 4 (Justin, 2026-11-26: "it should make sense with the name and look of the card. Like we have a magma
	// dragon that is strong in water which makes 0 sense"; the rule "From the monster"), each one from the monster's name or look,
	// docs/CARD_FACE_V2.md (the table he checked, with the reason for each). Ranks 8-10 keep their suit's element (c Ember, d Stone,
	// h Tide, s Gale): their names already match it. Read only while WarlokCore::GElementFromMonster is on.
	const FMonsterRow GMonsters[] = {
		{ TEXT("sam_2"), TEXT("sam_2"), TEXT("Ashigaru Recruit"), 50.f, WarlokCore::EElement::Fire },
		{ TEXT("sam_3"), TEXT("sam_3"), TEXT("Kunoichi Scout"), 52.f, WarlokCore::EElement::Water },
		{ TEXT("sam_4"), TEXT("sam_4"), TEXT("Tengu Lookout"), 55.f, WarlokCore::EElement::Wind },
		{ TEXT("sam_5b"), TEXT("sam_5b"), TEXT("Ronin Duelist"), 60.f, WarlokCore::EElement::Fire },
		{ TEXT("sam_5r"), TEXT("sam_5r"), TEXT("Naginata Maiden"), 60.f, WarlokCore::EElement::Earth },
		{ TEXT("sam_6b"), TEXT("sam_6b"), TEXT("Shadow Ninja"), 62.f, WarlokCore::EElement::Water },
		{ TEXT("sam_6r"), TEXT("sam_6r"), TEXT("Sohei Archer"), 62.f, WarlokCore::EElement::Earth },
		{ TEXT("sam_7b"), TEXT("sam_7b"), TEXT("Oni Brute"), 66.f, WarlokCore::EElement::Earth },
		{ TEXT("sam_7r"), TEXT("sam_7r"), TEXT("Taiko War-Drummer"), 66.f, WarlokCore::EElement::Wind },
		{ TEXT("sam_8c"), TEXT("sam_8c"), TEXT("Flame Samurai"), 70.f, WarlokCore::EElement::Fire },
		{ TEXT("sam_8d"), TEXT("sam_8d"), TEXT("Stone Samurai"), 70.f, WarlokCore::EElement::Earth },
		{ TEXT("sam_8h"), TEXT("sam_8h"), TEXT("Tide Samurai"), 70.f, WarlokCore::EElement::Water },
		{ TEXT("sam_8s"), TEXT("sam_8s"), TEXT("Storm Samurai"), 70.f, WarlokCore::EElement::Wind },
		{ TEXT("sam_9c"), TEXT("sam_9c"), TEXT("Oni Captain"), 74.f, WarlokCore::EElement::Fire },
		{ TEXT("sam_9d"), TEXT("sam_9d"), TEXT("Komainu Guardian"), 74.f, WarlokCore::EElement::Earth },
		{ TEXT("sam_9h"), TEXT("sam_9h"), TEXT("Kappa Warlord"), 74.f, WarlokCore::EElement::Water },
		{ TEXT("sam_9s"), TEXT("sam_9s"), TEXT("Tengu General"), 74.f, WarlokCore::EElement::Wind },
		{ TEXT("sam_10c"), TEXT("sam_10c"), TEXT("Crimson Warlord"), 78.f, WarlokCore::EElement::Fire },
		{ TEXT("sam_10d"), TEXT("sam_10d"), TEXT("Mountain Shogun"), 78.f, WarlokCore::EElement::Earth },
		{ TEXT("sam_10h"), TEXT("sam_10h"), TEXT("Dragon-Mask Admiral"), 78.f, WarlokCore::EElement::Water },
		{ TEXT("sam_10s"), TEXT("sam_10s"), TEXT("Thunder Daimyo"), 78.f, WarlokCore::EElement::Wind },
		{ TEXT("drg_2"), TEXT("drg_2"), TEXT("Dragon Hatchling"), 50.f, WarlokCore::EElement::Earth },
		{ TEXT("drg_3"), TEXT("drg_3"), TEXT("Kobold Whelp-Tamer"), 52.f, WarlokCore::EElement::Fire },
		{ TEXT("drg_4"), TEXT("drg_4"), TEXT("Drake Squire"), 55.f, WarlokCore::EElement::Wind },
		{ TEXT("drg_5b"), TEXT("drg_5b"), TEXT("Obsidian Dragonkin"), 60.f, WarlokCore::EElement::Earth },
		{ TEXT("drg_5r"), TEXT("drg_5r"), TEXT("Coral Dragonkin"), 60.f, WarlokCore::EElement::Water },
		{ TEXT("drg_6b"), TEXT("drg_6b"), TEXT("Storm Wyvern Knight"), 62.f, WarlokCore::EElement::Wind },
		{ TEXT("drg_6r"), TEXT("drg_6r"), TEXT("Ruby Wyvern Knight"), 62.f, WarlokCore::EElement::Fire },
		{ TEXT("drg_7b"), TEXT("drg_7b"), TEXT("Gale Drake"), 66.f, WarlokCore::EElement::Wind },
		{ TEXT("drg_7r"), TEXT("drg_7r"), TEXT("Magma Drake"), 66.f, WarlokCore::EElement::Fire },
		{ TEXT("drg_8c"), TEXT("drg_8c"), TEXT("Inferno Dragon"), 70.f, WarlokCore::EElement::Fire },
		{ TEXT("drg_8d"), TEXT("drg_8d"), TEXT("Jade Dragon"), 70.f, WarlokCore::EElement::Earth },
		{ TEXT("drg_8h"), TEXT("drg_8h"), TEXT("Abyss Dragon"), 70.f, WarlokCore::EElement::Water },
		{ TEXT("drg_8s"), TEXT("drg_8s"), TEXT("Thunder Dragon"), 70.f, WarlokCore::EElement::Wind },
		{ TEXT("drg_9c"), TEXT("drg_9c"), TEXT("Volcano Dragon Lord"), 74.f, WarlokCore::EElement::Fire },
		{ TEXT("drg_9d"), TEXT("drg_9d"), TEXT("Granite Dragon Lord"), 74.f, WarlokCore::EElement::Earth },
		{ TEXT("drg_9h"), TEXT("drg_9h"), TEXT("Leviathan Lord"), 74.f, WarlokCore::EElement::Water },
		{ TEXT("drg_9s"), TEXT("drg_9s"), TEXT("Sky Dragon Lord"), 74.f, WarlokCore::EElement::Wind },
		{ TEXT("drg_10c"), TEXT("drg_10c"), TEXT("Solar Wyrm Emperor"), 78.f, WarlokCore::EElement::Fire },
		{ TEXT("drg_10d"), TEXT("drg_10d"), TEXT("Earthquake Wyrm Emperor"), 78.f, WarlokCore::EElement::Earth },
		{ TEXT("drg_10h"), TEXT("drg_10h"), TEXT("Tidal Wyrm Emperor"), 78.f, WarlokCore::EElement::Water },
		{ TEXT("drg_10s"), TEXT("drg_10s"), TEXT("Tempest Wyrm Emperor"), 78.f, WarlokCore::EElement::Wind },
		{ TEXT("arc_2"), TEXT("arc_2"), TEXT("Apprentice Mage"), 50.f, WarlokCore::EElement::Water },
		{ TEXT("arc_3"), TEXT("arc_3"), TEXT("Candle Acolyte"), 52.f, WarlokCore::EElement::Fire },
		{ TEXT("arc_4"), TEXT("arc_4"), TEXT("Rune Scribe"), 55.f, WarlokCore::EElement::Earth },
		{ TEXT("arc_5b"), TEXT("arc_5b"), TEXT("Hex Witch"), 60.f, WarlokCore::EElement::Wind },
		{ TEXT("arc_5r"), TEXT("arc_5r"), TEXT("Bubble Sorceress"), 60.f, WarlokCore::EElement::Water },
		{ TEXT("arc_6b"), TEXT("arc_6b"), TEXT("Shadow Warlock"), 62.f, WarlokCore::EElement::Wind },
		{ TEXT("arc_6r"), TEXT("arc_6r"), TEXT("Crystal Oracle"), 62.f, WarlokCore::EElement::Earth },
		{ TEXT("arc_7b"), TEXT("arc_7b"), TEXT("Storm Conjurer"), 66.f, WarlokCore::EElement::Wind },
		{ TEXT("arc_7r"), TEXT("arc_7r"), TEXT("Flame Enchantress"), 66.f, WarlokCore::EElement::Fire },
		{ TEXT("arc_8c"), TEXT("arc_8c"), TEXT("Fire Magus"), 70.f, WarlokCore::EElement::Fire },
		{ TEXT("arc_8d"), TEXT("arc_8d"), TEXT("Earth Shaman"), 70.f, WarlokCore::EElement::Earth },
		{ TEXT("arc_8h"), TEXT("arc_8h"), TEXT("Tide Priestess"), 70.f, WarlokCore::EElement::Water },
		{ TEXT("arc_8s"), TEXT("arc_8s"), TEXT("Wind Sage"), 70.f, WarlokCore::EElement::Wind },
		{ TEXT("arc_9c"), TEXT("arc_9c"), TEXT("Phoenix Mage"), 74.f, WarlokCore::EElement::Fire },
		{ TEXT("arc_9d"), TEXT("arc_9d"), TEXT("Gem Sorcerer"), 74.f, WarlokCore::EElement::Earth },
		{ TEXT("arc_9h"), TEXT("arc_9h"), TEXT("Sea Witch Queen"), 74.f, WarlokCore::EElement::Water },
		{ TEXT("arc_9s"), TEXT("arc_9s"), TEXT("Sky Archmage"), 74.f, WarlokCore::EElement::Wind },
		{ TEXT("arc_10c"), TEXT("arc_10c"), TEXT("Inferno Arch-Wizard"), 78.f, WarlokCore::EElement::Fire },
		{ TEXT("arc_10d"), TEXT("arc_10d"), TEXT("Golem-Maker Wizard"), 78.f, WarlokCore::EElement::Earth },
		{ TEXT("arc_10h"), TEXT("arc_10h"), TEXT("Moon Sorceress"), 78.f, WarlokCore::EElement::Water },
		{ TEXT("arc_10s"), TEXT("arc_10s"), TEXT("Astral Magician"), 78.f, WarlokCore::EElement::Wind },
		{ TEXT("und_2"), TEXT("und_2"), TEXT("Bone Sprite"), 50.f, WarlokCore::EElement::Fire },
		{ TEXT("und_3"), TEXT("und_3"), TEXT("Shambling Zombie"), 52.f, WarlokCore::EElement::Earth },
		{ TEXT("und_4"), TEXT("und_4"), TEXT("Skeleton Soldier"), 55.f, WarlokCore::EElement::Water },
		{ TEXT("und_5b"), TEXT("und_5b"), TEXT("Ghoul Stalker"), 60.f, WarlokCore::EElement::Wind },
		{ TEXT("und_5r"), TEXT("und_5r"), TEXT("Drowned Sailor"), 60.f, WarlokCore::EElement::Water },
		{ TEXT("und_6b"), TEXT("pilot_wraith_archer"), TEXT("Wraith Archer"), 62.f, WarlokCore::EElement::Wind },
		{ TEXT("und_6r"), TEXT("und_6r"), TEXT("Mummy Guard"), 62.f, WarlokCore::EElement::Earth },
		{ TEXT("und_7b"), TEXT("und_7b"), TEXT("Banshee"), 66.f, WarlokCore::EElement::Wind },
		{ TEXT("und_7r"), TEXT("und_7r"), TEXT("Vampire Lady"), 66.f, WarlokCore::EElement::Fire },
		{ TEXT("und_8c"), TEXT("und_8c"), TEXT("Cinder Lich"), 70.f, WarlokCore::EElement::Fire },
		{ TEXT("und_8d"), TEXT("und_8d"), TEXT("Bone Golem"), 70.f, WarlokCore::EElement::Earth },
		{ TEXT("und_8h"), TEXT("und_8h"), TEXT("Ghost Captain"), 70.f, WarlokCore::EElement::Water },
		{ TEXT("und_8s"), TEXT("und_8s"), TEXT("Spectral Knight"), 70.f, WarlokCore::EElement::Wind },
		{ TEXT("und_9c"), TEXT("und_9c"), TEXT("Hellfire Revenant"), 74.f, WarlokCore::EElement::Fire },
		{ TEXT("und_9d"), TEXT("und_9d"), TEXT("Crypt Warlord"), 74.f, WarlokCore::EElement::Earth },
		{ TEXT("und_9h"), TEXT("und_9h"), TEXT("Sea Hag Lich"), 74.f, WarlokCore::EElement::Water },
		{ TEXT("und_9s"), TEXT("und_9s"), TEXT("Grim Reaper"), 74.f, WarlokCore::EElement::Wind },
		{ TEXT("und_10c"), TEXT("und_10c"), TEXT("Ember Lich Lord"), 78.f, WarlokCore::EElement::Fire },
		{ TEXT("und_10d"), TEXT("und_10d"), TEXT("Grave Titan"), 78.f, WarlokCore::EElement::Earth },
		{ TEXT("und_10h"), TEXT("und_10h"), TEXT("Drowned King"), 78.f, WarlokCore::EElement::Water },
		{ TEXT("und_10s"), TEXT("und_10s"), TEXT("Lich King of Storms"), 78.f, WarlokCore::EElement::Wind },
		{ TEXT("gol_2"), TEXT("gol_2"), TEXT("Pebble Sprite"), 50.f, WarlokCore::EElement::Earth },
		{ TEXT("gol_3"), TEXT("gol_3"), TEXT("Brick Soldier"), 52.f, WarlokCore::EElement::Fire },
		{ TEXT("gol_4"), TEXT("gol_4"), TEXT("Clay Guardian"), 55.f, WarlokCore::EElement::Earth },
		{ TEXT("gol_5b"), TEXT("gol_5b"), TEXT("Basalt Sentinel"), 60.f, WarlokCore::EElement::Earth },
		{ TEXT("gol_5r"), TEXT("gol_5r"), TEXT("Coral Golem"), 60.f, WarlokCore::EElement::Water },
		{ TEXT("gol_6b"), TEXT("gol_6b"), TEXT("Iron Bulwark"), 62.f, WarlokCore::EElement::Earth },
		{ TEXT("gol_6r"), TEXT("gol_6r"), TEXT("Brass Shieldbearer"), 62.f, WarlokCore::EElement::Fire },
		{ TEXT("gol_7b"), TEXT("gol_7b"), TEXT("Granite Knight"), 66.f, WarlokCore::EElement::Earth },
		{ TEXT("gol_7r"), TEXT("gol_7r"), TEXT("Sandstone Sphinx Guard"), 66.f, WarlokCore::EElement::Earth },
		{ TEXT("gol_8c"), TEXT("gol_8c"), TEXT("Magma Golem"), 70.f, WarlokCore::EElement::Fire },
		{ TEXT("gol_8d"), TEXT("gol_8d"), TEXT("Jade Colossus"), 70.f, WarlokCore::EElement::Earth },
		{ TEXT("gol_8h"), TEXT("gol_8h"), TEXT("Pearl Golem"), 70.f, WarlokCore::EElement::Water },
		{ TEXT("gol_8s"), TEXT("gol_8s"), TEXT("Storm Monolith"), 70.f, WarlokCore::EElement::Wind },
		{ TEXT("gol_9c"), TEXT("gol_9c"), TEXT("Forge Titan"), 74.f, WarlokCore::EElement::Fire },
		{ TEXT("gol_9d"), TEXT("gol_9d"), TEXT("Mountain Guardian"), 74.f, WarlokCore::EElement::Earth },
		{ TEXT("gol_9h"), TEXT("gol_9h"), TEXT("Reef Titan"), 74.f, WarlokCore::EElement::Water },
		{ TEXT("gol_9s"), TEXT("gol_9s"), TEXT("Sky Fortress Golem"), 74.f, WarlokCore::EElement::Wind },
		{ TEXT("gol_10c"), TEXT("gol_10c"), TEXT("Volcano Colossus"), 78.f, WarlokCore::EElement::Fire },
		{ TEXT("gol_10d"), TEXT("gol_10d"), TEXT("Ancient Stone Giant"), 78.f, WarlokCore::EElement::Earth },
		{ TEXT("gol_10h"), TEXT("gol_10h"), TEXT("Glacier Colossus"), 78.f, WarlokCore::EElement::Water },
		{ TEXT("gol_10s"), TEXT("gol_10s"), TEXT("Thunder Colossus"), 78.f, WarlokCore::EElement::Wind },
	};

	const TCHAR* GMonsterDeckTags[] = { TEXT(""), TEXT("sam"), TEXT("drg"), TEXT("arc"), TEXT("und"), TEXT("gol") };
	const TCHAR* GMonsterDeckNames[] = { TEXT(""), TEXT("Samurai"), TEXT("Dragons"), TEXT("Arcane"), TEXT("Undead"), TEXT("Golems") };

	const FMonsterRow* FindMonsterRow(const FString& Id)
	{
		if (Id.IsEmpty()) { return nullptr; }
		for (const FMonsterRow& R : GMonsters)
		{
			if (Id.Equals(R.Id, ESearchCase::IgnoreCase)) { return &R; }
		}
		return nullptr;
	}
}

namespace WarlokMonsters
{
	using WarlokCore::FCard;
	using WarlokCore::ESuit;

	const TCHAR* Tag(EDeck Deck) { return GMonsterDeckTags[FMath::Clamp(static_cast<int32>(Deck), 0, NumDecks)]; }

	FString DeckName(EDeck Deck) { return GMonsterDeckNames[FMath::Clamp(static_cast<int32>(Deck), 0, NumDecks)]; }

	FString IdPrefix(const FString& Owner, EDeck Deck)
	{
		return Deck == EDeck::None ? Owner : FString::Printf(TEXT("%s.%s"), *Owner, Tag(Deck));
	}

	/** "drg", or "drg_7b" for a card wearing a monster of its own, from "p0.drg-…" or "p0.drg_7b-…": what sits between the id's first
	 *  '.' and its first '-'. Empty for a classic card. */
	static FString CardTag(const FCard& Card)
	{
		int32 Dash = INDEX_NONE;
		if (!Card.Id.FindChar(TEXT('-'), Dash)) { return FString(); }
		int32 Dot = INDEX_NONE;
		if (!Card.Id.Left(Dash).FindChar(TEXT('.'), Dot)) { return FString(); }
		return Card.Id.Mid(Dot + 1, Dash - Dot - 1);
	}

	int32 MonsterRank(const FString& Id)
	{
		int32 Under = INDEX_NONE;
		return Id.FindChar(TEXT('_'), Under) ? FCString::Atoi(*Id.Mid(Under + 1)) : 0; // "drg_10h" -> 10, "drg_3" -> 3
	}

	EDeck DeckOfCard(const FCard& Card)
	{
		// "<owner>.<tag>-<rest>": the tag sits between the first '.' and the first '-'. Playtest 7: a card wearing a monster of its own
		// carries that monster's id as its tag ("p0.drg_7b-x57-7H"), its deck the part before the '_'.
		FString T = CardTag(Card);
		int32 Under = INDEX_NONE;
		if (T.FindChar(TEXT('_'), Under)) { T.LeftInline(Under); }
		for (int32 d = 1; d <= NumDecks; ++d)
		{
			if (T.Equals(GMonsterDeckTags[d], ESearchCase::IgnoreCase)) { return static_cast<EDeck>(d); }
		}
		return EDeck::None;
	}

	FString MonsterId(EDeck Deck, int32 Rank, ESuit Suit)
	{
		if (Deck == EDeck::None || Rank < 2 || Rank > 10) { return FString(); }
		static const TCHAR* SuitLow[4] = { TEXT("s"), TEXT("h"), TEXT("d"), TEXT("c") };
		const int32 S = FMath::Clamp(static_cast<int32>(Suit), 0, 3);
		const bool bBlack = Suit == ESuit::S || Suit == ESuit::C;
		const TCHAR* Tail = Rank <= 4 ? TEXT("") : Rank <= 7 ? (bBlack ? TEXT("b") : TEXT("r")) : SuitLow[S];
		return FString::Printf(TEXT("%s_%d%s"), Tag(Deck), Rank, Tail);
	}

	FString MonsterIdOfCard(const FCard& Card)
	{
		// Playtest 7 (Justin, 2026-11-26: "every card could have a heart, diamond, spade, or club suit"): a card the draft dealt on a suit
		// of its own wears the monster its id names ("p0.drg_7b-x57-7H": the black Dragons 7 on a 7 of hearts), when that monster is one of
		// the 105 and of the card's rank; else its deck's monster for its rank and suit.
		const FString T = CardTag(Card);
		if (T.Contains(TEXT("_")) && FindMonsterRow(T) && MonsterRank(T) == Card.Rank) { return T.ToLower(); }
		return MonsterId(DeckOfCard(Card), Card.Rank, Card.Suit);
	}

	FString MonsterPrefix(const FString& Owner, const FString& Id)
	{
		return FindMonsterRow(Id) ? FString::Printf(TEXT("%s.%s"), *Owner, *Id.ToLower()) : Owner;
	}

	TArray<FString> MonstersOfRank(int32 Rank)
	{
		TArray<FString> Out;
		for (const FMonsterRow& R : GMonsters)
		{
			if (MonsterRank(R.Id) == Rank) { Out.Add(R.Id); }
		}
		return Out;
	}

	FString MonsterName(const FString& Id)
	{
		const FMonsterRow* R = FindMonsterRow(Id);
		return R ? FString(R->Name) : FString();
	}

	WarlokCore::EElement MonsterElement(const FString& Id)
	{
		const FMonsterRow* R = FindMonsterRow(Id);
		return R ? R->Element : WarlokCore::EElement::None;
	}

	FString DeckMonsterType(EDeck Deck)
	{
		switch (Deck)
		{
		case EDeck::Samurai: return TEXT("Warrior");
		case EDeck::Dragons: return TEXT("Dragon");
		case EDeck::Arcane:  return TEXT("Spellcaster");
		case EDeck::Undead:  return TEXT("Undead");
		case EDeck::Golems:  return TEXT("Golem");
		default:             return FString();
		}
	}

	const TCHAR* RigId(const FString& Id, float* OutHeightCm)
	{
		const FMonsterRow* R = FindMonsterRow(Id);
		if (!R) { return nullptr; }
		if (OutHeightCm) { *OutHeightCm = R->HeightCm; }
		return R->RigId;
	}

	TArray<FString> AllMonsterIds()
	{
		TArray<FString> Out;
		for (const FMonsterRow& R : GMonsters) { Out.Add(R.Id); }
		return Out;
	}

	FString ClassicIds(const FString& Text)
	{
		if (!Text.Contains(TEXT("."))) { return Text; }
		FString Out = Text;
		for (int32 d = 1; d <= NumDecks; ++d)
		{
			Out.ReplaceInline(*FString::Printf(TEXT(".%s-"), GMonsterDeckTags[d]), TEXT("-"), ESearchCase::CaseSensitive);
			// Playtest 7: a card's own monster in its tag (".drg_7b-") goes the same way.
			const FString Lead = FString::Printf(TEXT(".%s_"), GMonsterDeckTags[d]);
			for (int32 At = Out.Find(Lead, ESearchCase::CaseSensitive); At != INDEX_NONE; At = Out.Find(Lead, ESearchCase::CaseSensitive, ESearchDir::FromStart, At))
			{
				const int32 Dash = Out.Find(TEXT("-"), ESearchCase::CaseSensitive, ESearchDir::FromStart, At);
				if (Dash == INDEX_NONE) { break; }
				Out.RemoveAt(At, Dash - At);
			}
		}
		return Out;
	}

	EDeck RivalDeck(const FString& NodeId, EDeck PlayerDeck)
	{
		if (NodeId == TEXT("c1")) { return EDeck::Samurai; }
		if (NodeId == TEXT("c2")) { return EDeck::Arcane; }
		if (NodeId == TEXT("n2")) { return EDeck::Undead; }
		if (NodeId == TEXT("c3")) { return EDeck::Golems; }
		if (NodeId == TEXT("boss")) { return EDeck::Dragons; }
		if (NodeId == TEXT("n1")) { return PlayerDeck; } // Mira of the Crossroads plays your own deck back at you
		return EDeck::None;
	}
}
