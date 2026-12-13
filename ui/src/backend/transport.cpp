module qcm.vui_ui;
import :backend.transport;
import :memory;
import liproto;
import ncrequest;
import qcm.protocol.wire;
import rstd;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::async::JoinHandle;
using rstd::async::RuntimeHandle;
using rstd::bytes::Bytes;
using rstd::sync::Arc;
using rstd::sync::Mutex;

namespace qcm::vui_ui
{
namespace
{
namespace lf    = lifetchto;
namespace wire  = qcm::protocol::wire;
using Event     = BackendTransportEvent;
using Socket    = ncrequest::WebSocketConnection;
using Admission = Result<bool, String>;

constexpr usize frame_bytes { 64 * 1024 * 1024 };
constexpr usize receive_messages { 64 };
constexpr usize receive_bytes { 64 * 1024 * 1024 };
constexpr usize send_messages { 256 };
constexpr usize send_bytes { 16 * 1024 * 1024 };
constexpr usize engine_bytes { 256 * 1024 * 1024 };

auto describe(const ncrequest::WebSocketConnectFailure& failure) -> String {
    if (failure.transport) return rstd::format("{}", *failure.transport);
    if (failure.admission) return rstd::format("{}", *failure.admission);
    if (failure.connection) return rstd::format("{}", *failure.connection);
    if (failure.handshake) return rstd::format("{}", *failure.handshake);
    if (failure.upgrade) {
        if (failure.upgrade->transport) return rstd::format("{}", *failure.upgrade->transport);
        if (failure.upgrade->response)
            return rstd::format("Backend WebSocket upgrade rejected: HTTP {}",
                                failure.upgrade->response->status.value());
    }
    return "Backend WebSocket upgrade failed"_Str;
}

auto describe(const Socket& socket, const ncrequest::WebSocketError& error) -> String {
    auto status = socket.failure();
    if (status && status->diagnostic)
        return rstd::format("{}: {}", *status, status->diagnostic->message);
    return rstd::format("{}", error);
}

auto next_binary(const Socket& socket) -> coro<Result<Option<Bytes>, String>> {
    for (;;) {
        auto item    = socket.receive();
        auto message = co_await item.message();
        if (message.is_err()) {
            auto error = rstd::move(message).unwrap_err();
            if (error == ncrequest::WebSocketError::Closed) co_return Ok(None<Bytes>());
            co_return Err(describe(socket, error));
        }
        if (message->kind == liwebsocketo::Kind::Pong) continue;
        if (message->kind != liwebsocketo::Kind::Binary)
            co_return Err("Expected a binary backend message"_Str);
        co_return Ok(Some(rstd::move(message).unwrap().data));
    }
}

auto handshake(const Socket& socket, String activation_token) -> coro<Admission> {
    {
        auto test_req                = make_wire_box<wire::M_TestReq>();
        test_req->f_ui_client        = true;
        test_req->f_activation_token = wire_text(activation_token.as_str());
        wire::M_QcmMessage request;
        request.f_id               = BackendTransport::admission_id;
        request.f_type             = i32(static_cast<int>(wire::E_MessageType::v_TEST_REQ));
        request.f_protocol_version = qcm::protocol::version;
        request.o_payload =
            Some(wire::M_QcmMessage::C_o_payload::make_test_req(rstd::move(test_req)));
        auto encoded =
            qcm::protocol::encode_bytes_in(request, ui_memory_allocator(UiMemoryKind::WebSocket));
        if (encoded.is_err()) co_return Err("Could not encode backend UI admission request"_Str);
        auto pending = socket.send({ liwebsocketo::Kind::Binary, rstd::move(encoded).unwrap() });
        if (pending.is_err()) co_return Err(describe(socket, pending.unwrap_err().error));
        auto written = co_await pending->written();
        if (written.is_err()) co_return Err(describe(socket, written.unwrap_err()));
    }

    auto reply = co_await next_binary(socket);
    if (reply.is_err()) co_return Err(rstd::move(reply).unwrap_err());
    if (reply->is_none()) co_return Err("Backend disconnected before UI admission"_Str);
    auto decoded = liproto::decode_in<wire::M_QcmMessage>(
        (**reply).as_slice(), ui_memory_allocator(UiMemoryKind::WebSocket));
    if (decoded.is_err() || decoded->f_protocol_version != qcm::protocol::version)
        co_return Err("Incompatible backend UI admission response"_Str);
    if (decoded->f_id != BackendTransport::admission_id ||
        decoded->f_type != i32(static_cast<int>(wire::E_MessageType::v_TEST_RSP)) ||
        ! decoded->o_payload || ! decoded->o_payload->is_test_rsp())
        co_return Err("Expected the backend UI admission response"_Str);
    const auto& accepted = decoded->o_payload->as_test_rsp()->f_ui_accepted;
    if (! accepted) co_return Err("Backend UI admission response is missing ui_accepted"_Str);
    co_return Ok(*accepted);
}

auto keep_send(ncrequest::PendingSend pending) -> coro<void> {
    // The connection reports failed writes through receive(); keep the receipt alive until written.
    (void)co_await pending.written();
}

void check_cleanup(Event& terminal, lf::CleanupReport report) {
    if (terminal.is_Closed() && ! report.errors.is_empty())
        terminal = Event::Error(rstd::move(report.errors[usize()].message));
}
} // namespace

struct BackendTransport::State {
    static auto run(Arc<State>, RuntimeHandle, lihttpto::Url, String activation_token)
        -> coro<void>;
    static auto run_socket(Arc<State>, Arc<ncrequest::Session>, lihttpto::Url,
                           String activation_token) -> coro<Event>;

    struct Fields {
        WireVector<Event>               inbox { websocket_allocator() };
        usize                           messages {}, bytes {};
        Option<Wake>                    wake;
        Option<Admission>               admission;
        Option<Arc<ncrequest::Session>> opening;
        Option<Arc<Socket>>             socket;
        WireVector<JoinHandle<void>>    sends { websocket_allocator() };
        bool                            retired {}, finished {}, receive_waiting {};
    };

    Mutex<Fields> fields;
    lf::Event     admission_changed;
    lf::Event     inbox_drained;
    lf::Event     completed;

    explicit State(Option<Wake> wake): fields(Fields { .wake = rstd::move(wake) }) {}

    void publish(Fields& f, Event event) const {
        if (f.retired) return;
        const bool was_empty = f.inbox.is_empty();
        f.inbox.push(rstd::move(event));
        if (was_empty && f.wake) (**f.wake)();
    }

    auto resolve_admission(Admission outcome) const -> bool {
        {
            auto f = fields.lock().unwrap();
            if (f->admission) return false;
            f->admission = Some(rstd::move(outcome));
            if (f->admission->is_ok())
                publish(*f, **f->admission ? Event::Admitted() : Event::Rejected());
        }
        admission_changed.notify();
        return true;
    }

    auto admission_error(String message) const -> Event {
        (void)resolve_admission(Err(message.clone()));
        return Event::Error(rstd::move(message));
    }

    static auto wait_admission(Option<Arc<State>> owner) -> coro<Admission> {
        if (! owner) co_return Err("Backend disconnected"_Str);
        const auto& state = *owner;
        for (;;) {
            auto changed = state->admission_changed.listen();
            {
                auto f = state->fields.lock().unwrap();
                if (f->admission) {
                    const auto& result = *f->admission;
                    if (result.is_err()) co_return Err(result.as_ref().unwrap_err().clone());
                    co_return Ok(*result);
                }
            }
            co_await rstd::move(changed);
        }
    }

    void retire() const {
        bool notify_admission {};
        {
            auto f = fields.lock().unwrap();
            if (rstd::exchange(f->retired, true)) return;
            f->inbox.clear();
            if (! f->admission) {
                f->admission = Some<Admission>(Err("Backend disconnected before UI admission"_Str));
                notify_admission = true;
            }
            if (f->socket)
                (void)(*f->socket)->request_close();
            else if (f->opening)
                (*f->opening)->request_close();
        }
        inbox_drained.notify();
        if (notify_admission) admission_changed.notify();
    }

    auto receive(const Socket& socket) const -> coro<Event> {
        for (;;) {
            auto message = co_await next_binary(socket);
            if (message.is_err()) co_return Event::Error(rstd::move(message).unwrap_err());
            if (message->is_none()) co_return Event::Closed();
            const auto size = (**message).len();
            if (size > receive_bytes)
                co_return Event::Error("Backend message exceeds the inbox byte limit"_Str);
            for (;;) {
                Option<lf::EventWait> space;
                {
                    auto f = fields.lock().unwrap();
                    if (f->retired) co_return Event::Closed();
                    if (f->messages < receive_messages && size <= receive_bytes - f->bytes) {
                        ++f->messages;
                        f->bytes += size;
                        publish(*f, Event::Binary(rstd::move(**message)));
                        break;
                    }
                    // Subscribe before the consumer can drain, without holding its lock while
                    // waiting.
                    space              = Some(inbox_drained.listen());
                    f->receive_waiting = true;
                }
                co_await rstd::move(space).unwrap();
            }
        }
    }
};

auto BackendTransport::State::run_socket(Arc<State> state, Arc<ncrequest::Session> session,
                                         lihttpto::Url target, String activation_token)
    -> coro<Event> {
    {
        auto f = state->fields.lock().unwrap();
        if (f->retired) co_return Event::Closed();
        f->opening = Some(session.clone());
    }
    ncrequest::WebSocketOptions options;
    options.limits.frame_bytes   = frame_bytes;
    options.limits.message_bytes = frame_bytes;
    options.receive_messages     = receive_messages;
    options.receive_bytes        = receive_bytes;
    options.send_messages        = send_messages;
    options.send_bytes           = send_bytes;
    // Keep the native upgrade and close deadlines, but do not time out an idle IPC connection.
    options.upgrade.duplex.total_timeout = Some(lf::http::TotalTimeout::disabled());
    auto opened =
        co_await Socket::connect(session.clone(), { rstd::move(target), {} }, {}, {}, options);
    if (opened.is_err()) {
        state->fields.lock().unwrap()->opening = None();
        co_return state->admission_error(describe(opened.unwrap_err()));
    }
    auto       socket = Arc<Socket>::make_in(websocket_allocator(), rstd::move(opened).unwrap());
    const bool active = [&] {
        auto f     = state->fields.lock().unwrap();
        f->opening = None();
        if (f->retired) {
            (void)socket->request_close();
            return false;
        }
        f->socket = Some(socket.clone());
        return true;
    }();
    auto terminal = Event::Closed();
    if (active) {
        auto admission = co_await rstd::async::timeout(
            rstd::async::into_future(handshake(*socket, rstd::move(activation_token))),
            admission_timeout);
        if (admission.is_err())
            terminal = state->admission_error("Backend UI admission timed out"_Str);
        else if (admission->is_err())
            terminal = state->admission_error(rstd::move(*admission).unwrap_err());
        else if (state->resolve_admission(Ok(**admission)) && **admission)
            terminal = co_await state->receive(*socket);
    }
    auto sends = [&] {
        auto f    = state->fields.lock().unwrap();
        f->socket = None();
        return rstd::exchange(f->sends,
                              WireVector<JoinHandle<void>>::make_in(websocket_allocator()));
    }();
    check_cleanup(terminal, co_await socket->shutdown());
    for (auto& send : sends) (void)co_await rstd::move(send);
    co_return terminal;
}

auto BackendTransport::State::run(Arc<State> state, RuntimeHandle runtime, lihttpto::Url target,
                                  String activation_token) -> coro<void> {
    lf::EngineOptions limits;
    limits.limits.bytes     = engine_bytes;
    limits.limits.resources = send_messages + usize(32);
    auto made_engine        = lf::Engine::make(rstd::move(runtime), limits);
    auto terminal           = Event::Closed();
    if (made_engine.is_err()) {
        terminal = state->admission_error(rstd::format("{}", made_engine.unwrap_err()));
    } else {
        auto                       engine = rstd::move(made_engine).unwrap();
        lf::http::TransportOptions transport;
        transport.proxy = lf::http::ProxyOptions::disabled();
        ncrequest::SessionOptions options;
        options.buffer_allocator = ui_memory_allocator(UiMemoryKind::WebSocket);
        auto backend             = lf::http::NativeBackend::make(
            engine.resources(), rstd::move(transport), options.buffer_allocator.clone());
        if (backend.is_err()) {
            terminal = state->admission_error(rstd::format("{}", backend.unwrap_err()));
        } else {
            auto made_session = ncrequest::Session::from_http_backend(
                engine.handle(), lf::http::BackendBinding::Owned(backend->backend()), options);
            if (made_session.is_err()) {
                terminal = state->admission_error(rstd::format("{}", made_session.unwrap_err()));
            } else {
                auto session = rstd::move(made_session).unwrap();
                terminal     = co_await run_socket(state.clone(),
                                                   session.clone(),
                                                   rstd::move(target),
                                                   rstd::move(activation_token));
                check_cleanup(terminal, co_await session->close());
            }
        }
        check_cleanup(terminal, co_await engine.close());
    }
    {
        auto f = state->fields.lock().unwrap();
        state->publish(*f, rstd::move(terminal));
        f->finished = true;
    }
    state->completed.notify();
}

BackendTransport::BackendTransport(Arc<State> state, RuntimeHandle runtime)
    : state_(rstd::move(state)), runtime_(rstd::move(runtime)) {}

BackendTransport::BackendTransport(BackendTransport&&) noexcept = default;

auto BackendTransport::operator=(BackendTransport&& other) noexcept -> BackendTransport& {
    if (this != &other) {
        if (state_) state_->retire();
        state_   = rstd::move(other.state_);
        runtime_ = rstd::move(other.runtime_);
    }
    return *this;
}

BackendTransport::~BackendTransport() {
    if (state_) state_->retire();
}

auto BackendTransport::open(RuntimeHandle runtime, u16 port, String activation_token,
                            Option<Wake> wake) -> Result<BackendTransport, String> {
    if (port == u16()) return Err("Invalid backend port"_Str);
    auto url    = rstd::format("http://127.0.0.1:{}/ws", port);
    auto parsed = lihttpto::Url::parse_http(url.as_str());
    if (parsed.is_err()) return Err("Invalid backend WebSocket URL"_Str);
    auto state = Arc<State>::make_in(websocket_allocator(), rstd::move(wake));
    (void)runtime.spawn_with([state  = state.clone(),
                              handle = runtime.clone(),
                              target = rstd::move(parsed).unwrap(),
                              token  = rstd::move(activation_token)]() mutable {
        return State::run(
            rstd::move(state), rstd::move(handle), rstd::move(target), rstd::move(token));
    });
    return Ok(BackendTransport(rstd::move(state), rstd::move(runtime)));
}

void BackendTransport::set_wake(Wake wake) {
    if (! state_) return;
    auto f = state_->fields.lock().unwrap();
    if (f->retired) return;
    f->wake = Some(rstd::move(wake));
    if (! f->inbox.is_empty()) (**f->wake)();
}

auto BackendTransport::wait_admission() -> coro<Result<bool, String>> {
    if (! state_) return State::wait_admission(None());
    return State::wait_admission(Some(state_.clone()));
}

auto BackendTransport::send(Bytes bytes) -> Result<empty, String> {
    if (! state_) return Err("Backend disconnected"_Str);
    auto f = state_->fields.lock().unwrap();
    if (f->retired || ! f->socket) return Err("Backend disconnected"_Str);
    if (! f->admission || f->admission->is_err() || ! **f->admission)
        return Err("Backend UI is not admitted"_Str);
    f->sends.retain([](const auto& send) {
        return ! send.is_finished();
    });
    if (f->sends.len() == send_messages) return Err("Backend send queue full"_Str);
    auto pending = (*f->socket)->send({ liwebsocketo::Kind::Binary, rstd::move(bytes) });
    if (pending.is_err()) return Err(rstd::format("{}", pending.unwrap_err().error));
    f->sends.push(runtime_.spawn_with([pending = rstd::move(pending).unwrap()]() mutable {
        return keep_send(rstd::move(pending));
    }));
    return Ok(empty {});
}

auto BackendTransport::drain() -> WireVector<BackendTransportEvent> {
    if (! state_) return {};
    WireVector<Event> events;
    bool              waiting {};
    {
        auto f      = state_->fields.lock().unwrap();
        f->messages = usize();
        f->bytes    = usize();
        events      = rstd::exchange(f->inbox, WireVector<Event>::make_in(websocket_allocator()));
        waiting     = rstd::exchange(f->receive_waiting, false);
    }
    if (waiting) state_->inbox_drained.notify();
    return events;
}

auto BackendTransport::wait_closed(Option<Arc<State>> owner) -> coro<void> {
    if (! owner) co_return;
    const auto& state = *owner;
    for (;;) {
        auto completed = state->completed.listen();
        if (state->fields.lock().unwrap()->finished) co_return;
        co_await rstd::move(completed);
    }
}

auto BackendTransport::close() -> coro<void> {
    if (! state_) return wait_closed(None());
    state_->retire();
    return wait_closed(Some(state_.clone()));
}
} // namespace qcm::vui_ui
