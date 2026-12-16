// DirMonitor.cpp - 目录变化被动监测实现
// ReadDirectoryChangesW 异步（OVERLAPPED）+ 双事件等待：目录变化事件 / 停止事件，
// 保证 Stop() 时 SetEvent 能可靠唤醒监听线程退出（同步阻塞版本无法可靠中断）。
#include "stdafx.h"
#include "DirMonitor.h"
#include "SystemServices.h"

void CDirMonitor::SetRescanCallback(std::function<void()> cb)
{
    std::lock_guard<std::mutex> lk(m_mtx);
    m_cb = std::move(cb);
}

void CDirMonitor::NotifyChange()
{
    std::function<void()> cb;
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        cb = m_cb;
    }
    if (cb)
        cb();   // 防抖已由监听线程完成
}

// 打开目录句柄（FILE_LIST_DIRECTORY 权限）；失败返回 NULL
static HANDLE OpenDirHandle(const CString& path)
{
    // FILE_FLAG_OVERLAPPED：ReadDirectoryChangesW 走 OVERLAPPED 异步所需，
    // 也是 CancelIoEx 能取消挂起读取的前提
    return ::CreateFile(path, FILE_LIST_DIRECTORY,
                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                        NULL, OPEN_EXISTING,
                        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, NULL);
}

// 目录变化防抖（毫秒）：收到一批变化后等待此静默期再重新发起 RDCW，
// 把密集变化合并为一次处理；bytes==0 的同步返回也等待该间隔，避免忙循环。
static const DWORD kDirDebounceMs = 5000;

// 监听线程：异步 ReadDirectoryChangesW，同时等待"目录变化"与"停止"两个事件。
// 收到变化 → 触发重扫回调。停止事件在循环顶部无条件检测，保证任何路径都能
// 及时退出（含"同步立即完成且 bytes==0"的忙循环，避免感知不到停止信号）。
// 线程退出前置位 hDone，供 RemoveWatch 做 join 超时兜底判断。
// ctx 为共享所有权：线程持有一份引用，detach 后线程自行释放句柄，不会泄漏。
static void WatchThread(CDirMonitor* mon, std::shared_ptr<CDirMonitor::WatchCtx> ctx)
{
    DbgLog(_T("[DIR] WatchThread enter\n"));
    HANDLE hDir  = ctx->hDir;
    HANDLE hStop = ctx->hStop;
    HANDLE hDone = ctx->hDone;
    // 64KB 通知缓冲（整棵子树）放在堆上：栈上 64KB 大缓冲会触发 C6262，
    // 且异步缓冲区生命周期由 vector 随线程退出显式管理，更安全。
    std::vector<BYTE> buf(64 * 1024);
    HANDLE hChange = ::CreateEvent(NULL, TRUE, FALSE, NULL);   // 目录变化事件（手动重置）
    if (!hChange)
    {
        // CreateEvent 失败（资源不足）：本线程尚未发起任何读取，直接置 hDone
        // 通知 join 方退出，避免把 NULL 句柄传给后续 API。
        // hDir/hStop/hDone 由 ctx 析构回收（本线程持有一份引用）。
        DbgLog(_T("[DIR] WatchThread CreateEvent failed, exit\n"));
        if (hDone)
            ::SetEvent(hDone);
        return;
    }
    OVERLAPPED ov = {};
    ov.hEvent = hChange;
    HANDLE evs[2] = { hChange, hStop };

    for (;;)
    {
        // 停止事件优先检测：无论处于哪条路径，进入下次迭代前先看是否要退出
        if (::WaitForSingleObject(hStop, 0) == WAIT_OBJECT_0)
        {
            DbgLog(_T("[DIR] WatchThread stop@loopTop, break\n"));
            break;
        }

        DWORD bytes = 0;
        ::ResetEvent(hChange);
        BOOL ok = ::ReadDirectoryChangesW(
            hDir, buf.data(), (DWORD)buf.size(), TRUE,   // bWatchSubtree=TRUE：递归整棵子树
            FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
            FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE |
            FILE_NOTIFY_CHANGE_ATTRIBUTES,
            &bytes, &ov, NULL);
        if (ok)
        {
            // 同步立即完成：等待防抖静默期（合并密集变化）；bytes==0 也等待，
            // 避免 0ms 立即重发导致的 RDCW 忙循环（每次调用分配 IRP/Fmic 内核
            // 上下文，忙循环会造成 Nonpaged Pool 以 GB/s 泄漏）
            if (::WaitForSingleObject(hStop, kDirDebounceMs) == WAIT_OBJECT_0)
            {
                DbgLog(_T("[DIR] WatchThread stop@syncPath, break\n"));
                break;
            }
            if (bytes > 0)
                mon->NotifyChange();
            continue;
        }
        if (::GetLastError() == ERROR_IO_PENDING)
        {
            DWORD r = ::WaitForMultipleObjects(2, evs, FALSE, INFINITE);
            if (r == WAIT_OBJECT_0 + 1)
            {
                DbgLog(_T("[DIR] WatchThread stop@pending, break\n"));
                break;   // 停止事件 → 退出
            }
            if (r == WAIT_OBJECT_0 &&
                ::GetOverlappedResult(hDir, &ov, &bytes, FALSE))
            {
                // 与同步完成路径一致：等待防抖静默期，合并密集变化
                if (::WaitForSingleObject(hStop, kDirDebounceMs) == WAIT_OBJECT_0)
                {
                    DbgLog(_T("[DIR] WatchThread stop@overlap, break\n"));
                    break;   // 停止
                }
                if (bytes > 0)
                    mon->NotifyChange();
                continue;
            }
            break;   // 取结果失败（句柄已关闭等）
        }
        // 其他错误：缓冲溢出（ERROR_NOTIFY_ENUM_DIR）→ 触发一次重扫兜底
        if (::GetLastError() == ERROR_NOTIFY_ENUM_DIR)
            mon->NotifyChange();
        break;
    }

    // 退出前清理：先取消可能挂起的 ReadDirectoryChangesW（OVERLAPPED），并等待
    // 取消真正完成，确保内核不再引用本线程栈上的 ov/buf，再让目录句柄失效——
    // 否则关闭目录句柄会因等待挂起 I/O 完成而永久阻塞。
    // hDir 的 CloseHandle 交给 ctx 析构（本函数返回后执行），保证顺序正确。
    ::CancelIoEx(hDir, &ov);
    DWORD cancelBytes = 0;
    ::GetOverlappedResult(hDir, &ov, &cancelBytes, TRUE);
    ::CloseHandle(hChange);
    DbgLog(_T("[DIR] WatchThread exit, set hDone\n"));
    if (hDone)
        ::SetEvent(hDone);   // 通知 join 方：线程已退出
}

void CDirMonitor::Start()
{
    std::lock_guard<std::mutex> lk(m_mtx);
    if (m_started)
        return;
    m_stopping = false;
    m_started = true;
}

void CDirMonitor::Stop()
{
    DbgLog(_T("[DIR] Stop enter\n"));
    std::vector<Watch> wlist;
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_stopping = true;
        m_started = false;
        wlist.swap(m_watches);
    }
    DbgLog(_T("[DIR] Stop swapped %d watches\n"), (int)wlist.size());
    // 唤醒所有监听线程退出后 join
    for (auto& w : wlist)
    {
        DbgLog(_T("[DIR] Stop RemoveWatch begin '%ls'\n"), (LPCTSTR)w.path);
        RemoveWatch(w);
        DbgLog(_T("[DIR] Stop RemoveWatch done '%ls'\n"), (LPCTSTR)w.path);
    }
    DbgLog(_T("[DIR] Stop exit\n"));
}

void CDirMonitor::RemoveWatch(Watch& w)
{
    DbgLog(_T("[DIR] RemoveWatch enter '%ls'\n"), (LPCTSTR)w.path);
    if (!w.ctx)
        return;
    HANDLE hStop = w.ctx->hStop;
    HANDLE hDone = w.ctx->hDone;
    if (hStop)
    {
        ::SetEvent(hStop);          // 唤醒监听线程（即使阻塞在等待中）
        DbgLog(_T("[DIR] RemoveWatch hStop set\n"));
    }
    // 句柄不再由本函数关闭：它们由 WatchCtx 共享持有，最后一份引用释放时才关闭。
    // 这样既不会在线程仍在用时 use-after-close，也不会在 join 超时后泄漏句柄。
    if (w.th.joinable())
    {
        // 线程已通过 hStop 唤醒；等 hDone 置位后 join。
        // 超时兜底：极端情况下（线程卡在内核取消路径）detach，由线程自身在
        // 退出时释放 ctx 与全部句柄，退出流程不会被永久阻塞。
        DbgLog(_T("[DIR] RemoveWatch waiting hDone...\n"));
        if (hDone && ::WaitForSingleObject(hDone, 10000) != WAIT_OBJECT_0)
        {
            DbgLog(_T("[DIR] RemoveWatch hDone TIMEOUT -> detach (ctx 自回收)\n"));
            w.th.detach();
            return;
        }
        DbgLog(_T("[DIR] RemoveWatch hDone ok, joining...\n"));
        if (w.th.joinable())
            w.th.join();
        DbgLog(_T("[DIR] RemoveWatch joined\n"));
    }
    DbgLog(_T("[DIR] RemoveWatch exit '%ls'\n"), (LPCTSTR)w.path);
}

void CDirMonitor::AddWatch(const CString& path)
{
    CString exp = SystemServices::ExpandEnv(path);
    // UNC 网络路径（\\server\share）直接跳过：本函数在 Sync() 内持有 m_mtx 调用，
    // 对不可达 UNC 做 GetFileAttributes / CreateFile 会阻塞数十秒（SMB 超时重试），
    // 期间 Stop()/Sync() 全部取不到锁 → 退出与配置变更被卡死。
    // 周期扫描仍会兜底网络目录，不依赖 ReadDirectoryChangesW。
    if (exp.GetLength() >= 2 && exp[0] == _T('\\') && exp[1] == _T('\\'))
    {
        DbgLog(_T("[DIR] AddWatch skip UNC '%ls'\n"), (LPCTSTR)exp);
        return;
    }
    DWORD attr = ::GetFileAttributes(exp);
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY))
        return;   // 目录不存在/不可达：不订阅（周期扫描仍会兜底）
    HANDLE hDir = OpenDirHandle(exp);
    if (!hDir)
        return;
    Watch w;
    w.path = exp;
    w.path.TrimRight(_T('\\'));
    w.path.MakeLower();
    w.ctx = std::make_shared<WatchCtx>();
    w.ctx->hDir  = hDir;
    w.ctx->hStop = ::CreateEvent(NULL, TRUE, FALSE, NULL);
    w.ctx->hDone = ::CreateEvent(NULL, TRUE, FALSE, NULL);
    // 事件创建失败：ctx 析构会关闭 hDir，不再继续（避免线程拿到 NULL 句柄）
    if (!w.ctx->hStop || !w.ctx->hDone)
        return;
    w.th = std::thread(WatchThread, this, w.ctx);
    m_watches.push_back(std::move(w));
}

void CDirMonitor::Sync(const std::vector<CString>& paths)
{
    // 规范化目标集合（展开变量、去尾斜杠、小写）
    std::set<CString> wanted;
    for (const CString& p : paths)
    {
        CString exp = SystemServices::ExpandEnv(p);
        exp.TrimRight(_T('\\'));
        exp.MakeLower();
        if (!exp.IsEmpty())
            wanted.insert(exp);
    }

    // 锁内调整 m_watches（新增订阅启动线程；移除项只摘除句柄/线程，不 join）
    std::vector<Watch> toRemove;   // 待 join 的移除项（锁外处理，避免与监听线程取回调锁死锁）
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_started || m_stopping)
            return;

        for (auto it = m_watches.begin(); it != m_watches.end(); )
        {
            CString key = it->path;
            key.TrimRight(_T('\\'));
            if (wanted.find(key) == wanted.end())
            {
                // 摘除整条订阅（含线程与共享句柄所有权），锁外再唤醒 + join
                Watch w;
                w.path = it->path;
                w.ctx = std::move(it->ctx);
                w.th  = std::move(it->th);
                it = m_watches.erase(it);
                toRemove.push_back(std::move(w));
            }
            else
                ++it;
        }

        // 新增订阅（仅启动线程，不 join，安全）
        for (const CString& p : wanted)
        {
            bool exist = false;
            for (const Watch& w : m_watches)
                if (w.path == p)
                {
                    exist = true;
                    break;
                }
            if (!exist)
                AddWatch(p);
        }
    }

    // 锁外唤醒 + 关闭句柄 + join（此时监听线程不再等待 m_mtx，不会死锁）
    for (Watch& w : toRemove)
        RemoveWatch(w);
}
