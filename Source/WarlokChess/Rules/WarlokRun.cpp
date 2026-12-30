// Copyright Epic Games, Inc. All Rights Reserved.

#include "WarlokRun.h"

namespace WarlokRun
{
	using namespace WarlokCore;
	using WarlokCore::ESuit;

	// =====================================================================================
	// PLACEHOLDER TABLE (Backlog D2/D3/D4/D5) -- every value here is a placeholder to review.
	//  - Run: 6 linear tables, two in each of the realm's three castles (the court, then the holder); the last is the
	//    boss (Oct 24 overnight, "expand to more levels"; was 3 tables, one per castle). Run length/branching TBD.
	//  - Rivals: names, maps, portraits (existing approved art) and lines are placeholders; each plays a themed 52-card
	//    deck (no boss rule twists, as the Backlog says). The court rivals are the existing cast portraits (Hana, Silas
	//    Marrow, Vesper).
	//  - Economy (Justin, Oct 30 2026): tokens are your LP; since Oct 31 both are chips. A run starts on a duel's chips
	//    (100); a win pays the chips you finish with plus the table's bounty; the rival starts every table on 100. Bounty,
	//    prices and talismans are placeholders (the LP-era values / 100, rounded down).
	//  - The cashier (replaces the reward pick and the shop): 3 single-card slots (rank 5+), 2 packs (Pair pack = 2
	//    same-rank cards, Suit pack = 3 same-suit cards), 1 talisman, a reroll (the cards) and one burn.
	//  - Run v2 (docs/RUN_V2_PLAN.md §2.1, §2.2, §2.5, Q5; Justin 2026-11-25: "Use your picks"), each behind a switch whose
	//    default is today's run (WarlokRun.h): the opening draft (15 picks of 4 from ranks 2-7, a J, Q or K in rounds 5, 10 and
	//    15), a free pick of 1 of 4 after each win but the boss's (ranks 4-9, 5-10, then 6 to the Ace), the rival decks cut by
	//    table to their lowest cards, and the burn above 12 cards.
	//  - Playtest 4 (Justin, 2026-11-26: "build your deck given 4 options ... 1 of each A, 2, 3, 4, 5, 6, 7, 8, 9, 10, J, Q, K"), behind
	//    GDraftByRank (off today): the draft by rank, 13 rounds A to K, each that rank in the suits you hold fewer than 4 of
	//    (GDraftSuitCap), spades to clubs; you keep one. No chance in it: the same picks show the same cards.
	//  - Playtest 5 (Justin, 2026-11-26: "You don't choose a deck now we just mix cards from all decks"), behind GMixedDecks (off
	//    today): no deck pick; a run is EStarterDeck::Mixed, and each number card it makes wears a monster deck the run seed picks
	//    where the card is made (FRunDecks): a round's cards on show, a free pick's, a cashier's three cards are different decks.
	//    Mira mirrors a Mixed run with one monster deck from the seed. The cards' ranks and suits are a run of one deck's.
	//  - Playtest 7 (Justin, 2026-11-26: "randomize the suits a bit ... every card could have a heart, diamond, spade, or club suit"),
	//    behind GDraftRandomSuits (off today): a Mixed run's number rounds by rank show four different monsters of the rank from any
	//    deck, each on a suit drawn from those under the cap; a card's monster rides in its id ("p0.drg_7b-x5-7H").
	//  - Justin, 2026-11-26 ("The enemy deck needs to be balanced closer to the rules we changed"), behind GRivalDraft (off today): each
	//    rival's deck is the player's kind, one of each A to K on random suits under GDraftSuitCap, and a card for each table before,
	//    of that table's free-pick ranks (13 at the first table, 18 for the boss), never cut. From the run seed and the table.
	// =====================================================================================
	// The run cast matches the realm map's castle holders (Justin, 2026-10-22: "map card set"): n1 Mira of Crossroads
	// Keep, n2 Ottilie Vane of the Velvet Chateau, boss Celestine Ivory of the Ivory Tower. Oct 24: each castle's court
	// (c1-c3) plays first. Holder decks: Mira the full 52, Ottilie the red suits twice (flushes), Celestine the Low Court
	// (pairs, trips, full houses). Court decks: Hana the Rook's Wall (2-8 behind traps and heals), Silas Marrow the House
	// Edge (every number, sixteen traps), Vesper the black suits twice. AI vs AI the House Standard wins about 46/48/43/49/
	// 41/35 % against them in run order (Warlok.Core.Run.RivalDeckStrengthReport): flat, then the boss. Holders have a
	// second board the run seed may pick; courts have their own board.
	// Justin, 2026-10-29: "hana should get one of the real decks we made": the Samurai monster deck (her art's), not Rook's Wall.
	static const FRunNode GNodes[] = {
		{ TEXT("c1"), TEXT("Hana"), TEXT("keep-gate"), TEXT("mon_45"),
			TEXT("\"No one sees Mira without passing the Rook. Draw.\""), { nullptr, nullptr }, false,
			0, EStarterDeck::Samurai, nullptr },
		{ TEXT("n1"), TEXT("Mira of the Crossroads"), TEXT("crossroads"), TEXT("mon_45"),
			TEXT("\"A fresh deck and no scars? Let's change that.\""), { nullptr, nullptr }, false,
			0, EStarterDeck::Standard, TEXT("four-winds") },
		{ TEXT("c2"), TEXT("Silas Marrow"), TEXT("card-room"), TEXT("card_27"),
			TEXT("\"The Duchess isn't receiving. Unless you can beat the house.\""), { nullptr, nullptr }, false,
			1, EStarterDeck::HouseEdge, nullptr },
		{ TEXT("n2"), TEXT("Ottilie Vane"), TEXT("twin-peaks"), TEXT("card_27"),
			TEXT("\"You tracked mud across my salon. How very... common.\""), { nullptr, nullptr }, false,
			1, EStarterDeck::TwinSuits, TEXT("velvet-lagoon") },
		{ TEXT("c3"), TEXT("Vesper"), TEXT("ivory-stair"), TEXT("card_22"),
			TEXT("\"The Tower's stair is long, darling. Let me make it longer.\""), { nullptr, nullptr }, false,
			2, EStarterDeck::BlackSuits, nullptr },
		{ TEXT("boss"), TEXT("Celestine Ivory"), TEXT("gauntlet"), TEXT("card_22"),
			TEXT("\"Every road on this board ends at my table.\""),
			{ TEXT("So you beat my court. They were only ever the ante."),
			  TEXT("Kneel or deal. Either way, this is my coronation.") }, true,
			2, EStarterDeck::LowCourt, TEXT("ivory-spiral") },
	};
	// Prices in chips, before the price knob: a card by its rank, the packs, a reroll, a burn.
	static constexpr int32 GCardPriceLow = 4;      // 5-8
	static constexpr int32 GCardPriceHigh = 5;     // 9-10 (550 LP)
	static constexpr int32 GCardPriceRoyal = 7;    // J, Q, K, A
	static constexpr int32 GPairPackPrice = 10;
	static constexpr int32 GSuitPackPrice = 12;
	static constexpr int32 GRerollPrice = 2;       // 250 LP
	static constexpr int32 GBurnPrice = 3;
	static constexpr int32 GHouseMarkerPay = 5;    // the House Marker's extra bounty
	static constexpr int32 GLacquerGuard = 3;      // the Lacquer Ward: a direct hit on your leader takes this many fewer
	static constexpr int32 GBannerBonus = 2;       // a banner: its element's monsters +ATK and +DEF
	static constexpr int32 GShopMinRank = 5;
	// Run v2 §2.1: the draft's pool is ranks 2-7 of every suit, two of each (48), and one J, Q or K of each suit, shown one among
	// the cards in rounds 5, 10 and 15 only. No 8-10, no Aces.
	static constexpr int32 GDraftMinRank = 2;
	static constexpr int32 GDraftMaxRank = 7;
	static constexpr int32 GDraftCopies = 2;
	static constexpr int32 GDraftRoyalEvery = 5;
	static constexpr int32 GDraftRoyalRounds = 3;
	// Playtest 4: the draft by rank's rounds, in Justin's order ("A, 2, 3, 4, 5, 6, 7, 8, 9, 10, J, Q, K"; the Ace is 14).
	static constexpr int32 GByRankOrder[] = { 14, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13 };
	static constexpr int32 GByRankRounds = static_cast<int32>(UE_ARRAY_COUNT(GByRankOrder));
	// DraftsByRank tells the two drafts apart by the Aces: the draft by rank opens on them, and the pool above never holds one.
	static_assert(GByRankOrder[0] > GDraftMaxRank && GByRankOrder[0] > 13, "the draft by rank must open on a rank the other draft never shows (DraftsByRank)");
	// The run seed's salts (Mix) for a draft round and a table's free pick; 1-405 are the duels, the cashier, the boards and the talisman.
	static constexpr uint32 GDraftSalt = 500;
	static constexpr uint32 GWinPickSalt = 600;
	// =====================================================================================

	int32 GBounty = CashierDefaults::Bounty;
	int32 GBountyStep = CashierDefaults::BountyStep;
	int32 GPricePercent = CashierDefaults::Prices;
	FString GRivalSkills = RivalDefaults::Skills;
	int32 GStartDeck = RunV2Defaults::StartDeck;
	int32 GDraftOffer = RunV2Defaults::DraftOffer;
	int32 GWinPick = RunV2Defaults::WinPick;
	int32 GBurnAbove = RunV2Defaults::BurnAbove;
	int32 GShopGoods = 0; // Playtest 13: 1 = the cashier sells the cage's six goods (WarlokRun.h)
	FString GRivalDeckSizes = RunV2Defaults::RivalDeckSizes;
	int32 GDraftByRank = RunV2Defaults::DraftByRank;
	int32 GDraftSuitCap = RunV2Defaults::DraftSuitCap;
	int32 GMixedDecks = RunV2Defaults::MixedDecks;
	int32 GDraftRandomSuits = RunV2Defaults::DraftRandomSuits;
	int32 GRivalDraft = RunV2Defaults::RivalDraft;

	int32 RivalSkill(int32 NodeIndex)
	{
		// A missing number takes its default, as the fusion knobs.
		TArray<FString> Parts, Defaults;
		GRivalSkills.ParseIntoArrayWS(Parts);
		FString(RivalDefaults::Skills).ParseIntoArrayWS(Defaults);
		const int32 N = FMath::Clamp(NodeIndex, 0, Defaults.Num() - 1);
		return FMath::Clamp(FCString::Atoi(Parts.IsValidIndex(N) ? *Parts[N] : *Defaults[N]), 0, 100);
	}

	int32 RivalDeckSize(int32 NodeIndex)
	{
		// A missing number keeps the full deck, as the empty switch does.
		TArray<FString> Parts;
		GRivalDeckSizes.ParseIntoArrayWS(Parts);
		const int32 N = FMath::Clamp(NodeIndex, 0, NumNodes() - 1);
		return Parts.IsValidIndex(N) ? FMath::Max(0, FCString::Atoi(*Parts[N])) : 0;
	}

	int32 NumNodes() { return UE_ARRAY_COUNT(GNodes); }
	const FRunNode& GetNode(int32 Index) { return GNodes[FMath::Clamp(Index, 0, NumNodes() - 1)]; }
	int32 StartTokens() { return GStartLP; }
	int32 NumCastles() { return GetNode(NumNodes() - 1).Castle + 1; }
	int32 NodeCastle(int32 NodeIndex) { return GetNode(NodeIndex).Castle; }
	int32 TableInCastle(int32 NodeIndex)
	{
		const int32 N = FMath::Clamp(NodeIndex, 0, NumNodes() - 1);
		int32 T = 0;
		for (int32 i = N - 1; i >= 0 && GNodes[i].Castle == GNodes[N].Castle; --i) { ++T; }
		return T;
	}
	int32 TablesInCastle(int32 Castle)
	{
		int32 T = 0;
		for (const FRunNode& N : GNodes) { T += N.Castle == Castle ? 1 : 0; }
		return T;
	}
	bool TakesCastle(int32 NodeIndex)
	{
		const int32 N = FMath::Clamp(NodeIndex, 0, NumNodes() - 1);
		return N == NumNodes() - 1 || GNodes[N + 1].Castle != GNodes[N].Castle;
	}
	int32 Bounty(int32 NodeIndex) { return FMath::Max(0, GBounty + GBountyStep * FMath::Clamp(NodeIndex, 0, NumNodes() - 1)); }
	int32 BountyFor(const FRunState& Run, int32 NodeIndex) { return Bounty(NodeIndex) + (HasTalisman(Run, ETalisman::HouseMarker) ? GHouseMarkerPay : 0); }
	int32 CardPrice(const FCard& Card) { return Card.Rank >= 11 ? GCardPriceRoyal : (Card.Rank >= 9 ? GCardPriceHigh : GCardPriceLow); }
	int32 RerollPrice() { return GRerollPrice; }
	int32 BurnPrice() { return GBurnPrice; }

	bool HasTalisman(const FRunState& Run, ETalisman T) { return Run.Talismans.Contains(T); }

	int32 PriceOf(const FRunState& Run, int32 BasePrice, bool bTalisman)
	{
		// The Croupier's Wink: a quarter off the cards, packs, rerolls and burns.
		const float Off = !bTalisman && HasTalisman(Run, ETalisman::CroupiersWink) ? 0.75f : 1.f;
		return FMath::Max(1, FMath::FloorToInt(BasePrice * FMath::Max(0, GPricePercent) / 100.f * Off + 1e-3f));
	}

	// Original passives (PLACEHOLDER effects and prices). The banners follow the monsters' elements (FPiece::Element): the suits'
	// (spades Gale, hearts Tide, diamonds Stone, clubs Ember), or with GElementFromMonster on, a monster deck's monsters' own.
	FString TalismanName(ETalisman T)
	{
		switch (T)
		{
		case ETalisman::DeepPocket:    return TEXT("Deep Pocket");
		case ETalisman::LacquerWard:   return TEXT("Lacquer Ward");
		case ETalisman::LuckyThread:   return TEXT("Lucky Thread");
		case ETalisman::HouseMarker:   return TEXT("House Marker");
		case ETalisman::CroupiersWink: return TEXT("Croupier's Wink");
		case ETalisman::GaleBanner:    return TEXT("Gale Banner");
		case ETalisman::TideBanner:    return TEXT("Tide Banner");
		case ETalisman::StoneBanner:   return TEXT("Stone Banner");
		case ETalisman::EmberBanner:   return TEXT("Ember Banner");
		default:                       return FString();
		}
	}

	FString TalismanText(ETalisman T)
	{
		// Playtest 4 (GElementFromMonster 1; Justin, 2026-11-26: "From the monster"): a monster deck's card is its monster's element,
		// not its suit's, so a banner's line names no suit then.
		const auto Banner = [](const TCHAR* El, const TCHAR* Suit)
		{
			return GElementFromMonster != 0 ? FString::Printf(TEXT("Your %s monsters get +%d ATK and DEF."), El, GBannerBonus)
				: FString::Printf(TEXT("Your %s monsters (%s) get +%d ATK and DEF."), El, Suit, GBannerBonus);
		};
		switch (T)
		{
		case ETalisman::DeepPocket:    return TEXT("Start every duel with 1 extra card in your hand.");
		case ETalisman::LacquerWard:   return FString::Printf(TEXT("Direct attacks on your leader take %d fewer chips."), GLacquerGuard);
		case ETalisman::LuckyThread:   return TEXT("Once a duel, the hit that would end you leaves you on 1 chip.");
		case ETalisman::HouseMarker:   return FString::Printf(TEXT("Every table you win pays %d more chips."), GHouseMarkerPay);
		case ETalisman::CroupiersWink: return TEXT("Cards, packs, rerolls and burns cost a quarter less.");
		case ETalisman::GaleBanner:    return Banner(TEXT("Gale"), TEXT("spades"));
		case ETalisman::TideBanner:    return Banner(TEXT("Tide"), TEXT("hearts"));
		case ETalisman::StoneBanner:   return Banner(TEXT("Stone"), TEXT("diamonds"));
		case ETalisman::EmberBanner:   return Banner(TEXT("Ember"), TEXT("clubs"));
		default:                       return FString();
		}
	}

	int32 TalismanBasePrice(ETalisman T)
	{
		switch (T)
		{
		case ETalisman::DeepPocket:    return 20;
		case ETalisman::LacquerWard:   return 20;
		case ETalisman::LuckyThread:   return 22;
		case ETalisman::HouseMarker:   return 16;
		case ETalisman::CroupiersWink: return 15;
		case ETalisman::None:
		case ETalisman::Count:         return 0;
		default:                       return 18; // the banners
		}
	}

	static EElement BannerElement(ETalisman T)
	{
		switch (T)
		{
		case ETalisman::GaleBanner:  return EElement::Wind;
		case ETalisman::TideBanner:  return EElement::Water;
		case ETalisman::StoneBanner: return EElement::Earth;
		case ETalisman::EmberBanner: return EElement::Fire;
		default:                     return EElement::None;
		}
	}

	static const ESuit GAllSuits[4] = { ESuit::S, ESuit::H, ESuit::D, ESuit::C };

	static uint32 Mix(uint32 A, uint32 B) { return Fnv1a(FString::Printf(TEXT("%u:%u"), A, B)); }

	static int32 RandIndex(FRng& Rand, int32 Num) { return FMath::Min(Num - 1, static_cast<int32>(FMath::FloorToDouble(Rand.Next() * Num))); }

	/** Playtest 5 (GMixedDecks): the monster decks a batch of the run's new cards wear (a draft round's cards on show, a table's free
	 *  pick, a cashier's cards, a pack, a starting rank). A run of one deck: its own (MonsterDeckOf; None, the classic cards), every
	 *  card. A Mixed run: the five decks in an order from the run seed and where the batch is made (What, A, B), taken by slot, so up
	 *  to five cards are five different decks; a royal (J, Q, K, A: no monster) is the plain royal card. A stream of the seed of its
	 *  own: the cards' ranks and suits, and every other roll of the run, are those of a run of one deck. */
	struct FRunDecks
	{
		WarlokMonsters::EDeck Own = WarlokMonsters::EDeck::None;
		TArray<WarlokMonsters::EDeck> Order; // a Mixed run's five decks in this batch's order; empty in a run of one deck

		FRunDecks(const FRunState& Run, const TCHAR* What, int32 A, int32 B = 0) : Own(MonsterDeckOf(Run.Starter))
		{
			if (Run.Starter != EStarterDeck::Mixed) { return; }
			for (int32 d = 1; d <= WarlokMonsters::NumDecks; ++d) { Order.Add(static_cast<WarlokMonsters::EDeck>(d)); }
			FRng Rand(Fnv1a(FString::Printf(TEXT("%u:mixed:%s:%d:%d"), Run.Seed, What, A, B)));
			for (int32 i = Order.Num() - 1; i > 0; --i) { Order.Swap(i, RandIndex(Rand, i + 1)); }
		}
		/** The deck of the batch's card in Slot (from 0) of this rank. */
		WarlokMonsters::EDeck For(int32 Slot, int32 Rank) const
		{
			if (Order.Num() == 0) { return Own; }
			return Rank >= 2 && Rank <= 10 ? Order[FMath::Abs(Slot) % Order.Num()] : WarlokMonsters::EDeck::None;
		}
	};

	/** A card the run adds, in this monster deck ("p0.drg-x3-9C"; None, a classic card: "p0-x3-9C"); the serial keeps ids unique. Oct 26:
	 *  a monster-deck run's cards are that deck's monsters; Playtest 5, a Mixed run's each their own. Every caller passes its card's deck
	 *  from FRunDecks, the run's own outside a Mixed run. */
	static FCard NewRunCard(FRunState& Run, int32 Rank, ESuit Suit, WarlokMonsters::EDeck Deck)
	{
		++Run.Serial;
		const FString Owner = WarlokMonsters::IdPrefix(TEXT("p0"), Deck);
		return MakeCard(FString::Printf(TEXT("%s-x%d-%s%c"), *Owner, Run.Serial, *RankLabel(Rank), SuitLetter(Suit)), Rank, Suit);
	}

	/** Playtest 7 (GDraftRandomSuits): a number card wearing a monster of its own, whatever its suit: its id carries the monster
	 *  ("p0.drg_7b-x3-7H", the black Dragons 7 on a 7 of hearts; WarlokMonsters::MonsterIdOfCard reads it back). */
	static FCard NewRunMonsterCard(FRunState& Run, int32 Rank, ESuit Suit, const FString& MonsterId)
	{
		++Run.Serial;
		const FString Owner = WarlokMonsters::MonsterPrefix(TEXT("p0"), MonsterId);
		return MakeCard(FString::Printf(TEXT("%s-x%d-%s%c"), *Owner, Run.Serial, *RankLabel(Rank), SuitLetter(Suit)), Rank, Suit);
	}

	static FCard RandomCard(FRng& Rand, int32 MinRank)
	{
		const int32 Rank = MinRank + static_cast<int32>(FMath::FloorToDouble(Rand.Next() * (15 - MinRank)));
		const ESuit Suit = GAllSuits[static_cast<int32>(FMath::FloorToDouble(Rand.Next() * 4)) & 3];
		return MakeCard(TEXT("tmp"), FMath::Clamp(Rank, 2, 14), Suit);
	}

	static void MakeShop(FRunState& Run)
	{
		FRng Rand(Mix(Run.Seed, 200 + Run.Node * 10 + Run.Rerolls));
		// Playtest 5: in a Mixed run the three cards are three decks, and each pack's cards are different decks (a Pair pack of 3s: two
		// different monsters). A reroll's cards are dealt their own.
		const FRunDecks CardDecks(Run, TEXT("cashier"), Run.Node, Run.Rerolls);
		Run.Offers.Reset();
		for (int32 i = 0; i < 3 && !ShopGoods(); ++i) // Playtest 13 (GShopGoods): no single cards
		{
			const FCard T = RandomCard(Rand, GShopMinRank);
			FOffer O;
			O.Card = NewRunCard(Run, T.Rank, T.Suit, CardDecks.For(i, T.Rank));
			O.Price = CardPrice(O.Card);
			Run.Offers.Add(O);
		}
		Run.Packs.Reset();
		{
			// Pair pack: two cards of one rank (2-10), different suits -- an instant Pair fusion.
			const int32 Rank = 2 + static_cast<int32>(FMath::FloorToDouble(Rand.Next() * 9));
			const int32 S0 = static_cast<int32>(FMath::FloorToDouble(Rand.Next() * 4)) & 3;
			const FRunDecks PackDecks(Run, TEXT("pair pack"), Run.Node, Run.Rerolls);
			FPack P;
			P.Name = TEXT("PAIR PACK");
			P.Cards.Add(NewRunCard(Run, Rank, GAllSuits[S0], PackDecks.For(0, Rank)));
			P.Cards.Add(NewRunCard(Run, Rank, GAllSuits[(S0 + 1) & 3], PackDecks.For(1, Rank)));
			P.Price = GPairPackPrice;
			Run.Packs.Add(P);
		}
		{
			// Suit pack: three cards of one suit -- flush fuel.
			const ESuit Suit = GAllSuits[static_cast<int32>(FMath::FloorToDouble(Rand.Next() * 4)) & 3];
			const FRunDecks PackDecks(Run, TEXT("suit pack"), Run.Node, Run.Rerolls);
			FPack P;
			P.Name = TEXT("SUIT PACK");
			for (int32 i = 0; i < 3; ++i)
			{
				const int32 Rank = 2 + static_cast<int32>(FMath::FloorToDouble(Rand.Next() * 9));
				P.Cards.Add(NewRunCard(Run, Rank, Suit, PackDecks.For(i, Rank)));
			}
			P.Price = GSuitPackPrice;
			Run.Packs.Add(P);
		}
	}

	/** The cashier's one talisman: one you don't hold, while you hold fewer than MaxTalismans (a reroll keeps it). */
	static void MakeTalismanOffer(FRunState& Run)
	{
		Run.TalismanOffer = ETalisman::None;
		Run.bTalismanSold = false;
		if (Run.Talismans.Num() >= MaxTalismans) { return; }
		TArray<ETalisman> Pool;
		for (uint8 t = static_cast<uint8>(ETalisman::None) + 1; t < static_cast<uint8>(ETalisman::Count); ++t)
		{
			if (!HasTalisman(Run, static_cast<ETalisman>(t))) { Pool.Add(static_cast<ETalisman>(t)); }
		}
		if (Pool.Num() == 0) { return; }
		FRng Rand(Mix(Run.Seed, 400 + Run.Node));
		Run.TalismanOffer = Pool[FMath::Min(Pool.Num() - 1, static_cast<int32>(FMath::FloorToDouble(Rand.Next() * Pool.Num())))];
	}

	/** Playtest 13 (GShopGoods): the cage's two power-ups, two different talismans you don't hold. A slot already sold keeps what it
	 *  sold; with one talisman left to hold, or one left to offer, the second slot is empty. A reroll deals the unsold ones again. */
	static void MakeTalismanOffers(FRunState& Run)
	{
		if (!Run.bTalismanSold) { Run.TalismanOffer = ETalisman::None; }
		if (!Run.bTalisman2Sold) { Run.TalismanOffer2 = ETalisman::None; }
		TArray<ETalisman> Pool;
		for (uint8 t = static_cast<uint8>(ETalisman::None) + 1; t < static_cast<uint8>(ETalisman::Count); ++t)
		{
			const ETalisman T = static_cast<ETalisman>(t);
			if (!HasTalisman(Run, T) && T != Run.TalismanOffer && T != Run.TalismanOffer2) { Pool.Add(T); }
		}
		FRng Rand(Mix(Run.Seed, 400 + Run.Node + 1000 * Run.Rerolls));
		int32 Room = MaxTalismans - Run.Talismans.Num();
		auto Deal = [&](ETalisman& Slot, bool bSold)
		{
			if (bSold || Room <= 0 || Pool.Num() == 0) { return; }
			const int32 k = FMath::Min(Pool.Num() - 1, static_cast<int32>(FMath::FloorToDouble(Rand.Next() * Pool.Num())));
			Slot = Pool[k];
			Pool.RemoveAt(k);
			--Room;
		};
		Deal(Run.TalismanOffer, Run.bTalismanSold);
		Deal(Run.TalismanOffer2, Run.bTalisman2Sold);
	}

	/** The cashier after a win (Oct 30 2026, "Cashier replaces it"): its cards and packs, and its one talisman. */
	static void OpenCashier(FRunState& Run)
	{
		MakeShop(Run);
		Run.TalismanOffer2 = ETalisman::None;
		Run.bTalisman2Sold = false;
		if (ShopGoods()) { Run.bTalismanSold = false; MakeTalismanOffers(Run); } // Playtest 13: two power-ups
		else { MakeTalismanOffer(Run); }
		Run.Phase = EPhase::Shop;
	}

	// ---------- run v2: the cards on show (docs/RUN_V2_PLAN.md §2.1, Q5) ----------

	/** A card's face before it is a run card. */
	struct FDraftFace
	{
		int32 Rank = 2;
		ESuit Suit = ESuit::S;
		bool operator==(const FDraftFace& O) const { return Rank == O.Rank && Suit == O.Suit; }
	};

	/** The cards on show a round (GDraftOffer), 1 to 9: the keys 1-9 pick. */
	static int32 OfferSize() { return FMath::Clamp(GDraftOffer, 1, 9); }

	/** The suit the deck holds most, ties to spades, hearts, diamonds, clubs (the web draft's main suit); spades for an empty deck. */
	static ESuit MainSuit(const TArray<FCard>& Deck)
	{
		int32 Count[4] = {};
		for (const FCard& C : Deck) { ++Count[static_cast<int32>(C.Suit) & 3]; }
		int32 Best = 0;
		for (int32 s = 1; s < 4; ++s) { if (Count[s] > Count[Best]) { Best = s; } }
		return GAllSuits[Best];
	}

	/** What the draft's pool still holds, a face once for each copy left (a card you took has left it): ranks 2-7 two of each,
	 *  or (bRoyals) the J, Q and K one of each, suit by suit. */
	static TArray<FDraftFace> DraftPool(const FRunState& Run, bool bRoyals)
	{
		TArray<FDraftFace> Pool;
		const int32 Lo = bRoyals ? 11 : GDraftMinRank, Hi = bRoyals ? 13 : GDraftMaxRank, Copies = bRoyals ? 1 : GDraftCopies;
		for (const ESuit Suit : GAllSuits)
		{
			for (int32 Rank = Lo; Rank <= Hi; ++Rank)
			{
				int32 Left = Copies;
				for (const FCard& C : Run.Deck) { Left -= C.Rank == Rank && C.Suit == Suit ? 1 : 0; }
				for (int32 k = 0; k < Left; ++k) { Pool.Add({ Rank, Suit }); }
			}
		}
		return Pool;
	}

	/** The draft's round DraftRound + 1 on show (§2.1), from the run seed and the round, so the same picks see the same cards: in
	 *  rounds 5, 10 and 15 one J, Q or K; from the second round, built for poker: one card that pairs a card in your deck and one
	 *  of its main suit; the rest at random (the web's draftDeck). A face shows once a round; the slots are shuffled, so the
	 *  pairing card isn't always first. Empty when the pool has nothing left. */
	static void DealDraft(FRunState& Run)
	{
		Run.PickOffer.Reset();
		const int32 Round = Run.DraftRound + 1;
		const int32 Want = OfferSize();
		FRng Rand(Mix(Run.Seed, GDraftSalt + static_cast<uint32>(Round)));
		TArray<FDraftFace> Numbers = DraftPool(Run, false);
		TArray<FDraftFace> Royals = DraftPool(Run, true);
		TArray<FDraftFace> Shown;
		auto Take = [&Rand, &Shown, Want](TArray<FDraftFace>& From, auto&& Fits)
		{
			if (Shown.Num() >= Want) { return false; }
			TArray<int32> Fit;
			for (int32 i = 0; i < From.Num(); ++i)
			{
				if (Fits(From[i]) && !Shown.Contains(From[i])) { Fit.Add(i); }
			}
			if (Fit.Num() == 0) { return false; }
			const int32 At = Fit[RandIndex(Rand, Fit.Num())];
			Shown.Add(From[At]);
			From.RemoveAt(At);
			return true;
		};
		auto Any = [](const FDraftFace&) { return true; };
		if (Round % GDraftRoyalEvery == 0 && Round <= GDraftRoyalEvery * GDraftRoyalRounds) { Take(Royals, Any); }
		if (Run.Deck.Num() > 0)
		{
			const ESuit Main = MainSuit(Run.Deck);
			Take(Numbers, [&Run](const FDraftFace& F) { return Run.Deck.ContainsByPredicate([&F](const FCard& C) { return C.Rank == F.Rank; }); });
			Take(Numbers, [Main](const FDraftFace& F) { return F.Suit == Main; });
		}
		while (Take(Numbers, Any)) {}
		for (int32 i = Shown.Num() - 1; i > 0; --i) { Shown.Swap(i, RandIndex(Rand, i + 1)); }
		// Playtest 5: a Mixed run's cards on show are different decks, slot by slot (five decks: past five on show they come round again).
		const FRunDecks Decks(Run, TEXT("draft"), Round);
		for (int32 i = 0; i < Shown.Num(); ++i) { Run.PickOffer.Add(NewRunCard(Run, Shown[i].Rank, Shown[i].Suit, Decks.For(i, Shown[i].Rank))); }
	}

	/** Playtest 4: the draft by rank's round DraftRound + 1 on show, its rank (GByRankOrder) in each suit you hold fewer than
	 *  GDraftSuitCap of, spades, hearts, diamonds, clubs. Should the cap leave no suit (a cap under 4, late on), the suits you hold
	 *  fewest of: a round is never empty. No chance: the same picks show the same cards. Nothing past the 13th round. */
	static void DealByRank(FRunState& Run)
	{
		Run.PickOffer.Reset();
		const int32 Round = Run.DraftRound + 1;
		if (Round < 1 || Round > GByRankRounds) { return; }
		int32 Held[4] = {};
		for (const FCard& C : Run.Deck) { ++Held[static_cast<int32>(C.Suit) & 3]; }
		const int32 Fewest = FMath::Min(FMath::Min(Held[0], Held[1]), FMath::Min(Held[2], Held[3]));
		const bool bOpen = Fewest < GDraftSuitCap; // a suit still under the cap
		// Playtest 5: in a Mixed run each suit's card is another deck, four of the five a round (picked from the seed and the round), so
		// the 2s to 4s, one monster a deck for every suit, show four different monsters. The Aces and the royals are the royal cards.
		const FRunDecks Decks(Run, TEXT("draft"), Round);
		const int32 Rank = GByRankOrder[Round - 1];
		TArray<int32> Open; // the suits on show: under the cap, else the fewest held
		for (int32 s = 0; s < 4; ++s)
		{
			if (bOpen ? Held[s] < GDraftSuitCap : Held[s] == Fewest) { Open.Add(s); }
		}
		if (GDraftRandomSuits > 0 && Run.Starter == EStarterDeck::Mixed && Rank >= 2 && Rank <= 10 && Open.Num() > 0)
		{
			// Playtest 7 (Justin, 2026-11-26: "randomize the suits a bit ... every card could have a heart, diamond, spade, or club suit so the
			// randomizer could push other cards not just cards in the premade decks"): four different monsters of the rank from any of the five
			// decks, each on a suit drawn from those on show (a suit may come twice; the cap holds, as every one of them is under it). A
			// stream of the seed of its own, so the same picks show the same cards; the row reads spades to clubs.
			TArray<FString> Pool = WarlokMonsters::MonstersOfRank(Rank);
			FRng Rand(Fnv1a(FString::Printf(TEXT("%u:randomsuits:%d"), Run.Seed, Round)));
			for (int32 i = Pool.Num() - 1; i > 0; --i) { Pool.Swap(i, RandIndex(Rand, i + 1)); }
			TArray<TPair<int32, FString>> Shown; // suit, monster
			for (int32 i = 0; i < FMath::Min(4, Pool.Num()); ++i) { Shown.Add({ Open[RandIndex(Rand, Open.Num())], Pool[i] }); }
			Shown.StableSort([](const TPair<int32, FString>& A, const TPair<int32, FString>& B) { return A.Key < B.Key; });
			for (const TPair<int32, FString>& S : Shown) { Run.PickOffer.Add(NewRunMonsterCard(Run, Rank, GAllSuits[S.Key], S.Value)); }
			return;
		}
		for (const int32 s : Open) { Run.PickOffer.Add(NewRunCard(Run, Rank, GAllSuits[s], Decks.For(s, Rank))); }
	}

	/** After a draft pick (or as the run starts): the next round on show, by rank (bByRank) or from the pool, or the map once the
	 *  deck is drafted (or the pool has nothing left to show). */
	static void NextDraftRound(FRunState& Run, bool bByRank)
	{
		Run.PickOffer.Reset();
		if (Run.DraftRound < Run.DraftPicks)
		{
			if (bByRank) { DealByRank(Run); }
			else { DealDraft(Run); }
		}
		if (Run.PickOffer.Num() == 0) { Run.Phase = EPhase::Map; }
	}

	/** The free pick after winning the current table (Q5): GDraftOffer faces of its ranks (WinPickRanks), every suit, a face once,
	 *  from the run seed and the table. */
	static void DealWinPick(FRunState& Run)
	{
		Run.PickOffer.Reset();
		int32 Lo = 0, Hi = 0;
		WinPickRanks(Run.Node, Lo, Hi);
		TArray<FDraftFace> Faces;
		for (const ESuit Suit : GAllSuits)
		{
			for (int32 Rank = Lo; Rank <= Hi; ++Rank) { Faces.Add({ Rank, Suit }); }
		}
		FRng Rand(Mix(Run.Seed, GWinPickSalt + static_cast<uint32>(Run.Node)));
		const FRunDecks Decks(Run, TEXT("free pick"), Run.Node); // Playtest 5: a Mixed run's are different decks
		for (int32 i = 0; i < OfferSize() && Faces.Num() > 0; ++i)
		{
			const int32 At = RandIndex(Rand, Faces.Num());
			Run.PickOffer.Add(NewRunCard(Run, Faces[At].Rank, Faces[At].Suit, Decks.For(i, Faces[At].Rank)));
			Faces.RemoveAt(At);
		}
	}

	WarlokMonsters::EDeck MonsterDeckOf(EStarterDeck Deck)
	{
		switch (Deck)
		{
		case EStarterDeck::Samurai: return WarlokMonsters::EDeck::Samurai;
		case EStarterDeck::Dragons: return WarlokMonsters::EDeck::Dragons;
		case EStarterDeck::Arcane:  return WarlokMonsters::EDeck::Arcane;
		case EStarterDeck::Undead:  return WarlokMonsters::EDeck::Undead;
		case EStarterDeck::Golems:  return WarlokMonsters::EDeck::Golems;
		default:                    return WarlokMonsters::EDeck::None; // the classic decks; Mixed: each card its own (FRunDecks)
		}
	}

	TArray<EStarterDeck> PlayerStarterDecks()
	{
		return { EStarterDeck::Dragons, EStarterDeck::Samurai, EStarterDeck::Arcane, EStarterDeck::Undead, EStarterDeck::Golems };
	}

	FString StarterDeckName(EStarterDeck Deck)
	{
		if (MonsterDeckOf(Deck) != WarlokMonsters::EDeck::None) { return WarlokMonsters::DeckName(MonsterDeckOf(Deck)); }
		switch (Deck)
		{
		case EStarterDeck::TwinSuits: return TEXT("Twin Suits");
		case EStarterDeck::LowCourt:  return TEXT("Low Court");
		case EStarterDeck::RooksWall: return TEXT("Rook's Wall");
		case EStarterDeck::BlackSuits: return TEXT("Black Suits");
		case EStarterDeck::HouseEdge: return TEXT("House Edge");
		case EStarterDeck::Mixed:     return TEXT("Mixed"); // Playtest 5: "MIXED \u00B7 DRAFT 7 / 13 \u00B7 100 CHIPS"
		default:                      return TEXT("House Standard");
		}
	}

	FString StarterDeckBlurb(EStarterDeck Deck)
	{
		switch (Deck)
		{
		case EStarterDeck::TwinSuits: return TEXT("Red suits, every card twice: easy flushes.");
		case EStarterDeck::LowCourt:  return TEXT("Seven of each 2-8, three royals: easy pairs.");
		case EStarterDeck::RooksWall: return TEXT("2-8 behind a wall of traps and heals.");
		case EStarterDeck::BlackSuits: return TEXT("Black suits, every card twice: easy flushes.");
		case EStarterDeck::HouseEdge: return TEXT("Every number and sixteen traps: mind your step.");
		case EStarterDeck::Samurai:   return TEXT("The full 52 as samurai, from Ashigaru Recruit to Crimson Warlord.");
		case EStarterDeck::Dragons:   return TEXT("The full 52 as dragons, from Dragon Hatchling to the Wyrm Emperors.");
		case EStarterDeck::Arcane:    return TEXT("The full 52 as spellcasters, from Apprentice Mage to Inferno Arch-Wizard.");
		case EStarterDeck::Undead:    return TEXT("The full 52 as the undead, from Bone Sprite to Lich King of Storms.");
		case EStarterDeck::Golems:    return TEXT("The full 52 as golems, from Pebble Sprite to Volcano Colossus.");
		case EStarterDeck::Mixed:     return TEXT("Cards from all five decks in one: samurai, dragons, wizards, the undead and golems.");
		default:                      return TEXT("The full 52: every rank, every suit.");
		}
	}

	FString StarterDeckLook(EStarterDeck Deck)
	{
		switch (Deck)
		{
		case EStarterDeck::Samurai: return TEXT("WARRIORS IN RED LACQUER");
		case EStarterDeck::Dragons: return TEXT("SCALES AND FIRE");
		case EStarterDeck::Arcane:  return TEXT("MAGES AND STARLIGHT");
		case EStarterDeck::Undead:  return TEXT("BONE AND SHADOW");
		case EStarterDeck::Golems:  return TEXT("STONE AND FORGE");
		case EStarterDeck::Mixed:   return TEXT("ALL FIVE DECKS, CARD BY CARD");
		default:                    return StarterDeckBlurb(Deck).ToUpper();
		}
	}

	/** The (rank, suit) list of a themed 52-card deck; Standard is the plain 52. */
	static TArray<TPair<int32, ESuit>> DeckRecipe(EStarterDeck Deck)
	{
		TArray<TPair<int32, ESuit>> Out;
		if (Deck == EStarterDeck::TwinSuits)
		{
			// 52 = 13 ranks x (hearts, diamonds) x 2 copies.
			for (int32 Copy = 0; Copy < 2; ++Copy)
			{
				for (const ESuit S : { ESuit::H, ESuit::D })
				{
					for (int32 Rank = 2; Rank <= 14; ++Rank) { Out.Add({ Rank, S }); }
				}
			}
		}
		else if (Deck == EStarterDeck::BlackSuits)
		{
			// 52 = 13 ranks x (spades, clubs) x 2 copies.
			for (int32 Copy = 0; Copy < 2; ++Copy)
			{
				for (const ESuit S : { ESuit::S, ESuit::C })
				{
					for (int32 Rank = 2; Rank <= 14; ++Rank) { Out.Add({ Rank, S }); }
				}
			}
		}
		else if (Deck == EStarterDeck::RooksWall)
		{
			// 52 = 2-8 in all four suits (28) + a suit's J, A, two Qs (heals) and two Ks (traps) (24): small monsters behind
			// a wall of traps and heals. AI vs AI it plays about like the House Standard (RivalDeckStrengthReport).
			for (const ESuit S : GAllSuits)
			{
				for (int32 Rank = 2; Rank <= 8; ++Rank) { Out.Add({ Rank, S }); }
				for (const int32 Rank : { 11, 12, 12, 13, 13, 14 }) { Out.Add({ Rank, S }); }
			}
		}
		else if (Deck == EStarterDeck::HouseEdge)
		{
			// 52 = 2-10 in all four suits (36) + four traps (K) a suit (16): the croupier always has a trap set.
			for (const ESuit S : GAllSuits)
			{
				for (int32 Rank = 2; Rank <= 10; ++Rank) { Out.Add({ Rank, S }); }
				for (int32 k = 0; k < 4; ++k) { Out.Add({ 13, S }); }
			}
		}
		else if (Deck == EStarterDeck::LowCourt)
		{
			// 52 = 2-8 in all four suits (28) + 2-8 again in spades, hearts and diamonds (21) + J clubs, Q hearts, K spades.
			for (const ESuit S : { ESuit::S, ESuit::H, ESuit::D, ESuit::C })
			{
				for (int32 Rank = 2; Rank <= 8; ++Rank) { Out.Add({ Rank, S }); }
			}
			for (const ESuit S : { ESuit::S, ESuit::H, ESuit::D })
			{
				for (int32 Rank = 2; Rank <= 8; ++Rank) { Out.Add({ Rank, S }); }
			}
			Out.Add({ 11, ESuit::C });
			Out.Add({ 12, ESuit::H });
			Out.Add({ 13, ESuit::S });
		}
		else
		{
			for (const ESuit S : GAllSuits)
			{
				for (int32 Rank = 2; Rank <= 14; ++Rank) { Out.Add({ Rank, S }); }
			}
		}
		return Out;
	}

	FRunState StartRun(uint32 Seed, EStarterDeck Deck)
	{
		FRunState Run;
		Run.Seed = Seed;
		Run.Phase = EPhase::Map;
		Run.Starter = Deck;
		if (const int32 Picks = StartDraftPicks(); Picks > 0)
		{
			// Run v2 §2.1 (Justin, Playtest 3: "when you start the game you are given like 4 cards at a time to choose from till you
			// hit 15 then the game starts"): the deck is drafted; the starter deck gives its cards their monsters' look. Playtest 4
			// (GDraftByRank): 13 picks, one of each rank.
			Run.Phase = EPhase::Draft;
			Run.DraftPicks = Picks;
			Run.Tokens = StartTokens();
			NextDraftRound(Run, GDraftByRank > 0);
			return Run;
		}
		if (Deck == EStarterDeck::Standard)
		{
			Run.Deck = MakeDeck(TEXT("p0"));
		}
		else
		{
			// The deck's recipe in its own look (FRunDecks: the run's own deck). Playtest 5: Mixed is the House Standard's 52, each rank's
			// four suits in four different decks (the seed picks them a rank at a time, as a draft round by rank shows them).
			for (const TPair<int32, ESuit>& RS : DeckRecipe(Deck))
			{
				const WarlokMonsters::EDeck Look = FRunDecks(Run, TEXT("start"), RS.Key).For(static_cast<int32>(RS.Value) & 3, RS.Key);
				Run.Deck.Add(NewRunCard(Run, RS.Key, RS.Value, Look));
			}
		}
		Run.Tokens = StartTokens();
		return Run;
	}

	const FRunNode& CurrentNode(const FRunState& Run) { return GetNode(Run.Node); }

	void EnterNode(FRunState& Run)
	{
		if (Run.Phase != EPhase::Map) { return; }
		Run.Phase = CurrentNode(Run).bBoss ? EPhase::Dialogue : EPhase::Duel;
	}

	void FinishDialogue(FRunState& Run)
	{
		if (Run.Phase == EPhase::Dialogue) { Run.Phase = EPhase::Duel; }
	}

	uint32 DuelSeed(const FRunState& Run) { return Mix(Run.Seed, 1 + Run.Node) & 0x7fffffffu; }

	// Oct 24 2026 (overnight; Justin: "expand out to more cards and decks"): each rival plays a themed deck, built like
	// the starter decks (PLACEHOLDER pairing in GNodes).
	EStarterDeck RivalDeckKind(int32 NodeIndex) { return GetNode(NodeIndex).Deck; }

	// Oct 24 2026 (overnight, "expand to more levels"): a holder's table has two boards; the run seed picks one.
	FString NodeMapId(const FRunState& Run)
	{
		const FRunNode& N = CurrentNode(Run);
		return (N.AltMapId && (Mix(Run.Seed, 300 + Run.Node) & 1u)) ? FString(N.AltMapId) : FString(N.MapId);
	}

	TArray<FCard> ThemedDeck(EStarterDeck Kind, const FString& Prefix)
	{
		if (Kind == EStarterDeck::Standard) { return MakeDeck(Prefix); }
		TArray<FCard> Deck;
		TMap<FString, int32> Seen;
		for (const TPair<int32, ESuit>& RS : DeckRecipe(Kind))
		{
			const FString Label = FString::Printf(TEXT("%s%c"), *RankLabel(RS.Key), SuitLetter(RS.Value));
			const int32 Copy = Seen.FindOrAdd(Label)++;
			const FString Id = Copy > 0 ? FString::Printf(TEXT("%s-%s%c"), *Prefix, *Label, TCHAR('a' + Copy)) : FString::Printf(TEXT("%s-%s"), *Prefix, *Label); // a 2nd copy: p1-7Hb
			Deck.Add(MakeCard(Id, RS.Key, RS.Value));
		}
		return Deck;
	}

	WarlokMonsters::EDeck RivalMonsterDeck(const FRunState& Run, int32 NodeIndex)
	{
		// Mira mirrors your deck (WarlokMonsters::RivalDeck). Playtest 5: a Mixed run has none of its own, so she plays one monster deck,
		// the first of the five in the seed's order for her (any of them, the court's Samurai included).
		const WarlokMonsters::EDeck Mine = Run.Starter == EStarterDeck::Mixed ? FRunDecks(Run, TEXT("mira"), 0).Order[0] : MonsterDeckOf(Run.Starter);
		return WarlokMonsters::RivalDeck(GetNode(NodeIndex).Id, Mine);
	}

	/** GRivalDraft: the suit of the rival's next card, at random from those its deck holds fewer than GDraftSuitCap of. With none under
	 *  the cap (a cap under 4, or more cards than four caps hold), it comes from those the deck holds fewest of, as the draft by rank
	 *  shows them (DealByRank). One roll whatever is open, so a cap never moves the ranks drawn after it. */
	static ESuit RivalDraftSuit(FRng& Rand, const int32 (&Held)[4])
	{
		const int32 Fewest = FMath::Min(FMath::Min(Held[0], Held[1]), FMath::Min(Held[2], Held[3]));
		const bool bOpen = Fewest < GDraftSuitCap; // a suit still under the cap
		TArray<int32> Open;
		for (int32 s = 0; s < 4; ++s)
		{
			if (bOpen ? Held[s] < GDraftSuitCap : Held[s] == Fewest) { Open.Add(s); }
		}
		return GAllSuits[Open[RandIndex(Rand, Open.Num())]];
	}

	/** GRivalDraft (Justin, 2026-11-26: "The enemy deck needs to be balanced closer to the rules we changed"): the deck of the rival at
	 *  this table, built by the player's rules. First come the 13 the draft by rank deals the player, one of each rank in its order (A,
	 *  2 ... K). Then a card for each table before this one, with a rank from the free pick that table gives the player (WinPickRanks).
	 *  Each card's suit comes from RivalDraftSuit. Number cards wear the rival's monster deck, the deck's own monster for the rank and
	 *  suit; royals are the plain royal cards. The ids are ThemedDeck's: "p1.sam-7H", a second copy "p1.sam-7Hb". Only the run seed and
	 *  the table choose (a stream of its own), so the map's preload, the duel, a save brought back and SimulateRun meet the same deck. */
	static TArray<FCard> RivalDraftDeck(const FRunState& Run, int32 NodeIndex)
	{
		const int32 Node = FMath::Clamp(NodeIndex, 0, NumNodes() - 1);
		const FString NumberOwner = WarlokMonsters::IdPrefix(TEXT("p1"), RivalMonsterDeck(Run, Node)); // "p1.sam"; Mira against a classic deck "p1"
		const FString RoyalOwner = WarlokMonsters::IdPrefix(TEXT("p1"), WarlokMonsters::EDeck::None);  // "p1"
		FRng Rand(Fnv1a(FString::Printf(TEXT("%u:rivaldraft:%d"), Run.Seed, Node)));
		TArray<FCard> Deck;
		TMap<FString, int32> Copies; // the cards of an id so far: the second is "...b"
		int32 Held[4] = {};
		for (int32 i = 0; i < GByRankRounds + Node; ++i)
		{
			int32 Rank = 0;
			if (i < GByRankRounds) { Rank = GByRankOrder[i]; }
			else
			{
				int32 Lo = 0, Hi = 0;
				WinPickRanks(i - GByRankRounds, Lo, Hi); // the free pick after the table before: 4-9, 5-10, then 6 to the Ace
				Rank = Lo + RandIndex(Rand, Hi - Lo + 1);
			}
			const ESuit Suit = RivalDraftSuit(Rand, Held);
			++Held[static_cast<int32>(Suit) & 3];
			const bool bNumber = Rank >= 2 && Rank <= 10; // WarlokCore::IsNumber
			const FString Base = FString::Printf(TEXT("%s-%s%c"), bNumber ? *NumberOwner : *RoyalOwner, *RankLabel(Rank), SuitLetter(Suit));
			const int32 Copy = Copies.FindOrAdd(Base)++;
			Deck.Add(MakeCard(Copy > 0 ? FString::Printf(TEXT("%s%c"), *Base, TCHAR('a' + Copy)) : Base, Rank, Suit));
		}
		return Deck;
	}

	// Oct 26: each court rival's cards are their monster deck (WarlokMonsters::RivalDeck); the card mix is unchanged.
	// Run v2 §2.5: cut to the table's size (GRivalDeckSizes; empty, today: the full deck). GRivalDraft: the player's rules' deck, uncut.
	TArray<FCard> RivalDeck(const FRunState& Run)
	{
		if (GRivalDraft > 0) { return RivalDraftDeck(Run, Run.Node); }
		return CutDeck(ThemedDeck(RivalDeckKind(Run.Node), WarlokMonsters::IdPrefix(TEXT("p1"), RivalMonsterDeck(Run, Run.Node))), RivalDeckSize(Run.Node));
	}

	TArray<FCard> CutDeck(const TArray<FCard>& Deck, int32 Keep)
	{
		if (Keep <= 0 || Keep >= Deck.Num()) { return Deck; }
		TArray<int32> Order;
		for (int32 i = 0; i < Deck.Num(); ++i) { Order.Add(i); }
		Order.Sort([&Deck](int32 A, int32 B)
		{
			const FCard& X = Deck[A];
			const FCard& Y = Deck[B];
			if (X.Rank != Y.Rank) { return X.Rank < Y.Rank; }
			if (X.Suit != Y.Suit) { return static_cast<int32>(X.Suit) < static_cast<int32>(Y.Suit); } // S, H, D, C
			return A < B;
		});
		TArray<bool> bKept;
		bKept.Init(false, Deck.Num());
		for (int32 i = 0; i < Keep; ++i) { bKept[Order[i]] = true; }
		TArray<FCard> Out;
		Out.Reserve(Keep);
		for (int32 i = 0; i < Deck.Num(); ++i)
		{
			if (bKept[i]) { Out.Add(Deck[i]); }
		}
		return Out;
	}

	FState MakeDuel(const FRunState& Run)
	{
		FState S = NewGameWithDecks(DuelSeed(Run), NodeMapId(Run), Run.Deck, RivalDeck(Run));
		// Justin, Oct 30 2026: your tokens are your LP (a heal restores up to them); the rival starts every table on GStartLP.
		WarlokCore::FPlayer& Me = S.Players[0];
		Me.LP = Me.MaxLP = FMath::Max(1, Run.Tokens);
		ApplyTalismans(Run, S);
		ApplyRivalSkill(Run, S);
		return S;
	}

	void ApplyRivalSkill(const FRunState& Run, FState& S) { S.Players[1].AISkill = RivalSkill(Run.Node); }

	void ApplyTalismans(const FRunState& Run, FState& S)
	{
		WarlokCore::FPlayer& Me = S.Players[0];
		for (const ETalisman T : Run.Talismans)
		{
			switch (T)
			{
			case ETalisman::LacquerWard: Me.Perks.LeaderGuard += GLacquerGuard; break;
			case ETalisman::LuckyThread: Me.Perks.bLastStand = true; break;
			case ETalisman::DeepPocket:
				if (Me.Deck.Num() > 0) { Me.Hand.Add(Me.Deck[0]); Me.Deck.RemoveAt(0); } // the 6th card, off the top
				break;
			default:
				if (BannerElement(T) != EElement::None) { Me.Perks.ElementBonus[static_cast<int32>(BannerElement(T))] += GBannerBonus; }
				break; // the House Marker and the Croupier's Wink work at the cashier
			}
		}
	}

	FWinnings Winnings(const FRunState& Run, const FState& Final)
	{
		FWinnings W;
		W.LPLeft = FMath::Max(1, Final.Players[0].LP);
		W.Bounty = BountyFor(Run, Run.Node);
		return W;
	}

	void RecordDuel(FRunState& Run, const FState& Final, int32 PlayerFusions, int32 PlayerBestHand)
	{
		if (Run.Phase != EPhase::Duel) { return; }
		Run.TotalTurns += Final.Turn;
		Run.Fusions += PlayerFusions;
		Run.BestHand = FMath::Max(Run.BestHand, PlayerBestHand);
		if (Final.Winner != 0)
		{
			Run.Tokens = FMath::Max(0, Final.Players[0].LP);
			Run.Phase = EPhase::Defeat; // loss screen TBD: the existing DEFEAT panel
			return;
		}
		++Run.DuelsWon;
		// Justin, Oct 30 2026: "tokens that you just won from your last duel": the LP you finish on, plus the table's bounty.
		const FWinnings Won = Winnings(Run, Final);
		Run.LastLPLeft = Won.LPLeft;
		Run.LastBounty = Won.Bounty;
		Run.Tokens = Won.Tokens();
		if (CurrentNode(Run).bBoss)
		{
			Run.Phase = EPhase::Summary;
			return;
		}
		// "Cashier replaces it": no free pick; everything costs tokens. Run v2 (Q5, GWinPick 1): "A free pick of 1 of 4, then the
		// cashier" (PickCard opens it).
		Run.Rerolls = 0;
		if (GWinPick > 0)
		{
			DealWinPick(Run);
			if (Run.PickOffer.Num() > 0)
			{
				Run.Phase = EPhase::Reward;
				return;
			}
		}
		OpenCashier(Run);
	}

	bool PickCard(FRunState& Run, int32 Index)
	{
		if ((Run.Phase != EPhase::Draft && Run.Phase != EPhase::Reward) || !Run.PickOffer.IsValidIndex(Index)) { return false; }
		const bool bByRank = DraftsByRank(Run); // the draft this run began as, read before the pick changes what's on show
		Run.Deck.Add(Run.PickOffer[Index]);
		Run.PickOffer.Reset();
		if (Run.Phase == EPhase::Draft)
		{
			++Run.DraftRound;
			NextDraftRound(Run, bByRank);
		}
		else
		{
			OpenCashier(Run); // the cashier exactly as a win opens it today
		}
		return true;
	}

	int32 DraftRoundOnShow(const FRunState& Run) { return Run.Phase == EPhase::Draft ? Run.DraftRound + 1 : 0; }

	int32 DraftLength(const FRunState& Run) { return Run.DraftPicks; }

	int32 StartDraftPicks()
	{
		if (GStartDeck < 1 || GStartDeck >= 52) { return 0; }
		return GDraftByRank > 0 ? GByRankRounds : GStartDeck; // Playtest 4: "1 of each", whatever GStartDeck says
	}

	bool DraftsByRank(const FRunState& Run)
	{
		// The draft's first card: its first pick, or before it the first on show (the Aces, by rank; never an Ace otherwise).
		const TArray<FCard>& Drafted = Run.Deck.Num() > 0 ? Run.Deck : Run.PickOffer;
		return Run.Phase == EPhase::Draft && Drafted.Num() > 0 && Drafted[0].Rank == GByRankOrder[0];
	}

	FString PickLabel(const FRunState& Run)
	{
		if (Run.Phase == EPhase::Draft) { return FString::Printf(TEXT("PICK 1 \u00B7 %d / %d"), DraftRoundOnShow(Run), DraftLength(Run)); }
		if (Run.Phase == EPhase::Reward) { return FString(TEXT("PICK 1 \u00B7 FREE")); }
		return FString();
	}

	void WinPickRanks(int32 NodeIndex, int32& OutLo, int32& OutHi)
	{
		const int32 N = FMath::Clamp(NodeIndex, 0, NumNodes() - 1);
		OutLo = N == 0 ? 4 : (N == 1 ? 5 : 6);
		OutHi = N == 0 ? 9 : (N == 1 ? 10 : 14);
	}

	/** Pays a price at the cashier, keeping at least 1 token; false if it can't. */
	static bool Pay(FRunState& Run, int32 Price)
	{
		if (Run.Phase != EPhase::Shop || !CanAfford(Run, Price)) { return false; }
		Run.Tokens -= Price;
		Run.TokensSpent += Price;
		return true;
	}

	bool BuyOffer(FRunState& Run, int32 Index)
	{
		if (Run.Phase != EPhase::Shop || !Run.Offers.IsValidIndex(Index)) { return false; }
		FOffer& O = Run.Offers[Index];
		if (O.bSold || !Pay(Run, PriceOf(Run, O.Price))) { return false; }
		O.bSold = true;
		Run.Deck.Add(O.Card);
		++Run.CardsBought;
		return true;
	}

	bool BuyTalisman(FRunState& Run, int32 Slot)
	{
		ETalisman& Offer = Slot == 1 ? Run.TalismanOffer2 : Run.TalismanOffer;
		bool& bSold = Slot == 1 ? Run.bTalisman2Sold : Run.bTalismanSold;
		if (Run.Phase != EPhase::Shop || Offer == ETalisman::None || bSold || Run.Talismans.Num() >= MaxTalismans || HasTalisman(Run, Offer)
			|| !Pay(Run, PriceOf(Run, TalismanBasePrice(Offer), true)))
		{
			return false;
		}
		bSold = true;
		Run.Talismans.Add(Offer);
		return true;
	}

	bool CanBurn(const FRunState& Run)
	{
		return Run.Phase == EPhase::Shop && Run.BurnNode != Run.Node && CanAfford(Run, PriceOf(Run, BurnPrice())) && Run.Deck.Num() > GBurnAbove;
	}

	bool BurnCard(FRunState& Run, ESuit Suit, int32 Rank)
	{
		if (!CanBurn(Run)) { return false; }
		const int32 At = Run.Deck.IndexOfByPredicate([Suit, Rank](const FCard& C) { return C.Suit == Suit && C.Rank == Rank; });
		if (At == INDEX_NONE) { return false; }
		Run.Deck.RemoveAt(At);
		Pay(Run, PriceOf(Run, BurnPrice()));
		Run.BurnNode = Run.Node;
		++Run.CardsBurned;
		return true;
	}

	bool BuyPack(FRunState& Run, int32 Index)
	{
		if (Run.Phase != EPhase::Shop || !Run.Packs.IsValidIndex(Index)) { return false; }
		FPack& P = Run.Packs[Index];
		if (P.bSold || !Pay(Run, PriceOf(Run, P.Price))) { return false; }
		P.bSold = true;
		Run.Deck.Append(P.Cards);
		Run.CardsBought += P.Cards.Num();
		return true;
	}

	FString PackKind(const FPack& Pack)
	{
		const int32 N = Pack.Cards.Num();
		if (N == 0) { return FString(); }
		bool bRank = true, bSuit = true;
		for (const FCard& C : Pack.Cards) { bRank &= C.Rank == Pack.Cards[0].Rank; bSuit &= C.Suit == Pack.Cards[0].Suit; }
		const TCHAR* Count = N == 2 ? TEXT("TWO") : (N == 3 ? TEXT("THREE") : TEXT("SOME"));
		// The suit first: a suit pack's three ranks can match by chance; a pair pack's two suits never do.
		if (bSuit) { return FString::Printf(TEXT("%s OF ONE SUIT"), Count); }
		if (bRank) { return FString::Printf(TEXT("%s OF ONE RANK \u00B7 A PAIR"), Count); }
		return FString::Printf(TEXT("%d CARDS"), N);
	}

	bool Reroll(FRunState& Run)
	{
		if (!Pay(Run, PriceOf(Run, GRerollPrice))) { return false; }
		++Run.Rerolls;
		TArray<FPack> KeepPacks = Run.Packs; // a reroll refreshes the card slots only (the packs and the talisman stay)
		MakeShop(Run);
		if (ShopGoods())
		{
			// Playtest 13: there are no card slots, so a reroll deals what is still for sale again: new sealed packs in place of the
			// unsold ones (a sold pack stays sold) and new talismans in the unsold slots.
			for (int32 i = 0; i < Run.Packs.Num() && i < KeepPacks.Num(); ++i) { if (KeepPacks[i].bSold) { Run.Packs[i] = KeepPacks[i]; } }
			MakeTalismanOffers(Run);
			return true;
		}
		Run.Packs = KeepPacks;
		return true;
	}

	void LeaveShop(FRunState& Run)
	{
		if (Run.Phase != EPhase::Shop) { return; }
		Run.Node = FMath::Min(Run.Node + 1, NumNodes() - 1);
		Run.Offers.Reset();
		Run.Packs.Reset();
		Run.TalismanOffer = ETalisman::None;
		Run.bTalismanSold = false;
		Run.TalismanOffer2 = ETalisman::None;
		Run.bTalisman2Sold = false;
		Run.Phase = EPhase::Map;
	}

	FString PhaseName(EPhase Phase)
	{
		switch (Phase)
		{
		case EPhase::Title:    return TEXT("Title");
		case EPhase::Map:      return TEXT("Map");
		case EPhase::Dialogue: return TEXT("Dialogue");
		case EPhase::Duel:     return TEXT("Duel");
		case EPhase::Shop:     return TEXT("Shop");
		case EPhase::Summary:  return TEXT("Summary");
		case EPhase::Defeat:   return TEXT("Defeat");
		case EPhase::Draft:    return TEXT("Draft");
		case EPhase::Reward:   return TEXT("Reward");
		default:               return TEXT("?");
		}
	}

	FString CardTitle(const FCard& Card)
	{
		if (IsRoyal(Card))
		{
			return FString::Printf(TEXT("%s  %s  (%s)"), *CardLabel(Card), *RoyalCardName(Card), *RoyalSpellName(Card.Rank)); // Phase F5
		}
		const FString Moves = GChessMoveSets ? TEXT("  ") + MoveSetLabel(CardMoveSet(Card)) : FString(); // strict DotR: every monster moves alike
		return FString::Printf(TEXT("%s  %s  %d/%d%s"), *CardLabel(Card), *MonsterName(Card), MonsterAtk(Card), MonsterDef(Card), *Moves);
	}

	int32 AutoReserve() { return GStartLP; }

	bool AutoShopNext(FRunState& Run)
	{
		// Only what keeps the reserve (a duel's chips) for the next table: the packs, then the talisman, then the cards.
		auto Keeps = [&Run](int32 Price) { return Run.Tokens - Price >= AutoReserve(); };
		for (int32 i = 0; i < Run.Packs.Num(); ++i)
		{
			if (!Run.Packs[i].bSold && Keeps(PriceOf(Run, Run.Packs[i].Price))) { return BuyPack(Run, i); }
		}
		if (Run.TalismanOffer != ETalisman::None && !Run.bTalismanSold && Keeps(PriceOf(Run, TalismanBasePrice(Run.TalismanOffer), true)))
		{
			return BuyTalisman(Run);
		}
		if (Run.TalismanOffer2 != ETalisman::None && !Run.bTalisman2Sold && Keeps(PriceOf(Run, TalismanBasePrice(Run.TalismanOffer2), true)))
		{
			return BuyTalisman(Run, 1); // Playtest 13: the second power-up
		}
		for (int32 i = 0; i < Run.Offers.Num(); ++i)
		{
			if (!Run.Offers[i].bSold && Keeps(PriceOf(Run, Run.Offers[i].Price))) { return BuyOffer(Run, i); }
		}
		return false;
	}

	void AutoShop(FRunState& Run)
	{
		for (int32 Guard = 0; Guard < 16 && AutoShopNext(Run); ++Guard) {}
	}

	/** Playtest 4: the draft by rank's auto pick, the suit the deck holds most while it holds fewer than GDraftSuitCap of it (toward
	 *  a flush; a flush is 5 of a suit, so with the cap at 4 it needs a card the run adds later), ties spades, hearts, diamonds,
	 *  clubs wherever they show. A suit at the cap (on show only when none is under it) scores below an empty one. */
	static int32 ByRankPickIndex(const FRunState& Run)
	{
		int32 Held[4] = {};
		for (const FCard& C : Run.Deck) { ++Held[static_cast<int32>(C.Suit) & 3]; }
		auto Score = [&Held](const FCard& C) { const int32 N = Held[static_cast<int32>(C.Suit) & 3]; return N < GDraftSuitCap ? N : -1; };
		int32 Best = 0;
		for (int32 i = 1; i < Run.PickOffer.Num(); ++i)
		{
			const int32 ScoreI = Score(Run.PickOffer[i]), ScoreBest = Score(Run.PickOffer[Best]);
			const bool bFirstSuit = static_cast<int32>(Run.PickOffer[i].Suit) < static_cast<int32>(Run.PickOffer[Best].Suit);
			if (ScoreI > ScoreBest || (ScoreI == ScoreBest && bFirstSuit)) { Best = i; }
		}
		return Best;
	}

	int32 AutoPickIndex(const FRunState& Run)
	{
		if ((Run.Phase != EPhase::Draft && Run.Phase != EPhase::Reward) || Run.PickOffer.Num() == 0) { return INDEX_NONE; }
		if (DraftsByRank(Run)) { return ByRankPickIndex(Run); }
		// The web's draftDeck picker: "A sensible drafter, not a greedy one: a royal is worth having, a pair is worth more than a
		// third of a kind and a fourth is worth nothing, the main suit a little, a higher rank a little."
		const ESuit Main = MainSuit(Run.Deck);
		auto Score = [&Run, Main](const FCard& C)
		{
			int32 Same = 0;
			for (const FCard& D : Run.Deck) { Same += D.Rank == C.Rank ? 1 : 0; }
			return (IsRoyal(C) ? 5.0 : 0.0) + (Same == 1 ? 6.0 : (Same == 2 ? 3.0 : (Same >= 3 ? -2.0 : 0.0)))
				+ (Run.Deck.Num() > 0 && C.Suit == Main ? 2.0 : 0.0) + (IsRoyal(C) ? 0.0 : (C.Rank - 2) * 0.6);
		};
		int32 Best = 0;
		for (int32 i = 1; i < Run.PickOffer.Num(); ++i)
		{
			if (Score(Run.PickOffer[i]) > Score(Run.PickOffer[Best])) { Best = i; }
		}
		return Best;
	}

	bool AutoPick(FRunState& Run) { return PickCard(Run, AutoPickIndex(Run)); }

	FRunSim SimulateRun(uint32 Seed)
	{
		// Playtest 5: with GMixedDecks on a run is Mixed, as the autoplay starts it (no deck pick).
		return SimulateRunFrom(StartRun(Seed, GMixedDecks > 0 ? EStarterDeck::Mixed : EStarterDeck::Standard));
	}

	FRunSim SimulateRunFrom(FRunState Run)
	{
		FRunSim Sim;
		for (int32 Guard = 0; Guard < 64; ++Guard)
		{
			if (Run.Phase == EPhase::Draft) { while (Run.Phase == EPhase::Draft && AutoPick(Run)) {} } // run v2: every pick, one step
			else if (Run.Phase == EPhase::Map) { EnterNode(Run); }
			else if (Run.Phase == EPhase::Dialogue) { FinishDialogue(Run); }
			else if (Run.Phase == EPhase::Duel)
			{
				int32 Fusions = 0;
				int32 Best = -1;
				FState Final;
				const FState Start = MakeDuel(Run);
				FState Cur = Start;
				SimulateAIGameFrom(Start, [&](const FState& Before, const FAction&, const FResult& R)
				{
					for (const WarlokCore::FEvent& E : R.Events)
					{
						if (E.Kind == EEventKind::Fusion && Before.Current == 0) { ++Fusions; Best = FMath::Max(Best, static_cast<int32>(E.Hand)); }
					}
					Cur = R.State;
				});
				if (Run.Node < 8) { Sim.DuelTurns[Run.Node] = Cur.Turn; }
				RecordDuel(Run, Cur, Fusions, Best);
				if (Run.Phase != EPhase::Defeat) { ++Sim.NodesCleared; }
			}
			else if (Run.Phase == EPhase::Reward) { AutoPick(Run); } // run v2: the free pick, then the cashier
			else if (Run.Phase == EPhase::Shop) { AutoShop(Run); LeaveShop(Run); }
			else { break; }
		}
		Sim.EndPhase = Run.Phase;
		Sim.bWon = Run.Phase == EPhase::Summary;
		Sim.Tokens = Run.Tokens;
		Sim.Talismans = Run.Talismans.Num();
		Sim.DeckSize = Run.Deck.Num();
		Sim.Fusions = Run.Fusions;
		TSet<int32> Decks;
		for (const FCard& C : Run.Deck)
		{
			if (WarlokMonsters::DeckOfCard(C) != WarlokMonsters::EDeck::None) { Decks.Add(static_cast<int32>(WarlokMonsters::DeckOfCard(C))); }
		}
		Sim.MonsterDecks = Decks.Num();
		return Sim;
	}
}
