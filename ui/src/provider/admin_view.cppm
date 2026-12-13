export module qcm.vui_ui:provider.admin_view;
import :provider.admin_model;
import :provider.status;
import :settings.panel;
import rstd;
import vui.compose;

using namespace rstd::prelude;
using rstd::rc::Rc;
namespace cx = vui::compose;

export namespace qcm::vui_ui
{
[[vui::compose]]
auto provider_admin_page(Rc<const ProviderAdminSnapshot> snapshot, ProviderStatusSnapshot providers,
                         cx::Action<void(ProviderAdminCommand)> dispatch) -> SettingsPanelPage;

[[vui::compose]]
auto provider_welcome_page(Rc<const ProviderAdminSnapshot> snapshot, vui::Size viewport,
                           cx::Action<void(ProviderAdminCommand)> dispatch,
                           cx::Action<void()>                       open_settings) -> cx::Element;

} // namespace qcm::vui_ui
