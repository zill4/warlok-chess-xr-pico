#pragma once

#include "CoreMinimal.h"
#include <string>
#include <unordered_map>

// Lightweight in-memory config store for engine/rules (WarlokTips & settings tests).
class FConfigCacheIni {
public:
    bool GetBool(const TCHAR* section, const TCHAR* key, bool& value, const FString&) const {
        auto it = bools_.find(make_key(section, key));
        if (it == bools_.end()) return false;
        value = it->second;
        return true;
    }
    bool GetInt(const TCHAR* section, const TCHAR* key, int32& value, const FString&) const {
        auto it = ints_.find(make_key(section, key));
        if (it == ints_.end()) return false;
        value = it->second;
        return true;
    }
    void SetBool(const TCHAR* section, const TCHAR* key, bool value, const FString&) {
        bools_[make_key(section, key)] = value;
    }
    void SetInt(const TCHAR* section, const TCHAR* key, int32 value, const FString&) {
        ints_[make_key(section, key)] = value;
    }
    void Flush(bool, const FString&) {}

private:
    static std::string make_key(const TCHAR* section, const TCHAR* key) {
        return FString(section).ToUtf8() + "::" + FString(key).ToUtf8();
    }
    std::unordered_map<std::string, bool> bools_;
    std::unordered_map<std::string, int32> ints_;
};

inline FConfigCacheIni* GConfig = nullptr;
inline FString GGameUserSettingsIni;
