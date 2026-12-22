#define DR_WAV_IMPLEMENTATION
#define DR_FLAC_IMPLEMENTATION
#define DR_MP3_IMPLEMENTATION
#include <dr_wav.h>
#include <dr_flac.h>
#include <dr_mp3.h>

#include "audio_codec_file.hpp"
#include "channel_layout.hpp"
#include "sample_conversions.hpp"
#include <algorithm>
#include <charconv>
#include <cstring>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

namespace alia {
    namespace {
        std::filesystem::path native_audio_path(std::string_view utf8) {
            if (utf8.find('\0') != std::string_view::npos)
                throw std::invalid_argument("audio file path contains a null character");
#ifdef _WIN32
            return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
#else
            return std::filesystem::path(utf8);
#endif
        }

        template <class Narrow, class Wide>
        auto open_audio_file(std::string_view utf8, Narrow &&narrow, Wide &&wide) {
            const auto path = native_audio_path(utf8);
            if constexpr (std::is_same_v<std::filesystem::path::value_type, wchar_t>)
                return std::forward<Wide>(wide)(path.c_str());
            else
                return std::forward<Narrow>(narrow)(path.c_str());
        }

        template <class T>
        std::size_t audio_file_frame_count(T count) {
            if (count > (std::numeric_limits<std::size_t>::max)())
                throw std::length_error("audio file has too many frames");
            return static_cast<std::size_t>(count);
        }

        std::runtime_error open_error(std::string_view codec, std::string_view path) {
            return std::runtime_error(
                "open_audio_reader: " + std::string(codec) + " failed to open '" + std::string(path) + "'"
            );
        }

        void check_channel_mask(std::string_view codec, unsigned int channels, std::uint32_t mask) {
            if (!detail::channel_mask_matches(static_cast<int>(channels), mask))
                throw std::runtime_error("open_audio_reader: unsupported " + std::string(codec) + " channel layout");
        }

        // FLAC declares a non-default layout in a Vorbis comment (RFC 9639,
        // section 8.6.2). Stores its value, or 0 when there is none.
        void read_flac_channel_mask(void *user, drflac_metadata *metadata) {
            if (metadata->type != DRFLAC_METADATA_BLOCK_TYPE_VORBIS_COMMENT)
                return;
            constexpr std::string_view key = "WAVEFORMATEXTENSIBLE_CHANNEL_MASK=";
            const auto &block = metadata->data.vorbis_comment;
            drflac_vorbis_comment_iterator comments;
            drflac_init_vorbis_comment_iterator(&comments, block.commentCount, block.pComments);
            drflac_uint32 length = 0;
            while (const char *text = drflac_next_vorbis_comment(&comments, &length)) {
                const std::string_view comment(text, length);
                // Field names are case-insensitive ASCII.
                if (comment.size() <= key.size() ||
                    !std::equal(key.begin(), key.end(), comment.begin(), [](char expected, char c) {
                        return expected == (c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c);
                    }))
                    continue;
                auto value = comment.substr(key.size());
                if (value.starts_with("0x") || value.starts_with("0X"))
                    value.remove_prefix(2);
                std::from_chars(value.data(), value.data() + value.size(), *static_cast<std::uint32_t *>(user), 16);
            }
        }

        // Aligned scratch also makes the byte-span contract safe for unaligned
        // user storage. It is allocated once, and reads of any size are chunked.
        class dr_decoder : public audio_decoder {
        public:
            audio_stream_format format() const override {
                return format_;
            }

            std::optional<std::size_t> frame_count() const override {
                return count_;
            }

            std::size_t read(std::span<std::byte> frames) override {
                const auto stride = static_cast<std::size_t>(format_.frame.bytes_per_frame());
                if (frames.size() % stride)
                    throw std::invalid_argument("audio decoder: incomplete frame");
                const auto requested = frames.size() / stride;
                std::size_t done = 0;
                while (done < requested) {
                    auto n = (std::min)(chunk_frames, requested - done);
                    if (count_)
                        n = (std::min)(n, *count_ - position_);
                    if (!n)
                        break;
                    const auto read = decode(n, scratch_.get());
                    if (read > n)
                        throw std::runtime_error("audio decoder returned too many frames");
                    std::memcpy(frames.data() + done * stride, scratch_.get(), read * stride);
                    done += read;
                    position_ += read;
                    if (read < n) {
                        if (count_ && position_ != *count_)
                            throw std::runtime_error("audio decoder: truncated or corrupt file");
                        break;
                    }
                }
                return done;
            }

            void seek(std::size_t frame) override {
                if (count_ && frame > *count_)
                    throw std::out_of_range("audio decoder seek past end of stream");
                if (!seek_native(frame)) {
                    if (count_)
                        throw std::runtime_error("audio decoder: seek failed");
                    if (!seek_native(position_))
                        throw std::runtime_error("audio decoder: seek and position recovery failed");
                    throw std::out_of_range("audio decoder seek past end of stream");
                }
                position_ = frame;
            }

        protected:
            void configure(
                sample_point_format point, unsigned int channels, unsigned int rate, std::optional<std::size_t> count
            ) {
                if (!channels || channels > static_cast<unsigned int>((std::numeric_limits<int>::max)()) || !rate ||
                    rate > static_cast<unsigned int>((std::numeric_limits<int>::max)()))
                    throw std::runtime_error("audio decoder: invalid channel count or sample rate");
                format_ = {{point, static_cast<int>(channels)}, static_cast<int>(rate)};
                detail::validate_erased_audio_format(format_.frame);
                count_ = count;
                scratch_ = std::make_unique<std::byte[]>(detail::audio_byte_count(format_.frame, chunk_frames));
            }

            virtual std::size_t decode(std::size_t frames, std::byte *output) = 0;
            virtual bool seek_native(std::size_t frame) = 0;
            static constexpr std::size_t chunk_frames = 4096;
            audio_stream_format format_{};
            std::optional<std::size_t> count_;
            std::size_t position_ = 0;
            std::unique_ptr<std::byte[]> scratch_;
        };

        struct wav_file {
            drwav value{};

            explicit wav_file(std::string_view path) {
                if (!open_audio_file(
                        path,
                        [&](const char *p) { return drwav_init_file(&value, p, nullptr); },
                        [&](const wchar_t *p) { return drwav_init_file_w(&value, p, nullptr); }
                    ))
                    throw open_error("dr_wav", path);
            }

            ~wav_file() {
                drwav_uninit(&value);
            }
        };

        class wav_decoder final : public dr_decoder {
        public:
            explicit wav_decoder(std::string_view path) : file_(path) {
                using namespace sample_point_formats;
                const auto &wav = file_.value;
                sample_point_format point;
                if (wav.translatedFormatTag == DR_WAVE_FORMAT_PCM) {
                    switch (wav.bitsPerSample) {
                    case 8:  point = u8; break;
                    case 16: point = s16; break;
                    case 24:
                    case 32: point = s32; break;
                    default: throw std::runtime_error("open_audio_reader: unsupported WAV PCM bit depth");
                    }
                } else if (wav.translatedFormatTag == DR_WAVE_FORMAT_IEEE_FLOAT) {
                    if (wav.bitsPerSample != 32 && wav.bitsPerSample != 64)
                        throw std::runtime_error("open_audio_reader: unsupported WAV float bit depth");
                    point = f32;
                } else if (wav.translatedFormatTag == DR_WAVE_FORMAT_ADPCM ||
                           wav.translatedFormatTag == DR_WAVE_FORMAT_DVI_ADPCM ||
                           wav.translatedFormatTag == DR_WAVE_FORMAT_ALAW ||
                           wav.translatedFormatTag == DR_WAVE_FORMAT_MULAW) {
                    point = s16;
                } else {
                    throw std::runtime_error("open_audio_reader: unsupported WAV encoding");
                }
                check_channel_mask("WAV", wav.channels, wav.fmt.channelMask);
                configure(point, wav.channels, wav.sampleRate, audio_file_frame_count(wav.totalPCMFrameCount));
            }

        private:
            std::size_t decode(std::size_t n, std::byte *out) override {
                auto &wav = file_.value;
                const auto point = format_.frame.point;
                if (point == sample_point_formats::u8)
                    return static_cast<std::size_t>(drwav_read_pcm_frames(&wav, n, out));
                if (point == sample_point_formats::s16)
                    return static_cast<std::size_t>(
                        drwav_read_pcm_frames_s16(&wav, n, reinterpret_cast<drwav_int16 *>(out))
                    );
                if (point == sample_point_formats::s32)
                    return static_cast<std::size_t>(
                        drwav_read_pcm_frames_s32(&wav, n, reinterpret_cast<drwav_int32 *>(out))
                    );
                return static_cast<std::size_t>(drwav_read_pcm_frames_f32(&wav, n, reinterpret_cast<float *>(out)));
            }

            bool seek_native(std::size_t frame) override {
                return drwav_seek_to_pcm_frame(&file_.value, frame);
            }

            wav_file file_;
        };

        class flac_decoder final : public dr_decoder {
        public:
            explicit flac_decoder(std::string_view path)
                : file_(nullptr, &drflac_close) {
                std::uint32_t mask = 0;
                file_.reset(
                    open_audio_file(
                        path,
                        [&](const char *p) {
                            return drflac_open_file_with_metadata(p, read_flac_channel_mask, &mask, nullptr);
                        },
                        [&](const wchar_t *p) {
                            return drflac_open_file_with_metadata_w(p, read_flac_channel_mask, &mask, nullptr);
                        }
                    )
                );
                if (!file_)
                    throw open_error("dr_flac", path);
                check_channel_mask("FLAC", file_->channels, mask);
                std::optional<std::size_t> count;
                if (file_->totalPCMFrameCount)
                    count = audio_file_frame_count(file_->totalPCMFrameCount);
                configure(
                    file_->bitsPerSample <= 16 ? sample_point_formats::s16 : sample_point_formats::s32,
                    file_->channels,
                    file_->sampleRate,
                    count
                );
            }

        private:
            std::size_t decode(std::size_t n, std::byte *out) override {
                if (format_.frame.point == sample_point_formats::s16)
                    return static_cast<std::size_t>(
                        drflac_read_pcm_frames_s16(file_.get(), n, reinterpret_cast<drflac_int16 *>(out))
                    );
                return static_cast<std::size_t>(
                    drflac_read_pcm_frames_s32(file_.get(), n, reinterpret_cast<drflac_int32 *>(out))
                );
            }

            bool seek_native(std::size_t frame) override {
                // dr_flac clamps a nonzero seek against totalPCMFrameCount,
                // even when STREAMINFO reports zero (unknown). Decode/discard
                // in that case so a past-EOF seek can be detected accurately.
                if (!count_) {
                    if (!drflac_seek_to_pcm_frame(file_.get(), 0))
                        return false;
                    std::size_t skipped = 0;
                    while (skipped < frame) {
                        const auto n = (std::min)(chunk_frames, frame - skipped);
                        const auto read = decode(n, scratch_.get());
                        skipped += read;
                        if (read < n)
                            return false;
                    }
                    return true;
                }
                // dr_flac seeks to a sample rather than the position after it.
                if (count_ && frame == *count_ && frame) {
                    if (!drflac_seek_to_pcm_frame(file_.get(), frame - 1))
                        return false;
                    return decode(1, scratch_.get()) == 1;
                }
                return drflac_seek_to_pcm_frame(file_.get(), frame);
            }

            std::unique_ptr<drflac, decltype(&drflac_close)> file_;
        };

        struct mp3_file {
            drmp3 value{};

            explicit mp3_file(std::string_view path) {
                if (!open_audio_file(
                        path,
                        [&](const char *p) { return drmp3_init_file(&value, p, nullptr); },
                        [&](const wchar_t *p) { return drmp3_init_file_w(&value, p, nullptr); }
                    ))
                    throw open_error("dr_mp3", path);
            }

            ~mp3_file() {
                drmp3_uninit(&value);
            }
        };

        class mp3_decoder final : public dr_decoder {
        public:
            explicit mp3_decoder(std::string_view path) : file_(path) {
                configure(sample_point_formats::f32, file_.value.channels, file_.value.sampleRate, std::nullopt);
            }

        private:
            std::size_t decode(std::size_t n, std::byte *out) override {
                return static_cast<std::size_t>(
                    drmp3_read_pcm_frames_f32(&file_.value, n, reinterpret_cast<float *>(out))
                );
            }

            bool seek_native(std::size_t frame) override {
                return drmp3_seek_to_pcm_frame(&file_.value, frame);
            }

            mp3_file file_;
        };
    } // namespace

    std::string detail::audio_file_extension(std::string_view path) {
        auto ext = native_audio_path(path).extension().u8string();
        if (ext.starts_with(u8'.'))
            ext.erase(0, 1);
        return {ext.begin(), ext.end()};
    }

    std::FILE *detail::open_audio_stdio_file(std::string_view path) {
        const auto native = native_audio_path(path);
#ifdef _WIN32
        return _wfopen(native.c_str(), L"rb");
#else
        return std::fopen(native.c_str(), "rb");
#endif
    }

    std::unique_ptr<audio_decoder> detail::open_wav(std::string_view path) {
        return std::make_unique<wav_decoder>(path);
    }

    std::unique_ptr<audio_decoder> detail::open_flac(std::string_view path) {
        return std::make_unique<flac_decoder>(path);
    }

    std::unique_ptr<audio_decoder> detail::open_mp3(std::string_view path) {
        return std::make_unique<mp3_decoder>(path);
    }

    void detail::write_wav(const_audio_clip_view clip, std::string_view path) {
        using namespace sample_point_formats;
        validate_erased_audio_format(clip.format());
        const auto point = clip.format().point;
        if (point != u8 && point != s16 && point != s32 && point != f32 && point != f64)
            throw std::invalid_argument("save_audio_clip: WAV writer does not support this point format");
        if (clip.sample_rate() <= 0 || clip.format().channels > 65535)
            throw std::invalid_argument("save_audio_clip: invalid WAV rate or channel count");
        const auto stride = static_cast<unsigned int>(clip.format().bytes_per_frame());
        if (stride > 65535 ||
            static_cast<unsigned int>(clip.sample_rate()) > (std::numeric_limits<drwav_uint32>::max)() / stride)
            throw std::invalid_argument("save_audio_clip: WAV block size or byte rate is too large");
        const drwav_data_format format{
            drwav_container_riff,
            static_cast<drwav_uint32>(
                point.encoding == sample_encoding::floating_point ? DR_WAVE_FORMAT_IEEE_FLOAT : DR_WAVE_FORMAT_PCM
            ),
            static_cast<drwav_uint32>(clip.format().channels),
            static_cast<drwav_uint32>(clip.sample_rate()),
            static_cast<drwav_uint32>(point.bytes * 8)
        };
        // RIFF chunk lengths are 32-bit. Never silently wrap a large write.
        if (clip.bytes().size() > (std::numeric_limits<drwav_uint32>::max)() - 128u)
            throw std::invalid_argument("save_audio_clip: audio is too large for RIFF WAV");
        drwav wav{};
        if (!open_audio_file(
                path,
                [&](const char *p) { return drwav_init_file_write(&wav, p, &format, nullptr); },
                [&](const wchar_t *p) { return drwav_init_file_write_w(&wav, p, &format, nullptr); }
            ))
            throw std::runtime_error("save_audio_clip: dr_wav failed to open '" + std::string(path) + "'");
        const auto written = drwav_write_pcm_frames(&wav, clip.frame_count(), clip.bytes().data());
        // dr_wav owns this FILE; flush while it is still alive so buffered
        // I/O errors cannot be hidden by its final close.
        auto *file = static_cast<FILE *>(wav.pUserData);
        const bool io_failed = std::fflush(file) != 0 || std::ferror(file) != 0;
        const auto result = drwav_uninit(&wav);
        if (written != clip.frame_count() || io_failed || result != DRWAV_SUCCESS)
            throw std::runtime_error("save_audio_clip: dr_wav failed to write '" + std::string(path) + "'");
    }
} // namespace alia
