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
struct [[pmacro::derive("rstd::PartialEq")]] PlayScrim {
    struct Node {
        static constexpr bool auto_invalidate = false;
        Gradient              gradient;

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

template<class F>
auto bind_hover(cx::CommittedContext& context, const cx::NodeRef& node, F changed)
    -> cx::ComposeResult<cx::EffectLease> {
    auto id = context.resolve(node);
    if (! id) return Err(id.unwrap_err());
    auto& session = context.session();
    auto  binding = session.document().bindings().make();
    for (const auto type : { EventType::PointerEnter, EventType::PointerLeave }) {
        auto result = session.input().on(
            *id, type, binding.guard(), [changed](EventContext& input, const RoutedEvent& event) {
                if (event.input.pointer_kind != PointerKind::Touch)
                    changed(input, event.input.type == EventType::PointerEnter);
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
    constexpr Scalar radius = 8;
    auto             scrim =
        cx::native(LayoutKind::Leaf,
                   { .style    = { .hit_test_visible = false },
                     .modifier = cx::Modifier {}.size(side, side).clip(radius).then(PlayScrim {}) },
                   {});
    const auto placement = small ? Alignment::End : Alignment::Center;
    auto       button    = mat::icon_button({
        .label    = l10n::playback::play_item(title),
        .on_click = rstd::move(play),
        .variant  = mat::IconButtonVariant::Filled,
        .size     = small ? mat::ButtonSize::ExtraSmall : mat::ButtonSize::Small,
        .shape    = small ? mat::IconButtonShape::Square : mat::IconButtonShape::Round,
        .modifier = mat::tooltip_trigger([] {
            return mat::plain_tooltip({ .label = l10n::playback::play() });
        }),
        .content =
            [small](const mat::ButtonContentScope& scope) {
                return mat::symbol(icons::play_arrow(), small ? 20 : 30, scope.color).unwrap();
            },
    });
    auto       control =
        cx::stack({ .modifier = cx::Modifier {}.padding(small ? 8 : 0), .hit_self = false },
                  { rstd::move(button) })
            .align_x(placement)
            .align_y(placement);
    return cx::fragment({ rstd::move(scrim), rstd::move(control) });
}

[[vui::compose]]
auto play_overlay(cx::Element content, cx::Element idle, Scalar side, bool always,
                  cx::State<bool> hover, cx::State<bool> focus) -> cx::Element {
    const bool reveal   = always || hover.get() || focus.get();
    const auto retained = cx::state(false);
    const bool visible  = reveal || retained.get();
    const auto surface  = cx::node();
    cx::effect({ reveal, always },
               [surface, retained, reveal, always](cx::CommittedContext& context) {
                   return bind_card_fade(context, surface, retained, reveal, always);
               });
    const auto frame = [side](bool shown, bool interactive, Scalar opacity) -> NodeStyle {
        return { .layout           = { .width = Some(Scalar(side)), .height = Some(Scalar(side)) },
                 .opacity          = opacity,
                 .visible          = shown,
                 .hit_test_visible = interactive,
                 .enabled          = interactive,
                 .hit_self         = false };
    };
    return cx::fragment({ cx::native(LayoutKind::Stack,
                                     { .style = frame(! visible, ! visible, 1) },
                                     cx::elements({ rstd::move(idle) }))
                              .key(cx::Key { "card-play-idle"_str }),
                          cx::native(LayoutKind::Stack,
                                     { .style     = frame(visible, reveal, 0),
                                       .reference = Some(cx::NodeRef(surface)) },
                                     cx::elements({ rstd::move(content) }))
                              .key(cx::Key { "card-play-surface"_str }) });
}
} // namespace

export [[vui::compose]]
auto card_hover_artwork(cx::Element artwork, cx::NodeRef card, Scalar side, Scalar radius)
    -> cx::Element {
    const auto image = cx::node();
    cx::effect({ card, side }, [card, image, side](cx::CommittedContext& context) {
        return bind_hover(context, card, [image, side](EventContext& input, bool hovered) {
            const auto id = image.id();
            if (! id) return;
            Transform transform {};
            if (hovered) {
                constexpr Scalar scale = 1.04;
                const auto       inset = side * (scale - 1) / 2;
                transform = { .a = scale, .d = scale, .tx = -inset, .ty = -1.5 * inset };
            }
            (void)input.document().animate_transform(
                *id,
                transform,
                { 180'000'000, AnimationEasing::EaseInOut, AnimationEndPolicy::CommitFinal });
        });
    });
    auto picture = cx::stack({ .reference = Some(cx::NodeRef(image)) }, { rstd::move(artwork) });
    return cx::stack(
        { .modifier = cx::Modifier {}.size(side, side).clip(radius), .hit_test_visible = false },
        { rstd::move(picture) });
}

namespace
{
auto caption_line(ref<str> text, mat::TypographyRole role, Color color, Scalar height)
    -> cx::Element {
    return cx::stack(
        { .modifier = cx::Modifier {}.height(height), .hit_self = false },
        [&](cx::StackScope& slot) {
            if (! text.is_empty())
                slot.add(mat::text({ .value     = String::make(text),
                                     .role      = role,
                                     .color     = Some(Color(color)),
                                     .modifier  = slot.align(Alignment::Stretch, Alignment::Center),
                                     .max_lines = Some(Index(1)),
                                     .overflow  = Some(TextOverflow::Ellipsis) }));
        });
}
} // namespace

export auto media_grid_caption(ref<str> title, ref<str> subtitle, Scalar side,
                               const mat::Theme& theme) -> cx::Element {
    constexpr Scalar inset  = 12;
    constexpr Scalar gap    = 4;
    constexpr Scalar bottom = 8;
    const auto line_height  = theme.typography.get(mat::TypographyRole::BodyMedium).line_height;
    const auto width        = rstd::cmp::max(Scalar(0), side - 2 * inset);
    return cx::column(
               { .modifier   = cx::Modifier {}.size(width, 2 * line_height + gap + bottom),
                 .gap        = gap,
                 .horizontal = Some(Alignment::Stretch),
                 .hit_self   = false },
               { caption_line(
                     title, mat::TypographyRole::BodyMedium, theme.colors.on_surface, line_height),
                 caption_line(subtitle,
                              mat::TypographyRole::BodySmall,
                              theme.colors.on_surface.opacity(.6f),
                              line_height) })
        .align_x(Alignment::Center);
}

export [[vui::compose]]
auto card_play_overlay(cx::Element card, Scalar side, ref<str> title,
                       cx::OptionalAction<void()> play, bool small, bool always = false,
                       Vec<cx::Element> foreground = {}, cx::Element idle = {}) -> cx::Element {
    const auto target   = cx::node();
    const auto hover    = cx::state(false);
    const auto focus    = cx::state(false);
    const bool can_play = bool(play) && side >= 64;
    const bool watch    = can_play && ! always;
    if (watch) {
        cx::effect({}, [target, hover](cx::CommittedContext& context) {
            return bind_hover(context, target, [hover](EventContext&, bool hovered) {
                (void)hover.set(hovered);
            });
        });
    }
    auto layers = cx::elements({});
    if (can_play) {
        layers.push(play_overlay(play_surface(title, side, small, *play),
                                 rstd::move(idle),
                                 side,
                                 always,
                                 hover,
                                 focus)
                        .key(cx::Key { "card-play-overlay"_str }));
    } else {
        layers.push(rstd::move(idle));
    }
    for (usize i {}; i < foreground.len(); ++i) layers.push(rstd::move(foreground[i]));
    auto overlay = cx::stack({ .modifier = cx::Modifier {}.size(side, side), .hit_self = false },
                             rstd::move(layers));
    auto result  = cx::stack({ .modifier  = cx::Modifier {}.width(side),
                               .hit_self  = false,
                               .reference = Some(cx::NodeRef(target)) },
                             { rstd::move(card), rstd::move(overlay) });
    if (! watch) return result;
    return cx::on_focus_changed(rstd::move(result), [focus](FocusState state) {
        (void)focus.set(state.has_focus);
    });
}
} // namespace qcm::vui_ui
