export module qcm.vui_ui:window.startup;
import :icons.brand;
import :icons;
import :l10n.settings;
import :l10n.window;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::cmp::max;
using rstd::cmp::min;

namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
export [[vui::compose]]
auto startup_loading(vui::Size size) -> cx::Element {
    using namespace vui;
    if (size.width <= 0 || size.height <= 0) return {};

    return cx::stack({ .modifier = cx::Modifier {}.size(size) }, [&](cx::StackScope& panel) {
        panel.add(cx::column(
            { .modifier   = panel.align(Alignment::Center, Alignment::Center),
              .gap        = 12,
              .horizontal = Some(Alignment::Center) },
            [&](cx::ColumnScope& rows) {
                if (auto logo = qcm_logo(96)) rows.add(rstd::move(*logo));
                rows.add(mat::circular_progress_indicator(
                    { .extent = Some(Scalar(32)), .label = l10n::window::loading_qcm() }));
            }));
    });
}

export [[vui::compose]]
auto startup_retry(vui::Size size, ref<str> message, cx::OptionalAction<void()> retry,
                   mat::ClickAction open_settings) -> cx::Element {
    using namespace vui;
    if (size.width <= 0 || size.height <= 0) return {};

    constexpr Scalar margin = 16;
    const auto       width  = size.width - 2 * min(margin, size.width / 8);
    const auto       height = max(Scalar(0), size.height - 2 * (margin + 48));
    const auto       theme  = mat::current_theme();
    return cx::stack({ .modifier = cx::Modifier {}.size(size) }, [&](cx::StackScope& panel) {
        if (height > 0) {
            auto body = cx::column(
                { .modifier = cx::Modifier {}.width(width), .gap = 8 }, [&](cx::ColumnScope& rows) {
                    rows.add(mat::text({ .value     = String::make(message),
                                         .role      = mat::TypographyRole::LabelLarge,
                                         .color     = Some(Color(theme.colors.error)),
                                         .modifier  = rows.align(Alignment::Stretch),
                                         .alignment = Some(TextAlignment::Center),
                                         .max_lines = Some(Index(10)),
                                         .overflow  = Some(TextOverflow::Ellipsis),
                                         .wrap      = Some(TextWrap::WordOrCharacter) }));
                    if (retry)
                        rows.add(
                            mat::button({ .label    = l10n::window::retry(),
                                          .on_click = *retry,
                                          .variant  = mat::ButtonVariant::Text,
                                          .modifier = rows.align(Alignment::Center),
                                          .leading  = mat::button_icon_slot(icons::refresh()) }));
                });
            panel.add(
                cx::scroll_view(
                    rstd::move(body),
                    { .motion = { .enabled = true }, .viewport_layout = { .fit_height = true } })
                    .max_height(height)
                    .modifier(panel.align(Alignment::Center, Alignment::Center).width(width)));
        }
        panel.add(cx::stack(
            { .modifier = panel.align(Alignment::Start, Alignment::End).padding(margin),
              .hit_self = false },
            { mat::icon_button({ .label    = l10n::settings::settings(),
                                 .on_click = open_settings,
                                 .tooltip  = mat::label_tooltip(),
                                 .content  = mat::button_icon_slot(icons::settings()) }) }));
    });
}
} // namespace qcm::vui_ui
