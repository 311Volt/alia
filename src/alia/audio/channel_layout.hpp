#ifndef ALIA_AUDIO_CHANNEL_LAYOUT_HPP
#define ALIA_AUDIO_CHANNEL_LAYOUT_HPP

#include <array>
#include <cstdint>
#include <span>

namespace alia::detail {
    // Declaration order is SMPTE channel order, and each value is the position's
    // bit number in a WAVEFORMATEXTENSIBLE channel mask.
    enum class speaker : std::uint8_t {
        front_left,
        front_right,
        front_center,
        lfe,
        back_left,
        back_right,
        back_center = 8,
        side_left,
        side_right
    };

    // Row N - 1 holds the N-channel layout in its first N entries.
    inline constexpr std::array<std::array<speaker, 8>, 8> channel_layouts = [] {
        using enum speaker;
        return std::array<std::array<speaker, 8>, 8>{{
            {front_center},
            {front_left, front_right},
            {front_left, front_right, front_center},
            {front_left, front_right, back_left, back_right},
            {front_left, front_right, front_center, back_left, back_right},
            {front_left, front_right, front_center, lfe, back_left, back_right},
            {front_left, front_right, front_center, lfe, back_center, side_left, side_right},
            {front_left, front_right, front_center, lfe, back_left, back_right, side_left, side_right},
        }};
    }();

    // The speaker of each channel in frame order. Empty for counts outside 1..8,
    // which have no defined layout.
    constexpr std::span<const speaker> channel_layout(int channels) noexcept {
        if (channels < 1 || channels > 8)
            return {};
        return std::span(channel_layouts[channels - 1]).first(static_cast<std::size_t>(channels));
    }

    constexpr std::uint32_t speaker_bit(speaker position) noexcept {
        return std::uint32_t{1} << static_cast<unsigned>(position);
    }

    // The WAVEFORMATEXTENSIBLE mask of channel_layout(channels), or 0.
    constexpr std::uint32_t channel_mask(int channels) noexcept {
        std::uint32_t mask = 0;
        for (const auto position : channel_layout(channels))
            mask |= speaker_bit(position);
        return mask;
    }

    // Whether a file declaring `mask` already holds its channels in
    // channel_layout(channels) order.
    constexpr bool channel_mask_matches(int channels, std::uint32_t mask) noexcept {
        // A zero mask declares no positions, and a lone channel plays the same
        // wherever it is declared.
        const auto expected = channel_mask(channels);
        if (!mask || !expected || channels == 1 || mask == expected)
            return true;
        // Quad, 5.0 and 5.1 are also commonly declared with the side pair in
        // place of the back pair, which leaves the channel order unchanged.
        using enum speaker;
        const auto back = speaker_bit(back_left) | speaker_bit(back_right);
        const auto side = speaker_bit(side_left) | speaker_bit(side_right);
        return channels >= 4 && channels <= 6 && mask == ((expected & ~back) | side);
    }

    static_assert(channel_mask(6) == 0x3f && channel_mask(7) == 0x70f && channel_mask(8) == 0x63f);
} // namespace alia::detail
#endif
