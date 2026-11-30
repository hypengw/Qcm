module qcm.vui_ui;
import :media.actions;
import :backend.presentation_message;
import :memory;
import :backend.entities;
import :media.browse;
import :icons;
import :l10n.playback;
import :pages.mix.choice_list;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
namespace
{
using namespace vui;
using rstd::rc::Rc;

enum class PopupPane
{
    Closed,
    Menu,
    Playlist,
    RestoreFocus
};

struct PopupOrigin {
    MediaKey           subject;
    Option<MediaKey>   source;
    cx::NodeRef        anchor;
    cx::FocusRequester focus;
    MediaMenuPlacement placement;
};

struct ActionPopup {
    Rc<const PopupOrigin> origin;
    PopupPane             pane {};

    friend auto operator==(const ActionPopup& a, const ActionPopup& b) -> bool {
        return a.origin.get() == b.origin.get() && a.pane == b.pane;
    }
};

using PopupState = cx::State<ActionPopup>;

auto make_mount(PopupState popup, SongRowHandle song_rows) -> MediaActionsMount {
    using Open = decltype(MediaActionsMount::open);
    return { Open { [popup](MediaKey subject,
                            Option<MediaKey>
                                               source,
                            cx::NodeRef        anchor,
                            cx::FocusRequester focus,
                            MediaMenuPlacement placement) {
                 if (anchor.id().is_err()) return;
                 (void)focus.request_focus();
                 auto origin = rstd::rc::make_rc<PopupOrigin>(PopupOrigin { rstd::move(subject),
                                                                            rstd::move(source),
                                                                            rstd::move(anchor),
                                                                            rstd::move(focus),
                                                                            placement });
                 (void)popup.set({ origin.to_const(), PopupPane::Menu });
             } },
             rstd::move(song_rows) };
}

auto transition(PopupState popup, const ActionPopup& from, PopupPane to) -> bool {
    const auto current = vui::state::read(popup.value());
    return current && current->value() == from &&
           popup.set(to == PopupPane::Closed ? ActionPopup {} : ActionPopup { from.origin, to })
               .is_ok();
}

auto available(const MediaActionOption& option) -> bool {
    return option.visible && option.enabled && option.state != MediaActionState::Pending;
}

auto has_copy(const MediaActionsSnapshot& snapshot) -> bool {
    return snapshot.copy_title.visible || snapshot.copy_artists.visible ||
           snapshot.copy_album.visible || snapshot.copy_song_information.visible ||
           snapshot.copy_link.visible;
}

auto related_album_target(const MediaActionsSnapshot& snapshot, const PopupOrigin& origin)
    -> const MediaKey* {
    const auto& album = snapshot.related_album;
    if (snapshot.subject.kind != MediaKind::Song || ! album ||
        (origin.source && *origin.source == *album))
        return nullptr;
    return &*album;
}

auto has_related_artists(const MediaActionsSnapshot& snapshot) -> bool {
    return snapshot.subject.kind == MediaKind::Song && snapshot.related_artists &&
           ! snapshot.related_artists->is_empty();
}

auto copy_key(const Option<MediaKey>& key) -> Option<MediaKey> {
    return key ? Some(MediaKey(*key)) : None<MediaKey>();
}

auto disabled_feedback(const MediaActionOption& option) -> String {
    using Reason = MediaActionDisabledReason;
    if (! option.disabled_detail.is_empty()) return option.disabled_detail.clone();
    switch (option.disabled_reason) {
    case Reason::None: return l10n::playback::not_available();
    case Reason::ChangePending: return l10n::playback::change_pending();
    case Reason::FavoriteStatusUnavailable: return l10n::playback::favorite_status_unavailable();
    case Reason::PlaylistCannotBeDeleted: return l10n::playback::playlist_cannot_be_deleted();
    case Reason::SongNotPlayable: return l10n::playback::song_not_playable();
    case Reason::AlreadyPlaying: return l10n::playback::already_playing();
    case Reason::PlayerUnavailable: return l10n::playback::player_unavailable();
    case Reason::UnavailableInRadio: return l10n::playback::unavailable_in_radio();
    case Reason::AnotherChangePending: return l10n::playback::another_change_pending();
    case Reason::NoEditablePlaylists: return l10n::playback::no_editable_playlists();
    }
    rstd::unreachable();
}

auto feedback(const MediaActionOption& option) -> String {
    if (option.state != MediaActionState::Idle) {
        if (! option.message.is_empty()) return option.message.clone();
        switch (option.message_kind) {
        case MediaActionMessage::None: break;
        case MediaActionMessage::Saving: return l10n::playback::saving();
        case MediaActionMessage::AddedToPlaylist: return l10n::playback::added_to_playlist();
        case MediaActionMessage::AddedToFavorites: return l10n::playback::added_to_favorites();
        case MediaActionMessage::RemovedFromFavorites:
            return l10n::playback::removed_from_favorites();
        case MediaActionMessage::AlreadyInPlaylist: return l10n::playback::already_in_playlist();
        case MediaActionMessage::CouldNotSaveChange: return l10n::playback::could_not_save_change();
        }
    }
    switch (option.state) {
    case MediaActionState::Pending: return l10n::playback::working();
    case MediaActionState::Succeeded: return l10n::playback::done();
    case MediaActionState::Failed: return l10n::playback::action_failed();
    case MediaActionState::Idle: return option.enabled ? String {} : disabled_feedback(option);
    }
    rstd::unreachable();
}

auto request_dismiss(PopupState popup, ActionPopup active, PopupPane to)
    -> cx::Action<void(PopupCloseReason)> {
    return cx::Action<void(PopupCloseReason)> { [popup, active, to](PopupCloseReason) {
        (void)transition(popup, active, to);
    } };
}

auto read_active_snapshot(PopupState popup, const ActionPopup& active, ReadMediaActions read)
    -> Option<MediaActionsSnapshot> {
    const auto current = vui::state::read(popup.value());
    if (! current || current->value() != active || active.origin->anchor.id().is_err())
        return None();
    const auto& subject  = active.origin->subject;
    auto        snapshot = read(subject);
    if (! snapshot || snapshot->subject != subject) return None();
    return snapshot;
}

auto submit_action(PopupState popup, const ActionPopup& active, ReadMediaActions read,
                   DispatchMediaAction dispatch, MediaActionKind kind,
                   Option<MediaKey> playlist = {}, bool collected = false,
                   Option<cx::Action<void(String)>> on_error = {}) -> void {
    const auto snapshot = read_active_snapshot(popup, active, read);
    if (! snapshot) return;
    const auto&              origin = *active.origin.get();
    const MediaActionOption* option {};
    bool                     close {};
    switch (kind) {
    case MediaActionKind::Play: option = &snapshot->play; break;
    case MediaActionKind::PlayNext:
        option = &snapshot->play_next;
        close  = true;
        break;
    case MediaActionKind::AddToPlaylist:
        if (! playlist) return;
        option = &snapshot->add_to_playlist;
        break;
    case MediaActionKind::SetCollected:
        if (snapshot->collected == collected) return;
        option = &snapshot->collection;
        break;
    case MediaActionKind::Delete:
        option = &snapshot->remove;
        close  = true;
        break;
    case MediaActionKind::CopyTitle:
        option = &snapshot->copy_title;
        close  = true;
        break;
    case MediaActionKind::CopyArtists:
        option = &snapshot->copy_artists;
        close  = true;
        break;
    case MediaActionKind::CopyAlbum:
        option = &snapshot->copy_album;
        close  = true;
        break;
    case MediaActionKind::CopySongInformation:
        option = &snapshot->copy_song_information;
        close  = true;
        break;
    case MediaActionKind::CopyLink:
        option = &snapshot->copy_link;
        close  = true;
        break;
    }
    if (! option || ! available(*option) ||
        (close && ! transition(popup, active, PopupPane::Closed)))
        return;
    const bool close_on_success = kind == MediaActionKind::Play ||
                                  kind == MediaActionKind::SetCollected ||
                                  kind == MediaActionKind::AddToPlaylist;
    dispatch(MediaActionCommand {
        .kind       = kind,
        .subject    = origin.subject,
        .source     = copy_key(origin.source),
        .playlist   = rstd::move(playlist),
        .collected  = collected,
        .on_success = close_on_success
                          ? Some(cx::Action<void()> { [popup, active] {
                                (void)transition(popup, active, PopupPane::RestoreFocus);
                            } })
                          : None<cx::Action<void()>>(),
        .on_error   = rstd::move(on_error) });
}

auto action_icon(MediaActionKind kind) -> mat::VectorIcon {
    switch (kind) {
    case MediaActionKind::PlayNext: return icons::playlist_play();
    case MediaActionKind::AddToPlaylist: return icons::queue_music();
    case MediaActionKind::SetCollected: return icons::favorite();
    case MediaActionKind::Play: return icons::play_arrow();
    case MediaActionKind::Delete: return icons::icon_delete();
    case MediaActionKind::CopyTitle: return icons::title();
    case MediaActionKind::CopyArtists: return icons::person();
    case MediaActionKind::CopyAlbum: return icons::album();
    case MediaActionKind::CopySongInformation: return icons::info();
    case MediaActionKind::CopyLink: return icons::link();
    }
    rstd::unreachable();
}

[[vui::compose]]
auto menu_item(String label, const MediaActionOption& option, mat::ClickAction click, Index index,
               Index count, mat::VectorIcon icon, bool pending_in_leading = false,
               Option<cx::NodeRef> reference = {}) -> cx::Element {
    const bool show_progress = pending_in_leading && option.state == MediaActionState::Pending;
    auto       message       = show_progress ? String {} : feedback(option);
    auto leading = show_progress ? mat::ButtonSlot { [] [[vui::compose]] (
                                                         const mat::ButtonContentScope& scope) {
        return mat::circular_progress_indicator({ .extent = Some(Scalar(scope.icon_size)),
                                                  .label  = l10n::playback::action_in_progress() });
    } }
                                 : mat::button_icon_slot(icon);
    return mat::dropdown_menu_item(
        { .label           = rstd::move(label),
          .leading         = Some(rstd::move(leading)),
          .supporting_text = message.is_empty() ? None<String>() : Some(rstd::move(message)) },
        click,
        { .enabled   = available(option),
          .position  = { index, count },
          .reference = rstd::move(reference) });
}

[[vui::compose]]
auto command_item(String label, const MediaActionOption& option, MediaActionKind kind,
                  PopupState popup, ActionPopup active, ReadMediaActions read,
                  DispatchMediaAction dispatch, Index index, Index count,
                  Option<cx::NodeRef> reference = {}) -> cx::Element {
    return menu_item(rstd::move(label),
                     option,
                     mat::ClickAction { [popup, active, read, dispatch, kind] {
                         submit_action(popup, active, read, dispatch, kind);
                     } },
                     index,
                     count,
                     action_icon(kind),
                     kind == MediaActionKind::Play,
                     rstd::move(reference));
}

[[vui::compose]]
auto comments_item(const MediaActionOption& option, PopupState popup, ActionPopup active,
                   ReadMediaActions read, OpenMediaComments open, Index index, Index count)
    -> cx::Element {
    return menu_item(l10n::playback::comments(),
                     option,
                     mat::ClickAction { [popup, active, read, open] {
                         const auto latest = read_active_snapshot(popup, active, read);
                         if (latest && available(latest->comments) &&
                             transition(popup, active, PopupPane::Closed))
                             open(latest->subject, latest->label.clone(), active.origin->focus);
                     } },
                     index,
                     count,
                     icons::comment())
        .key(cx::Key { "comments"_str });
}

struct CopyTrigger {
    cx::NodeRef anchor;
    cx::FocusRequester focus;
    mat::ClickAction hover, activate, leave_for_sibling;
};

[[vui::compose]]
auto media_menu_items(const MediaActionsSnapshot& snapshot, PopupState popup, ActionPopup active,
                      ReadMediaActions read, DispatchMediaAction dispatch,
                      const Option<OpenMediaComments>&      comments,
                      const Option<cx::Action<void()>>&     load_editable_mixes,
                      const Option<RelatedMediaNavigation>& related, const CopyTrigger& copy)
    -> cx::Element {
    const bool  song          = snapshot.subject.kind == MediaKind::Song;
    const bool  show_comments = comments && snapshot.comments.visible;
    const bool  show_copy     = has_copy(snapshot);
    const bool  show_album    = related && related_album_target(snapshot, *active.origin);
    const bool  show_artists  = related && has_related_artists(snapshot);
    const Index count = Index(snapshot.play.visible) + Index(snapshot.play_next.visible) +
                        Index(snapshot.collection.visible) +
                        Index(snapshot.add_to_playlist.visible) + Index(snapshot.remove.visible) +
                        Index(show_album) + Index(show_artists) + Index(show_copy) +
                        Index(show_comments);
    Index       index {};
    Vec<cx::Element> items;
    if (snapshot.play.visible) {
        items.push(command_item(l10n::playback::play(),
                                snapshot.play,
                                MediaActionKind::Play,
                                popup,
                                active,
                                read,
                                dispatch,
                                index++,
                                count)
                       .key(cx::Key { "play"_str }));
    }
    if (snapshot.play_next.visible) {
        items.push(command_item(l10n::playback::play_next(),
                                snapshot.play_next,
                                MediaActionKind::PlayNext,
                                popup,
                                active,
                                read,
                                dispatch,
                                index++,
                                count)
                       .key(cx::Key { "play-next"_str }));
    }
    if (snapshot.collection.visible) {
        const bool collected = ! snapshot.collected;
        items.push(menu_item(collected ? l10n::playback::add_to_favorites()
                                       : l10n::playback::remove_from_favorites(),
                             snapshot.collection,
                             mat::ClickAction { [popup, active, read, dispatch, collected] {
                                 submit_action(popup,
                                               active,
                                               read,
                                               dispatch,
                                               MediaActionKind::SetCollected,
                                               {},
                                               collected);
                             } },
                             index++,
                             count,
                             action_icon(MediaActionKind::SetCollected),
                             true)
                       .key(cx::Key { "set-collected"_str }));
    }
    if (snapshot.add_to_playlist.visible) {
        items.push(
            menu_item(l10n::playback::add_to_mix(),
                      snapshot.add_to_playlist,
                      mat::ClickAction { [popup, active, read, load = load_editable_mixes.clone()] {
                          if (active.origin->anchor.id().is_err()) return;
                          const auto& subject = active.origin->subject;
                          const auto  latest  = read(subject);
                          if (latest && latest->subject == subject &&
                              available(latest->add_to_playlist) &&
                              transition(popup, active, PopupPane::Playlist) && load)
                              (*load)();
                      } },
                      index++,
                      count,
                      action_icon(MediaActionKind::AddToPlaylist))
                .key(cx::Key { "add-to-playlist"_str }));
    }
    const MediaActionOption navigation { .visible = true, .enabled = true };
    if (show_album) {
        items.push(menu_item(l10n::playback::go_to_album(),
                             navigation,
                             mat::ClickAction { [popup, active, read, open = related->open_album] {
                                 const auto latest = read_active_snapshot(popup, active, read);
                                 if (! latest) return;
                                 const auto target = related_album_target(*latest, *active.origin);
                                 if (target && transition(popup, active, PopupPane::Closed))
                                     open({ *target });
                             } },
                             index++,
                             count,
                             icons::album())
                       .key(cx::Key { "go-to-album"_str }));
    }
    if (show_artists) {
        items.push(
            menu_item(l10n::playback::go_to_artist(),
                      navigation,
                      mat::ClickAction { [popup, active, read, open = related->open_artists] {
                          const auto latest = read_active_snapshot(popup, active, read);
                          if (latest && has_related_artists(*latest) &&
                              transition(popup, active, PopupPane::Closed))
                              open(latest->related_artists,
                                   Some(cx::FocusRequester(active.origin->focus)));
                      } },
                      index++,
                      count,
                      icons::person())
                .key(cx::Key { "go-to-artist"_str }));
    }
    if (song && show_comments)
        items.push(
            comments_item(snapshot.comments, popup, active, read, *comments, index++, count));
    if (snapshot.remove.visible) {
        items.push(command_item(l10n::playback::delete_item(),
                                snapshot.remove,
                                MediaActionKind::Delete,
                                popup,
                                active,
                                read,
                                dispatch,
                                index++,
                                count)
                       .key(cx::Key { "delete"_str }));
    }
    Option<usize> copy_index;
    if (show_copy) {
        copy_index = Some(usize(items.len()));
        items.push(mat::dropdown_menu_input(
                       mat::dropdown_menu_item(
                           { .label    = l10n::playback::copy(),
                             .leading  = Some(mat::button_icon_slot(icons::content_copy())),
                             .trailing = Some(mat::button_icon_slot(icons::chevron_right())) },
                           copy.activate,
                           { .position        = { index++, count },
                             .reference       = Some(cx::NodeRef(copy.anchor)),
                             .focus_requester = Some(cx::FocusRequester(copy.focus)) }),
                       { .hover          = Some(mat::ClickAction(copy.hover)),
                         .navigate       = Some(mat::ClickAction(copy.activate)),
                         .navigation_key = vui::Key::Right,
                         .hover_delay_ns = 225'000'000 })
                       .key(cx::Key { "copy"_str }));
    }
    if (! song && show_comments)
        items.push(comments_item(snapshot.comments, popup, active, read, *comments, index, count));
    if (copy_index)
        for (usize i {}; i < items.len(); ++i)
            if (i != *copy_index)
                items[i] = mat::dropdown_menu_input(
                    rstd::move(items[i]),
                    { .hover = Some(mat::ClickAction(copy.leave_for_sibling)) });
    return mat::dropdown_menu_group(rstd::move(items));
}

struct CopyChoice {
    String (*label)();
    ref<str>          key;
    MediaActionOption MediaActionsSnapshot::* option;
    MediaActionKind                           command;
};

constexpr CopyChoice copy_choices[] {
    { l10n::playback::copy_title,
      "copy-title"_str,
      &MediaActionsSnapshot::copy_title,
      MediaActionKind::CopyTitle },
    { l10n::playback::copy_artists,
      "copy-artists"_str,
      &MediaActionsSnapshot::copy_artists,
      MediaActionKind::CopyArtists },
    { l10n::playback::copy_album,
      "copy-album"_str,
      &MediaActionsSnapshot::copy_album,
      MediaActionKind::CopyAlbum },
    { l10n::playback::copy_song_information,
      "copy-song-information"_str,
      &MediaActionsSnapshot::copy_song_information,
      MediaActionKind::CopySongInformation },
    { l10n::playback::copy_link,
      "copy-link"_str,
      &MediaActionsSnapshot::copy_link,
      MediaActionKind::CopyLink },
};

[[vui::compose]]
auto copy_menu_items(const MediaActionsSnapshot& snapshot, PopupState popup, ActionPopup active,
                     ReadMediaActions read, DispatchMediaAction dispatch,
                     const Option<cx::NodeRef>& initial, mat::ClickAction back) -> cx::Element {
    Index count {};
    for (auto choice : copy_choices) count += Index((snapshot.*choice.option).visible);
    Index            index {};
    bool             focus_bound {};
    Vec<cx::Element> items;
    for (auto choice : copy_choices) {
        const auto& option = snapshot.*choice.option;
        if (! option.visible) continue;
        const bool bind_focus = initial && ! focus_bound && available(option);
        items.push(command_item(choice.label(),
                                option,
                                choice.command,
                                popup,
                                active,
                                read,
                                dispatch,
                                index++,
                                count,
                                bind_focus ? initial.clone() : None<cx::NodeRef>())
                       .key(cx::Key { choice.key }));
        focus_bound |= bind_focus;
    }
    return mat::dropdown_menu_input(
        mat::dropdown_menu_group(rstd::move(items)),
        { .navigate = Some(rstd::move(back)), .navigation_key = vui::Key::Left });
}

struct CopyMenuState {
    bool        expanded {};
    Serial      focus_request {};
    friend auto operator==(const CopyMenuState&, const CopyMenuState&) -> bool = default;
};

[[vui::compose]]
auto media_menu(const MediaActionsSnapshot& snapshot, PopupState popup, ActionPopup active,
                ReadMediaActions read, DispatchMediaAction dispatch,
                const Option<OpenMediaComments>&      comments,
                const Option<cx::Action<void()>>&     load_editable_mixes,
                const Option<RelatedMediaNavigation>& related) -> cx::Element {
    auto group =
        cx::group(cx::Key { Serial(reinterpret_cast<rstd::uintptr_t>(active.origin.get())) });
    const auto state  = cx::state(CopyMenuState {});
    const auto open   = cx::read(state.value()).value();
    const auto anchor = has_copy(snapshot) ? cx::node() : cx::NodeRef {};
    const auto focus  = *cx::require(cx::remember_focus_requester().get());
    const auto show   = [popup, active, read, state, focus](bool request_focus) {
        const auto live = vui::state::read(state.value());
        if (! live || (! request_focus && live->value().expanded)) return;
        const auto subject = read_active_snapshot(popup, active, read);
        if (! subject || ! has_copy(*subject)) return;
        if (request_focus) (void)focus.request_focus();
        (void)state.set({ true, request_focus ? new_session() : Serial() });
    };
    const mat::ClickAction hide { [state, focus] {
        (void)state.set({});
        (void)focus.request_focus_when_ready();
    } };
    const CopyTrigger copy {
        anchor,
        focus,
        mat::ClickAction { [show] {
            show(false);
        } },
        mat::ClickAction { [show] {
            show(true);
        } },
        mat::ClickAction { [state] {
            (void)state.set({});
        } },
    };
    Vec<cx::Element> overlays;
    if (has_copy(snapshot)) {
        Option<cx::NodeRef> initial;
        if (open.focus_request)
            for (auto choice : copy_choices)
                if (available(snapshot.*choice.option)) {
                    auto request = cx::group(cx::Key { open.focus_request });
                    initial      = Some(cx::node(cx::Key { Serial(choice.command) }));
                    break;
                }
        overlays.push(
            mat::dropdown_menu(open.expanded,
                               anchor,
                               cx::Content { [snapshot = snapshot.clone(),
                                              popup,
                                              active,
                                              read,
                                              dispatch,
                                              initial = initial.clone(),
                                              hide] [[vui::compose]] () {
                                   return copy_menu_items(
                                       snapshot, popup, active, read, dispatch, initial, hide);
                               } },
                               cx::Action<void(PopupCloseReason)> { [state](PopupCloseReason) {
                                   (void)state.set({});
                               } },
                               { .escape        = EscapePolicy::Ignore,
                                 .submenu       = true,
                                 .initial_focus = rstd::move(initial) })
                .key(cx::Key { "copy-submenu"_str }));
    } else if (open.expanded) {
        cx::on_commit([state](cx::CommittedContext&) {
            return state.set({});
        });
    }
    return mat::dropdown_menu_with_overlays(
        true,
        active.origin->anchor,
        cx::Content { [snapshot = snapshot.clone(),
                       popup,
                       active,
                       read,
                       dispatch,
                       comments            = comments.clone(),
                       load_editable_mixes = load_editable_mixes.clone(),
                       related             = related.clone(),
                       copy] [[vui::compose]] () {
            return media_menu_items(snapshot,
                                    popup,
                                    active,
                                    read,
                                    dispatch,
                                    comments,
                                    load_editable_mixes,
                                    related,
                                    copy);
        } },
        rstd::move(overlays),
        cx::Action<void(PopupCloseReason)> { [popup, active, state, hide](PopupCloseReason reason) {
            const auto live = vui::state::read(state.value());
            if (reason == PopupCloseReason::Escape && live && live->value().expanded)
                hide();
            else
                (void)transition(popup, active, PopupPane::Closed);
        } },
        { .anchor_position = active.origin->placement == MediaMenuPlacement::Above
                                 ? mat::MenuAnchorPosition::Above
                                 : mat::MenuAnchorPosition::Below });
}

auto dialog_text(ref<str> text, const mat::DialogContentStyle& style) -> cx::Element {
    auto format = style.text.view();
    format.wrap = TextWrap::WordOrCharacter;
    return cx::with_semantics(cx::text(text).format(format).color(style.color),
                              { .role = SemanticsRole::Text, .label = String::make(text) });
}

[[vui::compose]]
auto playlist_management_button(String label, mat::VectorIcon icon, bool enabled,
                                cx::Action<Option<MediaKey>()> read_subject,
                                cx::Action<void(const MediaKey&)> open) -> cx::Element {
    const auto focus  = *cx::require(cx::remember_focus_requester().get());
    auto       button = mat::icon_button(label.clone(),
                                         mat::button_icon_slot(icon),
                                         mat::ClickAction { [read_subject, open, focus] {
                                       const auto subject = read_subject();
                                       if (! subject) return;
                                       (void)focus.request_focus();
                                       open(*subject);
                                         } },
                                         { .enabled = enabled });
    return mat::tooltip_box(
        cx::focus_requester(rstd::move(button), focus),
        mat::TooltipContent { [label = rstd::move(label)](const mat::TooltipScope&) {
            return mat::plain_tooltip(label.clone());
        } });
}

struct PlaylistWriteFeedback {
    rstd::rc::Rc<const SmallStr> error;

    auto operator==(const PlaylistWriteFeedback& other) const -> bool {
        return error.get() == other.error.get();
    }
};

[[vui::compose]]
auto playlist_dialog(const MediaActionsSnapshot& snapshot, BrowseRows playlists, PopupState popup,
                     ActionPopup active, ReadMediaActions read, DispatchMediaAction dispatch,
                     const Option<MediaPlaylistSource>& source) -> cx::Element {
    const auto& option = snapshot.add_to_playlist;
    auto close = mat::button(l10n::playback::cancel(),
                             mat::ClickAction { [popup, active] {
                                 (void)transition(popup, active, PopupPane::RestoreFocus);
                             } },
                             { .variant = mat::ButtonVariant::Text });
    const auto feedback_state = cx::state(PlaylistWriteFeedback {});
    const auto error          = cx::read(feedback_state.value()).value().error;
    const bool enabled        = available(option);
    const bool pending        = option.state == MediaActionState::Pending;
    rstd::rc::Rc<const cx::RemountContent> header;
    if (source && source->management) {
        auto read_subject = cx::Action<Option<MediaKey>()> {
            [popup, active, read]() -> Option<MediaKey> {
                auto latest = read_active_snapshot(popup, active, read);
                if (! latest || ! available(latest->add_to_playlist)) return None();
                return Some(rstd::move(latest->subject));
            } };
        auto content = cx::RemountContent {
            [management = *source->management, enabled, read_subject] [[vui::compose]] () {
                return cx::Row { playlist_management_button(l10n::playback::create_mix(),
                                                             icons::add(),
                                                             enabled,
                                                             read_subject,
                                                             management.create),
                                 playlist_management_button(l10n::playback::link_mix(),
                                                             icons::add_link(),
                                                             enabled,
                                                             read_subject,
                                                             management.link) };
            } };
        header = rstd::rc::make_rc<cx::RemountContent>(rstd::move(content)).to_const();
    }
    const MixChoiceList choices { .rows = playlists,
                                  .load_error =
                                      source ? source->error : rstd::rc::Rc<const ClientMessage>(),
                                  .write_error = error,
                                  .loading     = source && source->loading,
                                  .has_more    = source && source->has_more,
                                  .submitting  = pending,
                                  .unrequested = source && ! playlists,
                                  .enabled     = enabled };
    const auto          load = source ? source->load : cx::Action<void()> { [] {
    } };
    const auto          choose =
        ActivateMedia { [popup, active, read, dispatch, feedback_state](MediaActivation item) {
            (void)feedback_state.set({});
            submit_action(popup,
                          active,
                          read,
                          dispatch,
                          MediaActionKind::AddToPlaylist,
                          Some(rstd::move(item.key)),
                          false,
                          Some(cx::Action<void(String)> { [feedback_state](String message) {
                              (void)feedback_state.set({ share_store_text(message.as_str()) });
                          } }));
        } };
    return mat::alert_dialog(
        { .confirm = rstd::move(close),
          .title =
              Some(mat::DialogSlot { [] [[vui::compose]] (const mat::DialogContentStyle& style) {
                  return dialog_text(l10n::playback::add_to_mix().as_str(), style);
              } }),
          .body = Some(mat::DialogSlot {
              [choices, header, choose, load] [[vui::compose]] (const mat::DialogContentStyle& style) {
                  return mix_choice_list(choices, choose, load, style, header);
              } }) },
        request_dismiss(popup, active, PopupPane::RestoreFocus),
        { .width = Some(Scalar(360)) });
}
} // namespace

auto media_actions_host(ReadMediaActions read, DispatchMediaAction dispatch,
                        const Option<OpenMediaComments>& comments, BrowseRows playlists,
                        cx::ContentFor<MediaActionsHandle> body,
                        const Option<MediaPlaylistSource>& source,
                        const Option<RelatedMediaNavigation>& related,
                        SongRowHandle song_rows) -> cx::Element {
    const auto  popup   = cx::state(ActionPopup {});
    const auto  current = cx::read(popup.value()).value();
    const auto& mount   = *cx::require(
        cx::remember<MediaActionsHandle>([popup, song_rows] {
            return rstd::rc::make_rc<MediaActionsMount>(make_mount(popup, song_rows)).to_const();
        }).get());

    Vec<cx::Element> overlays;
    if (current.origin) {
        bool restore = current.pane == PopupPane::RestoreFocus;
        if (! restore) {
            const auto snapshot = read(current.origin->subject);
            if (! snapshot || snapshot->subject != current.origin->subject) {
                restore = true;
            } else if (current.pane == PopupPane::Playlist) {
                overlays.push(
                    playlist_dialog(*snapshot, playlists, popup, current, read, dispatch, source)
                        .key(cx::Key { "media-actions-playlist"_str }));
            } else if (snapshot->play.visible || snapshot->play_next.visible ||
                       snapshot->add_to_playlist.visible || snapshot->collection.visible ||
                       snapshot->remove.visible || has_copy(*snapshot) ||
                       (comments && snapshot->comments.visible) ||
                       (related && (related_album_target(*snapshot, *current.origin) ||
                                    has_related_artists(*snapshot)))) {
                Option<cx::Action<void()>> load;
                if (source && ! playlists && ! source->loading && ! source->error)
                    load = Some(cx::Action<void()>(source->load));
                overlays.push(
                    media_menu(*snapshot, popup, current, read, dispatch, comments, load, related)
                        .key(cx::Key { "media-actions-menu"_str }));
            } else {
                restore = true;
            }
        }
        if (restore) {
            cx::on_commit([popup, current](cx::CommittedContext&) -> cx::ComposeResult<empty> {
                const auto live = vui::state::read(popup.value());
                if (live && live->value() == current && popup.set(ActionPopup {}).is_ok())
                    (void)current.origin->focus.request_focus_when_ready();
                return Ok(empty {});
            });
        }
    }
    return cx::window_popup_host(body.compose(cx::Key { "media-actions-body"_str }, mount),
                                 rstd::move(overlays));
}

auto media_actions_host(ReadMediaActions read, DispatchMediaAction dispatch,
                        OpenMediaComments comments, BrowseRows playlists,
                        cx::ContentFor<MediaActionsHandle> body) -> cx::Element {
    return media_actions_host(read, dispatch, Some(rstd::move(comments)), playlists, body);
}

auto media_comments_button(OpenMediaComments open, MediaKey subject, ref<str> label)
    -> cx::Element {
    const auto focus  = *cx::require(cx::remember_focus_requester().get());
    auto       button =
        mat::icon_button(l10n::playback::comments(),
                         mat::button_icon_slot(icons::comment()),
                         mat::ClickAction { [open, subject, title = String::make(label), focus] {
                             (void)focus.request_focus();
                             open(subject, title.clone(), focus);
                         } });
    return mat::tooltip_box(cx::focus_requester(rstd::move(button), focus),
                            mat::TooltipContent { [] [[vui::compose]] (const mat::TooltipScope&) {
                                return mat::plain_tooltip(l10n::playback::comments());
                            } });
}

auto media_actions_button(MediaActionsMount mount, const MediaKey& subject, ref<str> label,
                          Option<MediaKey> source,
                          MediaMenuPlacement placement) -> cx::Element {
    auto group = cx::group(
        cx::Key { rstd::format("{}:{}", unsigned(subject.kind), subject.id.as_str()).as_str() });
    const auto anchor = cx::node();
    const auto focus  = *cx::require(cx::remember_focus_requester().get());
    auto       button = mat::icon_button(
        l10n::playback::more_actions_for(label),
        mat::button_icon_slot(icons::more_vert()),
        mat::ClickAction { [mount, subject, source = rstd::move(source), anchor, focus, placement] {
            mount.open(subject, copy_key(source), anchor, focus, placement);
        } });
    return mat::tooltip_box(cx::focus_requester(rstd::move(button).reference(anchor), focus),
                            mat::TooltipContent { [] [[vui::compose]] (const mat::TooltipScope&) {
                                return mat::plain_tooltip(l10n::playback::more_actions());
                            } });
}
} // namespace qcm::vui_ui
