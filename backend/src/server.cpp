module qcm.backend;
import :server;
import :api.websocket;
import :service;
import :session;
import rstd;
import liserveto;
using alloc::rc::Rc;
using rstd::async::AbortOnDropHandle;
using rstd::async::coro;
using rstd::net::TcpListener;
using rstd::sync::Arc;
using rstd::time::Duration;
using namespace rstd::prelude;

namespace qcm::backend
{
static auto watch_sync_shutdown(Rc<QcmService> service, liserveto::Shutdown shutdown)
    -> coro<empty> {
    (void)co_await shutdown.notified();
    service.get()->cancel_sync_tasks();
    service.get()->begin_provider_shutdown();
    co_return empty {};
}
static auto collect_playback_sessions(Rc<QcmService> service) -> coro<empty> {
    for (;;) {
        co_await rstd::async::sleep(Duration::from_secs(u64(15)));
        co_await service.get()->playback().collect();
        co_await service.get()->collect_radio_sessions();
    }
}
auto serve_qcm(TcpListener listener, Rc<QcmService> service, liserveto::Shutdown shutdown,
               liserveto::ServerLimits limits, Option<Arc<SessionRegistry>> registry)
    -> coro<Result<liserveto::ServerReport, rstd::io::error::Error>> {
    struct CancelOnDrop {
        QcmService& service;
        ~CancelOnDrop() {
            service.cancel_sync_tasks();
            service.begin_provider_shutdown();
            service.playback().cancel();
            service.set_event_sink(None());
        }
    } cancel_on_drop { *service.get() };
    auto resources = co_await service.get()->start_resource_cache();
    if (resources.is_err()) {
        co_await service.get()->stop_player();
        co_await service.get()->stop_providers();
        co_return Err(rstd::io::Error::with_source(
            rstd::io::ErrorKind { rstd::io::ErrorKind::Other },
            Box<dyn<rstd::error::Error>>::make(rstd::move(resources).unwrap_err())));
    }
    service.get()->playback().start();
    auto watcher = AbortOnDropHandle { rstd::async::spawn_local(
        watch_sync_shutdown(service.clone(), shutdown.clone())) };
    auto playback_collector =
        AbortOnDropHandle { rstd::async::spawn_local(collect_playback_sessions(service.clone())) };
    auto sessions = registry.is_some() ? rstd::move(*registry) : Arc<SessionRegistry>::make();
    service.get()->set_event_sink(Some(websocket_event_sink(sessions.clone())));
    auto endpoint = Arc<liserveto::Endpoint>::make(qcm_endpoint(service.clone(), sessions.clone()));
    auto result   = co_await liserveto::serve(
        rstd::move(listener), rstd::move(endpoint), rstd::move(shutdown), limits);
    watcher.abort();
    (void)co_await rstd::move(watcher);
    playback_collector.abort();
    (void)co_await rstd::move(playback_collector);
    co_await service.get()->stop_player();
    (void)co_await service.get()->stop_provider_changes();
    (void)co_await service.get()->stop_sync_tasks();
    (void)co_await service.get()->playback().stop();
    (void)co_await service.get()->stop_radio_service();
    (void)co_await service.get()->stop_resource_cache();
    (void)co_await service.get()->stop_providers();
    service.get()->set_event_sink(None());
    co_return result;
}
} // namespace qcm::backend
