// AppMessages.h - 应用内部自定义消息 / IPC 协议
// A3: 单实例 + 命令行唤起 + WM_COPYDATA 传递文件
#pragma once

#include "stdafx.h"

// ---- 自定义窗口消息（WM_APP 起）----
// 唤起主窗口并显示（由全局热键 / 第二实例 / 托盘触发）
#define WM_ALMRUN_ACTIVATE    (WM_APP + 1)
// 请求主实例退出（托盘退出 / 命令行退出）
#define WM_ALMRUN_QUIT        (WM_APP + 2)
// 搜索框焦点变化（1=获得 0=失去），主窗刷新光晕
#define WM_ALMRUN_EDITFOCUS   (WM_APP + 21)
// Lua 测试完成（AddCmdDlg：工作线程执行后回传结果；wParam=1 成功/0 失败，lParam=CString* 错误信息）
#define WM_ALMRUN_LUATEST_DONE (WM_APP + 24)
// Everything 查询完成（EverythingSearch 后台线程通知宿主；lParam=std::vector<CCommand>* 结果命令，含图标）
#define WM_ALMRUN_EVERYTHING_DONE (WM_APP + 23)
// Everything 图标补取完成（后台线程通知宿主刷新；lParam=std::vector<CCommand>* 更新后的命令）
#define WM_ALMRUN_EVERYTHING_ICONS (WM_APP + 25)
// 后台目录扫描完成（worker 线程通知宿主刷新结果列表）
#define WM_ALMRUN_SCAN_DONE        (WM_APP + 26)
// 插件清单变化待重载（PluginHost 轮询线程 → 主线程执行 UnloadAll+LoadAll）
#define WM_ALMRUN_PLUGIN_RESCAN    (WM_APP + 41)
// 鼠标手势的内部消息（WM_APP+60..64）已随功能迁入 gesture 插件
// （plugins\gesture\Plugin.cpp 的私有窗口消息），宿主不再使用。

// ---- WM_COPYDATA 数据类型 ----
// 数据内容: 以 \n 分隔的命令行参数（如快捷启动）
#define kCopyDataCmdArgs   2

// ---- 单实例互斥体 ----
#define kAppMutexName L"ALMRun.WTL.SingleInstance.Mutex"

// ---- 主窗口类名（跨进程 FindWindow 用，须与 DECLARE_WND_CLASS 一致）----
#define kMainFrameClass _T("ALMRun_MainFrame")
