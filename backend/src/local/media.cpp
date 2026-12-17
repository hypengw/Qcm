module qcm.backend;
import :local.scan;
import liuuid;
import wavsen.ffi.ffmpeg.base;
using namespace rstd::prelude;
using namespace rstd::literals;

namespace qcm::backend::local
{
namespace
{
enum class ReadMode
{
    Metadata,
    Artwork
};

auto stream_duration(const AVStream& stream) -> i64 {
    auto base = stream.time_base;
    if (stream.duration <= 0 || base.num <= 0 || base.den <= 0) return {};
    auto scaled = u128(stream.duration) * u128(base.num) * u128(AV_TIME_BASE);
    auto micros = (scaled + u128(base.den / 2)) / u128(base.den);
    return rstd::try_from<i64>(micros / u128(AV_TIME_BASE / 1000)).unwrap_or(i64());
}

class Input {
    rstd::fs::File& file_;
    i64             size_;
    media::Cancel   cancelled_;
    AVIOContext*    io_ {};

    static auto interrupt(void* opaque) -> int { return static_cast<Input*>(opaque)->cancelled_(); }
    static auto read(void* opaque, rstd::uint8_t* bytes, int length) -> int {
        auto& self = *static_cast<Input*>(opaque);
        if (self.cancelled_()) return AVERROR_EXIT;
        auto buffer = mut_ref<rstd::byte[]>::from_raw_parts(reinterpret_cast<rstd::byte*>(bytes),
                                                            usize(length));
        auto count  = self.file_.read(rstd::as_u8_slice_mut(buffer));
        if (count.is_err()) return AVERROR(EIO);
        return *count == usize() ? AVERROR_EOF : static_cast<int>(count->to_primitive());
    }
    static auto seek(void* opaque, rstd::int64_t offset, int whence) -> rstd::int64_t {
        auto& self = *static_cast<Input*>(opaque);
        if (whence == AVSEEK_SIZE) return self.size_.to_primitive();
        if (whence < 0 || whence > 2 || (! whence && offset < 0)) return -1;
        using rstd::io::SeekFrom;
        auto from     = whence == 0   ? SeekFrom::from_start(u64(offset))
                        : whence == 1 ? SeekFrom::from_current(i64(offset))
                                      : SeekFrom::from_end(i64(offset));
        auto position = self.file_.seek(from);
        return position.is_err() ? -1 : static_cast<rstd::int64_t>(position->to_primitive());
    }

public:
    AVFormatContext* format {};
    AVStream*        audio {};
    AVPacket*        picture {};
    ref<str>         mime;
    i64              duration_ms {};

    Input(rstd::fs::File& file, i64 size, media::Cancel cancel = {})
        : file_(file), size_(size), cancelled_(cancel) {}
    Input(const Input&)                    = delete;
    auto operator=(const Input&) -> Input& = delete;
    ~Input() {
        if (format) avformat_close_input(&format);
        if (io_) {
            av_freep(&io_->buffer);
            avio_context_free(&io_);
        }
    }
    auto open(ReadMode mode) -> bool {
        constexpr int capacity = 32768;
        auto*         buffer   = static_cast<rstd::uint8_t*>(av_malloc(capacity));
        if (! buffer) return false;
        io_ = avio_alloc_context(buffer, capacity, 0, this, &read, nullptr, &seek);
        if (! io_) {
            av_free(buffer);
            return false;
        }
        format = avformat_alloc_context();
        if (! format) return false;
        format->pb = io_;
        format->flags |= AVFMT_FLAG_CUSTOM_IO;
        format->interrupt_callback = { &interrupt, this };
        // A container must never open other files or URLs on behalf of its tags or tracks.
        format->io_open = [](AVFormatContext*, AVIOContext**, const char*, int, AVDictionary**) {
            return AVERROR_EXIT;
        };
        AVDictionary* options {};
        if (av_dict_set(
                &options,
                "format_whitelist",
                "aac,aiff,ape,asf,flac,matroska,webm,mov,mp4,m4a,3gp,3g2,mj2,mp3,ogg,wav,wv",
                0) < 0) {
            av_dict_free(&options);
            return false;
        }
        auto result = avformat_open_input(&format, nullptr, nullptr, &options);
        av_dict_free(&options);
        if (result < 0) return false;
        auto simple = select_streams();
        if (mode == ReadMode::Artwork && audio && picture) return true;
        // MOV and MP3 publish their tags in the header. Verify an audio packet without
        // decoding the attached cover or re-probing already complete stream parameters.
        auto demuxer = rstd::ffi::CStr::from_ptr(format->iformat->name).to_str().unwrap_or(""_str);
        if (simple && audio && (demuxer.starts_with("mov,"_str) || demuxer == "mp3"_str) &&
            (format->metadata || audio->metadata) && audio->codecpar->sample_rate > 0 &&
            avcodec_find_decoder(audio->codecpar->codec_id)) {
            duration_ms = stream_duration(*audio);
            if (duration_ms > i64()) return read_audio_packet();
        }
        if (avformat_find_stream_info(format, nullptr) < 0) return false;
        select_streams();
        if (! audio || ! avcodec_find_decoder(audio->codecpar->codec_id)) return false;
        duration_ms = format->duration > 0 ? i64(format->duration / (AV_TIME_BASE / 1000))
                                           : stream_duration(*audio);
        return true;
    }

    auto select_streams() -> bool {
        audio       = nullptr;
        picture     = nullptr;
        bool simple = true;
        for (unsigned i = 0; i < format->nb_streams; ++i) {
            auto* stream = format->streams[i];
            if (stream->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
                if (! audio)
                    audio = stream;
                else
                    simple = false;
                continue;
            }
            auto& packet = stream->attached_pic;
            if (! packet.data) simple = false;
            if (picture || ! packet.data || packet.size <= 0 || packet.size > 32 * 1024 * 1024)
                continue;
            auto codec = rstd::ffi::CStr::from_ptr(avcodec_get_name(stream->codecpar->codec_id))
                             .to_str()
                             .unwrap_or(""_str);
            if (codec == "mjpeg"_str)
                mime = "image/jpeg"_str;
            else if (codec == "png"_str)
                mime = "image/png"_str;
            else if (codec == "webp"_str)
                mime = "image/webp"_str;
            else
                continue;
            picture = &packet;
        }
        return simple;
    }

    auto read_audio_packet() -> bool {
        wavsen::ffi::ffmpeg::PacketPtr packet(av_packet_alloc());
        if (! packet) return false;
        for (unsigned i = 0; i < format->nb_streams; ++i) {
            if (av_read_frame(format, packet.get()) < 0) return false;
            if (packet->stream_index == audio->index) return packet->size > 0;
            av_packet_unref(packet.get());
        }
        return false;
    }

    auto tag(const char* name, const char* alternate = nullptr) const -> ref<str> {
        for (auto* source : array<AVDictionary*, 2> { format->metadata, audio->metadata }) {
            auto* field = av_dict_get(source, name, nullptr, 0);
            if (! field && alternate) field = av_dict_get(source, alternate, nullptr, 0);
            if (! field) continue;
            auto value = rstd::ffi::CStr::from_ptr(field->value).to_str();
            if (value.is_ok() && value->len() <= usize(16384)) return value->trim_ascii();
        }
        return ""_str;
    }
};

auto number(ref<str> value) -> i32 {
    auto split  = value.split_once("/"_str);
    auto parsed = rstd::from_str<i32>(split.is_some() ? rstd::get<0>(*split) : value);
    return parsed.is_ok() && *parsed > i32() ? *parsed : i32();
}
auto identifier(ref<str> value) -> String {
    auto id = liuuid::Uuid::parse_str(value);
    return id.is_ok() ? id->hyphenated() : String {};
}
auto next_credit(ref<str>& input) -> ref<str> {
    auto split = input.split_once(";"_str);
    auto head  = split.is_some() ? rstd::get<0>(*split) : input;
    input      = split.is_some() ? rstd::get<1>(*split) : ""_str;
    return head.trim_ascii();
}
auto artists(ref<str> names, ref<str> ids) -> Vec<Artist> {
    Vec<Artist> result;
    while (! names.is_empty()) {
        auto name = next_credit(names);
        auto id   = next_credit(ids);
        if (! name.is_empty()) result.push({ String::make(name), identifier(id) });
    }
    if (! ids.is_empty())
        for (auto& artist : result) artist.mbid.clear();
    return result;
}
} // namespace

auto media::probe(rstd::fs::File& file, i64 size, Cancel cancel) -> Option<Metadata> {
    Input input(file, size, cancel);
    if (! input.open(ReadMode::Metadata)) return None();
    Metadata result;
    result.duration_ms  = input.duration_ms;
    result.title        = String::make(input.tag("title"));
    result.album        = String::make(input.tag("album"));
    result.genre        = String::make(input.tag("genre"));
    result.date         = String::make(input.tag("date", "year"));
    result.track        = number(input.tag("track", "tracknumber"));
    result.disc         = number(input.tag("disc", "discnumber"));
    result.album_id     = identifier(input.tag("musicbrainz_albumid", "MusicBrainz Album Id"));
    result.recording_id = identifier(input.tag("musicbrainz_trackid", "MusicBrainz Track Id"));
    result.release_track_id =
        identifier(input.tag("musicbrainz_releasetrackid", "MusicBrainz Release Track Id"));
    result.artists = artists(input.tag("artists", "artist"),
                             input.tag("musicbrainz_artistid", "MusicBrainz Artist Id"));
    result.album_artists =
        artists(input.tag("album_artist", "albumartist"),
                input.tag("musicbrainz_albumartistid", "MusicBrainz Album Artist Id"));
    result.embedded_cover = input.picture != nullptr;
    return Some(rstd::move(result));
}

auto embedded_art(const Entry& entry) -> Option<CoverArt> {
    auto file = open_file(entry);
    if (! file) return None();
    Input input(*file, entry.size);
    if (! input.open(ReadMode::Artwork) || ! input.picture) return None();
    auto bytes = slice<u8>::from_raw_parts(reinterpret_cast<const rstd::byte*>(input.picture->data),
                                           usize(input.picture->size));
    return Some(CoverArt { Vec<u8>::from(bytes), String::make(input.mime) });
}
} // namespace qcm::backend::local
