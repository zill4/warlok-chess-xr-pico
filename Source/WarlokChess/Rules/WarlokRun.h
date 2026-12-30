// Copyright Epic Games, Inc. All Rights Reserved.
//
// Backlog D: the roguelike run loop (title -> map -> duel -> the cashier -> ... -> boss dialogue -> duel -> summary),
// as plain deterministic C++ on top of the rules core, so it is unit-testable (Warlok.Core.Run.*) and the UE widgets
// only present it. EVERYTHING in the placeholder table at the top of WarlokRun.cpp is a PLACEHOLDER pending Justin
// (run length/branching, rivals, economy, shop contents, reward pool) -- see the Backlog "Placeholders to review".
// Run v2 (docs/RUN_V2_PLAN.md in warlok-chess-web, Justin 2026-11-25: "Use your picks"), behind switches that default to
// today's run: title -> the draft -> map -> duel -> a free pick -> the cashier -> ... (Warlok.Core.RunV2.Run.*). Playtest 4
// (2026-11-26): the draft by rank, one card of each rank A to K, 1 of 4 suits a round (GDraftByRank; Warlok.Core.RunV2.Run.ByRank*).
// Playtest 5 (2026-11-26): no deck pick, every card the run makes in its own monster deck (GMixedDecks; Warlok.Core.RunV2.Run.Mixed*).
// Justin, 2026-11-26 ("The enemy deck needs to be balanced closer to the rules we changed"): the rivals draft their decks by the player's
// rules, one of each A to K and a card a table (GRivalDraft; Warlok.Core.RunV2.Run.RivalDraft*).

#pragma once

#include "WarlokRulesCore.h"
#include "WarlokMonsterDecks.h"

namespace WarlokRun
{
	using WarlokCore::FCard;

	/** Phase 3 starter decks (Justin, 2026-10-22). Standard = the 52-card deck; TwinSuits = hearts + diamonds only,
	 *  every card twice (flushes); LowCourt = extra 2-8s and only three royals (pairs, trips, full houses).
	 *  Oct 24 (overnight, "more cards and decks"): three more themed decks the court rivals play. RooksWall = 2-8 behind
	 *  traps and heals (two Q and two K a suit, one J and one A); BlackSuits = spades + clubs only, every card twice;
	 *  HouseEdge = 2-10 and four traps (K) a suit. All 52 cards. */
	enum class EStarterDeck : uint8 { Standard, TwinSuits, LowCourt, RooksWall, BlackSuits, HouseEdge,
		// Oct 26 2026 (Justin): the five monster decks. The full 52 like the House Standard; every number card is one of
		// the deck's 21 monsters (WarlokMonsters). Presentation only.
		Samurai, Dragons, Arcane, Undead, Golems,
		// Playtest 5 (Justin, 2026-11-26: "we just mix cards from all decks"; GMixedDecks): no monster deck of its own. Each number
		// card the run makes wears one of the five, picked from the run seed where the card is made; its royals are the plain royal
		// cards. Last, so a saved Starter keeps its number.
		Mixed };
	constexpr int32 NumStarterDecks = 12;
	/** The monster deck a starter deck's number cards wear (None for the six classic decks, and for Mixed: each of its cards has its
	 *  own, WarlokMonsters::DeckOfCard). */
	WARLOKCHESS_API WarlokMonsters::EDeck MonsterDeckOf(EStarterDeck Deck);
	/** The decks a player picks from when a run starts: the five monster decks (Justin, Oct 29 2026). The classic decks
	 *  stay for the rivals, -WarlokRunDeck and the tests. */
	WARLOKCHESS_API TArray<EStarterDeck> PlayerStarterDecks();

	struct FRunNode
	{
		const TCHAR* Id;
		const TCHAR* RivalName;
		const TCHAR* MapId;
		const TCHAR* PortraitArtId; // existing approved art (WarlokArt::TexturePath)
		const TCHAR* Intro;         // one line on the run map
		const TCHAR* Dialogue[2];   // boss only: pre-duel lines
		bool bBoss;
		int32 Castle;               // Oct 24: the realm castle this table is in (0 Crossroads Keep, 1 Velvet Chateau, 2 Ivory Tower)
		EStarterDeck Deck;          // Oct 24: the rival's themed deck
		const TCHAR* AltMapId;      // Oct 24: a second board the run seed may pick instead of MapId (null: always MapId)
	};

	/** Shop is the cashier (Oct 30 2026, Justin: "Cashier replaces it"): after each win but the boss's, in place of the old
	 *  reward pick and shop. Run v2 appends two, so saved runs keep their numbers (docs/RUN_V2_PLAN.md §2.1): Draft, the opening
	 *  draft after the deck pick (GStartDeck); Reward, the free pick after a win, before the cashier (GWinPick, Q5). */
	enum class EPhase : uint8 { Title, Map, Dialogue, Duel, Shop, Summary, Defeat, Draft, Reward };
	constexpr int32 NumPhases = 9; // append only: a saved phase past the last reads as no save (WarlokRunSave.cpp)

	/** A cashier offer; Price is before the run's discounts (PriceOf). */
	struct FOffer { FCard Card; int32 Price = 0; bool bSold = false; };
	struct FPack { FString Name; TArray<FCard> Cards; int32 Price = 0; bool bSold = false; };

	/** The cashier's talismans (Justin, Oct 30 2026: "Something that last all games like a joker card should be maxed at 5
	 *  at a time. A passive power up should be really expensive and be only offered one at a time."): original passives
	 *  that last the rest of the run. One is offered at each cashier while you hold fewer than MaxTalismans. PLACEHOLDER
	 *  effects and prices (docs/RULESET.md §12). */
	enum class ETalisman : uint8 { None, DeepPocket, LacquerWard, LuckyThread, HouseMarker, CroupiersWink,
		GaleBanner, TideBanner, StoneBanner, EmberBanner, Count };
	constexpr int32 MaxTalismans = 5;
	WARLOKCHESS_API FString TalismanName(ETalisman T);  // "Deep Pocket"
	WARLOKCHESS_API FString TalismanText(ETalisman T);  // "Start every duel with 6 cards in your hand."
	/** Before the price knob (PriceOf scales it; the Croupier's Wink doesn't touch talismans). */
	WARLOKCHESS_API int32 TalismanBasePrice(ETalisman T);

	WARLOKCHESS_API FString StarterDeckName(EStarterDeck Deck);
	/** Oct 24: the themed deck's cards with ids "<Prefix>-<label>" ("<Prefix>-7Hb" for a second copy). */
	WARLOKCHESS_API TArray<FCard> ThemedDeck(EStarterDeck Deck, const FString& Prefix);
	WARLOKCHESS_API FString StarterDeckBlurb(EStarterDeck Deck);
	/** Nov 7 2026 (the UX audit): a monster deck's look in a few words, for the deck pick's tiles ("WARRIORS IN RED LACQUER"). The
	 *  five play the same 52 cards, so the pick is the monsters' look; the blurb's full range stays on the deck's cards page. */
	WARLOKCHESS_API FString StarterDeckLook(EStarterDeck Deck);

	struct WARLOKCHESS_API FRunState
	{
		uint32 Seed = 1;
		EPhase Phase = EPhase::Title;
		int32 Node = 0;                 // index into RunNodes(); the next/current duel
		TArray<FCard> Deck;             // the run deck (player 0)
		/** The run's chips (Justin, Oct 30 2026: "those tokens represent your life points"; Oct 31: chips, not tokens or LP).
		 *  The next duel starts you on this many; a win pays the chips you finish with plus the table's bounty; the cashier
		 *  takes them, down to 1. */
		int32 Tokens = 0;
		int32 Serial = 0;               // unique ids for cards added during the run
		int32 Rerolls = 0;
		TArray<FOffer> Offers;          // the cashier's cards
		TArray<FPack> Packs;            // and its packs
		ETalisman TalismanOffer = ETalisman::None; // and its one talisman (None once you hold MaxTalismans)
		bool bTalismanSold = false;
		// Playtest 13 (GShopGoods): the cage's second power-up, a different talisman (None with one slot left, or none to offer).
		ETalisman TalismanOffer2 = ETalisman::None;
		bool bTalisman2Sold = false;
		TArray<ETalisman> Talismans;    // held for the rest of the run, at most MaxTalismans
		// Stats for the D5 summary (only ones already tracked by the duel).
		int32 DuelsWon = 0;
		int32 TotalTurns = 0;
		int32 Fusions = 0;
		int32 BestHand = -1;            // WarlokCore::EHand as int, -1 = none
		int32 CardsBought = 0;
		int32 TokensSpent = 0;
		int32 LastLPLeft = 0;           // the last win's pay: the chips you finished on ...
		int32 LastBounty = 0;           // ... plus the table's bounty
		EStarterDeck Starter = EStarterDeck::Standard;
		int32 BurnNode = -1;            // Phase 3: the node whose shop already burned a card (one burn per shop)
		int32 CardsBurned = 0;
		// Run v2 (docs/RUN_V2_PLAN.md §2.1, Q5; Justin, Playtest 3, 2026-11-25: "given like 4 cards at a time to choose from till
		// you hit 15 then the game starts").
		/** The cards on show, GDraftOffer of them: the draft's round (Phase Draft) or the free pick after a win (Phase Reward);
		 *  empty otherwise. The draft by rank (GDraftByRank) shows its round's rank in each suit still open, at most 4. PickCard
		 *  takes one into the deck. */
		TArray<FCard> PickOffer;
		/** The draft's picks made so far: PickOffer is its round DraftRound + 1. */
		int32 DraftRound = 0;
		/** The picks the draft has (StartDraftPicks when the run began: GStartDeck, or 13 by rank; kept so a resumed save or a
		 *  console change keeps it); 0: no draft. */
		int32 DraftPicks = 0;
	};

	// ---------- placeholder config ----------
	WARLOKCHESS_API int32 NumNodes();
	WARLOKCHESS_API const FRunNode& GetNode(int32 Index);
	/** Oct 24 (overnight, "expand to more levels"): two tables in each of the realm's three castles (the realm keeps its
	 *  three castles, Justin Oct 21): first the castle's court, then its holder. */
	WARLOKCHESS_API int32 NumCastles();
	WARLOKCHESS_API int32 NodeCastle(int32 NodeIndex);
	/** 0 for the first table in its castle, 1 for the next. */
	WARLOKCHESS_API int32 TableInCastle(int32 NodeIndex);
	WARLOKCHESS_API int32 TablesInCastle(int32 Castle);
	/** True for the last table in its castle: winning it takes the castle. */
	WARLOKCHESS_API bool TakesCastle(int32 NodeIndex);
	/** The cashier's balance knobs (warlok.Balance.Bounty / BountyStep / Prices, like the rules' in WarlokRulesCore.h): the
	 *  first table's bounty, what each later table adds, and every cashier price in percent. PLACEHOLDER values. */
	namespace CashierDefaults
	{
		constexpr int32 Bounty = 10;       // Justin, Oct 30 2026: "LP left + a bounty", 10 chips at the first table (1000 LP) ...
		constexpr int32 BountyStep = 2;    // ... rising to 18 at the last before the boss (250 LP / 100, rounded down)
		constexpr int32 Prices = 100;
	}
	WARLOKCHESS_API extern int32 GBounty;
	WARLOKCHESS_API extern int32 GBountyStep;
	WARLOKCHESS_API extern int32 GPricePercent;
	/** How well each table's rival plays, first table to the boss, 0 to 100 (warlok.Balance.RivalSkill; docs/RULESET.md §12).
	 *  Justin, Nov 2 2026: "tune the level of skill of each opponent so the first one generally is kind of dumb". */
	namespace RivalDefaults { constexpr const TCHAR* Skills = TEXT("35 55 68 78 88 100"); }
	WARLOKCHESS_API extern FString GRivalSkills;
	WARLOKCHESS_API int32 RivalSkill(int32 NodeIndex);
	/** Run v2's run switches (docs/RUN_V2_PLAN.md §2.1, §2.2, §2.5, Q5; Justin took the plan's picks on 2026-11-25: "Use your
	 *  picks"). Each default is today's run, so the Warlok.Core tests hold; `warlok.Preset v2` turns them on with the duel's
	 *  (WarlokDuelGameMode.cpp), and sets GRivalSkills to "60 70 80 88 95 100". */
	namespace RunV2Defaults
	{
		constexpr int32 StartDeck = 52;
		constexpr int32 DraftOffer = 4;
		constexpr int32 WinPick = 0;
		constexpr int32 BurnAbove = 20;
		constexpr const TCHAR* RivalDeckSizes = TEXT("");
		constexpr int32 DraftByRank = 0;
		constexpr int32 DraftSuitCap = 4;
		constexpr int32 MixedDecks = 0;
		constexpr int32 DraftRandomSuits = 0;
		constexpr int32 RivalDraft = 0;
	}
	/** 52 (today): a run starts with its starter deck. 1-51: after the deck pick (since Oct 29 the monsters' look), the run opens
	 *  with a draft of that many picks (v2 15; Justin, Playtest 3: "Maybe you start out with a deck that is pretty small like 15
	 *  cards?"; 13 by rank, GDraftByRank). warlok.Balance.StartDeck. */
	WARLOKCHESS_API extern int32 GStartDeck;
	/** Playtest 4 (Justin, 2026-11-26: "We also need to balance the deck with 13 cards from the start. Should give someone 1 of each A,
	 *  2, 3, 4, 5, 6, 7, 8, 9, 10, J, Q, K"). 0 (today): the draft above. 1, with a draft on (GStartDeck 1-51): the draft by rank, 13
	 *  picks whatever GStartDeck says, one round a rank in his order A, 2 ... 10, J, Q, K, each showing that rank in the four suits
	 *  (spades, hearts, diamonds, clubs) to keep one. Read when a run starts: a draft under way stays the draft it began as
	 *  (DraftsByRank). warlok.Balance.DraftByRank. */
	WARLOKCHESS_API extern int32 GDraftByRank;
	/** The draft by rank's suit cap (4): a suit you hold this many of is left out of the rounds after, so a late round may show fewer
	 *  than 4 and the 13 hold at most 4 of a suit. Should it leave no suit (a cap under 4), the suits you hold fewest of are on show.
	 *  From the next round. warlok.Balance.DraftSuitCap. */
	WARLOKCHESS_API extern int32 GDraftSuitCap;
	/** Playtest 5 (Justin, 2026-11-26: "You don't choose a deck now we just mix cards from all decks so you can have some
	 *  wizard/dragon/samurai etc. hybrid it also adds variety so not every card is exactly the same"). 0 (today): NEW GAME picks one
	 *  monster deck. 1: no deck pick; every new run (UWarlokRunSubsystem::NewRun, the autoplay, SimulateRun) is EStarterDeck::Mixed,
	 *  so every number card it makes wears its own monster deck: the draft's (each round's cards on show are different decks), the
	 *  free pick's, the cashier's cards and packs. The cards' ranks and suits are a run of one deck's. Read when a run starts: a run
	 *  keeps the deck it began with (FRunState::Starter). warlok.Balance.MixedDecks. */
	WARLOKCHESS_API extern int32 GMixedDecks;
	/** Playtest 7 (Justin, 2026-11-26: "maybe we should randomize the suits a bit ... Note every card could have a heart, diamond, spade,
	 *  or club suit so the randomizer could push other cards not just cards in the premade decks"; his pick: "Add random suits"). 0
	 *  (today): a Mixed run's draft by rank shows the round's rank in each suit open under the cap, each suit's card from another deck.
	 *  1: a number round (2-10) shows four different monsters of that rank from any of the five decks (2-4 five to choose from, 5-7 ten,
	 *  8-10 twenty), each on a suit drawn from those still under GDraftSuitCap, so a round may show a suit twice and the cap still holds;
	 *  a card's monster rides in its id (WarlokMonsters::MonsterPrefix), its element the monster's. The rounds of royals (A, J, Q, K: each
	 *  suit its own spell or trap) are as before. The run seed and the round choose: the same picks show the same cards. Only a Mixed run's
	 *  draft by rank; from the next round. warlok.Balance.DraftRandomSuits. */
	WARLOKCHESS_API extern int32 GDraftRandomSuits;
	/** The picks a run started now drafts (StartRun): 0 with no draft (GStartDeck 52), 13 by rank (GDraftByRank), else GStartDeck. */
	WARLOKCHESS_API int32 StartDraftPicks();
	/** The cards on show in each draft round and in the free pick after a win (4, §2.1: "4 cards on show, keep 1"; 1 to 9 here,
	 *  the keys 1-9). The draft by rank shows its rank's open suits instead. warlok.Balance.DraftOffer. */
	WARLOKCHESS_API extern int32 GDraftOffer;
	/** 0 (today): a win goes straight to the cashier. 1: after each win but the boss's, a free pick of 1 of GDraftOffer, then the
	 *  cashier (Q5: "A free pick of 1 of 4, then the cashier"). warlok.Balance.WinPick. */
	WARLOKCHESS_API extern int32 GWinPick;
	/** The cashier burns a card only while the deck holds more than this many (today 20; v2 12, §2.2: "burn above 12 cards").
	 *  warlok.Balance.BurnAbove. */
	WARLOKCHESS_API extern int32 GBurnAbove;
	/** Playtest 13 (Justin, 2026-11-28: "make the shop screen simpler ... we have card packs we can open, a cashier thing we can
	 *  throw chips into"; then "Yes" to the shop selling only the cage's six goods). 0 (today) = the cashier sells three single cards,
	 *  two packs and one talisman, and a reroll deals three new cards. 1 (run v2) = what is modelled in the cage and nothing else: two
	 *  talismans (the power-ups), the Pair Pack, the Suit Pack, the reroll and the burn. No single cards (they come from the free pick
	 *  and from packs), and a reroll deals new talismans and new sealed packs in place of the ones not yet sold.
	 *  warlok.Balance.ShopGoods. */
	WARLOKCHESS_API extern int32 GShopGoods;
	inline bool ShopGoods() { return GShopGoods != 0; }
	/** Each table's rival deck, first table to the boss: its themed deck cut to that many cards, the lowest ranks kept (CutDeck).
	 *  Empty (today): the full themed 52 at every table. v2 "20 24 28 32 36 52" (§2.5: "the theme cut to 20, 24, 28, 32, 36 cards
	 *  (lowest ranks kept); the boss keeps 52"). A missing number keeps the full deck. Not while GRivalDraft is on: its decks are
	 *  never cut. warlok.Balance.RivalDeck. */
	WARLOKCHESS_API extern FString GRivalDeckSizes;
	/** The rival deck's size at this table (GRivalDeckSizes); 0: its full themed deck. RivalDeck leaves it out while GRivalDraft is on. */
	WARLOKCHESS_API int32 RivalDeckSize(int32 NodeIndex);
	/** Justin, 2026-11-26, after Hana's 20 cards fused two pairs and a three of a kind against his 13 of one each and won ("The enemy
	 *  deck needs to be balanced closer to the rules we changed"). 0 (today): each rival plays its themed deck (RivalDeckKind), cut by
	 *  GRivalDeckSizes. 1: each rival's deck is built by the player's rules (RivalDeck). Its first 13 are one of each rank, in the draft
	 *  by rank's order (A, 2 ... 10, J, Q, K), the suits at random from those it holds fewer than GDraftSuitCap of. Then it gets a card
	 *  for each table before this one, with a rank from the free pick that table gives (WinPickRanks) and a suit chosen the same way. So
	 *  it has 13 cards at the first table and 18 for the boss. With no suit under the cap (a cap under 4, or more cards than four caps
	 *  hold: 17 and 18 with the cap at 4), the suit comes from those it holds fewest of, as in the draft by rank. Number cards wear the
	 *  rival's monster deck (RivalMonsterDeck), the deck's own monster for that rank and suit: "p1.sam-7H", a second 7 of hearts
	 *  "p1.sam-7Hb" (ThemedDeck's ids). Royals are the plain royal cards ("p1-QS"), as a mixed run's are. Only the run seed and the
	 *  table choose, so the same run meets the same decks. GRivalDeckSizes doesn't apply. From the next duel.
	 *  warlok.Balance.RivalDraft. */
	WARLOKCHESS_API extern int32 GRivalDraft;
	/** Run v2 §2.5 (the web's cutDeck): a deck's Keep lowest-ranked cards, ties broken spades, hearts, diamonds, clubs, then the
	 *  deck's order, which the cut keeps. Keep <= 0, or the deck's size or more: the whole deck. */
	WARLOKCHESS_API TArray<FCard> CutDeck(const TArray<FCard>& Deck, int32 Keep);
	/** A run starts on a duel's chips (WarlokCore::GStartLP). */
	WARLOKCHESS_API int32 StartTokens();
	/** What winning this table pays on top of the chips you finish with. */
	WARLOKCHESS_API int32 Bounty(int32 NodeIndex);
	/** The same with the run's talismans (the House Marker). */
	WARLOKCHESS_API int32 BountyFor(const FRunState& Run, int32 NodeIndex);
	/** Base prices, in chips. */
	WARLOKCHESS_API int32 CardPrice(const FCard& Card);
	WARLOKCHESS_API int32 RerollPrice();
	/** Phase 3: removing one card from the run deck at the cashier, once per cashier. */
	WARLOKCHESS_API int32 BurnPrice();
	/** A base price as the run pays it: the price knob, then the Croupier's Wink (bTalisman: not discounted), rounded down
	 *  to a whole chip, at least 1. */
	WARLOKCHESS_API int32 PriceOf(const FRunState& Run, int32 BasePrice, bool bTalisman = false);
	/** Justin, Oct 30 2026: "you can spend all the tokens you have up till you have 1 left" (chips since Oct 31). */
	inline bool CanAfford(const FRunState& Run, int32 Price) { return Run.Tokens - Price >= 1; }
	WARLOKCHESS_API bool HasTalisman(const FRunState& Run, ETalisman T);

	// ---------- flow ----------
	/** A new run on the map with the starter deck. Run v2 (GStartDeck 1-51): it opens on the draft instead (Phase Draft, an
	 *  empty deck, the first round on show; GDraftByRank: the four Aces); Deck still picks the monsters' look (Starter), as monster
	 *  decks are presentation only. Mixed (Playtest 5): the House Standard's 52, or the same draft, each number card in its own
	 *  monster deck (each rank's four suits in four different decks). */
	WARLOKCHESS_API FRunState StartRun(uint32 Seed, EStarterDeck Deck = EStarterDeck::Standard);
	WARLOKCHESS_API const FRunNode& CurrentNode(const FRunState& Run);
	/** Map -> (boss: Dialogue) -> Duel. */
	WARLOKCHESS_API void EnterNode(FRunState& Run);
	/** Dialogue -> Duel. */
	WARLOKCHESS_API void FinishDialogue(FRunState& Run);
	WARLOKCHESS_API uint32 DuelSeed(const FRunState& Run);
	/** The deck the rival at the current table (Run.Node) plays: its themed deck (RivalDeckKind) in its monster deck
	 *  (RivalMonsterDeck), cut to RivalDeckSize; with GRivalDraft on, the deck the player's rules build instead. The one place it is
	 *  built: MakeDuel deals it (the duel, its preloads, SimulateRun). */
	WARLOKCHESS_API TArray<FCard> RivalDeck(const FRunState& Run);
	/** Oct 24: which themed deck the rival at this node plays (StarterDeckName / StarterDeckBlurb describe it). */
	WARLOKCHESS_API EStarterDeck RivalDeckKind(int32 NodeIndex);
	/** The monster deck the rival at this node plays in this run (WarlokMonsters::RivalDeck): Mira (n1) mirrors yours, and against a
	 *  Mixed run (Playtest 5) plays one monster deck the run seed picks. The map and the lid name it; RivalDeck deals it. */
	WARLOKCHESS_API WarlokMonsters::EDeck RivalMonsterDeck(const FRunState& Run, int32 NodeIndex);
	/** Oct 24: the board for the current node (its classic map or its second one, picked by the run seed). */
	WARLOKCHESS_API FString NodeMapId(const FRunState& Run);
	/** The duel for the current node: run deck vs the rival deck on the node's map; you start on your chips, the rival on
	 *  GStartLP (Justin, Oct 30 2026: "4000 every table"; 100 chips since Oct 31), and your talismans apply (ApplyTalismans). */
	WARLOKCHESS_API WarlokCore::FState MakeDuel(const FRunState& Run);
	/** The table's skill on its rival, on a new duel (MakeDuel) or a resumed one: a save doesn't keep it. */
	WARLOKCHESS_API void ApplyRivalSkill(const FRunState& Run, WarlokCore::FState& S);
	/** Player 0's talismans on a duel: its perks, and the cards they start with. */
	WARLOKCHESS_API void ApplyTalismans(const FRunState& Run, WarlokCore::FState& S);
	/** What winning a duel pays (Justin, Oct 30 2026): the chips you finish on, at least 1, plus the table's bounty. Reads the
	 *  run as it was during the duel, so the result plates can show it before RecordDuel. */
	struct FWinnings { int32 LPLeft = 0; int32 Bounty = 0; int32 Tokens() const { return LPLeft + Bounty; } };
	WARLOKCHESS_API FWinnings Winnings(const FRunState& Run, const WarlokCore::FState& Final);
	/** Records a finished duel. Win: chips = Winnings (the chips left + the bounty), then the cashier (or Summary after the
	 *  boss); run v2 (GWinPick 1): the free pick first (Phase Reward, PickOffer). Loss: Defeat. */
	WARLOKCHESS_API void RecordDuel(FRunState& Run, const WarlokCore::FState& Final, int32 PlayerFusions, int32 PlayerBestHand);
	/** Run v2 (§2.1, Q5): takes the card on show at Index (PickOffer) into the run deck. The draft (Phase Draft) then shows its
	 *  next round, or the map after its last pick; the free pick (Phase Reward) opens the cashier, as RecordDuel opens it today.
	 *  False, and nothing changes, outside those two phases or for an Index not on show. */
	WARLOKCHESS_API bool PickCard(FRunState& Run, int32 Index);
	/** The line over the cards on show: "PICK 1 · 7 / 15" in the draft (§2.1: its screen's only words; by rank "PICK 1 · 7 / 13"),
	 *  "PICK 1 · FREE" for the free pick after a win; empty otherwise. */
	WARLOKCHESS_API FString PickLabel(const FRunState& Run);
	/** The draft's round on show, 1-based (the 7 of "7 / 15"); 0 outside the draft. */
	WARLOKCHESS_API int32 DraftRoundOnShow(const FRunState& Run);
	/** The draft's picks (the 15 of "7 / 15", 13 by rank); 0 for a run that had none. */
	WARLOKCHESS_API int32 DraftLength(const FRunState& Run);
	/** Playtest 4: this run is drafting by rank (Phase Draft, and its draft opened on the four Aces). GDraftByRank sets it when the
	 *  run starts; after that the run's own cards say it, as the other draft never shows an Ace (2-7, J, Q, K), so a resumed save or a
	 *  console change keeps the draft it began as, with nothing new in the save. */
	WARLOKCHESS_API bool DraftsByRank(const FRunState& Run);
	/** The ranks of the free pick after winning this table (Q5): 4-9 after the first, 5-10 after the second, then 6 to the Ace,
	 *  royals (J, Q, K, A) among them. */
	WARLOKCHESS_API void WinPickRanks(int32 NodeIndex, int32& OutLo, int32& OutHi);
	WARLOKCHESS_API bool BuyOffer(FRunState& Run, int32 Index);
	WARLOKCHESS_API bool BuyPack(FRunState& Run, int32 Index);
	/** A pack's kind without its cards (Oct 31 2026, Justin: "Sealed until bought"): "TWO OF ONE RANK · A PAIR", "THREE OF ONE
	 *  SUIT". The cashier shows a pack sealed until you buy it. */
	WARLOKCHESS_API FString PackKind(const FPack& Pack);
	/** Slot 0 is the cashier's talisman; slot 1 its second (GShopGoods). */
	WARLOKCHESS_API bool BuyTalisman(FRunState& Run, int32 Slot = 0);
	/** The talisman on offer in a slot and whether it is sold, for the screens (None: nothing there). */
	inline ETalisman TalismanOn(const FRunState& Run, int32 Slot) { return Slot == 1 ? Run.TalismanOffer2 : Run.TalismanOffer; }
	inline bool TalismanSold(const FRunState& Run, int32 Slot) { return Slot == 1 ? Run.bTalisman2Sold : Run.bTalismanSold; }
	WARLOKCHESS_API bool Reroll(FRunState& Run);
	/** Phase 3: can this cashier still burn a card (chips, one per cashier, the deck keeps more than GBurnAbove cards: 20, v2 12)? */
	WARLOKCHESS_API bool CanBurn(const FRunState& Run);
	/** Phase 3: removes one copy of that suit + rank from the run deck and pays BurnPrice. */
	WARLOKCHESS_API bool BurnCard(FRunState& Run, WarlokCore::ESuit Suit, int32 Rank);
	/** The cashier -> Map (next node). */
	WARLOKCHESS_API void LeaveShop(FRunState& Run);
	WARLOKCHESS_API FString PhaseName(EPhase Phase);
	/** A run is under way (past the title, with a deck; run v2: or drafting one, its deck empty before the first pick). */
	inline bool IsRunActive(const FRunState& Run) { return Run.Phase != EPhase::Title && (Run.Deck.Num() > 0 || Run.Phase == EPhase::Draft); }
	WARLOKCHESS_API FString CardTitle(const FCard& Card); // "7H  ·  Tide Squire  7/5  Knight" or "J  ·  Power-Up"

	/** Deterministic picks used by -WarlokRunAutoPlay and the run tests: what keeps AutoReserve chips for the next duel,
	 *  packs first, then the talisman, then cards. */
	WARLOKCHESS_API int32 AutoReserve();
	/** Buys the next thing the auto picks want; false when there's nothing more. */
	WARLOKCHESS_API bool AutoShopNext(FRunState& Run);
	WARLOKCHESS_API void AutoShop(FRunState& Run);
	/** Run v2: the card the auto picks take from PickOffer, scored as the web's draftDeck picker scores it (so an auto-draft makes
	 *  the same kind of deck): a royal +5; one that makes a pair with the deck +6, a third of a rank +3, a fourth or more -2; the
	 *  deck's main suit +2; a number 0.6 a rank above 2. Ties: the first on show. INDEX_NONE when nothing is on show. The draft by
	 *  rank (DraftsByRank): the suit the deck holds most while it holds fewer than GDraftSuitCap of it (toward a flush, the one
	 *  fusion past a straight a deck of one card a rank can grow), ties spades, hearts, diamonds, clubs. */
	WARLOKCHESS_API int32 AutoPickIndex(const FRunState& Run);
	/** PickCard(AutoPickIndex): -WarlokRunAutoPlay, SimulateRun and the tests pick with it when nobody picks. */
	WARLOKCHESS_API bool AutoPick(FRunState& Run);

	/** EndPhase: what the run ended on, Summary or Defeat (anything else means the run stalled). MonsterDecks: how many of the five
	 *  monster decks the final deck's cards wear (Playtest 5: a Mixed run's mix; 1 for a monster deck's run, 0 for a classic one). */
	struct FRunSim { bool bWon = false; int32 NodesCleared = 0; int32 DuelTurns[8] = {}; int32 Tokens = 0; int32 DeckSize = 0; int32 Fusions = 0; int32 Talismans = 0; EPhase EndPhase = EPhase::Title;
		int32 MonsterDecks = 0; };
	/** Plays a whole run AI-vs-AI with the auto picks (the same sequence the packaged autoplay shows): the draft, the duels, the
	 *  free picks and the cashiers. The House Standard, or with GMixedDecks on a Mixed run, as the autoplay starts one. */
	WARLOKCHESS_API FRunSim SimulateRun(uint32 Seed);
	/** The same from where Run is (a run just started, or one a save brought back) to its end; NodesCleared counts the tables won
	 *  from there. */
	WARLOKCHESS_API FRunSim SimulateRunFrom(FRunState Run);
}
