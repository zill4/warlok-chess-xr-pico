#pragma once

#include "CoreMinimal.h"
#include <filesystem>

struct FPaths {
    static FString ProjectDir() {
#ifdef WARLOK_REPO_ROOT
        return FString::FromUtf8(WARLOK_REPO_ROOT) + TEXT("/");
#else
        return FString::FromUtf8(std::filesystem::current_path().generic_string()) + TEXT("/");
#endif
    }

    template <typename... Args>
    static FString Combine(const Args&... parts) {
        FString out;
        auto append_one = [&](const FString& p) {
            if (out.IsEmpty()) out = p;
            else out = out / p;
        };
        (append_one(FString(parts)), ...);
        return out;
    }

    static FString GetCleanFilename(const FString& path) {
        std::filesystem::path p(path.ToUtf8());
        return FString::FromUtf8(p.filename().string());
    }

    static bool MakePathRelativeTo(FString& in_path, const TCHAR* relative_to) {
        std::error_code ec;
        std::filesystem::path p(in_path.ToUtf8());
        std::filesystem::path base(FString(relative_to).ToUtf8());
        auto rel = std::filesystem::relative(p, base, ec);
        if (ec) return false;
        in_path = FString::FromUtf8(rel.generic_string());
        return true;
    }
};
