export module qcm.vui_ui:window.daemon_bus;
import rstd;
#if defined(__linux__) && ! defined(__ANDROID__)
import dbusto;
#endif

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::async::coro;

namespace qcm::vui_ui
{
#if defined(__linux__) && ! defined(__ANDROID__)
namespace
{
using rstd::async::AbortOnDropHandle;
using rstd::time::Duration;

constexpr auto daemon_name = "io.github.hypengw.Qcm.Daemon"_str;
constexpr auto daemon_path = "/io/github/hypengw/Qcm/Daemon"_str;
constexpr auto bus_name    = "org.freedesktop.DBus"_str;
constexpr auto bus_path    = "/org/freedesktop/DBus"_str;

struct SessionBus {
    dbusto::Connection                       connection;
    AbortOnDropHandle<dbusto::Result<empty>> driver;
};

auto open_session_bus(Duration call_timeout) -> coro<Result<SessionBus, String>> {
    const auto address = rstd::env::var("DBUS_SESSION_BUS_ADDRESS"_str);
    if (address.is_err() || address->is_empty())
        co_return Err("DBUS_SESSION_BUS_ADDRESS is unavailable; pass --port explicitly"_Str);

    auto opened = co_await dbusto::connect(
        address->as_str(),
        { .setup_timeout = Duration::from_secs(u64(2)), .call_timeout = call_timeout });
    if (opened.is_err())
        co_return Err(
            rstd::format("Could not connect to the session bus: {}", opened.unwrap_err()));

    auto driver = AbortOnDropHandle(rstd::async::spawn(rstd::move(opened->driver).run()));
    co_return Ok(SessionBus { rstd::move(opened->connection), rstd::move(driver) });
}

auto get_daemon_owner(const dbusto::Connection& connection) -> coro<Result<String, String>> {
    auto reply = co_await connection.call(dbusto::method_call(
        bus_name, bus_path, bus_name, "GetNameOwner"_str, dbusto::pack(String::make(daemon_name))));
    if (reply.is_err())
        co_return Err(
            rstd::format("Could not resolve the running Qcm daemon: {}", reply.unwrap_err()));

    auto owner = dbusto::unpack<String>(reply->body);
    if (reply->sender.as_str() != bus_name || owner.is_err() ||
        ! owner->get<0>().as_str().starts_with(":"_str) ||
        ! dbusto::valid_bus_name(owner->get<0>().as_str()))
        co_return Err("Session bus did not return a unique owner for the Qcm daemon"_Str);
    co_return Ok(rstd::move(owner->get<0>()));
}

template<class T>
auto call_daemon(const dbusto::Connection& connection, ref<str> owner, ref<str> member)
    -> coro<Result<T, String>> {
    // A unique destination cannot activate or follow a replacement of the daemon.
    auto reply =
        co_await connection.call(dbusto::method_call(owner, daemon_path, daemon_name, member));
    if (reply.is_err())
        co_return Err(rstd::format("Qcm daemon {} failed: {}", member, reply.unwrap_err()));

    auto value = dbusto::unpack<T>(reply->body);
    if (reply->sender.as_str() != owner || value.is_err())
        co_return Err(rstd::format("Invalid Qcm daemon {} reply", member));
    co_return Ok(rstd::move(value->template get<0>()));
}

auto get_daemon_port(const dbusto::Connection& connection, ref<str> owner)
    -> coro<Result<u16, String>> {
    return call_daemon<u16>(connection, owner, "GetPort"_str);
}

auto wait_for_daemon_port(const dbusto::Connection& connection) -> coro<Result<u16, String>> {
    auto owner = co_await get_daemon_owner(connection);
    if (owner.is_err()) co_return Err(rstd::move(owner).unwrap_err());
    for (;;) {
        auto port = co_await get_daemon_port(connection, owner->as_str());
        if (port.is_err() || *port != u16()) co_return port;
        co_await rstd::async::sleep(Duration::from_millis(u64(100)));
    }
}
} // namespace
#endif

export auto discover_daemon_port() -> coro<Result<u16, String>> {
#if defined(__linux__) && ! defined(__ANDROID__)
    const auto discovery_timeout = Duration::from_secs(u64(5));
    auto       bus               = co_await open_session_bus(discovery_timeout);
    if (bus.is_err()) co_return Err(rstd::move(bus).unwrap_err());

    auto port = co_await rstd::async::timeout(
        rstd::async::into_future(wait_for_daemon_port(bus->connection)), discovery_timeout);
    if (port.is_err()) co_return Err("Qcm daemon port discovery timed out"_Str);
    co_return rstd::move(port).unwrap();
#else
    co_return Err("qcm-ui-vui requires --port on this platform; start qcm instead"_Str);
#endif
}

export auto read_daemon_version(u16 port) -> coro<String> {
#if defined(__linux__) && ! defined(__ANDROID__)
    if (port == u16()) co_return String {};
    auto bus = co_await open_session_bus(Duration::from_secs(u64(2)));
    if (bus.is_err()) co_return String {};
    auto owner = co_await get_daemon_owner(bus->connection);
    if (owner.is_err()) co_return String {};
    auto resolved = co_await get_daemon_port(bus->connection, owner->as_str());
    if (resolved.is_err() || *resolved != port) co_return String {};
    auto version = co_await call_daemon<String>(bus->connection, owner->as_str(), "GetVersion"_str);
    co_return rstd::move(version).unwrap_or(String {});
#else
    (void)port;
    co_return String {};
#endif
}
} // namespace qcm::vui_ui
