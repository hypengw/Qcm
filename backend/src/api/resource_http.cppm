export module qcm.backend:api.resource_http;
import :api.http;
import liserveto;
import :resource.file_delivery;
using alloc::rc::Rc;

export namespace qcm::backend
{
auto resource_request_headers(const liserveto::Request& request) -> lihttpto::Headers;
auto resource_response(resource_cache::Response source) -> liserveto::Response;
auto resource_response(resource_cache::ResourceDelivery delivery) -> HttpResponseResult;
auto resource_http_routes(Rc<QcmService> service) -> liserveto::Router;
} // namespace qcm::backend
