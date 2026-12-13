export module qcm.vui_ui:backend.entities;
import :memory;
import qcm.protocol.wire;
import rstd;
import vui;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::rc::Rc;
using vui::state::GraphUpdate;
namespace entity = qcm::protocol::wire::p_entity;

export namespace qcm::vui_ui
{
struct BackendSongCredit {
    SmallStr title;
    SmallStr artist;
};

using SongTags = StoreVector<SmallStr>;

struct SongRowFacts {
    Option<bool>       favorite;
    Option<f64>        duration;
    Rc<const SongTags> tags;
    bool               can_play {};
};

auto song_duration_text(const Option<f64>& milliseconds) -> SmallStr {
    if (! milliseconds || ! milliseconds->is_finite()) return {};
    const auto seconds = milliseconds->to_primitive() / 1000;
    if (seconds < 0 || seconds >= 0x1p63) return {};
    const auto total = static_cast<long long>(seconds);
    if (total >= 3600)
        return store_format("{}:{:02}:{:02}", total / 3600, total / 60 % 60, total % 60);
    return store_format("{}:{:02}", total / 60, total % 60);
}
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace media
{
template<class T>
struct Field {
    // Revision zero is unknown; a known nullable field may carry no value.
    u64 revision {};
    T   value {};
};
using Text = Option<SmallStr>;

template<>
struct Field<Text> {
    u64  revision {};
    Text value;

    Field() = default;
    Field(const Field& other): revision(other.revision), value(other.value.clone()) {}
    Field(Field&&) = default;
};

struct Timestamp {
    i64  seconds;
    i32  nanos;
    bool operator==(const Timestamp&) const = default;
};
struct Song {
    Field<Text>                       name, sort_name;
    Field<Option<i32>>                track_number, disc_number;
    Field<Option<f64>>                duration, popularity;
    Field<Option<bool>>               can_play, favorite;
    Field<Option<Timestamp>>          publish_time;
    Field<Rc<const SongTags>>         tags;
    Field<Option<i64>>                album;
    Field<Rc<const StoreVector<i64>>> artists;
};
struct Album {
    Field<Text>                       name, sort_name, description, company, language;
    Field<Option<i32>>                type, track_count, disc_count;
    Field<Option<i64>>                duration;
    Field<Option<Timestamp>>          publish_time, added_at;
    Field<Option<bool>>               favorite;
    Field<Rc<const StoreVector<i64>>> artists;
};
struct Artist {
    Field<Text>              name, sort_name, description;
    Field<Option<i32>>       album_count, music_count;
    Field<Option<Timestamp>> added_at;
    Field<Option<bool>>      favorite;
};
struct Mix {
    Field<Text>              name, sort_name, description;
    Field<Option<i32>>       track_count, mix_type;
    Field<Option<Timestamp>> update_at;
};

template<class T>
auto equal(const T& a, const T& b) -> bool {
    return a == b;
}
template<class T, class A>
auto equal(const Vec<T, A>& a, const Vec<T, A>& b) -> bool {
    if (a.len() != b.len()) return false;
    for (usize i; i < a.len(); ++i)
        if (! equal(a[i], b[i])) return false;
    return true;
}
template<class T>
auto equal(const Rc<const T>& a, const Rc<const T>& b) -> bool {
    return a && b ? equal(*a, *b) : bool(a) == bool(b);
}

auto equal_tags(const SongTags& stored, slice<SmallStr> incoming) -> bool {
    if (stored.len() != incoming.len()) return false;
    for (usize i; i < incoming.len(); ++i)
        if (stored[i].as_str() != incoming[i].as_str()) return false;
    return true;
}

struct Patch {
    u64  revision;
    bool changed {};
    bool valid { true };

    template<class T>
    void set(Field<T>& field, T value) {
        if (field.revision > revision) return;
        if (field.revision == revision) {
            valid = valid && equal(field.value, value);
            return;
        }
        field   = { revision, rstd::move(value) };
        changed = true;
    }
    template<class T>
    void scalar(Field<Option<T>>& field, const Option<T>& value) {
        if (value) set(field, Some(T(*value)));
    }
    void text(Field<Text>& field, const Option<SmallStr>& value) {
        if (value) set_text(field, Some(value->as_str()));
    }
    void text(Field<Text>& field, const Option<WireBox<entity::M_TextValue>>& value) {
        if (value) {
            const auto& text = (*value)->f_value;
            set_text(field, text ? Some(text->as_str()) : None());
        }
    }
    void set_text(Field<Text>& field, Option<ref<str>> value) {
        if (field.revision > revision) return;
        const bool same = field.value && value ? field.value->as_str() == *value
                                               : bool(field.value) == bool(value);
        if (field.revision == revision) {
            valid = valid && same;
            return;
        }
        if (! same) field.value = value ? Some(store_text(*value)) : None();
        field.revision = revision;
        changed        = true;
    }
    void tags(Field<Rc<const SongTags>>& field, slice<SmallStr> value) {
        if (field.revision > revision) return;
        const bool same = field.value && equal_tags(*field.value, value);
        if (field.revision == revision) {
            valid = valid && same;
            return;
        }
        if (! same) {
            auto tags = SongTags::with_capacity_in(value.len(), store_allocator());
            for (const auto& tag : value) tags.push(store_text(tag.as_str()));
            field.value = make_store_rc<SongTags>(rstd::move(tags)).to_const();
        }
        field.revision = revision;
        changed        = true;
    }
    void time(Field<Option<Timestamp>>& field, const Option<WireBox<entity::M_TimeValue>>& value) {
        if (! value) return;
        const auto& stamp = (*value)->f_value;
        set(field,
            stamp ? Some(Timestamp { (*stamp)->f_seconds, (*stamp)->f_nanos })
                  : Option<Timestamp>());
    }
    template<class Relations>
    void artists(Field<Rc<const StoreVector<i64>>>& field, const Relations& relations) {
        if (! relations.f_artists) return;
        const auto& ids = (*relations.f_artists)->f_values;
        if (ids.len() > usize(10000)) {
            valid = false;
            return;
        }
        auto seen = StoreSet<i64>::make_in(store_allocator());
        for (auto id : ids.as_slice())
            if (id <= i64() || ! seen.insert(id)) {
                valid = false;
                return;
            }
        auto stored = StoreVector<i64>::with_capacity_in(ids.len(), store_allocator());
        stored.extend_from_slice(ids.as_slice());
        set(field, make_store_rc<StoreVector<i64>>(rstd::move(stored)).to_const());
    }
};

void merge(Patch& patch, Song& song, const entity::M_SongUpdate& update) {
    if (update.f_fields) {
        const auto& fields = **update.f_fields;
        patch.text(song.name, fields.f_name);
        patch.text(song.sort_name, fields.f_sort_name);
        patch.scalar(song.track_number, fields.f_track_number);
        patch.scalar(song.disc_number, fields.f_disc_number);
        patch.scalar(song.duration, fields.f_duration);
        patch.scalar(song.popularity, fields.f_popularity);
        patch.scalar(song.can_play, fields.f_can_play);
        patch.time(song.publish_time, fields.f_publish_time);
        if (fields.f_tags) patch.tags(song.tags, (*fields.f_tags)->f_values.as_slice());
    }
    if (update.f_relations) {
        const auto& relations = **update.f_relations;
        patch.artists(song.artists, relations);
        if (relations.f_album) {
            const auto& album = (*relations.f_album)->f_id;
            if (album && (*album)->f_value <= i64())
                patch.valid = false;
            else
                patch.set(song.album, album ? Some(i64((*album)->f_value)) : Option<i64>());
        }
    }
}

void merge(Patch& patch, Album& album, const entity::M_AlbumUpdate& update) {
    if (update.f_fields) {
        const auto& fields = **update.f_fields;
        patch.text(album.name, fields.f_name);
        patch.text(album.sort_name, fields.f_sort_name);
        patch.text(album.description, fields.f_description);
        patch.text(album.company, fields.f_company);
        patch.text(album.language, fields.f_language);
        patch.scalar(album.type, fields.f_type);
        patch.scalar(album.track_count, fields.f_track_count);
        patch.scalar(album.disc_count, fields.f_disc_count);
        patch.scalar(album.duration, fields.f_duration);
        patch.time(album.publish_time, fields.f_publish_time);
        patch.time(album.added_at, fields.f_added_at);
    }
    if (update.f_relations) patch.artists(album.artists, **update.f_relations);
}

void merge(Patch& patch, Artist& artist, const entity::M_ArtistUpdate& update) {
    if (! update.f_fields) return;
    const auto& fields = **update.f_fields;
    patch.text(artist.name, fields.f_name);
    patch.text(artist.sort_name, fields.f_sort_name);
    patch.text(artist.description, fields.f_description);
    patch.scalar(artist.album_count, fields.f_album_count);
    patch.scalar(artist.music_count, fields.f_music_count);
    patch.time(artist.added_at, fields.f_added_at);
}

void merge(Patch& patch, Mix& mix, const entity::M_MixUpdate& update) {
    if (! update.f_fields) return;
    const auto& fields = **update.f_fields;
    patch.text(mix.name, fields.f_name);
    patch.text(mix.sort_name, fields.f_sort_name);
    patch.text(mix.description, fields.f_description);
    patch.scalar(mix.track_count, fields.f_track_count);
    patch.scalar(mix.mix_type, fields.f_mix_type);
    patch.time(mix.update_at, fields.f_update_at);
}

template<class T>
struct Entry {
    i64       owner;
    u64       epoch;
    u64       revision;
    Option<T> data; // A removal retains its revision, not the media data.
};
template<class T>
using Record = Rc<const Entry<T>>;

struct RecordEqual {
    template<class T>
    auto operator()(const Record<T>& first, const Record<T>& second) const -> bool {
        return first.get() == second.get();
    }
};

template<class T>
using Store = vui::state::KeyedStore<i64, Record<T>, rstd::hash::RandomState,
                                     vui::state::ValueEqual, RecordEqual>;

template<class T>
auto find(const Store<T>& store, i64 id, GraphUpdate* pending) -> Record<T> {
    auto found = pending ? store.find(*pending, id) : store.find(id);
    if (found.is_ok() && *found) return **found;
    return {};
}

template<class T>
class PatchBatch {
    Store<T>&                store_;
    GraphUpdate&             update_;
    StoreMap<i64, Record<T>> changes_ = StoreMap<i64, Record<T>>::make_in(store_allocator());

public:
    PatchBatch(Store<T>& store, GraphUpdate& update): store_(store), update_(update) {}

    auto find(i64 id) const -> Record<T> {
        auto changed = changes_.get(id);
        return changed ? **changed : media::find(store_, id, &update_);
    }
    void put(i64 id, Record<T> value) { (void)changes_.insert(id, rstd::move(value)); }

    template<class Predicate>
    auto prune(Predicate predicate) -> Result<empty, String> {
        auto scanned = store_.for_each(update_, [&](i64 id, const Record<T>& record) {
            if (predicate(*record)) put(id, {});
        });
        if (scanned.is_err()) return Err("Could not read media entity store"_Str);
        return Ok(empty {});
    }

    auto stage() -> Result<empty, String> {
        if (changes_.is_empty()) return Ok(empty {});
        using Change = typename Store<T>::Change;
        auto writes  = StoreVector<Change>::with_capacity_in(changes_.len(), store_allocator());
        auto entries = changes_.iter();
        while (auto entry = entries.next()) {
            const auto  id     = *entry->template get<0>();
            const auto& record = *entry->template get<1>();
            writes.push(record ? Change::set(id, record) : Change::erase(id));
        }
        if (store_.stage(update_, writes.as_slice()).is_err())
            return Err("Could not stage media entity records"_Str);
        return Ok(empty {});
    }
};

template<class T>
class Entity {
    Record<T> record_;

public:
    explicit Entity(Record<T> record): record_(rstd::move(record)) {}
    explicit operator bool() const { return record_ && record_->data; }
    auto     operator->() const -> const T* { return &*record_->data; }
    auto     operator*() const -> const T& { return *record_->data; }
};

struct Scope {
    Text               instance;
    StoreMap<i64, u64> epochs = StoreMap<i64, u64>::make_in(store_allocator());
};

auto epoch_of(const Scope& scope, i64 owner) -> u64 {
    const auto epoch = scope.epochs.get(owner);
    return epoch ? **epoch : u64();
}

auto valid_stamp(const entity::M_ReadStamp& stamp) -> bool {
    return stamp.f_owner >= i64() && stamp.f_revision != u64();
}

template<class T, class U>
auto apply(PatchBatch<T>& records, const Scope& scope, const U& update) -> Result<empty, String> {
    if (! update.f_id || (*update.f_id)->f_value <= i64() || ! update.f_stamp ||
        ! valid_stamp(**update.f_stamp))
        return Err("Invalid media entity identity or stamp"_Str);
    const auto& stamp = **update.f_stamp;
    const auto  epoch = epoch_of(scope, stamp.f_owner);
    if (stamp.f_epoch < epoch) return Ok(empty {});
    if (stamp.f_epoch > epoch) return Err("Unannounced media entity owner epoch"_Str);

    const auto id       = (*update.f_id)->f_value;
    const auto previous = records.find(id);
    if (previous && ! previous->data && previous->revision >= stamp.f_revision) return Ok(empty {});
    const bool live = previous && previous->data;
    if (live && previous->owner != stamp.f_owner) return Err("Media entity owner changed"_Str);
    auto  data = live ? *previous->data : T {};
    Patch patch { stamp.f_revision };
    merge(patch, data, update);
    if constexpr (requires { update.f_state; })
        if (update.f_state) patch.scalar(data.favorite, (*update.f_state)->f_favorite);
    if (! patch.valid) return Err("Conflicting media entity patch or invalid relation"_Str);
    if (live && ! patch.changed && previous->revision >= stamp.f_revision) return Ok(empty {});
    const auto revision =
        live && previous->revision > stamp.f_revision ? previous->revision : stamp.f_revision;
    records.put(
        id,
        make_store_rc<Entry<T>>(stamp.f_owner, stamp.f_epoch, revision, Some(rstd::move(data)))
            .to_const());
    return Ok(empty {});
}

template<class T>
void remove(PatchBatch<T>& records, i64 id, const entity::M_ReadStamp& stamp) {
    if (auto previous = records.find(id))
        if (previous->revision > stamp.f_revision ||
            (previous->revision == stamp.f_revision && ! previous->data))
            return;
    records.put(
        id,
        make_store_rc<Entry<T>>(stamp.f_owner, stamp.f_epoch, stamp.f_revision, None()).to_const());
}
} // namespace media
} // namespace qcm::vui_ui

export namespace qcm::vui_ui
{
class BackendEntities {
    using Scope = Rc<const media::Scope>;
    vui::state::Cell<Scope>     scope_;
    media::Store<media::Song>   songs_;
    media::Store<media::Album>  albums_;
    media::Store<media::Artist> artists_;
    media::Store<media::Mix>    mixes_;

    static auto row_facts(const media::Song& song) -> SongRowFacts {
        return { song.favorite.value,
                 song.duration.value,
                 song.tags.value,
                 song.can_play.value && *song.can_play.value };
    }

public:
    class SongObservation {
        using Store = media::Store<media::Song>;
        Store::Observation watch_;
        friend class BackendEntities;
        explicit SongObservation(Store::Observation watch): watch_(rstd::move(watch)) {}

    public:
        auto        value() const { return watch_.value(); }
        static auto facts(const Store::Record& record) -> SongRowFacts {
            if (! record || ! *record || ! (*record)->data) return {};
            return row_facts(*(*record)->data);
        }
    };

    class Read {
        const BackendEntities& owner_;
        GraphUpdate*           pending_;
        friend class BackendEntities;
        Read(const BackendEntities& owner, GraphUpdate* pending)
            : owner_(owner), pending_(pending) {}

    public:
        auto song(i64 id) const -> media::Entity<media::Song> {
            return media::Entity(media::find(owner_.songs_, id, pending_));
        }
        auto album(i64 id) const -> media::Entity<media::Album> {
            return media::Entity(media::find(owner_.albums_, id, pending_));
        }
        auto artist(i64 id) const -> media::Entity<media::Artist> {
            return media::Entity(media::find(owner_.artists_, id, pending_));
        }
        auto mix(i64 id) const -> media::Entity<media::Mix> {
            return media::Entity(media::find(owner_.mixes_, id, pending_));
        }
        auto artist_names(const Rc<const StoreVector<i64>>& ids) const -> SmallStr {
            SmallStr            first;
            Option<StoreString> names;
            if (! ids) return first;
            for (auto id : ids->as_slice()) {
                const auto credit = artist(id);
                if (! credit || ! credit->name.value || credit->name.value->is_empty()) continue;
                if (first.is_empty()) {
                    first = credit->name.value->clone();
                    continue;
                }
                if (! names) names = Some(StoreString::make_in(first.as_str(), store_allocator()));
                names->push_str("/"_str);
                names->push_str(credit->name.value->as_str());
            }
            if (names) return names->to_small_str_in(store_allocator());
            return first;
        }

        auto song_album_credit(const media::Song& song) const -> SmallStr {
            auto credit = artist_names(song.artists.value);
            if (! song.album.value) return credit;
            const auto record = album(*song.album.value);
            if (! record || ! record->name.value || record->name.value->is_empty()) return credit;
            if (credit.is_empty()) return record->name.value->clone();
            auto combined = StoreString::make_in(credit.as_str(), store_allocator());
            combined.push_str(" - "_str);
            combined.push_str(record->name.value->as_str());
            return combined.to_small_str_in(store_allocator());
        }
    };

    explicit BackendEntities(vui::state::Graph& graph);

    auto read(GraphUpdate* pending = nullptr) const -> Read { return Read(*this, pending); }

    auto song_row_facts(i64 id) const -> SongRowFacts {
        const auto song = read().song(id);
        return song ? row_facts(*song) : SongRowFacts {};
    }

    auto observe_song(i64 id) -> Option<SongObservation>;

    auto song_credit(i64 id, GraphUpdate* pending = nullptr) const -> Option<BackendSongCredit>;

    auto stage(GraphUpdate& update, const entity::M_EntityBatch& batch) -> Result<empty, String>;
};
} // namespace qcm::vui_ui
