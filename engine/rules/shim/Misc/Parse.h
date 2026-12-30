#pragma once

#include "CoreMinimal.h"

namespace FParse {

inline bool Param(const TCHAR* stream, const TCHAR* param) {
    if (!stream || !param) return false;
    const FString s(stream);
    const FString needle = FString(TEXT("-")) + param;
    int32 pos = 0;
    while ((pos = s.Find(needle, ESearchCase::IgnoreCase, ESearchDir::FromStart, pos)) != INDEX_NONE) {
        const int32 end = pos + needle.Len();
        const bool left_ok = (pos == 0 || FChar::IsWhitespace(s[pos - 1]));
        const bool right_ok = (end >= s.Len() || FChar::IsWhitespace(s[end]) || s[end] == u'=');
        if (left_ok && right_ok) return true;
        pos = end;
    }
    return false;
}

inline bool Value(const TCHAR* stream, const TCHAR* match, FString& out_val, bool bShouldStopOnSeparator = true) {
    if (!stream || !match) return false;
    const FString s(stream);
    const int32 pos = s.Find(match, ESearchCase::IgnoreCase);
    if (pos == INDEX_NONE) return false;
    int32 i = pos + FCString::Strlen(match);
    if (i < s.Len() && s[i] == u'"') {
        ++i;
        int32 j = i;
        while (j < s.Len() && s[j] != u'"') ++j;
        out_val = s.Mid(i, j - i);
        return true;
    }
    int32 j = i;
    while (j < s.Len() && !FChar::IsWhitespace(s[j]) && (!bShouldStopOnSeparator || s[j] != u',')) ++j;
    out_val = s.Mid(i, j - i);
    return true;
}

inline bool Value(const TCHAR* stream, const TCHAR* match, int32& out_val) {
    FString raw;
    if (!Value(stream, match, raw)) return false;
    out_val = FCString::Atoi(*raw);
    return true;
}

inline bool Value(const TCHAR* stream, const TCHAR* match, uint32& out_val) {
    FString raw;
    if (!Value(stream, match, raw)) return false;
    out_val = static_cast<uint32>(std::strtoul(raw.ToUtf8().c_str(), nullptr, 10));
    return true;
}

inline bool Value(const TCHAR* stream, const TCHAR* match, float& out_val) {
    FString raw;
    if (!Value(stream, match, raw)) return false;
    out_val = FCString::Atof(*raw);
    return true;
}

} // namespace FParse
