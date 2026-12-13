export module qcm.vui_ui:pages.library.page;
import :media.actions;
import :media.browse;
import :pages.library;
import :pages.library.display;
import :pages.library.page_state;
import rstd;
import vui.material3;

using namespace rstd::prelude;

namespace cx  = vui::compose;
namespace mat = vui::material3;

export namespace qcm::vui_ui
{
struct [[pmacro::derive("rstd::Clone")]] LiveLibraryPageArgs {
    LiveLibraryPage                   page;
    cx::LazyState                     scroll;
    ActivateMedia                     activate;
    cx::Action<void(LibraryCategory)> select;
    cx::Action<void(LibraryOrder)>    set_order;
    mat::ClickAction                  open_filter;
    ChangeLibraryDisplay              change_display;
    cx::Action<void(bool)>            play;
    bool                              has_scope;
    Option<bool>                      bulk_shuffle;
    RetryAlbumAppend                  retry;
    vui::Size                         size;
    bool                              compact;
    MediaActionsHandle                actions {};
    cx::OptionalAction<void(String)>  play_album {};
    cx::OptionalAction<void()>        create_mix {};
    cx::OptionalAction<void()>        link_mix {};
    MediaFocusTarget                  focus {};
};

[[vui::compose]]
auto live_library_page(LiveLibraryPageArgs args) -> cx::Element;
} // namespace qcm::vui_ui
