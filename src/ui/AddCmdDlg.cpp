// AddCmdDlg.cpp - 添加/编辑命令实现
#include "stdafx.h"
#include "AddCmdDlg.h"
#include "SystemServices.h"

#include <thread>

BOOL CAddCmdDlg::OnInitDialog(HWND /*wndFocus*/, LPARAM /*lInitParam*/)
{
    m_skin.EnableAcrylicFor(m_hWnd);   // 深色换肤 + 可选毛玻璃
    m_skin.BeginDpi(m_hWnd);   // 对话框按所在显示器 DPI 缩放（创建代码控件前）
    CenterWindow();   // 弹窗居中（模板位于 0,0，不居中会出现在屏幕左上角）
    // 标题
    SetWindowText(m_cmd.name.IsEmpty() && m_cmd.path.IsEmpty()
                      ? _T("添加命令")
                      : _T("编辑命令"));

    ::SetDlgItemText(m_hWnd, IDC_EDT_NAME, m_cmd.name);
    ::SetDlgItemText(m_hWnd, IDC_EDT_PATH, m_cmd.path);
    ::SetDlgItemText(m_hWnd, IDC_EDT_ARGS, m_cmd.args);
    ::SetDlgItemText(m_hWnd, IDC_EDT_WORKDIR, m_cmd.workdir);
    ::SetDlgItemText(m_hWnd, IDC_EDT_DESC, m_cmd.desc);

    // 行为复选框：从命令路径解析前缀反填（唯一进程?/管理员*/隐藏@/强制参数+）
    {
        SystemServices::CmdModifier mod;
        SystemServices::ParsePrefix(m_cmd.path, mod);
        ::SendDlgItemMessage(m_hWnd, IDC_CHK_SINGLEPROC, BM_SETCHECK,
                             mod.isSingleProc ? BST_CHECKED : BST_UNCHECKED, 0);
        ::SendDlgItemMessage(m_hWnd, IDC_CHK_FORCEADMIN, BM_SETCHECK,
                             mod.forceAdmin ? BST_CHECKED : BST_UNCHECKED, 0);
        ::SendDlgItemMessage(m_hWnd, IDC_CHK_HIDE, BM_SETCHECK,
                             mod.hideWindow ? BST_CHECKED : BST_UNCHECKED, 0);
        ::SendDlgItemMessage(m_hWnd, IDC_CHK_FORCEARGS, BM_SETCHECK,
                             mod.forceArgs ? BST_CHECKED : BST_UNCHECKED, 0);
    }

    // Lua 命令：path 以 --LUA 开头 → 勾选并回填代码
    bool isLua = m_cmd.path.Left(5).CompareNoCase(_T("--LUA")) == 0;
    if (isLua)
    {
        ::SendDlgItemMessage(m_hWnd, IDC_CHK_LUA, BM_SETCHECK,
                             BST_CHECKED, 0);
        CString code = m_cmd.path.Mid(5);
        code.Trim();
        ::SetDlgItemText(m_hWnd, IDC_EDT_LUA, code);
    }
    ApplyLuaMode();   // 按勾选状态切换路径/Lua 编辑区
    LayoutHeight();   // 按模式调整高度（非 Lua 模式更紧凑）

    // Lua 编辑框用等宽字体：代码清晰、行高正常（避免多行文字重叠）
    m_fontLua.CreateFont(-Theme::S(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE,
                         FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                         CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                         FIXED_PITCH | FF_MODERN, _T("Consolas"));
    ::SendDlgItemMessage(m_hWnd, IDC_EDT_LUA, WM_SETFONT,
                         (WPARAM)m_fontLua.m_hFont, TRUE);

    // 热键录制控件：覆盖占位按钮，加载已有热键
    {
        HWND hBtn = ::GetDlgItem(m_hWnd, IDC_BTN_HOTKEY);
        if (hBtn)
        {
            CRect rc;
            ::GetWindowRect(hBtn, &rc);
            ScreenToClient(&rc);
            ::ShowWindow(hBtn, SW_HIDE);
            m_hk.CreateHotkeyCtrl(m_hWnd, rc.left, rc.top,
                                  rc.Width(), rc.Height(), IDC_BTN_HOTKEY);
            UINT vk = 0, mod = 0;
            if (CHotkeyManager::FromString(m_cmd.hotkey, vk, mod))
                m_hk.SetHotkey(vk, mod);
        }
    }

    // 鼠标手势按钮：显示当前值（录制交互在 gesture 插件内，见 OnGestureBtn）
    m_gesture = m_cmd.gesture;
    UpdateGestureBtnText();

    // 焦点：Lua 模式到代码框，否则到路径框
    ::SetFocus(::GetDlgItem(m_hWnd, isLua ? IDC_EDT_LUA : IDC_EDT_PATH));
    return FALSE;
}

BOOL CAddCmdDlg::OnEraseBkgnd(CDCHandle dc) { return m_skin.OnEraseBkgnd(dc); }

LRESULT CAddCmdDlg::OnCtlColor(UINT uMsg, WPARAM wParam, LPARAM /*lParam*/,
                                BOOL& /*bHandled*/)
{
    return m_skin.OnCtlColor(uMsg, wParam);
}

bool CAddCmdDlg::IsLuaMode() const
{
    return (::SendDlgItemMessage(m_hWnd, IDC_CHK_LUA, BM_GETCHECK, 0, 0)
            == BST_CHECKED);
}

// 按 Lua 勾选状态切换路径/参数区与 Lua 编辑区显隐
void CAddCmdDlg::ApplyLuaMode()
{
    bool lua = IsLuaMode();
    int normal = lua ? SW_HIDE : SW_SHOW;   // 路径/参数区
    int luaShow = lua ? SW_SHOW : SW_HIDE;  // Lua 编辑区（含测试按钮）
    HWND h;
    if ((h = ::GetDlgItem(m_hWnd, IDC_LBL_PATH)))      ::ShowWindow(h, normal);
    if ((h = ::GetDlgItem(m_hWnd, IDC_EDT_PATH)))      ::ShowWindow(h, normal);
    if ((h = ::GetDlgItem(m_hWnd, IDC_BTN_BROWSE)))    ::ShowWindow(h, normal);
    if ((h = ::GetDlgItem(m_hWnd, IDC_LBL_ARGS)))      ::ShowWindow(h, normal);
    if ((h = ::GetDlgItem(m_hWnd, IDC_EDT_ARGS)))      ::ShowWindow(h, normal);
    if ((h = ::GetDlgItem(m_hWnd, IDC_BTN_PARAMHELP))) ::ShowWindow(h, normal);
    if ((h = ::GetDlgItem(m_hWnd, IDC_LBL_WORKDIR)))   ::ShowWindow(h, normal);
    if ((h = ::GetDlgItem(m_hWnd, IDC_EDT_WORKDIR)))   ::ShowWindow(h, normal);
    if ((h = ::GetDlgItem(m_hWnd, IDC_LBL_DESC)))      ::ShowWindow(h, normal);
    if ((h = ::GetDlgItem(m_hWnd, IDC_EDT_DESC)))      ::ShowWindow(h, normal);
    if ((h = ::GetDlgItem(m_hWnd, IDC_EDT_LUA)))       ::ShowWindow(h, luaShow);
    if ((h = ::GetDlgItem(m_hWnd, IDC_BTN_LUATEST)))   ::ShowWindow(h, luaShow);
    // 行为复选框仅对普通命令有效（Lua 命令无前缀）
    if ((h = ::GetDlgItem(m_hWnd, IDC_CHK_SINGLEPROC))) ::ShowWindow(h, normal);
    if ((h = ::GetDlgItem(m_hWnd, IDC_CHK_FORCEADMIN))) ::ShowWindow(h, normal);
    if ((h = ::GetDlgItem(m_hWnd, IDC_CHK_HIDE)))       ::ShowWindow(h, normal);
    if ((h = ::GetDlgItem(m_hWnd, IDC_CHK_FORCEARGS)))  ::ShowWindow(h, normal);
}

// 按模式移动确定/取消（非 Lua 上移，Lua 在编辑区下方）。
// 窗口尺寸由模板 DLU 控制（不在此改像素尺寸，避免内容截断）。
void CAddCmdDlg::LayoutHeight()
{
    bool lua = IsLuaMode();
    int okX1 = 196, okX2 = 248, okY = lua ? 148 : 198;   // 对话框单位 DLU
    RECT rc = { 0, 0, okX1, okY };
    ::MapDialogRect(m_hWnd, &rc);
    int pxX1 = rc.right, pxY = rc.bottom;
    rc = { 0, 0, okX2, 0 };
    ::MapDialogRect(m_hWnd, &rc);
    int pxX2 = rc.right;

    HWND hOk = GetDlgItem(IDC_BTN_OK);
    HWND hCancel = GetDlgItem(IDC_BTN_CANCEL);
    if (hOk)
        ::SetWindowPos(hOk, NULL, pxX1, pxY, 0, 0,
                       SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    if (hCancel)
        ::SetWindowPos(hCancel, NULL, pxX2, pxY, 0, 0,
                       SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

LRESULT CAddCmdDlg::OnLuaChecked(WORD /*wNotifyCode*/, WORD /*wID*/,
                                 HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    ApplyLuaMode();
    LayoutHeight();
    return 0;
}

// 测试按钮：用临时 Lua 引擎执行当前代码（不影响已保存命令）
LRESULT CAddCmdDlg::OnLuaTest(WORD /*wNotifyCode*/, WORD /*wID*/,
                              HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    TCHAR buf[MAX_PATH * 2] = { 0 };
    ::GetDlgItemText(m_hWnd, IDC_EDT_LUA, buf, MAX_PATH * 2);
    CString code = buf;
    code.Trim();
    if (code.IsEmpty())
    {
        ::MessageBox(m_hWnd, _T("请先输入 Lua 代码。"), _T("Lua 测试"),
                     MB_ICONINFORMATION);
        return 0;
    }

    // 上一次测试仍在跑：丢弃重复点击，避免并发创建多个 Lua state
    if (m_luaTestRunning.load())
        return 0;
    m_luaTestRunning.store(true);
    // 测试期间禁用按钮，给用户明确反馈
    if (HWND hBtn = ::GetDlgItem(m_hWnd, IDC_BTN_LUATEST))
        ::EnableWindow(hBtn, FALSE);

    if (!m_luaTestAlive)
        m_luaTestAlive = std::make_shared<std::atomic<bool>>(true);
    // 必须每次复位：上一轮测试结束时令牌已被置 false（对话框销毁路径）。
    // 若复用同一对话框对象再次 DoModal 而不复位，新测试的结果会被永久丢弃。
    m_luaTestAlive->store(true);
    std::shared_ptr<std::atomic<bool>> alive = m_luaTestAlive;

    // 工作线程执行 Lua（独立 state），避免死循环/耗时脚本卡住对话框
    std::thread([hwnd = m_hWnd, alive, code]() {
        CLuaEngine engine;
        engine.SetTestMode(true);   // 测试引擎：副作用 API 重定向为 no-op，隔离真实运行态
        bool ok = false;
        CString err;
        if (engine.Init())
        {
            if (engine.RunString(code))
                ok = true;
            else
                err = CLuaApi::LastErrText();   // LuaError 已写入
        }
        else
        {
            err = CLuaApi::LastErrText();
            if (err.IsEmpty())
                err = _T("Lua 引擎未就绪，无法测试。");
        }
        // 结果经堆指针回传（所有权随 PostMessage 转移）。
        // 对话框已销毁或投递失败时必须就地释放，否则每次都泄漏一个 CString。
        CString* payload = new CString(err);
        if (!alive->load() ||
            !::PostMessage(hwnd, WM_ALMRUN_LUATEST_DONE, ok ? 1 : 0,
                           (LPARAM)payload))
        {
            delete payload;
        }
    }).detach();
    return 0;
}

// 对话框销毁：通知测试线程停止回传，并回收队列中未派发的测试结果
void CAddCmdDlg::OnDestroy()
{
    if (m_luaTestAlive)
        m_luaTestAlive->store(false);
    MSG msg;
    while (::PeekMessage(&msg, m_hWnd, WM_ALMRUN_LUATEST_DONE,
                         WM_ALMRUN_LUATEST_DONE, PM_REMOVE))
        delete reinterpret_cast<CString*>(msg.lParam);
    // 测试线程可能已在投递失败 / 对话框销毁时退出，未在 OnLuaTestDone 复位，
    // 此处统一复位，避免对话框实例复用时「测试」按钮被永久禁用。
    m_luaTestRunning.store(false);
}

// Lua 测试结果回调（工作线程 PostMessage 回传，在主线程弹窗）
LRESULT CAddCmdDlg::OnLuaTestDone(UINT /*uMsg*/, WPARAM wParam,
                                  LPARAM lParam, BOOL& /*bHandled*/)
{
    bool ok = (wParam != 0);
    CString* pErr = reinterpret_cast<CString*>(lParam);
    CString err = pErr ? *pErr : CString();
    delete pErr;

    if (ok)
    {
        ::MessageBox(m_hWnd, _T("Lua 代码执行成功。"), _T("Lua 测试"),
                     MB_ICONINFORMATION);
    }
    else
    {
        CString msg;
        if (err.IsEmpty())
            msg = _T("Lua 代码执行出错（详见 almrun_debug.log）。");
        else
            msg = _T("Lua 代码执行出错：\n\n") + err;
        ::MessageBox(m_hWnd, msg, _T("Lua 测试"), MB_ICONWARNING);
    }
    // 允许下一次测试
    m_luaTestRunning.store(false);
    if (HWND hBtn = ::GetDlgItem(m_hWnd, IDC_BTN_LUATEST))
        ::EnableWindow(hBtn, TRUE);
    return 0;
}

void CAddCmdDlg::Collect()
{
    TCHAR buf[MAX_PATH * 2] = { 0 };
    ::GetDlgItemText(m_hWnd, IDC_EDT_NAME, buf, MAX_PATH * 2);
    m_cmd.name = buf;
    if (IsLuaMode())
    {
        // Lua 命令：path = --LUA <代码>，无参数
        ::GetDlgItemText(m_hWnd, IDC_EDT_LUA, buf, MAX_PATH * 2);
        CString code = buf;
        code.Trim();
        m_cmd.path = _T("--LUA ") + code;
        m_cmd.args.Empty();
        m_cmd.group = _T("命令");
    }
    else
    {
        ::GetDlgItemText(m_hWnd, IDC_EDT_PATH, buf, MAX_PATH * 2);
        CString rawPath = buf;
        // 解析并剥离已有前缀；再按行为复选框合并前缀写回（以复选框为准）
        SystemServices::CmdModifier mod;
        CString bare = SystemServices::ParsePrefix(rawPath, mod);
        CString prefix;
        bool chkSingle = (::SendDlgItemMessage(m_hWnd, IDC_CHK_SINGLEPROC,
                                               BM_GETCHECK, 0, 0) == BST_CHECKED);
        bool chkAdmin = (::SendDlgItemMessage(m_hWnd, IDC_CHK_FORCEADMIN,
                                              BM_GETCHECK, 0, 0) == BST_CHECKED);
        bool chkHide = (::SendDlgItemMessage(m_hWnd, IDC_CHK_HIDE,
                                             BM_GETCHECK, 0, 0) == BST_CHECKED);
        bool chkArgs = (::SendDlgItemMessage(m_hWnd, IDC_CHK_FORCEARGS,
                                             BM_GETCHECK, 0, 0) == BST_CHECKED);
        if (chkSingle) prefix += _T("?");
        if (chkAdmin)  prefix += _T("*");
        else if (mod.runAsAdmin) prefix += _T(">");   // 保留原有普通管理员前缀
        if (chkHide)  prefix += _T("@");
        if (chkArgs)  prefix += _T("+");
        m_cmd.path = prefix + bare;
        ::GetDlgItemText(m_hWnd, IDC_EDT_ARGS, buf, MAX_PATH * 2);
        m_cmd.args = buf;
        ::GetDlgItemText(m_hWnd, IDC_EDT_WORKDIR, buf, MAX_PATH * 2);
        m_cmd.workdir = buf;
        ::GetDlgItemText(m_hWnd, IDC_EDT_DESC, buf, MAX_PATH * 2);
        m_cmd.desc = buf;
    }

    // 热键（录制控件当前值）
    UINT vk = 0, mod = 0;
    m_hk.GetHotkey(vk, mod);
    if (vk)
        m_cmd.hotkey = CHotkeyManager::ToString(vk, mod);
    else
        m_cmd.hotkey.Empty();

    // 鼠标手势（成员当前值）。归一化后再入库：统一为大写 UDLR，
    // 避免箭头/小写字符写进 DB（运行期虽有 MakeUpper 兜底，但会留下脏数据）
    m_cmd.gesture = GestureNormalize(m_gesture);
}

// 「鼠标手势」按钮点击：调 gesture 插件的全屏浮层录制（按住左键拖动）。
// 取消返回 FALSE 时保持原值不变。
LRESULT CAddCmdDlg::OnGestureBtn(WORD /*wNotifyCode*/, WORD /*wID*/,
                                 HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    CString seq;
    if (CPluginHost::Get().RecordGesture(L"gesture", m_hWnd, seq))
    {
        m_gesture = GestureNormalize(seq);
        UpdateGestureBtnText();
    }
    return 0;
}

// 手势按钮右键 = 清除（与热键控件「右键清除」语义一致）
void CAddCmdDlg::OnContextMenu(HWND hWnd, CPoint /*pt*/)
{
    if (hWnd == ::GetDlgItem(m_hWnd, IDC_BTN_GESTURE) && !m_gesture.IsEmpty())
    {
        m_gesture.Empty();
        UpdateGestureBtnText();
        return;
    }
    SetMsgHandled(FALSE);
}

void CAddCmdDlg::UpdateGestureBtnText()
{
    HWND hBtn = ::GetDlgItem(m_hWnd, IDC_BTN_GESTURE);
    if (hBtn == NULL)
        return;
    CString s = m_gesture.IsEmpty()
        ? CString(_T("点击设置..."))
        : GestureToArrows(m_gesture) + _T("  （右键清除）");
    ::SetWindowText(hBtn, s);
}

LRESULT CAddCmdDlg::OnParamHelp(WORD /*wNotifyCode*/, WORD /*wID*/,
                                HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    ::MessageBox(m_hWnd,
        _T("在“路径”或“参数”中可使用以下特殊参数，执行时自动替换：\n\n")
        _T("{%p}    用户输入的参数\n")
        _T("{%p+}   强制型参数（含 {%p+} 的命令执行时一定要输入参数）\n")
        _T("{%c}    剪贴板内容\n")
        _T("{%wt}   当前窗口的标题\n")
        _T("{%wd}   当前窗口的句柄\n\n")
        _T("命令路径开头可加前缀符号：\n")
        _T("@       隐藏执行\n")
        _T(">       请求管理员权限（NT6 及以上系统有效）\n")
        _T("+       必需输入参数，可组合使用\n\n")
        _T("示例：>@notepad.exe 以管理员权限隐藏运行记事本"),
        _T("特殊参数说明"), MB_ICONINFORMATION | MB_OK);
    return 0;
}

LRESULT CAddCmdDlg::OnBrowse(WORD /*wNotifyCode*/, WORD /*wID*/,
                             HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    // 文件选择
    OPENFILENAME ofn = { sizeof(ofn) };
    ofn.hwndOwner = m_hWnd;
    ofn.lpstrFilter = _T("所有文件\0*.*\0程序\0*.exe;*.bat;*.cmd;*.lnk;*.cpk\0")
                      _T("\0");
    ofn.lpstrFile = new TCHAR[MAX_PATH * 2]();
    ofn.nMaxFile = MAX_PATH * 2;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;  // 不改进程 CWD（否则 LuaEx 相对路径漂移）
    if (::GetOpenFileName(&ofn))
    {
        ::SetDlgItemText(m_hWnd, IDC_EDT_PATH, ofn.lpstrFile);
    }
    delete[] ofn.lpstrFile;
    return 0;
}

LRESULT CAddCmdDlg::OnOk(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                         BOOL& /*bHandled*/)
{
    Collect();
    if (m_cmd.path.IsEmpty())
    {
        ::MessageBox(m_hWnd, _T("请填写命令路径。"), _T("ALMRun"),
                     MB_ICONINFORMATION);
        return 0;
    }
    // Lua 命令：代码为空提示
    if (IsLuaMode() &&
        m_cmd.path.Left(5).CompareNoCase(_T("--LUA")) == 0 &&
        m_cmd.path.Mid(5).Trim().IsEmpty())
    {
        ::MessageBox(m_hWnd, _T("请输入 Lua 代码。"), _T("ALMRun"),
                     MB_ICONINFORMATION);
        return 0;
    }
    // 名称缺省：Lua 命令用固定名，普通命令用路径文件名
    if (m_cmd.name.IsEmpty())
    {
        if (IsLuaMode())
        {
            m_cmd.name = _T("Lua 命令");
        }
        else
        {
            CString p = m_cmd.path;
            int pos = p.ReverseFind(_T('\\'));
            if (pos >= 0) p = p.Mid(pos + 1);
            int dot = p.ReverseFind(_T('.'));
            if (dot > 0) p = p.Left(dot);
            m_cmd.name = p;
        }
    }
    EndDialog(IDOK);
    return 0;
}

LRESULT CAddCmdDlg::OnCancel(WORD /*wNotifyCode*/, WORD /*wID*/,
                             HWND /*hWndCtl*/, BOOL& /*bHandled*/)
{
    EndDialog(IDCANCEL);
    return 0;
}
