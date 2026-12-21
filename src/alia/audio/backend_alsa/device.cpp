#include "alsa_ops.hpp"
#ifdef ALIA_COMPILE_AUDIO_BACKEND_ALSA
#include "../channel_layout.hpp"
#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <limits>
#include <system_error>

namespace alia::detail {
    namespace {
        struct free_memory {
            void operator()(void *p) const noexcept {
                std::free(p);
            }
        };

        struct free_hints {
            void operator()(void **p) const noexcept {
                if (p)
                    snd_device_name_free_hint(p);
            }
        };

        using hint_text = std::unique_ptr<char, free_memory>;

        unsigned alsa_position_of(speaker position) {
            switch (position) {
            case speaker::front_left:   return SND_CHMAP_FL;
            case speaker::front_right:  return SND_CHMAP_FR;
            case speaker::front_center: return SND_CHMAP_FC;
            case speaker::lfe:          return SND_CHMAP_LFE;
            case speaker::back_left:    return SND_CHMAP_RL;
            case speaker::back_right:   return SND_CHMAP_RR;
            case speaker::back_center:  return SND_CHMAP_RC;
            case speaker::side_left:    return SND_CHMAP_SL;
            case speaker::side_right:   return SND_CHMAP_SR;
            }
            return SND_CHMAP_UNKNOWN;
        }

        audio_stream_format preferred_format(audio_direction direction, std::string_view id) {
            alsa_pcm_ptr pcm;
            if (alsa_open(direction, id, pcm) < 0)
                return {};
            snd_pcm_hw_params_t *params;
            snd_pcm_hw_params_alloca(&params);
            using namespace sample_point_formats;
            for (auto point : {f32, s16, s32, u8, s8, u16, u32, f64}) {
                unsigned channels = direction == audio_direction::output ? 2 : 1;
                unsigned rate = 48000;
                int dir = 0;
                if (snd_pcm_hw_params_any(pcm.get(), params) < 0 ||
                    snd_pcm_hw_params_set_access(pcm.get(), params, SND_PCM_ACCESS_RW_INTERLEAVED) < 0 ||
                    snd_pcm_hw_params_set_format(pcm.get(), params, alsa_point_format(point)) < 0 ||
                    snd_pcm_hw_params_set_channels_near(pcm.get(), params, &channels) < 0 || channels == 0 ||
                    channels > 8 || snd_pcm_hw_params_set_rate_near(pcm.get(), params, &rate, &dir) < 0 || !rate ||
                    rate > unsigned((std::numeric_limits<int>::max)()))
                    continue;
                audio_stream_properties properties;
                snd_pcm_uframes_t capacity = 0;
                std::array<unsigned, 8> map{};
                const audio_stream_format format{{point, static_cast<int>(channels)}, static_cast<int>(rate)};
                if (alsa_configure(pcm.get(), format, 0, properties, capacity) &&
                    alsa_channel_map(pcm.get(), format.frame.channels, map) &&
                    snd_pcm_poll_descriptors_count(pcm.get()) > 0)
                    return format;
                snd_pcm_hw_free(pcm.get());
            }
            return {};
        }
    } // namespace

    snd_pcm_format_t alsa_point_format(sample_point_format point) {
        using namespace sample_point_formats;
        if (point == u8)
            return SND_PCM_FORMAT_U8;
        if (point == s8)
            return SND_PCM_FORMAT_S8;
        if (point == u16)
            return SND_PCM_FORMAT_U16;
        if (point == s16)
            return SND_PCM_FORMAT_S16;
        if (point == u32)
            return SND_PCM_FORMAT_U32;
        if (point == s32)
            return SND_PCM_FORMAT_S32;
        if (point == f32)
            return SND_PCM_FORMAT_FLOAT;
        if (point == f64)
            return SND_PCM_FORMAT_FLOAT64;
        return SND_PCM_FORMAT_UNKNOWN;
    }

    int alsa_open(audio_direction direction, std::string_view id, alsa_pcm_ptr &pcm) {
        if (id.find('\0') != std::string_view::npos)
            return -EINVAL;
        const std::string name(id.empty() ? "default" : id);
        snd_pcm_t *raw = nullptr;
        const auto status = snd_pcm_open(
            &raw, name.c_str(),
            direction == audio_direction::output ? SND_PCM_STREAM_PLAYBACK : SND_PCM_STREAM_CAPTURE,
            SND_PCM_NONBLOCK
        );
        if (status >= 0)
            pcm.reset(raw);
        return status;
    }

    void alsa_check(int status, const char *operation) {
        if (status < 0)
            throw std::system_error(-status, std::generic_category(), operation);
    }

    bool alsa_configure(
        snd_pcm_t *pcm, const audio_stream_format &format, int period_hint, audio_stream_properties &properties,
        snd_pcm_uframes_t &capacity
    ) {
        const auto point = alsa_point_format(format.frame.point);
        if (point == SND_PCM_FORMAT_UNKNOWN || format.sample_rate <= 0 || format.frame.channels <= 0 ||
            format.frame.channels > 8)
            return false;
        if (period_hint < 0)
            throw std::invalid_argument("invalid ALSA stream period");
        auto accepts = [](int status, const char *operation) {
            if (status == -EINVAL || status == -ENOTSUP)
                return false;
            alsa_check(status, operation);
            return true;
        };
        snd_pcm_hw_params_t *hw;
        snd_pcm_hw_params_alloca(&hw);
        alsa_check(snd_pcm_hw_params_any(pcm, hw), "ALSA hardware parameter lookup");
        if (!accepts(snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED), "ALSA access mode setup") ||
            !accepts(snd_pcm_hw_params_set_format(pcm, hw, point), "ALSA sample format setup") ||
            !accepts(
                snd_pcm_hw_params_set_channels(pcm, hw, static_cast<unsigned>(format.frame.channels)),
                "ALSA channel count setup"
            ) ||
            !accepts(
                snd_pcm_hw_params_set_rate(pcm, hw, static_cast<unsigned>(format.sample_rate), 0),
                "ALSA sample rate setup"
            ))
            return false;
        snd_pcm_uframes_t period = period_hint ? period_hint : (std::max)(1, format.sample_rate / 100);
        int dir = 0;
        if (!accepts(snd_pcm_hw_params_set_period_size_near(pcm, hw, &period, &dir), "ALSA period setup") || !period ||
            period > static_cast<snd_pcm_uframes_t>((std::numeric_limits<int>::max)()))
            return false;
        capacity = static_cast<snd_pcm_uframes_t>(
            (std::min)(std::uint64_t(period) * 4, std::uint64_t((std::numeric_limits<int>::max)()))
        );
        if (!accepts(snd_pcm_hw_params_set_buffer_size_near(pcm, hw, &capacity), "ALSA buffer size setup") ||
            !accepts(snd_pcm_hw_params(pcm, hw), "ALSA hardware configuration"))
            return false;
        alsa_check(snd_pcm_get_params(pcm, &capacity, &period), "ALSA buffer properties lookup");
        if (!period || capacity < period ||
            capacity > static_cast<snd_pcm_uframes_t>((std::numeric_limits<int>::max)()))
            throw std::system_error(EIO, std::generic_category(), "ALSA returned invalid buffer properties");
        // Only the period and buffer size may be negotiated. Check the final
        // configuration explicitly; never accept a nearest rate or encoding.
        unsigned rate = 0, channels = 0;
        snd_pcm_format_t actual;
        alsa_check(snd_pcm_hw_params_current(pcm, hw), "ALSA hardware properties lookup");
        alsa_check(snd_pcm_hw_params_get_format(hw, &actual), "ALSA sample format lookup");
        alsa_check(snd_pcm_hw_params_get_channels(hw, &channels), "ALSA channel count lookup");
        alsa_check(snd_pcm_hw_params_get_rate(hw, &rate, &dir), "ALSA sample rate lookup");
        if (actual != point || channels != static_cast<unsigned>(format.frame.channels) ||
            rate != static_cast<unsigned>(format.sample_rate) || dir != 0)
            return false;
        snd_pcm_sw_params_t *sw;
        snd_pcm_sw_params_alloca(&sw);
        snd_pcm_uframes_t boundary = 0;
        alsa_check(snd_pcm_sw_params_current(pcm, sw), "ALSA software parameter lookup");
        alsa_check(snd_pcm_sw_params_get_boundary(sw, &boundary), "ALSA buffer boundary lookup");
        alsa_check(snd_pcm_sw_params_set_avail_min(pcm, sw, period), "ALSA wake threshold setup");
        alsa_check(snd_pcm_sw_params_set_start_threshold(pcm, sw, boundary), "ALSA start threshold setup");
        alsa_check(snd_pcm_sw_params_set_stop_threshold(pcm, sw, capacity), "ALSA stop threshold setup");
        alsa_check(snd_pcm_sw_params(pcm, sw), "ALSA software configuration");
        properties = {
            format, static_cast<int>(period), static_cast<int>(period), double(capacity) / format.sample_rate
        };
        return true;
    }

    bool alsa_channel_map(snd_pcm_t *pcm, int channels, std::array<unsigned, 8> &mapping) {
        for (int i = 0; i < channels; ++i)
            mapping[i] = static_cast<unsigned>(i);
        std::unique_ptr<snd_pcm_chmap_t, free_memory> map(snd_pcm_get_chmap(pcm));
        // Mono/stereo ordering is unambiguous on older drivers without maps.
        // Surround requires reported positions so we can preserve WAVE order.
        if (!map)
            return channels <= 2;
        if (map->channels != static_cast<unsigned>(channels))
            return false;
        if (channels == 1)
            return true;
        const auto layout = channel_layout(channels);
        for (int i = 0; i < channels; ++i) {
            const auto desired = alsa_position_of(layout[i]);
            bool found = false;
            for (int j = 0; j < channels; ++j)
                if (map->pos[j] == desired) {
                    mapping[i] = static_cast<unsigned>(j);
                    found = true;
                    break;
                }
            if (!found)
                return false;
        }
        return true;
    }

    std::vector<audio_device_info>
    alsa_enumerate_devices(audio_context_handle *, audio_direction direction, audio_device_scope scope) {
        std::vector<audio_device_info> result;
        auto add = [&](std::string id, std::string name) {
            if (id.empty() || id == "null" ||
                std::any_of(result.begin(), result.end(), [&](const auto &d) { return d.id == id; }))
                return;
            audio_stream_format preferred;
            try {
                preferred = preferred_format(direction, id);
            } catch (const std::system_error &) {
                return; // Endpoint disappeared or could not be configured.
            }
            if (!preferred.sample_rate)
                return;
            std::replace(name.begin(), name.end(), '\n', ' ');
            const bool is_default = id == "default";
            result.push_back({std::move(id), std::move(name), is_default, preferred});
        };
        add("default", direction == audio_direction::output ? "Default ALSA playback" : "Default ALSA capture");
        if (scope == audio_device_scope::default_only)
            return result;
        void **raw = nullptr;
        if (snd_device_name_hint(-1, "pcm", &raw) < 0)
            return result;
        std::unique_ptr<void *, free_hints> hints(raw);
        if (!raw)
            return result;
        for (auto hint = raw; *hint; ++hint) {
            hint_text name(snd_device_name_get_hint(*hint, "NAME"));
            hint_text description(snd_device_name_get_hint(*hint, "DESC"));
            hint_text io(snd_device_name_get_hint(*hint, "IOID"));
            if (!name ||
                (io && std::string_view(io.get()) != (direction == audio_direction::output ? "Output" : "Input")))
                continue;
            add(name.get(), description ? description.get() : name.get());
        }
        return result;
    }
} // namespace alia::detail
#endif
