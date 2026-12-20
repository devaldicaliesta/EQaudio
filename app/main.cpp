#include "bridge.h"
#include "monitor.h"
#include "resource.h"

#include "../shared/endpoints.h"
#include "../shared/product.h"

#include <windows.h>
#include <dwmapi.h>
#include <mmdeviceapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <windowsx.h>
#include <wrl.h>

#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <string>
#include <thread>

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kWindowClass[] = L"EQaudioWindow";
constexpr wchar_t kHost[] = L"eqaudio.example";
constexpr wchar_t kAddress[] = L"https://eqaudio.example/index.html";
constexpr wchar_t kOrigin[] = L"https://eqaudio.example/";
constexpr wchar_t kUserKey[] = L"SOFTWARE\\EQaudio";
constexpr UINT kPost = WM_APP + 1;
constexpr UINT kDevices = WM_APP + 2;
constexpr UINT_PTR kDeviceTimer = 1;

struct App {
    HWND window = nullptr;
    bridge::Folders folders;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> view;
    std::unique_ptr<Monitor> monitor;
};

App app;

bool usesLightTheme() {
    DWORD light = 0;
    DWORD size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    return light != 0;
}

COLORREF chassis() {
    return usesLightTheme() ? RGB(0xd9, 0xd6, 0xd0) : RGB(0x21, 0x19, 0x15);
}

void applyTheme(HWND window) {
    const bool light = usesLightTheme();
    const BOOL dark = light ? FALSE : TRUE;
    const COLORREF caption = chassis();
    const COLORREF text = light ? RGB(0x23, 0x1b, 0x15) : RGB(0xf3, 0xe9, 0xd8);
    DwmSetWindowAttribute(window, 20, &dark, sizeof(dark));
    DwmSetWindowAttribute(window, 35, &caption, sizeof(caption));
    DwmSetWindowAttribute(window, 36, &text, sizeof(text));
    if (app.controller) {
        ComPtr<ICoreWebView2Controller2> controller;
        if (SUCCEEDED(app.controller.As(&controller))) {
            controller->put_DefaultBackgroundColor({255, GetRValue(caption), GetGValue(caption), GetBValue(caption)});
        }
    }
}

void post(const std::string& kind, const std::string& name, const std::string& payload) {
    auto* text = new std::wstring(endpoints::utf16(kind + "\x1f" + name + "\x1f" + payload));
    if (!PostMessageW(app.window, kPost, 0, reinterpret_cast<LPARAM>(text))) delete text;
}

void answer(const std::wstring& id, const bridge::Reply& reply) {
    post(endpoints::utf8(id), reply.ok ? "ok" : "error", reply.payload);
}

void handle(const std::wstring& message) {
    const auto parts = bridge::split(message, 4);
    if (parts.size() < 2) return;
    const std::wstring id = parts[0];
    const std::wstring command = parts[1];
    const std::wstring first = parts.size() > 2 ? parts[2] : std::wstring();
    const std::wstring second = parts.size() > 3 ? parts[3] : std::wstring();
    if (command == L"start") {
        answer(id, {true, bridge::startInfo(app.folders)});
    } else if (command == L"load") {
        answer(id, bridge::loadState(app.folders));
    } else if (command == L"save") {
        answer(id, bridge::saveState(app.folders, endpoints::utf8(first)));
    } else if (command == L"devices") {
        answer(id, {true, endpoints::toJson(endpoints::list())});
    } else if (command == L"engine") {
        answer(id, bridge::writeEngine(app.folders, first, endpoints::utf8(second)));
    } else if (command == L"monitor") {
        app.monitor->watch(endpoints::validGuid(first) ? first : std::wstring());
        answer(id, {});
    } else if (command == L"attach" || command == L"detach") {
        std::thread([id, first, attach = command == L"attach", folders = app.folders, window = app.window] {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            answer(id, bridge::changeDevice(folders, window, first, attach));
            CoUninitialize();
        }).detach();
    } else if (command == L"other") {
        answer(id, bridge::readOther(app.folders, first));
    } else if (command == L"import") {
        answer(id, bridge::importFile(app.window));
    } else if (command == L"export") {
        answer(id, bridge::exportFile(app.window, first, endpoints::utf8(second)));
    } else if (command == L"open") {
        answer(id, bridge::openLink(first));
    } else {
        answer(id, {false, "unknown"});
    }
}

class DeviceEvents final : public IMMNotificationClient {
public:
    STDMETHODIMP QueryInterface(REFIID iid, void** object) override {
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IMMNotificationClient)) {
            *object = this;
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 2; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP OnDeviceStateChanged(LPCWSTR, DWORD) override { return notify(); }
    STDMETHODIMP OnDeviceAdded(LPCWSTR) override { return notify(); }
    STDMETHODIMP OnDeviceRemoved(LPCWSTR) override { return notify(); }
    STDMETHODIMP OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override { return flow == eRender && role == eConsole ? notify() : S_OK; }
    STDMETHODIMP OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

private:
    static HRESULT notify() {
        PostMessageW(app.window, kDevices, 0, 0);
        return S_OK;
    }
};

DeviceEvents deviceEvents;

void resizeView() {
    if (!app.controller) return;
    RECT bounds{};
    GetClientRect(app.window, &bounds);
    app.controller->put_Bounds(bounds);
}

void failStart(const wchar_t* text) {
    if (MessageBoxW(app.window, text, product::kName, MB_ICONERROR | MB_OKCANCEL) == IDOK) {
        ShellExecuteW(nullptr, L"open", L"https://go.microsoft.com/fwlink/p/?LinkId=2124703", nullptr, nullptr, SW_SHOWNORMAL);
    }
    DestroyWindow(app.window);
}

HRESULT onController(HRESULT result, ICoreWebView2Controller* controller) {
    if (FAILED(result) || controller == nullptr) {
        failStart(L"EQaudio needs the Microsoft Edge WebView2 Runtime to show its window. Choose OK to download it from Microsoft, then open EQaudio again.");
        return S_OK;
    }
    app.controller = controller;
    controller->get_CoreWebView2(&app.view);
    ComPtr<ICoreWebView2Settings> settings;
    if (SUCCEEDED(app.view->get_Settings(&settings))) {
        settings->put_AreDefaultContextMenusEnabled(FALSE);
        settings->put_AreDevToolsEnabled(FALSE);
        settings->put_IsStatusBarEnabled(FALSE);
        settings->put_IsZoomControlEnabled(FALSE);
        settings->put_IsBuiltInErrorPageEnabled(FALSE);
        settings->put_AreHostObjectsAllowed(FALSE);
        ComPtr<ICoreWebView2Settings3> keys;
        if (SUCCEEDED(settings.As(&keys))) keys->put_AreBrowserAcceleratorKeysEnabled(FALSE);
        ComPtr<ICoreWebView2Settings4> autofill;
        if (SUCCEEDED(settings.As(&autofill))) {
            autofill->put_IsGeneralAutofillEnabled(FALSE);
            autofill->put_IsPasswordAutosaveEnabled(FALSE);
        }
        ComPtr<ICoreWebView2Settings6> swipe;
        if (SUCCEEDED(settings.As(&swipe))) swipe->put_IsSwipeNavigationEnabled(FALSE);
    }
    ComPtr<ICoreWebView2_3> mapped;
    if (SUCCEEDED(app.view.As(&mapped))) {
        mapped->SetVirtualHostNameToFolderMapping(kHost, (app.folders.program + L"\\ui").c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY_CORS);
    }
    EventRegistrationToken token{};
    app.view->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>([](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) {
                                         LPWSTR source = nullptr;
                                         LPWSTR text = nullptr;
                                         args->get_Source(&source);
                                         const bool trusted = source != nullptr && std::wstring(source).rfind(kOrigin, 0) == 0;
                                         if (trusted && SUCCEEDED(args->TryGetWebMessageAsString(&text)) && text != nullptr) handle(text);
                                         CoTaskMemFree(source);
                                         CoTaskMemFree(text);
                                         return S_OK;
                                     }).Get(),
                                     &token);
    app.view->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>([](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) {
                                         LPWSTR address = nullptr;
                                         args->get_Uri(&address);
                                         if (address == nullptr || std::wstring(address).rfind(kOrigin, 0) != 0) args->put_Cancel(TRUE);
                                         CoTaskMemFree(address);
                                         return S_OK;
                                     }).Get(),
                                     &token);
    app.view->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>([](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) {
                                         args->put_Handled(TRUE);
                                         return S_OK;
                                     }).Get(),
                                     &token);
    applyTheme(app.window);
    resizeView();
    app.view->Navigate(kAddress);
    controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    return S_OK;
}

void createView() {
    PWSTR local = nullptr;
    std::wstring folder = app.folders.data;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) folder = local;
    CoTaskMemFree(local);
    folder += L"\\EQaudio";
    const HRESULT result = CreateCoreWebView2EnvironmentWithOptions(
        nullptr, folder.c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([](HRESULT status, ICoreWebView2Environment* environment) {
            if (FAILED(status) || environment == nullptr) return onController(FAILED(status) ? status : E_FAIL, nullptr);
            return environment->CreateCoreWebView2Controller(app.window,
                                                             Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>([](HRESULT code, ICoreWebView2Controller* controller) {
                                                                 return onController(code, controller);
                                                             }).Get());
        }).Get());
    if (FAILED(result)) onController(result, nullptr);
}

void savePlacement(HWND window) {
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    if (GetWindowPlacement(window, &placement)) RegSetKeyValueW(HKEY_CURRENT_USER, kUserKey, L"Window", REG_BINARY, &placement, sizeof(placement));
}

void showWindow(HWND window, int show) {
    WINDOWPLACEMENT placement{};
    DWORD size = sizeof(placement);
    const bool saved = RegGetValueW(HKEY_CURRENT_USER, kUserKey, L"Window", RRF_RT_REG_BINARY, nullptr, &placement, &size) == ERROR_SUCCESS &&
                       size == sizeof(placement) && placement.length == sizeof(placement) && MonitorFromRect(&placement.rcNormalPosition, MONITOR_DEFAULTTONULL) != nullptr;
    if (saved) {
        placement.showCmd = placement.showCmd == SW_SHOWMAXIMIZED ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
        SetWindowPlacement(window, &placement);
        return;
    }
    const UINT dpi = GetDpiForWindow(window);
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY), &monitor);
    RECT bounds{0, 0, MulDiv(1180, dpi, 96), MulDiv(770, dpi, 96)};
    AdjustWindowRectExForDpi(&bounds, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
    const int width = std::min<int>(bounds.right - bounds.left, monitor.rcWork.right - monitor.rcWork.left);
    const int height = std::min<int>(bounds.bottom - bounds.top, monitor.rcWork.bottom - monitor.rcWork.top);
    SetWindowPos(window, nullptr, monitor.rcWork.left + (monitor.rcWork.right - monitor.rcWork.left - width) / 2,
                 monitor.rcWork.top + (monitor.rcWork.bottom - monitor.rcWork.top - height) / 2, width, height, SWP_NOZORDER);
    ShowWindow(window, show);
}

LRESULT CALLBACK windowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_SIZE:
        if (app.controller) app.controller->put_IsVisible(wParam != SIZE_MINIMIZED);
        if (app.monitor) app.monitor->pause(wParam == SIZE_MINIMIZED);
        resizeView();
        return 0;
    case WM_MOVE:
        if (app.controller) app.controller->NotifyParentWindowPositionChanged();
        return 0;
    case WM_SETFOCUS:
        if (app.controller) app.controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
        return 0;
    case WM_GETMINMAXINFO: {
        const UINT dpi = GetDpiForWindow(window);
        auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
        info->ptMinTrackSize = {MulDiv(940, dpi, 96), MulDiv(620, dpi, 96)};
        return 0;
    }
    case WM_DPICHANGED: {
        const auto* bounds = reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(window, nullptr, bounds->left, bounds->top, bounds->right - bounds->left, bounds->bottom - bounds->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_SETTINGCHANGE:
        if (lParam != 0 && std::wstring(reinterpret_cast<const wchar_t*>(lParam)) == L"ImmersiveColorSet") {
            applyTheme(window);
            InvalidateRect(window, nullptr, TRUE);
        }
        return 0;
    case WM_ERASEBKGND: {
        RECT bounds{};
        GetClientRect(window, &bounds);
        HBRUSH brush = CreateSolidBrush(chassis());
        FillRect(reinterpret_cast<HDC>(wParam), &bounds, brush);
        DeleteObject(brush);
        return 1;
    }
    case kPost: {
        const std::unique_ptr<std::wstring> text(reinterpret_cast<std::wstring*>(lParam));
        if (app.view) app.view->PostWebMessageAsString(text->c_str());
        return 0;
    }
    case kDevices:
        SetTimer(window, kDeviceTimer, 350, nullptr);
        return 0;
    case WM_TIMER:
        if (wParam == kDeviceTimer) {
            KillTimer(window, kDeviceTimer);
            post("event", "devices", "");
        }
        return 0;
    case WM_CLOSE:
        savePlacement(window);
        DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        app.monitor.reset();
        if (app.controller) app.controller->Close();
        app.controller.Reset();
        app.view.Reset();
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(window, message, wParam, lParam);
    }
}

}

int WINAPI wWinMain(_In_ HINSTANCE instance, _In_opt_ HINSTANCE, _In_ PWSTR, _In_ int show) {
    HANDLE single = CreateMutexW(nullptr, TRUE, L"Local\\EQaudio.Window");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(kWindowClass, nullptr);
        if (existing != nullptr) {
            if (IsIconic(existing)) ShowWindow(existing, SW_RESTORE);
            SetForegroundWindow(existing);
        }
        CloseHandle(single);
        return 0;
    }
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return 1;
    app.folders = bridge::findFolders();

    WNDCLASSEXW type{};
    type.cbSize = sizeof(type);
    type.lpfnWndProc = windowProcedure;
    type.hInstance = instance;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_APP));
    type.hIconSm = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));
    type.lpszClassName = kWindowClass;
    RegisterClassExW(&type);
    app.window = CreateWindowExW(0, kWindowClass, product::kName, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1180, 770, nullptr, nullptr, instance, nullptr);
    if (app.window == nullptr) return 1;
    applyTheme(app.window);
    showWindow(app.window, show);

    app.monitor = std::make_unique<Monitor>([](const std::string& name, const std::string& payload) { post("event", name, payload); });
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)))) {
        enumerator->RegisterEndpointNotificationCallback(&deviceEvents);
    }
    createView();

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (enumerator) enumerator->UnregisterEndpointNotificationCallback(&deviceEvents);
    enumerator.Reset();
    CoUninitialize();
    ReleaseMutex(single);
    CloseHandle(single);
    return static_cast<int>(message.wParam);
}
