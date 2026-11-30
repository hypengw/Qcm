export module qcm.vui_ui:pages.home;
import :media.browse;
import :pages.home.radio;
import :pages.home.recommendations;
import vui.compose;

namespace cx = vui::compose;

export namespace qcm::vui_ui
{
[[vui::compose]]
auto home_page(HomeData home, ActivateMedia open, ActivateMedia play, vui::Size viewport,
               cx::LazyState scroll, MediaFocusTarget focus, RadioCards radio,
               ActivateRadio activate_radio, bool show_radio = true)
    -> cx::Element;

struct HomeViewport {
    cx::LazyState page;
    cx::LazyState shelves[5];
    BrowseRows    positioned_last_played;
};

[[vui::compose]]
auto live_home_page(HomeData home, const HomeRecommendations& feed, ActivateMedia open,
                    ActivateMedia play, ActivateHomeCard activate, OpenHomeRadioMenu radio_menu,
                    vui::Size viewport, HomeViewport* scrolling,
                    MediaFocusTarget focus = {}) -> cx::Element;
} // namespace qcm::vui_ui
