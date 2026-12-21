#ifndef ALIA_AUDIO_DR_AUDIO_READERS_HPP
#define ALIA_AUDIO_DR_AUDIO_READERS_HPP
#include "audio_reader.hpp"
#include <string_view>

namespace alia::detail {
    std::unique_ptr<audio_decoder> open_wav(std::string_view path);
    std::unique_ptr<audio_decoder> open_flac(std::string_view path);
    std::unique_ptr<audio_decoder> open_mp3(std::string_view path);
}
#endif
