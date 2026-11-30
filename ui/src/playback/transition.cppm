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

struct PlaybackFocusMark {
    Option<UiId> target;
    Serial       mount {}, revision {};
    bool         may_clear {};

    static auto read(UiSession& session) -> PlaybackFocusMark {
        auto& input = session.input();
        auto  mark  = PlaybackFocusMark { input.focused(), 0, input.focus_revision() };
        if (mark.target) {
            if (const auto mount = session.document().mount_state(*mark.target); mount.is_ok())
                mark.mount = mount->generation;
        }
        return mark;
    }

    auto matches(const EventRouter& input, bool after_press = false) const -> bool {
        const auto now = input.focus_revision();
        return now == revision ||
               ((may_clear || after_press) && target && ! input.focused() && now - revision == 1);
    }

    void expect_layout_clear(EventRouter& input) {
        if (! target || input.focus_revision() != revision) return;
        const auto available = input.input_availability(*target);
        may_clear |= ! available.mounted || ! available.visible || ! available.enabled;
    }
};
struct PlaybackDrag {
    PointerKey                key;
    Scalar                    initial {}, delta {};
    bool                      captured {};
    Option<PlaybackFocusMark> press_focus;
};

struct PlaybackTransitionState {
    cx::State<Scalar>             progress;
    cx::Action<void(bool)>        change;
    cx::Action<void()>            back;
    Scalar                        travel {}, target {}, current {}, from {};
    cx::FocusRequester            page_focus;
    Option<Serial>                start;
    Option<PlaybackDrag>          drag;
    PanRecognizer                 pan { { .axis = PanAxis::Vertical } };
    VelocityTracker               velocity {};
    UiSession*                    session {};
    MotionId                      driver;
    Weak<PlaybackTransitionState> self;
    Option<PlaybackFocusMark>     return_focus, handoff;
    Serial                        focus_epoch {};
    bool                          at_open {}, at_closed { true }, lyrics_page {};

    auto attach(cx::BehaviorContext&, Weak<PlaybackTransitionState>)
        -> cx::ComposeResult<cx::EffectLease>;

    auto focus_in_page(const EventRouter& input) const -> bool {
        const auto page = page_focus.target();
        return page && input.focus_state(*page).has_focus;
    }

    auto apply_focus(bool enter, const Option<PlaybackFocusMark>& checkpoint) -> bool {
        auto& input = session->input();
        if (enter)
            return at_open && checkpoint && checkpoint->matches(input) &&
                   (! input.focused() || focus_in_page(input)) &&
                   page_focus.request_focus().is_ok();
        if (! at_closed || (drag && drag->captured)) return false;

        const auto origin = return_focus.take();
        handoff           = None();
        if (! origin || ! origin->target || ! checkpoint || input.focused() ||
            ! checkpoint->matches(input))
            return false;
        const auto available = input.input_availability(*origin->target);
        return available.mounted && available.mount_generation == origin->mount &&
               available.visible && available.enabled && available.window_focused &&
               input.request_focus(origin->target).is_ok();
    }

    void defer_focus(bool enter, Option<PlaybackFocusMark> checkpoint) {
        // Resolve against the synchronized input tree, and let intervening input win.
        (void)session->defer_idle([weak = self, epoch = focus_epoch, enter, checkpoint] {
            auto state = weak.upgrade();
            return state && (*state)->focus_epoch == epoch &&
                   state->get()->apply_focus(enter, checkpoint);
        });
    }

    void commit_focus(bool expanded, bool closed, bool lyrics) {
        auto& input = session->input();
        if (at_closed && ! closed && (! handoff || ! handoff->matches(input))) {
            return_focus = Some(PlaybackFocusMark::read(*session));
            handoff      = return_focus;
        }
        if (at_open && ! expanded) {
            if (focus_in_page(input))
                handoff = Some(PlaybackFocusMark::read(*session));
            else if (input.focused())
                handoff = None();
        }
        if (handoff) handoff->expect_layout_clear(input);

        const bool lyrics_changed = expanded && at_open && lyrics != lyrics_page;
        const bool entered_open   = expanded && ! at_open;
        const bool entered_closed = closed && ! at_closed;
        if (at_open != expanded || at_closed != closed || lyrics_changed) ++focus_epoch;
        at_open     = expanded;
        at_closed   = closed;
        lyrics_page = lyrics;
        if (entered_open) defer_focus(true, handoff);
        if (lyrics_changed) {
            auto checkpoint = PlaybackFocusMark::read(*session);
            checkpoint.expect_layout_clear(input);
            defer_focus(true, Some(rstd::move(checkpoint)));
        }
        if (entered_closed && return_focus && (! drag || ! drag->captured))
            defer_focus(false, handoff);
    }

    void request_settle() {
        start = None();
        if (session && current != target) (void)session->motion().request(driver);
    }

    void finish_drag() {
        if (! drag) return;
        const bool captured = drag->captured;
        velocity.remove(drag->key);
        drag = None();
        if (captured) {
            request_settle();
            if (at_closed && current == 0 && return_focus) defer_focus(false, handoff);
        }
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
            // A pointer press can clear the active focus before the pan wins capture.
            if (at_closed) drag->press_focus = Some(PlaybackFocusMark::read(*session));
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
            if (at_closed) {
                ++focus_epoch;
                handoff = Some(PlaybackFocusMark::read(*session));
                return_focus =
                    drag->press_focus && drag->press_focus->matches(session->input(), true)
                        ? drag->press_focus
                        : handoff;
            }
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
    self    = rstd::move(receiver);
    commit_focus(target == 1 && current == 1, target == 0 && current == 0, lyrics_page);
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
    cx::FocusRequester     page_focus;
    bool                   lyrics_page;

    auto create() const -> cx::ComposeResult<Node> {
        return Ok(Node { .progress    = progress,
                         .change      = change,
                         .back        = back,
                         .travel      = travel,
                         .target      = target,
                         .current     = value,
                         .page_focus  = page_focus,
                         .lyrics_page = lyrics_page });
    }

    auto update(Node& state, cx::BehaviorContext&) const -> cx::ComposeResult<empty> {
        state.change = change;
        state.back   = back;
        if (state.session)
            state.commit_focus(target == 1 && value == 1, target == 0 && value == 0, lyrics_page);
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
auto playback_transition(Size size, Rect closed, bool open, bool lyrics_page, cx::Content mini,
                         cx::Content player, cx::Action<void(bool)> change, cx::Action<void()> back)
    -> cx::Element {
    const auto progress  = cx::state(Scalar(open));
    const auto value     = cx::read(progress.value()).value();
    const bool at_open   = open && value == 1;
    const bool at_closed = ! open && value == 0;
    const bool show_mini = value < .5;
    const auto position  = closed.y * (1 - value);
    const auto focus     = *cx::require(cx::remember_focus_requester().get());

    Vec<cx::Element> children;
    if (value > 0 || open) {
        children.push(
            cx::native(LayoutKind::Leaf)
                .key(cx::Key { "playback-input-blocker"_str })
                .style(NodeStyleBuilder {}.width(size.width).height(size.height).build()));
        auto page = cx::focus_requester(
            cx::focus_properties(player.compose(cx::Key { "player"_str }),
                                 { .group = true, .retain_on_pointer_press_inside = true }),
            focus);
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
        .behavior(PlaybackTransition {
            progress, change, back, closed.y, Scalar(open), value, focus, lyrics_page });
}
} // namespace qcm::vui_ui
