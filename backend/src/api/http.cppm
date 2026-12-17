export module qcm.backend:api.http;
import :error;
import liserveto;
import rstd;
using alloc::rc::Rc;
using rstd::async::coro;
using rstd::sync::Arc;
using namespace rstd::prelude;

export namespace qcm::backend
{
class QcmService;
class SessionRegistry;
auto qcm_endpoint(Rc<QcmService> service, Arc<SessionRegistry> sessions) -> liserveto::Endpoint;
} // namespace qcm::backend

namespace qcm::backend
{
using HttpResponseResult = ProcessResult<liserveto::Response>;

auto qcm_http_response(HttpResponseResult result) -> liserveto::ResponseResult;

template<typename Handler>
    requires rstd::mtp::same_as<rstd::mtp::invoke_result_t<const Handler&, liserveto::Request>,
                                coro<HttpResponseResult>>
auto qcm_http_endpoint(Handler handler) -> liserveto::Endpoint {
    return liserveto::Endpoint::make(
        [handler =
             rstd::move(handler)](liserveto::Request request) -> coro<liserveto::ResponseResult> {
            co_return qcm_http_response(co_await handler(rstd::move(request)));
        });
}

using HttpAction = coro<HttpResponseResult> (*)(Rc<QcmService>, liserveto::Request);
auto qcm_http_endpoint(const Rc<QcmService>& service, HttpAction action) -> liserveto::Endpoint;
auto parameter_text(const liserveto::Request& request, ref<str> name) -> ProcessResult<ref<str>>;
auto parameter_id(const liserveto::Request& request, ref<str> name) -> ProcessResult<i64>;
} // namespace qcm::backend
