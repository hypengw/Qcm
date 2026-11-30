export module qcm.vui_ui:playback.presence;
import rstd;
import vui;
import vui.compose;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::cmp::min;
using rstd::rc::make_rc;
using rstd::rc::Rc;
using namespace vui;
namespace cx = vui::compose;

export namespace qcm::vui_ui
{
enum class PlaybackBarMode
{
    Hidden,
    Waiting,
    Available
};
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
struct PlaybackPresenceMotion {
    cx::State<Scalar> progress;
    Scalar            from, target;
    Option<Serial>    started;
    Option<MotionId>  driver;

    auto retarget(MotionRuntime& motion, Scalar value, Scalar next) -> cx::ComposeResult<empty> {
        from    = value;
        target  = next;
        started = None();
        if (from == target || (driver && motion.request(*driver).is_ok())) return Ok(empty {});
        from = target;
        return progress.set(target);
    }

    auto sample(MotionContext& clock) -> Result<MotionStatus, MotionError> {
        constexpr Serial duration = 300'000'000;
        constexpr Serial interval = 8'333'333;
        if (from == target) return Ok(MotionStatus::Idle);
        const auto now = clock.now_ns();
        if (! started) started = Some(Serial(now));
        const auto elapsed   = now - *started;
        const auto time_left = ~Serial {} - now;
        const bool finished  = elapsed >= duration || time_left == 0;
        const auto remaining = finished ? Scalar(0) : 1 - Scalar(elapsed) / Scalar(duration);
        const auto value     = target + (from - target) * remaining * remaining * remaining;
        if ((elapsed || finished) && progress.set(value).is_err())
            return Err(MotionError::Unavailable);
        if (finished) {
            from = target;
            return Ok(MotionStatus::Idle);
        }
        auto tick = clock.request_tick(now + min(time_left, min(interval, duration - elapsed)));
        if (tick.is_err()) return Err(tick.unwrap_err());
        return Ok(MotionStatus::Running);
    }
};
} // namespace qcm::vui_ui

namespace rstd
{
using qcm::vui_ui::PlaybackPresenceMotion;
template<>
struct Impl<vui::MotionDriver, PlaybackPresenceMotion> : ImplBase<PlaybackPresenceMotion> {
    auto sample(vui::MotionContext& clock, vui::FrameTiming)
        -> Result<vui::MotionStatus, vui::MotionError> {
        return self().sample(clock);
    }
};
} // namespace rstd

namespace qcm::vui_ui
{
namespace
{
struct PlaybackPicture {
    Size size;
    UiId face, picture;
    bool was_visible {};
};

struct PlaybackPictureHost {
    Size            size;
    PlaybackBarMode mode;
    bool            visible;
    bool            live;
    cx::NodeRef     face;

    auto prepare(cx::PrepareContext& context, Option<UiId> previous, NodeStyle style)
        -> cx::ComposeResult<UiNodeRef> {
        auto node = previous ? context.edit().existing(*previous)
                             : context.edit().create(LayoutKind::Stack, style);
        context.style(node, style);
        context.owns_children();
        auto runtime =
            context.runtime<PlaybackPicture>([] -> cx::ComposeResult<Rc<PlaybackPicture>> {
                return Ok(make_rc<PlaybackPicture>());
            });
        if (runtime.is_err()) return Err(runtime.unwrap_err());
        auto       state = runtime.unwrap();
        const bool keep =
            ! live && (visible || (mode == PlaybackBarMode::Waiting && ! state->was_visible));
        const bool             compatible = previous && state->size == size;
        Option<PaintedSubtree> capture;
        if (keep && compatible && context.document().valid(state->face)) {
            constexpr Index node_limit = 1024;
            auto painted = context.document().capture_painted_subtree(state->face, node_limit);
            if (painted.is_ok()) capture = Some(painted.unwrap());
        }
        context.on_commit(
            [state,
             capture = rstd::move(capture),
             keep,
             compatible,
             live    = live,
             size    = size,
             visible = visible,
             host    = context.target(),
             face    = face](cx::CommittedContext& committed) mutable -> cx::ComposeResult<empty> {
                auto& saved = *state.get();
                auto& doc   = committed.session().document();
                if (! keep || ! compatible) {
                    if (doc.valid(saved.picture)) (void)doc.destroy(saved.picture);
                    saved.picture = {};
                }
                saved.size        = size;
                saved.was_visible = visible;
                saved.face        = live ? committed.resolve(face).unwrap_or(UiId {}) : UiId {};
                if (capture) {
                    auto parent = committed.resolve(host);
                    if (parent) {
                        auto picture =
                            doc.append_painted_subtree(*parent, rstd::move(capture).unwrap());
                        if (picture.is_ok()) saved.picture = picture.unwrap();
                    }
                }
                return Ok(empty {});
            });
        return Ok(node);
    }
};
} // namespace

export auto playback_presence_progress(PlaybackBarMode mode) -> vui::Scalar {
    // Value helpers share the caller's composition scope.
    auto* scope = cx::compiler::current();
    cx::require(scope != nullptr, "playback presence requires active composition"_str);
    const auto target = Scalar(mode == PlaybackBarMode::Available);
    const auto progress =
        cx::require(scope->state(scope->slot(cx::Key { "presence-progress"_str }), target));
    auto       memory = cx::require(scope->remember<Rc<PlaybackPresenceMotion>>(
        scope->slot(cx::Key { "presence-motion"_str }),
        [progress, target] -> cx::ComposeResult<Rc<PlaybackPresenceMotion>> {
            return Ok(make_rc<PlaybackPresenceMotion>(
                PlaybackPresenceMotion { .progress = progress, .from = target, .target = target }));
        }));
    auto       motion = cx::require(memory.get())->clone();
    const auto value  = cx::require(scope->read(progress.value())).value();

    if (mode != PlaybackBarMode::Waiting && target != motion->target) {
        scope->on_commit([motion, value, target](cx::CommittedContext& context) mutable {
            return motion.get()->retarget(context.session().motion(), value, target);
        });
    }
    cx::require(scope->effect(
        scope->slot(cx::Key { "presence-driver"_str }),
        {},
        [motion](cx::CommittedContext& context) mutable -> cx::ComposeResult<cx::EffectLease> {
            auto bound = context.session().motion().bind(motion.downgrade());
            if (bound.is_err()) return Ok(cx::EffectLease {});
            auto registration    = bound.unwrap();
            motion.get()->driver = Some(MotionId(registration.id));
            return Ok(
                cx::EffectLease([motion, binding = rstd::move(registration.binding)]() mutable {
                    motion.get()->driver = None();
                    binding.disconnect();
                }));
        }));
    return value;
}

export [[vui::compose]]
auto playback_presence_surface(vui::Size size, vui::Scalar travel, PlaybackBarMode mode,
                               vui::Scalar progress, Option<cx::Element> live) -> cx::Element {
    const bool available = mode == PlaybackBarMode::Available;
    const bool visible   = progress > 0;
    const bool active    = available && visible && live;
    const bool mounted   = live.is_some();
    auto       face      = cx::node();
    const auto frame =
        NodeStyleBuilder {}.width(size.width).height(size.height).hit_self(false).build();
    Vec<cx::Element> face_children;
    if (live) face_children.push(rstd::move(*live));
    Vec<cx::Element> children;
    children.push(
        cx::element(PlaybackPictureHost { size, mode, visible, mounted, face }, {})
            .key(cx::Key { "playback-presence-picture"_str })
            .style(NodeStyleBuilder { frame }.enabled(false).hit_test_visible(false).build()));
    children.push(cx::stack(rstd::move(face_children))
                      .key(cx::Key { "playback-presence-live"_str })
                      .reference(face)
                      .style(frame));
    auto posed   = cx::stack(rstd::move(children))
                       .style(NodeStyleBuilder { frame }
                                  .visible(visible)
                                  .enabled(active)
                                  .hit_test_visible(active)
                                  .opacity(progress)
                                  .transform({ .ty = (1 - progress) * travel })
                                  .build());
    auto surface = cx::Stack { rstd::move(posed) }
                       .key(cx::Key { "playback-presence"_str })
                       .style(NodeStyleBuilder { frame }
                                  .clip({ true, { 0, 0, size.width, size.height }, 0 })
                                  .build());
    return cx::with_semantics(rstd::move(surface), { .exclude_subtree = ! active });
}
} // namespace qcm::vui_ui
