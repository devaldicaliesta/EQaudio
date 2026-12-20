#include "apo.h"

#include <ks.h>
#include <ksmedia.h>
#include <propvarutil.h>
#include <sddl.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <immintrin.h>
#include <new>

using Microsoft::WRL::ComPtr;

namespace {

constexpr PROPERTYKEY kEndpointGuid = {{0x1da5d803, 0xd492, 0x4edd, {0x8c, 0x23, 0xe0, 0xc0, 0xff, 0xee, 0x7f, 0x0e}}, 4};
constexpr float kSilence = 1.0e-6f;

std::wstring readText(HKEY root, const wchar_t* path, const wchar_t* name) {
    DWORD size = 0;
    if (RegGetValueW(root, path, name, RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS || size < sizeof(wchar_t)) return {};
    std::wstring value(size / sizeof(wchar_t), L'\0');
    if (RegGetValueW(root, path, name, RRF_RT_REG_SZ, nullptr, value.data(), &size) != ERROR_SUCCESS) return {};
    value.resize(wcsnlen(value.c_str(), value.size()));
    return value;
}

std::wstring lowered(std::wstring value) {
    std::transform(value.begin(), value.end(), value.begin(), [](wchar_t c) { return c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c + 32) : c; });
    return value;
}

bool validEndpoint(const std::wstring& value) {
    return value.size() == 38 && value.front() == L'{' && value.back() == L'}' &&
           value.find_first_not_of(L"{}-0123456789abcdef") == std::wstring::npos;
}

bool readFile(const std::wstring& path, std::string& content) {
    for (int attempt = 0; attempt < 6; ++attempt) {
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            const DWORD error = GetLastError();
            if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
                content.clear();
                return true;
            }
            Sleep(8);
            continue;
        }
        LARGE_INTEGER size{};
        bool ok = GetFileSizeEx(file, &size) && size.QuadPart < 1024 * 1024;
        if (ok) {
            content.resize(static_cast<std::size_t>(size.QuadPart));
            DWORD read = 0;
            ok = content.empty() || (ReadFile(file, content.data(), static_cast<DWORD>(content.size()), &read, nullptr) && read == content.size());
        }
        CloseHandle(file);
        if (ok) return true;
        Sleep(8);
    }
    return false;
}

}

EqualizerApo::EqualizerApo(IUnknown* outer)
    : outer_(outer != nullptr ? outer : reinterpret_cast<IUnknown*>(static_cast<INonDelegatingUnknown*>(this))) {
    ++g_objects;
    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    frequency_ = std::max<long long>(frequency.QuadPart, 1);
}

EqualizerApo::~EqualizerApo() {
    UnlockForProcess();
    --g_objects;
}

HRESULT EqualizerApo::NonDelegatingQueryInterface(REFIID iid, void** object) {
    if (object == nullptr) return E_POINTER;
    *object = nullptr;
    if (iid == __uuidof(IUnknown)) {
        *object = static_cast<INonDelegatingUnknown*>(this);
        NonDelegatingAddRef();
        return S_OK;
    }
    if (iid == __uuidof(IAudioProcessingObject)) {
        *object = static_cast<IAudioProcessingObject*>(this);
    } else if (iid == __uuidof(IAudioProcessingObjectRT)) {
        *object = static_cast<IAudioProcessingObjectRT*>(this);
    } else if (iid == __uuidof(IAudioProcessingObjectConfiguration)) {
        *object = static_cast<IAudioProcessingObjectConfiguration*>(this);
    } else if (iid == __uuidof(IAudioSystemEffects)) {
        *object = static_cast<IAudioSystemEffects*>(this);
    } else if (iid == __uuidof(IAudioSystemEffects2)) {
        *object = static_cast<IAudioSystemEffects2*>(this);
    } else {
        return E_NOINTERFACE;
    }
    outer_->AddRef();
    return S_OK;
}

ULONG EqualizerApo::NonDelegatingAddRef() {
    return ++references_;
}

ULONG EqualizerApo::NonDelegatingRelease() {
    const ULONG count = --references_;
    if (count == 0) delete this;
    return count;
}

STDMETHODIMP EqualizerApo::QueryInterface(REFIID iid, void** object) {
    return outer_->QueryInterface(iid, object);
}

STDMETHODIMP_(ULONG) EqualizerApo::AddRef() {
    return outer_->AddRef();
}

STDMETHODIMP_(ULONG) EqualizerApo::Release() {
    return outer_->Release();
}

STDMETHODIMP EqualizerApo::Reset() {
    return S_OK;
}

STDMETHODIMP EqualizerApo::GetLatency(HNSTIME* time) {
    if (time == nullptr) return E_POINTER;
    *time = static_cast<HNSTIME>(std::llround(static_cast<double>(latencyFrames_) * 1.0e7 / sampleRate_));
    return S_OK;
}

STDMETHODIMP EqualizerApo::GetRegistrationProperties(APO_REG_PROPERTIES** properties) {
    if (properties == nullptr) return E_POINTER;
    auto* value = static_cast<APO_REG_PROPERTIES*>(CoTaskMemAlloc(sizeof(APO_REG_PROPERTIES)));
    if (value == nullptr) return E_OUTOFMEMORY;
    ZeroMemory(value, sizeof(*value));
    value->clsid = product::kApoClsid;
    value->Flags = static_cast<APO_FLAG>(APO_FLAG_INPLACE | APO_FLAG_DEFAULT);
    wcscpy_s(value->szFriendlyName, product::kName);
    wcscpy_s(value->szCopyrightInfo, L"ImDev");
    value->u32MajorVersion = 1;
    value->u32MinorVersion = 0;
    value->u32MinInputConnections = 1;
    value->u32MaxInputConnections = 1;
    value->u32MinOutputConnections = 1;
    value->u32MaxOutputConnections = 1;
    value->u32MaxInstances = 0xFFFFFFFF;
    value->u32NumAPOInterfaces = 1;
    value->iidAPOInterfaceList[0] = __uuidof(IAudioProcessingObject);
    *properties = value;
    return S_OK;
}

STDMETHODIMP EqualizerApo::Initialize(UINT32 size, BYTE* data) {
    if (initialized_) return APOERR_ALREADY_INITIALIZED;
    if (data == nullptr && size != 0) return E_INVALIDARG;
    if (data != nullptr && size == 0) return E_POINTER;
    try {
        if (data != nullptr && size >= sizeof(APOInitSystemEffects)) {
            const auto* basic = reinterpret_cast<const APOInitSystemEffects*>(data);
            IPropertyStore* store = basic->pAPOEndpointProperties;
            if (store != nullptr) {
                PROPVARIANT value;
                PropVariantInit(&value);
                if (SUCCEEDED(store->GetValue(kEndpointGuid, &value)) && value.vt == VT_LPWSTR && value.pwszVal != nullptr) {
                    endpoint_ = lowered(value.pwszVal);
                }
                PropVariantClear(&value);
            }
        }
        folder_ = readText(HKEY_LOCAL_MACHINE, product::kRegistryRoot, L"DataPath");
        if (folder_.empty()) {
            wchar_t buffer[MAX_PATH];
            const DWORD length = GetEnvironmentVariableW(L"ProgramData", buffer, MAX_PATH);
            folder_ = length > 0 && length < MAX_PATH ? std::wstring(buffer, length) : std::wstring(L"C:\\ProgramData");
            folder_ += L"\\EQaudio";
        }
        folder_ += product::kEngineFolder;
        file_ = validEndpoint(endpoint_) ? folder_ + endpoint_ + L".txt" : std::wstring();
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    }
    initialized_ = true;
    return S_OK;
}

HRESULT EqualizerApo::negotiate(IAudioMediaType* opposite, IAudioMediaType* requested, IAudioMediaType** supported) {
    if (requested == nullptr || supported == nullptr) return E_POINTER;
    *supported = nullptr;
    UNCOMPRESSEDAUDIOFORMAT format{};
    HRESULT result = requested->GetUncompressedAudioFormat(&format);
    if (FAILED(result)) return APOERR_FORMAT_NOT_SUPPORTED;
    const bool usable = format.guidFormatType == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT && format.dwBytesPerSampleContainer == 4 &&
                        format.dwSamplesPerFrame >= 1 && format.dwSamplesPerFrame <= eqa::kMaxChannels &&
                        format.fFramesPerSecond >= 8000.0f && format.fFramesPerSecond <= 768000.0f;
    if (!usable) return APOERR_FORMAT_NOT_SUPPORTED;
    if (opposite != nullptr) {
        UNCOMPRESSEDAUDIOFORMAT other{};
        result = opposite->GetUncompressedAudioFormat(&other);
        if (FAILED(result) || other.dwSamplesPerFrame != format.dwSamplesPerFrame || other.fFramesPerSecond != format.fFramesPerSecond) {
            return APOERR_FORMAT_NOT_SUPPORTED;
        }
    }
    requested->AddRef();
    *supported = requested;
    return S_OK;
}

STDMETHODIMP EqualizerApo::IsInputFormatSupported(IAudioMediaType* output, IAudioMediaType* requested, IAudioMediaType** supported) {
    return negotiate(output, requested, supported);
}

STDMETHODIMP EqualizerApo::IsOutputFormatSupported(IAudioMediaType* input, IAudioMediaType* requested, IAudioMediaType** supported) {
    return negotiate(input, requested, supported);
}

STDMETHODIMP EqualizerApo::GetInputChannelCount(UINT32* count) {
    if (count == nullptr) return E_POINTER;
    *count = channels_;
    return S_OK;
}

STDMETHODIMP EqualizerApo::LockForProcess(UINT32 inputs, APO_CONNECTION_DESCRIPTOR** input, UINT32 outputs, APO_CONNECTION_DESCRIPTOR** output) {
    if (!initialized_) return APOERR_NOT_INITIALIZED;
    if (locked_) return APOERR_APO_LOCKED;
    if (inputs != 1 || outputs != 1) return APOERR_NUM_CONNECTIONS_INVALID;
    if (input == nullptr || output == nullptr || input[0] == nullptr || output[0] == nullptr || input[0]->pFormat == nullptr ||
        output[0]->pFormat == nullptr) {
        return E_POINTER;
    }
    UNCOMPRESSEDAUDIOFORMAT source{};
    UNCOMPRESSEDAUDIOFORMAT target{};
    HRESULT result = input[0]->pFormat->GetUncompressedAudioFormat(&source);
    if (SUCCEEDED(result)) result = output[0]->pFormat->GetUncompressedAudioFormat(&target);
    if (FAILED(result)) return result;
    if (source.guidFormatType != KSDATAFORMAT_SUBTYPE_IEEE_FLOAT || source.dwBytesPerSampleContainer != 4 ||
        target.guidFormatType != KSDATAFORMAT_SUBTYPE_IEEE_FLOAT || target.dwBytesPerSampleContainer != 4 ||
        source.dwSamplesPerFrame != target.dwSamplesPerFrame || source.fFramesPerSecond != target.fFramesPerSecond ||
        source.dwSamplesPerFrame == 0 || source.dwSamplesPerFrame > eqa::kMaxChannels) {
        return APOERR_FORMAT_NOT_SUPPORTED;
    }
    try {
        channels_ = source.dwSamplesPerFrame;
        sampleRate_ = source.fFramesPerSecond;
        engine_ = std::make_unique<eqa::Engine>(sampleRate_, channels_);
        quietFrames_ = 0;
        meterFrames_ = 0;
        meterGain_ = 1.0;
        loaded_ = false;
        openStatus();
        loadConfig(true);
        stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (stop_ != nullptr && !file_.empty()) watcher_ = std::thread(&EqualizerApo::watchConfig, this);
    } catch (...) {
        if (stop_ != nullptr) CloseHandle(stop_);
        stop_ = nullptr;
        closeStatus();
        engine_.reset();
        return E_OUTOFMEMORY;
    }
    locked_ = true;
    return S_OK;
}

STDMETHODIMP EqualizerApo::UnlockForProcess() {
    if (!locked_) return APOERR_ALREADY_UNLOCKED;
    if (stop_ != nullptr) SetEvent(stop_);
    if (watcher_.joinable()) watcher_.join();
    if (stop_ != nullptr) CloseHandle(stop_);
    stop_ = nullptr;
    closeStatus();
    engine_.reset();
    locked_ = false;
    return S_OK;
}

void EqualizerApo::loadConfig(bool force) {
    std::string content;
    if (!file_.empty() && !readFile(file_, content)) return;
    const std::uint64_t hash = eqa::hashText(content);
    if (!force && loaded_ && hash == loadedHash_) return;
    auto chain = std::make_unique<eqa::Chain>(eqa::parseConfig(content), sampleRate_, channels_);
    chain->id = hash;
    latencyFrames_ = chain->latency();
    engine_->submit(std::move(chain));
    loadedHash_ = hash;
    loaded_ = true;
}

void EqualizerApo::watchConfig() {
    HANDLE change = INVALID_HANDLE_VALUE;
    for (;;) {
        if (change == INVALID_HANDLE_VALUE) {
            change = FindFirstChangeNotificationW(folder_.c_str(), FALSE,
                                                  FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE);
        }
        HANDLE handles[] = {stop_, change};
        const bool watching = change != INVALID_HANDLE_VALUE;
        const DWORD result = WaitForMultipleObjects(watching ? 2 : 1, handles, FALSE, 1000);
        if (result == WAIT_OBJECT_0) break;
        try {
            if (watching && result == WAIT_OBJECT_0 + 1) {
                if (!FindNextChangeNotification(change)) {
                    FindCloseChangeNotification(change);
                    change = INVALID_HANDLE_VALUE;
                }
            }
            loadConfig(false);
        } catch (...) {
        }
        engine_->collect();
    }
    if (change != INVALID_HANDLE_VALUE) FindCloseChangeNotification(change);
}

void EqualizerApo::openStatus() {
    if (endpoint_.empty()) return;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;SY)(A;;GA;;;LS)(A;;GA;;;OW)(A;;GR;;;WD)", SDDL_REVISION_1, &descriptor, nullptr)) return;
    SECURITY_ATTRIBUTES attributes{sizeof(attributes), descriptor, FALSE};
    const std::wstring name = product::kStatusPrefix + endpoint_;
    mapping_ = CreateFileMappingW(INVALID_HANDLE_VALUE, &attributes, PAGE_READWRITE, 0, sizeof(product::EngineStatus), name.c_str());
    LocalFree(descriptor);
    if (mapping_ == nullptr) return;
    void* view = MapViewOfFile(mapping_, FILE_MAP_WRITE | FILE_MAP_READ, 0, 0, sizeof(product::EngineStatus));
    if (view == nullptr) {
        CloseHandle(mapping_);
        mapping_ = nullptr;
        return;
    }
    status_ = static_cast<product::EngineStatus*>(view);
    status_->size = sizeof(product::EngineStatus);
    status_->sampleRate = static_cast<std::uint32_t>(std::lround(sampleRate_));
    status_->channels = channels_;
    status_->limiterGain = 1.0f;
    status_->load = 0.0f;
    status_->magic = product::kStatusMagic;
}

void EqualizerApo::closeStatus() {
    if (status_ != nullptr) UnmapViewOfFile(status_);
    if (mapping_ != nullptr) CloseHandle(mapping_);
    status_ = nullptr;
    mapping_ = nullptr;
}

#pragma AVRT_CODE_BEGIN
STDMETHODIMP_(void) EqualizerApo::APOProcess(UINT32, APO_CONNECTION_PROPERTY** input, UINT32, APO_CONNECTION_PROPERTY** output) {
    if (engine_ == nullptr || input == nullptr || output == nullptr) return;
    APO_CONNECTION_PROPERTY& source = *input[0];
    APO_CONNECTION_PROPERTY& target = *output[0];
    const UINT32 frames = source.u32ValidFrameCount;
    target.u32ValidFrameCount = frames;
    if (source.u32BufferFlags == BUFFER_INVALID || source.pBuffer == 0 || target.pBuffer == 0) {
        target.u32BufferFlags = source.u32BufferFlags;
        return;
    }
    LARGE_INTEGER begin{};
    QueryPerformanceCounter(&begin);
    const unsigned int mode = _mm_getcsr();
    _mm_setcsr(mode | 0x8040u);
    auto* in = reinterpret_cast<float*>(source.pBuffer);
    auto* out = reinterpret_cast<float*>(target.pBuffer);
    const std::size_t samples = static_cast<std::size_t>(frames) * channels_;
    const bool silent = source.u32BufferFlags == BUFFER_SILENT;
    const auto tail = static_cast<std::size_t>(sampleRate_);
    if (silent && quietFrames_ >= tail) {
        if (samples > 0) std::memset(out, 0, samples * sizeof(float));
        target.u32BufferFlags = BUFFER_SILENT;
    } else {
        if (silent && samples > 0) std::memset(in, 0, samples * sizeof(float));
        engine_->process(in, out, frames);
        float peak = 0.0f;
        for (std::size_t i = 0; i < samples; ++i) peak = std::max(peak, std::abs(out[i]));
        quietFrames_ = silent && peak < kSilence ? quietFrames_ + frames : 0;
        target.u32BufferFlags = BUFFER_VALID;
    }
    _mm_setcsr(mode);
    if (status_ != nullptr) {
        LARGE_INTEGER end{};
        QueryPerformanceCounter(&end);
        meterGain_ = std::min(meterGain_, engine_->takeLimiterGain());
        meterFrames_ += frames;
        if (static_cast<double>(meterFrames_) >= sampleRate_ * 0.1) {
            status_->limiterGain.store(static_cast<float>(meterGain_), std::memory_order_relaxed);
            meterGain_ = 1.0;
            meterFrames_ = 0;
        }
        if (frames > 0) {
            const double seconds = static_cast<double>(end.QuadPart - begin.QuadPart) / static_cast<double>(frequency_);
            const float load = static_cast<float>(seconds * sampleRate_ / frames);
            const float previous = status_->load.load(std::memory_order_relaxed);
            status_->load.store(previous + (load - previous) * 0.05f, std::memory_order_relaxed);
        }
        status_->configHash.store(engine_->activeId(), std::memory_order_relaxed);
        status_->heartbeat.store(GetTickCount64(), std::memory_order_relaxed);
    }
}

STDMETHODIMP_(UINT32) EqualizerApo::CalcInputFrames(UINT32 frames) {
    return frames;
}

STDMETHODIMP_(UINT32) EqualizerApo::CalcOutputFrames(UINT32 frames) {
    return frames;
}
#pragma AVRT_CODE_END

STDMETHODIMP EqualizerApo::GetEffectsList(LPGUID* effects, UINT* count, HANDLE) {
    if (effects == nullptr || count == nullptr) return E_POINTER;
    auto* list = static_cast<LPGUID>(CoTaskMemAlloc(sizeof(GUID)));
    if (list == nullptr) return E_OUTOFMEMORY;
    list[0] = AUDIO_EFFECT_TYPE_EQUALIZER;
    *effects = list;
    *count = 1;
    return S_OK;
}
