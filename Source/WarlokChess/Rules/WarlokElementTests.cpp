// Playtest 4 (Justin, 2026-11-26, docs/CARD_FACE_V2.md: "it should make sense with the name and look of the card. Like we have a
// magma dragon that is strong in water which makes 0 sense"; the rule: "From the monster"), under "Warlok.Core.RunV2.Element.*".
// With WarlokCore::GElementFromMonster on, a monster deck's number card takes its monster's element (WarlokMonsters::MonsterElement,
// read through WarlokCore::CardElement) whatever its suit; classic cards and royals keep their suit's, fusions their row's, and the
// suits still make the poker hands. The switch defaults to today's rule (every card its suit's); `warlok.Preset v2` turns it on.
// The golden AI-vs-AI hash plays the classic cards, so it holds either way. Each test sets the switch with a TGuardValue,
// so it is put back however the test ends.
#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "WarlokRulesCore.h"
#include "WarlokMonsterDecks.h"
#include "WarlokPlays.h"
#include "WarlokRun.h"

#define ELEM_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

#if WITH_DEV_AUTOMATION_TESTS

namespace WarlokElementTests
{
using namespace WarlokCore;
using WarlokCore::ESuit; // not the game module's global ::ESuit (unity builds)
using WarlokMonsters::EDeck;

namespace Elem
{
	const ESuit AllSuits[4] = { ESuit::S, ESuit::H, ESuit::D, ESuit::C };
	const EDeck AllDecks[WarlokMonsters::NumDecks] = { EDeck::Samurai, EDeck::Dragons, EDeck::Arcane, EDeck::Undead, EDeck::Golems };

	/** A monster deck's card with its starter deck's id ("p0.drg-7H": WarlokMonsters::IdPrefix, then MakeDeck's "-7H"). */
	FCard DeckCard(EDeck Deck, int32 Rank, ESuit Suit)
	{
		return MakeCard(FString::Printf(TEXT("%s-%s%c"), *WarlokMonsters::IdPrefix(TEXT("p0"), Deck), *RankLabel(Rank), SuitLetter(Suit)), Rank, Suit);
	}

	/** Only the two leaders on an all-plain board (player 0's at 3,0, player 1's at 3,6), player 0 to move holding these cards. */
	FState Open(const TArray<FCard>& Hand)
	{
		FState S = NewGame(9);
		for (int32 Y = 0; Y < Board; ++Y) { for (int32 X = 0; X < Board; ++X) { S.Terrain[Y][X] = ETerrainKind::Normal; } }
		S.Pieces.RemoveAll([](const FPiece& P) { return P.Kind != EPieceKind::Leader; });
		S.Current = 0;
		S.Players[0].Hand = Hand;
		return S;
	}

	/** The monster the card became in R, or null. */
	const FPiece* PieceOf(const FResult& R, const FCard& Card)
	{
		return R.Ok() ? R.State.Pieces.FindByPredicate([&Card](const FPiece& P) { return P.Kind == EPieceKind::Monster && P.bHasCard && P.Card.Id == Card.Id; }) : nullptr;
	}

	FString ElemWord(EElement E) { return E == EElement::None ? FString(TEXT("none")) : ElementName(E); }
}

// Today's rule (the switch off): every card is its suit's element, a monster deck's as a classic one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FElemToday, "Warlok.Core.RunV2.Element.TodayEveryCardIsItsSuits", ELEM_TEST_FLAGS)
bool FElemToday::RunTest(const FString&)
{
	using namespace Elem;
	const TGuardValue<int32> Today(GElementFromMonster, 0);
	const TArray<FCard> Classic = MakeDeck(TEXT("p0"));
	TestEqual(TEXT("the 52 classic cards"), Classic.Num(), 52);
	int32 Checked = 0;
	for (const FCard& C : Classic)
	{
		++Checked;
		if (CardElement(C) != SuitElement(C.Suit)) { AddError(FString::Printf(TEXT("classic %s is %s, not its suit's"), *C.Id, *ElemWord(CardElement(C)))); }
	}
	for (const EDeck Deck : AllDecks)
	{
		for (const FCard& C : MakeDeck(WarlokMonsters::IdPrefix(TEXT("p0"), Deck)))
		{
			++Checked;
			if (CardElement(C) != SuitElement(C.Suit)) { AddError(FString::Printf(TEXT("%s is %s, not its suit's"), *C.Id, *ElemWord(CardElement(C)))); }
		}
	}
	TestEqual(TEXT("every card of the classic deck and of the five monster decks"), Checked, 52 * 6);
	const FCard Drake = DeckCard(EDeck::Dragons, 7, ESuit::H);
	TestEqual(TEXT("the Dragons' 7 of hearts is the Magma Drake"), MonsterName(Drake), FString(TEXT("Magma Drake")));
	TestTrue(TEXT("today it is the hearts' Water"), CardElement(Drake) == EElement::Water);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FElemMagma, "Warlok.Core.RunV2.Element.TheMagmaDrakeIsFire", ELEM_TEST_FLAGS)
bool FElemMagma::RunTest(const FString&)
{
	using namespace Elem;
	const TGuardValue<int32> On(GElementFromMonster, 1);
	TestTrue(TEXT("the Magma Drake on the 7 of hearts is Fire"), CardElement(DeckCard(EDeck::Dragons, 7, ESuit::H)) == EElement::Fire);
	TestTrue(TEXT("and on the 7 of diamonds"), CardElement(DeckCard(EDeck::Dragons, 7, ESuit::D)) == EElement::Fire);
	TestTrue(TEXT("a run's copy of it too (p0.drg-x3-7H)"), CardElement(MakeCard(TEXT("p0.drg-x3-7H"), 7, ESuit::H)) == EElement::Fire);
	TestTrue(TEXT("and the rival's (p1.drg-7D)"), CardElement(MakeCard(TEXT("p1.drg-7D"), 7, ESuit::D)) == EElement::Fire);
	TestTrue(TEXT("a classic 7 of hearts is still Water"), CardElement(MakeCard(TEXT("p0-7H"), 7, ESuit::H)) == EElement::Water);
	for (const FCard& C : MakeDeck(TEXT("p1")))
	{
		if (CardElement(C) != SuitElement(C.Suit)) { AddError(FString::Printf(TEXT("classic %s is %s, not its suit's"), *C.Id, *ElemWord(CardElement(C)))); }
	}
	// Royals keep their suit's: a J's power-up, a Q's terrain and an A's strike are the suit's (RoyalCardText).
	for (const EDeck Deck : AllDecks)
	{
		for (int32 Rank = 11; Rank <= 14; ++Rank)
		{
			for (const ESuit Suit : AllSuits)
			{
				const FCard C = DeckCard(Deck, Rank, Suit);
				if (CardElement(C) != SuitElement(Suit)) { AddError(FString::Printf(TEXT("royal %s is %s, not its suit's"), *C.Id, *ElemWord(CardElement(C)))); }
			}
		}
	}
	// The suits still make the poker hands, and a fusion is its row's element, not its cards'.
	FFusionResult Fr;
	TestTrue(TEXT("the Magma and Gale Drakes are a Pair"), FusionResult({ DeckCard(EDeck::Dragons, 7, ESuit::H), DeckCard(EDeck::Dragons, 7, ESuit::S) }, Fr) && Fr.Hand == EHand::Pair);
	TestTrue(TEXT("the Pair is its row's element"), Fr.Element == FusionRow(EHand::Pair).Element);
	TArray<FCard> Flush;
	for (const int32 Rank : { 2, 3, 4, 5, 7 }) { Flush.Add(DeckCard(EDeck::Dragons, Rank, ESuit::H)); } // Earth, Fire, Wind, Water, Fire
	TestTrue(TEXT("five Dragon hearts of four elements are still a Flush"), EvaluateHand(Flush) == EHand::Flush);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FElemTable, "Warlok.Core.RunV2.Element.TheTableCoversEveryMonster", ELEM_TEST_FLAGS)
bool FElemTable::RunTest(const FString&)
{
	using namespace Elem;
	const TGuardValue<int32> On(GElementFromMonster, 1);
	const TArray<FString> Ids = WarlokMonsters::AllMonsterIds();
	TestEqual(TEXT("105 monsters"), Ids.Num(), 105);
	for (const FString& Id : Ids)
	{
		if (WarlokMonsters::MonsterElement(Id) == EElement::None) { AddError(FString::Printf(TEXT("%s has no element"), *Id)); }
	}
	// Every number card of every deck reaches one of them and plays as it; ranks 8-10 are their suit's.
	for (const EDeck Deck : AllDecks)
	{
		for (int32 Rank = 2; Rank <= 10; ++Rank)
		{
			for (const ESuit Suit : AllSuits)
			{
				const FCard C = DeckCard(Deck, Rank, Suit);
				const EElement Own = WarlokMonsters::MonsterElement(WarlokMonsters::MonsterIdOfCard(C));
				if (Own == EElement::None) { AddError(FString::Printf(TEXT("%s: its monster has no element"), *C.Id)); continue; }
				if (CardElement(C) != Own) { AddError(FString::Printf(TEXT("%s plays as %s, its monster is %s"), *C.Id, *ElemWord(CardElement(C)), *ElemWord(Own))); }
				if (Rank >= 8 && Own != SuitElement(Suit)) { AddError(FString::Printf(TEXT("%s: ranks 8-10 keep their suit's"), *C.Id)); }
			}
		}
	}
	// Justin's table (docs/CARD_FACE_V2.md), ranks 2-7: the 2, 3 and 4 of every suit, then the black and the red 5, 6 and 7.
	static const TCHAR* const Low[9] = { TEXT("2"), TEXT("3"), TEXT("4"), TEXT("5b"), TEXT("5r"), TEXT("6b"), TEXT("6r"), TEXT("7b"), TEXT("7r") };
	static const TCHAR* const Table[5][2] = {
		{ TEXT("sam"), TEXT("Fire Water Wind Fire Earth Water Earth Earth Wind") },
		{ TEXT("drg"), TEXT("Earth Fire Wind Earth Water Wind Fire Wind Fire") },
		{ TEXT("arc"), TEXT("Water Fire Earth Wind Water Wind Earth Wind Fire") },
		{ TEXT("und"), TEXT("Fire Earth Water Wind Water Wind Earth Wind Fire") },
		{ TEXT("gol"), TEXT("Earth Fire Earth Earth Water Earth Fire Earth Earth") },
	};
	const auto Named = [](const FString& W)
	{
		return W == TEXT("Fire") ? EElement::Fire : W == TEXT("Water") ? EElement::Water : W == TEXT("Earth") ? EElement::Earth
			: W == TEXT("Wind") ? EElement::Wind : EElement::None;
	};
	for (const auto& Row : Table)
	{
		TArray<FString> Words;
		FString(Row[1]).ParseIntoArrayWS(Words);
		if (!TestEqual(*FString::Printf(TEXT("%s: nine low monsters"), Row[0]), Words.Num(), 9)) { continue; }
		for (int32 i = 0; i < 9; ++i)
		{
			const FString Id = FString::Printf(TEXT("%s_%s"), Row[0], Low[i]);
			TestTrue(*FString::Printf(TEXT("%s is %s"), *Id, *Words[i]), WarlokMonsters::MonsterElement(Id) == Named(Words[i]));
		}
	}
	TestTrue(TEXT("not a monster: no element"), WarlokMonsters::MonsterElement(TEXT("drg_11")) == EElement::None && WarlokMonsters::MonsterElement(FString()) == EElement::None);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FElemCounts, "Warlok.Core.RunV2.Element.CardsPerElementInEachDeck", ELEM_TEST_FLAGS)
bool FElemCounts::RunTest(const FString&)
{
	using namespace Elem;
	const TGuardValue<int32> On(GElementFromMonster, 1);
	// The 36 number cards of each deck by element (docs/CARD_FACE_V2.md, "Cards per element").
	struct FWant { EDeck Deck; int32 Fire; int32 Water; int32 Earth; int32 Wind; };
	const FWant Wants[] = {
		{ EDeck::Samurai, 9, 9, 9, 9 },
		{ EDeck::Dragons, 11, 5, 9, 11 },
		{ EDeck::Arcane, 9, 9, 9, 9 },
		{ EDeck::Undead, 9, 9, 9, 9 },
		{ EDeck::Golems, 9, 5, 19, 3 },
	};
	for (const FWant& W : Wants)
	{
		int32 N[5] = {};
		int32 Numbers = 0;
		for (const FCard& C : MakeDeck(WarlokMonsters::IdPrefix(TEXT("p0"), W.Deck)))
		{
			if (!IsNumber(C)) { continue; }
			++Numbers;
			++N[FMath::Clamp(static_cast<int32>(CardElement(C)), 0, 4)];
		}
		const FString Deck = WarlokMonsters::DeckName(W.Deck);
		TestEqual(*FString::Printf(TEXT("%s: 36 number cards"), *Deck), Numbers, 36);
		TestEqual(*FString::Printf(TEXT("%s: Fire"), *Deck), N[static_cast<int32>(EElement::Fire)], W.Fire);
		TestEqual(*FString::Printf(TEXT("%s: Water"), *Deck), N[static_cast<int32>(EElement::Water)], W.Water);
		TestEqual(*FString::Printf(TEXT("%s: Earth"), *Deck), N[static_cast<int32>(EElement::Earth)], W.Earth);
		TestEqual(*FString::Printf(TEXT("%s: Wind"), *Deck), N[static_cast<int32>(EElement::Wind)], W.Wind);
		TestEqual(*FString::Printf(TEXT("%s: none without one"), *Deck), N[static_cast<int32>(EElement::None)], 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FElemSummon, "Warlok.Core.RunV2.Element.ASummonedMonsterTakesItsMonstersElement", ELEM_TEST_FLAGS)
bool FElemSummon::RunTest(const FString&)
{
	using namespace Elem;
	const FCard Drake = DeckCard(EDeck::Dragons, 7, ESuit::H); // the Magma Drake
	const FCard GaleDrake = DeckCard(EDeck::Dragons, 7, ESuit::S);
	const FCard Hatchling = DeckCard(EDeck::Dragons, 2, ESuit::S);
	FState S = Open({ Drake, GaleDrake, Hatchling });
	S.Terrain[1][3] = ETerrainKind::Volcano; // [y][x]: the square in front of your leader, Fire's home and Water's rival terrain
	const auto Play = [&S](const FAction& A, int32 Switch) { const TGuardValue<int32> Sw(GElementFromMonster, Switch); return ApplyAction(S, A); };
	const FAction Summon = FAction::Summon(Drake.Id, 3, 1);
	const FResult Today = Play(Summon, 0);
	const FResult Monster = Play(Summon, 1);
	const FPiece* T = PieceOf(Today, Drake);
	const FPiece* M = PieceOf(Monster, Drake);
	if (!TestTrue(TEXT("summoned both ways"), T != nullptr && M != nullptr)) { return false; }
	TestTrue(TEXT("today: the hearts' Water"), T->Element == EElement::Water);
	TestTrue(TEXT("from the monster: Fire"), M->Element == EElement::Fire);
	// The piece keeps the element it was summoned as (the switch is back to today's here), and so its terrain.
	TestEqual(TEXT("today the Volcano weakens it"), EffectiveAtk(Today.State, *T), T->BaseAtk - GTerrainBonus);
	TestEqual(TEXT("as Fire the Volcano is its home: ATK"), EffectiveAtk(Monster.State, *M), M->BaseAtk + GTerrainBonus);
	TestEqual(TEXT("and DEF"), EffectiveDef(Monster.State, *M), M->BaseDef + GTerrainBonus);
	const auto Reaches = [](const FState& St, const FPiece& P, int32 X, int32 Y)
	{
		return LegalMoves(St, P).ContainsByPredicate([X, Y](const FSquare& Q) { return Q.X == X && Q.Y == Y; });
	};
	if (GFavorableSteps >= 2)
	{
		TestTrue(TEXT("on its home terrain it takes more than one step"), Reaches(Monster.State, *M, 3, 3));
		TestFalse(TEXT("today, on its rival terrain, one"), Reaches(Today.State, *T, 3, 3));
	}
	// A fusion that makes no hand plays its first card as a summon: the same monster, the same element.
	const FResult Failed = Play(FAction::Fuse({ Drake.Id, Hatchling.Id }, 3, 1), 1);
	const FPiece* F = PieceOf(Failed, Drake);
	TestTrue(TEXT("a failed fusion's Drake is Fire too"), F && F->Element == EElement::Fire);
	// A fusion is its row's element, whatever its monsters' are.
	const FResult Fused = Play(FAction::Fuse({ Drake.Id, GaleDrake.Id }, 3, 1), 1);
	const FPiece* Fu = Fused.Ok() ? Fused.State.Pieces.FindByPredicate([](const FPiece& P) { return P.bFusion; }) : nullptr;
	TestTrue(TEXT("their Pair is its row's element"), Fu && Fu->Element == FusionRow(EHand::Pair).Element);
	return true;
}

// The plays preview, the coach, the AI and the words all read CardElement, so they say what the summon does.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FElemAgree, "Warlok.Core.RunV2.Element.ThePreviewCoachAIAndTextsAgree", ELEM_TEST_FLAGS)
bool FElemAgree::RunTest(const FString&)
{
	using namespace Elem;
	const FCard Drake = DeckCard(EDeck::Dragons, 7, ESuit::H);
	FState S = Open({ Drake });
	S.Terrain[1][3] = ETerrainKind::Volcano;
	// The plays preview's line for the Drake on the Volcano (DescribePlay: "... +5 ON VOLCANO").
	const auto VolcanoLine = [&S, &Drake]()
	{
		const FPlaysResult Plays = PlanPlays(S, { Drake.Id }, false, false, true);
		const FPlay* P = Plays.Plays.Find(FIntPoint(3, 1));
		return P ? P->Label : FString();
	};
	{
		const TGuardValue<int32> Today(GElementFromMonster, 0);
		const FAction A = AINextAction(S);
		TestTrue(TEXT("today the AI summons the Drake off the Volcano"), A.Type == EActionType::Summon && A.CardId == Drake.Id && !(A.X == 3 && A.Y == 1));
		TestFalse(TEXT("today the coach shows another square"), CoachDemo(S, 0, ECoachStep::PlayCard).To == FIntPoint(3, 1));
		TestTrue(TEXT("today the plays preview says the Volcano weakens it"), VolcanoLine().Contains(FString::Printf(TEXT("-%d ON VOLCANO"), GTerrainBonus)));
		TestTrue(TEXT("today a banner names its suit"), WarlokRun::TalismanText(WarlokRun::ETalisman::GaleBanner).Contains(TEXT("(spades)")));
	}
	const TGuardValue<int32> On(GElementFromMonster, 1);
	TestTrue(TEXT("the plays preview says the Volcano is its home"), VolcanoLine().Contains(FString::Printf(TEXT("+%d ON VOLCANO"), GTerrainBonus)));
	TestTrue(TEXT("the staged card previews as Fire"), StagedMonsterElement({ Drake }) == EElement::Fire);
	TestTrue(TEXT("a stack that makes no hand: its first card's"), StagedMonsterElement({ Drake, DeckCard(EDeck::Dragons, 2, ESuit::S) }) == EElement::Fire);
	const FAction A = AINextAction(S);
	TestTrue(TEXT("the AI summons it onto its home, the Volcano"), A.Type == EActionType::Summon && A.CardId == Drake.Id && A.X == 3 && A.Y == 1);
	TestTrue(TEXT("the coach shows it onto the Volcano"), CoachDemo(S, 0, ECoachStep::PlayCard).To == FIntPoint(3, 1));
	TestEqual(TEXT("its home-terrain words"), HomeTerrainHint(CardElement(Drake)), FString::Printf(TEXT("VOLCANO +%d"), GTerrainBonus));
	TestEqual(TEXT("its rival-terrain words"), RivalTerrainHint(CardElement(Drake)), FString::Printf(TEXT("SEA -%d"), GTerrainBonus));
	TestFalse(TEXT("a banner names no suit"), WarlokRun::TalismanText(WarlokRun::ETalisman::GaleBanner).Contains(TEXT("(spades)")));
	return true;
}

} // namespace WarlokElementTests

#endif // WITH_DEV_AUTOMATION_TESTS
