export module qcm.vui_ui:backend.presentation_message;
import :memory;
import :l10n.window;
import :l10n.playback;
import rstd;
import vui.compose;

using namespace rstd::prelude;

export namespace qcm::vui_ui
{
enum class ClientMessageKind
{
    External,
    Disconnected,
    BackendConnectionClosed,
    IncompatibleBackend,
    AlbumUnavailable,
    UpdateFavoriteFailed,
    StorageUsageFailed,
    MediaUpdateFailed,
    ImageUsageFailed,
    ImageUpdateFailed,
    ImageLimitSaveFailed,
    TooManyMixes,
    PlaybackDisconnected,
    PlaybackCommandLimit,
    NoPlayableTracks,
    QueueChanged,
    PlaylistNoPlayableSongs,
    InvalidPlaybackResponse,
    PlaybackRejected,
    LibraryNoPlayableSongs,
    QueueNotReady,
    ItemNotPlayable,
    ShareLinkUnavailable,
    ShareLinkLoadFailed
};

struct ClientMessage {
    ClientMessageKind kind {};
    SmallStr          detail;

    ClientMessage() = default;
    ClientMessage(ClientMessageKind kind): kind(kind) {}
    ClientMessage(ClientMessageKind kind, ref<str> detail)
        : kind(kind), detail(store_text(detail)) {}

    static auto external(ref<str> detail) -> ClientMessage {
        return { ClientMessageKind::External, detail };
    }
};

[[vui::compose]]
auto present_message(const ClientMessage& message) -> String {
    namespace text = l10n::window;
    using enum ClientMessageKind;
    switch (message.kind) {
    case External: return String::make(message.detail.as_str());
    case Disconnected: return text::disconnected();
    case BackendConnectionClosed: return text::backend_connection_closed();
    case IncompatibleBackend: return text::incompatible_backend();
    case AlbumUnavailable: return text::album_unavailable();
    case UpdateFavoriteFailed: return text::update_favorite_failed();
    case StorageUsageFailed: return text::storage_usage_failed();
    case MediaUpdateFailed: return text::media_update_failed();
    case ImageUsageFailed: return text::image_usage_failed();
    case ImageUpdateFailed: return text::image_update_failed();
    case ImageLimitSaveFailed: return text::image_limit_save_failed();
    case TooManyMixes: return text::too_many_mixes();
    case PlaybackDisconnected: return text::playback_disconnected();
    case PlaybackCommandLimit: return text::playback_command_limit();
    case NoPlayableTracks: return text::no_playable_tracks();
    case QueueChanged: return text::queue_changed();
    case PlaylistNoPlayableSongs: return text::playlist_no_playable_songs();
    case InvalidPlaybackResponse: return text::invalid_playback_response();
    case PlaybackRejected: return text::playback_rejected();
    case LibraryNoPlayableSongs: return text::library_no_playable_songs();
    case QueueNotReady: return text::queue_not_ready();
    case ItemNotPlayable: return text::item_not_playable();
    case ShareLinkUnavailable: return l10n::playback::no_public_share_link();
    case ShareLinkLoadFailed: return l10n::playback::could_not_load_share_link();
    }
    rstd::unreachable();
}
} // namespace qcm::vui_ui
