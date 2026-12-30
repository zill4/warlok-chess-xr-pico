// Automation tests for the monster decks (Oct 26 2026), under "Warlok.Core.Monsters.*". Headless like Warlok.Core.
#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "WarlokMonsterDecks.h"
#include "WarlokRun.h"
#include "WarlokArtMap.h"

#define WM_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

#if WITH_DEV_AUTOMATION_TESTS

namespace WarlokMonsterDecksTests
{
using namespace WarlokMonsters;
using WarlokCore::FCard;
using WarlokCore::ESuit;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWMRoster, "Warlok.Core.Monsters.EveryNumberCardIsOneOf21Monsters", WM_TEST_FLAGS)
bool FWMRoster::RunTest(const FString&)
{
	TestEqual(TEXT("105 monsters"), AllMonsterIds().Num(), 105);
	for (int32 d = 1; d <= NumDecks; ++d)
	{
		const EDeck Deck = static_cast<EDeck>(d);
		TSet<FString> Seen;
		for (const ESuit S : { ESuit::S, ESuit::H, ESuit::D, ESuit::C })
		{
			for (int32 Rank = 2; Rank <= 10; ++Rank)
			{
				const FString Id = MonsterId(Deck, Rank, S);
				Seen.Add(Id);
				float H = 0.f;
				if (!RigId(Id, &H)) { AddError(FString::Printf(TEXT("%s %d%d: %s has no rig"), *DeckName(Deck), Rank, static_cast<int32>(S), *Id)); }
				TestFalse(*FString::Printf(TEXT("%s has a name"), *Id), MonsterName(Id).IsEmpty());
				TestTrue(*FString::Printf(TEXT("%s height"), *Id), H >= 50.f && H <= 78.f);
			}
			TestTrue(TEXT("royals stay spells and traps"), MonsterId(Deck, 11, S).IsEmpty() && MonsterId(Deck, 14, S).IsEmpty());
		}
		TestEqual(*FString::Printf(TEXT("%s: 21 monsters for its 36 number cards"), *DeckName(Deck)), Seen.Num(), 21);
	}
	TestEqual(TEXT("undead 6 black is the Wraith Archer pilot"), FString(RigId(TEXT("und_6b"))), FString(TEXT("pilot_wraith_archer")));
	TestEqual(TEXT("9 of clubs, dragons"), MonsterName(MonsterId(EDeck::Dragons, 9, ESuit::C)), FString(TEXT("Volcano Dragon Lord")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWMCards, "Warlok.Core.Monsters.CardIdsCarryTheDeck", WM_TEST_FLAGS)
bool FWMCards::RunTest(const FString&)
{
	FCard Plain; Plain.Id = TEXT("p0-9C"); Plain.Rank = 9; Plain.Suit = ESuit::C;
	FCard Drg = Plain; Drg.Id = TEXT("p0.drg-9C");
	FCard Copy = Plain; Copy.Id = TEXT("p1.sam-x4-7Hb"); Copy.Rank = 7; Copy.Suit = ESuit::H;
	TestEqual(TEXT("plain card: no deck"), static_cast<int32>(DeckOfCard(Plain)), static_cast<int32>(EDeck::None));
	TestEqual(TEXT("tagged card"), static_cast<int32>(DeckOfCard(Drg)), static_cast<int32>(EDeck::Dragons));
	TestEqual(TEXT("run card copy"), MonsterIdOfCard(Copy), FString(TEXT("sam_7r")));
	TestEqual(TEXT("classic name kept"), WarlokCore::MonsterName(Plain).Contains(TEXT("Dragon Lord")), false);
	TestEqual(TEXT("monster name"), WarlokCore::MonsterName(Drg), FString(TEXT("Volcano Dragon Lord")));
	TestEqual(TEXT("figure id is the monster"), WarlokArt::CardFigureId(Drg), FString(TEXT("drg_9c")));
	TestEqual(TEXT("classic figure id"), WarlokArt::CardFigureId(Plain), FString(TEXT("num_9c")));
	TestTrue(TEXT("monster card art"), WarlokArt::CardTexturePath(Drg).StartsWith(TEXT("/Game/WarlokChess/Monsters/drg_9c/T_Card_drg_9c")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWMFusionModel, "Warlok.Core.Monsters.FusionsWearTheirStrongestMonster", WM_TEST_FLAGS)
bool FWMFusionModel::RunTest(const FString&)
{
	// Oct 30 2026 (Justin: "using our pieces that are animated. even for the fusions"): a fusion wears the rigged monster of its
	// strongest number card, on a tie the card of the fusion's element, taller by its hand; its card shows that monster too
	// (Justin, Oct 30: match fusion card art).
	auto Card = [](const TCHAR* Id, int32 Rank, ESuit Suit) { FCard C; C.Id = Id; C.Rank = Rank; C.Suit = Suit; return C; };
	WarlokCore::FPiece F;
	F.Kind = WarlokCore::EPieceKind::Monster;
	F.bFusion = true;
	F.FusionHand = WarlokCore::EHand::Pair;
	F.Element = WarlokCore::EElement::Fire;
	F.FusionCards = { Card(TEXT("p0.drg-9S"), 9, ESuit::S), Card(TEXT("p0.drg-9C"), 9, ESuit::C) };
	TestEqual(TEXT("a pair of 9s of fire: the 9 of clubs"), WarlokArt::PieceModelId(F), FString(TEXT("drg_9c")));
	TestEqual(TEXT("a pair stands 1.1 times as tall"), WarlokArt::PieceModelScale(F), 1.1f);
	TestEqual(TEXT("its card shows the 9 of clubs"), WarlokArt::PieceTexturePath(F), WarlokArt::CardTexturePath(F.FusionCards[1]));
	F.FusionHand = WarlokCore::EHand::Straight;
	F.FusionCards = { Card(TEXT("p1.sam-2D"), 2, ESuit::D), Card(TEXT("p1.sam-3H"), 3, ESuit::H), Card(TEXT("p1.sam-4S"), 4, ESuit::S),
		Card(TEXT("p1.sam-5C"), 5, ESuit::C), Card(TEXT("p1.sam-6H"), 6, ESuit::H) };
	TestEqual(TEXT("a straight to the 6 of hearts: the red 6"), WarlokArt::PieceModelId(F), FString(TEXT("sam_6r")));
	TestEqual(TEXT("a straight stands 1.25 times as tall"), WarlokArt::PieceModelScale(F), 1.25f);
	F.FusionHand = WarlokCore::EHand::Pair;
	F.Element = WarlokCore::EElement::Earth;
	F.FusionCards = { Card(TEXT("p0.drg-x38-KD"), 13, ESuit::D), Card(TEXT("p0.drg-x25-KH"), 13, ESuit::H) };
	TestEqual(TEXT("a pair of kings of earth: the deck's 8 of diamonds"), WarlokArt::PieceModelId(F), FString(TEXT("drg_8d")));
	TestTrue(TEXT("and its card art"), WarlokArt::PieceTexturePath(F).StartsWith(TEXT("/Game/WarlokChess/Monsters/drg_8d/T_Card_drg_8d")));
	F.FusionCards = { Card(TEXT("p0-7S"), 7, ESuit::S), Card(TEXT("p0-7H"), 7, ESuit::H) };
	TestEqual(TEXT("classic cards keep the fusion's statue"), WarlokArt::PieceModelId(F), WarlokArt::PieceFigureId(F));
	TestEqual(TEXT("at its own size"), WarlokArt::PieceModelScale(F), 1.f);
	TestFalse(TEXT("and the fusion's own art"), WarlokArt::PieceTexturePath(F).StartsWith(TEXT("/Game/WarlokChess/Monsters/")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWMLeaderModel, "Warlok.Core.Monsters.LeadersWearRiggedMonsters", WM_TEST_FLAGS)
bool FWMLeaderModel::RunTest(const FString&)
{
	// Oct 30 2026 (Justin: animate the leaders): each leader wears the rigged monster most like its portrait, at a captain's 90 cm.
	TestEqual(TEXT("The Ronin: the Ronin Duelist"), WarlokArt::LeaderModelId(TEXT("leader_ronin")), FString(TEXT("sam_5b")));
	TestEqual(TEXT("Hana: the Naginata Maiden"), WarlokArt::LeaderModelId(TEXT("leader_hana")), FString(TEXT("sam_5r")));
	TestEqual(TEXT("Ottilie: the Vampire Lady"), WarlokArt::LeaderModelId(TEXT("leader_ottilie")), FString(TEXT("und_7r")));
	for (const TCHAR* Who : { TEXT("leader_vesper"), TEXT("leader_celestine"), TEXT("leader_mira"), TEXT("leader_silas"), TEXT("leader_red_count") })
	{
		TestFalse(*FString::Printf(TEXT("%s wears a monster"), Who), WarlokArt::LeaderModelId(Who).IsEmpty());
	}
	TestTrue(TEXT("an unknown figure keeps its statue"), WarlokArt::LeaderModelId(TEXT("leader_nobody")).IsEmpty());
	TestEqual(TEXT("a 60 cm monster stands 1.5 times as tall"), WarlokArt::LeaderModelScale(TEXT("sam_5b")), 1.5f);
	WarlokCore::FPiece L;
	L.Kind = WarlokCore::EPieceKind::Leader;
	L.Owner = 0;
	TestEqual(TEXT("your leader on the board"), WarlokArt::PieceModelId(L), FString(TEXT("sam_5b")));
	TestEqual(TEXT("at a captain's height"), WarlokArt::PieceModelScale(L), 1.5f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWMRun, "Warlok.Core.Monsters.MonsterDeckRunsAndRivals", WM_TEST_FLAGS)
bool FWMRun::RunTest(const FString&)
{
	using namespace WarlokRun;
	for (const EStarterDeck D : { EStarterDeck::Samurai, EStarterDeck::Dragons, EStarterDeck::Arcane, EStarterDeck::Undead, EStarterDeck::Golems })
	{
		const FRunState Run = StartRun(9, D);
		TestEqual(*FString::Printf(TEXT("%s: 52 cards"), *StarterDeckName(D)), Run.Deck.Num(), 52);
		int32 Royals = 0;
		for (const FCard& C : Run.Deck)
		{
			Royals += C.Rank >= 11 ? 1 : 0;
			if (DeckOfCard(C) != MonsterDeckOf(D)) { AddError(FString::Printf(TEXT("%s: card %s is not in the deck"), *StarterDeckName(D), *C.Id)); break; }
		}
		TestEqual(*FString::Printf(TEXT("%s: the full 52's 16 royals"), *StarterDeckName(D)), Royals, 16);
		TestFalse(TEXT("blurb"), StarterDeckBlurb(D).IsEmpty());
	}
	TestEqual(TEXT("classic decks stay classic"), static_cast<int32>(DeckOfCard(StartRun(9, EStarterDeck::TwinSuits).Deck[0])), static_cast<int32>(EDeck::None));
	// Each court rival plays their monster deck; Mira mirrors yours (Oct 29), so she is classic only against a classic deck.
	for (const EStarterDeck Mine : { EStarterDeck::Standard, EStarterDeck::Golems })
	{
		FRunState Run = StartRun(9, Mine);
		for (int32 N = 0; N < NumNodes(); ++N)
		{
			Run.Node = N;
			const EDeck Want = WarlokMonsters::RivalDeck(GetNode(N).Id, MonsterDeckOf(Mine));
			for (const FCard& C : RivalDeck(Run)) { if (DeckOfCard(C) != Want) { AddError(FString::Printf(TEXT("node %d card %s"), N, *C.Id)); break; } }
		}
	}
	TestEqual(TEXT("Hana: Samurai"), static_cast<int32>(WarlokMonsters::RivalDeck(TEXT("c1"), EDeck::Golems)), static_cast<int32>(EDeck::Samurai));
	TestEqual(TEXT("Celestine: Dragons"), static_cast<int32>(WarlokMonsters::RivalDeck(TEXT("boss"), EDeck::Golems)), static_cast<int32>(EDeck::Dragons));
	TestEqual(TEXT("Mira mirrors your deck"), static_cast<int32>(WarlokMonsters::RivalDeck(TEXT("n1"), EDeck::Golems)), static_cast<int32>(EDeck::Golems));
	TestEqual(TEXT("Mira against a classic deck"), static_cast<int32>(WarlokMonsters::RivalDeck(TEXT("n1"), EDeck::None)), static_cast<int32>(EDeck::None));
	// Oct 29 (Justin): a run starts with one of the five monster decks.
	const TArray<EStarterDeck> Picks = PlayerStarterDecks();
	TestEqual(TEXT("five decks to pick from"), Picks.Num(), 5);
	TSet<int32> Seen;
	for (const EStarterDeck D : Picks)
	{
		TestTrue(TEXT("each pick is a monster deck"), MonsterDeckOf(D) != EDeck::None);
		Seen.Add(static_cast<int32>(MonsterDeckOf(D)));
	}
	TestEqual(TEXT("all five different"), Seen.Num(), 5);
	return true;
}

// The AI's bluff roll and the trace hashes see the classic card ids, so a monster deck plays exactly as the classic cards.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWMClassic, "Warlok.Core.Monsters.RulesSeeTheClassicCards", WM_TEST_FLAGS)
bool FWMClassic::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("one card"), WarlokMonsters::ClassicIds(TEXT("p1.sam-9C")), FString(TEXT("p1-9C")));
	TestEqual(TEXT("a fusion key"), WarlokMonsters::ClassicIds(TEXT("p0.drg-x3-9C+p0.drg-4H")), FString(TEXT("p0-x3-9C+p0-4H")));
	TestEqual(TEXT("an action string"), WarlokMonsters::ClassicIds(TEXT("summon p1.gol-10D 3,4 down atk")), FString(TEXT("summon p1-10D 3,4 down atk")));
	TestEqual(TEXT("classic ids untouched"), WarlokMonsters::ClassicIds(TEXT("move M7 2,2")), FString(TEXT("move M7 2,2")));
	return true;
}
}

#endif // WITH_DEV_AUTOMATION_TESTS
