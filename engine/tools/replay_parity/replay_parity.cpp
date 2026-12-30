#include "WarlokMonsterDecks.h"
#include "WarlokRulesCore.h"
#include "WarlokRun.h"
#include "core/cvar.h"
#include "rules/rules_cvars.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

namespace WC = WarlokCore;

constexpr uint32 kGoldenHashToday = 0xb37ea882u;

uint32 fnv_u32(uint32 h, uint32 v) {
    for (int i = 0; i < 4; ++i) {
        h ^= (v >> (8 * i)) & 0xffu;
        h *= 16777619u;
    }
    return h;
}

uint32 fnv_str(uint32 h, const FString& s) {
    h = WC::Fnv1a(s, h);
    return fnv_u32(h, static_cast<uint32>(s.Len()));
}

// Deterministic full-state fingerprint covering LP, turn, current player, winner,
// terrain grid, all board pieces, both hands, and deck/grave sizes.
uint32 hash_state(const WC::FState& s) {
    uint32 h = 2166136261u;
    h = fnv_str(h, s.MapId);
    h = fnv_u32(h, static_cast<uint32>(s.Current));
    h = fnv_u32(h, static_cast<uint32>(s.Turn));
    h = fnv_u32(h, static_cast<uint32>(s.Winner + 1));
    h = fnv_u32(h, static_cast<uint32>(s.WinReason));
    h = fnv_u32(h, static_cast<uint32>(s.NextId));
    for (int y = 0; y < WC::Board; ++y) {
        for (int x = 0; x < WC::Board; ++x) {
            h = fnv_u32(h, static_cast<uint32>(s.Terrain[y][x]));
        }
    }
    for (int p = 0; p < 2; ++p) {
        const auto& pl = s.Players[p];
        h = fnv_u32(h, static_cast<uint32>(pl.LP));
        h = fnv_u32(h, static_cast<uint32>(pl.Deck.Num()));
        h = fnv_u32(h, static_cast<uint32>(pl.Hand.Num()));
        h = fnv_u32(h, static_cast<uint32>(pl.Grave.Num()));
        h = fnv_u32(h, static_cast<uint32>(pl.bCardPlayed ? 1 : 0));
        for (const auto& c : pl.Hand) {
            h = fnv_str(h, c.Id);
            h = fnv_u32(h, static_cast<uint32>(c.Rank));
            h = fnv_u32(h, static_cast<uint32>(c.Suit));
        }
    }
    h = fnv_u32(h, static_cast<uint32>(s.Pieces.Num()));
    for (const auto& pc : s.Pieces) {
        h = fnv_str(h, pc.Id);
        h = fnv_u32(h, static_cast<uint32>(pc.Owner));
        h = fnv_u32(h, static_cast<uint32>(pc.Kind));
        h = fnv_u32(h, static_cast<uint32>(pc.X));
        h = fnv_u32(h, static_cast<uint32>(pc.Y));
        h = fnv_u32(h, static_cast<uint32>(pc.BaseAtk));
        h = fnv_u32(h, static_cast<uint32>(pc.BaseDef));
        h = fnv_u32(h, static_cast<uint32>(pc.PowerUp));
        h = fnv_u32(h, static_cast<uint32>(pc.DefBonus));
        h = fnv_u32(h, static_cast<uint32>(pc.bFaceDown ? 1 : 0));
        h = fnv_u32(h, static_cast<uint32>(pc.Element));
        h = fnv_u32(h, static_cast<uint32>(pc.Stance));
        h = fnv_u32(h, static_cast<uint32>(pc.bActed ? 1 : 0));
        h = fnv_u32(h, static_cast<uint32>(pc.Bound));
    }
    return h;
}

bool parse_xy_and_flags(const std::string& rest, int32& x, int32& y, bool& face_down, WC::EStance& stance) {
    face_down = false;
    stance = WC::EStance::Atk;
    std::string coord = rest;
    std::size_t colon = rest.find(':');
    if (colon != std::string::npos) {
        coord = rest.substr(0, colon);
        std::string flags = rest.substr(colon);
        if (flags.find(":set") != std::string::npos) face_down = true;
        if (flags.find(":def") != std::string::npos) stance = WC::EStance::Def;
    }
    std::size_t comma = coord.find(',');
    if (comma == std::string::npos) return false;
    x = std::atoi(coord.substr(0, comma).c_str());
    y = std::atoi(coord.substr(comma + 1).c_str());
    return true;
}

bool parse_action(const std::string& s, WC::FAction& out) {
    if (s == "end") {
        out = WC::FAction::EndTurn();
        return true;
    }
    const std::size_t sep = s.find(':');
    if (sep == std::string::npos) return false;
    const std::string verb = s.substr(0, sep);
    const std::string body = s.substr(sep + 1);

    if (verb == "summon" || verb == "fuse" || verb == "trap" || verb == "setspell" || verb == "move") {
        const std::size_t at = body.find('@');
        if (at == std::string::npos) return false;
        const std::string lhs = body.substr(0, at);
        int32 x = 0, y = 0;
        bool fd = false;
        WC::EStance st = WC::EStance::Atk;
        if (!parse_xy_and_flags(body.substr(at + 1), x, y, fd, st)) return false;

        if (verb == "summon") {
            out = WC::FAction::Summon(FString::FromUtf8(lhs), x, y, fd, st);
        } else if (verb == "fuse") {
            TArray<FString> ids;
            std::istringstream iss(lhs);
            std::string tok;
            while (std::getline(iss, tok, '+')) {
                if (!tok.empty()) ids.Add(FString::FromUtf8(tok));
            }
            out = WC::FAction::Fuse(MoveTemp(ids), x, y, fd, st);
        } else if (verb == "trap") {
            out = WC::FAction::SetTrap(FString::FromUtf8(lhs), x, y);
        } else if (verb == "setspell") {
            out = WC::FAction::SetSpell(FString::FromUtf8(lhs), x, y);
        } else {
            out = WC::FAction::MoveTo(FString::FromUtf8(lhs), x, y);
        }
        return true;
    }
    if (verb == "flip" || verb == "spell") {
        const std::size_t gt = body.find('>');
        const FString id = FString::FromUtf8(gt == std::string::npos ? body : body.substr(0, gt));
        const FString tgt = gt == std::string::npos ? FString() : FString::FromUtf8(body.substr(gt + 1));
        out = (verb == "flip") ? WC::FAction::Flip(id, tgt) : WC::FAction::Spell(id, tgt);
        return true;
    }
    if (verb == "toggle") {
        out = WC::FAction::Toggle(FString::FromUtf8(body));
        return true;
    }
    return false;
}

int run_golden() {
    uint32 h = 2166136261u;
    int32 wins0 = 0, wins1 = 0, draws = 0, total_turns = 0;
    for (int32 m = 0; m < 3; ++m) {
        for (uint32 seed = 1; seed <= 10; ++seed) {
            const WC::FSimSummary sum = WC::SimulateAIGame(seed, WC::GetMapByIndex(m).Id);
            h = fnv_u32(h, static_cast<uint32>(sum.Winner + 1));
            h = fnv_u32(h, static_cast<uint32>(sum.Reason));
            h = fnv_u32(h, static_cast<uint32>(sum.Turn));
            h = fnv_u32(h, static_cast<uint32>(sum.LP0));
            h = fnv_u32(h, static_cast<uint32>(sum.LP1));
            h = fnv_u32(h, static_cast<uint32>(sum.Steps));
            h = fnv_u32(h, sum.TraceHash);
            if (sum.Winner == 0) ++wins0;
            else if (sum.Winner == 1) ++wins1;
            else ++draws;
            total_turns += sum.Turn;
        }
    }
    std::printf("WARLOK_REPLAY_GOLDEN hash=0x%08x expected=0x%08x games=30 p0=%d p1=%d draw=%d avgTurn=%.1f\n",
                h, kGoldenHashToday, wins0, wins1, draws, total_turns / 30.0);
    return (h == kGoldenHashToday) ? 0 : 1;
}

int record_replay(const std::string& out_path, uint32 seed, const std::string& map_id) {
    std::ofstream out(out_path);
    if (!out) {
        std::fprintf(stderr, "Failed to open output file: %s\n", out_path.c_str());
        return 1;
    }
    WC::FState s = WC::NewGame(seed, FString::FromUtf8(map_id));
    out << "version=1\n";
    out << "ruleset=today\n";
    out << "seed=" << seed << "\n";
    out << "map=" << map_id << "\n";
    out << "init_hash=0x" << std::hex << hash_state(s) << std::dec << "\n";

    uint32 trace_hash = 2166136261u;
    int32 steps = 0;
    while (!s.IsOver() && steps < 5000) {
        WC::FAction a = WC::AINextAction(s);
        WC::FResult r = WC::ApplyAction(s, a);
        if (!r.Ok()) {
            a = WC::FAction::EndTurn();
            r = WC::ApplyAction(s, a);
        }
        const FString astr = a.ToString();
        trace_hash = WC::Fnv1a(WarlokMonsters::ClassicIds(astr) + TEXT("\n"), trace_hash);
        s = MoveTemp(r.State);
        ++steps;
        char line[512];
        std::snprintf(line, sizeof(line), "step %d a=%s hash=0x%08x lp0=%d lp1=%d turn=%d winner=%d\n",
                      steps, astr.ToUtf8().c_str(), hash_state(s), s.Players[0].LP, s.Players[1].LP,
                      s.Turn, s.Winner);
        out << line;
    }
    char tail[256];
    std::snprintf(tail, sizeof(tail), "final steps=%d trace=0x%08x winner=%d reason=%d lp0=%d lp1=%d turn=%d\n",
                  steps, trace_hash, s.Winner, static_cast<int>(s.WinReason), s.Players[0].LP, s.Players[1].LP, s.Turn);
    out << tail;
    std::printf("WARLOK_REPLAY_RECORDED file=%s seed=%u map=%s steps=%d trace=0x%08x\n",
                out_path.c_str(), seed, map_id.c_str(), steps, trace_hash);
    return 0;
}

int verify_replay(const std::string& in_path) {
    std::ifstream in(in_path);
    if (!in) {
        std::fprintf(stderr, "Failed to open replay file: %s\n", in_path.c_str());
        return 1;
    }

    uint32 seed = 1;
    std::string map_id = "crossroads";
    bool has_init_hash = false;
    uint32 expected_init_hash = 0;
    bool initialized = false;
    WC::FState s;
    uint32 trace_hash = 2166136261u;
    int32 step_count = 0;

    auto ensure_init = [&]() {
        if (initialized) return true;
        s = WC::NewGame(seed, FString::FromUtf8(map_id));
        initialized = true;
        if (has_init_hash && hash_state(s) != expected_init_hash) {
            std::fprintf(stderr, "INIT HASH MISMATCH: actual=0x%08x expected=0x%08x\n",
                         hash_state(s), expected_init_hash);
            return false;
        }
        return true;
    };

    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        if (line.rfind("seed=", 0) == 0) {
            seed = static_cast<uint32>(std::strtoul(line.substr(5).c_str(), nullptr, 10));
        } else if (line.rfind("map=", 0) == 0) {
            map_id = line.substr(4);
        } else if (line.rfind("cvar ", 0) == 0) {
            warlok::core::CVarRegistry::instance().exec(line.substr(5));
        } else if (line.rfind("init_hash=", 0) == 0) {
            expected_init_hash = static_cast<uint32>(std::strtoul(line.substr(10).c_str(), nullptr, 16));
            has_init_hash = true;
        } else if (line.rfind("step ", 0) == 0) {
            if (!ensure_init()) return 1;
            std::istringstream iss(line);
            std::string kw, idx_tok, tok;
            iss >> kw >> idx_tok;
            std::string act_str;
            bool check_hash = false, check_lp0 = false, check_lp1 = false, check_turn = false;
            uint32 exp_hash = 0;
            int32 exp_lp0 = 0, exp_lp1 = 0, exp_turn = 0;
            while (iss >> tok) {
                if (tok.rfind("a=", 0) == 0) act_str = tok.substr(2);
                else if (tok.rfind("hash=", 0) == 0) { exp_hash = static_cast<uint32>(std::strtoul(tok.substr(5).c_str(), nullptr, 16)); check_hash = true; }
                else if (tok.rfind("lp0=", 0) == 0)  { exp_lp0 = std::atoi(tok.substr(4).c_str()); check_lp0 = true; }
                else if (tok.rfind("lp1=", 0) == 0)  { exp_lp1 = std::atoi(tok.substr(4).c_str()); check_lp1 = true; }
                else if (tok.rfind("turn=", 0) == 0) { exp_turn = std::atoi(tok.substr(5).c_str()); check_turn = true; }
            }
            WC::FAction a;
            if (!parse_action(act_str, a)) {
                std::fprintf(stderr, "Failed to parse action at step %d: %s\n", step_count + 1, act_str.c_str());
                return 1;
            }
            WC::FResult r = WC::ApplyAction(s, a);
            if (!r.Ok()) {
                std::fprintf(stderr, "Step %d action '%s' REJECTED: %s\n",
                             step_count + 1, act_str.c_str(), r.Error.ToUtf8().c_str());
                return 1;
            }
            trace_hash = WC::Fnv1a(WarlokMonsters::ClassicIds(a.ToString()) + TEXT("\n"), trace_hash);
            s = MoveTemp(r.State);
            ++step_count;

            const uint32 actual_h = hash_state(s);
            if (check_hash && actual_h != exp_hash) {
                std::fprintf(stderr, "Step %d (%s) HASH MISMATCH: actual=0x%08x expected=0x%08x\n",
                             step_count, act_str.c_str(), actual_h, exp_hash);
                return 1;
            }
            if (check_lp0 && s.Players[0].LP != exp_lp0) {
                std::fprintf(stderr, "Step %d (%s) LP0 MISMATCH: actual=%d expected=%d\n",
                             step_count, act_str.c_str(), s.Players[0].LP, exp_lp0);
                return 1;
            }
            if (check_lp1 && s.Players[1].LP != exp_lp1) {
                std::fprintf(stderr, "Step %d (%s) LP1 MISMATCH: actual=%d expected=%d\n",
                             step_count, act_str.c_str(), s.Players[1].LP, exp_lp1);
                return 1;
            }
            if (check_turn && s.Turn != exp_turn) {
                std::fprintf(stderr, "Step %d (%s) TURN MISMATCH: actual=%d expected=%d\n",
                             step_count, act_str.c_str(), s.Turn, exp_turn);
                return 1;
            }
        } else if (line.rfind("final ", 0) == 0) {
            std::istringstream iss(line);
            std::string kw, tok;
            iss >> kw;
            while (iss >> tok) {
                if (tok.rfind("trace=", 0) == 0) {
                    uint32 exp_trace = static_cast<uint32>(std::strtoul(tok.substr(6).c_str(), nullptr, 16));
                    if (trace_hash != exp_trace) {
                        std::fprintf(stderr, "FINAL TRACE MISMATCH: actual=0x%08x expected=0x%08x\n",
                                     trace_hash, exp_trace);
                        return 1;
                    }
                }
            }
        }
    }

    std::printf("WARLOK_REPLAY_OK file=%s steps=%d trace=0x%08x lp0=%d lp1=%d turn=%d winner=%d\n",
                in_path.c_str(), step_count, trace_hash, s.Players[0].LP, s.Players[1].LP, s.Turn, s.Winner);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    warlok::rules::register_balance_cvars();

    if (argc < 2) {
        std::printf("Usage:\n"
                    "  warlok_replay_parity --golden\n"
                    "  warlok_replay_parity --record <out.wreplay> [--seed N] [--map ID]\n"
                    "  warlok_replay_parity --verify <in.wreplay>\n");
        return 1;
    }

    std::string mode = argv[1];
    if (mode == "--golden") {
        return run_golden();
    }
    if (mode == "--record" && argc >= 3) {
        std::string out_path = argv[2];
        uint32 seed = 1;
        std::string map_id = "crossroads";
        for (int i = 3; i + 1 < argc; i += 2) {
            std::string k = argv[i];
            if (k == "--seed") seed = static_cast<uint32>(std::strtoul(argv[i + 1], nullptr, 10));
            else if (k == "--map") map_id = argv[i + 1];
        }
        return record_replay(out_path, seed, map_id);
    }
    if (mode == "--verify" && argc >= 3) {
        return verify_replay(argv[2]);
    }
    std::fprintf(stderr, "Unknown arguments.\n");
    return 1;
}
