#include "audio_player.hpp"
#include "audio_reader_access.hpp"
#include "audio_mixer_access.hpp"
#include "sample_conversions.hpp"
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>

namespace alia::detail {
    namespace {
        constexpr auto no_seek = (std::numeric_limits<std::size_t>::max)();
        constexpr std::size_t state_mask = 3, ended_bit = 4, generation_step = 8;

        constexpr std::size_t code(audio_player_state state) {
            return static_cast<std::size_t>(state);
        }

        audio_player_state decode_state(std::size_t word) {
            return static_cast<audio_player_state>(word & state_mask);
        }

        void validate_gain(float gain) {
            if (!std::isfinite(gain))
                throw std::invalid_argument("audio player gain must be finite");
        }

        void validate_mode(play_mode mode) {
            if (mode != play_mode::once && mode != play_mode::loop)
                throw std::invalid_argument("invalid audio play mode");
        }

        void validate_pan(float pan) {
            if (!std::isfinite(pan) || pan < -1 || pan > 1)
                throw std::invalid_argument("audio player pan must be in [-1, 1]");
        }

        // These are the only atomic types used on the callback path.
        static_assert(std::atomic<std::size_t>::is_always_lock_free);
        static_assert(std::atomic<float>::is_always_lock_free);
        static_assert(std::atomic<play_mode>::is_always_lock_free);
        static_assert(std::atomic<bool>::is_always_lock_free);
    } // namespace

    struct reader_playback {
        player_runtime &player;
        audio_reader reader;

        // SPSC ring of f32 frames. The decoder owns the write index and the
        // rendering callback owns the read index.
        std::vector<float> ring;
        const std::size_t capacity;
        static constexpr std::size_t scratch_frames = 4096;
        std::unique_ptr<std::byte[]> scratch;
        std::atomic<std::size_t> read_index{0}, write_index{0};
        std::atomic<std::size_t> length{0};
        std::atomic<bool> length_known{false}, eof{false}, failed{false};
        std::exception_ptr worker_error; // Published once through failed (release/acquire).

        // Only the control and decoder threads use these synchronization objects.
        std::chrono::milliseconds poll_interval;
        std::mutex command_mutex;
        std::condition_variable command_cv;
        bool command_pending = false;
        std::optional<std::size_t> seek_command;
        std::size_t command_id = 0, acknowledged = 0;
        std::exception_ptr command_error;
        std::jthread worker;

        reader_playback(player_runtime &, audio_reader, std::size_t buffer_frames);
        ~reader_playback();
        void start_worker();
        std::optional<std::size_t> frame_count() const;
        source_block render(std::byte *, std::size_t frames) noexcept;
        void submit_command(std::optional<std::size_t> seek, bool rethrow = true);

    private:
        void reset_source(std::size_t frame);
        void fill_ring(std::stop_token, bool seeking);
        void worker_main(std::stop_token) noexcept;
    };

    struct player_runtime final : mixer_source {
        audio_stream_format source_format;
        const_audio_clip_view clip;
        audio_conversion_fn convert = nullptr;
        std::atomic<float> volume;
        std::atomic<float> balance{0};
        bool stereo_voice = false;
        std::atomic<play_mode> repeat;
        // The generation prevents a finishing callback from overwriting a
        // concurrent clip restart/seek. Only callbacks publish ended_bit.
        std::atomic<std::size_t> transport{code(audio_player_state::stopped)};
        std::atomic<std::size_t> position{0}, pending_seek{no_seek};
        std::atomic<bool> stream_failed{false};
        std::size_t clip_position = 0; // Callback-owned; controls only post pending_seek.

        std::unique_ptr<reader_playback> decoder;
        // Last members: even constructor unwinding quiesces callbacks before the
        // worker and before any memory referenced by the callback is destroyed.
        std::unique_ptr<any_output_stream> stream;
        std::unique_ptr<mixer_voice> voice;

        template <class Output, class Config>
        player_runtime(Output &output, audio_reader source, const Config &config, std::size_t buffer_frames)
            : player_runtime(source.format(), config.gain, config.mode) {
            decoder = std::make_unique<reader_playback>(*this, std::move(source), buffer_frames);
            connect_output(output, config);
            decoder->start_worker();
        }

        template <class Output, class Config>
        player_runtime(Output &output, const_audio_clip_view view, const Config &config)
            : player_runtime({view.format(), view.sample_rate()}, config.gain, config.mode) {
            clip = view;
            connect_output(output, config);
        }

        std::optional<std::size_t> frame_count() const {
            return decoder ? decoder->frame_count() : std::optional(clip.frame_count());
        }

        void set_state(audio_player_state state) {
            auto previous = transport.load(std::memory_order_relaxed);
            for (;;) {
                const auto next = ((previous & ~(generation_step - 1)) + generation_step) | code(state);
                if (transport.compare_exchange_weak(
                        previous, next, std::memory_order_release, std::memory_order_relaxed
                    ))
                    return;
            }
        }

        void mark_end(std::size_t word) noexcept {
            const auto stopped = (word & ~(generation_step - 1)) | ended_bit | code(audio_player_state::stopped);
            transport.compare_exchange_strong(word, stopped, std::memory_order_release, std::memory_order_relaxed);
        }

        void rethrow_failure() const {
            if (decoder_failed())
                std::rethrow_exception(decoder->worker_error);
            if (output_failed())
                throw std::runtime_error(voice ? "audio mixer output stream failed" : "audio player output stream failed");
        }

        bool decoder_failed() const noexcept {
            return decoder && decoder->failed.load(std::memory_order_acquire);
        }

        void apply_gain(std::byte *output, std::size_t frames) noexcept {
            const auto gain = volume.load(std::memory_order_relaxed);
            if (gain == 1.0f)
                return;
            const auto points = frames * source_format.frame.channels;
            for (std::size_t i = 0; i < points; ++i) {
                float point;
                std::memcpy(&point, output + i * sizeof(float), sizeof(float));
                point *= gain;
                std::memcpy(output + i * sizeof(float), &point, sizeof(float));
            }
        }

        bool active() const noexcept override {
            return !decoder_failed() &&
                   decode_state(transport.load(std::memory_order_acquire)) == audio_player_state::playing;
        }

        bool discontinuity_pending() const noexcept override {
            return decoder_failed() || pending_seek.load(std::memory_order_acquire) != no_seek;
        }

        source_block render(std::byte *output, std::size_t frames) noexcept override {
            return render_block(output, frames);
        }

        source_block render_block(std::byte *output, std::size_t frames) noexcept {
            const auto channels = source_format.frame.channels;
            const auto float_stride = static_cast<std::size_t>(channels) * sizeof(float);
            const std::span<std::byte> bytes(output, frames * float_stride);
            if (!bytes.empty())
                std::memset(bytes.data(), 0, bytes.size());
            const auto word = transport.load(std::memory_order_acquire);
            if (decoder_failed() || decode_state(word) != audio_player_state::playing)
                return {0, true, false};
            std::size_t done = 0;
            bool ended = false;
            bool discontinuity = false;
            if (decoder) {
                const auto block = decoder->render(output, frames);
                done = block.frames;
                ended = block.ended;
            } else {
                const auto mode = repeat.load(std::memory_order_relaxed);
                const auto seek = pending_seek.exchange(no_seek, std::memory_order_acq_rel);
                if (seek != no_seek) {
                    clip_position = seek;
                    discontinuity = true;
                }
                while (done < frames) {
                    if (clip_position == clip.frame_count()) {
                        if (mode == play_mode::once || !clip.frame_count()) {
                            ended = true;
                            break;
                        }
                        clip_position = 0;
                    }
                    const auto n = (std::min)(frames - done, clip.frame_count() - clip_position);
                    const auto *src = clip.bytes().data() + clip_position * source_format.frame.bytes_per_frame();
                    if (convert)
                        convert(bytes.data() + done * float_stride, src, n, channels, channels);
                    else
                        std::memcpy(bytes.data() + done * float_stride, src, n * float_stride);
                    done += n;
                    clip_position += n;
                }
                ended = ended || (mode == play_mode::once && clip_position == clip.frame_count());
                if (mode == play_mode::loop && clip.frame_count() && clip_position == clip.frame_count())
                    clip_position = 0;
                position.store(clip_position, std::memory_order_relaxed);
            }
            apply_gain(output, done);
            // A decoder failure always silences the complete output buffer.
            if (decoder_failed() && !bytes.empty())
                std::memset(output, 0, bytes.size());
            if (ended)
                mark_end(word);
            return {done, ended, discontinuity};
        }

        void quiesce_output() {
            if (voice)
                voice->suspend();
            else
                stream->stop();
        }

        bool output_failed() const {
            return voice ? voice->output_failed()
                         : stream_failed.load(std::memory_order_acquire) || stream->state() == audio_stream_state::failed;
        }

        void reset_voice() noexcept {
            if (voice)
                voice->reset();
        }

        void resume_output() {
            if (voice) {
                rethrow_failure();
                voice->resume();
                return;
            }
            try {
                stream->start();
            } catch (...) {
                stream_failed.store(true, std::memory_order_release);
                throw;
            }
        }
    private:
        player_runtime(audio_stream_format format, float gain, play_mode mode)
            : source_format(format), volume(gain), repeat(mode) {
            validate_erased_audio_format(source_format.frame);
            validate_gain(gain);
            validate_mode(mode);
            if (source_format.sample_rate <= 0)
                throw std::invalid_argument("audio player source rate must be positive");
            const sample_frame_format output_format{sample_point_formats::f32, source_format.frame.channels};
            if (output_format != source_format.frame)
                convert = select_audio_conversion(output_format, source_format.frame);
        }

        void connect_output(audio_mixer &mixer, const audio_player_config &config) {
            auto &output = audio_mixer_access::get(mixer);
            validate_pan(config.pan);
            stereo_voice = mixer.channels() == 2;
            if (!stereo_voice && config.pan != 0)
                throw std::invalid_argument("audio player pan requires a stereo mixer");
            balance.store(config.pan, std::memory_order_relaxed);
            const sample_frame_format output_format{sample_point_formats::f32, source_format.frame.channels};
            voice = std::make_unique<mixer_voice>(
                output, *this, audio_stream_format{output_format, source_format.sample_rate}, config.pan
            );
        }

        void connect_output(audio_context &context, const audio_player_output_config &config) {
            const sample_frame_format output_format{sample_point_formats::f32, source_format.frame.channels};
            stream = std::make_unique<any_output_stream>(
                context, output_format,
                output_stream_config{
                    .device = config.device,
                    .sample_rate = source_format.sample_rate,
                    .period_frames = config.period_frames
                },
                [this](any_audio_clip_view output, const audio_callback_info &) noexcept {
                    render_block(output.bytes().data(), output.frame_count());
                }
            );
        }
    };

    static std::size_t ring_capacity(std::size_t requested, int rate) {
        if (!requested)
            requested = static_cast<std::size_t>(rate);
        constexpr auto largest = std::size_t(1) << (std::numeric_limits<std::size_t>::digits - 1);
        if (requested > largest)
            throw std::length_error("audio player buffer is too large");
        return std::bit_ceil(requested);
    }

    reader_playback::reader_playback(player_runtime &player, audio_reader source, std::size_t buffer_frames)
        : player(player), reader(std::move(source)),
          capacity(ring_capacity(buffer_frames, player.source_format.sample_rate)) {
        const auto format = player.source_format;
        const sample_frame_format output_format{sample_point_formats::f32, format.frame.channels};
        ring.resize(audio_byte_count(output_format, capacity) / sizeof(float));
        scratch = std::make_unique<std::byte[]>(audio_byte_count(format.frame, scratch_frames));
        const auto period = std::chrono::duration<double>(double(capacity) / format.sample_rate / 8);
        poll_interval = (std::clamp)(
            std::chrono::duration_cast<std::chrono::milliseconds>(period),
            std::chrono::milliseconds(1), std::chrono::milliseconds(20)
        );
        if (const auto count = reader.frame_count()) {
            length.store(*count, std::memory_order_relaxed);
            length_known.store(true, std::memory_order_relaxed);
        }
        player.position.store(reader.position(), std::memory_order_relaxed);
    }

    reader_playback::~reader_playback() {
        if (worker.joinable()) {
            {
                std::lock_guard lock(command_mutex);
                worker.request_stop();
            }
            command_cv.notify_one();
            worker.join();
        }
    }

    void reader_playback::start_worker() {
        worker = std::jthread([this](std::stop_token token) { worker_main(token); });
        // A decoder failure latches failed and is rethrown by play().
        submit_command(std::nullopt, false);
    }

    std::optional<std::size_t> reader_playback::frame_count() const {
        if (!length_known.load(std::memory_order_acquire))
            return std::nullopt;
        return length.load(std::memory_order_relaxed);
    }

    source_block reader_playback::render(std::byte *output, std::size_t frames) noexcept {
        const auto mode = player.repeat.load(std::memory_order_relaxed);
        const auto channels = player.source_format.frame.channels;
        const auto float_stride = static_cast<std::size_t>(channels) * sizeof(float);
        std::size_t done = 0;
        bool ended = false;
    auto cursor = player.position.load(std::memory_order_relaxed);
    auto read = read_index.load(std::memory_order_relaxed);
    while (done < frames) {
        const auto count = frame_count();
        if (mode == play_mode::once && count && cursor >= *count) {
            ended = true;
            break;
        }
        const auto written = write_index.load(std::memory_order_acquire);
        const auto available = written - read;
        if (!available)
            break;
        const auto slot = read & (capacity - 1);
        auto n = (std::min)({frames - done, available, capacity - slot});
        if (mode == play_mode::once && count)
            n = (std::min)(n, *count - cursor);
        std::memcpy(output + done * float_stride, ring.data() + slot * channels, n * float_stride);
        done += n;
        read += n;
        if (mode == play_mode::loop && count && *count) {
            cursor %= *count;
            const auto remaining = *count - cursor;
            cursor = n >= remaining ? (n - remaining) % *count : cursor + n;
        } else {
            cursor += n;
        }
    }
    read_index.store(read, std::memory_order_release);
    player.position.store(cursor, std::memory_order_relaxed);
    const auto count = frame_count();
    if (mode == play_mode::once && count && cursor >= *count)
        ended = true;
    // Load EOF before the indices: its release publishes the last
    // write as well as the learned source length.
    if (eof.load(std::memory_order_acquire) && read == write_index.load(std::memory_order_acquire) &&
        (mode == play_mode::once || (count && !*count)))
        ended = true;
        return {done, ended, false};
    }

    void reader_playback::reset_source(std::size_t frame) {
        reader.seek(frame); // On an invalid seek the old buffer is preserved.
        read_index.store(0, std::memory_order_relaxed);
        write_index.store(0, std::memory_order_relaxed);
        eof.store(false, std::memory_order_relaxed);
        player.position.store(frame, std::memory_order_relaxed);
    }

    void reader_playback::fill_ring(std::stop_token token, bool seeking) {
        const auto channels = player.source_format.frame.channels;
        const auto native_stride = static_cast<std::size_t>(player.source_format.frame.bytes_per_frame());
        while (!token.stop_requested()) {
            {
                std::lock_guard lock(command_mutex);
                if (command_pending)
                    break;
            }
            if (!seeking && (player.transport.load(std::memory_order_acquire) & ended_bit))
                break;
            const auto written = write_index.load(std::memory_order_relaxed);
            const auto read = read_index.load(std::memory_order_acquire);
            const auto space = capacity - (written - read);
            if (!space)
                break;
            if (eof.load(std::memory_order_relaxed)) {
                const auto count = frame_count();
                if (player.repeat.load(std::memory_order_relaxed) != play_mode::loop || !count || !*count)
                    break;
                reader.seek(0);
                eof.store(false, std::memory_order_release);
            }
            const auto slot = written & (capacity - 1);
            const auto n = (std::min)({space, capacity - slot, scratch_frames});
            const auto decoded = audio_reader_access::read(reader, {scratch.get(), n * native_stride});
            auto *dst = reinterpret_cast<std::byte *>(ring.data() + slot * channels);
            if (player.convert)
                player.convert(dst, scratch.get(), decoded, channels, channels);
            else if (decoded)
                std::memcpy(dst, scratch.get(), decoded * channels * sizeof(float));
            write_index.store(written + decoded, std::memory_order_release);
            const auto count = reader.frame_count();
            if (decoded < n || (count && reader.position() == *count)) {
                if (!length_known.load(std::memory_order_relaxed)) {
                    length.store(reader.position(), std::memory_order_relaxed);
                    length_known.store(true, std::memory_order_release);
                }
                eof.store(true, std::memory_order_release);
            }
        }
    }

    void reader_playback::worker_main(std::stop_token token) noexcept {
        while (!token.stop_requested()) {
            std::optional<std::size_t> seek;
            std::size_t id = 0;
            {
                std::lock_guard lock(command_mutex);
                if (command_pending) {
                    seek = seek_command;
                    id = command_id;
                    command_pending = false;
                }
            }
            std::exception_ptr error;
            try {
                if (failed.load(std::memory_order_relaxed)) {
                    error = worker_error;
                } else {
                    if (seek) {
                        try {
                            reset_source(*seek);
                        } catch (const std::out_of_range &) {
                            // A rejected control request is recoverable.
                            error = std::current_exception();
                        }
                    }
                    if (!error)
                        fill_ring(token, seek.has_value());
                }
            } catch (...) {
                error = worker_error = std::current_exception();
                failed.store(true, std::memory_order_release);
            }
            if (id) {
                {
                    std::lock_guard lock(command_mutex);
                    command_error = error;
                    acknowledged = id;
                }
                command_cv.notify_all();
            }
            std::unique_lock lock(command_mutex);
            command_cv.wait_for(lock, poll_interval, [&] { return command_pending || token.stop_requested(); });
        }
    }

    void reader_playback::submit_command(std::optional<std::size_t> seek, bool rethrow) {
        std::unique_lock lock(command_mutex);
        seek_command = seek;
        command_pending = true;
        const auto id = ++command_id;
        command_cv.notify_one();
        command_cv.wait(lock, [&] { return acknowledged == id; });
        const auto error = command_error;
        lock.unlock();
        if (error && rethrow)
            std::rethrow_exception(error);
    }
} // namespace alia::detail

namespace alia {
    namespace {
        detail::player_runtime &require_player(const std::unique_ptr<detail::player_runtime> &runtime) {
            if (!runtime)
                throw std::logic_error("audio player has no source");
            return *runtime;
        }
    } // namespace

    audio_player::audio_player() = default;

    audio_player::audio_player(
        audio_context &context, audio_reader source, const audio_player_output_config &config, std::size_t buffer_frames
    )
        : runtime_(std::make_unique<detail::player_runtime>(context, std::move(source), config, buffer_frames)) {
    }

    audio_player::audio_player(
        audio_context &context, const_audio_clip_view clip, const audio_player_output_config &config
    )
        : runtime_(std::make_unique<detail::player_runtime>(context, clip, config)) {
    }

    audio_player::audio_player(
        audio_mixer &mixer, audio_reader source, const audio_player_config &config, std::size_t buffer_frames
    )
        : runtime_(std::make_unique<detail::player_runtime>(mixer, std::move(source), config, buffer_frames)) {
    }

    audio_player::audio_player(audio_mixer &mixer, const_audio_clip_view clip, const audio_player_config &config)
        : runtime_(std::make_unique<detail::player_runtime>(mixer, clip, config)) {
    }

    audio_player::~audio_player() = default;
    audio_player::audio_player(audio_player &&) noexcept = default;
    audio_player &audio_player::operator=(audio_player &&) noexcept = default;

    void audio_player::play() {
        auto &r = require_player(runtime_);
        r.rethrow_failure();
        const auto word = r.transport.load(std::memory_order_acquire);
        if (detail::decode_state(word) == audio_player_state::playing)
            return;
        if (r.decoder) {
            r.quiesce_output();
            const bool replay = (word & detail::ended_bit) != 0;
            r.decoder->submit_command(replay ? std::optional<std::size_t>(0) : std::nullopt);
            if (replay)
                r.reset_voice();
        } else if (word & detail::ended_bit) {
            r.pending_seek.store(0, std::memory_order_release);
        }
        r.set_state(audio_player_state::playing);
        r.resume_output();
    }

    void audio_player::pause() {
        if (!runtime_)
            return;
        auto &r = *runtime_;
        r.quiesce_output();
        if (detail::decode_state(r.transport.load(std::memory_order_acquire)) == audio_player_state::playing)
            r.set_state(audio_player_state::paused);
    }

    void audio_player::stop() {
        if (!runtime_)
            return;
        auto &r = *runtime_;
        r.quiesce_output();
        r.set_state(audio_player_state::stopped);
        r.rethrow_failure();
        if (r.decoder)
            r.decoder->submit_command(0);
        else
            r.pending_seek.store(0, std::memory_order_release);
        r.reset_voice();
    }

    void audio_player::restart() {
        auto &r = require_player(runtime_);
        r.rethrow_failure();
        if (r.decoder) {
            seek(0);
            play();
        } else {
            r.pending_seek.store(0, std::memory_order_release);
            r.set_state(audio_player_state::playing);
            r.resume_output();
        }
    }

    void audio_player::seek(std::size_t frame) {
        auto &r = require_player(runtime_);
        r.rethrow_failure();
        const auto count = r.frame_count();
        if (count && frame > *count)
            throw std::out_of_range("audio_player::seek: past end of source");
        const auto previous = detail::decode_state(r.transport.load(std::memory_order_acquire));
        if (!r.decoder) {
            r.pending_seek.store(frame, std::memory_order_release);
            r.set_state(previous);
            return;
        }
        r.quiesce_output();
        r.set_state(previous == audio_player_state::playing ? audio_player_state::paused : previous);
        try {
            r.decoder->submit_command(frame);
        } catch (const std::out_of_range &) {
            if (previous == audio_player_state::playing) {
                r.set_state(previous);
                r.resume_output();
            }
            throw;
        }
        r.reset_voice();
        if (previous == audio_player_state::playing) {
            r.set_state(previous);
            r.resume_output();
        }
    }

    void audio_player::set_gain(float gain) {
        detail::validate_gain(gain);
        require_player(runtime_).volume.store(gain, std::memory_order_relaxed);
    }

    float audio_player::gain() const {
        return runtime_ ? runtime_->volume.load(std::memory_order_relaxed) : 1.0f;
    }

    void audio_player::set_pan(float pan) {
        detail::validate_pan(pan);
        auto &r = require_player(runtime_);
        if (!r.stereo_voice)
            throw std::logic_error("audio player pan requires a stereo mixer");
        r.balance.store(pan, std::memory_order_relaxed);
        r.voice->set_pan(pan);
    }

    float audio_player::pan() const {
        return runtime_ ? runtime_->balance.load(std::memory_order_relaxed) : 0.0f;
    }

    void audio_player::set_play_mode(play_mode mode) {
        detail::validate_mode(mode);
        require_player(runtime_).repeat.store(mode, std::memory_order_relaxed);
    }

    play_mode audio_player::mode() const {
        return runtime_ ? runtime_->repeat.load(std::memory_order_relaxed) : play_mode::once;
    }

    audio_player_state audio_player::state() const {
        if (!runtime_)
            return audio_player_state::stopped;
        const auto &r = *runtime_;
        if (r.decoder_failed() || r.output_failed())
            return audio_player_state::failed;
        return detail::decode_state(r.transport.load(std::memory_order_acquire));
    }

    std::size_t audio_player::position_frames() const {
        if (!runtime_)
            return 0;
        const auto &r = *runtime_;
        const auto pending = r.pending_seek.load(std::memory_order_acquire);
        const auto position = pending != detail::no_seek ? pending : r.position.load(std::memory_order_relaxed);
        const auto count = r.frame_count();
        return count && *count ? position % *count : position;
    }

    std::optional<std::size_t> audio_player::frame_count() const {
        return runtime_ ? runtime_->frame_count() : std::nullopt;
    }

    int audio_player::sample_rate() const {
        return runtime_ ? runtime_->source_format.sample_rate : 0;
    }
} // namespace alia
