#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>

#ifndef EQAUDIO_VERSION
#define EQAUDIO_VERSION L"0.0.0"
#endif

namespace product {

inline constexpr CLSID kApoClsid = {0x654e181c, 0xb8d8, 0x44e0, {0xb9, 0x4b, 0xc6, 0x1e, 0x9b, 0xf1, 0x7f, 0xeb}};
inline constexpr wchar_t kApoClsidText[] = L"{654E181C-B8D8-44E0-B94B-C61E9BF17FEB}";
inline constexpr wchar_t kName[] = L"EQaudio";
inline constexpr wchar_t kRegistryRoot[] = L"SOFTWARE\\EQaudio";
inline constexpr wchar_t kEndpointBackups[] = L"SOFTWARE\\EQaudio\\Endpoints";
inline constexpr wchar_t kStatusPrefix[] = L"Global\\EQaudio.Status.";
inline constexpr wchar_t kEngineFolder[] = L"\\engine\\";

inline constexpr std::uint32_t kStatusMagic = 0x31415145u;

struct EngineStatus {
    std::uint32_t magic;
    std::uint32_t size;
    std::atomic<std::uint32_t> sampleRate;
    std::atomic<std::uint32_t> channels;
    std::atomic<std::uint64_t> configHash;
    std::atomic<std::uint64_t> heartbeat;
    std::atomic<float> limiterGain;
    std::atomic<float> load;
};

static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
static_assert(std::atomic<float>::is_always_lock_free);

}
