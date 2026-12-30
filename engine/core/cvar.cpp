#include "core/cvar.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace warlok::core {

int CVarEntry::get_int() const {
    switch (type) {
        case CVarType::Int:    return int_ptr ? *int_ptr : owned_int;
        case CVarType::Float:  return static_cast<int>(float_ptr ? *float_ptr : owned_float);
        case CVarType::String: return std::atoi((string_ptr ? *string_ptr : owned_string).c_str());
    }
    return 0;
}

float CVarEntry::get_float() const {
    switch (type) {
        case CVarType::Int:    return static_cast<float>(int_ptr ? *int_ptr : owned_int);
        case CVarType::Float:  return float_ptr ? *float_ptr : owned_float;
        case CVarType::String: return std::strtof((string_ptr ? *string_ptr : owned_string).c_str(), nullptr);
    }
    return 0.0f;
}

std::string CVarEntry::get_string() const {
    switch (type) {
        case CVarType::Int:    return std::to_string(get_int());
        case CVarType::Float: {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%g", get_float());
            return buf;
        }
        case CVarType::String: return string_ptr ? *string_ptr : owned_string;
    }
    return {};
}

void CVarEntry::set_int(int v) {
    if (type == CVarType::Int) {
        if (int_ptr) *int_ptr = v; else owned_int = v;
    } else if (type == CVarType::Float) {
        if (float_ptr) *float_ptr = static_cast<float>(v); else owned_float = static_cast<float>(v);
    } else {
        std::string s = std::to_string(v);
        if (string_ptr) *string_ptr = s; else owned_string = s;
    }
    if (on_change) on_change();
}

void CVarEntry::set_float(float v) {
    if (type == CVarType::Float) {
        if (float_ptr) *float_ptr = v; else owned_float = v;
    } else if (type == CVarType::Int) {
        if (int_ptr) *int_ptr = static_cast<int>(v); else owned_int = static_cast<int>(v);
    } else {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%g", v);
        if (string_ptr) *string_ptr = buf; else owned_string = buf;
    }
    if (on_change) on_change();
}

void CVarEntry::set_from_string(std::string_view val) {
    std::string s(val);
    if (type == CVarType::Int) {
        set_int(std::atoi(s.c_str()));
    } else if (type == CVarType::Float) {
        set_float(std::strtof(s.c_str(), nullptr));
    } else {
        if (string_ptr) *string_ptr = s; else owned_string = s;
        if (on_change) on_change();
    }
}

CVarRegistry& CVarRegistry::instance() {
    static CVarRegistry reg;
    return reg;
}

std::string CVarRegistry::to_lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

CVarEntry* CVarRegistry::register_int(std::string_view name, int default_val, std::string_view help,
                                      int* external_ref, std::function<void()> on_change) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string key = to_lower(name);
    auto entry = std::make_unique<CVarEntry>();
    entry->name = std::string(name);
    entry->help = std::string(help);
    entry->type = CVarType::Int;
    entry->int_ptr = external_ref;
    entry->owned_int = default_val;
    entry->on_change = std::move(on_change);
    CVarEntry* raw = entry.get();
    vars_[key] = std::move(entry);
    return raw;
}

CVarEntry* CVarRegistry::register_float(std::string_view name, float default_val, std::string_view help,
                                        float* external_ref, std::function<void()> on_change) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string key = to_lower(name);
    auto entry = std::make_unique<CVarEntry>();
    entry->name = std::string(name);
    entry->help = std::string(help);
    entry->type = CVarType::Float;
    entry->float_ptr = external_ref;
    entry->owned_float = default_val;
    entry->on_change = std::move(on_change);
    CVarEntry* raw = entry.get();
    vars_[key] = std::move(entry);
    return raw;
}

CVarEntry* CVarRegistry::register_string(std::string_view name, std::string_view default_val, std::string_view help,
                                         std::string* external_ref, std::function<void()> on_change) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string key = to_lower(name);
    auto entry = std::make_unique<CVarEntry>();
    entry->name = std::string(name);
    entry->help = std::string(help);
    entry->type = CVarType::String;
    entry->string_ptr = external_ref;
    entry->owned_string = std::string(default_val);
    entry->on_change = std::move(on_change);
    CVarEntry* raw = entry.get();
    vars_[key] = std::move(entry);
    return raw;
}

void CVarRegistry::register_command(std::string_view name, std::string_view /*help*/, CommandCallback cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    cmds_[to_lower(name)] = std::move(cb);
}

CVarEntry* CVarRegistry::find(std::string_view name) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = vars_.find(to_lower(name));
    return it != vars_.end() ? it->second.get() : nullptr;
}

bool CVarRegistry::exec(std::string_view command_line) {
    std::istringstream iss{std::string(command_line)};
    std::string head;
    if (!(iss >> head)) return false;

    std::string rest;
    std::getline(iss, rest);
    while (!rest.empty() && std::isspace(static_cast<unsigned char>(rest.front()))) {
        rest.erase(rest.begin());
    }

    std::string key = to_lower(head);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto cit = cmds_.find(key);
        if (cit != cmds_.end()) {
            CommandCallback cb = cit->second;
            std::vector<std::string> args;
            std::istringstream aiss(rest);
            std::string tok;
            while (aiss >> tok) args.push_back(tok);
            cb(args);
            return true;
        }
        auto vit = vars_.find(key);
        if (vit != vars_.end()) {
            if (!rest.empty()) {
                vit->second->set_from_string(rest);
            }
            return true;
        }
    }
    return false;
}

std::vector<std::string> CVarRegistry::list_names(std::string_view prefix) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string pfx = to_lower(prefix);
    std::vector<std::string> out;
    for (const auto& [k, v] : vars_) {
        if (pfx.empty() || k.rfind(pfx, 0) == 0) out.push_back(v->name);
    }
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace warlok::core
