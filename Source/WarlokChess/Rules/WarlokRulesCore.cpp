// Warlok Chess duel rules core: see WarlokRulesCore.h. Originally ported 1:1 from web/src/engine; Unreal leads since Oct 18 2026.
#include "WarlokRulesCore.h"
#include "WarlokMonsterDecks.h"

namespace WarlokCore
{
	// =====================================================================================================
	// PLACEHOLDER CARD TABLE (Backlog A1). The ONE place to rebalance card stats and movement sets.
	// Card design is TBD (Gameplay Loop summary #1): every value below is a PLACEHOLDER, not final balance.
	// Phase F1 (Justin, Oct 18 8:07 PM: "monster attack points much lower as a baseline"): number cards hit
	// ATK = 100 x rank, DEF = 80 x rank (V1 was 150 x / 100 x), Level = ceil(rank/2), King movement; the DotR
	// baseline is median ATK 1200 vs 4000 LP (Obsidian "Warlok Chess - DotR Card Reference"). Fusion outputs keep
	// their V1 tier piece. CHIPS (Justin, Oct 31 2026: "every player starts with 100 chips that's their new life points
	// ... each monster has a chip value of a whole number a simple change would be dividing everything by 100 since most
	// attacks are in the hundreds and small thousands and just round down"): every stat, bonus, heal, damage and price
	// is in chips, the old value / 100 rounded down. Movement is a per-card SET: combine with '|', e.g.
	// MoveSets::Rook | MoveSets::Knight. Queen-type is meant to be the top tier.
	// =====================================================================================================
	static const FNumberCardRow GNumberCardTable[] = {
		// Rank Suit     Lvl ATK DEF Movement set    (PLACEHOLDER; Phase F1 Oct 18 8:07 PM: ATK 100 x rank, DEF 80 x rank; in chips
		// since Oct 31 2026, Justin: "dividing everything by 100 ... and just round down": ATK = rank, DEF = 0.8 x rank down)
		{ 2, ESuit::S, 2,  2,  1, MoveSets::King },
		{ 2, ESuit::H, 2,  2,  1, MoveSets::King },
		{ 2, ESuit::D, 2,  2,  1, MoveSets::King },
		{ 2, ESuit::C, 2,  2,  1, MoveSets::King },
		{ 3, ESuit::S, 3,  3,  2, MoveSets::King },
		{ 3, ESuit::H, 3,  3,  2, MoveSets::King },
		{ 3, ESuit::D, 3,  3,  2, MoveSets::King },
		{ 3, ESuit::C, 3,  3,  2, MoveSets::King },
		{ 4, ESuit::S, 4,  4,  3, MoveSets::King },
		{ 4, ESuit::H, 4,  4,  3, MoveSets::King },
		{ 4, ESuit::D, 4,  4,  3, MoveSets::King },
		{ 4, ESuit::C, 4,  4,  3, MoveSets::King },
		{ 5, ESuit::S, 5,  5,  4, MoveSets::King },
		{ 5, ESuit::H, 5,  5,  4, MoveSets::King },
		{ 5, ESuit::D, 5,  5,  4, MoveSets::King },
		{ 5, ESuit::C, 5,  5,  4, MoveSets::King },
		{ 6, ESuit::S, 6,  6,  4, MoveSets::King },
		{ 6, ESuit::H, 6,  6,  4, MoveSets::King },
		{ 6, ESuit::D, 6,  6,  4, MoveSets::King },
		{ 6, ESuit::C, 6,  6,  4, MoveSets::King },
		{ 7, ESuit::S, 7,  7,  5, MoveSets::King },
		{ 7, ESuit::H, 7,  7,  5, MoveSets::King },
		{ 7, ESuit::D, 7,  7,  5, MoveSets::King },
		{ 7, ESuit::C, 7,  7,  5, MoveSets::King },
		{ 8, ESuit::S, 8,  8,  6, MoveSets::King },
		{ 8, ESuit::H, 8,  8,  6, MoveSets::King },
		{ 8, ESuit::D, 8,  8,  6, MoveSets::King },
		{ 8, ESuit::C, 8,  8,  6, MoveSets::King },
		{ 9, ESuit::S, 9,  9,  7, MoveSets::King },
		{ 9, ESuit::H, 9,  9,  7, MoveSets::King },
		{ 9, ESuit::D, 9,  9,  7, MoveSets::King },
		{ 9, ESuit::C, 9,  9,  7, MoveSets::King },
		{ 10, ESuit::S, 10, 10,  8, MoveSets::King },
		{ 10, ESuit::H, 10, 10,  8, MoveSets::King },
		{ 10, ESuit::D, 10, 10,  8, MoveSets::King },
		{ 10, ESuit::C, 10, 10,  8, MoveSets::King },
	};

	// Fusion outputs by poker hand (Backlog A2): Pair is the minimum fusion (DECIDED Oct 18 3:19 PM); the High Card
	// row exists only so the table is indexable by EHand and is never used (FusionCategory rejects High Card).
	// Oct 29 2026 (Justin): "It's a unified fusion table with no limits, and all cards from that table are standardized",
	// and "fusion cards are their own cards with their own element". Each row is one standard card with the same name,
	// element and stats for every deck and player, whatever ranks and suits were fused: the rank-point bonus and the
	// element taken from the suits are gone. Output power follows standard poker rank: every row must STRICTLY beat the
	// row above on ATK and DEF (ValidateCardTable + tests). PLACEHOLDER stats and movement; the elements are the Oct 29
	// proposal Justin went ahead with (two cards per element, the Warlok none).
	static const FFusionRow GFusionTable[] = {
		// Hand                     Tier        Title               ATK DEF Movement set      Element (PLACEHOLDER stats; Phase F1 rescale; chips, Oct 31)
		{ EHand::High,          TEXT(""),   TEXT(""),           0,  0,    MoveSets::King,   EElement::None  }, // never a fusion
		{ EHand::Pair,          TEXT("J"),  TEXT("Squire"),    11,  9, MoveSets::Knight, EElement::Wind  }, // A2: 1600/1200
		{ EHand::TwoPair,       TEXT("J"),  TEXT("Templar"),   12, 10, MoveSets::Bishop, EElement::Earth }, // A2: 1800/1400
		{ EHand::Three,         TEXT("Q"),  TEXT("Golem"),     14, 11, MoveSets::Rook,   EElement::Earth }, // A2: 2100/1700
		{ EHand::Straight,      TEXT("Q"),  TEXT("Lancer"),    15, 12, MoveSets::Rook,   EElement::Wind  }, // A2: 2300/1800
		{ EHand::Flush,         TEXT("K"),  TEXT("Archmage"),  17, 14, MoveSets::Bishop, EElement::Water }, // A2: 2500/2000
		{ EHand::FullHouse,     TEXT("K"),  TEXT("Warlord"),   19, 16, MoveSets::Queen,  EElement::Fire  }, // A2: 2700/2300
		{ EHand::Four,          TEXT("A"),  TEXT("Titan"),     21, 18, MoveSets::Queen,  EElement::Fire  }, // A2: 3000/2600
		{ EHand::StraightFlush, TEXT("A"),  TEXT("Leviathan"), 23, 20, MoveSets::Queen,  EElement::Water }, // A2: 3400/3000
		{ EHand::RoyalFlush,    TEXT("A+"), TEXT("Warlok"),    26, 23, MoveSets::Queen,  EElement::None  }, // A2: 4000/3500
	};
	// ================================== end of placeholder card table ==================================

	// DECIDED Oct 18 4:19 PM: sliders capped (0 = unlimited). Phase F2 (8:07 PM "limit movement more or make the board
	// larger"): AI sims chose 7x7 with the cap 3 -> 2 (see Backlog F2 for the numbers).
	int32 GSliderMaxSquares = 2;

	bool GPawnProvisionalChessRules = true; // PROVISIONAL (Backlog A1): see WarlokRulesCore.h
	bool GChessMoveSets = false; // playtest 11: DotR steps for every unit (see WarlokRulesCore.h)
	int32 GFavorableSteps = BalanceDefaults::FavorableSteps; // playtest 11: DotR, up to two steps on favourable terrain (see WarlokRulesCore.h)
	// Balance knobs (2026-10-28): the ruleset's values until the console changes them (warlok.Balance.*, see WarlokRulesCore.h).
	int32 GStartLP = BalanceDefaults::StartLP;
	int32 GTurnLimit = BalanceDefaults::TurnLimit;
	int32 GTerrainBonus = BalanceDefaults::TerrainBonus;
	int32 GDrawPerTurn = BalanceDefaults::DrawPerTurn;
	int32 GHandSize = BalanceDefaults::HandSize;
	int32 GHandMax = BalanceDefaults::HandMax;
	int32 GPlayerDrawAssist = BalanceDefaults::PlayerDrawAssist;
	int32 GBattleConquest = BalanceDefaults::BattleConquest;
	int32 GFirstDraw = BalanceDefaults::FirstDraw;
	int32 GFusionStats = BalanceDefaults::FusionStats;
	FString GFusionFloors = BalanceDefaults::FusionFloors;
	FString GFusionMults = BalanceDefaults::FusionMults;
	// Run v2 (docs/RUN_V2_PLAN.md, Justin 2026-11-25: "Use your picks"): today's rules until `warlok.Preset v2` (see WarlokRulesCore.h).
	int32 GAllowFaceDown = 1;
	int32 GBurstFromHand = static_cast<int32>(EHand::Pair);
	int32 GBurstChips = 1;
	// Playtest 4 (Justin, 2026-11-26: "From the monster"): 0, today's rule, every card's element is its suit's (see WarlokRulesCore.h).
	int32 GElementFromMonster = 0;
	// Playtest 4 (Justin, 2026-11-26): "You should be able to move diagnol"; "as many spells as I want per turn but only one monster".
	// 0, today's rules: DotR's four steps and one card a turn (see WarlokRulesCore.h).
	int32 GDiagonalSteps = 0;
	int32 GSpellsFree = 0;
	// Playtest 10 (2026-11-27): the royals' numbers in percent; 100, today's (see WarlokRulesCore.h).
	int32 GRoyalScale = 100;

	bool BurstFires(EHand Hand) { return Hand != EHand::High && static_cast<int32>(Hand) >= GBurstFromHand; }

	int32 NumNumberCardRows() { return static_cast<int32>(UE_ARRAY_COUNT(GNumberCardTable)); }
	const FNumberCardRow& NumberCardRowByIndex(int32 Index) { return GNumberCardTable[Index]; }

	const FNumberCardRow* FindNumberCardRow(int32 Rank, ESuit Suit)
	{
		for (const FNumberCardRow& R : GNumberCardTable)
		{
			if (R.Rank == Rank && R.Suit == Suit) { return &R; }
		}
		return nullptr;
	}

	const FFusionRow& FusionRow(EHand Hand) { return GFusionTable[static_cast<int32>(Hand)]; }

	bool ValidateCardTable(FString& OutError)
	{
		for (int32 Rank = 2; Rank <= 10; ++Rank)
		{
			for (ESuit Suit : { ESuit::S, ESuit::H, ESuit::D, ESuit::C })
			{
				int32 Count = 0;
				for (const FNumberCardRow& R : GNumberCardTable) { if (R.Rank == Rank && R.Suit == Suit) { ++Count; } }
				const FNumberCardRow* Row = FindNumberCardRow(Rank, Suit);
				if (Count != 1 || !Row) { OutError = FString::Printf(TEXT("number card %d%c has %d rows"), Rank, SuitLetter(Suit), Count); return false; }
				if ((Row->Moves & MoveSets::All) == 0 || (Row->Moves & ~MoveSets::All) != 0) { OutError = FString::Printf(TEXT("number card %d%c has a bad movement set"), Rank, SuitLetter(Suit)); return false; }
				if (Row->Level < 1 || Row->Atk < 0 || Row->Def < 0) { OutError = FString::Printf(TEXT("number card %d%c has bad stats"), Rank, SuitLetter(Suit)); return false; }
			}
		}
		if (NumNumberCardRows() != 36) { OutError = FString::Printf(TEXT("expected 36 number card rows, got %d"), NumNumberCardRows()); return false; }
		static_assert(UE_ARRAY_COUNT(GFusionTable) == 10, "expected 10 fusion rows"); // compile-time: a runtime check is dead code to Android's -Werror
		for (int32 H = 0; H < 10; ++H)
		{
			const FFusionRow& R = GFusionTable[H];
			if (static_cast<int32>(R.Hand) != H) { OutError = FString::Printf(TEXT("fusion row %d is out of order"), H); return false; }
			if ((R.Moves & MoveSets::All) == 0 || (R.Moves & ~MoveSets::All) != 0) { OutError = FString::Printf(TEXT("fusion row %d has a bad movement set"), H); return false; }
		}
		// Ladder: each hand from Two Pair up strictly beats the one below.
		for (int32 H = static_cast<int32>(EHand::Pair) + 1; H < 10; ++H)
		{
			const FFusionRow& Lo = GFusionTable[H - 1];
			const FFusionRow& Hi = GFusionTable[H];
			if (Hi.Atk <= Lo.Atk) { OutError = FString::Printf(TEXT("fusion ATK %d->%d not strictly increasing"), H - 1, H); return false; }
			if (Hi.Def <= Lo.Def) { OutError = FString::Printf(TEXT("fusion DEF %d->%d not strictly increasing"), H - 1, H); return false; }
		}
		return true;
	}

	FMoveSet CardMoveSet(const FCard& Card)
	{
		const FNumberCardRow* R = FindNumberCardRow(Card.Rank, Card.Suit);
		return (GChessMoveSets && R) ? R->Moves : MoveSets::King; // playtest 11: a king unless the chess sets are on
	}

	EMove PrimaryMove(FMoveSet Set)
	{
		static const EMove Order[] = { EMove::Queen, EMove::Rook, EMove::Bishop, EMove::Knight, EMove::Pawn, EMove::King };
		for (EMove M : Order) { if (HasMove(Set, M)) { return M; } }
		return EMove::King;
	}

	FString MoveName(EMove M)
	{
		switch (M)
		{
		case EMove::King:   return TEXT("King");
		case EMove::Knight: return TEXT("Knight");
		case EMove::Bishop: return TEXT("Bishop");
		case EMove::Rook:   return TEXT("Rook");
		case EMove::Queen:  return TEXT("Queen");
		case EMove::Pawn:   return TEXT("Pawn");
		default:            return TEXT("?");
		}
	}

	FString MoveSetLabel(FMoveSet Set)
	{
		FString Out;
		static const EMove Order[] = { EMove::Queen, EMove::Rook, EMove::Bishop, EMove::Knight, EMove::Pawn, EMove::King };
		for (EMove M : Order)
		{
			if (!HasMove(Set, M)) { continue; }
			if (!Out.IsEmpty()) { Out += TEXT("+"); }
			Out += MoveName(M);
		}
		return Out.IsEmpty() ? FString(TEXT("None")) : Out;
	}

	FString PlateMoveLabel(FMoveSet Set) { return Set == MoveSets::King ? FString() : MoveSetLabel(Set); }

	// ============================== rng ==============================

	double FRng::Next()
	{
		A = A + 0x6d2b79f5u;
		uint32 T = A;
		T = (T ^ (T >> 15)) * (T | 1u);
		T ^= T + (T ^ (T >> 7)) * (T | 61u);
		return static_cast<double>(T ^ (T >> 14)) / 4294967296.0;
	}

	void Shuffle(TArray<FCard>& Items, FRng& Rand)
	{
		for (int32 i = Items.Num() - 1; i > 0; --i)
		{
			const int32 j = static_cast<int32>(FMath::FloorToDouble(Rand.Next() * (i + 1)));
			Items.Swap(i, j);
		}
	}

	// ============================== cards ==============================

	static const ESuit GSuits[4] = { ESuit::S, ESuit::H, ESuit::D, ESuit::C };

	EElement SuitElement(ESuit Suit)
	{
		switch (Suit)
		{
		case ESuit::S: return EElement::Wind;
		case ESuit::H: return EElement::Water;
		case ESuit::D: return EElement::Earth;
		default:       return EElement::Fire;
		}
	}

	EElement CardElement(const FCard& Card)
	{
		// Playtest 4 (Justin, 2026-11-26: "From the monster"; docs/CARD_FACE_V2.md): a monster deck's number card is its monster's
		// element, whatever its suit. A classic card has no monster id, so it keeps its suit's, as every card does with the switch off.
		if (GElementFromMonster != 0 && IsNumber(Card))
		{
			const EElement Own = WarlokMonsters::MonsterElement(WarlokMonsters::MonsterIdOfCard(Card));
			if (Own != EElement::None) { return Own; }
		}
		return SuitElement(Card.Suit);
	}

	TCHAR SuitLetter(ESuit Suit)
	{
		switch (Suit)
		{
		case ESuit::S: return TEXT('S');
		case ESuit::H: return TEXT('H');
		case ESuit::D: return TEXT('D');
		default:       return TEXT('C');
		}
	}

	FString SuitGlyph(ESuit Suit)
	{
		switch (Suit)
		{
		case ESuit::S: return FString(TEXT("\u2660"));
		case ESuit::H: return FString(TEXT("\u2665"));
		case ESuit::D: return FString(TEXT("\u2666"));
		default:       return FString(TEXT("\u2663"));
		}
	}

	FString ElementName(EElement E)
	{
		switch (E)
		{
		case EElement::Wind:  return TEXT("Gale");
		case EElement::Water: return TEXT("Tide");
		case EElement::Earth: return TEXT("Stone");
		case EElement::Fire:  return TEXT("Ember");
		default:              return TEXT("");
		}
	}

	ETerrainKind ElementHome(EElement E)
	{
		switch (E)
		{
		case EElement::Wind:  return ETerrainKind::Mountain;
		case EElement::Water: return ETerrainKind::Sea;
		case EElement::Earth: return ETerrainKind::Wasteland;
		case EElement::Fire:  return ETerrainKind::Volcano;
		default:              return ETerrainKind::Normal;
		}
	}

	EElement ElementOpposed(EElement E)
	{
		switch (E)
		{
		case EElement::Wind:  return EElement::Earth;
		case EElement::Earth: return EElement::Wind;
		case EElement::Water: return EElement::Fire;
		case EElement::Fire:  return EElement::Water;
		default:              return EElement::None;
		}
	}

	FString RankLabel(int32 Rank)
	{
		switch (Rank)
		{
		case 11: return TEXT("J");
		case 12: return TEXT("Q");
		case 13: return TEXT("K");
		case 14: return TEXT("A");
		default: return FString::FromInt(Rank);
		}
	}

	FString CardLabel(const FCard& Card) { return RankLabel(Card.Rank) + SuitGlyph(Card.Suit); }
	bool IsNumber(const FCard& Card) { return Card.Rank >= 2 && Card.Rank <= 10; }
	bool IsRoyal(const FCard& Card) { return Card.Rank >= 11; }
	// Number cards read the placeholder card table (Backlog A1); anything else falls back to the V1 formula.
	int32 MonsterLevel(const FCard& Card) { const FNumberCardRow* R = FindNumberCardRow(Card.Rank, Card.Suit); return R ? R->Level : Card.Rank; }
	int32 MonsterAtk(const FCard& Card) { const FNumberCardRow* R = FindNumberCardRow(Card.Rank, Card.Suit); return R ? R->Atk : 3 * Card.Rank / 2; }
	int32 MonsterDef(const FCard& Card) { const FNumberCardRow* R = FindNumberCardRow(Card.Rank, Card.Suit); return R ? R->Def : Card.Rank; }
	// Oct 24 2026 (Justin): every number card gets a monster type (Dragon, Bird, Reptile, Beast, Fiend, Warrior, Machine,
	// Spellcaster, Aqua, Insect, Plant, Spirit) and a name. Names and types follow each card's board figure (its Midjourney
	// concept, Saved/concepts/figures/mj/num_*.jpeg, the Tripo source), which is now its card art too (T_CardMJ_num_*).
	// PLACEHOLDER names, easy to change here.
	struct FMonsterInfoRow { int32 Rank; ESuit Suit; const TCHAR* Type; const TCHAR* Name; EMonsterEffect Effect = EMonsterEffect::None; };
	static const FMonsterInfoRow GMonsterInfo[] = {
		{  2, ESuit::S, TEXT("Spirit"), TEXT("Squall Pixie"), EMonsterEffect::Draw }, // Nov 1: gained 2 SP until SP went
		{  3, ESuit::S, TEXT("Fiend"), TEXT("Gale Gargoyle") },
		{  4, ESuit::S, TEXT("Insect"), TEXT("Storm Hornet"), EMonsterEffect::Sting },
		{  5, ESuit::S, TEXT("Warrior"), TEXT("Gale Cutthroat") },
		{  6, ESuit::S, TEXT("Reptile"), TEXT("Squall Raptor") },
		{  7, ESuit::S, TEXT("Warrior"), TEXT("Wraith Archer"), EMonsterEffect::Burn },
		{  8, ESuit::S, TEXT("Fiend"), TEXT("Thunder Brute") },
		{  9, ESuit::S, TEXT("Warrior"), TEXT("Tempest Valkyrie") },
		{ 10, ESuit::S, TEXT("Dragon"), TEXT("Cyclone Wyrm") },
		{  2, ESuit::H, TEXT("Bird"), TEXT("Mist Owlet"), EMonsterEffect::Reveal },
		{  3, ESuit::H, TEXT("Aqua"), TEXT("Reef Toad") },
		{  4, ESuit::H, TEXT("Aqua"), TEXT("Lagoon Crab") },
		{  5, ESuit::H, TEXT("Reptile"), TEXT("Marsh Newt") },
		{  6, ESuit::H, TEXT("Spirit"), TEXT("Bog Phantom"), EMonsterEffect::Stun },
		{  7, ESuit::H, TEXT("Reptile"), TEXT("Spine Tortoise") },
		{  8, ESuit::H, TEXT("Spellcaster"), TEXT("Tide Witch"), EMonsterEffect::Heal },
		{  9, ESuit::H, TEXT("Reptile"), TEXT("Abyss Gator") },
		{ 10, ESuit::H, TEXT("Aqua"), TEXT("Tide Colossus") },
		{  2, ESuit::D, TEXT("Plant"), TEXT("Hollow Stump"), EMonsterEffect::Harden },
		{  3, ESuit::D, TEXT("Beast"), TEXT("Moss Bruin") },
		{  4, ESuit::D, TEXT("Plant"), TEXT("Thorn Maw"), EMonsterEffect::Sting },
		{  5, ESuit::D, TEXT("Insect"), TEXT("Quartz Snail"), EMonsterEffect::Rally },
		{  6, ESuit::D, TEXT("Warrior"), TEXT("Quarry Knight") },
		{  7, ESuit::D, TEXT("Reptile"), TEXT("Rust Viper") },
		{  8, ESuit::D, TEXT("Aqua"), TEXT("Mire Ooze") },
		{  9, ESuit::D, TEXT("Plant"), TEXT("Elder Treant") },
		{ 10, ESuit::D, TEXT("Warrior"), TEXT("Ace Kunoichi") },
		{  2, ESuit::C, TEXT("Fiend"), TEXT("Cauldron Imp"), EMonsterEffect::Burn },
		{  3, ESuit::C, TEXT("Beast"), TEXT("Ash Sabertooth") },
		{  4, ESuit::C, TEXT("Spellcaster"), TEXT("Flame Priestess"), EMonsterEffect::Rally },
		{  5, ESuit::C, TEXT("Fiend"), TEXT("Cinder Succubus"), EMonsterEffect::Stun },
		{  6, ESuit::C, TEXT("Beast"), TEXT("Ember Wolf") },
		{  7, ESuit::C, TEXT("Fiend"), TEXT("Brimstone Ogre") },
		{  8, ESuit::C, TEXT("Beast"), TEXT("Magma Minotaur") },
		{  9, ESuit::C, TEXT("Fiend"), TEXT("Inferno Duchess"), EMonsterEffect::Draw },
		{ 10, ESuit::C, TEXT("Fiend"), TEXT("Inferno Archfiend") },
	};
	static const FMonsterInfoRow* FindMonsterInfo(const FCard& Card)
	{
		for (const FMonsterInfoRow& R : GMonsterInfo) { if (R.Rank == Card.Rank && R.Suit == Card.Suit) { return &R; } }
		return nullptr;
	}
	FString MonsterName(const FCard& Card)
	{
		// Oct 26 2026: a monster deck's card is named after its monster ("Volcano Dragon Lord"); the stats stay classic.
		const FString Themed = WarlokMonsters::MonsterName(WarlokMonsters::MonsterIdOfCard(Card));
		if (!Themed.IsEmpty()) { return Themed; }
		const FMonsterInfoRow* R = FindMonsterInfo(Card);
		return R ? FString(R->Name) : ElementName(CardElement(Card)) + TEXT(" Soldier ") + CardLabel(Card);
	}
	FString MonsterType(const FCard& Card)
	{
		// Playtest 4 (Justin: "it should make sense with the name and look of the card"): with the monster's own element on, a monster
		// deck's card also reads its monster's type, so the Magma Drake is a Dragon, not the classic 7 of hearts' Reptile.
		if (GElementFromMonster != 0 && IsNumber(Card))
		{
			const FString DeckType = WarlokMonsters::DeckMonsterType(WarlokMonsters::DeckOfCard(Card));
			if (!DeckType.IsEmpty()) { return DeckType; }
		}
		const FMonsterInfoRow* R = FindMonsterInfo(Card);
		return R ? FString(R->Type) : FString(TEXT("Warrior"));
	}
	// Oct 24 2026: FLIP effects (one line on the card). Scaled up for fast, punchy duels.
	static constexpr int32 GFlipSting = 5, GFlipBurn = 6, GFlipHeal = 8, GFlipHarden = 6, GFlipRally = 4;
	EMonsterEffect MonsterEffect(const FCard& Card)
	{
		const FMonsterInfoRow* R = IsNumber(Card) ? FindMonsterInfo(Card) : nullptr;
		return R ? R->Effect : EMonsterEffect::None;
	}
	FString ChipsText(int32 N, bool bUpper, bool bSigned)
	{
		const TCHAR* Unit = FMath::Abs(N) == 1 ? (bUpper ? TEXT("CHIP") : TEXT("chip")) : (bUpper ? TEXT("CHIPS") : TEXT("chips"));
		return bSigned ? FString::Printf(TEXT("%+d %s"), N, Unit) : FString::Printf(TEXT("%d %s"), N, Unit);
	}

	void ChipStacks(int32 Chips, int32 Out[4])
	{
		int32 Rest = FMath::Max(0, Chips);
		const int32 Ones = FMath::Min(Rest, 5 + Rest % 5);
		Rest -= Ones;
		int32 Fives = FMath::Min(4, Rest / 5);
		Rest -= Fives * 5;
		const int32 Tens = FMath::Min(4, Rest / 10);
		Rest -= Tens * 10;
		const int32 Quarters = Rest / 25;
		Rest -= Quarters * 25;
		Fives += Rest / 5; // what's left is a multiple of 5
		Out[0] = Quarters;
		Out[1] = Tens;
		Out[2] = Fives;
		Out[3] = Ones;
	}

	FString MonsterEffectText(const FCard& Card)
	{
		switch (MonsterEffect(Card))
		{
		case EMonsterEffect::Sting:  return FString::Printf(TEXT("FLIP: Adjacent enemies -%d ATK/DEF."), GFlipSting);
		case EMonsterEffect::Burn:   return FString::Printf(TEXT("FLIP: Your rival loses %d chips."), GFlipBurn);
		case EMonsterEffect::Reveal: return TEXT("FLIP: Reveal hidden enemy monsters.");
		case EMonsterEffect::Stun:   return TEXT("FLIP: Stun the strongest enemy 1 turn.");
		case EMonsterEffect::Heal:   return FString::Printf(TEXT("FLIP: You gain %d chips."), GFlipHeal);
		case EMonsterEffect::Harden: return FString::Printf(TEXT("FLIP: This card gains %d ATK/DEF."), GFlipHarden);
		case EMonsterEffect::Rally:  return FString::Printf(TEXT("FLIP: Your others gain %d ATK/DEF."), GFlipRally);
		case EMonsterEffect::Draw:   return TEXT("FLIP: Draw 1 card.");
		default:                     return FString();
		}
	}

	FCard MakeCard(const FString& Id, int32 Rank, ESuit Suit)
	{
		FCard C;
		C.Id = Id;
		C.Rank = Rank;
		C.Suit = Suit;
		return C;
	}

	TArray<FCard> MakeDeck(const FString& Owner)
	{
		TArray<FCard> Deck;
		Deck.Reserve(52);
		for (ESuit Suit : GSuits)
		{
			for (int32 Rank = 2; Rank <= 14; ++Rank)
			{
				Deck.Add(MakeCard(FString::Printf(TEXT("%s-%s%c"), *Owner, *RankLabel(Rank), SuitLetter(Suit)), Rank, Suit));
			}
		}
		return Deck;
	}

	FString RoyalSpellName(int32 Rank)
	{
		switch (Rank)
		{
		case 11: return TEXT("Power-Up");
		case 12: return TEXT("Heal");
		case 13: return TEXT("Trap");
		case 14: return TEXT("Spell");
		default: return TEXT("");
		}
	}

	FString RoyalSpellText(int32 Rank)
	{
		switch (Rank)
		{
		case 11: return TEXT("Power up one of your monsters");
		case 12: return TEXT("Recover chips");
		case 13: return TEXT("Set face-down next to your leader");
		case 14: return TEXT("Strike the rival");
		default: return TEXT("");
		}
	}

	// =====================================================================================================
	// ROYAL SPELL & TRAP TABLE: aggressive, terrain-shifting, high-impact DotR x Balatro spells.
	// J = Elemental Surge (+ATK/DEF + cross terrain shift), Q = Field Cataclysm (3x3 center terrain shift + momentum),
	// K = Combat Traps, A = High-Impact Breakers & Direct Strikes.
	// =====================================================================================================
	static const int32 GPowerUpAny = 6;       // J: +6 ATK/DEF on any ally (+ terrain cross shift!)
	static const int32 GPowerUpMatch = 9;     // J: +9 ATK/DEF when suit matches element (+ terrain cross shift!)
	static const int32 GStrikeDamage = 12;    // A-spade direct strike + +4 ATK team surge
	static const int32 GStrikeBuff = 4;       // A-spade team ATK bonus
	static const int32 GMaelstromDrain = 6;   // A-heart strongest foe -6 ATK/DEF, bound 1, Sea cross
	static const int32 GRainPerMonster = 5;   // A-club per enemy monster (min 8) + enemy -4 ATK & Volcano
	static const int32 GRainMinDamage = 8;    // A-club minimum burn even on empty board
	static const int32 GRainDebuff = 4;       // A-club enemy ATK/DEF debuff
	static const int32 GTripwireMaxAtk = 18;  // K-spade destroys intruder up to 18 ATK (catches weak pairs too)
	static const int32 GTripwireDrain = 6;    // K-spade debuff on surviving intruder
	static const int32 GGravityDrain = 8;     // K-diamond permanent ATK/DEF loss
	static const int32 GTrapReflect = 8;      // K-heart / K-club chip damage reflected on guard trigger
	static const int32 GHealTonic = 12;       // Q-heart High Tide heal + +4 team ATK/DEF + 3x3 Sea
	static const int32 QHeartBuff = 4;        // Q-heart team ATK/DEF buff
	static const int32 QDiamondBuff = 5;      // Q-diamond Tectonic Wall team ATK/DEF buff + clear center traps
	static const int32 QClubBurn = 6;         // Q-club Volcanic Surge rival chip burn + refresh/rally
	static const int32 QClubBuff = 5;         // Q-club fallback team buff when no ally has acted yet
	static const int32 GCrushThreshold = 25;  // DotR Crush tile: shatters monsters with effective ATK >= 25
	static const int32 GBattleTrophy = 2;     // Battle Conquest: victorious monster gains +2 ATK/DEF & claims tile

	// Playtest 10 (GRoyalScale): every number above that a royal gives, takes or drains goes through RoyalNumber where it's used, so
	// the effect and the card's words agree (Warlok.Core.Drift.ARoyalDoesWhatItsWordsSay); the K of spades' kill threshold
	// (GTripwireMaxAtk) stays as it is.
	int32 RoyalNumber(int32 Base) { return GRoyalScale == 100 ? Base : FMath::Max(1, (Base * GRoyalScale + 50) / 100); }
	int32 StrikeChips() { return RoyalNumber(GStrikeDamage); }
	int32 RainChips(int32 FoeMonsters) { return FMath::Max(RoyalNumber(GRainMinDamage), RoyalNumber(GRainPerMonster) * FoeMonsters); }
	int32 VolcanoChips() { return RoyalNumber(QClubBurn); }
	int32 TrapChips() { return RoyalNumber(GTrapReflect); }
	int32 PowerUpBonus(bool bMatch) { return RoyalNumber(bMatch ? GPowerUpMatch : GPowerUpAny); }

	FString RoyalCardName(const FCard& Card)
	{
		static const TCHAR* Names[4][4] = {
			// S                      H                      D                       C
			{ TEXT("Gale Surge"),    TEXT("Tide Surge"),    TEXT("Stone Surge"),    TEXT("Ember Surge") },   // J
			{ TEXT("Tempest Shift"), TEXT("High Tide"),     TEXT("Tectonic Wall"),  TEXT("Volcanic Surge") },// Q
			{ TEXT("Tripwire"),      TEXT("Velvet Rope"),   TEXT("Gravity Well"),   TEXT("Mirror Ante") },   // K
			{ TEXT("Gale Strike"),   TEXT("Maelstrom"),     TEXT("Rupture"),        TEXT("Inferno Nova") },  // A
		};
		if (!IsRoyal(Card)) { return FString(); }
		return Names[Card.Rank - 11][static_cast<int32>(Card.Suit)];
	}

	FString RoyalCardText(const FCard& Card)
	{
		if (!IsRoyal(Card)) { return FString(); }
		const FString El = ElementName(SuitElement(Card.Suit));
		const TCHAR* Home = TerrainName(ElementHome(SuitElement(Card.Suit)));
		switch (Card.Rank)
		{
		case 11: return FString::Printf(TEXT("Ally +%d (+%d %s) & %s cross"), RoyalNumber(GPowerUpAny), RoyalNumber(GPowerUpMatch), *El, Home);
		case 12:
			switch (Card.Suit)
			{
			case ESuit::S: return TEXT("3x3 Mountain, reveal foes & draw 1");
			case ESuit::H: return FString::Printf(TEXT("3x3 Sea, +%d chips & allies +%d ATK/DEF"), RoyalNumber(GHealTonic), RoyalNumber(QHeartBuff));
			case ESuit::D: return FString::Printf(TEXT("3x3 Wasteland, allies +%d & clear traps"), RoyalNumber(QDiamondBuff));
			default:       return FString::Printf(TEXT("3x3 Volcano, ready 1 ally & -%d rival chips"), RoyalNumber(QClubBurn));
			}
		case 13:
			switch (Card.Suit)
			{
			case ESuit::S: return FString::Printf(TEXT("TRAP: kill ATK <= %d, else -%d & bind 1"), GTripwireMaxAtk, RoyalNumber(GTripwireDrain));
			case ESuit::D: return FString::Printf(TEXT("TRAP: intruder -%d ATK/DEF & bind 2"), RoyalNumber(GGravityDrain));
			case ESuit::H: return FString::Printf(TEXT("TRAP: stop attack, bind 2 & -%d chips"), RoyalNumber(GTrapReflect));
			default:       return FString::Printf(TEXT("TRAP: destroy attacker & -%d chips"), RoyalNumber(GTrapReflect));
			}
		default:
			switch (Card.Suit)
			{
			case ESuit::S: return FString::Printf(TEXT("Rival -%d chips & allies +%d ATK"), RoyalNumber(GStrikeDamage), RoyalNumber(GStrikeBuff));
			case ESuit::H: return FString::Printf(TEXT("Strongest foe -%d, bind 1 & Sea cross"), RoyalNumber(GMaelstromDrain));
			case ESuit::D: return TEXT("Destroy strongest foe & Wasteland tile");
			default:       return FString::Printf(TEXT("-%d/foe (min %d), foes -%d & Volcano"), RoyalNumber(GRainPerMonster), RoyalNumber(GRainMinDamage), RoyalNumber(GRainDebuff));
			}
		}
	}

	bool IsTrapCard(const FCard& Card) { return Card.Rank == 13; }
	bool IsSpellCard(const FCard& Card) { return Card.Rank == 11 || Card.Rank == 12 || Card.Rank == 14; }

	ETrapKind TrapKindOf(const FCard& Card)
	{
		if (!IsTrapCard(Card)) { return ETrapKind::None; }
		return (Card.Suit == ESuit::S || Card.Suit == ESuit::D) ? ETrapKind::Entry : ETrapKind::Guard;
	}

	// ============================== combat ==============================

	FCombatOutcome ResolveCombat(int32 AtkVal, int32 DefVal, bool bDefenderDefending)
	{
		FCombatOutcome Out;
		if (AtkVal > DefVal)
		{
			Out.bDefenderDies = true;
			if (!bDefenderDefending) { Out.DefenderOwnerDamage = AtkVal - DefVal; }
		}
		else if (AtkVal < DefVal)
		{
			Out.AttackerOwnerDamage = DefVal - AtkVal;
			if (!bDefenderDefending) { Out.bAttackerDies = true; } // vs a wall the attacker bounces but pays
		}
		else if (!bDefenderDefending)
		{
			Out.bAttackerDies = true;
			Out.bDefenderDies = true;
		}
		return Out;
	}

	// ============================== poker ==============================

	FString HandName(EHand Hand)
	{
		switch (Hand)
		{
		case EHand::High:          return TEXT("High Card");
		case EHand::Pair:          return TEXT("Pair");
		case EHand::TwoPair:       return TEXT("Two Pair");
		case EHand::Three:         return TEXT("Three of a Kind");
		case EHand::Straight:      return TEXT("Straight");
		case EHand::Flush:         return TEXT("Flush");
		case EHand::FullHouse:     return TEXT("Full House");
		case EHand::Four:          return TEXT("Four of a Kind");
		case EHand::StraightFlush: return TEXT("Straight Flush");
		default:                   return TEXT("Royal Flush");
		}
	}

	int32 HandSizeRequired(EHand Hand)
	{
		switch (Hand)
		{
		case EHand::High:    return 1;
		case EHand::Pair:    return 2;
		case EHand::TwoPair: return 4;
		case EHand::Three:   return 3;
		case EHand::Four:    return 4;
		default:             return 5;
		}
	}

	// Fusion tiers, titles, stats and movement live in GFusionTable (placeholder card table above).
	FMoveSet FusionMoveSet(EHand Hand) { return GChessMoveSets ? FusionRow(Hand).Moves : MoveSets::King; } // playtest 11
	FString FusionTier(EHand Hand) { return FusionRow(Hand).Tier; }

	FString FusionBurstText(EHand Hand)
	{
		// Run v2 Q4: empty for a hand that fires no burst (GBurstFromHand), and no chips with GBurstChips 0.
		if (!BurstFires(Hand)) { return FString(); }
		auto Chips = [](int32 N) { return GBurstChips ? FString::Printf(TEXT(" & -%d rival chips"), N) : FString(); };
		switch (Hand)
		{
		case EHand::Pair:          return TEXT("Awakens plain tile to Mountain");
		case EHand::TwoPair:       return TEXT("Wasteland cross on summon");
		case EHand::Three:         return TEXT("Wasteland cross, breaks traps") + Chips(5);
		case EHand::Straight:      return TEXT("Mountain cross") + Chips(8);
		case EHand::Flush:         return TEXT("3x3 Sea surge & draw 1 card");
		case EHand::FullHouse:     return TEXT("3x3 Volcano surge & allies +5 ATK/DEF");
		case EHand::Four:          return TEXT("3x3 Volcano surge") + Chips(12);
		case EHand::StraightFlush: return TEXT("3x3 Sea surge") + Chips(12);
		case EHand::RoyalFlush:    return TEXT("3x3 Volcano cataclysm") + Chips(12);
		default:                   return FString();
		}
	}

	static bool IsStraight(const TArray<int32>& Ranks)
	{
		TArray<int32> U;
		for (int32 R : Ranks) { U.AddUnique(R); }
		U.Sort();
		if (U.Num() != 5) { return false; }
		if (U[4] - U[0] == 4) { return true; }
		return U[0] == 2 && U[1] == 3 && U[2] == 4 && U[3] == 5 && U[4] == 14; // wheel
	}

	EHand EvaluateHand(const TArray<FCard>& Cards)
	{
		const int32 N = Cards.Num();
		if (N == 0) { return EHand::High; }
		TMap<int32, int32> Counts;
		TArray<int32> Ranks;
		TSet<ESuit> Suits;
		int32 MinRank = 99;
		for (const FCard& C : Cards)
		{
			Counts.FindOrAdd(C.Rank) += 1;
			Ranks.Add(C.Rank);
			Suits.Add(C.Suit);
			MinRank = FMath::Min(MinRank, C.Rank);
		}
		TArray<int32> Groups;
		Counts.GenerateValueArray(Groups);
		Groups.Sort([](int32 A, int32 B) { return A > B; });
		const int32 G0 = Groups[0];
		const int32 G1 = Groups.Num() > 1 ? Groups[1] : 0;
		const bool bFlush = N == 5 && Suits.Num() == 1;
		const bool bStraight = N == 5 && IsStraight(Ranks);
		if (bStraight && bFlush) { return MinRank == 10 ? EHand::RoyalFlush : EHand::StraightFlush; }
		if (G0 == 4) { return EHand::Four; }
		if (G0 == 3 && G1 == 2) { return EHand::FullHouse; }
		if (bFlush) { return EHand::Flush; }
		if (bStraight) { return EHand::Straight; }
		if (G0 == 3) { return EHand::Three; }
		if (G0 == 2 && G1 == 2) { return EHand::TwoPair; }
		if (G0 == 2) { return EHand::Pair; }
		return EHand::High;
	}

	bool FusionCategory(const TArray<FCard>& Cards, EHand& OutHand)
	{
		if (Cards.Num() < 2 || Cards.Num() > 5) { return false; }
		const EHand Cat = EvaluateHand(Cards);
		if (Cat == EHand::High) { return false; }
		if (HandSizeRequired(Cat) != Cards.Num()) { return false; }
		OutHand = Cat;
		return true;
	}

	/** A console knob of nine numbers, Pair to Royal Flush: parsed again only when it changes; a missing number takes its default. */
	struct FHandKnob
	{
		FString Parsed;
		TArray<float> Values;
		float Get(EHand Hand, const FString& Knob, const TCHAR* DefaultText)
		{
			if (Parsed != Knob || Values.Num() == 0)
			{
				Parsed = Knob;
				TArray<FString> Parts;
				Knob.ParseIntoArrayWS(Parts);
				TArray<FString> Defaults;
				FString(DefaultText).ParseIntoArrayWS(Defaults);
				Values.Reset();
				for (int32 i = 0; i < Defaults.Num(); ++i) { Values.Add(FCString::Atof(Parts.IsValidIndex(i) ? *Parts[i] : *Defaults[i])); }
			}
			const int32 i = static_cast<int32>(Hand) - static_cast<int32>(EHand::Pair);
			return Values.IsValidIndex(i) ? Values[i] : 0.f;
		}
	};

	float FusionFloor(EHand Hand)
	{
		static FHandKnob Knob;
		return Knob.Get(Hand, GFusionFloors, BalanceDefaults::FusionFloors);
	}

	float FusionMultiplier(EHand Hand)
	{
		static FHandKnob Knob;
		return Knob.Get(Hand, GFusionMults, BalanceDefaults::FusionMults);
	}

	void FusionAtkRange(EHand Hand, int32& OutLo, int32& OutHi)
	{
		if (GFusionStats == 0) { OutLo = OutHi = FusionRow(Hand).Atk; return; }
		// The lowest and highest average of each hand's cards, Pair to Royal Flush: 2-2 to A-A, 3-3-2-2 to A-A-K-K, 2-2-2 to A-A-A,
		// 2-3-4-5-6 to 10-J-Q-K-A, 2-3-4-5-7 to A-K-Q-J-9, 2-2-2-3-3 to A-A-A-K-K, 2-2-2-2 to A-A-A-A, 2-3-4-5-6 to 9-10-J-Q-K, 10-J-Q-K-A.
		static const float Lo[9] = { 2.f, 2.5f, 2.f, 4.f, 4.2f, 2.4f, 2.f, 4.f, 12.f };
		static const float Hi[9] = { 14.f, 13.5f, 14.f, 12.f, 11.8f, 13.6f, 14.f, 11.f, 12.f };
		const int32 i = FMath::Clamp(static_cast<int32>(Hand) - static_cast<int32>(EHand::Pair), 0, 8);
		const float F = FusionFloor(Hand), M = FusionMultiplier(Hand);
		OutLo = FMath::FloorToInt(F + M * Lo[i] + 1e-3f);
		OutHi = FMath::FloorToInt(F + M * Hi[i] + 1e-3f);
	}

	int32 FusionCardPower(const FCard& Card, bool bDef)
	{
		if (const FNumberCardRow* Row = IsNumber(Card) ? FindNumberCardRow(Card.Rank, Card.Suit) : nullptr) { return bDef ? Row->Def : Row->Atk; }
		return bDef ? 8 * Card.Rank / 10 : Card.Rank; // J 11, Q 12, K 13, A 14 (DEF 8, 9, 10, 11): the scale of the numbers
	}

	bool FusionResult(const TArray<FCard>& Cards, FFusionResult& Out)
	{
		EHand Cat;
		if (!FusionCategory(Cards, Cat)) { return false; }
		const FFusionRow& S = FusionRow(Cat);
		Out.Hand = Cat;
		Out.Name = S.Title;
		Out.Atk = S.Atk;
		Out.Def = S.Def;
		if (GFusionStats != 0 && Cards.Num() > 0)
		{
			// Justin, Oct 29 2026: the average power of the cards fused counts, so a pair of 2s is weaker than a pair of 10s. Nov 1:
			// the hand's floor under it, so any pair beats a lone card and any two pair beats any pair, as in poker. Rounded down
			// to whole chips (Oct 31; were tens of LP), like every printed stat; the epsilon keeps a sum like 58 + 4.2 on 62.
			int64 SumAtk = 0, SumDef = 0;
			for (const FCard& C : Cards) { SumAtk += FusionCardPower(C, false); SumDef += FusionCardPower(C, true); }
			const float F = FusionFloor(Cat), M = FusionMultiplier(Cat);
			Out.Atk = FMath::FloorToInt(F + M * static_cast<float>(SumAtk) / Cards.Num() + 1e-3f);
			Out.Def = FMath::FloorToInt(F + M * static_cast<float>(SumDef) / Cards.Num() + 1e-3f);
		}
		Out.Moves = GChessMoveSets ? S.Moves : MoveSets::King; // playtest 11: every monster moves like a king
		Out.Element = S.Element; // Oct 29: the fusion card's own element, not the suits'
		return true;
	}

	// ============================== maps ==============================

	static const FMapDef GMaps[] = {
		{ TEXT("crossroads"), TEXT("Crossroads"), TEXT("A central pillar surrounded by four surging elemental highways."), {
			TEXT(". . . . . . ."),
			TEXT(". V M . M S ."),
			TEXT(". V M W M S ."),
			TEXT("W . . # . . W"),
			TEXT(". S M W M V ."),
			TEXT(". S M . M V ."),
			TEXT(". . . . . . .") } },
		{ TEXT("twin-peaks"), TEXT("Twin Peaks"), TEXT("Mountain ridges on the flanks, a surging sea channel down the middle."), {
			TEXT(". . . . . . ."),
			TEXT("M M . S . M M"),
			TEXT("M W . S . W M"),
			TEXT("V . S S S . V"),
			TEXT("M W . S . W M"),
			TEXT("M M . S . M M"),
			TEXT(". . . . . . .") } },
		{ TEXT("gauntlet"), TEXT("The Gauntlet"), TEXT("A roaring volcano spine with mountain and sea flanks."), {
			TEXT(". . . . . . ."),
			TEXT("W M . V . M W"),
			TEXT("# M V V V S #"),
			TEXT(". W V V V W ."),
			TEXT("# S V V V M #"),
			TEXT("W M . V . M W"),
			TEXT(". . . . . . .") } },
		{ TEXT("four-winds"), TEXT("Four Winds"), TEXT("All four elements clash across wide diagonals."), {
			TEXT(". . . . . . ."),
			TEXT(". M S . W V ."),
			TEXT("M . S W W . V"),
			TEXT(". W . . . W ."),
			TEXT("V . W W S . M"),
			TEXT(". V W . S M ."),
			TEXT(". . . . . . .") } },
		{ TEXT("velvet-lagoon"), TEXT("Velvet Lagoon"), TEXT("A wide sea basin ringed by volcanic vents and wasteland flanks."), {
			TEXT(". . . . . . ."),
			TEXT("W . S . S . W"),
			TEXT("W V S S S V W"),
			TEXT(". M S . S M ."),
			TEXT("W V S S S V W"),
			TEXT("W . S . S . W"),
			TEXT(". . . . . . .") } },
		{ TEXT("ivory-spiral"), TEXT("Ivory Spiral"), TEXT("Pinwheel bastions with fast elemental corridors."), {
			TEXT(". . . . . . ."),
			TEXT(". # M . S M ."),
			TEXT("W . . V V . S"),
			TEXT(". M V . V M ."),
			TEXT("S . V V . . W"),
			TEXT(". M S . M # ."),
			TEXT(". . . . . . .") } },
		{ TEXT("keep-gate"), TEXT("Keep Gate"), TEXT("Mountain gates flank an open central battleground of all four elements."), {
			TEXT(". . . . . . ."),
			TEXT(". S M . M V ."),
			TEXT("# . M W V . #"),
			TEXT("W . S . S . W"),
			TEXT("# . V W M . #"),
			TEXT(". V M . M S ."),
			TEXT(". . . . . . .") } },
		{ TEXT("card-room"), TEXT("The Card Room"), TEXT("Elemental lanes sweep around twin stone pillars."), {
			TEXT(". . . . . . ."),
			TEXT(". V M S M V ."),
			TEXT("W . # S # . W"),
			TEXT("M S W . W S M"),
			TEXT("W . # S # . W"),
			TEXT(". V M S M V ."),
			TEXT(". . . . . . .") } },
		{ TEXT("ivory-stair"), TEXT("Ivory Stair"), TEXT("Volcanic steps climb the diagonal with flanking sea and mountain lanes."), {
			TEXT(". . . . . . ."),
			TEXT(". S . W . M M"),
			TEXT("S . V . M . W"),
			TEXT(". W V . V W ."),
			TEXT("W . M . V . S"),
			TEXT("M M . W . S ."),
			TEXT(". . . . . . .") } },
		// Backlog B6 test map: every DotR terrain kind (+ Volcano) on one point-symmetric board.
		// F forest, G meadow, K dark, T toon, X crush, L/# labyrinth (wall).
		{ TEXT("terrain-trial"), TEXT("Terrain Trial"), TEXT("Test map: all ten terrain kinds on one board."), {
			TEXT(". . . . . . ."),
			TEXT("F G W . W G F"),
			TEXT("K T M L S T K"),
			TEXT("X V . . . V X"),
			TEXT("K T S L M T K"),
			TEXT("F G W . W G F"),
			TEXT(". . . . . . .") } },
	};

	int32 NumMaps() { return UE_ARRAY_COUNT(GMaps); }
	const FMapDef& GetMapByIndex(int32 Index) { return GMaps[FMath::Clamp(Index, 0, NumMaps() - 1)]; }

	const FMapDef* FindMap(const FString& Id)
	{
		for (const FMapDef& M : GMaps)
		{
			if (Id == M.Id) { return &M; }
		}
		return nullptr;
	}

	bool ParseMap(const FMapDef& Def, ETerrainKind (&Out)[Board][Board])
	{
		for (int32 Y = 0; Y < Board; ++Y)
		{
			TArray<FString> Cells;
			FString(Def.Rows[Board - 1 - Y]).ParseIntoArray(Cells, TEXT(" "), true);
			if (Cells.Num() != Board) { return false; }
			for (int32 X = 0; X < Board; ++X)
			{
				const TCHAR Ch = Cells[X].Len() == 1 ? Cells[X][0] : TEXT('?');
				switch (Ch)
				{
				case TEXT('.'): Out[Y][X] = ETerrainKind::Normal; break;
				case TEXT('M'): Out[Y][X] = ETerrainKind::Mountain; break;
				case TEXT('S'): Out[Y][X] = ETerrainKind::Sea; break;
				case TEXT('W'): Out[Y][X] = ETerrainKind::Wasteland; break;
				case TEXT('V'): Out[Y][X] = ETerrainKind::Volcano; break;
				case TEXT('#'): Out[Y][X] = ETerrainKind::Wall; break;
				case TEXT('L'): Out[Y][X] = ETerrainKind::Wall; break; // Labyrinth
				case TEXT('F'): Out[Y][X] = ETerrainKind::Forest; break;
				case TEXT('G'): Out[Y][X] = ETerrainKind::Meadow; break;
				case TEXT('K'): Out[Y][X] = ETerrainKind::Dark; break;
				case TEXT('T'): Out[Y][X] = ETerrainKind::Toon; break;
				case TEXT('X'): Out[Y][X] = ETerrainKind::Crush; break;
				default: return false;
				}
			}
		}
		return true;
	}

	// ============================== game ==============================

	static const int32 Neighbours[8][2] = { { -1, -1 }, { 0, -1 }, { 1, -1 }, { -1, 0 }, { 1, 0 }, { -1, 1 }, { 0, 1 }, { 1, 1 } };
	static const int32 KnightOffs[8][2] = { { 1, 2 }, { 2, 1 }, { -1, 2 }, { -2, 1 }, { 1, -2 }, { 2, -1 }, { -1, -2 }, { -2, -1 } };
	static const int32 Ortho[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
	static const int32 Diag[4][2] = { { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 } };
	/** Run v2 (GDiagonalSteps): the 8 steps round a unit, Ortho's four first and in its order, so a diagonal comes after them in a
	 *  move list and only wins a tie for the AI when it's better. */
	static const int32 KingSteps[8][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 } };

	/** The directions one DotR step may take: up, down, left or right (today), or the 8 round a unit with GDiagonalSteps on. */
	static int32 StepDirs(const int32 (*&OutDirs)[2])
	{
		if (GDiagonalSteps != 0) { OutDirs = KingSteps; return 8; }
		OutDirs = Ortho;
		return 4;
	}

	// ---------- dynamic terrain & Balatro synergy draw helpers ----------
	static FString WhoName(int32 P);
	static void PushLog(FState& S, const FString& Line);

	static bool ShiftTerrain(FState& S, int32 X, int32 Y, ETerrainKind Kind)
	{
		if (!InBounds(X, Y) || S.Terrain[Y][X] == ETerrainKind::Wall || S.Terrain[Y][X] == Kind) { return false; }
		S.Terrain[Y][X] = Kind;
		return true;
	}

	static int32 ShiftTerrainCross(FState& S, int32 Cx, int32 Cy, ETerrainKind Kind)
	{
		int32 Changed = ShiftTerrain(S, Cx, Cy, Kind) ? 1 : 0;
		for (const auto& D : Ortho) { Changed += ShiftTerrain(S, Cx + D[0], Cy + D[1], Kind) ? 1 : 0; }
		return Changed;
	}

	static int32 ShiftTerrainZone(FState& S, int32 Cx, int32 Cy, ETerrainKind Kind)
	{
		int32 Changed = 0;
		for (int32 Dy = -1; Dy <= 1; ++Dy)
		{
			for (int32 Dx = -1; Dx <= 1; ++Dx) { Changed += ShiftTerrain(S, Cx + Dx, Cy + Dy, Kind) ? 1 : 0; }
		}
		return Changed;
	}

	static EHand BestFusionHandIn(const TArray<FCard>& Hand)
	{
		const int32 N = FMath::Min(Hand.Num(), 10);
		EHand Best = EHand::High;
		TArray<FCard> Sub;
		for (uint32 Mask = 3; Mask < (1u << N); ++Mask)
		{
			const int32 C = static_cast<int32>(FPlatformMath::CountBits(Mask));
			if (C < 2 || C > 5) { continue; }
			Sub.Reset();
			for (int32 i = 0; i < N; ++i) { if (Mask & (1u << i)) { Sub.Add(Hand[i]); } }
			EHand H = EHand::High;
			if (FusionCategory(Sub, H) && static_cast<int32>(H) > static_cast<int32>(Best)) { Best = H; }
		}
		return Best;
	}

	/** Balatro-style synergy draw for player 0 (GPlayerDrawAssist > 0, never on scripted tutorial deals):
	 *  pulls ONLY real cards already in player 0's deck so player 0 almost always has a lively poker fusion to play,
	 *  and regularly sees Two Pair / Three of a Kind / Straight / Flush draws. Deterministic on S.Seed + S.Turn. */
	static void ApplyPlayerDrawAssist(FState& S, int32 P)
	{
		if (GPlayerDrawAssist <= 0 || P != 0 || S.bScriptedDeal) { return; }
		FPlayer& Pl = S.Players[P];
		if (Pl.Deck.Num() == 0 || Pl.Hand.Num() < 2) { return; }
		const EHand Before = BestFusionHandIn(Pl.Hand);
		if (static_cast<int32>(Before) >= static_cast<int32>(EHand::TwoPair)) { return; }
		// Always rescue dead High-Card hands; gently nudge ~20% of Pair hands toward Two Pair / Trips / Straight / Flush.
		const bool bUpgradePair = Before == EHand::Pair && ((S.Seed ^ (static_cast<uint32>(S.Turn) * 7919u + 31u)) % 100u) < 20u;
		if (Before == EHand::Pair && !bUpgradePair) { return; }

		// Pick the weakest expendable slot in hand (not part of an existing pair).
		TMap<int32, int32> RankCounts;
		for (const FCard& C : Pl.Hand) { RankCounts.FindOrAdd(C.Rank) += 1; }
		int32 SwapSlot = -1;
		for (int32 i = 0; i < Pl.Hand.Num(); ++i)
		{
			if (RankCounts[Pl.Hand[i].Rank] >= 2) { continue; }
			if (SwapSlot < 0 || (!IsRoyal(Pl.Hand[i]) && (IsRoyal(Pl.Hand[SwapSlot]) || Pl.Hand[i].Rank < Pl.Hand[SwapSlot].Rank)))
			{
				SwapSlot = i;
			}
		}
		if (SwapSlot < 0) { return; }

		const int32 SearchCap = FMath::Min(Pl.Deck.Num(), Before == EHand::High ? 18 : 12);
		int32 BestDeckIdx = -1;
		EHand BestAfter = Before;
		int32 BestCardRank = -1;
		TArray<FCard> Probe = Pl.Hand;
		for (int32 d = 0; d < SearchCap; ++d)
		{
			Probe[SwapSlot] = Pl.Deck[d];
			const EHand H = BestFusionHandIn(Probe);
			if (static_cast<int32>(H) > static_cast<int32>(BestAfter)
				|| (H == BestAfter && static_cast<int32>(H) > static_cast<int32>(Before) && Pl.Deck[d].Rank > BestCardRank))
			{
				BestAfter = H;
				BestDeckIdx = d;
				BestCardRank = Pl.Deck[d].Rank;
			}
		}
		if (BestDeckIdx >= 0)
		{
			Swap(Pl.Hand[SwapSlot], Pl.Deck[BestDeckIdx]);
		}
	}

	/** Draws up to Need cards for player Me, deterministically reshuffling the grave into the deck if needed.
	 *  Returns how many cards were actually drawn (0 only when both deck and grave are completely empty). */
	static int32 DrawCards(FState& S, int32 Me, int32 Need)
	{
		FPlayer& Pl = S.Players[Me];
		int32 Drawn = 0;
		while (Drawn < Need)
		{
			if (Pl.Deck.Num() == 0)
			{
				if (Pl.Grave.Num() == 0) { break; }
				FRng ReshuffleRng(S.Seed ^ (static_cast<uint32>(S.Turn) * 2654435761u) ^ (static_cast<uint32>(Me + 1) * 1013904223u));
				Pl.Deck = MoveTemp(Pl.Grave);
				Pl.Grave.Reset();
				Shuffle(Pl.Deck, ReshuffleRng);
				PushLog(S, FString::Printf(TEXT("%s reshuffled the grave into the deck."), *WhoName(Me)));
			}
			const int32 Take = FMath::Min(Need - Drawn, Pl.Deck.Num());
			Pl.Hand.Append(Pl.Deck.GetData(), Take);
			Pl.Deck.RemoveAt(0, Take);
			Drawn += Take;
		}
		return Drawn;
	}

	FState NewGame(uint32 Seed, const FString& MapIdIn)
	{
		return NewGameWithDecks(Seed, MapIdIn, MakeDeck(TEXT("p0")), MakeDeck(TEXT("p1")));
	}

	FState NewGameWithDecks(uint32 Seed, const FString& MapIdIn, const TArray<FCard>& Deck0, const TArray<FCard>& Deck1)
	{
		FRng Rand(Seed);
		const FMapDef* Map = FindMap(MapIdIn);
		if (!Map) { Map = &GMaps[0]; }
		FState S;
		S.MapId = Map->Id;
		S.Seed = Seed;
		ParseMap(*Map, S.Terrain);
		auto MakeLeader = [](int32 Owner, int32 Y)
		{
			FPiece L;
			L.Id = FString::Printf(TEXT("L%d"), Owner);
			L.Owner = Owner;
			L.Kind = EPieceKind::Leader;
			L.Name = Owner == 0 ? TEXT("Your Leader") : TEXT("Rival Leader");
			L.X = 3;
			L.Y = Y;
			L.Moves = MoveSets::King; // leader movement unchanged (Backlog A1)
			L.Stance = EStance::Def;
			return L;
		};
		S.Pieces.Add(MakeLeader(0, 0));
		S.Pieces.Add(MakeLeader(1, Board - 1));
		const int32 TargetHand = FMath::Clamp(GHandSize, 3, 10);
		for (int32 P = 0; P < 2; ++P)
		{
			TArray<FCard> Deck = P == 0 ? Deck0 : Deck1;
			Shuffle(Deck, Rand);
			FPlayer& Pl = S.Players[P];
			const int32 Deal = FMath::Min(TargetHand + (P == 0 && GFirstDraw > 0 ? 1 : 0), Deck.Num());
			Pl.Hand.Append(Deck.GetData(), Deal);
			Pl.Deck.Append(Deck.GetData() + Deal, Deck.Num() - Deal);
		}
		ApplyPlayerDrawAssist(S, 0);
		S.Log.Add(FString::Printf(TEXT("Duel on %s. You go first."), Map->Name));
		return S;
	}

	ETerrainKind TerrainAt(const FState& S, int32 X, int32 Y) { return S.Terrain[Y][X]; }

	const TCHAR* TerrainName(ETerrainKind T)
	{
		switch (T)
		{
		case ETerrainKind::Normal:    return TEXT("Normal");
		case ETerrainKind::Mountain:  return TEXT("Mountain");
		case ETerrainKind::Sea:       return TEXT("Sea");
		case ETerrainKind::Wasteland: return TEXT("Wasteland");
		case ETerrainKind::Volcano:   return TEXT("Volcano");
		case ETerrainKind::Wall:      return TEXT("Labyrinth");
		case ETerrainKind::Forest:    return TEXT("Forest");
		case ETerrainKind::Meadow:    return TEXT("Meadow");
		case ETerrainKind::Dark:      return TEXT("Dark");
		case ETerrainKind::Toon:      return TEXT("Toon");
		case ETerrainKind::Crush:     return TEXT("Crush");
		default:                      return TEXT("?");
		}
	}

	const FPiece* PieceAt(const FState& S, int32 X, int32 Y)
	{
		for (const FPiece& P : S.Pieces) { if (P.X == X && P.Y == Y) { return &P; } }
		return nullptr;
	}

	static FPiece* PieceAtMut(FState& S, int32 X, int32 Y)
	{
		for (FPiece& P : S.Pieces) { if (P.X == X && P.Y == Y) { return &P; } }
		return nullptr;
	}

	const FPiece* FindPiece(const FState& S, const FString& Id)
	{
		for (const FPiece& P : S.Pieces) { if (P.Id == Id) { return &P; } }
		return nullptr;
	}

	static FPiece* FindPieceMut(FState& S, const FString& Id)
	{
		for (FPiece& P : S.Pieces) { if (P.Id == Id) { return &P; } }
		return nullptr;
	}

	const FPiece* LeaderOf(const FState& S, int32 P)
	{
		for (const FPiece& Q : S.Pieces) { if (Q.Kind == EPieceKind::Leader && Q.Owner == P) { return &Q; } }
		return nullptr;
	}

	TArray<const FPiece*> MonstersOf(const FState& S, int32 P)
	{
		TArray<const FPiece*> Out;
		for (const FPiece& Q : S.Pieces) { if (Q.Kind == EPieceKind::Monster && Q.Owner == P) { Out.Add(&Q); } }
		return Out;
	}

	int32 TerrainMod(const FPiece& Piece, ETerrainKind T)
	{
		if (Piece.Element == EElement::None) { return 0; }
		if (ElementHome(Piece.Element) == T) { return GTerrainBonus; }
		if (ElementHome(ElementOpposed(Piece.Element)) == T) { return -GTerrainBonus; }
		return 0;
	}

	FString TerrainBonusText(ETerrainKind T)
	{
		static const EElement Elements[4] = { EElement::Wind, EElement::Water, EElement::Earth, EElement::Fire };
		static const TCHAR* SuitWords[4] = { TEXT("SPADES"), TEXT("HEARTS"), TEXT("DIAMONDS"), TEXT("CLUBS") };
		auto Word = [](EElement E) -> FString
		{
			if (GElementFromMonster != 0) { return ElementName(E).ToUpper(); }
			for (int32 s = 0; s < 4; ++s) { if (SuitElement(GSuits[s]) == E) { return SuitWords[s]; } }
			return FString();
		};
		FString Up, Down;
		for (const EElement E : Elements)
		{
			if (ElementHome(E) == T) { Up = Word(E); }
			if (ElementHome(ElementOpposed(E)) == T) { Down = Word(E); }
		}
		if (Up.IsEmpty() || Down.IsEmpty()) { return FString(); }
		return FString::Printf(TEXT("%s +%d  \u00B7  %s -%d"), *Up, GTerrainBonus, *Down, GTerrainBonus);
	}

	FString HomeTerrainHint(EElement E)
	{
		const ETerrainKind Home = ElementHome(E);
		if (E == EElement::None || Home == ETerrainKind::Normal) { return FString(); }
		return FString::Printf(TEXT("%s +%d"), *FString(TerrainName(Home)).ToUpper(), GTerrainBonus);
	}

	FString RivalTerrainHint(EElement E)
	{
		const ETerrainKind Rival = ElementHome(ElementOpposed(E));
		if (E == EElement::None || Rival == ETerrainKind::Normal) { return FString(); }
		return FString::Printf(TEXT("%s -%d"), *FString(TerrainName(Rival)).ToUpper(), GTerrainBonus);
	}

	/** A run talisman's banner (FPerks::ElementBonus): its element's monsters +ATK and +DEF. */
	static int32 BannerBonus(const FState& S, const FPiece& Piece)
	{
		if (Piece.Kind != EPieceKind::Monster || Piece.Owner < 0 || Piece.Owner > 1) { return 0; }
		return S.Players[Piece.Owner].Perks.ElementBonus[FMath::Clamp(static_cast<int32>(Piece.Element), 0, 4)];
	}

	int32 EffectiveAtkAt(const FState& S, const FPiece& Piece, int32 X, int32 Y)
	{
		return FMath::Max(0, Piece.BaseAtk + Piece.PowerUp + BannerBonus(S, Piece) + TerrainMod(Piece, TerrainAt(S, X, Y)));
	}

	int32 EffectiveAtk(const FState& S, const FPiece& Piece) { return EffectiveAtkAt(S, Piece, Piece.X, Piece.Y); }

	int32 EffectiveDef(const FState& S, const FPiece& Piece)
	{
		return FMath::Max(0, Piece.BaseDef + Piece.PowerUp + Piece.DefBonus + BannerBonus(S, Piece) + TerrainMod(Piece, TerrainAt(S, Piece.X, Piece.Y)));
	}

	bool IsHiddenFrom(const FPiece& Piece, int32 Viewer) { return Piece.bFaceDown && Piece.Owner != Viewer; }
	int32 PerceivedAtk(const FState& S, const FPiece& Piece, int32 Viewer) { return IsHiddenFrom(Piece, Viewer) ? HiddenGuessAtk : EffectiveAtk(S, Piece); }
	int32 PerceivedDef(const FState& S, const FPiece& Piece, int32 Viewer) { return IsHiddenFrom(Piece, Viewer) ? HiddenGuessDef : EffectiveDef(S, Piece); }

	TArray<const FPiece*> TrapsOf(const FState& S, int32 P)
	{
		TArray<const FPiece*> Out;
		for (const FPiece& Q : S.Pieces) { if (Q.Kind == EPieceKind::Trap && Q.Owner == P) { Out.Add(&Q); } }
		return Out;
	}

	bool CanAct(const FState& S, const FPiece& Piece)
	{
		return !S.IsOver() && Piece.Owner == S.Current && !Piece.bActed && !Piece.bSick && Piece.Bound == 0;
	}

	bool CanChangeFace(const FState& S, const FPiece& Piece)
	{
		return !S.IsOver() && Piece.Owner == S.Current && !Piece.bSick && Piece.Bound == 0;
	}

	/** How many DotR steps a unit's move may take: GFavorableSteps for a face-up monster on its home terrain, else one (manual p.33). */
	static int32 DotRWalkSteps(const FState& S, const FPiece& Piece)
	{
		const bool bFavorable = Piece.Kind == EPieceKind::Monster && !Piece.bFaceDown && TerrainMod(Piece, TerrainAt(S, Piece.X, Piece.Y)) > 0;
		return bFavorable ? FMath::Max(1, GFavorableSteps) : 1;
	}

	TArray<FSquare> LegalMoves(const FState& S, const FPiece& Piece)
	{
		TArray<FSquare> Out;
		// UX item 4 (Justin, 2026-10-26): a monster in defense holds its square until it switches back to attack, and that
		// switch uses its move. (Leaders keep their own stance flag and always move.)
		if (Piece.Kind == EPieceKind::Monster && Piece.Stance == EStance::Def) { return Out; }
		// Run v2 (GDiagonalSteps 1; Justin, Playtest 4: "You should be able to move diagnol"): each step below may go to any of the
		// 8 squares round the unit; off, up, down, left or right (StepDirs).
		const int32 (*WalkDirs)[2] = nullptr;
		const int32 NumWalkDirs = StepDirs(WalkDirs);
		// Playtest 18 (2026-11-11, Justin: "I should be able to move spell and trap cards on the field like monster cards when they
		// are face down"): a set spell or trap steps one square up, down, left or right (any of the 8 with GDiagonalSteps), into an
		// empty square, like a face-down monster; it never attacks and never steps onto a piece. (Nov 2, playtest 16: they had
		// stayed where they were set.)
		if (IsSetCard(Piece))
		{
			for (int32 d = 0; d < NumWalkDirs; ++d)
			{
				const int32 X = Piece.X + WalkDirs[d][0], Y = Piece.Y + WalkDirs[d][1];
				if (InBounds(X, Y) && TerrainAt(S, X, Y) != ETerrainKind::Wall && !PieceAt(S, X, Y)) { Out.Add({ X, Y, false }); }
			}
			return Out;
		}
		// Returns true to keep sliding ('go'), false to stop.
		// Legal moves are the UNION of the piece's movement-set patterns (Backlog A1), de-duplicated by square.
		// Patterns are generated in a fixed order (King, Pawn, Knight, Bishop, Rook, Queen) for determinism.
		auto AddUnique = [&](int32 X, int32 Y, bool bAttack)
		{
			for (const FSquare& Q : Out) { if (Q.X == X && Q.Y == Y) { return; } }
			Out.Add({ X, Y, bAttack });
		};
		auto Consider = [&](int32 X, int32 Y) -> bool
		{
			if (!InBounds(X, Y) || TerrainAt(S, X, Y) == ETerrainKind::Wall) { return false; }
			const FPiece* Occ = PieceAt(S, X, Y);
			if (!Occ) { AddUnique(X, Y, false); return true; }
			if (Occ->Owner != Piece.Owner && Piece.Kind == EPieceKind::Monster) { AddUnique(X, Y, true); }
			// Oct 30 2026 (Justin): "the captain can always move over and delete their own unit". A leader may step onto its own
			// piece, which is destroyed (Move); the path ends there.
			else if (Occ->Owner == Piece.Owner && Piece.Kind == EPieceKind::Leader) { AddUnique(X, Y, false); }
			return false;
		};
		// PROVISIONAL pawn (GPawnProvisionalChessRules): a step that may only move into an empty square, or only capture.
		auto PawnStep = [&](int32 X, int32 Y, bool bMayMove, bool bMayCapture)
		{
			if (!InBounds(X, Y) || TerrainAt(S, X, Y) == ETerrainKind::Wall) { return; }
			const FPiece* Occ = PieceAt(S, X, Y);
			if (!Occ) { if (bMayMove) { AddUnique(X, Y, false); } return; }
			if (bMayCapture && Occ->Owner != Piece.Owner && Piece.Kind == EPieceKind::Monster) { AddUnique(X, Y, true); }
		};
		auto Slide = [&](const int32 (*Dirs)[2], int32 Count)
		{
			for (int32 d = 0; d < Count; ++d)
			{
				int32 X = Piece.X + Dirs[d][0];
				int32 Y = Piece.Y + Dirs[d][1];
				int32 Steps = 1;
				// Capped slide (GSliderMaxSquares, 2 since Phase F2; 0 = unlimited).
				while (Consider(X, Y) && (GSliderMaxSquares <= 0 || Steps < GSliderMaxSquares)) { X += Dirs[d][0]; Y += Dirs[d][1]; ++Steps; }
			}
		};
		// Playtest 11 (Justin, 2026-10-28): strict Duelists of the Roses movement. Every unit, monster or leader, steps one
		// square up, down, left or right, never diagonally (manual p.31). A face-up monster on favourable terrain may take up to
		// GFavorableSteps steps (manual p.33: two, the 12 squares round it), each through an empty square. The first piece met
		// ends that path: an enemy there is the attack ("if a monster is in the way you can't attack the captain you must
		// attack that monster"), and a leader never attacks. Run v2 (GDiagonalSteps): every step goes any of the 8 ways (WalkDirs).
		if (!GChessMoveSets)
		{
			const int32 Steps = DotRWalkSteps(S, Piece);
			TArray<FIntPoint> Frontier = { FIntPoint(Piece.X, Piece.Y) };
			TSet<FIntPoint> Seen = { FIntPoint(Piece.X, Piece.Y) };
			for (int32 Step = 0; Step < Steps && Frontier.Num() > 0; ++Step)
			{
				TArray<FIntPoint> Next;
				for (const FIntPoint& F : Frontier)
				{
					for (int32 d = 0; d < NumWalkDirs; ++d)
					{
						const FIntPoint Q(F.X + WalkDirs[d][0], F.Y + WalkDirs[d][1]);
						if (Seen.Contains(Q)) { continue; }
						Seen.Add(Q);
						if (Consider(Q.X, Q.Y)) { Next.Add(Q); } // empty: the next step may go on from here
					}
				}
				Frontier = MoveTemp(Next);
			}
			return Out;
		}
		// Playtest 5 (Justin, 2026-10-23): "A card when face down always moves like a king, no matter what type the card
		// actually is." It stays hidden while it moves (see Move), so its real movement gives nothing away.
		const FMoveSet Set = (Piece.Kind == EPieceKind::Monster && Piece.bFaceDown) ? MoveSets::King : Piece.Moves;
		if (HasMove(Set, EMove::King)) { for (const auto& D : Neighbours) { Consider(Piece.X + D[0], Piece.Y + D[1]); } }
		if (HasMove(Set, EMove::Pawn))
		{
			const int32 Fwd = Piece.Owner == 0 ? 1 : -1;
			const bool bChess = GPawnProvisionalChessRules;
			PawnStep(Piece.X, Piece.Y + Fwd, true, !bChess);
			PawnStep(Piece.X - 1, Piece.Y + Fwd, !bChess, true);
			PawnStep(Piece.X + 1, Piece.Y + Fwd, !bChess, true);
		}
		if (HasMove(Set, EMove::Knight)) { for (const auto& D : KnightOffs) { Consider(Piece.X + D[0], Piece.Y + D[1]); } }
		if (HasMove(Set, EMove::Bishop)) { Slide(Diag, 4); }
		if (HasMove(Set, EMove::Rook))   { Slide(Ortho, 4); }
		if (HasMove(Set, EMove::Queen))  { Slide(Ortho, 4); Slide(Diag, 4); }
		return Out;
	}

	bool LeaderStrikeSquare(const FState& S, const FPiece& Attacker, int32 LeaderX, int32 LeaderY, FIntPoint& Out)
	{
		// Playtest 11 (Justin): "landing on the captain you go to the nearest square". The same walk as LegalMoves: steps through
		// empty squares, StepDirs' ways, at most DotRWalkSteps - 1 of them before the strike's own step.
		const int32 (*WalkDirs)[2] = nullptr;
		const int32 NumWalkDirs = StepDirs(WalkDirs);
		auto Beside = [&](int32 X, int32 Y)
		{
			for (int32 d = 0; d < NumWalkDirs; ++d) { if (X + WalkDirs[d][0] == LeaderX && Y + WalkDirs[d][1] == LeaderY) { return true; } }
			return false;
		};
		const FIntPoint Start(Attacker.X, Attacker.Y);
		if (Beside(Start.X, Start.Y)) { Out = Start; return true; } // from beside the leader it stays put
		const int32 Steps = DotRWalkSteps(S, Attacker);
		TArray<FIntPoint> Frontier = { Start };
		TSet<FIntPoint> Seen = { Start };
		for (int32 Step = 1; Step < Steps && Frontier.Num() > 0; ++Step)
		{
			TArray<FIntPoint> Next;
			bool bFound = false;
			int32 BestAtk = MIN_int32;
			for (const FIntPoint& F : Frontier)
			{
				for (int32 d = 0; d < NumWalkDirs; ++d)
				{
					const FIntPoint Q(F.X + WalkDirs[d][0], F.Y + WalkDirs[d][1]);
					if (Seen.Contains(Q) || !InBounds(Q.X, Q.Y) || TerrainAt(S, Q.X, Q.Y) == ETerrainKind::Wall || PieceAt(S, Q.X, Q.Y)) { continue; }
					Seen.Add(Q);
					Next.Add(Q);
					if (!Beside(Q.X, Q.Y)) { continue; }
					const int32 Atk = EffectiveAtkAt(S, Attacker, Q.X, Q.Y); // it strikes with this square's terrain (playtest 10)
					if (!bFound || Atk > BestAtk) { Out = Q; BestAtk = Atk; bFound = true; }
				}
			}
			if (bFound) { return true; } // the nearest squares beside the leader first; the hardest hit of them
			Frontier = MoveTemp(Next);
		}
		return false;
	}

	TArray<FSquare> SummonSquares(const FState& S, int32 P)
	{
		TArray<FSquare> Out;
		const FPiece* L = LeaderOf(S, P);
		if (!L) { return Out; }
		for (const auto& D : Neighbours)
		{
			const int32 X = L->X + D[0];
			const int32 Y = L->Y + D[1];
			if (InBounds(X, Y) && TerrainAt(S, X, Y) != ETerrainKind::Wall && !PieceAt(S, X, Y)) { Out.Add({ X, Y, false }); }
		}
		return Out;
	}

	bool IsCheckmated(const FState& S, int32 P)
	{
		// Oct 30 2026 (Justin): "if a player or enemy surrounds themselves with their own units they don't lose" (DotR, M p.24: the
		// winner's units hold every square round the leader; the research notes: "surrounded by enemies / LABYRINTH"). Every
		// square round the leader that is on the board and off Labyrinth holds a rival piece. Its own units never wall it in: it
		// may step onto one, which is destroyed (LegalMoves, Move).
		const FPiece* L = LeaderOf(S, P);
		if (!L) { return true; }
		for (const auto& D : Neighbours)
		{
			const int32 X = L->X + D[0];
			const int32 Y = L->Y + D[1];
			if (!InBounds(X, Y) || TerrainAt(S, X, Y) == ETerrainKind::Wall) { continue; }
			const FPiece* Q = PieceAt(S, X, Y);
			if (!Q || Q->Owner == P) { return false; }
		}
		return true;
	}
	bool CanPlayCard(const FState& S) { return !S.IsOver() && !S.Players[S.Current].bCardPlayed; }
	bool IsFreePlay(const FCard& Card) { return GSpellsFree != 0 && IsRoyal(Card); }

	const FPiece* StrongestEnemyMonster(const FState& S, int32 P)
	{
		TArray<const FPiece*> M = MonstersOf(S, Other(P));
		M.StableSort([&S, P](const FPiece& A, const FPiece& B)
		{
			const int32 Da = PerceivedAtk(S, A, P), Db = PerceivedAtk(S, B, P); // F4: by what P can see
			if (Da != Db) { return Db < Da; }
			return A.Id.Compare(B.Id, ESearchCase::CaseSensitive) < 0;
		});
		return M.Num() ? M[0] : nullptr;
	}

	static bool SummonSquareOk(const FState& S, int32 P, int32 X, int32 Y)
	{
		for (const FSquare& Q : SummonSquares(S, P)) { if (Q.X == X && Q.Y == Y) { return true; } }
		return false;
	}

	static bool TakeFromHand(const FPlayer& Pl, const TArray<FString>& Ids, TArray<FCard>& Out)
	{
		Out.Reset();
		for (const FString& Id : Ids)
		{
			const FCard* Found = Pl.Hand.FindByPredicate([&Id](const FCard& C) { return C.Id == Id; });
			if (!Found || Out.Contains(*Found)) { return false; }
			Out.Add(*Found);
		}
		return true;
	}

	static FString WhoName(int32 P) { return P == 0 ? TEXT("You") : TEXT("Rival"); }

	static void PushLog(FState& S, const FString& Line)
	{
		S.Log.Add(Line);
		if (S.Log.Num() > 60) { S.Log.RemoveAt(0); }
	}

	static void KillPiece(FState& S, const FString& Id)
	{
		const int32 Idx = S.Pieces.IndexOfByPredicate([&Id](const FPiece& P) { return P.Id == Id; });
		if (Idx == INDEX_NONE) { return; }
		const FPiece Dead = S.Pieces[Idx];
		S.Pieces.RemoveAt(Idx);
		if (Dead.bHasCard) { S.Players[Dead.Owner].Grave.Add(Dead.Card); }
	}

	FString WinReasonName(EWinReason R)
	{
		switch (R)
		{
		case EWinReason::LP:        return TEXT("lp");
		case EWinReason::DeckOut:   return TEXT("deckout");
		case EWinReason::Checkmate: return TEXT("checkmate");
		case EWinReason::TurnLimit: return TEXT("turnLimit");
		case EWinReason::Forfeit:   return TEXT("forfeit");
		default:                    return TEXT("none");
		}
	}

	static void SetWinner(FState& S, TArray<FEvent>& Events, int32 Winner, EWinReason Reason)
	{
		if (S.IsOver()) { return; }
		S.Winner = Winner;
		S.WinReason = Reason;
		FEvent E;
		E.Kind = EEventKind::GameOver;
		E.Player = Winner;
		E.Reason = Reason;
		Events.Add(E);
		const TCHAR* Text = Winner == Draw ? TEXT("Draw.") : Winner == 0 ? TEXT("You win!") : TEXT("Rival wins.");
		const TCHAR* Why = Reason == EWinReason::LP ? TEXT("chips") : Reason == EWinReason::DeckOut ? TEXT("deck out")
			: Reason == EWinReason::Checkmate ? TEXT("leader checkmated") : Reason == EWinReason::Forfeit ? TEXT("forfeit") : TEXT("turn limit");
		S.Log.Add(FString::Printf(TEXT("%s (%s)"), Text, Why));
	}

	static void CheckLp(FState& S, TArray<FEvent>& Events)
	{
		for (int32 P = 0; P < 2; ++P)
		{
			// A run talisman (Lucky Thread): once a duel, the hit that would end you leaves you on 1 chip.
			FPlayer& Pl = S.Players[P];
			if (Pl.LP <= 0 && Pl.Perks.bLastStand)
			{
				Pl.Perks.bLastStand = false;
				Pl.LP = 1;
				PushLog(S, FString::Printf(TEXT("%s Lucky Thread holds: 1 chip left."), P == 0 ? TEXT("Your") : TEXT("The rival's")));
			}
		}
		const int32 A = S.Players[0].LP, B = S.Players[1].LP;
		if (A <= 0 && B <= 0) { SetWinner(S, Events, Draw, EWinReason::LP); }
		else if (A <= 0) { SetWinner(S, Events, 1, EWinReason::LP); }
		else if (B <= 0) { SetWinner(S, Events, 0, EWinReason::LP); }
	}

	static void StartTurn(FState& S, TArray<FEvent>& Events)
	{
		const int32 Me = S.Current;
		FPlayer& Pl = S.Players[Me];
		Pl.bCardPlayed = false;
		Pl.SpellsPlayed = 0;
		for (FPiece& P : S.Pieces)
		{
			if (P.Owner == Me) { P.bActed = false; P.bSick = false; P.bDefSwitched = false; }
		}
		// GDrawPerTurn 0: draw back up to GHandSize each turn (Balatro-sized 7-card hand); reshuffle grave if deck empties.
		const int32 TargetHand = FMath::Clamp(GHandSize, 3, 10);
		const int32 Need = GDrawPerTurn > 0 ? FMath::Min(GDrawPerTurn, GHandMax - Pl.Hand.Num()) : TargetHand - Pl.Hand.Num();
		if (Need > 0)
		{
			if (Pl.Deck.Num() == 0 && Pl.Grave.Num() == 0) { SetWinner(S, Events, Other(Me), EWinReason::DeckOut); return; }
			DrawCards(S, Me, Need);
			ApplyPlayerDrawAssist(S, Me);
		}
		FEvent E;
		E.Kind = EEventKind::Turn;
		E.Player = Me;
		Events.Add(E);
		PushLog(S, FString::Printf(TEXT("- Turn %d: %s move."), S.Turn, Me == 0 ? TEXT("your") : TEXT("rival")));
		if (IsCheckmated(S, Me)) { SetWinner(S, Events, Other(Me), EWinReason::Checkmate); }
	}

	static void DoEndTurn(FState& S, TArray<FEvent>& Events)
	{
		const int32 Me = S.Current;
		S.Players[Me].TurnsTaken += 1;
		for (FPiece& P : S.Pieces)
		{
			if (P.Owner == Me && P.Bound > 0) { P.Bound -= 1; } // spellbind counts the owner's turns
		}
		if (S.Players[0].TurnsTaken >= GTurnLimit && S.Players[1].TurnsTaken >= GTurnLimit)
		{
			const int32 A = S.Players[0].LP, B = S.Players[1].LP;
			SetWinner(S, Events, A == B ? Draw : (A > B ? 0 : 1), EWinReason::TurnLimit);
			return;
		}
		S.Current = Other(Me);
		S.Turn += 1;
		StartTurn(S, Events);
	}

	static FString CanActError(const FPiece& P)
	{
		return P.Bound ? TEXT("Spellbound.") : TEXT("Already moved this turn.");
	}

	// UX item 4 (Justin, 2026-10-26): a card comes into play face-up in attack, face-down in attack, or face-down in defense
	// ("The card must be played in face up attack and switch to defense which uses a move").
	static FString FaceUpDefError()
	{
		return TEXT("Face-up cards come into play in attack: switch to defense on the board (that uses its move).");
	}
	// Run v2 (GAllowFaceDown 0; Justin, Playtest 3: "ban placing cards face down for now"): face-up only, a K still sets face-down.
	static FString FaceDownOffError()
	{
		return TEXT("Cards come into play face-up for now: switch to defense on the board (that uses its move).");
	}
	// The turn's one play is spent. Run v2 (GSpellsFree 1): only a monster play is one a turn (both say "already played").
	static FString PlayedError()
	{
		return GSpellsFree ? TEXT("One monster a turn: you already played yours.") : TEXT("You already played a card this turn.");
	}
	/** Run v2 (GSpellsFree, Justin's Playtest 4 note: "as many spells as I want per turn but only one monster"): a spell, a set spell
	 *  or a trap from the hand. Off (today) it is the turn's one card play: refused once that's spent, and it spends it. On, it is
	 *  free: never refused for it, and the turn's play is left for the monster. Either way it counts in SpellsPlayed. */
	static bool SpellPlayRefused(const FPlayer& Pl) { return !GSpellsFree && Pl.bCardPlayed; }
	static void SpendSpellPlay(FPlayer& Pl)
	{
		++Pl.SpellsPlayed;
		if (!GSpellsFree) { Pl.bCardPlayed = true; }
	}

	// Field fusion (Justin, 2026-10-21, after DotR): a card or a fusion played onto one of your own monsters
	// next to your leader fuses into it. The host's cards plus the new cards must make one fusion hand
	// (Pair or better, every card counts, at most 5), so fusions chain. The field count does not grow. A fusion
	// that makes no hand fails like DotR's: see ApplyFailedFusion.
	static const FPiece* FieldFusionHost(const FState& S, int32 Me, int32 X, int32 Y)
	{
		const FPiece* L = LeaderOf(S, Me);
		const FPiece* H = PieceAt(S, X, Y);
		if (!L || !H || H->Owner != Me || H->Kind != EPieceKind::Monster) { return nullptr; }
		if (FMath::Max(FMath::Abs(H->X - L->X), FMath::Abs(H->Y - L->Y)) != 1) { return nullptr; }
		return H;
	}

	static TArray<FCard> PieceCards(const FPiece& P)
	{
		if (P.bFusion) { return P.FusionCards; }
		TArray<FCard> Out;
		if (P.bHasCard) { Out.Add(P.Card); }
		return Out;
	}

	/** A fusion that makes no hand fails, and the FIRST card in the fusion order is played on that square as if played
	 *  alone; the other new cards go to the grave. (DotR kept the last, as we did from 2026-10-21; Justin, playtest 26,
	 *  2026-11-20: "keep the strongest card or ideally the first card you played in the fusion tray, the rest get deleted",
	 *  so a hand that can't play burns its weak cards behind its best one and draws back to full.)
	 *  A number replaces the monster it was played onto (or lands on the empty square); a K sets there as a trap; a J
	 *  powers up the monster it was played onto; a Q or A is cast. Empty on success (S and Events updated). */
	static FString ApplyFailedFusion(FState& S, int32 Me, const FString HostId, const TArray<FCard>& NewCards, const FAction& Action, TArray<FEvent>& Events)
	{
		if (NewCards.Num() == 0) { return TEXT("Pick cards from your hand."); }
		const FCard Kept = NewCards[0];
		FState T = S;
		FPlayer& Tp = T.Players[Me];
		TArray<FString> Labels;
		for (int32 i = 0; i < NewCards.Num(); ++i)
		{
			const FCard& C = NewCards[i];
			Labels.Add(CardLabel(C));
			if (i == 0) { continue; }
			Tp.Hand.RemoveAll([&C](const FCard& H) { return H.Id == C.Id; });
			Tp.Grave.Add(C);
		}
		const FPiece* HostPtr = HostId.IsEmpty() ? nullptr : FindPiece(T, HostId);
		const FString HostName = HostPtr ? (HostPtr->bFaceDown ? FString(TEXT("a face-down monster")) : HostPtr->Name) : FString();
		FAction Play;
		if (IsNumber(Kept) || IsTrapCard(Kept))
		{
			if (HostPtr)
			{
				const FPiece Host = *HostPtr;
				T.Pieces.RemoveAll([&HostId](const FPiece& Q) { return Q.Id == HostId; });
				if (!Host.bFusion && Host.bHasCard) { Tp.Grave.Add(Host.Card); } // a fusion's cards are already in the grave
			}
			Play = IsTrapCard(Kept) ? FAction::SetTrap(Kept.Id, Action.X, Action.Y)
				: FAction::Summon(Kept.Id, Action.X, Action.Y, Action.bFaceDown, Action.Stance);
		}
		else if (Action.bFaceDown && !HostPtr)
		{
			Play = FAction::SetSpell(Kept.Id, Action.X, Action.Y); // face-down play onto an empty square: the spell is set there
		}
		else if (Kept.Rank == 11)
		{
			Play = FAction::Spell(Kept.Id, HostId); // J: a power-up for the monster it was played onto
		}
		else
		{
			Play = FAction::Spell(Kept.Id); // Q / A: cast
		}
		PushLog(T, FString::Printf(TEXT("%s fusion failed (%s%s%s): %s is played."), Me == 0 ? TEXT("Your") : TEXT("Rival's"),
			*FString::Join(Labels, TEXT(" ")), HostName.IsEmpty() ? TEXT("") : TEXT(" onto "), *HostName, *CardLabel(Kept)));
		FResult R = ApplyAction(T, Play);
		if (!R.Ok()) { return R.Error; }
		bool bMarked = false;
		for (FEvent& E : R.Events)
		{
			if (!bMarked && (E.Kind == EEventKind::Summon || E.Kind == EEventKind::Spell)) { E.bFusionFailed = true; bMarked = true; }
		}
		S = R.State;
		Events.Append(R.Events);
		return FString();
	}

	/** Balatro x DotR: face-up poker fusions unleash a signature elemental terrain & momentum burst on summon. */
	static void ApplyFusionBurst(FState& S, int32 Me, const FPiece& P, FEvent& FusionEvent, TArray<FEvent>& Events)
	{
		if (P.bFaceDown) { return; }
		// Run v2 Q4 (Justin, 2026-11-25): only a Straight and up fires a burst (GBurstFromHand). The fusion still lands.
		if (!BurstFires(P.FusionHand)) { Events.Add(FusionEvent); return; }
		const int32 Foe = Other(Me);
		int32 BurstDmg = 0;
		switch (P.FusionHand)
		{
		case EHand::Pair:
			if (TerrainAt(S, P.X, P.Y) == ETerrainKind::Normal) { ShiftTerrain(S, P.X, P.Y, ETerrainKind::Mountain); }
			break;
		case EHand::TwoPair:
			ShiftTerrainCross(S, P.X, P.Y, ETerrainKind::Wasteland);
			break;
		case EHand::Three:
		{
			ShiftTerrainCross(S, P.X, P.Y, ETerrainKind::Wasteland);
			TArray<FString> DeadTraps;
			for (const FPiece& Q : S.Pieces)
			{
				if (Q.Owner == Foe && Q.Kind == EPieceKind::Trap && FMath::Abs(Q.X - P.X) <= 1 && FMath::Abs(Q.Y - P.Y) <= 1) { DeadTraps.Add(Q.Id); }
			}
			for (const FString& Id : DeadTraps) { KillPiece(S, Id); }
			BurstDmg = 5;
			break;
		}
		case EHand::Straight:
			ShiftTerrainCross(S, P.X, P.Y, ETerrainKind::Mountain);
			BurstDmg = 8;
			break;
		case EHand::Flush:
			ShiftTerrainZone(S, P.X, P.Y, ETerrainKind::Sea);
			DrawCards(S, Me, 1);
			break;
		case EHand::FullHouse:
			ShiftTerrainZone(S, P.X, P.Y, ETerrainKind::Volcano);
			for (FPiece& Q : S.Pieces)
			{
				if (Q.Owner == Me && Q.Kind == EPieceKind::Monster && Q.Id != P.Id) { Q.PowerUp += 5; }
			}
			break;
		case EHand::Four:
		case EHand::StraightFlush:
		case EHand::RoyalFlush:
		{
			const ETerrainKind K = P.Element != EElement::None ? ElementHome(P.Element) : ETerrainKind::Volcano;
			ShiftTerrainZone(S, P.X, P.Y, K);
			BurstDmg = 12;
			break;
		}
		default:
			break;
		}
		if (!GBurstChips) { BurstDmg = 0; } // run v2 Q4: a burst changes the tiles and takes no chips
		if (BurstDmg > 0)
		{
			S.Players[Foe].LP = FMath::Max(0, S.Players[Foe].LP - BurstDmg);
			FusionEvent.Damage[Foe] += BurstDmg;
		}
		FusionEvent.Text = FusionBurstText(P.FusionHand);
		Events.Add(FusionEvent);
		if (BurstDmg > 0) { CheckLp(S, Events); }
	}

	/** Empty on success (S and Events updated); else the error and S must be discarded. */
	static FString ApplyFieldFusion(FState& S, int32 Me, const FString HostId, const TArray<FCard>& NewCards, const FAction& Action, TArray<FEvent>& Events)
	{
		FPlayer& Pl = S.Players[Me];
		const FPiece* HostPtr = FindPiece(S, HostId);
		if (!HostPtr) { return TEXT("Nothing to fuse into."); }
		const FPiece Host = *HostPtr;
		TArray<FCard> All = PieceCards(Host);
		const bool bHasCards = All.Num() > 0;
		All.Append(NewCards);
		FFusionResult Fr;
		if (!bHasCards || All.Num() > 5 || !FusionResult(All, Fr))
		{
			return ApplyFailedFusion(S, Me, HostId, NewCards, Action, Events); // no hand -> the first card is played (playtest 26)
		}
		FPiece P;
		P.Id = FString::Printf(TEXT("M%d"), S.NextId++);
		P.Owner = Me;
		P.Kind = EPieceKind::Monster;
		P.Name = Fr.Name;
		P.X = Host.X;
		P.Y = Host.Y;
		P.BaseAtk = Fr.Atk;
		P.BaseDef = Fr.Def;
		P.Moves = Fr.Moves;
		P.Element = Fr.Element;
		P.Stance = Action.Stance;
		P.bFaceDown = Action.bFaceDown;
		P.bActed = Host.bActed; // the host's move this turn carries over: a fusion is not a fresh piece to move twice
		P.bDefSwitched = Host.bDefSwitched;
		P.bFusion = true;
		P.FusionHand = Fr.Hand;
		P.FusionCards = All;
		S.Pieces.RemoveAll([&HostId](const FPiece& Q) { return Q.Id == HostId; });
		S.Pieces.Add(P);
		Pl.Hand.RemoveAll([&NewCards](const FCard& H) { return NewCards.Contains(H); });
		if (!Host.bFusion && Host.bHasCard) { Pl.Grave.Add(Host.Card); } // a fusion's cards went to the grave when it fused
		Pl.Grave.Append(NewCards);
		Pl.bCardPlayed = true;
		FEvent E;
		E.Kind = EEventKind::Fusion;
		E.PieceId = P.Id;
		E.OtherId = HostId;
		E.Hand = Fr.Hand;
		if (P.bFaceDown) { Events.Add(E); }
		else { ApplyFusionBurst(S, Me, P, E, Events); }
		TArray<FString> Labels;
		for (const FCard& C : All) { Labels.Add(CardLabel(C)); }
		const FString HostName = Host.bFaceDown ? FString(TEXT("a face-down monster")) : Host.Name;
		PushLog(S, FString::Printf(TEXT("%s fused %s onto %s: %s -> %s (%d ATK)."), *WhoName(Me), *FString::Join(Labels, TEXT(" ")), *HostName,
			*HandName(Fr.Hand), *Fr.Name, Fr.Atk));
		return FString();
	}

	/** A J/Q/A's effect (cast from the hand, or a set spell flipped). Playtest 4 (Justin, 2026-10-23): "If conditions for a
	 *  spell are not met but you still activate it, nothing should happen" -- bNoEffect, and the card is still spent.
	 *  Returns an error only for a bad request (a J aimed at something that isn't your monster, or none picked). */
	static FString ResolveSpellEffect(FState& S, int32 Me, const FCard& Card, const FString& TargetId, FString& Text, int32& FoeDamage, bool& bNoEffect)
	{
		FPlayer& Pl = S.Players[Me];
		const int32 Foe_ = Other(Me);
		Text.Reset();
		FoeDamage = 0;
		bNoEffect = false;
		auto Heal = [&](int32 Amount) { const int32 Before = Pl.LP; Pl.LP = FMath::Max(Before, FMath::Min(Pl.MaxLP, Pl.LP + Amount)); return Pl.LP - Before; };
		if (Card.Rank == 11)
		{
			// J Elemental Surge: +6 ATK/DEF (+9 if element matches) AND shifts target + orthogonal cross into suit's terrain!
			if (TargetId.IsEmpty())
			{
				if (MonstersOf(S, Me).Num() > 0) { return TEXT("Pick one of your monsters for the power-up."); }
				bNoEffect = true; // playtest 4: activated with no monster to power up -- nothing happens
				Text = TEXT("no monster to power up: no effect");
				return FString();
			}
			FPiece* T = FindPieceMut(S, TargetId);
			if (!T || T->Owner != Me || T->Kind != EPieceKind::Monster) { return TEXT("A power-up needs one of your monsters as the target."); }
			const EElement El = SuitElement(Card.Suit);
			const ETerrainKind Home = ElementHome(El);
			const int32 Bonus = PowerUpBonus(T->Element == El);
			T->PowerUp += Bonus;
			const int32 Shifted = ShiftTerrainCross(S, T->X, T->Y, Home);
			Text = FString::Printf(TEXT("%s +%d ATK/DEF, %s shift (%d)"), T->bFaceDown ? TEXT("a face-down monster") : *T->Name, Bonus, TerrainName(Home), Shifted);
		}
		else if (Card.Rank == 12)
		{
			// Q Field Cataclysm: reshapes the 3x3 central battleground (3,3) into suit's terrain + big momentum payoff!
			const ETerrainKind Home = ElementHome(SuitElement(Card.Suit));
			const int32 Shifted = ShiftTerrainZone(S, Board / 2, Board / 2, Home);
			if (Card.Suit == ESuit::S)
			{
				int32 Rev = 0;
				for (FPiece& Q : S.Pieces) { if (Q.Owner == Foe_ && Q.Kind == EPieceKind::Monster && Q.bFaceDown) { Q.bFaceDown = false; ++Rev; } }
				const int32 Drew = DrawCards(S, Me, 1);
				Text = FString::Printf(TEXT("Mountain surge (%d), revealed %d, drew %d"), Shifted, Rev, Drew);
			}
			else if (Card.Suit == ESuit::H)
			{
				const int32 Healed = Heal(RoyalNumber(GHealTonic));
				int32 N = 0;
				for (FPiece& Q : S.Pieces) { if (Q.Owner == Me && Q.Kind == EPieceKind::Monster) { Q.PowerUp += RoyalNumber(QHeartBuff); ++N; } }
				Text = FString::Printf(TEXT("Sea surge (%d), +%s, %d allies +%d ATK/DEF"), Shifted, *ChipsText(Healed, false), N, RoyalNumber(QHeartBuff));
			}
			else if (Card.Suit == ESuit::D)
			{
				int32 N = 0;
				for (FPiece& Q : S.Pieces) { if (Q.Owner == Me && Q.Kind == EPieceKind::Monster) { Q.PowerUp += RoyalNumber(QDiamondBuff); ++N; } }
				TArray<FString> DeadTraps;
				for (const FPiece& Q : S.Pieces)
				{
					if (Q.Owner == Foe_ && Q.Kind == EPieceKind::Trap && FMath::Abs(Q.X - Board / 2) <= 1 && FMath::Abs(Q.Y - Board / 2) <= 1) { DeadTraps.Add(Q.Id); }
				}
				for (const FString& Id : DeadTraps) { KillPiece(S, Id); }
				Text = FString::Printf(TEXT("Wasteland surge (%d), %d allies +%d, cleared %d traps"), Shifted, N, RoyalNumber(QDiamondBuff), DeadTraps.Num());
			}
			else
			{
				int32 Freed = 0;
				FPiece* BestActed = nullptr;
				for (FPiece& Q : S.Pieces)
				{
					if (Q.Owner != Me || Q.Kind != EPieceKind::Monster) { continue; }
					if (Q.Bound > 0) { Q.Bound = 0; ++Freed; }
					if (Q.bActed && (!BestActed || EffectiveAtk(S, Q) > EffectiveAtk(S, *BestActed))) { BestActed = &Q; }
				}
				FoeDamage = VolcanoChips();
				if (BestActed)
				{
					BestActed->bActed = false;
					BestActed->bDefSwitched = false;
					Text = FString::Printf(TEXT("Volcano surge (%d), %s ready again, deals %d"), Shifted, *BestActed->Name, FoeDamage);
				}
				else
				{
					int32 N = 0;
					for (FPiece& Q : S.Pieces) { if (Q.Owner == Me && Q.Kind == EPieceKind::Monster) { Q.PowerUp += RoyalNumber(QClubBuff); ++N; } }
					Text = FString::Printf(TEXT("Volcano surge (%d), %d allies +%d, deals %d"), Shifted, N, RoyalNumber(QClubBuff), FoeDamage);
				}
			}
		}
		else if (Card.Suit == ESuit::S)
		{
			// A-spade Gale Strike: 12 direct chip damage + all friendly monsters +4 ATK/DEF!
			FoeDamage = StrikeChips();
			int32 N = 0;
			for (FPiece& Q : S.Pieces) { if (Q.Owner == Me && Q.Kind == EPieceKind::Monster) { Q.PowerUp += RoyalNumber(GStrikeBuff); ++N; } }
			Text = N > 0 ? FString::Printf(TEXT("deals %d damage, %d allies +%d ATK"), FoeDamage, N, RoyalNumber(GStrikeBuff))
				: FString::Printf(TEXT("deals %d damage"), FoeDamage);
		}
		else if (Card.Suit == ESuit::H)
		{
			// A-heart Maelstrom: strongest foe -6 ATK/DEF, bound 1 turn, Sea cross!
			const FPiece* Strong = StrongestEnemyMonster(S, Me);
			if (!Strong) { bNoEffect = true; Text = TEXT("no enemy monster: no effect"); return FString(); }
			FPiece* T = FindPieceMut(S, Strong->Id);
			T->PowerUp -= RoyalNumber(GMaelstromDrain);
			T->Bound = FMath::Max(T->Bound, 1);
			ShiftTerrainCross(S, T->X, T->Y, ETerrainKind::Sea);
			Text = FString::Printf(TEXT("%s -%d ATK/DEF, bound 1 turn, Sea cross"), T->bFaceDown ? TEXT("a face-down monster") : *T->Name, RoyalNumber(GMaelstromDrain));
		}
		else if (Card.Suit == ESuit::D)
		{
			// A-diamond Rupture: destroy the STRONGEST enemy monster & turn its square to Wasteland!
			const FPiece* Strong = nullptr;
			for (const FPiece* M : MonstersOf(S, Foe_))
			{
				if (!Strong || EffectiveAtk(S, *M) > EffectiveAtk(S, *Strong)) { Strong = M; }
			}
			if (!Strong) { bNoEffect = true; Text = TEXT("no enemy monster: no effect"); return FString(); }
			const int32 Tx = Strong->X, Ty = Strong->Y;
			Text = FString::Printf(TEXT("%s destroyed, Wasteland tile"), *Strong->Name);
			KillPiece(S, Strong->Id);
			ShiftTerrain(S, Tx, Ty, ETerrainKind::Wasteland);
		}
		else
		{
			// A-club Inferno Nova: 5 damage per enemy (min 8), all foes -4 ATK/DEF & ignite their tiles to Volcano!
			const int32 N = MonstersOf(S, Foe_).Num();
			if (N == 0) { bNoEffect = true; Text = TEXT("no enemy monster: no effect"); return FString(); }
			FoeDamage = RainChips(N);
			for (FPiece& Q : S.Pieces)
			{
				if (Q.Owner == Foe_ && Q.Kind == EPieceKind::Monster)
				{
					Q.PowerUp -= RoyalNumber(GRainDebuff);
					ShiftTerrain(S, Q.X, Q.Y, ETerrainKind::Volcano);
				}
			}
			Text = FString::Printf(TEXT("deals %d damage, %d foes -%d & Volcano"), FoeDamage, N, RoyalNumber(GRainDebuff));
		}
		return FString();
	}

	// Oct 24 2026: a number monster's FLIP effect (EMonsterEffect), from the copy taken when it turned face-up (it may
	// have died in that battle since). Deterministic: no choices, so the AI and replays need nothing new.
	static void ResolveFlipEffect(FState& S, const FPiece& Was, TArray<FEvent>& Events)
	{
		if (S.IsOver() || Was.Kind != EPieceKind::Monster || !Was.bHasCard || Was.bFusion) { return; }
		const EMonsterEffect Fx = MonsterEffect(Was.Card);
		if (Fx == EMonsterEffect::None) { return; }
		const int32 Me = Was.Owner, Foe = Other(Me);
		FPiece* Self = FindPieceMut(S, Was.Id);
		const int32 Cx = Self ? Self->X : Was.X, Cy = Self ? Self->Y : Was.Y;
		FEvent E;
		E.Kind = EEventKind::Effect;
		E.PieceId = Was.Id;
		E.Card = Was.Card;
		E.Player = Me;
		FString What;
		switch (Fx)
		{
		case EMonsterEffect::Sting:
		{
			int32 N = 0;
			for (FPiece& Q : S.Pieces)
			{
				if (Q.Owner == Foe && Q.Kind == EPieceKind::Monster && FMath::Max(FMath::Abs(Q.X - Cx), FMath::Abs(Q.Y - Cy)) == 1) { Q.PowerUp -= GFlipSting; ++N; }
			}
			E.bNoEffect = N == 0;
			What = N > 0 ? FString::Printf(TEXT("%d enemy monster%s -%d ATK/DEF"), N, N == 1 ? TEXT("") : TEXT("s"), GFlipSting) : FString(TEXT("no enemy next to it"));
			break;
		}
		case EMonsterEffect::Burn:
			S.Players[Foe].LP = FMath::Max(0, S.Players[Foe].LP - GFlipBurn);
			E.Damage[Foe] = GFlipBurn;
			What = FString::Printf(TEXT("%d damage to %s"), GFlipBurn, Foe == 0 ? TEXT("you") : TEXT("the rival"));
			break;
		case EMonsterEffect::Reveal:
		{
			int32 N = 0;
			for (FPiece& Q : S.Pieces) { if (Q.Owner == Foe && Q.Kind == EPieceKind::Monster && Q.bFaceDown) { Q.bFaceDown = false; ++N; } }
			E.bNoEffect = N == 0;
			What = N > 0 ? FString::Printf(TEXT("%d face-down monster%s revealed"), N, N == 1 ? TEXT("") : TEXT("s")) : FString(TEXT("nothing hidden"));
			break;
		}
		case EMonsterEffect::Stun:
		{
			// The strongest as its owner's rival sees it (a face-down monster counts as the usual guess).
			FPiece* Best = nullptr;
			for (FPiece& Q : S.Pieces)
			{
				if (Q.Owner != Foe || Q.Kind != EPieceKind::Monster) { continue; }
				if (!Best || PerceivedAtk(S, Q, Me) > PerceivedAtk(S, *Best, Me)) { Best = &Q; }
			}
			if (Best)
			{
				Best->Bound = FMath::Max(Best->Bound, Best->Owner == S.Current ? 2 : 1); // counts its owner's turns
				E.OtherId = Best->Id;
				What = FString::Printf(TEXT("%s stunned for 1 turn"), Best->bFaceDown ? TEXT("a face-down monster") : *Best->Name);
			}
			else
			{
				E.bNoEffect = true;
				What = TEXT("no enemy monster");
			}
			break;
		}
		case EMonsterEffect::Heal:
			S.Players[Me].LP += GFlipHeal;
			What = FString::Printf(TEXT("+%d chips"), GFlipHeal);
			break;
		case EMonsterEffect::Harden:
			if (Self) { Self->PowerUp += GFlipHarden; What = FString::Printf(TEXT("+%d ATK/DEF"), GFlipHarden); }
			else { E.bNoEffect = true; What = TEXT("it was destroyed"); }
			break;
		case EMonsterEffect::Rally:
		{
			int32 N = 0;
			for (FPiece& Q : S.Pieces) { if (Q.Owner == Me && Q.Kind == EPieceKind::Monster && Q.Id != Was.Id) { Q.PowerUp += GFlipRally; ++N; } }
			E.bNoEffect = N == 0;
			What = N > 0 ? FString::Printf(TEXT("%d monster%s +%d ATK/DEF"), N, N == 1 ? TEXT("") : TEXT("s"), GFlipRally) : FString(TEXT("no other monster"));
			break;
		}
		case EMonsterEffect::Draw:
		{
			if (DrawCards(S, Me, 1) > 0) { What = TEXT("drew 1 card"); }
			else { E.bNoEffect = true; What = TEXT("the deck is empty"); }
			break;
		}
		default:
			return;
		}
		E.Text = FString::Printf(TEXT("%s: %s"), *Was.Name, *What);
		Events.Add(E);
		PushLog(S, FString::Printf(TEXT("FLIP! %s."), *E.Text));
		CheckLp(S, Events);
	}

	FResult ApplyAction(const FState& Prev, const FAction& Action)
	{
		FResult R;
		auto Fail = [&](const FString& Error) -> FResult
		{
			FResult F;
			F.State = Prev;
			F.Error = Error;
			return F;
		};
		if (Prev.IsOver()) { return Fail(TEXT("The duel is over.")); }
		R.State = Prev;
		FState& S = R.State;
		TArray<FEvent>& Events = R.Events;
		const int32 Me = S.Current;
		FPlayer& Pl = S.Players[Me];
		const FString Who = WhoName(Me);
		TArray<FPiece> Flips; // monsters this action turned face-up: their FLIP effects resolve after it (Oct 24)

		switch (Action.Type)
		{
		case EActionType::Summon:
		{
			// A monster play: one a turn, with or without Run v2's GSpellsFree.
			if (Pl.bCardPlayed) { return Fail(PlayedError()); }
			if (!GAllowFaceDown && Action.bFaceDown) { return Fail(FaceDownOffError()); }
			if (!Action.bFaceDown && Action.Stance == EStance::Def) { return Fail(FaceUpDefError()); }
			TArray<FCard> Taken;
			if (!TakeFromHand(Pl, { Action.CardId }, Taken)) { return Fail(TEXT("That card is not in your hand.")); }
			if (const FPiece* Host = FieldFusionHost(S, Me, Action.X, Action.Y))
			{
				const FString Err = ApplyFieldFusion(S, Me, Host->Id, Taken, Action, Events);
				if (!Err.IsEmpty()) { return Fail(Err); }
				// Run v2 (GSpellsFree): played into your monster it's a fusion, the turn's monster, even when it fails and its card
				// is cast (that spell spent nothing). Off, whatever it played has spent the turn's play already.
				Pl.bCardPlayed = true;
				break;
			}
			const FCard Card = Taken[0];
			if (!IsNumber(Card)) { return Fail(TEXT("Only 2-10 can be summoned. Royals are spells.")); }
			if (MonstersOf(S, Me).Num() >= FieldLimit) { return Fail(TEXT("You already have 5 monsters.")); }
			if (!SummonSquareOk(S, Me, Action.X, Action.Y)) { return Fail(TEXT("Summon next to your leader on an empty square.")); }
			FPiece P;
			P.Id = FString::Printf(TEXT("M%d"), S.NextId++);
			P.Owner = Me;
			P.Kind = EPieceKind::Monster;
			P.Name = MonsterName(Card);
			P.X = Action.X;
			P.Y = Action.Y;
			P.BaseAtk = MonsterAtk(Card);
			P.BaseDef = MonsterDef(Card);
			P.Moves = CardMoveSet(Card);
			P.Element = CardElement(Card);   // Playtest 4: a monster deck's card is its monster's element (GElementFromMonster)
			P.Stance = Action.Stance;        // F4: ATK / DEF / SET chosen at summon
			P.bFaceDown = Action.bFaceDown;
			// Playtest 4 (Justin, 2026-10-23): "you should be able to move a piece after its played": no summoning wait.
			P.bHasCard = true;
			P.Card = Card;
			S.Pieces.Add(P);
			Pl.Hand.RemoveAll([&Card](const FCard& H) { return H.Id == Card.Id; });
			Pl.bCardPlayed = true;
			FEvent E;
			E.Kind = EEventKind::Summon;
			E.PieceId = P.Id;
			Events.Add(E);
			PushLog(S, P.bFaceDown ? FString::Printf(TEXT("%s set a monster face-down."), *Who)
				: FString::Printf(TEXT("%s summoned %s."), *Who, *P.Name));
			break;
		}
		case EActionType::Fuse:
		{
			// A monster play: one a turn, with or without Run v2's GSpellsFree.
			if (Pl.bCardPlayed) { return Fail(PlayedError()); }
			if (!GAllowFaceDown && Action.bFaceDown) { return Fail(FaceDownOffError()); }
			if (!Action.bFaceDown && Action.Stance == EStance::Def) { return Fail(FaceUpDefError()); }
			TArray<FCard> Cards;
			if (!TakeFromHand(Pl, Action.CardIds, Cards)) { return Fail(TEXT("Pick cards from your hand.")); }
			if (const FPiece* Host = FieldFusionHost(S, Me, Action.X, Action.Y))
			{
				const FString Err = ApplyFieldFusion(S, Me, Host->Id, Cards, Action, Events);
				if (!Err.IsEmpty()) { return Fail(Err); }
				Pl.bCardPlayed = true; // run v2 (GSpellsFree): a fusion is the turn's monster, as in Summon above
				break;
			}
			FFusionResult Fr;
			if (!FusionResult(Cards, Fr))
			{
				// DotR: the fusion fails and the last card in the order is played on the square.
				const FString Err = ApplyFailedFusion(S, Me, FString(), Cards, Action, Events);
				if (!Err.IsEmpty()) { return Fail(Err); }
				// Run v2 (GSpellsFree): a failed fusion is still the turn's monster play, even when its first card is cast or set
				// (else a failed stack would burn cards for free). Off, the card it played has spent the turn's play already.
				Pl.bCardPlayed = true;
				break;
			}
			if (MonstersOf(S, Me).Num() >= FieldLimit) { return Fail(TEXT("You already have 5 monsters.")); }
			if (!SummonSquareOk(S, Me, Action.X, Action.Y)) { return Fail(TEXT("Summon next to your leader on an empty square.")); }
			FPiece P;
			P.Id = FString::Printf(TEXT("M%d"), S.NextId++);
			P.Owner = Me;
			P.Kind = EPieceKind::Monster;
			P.Name = Fr.Name;
			P.X = Action.X;
			P.Y = Action.Y;
			P.BaseAtk = Fr.Atk;
			P.BaseDef = Fr.Def;
			P.Moves = Fr.Moves;
			P.Element = Fr.Element;
			P.Stance = Action.Stance;        // F4
			P.bFaceDown = Action.bFaceDown;
			P.bFusion = true;
			P.FusionHand = Fr.Hand;
			P.FusionCards = Cards;
			S.Pieces.Add(P);
			Pl.Hand.RemoveAll([&Cards](const FCard& H) { return Cards.Contains(H); });
			Pl.Grave.Append(Cards);
			Pl.bCardPlayed = true;
			FEvent E;
			E.Kind = EEventKind::Fusion;
			E.PieceId = P.Id;
			E.Hand = Fr.Hand;
			if (P.bFaceDown) { Events.Add(E); }
			else { ApplyFusionBurst(S, Me, P, E, Events); }
			TArray<FString> Labels;
			for (const FCard& C : Cards) { Labels.Add(CardLabel(C)); }
			PushLog(S, FString::Printf(TEXT("%s fused %s: %s -> %s (%d ATK)."), *Who, *FString::Join(Labels, TEXT(" ")), *HandName(Fr.Hand), *Fr.Name, Fr.Atk));
			break;
		}
		case EActionType::Spell:
		{
			if (SpellPlayRefused(Pl)) { return Fail(PlayedError()); } // run v2 (GSpellsFree): a cast is free
			TArray<FCard> Taken;
			if (!TakeFromHand(Pl, { Action.CardId }, Taken)) { return Fail(TEXT("That card is not in your hand.")); }
			const FCard Card = Taken[0];
			if (!IsRoyal(Card)) { return Fail(TEXT("Only J, Q, K and A are spells.")); }
			if (IsTrapCard(Card)) { return Fail(TEXT("Kings are traps: set one face-down next to your leader.")); }
			const int32 Foe_ = Other(Me);
			FString Text;
			int32 FoeDamage = 0;
			bool bNoEffect = false;
			const FString Err = ResolveSpellEffect(S, Me, Card, Action.TargetId, Text, FoeDamage, bNoEffect);
			if (!Err.IsEmpty()) { return Fail(Err); }
			if (FoeDamage > 0) { S.Players[Foe_].LP = FMath::Max(0, S.Players[Foe_].LP - FoeDamage); }
			Pl.Hand.RemoveAll([&Card](const FCard& H) { return H.Id == Card.Id; });
			Pl.Grave.Add(Card);
			SpendSpellPlay(Pl);
			FEvent E;
			E.Kind = EEventKind::Spell;
			E.Card = Card;
			E.Text = Text;
			E.bNoEffect = bNoEffect;
			E.Damage[Foe_] = FoeDamage;
			Events.Add(E);
			PushLog(S, FString::Printf(TEXT("%s cast %s %s: %s."), *Who, *CardLabel(Card), *RoyalCardName(Card), *Text));
			CheckLp(S, Events);
			break;
		}
		case EActionType::SetSpell:
		{
			// Playtest 4 (Justin, 2026-10-23): "When playing a spell you should be able to play it face down like a monster and
			// flip it on the board to activate it." No limit (only an empty square next to the leader); not a monster.
			if (SpellPlayRefused(Pl)) { return Fail(PlayedError()); } // run v2 (GSpellsFree): setting a spell is free
			TArray<FCard> Taken;
			if (!TakeFromHand(Pl, { Action.CardId }, Taken)) { return Fail(TEXT("That card is not in your hand.")); }
			const FCard Card = Taken[0];
			if (!IsSpellCard(Card)) { return Fail(IsTrapCard(Card) ? TEXT("Kings are traps: set one face-down next to your leader.") : TEXT("Only J, Q and A are spells.")); }
			if (!GAllowFaceDown) { return Fail(TEXT("Spells are cast face-up for now.")); } // run v2: J, Q and A are cast only
			if (!SummonSquareOk(S, Me, Action.X, Action.Y)) { return Fail(TEXT("Set a card next to your leader on an empty square.")); }
			FPiece P;
			P.Id = FString::Printf(TEXT("S%d"), S.NextId++);
			P.Owner = Me;
			P.Kind = EPieceKind::Spell;
			P.Name = RoyalCardName(Card);
			P.X = Action.X;
			P.Y = Action.Y;
			P.Moves = MoveSets::None;
			P.Stance = EStance::Def;
			P.bFaceDown = true;
			P.bHasCard = true;
			P.Card = Card;
			S.Pieces.Add(P);
			Pl.Hand.RemoveAll([&Card](const FCard& H) { return H.Id == Card.Id; });
			SpendSpellPlay(Pl);
			FEvent E;
			E.Kind = EEventKind::Summon;
			E.PieceId = P.Id;
			E.Card = Card;
			Events.Add(E);
			PushLog(S, FString::Printf(TEXT("%s set a card face-down."), *Who));
			break;
		}
		case EActionType::SetTrap:
		{
			if (SpellPlayRefused(Pl)) { return Fail(PlayedError()); } // run v2 (GSpellsFree): a trap is free (TrapLimit still holds)
			TArray<FCard> Taken;
			if (!TakeFromHand(Pl, { Action.CardId }, Taken)) { return Fail(TEXT("That card is not in your hand.")); }
			const FCard Card = Taken[0];
			if (!IsTrapCard(Card)) { return Fail(TEXT("Only Kings are traps.")); }
			if (TrapsOf(S, Me).Num() >= TrapLimit) { return Fail(FString::Printf(TEXT("You already have %d traps set."), TrapLimit)); }
			if (!SummonSquareOk(S, Me, Action.X, Action.Y)) { return Fail(TEXT("Set a trap next to your leader on an empty square.")); }
			FPiece P;
			P.Id = FString::Printf(TEXT("T%d"), S.NextId++);
			P.Owner = Me;
			P.Kind = EPieceKind::Trap;
			P.Name = RoyalCardName(Card);
			P.X = Action.X;
			P.Y = Action.Y;
			P.Moves = MoveSets::None;
			P.Stance = EStance::Def;
			P.bFaceDown = true;
			P.bHasCard = true;
			P.Card = Card;
			S.Pieces.Add(P);
			Pl.Hand.RemoveAll([&Card](const FCard& H) { return H.Id == Card.Id; });
			SpendSpellPlay(Pl);
			FEvent E;
			E.Kind = EEventKind::Summon;
			E.PieceId = P.Id;
			E.Card = Card;
			Events.Add(E);
			PushLog(S, FString::Printf(TEXT("%s set a card face-down."), *Who));
			break;
		}
		case EActionType::Flip:
		{
			FPiece* P = FindPieceMut(S, Action.PieceId);
			if (P && P->Kind == EPieceKind::Spell)
			{
				// A set spell flipped: cast now (doesn't use the turn's card play; it was played when it was set).
				if (P->Owner != Me) { return Fail(TEXT("That card isn't yours.")); }
				const FCard Card = P->Card;
				const FString SetId = P->Id;
				const int32 Foe_ = Other(Me);
				S.Pieces.RemoveAll([&SetId](const FPiece& Q) { return Q.Id == SetId; });
				Pl.Grave.Add(Card);
				FString Text;
				int32 FoeDamage = 0;
				bool bNoEffect = false;
				const FString Err = ResolveSpellEffect(S, Me, Card, Action.TargetId, Text, FoeDamage, bNoEffect);
				if (!Err.IsEmpty()) { return Fail(Err); }
				if (FoeDamage > 0) { S.Players[Foe_].LP = FMath::Max(0, S.Players[Foe_].LP - FoeDamage); }
				FEvent E;
				E.Kind = EEventKind::Spell;
				E.PieceId = SetId;
				E.Card = Card;
				E.Text = Text;
				E.bNoEffect = bNoEffect;
				E.Damage[Foe_] = FoeDamage;
				Events.Add(E);
				PushLog(S, FString::Printf(TEXT("%s flipped %s %s: %s."), *Who, *CardLabel(Card), *RoyalCardName(Card), *Text));
				CheckLp(S, Events);
				break;
			}
			if (P && P->Kind == EPieceKind::Trap && P->Owner == Me) { return Fail(TEXT("A trap stays set until a rival springs it.")); }
			if (!P || P->Kind != EPieceKind::Monster || P->Owner != Me) { return Fail(TEXT("Pick one of your monsters.")); }
			if (!P->bFaceDown) { return Fail(TEXT("That card is already face-up.")); }
			// Playtest 5: flipping face-up is free. It doesn't use the piece's move, before or after it moves.
			if (!CanChangeFace(S, *P)) { return Fail(CanActError(*P)); }
			P->bFaceDown = false;
			Flips.Add(*P);
			FEvent E;
			E.Kind = EEventKind::Reveal;
			E.PieceId = P->Id;
			Events.Add(E);
			PushLog(S, FString::Printf(TEXT("%s flipped %s face-up."), *Who, *P->Name));
			break;
		}
		case EActionType::Toggle:
		{
			FPiece* P = FindPieceMut(S, Action.PieceId);
			if (!P || P->Kind != EPieceKind::Monster) { return Fail(TEXT("Pick one of your monsters.")); }
			// Playtest 5 (Justin, 2026-10-23): ATK -> DEF only before the piece moves, and it uses the move ("you can't move
			// if you switch to defense position"). UX item 4 (2026-10-26): DEF -> ATK uses the move too (a defender holds its
			// square, "Until switched to ATK"). Once a turn's move went on a switch, it may switch back and forth.
			if (P->Stance == EStance::Def)
			{
				if (!CanChangeFace(S, *P)) { return Fail(CanActError(*P)); }
				if (P->bActed && !P->bDefSwitched) { return Fail(TEXT("It already moved this turn.")); }
				P->Stance = EStance::Atk;
				P->bActed = true;
				P->bDefSwitched = true;
			}
			else
			{
				if (!CanChangeFace(S, *P)) { return Fail(CanActError(*P)); }
				if (P->bActed && !P->bDefSwitched) { return Fail(TEXT("It already moved: switch to DEF before it moves.")); }
				P->Stance = EStance::Def;
				P->bActed = true;
				P->bDefSwitched = true;
			}
			PushLog(S, FString::Printf(TEXT("%s switched %s to %s."), *Who, *P->Name, P->Stance == EStance::Atk ? TEXT("Attack") : TEXT("Defense")));
			break;
		}
		case EActionType::Move:
		{
			FPiece* P = FindPieceMut(S, Action.PieceId);
			if (!P) { return Fail(TEXT("No such piece.")); }
			if (P->Owner != Me) { return Fail(TEXT("Not your piece.")); }
			if (!CanAct(S, *P)) { return Fail(CanActError(*P)); }
			if (P->Kind == EPieceKind::Monster && P->Stance == EStance::Def) { return Fail(TEXT("In defense it holds its square: switch it to attack (that uses its move).")); }
			const TArray<FSquare> Moves = LegalMoves(S, *P);
			const FSquare* Target = Moves.FindByPredicate([&Action](const FSquare& M) { return M.X == Action.X && M.Y == Action.Y; });
			if (!Target) { return Fail(TEXT("Illegal move.")); }
			P->bActed = true;
			// Playtest 5: a face-down monster stays hidden while it moves (like a king); it's revealed when it battles.
			if (Target->bAttack && P->bFaceDown && P->Kind == EPieceKind::Monster) { Flips.Add(*P); }
			if (Target->bAttack) { P->bFaceDown = false; }
			if (!Target->bAttack)
			{
				FEvent E;
				E.Kind = EEventKind::Move;
				E.PieceId = P->Id;
				// Oct 30 2026 (Justin): "Moving over your own unit deletes it" (a leader's step onto its own piece, LegalMoves).
				if (const FPiece* Own = PieceAt(S, Action.X, Action.Y))
				{
					const FString MoverId = P->Id;
					E.OtherId = Own->Id;
					E.Text = FString::Printf(TEXT("%s leader stepped onto %s: destroyed"), Me == 0 ? TEXT("Your") : TEXT("The rival's"),
						Own->Kind == EPieceKind::Monster && !Own->bFaceDown ? *Own->Name : (Own->Kind == EPieceKind::Monster ? TEXT("a set monster") : TEXT("a set card")));
					KillPiece(S, Own->Id);
					P = FindPieceMut(S, MoverId); // the array moved
					PushLog(S, E.Text + TEXT("."));
				}
				P->X = Action.X;
				P->Y = Action.Y;
				if (P->Kind == EPieceKind::Monster)
				{
					P->Stance = EStance::Atk;
					// DotR Crush tile: destroys monsters with ATK >= GCrushThreshold on entry.
					if (TerrainAt(S, P->X, P->Y) == ETerrainKind::Crush && EffectiveAtk(S, *P) >= GCrushThreshold)
					{
						const FString CrushedName = P->Name;
						const FString CrushedId = P->Id;
						E.Text = FString::Printf(TEXT("CRUSH! %s shattered on Crush terrain"), *CrushedName);
						KillPiece(S, CrushedId);
						PushLog(S, E.Text + TEXT("."));
					}
				}
				Events.Add(E);
				break;
			}
			const FPiece Def = *PieceAt(S, Action.X, Action.Y);
			// Playtest 10 (Justin, 2026-10-27): "A card only maintains its position buff i.e. on a boosted square when it is on
			// that boosted square not after it moves." The attacker fights with the terrain of the square it moves onto, where
			// the battle (or the trap, or the hit on the leader) happens, not with the bonus of the square it left.
			const int32 AtkVal = EffectiveAtkAt(S, *P, Action.X, Action.Y);
			P->Stance = EStance::Atk;
			const FString MoverWho = Me == 0 ? TEXT("Your") : TEXT("Rival's");
			auto Bind = [](FPiece& Q, int32 Turns) { Q.Bound = FMath::Max(Q.Bound, Turns + 1); }; // +1: set during its owner's turn
			if (Def.Kind == EPieceKind::Spell)
			{
				// Playtest 4 (Justin, 2026-10-23): "If a monster moves on a spell it should just delete the spell and move there."
				const FPiece Atk = *P;
				FEvent E;
				E.Kind = EEventKind::Trap;
				E.PieceId = Def.Id;
				E.OtherId = Atk.Id;
				E.Card = Def.Card;
				E.AtkValue = AtkVal;
				E.bTrapFizzled = true;
				KillPiece(S, Def.Id);
				if (FPiece* Mover = FindPieceMut(S, Atk.Id)) { Mover->X = Action.X; Mover->Y = Action.Y; }
				E.Text = FString::Printf(TEXT("%s %s stepped on %s: destroyed"), *MoverWho, *Atk.Name, *Def.Name);
				Events.Add(E);
				PushLog(S, E.Text + TEXT("."));
				break;
			}
			if (Def.Kind == EPieceKind::Trap)
			{
				// F5: stepping onto an enemy trap. Entry traps fire; guard traps are destroyed with no effect.
				const FPiece Atk = *P;
				FEvent E;
				E.Kind = EEventKind::Trap;
				E.PieceId = Def.Id;
				E.OtherId = Atk.Id;
				E.Card = Def.Card;
				E.AtkValue = AtkVal;
				FString Text;
				KillPiece(S, Def.Id);
				FPiece* Mover = FindPieceMut(S, Atk.Id);
				const ETrapKind TK = TrapKindOf(Def.Card);
				if (TK == ETrapKind::Guard)
				{
					E.bTrapFizzled = true;
					Text = FString::Printf(TEXT("%s %s stepped on %s: no effect"), *MoverWho, *Atk.Name, *Def.Name);
				}
				else if (Def.Card.Suit == ESuit::S)
				{
					if (AtkVal <= GTripwireMaxAtk)
					{
						E.bAttackerDied = true;
						Text = FString::Printf(TEXT("TRAP! Tripwire destroys %s"), *Atk.Name);
					}
					else
					{
						Mover->PowerUp -= RoyalNumber(GTripwireDrain);
						Bind(*Mover, 1);
						Text = FString::Printf(TEXT("TRAP! Tripwire: %s -%d ATK/DEF, bound 1 turn"), *Atk.Name, RoyalNumber(GTripwireDrain));
					}
				}
				else
				{
					Mover->PowerUp -= RoyalNumber(GGravityDrain);
					Bind(*Mover, 2);
					Text = FString::Printf(TEXT("TRAP! Gravity Well: %s -%d ATK/DEF, bound 2 turns"), *Atk.Name, RoyalNumber(GGravityDrain));
				}
				if (E.bAttackerDied) { KillPiece(S, Atk.Id); }
				else if ((Mover = FindPieceMut(S, Atk.Id)) != nullptr) { Mover->X = Action.X; Mover->Y = Action.Y; }
				E.Text = Text;
				Events.Add(E);
				PushLog(S, Text + TEXT("."));
				break;
			}
			// F5: guard traps next to the attacked piece fire before the battle.
			const FPiece* Guard = nullptr;
			for (const FPiece& Q : S.Pieces)
			{
				if (Q.Kind == EPieceKind::Trap && Q.Owner == Def.Owner && TrapKindOf(Q.Card) == ETrapKind::Guard
					&& FMath::Abs(Q.X - Def.X) <= 1 && FMath::Abs(Q.Y - Def.Y) <= 1)
				{
					Guard = &Q;
					break;
				}
			}
			if (Guard)
			{
				const FPiece Trap = *Guard;
				const FPiece Atk = *P;
				FEvent E;
				E.Kind = EEventKind::Trap;
				E.PieceId = Trap.Id;
				E.OtherId = Atk.Id;
				E.TargetId = Def.Id;
				E.Card = Trap.Card;
				E.AtkValue = AtkVal;
				KillPiece(S, Trap.Id);
				S.Players[Atk.Owner].LP = FMath::Max(0, S.Players[Atk.Owner].LP - RoyalNumber(GTrapReflect));
				E.Damage[Atk.Owner] = RoyalNumber(GTrapReflect);
				if (Trap.Card.Suit == ESuit::C)
				{
					E.bAttackerDied = true;
					E.Text = FString::Printf(TEXT("TRAP! Mirror Ante destroys %s and deals %d chips"), *Atk.Name, RoyalNumber(GTrapReflect));
					KillPiece(S, Atk.Id);
				}
				else
				{
					if (FPiece* Mover = FindPieceMut(S, Atk.Id)) { Bind(*Mover, 2); }
					E.Text = FString::Printf(TEXT("TRAP! Velvet Rope binds %s 2 turns and deals %d chips"), *Atk.Name, RoyalNumber(GTrapReflect));
				}
				Events.Add(E);
				PushLog(S, E.Text + TEXT("."));
				CheckLp(S, Events);
				break;
			}
			if (Def.Kind == EPieceKind::Leader)
			{
				// Playtest 11 (Justin): "No sitting on top of the enemy or your own captain ever" and "landing on the captain you
				// go to the nearest square". An attacker never takes the captain's square: from a neighbouring square it stays
				// put; from farther (a bountiful square's straight run) it stops on the square before the captain and strikes from
				// there, with that square's terrain (playtest 10).
				if (GChessMoveSets && FMath::Max(FMath::Abs(Action.X - P->X), FMath::Abs(Action.Y - P->Y)) > 1)
				{
					P->X = Action.X - FMath::Sign(Action.X - P->X); // a slider: the square before it on the line
					P->Y = Action.Y - FMath::Sign(Action.Y - P->Y);
				}
				else if (!GChessMoveSets && GDiagonalSteps != 0)
				{
					// Run v2 (GDiagonalSteps): from any of the 8 squares round the captain it stays put (a diagonal strike too); from
					// farther (its home terrain's walk) it stops on the nearest square of that walk beside the captain.
					FIntPoint From;
					if (LeaderStrikeSquare(S, *P, Action.X, Action.Y, From)) { P->X = From.X; P->Y = From.Y; }
				}
				else if (!GChessMoveSets && FMath::Abs(Action.X - P->X) + FMath::Abs(Action.Y - P->Y) > 1)
				{
					// DotR (manual p.32): it "is moved into one of the squares adjacent". Two steps away, that's the empty square
					// of its path beside the captain (straight: the one between; round a corner: the first one free).
					const FIntPoint Ways[2] = { FIntPoint(P->X + FMath::Sign(Action.X - P->X), P->Y), FIntPoint(P->X, P->Y + FMath::Sign(Action.Y - P->Y)) };
					for (const FIntPoint& Q : Ways)
					{
						if ((Q.X == P->X && Q.Y == P->Y) || FMath::Abs(Action.X - Q.X) + FMath::Abs(Action.Y - Q.Y) != 1) { continue; }
						if (InBounds(Q.X, Q.Y) && TerrainAt(S, Q.X, Q.Y) != ETerrainKind::Wall && !PieceAt(S, Q.X, Q.Y)) { P->X = Q.X; P->Y = Q.Y; break; }
					}
				}
				const int32 HitVal = EffectiveAtk(S, *P);
				FPlayer& Victim = S.Players[Def.Owner];
				const int32 Dealt = FMath::Max(0, HitVal - Victim.Perks.LeaderGuard); // a run talisman (Lacquer Ward)
				Victim.LP = FMath::Max(0, Victim.LP - Dealt);
				FEvent E;
				E.Kind = EEventKind::Direct;
				E.PieceId = P->Id;
				E.OtherId = Def.Id;
				E.AtkValue = HitVal;
				E.Damage[Def.Owner] = Dealt;
				Events.Add(E);
				PushLog(S, FString::Printf(TEXT("%s %s hits the %s leader for %d!"), *MoverWho, *P->Name,
					Def.Owner == 0 ? TEXT("your") : TEXT("rival"), Dealt));
				CheckLp(S, Events);
				break;
			}
			const bool bDefending = Def.Stance == EStance::Def;
			const int32 DefVal = bDefending ? EffectiveDef(S, Def) : EffectiveAtk(S, Def);
			if (Def.bFaceDown && Def.Kind == EPieceKind::Monster) { Flips.Add(Def); }
			if (FPiece* DefMut = FindPieceMut(S, Def.Id)) { DefMut->bFaceDown = false; } // F4: attacked = flipped
			const FCombatOutcome O = ResolveCombat(AtkVal, DefVal, bDefending);
			const FPiece Atk = *P; // copy: P may be invalidated by KillPiece
			S.Players[Atk.Owner].LP = FMath::Max(0, S.Players[Atk.Owner].LP - O.AttackerOwnerDamage);
			S.Players[Def.Owner].LP = FMath::Max(0, S.Players[Def.Owner].LP - O.DefenderOwnerDamage);
			FString Text = FString::Printf(TEXT("%s (%d) vs %s (%s%d)"), *Atk.Name, AtkVal, *Def.Name, bDefending ? TEXT("DEF ") : TEXT(""), DefVal);
			Text += (O.bDefenderDies && O.bAttackerDies) ? FString(TEXT(": both destroyed"))
				: O.bDefenderDies ? FString::Printf(TEXT(": %s destroyed"), *Def.Name)
				: O.bAttackerDies ? FString::Printf(TEXT(": %s destroyed"), *Atk.Name) : FString(TEXT(": repelled"));
			if (O.AttackerOwnerDamage) { Text += FString::Printf(TEXT(", %d damage to %s"), O.AttackerOwnerDamage, Atk.Owner == 0 ? TEXT("you") : TEXT("rival")); }
			if (O.DefenderOwnerDamage) { Text += FString::Printf(TEXT(", %d damage to %s"), O.DefenderOwnerDamage, Def.Owner == 0 ? TEXT("you") : TEXT("rival")); }
			if (O.bDefenderDies) { KillPiece(S, Def.Id); }
			if (O.bAttackerDies) { KillPiece(S, Atk.Id); }
			else if (O.bDefenderDies)
			{
				if (FPiece* Mover = FindPieceMut(S, Atk.Id))
				{
					Mover->X = Action.X;
					Mover->Y = Action.Y;
					// High-stakes Battle Conquest: winning a clash claims the square for your element + grants +2 Battle Trophy!
					if (GBattleConquest > 0 && Mover->Element != EElement::None)
					{
						Mover->PowerUp += GBattleTrophy;
						const ETerrainKind Home = ElementHome(Mover->Element);
						if (ShiftTerrain(S, Action.X, Action.Y, Home))
						{
							Text += FString::Printf(TEXT(", conquered %s (+%d)"), TerrainName(Home), GBattleTrophy);
						}
						else
						{
							Text += FString::Printf(TEXT(", trophy +%d ATK/DEF"), GBattleTrophy);
						}
					}
				}
			}
			FEvent E;
			E.Kind = EEventKind::Battle;
			E.PieceId = Atk.Id;
			E.OtherId = Def.Id;
			E.Text = Text;
			E.bAttackerDied = O.bAttackerDies;
			E.bDefenderDied = O.bDefenderDies;
			E.AtkValue = AtkVal;
			E.DefValue = DefVal;
			E.bDefending = bDefending;
			E.bDefenderWasHidden = Def.bFaceDown;
			E.Damage[Atk.Owner] += O.AttackerOwnerDamage;
			E.Damage[Def.Owner] += O.DefenderOwnerDamage;
			Events.Add(E);
			PushLog(S, Text + TEXT("."));
			CheckLp(S, Events);
			break;
		}
		case EActionType::End:
		default:
			DoEndTurn(S, Events);
			break;
		}
		for (const FPiece& F : Flips) { ResolveFlipEffect(S, F, Events); }
		return R;
	}

	static FString PosSuffix(bool bFaceDown, EStance Stance)
	{
		if (!bFaceDown && Stance == EStance::Atk) { return FString(); }
		return FString(bFaceDown ? TEXT(":set") : TEXT("")) + (Stance == EStance::Def ? TEXT(":def") : TEXT(""));
	}

	FString FAction::ToString() const
	{
		switch (Type)
		{
		// Phase F4: a position suffix only when not the default face-up ATK, so older traces keep their text.
		case EActionType::Summon: return FString::Printf(TEXT("summon:%s@%d,%d%s"), *CardId, X, Y, *PosSuffix(bFaceDown, Stance));
		case EActionType::Fuse:   return FString::Printf(TEXT("fuse:%s@%d,%d%s"), *FString::Join(CardIds, TEXT("+")), X, Y, *PosSuffix(bFaceDown, Stance));
		case EActionType::SetTrap: return FString::Printf(TEXT("trap:%s@%d,%d"), *CardId, X, Y);
		case EActionType::Flip:   return TargetId.IsEmpty() ? FString::Printf(TEXT("flip:%s"), *PieceId) : FString::Printf(TEXT("flip:%s>%s"), *PieceId, *TargetId);
		case EActionType::SetSpell: return FString::Printf(TEXT("setspell:%s@%d,%d"), *CardId, X, Y);
		case EActionType::Spell:  return TargetId.IsEmpty() ? FString::Printf(TEXT("spell:%s"), *CardId) : FString::Printf(TEXT("spell:%s>%s"), *CardId, *TargetId);
		case EActionType::Move:   return FString::Printf(TEXT("move:%s@%d,%d"), *PieceId, X, Y);
		case EActionType::Toggle: return FString::Printf(TEXT("toggle:%s"), *PieceId);
		default:                  return TEXT("end");
		}
	}

	uint32 Fnv1a(const FString& Text, uint32 Hash)
	{
		for (TCHAR Ch : Text)
		{
			Hash ^= static_cast<uint32>(Ch) & 0xffu;
			Hash *= 16777619u;
		}
		return Hash;
	}

	FSimSummary SimulateAIGameFrom(FState S, TFunction<void(const FState&, const FAction&, const FResult&)> OnAction)
	{
		FSimSummary Sum;
		uint32 Hash = 2166136261u;
		int32 Steps = 0;
		while (!S.IsOver())
		{
			const FAction A = AINextAction(S);
			Hash = Fnv1a(WarlokMonsters::ClassicIds(A.ToString()) + TEXT("\n"), Hash); // deck tags left out: see ClassicIds
			FResult R = ApplyAction(S, A);
			if (!R.Ok()) { R = ApplyAction(S, FAction::EndTurn()); }
			if (OnAction) { OnAction(S, A, R); }
			S = MoveTemp(R.State);
			if (++Steps > 5000) { break; }
		}
		Sum.Winner = S.Winner;
		Sum.Reason = S.WinReason;
		Sum.Turn = S.Turn;
		Sum.LP0 = S.Players[0].LP;
		Sum.LP1 = S.Players[1].LP;
		Sum.Steps = Steps;
		Sum.TraceHash = Hash;
		return Sum;
	}

	FSimSummary SimulateAIGame(uint32 Seed, const FString& MapId, TArray<FString>* OutTrace, TFunction<void(const FState&)> OnStep)
	{
		FSimSummary Sum;
		FState S = NewGame(Seed, MapId);
		uint32 Hash = 2166136261u;
		int32 Steps = 0;
		while (!S.IsOver())
		{
			const FAction A = AINextAction(S);
			const FString Str = A.ToString();
			Hash = Fnv1a(WarlokMonsters::ClassicIds(Str) + TEXT("\n"), Hash); // deck tags left out: see ClassicIds
			if (OutTrace) { OutTrace->Add(Str); }
			FResult R = ApplyAction(S, A);
			S = R.Ok() ? MoveTemp(R.State) : ApplyAction(S, FAction::EndTurn()).State;
			if (OnStep) { OnStep(S); }
			if (++Steps > 5000) { break; }
		}
		Sum.Winner = S.Winner;
		Sum.Reason = S.WinReason;
		Sum.Turn = S.Turn;
		Sum.LP0 = S.Players[0].LP;
		Sum.LP1 = S.Players[1].LP;
		Sum.Steps = Steps;
		Sum.TraceHash = Hash;
		return Sum;
	}
}
