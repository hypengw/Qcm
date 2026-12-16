export module qcm.vui_ui:media.description;
import :components.page_popup;
import :components.page_scrollbar;
import :l10n.playback;
import rstd;
import vui.material3;

using namespace rstd::prelude;

namespace cx  = vui::compose;
namespace mat = vui::material3;

export namespace qcm::vui_ui
{
using OpenDescription = cx::Action<void(String)>;

[[vui::compose]]
auto description_preview(ref<str> text, mat::ClickAction open) -> cx::Element {
    return mat::list_item({
        .headline = String::make(text),
        .on_click = rstd::move(open),
        .variant  = mat::ListItemVariant::Baseline,
        .content =
            [](const mat::ListItemScope& scope) {
                return mat::text({ .value     = String::make(scope.headline()),
                                   .role      = mat::TypographyRole::BodyMedium,
                                   .color     = Some(vui::Color(scope.color)),
                                   .max_lines = Some(vui::Index(3)),
                                   .overflow  = Some(vui::TextOverflow::Ellipsis) });
            },
    });
}

[[vui::compose]]
auto description_popup(ref<str> text, vui::Size size, mat::ClickAction close) -> cx::Element {
    using namespace vui;
    const auto theme       = mat::current_theme();
    const auto edit        = cx::remember_ref<TextEdit>({ cx::Key { text } }, [&] {
        return TextEdit::create(text, { .single_line = false }).unwrap();
    });
    const auto pane        = page_popup_size(size, 400, size.height);
    const auto body        = page_popup_content(pane);
    const auto scroll_node = cx::node();
    const bool fit         = page_popup_centered(size);
    const auto inset       = rstd::cmp::min(Scalar(24), body.width / 4);
    auto       format      = theme.typography.get(mat::TypographyRole::BodyMedium).format();
    format.wrap            = TextWrap::WordOrCharacter;
    auto field             = cx::basic_text_field(*cx::require(edit.get()),
                                                  { .appearance       = { .format = format,
                                                                          .text   = theme.colors.on_surface,
                                                                          .caret  = { 0, 0, 0, 0 } },
                                                    .semantic_label   = l10n::playback::description(),
                                                    .read_only        = true,
                                                    .propagate_escape = true })
                                 .width(body.width - 2 * inset)
                                 .align_x(Alignment::Center);
    auto content           = cx::column(
        { .modifier = cx::Modifier {}.width(body.width), .hit_self = false },
        { rstd::move(field),
          cx::stack({ .modifier = cx::Modifier {}.height(16), .hit_self = false }, {}) });
    auto scroll =
        cx::scroll_view(rstd::move(content),
                        { .motion = { .enabled = true }, .viewport_layout = { .fit_height = fit } })
            .reference(scroll_node);
    if (fit) scroll = rstd::move(scroll).max_height(body.height);
    auto placement = fit ? cx::Modifier {}.width(body.width) : cx::Modifier {}.size(body);
    return page_popup(
        { .window      = size,
          .pane        = pane,
          .title       = l10n::playback::description(),
          .back_label  = l10n::playback::back(),
          .back        = close,
          .dismiss     = close,
          .content     = page_scrollbar(rstd::move(scroll), scroll_node, rstd::move(placement)),
          .scroll      = Some(cx::NodeRef(scroll_node)),
          .fit_content = fit });
}
} // namespace qcm::vui_ui
