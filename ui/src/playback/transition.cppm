export module qcm.vui_ui:playback.transition;
import rstd;
import vui;
import vui.compose;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::cmp::max;
using rstd::cmp::min;
using rstd::rc::Weak;
using namespace vui;
namespace cx = vui::compose;

namespace qcm::vui_ui
{
namespace
{
auto unit(Scalar value) -> Scalar { return max(Scalar(0), min(Scalar(1), value)); }

auto primary(const InputEvent& input) -> bool {
    return input.pointer_kind == PointerKind::Touch || input.button == PointerButton::Primary;
}
} // namespace

struct PlaybackDrag {
    PointerKey key;
    Scalar     initial {}, delta {};
    bool       captured {};
};

struct PlaybackTransitionState {
    cx::State<Scalar>      progress;
    cx::Action<void(bool)> change;
    cx::Action<void()>     back;
    Scalar                 travel {}, target {}, current {}, from {};
    Option<Serial>         start;
    Option<PlaybackDrag>   drag;
    PanRecognizer          pan { { .axis = PanAxis::Vertical } };
    VelocityTracker        velocity {};
    UiSession*             session {};
    MotionId               driver;

    auto attach(cx::BehaviorContext&, Weak<PlaybackTransitionState>)
        -> cx::ComposeResult<cx::EffectLease>;

    void request_settle() {
        start = None();
        if (session && current != target) (void)session->motion().request(driver);
    }

    void finish_drag() {
        if (! drag) return;
        const bool captured = drag->captured;
        velocity.remove(drag->key);
        drag = None();
        if (captured) request_settle();
    }

    auto observe(InputContext& context, const InputPacket& packet) -> InputDecision {
        const auto& input = packet.input;
        const auto  key   = context.pointer();
        if ((input.type == EventType::PointerDown || input.type == EventType::PointerUp) &&
            ! primary(input))
            return drag && drag->key == key ? InputDecision {} : InputDecision::reject();
        if (input.type == EventType::PointerDown) {
            if (drag || travel <= 0) return InputDecision::reject();
            drag = Some(PlaybackDrag { key });
        } else if (! drag || drag->key != key) {
            return InputDecision::reject();
        }
        if (input.type == EventType::PointerUp) drag->delta = pan.over_slop(key, input.position).y;
        auto decision = pan.observe(context, packet);
        if (input.type == EventType::PointerDown || input.type == EventType::PointerMove ||
            input.type == EventType::PointerUp)
            velocity.add(input);
        if (decision.state == InputDecisionState::Accept && ! drag->captured) {
            const auto delta = pan.over_slop(key, input.position).y;
            if ((current == 0 && delta > 0) || (current == 1 && delta < 0)) {
                cancel(context, CancelReason::Explicit);
                return InputDecision::reject();
            }
        }
        if (input.type == EventType::PointerUp && ! drag->captured) finish_drag();
        return decision;
    }

    void cancel(InputContext& context, CancelReason reason) {
        pan.cancel(context, reason);
        if (drag && drag->key == context.pointer()) finish_drag();
    }

    auto publish(Scalar value) -> Result<empty, MotionError> {
        if (value != current) {
            if (progress.set(value).is_err()) return Err(MotionError::Unavailable);
            current = value;
        }
        return Ok(empty {});
    }

    auto sample(MotionContext& clock) -> Result<MotionStatus, MotionError> {
        if ((drag && drag->captured) || current == target) return Ok(MotionStatus::Idle);
        const auto now = clock.now_ns();
        if (! start) {
            start = Some(Serial(now));
            from  = current;
        }
        constexpr Serial duration  = 300'000'000;
        const auto       remaining = 1 - unit(Scalar(now - *start) / Scalar(duration));
        const auto       value     = target + (from - target) * remaining * remaining * remaining;
        if (auto result = publish(value); result.is_err()) return Err(result.unwrap_err());
        if (remaining == 0 || current == target) return Ok(MotionStatus::Idle);
        if (auto tick = clock.request_tick(now + min(Serial(8'333'333), ~Serial {} - now));
            tick.is_err())
            return Err(tick.unwrap_err());
        return Ok(MotionStatus::Running);
    }

    void handle(EventContext& context, const RoutedEvent& event) {
        const auto& input = event.input;
        if (input.type == EventType::KeyDown &&
            (input.key == Key::Escape || input.key == Key::Cancel) && ! input.repeat &&
            target == 1 && event.phase != RoutePhase::Capture && ! context.default_prevented()) {
            back();
            context.prevent_default();
            context.stop_propagation();
            return;
        }
        const PointerKey key { input.device, input.pointer };
        if (event.target != event.current || ! drag || drag->key != key) return;
        switch (input.type) {
        case EventType::CaptureGained:
            drag->captured = true;
            drag->initial  = current;
            return;
        case EventType::PointerMove:
            if (! drag->captured) return;
            (void)publish(unit(drag->initial - pan.over_slop(key, input.position).y / travel));
            break;
        case EventType::PointerUp: {
            if (! primary(input) || ! drag->captured) return;
            (void)publish(unit(drag->initial - drag->delta / travel));
            const auto v    = velocity.velocity(key).unwrap_or(Point {}).y;
            const bool open = __builtin_fabs(v) >= 75 ? v < 0 : current > .5;
            finish_drag();
            if (open != bool(target)) change(open);
            break;
        }
        case EventType::PointerCancel:
        case EventType::CaptureLost: finish_drag(); return;
        default: return;
        }
        context.prevent_default();
        context.stop_propagation();
    }
};
} // namespace qcm::vui_ui

namespace rstd
{
using qcm::vui_ui::PlaybackTransitionState;
template<>
struct Impl<vui::Behavior, PlaybackTransitionState> : ImplBase<PlaybackTransitionState> {
    void handle(vui::EventContext& context, const vui::RoutedEvent& event) {
        self().handle(context, event);
    }
};
template<>
struct Impl<vui::InputParticipant, PlaybackTransitionState> : ImplBase<PlaybackTransitionState> {
    auto observe(vui::InputContext& context, const vui::InputPacket& packet) -> vui::InputDecision {
        return self().observe(context, packet);
    }
    void cancel(vui::InputContext& context, vui::CancelReason reason) {
        self().cancel(context, reason);
    }
};
template<>
struct Impl<vui::MotionDriver, PlaybackTransitionState> : ImplBase<PlaybackTransitionState> {
    auto sample(vui::MotionContext& context, vui::FrameTiming)
        -> Result<vui::MotionStatus, vui::MotionError> {
        return self().sample(context);
    }
};
} // namespace rstd

namespace qcm::vui_ui
{
auto PlaybackTransitionState::attach(cx::BehaviorContext&          context,
                                     Weak<PlaybackTransitionState> receiver)
    -> cx::ComposeResult<cx::EffectLease> {
    auto participant = context.session().input().arena().bind(context.target(), receiver);
    if (participant.is_err()) {
        auto error  = cx::ComposeError(cx::ComposeStage::Input);
        error.input = Some(participant.unwrap_err());
        return Err(rstd::move(error));
    }
    auto motion = context.session().motion().bind(receiver);
    if (motion.is_err())
        return Err(cx::ComposeError(cx::ComposeStage::Effect, Some(UiError::Limit)));
    session = &context.session();
    driver  = motion->id;
    request_settle();
    return Ok(cx::EffectLease(
        [input = rstd::move(*participant).binding, clock = rstd::move(*motion).binding]() mutable {
            input.disconnect();
            clock.disconnect();
        }));
}

namespace
{
struct PlaybackTransition {
    using Node = PlaybackTransitionState;
    cx::State<Scalar>      progress;
    cx::Action<void(bool)> change;
    cx::Action<void()>     back;
    Scalar                 travel, target, value;

    auto create() const -> cx::ComposeResult<Node> {
        return Ok(Node { .progress = progress,
                         .change   = change,
                         .back     = back,
                         .travel   = travel,
                         .target   = target,
                         .current  = value });
    }

    auto update(Node& state, cx::BehaviorContext&) const -> cx::ComposeResult<empty> {
        state.change = change;
        state.back   = back;
        if (state.target != target || state.travel != travel) {
            state.target = target;
            state.travel = travel;
            state.finish_drag();
            state.request_settle();
        }
        return Ok(empty {});
    }
};
} // namespace

export [[vui::compose]]
auto playback_transition(Size size, Rect closed, bool open, cx::Content mini, cx::Content player,
                         cx::Action<void(bool)> change, cx::Action<void()> back) -> cx::Element {
    const auto progress  = cx::state(Scalar(open));
    const auto value     = progress.get();
    const bool at_open   = open && value == 1;
    const bool at_closed = ! open && value == 0;
    const bool show_mini = value < .5;
    const auto position  = closed.y * (1 - value);

    Vec<cx::Element> children;
    if (value > 0 || open) {
        children.push(cx::native(LayoutKind::Leaf)
                          .key(cx::Key { "playback-input-blocker"_str })
                          .width(size.width)
                          .height(size.height));
        auto page = cx::focus_group(player.compose(cx::Key { "player"_str }));
        children.push(cx::with_semantics(cx::Stack { rstd::move(page) }
                                             .key(cx::Key { "playback-expanded"_str })
                                             .style(NodeStyleBuilder {}
                                                        .width(size.width)
                                                        .height(size.height)
                                                        .transform({ .ty = position })
                                                        .visible(value > 0)
                                                        .opacity(value)
                                                        .enabled(at_open)
                                                        .hit_test_visible(at_open)
                                                        .build()),
                                         { .exclude_subtree = ! at_open }));
    }
    const auto width = closed.width + (size.width - closed.width) * value;
    children.push(cx::with_semantics(
        cx::Stack { mini.compose(cx::Key { "mini"_str }) }
            .key(cx::Key { "playback-collapsed"_str })
            .style(NodeStyleBuilder {}
                       .width(width)
                       .height(closed.height)
                       .transform({ .tx = closed.x * (1 - value), .ty = position })
                       .visible(show_mini)
                       .opacity(max(Scalar(0), 1 - 2 * value))
                       .hit_self(false)
                       .enabled(at_closed)
                       .hit_test_visible(at_closed)
                       .build()),
        { .exclude_subtree = ! at_closed }));
    return cx::stack(rstd::move(children))
        .style(NodeStyleBuilder {}
                   .width(size.width)
                   .height(size.height)
                   .hit_self(false)
                   .clip({ true, { 0, 0, size.width, size.height }, 0 })
                   .build())
        .behavior(PlaybackTransition { progress, change, back, closed.y, Scalar(open), value });
}
} // namespace qcm::vui_ui
