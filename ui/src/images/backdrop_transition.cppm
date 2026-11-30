export module qcm.vui_ui:images.backdrop_transition;
import :media.browse;
import rstd;
import vui;
import vui.compose;
import vui.material3;

using namespace rstd::prelude;
using rstd::cmp::min;
namespace cx  = vui::compose;
namespace mat = vui::material3;

export namespace qcm::vui_ui
{
struct PlayingBackdrop {
    vui::ContentSource source;
    vui::Serial        bytes;
    mat::ColorScheme colors;
};

enum class ArtworkLoad
{
    Absent,
    Pending,
    Failed,
    Ready
};

struct BackdropSample {
    ArtworkLoad             status { ArtworkLoad::Absent };
    Option<PlayingBackdrop> value;
};

struct BackdropFrame {
    Option<PlayingBackdrop> current, incoming;
    vui::Scalar             progress {};
};
} // namespace qcm::vui_ui

export template<>
struct rstd::Impl<rstd::clone::Clone, qcm::vui_ui::BackdropSample>
    : rstd::DefaultInImpl<rstd::clone::Clone, qcm::vui_ui::BackdropSample> {
    auto clone() const -> qcm::vui_ui::BackdropSample {
        return { this->self().status, this->self().value.clone() };
    }
};

export template<>
struct rstd::Impl<rstd::clone::Clone, qcm::vui_ui::BackdropFrame>
    : rstd::DefaultInImpl<rstd::clone::Clone, qcm::vui_ui::BackdropFrame> {
    auto clone() const -> qcm::vui_ui::BackdropFrame {
        const auto& frame = this->self();
        return { frame.current.clone(), frame.incoming.clone(), frame.progress };
    }
};

namespace qcm::vui_ui
{
namespace
{
struct BackdropSlot {
    MediaKey        source;
    PlayingBackdrop value;
};

struct BackdropHistory {
    Option<BackdropSlot> current, incoming;
};

auto advance_backdrop(const BackdropHistory& history, const MediaKey& source, BackdropSample sample,
                      bool finished) -> Option<BackdropHistory> {
    if (sample.status == ArtworkLoad::Absent && (history.current || history.incoming))
        return Some(BackdropHistory {});
    // The caller's latest sample is replayed at completion; do not queue skipped targets.
    if (history.incoming && ! finished) return None();

    const auto& visible = history.incoming ? history.incoming : history.current;
    const bool  ready   = sample.status == ArtworkLoad::Ready && sample.value;
    if (ready && (! visible || visible->source != source)) {
        auto target = Some(BackdropSlot { source, sample.value.unwrap() });
        if (! visible) return Some(BackdropHistory { rstd::move(target), {} });
        return Some(BackdropHistory { visible.clone(), rstd::move(target) });
    }

    if (ready || sample.status == ArtworkLoad::Pending) {
        if (history.incoming) return Some(BackdropHistory { visible.clone(), {} });
    } else if (visible) {
        return Some(BackdropHistory {});
    }
    return None();
}

auto backdrop_value(const Option<BackdropSlot>& slot) -> Option<PlayingBackdrop> {
    return slot ? Some(PlayingBackdrop(slot->value)) : None();
}

auto in_out_quad(vui::Scalar linear) -> vui::Scalar {
    const auto remaining = 1 - linear;
    return linear < .5 ? 2 * linear * linear : 1 - 2 * remaining * remaining;
}
} // namespace

struct BackdropMotion {
    cx::State<vui::Scalar> linear;
    Option<vui::Serial>    start {};
    Option<vui::MotionId>  driver {};
    bool                   running {};

    auto restart(vui::MotionRuntime& runtime) -> cx::ComposeResult<empty> {
        if (auto reset = linear.set(0); reset.is_err()) return reset;
        start   = None();
        running = driver && runtime.request(*driver).is_ok();
        if (! running) return linear.set(1);
        return Ok(empty {});
    }

    auto sample(vui::MotionContext& clock) -> Result<vui::MotionStatus, vui::MotionError> {
        if (! running) return Ok(vui::MotionStatus::Idle);
        constexpr vui::Serial duration = 250'000'000;
        constexpr vui::Serial interval = 16'666'667;
        const auto            now      = clock.now_ns();
        if (! start) start = Some(vui::Serial(now));

        const auto elapsed   = now - *start;
        const auto time_left = ~vui::Serial {} - now;
        const bool finished  = elapsed >= duration || time_left == 0;
        if ((elapsed || finished) &&
            linear.set(finished ? 1.0 : vui::Scalar(elapsed) / duration).is_err())
            return Err(vui::MotionError::Unavailable);
        if (finished) {
            running = false;
            return Ok(vui::MotionStatus::Idle);
        }

        const auto delay = min(time_left, min(interval, duration - elapsed));
        if (auto tick = clock.request_tick(now + delay); tick.is_err())
            return Err(tick.unwrap_err());
        return Ok(vui::MotionStatus::Running);
    }
};
} // namespace qcm::vui_ui

namespace rstd
{
using qcm::vui_ui::BackdropMotion;
template<>
struct Impl<vui::MotionDriver, BackdropMotion> : ImplBase<BackdropMotion> {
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
auto attach_motion(cx::CommittedContext& context, rstd::rc::Rc<BackdropMotion> motion)
    -> cx::ComposeResult<cx::EffectLease> {
    auto bound = context.session().motion().bind(motion.downgrade());
    if (bound.is_err()) {
        if (motion->running) {
            motion.get()->running = false;
            if (auto snap = motion->linear.set(1); snap.is_err()) return Err(snap.unwrap_err());
        }
        return Ok(cx::EffectLease {});
    }
    auto registration    = bound.unwrap();
    motion.get()->driver = Some(vui::MotionId(registration.id));
    return Ok(cx::EffectLease(
        [motion = rstd::move(motion), binding = rstd::move(registration.binding)]() mutable {
            motion.get()->driver = None();
            binding.disconnect();
        }));
}
} // namespace

export [[vui::compose]]
auto with_backdrop_transition(const MediaKey& source, vui::Serial epoch, BackdropSample sample,
                              cx::ContentFor<const BackdropFrame&> render) -> cx::Element {
    const auto  scope    = cx::EffectKeys { cx::Key { epoch } };
    const auto  memory   = cx::remember<BackdropHistory>(scope, [] {
        return BackdropHistory {};
    });
    const auto& previous = *cx::require(memory.get());
    const auto  linear   = cx::state(vui::Scalar(0));
    auto        motion =
        *cx::require(cx::remember<rstd::rc::Rc<BackdropMotion>>(scope, [linear] {
                         return rstd::rc::make_rc<BackdropMotion>(BackdropMotion { linear });
                     }).get());
    const auto  progress = cx::read(linear.value()).value();
    auto        update   = advance_backdrop(previous, source, rstd::move(sample), progress >= 1);
    const auto& history  = update ? *update : previous;
    const bool  starts   = update && update->incoming;

    const BackdropFrame frame {
        backdrop_value(history.current),
        backdrop_value(history.incoming),
        history.incoming && ! starts ? in_out_quad(progress) : 0,
    };
    if (update) {
        cx::on_commit([memory, motion, starts, next = update.unwrap()](
                          cx::CommittedContext& context) mutable -> cx::ComposeResult<empty> {
            auto slot = memory.get();
            if (slot.is_err()) return Err(slot.unwrap_err());
            *slot.unwrap() = rstd::move(next);
            if (starts) return motion.get()->restart(context.session().motion());
            motion.get()->running = false;
            return Ok(empty {});
        });
    }
    cx::effect(scope, [motion](cx::CommittedContext& context) {
        return attach_motion(context, motion);
    });
    return render(frame);
}
} // namespace qcm::vui_ui
