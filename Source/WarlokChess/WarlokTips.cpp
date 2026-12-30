// Copyright Epic Games, Inc. All Rights Reserved.

#include "WarlokTips.h"
#include "RunWidget.h"
#include "Rules/WarlokRulesCore.h"
#include "Rules/WarlokRun.h"
#include "Misc/AutomationTest.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"

namespace
{
	bool GLoaded = false;
	bool GOff = false;
	int32 GSeen = 0; // a bit a tip
	int32 GCoachTurns = 0; // your turns ended with the coach up and your card played (Nov 7 2026)
	bool GStartHandShown = false; // the gold hand has shown START on the shut case (playtest 26: once)
	bool GRailsDone = false;      // the first duel's rails walked to the end (playtest 26)
	bool GLessonsDone = false;    // Hana beaten once with the guided first duel's lessons (playtest 10, run v2)
	constexpr int32 CoachTurnsToLearn = 8; // about two duels' worth

	TAutoConsoleVariable<int32> CVarCoach(TEXT("warlok.Coach"), -1,
		TEXT("The first-turn coach (Nov 7 2026): -1 (default) = while tips are on, for your first turns; 1 = always; 0 = never."), ECVF_Default);
	// Playtest 10 (Justin, 2026-11-27: "there should be a tutorial guiding to how to beat her").
	TAutoConsoleVariable<int32> CVarLessons(TEXT("warlok.Lessons"), -1,
		TEXT("The guided first duel (run v2, the first table): the coach teaches the plan that beats Hana. -1 (default) = while tips are on, ")
		TEXT("until you beat her once; 1 = always (a run's first table, face-up rules); 0 = never."), ECVF_Default);

	void Load()
	{
		if (GLoaded) { return; }
		GLoaded = true;
		if (GConfig)
		{
			GConfig->GetBool(TEXT("Warlok"), TEXT("TipsOff"), GOff, GGameUserSettingsIni);
			GConfig->GetInt(TEXT("Warlok"), TEXT("TipsSeen"), GSeen, GGameUserSettingsIni);
			GConfig->GetInt(TEXT("Warlok"), TEXT("CoachTurns"), GCoachTurns, GGameUserSettingsIni);
			GConfig->GetBool(TEXT("Warlok"), TEXT("StartHandShown"), GStartHandShown, GGameUserSettingsIni);
			GConfig->GetBool(TEXT("Warlok"), TEXT("RailsDone"), GRailsDone, GGameUserSettingsIni);
			GConfig->GetBool(TEXT("Warlok"), TEXT("LessonsDone"), GLessonsDone, GGameUserSettingsIni);
		}
	}

	void Save()
	{
		if (!GConfig) { return; }
		GConfig->SetBool(TEXT("Warlok"), TEXT("TipsOff"), GOff, GGameUserSettingsIni);
		GConfig->SetInt(TEXT("Warlok"), TEXT("TipsSeen"), GSeen, GGameUserSettingsIni);
		GConfig->SetInt(TEXT("Warlok"), TEXT("CoachTurns"), GCoachTurns, GGameUserSettingsIni);
		GConfig->SetBool(TEXT("Warlok"), TEXT("StartHandShown"), GStartHandShown, GGameUserSettingsIni);
		GConfig->SetBool(TEXT("Warlok"), TEXT("RailsDone"), GRailsDone, GGameUserSettingsIni);
		GConfig->SetBool(TEXT("Warlok"), TEXT("LessonsDone"), GLessonsDone, GGameUserSettingsIni);
		GConfig->Flush(false, GGameUserSettingsIni);
	}

	/** The hands-free demo and -WarlokNoTips (the 2D captures pass it unless they ask for tips) show none. */
	bool Suppressed()
	{
		static const bool bNo = FParse::Param(FCommandLine::Get(), TEXT("WarlokNoTips")) || FParse::Param(FCommandLine::Get(), TEXT("WarlokRunAutoPlay"));
		return bNo;
	}
}

WarlokTips::FTip WarlokTips::Get(ETip Tip)
{
	namespace WC = WarlokCore;
	const bool bXR = URunWidget::IsWorldPanelLayout();
	switch (Tip)
	{
	case ETip::Run:
	{
		// Nov 7 2026 (the UX audit): shown once the deck is picked, on the next table's page, not over the deck pick. Playtest 5
		// (WarlokRun::GMixedDecks): there is no deck pick, so it names the deck you draft, or the one dealt from all five decks.
		const TCHAR* Deck = WarlokRun::GMixedDecks == 0 ? TEXT("THE DECK YOU PICKED IS YOURS FOR ALL SIX.")
			: WarlokRun::StartDraftPicks() > 0 ? TEXT("THE DECK YOU DRAFTED IS YOURS FOR ALL SIX.")
			: TEXT("YOUR DECK MIXES ALL FIVE MONSTER DECKS, AND IT'S YOURS FOR ALL SIX.");
		return { TEXT("THE RUN"), FString::Printf(TEXT("SIX TABLES STAND BETWEEN YOU AND THE BOSS, AND ONE LOST DUEL ENDS THE RUN. %s"), Deck) };
	}
	case ETip::Chips:
		return { TEXT("YOUR CHIPS"), FString::Printf(TEXT("CHIPS ARE YOUR LIFE IN A DUEL AND YOUR MONEY AT THE CASHIER. YOU START WITH %d, AND WHAT YOU WIN CARRIES TO THE NEXT TABLE."), WC::GStartLP) };
	case ETip::Cashier:
		return { TEXT("THE CASHIER"), TEXT("A WIN PAYS YOUR CHIPS LEFT PLUS A BOUNTY. SPEND THEM ON CARDS, SEALED PACKS OR A TALISMAN, BUT YOU DUEL ON WHAT YOU KEEP.") };
	case ETip::Goal:
		return { TEXT("TO WIN"), FString::Printf(TEXT("RUN THE RIVAL OUT OF CHIPS, OR HOLD EVERY SQUARE AROUND THEIR LEADER. AFTER %d TURNS, MORE CHIPS WINS. YOUR LEADER NEVER ATTACKS: KEEP IT SAFE."), WC::GTurnLimit) };
	case ETip::Hand:
		return { TEXT("YOUR HAND"), TEXT("2 TO 10 ARE MONSTERS: SUMMON ONE NEXT TO YOUR LEADER. ALONE IT'S ONLY A HIGH CARD, AND THE WEAKEST PAIR BEATS ANY OF THEM.") };
	case ETip::OneCard:
		// Run v2 (WC::GSpellsFree; Justin, Playtest 4: "as many spells as I want per turn but only one monster").
		if (WC::GSpellsFree)
		{
			return { TEXT("ONE MONSTER A TURN"), bXR ? TEXT("A SUMMON OR A FUSION: ONE A TURN. SPELLS AND TRAPS ARE FREE: PLAY AS MANY AS YOU LIKE. THEN MOVE YOUR MONSTERS, AND TURN THE HOURGLASS OVER TO END THE TURN.")
				: TEXT("A SUMMON OR A FUSION: ONE A TURN. SPELLS AND TRAPS ARE FREE: PLAY AS MANY AS YOU LIKE. THEN MOVE YOUR MONSTERS, AND END THE TURN [SPACE].") };
		}
		return { TEXT("ONE CARD A TURN"), bXR ? TEXT("A SUMMON, A FUSION, A SPELL OR A TRAP: ONE A TURN. THEN MOVE YOUR MONSTERS, AND TURN THE HOURGLASS OVER TO END THE TURN.")
			: TEXT("A SUMMON, A FUSION, A SPELL OR A TRAP: ONE A TURN. THEN MOVE YOUR MONSTERS, AND END THE TURN [SPACE].") };
	case ETip::Move:
		// Run v2 (WC::GDiagonalSteps; Justin, Playtest 4: "You should be able to move diagnol").
		return { TEXT("MOVE AND ATTACK"), WC::GDiagonalSteps
			? TEXT("EACH MONSTER STEPS ONE SQUARE A TURN, DIAGONALS TOO, EVEN ONE YOU JUST PLAYED. STEP ONTO A RIVAL TO ATTACK IT: BOTH CARDS TURN FACE-UP.")
			: TEXT("EACH MONSTER STEPS ONE SQUARE A TURN, EVEN ONE YOU JUST PLAYED. STEP ONTO A RIVAL TO ATTACK IT: BOTH CARDS TURN FACE-UP.") };
	case ETip::Battle:
		return { TEXT("BATTLE"), TEXT("THE LOWER ATK FALLS; ITS OWNER LOSES THE DIFFERENCE IN CHIPS. AGAINST DEF, FALLING SHORT COSTS THE ATTACKER THE DIFFERENCE. A HIT ON A LEADER COSTS ITS OWNER THE ATTACKER'S ATK.") };
	case ETip::Fusion:
		// Nov 7 2026 (the UX audit): the rule a new player only learned by failing, and the tags that now mark the cards.
		return { TEXT("FUSION"), TEXT("CARDS THAT MAKE A POKER HAND, LIKE A PAIR, FUSE INTO ONE MONSTER. EVERY CARD YOU PICK MUST BE PART OF THE HAND: GOLD MARKS SHOW WHICH CARDS FUSE.") };
	case ETip::Spells:
		// Run v2 (WC::GAllowFaceDown 0): a J, Q or A is cast only. WC::GSpellsFree: as many a turn as you like.
		return { TEXT("SPELLS"), FString(TEXT("J SURGES A MONSTER & SHIFTS A TERRAIN CROSS. Q RESHAPES A 3X3 CENTER ZONE. A STRIKES HARD OR SHATTERS FOES. "))
			+ (WC::GSpellsFree ? (WC::GAllowFaceDown ? TEXT("CAST NOW OR SET FACE-DOWN, AS MANY A TURN AS YOU LIKE.") : TEXT("CAST AS MANY A TURN AS YOU LIKE."))
				: (WC::GAllowFaceDown ? TEXT("CAST NOW OR SET FACE-DOWN.") : TEXT("CAST THEM FROM YOUR HAND."))) };
	case ETip::Traps:
		return { TEXT("TRAPS"), TEXT("KINGS ARE TRAPS: SET ONE FACE-DOWN NEXT TO YOUR LEADER. A SPADE OR DIAMOND KING CATCHES A RIVAL THAT STEPS ON IT; A HEART OR CLUB KING STOPS AN ATTACK BESIDE IT.") };
	case ETip::FaceDown:
		if (!WC::GAllowFaceDown) // run v2: only a King is set face-down
		{
			return { TEXT("FACE-DOWN CARDS"), TEXT("ONLY KINGS ARE SET FACE-DOWN: A HIDDEN CARD BESIDE A LEADER IS A TRAP. EVERY OTHER CARD PLAYS FACE-UP.") };
		}
		return { TEXT("FACE-DOWN CARDS"), TEXT("A CARD SET FACE-DOWN HIDES WHAT IT IS UNTIL IT MOVES, BATTLES OR FLIPS. THE RIVAL SETS THEM TOO: A HIDDEN CARD CAN BE STRONGER THAN IT LOOKS.") };
	case ETip::Terrain:
		return { TEXT("TERRAIN"), FString::Printf(TEXT("HOME TERRAIN GIVES +%d ATK/DEF AND %d-STEP SPEED; RIVAL TERRAIN IS -%d. WINNING A BATTLE CONQUERS THAT SQUARE FOR YOUR ELEMENT (+2 ATK/DEF)!"),
			WC::GTerrainBonus, WC::GFavorableSteps, WC::GTerrainBonus) };
	default:
		return {};
	}
}

const TCHAR* WarlokTips::Name(ETip Tip)
{
	static const TCHAR* const Names[] = { TEXT("run"), TEXT("chips"), TEXT("cashier"), TEXT("goal"), TEXT("hand"), TEXT("onecard"), TEXT("move"),
		TEXT("battle"), TEXT("fusion"), TEXT("spells"), TEXT("traps"), TEXT("facedown"), TEXT("terrain") };
	const int32 i = static_cast<int32>(Tip);
	return i >= 0 && i < UE_ARRAY_COUNT(Names) ? Names[i] : TEXT("?");
}

bool WarlokTips::On()
{
	Load();
	return !GOff && !Suppressed();
}

void WarlokTips::SetOn(bool bOn)
{
	Load();
	GOff = !bOn;
	if (bOn) { GSeen = 0; GCoachTurns = 0; GStartHandShown = false; GRailsDone = false; GLessonsDone = false; } // on again: from the start, the coach, the START hand, the rails and the lessons too
	Save();
	UE_LOG(LogTemp, Log, TEXT("WARLOK_TIP %s"), bOn ? TEXT("on (from the start)") : TEXT("off"));
}

bool WarlokTips::Seen(ETip Tip)
{
	Load();
	return ((GSeen >> static_cast<int32>(Tip)) & 1) != 0;
}

void WarlokTips::MarkSeen(ETip Tip)
{
	Load();
	GSeen |= 1 << static_cast<int32>(Tip);
	Save();
}

bool WarlokTips::CoachOn()
{
	const int32 Force = CVarCoach.GetValueOnGameThread();
	if (Force >= 0) { return Force > 0; }
	Load();
	return On() && GCoachTurns < CoachTurnsToLearn;
}

int32 WarlokTips::CoachTurnsDone()
{
	Load();
	return GCoachTurns;
}

void WarlokTips::CoachTurnDone()
{
	Load();
	if (CVarCoach.GetValueOnGameThread() >= 0 || Suppressed() || GCoachTurns >= CoachTurnsToLearn) { return; }
	++GCoachTurns;
	Save();
	UE_LOG(LogTemp, Log, TEXT("WARLOK_COACH turn %d of %d done%s"), GCoachTurns, CoachTurnsToLearn, GCoachTurns >= CoachTurnsToLearn ? TEXT(": the coach steps back") : TEXT(""));
}

bool WarlokTips::StartHandShown()
{
	Load();
	return GStartHandShown;
}

void WarlokTips::MarkStartHandShown()
{
	Load();
	if (GStartHandShown) { return; }
	GStartHandShown = true;
	Save();
	UE_LOG(LogTemp, Log, TEXT("WARLOK_TIP start hand shown (once)"));
}

bool WarlokTips::RailsDone()
{
	Load();
	return GRailsDone;
}

void WarlokTips::MarkRailsDone(const TCHAR* Why)
{
	Load();
	if (GRailsDone) { return; }
	GRailsDone = true;
	Save();
	UE_LOG(LogTemp, Log, TEXT("WARLOK_RAILS done (%s)"), Why);
}

bool WarlokTips::LessonsOn()
{
	const int32 Force = CVarLessons.GetValueOnGameThread();
	if (Force >= 0) { return Force > 0; }
	Load();
	// Playtest 11: NO MORE TIPS on the lid's first tip, a button a newcomer may well press, doesn't take the first duel's lessons
	// with it; they end when Hana is beaten, or with -WarlokNoTips / warlok.Lessons 0.
	return !Suppressed() && !GLessonsDone;
}

void WarlokTips::MarkLessonsDone(const TCHAR* Why)
{
	Load();
	if (GLessonsDone || CVarLessons.GetValueOnGameThread() >= 0 || Suppressed()) { return; }
	GLessonsDone = true;
	Save();
	UE_LOG(LogTemp, Log, TEXT("WARLOK_LESSONS done (%s)"), Why);
}

bool WarlokTips::CoachTeaches()
{
	return CVarCoach.GetValueOnGameThread() != 0;
}

WarlokTips::ETip WarlokTips::NextTip(const FPace& P, TFunctionRef<bool(ETip)> Wants, bool* bLesson)
{
	auto Open = [bLesson](ETip T, bool bIsLesson)
	{
		if (bLesson) { *bLesson = bIsLesson; }
		return T;
	};
	// Run v2 (WarlokCore::GSpellsFree): bCardPlayed is the turn's monster, and a spell card or a king can still be played after it.
	const bool bSpellPlayable = !P.bCardPlayed || WarlokCore::GSpellsFree != 0;
	// The goal first: it is turn 1's lesson.
	if (Wants(ETip::Goal)) { return Open(ETip::Goal, true); }
	// A spell card or a king picked up for the first time: now, while it's in your hand, whatever the turn has shown.
	if ((P.Picked == ETip::Spells || P.Picked == ETip::Traps) && bSpellPlayable && Wants(P.Picked)) { return Open(P.Picked, true); }
	// Without the coach (warlok.Coach 0), its three steps are tips: your hand before the card ...
	if (!P.bCoachTeaches && !P.bCardPlayed && Wants(ETip::Hand)) { return Open(ETip::Hand, false); }
	// The turn's one lesson: what just happened first, then what your hand holds, then what the board shows.
	if (!P.bTurnTaught)
	{
		const TPair<ETip, bool> Lessons[] = { { ETip::Battle, P.bSawBattle }, { ETip::Fusion, P.bPair && !P.bCardPlayed },
			{ ETip::Spells, P.bSpell && bSpellPlayable }, { ETip::Traps, P.bKing && bSpellPlayable },
			{ ETip::FaceDown, P.bFaceDown }, { ETip::Terrain, P.bHome } };
		for (const TPair<ETip, bool>& L : Lessons)
		{
			if (L.Value && Wants(L.Key)) { return Open(L.Key, true); }
		}
	}
	// ... and one card a turn, then moving, after it.
	if (!P.bCoachTeaches)
	{
		if (P.bCardPlayed && Wants(ETip::OneCard)) { return Open(ETip::OneCard, false); }
		if (P.bUnitReady && Wants(ETip::Move)) { return Open(ETip::Move, false); }
	}
	return Open(ETip::Count, false);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWarlokTipsPace, "Warlok.Core.Tips.OneNewThingATurn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWarlokTipsPace::RunTest(const FString&)
{
	// Its own seen flags: the real ones live in the shared settings ini, which a test must not write.
	using namespace WarlokTips;
	int32 Got = 0;
	auto Wants = [&Got](ETip T) { return ((Got >> static_cast<int32>(T)) & 1) == 0; };
	// A turn: every tip that opens until nothing more does, each one read and put away. bPlay: the card goes down after the
	// tips before it, and the monster it summoned can act.
	auto Turn = [&](FPace P, bool bPlay)
	{
		TArray<ETip> Opened;
		P.bTurnTaught = false;
		for (int32 Pass = 0; Pass < (bPlay ? 2 : 1); ++Pass)
		{
			if (Pass == 1) { P.bCardPlayed = true; P.bUnitReady = true; }
			for (int32 Guard = 0; Guard < 16; ++Guard)
			{
				bool bLesson = false;
				const ETip T = NextTip(P, Wants, &bLesson);
				if (T == ETip::Count) { break; }
				Opened.Add(T);
				Got |= 1 << static_cast<int32>(T);
				P.bTurnTaught |= bLesson;
			}
		}
		return Opened;
	};
	// The hand the timeline counted seven tips for: a pair, a spell card and a king, with the rival's cards face-down.
	FPace First;
	First.bPair = First.bSpell = First.bKing = First.bFaceDown = true;

	// With the coach: turn 1 opens the goal and nothing else, before the card or after it.
	TArray<ETip> T1 = Turn(First, true);
	TestTrue(TEXT("turn 1 opens one tip"), T1.Num() == 1);
	TestTrue(TEXT("... the goal"), T1.Num() == 1 && T1[0] == ETip::Goal);
	// Then one lesson a turn, in this order.
	const ETip Later[] = { ETip::Fusion, ETip::Spells, ETip::Traps, ETip::FaceDown };
	for (const ETip Next : Later)
	{
		const TArray<ETip> T = Turn(First, true);
		TestTrue(*FString::Printf(TEXT("a later turn opens one lesson (%d opened)"), T.Num()), T.Num() == 1);
		TestTrue(*FString::Printf(TEXT("... %s"), Name(Next)), T.Num() == 1 && T[0] == Next);
	}
	TestTrue(TEXT("and then none: the coach stands in for the hand, one card a turn and moving"), Turn(First, true).Num() == 0);
	TestTrue(TEXT("your hand was never a tip"), Wants(ETip::Hand));

	// A battle is explained before what the hand holds.
	Got = 1 << static_cast<int32>(ETip::Goal);
	FPace Fought = First;
	Fought.bSawBattle = true;
	TArray<ETip> T2 = Turn(Fought, false);
	TestTrue(TEXT("the battle first"), T2.Num() == 1 && T2[0] == ETip::Battle);

	// Picking a spell card up opens SPELLS at once, even on a turn that has had its lesson; a king, TRAPS. Not once the card is down.
	Got = 0;
	FPace Pick = First;
	TestTrue(TEXT("turn 1: the goal"), NextTip(Pick, Wants) == ETip::Goal);
	Got |= 1 << static_cast<int32>(ETip::Goal);
	Pick.bTurnTaught = true;
	TestTrue(TEXT("nothing more on turn 1"), NextTip(Pick, Wants) == ETip::Count);
	Pick.Picked = ETip::Spells;
	TestTrue(TEXT("a spell card picked up: SPELLS"), NextTip(Pick, Wants) == ETip::Spells);
	Got |= 1 << static_cast<int32>(ETip::Spells);
	TestTrue(TEXT("... once"), NextTip(Pick, Wants) == ETip::Count);
	Pick.Picked = ETip::Traps;
	Pick.bCardPlayed = true;
	TestTrue(TEXT("a king picked up with the card down: not now"), NextTip(Pick, Wants) == ETip::Count);
	Pick.bCardPlayed = false;
	TestTrue(TEXT("a king picked up: TRAPS"), NextTip(Pick, Wants) == ETip::Traps);

	// Without the coach (warlok.Coach 0) the three tips teach its steps: turn 1 is the goal and your hand, then one card a turn
	// and moving once the card is down, and still no fusion, spells or traps before turn 2.
	Got = 0;
	FPace NoCoach = First;
	NoCoach.bCoachTeaches = false;
	T1 = Turn(NoCoach, true);
	TestTrue(TEXT("no coach, turn 1: goal, hand, one card, move"), T1.Num() == 4 && T1[0] == ETip::Goal && T1[1] == ETip::Hand
		&& T1[2] == ETip::OneCard && T1[3] == ETip::Move);
	T2 = Turn(NoCoach, true);
	TestTrue(TEXT("no coach, turn 2: fusion"), T2.Num() == 1 && T2[0] == ETip::Fusion);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWarlokTipsText, "Warlok.Core.Tips.EveryTipSaysWhatItIs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWarlokTipsText::RunTest(const FString&)
{
	// The words only: the seen flags live in the shared settings ini, which a test must not write.
	using namespace WarlokTips;
	for (int32 i = 0; i < static_cast<int32>(ETip::Count); ++i)
	{
		const ETip T = static_cast<ETip>(i);
		const FTip Tip = Get(T);
		TestFalse(*FString::Printf(TEXT("%s has a title"), Name(T)), Tip.Title.IsEmpty());
		TestFalse(*FString::Printf(TEXT("%s says what it is"), Name(T)), Tip.Body.IsEmpty());
		// Three lines on XR's label over the board, four in the 2D panel.
		TestTrue(*FString::Printf(TEXT("%s is brief (%d letters)"), Name(T), Tip.Body.Len()), Tip.Body.Len() <= 180);
		TestTrue(*FString::Printf(TEXT("%s has a name"), Name(T)), FString(Name(T)) != TEXT("?"));
	}
	// The live number: the chips you start with.
	TestTrue(TEXT("the chips you start with"), Get(ETip::Chips).Body.Contains(FString::FromInt(WarlokCore::GStartLP)));
	return true;
}
#endif
