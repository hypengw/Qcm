module;
#include <rstd/macro.hpp>
module qcm.backend;
import :api.playback_http;
import :api.http;
import :api.resource_http;
import :service;
import :playback;
import liserveto;
import rstd.json;
using alloc::rc::Rc;
using rstd::async::coro;
using rstd::json::Value;
using namespace rstd::prelude;
using namespace rstd::literals;

namespace qcm::backend
{
static auto playback_json_response(const Value& value = Value::Object(rstd::json::Map {}))
    -> liserveto::Response {
    auto response = liserveto::json_response(value);
    response.head.headers.add("cache-control"_str, "no-store"_str).unwrap();
    return response;
}

static auto playback_source_json(PlaybackSource source) -> Value {
    auto value       = Value::Object(rstd::json::Map {});
    value["url"_str] = Value::String(rstd::move(source.url));
    value["session"_str] =
        source.session ? Value::String(rstd::move(*source.session)) : Value::Null();
    value["time_seekable"_str] = Value::Bool(source.time_seekable);
    if (source.time_seekable) {
        auto duration = source.duration_seconds
                            ? rstd::json::Number::from_f64(*source.duration_seconds)
                            : None<rstd::json::Number>();
        value["duration_seconds"_str] =
            duration ? Value::Number(rstd::move(*duration)) : Value::Null();
    }
    return value;
}

auto playback_body_json(liserveto::Request& request, bool allow_empty)
    -> coro<ProcessResult<Value>> {
    auto collected = rstd_co_try(co_await request.collect(u64(65536)), [](auto error) {
        return ProcessError::http_body(rstd::move(error));
    });
    if (allow_empty && collected.data.is_empty()) co_return Ok(Value::Object(rstd::json::Map {}));
    auto parsed = rstd_co_try(rstd::json::from_slice(collected.data.as_slice()), [](auto error) {
        return ProcessError::internal(rstd::move(error));
    });
    if (! parsed.is_object())
        co_return Err(ProcessError::WrongId(String::make("request body"_str)));
    co_return Ok(rstd::move(parsed));
}

auto playback_source_http_request(liserveto::Request& request)
    -> coro<ProcessResult<PlaybackSourceHttpRequest>> {
    auto        id     = rstd_co_try(parameter_id(request, "id"_str));
    const auto  parsed = rstd_co_try(co_await playback_body_json(request, true));
    Option<i32> max_bitrate;
    if (auto raw = parsed["max_bitrate"_str].as_i64()) {
        max_bitrate = rstd::try_from<i32>(*raw).ok();
        if (! max_bitrate || *max_bitrate < i32()) co_return Err(ProcessError::NotFound());
    }
    co_return Ok(PlaybackSourceHttpRequest { id, max_bitrate });
}

auto playback_resolve_http_request(liserveto::Request& request)
    -> coro<ProcessResult<PlaybackResolveHttpRequest>> {
    auto       token  = rstd_co_try(parameter_text(request, "token"_str));
    const auto parsed = rstd_co_try(co_await playback_body_json(request, false));
    auto       uri    = parsed["uri"_str].as_str();
    if (! uri) co_return Err(ProcessError::NotFound());
    co_return Ok(PlaybackResolveHttpRequest { String::make(token), String::make(*uri) });
}

static auto playback_source_http(Rc<QcmService> service, liserveto::Request request)
    -> coro<HttpResponseResult> {
    auto input = rstd_co_try(co_await playback_source_http_request(request));
    auto source =
        rstd_co_try(co_await service.get()->playback().source(input.song_id, input.max_bitrate));
    if (source.is_none()) co_return Err(ProcessError::NotFound());
    co_return Ok(playback_json_response(playback_source_json(rstd::move(*source))));
}

static auto playback_close_http(Rc<QcmService> service, liserveto::Request request)
    -> coro<HttpResponseResult> {
    auto token = rstd_co_try(parameter_text(request, "token"_str));
    service.get()->playback().close(token);
    co_return Ok(playback_json_response());
}

static auto playback_touch_http(Rc<QcmService> service, liserveto::Request request)
    -> coro<HttpResponseResult> {
    auto token = rstd_co_try(parameter_text(request, "token"_str));
    if (! service.get()->playback().touch(token)) co_return Err(ProcessError::NotFound());
    co_return Ok(playback_json_response());
}

static auto playback_resolve_http(Rc<QcmService> service, liserveto::Request request)
    -> coro<HttpResponseResult> {
    auto input = rstd_co_try(co_await playback_resolve_http_request(request));
    auto url   = rstd_co_try(
        co_await service.get()->playback().resolve(rstd::move(input.token), rstd::move(input.uri)));
    if (url.is_none()) co_return Err(ProcessError::NotFound());
    auto value       = Value::Object(rstd::json::Map {});
    value["url"_str] = Value::String(rstd::move(*url));
    co_return Ok(playback_json_response(value));
}

auto playback_resource_http_request(const liserveto::Request& request)
    -> ProcessResult<PlaybackResourceHttpRequest> {
    const auto& target = request.head().line.resource;
    if (target.form != lihttpto::TargetForm::Origin ||
        ! target.escaped_path.as_str().starts_with("/playback/"_str))
        return Err(ProcessError::NotFound());
    auto token = rstd_try(parameter_text(request, "token"_str));
    auto index = rstd::try_from<usize>(rstd_try(parameter_id(request, "index"_str)));
    if (index.is_err()) return Err(ProcessError::NotFound());
    auto path = "/"_Str;
    if (request.parameter("tail"_str)) path.push_str(rstd_try(parameter_text(request, "tail"_str)));
    return Ok(PlaybackResourceHttpRequest { String::make(token),
                                            *index,
                                            rstd::move(path),
                                            target.query ? target.query->clone() : String {} });
}

static auto playback_resource_http(Rc<QcmService> service, liserveto::Request request)
    -> coro<HttpResponseResult> {
    auto input   = rstd_co_try(playback_resource_http_request(request));
    auto headers = resource_request_headers(request);
    auto delivery =
        rstd_co_try(co_await service.get()->resolve_playback_async(rstd::move(input.token),
                                                                   input.index,
                                                                   rstd::move(input.path),
                                                                   rstd::move(input.query),
                                                                   rstd::move(headers)));
    if (delivery.is_none()) co_return Err(ProcessError::NotFound());
    co_return resource_response(rstd::move(*delivery));
}

auto playback_resource_routes(liserveto::Endpoint endpoint) -> liserveto::Router {
    liserveto::Router router({ .path = liserveto::RoutePath::Escaped });
    router.get("/{token}/r/{index}/"_str, endpoint.clone()).unwrap();
    router.get("/{token}/r/{index}/{*tail}"_str, rstd::move(endpoint)).unwrap();
    auto missing = qcm_http_endpoint([](liserveto::Request) -> coro<HttpResponseResult> {
        co_return Err(ProcessError::NotFound());
    });
    router.method_not_allowed_fallback(missing.clone());
    router.fallback(rstd::move(missing));
    return router;
}

auto playback_http_routes(Rc<QcmService> service) -> liserveto::Router {
    liserveto::Router router;
    router.post("/playback/source/Song/{id}"_str, qcm_http_endpoint(service, playback_source_http))
        .unwrap();
    router.post("/playback/{token}/close"_str, qcm_http_endpoint(service, playback_close_http))
        .unwrap();
    router.post("/playback/{token}/touch"_str, qcm_http_endpoint(service, playback_touch_http))
        .unwrap();
    router.post("/playback/{token}/resolve"_str, qcm_http_endpoint(service, playback_resolve_http))
        .unwrap();
    router
        .nest("/playback"_str,
              playback_resource_routes(qcm_http_endpoint(service, playback_resource_http)))
        .unwrap();
    return router;
}
} // namespace qcm::backend
