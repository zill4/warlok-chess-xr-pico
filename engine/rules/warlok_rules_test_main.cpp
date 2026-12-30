#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "rules/rules_cvars.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    static FConfigCacheIni test_config;
    GConfig = &test_config;
    warlok::rules::register_balance_cvars();

    std::string filter;
    bool list_only = false;
    bool verbose = false;
    std::string ue_cmdline;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--list") {
            list_only = true;
        } else if (arg == "--verbose" || arg == "-v") {
            verbose = true;
        } else if (arg.rfind("--filter=", 0) == 0) {
            filter = arg.substr(9);
        } else if (arg == "--filter" && i + 1 < argc) {
            filter = argv[++i];
        } else {
            if (!ue_cmdline.empty()) ue_cmdline += " ";
            ue_cmdline += arg;
        }
    }
    FCommandLine::Set(FString::FromUtf8(ue_cmdline));

    auto tests = FAutomationTestBase::Registry();
    std::sort(tests.begin(), tests.end(),
              [](const FAutomationTestBase* a, const FAutomationTestBase* b) {
                  return a->PrettyName() < b->PrettyName();
              });

    if (list_only) {
        for (const auto* t : tests) {
            if (filter.empty() || t->PrettyName().find(filter) != std::string::npos) {
                std::printf("%s\n", t->PrettyName().c_str());
            }
        }
        return 0;
    }

    const auto t0 = std::chrono::steady_clock::now();
    int ran = 0;
    int passed = 0;
    int failed = 0;

    for (auto* t : tests) {
        if (!filter.empty() && t->PrettyName().find(filter) == std::string::npos) {
            continue;
        }
        ++ran;
        t->ClearResults();
        const bool ret = t->RunTest(FString());
        const bool ok = ret && t->Errors().empty();
        if (ok) {
            ++passed;
            if (verbose) {
                std::printf("[PASS] %s\n", t->PrettyName().c_str());
                for (const auto& info : t->Infos()) {
                    std::printf("       INFO: %s\n", info.c_str());
                }
            } else {
                // Always surface WARLOK_GOLDEN lines for quick verification
                for (const auto& info : t->Infos()) {
                    if (info.find("WARLOK_GOLDEN") != std::string::npos) {
                        std::printf("  %s\n", info.c_str());
                    }
                }
            }
        } else {
            ++failed;
            std::printf("[FAIL] %s\n", t->PrettyName().c_str());
            for (const auto& info : t->Infos()) {
                std::printf("       INFO: %s\n", info.c_str());
            }
            for (const auto& err : t->Errors()) {
                std::printf("       ERR:  %s\n", err.c_str());
            }
            if (t->Errors().empty() && !ret) {
                std::printf("       ERR:  RunTest() returned false\n");
            }
        }
    }

    const auto t1 = std::chrono::steady_clock::now();
    const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    std::printf("\nWARLOK_ENGINE_TESTS passed=%d failed=%d total=%d time=%.1fms\n",
                passed, failed, ran, ms);
    return failed == 0 ? 0 : 1;
}
