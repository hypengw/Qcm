export module qcm.vui_ui:components.page_context;
import rstd;
import vui;
import vui.compose;

namespace cx = vui::compose;

export namespace qcm::vui_ui
{
struct PageContext {
    vui::Insets base_margins {};
    vui::Scalar bottom_inset {};

    auto margins(vui::Scalar minimum_bottom = 0) const -> vui::Insets {
        auto result = base_margins;
        result.bottom = rstd::cmp::max(result.bottom, minimum_bottom) + bottom_inset;
        return result;
    }

    auto operator==(const PageContext&) const -> bool = default;
};

inline const cx::CompositionLocal<cx::StableValue<PageContext>> page_context {
    cx::StableValue { PageContext {} }
};
} // namespace qcm::vui_ui
