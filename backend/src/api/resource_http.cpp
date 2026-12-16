module;
#include <rstd/macro.hpp>
module qcm.backend;
import :api.resource_http;
import :api.file_lease_http;
import :api.http;
import :service;
import :model.item;
import :resource.policy;
import liserveto;
import qcm.protocol.wire;
import rstd.log;
using alloc::rc::Rc;
using rstd::async::coro;
using rstd::async::CoroFuture;
using rstd::bytes::Bytes;
using rstd::task::Poll;
using rstd::time::Duration;
using namespace rstd::prelude;
using namespace rstd::literals;

namespace qcm::backend
{
auto resource_request_headers(const liserveto::Request& request) -> lihttpto::Headers {
    lihttpto::Headers headers;
    for (const auto& field : request.headers().as_slice()) {
        auto file_header = field.name.matches("qextra-image-transport"_str) ||
                           field.name.matches("qcm-file-client"_str);
        if (resource_header_allowed(field.name) || file_header) headers.push(field.clone());
    }
    return headers;
}

struct ResourceFrames {
    using Item = liserveto::BodyItem;
    resource_cache::ResourceBody                                     source;
    Option<CoroFuture<Result<Option<Bytes>, resource_cache::Error>>> reading;
    Option<CoroFuture<empty>>                                        closing;

    auto poll_next(mut_ref<ResourceFrames> self, rstd::task::Context& cx) -> Poll<Option<Item>> {
        using Output = Poll<Option<Item>>;
        if (self->reading.is_none())
            self->reading = Some(rstd::async::into_future(self->source.next()));
        auto result = rstd::future::poll(*self->reading, cx);
        if (result.is_pending()) return Output::Pending();
        auto chunk    = rstd::move(result).take();
        self->reading = None();
        if (chunk.is_err()) {
            rstd::log::warn("resource body failed: {}", chunk.as_ref().unwrap_err());
            return Output::Ready(Some(Item(Err(liserveto::BodyError::Source))));
        }
        if (chunk->is_none()) return Output::Ready(None());
        return Output::Ready(Some(Item(Ok(lihttpto::BodyFrame::Data(rstd::move(**chunk))))));
    }

    auto poll_close(mut_ref<ResourceFrames> self, rstd::task::Context& cx)
        -> Poll<Result<empty, liserveto::BodyError>> {
        using Output = Poll<Result<empty, liserveto::BodyError>>;
        if (self->closing.is_none()) {
            self->closing = Some(rstd::async::into_future(self->source.close()));
            self->reading = None();
        }
        auto result = rstd::future::poll(*self->closing, cx);
        if (result.is_pending()) return Output::Pending();
        self->closing = None();
        return Output::Ready(Ok(empty {}));
    }
};

auto resource_response(resource_cache::Response source) -> liserveto::Response {
    auto headers = resource_cache::forwarded(source.headers);
    headers.remove("content-length"_str);
    auto body = liserveto::Body::from_stream(ResourceFrames { rstd::move(source.body), {}, {} });
    auto response =
        liserveto::Response::stream(rstd::move(body), source.content_length(), rstd::move(headers));
    auto status          = lihttpto::StatusCode::make(u16(source.status.to_primitive()));
    response.head.status = status.is_ok() ? *status : lihttpto::StatusCode::make(u16(502)).unwrap();
    response.write_timeout = Some(Duration::from_secs(u64(30)));
    response.idle_timeout  = Some(Duration::from_secs(u64(30)));
    return response;
}

auto resource_response(resource_cache::ResourceDelivery delivery) -> HttpResponseResult {
    auto response = rstd_try(rstd::move(delivery).into_response(),
                             ProcessError::from_resource(rstd::move(_e)));
    return Ok(resource_response(rstd::move(response)));
}

static auto image_http(Rc<QcmService> service, liserveto::Request request)
    -> coro<HttpResponseResult> {
    auto item_type  = rstd_co_try(parameter_text(request, "item_type"_str));
    auto image_type = rstd_co_try(parameter_text(request, "image_type"_str));
    auto id         = rstd_co_try(parameter_id(request, "id"_str));
    auto partition  = request.headers()
                         .get_unique_text(qcm::protocol::image_cache_partition_header)
                         .unwrap_or(Some(""_str));
    auto headers = resource_request_headers(request);
    auto plan    = rstd_co_try(co_await service.get()->image_resource_plan(
        id, item_type, image_type, headers, partition));
    if (plan.is_none()) co_return Err(ProcessError::NotFound());
    const auto mismatch = plan->partition_mismatch;
    auto       delivery = rstd_co_try(
        co_await service.get()->object_resource(rstd::move(plan->provider), rstd::move(headers)),
        ProcessError::from_resource(rstd::move(_e)));
    auto response = rstd_co_try(resource_response(rstd::move(delivery)));
    if (mismatch || (partition && ! service.get()->image_cache_partition_matches(*partition)))
        (void)response.head.headers.set("cache-control"_str, "no-store"_str);
    co_return Ok(rstd::move(response));
}

static auto audio_http(Rc<QcmService> service, liserveto::Request request)
    -> coro<HttpResponseResult> {
    auto item_type = rstd_co_try(parameter_text(request, "item_type"_str));
    auto type      = rstd::from_str<ItemType>(item_type);
    if (type.is_err()) co_return Err(ProcessError::NoSuchItemType(String::make(item_type)));
    if (*type != ItemType::Song)
        co_return Err(ProcessError::UnsupportedItemType(String::make(item_type)));
    auto id       = rstd_co_try(parameter_id(request, "id"_str));
    auto headers  = resource_request_headers(request);
    auto prepared = rstd_co_try(co_await service.get()->audio_resource_plan(id, headers));
    if (prepared.is_none()) co_return Err(ProcessError::NotFound());
    auto delivery = rstd_co_try(
        co_await service.get()->object_resource(rstd::move(*prepared), rstd::move(headers)),
        ProcessError::from_resource(rstd::move(_e)));
    co_return resource_response(rstd::move(delivery));
}

auto resource_http_routes(Rc<QcmService> service) -> liserveto::Router {
    liserveto::Router router;
    router.mount("/resource-file-leases"_str, file_lease_endpoint(service.clone())).unwrap();
    router
        .get("/image/{item_type}/{id}/{image_type}"_str, qcm_http_endpoint(service, image_http))
        .unwrap();
    router.get("/audio/{item_type}/{id}"_str, qcm_http_endpoint(service, audio_http)).unwrap();
    return router;
}
} // namespace qcm::backend
