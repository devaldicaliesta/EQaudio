#pragma once

#include <windows.h>

#include <string>
#include <vector>

namespace endpoints {

struct Value {
    std::wstring name;
    bool exists = false;
    DWORD type = REG_NONE;
    std::vector<BYTE> data;
};

struct Device {
    std::wstring id;
    std::wstring guid;
    std::wstring name;
    std::wstring adapter;
    bool active = false;
    bool isDefault = false;
    bool attached = false;
    bool conflict = false;
    bool effectsDisabled = false;
    unsigned formFactor = 10;
    unsigned sampleRate = 0;
    unsigned bits = 0;
    unsigned channels = 0;
};

enum class Result { Ok = 0, NotFound = 3, AccessDenied = 5, Failed = 10 };

std::vector<Device> list();
std::wstring defaultGuid();
bool isAttached(const std::wstring& guid);
bool hasConflict(const std::wstring& guid);

bool enablePrivileges();
Result attach(const std::wstring& guid);
Result detach(const std::wstring& guid);
std::vector<std::wstring> backedUp();

std::string toJson(const std::vector<Device>& devices);
std::string utf8(const std::wstring& text);
std::wstring utf16(const std::string& text);
std::string jsonEscape(const std::wstring& text);
bool validGuid(const std::wstring& guid);

}
