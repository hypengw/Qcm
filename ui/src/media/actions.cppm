export module qcm.vui_ui:media.actions;
import :backend.entities;
import :backend.presentation_message;
import :media.browse;
import rstd;
import vui;
import vui.compose;

using namespace rstd::prelude;

namespace cx = vui::compose;

export namespace qcm::vui_ui
{
enum class MediaActionState
{
    Idle,
    Pending,
    Succeeded,
    Failed
};

enum class MediaActionDisabledReason
{
    None,
    ChangePending,
    FavoriteStatusUnavailable,
    PlaylistCannotBeDeleted,
    SongNotPlayable,
    AlreadyPlaying,
    PlayerUnavailable,
    UnavailableInRadio,
    AnotherChangePending,
    NoEditablePlaylists
};

enum class MediaActionMessage
{
    None,
    Saving,
    AddedToPlaylist,
    AddedToFavorites,
    RemovedFromFavorites,
    AlreadyInPlaylist,
    CouldNotSaveChange
};

struct MediaActionOption {
    bool                      visible {}, enabled {};
    MediaActionDisabledReason disabled_reason {};
    String                    disabled_detail;
    MediaActionState          state {};
    String                    message;
    MediaActionMessage        message_kind {};

    auto clone() const -> MediaActionOption {
        return { visible, enabled,         disabled_reason, disabled_detail.clone(),
                 state,   message.clone(), message_kind };
    }
    void clone_from(const MediaActionOption& other) { *this = other.clone(); }
};

struct MediaActionsSnapshot {
    MediaKey          subject;
    String            label;
    MediaActionOption play_next, add_to_playlist, collection, comments;
    bool              collected {};
    MediaActionOption play, remove, copy_title, copy_artists, copy_link;
    MediaActionOption copy_album, copy_song_information;
    Option<MediaKey>  related_album;
    BrowseRows        related_artists;

    auto clone() const -> MediaActionsSnapshot {
        return { subject,
                 label.clone(),
                 play_next.clone(),
                 add_to_playlist.clone(),
                 collection.clone(),
                 comments.clone(),
                 collected,
                 play.clone(),
                 remove.clone(),
                 copy_title.clone(),
                 copy_artists.clone(),
                 copy_link.clone(),
                 copy_album.clone(),
                 copy_song_information.clone(),
                 related_album ? Some(MediaKey(*related_album)) : None<MediaKey>(),
                 related_artists };
    }
    void clone_from(const MediaActionsSnapshot& other) { *this = other.clone(); }
};

enum class MediaActionKind
{
    PlayNext,
    AddToPlaylist,
    SetCollected,
    Play,
    Delete,
    CopyTitle,
    CopyArtists,
    CopyAlbum,
    CopySongInformation,
    CopyLink
};

struct MediaActionCommand {
    MediaActionKind                  kind;
    MediaKey                         subject;
    Option<MediaKey>                 source, playlist;
    bool                             collected {};
    cx::OptionalAction<void()>       on_success;
    cx::OptionalAction<void(String)> on_error;
};

using ReadMediaActions             = cx::Action<Option<MediaActionsSnapshot>(const MediaKey&)>;
using DispatchMediaAction          = cx::Action<void(MediaActionCommand)>;
using OpenCommentsSignature        = void(MediaKey, String, cx::FocusRequester);
using OpenMediaComments            = cx::Action<OpenCommentsSignature>;
using OptionalOpenMediaComments    = cx::OptionalAction<OpenCommentsSignature>;
using ChooseArtistsSignature       = void(BrowseRows, Option<cx::FocusRequester>);
using ChooseRelatedArtists         = cx::Action<ChooseArtistsSignature>;
using OptionalChooseRelatedArtists = cx::OptionalAction<ChooseArtistsSignature>;

struct RelatedMediaNavigation {
    ActivateMedia        open_album;
    ChooseRelatedArtists open_artists;
};

struct MediaPlaylistManagement {
    cx::Action<void(const MediaKey&)> create, link;
};

struct MediaPlaylistSource {
    rstd::rc::Rc<const ClientMessage> error;
    bool                              loading {}, has_more {};
    cx::Action<void()>                load;
    Option<MediaPlaylistManagement>   management;

    auto clone() const -> MediaPlaylistSource {
        return { error, loading, has_more, load, management.clone() };
    }
    void clone_from(const MediaPlaylistSource& other) { *this = other.clone(); }
};

enum class MediaMenuPlacement
{
    Auto,
    Above
};

struct SongFavoriteActivity {
    i64  song {};
    bool writing {};

    auto operator==(const SongFavoriteActivity&) const -> bool = default;
};

struct SongRowAccess {
    cx::Action<SongRowFacts(i64)>                             read;
    cx::Action<Option<BackendEntities::SongObservation>(i64)> watch;
    vui::state::Value<SongFavoriteActivity>                   activity;
    cx::Action<void(i64, bool)>                               set_favorite;
};

using SongRowHandle = rstd::rc::Rc<const SongRowAccess>;

struct MediaActionsMount {
    cx::Action<void(MediaKey, Option<MediaKey>, cx::NodeRef, cx::FocusRequester,
                    MediaMenuPlacement)>
                  open;
    SongRowHandle song_rows;

    friend auto operator==(const MediaActionsMount& a, const MediaActionsMount& b) -> bool {
        return a.open.same_instance(b.open);
    }
};
using MediaActionsHandle = rstd::rc::Rc<const MediaActionsMount>;

struct [[pmacro::derive("rstd::Clone")]] MediaActionsHostArgs {
    ReadMediaActions                   read;
    DispatchMediaAction                dispatch;
    OptionalOpenMediaComments          comments {};
    BrowseRows                         playlists;
    cx::ContentFor<MediaActionsHandle> body;
    Option<MediaPlaylistSource>        source {};
    Option<RelatedMediaNavigation>     related {};
    SongRowHandle                      song_rows {};
};

[[vui::compose]]
auto media_actions_host(MediaActionsHostArgs args) -> cx::Element;

[[vui::compose]]
auto media_comments_button(OpenMediaComments open, MediaKey subject, ref<str> label) -> cx::Element;

[[vui::compose]]
auto media_actions_button(MediaActionsMount mount, const MediaKey& subject, ref<str> label,
                          Option<MediaKey>   source    = {},
                          MediaMenuPlacement placement = MediaMenuPlacement::Auto) -> cx::Element;
} // namespace qcm::vui_ui
