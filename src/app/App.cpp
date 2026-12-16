// App.cpp - 应用入口
// A1: 骨架;  A3: 单实例+命令行;  D2: 配置化启动行为
#include "stdafx.h"
#include "App.h"
#include "AppMessages.h"
#include "AppConfig.h"
#include "MainFrame.h"
#include "LuaEngine.h"
#include "PluginHost.h"   // -safe-mode（LoadAll 在 MainFrame::OnCreate 内执行，需窗口创建前置位）

#include <vector>
#include <string>

// WTL 全局模块对象定义
CAppModule _Module;

namespace
{
    // 把命令行解析为参数列表
    std::vector<std::wstring> ParseCommandLine(LPCTSTR lpCmdLine)
    {
        std::vector<std::wstring> result;
        int argc = 0;
        LPWSTR* argv = ::CommandLineToArgvW(lpCmdLine, &argc);
        if (argv)
        {
            for (int i = 0; i < argc; ++i)
                result.push_back(argv[i]);
            ::LocalFree(argv);
        }
        return result;
    }

    std::wstring EncodeList(const std::vector<std::wstring>& items)
    {
        std::wstring s;
        for (size_t i = 0; i < items.size(); ++i)
        {
            if (i) s += L'\n';
            s += items[i];
        }
        return s;
    }

    void SendToMain(HWND hMain, DWORD dwData, const std::wstring& payload)
    {
        if (hMain == NULL || payload.empty())
            return;
        COPYDATASTRUCT cds;
        cds.dwData = dwData;
        cds.cbData = static_cast<DWORD>((payload.length() + 1) * sizeof(wchar_t));
        cds.lpData = (LPVOID)payload.c_str();
        ::SendMessage(hMain, WM_COPYDATA, (WPARAM)NULL, (LPARAM)&cds);
    }

    bool NotifyExistingInstance(LPCTSTR lpCmdLine)
    {
        HWND hMain = ::FindWindow(kMainFrameClass, NULL);
        if (hMain == NULL)
            return false;

        std::vector<std::wstring> args = ParseCommandLine(lpCmdLine);
        // 仅无参数时唤起主窗口；有文件参数（发送到/拖放到 exe）时不唤起，
        // 由主实例 OnCopyData 直接添加命令（单文件弹添加窗、多文件直接添加）
        if (args.empty())
            ::SendMessage(hMain, WM_ALMRUN_ACTIVATE, 0, 0);
        else
            SendToMain(hMain, kCopyDataCmdArgs, EncodeList(args));
        return true;
    }

    // 按系统能力声明最高的 DPI 感知级别（全部动态加载，Win7 安全回退）：
    //   Win10 1703+ → Per-Monitor V2（子窗口自动处理，体验最佳）
    //   Win10 1607+ → Per-Monitor
    //   Win8.1+     → PROCESS_PER_MONITOR_DPI_AWARE
    //   Win7 及更早 → System DPI Aware（SetProcessDPIAware）
    void SetupDpiAwareness()
    {
        HMODULE hUser = ::GetModuleHandleW(L"user32.dll");
        if (hUser)
        {
            typedef BOOL(WINAPI* pfnSetDpiAwarenessContext)(HANDLE);
            pfnSetDpiAwarenessContext p =
                (pfnSetDpiAwarenessContext)::GetProcAddress(
                    hUser, "SetProcessDpiAwarenessContext");
            if (p)
            {
                if (p(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
                    return;
                if (p(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE))
                    return;
            }
        }

        // Win8.1+：SetProcessDpiAwareness(PROCESS_PER_MONITOR_DPI_AWARE)
        HMODULE hShcore = ::LoadLibraryW(L"shcore.dll");
        if (hShcore)
        {
            typedef HRESULT(WINAPI* pfnSetProcessDpiAwareness)(int);
            pfnSetProcessDpiAwareness p =
                (pfnSetProcessDpiAwareness)::GetProcAddress(
                    hShcore, "SetProcessDpiAwareness");
            if (p && p(2 /* PROCESS_PER_MONITOR_DPI_AWARE */) == S_OK)
            {
                ::FreeLibrary(hShcore);
                return;
            }
            ::FreeLibrary(hShcore);
        }

        // Win7 及更早：System DPI Aware
        ::SetProcessDPIAware();
    }
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE /*hPrevInstance*/,
                    LPWSTR lpCmdLine, int nCmdShow)
{
    DbgLog(_T("[APP] wWinMain enter\n"));
    // 启动早期把进程当前工作目录固定为 exe 所在目录：
    // LuaEx\ALMRun.lua 及 config 下脚本使用相对路径（'LuaEx/base.lua' 等），
    // 相对路径以当前目录为基准，从其它目录启动会解析到启动目录导致配置/脚本
    // 位置漂移。切到 exe 目录后，所有相对路径一律固定在程序目录（对齐原版行为）。
    {
        TCHAR szExe[MAX_PATH] = { 0 };
        ::GetModuleFileName(NULL, szExe, MAX_PATH);
        TCHAR* slash = _tcsrchr(szExe, _T('\\'));
        if (slash) *slash = 0;
        ::SetCurrentDirectory(szExe);
        DbgLog(_T("[APP] cwd -> %ls\n"), szExe);
    }
    // 启动早期注入内置变量到进程环境块（ALMRUN_HOME/Desktop 等），
    // 使通过 ALMRun 启动的子进程（cmd 等）都能继承；与 Lua 解耦
    ALMRunInjectBuiltinEnv();
    // 声明 DPI 感知（Per-Monitor 降级链，Win7 回退 System DPI Aware）：
    // 布局按 Theme::dpiScale 等比缩放（见 Theme::S），高 DPI 下清晰且尺寸正确；
    // Per-Monitor 下主窗口跨屏/改缩放即时响应（WM_DPICHANGED）。
    SetupDpiAwareness();
    HRESULT hRes = ::CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    ATLASSERT(SUCCEEDED(hRes));
    (void)hRes;   // Release 下 ATLASSERT 为空，避免 C4189

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_WIN95_CLASSES };
    ::InitCommonControlsEx(&icc);

    _Module.Init(NULL, hInstance);
    DbgLog(_T("[APP] _Module.Init done\n"));

    // ---- 单实例检查 ----
    HANDLE hMutex = ::CreateMutex(NULL, TRUE, kAppMutexName);
    const bool bIsFirstInstance = (hMutex != NULL) &&
                                  (::GetLastError() != ERROR_ALREADY_EXISTS);
    if (!bIsFirstInstance)
    {
        ::CloseHandle(hMutex);
        NotifyExistingInstance(lpCmdLine);
        _Module.Term();
        ::CoUninitialize();
        return 0;
    }

    // ---- GDI+ 初始化（皮肤背景平铺图 / 图标加载）----
    ULONG_PTR gdiplusToken = 0;
    Gdiplus::GdiplusStartupInput gdiplusInput;
    Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusInput, NULL);

    // ---- 命令行安全模式：-safe-mode 跳过全部插件（防坏插件拖垮启动）----
    {
        std::vector<std::wstring> earlyArgs = ParseCommandLine(lpCmdLine);
        for (size_t i = 0; i < earlyArgs.size(); ++i)
        {
            if (earlyArgs[i] == L"-safe-mode" || earlyArgs[i] == L"/safe-mode")
            {
                CPluginHost::Get().SetSafeMode(true);
                DbgLog(_T("[APP] -safe-mode: plugins will be skipped\n"));
                break;
            }
        }
    }

    // ---- 创建主窗口 ----
    int nRet = 0;
    {
        DbgLog(_T("[APP] creating main window\n"));
        CMainFrame wndMain;
        if (!wndMain.CreateMainWindow())
        {
            DbgLog(_T("[APP] CreateMainWindow FAILED\n"));
            Gdiplus::GdiplusShutdown(gdiplusToken);
            _Module.Term();
            ::CoUninitialize();
            ::ReleaseMutex(hMutex);
            ::CloseHandle(hMutex);
            return 1;
        }

        // 启动行为：配置 hideOnStart 或命令行 -min 则隐藏
        CAppConfig cfg;
        cfg.Load();
        bool hideOnStart = cfg.hideOnStart;

        std::vector<std::wstring> args = ParseCommandLine(lpCmdLine);
        for (size_t i = 0; i < args.size(); ++i)
        {
            if (args[i] == L"-min" || args[i] == L"/min")
                hideOnStart = true;
        }

        if (hideOnStart)
            wndMain.ShowWindow(SW_HIDE);
        else
            wndMain.ShowWindow(nCmdShow);

        // 处理启动参数（拖放文件等）
        wndMain.ProcessCommandLine(lpCmdLine);
        DbgLog(_T("[APP] message loop starting\n"));

        CMessageLoop theLoop;
        _Module.AddMessageLoop(&theLoop);
        theLoop.AddMessageFilter(&wndMain);   // 程序内热键（Alt+配置/命令/退出）
        nRet = theLoop.Run();
        _Module.RemoveMessageLoop();
        DbgLog(_T("[APP] message loop exited\n"));
        wndMain.DestroyWindow();
    }

    Gdiplus::GdiplusShutdown(gdiplusToken);
    ::ReleaseMutex(hMutex);
    ::CloseHandle(hMutex);

    _Module.Term();
    ::CoUninitialize();

    return nRet;
}
