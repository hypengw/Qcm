export module qcm.vui_ui:components.page_popup;
import :icons;
import rstd;
import vui.controls;
import vui.material3;
import vui.material3.adaptive;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
namespace
{
constexpr vui::Scalar page_shrunk              = .92;
constexpr vui::Serial page_transition_duration = 450'000'000;

auto page_transition_ease(vui::Scalar progress) -> vui::Scalar {
    return mat::motion_easing(mat::MotionEasing::Emphasized, progress);
}

auto page_scale(vui::Size size, vui::Scalar scale) -> vui::Transform {
    return { .a  = scale,
             .d  = scale,
             .tx = size.width * (1 - scale) / 2,
             .ty = size.height * (1 - scale) / 2 };
}
} // namespace

} // namespace qcm::vui_ui

export namespace qcm::vui_ui
{
inline const cx::CompositionLocal<vui::Scalar> page_popup_top_inset { vui::Scalar(0) };

constexpr auto page_popup_centered(vui::Size window) -> bool {
    return mat::adaptive::window_width_size_class(window.width) !=
           mat::adaptive::WindowWidthSizeClass::Compact;
}

constexpr auto page_popup_corner_radius(vui::Size window) -> vui::Scalar {
    return page_popup_centered(window) ? 16 : 0;
}

auto page_popup_size(vui::Size window, vui::Scalar width, vui::Scalar height) -> vui::Size {
    if (! page_popup_centered(window)) return window;
    return { rstd::cmp::min(window.width, width), rstd::cmp::min(window.height * .8, height) };
}

auto page_popup_content(vui::Size pane) -> vui::Size {
    return { pane.width,
             rstd::cmp::max(vui::Scalar(0), pane.height - mat::top_app_bar_collapsed_height()) };
}

auto page_stack_motion(vui::SpringSpec settle, bool predictive) -> cx::NavTransitions {
    const auto poses = [](vui::Scalar                 t,
                          const cx::TransitionSample& sample) -> cx::TransitionFrame {
        return { { page_scale(sample.incoming_size, page_shrunk + (1 - page_shrunk) * t), t },
                 { page_scale(sample.outgoing_size, 1 - (1 - page_shrunk) * t), 1 - t } };
    };
    const auto timed = [poses](bool back) -> cx::TimedTransition {
        return { { [poses](const cx::TransitionSample& sample) {
                      return poses(page_transition_ease(sample.progress), sample);
                  },
                   back ? cx::LayerOrder::OutgoingAbove : cx::LayerOrder::IncomingAbove },
                 page_transition_duration };
    };
    auto transitions = cx::NavTransitions { .push    = Some(timed(false)),
                                            .pop     = Some(timed(true)),
                                            .replace = Some(timed(false)) };
    if (predictive)
        transitions.predictive_pop =
            Some(cx::PredictiveTransition { { [poses](const cx::TransitionSample& sample) {
                                                 return poses(sample.progress, sample);
                                             },
                                              cx::LayerOrder::OutgoingAbove },
                                            settle });
    return transitions;
}

auto page_replacement_motion() -> cx::TimedTransition {
    auto transition                  = page_stack_motion({}, false).replace.unwrap();
    transition.visual.exit_rendering = cx::ExitRendering::SnapshotIfPossible;
    return transition;
}

struct PageStackStyle {
    cx::OptionalContent    app_bar;
    Option<vui::Color>     container_color;
    vui::Insets            content_insets;
    vui::PopupInputOptions input;
};

[[vui::compose]]
auto page_stack_dialog(vui::Size window, vui::Size pane, String label, cx::Element body,
                       cx::Action<void(vui::PopupCloseReason)> close, bool fit_content = false,
                       PageStackStyle appearance = {}) -> cx::Element {
    using namespace vui;
    const bool centered = page_popup_centered(window);
    const auto inset    = cx::read(page_popup_top_inset);
    auto       options  = mat::PageDialogOptions {
        .presentation    = centered ? mat::PageDialogPresentation::Centered
                                    : mat::PageDialogPresentation::FillContent,
        .modal           = centered,
        .input           = appearance.input,
        .window_insets   = { .top = inset },
        .content_insets  = appearance.content_insets,
        .width           = Some(Scalar(pane.width)),
        .height          = fit_content ? None<Scalar>() : Some(Scalar(pane.height)),
        .max_height      = Some(Scalar(pane.height)),
        .container_color = rstd::move(appearance.container_color),
        .shape           = Some(mat::ShapeSpec::rounded(page_popup_corner_radius(window))),
        .label           = Some(rstd::move(label)),
    };
    return mat::page_dialog({
        .on_dismiss_request = rstd::move(close),
        .options            = rstd::move(options),
        .app_bar            = rstd::move(appearance.app_bar),
        .content =
            [body = rstd::move(body)] {
                return body;
            },
    });
}

struct [[pmacro::derive("rstd::Clone")]] PagePopupFaceArgs {
    vui::Size               window, pane;
    String                  title, back_label;
    mat::ClickAction        back;
    cx::Element             content;
    mat::OptionalButtonSlot actions;
    bool                    scrolled {}, fit_content {};
    bool                    animate_content_height {};
};

[[vui::compose]]
auto page_popup_face(PagePopupFaceArgs args) -> cx::Element {
    using namespace vui;
    const auto   theme  = mat::current_theme();
    const Scalar radius = page_popup_corner_radius(args.window);
    const bool   fit    = args.fit_content && page_popup_centered(args.window);
    auto style = NodeStyleBuilder {}
                     .width(args.pane.width)
                     .radius(radius)
                     .background(theme.colors.surface)
                     .clip(Clip { true, Rect { 0, 0, args.pane.width, args.pane.height }, radius });
    if (fit)
        style.max_height(args.pane.height);
    else
        style.height(args.pane.height);
    auto bar      = mat::top_app_bar({
        .title   = rstd::move(args.title),
        .options = { .overlap_fraction         = args.scrolled ? Scalar(1) : Scalar(0),
                     .container_color          = Some(Color(theme.colors.surface)),
                     .scrolled_container_color = Some(Color(theme.colors.surface_container)) },
        .navigation =
            [back = args.back, label = rstd::move(args.back_label)] {
                return mat::icon_button({
                    .label    = label.clone(),
                    .on_click = back,
                    .content  = mat::button_icon_slot(icons::arrow_back()),
                });
            },
        .actions = rstd::move(args.actions),
    });
    auto modifier = cx::Modifier {};
    if (args.animate_content_height && fit)
        modifier = modifier.animate_content_size(mat::page_dialog_height_animation());
    return cx::native(
        LayoutKind::Column,
        { .style = style.build(), .modifier = rstd::move(modifier) },
        cx::elements({ rstd::move(bar), rstd::move(args.content).key(cx::Key { "body"_str }) }));
}

struct [[pmacro::derive("rstd::Clone")]] PagePopupArgs {
    vui::Size               window, pane;
    String                  title, back_label;
    mat::ClickAction        back, dismiss;
    cx::Element             content;
    mat::OptionalButtonSlot actions;
    bool                    scrolled {};
    Option<cx::NodeRef>     scroll;
    bool                    fit_content {};
};
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
[[vui::compose]]
auto popup_scrolled(cx::NodeRef scroll) -> bool {
    const auto scrolled = cx::state(false);
    cx::effect({ scroll }, [scroll, scrolled](cx::CommittedContext& ctx) {
        const auto node = ctx.resolve(scroll);
        if (node.is_err()) return cx::EffectLease {};
        auto binding = vui::ScrollView::on_metrics_changed(
            ctx.session().document(), *node, [scrolled](vui::ViewportMetrics metrics) {
                (void)scrolled.set(metrics.offset.y > 0);
            });
        if (binding.is_err()) return cx::EffectLease {};
        if (auto metrics = vui::ScrollView::metrics(ctx.session().document(), *node))
            (void)scrolled.set(metrics->offset.y > 0);
        return cx::EffectLease([binding = rstd::move(binding).unwrap()]() mutable {
            binding.disconnect();
        });
    });
    return scrolled.get();
}
} // namespace

export [[vui::compose]]
auto page_popup(PagePopupArgs args) -> cx::Element {
    using namespace vui;
    const bool centered = page_popup_centered(args.window);
    const auto theme    = mat::current_theme();
    auto       body     = page_popup_face({
        .window      = args.window,
        .pane        = args.pane,
        .title       = args.title.clone(),
        .back_label  = rstd::move(args.back_label),
        .back        = args.back,
        .content     = rstd::move(args.content),
        .actions     = rstd::move(args.actions),
        .scrolled    = args.scroll ? popup_scrolled(*args.scroll) : args.scrolled,
        .fit_content = args.fit_content,
    });
    if (centered) {
        const auto radius  = page_popup_corner_radius(args.window);
        auto       surface = cx::Modifier {}
                                 .background(theme.colors.surface, radius)
                                 .clip(radius)
                                 .animate_content_size(mat::page_dialog_height_animation());
        body               = cx::stack({ .modifier = rstd::move(surface) }, { rstd::move(body) })
                                 .key(cx::Key { "page-popup-height"_str });
    }
    body = cx::with_semantics(cx::focus_group(rstd::move(body)),
                              { .role = SemanticsRole::Dialog, .label = rstd::move(args.title) });
    cx::PopupOptions options;
    options.modal = centered;
    if (! options.modal) {
        options.backdrop    = Color { 0, 0, 0, 0 };
        options.input.focus = Some(FocusBoundary::Contained);
    }
    options.content_insets.top = cx::read(page_popup_top_inset);
    return cx::popup(
        rstd::move(body),
        [back = args.back, dismiss = args.dismiss](PopupCloseReason reason) {
            if (reason == PopupCloseReason::Escape)
                back();
            else
                dismiss();
        },
        rstd::move(options));
}
} // namespace qcm::vui_ui
