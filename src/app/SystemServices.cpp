// SystemServices.cpp - 系统服务实现
#include "stdafx.h"
#include "SystemServices.h"
#include "Command.h"
#include "ParamDlg.h"
#include <tlhelp32.h>
#include <wininet.h>
#pragma comment(lib, "wininet.lib")

namespace SystemServices
{
    // ================= C5: 环境变量 =================
    // 程序所在目录（缓存）
    CString AppHome()
    {
        static CString s_home;
        if (s_home.IsEmpty())
        {
            TCHAR sz[32768] = { 0 };   // 长路径（启用长路径的系统）可超过 MAX_PATH
            ::GetModuleFileName(NULL, sz, 32768);
            CString dir(sz);
            int p = dir.ReverseFind(_T('\\'));
            if (p >= 0) dir = dir.Left(p);
            s_home = dir;
        }
        return s_home;
    }

    // 替换 ALMRun 内置变量（不展开系统环境变量）
    CString ReplaceBuiltinVars(const CString& input)
    {
        CString r = input;
        CString home = AppHome();
        r.Replace(_T("%ALMRUN_HOME%"), home);
        r.Replace(_T("%ALMRUN_DRIVE%"), home.Left(2));   // 如 "C:"
        r.Replace(_T("%ALMRUN_ROOT%"), home);            // 默认根目录 = exe 目录
        r.Replace(_T("%ALMRUN_EXPLORER%"), _T("explorer")); // 默认文件管理器

        // %ALMRUN_SYS% → x86/x64（原生架构）
        SYSTEM_INFO si;
        ::GetNativeSystemInfo(&si);
        r.Replace(_T("%ALMRUN_SYS%"),
                  si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64
                      ? _T("x64") : _T("x86"));

        // 特殊文件夹：%Desktop%/%Programs%/%CommonDesktop%/%CommonPrograms%
        struct { LPCTSTR var; int csidl; } folders[] =
        {
            { _T("%Desktop%"),         CSIDL_DESKTOPDIRECTORY },
            { _T("%Programs%"),        CSIDL_PROGRAMS },
            { _T("%CommonDesktop%"),   CSIDL_COMMON_DESKTOPDIRECTORY },
            { _T("%CommonPrograms%"),  CSIDL_COMMON_PROGRAMS },
        };
        for (int i = 0; i < 4; ++i)
        {
            TCHAR buf[MAX_PATH] = { 0 };
            if (::SHGetFolderPath(NULL, folders[i].csidl, NULL,
                                  SHGFP_TYPE_CURRENT, buf) == S_OK)
                r.Replace(folders[i].var, buf);
        }
        return r;
    }

    // 展开内置变量 + 系统环境变量
    CString ExpandEnv(const CString& input)
    {
        CString result = ReplaceBuiltinVars(input);

        // 系统环境变量
        TCHAR buf[32768] = { 0 };   // 展开后可能超过 MAX_PATH*4；判据改为 <= 缓冲长度，避免结果被整体丢弃
        DWORD len = ::ExpandEnvironmentStrings(result, buf, 32768);
        if (len > 0 && len <= 32768)
            result = buf;

        return result;
    }

    // ================= C5: 命令前缀（对齐原版 ALMRun） =================
    // 前缀集合：? @ * > + | 与 \1 \2 内部标记，可任意组合（如 >@notepad.exe）
    CString ParsePrefix(const CString& raw, CmdModifier& mod)
    {
        mod = CmdModifier();
        CString s = raw;
        s.TrimLeft();
        while (!s.IsEmpty())
        {
            TCHAR c = s[0];
            if (c == _T('@'))      { mod.hideWindow   = true; s = s.Mid(1); }
            else if (c == _T('>')) { mod.runAsAdmin   = true; s = s.Mid(1); }
            else if (c == _T('*')) { mod.forceAdmin   = true; s = s.Mid(1); }
            else if (c == _T('+')) { mod.forceArgs    = true; s = s.Mid(1); }
            else if (c == _T('?')) { mod.isSingleProc = true; s = s.Mid(1); }
            else if (c == _T('|')) { mod.hasSep       = true; s = s.Mid(1); break; } // 参数分隔，前缀到此为止
            else if (c == _T('\1') || c == _T('\2')) { s = s.Mid(1); } // 内部标记（路径已解析/强制 WinExec），剥离
            else break;
            s.TrimLeft();
        }
        return s;
    }

    // 判断命令是否带指定前缀（供 UI / 唯一进程探测复用）
    bool HasPrefix(const CString& raw, TCHAR prefix)
    {
        CmdModifier mod;
        ParsePrefix(raw, mod);
        switch (prefix)
        {
        case _T('@'): return mod.hideWindow;
        case _T('>'): return mod.runAsAdmin;
        case _T('*'): return mod.forceAdmin;
        case _T('+'): return mod.forceArgs;
        case _T('?'): return mod.isSingleProc;
        case _T('|'): return mod.hasSep;
        }
        return false;
    }

    // 按 exe 文件名查找同名进程 PID（0=无）
    DWORD FindProcessByName(const CString& exeName)
    {
        DWORD pid = 0;
        HANDLE hSnap = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (hSnap == INVALID_HANDLE_VALUE)
            return 0;
        PROCESSENTRY32 pe = { sizeof(pe) };
        CString target = exeName;
        target.MakeLower();
        if (target.Right(4) == _T(".exe"))
            target = target.Left(target.GetLength() - 4);   // 忽略 .exe（命令可写 notepad 或 notepad.exe）
        if (::Process32First(hSnap, &pe))
        {
            do
            {
                CString name = pe.szExeFile;
                name.MakeLower();
                if (name.Right(4) == _T(".exe"))
                    name = name.Left(name.GetLength() - 4);
                if (name == target && pe.th32ProcessID != ::GetCurrentProcessId())
                {
                    pid = pe.th32ProcessID;
                    break;
                }
            } while (::Process32Next(hSnap, &pe));
        }
        ::CloseHandle(hSnap);
        return pid;
    }

    // 激活指定 PID 的第一个可见顶层窗口；返回是否成功
    bool ActivateProcessWindow(DWORD pid)
    {
        if (pid == 0)
            return false;
        struct EnumCtx { DWORD pid; HWND found; };
        EnumCtx ctx = { pid, NULL };
        ::EnumWindows([](HWND h, LPARAM lp) -> BOOL {
            EnumCtx* c = (EnumCtx*)lp;
            DWORD wpid = 0;
            ::GetWindowThreadProcessId(h, &wpid);
            if (wpid == c->pid && ::IsWindowVisible(h))
            {
                c->found = h;
                return FALSE;
            }
            return TRUE;
        }, (LPARAM)&ctx);
        if (ctx.found)
        {
            ::SetForegroundWindow(ctx.found);
            return true;
        }
        return false;
    }

    // 解析 .lnk 快捷方式指向的真实目标路径（失败返回空）
    CString ResolveLnkTarget(const CString& lnkPath)
    {
        CString target;
        IShellLinkW* psl = NULL;
        if (::CoCreateInstance(CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                               IID_IShellLinkW, (void**)&psl) != S_OK)
            return target;
        IPersistFile* ppf = NULL;
        if (psl->QueryInterface(IID_IPersistFile, (void**)&ppf) == S_OK)
        {
            if (ppf->Load(lnkPath, STGM_READ) == S_OK)
            {
                TCHAR buf[32768] = { 0 };   // 超长目标路径：MAX_PATH 会被截断（S_FALSE）导致单实例检测失效
                WIN32_FIND_DATA wfd = { 0 };
                if (psl->GetPath(buf, 32768, &wfd, SLGP_RAWPATH) == S_OK)
                    target = buf;
            }
            ppf->Release();
        }
        psl->Release();
        return target;
    }

    // 唯一进程检测：目标 exe（.lnk 解析其指向）是否已在运行（对齐原版 CheckActiveProg）
    SingleProcResult CheckSingleProc(const CString& cmdPath)
    {
        CString target = cmdPath;
        if (target.Right(4).CompareNoCase(_T(".lnk")) == 0)
        {
            CString real = ResolveLnkTarget(target);
            if (!real.IsEmpty())
                target = real;
        }
        CString exe = target;
        int bs = exe.ReverseFind(_T('\\'));
        if (bs >= 0)
            exe = exe.Mid(bs + 1);
        exe.Trim(_T("\""));
        exe.Trim();
        if (exe.IsEmpty())
            return SPS_NotRunning;
        DWORD pid = FindProcessByName(exe);
        if (pid != 0)
        {
            if (ActivateProcessWindow(pid))
                return SPS_Activated;
            return SPS_RunningNoWindow;   // 进程在运行但无可见窗口（原版：提示已在运行）
        }
        return SPS_NotRunning;
    }

    // ================= C5: 内置按键命令 =================
    void SendWinKey(wchar_t vk)
    {
        // Win + key 模拟
        INPUT inputs[4] = { 0 };
        inputs[0].type = INPUT_KEYBOARD;
        inputs[0].ki.wVk = VK_LWIN;
        inputs[1].type = INPUT_KEYBOARD;
        inputs[1].ki.wVk = (WORD)vk;
        inputs[2].type = INPUT_KEYBOARD;
        inputs[2].ki.wVk = (WORD)vk;
        inputs[2].ki.dwFlags = KEYEVENTF_KEYUP;
        inputs[3].type = INPUT_KEYBOARD;
        inputs[3].ki.wVk = VK_LWIN;
        inputs[3].ki.dwFlags = KEYEVENTF_KEYUP;
        ::SendInput(4, inputs, sizeof(INPUT));
    }

    // ================= C5: 特殊参数（原版兼容） =================
    namespace
    {
        // 剪贴板文本
        CString GetClipboardText()
        {
            CString s;
            if (::OpenClipboard(NULL))
            {
                HANDLE h = ::GetClipboardData(CF_UNICODETEXT);
                if (h)
                {
                    LPCTSTR p = (LPCTSTR)::GlobalLock(h);
                    if (p)
                    {
                        s = p;
                        ::GlobalUnlock(h);
                    }
                }
                ::CloseClipboard();
            }
            return s;
        }

        // 前台窗口标题
        CString GetForegroundWindowTitle()
        {
            HWND h = ::GetForegroundWindow();
            if (!h)
                return _T("");
            int n = ::GetWindowTextLength(h);
            if (n <= 0)
                return _T("");
            CString s;
            ::GetWindowText(h, s.GetBuffer(n + 1), n + 1);
            s.ReleaseBuffer();
            return s;
        }

        // 前台窗口句柄（十进制字符串）
        CString GetForegroundWindowId()
        {
            CString s;
            s.Format(_T("%u"), (unsigned)(UINT_PTR)::GetForegroundWindow());
            return s;
        }
    }

    bool PrepareArgs(const CString& args, CString& path,
                     const CString& userArg, bool forceArgs,
                     const CString& cmdName, CString& outArgs,
                     HWND hWndOwner)
    {
        CString a = args;
        CString p  = path;   // path 原始值（用于判断是否含 {%p} 占位符）

        // 整条命令行（path + args）是否含强制参数 {%p+}，或命令带 '+' 前缀
        bool needParam = forceArgs ||
                         p.Find(_T("{%p+}")) != -1 ||
                         a.Find(_T("{%p+}")) != -1;
        // 是否含用户参数占位符（决定是否自动追加参数到末尾）
        bool hasParam = p.Find(_T("{%p}")) != -1 ||
                        p.Find(_T("{%p+}")) != -1 ||
                        a.Find(_T("{%p}")) != -1 ||
                        a.Find(_T("{%p+}")) != -1;

        CString param = userArg;
        // 强制参数：命令要求但未提供 → 弹出参数输入框，取消则中止执行
        if (needParam && userArg.IsEmpty())
        {
            CParamDlg dlg;
            dlg.SetTitleText(cmdName);
            if (dlg.DoModal(hWndOwner) == IDOK)
                param = dlg.GetValue();
            else
                return false;
        }

        // 剪贴板 / 前台窗口信息（path 与 args 都替换）
        CString clip = GetClipboardText();
        CString wttl = GetForegroundWindowTitle();
        CString wid  = GetForegroundWindowId();

        // path 特殊参数替换
        path.Replace(_T("{%p+}"), param);
        path.Replace(_T("{%p}"), param);
        path.Replace(_T("{%c}"), clip);
        path.Replace(_T("{%wt}"), wttl);
        path.Replace(_T("{%wd}"), wid);

        // args 特殊参数替换
        a.Replace(_T("{%p+}"), param);
        a.Replace(_T("{%p}"), param);
        a.Replace(_T("{%c}"), clip);
        a.Replace(_T("{%wt}"), wttl);
        a.Replace(_T("{%wd}"), wid);

        // 命令未含 {%p}/{%p+}：参数追加到 args 末尾
        if (!hasParam && !param.IsEmpty())
            a = a.IsEmpty() ? param : a + _T(" ") + param;

        outArgs = a;
        return true;
    }

    // ================= C5: 执行命令 =================
    namespace
    {
        CString g_lastError;   // 最近一次启动失败说明
        int     g_lastErrorCode = 0;   // 最近一次启动失败错误码（0=无）

        // ShellExecute 返回码 → 可读文本
        CString ShellErrorText(INT_PTR r)
        {
            switch ((int)r)
            {
            case 0:                            return _T("系统内存或资源不足");
            case ERROR_FILE_NOT_FOUND:         return _T("找不到指定的文件");
            case ERROR_PATH_NOT_FOUND:         return _T("找不到指定的路径");
            case ERROR_BAD_FORMAT:             return _T("不是有效的 Win32 程序或文件映像损坏");
            case SE_ERR_ACCESSDENIED:          return _T("拒绝访问");
            case SE_ERR_ASSOCINCOMPLETE:       return _T("文件关联不完整");
            case SE_ERR_DDEBUSY:               return _T("DDE 忙");
            case SE_ERR_DDEFAIL:               return _T("DDE 事务失败");
            case SE_ERR_DDETIMEOUT:            return _T("DDE 超时");
            case SE_ERR_DLLNOTFOUND:           return _T("找不到所需的 DLL");
            case SE_ERR_NOASSOC:               return _T("没有关联的程序可以执行该文件");
            case SE_ERR_OOM:                   return _T("内存不足");
            case SE_ERR_SHARE:                 return _T("文件共享冲突");
            default:                           return _T("未知错误");
            }
        }
    }

    CString GetLastErrorText()
    {
        return g_lastError;
    }

    void SetLastErrorText(LPCTSTR text)
    {
        g_lastError = text ? text : _T("");
        if (text == NULL)
            g_lastErrorCode = 0;
    }

    int GetLastErrorCode()
    {
        return g_lastErrorCode;
    }

    // ShellExecute 失败处理：生成错误说明并返回 false
    bool FailShell(LPCTSTR exe, INT_PTR r, bool runas)
    {
        g_lastErrorCode = (int)r;   // 记录错误码（供判断“命令不存在”等场景）
        CString msg;
        msg.Format(runas ? _T("以管理员身份启动失败：\n%s\n\n%s (错误码 %d)")
                         : _T("启动失败：\n%s\n\n%s (错误码 %d)"),
                   exe, (LPCTSTR)ShellErrorText(r), (int)r);
        SetLastErrorText(msg);
        return false;
    }

    // WOW64 文件系统重定向临时禁用/恢复（32 位进程访问真实 System32）
    class Wow64Disabler
    {
    public:
        explicit Wow64Disabler(bool enable)
        {
            m_active = false;
            m_hK32 = ::GetModuleHandle(_T("kernel32"));
            if (enable && m_hK32)
            {
                typedef BOOL(WINAPI *Wow64DisableFn)(PVOID*);
                Wow64DisableFn pDis = (Wow64DisableFn)::GetProcAddress(
                    m_hK32, "Wow64DisableWow64FsRedirection");
                if (pDis)
                    m_active = (pDis(&m_old) != FALSE);
            }
        }
        ~Wow64Disabler()
        {
            if (m_active && m_hK32)
            {
                typedef BOOL(WINAPI *Wow64RevertFn)(PVOID);
                Wow64RevertFn pRev = (Wow64RevertFn)::GetProcAddress(
                    m_hK32, "Wow64RevertWow64FsRedirection");
                if (pRev)
                    pRev(m_old);
            }
        }
    private:
        HMODULE m_hK32;
        PVOID   m_old;
        bool    m_active;
    };

    // 预处理：前缀解析、'?' 单实例检查、{%p}/{%p+}/{%c}/{%wt}/{%wd} 替换、
    // 环境变量展开、工作目录缺省推导、显示方式解析。
    // CMainFrame::LaunchCommand 在本函数之后、ExecutePrepared 之前调用
    // Lua CmdCallFunc 钩子（传预处理成品），脚本可接管或放行。
    PrepareResult PrepareLaunch(const CCommand& rawCmd, const CString& userArg,
                                HWND hWndOwner, bool* pSingleProcHit,
                                const CString& show, const CString& workDir,
                                bool expandEnv, PreparedLaunch& out)
    {
        SetLastErrorText(NULL);   // 清空上次错误
        if (pSingleProcHit)
            *pSingleProcHit = false;

        CmdModifier mod;
        CString cmdPath = ParsePrefix(rawCmd.path, mod);
        DbgLog(_T("[SYS] launch path='%ls' args='%ls' workdir='%ls' single=%d admin=%d hide=%d\n"),
               (LPCTSTR)rawCmd.path, (LPCTSTR)rawCmd.args, (LPCTSTR)workDir,
               mod.isSingleProc ? 1 : 0,
               (mod.runAsAdmin || mod.forceAdmin) ? 1 : 0,
               mod.hideWindow ? 1 : 0);

        // 唯一进程（'?' 前缀）：目标已在运行则激活已有窗口，不重复启动（对齐原版）
        if (mod.isSingleProc)
        {
            SingleProcResult spr = CheckSingleProc(cmdPath);
            if (spr != SPS_NotRunning)
            {
                DbgLog(_T("[SYS] launch single-proc hit: '%ls' (spr=%d)\n"),
                       (LPCTSTR)cmdPath, (int)spr);
                if (pSingleProcHit)
                    *pSingleProcHit = true;   // 调用方据此隐藏主窗口等 UI 收尾
                if (spr == SPS_RunningNoWindow && hWndOwner != NULL)
                    ::MessageBox(hWndOwner, _T("程序已经在运行了!"),
                                 _T("ALMRun"), MB_ICONINFORMATION | MB_OK);
                return PR_SingleProcHandled;
            }
        }

        // 内置命令：显示桌面 / 锁屏（原版语义：直接执行，调用方走成功路径记录）
        if (cmdPath.CompareNoCase(_T("{win}d")) == 0) { SendWinKey(_T('d')); return PR_Builtin; }
        if (cmdPath.CompareNoCase(_T("{win}l")) == 0) { SendWinKey(_T('l')); return PR_Builtin; }

        // 特殊参数替换（{%p}/{%p+}/{%c}/{%wt}/{%wd}，path 与 args 均支持），
        // 含强制参数弹出
        CString args;
        if (!PrepareArgs(rawCmd.args, cmdPath, userArg, mod.forceArgs,
                         rawCmd.name, args, hWndOwner))
            return PR_Cancelled;   // 用户取消强制参数输入

        // 命令路径(lpFile)始终展开，保证系统能定位程序
        CString expanded = ExpandEnv(cmdPath);
        // ExpandEnvVars：仅控制参数中 %VAR% 是否提前展开（关闭则保留原文由程序/系统处理）
        if (expandEnv)
            args = ExpandEnv(args);

        // 显示方式（原版 shellExecute 第 4 参：normal/max/min/hide；
        // 命令 '@' 前缀优先级更高，强制 SW_HIDE）
        out.showCmd = SW_SHOWNORMAL;
        CString sShow = show;
        sShow.Trim().MakeLower();
        if (sShow == _T("hide")) out.showCmd = SW_HIDE;
        else if (sShow == _T("min")) out.showCmd = SW_SHOWMINIMIZED;
        else if (sShow == _T("max")) out.showCmd = SW_SHOWMAXIMIZED;
        if (mod.hideWindow)
        {
            out.showCmd = SW_HIDE;
            sShow = _T("hide");   // 供 Lua 钩子的归一化串与实际行为一致
        }
        out.show = sShow;

        // 工作目录（原版 shellExecute 第 3 参）；空则默认程序所在目录（对齐原版 wxPathOnly(cmd)）
        CString workDirExpanded = ExpandEnv(workDir);
        if (workDirExpanded.IsEmpty())
        {
            // 必须基于已展开的 expanded：cmdPath 含 %VAR% 时取到的是未展开目录，
            // ShellExecute 会因目录不存在而失败（ERROR_DIRECTORY）。
            CString exe = expanded;
            exe.Trim(_T("\""));
            exe.Trim();
            int p = exe.ReverseFind(_T('\\'));
            if (p >= 0)
                workDirExpanded = exe.Left(p);
        }

        out.exe = expanded;
        out.args = args;
        out.workDir = workDirExpanded;
        out.runAsAdmin = (mod.runAsAdmin || mod.forceAdmin);
        return PR_Ok;
    }

    // 执行预处理成品：WOW64 禁用 + runas / 默认 ShellExecute
    bool ExecutePrepared(const PreparedLaunch& prep, bool disableWow64)
    {
        LPCTSTR dir = prep.workDir.IsEmpty() ? NULL : (LPCTSTR)prep.workDir;

        // 可选：禁用 WOW64 文件系统重定向（作用域退出自动恢复）
        Wow64Disabler wow64Guard(disableWow64);

        // 管理员（'>' NT6+ 或 '*' 强制）→ runas（原版 '*' 无条件、'>' 仅 NT6+，
        // 重制版目标 Win7+ 均为 NT6+，二者行为一致）
        if (prep.runAsAdmin)
        {
            INT_PTR r = (INT_PTR)::ShellExecute(NULL, _T("runas"), prep.exe,
                                                prep.args, dir, prep.showCmd);
            if (r <= 32)
                return FailShell(prep.exe, r, true);
            return true;
        }

        // 默认：文件关联 / URL / exe
        INT_PTR r = (INT_PTR)::ShellExecute(NULL, _T("open"), prep.exe,
                                            prep.args, dir, prep.showCmd);
        if (r <= 32)
            return FailShell(prep.exe, r, false);
        return true;
    }

    // Launch = PrepareLaunch + ExecutePrepared 薄包装（l_shellExecute 等旧调用方不变；
    // 注意：此路径不触发 CmdCallFunc 钩子，钩子仅在 CMainFrame::LaunchCommand 层拦截）
    bool Launch(const CCommand& rawCmd, const CString& userArg,
                HWND hWndOwner, bool disableWow64, bool* pSingleProcHit,
                const CString& show, const CString& workDir,
                bool expandEnv)
    {
        PreparedLaunch prep;
        PrepareResult pr = PrepareLaunch(rawCmd, userArg, hWndOwner,
                                         pSingleProcHit, show, workDir,
                                         expandEnv, prep);
        switch (pr)
        {
        case PR_SingleProcHandled:
        case PR_Builtin:
            return true;    // 已处理（激活已有窗口 / 内置命令）
        case PR_Cancelled:
            return false;   // 用户取消强制参数输入（静默）
        default:
            break;
        }
        return ExecutePrepared(prep, disableWow64);
    }

    // ================= C6: 图标提取 =================
    HICON ExtractFileIcon(const CString& path)
    {
        SHFILEINFO sfi = { 0 };
        DWORD flags = SHGFI_ICON | SHGFI_LARGEICON;
        if (::SHGetFileInfo(path, 0, &sfi, sizeof(sfi), flags) != 0 &&
            sfi.hIcon != NULL)
            return sfi.hIcon;
        return NULL;
    }

    HICON ExtractExtIcon(const CString& path)
    {
        SHFILEINFO sfi = { 0 };
        DWORD flags = SHGFI_ICON | SHGFI_LARGEICON | SHGFI_USEFILEATTRIBUTES;
        if (::SHGetFileInfo(path, FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi),
                            flags) != 0 && sfi.hIcon != NULL)
            return sfi.hIcon;
        return NULL;
    }
}


    namespace SystemServices
{

// WinINet GET：获取网页内容（对齐原版 wxURL 语义：http，支持代理）
    // 返回空表示成功（body 为响应体），否则返回错误描述
    CString HttpGet(const CString& url, const CString& proxy, CString& body)
    {
        body.Empty();
        if (url.IsEmpty())
            return CString(_T("Error: 1"));
        HINTERNET hNet = ::InternetOpen(
            _T("ALMRun"),
            proxy.IsEmpty() ? INTERNET_OPEN_TYPE_PRECONFIG
                            : INTERNET_OPEN_TYPE_PROXY,
            proxy.IsEmpty() ? NULL : (LPCTSTR)proxy, NULL, 0);
        if (!hNet)
            return CString(_T("Error: InternetOpen"));
        // 连接/收发超时：wxURL 为 Lua 同步调用，网络异常时避免主线程长时间阻塞
        DWORD timeoutMs = 8000;
        ::InternetSetOption(hNet, INTERNET_OPTION_CONNECT_TIMEOUT,
                            &timeoutMs, sizeof(timeoutMs));
        HINTERNET hUrl = ::InternetOpenUrl(hNet, url, NULL, 0,
                                           INTERNET_FLAG_RELOAD |
                                               INTERNET_FLAG_NO_CACHE_WRITE, 0);
        if (!hUrl)
        {
            ::InternetCloseHandle(hNet);
            return CString(_T("Error: InternetOpenUrl"));
        }
        ::InternetSetOption(hUrl, INTERNET_OPTION_RECEIVE_TIMEOUT,
                            &timeoutMs, sizeof(timeoutMs));
        ::InternetSetOption(hUrl, INTERNET_OPTION_SEND_TIMEOUT,
                            &timeoutMs, sizeof(timeoutMs));
        std::string all;
        char buf[8192];
        DWORD rd = 0;
        // 响应体上限：Lua 的 httpGet 是同步调用，恶意/异常的大响应会一路吃到
        // 内存耗尽。8MB 对网页内容已绰绰有余，超出即截断并返回错误。
        const size_t kMaxBody = 8u * 1024u * 1024u;
        bool truncated = false;
        while (::InternetReadFile(hUrl, buf, sizeof(buf), &rd) && rd > 0)
        {
            if (all.size() + rd > kMaxBody)
            {
                truncated = true;
                break;
            }
            all.append(buf, rd);
            rd = 0;
        }
        ::InternetCloseHandle(hUrl);
        ::InternetCloseHandle(hNet);
        if (truncated)
            return CString(_T("Error: response too large (>8MB)"));
        // 按 UTF-8 解码（多数网页）；失败则显式用本地代码页(ACP)解码
        UINT cp = CP_UTF8;
        int len = ::MultiByteToWideChar(cp, 0, all.c_str(),
                                        (int)all.size(), NULL, 0);
        if (len <= 0)
        {
            cp = CP_ACP;
            len = ::MultiByteToWideChar(cp, 0, all.c_str(),
                                        (int)all.size(), NULL, 0);
        }
        if (len > 0)
        {
            CString out;
            ::MultiByteToWideChar(cp, 0, all.c_str(), (int)all.size(),
                                  out.GetBuffer(len), len);
            out.ReleaseBuffer(len);
            body = out;
        }
        return CString();
    }

} // namespace SystemServices
