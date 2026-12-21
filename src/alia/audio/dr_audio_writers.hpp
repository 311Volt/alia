#ifndef ALIA_AUDIO_DR_AUDIO_WRITERS_HPP
#define ALIA_AUDIO_DR_AUDIO_WRITERS_HPP
#include "audio_clip.hpp"
#include <string_view>

namespace alia::detail {
    void write_wav(const_audio_clip_view clip, std::string_view path);
}
#endif
