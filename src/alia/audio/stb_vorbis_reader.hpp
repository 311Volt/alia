#ifndef ALIA_AUDIO_STB_VORBIS_READER_HPP
#define ALIA_AUDIO_STB_VORBIS_READER_HPP
#include "audio_reader.hpp"
#include <string_view>

namespace alia::detail {
    std::unique_ptr<audio_decoder> open_vorbis(std::string_view path);
}
#endif
