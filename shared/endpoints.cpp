#include "endpoints.h"

#include "product.h"

#include <mmdeviceapi.h>
#include <mmreg.h>
#include <propidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdio>

using Microsoft::WRL::ComPtr;

namespace endpoints {
namespace {

constexpr wchar_t kRender[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\Render\\";
constexpr wchar_t kEffects[] = L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},";
constexpr wchar_t kModes[] = L"{d3993a3f-99c2-4402-b5ec-a92a0367664b},";
constexpr wchar_t kDisable[] = L"{1da5d803-d492-4edd-8c23-e0c0ffee7f0e},5";
constexpr wchar_t kDefaultMode[] = L"{C18E2F7E-933D-4965-B7D1-1EEF228D2AF3}";
constexpr wchar_t kOtherPre[] = L"{EACD2258-FCAC-4FF4-B36D-419E924A6D79}";
constexpr wchar_t kOtherPost[] = L"{EC1CC9CE-FAED-4822-828A-82A81A6F018F}";
constexpr wchar_t kOtherBackups[] = L"SOFTWARE\\EqualizerAPO\\Child APOs\\";
constexpr wchar_t kEmptyClsid[] = L"{00000000-0000-0000-0000-000000000000}";

constexpr PROPERTYKEY kDescription = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 2};
constexpr PROPERTYKEY kInterfaceName = {{0x026e516e, 0xb814, 0x414b, {0x83, 0xcd, 0x85, 0x6d, 0x6f, 0xef, 0x48, 0x22}}, 2};
constexpr PROPERTYKEY kFormFactor = {{0x1da5d803, 0xd492, 0x4edd, {0x8c, 0x23, 0xe0, 0xc0, 0xff, 0xee, 0x7f, 0x0e}}, 0};
constexpr PROPERTYKEY kDeviceFormat = {{0xf19f064d, 0x082c, 0x4e27, {0xbc, 0x73, 0x68, 0x82, 0xa1, 0xbb, 0x8e, 0x4c}}, 0};

class Key {
public:
    Key() = default;
    ~Key() { close(); }
    Key(const Key&) = delete;
    Key& operator=(const Key&) = delete;
    HKEY* put() {
        close();
        return &key_;
    }
    HKEY get() const { return key_; }
    explicit operator bool() const { return key_ != nullptr; }
    void close() {
        if (key_ != nullptr) RegCloseKey(key_);
        key_ = nullptr;
    }

private:
    HKEY key_ = nullptr;
};

std::wstring effect(int index) {
    return kEffects + std::to_wstring(index);
}

std::wstring modes(int index) {
    return kModes + std::to_wstring(index);
}

std::vector<std::wstring> touched() {
    std::vector<std::wstring> names;
    for (const int index : {1, 2, 5, 6, 7, 13, 14, 15}) names.push_back(effect(index));
    for (const int index : {5, 6, 7}) names.push_back(modes(index));
    names.emplace_back(kDisable);
    return names;
}

bool sameText(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

Value readValue(HKEY key, const std::wstring& name) {
    Value value;
    value.name = name;
    DWORD size = 0;
    if (key == nullptr || RegQueryValueExW(key, name.c_str(), nullptr, &value.type, nullptr, &size) != ERROR_SUCCESS) return value;
    value.data.resize(size);
    if (size > 0 && RegQueryValueExW(key, name.c_str(), nullptr, &value.type, value.data.data(), &size) != ERROR_SUCCESS) {
        value.data.clear();
        return value;
    }
    value.data.resize(size);
    value.exists = true;
    return value;
}

std::vector<std::wstring> strings(const Value& value) {
    std::vector<std::wstring> result;
    if (!value.exists || (value.type != REG_SZ && value.type != REG_MULTI_SZ)) return result;
    const auto* text = reinterpret_cast<const wchar_t*>(value.data.data());
    const std::size_t length = value.data.size() / sizeof(wchar_t);
    std::wstring current;
    for (std::size_t i = 0; i < length; ++i) {
        if (text[i] != L'\0') {
            current += text[i];
            continue;
        }
        if (!current.empty()) result.push_back(current);
        current.clear();
    }
    if (!current.empty()) result.push_back(current);
    return result;
}

Value singleValue(const std::wstring& name, const std::wstring& text) {
    Value value{name, true, REG_SZ, {}};
    const auto* bytes = reinterpret_cast<const BYTE*>(text.c_str());
    value.data.assign(bytes, bytes + (text.size() + 1) * sizeof(wchar_t));
    return value;
}

Value multiValue(const std::wstring& name, const std::vector<std::wstring>& items) {
    std::wstring joined;
    for (const auto& item : items) {
        joined += item;
        joined += L'\0';
    }
    joined += L'\0';
    Value value{name, true, REG_MULTI_SZ, {}};
    const auto* bytes = reinterpret_cast<const BYTE*>(joined.data());
    value.data.assign(bytes, bytes + joined.size() * sizeof(wchar_t));
    return value;
}

LSTATUS writeValue(HKEY key, const Value& value) {
    if (!value.exists) {
        const LSTATUS status = RegDeleteValueW(key, value.name.c_str());
        return status == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : status;
    }
    return RegSetValueExW(key, value.name.c_str(), 0, value.type, value.data.data(), static_cast<DWORD>(value.data.size()));
}

bool equal(const Value& a, const Value& b) {
    return a.exists == b.exists && (!a.exists || (a.type == b.type && a.data == b.data));
}

bool isOther(const std::wstring& clsid) {
    return sameText(clsid, kOtherPre) || sameText(clsid, kOtherPost);
}

bool containsClsid(HKEY key, bool (*match)(const std::wstring&)) {
    for (const int index : {1, 2, 5, 6, 7, 13, 14, 15}) {
        for (const auto& item : strings(readValue(key, effect(index)))) {
            if (match(item)) return true;
        }
    }
    return false;
}

bool isOurs(const std::wstring& clsid) {
    return sameText(clsid, product::kApoClsidText);
}

LSTATUS openEffects(const std::wstring& guid, Key& key) {
    return RegOpenKeyExW(HKEY_LOCAL_MACHINE, (kRender + guid + L"\\FxProperties").c_str(), 0, KEY_READ, key.put());
}

LSTATUS openEffectsForChange(const std::wstring& guid, Key& key) {
    DWORD disposition = 0;
    return RegCreateKeyExW(HKEY_LOCAL_MACHINE, (kRender + guid + L"\\FxProperties").c_str(), 0, nullptr, REG_OPTION_BACKUP_RESTORE,
                           KEY_READ | KEY_WRITE, nullptr, key.put(), &disposition);
}

std::wstring backupPath(const std::wstring& guid) {
    return std::wstring(product::kEndpointBackups) + L"\\" + guid;
}

bool saveSnapshot(const std::wstring& path, const std::vector<Value>& values) {
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, path.c_str());
    Key key;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, nullptr, 0, KEY_READ | KEY_WRITE, nullptr, key.put(), nullptr) != ERROR_SUCCESS) return false;
    for (const auto& value : values) {
        if (value.exists && writeValue(key.get(), value) != ERROR_SUCCESS) return false;
    }
    return true;
}

std::vector<Value> loadSnapshot(const std::wstring& path) {
    Key key;
    RegOpenKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, KEY_READ, key.put());
    std::vector<Value> values;
    for (const auto& name : touched()) values.push_back(readValue(key.get(), name));
    return values;
}

bool snapshotExists(const std::wstring& guid) {
    Key key;
    return RegOpenKeyExW(HKEY_LOCAL_MACHINE, (backupPath(guid) + L"\\Original").c_str(), 0, KEY_READ, key.put()) == ERROR_SUCCESS;
}

std::vector<Value> snapshot(HKEY key) {
    std::vector<Value> values;
    for (const auto& name : touched()) values.push_back(readValue(key, name));
    return values;
}

Value& find(std::vector<Value>& values, const std::wstring& name) {
    return *std::find_if(values.begin(), values.end(), [&](const Value& value) { return value.name == name; });
}

std::wstring single(std::vector<Value>& values, int index) {
    const auto items = strings(find(values, effect(index)));
    return items.empty() || sameText(items.front(), kEmptyClsid) ? std::wstring() : items.front();
}

void removeOther(const std::wstring& guid, std::vector<Value>& values) {
    Key backup;
    RegOpenKeyExW(HKEY_LOCAL_MACHINE, (kOtherBackups + guid).c_str(), 0, KEY_READ, backup.put());
    for (const int index : {1, 2, 5, 6, 7}) {
        Value& value = find(values, effect(index));
        const auto items = strings(value);
        if (items.empty() || !isOther(items.front())) continue;
        const auto original = strings(readValue(backup.get(), effect(index)));
        if (!original.empty() && original.front().front() == L'{' && !isOther(original.front())) {
            value = singleValue(value.name, original.front());
        } else {
            value.exists = false;
        }
    }
    for (const int index : {13, 14, 15}) {
        Value& value = find(values, effect(index));
        auto items = strings(value);
        const auto end = std::remove_if(items.begin(), items.end(), isOther);
        if (end == items.end()) continue;
        items.erase(end, items.end());
        if (items.empty()) value.exists = false;
        else value = multiValue(value.name, items);
    }
}

void ensureMode(std::vector<Value>& values, int index) {
    Value& value = find(values, modes(index));
    auto items = strings(value);
    if (std::any_of(items.begin(), items.end(), [](const std::wstring& item) { return sameText(item, kDefaultMode); })) return;
    items.insert(items.begin(), kDefaultMode);
    value = multiValue(value.name, items);
}

void place(std::vector<Value>& values) {
    const std::wstring ours = product::kApoClsidText;
    const bool composite = find(values, effect(13)).exists || find(values, effect(14)).exists || find(values, effect(15)).exists;
    if (composite) {
        const int target = find(values, effect(15)).exists || !find(values, effect(14)).exists ? 15 : 14;
        auto items = strings(find(values, effect(target)));
        items.push_back(ours);
        find(values, effect(target)) = multiValue(effect(target), items);
        ensureMode(values, target == 15 ? 7 : 6);
        return;
    }
    std::wstring stream = single(values, 5);
    std::wstring mode = single(values, 6);
    const std::wstring endpoint = single(values, 7);
    if (stream.empty() && mode.empty() && endpoint.empty()) {
        stream = single(values, 1);
        mode = single(values, 2);
        if (!stream.empty()) {
            find(values, effect(5)) = singleValue(effect(5), stream);
            ensureMode(values, 5);
        }
        if (!mode.empty()) {
            find(values, effect(6)) = singleValue(effect(6), mode);
            ensureMode(values, 6);
        }
    }
    if (mode.empty()) {
        find(values, effect(6)) = singleValue(effect(6), ours);
        ensureMode(values, 6);
        return;
    }
    if (endpoint.empty()) {
        find(values, effect(7)) = singleValue(effect(7), ours);
        ensureMode(values, 7);
        return;
    }
    if (!stream.empty()) find(values, effect(13)) = multiValue(effect(13), {stream});
    find(values, effect(14)) = multiValue(effect(14), {mode, ours});
    find(values, effect(15)) = multiValue(effect(15), {endpoint});
    for (const int index : {5, 6, 7}) find(values, effect(index)).exists = false;
    ensureMode(values, 6);
}

Result fromStatus(LSTATUS status) {
    if (status == ERROR_SUCCESS) return Result::Ok;
    if (status == ERROR_ACCESS_DENIED || status == ERROR_PRIVILEGE_NOT_HELD) return Result::AccessDenied;
    if (status == ERROR_FILE_NOT_FOUND) return Result::NotFound;
    return Result::Failed;
}

bool endpointExists(const std::wstring& guid) {
    Key key;
    return RegOpenKeyExW(HKEY_LOCAL_MACHINE, (kRender + guid).c_str(), 0, KEY_READ, key.put()) == ERROR_SUCCESS;
}

std::wstring textProperty(IPropertyStore* store, const PROPERTYKEY& key) {
    PROPVARIANT value;
    PropVariantInit(&value);
    std::wstring result;
    if (SUCCEEDED(store->GetValue(key, &value)) && value.vt == VT_LPWSTR && value.pwszVal != nullptr) result = value.pwszVal;
    PropVariantClear(&value);
    return result;
}

std::wstring guidFromId(const std::wstring& id) {
    const std::size_t dot = id.rfind(L'.');
    std::wstring guid = dot == std::wstring::npos ? id : id.substr(dot + 1);
    std::transform(guid.begin(), guid.end(), guid.begin(), [](wchar_t c) { return c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c + 32) : c; });
    return guid;
}

std::wstring deviceId(IMMDevice* device) {
    LPWSTR text = nullptr;
    if (FAILED(device->GetId(&text)) || text == nullptr) return {};
    const std::wstring id = text;
    CoTaskMemFree(text);
    return id;
}

}

bool validGuid(const std::wstring& guid) {
    return guid.size() == 38 && guid.front() == L'{' && guid.back() == L'}' &&
           guid.find_first_not_of(L"{}-0123456789abcdefABCDEF") == std::wstring::npos;
}

bool isAttached(const std::wstring& guid) {
    Key key;
    return openEffects(guid, key) == ERROR_SUCCESS && containsClsid(key.get(), isOurs);
}

bool hasConflict(const std::wstring& guid) {
    Key key;
    return openEffects(guid, key) == ERROR_SUCCESS && containsClsid(key.get(), isOther);
}

bool enablePrivileges() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) return false;
    bool ok = true;
    for (const wchar_t* name : {SE_BACKUP_NAME, SE_RESTORE_NAME}) {
        TOKEN_PRIVILEGES privileges{};
        privileges.PrivilegeCount = 1;
        privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        ok = LookupPrivilegeValueW(nullptr, name, &privileges.Privileges[0].Luid) &&
             AdjustTokenPrivileges(token, FALSE, &privileges, 0, nullptr, nullptr) && GetLastError() == ERROR_SUCCESS && ok;
    }
    CloseHandle(token);
    return ok;
}

Result attach(const std::wstring& guid) {
    if (!validGuid(guid) || !endpointExists(guid)) return Result::NotFound;
    if (isAttached(guid) && snapshotExists(guid)) return Result::Ok;
    Key existing;
    const bool hadKey = openEffects(guid, existing) == ERROR_SUCCESS;
    Key key;
    LSTATUS status = openEffectsForChange(guid, key);
    if (status != ERROR_SUCCESS) return fromStatus(status);
    const auto original = snapshot(key.get());
    auto applied = original;
    removeOther(guid, applied);
    place(applied);
    Value& disabled = find(applied, kDisable);
    if (disabled.exists) {
        const DWORD zero = 0;
        const auto* bytes = reinterpret_cast<const BYTE*>(&zero);
        if (disabled.type == REG_DWORD) disabled.data.assign(bytes, bytes + sizeof(zero));
    }
    if (!saveSnapshot(backupPath(guid) + L"\\Original", original) || !saveSnapshot(backupPath(guid) + L"\\Applied", applied)) return Result::AccessDenied;
    const DWORD had = hadKey ? 1 : 0;
    RegSetKeyValueW(HKEY_LOCAL_MACHINE, backupPath(guid).c_str(), L"HadEffects", REG_DWORD, &had, sizeof(had));
    for (std::size_t i = 0; i < applied.size() && status == ERROR_SUCCESS; ++i) {
        if (!equal(applied[i], original[i])) status = writeValue(key.get(), applied[i]);
    }
    if (status != ERROR_SUCCESS) {
        for (const auto& value : original) writeValue(key.get(), value);
        RegDeleteTreeW(HKEY_LOCAL_MACHINE, backupPath(guid).c_str());
    }
    return fromStatus(status);
}

Result detach(const std::wstring& guid) {
    if (!validGuid(guid)) return Result::NotFound;
    const std::wstring path = backupPath(guid);
    if (!endpointExists(guid)) {
        RegDeleteTreeW(HKEY_LOCAL_MACHINE, path.c_str());
        return Result::Ok;
    }
    Key key;
    LSTATUS status = openEffectsForChange(guid, key);
    if (status != ERROR_SUCCESS) return fromStatus(status);
    const auto current = snapshot(key.get());
    const auto original = loadSnapshot(path + L"\\Original");
    const auto applied = loadSnapshot(path + L"\\Applied");
    const bool known = snapshotExists(guid);
    const bool untouched = known && std::equal(current.begin(), current.end(), applied.begin(), equal);
    if (untouched) {
        for (std::size_t i = 0; i < original.size() && status == ERROR_SUCCESS; ++i) {
            if (!equal(original[i], current[i])) status = writeValue(key.get(), original[i]);
        }
    } else {
        for (const auto& value : current) {
            auto items = strings(value);
            const auto end = std::remove_if(items.begin(), items.end(), isOurs);
            if (end == items.end() || status != ERROR_SUCCESS) continue;
            items.erase(end, items.end());
            Value next = value;
            if (items.empty()) next.exists = false;
            else next = multiValue(value.name, items);
            status = writeValue(key.get(), next);
        }
    }
    if (status != ERROR_SUCCESS) return fromStatus(status);
    DWORD had = 1;
    DWORD size = sizeof(had);
    RegGetValueW(HKEY_LOCAL_MACHINE, path.c_str(), L"HadEffects", RRF_RT_REG_DWORD, nullptr, &had, &size);
    if (untouched && had == 0) {
        DWORD values = 0;
        DWORD children = 0;
        RegQueryInfoKeyW(key.get(), nullptr, nullptr, nullptr, &children, nullptr, nullptr, &values, nullptr, nullptr, nullptr, nullptr);
        key.close();
        if (values == 0 && children == 0) {
            Key parent;
            if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, (kRender + guid).c_str(), 0, nullptr, REG_OPTION_BACKUP_RESTORE, KEY_READ | KEY_WRITE | DELETE, nullptr,
                                parent.put(), nullptr) == ERROR_SUCCESS) {
                Key child;
                if (RegCreateKeyExW(parent.get(), L"FxProperties", 0, nullptr, REG_OPTION_BACKUP_RESTORE, DELETE, nullptr, child.put(), nullptr) == ERROR_SUCCESS) {
                    using DeleteKey = LONG(NTAPI*)(HANDLE);
                    const auto deleteKey = reinterpret_cast<DeleteKey>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtDeleteKey"));
                    if (deleteKey != nullptr) deleteKey(child.get());
                }
            }
        }
    }
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, path.c_str());
    return Result::Ok;
}

std::vector<std::wstring> backedUp() {
    std::vector<std::wstring> result;
    Key key;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, product::kEndpointBackups, 0, KEY_READ, key.put()) != ERROR_SUCCESS) return result;
    wchar_t name[256];
    for (DWORD index = 0;; ++index) {
        DWORD size = 256;
        if (RegEnumKeyExW(key.get(), index, name, &size, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        result.emplace_back(name, size);
    }
    return result;
}

std::wstring defaultGuid() {
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> device;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)))) return {};
    if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device))) return {};
    return guidFromId(deviceId(device.Get()));
}

std::vector<Device> list() {
    std::vector<Device> devices;
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDeviceCollection> collection;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)))) return devices;
    if (FAILED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE | DEVICE_STATE_UNPLUGGED | DEVICE_STATE_NOTPRESENT, &collection))) return devices;
    const std::wstring preferred = defaultGuid();
    UINT count = 0;
    collection->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> item;
        ComPtr<IPropertyStore> store;
        DWORD state = 0;
        if (FAILED(collection->Item(i, &item)) || FAILED(item->GetState(&state))) continue;
        Device device;
        device.id = deviceId(item.Get());
        device.guid = guidFromId(device.id);
        device.active = state == DEVICE_STATE_ACTIVE;
        device.isDefault = device.guid == preferred;
        device.attached = isAttached(device.guid);
        device.conflict = hasConflict(device.guid);
        if (!device.active && !device.attached && !device.conflict) continue;
        if (SUCCEEDED(item->OpenPropertyStore(STGM_READ, &store))) {
            device.name = textProperty(store.Get(), kDescription);
            device.adapter = textProperty(store.Get(), kInterfaceName);
            PROPVARIANT value;
            PropVariantInit(&value);
            if (SUCCEEDED(store->GetValue(kFormFactor, &value)) && value.vt == VT_UI4) device.formFactor = value.ulVal;
            PropVariantClear(&value);
            PropVariantInit(&value);
            if (SUCCEEDED(store->GetValue(kDeviceFormat, &value)) && value.vt == VT_BLOB && value.blob.cbSize >= sizeof(PCMWAVEFORMAT)) {
                WAVEFORMATEX format{};
                memcpy(&format, value.blob.pBlobData, std::min<std::size_t>(sizeof(format), value.blob.cbSize));
                device.sampleRate = format.nSamplesPerSec;
                device.bits = format.wBitsPerSample;
                device.channels = format.nChannels;
            }
            PropVariantClear(&value);
        }
        Key effects;
        if (openEffects(device.guid, effects) == ERROR_SUCCESS) {
            const Value disabled = readValue(effects.get(), kDisable);
            device.effectsDisabled = disabled.exists && disabled.type == REG_DWORD && disabled.data.size() == 4 && disabled.data[0] != 0;
        }
        devices.push_back(std::move(device));
    }
    return devices;
}

std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size, nullptr, nullptr);
    return result;
}

std::wstring utf16(const std::string& text) {
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size);
    return result;
}

std::string jsonEscape(const std::wstring& text) {
    std::string result;
    for (const char c : utf8(text)) {
        if (c == '"' || c == '\\') {
            result += '\\';
            result += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            char buffer[8];
            snprintf(buffer, sizeof buffer, "\\u%04x", c);
            result += buffer;
        } else {
            result += c;
        }
    }
    return result;
}

std::string toJson(const std::vector<Device>& devices) {
    std::string json = "[";
    for (const auto& device : devices) {
        if (json.size() > 1) json += ",";
        const auto flag = [](bool value) { return value ? "true" : "false"; };
        json += "{\"guid\":\"" + jsonEscape(device.guid) + "\",\"name\":\"" + jsonEscape(device.name) + "\",\"adapter\":\"" + jsonEscape(device.adapter) +
                "\",\"active\":" + flag(device.active) + ",\"isDefault\":" + flag(device.isDefault) + ",\"attached\":" + flag(device.attached) +
                ",\"conflict\":" + flag(device.conflict) + ",\"effectsDisabled\":" + flag(device.effectsDisabled) +
                ",\"formFactor\":" + std::to_string(device.formFactor) + ",\"sampleRate\":" + std::to_string(device.sampleRate) +
                ",\"bits\":" + std::to_string(device.bits) + ",\"channels\":" + std::to_string(device.channels) + "}";
    }
    return json + "]";
}

}
