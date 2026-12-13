module;
#include <rstd/macro.hpp>

export module qcm.vui_ui:debug.server;
import rstd;
import rstd.json;
import :debug.framing;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::async::AbortOnDropHandle;
using rstd::async::JoinHandle;
using rstd::async::RuntimeHandle;
using rstd::sync::Arc;

namespace qcm::vui_ui::debug
{
namespace async   = rstd::async;
namespace io      = rstd::io;
namespace json    = rstd::json;
namespace net     = rstd::net;
namespace oneshot = rstd::async::oneshot;

export enum class MemoryOperation { Pools, PoolDetails, Purge };
export using MemorySource = Box<rstd::dyn<rstd::Fn<json::Value(MemoryOperation)>>>;

export class DebugServer {
    u16                      port_;
    Option<JoinHandle<void>> task_;
    oneshot::Sender<empty>   shutdown_;

    DebugServer(u16 port, JoinHandle<void> task, oneshot::Sender<empty> shutdown)
        : port_(port), task_(Some(rstd::move(task))), shutdown_(rstd::move(shutdown)) {}

    friend auto start_debug_server(const RuntimeHandle&, u16, MemorySource)
        -> io::Result<DebugServer>;

public:
    DebugServer(DebugServer&&) noexcept                    = default;
    auto operator=(DebugServer&&) noexcept -> DebugServer& = default;

    auto port() const -> u16 { return port_; }
    auto stop() -> coro<void>;
};

namespace
{
constexpr auto request_timeout = rstd::time::Duration::from_secs(u64(5));
constexpr auto version         = u64(1);
using Clients                  = rstd::array<Option<AbortOnDropHandle<void>>, 4>;

auto error_response(ref<str> code, ref<str> message) -> json::Value {
    json::Map error;
    error.insert(String::make("code"_str), json::Value::String(String::make(code)));
    error.insert(String::make("message"_str), json::Value::String(String::make(message)));
    return json::Value::Object(rstd::move(error));
}

auto memory_operation(const json::Value& method) -> Option<MemoryOperation> {
    if (method == "memory.pools"_str) return Some(MemoryOperation::Pools);
    if (method == "memory.pool_details"_str) return Some(MemoryOperation::PoolDetails);
    if (method == "memory.purge"_str) return Some(MemoryOperation::Purge);
    return None();
}

auto respond(Frame request, const MemorySource& memory) -> Frame {
    const auto& header   = request.header;
    const auto& id       = header["id"_str];
    const bool  valid_id = id.is_string() || id.is_i64() || id.is_u64();
    json::Map   fields;
    fields.insert(String::make("version"_str),
                  json::Value::Number(json::Number::from_u64(version)));
    fields.insert(String::make("id"_str), valid_id ? id.clone() : json::Value::Null());

    const auto& method    = header["method"_str];
    const auto  params    = header.get("params"_str);
    const auto  operation = memory_operation(method);
    Bytes       body;
    if (header["version"_str] != version) {
        fields.insert(String::make("error"_str),
                      error_response("unsupported_version"_str, "Expected version 1"_str));
    } else if (! valid_id || ! method.is_string()) {
        fields.insert(String::make("error"_str),
                      error_response("invalid_request"_str, "Expected an ID and a method"_str));
    } else if (! operation) {
        fields.insert(String::make("error"_str),
                      error_response("unknown_method"_str, "Unknown debug method"_str));
    } else if (! request.body.is_empty()) {
        fields.insert(
            String::make("error"_str),
            error_response("unexpected_body"_str, "Memory methods take no request body"_str));
    } else if (params && (! (*params)->is_object() || ! (*params)->as_Object().value.is_empty())) {
        fields.insert(
            String::make("error"_str),
            error_response("invalid_params"_str, "Memory methods take no parameters"_str));
    } else if (*operation == MemoryOperation::PoolDetails) {
        auto payload = json::to_string((*memory)(*operation));
        body         = Bytes::from_vec(rstd::move(payload).into_bytes());
        json::Map result;
        result.insert("encoding"_Str, json::Value::String("json"_Str));
        fields.insert("result"_Str, json::Value::Object(rstd::move(result)));
    } else {
        fields.insert("result"_Str, (*memory)(*operation));
    }
    return Frame { json::Value::Object(rstd::move(fields)), rstd::move(body) };
}

auto serve_client(net::TcpStream socket, Arc<MemorySource> memory) -> coro<void> {
    FrameReader reader;
    while (true) {
        auto read =
            co_await async::timeout(async::into_future(reader.read(socket)), request_timeout);
        if (read.is_err() || read->is_err() || (**read).is_none()) break;
        auto response = respond(rstd::move(**read).unwrap(), *memory);
        auto sent     = co_await async::timeout(
            async::into_future(write_frame(socket, rstd::move(response))), request_timeout);
        if (sent.is_err() || sent->is_err()) break;
        co_await async::yield_now();
    }
    (void)co_await rstd::move(socket).close();
}

auto accept_clients(net::TcpListener& listener, const Arc<MemorySource>& memory, Clients& clients)
    -> coro<io::Result<empty>> {
    while (true) {
        auto accepted = co_await listener.accept();
        if (accepted.is_err()) co_return Err(rstd::move(accepted).unwrap_err());

        auto socket = rstd::move(accepted->template get<0>());
        for (auto& client : clients) {
            if (client && client->is_finished()) client = None();
            if (! client) {
                client = Some(AbortOnDropHandle(
                    async::spawn(serve_client(rstd::move(socket), memory.clone()))));
                break;
            }
        }
        // Yield even if the accept queue stays full.
        co_await async::yield_now();
    }
}

auto serve(net::TcpListener listener, Arc<MemorySource> memory, oneshot::Receiver<empty> stop)
    -> coro<void> {
    Clients clients {};
    auto    stopped = co_await async::select(
        rstd::move(stop), async::into_future(accept_clients(listener, memory, clients)));
    if (stopped.is_right()) {
        auto result = rstd::move(stopped).unwrap_right();
        if (result.is_err()) rstd::io::eprintln("Qcm debug listener: {}", result.unwrap_err());
    }
    for (auto& client : clients) {
        if (client) client->abort();
    }
    (void)co_await rstd::move(listener).close();
    for (auto& client : clients) {
        if (client) (void)co_await client.take().unwrap();
    }
}
} // namespace

auto DebugServer::stop() -> coro<void> {
    shutdown_.close();
    if (task_) (void)co_await task_.take().unwrap();
}

export auto start_debug_server(const RuntimeHandle& runtime, u16 requested_port,
                               MemorySource memory) -> io::Result<DebugServer> {
    auto listener =
        rstd_try(net::TcpListener::bind(net::SocketAddr::ipv4_loopback(requested_port)));
    const auto port = rstd_try(listener.local_addr()).port();
    auto       stop = oneshot::channel<empty>();
    auto       task = runtime.spawn_with([listener = rstd::move(listener),
                                          memory   = Arc<MemorySource>::make(rstd::move(memory)),
                                          stop     = rstd::move(stop.template get<1>())]() mutable {
        return serve(rstd::move(listener), rstd::move(memory), rstd::move(stop));
    });
    return Ok(DebugServer(port, rstd::move(task), rstd::move(stop.template get<0>())));
}
} // namespace qcm::vui_ui::debug
