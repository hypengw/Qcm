export module qcm.vui_ui:components.nav_edge_back;
import rstd;
import vui.compose;

using namespace rstd::prelude;
using namespace rstd::literals;
using namespace vui;
using rstd::cmp::max;
using rstd::cmp::min;
using rstd::rc::make_rc;
using rstd::rc::Rc;
using rstd::rc::Weak;
namespace cx = vui::compose;

namespace qcm::vui_ui::nav_edge_detail
{
struct CurrentPage {
    Serial        token;
    cx::PageScope page;
};

struct Registration {
    Serial              id { new_session() };
    Option<CurrentPage> current;
};
} // namespace qcm::vui_ui::nav_edge_detail

export namespace qcm::vui_ui
{
class NavEdgeBack;

auto nav_edge_back_decorator(const NavEdgeBack& adapter) -> cx::PageDecorator;

// Use one adapter per nav_display and keep this wrapper outside its transition layers.
auto nav_edge_back(const NavEdgeBack& adapter, Scalar width, bool mirrored, cx::Element content,
                   source_location source = source_location::current()) -> cx::Element;

class NavEdgeBack {
    Rc<nav_edge_detail::Registration> registration_ { make_rc<nav_edge_detail::Registration>() };

    friend auto nav_edge_back_decorator(const NavEdgeBack&) -> cx::PageDecorator;
    friend auto nav_edge_back(const NavEdgeBack&, Scalar, bool, cx::Element, source_location)
        -> cx::Element;

public:
    // None means no committed current page. Only Some(false) bubbles to the caller.
    auto request_back(cx::BackSource source) const -> Option<bool> {
        const auto& current = registration_->current;
        return current ? Some(current->page.request_back(source)) : None<bool>();
    }
};
} // namespace qcm::vui_ui

namespace qcm::vui_ui::nav_edge_detail
{
constexpr Scalar         edge_width  = 24;
constexpr Scalar         fling       = .7;
constexpr cx::BackSource back_source = cx::BackSource::EdgeGesture;
constexpr PanOptions     horizontal_pan { .axis = PanAxis::Horizontal };

auto primary(const InputEvent& input) -> bool {
    return input.button == PointerButton::Primary || input.pointer_kind == PointerKind::Touch;
}

struct Contact {
    PointerKey                               key;
    Serial                                   registration;
    Transform                                to_local;
    Scalar                                   origin;
    Scalar                                   delta {}, up_delta {}, progress {};
    bool                                     accepted {}, captured {};
    Option<cx::BackGesture>                  gesture;
    Option<cx::Action<bool(cx::BackSource)>> fallback;
};

struct Receiver {
    Rc<Registration> registration;
    Scalar           width;
    bool             mirrored;
    UiId             node;
    PanRecognizer    pan { horizontal_pan };
    VelocityTracker  velocity {};
    Option<Contact>  drag;

    auto attach(cx::BehaviorContext&, Weak<Receiver>) -> cx::ComposeResult<cx::EffectLease>;

    auto direction() const -> Scalar { return mirrored ? -1 : 1; }

    void clear() {
        if (drag) velocity.remove(drag->key);
        drag = None();
        pan  = PanRecognizer { horizontal_pan };
    }

    auto start(const InputSnapshot& snapshot, PointerKey key, Point position) -> bool {
        if (! registration->current) return false;
        const auto bounds     = snapshot.layout_rect(node);
        const auto to_surface = snapshot.content_to_surface(node);
        const auto to_local   = to_surface ? to_surface->inverse() : None<Transform>();
        if (! bounds || ! to_local) return false;
        const auto local     = to_local->map(position);
        const auto from_edge = mirrored ? bounds->width - local.x : local.x;
        if (! finite(local.x) || ! finite(local.y) || local.x < 0 || local.x > bounds->width ||
            local.y < 0 || local.y >= bounds->height || from_edge > edge_width)
            return false;
        drag = Some(Contact { key, registration->current->token, *to_local, local.x });
        return true;
    }

    auto accept() -> bool {
        if (drag->accepted) return true;
        const auto& current = registration->current;
        if (! current || drag->registration != current->token) return false;
        auto gesture = current->page.begin_back(back_source);
        if (gesture) {
            drag->gesture = Some(rstd::move(gesture).unwrap());
        } else {
            switch (gesture.unwrap_err()) {
            case cx::BackInputError::NoPreview:
                drag->fallback = Some(cx::Action<bool(cx::BackSource)>(current->page.request_back));
                break;
            case cx::BackInputError::Blocked:
            case cx::BackInputError::Busy: break;
            default: return false;
            }
        }
        drag->accepted = true;
        return true;
    }

    auto observe(InputContext& context, const InputPacket& packet) -> InputDecision {
        const auto& event = packet.input;
        const auto  key   = context.pointer();
        if (event.type == EventType::PointerDown) {
            if (drag) return drag->key == key ? InputDecision {} : InputDecision::reject();
            if (! primary(event) || ! start(context.snapshot(), key, event.position))
                return InputDecision::reject();
        } else if (! drag || drag->key != key) {
            return InputDecision::reject();
        } else if (event.type == EventType::PointerUp && ! primary(event)) {
            return {};
        }

        const auto local = drag->to_local.map(event.position);
        if (event.type == EventType::PointerUp)
            drag->up_delta = direction() * pan.over_slop(key, local).x;
        const InputEvent sample {
            .type = event.type, .pointer = event.pointer, .position = local, .device = event.device
        };
        auto decision = pan.observe(context, { sample, packet.target });
        if (event.type == EventType::PointerDown || event.type == EventType::PointerMove ||
            event.type == EventType::PointerUp)
            velocity.add(event);
        if ((decision.state == InputDecisionState::Accept && ! drag->captured &&
             (direction() * (local.x - drag->origin) <= 0 || ! accept())) ||
            ((event.type == EventType::PointerUp || event.type == EventType::PointerCancel) &&
             ! drag->captured)) {
            clear();
            return InputDecision::reject();
        }
        return decision;
    }

    void cancel(InputContext& context, CancelReason) {
        if (drag && drag->key == context.pointer()) clear();
    }

    void move(Scalar delta) {
        const auto previous = rstd::exchange(drag->delta, delta);
        drag->progress =
            min(Scalar(1), max(Scalar(0), drag->progress + (delta - previous) / width));
        if (drag->gesture && drag->gesture->seek(drag->progress).is_err()) drag->gesture = None();
    }

    void finish() {
        move(drag->up_delta);
        const auto vector = drag->to_local.map(velocity.velocity(drag->key).unwrap_or(Point {}));
        auto       speed  = direction() * (vector.x - drag->to_local.map({}).x) / width;
        if (! finite(speed)) speed = 0;
        const bool commit = speed > fling || (speed >= -fling && drag->progress > .5);
        speed             = min(Scalar(8), max(Scalar(-8), speed));
        if (drag->gesture) {
            if (commit)
                (void)drag->gesture->commit(speed);
            else
                (void)drag->gesture->cancel(speed);
        } else if (commit && drag->fallback && registration->current &&
                   registration->current->token == drag->registration) {
            (void)(*drag->fallback)(back_source);
        }
        clear();
    }

    void handle(EventContext& context, const RoutedEvent& event) {
        const auto& input = event.input;
        if (! drag) return;
        if (drag->captured && input.type == EventType::KeyDown && ! input.repeat &&
            (input.key == Key::Escape || input.key == Key::Cancel)) {
            drag->gesture  = None();
            drag->fallback = None();
        } else {
            if (event.target != event.current ||
                drag->key != PointerKey { input.device, input.pointer })
                return;
            switch (input.type) {
            case EventType::CaptureGained: drag->captured = true; return;
            case EventType::PointerMove:
                if (! drag->captured) return;
                move(direction() * pan.over_slop(drag->key, drag->to_local.map(input.position)).x);
                break;
            case EventType::PointerUp:
                if (! drag->captured || ! primary(input)) return;
                finish();
                break;
            case EventType::PointerCancel:
            case EventType::CaptureLost: clear(); return;
            default: return;
            }
        }
        context.prevent_default();
        context.stop_propagation();
    }
};
} // namespace qcm::vui_ui::nav_edge_detail

namespace rstd
{
using qcm::vui_ui::nav_edge_detail::Receiver;

template<>
struct Impl<vui::Behavior, Receiver> : ImplBase<Receiver> {
    void handle(vui::EventContext& context, const vui::RoutedEvent& event) {
        self().handle(context, event);
    }
};

template<>
struct Impl<vui::InputParticipant, Receiver> : ImplBase<Receiver> {
    auto observe(vui::InputContext& context, const vui::InputPacket& packet) -> vui::InputDecision {
        return self().observe(context, packet);
    }
    void cancel(vui::InputContext& context, vui::CancelReason reason) {
        self().cancel(context, reason);
    }
};
} // namespace rstd

namespace qcm::vui_ui
{
auto nav_edge_detail::Receiver::attach(cx::BehaviorContext& context, Weak<Receiver> receiver)
    -> cx::ComposeResult<cx::EffectLease> {
    auto bound = context.session().input().arena().bind(context.target(), receiver);
    if (bound.is_err()) {
        auto error  = cx::ComposeError(cx::ComposeStage::Input);
        error.input = Some(bound.unwrap_err());
        return Err(rstd::move(error));
    }
    node = context.target();
    return Ok(cx::EffectLease(
        [binding = rstd::move(bound).unwrap().binding, receiver = rstd::move(receiver)]() mutable {
            binding.disconnect();
            if (auto live = receiver.upgrade()) live->get()->clear();
        }));
}

namespace
{
struct EdgeBehavior {
    using Node = nav_edge_detail::Receiver;
    Rc<nav_edge_detail::Registration> registration;
    Scalar                            width;
    bool                              mirrored;

    auto create() const -> cx::ComposeResult<Node> {
        return Ok(Node { registration, width, mirrored });
    }

    auto update(Node& node, cx::BehaviorContext&) const -> cx::ComposeResult<empty> {
        if (node.registration.get() != registration.get() || node.width != width ||
            node.mirrored != mirrored) {
            node.clear();
            node.registration = registration;
            node.width        = width;
            node.mirrored     = mirrored;
        }
        return Ok(empty {});
    }
};
} // namespace

auto nav_edge_back_decorator(const NavEdgeBack& adapter) -> cx::PageDecorator {
    return { .wrap = cx::ContentFor<const cx::PageScope&, cx::Content> {
                 [registration = adapter.registration_](cx::CompositionContext& context,
                                                        const cx::PageScope&    page,
                                                        cx::Content             inner) {
                     if (page.phase == cx::PagePhase::Current) {
                         cx::require(context.effect(
                             cx::Key { 1 },
                             { cx::Key { registration->id }, cx::Key { page.id.value } },
                             [registration, page](cx::CommittedContext&) mutable {
                                 const auto token = new_session();
                                 registration.get()->current =
                                     Some(nav_edge_detail::CurrentPage { token, page });
                                 return cx::ComposeResult<cx::EffectLease>(
                                     Ok(cx::EffectLease([registration, token]() mutable {
                                         auto& current = registration.get()->current;
                                         if (current && current->token == token) current = None();
                                     })));
                             }));
                     }
                     return inner.compose(cx::Key { 2 });
                 } } };
}

auto nav_edge_back(const NavEdgeBack& adapter, Scalar width, bool mirrored, cx::Element content,
                   source_location source) -> cx::Element {
    cx::require(finite(width) && width >= 0, "invalid navigation edge gesture width"_str, source);
    auto host = cx::stack({ rstd::move(content) }, source);
    if (width == 0) return host;
    return rstd::move(host).behavior(EdgeBehavior { adapter.registration_, width, mirrored });
}
} // namespace qcm::vui_ui
