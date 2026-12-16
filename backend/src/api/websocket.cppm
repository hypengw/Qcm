module qcm.backend:api.websocket;
import :event;
import :service;
import :session;
import liserveto;
import rstd;
using alloc::rc::Rc;
using rstd::sync::Arc;

namespace qcm::backend
{
auto websocket_routes(Rc<QcmService> service, Arc<SessionRegistry> sessions) -> liserveto::Router;
auto websocket_event_sink(Arc<SessionRegistry> sessions) -> EventSink;
} // namespace qcm::backend
