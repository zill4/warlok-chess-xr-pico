#pragma once

#include <algorithm>
#include <bit>
#include <cassert>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// Minimal C++20 compatibility shim so engine/rules compiles Source/WarlokChess/Rules/*.cpp
// directly with zero Unreal Engine dependencies and zero modifications to Source/.

using int8   = std::int8_t;
using int16  = std::int16_t;
using int32  = std::int32_t;
using int64  = std::int64_t;
using uint8  = std::uint8_t;
using uint16 = std::uint16_t;
using uint32 = std::uint32_t;
using uint64 = std::uint64_t;

using TCHAR    = char16_t;
using ANSICHAR = char;

#ifndef TEXT
#define TEXT_JOIN(x) u##x
#define TEXT(x) TEXT_JOIN(x)
#endif

#ifndef WARLOKCHESS_API
#define WARLOKCHESS_API
#endif

#ifndef INDEX_NONE
#define INDEX_NONE (-1)
#endif

constexpr int32 MAX_int32 = std::numeric_limits<int32>::max();
constexpr int32 MIN_int32 = std::numeric_limits<int32>::min();

struct FIntPoint {
    int32 X = 0;
    int32 Y = 0;
    constexpr FIntPoint() = default;
    constexpr FIntPoint(int32 x, int32 y) : X(x), Y(y) {}
    constexpr bool operator==(const FIntPoint& o) const { return X == o.X && Y == o.Y; }
    constexpr bool operator!=(const FIntPoint& o) const { return !(*this == o); }
    constexpr FIntPoint operator+(const FIntPoint& o) const { return {X + o.X, Y + o.Y}; }
    constexpr FIntPoint operator-(const FIntPoint& o) const { return {X - o.X, Y - o.Y}; }
};

namespace std {
template <>
struct hash<FIntPoint> {
    std::size_t operator()(const FIntPoint& p) const noexcept {
        return (static_cast<std::size_t>(static_cast<uint32>(p.X)) << 32) ^ static_cast<uint32>(p.Y);
    }
};
} // namespace std

template <typename T>
struct TGuardValue {
    T& Ref;
    T Old;
    TGuardValue(T& ref, const T& new_val) : Ref(ref), Old(ref) { Ref = new_val; }
    ~TGuardValue() { Ref = Old; }
    TGuardValue(const TGuardValue&) = delete;
    TGuardValue& operator=(const TGuardValue&) = delete;
};

struct FPlatformTime {
    static double Seconds() {
        using clock = std::chrono::steady_clock;
        static const auto t0 = clock::now();
        return std::chrono::duration<double>(clock::now() - t0).count();
    }
};

#ifndef UE_ARRAY_COUNT
template <typename T, std::size_t N>
constexpr int32 UE_ARRAY_COUNT_IMPL(const T (&)[N]) noexcept {
    return static_cast<int32>(N);
}
#define UE_ARRAY_COUNT(arr) UE_ARRAY_COUNT_IMPL(arr)
#endif

#ifndef check
#define check(expr) assert(expr)
#endif

#ifndef MoveTemp
template <typename T>
constexpr std::remove_reference_t<T>&& MoveTemp(T&& v) noexcept {
    return static_cast<std::remove_reference_t<T>&&>(v);
}
#endif

template <typename T>
inline void Swap(T& a, T& b) noexcept {
    std::swap(a, b);
}

template <typename Sig>
using TFunction = std::function<Sig>;

template <typename Sig>
using TFunctionRef = std::function<Sig>;

namespace ESearchCase {
enum Type { CaseSensitive, IgnoreCase };
}

namespace ESearchDir {
enum Type { FromStart, FromEnd };
}

enum class EAllowShrinking : uint8 { No, Yes };

struct FMemory {
    static void* Memcpy(void* dst, const void* src, std::size_t n) { return std::memcpy(dst, src, n); }
    static int32 Memcmp(const void* a, const void* b, std::size_t n) { return std::memcmp(a, b, n); }
    static void* Memset(void* dst, uint8 val, std::size_t n) { return std::memset(dst, val, n); }
    static void* Memzero(void* dst, std::size_t n) { return std::memset(dst, 0, n); }
};

struct FChar {
    static bool IsAlpha(TCHAR c) { return c < 128 && std::isalpha(static_cast<unsigned char>(c)) != 0; }
    static bool IsDigit(TCHAR c) { return c >= u'0' && c <= u'9'; }
    static bool IsWhitespace(TCHAR c) {
        return c == u' ' || c == u'\t' || c == u'\r' || c == u'\n' || c == u'\v' || c == u'\f';
    }
    static TCHAR ToLower(TCHAR c) { return (c >= u'A' && c <= u'Z') ? static_cast<TCHAR>(c + 32) : c; }
    static TCHAR ToUpper(TCHAR c) { return (c >= u'a' && c <= u'z') ? static_cast<TCHAR>(c - 32) : c; }
};

struct FCString {
    static int32 Strlen(const TCHAR* s) {
        if (!s) return 0;
        int32 n = 0;
        while (s[n]) ++n;
        return n;
    }
    static int32 Strcmp(const TCHAR* a, const TCHAR* b) {
        if (!a) a = TEXT("");
        if (!b) b = TEXT("");
        while (*a && *a == *b) { ++a; ++b; }
        return static_cast<int32>(*a) - static_cast<int32>(*b);
    }
    static int32 Stricmp(const TCHAR* a, const TCHAR* b) {
        if (!a) a = TEXT("");
        if (!b) b = TEXT("");
        while (*a && FChar::ToLower(*a) == FChar::ToLower(*b)) { ++a; ++b; }
        return static_cast<int32>(FChar::ToLower(*a)) - static_cast<int32>(FChar::ToLower(*b));
    }
    static int32 Atoi(const TCHAR* s) {
        if (!s) return 0;
        std::string tmp;
        while (*s) { tmp.push_back(*s < 128 ? static_cast<char>(*s) : ' '); ++s; }
        return std::atoi(tmp.c_str());
    }
    static float Atof(const TCHAR* s) {
        if (!s) return 0.0f;
        std::string tmp;
        while (*s) { tmp.push_back(*s < 128 ? static_cast<char>(*s) : ' '); ++s; }
        return std::strtof(tmp.c_str(), nullptr);
    }
};

struct FMath {
    template <typename T> static constexpr T Abs(T v) { return v < T(0) ? -v : v; }
    template <typename T> static constexpr T Min(T a, T b) { return a < b ? a : b; }
    template <typename T> static constexpr T Max(T a, T b) { return a > b ? a : b; }
    template <typename T> static constexpr T Clamp(T v, T lo, T hi) { return v < lo ? lo : (v > hi ? hi : v); }
    template <typename T> static constexpr T Sign(T v) { return (v > T(0)) ? T(1) : ((v < T(0)) ? T(-1) : T(0)); }
    static int32 FloorToInt(float v) { return static_cast<int32>(std::floor(v)); }
    static int32 FloorToInt(double v) { return static_cast<int32>(std::floor(v)); }
    static double FloorToDouble(double v) { return std::floor(v); }
    static int32 RoundToInt(float v) { return static_cast<int32>(std::floor(v + 0.5f)); }
    static bool IsNearlyEqual(float a, float b, float tol = 1e-4f) { return std::fabs(a - b) <= tol; }
    static bool IsNearlyEqual(double a, double b, double tol = 1e-8) { return std::fabs(a - b) <= tol; }
    static uint32 CountBits(uint64 bits) { return static_cast<uint32>(std::popcount(bits)); }
};

using FPlatformMath = FMath;

struct FDefaultAllocator {};
template <int32 NumInlineElements>
struct TInlineAllocator {};

template <typename T, typename Allocator = FDefaultAllocator>
class TArray {
    // Avoid std::vector<bool>'s bit-proxy specialization so operator[] returns a real bool&.
    static_assert(sizeof(bool) == sizeof(uint8), "bool must be 1 byte");
    using StoreT = std::conditional_t<std::is_same_v<T, bool>, uint8, T>;

public:
    using ElementType = T;

    TArray() = default;
    TArray(const T* ptr, int32 count) { Append(ptr, count); }
    TArray(std::initializer_list<T> init) {
        data_.reserve(init.size());
        for (const T& v : init) data_.push_back(static_cast<StoreT>(v));
    }
    template <typename OtherAlloc>
    TArray(const TArray<T, OtherAlloc>& other) {
        data_.reserve(static_cast<std::size_t>(other.Num()));
        for (const T& v : other) data_.push_back(static_cast<StoreT>(v));
    }

    int32 Num() const { return static_cast<int32>(data_.size()); }
    bool IsEmpty() const { return data_.empty(); }
    bool IsValidIndex(int32 idx) const { return idx >= 0 && idx < Num(); }

    void Empty(int32 slack = 0) {
        data_.clear();
        if (slack > 0) data_.reserve(static_cast<std::size_t>(slack));
    }
    void Reset(int32 new_size = 0) {
        data_.clear();
        if (new_size > 0) data_.reserve(static_cast<std::size_t>(new_size));
    }
    void Reserve(int32 n) { if (n > 0) data_.reserve(static_cast<std::size_t>(n)); }
    void SetNum(int32 n) { data_.resize(static_cast<std::size_t>(std::max(0, n))); }
    void SetNumUninitialized(int32 n) { data_.resize(static_cast<std::size_t>(std::max(0, n))); }
    void SetNumZeroed(int32 n) { data_.assign(static_cast<std::size_t>(std::max(0, n)), StoreT{}); }
    void Init(const T& val, int32 n) { data_.assign(static_cast<std::size_t>(std::max(0, n)), static_cast<StoreT>(val)); }

    void Swap(int32 a, int32 b) { std::swap(data_[static_cast<std::size_t>(a)], data_[static_cast<std::size_t>(b)]); }

    int32 Add(const T& item) {
        data_.push_back(static_cast<StoreT>(item));
        return Num() - 1;
    }
    int32 Add(T&& item) {
        if constexpr (std::is_same_v<T, bool>) data_.push_back(static_cast<uint8>(item));
        else data_.push_back(std::move(item));
        return Num() - 1;
    }
    template <typename... Args>
    int32 Emplace(Args&&... args) {
        if constexpr (std::is_same_v<T, bool>) data_.push_back(static_cast<uint8>(T(std::forward<Args>(args)...)));
        else data_.emplace_back(std::forward<Args>(args)...);
        return Num() - 1;
    }
    int32 AddDefaulted(int32 count = 1) {
        const int32 first = Num();
        for (int32 i = 0; i < count; ++i) data_.emplace_back();
        return first;
    }
    int32 AddUnique(const T& item) {
        const int32 idx = Find(item);
        return idx != INDEX_NONE ? idx : Add(item);
    }
    void Insert(const T& item, int32 index) {
        data_.insert(data_.begin() + index, static_cast<StoreT>(item));
    }
    void Insert(T&& item, int32 index) {
        if constexpr (std::is_same_v<T, bool>) data_.insert(data_.begin() + index, static_cast<uint8>(item));
        else data_.insert(data_.begin() + index, std::move(item));
    }
    template <typename OtherAlloc>
    void Append(const TArray<T, OtherAlloc>& other) {
        for (const T& v : other) Add(v);
    }
    void Append(std::initializer_list<T> init) {
        for (const T& v : init) Add(v);
    }
    void Append(const T* ptr, int32 count) {
        if (ptr && count > 0) {
            for (int32 i = 0; i < count; ++i) Add(ptr[i]);
        }
    }

    T Pop(EAllowShrinking = EAllowShrinking::Yes) {
        if constexpr (std::is_same_v<T, bool>) {
            bool v = data_.back() != 0;
            data_.pop_back();
            return v;
        } else {
            T v = std::move(data_.back());
            data_.pop_back();
            return v;
        }
    }
    T Pop(bool) { return Pop(); }

    void RemoveAt(int32 index, int32 count = 1, EAllowShrinking = EAllowShrinking::Yes) {
        if (index >= 0 && count > 0 && index + count <= Num()) {
            data_.erase(data_.begin() + index, data_.begin() + index + count);
        }
    }
    void RemoveAt(int32 index, int32 count, bool) { RemoveAt(index, count); }

    int32 Remove(const T& item) {
        const int32 before = Num();
        const StoreT target = static_cast<StoreT>(item);
        data_.erase(std::remove(data_.begin(), data_.end(), target), data_.end());
        return before - Num();
    }
    int32 RemoveSingle(const T& item) {
        const StoreT target = static_cast<StoreT>(item);
        auto it = std::find(data_.begin(), data_.end(), target);
        if (it == data_.end()) return 0;
        data_.erase(it);
        return 1;
    }
    template <typename Pred>
    int32 RemoveAll(Pred&& pred) {
        const int32 before = Num();
        data_.erase(std::remove_if(data_.begin(), data_.end(), [&](const StoreT& s) {
            return pred(reinterpret_cast<const T&>(s));
        }), data_.end());
        return before - Num();
    }

    bool Contains(const T& item) const { return Find(item) != INDEX_NONE; }
    template <typename Pred>
    bool ContainsByPredicate(Pred&& pred) const {
        return std::any_of(data_.begin(), data_.end(), [&](const StoreT& s) {
            return pred(reinterpret_cast<const T&>(s));
        });
    }

    int32 Find(const T& item) const {
        for (int32 i = 0; i < Num(); ++i) {
            if (reinterpret_cast<const T&>(data_[static_cast<std::size_t>(i)]) == item) return i;
        }
        return INDEX_NONE;
    }
    bool Find(const T& item, int32& out_index) const {
        out_index = Find(item);
        return out_index != INDEX_NONE;
    }
    template <typename Pred>
    T* FindByPredicate(Pred&& pred) {
        for (int32 i = 0; i < Num(); ++i) {
            T& ref = (*this)[i];
            if (pred(ref)) return &ref;
        }
        return nullptr;
    }
    template <typename Pred>
    const T* FindByPredicate(Pred&& pred) const {
        for (int32 i = 0; i < Num(); ++i) {
            const T& ref = (*this)[i];
            if (pred(ref)) return &ref;
        }
        return nullptr;
    }
    template <typename Pred>
    int32 IndexOfByPredicate(Pred&& pred) const {
        for (int32 i = 0; i < Num(); ++i) {
            if (pred((*this)[i])) return i;
        }
        return INDEX_NONE;
    }
    template <typename Pred>
    TArray<T> FilterByPredicate(Pred&& pred) const {
        TArray<T> out;
        for (int32 i = 0; i < Num(); ++i) {
            const T& ref = (*this)[i];
            if (pred(ref)) out.Add(ref);
        }
        return out;
    }

    void Sort() { std::sort(data_.begin(), data_.end()); }
    template <typename Pred>
    void Sort(Pred&& pred) {
        if constexpr (std::is_pointer_v<T> && !std::is_invocable_v<Pred, const T&, const T&>) {
            std::sort(data_.begin(), data_.end(), [&](const T& a, const T& b) { return pred(*a, *b); });
        } else {
            std::sort(data_.begin(), data_.end(), [&](const StoreT& a, const StoreT& b) {
                return pred(reinterpret_cast<const T&>(a), reinterpret_cast<const T&>(b));
            });
        }
    }
    void StableSort() { std::stable_sort(data_.begin(), data_.end()); }
    template <typename Pred>
    void StableSort(Pred&& pred) {
        if constexpr (std::is_pointer_v<T> && !std::is_invocable_v<Pred, const T&, const T&>) {
            std::stable_sort(data_.begin(), data_.end(), [&](const T& a, const T& b) { return pred(*a, *b); });
        } else {
            std::stable_sort(data_.begin(), data_.end(), [&](const StoreT& a, const StoreT& b) {
                return pred(reinterpret_cast<const T&>(a), reinterpret_cast<const T&>(b));
            });
        }
    }

    T& Last(int32 index_from_end = 0) { return (*this)[Num() - 1 - index_from_end]; }
    const T& Last(int32 index_from_end = 0) const { return (*this)[Num() - 1 - index_from_end]; }

    T* GetData() { return reinterpret_cast<T*>(data_.data()); }
    const T* GetData() const { return reinterpret_cast<const T*>(data_.data()); }

    T& operator[](int32 i) { return reinterpret_cast<T&>(data_[static_cast<std::size_t>(i)]); }
    const T& operator[](int32 i) const { return reinterpret_cast<const T&>(data_[static_cast<std::size_t>(i)]); }

    bool operator==(const TArray& o) const { return data_ == o.data_; }
    bool operator!=(const TArray& o) const { return data_ != o.data_; }

    T* begin() { return GetData(); }
    T* end() { return GetData() + Num(); }
    const T* begin() const { return GetData(); }
    const T* end() const { return GetData() + Num(); }

private:
    std::vector<StoreT> data_;
};

template <typename T>
class TArrayView {
public:
    TArrayView() = default;
    TArrayView(T* ptr, int32 count) : ptr_(ptr), count_(count) {}
    template <typename U, typename Alloc, typename = std::enable_if_t<std::is_convertible_v<U*, T*>>>
    TArrayView(TArray<U, Alloc>& arr) : ptr_(arr.GetData()), count_(arr.Num()) {}
    template <typename U, typename Alloc, typename = std::enable_if_t<std::is_convertible_v<const U*, T*>>>
    TArrayView(const TArray<U, Alloc>& arr) : ptr_(arr.GetData()), count_(arr.Num()) {}
    template <std::size_t N>
    TArrayView(T (&arr)[N]) : ptr_(arr), count_(static_cast<int32>(N)) {}

    int32 Num() const { return count_; }
    bool IsEmpty() const { return count_ <= 0; }
    T* GetData() const { return ptr_; }
    T& operator[](int32 i) const { return ptr_[i]; }
    T* begin() const { return ptr_; }
    T* end() const { return ptr_ + count_; }

private:
    T* ptr_ = nullptr;
    int32 count_ = 0;
};

class FString {
public:
    FString() = default;
    FString(const TCHAR* s) : str_(s ? s : TEXT("")) {}
    FString(int32 count, const TCHAR* s) : str_(s ? s : TEXT(""), static_cast<std::size_t>(std::max(0, count))) {}
    explicit FString(std::u16string s) : str_(std::move(s)) {}
    explicit FString(std::u16string_view sv) : str_(sv) {}
    FString(const ANSICHAR* ascii) { *this = FromUtf8(ascii ? ascii : ""); }

    static FString FromUtf8(std::string_view utf8) {
        std::u16string out;
        out.reserve(utf8.size());
        std::size_t i = 0;
        while (i < utf8.size()) {
            uint8 b0 = static_cast<uint8>(utf8[i]);
            uint32 cp = 0;
            if (b0 < 0x80) {
                cp = b0;
                i += 1;
            } else if ((b0 & 0xE0) == 0xC0 && i + 1 < utf8.size()) {
                cp = ((b0 & 0x1F) << 6) | (static_cast<uint8>(utf8[i + 1]) & 0x3F);
                i += 2;
            } else if ((b0 & 0xF0) == 0xE0 && i + 2 < utf8.size()) {
                cp = ((b0 & 0x0F) << 12) | ((static_cast<uint8>(utf8[i + 1]) & 0x3F) << 6) |
                     (static_cast<uint8>(utf8[i + 2]) & 0x3F);
                i += 3;
            } else if ((b0 & 0xF8) == 0xF0 && i + 3 < utf8.size()) {
                cp = ((b0 & 0x07) << 18) | ((static_cast<uint8>(utf8[i + 1]) & 0x3F) << 12) |
                     ((static_cast<uint8>(utf8[i + 2]) & 0x3F) << 6) | (static_cast<uint8>(utf8[i + 3]) & 0x3F);
                i += 4;
            } else {
                cp = 0xFFFD;
                i += 1;
            }
            if (cp <= 0xFFFF) {
                out.push_back(static_cast<char16_t>(cp));
            } else {
                cp -= 0x10000;
                out.push_back(static_cast<char16_t>(0xD800 + (cp >> 10)));
                out.push_back(static_cast<char16_t>(0xDC00 + (cp & 0x3FF)));
            }
        }
        return FString(std::move(out));
    }

    std::string ToUtf8() const {
        std::string out;
        out.reserve(str_.size());
        for (std::size_t i = 0; i < str_.size(); ++i) {
            uint32 cp = str_[i];
            if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < str_.size()) {
                uint32 lo = str_[i + 1];
                if (lo >= 0xDC00 && lo <= 0xDFFF) {
                    cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                    ++i;
                }
            }
            if (cp < 0x80) {
                out.push_back(static_cast<char>(cp));
            } else if (cp < 0x800) {
                out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else if (cp < 0x10000) {
                out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else {
                out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
        }
        return out;
    }

    const TCHAR* operator*() const { return str_.c_str(); }
    int32 Len() const { return static_cast<int32>(str_.size()); }
    bool IsEmpty() const { return str_.empty(); }
    void Empty(int32 slack = 0) { str_.clear(); if (slack > 0) str_.reserve(static_cast<std::size_t>(slack)); }
    void Reset(int32 new_size = 0) { str_.clear(); if (new_size > 0) str_.reserve(static_cast<std::size_t>(new_size)); }
    void Reserve(int32 n) { if (n > 0) str_.reserve(static_cast<std::size_t>(n)); }

    TCHAR& operator[](int32 i) { return str_[static_cast<std::size_t>(i)]; }
    const TCHAR& operator[](int32 i) const { return str_[static_cast<std::size_t>(i)]; }

    FString& Append(const FString& o) { str_.append(o.str_); return *this; }
    FString& Append(const TCHAR* s) { if (s) str_.append(s); return *this; }
    FString& AppendChar(TCHAR c) { str_.push_back(c); return *this; }
    FString& operator+=(const FString& o) { str_.append(o.str_); return *this; }
    FString& operator+=(const TCHAR* s) { if (s) str_.append(s); return *this; }
    FString& operator+=(TCHAR c) { str_.push_back(c); return *this; }

    FString operator+(const FString& o) const { FString r(*this); r += o; return r; }
    FString operator+(const TCHAR* s) const { FString r(*this); r += s; return r; }
    friend FString operator+(const TCHAR* a, const FString& b) { FString r(a); r += b; return r; }

    FString operator/(const FString& rhs) const {
        if (IsEmpty()) return rhs;
        if (rhs.IsEmpty()) return *this;
        FString out = *this;
        if (out.str_.back() != u'/' && out.str_.back() != u'\\') out.str_.push_back(u'/');
        if (rhs.str_.front() == u'/' || rhs.str_.front() == u'\\') out.str_.append(rhs.str_.substr(1));
        else out.str_.append(rhs.str_);
        return out;
    }
    FString operator/(const TCHAR* rhs) const { return *this / FString(rhs); }

    bool Equals(const FString& other, ESearchCase::Type sc = ESearchCase::CaseSensitive) const {
        if (str_.size() != other.str_.size()) return false;
        if (sc == ESearchCase::CaseSensitive) return str_ == other.str_;
        return FCString::Stricmp(str_.c_str(), other.str_.c_str()) == 0;
    }
    int32 Compare(const FString& other, ESearchCase::Type sc = ESearchCase::CaseSensitive) const {
        return sc == ESearchCase::CaseSensitive ? FCString::Strcmp(str_.c_str(), other.str_.c_str())
                                                : FCString::Stricmp(str_.c_str(), other.str_.c_str());
    }
    // UE's operator== on FString is case-insensitive by default! Wait: let's match UE exact semantics:
    // Actually in UE FString::operator== IS case-insensitive (FCString::Stricmp == 0)!
    // Let's verify: in WarlokRulesCore, case-sensitive equality uses .Equals(..., CaseSensitive) or Compare.
    // Using case-insensitive operator== matches UE's FString identically!
    bool operator==(const FString& o) const { return Equals(o, ESearchCase::IgnoreCase); }
    bool operator!=(const FString& o) const { return !Equals(o, ESearchCase::IgnoreCase); }
    bool operator==(const TCHAR* s) const { return FCString::Stricmp(str_.c_str(), s ? s : TEXT("")) == 0; }
    bool operator!=(const TCHAR* s) const { return FCString::Stricmp(str_.c_str(), s ? s : TEXT("")) != 0; }
    friend bool operator==(const TCHAR* a, const FString& b) { return b == a; }
    friend bool operator!=(const TCHAR* a, const FString& b) { return b != a; }
    bool operator<(const FString& o) const { return FCString::Stricmp(str_.c_str(), o.str_.c_str()) < 0; }

    FString ToUpper() const {
        FString r(*this);
        for (TCHAR& c : r.str_) c = FChar::ToUpper(c);
        return r;
    }
    FString ToLower() const {
        FString r(*this);
        for (TCHAR& c : r.str_) c = FChar::ToLower(c);
        return r;
    }

    FString Left(int32 count) const {
        const int32 n = FMath::Clamp(count, 0, Len());
        return FString(str_.substr(0, static_cast<std::size_t>(n)));
    }
    void LeftInline(int32 count) {
        const int32 n = FMath::Clamp(count, 0, Len());
        str_.resize(static_cast<std::size_t>(n));
    }
    void RemoveAt(int32 index, int32 count = 1) {
        if (index >= 0 && count > 0 && index < Len()) {
            str_.erase(static_cast<std::size_t>(index), static_cast<std::size_t>(FMath::Min(count, Len() - index)));
        }
    }
    bool FindChar(TCHAR ch, int32& out_idx) const {
        const std::size_t pos = str_.find(ch);
        if (pos == std::u16string::npos) { out_idx = INDEX_NONE; return false; }
        out_idx = static_cast<int32>(pos);
        return true;
    }
    FString Right(int32 count) const {
        const int32 n = FMath::Clamp(count, 0, Len());
        return FString(str_.substr(static_cast<std::size_t>(Len() - n)));
    }
    FString LeftChop(int32 count) const { return Left(Len() - count); }
    FString RightChop(int32 count) const { return Mid(count); }
    FString Mid(int32 start, int32 count = 0x7fffffff) const {
        if (start < 0) { count += start; start = 0; }
        if (start >= Len() || count <= 0) return {};
        const int32 n = FMath::Min(count, Len() - start);
        return FString(str_.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(n)));
    }

    FString TrimStart() const {
        std::size_t i = 0;
        while (i < str_.size() && FChar::IsWhitespace(str_[i])) ++i;
        return FString(str_.substr(i));
    }
    FString TrimStartAndEnd() const {
        std::size_t i = 0;
        while (i < str_.size() && FChar::IsWhitespace(str_[i])) ++i;
        std::size_t j = str_.size();
        while (j > i && FChar::IsWhitespace(str_[j - 1])) --j;
        return FString(str_.substr(i, j - i));
    }

    int32 Find(const TCHAR* sub, ESearchCase::Type sc = ESearchCase::IgnoreCase,
               ESearchDir::Type dir = ESearchDir::FromStart, int32 start_pos = INDEX_NONE) const {
        if (!sub) return INDEX_NONE;
        const int32 sub_len = FCString::Strlen(sub);
        const int32 len = Len();
        if (sub_len == 0) return (dir == ESearchDir::FromStart) ? FMath::Clamp(start_pos < 0 ? 0 : start_pos, 0, len) : len;
        if (sub_len > len) return INDEX_NONE;

        auto match_at = [&](int32 pos) -> bool {
            for (int32 k = 0; k < sub_len; ++k) {
                TCHAR a = str_[static_cast<std::size_t>(pos + k)];
                TCHAR b = sub[k];
                if (sc == ESearchCase::IgnoreCase) {
                    if (FChar::ToLower(a) != FChar::ToLower(b)) return false;
                } else {
                    if (a != b) return false;
                }
            }
            return true;
        };

        if (dir == ESearchDir::FromStart) {
            const int32 s = start_pos < 0 ? 0 : start_pos;
            for (int32 p = s; p <= len - sub_len; ++p) {
                if (match_at(p)) return p;
            }
        } else {
            const int32 s = (start_pos < 0 || start_pos > len - sub_len) ? (len - sub_len) : start_pos;
            for (int32 p = s; p >= 0; --p) {
                if (match_at(p)) return p;
            }
        }
        return INDEX_NONE;
    }
    int32 Find(const FString& sub, ESearchCase::Type sc = ESearchCase::IgnoreCase,
               ESearchDir::Type dir = ESearchDir::FromStart, int32 start_pos = INDEX_NONE) const {
        return Find(*sub, sc, dir, start_pos);
    }

    bool Contains(const TCHAR* sub, ESearchCase::Type sc = ESearchCase::IgnoreCase,
                  ESearchDir::Type dir = ESearchDir::FromStart) const {
        return Find(sub, sc, dir) != INDEX_NONE;
    }
    bool Contains(const FString& sub, ESearchCase::Type sc = ESearchCase::IgnoreCase,
                  ESearchDir::Type dir = ESearchDir::FromStart) const {
        return Find(*sub, sc, dir) != INDEX_NONE;
    }
    bool StartsWith(const TCHAR* pfx, ESearchCase::Type sc = ESearchCase::IgnoreCase) const {
        const int32 n = FCString::Strlen(pfx);
        if (n > Len()) return false;
        for (int32 i = 0; i < n; ++i) {
            TCHAR a = str_[static_cast<std::size_t>(i)];
            TCHAR b = pfx[i];
            if (sc == ESearchCase::IgnoreCase) {
                if (FChar::ToLower(a) != FChar::ToLower(b)) return false;
            } else {
                if (a != b) return false;
            }
        }
        return true;
    }
    bool StartsWith(const FString& pfx, ESearchCase::Type sc = ESearchCase::IgnoreCase) const {
        return StartsWith(*pfx, sc);
    }
    bool EndsWith(const TCHAR* sfx, ESearchCase::Type sc = ESearchCase::IgnoreCase) const {
        const int32 n = FCString::Strlen(sfx);
        if (n > Len()) return false;
        const int32 off = Len() - n;
        for (int32 i = 0; i < n; ++i) {
            TCHAR a = str_[static_cast<std::size_t>(off + i)];
            TCHAR b = sfx[i];
            if (sc == ESearchCase::IgnoreCase) {
                if (FChar::ToLower(a) != FChar::ToLower(b)) return false;
            } else {
                if (a != b) return false;
            }
        }
        return true;
    }
    bool EndsWith(const FString& sfx, ESearchCase::Type sc = ESearchCase::IgnoreCase) const {
        return EndsWith(*sfx, sc);
    }

    bool Split(const FString& sep, FString* left_s, FString* right_s,
               ESearchCase::Type sc = ESearchCase::IgnoreCase,
               ESearchDir::Type dir = ESearchDir::FromStart) const {
        const int32 pos = Find(sep, sc, dir);
        if (pos == INDEX_NONE) return false;
        if (left_s) *left_s = Left(pos);
        if (right_s) *right_s = Mid(pos + sep.Len());
        return true;
    }

    int32 ReplaceInline(const TCHAR* from, const TCHAR* to, ESearchCase::Type sc = ESearchCase::IgnoreCase) {
        if (!from || !*from) return 0;
        const int32 from_len = FCString::Strlen(from);
        const int32 to_len = to ? FCString::Strlen(to) : 0;
        int32 count = 0;
        int32 pos = 0;
        while ((pos = Find(from, sc, ESearchDir::FromStart, pos)) != INDEX_NONE) {
            str_.replace(static_cast<std::size_t>(pos), static_cast<std::size_t>(from_len), to ? to : TEXT(""));
            pos += to_len;
            ++count;
        }
        return count;
    }

    int32 ParseIntoArray(TArray<FString>& out, const TCHAR* delim, bool cull_empty = true) const {
        out.Empty();
        if (!delim || !*delim) {
            if (!IsEmpty() || !cull_empty) out.Add(*this);
            return out.Num();
        }
        const int32 dlen = FCString::Strlen(delim);
        int32 start = 0;
        for (;;) {
            const int32 pos = Find(delim, ESearchCase::CaseSensitive, ESearchDir::FromStart, start);
            if (pos == INDEX_NONE) {
                FString part = Mid(start);
                if (!cull_empty || !part.IsEmpty()) out.Add(MoveTemp(part));
                break;
            }
            FString part = Mid(start, pos - start);
            if (!cull_empty || !part.IsEmpty()) out.Add(MoveTemp(part));
            start = pos + dlen;
        }
        return out.Num();
    }

    int32 ParseIntoArrayWS(TArray<FString>& out, const TCHAR* extra_delims = nullptr, bool cull_empty = true) const {
        out.Empty();
        auto is_delim = [&](TCHAR c) -> bool {
            if (FChar::IsWhitespace(c)) return true;
            if (extra_delims) {
                for (const TCHAR* p = extra_delims; *p; ++p) {
                    if (c == *p) return true;
                }
            }
            return false;
        };
        int32 i = 0;
        const int32 len = Len();
        while (i < len) {
            while (i < len && is_delim(str_[static_cast<std::size_t>(i)])) ++i;
            if (i >= len) break;
            const int32 s = i;
            while (i < len && !is_delim(str_[static_cast<std::size_t>(i)])) ++i;
            FString tok = Mid(s, i - s);
            if (!cull_empty || !tok.IsEmpty()) out.Add(MoveTemp(tok));
        }
        return out.Num();
    }

    static FString FromInt(int32 v) { return FromUtf8(std::to_string(v)); }

    template <typename RangeType>
    static FString Join(const RangeType& arr, const TCHAR* sep) {
        FString out;
        bool first = true;
        for (const auto& s : arr) {
            if (!first && sep) out += sep;
            first = false;
            out += s;
        }
        return out;
    }

    template <typename RangeType, typename ProjType>
    static FString JoinBy(const RangeType& arr, const TCHAR* sep, ProjType&& proj) {
        FString out;
        bool first = true;
        for (const auto& item : arr) {
            if (!first && sep) out += sep;
            first = false;
            out += proj(item);
        }
        return out;
    }

    static FString Printf(const TCHAR* fmt, ...) {
        if (!fmt) return {};
        va_list args;
        va_start(args, fmt);
        std::u16string out;
        for (const TCHAR* p = fmt; *p; ++p) {
            if (*p != u'%') { out.push_back(*p); continue; }
            ++p;
            if (*p == u'%') { out.push_back(u'%'); continue; }

            // Parse flags, width, precision, length into a small ASCII format spec for snprintf
            std::string spec = "%";
            while (*p == u'-' || *p == u'+' || *p == u' ' || *p == u'#' || *p == u'0') {
                spec.push_back(static_cast<char>(*p++));
            }
            if (*p == u'*') {
                int w = va_arg(args, int);
                spec += std::to_string(w);
                ++p;
            } else {
                while (FChar::IsDigit(*p)) spec.push_back(static_cast<char>(*p++));
            }
            if (*p == u'.') {
                spec.push_back('.');
                ++p;
                if (*p == u'*') {
                    int pr = va_arg(args, int);
                    spec += std::to_string(pr);
                    ++p;
                } else {
                    while (FChar::IsDigit(*p)) spec.push_back(static_cast<char>(*p++));
                }
            }
            int lcount = 0;
            while (*p == u'l') { spec.push_back('l'); ++lcount; ++p; }
            if (*p == u'h' || *p == u'z') { spec.push_back(static_cast<char>(*p++)); }

            const TCHAR conv = *p;
            if (!conv) break;

            if (conv == u's') {
                const TCHAR* s = va_arg(args, const TCHAR*);
                if (!s) s = TEXT("(null)");
                out.append(s);
            } else if (conv == u'c') {
                const int ch = va_arg(args, int);
                out.push_back(static_cast<TCHAR>(ch));
            } else {
                spec.push_back(static_cast<char>(conv));
                char numbuf[128];
                if (conv == u'f' || conv == u'F' || conv == u'g' || conv == u'G' || conv == u'e' || conv == u'E') {
                    double dv = va_arg(args, double);
                    std::snprintf(numbuf, sizeof(numbuf), spec.c_str(), dv);
                } else if (conv == u'u' || conv == u'x' || conv == u'X' || conv == u'o') {
                    if (lcount >= 2) {
                        unsigned long long v = va_arg(args, unsigned long long);
                        std::snprintf(numbuf, sizeof(numbuf), spec.c_str(), v);
                    } else if (lcount == 1) {
                        unsigned long v = va_arg(args, unsigned long);
                        std::snprintf(numbuf, sizeof(numbuf), spec.c_str(), v);
                    } else {
                        unsigned int v = va_arg(args, unsigned int);
                        std::snprintf(numbuf, sizeof(numbuf), spec.c_str(), v);
                    }
                } else if (conv == u'p') {
                    void* ptr = va_arg(args, void*);
                    std::snprintf(numbuf, sizeof(numbuf), spec.c_str(), ptr);
                } else {
                    if (lcount >= 2) {
                        long long v = va_arg(args, long long);
                        std::snprintf(numbuf, sizeof(numbuf), spec.c_str(), v);
                    } else if (lcount == 1) {
                        long v = va_arg(args, long);
                        std::snprintf(numbuf, sizeof(numbuf), spec.c_str(), v);
                    } else {
                        int v = va_arg(args, int);
                        std::snprintf(numbuf, sizeof(numbuf), spec.c_str(), v);
                    }
                }
                for (const char* q = numbuf; *q; ++q) out.push_back(static_cast<TCHAR>(static_cast<uint8>(*q)));
            }
        }
        va_end(args);
        return FString(std::move(out));
    }

    auto begin() { return str_.begin(); }
    auto end() { return str_.end(); }
    auto begin() const { return str_.begin(); }
    auto end() const { return str_.end(); }
    const std::u16string& Raw() const { return str_; }

private:
    std::u16string str_;
};

// Case-insensitive hash matching FString::operator== (UE semantics)
namespace std {
template <>
struct hash<FString> {
    std::size_t operator()(const FString& s) const noexcept {
        std::size_t h = 1469598103934665603ULL;
        for (TCHAR c : s) {
            h ^= static_cast<std::size_t>(FChar::ToLower(c));
            h *= 1099511628211ULL;
        }
        return h;
    }
};
} // namespace std

template <typename K, typename V>
struct TPair {
    K Key{};
    V Value{};
    TPair() = default;
    TPair(const K& k, const V& v) : Key(k), Value(v) {}
    TPair(K&& k, V&& v) : Key(std::move(k)), Value(std::move(v)) {}
    TPair(const K& k, V&& v) : Key(k), Value(std::move(v)) {}
    TPair(K&& k, const V& v) : Key(std::move(k)), Value(v) {}
    bool operator==(const TPair& o) const { return Key == o.Key && Value == o.Value; }
};

template <typename T>
class TSet {
public:
    TSet() = default;
    TSet(std::initializer_list<T> init) {
        for (const T& v : init) Add(v);
    }
    void Add(const T& v, bool* already_in_set = nullptr) {
        auto [it, inserted] = set_.insert(v);
        if (already_in_set) *already_in_set = !inserted;
    }
    void Add(T&& v, bool* already_in_set = nullptr) {
        auto [it, inserted] = set_.insert(std::move(v));
        if (already_in_set) *already_in_set = !inserted;
    }
    bool Contains(const T& v) const { return set_.find(v) != set_.end(); }
    int32 Remove(const T& v) { return static_cast<int32>(set_.erase(v)); }
    int32 Num() const { return static_cast<int32>(set_.size()); }
    bool IsEmpty() const { return set_.empty(); }
    void Empty() { set_.clear(); }
    void Reset() { set_.clear(); }
    void Reserve(int32 n) { if (n > 0) set_.reserve(static_cast<std::size_t>(n)); }
    auto begin() const { return set_.begin(); }
    auto end() const { return set_.end(); }

private:
    std::unordered_set<T> set_;
};

template <typename K, typename V>
class TMap {
public:
    TMap() = default;
    V& Add(const K& k, const V& v) { return map_[k] = v; }
    V& Add(const K& k, V&& v) { return map_[k] = std::move(v); }
    V& FindOrAdd(const K& k) { return map_[k]; }
    V* Find(const K& k) {
        auto it = map_.find(k);
        return it != map_.end() ? &it->second : nullptr;
    }
    const V* Find(const K& k) const {
        auto it = map_.find(k);
        return it != map_.end() ? &it->second : nullptr;
    }
    V& FindChecked(const K& k) { return map_.at(k); }
    const V& FindChecked(const K& k) const { return map_.at(k); }
    V FindRef(const K& k) const {
        auto it = map_.find(k);
        return it != map_.end() ? it->second : V{};
    }
    bool Contains(const K& k) const { return map_.find(k) != map_.end(); }
    int32 Remove(const K& k) { return static_cast<int32>(map_.erase(k)); }
    int32 Num() const { return static_cast<int32>(map_.size()); }
    bool IsEmpty() const { return map_.empty(); }
    void Empty() { map_.clear(); }
    void Reset() { map_.clear(); }
    void Reserve(int32 n) { if (n > 0) map_.reserve(static_cast<std::size_t>(n)); }
    void GenerateValueArray(TArray<V>& out) const {
        out.Empty(Num());
        for (const auto& kv : map_) out.Add(kv.second);
    }
    V& operator[](const K& k) { return map_[k]; }

    // Iteration adapter exposing .Key / .Value (TPair-compatible)
    struct ConstIter {
        using Base = typename std::unordered_map<K, V>::const_iterator;
        Base it;
        TPair<K, V> operator*() const { return {it->first, it->second}; }
        ConstIter& operator++() { ++it; return *this; }
        bool operator!=(const ConstIter& o) const { return it != o.it; }
    };
    ConstIter begin() const { return {map_.begin()}; }
    ConstIter end() const { return {map_.end()}; }

private:
    std::unordered_map<K, V> map_;
};

#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
