export module qcm.vui_ui:components.page_popup;
import :icons;
import rstd;
import vui.controls;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::cmp::max;
using rstd::cmp::min;
using rstd::rc::make_rc;
using rstd::rc::Rc;

namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
namespace
{
constexpr vui::Scalar page_shrunk              = .92;
constexpr vui::Serial page_transition_duration = 450'000'000;

auto page_transition_ease(vui::Scalar progress) -> vui::Scalar {
    using namespace vui;
    constexpr CubicBezierSegment emphasis[] {
        { { 0, 0 }, { .05, 0 }, { .133333, .06 }, { .166666, .4 } },
        { { .166666, .4 }, { .208333, .82 }, { .25, 1 }, { 1, 1 } },
    };
    return CubicBezierPath { slice<CubicBezierSegment>::from_array(emphasis) }.sample(progress);
}

auto page_scale(vui::Size size, vui::Scalar scale) -> vui::Transform {
    return { .a  = scale,
             .d  = scale,
             .tx = size.width * (1 - scale) / 2,
             .ty = size.height * (1 - scale) / 2 };
}
} // namespace

struct PopupHeightMotion {
    vui::UiSession*     session {};
    vui::UiId           node;
    vui::MotionId       driver;
    vui::Size           window, target;
    vui::Scalar         height {}, from {};
    Option<vui::Serial> started;

    auto measure(vui::Size viewport, vui::Size destination) -> vui::Scalar {
        if (! session || window != viewport || target.width != destination.width) {
            window  = viewport;
            target  = destination;
            height  = target.height;
            started = None();
        } else if (target != destination) {
            target  = destination;
            from    = height;
            started = session->document().animation_sample_time();
            if (from == target.height || ! started || session->motion().request(driver).is_err()) {
                height  = target.height;
                started = None();
            }
        }
        return height;
    }

    auto sample(vui::MotionContext& clock) -> Result<vui::MotionStatus, vui::MotionError> {
        using namespace vui;
        if (! session || ! started) return Ok(MotionStatus::Idle);
        const auto now = clock.now_ns();
        const auto elapsed =
            min(now >= *started ? now - *started : Serial(0), page_transition_duration);
        const bool done  = elapsed == page_transition_duration;
        const auto value = done ? target.height
                                : from + (target.height - from) *
                                             page_transition_ease(Scalar(elapsed) /
                                                                  Scalar(page_transition_duration));
        if (height != value) {
            height = value;
            if (session->document().invalidate_layout(node).is_err())
                return Err(MotionError::Unavailable);
        }
        if (done) {
            started = None();
            return Ok(MotionStatus::Idle);
        }
        const auto interval = min(Serial(8'333'333), page_transition_duration - elapsed);
        auto       tick     = clock.request_tick(now + min(interval, ~Serial {} - now));
        if (tick.is_err()) return Err(tick.unwrap_err());
        return Ok(MotionStatus::Running);
    }
};
} // namespace qcm::vui_ui

namespace rstd
{
template<>
struct Impl<vui::MotionDriver, qcm::vui_ui::PopupHeightMotion>
    : ImplBase<qcm::vui_ui::PopupHeightMotion> {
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
using namespace vui;

struct PopupHeightLayout {
    Size                  window;
    Scalar                radius;
    Rc<PopupHeightMotion> motion;

    auto measure(LayoutMeasureContext& context, LayoutConstraints constraints)
        -> Result<Size, UiError> {
        const auto maximum =
            max(constraints.min_height,
                min(window.height * .8, constraints.max_height.unwrap_or(window.height)));
        constraints.max_height = Some(Scalar(maximum));
        auto destination       = context.measure_child(usize(), constraints);
        if (! destination || context.measuring_intrinsics()) return destination;
        const auto height = motion.get()->measure(window, *destination);
        return Ok(Size { destination->width, min(max(height, constraints.min_height), maximum) });
    }

    auto arrange(LayoutArrangeContext& context, Size size) -> Result<empty, UiError> {
        auto destination = context.desired_child(usize());
        if (! destination) return Err(destination.unwrap_err());
        auto clip = context.set_clip({ true, { 0, 0, size.width, size.height }, radius });
        if (! clip) return clip;
        return context.arrange_child(usize(), { 0, 0, size.width, destination->height });
    }
};

struct PopupHeight {
    Size   window;
    Scalar radius;

    auto prepare(cx::PrepareContext& context, Option<UiId> previous, NodeStyle style)
        -> cx::ComposeResult<UiNodeRef> {
        const auto node = previous ? context.edit().existing(*previous)
                                   : context.edit().create(LayoutKind::Custom, style);
        auto       runtime =
            context.runtime<PopupHeightMotion>([] -> cx::ComposeResult<Rc<PopupHeightMotion>> {
                return Ok(make_rc<PopupHeightMotion>());
            });
        if (! runtime) return Err(runtime.unwrap_err());
        auto state = runtime.unwrap();
        context.style(node, style);
        if (! previous || state->window != window)
            context.edit().layout(node, PopupHeightLayout { window, radius, state });
        context.on_mount([state, target = context.target()](cx::CommittedContext& committed) mutable
                             -> cx::ComposeResult<cx::EffectLease> {
            auto node = committed.resolve(target);
            if (! node) return Err(node.unwrap_err());
            auto driver = committed.session().motion().bind(state.downgrade());
            if (! driver)
                return Err(cx::ComposeError(cx::ComposeStage::Effect, Some(UiError::Limit)));
            state.get()->session = &committed.session();
            state.get()->node    = node.unwrap();
            state.get()->driver  = driver->id;
            return Ok(cx::EffectLease([state, binding = driver.unwrap().binding]() mutable {
                binding.disconnect();
                state.get()->session = nullptr;
                state.get()->started = None();
            }));
        });
        return Ok(node);
    }
};
} // namespace
} // namespace qcm::vui_ui

export namespace qcm::vui_ui
{
inline const cx::CompositionLocal<vui::Scalar> page_popup_top_inset { vui::Scalar(0) };

constexpr auto page_popup_corner_radius(vui::Size window) -> vui::Scalar {
    return window.width < 600 ? 0 : 16;
}

auto page_popup_size(vui::Size window, vui::Scalar width, vui::Scalar height) -> vui::Size {
    if (! page_popup_corner_radius(window)) return window;
    return { rstd::cmp::min(window.width, width), rstd::cmp::min(window.height * .8, height) };
}

auto page_popup_content(vui::Size pane) -> vui::Size {
    return { pane.width,
             rstd::cmp::max(vui::Scalar(0), pane.height - mat::top_app_bar_collapsed_height()) };
}

auto page_stack_motion(vui::SpringSpec settle, bool predictive) -> cx::NavTransitions {
    const auto poses = [](vui::Scalar t, const cx::TransitionSample& sample) -> cx::TransitionFrame {
        return { { page_scale(sample.incoming_size, page_shrunk + (1 - page_shrunk) * t),
                   t },
                 { page_scale(sample.outgoing_size, 1 - (1 - page_shrunk) * t), 1 - t } };
    };
    const auto timed = [poses](bool back) -> cx::TimedTransition {
        return { { cx::Action<cx::TransitionFrame(const cx::TransitionSample&)> {
                       [poses](const cx::TransitionSample& sample) {
                           return poses(page_transition_ease(sample.progress), sample);
                       } },
                   back ? cx::LayerOrder::OutgoingAbove : cx::LayerOrder::IncomingAbove },
                 page_transition_duration };
    };
    auto transitions = cx::NavTransitions { .push    = Some(timed(false)),
                                            .pop     = Some(timed(true)),
                                            .replace = Some(timed(false)) };
    if (predictive)
        transitions.predictive_pop = Some(cx::PredictiveTransition {
            { cx::Action<cx::TransitionFrame(const cx::TransitionSample&)> {
                  [poses](const cx::TransitionSample& sample) {
                      return poses(sample.progress, sample);
                  } },
              cx::LayerOrder::OutgoingAbove },
            settle });
    return transitions;
}

auto page_replacement_motion() -> cx::TimedTransition {
    auto transition                  = page_stack_motion({}, false).replace.unwrap();
    transition.visual.exit_rendering = cx::ExitRendering::SnapshotIfPossible;
    return transition;
}

[[vui::compose]]
auto page_stack_dialog(vui::Size window, vui::Size pane, String label, cx::Element body,
                       cx::Action<void(vui::PopupCloseReason)> close, bool fit_content = false)
    -> cx::Element {
    using namespace vui;
    const auto radius  = page_popup_corner_radius(window);
    const auto inset   = cx::read(page_popup_top_inset).value();
    auto       options = mat::PageDialogOptions {
        .presentation  = radius > 0 ? mat::PageDialogPresentation::Centered
                                    : mat::PageDialogPresentation::FillContent,
        .modal         = radius > 0,
        .window_insets = { .top = inset },
        .width         = Some(Scalar(pane.width)),
        .height        = fit_content ? None<Scalar>() : Some(Scalar(pane.height)),
        .max_height    = Some(Scalar(pane.height)),
        .shape         = Some(mat::ShapeSpec::rounded(radius)),
        .label         = Some(rstd::move(label)),
    };
    if (fit_content && radius > 0)
        body = cx::element(PopupHeight { window, radius }, cx::elements({ rstd::move(body) }));
    return mat::page_dialog({ rstd::move(body), {} }, rstd::move(close), options);
}

[[vui::compose]]
auto page_popup_face(vui::Size window, vui::Size pane, String title, String back_label,
                     mat::ClickAction back, cx::Element content, Option<mat::ButtonSlot> actions,
                     bool scrolled, bool fit_content)
    -> cx::Element {
    using namespace vui;
    const auto          theme  = cx::require(mat::current_theme());
    const Scalar        radius = page_popup_corner_radius(window);
    mat::TopAppBarSlots bar;
    bar.title      = rstd::move(title);
    bar.actions    = rstd::move(actions);
    bar.navigation = Some(
        mat::ButtonSlot { [back, label = rstd::move(back_label)](const mat::ButtonContentScope&) {
            return mat::icon_button(
                label.clone(),
                mat::ButtonSlot { [](const mat::ButtonContentScope& scope) {
                    return mat::symbol(icons::arrow_back(), scope.icon_size, scope.color).unwrap();
                } },
                back);
        } });
    auto style = NodeStyleBuilder {}
                     .width(pane.width)
                     .radius(radius)
                     .background(theme.colors.surface)
                     .clip(Clip { true, Rect { 0, 0, pane.width, pane.height }, radius });
    if (fit_content && radius > 0)
        style.max_height(pane.height);
    else
        style.height(pane.height);
    return cx::Column { mat::top_app_bar(rstd::move(bar),
                                         { .overlap_fraction = scrolled ? Scalar(1) : Scalar(0),
                                           .container_color  = Some(Color(theme.colors.surface)),
                                           .scrolled_container_color =
                                               Some(Color(theme.colors.surface_container)) }),
                        rstd::move(content) }
        .style(style.build());
}

[[vui::compose]]
auto page_popup(vui::Size window, vui::Size pane, String title, String back_label,
                mat::ClickAction back, mat::ClickAction dismiss, cx::Element content,
                Option<mat::ButtonSlot> actions = {}, bool scrolled = false,
                bool fit_content = false) -> cx::Element {
    using namespace vui;
    const auto radius  = page_popup_corner_radius(window);
    const auto theme   = cx::require(mat::current_theme());
    auto       body    = page_popup_face(window,
                                         pane,
                                         title.clone(),
                                         rstd::move(back_label),
                                         back,
                                         rstd::move(content),
                                         rstd::move(actions),
                                         scrolled,
                                         fit_content);
    if (radius > 0)
        body =
            cx::element(PopupHeight { window, radius }, cx::elements({ rstd::move(body) }))
                .style(NodeStyleBuilder {}.background(theme.colors.surface).radius(radius).build())
                .key(cx::Key { "page-popup-height"_str });
    body = cx::with_semantics(cx::focus_group(rstd::move(body)),
                              { .role = SemanticsRole::Dialog, .label = rstd::move(title) });
    cx::PopupOptions options;
    options.modal = radius > 0;
    if (! options.modal) {
        options.backdrop = Color { 0, 0, 0, 0 };
        options.input.focus = Some(FocusBoundary::Contained);
    }
    options.content_insets.top = cx::read(page_popup_top_inset).value();
    return cx::popup(
        rstd::move(body),
        [back, dismiss](PopupCloseReason reason) {
            if (reason == PopupCloseReason::Escape)
                back();
            else
                dismiss();
        },
        rstd::move(options));
}

[[vui::compose]]
auto page_popup(vui::Size window, vui::Size pane, String title, String back_label,
                mat::ClickAction back, mat::ClickAction dismiss, cx::Element content,
                Option<mat::ButtonSlot> actions, cx::NodeRef scroll, bool fit_content = false)
    -> cx::Element {
    const auto scrolled = cx::state(false);
    cx::effect({}, [scroll, scrolled](cx::CommittedContext& ctx) {
        const auto node = ctx.resolve(scroll);
        if (node.is_err()) return cx::EffectLease {};
        auto binding = vui::ScrollView::on_metrics_changed(
            ctx.session().document(), *node, [scrolled](vui::ViewportMetrics metrics) {
                (void)scrolled.set(metrics.offset.y > 0);
            });
        if (binding.is_err()) return cx::EffectLease {};
        return cx::EffectLease([binding = rstd::move(binding).unwrap()]() mutable {
            binding.disconnect();
        });
    });
    return page_popup(window,
                      pane,
                      rstd::move(title),
                      rstd::move(back_label),
                      back,
                      dismiss,
                      rstd::move(content),
                      rstd::move(actions),
                      cx::read(scrolled.value()).value(),
                      fit_content);
}
} // namespace qcm::vui_ui
