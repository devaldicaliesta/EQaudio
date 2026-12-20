#pragma once

#include "../engine/engine.h"
#include "../shared/product.h"

#include <windows.h>
#include <unknwn.h>
#include <mmdeviceapi.h>
#include <audioenginebaseapo.h>

#include <atomic>
#include <memory>
#include <string>
#include <thread>

extern std::atomic<long> g_objects;

struct INonDelegatingUnknown {
    virtual HRESULT STDMETHODCALLTYPE NonDelegatingQueryInterface(REFIID iid, void** object) = 0;
    virtual ULONG STDMETHODCALLTYPE NonDelegatingAddRef() = 0;
    virtual ULONG STDMETHODCALLTYPE NonDelegatingRelease() = 0;
};

class EqualizerApo final : public INonDelegatingUnknown,
                           public IAudioProcessingObject,
                           public IAudioProcessingObjectRT,
                           public IAudioProcessingObjectConfiguration,
                           public IAudioSystemEffects2 {
public:
    explicit EqualizerApo(IUnknown* outer);

    HRESULT STDMETHODCALLTYPE NonDelegatingQueryInterface(REFIID iid, void** object) override;
    ULONG STDMETHODCALLTYPE NonDelegatingAddRef() override;
    ULONG STDMETHODCALLTYPE NonDelegatingRelease() override;

    STDMETHODIMP QueryInterface(REFIID iid, void** object) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    STDMETHODIMP Reset() override;
    STDMETHODIMP GetLatency(HNSTIME* time) override;
    STDMETHODIMP GetRegistrationProperties(APO_REG_PROPERTIES** properties) override;
    STDMETHODIMP Initialize(UINT32 size, BYTE* data) override;
    STDMETHODIMP IsInputFormatSupported(IAudioMediaType* output, IAudioMediaType* requested, IAudioMediaType** supported) override;
    STDMETHODIMP IsOutputFormatSupported(IAudioMediaType* input, IAudioMediaType* requested, IAudioMediaType** supported) override;
    STDMETHODIMP GetInputChannelCount(UINT32* count) override;

    STDMETHODIMP_(void) APOProcess(UINT32 inputs, APO_CONNECTION_PROPERTY** input, UINT32 outputs, APO_CONNECTION_PROPERTY** output) override;
    STDMETHODIMP_(UINT32) CalcInputFrames(UINT32 frames) override;
    STDMETHODIMP_(UINT32) CalcOutputFrames(UINT32 frames) override;

    STDMETHODIMP LockForProcess(UINT32 inputs, APO_CONNECTION_DESCRIPTOR** input, UINT32 outputs, APO_CONNECTION_DESCRIPTOR** output) override;
    STDMETHODIMP UnlockForProcess() override;

    STDMETHODIMP GetEffectsList(LPGUID* effects, UINT* count, HANDLE event) override;

private:
    ~EqualizerApo();

    HRESULT negotiate(IAudioMediaType* opposite, IAudioMediaType* requested, IAudioMediaType** supported);
    void loadConfig(bool force);
    void watchConfig();
    void openStatus();
    void closeStatus();

    std::atomic<ULONG> references_{1};
    IUnknown* outer_;
    bool initialized_ = false;
    bool locked_ = false;
    std::wstring endpoint_;
    std::wstring folder_;
    std::wstring file_;
    std::unique_ptr<eqa::Engine> engine_;
    unsigned channels_ = 2;
    double sampleRate_ = 48000.0;
    std::size_t latencyFrames_ = 0;
    std::uint64_t loadedHash_ = 0;
    bool loaded_ = false;
    std::size_t quietFrames_ = 0;
    std::size_t meterFrames_ = 0;
    double meterGain_ = 1.0;
    long long frequency_ = 1;
    std::thread watcher_;
    HANDLE stop_ = nullptr;
    HANDLE mapping_ = nullptr;
    product::EngineStatus* status_ = nullptr;
};
