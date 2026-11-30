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
    return mat::list_item(
        { .headline         = String::make(text),
          .headline_content = Some(
              mat::ListItemSlot { [label = String::make(text)](const mat::ListItemScope& scope) {
                  const auto theme = cx::require(mat::current_theme());
                  auto format      = theme.typography.get(mat::TypographyRole::BodyMedium).format();
                  format.max_lines = 3;
                  format.overflow  = vui::TextOverflow::Ellipsis;
                  return cx::text(label.as_str()).format(format).color(scope.color);
              } }) },
        open,
        { .variant = mat::ListItemVariant::Baseline });
}

[[vui::compose]]
auto description_popup(ref<str> text, vui::Size size, mat::ClickAction close) -> cx::Element {
    using namespace vui;
    const auto theme       = cx::require(mat::current_theme());
    const auto edit        = cx::remember<TextEdit>({ cx::Key { text } }, [&] {
        return TextEdit::create(text, { .single_line = false }).unwrap();
    });
    const auto pane        = page_popup_size(size, 400, size.height);
    const auto body        = page_popup_content(pane);
    const auto scroll_node = cx::node();
    const bool fit         = page_popup_corner_radius(size) > 0;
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
                                 .style(NodeStyleBuilder {}
                                            .width(body.width - 2 * inset)
                                            .horizontal(Alignment::Center)
                                            .build());
    auto viewport          = NodeStyleBuilder {}.width(body.width);
    if (fit)
        viewport.max_height(body.height);
    else
        viewport.height(body.height);
    auto scroll =
        cx::scroll_view(
            cx::Column { rstd::move(field),
                         cx::native(LayoutKind::Leaf)
                             .style(NodeStyleBuilder {}.height(16).hit_self(false).build()) }
                .style(NodeStyleBuilder {}.width(body.width).hit_self(false).build()),
            { .motion = { .enabled = true }, .viewport_layout = { .fit_height = fit } })
            .style(viewport.build())
            .reference(scroll_node);
    return page_popup(size,
                      pane,
                      l10n::playback::description(),
                      l10n::playback::back(),
                      close,
                      close,
                      page_scrollbar(rstd::move(scroll), scroll_node),
                      {},
                      scroll_node,
                      fit);
}
} // namespace qcm::vui_ui
