export module qcm.vui_ui:media.song_row;
import :backend.entities;
import :media.browse;
import :icons;
import :l10n.playback;
import :media.actions;
import :media.song_row_tags;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::rc::make_rc;
using rstd::rc::Rc;

namespace cx  = vui::compose;
namespace mat = vui::material3;

export namespace qcm::vui_ui
{
using CurrentSong = vui::state::Value<i64>;

struct SongRowModel {
    i64                   id {};
    Rc<const SongTags>    tags;
    Option<f64>           duration;
    Option<bool>          favorite;
    bool                  pending {}, enabled {}, can_play {};

    auto operator==(const SongRowModel& other) const -> bool {
        return id == other.id && tags.get() == other.tags.get() && duration == other.duration &&
               favorite == other.favorite && pending == other.pending && enabled == other.enabled &&
               can_play == other.can_play;
    }
};

} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
struct SongRowWatch {
    Option<BackendEntities::SongObservation> observation;
};

[[vui::compose]]
auto song_row_model(i64 id, const SongRowHandle& access) -> SongRowModel {
    auto       watch    = cx::remember([] {
        return make_rc<SongRowWatch>();
    });
    const auto attached = cx::state(false);
    // Observing allocates a graph cell; do it only after the row is committed.
    cx::effect({}, [access, id, watch, attached](cx::CommittedContext&) mutable {
        auto lease = access->watch(id);
        if (! lease) return cx::EffectLease {};
        watch.get()->observation = rstd::move(lease);
        (void)attached.set(true);
        return cx::EffectLease([watch, attached]() mutable {
            watch.get()->observation = None();
            (void)attached.set(false);
        });
    });
    auto       facts    = attached.get() && watch->observation
                              ? BackendEntities::SongObservation::facts(
                                    cx::snapshot(watch->observation->value()).value())
                              : access->read(id);
    const auto activity = cx::read(access->activity);
    return { .id       = id,
             .tags     = rstd::move(facts.tags),
             .duration = facts.duration,
             .favorite = facts.favorite,
             .pending  = activity.writing && activity.song == id,
             .enabled  = facts.favorite.is_some() && ! activity.writing,
             .can_play = facts.can_play };
}

[[vui::compose]]
auto song_favorite_button(const SongRowModel& model, const SongRowAccess& actions) -> cx::Element {
    const bool selected = model.favorite && *model.favorite;
    auto       label =
        selected ? l10n::playback::remove_from_favorites() : l10n::playback::add_to_favorites();
    auto button = mat::icon_toggle_button({
        .label   = label.clone(),
        .checked = selected,
        .on_change =
            [id = model.id, write = actions.set_favorite](bool value) {
                write(id, value);
            },
        .enabled = model.enabled,
        .content =
            [selected, pending = model.pending](const mat::ButtonContentScope& style) {
                if (pending)
                    return mat::circular_progress_indicator(
                        { .extent = Some(vui::Scalar(18)),
                          .label  = l10n::playback::updating_favorite() });
                return mat::symbol(
                           icons::favorite(), style.icon_size, style.color, selected ? 1 : 0)
                    .unwrap();
            },
    });
    return mat::tooltip_box({
        .anchor = rstd::move(button),
        .content =
            [label = rstd::move(label)] {
                return mat::plain_tooltip({ .label = label.clone() });
            },
    });
}
} // namespace
} // namespace qcm::vui_ui

export namespace qcm::vui_ui
{
[[vui::compose]]
auto with_song_row(i64 id, const MediaActionsHandle& actions,
                   cx::ContentFor<const SongRowModel&> render) -> cx::Element {
    if (! actions || ! actions->song_rows || id <= i64()) return render(SongRowModel {});
    auto group = cx::group(cx::Key { vui::Serial(id.to_primitive()) });
    return render(song_row_model(id, actions->song_rows));
}

auto song_row_support_slot(ref<str> subtitle, const SongRowModel& model)
    -> Option<mat::ListItemSlot> {
    if (! model.tags || model.tags->is_empty()) return None();
    return Some(mat::ListItemSlot {
        [text = String::make(subtitle), tags = model.tags](const mat::ListItemScope& scope) {
            const auto theme = mat::current_theme();
            return song_row_tags(text.as_str(), tags->as_slice(), scope, theme);
        } });
}

[[vui::compose]]
auto song_row_trailing(const SongRowModel& model, const MediaActionsHandle& actions,
                       const MediaKey& key, ref<str> title, ref<str> fallback_duration, bool wide,
                       const mat::ListItemScope& scope, Option<MediaKey> source = {})
    -> cx::Element {
    using namespace vui;
    Vec<cx::Element> controls;
    if (wide) {
        const auto duration = song_duration_text(model.duration);
        const auto label    = duration.is_empty() ? fallback_duration : duration.as_str();
        if (! label.is_empty())
            controls.push(scope.text(label)
                              .align_y(Alignment::Center)
                              .hit_test_visible(false)
                              .key(cx::Key { "duration"_str }));
        if (actions && actions->song_rows)
            controls.push(
                song_favorite_button(model, *actions->song_rows).key(cx::Key { "favorite"_str }));
    }
    if (actions)
        controls.push(media_actions_button(*actions, key, title, rstd::move(source))
                          .key(cx::Key { "song-menu"_str }));
    return cx::row(rstd::move(controls)).gap(4);
}

auto is_current_song(i64 current_song, i64 song_id) -> bool {
    return song_id > i64() && current_song == song_id;
}

auto set_song_row_title_color(mat::ListItemColors& colors, bool current, const mat::Theme& theme)
    -> void {
    if (! current) return;
    colors.normal.headline   = theme.colors.primary;
    colors.disabled.headline = theme.colors.primary;
}

auto song_row_marker(vui::Index number, bool current, const mat::Theme& theme,
                     vui::Scalar width = 32) -> mat::ListItemSlot {
    using namespace vui;

    constexpr Scalar icon_size = 24;
    auto             format    = theme.typography.get(mat::TypographyRole::BodyMedium).format();
    format.alignment           = TextAlignment::Center;
    format.max_lines           = 1;
    format.overflow            = TextOverflow::Ellipsis;
    return [number,
            current,
            width,
            primary    = theme.colors.primary,
            text_style = TextFormatValue(format)](const mat::ListItemScope& scope) {
        Vec<cx::Element> children;
        if (current) {
            children.push(mat::symbol(icons::equalizer(), icon_size, primary).unwrap());
        } else if (number) {
            const auto label = rstd::format("{}", number);
            children.push(cx::text(label.as_str())
                              .format(text_style.view())
                              .color(scope.color.opacity(.6f))
                              .align_x(Alignment::Stretch)
                              .align_y(Alignment::Center)
                              .hit_test_visible(false));
        }
        return cx::stack(rstd::move(children))
            .width(width)
            .height(icon_size)
            .hit_test_visible(false);
    };
}
} // namespace qcm::vui_ui
