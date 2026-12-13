export module qcm.vui_ui:images.disk_cache;
import ncrequest;
import rstd;
import vui;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::async::coro;
using rstd::async::RuntimeHandle;
using rstd::path::PathBuf;
using rstd::sync::Arc;
namespace http = lifetchto::http;

namespace qcm::vui_ui
{
export auto open_cover_cache(RuntimeHandle runtime, Option<String> configured_root,
                             unsigned maximum_mib) -> coro<Option<http::DiskCache>> {
    PathBuf root;
    if (configured_root && ! configured_root->is_empty()) {
        root = PathBuf::from(configured_root->as_str());
    } else {
        auto dirs = rstd::dirs::BaseDirs::detect();
        if (dirs.is_err() || ! dirs->cache_dir()) co_return None();
        root = PathBuf::from(*dirs->cache_dir()).join("Qcm/Qcm"_str);
#ifdef _WIN32
        root.push("cache"_str);
#endif
    }
    auto cache =
        co_await http::DiskCache::open_in(rstd::move(runtime),
                                          root.join("vui-images"_str),
                                          vui::image_allocator(vui::ImageMemoryKind::Control),
                                          { .max_bytes = usize(maximum_mib) * usize(1024 * 1024) });
    if (cache.is_err()) {
        rstd::io::eprintln("Qcm cover disk cache unavailable: {}", cache.as_ref().unwrap_err());
        co_return None();
    }
    co_return Some(rstd::move(cache).unwrap());
}

export struct CoverCacheReport {
    Option<u64> bytes;
    u64         maximum_bytes {};
    unsigned    applied_mib {};
    bool        change_failed {};
};

export class CoverDiskCache {
public:
    enum class Action
    {
        Query,
        Clear,
        SetMaximum
    };

private:
    using Mailbox = Arc<rstd::sync::Mutex<Option<CoverCacheReport>>>;

    RuntimeHandle                         runtime_;
    vui::FrameWaker                       wake_;
    Option<http::DiskCache>               cache_;
    Option<rstd::async::JoinHandle<void>> pending_;
    Mailbox mailbox_ { Mailbox::make_in(vui::image_allocator(vui::ImageMemoryKind::Control),
                                        Option<CoverCacheReport> {}) };

    static auto run(http::DiskCache cache, Action action, unsigned mib, Mailbox mailbox,
                    vui::FrameWaker wake) -> coro<void> {
        CoverCacheReport report;
        if (action != Action::Query) {
            auto changed = action == Action::Clear
                               ? co_await cache.clear()
                               : co_await cache.set_maximum(usize(mib) * usize(1024 * 1024));
            if (changed.is_err()) {
                rstd::io::eprintln("Qcm image cache update: {}", changed.unwrap_err());
                report.change_failed = true;
            } else if (action == Action::SetMaximum) {
                report.applied_mib = mib;
            }
        }
        auto usage = co_await cache.usage();
        if (usage.is_ok()) {
            report.bytes         = Some(usage->total_bytes());
            report.maximum_bytes = u64(usage->maximum_bytes.to_primitive());
            // Shrinking can apply the limit even when reclaiming a file fails.
            if (action == Action::SetMaximum && report.maximum_bytes == u64(mib) * u64(1024 * 1024))
                report.applied_mib = mib;
        } else {
            rstd::io::eprintln("Qcm image cache usage: {}", usage.unwrap_err());
        }
        *mailbox->lock().unwrap() = Some(report);
        (void)wake.request();
    }

public:
    CoverDiskCache(RuntimeHandle runtime, vui::FrameWaker wake, Option<http::DiskCache> cache)
        : runtime_(rstd::move(runtime)), wake_(wake), cache_(rstd::move(cache)) {}

    auto store() const -> Option<Arc<dyn<http::CacheStore>>> {
        return cache_ ? Some(cache_->store()) : None();
    }

    auto request(Action action, unsigned mib = 0) -> bool {
        if (! cache_ || pending_) return false;
        pending_ = Some(runtime_.spawn_with([cache = cache_->clone(),
                                             action,
                                             mib,
                                             mailbox = mailbox_.clone(),
                                             wake    = wake_]() mutable {
            return run(rstd::move(cache), action, mib, rstd::move(mailbox), wake);
        }));
        return true;
    }

    auto take() -> Option<CoverCacheReport> {
        if (! pending_) return None();
        auto result = mailbox_->lock().unwrap()->take();
        if (result) pending_ = None();
        return result;
    }

    void finish(rstd::async::Runtime& runtime) {
        if (pending_) (void)runtime.block_on(rstd::move(*pending_));
    }
};
} // namespace qcm::vui_ui
