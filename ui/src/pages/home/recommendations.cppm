export module qcm.vui_ui:pages.home.recommendations;
import :media.browse;
import :memory;
import rstd;
import vui;

using namespace rstd::prelude;
using rstd::rc::Rc;
namespace cx = vui::compose;

export namespace qcm::vui_ui
{
enum class HomeCardAction
{
    None,
    Open,
    Play,
    Radio
};
enum class HomeRadioReason
{
    Initial,
    Reconfigure,
    Restart
};

struct HomeCard {
    SmallStr         key, title, detail, badge;
    Option<MediaKey> target, cover;
    i64              radio_id {};
    HomeCardAction   primary {}, play {};
    bool             radio_style {}, dynamic_cover {};
    BrowseCounts     counts {};
};

struct HomeRadioOption {
    SmallStr value, name, description;
};

struct HomeRadioField {
    SmallStr                     key, name, description, value;
    StoreVector<HomeRadioOption> options { store_allocator() };
};

struct HomeRadio {
    i64                 id {};
    SmallStr                    name, description, restart_label;
    StoreVector<HomeRadioField> fields { store_allocator() };
    bool                can_restart {};
};

struct HomeRadioValue {
    SmallStr key, value;
};

using HomeRadioValueList = StoreVector<HomeRadioValue>;
using HomeRadioValues = Rc<const HomeRadioValueList>;

struct HomeRadioState {
    Rc<const HomeRadio> definition;
    HomeRadioValues     values;
    Option<MediaKey>    cover;
    Option<SmallStr>    description;
    bool                loading {}, busy {}, active {}, exhausted {}, listed {};

    HomeRadioState() = default;
    HomeRadioState(const HomeRadioState& other)
        : definition(other.definition),
          values(other.values),
          cover(other.cover ? Some(MediaKey(*other.cover)) : None<MediaKey>()),
          description(other.description.clone()),
          loading(other.loading),
          busy(other.busy),
          active(other.active),
          exhausted(other.exhausted),
          listed(other.listed) {}
    HomeRadioState(HomeRadioState&&)                    = default;
    auto operator=(HomeRadioState&&) -> HomeRadioState& = default;
};

using HomeRadioStateList = StoreVector<HomeRadioState>;
using HomeCardList       = StoreVector<HomeCard>;
using HomeRadios         = Rc<const HomeRadioStateList>;
using HomeCards          = Rc<const HomeCardList>;

enum class HomeRadioError
{
    None,
    InvalidResponse,
    StartFailed
};

struct HomeRecommendations {
    HomeCards        for_you;
    HomeRadios       radios;
    BrowseRows       recommended;
    Rc<const SmallStr> error;
    bool             loading {}, provider_available {};
    HomeRadioError   radio_error {};
};

struct HomeCardActivation {
    HomeCardAction   action {};
    Option<MediaKey> target;
    i64              radio_id {};
};

using ActivateHomeCard   = cx::Action<void(HomeCardActivation)>;
using OpenHomeRadioMenu  = cx::Action<void(i64, cx::NodeRef, cx::FocusRequester)>;
using ConfigureHomeRadio = cx::Action<void(i64, String, String)>;
using RestartHomeRadio   = cx::Action<void(i64)>;
} // namespace qcm::vui_ui
