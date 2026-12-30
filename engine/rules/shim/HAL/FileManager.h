#pragma once

#include "CoreMinimal.h"
#include <filesystem>

class IFileManager {
public:
    static IFileManager& Get() {
        static IFileManager mgr;
        return mgr;
    }

    bool DirectoryExists(const TCHAR* path) const {
        std::error_code ec;
        return std::filesystem::is_directory(std::filesystem::path(FString(path).ToUtf8()), ec);
    }

    void FindFilesRecursive(TArray<FString>& out_files, const TCHAR* start_dir, const TCHAR* wildcard,
                            bool files, bool directories, bool clear_file_names = true) const {
        if (clear_file_names) out_files.Empty();
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path root(FString(start_dir).ToUtf8());
        if (!fs::exists(root, ec)) return;

        const std::string wc = FString(wildcard ? wildcard : TEXT("*")).ToUtf8();
        auto matches = [&](const std::string& name) -> bool {
            if (wc == "*" || wc == "*.*") return true;
            if (wc.size() > 1 && wc[0] == '*') {
                std::string sfx = wc.substr(1);
                return name.size() >= sfx.size() &&
                       name.compare(name.size() - sfx.size(), sfx.size(), sfx) == 0;
            }
            return name == wc;
        };

        for (const auto& entry : fs::recursive_directory_iterator(root, ec)) {
            if (ec) break;
            const bool is_dir = entry.is_directory(ec);
            if ((is_dir && directories) || (!is_dir && files)) {
                if (matches(entry.path().filename().string())) {
                    out_files.Add(FString::FromUtf8(entry.path().generic_string()));
                }
            }
        }
    }
};
