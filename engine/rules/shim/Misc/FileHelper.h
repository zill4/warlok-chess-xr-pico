#pragma once

#include "CoreMinimal.h"
#include <fstream>
#include <sstream>

struct FFileHelper {
    static bool LoadFileToString(FString& out, const TCHAR* filename) {
        std::ifstream f(FString(filename).ToUtf8(), std::ios::binary);
        if (!f) return false;
        std::ostringstream ss;
        ss << f.rdbuf();
        out = FString::FromUtf8(ss.str());
        return true;
    }

    static bool LoadFileToStringArray(TArray<FString>& out, const TCHAR* filename) {
        out.Empty();
        std::ifstream f(FString(filename).ToUtf8());
        if (!f) return false;
        std::string line;
        while (std::getline(f, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            out.Add(FString::FromUtf8(line));
        }
        return true;
    }
};
