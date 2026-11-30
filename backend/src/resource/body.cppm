export module qcm.backend:resource.body;
export import :resource.error;
using rstd::async::coro;
using rstd::bytes::Bytes;
using rstd::sync::Arc;
using namespace rstd::prelude;

export namespace qcm::backend::resource_cache
{
struct ResourceBodySource {
    template<class Self, class = void>
    struct Api {
        using Trait = ResourceBodySource;
        auto next() -> coro<Result<Option<Bytes>, Error>> { return rstd::trait_call<0>(this); }
        auto close() -> coro<empty> { return rstd::trait_call<1>(this); }
        void cancel() { rstd::trait_call<2>(this); }
    };
    template<class T>
    using Funcs = rstd::TraitFuncs<&T::next, &T::close, &T::cancel>;
};
} // namespace qcm::backend::resource_cache

namespace qcm::backend::resource_cache
{
struct ResourceBodyControl;
} // namespace qcm::backend::resource_cache

export namespace qcm::backend::resource_cache
{
class ResourceBody {
    Option<Arc<ResourceBodyControl>> source_;

    auto owner() const -> Option<Arc<ResourceBodyControl>>;

public:
    ResourceBody() noexcept;
    explicit ResourceBody(Box<dyn<ResourceBodySource>> source);
    ResourceBody(const ResourceBody&)                    = delete;
    auto operator=(const ResourceBody&) -> ResourceBody& = delete;
    ResourceBody(ResourceBody&& other) noexcept;
    auto operator=(ResourceBody&& other) noexcept -> ResourceBody&;
    ~ResourceBody();
    static auto from_bytes(Bytes bytes) -> ResourceBody;

    // Capture ownership before the coroutine's first poll, not through this.
    auto next() -> coro<Result<Option<Bytes>, Error>>;
    auto collect() -> coro<Result<Bytes, Error>>;
    auto close() -> coro<empty>;
    void cancel();
};

template<class T>
auto resource_body(T source) -> ResourceBody {
    return ResourceBody(Box<dyn<ResourceBodySource>>::make(rstd::move(source)));
}
} // namespace qcm::backend::resource_cache
