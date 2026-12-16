// DirMonitor.h - 目录变化被动监测（ReadDirectoryChangesW 异步 + 事件等待）
// 对勾选"监测变化"的扫描目录做实时监听：目录树内任何变化 → 防抖后触发回调
// （回调通常为 CommandManager::RequestRescan，触发后台全量重扫）。
// 每个监测目录一个目录句柄 + 一个监听线程；ReadDirectoryChangesW 用 OVERLAPPED
// 异步，线程同时等待"目录变化"与"停止"两个事件，保证退出时可靠唤醒并 join。
#pragma once

#include "stdafx.h"

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

class CDirMonitor
{
public:
    CDirMonitor() = default;
    ~CDirMonitor() { Stop(); }

    CDirMonitor(const CDirMonitor&) = delete;
    CDirMonitor& operator=(const CDirMonitor&) = delete;

    // 设置变化回调（防抖后调用；线程安全）
    void SetRescanCallback(std::function<void()> cb);

    // 对齐监测目录列表（增删订阅）；可由后台扫描线程调用
    void Sync(const std::vector<CString>& paths);

    // 启动/停止（幂等）；程序退出前 Stop
    void Start();
    void Stop();
    // 触发变化回调（防抖后；监听线程调用，线程安全）
    void NotifyChange();

    // 监听线程与 RemoveWatch 共享的句柄集合（WatchThread 为自由函数，需可见）。
    // 设计要点：三个句柄的生命周期曾经同时被"监听线程"和"移除方"引用，导致 join
    // 超时后陷入两难——关闭会 use-after-close，不关闭则泄漏。改为 shared_ptr 共享
    // 所有权后：谁最后释放谁关闭句柄，detach 的线程退出时自行回收，两种风险同消。
    struct WatchCtx
    {
        HANDLE hDir  = NULL;   // 目录句柄（FILE_LIST_DIRECTORY）
        HANDLE hStop = NULL;   // 停止事件（SetEvent 唤醒监听线程）
        HANDLE hDone = NULL;   // 线程退出事件（join 超时兜底判断用）
        ~WatchCtx()
        {
            if (hDir)  { ::CloseHandle(hDir);  hDir  = NULL; }
            if (hStop) { ::CloseHandle(hStop); hStop = NULL; }
            if (hDone) { ::CloseHandle(hDone); hDone = NULL; }
        }
    };

private:
    struct Watch
    {
        CString   path;     // 展开后的目录绝对路径（小写，用于比对）
        std::shared_ptr<WatchCtx> ctx;   // 句柄集合（与监听线程共享）
        std::thread th;                  // 监听线程
    };

    void AddWatch(const CString& path);
    void RemoveWatch(Watch& w);

    std::mutex m_mtx;              // 保护 m_watches / m_cb / m_started
    std::vector<Watch> m_watches;
    std::function<void()> m_cb;
    std::atomic<bool> m_stopping{false};
    bool m_started = false;
};
