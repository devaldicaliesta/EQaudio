#pragma once

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace bridge {

struct Reply {
    bool ok = true;
    std::string payload;
};

struct Folders {
    std::wstring program;
    std::wstring data;
    std::wstring other;
};

Folders findFolders();

std::string startInfo(const Folders& folders);
Reply loadState(const Folders& folders);
Reply saveState(const Folders& folders, const std::string& text);
Reply writeEngine(const Folders& folders, const std::wstring& guid, const std::string& text);
Reply readOther(const Folders& folders, const std::wstring& name);
Reply changeDevice(const Folders& folders, HWND owner, const std::wstring& guid, bool attach);
Reply importFile(HWND owner);
Reply exportFile(HWND owner, const std::wstring& name, const std::string& text);
Reply openLink(const std::wstring& address);

std::vector<std::wstring> split(const std::wstring& text, std::size_t limit);

}
