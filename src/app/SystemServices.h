// SystemServices.h - 系统服务（C4/C5/C6）
// 执行命令 / 命令前缀 / 内置环境变量 / 图标提取 / Everything 集成
#pragma once

#include "stdafx.h"
#include "Command.h"

#include <vector>

namespace SystemServices
{
    // 程序所在目录（缓存）
    CString AppHome();
    // ---- C5: 内置环境变量 ----
    // 替换 ALMRun 内置变量（%ALMRUN_SYS%/DRIVE/ROOT/EXPLORER/HOME/%Desktop%/%Programs% 等）
    CString ReplaceBuiltinVars(const CString& input);
    // 展开内置变量 + 系统环境变量（%USERPROFILE% 等）
    CString ExpandEnv(const CString& input);
    // ---- C5: 命令前缀修饰（对齐原版 ALMRun） ----
    struct CmdModifier
    {
        bool hideWindow   = false;  // '@' 隐藏运行
        bool runAsAdmin   = false;  // '>' 管理员运行（NT6 及以上生效）
        bool forceAdmin   = false;  // '*' 强制管理员运行（无条件 RunAs）
        bool forceArgs    = false;  // '+' 强制参数（弹出参数框）
        bool isSingleProc = false;  // '?' 唯一进程（已运行则激活已有窗口）
        bool hasSep       = false;  // '|' 参数分隔标志（前缀到此为止）
    };
    // 解析并剥离前缀；返回剩余路径（兼容原版全部前缀，可组合：?@*+>| 与 \1\2 内部标记）
    CString ParsePrefix(const CString& raw, CmdModifier& mod);

    // 判断命令是否带指定前缀（供 UI / 唯一进程探测复用）
    bool HasPrefix(const CString& raw, TCHAR prefix);

    // 唯一进程检测结果（对齐原版 CheckActiveProg 三态行为）
    enum SingleProcResult
    {
        SPS_NotRunning    = 0, // 目标未运行，可正常启动
        SPS_Activated,         // 已在运行，已激活其窗口
        SPS_RunningNoWindow,   // 已在运行但无可见窗口（调用方可提示“已在运行”）
    };
    // 唯一进程检测：目标 exe（.lnk 解析其指向）是否已在运行；返回检测结果
    SingleProcResult CheckSingleProc(const CString& cmdPath);
    // 按 exe 文件名查找同名进程 PID（0=无）
    DWORD FindProcessByName(const CString& exeName);
    // 激活指定 PID 的第一个可见顶层窗口；返回是否成功
    bool ActivateProcessWindow(DWORD pid);
    // 解析 .lnk 快捷方式指向的真实目标路径（失败返回空）
    CString ResolveLnkTarget(const CString& lnkPath);

    // ---- C5: 执行命令 ----
    // 支持 URL / 文件 / 文件夹 / exe / 内置命令；返回是否成功
    // userArg 为用户输入参数（搜索框空格后的内容，原版 EnterArgs 语义）
    // disableWow64：执行期间禁用 WOW64 文件系统重定向（原版 DisableWow64FsRedirection）
    // pSingleProcHit：非空时，若命令带 '?' 前缀且目标已在运行并已激活窗口，置 true
    //   （调用方可据此决定隐藏主窗口等 UI 收尾，对齐原版唯一进程行为）
    // show：启动显示方式（原版 shellExecute 第 4 参；'normal'/'max'/'min'/'hide'，
    //   空=normal；命令 '@' 前缀优先级更高，强制 SW_HIDE）
    bool Launch(const CCommand& cmd, const CString& userArg, HWND hWndOwner,
                bool disableWow64 = false, bool* pSingleProcHit = NULL,
                const CString& show = CString(),
                const CString& workDir = CString(),
                bool expandEnv = true);

    // ---- C5.1: 两段式启动（预处理 / 执行） ----
    // CmdCallFunc 钩子拦截点：调用方先 PrepareLaunch 得到全部预处理成品
    // （前缀剥离、单实例检查、{%p}/{%c}/{%wt}/{%wd} 替换、环境变量展开、
    // 工作目录缺省推导、显示方式解析），再决定交给 Lua 钩子接管还是
    // ExecutePrepared 直接执行。Launch(...) 即 Prepare+Execute 的薄包装。
    struct PreparedLaunch
    {
        CString exe;      // 已展开命令路径（{%x} 已替换、%VAR% 已展开）
        CString args;     // 已替换/展开的参数串（{%p} 未出现时用户参数已追加末尾）
        CString workDir;  // 已展开工作目录（空则已缺省推导为 exe 所在目录）
        int     showCmd = SW_SHOWNORMAL;  // 显示方式（'@' 前缀强制 SW_HIDE）
        CString show;     // 归一化显示方式字符串（normal/min/max/hide，供 Lua 钩子）
        bool    runAsAdmin = false;       // '>'/'*' 管理员运行（runas）
    };
    enum PrepareResult
    {
        PR_Ok = 0,             // 预处理完成：可交钩子接管或 ExecutePrepared 执行
        PR_Cancelled,          // {%p+} 强制参数框被用户取消（静默返回，无错误文本）
        PR_SingleProcHandled,  // '?' 唯一进程命中：已激活窗口/已提示，无需再执行
        PR_Builtin,            // 内置命令（{win}d 显示桌面 / {win}l 锁屏）已执行
    };
    PrepareResult PrepareLaunch(const CCommand& rawCmd, const CString& userArg,
                                HWND hWndOwner, bool* pSingleProcHit,
                                const CString& show, const CString& workDir,
                                bool expandEnv, PreparedLaunch& out);
    // 执行预处理成品：WOW64 禁用 + runas/open ShellExecute；失败时填充错误文本
    bool ExecutePrepared(const PreparedLaunch& prep, bool disableWow64);
    // WinINet GET：获取网页内容（对齐原版 wxURL 语义，http，支持代理）
    // 返回空表示成功（body 为响应体），否则返回错误描述
    CString HttpGet(const CString& url, const CString& proxy, CString& body);
    // 最近一次启动失败的说明（空 = 无错误或用户取消了强制参数输入）
    CString GetLastErrorText();
    void SetLastErrorText(LPCTSTR text);
    // 最近一次启动失败的错误码（0 = 无错误；ERROR_FILE_NOT_FOUND/ERROR_PATH_NOT_FOUND 表示命令不存在）
    int GetLastErrorCode();

    // 特殊参数替换与强制参数处理（原版兼容）：
    //   {%p}/{%p+} → 用户参数（{%p+} 强制：无参数时弹输入框）
    //   {%c} → 剪贴板文本    {%wt} → 前台窗口标题    {%wd} → 前台窗口句柄
    // 命令不含 {%p}/{%p+} 时，用户参数自动追加到末尾。
    // 返回处理后的参数；false 表示用户取消了强制参数输入（不应执行）。
    bool PrepareArgs(const CString& args, CString& path,
                     const CString& userArg, bool forceArgs,
                     const CString& cmdName, CString& outArgs,
                     HWND hWndOwner);

    // 内置按键命令（"显示桌面" {win}d 等）
    void SendWinKey(wchar_t vk);   // Win+key 模拟

    // ---- C6: 图标提取 ----
    // 提取文件/文件夹/扩展名图标；失败返回 NULL
    HICON ExtractFileIcon(const CString& path);
    // 按扩展名取默认图标
    HICON ExtractExtIcon(const CString& path);

}
