/* glimpse_plugin_settings.h: an engine's settings as Glimpse passes them
 * (the `options` of gp_ocr_open() and gp_translator_open(), the values of
 * gp_settings_widget()): lines of key=value, a value's backslashes and line
 * breaks written as \\ and \n. Header-only, C++ standard library only, so
 * that a plugin without Qt can use it as well as one with.
 *
 *   const gp::Settings settings = gp::Settings::parse(options);
 *   const int layers = settings.number("gpu_layers", 999);
 *   const std::string prompt = settings.text("prompt");
 *
 *   gp::Settings values;               // for gp_settings_values()
 *   values.set("mode", "sparse");
 *   values.set("keep_spaces", true);
 *   report(context, values.format().c_str()); */
#ifndef GLIMPSE_PLUGIN_SETTINGS_H
#define GLIMPSE_PLUGIN_SETTINGS_H

#include <cstdlib>
#include <map>
#include <string>

namespace gp {

class Settings
{
public:
    static Settings parse(const char *text)
    {
        Settings settings;
        std::string line;
        for (const char *p = text ? text : "";; ++p) {
            if (*p != '\n' && *p != '\0') {
                line += *p;
                continue;
            }
            const std::string::size_type eq = line.find('=');
            if (eq != std::string::npos && eq > 0)
                settings.m_values[line.substr(0, eq)] = unescape(line.substr(eq + 1));
            line.clear();
            if (*p == '\0')
                break;
        }
        return settings;
    }

    std::string format() const
    {
        std::string text;
        for (const auto &value : m_values)
            text += value.first + '=' + escape(value.second) + '\n';
        return text;
    }

    bool has(const std::string &key) const { return m_values.count(key) != 0; }

    std::string text(const std::string &key, const std::string &fallback = std::string()) const
    {
        const auto it = m_values.find(key);
        return it == m_values.end() ? fallback : it->second;
    }

    double number(const std::string &key, double fallback) const
    {
        const auto it = m_values.find(key);
        if (it == m_values.end() || it->second.empty())
            return fallback;
        char *end = nullptr;
        const double value = std::strtod(it->second.c_str(), &end);
        return end && *end == '\0' ? value : fallback;
    }

    bool check(const std::string &key, bool fallback) const
    {
        const auto it = m_values.find(key);
        return it == m_values.end() ? fallback : it->second == "true";
    }

    void set(const std::string &key, const std::string &value) { m_values[key] = value; }
    void set(const std::string &key, const char *value) { m_values[key] = value ? value : ""; }
    void set(const std::string &key, bool value) { m_values[key] = value ? "true" : "false"; }
    void set(const std::string &key, double value)
    {
        std::string text = std::to_string(value);
        if (text.find('.') != std::string::npos) { // 4.500000 -> 4.5, 4.000000 -> 4
            text.erase(text.find_last_not_of('0') + 1);
            if (text.back() == '.')
                text.pop_back();
        }
        m_values[key] = text;
    }
    void set(const std::string &key, int value) { m_values[key] = std::to_string(value); }

    const std::map<std::string, std::string> &values() const { return m_values; }

    static std::string escape(const std::string &value)
    {
        std::string out;
        for (const char c : value) {
            if (c == '\\')
                out += "\\\\";
            else if (c == '\n')
                out += "\\n";
            else if (c != '\r')
                out += c;
        }
        return out;
    }

    static std::string unescape(const std::string &value)
    {
        std::string out;
        for (std::string::size_type i = 0; i < value.size(); ++i) {
            if (value[i] == '\\' && i + 1 < value.size()) {
                ++i;
                out += value[i] == 'n' ? '\n' : value[i];
            } else if (value[i] != '\r') {
                out += value[i];
            }
        }
        return out;
    }

private:
    std::map<std::string, std::string> m_values;
};

} // namespace gp

#endif
