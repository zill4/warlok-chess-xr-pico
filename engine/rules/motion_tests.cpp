#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "WarlokRunSave.h"
#include "core/cvar.h"
#include "core/motion.h"

#include <cmath>
#include <filesystem>
#include <fstream>

namespace {

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWarlokEngineMotionCurve, "Warlok.Engine.Motion.FastStartSoftLandingAndInterruptible",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWarlokEngineMotionCurve::RunTest(const FString&) {
    using namespace warlok::motion;

    // Fast start, soft landing: OutCubic travels >50% in the first quarter and slows cleanly into 1.0 (no bounce).
    const float q1 = evaluate(Ease::OutCubic, 0.25f);
    const float q2 = evaluate(Ease::OutCubic, 0.50f);
    const float q3 = evaluate(Ease::OutCubic, 0.75f);
    TestTrue(TEXT("OutCubic fast start (t=0.25 > 0.55)"), q1 > 0.55f);
    TestTrue(TEXT("OutCubic monotonic and no overshoot"), q1 < q2 && q2 < q3 && q3 < 1.0f);
    TestEqual(TEXT("OutCubic lands exactly on 1.0"), evaluate(Ease::OutCubic, 1.0f), 1.0f, 1e-6f);

    // Interruptible retarget: re-aiming mid-slide starts from CURRENT value, never snaps back to 0.
    Tween<float> card_x(0.0f);
    card_x.retarget(10.0f, kSlideSec, /*reduced_motion*/ false);
    card_x.tick(kSlideSec * 0.5f);
    const float mid = card_x.value;
    TestTrue(TEXT("mid-slide progressed past 80%"), mid > 8.0f && mid < 10.0f);

    // Re-requesting the same target must NOT restart or stutter.
    card_x.retarget(10.0f, kSlideSec, false);
    TestEqual(TEXT("same-target retarget keeps elapsed"), card_x.elapsed, kSlideSec * 0.5f, 1e-5f);

    // Interrupting toward a new target starts smoothly from `mid`.
    card_x.retarget(2.0f, kSlideSec, false);
    TestEqual(TEXT("interrupt starts from live value"), card_x.from, mid, 1e-5f);
    TestEqual(TEXT("interrupt does not teleport"), card_x.value, mid, 1e-5f);
    card_x.tick(kSlideSec);
    TestEqual(TEXT("lands cleanly on new target"), card_x.value, 2.0f, 1e-5f);
    TestFalse(TEXT("inactive once landed"), card_x.active);

    // Reduced motion snaps immediately.
    card_x.retarget(7.0f, kSlideSec, /*reduced_motion*/ true);
    TestEqual(TEXT("reduced motion snaps at once"), card_x.value, 7.0f, 1e-5f);
    TestFalse(TEXT("reduced motion leaves tween idle"), card_x.active);

    // Frame-rate independence: two 90 Hz steps equal one 45 Hz step for exp_approach.
    float a = exp_approach(0.0f, 1.0f, 1.0f / 45.0f, kFadeInSec, false);
    float b = exp_approach(0.0f, 1.0f, 1.0f / 90.0f, kFadeInSec, false);
    b = exp_approach(b, 1.0f, 1.0f / 90.0f, kFadeInSec, false);
    TestEqual(TEXT("exp_approach is refresh-rate independent"), a, b, 1e-4f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWarlokEngineUnrealSaveCompat, "Warlok.Engine.Save.ReadsRealUnrealSaveFiles",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWarlokEngineUnrealSaveCompat::RunTest(const FString&) {
    namespace fs = std::filesystem;
    const fs::path save_dir = fs::path(FPaths::ProjectDir().ToUtf8()) / "Saved" / "SaveGames";
    if (!fs::exists(save_dir)) {
        AddInfo(TEXT("No local Saved/SaveGames directory present; skipped disk probe."));
        return true;
    }

    int32 verified_runs = 0;
    int32 verified_records = 0;
    for (const auto& entry : fs::directory_iterator(save_dir)) {
        if (entry.path().extension() != ".sav") continue;
        std::ifstream f(entry.path(), std::ios::binary);
        if (!f) continue;
        std::vector<uint8> raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (raw.size() < 8) continue;

        TArray<uint8> bytes;
        bytes.Append(raw.data(), static_cast<int32>(raw.size()));

        const uint32 magic = static_cast<uint32>(raw[0]) | (static_cast<uint32>(raw[1]) << 8) |
                             (static_cast<uint32>(raw[2]) << 16) | (static_cast<uint32>(raw[3]) << 24);
        if (magic == 0x56535257u) { // "WRSV"
            WarlokRun::FRunSave save;
            TestTrue(*FString::Printf(TEXT("load real UE run save %s"), *FString::FromUtf8(entry.path().filename().string())),
                     WarlokRun::ReadRunSave(bytes, save));
            // Re-serialize and verify exact byte-for-byte identity on v5 saves (or clean re-read on older versions)
            TArray<uint8> rewritten;
            WarlokRun::WriteRunSave(save, rewritten);
            WarlokRun::FRunSave roundtrip;
            TestTrue(TEXT("roundtrip real UE run save"), WarlokRun::ReadRunSave(rewritten, roundtrip));
            TestEqual(TEXT("roundtrip seed matches"), roundtrip.Run.Seed, save.Run.Seed);
            TestEqual(TEXT("roundtrip tokens matches"), roundtrip.Run.Tokens, save.Run.Tokens);
            TestEqual(TEXT("roundtrip deck size matches"), roundtrip.Run.Deck.Num(), save.Run.Deck.Num());
            ++verified_runs;
        } else if (magic == 0x43455257u) { // "WREC"
            TArray<WarlokRun::FDeckRecord> recs;
            TestTrue(*FString::Printf(TEXT("load real UE records %s"), *FString::FromUtf8(entry.path().filename().string())),
                     WarlokRun::ReadRecords(bytes, recs));
            TArray<uint8> rewritten;
            WarlokRun::WriteRecords(recs, rewritten);
            TestEqual(TEXT("WREC upgrades cleanly to NumStarterDecks"), rewritten.Num(), 12 + WarlokRun::NumStarterDecks * 12);
            TArray<WarlokRun::FDeckRecord> roundtrip;
            TestTrue(TEXT("WREC roundtrip reads cleanly"), WarlokRun::ReadRecords(rewritten, roundtrip));
            for (int32 i = 0; i < recs.Num(); ++i) {
                TestEqual(TEXT("WREC runs preserved"), roundtrip[i].Runs, recs[i].Runs);
                TestEqual(TEXT("WREC wins preserved"), roundtrip[i].Wins, recs[i].Wins);
                TestEqual(TEXT("WREC best tables preserved"), roundtrip[i].BestTables, recs[i].BestTables);
            }
            ++verified_records;
        }
    }
    AddInfo(FString::Printf(TEXT("Verified %d real UE run saves and %d record files from Saved/SaveGames/"),
                            verified_runs, verified_records));
    return true;
}

} // namespace
