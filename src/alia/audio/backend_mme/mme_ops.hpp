#ifndef ALIA_AUDIO_MME_OPS_HPP
#define ALIA_AUDIO_MME_OPS_HPP

#ifdef ALIA_COMPILE_AUDIO_BACKEND_MME
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#include <mmreg.h>

#include "../audio_backend_interface.hpp"
#include "../windows_audio_worker.hpp"
#include <array>
#include <atomic>
#include <memory>
#include <utility>

namespace alia::detail {
    struct mme_context : audio_context_handle {};

    struct mme_stream : audio_stream_handle {
        audio_direction direction{};
        audio_stream_properties properties{};
        HWAVEOUT output = nullptr;
        HWAVEIN input = nullptr;
        void *user = nullptr;
        audio_render_fn render = nullptr;
        audio_capture_fn capture = nullptr;
        // Headers and their data stay at fixed addresses until unprepared.
        static constexpr std::size_t buffer_count = 4;
        std::array<WAVEHDR, buffer_count> headers{};
        std::unique_ptr<std::byte[]> data;
        windows_audio_worker worker;
        std::atomic<audio_stream_state> state{audio_stream_state::stopped};
        std::atomic<std::int64_t> position{0};
        ~mme_stream();
    };

    inline mme_context *as_mme_context(audio_context_handle *p) {
        return static_cast<mme_context *>(p);
    }

    inline mme_stream *as_mme_stream(audio_stream_handle *p) {
        return static_cast<mme_stream *>(p);
    }

    inline const mme_stream *as_mme_stream(const audio_stream_handle *p) {
        return static_cast<const mme_stream *>(p);
    }

    bool mme_device_id(audio_direction, std::string_view, UINT &);
    bool mme_wave_format(const audio_stream_format &, WAVEFORMATEXTENSIBLE &);
    std::vector<audio_device_info> mme_enumerate_devices(audio_context_handle *, audio_direction, audio_device_scope);
    audio_stream_handle *mme_create_output(audio_context_handle *, const audio_stream_desc &, audio_render_fn);
    audio_stream_handle *mme_create_input(audio_context_handle *, const audio_stream_desc &, audio_capture_fn);
    void mme_destroy_stream(audio_stream_handle *);
    audio_stream_properties mme_properties(const audio_stream_handle *);
    bool mme_start(audio_stream_handle *);
    void mme_stop(audio_stream_handle *);
    audio_stream_state mme_state(const audio_stream_handle *);
    std::int64_t mme_position(const audio_stream_handle *);
} // namespace alia::detail
#endif
#endif
