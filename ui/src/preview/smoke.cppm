export module qcm.vui_ui:preview.smoke;
import :l10n.browse;
import :l10n.playback;
import :l10n.settings;
import :preview.connection;
import :pages.library;
import :playback;
import :preview;
import rstd;
import vui.host;

using namespace rstd::prelude;
using namespace rstd::literals;

export namespace qcm::vui_ui
{
class Smoke {
    static constexpr unsigned   localization_steps   = 18;
    static constexpr unsigned   provider_focus_steps = 9;
    static constexpr unsigned   album_scroll_steps   = 3;
    unsigned                    localization_step_ {};
    unsigned                    step_ {};
    Option<rstd::time::Instant> waiting_since_;
    vui::Scalar                 edge_first_y_ {};
    vui::Point                  edge_target_;

    static auto handle_at(const vui::SemanticsSnapshot& snapshot, ref<str> label, vui::Index index)
        -> const vui::SemanticsNode* {
        for (const auto& node : snapshot.nodes()) {
            const auto position = node.properties.collection_position;
            if (position && position->row == index && node.properties.label.as_str() == label)
                return &node;
        }
        return nullptr;
    }

    static auto report(const vui::SemanticsSnapshot& snapshot, ref<str> value) -> bool {
        for (const auto& node : snapshot.nodes())
            if (node.properties.label.as_str() == value || node.properties.value.as_str() == value)
                return true;
        return false;
    }

    static auto has_value(const vui::SemanticsSnapshot& snapshot, ref<str> label, ref<str> value)
        -> bool {
        for (const auto& node : snapshot.nodes())
            if (node.properties.label.as_str() == label && node.properties.value.as_str() == value)
                return true;
        return false;
    }

    static auto dialog_at(const vui::SemanticsSnapshot& snapshot, ref<str> title, vui::Scalar width,
                          vui::Scalar window_width) -> bool {
        for (const auto& node : snapshot.nodes()) {
            if (node.properties.role != vui::SemanticsRole::Dialog ||
                node.properties.label.as_str() != title)
                continue;
            return __builtin_fabs(node.bounds.width - width) < 1 &&
                   __builtin_fabs(node.bounds.x - (window_width - width) / 2) < 1;
        }
        return false;
    }

    static auto pointer(vui::UiSession& session, vui::EventType type, vui::Point position,
                        vui::SequenceId sequence) -> bool {
        return session.input()
            .dispatch({ .type         = type,
                        .pointer      = 1,
                        .position     = position,
                        .button       = vui::PointerButton::Primary,
                        .pointer_kind = vui::PointerKind::Mouse,
                        .device       = 1,
                        .sequence     = sequence })
            .is_ok();
    }

    static auto click(vui::UiSession& session, const vui::SemanticsSnapshot& snapshot,
                      ref<str> label) -> bool {
        for (const auto& node : snapshot.nodes()) {
            if (! node.enabled || node.properties.label.as_str() != label) continue;
            const auto&      rect = node.bounds;
            const vui::Point point { rect.x + rect.width / 2, rect.y + rect.height / 2 };
            return pointer(session, vui::EventType::PointerDown, point, 16) &&
                   pointer(session, vui::EventType::PointerUp, point, 16);
        }
        return false;
    }

    static auto drag_queue(vui::UiSession& session, const vui::SemanticsSnapshot& snapshot,
                           bool cancel) -> bool {
        const auto* source = handle_at(snapshot, "Reorder Northbound in queue"_str, 3);
        const auto* anchor = handle_at(snapshot, "Reorder Distant Radio in queue"_str, 2);
        if (! source || ! anchor) return false;
        const auto&           s = source->bounds;
        const auto&           t = anchor->bounds;
        const vui::Point      start { s.x + s.width / 2, s.y + s.height / 2 };
        const vui::Point      target { t.x + t.width / 2, t.y + t.height / 4 };
        const vui::SequenceId sequence = cancel ? 17 : 18;
        return pointer(session, vui::EventType::PointerDown, start, sequence) &&
               pointer(session, vui::EventType::PointerMove, target, sequence) &&
               pointer(session,
                       cancel ? vui::EventType::PointerCancel : vui::EventType::PointerUp,
                       target,
                       sequence);
    }

    auto drag_at_edge(vui::UiSession& session, const vui::SemanticsSnapshot& snapshot) -> bool {
        const auto* first = handle_at(snapshot, "Reorder First Light in queue"_str, 0);
        if (! first) return false;
        for (const auto& node : snapshot.nodes()) {
            if (node.properties.role != vui::SemanticsRole::ScrollArea) continue;
            const auto& rect = first->bounds;
            edge_first_y_    = rect.y;
            const vui::Point start { rect.x + rect.width / 2, rect.y + rect.height / 2 };
            edge_target_ = { start.x, node.bounds.y + node.bounds.height - 8 };
            return pointer(session, vui::EventType::PointerDown, start, 19) &&
                   pointer(session, vui::EventType::PointerMove, edge_target_, 19);
        }
        return false;
    }

    static auto commands() -> bool {
        auto       player    = preview::playback();
        const auto original  = player.queue.entries;
        const auto active    = (*original.get())[usize()].entry_id;
        const auto duplicate = (*original.get())[usize(2)].entry_id;
        player.move(duplicate, Some(QueueEntryId(active)));
        const auto moved = player.queue.entries;
        if ((*moved.get())[usize()].entry_id != duplicate ||
            player.queue.current_entry_id != Some(active) || player.current.position.seconds != 42)
            return false;
        player.move(active, Some(QueueEntryId { 500 }));
        if (! decltype(player.queue.entries)::ptr_eq(player.queue.entries, moved)) return false;
        player.move(duplicate, None());
        for (usize i; i < original->len(); ++i)
            if ((*player.queue.entries.get())[i].entry_id != (*original.get())[i].entry_id)
                return false;
        return true;
    }

    static auto perform(vui::UiSession& session, const vui::SemanticsSnapshot& snapshot,
                        ref<str> label, vui::SemanticsAction action) -> bool {
        for (const auto& node : snapshot.nodes()) {
            if (! node.enabled || ! node.properties.label.as_str().starts_with(label) ||
                ! (node.properties.actions & vui::semantics_action_mask(action)))
                continue;
            return session.semantics().perform(node.id, action).unwrap_or(false);
        }
        return false;
    }

    static auto has(const vui::SemanticsSnapshot& snapshot, ref<str> label) -> bool {
        for (const auto& node : snapshot.nodes()) {
            if (node.properties.label.as_str() == label) return true;
        }
        return false;
    }

    static auto focused(const vui::SemanticsSnapshot& snapshot, ref<str> name) -> bool {
        for (const auto& node : snapshot.nodes())
            if (node.focused && node.properties.label.as_str().starts_with(name)) return true;
        return false;
    }

    static auto disabled(const vui::SemanticsSnapshot& snapshot, ref<str> name) -> bool {
        for (const auto& node : snapshot.nodes())
            if (node.properties.label.as_str() == name && ! node.enabled) return true;
        return false;
    }

    static auto marked(const vui::SemanticsSnapshot& snapshot, ref<str> name, ref<str> value)
        -> bool {
        for (const auto& node : snapshot.nodes()) {
            if (node.properties.label.as_str() != name) continue;
            if (node.properties.checked == Some(true) || node.properties.selected == Some(true) ||
                node.properties.value.as_str() == value)
                return true;
        }
        return false;
    }

    static auto wheel(vui::UiSession& session, const vui::SemanticsSnapshot& snapshot,
                      ref<str> label) -> bool {
        for (const auto& node : snapshot.nodes()) {
            if (node.properties.label.as_str() != label) continue;
            const auto& box = node.bounds;
            return session.input()
                .dispatch({ .type         = vui::EventType::Wheel,
                            .position     = { box.x + box.width / 2, box.y + box.height / 2 },
                            .scroll_delta = { 0, 135 } })
                .is_ok();
        }
        return false;
    }

    static auto press(vui::UiSession& session, vui::Key key, vui::Modifiers modifiers = {})
        -> bool {
        auto& router = session.input();
        return router
                   .dispatch(
                       { .type = vui::EventType::KeyDown, .key = key, .modifiers = modifiers })
                   .is_ok() &&
               router
                   .dispatch({ .type = vui::EventType::KeyUp, .key = key, .modifiers = modifiers })
                   .is_ok();
    }

    static auto type(vui::UiSession& session, ref<str> text) -> bool {
        auto& input   = session.input();
        auto  request = input.text_input_request();
        auto  value   = vui::TextInput::create(text);
        return request && value.is_ok() &&
               input
                   .dispatch({ .type         = vui::EventType::TextInput,
                               .text         = value.unwrap(),
                               .text_session = request->session })
                   .is_ok();
    }

    static auto scroll_to(vui::UiSession& session, const vui::SemanticsSnapshot& snapshot,
                          vui::Index row) -> bool {
        constexpr auto action = vui::SemanticsAction::ScrollToPosition;
        for (const auto& node : snapshot.nodes()) {
            if ((node.properties.actions & vui::semantics_action_mask(action)) &&
                (! node.properties.collection || ! node.properties.collection->horizontal))
                return session.semantics()
                    .perform(node.id, action, Some(vui::SemanticsPosition { row, 0 }))
                    .unwrap_or(false);
        }
        return false;
    }

public:
    auto complete() const -> bool {
        return step_ == provider_focus_steps + album_scroll_steps + 248;
    }
    auto current() const -> unsigned { return step_; }

    auto inspect(vui::host::Application& app, const vui::UiFrame& frame,
                 vui::state::Cell<AlbumLibraryFooter>& append, preview::Connection& connection)
        -> Result<empty, vui::UiError> {
        auto&      session  = app.session();
        auto       snapshot = session.semantics().snapshot();
        const auto width    = frame.surface().logical_size.width;
        const auto activate = [&](ref<str> label) {
            return perform(session, snapshot, label, vui::SemanticsAction::Activate);
        };
        const auto escape = [&] {
            return press(session, vui::Key::Escape);
        };
        const bool localizing              = localization_step_ < localization_steps;
        const bool checking_provider_focus = ! localizing && step_ < provider_focus_steps;
        const auto check                   = [&]() -> bool {
            if (localizing) {
                constexpr auto settings = "\u8BBE\u7F6E"_str;
                constexpr auto language = "\u8BED\u8A00"_str;
                constexpr auto chinese  = "\u7B80\u4F53\u4E2D\u6587"_str;
                constexpr auto system   = "\u8DDF\u968F\u7CFB\u7EDF"_str;
                constexpr auto back     = "\u4ECE\u8BBE\u7F6E\u8FD4\u56DE"_str;
                constexpr auto audio    = "\u97F3\u9891"_str;
                constexpr auto fade =
                    "\u64AD\u653E\u6216\u6682\u505C\u65F6\u6DE1\u5165\u6DE1\u51FA\uFF1A500 \u6BEB\u79D2"_str;
                switch (localization_step_) {
                case 0: return activate("Settings"_str);
                case 1: return activate("Language"_str);
                case 2: return marked(snapshot, "System"_str, "selected"_str) && activate(chinese);
                case 3:
                    return has(snapshot, language) && has(snapshot, system) &&
                           marked(snapshot, chinese, "selected"_str) && activate(back);
                case 4: return has(snapshot, settings) && activate(audio);
                case 5: return has(snapshot, fade) && activate(back);
                case 6: return activate(language);
                case 7: return activate("English"_str);
                case 8: return marked(snapshot, "English"_str, "selected"_str) && activate(chinese);
                case 9: return marked(snapshot, chinese, "selected"_str) && activate(back);
                case 10: return escape();
                case 11: return has(snapshot, "\u4E3B\u9875"_str) && activate("Night Bus"_str);
                case 12:
                    return has(snapshot, "6 \u9996\u66F2\u76EE"_str) &&
                           activate("\u8FD4\u56DE"_str);
                case 13: return activate(settings);
                case 14: return activate(language);
                case 15: return activate(system);
                case 16:
                    return marked(snapshot, "System"_str, "selected"_str) &&
                           activate("Back from settings"_str);
                case 17: return escape();
                default: return false;
                }
            }
            if (checking_provider_focus) {
                constexpr auto opener = "Provider sync"_str;
                constexpr auto back   = "Back from provider sync"_str;
                const auto     show   = [&] {
                    return perform(session, snapshot, opener, vui::SemanticsAction::Focus) &&
                           click(session, snapshot, opener);
                };
                const auto restored = [&] {
                    return ! has(snapshot, back) && focused(snapshot, opener);
                };
                const auto opened = [&](vui::Scalar pane_width) {
                    return dialog_at(snapshot, "Provider"_str, pane_width, width) &&
                           ! session.input().focused();
                };
                switch (step_) {
                case 0: return width > 680 && show();
                case 1: return opened(400) && escape();
                case 2: return restored() && app.resize(360, 420).is_ok();
                case 3: return width < 400 && show();
                case 4: return opened(width) && escape();
                case 5: return restored() && click(session, snapshot, opener);
                case 6: return opened(width) && press(session, vui::Key::Tab);
                case 7: return focused(snapshot, back) && escape();
                case 8: return restored() && app.resize(1100, 740).is_ok();
                default: return false;
                }
            }
            const auto has_disc = [&](i64 disc) {
                return has(snapshot, l10n::browse::messages("en"_str).disc_number(disc).as_str());
            };
            const auto open_home_album = [&] {
                if (activate("Night Bus"_str)) return true;
                (void)scroll_to(session, snapshot, 1);
                return false;
            };
            const auto           flow_step         = step_ - provider_focus_steps;
            constexpr vui::Index first_disc_header = 2, second_disc_header = 6;
            constexpr auto       second_lyric = "The windows carry a quiet light"_str;
            const auto           add_to_mix   = l10n::playback::messages("en"_str).add_to_mix();
            const auto           mix_picker_closed = [&] {
                return ! has(snapshot, add_to_mix.as_str()) &&
                       focused(snapshot, "More actions for Northbound"_str);
            };
            switch (flow_step) {
            case 0:
                return commands() && width > 680 && has(snapshot, "Play"_str) &&
                       activate("Night Bus"_str);
            case 1:
                return has(snapshot, "6 tracks"_str) && has_disc(1_i64) &&
                       focused(snapshot, "Back"_str) &&
                       scroll_to(session, snapshot, second_disc_header);
            case 2: return has_disc(2_i64) && scroll_to(session, snapshot, 0);
            case 3: return has_disc(1_i64) && app.resize(540, 680).is_ok();
            case 4:
                return width < 680 && has_disc(1_i64) &&
                       scroll_to(session, snapshot, first_disc_header);
            case 5: return has_disc(1_i64) && activate("Northbound"_str);
            default: break;
            }
            switch (flow_step - album_scroll_steps) {
            case 3: return activate("Open now playing"_str);
            case 4:
                return has(snapshot, "Northbound"_str) &&
                       perform(session, snapshot, "Queue"_str, vui::SemanticsAction::Focus) &&
                       activate("Queue"_str);
            case 5:
                return dialog_at(snapshot, "Night Bus"_str, width, width) &&
                       activate("Remove First Light from queue"_str);
            case 6:
                return ! has(snapshot, "Remove First Light from queue"_str) &&
                       activate("Distant Radio"_str);
            case 7:
                for (const auto& node : snapshot.nodes()) {
                    if (node.properties.label.as_str() == "Distant Radio"_str &&
                        node.properties.value.as_str() == "Current track"_str)
                        return escape();
                }
                return false;
            case 8:
                return ! has(snapshot, "Back from queue"_str) && has(snapshot, "Now playing"_str) &&
                       focused(snapshot, "Queue"_str) && escape();
            case 9:
                return has_disc(1_i64) && focused(snapshot, "Open now playing"_str) &&
                       activate("Back"_str);
            case 10:
                return has(snapshot, "Library"_str) && focused(snapshot, "Night Bus"_str) &&
                       activate("List"_str);
            case 11: return has(snapshot, "Night Bus"_str) && scroll_to(session, snapshot, 135);
            case 12: return has(snapshot, "Night Sessions 136"_str) && activate("Grid"_str);
            case 13:
                return has(snapshot, "Night Sessions 136 Glass Signal"_str) &&
                       app.resize(1100, 740).is_ok();
            case 14:
                return width > 680 && has(snapshot, "Night Sessions 136 Glass Signal"_str) &&
                       activate("Search"_str);
            case 15:
                return perform(session, snapshot, "Search albums"_str, vui::SemanticsAction::Focus);
            case 16: return type(session, "zzzz"_str);
            case 17: return ! has(snapshot, "No results"_str) && press(session, vui::Key::Enter);
            case 18:
                return has(snapshot, "No results"_str) &&
                       press(session, vui::Key::A, { .control = true }) &&
                       type(session, "HANA VALE"_str);
            case 19:
                return has(snapshot, "No results"_str) && ! has(snapshot, "Coastline Static"_str) &&
                       press(session, vui::Key::Enter);
            case 20:
                return ! has(snapshot, "No results"_str) && ! has(snapshot, "Night Bus"_str) &&
                       perform(session,
                               snapshot,
                               "Coastline Static"_str,
                               vui::SemanticsAction::Focus) &&
                       press(session, vui::Key::Enter);
            case 21: return has(snapshot, "Coastline Static"_str) && has_disc(1_i64) && escape();
            case 22:
                return has(snapshot, "Search albums"_str) &&
                       has(snapshot, "Coastline Static"_str) && ! has_disc(1_i64) &&
                       focused(snapshot, "Coastline Static"_str) &&
                       perform(session, snapshot, "Search albums"_str, vui::SemanticsAction::Focus);
            case 23:
                return focused(snapshot, "Search albums"_str) &&
                       press(session, vui::Key::A, { .control = true }) &&
                       type(session, "night sessions"_str);
            case 24:
                return has(snapshot, "Coastline Static"_str) && press(session, vui::Key::Enter);
            case 25:
                return has(snapshot, "Night Sessions 5"_str) && scroll_to(session, snapshot, 100);
            case 26:
                return has(snapshot, "Night Sessions 105"_str) &&
                       activate("Night Sessions 105"_str);
            case 27: return has(snapshot, "Night Sessions 105"_str) && has_disc(1_i64) && escape();
            case 28:
                return has(snapshot, "Search albums"_str) &&
                       focused(snapshot, "Night Sessions 105"_str) &&
                       perform(session, snapshot, "Search albums"_str, vui::SemanticsAction::Focus);
            case 29:
                return focused(snapshot, "Search albums"_str) &&
                       press(session, vui::Key::A, { .control = true }) &&
                       type(session, "Northbound"_str);
            case 30: return has(snapshot, "Night Sessions 105"_str) && activate("Songs"_str);
            case 31: return has(snapshot, "Search songs"_str) && activate("Northbound"_str);
            case 32: return has(snapshot, "Pause"_str) && activate("Open now playing"_str);
            case 33:
                return has(snapshot, "Now playing"_str) && has(snapshot, "Northbound"_str) &&
                       escape();
            case 34:
                return focused(snapshot, "Open now playing"_str) &&
                       perform(session, snapshot, "Search songs"_str, vui::SemanticsAction::Focus);
            case 35:
                return focused(snapshot, "Search songs"_str) &&
                       press(session, vui::Key::A, { .control = true }) &&
                       type(session, "Glass Signal"_str);
            case 36: return activate("Artists"_str);
            case 37: return has(snapshot, "Search artists"_str) && activate("Glass Signal"_str);
            case 38: return focused(snapshot, "Back"_str) && activate("Night Bus"_str);
            case 39: return has_disc(1_i64) && escape();
            case 40: return focused(snapshot, "Night Bus"_str) && escape();
            case 41: return focused(snapshot, "Glass Signal"_str) && activate("Home"_str);
            case 42: return has(snapshot, "Late Night Drive"_str) && app.resize(480, 720).is_ok();
            case 43: return width < 680 && activate("Late Night Drive"_str);
            case 44: return focused(snapshot, "Back"_str) && activate("Distant Radio"_str);
            case 45: return has(snapshot, "Pause"_str) && activate("Open now playing"_str);
            case 46: return has(snapshot, "Distant Radio"_str) && escape();
            case 47: return activate("Back"_str);
            case 48:
                return focused(snapshot, "Late Night Drive"_str) &&
                       ! has(snapshot, "Play Late Night Drive"_str) &&
                       activate("Late Night Drive"_str);
            case 49: return activate("First Light"_str);
            case 50: return has(snapshot, "Pause"_str) && activate("Back"_str);
            case 51: return open_home_album();
            case 52: return has_disc(1_i64) && escape();
            case 53: return focused(snapshot, "Night Bus"_str) && activate("Library"_str);
            case 54: return activate("Playlists"_str);
            case 55: return has(snapshot, "Quiet Hours"_str) && activate("Album Artists"_str);
            case 56: return has(snapshot, "Glass Signal"_str) && activate("Artists"_str);
            case 57: return has(snapshot, "Glass Signal"_str) && activate("Albums"_str);
            case 58: return has(snapshot, "Night Sessions 136 Glass Signal"_str);
            case 59: return activate("Open now playing"_str);
            case 60: return activate("Lyrics"_str);
            case 61:
                return ! has(snapshot, "Queue"_str) && ! has(snapshot, "Pause"_str) &&
                       activate(second_lyric);
            case 62:
                return marked(snapshot, second_lyric, "Current lyric"_str) &&
                       wheel(session, snapshot, second_lyric);
            case 63:
                for (const auto& lyric : snapshot.nodes()) {
                    if (lyric.properties.label.as_str() != second_lyric) continue;
                    for (const auto& area : snapshot.nodes())
                        if (area.properties.role == vui::SemanticsRole::ScrollArea &&
                            area.bounds.x <= lyric.bounds.x &&
                            area.bounds.x + area.bounds.width >=
                                lyric.bounds.x + lyric.bounds.width &&
                            __builtin_fabs(lyric.bounds.y + lyric.bounds.height / 2 -
                                           area.bounds.y - area.bounds.height / 2) < 1)
                            return true;
                }
                return false;
            case 64: return escape();
            case 65: return has(snapshot, "Now playing"_str) && app.resize(1100, 740).is_ok();
            case 66:
                return width > 1000 && has(snapshot, second_lyric) && has(snapshot, "Pause"_str) &&
                       has(snapshot, "Queue"_str) && ! has(snapshot, "Lyrics"_str) && escape();
            case 67: return activate("Sort library"_str);
            case 68: return activate("Name"_str);
            case 69:
                return has(snapshot, "Among the Cedars North Semaphore"_str) &&
                       activate("Sort library"_str);
            case 70: return activate("Descending"_str);
            case 71:
                return has(snapshot, "Quiet Machinery Paloma Falls"_str) &&
                       activate("Filter library"_str);
            case 72:
                return perform(session, snapshot, "Filter text"_str, vui::SemanticsAction::Focus);
            case 73: return type(session, "Coastline"_str);
            case 74: return activate("Cancel"_str);
            case 75:
                return has(snapshot, "Quiet Machinery Paloma Falls"_str) &&
                       activate("Filter library"_str);
            case 76:
                return perform(session, snapshot, "Filter text"_str, vui::SemanticsAction::Focus);
            case 77: return type(session, "Coastline"_str);
            case 78: return activate("Apply"_str);
            case 79:
                return has(snapshot, "Coastline Static Hana Vale"_str) &&
                       ! has(snapshot, "Quiet Machinery Paloma Falls"_str) &&
                       activate("Playlists"_str);
            case 80: return has(snapshot, "Late Night Drive"_str) && activate("Albums"_str);
            case 81:
                return has(snapshot, "Coastline Static Hana Vale"_str) &&
                       activate("Filter library"_str);
            case 82: return activate("Clear"_str);
            case 83: return ! has(snapshot, "Filter text"_str);
            case 84:
                return has(snapshot, "Quiet Machinery Paloma Falls"_str) && activate("List"_str);
            case 85:
                return has(snapshot, "Quiet Machinery"_str) && scroll_to(session, snapshot, 1201);
            case 86:
                if (has(snapshot, "All albums loaded"_str))
                    return append.set(AlbumLibraryFooter::Loading).is_ok();
                (void)wheel(session, snapshot, "Among the Cedars"_str);
                return false;
            case 87:
                return has(snapshot, "Loading albums"_str) &&
                       append.set(AlbumLibraryFooter::Error).is_ok();
            case 88:
                return has(snapshot, "Couldn't load albums"_str) &&
                       activate("Retry loading albums"_str);
            case 89:
                return has(snapshot, "Loading albums"_str) &&
                       append.set(AlbumLibraryFooter::End).is_ok();
            case 90: return has(snapshot, "All albums loaded"_str) && activate("Home"_str);
            case 91: return scroll_to(session, snapshot, 3);
            case 92: return has(snapshot, "Radio"_str) && activate("Queue"_str);
            case 93: return activate("Clear queue"_str);
            case 94: return has(snapshot, "Queue is empty"_str) && escape();
            case 95:
                return disabled(snapshot, "Similar Radio"_str) && activate("Personal Radio"_str);
            case 96:
                return marked(snapshot, "Personal Radio"_str, "Active"_str) &&
                       activate("Queue"_str);
            case 97:
                return has(snapshot, "Personal radio"_str) &&
                       disabled(snapshot, "Clear queue"_str) &&
                       disabled(snapshot, "Remove First Light from queue"_str) &&
                       ! has(snapshot, "Reorder First Light in queue"_str) &&
                       activate("Distant Radio"_str);
            case 98:
                return has(snapshot, "No more radio tracks"_str) && activate("Restart radio"_str);
            case 99:
                return ! has(snapshot, "No more radio tracks"_str) &&
                       marked(snapshot, "First Light"_str, "Current track"_str) && escape();
            case 100: return activate("Similar Radio"_str);
            case 101:
                return marked(snapshot, "Similar Radio"_str, "Active"_str) && activate("Queue"_str);
            case 102:
                return has(snapshot, "Similar radio"_str) &&
                       marked(snapshot, "Northbound"_str, "Current track"_str) &&
                       activate("Restart radio"_str);
            case 103: return marked(snapshot, "Northbound"_str, "Current track"_str) && escape();
            case 104: return has(snapshot, "Radio"_str) && scroll_to(session, snapshot, 0);
            case 105: return activate("Late Night Drive"_str);
            case 106: return activate("First Light"_str);
            case 107: return activate("Back"_str);
            case 108: return activate("Queue"_str);
            case 109:
                return has(snapshot, "Clear queue"_str) && ! has(snapshot, "Restart radio"_str) &&
                       has(snapshot, "Remove First Light from queue"_str) &&
                       activate("Distant Radio"_str);
            case 110: return marked(snapshot, "Distant Radio"_str, "Current track"_str) && escape();
            case 111: return activate("Open now playing"_str);
            case 112: return has(snapshot, "No lyrics available"_str);
            case 113: return escape();
            case 114: return open_home_album();
            case 115: return click(session, snapshot, "More actions for Night Bus"_str);
            case 116:
                return ! has(snapshot, "Play next"_str) && has(snapshot, add_to_mix.as_str()) &&
                       has(snapshot, "Comments"_str) && activate("Add to favorites"_str);
            case 117:
                return report(snapshot, "Saving..."_str) ||
                       has_value(snapshot, "Remove from favorites"_str, "Added to favorites"_str);
            case 118:
                return has_value(snapshot, "Remove from favorites"_str, "Added to favorites"_str) &&
                       escape();
            case 119:
                return focused(snapshot, "More actions for Night Bus"_str) &&
                       perform(session,
                               snapshot,
                               "More actions for Northbound"_str,
                               vui::SemanticsAction::Focus) &&
                       press(session, vui::Key::Enter);
            case 120:
                return has(snapshot, "Play next"_str) && has(snapshot, "Comments"_str) &&
                       ! has(snapshot, "Remove from favorites"_str) &&
                       activate(add_to_mix.as_str());
            case 121: return activate("Cancel"_str);
            case 122:
                return focused(snapshot, "More actions for Northbound"_str) &&
                       activate("More actions for Northbound"_str);
            case 123: return activate(add_to_mix.as_str());
            case 124: return activate("Quiet Hours"_str);
            case 125:
                return report(snapshot, l10n::browse::messages("en"_str).updating_mix().as_str()) ||
                       mix_picker_closed();
            case 126: return mix_picker_closed();
            case 127: return activate("More actions for Northbound"_str);
            case 128: return activate(add_to_mix.as_str());
            case 129: return activate("Quiet Hours"_str);
            case 130:
                return report(snapshot,
                              l10n::playback::messages("en"_str).already_in_playlist().as_str()) &&
                       activate(l10n::playback::messages("en"_str).cancel().as_str());
            case 131: return mix_picker_closed() && activate("More actions for Northbound"_str);
            case 132: return activate("Play next"_str);
            case 133: return ! has(snapshot, "Play next"_str) && activate("Queue"_str);
            case 134:
                return dialog_at(snapshot, "Late Night Drive"_str, 400, width) &&
                       drag_queue(session, snapshot, true);
            case 135: return scroll_to(session, snapshot, 0);
            case 136: return drag_queue(session, snapshot, false);
            case 137:
                return handle_at(snapshot, "Reorder Northbound in queue"_str, 1) &&
                       handle_at(snapshot, "Reorder Northbound in queue"_str, 2) &&
                       handle_at(snapshot, "Reorder Distant Radio in queue"_str, 3) &&
                       marked(snapshot, "Distant Radio"_str, "Current track"_str);
            case 138:
                if (const auto* moved = handle_at(snapshot, "Reorder Northbound in queue"_str, 2))
                    return session.semantics()
                               .perform(moved->id, vui::SemanticsAction::Focus)
                               .unwrap_or(false) &&
                           press(session, vui::Key::Down);
                return false;
            case 139:
                return handle_at(snapshot, "Reorder First Light in queue"_str, 0) &&
                       handle_at(snapshot, "Reorder Northbound in queue"_str, 1) &&
                       handle_at(snapshot, "Reorder Northbound in queue"_str, 3) &&
                       handle_at(snapshot, "Reorder Distant Radio in queue"_str, 2) &&
                       marked(snapshot, "Distant Radio"_str, "Current track"_str) &&
                       drag_at_edge(session, snapshot);
            case 140: {
                const auto* first = handle_at(snapshot, "Reorder First Light in queue"_str, 0);
                return (! first || first->bounds.y < edge_first_y_ - 16) &&
                       pointer(session, vui::EventType::PointerCancel, edge_target_, 19);
            }
            case 141: return scroll_to(session, snapshot, 0);
            case 142:
                return handle_at(snapshot, "Reorder First Light in queue"_str, 0) &&
                       handle_at(snapshot, "Reorder Northbound in queue"_str, 3) &&
                       marked(snapshot, "Distant Radio"_str, "Current track"_str) && escape();
            case 143: return activate("Back"_str);
            case 144: return activate("Library"_str);
            case 145: return activate("Playlists"_str);
            case 146: return activate("Quiet Hours"_str);
            case 147: return has(snapshot, "7 tracks"_str) && escape();
            case 148: return activate("Albums"_str);
            case 149: return scroll_to(session, snapshot, 0);
            case 150: return activate("Quiet Machinery"_str);
            case 151: return activate("More actions for Quiet Machinery"_str);
            case 152:
                return has(snapshot, "Add to favorites"_str) &&
                       has(snapshot, add_to_mix.as_str()) &&
                       ! has(snapshot, "Remove from favorites"_str) && escape();
            case 153: return ! has(snapshot, "Add to favorites"_str);
            case 154: return activate("More actions for Quiet Machinery"_str);
            case 155: return activate("Comments"_str);
            case 156:
                return dialog_at(snapshot, "Comments"_str, 600, width) &&
                       has(snapshot, "Loading comments"_str);
            case 157:
                return has(snapshot, "No comments yet"_str) && activate("Back from comments"_str);
            case 158:
                return focused(snapshot, "More actions for Quiet Machinery"_str) &&
                       activate("Open now playing"_str);
            case 159: return activate("Comments"_str);
            case 160: return has(snapshot, "Loading comments"_str);
            case 161: return has(snapshot, "Couldn't load comments"_str) && activate("Retry"_str);
            case 162: return has(snapshot, "Loading comments"_str);
            case 163: return has(snapshot, "I keep coming back to this one."_str) && escape();
            case 164: return focused(snapshot, "Comments"_str) && escape();
            case 165: return activate("Provider sync"_str);
            case 166:
                return dialog_at(snapshot, "Provider"_str, 400, width) &&
                       has(snapshot, "Preview Library"_str) && activate("Sync"_str);
            case 167: return has(snapshot, "Syncing..."_str);
            case 168: return has(snapshot, "Sync complete"_str) && escape();
            case 169:
                return ! has(snapshot, "Back from provider sync"_str) && activate("Settings"_str);
            case 170:
                return dialog_at(snapshot, "Settings"_str, 420, width) &&
                       activate("Provider Manage"_str);
            case 171: return activate("Add provider"_str);
            case 172: return activate("Preview Music Provider"_str);
            case 173: return has(snapshot, "Not logged in"_str) && activate("Add"_str);
            case 174:
                return report(snapshot, "Enter a provider name."_str) &&
                       perform(session, snapshot, "Provider Name"_str, vui::SemanticsAction::Focus);
            case 175: return type(session, "Local test library"_str);
            case 176:
                return perform(session, snapshot, "Server URL"_str, vui::SemanticsAction::Focus);
            case 177: return type(session, "https://preview.example.invalid"_str);
            case 178: return activate("Connect"_str);
            case 179:
                return has(snapshot, "Connection failed (preview)"_str) && activate("Add"_str);
            case 180: return activate("Local test library"_str);
            case 181:
                return perform(session, snapshot, "Provider Name"_str, vui::SemanticsAction::Focus);
            case 182:
                return press(session, vui::Key::A, { .control = true }) &&
                       type(session, "Discard this"_str);
            case 183: return activate("Back from settings"_str);
            case 184:
                return has(snapshot, "Local test library"_str) &&
                       ! has(snapshot, "Discard this"_str) && escape();
            case 185: return has(snapshot, "Provider Manage"_str) && escape();
            case 186:
                return ! has(snapshot, "Back from settings"_str) && activate("Provider sync"_str);
            case 187: return has(snapshot, "Local test library"_str) && escape();
            case 188: return ! has(snapshot, "Back from provider sync"_str);
            case 189: return has(snapshot, "Quiet Machinery"_str) && connection.disconnect();
            case 190:
                return has(snapshot, "Could not connect to Qcm"_str) &&
                       ! has(snapshot, "Open now playing"_str) && activate("Settings"_str);
            case 191:
                return dialog_at(snapshot, "Settings"_str, 420, width) &&
                       activate("Provider Manage"_str);
            case 192: return has(snapshot, "Local test library"_str) && escape();
            case 193: return has(snapshot, "Provider Manage"_str) && escape();
            case 194:
                return ! has(snapshot, "Back from settings"_str) &&
                       activate("Retry connection"_str);
            case 195:
                return has(snapshot, "Connecting"_str) && ! has(snapshot, "Retry connection"_str) &&
                       ! has(snapshot, "Open now playing"_str);
            case 196:
                return has(snapshot, "Quiet Machinery"_str) && has_disc(1_i64) &&
                       ! has(snapshot, "Connecting"_str);
            case 197: return activate("Settings"_str);
            case 198: return activate("Theme"_str);
            case 199: return has(snapshot, "Theme mode"_str) && activate("Dark"_str);
            case 200:
                return marked(snapshot, "Dark"_str, "selected"_str) &&
                       activate("Back from settings"_str);
            case 201: return activate("Audio"_str);
            case 202:
                return has(snapshot, "Fade When Play/Pause: 500 ms"_str) &&
                       perform(session,
                               snapshot,
                               "Fade When Play/Pause"_str,
                               vui::SemanticsAction::Increment);
            case 203:
                return has(snapshot, "Fade When Play/Pause: 520 ms"_str) &&
                       activate("Streaming quality"_str);
            case 204: return activate("Lossless"_str);
            case 205:
                return has_value(snapshot, "Streaming quality"_str, "Lossless"_str) &&
                       activate("Back from settings"_str);
            case 206: return activate("Queue"_str);
            case 207: return activate("Random Playback Mode"_str);
            case 208:
                return marked(snapshot, "Random Playback Mode"_str, "selected"_str) &&
                       activate("Back from settings"_str);
            case 209: return activate("Performance"_str);
            case 210:
                return has(snapshot, "Decode cache: 32 MiB"_str) &&
                       has(snapshot, "GPU cache: 32 MiB"_str) &&
                       perform(session,
                               snapshot,
                               "Decode cache"_str,
                               vui::SemanticsAction::Increment) &&
                       perform(session, snapshot, "GPU cache"_str, vui::SemanticsAction::Increment);
            case 211:
                return has(snapshot, "Decode cache: 64 MiB"_str) &&
                       has(snapshot, "GPU cache: 64 MiB"_str) && activate("Back from settings"_str);
            case 212: return activate("Storage"_str);
            case 213: {
                const auto messages    = l10n::settings::messages("en"_str);
                const auto unavailable = messages.storage_unavailable();
                const auto clear       = messages.storage_clear();
                unsigned   clear_buttons {};
                for (const auto& node : snapshot.nodes()) {
                    const auto label = node.properties.label.as_str();
                    if (label != clear.as_str()) continue;
                    if (node.enabled) return false;
                    ++clear_buttons;
                }
                return clear_buttons == 2 && has(snapshot, unavailable.as_str()) &&
                       has_value(snapshot,
                                 messages.storage_media_cache().as_str(),
                                 unavailable.as_str()) &&
                       has_value(snapshot,
                                 messages.storage_image_cache().as_str(),
                                 unavailable.as_str()) &&
                       has_value(
                           snapshot, messages.storage_database().as_str(), unavailable.as_str()) &&
                       disabled(snapshot, messages.storage_media_limit().as_str()) &&
                       disabled(snapshot, messages.storage_image_limit().as_str()) &&
                       activate("Back from settings"_str);
            }
            case 214: return activate("Network"_str);
            case 215:
                return has(snapshot, "No proxies. Use Add to create one."_str) &&
                       activate("Add proxy"_str);
            case 216: return perform(session, snapshot, "Name"_str, vui::SemanticsAction::Focus);
            case 217: return type(session, "Local Proxy"_str);
            case 218:
                return perform(session, snapshot, "Proxy URL"_str, vui::SemanticsAction::Focus);
            case 219: return type(session, "ftp://example.invalid:21"_str);
            case 220: return activate("Save"_str);
            case 221:
                return report(
                           snapshot,
                           "Use an http, https, socks5 or socks5h proxy address with a valid host and port"_str) &&
                       perform(session, snapshot, "Proxy URL"_str, vui::SemanticsAction::Focus) &&
                       press(session, vui::Key::A, { .control = true });
            case 222: return type(session, "http://127.0.0.1:7890"_str);
            case 223:
                if (activate("Local test library"_str)) return true;
                (void)wheel(session,
                            snapshot,
                            l10n::settings::messages("en"_str).proxy_providers().as_str());
                return false;
            case 224:
                return marked(snapshot, "Local test library"_str, "selected"_str) &&
                       activate("Save"_str);
            case 225: return activate("Local Proxy"_str);
            case 226: return perform(session, snapshot, "Name"_str, vui::SemanticsAction::Focus);
            case 227:
                return press(session, vui::Key::A, { .control = true }) &&
                       type(session, "Discard proxy"_str);
            case 228: return activate("Back from settings"_str);
            case 229:
                return has(snapshot, "Local Proxy"_str) && ! has(snapshot, "Discard proxy"_str);
            case 230: return activate("Back from settings"_str);
            case 231: return activate("Audio"_str);
            case 232:
                return has(snapshot, "Fade When Play/Pause: 520 ms"_str) &&
                       has_value(snapshot, "Streaming quality"_str, "Lossless"_str) &&
                       activate("Back from settings"_str);
            case 233: return activate("Back from settings"_str);
            case 234:
                return has(snapshot, "Light theme"_str) &&
                       activate("Playback mode: Sequential"_str);
            case 235:
                return has(snapshot, "Playback mode: Repeat track"_str) &&
                       activate("Random playback"_str);
            case 236:
                return marked(snapshot, "Random playback"_str, "checked"_str) &&
                       activate("Playback mode: Repeat track"_str);
            case 237:
                return marked(snapshot, "Random playback"_str, "checked"_str) &&
                       has(snapshot, "Playback mode: Repeat queue"_str) &&
                       activate("Random playback"_str);
            case 238:
                return has(snapshot, "Random playback"_str) &&
                       ! marked(snapshot, "Random playback"_str, "checked"_str) &&
                       activate("Playback mode: Repeat queue"_str);
            case 239:
                return has(snapshot, "Playback mode: Sequential"_str) && has(snapshot, "Queue"_str);
            case 240: return escape();
            case 241: return ! has_disc(1_i64) && app.resize(360, 420).is_ok();
            case 242: return width < 400 && activate("Settings"_str);
            case 243:
                return dialog_at(snapshot, "Settings"_str, width, width) && activate("Audio"_str);
            case 244: return activate("Streaming quality"_str);
            case 245:
                return marked(snapshot, "Lossless"_str, "selected"_str) && activate("Standard"_str);
            case 246:
                return has_value(snapshot, "Streaming quality"_str, "Standard"_str) && escape();
            case 247:
                return has(snapshot, "Provider Manage"_str) && ! has(snapshot, "Lossless"_str);
            default: return true;
            }
        };
        if (! check()) {
            if (! waiting_since_) waiting_since_ = Some(rstd::time::Instant::now());
            if (waiting_since_->elapsed() < rstd::time::Duration::from_secs(rstd::u64(2))) {
                app.request_redraw();
                return Ok(empty {});
            }
            rstd::io::eprintln("Qcm Vui smoke failed: check={} stage={} width={}",
                               localizing                ? "localization"
                               : checking_provider_focus ? "provider-focus"
                                                         : "flows",
                               localizing                ? localization_step_
                               : checking_provider_focus ? step_
                                                         : step_ - provider_focus_steps,
                               width);
            for (const auto& node : snapshot.nodes()) {
                if (! node.properties.label.is_empty())
                    rstd::io::eprintln("  {} [{}] focused={} row={} y={}",
                                       node.properties.label.as_str(),
                                       node.properties.actions,
                                       node.focused,
                                       node.properties.collection_position
                                           ? int(node.properties.collection_position->row)
                                           : -1,
                                       node.bounds.y);
            }
            return Err(vui::UiError::InvalidValue);
        }
        waiting_since_ = None();
        if (localizing) {
            if (++localization_step_ == localization_steps)
                rstd::io::println("Qcm Vui ARB language switch verified");
        } else {
            if (++step_ == provider_focus_steps)
                rstd::io::println(
                    "Qcm Vui Provider popup keyboard focus verified at wide and narrow sizes");
        }
        if (complete())
            app.request_close();
        else
            app.request_redraw();
        return Ok(empty {});
    }
};
} // namespace qcm::vui_ui
