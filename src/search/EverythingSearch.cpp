// EverythingSearch.cpp - Everything IPC 客户端实现（后台线程版）
#include "stdafx.h"
#include "EverythingSearch.h"
#include "AppMessages.h"

#include <process.h>

namespace
{
    // 隐藏接收窗口类名
    const TCHAR kReplyClass[] = _T("ALMRun_EverythingReply");
    // 后台窗口内部消息（主线程 -> 后台线程）
    // 取值须避开 AppMessages.h 中 WM_ALMRUN_*（WM_APP+1..+26），
    // 否则与 WM_ALMRUN_SCAN_DONE(WM_APP+26) 数值重叠，排错时极易误判。
    const UINT kMsgSearch    = WM_APP + 30;   // lParam = SearchParams*
    const UINT kMsgIconsReq  = WM_APP + 31;   // lParam = std::vector<int>*
}

CEverythingSearch::CEverythingSearch()
{
    ::InitializeSRWLock(&m_lock);
}

CEverythingSearch::~CEverythingSearch()
{
    Uninit();
}

bool CEverythingSearch::IsRunning()
{
    return ::FindWindowW(EVERYTHING_IPC_WNDCLASSW, NULL) != NULL;
}

bool CEverythingSearch::Init(HWND hOwner)
{
    m_hOwner = hOwner;
    if (m_thread)
        return true;

    // 注册窗口类（仅一次）
    static bool s_registered = false;
    if (!s_registered)
    {
        WNDCLASSEX wc = { sizeof(wc) };
        wc.lpfnWndProc   = CEverythingSearch::IpcWndProc;
        wc.hInstance     = ::GetModuleHandle(NULL);
        wc.lpszClassName = kReplyClass;
        if (!::RegisterClassEx(&wc) &&
            ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            return false;
        s_registered = true;
    }

    m_readyEvent = ::CreateEvent(NULL, TRUE, FALSE, NULL);
    if (!m_readyEvent)
        return false;
    m_thread = (HANDLE)::_beginthreadex(NULL, 0,
                                        &CEverythingSearch::ThreadProc,
                                        this, 0, (unsigned*)&m_threadId);
    if (!m_thread)
    {
        ::CloseHandle(m_readyEvent);
        m_readyEvent = NULL;
        m_threadId = 0;
        return false;
    }
    // 等待后台线程创建隐藏窗口完成。
    // 注意：此处不得 CloseHandle(m_readyEvent)——等待超时的情况下后台线程
    // 稍后仍会 SetEvent，主线程先关闭即 use-after-close（置位的可能是已被
    // 复用的句柄）。事件句柄统一由 Uninit 在确认线程已退出后关闭。
    ::WaitForSingleObject(m_readyEvent, 5000);
    return GetIpcWnd() != NULL;
}

// m_hIpcWnd 的加锁读/写（后台线程写、主线程读，无锁访问是数据竞争）
HWND CEverythingSearch::GetIpcWnd()
{
    ::AcquireSRWLockShared(&m_lock);
    HWND h = m_hIpcWnd;
    ::ReleaseSRWLockShared(&m_lock);
    return h;
}

void CEverythingSearch::SetIpcWnd(HWND h)
{
    ::AcquireSRWLockExclusive(&m_lock);
    m_hIpcWnd = h;
    ::ReleaseSRWLockExclusive(&m_lock);
}

void CEverythingSearch::Uninit()
{
    // 上一次 Uninit 未能结束线程：后台线程仍在运行并访问本对象，
    // 此后不得触碰任何成员（含析构路径），否则即 UAF。
    if (m_abandoned)
        return;

    HWND  hIpc = GetIpcWnd();
    DWORD tid  = m_threadId;
    // 两条退出路径：窗口消息（正常）与线程消息（窗口未建成/已销毁时的兜底）
    if (hIpc)
        ::PostMessage(hIpc, WM_QUIT, 0, 0);   // 结束后台消息循环
    if (tid)
        ::PostThreadMessage(tid, WM_QUIT, 0, 0);

    if (m_thread)
    {
        // 线程可能正阻塞在向 Everything 的 SendMessage 上，故给足超时。
        // 超时说明线程已无法安全回收：此时必须保留句柄与全部成员
        // （宁可泄漏，也不能让仍在运行的线程访问已销毁对象 / 已关闭句柄）。
        if (::WaitForSingleObject(m_thread, 10000) == WAIT_OBJECT_0)
        {
            ::CloseHandle(m_thread);
            m_thread   = NULL;
            m_threadId = 0;
            // 线程已退出，此后不会再 SetEvent，此时关闭就绪事件才安全
            if (m_readyEvent)
            {
                ::CloseHandle(m_readyEvent);
                m_readyEvent = NULL;
            }
        }
        else
        {
            m_abandoned = true;
            return;
        }
    }
    SetIpcWnd(NULL);
    m_hOwner = NULL;
    m_backCommands.clear();   // 线程已退出，此时清空才安全
}

// 后台线程退出后，把队列中未及处理的请求取出并释放其堆负载，避免退出即泄漏
void CEverythingSearch::DrainPending()
{
    MSG msg;
    while (::PeekMessage(&msg, NULL, kMsgSearch, kMsgIconsReq, PM_REMOVE))
    {
        if (msg.message == kMsgSearch)
            delete reinterpret_cast<SearchParams*>(msg.lParam);
        else if (msg.message == kMsgIconsReq)
            delete reinterpret_cast<std::vector<int>*>(msg.lParam);
    }
}

unsigned __stdcall CEverythingSearch::ThreadProc(void* param)
{
    CEverythingSearch* self = static_cast<CEverythingSearch*>(param);
    self->ThreadMain();
    return 0;
}

void CEverythingSearch::ThreadMain()
{
    SetIpcWnd(::CreateWindowEx(0, kReplyClass, _T(""),
                               WS_POPUP, 0, 0, 0, 0, NULL, NULL,
                               ::GetModuleHandle(NULL), this));
    ::SetEvent(m_readyEvent);   // 通知主线程窗口就绪
    if (!GetIpcWnd())
        return;
    MSG msg;
    while (::GetMessage(&msg, NULL, 0, 0) > 0)
    {
        ::TranslateMessage(&msg);
        ::DispatchMessage(&msg);
    }
    // 退出循环后队列可能仍有未处理的查询/图标请求（堆负载），统一释放
    DrainPending();
    SetIpcWnd(NULL);
}

bool CEverythingSearch::Search(const CString& search, int maxResults,
                               DWORD flags, int initIcons)
{
    HWND hIpc = GetIpcWnd();
    if (!hIpc)
        return false;
    SearchParams* p = new SearchParams;
    p->search = search;
    p->maxResults = maxResults;
    p->flags = flags;
    p->initIcons = initIcons;
    // 投递失败（窗口已销毁 / 队列满）：必须就地释放，否则堆泄漏
    if (!::PostMessage(hIpc, kMsgSearch, 0, (LPARAM)p))
    {
        delete p;
        return false;
    }
    return true;
}

void CEverythingSearch::Cancel()
{
    HWND hIpc = GetIpcWnd();
    if (!hIpc)
        return;
    // 空查询：后台清空结果并回空结果通知宿主
    SearchParams* p = new SearchParams;
    if (!::PostMessage(hIpc, kMsgSearch, 0, (LPARAM)p))
        delete p;
}

void CEverythingSearch::RequestIcons(const std::vector<int>& indices, int gen)
{
    HWND hIpc = GetIpcWnd();
    if (!hIpc || indices.empty())
        return;
    std::vector<int>* p = new std::vector<int>(indices);
    // 把世代号经 wParam 带到 IPC 回传路径，最终回填时由宿主比对
    if (!::PostMessage(hIpc, kMsgIconsReq, (WPARAM)gen, (LPARAM)p))
        delete p;
}

LRESULT CALLBACK CEverythingSearch::IpcWndProc(HWND hWnd, UINT msg,
                                               WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE)
    {
        CREATESTRUCT* cs = reinterpret_cast<CREATESTRUCT*>(lParam);
        ::SetWindowLongPtr(hWnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
        return TRUE;
    }
    CEverythingSearch* self = reinterpret_cast<CEverythingSearch*>(
        ::GetWindowLongPtr(hWnd, GWLP_USERDATA));
    if (self)
    {
        if (msg == WM_COPYDATA)
        {
            self->OnResultCopyData(reinterpret_cast<COPYDATASTRUCT*>(lParam));
            return TRUE;
        }
        if (msg == kMsgSearch)
        {
            self->OnIpcSearch(reinterpret_cast<SearchParams*>(lParam));
            return 0;
        }
        if (msg == kMsgIconsReq)
        {
            self->OnIpcRequestIcons(reinterpret_cast<std::vector<int>*>(lParam), (int)wParam);
            return 0;
        }
    }
    return ::DefWindowProc(hWnd, msg, wParam, lParam);
}

// 向宿主窗口投递结果（所有权随 PostMessage 转移）；失败则就地释放
void CEverythingSearch::PostResult(UINT msg, std::vector<CCommand>* p, int gen)
{
    if (!m_hOwner || !::PostMessage(m_hOwner, msg, (WPARAM)gen, (LPARAM)p))
        delete p;
}

void CEverythingSearch::OnIpcSearch(SearchParams* p)
{
    if (!p)
        return;
    if (p->search.IsEmpty())
    {
        // 空查询 = 取消：清空结果并通知宿主
        m_backCommands.clear();
        PostResult(WM_ALMRUN_EVERYTHING_DONE, new std::vector<CCommand>());
        delete p;
        return;
    }

    m_pendingIconCount = p->initIcons;

    HWND hEv = ::FindWindowW(EVERYTHING_IPC_WNDCLASSW, NULL);
    if (!hEv)
    {
        m_backCommands.clear();
        PostResult(WM_ALMRUN_EVERYTHING_DONE, new std::vector<CCommand>());
        delete p;
        return;
    }

    // 构造变长查询结构（尾部接 search 字符串）
    const int len = p->search.GetLength();
    const size_t cb = sizeof(EVERYTHING_IPC_QUERYW) - sizeof(WCHAR) +
                      (size_t)(len + 1) * sizeof(WCHAR);
    EVERYTHING_IPC_QUERYW* q =
        (EVERYTHING_IPC_QUERYW*)new BYTE[cb];
    q->reply_hwnd             = (DWORD)(ULONG_PTR)m_hIpcWnd;
    q->reply_copydata_message = WM_ALMRUN_EVERYTHING_DONE;
    q->search_flags           = p->flags;
    q->offset                 = 0;
    q->max_results            = (DWORD)(p->maxResults > 0 ? p->maxResults : 0);
    wcscpy_s(q->search_string, len + 1, p->search.GetString());

    COPYDATASTRUCT cds = { 0 };
    cds.dwData = EVERYTHING_IPC_COPYDATAQUERYW;
    cds.cbData = (DWORD)cb;
    cds.lpData = q;

    ::SendMessage(hEv, WM_COPYDATA, (WPARAM)m_hIpcWnd, (LPARAM)&cds);
    delete[] (BYTE*)q;
    delete p;
}

void CEverythingSearch::OnIpcRequestIcons(std::vector<int>* indices, int gen)
{
    if (!indices)
        return;
    for (size_t k = 0; k < indices->size(); ++k)
    {
        int idx = (*indices)[k];
        if (idx < 0 || idx >= static_cast<int>(m_backCommands.size()))
            continue;
        CCommand& c = m_backCommands[idx];
        if (c.iconIdx >= 0 || c.path.IsEmpty())
            continue;
        SHFILEINFO sfi = { 0 };
        if (::SHGetFileInfo(c.path.GetString(), 0, &sfi, sizeof(sfi),
                            SHGFI_SYSICONINDEX | SHGFI_LARGEICON))
            c.iconIdx = sfi.iIcon;
    }
    delete indices;
    // 通知宿主刷新图标（携带世代号，宿主比对后丢弃过期回填）
    PostResult(WM_ALMRUN_EVERYTHING_ICONS,
               new std::vector<CCommand>(m_backCommands), gen);
}

// 从 IPC LIST 基址按偏移安全取 WCHAR 串：校验偏移落在 cbData 内并在缓冲内找 null 终止，
// 避免畸形数据（filename_offset/path_offset 超界）导致越界读（Everything 为本地受信服务，风险低但应防御）。
static CString SafeIpcStrW(const CHAR* base, DWORD offset, DWORD cbData)
{
    if (offset == 0 || offset + sizeof(WCHAR) > cbData)
        return CString();
    const WCHAR* p = reinterpret_cast<const WCHAR*>(base + offset);
    DWORD maxChars = (cbData - offset) / sizeof(WCHAR);
    for (DWORD i = 0; i < maxChars; ++i)
        if (p[i] == L'\0')
            return CString(p, (int)i);
    return CString();   // 无终止符 → 视为无效，避免越界
}

void CEverythingSearch::OnResultCopyData(const COPYDATASTRUCT* pcds)
{
    if (!pcds || pcds->dwData != WM_ALMRUN_EVERYTHING_DONE)
        return;

    std::vector<CCommand> cmds;
    const DWORD baseSize = sizeof(EVERYTHING_IPC_LISTW) -
                           sizeof(EVERYTHING_IPC_ITEMW);
    if (pcds->cbData >= baseSize)
    {
        const EVERYTHING_IPC_LISTW* list =
            reinterpret_cast<const EVERYTHING_IPC_LISTW*>(pcds->lpData);
        // 防御：按 cbData 校验实际可容纳的条目数（不轻信 numitems）
        DWORD n = list->numitems;
        DWORD maxFit = (DWORD)((pcds->cbData - baseSize) /
                               sizeof(EVERYTHING_IPC_ITEMW));
        if (n > maxFit) n = maxFit;

        cmds.reserve(n);
        for (DWORD i = 0; i < n; ++i)
        {
            const EVERYTHING_IPC_ITEMW& item = list->items[i];
            CCommand c;
            c.name = SafeIpcStrW(reinterpret_cast<const CHAR*>(list), item.filename_offset, pcds->cbData);
            // 完整路径 = 路径 + 分隔符 + 文件名（ITEMPATH 不含文件名）
            CString dir = SafeIpcStrW(reinterpret_cast<const CHAR*>(list), item.path_offset, pcds->cbData);
            if (!dir.IsEmpty())
            {
                WCHAR last = dir.GetAt(dir.GetLength() - 1);
                if (last != L'\\' && last != L'/')
                    dir += _T("\\");   // 统一反斜杠，避免混合分隔符
            }
            c.path = dir + c.name;
            c.group = _T("Everything");
            c.isDir = (item.flags & EVERYTHING_IPC_FOLDER) != 0;
            c.iconIdx = -1;
            // 仅前 initIcons 条取图标（后台线程，不阻塞 UI）
            if ((int)i < m_pendingIconCount && !c.path.IsEmpty())
            {
                SHFILEINFO sfi = { 0 };
                if (::SHGetFileInfo(c.path.GetString(), 0, &sfi, sizeof(sfi),
                                    SHGFI_SYSICONINDEX | SHGFI_LARGEICON))
                    c.iconIdx = sfi.iIcon;
            }
            cmds.push_back(c);
        }
    }
    m_backCommands = cmds;
    // 结果整表回传宿主（堆指针，宿主消费后释放）
    PostResult(WM_ALMRUN_EVERYTHING_DONE,
               new std::vector<CCommand>(m_backCommands));
}
