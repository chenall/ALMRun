// LuaApi.cpp - ALMRun Lua 扩展 API 绑定（E2/E3）
// 移植原版核心 API：Shell/窗口/键盘鼠标/剪贴板/命令/配置
// 通过 CLuaEngine::Api() 访问 lua51.dll 函数
#include "stdafx.h"
#include "LuaEngine.h"
#include "Command.h"
#include "IniUtil.h"
#include "SystemServices.h"
#include "LegacyCompat.h"
#include "HotkeyManager.h"   // HK_CMD_BASE / HK_LUA_BASE
#include "MainFrame.h"

#include <string>
#include <vector>
#include <cctype>

// 由 App.cpp 提供的全局命令管理器（供 addCommand 使用）
extern CCommandManager* g_pCommandManager;
// 由 MainFrame.cpp 定义的运行时命令热键注册/注销（转发到主窗口）
// 注意：必须在匿名命名空间之外声明，否则成为内部链接符号与定义不匹配
extern void ALMRun_RegisterLuaCmdHotkey(int luaIdx);
extern void ALMRun_UnregisterLuaCmdHotkey(int luaIdx);

using namespace SystemServices;

namespace
{
    CLuaApi& A() { return CLuaEngine::Api(); }

    // ---- 取参辅助 ----
    const char* LStr(lua_State* L, int idx)
    {
        return A().lua_tolstring(L, idx, NULL);
    }
    int LInt(lua_State* L, int idx)
    {
        return (int)A().lua_tointeger(L, idx);
    }
    double LNum(lua_State* L, int idx)
    {
        return A().lua_tonumber(L, idx);
    }
    bool LBool(lua_State* L, int idx)
    {
        return A().lua_toboolean(L, idx) != 0;
    }
    void PushWString(lua_State* L, const CString& s)
    {
        std::string u8 = ToUtf8(s);
        A().lua_pushstring(L, u8.c_str());
    }
    CString ToWString(lua_State* L, int idx)
    {
        const char* s = LStr(L, idx);
        if (!s)
            return CString();
        // UTF-8 → UTF-16（显式转换，避免 ATL 宏依赖）
        int len = ::MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
        if (len <= 0)
            return CString();
        CString out;
        ::MultiByteToWideChar(CP_UTF8, 0, s, -1, out.GetBuffer(len), len);
        out.ReleaseBuffer();
        return out;
    }

    // ---- Shell ----
    int l_shellExecute(lua_State* L)
    {
        // 对齐原版：shellExecute(cmd, arg, workdir, show) 返回成功布尔
        CString path = ToWString(L, 1);
        CString args = (A().lua_gettop(L) >= 2) ? ToWString(L, 2) : CString();
        CString workDir = (A().lua_gettop(L) >= 3) ? ToWString(L, 3) : CString();
        CString show = (A().lua_gettop(L) >= 4) ? ToWString(L, 4) : CString();
        if (path.IsEmpty())
        {
            A().lua_pushboolean(L, 0);
            return 1;
        }
        CCommand cmd;
        cmd.path = path;
        cmd.args = args;
        bool ok = Launch(cmd, CString(), NULL, false, NULL, show, workDir,
                         g_pMainFrame ? g_pMainFrame->GetExpandEnvVars() : true);
        A().lua_pushboolean(L, ok ? 1 : 0);
        return 1;
    }

    // ---- 命令管理 ----
    // 注册/注销运行时命令热键的声明已移至文件顶部的全局作用域（与定义同链接属性）

    // addCommand：兼容原版 ALMRun 两种写法
    //   位置参数：addCommand(name, path [, args])
    //   表形式：  addCommand{ name=.., key=.., cmd=<字符串或函数>, desc=.. }
    // cmd 为函数时，把函数存入 Lua registry，命令由 Lua 回调触发（而非启动程序）。
    int l_addCommand(lua_State* L)
    {
        if (g_pCommandManager == NULL)
            return 0;
        CString name, path, args, key, desc, workdir, gesture;
        int luaRef = 0;

        if (A().lua_type(L, 1) == LUA_TTABLE)
        {
            A().lua_getfield(L, 1, "name");
            name = ToWString(L, -1); lua_pop(L, 1);
            A().lua_getfield(L, 1, "key");
            key = ToWString(L, -1); lua_pop(L, 1);
            A().lua_getfield(L, 1, "cmd");
            if (A().lua_type(L, -1) == LUA_TFUNCTION)
                luaRef = A().luaL_ref(L, LUA_REGISTRYINDEX);   // 取走函数
            else
            {
                // 兼容原版 addCommand{cmd="程序 参数"}：拆分程序与参数部分
                CString full = ToWString(L, -1);
                lua_pop(L, 1);
                CLegacyConfig::SplitCmdLine(full, path, args);
            }
            A().lua_getfield(L, 1, "desc");
            desc = ToWString(L, -1); lua_pop(L, 1);
            A().lua_getfield(L, 1, "workDir");   // 对齐原版 addCommand{workDir=}
            workdir = ToWString(L, -1); lua_pop(L, 1);
            A().lua_getfield(L, 1, "gesture");   // 鼠标手势绑定（如 "URD"，方向序列）
            gesture = ToWString(L, -1); lua_pop(L, 1);
        }
        else
        {
            name = ToWString(L, 1);
            path = ToWString(L, 2);
            args = (A().lua_gettop(L) >= 3) ? ToWString(L, 3) : CString();
        }

        // 原版约定：name 或 key 至少一个；cmd 或 func 至少一个
        // 提前返回前必须归还已取的 registry 引用，否则每次失败都泄漏一个 Lua 函数
        if (name.IsEmpty() && key.IsEmpty())
        {
            if (luaRef)
                A().luaL_unref(L, LUA_REGISTRYINDEX, luaRef);
            return 0;
        }
        if (path.IsEmpty() && luaRef == 0)
            return 0;

        CCommand cmd;
        cmd.name = name;
        cmd.path = path;
        cmd.args = args;
        cmd.hotkey = key;       // 映射原版 key → 命令热键字段
        cmd.desc = desc;
        cmd.workdir = workdir;
        cmd.gesture = gesture;  // 手势绑定（MainFrame 手势分派按此匹配；无效序列会被忽略）
        cmd.luaRef = luaRef;

        // 用 AddLuaCommand：仅进 m_luaCmds，由 DoScan 注入 final_items 搜索池
        int idx = g_pCommandManager->AddLuaCommand(cmd);
        if (idx < 0)
        {
            // 重名/热键冲突被拒（对齐原版 addCommand 失败返回 -1）
            // 命令未接管该引用，必须在此归还，否则 Lua 函数永久驻留 registry
            if (luaRef)
                A().luaL_unref(L, LUA_REGISTRYINDEX, luaRef);
            A().lua_pushinteger(L, -1);
            return 1;
        }
        // 指定 key 时立即注册系统级热键（与启动期 RegisterHotKeys 行为一致）
        if (!key.IsEmpty())
            ALMRun_RegisterLuaCmdHotkey(idx);

        // 返回热键 action id（HK_LUA_BASE + idx），与原版 addCommand 返回 commandID 一致
        A().lua_pushinteger(L, HK_LUA_BASE + idx);
        return 1;
    }

    // ---- 键盘模拟 ----
    // keyPress("enter") / keyPress("ctrl+s")
    static WORD KeyFromName(const std::string& name)
    {
        struct KeyMap { const char* n; WORD vk; };
        static const KeyMap km[] = {
            { "enter", VK_RETURN }, { "return", VK_RETURN }, { "esc", VK_ESCAPE },
            { "escape", VK_ESCAPE }, { "tab", VK_TAB }, { "space", VK_SPACE },
            { "back", VK_BACK }, { "delete", VK_DELETE }, { "del", VK_DELETE },
            { "insert", VK_INSERT }, { "home", VK_HOME }, { "end", VK_END },
            { "up", VK_UP }, { "down", VK_DOWN }, { "left", VK_LEFT },
            { "right", VK_RIGHT }, { "pageup", VK_PRIOR }, { "pagedown", VK_NEXT },
            { "win", VK_LWIN }, { "ctrl", VK_CONTROL }, { "control", VK_CONTROL },
            { "alt", VK_MENU }, { "shift", VK_SHIFT },
        };
        for (size_t i = 0; i < _countof(km); ++i)
            if (name == km[i].n)
                return km[i].vk;
        if (name.size() == 1)
            return (WORD)toupper((unsigned char)name[0]);
        if (name[0] == 'f' && name.size() >= 2)
        {
            int n = atoi(name.c_str() + 1);
            if (n >= 1 && n <= 24)
                return (WORD)(VK_F1 + n - 1);
        }
        return 0;
    }

    int l_keyPress(lua_State* L)
    {
        const char* s = LStr(L, 1);
        if (!s)
            return 0;
        std::string str(s);

        // 解析 "mod+key"
        std::vector<std::string> parts;
        size_t pos = 0;
        while (pos <= str.size())
        {
            size_t plus = str.find('+', pos);
            if (plus == std::string::npos)
            {
                parts.push_back(str.substr(pos));
                break;
            }
            parts.push_back(str.substr(pos, plus - pos));
            pos = plus + 1;
        }

        std::vector<WORD> mods;
        WORD main = 0;
        for (size_t i = 0; i < parts.size(); ++i)
        {
            std::string p = parts[i];
            std::string lower;
            for (size_t j = 0; j < p.size(); ++j)
                lower += (char)tolower((unsigned char)p[j]);
            WORD vk = KeyFromName(lower);
            if (lower == "ctrl" || lower == "control" || lower == "alt" ||
                lower == "shift" || lower == "win")
                mods.push_back(vk);
            else
                main = vk;
        }
        if (main == 0)
            main = KeyFromName(parts[0]);

        if (main == 0)
            return 0;

        std::vector<INPUT> inputs;
        auto add = [&](WORD vk, bool up) {
            INPUT in = { 0 };
            in.type = INPUT_KEYBOARD;
            in.ki.wVk = vk;
            if (up) in.ki.dwFlags = KEYEVENTF_KEYUP;
            inputs.push_back(in);
        };
        for (size_t i = 0; i < mods.size(); ++i) add(mods[i], false);
        add(main, false);
        add(main, true);
        for (size_t i = mods.size(); i > 0; --i) add(mods[i - 1], true);

        if (!inputs.empty())
            ::SendInput((UINT)inputs.size(), &inputs[0], sizeof(INPUT));
        return 0;
    }

    // ---- 窗口操作（按标题查找）----
    static HWND FindByTitle(const CString& title)
    {
        if (title.IsEmpty())
            return NULL;
        return ::FindWindow(NULL, title);
    }

    int l_winGetTitle(lua_State* L)
    {
        HWND h = ::GetForegroundWindow();
        TCHAR buf[512] = { 0 };
        ::GetWindowText(h, buf, 512);
        PushWString(L, buf);
        return 1;
    }

    int l_winSetTitle(lua_State* L)
    {
        CString title = ToWString(L, 1);
        CString newTitle = ToWString(L, 2);
        HWND h = FindByTitle(title);
        if (h) ::SetWindowText(h, newTitle);
        return 0;
    }

    int l_winMove(lua_State* L)
    {
        CString title = ToWString(L, 1);
        int x = LInt(L, 2), y = LInt(L, 3);
        HWND h = FindByTitle(title);
        if (h)
        {
            CRect r;
            ::GetWindowRect(h, &r);
            ::MoveWindow(h, x, y, r.Width(), r.Height(), TRUE);
        }
        return 0;
    }

    int l_winResize(lua_State* L)
    {
        CString title = ToWString(L, 1);
        int w = LInt(L, 2), hgt = LInt(L, 3);
        HWND h = FindByTitle(title);
        if (h)
        {
            CRect r;
            ::GetWindowRect(h, &r);
            ::MoveWindow(h, r.left, r.top, w, hgt, TRUE);
        }
        return 0;
    }

    int l_winShow(lua_State* L)
    {
        HWND h = FindByTitle(ToWString(L, 1));
        if (h) ::ShowWindow(h, SW_SHOW);
        return 0;
    }
    int l_winHide(lua_State* L)
    {
        HWND h = FindByTitle(ToWString(L, 1));
        if (h) ::ShowWindow(h, SW_HIDE);
        return 0;
    }
    int l_winMinimize(lua_State* L)
    {
        HWND h = FindByTitle(ToWString(L, 1));
        if (h) ::ShowWindow(h, SW_MINIMIZE);
        return 0;
    }
    int l_winMaximize(lua_State* L)
    {
        HWND h = FindByTitle(ToWString(L, 1));
        if (h) ::ShowWindow(h, SW_MAXIMIZE);
        return 0;
    }
    int l_winRestore(lua_State* L)
    {
        HWND h = FindByTitle(ToWString(L, 1));
        if (h) ::ShowWindow(h, SW_RESTORE);
        return 0;
    }
    int l_winClose(lua_State* L)
    {
        HWND h = FindByTitle(ToWString(L, 1));
        if (h) ::PostMessage(h, WM_CLOSE, 0, 0);
        return 0;
    }
    int l_winTopMost(lua_State* L)
    {
        HWND h = FindByTitle(ToWString(L, 1));
        bool on = (A().lua_gettop(L) >= 2) ? LBool(L, 2) : true;
        if (h)
            ::SetWindowPos(h, on ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                           SWP_NOMOVE | SWP_NOSIZE);
        return 0;
    }

    // ---- 剪贴板 ----
    int l_setClipboard(lua_State* L)
    {
        CString s = ToWString(L, 1);
        if (::OpenClipboard(NULL))
        {
            ::EmptyClipboard();
            size_t bytes = (s.GetLength() + 1) * sizeof(TCHAR);
            HGLOBAL h = ::GlobalAlloc(GMEM_MOVEABLE, bytes);
            if (h)
            {
                LPTSTR p = (LPTSTR)::GlobalLock(h);
                if (p)
                {
                    _tcscpy_s(p, s.GetLength() + 1, s);
                    ::GlobalUnlock(h);
                    // SetClipboardData 成功后系统接管内存（不可再 GlobalFree）；
                    // 失败或 GlobalLock 失败则必须自己释放，否则泄漏该全局内存块。
                    if (!::SetClipboardData(CF_UNICODETEXT, h))
                        ::GlobalFree(h);
                }
                else
                {
                    ::GlobalFree(h);
                }
            }
            ::CloseClipboard();
        }
        return 0;
    }

    // ---- 工具 ----
    int l_sleep(lua_State* L)
    {
        // 负数会被 (DWORD) 强转成巨大无符号数（≈49 天），必须先夹紧
        long long ms = (long long)A().lua_tointeger(L, 1);
        if (ms <= 0)
            return 0;
        if (ms > 0xFFFFFFFELL)
            ms = 0xFFFFFFFELL;
        ::Sleep((DWORD)ms);
        return 0;
    }

    // ---- 目录 ----
    int l_getCurrentDir(lua_State* L)
    {
        TCHAR buf[MAX_PATH] = { 0 };
        ::GetCurrentDirectory(MAX_PATH, buf);
        PushWString(L, buf);
        return 1;
    }
    int l_getTempDir(lua_State* L)
    {
        TCHAR buf[MAX_PATH] = { 0 };
        ::GetTempPath(MAX_PATH, buf);
        PushWString(L, buf);
        return 1;
    }
    int l_getHomeDir(lua_State* L)
    {
        TCHAR buf[MAX_PATH] = { 0 };
        ::SHGetFolderPath(NULL, CSIDL_PROFILE, NULL, 0, buf);
        PushWString(L, buf);
        return 1;
    }
    int l_getDesktopDir(lua_State* L)
    {
        TCHAR buf[MAX_PATH] = { 0 };
        ::SHGetFolderPath(NULL, CSIDL_DESKTOPDIRECTORY, NULL, 0, buf);
        PushWString(L, buf);
        return 1;
    }

    // ---- 配置（ALMRun.ini 的 [lua] 段）----
    int l_configGet(lua_State* L)
    {
        CString key = ToWString(L, 1);
        CString file = CCommandManager::GetConfigIniPath();   // 优先 exe\config
        CString val = IniReadString(_T("lua"), key, _T(""), file);
        PushWString(L, val);
        return 1;
    }
    int l_configSet(lua_State* L)
    {
        CString key = ToWString(L, 1);
        CString val = ToWString(L, 2);
        CString file = CCommandManager::GetConfigIniPathForWrite();   // exe\config
        IniWriteString(_T("lua"), key, val, file);
        return 0;
    }

    // 原版 config(k) 读取 / config(k, v) 写入（[lua] 段，与 configGet/configSet 等价）
    int l_config(lua_State* L)
    {
        int n = A().lua_gettop(L);
        // 原版 config{table} 批量写（lua_next 遍历；key 为 number 则中止）
        if (n >= 1 && A().lua_type(L, 1) == LUA_TTABLE)
        {
            A().lua_pushnil(L);
            while (A().lua_next(L, 1) != 0)
            {
                if (A().lua_type(L, -2) == LUA_TNUMBER)
                    break;   // key 是数字，中止
                CString key = ToWString(L, -2);
                CString val;
                if (A().lua_type(L, -1) == LUA_TNUMBER)
                    val.Format(_T("%d"), LInt(L, -1));
                else
                    val = ToWString(L, -1);
                IniWriteString(_T("lua"), key, val,
                               CCommandManager::GetConfigIniPathForWrite());
                A().lua_pop(L, 1);
            }
            return 0;
        }
        if (n >= 2)
        {
            CString key = ToWString(L, 1);
            CString val = ToWString(L, 2);
            IniWriteString(_T("lua"), key, val,
                           CCommandManager::GetConfigIniPathForWrite());
            return 0;
        }
        if (n == 1)
        {
            CString key = ToWString(L, 1);
            CString val = IniReadString(_T("lua"), key, _T(""),
                                       CCommandManager::GetConfigIniPath());
            PushWString(L, val);
            return 1;
        }
        return 0;
    }

    // 原版 enableCommandKey(id)：根据命令热键 id 重新注册系统热键
    int l_enableCommandKey(lua_State* L)
    {
        int id = LInt(L, 1);
        // 只允许 Lua 区间 [HK_LUA_BASE, HK_CMD_BASE)：越界的 id 会覆盖 items 命令热键
        if (id >= HK_LUA_BASE && id < HK_CMD_BASE)
            ALMRun_RegisterLuaCmdHotkey(id - HK_LUA_BASE);
        return 0;
    }

    // 原版 disableCommandKey(id)：注销命令热键
    int l_disableCommandKey(lua_State* L)
    {
        int id = LInt(L, 1);
        if (id >= HK_LUA_BASE && id < HK_CMD_BASE)
            ALMRun_UnregisterLuaCmdHotkey(id - HK_LUA_BASE);
        return 0;
    }

    // ================= 原版兼容 API（对齐原版 ALMRun 命名/语义） =================

    // FileExists(path)：文件是否存在
    int l_FileExists(lua_State* L)
    {
        CString path = ToWString(L, 1);
        DWORD attr = ::GetFileAttributes(path);
        A().lua_pushboolean(L, (attr != INVALID_FILE_ATTRIBUTES) &&
                               !(attr & FILE_ATTRIBUTE_DIRECTORY));
        return 1;
    }
    // DirExists(path)：目录是否存在
    int l_DirExists(lua_State* L)
    {
        CString path = ToWString(L, 1);
        DWORD attr = ::GetFileAttributes(path);
        A().lua_pushboolean(L, (attr != INVALID_FILE_ATTRIBUTES) &&
                               (attr & FILE_ATTRIBUTE_DIRECTORY));
        return 1;
    }

    // ListDir(path, spec, sub)：返回匹配文件列表（完整路径，1-based 表）
    // spec 支持通配（*.exe）或省略 *（.exe）；sub：-1 无限 / 0 不递归 / N 递归 N 层
    // ListDir 递归硬上限：目录环（junction/符号链接）或超深目录会耗尽 C 栈，
    // 此处同时限制递归深度与结果条数，任何输入都不会栈溢出或撑爆内存。
    enum { kListDirMaxDepth = 64, kListDirMaxFiles = 50000 };

    static void ListDirRec(const CString& base, const CString& masks,
                           int sub, std::vector<CString>& out, int depth = 0)
    {
        if (depth >= kListDirMaxDepth || out.size() >= kListDirMaxFiles)
            return;
        CString pattern = base;
        if (!pattern.IsEmpty() && pattern.GetAt(pattern.GetLength() - 1) != _T('\\'))
            pattern += _T('\\');
        pattern += _T('*');
        WIN32_FIND_DATA fd;
        HANDLE h = ::FindFirstFile(pattern, &fd);
        if (h == INVALID_HANDLE_VALUE)
            return;
        do
        {
            if (out.size() >= kListDirMaxFiles)
                break;
            CString name = fd.cFileName;
            if (name == _T(".") || name == _T(".."))
                continue;
            CString full = base;
            if (!full.IsEmpty() && full.GetAt(full.GetLength() - 1) != _T('\\'))
                full += _T('\\');
            full += name;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            {
                // 重解析点（junction / 符号链接 / 挂载点）一律不递归：
                // 它们可以成环，是无限递归的直接来源。
                bool reparse =
                    (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
                // 注意：sub<0 表示"无限层"，此处保持 -1 并交给 depth 硬上限兜底
                int nextSub = (sub > 0) ? (sub - 1) : sub;
                if (sub != 0 && !reparse)
                    ListDirRec(full, masks, nextSub, out, depth + 1);
            }
            else if (CLegacyConfig::MatchMask(name, masks))
            {
                out.push_back(full);
            }
        } while (::FindNextFile(h, &fd));
        ::FindClose(h);
    }
    int l_ListDir(lua_State* L)
    {
        CString path = ToWString(L, 1);
        CString spec = (A().lua_gettop(L) >= 2) ? ToWString(L, 2) : CString(_T("*.*"));
        int sub = (A().lua_gettop(L) >= 3) ? LInt(L, 3) : 0;
        // ".exe" -> "*.exe"（原版 ListDir 例子里 spec 可省略 *）
        if (spec.GetLength() > 0 && spec.GetAt(0) == _T('.') &&
            spec.Find(_T('*')) < 0 && spec.Find(_T('?')) < 0 &&
            spec.Find(_T('|')) < 0)
            spec = _T("*") + spec;
        while (path.GetLength() > 3 && path.GetAt(path.GetLength() - 1) == _T('\\'))
            path.TrimRight(_T('\\'));
        if (path.IsEmpty())
        {
            A().lua_pushnil(L);
            return 1;
        }
        std::vector<CString> files;
        ListDirRec(path, spec, sub, files);
        if (files.empty())
        {
            A().lua_pushnil(L);
            return 1;
        }
        A().lua_newtable(L);
        for (size_t i = 0; i < files.size(); ++i)
        {
            PushWString(L, files[i]);
            A().lua_rawseti(L, -2, (int)i + 1);
        }
        return 1;
    }

    // GetEnv(NAME)：读取环境变量；不存在返回 nil
    int l_GetEnv(lua_State* L)
    {
        CString name = ToWString(L, 1);
        if (name.IsEmpty())
        {
            A().lua_pushnil(L);
            return 1;
        }
        // 先取所需长度再分配：固定 4096 缓冲会把超长值（如 PATH）静默截断为"不存在"
        DWORD need = ::GetEnvironmentVariable(name, NULL, 0);
        if (need == 0)
        {
            A().lua_pushnil(L);   // 变量不存在
            return 1;
        }
        std::vector<TCHAR> buf((size_t)need + 1, 0);
        // 变量可能在此期间改变：返回值大于 need 说明仍装不下，按失败处理
        DWORD len = ::GetEnvironmentVariable(name, &buf[0], (DWORD)buf.size());
        if (len == 0 || len > need)
        {
            A().lua_pushnil(L);
            return 1;
        }
        buf[(size_t)len] = 0;
        PushWString(L, &buf[0]);
        return 1;
    }
    // SetEnv(var, value)：设置环境变量；value 为空则删除
    int l_SetEnv(lua_State* L)
    {
        CString var = ToWString(L, 1);
        CString val = (A().lua_gettop(L) >= 2) ? ToWString(L, 2) : CString();
        if (var.IsEmpty())
            return 0;
        ::SetEnvironmentVariable(var, val.IsEmpty() ? NULL : (LPCTSTR)val);
        return 0;
    }

    // 原版 message：信息提示对话框
    int l_message(lua_State* L)
    {
        CString text = ToWString(L, 1);
        ::MessageBox(NULL, text, _T("ALMRun"), MB_OK | MB_ICONINFORMATION);
        return 0;
    }
    // 原版 MessageBox(msg, caption, style)：可定制样式，返回按钮值
    int l_MessageBox(lua_State* L)
    {
        CString text = ToWString(L, 1);
        CString caption = (A().lua_gettop(L) >= 2) ? ToWString(L, 2)
                                                   : CString(_T("ALMRun"));
        UINT style = (A().lua_gettop(L) >= 3) ? (UINT)LInt(L, 3) : MB_OK;
        int r = ::MessageBox(NULL, text, caption, style);
        A().lua_pushinteger(L, r);
        return 1;
    }

    // 原版 enterKey('S-F10') / enterKey('a','b')：修饰键 A/C/W/S，'-' 分隔，变长参数
    int l_enterKey(lua_State* L)
    {
        int n = A().lua_gettop(L);
        for (int i = 1; i <= n; ++i)
        {
            const char* s = LStr(L, i);
            if (!s)
                continue;
            std::string str(s);
            std::vector<WORD> mods;
            WORD main = 0;
            // 解析 "A-C-c" / "S-F10"：最后一个 '-' 前全为修饰键才按修饰处理
            std::string modsPart, mainPart;
            size_t lastDash = str.rfind('-');
            if (lastDash != std::string::npos && lastDash > 0 &&
                lastDash + 1 < str.size())
            {
                std::string mp = str.substr(0, lastDash);
                bool allMods = true;
                for (size_t k = 0; k < mp.size(); ++k)
                {
                    char c = (char)toupper((unsigned char)mp[k]);
                    if (c != 'A' && c != 'C' && c != 'W' && c != 'M' && c != 'S')
                    { allMods = false; break; }
                }
                if (allMods)
                {
                    modsPart = mp;
                    mainPart = str.substr(lastDash + 1);
                }
            }
            if (mainPart.empty())
                mainPart = str;
            for (size_t k = 0; k < modsPart.size(); ++k)
            {
                switch (toupper((unsigned char)modsPart[k]))
                {
                    case 'A': mods.push_back(VK_MENU); break;
                    case 'C': mods.push_back(VK_CONTROL); break;
                    case 'W': case 'M': mods.push_back(VK_LWIN); break;
                    case 'S': mods.push_back(VK_SHIFT); break;
                }
            }
            std::string lower;
            for (size_t k = 0; k < mainPart.size(); ++k)
                lower += (char)tolower((unsigned char)mainPart[k]);
            main = KeyFromName(lower);
            if (main == 0)
                continue;
            std::vector<INPUT> inputs;
            auto add = [&](WORD vk, bool up) {
                INPUT in = { 0 };
                in.type = INPUT_KEYBOARD;
                in.ki.wVk = vk;
                if (up) in.ki.dwFlags = KEYEVENTF_KEYUP;
                inputs.push_back(in);
            };
            for (size_t k = 0; k < mods.size(); ++k) add(mods[k], false);
            add(main, false);
            add(main, true);
            for (size_t k = mods.size(); k > 0; --k) add(mods[k - 1], true);
            if (!inputs.empty())
                ::SendInput((UINT)inputs.size(), &inputs[0], sizeof(INPUT));
        }
        return 0;
    }

    // GetClipboardData()：读取剪贴板文本；空则返回空串
    int l_GetClipboardData(lua_State* L)
    {
        CString s;
        if (::OpenClipboard(NULL))
        {
            HANDLE h = ::GetClipboardData(CF_UNICODETEXT);
            if (h)
            {
                LPCWSTR p = (LPCWSTR)::GlobalLock(h);
                if (p)
                {
                    s = p;
                    ::GlobalUnlock(h);
                }
            }
            ::CloseClipboard();
        }
        PushWString(L, s);
        return 1;
    }

    // getForegroundWindow()：返回前台窗口（HWND 以 number 表示；nil 时取前台）
    int l_getForegroundWindow(lua_State* L)
    {
        A().lua_pushinteger(L, (lua_Integer)(INT_PTR)::GetForegroundWindow());
        return 1;
    }
    int l_GetWindowText(lua_State* L)
    {
        HWND h = NULL;
        if (A().lua_gettop(L) >= 1 && A().lua_type(L, 1) != LUA_TNIL)
            h = (HWND)(INT_PTR)A().lua_tointeger(L, 1);
        if (h == NULL)
            h = ::GetForegroundWindow();
        TCHAR buf[512] = { 0 };
        ::GetWindowText(h, buf, 512);
        PushWString(L, buf);
        return 1;
    }
    // showWindow(window, show)：show 为 normal/max/min/hide/restore
    int l_showWindow(lua_State* L)
    {
        HWND h = NULL;
        if (A().lua_gettop(L) >= 1 && A().lua_type(L, 1) != LUA_TNIL)
            h = (HWND)(INT_PTR)A().lua_tointeger(L, 1);
        if (h == NULL)
            h = ::GetForegroundWindow();
        CString mode = (A().lua_gettop(L) >= 2) ? ToWString(L, 2) : CString(_T("normal"));
        int cmd = SW_SHOWNORMAL;
        if (mode == _T("max")) cmd = SW_MAXIMIZE;
        else if (mode == _T("min")) cmd = SW_MINIMIZE;
        else if (mode == _T("hide")) cmd = SW_HIDE;
        else if (mode == _T("restore")) cmd = SW_RESTORE;
        ::ShowWindow(h, cmd);
        return 0;
    }

    // GetShellFolder([CSIDL])：系统特殊文件夹路径
    int l_GetShellFolder(lua_State* L)
    {
        int csidl = (A().lua_gettop(L) >= 1) ? LInt(L, 1) : CSIDL_PROFILE;
        TCHAR buf[MAX_PATH] = { 0 };
        if (::SHGetFolderPath(NULL, csidl, NULL, 0, buf) == S_OK)
            PushWString(L, buf);
        else
            A().lua_pushnil(L);
        return 1;
    }

    // ---------- 以下补齐原版 ALMRun 其余 API ----------

    // setForegroundWindow(hwnd)：激活指定窗口
    int l_setForegroundWindow(lua_State* L)
    {
        HWND h = (HWND)(INT_PTR)A().lua_tointeger(L, 1);
        if (h) ::SetForegroundWindow(h);
        return 0;
    }
    // isWindowMax/Min/Shown(hwnd)：窗口状态查询
    int l_isWindowMax(lua_State* L)
    {
        HWND h = (HWND)(INT_PTR)A().lua_tointeger(L, 1);
        A().lua_pushboolean(L, h && (::GetWindowLong(h, GWL_STYLE) & WS_MAXIMIZE) != 0);
        return 1;
    }
    int l_isWindowMin(lua_State* L)
    {
        HWND h = (HWND)(INT_PTR)A().lua_tointeger(L, 1);
        A().lua_pushboolean(L, h && (::GetWindowLong(h, GWL_STYLE) & WS_MINIMIZE) != 0);
        return 1;
    }
    int l_isWindowShown(lua_State* L)
    {
        HWND h = (HWND)(INT_PTR)A().lua_tointeger(L, 1);
        A().lua_pushboolean(L, h && ::IsWindowVisible(h));
        return 1;
    }
    // getWindowSize(hwnd) -> width, height
    int l_getWindowSize(lua_State* L)
    {
        HWND h = (HWND)(INT_PTR)A().lua_tointeger(L, 1);
        if (h)
        {
            CRect r; ::GetWindowRect(h, &r);
            A().lua_pushinteger(L, r.Width());
            A().lua_pushinteger(L, r.Height());
            return 2;
        }
        return 0;
    }
    // getWindowPosition(hwnd) -> x, y
    int l_getWindowPosition(lua_State* L)
    {
        HWND h = (HWND)(INT_PTR)A().lua_tointeger(L, 1);
        if (h)
        {
            CRect r; ::GetWindowRect(h, &r);
            A().lua_pushinteger(L, r.left);
            A().lua_pushinteger(L, r.top);
            return 2;
        }
        return 0;
    }
    // GetWindowRect(hwnd)：返回 left, top, width, height（WinAPI 同名，完整矩形）
    int l_GetWindowRect(lua_State* L)
    {
        HWND h = (HWND)(INT_PTR)A().lua_tointeger(L, 1);
        if (h)
        {
            CRect r; ::GetWindowRect(h, &r);
            A().lua_pushinteger(L, r.left);
            A().lua_pushinteger(L, r.top);
            A().lua_pushinteger(L, r.Width());
            A().lua_pushinteger(L, r.Height());
            return 4;
        }
        return 0;
    }
    // findWindow([class], title)：按类名+标题查找窗口，返回 HWND
    int l_findWindow(lua_State* L)
    {
        CString cls = (A().lua_gettop(L) >= 2) ? ToWString(L, 1) : CString();
        CString title = (A().lua_gettop(L) >= 2) ? ToWString(L, 2)
                                                 : ToWString(L, 1);
        HWND h = ::FindWindow(cls.IsEmpty() ? NULL : (LPCTSTR)cls,
                              title.IsEmpty() ? NULL : (LPCTSTR)title);
        A().lua_pushinteger(L, (lua_Integer)(INT_PTR)h);
        return 1;
    }
    // findWindowEx([parent], [class], title)：查找子窗口，返回 HWND；parent 缺省为桌面
    int l_findWindowEx(lua_State* L)
    {
        HWND parent = (A().lua_gettop(L) >= 1 && A().lua_type(L, 1) != LUA_TNIL)
                          ? (HWND)(INT_PTR)A().lua_tointeger(L, 1) : NULL;
        CString cls = (A().lua_gettop(L) >= 3) ? ToWString(L, 2) : CString();
        CString title = (A().lua_gettop(L) >= 3)
                          ? ToWString(L, 3)
                          : (A().lua_gettop(L) >= 2 ? ToWString(L, 2) : CString());
        HWND h = ::FindWindowEx(parent, NULL, cls.IsEmpty() ? NULL : (LPCTSTR)cls,
                                title.IsEmpty() ? NULL : (LPCTSTR)title);
        A().lua_pushinteger(L, (lua_Integer)(INT_PTR)h);
        return 1;
    }
    // SetWindowPos(hwnd, x, y, w, h)：同时设置位置与大小
    int l_SetWindowPos(lua_State* L)
    {
        HWND h = (HWND)(INT_PTR)A().lua_tointeger(L, 1);
        int x = LInt(L, 2), y = LInt(L, 3), w = LInt(L, 4), hgt = LInt(L, 5);
        if (h)
            ::SetWindowPos(h, NULL, x,  y, w, hgt, SWP_NOZORDER);
        return 0;
    }
    // getMousePosition() -> x, y
    int l_getMousePosition(lua_State* L)
    {
        POINT pt; ::GetCursorPos(&pt);
        A().lua_pushinteger(L, pt.x);
        A().lua_pushinteger(L, pt.y);
        return 2;
    }
    // setMousePosition(x, y)
    int l_setMousePosition(lua_State* L)
    {
        int x = LInt(L, 1), y = LInt(L, 2);
        ::SetCursorPos(x, y);
        return 0;
    }
    // emptyRecycleBin()：清空回收站（忽略失败）
    int l_emptyRecycleBin(lua_State* /*L*/)
    {
        ::SHEmptyRecycleBin(NULL, NULL, 0);
        return 0;
    }
    // enterText(text)：向当前前台窗口发送文本（逐字符 Unicode 输入）
    int l_enterText(lua_State* L)
    {
        CString text = ToWString(L, 1);
        // 对齐原版：先延时 300ms 再发送（避免进程优先级问题导致丢失按键）
        ::Sleep(300);
        std::vector<INPUT> inputs;
        for (int i = 0; i < text.GetLength(); ++i)
        {
            INPUT down = { 0 };
            down.type = INPUT_KEYBOARD;
            down.ki.wScan = text[i];
            down.ki.dwFlags = KEYEVENTF_UNICODE;
            inputs.push_back(down);
            INPUT up = down; up.ki.dwFlags |= KEYEVENTF_KEYUP;
            inputs.push_back(up);
        }
        if (!inputs.empty())
            ::SendInput((UINT)inputs.size(), &inputs[0], sizeof(INPUT));
        return 0;
    }
    // InputBox(msg, caption, defvalue)：模态输入；defvalue 以 '*' 开头 → 密码框（对齐原版）
    // 修正（R2-P1-4）：原实现用裸 GetMessage 泵且对话框无 DLGPROC，
    //   按钮 BN_CLICKED 经 SendMessage 同步直送 DefDlgProc（同线程不进队列），
    //   GetMessage 永远取不到 WM_COMMAND → 点确定/取消无响应、循环空转挂死；
    //   且 GetMessage(&msg, NULL, 0, 0) 是全线程消息泵，脚本执行期间按热键可重入 Lua。
    // 现改为子类化对话框拦截 WM_COMMAND，用 PostQuitMessage 退出循环；
    //   模态期间禁用主窗口，阻止热键重入。
    struct InputBoxCtx
    {
        HWND    hEdit   = NULL;
        WNDPROC oldProc = NULL;
        bool    ok      = false;
        CString result;
    };
    static LRESULT CALLBACK InputBoxSubProc(HWND hDlg, UINT uMsg, WPARAM wParam, LPARAM lParam)
    {
        InputBoxCtx* ctx = (InputBoxCtx*)::GetWindowLongPtr(hDlg, GWLP_USERDATA);
        if (ctx && uMsg == WM_COMMAND)
        {
            WORD id = LOWORD(wParam);
            if (id == 1)   // IDOK（确定）
            {
                int n = ::GetWindowTextLength(ctx->hEdit) + 1;
                CString buf; ::GetWindowText(ctx->hEdit, buf.GetBuffer(n), n);
                buf.ReleaseBuffer();
                ctx->result = buf;
                ctx->ok = true;
                ::DestroyWindow(hDlg);
                ::PostQuitMessage(0);
                return 0;
            }
            if (id == 2)   // IDCANCEL（取消）
            {
                ctx->ok = false;
                ::DestroyWindow(hDlg);
                ::PostQuitMessage(0);
                return 0;
            }
        }
        if (ctx && uMsg == WM_CLOSE)   // 点右上角 X / Alt+F4
        {
            ctx->ok = false;
            ::DestroyWindow(hDlg);
            ::PostQuitMessage(0);
            return 0;
        }
        WNDPROC fallback = ctx ? ctx->oldProc : ::DefDlgProc;
        return ::CallWindowProc(fallback, hDlg, uMsg, wParam, lParam);
    }
    int l_InputBox(lua_State* L)
    {
        // 契约：InputBox(msg, caption, defvalue)
        //   arg1 = msg     → 对话框内提示文本（prompt）
        //   arg2 = caption → 对话框标题（title）
        //   arg3 = defvalue→ 编辑框默认值
        CString prompt = (A().lua_gettop(L) >= 1) ? ToWString(L, 1) : CString();
        CString title  = (A().lua_gettop(L) >= 2) ? ToWString(L, 2) : CString(_T("ALMRun"));
        CString defVal = (A().lua_gettop(L) >= 3) ? ToWString(L, 3) : CString();
        // 密码模式：defvalue 首字符为 '*' → 密码框，且初值清空（对齐原版 wxTE_PASSWORD）
        bool password = (!defVal.IsEmpty() && defVal[0] == _T('*'));
        if (password)
            defVal.Empty();

        // 模态期间禁用主窗口，阻止脚本执行中用户按热键重入 Lua 调用
        HWND hOwner = (g_pMainFrame && ::IsWindow(g_pMainFrame->m_hWnd))
                          ? g_pMainFrame->m_hWnd : NULL;
        if (hOwner)
            ::EnableWindow(hOwner, FALSE);

        HWND hDlg = ::CreateWindowEx(0, _T("#32770"), title,
            WS_CAPTION | WS_SYSMENU | WS_VISIBLE | WS_POPUP,
            CW_USEDEFAULT, CW_USEDEFAULT, 300, 140, NULL, NULL, NULL, NULL);
        if (!hDlg)
        {
            if (hOwner) ::EnableWindow(hOwner, TRUE);
            A().lua_pushnil(L);
            return 1;
        }
        if (!prompt.IsEmpty())
            ::CreateWindowEx(0, _T("STATIC"), prompt,
                WS_CHILD | WS_VISIBLE, 10, 10, 280, 20, hDlg, (HMENU)1002, NULL, NULL);
        DWORD editStyle = WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL;
        if (password)
            editStyle |= ES_PASSWORD;
        HWND hEdit = ::CreateWindowEx(0, _T("EDIT"), defVal,
            editStyle,
            10, 36, 280, 22, hDlg, (HMENU)1001, NULL, NULL);

        InputBoxCtx ctx;
        ctx.hEdit   = hEdit;
        ctx.oldProc = (WNDPROC)::SetWindowLongPtr(hDlg, GWLP_WNDPROC, (LONG_PTR)InputBoxSubProc);
        ::SetWindowLongPtr(hDlg, GWLP_USERDATA, (LONG_PTR)&ctx);

        ::CreateWindowEx(0, _T("BUTTON"), _T("确定"),
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | BS_DEFPUSHBUTTON,
            110, 72, 75, 24, hDlg, (HMENU)1, NULL, NULL);
        ::CreateWindowEx(0, _T("BUTTON"), _T("取消"),
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            200, 72, 75, 24, hDlg, (HMENU)2, NULL, NULL);

        ::SetFocus(hEdit);
        MSG msg;
        while (::GetMessage(&msg, NULL, 0, 0))
        {
            if (!::IsWindow(hDlg))
                break;
            if (!::IsDialogMessage(hDlg, &msg))
            {
                ::TranslateMessage(&msg);
                ::DispatchMessage(&msg);
            }
        }
        // 异常路径兜底：若循环因 WM_QUIT 之外的原因退出而对话框仍在，确保释放
        if (::IsWindow(hDlg))
            ::DestroyWindow(hDlg);
        // 消费线程队列中残留的 WM_QUIT：PostQuitMessage 是线程级退出标志，
        // 若循环经 break 路径退出而未消费（如对话框被外部销毁），WM_QUIT 会
        // 残留并让外层主消息循环（while GetMessage）意外退出整个程序。
        ::PeekMessage(&msg, NULL, WM_QUIT, WM_QUIT, PM_REMOVE);
        if (hOwner)
            ::EnableWindow(hOwner, TRUE);

        if (ctx.ok)
            PushWString(L, ctx.result);
        else
            A().lua_pushnil(L);
        return 1;
    }

    // setTimer(ms, oneShot, func)：返回 handler（对齐原版异步定时器语义）
    int l_setTimer(lua_State* L)
    {
        int ms = LInt(L, 1);
        bool oneShot = (A().lua_toboolean(L, 2) != 0);
        if (A().lua_type(L, 3) != LUA_TFUNCTION)
            A().luaL_error(L, "can't find the timer callback");
        // R2-P2-1：luaL_ref 取的是「栈顶」而非第 3 参。Lua 侧多传参（如 4 参）时栈顶是
        // 额外参数，直接 luaL_ref 会把回调引用错挂到 extra 上 → 回调永不触发。
        // 先把第 3 个参数（回调）显式复制到栈顶，再取引用。
        A().lua_pushvalue(L, 3);
        int luaRef = A().luaL_ref(L, LUA_REGISTRYINDEX);
        void* handler = NULL;
        if (g_pMainFrame)
            handler = g_pMainFrame->LuaSetTimer(ms, oneShot, luaRef);
        if (handler == NULL)
        {
            // 定时器创建失败（窗口未就绪 / 间隔非法）：无人接管回调，
            // 必须立即归还引用，否则每失败一次就泄漏一个 Lua 函数
            A().luaL_unref(L, LUA_REGISTRYINDEX, luaRef);
            A().lua_pushnil(L);
            return 1;
        }
        A().lua_pushlightuserdata(L, handler);
        return 1;
    }
    // clearTimer(handler)：按 handler 注销定时器（对齐原版）
    int l_clearTimer(lua_State* L)
    {
        if (A().lua_type(L, 1) != LUA_TLIGHTUSERDATA)
            return 0;   // 传非 handler（含 nil）：直接忽略，避免把无效值当句柄
        void* handler = A().lua_touserdata(L, 1);
        if (handler == NULL)
            return 0;
        if (g_pMainFrame)
            g_pMainFrame->LuaClearTimer(handler);
        return 0;
    }
    // registerGesture(seq, func)：注册脚本级鼠标手势。
    // seq 为方向序列（如 "URD"：上右上 / U=上 D=下 L=左 R=右，最多 8 步）。
    // 手势识别成功后优先于命令绑定执行 func。返回 true=注册成功。
    // 引用所有权归主窗口 m_luaGestures：同序列重复注册自动释放旧回调；
    // 脚本重载时由 ReloadScripts 统一清理（脚本自身无需反注册）。
    int l_registerGesture(lua_State* L)
    {
        CString seq = ToWString(L, 1);
        if (A().lua_type(L, 2) != LUA_TFUNCTION)
            A().luaL_error(L, "registerGesture: callback function expected");
        // 与 l_setTimer 相同：显式复制第 2 参到栈顶再取引用，防多传参挂错
        A().lua_pushvalue(L, 2);
        int luaRef = A().luaL_ref(L, LUA_REGISTRYINDEX);
        bool ok = (g_pMainFrame != NULL) && g_pMainFrame->LuaRegisterGesture(seq, luaRef);
        if (!ok)
        {
            // 序列非法 / 主窗口未就绪：无人接管回调，立即归还引用防泄漏
            A().luaL_unref(L, LUA_REGISTRYINDEX, luaRef);
            A().lua_pushboolean(L, 0);
            return 1;
        }
        A().lua_pushboolean(L, 1);
        return 1;
    }
    // clearGesture()：清除当前全部脚本级手势（重载脚本前由 ReloadScripts 自动调用；
    // 脚本若动态增删手势也可主动调用）
    int l_clearGesture(lua_State* /*L*/)
    {
        if (g_pMainFrame)
            g_pMainFrame->LuaClearAllGestures();
        return 0;
    }
    // ReConfig()：重新加载 Lua 配置脚本
    int l_ReConfig(lua_State* /*L*/)
    {
        if (g_pMainFrame)
            g_pMainFrame->ReloadScripts();
        return 0;
    }
    // wxURL(uri[, proxy])：返回网页内容字符串（对齐原版 wxURL_GET，http，支持代理）
    int l_wxURL(lua_State* L)
    {
        CString url = ToWString(L, 1);
        CString proxy = (A().lua_gettop(L) >= 2) ? ToWString(L, 2) : CString();
        CString body, err = SystemServices::HttpGet(url, proxy, body);
        if (!err.IsEmpty())
            PushWString(L, err);   // 出错返回 "Error: ..."（对齐原版）
        else
            PushWString(L, body);
        return 1;
    }
    int l_TestConfig(lua_State* /*L*/)
    {
        if (g_pMainFrame)
            g_pMainFrame->RunConfig();
        return 0;
    }

    // log(...)：写入调试日志（受环境变量 ALMRUN_DEBUG 控制，
    // 写 exe 同目录 almrun_debug.log，带 YYYY-MM-DD HH:MM:SS 时间戳）
    // 本函数不负责格式化：各参数 tostring 后以空格连接成一行写入。
    // 需要 printf 风格格式化时请在 Lua 侧自行 string.format，
    // 如 log(string.format("DoFile %s", file))。
    int l_log(lua_State* L)
    {
        int top = A().lua_gettop(L);
        if (top <= 0)
            return 0;
        std::string out="[LUA]";
        for (int i = 1; i <= top; ++i)
        {
            if (i > 1)
                out += ' ';
            int t = A().lua_type(L, i);
            if (t == LUA_TSTRING)
            {
                size_t slen = 0;
                const char* s = A().lua_tolstring(L, i, &slen);
                out.append(s ? s : "(nil)", s ? slen : 5);
            }
            else if (t == LUA_TNUMBER)
            {
                // lua_tolstring 会就地转换数字并额外压栈，循环里用会撑爆栈；
                // 数字改用 lua_tonumber 自行格式化，避免栈增长。
                double v = A().lua_tonumber(L, i);
                char nb[64];
                _snprintf(nb, sizeof(nb) - 1, "%.15g", v);
                nb[sizeof(nb) - 1] = '\0';
                out += nb;
            }
            else if (t == LUA_TBOOLEAN)
                out += A().lua_toboolean(L, i) ? "true" : "false";
            else if (t == LUA_TNIL)
                out += "(nil)";
            else
            {
                // table/function/userdata/thread：给出类型名占位
                switch (t)
                {
                case LUA_TTABLE:        out += "<table>";     break;
                case LUA_TFUNCTION:     out += "<function>";  break;
                case LUA_TUSERDATA:
                case LUA_TLIGHTUSERDATA: out += "<userdata>"; break;
                case LUA_TTHREAD:       out += "<thread>";    break;
                default:                out += "<value>";     break;
                }
            }
        }
        // UTF-8 → UTF-16 写入日志
        CString msg;
        int len = ::MultiByteToWideChar(CP_UTF8, 0, out.c_str(), (int)out.size(), NULL, 0);
        if (len > 0)
        {
            ::MultiByteToWideChar(CP_UTF8, 0, out.c_str(), (int)out.size(), msg.GetBuffer(len), len);
            msg.ReleaseBuffer(len);
        }
        else
            msg = CString(out.c_str());
        ALMRunWriteLog(msg);
        return 0;
    }

    // 测试引擎用：把会污染真实运行态的副作用 API 重定向为 no-op（返回 0 = nil）
    static int l_noop(lua_State* /*L*/)
    {
        return 0;
    }
} // namespace

// 注册所有 API 到 Lua 全局
// 注意：必须在匿名命名空间之外定义（LuaEngine.cpp 以外部链接引用它）
void ALMRun_RegisterApis(lua_State* L, CLuaApi& api, bool sideEffects)
{
    static const luaL_Reg funcs[] = {
        // ---- 程序 / Shell ----
        { "ShellExecute", l_shellExecute },         // 主名
        { "shellExecute", l_shellExecute },         // 别名
        { "run", l_shellExecute },                  // 别名
        { "KeyPress", l_keyPress },
        { "keyPress", l_keyPress },                 // 别名
        { "EnterKey", l_enterKey },
        { "enterKey", l_enterKey },                 // 别名
        { "EnterText", l_enterText },
        { "enterText", l_enterText },               // 别名
        { "InputBox", l_InputBox },
        { "Sleep", l_sleep },
        { "sleep", l_sleep },                       // 别名
        { "wxURL", l_wxURL },

        // ---- 命令 / 热键 ----
        { "AddCommand", l_addCommand },
        { "addCommand", l_addCommand },             // 别名
        { "EnableCommandKey", l_enableCommandKey },
        { "enableCommandKey", l_enableCommandKey }, // 别名
        { "DisableCommandKey", l_disableCommandKey },
        { "disableCommandKey", l_disableCommandKey }, // 别名
        { "ReConfig", l_ReConfig },
        { "TestConfig", l_TestConfig },
        { "DbgLog", l_log },

        // ---- 窗口：标题 / 移动 / 大小 ----
        { "WinGetTitle", l_winGetTitle },
        { "winGetTitle", l_winGetTitle },           // 别名
        { "SetWindowText", l_winSetTitle },
        { "winSetTitle", l_winSetTitle },           // 别名
        { "setWindowText", l_winSetTitle },         // 别名
        { "MoveWindow", l_winMove },
        { "winMove", l_winMove },                   // 别名
        { "setWindowPosition", l_winMove },         // 别名
        { "SetWindowSize", l_winResize },
        { "winResize", l_winResize },               // 别名
        { "setWindowSize", l_winResize },           // 别名
        { "GetWindowSize", l_getWindowSize },
        { "getWindowSize", l_getWindowSize },       // 别名
        { "GetWindowPosition", l_getWindowPosition },
        { "getWindowPosition", l_getWindowPosition }, // 别名
        { "GetWindowRect", l_GetWindowRect },

        // ---- 窗口：显示 / 置顶 / 关闭 ----
        { "WinShow", l_winShow },
        { "winShow", l_winShow },                   // 别名
        { "WinHide", l_winHide },
        { "winHide", l_winHide },                   // 别名
        { "WinMinimize", l_winMinimize },
        { "winMinimize", l_winMinimize },           // 别名
        { "WinMaximize", l_winMaximize },
        { "winMaximize", l_winMaximize },           // 别名
        { "WinRestore", l_winRestore },
        { "winRestore", l_winRestore },             // 别名
        { "WinClose", l_winClose },
        { "winClose", l_winClose },                 // 别名
        { "closeWindow", l_winClose },              // 别名
        { "SetTopMost", l_winTopMost },
        { "setTopMost", l_winTopMost },             // 别名
        { "ShowWindow", l_showWindow },
        { "showWindow", l_showWindow },             // 别名
        { "GetWindowText", l_GetWindowText },

        // ---- 窗口：前台 / 激活 / 状态 ----
        { "GetForegroundWindow", l_getForegroundWindow },
        { "getForegroundWindow", l_getForegroundWindow }, // 别名
        { "SetForegroundWindow", l_setForegroundWindow },
        { "setForegroundWindow", l_setForegroundWindow }, // 别名
        { "IsZoomed", l_isWindowMax },
        { "isWindowMax", l_isWindowMax },           // 别名
        { "IsIconic", l_isWindowMin },
        { "isWindowMin", l_isWindowMin },           // 别名
        { "IsWindowVisible", l_isWindowShown },
        { "isWindowShown", l_isWindowShown },       // 别名

        // ---- 窗口：查找 ----
        { "FindWindow", l_findWindow },
        { "findWindow", l_findWindow },             // 别名
        { "FindWindowEx", l_findWindowEx },
        { "findWindowEx", l_findWindowEx },         // 别名
        { "SetWindowPos", l_SetWindowPos },

        // ---- 剪贴板 ----
        { "SetClipboardData", l_setClipboard },
        { "setClipboard", l_setClipboard },         // 别名
        { "GetClipboardData", l_GetClipboardData },
        { "getClipboard", l_GetClipboardData },     // 别名（功能相同，共用一个实现）

        // ---- 鼠标 ----
        { "GetCursorPos", l_getMousePosition },
        { "getMousePosition", l_getMousePosition }, // 别名
        { "SetCursorPos", l_setMousePosition },
        { "setMousePosition", l_setMousePosition }, // 别名

        // ---- 目录 / 文件 ----
        { "GetCurrentDirectory", l_getCurrentDir },
        { "getCurrentDir", l_getCurrentDir },       // 别名
        { "GetTempPath", l_getTempDir },
        { "getTempDir", l_getTempDir },             // 别名
        { "GetHomeDir", l_getHomeDir },
        { "getHomeDir", l_getHomeDir },             // 别名
        { "GetDesktopDir", l_getDesktopDir },
        { "getDesktopDir", l_getDesktopDir },       // 别名
        { "GetShellFolder", l_GetShellFolder },
        { "FileExists", l_FileExists },
        { "DirExists", l_DirExists },
        { "ListDir", l_ListDir },

        // ---- 环境变量 ----
        { "GetEnv", l_GetEnv },
        { "SetEnv", l_SetEnv },

        // ---- 信息提示 ----
        { "message", l_message },
        { "MessageBox", l_MessageBox },

        // ---- 回收站 ----
        { "EmptyRecycleBin", l_emptyRecycleBin },
        { "emptyRecycleBin", l_emptyRecycleBin },   // 别名
        { "SHEmptyRecycleBin", l_emptyRecycleBin }, // 别名

        // ---- 配置 ----
        { "ConfigGet", l_configGet },
        { "configGet", l_configGet },               // 别名
        { "ConfigSet", l_configSet },
        { "configSet", l_configSet },               // 别名
        { "Config", l_config },
        { "config", l_config },                     // 别名

        // ---- 定时器 ----
        { "SetTimer", l_setTimer },
        { "setTimer", l_setTimer },                 // 别名
        { "ClearTimer", l_clearTimer },
        { "clearTimer", l_clearTimer },             // 别名

        // ---- 鼠标手势 ----
        { "RegisterGesture", l_registerGesture },
        { "registerGesture", l_registerGesture },   // 别名
        { "ClearGesture", l_clearGesture },
        { "clearGesture", l_clearGesture },         // 别名
        { NULL,  NULL }
    };
    // 逐条注册为全局函数（pushcclosure + setglobal）
    // 不使用 luaL_register(L, NULL, ...)：它要求调用前栈顶已压入目标表，
    // 栈空时在 Lua 5.1 下行为未定义，这里显式注册到全局表最稳妥。
    for (int i = 0; funcs[i].name != NULL; ++i)
    {
        api.lua_pushcclosure(L, funcs[i].func, 0);
        api.lua_setglobal(L, funcs[i].name);
    }
    // 测试引擎（sideEffects=false）：把会写入真实命令管理器 / 在主窗口注册定时器 /
    // 重载运行配置的副作用 API 重定向为 no-op，避免测试脚本污染运行态或持失效 ref 崩溃。
    if (!sideEffects)
    {
        const char* noop[] = {
            "AddCommand", "addCommand",
            "EnableCommandKey", "enableCommandKey",
            "DisableCommandKey", "disableCommandKey",
            "ReConfig", "TestConfig",
            "ReloadScripts", "RunConfig",
            "SetTimer", "setTimer",
            "ClearTimer", "clearTimer",
            "RegisterGesture", "registerGesture",
            "ClearGesture", "clearGesture",
            "InputBox",
            NULL
        };
        for (int i = 0; noop[i]; ++i)
        {
            api.lua_pushcclosure(L, l_noop, 0);
            api.lua_setglobal(L, noop[i]);
        }
    }
}
