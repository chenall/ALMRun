// everything_ipc.h - Everything 官方 IPC 定义（精简自 Everything-SDK.zip 的 ipc/everything_ipc.h）
// 仅供 ALMRun 以方案 B（WM_COPYDATA）查询正在运行的 Everything 索引，零外部 DLL 依赖。
// 来源: https://www.voidtools.com/Everything-SDK.zip
#pragma once

// Everything 主进程的托盘通知窗口类（FindWindow 目标，Always 创建）
#define EVERYTHING_IPC_WNDCLASSW  L"EVERYTHING_TASKBAR_NOTIFICATION"
// Everything 启动时向所有顶层窗口广播的注册消息
#define EVERYTHING_IPC_CREATEDW   L"EVERYTHING_IPC_CREATED"

// 搜索标志（EVERYTHING_IPC_QUERYW.search_flags）
#define EVERYTHING_IPC_MATCHCASE       0x00000001   // 区分大小写
#define EVERYTHING_IPC_MATCHWHOLEWORD  0x00000002   // 全字匹配
#define EVERYTHING_IPC_MATCHPATH       0x00000004   // 搜索包含路径
#define EVERYTHING_IPC_REGEX           0x00000008   // 启用正则

// 结果条目标志（EVERYTHING_IPC_ITEMW.flags）
#define EVERYTHING_IPC_FOLDER  0x00000001   // 目录（未设置则为文件）
#define EVERYTHING_IPC_DRIVE   0x00000002   // 盘符/根目录

// 查询 COPYDATA 类型（COPYDATASTRUCT.dwData）
#define EVERYTHING_IPC_COPYDATAQUERYW  2   // Unicode 查询（结果亦为 Unicode）

// 从 LIST 结构基址按偏移取字符串
#define EVERYTHING_IPC_ITEMFILENAMEW(list, item) \
    (WCHAR*)((CHAR*)(list) + ((EVERYTHING_IPC_ITEMW*)(item))->filename_offset)
#define EVERYTHING_IPC_ITEMPATHW(list, item) \
    (WCHAR*)((CHAR*)(list) + ((EVERYTHING_IPC_ITEMW*)(item))->path_offset)

// 可变长查询结构：以 WM_COPYDATA 发送，lpData 指向本结构。
// 尺寸 = sizeof(QUERYW) - sizeof(WCHAR) + wcslen(search)*sizeof(WCHAR) + sizeof(WCHAR)
// Everything 对同一窗口只保留一个查询：发送新查询会取消旧查询。
typedef struct EVERYTHING_IPC_QUERYW
{
    DWORD reply_hwnd;              // 接收结果的窗口句柄（32 位即可）
    DWORD reply_copydata_message;  // 结果 COPYDATASTRUCT.dwData 值（客户端自定）
    DWORD search_flags;            // 见 EVERYTHING_IPC_* 搜索标志
    DWORD offset;                  // 跳过前 offset 条（滚动用，0 从首条起）
    DWORD max_results;             // 返回条数上限
    WCHAR search_string[1];        // 变长搜索串（null 结尾）
} EVERYTHING_IPC_QUERYW;

// 可变长结果条目
typedef struct EVERYTHING_IPC_ITEMW
{
    DWORD flags;            // EVERYTHING_IPC_FOLDER / DRIVE
    DWORD filename_offset;  // 文件名相对 LIST 基址偏移
    DWORD path_offset;      // 路径相对 LIST 基址偏移
} EVERYTHING_IPC_ITEMW;

// 可变长结果列表：Everything 以 WM_COPYDATA 发送到 reply_hwnd。
// 注意：数据仅在消息处理期间有效，必须拷贝。
typedef struct EVERYTHING_IPC_LISTW
{
    DWORD totfolders;   // 匹配目录总数
    DWORD totfiles;     // 匹配文件总数
    DWORD totitems;     // 总数
    DWORD numfolders;   // 实际返回目录数
    DWORD numfiles;     // 实际返回文件数
    DWORD numitems;     // 实际返回条目数
    DWORD offset;       // 首个结果偏移
    EVERYTHING_IPC_ITEMW items[1];   // 变长条目数组
} EVERYTHING_IPC_LISTW;
