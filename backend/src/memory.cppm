export module qcm.backend:memory;
import rstd;

export namespace qcm::backend
{
enum class BackendMemoryKind
{
    WebSocket,
    Http,
    Resource
};

auto try_backend_memory_heap() -> rstd::Result<rstd::alloc::SharedHeap, rstd::alloc::AllocError>;
auto backend_memory_allocator(BackendMemoryKind kind) -> rstd::alloc::SharedAllocator;
} // namespace qcm::backend
