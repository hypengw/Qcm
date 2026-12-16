module;
#include <rstd/macro.hpp>
module qcm.backend;
import :api.http;
import :api.file_lease_http;
import :api.playback_http;
import :api.resource_http;
import :api.websocket;
import :event;
import :server;
import :error_response;
import :memory;
import :service;
import :session;
import liserveto;
import liproto;
import qcm.protocol.wire;
import rstd.log;
using alloc::rc::Rc;
using rstd::async::coro;
using rstd::sync::Arc;
using rstd::sync::Mutex;
using namespace rstd::prelude;
using namespace rstd::literals;

namespace qcm::backend
{
auto qcm_http_response(HttpResponseResult result) -> liserveto::ResponseResult {
    if (result.is_err()) return Ok(http_error_response(result.as_ref().unwrap_err()));
    return Ok(rstd::move(*result));
}

auto qcm_http_endpoint(const Rc<QcmService>& service, HttpAction action) -> liserveto::Endpoint {
    return qcm_http_endpoint([service = service.clone(), action](liserveto::Request request) {
        return action(service.clone(), rstd::move(request));
    });
}

auto parameter_text(const liserveto::Request& request, ref<str> name) -> ProcessResult<ref<str>> {
    auto bytes = request.parameter(name);
    if (! bytes) return Err(ProcessError::NotFound());
    auto value = rstd::str_::from_utf8(*bytes);
    if (value.is_err()) return Err(ProcessError::NotFound());
    return Ok(*value);
}

auto parameter_id(const liserveto::Request& request, ref<str> name) -> ProcessResult<i64> {
    auto text = rstd_try(parameter_text(request, name));
    if (text.is_empty() || ! rstd::ascii::is_digit(text.as_bytes()[usize()]))
        return Err(ProcessError::NotFound());
    auto value = rstd::from_str<i64>(text);
    if (value.is_err()) return Err(ProcessError::NotFound());
    return Ok(*value);
}

static auto process_http_message(Rc<QcmService> service, QcmMessage request,
                                 Arc<ProtocolSession> protocol) -> coro<ProcessResult<QcmMessage>> {
    using Reply  = ProcessResult<QcmMessage>;
    using Sender = rstd::async::oneshot::Sender<Reply>;
    auto channel = rstd::async::oneshot::channel<Reply>();
    auto sink =
        ResponseSink::make([sender = Box<Mutex<Sender>>::make(rstd::move(channel.get<0>()))](
                               i32, Reply response) -> coro<ProcessResult<empty>> {
            (void)sender->lock().unwrap()->send(rstd::move(response));
            co_return Ok(empty {});
        });
    auto processed = rstd_co_try(co_await service.get()->process_request(
        service.clone(), rstd::move(request), *protocol, rstd::move(sink)));
    if (processed.is_some()) co_return Ok(rstd::move(*processed));
    auto response = co_await rstd::move(channel.get<1>());
    if (response.is_err())
        co_return Err(ProcessError::internal("request cancelled before response"_str));
    co_return rstd::move(*response);
}

static auto http_process_response(i32 id, ProcessResult<QcmMessage> result) -> HttpResponseResult {
    if (result.is_err())
        rstd::log::error("request {} failed: {}", id, result.as_ref().unwrap_err());
    auto response =
        result.is_ok() ? rstd::move(*result) : error_response(id, rstd::move(result).unwrap_err());
    response.f_id = id;
    auto encoded  = rstd_try(
        qcm::protocol::encode_bytes_in(response, backend_memory_allocator(BackendMemoryKind::Http)),
        [](auto error) {
            return ProcessError::encode(rstd::move(error));
        });
    return Ok(liserveto::Response::bytes(rstd::move(encoded)));
}

static auto protocol_post(Rc<QcmService> service, const SessionRegistry& sessions,
                          liserveto::Request request) -> coro<HttpResponseResult> {
    auto session = sessions.active_session();
    if (! session) {
        liserveto::Response unavailable;
        unavailable.head.status = lihttpto::StatusCode::make(u16(503)).unwrap();
        co_return Ok(rstd::move(unavailable));
    }
    auto collected = rstd_co_try(co_await request.collect(u64(65536)), [](auto error) {
        return ProcessError::internal(rstd::move(error));
    });
    auto decoded   = liproto::decode<QcmMessage>(collected.data.as_slice());
    if (decoded.is_err())
        co_return http_process_response(
            i32(), Err(ProcessError::decode(rstd::move(decoded).unwrap_err())));
    const auto id       = decoded->f_id;
    auto       response = co_await rstd::async::select(
        rstd::async::into_future(process_http_message(
            rstd::move(service), rstd::move(*decoded), (*session)->protocol())),
        rstd::async::select(request.shutdown.notified(), request.lifetime.finished()));
    if (response.is_right()) co_return Err(ProcessError::internal("HTTP request cancelled"_str));
    co_return http_process_response(id, rstd::move(response).unwrap_left());
}

auto qcm_endpoint(Rc<QcmService> service, Arc<SessionRegistry> sessions) -> liserveto::Endpoint {
    liserveto::Router router;
    router.merge(websocket_routes(service.clone(), sessions.clone())).unwrap();
    router.merge(resource_http_routes(service.clone())).unwrap();
    router.merge(playback_http_routes(service.clone())).unwrap();

    // Legacy clients POST protobuf to arbitrary paths, including registered GET routes.
    return liserveto::middleware(
        rstd::move(router).into_endpoint(),
        [service = rstd::move(service), sessions = rstd::move(sessions)](
            liserveto::Request request, liserveto::Next next) -> coro<liserveto::ResponseResult> {
            const auto& line = request.head().line;
            auto        path = line.resource.escaped_path.as_str();
            if (line.method == lihttpto::KnownMethod::Post &&
                ! path.starts_with("/playback/"_str) && ! path.starts_with(file_lease_prefix))
                co_return qcm_http_response(
                    co_await protocol_post(service.clone(), *sessions, rstd::move(request)));
            co_return co_await next.call(rstd::move(request));
        });
}
} // namespace qcm::backend
