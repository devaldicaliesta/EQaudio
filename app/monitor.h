#pragma once

#include <windows.h>

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

class Monitor {
public:
    using Sink = std::function<void(const std::string& name, const std::string& payload)>;

    explicit Monitor(Sink sink);
    ~Monitor();

    void watch(const std::wstring& guid);
    void pause(bool paused);

private:
    void run();
    bool capture(const std::wstring& guid);
    void reportStatus(const std::wstring& guid);

    Sink sink_;
    std::mutex mutex_;
    std::wstring guid_;
    std::atomic<unsigned> revision_{0};
    std::atomic<bool> paused_{false};
    HANDLE wake_;
    HANDLE stop_;
    std::thread thread_;
};
