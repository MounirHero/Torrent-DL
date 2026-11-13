// PS Play v1.004 - the refresh rate the TV actually accepted (60 or 120 Hz), shared by main.cpp and the app.
// main.cpp stores it after the first frame is presented; the video player paces frame generation on it.
#pragma once
#include <atomic>
namespace psplay
{
inline std::atomic<int> &display_hz()
{
    static std::atomic<int> hz{60};
    return hz;
}
} // namespace psplay
