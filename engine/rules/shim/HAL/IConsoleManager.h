#pragma once

#include "CoreMinimal.h"
#include "core/cvar.h"

#include <functional>

enum EConsoleVariableFlags {
    ECVF_Default = 0,
    ECVF_SetByConsole = 1,
    ECVF_SetByCode = 2,
    ECVF_SetByCommandline = 3,
};

struct FOutputDevice {};
inline FOutputDevice GWarlokNullLog;
inline FOutputDevice* const GLog = &GWarlokNullLog;

class IConsoleCommand;
class IConsoleVariable;

class IConsoleObject {
public:
    virtual ~IConsoleObject() = default;
    virtual IConsoleCommand* AsCommand() { return nullptr; }
    virtual IConsoleVariable* AsVariable() { return nullptr; }
};

class IConsoleCommand : public IConsoleObject {
public:
    explicit IConsoleCommand(std::function<void(const TArray<FString>&)> fn) : fn_(std::move(fn)) {}
    IConsoleCommand* AsCommand() override { return this; }
    bool Execute(const TArray<FString>& args, void*, FOutputDevice&) {
        if (fn_) fn_(args);
        return true;
    }

private:
    std::function<void(const TArray<FString>&)> fn_;
};

class IConsoleVariable : public IConsoleObject {
public:
    explicit IConsoleVariable(warlok::core::CVarEntry* entry) : entry_(entry) {}
    IConsoleVariable* AsVariable() override { return this; }

    int32 GetInt() const { return entry_ ? entry_->get_int() : 0; }
    float GetFloat() const { return entry_ ? entry_->get_float() : 0.0f; }
    FString GetString() const { return entry_ ? FString::FromUtf8(entry_->get_string()) : FString(); }

    void Set(int32 v, EConsoleVariableFlags = ECVF_Default) { if (entry_) entry_->set_int(v); }
    void Set(float v, EConsoleVariableFlags = ECVF_Default) { if (entry_) entry_->set_float(v); }
    void Set(const TCHAR* v, EConsoleVariableFlags = ECVF_Default) {
        if (entry_) entry_->set_from_string(FString(v).ToUtf8());
    }

private:
    warlok::core::CVarEntry* entry_ = nullptr;
};

template <typename T>
class TAutoConsoleVariable {
public:
    TAutoConsoleVariable(const TCHAR* name, const T& default_val, const TCHAR* help,
                         EConsoleVariableFlags = ECVF_Default) {
        const std::string n = FString(name).ToUtf8();
        const std::string h = FString(help).ToUtf8();
        if constexpr (std::is_same_v<T, int32>) {
            entry_ = warlok::core::CVarRegistry::instance().register_int(n, default_val, h);
        } else if constexpr (std::is_same_v<T, float>) {
            entry_ = warlok::core::CVarRegistry::instance().register_float(n, default_val, h);
        } else if constexpr (std::is_same_v<T, FString>) {
            entry_ = warlok::core::CVarRegistry::instance().register_string(n, default_val.ToUtf8(), h);
        }
        wrapper_ = std::make_unique<IConsoleVariable>(entry_);
    }

    IConsoleVariable* operator->() const { return wrapper_.get(); }

    void Set(const T& v, EConsoleVariableFlags f = ECVF_Default) {
        if constexpr (std::is_same_v<T, int32>) wrapper_->Set(v, f);
        else if constexpr (std::is_same_v<T, float>) wrapper_->Set(v, f);
        else if constexpr (std::is_same_v<T, FString>) wrapper_->Set(*v, f);
    }

    T GetValueOnGameThread() const { return GetValueOnAnyThread(); }
    T GetValueOnAnyThread() const {
        if constexpr (std::is_same_v<T, int32>) return entry_ ? entry_->get_int() : 0;
        else if constexpr (std::is_same_v<T, float>) return entry_ ? entry_->get_float() : 0.0f;
        else if constexpr (std::is_same_v<T, FString>) return entry_ ? FString::FromUtf8(entry_->get_string()) : FString();
    }

private:
    warlok::core::CVarEntry* entry_ = nullptr;
    std::unique_ptr<IConsoleVariable> wrapper_;
};

class IConsoleManager {
public:
    static IConsoleManager& Get() {
        static IConsoleManager mgr;
        return mgr;
    }

    void RegisterConsoleCommand(const TCHAR* name, std::function<void(const TArray<FString>&)> fn) {
        commands_[FString(name).ToUtf8()] = std::make_unique<IConsoleCommand>(std::move(fn));
    }

    IConsoleVariable* FindConsoleVariable(const TCHAR* name) {
        warlok::core::CVarEntry* e = warlok::core::CVarRegistry::instance().find(FString(name).ToUtf8());
        if (!e) return nullptr;
        auto& ptr = wrappers_[e];
        if (!ptr) ptr = std::make_unique<IConsoleVariable>(e);
        return ptr.get();
    }

    IConsoleObject* FindConsoleObject(const TCHAR* name) {
        const std::string key = FString(name).ToUtf8();
        if (auto it = commands_.find(key); it != commands_.end()) return it->second.get();
        return FindConsoleVariable(name);
    }

private:
    std::unordered_map<warlok::core::CVarEntry*, std::unique_ptr<IConsoleVariable>> wrappers_;
    std::unordered_map<std::string, std::unique_ptr<IConsoleCommand>> commands_;
};
