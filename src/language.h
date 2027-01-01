#pragma once
#include <atomic>

namespace ib {
// Only the preference is serialized. Never replace Auto with a detected value.
enum class Language { Auto = 0, Chinese = 1, English = 2 };

// Labels are declared in pairs so new menu items and updater states require
// both translations. The selected string is resolved when a page is drawn.
struct Caption {
    const char *zh, *en;
    constexpr Caption(const char* chinese, const char* english) : zh(chinese), en(english) {}
    constexpr const char* get(bool english) const { return english ? en : zh; }
};

namespace locale {
inline std::atomic<Language> game{Language::Chinese};
inline std::atomic<Language> preferred{Language::Auto};
}
inline void SetGameLanguage(Language lang) noexcept {
    if (lang != Language::Auto) locale::game.store(lang, std::memory_order_relaxed);
}
inline void SetPreferredLanguage(Language lang) noexcept {
    locale::preferred.store(lang, std::memory_order_relaxed);
}
inline bool IsEnglish(Language selection) noexcept {
    return (selection == Language::Auto ? locale::game.load(std::memory_order_relaxed) : selection)
           == Language::English;
}
inline bool EnglishActive() noexcept {
    return IsEnglish(locale::preferred.load(std::memory_order_relaxed));
}
} // namespace ib
