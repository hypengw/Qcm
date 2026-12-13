export module qcm.vui_ui:window.view;
import :settings;
import rstd;

using namespace rstd::prelude;

export namespace qcm::vui_ui
{
auto run_backend_ui(Option<u16> requested_port, Option<String> cache_root, String activation_token,
                    bool diagnostics, Option<u16> debug_port, SettingsOpenOptions settings = {})
    -> int;
} // namespace qcm::vui_ui
