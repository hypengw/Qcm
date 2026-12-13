export module qcm.backend:convert;
export import :protocol.types;
export import rstd;
import :model.album;
import :model.artist;
import :model.home;
import :model.library;
import :model.mix_model;
import :model.song;
import :db.timestamp;
import qcm.protocol.wire;
using qcm::protocol::WireBox;
using namespace rstd::prelude;

export namespace rstd
{
template<>
struct Impl<convert::From<qcm::backend::Song>, WireBox<p_qcm::p_msg::p_entity::M_SongFields>> {
    static auto from(qcm::backend::Song song) -> WireBox<p_qcm::p_msg::p_entity::M_SongFields>;
};

template<>
struct Impl<convert::From<qcm::backend::Album>, WireBox<p_qcm::p_msg::p_entity::M_AlbumFields>> {
    static auto from(qcm::backend::Album album) -> WireBox<p_qcm::p_msg::p_entity::M_AlbumFields>;
};

template<>
struct Impl<convert::From<qcm::backend::Artist>, WireBox<p_qcm::p_msg::p_entity::M_ArtistFields>> {
    static auto from(qcm::backend::Artist artist)
        -> WireBox<p_qcm::p_msg::p_entity::M_ArtistFields>;
};

template<>
struct Impl<convert::From<qcm::backend::Mix>, WireBox<p_qcm::p_msg::p_entity::M_MixFields>> {
    static auto from(qcm::backend::Mix mix) -> WireBox<p_qcm::p_msg::p_entity::M_MixFields>;
};

template<>
struct Impl<convert::From<ref<qcm::backend::Song>>, WireBox<p_qcm::p_msg::p_model::M_Song>> {
    static auto from(ref<qcm::backend::Song> value) -> WireBox<p_qcm::p_msg::p_model::M_Song>;
};
template<>
struct Impl<convert::From<ref<qcm::backend::Album>>, WireBox<p_qcm::p_msg::p_model::M_Album>> {
    static auto from(ref<qcm::backend::Album> value) -> WireBox<p_qcm::p_msg::p_model::M_Album>;
};
template<>
struct Impl<convert::From<ref<qcm::backend::Artist>>, WireBox<p_qcm::p_msg::p_model::M_Artist>> {
    static auto from(ref<qcm::backend::Artist> value) -> WireBox<p_qcm::p_msg::p_model::M_Artist>;
};
template<>
struct Impl<convert::From<ref<qcm::backend::Mix>>, WireBox<p_qcm::p_msg::p_model::M_Mix>> {
    static auto from(ref<qcm::backend::Mix> value) -> WireBox<p_qcm::p_msg::p_model::M_Mix>;
};
template<>
struct Impl<convert::From<qcm::backend::Timestamp>, WireBox<p_google::p_protobuf::M_Timestamp>> {
    static auto from(qcm::backend::Timestamp value) -> WireBox<p_google::p_protobuf::M_Timestamp>;
};
template<>
struct Impl<convert::From<qcm::backend::DatabaseDateTime>,
            WireBox<p_google::p_protobuf::M_Timestamp>> {
    static auto from(qcm::backend::DatabaseDateTime value)
        -> WireBox<p_google::p_protobuf::M_Timestamp>;
};
template<>
struct Impl<convert::From<qcm::backend::Library>, WireBox<p_qcm::p_msg::p_model::M_Library>> {
    static auto from(qcm::backend::Library value) -> WireBox<p_qcm::p_msg::p_model::M_Library>;
};
template<>
struct Impl<convert::From<qcm::backend::HomeBlock>, WireBox<p_qcm::p_msg::p_model::M_HomeBlock>> {
    static auto from(qcm::backend::HomeBlock value) -> WireBox<p_qcm::p_msg::p_model::M_HomeBlock>;
};
template<>
struct Impl<convert::From<ref<qcm::backend::HomeBlock>>,
            WireBox<p_qcm::p_msg::p_model::M_HomeBlock>> {
    static auto from(ref<qcm::backend::HomeBlock> value)
        -> WireBox<p_qcm::p_msg::p_model::M_HomeBlock>;
};
} // namespace rstd
