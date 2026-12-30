#pragma once

#include "CoreMinimal.h"

class FCommandLine {
public:
    static FString& Mutable() {
        static FString cmd;
        return cmd;
    }
    static const TCHAR* Get() { return *Mutable(); }
    static void Set(const FString& s) { Mutable() = s; }
};
