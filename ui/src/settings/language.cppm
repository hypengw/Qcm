export module qcm.vui_ui:settings.language;
import :l10n.settings;
import rstd;
import vui;
import vui.compose;

using namespace rstd::prelude;
using namespace rstd::literals;

export namespace qcm::vui_ui
{
enum class UiLanguage
{
    System,
    English,
    SimplifiedChinese
};

struct UiLanguageChoice {
    UiLanguage language;
    ref<str>   id;
};

constexpr UiLanguageChoice ui_languages[] {
    { UiLanguage::System, "system"_str },
    { UiLanguage::English, "en"_str },
    { UiLanguage::SimplifiedChinese, "zh-Hans"_str },
};

auto ui_language_id(UiLanguage language) -> ref<str> {
    for (const auto& choice : ui_languages)
        if (choice.language == language) return choice.id;
    return ui_languages[0].id;
}

auto ui_language_from_id(ref<str> id) -> UiLanguage {
    for (const auto& choice : ui_languages)
        if (choice.id == id) return choice.language;
    return UiLanguage::System;
}

auto ui_locale(UiLanguage language, slice<String> preferred = {}) -> vui::compose::LocaleContext {
    const auto supported = l10n::settings::supported_locales();
    const auto selection = [&] {
        if (language == UiLanguage::System) return vui::l10n::resolve_locale(supported, preferred);
        const String forced[] { String::make(ui_language_id(language)) };
        return vui::l10n::resolve_locale(supported, slice<String>::from_array(forced));
    }();
    const auto locale = supported[selection.index];
    using Direction   = vui::compose::LayoutDirection;
    return { String::make(locale),
             String::make(locale),
             selection.right_to_left ? Direction::RightToLeft : Direction::LeftToRight };
}
} // namespace qcm::vui_ui
