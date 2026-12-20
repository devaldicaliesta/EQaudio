#include "bridge.h"

#include "../shared/endpoints.h"
#include "../shared/product.h"

#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>

#include <algorithm>

namespace bridge {
namespace {

constexpr DWORD kMaxImport = 4 * 1024 * 1024;

std::wstring registryText(const wchar_t* path, const wchar_t* name) {
    DWORD size = 0;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, path, name, RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS || size < sizeof(wchar_t)) return {};
    std::wstring value(size / sizeof(wchar_t), L'\0');
    if (RegGetValueW(HKEY_LOCAL_MACHINE, path, name, RRF_RT_REG_SZ, nullptr, value.data(), &size) != ERROR_SUCCESS) return {};
    value.resize(wcsnlen(value.c_str(), value.size()));
    return value;
}

bool readFile(const std::wstring& path, std::string& content, DWORD limit) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(file, &size) && size.QuadPart <= limit;
    if (ok) {
        content.resize(static_cast<std::size_t>(size.QuadPart));
        DWORD read = 0;
        ok = content.empty() || (ReadFile(file, content.data(), static_cast<DWORD>(content.size()), &read, nullptr) && read == content.size());
    }
    CloseHandle(file);
    return ok;
}

bool writeFile(const std::wstring& path, const std::string& content) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const bool ok = content.empty() || (WriteFile(file, content.data(), static_cast<DWORD>(content.size()), &written, nullptr) && written == content.size());
    CloseHandle(file);
    return ok;
}

bool replaceFile(const std::wstring& path, const std::string& content) {
    const std::wstring temporary = path + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    if (!writeFile(temporary, content)) return false;
    for (int attempt = 0; attempt < 10; ++attempt) {
        if (MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
        Sleep(6);
    }
    DeleteFileW(temporary.c_str());
    return false;
}

std::string toUtf8(const std::string& raw) {
    if (raw.size() >= 2 && static_cast<unsigned char>(raw[0]) == 0xFF && static_cast<unsigned char>(raw[1]) == 0xFE) {
        const std::size_t length = (raw.size() - 2) / sizeof(wchar_t);
        std::wstring wide(length, L'\0');
        memcpy(wide.data(), raw.data() + 2, length * sizeof(wchar_t));
        return endpoints::utf8(wide);
    }
    if (raw.empty() || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, raw.data(), static_cast<int>(raw.size()), nullptr, 0) > 0) return raw;
    const int size = MultiByteToWideChar(CP_ACP, 0, raw.data(), static_cast<int>(raw.size()), nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_ACP, 0, raw.data(), static_cast<int>(raw.size()), wide.data(), size);
    return endpoints::utf8(wide);
}

std::wstring fullPath(const std::wstring& path) {
    const DWORD size = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    std::wstring result(size, L'\0');
    const DWORD length = GetFullPathNameW(path.c_str(), size, result.data(), nullptr);
    result.resize(length);
    return result;
}

Reply failure(const std::string& code) {
    return {false, code};
}

}

Folders findFolders() {
    Folders folders;
    wchar_t path[MAX_PATH * 4];
    const DWORD length = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    folders.program = std::wstring(path, length);
    folders.program.resize(folders.program.find_last_of(L'\\'));
    folders.data = registryText(product::kRegistryRoot, L"DataPath");
    if (folders.data.empty()) {
        PWSTR known = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramData, 0, nullptr, &known))) folders.data = std::wstring(known) + L"\\EQaudio";
        CoTaskMemFree(known);
    }
    CreateDirectoryW(folders.data.c_str(), nullptr);
    CreateDirectoryW((folders.data + L"\\engine").c_str(), nullptr);
    folders.other = registryText(L"SOFTWARE\\EqualizerAPO", L"ConfigPath");
    return folders;
}

std::string startInfo(const Folders& folders) {
    const bool indonesian = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_INDONESIAN || PRIMARYLANGID(GetUserDefaultLangID()) == LANG_INDONESIAN;
    wchar_t region[16] = L"";
    GetUserDefaultGeoName(region, 16);
    const bool useIndonesian = indonesian || std::wstring(region) == L"ID";
    return "{\"version\":\"" + endpoints::utf8(EQAUDIO_VERSION) + "\",\"language\":\"" + (useIndonesian ? "id" : "en") + "\",\"other\":" +
           (folders.other.empty() ? "false" : "true") + "}";
}

Reply loadState(const Folders& folders) {
    std::string text;
    readFile(folders.data + L"\\state.json", text, kMaxImport);
    return {true, text};
}

Reply saveState(const Folders& folders, const std::string& text) {
    return replaceFile(folders.data + L"\\state.json", text) ? Reply{} : failure("write");
}

Reply writeEngine(const Folders& folders, const std::wstring& guid, const std::string& text) {
    if (!endpoints::validGuid(guid)) return failure("device");
    return replaceFile(folders.data + product::kEngineFolder + guid + L".txt", text) ? Reply{} : failure("write");
}

Reply readOther(const Folders& folders, const std::wstring& name) {
    if (folders.other.empty() || name.empty()) return failure("missing");
    const std::wstring root = fullPath(folders.other) + L"\\";
    const std::wstring path = fullPath(PathIsRelativeW(name.c_str()) ? root + name : name);
    if (path.size() <= root.size() || _wcsnicmp(path.c_str(), root.c_str(), root.size()) != 0) return failure("outside");
    std::string text;
    return readFile(path, text, kMaxImport) ? Reply{true, toUtf8(text)} : failure("missing");
}

Reply changeDevice(const Folders& folders, HWND owner, const std::wstring& guid, bool attach) {
    if (!endpoints::validGuid(guid)) return failure("device");
    const std::wstring program = folders.program + L"\\eqaudio-ctl.exe";
    const std::wstring arguments = (attach ? L"attach " : L"detach ") + guid + L" --restart-audio";
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    info.hwnd = owner;
    info.lpVerb = L"runas";
    info.lpFile = program.c_str();
    info.lpParameters = arguments.c_str();
    info.lpDirectory = folders.program.c_str();
    info.nShow = SW_HIDE;
    if (!ShellExecuteExW(&info)) return failure(GetLastError() == ERROR_CANCELLED ? "denied" : std::to_string(GetLastError()));
    DWORD code = 1;
    if (WaitForSingleObject(info.hProcess, 90000) == WAIT_OBJECT_0) GetExitCodeProcess(info.hProcess, &code);
    CloseHandle(info.hProcess);
    return code == 0 ? Reply{} : failure(std::to_string(code));
}

Reply importFile(HWND owner) {
    wchar_t path[MAX_PATH * 4] = L"";
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFilter = L"EQ (*.txt)\0*.txt\0*.*\0*.*\0";
    dialog.lpstrFile = path;
    dialog.nMaxFile = static_cast<DWORD>(std::size(path));
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
    if (!GetOpenFileNameW(&dialog)) return {};
    std::string text;
    if (!readFile(path, text, kMaxImport)) return failure("read");
    return {true, endpoints::utf8(PathFindFileNameW(path)) + "\n" + toUtf8(text)};
}

Reply exportFile(HWND owner, const std::wstring& name, const std::string& text) {
    wchar_t path[MAX_PATH * 4] = L"";
    std::wstring safe = name.substr(0, 80);
    std::replace_if(safe.begin(), safe.end(), [](wchar_t c) { return c < 32 || std::wstring(L"\\/:*?\"<>|").find(c) != std::wstring::npos; }, L'-');
    wcscpy_s(path, safe.c_str());
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFilter = L"EQ (*.txt)\0*.txt\0";
    dialog.lpstrDefExt = L"txt";
    dialog.lpstrFile = path;
    dialog.nMaxFile = static_cast<DWORD>(std::size(path));
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
    if (!GetSaveFileNameW(&dialog)) return {};
    return writeFile(path, text) ? Reply{true, "saved"} : failure("write");
}

Reply openLink(const std::wstring& address) {
    if (address.rfind(L"https://github.com/devaldicaliesta/EQaudio", 0) != 0) return failure("blocked");
    ShellExecuteW(nullptr, L"open", address.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return {};
}

std::vector<std::wstring> split(const std::wstring& text, std::size_t limit) {
    std::vector<std::wstring> parts;
    std::size_t start = 0;
    while (parts.size() + 1 < limit) {
        const std::size_t end = text.find(L'\x1f', start);
        if (end == std::wstring::npos) break;
        parts.push_back(text.substr(start, end - start));
        start = end + 1;
    }
    parts.push_back(text.substr(start));
    return parts;
}

}
