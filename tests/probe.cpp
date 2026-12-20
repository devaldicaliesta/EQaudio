#include <windows.h>
#include <audioclient.h>
#include <ks.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr std::array<double, 12> kTones = {41.0, 67.0, 127.0, 233.0, 503.0, 1009.0, 2003.0, 2903.0, 4703.0, 7901.0, 11503.0, 15013.0};
constexpr double kLevel = 0.02;

[[noreturn]] void fail(const char* step, HRESULT result) {
    std::fprintf(stderr, "probe: %s failed 0x%08lX\n", step, static_cast<unsigned long>(result));
    std::exit(1);
}

void require(HRESULT result, const char* step) {
    if (FAILED(result)) fail(step, result);
}

bool isFloat(const WAVEFORMATEX* format) {
    if (format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return format->wBitsPerSample == 32;
    return format->wFormatTag == WAVE_FORMAT_EXTENSIBLE && format->wBitsPerSample == 32 &&
           reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(format)->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
}

void report(const std::vector<float>& samples, double rate) {
    std::printf("{");
    for (std::size_t t = 0; t < kTones.size(); ++t) {
        double re = 0.0, im = 0.0, weight = 0.0;
        const auto count = static_cast<double>(samples.size());
        for (std::size_t n = 0; n < samples.size(); ++n) {
            const double w = 0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(n) / count);
            const double phase = 2.0 * kPi * kTones[t] * static_cast<double>(n) / rate;
            re += samples[n] * w * std::cos(phase);
            im += samples[n] * w * std::sin(phase);
            weight += w;
        }
        const double level = 2.0 * std::sqrt(re * re + im * im) / std::max(weight, 1.0);
        std::printf("%s\"%.0f\":%.3f", t == 0 ? "" : ",", kTones[t], 20.0 * std::log10(std::max(level, 1.0e-9) / kLevel));
    }
    std::printf("}\n");
    std::fflush(stdout);
}

}

int wmain(int argc, wchar_t** argv) {
    if (argc < 4) {
        std::puts("eqaudio-probe {render-guid} {capture-guid}|loopback seconds");
        return 2;
    }
    require(CoInitializeEx(nullptr, COINIT_MULTITHREADED), "com");
    const std::wstring renderId = std::wstring(L"{0.0.0.00000000}.") + argv[1];
    const bool loopback = std::wstring(argv[2]) == L"loopback";
    const std::wstring captureId = loopback ? renderId : std::wstring(L"{0.0.1.00000000}.") + argv[2];
    const int seconds = _wtoi(argv[3]);

    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> renderDevice, captureDevice;
    require(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)), "enumerator");
    require(enumerator->GetDevice(renderId.c_str(), &renderDevice), "render device");
    require(enumerator->GetDevice(captureId.c_str(), &captureDevice), "capture device");

    ComPtr<IAudioClient> render, capture;
    WAVEFORMATEX* renderFormat = nullptr;
    WAVEFORMATEX* captureFormat = nullptr;
    require(captureDevice->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &capture), "activate capture");
    require(capture->GetMixFormat(&captureFormat), "capture format");
    require(renderDevice->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &render), "activate render");
    require(render->GetMixFormat(&renderFormat), "render format");
    if (!isFloat(renderFormat) || !isFloat(captureFormat)) fail("float mix format", E_FAIL);
    require(render->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 2000000, 0, renderFormat, nullptr), "render start");
    require(capture->Initialize(AUDCLNT_SHAREMODE_SHARED, loopback ? AUDCLNT_STREAMFLAGS_LOOPBACK : 0, 5000000, 0, captureFormat, nullptr), "capture start");

    ComPtr<IAudioRenderClient> output;
    ComPtr<IAudioCaptureClient> input;
    require(render->GetService(IID_PPV_ARGS(&output)), "render service");
    require(capture->GetService(IID_PPV_ARGS(&input)), "capture service");
    UINT32 size = 0;
    require(render->GetBufferSize(&size), "buffer size");

    std::uint64_t clock = 0;
    const auto fill = [&] {
        UINT32 padding = 0;
        require(render->GetCurrentPadding(&padding), "padding");
        const UINT32 frames = size - padding;
        if (frames == 0) return;
        BYTE* data = nullptr;
        require(output->GetBuffer(frames, &data), "render buffer");
        auto* samples = reinterpret_cast<float*>(data);
        for (UINT32 n = 0; n < frames; ++n, ++clock) {
            double value = 0.0;
            for (std::size_t t = 0; t < kTones.size(); ++t) {
                value += std::sin(2.0 * kPi * kTones[t] * static_cast<double>(clock) / renderFormat->nSamplesPerSec + static_cast<double>(t * t));
            }
            for (unsigned c = 0; c < renderFormat->nChannels; ++c) samples[n * renderFormat->nChannels + c] = static_cast<float>(value * kLevel);
        }
        require(output->ReleaseBuffer(frames, 0), "render release");
    };

    fill();
    require(capture->Start(), "capture run");
    require(render->Start(), "render run");
    std::fprintf(stderr, "render %lu Hz %u ch, capture %lu Hz %u ch\n", renderFormat->nSamplesPerSec, renderFormat->nChannels, captureFormat->nSamplesPerSec,
                 captureFormat->nChannels);

    std::vector<float> window;
    const std::size_t windowSize = captureFormat->nSamplesPerSec;
    std::size_t skip = windowSize / 2;
    int reported = 0;
    const ULONGLONG deadline = GetTickCount64() + static_cast<ULONGLONG>(seconds) * 1000 + 8000;
    while (reported < seconds && GetTickCount64() < deadline) {
        Sleep(10);
        fill();
        UINT32 packet = 0;
        require(input->GetNextPacketSize(&packet), "packet");
        while (packet > 0) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            require(input->GetBuffer(&data, &frames, &flags, nullptr, nullptr), "capture buffer");
            const auto* samples = reinterpret_cast<const float*>(data);
            for (UINT32 n = 0; n < frames; ++n) {
                if (skip > 0) {
                    --skip;
                    continue;
                }
                window.push_back((flags & AUDCLNT_BUFFERFLAGS_SILENT) ? 0.0f : samples[n * captureFormat->nChannels]);
                if (window.size() == windowSize) {
                    report(window, captureFormat->nSamplesPerSec);
                    window.clear();
                    ++reported;
                }
            }
            require(input->ReleaseBuffer(frames), "capture release");
            require(input->GetNextPacketSize(&packet), "packet");
        }
    }
    render->Stop();
    capture->Stop();
    return reported == seconds ? 0 : 3;
}
