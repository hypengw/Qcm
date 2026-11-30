export module qcm.vui_ui:pages.library.page_state;
import :memory;
import :media.browse;
import :pages.library;
import rstd;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::rc::Rc;

export namespace qcm::vui_ui
{
enum class LibraryCategory
{
    Albums,
    Mixes,
    AlbumArtists,
    Artists
};

inline constexpr LibraryCategory library_categories[] = { LibraryCategory::Albums,
                                                          LibraryCategory::Mixes,
                                                          LibraryCategory::AlbumArtists,
                                                          LibraryCategory::Artists };

constexpr auto library_index(LibraryCategory category) -> unsigned {
    return static_cast<unsigned>(category);
}

enum class LibraryOrderField
{
    Title,
    SortTitle,
    Year,
    TrackCount,
    DiscCount,
    PublishTime,
    AddedTime,
    Name,
    SortName,
    AlbumCount,
    MusicCount,
    TrackNumber
};

struct LibraryOrder {
    LibraryOrderField field { LibraryOrderField::Title };
    bool              ascending { true };

    friend auto operator==(const LibraryOrder&, const LibraryOrder&) -> bool = default;
};

constexpr auto library_default_order(LibraryCategory category) -> LibraryOrder {
    return { category == LibraryCategory::Albums ? LibraryOrderField::Title
                                                 : LibraryOrderField::Name,
             true };
}

enum class LibraryFilterField
{
    Title,
    Name,
    TrackCount,
    Year,
    Duration,
    Type,
    DiscCount,
    ArtistName,
    AlbumTitle
};

enum class LibraryFilterCondition
{
    Is,
    IsNot,
    Contains,
    ContainsNot,
    Equal,
    NotEqual,
    Less,
    LessEqual,
    Greater,
    GreaterEqual,
    Any
};

struct LibraryRule {
    i32                    group;
    LibraryFilterField     field { LibraryFilterField::Title };
    LibraryFilterCondition condition { LibraryFilterCondition::Any };
    Rc<const String>       text;
    i32                    number;

    auto value() const -> ref<str> { return text ? text->as_str() : ""_str; }

    auto operator==(const LibraryRule& other) const -> bool {
        return group == other.group && field == other.field && condition == other.condition &&
               value() == other.value() && number == other.number;
    }
};

struct LibraryRuleLink {
    i32  group_a, group_b;
    bool any {};

    auto operator==(const LibraryRuleLink&) const -> bool = default;
};

struct LibraryRuleSet {
    Vec<LibraryRule>     rules;
    Vec<LibraryRuleLink> links;

    LibraryRuleSet() = default;
    LibraryRuleSet(const LibraryRuleSet& other) {
        rules.reserve(other.rules.len());
        links.reserve(other.links.len());
        for (const auto& rule : other.rules.as_slice()) rules.push(LibraryRule(rule));
        for (const auto& link : other.links.as_slice()) links.push(LibraryRuleLink(link));
    }
    LibraryRuleSet(LibraryRuleSet&&) = default;
    auto operator=(LibraryRuleSet other) -> LibraryRuleSet& {
        rules = rstd::move(other.rules);
        links = rstd::move(other.links);
        return *this;
    }
    auto operator==(const LibraryRuleSet& other) const -> bool {
        return rules == other.rules && links == other.links;
    }
};

using LibraryRules = Rc<const LibraryRuleSet>;

inline auto library_has_active_filters(const LibraryRules& rules) -> bool {
    if (! rules) return false;
    for (const auto& rule : rules->rules.as_slice())
        if (rule.condition != LibraryFilterCondition::Any) return true;
    return false;
}

enum class LibraryFilterValue
{
    Text,
    Number,
    Type
};

constexpr auto library_filter_value(LibraryFilterField field) -> LibraryFilterValue {
    switch (field) {
    case LibraryFilterField::Title:
    case LibraryFilterField::Name:
    case LibraryFilterField::ArtistName:
    case LibraryFilterField::AlbumTitle: return LibraryFilterValue::Text;
    case LibraryFilterField::TrackCount:
    case LibraryFilterField::DiscCount:
    case LibraryFilterField::Duration:
    case LibraryFilterField::Year: return LibraryFilterValue::Number;
    case LibraryFilterField::Type: return LibraryFilterValue::Type;
    }
    rstd::unreachable();
}

inline auto library_filter_fields(LibraryCategory category) -> slice<LibraryFilterField> {
    using F = LibraryFilterField;
    static constexpr F albums[] { F::Title, F::TrackCount, F::Year,      F::Duration,
                                  F::Type,  F::DiscCount,  F::ArtistName };
    static constexpr F mixes[] { F::Name, F::TrackCount, F::Type };
    static constexpr F artists[] { F::Name, F::AlbumTitle };
    switch (category) {
    case LibraryCategory::Albums: return slice<F>::from_array(albums);
    case LibraryCategory::Mixes: return slice<F>::from_array(mixes);
    case LibraryCategory::AlbumArtists:
    case LibraryCategory::Artists: return slice<F>::from_array(artists);
    }
    rstd::unreachable();
}

constexpr auto library_default_condition(LibraryFilterField) -> LibraryFilterCondition {
    return LibraryFilterCondition::Any;
}

inline auto library_valid_rules(LibraryCategory category, const LibraryRuleSet& set) -> bool {
    using C           = LibraryFilterCondition;
    const auto fields = library_filter_fields(category);
    for (const auto& rule : set.rules.as_slice()) {
        bool supported = false;
        for (auto field : fields) supported |= field == rule.field;
        if (! supported || rule.group < i32()) return false;
        const bool any = rule.condition == C::Any;
        switch (library_filter_value(rule.field)) {
        case LibraryFilterValue::Text:
            if (! any && (rule.value().is_empty() || rule.condition > C::ContainsNot))
                return false;
            break;
        case LibraryFilterValue::Number:
            if (rule.number < i32() ||
                (! any && (rule.condition < C::Equal || rule.condition > C::GreaterEqual)))
                return false;
            break;
        case LibraryFilterValue::Type:
            if (rule.number < i32() ||
                rule.number > (category == LibraryCategory::Mixes ? i32(1) : i32(6)) ||
                (! any && rule.condition > C::IsNot))
                return false;
            break;
        }
    }
    for (const auto& link : set.links.as_slice()) {
        bool a = false, b = false;
        if (link.group_a == link.group_b) return false;
        for (const auto& rule : set.rules.as_slice()) {
            a |= rule.group == link.group_a;
            b |= rule.group == link.group_b;
        }
        if (! a || ! b) return false;
    }
    return true;
}

enum class LibraryLayout
{
    List,
    Grid,
    CardGrid
};

struct LibraryDisplay {
    LibraryLayout layout { LibraryLayout::List };
    unsigned      spacing { 12 };

    auto operator==(const LibraryDisplay&) const -> bool = default;
};

constexpr auto library_valid_order(LibraryCategory category, LibraryOrderField field) -> bool {
    using F = LibraryOrderField;
    switch (category) {
    case LibraryCategory::Albums: return field >= F::Title && field <= F::AddedTime;
    case LibraryCategory::Mixes: return field == F::Name || field == F::TrackNumber;
    case LibraryCategory::AlbumArtists:
    case LibraryCategory::Artists: return field >= F::Name && field <= F::MusicCount;
    }
    return false;
}

struct LiveLibraryPage {
    LibraryCategory    category { LibraryCategory::Albums };
    AlbumResults       albums { make_store_rc<AlbumLibraryResults>().to_const() };
    BrowseRows         rows;
    LibraryOrder       order;
    LibraryRules       filter;
    LibraryDisplay     display;
    AlbumLibraryFooter append { AlbumLibraryFooter::None };
    bool               has_more {};
};
} // namespace qcm::vui_ui
