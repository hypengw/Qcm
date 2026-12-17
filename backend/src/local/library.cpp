module;
#include <rstd/macro.hpp>
module qcm.backend;
import :local.library;
import :local.scan;
import :db.local;
import :db.database;
import :db.error.provider;
import :provider.interface;
import rstd;
using rstd::async::coro;
using rstd::sync::Arc;
using rstd::sync::atomic::Atomic;
using rstd::sync::atomic::Ordering;
using namespace rstd::prelude;
using namespace rstd::literals;

namespace qcm::backend::local
{
namespace
{
struct ScanControl {
    ProviderGenerationCheck generation;
    Atomic<bool>            stopped { false };

    explicit ScanControl(ProviderGenerationCheck check): generation(rstd::move(check)) {}
    auto active() const -> bool {
        return generation.is_current() && ! stopped.load(Ordering::Acquire);
    }
};
struct ScanScope {
    Arc<ScanControl> control;
    ~ScanScope() { control->stopped.store(true, Ordering::Release); }
};
} // namespace

auto synchronize(ProviderContext context, ProviderGenerationCheck generation, Vec<String> roots)
    -> coro<ProviderResult<u32>> {
    if (! context.is_writable() || roots.is_empty()) co_return Err(ProviderError::NotAuth());
    const auto id = context.provider_id;
    ScanScope  scope { Arc<ScanControl>::make(rstd::move(generation)) };
    auto       session = rstd_co_try(context.coordinator.start(id));
    auto       index =
        rstd_co_try(co_await database_run(context.db.clone(), [id](sqlito::Connection& db) {
            return load_index(db, id);
        }));
    if (! context.is_writable()) co_return Err(ProviderError::NotAuth());
    auto task  = rstd_co_try(rstd::async::spawn_blocking([roots   = rstd::move(roots),
                                                          index   = rstd::move(index),
                                                          control = scope.control.clone()] {
                                return scan(
                                    roots,
                                    index,
                                    [](void* ptr) {
                                        return ! static_cast<ScanControl*>(ptr)->active();
                                    },
                                    control.as_ptr().as_raw_ptr());
                             }),
                             ProviderError::internal(rstd::move(_e)));
    auto files = rstd_co_try(co_await rstd::move(task),
                             ProviderError::internal("local scan interrupted"_str));
    if (! context.is_writable() || ! scope.control->active())
        co_return Err(ProviderError::NotAuth());
    auto count = rstd_co_try(co_await database_run(
        context.db.clone(),
        [id,
         coordinator = context.coordinator.clone(),
         session     = rstd::move(session),
         files       = rstd::move(files),
         control = scope.control.clone()](sqlito::Connection& db) mutable -> ProviderResult<u32> {
            auto guard = rstd_try(session->write(true));
            if (! control->active()) return Err(ProviderError::NotAuth());
            auto tx    = rstd_try(db.begin());
            auto songs = rstd_try(apply_scan(tx, id, files));
            rstd_try(guard->check_origin());
            if (! control->active()) return Err(ProviderError::NotAuth());
            rstd_try(tx.commit());
            coordinator.invalidate(id);
            guard->finish_sync();
            return Ok(songs);
        }));
    if (count != u32())
        co_await context.progress(SyncProgressKind::Song, i32(count.to_primitive()));
    co_return Ok(count);
}
} // namespace qcm::backend::local
