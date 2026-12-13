module;
#include <rstd/macro.hpp>

export module qcm.vui_ui:pages.library.preferences;
import :pages.library.page_state;
import rstd;
import rstd.json;
import rstd.serde;

using namespace rstd::prelude;
using namespace rstd::literals;
using FsPath = rstd::path::Path;
using rstd::path::PathBuf;
using rstd::rc::make_rc;

namespace qcm::vui_ui
{
struct [[pmacro::derive("serde::derive"), pmacro::helper("serde::derive", ignore_unknown)]]
SavedLibraryRule {
    i32    group;
    u32    field, condition;
    String text;
    i32    number;
};

struct [[pmacro::derive("serde::derive"), pmacro::helper("serde::derive", ignore_unknown)]]
SavedLibraryLink {
    i32  group_a, group_b;
    bool any;
};

struct [[pmacro::derive("serde::derive"), pmacro::helper("serde::derive", ignore_unknown)]]
SavedLibraryPage {
    u32                   order, layout, spacing;
    bool                  ascending;
    Vec<SavedLibraryRule> rules;
    Vec<SavedLibraryLink> links;
};

struct [[pmacro::derive("serde::derive"), pmacro::helper("serde::derive", ignore_unknown)]]
SavedLibraryDisplay {
    u32 layout, spacing;
};

struct [[pmacro::derive("serde::derive"), pmacro::helper("serde::derive", ignore_unknown)]]
SavedLibrary {
    u32                                                                      version, category;
    Vec<SavedLibraryPage>                                                    pages;
    [[pmacro::helper("serde::derive", default)]] Vec<i64>                    disabled_libraries;
    [[pmacro::helper("serde::derive", default)]] Option<SavedLibraryDisplay> artist_display;
};

struct [[pmacro::derive("serde::derive"), pmacro::helper("serde::derive", decode_only)]]
LegacyLibraryRule {
    i32                                                 group;
    String                                              field;
    String                                              condition;
    [[pmacro::helper("serde::derive", default)]] String text;
    [[pmacro::helper("serde::derive", default)]] i32    number;
};

struct [[pmacro::derive("serde::derive"), pmacro::helper("serde::derive", decode_only)]]
LegacyLibraryLink {
    i32  group_a, group_b;
    bool any;
};

struct [[pmacro::derive("serde::derive"), pmacro::helper("serde::derive", decode_only)]]
LegacyLibraryFilter {
    Vec<LegacyLibraryRule> rules;
    Vec<LegacyLibraryLink> links;
};

struct [[pmacro::derive("serde::derive"),
         pmacro::helper("serde::derive", decode_only, ignore_unknown)]] LegacyLibraryPage {
    [[pmacro::helper("serde::derive", default)]] Option<String> sort;
    [[pmacro::helper("serde::derive", default)]] Option<bool>   ascending;
    [[pmacro::helper("serde::derive", default)]] Option<String> layout;
    [[pmacro::helper("serde::derive", default)]] Option<u32>    spacing;
};

struct [[pmacro::derive("serde::derive"),
         pmacro::helper("serde::derive", decode_only, ignore_unknown)]] LegacyLibraryDisplay {
    [[pmacro::helper("serde::derive", default)]] Option<String> layout;
    [[pmacro::helper("serde::derive", default)]] Option<u32>    spacing;
};
} // namespace qcm::vui_ui

export namespace qcm::vui_ui
{
struct LibraryPreference {
    LibraryOrder   order;
    LibraryRules   filter;
    LibraryDisplay display;
};

struct LibraryPreferences {
    LibraryCategory   category { LibraryCategory::Albums };
    LibraryPreference pages[4];
    Vec<i64>          disabled_libraries;
    LibraryDisplay    artist_display { .layout = LibraryLayout::CardGrid };

    LibraryPreferences() {
        for (auto category : library_categories)
            at(category).order = library_default_order(category);
    }

    auto at(LibraryCategory category) -> LibraryPreference& {
        return pages[library_index(category)];
    }
    auto at(LibraryCategory category) const -> const LibraryPreference& {
        return pages[library_index(category)];
    }

    static auto path() -> Option<PathBuf>;
    static auto load(ref<FsPath>) -> Result<LibraryPreferences, String>;
    auto        save(ref<FsPath>) const -> Result<empty, String>;
};
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
template<class T>
struct LegacyChoice {
    T        value;
    ref<str> name;
};

constexpr LegacyChoice<LibraryCategory> legacy_categories[] {
    { LibraryCategory::Albums, "albums"_str },
    { LibraryCategory::Mixes, "mixes"_str },
    { LibraryCategory::AlbumArtists, "album_artists"_str },
    { LibraryCategory::Artists, "artists"_str },
};

constexpr LegacyChoice<LibraryLayout> legacy_layouts[] {
    { LibraryLayout::List, "list"_str },
    { LibraryLayout::Grid, "grid"_str },
    { LibraryLayout::CardGrid, "card_grid"_str },
};

using OrderField      = LibraryOrderField;
using FilterField     = LibraryFilterField;
using FilterCondition = LibraryFilterCondition;

constexpr LegacyChoice<OrderField> legacy_orders[] {
    { OrderField::Title, "title"_str },
    { OrderField::SortTitle, "sort_title"_str },
    { OrderField::Year, "year"_str },
    { OrderField::TrackCount, "track_count"_str },
    { OrderField::DiscCount, "disc_count"_str },
    { OrderField::PublishTime, "publish_time"_str },
    { OrderField::AddedTime, "added_time"_str },
    { OrderField::Name, "name"_str },
    { OrderField::SortName, "sort_name"_str },
    { OrderField::AlbumCount, "album_count"_str },
    { OrderField::MusicCount, "music_count"_str },
    { OrderField::TrackNumber, "track_number"_str },
};

constexpr LegacyChoice<FilterField> legacy_fields[] {
    { FilterField::Title, "title"_str },
    { FilterField::Name, "name"_str },
    { FilterField::TrackCount, "track_count"_str },
    { FilterField::Year, "year"_str },
    { FilterField::Duration, "duration"_str },
    { FilterField::Type, "type"_str },
    { FilterField::DiscCount, "disc_count"_str },
    { FilterField::ArtistName, "artist_name"_str },
    { FilterField::AlbumTitle, "album_title"_str },
};

constexpr LegacyChoice<FilterCondition> legacy_conditions[] {
    { FilterCondition::Any, "any"_str },
    { FilterCondition::Is, "is"_str },
    { FilterCondition::IsNot, "is_not"_str },
    { FilterCondition::Contains, "contains"_str },
    { FilterCondition::ContainsNot, "contains_not"_str },
    { FilterCondition::Equal, "equal"_str },
    { FilterCondition::NotEqual, "not_equal"_str },
    { FilterCondition::Less, "less"_str },
    { FilterCondition::LessEqual, "less_equal"_str },
    { FilterCondition::Greater, "greater"_str },
    { FilterCondition::GreaterEqual, "greater_equal"_str },
};

template<class T, unsigned N>
auto legacy_choice(const LegacyChoice<T> (&choices)[N], ref<str> name) -> Option<T> {
    for (const auto& choice : choices)
        if (choice.name == name) return Some(T(choice.value));
    return None();
}

auto legacy_library_display(LibraryDisplay baseline, const Option<String>& layout,
                            const Option<u32>& spacing) -> Result<LibraryDisplay, String> {
    if (layout) {
        const auto decoded = legacy_choice(legacy_layouts, layout->as_str());
        if (! decoded) return Err("Invalid layout"_Str);
        baseline.layout = *decoded;
    }
    if (spacing) {
        if (*spacing > u32(16)) return Err("Invalid spacing"_Str);
        baseline.spacing = spacing->to_primitive();
    }
    return Ok(baseline);
}

auto legacy_library_page(LibraryCategory category, const rstd::json::Value& value)
    -> Result<LibraryPreference, String> {
    const auto saved =
        rstd_try(rstd::json::decode_value<LegacyLibraryPage>(value), rstd::format("{}", _e));
    auto order = library_default_order(category);
    if (saved.sort) {
        const auto field = legacy_choice(legacy_orders, saved.sort->as_str());
        if (! field || ! library_valid_order(category, *field)) return Err("Invalid sort"_Str);
        order.field = *field;
    }
    if (saved.ascending) order.ascending = *saved.ascending;
    auto display = rstd_try(legacy_library_display({}, saved.layout, saved.spacing));
    return Ok(LibraryPreference { .order = order, .display = display });
}

auto legacy_library_filter(LibraryCategory category, const rstd::json::Value& value)
    -> Result<LibraryRules, String> {
    const auto saved =
        rstd_try(rstd::json::decode_value<LegacyLibraryFilter>(value), rstd::format("{}", _e));
    auto set = make_rc<LibraryRuleSet>();
    for (const auto& rule : saved.rules.as_slice()) {
        const auto field     = legacy_choice(legacy_fields, rule.field.as_str());
        const auto condition = legacy_choice(legacy_conditions, rule.condition.as_str());
        if (! field || ! condition) return Err("Unsupported filter field or condition"_Str);
        set.get()->rules.push({ rule.group,
                                *field,
                                *condition,
                                rule.text.is_empty()
                                    ? rstd::rc::Rc<const String> {}
                                    : make_rc<String>(rule.text.clone()).to_const(),
                                rule.number });
    }
    for (const auto& link : saved.links.as_slice())
        set.get()->links.push({ link.group_a, link.group_b, link.any });
    if (! library_valid_rules(category, *set)) return Err("Unsupported filter expression"_Str);
    if (set->rules.is_empty()) return Ok(LibraryRules {});
    return Ok(set.to_const());
}

auto legacy_artist_display(LibraryDisplay baseline, const rstd::json::Value& value)
    -> Result<LibraryDisplay, String> {
    const auto saved =
        rstd_try(rstd::json::decode_value<LegacyLibraryDisplay>(value), rstd::format("{}", _e));
    return legacy_library_display(baseline, saved.layout, saved.spacing);
}

auto legacy_library_preferences(ref<FsPath> path) -> LibraryPreferences {
    LibraryPreferences preferences;
    const auto         parent = path.parent();
    if (! parent) return preferences;
    const auto snapshot = PathBuf::from(*parent).join("legacy-qt-ui.json"_str);
    auto       input    = rstd::fs::read_to_string(snapshot.as_path());
    if (! input) {
        const auto error = input.unwrap_err();
        if (error.kind() != rstd::io::ErrorKind { rstd::io::ErrorKind::NotFound })
            rstd::io::eprintln("Qcm library: Could not read legacy snapshot: {}", error);
        return preferences;
    }
    auto snapshot_json = rstd::json::from_str(input->as_str());
    if (! snapshot_json) {
        rstd::io::eprintln("Qcm library: Could not decode legacy snapshot: {}",
                           snapshot_json.unwrap_err());
        return preferences;
    }
    const auto version = snapshot_json->get("version"_str);
    if (! version) return preferences;
    const auto schema = (*version)->as_i64();
    if (! schema || *schema != i64(1)) return preferences;

    const auto library = snapshot_json->get("library"_str);
    if (! library) return preferences;
    const auto& saved = **library;
    if (! saved.is_object()) {
        rstd::io::eprintln("Qcm library: Skipping invalid legacy library snapshot");
        return preferences;
    }
    if (const auto value = saved.get("category"_str)) {
        const auto name = (*value)->as_str();
        const auto category =
            name ? legacy_choice(legacy_categories, *name) : Option<LibraryCategory> {};
        if (category)
            preferences.category = *category;
        else
            rstd::io::eprintln("Qcm library: Skipping invalid legacy category");
    }
    for (const auto& [category, name] : legacy_categories) {
        const auto value = saved.get(name);
        if (! value) continue;
        auto page = legacy_library_page(category, **value);
        if (! page) {
            rstd::io::eprintln("Qcm library: Skipping legacy {} page: {}", name, page.unwrap_err());
            continue;
        }
        if (const auto filter = (*value)->get("filter"_str)) {
            auto rules = legacy_library_filter(category, **filter);
            if (rules)
                page->filter = rstd::move(rules).unwrap();
            else
                rstd::io::eprintln(
                    "Qcm library: Skipping legacy {} filter: {}", name, rules.unwrap_err());
        }
        preferences.at(category) = rstd::move(page).unwrap();
    }
    if (const auto value = saved.get("artist_display"_str)) {
        auto display = legacy_artist_display(preferences.artist_display, **value);
        if (display)
            preferences.artist_display = *display;
        else
            rstd::io::eprintln("Qcm library: Skipping legacy artist_display: {}",
                               display.unwrap_err());
    }
    return preferences;
}
} // namespace

auto LibraryPreferences::path() -> Option<PathBuf> {
    auto dirs = rstd::dirs::BaseDirs::detect();
    if (dirs.is_err()) return None();
    const auto config = dirs->config_dir();
    if (! config) return None();
    return Some(PathBuf::from(*config).join("Qcm/Qcm/vui-library.json"_str));
}

auto LibraryPreferences::load(ref<FsPath> path) -> Result<LibraryPreferences, String> {
    auto input = rstd::fs::read_to_string(path);
    if (input.is_err()) {
        auto error = rstd::move(input).unwrap_err();
        if (error.kind() == rstd::io::ErrorKind { rstd::io::ErrorKind::NotFound })
            return Ok(legacy_library_preferences(path));
        return Err(rstd::format("Could not read library preferences: {}", error));
    }
    auto saved = rstd_try(rstd::json::decode_direct<SavedLibrary>(input->as_str()),
                          rstd::format("Could not decode library preferences: {}", _e));
    if (saved.version != u32(1) || saved.pages.len() != usize(4) || saved.category > u32(3))
        return Err("Invalid library preferences"_Str);

    LibraryPreferences preferences;
    preferences.category           = LibraryCategory(saved.category.to_primitive());
    preferences.disabled_libraries = rstd::move(saved.disabled_libraries);
    if (const auto& display = saved.artist_display;
        display && display->layout <= u32(2) && display->spacing <= u32(16))
        preferences.artist_display = { LibraryLayout(display->layout.to_primitive()),
                                       display->spacing.to_primitive() };
    for (auto category : library_categories) {
        auto&       page  = preferences.at(category);
        const auto& from  = saved.pages[usize(library_index(category))];
        const auto  order = LibraryOrderField(from.order.to_primitive());
        if (! library_valid_order(category, order) || from.layout > u32(2) ||
            from.spacing > u32(16))
            return Err("Invalid library display or order"_Str);
        page.order   = { order, from.ascending };
        page.display = { LibraryLayout(from.layout.to_primitive()), from.spacing.to_primitive() };
        auto set     = make_rc<LibraryRuleSet>();
        for (const auto& rule : from.rules.as_slice()) {
            if (rule.field > u32(unsigned(LibraryFilterField::AlbumTitle)) ||
                rule.condition > u32(unsigned(LibraryFilterCondition::Any)))
                return Err("Invalid library filter"_Str);
            set.get()->rules.push({ rule.group,
                                    LibraryFilterField(rule.field.to_primitive()),
                                    LibraryFilterCondition(rule.condition.to_primitive()),
                                    rule.text.is_empty()
                                        ? rstd::rc::Rc<const String> {}
                                        : make_rc<String>(rule.text.clone()).to_const(),
                                    rule.number });
        }
        for (const auto& link : from.links.as_slice())
            set.get()->links.push({ link.group_a, link.group_b, link.any });
        if (! library_valid_rules(category, *set)) return Err("Invalid library filter"_Str);
        if (! set->rules.is_empty()) page.filter = set.to_const();
    }
    return Ok(rstd::move(preferences));
}

auto LibraryPreferences::save(ref<FsPath> path) const -> Result<empty, String> {
    SavedLibrary saved { .version            = u32(1),
                         .category           = u32(library_index(category)),
                         .disabled_libraries = disabled_libraries.clone(),
                         .artist_display     = Some(SavedLibraryDisplay {
                             u32(unsigned(artist_display.layout)), u32(artist_display.spacing) }) };
    for (auto category : library_categories) {
        const auto&      page = at(category);
        SavedLibraryPage to { .order     = u32(unsigned(page.order.field)),
                              .layout    = u32(unsigned(page.display.layout)),
                              .spacing   = u32(page.display.spacing),
                              .ascending = page.order.ascending };
        if (page.filter) {
            for (const auto& rule : page.filter->rules.as_slice())
                to.rules.push({ rule.group,
                                u32(unsigned(rule.field)),
                                u32(unsigned(rule.condition)),
                                String::make(rule.value()),
                                rule.number });
            for (const auto& link : page.filter->links.as_slice())
                to.links.push({ link.group_a, link.group_b, link.any });
        }
        saved.pages.push(rstd::move(to));
    }
    const auto output = rstd_try(rstd::json::encode(saved),
                                 rstd::format("Could not encode library preferences: {}", _e));
    if (auto parent = path.parent())
        rstd_try(rstd::fs::create_dir_all(*parent),
                 rstd::format("Could not create library preferences directory: {}", _e));
    rstd_try(rstd::fs::write_atomic(path, output.as_str().as_bytes()),
             rstd::format("Could not save library preferences: {}", _e));
    return Ok(empty {});
}
} // namespace qcm::vui_ui
