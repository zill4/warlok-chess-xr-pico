// Automation tests for the run loop (Backlog D), under "Warlok.Core.Run.*". Headless like Warlok.Core.
#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "WarlokRunSave.h"
#include "WarlokRun.h"

#define WR_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

#if WITH_DEV_AUTOMATION_TESTS

namespace WarlokRunTests
{
using namespace WarlokRun;
using WarlokCore::FState;

/** The seed the packaged -WarlokRunAutoPlay demo uses (the auto picks win every duel of the run). */
static constexpr uint32 GDemoRunSeed = 1; // Nov 22 (overnight overhaul: 7-card Balatro hand, synergy draw, +5 terrain, terrain-shifting spells, Fusion Bursts, Battle Conquest): AI-vs-AI winners 1-300: 26 seeds starting at 1. Was 12 (Nov 20, playtest 26). Was 130 (Nov 11, playtest 18). Was 5 (Nov 2). Was 4677 (Nov 1). Was 146 (Oct 31). Was 55/85/10 (Oct 30). Was 520 (Oct 29). Was 29 (playtest 11). Was 54 (Oct 24). Was 44/122/124/37.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRNodes, "Warlok.Core.Run.PlaceholderRunIsLinearAndEndsInBoss", WR_TEST_FLAGS)
bool FWRNodes::RunTest(const FString&)
{
	// Oct 24: 6 tables, two per castle (court, then holder); the realm keeps its three castles.
	TestEqual(TEXT("6 placeholder tables"), NumNodes(), 6);
	TestEqual(TEXT("3 castles"), NumCastles(), 3);
	for (int32 c = 0; c < NumCastles(); ++c) { TestEqual(*FString::Printf(TEXT("castle %d has 2 tables"), c), TablesInCastle(c), 2); }
	for (int32 i = 0; i < NumNodes(); ++i)
	{
		const FRunNode& N = GetNode(i);
		const bool bLast = i == NumNodes() - 1;
		if (N.bBoss != bLast) { AddError(FString::Printf(TEXT("node %d boss flag wrong"), i)); }
		if (!WarlokCore::FindMap(N.MapId)) { AddError(FString::Printf(TEXT("node %d map %s missing"), i, N.MapId)); }
		if (N.AltMapId && !WarlokCore::FindMap(N.AltMapId)) { AddError(FString::Printf(TEXT("node %d alt map %s missing"), i, N.AltMapId)); }
		TestEqual(*FString::Printf(TEXT("node %d castle"), i), NodeCastle(i), i / 2);
		TestEqual(*FString::Printf(TEXT("node %d table in castle"), i), TableInCastle(i), i % 2);
		TestTrue(*FString::Printf(TEXT("node %d takes its castle on the 2nd table"), i), TakesCastle(i) == (i % 2 == 1));
		if (i > 0 && Bounty(i) < Bounty(i - 1)) { AddError(TEXT("the bounty should not drop along the run")); }
		if (FString(N.Intro).IsEmpty()) { AddError(TEXT("missing intro line")); }
		if (N.bBoss && (!N.Dialogue[0] || !N.Dialogue[1])) { AddError(TEXT("boss needs two dialogue lines")); }
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRFlow, "Warlok.Core.Run.FlowMapDuelCashierBossSummary", WR_TEST_FLAGS)
bool FWRFlow::RunTest(const FString&)
{
	FRunState Run = StartRun(7);
	TestTrue(TEXT("starts on the map"), Run.Phase == EPhase::Map);
	TestEqual(TEXT("52-card run deck"), Run.Deck.Num(), 52);
	EnterNode(Run);
	TestTrue(TEXT("node 1 goes straight to the duel"), Run.Phase == EPhase::Duel);

	FState Won = MakeDuel(Run);
	Won.Winner = 0;
	Won.Turn = 12;
	RecordDuel(Run, Won, 2, static_cast<int32>(WarlokCore::EHand::Flush));
	TestTrue(TEXT("win -> the cashier (Justin, Oct 30: it replaces the reward pick)"), Run.Phase == EPhase::Shop);
	TestEqual(TEXT("no free card"), Run.Deck.Num(), 52);
	TestEqual(TEXT("3 offers"), Run.Offers.Num(), 3);
	TestEqual(TEXT("2 packs"), Run.Packs.Num(), 2);
	for (const FOffer& O : Run.Offers)
	{
		if (O.Card.Rank < 5) { AddError(TEXT("a cashier card below the placeholder min rank")); }
	}

	// Buying a card adds it to the run deck and costs its price in tokens; not twice, and never the last token.
	Run.Tokens = 5000;
	const WarlokCore::FCard Offer = Run.Offers[0].Card;
	TestTrue(TEXT("buy"), BuyOffer(Run, 0));
	TestFalse(TEXT("no double buy"), BuyOffer(Run, 0));
	TestTrue(TEXT("bought card in deck"), Run.Deck.Contains(Offer));
	TestEqual(TEXT("tokens spent"), Run.Tokens, 5000 - PriceOf(Run, CardPrice(Offer)));
	TestTrue(TEXT("buy pair pack"), BuyPack(Run, 0));
	TestEqual(TEXT("deck after buys"), Run.Deck.Num(), 52 + 1 + 2);
	Run.Tokens = 1;
	TestFalse(TEXT("on 1 token: no card"), BuyOffer(Run, 1));
	TestFalse(TEXT("on 1 token: no reroll"), Reroll(Run));

	// The next duel uses the grown run deck (hand + deck), all ids unique.
	LeaveShop(Run);
	TestTrue(TEXT("shop -> map"), Run.Phase == EPhase::Map);
	TestEqual(TEXT("node 2"), Run.Node, 1);
	EnterNode(Run);
	const FState Next = MakeDuel(Run);
	TestEqual(TEXT("duel uses the run deck"), Next.Players[0].Hand.Num() + Next.Players[0].Deck.Num(), Run.Deck.Num());
	TSet<FString> Ids;
	for (const WarlokCore::FCard& C : Run.Deck) { Ids.Add(C.Id); }
	TestEqual(TEXT("unique card ids"), Ids.Num(), Run.Deck.Num());

	// Clear the tables up to the boss: dialogue first, a win ends the run on the summary (no cashier after the boss).
	FState W2 = Next; W2.Winner = 0;
	RecordDuel(Run, W2, 0, -1);
	LeaveShop(Run);
	while (!CurrentNode(Run).bBoss && Run.Phase == EPhase::Map)
	{
		EnterNode(Run);
		TestTrue(TEXT("a non-boss table goes straight to the duel"), Run.Phase == EPhase::Duel);
		FState Wn = MakeDuel(Run); Wn.Winner = 0;
		RecordDuel(Run, Wn, 0, -1);
		TestTrue(TEXT("win -> the cashier"), Run.Phase == EPhase::Shop);
		LeaveShop(Run);
	}
	TestTrue(TEXT("boss node"), CurrentNode(Run).bBoss);
	TestEqual(TEXT("boss is the last table"), Run.Node, NumNodes() - 1);
	EnterNode(Run);
	TestTrue(TEXT("boss -> dialogue"), Run.Phase == EPhase::Dialogue);
	FinishDialogue(Run);
	TestTrue(TEXT("dialogue -> duel"), Run.Phase == EPhase::Duel);
	FState W3 = MakeDuel(Run); W3.Winner = 0;
	RecordDuel(Run, W3, 1, static_cast<int32>(WarlokCore::EHand::Pair));
	TestTrue(TEXT("boss win -> summary"), Run.Phase == EPhase::Summary);
	TestEqual(TEXT("every table won"), Run.DuelsWon, NumNodes());
	TestEqual(TEXT("fusions tallied"), Run.Fusions, 3);
	TestEqual(TEXT("best hand kept"), Run.BestHand, static_cast<int32>(WarlokCore::EHand::Flush));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRDefeat, "Warlok.Core.Run.LossEndsRunOnDefeat", WR_TEST_FLAGS)
bool FWRDefeat::RunTest(const FString&)
{
	FRunState Run = StartRun(3);
	EnterNode(Run);
	FState Lost = MakeDuel(Run);
	Lost.Winner = 1;
	RecordDuel(Run, Lost, 0, -1);
	TestTrue(TEXT("loss -> defeat"), Run.Phase == EPhase::Defeat);
	TestEqual(TEXT("no cashier on a loss"), Run.Offers.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRChipStacks, "Warlok.Core.Run.ChipsStackLikeTheCase", WR_TEST_FLAGS)
bool FWRChipStacks::RunTest(const FString&)
{
	// Oct 31 2026 (Justin: chips, 100 to start; the rack stacks them like the case's tray): 25s, 10s, 5s and 1s, always exact.
	int32 S[4];
	WarlokCore::ChipStacks(100, S);
	TestTrue(TEXT("100: one 25, four 10s, six 5s, five 1s"), S[0] == 1 && S[1] == 4 && S[2] == 6 && S[3] == 5);
	WarlokCore::ChipStacks(0, S);
	TestTrue(TEXT("0: none"), S[0] == 0 && S[1] == 0 && S[2] == 0 && S[3] == 0);
	bool bExact = true;
	for (int32 N = 0; N <= 1000; ++N)
	{
		WarlokCore::ChipStacks(N, S);
		bExact &= S[0] >= 0 && S[1] >= 0 && S[2] >= 0 && S[3] >= 0 && 25 * S[0] + 10 * S[1] + 5 * S[2] + S[3] == N;
	}
	TestTrue(TEXT("every count from 0 to 1000 exact"), bExact);
	TestEqual(TEXT("one chip"), WarlokCore::ChipsText(1), FString(TEXT("1 CHIP")));
	TestEqual(TEXT("chips"), WarlokCore::ChipsText(5), FString(TEXT("5 CHIPS")));
	TestEqual(TEXT("signed, lower case"), WarlokCore::ChipsText(-1, false, true), FString(TEXT("-1 chip")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRTokens, "Warlok.Core.Run.TokensAreYourLP", WR_TEST_FLAGS)
bool FWRTokens::RunTest(const FString&)
{
	// Justin, Oct 30 2026: the tokens you win are your LP; the cashier takes them, down to 1; the rival starts on 4000.
	// Oct 31: both are chips; the rival starts on 100.
	FRunState Run = StartRun(7);
	TestEqual(TEXT("a run starts on a duel's chips"), Run.Tokens, WarlokCore::GStartLP);
	EnterNode(Run);
	Run.Tokens = 60;
	FState Duel = MakeDuel(Run);
	TestEqual(TEXT("you start on your chips"), Duel.Players[0].LP, 60);
	TestEqual(TEXT("a heal restores up to them"), Duel.Players[0].MaxLP, 60);
	TestEqual(TEXT("the rival on 100"), Duel.Players[1].LP, WarlokCore::GStartLP);
	TestEqual(TEXT("the bounty's first table"), Bounty(0), 10);
	TestEqual(TEXT("the last before the boss"), Bounty(NumNodes() - 2), 18);
	Duel.Winner = 0;
	Duel.Players[0].LP = 30;
	RecordDuel(Run, Duel, 0, -1);
	TestTrue(TEXT("a win opens the cashier"), Run.Phase == EPhase::Shop);
	TestEqual(TEXT("chips left"), Run.LastLPLeft, 30);
	TestEqual(TEXT("bounty"), Run.LastBounty, 10);
	TestEqual(TEXT("chips = chips left + bounty"), Run.Tokens, 40);
	// All but the last token.
	const int32 P0 = PriceOf(Run, Run.Offers[0].Price);
	TestFalse(TEXT("a price that would leave 0 is refused"), CanAfford(Run, Run.Tokens));
	Run.Tokens = P0 + 1;
	TestTrue(TEXT("spend all but 1"), BuyOffer(Run, 0));
	TestEqual(TEXT("1 chip left"), Run.Tokens, 1);
	TestEqual(TEXT("spent counted"), Run.TokensSpent, P0);
	TestFalse(TEXT("no card on 1"), BuyOffer(Run, 1));
	TestFalse(TEXT("no pack on 1"), BuyPack(Run, 0));
	TestFalse(TEXT("no reroll on 1"), Reroll(Run));
	TestFalse(TEXT("no burn on 1"), CanBurn(Run));
	LeaveShop(Run);
	EnterNode(Run);
	TestEqual(TEXT("into the next duel on 1 chip"), MakeDuel(Run).Players[0].LP, 1);

	// A heal restores up to the chips you brought in (Q of hearts: 10).
	Run.Tokens = 50;
	FState H = MakeDuel(Run);
	H.Players[0].LP = 45;
	H.Players[0].Hand = { WarlokCore::MakeCard(TEXT("q"), 12, WarlokCore::ESuit::H) };
	const WarlokCore::FResult R = WarlokCore::ApplyAction(H, WarlokCore::FAction::Spell(TEXT("q")));
	TestTrue(TEXT("heal cast"), R.Ok());
	TestEqual(TEXT("healed to the chips brought in"), R.State.Players[0].LP, 50);

	// The price knob and the cashier's numbers.
	const int32 Keep = GPricePercent;
	GPricePercent = 150;
	TestEqual(TEXT("prices x1.5"), PriceOf(Run, 10), 15);
	GPricePercent = Keep;
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRTalismanOffer, "Warlok.Core.Run.CashierOffersOneTalismanUpToFive", WR_TEST_FLAGS)
bool FWRTalismanOffer::RunTest(const FString&)
{
	// Justin, Oct 30 2026: "maxed at 5 at a time ... really expensive and be only offered one at a time".
	for (uint8 t = 1; t < static_cast<uint8>(ETalisman::Count); ++t)
	{
		const ETalisman T = static_cast<ETalisman>(t);
		TestFalse(*FString::Printf(TEXT("talisman %d has a name"), t), TalismanName(T).IsEmpty());
		TestFalse(*FString::Printf(TEXT("talisman %d has its text"), t), TalismanText(T).IsEmpty());
		TestTrue(*FString::Printf(TEXT("talisman %d is expensive"), t), TalismanBasePrice(T) >= 15);
	}
	auto WinFirst = [](FRunState& R)
	{
		EnterNode(R);
		FState W = MakeDuel(R);
		W.Winner = 0;
		RecordDuel(R, W, 0, -1);
	};
	FRunState Run = StartRun(7);
	WinFirst(Run);
	TestTrue(TEXT("the cashier offers a talisman"), Run.TalismanOffer != ETalisman::None);
	const ETalisman T = Run.TalismanOffer;
	const int32 Price = PriceOf(Run, TalismanBasePrice(T), true);
	Run.Tokens = Price;
	TestFalse(TEXT("not with your last token"), BuyTalisman(Run));
	Run.Tokens = Price + 5;
	TestTrue(TEXT("bought"), BuyTalisman(Run));
	TestEqual(TEXT("paid"), Run.Tokens, 5);
	TestTrue(TEXT("held"), HasTalisman(Run, T));
	TestFalse(TEXT("one a cashier"), BuyTalisman(Run));
	Run.Tokens = 50;
	TestTrue(TEXT("a reroll"), Reroll(Run));
	TestTrue(TEXT("keeps the talisman"), Run.TalismanOffer == T && Run.bTalismanSold);
	LeaveShop(Run);
	TestTrue(TEXT("gone with the cashier"), Run.TalismanOffer == ETalisman::None);

	// The offer is always one you don't hold; with five held there is none.
	for (uint32 Seed = 1; Seed <= 40; ++Seed)
	{
		FRunState R = StartRun(Seed);
		R.Talismans = { ETalisman::LacquerWard, ETalisman::DeepPocket, ETalisman::GaleBanner, ETalisman::HouseMarker };
		WinFirst(R);
		TestTrue(TEXT("a fifth offered"), R.TalismanOffer != ETalisman::None);
		TestFalse(TEXT("not one you hold"), HasTalisman(R, R.TalismanOffer));
	}
	FRunState Full = StartRun(3);
	Full.Talismans = { ETalisman::LacquerWard, ETalisman::DeepPocket, ETalisman::GaleBanner, ETalisman::HouseMarker, ETalisman::LuckyThread };
	WinFirst(Full);
	TestTrue(TEXT("five held: none offered"), Full.TalismanOffer == ETalisman::None);
	TestFalse(TEXT("and none bought"), BuyTalisman(Full));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRShopGoods, "Warlok.Core.Run.Shop.TheCagesSixGoods", WR_TEST_FLAGS)
bool FWRShopGoods::RunTest(const FString&)
{
	// Playtest 13 (Justin, 2026-11-28: "make the shop screen simpler ... we have card packs we can open, a cashier thing we can throw
	// chips into", then "Yes" to the shop selling only the cage's six goods): warlok.Balance.ShopGoods 1. Two talismans, the two
	// packs, the reroll and the burn; no single cards; a reroll deals what is unsold again.
	auto WinFirst = [](FRunState& R)
	{
		EnterNode(R);
		FState W = MakeDuel(R);
		W.Winner = 0;
		RecordDuel(R, W, 0, -1);
		if (R.Phase == EPhase::Reward) { PickCard(R, 0); } // run v2's free pick, when it is on
	};
	{
		// Today (the switch off): three cards, two packs, one talisman, as before.
		TGuardValue<int32> Off(GShopGoods, 0);
		FRunState Run = StartRun(7);
		WinFirst(Run);
		TestEqual(TEXT("today: three single cards"), Run.Offers.Num(), 3);
		TestEqual(TEXT("today: two packs"), Run.Packs.Num(), 2);
		TestTrue(TEXT("today: one talisman, no second"), Run.TalismanOffer != ETalisman::None && Run.TalismanOffer2 == ETalisman::None);
		TestFalse(TEXT("today: nothing in the second slot to buy"), BuyTalisman(Run, 1));
	}
	TGuardValue<int32> On(GShopGoods, 1);
	for (uint32 Seed = 1; Seed <= 40; ++Seed)
	{
		FRunState R = StartRun(Seed);
		WinFirst(R);
		TestEqual(TEXT("the cashier is open"), static_cast<int32>(R.Phase), static_cast<int32>(EPhase::Shop));
		TestEqual(TEXT("no single cards"), R.Offers.Num(), 0);
		TestEqual(TEXT("two packs"), R.Packs.Num(), 2);
		TestTrue(TEXT("two talismans"), R.TalismanOffer != ETalisman::None && R.TalismanOffer2 != ETalisman::None);
		TestTrue(TEXT("two different ones"), R.TalismanOffer != R.TalismanOffer2);
		TestFalse(TEXT("neither sold"), R.bTalismanSold || R.bTalisman2Sold);
	}
	FRunState Run = StartRun(7);
	WinFirst(Run);
	const ETalisman A = Run.TalismanOffer, B = Run.TalismanOffer2;
	Run.Tokens = 200;
	const int32 Deck0 = Run.Deck.Num();
	TestTrue(TEXT("the second talisman bought"), BuyTalisman(Run, 1));
	TestTrue(TEXT("held, and its slot sold"), HasTalisman(Run, B) && Run.bTalisman2Sold && !Run.bTalismanSold);
	TestEqual(TEXT("paid its price"), Run.Tokens, 200 - PriceOf(Run, TalismanBasePrice(B), true));
	TestFalse(TEXT("not twice"), BuyTalisman(Run, 1));
	TestTrue(TEXT("the Pair Pack bought"), BuyPack(Run, 0));
	TestEqual(TEXT("its two cards in the deck"), Run.Deck.Num(), Deck0 + 2);
	// A reroll: the sold slots stay as they sold, the unsold talisman and the unsold pack are dealt again.
	const FPack Sold = Run.Packs[0];
	const int32 Before = Run.Tokens;
	TestTrue(TEXT("a reroll"), Reroll(Run));
	TestEqual(TEXT("paid for"), Run.Tokens, Before - PriceOf(Run, RerollPrice()));
	TestEqual(TEXT("still no single cards"), Run.Offers.Num(), 0);
	TestTrue(TEXT("the sold pack stays sold, the same cards"), Run.Packs[0].bSold && Run.Packs[0].Cards.Num() == Sold.Cards.Num() && Run.Packs[0].Cards[0] == Sold.Cards[0]);
	TestFalse(TEXT("the other pack is for sale"), Run.Packs[1].bSold);
	TestTrue(TEXT("the sold talisman's slot keeps it"), Run.TalismanOffer2 == B && Run.bTalisman2Sold);
	TestTrue(TEXT("the first slot has one you don't hold"), Run.TalismanOffer != ETalisman::None && !HasTalisman(Run, Run.TalismanOffer) && !Run.bTalismanSold);
	{
		// Over many rerolls the unsold talisman does change (it is dealt from the ones not held).
		bool bChanged = false;
		FRunState R2 = Run;
		R2.Tokens = 500;
		for (int32 k = 0; k < 12 && !bChanged; ++k) { Reroll(R2); bChanged = R2.TalismanOffer != Run.TalismanOffer; }
		TestTrue(TEXT("a reroll can deal a new talisman"), bChanged);
	}
	TestTrue(TEXT("the first talisman bought too"), BuyTalisman(Run, 0));
	TestEqual(TEXT("two held"), Run.Talismans.Num(), 2);
	// With four held there is room for one: the second slot is empty.
	{
		FRunState R = StartRun(11);
		R.Talismans = { ETalisman::LacquerWard, ETalisman::DeepPocket, ETalisman::GaleBanner, ETalisman::HouseMarker };
		WinFirst(R);
		TestTrue(TEXT("room for one: one offered"), R.TalismanOffer != ETalisman::None && R.TalismanOffer2 == ETalisman::None);
		TestFalse(TEXT("not one you hold"), HasTalisman(R, R.TalismanOffer));
	}
	// The save keeps the second slot (version 5), and the cashier closes it.
	{
		FRunState R = StartRun(5);
		WinFirst(R);
		R.Tokens = 200;
		BuyTalisman(R, 1);
		WarlokRun::FRunSave Save;
		Save.Run = R;
		TArray<uint8> Bytes;
		WriteRunSave(Save, Bytes);
		WarlokRun::FRunSave Back;
		TestTrue(TEXT("the save reads back"), ReadRunSave(Bytes, Back));
		TestTrue(TEXT("with the second talisman and its sold mark"), Back.Run.TalismanOffer2 == R.TalismanOffer2 && Back.Run.bTalisman2Sold);
		LeaveShop(R);
		TestTrue(TEXT("gone with the cashier"), R.TalismanOffer2 == ETalisman::None && !R.bTalisman2Sold);
	}
	// The hands-free shopper buys from the cage too.
	{
		FRunState R = StartRun(9);
		WinFirst(R);
		R.Tokens = 400;
		AutoShop(R);
		TestTrue(TEXT("the sim bought both talismans and both packs"), R.bTalismanSold && R.bTalisman2Sold && R.Packs[0].bSold && R.Packs[1].bSold);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRTalismanEffects, "Warlok.Core.Run.TalismansInTheDuel", WR_TEST_FLAGS)
bool FWRTalismanEffects::RunTest(const FString&)
{
	using namespace WarlokCore;
	FRunState Run = StartRun(7);
	EnterNode(Run);
	const FState Plain = MakeDuel(Run);
	Run.Talismans = { ETalisman::DeepPocket, ETalisman::LacquerWard, ETalisman::LuckyThread };
	const FState S = MakeDuel(Run);
	TestEqual(TEXT("Deep Pocket: a 6th card"), S.Players[0].Hand.Num(), Plain.Players[0].Hand.Num() + 1);
	TestEqual(TEXT("Deep Pocket: off the deck"), S.Players[0].Deck.Num(), Plain.Players[0].Deck.Num() - 1);
	TestEqual(TEXT("Lacquer Ward"), S.Players[0].Perks.LeaderGuard, 3);
	TestTrue(TEXT("Lucky Thread"), S.Players[0].Perks.bLastStand);
	TestEqual(TEXT("the rival has none"), S.Players[1].Perks.LeaderGuard, 0);

	// A banner: that element's monsters +2 ATK and DEF; the others nothing.
	Run.Talismans = { ETalisman::TideBanner };
	const FState B = MakeDuel(Run);
	FPiece Tide;
	Tide.Id = TEXT("t");
	Tide.Owner = 0;
	Tide.Kind = EPieceKind::Monster;
	Tide.X = 3;
	Tide.Y = 3;
	Tide.BaseAtk = 10;
	Tide.BaseDef = 8;
	Tide.Element = EElement::Water;
	FPiece Gale = Tide;
	Gale.Element = EElement::Wind;
	TestEqual(TEXT("Tide Banner: ATK"), EffectiveAtk(B, Tide) - EffectiveAtk(Plain, Tide), 2);
	TestEqual(TEXT("Tide Banner: DEF"), EffectiveDef(B, Tide) - EffectiveDef(Plain, Tide), 2);
	TestEqual(TEXT("not a Gale monster"), EffectiveAtk(B, Gale) - EffectiveAtk(Plain, Gale), 0);
	FPiece Theirs = Tide;
	Theirs.Owner = 1;
	TestEqual(TEXT("not the rival's"), EffectiveAtk(B, Theirs) - EffectiveAtk(Plain, Theirs), 0);

	// Lacquer Ward and Lucky Thread on a direct hit (the perks, here on the rival's leader).
	FPiece A = Tide;
	A.Id = TEXT("A");
	A.Element = EElement::None;
	A.BaseAtk = 13;
	A.X = 3;
	A.Y = 5;
	FState D = NewGame(1);
	D.Pieces.Add(A);
	D.Players[1].Perks.LeaderGuard = 3;
	D = ApplyAction(D, FAction::MoveTo(TEXT("A"), 3, 6)).State;
	TestEqual(TEXT("Lacquer Ward: 3 fewer"), D.Players[1].LP, GStartLP - 10);
	FState L = NewGame(1);
	L.Pieces.Add(A);
	L.Players[1].LP = 9;
	L.Players[1].Perks.bLastStand = true;
	L = ApplyAction(L, FAction::MoveTo(TEXT("A"), 3, 6)).State;
	TestEqual(TEXT("Lucky Thread: on 1 chip"), L.Players[1].LP, 1);
	TestFalse(TEXT("still in the duel"), L.IsOver());
	TestFalse(TEXT("spent"), L.Players[1].Perks.bLastStand);

	// The House Marker and the Croupier's Wink work at the cashier.
	FRunState C = StartRun(7);
	TestEqual(TEXT("plain bounty"), BountyFor(C, 2), Bounty(2));
	TestEqual(TEXT("plain price"), PriceOf(C, 10), 10);
	C.Talismans = { ETalisman::HouseMarker, ETalisman::CroupiersWink };
	TestEqual(TEXT("House Marker: +5"), BountyFor(C, 2), Bounty(2) + 5);
	TestEqual(TEXT("Croupier's Wink: a quarter off"), PriceOf(C, 12), 9);
	TestEqual(TEXT("rounded down to a whole chip"), PriceOf(C, 10), 7);
	TestEqual(TEXT("not off a talisman"), PriceOf(C, 20, true), 20);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRSim, "Warlok.Core.Run.DemoSeedWinsWholeRun", WR_TEST_FLAGS)
bool FWRSim::RunTest(const FString&)
{
	// The packaged autoplay demo (-WarlokRunAutoPlay -WarlokRunSeed=GDemoRunSeed, 5 since Nov 2) must reach the win summary.
	const FRunSim Sim = SimulateRun(GDemoRunSeed);
	TestTrue(TEXT("demo run wins"), Sim.bWon);
	TestEqual(TEXT("all nodes cleared"), Sim.NodesCleared, NumNodes());
	int32 Wins = 0;
	TArray<FString> Winners;
	int32 Cleared[8] = {};
	// After a rules change, run it once with -WarlokRunScan=10000 to find the next demo seed (about 85 s, Nov 1).
	uint32 ScanTo = 300;
	FParse::Value(FCommandLine::Get(), TEXT("WarlokRunScan="), ScanTo);
	for (uint32 Seed = 1; Seed <= ScanTo; ++Seed)
	{
		const FRunSim S = SimulateRun(Seed);
		if (Seed <= 20) { Wins += S.bWon ? 1 : 0; }
		if (S.bWon && Winners.Num() < 40) { Winners.Add(FString::FromInt(Seed)); }
		++Cleared[FMath::Clamp(S.NodesCleared, 0, 7)];
	}
	AddInfo(FString::Printf(TEXT("WARLOK_RUN winning seeds 1-%u: %s"), ScanTo, *FString::Join(Winners, TEXT(","))));
	AddInfo(FString::Printf(TEXT("WARLOK_RUN tables cleared over seeds 1-%u (0..6): %d %d %d %d %d %d %d"), ScanTo,
		Cleared[0], Cleared[1], Cleared[2], Cleared[3], Cleared[4], Cleared[5], Cleared[6]));
	AddInfo(FString::Printf(TEXT("WARLOK_RUN demo seed %u turns %d/%d/%d/%d/%d/%d deck %d tokens %d talismans %d fusions %d; AI-vs-AI run wins %d/20"),
		GDemoRunSeed, Sim.DuelTurns[0], Sim.DuelTurns[1], Sim.DuelTurns[2], Sim.DuelTurns[3], Sim.DuelTurns[4], Sim.DuelTurns[5],
		Sim.DeckSize, Sim.Tokens, Sim.Talismans, Sim.Fusions, Wins));
	return true;
}

/** Your seat (the full AI, a fresh Samurai deck, 100 chips) against one table's rival at a given skill. */
struct FSkillSeries
{
	int32 Duels = 0, Wins = 0, Turns = 0, ChipsOnWin = 0, RivalChipsOnLoss = 0;
	int32 Hands[10] = {};   // the rival's fusions, by WarlokCore::EHand
	int32 Summons = 0, SummonAtk = 0, BestAtk = 0, Passes = 0;
};

static FSkillSeries PlaySkillSeries(int32 Node, int32 Skill, int32 Duels)
{
	using namespace WarlokCore;
	FSkillSeries Out;
	for (int32 i = 1; i <= Duels; ++i)
	{
		FRunState Run = StartRun(static_cast<uint32>(i) * 7919u + Node * 101u, EStarterDeck::Samurai);
		Run.Node = Node;
		FState Start = MakeDuel(Run);
		Start.Players[1].AISkill = Skill;
		int32 Best = 0;
		const FSimSummary Sum = SimulateAIGameFrom(Start, [&Out, &Best](const FState& Before, const FAction& A, const FResult& R)
		{
			if (Before.Current != 1) { return; }
			for (const WarlokCore::FEvent& E : R.Events)
			{
				if (E.Kind == EEventKind::Fusion) { ++Out.Hands[FMath::Clamp(static_cast<int32>(E.Hand), 0, 9)]; }
			}
			if (A.Type == EActionType::Fuse || A.Type == EActionType::Summon)
			{
				const FString Id = R.Events.Num() ? R.Events[0].PieceId : FString();
				if (const FPiece* P = FindPiece(R.State, Id))
				{
					if (A.Type == EActionType::Summon) { ++Out.Summons; Out.SummonAtk += P->BaseAtk; }
					Best = FMath::Max(Best, P->BaseAtk);
				}
			}
		});
		++Out.Duels;
		Out.Turns += Sum.Turn;
		Out.BestAtk += Best;
		if (Sum.Winner == 0) { ++Out.Wins; Out.ChipsOnWin += Sum.LP0; }
		else { Out.RivalChipsOnLoss += Sum.LP1; }
	}
	return Out;
}

static FString SkillLine(int32 Node, int32 Skill, const FSkillSeries& F)
{
	const float D = FMath::Max(1.f, (float)F.Duels);
	const int32 Fusions = F.Hands[1] + F.Hands[2] + F.Hands[3] + F.Hands[4] + F.Hands[5] + F.Hands[6] + F.Hands[7] + F.Hands[8] + F.Hands[9];
	return FString::Printf(TEXT("WARLOK_SKILL table %d %s skill %3d: your seat wins %4.1f%% of %d (%.1f turns, %.0f chips left on a win); the rival fuses %.2f a duel (pair %.2f, 2pair %.2f, trips %.2f, better %.2f), summons %.2f at ATK %.1f, its best ATK %.1f"),
		Node + 1, GetNode(Node).RivalName, Skill, 100.f * F.Wins / D, F.Duels, F.Turns / D, F.ChipsOnWin / FMath::Max(1.f, (float)F.Wins),
		Fusions / D, F.Hands[1] / D, F.Hands[2] / D, F.Hands[3] / D, (Fusions - F.Hands[1] - F.Hands[2] - F.Hands[3]) / D,
		F.Summons / D, F.SummonAtk / FMath::Max(1.f, (float)F.Summons), F.BestAtk / D);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRSkillReport, "Warlok.Core.Run.RivalSkillReport", WR_TEST_FLAGS)
bool FWRSkillReport::RunTest(const FString&)
{
	// Nov 2 2026 (balance aid, info only): each table's rival at its skill. -WarlokSkillSweep=N plays N duels at skill 0, 10 ... 100
	// on every table, to choose the numbers in warlok.Balance.RivalSkill (-WarlokSkillStep=5 for finer steps; -WarlokSkillFirstDraw
	// tries warlok.Balance.FirstDraw 1).
	int32 Sweep = 0, Step = 10;
	FParse::Value(FCommandLine::Get(), TEXT("WarlokSkillSweep="), Sweep);
	FParse::Value(FCommandLine::Get(), TEXT("WarlokSkillStep="), Step);
	const int32 FirstDrawWas = WarlokCore::GFirstDraw;
	if (FParse::Param(FCommandLine::Get(), TEXT("WarlokSkillFirstDraw"))) { WarlokCore::GFirstDraw = 1; }
	for (int32 Node = 0; Node < NumNodes(); ++Node)
	{
		AddInfo(SkillLine(Node, RivalSkill(Node), PlaySkillSeries(Node, RivalSkill(Node), Sweep > 0 ? Sweep : 60)));
		for (int32 Skill = 0; Sweep > 0 && Skill <= 100; Skill += FMath::Max(1, Step))
		{
			AddInfo(SkillLine(Node, Skill, PlaySkillSeries(Node, Skill, Sweep)));
		}
	}
	WarlokCore::GFirstDraw = FirstDrawWas;
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRRivalSkill, "Warlok.Core.Run.RivalsGetBetterAlongTheRun", WR_TEST_FLAGS)
bool FWRRivalSkill::RunTest(const FString&)
{
	using namespace WarlokCore;
	FRunState Run = StartRun(7, EStarterDeck::Samurai);
	for (int32 Node = 0; Node < NumNodes(); ++Node)
	{
		Run.Node = Node;
		const FState S = MakeDuel(Run);
		TestEqual(*FString::Printf(TEXT("table %d: the rival plays at its skill"), Node + 1), S.Players[1].AISkill, RivalSkill(Node));
		TestEqual(*FString::Printf(TEXT("table %d: your seat stays full"), Node + 1), S.Players[0].AISkill, 100);
		if (Node > 0 && RivalSkill(Node) <= RivalSkill(Node - 1)) { AddError(TEXT("each table's rival should play better than the last")); }
	}
	TestEqual(TEXT("the boss plays the full AI"), RivalSkill(NumNodes() - 1), 100);

	// Every level plays whole duels to an end with nothing but legal actions, and the same state gets the same action.
	for (int32 Skill = 0; Skill <= 100; Skill += 10)
	{
		for (uint32 Seed = 1; Seed <= 6; ++Seed)
		{
			FState S = NewGame(Seed * 31u);
			S.Players[1].AISkill = Skill;
			for (int32 Step = 0; Step < 5000 && !S.IsOver(); ++Step)
			{
				const FAction A = AINextAction(S);
				if (A.ToString() != AINextAction(S).ToString()) { AddError(FString::Printf(TEXT("skill %d: not the same action twice"), Skill)); }
				FResult R = ApplyAction(S, A);
				if (!R.Ok()) { AddError(FString::Printf(TEXT("skill %d seed %u: %s refused: %s"), Skill, Seed, *A.ToString(), *R.Error)); break; }
				S = MoveTemp(R.State);
			}
			TestTrue(*FString::Printf(TEXT("skill %d seed %u ends"), Skill, Seed), S.IsOver());
		}
	}

	// The first rival is much easier than the boss, and at skill 25 and below a rival fuses nothing bigger than a pair.
	const FSkillSeries First = PlaySkillSeries(0, RivalSkill(0), 200), Full = PlaySkillSeries(0, 100, 200), Boss = PlaySkillSeries(NumNodes() - 1, RivalSkill(NumNodes() - 1), 200);
	const FSkillSeries Novice = PlaySkillSeries(0, 25, 200);
	TestTrue(TEXT("your seat beats the first rival far more often than the same table at full skill"), First.Wins > Full.Wins + 40);
	TestTrue(TEXT("your seat beats the first rival more often than the boss"), First.Wins > Boss.Wins + 40);
	TestEqual(TEXT("at 25 and below a rival fuses nothing bigger than a pair"), Novice.Hands[2] + Novice.Hands[3] + Novice.Hands[4] + Novice.Hands[5] + Novice.Hands[6] + Novice.Hands[7] + Novice.Hands[8] + Novice.Hands[9], 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRStarterDecks, "Warlok.Core.Run.StarterDecksAre52WithUniqueIds", WR_TEST_FLAGS)
bool FWRStarterDecks::RunTest(const FString&)
{
	using WarlokCore::FCard;
	using WarlokCore::ESuit;
	for (const EStarterDeck D : { EStarterDeck::Standard, EStarterDeck::TwinSuits, EStarterDeck::LowCourt, EStarterDeck::RooksWall,
		EStarterDeck::BlackSuits, EStarterDeck::HouseEdge })
	{
		const FRunState Run = StartRun(11, D);
		const FString N = StarterDeckName(D);
		TestEqual(*FString::Printf(TEXT("%s has 52 cards"), *N), Run.Deck.Num(), 52);
		TSet<FString> Ids;
		for (const FCard& C : Run.Deck) { Ids.Add(C.Id); }
		TestEqual(*FString::Printf(TEXT("%s ids unique"), *N), Ids.Num(), Run.Deck.Num());
		TestTrue(*FString::Printf(TEXT("%s remembered"), *N), Run.Starter == D);
		int32 Royals = 0, Black = 0, Low[15] = {};
		for (const FCard& C : Run.Deck)
		{
			if (C.Rank >= 11) { ++Royals; }
			if (C.Suit == ESuit::S || C.Suit == ESuit::C) { ++Black; }
			++Low[FMath::Clamp(C.Rank, 0, 14)];
		}
		if (D == EStarterDeck::TwinSuits) { TestEqual(TEXT("twin suits: hearts and diamonds only"), Black, 0); TestEqual(TEXT("twin suits: 16 royals"), Royals, 16); }
		if (D == EStarterDeck::LowCourt)
		{
			TestEqual(TEXT("low court: three royals"), Royals, 3);
			for (int32 R = 2; R <= 8; ++R) { TestEqual(*FString::Printf(TEXT("low court: seven %ds"), R), Low[R], 7); }
		}
		if (D == EStarterDeck::Standard) { TestEqual(TEXT("standard: 16 royals"), Royals, 16); }
		if (D == EStarterDeck::BlackSuits) { TestEqual(TEXT("black suits: spades and clubs only"), Black, 52); TestEqual(TEXT("black suits: 16 royals"), Royals, 16); }
		if (D == EStarterDeck::RooksWall)
		{
			TestEqual(TEXT("rook's wall: 24 royals"), Royals, 24);
			TestEqual(TEXT("rook's wall: eight heals"), Low[12], 8);
			TestEqual(TEXT("rook's wall: eight traps"), Low[13], 8);
			for (int32 R = 9; R <= 10; ++R) { TestEqual(*FString::Printf(TEXT("rook's wall: no %ds"), R), Low[R], 0); }
		}
		if (D == EStarterDeck::HouseEdge)
		{
			TestEqual(TEXT("house edge: 16 royals"), Royals, 16);
			TestEqual(TEXT("house edge: all traps"), Low[13], 16);
			for (int32 R = 2; R <= 10; ++R) { TestEqual(*FString::Printf(TEXT("house edge: four %ds"), R), Low[R], 4); }
		}
		TestFalse(*FString::Printf(TEXT("%s has a name"), *N), N.IsEmpty());
		TestFalse(*FString::Printf(TEXT("%s has a blurb"), *N), StarterDeckBlurb(D).IsEmpty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRSealedPacks, "Warlok.Core.Run.SealedPacksSayTheirKindNotTheirCards", WR_TEST_FLAGS)
bool FWRSealedPacks::RunTest(const FString&)
{
	// Oct 31 2026 (Justin: "Sealed until bought"): the cashier's packs show their kind, not their cards.
	for (uint32 Seed = 1; Seed <= 40; ++Seed)
	{
		FRunState Run = StartRun(Seed, EStarterDeck::Samurai);
		EnterNode(Run);
		FState Final = MakeDuel(Run);
		Final.Winner = 0;
		Final.WinReason = WarlokCore::EWinReason::LP;
		RecordDuel(Run, Final, 0, 0);
		if (!TestEqual(TEXT("two packs"), Run.Packs.Num(), 2)) { return false; }
		TestEqual(*FString::Printf(TEXT("seed %u: the pair pack"), Seed), PackKind(Run.Packs[0]), FString(TEXT("TWO OF ONE RANK \u00B7 A PAIR")));
		TestEqual(*FString::Printf(TEXT("seed %u: the suit pack"), Seed), PackKind(Run.Packs[1]), FString(TEXT("THREE OF ONE SUIT")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRBurn, "Warlok.Core.Run.BurnOneCardPerCashier", WR_TEST_FLAGS)
bool FWRBurn::RunTest(const FString&)
{
	FRunState Run = StartRun(7);
	EnterNode(Run);
	FState Won = MakeDuel(Run);
	Won.Winner = 0;
	RecordDuel(Run, Won, 0, -1);
	TestTrue(TEXT("win -> the cashier"), Run.Phase == EPhase::Shop);
	const int32 Tokens = Run.Tokens, Cards = Run.Deck.Num();
	const WarlokCore::FCard First = Run.Deck[0];
	TestTrue(TEXT("can burn at the cashier"), CanBurn(Run));
	TestTrue(TEXT("burn works"), BurnCard(Run, First.Suit, First.Rank));
	TestEqual(TEXT("one card fewer"), Run.Deck.Num(), Cards - 1);
	TestEqual(TEXT("paid the burn price"), Run.Tokens, Tokens - PriceOf(Run, BurnPrice()));
	TestFalse(TEXT("only one burn per cashier"), CanBurn(Run));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRRivalDecks, "Warlok.Core.Run.RivalDecksAreThemed52", WR_TEST_FLAGS)
bool FWRRivalDecks::RunTest(const FString&)
{
	// Oct 24: each rival plays a themed 52-card deck (courts: House Edge, Black Suits; holders: the full 52, the red suits
	// twice, the Low Court). Oct 30 (Justin: "hana should get one of the real decks we made"): Hana plays the Samurai deck.
	FRunState Run = StartRun(7);
	for (int32 N = 0; N < NumNodes(); ++N)
	{
		Run.Node = N;
		const TArray<WarlokCore::FCard> D = RivalDeck(Run);
		TestEqual(*FString::Printf(TEXT("node %d: 52 cards"), N), D.Num(), 52);
		TSet<FString> Ids;
		// Oct 26: a court rival's cards carry their monster deck's tag ("p1.sam-9C"); Mira's are plain ("p1-9C").
		const FString Owner = WarlokMonsters::IdPrefix(TEXT("p1"), WarlokMonsters::RivalDeck(GetNode(N).Id, MonsterDeckOf(Run.Starter)));
		for (const WarlokCore::FCard& C : D)
		{
			Ids.Add(C.Id);
			TestTrue(TEXT("rival card ids start with the owner prefix"), C.Id.StartsWith(Owner + TEXT("-")));
			TestEqual(TEXT("rival card's monster deck"), static_cast<int32>(WarlokMonsters::DeckOfCard(C)), static_cast<int32>(WarlokMonsters::RivalDeck(GetNode(N).Id, MonsterDeckOf(Run.Starter))));
		}
		TestEqual(*FString::Printf(TEXT("node %d: unique ids"), N), Ids.Num(), D.Num());
	}
	const EStarterDeck Want[6] = { EStarterDeck::Samurai, EStarterDeck::Standard, EStarterDeck::HouseEdge, EStarterDeck::TwinSuits,
		EStarterDeck::BlackSuits, EStarterDeck::LowCourt };
	for (int32 N = 0; N < 6; ++N)
	{
		TestEqual(*FString::Printf(TEXT("table %d deck"), N), static_cast<int32>(RivalDeckKind(N)), static_cast<int32>(Want[N]));
	}
	// Oct 24: each table has two boards, picked by the run seed.
	TSet<FString> Seen;
	for (uint32 Seed = 1; Seed <= 40; ++Seed)
	{
		FRunState R = StartRun(Seed);
		for (int32 N = 0; N < NumNodes(); ++N)
		{
			R.Node = N;
			const FString M = NodeMapId(R);
			TestNotNull(*FString::Printf(TEXT("seed %u node %d: map %s exists"), Seed, N, *M), WarlokCore::FindMap(M));
			Seen.Add(M);
		}
	}
	TestEqual(TEXT("nine boards in play across runs (two per holder, one per court)"), Seen.Num(), 9);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWRDeckStrength, "Warlok.Core.Run.RivalDeckStrengthReport", WR_TEST_FLAGS)
bool FWRDeckStrength::RunTest(const FString&)
{
	// Oct 24 (balance aid, info only): the House Standard player deck vs each themed rival deck, AI vs AI, 40 duels per
	// deck on the Crossroads. The run orders its tables by these numbers (the gentlest court first).
	using WarlokCore::FCard;
	const TCHAR* Maps[3] = { TEXT("crossroads"), TEXT("twin-peaks"), TEXT("gauntlet") };
	const EStarterDeck Kinds[6] = { EStarterDeck::Standard, EStarterDeck::TwinSuits, EStarterDeck::LowCourt, EStarterDeck::RooksWall,
		EStarterDeck::BlackSuits, EStarterDeck::HouseEdge };
	for (const EStarterDeck K : Kinds)
	{
		int32 Wins = 0, Turns = 0;
		for (const TCHAR* Map : Maps)
		{
			for (uint32 Seed = 1; Seed <= 40; ++Seed)
			{
				const FState Start = WarlokCore::NewGameWithDecks(Seed * 7919u, Map, ThemedDeck(EStarterDeck::Standard, TEXT("p0")), ThemedDeck(K, TEXT("p1")));
				const WarlokCore::FSimSummary Sum = WarlokCore::SimulateAIGameFrom(Start);
				Wins += Sum.Winner == 0 ? 1 : 0;
				Turns += Sum.Turn;
			}
		}
		AddInfo(FString::Printf(TEXT("WARLOK_DECK_STRENGTH %s: the Standard player wins %d/120 (avg %d turns)"), *StarterDeckName(K), Wins, Turns / 120));
	}
	return true;
}

} // namespace WarlokRunTests

#endif // WITH_DEV_AUTOMATION_TESTS
