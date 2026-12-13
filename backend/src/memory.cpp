module qcm.backend;
import :memory;
import rstd;

namespace qcm::backend
{
namespace
{
using namespace rstd::alloc;
using namespace rstd::prelude;
using rstd::usize;
using MemorySlot = rstd::sync::OnceLock<SharedAllocator>;

auto memory_slot(BackendMemoryKind kind) -> const MemorySlot& {
    static const MemorySlot websocket;
    static const MemorySlot http;
    static const MemorySlot resource;

    switch (kind) {
    case BackendMemoryKind::WebSocket: return websocket;
    case BackendMemoryKind::Http: return http;
    case BackendMemoryKind::Resource: return resource;
    }
    rstd::panic("invalid Qcm backend memory area");
}
} // namespace

auto try_backend_memory_heap() -> Result<SharedHeap, AllocError> {
    static const rstd::sync::OnceLock<SharedHeap> heap;
    if (const auto existing = heap.get()) return Ok((*existing)->clone());
    auto created = SharedHeap::try_make();
    if (created.is_ok()) (void)heap.set(created.unwrap_unchecked());
    if (const auto existing = heap.get()) return Ok((*existing)->clone());
    return Err(AllocError {});
}

auto backend_memory_allocator(BackendMemoryKind kind) -> SharedAllocator {
    return memory_slot(kind)
        .get_or_init([] {
            const auto  heap = try_backend_memory_heap().unwrap();
            PoolOptions options { .retained_bytes         = usize(),
                                  .size_classes           = PoolSizeClasses::Fine,
                                  .target_blocks_per_slab = usize(16),
                                  .min_slab_bytes         = heap.page_size(),
                                  .slab_granularity       = heap.page_size() };
            auto        pool = heap.try_make_pool(options).unwrap();
            return SharedAllocator::try_make_in(heap.allocator(), rstd::move(pool)).unwrap();
        })
        ->clone();
}
} // namespace qcm::backend
