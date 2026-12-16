// EverythingSearch.h - Everything IPC 客户端（方案 B：WM_COPYDATA，后台线程执行，零外部 DLL 依赖）
// 查询、结果解析、图标提取(SHGetFileInfo)全部在专用后台线程完成，
// 完成后经 PostMessage 把构造好的命令整表回传宿主窗口，UI 线程零阻塞。
#pragma once

#include "stdafx.h"
#include "everything_ipc.h"
#include "Command.h"

#include <vector>

class CEverythingSearch
{
public:
    CEverythingSearch();
    ~CEverythingSearch();

    // Everything 是否在运行（FindWindow 托盘通知窗口）
    static bool IsRunning();

    // 初始化：创建后台 IPC 线程与隐藏窗口。hOwner 为结果通知窗口。
    // 返回 false 表示初始化失败（Search 恒失败，不阻塞主程序）。
    bool Init(HWND hOwner);
    void Uninit();

    // 异步查询：投递到后台线程执行，立即返回。
    // search 空串时清空结果（等效取消）。
    // initIcons：初始为前 N 条结果提取图标，其余 -1（滚动经 RequestIcons 补取）。
    bool Search(const CString& search, int maxResults, DWORD flags = 0,
                int initIcons = 10);

    // 取消当前查询并清空结果（后台线程清空后回空结果通知宿主）
    void Cancel();

    // 请求为指定索引的条目补图标（后台线程执行，完成后回 WM_ALMRUN_EVERYTHING_ICONS）
    void RequestIcons(const std::vector<int>& indices, int gen = -1);

private:
    // 跨线程传递的查询参数
    struct SearchParams
    {
        CString search;
        int     maxResults = 0;
        DWORD   flags = 0;
        int     initIcons = 10;
    };

    static unsigned __stdcall ThreadProc(void* param);
    void ThreadMain();                       // 后台线程：建窗 + 消息循环

    static LRESULT CALLBACK IpcWndProc(HWND hWnd, UINT msg,
                                       WPARAM wParam, LPARAM lParam);
    // 后台线程处理
    void OnIpcSearch(SearchParams* p);       // 收到查询请求
    void OnIpcRequestIcons(std::vector<int>* indices, int gen = -1);  // 收到补图标请求
    void OnResultCopyData(const COPYDATASTRUCT* pcds);  // Everything 回结果

    // 线程退出后清空队列中尚未处理的请求并释放其堆负载（后台线程自身调用）
    void DrainPending();

    // 向宿主窗口投递结果（堆负载）；失败时就地释放，避免宿主窗口已销毁导致泄漏
    void PostResult(UINT msg, std::vector<CCommand>* p, int gen = -1);

    // m_hIpcWnd 由后台线程写、主线程读，必须加锁访问
    HWND GetIpcWnd();
    void SetIpcWnd(HWND h);

    // 后台线程数据（仅后台线程访问）
    std::vector<CCommand> m_backCommands;    // 后台持有的命令（含图标）
    int     m_pendingIconCount = 10;         // 当前查询的初始图标数

    HWND    m_hIpcWnd = NULL;    // 后台线程的 IPC 窗口（主线程经此投递请求）
    HWND    m_hOwner  = NULL;    // 宿主窗口（主窗口）
    HANDLE  m_thread  = NULL;    // 后台线程句柄
    DWORD   m_threadId = 0;      // 后台线程 ID（兜底投递 WM_QUIT 用）
    HANDLE  m_readyEvent = NULL; // 线程就绪事件（窗口创建完成后置位）
    SRWLOCK m_lock;              // 保护 m_hIpcWnd
    bool    m_abandoned = false; // 线程未能正常退出：本对象仍被其使用，永久放弃回收
};
