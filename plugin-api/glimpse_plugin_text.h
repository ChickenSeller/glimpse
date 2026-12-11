/* glimpse_plugin_text.h: a plugin's own translations, for plugins of
 * plugin-api/glimpse_plugin.h. Plain C++ (no Qt), for any plugin.
 *
 * The plugin defines its table, ending with an empty row:
 *
 *   static const gp::Text kTexts[] = {
 *       {"Text recognition failed: %1", "文字识别失败：%1", "文字認識に失敗しました：%1"},
 *       {nullptr, nullptr, nullptr},
 *   };
 *
 * passes gp_set_language() on to gp::setLanguage(), and looks its texts up
 * with gp::tr(kTexts, "..."): the source text (English) when the language
 * has no translation. "%1", "%2" are left for the plugin to fill in. */
#ifndef GLIMPSE_PLUGIN_TEXT_H
#define GLIMPSE_PLUGIN_TEXT_H

#include <cstring>
#include <string>

namespace gp {

struct Text {
    const char *source; // English
    const char *zh_CN;
    const char *ja;
};

inline std::string &currentLanguage()
{
    static std::string language = "en";
    return language;
}

inline void setLanguage(const char *language)
{
    currentLanguage() = language && *language ? language : "en";
}

inline const char *tr(const Text *table, const char *source)
{
    const std::string &language = currentLanguage();
    for (const Text *t = table; t->source; ++t) {
        if (std::strcmp(t->source, source) != 0)
            continue;
        const char *text = language == "zh_CN" ? t->zh_CN : language == "ja" ? t->ja : nullptr;
        return text && *text ? text : t->source;
    }
    return source;
}

// Replaces "%1" (or `marker`) in `text` with `value`.
inline std::string arg(std::string text, const std::string &value, const char *marker = "%1")
{
    const std::string::size_type at = text.find(marker);
    if (at != std::string::npos)
        text.replace(at, std::strlen(marker), value);
    return text;
}

} // namespace gp

#endif
