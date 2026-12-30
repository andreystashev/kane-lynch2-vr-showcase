#pragma once
#include <cstdint>

// Bits 19..30 of the existing gameplay snapshot. Each hand has its own
// four-bit sequence number and the latest two-bit cue. A missed frame does
// not replay old taps and an older host can simply ignore the upper bits.
namespace InventoryFeedback {
enum class Cue : unsigned { Silent, Shoulder, Draw, Stow };
struct Pulse {
    unsigned milliseconds = 0;
    float amplitude = 0;
};
constexpr Pulse Pattern(Cue cue) {
    switch (cue) {
    case Cue::Shoulder:
        return {20, .18f};
    case Cue::Draw:
        return {32, .34f};
    case Cue::Stow:
        return {44, .46f};
    default:
        return {};
    }
}
constexpr unsigned Shift(unsigned hand) {
    return 19 + 6 * hand;
}
constexpr unsigned Mask = 63;
struct Signals {
    std::uint32_t bits = 0;
    void Emit(unsigned hand, Cue cue) {
        if (hand > 1 || cue == Cue::Silent)
            return;
        const unsigned shift = Shift(hand);
        const auto next = (((bits >> shift) + 4) & (Mask & ~3u)) | unsigned(cue);
        bits = (bits & ~(Mask << shift)) | (next << shift);
    }
};
// One non-positional cue per confirmed event. A failed Play may retry
// briefly, without replaying an old pickup after a pause.
struct SoundEvent {
    std::uint32_t played = 0, attempted = 0;
    template <class Play> void Update(std::uint32_t tick, std::uint32_t now, Play play) {
        if (!tick || tick == played || now - tick > 450 || (attempted && now - attempted < 40))
            return;
        attempted = now;
        if (play()) played = tick;
    }
};
struct Reader {
    bool synced = false;
    std::uint32_t last = 0;
    std::uint32_t tap[2]{};
    unsigned tapped = 0;

    template <class Send> void Update(std::uint32_t flags, std::uint32_t now, unsigned connected, Send send) {
        if (synced) {
            for (unsigned h = 0; h < 2; ++h) {
                if (!(connected & (1u << h)) || !(((last ^ flags) >> Shift(h)) & Mask))
                    continue;
                const auto cue = Cue((flags >> Shift(h)) & 3);
                if (cue == Cue::Silent)
                    continue;
                // Don't buzz repeatedly on the boundary of the shoulder volume.
                if (cue == Cue::Shoulder && (tapped & (1u << h)) && now - tap[h] < 150)
                    continue;
                send(h, Pattern(cue));
                tap[h] = now;
                tapped |= 1u << h;
            }
        }
        synced = true;
        last = flags;
    }
};
} // namespace InventoryFeedback
