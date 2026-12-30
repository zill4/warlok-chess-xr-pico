#pragma once

#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace warlok::core {

enum class CVarType { Int, Float, String };

struct CVarEntry {
    std::string name;
    std::string help;
    CVarType type = CVarType::Int;
    int* int_ptr = nullptr;
    float* float_ptr = nullptr;
    std::string* string_ptr = nullptr;
    int owned_int = 0;
    float owned_float = 0.0f;
    std::string owned_string;
    std::function<void()> on_change;

    int get_int() const;
    float get_float() const;
    std::string get_string() const;
    void set_from_string(std::string_view val);
    void set_int(int v);
    void set_float(float v);
};

using CommandCallback = std::function<void(const std::vector<std::string>& args)>;

class CVarRegistry {
public:
    static CVarRegistry& instance();

    CVarEntry* register_int(std::string_view name, int default_val, std::string_view help,
                            int* external_ref = nullptr, std::function<void()> on_change = {});
    CVarEntry* register_float(std::string_view name, float default_val, std::string_view help,
                              float* external_ref = nullptr, std::function<void()> on_change = {});
    CVarEntry* register_string(std::string_view name, std::string_view default_val, std::string_view help,
                               std::string* external_ref = nullptr, std::function<void()> on_change = {});
    void register_command(std::string_view name, std::string_view help, CommandCallback cb);

    CVarEntry* find(std::string_view name);
    bool exec(std::string_view command_line);
    std::vector<std::string> list_names(std::string_view prefix = {}) const;

private:
    static std::string to_lower(std::string_view s);
    mutable std::mutex mutex_;
    std::unordered_map<std::string, std::unique_ptr<CVarEntry>> vars_;
    std::unordered_map<std::string, CommandCallback> cmds_;
};

} // namespace warlok::core
