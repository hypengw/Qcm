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
namespace
{
using namespace vui;

} // namespace

export [[vui::compose]]
auto startup_loading(vui::Size size) -> cx::Element {
    if (size.width <= 0 || size.height <= 0) return {};

    Vec<cx::Element> rows;
    if (auto logo = qcm_logo(96)) rows.push(rstd::move(*logo));
    rows.push(
        cx::Stack { mat::circular_progress_indicator(
                        { .extent = Some(Scalar(32)), .label = l10n::window::loading_qcm() }) }
            .style(NodeStyleBuilder {}.horizontal(Alignment::Center).build()));
    return cx::Stack { cx::column(rstd::move(rows))
                           .style(NodeStyleBuilder {}
                                      .gap(12)
                                      .horizontal(Alignment::Center)
                                      .vertical(Alignment::Center)
                                      .build()) }
        .style(NodeStyleBuilder {}.width(size.width).height(size.height).build());
}

export [[vui::compose]]
auto startup_retry(vui::Size size, ref<str> message, const Option<mat::ClickAction>& retry,
                   mat::ClickAction open_settings) -> cx::Element {
    if (size.width <= 0 || size.height <= 0) return {};

    constexpr Scalar margin = 16;
    const auto       width  = size.width - 2 * min(margin, size.width / 8);
    const auto       height = max(Scalar(0), size.height - 2 * (margin + 48));
    const auto       theme  = mat::current_theme();
    Vec<cx::Element> layers;
    if (height > 0) {
        auto format      = theme.typography.get(mat::TypographyRole::LabelLarge).format();
        format.alignment = TextAlignment::Center;
        format.wrap      = TextWrap::WordOrCharacter;
        format.max_lines = 10;
        format.overflow  = TextOverflow::Ellipsis;
        auto rows        = cx::elements({ cx::with_semantics(
            cx::text(message)
                .format(format)
                .color(theme.colors.error)
                .style(NodeStyleBuilder {}
                           .horizontal(Alignment::Stretch)
                           .hit_test_visible(false)
                           .build()),
            { .role = SemanticsRole::Text, .label = String::make(message) }) });
        if (retry)
            rows.push(mat::button({ .label = l10n::window::retry(),
                                    .on_click = *retry,
                                    .variant = mat::ButtonVariant::Text,
                                    .leading = mat::button_icon_slot(icons::refresh()) })
                          .align_x(Alignment::Center));
        layers.push(
            cx::scroll_view(
                cx::column(rstd::move(rows)).style(NodeStyleBuilder {}.width(width).gap(8).build()),
                { .motion = { .enabled = true }, .viewport_layout = { .fit_height = true } })
                .style(NodeStyleBuilder {}
                           .width(width)
                           .max_height(height)
                           .horizontal(Alignment::Center)
                           .vertical(Alignment::Center)
                           .build()));
    }

    const auto settings_label = l10n::settings::settings();
    auto settings = mat::tooltip_box({
        .anchor = mat::icon_button({ .label = settings_label.clone(),
                                     .on_click = open_settings,
                                     .content = mat::button_icon_slot(icons::settings()) }),
        .content = [label = settings_label.clone()] { return mat::plain_tooltip({ .label = label.clone() }); },
    });
    layers.push(cx::Stack { rstd::move(settings) }.style(NodeStyleBuilder {}
                                                             .horizontal(Alignment::Start)
                                                             .vertical(Alignment::End)
                                                             .padding(margin)
                                                             .hit_self(false)
                                                             .build()));
    return cx::stack(rstd::move(layers))
        .style(NodeStyleBuilder {}.width(size.width).height(size.height).build());
}
} // namespace qcm::vui_ui
