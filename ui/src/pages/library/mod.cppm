export module qcm.vui_ui:pages.library;
import :l10n.browse;
import :l10n.album;
import :media.browse;
import :images.covers;
import :media.description;
import :icons;
import :media.actions;
import :media.cards;
import :components.page_scrollbar;
import :media.song_row;
import :memory;
import rstd;
import vui.material3;
import vui.material3.tokens.foundation;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace cx  = vui::compose;
namespace mat = vui::material3;

export namespace qcm::vui_ui
{
struct AlbumSummary {
    SmallStr    id;
    SmallStr    title, artist;
    vui::Index  track_count {};
    Option<i32> publish_year;
};

struct AlbumTrack {
    // Unique within the album, including repeated occurrences of one song.
    SmallStr                           row_key;
    i64                                song_id {};
    SmallStr                           title, artist;
    SmallStr                           duration;
    vui::Index                         track_number {};
    bool                               can_play { true };
    SmallStr                           sort_title;
    Option<rstd::time::OffsetDateTime> publish_time;
    f64                                duration_ms, popularity;
};

struct AlbumDisc {
    vui::Index              number { 1 };
    StoreVector<AlbumTrack> tracks { store_allocator() };
};

struct AlbumDetail {
    AlbumSummary           album;
    SmallStr               release_date;
    SmallStr               description;
    StoreVector<AlbumDisc> discs { store_allocator() };
    BrowseRows             artist_credits;
};

using AlbumRowList     = StoreVector<AlbumSummary>;
using AlbumLibraryData = rstd::rc::Rc<const AlbumRowList>;
using AlbumDetailData  = rstd::rc::Rc<const AlbumDetail>;

class AlbumLibraryResults {
    struct Page {
        AlbumLibraryData rows;
        usize            end;
    };
    StoreVector<Page> pages_ { store_allocator() };

    void add(AlbumLibraryData rows) {
        if (rows && ! rows->is_empty()) {
            auto end = len() + rows->len();
            pages_.push({ rstd::move(rows), end });
        }
    }

public:
    explicit AlbumLibraryResults(AlbumLibraryData rows = {}) { add(rstd::move(rows)); }

    auto len() const -> usize {
        return pages_.is_empty() ? usize() : pages_[pages_.len() - usize(1)].end;
    }
    auto is_empty() const -> bool { return pages_.is_empty(); }

    auto operator[](usize index) const -> const AlbumSummary& {
        usize lo, hi = pages_.len();
        while (lo < hi) {
            const auto mid = lo + (hi - lo) / usize(2);
            if (index < pages_[mid].end)
                hi = mid;
            else
                lo = mid + usize(1);
        }
        const auto start = lo == usize() ? usize() : pages_[lo - usize(1)].end;
        return (*pages_[lo].rows)[index - start];
    }

    auto appended(AlbumLibraryData rows) const -> rstd::rc::Rc<const AlbumLibraryResults> {
        auto result = make_store_rc<AlbumLibraryResults>();
        result.get()->pages_.reserve(pages_.len() + usize(1));
        for (const auto& page : pages_.as_slice()) result.get()->pages_.push(Page(page));
        result.get()->add(rstd::move(rows));
        return result.to_const();
    }
};

using AlbumResults = rstd::rc::Rc<const AlbumLibraryResults>;

struct AlbumTrackSelection {
    SmallStr row_key;
    i64      song_id {};
};

enum class AlbumLibraryMode
{
    Grid,
    List
};
enum class AlbumGridSubtitle
{
    Credit,
    PublicationYear
};
enum class AlbumListEmptyTracks
{
    Count,
    NoTrack
};
enum class AlbumLibraryFooter
{
    None,
    Loading,
    Error,
    End
};

using RetryAlbumAppend = cx::OptionalAction<void()>;

struct AlbumAppendControls {
    vui::state::Value<AlbumLibraryFooter> status;
    RetryAlbumAppend                      retry;
};

using OpenAlbum              = cx::Action<void(String)>;
using ActivateAlbumTrack     = cx::Action<void(AlbumTrackSelection)>;
using ChangeAlbumLibraryMode = cx::Action<void(AlbumLibraryMode)>;

struct AlbumDetailActions {
    cx::OptionalAction<void()>                append;
    bool                                      can_append {};
    Option<bool>                              favorite;
    bool                                      favorite_pending {};
    cx::OptionalAction<void()>                toggle_favorite;
    cx::OptionalAction<void(MediaActivation)> open_artist;
    cx::OptionalAction<void(String)>          open_description;
    OptionalChooseRelatedArtists              choose_artists;

    auto operator==(const AlbumDetailActions&) const -> bool = default;
};

struct AlbumLibraryOptions {
    struct DetailHeader {
        cx::RemountContent      profile;
        cx::RemountContent      controls;
        cx::LazyRangeDecoration pane;
    };

    AlbumLibraryMode                 mode { AlbumLibraryMode::Grid };
    cx::GridCells                    grid_cells { cx::GridCells::adaptive(140) };
    AlbumLibraryFooter               footer { AlbumLibraryFooter::None };
    Option<vui::Insets>              padding;
    vui::PaddingValues               content_padding;
    MediaFocusTarget                 focus;
    RetryAlbumAppend                 retry;
    rstd::rc::Rc<const DetailHeader> detail_header;
    // Match ItemView's spacing on both grid axes without changing list segments.
    vui::Scalar        grid_spacing { 12 };
    bool               card_background { true }; // False matches the plain DGrid album card.
    AlbumGridSubtitle  grid_subtitle { AlbumGridSubtitle::Credit };
    MediaActionsHandle actions {};
    cx::OptionalAction<void(String)> play_album {};
    AlbumListEmptyTracks             list_empty_tracks { AlbumListEmptyTracks::Count };
    bool                             list_joins_toolbar {};
};

void style_library_row(mat::ListItemArgs& args, const mat::Theme& theme, vui::Index index,
                       vui::Index count, bool joins_toolbar) {
    args.segment = mat::list_item_segment(index, count);
    if (! joins_toolbar || index != 0) return;

    constexpr unsigned bottom_corners = 0b1100;
    auto               shapes         = mat::list_item_shapes(theme, args.segment);
    shapes.normal                     = shapes.normal.with_corners(bottom_corners);
    shapes.selected                   = shapes.selected.with_corners(bottom_corners);
    shapes.pressed                    = shapes.pressed.with_corners(bottom_corners);
    shapes.hovered                    = shapes.hovered.with_corners(bottom_corners);
    if (shapes.focused) shapes.focused = Some(shapes.focused->with_corners(bottom_corners));
    args.shapes = Some(shapes);
}

auto album_library_data_range_key() -> cx::Key { return cx::Key { "library-albums"_str }; }

auto detail_pane_decoration(const mat::Theme& theme, bool compact, vui::Scalar trailing_outset = 0)
    -> cx::LazyRangeDecoration {
    return { .color = theme.colors.surface,
             .radii = compact ? vui::CornerRadii {} : mat::tokens::ShapeTokens::CornerLarge.radii,
             .trailing_outset = trailing_outset };
}

auto detail_profile(const mat::Theme& theme, vui::Scalar width, bool compact, bool wide,
                    Vec<cx::Element> children, vui::Scalar padding = 16) -> cx::Element {
    const auto radius = compact ? 0 : mat::tokens::ShapeTokens::CornerValueLarge;
    auto       modifier =
        cx::Modifier {}.width(width).background(theme.colors.background, radius).padding(padding);
    if (wide)
        return cx::row({ .modifier = modifier, .gap = 16, .hit_self = false },
                       rstd::move(children));
    return cx::column({ .modifier = modifier, .gap = 16, .hit_self = false }, rstd::move(children));
}

auto detail_metadata(cx::Element profile, vui::Scalar width, vui::Scalar item_spacing)
    -> cx::Element {
    using namespace vui;
    const auto gap = rstd::cmp::max(Scalar(0), Scalar(16) - item_spacing);
    return cx::column(
        { .modifier = cx::Modifier {}.width(width), .hit_self = false },
        { rstd::move(profile), cx::native(LayoutKind::Leaf).height(gap).hit_test_visible(false) });
}
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
enum class AlbumTrackSort
{
    TrackNumber,
    Title,
    SortTitle,
    PublishTime,
    Duration,
    Popularity
};

struct AlbumTrackOrder {
    AlbumTrackSort field { AlbumTrackSort::TrackNumber };
    bool           ascending { true };
};

struct AlbumDiscOrder {
    usize              disc;
    StoreVector<usize> tracks;
};

struct AlbumDisplay {
    AlbumDetailData             detail;
    AlbumTrackOrder             order;
    StoreVector<AlbumDiscOrder> discs { store_allocator() };
    bool                        show_discs {};
};
using AlbumDisplayData = rstd::rc::Rc<const AlbumDisplay>;

export struct AlbumViewMemory {
    AlbumDisplayData display;
};

} // namespace qcm::vui_ui

export namespace qcm::vui_ui
{
[[vui::compose]]
auto album_library(AlbumResults albums, cx::LazyState scroll, OpenAlbum open, vui::Size viewport,
                   const AlbumLibraryOptions& options) -> cx::Element;

// The parent provides a bounded viewport. Keep scroll across grid/list changes and use unique album
// IDs.
[[vui::compose]]
auto album_library(AlbumResults albums, cx::LazyState scroll, OpenAlbum open,
                   const AlbumLibraryOptions&                 options = {},
                   cx::OptionalAction<void(AlbumLibraryMode)> change  = {}) -> cx::Element;

[[vui::compose]]
auto album_library(AlbumLibraryData albums, cx::LazyState scroll, OpenAlbum open,
                   const AlbumLibraryOptions&                 options = {},
                   cx::OptionalAction<void(AlbumLibraryMode)> change  = {}) -> cx::Element;

struct [[pmacro::derive("rstd::Clone")]] AlbumDetailArgs {
    AlbumDetailData                               detail;
    cx::LazyState                                 scroll;
    cx::OptionalAction<void(AlbumTrackSelection)> activate;
    bool                                          compact;
    MediaActionsHandle                            actions {};
    AlbumDetailActions                            commands {};
    Option<vui::Size>                             viewport {};
    rstd::rc::Rc<AlbumViewMemory>                 memory {};
    Option<CurrentSong>                           current_song {};
};

// Use an independent scroll state for each album. Row keys and disc numbers must be unique.
[[vui::compose]]
auto album_detail(AlbumDetailArgs args) -> cx::Element;

[[vui::compose]]
auto album_artist_picker(BrowseRows artists, ActivateMedia select, mat::ClickAction close)
    -> cx::Element;
} // namespace qcm::vui_ui
