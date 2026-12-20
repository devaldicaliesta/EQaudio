#include "../shared/product.h"

#include <windows.h>
#include <audioenginebaseapo.h>
#include <ks.h>
#include <ksmedia.h>
#include <propsys.h>
#include <wrl/client.h>

#include <cmath>
#include <cstdio>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

int failures = 0;

void check(bool ok, const char* name) {
    if (!ok) ++failures;
    std::printf("%s%s\n", ok ? "ok    " : "FAIL  ", name);
}

class MediaType final : public IAudioMediaType {
public:
    MediaType(DWORD channels, float rate, GUID type, DWORD bytes) {
        format_.guidFormatType = type;
        format_.dwSamplesPerFrame = channels;
        format_.dwBytesPerSampleContainer = bytes;
        format_.dwValidBitsPerSample = bytes * 8;
        format_.fFramesPerSecond = rate;
        format_.dwChannelMask = channels == 2 ? 3 : 0;
    }
    STDMETHODIMP QueryInterface(REFIID iid, void** object) override {
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IAudioMediaType)) {
            *object = this;
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++references; }
    STDMETHODIMP_(ULONG) Release() override { return --references; }
    STDMETHODIMP IsCompressedFormat(BOOL* compressed) override {
        *compressed = FALSE;
        return S_OK;
    }
    STDMETHODIMP IsEqual(IAudioMediaType*, DWORD* flags) override {
        *flags = 0;
        return S_OK;
    }
    STDMETHODIMP_(const WAVEFORMATEX*) GetAudioFormat() override { return nullptr; }
    STDMETHODIMP GetUncompressedAudioFormat(UNCOMPRESSEDAUDIOFORMAT* format) override {
        *format = format_;
        return S_OK;
    }
    ULONG references = 1;

private:
    UNCOMPRESSEDAUDIOFORMAT format_{};
};

class Outer final : public IUnknown {
public:
    STDMETHODIMP QueryInterface(REFIID iid, void** object) override {
        if (iid == __uuidof(IUnknown)) {
            *object = this;
            AddRef();
            return S_OK;
        }
        return inner->QueryInterface(iid, object);
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++references; }
    STDMETHODIMP_(ULONG) Release() override { return --references; }
    ULONG references = 1;
    ComPtr<IUnknown> inner;
};

}

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) return 2;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    HMODULE module = LoadLibraryW(argv[1]);
    check(module != nullptr, "engine library loads");
    if (module == nullptr) return 1;
    using GetClass = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, void**);
    using CanUnload = HRESULT(STDAPICALLTYPE*)();
    const auto getClass = reinterpret_cast<GetClass>(GetProcAddress(module, "DllGetClassObject"));
    const auto canUnload = reinterpret_cast<CanUnload>(GetProcAddress(module, "DllCanUnloadNow"));
    check(getClass != nullptr && canUnload != nullptr, "engine library exports its entry points");
    if (getClass == nullptr || canUnload == nullptr) return 1;

    {
        ComPtr<IClassFactory> factory;
        check(getClass(product::kApoClsid, IID_PPV_ARGS(&factory)) == S_OK, "class factory is available");
        ComPtr<IAudioProcessingObject> apo;
        check(factory->CreateInstance(nullptr, IID_PPV_ARGS(&apo)) == S_OK, "effect can be created");
        ComPtr<IAudioProcessingObjectRT> realtime;
        ComPtr<IAudioProcessingObjectConfiguration> configuration;
        ComPtr<IAudioSystemEffects2> effects;
        check(SUCCEEDED(apo.As(&realtime)) && SUCCEEDED(apo.As(&configuration)) && SUCCEEDED(apo.As(&effects)), "effect exposes every interface");

        APO_REG_PROPERTIES* properties = nullptr;
        check(apo->GetRegistrationProperties(&properties) == S_OK && properties->clsid == product::kApoClsid, "registration properties");
        CoTaskMemFree(properties);

        MediaType stereo(2, 48000.0f, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT, 4);
        MediaType surround(6, 48000.0f, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT, 4);
        MediaType integer(2, 48000.0f, KSDATAFORMAT_SUBTYPE_PCM, 2);
        IAudioMediaType* accepted = nullptr;
        check(apo->Initialize(0, nullptr) == S_OK, "initialises without system data");
        check(apo->IsInputFormatSupported(nullptr, &stereo, &accepted) == S_OK && accepted == &stereo, "accepts float stereo");
        check(apo->IsInputFormatSupported(&stereo, &surround, &accepted) != S_OK, "rejects mismatched channel counts");
        check(apo->IsOutputFormatSupported(nullptr, &integer, &accepted) != S_OK, "rejects integer samples");

        std::vector<float> buffer(960);
        for (std::size_t i = 0; i < buffer.size(); ++i) buffer[i] = static_cast<float>(std::sin(static_cast<double>(i) * 0.05)) * 0.5f;
        const std::vector<float> original = buffer;
        APO_CONNECTION_DESCRIPTOR in{APO_CONNECTION_BUFFER_TYPE_EXTERNAL, reinterpret_cast<UINT_PTR>(buffer.data()), 480, &stereo, APO_CONNECTION_DESCRIPTOR_SIGNATURE};
        APO_CONNECTION_DESCRIPTOR out = in;
        APO_CONNECTION_DESCRIPTOR* ins[] = {&in};
        APO_CONNECTION_DESCRIPTOR* outs[] = {&out};
        check(configuration->LockForProcess(1, ins, 1, outs) == S_OK, "locks for processing");
        UINT32 channels = 0;
        check(apo->GetInputChannelCount(&channels) == S_OK && channels == 2, "reports the channel count");
        APO_CONNECTION_PROPERTY source{reinterpret_cast<UINT_PTR>(buffer.data()), 480, BUFFER_VALID, APO_CONNECTION_PROPERTY_SIGNATURE};
        APO_CONNECTION_PROPERTY target{reinterpret_cast<UINT_PTR>(buffer.data()), 0, BUFFER_INVALID, APO_CONNECTION_PROPERTY_SIGNATURE};
        APO_CONNECTION_PROPERTY* sources[] = {&source};
        APO_CONNECTION_PROPERTY* targets[] = {&target};
        realtime->APOProcess(1, sources, 1, targets);
        check(target.u32ValidFrameCount == 480 && target.u32BufferFlags == BUFFER_VALID && buffer == original, "passes audio through without a profile");
        source.u32BufferFlags = BUFFER_SILENT;
        for (int i = 0; i < 120; ++i) realtime->APOProcess(1, sources, 1, targets);
        check(target.u32BufferFlags == BUFFER_SILENT, "reports silence once the tail has ended");
        check(configuration->UnlockForProcess() == S_OK, "unlocks");
        check(configuration->LockForProcess(1, ins, 1, outs) == S_OK && configuration->UnlockForProcess() == S_OK, "can be locked again");

        LPGUID list = nullptr;
        UINT count = 0;
        check(effects->GetEffectsList(&list, &count, nullptr) == S_OK && count == 1, "lists its effect for Windows settings");
        CoTaskMemFree(list);
        check(canUnload() == S_FALSE, "stays loaded while in use");

        Outer outer;
        ComPtr<IUnknown> inner;
        check(factory->CreateInstance(&outer, IID_PPV_ARGS(&inner)) == S_OK, "supports aggregation");
        outer.inner = inner;
        ComPtr<IAudioProcessingObject> aggregated;
        check(outer.QueryInterface(IID_PPV_ARGS(&aggregated)) == S_OK, "aggregated effect answers through its owner");
        ComPtr<IUnknown> identity;
        check(SUCCEEDED(aggregated.As(&identity)) && identity.Get() == &outer, "aggregated identity is the owner");
        aggregated.Reset();
        identity.Reset();
        outer.inner.Reset();
        inner.Reset();
    }
    check(canUnload() == S_OK, "releases every object");
    std::printf("%d failures\n", failures);
    return failures == 0 ? 0 : 1;
}
