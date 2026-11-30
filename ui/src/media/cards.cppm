export module qcm.vui_ui:media.cards;
import :icons;
import :l10n.playback;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
using namespace vui;

struct CardOverlayFade {
    UiId              target;
    cx::State<bool>   retained;
    Scalar            from, to;
    PresentationLease opacity;
    Option<Serial>    start;

    auto sample(MotionContext& clock) -> Result<MotionStatus, MotionError> {
        constexpr Serial duration = 300'000'000;
        constexpr Serial interval = 16'666'667;
        const auto       now      = clock.now_ns();
        if (! start) start = Some(Serial(now));
        const auto elapsed  = now - *start;
        const bool finished = elapsed >= duration || now == ~Serial {};
        const auto alpha =
            finished ? to
                     : from + (to - from) * mat::motion_easing(mat::MotionEasing::Standard,
                                                               Scalar(elapsed) / duration);
        PresentationBatch frame;
        frame.opacity(target, alpha);
        if (auto write = clock.write(opacity, frame); ! write) return Err(write.unwrap_err());
        if (finished) {
            if (to == 0 && ! retained.set(false)) return Err(MotionError::Unavailable);
            return Ok(MotionStatus::Finished);
        }
        const auto delay =
            rstd::cmp::min(~Serial {} - now, rstd::cmp::min(interval, duration - elapsed));
        if (auto tick = clock.request_tick(now + delay); ! tick) return Err(tick.unwrap_err());
        return Ok(MotionStatus::Running);
    }
};
} // namespace qcm::vui_ui

template<>
struct rstd::Impl<vui::MotionDriver, qcm::vui_ui::CardOverlayFade>
    : ImplBase<qcm::vui_ui::CardOverlayFade> {
    auto sample(vui::MotionContext& clock, vui::FrameTiming)
        -> Result<vui::MotionStatus, vui::MotionError> {
        return self().sample(clock);
    }
};

namespace qcm::vui_ui
{
namespace
{
struct PlayScrim {
    struct Node {
        static constexpr bool auto_invalidate = false;
        Gradient gradient;

        auto draw(ModifierDrawContext& context) -> Result<empty, UiError> {
            auto& paint = context.paint();
            auto  size  = paint.size();
            if (size.height > 0)
                paint.canvas().fill(Shape::rectangle({ 0, 0, size.width, size.height }),
                                    GradientPaint { gradient, { 1, 0, 0, size.height, 0, 0 } });
            return Ok(empty {});
        }
    };

    auto create() const -> cx::ComposeResult<Node> {
        const GradientStop stops[] = { { 0, { 0, 0, 0, 0 } },
                                       { .5, { 0, 0, 0, .25 } },
                                       { 1, { 0, 0, 0, .75 } } };
        return Ok(Node {
            Gradient::linear({}, { 0, 1 }, slice<GradientStop>::from_array(stops)).unwrap() });
    }
    auto update(Node&, cx::BehaviorContext&) const -> cx::ComposeResult<empty> {
        return Ok(empty {});
    }
};

auto bind_hover(cx::CommittedContext& context, const cx::NodeRef& node, cx::State<bool> hover)
    -> cx::ComposeResult<cx::EffectLease> {
    auto id = context.resolve(node);
    if (! id) return Err(id.unwrap_err());
    auto& session = context.session();
    auto  binding = session.document().bindings().make();
    for (const auto type : { EventType::PointerEnter, EventType::PointerLeave }) {
        auto result = session.input().on(
            *id, type, binding.guard(), [hover](EventContext&, const RoutedEvent& event) {
                if (event.input.pointer_kind != PointerKind::Touch)
                    (void)hover.set(event.input.type == EventType::PointerEnter);
            });
        if (! result) {
            auto error  = cx::ComposeError(cx::ComposeStage::Effect);
            error.input = Some(result.unwrap_err());
            return Err(rstd::move(error));
        }
    }
    return Ok(cx::EffectLease([binding = rstd::move(binding)]() mutable {
        binding.disconnect();
    }));
}

auto bind_card_fade(cx::CommittedContext& context, const cx::NodeRef& node,
                    cx::State<bool> retained, bool reveal, bool always)
    -> cx::ComposeResult<cx::EffectLease> {
    auto target = context.resolve(node);
    if (! target) return Err(target.unwrap_err());
    auto& doc   = context.session().document();
    auto  style = doc.resolved_style(*target);
    if (! style) return Err(cx::ComposeError(cx::ComposeStage::Effect, Some(style.unwrap_err())));
    const auto to   = Scalar(reveal);
    auto       snap = [&]() -> cx::ComposeResult<cx::EffectLease> {
        if (auto write = doc.set_opacity(*target, to); ! write)
            return Err(cx::ComposeError(cx::ComposeStage::Effect, Some(write.unwrap_err())));
        if (auto keep = retained.set(reveal); ! keep) return Err(keep.unwrap_err());
        return Ok(cx::EffectLease {});
    };
    if (always || style->opacity == to) return snap();

    auto fade = rstd::rc::make_rc<CardOverlayFade>(
        CardOverlayFade { *target, retained, style->opacity, to });
    auto driver = context.session().motion().bind(fade.downgrade());
    if (! driver) return snap();
    const PropertyKey properties[] { { *target, PresentationProperty::Opacity } };
    auto              lease =
        doc.take_over(slice<PropertyKey>::from_array(properties), TakeoverPolicy::RejectOccupied);
    if (! lease) return Err(cx::ComposeError(cx::ComposeStage::Effect, Some(lease.unwrap_err())));
    fade.get()->opacity = lease.unwrap();
    if (reveal) {
        if (auto keep = retained.set(true); ! keep) return Err(keep.unwrap_err());
    }
    return Ok(cx::EffectLease([fade, binding = rstd::move(driver->binding)]() mutable {
        binding.disconnect();
        fade.get()->opacity.revoke();
    }));
}

[[vui::compose]]
auto play_surface(ref<str> title, Scalar side, bool small, mat::ClickAction play) -> cx::Element {
    constexpr Scalar radius    = 8;
    auto             scrim     = cx::native(LayoutKind::Leaf)
                                     .style(NodeStyleBuilder {}
                                                .width(side)
                                                .height(side)
                                                .clip({ true, { 0, 0, side, side }, radius })
                                                .hit_test_visible(false)
                                                .build())
                                     .behavior(PlayScrim {});
    const auto       placement = small ? Alignment::End : Alignment::Center;
    auto             button    = mat::icon_button(
        l10n::playback::play_item(title),
        mat::ButtonSlot { [small](const mat::ButtonContentScope& scope) {
            return mat::symbol(icons::play_arrow(), small ? 20 : 30, scope.color).unwrap();
        } },
        play,
        { .variant = mat::IconButtonVariant::Filled,
          .size    = small ? mat::ButtonSize::ExtraSmall : mat::ButtonSize::Small,
          .shape   = small ? mat::IconButtonShape::Square : mat::IconButtonShape::Round });
    auto control =
        cx::Stack {
            mat::tooltip_box(rstd::move(button),
                             mat::TooltipContent { [] [[vui::compose]] (const mat::TooltipScope&) {
                                 return mat::plain_tooltip(l10n::playback::play());
                             } })
        }.style(NodeStyleBuilder {}
                    .horizontal(placement)
                    .vertical(placement)
                    .padding(small ? 8 : 0)
                    .hit_self(false)
                    .build());
    return cx::fragment({ rstd::move(scrim), rstd::move(control) });
}

[[vui::compose]]
auto play_overlay(cx::Element content, cx::Element idle, Scalar side, bool always,
                  cx::State<bool> hover, cx::State<bool> focus) -> cx::Element {
    const bool reveal = always || cx::read(hover.value()).value() || cx::read(focus.value()).value();
    const auto retained = cx::state(false);
    const bool visible = reveal || cx::read(retained.value()).value();
    const auto surface = cx::node();
    cx::effect({ cx::Key { Serial(reveal) }, cx::Key { Serial(always) } },
               [surface, retained, reveal, always](cx::CommittedContext& context) {
                   return bind_card_fade(context, surface, retained, reveal, always);
               });
    auto frame = [side](bool shown, bool interactive) {
        return NodeStyleBuilder {}
            .width(side)
            .height(side)
            .visible(shown)
            .enabled(interactive)
            .hit_test_visible(interactive)
            .hit_self(false);
    };
    return cx::fragment({ cx::Stack { rstd::move(idle) }
                              .key(cx::Key { "card-play-idle"_str })
                              .style(frame(! visible, ! visible).build()),
                          cx::Stack { rstd::move(content) }
                              .key(cx::Key { "card-play-surface"_str })
                              .reference(surface)
                              .style(frame(visible, reveal).opacity(0).build()) });
}
} // namespace

export auto media_grid_caption(ref<str> title, ref<str> subtitle, Scalar side,
                               const mat::Theme& theme) -> cx::Element {
    constexpr Scalar inset  = 12;
    constexpr Scalar gap    = 4;
    constexpr Scalar bottom = 8;
    const auto line_height  = theme.typography.get(mat::TypographyRole::BodyMedium).line_height;
    const auto row_style    = NodeStyleBuilder {}
                                  .height(line_height)
                                  .horizontal(Alignment::Stretch)
                                  .hit_self(false)
                                  .build();
    auto       row          = [&](ref<str> text, mat::TypographyRole role, Color color) {
        if (text.is_empty()) return cx::native(LayoutKind::Leaf).style(row_style);
        auto format      = theme.typography.get(role).format();
        format.max_lines = 1;
        format.overflow  = TextOverflow::Ellipsis;
        auto label =
            cx::with_semantics(cx::text(text).format(format).color(color),
                               { .role = SemanticsRole::Text, .label = String::make(text) })
                .style(NodeStyleBuilder {}
                           .horizontal(Alignment::Stretch)
                           .vertical(Alignment::Center)
                           .hit_test_visible(false)
                           .build());
        return cx::Stack { rstd::move(label) }.style(row_style);
    };
    return cx::Column { row(title, mat::TypographyRole::BodyMedium, theme.colors.on_surface),
                        row(subtitle,
                            mat::TypographyRole::BodySmall,
                            theme.colors.on_surface.modulate({ .6f, .6f, .6f, .6f })) }
        .style(NodeStyleBuilder {}
                   .width(rstd::cmp::max(Scalar(0), side - 2 * inset))
                   .height(2 * line_height + gap + bottom)
                   .horizontal(Alignment::Center)
                   .gap(gap)
                   .hit_self(false)
                   .build());
}

export [[vui::compose]]
auto card_play_overlay(cx::Element card, Scalar side, ref<str> title, Option<mat::ClickAction> play,
                       bool small, bool always = false, Vec<cx::Element> foreground = {},
                       cx::Element idle = {}) -> cx::Element {
    const auto target   = cx::node();
    const auto hover    = cx::state(false);
    const auto focus    = cx::state(false);
    const bool can_play = bool(play) && side >= 64;
    const bool watch    = can_play && ! always;
    if (watch) {
        cx::effect({}, [target, hover](cx::CommittedContext& context) {
            return bind_hover(context, target, hover);
        });
    }
    auto layers = cx::elements({});
    if (can_play) {
        layers.push(
            play_overlay(play_surface(title, side, small, *play), rstd::move(idle), side, always, hover, focus)
                .key(cx::Key { "card-play-overlay"_str }));
    } else {
        layers.push(rstd::move(idle));
    }
    for (usize i {}; i < foreground.len(); ++i) layers.push(rstd::move(foreground[i]));
    auto result =
        cx::Stack { rstd::move(card),
                    cx::stack(rstd::move(layers))
                        .style(
                            NodeStyleBuilder {}.width(side).height(side).hit_self(false).build()) }
            .style(NodeStyleBuilder {}.width(side).hit_self(false).build())
            .reference(target);
    if (! watch) return result;
    return cx::on_focus_changed(rstd::move(result),
                                cx::FocusChangedAction { [focus](FocusState state) {
                                    (void)focus.set(state.has_focus);
                                } });
}
} // namespace qcm::vui_ui
