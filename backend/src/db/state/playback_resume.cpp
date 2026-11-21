module;
#include <rstd/macro.hpp>
module qcm.backend;
import :db.state.playback_resume;
import :db.schema;
import :model.song;
import liorm.sqlito;
using namespace rstd::prelude;
using namespace rstd::literals;

namespace qcm::backend
{
namespace playback_resume_db
{
struct [[pmacro::derive("liorm::table"), pmacro::helper("liorm::table", name("playback_resume"),
                                                        primary("playback_resume_pk"))]] Header {
    [[pmacro::helper("liorm::table", storage(integer), primary)]]
    i64 id;
    [[pmacro::helper("liorm::table", storage(text))]]
    String name;
    [[pmacro::helper("liorm::table", storage(integer))]]
    i32 current_index;
    [[pmacro::helper("liorm::table", storage(integer))]]
    i64 position_ms;
    [[pmacro::helper("liorm::table", storage(integer), nullable)]]
    Option<i64> provider_id;
    [[pmacro::helper("liorm::table", storage(text), nullable)]]
    Option<String> provider_session_key;
    [[pmacro::helper("liorm::table", storage(integer), nullable)]]
    Option<i64> queue_id;
    [[pmacro::helper("liorm::table", storage(text), nullable)]]
    Option<String> queue_native_id;
    [[pmacro::helper("liorm::table", storage(text), nullable)]]
    Option<String> checkpoint;
};

struct [[pmacro::derive("liorm::table"),
         pmacro::helper("liorm::table", name("playback_resume_entry"),
                        primary("playback_resume_entry_pk"))]] Entry {
    [[pmacro::helper("liorm::table", storage(integer), primary)]]
    i64 ordinal;
    [[pmacro::helper("liorm::table", storage(integer))]]
    i64 song_id;
};
} // namespace playback_resume_db

namespace
{
using playback_resume_db::Entry;
using playback_resume_db::Header;
namespace q = liorm::query;

inline constexpr auto tables = liorm::schema::define([](liorm::schema::SchemaBuilder& b) {
    liorm::schema::register_table<Header>(b);
    liorm::schema::register_table<Entry>(b);
});

inline constexpr liorm::RecordProjection<
    Header, &Header::name, &Header::current_index, &Header::position_ms, &Header::provider_id,
    &Header::provider_session_key, &Header::queue_id, &Header::queue_native_id, &Header::checkpoint>
                                                                header_projection;
inline constexpr liorm::TupleProjection<i64, i64, Option<bool>> entry_projection;

inline constexpr auto header_query = q::compile([](q::QueryBuilder& b) {
    auto t = b.use(tables).table<Header>();
    return header_projection
        .select(b,
                t.col<&Header::name>(),
                t.col<&Header::current_index>(),
                t.col<&Header::position_ms>(),
                t.col<&Header::provider_id>(),
                t.col<&Header::provider_session_key>(),
                t.col<&Header::queue_id>(),
                t.col<&Header::queue_native_id>(),
                t.col<&Header::checkpoint>())
        .from(t.source())
        .where(t.col<&Header::id>() == b.integer(1));
});

constexpr auto max_songs(bool radio) -> usize {
    return radio ? PlaybackResumeRadio::max_songs : PlaybackResume::max_songs;
}

template<bool Radio>
inline constexpr auto entries_query = q::compile([](q::QueryBuilder& b) {
    auto entry   = b.use(tables).table<Entry>();
    auto ordinal = entry.col<&Entry::ordinal>();
    auto song_id = entry.col<&Entry::song_id>();
    auto limit   = b.integer(static_cast<long long>(max_songs(Radio).to_primitive()) + 1);
    if constexpr (Radio) {
        return entry_projection.select(b, ordinal, song_id, b.null())
            .from(entry.source())
            .order_by(ordinal.asc())
            .limit(limit);
    } else {
        auto song = b.use(database_tables).table<Song>();
        return entry_projection.select(b, ordinal, song_id, song.col<&Song::can_play>())
            .from(entry.source())
            .left_join(song.source(), song_id == song.col<&Song::id>())
            .order_by(ordinal.asc())
            .limit(limit);
    }
});

inline constexpr auto clear_header_query  = q::compile([](q::QueryBuilder& b) {
    return b.delete_from(b.use(tables).table<Header>().source()).allow_all();
});
inline constexpr auto clear_entries_query = q::compile([](q::QueryBuilder& b) {
    return b.delete_from(b.use(tables).table<Entry>().source()).allow_all();
});

inline constexpr auto insert_header_query = q::compile([](q::QueryBuilder& b) {
    auto t = b.use(tables).table<Header>();
    return b
        .insert_into(t.source(),
                     t.col<&Header::id>(),
                     t.col<&Header::name>(),
                     t.col<&Header::current_index>(),
                     t.col<&Header::position_ms>(),
                     t.col<&Header::provider_id>(),
                     t.col<&Header::provider_session_key>(),
                     t.col<&Header::queue_id>(),
                     t.col<&Header::queue_native_id>(),
                     t.col<&Header::checkpoint>())
        .values(b.integer(1),
                b.param<q::TextParameter>("name"_str),
                b.param<i32>("current_index"_str),
                b.param<i64>("position_ms"_str),
                b.param<q::Nullable<i64>>("provider_id"_str),
                b.param<q::Nullable<q::TextParameter>>("provider_session_key"_str),
                b.param<q::Nullable<i64>>("queue_id"_str),
                b.param<q::Nullable<q::TextParameter>>("queue_native_id"_str),
                b.param<q::Nullable<q::TextParameter>>("checkpoint"_str));
});
inline constexpr auto insert_entry_query  = q::compile([](q::QueryBuilder& b) {
    auto t = b.use(tables).table<Entry>();
    return b.insert_into(t.source(), t.col<&Entry::ordinal>(), t.col<&Entry::song_id>())
        .values(b.param<i64>("ordinal"_str), b.param<i64>("song_id"_str));
});
inline constexpr auto update_cursor_query = q::compile([](q::QueryBuilder& b) {
    auto t = b.use(tables).table<Header>();
    return b.update(t.source())
        .set(t.col<&Header::current_index>().set(b.param<i32>("current_index"_str)),
             t.col<&Header::position_ms>().set(b.param<i64>("position_ms"_str)))
        .where(t.col<&Header::id>() == b.integer(1));
});

auto resume_error(sqlito::ErrorKind kind, ref<str> message) -> sqlito::Error {
    return sqlito::Error::from(kind, 0, String::make(message));
}

auto resume_bind(Result<empty, liorm::BindError<sqlito::Error>> result)
    -> Result<empty, sqlito::Error> {
    if (result.is_ok()) return Ok(empty {});
    auto error = rstd::move(result).unwrap_err();
    if (error.writer_error.is_some()) return Err(rstd::move(error.writer_error).unwrap());
    return Err(resume_error(sqlito::ErrorKind::Unbound, "playback resume bind failed"_str));
}

template<class Statement>
auto bind_cursor(Statement& statement, i32 index, i64 position) -> Result<empty, sqlito::Error> {
    auto stored_index    = index.max(i32(-1));
    auto stored_position = stored_index < i32() ? i64() : position.max(i64());
    rstd_try(resume_bind(statement.bind("current_index"_str, stored_index)));
    return resume_bind(statement.bind("position_ms"_str, stored_position));
}

auto read_header(sqlito::Transaction& tx) -> Result<Option<Header>, sqlito::Error> {
    auto query = rstd_try(liorm::sqlito::prepare(tx, header_query));
    return liorm::sqlito::one_row(query, header_projection);
}

auto read_entries(sqlito::Transaction& tx, PlaybackResume& resume, i32 index, i64 position)
    -> Result<empty, sqlito::Error> {
    auto radio = resume.radio.is_some();
    auto query =
        rstd_try(liorm::sqlito::prepare(tx, radio ? entries_query<true> : entries_query<false>));
    for (usize count {}; rstd_try(query.step()) == sqlito::Step::Row; ++count) {
        if (count >= max_songs(radio))
            return Err(
                resume_error(sqlito::ErrorKind::Range, "playback resume has too many songs"_str));
        auto reader                       = query.reader();
        auto [ordinal, song_id, can_play] = rstd_try(entry_projection.decode(reader));
        if (ordinal != i64(count.to_primitive()))
            return Err(
                resume_error(sqlito::ErrorKind::Type, "invalid playback resume ordinal"_str));
        if (! radio) {
            if (can_play.is_none()) {
                resume.pruned = true;
                continue;
            }
            if (ordinal == i64(index.to_primitive()) && *can_play) {
                resume.current_index = i32(static_cast<int>(resume.song_ids.len().to_primitive()));
                resume.position_ms   = position.max(i64());
            }
        }
        resume.song_ids.push(rstd::move(song_id));
    }
    if (radio) {
        resume.current_index = index;
        resume.position_ms   = position;
    } else if (resume.current_index != index || resume.position_ms != position) {
        resume.pruned = true;
    }
    return Ok(empty {});
}

auto insert_header(sqlito::Transaction& tx, const PlaybackResume& resume)
    -> Result<empty, sqlito::Error> {
    auto        statement = rstd_try(liorm::sqlito::prepare(tx, insert_header_query));
    auto        index     = resume.current_index;
    const auto& radio     = resume.radio;
    if (radio.is_none() && index >= i32() && usize(index.to_primitive()) >= resume.song_ids.len())
        index = i32(-1);
    rstd_try(bind_cursor(statement, index, resume.position_ms));
    rstd_try(resume_bind(statement.bind("name"_str, resume.name)));
    Option<i64>      provider_id, queue_id;
    Option<ref<str>> session_key, native_id, checkpoint;
    if (radio.is_some()) {
        provider_id = Some<i64>(radio->provider_id);
        queue_id    = Some<i64>(radio->queue_id);
        session_key = Some(radio->provider_session_key.as_str());
        native_id   = Some(radio->queue_native_id.as_str());
        checkpoint  = Some(radio->checkpoint.as_str());
    }
    rstd_try(resume_bind(statement.bind("provider_id"_str, provider_id)));
    rstd_try(resume_bind(statement.bind("provider_session_key"_str, session_key)));
    rstd_try(resume_bind(statement.bind("queue_id"_str, queue_id)));
    rstd_try(resume_bind(statement.bind("queue_native_id"_str, native_id)));
    rstd_try(resume_bind(statement.bind("checkpoint"_str, checkpoint)));
    return liorm::sqlito::discard(statement);
}
} // namespace

auto load_playback_resume(sqlito::Connection& db) -> Result<Option<PlaybackResume>, sqlito::Error> {
    auto tx  = rstd_try(db.begin());
    auto row = rstd_try(read_header(tx));
    if (row.is_none()) {
        rstd_try(tx.commit());
        return Ok(None());
    }
    PlaybackResume resume;
    resume.name = rstd::move(row->name);
    if (row->provider_id.is_some()) {
        if (row->provider_session_key.is_none() || row->queue_id.is_none() ||
            row->queue_native_id.is_none() || row->checkpoint.is_none())
            return Err(
                resume_error(sqlito::ErrorKind::Type, "incomplete playback resume radio"_str));
        resume.radio = Some(PlaybackResumeRadio { *row->provider_id,
                                                  rstd::move(row->provider_session_key).unwrap(),
                                                  *row->queue_id,
                                                  rstd::move(row->queue_native_id).unwrap(),
                                                  rstd::move(row->checkpoint).unwrap() });
    }
    rstd_try(read_entries(tx, resume, row->current_index, row->position_ms));
    rstd_try(tx.commit());
    return Ok(Some(rstd::move(resume)));
}

auto replace_playback_resume(sqlito::Connection& db, const PlaybackResume& resume)
    -> Result<empty, sqlito::Error> {
    if (resume.song_ids.len() > max_songs(resume.radio.is_some()))
        return Err(
            resume_error(sqlito::ErrorKind::Range, "playback resume has too many songs"_str));

    auto tx            = rstd_try(db.begin());
    auto clear_entries = rstd_try(liorm::sqlito::prepare(tx, clear_entries_query));
    rstd_try(liorm::sqlito::discard(clear_entries));
    auto clear_header = rstd_try(liorm::sqlito::prepare(tx, clear_header_query));
    rstd_try(liorm::sqlito::discard(clear_header));
    rstd_try(insert_header(tx, resume));

    auto insert = rstd_try(liorm::sqlito::prepare(tx, insert_entry_query));
    for (usize ordinal {}; ordinal < resume.song_ids.len(); ++ordinal) {
        rstd_try(resume_bind(insert.bind("ordinal"_str, i64(ordinal.to_primitive()))));
        rstd_try(resume_bind(insert.bind("song_id"_str, resume.song_ids[ordinal])));
        rstd_try(liorm::sqlito::discard(insert));
        rstd_try(insert.reset());
    }
    return tx.commit();
}

auto update_playback_resume_cursor(sqlito::Connection& db, i32 current_index, i64 position_ms)
    -> Result<empty, sqlito::Error> {
    auto statement = rstd_try(liorm::sqlito::prepare(db, update_cursor_query));
    rstd_try(bind_cursor(statement, current_index, position_ms));
    return liorm::sqlito::discard(statement);
}
} // namespace qcm::backend
