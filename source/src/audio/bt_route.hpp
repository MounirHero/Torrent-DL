#pragma once
// v9.74: "audio only on the Bluetooth headset". The UI thread sets these; the audio output thread reads them.
#include <atomic>
namespace hui::audio
{
inline std::atomic<bool> g_bt_route{false};   // send the mixer output to the headset helper and mute the TV
inline std::atomic<int> g_bt_delay_ms{0};     // A2DP latency the video must wait for (0 when the headset is not the output)
} // namespace hui::audio
