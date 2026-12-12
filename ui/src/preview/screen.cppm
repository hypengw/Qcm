export module qcm.vui_ui:preview.screen;
import :pages.library;
import :preview;
import :preview.connection;
import :preview.engagement_preview;
import vui;
import vui.compose;
import vui.host.chrome;

export namespace qcm::vui_ui
{
struct PreviewScreenArgs {
    vui::host::WindowCaption*    title_bar;
    vui::state::Value<vui::Size> viewport;
    AlbumAppendControls          append;
    preview::LibraryData         library;
    preview::MediaWriterHandle   writer;
    preview::EngagementHandle    engagement;
    preview::ConnectionHandle    connection;
};

[[vui::compose]]
auto screen(PreviewScreenArgs args) -> vui::compose::Element;
} // namespace qcm::vui_ui
