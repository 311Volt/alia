#ifndef ALIA_AUDIO_AUDIO_CODEC_FILE_HPP
#define ALIA_AUDIO_AUDIO_CODEC_FILE_HPP

#include "audio_reader.hpp"
#include <cstdio>
#include <string>
#include <string_view>

namespace alia::detail {
    // The extension excludes its leading dot.
    std::string audio_file_extension(std::string_view path);
    std::FILE *open_audio_stdio_file(std::string_view path);

    std::unique_ptr<audio_decoder> open_wav(std::string_view path);
    std::unique_ptr<audio_decoder> open_flac(std::string_view path);
    std::unique_ptr<audio_decoder> open_mp3(std::string_view path);
    void write_wav(const_audio_clip_view clip, std::string_view path);
} // namespace alia::detail
#endif
