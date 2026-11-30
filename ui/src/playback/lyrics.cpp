module qcm.vui_ui;
import :playback.lyrics;
import :components.page_scrollbar;
import :l10n.playback;
import :memory;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;
using namespace vui;
using namespace vui::compose;
using rstd::rc::Rc;

namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
namespace
{
struct LyricPresentation {
    Index       current {};
    bool        seekable {};
    friend auto operator==(const LyricPresentation&, const LyricPresentation&) -> bool = default;
};

const CompositionLocal<StableValue<LyricPresentation>> lyric_presentation { StableValue {
    LyricPresentation {} } };
using LyricSeek = Option<Action<void(Scalar)>>;

struct CommittedLyric {
    LyricsData data; // Prevents reuse of the address used as the key.
    Index      index;
};

auto current_lyric(const LyricLines& lyrics, Index count, Scalar seconds) -> Index {
    if (! finite(seconds)) return count;
    const auto position = seconds + .05;
    Index      first = 0, last = count;
    while (first < last) {
        const auto  middle = first + (last - first) / 2;
        const auto& line   = lyrics[usize(middle)];
        if (line.timed && line.seconds <= position)
            first = middle + 1;
        else
            last = middle;
    }
    return first == 0 ? count : first - 1;
}

[[vui::compose]]
auto lyric_row(LyricsData lyrics, Index index, const Action<void(Scalar)>& seek) -> Element {
    const auto  presentation = read(lyric_presentation).value().value;
    const auto  theme        = require(mat::current_theme());
    const auto& line         = (*lyrics.get())[usize(index)];
    const bool  current      = line.timed && presentation.current == index;
    const float opacity      = current ? 1.f : .8f;
    const auto  ink   = theme.colors.on_surface.modulate({ opacity, opacity, opacity, opacity });
    auto        style = theme.typography.get(mat::TypographyRole::TitleLarge);
    style.weight      = 600;
    style.tracking    = 0;
    auto colors       = mat::list_item_colors(theme);
    colors.normal.container       = colors.selected.container =
        colors.disabled.container = { 0, 0, 0, 0 };
    mat::ListItemSlots slots {
        .headline = String::make(line.text.as_str()),
        .headline_content =
            Some(mat::ListItemSlot { [lyrics, index, style, ink](const mat::ListItemScope&) {
                auto format      = style.format();
                format.max_lines = 0;
                format.wrap      = TextWrap::WordOrCharacter;
                format.alignment = TextAlignment::Center;
                return text((*lyrics.get())[usize(index)].text.as_str())
                    .format(format)
                    .color(ink)
                    .style(NodeStyleBuilder {}.horizontal(Alignment::Stretch).build());
            } }),
        .state_description = current ? l10n::playback::current_lyric() : String {},
    };
    mat::ListItemOptions options { .enabled = ! line.timed || presentation.seekable,
                                   .padding = Some(Insets { 16, 8, 16, 8 }),
                                   .colors  = Some(colors),
                                   .variant = mat::ListItemVariant::Baseline };
    if (! line.timed) return mat::list_item(rstd::move(slots), rstd::move(options));
    return mat::list_item(rstd::move(slots),
                          mat::ClickAction { [seek, seconds = line.seconds] {
                              seek(seconds);
                          } },
                          rstd::move(options));
}

[[vui::compose]]
auto lyric_status(const mat::Theme& theme, const LyricsFeedback& feedback) -> Element {
    const auto   center = NodeStyleBuilder {}.horizontal(Alignment::Center).build();
    Vec<Element> items;
    if (feedback.loading) {
        items.push(cx::Stack {
            mat::circular_progress_indicator(
                { .extent = Some(Scalar(32)), .label = l10n::playback::loading_lyrics() }) }
                       .style(center));
    } else {
        auto       label  = ! feedback.error ? l10n::playback::no_lyrics_available()
                            : ! feedback.error->detail.is_empty()
                                ? String::make(feedback.error->detail.as_str())
                            : feedback.error->kind == LyricsErrorKind::Unsupported
                                ? l10n::playback::lyrics_not_supported()
                                : l10n::playback::could_not_load_lyrics();
        auto       format = theme.typography.get(mat::TypographyRole::BodyMedium).format();
        format.alignment  = TextAlignment::Center;
        auto status       = text(label.as_str())
                                .format(format)
                                .color(theme.colors.on_surface_variant)
                                .style(center);
        items.push(with_semantics(rstd::move(status),
                                  { .role = SemanticsRole::Text, .label = rstd::move(label) }));
        if (feedback.error && feedback.retry)
            items.push(mat::button(l10n::playback::retry(),
                                   *feedback.retry,
                                   { .variant = mat::ButtonVariant::Text })
                           .style(center));
    }
    return cx::Stack { column(rstd::move(items))
                           .style(NodeStyleBuilder {}
                                      .horizontal(Alignment::Center)
                                      .vertical(Alignment::Center)
                                      .gap(8)
                                      .padding(16)
                                      .build()) };
}

struct LyricFollowGeometry {
    LyricsData data;
    Size       viewport;
};

[[vui::compose]]
auto follow_lyrics(Element list, LyricsData lyrics, cx::Key data_key, NodeRef viewport,
                   LazyState scroll, Size size, Index target) -> Element {
    const auto scrolling = cx::state(false);
    auto       aligned   = *require(remember<Rc<LyricFollowGeometry>>([] {
                                return make_store_rc<LyricFollowGeometry>();
                                    }).get());
    effect({}, [viewport, scrolling](CommittedContext& context) -> ComposeResult<EffectLease> {
        auto id = context.resolve(viewport);
        if (id.is_err()) return Err(id.unwrap_err());
        auto binding = ScrollView::on_user_scroll_activity(
            context.session().document(), id.unwrap(), [scrolling](bool active) {
                (void)scrolling.set(active);
            });
        if (binding.is_err())
            return Err(ComposeError(ComposeStage::Effect, Some(binding.unwrap_err())));
        return Ok(EffectLease([binding = binding.unwrap()]() mutable {
            binding.disconnect();
        }));
    });

    if (cx::read(scrolling.value()).value()) return list;
    effect(EffectKeys { data_key,
                        cx::Key { Serial(target) },
                        cx::Key { __builtin_bit_cast(Serial, size.width) },
                        cx::Key { __builtin_bit_cast(Serial, size.height) } },
           [aligned, lyrics, scroll, size, target, scrolling](
               CommittedContext&) mutable -> ComposeResult<EffectLease> {
               const auto live = vui::state::read(scrolling.value());
               if (! live || live->value()) return Ok(EffectLease {});
               const bool immediate =
                   aligned->data.get() != lyrics.get() || aligned->viewport != size;
               constexpr auto center = LazyScrollAlignment::Center;
               auto result = immediate
                                 ? scroll.request_scroll_to_item(target, 0, center)
                                 : scroll.animate_scroll_to_item(target, 0, 250'000'000, center);
               if (result.is_err())
                   return Err(ComposeError(ComposeStage::Effect, Some(result.unwrap_err())));
               *aligned.get() = { lyrics, size };
               return Ok(EffectLease {});
           });
    return list;
}
} // namespace
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
auto lyrics_pane(LyricsData lyrics, vui::compose::Key entry, Scalar position, Size size,
                 bool visible, LyricSeek seek, LyricsFeedback feedback,
                 bool playback_busy) -> Element {
    auto track_scope = group(entry);
    auto scroll      = *require(remember<LazyState>([] {
                               return LazyState {};
                                }).get());

    const auto length = lyrics ? lyrics->len() : usize();
    require(length <= usize(~Index {}), "Lyrics exceed the lazy list item limit"_str);
    const auto count     = Index(length.to_primitive());
    const auto data_key  = cx::Key { Serial(reinterpret_cast<rstd::uintptr_t>(lyrics.get())) };
    const auto committed = cx::remember<CommittedLyric>(EffectKeys { data_key }, [lyrics, count] {
        return CommittedLyric { lyrics, count };
    });
    if (! visible) return cx::Stack {};

    const auto theme       = require(mat::current_theme());
    const bool has_lyrics  = count != 0 && ! feedback.loading && ! feedback.error;
    const bool has_timed   = has_lyrics && (*lyrics)[usize()].timed;
    const auto list_height = rstd::cmp::max(Scalar(0), size.height);

    Element list;
    if (has_lyrics && size.width > 0 && list_height > 0) {
        auto current = count;
        if (has_timed) {
            const auto previous = require(committed.get())->index;
            current = playback_busy ? previous : current_lyric(*lyrics.get(), count, position);
            if (current != previous) {
                cx::on_commit(
                    [committed, current](cx::CommittedContext&) -> cx::ComposeResult<empty> {
                        auto slot = committed.get();
                        if (slot.is_err()) return Err(slot.unwrap_err());
                        slot.unwrap()->index = current;
                        return Ok(empty {});
                    });
            }
        }
        const bool seekable = seek.is_some();
        const auto activate =
            remember_action(Action<void(Scalar)> { [seek = rstd::move(seek)](Scalar seconds) {
                if (seek) (*seek)(seconds);
            } });
        // Keep the lazy provider stable as playback advances, including while browsing manually.
        const auto items =
            *require(remember<LazyContent>(EffectKeys { data_key }, [lyrics, count, activate] {
                         LazyContent rows;
                         require(rows.items(
                             count,
                             [lyrics, activate] [[vui::compose]] (Index index) {
                                 return lyric_row(lyrics, index, activate);
                             },
                             [lyrics](Index index) {
                                 return LazyItemInfo { .key = Some(vui::compose::Key {
                                                           (*lyrics.get())[usize(index)].id }) };
                             }));
                         return rows;
                     }).get());

        const auto       viewport   = node();
        constexpr Scalar row_extent = 56;
        const auto       padding    = has_timed ? list_height / 2 : Scalar(12);
        auto column = lazy_column(items,
                                  { .padding          = { 0, padding, 0, padding },
                                    .spacing          = 4,
                                    .estimated_extent = row_extent },
                                  scroll)
                          .style(NodeStyleBuilder {}.width(size.width).height(list_height).build())
                          .reference(viewport);
        list        = provide({ lyric_presentation.provides(
                                  StableValue { LyricPresentation { current, seekable } }) },
                              page_scrollbar(rstd::move(column), viewport));
        if (has_timed)
            list = follow_lyrics(rstd::move(list),
                                 lyrics,
                                 data_key,
                                 viewport,
                                 scroll,
                                 { size.width, list_height },
                                 current == count ? Index(0) : current);
    } else if (! has_lyrics) {
        list = lyric_status(theme, feedback);
    }
    return cx::Stack { rstd::move(list).style(
        NodeStyleBuilder {}.width(size.width).height(list_height).build()) };
}
} // namespace qcm::vui_ui
