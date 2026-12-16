export module qcm.vui_ui:preview;
import :media.browse;
import :memory;
import :pages.library;
import :playback.lyrics;
import :playback;
import :pages.home.radio;
import rstd;
import vui;

using namespace rstd::prelude;
using namespace rstd::literals;

export namespace qcm::vui_ui::preview
{
struct RadioSource {
    RadioKind kind;
    i64       seed;
};

auto copy_entry(const QueueEntry& entry) -> QueueEntry {
    return { entry.entry_id, entry.title.clone(), entry.artist.clone(), entry.song_id };
}

struct Playback {
    PlaybackSnapshot                current;
    QueueSnapshot                   queue;
    bool                            expanded {}, lyrics_open {}, queue_open {};
    rstd::rc::Rc<const RadioSource> radio;
    rstd::uint64_t                  next_entry { 1 };

    friend auto operator==(const Playback& a, const Playback& b) -> bool {
        return decltype(a.current.track)::ptr_eq(a.current.track, b.current.track) &&
               decltype(a.queue.entries)::ptr_eq(a.queue.entries, b.queue.entries) &&
               a.queue.current_entry_id == b.queue.current_entry_id &&
               a.current.position.seconds == b.current.position.seconds &&
               a.current.volume.ratio == b.current.volume.ratio &&
               a.current.mode == b.current.mode && a.current.shuffle == b.current.shuffle &&
               a.current.playing == b.current.playing && a.expanded == b.expanded &&
               a.lyrics_open == b.lyrics_open && a.queue_open == b.queue_open &&
               decltype(radio)::ptr_eq(a.radio, b.radio);
    }

    auto entry(ref<str> title, ref<str> artist, i64 song_id) -> QueueEntry {
        return { { next_entry++ }, store_text(title), store_text(artist), song_id };
    }

    void replace(rstd::rc::Rc<const QueueRowList> entries, SmallStr title, QueueEntryId start,
                 bool playing, rstd::rc::Rc<const RadioSource> source = {}) {
        radio                   = rstd::move(source);
        queue.title             = rstd::move(title);
        queue.entries           = rstd::move(entries);
        queue.radio             = bool(radio);
        queue.can_remove        = ! radio;
        queue.can_restart_radio = bool(radio);
        queue.exhausted         = false;
        select(start, playing);
    }

    void select(QueueEntryId id, bool play) {
        if (! queue.entries) return;
        const auto& rows = *queue.entries.get();
        for (usize i; i < rows.len(); ++i) {
            const auto& entry = rows[i];
            if (entry.entry_id != id) continue;
            auto track             = make_store_rc<PlaybackTrack>();
            track.get()->entry_id  = entry.entry_id;
            track.get()->title     = entry.title.clone();
            track.get()->artist    = entry.artist.clone();
            track.get()->album     = queue.title.clone();
            track.get()->song_id   = entry.song_id;
            current.track          = track.to_const();
            current.position       = {};
            current.duration       = { 238 };
            current.playing        = play;
            current.seekable       = true;
            queue.current_entry_id = Some(id);
            queue.exhausted        = queue.radio && i + usize(1) == rows.len();
            return;
        }
    }

    void step(bool forward) {
        if (! queue.entries || ! queue.current_entry_id) return;
        const auto& rows = *queue.entries.get();
        for (usize i; i < rows.len(); ++i) {
            if (rows[i].entry_id != *queue.current_entry_id) continue;
            if (forward && i + usize(1) < rows.len())
                select(rows[i + usize(1)].entry_id, current.playing);
            if (! forward && i > usize()) select(rows[i - usize(1)].entry_id, current.playing);
            return;
        }
    }

    void remove(QueueEntryId id) {
        if (! queue.entries || queue.radio) return;
        auto rows = make_store_rc<QueueRowList>(store_allocator());
        for (const auto& entry : *queue.entries.get()) {
            if (entry.entry_id != id) rows.get()->push(copy_entry(entry));
        }
        queue.entries = rows.to_const();
        if (queue.current_entry_id == Some(id)) {
            if (rows->is_empty())
                clear();
            else
                select((*rows.get())[usize()].entry_id, current.playing);
        }
    }

    void move(QueueEntryId id, Option<QueueEntryId> before) {
        if (! queue.entries || ! queue.connected || ! queue.can_remove || queue.radio ||
            before == Some(id))
            return;
        const auto&       old = *queue.entries.get();
        const QueueEntry* source {};
        bool              has_target = ! before;
        for (usize i; i < old.len(); ++i) {
            if (before == Some(old[i].entry_id)) has_target = true;
            if (id == old[i].entry_id) {
                const auto after = i + usize(1);
                if (after == old.len() ? ! before : before == Some(old[after].entry_id)) return;
                source = &old[i];
            }
        }
        if (! source || ! has_target) return;
        auto rows = make_store_rc<QueueRowList>(store_allocator());
        for (const auto& entry : old) {
            if (before == Some(entry.entry_id)) rows.get()->push(copy_entry(*source));
            if (entry.entry_id != id) rows.get()->push(copy_entry(entry));
        }
        if (! before) rows.get()->push(copy_entry(*source));
        queue.entries = rows.to_const();
    }

    auto play_next(const BrowseEntry& song) -> bool {
        const auto id = song.key.numeric_id();
        if (! id || ! queue.connected || queue.radio ||
            (current.track && current.track->song_id == *id))
            return false;
        auto rows = make_store_rc<QueueRowList>(store_allocator());
        auto next = entry(song.title.as_str(), song.subtitle.as_str(), *id);
        if (! queue.current_entry_id) rows.get()->push(rstd::move(next));
        if (queue.entries) {
            for (const auto& existing : *queue.entries.get()) {
                rows.get()->push(copy_entry(existing));
                if (queue.current_entry_id == Some(existing.entry_id))
                    rows.get()->push(rstd::move(next));
            }
        }
        queue.entries = rows.to_const();
        return true;
    }

    void clear() {
        if (queue.radio) return;
        queue.entries          = {};
        queue.current_entry_id = None();
        current.track          = {};
        current.position       = {};
        current.duration       = {};
        current.playing        = false;
        current.seekable       = false;
    }

    auto snapshot() const -> PlaybackSnapshot {
        auto copy           = current;
        copy.can_play_pause = bool(current.track);
        if (! queue.entries || ! queue.current_entry_id) return copy;
        const auto& rows = *queue.entries.get();
        for (usize i; i < rows.len(); ++i) {
            if (rows[i].entry_id == *queue.current_entry_id) {
                copy.can_previous = i > usize();
                copy.can_next     = i + usize(1) < rows.len();
                break;
            }
        }
        return copy;
    }
};

constexpr auto preview_song_id(i64 album, unsigned track) -> i64 {
    return album * i64(10) + i64(track);
}

auto playback() -> Playback {
    Playback value;
    value.current.connected = true;
    value.current.volume    = { .ratio = 0.65f };
    value.queue.connected   = true;
    value.queue.can_jump    = true;
    auto rows               = make_store_rc<QueueRowList>(store_allocator());
    rows.get()->push(
        value.entry("First Light"_str, "Glass Signal"_str, preview_song_id(i64(1), 1)));
    rows.get()->push(value.entry("Northbound"_str, "Glass Signal"_str, preview_song_id(i64(1), 2)));
    rows.get()->push(
        value.entry("First Light"_str, "Glass Signal"_str, preview_song_id(i64(1), 1)));
    value.replace(rows.to_const(), store_text("Queue"_str), (*rows.get())[usize()].entry_id, false);
    value.current.position = { .seconds = 42 };
    return value;
}

void select(Playback& value, const AlbumDetailData& album, const AlbumTrackSelection& selected) {
    auto         rows = make_store_rc<QueueRowList>(store_allocator());
    QueueEntryId current {};
    for (const auto& disc : album->discs) {
        for (const auto& track : disc.tracks) {
            auto row = value.entry(track.title.as_str(), track.artist.as_str(), track.song_id);
            if (track.row_key == selected.row_key) current = row.entry_id;
            rows.get()->push(rstd::move(row));
        }
    }
    if (current.value == 0) return;
    value.replace(rows.to_const(), album->album.title.clone(), current, true);
}

auto lyrics(i64 song_id) -> LyricsData {
    if (song_id != preview_song_id(i64(1), 1) && song_id != preview_song_id(i64(1), 2)) return {};
    constexpr ref<str> text[] {
        "Last train follows the river"_str,      "The windows carry a quiet light"_str,
        "We count the streets below us"_str,     "The city is turning blue"_str,
        "Through the glass, a line of rain"_str, "I leave the map unfolded"_str,
        "The bridge begins to disappear"_str,    "Every passing signal slows"_str,
        "Somewhere beyond the station"_str,      "A morning without a name"_str,
        "The bells are barely ringing"_str,      "We take the longer road"_str,
        "The water keeps on moving"_str,         "Windows rise above the trees"_str,
        "The last light fades behind us"_str,    "I hear the river still"_str,
    };
    auto lines = make_store_rc<LyricLines>(store_allocator());
    for (vui::Index i = 0; i < 16; ++i)
        lines.get()->push({ i + 1, vui::Scalar(i * 12), store_text(text[i]) });
    return lines.to_const();
}

auto albums() -> AlbumLibraryData {
    auto rows = make_store_rc<AlbumRowList>(store_allocator());
    rows.get()->push(
        { store_text("1"_str), store_text("Night Bus"_str), store_text("Glass Signal"_str), 6 });
    rows.get()->push({ store_text("2"_str),
                       store_text("Coastline Static"_str),
                       store_text("Hana Vale"_str),
                       6 });
    rows.get()->push({ store_text("3"_str),
                       store_text("Quiet Machinery"_str),
                       store_text("Paloma Falls"_str),
                       6 });
    rows.get()->push({ store_text("4"_str),
                       store_text("Among the Cedars"_str),
                       store_text("North Semaphore"_str),
                       6 });
    for (unsigned i = 5; i <= 1201; ++i) {
        rows.get()->push({ store_format("{}", i),
                           store_format("Night Sessions {}", i),
                           store_text("Glass Signal"_str),
                           6 });
    }
    return rows.to_const();
}

auto detail(const AlbumSummary& album) -> AlbumDetailData {
    auto result         = make_store_rc<AlbumDetail>();
    result.get()->album = {
        album.id.clone(), album.title.clone(), album.artist.clone(), album.track_count
    };
    result.get()->release_date  = store_text("2025"_str);
    const auto         album_id = rstd::from_str<i64>(album.id.as_str()).unwrap();
    constexpr ref<str> titles[] { "First Light"_str,  "Northbound"_str,   "Distant Radio"_str,
                                  "By the Water"_str, "Looking Back"_str, "Last Stop"_str };
    for (unsigned disc = 1; disc <= 2; ++disc) {
        AlbumDisc side { .number = disc };
        for (unsigned i = 1; i <= 3; ++i) {
            const unsigned index = (disc - 1) * 3 + i;
            side.tracks.push({ store_format("{}:{}", album.id.as_str(), index),
                               preview_song_id(album_id, index),
                               store_text(titles[index - 1]),
                               album.artist.clone(),
                               store_format("{}:{:02}", 2 + i, 11 * i),
                               i });
        }
        result.get()->discs.push(rstd::move(side));
    }
    return result.to_const();
}

struct SongLocation {
    i64      id;
    SmallStr album;
};

struct Library {
    AlbumLibraryData            albums;
    BrowseRows                  playlists, album_artists, artists, songs;
    HomeData                    home;
    StoreVector<CollectionData> collections { store_allocator() };
    StoreVector<SongLocation>   song_locations { store_allocator() };

    auto album(ref<str> id) const -> const AlbumSummary* {
        for (const auto& entry : *albums.get())
            if (entry.id.as_str() == id) return &entry;
        return nullptr;
    }

    auto collection(const MediaKey& key) const -> CollectionData {
        for (const auto& entry : collections)
            if (entry->heading.key == key) return entry;
        return {};
    }
};

using LibraryData = rstd::rc::Rc<const Library>;

enum class MediaWriteError
{
    None,
    Unavailable,
    AlreadyInPlaylist
};

auto album_entry(const AlbumSummary& album) -> BrowseEntry {
    return { { MediaKind::Album, album.id.as_str() }, album.title.clone(), album.artist.clone() };
}

auto clone_entry(const BrowseEntry& entry) -> BrowseEntry { return entry.clone(); }

auto tracks_for(const Library& library, const MediaKey& item, const MediaKey* source = nullptr)
    -> BrowseRows {
    auto rows = make_store_rc<BrowseRowList>(store_allocator());
    if (item.kind == MediaKind::Song) {
        for (const auto& song : *library.songs.get()) {
            if (song.key != item) continue;
            rows.get()->push(clone_entry(song));
            return rows.to_const();
        }
    }
    const auto* album = item.kind == MediaKind::Album                ? &item
                        : source && source->kind == MediaKind::Album ? source
                                                                     : nullptr;
    if (! album) return {};
    const auto* summary = library.album(album->id.as_str());
    if (! summary) return {};
    const auto requested_song = item.kind == MediaKind::Song ? item.numeric_id() : None<i64>();
    const auto album_detail   = detail(*summary);
    for (const auto& disc : album_detail->discs) {
        for (const auto& track : disc.tracks) {
            if (item.kind == MediaKind::Song && requested_song != Some(track.song_id)) continue;
            rows.get()->push(
                { { MediaKind::Song, track.song_id }, track.title.clone(), track.artist.clone() });
        }
    }
    return rows->is_empty() ? BrowseRows {} : rows.to_const();
}

struct MediaEdits {
    rstd::rc::Rc<const StoreVector<MediaKey>>       favorites;
    rstd::rc::Rc<const StoreVector<CollectionData>> playlists;

    auto favorite(const MediaKey& item) const -> bool {
        if (favorites) {
            for (const auto& favorite : *favorites.get())
                if (favorite == item) return true;
        }
        return false;
    }

    void set_favorite(const MediaKey& item, bool enabled) {
        auto result = make_store_rc<StoreVector<MediaKey>>(store_allocator());
        if (favorites) {
            for (const auto& favorite : *favorites.get())
                if (favorite != item) result.get()->push(MediaKey(favorite));
        }
        if (enabled) result.get()->push(MediaKey(item));
        favorites = result.to_const();
    }

    auto collection(const Library& library, const MediaKey& item) const -> CollectionData {
        if (playlists) {
            for (const auto& playlist : *playlists.get())
                if (playlist->heading.key == item) return playlist;
        }
        return library.collection(item);
    }

    auto tracks(const Library& library, const MediaKey& item, const MediaKey* source) const
        -> BrowseRows {
        auto rows = tracks_for(library, item, source);
        if (rows || ! source || source->kind != MediaKind::Playlist || item.kind != MediaKind::Song)
            return rows;
        if (const auto playlist = collection(library, *source)) {
            for (const auto& track : *playlist->rows.get()) {
                if (track.key != item) continue;
                auto result = make_store_rc<BrowseRowList>(store_allocator());
                result.get()->push(clone_entry(track));
                return result.to_const();
            }
        }
        return {};
    }

    auto add_to_playlist(const Library& library, const MediaKey& target, const BrowseRows& added)
        -> MediaWriteError {
        if (target.kind != MediaKind::Playlist || ! added) return MediaWriteError::Unavailable;
        const auto existing = collection(library, target);
        if (! existing) return MediaWriteError::Unavailable;
        auto rows = make_store_rc<BrowseRowList>(store_allocator());
        for (const auto& old : *existing->rows.get()) rows.get()->push(clone_entry(old));
        for (const auto& song : *added.get()) {
            bool present = false;
            for (const auto& old : *rows.get()) {
                if (old.key == song.key) {
                    present = true;
                    break;
                }
            }
            if (! present) rows.get()->push(clone_entry(song));
        }
        if (rows->len() == existing->rows->len()) return MediaWriteError::AlreadyInPlaylist;

        BrowseEntry heading {
            target,
            existing->heading.title.clone(),
            {},
            { .tracks = Some(i64(static_cast<rstd::int64_t>(rows->len().to_primitive()))) }
        };
        auto entries = make_store_rc<StoreVector<CollectionData>>(store_allocator());
        if (playlists) {
            for (const auto& playlist : *playlists.get())
                if (playlist->heading.key != target) entries.get()->push(CollectionData(playlist));
        }
        entries.get()->push(
            make_store_rc<Collection>(Collection { rstd::move(heading), rows.to_const() })
                .to_const());
        playlists = entries.to_const();
        return MediaWriteError::None;
    }

    friend auto operator==(const MediaEdits& a, const MediaEdits& b) -> bool {
        return decltype(favorites)::ptr_eq(a.favorites, b.favorites) &&
               decltype(playlists)::ptr_eq(a.playlists, b.playlists);
    }
};

enum class MediaWriteStatus
{
    Idle,
    Pending,
    Succeeded,
    Failed
};

struct MediaWrite {
    MediaKey         subject;
    Option<MediaKey> playlist;
    BrowseRows       tracks;
    bool             favorite {};
};

struct MediaWrites {
    MediaEdits                     edits;
    rstd::rc::Rc<const MediaWrite> request;
    MediaWriteStatus               status {};
    MediaWriteError                error {};

    friend auto operator==(const MediaWrites& a, const MediaWrites& b) -> bool {
        return a.edits == b.edits && decltype(request)::ptr_eq(a.request, b.request) &&
               a.status == b.status && a.error == b.error;
    }
};

class MediaWriter {
    using Completion = vui::compose::OptionalAction<void(MediaWriteError)>;

    vui::state::Cell<MediaWrites>  state_;
    LibraryData                    library_;
    rstd::rc::Rc<const MediaWrite> rendered_;
    Completion                     completion_;

public:
    MediaWriter(vui::state::Cell<MediaWrites> state, LibraryData library)
        : state_(rstd::move(state)), library_(rstd::move(library)) {}

    auto value() const -> vui::state::Value<MediaWrites> { return state_.value(); }

    void submit(MediaWrite request, Completion completion = {}) {
        const auto current = vui::state::read(value());
        if (! current || current->value().status == MediaWriteStatus::Pending) return;
        auto next    = current->value();
        next.request = make_store_rc<MediaWrite>(rstd::move(request)).to_const();
        next.status  = MediaWriteStatus::Pending;
        next.error   = MediaWriteError::None;
        if (state_.set(rstd::move(next)).is_ok()) completion_ = rstd::move(completion);
    }

    // Keep the deterministic pending state through one presented preview frame.
    auto present() -> bool {
        const auto current = vui::state::read(value());
        if (! current || current->value().status != MediaWriteStatus::Pending) return false;
        auto next = current->value();
        if (! decltype(rendered_)::ptr_eq(rendered_, next.request)) {
            rendered_ = next.request;
            return true;
        }
        rendered_           = {};
        const auto& request = *next.request.get();
        if (request.playlist)
            next.error =
                next.edits.add_to_playlist(*library_.get(), *request.playlist, request.tracks);
        else if (request.tracks)
            next.edits.set_favorite(request.subject, request.favorite);
        else
            next.error = MediaWriteError::Unavailable;
        next.status      = next.error == MediaWriteError::None ? MediaWriteStatus::Succeeded
                                                               : MediaWriteStatus::Failed;
        const auto error = next.error;
        if (state_.set(rstd::move(next)).is_err()) return false;
        auto completion = rstd::exchange(completion_, Completion {});
        if (completion) (*completion)(error);
        return true;
    }
};

using MediaWriterHandle = rstd::rc::Rc<MediaWriter>;

auto library() -> LibraryData {
    auto  value               = make_store_rc<Library>();
    auto& data                = *value.get();
    data.albums               = albums();
    const auto& source        = *data.albums.get();
    auto        songs         = make_store_rc<BrowseRowList>(store_allocator());
    auto        artists       = make_store_rc<BrowseRowList>(store_allocator());
    auto        album_artists = make_store_rc<BrowseRowList>(store_allocator());
    auto        playlists     = make_store_rc<BrowseRowList>(store_allocator());
    auto        recent        = make_store_rc<BrowseRowList>(store_allocator());
    auto        played        = make_store_rc<BrowseRowList>(store_allocator());

    for (usize index; index < usize(4); ++index) {
        const auto& album   = source[index];
        const auto  key     = rstd::format("{}", index.to_primitive() + 1);
        auto        related = make_store_rc<BrowseRowList>(store_allocator());
        related.get()->push(album_entry(album));
        if (index == usize()) {
            for (usize i(4); i < usize(12); ++i) related.get()->push(album_entry(source[i]));
        }
        for (const auto kind : { MediaKind::Artist, MediaKind::AlbumArtist }) {
            BrowseEntry entry {
                { kind, key.clone() },
                album.artist.clone(),
                {},
                { .albums = Some(i64(static_cast<rstd::int64_t>(related->len().to_primitive()))) }
            };
            (kind == MediaKind::Artist ? artists : album_artists).get()->push(clone_entry(entry));
            data.collections.push(
                make_store_rc<Collection>(Collection { rstd::move(entry), related.to_const() })
                    .to_const());
        }
        auto album_data = detail(album);
        for (const auto& disc : album_data->discs) {
            for (const auto& track : disc.tracks) {
                songs.get()->push({ { MediaKind::Song, track.song_id },
                                    track.title.clone(),
                                    track.artist.clone() });
                data.song_locations.push({ track.song_id, album.id.clone() });
            }
        }
        recent.get()->push(album_entry(album));
        played.get()->push(album_entry(source[usize(3) - index]));
    }

    for (unsigned i = 0; i < 2; ++i) {
        auto rows = make_store_rc<BrowseRowList>(store_allocator());
        for (unsigned j = 0; j < 6; ++j)
            rows.get()->push(clone_entry((*songs.get())[usize(i * 3 + j)]));
        BrowseEntry entry { { MediaKind::Playlist, rstd::format("{}", i + 1) },
                            store_text(i == 0 ? "Late Night Drive"_str : "Quiet Hours"_str),
                            {},
                            { .tracks = Some(i64(6)) } };
        playlists.get()->push(clone_entry(entry));
        data.collections.push(
            make_store_rc<Collection>(Collection { rstd::move(entry), rows.to_const() })
                .to_const());
    }

    auto home = make_store_rc<HomeShelfList>(store_allocator());
    home.get()->push({ 1, {}, playlists.to_const(), Some(HomeShelfTitle::RecommendedPlaylists) });
    home.get()->push({ 2, {}, recent.to_const(), Some(HomeShelfTitle::RecentlyAdded) });
    home.get()->push({ 3, {}, played.to_const(), Some(HomeShelfTitle::LastPlayed) });
    data.home          = home.to_const();
    data.songs         = songs.to_const();
    data.artists       = artists.to_const();
    data.album_artists = album_artists.to_const();
    data.playlists     = playlists.to_const();
    return value.to_const();
}

void play(Playback& value, const Library& library, const MediaKey& key,
          const MediaKey* context = nullptr, const MediaEdits* edits = nullptr) {
    if (key.kind == MediaKind::Album) {
        const auto* album = library.album(key.id.as_str());
        if (! album) return;
        auto data = detail(*album);
        for (const auto& disc : data->discs) {
            if (disc.tracks.is_empty()) continue;
            const auto& first = disc.tracks[usize()];
            select(value, data, { first.row_key.clone(), first.song_id });
            return;
        }
        return;
    }

    auto playlist_key = key.kind == MediaKind::Playlist ? &key : context;
    if (playlist_key && playlist_key->kind == MediaKind::Playlist) {
        auto playlist =
            edits ? edits->collection(library, *playlist_key) : library.collection(*playlist_key);
        if (! playlist || playlist->rows->is_empty()) return;
        auto         rows = make_store_rc<QueueRowList>(store_allocator());
        QueueEntryId current;
        for (const auto& track : *playlist->rows.get()) {
            const auto song_id = track.key.numeric_id();
            if (! song_id) continue;
            auto row = value.entry(track.title.as_str(), track.subtitle.as_str(), *song_id);
            if (track.key == key || (key.kind == MediaKind::Playlist && rows->is_empty()))
                current = row.entry_id;
            rows.get()->push(rstd::move(row));
        }
        if (current.value == 0) return;
        value.replace(rows.to_const(), playlist->heading.title.clone(), current, true);
        return;
    }

    if (key.kind != MediaKind::Song) return;
    const auto song_id = key.numeric_id();
    if (! song_id) return;
    for (const auto& location : library.song_locations) {
        if (location.id != *song_id) continue;
        const auto* album = library.album(location.album.as_str());
        if (! album) return;
        for (const auto& song : *library.songs.get()) {
            if (song.key != key) continue;
            auto       rows  = make_store_rc<QueueRowList>(store_allocator());
            auto       row   = value.entry(song.title.as_str(), song.subtitle.as_str(), *song_id);
            const auto start = row.entry_id;
            rows.get()->push(rstd::move(row));
            value.replace(rows.to_const(), album->title.clone(), start, true);
            return;
        }
    }
}

void start_radio(Playback& value, const Library& library, RadioKind kind, i64 seed) {
    if (kind == RadioKind::Similar && seed <= i64()) return;
    const auto& songs = *library.songs.get();
    if (songs.is_empty()) return;
    usize first = kind == RadioKind::Personal ? usize(6) % songs.len() : usize();
    if (kind == RadioKind::Similar) {
        for (usize i; i < songs.len(); ++i) {
            if (songs[i].key.numeric_id() == Some(seed)) {
                first = (i + usize(1)) % songs.len();
                break;
            }
        }
    }

    auto rows = make_store_rc<QueueRowList>(store_allocator());
    for (usize i; i < songs.len() && rows->len() < usize(3); ++i) {
        const auto& song = songs[(first + i) % songs.len()];
        const auto  id   = song.key.numeric_id();
        if (! id || *id == seed) continue;
        rows.get()->push(value.entry(song.title.as_str(), song.subtitle.as_str(), *id));
    }
    if (rows->is_empty()) return;
    const auto title  = kind == RadioKind::Personal ? "Personal radio"_str : "Similar radio"_str;
    auto       source = make_store_rc<RadioSource>(RadioSource { kind, seed });
    value.replace(rows.to_const(),
                  store_text(title),
                  (*rows.get())[usize()].entry_id,
                  true,
                  source.to_const());
}

void start_radio(Playback& value, const Library& library, RadioKind kind) {
    if (kind == RadioKind::Personal) {
        start_radio(value, library, kind, i64());
    } else if (value.current.track) {
        start_radio(value, library, kind, value.current.track->song_id);
    }
}

void restart_radio(Playback& value, const Library& library) {
    if (! value.radio) return;
    auto source = value.radio;
    start_radio(value, library, source->kind, source->seed);
}
} // namespace qcm::vui_ui::preview
