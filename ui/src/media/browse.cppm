export module qcm.vui_ui:media.browse;
import :l10n.album;
import :l10n.browse;
import :memory;
import rstd;
import vui.material3;

using namespace rstd::prelude;

namespace cx = vui::compose;

export namespace qcm::vui_ui
{
enum class [[pmacro::derive("rstd::PartialEq", "rstd::Eq", "rstd::Hash")]] MediaKind
{
    Album,
    Playlist,
    AlbumArtist,
    Artist,
    Song
};

struct [[pmacro::derive("rstd::PartialEq", "rstd::Eq", "rstd::Hash")]] MediaKey {
    MediaKind kind;
    SmallStr  id;

    MediaKey(MediaKind kind, ref<str> id): kind(kind), id(store_text(id)) {}
    MediaKey(MediaKind kind, i64 id)
        : kind(kind), id(id > i64() ? store_format("{}", id) : SmallStr()) {}
    MediaKey(const MediaKey& other): kind(other.kind), id(other.id.clone()) {}
    MediaKey(MediaKey&&) = default;
    auto operator=(MediaKey other) -> MediaKey& {
        kind = other.kind;
        id   = rstd::move(other.id);
        return *this;
    }

    auto numeric_id() const -> Option<i64> {
        auto value = rstd::from_str<i64>(id.as_str());
        return value && *value > i64() ? Some(i64(*value)) : None();
    }
};

struct [[pmacro::derive("rstd::PartialEq")]] MediaActivation {
    MediaKey key;
    unsigned section {};
    cx::Key  item_key { vui::Serial(0) };
};

using ActivateMedia = cx::Action<void(MediaActivation)>;

struct [[pmacro::derive("rstd::PartialEq", "rstd::Eq")]] BrowseCounts {
    Option<i64> albums, songs, tracks;
};

struct [[pmacro::derive("rstd::PartialEq", "rstd::Eq")]] BrowseEntry {
    MediaKey     key;
    SmallStr     title, subtitle;
    BrowseCounts counts {};
    bool         unknown_artist {};

    auto clone() const -> BrowseEntry {
        return { key, title.clone(), subtitle.clone(), counts, unknown_artist };
    }
};

[[vui::compose]]
inline auto browse_subtitle(ref<str> subtitle, const BrowseCounts& counts) -> String {
    if (! subtitle.is_empty()) return String::make(subtitle);
    if (counts.albums && counts.songs)
        return l10n::browse::album_song_counts(*counts.albums, *counts.songs);
    if (counts.albums) return l10n::browse::album_count(*counts.albums);
    if (counts.songs) return l10n::browse::song_count(*counts.songs);
    if (counts.tracks) return l10n::album::track_count(*counts.tracks);
    return {};
}

[[vui::compose]]
inline auto browse_subtitle(const BrowseEntry& entry) -> String {
    return browse_subtitle(entry.subtitle.as_str(), entry.counts);
}

[[vui::compose]]
inline auto browse_title(const BrowseEntry& entry) -> String {
    return entry.unknown_artist ? l10n::browse::unknown_artist()
                                : String::make(entry.title.as_str());
}

inline auto browse_row_key(const BrowseEntry& row) -> cx::Key {
    const auto id = rstd::format("{}:{}", unsigned(row.key.kind), row.key.id.as_str());
    return cx::Key { id.as_str() };
}

using BrowseRowList = StoreVector<BrowseEntry>;
using BrowseRows    = rstd::rc::Rc<const BrowseRowList>;

enum class HomeShelfTitle
{
    RecommendedPlaylists,
    RecentlyAdded,
    LastPlayed
};

struct HomeShelf {
    unsigned               id;
    SmallStr               title;
    BrowseRows             rows;
    Option<HomeShelfTitle> title_kind {};
};

using HomeShelfList = StoreVector<HomeShelf>;
using HomeData      = rstd::rc::Rc<const HomeShelfList>;

struct Collection {
    BrowseEntry heading;
    BrowseRows  rows;
};

using CollectionData = rstd::rc::Rc<const Collection>;

struct MediaFocus {
    MediaActivation    origin;
    cx::FocusRequester requester;

    auto attach(MediaKind kind, ref<str> id, unsigned section, cx::Element item, bool group = false,
                const cx::Key& item_key = cx::Key { vui::Serial(0) }) const -> cx::Element {
        if (kind != origin.key.kind || id != origin.key.id.as_str() || section != origin.section ||
            item_key != origin.item_key)
            return item;
        if (group) item = cx::focus_group(rstd::move(item));
        return cx::focus_requester(rstd::move(item), requester);
    }

    void restore_after_layout(vui::UiSession& session, vui::Serial focus_revision,
                              cx::Action<bool()> current_page) const {
        auto& input = session.input();
        (void)session.defer_idle([&input, focus_revision, requester = requester, current_page] {
            if ((input.focused() && input.focus_revision() != focus_revision) || ! current_page())
                return false;
            return requester.request_focus().is_ok();
        });
    }
};

using MediaFocusTarget = rstd::rc::Rc<const MediaFocus>;
} // namespace qcm::vui_ui
