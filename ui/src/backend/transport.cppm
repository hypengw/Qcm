module;
#include <rstd/enum.hpp>

export module qcm.vui_ui:backend.transport;
import :memory;
import rstd;

using namespace rstd::prelude;
using rstd::async::RuntimeHandle;
using rstd::bytes::Bytes;
using rstd::sync::Arc;
using rstd::time::Duration;

export namespace qcm::vui_ui
{
class BackendTransportEvent {
    RSTD_ENUM(BackendTransportEvent, (Admitted), (Rejected), (Binary, (Bytes bytes;)),
              (Error, (String message;)), (Closed))
};

class BackendTransport {
    struct State;
    Arc<State>    state_;
    RuntimeHandle runtime_;

public:
    using Wake = Box<rstd::dyn<Fn<void()>>, rstd::alloc::SharedAllocator>;
    static constexpr i32  admission_id { 1 };
    static constexpr auto admission_timeout = Duration::from_secs(u64(10));

    BackendTransport(BackendTransport&&) noexcept;
    BackendTransport(const BackendTransport&) = delete;
    auto operator=(BackendTransport&&) noexcept -> BackendTransport&;
    ~BackendTransport();

    // The runtime and set_wake() may call Wake. It must only enqueue a wake.
    static auto open(RuntimeHandle, u16 port, String activation_token, Option<Wake> wake = {})
        -> Result<BackendTransport, String>;
    template<class F>
        requires requires(F& wake) { wake(); }
    static auto make_wake(F&& wake) -> Wake {
        return Wake::make_in(websocket_allocator(), rstd::forward<F>(wake));
    }

    template<class F>
        requires requires(F& wake) { wake(); }
    static auto open(RuntimeHandle runtime, u16 port, String activation_token, F wake)
        -> Result<BackendTransport, String> {
        return open(rstd::move(runtime),
                    port,
                    rstd::move(activation_token),
                    Some(make_wake(rstd::move(wake))));
    }

    void set_wake(Wake);
    // Reports the handshake outcome without draining the inbox.
    auto wait_admission() -> coro<Result<bool, String>>;
    // Call on the owner. Success means queued, not written.
    auto send(Bytes) -> Result<empty, String>;
    auto drain() -> WireVector<BackendTransportEvent>;
    // Stops delivery immediately. Await cleanup on a live runtime before replacing the connection.
    auto close() -> coro<void>;

private:
    BackendTransport(Arc<State>, RuntimeHandle);
    static auto wait_closed(Option<Arc<State>>) -> coro<void>;
};
} // namespace qcm::vui_ui
