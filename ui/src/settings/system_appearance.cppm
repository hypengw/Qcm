export module qcm.vui_ui:settings.system_appearance;
import :settings.ui_preferences;
import rstd;
#if defined(__linux__) && ! defined(__ANDROID__)
import dbusto;
import vui;
#endif

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::async::AbortOnDropHandle;
using rstd::async::RuntimeHandle;
using rstd::sync::Arc;
using rstd::sync::Mutex;

export namespace qcm::vui_ui
{
class SystemAppearanceWatcher {
public:
    using Wake = Box<rstd::dyn<Fn<void()>>>;

    // The runtime must be live. Wake runs on it and must only enqueue a wake.
    static auto start(RuntimeHandle, Wake) -> SystemAppearanceWatcher;
    template<class F>
    static auto start(RuntimeHandle runtime, F wake) -> SystemAppearanceWatcher {
        return start(rstd::move(runtime), Wake::make(rstd::move(wake)));
    }

    SystemAppearanceWatcher(SystemAppearanceWatcher&&) noexcept;
    SystemAppearanceWatcher(const SystemAppearanceWatcher&) = delete;
    auto operator=(SystemAppearanceWatcher&&) noexcept -> SystemAppearanceWatcher&;
    ~SystemAppearanceWatcher();

    // Call on the UI owner. An empty snapshot selects the application fallbacks.
    auto advance() -> bool;
    auto current() const -> const SystemAppearance& { return current_; }

private:
    struct State;
    Arc<State>                      state_;
    Option<AbortOnDropHandle<void>> task_;
    SystemAppearance                current_;

    SystemAppearanceWatcher(Arc<State>, Option<AbortOnDropHandle<void>>);
};
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
struct SystemAppearanceWatcher::State {
    struct Fields {
        SystemAppearance value;
        bool             pending {}, retired {};
    };

    Wake          wake;
    Mutex<Fields> fields { Fields {} };

    explicit State(Wake wake): wake(rstd::move(wake)) {}

    void publish(SystemAppearance value) const {
        auto f = fields.lock().unwrap();
        if (f->retired || f->value == value) return;
        f->value = value;
        if (! rstd::exchange(f->pending, true)) (*wake)();
    }

    void retire() const { fields.lock().unwrap()->retired = true; }

#if defined(__linux__) && ! defined(__ANDROID__)
    static auto watch(Arc<State>) -> coro<void>;
#endif
};

#if defined(__linux__) && ! defined(__ANDROID__)
namespace
{
constexpr auto bus_name      = "org.freedesktop.DBus"_str;
constexpr auto bus_path      = "/org/freedesktop/DBus"_str;
constexpr auto portal_name   = "org.freedesktop.portal.Desktop"_str;
constexpr auto portal_path   = "/org/freedesktop/portal/desktop"_str;
constexpr auto settings      = "org.freedesktop.portal.Settings"_str;
constexpr auto appearance_ns = "org.freedesktop.appearance"_str;
constexpr auto scheme_key    = "color-scheme"_str;
constexpr auto accent_key    = "accent-color"_str;

constexpr auto owner_match =
    "type='signal',sender='org.freedesktop.DBus',path='/org/freedesktop/DBus',"
    "interface='org.freedesktop.DBus',member='NameOwnerChanged',"
    "arg0='org.freedesktop.portal.Desktop'"_str;
constexpr auto settings_match =
    "type='signal',sender='org.freedesktop.portal.Desktop',path='/org/freedesktop/portal/desktop',"
    "interface='org.freedesktop.portal.Settings',member='SettingChanged',"
    "arg0='org.freedesktop.appearance'"_str;

using PortalSettings = rstd::collections::BTreeMap<String, dbusto::PropertyMap>;

auto bus_call(const dbusto::Connection& connection, ref<str> method, dbusto::Body body)
    -> coro<dbusto::Result<dbusto::Message>> {
    return connection.call(
        dbusto::method_call(bus_name, bus_path, bus_name, method, rstd::move(body)));
}

auto portal_owner(const dbusto::Connection& connection) -> coro<Option<String>> {
    auto reply =
        co_await bus_call(connection, "GetNameOwner"_str, dbusto::pack(String::make(portal_name)));
    if (reply.is_err()) co_return None();
    auto name = dbusto::unpack<String>(reply->body);
    if (name.is_err() || ! name->get<0>().as_str().starts_with(":"_str)) co_return None();
    co_return Some(rstd::move(name->get<0>()));
}

auto decode_accent(const dbusto::Value& value) -> Option<vui::Color> {
    auto rgb = dbusto::Codec<rstd::tuple<double, double, double>>::decode(value);
    if (rgb.is_err()) return None();
    const auto r = rgb->get<0>(), g = rgb->get<1>(), b = rgb->get<2>();
    auto       valid = [](double channel) {
        return channel >= 0 && channel <= 1;
    };
    if (! valid(r) || ! valid(g) || ! valid(b)) return None();
    auto color = vui::Color::from_srgba(float(r), float(g), float(b));
    if (color.is_err()) return None();
    return Some(rstd::move(color).unwrap());
}

auto decode_appearance(const dbusto::Body& body) -> SystemAppearance {
    auto namespaces = dbusto::unpack<PortalSettings>(body);
    if (namespaces.is_err()) return {};
    const auto appearance = namespaces->get<0>().get(appearance_ns);
    if (! appearance) return {};

    SystemAppearance value;
    if (const auto scheme = (*appearance)->get(scheme_key); scheme && (*scheme)->is_UInt32()) {
        const auto mode = (*scheme)->as_UInt32().value;
        if (mode == u32(1) || mode == u32(2)) value.dark = Some(mode == u32(1));
    }
    if (const auto accent = (*appearance)->get(accent_key))
        value.accent_color = decode_accent(**accent);
    return value;
}

auto read_appearance(const dbusto::Connection& connection, const Option<String>& owner)
    -> coro<SystemAppearance> {
    if (! owner) co_return SystemAppearance {};
    Vec<String> namespaces;
    namespaces.push(String::make(appearance_ns));
    auto reply =
        co_await connection.call(dbusto::method_call(owner->as_str(),
                                                     portal_path,
                                                     settings,
                                                     "ReadAll"_str,
                                                     dbusto::pack(rstd::move(namespaces))));
    co_return reply.is_ok() ? decode_appearance(reply->body) : SystemAppearance {};
}

auto owner_changed(const dbusto::Message& message) -> bool {
    if (message.sender != bus_name || message.path != bus_path || message.interface != bus_name ||
        message.member != "NameOwnerChanged"_str)
        return false;
    auto args = dbusto::unpack<String, String, String>(message.body);
    return args.is_ok() && args->get<0>() == portal_name;
}

auto appearance_changed(const dbusto::Message& message, ref<str> owner) -> bool {
    if (message.sender != owner || message.path != portal_path || message.interface != settings ||
        message.member != "SettingChanged"_str)
        return false;
    auto args = dbusto::unpack<String, String, dbusto::Value>(message.body);
    return args.is_ok() && args->get<0>() == appearance_ns &&
           (args->get<1>() == scheme_key || args->get<1>() == accent_key);
}
} // namespace

auto SystemAppearanceWatcher::State::watch(Arc<State> state) -> coro<void> {
    auto address = rstd::env::var("DBUS_SESSION_BUS_ADDRESS"_str);
    if (address.is_err() || address->is_empty()) co_return;
    const auto timeout = rstd::time::Duration::from_secs(u64(2));
    auto opened = co_await dbusto::connect(address->as_str(),
                                           { .setup_timeout = timeout, .call_timeout = timeout });
    if (opened.is_err()) co_return;

    auto connection = rstd::move(opened->connection);
    auto driver     = AbortOnDropHandle(rstd::async::spawn(rstd::move(opened->driver).run()));
    if ((co_await connection.add_match(owner_match)).is_ok() &&
        (co_await connection.add_match(settings_match)).is_ok()) {
        auto owner = co_await portal_owner(connection);
        if (! owner) {
            (void)co_await bus_call(connection,
                                    "StartServiceByName"_str,
                                    dbusto::pack(String::make(portal_name), u32(0)));
            owner = co_await portal_owner(connection);
        }
        state->publish(co_await read_appearance(connection, owner));
        for (;;) {
            auto message = co_await connection.next();
            if (message.is_err()) break;
            if (message->type != dbusto::MessageType::Signal) continue;
            if (owner_changed(*message)) {
                auto next = co_await portal_owner(connection);
                if (owner == next) continue;
                owner = rstd::move(next);
            } else if (! owner || ! appearance_changed(*message, owner->as_str())) {
                continue;
            }
            // Reread instead of replaying signals queued before the last snapshot.
            state->publish(co_await read_appearance(connection, owner));
        }
    }
    state->publish({});
    (void)co_await connection.close();
    (void)co_await rstd::move(driver);
}
#endif

SystemAppearanceWatcher::SystemAppearanceWatcher(Arc<State>                      state,
                                                 Option<AbortOnDropHandle<void>> task)
    : state_(rstd::move(state)), task_(rstd::move(task)) {}

SystemAppearanceWatcher::SystemAppearanceWatcher(SystemAppearanceWatcher&&) noexcept = default;

auto SystemAppearanceWatcher::operator=(SystemAppearanceWatcher&& other) noexcept
    -> SystemAppearanceWatcher& {
    if (this != &other) {
        if (state_) state_->retire();
        task_    = rstd::move(other.task_);
        state_   = rstd::move(other.state_);
        current_ = other.current_;
    }
    return *this;
}

SystemAppearanceWatcher::~SystemAppearanceWatcher() {
    if (state_) state_->retire();
}

auto SystemAppearanceWatcher::start(RuntimeHandle runtime, Wake wake) -> SystemAppearanceWatcher {
#if defined(__linux__) && ! defined(__ANDROID__)
    auto state = Arc<State>::make(rstd::move(wake));
    auto task  = AbortOnDropHandle(runtime.spawn_with([state = state.clone()]() mutable {
        return State::watch(rstd::move(state));
    }));
    return SystemAppearanceWatcher(rstd::move(state), Some(rstd::move(task)));
#else
    (void)runtime;
    (void)wake;
    return SystemAppearanceWatcher({}, None());
#endif
}

auto SystemAppearanceWatcher::advance() -> bool {
    if (! state_) return false;
    auto f = state_->fields.lock().unwrap();
    if (! rstd::exchange(f->pending, false) || current_ == f->value) return false;
    current_ = f->value;
    return true;
}
} // namespace qcm::vui_ui
