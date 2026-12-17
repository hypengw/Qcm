export module qcm.vui_ui:window.folder_picker;
#if defined(__linux__) && ! defined(__ANDROID__)
import :backend.store;
import :provider.admin_model;
import lihttpto;
import rstd;
import vui.host;

using namespace rstd::prelude;

namespace qcm::vui_ui
{
export class ProviderFolderPicker {
    vui::host::Window& window_;
    BackendStore&      store_;
    vui::Serial        active_ {};

    static auto folders(const vui::host::FileChooserResult& result) -> Option<Vec<String>> {
        Vec<String> paths;
        if (result.is_err()) {
            if (result.as_ref().unwrap_err() == vui::host::DesktopPortalError::Cancelled)
                return Some(rstd::move(paths));
            return None();
        }
        for (const auto& uri : *result) {
            auto url = lihttpto::Url::parse(uri.as_str());
            if (url.is_err()) return None();
            auto path = url->to_file_path();
            if (path.is_err()) return None();
            auto text = path->as_path().to_str();
            if (! text) return None();
            paths.push(String::make(*text));
        }
        return Some(rstd::move(paths));
    }

public:
    ProviderFolderPicker(vui::host::Window& window, BackendStore& store)
        : window_(window), store_(store) {}

    void observe(slice<vui::host::DesktopEvent> events) {
        if (! active_) return;
        for (const auto& event : events) {
            if (! event.is_Files() || event.as_Files().request != active_) continue;
            store_.complete_provider_folder_request(active_, folders(event.as_Files().result));
            active_ = {};
            break;
        }
    }

    void advance() {
        const auto& request = store_.provider_folder_request();
        if (active_ == request.serial) return;
        if (active_) (void)window_.cancel_desktop_request(active_);
        active_ = {};
        if (! request.serial) return;
        auto opened = window_.request_file_chooser(
            request.serial,
            { .mode     = vui::host::FileChooserMode::Directory,
              .title    = request.title ? request.title->clone() : String {},
              .multiple = true });
        if (opened.is_ok())
            active_ = request.serial;
        else
            store_.complete_provider_folder_request(request.serial, None());
    }
};
} // namespace qcm::vui_ui
#endif
