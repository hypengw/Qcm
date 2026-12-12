export module qcm.vui_ui:window.title_bar;
import rstd;
import vui.compose;
import vui.host.chrome;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace cx  = vui::compose;
namespace mat = vui::material3;

export namespace qcm::vui_ui
{
auto qcm_content_size(vui::host::WindowCaption& caption, vui::Size surface) -> vui::Size {
    return caption.update(surface, mat::window_title_bar_height);
}

[[vui::compose]]
auto window_frame(vui::host::WindowCaption* caption, vui::Size viewport, cx::Element body,
                  Vec<mat::WindowTitleBarAction> actions = {}) -> cx::Element {
    const auto state = cx::read(caption->value());
    Vec<cx::Element> parts;
    if (state.visible)
        parts.push(mat::window_title_bar(
                       { .title    = "Qcm"_Str,
                         .width    = viewport.width,
                         .controls = caption->controls(state),
                         .actions  = rstd::move(actions) })
                       .key(cx::Key { "caption"_str }));
    parts.push(cx::Stack { rstd::move(body) }
                   .style(vui::NodeStyleBuilder {}
                              .width(viewport.width)
                              .height(viewport.height)
                              .hit_self(false)
                              .build())
                   .key(cx::Key { "client-content"_str }));
    return cx::column(rstd::move(parts));
}
} // namespace qcm::vui_ui
