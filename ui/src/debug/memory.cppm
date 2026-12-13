export module qcm.vui_ui:debug.memory;
import rstd;
import rstd.json;
import vui;
import :memory;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace qcm::vui_ui::debug
{
namespace
{
using rstd::alloc::PageAllocatorSnapshot;
using rstd::alloc::PageMappingKind;
using rstd::alloc::PoolSlabStatistics;
using rstd::alloc::PoolSnapshot;
using rstd::alloc::PoolStatistics;
using rstd::json::Array;
using rstd::json::Map;
using rstd::json::Number;
using rstd::json::Value;

void add_number(Map& fields, ref<str> key, u64 value) {
    fields.insert(String::make(key), Value::Number(Number::from_u64(value)));
}

void add_size(Map& fields, ref<str> key, usize value) {
    add_number(fields, key, u64(value.to_primitive()));
}

auto vui_pool_name(vui::MemoryKind kind) -> String {
    return rstd::format("vui.{}", vui::memory_pool_name(kind));
}

auto area_json(String name, String pool, u64 live_bytes, u64 peak_bytes, u64 allocations,
               Option<u64> deallocations = {}) -> Value {
    Map fields;
    fields.insert("name"_Str, Value::String(rstd::move(name)));
    fields.insert("pool"_Str, Value::String(rstd::move(pool)));
    add_number(fields, "live_bytes"_str, live_bytes);
    add_number(fields, "peak_live_bytes"_str, peak_bytes);
    add_number(fields, "allocations"_str, allocations);
    if (deallocations.is_some()) add_number(fields, "deallocations"_str, *deallocations);
    return Value::Object(rstd::move(fields));
}

auto area_json(vui::MemoryKind kind, const vui::MemoryAreaStats& stats) -> Value {
    auto deallocations = stats.deallocations;
    return area_json(rstd::format("vui.{}", vui::memory_kind_name(kind)),
                     vui_pool_name(stats.pool),
                     u64(stats.live_bytes),
                     u64(stats.peak_bytes),
                     u64(stats.allocations),
                     deallocations.map([](auto count) {
                         return u64(count);
                     }));
}

auto slab_fields(const PoolSlabStatistics& stats) -> Map {
    Map fields;
    add_size(fields, "slabs"_str, stats.slabs);
    add_size(fields, "reserved_bytes"_str, stats.reserved_bytes);
    add_size(fields, "slots"_str, stats.slots);
    add_size(fields, "occupied_slots"_str, stats.occupied_slots);
    add_size(fields, "reusable_slot_bytes"_str, stats.reusable_slot_bytes);
    add_size(fields, "slab_header_bytes"_str, stats.slab_header_bytes);
    add_size(fields, "padding_bytes"_str, stats.padding_bytes);
    Array occupancy;
    for (auto count : stats.occupancy)
        occupancy.push(Value::Number(Number::from_u64(u64(count.to_primitive()))));
    fields.insert("occupancy"_Str, Value::Array(rstd::move(occupancy)));
    return fields;
}

auto pool_json(String name, ref<str> upstream, const PoolStatistics& stats,
               const PoolSnapshot* details = nullptr) -> Value {
    Map fields;
    fields.insert("name"_Str, Value::String(rstd::move(name)));
    fields.insert("upstream"_Str, Value::String(String::make(upstream)));
    add_number(fields, "live_bytes"_str, u64(stats.live_bytes.to_primitive()));
    add_number(fields, "live_block_bytes"_str, u64(stats.live_block_bytes.to_primitive()));
    add_number(fields, "reserved_bytes"_str, u64(stats.reserved_bytes.to_primitive()));
    add_number(fields, "retained_bytes"_str, u64(stats.retained_bytes.to_primitive()));
    add_number(fields, "metadata_bytes"_str, u64(stats.metadata_bytes.to_primitive()));
    add_number(fields, "slabs"_str, u64(stats.slabs.to_primitive()));
    add_number(fields, "allocations"_str, u64(stats.allocations.to_primitive()));
    add_number(fields, "reuses"_str, u64(stats.reuses.to_primitive()));
    add_number(fields, "cached_block_bytes"_str, u64(stats.cached_block_bytes.to_primitive()));
    add_number(fields, "cache_hits"_str, u64(stats.cache_hits.to_primitive()));
    add_number(fields, "cache_refills"_str, u64(stats.cache_refills.to_primitive()));
    add_number(fields, "cache_flushes"_str, u64(stats.cache_flushes.to_primitive()));
    if (details) {
        Array classes;
        for (const auto& size_class : details->classes) {
            if (size_class.slabs.slabs == usize()) continue;
            auto fields = slab_fields(size_class.slabs);
            add_size(fields, "capacity_bytes"_str, size_class.capacity_bytes);
            add_size(fields, "stride_bytes"_str, size_class.stride_bytes);
            add_size(fields, "slab_bytes"_str, size_class.slab_bytes);
            add_size(fields, "slots_per_slab"_str, size_class.slots_per_slab);
            add_size(fields, "min_slab_bytes"_str, size_class.min_slab_bytes);
            add_size(fields, "max_slab_bytes"_str, size_class.max_slab_bytes);
            add_size(fields, "min_slots_per_slab"_str, size_class.min_slots_per_slab);
            add_size(fields, "max_slots_per_slab"_str, size_class.max_slots_per_slab);
            classes.push(Value::Object(rstd::move(fields)));
        }
        Map detail;
        detail.insert("classes"_Str, Value::Array(rstd::move(classes)));
        detail.insert("dedicated"_Str, Value::Object(slab_fields(details->dedicated)));
        fields.insert("detail"_Str, Value::Object(rstd::move(detail)));
    }
    return Value::Object(rstd::move(fields));
}

auto upstream_fields(ref<str> name, u64 mapped_bytes, u64 peak_mapped_bytes, u64 mappings,
                     u64 mapping_allocations, u64 control_bytes = {}) -> Map {
    Map fields;
    fields.insert("name"_Str, Value::String(String::make(name)));
    add_number(fields, "mapped_bytes"_str, mapped_bytes + control_bytes);
    add_number(fields, "peak_mapped_bytes"_str, peak_mapped_bytes + control_bytes);
    add_number(fields, "mappings"_str, mappings);
    add_number(fields, "mapping_allocations"_str, mapping_allocations);
    if (control_bytes != u64()) add_number(fields, "control_bytes"_str, control_bytes);
    return fields;
}

auto upstream_json(ref<str> name, const rstd::alloc::VirtualMemoryStatistics& stats,
                   u64 control_bytes = {}) -> Value {
    return Value::Object(upstream_fields(name,
                                         u64(stats.mapped_bytes.to_primitive()),
                                         u64(stats.mapped_bytes_peak.to_primitive()),
                                         u64(stats.mappings.to_primitive()),
                                         u64(stats.allocation_calls.to_primitive()),
                                         control_bytes));
}

auto upstream_json(ref<str> name, const vui::MemoryStats& stats) -> Value {
    auto fields = upstream_fields(name,
                                  u64(stats.mapped_bytes),
                                  u64(stats.peak_mapped_bytes),
                                  u64(stats.mappings),
                                  u64(stats.mapping_allocations));
    add_number(fields, "reserved_bytes"_str, u64(stats.heap_reserved_bytes));
    add_number(fields, "retained_bytes"_str, u64(stats.heap_retained_bytes));
    add_number(fields, "free_bytes"_str, u64(stats.heap_free_bytes));
    add_number(fields, "discarded_free_bytes"_str, u64(stats.heap_discarded_free_bytes));
    add_number(fields, "metadata_bytes"_str, u64(stats.heap_metadata_bytes));
    return Value::Object(rstd::move(fields));
}

auto upstream_json(ref<str> name, const PageAllocatorSnapshot& snapshot) -> Value {
    const auto& usage  = snapshot.usage;
    auto        fields = upstream_fields(name,
                                         u64(usage.mapped_bytes.to_primitive()),
                                         u64(usage.peak_mapped_bytes.to_primitive()),
                                         u64(usage.mappings.to_primitive()),
                                         u64(usage.mapping_allocations.to_primitive()));
    add_size(fields, "reserved_bytes"_str, usage.reserved_bytes);
    add_size(fields, "retained_bytes"_str, usage.retained_bytes);
    add_size(fields, "free_bytes"_str, usage.free_bytes);
    add_size(fields, "discarded_free_bytes"_str, usage.discarded_free_bytes);
    add_size(fields, "metadata_bytes"_str, usage.metadata_bytes);
    Map detail;
    add_size(detail, "page_size"_str, snapshot.page_size);
    add_size(detail, "mapping_bytes"_str, snapshot.mapping_bytes);
    add_size(detail, "span_requested_bytes"_str, usage.live_bytes);
    add_size(detail, "empty_free_bytes"_str, snapshot.empty_free_bytes);
    add_size(detail, "partial_free_bytes"_str, snapshot.partial_free_bytes);
    add_size(detail, "partial_mappings_with_free"_str, snapshot.partial_mappings_with_free);
    add_size(detail, "largest_free_span_bytes"_str, snapshot.largest_free_span_bytes);
    add_size(
        detail, "largest_partial_free_span_bytes"_str, snapshot.largest_partial_free_span_bytes);
    detail.insert("purge_supported"_Str, Value::Bool(snapshot.purge_supported));
    add_size(detail, "purgeable_bytes"_str, snapshot.purgeable_bytes);
    add_size(detail, "discarded_free_bytes"_str, snapshot.discarded_free_bytes);
    add_size(detail, "purged_bytes"_str, snapshot.purged_bytes);
    add_size(detail, "failed_purges"_str, snapshot.failed_purges);
    auto append = [&](PageMappingKind kind, ref<str> key) {
        const auto& stats = snapshot.groups[usize(unsigned(kind))];
        Map         group;
        add_size(group, "mappings"_str, stats.mappings);
        add_size(group, "mapped_bytes"_str, stats.mapped_bytes);
        add_size(group, "mapping_allocations"_str, stats.allocations);
        detail.insert(String::make(key), Value::Object(rstd::move(group)));
    };
    append(PageMappingKind::Ordinary, "ordinary"_str);
    append(PageMappingKind::SizeDedicated, "size_dedicated"_str);
    append(PageMappingKind::AlignmentDedicated, "alignment_dedicated"_str);
    fields.insert("detail"_Str, Value::Object(rstd::move(detail)));
    return Value::Object(rstd::move(fields));
}

auto rss_json(const rstd::process::ResidentMemory& rss) -> Value {
    Map fields;
    add_number(fields, "total_bytes"_str, rss.total_bytes);
    if (rss.breakdown.is_some()) {
        const auto& breakdown = *rss.breakdown;
        if (breakdown.is_Linux()) {
            const auto& counts = breakdown.as_Linux();
            add_number(fields, "anonymous_bytes"_str, counts.anonymous_bytes);
            add_number(fields, "file_bytes"_str, counts.file_bytes);
            add_number(fields, "shared_memory_bytes"_str, counts.shared_memory_bytes);
        } else if (breakdown.is_Windows()) {
            add_number(fields, "private_bytes"_str, breakdown.as_Windows().private_bytes);
        } else if (breakdown.is_Darwin()) {
            const auto& counts = breakdown.as_Darwin();
            add_number(fields, "internal_bytes"_str, counts.internal_bytes);
            add_number(fields, "external_bytes"_str, counts.external_bytes);
            add_number(fields, "reusable_bytes"_str, counts.reusable_bytes);
        }
    }
    return Value::Object(rstd::move(fields));
}
} // namespace

export auto memory_purge(const rstd::alloc::SharedHeap& heap) -> rstd::json::Value {
    const auto report = heap.purge();
    Map        fields;
    fields.insert("supported"_Str, Value::Bool(report.supported));
    add_size(fields, "bytes"_str, report.bytes);
    add_size(fields, "ranges"_str, report.ranges);
    add_size(fields, "failed_ranges"_str, report.failed_ranges);
    return Value::Object(rstd::move(fields));
}

export auto memory_pools(const rstd::async::FrameAllocator& frames, bool detailed)
    -> rstd::json::Value {
    using rstd::time::SystemTime;
    const auto   sample    = SystemTime::now().duration_since(SystemTime::unix_epoch());
    const auto   vui_stats = vui::memory_stats();
    PoolSnapshot async_details;
    const auto   async_stats =
        frames.snapshot(detailed ? Some<PoolSnapshot&>(async_details) : None<PoolSnapshot&>());
    const auto ui_stats = detailed ? UiMemoryStats {} : ui_memory_stats();
    const auto rss      = rstd::process::resident_memory();

    Array areas;
    Array pools;
    Array upstreams;
    for (unsigned i {}; i < unsigned(vui::MemoryKind::Count); ++i) {
        const auto& area = vui_stats.areas[i];
        if (area.initialized) areas.push(area_json(vui::MemoryKind(i), area));
    }
    const auto shared_upstream = "qcm.ui"_str;
    for (unsigned i {}; i < unsigned(vui::MemoryKind::Count); ++i) {
        const auto& pool = vui_stats.pools[i];
        if (! pool.initialized) continue;
        const auto kind = vui::MemoryKind(i);
        if (detailed) {
            if (auto details = vui::memory_pool_snapshot(kind))
                pools.push(
                    pool_json(vui_pool_name(kind), shared_upstream, details->usage, &*details));
        } else {
            pools.push(pool_json(vui_pool_name(kind), shared_upstream, pool.usage));
        }
    }
    const auto heap = detailed ? vui::memory_heap_snapshot() : None();
    upstreams.push(heap ? upstream_json(shared_upstream, *heap)
                        : upstream_json(shared_upstream, vui_stats));
    auto append = [&](ref<str> name,
                      ref<str>
                                            upstream,
                      const PoolStatistics& stats,
                      const PoolSnapshot*   details = nullptr) {
        areas.push(area_json(String::make(name),
                             String::make(name),
                             u64(stats.live_bytes.to_primitive()),
                             u64(stats.peak_live_bytes.to_primitive()),
                             u64(stats.allocations.to_primitive())));
        pools.push(pool_json(String::make(name), upstream, stats, details));
    };
    if (async_stats.shared_upstream) {
        append("qcm.async"_str,
               shared_upstream,
               async_stats.pool,
               detailed ? &async_details : nullptr);
    } else {
        append("qcm.async"_str,
               "qcm.async"_str,
               async_stats.pool,
               detailed ? &async_details : nullptr);
        upstreams.push(upstream_json(
            "qcm.async"_str, async_stats.upstream, u64(async_stats.control_bytes.to_primitive())));
    }
    auto append_ui_pool =
        [&](UiMemoryKind kind, ref<str> name, const Option<PoolStatistics>& usage) {
            if (detailed) {
                if (auto details = ui_memory_pool_snapshot(kind))
                    append(name, shared_upstream, details->usage, &*details);
            } else if (usage) {
                append(name, shared_upstream, *usage);
            }
        };
    append_ui_pool(UiMemoryKind::Store, "qcm.store"_str, ui_stats.store);
    append_ui_pool(UiMemoryKind::WebSocket, "qcm.websocket"_str, ui_stats.websocket);

    Map result;
    result.insert("sample_unix_ms"_Str,
                  sample.is_ok() ? Value::Number(Number::from_u64(sample->as_millis()))
                                 : Value::Null());
    result.insert("areas"_Str, Value::Array(rstd::move(areas)));
    result.insert("pools"_Str, Value::Array(rstd::move(pools)));
    result.insert("upstreams"_Str, Value::Array(rstd::move(upstreams)));
    result.insert("rss"_Str, rss.is_ok() ? rss_json(*rss) : Value::Null());
    return Value::Object(rstd::move(result));
}
} // namespace qcm::vui_ui::debug
