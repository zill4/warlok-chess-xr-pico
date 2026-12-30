#pragma once

#include "CoreMinimal.h"
#include <filesystem>

// The engine's own check (WarlokXrGame sets it: is the cooked mesh / texture there?), so content lookups such as
// WarlokArt's MonsterContentPresent work on a device with no Content folder. Unset: the repo's Content, as before.
inline bool (*GWarlokPackageExistsHook)(const FString& long_package_name) = nullptr;

struct FPackageName {
    static bool DoesPackageExist(const FString& long_package_name) {
        if (GWarlokPackageExistsHook) return GWarlokPackageExistsHook(long_package_name);
        // Check whether the matching Content/*.uasset exists on disk when running against the repo.
        FString rest = long_package_name;
        if (rest.StartsWith(TEXT("/Game/"))) {
            rest = rest.Mid(6);
#ifdef WARLOK_REPO_ROOT
            std::filesystem::path p = std::filesystem::path(WARLOK_REPO_ROOT) / "Content" / (rest.ToUtf8() + ".uasset");
            return std::filesystem::exists(p);
#endif
        }
        return false;
    }
};
