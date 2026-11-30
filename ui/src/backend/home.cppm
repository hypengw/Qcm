export module qcm.vui_ui:backend.home;
import :backend.entities;
import :media.browse;
import :memory;
import :pages.home.recommendations;
import qcm.protocol.wire;
import rstd;
import vui;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::rc::Rc;

namespace wire = qcm::protocol::wire;

export namespace qcm::vui_ui
{
struct BackendHomeProvider {
    i64                      id {};
    u64                      epoch {};
    HomeCardList             for_you { store_allocator() };
    StoreVector<Rc<const HomeRadio>> radios { store_allocator() };
    SmallStr                 error;
    StoreVector<SmallStr>    diagnostics { store_allocator() };
    StoreVector<Rc<const HomeRadio>> for_you_radios { store_allocator() };
};

struct BackendHomeRadioPreview {
    Option<MediaKey> cover;
    SmallStr         description;
    HomeRadioValues  values;
};
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
namespace model  = wire::p_model;
namespace filter = wire::p_filter;
using Payload    = wire::M_QcmMessage::C_o_payload;
using QueueId    = wire::p_id::M_RadioQueueId;

auto home_response_error(const wire::M_QcmMessage& message, ref<str> expected) -> String {
    if (message.o_payload && message.o_payload->is_rsp()) {
        const auto& response = *message.o_payload->as_rsp();
        if (! response.f_message.is_empty()) return String::make(response.f_message.as_str());
        return rstd::format("Expected {}: backend response code {}", expected, response.f_code);
    }
    return rstd::format("Expected {} payload", expected);
}

auto media_key(MediaKind kind, i64 id) -> Option<MediaKey> {
    if (id <= i64()) return None();
    return Some(MediaKey(kind, id));
}

auto cover_key(const model::M_ImageReference& image) -> Option<MediaKey> {
    using Type = model::E_ItemType;
    switch (static_cast<Type>(image.f_type.to_primitive())) {
    case Type::v_ITEM_TYPE_ALBUM: return media_key(MediaKind::Album, image.f_id);
    case Type::v_ITEM_TYPE_ALBUMARTIST: return media_key(MediaKind::AlbumArtist, image.f_id);
    case Type::v_ITEM_TYPE_ARTIST: return media_key(MediaKind::Artist, image.f_id);
    case Type::v_ITEM_TYPE_MIX: return media_key(MediaKind::Playlist, image.f_id);
    case Type::v_ITEM_TYPE_SONG: return media_key(MediaKind::Song, image.f_id);
    default: return None();
    }
}

auto card_action(i32 value) -> HomeCardAction {
    using Action = model::E_CardAction;
    switch (static_cast<Action>(value.to_primitive())) {
    case Action::v_CARD_ACTION_OPEN_ITEM: return HomeCardAction::Open;
    case Action::v_CARD_ACTION_PLAY_ITEM: return HomeCardAction::Play;
    case Action::v_CARD_ACTION_ACTIVATE_RADIO: return HomeCardAction::Radio;
    case Action::v_CARD_ACTION_NONE:
    default: return HomeCardAction::None;
    }
}

auto project_radio(const model::M_RadioQueue& source) -> Rc<const HomeRadio> {
    if (! source.f_id || (*source.f_id)->f_value <= i64()) return {};
    HomeRadio radio { .id            = (*source.f_id)->f_value,
                      .name          = store_text(source.f_name.as_str()),
                      .description   = store_text(source.f_description.as_str()),
                      .restart_label = store_text(source.f_restart_label.as_str()),
                      .can_restart   = source.f_can_restart };
    radio.fields.reserve(source.f_configuration.len());
    for (const auto& source_field : source.f_configuration.as_slice()) {
        HomeRadioField field { .key         = store_text(source_field->f_key.as_str()),
                               .name        = store_text(source_field->f_name.as_str()),
                               .description = store_text(source_field->f_description.as_str()),
                               .value       = store_text(source_field->f_value.as_str()) };
        field.options.reserve(source_field->f_options.len());
        for (const auto& option : source_field->f_options.as_slice())
            field.options.push(
                { store_text(option->f_value.as_str()), store_text(option->f_name.as_str()),
                  store_text(option->f_description.as_str()) });
        radio.fields.push(rstd::move(field));
    }
    return make_store_rc<HomeRadio>(rstd::move(radio)).to_const();
}

void project_card_media(HomeCard& card, MediaKind kind, const auto& item) {
    if (item.f_id) card.target = media_key(kind, (*item.f_id)->f_value);
    if (card.title.is_empty()) card.title = store_text(item.f_name.as_str());
}

auto project_card(const model::M_ForYouCard& source, BackendHomeProvider& provider) -> HomeCard {
    using Style     = model::E_CardStyle;
    using CoverKind = model::E_CardCoverKind;
    HomeCard card { .key           = store_format("{}:{}", provider.id, source.f_entry_key.as_str()),
                    .title         = store_text(source.f_title.as_str()),
                    .badge         = store_text(source.f_badge.as_str()),
                    .primary       = card_action(source.f_primary_action),
                    .play          = card_action(source.f_play_action),
                    .radio_style   = source.f_style == i32(int(Style::v_CARD_STYLE_RADIO)),
                    .dynamic_cover = source.f_cover_kind ==
                                     i32(int(CoverKind::v_CARD_COVER_KIND_RADIO_CURRENT)) };
    if (source.f_cover) card.cover = cover_key(**source.f_cover);
    if (source.o_target) {
        const auto& target = *source.o_target;
        using Tag          = model::M_ForYouCard::C_o_target::Tag;
        switch (target.tag()) {
        case Tag::mix: {
            const auto& mix = *target.as_mix();
            project_card_media(card, MediaKind::Playlist, mix);
            if (! source.f_subtitle)
                card.counts.songs = Some(i64(mix.f_track_count.to_primitive()));
            break;
        }
        case Tag::album: {
            const auto& album = *target.as_album();
            project_card_media(card, MediaKind::Album, album);
            if (! source.f_subtitle)
                card.counts.tracks = Some(i64(album.f_track_count.to_primitive()));
            break;
        }
        case Tag::artist: project_card_media(card, MediaKind::Artist, *target.as_artist()); break;
        case Tag::song: project_card_media(card, MediaKind::Song, *target.as_song()); break;
        case Tag::radio:
            if (auto radio = project_radio(*target.as_radio())) {
                card.radio_id = radio->id;
                if (card.title.is_empty()) card.title = radio->name.clone();
                if (! source.f_subtitle) card.detail = radio->description.clone();
                provider.for_you_radios.push(rstd::move(radio));
            }
            break;
        }
    }
    if (source.f_subtitle) card.detail = store_text(source.f_subtitle->as_str());
    return card;
}

auto queue_id(i64 id) -> Option<WireBox<QueueId>> {
    auto boxed     = make_wire_box<QueueId>();
    boxed->f_value = id;
    return Some(rstd::move(boxed));
}

void write_configuration(auto& map,
                         const HomeRadioValues& values) {
    if (! values) return;
    for (const auto& value : values->as_slice())
        (void)map.insert(wire_text(value.key.as_str()), wire_text(value.value.as_str()));
}

auto project_configuration(const auto& map) -> HomeRadioValues {
    auto values = HomeRadioValueList::with_capacity_in(map.len(), store_allocator());
    for (auto entry : map.iter())
        values.push({ store_text(rstd::get<0>(entry)->as_str()),
                      store_text(rstd::get<1>(entry)->as_str()) });
    return make_store_rc<HomeRadioValueList>(rstd::move(values)).to_const();
}

auto queue_reason(HomeRadioReason reason) -> wire::E_QueueOpenReason {
    using Reason = wire::E_QueueOpenReason;
    switch (reason) {
    case HomeRadioReason::Initial: return Reason::v_QUEUE_OPEN_REASON_INITIAL;
    case HomeRadioReason::Reconfigure: return Reason::v_QUEUE_OPEN_REASON_RECONFIGURE;
    case HomeRadioReason::Restart: return Reason::v_QUEUE_OPEN_REASON_RESTART;
    }
}
} // namespace

export auto home_recommendations_request(slice<i64> provider_ids) -> Payload {
    auto request = make_wire_box<wire::M_GetHomeRecommendationsReq>();
    auto ids     = make_wire_box<wire::p_id::M_ProviderIds>();
    ids->f_values.reserve(provider_ids.len());
    for (auto id : provider_ids) ids->f_values.push(i64(id));
    request->f_provider_ids = Some(rstd::move(ids));
    return Payload::make_get_home_recommendations_req(rstd::move(request));
}

export auto project_home_recommendations(const wire::M_QcmMessage& message)
    -> Result<StoreVector<BackendHomeProvider>, String> {
    const auto& payload = message.o_payload;
    if (! payload || ! payload->is_get_home_recommendations_rsp())
        return Err(home_response_error(message, "GetHomeRecommendationsRsp"_str));
    const auto&              response = *payload->as_get_home_recommendations_rsp();
    StoreVector<BackendHomeProvider> providers { store_allocator() };
    providers.reserve(response.f_providers.len());
    for (const auto& source : response.f_providers.as_slice()) {
        if (! source->f_provider_id || (*source->f_provider_id)->f_value <= i64())
            return Err("Home recommendations are missing a provider ID"_Str);
        BackendHomeProvider provider { .id    = (*source->f_provider_id)->f_value,
                                       .epoch = source->f_epoch,
                                       .error = store_text(source->f_error.as_str()) };
        provider.diagnostics.reserve(source->f_diagnostics.len());
        for (const auto& diagnostic : source->f_diagnostics.as_slice())
            provider.diagnostics.push(store_text(diagnostic.as_str()));
        provider.for_you.reserve(source->f_for_you.len());
        for (const auto& card : source->f_for_you.as_slice()) {
            if (card->f_provider_id && (*card->f_provider_id)->f_value != provider.id) {
                provider.diagnostics.push(
                    store_format("{}: mismatched card provider", card->f_entry_key));
                continue;
            }
            provider.for_you.push(project_card(*card, provider));
        }
        provider.radios.reserve(source->f_radios.len());
        for (const auto& source_radio : source->f_radios.as_slice())
            if (auto radio = project_radio(*source_radio)) provider.radios.push(rstd::move(radio));
        providers.push(rstd::move(provider));
    }
    return Ok(rstd::move(providers));
}

export auto home_radio_preview_request(i64 id, const HomeRadioValues& values) -> Payload {
    auto request        = make_wire_box<wire::M_GetRadioPreviewReq>();
    request->f_queue_id = queue_id(id);
    write_configuration(request->f_configuration, values);
    return Payload::make_get_radio_preview_req(rstd::move(request));
}

export auto project_home_radio_preview(const wire::M_QcmMessage& message)
    -> Result<BackendHomeRadioPreview, String> {
    const auto& payload = message.o_payload;
    if (! payload || ! payload->is_get_radio_preview_rsp())
        return Err(home_response_error(message, "GetRadioPreviewRsp"_str));
    const auto&             response = *payload->as_get_radio_preview_rsp();
    BackendHomeRadioPreview preview { .values = project_configuration(response.f_configuration) };
    if (response.f_song_id)
        preview.cover = media_key(MediaKind::Song, (*response.f_song_id)->f_value);
    if (response.f_presentation)
        preview.description = store_text((*response.f_presentation)->f_description.as_str());
    return Ok(rstd::move(preview));
}

export auto home_recommended_mixes_request() -> Payload {
    using Filter         = filter::M_RemoteMixFilter;
    using Type           = filter::E_FilterType;
    using Condition      = filter::E_TypeCondition;
    auto request         = make_wire_box<wire::M_GetRemoteMixsReq>();
    request->f_page      = i32(0);
    request->f_page_size = i32(20);
    request->f_sort      = i32(int(model::E_MixSort::v_MIX_SORT_NAME));
    request->f_sort_asc  = false;

    auto type_filter         = make_wire_box<filter::M_TypeStringFilter>();
    type_filter->f_value     = decltype(type_filter->f_value)::make("recommand"_str);
    type_filter->f_condition = i32(int(Condition::v_TYPE_CONDITION_IS));
    auto remote              = make_wire_box<Filter>();
    remote->f_type           = i32(int(Type::v_FILTER_TYPE_TYPE_STRING));
    remote->o_payload        = Some(Filter::C_o_payload::make_type_filter(rstd::move(type_filter)));
    request->f_filters.push(rstd::move(remote));
    return Payload::make_get_remote_mixs_req(rstd::move(request));
}

export auto home_mix_songs_request(i64 mix_id) -> Payload {
    using Filter = filter::M_SongFilter;
    using Type   = filter::E_FilterType;

    auto id         = make_wire_box<wire::p_id::M_MixId>();
    id->f_value     = mix_id;
    auto mix        = make_wire_box<filter::M_MixIdFilter>();
    mix->f_value    = Some(rstd::move(id));
    auto song       = make_wire_box<Filter>();
    song->f_type    = i32(int(Type::v_FILTER_TYPE_MIX_ID));
    song->o_payload = Some(Filter::C_o_payload::make_mix_id_filter(rstd::move(mix)));

    auto request = make_wire_box<wire::M_GetSongIdsReq>();
    request->f_filters.push(rstd::move(song));
    return Payload::make_get_song_ids_req(rstd::move(request));
}

export auto project_home_recommended_mixes(const wire::M_QcmMessage& message,
                                           const BackendEntities&    owner,
                                           vui::state::GraphUpdate&  pending)
    -> Result<BrowseRows, String> {
    const auto& payload = message.o_payload;
    if (! payload || ! payload->is_get_remote_mixs_rsp())
        return Err(home_response_error(message, "GetRemoteMixsRsp"_str));
    const auto& response = *payload->as_get_remote_mixs_rsp();
    if (! response.f_ids) return Err("Recommended mixes response is missing result IDs"_Str);

    const auto entities = owner.read(&pending);
    const auto ids      = (*response.f_ids)->f_values.as_slice();
    auto       rows     = make_store_rc<BrowseRowList>(store_allocator());
    rows.get()->reserve(ids.len());
    for (auto id : ids) {
        if (id <= i64()) continue;
        const auto mix = entities.mix(id);
        if (! mix || ! mix->name.value) continue;
        const auto& count = mix->track_count.value;
        rows.get()->push({ { MediaKind::Playlist, id },
                           mix->name.value->clone(),
                           {},
                           { .songs = Some(count ? i64(count->to_primitive()) : i64()) } });
    }
    return Ok(rows.to_const());
}

export auto home_radio_queue_request(i64 id, ref<str> name, const HomeRadioValues& values,
                                     HomeRadioReason reason) -> wire::M_PlayerQueueReq {
    using Action = wire::E_PlayerQueueAction;
    auto request = make_wire_message<wire::M_PlayerQueueReq>();
    request.f_action         = i32(int(Action::v_PLAYER_QUEUE_ACTION_RADIO));
    request.f_play           = true;
    request.f_name           = wire_text(name);
    request.f_radio_queue_id = queue_id(id);
    request.f_radio_reason   = i32(int(queue_reason(reason)));
    write_configuration(request.f_configuration, values);
    return request;
}

export auto project_home_radio_values(const wire::M_PlayerQueueMsg& queue) -> HomeRadioValues {
    return project_configuration(queue.f_configuration);
}

export auto home_default_radio_values(const HomeRadio& radio) -> HomeRadioValues {
    auto values = HomeRadioValueList::with_capacity_in(radio.fields.len(), store_allocator());
    for (const auto& field : radio.fields.as_slice())
        values.push({ store_text(field.key.as_str()), store_text(field.value.as_str()) });
    return make_store_rc<HomeRadioValueList>(rstd::move(values)).to_const();
}
} // namespace qcm::vui_ui
