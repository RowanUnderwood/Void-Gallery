#include "util/AudioReactive.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>

#if defined(_WIN32)
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#endif

namespace it {

AudioReactive::~AudioReactive() { stop(); }

void AudioReactive::setEnabled(bool enabled) {
    if (enabled == running_.load()) return;
    if (!enabled) {
        stop();
        energy_.store(0.0f);
        beat_.store(0.0f);
        return;
    }
    stopFlag_.store(false);
    running_.store(true);
    thread_ = std::thread(&AudioReactive::loop, this);
}

void AudioReactive::stop() {
    if (!running_.load() && !thread_.joinable()) return;
    stopFlag_.store(true);
    if (thread_.joinable()) thread_.join();
    running_.store(false);
}

void AudioReactive::sample(float& energy, float& beat) {
    if (!running_.load()) {
        energy = 0.0f;
        beat = 0.0f;
        return;
    }
    energy = energy_.load();
    beat = beat_.exchange(0.0f);
}

void AudioReactive::loop() {
    float avg = 0.05f;
    float smooth = 0.0f;
    auto pushRms = [&](float rms) {
        smooth = smooth * 0.72f + std::clamp(rms * 3.5f, 0.0f, 1.0f) * 0.28f;
        energy_.store(smooth);
        if (rms > avg * 1.65f && rms > 0.06f) beat_.store(std::clamp((rms - avg) * 4.0f, 0.0f, 1.0f));
        avg = avg * 0.96f + rms * 0.04f;
    };

#if defined(_WIN32)
    static const CLSID kClsidMmDevEnum = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
    static const IID kIidMmDevEnum = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
    static const IID kIidAudioClient = {0x1CB9AD4C, 0xDBFA, 0x4C32, {0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2}};
    static const IID kIidCaptureClient = {0xC8ADBD64, 0xE71E, 0x48A0, {0xA4, 0xDE, 0x18, 0x5C, 0x39, 0x5C, 0xD3, 0x17}};
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* en = nullptr;
    IMMDevice* dev = nullptr;
    IAudioClient* client = nullptr;
    IAudioCaptureClient* cap = nullptr;
    WAVEFORMATEX* fmt = nullptr;
    if (SUCCEEDED(CoCreateInstance(kClsidMmDevEnum, nullptr, CLSCTX_ALL, kIidMmDevEnum, reinterpret_cast<void**>(&en))) &&
        SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) &&
        SUCCEEDED(dev->Activate(kIidAudioClient, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client))) &&
        SUCCEEDED(client->GetMixFormat(&fmt)) &&
        SUCCEEDED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 400000, 0, fmt, nullptr)) &&
        SUCCEEDED(client->GetService(kIidCaptureClient, reinterpret_cast<void**>(&cap))) && SUCCEEDED(client->Start())) {
        const bool isFloat = fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT ||
                             (fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE && fmt->wBitsPerSample == 32);
        while (!stopFlag_.load()) {
            Sleep(15);
            UINT32 next = 0;
            while (SUCCEEDED(cap->GetNextPacketSize(&next)) && next > 0) {
                BYTE* data = nullptr;
                UINT32 frames = 0;
                DWORD flags = 0;
                if (FAILED(cap->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
                double sum2 = 0.0;
                const UINT32 total = frames * fmt->nChannels;
                if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT) && total > 0) {
                    if (isFloat) {
                        const float* f = reinterpret_cast<const float*>(data);
                        for (UINT32 i = 0; i < total; ++i) sum2 += static_cast<double>(f[i]) * f[i];
                    } else if (fmt->wBitsPerSample == 16) {
                        const int16_t* s = reinterpret_cast<const int16_t*>(data);
                        for (UINT32 i = 0; i < total; ++i) {
                            const double v = s[i] / 32768.0;
                            sum2 += v * v;
                        }
                    }
                }
                cap->ReleaseBuffer(frames);
                pushRms(total > 0 ? static_cast<float>(std::sqrt(sum2 / total)) : 0.0f);
            }
        }
        client->Stop();
    }
    if (fmt) CoTaskMemFree(fmt);
    if (cap) cap->Release();
    if (client) client->Release();
    if (dev) dev->Release();
    if (en) en->Release();
    if (SUCCEEDED(co)) CoUninitialize();
#else
    // Linux (PipeWire / PulseAudio): stream mono 16 kHz s16le from default sink monitor if parec exists.
    FILE* pipe = popen("parec --format=s16le --channels=1 --rate=16000 --latency-msec=30 2>/dev/null", "r");
    if (!pipe) return;
    int16_t buf[320];
    while (!stopFlag_.load()) {
        const size_t n = std::fread(buf, sizeof(int16_t), 320, pipe);
        if (n == 0) break;
        double sum2 = 0.0;
        for (size_t i = 0; i < n; ++i) {
            const double v = buf[i] / 32768.0;
            sum2 += v * v;
        }
        pushRms(static_cast<float>(std::sqrt(sum2 / n)));
    }
    pclose(pipe);
#endif
}

}  // namespace it
