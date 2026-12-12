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

using SeekAction = Action<void(Scalar)>;

struct LyricsState {
    LazyState         scroll;
    Remembered<Index> committed;
    Index             count;
    bool              timed;
};

[[vui::compose]]
auto remember_lyrics_state(const LyricsData& lyrics) -> LyricsState {
    const auto length = lyrics ? lyrics->len() : usize();
    require(length <= usize(~Index {}), "Lyrics exceed the lazy list item limit"_str);
    const auto count = Index(length.to_primitive());
    return { remember_lazy_state(),
             remember_ref<Index>({ by_identity(lyrics) },
                                 [count] {
                                     return count;
                                 }),
             count,
             count != 0 && (*lyrics)[usize()].timed };
}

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
auto current_lyric_index(const LyricsState& state, const LyricsData& lyrics, Scalar position,
                         bool playback_busy) -> Index {
    if (! state.timed) return state.count;
    const auto previous = *require(state.committed.get());
    if (playback_busy) return previous;
    const auto current = current_lyric(*lyrics, state.count, position);
    if (current != previous) {
        on_commit([committed = state.committed, current]() -> ComposeResult<empty> {
            auto slot = committed.get();
            if (slot.is_err()) return Err(slot.unwrap_err());
            *slot.unwrap() = current;
            return Ok(empty {});
        });
    }
    return current;
}

auto lyric_colors(const mat::Theme& theme) -> mat::ListItemColors {
    auto colors                   = mat::list_item_colors(theme);
    colors.normal.container       = colors.selected.container =
        colors.disabled.container = { 0, 0, 0, 0 };
    return colors;
}

[[vui::compose]]
auto lyric_text(ref<str> label, bool current) -> Element {
    const auto theme = mat::current_theme();
    auto       style = theme.typography.get(mat::TypographyRole::TitleLarge);
    style.weight     = 600;
    style.tracking   = 0;
    auto format      = style.format();
    format.max_lines = 0;
    format.wrap      = TextWrap::WordOrCharacter;
    format.alignment = TextAlignment::Center;
    return text(label)
        .format(format)
        .color(theme.colors.on_surface.opacity(current ? 1.f : .8f))
        .align_x(Alignment::Stretch);
}

[[vui::compose]]
auto lyric_row(const LyricLine& line, Index index, const SeekAction& seek) -> Element {
    const auto presentation = read(lyric_presentation).value;
    const bool current      = line.timed && presentation.current == index;
    return mat::list_item({
        .headline          = String::make(line.text.as_str()),
        .state_description = current ? l10n::playback::current_lyric() : String {},
        .on_click          = action_if(line.timed, [seek, at = line.seconds] { seek(at); }),
        .enabled           = ! line.timed || presentation.seekable,
        .padding           = Some(Insets { 16, 8, 16, 8 }),
        .colors            = Some(lyric_colors(mat::current_theme())),
        .variant           = mat::ListItemVariant::Baseline,
        .content =
            [current](const mat::ListItemScope& scope) {
                return lyric_text(scope.headline(), current);
            },
    });
}

[[vui::compose]]
auto lyric_status(const LyricsFeedback& feedback) -> Element {
    const auto theme = mat::current_theme();
    const auto   center = NodeStyleBuilder {}.horizontal(Alignment::Center).build();
    Vec<Element> items;
    if (feedback.loading) {
        items.push(cx::Stack {
            mat::circular_progress_indicator(
                { .extent = Some(Scalar(32)), .label = l10n::playback::loading_lyrics() }) }
                       .style(center));
    } else {
        auto label       = ! feedback.error ? l10n::playback::no_lyrics_available()
                           : ! feedback.error->detail.is_empty()
                               ? String::make(feedback.error->detail.as_str())
                           : feedback.error->kind == LyricsErrorKind::Unsupported
                               ? l10n::playback::lyrics_not_supported()
                               : l10n::playback::could_not_load_lyrics();
        auto format      = theme.typography.get(mat::TypographyRole::BodyMedium).format();
        format.alignment = TextAlignment::Center;
        auto status      = text(label.as_str())
                               .format(format)
                               .color(theme.colors.on_surface_variant)
                               .style(center);
        items.push(with_semantics(rstd::move(status),
                                  { .role = SemanticsRole::Text, .label = rstd::move(label) }));
        if (feedback.error && feedback.retry)
            items.push(mat::button({ .label    = l10n::playback::retry(),
                                     .on_click = *feedback.retry,
                                     .variant  = mat::ButtonVariant::Text })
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
auto lyric_follow_effect(const LyricsData& lyrics, NodeRef viewport, LazyState scroll, Size size,
                         Index target) -> void {
    const auto scrolling = cx::state(false);
    auto       aligned   = remember([] {
        return make_store_rc<LyricFollowGeometry>();
    });
    effect({ viewport },
           [viewport, scrolling](CommittedContext& context) -> ComposeResult<EffectLease> {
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

    if (scrolling.get()) return;
    on_change({ by_identity(lyrics), target, size },
              [aligned, lyrics, scroll, size, target, scrolling]() mutable -> ComposeResult<empty> {
                  auto live = vui::state::read(scrolling.value());
                  if (live.is_err()) return Err(cx::state_error(live.unwrap_err()));
                  if (live->value()) return Ok(empty {});
                  const bool immediate =
                      aligned->data.get() != lyrics.get() || aligned->viewport != size;
                  constexpr auto center = LazyScrollAlignment::Center;
                  auto result = immediate
                                    ? scroll.request_scroll_to_item(target, 0, center)
                                    : scroll.animate_scroll_to_item(target, 0, 250'000'000, center);
                  if (result.is_err())
                      return Err(ComposeError(ComposeStage::Effect, Some(result.unwrap_err())));
                  *aligned.get() = { lyrics, size };
                  return Ok(empty {});
              });
}

[[vui::compose]]
auto lyric_list(const LyricsData& lyrics, const LyricsState& state, NodeRef viewport, Size size,
                const SeekAction& seek) -> Element {
    auto rows = remember_lazy_content({ by_identity(lyrics), seek }, [&](LazyListScope& list) {
        list.items(lyrics,
                   { .key =
                         [](const LyricLine& line) {
                             return cx::Key { line.id };
                         } },
                   [seek](Index index, const LyricLine& line) {
                       return lyric_row(line, index, seek);
                   });
    });
    const auto padding = state.timed ? size.height / 2 : Scalar(12);
    return lazy_column({ .state            = state.scroll,
                         .padding          = { 0, padding, 0, padding },
                         .spacing          = 4,
                         .estimated_extent = 56 },
                       rstd::move(rows))
        .reference(viewport)
        .width(size.width)
        .height(size.height);
}
} // namespace

auto lyrics_pane(LyricsData lyrics, cx::Key entry, Scalar position, Size size, bool visible,
                 LyricSeek seek, LyricsFeedback feedback, bool playback_busy) -> Element {
    auto       track_scope = group(rstd::move(entry));
    const auto state       = remember_lyrics_state(lyrics);
    if (! visible) return cx::Stack {};

    size.height = rstd::cmp::max(Scalar(0), size.height);
    if (state.count == 0 || feedback.loading || feedback.error)
        return cx::Stack {
            lyric_status(feedback).width(size.width).height(size.height)
        };
    if (size.width <= 0 || size.height <= 0) return cx::Stack {};

    const auto current  = current_lyric_index(state, lyrics, position, playback_busy);
    const auto viewport = node();
    if (state.timed)
        lyric_follow_effect(
            lyrics, viewport, state.scroll, size, current == state.count ? Index(0) : current);

    const auto presentation = LyricPresentation { current, seek.is_some() };
    const auto activate     = remember_action([seek = rstd::move(seek)](Scalar seconds) {
        if (seek) (*seek)(seconds);
    });
    return cx::Stack { provide({ lyric_presentation.provides(StableValue { presentation }) },
                               [lyrics, state, viewport, size, activate] {
                                   return page_scrollbar(
                                       lyric_list(lyrics, state, viewport, size, activate),
                                       viewport);
                               })
                           .width(size.width)
                           .height(size.height) };
}
} // namespace qcm::vui_ui
