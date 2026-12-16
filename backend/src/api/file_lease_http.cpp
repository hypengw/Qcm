module qcm.backend;
import :api.file_lease_http;
import :api.http;
import :resource.service;
import :service;
import liserveto;
import rstd.log;
using alloc::rc::Rc;
using rstd::async::coro;
using namespace rstd::prelude;
using namespace rstd::literals;

namespace qcm::backend
{
enum class LeaseAction
{
    Renew,
    Release,
    Unsupported
};

static auto lease_response(u16 status, Option<u64> lifetime = {}) -> liserveto::ResponseResult {
    liserveto::Response response;
    response.head.status = lihttpto::StatusCode::make(status).unwrap();
    response.head.headers =
        lihttpto::Headers::make({ { "cache-control"_str, "no-store"_str } }).unwrap();
    if (lifetime)
        response.head.headers
            .add("qcm-file-lease-seconds"_str, rstd::format("{}", *lifetime).as_str())
            .unwrap();
    return Ok(rstd::move(response));
}

static auto lease_action(const Rc<QcmService>& service, LeaseAction action) -> liserveto::Endpoint {
    return liserveto::Endpoint::make(
        [service = service.clone(),
         action](liserveto::Request request) -> coro<liserveto::ResponseResult> {
            using resource_cache::FileLeaseError;
            if (! request.head().line.resource.escaped_path.as_str().starts_with(file_lease_prefix))
                co_return lease_response(u16(404));
            // Authenticate even malformed lease requests before returning a path or method error.
            auto token = parameter_text(request, "token"_str).ok();
            auto lease = service.get()->file_lease(request.headers(), token.unwrap_or(""_str));
            if (lease.is_err()) {
                switch (lease.unwrap_err()) {
                case FileLeaseError::Forbidden: co_return lease_response(u16(403));
                case FileLeaseError::InvalidToken: co_return lease_response(u16(404));
                case FileLeaseError::Unavailable: co_return lease_response(u16(503));
                }
            }
            if (action == LeaseAction::Renew) {
                auto result = co_await rstd::move(*lease).renew();
                if (result.is_err()) {
                    rstd::log::warn("file lease renewal failed: {}", result.as_ref().unwrap_err());
                    co_return lease_response(u16(503));
                }
                if (! *result) co_return lease_response(u16(410));
                co_return lease_response(u16(204), *result);
            }
            if (action == LeaseAction::Release) {
                auto result = co_await rstd::move(*lease).release();
                if (result.is_err()) {
                    rstd::log::warn("file lease release failed: {}", result.as_ref().unwrap_err());
                    co_return lease_response(u16(503));
                }
                co_return lease_response(u16(204));
            }
            co_return lease_response(u16(405));
        });
}

auto file_lease_endpoint(Rc<QcmService> service) -> liserveto::Endpoint {
    liserveto::Router router({ .path = liserveto::RoutePath::Escaped });
    router.post("/{token}/renew"_str, lease_action(service, LeaseAction::Renew)).unwrap();
    router.route("/{token}"_str, liserveto::delete_(lease_action(service, LeaseAction::Release)))
        .unwrap();
    auto rejected = lease_action(service, LeaseAction::Unsupported);
    router.method_not_allowed_fallback(rejected.clone());
    router.fallback(rstd::move(rejected));
    return rstd::move(router).into_endpoint();
}
} // namespace qcm::backend
