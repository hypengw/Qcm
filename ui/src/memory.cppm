export module qcm.vui_ui:memory;
import rstd;
import vui;
import qcm.protocol.wire;

using namespace rstd::prelude;

export namespace qcm::vui_ui
{
enum class UiMemoryKind
{
    Store,
    WebSocket
};

struct UiMemoryStats {
    Option<rstd::alloc::PoolStatistics> store, websocket;
};

auto ui_memory_allocator(UiMemoryKind kind) -> rstd::alloc::SharedAllocator;
auto ui_memory_stats() -> UiMemoryStats;
auto ui_memory_pool_snapshot(UiMemoryKind kind) -> Option<rstd::alloc::PoolSnapshot>;

auto store_allocator() -> rstd::alloc::SharedAllocator {
    return ui_memory_allocator(UiMemoryKind::Store);
}

using rstd::string::SmallStr;
using StoreString =
    rstd::string::SmallString<SmallStr::inline_capacity, rstd::alloc::SharedAllocator>;

auto websocket_allocator() -> rstd::alloc::SharedAllocator {
    return ui_memory_allocator(UiMemoryKind::WebSocket);
}

auto wire_text(ref<str> text) -> SmallStr { return SmallStr::make_in(text, websocket_allocator()); }

using qcm::protocol::WireBox;
using qcm::protocol::WireVector;

template<typename T>
auto wire_values(slice<T> values) -> WireVector<T> {
    auto result = WireVector<T>::with_capacity_in(values.len(), websocket_allocator());
    result.extend_from_slice(values);
    return result;
}

template<typename T>
auto make_wire_message() -> T {
    return T::make_in(websocket_allocator());
}

template<typename T>
auto make_wire_box() -> WireBox<T> {
    return WireBox<T>::make_in(websocket_allocator(), make_wire_message<T>());
}

template<typename T>
auto make_wire_box(T&& message) -> WireBox<T> {
    return WireBox<T>::make_in(websocket_allocator(), rstd::move(message));
}

auto store_text(ref<str> text) -> SmallStr { return SmallStr::make_in(text, store_allocator()); }

template<class... Args>
auto store_format(rstd::fmt::format_string<Args...> format, Args&&... args) -> SmallStr {
    auto                 buffer = StoreString::make_in(store_allocator());
    rstd::fmt::Formatter formatter(buffer);
    if (! formatter.write_fmt(rstd::fmt::Arguments::make(format, rstd::forward<Args>(args)...)))
        rstd::panic { "Store text formatting failed" };
    return buffer.to_small_str_in(buffer.allocator().clone());
}

template<class T>
using StoreVector = Vec<T, rstd::alloc::SharedAllocator>;

template<class K>
using StoreSet = rstd::collections::HashSet<K, rstd::hash::RandomState,
                                            ::alloc::collections::DefaultHashEqual<K>,
                                            rstd::alloc::SharedAllocator>;

template<class K, class V>
using StoreMap = rstd::collections::HashMap<K, V, rstd::hash::RandomState,
                                            ::alloc::collections::DefaultHashEqual<K>,
                                            rstd::alloc::SharedAllocator>;

template<class T, class... Args>
auto make_store_rc(Args&&... args) -> rstd::rc::Rc<T> {
    return rstd::rc::make_rc_in<T>(store_allocator(), rstd::forward<Args>(args)...);
}

auto share_store_text(ref<str> text) -> rstd::rc::Rc<const SmallStr> {
    return make_store_rc<SmallStr>(store_text(text)).to_const();
}
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
using namespace rstd::alloc;
using namespace rstd::literals;

auto pool_options(UiMemoryKind kind, usize page_size) -> PoolOptions {
    PoolOptions options { .retained_bytes          = usize(),
                          .size_classes            = PoolSizeClasses::Fine,
                          .target_blocks_per_slab  = usize(32),
                          .slab_granularity        = page_size,
                          .initial_blocks_per_slab = usize(2) };
    if (kind == UiMemoryKind::Store) {
        options.target_blocks_per_slab = usize(16);
        options.min_slab_bytes         = page_size;
    }
    return options;
}

auto cache_options(UiMemoryKind kind) -> ThreadCacheOptions {
    if (kind == UiMemoryKind::Store) {
        const auto enabled = rstd::env::var("QCM_VUI_STORE_CACHE"_str);
        if (enabled && enabled->as_str() == "1"_str)
            return { .capacity_bytes = usize(32 * 1024), .max_block_bytes = usize(4096) };
    }
    return {};
}

struct MemoryArea {
    SharedPoolAllocator pool;
    SharedAllocator     allocator = SharedAllocator::make(pool.clone());

    MemoryArea(UiMemoryKind kind, const SharedHeap& heap)
        : pool(heap.try_make_pool(pool_options(kind, heap.page_size()), cache_options(kind))
                   .unwrap()) {}
};

auto memory_slot(UiMemoryKind kind) -> const rstd::sync::OnceLock<MemoryArea>& {
    switch (kind) {
    case UiMemoryKind::Store: {
        static const rstd::sync::OnceLock<MemoryArea> store;
        return store;
    }
    case UiMemoryKind::WebSocket: {
        static const rstd::sync::OnceLock<MemoryArea> websocket;
        return websocket;
    }
    }
    rstd::panic("invalid Qcm UI memory area");
}
} // namespace

auto ui_memory_allocator(UiMemoryKind kind) -> rstd::alloc::SharedAllocator {
    return memory_slot(kind)
        .get_or_init([kind] {
            const auto heap = vui::try_memory_heap().unwrap();
            return MemoryArea(kind, heap);
        })
        ->allocator.clone();
}

auto ui_memory_pool_snapshot(UiMemoryKind kind) -> Option<PoolSnapshot> {
    return memory_slot(kind).get().map([](auto area) {
        return area->pool.snapshot();
    });
}

auto ui_memory_stats() -> UiMemoryStats {
    auto read_pool = [](UiMemoryKind kind) -> Option<PoolStatistics> {
        auto area = memory_slot(kind).get();
        return area.map([](auto value) {
            return value->pool.statistics();
        });
    };
    return { read_pool(UiMemoryKind::Store), read_pool(UiMemoryKind::WebSocket) };
}
} // namespace qcm::vui_ui
