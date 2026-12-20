#include "../shared/endpoints.h"
#include "../shared/product.h"

#include <windows.h>
#include <aclapi.h>
#include <objbase.h>
#include <sddl.h>
#include <shlobj.h>
#include <winsvc.h>

#include <cstdio>
#include <string>
#include <vector>

namespace {

constexpr wchar_t kAudioKey[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Audio";
constexpr wchar_t kProtected[] = L"DisableProtectedAudioDG";
constexpr int kOk = 0;
constexpr int kUsage = 2;
constexpr int kDenied = 5;
constexpr int kFailed = 10;
constexpr int kServiceFailed = 11;

std::wstring clsidPath() {
    return std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + product::kApoClsidText;
}

std::wstring apoPath() {
    return std::wstring(L"SOFTWARE\\Classes\\AudioEngine\\AudioProcessingObjects\\") + product::kApoClsidText;
}

LSTATUS setText(const std::wstring& path, const wchar_t* name, const std::wstring& text) {
    return RegSetKeyValueW(HKEY_LOCAL_MACHINE, path.c_str(), name, REG_SZ, text.c_str(), static_cast<DWORD>((text.size() + 1) * sizeof(wchar_t)));
}

LSTATUS setNumber(const std::wstring& path, const wchar_t* name, DWORD number) {
    return RegSetKeyValueW(HKEY_LOCAL_MACHINE, path.c_str(), name, REG_DWORD, &number, sizeof(number));
}

bool getNumber(const std::wstring& path, const wchar_t* name, DWORD& number) {
    DWORD size = sizeof(number);
    return RegGetValueW(HKEY_LOCAL_MACHINE, path.c_str(), name, RRF_RT_REG_DWORD, nullptr, &number, &size) == ERROR_SUCCESS;
}

std::wstring folderOfThisProgram() {
    wchar_t path[MAX_PATH * 4];
    const DWORD length = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    std::wstring text(path, length);
    return text.substr(0, text.find_last_of(L'\\'));
}

std::wstring dataFolder() {
    PWSTR path = nullptr;
    std::wstring result = L"C:\\ProgramData";
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramData, 0, nullptr, &path))) result = path;
    CoTaskMemFree(path);
    return result + L"\\EQaudio";
}

bool createSharedFolder(const std::wstring& path) {
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    const wchar_t* rights = L"D:PAI(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1301bf;;;BU)(A;OICI;0x1200a9;;;LS)";
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(rights, SDDL_REVISION_1, &descriptor, nullptr)) return false;
    SECURITY_ATTRIBUTES attributes{sizeof(attributes), descriptor, FALSE};
    bool ok = CreateDirectoryW(path.c_str(), &attributes) != 0;
    if (!ok && GetLastError() == ERROR_ALREADY_EXISTS) ok = SetFileSecurityW(path.c_str(), DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, descriptor) != 0;
    LocalFree(descriptor);
    return ok;
}

bool waitFor(SC_HANDLE service, DWORD wanted, DWORD timeout) {
    const ULONGLONG end = GetTickCount64() + timeout;
    SERVICE_STATUS_PROCESS status{};
    DWORD size = 0;
    while (QueryServiceStatusEx(service, SC_STATUS_PROCESS_INFO, reinterpret_cast<BYTE*>(&status), sizeof(status), &size)) {
        if (status.dwCurrentState == wanted) return true;
        if (GetTickCount64() > end) return false;
        Sleep(50);
    }
    return false;
}

bool stopService(SC_HANDLE manager, const std::wstring& name, std::vector<std::wstring>& stopped) {
    SC_HANDLE service = OpenServiceW(manager, name.c_str(), SERVICE_STOP | SERVICE_QUERY_STATUS | SERVICE_ENUMERATE_DEPENDENTS);
    if (service == nullptr) return false;
    DWORD needed = 0;
    DWORD count = 0;
    std::vector<BYTE> buffer;
    if (!EnumDependentServicesW(service, SERVICE_ACTIVE, nullptr, 0, &needed, &count) && GetLastError() == ERROR_MORE_DATA) {
        buffer.resize(needed);
        auto* items = reinterpret_cast<ENUM_SERVICE_STATUSW*>(buffer.data());
        if (EnumDependentServicesW(service, SERVICE_ACTIVE, items, needed, &needed, &count)) {
            for (DWORD i = 0; i < count; ++i) stopService(manager, items[i].lpServiceName, stopped);
        }
    }
    SERVICE_STATUS status{};
    const bool accepted = ControlService(service, SERVICE_CONTROL_STOP, &status) != 0;
    const bool alreadyStopped = !accepted && GetLastError() == ERROR_SERVICE_NOT_ACTIVE;
    const bool ok = alreadyStopped || (accepted && waitFor(service, SERVICE_STOPPED, 20000));
    if (accepted) stopped.push_back(name);
    CloseServiceHandle(service);
    return ok;
}

bool startService(SC_HANDLE manager, const std::wstring& name) {
    SC_HANDLE service = OpenServiceW(manager, name.c_str(), SERVICE_START | SERVICE_QUERY_STATUS);
    if (service == nullptr) return false;
    bool ok = StartServiceW(service, 0, nullptr) != 0 || GetLastError() == ERROR_SERVICE_ALREADY_RUNNING;
    ok = ok && waitFor(service, SERVICE_RUNNING, 20000);
    CloseServiceHandle(service);
    return ok;
}

int stopAudio() {
    SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (manager == nullptr) return kDenied;
    std::vector<std::wstring> stopped;
    const bool ok = stopService(manager, L"Audiosrv", stopped);
    CloseServiceHandle(manager);
    return ok ? kOk : kServiceFailed;
}

int startAudio() {
    SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (manager == nullptr) return kDenied;
    const bool ok = startService(manager, L"Audiosrv");
    CloseServiceHandle(manager);
    return ok ? kOk : kServiceFailed;
}

int restartAudio() {
    SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (manager == nullptr) return kDenied;
    std::vector<std::wstring> stopped;
    bool ok = stopService(manager, L"Audiosrv", stopped);
    ok = startService(manager, L"Audiosrv") && ok;
    for (auto item = stopped.rbegin(); item != stopped.rend(); ++item) {
        if (*item != L"Audiosrv") startService(manager, *item);
    }
    CloseServiceHandle(manager);
    return ok ? kOk : kServiceFailed;
}

int install() {
    const std::wstring folder = folderOfThisProgram();
    const std::wstring library = folder + L"\\EQaudioAPO.dll";
    if (GetFileAttributesW(library.c_str()) == INVALID_FILE_ATTRIBUTES) return kFailed;
    LSTATUS status = setText(clsidPath(), nullptr, product::kName);
    if (status != ERROR_SUCCESS) return status == ERROR_ACCESS_DENIED ? kDenied : kFailed;
    const std::wstring server = clsidPath() + L"\\InprocServer32";
    bool ok = setText(server, nullptr, library) == ERROR_SUCCESS && setText(server, L"ThreadingModel", L"Both") == ERROR_SUCCESS;
    const std::wstring apo = apoPath();
    ok = ok && setText(apo, L"FriendlyName", product::kName) == ERROR_SUCCESS && setText(apo, L"Copyright", L"ImDev") == ERROR_SUCCESS &&
         setNumber(apo, L"MajorVersion", 1) == ERROR_SUCCESS && setNumber(apo, L"MinorVersion", 0) == ERROR_SUCCESS &&
         setNumber(apo, L"Flags", 15) == ERROR_SUCCESS && setNumber(apo, L"MinInputConnections", 1) == ERROR_SUCCESS &&
         setNumber(apo, L"MaxInputConnections", 1) == ERROR_SUCCESS && setNumber(apo, L"MinOutputConnections", 1) == ERROR_SUCCESS &&
         setNumber(apo, L"MaxOutputConnections", 1) == ERROR_SUCCESS && setNumber(apo, L"MaxInstances", 0xFFFFFFFF) == ERROR_SUCCESS &&
         setNumber(apo, L"NumAPOInterfaces", 1) == ERROR_SUCCESS &&
         setText(apo, L"APOInterface0", L"{FD7F2B29-24D0-4B5C-B177-592C39F9CA10}") == ERROR_SUCCESS;
    const std::wstring data = dataFolder();
    ok = ok && createSharedFolder(data) && createSharedFolder(data + L"\\engine");
    ok = ok && setText(product::kRegistryRoot, L"DataPath", data) == ERROR_SUCCESS && setText(product::kRegistryRoot, L"InstallPath", folder) == ERROR_SUCCESS &&
         setText(product::kRegistryRoot, L"Version", EQAUDIO_VERSION) == ERROR_SUCCESS;
    DWORD current = 0;
    if (!getNumber(kAudioKey, kProtected, current) || current != 1) {
        ok = ok && setNumber(product::kRegistryRoot, L"ChangedAudioProtection", 1) == ERROR_SUCCESS && setNumber(kAudioKey, kProtected, 1) == ERROR_SUCCESS;
    }
    return ok ? kOk : kFailed;
}

int uninstall() {
    bool ok = endpoints::enablePrivileges();
    for (const auto& guid : endpoints::backedUp()) ok = endpoints::detach(guid) == endpoints::Result::Ok && ok;
    DWORD changed = 0;
    DWORD other = 0;
    const bool otherInstalled = RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\EqualizerAPO", L"InstallPath", RRF_RT_REG_SZ, nullptr, nullptr, &other) == ERROR_SUCCESS;
    if (getNumber(product::kRegistryRoot, L"ChangedAudioProtection", changed) && changed == 1 && !otherInstalled) {
        RegDeleteKeyValueW(HKEY_LOCAL_MACHINE, kAudioKey, kProtected);
    }
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, apoPath().c_str());
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, clsidPath().c_str());
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, product::kRegistryRoot);
    return ok ? kOk : kFailed;
}

int change(const wchar_t* guid, bool attach) {
    if (!endpoints::enablePrivileges()) return kDenied;
    const endpoints::Result result = attach ? endpoints::attach(guid) : endpoints::detach(guid);
    return static_cast<int>(result);
}

int usage() {
    std::puts("eqaudio-ctl list | attach {guid} | detach {guid} | restart-audio | stop-audio | start-audio | install | uninstall | version");
    return kUsage;
}

}

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) return usage();
    const std::wstring command = argv[1];
    const bool restart = argc > 2 && std::wstring(argv[argc - 1]) == L"--restart-audio";
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    int result = kUsage;
    if (command == L"version") {
        std::printf("%ls\n", EQAUDIO_VERSION);
        result = kOk;
    } else if (command == L"list") {
        std::puts(endpoints::toJson(endpoints::list()).c_str());
        result = kOk;
    } else if (command == L"install") {
        result = install();
    } else if (command == L"uninstall") {
        result = uninstall();
    } else if (command == L"restart-audio") {
        result = restartAudio();
    } else if (command == L"stop-audio") {
        result = stopAudio();
    } else if (command == L"start-audio") {
        result = startAudio();
    } else if ((command == L"attach" || command == L"detach") && argc >= 3) {
        result = change(argv[2], command == L"attach");
        if (result == kOk && restart) result = restartAudio();
    } else {
        usage();
    }
    CoUninitialize();
    if (result != kOk) std::fprintf(stderr, "eqaudio-ctl: %ls failed with code %d\n", command.c_str(), result);
    return result;
}
