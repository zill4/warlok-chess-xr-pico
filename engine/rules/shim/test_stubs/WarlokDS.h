#pragma once

#include "WarlokRulesCore.h"

// Test-only minimal mirror of WarlokDS::FaceFromCore for WarlokRuleDriftTests.cpp:206.
// Mirrors Source/WarlokChess/WarlokDS.cpp:1649-1680's element computation from WarlokCore::CardElement.
namespace WarlokDS {

struct FCardFace {
    int32 Element = -1;
};

inline FCardFace FaceFromCore(const WarlokCore::FCard& C) {
    FCardFace F;
    const WarlokCore::EElement El = WarlokCore::CardElement(C);
    F.Element = (El != WarlokCore::EElement::None) ? (static_cast<int32>(El) - 1) : -1;
    return F;
}

} // namespace WarlokDS
