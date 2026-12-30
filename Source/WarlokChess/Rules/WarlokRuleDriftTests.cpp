// Rule drift (Playtest 9, Justin, 2026-11-26: "the element tiles on the board are still mapped to the suits vs. the elements ... You
// should have caught this - so please figure a way to catch these gameplay issues going forward"). When a rule moves (here a card's
// element, from its suit to its monster under GElementFromMonster), every place that reads it has to move with it: the rules, the AI,
// the card's face, the board's words. These tests hold them together, under "Warlok.Core.Drift.*":
//   - each rule's consumers agree with the rule, for every monster on every suit;
//   - the board's words for a square come from the rules, and name what the rules do;
//   - a source scan: every place that still maps a suit to an element is listed below with its reason (a royal's suit is its element,
//     by design); a new one fails until it's checked and listed. Same for words that pair a suit with a bonus.
// When a rule changes: grep for its old form, list every consumer, add a Drift test that holds them together (docs/RULE_CHANGES.md).
#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "HAL/FileManager.h"
#include "WarlokRulesCore.h"
#include "WarlokPlays.h"
#include "WarlokMonsterDecks.h"
#include "WarlokDS.h"

#if WITH_DEV_AUTOMATION_TESTS

#define WDRIFT_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace WarlokDriftTests
{
using namespace WarlokCore;

static const EElement GElements[4] = { EElement::Wind, EElement::Water, EElement::Earth, EElement::Fire };
static const ETerrainKind GHomes[4] = { ETerrainKind::Mountain, ETerrainKind::Sea, ETerrainKind::Wasteland, ETerrainKind::Volcano };
static const ESuit GAllSuits[4] = { ESuit::S, ESuit::H, ESuit::D, ESuit::C };
static const TCHAR* GSuitWords[4] = { TEXT("SPADES"), TEXT("HEARTS"), TEXT("DIAMONDS"), TEXT("CLUBS") };

/** The element-from-monster switch for one test, as it was after. */
struct FElementRule
{
	int32 Was = GElementFromMonster;
	explicit FElementRule(int32 On) { GElementFromMonster = On; }
	~FElementRule() { GElementFromMonster = Was; }
};

/** What TerrainMod does to a monster of element E on terrain T (a probe piece: only its element counts). */
static int32 ModOn(EElement E, ETerrainKind T)
{
	FPiece Probe;
	Probe.Kind = EPieceKind::Monster;
	Probe.Element = E;
	return TerrainMod(Probe, T);
}

/** The string literals inside TEXT("...") on one line of source, escapes kept as written. */
static TArray<FString> TextLiterals(const FString& Line)
{
	TArray<FString> Out;
	int32 From = 0;
	for (;;)
	{
		const int32 At = Line.Find(TEXT("TEXT(\""), ESearchCase::CaseSensitive, ESearchDir::FromStart, From);
		if (At == INDEX_NONE) { break; }
		int32 i = At + 6;
		FString Lit;
		for (; i < Line.Len() && Line[i] != TEXT('"'); ++i)
		{
			if (Line[i] == TEXT('\\') && i + 1 < Line.Len()) { Lit.AppendChar(Line[i]); ++i; }
			Lit.AppendChar(Line[i]);
		}
		Out.Add(MoveTemp(Lit));
		From = i + 1;
	}
	return Out;
}

/** True if one string's words name a suit (its word or its glyph) and an element or a terrain: "SPADES · GALE · MOUNTAIN", or
 *  this bug's "MOUNTAIN\nSPADES +%d". Under GElementFromMonster a suit says nothing about a monster's element. Whole words only
 *  (a hearth is not a heart); an escape (\n, \t) is a space, and a suit's glyph (♠..♧, raw or escaped) is its suit. */
static bool PairsASuitWithAnElement(const FString& Literal)
{
	static const TSet<FString> Suits = { TEXT("spade"), TEXT("spades"), TEXT("heart"), TEXT("hearts"), TEXT("diamond"), TEXT("diamonds"),
		TEXT("club"), TEXT("clubs") };
	static const TSet<FString> Elements = { TEXT("gale"), TEXT("tide"), TEXT("stone"), TEXT("ember"), TEXT("wind"), TEXT("water"),
		TEXT("earth"), TEXT("fire"), TEXT("mountain"), TEXT("mountains"), TEXT("sea"), TEXT("seas"), TEXT("wasteland"), TEXT("wastelands"),
		TEXT("volcano"), TEXT("volcanoes"), TEXT("volcanic") };
	bool bSuit = false, bElement = false;
	FString Word;
	const auto EndWord = [&]()
	{
		if (!Word.IsEmpty()) { bSuit |= Suits.Contains(Word); bElement |= Elements.Contains(Word); Word.Reset(); }
	};
	for (int32 i = 0; i < Literal.Len(); ++i)
	{
		const TCHAR Ch = Literal[i];
		if (Ch == TEXT('\\') && i + 1 < Literal.Len())
		{
			EndWord();
			const bool bGlyph = Literal[i + 1] == TEXT('u') && i + 5 < Literal.Len() && Literal[i + 2] == TEXT('2') && Literal[i + 3] == TEXT('6')
				&& Literal[i + 4] == TEXT('6') && Literal[i + 5] >= TEXT('0') && Literal[i + 5] <= TEXT('7');
			bSuit |= bGlyph;
			++i;
			continue;
		}
		if (Ch >= 0x2660 && Ch <= 0x2667) { EndWord(); bSuit = true; continue; }
		if (FChar::IsAlpha(Ch)) { Word.AppendChar(FChar::ToLower(Ch)); } else { EndWord(); }
	}
	EndWord();
	return bSuit && bElement;
}

/** The whole numbers in a line of words, in order ("3x3 Sea, +6 chips & allies +2" is 3 3 6 2). */
static TArray<int32> Ints(const FString& Text)
{
	TArray<int32> Out;
	int32 N = -1;
	for (const TCHAR Ch : Text)
	{
		if (FChar::IsDigit(Ch)) { N = (N < 0 ? 0 : N * 10) + (Ch - TEXT('0')); }
		else if (N >= 0) { Out.Add(N); N = -1; }
	}
	if (N >= 0) { Out.Add(N); }
	return Out;
}

/** Only the two leaders (yours at 3,0, the rival's at 3,6) on a plain board, you to move, holding Card. */
static FState RoyalTable(const FCard& Card)
{
	FState S = NewGame(9);
	for (int32 Y = 0; Y < Board; ++Y) { for (int32 X = 0; X < Board; ++X) { S.Terrain[Y][X] = ETerrainKind::Normal; } }
	S.Pieces.RemoveAll([](const FPiece& P) { return P.Kind != EPieceKind::Leader; });
	S.Current = 0;
	S.Players[0].Hand = { Card };
	return S;
}

/** A face-up monster in attack: ATK = DEF = Atk, of element El. */
static FPiece Mon(const FString& Id, int32 Owner, int32 X, int32 Y, int32 Atk, EElement El)
{
	FPiece M;
	M.Id = Id;
	M.Owner = Owner;
	M.Kind = EPieceKind::Monster;
	M.Name = Id;
	M.X = X;
	M.Y = Y;
	M.BaseAtk = Atk;
	M.BaseDef = Atk;
	M.Moves = MoveSets::King;
	M.Element = El;
	return M;
}

static const FPiece* PieceOf(const FState& S, const TCHAR* Id) { return S.Pieces.FindByPredicate([Id](const FPiece& P) { return P.Id == Id; }); }

} // namespace WarlokDriftTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWDriftTerrainWords, "Warlok.Core.Drift.TheBoardsWordsForASquareAreWhatTheRulesDo", WDRIFT_TEST_FLAGS)
bool FWDriftTerrainWords::RunTest(const FString&)
{
	using namespace WarlokDriftTests;
	for (const int32 On : { 0, 1 })
	{
		const FElementRule Rule(On);
		for (const ETerrainKind T : GHomes)
		{
			// The rules: which element gains on T and which loses (TerrainMod), and their words.
			FString Up, Down;
			for (int32 e = 0; e < 4; ++e)
			{
				const FString Word = On ? ElementName(GElements[e]).ToUpper() : FString(GSuitWords[e]); // suit e's element is GElements[e]
				if (ModOn(GElements[e], T) > 0) { Up = Word; }
				if (ModOn(GElements[e], T) < 0) { Down = Word; }
			}
			const FString Want = FString::Printf(TEXT("%s +%d  ·  %s -%d"), *Up, GTerrainBonus, *Down, GTerrainBonus);
			const FString Got = TerrainBonusText(T);
			TestEqual(*FString::Printf(TEXT("%s, element from the monster %d"), TerrainName(T), On), Got, Want);
			if (On)
			{
				for (const TCHAR* Suit : GSuitWords) { TestFalse(*FString::Printf(TEXT("%s names no suit (%s)"), TerrainName(T), Suit), Got.Contains(Suit)); }
			}
		}
		TestTrue(TEXT("a plain square has no words"), TerrainBonusText(ETerrainKind::Normal).IsEmpty());
	}
	// Sanity: suit s's element is GElements[s] (the words above lean on it when the switch is off).
	for (int32 s = 0; s < 4; ++s) { TestEqual(*FString::Printf(TEXT("suit %d's element"), s), static_cast<int32>(SuitElement(GAllSuits[s])), static_cast<int32>(GElements[s])); }
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWDriftMonsters, "Warlok.Core.Drift.EveryMonsterOnEverySuitAgreesOnItsElement", WDRIFT_TEST_FLAGS)
bool FWDriftMonsters::RunTest(const FString&)
{
	using namespace WarlokDriftTests;
	const FElementRule Rule(1);
	int32 Checked = 0, OffSuit = 0;
	for (const FString& Id : WarlokMonsters::AllMonsterIds())
	{
		const int32 Rank = WarlokMonsters::MonsterRank(Id);
		const EElement Own = WarlokMonsters::MonsterElement(Id);
		if (!TestTrue(*FString::Printf(TEXT("%s has an element"), *Id), Own != EElement::None)) { continue; }
		for (const ESuit Suit : GAllSuits)
		{
			// The monster on a suit of its own (the draft's random suits), as the run makes it.
			const FCard C = MakeCard(FString::Printf(TEXT("%s-x1-%s%c"), *WarlokMonsters::MonsterPrefix(TEXT("p0"), Id), *RankLabel(Rank), SuitLetter(Suit)), Rank, Suit);
			const EElement El = CardElement(C);
			const ETerrainKind Home = ElementHome(El);
			const FString Who = FString::Printf(TEXT("%s on %c"), *Id, SuitLetter(Suit));
			TestEqual(*FString::Printf(TEXT("%s wears its monster"), *Who), WarlokMonsters::MonsterIdOfCard(C), Id);
			TestEqual(*FString::Printf(TEXT("%s: its element is its monster's"), *Who), static_cast<int32>(El), static_cast<int32>(Own));
			TestEqual(*FString::Printf(TEXT("%s: its face says it"), *Who), WarlokDS::FaceFromCore(C).Element, static_cast<int32>(El) - 1);
			TestEqual(*FString::Printf(TEXT("%s: home on its home terrain"), *Who), ModOn(El, Home), GTerrainBonus);
			TestTrue(*FString::Printf(TEXT("%s: its home line names that terrain"), *Who), HomeTerrainHint(El).StartsWith(FString(TerrainName(Home)).ToUpper()));
			TestTrue(*FString::Printf(TEXT("%s: the square says so"), *Who), TerrainBonusText(Home).StartsWith(ElementName(El).ToUpper() + TEXT(" +")));
			OffSuit += El != SuitElement(Suit) ? 1 : 0;
			++Checked;
		}
	}
	TestEqual(TEXT("105 monsters on 4 suits"), Checked, 420);
	TestTrue(TEXT("most stand on a suit whose element isn't theirs at least once"), OffSuit > 200);
	AddInfo(FString::Printf(TEXT("WARLOK_DRIFT %d monster cards checked, %d on a suit whose element differs from theirs"), Checked, OffSuit));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWDriftSource, "Warlok.Core.Drift.NoNewPlaceMapsASuitToAnElement", WDRIFT_TEST_FLAGS)
bool FWDriftSource::RunTest(const FString&)
{
	using namespace WarlokDriftTests;
	// The word check itself: it catches the words that hid this bug, and nothing that only sounds like them.
	TestTrue(TEXT("the old square words pair a suit with an element"), PairsASuitWithAnElement(TEXT("MOUNTAIN\\nSPADES +%d  ·  DIAMONDS -%d")));
	TestTrue(TEXT("a deck heading pairs them"), PairsASuitWithAnElement(TEXT("SPADES · GALE · MOUNTAIN")));
	TestTrue(TEXT("an escaped glyph is a suit"), PairsASuitWithAnElement(TEXT("\\u2660 GALE")));
	TestTrue(TEXT("a glyph is a suit"), PairsASuitWithAnElement(TEXT("♥ Tide")));
	TestFalse(TEXT("the new square words name no suit"), PairsASuitWithAnElement(TEXT("MOUNTAIN\\nGALE +5  ·  STONE -5")));
	TestFalse(TEXT("a hearth is not a heart"), PairsASuitWithAnElement(TEXT("a hearth fire")));
	TestFalse(TEXT("a card named by its suit alone"), PairsASuitWithAnElement(TEXT("the 7 of hearts")));
	TestEqual(TEXT("a line's literals"), TextLiterals(TEXT("Printf(TEXT(\"a \\\"b\\\"\"), TEXT(\"c\"))")).Num(), 2);

	// Every code line (not a comment, not a test) that still turns a suit into an element, by file, with its reason. A new one fails:
	// a monster's element is CardElement(Card) (its monster's under GElementFromMonster); SuitElement is only for a royal (J, Q, K, A:
	// its suit is its element by design) and for today's rule inside CardElement.
	struct FAllowed { const TCHAR* File; int32 Lines; const TCHAR* Why; };
	static const FAllowed Allowed[] = {
		{ TEXT("Rules/WarlokRulesCore.h"),     1, TEXT("its declaration") },
		{ TEXT("Rules/WarlokRulesCore.cpp"),   7, TEXT("its definition; CardElement's fallback (a classic card, the switch off); TerrainBonusText's words with the switch off "
			"(today, a square names the suit whose element gains); the royals' text (2 lines), the J power-up and the Q field") },
		{ TEXT("Rules/WarlokRulesAI.cpp"),     2, TEXT("the AI's J power-up: the J's element against its monsters'") },
		{ TEXT("Rules/WarlokPlays.cpp"),       4, TEXT("the preview of a J cross and a Q zone: the royal's terrain; the guided duel's J lessons (a J's element is its "
			"suit, as its power-up reads it)") },
		{ TEXT("WarlokDuelGameMode.cpp"),      2, TEXT("a J's target when cast or flipped from the flat game: the J's element") },
	};
	// Every code line whose words pair a suit with an element or a terrain (PairsASuitWithAnElement), by file, with its reason.
	static const FAllowed AllowedWords[] = {
		{ TEXT("MatchHUDWidgetI.cpp"),    2, TEXT("the deck viewer's column heads with the switch off (SPADES · GALE · MOUNTAIN); with it on a column names its suit only") },
		{ TEXT("WarlokDuelGameMode.cpp"), 1, TEXT("the element switch's own help text") },
	};
	const FString Root = FPaths::Combine(FPaths::ProjectDir(), TEXT("Source"));
	if (!IFileManager::Get().DirectoryExists(*Root))
	{
		AddInfo(TEXT("WARLOK_DRIFT no Source folder here (a packaged build): the source scan is skipped"));
		return true;
	}
	TArray<FString> Files;
	IFileManager::Get().FindFilesRecursive(Files, *Root, TEXT("*.cpp"), true, false);
	TArray<FString> Headers;
	IFileManager::Get().FindFilesRecursive(Headers, *Root, TEXT("*.h"), true, false);
	Files.Append(Headers);
	TMap<FString, int32> Found, Worded;
	TMap<FString, TArray<FString>> WordedAt;
	TArray<FString> Pairs;
	for (const FString& Path : Files)
	{
		if (Path.EndsWith(TEXT("Tests.cpp"))) { continue; }
		TArray<FString> Lines;
		if (!FFileHelper::LoadFileToStringArray(Lines, *Path)) { continue; }
		FString Rel = Path;
		FPaths::MakePathRelativeTo(Rel, *(FPaths::Combine(Root, TEXT("WarlokChess")) + TEXT("/")));
		for (int32 i = 0; i < Lines.Num(); ++i)
		{
			const FString L = Lines[i].TrimStart();
			if (L.StartsWith(TEXT("//")) || L.StartsWith(TEXT("*")) || L.StartsWith(TEXT("/*"))) { continue; }
			if (L.Contains(TEXT("SuitElement("))) { ++Found.FindOrAdd(Rel); }
			// Words that pair a suit with a bonus ("SPADES +5"): a square's or a card's bonus goes by element; say it with TerrainBonusText.
			for (const TCHAR* Suit : { TEXT("SPADES +"), TEXT("HEARTS +"), TEXT("DIAMONDS +"), TEXT("CLUBS +"), TEXT("SPADES -"), TEXT("HEARTS -"), TEXT("DIAMONDS -"), TEXT("CLUBS -") })
			{
				if (L.Contains(TEXT("TEXT(")) && L.Contains(Suit)) { Pairs.Add(FString::Printf(TEXT("%s:%d"), *Rel, i + 1)); }
			}
			// Words that tie a suit to an element or a terrain, in any one string on the line.
			bool bWorded = false;
			for (const FString& Lit : TextLiterals(L)) { bWorded |= PairsASuitWithAnElement(Lit); }
			if (bWorded) { ++Worded.FindOrAdd(Rel); WordedAt.FindOrAdd(Rel).Add(FString::FromInt(i + 1)); }
		}
	}
	for (const TPair<FString, int32>& F : Worded)
	{
		const FAllowed* A = nullptr;
		for (const FAllowed& Each : AllowedWords) { if (F.Key == Each.File) { A = &Each; } }
		const int32 Max = A ? A->Lines : 0;
		TestTrue(*FString::Printf(TEXT("%s ties a suit to an element in words on %d code lines (lines %s), %d listed (%s). A monster's element is "
			"its monster's: name the element; if these are today's words behind the switch, list them here with their reason"), *F.Key, F.Value,
			*FString::Join(WordedAt.FindChecked(F.Key), TEXT(", ")), Max, A ? A->Why : TEXT("none listed")), F.Value <= Max);
	}
	for (const TPair<FString, int32>& F : Found)
	{
		const FAllowed* A = nullptr;
		for (const FAllowed& Each : Allowed) { if (F.Key == Each.File) { A = &Each; } }
		const int32 Max = A ? A->Lines : 0;
		TestTrue(*FString::Printf(TEXT("%s maps a suit to an element on %d code lines, %d listed (%s). A monster's element is CardElement(Card); if this one "
			"is a royal's, list it here with its reason"), *F.Key, F.Value, Max, A ? A->Why : TEXT("none listed")), F.Value <= Max);
	}
	TestTrue(*FString::Printf(TEXT("no words pair a suit with a bonus (%s): name the element, from TerrainBonusText"), *FString::Join(Pairs, TEXT(", "))), Pairs.Num() == 0);
	AddInfo(FString::Printf(TEXT("WARLOK_DRIFT %d source files scanned; suit-to-element code in %d of them, suit-and-element words in %d"),
		Files.Num(), Found.Num(), Worded.Num()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWDriftRoyals, "Warlok.Core.Drift.ARoyalDoesWhatItsWordsSay", WDRIFT_TEST_FLAGS)
bool FWDriftRoyals::RunTest(const FString&)
{
	// Playtest 10 (warlok.Balance.RoyalScale): a royal's numbers live in one place and its card's words are built from them. Cast every
	// royal that states a number, at today's numbers and halved, and hold what it did against what its card says.
	using namespace WarlokDriftTests;
	const int32 ScaleWas = GRoyalScale, FreeWas = GSpellsFree;
	ON_SCOPE_EXIT { GRoyalScale = ScaleWas; GSpellsFree = FreeWas; };
	GSpellsFree = 0;
	int32 Checked = 0;
	auto Cast = [this](const FState& S, const FAction& A, const FString& Who) -> FState
	{
		const FResult R = ApplyAction(S, A);
		if (!TestTrue(*FString::Printf(TEXT("%s: plays (%s)"), *Who, *A.ToString()), R.Ok())) { AddError(R.Error); return S; }
		return R.State;
	};
	auto Says = [this](const FCard& Card, int32 Want, const FString& Who) -> TArray<int32>
	{
		const TArray<int32> N = Ints(RoyalCardText(Card));
		TestEqual(*FString::Printf(TEXT("%s: its words hold %d numbers (\"%s\")"), *Who, Want, *RoyalCardText(Card)), N.Num(), Want);
		return N.Num() == Want ? N : TArray<int32>();
	};
	for (const int32 Scale : { 100, 50 })
	{
		GRoyalScale = Scale;
		for (const ESuit Suit : GAllSuits)
		{
			// J, every suit: "Ally +Any (+Match Element) & Home cross".
			const FCard J = MakeCard(TEXT("J-drift"), 11, Suit);
			const FString Who = FString::Printf(TEXT("%d%%, J of %c"), Scale, SuitLetter(Suit));
			const TArray<int32> N = Says(J, 2, Who);
			if (N.Num() == 2)
			{
				FState S = RoyalTable(J);
				S.Pieces.Add(Mon(TEXT("Match"), 0, 3, 1, 5, SuitElement(Suit)));
				S.Pieces.Add(Mon(TEXT("Other"), 0, 2, 1, 5, SuitElement(Suit == ESuit::S ? ESuit::H : ESuit::S)));
				TestEqual(*(Who + TEXT(": a monster of its element gains what it says")), PieceOf(Cast(S, FAction::Spell(J.Id, TEXT("Match")), Who), TEXT("Match"))->PowerUp, N[1]);
				TestEqual(*(Who + TEXT(": another monster gains what it says")), PieceOf(Cast(S, FAction::Spell(J.Id, TEXT("Other")), Who), TEXT("Other"))->PowerUp, N[0]);
				++Checked;
			}
		}
		// The As and Qs that state a number. Your ally at 3,1, the rival's monster at 3,5.
		auto Table = [](const FCard& Card)
		{
			FState S = RoyalTable(Card);
			S.Pieces.Add(Mon(TEXT("Ally"), 0, 3, 1, 5, EElement::Wind));
			S.Pieces.Add(Mon(TEXT("Foe"), 1, 3, 5, 9, EElement::Fire));
			S.Players[0].LP = 50;
			return S;
		};
		{
			const FCard A = MakeCard(TEXT("A-drift"), 14, ESuit::S); // "Rival -N chips & allies +M ATK"
			const FString Who = FString::Printf(TEXT("%d%%, A of spades"), Scale);
			const TArray<int32> N = Says(A, 2, Who);
			if (N.Num() == 2)
			{
				const FState S = Table(A), R = Cast(S, FAction::Spell(A.Id), Who);
				TestEqual(*(Who + TEXT(": the rival loses what it says")), S.Players[1].LP - R.Players[1].LP, N[0]);
				TestEqual(*(Who + TEXT(": the ally gains what it says")), PieceOf(R, TEXT("Ally"))->PowerUp, N[1]);
				TestEqual(*(Who + TEXT(": the AI's sum is the same")), StrikeChips(), N[0]);
				++Checked;
			}
		}
		{
			const FCard A = MakeCard(TEXT("A-drift"), 14, ESuit::H); // "Strongest foe -N, bind 1 & Sea cross"
			const FString Who = FString::Printf(TEXT("%d%%, A of hearts"), Scale);
			const TArray<int32> N = Says(A, 2, Who);
			if (N.Num() == 2)
			{
				TestEqual(*(Who + TEXT(": the foe loses what it says")), PieceOf(Cast(Table(A), FAction::Spell(A.Id), Who), TEXT("Foe"))->PowerUp, -N[0]);
				++Checked;
			}
		}
		{
			const FCard A = MakeCard(TEXT("A-drift"), 14, ESuit::C); // "-P/foe (min Q), foes -R & Volcano"
			const FString Who = FString::Printf(TEXT("%d%%, A of clubs"), Scale);
			const TArray<int32> N = Says(A, 3, Who);
			if (N.Num() == 3)
			{
				const FState S = Table(A), R = Cast(S, FAction::Spell(A.Id), Who);
				TestEqual(*(Who + TEXT(": one foe: the rival loses what it says")), S.Players[1].LP - R.Players[1].LP, FMath::Max(N[1], N[0]));
				TestEqual(*(Who + TEXT(": the foe loses what it says")), PieceOf(R, TEXT("Foe"))->PowerUp, -N[2]);
				TestEqual(*(Who + TEXT(": the AI's sum is the same")), RainChips(1), FMath::Max(N[1], N[0]));
				++Checked;
			}
		}
		{
			const FCard Q = MakeCard(TEXT("Q-drift"), 12, ESuit::H); // "3x3 Sea, +N chips & allies +M ATK/DEF"
			const FString Who = FString::Printf(TEXT("%d%%, Q of hearts"), Scale);
			const TArray<int32> N = Says(Q, 4, Who);
			if (N.Num() == 4)
			{
				const FState S = Table(Q), R = Cast(S, FAction::Spell(Q.Id), Who);
				TestEqual(*(Who + TEXT(": you win back what it says")), R.Players[0].LP - S.Players[0].LP, N[2]);
				TestEqual(*(Who + TEXT(": the ally gains what it says")), PieceOf(R, TEXT("Ally"))->PowerUp, N[3]);
				++Checked;
			}
		}
		{
			const FCard Q = MakeCard(TEXT("Q-drift"), 12, ESuit::D); // "3x3 Wasteland, allies +M & clear traps"
			const FString Who = FString::Printf(TEXT("%d%%, Q of diamonds"), Scale);
			const TArray<int32> N = Says(Q, 3, Who);
			if (N.Num() == 3)
			{
				TestEqual(*(Who + TEXT(": the ally gains what it says")), PieceOf(Cast(Table(Q), FAction::Spell(Q.Id), Who), TEXT("Ally"))->PowerUp, N[2]);
				++Checked;
			}
		}
		{
			const FCard Q = MakeCard(TEXT("Q-drift"), 12, ESuit::C); // "3x3 Volcano, ready 1 ally & -N rival chips"
			const FString Who = FString::Printf(TEXT("%d%%, Q of clubs"), Scale);
			const TArray<int32> N = Says(Q, 4, Who);
			if (N.Num() == 4)
			{
				const FState S = Table(Q), R = Cast(S, FAction::Spell(Q.Id), Who);
				TestEqual(*(Who + TEXT(": the rival loses what it says")), S.Players[1].LP - R.Players[1].LP, N[3]);
				TestEqual(*(Who + TEXT(": the AI's sum is the same")), VolcanoChips(), N[3]);
				++Checked;
			}
		}
		// The Ks: set beside your leader at 2,1, then the rival's monster walks in (spades, diamonds) or attacks your monster beside it (hearts, clubs).
		for (const ESuit Suit : GAllSuits)
		{
			const FCard K = MakeCard(TEXT("K-drift"), 13, Suit);
			const FString Who = FString::Printf(TEXT("%d%%, K of %c"), Scale, SuitLetter(Suit));
			const bool bEntry = TrapKindOf(K) == ETrapKind::Entry;
			FState S = Cast(RoyalTable(K), FAction::SetTrap(K.Id, 2, 1), Who);
			S.Pieces.Add(Mon(TEXT("Guarded"), 0, 3, 1, 5, EElement::Wind));
			S.Pieces.Add(Mon(TEXT("Intruder"), 1, bEntry ? 2 : 3, 2, 30, EElement::Fire)); // ATK 30: above a K of spades' kill line
			S.Current = 1;
			const FState R = Cast(S, bEntry ? FAction::MoveTo(TEXT("Intruder"), 2, 1) : FAction::MoveTo(TEXT("Intruder"), 3, 1), Who);
			const TArray<int32> N = Ints(RoyalCardText(K));
			if (Suit == ESuit::S && TestEqual(*(Who + TEXT(": 3 numbers")), N.Num(), 3))
			{
				TestEqual(*(Who + TEXT(": the intruder loses what it says")), PieceOf(R, TEXT("Intruder")) ? PieceOf(R, TEXT("Intruder"))->PowerUp : 1, -N[1]);
			}
			else if (Suit == ESuit::D && TestEqual(*(Who + TEXT(": 2 numbers")), N.Num(), 2))
			{
				TestEqual(*(Who + TEXT(": the intruder loses what it says")), PieceOf(R, TEXT("Intruder")) ? PieceOf(R, TEXT("Intruder"))->PowerUp : 1, -N[0]);
			}
			else if (Suit == ESuit::H && TestEqual(*(Who + TEXT(": 2 numbers")), N.Num(), 2))
			{
				TestEqual(*(Who + TEXT(": the rival loses what it says")), S.Players[1].LP - R.Players[1].LP, N[1]);
				TestEqual(*(Who + TEXT(": the rules page's number is the same")), TrapChips(), N[1]);
			}
			else if (Suit == ESuit::C && TestEqual(*(Who + TEXT(": 1 number")), N.Num(), 1))
			{
				TestEqual(*(Who + TEXT(": the rival loses what it says")), S.Players[1].LP - R.Players[1].LP, N[0]);
				TestEqual(*(Who + TEXT(": the rules page's number is the same")), TrapChips(), N[0]);
			}
			++Checked;
		}
	}
	TestEqual(TEXT("every royal that states a number, at both scales"), Checked, 2 * (4 + 6 + 4));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWDriftHidden, "Warlok.Core.Drift.AFaceDownCardIsNamedAsTheRulesAllow", WDRIFT_TEST_FLAGS)
bool FWDriftHidden::RunTest(const FString&)
{
	// Playtest 11 (a first-timer's walk, 2026-11-27): with face-down play off (run v2, GAllowFaceDown 0) only a K is set face-down, yet
	// the rival's hidden card still read "A MONSTER, A SPELL OR A TRAP ... Attack it to see what it is" on four screens, and attacking
	// beside it is what springs it. The words now come from WarlokCore::HiddenCardKind / Advice / Short. This holds them to what the
	// rules let a player put face-down, under both settings, and keeps a screen from writing its own.
	using namespace WarlokDriftTests;
	const int32 Was = GAllowFaceDown;
	ON_SCOPE_EXIT { GAllowFaceDown = Was; };
	const FCard Seven = MakeCard(TEXT("7-drift"), 7, ESuit::S), Ace = MakeCard(TEXT("A-drift"), 14, ESuit::S), King = MakeCard(TEXT("K-drift"), 13, ESuit::S);
	for (const int32 On : { 0, 1 })
	{
		GAllowFaceDown = On;
		const bool bMonster = ApplyAction(RoyalTable(Seven), FAction::Summon(Seven.Id, 2, 1, true)).Ok();
		const bool bSpell = ApplyAction(RoyalTable(Ace), FAction::SetSpell(Ace.Id, 2, 1)).Ok();
		const bool bTrap = ApplyAction(RoyalTable(King), FAction::SetTrap(King.Id, 2, 1)).Ok();
		const FString Who = FString::Printf(TEXT("AllowFaceDown %d"), On);
		TestTrue(*FString::Printf(TEXT("%s: a K sets face-down"), *Who), bTrap);
		TestEqual(*FString::Printf(TEXT("%s: a monster may be summoned face-down"), *Who), bMonster, On != 0);
		TestEqual(*FString::Printf(TEXT("%s: a spell may be set face-down"), *Who), bSpell, On != 0);
		const FString Kind = HiddenCardKind(), Advice = HiddenCardAdvice(), Short = HiddenCardShort();
		TestEqual(*FString::Printf(TEXT("%s: \"%s\" names a monster only if one can be face-down"), *Who, *Kind), Kind.Contains(TEXT("MONSTER")), bMonster);
		TestEqual(*FString::Printf(TEXT("%s: \"%s\" names a spell only if one can be face-down"), *Who, *Kind), Kind.Contains(TEXT("SPELL")), bSpell);
		TestTrue(*FString::Printf(TEXT("%s: \"%s\" names a trap"), *Who, *Kind), Kind.Contains(TEXT("TRAP")));
		// "Attack it" is advice for a card that may be a monster. A trap is sprung by stepping on it or attacking beside it.
		TestEqual(*FString::Printf(TEXT("%s: \"%s\" sends you to attack it only if it may be a monster"), *Who, *Advice), Advice.Contains(TEXT("Attack it")), bMonster);
		if (!bMonster && !bSpell)
		{
			TestEqual(*FString::Printf(TEXT("%s: the plate's two words"), *Who), Short, FString(TEXT("A TRAP")));
			TestTrue(*FString::Printf(TEXT("%s: \"%s\" says what springs it"), *Who, *Advice), Advice.Contains(TEXT("steps on it")) && Advice.Contains(TEXT("beside it")));
		}
	}

	// No screen writes these words itself: outside WarlokPlays.cpp a line that says what a hidden card is fails here.
	const FString Root = FPaths::Combine(FPaths::ProjectDir(), TEXT("Source"));
	if (!IFileManager::Get().DirectoryExists(*Root))
	{
		AddInfo(TEXT("WARLOK_DRIFT no Source folder here (a packaged build): the source scan is skipped"));
		return true;
	}
	TArray<FString> Files;
	IFileManager::Get().FindFilesRecursive(Files, *Root, TEXT("*.cpp"), true, false);
	TArray<FString> At;
	for (const FString& Path : Files)
	{
		if (Path.EndsWith(TEXT("Tests.cpp")) || Path.EndsWith(TEXT("Rules/WarlokPlays.cpp"))) { continue; }
		TArray<FString> Lines;
		if (!FFileHelper::LoadFileToStringArray(Lines, *Path)) { continue; }
		for (int32 i = 0; i < Lines.Num(); ++i)
		{
			const FString L = Lines[i].TrimStart();
			if (L.StartsWith(TEXT("//")) || L.StartsWith(TEXT("*")) || L.StartsWith(TEXT("/*"))) { continue; }
			for (const FString& Lit : TextLiterals(L))
			{
				if (Lit.Contains(TEXT("A MONSTER, A SPELL OR A TRAP")) || Lit.Contains(TEXT("WHAT IS IT?")) || Lit.Contains(TEXT("see what it is")))
				{
					At.Add(FString::Printf(TEXT("%s:%d"), *FPaths::GetCleanFilename(Path), i + 1));
				}
			}
		}
	}
	TestTrue(*FString::Printf(TEXT("no screen says for itself what a hidden card is (%s): read WarlokCore::HiddenCardKind / Advice / Short"),
		*FString::Join(At, TEXT(", "))), At.Num() == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWDriftTurn, "Warlok.Core.Drift.EveryScreenCountsTurnsTheSameWay", WDRIFT_TEST_FLAGS)
bool FWDriftTurn::RunTest(const FString&)
{
	// Playtest 11 (a first-timer's walk, 2026-11-27): the top bar said "TURN 5 OF 30" and the win screen then said "TURNS 9". The rules
	// count each side's go; the top bar has counted rounds since Nov 7 2026, and the win screen, the duel-over plate and the pause menu
	// were never moved. They all read WarlokCore::TurnShown now. This holds its count, and keeps a screen from counting for itself.
	using namespace WarlokDriftTests;
	const int32 LimitWas = GTurnLimit;
	ON_SCOPE_EXIT { GTurnLimit = LimitWas; };
	GTurnLimit = 30;
	FState S = NewGame(9);
	const int32 Goes[] = { 0, 1, 2, 3, 9, 59, 60, 61, 200 }, Shown[] = { 1, 1, 1, 2, 5, 30, 30, 30, 30 };
	for (int32 i = 0; i < UE_ARRAY_COUNT(Goes); ++i)
	{
		S.Turn = Goes[i];
		TestEqual(*FString::Printf(TEXT("the rules' go %d shows as turn"), Goes[i]), TurnShown(S), Shown[i]);
	}

	const FString Root = FPaths::Combine(FPaths::ProjectDir(), TEXT("Source"));
	if (!IFileManager::Get().DirectoryExists(*Root))
	{
		AddInfo(TEXT("WARLOK_DRIFT no Source folder here (a packaged build): the source scan is skipped"));
		return true;
	}
	TArray<FString> Files;
	IFileManager::Get().FindFilesRecursive(Files, *Root, TEXT("*.cpp"), true, false);
	TArray<FString> Own, Unread;
	for (const FString& Path : Files)
	{
		if (Path.EndsWith(TEXT("Tests.cpp")) || Path.EndsWith(TEXT("Rules/WarlokPlays.cpp"))) { continue; }
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path)) { continue; }
		const FString Name = FPaths::GetCleanFilename(Path);
		// The old sum, written out on a screen.
		if (Text.Contains(TEXT("Turn + 1) / 2"), ESearchCase::CaseSensitive)) { Own.Add(Name); }
		// A screen that prints a turn ("TURN %d", a "TURNS" row) reads the shared count. In capitals, as the screens write: a log line's
		// "turn %d" and the rules' own text log ("- Turn 9: your move.", shown on no screen) count each side's go, as the rules do.
		const bool bPrints = Text.Contains(TEXT("TURN %d"), ESearchCase::CaseSensitive) || Text.Contains(TEXT("TEXT(\"TURNS\")"), ESearchCase::CaseSensitive);
		if (bPrints && !Text.Contains(TEXT("TurnShown("), ESearchCase::CaseSensitive)) { Unread.Add(Name); }
	}
	TestTrue(*FString::Printf(TEXT("no screen sums the turn for itself (%s): read WarlokCore::TurnShown"), *FString::Join(Own, TEXT(", "))), Own.Num() == 0);
	TestTrue(*FString::Printf(TEXT("every file that prints a turn reads WarlokCore::TurnShown (%s)"), *FString::Join(Unread, TEXT(", "))), Unread.Num() == 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
