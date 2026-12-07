#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>

class Panel {
public:
    static constexpr int Width = 792;
    static constexpr int Height = 272;
    static constexpr int RowBytes = Width / 8;
    static constexpr size_t FrameBytes = RowBytes * Height;

    enum class FullMode { Regular, Fast };

    bool begin();
    bool full(const uint8_t* frame, FullMode mode);
    bool partial(const uint8_t* frame, const uint8_t* previous);

private:
    struct Rows {
        int begin{Height};
        int end{};
        bool changed() const { return begin < end; }
    };

    static bool idle(uint32_t timeoutMs);
    static bool resetController();
    static bool loadFastWaveform();
    static void loadBalancedPartialWaveform();
    static void send(uint8_t command, std::initializer_list<uint8_t> data = {});
    static void writeRows(bool left, uint8_t command, Rows rows, const uint8_t* frame);
    static Rows changedRows(bool left, const uint8_t* frame, const uint8_t* previous);
    static bool activate(uint8_t sequence);
};
