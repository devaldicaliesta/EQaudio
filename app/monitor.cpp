#include "monitor.h"

#include "../engine/fft.h"
#include "../shared/product.h"

#include <audioclient.h>
#include <ks.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

constexpr std::size_t kSize = 8192;
constexpr std::size_t kBins = 96;
constexpr double kPi = 3.14159265358979323846;

struct FreeFormat {
    void operator()(WAVEFORMATEX* format) const { CoTaskMemFree(format); }
};

bool isFloat(const WAVEFORMATEX* format) {
    if (format->wBitsPerSample != 32) return false;
    if (format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return true;
    return format->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
           reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(format)->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
}

class Analyser {
public:
    explicit Analyser(double rate) : fft_(kSize), window_(kSize), ring_(kSize, 0.0), work_(kSize), low_(kBins), high_(kBins) {
        for (std::size_t i = 0; i < kSize; ++i) window_[i] = 0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i) / kSize);
        for (std::size_t i = 0; i < kBins; ++i) {
            const double half = 0.5 / (kBins - 1);
            const double centre = static_cast<double>(i) / (kBins - 1);
            low_[i] = 20.0 * std::pow(1000.0, centre - half) * kSize / rate;
            high_[i] = 20.0 * std::pow(1000.0, centre + half) * kSize / rate;
        }
    }

    void push(double sample) {
        ring_[position_] = sample;
        position_ = (position_ + 1) % kSize;
    }

    std::string bins() {
        for (std::size_t i = 0; i < kSize; ++i) work_[i] = ring_[(position_ + i) % kSize] * window_[i];
        fft_.forward(work_.data());
        std::string text;
        char buffer[16];
        for (std::size_t i = 0; i < kBins; ++i) {
            double peak = 0.0;
            const auto first = static_cast<std::size_t>(std::floor(low_[i]));
            const auto last = std::min(static_cast<std::size_t>(std::ceil(high_[i])), kSize / 2 - 1);
            if (last <= first + 2) {
                const double at = std::min((low_[i] + high_[i]) / 2.0, static_cast<double>(kSize / 2 - 2));
                const auto base = static_cast<std::size_t>(at);
                const double part = at - static_cast<double>(base);
                peak = std::abs(work_[base]) * (1.0 - part) + std::abs(work_[base + 1]) * part;
            } else {
                for (std::size_t k = first; k <= last; ++k) peak = std::max(peak, std::abs(work_[k]));
            }
            const double level = 20.0 * std::log10(std::max(peak * 4.0 / kSize, 1.0e-6));
            std::snprintf(buffer, sizeof buffer, i == 0 ? "%.1f" : ",%.1f", level);
            text += buffer;
        }
        return text;
    }

private:
    eqa::Fft fft_;
    std::vector<double> window_;
    std::vector<double> ring_;
    std::vector<std::complex<double>> work_;
    std::vector<double> low_;
    std::vector<double> high_;
    std::size_t position_ = 0;
};

}

Monitor::Monitor(Sink sink)
    : sink_(std::move(sink)), wake_(CreateEventW(nullptr, FALSE, FALSE, nullptr)), stop_(CreateEventW(nullptr, TRUE, FALSE, nullptr)),
      thread_(&Monitor::run, this) {}

Monitor::~Monitor() {
    SetEvent(stop_);
    if (thread_.joinable()) thread_.join();
    CloseHandle(wake_);
    CloseHandle(stop_);
}

void Monitor::watch(const std::wstring& guid) {
    {
        const std::lock_guard lock(mutex_);
        guid_ = guid;
    }
    ++revision_;
    SetEvent(wake_);
}

void Monitor::pause(bool paused) {
    if (paused_.exchange(paused) != paused) {
        ++revision_;
        SetEvent(wake_);
    }
}

void Monitor::reportStatus(const std::wstring& guid) {
    HANDLE mapping = OpenFileMappingW(FILE_MAP_READ, FALSE, (product::kStatusPrefix + guid).c_str());
    bool running = false;
    char text[256] = "{\"running\":false}";
    if (mapping != nullptr) {
        const void* view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(product::EngineStatus));
        if (view != nullptr) {
            const auto* status = static_cast<const product::EngineStatus*>(view);
            running = status->magic == product::kStatusMagic && GetTickCount64() - status->heartbeat.load() < 1500;
            if (running) {
                const double gain = std::max(static_cast<double>(status->limiterGain.load()), 1.0e-6);
                std::snprintf(text, sizeof text, "{\"running\":true,\"sampleRate\":%u,\"channels\":%u,\"hash\":\"%llu\",\"limiter\":%.2f,\"load\":%.5f}",
                              status->sampleRate.load(), status->channels.load(), static_cast<unsigned long long>(status->configHash.load()),
                              20.0 * std::log10(gain), static_cast<double>(status->load.load()));
            }
            UnmapViewOfFile(view);
        }
        CloseHandle(mapping);
    }
    sink_("status", text);
}

bool Monitor::capture(const std::wstring& guid) {
    const unsigned revision = revision_;
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> device;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> reader;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)))) return false;
    if (FAILED(enumerator->GetDevice((L"{0.0.0.00000000}." + guid).c_str(), &device))) return false;
    if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client))) return false;
    WAVEFORMATEX* raw = nullptr;
    if (FAILED(client->GetMixFormat(&raw)) || raw == nullptr) return false;
    const std::unique_ptr<WAVEFORMATEX, FreeFormat> format(raw);
    if (!isFloat(format.get()) || format->nChannels == 0) return false;
    if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 2000000, 0, format.get(), nullptr))) return false;
    if (FAILED(client->GetService(IID_PPV_ARGS(&reader))) || FAILED(client->Start())) return false;

    Analyser analyser(format->nSamplesPerSec);
    const unsigned channels = format->nChannels;
    const unsigned used = std::min(channels, 2u);
    ULONGLONG lastFrame = 0;
    ULONGLONG lastStatus = 0;
    ULONGLONG lastSound = 0;
    bool healthy = true;
    while (healthy && revision == revision_) {
        HANDLE handles[] = {stop_, wake_};
        if (WaitForMultipleObjects(2, handles, FALSE, 15) == WAIT_OBJECT_0) break;
        const ULONGLONG now = GetTickCount64();
        UINT32 packet = 0;
        healthy = SUCCEEDED(reader->GetNextPacketSize(&packet));
        while (healthy && packet > 0) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            if (FAILED(reader->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) {
                healthy = false;
                break;
            }
            const auto* samples = reinterpret_cast<const float*>(data);
            const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0;
            for (UINT32 n = 0; n < frames; ++n) {
                double sum = 0.0;
                if (!silent) {
                    for (unsigned c = 0; c < used; ++c) sum += samples[n * channels + c];
                }
                analyser.push(sum / used);
            }
            if (!silent) lastSound = now;
            reader->ReleaseBuffer(frames);
            healthy = SUCCEEDED(reader->GetNextPacketSize(&packet));
        }
        if (now - lastFrame >= 33 && now - lastSound < 1500) {
            if (now - lastSound > 80) {
                for (std::size_t i = 0; i < format->nSamplesPerSec / 30; ++i) analyser.push(0.0);
            }
            lastFrame = now;
            sink_("spectrum", analyser.bins());
        }
        if (now - lastStatus >= 400) {
            lastStatus = now;
            reportStatus(guid);
        }
    }
    client->Stop();
    return true;
}

void Monitor::run() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    for (;;) {
        std::wstring guid;
        {
            const std::lock_guard lock(mutex_);
            guid = guid_;
        }
        if (!guid.empty() && !paused_) capture(guid);
        HANDLE handles[] = {stop_, wake_};
        if (WaitForMultipleObjects(2, handles, FALSE, guid.empty() || paused_ ? INFINITE : 700) == WAIT_OBJECT_0) break;
    }
    CoUninitialize();
}
