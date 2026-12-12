module qcm.vui_ui;
import :playback;
import :images.covers;
import :components.page_scrollbar;
import :l10n.playback;
import :memory;
import :playback.presence;
import rstd;
import vui.material3;
import :playback.lyrics;

using namespace rstd::prelude;
using namespace rstd::literals;
using namespace vui;
using namespace vui::compose;
using rstd::cmp::max;
using rstd::cmp::min;
using rstd::rc::Rc;

namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
namespace
{
struct ButtonIcon {
    PlaybackIcon source;
    ref<str>     fallback;

    friend auto operator==(const ButtonIcon&, const ButtonIcon&) -> bool = default;
};

struct Icon {
    PlaybackIcon PlaybackIcons::* source;
    ref<str>                      fallback;

    auto resolve(const PlaybackIcons& icons) const -> StableValue<ButtonIcon> {
        return { { icons.*source, fallback } };
    }
};

constexpr Icon play_icon { &PlaybackIcons::play, "\u25b6"_str },
    pause_icon { &PlaybackIcons::pause, "\u2161"_str },
    previous_icon { &PlaybackIcons::previous, "\u21e4"_str },
    next_icon { &PlaybackIcons::next, "\u21e5"_str },
    queue_icon { &PlaybackIcons::queue, "\u2261"_str },
    collapse_icon { &PlaybackIcons::collapse, "\u2304"_str },
    note_icon { &PlaybackIcons::track, "\u266b"_str },
    current_icon { &PlaybackIcons::current, "\u266a"_str },
    remove_icon { &PlaybackIcons::remove, "\u2212"_str },
    drag_icon { &PlaybackIcons::drag_handle, "\u2261"_str },
    clear_icon { &PlaybackIcons::clear, "\u00d7"_str },
    restart_icon { &PlaybackIcons::restart, "\u21bb"_str },
    mute_icon { &PlaybackIcons::mute, "\u00d7"_str },
    quiet_icon { &PlaybackIcons::volume_down, "\u2669"_str },
    loud_icon { &PlaybackIcons::volume_up, "\u266a"_str };

constexpr Scalar target               = 48;
constexpr Scalar wide_play_width      = 64;
constexpr Scalar bar_transport_height = 52;
constexpr Scalar bar_seek_time_width  = 48;
constexpr Scalar bar_seek_gap         = 6;
constexpr Scalar bar_min_center_width = 120 + 2 * (bar_seek_time_width + bar_seek_gap);

constexpr Scalar queue_handle_size      = 40;
constexpr Scalar queue_row_padding      = 8;
constexpr Scalar queue_row_height       = target + 2 * queue_row_padding;
constexpr auto   queue_radio_header_key = "queue-radio-header"_str;

auto ink(ref<str> value, const mat::Theme& theme, mat::TypographyRole role, Color color,
         Alignment alignment = Alignment::Start, bool bold = false) -> Element {
    auto format              = theme.typography.get(role).format();
    format.character_spacing = 0;
    format.max_lines         = 1;
    format.overflow          = TextOverflow::Ellipsis;
    format.bold |= bold;
    if (alignment == Alignment::Center) format.alignment = TextAlignment::Center;
    return with_semantics(text(value)
                              .format(format)
                              .color(color)
                              .align_x(Alignment::Stretch)
                              .align_y(Alignment::Center)
                              .hit_self(false),
                          { .role = SemanticsRole::Text, .label = String::make(value) });
}

auto draw_icon(ButtonIcon icon, Scalar size, Color color) -> Element {
    if (icon.source) return mat::symbol(icon.source(), size, color).unwrap();
    return text(icon.fallback)
        .format(TextFormat { .size = size * .8 })
        .color(color)
        .layout({ .horizontal = Alignment::Center, .vertical = Alignment::Center })
        .hit_self(false);
}

[[vui::compose]]
auto icon_button(StableValue<ButtonIcon> icon, String label, bool enabled, mat::ClickAction click,
                 bool filled = false, bool wide = false) -> Element {
    const auto theme   = mat::current_theme();
    const auto variant = filled ? mat::IconButtonVariant::Filled : mat::IconButtonVariant::Standard;
    auto       style   = mat::icon_button_style(theme, variant);
    if (wide) style.minimum_width = wide_play_width;
    const auto source = icon.value.source;
    auto       slot   = source ? mat::button_icon_slot(source())
                               : mat::ButtonSlot { [icon](const mat::ButtonContentScope& scope) {
                             return draw_icon(icon.value, scope.icon_size, scope.color);
                         } };
    auto       button = mat::icon_button({
        .label    = label.clone(),
        .on_click = rstd::move(click),
        .enabled  = enabled,
        .variant  = variant,
        .style    = Some(style),
        .content  = rstd::move(slot),
    });
    return mat::tooltip_box({
        .anchor  = rstd::move(button),
        .options = { .enabled = enabled },
        .content =
            [title = rstd::move(label)] {
                return mat::plain_tooltip({ .label = title.clone() });
            },
    });
}

[[vui::compose]]
auto dispatch(const PlaybackActions& actions, PlaybackControl command) -> mat::ClickAction {
    const auto control = actions.control;
    return cx::remember({ control, command }, [control, command]() -> mat::ClickAction {
        return [control, command] {
            if (control) (*control)(command);
        };
    });
}

auto unit_value(Scalar value) -> Scalar {
    return finite(value) ? min(Scalar(1), max(Scalar(0), value)) : 0;
}

struct PlaybackTimeline {
    QueueEntryId entry;
    Serial       epoch;
    Scalar       duration;
    bool         can_seek;

    auto matching(const PlaybackPosition& sample) const -> PlaybackPosition {
        if (sample.entry_id != entry || sample.source_epoch != epoch) return {};
        return sample;
    }

    auto ratio(PlaybackTime position) const -> Scalar {
        return duration > 0 ? unit_value(position.seconds / duration) : 0;
    }

    auto refresh_keys() const -> cx::EffectKeys { return { entry.value, epoch, duration }; }

    auto seek(const PlaybackActions& actions) const -> OptionalAction<void(Scalar)> {
        if (! can_seek || ! actions.seek) return {};
        return [send = *actions.seek, entry = entry, epoch = epoch](Scalar seconds) {
            send({ entry, { seconds }, epoch });
        };
    }
};

auto playback_timeline(const PlaybackState& snapshot) -> PlaybackTimeline {
    return { snapshot.entry_id(),
             snapshot.source_epoch,
             finite(snapshot.duration.seconds) ? max(Scalar(0), snapshot.duration.seconds) : 0,
             snapshot.connected && snapshot.seekable && snapshot.track };
}

enum class PlayButtonLayout
{
    Regular,
    Wide,
    Mini,
    Compact
};

[[vui::compose]]
auto play_button_progress(const PlaybackState& snapshot, const PlaybackPositionSource& source,
                          Color color) -> Element {
    const auto timeline = playback_timeline(snapshot);
    const auto ratio    = timeline.ratio(timeline.matching(source.sample).position);
    const auto progress = vui::compose::state(mat::ProgressValue {});
    auto       ring     = mat::circular_progress_indicator({
        .progress    = Some<Scalar>(ratio),
        .extent      = Some(Scalar(32)),
        .thickness   = Some(Scalar(2)),
        .color       = Some(color),
        .track_color = Some(Color { 0, 0, 0, 0 }),
        .animate     = false,
        .live_value =
            source.has_live_value() ? progress.value() : vui::state::Value<mat::ProgressValue> {},
    });
    ring                = observe_node(
        rstd::move(ring),
        source.live,
        [timeline, progress](
            StateUpdateContext&, UiId, const PlaybackPosition& position) -> Result<empty, UiError> {
            const auto value = timeline.ratio(timeline.matching(position).position);
            if (progress.set(mat::ProgressValue { .progress = value }).is_err())
                return Err(UiError::InvalidValue);
            return Ok(empty {});
        },
        timeline.refresh_keys());
    return with_semantics(cx::Stack { rstd::move(ring) }
                              .align_x(Alignment::Center)
                              .align_y(Alignment::Center)
                              .hit_test_visible(false),
                          { .exclude_subtree = true });
}

[[vui::compose]]
auto play_button(const PlaybackState& snapshot, const PlaybackActions& actions,
                 const PlaybackIcons& icons, PlayButtonLayout layout = PlayButtonLayout::Regular,
                 const PlaybackPositionSource& position = {}) -> Element {
    const bool compact = layout == PlayButtonLayout::Compact;
    const bool enabled =
        snapshot.connected && snapshot.track && snapshot.can_play_pause && actions.control;
    auto button = icon_button(
        (snapshot.playing ? pause_icon : play_icon).resolve(icons),
        snapshot.playing ? l10n::playback::pause() : l10n::playback::play(),
        enabled,
        dispatch(actions, snapshot.playing ? PlaybackControl::Pause : PlaybackControl::Play),
        ! compact,
        layout == PlayButtonLayout::Wide);
    if (! compact && layout != PlayButtonLayout::Mini) return button;

    const auto theme = mat::current_theme();
    const auto color = ! enabled ? theme.colors.on_surface_variant
                       : compact ? theme.colors.primary
                                 : theme.colors.on_primary;

    return cx::Stack { rstd::move(button), play_button_progress(snapshot, position, Color(color)) }
        .hit_self(false);
}

[[vui::compose]]
auto order_button(const PlaybackState& snapshot, const PlaybackActions& actions,
                  const PlaybackIcons& icons) -> Element {
    auto icon  = Icon { &PlaybackIcons::sequential, "\u2192"_str };
    String label;
    switch (snapshot.order) {
    case PlaybackOrder::Sequential: label = l10n::playback::playback_order_sequential(); break;
    case PlaybackOrder::RepeatQueue:
        icon  = { &PlaybackIcons::repeat_queue, "\u21bb"_str };
        label = l10n::playback::playback_order_repeat_queue();
        break;
    case PlaybackOrder::RepeatTrack:
        icon  = { &PlaybackIcons::repeat_track, "1"_str };
        label = l10n::playback::playback_order_repeat_track();
        break;
    case PlaybackOrder::Shuffle:
        icon = { &PlaybackIcons::shuffle, "\u2928"_str };
        label = snapshot.random_playback ? l10n::playback::playback_order_random()
                                         : l10n::playback::playback_order_shuffle();
        break;
    }
    return icon_button(icon.resolve(icons),
                       rstd::move(label),
                       snapshot.connected && snapshot.can_change_order && actions.control,
                       dispatch(actions, PlaybackControl::CycleOrder));
}

auto bar_control(Element content, Scalar width = target) -> Element {
    // Disabled controls are skipped by hit testing, but must still shield the expand target.
    return cx::Stack { rstd::move(content) }.layout(
        { .width = Some(width), .height = Some<Scalar>(target), .vertical = Alignment::Center });
}

[[vui::compose]]
auto transport(const PlaybackState& snapshot, const PlaybackActions& actions,
               const PlaybackIcons& icons) -> Element {
    return cx::Row {
        bar_control(icon_button(previous_icon.resolve(icons),
                                l10n::playback::previous(),
                                snapshot.connected && snapshot.can_previous && actions.control,
                                dispatch(actions, PlaybackControl::Previous))),
        bar_control(play_button(snapshot, actions, icons, PlayButtonLayout::Wide), wide_play_width),
        bar_control(icon_button(next_icon.resolve(icons),
                                l10n::playback::next(),
                                snapshot.connected && snapshot.can_next && actions.control,
                                dispatch(actions, PlaybackControl::Next)))
    }
        .layout({ .height     = Some<Scalar>(bar_transport_height),
                  .gap        = 4,
                  .horizontal = Alignment::Stretch })
        .linear_layout({ .arrangement = MainAxisArrangement::Center })
        .hit_self(false);
}

[[vui::compose]]
auto cover_view(const Rc<const PlaybackTrack>& track, const PlaybackIcons& icons,
                const mat::Theme& theme, Scalar edge, Scalar corner = 8) -> Element {
    const auto radius = min(corner, edge / 2);
    auto       content =
        track && track.get()->cover
            ? image(ImageData(*track.get()->cover)).width(edge).height(edge).hit_self(false)
            : draw_icon(
                  { icons.track, note_icon.fallback }, edge * .42, theme.colors.on_surface_variant);
    if (track && ! track->cover)
        content = playback_cover_art(
            { MediaKind::Song, track->song_id }, edge, rstd::move(content), radius);
    return cx::Stack { rstd::move(content) }.style(
        NodeStyleBuilder {}
            .width(edge)
            .height(edge)
            .radius(radius)
            .clip({ true, { 0, 0, edge, edge }, radius })
            .horizontal(Alignment::Center)
            .vertical(Alignment::Center)
            .hit_test_visible(false)
            .background(theme.colors.surface_container_highest)
            .build());
}

[[vui::compose]]
auto track_title(const Rc<const PlaybackTrack>& track) -> String {
    if (! track) return l10n::playback::nothing_playing();
    return track->title.is_empty() ? l10n::playback::unknown_track()
                                   : String::make(track->title.as_str());
}

auto whole_seconds(Scalar seconds) -> rstd::uint64_t {
    return rstd::uint64_t(min(seconds, Scalar(359999)));
}

auto time_label(rstd::uint64_t total) -> String {
    if (total >= 3600)
        return rstd::format("{}:{:02}:{:02}", total / 3600, total / 60 % 60, total % 60);
    return rstd::format("{}:{:02}", total / 60, total % 60);
}

auto view_width(Scalar width) -> Scalar { return finite(width) ? max(Scalar(240), width) : 360; }

struct SeekScrub {
    Scalar      ratio {};
    bool        changed {};
    friend auto operator==(const SeekScrub&, const SeekScrub&) -> bool = default;
};

[[vui::compose]]
auto seek_timestamp(rstd::uint64_t seconds, Scalar width, bool wavy, bool visible) -> Element {
    const auto theme = mat::current_theme();
    const auto label =
        wavy ? time_label(seconds) : rstd::format("{:02}:{:02}", seconds / 60, seconds % 60);
    return cx::Stack { ink(label.as_str(),
                           theme,
                           wavy ? mat::TypographyRole::LabelSmall : mat::TypographyRole::BodyMedium,
                           wavy ? theme.colors.on_surface_variant : theme.colors.on_surface,
                           Alignment::Center) }
        .style(NodeStyleBuilder {}
                   .width(width)
                   .opacity(visible ? 1 : 0)
                   .vertical(Alignment::Center)
                   .hit_self(false)
                   .build());
}

[[vui::compose]]
auto live_seek_timestamp(vui::state::Value<rstd::uint64_t> elapsed, Scalar width, bool wavy,
                         bool visible) -> Element {
    const auto seconds = cx::read(elapsed);
    return seek_timestamp(wavy ? seconds : seconds % 3600, width, wavy, visible);
}

[[vui::compose]]
auto observe_seek_drag(NodeRef reference, State<Option<SeekScrub>> scrub, mat::ValueAction seek)
    -> void {
    const auto submit = remember_action(seek);
    effect({ reference },
           [reference, scrub, submit](CommittedContext& context) -> ComposeResult<EffectLease> {
               auto resolved = context.resolve(reference);
               if (resolved.is_err()) return Err(resolved.unwrap_err());
               auto& ui      = context.session().document();
               auto  binding = Slider::on_drag_phase(
                   ui, *resolved, [&ui, id = *resolved, scrub, submit](SliderDragPhase phase) {
                       if (phase == SliderDragPhase::Started) {
                           if (auto status = Slider::status(ui, id))
                               (void)scrub.set(Some(SeekScrub { status->ratio }));
                           return;
                       }
                       const auto current = vui::state::read(scrub.value());
                       (void)scrub.set({});
                       if (phase == SliderDragPhase::Finished && current && current->value() &&
                           current->value()->changed)
                           submit(current->value()->ratio);
                   });
               if (binding.is_err())
                   return Err(ComposeError(ComposeStage::Effect, Some(binding.unwrap_err())));
               return Ok(EffectLease([binding = binding.unwrap()]() mutable {
                   binding.disconnect();
               }));
           });
}

struct SeekPositionUpdate {
    PlaybackTimeline          timeline;
    State<mat::ProgressValue> progress;
    State<rstd::uint64_t>     elapsed;

    auto operator()(StateUpdateContext& update, UiId id, const PlaybackPosition& position) const
        -> Result<empty, UiError> {
        auto&      ui     = update.document();
        const auto status = Slider::status(ui, id);
        if (! status || status->dragging) return Ok(empty {});
        const auto         sample = timeline.matching(position);
        const auto         ratio  = timeline.ratio(sample.position);
        mat::ProgressValue visual { .progress = ratio };
        if (sample.buffer)
            visual.buffer =
                Some(mat::ProgressValue::Buffer { sample.buffer->begin, sample.buffer->end });
        auto applied = Slider::set_value(ui, id, ratio);
        if (applied.is_err()) return applied;
        if (progress.set(visual).is_err() ||
            elapsed.set(whole_seconds(ratio * timeline.duration)).is_err())
            return Err(UiError::InvalidValue);
        return Ok(empty {});
    }
};

struct SeekState {
    NodeRef                reference;
    mat::ValueAction       on_change;
    SeekPositionUpdate     update;
    Scalar                 ratio;
    Option<PlaybackBuffer> buffer;
    bool                   enabled, dragging, live;
};

[[vui::compose]]
auto remember_seek_state(PlaybackTimeline timeline, const PlaybackPositionSource& source,
                         const PlaybackActions& actions) -> SeekState {
    const auto scrub = cx::state(Option<SeekScrub> {});
    const auto draft = scrub.get();
    const auto sample =
        timeline.matching(source.has_live_value() && draft ? cx::read(source.live) : source.sample);
    const auto reference = node();
    auto       send      = timeline.seek(actions);
    const bool enabled   = timeline.duration > 0 && timeline.entry.value && send;
    mat::ValueAction seek = [send = rstd::move(send), duration = timeline.duration, enabled](
                                Scalar value) {
        if (enabled) (*send)(unit_value(value) * duration);
    };
    observe_seek_drag(reference, scrub, seek);

    return {
        .reference = reference,
        .on_change =
            [scrub, seek](Scalar value) {
                if (auto current = vui::state::read(scrub.value()); current && current->value())
                    (void)scrub.set(Some(SeekScrub { unit_value(value), true }));
                else
                    seek(value);
            },
        .update   = { timeline, cx::state(mat::ProgressValue {}), cx::state(rstd::uint64_t {}) },
        .ratio    = draft ? draft->ratio : timeline.ratio(sample.position),
        .buffer   = sample.buffer,
        .enabled  = enabled,
        .dragging = bool(draft),
        .live     = source.has_live_value() && ! draft,
    };
}

struct SeekLayout {
    Scalar time_width, gap, slider_width;
    bool   wavy;
};

auto seek_layout(Scalar width, bool wavy) -> SeekLayout {
    const auto time_width =
        wavy ? bar_seek_time_width : min(playback_detail::seek_time_width, width / 4);
    const auto gap          = wavy ? bar_seek_gap : min(playback_detail::seek_gap, width / 16);
    const auto slider_width = width - 2 * (time_width + gap);
    return { time_width, gap, slider_width, wavy };
}

auto seek_track(const SeekState& seek, const mat::Theme& theme, bool wavy, bool playing)
    -> mat::SliderTrackContent {
    const bool wave = wavy && playing && ! seek.dragging;
    return [wavy,
            wave,
            live         = seek.live,
            ratio        = seek.ratio,
            source_value = seek.update.progress.value(),
            buffer       = seek.buffer,
            inactive     = theme.colors.surface_container_highest,
            buffered     = theme.colors.primary_container](const mat::SliderTrackScope& track) {
        mat::ProgressIndicatorOptions options {
            .progress    = Some(Scalar(ratio)),
            .extent      = Some(Scalar(track.style.length)),
            .thickness   = Some(Scalar(3)),
            .gap         = Some(Scalar(0)),
            .stop_size   = Some(Scalar(0)),
            .amplitude   = Some(wave ? Scalar(1.5) : Scalar(0)),
            .color       = Some(Color(track.style.active)),
            .track_color = Some(Color(track.enabled ? inactive : track.style.inactive)),
            .animate     = wave,
            .buffer = buffer ? Some(mat::ProgressBuffer { buffer->begin, buffer->end, buffered })
                             : None<mat::ProgressBuffer>(),
            .live_value = live ? source_value : vui::state::Value<mat::ProgressValue> {}
        };
        auto visual = wavy ? mat::linear_wavy_progress_indicator(rstd::move(options))
                           : mat::linear_progress_indicator(rstd::move(options));
        return with_semantics(cx::Stack { rstd::move(visual) }.hit_self(false),
                              { .exclude_subtree = true });
    };
}

[[vui::compose]]
auto seek_slider_args(const SeekState& seek, const PlaybackPositionSource& source,
                      const SeekLayout& layout, bool playing) -> mat::SliderArgs {
    const bool wavy         = layout.wavy;
    const auto theme        = mat::current_theme();
    const auto duration     = seek.update.timeline.duration;
    const auto variant      = wavy ? mat::SliderVariant::Expressive : mat::SliderVariant::Legacy;
    auto       style        = wavy ? mat::slider_style(theme, mat::SliderSize::ExtraSmall)
                                   : mat::slider_style(theme, variant);
    style.length            = layout.slider_width;
    if (! wavy) {
        style.thickness   = 3;
        style.thumb_shape = theme.shapes.full;
    }
    cx::OptionalContentFor<const mat::SliderThumbScope&> thumb;
    if (wavy) {
        style.thumb_size = 0;
        style.gap        = 0;
        thumb            = [](const mat::SliderThumbScope&) {
            return cx::Stack {};
        };
    }
    return {
        .label            = l10n::playback::playback_position(),
        .value            = source.has_live_value() ? Scalar(0) : seek.ratio,
        .on_change        = seek.on_change,
        .input            = { .keyboard_step = duration > 5 ? 5 / duration : 1 },
        .style            = Some(style),
        .reference        = Some(NodeRef(seek.reference)),
        .variant          = variant,
        .label_visibility = mat::SliderLabelVisibility::Automatic,
        .format_value =
            [duration](Scalar value) {
                return time_label(whole_seconds(unit_value(value) * duration));
            },
        .enabled = seek.enabled,
        .track   = seek_track(seek, theme, wavy, playing),
        .thumb   = rstd::move(thumb),
    };
}

[[vui::compose]]
auto seek_bar(const PlaybackState& snapshot, const PlaybackPositionSource& source,
              const PlaybackActions& actions, Scalar width, bool wavy = false) -> Element {
    const auto timeline = playback_timeline(snapshot);
    // A new queue entry or source must not inherit an active seek.
    auto slider_key =
        cx::Key { rstd::format("{}:{}", timeline.entry.value, timeline.epoch).as_str() };
    auto       scope    = group(slider_key);
    const auto seek     = remember_seek_state(timeline, source, actions);
    const auto duration = timeline.duration;
    const auto layout   = seek_layout(width, wavy);
    auto       control  = mat::slider(seek_slider_args(seek, source, layout, snapshot.playing));
    control     = observe_node(rstd::move(control),
                               seek.live ? source.live : vui::state::Value<PlaybackPosition> {},
                               seek.update,
                               timeline.refresh_keys());
    auto slider =
        (wavy ? bar_control(rstd::move(control), layout.slider_width)
              : cx::Stack { rstd::move(control) }.width(layout.slider_width).hit_self(false))
            .key(rstd::move(slider_key));
    const auto current = whole_seconds(seek.ratio * duration);
    const auto total   = whole_seconds(duration);
    const bool visible = wavy || duration > 0;
    return cx::Row {
        seek.live
            ? live_seek_timestamp(seek.update.elapsed.value(), layout.time_width, wavy, visible)
            : seek_timestamp(wavy ? current : current % 3600, layout.time_width, wavy, visible),
        rstd::move(slider),
        seek_timestamp(wavy ? total : total % 3600, layout.time_width, wavy, visible)
    }
        .gap(layout.gap)
        .align_x(Alignment::Center)
        .align_y(Alignment::Center)
        .hit_self(! wavy);
}

[[vui::compose]]
auto volume_control(const PlaybackState& snapshot, const PlaybackActions& actions,
                    const PlaybackIcons& icons, Scalar width) -> Element {
    constexpr Scalar icon_width   = 24;
    constexpr Scalar gap          = 8;
    const auto       theme        = mat::current_theme();
    const auto       volume     = unit_value(snapshot.volume.ratio);
    const bool       enabled = snapshot.connected && snapshot.can_set_volume && actions.set_volume;
    const auto       color   = enabled ? theme.colors.on_surface : theme.colors.on_surface_variant;
    const auto       slider_width = width - icon_width - gap;
    auto             style        = mat::slider_style(theme, mat::SliderSize::ExtraSmall);
    style.length                  = slider_width;
    auto       control            = mat::slider({
        .label = l10n::playback::volume(),
        .value = volume,
        .on_change =
            [set = actions.set_volume](Scalar value) {
                if (set) (*set)({ unit_value(value) });
            },
        .input   = { .keyboard_step = .05 },
        .style   = Some(style),
        .enabled = enabled,
    });
    const auto level = volume == 0 ? mute_icon : volume <= .5 ? quiet_icon : loud_icon;
    auto icon = cx::Stack { draw_icon({ icons.*level.source, level.fallback }, icon_width, color) }
                    .width(icon_width)
                    .height(icon_width)
                    .align_y(Alignment::Center)
                    .hit_self(false);
    return cx::Row { rstd::move(icon),
                     cx::Stack { rstd::move(control) }.width(slider_width).hit_self(false) }
        .gap(gap)
        .align_x(Alignment::Center)
        .align_y(Alignment::Center);
}

[[vui::compose]]
auto bar_text_button(Element content, String label, mat::ClickAction click, const mat::Theme& theme,
                     Size size, Scalar radius,
                     mat::ButtonIndication indication = {
                         .focus = mat::ButtonFocusIndication::InsetRing }) -> Element {
    auto style                     = mat::button_style(theme, mat::ButtonVariant::Text);
    style.minimum_width            = size.width;
    style.container_height         = size.height;
    style.minimum_interactive_size = 0;
    style.content_padding          = {};
    style.radius                   = radius;
    return mat::button({
        .label      = rstd::move(label),
        .on_click   = rstd::move(click),
        .variant    = mat::ButtonVariant::Text,
        .style      = Some(style),
        .indication = indication,
        .content =
            [content = rstd::move(content)] {
                return content;
            },
    });
}

[[vui::compose]]
auto bar_label(ref<str> value, const mat::Theme& theme, mat::TypographyRole role, Color color,
               Scalar width, Scalar height, String action_label,
               const OptionalAction<void()>& click) -> Element {
    auto label = cx::Stack { ink(value, theme, role, color) }
                     .layout({ .width = Some(width), .height = Some(height) })
                     .hit_self(false);
    if (! click) return label;
    return bar_text_button(with_semantics(rstd::move(label), { .exclude_subtree = true }),
                           rstd::move(action_label),
                           *click,
                           theme,
                           { width, height },
                           4);
}

[[vui::compose]]
auto bar_metadata(const PlaybackState& snapshot, const PlaybackViewOptions& options,
                  const PlaybackBarActions& media, const mat::Theme& theme, Scalar width, bool wide,
                  bool favorite) -> Element {
    constexpr Scalar cover_gap    = 12;
    constexpr Scalar favorite_gap = 4;
    const auto       edge         = min(width, wide ? Scalar(56) : Scalar(48));
    const auto       text_width = width - edge - cover_gap - (favorite ? target + favorite_gap : 0);
    Vec<Element>     fields;
    fields.push(cover_view(snapshot.track, options.icons, theme, edge, 10));
    if (text_width > 0) {
        Vec<Element> labels;
        const auto   title = track_title(snapshot.track);
        labels.push(
            bar_label(title.as_str(),
                      theme,
                      mat::TypographyRole::BodyMedium,
                      theme.colors.on_surface,
                      text_width,
                      24,
                      media.open_album ? l10n::playback::open_album_for(title.as_str()) : String {},
                      media.open_album));
        if (snapshot.track && ! snapshot.track->artist.is_empty())
            labels.push(bar_label(snapshot.track->artist.as_str(),
                                  theme,
                                  mat::TypographyRole::BodySmall,
                                  theme.colors.on_surface_variant,
                                  text_width,
                                  20,
                                  media.open_artists ? l10n::playback::open_artists_for(
                                                           snapshot.track->artist.as_str())
                                                     : String {},
                                  media.open_artists));
        fields.push(
            column(rstd::move(labels))
                .layout({ .width = Some<Scalar>(text_width), .gap = 2, .vertical = Alignment::Center })
                .hit_self(false));
    }
    Vec<Element> metadata;
    metadata.push(row(rstd::move(fields))
                      .layout({ .gap = cover_gap, .vertical = Alignment::Center })
                      .hit_self(false));
    if (favorite)
        metadata.push(bar_control(options.favorite->compose(vui::compose::Key { "favorite"_str })));
    return row(rstd::move(metadata))
        .layout({ .gap = favorite_gap, .vertical = Alignment::Center })
        .hit_self(false);
}

auto queue_move(const QueueRowList& entries, Index source, Index before)
    -> Option<MoveQueueEntry> {
    if (before == source || before == source + 1) return None();
    return Some(MoveQueueEntry {
        entries[usize(source)].entry_id,
        usize(before) == entries.len() ? None<QueueEntryId>()
                                       : Some(QueueEntryId(entries[usize(before)].entry_id)),
    });
}

struct QueueDragPreview {
    Index        source;
    QueueEntryId entry;
    Point        point;
    Scalar       grab_offset;
    friend auto  operator==(const QueueDragPreview&, const QueueDragPreview&) -> bool = default;
};

auto queue_drop(const LazyLayoutInfo& layout, const QueueRowList& entries,
                const QueueDragPreview& drag) -> Option<Index> {
    const auto size = layout.viewport_size;
    if (usize(layout.item_count) != entries.len() || usize(drag.source) >= entries.len() ||
        entries[usize(drag.source)].entry_id != drag.entry ||
        ! Rect { 0, 0, size.width, size.height }.contains(drag.point))
        return None();
    const auto    y = drag.point.y - drag.grab_offset + queue_row_height / 2;
    Option<Index> before, after;
    for (const auto& item : layout.visible_items()) {
        if (usize(item.index) >= entries.len() ||
            item.key != Some(vui::compose::Key { entries[usize(item.index)].entry_id.value }))
            return None();
        if (y < item.bounds.y + item.bounds.height / 2 && (! before || item.index < *before))
            before = Some(Index(item.index));
        if (! after || item.index >= *after) after = Some(item.index + 1);
    }
    return before ? before : after;
}

struct QueueDragStart {
    PointerKey   pointer;
    SequenceId   sequence;
    Index        index;
    QueueEntryId entry;
};

using QueueDragPress = Rc<Option<QueueDragStart>>;

auto primary_contact(const InputEvent& input) -> bool {
    return input.pointer_kind == PointerKind::Touch || input.button == PointerButton::Primary;
}

struct QueueHandleInput {
    QueueDragPress               press;
    Rc<const QueueRowList>    entries;
    Action<void(MoveQueueEntry)> move;
    Index                        index;

    void handle(EventContext& context, const RoutedEvent& event) {
        if (event.target != event.current || context.default_prevented()) return;
        const auto& input = event.input;
        if (input.type == EventType::PointerDown && primary_contact(input)) {
            *press.get() = Some(QueueDragStart {
                { input.device, input.pointer },
                input.sequence,
                index,
                (*entries)[usize(index)].entry_id,
            });
            return;
        }
        const bool keyboard = input.type == EventType::KeyDown;
        const bool semantic = input.type == EventType::SemanticAction;
        if (keyboard && (input.modifiers.alt || input.modifiers.control || input.modifiers.meta ||
                         input.modifiers.shift))
            return;
        const bool up   = (keyboard && input.key == vui::Key::Up) ||
                          (semantic && input.semantic_action == SemanticsAction::Decrement);
        const bool down = (keyboard && input.key == vui::Key::Down) ||
                          (semantic && input.semantic_action == SemanticsAction::Increment);
        if (! up && ! down) return;
        context.prevent_default();
        context.stop_propagation();
        if (input.repeat || (up && ! index) || (down && usize(index + 1) >= entries->len())) return;
        if (const auto command = queue_move(*entries, index, up ? index - 1 : index + 2); command)
            move(*command);
    }
};

struct QueueDragInput {
    struct Contact {
        QueueDragStart start;
        Point          origin, point;
        Scalar         grab_offset;
        bool           moving {};
    };

    QueueDragPress                  press;
    Rc<const QueueRowList>       entries;
    LazyState                       scroll;
    NodeRef                         viewport;
    State<Option<QueueDragPreview>> preview;
    Action<void(MoveQueueEntry)>    move;
    Option<Contact>                 contact;
    UiSession*                      session {};
    MotionRegistration              motion;

    auto attach(BehaviorContext&, rstd::rc::Weak<QueueDragInput>) -> ComposeResult<EffectLease>;

    void finish() {
        if (contact && contact->moving) (void)preview.set(None());
        contact = None();
    }

    auto drag_at(Point point) const -> QueueDragPreview {
        return { contact->start.index, contact->start.entry, point, contact->grab_offset };
    }

    auto scroll_delta(Size size) const -> Scalar {
        const auto point = contact->point;
        if (! Rect { 0, 0, size.width, size.height }.contains(point)) return 0;
        const auto edge = min(Scalar(48), size.height / 3);
        if (point.y < edge) return -12 * (1 - point.y / edge);
        if (point.y > size.height - edge) return 12 * (1 - (size.height - point.y) / edge);
        return 0;
    }

    auto sample(MotionContext& clock, FrameTiming) -> Result<MotionStatus, MotionError> {
        if (! contact || ! contact->moving) return Ok(MotionStatus::Idle);
        const auto layout = scroll.layout_info();
        const auto delta  = scroll_delta(layout.viewport_size);
        if (delta == 0 || (delta < 0 && ! layout.can_scroll_backward) ||
            (delta > 0 && ! layout.can_scroll_forward))
            return Ok(MotionStatus::Idle);
        const auto node = viewport.id();
        if (node.is_err()) return Ok(MotionStatus::Idle);
        auto metrics = ScrollView::metrics(session->document(), *node);
        if (metrics.is_ok()) {
            auto offset = metrics->offset;
            offset.y    = max(Scalar(0), min(metrics->maximum.y, offset.y + delta));
            if (offset == metrics->offset ||
                ScrollView::set_offset(session->document(), *node, offset).is_err())
                return Ok(MotionStatus::Idle);
        } else if (metrics.unwrap_err() != UiError::LayoutPending) {
            return Ok(MotionStatus::Idle);
        }
        const auto now  = clock.now_ns();
        auto       next = clock.request_tick(now + min(Serial(16'666'667), ~Serial {} - now));
        if (next.is_err()) return Err(next.unwrap_err());
        return Ok(MotionStatus::Running);
    }

    void handle(EventContext& context, const RoutedEvent& event) {
        const auto&      input = event.input;
        const PointerKey pointer { input.device, input.pointer };
        if (input.type == EventType::PointerDown) {
            if (! *press || (*press)->pointer != pointer || (*press)->sequence != input.sequence)
                return;
            const auto start = press.get()->take().unwrap();
            if (contact || usize(start.index) >= entries->len() ||
                (*entries)[usize(start.index)].entry_id != start.entry)
                return;
            const auto layout = scroll.layout_info();
            for (const auto& item : layout.visible_items()) {
                if (item.index != start.index ||
                    item.key != Some(vui::compose::Key { start.entry.value }))
                    continue;
                if (context.capture_pointer(PointerCaptureMode::Exclusive).is_ok()) {
                    const auto offset =
                        min(max(event.local.y - item.bounds.y, Scalar(0)), item.bounds.height);
                    contact = Some(Contact { start, event.local, event.local, offset });
                }
                break;
            }
        } else if (! contact) {
            return;
        } else if (input.type == EventType::KeyDown &&
                   (input.key == vui::Key::Escape || input.key == vui::Key::Cancel)) {
            finish();
        } else if (input.type == EventType::FocusLost && event.target == event.current) {
            finish();
            return;
        } else if (event.target != event.current || pointer != contact->start.pointer ||
                   input.sequence != contact->start.sequence) {
            return;
        } else {
            switch (input.type) {
            case EventType::CaptureGained: (void)context.focus(); return;
            case EventType::PointerMove: {
                contact->point = event.local;
                contact->moving |= __builtin_fabs(event.local.y - contact->origin.y) >= 4;
                if (! contact->moving) return;
                (void)preview.set(Some(drag_at(event.local)));
                if (scroll_delta(scroll.layout_info().viewport_size) != 0)
                    (void)session->motion().request(motion.id);
                break;
            }
            case EventType::PointerUp: {
                if (! primary_contact(input)) return;
                const auto             layout = scroll.layout_info();
                Option<MoveQueueEntry> command;
                if (contact->moving)
                    if (const auto drop = queue_drop(layout, *entries, drag_at(event.local)); drop)
                        command = queue_move(*entries, contact->start.index, *drop);
                finish();
                if (command) move(*command);
                break;
            }
            case EventType::PointerCancel:
            case EventType::CaptureLost: finish(); return;
            default: return;
            }
        }
        context.prevent_default();
        context.stop_propagation();
    }
};
} // namespace
} // namespace qcm::vui_ui

namespace rstd
{
template<>
struct Impl<vui::Behavior, qcm::vui_ui::QueueHandleInput>
    : ImplBase<qcm::vui_ui::QueueHandleInput> {
    void handle(vui::EventContext& context, const vui::RoutedEvent& event) {
        self().handle(context, event);
    }
};
template<>
struct Impl<vui::Behavior, qcm::vui_ui::QueueDragInput> : ImplBase<qcm::vui_ui::QueueDragInput> {
    void handle(vui::EventContext& context, const vui::RoutedEvent& event) {
        self().handle(context, event);
    }
};
template<>
struct Impl<vui::MotionDriver, qcm::vui_ui::QueueDragInput>
    : ImplBase<qcm::vui_ui::QueueDragInput> {
    auto sample(vui::MotionContext& context, vui::FrameTiming timing)
        -> Result<vui::MotionStatus, vui::MotionError> {
        return self().sample(context, timing);
    }
};
} // namespace rstd

namespace qcm::vui_ui
{
namespace
{
auto QueueDragInput::attach(BehaviorContext& context, rstd::rc::Weak<QueueDragInput> receiver)
    -> ComposeResult<EffectLease> {
    auto registration = context.session().motion().bind(receiver);
    if (registration.is_err()) return Err(ComposeError(ComposeStage::Effect, Some(UiError::Limit)));
    session = &context.session();
    motion  = registration.unwrap();
    return Ok(EffectLease([receiver] {
        if (auto live = receiver.upgrade()) {
            live->get()->motion.binding.disconnect();
            live->get()->finish();
        }
    }));
}

struct QueueHandle {
    using Node = QueueHandleInput;
    Node input;

    auto create() const -> ComposeResult<Node> { return Ok(Node(input)); }
    auto update(Node& node, BehaviorContext&) const -> ComposeResult<empty> {
        node = input;
        return Ok(empty {});
    }
};

struct QueueDrag {
    using Node = QueueDragInput;
    QueueDragPress                                press;
    Rc<const QueueRowList>                     entries;
    LazyState                                     scroll;
    NodeRef                                       viewport;
    vui::compose::State<Option<QueueDragPreview>> preview;
    Action<void(MoveQueueEntry)>                  move;

    auto create() const -> ComposeResult<Node> {
        return Ok(Node { press, entries, scroll, viewport, preview, move });
    }
    auto update(Node& node, BehaviorContext&) const -> ComposeResult<empty> {
        if (node.entries.get() != entries.get()) node.finish();
        node.entries  = entries;
        node.scroll   = scroll;
        node.viewport = viewport;
        node.move     = move;
        return Ok(empty {});
    }
};

[[vui::compose]]
auto queue_handle(QueueHandleInput input, PlaybackIcon source, ref<str> title) -> Element {
    const auto theme     = mat::current_theme();
    auto       semantics = SemanticsProperties {
        .role                = SemanticsRole::Button,
        .label               = l10n::playback::reorder_in_queue(title),
        .actions             = semantics_action_mask(SemanticsAction::Focus),
        .collection_position = Some(SemanticsPosition { input.index, 0 }),
    };
    if (input.index > 0) semantics.actions |= semantics_action_mask(SemanticsAction::Decrement);
    if (usize(input.index + 1) < input.entries->len())
        semantics.actions |= semantics_action_mask(SemanticsAction::Increment);
    auto handle =
        vui::compose::button(draw_icon({ source, drag_icon.fallback }, 24, theme.colors.on_surface),
                             [] {
                             },
                             vui::ButtonStyle { .normal  = { 0, 0, 0, 0 },
                                                .focused = theme.colors.surface_container_highest,
                                                .radius  = 8 },
                             { .pointer_enabled = false,
                               .first_key       = vui::Key::Unknown,
                               .second_key      = vui::Key::Unknown })
            .behavior(QueueHandle { rstd::move(input) })
            .width(queue_handle_size)
            .height(queue_handle_size)
            .align_y(Alignment::Center);
    return mat::tooltip_box({
        .anchor = with_semantics(rstd::move(handle), rstd::move(semantics)),
        .content =
            [] {
                return mat::plain_tooltip({ .label = l10n::playback::reorder_queue() });
            },
    });
}

struct QueueRows {
    Rc<const QueueRowList> entries;
    Option<QueueEntryId>   current;
    Scalar                 width, marker_width;
    PlaybackIcon           current_icon, drag_handle, remove_icon;

    auto count() const -> usize { return entries ? entries->len() : usize(); }
};

struct QueueRowActions {
    cx::OptionalAction<void(QueueEntryId)>   select, remove;
    cx::OptionalAction<void(MoveQueueEntry)> move;
    QueueDragPress                           press;

    auto on_select(QueueEntryId id) const -> cx::OptionalAction<void()> {
        if (! select) return {};
        return [jump = *select, id] { jump(id); };
    }
};

struct QueueList {
    QueueRows                       rows;
    QueueRowActions                 actions;
    LazyState                       scroll;
    State<Option<QueueDragPreview>> preview;
};

[[vui::compose]]
auto remember_queue_list(const QueueSnapshot& snapshot, const PlaybackActions& actions,
                         const QueueViewOptions& options, Scalar font_size) -> QueueList {
    const auto count = snapshot.entries ? snapshot.entries->len() : usize();
    require(count <= usize(~Index {}) - (options.radio_header ? usize(1) : usize()),
            "Queue exceeds the lazy list item limit"_str);
    const auto      digits = Scalar(rstd::format("{}", count.to_primitive()).len().to_primitive());
    const auto      can_remove = snapshot.connected && snapshot.can_remove;
    const auto      can_move   = can_remove && ! snapshot.radio && ! options.radio_header &&
                                 actions.move_entry && count > usize(1);
    const auto      press      = remember([] {
        return rstd::rc::make_rc<Option<QueueDragStart>>();
    });
    QueueRowActions events;
    if (snapshot.connected && snapshot.can_jump) events.select = actions.select_entry;
    if (can_remove) events.remove = actions.remove_entry;
    if (can_move) {
        events.move  = *actions.move_entry;
        events.press = press;
    }
    return {
        .rows    = { .entries      = snapshot.entries,
                     .current      = snapshot.current_entry_id,
                     .width        = view_width(options.width),
                     .marker_width = max(Scalar(24), digits * font_size * .6f + 2),
                     .current_icon = options.icons.current,
                     .drag_handle  = options.icons.drag_handle,
                     .remove_icon  = options.icons.remove },
        .actions = rstd::move(events),
        .scroll  = options.scroll,
        .preview = cx::state(None<QueueDragPreview>()),
    };
}

struct QueueDropTarget {
    QueueDragPreview drag;
    Index            before;
};

[[vui::compose]]
auto queue_drop_target(const QueueList& queue) -> Option<QueueDropTarget> {
    if (! queue.actions.move) return None();
    const auto drag = queue.preview.get();
    if (! drag) return None();
    const auto layout =
        cx::snapshot(cx::require(queue.scroll.layout_info_value(), cx::state_error));
    const auto before = queue_drop(layout.value(), *queue.rows.entries, *drag);
    if (! before) return None();
    return Some(QueueDropTarget { *drag, *before });
}

[[vui::compose]]
auto queue_displaced_row(Element row, const QueueList& queue, Index index) -> Element {
    auto style =
        NodeStyleBuilder {}.width(queue.rows.width).height(queue_row_height).hit_self(false);
    if (const auto drop = queue_drop_target(queue)) {
        const auto source = drop->drag.source;
        if (index == source) {
            style.visible(false).hit_test_visible(false);
        } else if (source < index && index < drop->before) {
            style.transform({ .ty = -queue_row_height });
        } else if (drop->before <= index && index < source) {
            style.transform({ .ty = queue_row_height });
        }
    }
    return cx::Stack { rstd::move(row) }.style(style.build());
}

constexpr Scalar queue_left_inset  = 16;
constexpr Scalar queue_right_inset = 4;

[[vui::compose]]
auto queue_track(const QueueRows& rows, Index index, const String& title,
                 cx::OptionalAction<void()> select) -> Element {
    const auto&      entry         = (*rows.entries)[usize(index)];
    const bool       current       = rows.current && *rows.current == entry.entry_id;
    const auto       marker_width  = rows.marker_width;
    const auto       theme         = mat::current_theme();
    constexpr Scalar gap           = 12;
    constexpr Scalar content_left  = queue_left_inset + queue_handle_size + gap;
    constexpr Scalar content_right = queue_right_inset + target + gap;
    const auto       title_width =
        max(Scalar(0), rows.width - content_left - marker_width - gap - content_right);

    return mat::list_item({
        .headline          = title.clone(),
        .state_description = current ? l10n::playback::current_track() : String {},
        .on_click          = select,
        .padding =
            Some(Insets { content_left, queue_row_padding, content_right, queue_row_padding }),
        .variant = mat::ListItemVariant::Baseline,
        .content =
            [source = rows.current_icon, current, index, theme, marker_width, title_width](
                const mat::ListItemScope& scope) {
                auto marker =
                    current ? draw_icon({ source, current_icon.fallback }, 24, theme.colors.primary)
                            : ink(rstd::format("{}", rstd::uint64_t(index) + 1).as_str(),
                                  theme,
                                  mat::TypographyRole::BodyMedium,
                                  theme.colors.on_surface.opacity(.6f),
                                  Alignment::Center);
                return cx::Row { cx::Stack { rstd::move(marker) }
                                     .width(marker_width)
                                     .align_y(Alignment::Center)
                                     .hit_test_visible(false),
                                 cx::Stack { ink(scope.headline(),
                                                 theme,
                                                 mat::TypographyRole::BodyMedium,
                                                 theme.colors.on_surface) }
                                     .width(title_width)
                                     .align_y(Alignment::Center)
                                     .hit_test_visible(false) }
                    .min_height(target)
                    .gap(gap)
                    .hit_test_visible(false);
            },
    });
}

[[vui::compose]]
auto queue_remove_button(QueueEntryId id, ref<str> title, PlaybackIcon source,
                         const cx::OptionalAction<void(QueueEntryId)>& remove_entry) -> Element {
    auto remove = mat::icon_button({
        .label = l10n::playback::remove_track_from_queue(title),
        .on_click =
            [remove_entry, id] {
                if (remove_entry) (*remove_entry)(id);
            },
        .enabled = bool(remove_entry),
        .content =
            [source](const mat::ButtonContentScope& s) {
                return draw_icon({ source, remove_icon.fallback }, s.icon_size, s.color);
            },
    });
    return mat::tooltip_box({
        .anchor  = rstd::move(remove),
        .options = { .enabled = bool(remove_entry) },
        .content =
            [] {
                return mat::plain_tooltip({ .label = l10n::playback::remove_from_queue() });
            },
    });
}

[[vui::compose]]
auto queue_row(const QueueRows& rows, Index index, const QueueRowActions& actions) -> Element {
    const auto& entry = (*rows.entries)[usize(index)];
    const auto  id    = entry.entry_id;
    const auto  title = entry.title.is_empty() ? l10n::playback::unknown_track()
                                               : String::make(entry.title.as_str());
    auto        item  = queue_track(rows, index, title, actions.on_select(id));
    // Keep the handle and remove action outside the row's pressable subtree.
    auto handle = actions.move ? queue_handle({ actions.press, rows.entries, *actions.move, index },
                                              rows.drag_handle,
                                              title.as_str())
                               : draw_icon({ rows.drag_handle, drag_icon.fallback },
                                           24,
                                           mat::current_theme().colors.on_surface);
    auto remove = queue_remove_button(id, title.as_str(), rows.remove_icon, actions.remove);
    return cx::Stack { cx::Stack { rstd::move(item) }
                           .align_x(Alignment::Stretch)
                           .align_y(Alignment::Stretch)
                           .hit_self(false),
                       cx::Stack { rstd::move(handle) }.style(
                           NodeStyleBuilder {}
                               .width(queue_handle_size)
                               .height(queue_handle_size)
                               .vertical(Alignment::Center)
                               .transform(Transform { .tx = queue_left_inset })
                               .hit_self(false)
                               .build()),
                       cx::Stack { rstd::move(remove) }.style(
                           NodeStyleBuilder {}
                               .width(target)
                               .height(target)
                               .horizontal(Alignment::End)
                               .vertical(Alignment::Center)
                               .transform(Transform { .tx = -queue_right_inset })
                               .hit_self(false)
                               .build()) }
        .width(rows.width)
        .height(queue_row_height)
        .hit_self(false);
}

[[vui::compose]]
auto queue_drag_preview(const QueueList& queue) -> Element {
    const auto drop = queue_drop_target(queue);
    if (! drop) return {};
    const auto  theme = mat::current_theme();
    const auto& drag  = drop->drag;
    auto        row   = queue_row(queue.rows, drag.source, {});
    return with_semantics(cx::Stack { rstd::move(row) }.style(
                              NodeStyleBuilder {}
                                  .width(queue.rows.width)
                                  .height(queue_row_height)
                                  .background(theme.colors.surface_container_highest)
                                  .radius(8)
                                  .transform({ .ty = drag.point.y - drag.grab_offset })
                                  .enabled(false)
                                  .hit_test_visible(false)
                                  .build()),
                          { .exclude_subtree = true });
}

[[vui::compose]]
auto remember_queue_items(const QueueList& queue, const Rc<const RemountContent>& radio_header)
    -> cx::LazyContent {
    const auto& rows    = queue.rows;
    const auto& actions = queue.actions;
    const auto  inputs  = EffectKeys { by_identity(rows.entries),
                                       StableValue { rows.current },
                                       rows.width,
                                       rows.marker_width,
                                       StableValue { rows.current_icon },
                                       StableValue { rows.drag_handle },
                                       StableValue { rows.remove_icon },
                                       actions.select,
                                       actions.remove,
                                       actions.move,
                                       queue.scroll,
                                       by_identity(radio_header) };
    return remember_lazy_content(inputs, [&](LazyListScope& list) {
        if (radio_header)
            list.item({ .key = Some(cx::Key { queue_radio_header_key }) }, *radio_header);
        const auto count = queue.rows.count();
        if (count != usize())
            list.items(rows.entries,
                       { .key =
                             [](const QueueEntry& entry) {
                                 return cx::Key { entry.entry_id.value };
                             } },
                       [queue](Index index, const QueueEntry&) -> Element {
                           auto row = queue_row(queue.rows, index, queue.actions);
                           if (! queue.actions.move) return row;
                           return queue_displaced_row(rstd::move(row), queue, index);
                       });
        else
            list.item({ .key = Some(cx::Key { "queue-empty"_str }) }, [] {
                const auto theme = mat::current_theme();
                return ink(l10n::playback::queue_is_empty().as_str(),
                           theme,
                           mat::TypographyRole::BodyMedium,
                           theme.colors.on_surface_variant,
                           Alignment::Center)
                    .padding(16);
            });
    });
}

[[vui::compose]]
auto playback_lyrics(const PlaybackState& snapshot, const PlaybackPositionSource& source,
                     const PlaybackActions& actions, LyricsData lyrics, Size size, bool visible,
                     LyricsFeedback feedback) -> Element {
    const auto timeline = playback_timeline(snapshot);
    auto   entry = snapshot.track ? cx::Key { timeline.entry.value } : cx::Key { "no-entry"_str };
    Scalar seconds {};
    if (visible && ! snapshot.busy && ! feedback.loading && ! feedback.error && lyrics &&
        ! lyrics->is_empty() && (*lyrics)[usize()].timed) {
        const auto sample =
            timeline.matching(source.has_live_value() ? cx::read(source.live) : source.sample);
        seconds = sample.position.seconds;
    }
    return lyrics_pane(rstd::move(lyrics),
                       rstd::move(entry),
                       seconds,
                       size,
                       visible,
                       timeline.seek(actions),
                       rstd::move(feedback),
                       snapshot.busy);
}
struct PlayBarLayout {
    static constexpr Scalar leading_inset = 16;
    Size                    size;
    Scalar inner_width, gap, metadata_width, transport_width, auxiliary_width, volume_width;
    bool   wide, show_order, show_favorite, show_more;
};

auto play_bar_layout(const PlaybackViewOptions& options, const PlaybackBarActions& media)
    -> PlayBarLayout {
    constexpr Scalar trailing_inset = 12;
    constexpr Scalar section_gap    = 12;
    const auto       width          = finite(options.width) ? max(Scalar(0), options.width) : 360;
    const bool       wide           = play_bar_is_wide(width);
    const bool       show_order     = width >= 760;
    const bool       show_favorite  = width >= 820 && options.favorite;
    const bool       show_more      = wide && media.more;
    const auto inner_width = max(Scalar(0), width - PlayBarLayout::leading_inset - trailing_inset);
    const auto       volume_width   = options.volume_popup ? target : Scalar(120);
    const auto       auxiliary_width =
        wide ? volume_width + target * (1 + show_order + show_more) : min(inner_width, 2 * target);
    const auto gap        = min(section_gap, inner_width - auxiliary_width);
    const auto main_width = inner_width - auxiliary_width - (wide ? 2 : 1) * gap;
    const auto metadata_width =
        wide ? min(min(Scalar(300), width * .29), main_width - bar_min_center_width) : main_width;
    return { .size            = { width, play_bar_height(width) },
             .inner_width     = inner_width,
             .gap             = gap,
             .metadata_width  = metadata_width,
             .transport_width = main_width - metadata_width,
             .auxiliary_width = auxiliary_width,
             .volume_width    = volume_width,
             .wide            = wide,
             .show_order      = show_order,
             .show_favorite   = show_favorite,
             .show_more       = show_more };
}

[[vui::compose]]
auto play_bar_auxiliary(const PlaybackState& snapshot, const PlaybackPositionSource& position,
                        const PlaybackActions& actions, const PlaybackViewOptions& options,
                        const PlaybackBarActions& media, const PlayBarLayout& layout) -> Element {
    const auto   button_width = layout.wide ? target : layout.auxiliary_width / 2;
    Vec<Element> auxiliary;
    if (! layout.wide)
        auxiliary.push(
            bar_control(play_button(snapshot,
                                    actions,
                                    options.icons,
                                    options.compact_play_button ? PlayButtonLayout::Compact
                                                                : PlayButtonLayout::Mini,
                                    position),
                        button_width)
                .key(vui::compose::Key { "bar-play"_str }));
    if (layout.show_order)
        auxiliary.push(bar_control(order_button(snapshot, actions, options.icons))
                           .key(vui::compose::Key { "bar-order"_str }));
    auxiliary.push(bar_control(icon_button(queue_icon.resolve(options.icons),
                                           l10n::playback::queue(),
                                           actions.control.is_some(),
                                           dispatch(actions, PlaybackControl::OpenQueue)),
                               button_width)
                       .key(vui::compose::Key { "bar-queue"_str }));
    if (layout.wide && options.volume_popup) {
        const auto icon = snapshot.volume.ratio == 0    ? mute_icon
                          : snapshot.volume.ratio <= .5 ? quiet_icon
                                                        : loud_icon;
        auxiliary.push(bar_control(icon_button(icon.resolve(options.icons),
                                               l10n::playback::volume(),
                                               snapshot.connected && snapshot.can_set_volume,
                                               options.volume_popup->open))
                           .key(vui::compose::Key { "floating-volume"_str })
                           .reference(options.volume_popup->anchor));
    } else if (layout.wide) {
        auxiliary.push(
            bar_control(volume_control(snapshot, actions, options.icons, layout.volume_width),
                        layout.volume_width)
                .key(vui::compose::Key { "bar-volume"_str }));
    }
    if (layout.show_more)
        auxiliary.push(bar_control(media.more->compose(vui::compose::Key { "more"_str }))
                           .key(vui::compose::Key { "bar-more"_str }));
    return row(rstd::move(auxiliary))
        .layout({ .width    = Some<Scalar>(layout.auxiliary_width),
                  .height   = Some<Scalar>(target),
                  .vertical = Alignment::Center })
        .hit_self(false)
        .key(vui::compose::Key { "bar-auxiliary"_str });
}
} // namespace
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
auto mini_play_bar(PlaybackState snapshot, PlaybackPositionSource position, PlaybackActions actions,
                   PlaybackViewOptions options, PlaybackBarActions media) -> Element {
    const auto   theme  = mat::current_theme();
    const auto   layout = play_bar_layout(options, media);
    Vec<Element> sections;
    if (layout.metadata_width > 0)
        sections.push(bar_metadata(snapshot,
                                   options,
                                   media,
                                   theme,
                                   layout.metadata_width,
                                   layout.wide,
                                   layout.show_favorite)
                          .key(vui::compose::Key { "bar-metadata"_str }));
    if (layout.wide)
        sections.push(
            cx::Column { transport(snapshot, actions, options.icons),
                         seek_bar(snapshot, position, actions, layout.transport_width, true) }
                .layout({ .width    = Some<Scalar>(layout.transport_width),
                          .height   = Some(bar_transport_height + target),
                          .vertical = Alignment::End })
                .hit_self(false)
                .key(vui::compose::Key { "bar-transport"_str }));
    sections.push(play_bar_auxiliary(snapshot, position, actions, options, media, layout));

    Vec<Element> layers;
    // Keep expansion behind the controls so their input never bubbles through it.
    if (actions.control) {
        auto expand = bar_text_button(
            native(LayoutKind::Leaf).hit_test_visible(false),
            l10n::playback::open_now_playing(),
            dispatch(actions, PlaybackControl::Expand),
            theme,
            layout.size,
            8,
            { .press = false, .hover = false, .focus = mat::ButtonFocusIndication::InsetRing });
        layers.push(cx::with_pointer_cursors(rstd::move(expand),
                                             { .hover = Some(CursorShape::PointingHand) })
                        .key(cx::Key { "bar-expand"_str }));
    }
    layers.push(row(rstd::move(sections))
                    .style(NodeStyleBuilder {}
                               .width(layout.inner_width)
                               .height(layout.size.height)
                               .gap(layout.gap)
                               .transform({ .tx = PlayBarLayout::leading_inset })
                               .hit_self(false)
                               .build())
                    .key(vui::compose::Key { "bar-sections"_str }));
    auto bar_style =
        NodeStyleBuilder {}.width(layout.size.width).height(layout.size.height).radius(8);
    if (! options.transparent_background) bar_style.background(theme.colors.surface_container);
    return stack(rstd::move(layers)).style(bar_style.build());
}

auto mini_play_bar(PlaybackSnapshot snapshot, PlaybackActions actions,
                   PlaybackViewOptions options, PlaybackBarActions media) -> Element {
    return mini_play_bar(snapshot,
                         snapshot.position_source(),
                         rstd::move(actions),
                         rstd::move(options),
                         rstd::move(media));
}

namespace
{
struct PlayingLayout {
    Size   page, header, pane;
    Scalar content_width, spacing, pane_padding, title_height, cover_edge;
    bool   wide, lyrics_only, scroll;
};

auto playing_layout(const PlaybackState& snapshot, const PlaybackViewOptions& options,
                    const mat::Theme& theme) -> PlayingLayout {
    const auto       width         = finite(options.width) ? max(Scalar(0), options.width) : 360;
    const auto       height        = finite(options.height) ? max(Scalar(0), options.height) : 500;
    const bool       wide          = options.show_lyrics && width >= lyrics_split_width;
    const bool       lyrics_only   = options.show_lyrics && ! wide && options.lyrics_only;
    constexpr Scalar header_inset  = 12;
    const auto       header_width  = max(Scalar(0), width - 2 * header_inset);
    const auto       header_height = min(height, target + header_inset);
    const auto       body_height   = height - header_height;
    const auto       pane_width    = wide ? width / 2 : width;
    const auto       content_width = max(Scalar(0), pane_width - 2 * playback_detail::playback_pane_inset);
    const auto       room         = unit_value((body_height - 360) / 180);
    const auto       spacing      = 6 + 6 * room;
    const auto       title_margin = 4 + 8 * room;
    const auto       pane_padding = 4 + 8 * room;
    const auto       album        = snapshot.track ? snapshot.track->album.as_str() : ""_str;
    const auto       artist       = snapshot.track ? snapshot.track->artist.as_str() : ""_str;
    const auto       title_height =
        theme.typography.get(mat::TypographyRole::TitleLarge).line_height + 2 * title_margin;
    const auto line_height   = theme.typography.get(mat::TypographyRole::BodyMedium).line_height;
    const auto other_lines   = Scalar(! album.is_empty()) + Scalar(! artist.is_empty());
    const auto height_budget = body_height - 2 * pane_padding - title_height -
                               other_lines * line_height - 3 * target - (4 + other_lines) * spacing;
    const auto cover_edge =
        min(min(max(Scalar(240), width / 4), content_width), max(Scalar(0), height_budget));

    return { .page          = { width, height },
             .header        = { header_width, header_height },
             .pane          = { pane_width, body_height },
             .content_width = content_width,
             .spacing       = spacing,
             .pane_padding  = pane_padding,
             .title_height  = title_height,
             .cover_edge    = cover_edge,
             .wide          = wide,
             .lyrics_only   = lyrics_only,
             .scroll        = height_budget < 0 };
}

[[vui::compose]]
auto playing_header(const PlayingLayout& layout, const PlaybackActions& actions,
                    const PlaybackViewOptions& options) -> Element {
    Vec<Element> header;
    header.push(icon_button(collapse_icon.resolve(options.icons),
                            layout.lyrics_only ? l10n::playback::back_to_playback()
                                               : l10n::playback::collapse_now_playing(),
                            actions.control.is_some(),
                            dispatch(actions,
                                     layout.lyrics_only ? PlaybackControl::HideLyrics
                                                        : PlaybackControl::Collapse))
                    .align_y(Alignment::End));
    if (! layout.wide && ! layout.lyrics_only && options.show_lyrics) {
        mat::OptionalButtonSlot leading;
        if (options.lyrics_icon) leading = mat::button_icon_slot(options.lyrics_icon());
        header.push(mat::button({
                                    .label    = l10n::playback::lyrics(),
                                    .on_click = dispatch(actions, PlaybackControl::ShowLyrics),
                                    .enabled  = actions.control.is_some(),
                                    .variant  = mat::ButtonVariant::Text,
                                    .leading  = rstd::move(leading),
                                })
                        .align_x(Alignment::End)
                        .align_y(Alignment::End));
    }

    return stack(rstd::move(header))
        .width(layout.header.width)
        .height(layout.header.height)
        .align_x(Alignment::Center);
}

constexpr Scalar control_gap   = 5;
constexpr Scalar control_width = 5 * target + 4 * control_gap;

[[vui::compose]]
auto playback_buttons(const PlaybackState& snapshot, const PlaybackActions& actions,
                      const PlaybackViewOptions& options) -> Element {
    auto favorite = options.favorite
                        ? options.favorite->compose(vui::compose::Key { "favorite"_str })
                        : Element {};
    return cx::Row { cx::Stack { rstd::move(favorite) }.width(target).height(target).hit_self(
                         false),
                     icon_button(previous_icon.resolve(options.icons),
                                 l10n::playback::previous(),
                                 snapshot.connected && snapshot.can_previous && actions.control,
                                 dispatch(actions, PlaybackControl::Previous)),
                     play_button(snapshot, actions, options.icons),
                     icon_button(next_icon.resolve(options.icons),
                                 l10n::playback::next(),
                                 snapshot.connected && snapshot.can_next && actions.control,
                                 dispatch(actions, PlaybackControl::Next)),
                     order_button(snapshot, actions, options.icons) }
        .gap(control_gap)
        .align_x(Alignment::Center);
}

[[vui::compose]]
auto playing_controls(const PlayingLayout& layout, const PlaybackState& snapshot,
                      PlaybackPositionSource position, const PlaybackActions& actions,
                      const PlaybackViewOptions& options) -> Element {
    const auto   theme  = mat::current_theme();
    const auto   album  = snapshot.track ? snapshot.track->album.as_str() : ""_str;
    const auto   artist = snapshot.track ? snapshot.track->artist.as_str() : ""_str;
    Vec<Element> detail;
    if (layout.cover_edge > 0)
        detail.push(cover_view(snapshot.track, options.icons, theme, layout.cover_edge, 16));
    const auto title = track_title(snapshot.track);
    detail.push(cx::Stack { ink(title.as_str(),
                                theme,
                                mat::TypographyRole::TitleLarge,
                                theme.colors.on_surface,
                                Alignment::Center,
                                true) }
                    .width(layout.content_width)
                    .height(layout.title_height)
                    .hit_self(false));
    for (const auto label : { album, artist })
        if (! label.is_empty())
            detail.push(ink(label,
                            theme,
                            mat::TypographyRole::BodyMedium,
                            theme.colors.on_surface,
                            Alignment::Center));
    detail.push(playback_buttons(snapshot, actions, options));
    if (layout.content_width > 0) {
        const auto seek_width = min(layout.content_width, playback_detail::seek_row_width);
        detail.push(cx::Stack { seek_bar(snapshot, position, actions, seek_width) }
                        .width(seek_width)
                        .height(target)
                        .align_x(Alignment::Center)
                        .hit_self(false));
    }
    auto detail_actions = elements({ icon_button(queue_icon.resolve(options.icons),
                                                 l10n::playback::queue(),
                                                 actions.control.is_some(),
                                                 dispatch(actions, PlaybackControl::OpenQueue)) });
    if (options.detail_actions)
        detail_actions.push(
            options.detail_actions->compose(vui::compose::Key { "track-actions"_str }));

    detail.push(
        cx::Stack { row(rstd::move(detail_actions)).align_x(Alignment::End).gap(control_gap) }
            .width(min(control_width, layout.content_width))
            .height(target)
            .align_x(Alignment::Center)
            .hit_self(false));
    Vec<Element> body;
    if (options.show_lyrics && ! layout.wide && ! layout.lyrics_only && actions.control) {
        // Secondary pointer target; the visible Lyrics button owns keyboard and semantics.
        body.push(with_semantics(focusable(pressable({},
                                                     dispatch(actions, PlaybackControl::ShowLyrics),
                                                     { .focus_on_press = false }),
                                           Focusability::Never)
                                     .align_x(Alignment::Stretch)
                                     .align_y(Alignment::Stretch),
                                 { .exclude_subtree = true })
                      .key(vui::compose::Key { "lyrics-tap-target"_str }));
    }
    body.push(column(rstd::move(detail))
                  .width(layout.content_width)
                  .gap(layout.spacing)
                  .align_x(Alignment::Center)
                  .align_y(Alignment::Center)
                  .hit_self(false)
                  .key(vui::compose::Key { "playback-controls"_str }));
    auto playback_body = stack(rstd::move(body))
                             .width(layout.pane.width)
                             .min_height(layout.pane.height)
                             .padding(layout.pane_padding);
    // A scroll view without overflow still competes with the player's dismiss drag.
    if (layout.scroll)
        playback_body = scroll_view(rstd::move(playback_body), { .motion = { .enabled = true } });
    return cx::Stack { rstd::move(playback_body) }.style(NodeStyleBuilder {}
                                                             .width(layout.pane.width)
                                                             .height(layout.pane.height)
                                                             .horizontal(Alignment::Start)
                                                             .visible(! layout.lyrics_only)
                                                             .hit_test_visible(! layout.lyrics_only)
                                                             .build());
}

} // namespace

auto now_playing_page(PlaybackState snapshot, PlaybackPositionSource position,
                      PlaybackActions actions, PlaybackViewOptions options) -> Element {
    const auto theme    = mat::current_theme();
    const auto layout   = playing_layout(snapshot, options, theme);
    auto       header   = playing_header(layout, actions, options);
    auto       controls = playing_controls(layout, snapshot, position, actions, options);
    auto       lyrics =
        playback_lyrics(snapshot,
                        position,
                        actions,
                        snapshot.track ? options.lyrics : LyricsData {},
                        layout.pane,
                        layout.wide || layout.lyrics_only,
                        snapshot.track ? rstd::move(options.lyrics_feedback) : LyricsFeedback {})
            .align_x(Alignment::End);
    auto page = cx::Column { rstd::move(header),
                             cx::Stack { rstd::move(controls), rstd::move(lyrics) }
                                 .width(layout.page.width)
                                 .height(layout.pane.height) }
                    .width(layout.page.width)
                    .height(layout.page.height);
    if (! options.transparent_background) page = rstd::move(page).background(theme.colors.surface);
    return page;
}

auto now_playing_page(PlaybackSnapshot snapshot, PlaybackActions actions,
                      PlaybackViewOptions options) -> Element {
    return now_playing_page(
        snapshot, snapshot.position_source(), rstd::move(actions), rstd::move(options));
}

auto play_queue_actions(const QueueSnapshot& snapshot, const PlaybackActions& actions,
                        const PlaybackIcons& icons, Option<String> restart_label,
                        bool restart_busy) -> Element {
    Vec<Element> items;
    if (restart_label || snapshot.can_restart_radio)
        items.push(icon_button(restart_icon.resolve(icons),
                               restart_label && ! restart_label->is_empty()
                                   ? rstd::move(restart_label).unwrap()
                                   : l10n::playback::restart_radio(),
                               snapshot.connected && actions.control && ! restart_busy,
                               dispatch(actions, PlaybackControl::RestartRadio)));
    items.push(icon_button(clear_icon.resolve(icons),
                           l10n::playback::clear_queue(),
                           snapshot.connected && snapshot.can_remove && actions.control &&
                               snapshot.entries && ! snapshot.entries->is_empty(),
                           dispatch(actions, PlaybackControl::ClearQueue)));
    return row(rstd::move(items)).gap(0);
}

auto queue_content_height(const QueueSnapshot& snapshot) -> Scalar {
    const auto count = snapshot.entries ? snapshot.entries->len() : usize();
    return 16 + queue_row_height * max(Scalar(1), Scalar(count.to_primitive())) +
           (snapshot.radio && snapshot.exhausted ? Scalar(32) : Scalar(0));
}

auto queue_radio_header_height(const LazyLayoutInfo& layout) -> Option<Scalar> {
    const auto key = vui::compose::Key { queue_radio_header_key };
    for (const auto& item : layout.visible_items())
        if (item.key && *item.key == key) return Some(Scalar(item.bounds.height));
    return None();
}

auto play_queue(QueueSnapshot snapshot, PlaybackActions actions, QueueViewOptions options)
    -> Element {
    const auto       theme     = mat::current_theme();
    constexpr Scalar inset     = 8;
    const auto       font_size = theme.typography.get(mat::TypographyRole::BodyMedium).size;
    const auto       queue     = remember_queue_list(snapshot, actions, options, font_size);
    const auto       width     = queue.rows.width;
    const auto       height =
        finite(options.viewport_height) ? max(Scalar(0), options.viewport_height) : 320;
    const auto   viewport_height = max(Scalar(0), height - max(Scalar(0), options.bottom_inset));
    Vec<Element> body;
    const auto   status_height =
        snapshot.radio && snapshot.exhausted ? min(Scalar(32), viewport_height) : 0;
    if (status_height > 0)
        body.push(ink(l10n::playback::no_more_radio_tracks().as_str(),
                      theme,
                      mat::TypographyRole::BodyMedium,
                      theme.colors.on_surface_variant,
                      Alignment::Center)
                      .key(vui::compose::Key { "queue-status"_str })
                      .width(width)
                      .height(status_height));
    const auto list_height = max(Scalar(0), viewport_height - status_height);
    const auto viewport    = vui::compose::node();
    auto       list        = lazy_column({ .state            = queue.scroll,
                                           .padding          = { 0, inset, 0, inset },
                                           .estimated_extent = queue_row_height },
                                         remember_queue_items(queue, options.radio_header))
                                 .key(cx::Key { "queue-viewport"_str })
                                 .reference(viewport)
                                 .width(width)
                                 .height(list_height);
    auto area = cx::Stack { page_scrollbar(rstd::move(list), viewport), queue_drag_preview(queue) }
                    .key(vui::compose::Key { "queue-list"_str })
                    .style(NodeStyleBuilder {}
                               .width(width)
                               .height(list_height)
                               .clip({ true, { 0, 0, width, list_height }, 0 })
                               .build());
    // The ScrollView starts its own pan when it gains capture. Capture on its wrapper instead.
    if (queue.actions.move)
        area = focusable(rstd::move(area))
                   .behavior(QueueDrag { queue.actions.press,
                                         queue.rows.entries,
                                         queue.scroll,
                                         viewport,
                                         queue.preview,
                                         *queue.actions.move });
    body.push(rstd::move(area));
    return column(rstd::move(body)).width(width).height(height);
}
} // namespace qcm::vui_ui
