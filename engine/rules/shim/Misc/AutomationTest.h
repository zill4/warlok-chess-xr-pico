#pragma once

#include "CoreMinimal.h"
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

#ifndef WITH_DEV_AUTOMATION_TESTS
#define WITH_DEV_AUTOMATION_TESTS 1
#endif

namespace EAutomationTestFlags {
constexpr uint32 EditorContext = 1u << 0;
constexpr uint32 EngineFilter  = 1u << 1;
} // namespace EAutomationTestFlags

class FAutomationTestBase {
public:
    FAutomationTestBase(const FString& in_name, const std::string& pretty_name)
        : name_(in_name), pretty_name_(pretty_name) {}
    virtual ~FAutomationTestBase() = default;

    virtual bool RunTest(const FString& Parameters) = 0;

    const std::string& PrettyName() const { return pretty_name_; }
    const std::vector<std::string>& Errors() const { return errors_; }
    const std::vector<std::string>& Infos() const { return infos_; }
    void ClearResults() { errors_.clear(); infos_.clear(); }

    void AddError(const FString& msg) { errors_.push_back(msg.ToUtf8()); }
    void AddError(const TCHAR* msg) { errors_.push_back(FString(msg).ToUtf8()); }
    void AddInfo(const FString& msg) { infos_.push_back(msg.ToUtf8()); }
    void AddInfo(const TCHAR* msg) { infos_.push_back(FString(msg).ToUtf8()); }

    bool TestTrue(const TCHAR* what, bool cond) {
        if (!cond) AddError(FString(what) + TEXT(": expected true"));
        return cond;
    }
    bool TestTrue(const FString& what, bool cond) { return TestTrue(*what, cond); }
    bool TestFalse(const TCHAR* what, bool cond) {
        if (cond) AddError(FString(what) + TEXT(": expected false"));
        return !cond;
    }
    bool TestFalse(const FString& what, bool cond) { return TestFalse(*what, cond); }
    template <typename T>
    bool TestNotNull(const TCHAR* what, const T* ptr) {
        if (ptr == nullptr) AddError(FString(what) + TEXT(": expected non-null"));
        return ptr != nullptr;
    }
    template <typename T>
    bool TestNotNull(const FString& what, const T* ptr) { return TestNotNull(*what, ptr); }
    template <typename T>
    bool TestNull(const TCHAR* what, const T* ptr) {
        if (ptr != nullptr) AddError(FString(what) + TEXT(": expected null"));
        return ptr == nullptr;
    }
    template <typename T>
    bool TestNull(const FString& what, const T* ptr) { return TestNull(*what, ptr); }

    template <typename A, typename B>
    bool TestEqual(const FString& what, const A& actual, const B& expected) {
        return TestEqual(*what, actual, expected);
    }

    template <typename A, typename B>
    bool TestEqual(const TCHAR* what, const A& actual, const B& expected) {
        bool ok = false;
        if constexpr (std::is_same_v<A, FString> && std::is_same_v<B, FString>) {
            ok = (actual == expected); // UE FString::operator== is case-insensitive
        } else if constexpr (std::is_same_v<A, FString> && std::is_same_v<B, const TCHAR*>) {
            ok = (actual == expected);
        } else if constexpr (std::is_enum_v<A> && std::is_enum_v<B>) {
            ok = static_cast<int64>(actual) == static_cast<int64>(expected);
        } else {
            ok = (actual == expected);
        }
        if (!ok) {
            std::ostringstream oss;
            oss << FString(what).ToUtf8() << ": actual != expected (" << fmt_val(actual) << " != " << fmt_val(expected) << ")";
            errors_.push_back(oss.str());
        }
        return ok;
    }

    bool TestEqual(const TCHAR* what, float actual, float expected, float tol) {
        const bool ok = FMath::IsNearlyEqual(actual, expected, tol);
        if (!ok) {
            std::ostringstream oss;
            oss << FString(what).ToUtf8() << ": " << actual << " != " << expected << " (tol " << tol << ")";
            errors_.push_back(oss.str());
        }
        return ok;
    }

    template <typename A, typename B>
    bool TestNotEqual(const TCHAR* what, const A& actual, const B& not_expected) {
        bool eq = false;
        if constexpr (std::is_same_v<A, FString> && std::is_same_v<B, FString>) {
            eq = actual.Equals(not_expected, ESearchCase::CaseSensitive);
        } else if constexpr (std::is_enum_v<A> && std::is_enum_v<B>) {
            eq = static_cast<int64>(actual) == static_cast<int64>(not_expected);
        } else {
            eq = (actual == not_expected);
        }
        if (eq) {
            std::ostringstream oss;
            oss << FString(what).ToUtf8() << ": expected not equal to " << fmt_val(not_expected);
            errors_.push_back(oss.str());
        }
        return !eq;
    }

    static std::vector<FAutomationTestBase*>& Registry() {
        static std::vector<FAutomationTestBase*> tests;
        return tests;
    }

private:
    template <typename T>
    static std::string fmt_val(const T& v) {
        if constexpr (std::is_same_v<T, FString>) {
            return "\"" + v.ToUtf8() + "\"";
        } else if constexpr (std::is_same_v<T, const TCHAR*>) {
            return "\"" + FString(v).ToUtf8() + "\"";
        } else if constexpr (std::is_enum_v<T>) {
            return std::to_string(static_cast<int64>(v));
        } else if constexpr (std::is_arithmetic_v<T>) {
            return std::to_string(v);
        } else {
            return "<value>";
        }
    }

    FString name_;
    std::string pretty_name_;
    std::vector<std::string> errors_;
    std::vector<std::string> infos_;
};

#define IMPLEMENT_SIMPLE_AUTOMATION_TEST(TClass, PrettyName, TFlags) \
    class TClass : public FAutomationTestBase { \
    public: \
        TClass() : FAutomationTestBase(TEXT(#TClass), PrettyName) { \
            FAutomationTestBase::Registry().push_back(this); \
        } \
        bool RunTest(const FString& Parameters) override; \
    }; \
    static TClass TClass##AutomationTestInstance;
