module qcm.vui_ui;
import :backend.entities;
import :memory;
import qcm.protocol.wire;
import rstd;
import vui;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::rc::Rc;
using vui::state::GraphUpdate;
namespace entity = qcm::protocol::wire::p_entity;

namespace qcm::vui_ui
{
BackendEntities::BackendEntities(vui::state::Graph& graph)
    : scope_(graph
                 .cell(make_store_rc<media::Scope>().to_const(),
                       [](const Scope& a, const Scope& b) {
                           return a.get() == b.get();
                       })
                 .unwrap()),
      songs_(media::Store<media::Song>::create(graph).unwrap()),
      albums_(media::Store<media::Album>::create(graph).unwrap()),
      artists_(media::Store<media::Artist>::create(graph).unwrap()),
      mixes_(media::Store<media::Mix>::create(graph).unwrap()) {}

auto BackendEntities::observe_song(i64 id) -> Option<SongObservation> {
    if (id <= i64()) return None();
    auto watch = songs_.observe(id);
    return watch.is_ok() ? Some(SongObservation(rstd::move(watch).unwrap())) : None();
}

auto BackendEntities::song_credit(i64 id, GraphUpdate* pending) const -> Option<BackendSongCredit> {
    auto       data = read(pending);
    const auto song = data.song(id);
    if (! song || ! song->name.value) return None();
    return Some(BackendSongCredit { song->name.value->clone(),
                                    data.artist_names(song->artists.value) });
}

auto BackendEntities::stage(GraphUpdate& update, const entity::M_EntityBatch& batch) -> Result<empty, String> {
    if (batch.f_protocol != u32(2) || batch.f_instance.is_empty())
        return Err("Unsupported media entity protocol"_Str);
    const auto count = batch.f_songs.len() + batch.f_albums.len() + batch.f_artists.len() +
                       batch.f_mixes.len() + batch.f_removals.len();
    if (count > usize(200000) || batch.f_invalidations.len() > usize(10000))
        return Err("Media entity batch budget exceeded"_Str);

    auto current = update.read(scope_);
    if (current.is_err()) return Err("Could not read media entity scope"_Str);
    const auto before = current.unwrap().value();
    if (before->instance && before->instance->as_str() != batch.f_instance.as_str())
        return Err("Media entity backend instance changed"_Str);
    Rc<media::Scope> replacement;
    auto             edit = [&]() -> media::Scope& {
        if (! replacement)
            replacement = make_store_rc<media::Scope>(
                before->instance ? before->instance.clone()
                                 : Some(store_text(batch.f_instance.as_str())),
                before->epochs.clone());
        return *replacement.get();
    };
    if (! before->instance) (void)edit();
    bool invalidated = false;
    for (const auto& stamp : batch.f_invalidations.as_slice()) {
        if (! media::valid_stamp(*stamp)) return Err("Invalid media entity scope stamp"_Str);
        if (stamp->f_epoch <=
            media::epoch_of(replacement ? *replacement : *before, stamp->f_owner))
            continue;
        (void)edit().epochs.insert(stamp->f_owner, stamp->f_epoch);
        invalidated = true;
    }
    const auto&       scope = replacement ? *replacement : *before;
    media::PatchBatch songs(songs_, update);
    media::PatchBatch albums(albums_, update);
    media::PatchBatch artists(artists_, update);
    media::PatchBatch mixes(mixes_, update);
    if (invalidated) {
        auto invalid = [&](const auto& entry) {
            return entry.epoch < media::epoch_of(scope, entry.owner);
        };
        if (auto result = songs.prune(invalid); result.is_err()) return result;
        if (auto result = albums.prune(invalid); result.is_err()) return result;
        if (auto result = artists.prune(invalid); result.is_err()) return result;
        if (auto result = mixes.prune(invalid); result.is_err()) return result;
    }
    auto apply = [&](auto& records, const auto& patches) -> Result<empty, String> {
        for (const auto& item : patches.as_slice()) {
            auto result = media::apply(records, scope, *item);
            if (result.is_err()) return result;
        }
        return Ok(empty {});
    };
    if (auto result = apply(songs, batch.f_songs); result.is_err()) return result;
    if (auto result = apply(albums, batch.f_albums); result.is_err()) return result;
    if (auto result = apply(artists, batch.f_artists); result.is_err()) return result;
    for (const auto& item : batch.f_mixes.as_slice()) {
        if (item->f_stamp && (*item->f_stamp)->f_owner != i64())
            return Err("Invalid mix entity owner"_Str);
        if (auto result = media::apply(mixes, scope, *item); result.is_err()) return result;
    }

    using Item = qcm::protocol::wire::p_model::E_ItemType;
    for (const auto& removal : batch.f_removals.as_slice()) {
        if (removal->f_id <= i64() || ! removal->f_stamp ||
            ! media::valid_stamp(**removal->f_stamp))
            return Err("Invalid media entity removal"_Str);
        const auto& stamp = **removal->f_stamp;
        const auto  type  = static_cast<Item>(removal->f_type.to_primitive());
        if (type == Item::v_ITEM_TYPE_MIX && stamp.f_owner != i64())
            return Err("Invalid mix removal owner"_Str);
        const auto epoch = media::epoch_of(scope, stamp.f_owner);
        if (stamp.f_epoch < epoch) continue;
        if (stamp.f_epoch > epoch) return Err("Unannounced media removal epoch"_Str);
        switch (type) {
        case Item::v_ITEM_TYPE_SONG: media::remove(songs, removal->f_id, stamp); break;
        case Item::v_ITEM_TYPE_ALBUM: media::remove(albums, removal->f_id, stamp); break;
        case Item::v_ITEM_TYPE_ARTIST:
        case Item::v_ITEM_TYPE_ALBUMARTIST: media::remove(artists, removal->f_id, stamp); break;
        case Item::v_ITEM_TYPE_MIX: media::remove(mixes, removal->f_id, stamp); break;
        default: return Err("Invalid media entity removal type"_Str);
        }
    }
    if (auto result = songs.stage(); result.is_err()) return result;
    if (auto result = albums.stage(); result.is_err()) return result;
    if (auto result = artists.stage(); result.is_err()) return result;
    if (auto result = mixes.stage(); result.is_err()) return result;
    if (replacement && update.set(scope_, replacement.to_const()).is_err())
        return Err("Could not stage media entity scope"_Str);
    return Ok(empty {});
}
} // namespace qcm::vui_ui
