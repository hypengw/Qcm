module;
#include <rstd/macro.hpp>
module qcm.backend;
import :memory;
import :session;
import :protocol.message;
import qcm.protocol.wire;
using qcm::protocol::make_wire_text;
using qcm::protocol::make_wire_box;
using rstd::tuple;
using rstd::async::coro;
using rstd::async::mpsc::channel;
using rstd::async::mpsc::Receiver;
using rstd::async::mpsc::Sender;
using rstd::bytes::Bytes;
using rstd::sync::Arc;
using namespace rstd::prelude;

namespace qcm::backend
{
SessionSlot::SessionSlot(tuple<Sender<SessionFrame>, Receiver<SessionFrame>> channel)
    : sender_(rstd::move(channel.get<0>())), receiver_(rstd::move(channel.get<1>())) {}

auto SessionSlot::push_owned(Sender<SessionFrame> sender, SessionFrame frame)
    -> coro<rstd::io::Result<empty>> {
    rstd_co_try(
        co_await sender.send(rstd::move(frame)),
        rstd::io::Error::from_kind(rstd::io::ErrorKind { rstd::io::ErrorKind::BrokenPipe }));
    co_return Ok(empty {});
}

SessionSlot::SessionSlot(usize capacity): SessionSlot(channel<SessionFrame>(capacity)) {}

auto SessionSlot::make() -> Option<Arc<SessionSlot>> {
    return Some(Arc<SessionSlot>::make(usize(256)));
}

auto SessionSlot::push(Bytes frame) const -> coro<rstd::io::Result<empty>> {
    return send(SessionFrame { liwebsocketo::Kind::Binary, rstd::move(frame) });
}

auto SessionSlot::send(SessionFrame frame) const -> coro<rstd::io::Result<empty>> {
    return push_owned(sender_.clone(), rstd::move(frame));
}

auto SessionSlot::recv() const -> coro<Option<SessionFrame>> { return receiver_.recv(); }

void SessionSlot::close() const {
    protocol_->close();
    receiver_.close();
}

SessionRegistry::Active::Active(u64 id, Arc<SessionSlot> slot,
                                tuple<Sender<Bytes>, Receiver<Bytes>> channel)
    : id(id),
      slot(rstd::move(slot)),
      events(rstd::move(channel.get<0>())),
      incoming(rstd::move(channel.get<1>())) {}

auto SessionRegistry::publish(Sender<Bytes> sender, Bytes frame) -> coro<rstd::io::Result<empty>> {
    rstd_co_try(
        co_await sender.send(rstd::move(frame)),
        rstd::io::Error::from_kind(rstd::io::ErrorKind { rstd::io::ErrorKind::BrokenPipe }));
    co_return Ok(empty {});
}

auto SessionRegistry::ignored() -> coro<rstd::io::Result<empty>> { co_return Ok(empty {}); }

auto SessionRegistry::add(Arc<SessionSlot> slot) const -> Option<u64> {
    auto state = state_.lock().unwrap();
    if (state->active.is_some()) return None();
    auto id       = state->next_id++;
    state->active = Some(Arc<Active>::make(id, rstd::move(slot), channel<Bytes>(usize(1024))));
    return Some(id);
}

void SessionRegistry::remove(u64 id) const {
    Option<Arc<Active>> active;
    {
        auto state = state_.lock().unwrap();
        if (state->active.is_none() || (*state->active)->id != id) return;
        active            = state->active.take();
        state->activation = None();
    }
    (*active)->slot->close();
    (*active)->incoming.close();
}

auto SessionRegistry::activate_ui(String token) const -> coro<rstd::io::Result<empty>> {
    {
        auto state = state_.lock().unwrap();
        if (! token.is_empty() || state->activation.is_none())
            state->activation = Some(rstd::move(token));
    }
    co_return co_await flush_ui_activation();
}

auto SessionRegistry::flush_ui_activation() const -> coro<rstd::io::Result<empty>> {
    String                   activation;
    Option<Arc<SessionSlot>> slot;
    {
        auto state = state_.lock().unwrap();
        if (state->activation.is_none() || state->active.is_none() ||
            ! (*state->active)->slot->protocol()->ready())
            co_return Ok(empty {});
        activation = state->activation.take().unwrap();
        slot       = Some((*state->active)->slot.clone());
    }
    auto request                = make_wire_box<p_qcm::p_msg::M_PlayerUiMsg>();
    request->f_raise            = true;
    request->f_activation_token = make_wire_text(activation);
    auto encoded = rstd_co_try(qcm::protocol::encode_bytes_in(
                                    qcm_message(i32(), rstd::move(request)),
                                    backend_memory_allocator(BackendMemoryKind::WebSocket)),
                                [](auto error) {
                                   return rstd::io::Error::with_source(
                                       rstd::io::ErrorKind { rstd::io::ErrorKind::InvalidData },
                                       Box<dyn<rstd::error::Error>>::make(rstd::move(error)));
                               });
    co_return co_await (*slot)->push(rstd::move(encoded));
}

auto SessionRegistry::broadcast(Bytes frame) const -> coro<rstd::io::Result<empty>> {
    auto state = state_.lock().unwrap();
    if (state->active.is_none() || ! (*state->active)->slot->protocol()->ready()) return ignored();
    return publish((*state->active)->events.clone(), rstd::move(frame));
}

auto SessionRegistry::dispatch(u64 id) const -> coro<rstd::io::Result<empty>> {
    Option<Arc<Active>> active;
    {
        auto state = state_.lock().unwrap();
        if (state->active.is_none() || (*state->active)->id != id) co_return Ok(empty {});
        active = Some((*state->active).clone());
    }
    for (;;) {
        auto event = co_await (*active)->incoming.recv();
        if (event.is_none()) co_return Ok(empty {});
        rstd_co_try(co_await (*active)->slot->push(rstd::move(*event)));
    }
}
} // namespace qcm::backend
