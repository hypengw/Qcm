export module qcm.vui_ui:components.page_context;
import vui;
import vui.compose;

namespace cx = vui::compose;

export namespace qcm::vui_ui
{
struct PageContext {
    vui::Insets        margins {};
    vui::PaddingValues content_padding;

    auto operator==(const PageContext&) const -> bool = default;
};

inline const cx::CompositionLocal<cx::StableValue<PageContext>> page_context {
    cx::StableValue { PageContext {} }
};
} // namespace qcm::vui_ui
