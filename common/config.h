#ifndef CONFIG_H
#define CONFIG_H

#include <string>
#include <unordered_map>

class Config {
public:
    static Config& get_instance();
    
    bool load(const std::string& filepath);
    std::string get(const std::string& key, const std::string& default_val = "") const;
    int get_int(const std::string& key, int default_val = 0) const;

private:
    Config() = default;
    Config(const Config&) = delete;
    Config& operator=(const Config&) = delete;

    std::string trim(const std::string& str) const;

    std::unordered_map<std::string, std::string> m_settings;
};

#endif // CONFIG_H
