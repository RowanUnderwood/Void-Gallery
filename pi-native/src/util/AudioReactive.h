#pragma once
// Optional lightweight system audio loopback energy & beat detector (WASAPI loopback on Windows,
// parec monitor on Linux). Zero threads or overhead when disabled.

#include <atomic>
#include <thread>

namespace it {

class AudioReactive {
public:
    AudioReactive() = default;
    ~AudioReactive();

    void setEnabled(bool enabled);
    // Returns smoothed energy [0..1] and transient beat impulse [0..1].
    void sample(float& energy, float& beat);

private:
    void loop();
    void stop();

    std::atomic<bool> running_{false};
    std::atomic<bool> stopFlag_{false};
    std::atomic<float> energy_{0.0f};
    std::atomic<float> beat_{0.0f};
    std::thread thread_;
};

}  // namespace it
