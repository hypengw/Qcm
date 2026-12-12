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
    Serial             session { new_session() };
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
    return { .open =
                 [popup](MediaKey subject,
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
                 },
             .song_rows = rstd::move(song_rows) };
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

[[vui::compose]]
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

[[vui::compose]]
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
    return [popup, active, to](PopupCloseReason) {
        (void)transition(popup, active, to);
    };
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
                   cx::OptionalAction<void(String)> on_error = {}) -> void {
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
        .on_success = cx::action_if(close_on_success,
                                    [popup, active] {
                                        (void)transition(popup, active, PopupPane::RestoreFocus);
                                    }),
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
    auto leading = show_progress ? mat::ButtonSlot { [](const mat::ButtonContentScope& scope) {
        return mat::circular_progress_indicator({ .extent = Some(Scalar(scope.icon_size)),
                                                  .label  = l10n::playback::action_in_progress() });
    } }
                                 : mat::button_icon_slot(icon);
    return mat::dropdown_menu_item({
        .label           = rstd::move(label),
        .on_click        = click,
        .enabled         = available(option),
        .position        = { index, count },
        .reference       = rstd::move(reference),
        .supporting_text = message.is_empty() ? None<String>() : Some(rstd::move(message)),
        .leading         = rstd::move(leading),
    });
}

[[vui::compose]]
auto command_item(String label, const MediaActionOption& option, MediaActionKind kind,
                  PopupState popup, ActionPopup active, ReadMediaActions read,
                  DispatchMediaAction dispatch, Index index, Index count,
                  Option<cx::NodeRef> reference = {}) -> cx::Element {
    return menu_item(
        rstd::move(label),
        option,
        [popup, active, read, dispatch, kind] {
            submit_action(popup, active, read, dispatch, kind);
        },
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
    return menu_item(
               l10n::playback::comments(),
               option,
               [popup, active, read, open] {
                   const auto latest = read_active_snapshot(popup, active, read);
                   if (latest && available(latest->comments) &&
                       transition(popup, active, PopupPane::Closed))
                       open(latest->subject, latest->label.clone(), active.origin->focus);
               },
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

enum class MenuEntry
{
    Play,
    PlayNext,
    Favorite,
    Playlist,
    Album,
    Artists,
    Comments,
    Delete,
    Copy
};

struct MenuEntries {
    Vec<MenuEntry> rows;
    bool           copy;
};

auto menu_entries(const MediaActionsSnapshot& snapshot, const PopupOrigin& origin,
                  const MediaActionsHostArgs& args) -> MenuEntries {
    const bool     song     = snapshot.subject.kind == MediaKind::Song;
    const bool     comments = args.comments && snapshot.comments.visible;
    Vec<MenuEntry> entries;
    if (snapshot.play.visible) entries.push(MenuEntry::Play);
    if (snapshot.play_next.visible) entries.push(MenuEntry::PlayNext);
    if (snapshot.collection.visible) entries.push(MenuEntry::Favorite);
    if (snapshot.add_to_playlist.visible) entries.push(MenuEntry::Playlist);
    if (args.related && related_album_target(snapshot, origin)) entries.push(MenuEntry::Album);
    if (args.related && has_related_artists(snapshot)) entries.push(MenuEntry::Artists);
    if (song && comments) entries.push(MenuEntry::Comments);
    if (snapshot.remove.visible) entries.push(MenuEntry::Delete);
    const bool copy = has_copy(snapshot);
    if (copy) entries.push(MenuEntry::Copy);
    if (! song && comments) entries.push(MenuEntry::Comments);
    return { rstd::move(entries), copy };
}

struct MediaMenu {
    MediaActionsSnapshot           snapshot;
    MenuEntries                    entries;
    PopupState                     popup;
    ActionPopup                    active;
    ReadMediaActions               read;
    DispatchMediaAction            dispatch;
    OptionalOpenMediaComments      comments;
    cx::OptionalAction<void()>     load;
    Option<RelatedMediaNavigation> related;
};

[[vui::compose]]
auto related_item(const Rc<const MediaMenu>& menu, MenuEntry entry, Index index, Index count)
    -> cx::Element {
    const auto              popup  = menu->popup;
    const auto              active = menu->active;
    const auto              read   = menu->read;
    const MediaActionOption navigation { .visible = true, .enabled = true };
    if (entry == MenuEntry::Album) {
        return menu_item(
                   l10n::playback::go_to_album(),
                   navigation,
                   [popup, active, read, open = menu->related->open_album] {
                       const auto latest = read_active_snapshot(popup, active, read);
                       if (! latest) return;
                       const auto target = related_album_target(*latest, *active.origin);
                       if (target && transition(popup, active, PopupPane::Closed))
                           open({ *target });
                   },
                   index,
                   count,
                   icons::album())
            .key(cx::Key { "go-to-album"_str });
    }
    return menu_item(
               l10n::playback::go_to_artist(),
               navigation,
               [popup, active, read, open = menu->related->open_artists] {
                   const auto latest = read_active_snapshot(popup, active, read);
                   if (latest && has_related_artists(*latest) &&
                       transition(popup, active, PopupPane::Closed))
                       open(latest->related_artists,
                            Some(cx::FocusRequester(active.origin->focus)));
               },
               index,
               count,
               icons::person())
        .key(cx::Key { "go-to-artist"_str });
}

[[vui::compose]]
auto copy_trigger_item(const CopyTrigger& copy, Index index, Index count) -> cx::Element {
    return mat::dropdown_menu_input(mat::dropdown_menu_item({
                                        .label           = l10n::playback::copy(),
                                        .on_click        = copy.activate,
                                        .position        = { index, count },
                                        .reference       = Some(cx::NodeRef(copy.anchor)),
                                        .focus_requester = Some(cx::FocusRequester(copy.focus)),
                                        .leading  = mat::button_icon_slot(icons::content_copy()),
                                        .trailing = mat::button_icon_slot(icons::chevron_right()),
                                    }),
                                    { .hover          = copy.hover,
                                      .navigate       = copy.activate,
                                      .navigation_key = vui::Key::Right,
                                      .hover_delay_ns = 225'000'000 })
        .key(cx::Key { "copy"_str });
}

[[vui::compose]]
auto media_menu_item(const Rc<const MediaMenu>& menu, MenuEntry entry, Index index, Index count,
                     const CopyTrigger& copy) -> cx::Element {
    const auto& snapshot = menu->snapshot;
    const auto  popup    = menu->popup;
    const auto  active   = menu->active;
    const auto  read     = menu->read;
    const auto  dispatch = menu->dispatch;
    switch (entry) {
    case MenuEntry::Play:
        return command_item(l10n::playback::play(),
                            snapshot.play,
                            MediaActionKind::Play,
                            popup,
                            active,
                            read,
                            dispatch,
                            index,
                            count)
            .key(cx::Key { "play"_str });
    case MenuEntry::PlayNext:
        return command_item(l10n::playback::play_next(),
                            snapshot.play_next,
                            MediaActionKind::PlayNext,
                            popup,
                            active,
                            read,
                            dispatch,
                            index,
                            count)
            .key(cx::Key { "play-next"_str });
    case MenuEntry::Favorite: {
        const bool collected = ! snapshot.collected;
        return menu_item(
                   collected ? l10n::playback::add_to_favorites()
                             : l10n::playback::remove_from_favorites(),
                   snapshot.collection,
                   [popup, active, read, dispatch, collected] {
                       submit_action(popup,
                                     active,
                                     read,
                                     dispatch,
                                     MediaActionKind::SetCollected,
                                     {},
                                     collected);
                   },
                   index,
                   count,
                   action_icon(MediaActionKind::SetCollected),
                   true)
            .key(cx::Key { "set-collected"_str });
    }
    case MenuEntry::Playlist:
        return menu_item(
                   l10n::playback::add_to_mix(),
                   snapshot.add_to_playlist,
                   [popup, active, read, load = menu->load] {
                       const auto latest = read_active_snapshot(popup, active, read);
                       if (latest && available(latest->add_to_playlist) &&
                           transition(popup, active, PopupPane::Playlist) && load)
                           (*load)();
                   },
                   index,
                   count,
                   action_icon(MediaActionKind::AddToPlaylist))
            .key(cx::Key { "add-to-playlist"_str });
    case MenuEntry::Album:
    case MenuEntry::Artists: return related_item(menu, entry, index, count);
    case MenuEntry::Comments:
        return comments_item(snapshot.comments, popup, active, read, *menu->comments, index, count);
    case MenuEntry::Delete:
        return command_item(l10n::playback::delete_item(),
                            snapshot.remove,
                            MediaActionKind::Delete,
                            popup,
                            active,
                            read,
                            dispatch,
                            index,
                            count)
            .key(cx::Key { "delete"_str });
    case MenuEntry::Copy: return copy_trigger_item(copy, index, count);
    }
    rstd::unreachable();
}

[[vui::compose]]
auto media_menu_items(const Rc<const MediaMenu>& menu, const CopyTrigger& copy) -> cx::Element {
    const auto       count   = Index(menu->entries.rows.len().to_primitive());
    const bool       submenu = menu->entries.copy;
    Vec<cx::Element> items;
    for (Index index {}; index < count; ++index) {
        const auto entry = menu->entries.rows[usize(index)];
        auto       group = cx::group(cx::Key { Serial(entry) });
        auto       item  = media_menu_item(menu, entry, index, count, copy);
        if (submenu && entry != MenuEntry::Copy)
            item = mat::dropdown_menu_input(rstd::move(item), { .hover = copy.leave_for_sibling });
        items.push(rstd::move(item));
    }
    return mat::dropdown_menu_group({ .items = rstd::move(items) });
}

struct CopyChoice {
    ref<str>          key;
    MediaActionOption MediaActionsSnapshot::* option;
    MediaActionKind                           command;
};

constexpr CopyChoice copy_choices[] {
    { "copy-title"_str, &MediaActionsSnapshot::copy_title, MediaActionKind::CopyTitle },
    { "copy-artists"_str, &MediaActionsSnapshot::copy_artists, MediaActionKind::CopyArtists },
    { "copy-album"_str, &MediaActionsSnapshot::copy_album, MediaActionKind::CopyAlbum },
    { "copy-song-information"_str,
      &MediaActionsSnapshot::copy_song_information,
      MediaActionKind::CopySongInformation },
    { "copy-link"_str, &MediaActionsSnapshot::copy_link, MediaActionKind::CopyLink },
};

[[vui::compose]]
auto copy_label(MediaActionKind kind) -> String {
    switch (kind) {
    case MediaActionKind::CopyTitle: return l10n::playback::copy_title();
    case MediaActionKind::CopyArtists: return l10n::playback::copy_artists();
    case MediaActionKind::CopyAlbum: return l10n::playback::copy_album();
    case MediaActionKind::CopySongInformation: return l10n::playback::copy_song_information();
    case MediaActionKind::CopyLink: return l10n::playback::copy_link();
    default: rstd::unreachable();
    }
}

[[vui::compose]]
auto copy_menu_items(const Rc<const MediaMenu>& menu, const Option<cx::NodeRef>& initial,
                     mat::ClickAction back) -> cx::Element {
    const auto& snapshot = menu->snapshot;
    Index count {};
    for (auto choice : copy_choices) count += Index((snapshot.*choice.option).visible);
    Index            index {};
    bool             focus_bound {};
    Vec<cx::Element> items;
    for (auto choice : copy_choices) {
        const auto& option = snapshot.*choice.option;
        if (! option.visible) continue;
        const bool bind_focus = initial && ! focus_bound && available(option);
        items.push(command_item(copy_label(choice.command),
                                option,
                                choice.command,
                                menu->popup,
                                menu->active,
                                menu->read,
                                menu->dispatch,
                                index++,
                                count,
                                bind_focus ? initial.clone() : None<cx::NodeRef>())
                       .key(cx::Key { choice.key }));
        focus_bound |= bind_focus;
    }
    return mat::dropdown_menu_input(
        mat::dropdown_menu_group({ .items = rstd::move(items) }),
        { .navigate = rstd::move(back), .navigation_key = vui::Key::Left });
}

struct CopyMenuState {
    bool        expanded {};
    Serial      focus_request {};
    friend auto operator==(const CopyMenuState&, const CopyMenuState&) -> bool = default;
};

struct CopySubmenu {
    cx::State<CopyMenuState> state;
    CopyTrigger              trigger;
    mat::ClickAction         hide;
};

[[vui::compose]]
auto remember_copy_submenu(const Rc<const MediaMenu>& menu) -> CopySubmenu {
    const auto  popup    = menu->popup;
    const auto  active   = menu->active;
    const auto  read     = menu->read;
    const auto state  = cx::state(CopyMenuState {});
    const auto anchor = menu->entries.copy ? cx::node() : cx::NodeRef {};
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
    const CopyTrigger      copy {
        anchor,
        focus,
        [show] {
            show(false);
        },
        [show] {
            show(true);
        },
        [state] {
            (void)state.set({});
        },
    };
    return { state, copy, hide };
}

[[vui::compose]]
auto copy_submenu(const Rc<const MediaMenu>& menu, const CopySubmenu& copy, CopyMenuState open)
    -> cx::Element {
    const auto&         snapshot = menu->snapshot;
    Option<cx::NodeRef> initial;
    if (open.focus_request)
        for (auto choice : copy_choices)
            if (available(snapshot.*choice.option)) {
                auto request = cx::group(cx::Key { open.focus_request });
                initial      = Some(cx::node(cx::Key { Serial(choice.command) }));
                break;
            }
    return mat::dropdown_menu({
        .expanded = open.expanded,
        .anchor   = copy.trigger.anchor,
        .on_dismiss_request =
            [state = copy.state](PopupCloseReason) {
                (void)state.set({});
            },
        .options = { .escape        = EscapePolicy::Ignore,
                     .submenu       = true,
                     .initial_focus = initial.clone() },
        .content =
            [menu, initial = rstd::move(initial), hide = copy.hide] {
                return copy_menu_items(menu, initial, hide);
            },
    });
}

[[vui::compose]]
auto media_menu(Rc<const MediaMenu> menu) -> cx::Element {
    const auto       popup  = menu->popup;
    const auto       active = menu->active;
    const auto       copy   = remember_copy_submenu(menu);
    const auto       open   = copy.state.get();
    Vec<cx::Element> overlays;
    if (menu->entries.copy) {
        overlays.push(copy_submenu(menu, copy, open).key(cx::Key { "copy-submenu"_str }));
    } else if (open.expanded) {
        cx::on_commit([state = copy.state](cx::CommittedContext&) {
            return state.set({});
        });
    }
    return mat::dropdown_menu({
        .expanded = true,
        .anchor   = active.origin->anchor,
        .on_dismiss_request =
            [popup, active, state = copy.state, hide = copy.hide](PopupCloseReason reason) {
                const auto live = vui::state::read(state.value());
                if (reason == PopupCloseReason::Escape && live && live->value().expanded)
                    hide();
                else
                    (void)transition(popup, active, PopupPane::Closed);
            },
        .options  = { .anchor_position = active.origin->placement == MediaMenuPlacement::Above
                                             ? mat::MenuAnchorPosition::Above
                                             : mat::MenuAnchorPosition::Below },
        .overlays = rstd::move(overlays),
        .content =
            [menu, trigger = copy.trigger] {
                return media_menu_items(menu, trigger);
            },
    });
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
    auto       button = mat::icon_button({
        .label = label.clone(),
        .on_click =
            [read_subject, open, focus] {
                const auto subject = read_subject();
                if (! subject) return;
                (void)focus.request_focus();
                open(*subject);
            },
        .enabled = enabled,
        .content = mat::button_icon_slot(icon),
    });
    return mat::tooltip_box({
        .anchor = cx::focus_requester(rstd::move(button), focus),
        .content =
            [label = rstd::move(label)] {
                return mat::plain_tooltip({ .label = label.clone() });
            },
    });
}

struct PlaylistWriteFeedback {
    rstd::rc::Rc<const SmallStr> error;

    auto operator==(const PlaylistWriteFeedback& other) const -> bool {
        return error.get() == other.error.get();
    }
};

struct PlaylistSession {
    PopupState          popup;
    ActionPopup         active;
    ReadMediaActions    read;
    DispatchMediaAction dispatch;
};

[[vui::compose]]
auto remember_playlist_header(const PlaylistSession& session, bool enabled,
                              const Option<MediaPlaylistSource>& source)
    -> Rc<const cx::RemountContent> {
    if (! source || ! source->management) return {};
    const auto& [popup, active, read, dispatch] = session;
    const auto& management                      = *source->management;
    return cx::remember(
        { cx::by_identity(active.origin), enabled, read, management.create, management.link }, [&] {
            cx::Action<Option<MediaKey>()> read_subject =
                [popup, active, read]() -> Option<MediaKey> {
                auto latest = read_active_snapshot(popup, active, read);
                if (! latest || ! available(latest->add_to_playlist)) return None();
                return Some(rstd::move(latest->subject));
            };
            cx::RemountContent content =
                [management, enabled, read_subject] {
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
                };
            return rstd::rc::make_rc<cx::RemountContent>(rstd::move(content)).to_const();
        });
}

[[vui::compose]]
auto remember_playlist_choice(const PlaylistSession&           session,
                              cx::State<PlaylistWriteFeedback> feedback_state) -> ActivateMedia {
    const auto& [popup, active, read, dispatch] = session;
    return cx::remember(
        { cx::by_identity(active.origin), read, dispatch }, [&]() -> ActivateMedia {
            return [popup, active, read, dispatch, feedback_state](MediaActivation item) {
                (void)feedback_state.set({});
                submit_action(popup,
                              active,
                              read,
                              dispatch,
                              MediaActionKind::AddToPlaylist,
                              Some(rstd::move(item.key)),
                              false,
                              [feedback_state](String message) {
                                  (void)feedback_state.set({ share_store_text(message.as_str()) });
                              });
            };
        });
}

auto playlist_choices(const MediaActionOption& option, BrowseRows playlists,
                      const Option<MediaPlaylistSource>& source) -> MixChoiceList {
    return { .rows        = playlists,
             .load_error  = source ? source->error : Rc<const ClientMessage>(),
             .loading     = source && source->loading,
             .has_more    = source && source->has_more,
             .submitting  = option.state == MediaActionState::Pending,
             .unrequested = source && ! playlists,
             .enabled     = available(option) };
}

[[vui::compose]]
auto playlist_dialog(PlaylistSession session, MixChoiceList choices,
                     const Option<MediaPlaylistSource>& source) -> cx::Element {
    const auto popup                  = session.popup;
    const auto active                 = session.active;
    const auto feedback               = cx::state(PlaylistWriteFeedback {});
    choices.write_error               = feedback.get().error;
    auto                       header = remember_playlist_header(session, choices.enabled, source);
    auto                       choose = remember_playlist_choice(session, feedback);
    cx::OptionalAction<void()> load;
    if (source) load = source->load;
    return mat::alert_dialog({
        .on_dismiss_request = request_dismiss(popup, active, PopupPane::RestoreFocus),
        .options            = { .width = Some(Scalar(360)) },
        .title =
            [](const mat::DialogContentStyle& style) {
                return dialog_text(l10n::playback::add_to_mix().as_str(), style);
            },
        .content =
            [choices, header, choose, load](const mat::DialogContentStyle& style) {
                return mix_choice_list(choices, choose, load, style, header);
            },
        .confirm_button =
            [popup, active] {
                return mat::button({
                    .label = l10n::playback::cancel(),
                    .on_click =
                        [popup, active] {
                            (void)transition(popup, active, PopupPane::RestoreFocus);
                        },
                    .variant = mat::ButtonVariant::Text,
                });
            },
    });
}

[[vui::compose]]
auto remember_media_actions(PopupState popup, SongRowHandle song_rows) -> MediaActionsHandle {
    return cx::remember({ cx::by_identity(song_rows) }, [popup, song_rows] {
        return rstd::rc::make_rc<MediaActionsMount>(make_mount(popup, song_rows)).to_const();
    });
}

[[vui::compose]]
void restore_media_focus(PopupState popup, ActionPopup current) {
    cx::on_commit([popup, current](cx::CommittedContext&) -> cx::ComposeResult<empty> {
        if (transition(popup, current, PopupPane::Closed))
            (void)current.origin->focus.request_focus_when_ready();
        return Ok(empty {});
    });
}

[[vui::compose]]
auto media_action_overlays(PopupState popup, const MediaActionsHostArgs& args) -> Vec<cx::Element> {
    const auto current = popup.get();
    if (! current.origin) return {};
    if (current.pane == PopupPane::RestoreFocus) {
        restore_media_focus(popup, current);
        return {};
    }

    const auto& origin   = *current.origin;
    auto        snapshot = args.read(origin.subject);
    if (! snapshot || snapshot->subject != origin.subject) {
        restore_media_focus(popup, current);
        return {};
    }
    auto session = cx::group(cx::Key { origin.session });
    if (current.pane == PopupPane::Playlist)
        return cx::elements(
            { playlist_dialog(
                  { popup, current, args.read, args.dispatch },
                  playlist_choices(snapshot->add_to_playlist, args.playlists, args.source),
                  args.source)
                  .key(cx::Key { "media-actions-playlist"_str }) });
    auto entries = menu_entries(*snapshot, origin, args);
    if (entries.rows.is_empty()) {
        restore_media_focus(popup, current);
        return {};
    }

    cx::OptionalAction<void()> load;
    if (args.source && ! args.playlists && ! args.source->loading && ! args.source->error)
        load = args.source->load;
    auto menu = rstd::rc::make_rc<MediaMenu>(MediaMenu {
        .snapshot = rstd::move(snapshot).unwrap(),
        .entries  = rstd::move(entries),
        .popup    = popup,
        .active   = current,
        .read     = args.read,
        .dispatch = args.dispatch,
        .comments = args.comments,
        .load     = load,
        .related  = args.related.clone(),
    });
    return cx::elements({ media_menu(menu.to_const()).key(cx::Key { "media-actions-menu"_str }) });
}
} // namespace

auto media_actions_host(MediaActionsHostArgs args) -> cx::Element {
    const auto popup    = cx::state(ActionPopup {});
    const auto mount    = remember_media_actions(popup, rstd::move(args.song_rows));
    auto       overlays = media_action_overlays(popup, args);
    return cx::window_popup_host(args.body.compose(cx::Key { "media-actions-body"_str }, mount),
                                 rstd::move(overlays));
}

auto media_comments_button(OpenMediaComments open, MediaKey subject, ref<str> label)
    -> cx::Element {
    const auto focus  = *cx::require(cx::remember_focus_requester().get());
    auto       button = mat::icon_button({
        .label = l10n::playback::comments(),
        .on_click =
            [open, subject, title = String::make(label), focus] {
                (void)focus.request_focus();
                open(subject, title.clone(), focus);
            },
        .content = mat::button_icon_slot(icons::comment()),
    });
    return mat::tooltip_box({
        .anchor = cx::focus_requester(rstd::move(button), focus),
        .content =
            [] {
                return mat::plain_tooltip({ .label = l10n::playback::comments() });
            },
    });
}

auto media_actions_button(MediaActionsMount mount, const MediaKey& subject, ref<str> label,
                          Option<MediaKey> source,
                          MediaMenuPlacement placement) -> cx::Element {
    auto group = cx::group(
        cx::Key { rstd::format("{}:{}", unsigned(subject.kind), subject.id.as_str()).as_str() });
    const auto anchor = cx::node();
    const auto focus  = *cx::require(cx::remember_focus_requester().get());
    auto       button = mat::icon_button({
        .label = l10n::playback::more_actions_for(label),
        .on_click =
            [mount, subject, source = rstd::move(source), anchor, focus, placement] {
                mount.open(subject, copy_key(source), anchor, focus, placement);
            },
        .content = mat::button_icon_slot(icons::more_vert()),
    });
    return mat::tooltip_box({
        .anchor = cx::focus_requester(rstd::move(button).reference(anchor), focus),
        .content =
            [] {
                return mat::plain_tooltip({ .label = l10n::playback::more_actions() });
            },
    });
}
} // namespace qcm::vui_ui
