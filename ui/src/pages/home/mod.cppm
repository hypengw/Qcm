export module qcm.vui_ui:pages.home;
import :media.browse;
import :pages.home.radio;
import :pages.home.recommendations;
import rstd;
import vui.compose;

namespace cx = vui::compose;

export namespace qcm::vui_ui
{
struct HomePageArgs {
    HomeData         home;
    ActivateMedia    open;
    ActivateMedia    play;
    vui::Size        viewport;
    cx::LazyState    scroll;
    MediaFocusTarget focus;
    RadioCards       radio;
    ActivateRadio    activate_radio;
    bool             show_radio { true };
};

[[vui::compose]]
auto home_page(HomePageArgs args) -> cx::Element;

struct HomeViewport {
    cx::LazyState page;
    cx::LazyState shelves[5];
    BrowseRows    positioned_last_played;
};

struct LiveHomePageArgs {
    HomeData                                home;
    rstd::rc::Rc<const HomeRecommendations> feed;
    ActivateMedia                           open;
    ActivateMedia                           play;
    ActivateHomeCard                        activate;
    OpenHomeRadioMenu                       radio_menu;
    vui::Size                               viewport;
    HomeViewport*                           scrolling;
    MediaFocusTarget                        focus {};
};

[[vui::compose]]
auto live_home_page(LiveHomePageArgs args) -> cx::Element;
} // namespace qcm::vui_ui
