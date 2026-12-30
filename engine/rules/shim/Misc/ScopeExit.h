#pragma once

#include <utility>

template <typename Fn>
class TScopeExitGuard {
public:
    explicit TScopeExitGuard(Fn&& fn) : fn_(std::move(fn)) {}
    ~TScopeExitGuard() { fn_(); }
    TScopeExitGuard(const TScopeExitGuard&) = delete;
    TScopeExitGuard& operator=(const TScopeExitGuard&) = delete;
private:
    Fn fn_;
};

struct FScopeExitHelper {
    template <typename Fn>
    TScopeExitGuard<Fn> operator+(Fn&& fn) const {
        return TScopeExitGuard<Fn>(std::move(fn));
    }
};

#define WARLOK_CONCAT_IMPL(a, b) a##b
#define WARLOK_CONCAT(a, b) WARLOK_CONCAT_IMPL(a, b)
#define ON_SCOPE_EXIT auto WARLOK_CONCAT(_warlok_scope_exit_, __LINE__) = FScopeExitHelper{} + [&]()
