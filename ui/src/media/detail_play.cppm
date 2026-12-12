export module qcm.vui_ui:media.detail_play;
import :components.page_context;
import :icons;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;
namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
namespace
{
auto show_detail_play(const cx::LazyLayoutInfo& layout) -> bool {
    if (! layout.can_scroll_forward) return ! layout.can_scroll_backward;
    if (layout.item_count)
        for (const auto& item : layout.visible_items())
            if (item.index == layout.item_count - 1) {
                const auto remaining = item.bounds.y + item.bounds.height +
                                       layout.after_content_padding - layout.viewport_size.height;
                return remaining >= 4;
            }
    return true;
}

[[vui::compose]]
void observe_detail_play_visibility(cx::LazyState scroll, cx::State<bool> visible) {
    using namespace vui;
    const auto layout = cx::require(scroll.layout_info_value(), cx::state_error);
    cx::effect({ scroll },
               [layout,
                visible](cx::CommittedContext& context) -> cx::ComposeResult<cx::EffectLease> {
                   auto binding = context.session().state_bindings().watch(
                       layout,
                       [visible, previous = None<bool>()](StateUpdateContext&, const cx::LazyLayoutInfo& info)
                           mutable -> Result<empty, UiError> {
                           const bool next = show_detail_play(info);
                           if (previous == Some(bool(next))) return Ok(empty {});
                           if (visible.set(next).is_err()) return Err(UiError::InvalidValue);
                           previous = Some(bool(next));
                           return Ok(empty {});
                       });
                   if (binding.is_err()) {
                       const auto error = binding.unwrap_err();
                       auto failure = cx::ComposeError(cx::ComposeStage::Effect, error.ui);
                       failure.state = error.state;
                       return Err(rstd::move(failure));
                   }
                   return Ok(cx::EffectLease([binding = binding.unwrap()]() mutable {
                       binding.disconnect();
                   }));
               });
}
} // namespace

export [[vui::compose]]
auto detail_play_button(ref<str> label, mat::ClickAction play, cx::LazyState scroll)
    -> cx::Element {
    using namespace vui;

    const auto visible = cx::state(show_detail_play(scroll.layout_info()));
    observe_detail_play_visibility(scroll, visible);

    const auto page = cx::read(page_context).value;
    return cx::Stack { mat::animate_floating_action_button({
                           .visible = visible.get(),
                           .button  = mat::floating_action_button({
                               .label    = String::make(label),
                               .on_click = rstd::move(play),
                               .content  = mat::button_icon_slot(icons::play_arrow()),
                           }),
                           .options = { .hidden_scale  = .5,
                                        .hidden_offset = { 16, 16 },
                                        .duration_ns   = Some(Serial(200'000'000)) },
                       }) }
        .align_x(Alignment::End)
        .align_y(Alignment::End)
        .modifier(cx::Modifier {}
                      .padding(page.content_padding)
                      .padding(Insets { .right  = 16 + page.margins.right,
                                        .bottom = 16 + page.margins.bottom }))
        .hit_self(false)
        .key(cx::Key { "detail-play"_str });
}
} // namespace qcm::vui_ui
