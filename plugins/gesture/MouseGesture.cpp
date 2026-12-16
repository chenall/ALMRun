// MouseGesture.cpp - 鼠标手势识别与全局钩子实现
#include "stdafx.h"
#include "MouseGesture.h"

// ---------------------------------------------------------------
// 触发键统一映射（button 0=右 1=中 2=左）
// 钩子侧要用消息（WM_*BUTTONDOWN/UP），补发侧要用 SendInput 标志
// （MOUSEEVENTF_*DOWN/UP）。二者必须出自同一张表，否则改了触发键后
// 补发仍在发右键。声明在 MouseGesture.h；重构迁入插件时实现一度
// 丢失，此处按原语义补回。
// ---------------------------------------------------------------
void GestureButtonMsgs(int button, UINT& downMsg, UINT& upMsg)
{
    switch (button)
    {
    case 2:  downMsg = WM_LBUTTONDOWN; upMsg = WM_LBUTTONUP;   break;   // 左键
    case 1:  downMsg = WM_MBUTTONDOWN; upMsg = WM_MBUTTONUP;   break;   // 中键
    default: downMsg = WM_RBUTTONDOWN; upMsg = WM_RBUTTONUP;   break;   // 右键（默认）
    }
}

void GestureButtonFlags(int button, DWORD& downFlag, DWORD& upFlag)
{
    switch (button)
    {
    case 2:  downFlag = MOUSEEVENTF_LEFTDOWN;   upFlag = MOUSEEVENTF_LEFTUP;   break;
    case 1:  downFlag = MOUSEEVENTF_MIDDLEDOWN; upFlag = MOUSEEVENTF_MIDDLEUP; break;
    default: downFlag = MOUSEEVENTF_RIGHTDOWN;  upFlag = MOUSEEVENTF_RIGHTUP;  break;
    }
}

// ---------------------------------------------------------------
// 识别器
// ---------------------------------------------------------------
void CGestureRecognizer::Reset()
{
    m_seq.Empty();
    m_points.clear();
    m_start = m_anchor = m_last = { 0, 0 };
    m_gesturing = false;
}

void CGestureRecognizer::Begin(const POINT& pt)
{
    Reset();
    m_start = m_anchor = m_last = pt;
    m_points.push_back(pt);
}

bool CGestureRecognizer::AddPoint(const POINT& pt, int minDist, bool& changed)
{
    changed = false;
    // 抖动过滤：与上一个采样点几乎重合（含系统重复上报的同一点）则忽略
    if (!m_points.empty())
    {
        const POINT& p = m_points.back();
        if (abs(pt.x - p.x) < 2 && abs(pt.y - p.y) < 2)
            return m_gesturing;
    }
    // 容量封顶：1000Hz 鼠标长按 10s 可达上万个点，每帧全量拷贝/遍历会拖慢
    // 轨迹重绘。超过上限就隔点抽稀到一半（保留首点；识别只依赖 start/anchor/
    // last，不受影响，折线视觉上也看不出差别）。
    const size_t kMaxPoints = 4096;
    if (m_points.size() >= kMaxPoints)
    {
        size_t w = 1;
        for (size_t r = 2; r < m_points.size(); r += 2)
            m_points[w++] = m_points[r];
        m_points.resize(w);
    }
    m_points.push_back(pt);
    m_last = pt;

    if (!m_gesturing)
    {
        // 起点位移未超阈值：仍属「普通单击」，不进入手势
        if (TotalDist() < minDist)
            return false;
        m_gesturing = true;
        m_anchor = m_start;   // 第一段从按下点起算
    }

    const int dx = pt.x - m_anchor.x;
    const int dy = pt.y - m_anchor.y;
    if (abs(dx) + abs(dy) < minDist)
        return true;   // 尚未形成新方向段

    TCHAR dir;
    if (abs(dx) > abs(dy))
        dir = (dx > 0) ? _T('R') : _T('L');
    else
        dir = (dy > 0) ? _T('D') : _T('U');   // 屏幕坐标 y 向下

    if (!m_seq.IsEmpty() && m_seq[m_seq.GetLength() - 1] == dir)
    {
        m_anchor = pt;   // 同向延长：只挪锚点，不追加新段
        return true;
    }
    if (m_seq.GetLength() >= GESTURE_MAX_SEGMENTS)
        return true;

    m_seq += dir;
    m_anchor = pt;
    changed = true;
    return true;
}

int CGestureRecognizer::TotalDist() const
{
    const int dx = abs(m_last.x - m_start.x);
    const int dy = abs(m_last.y - m_start.y);
    return (dx > dy) ? dx : dy;
}

// ---------------------------------------------------------------
// 程序规则：通配匹配 + 进程完整性（UIPI）
// ---------------------------------------------------------------
namespace
{
    // * ? 通配（大小写不敏感）。经典双指针实现：无递归、无回溯栈。
    bool WildMatchI(const TCHAR* pat, const TCHAR* txt)
    {
        const TCHAR* pStar = NULL;
        const TCHAR* tStar = NULL;
        while (*txt != 0)
        {
            if (*pat == _T('?') || _totupper(*pat) == _totupper(*txt))
            {
                ++pat; ++txt;
            }
            else if (*pat == _T('*'))
            {
                pStar = pat++;
                tStar = txt;
            }
            else if (pStar != NULL)
            {
                pat = pStar + 1;
                txt = ++tStar;
            }
            else
            {
                return false;
            }
        }
        while (*pat == _T('*'))
            ++pat;
        return *pat == 0;
    }

    // 取进程完整性级别 RID（SECURITY_MANDATORY_*_RID）；失败返回 0。
    DWORD GetProcIntegrity(HANDLE hProc)
    {
        if (hProc == NULL)
            return 0;
        HANDLE hToken = NULL;
        if (!::OpenProcessToken(hProc, TOKEN_QUERY, &hToken))
            return 0;
        DWORD rid = 0;
        DWORD len = 0;
        ::GetTokenInformation(hToken, TokenIntegrityLevel, NULL, 0, &len);
        if (len > 0)
        {
            std::vector<BYTE> buf(len);
            if (::GetTokenInformation(hToken, TokenIntegrityLevel, &buf[0],
                                      len, &len))
            {
                const TOKEN_MANDATORY_LABEL* pTil =
                    reinterpret_cast<const TOKEN_MANDATORY_LABEL*>(&buf[0]);
                if (pTil->Label.Sid != NULL)
                {
                    const UCHAR n = *::GetSidSubAuthorityCount(pTil->Label.Sid);
                    if (n > 0)
                        rid = *::GetSidSubAuthority(pTil->Label.Sid,
                                                    (DWORD)(n - 1));
                }
            }
        }
        ::CloseHandle(hToken);
        return rid;
    }

    // 取窗口所属进程的完整性级别；打不开进程（权限更高/受保护）返回极大值表示"当作更高"
    DWORD WindowIntegrity(HWND hwnd)
    {
        DWORD pid = 0;
        ::GetWindowThreadProcessId(hwnd, &pid);
        if (pid == 0)
            return 0xFFFFFFFF;
        HANDLE hProc = ::OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
        if (hProc == NULL)
        {
            // 退回到受限查询；仍失败 → 保守当作权限更高（避免吞掉后补发不出去）
            hProc = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            if (hProc == NULL)
                return 0xFFFFFFFF;
        }
        const DWORD rid = GetProcIntegrity(hProc);
        ::CloseHandle(hProc);
        return (rid == 0) ? 0xFFFFFFFF : rid;   // 取不到也保守放行
    }
}

bool GestureWildMatch(const CString& pattern, const CString& text)
{
    if (pattern.IsEmpty())
        return true;   // 空 = 匹配任意
    CString p(pattern); p.MakeUpper();
    CString t(text);    t.MakeUpper();
    return WildMatchI((LPCTSTR)p, (LPCTSTR)t);
}

bool GestureRuleMatch(const CGestureRule& r, const CString& proc,
                      const CString& cls, const CString& title)
{
    if (!GestureWildMatch(r.process, proc))
        return false;
    if (!GestureWildMatch(r.cls, cls))
        return false;
    if (!r.title.IsEmpty())
    {
        // 标题：子串包含（不做通配，避免与 [] - 等常见符号冲突）
        CString pat(r.title); pat.MakeUpper();
        CString txt(title);   txt.MakeUpper();
        if (txt.Find(pat) < 0)
            return false;
    }
    return true;
}

// ---------------------------------------------------------------
// 钩子
// ---------------------------------------------------------------
CGestureHook* CGestureHook::s_pThis = NULL;

namespace
{
    // 全局手势挂起标志（录制浮层打开期间为 true；仅主线程读写，无需原子）
    bool g_hookSuspended = false;
}

void CGestureHook::SuspendAll(bool susp)
{
    g_hookSuspended = susp;
    // 挂起瞬间若手势正在进行（理论边缘）：取消并吞掉抬起，避免恢复后状态错乱
    if (susp && s_pThis != NULL && s_pThis->m_active)
        s_pThis->Cancel();
}

namespace
{
    // 取窗口所属进程的可执行文件名（小写由调用方处理）
    bool GetProcessNameOf(HWND hwnd, CString& out)
    {
        DWORD pid = 0;
        ::GetWindowThreadProcessId(hwnd, &pid);
        if (pid == 0)
            return false;
        HANDLE hProc = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (hProc == NULL)
            return false;
        TCHAR buf[MAX_PATH] = { 0 };
        DWORD size = MAX_PATH;
        BOOL ok = ::QueryFullProcessImageName(hProc, 0, buf, &size);
        ::CloseHandle(hProc);
        if (!ok || buf[0] == 0)
            return false;
        const TCHAR* name = _tcsrchr(buf, _T('\\'));
        out = (name != NULL) ? (name + 1) : buf;
        return true;
    }
}

HWND GestureWindowFromCursor()
{
    POINT pt = { 0, 0 };
    if (!::GetCursorPos(&pt))
        return NULL;
    HWND h = ::WindowFromPoint(pt);
    if (h == NULL)
        return NULL;
    return ::GetAncestor(h, GA_ROOT);   // 顶层窗口：跳过子控件
}

bool GestureWindowInfo(HWND hwnd, CString& proc, CString& cls, CString& title)
{
    if (hwnd == NULL)
        return false;
    if (GetProcessNameOf(hwnd, proc))
        proc.MakeLower();
    else
        proc.Empty();
    TCHAR buf[512] = { 0 };
    ::GetClassName(hwnd, buf, 256);
    cls = buf;
    buf[0] = 0;
    ::GetWindowText(hwnd, buf, 256);
    title = buf;
    return true;
}

CGestureHook::CGestureHook() {}

CGestureHook::~CGestureHook() { Uninstall(); }

bool CGestureHook::Install(HWND hNotify, const Params& p)
{
    if (m_hHook != NULL)
        Uninstall();
    m_hNotify = hNotify;
    SetParams(p);
    // 低级鼠标钩子：hMod 传 NULL 即可，回调在安装线程上下文执行（无需 DLL 注入）
    m_hHook = ::SetWindowsHookEx(WH_MOUSE_LL, Proc, NULL, 0);
    if (m_hHook == NULL)
        return false;
    s_pThis = this;
    return true;
}

void CGestureHook::Uninstall()
{
    if (m_hHook != NULL)
    {
        ::UnhookWindowsHookEx(m_hHook);
        m_hHook = NULL;
    }
    if (s_pThis == this)
        s_pThis = NULL;
    m_active = false;
    m_suppressUp = false;
    m_usedModifier = false;
    m_rec.Reset();
}

void CGestureHook::SetParams(const Params& p)
{
    m_params = p;
    // 参数变化：规则 / UIPI 缓存全部失效
    m_cacheHwnd     = NULL;
    m_cacheTitle.Empty();
    m_cacheAction   = -1;
    m_cacheUipiHwnd = NULL;
    m_cacheUipi     = false;
}

void CGestureHook::Cancel()
{
    if (!m_active)
        return;
    m_active = false;
    m_usedModifier = false;
    // 注意：这里 active 已经置 false，但 suppressUp 仍必须在钩子回调里
    // **先于** active 判断被消费（见 Proc），否则抬起事件会被当成孤立
    // UP 放行给目标程序（表现为"取消后目标窗口莫名弹菜单/选中"）。
    m_suppressUp = true;   // 抬起时吞掉：既不补发也不执行
    m_rec.Reset();
    Notify(GRMSG_CANCEL, 0, 0);
}

// 辅助键是否按住。钩子回调内调用（O(1)，无句柄、无分配），符合"回调必须轻量"要求。
bool CGestureHook::ModHeld() const
{
    switch (m_params.modifier)
    {
    case GMOD_CTRL:
        return (::GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    case GMOD_ALT:
        return (::GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
    case GMOD_SHIFT:
        return (::GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    case GMOD_WIN:
        return ((::GetAsyncKeyState(VK_LWIN) & 0x8000) != 0) ||
               ((::GetAsyncKeyState(VK_RWIN) & 0x8000) != 0);
    case GMOD_LBTN:
        return (::GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    case GMOD_MBTN:
        return (::GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0;
    case GMOD_XBTN1:
        return (::GetAsyncKeyState(VK_XBUTTON1) & 0x8000) != 0;
    case GMOD_XBTN2:
        return (::GetAsyncKeyState(VK_XBUTTON2) & 0x8000) != 0;
    default:
        break;
    }
    return true;   // GMOD_NONE：不要求辅助键
}

// UIPI：目标窗口进程完整性高于本进程时必须放行。
// 否则我们吞掉右键后 SendInput 补发会被系统拦截，用户在该窗口里右键完全失灵。
bool CGestureHook::HigherIntegrity(HWND hwnd)
{
    if (hwnd == NULL)
        return false;
    // 本进程完整性只算一次（进程级常量）
    static DWORD s_self = 0;
    if (s_self == 0)
        s_self = GetProcIntegrity(::GetCurrentProcess());
    if (s_self == 0)
        return false;   // 取不到自身级别：不做此判断
    const DWORD target = WindowIntegrity(hwnd);
    return target > s_self;
}

// HigherIntegrity 的缓存包装：一次按下只做一次 OpenProcess+OpenProcessToken。
bool CGestureHook::BlockedByUipi(HWND hwnd)
{
    if (hwnd == NULL)
        return false;
    if (hwnd == m_cacheUipiHwnd)
        return m_cacheUipi;
    m_cacheUipi     = HigherIntegrity(hwnd);
    m_cacheUipiHwnd = hwnd;
    return m_cacheUipi;
}

// 鼠标下窗口命中的规则动作（-1 = 未命中）。按 hwnd+标题缓存，避免每次按下
// 都查窗口信息。标题参与缓存键：浏览器切标签时窗口不变但标题变，仅按 hwnd
// 缓存会一直沿用旧判定。
int CGestureHook::RuleActionFor(HWND hwnd)
{
    if (hwnd == NULL)
        return -1;

    // 是否存在「标题非空」的启用规则：决定标题是否参与匹配。
    // 规则表通常个位数，O(n) 扫描远轻于跨进程查询。
    bool needTitle = false;
    for (size_t i = 0; i < m_params.rules.size(); ++i)
    {
        if (m_params.rules[i].enabled && !m_params.rules[i].title.IsEmpty())
        {
            needTitle = true;
            break;
        }
    }

    // 缓存命中判定（先于一切跨进程查询）：
    //  - hwnd 相同且无标题规则参与 → 判定不可能变化，直接返回缓存；
    //  - hwnd 相同且有标题规则 → 才需要取一次标题比对。
    // 此前把 GetWindowText 放在缓存比对之前，缓存命中时也照样取 ——
    // 与"按需获取"的初衷矛盾（GetWindowText 对无响应窗口可能同步阻塞）。
    if (hwnd == m_cacheHwnd)
    {
        if (!needTitle)
            return m_cacheAction;
        TCHAR buf[512] = { 0 };
        ::GetWindowText(hwnd, buf, 512);
        const CString title(buf);
        if (title == m_cacheTitle)
            return m_cacheAction;
    }

    CString title;
    if (needTitle)
    {
        TCHAR buf[512] = { 0 };
        ::GetWindowText(hwnd, buf, 512);
        title = buf;
    }

    CString proc;
    GetProcessNameOf(hwnd, proc);
    proc.MakeLower();
    TCHAR buf[512] = { 0 };
    ::GetClassName(hwnd, buf, 256);
    CString cls(buf);

    int act = -1;
    for (size_t i = 0; i < m_params.rules.size(); ++i)
    {
        const CGestureRule& r = m_params.rules[i];
        if (!r.enabled)
            continue;
        if (GestureRuleMatch(r, proc, cls, title))
        {
            act = r.action;
            break;   // 第一条命中优先
        }
    }
    m_cacheHwnd   = hwnd;
    m_cacheTitle  = title;
    m_cacheAction = act;
    return act;
}

bool CGestureHook::ShouldCapture(const POINT& pt)
{
    // 主窗口内默认不使用手势：保留结果列表的右键菜单
    if (m_params.hMainWnd != NULL && !m_params.enableInMain &&
        ::IsWindow(m_params.hMainWnd) && ::IsWindowVisible(m_params.hMainWnd))
    {
        CRect rc;
        ::GetWindowRect(m_params.hMainWnd, &rc);
        if (::PtInRect(&rc, pt))
            return false;
    }

    // 关键：判定「鼠标下的顶层窗口」，而不是前台窗口。
    // 手势发生在鼠标位置，真正接收输入的是鼠标下的窗口；多显示器 / 置顶窗口 /
    // 弹出菜单场景下 GetForegroundWindow 会判错。
    HWND h = ::WindowFromPoint(pt);
    if (h != NULL)
        h = ::GetAncestor(h, GA_ROOT);

    if (BlockedByUipi(h))
        return false;

    const int act = RuleActionFor(h);
    if (act == GRULE_DISABLE)
        return false;                       // 让位：完全放行，连 DOWN 都不吞
    if (act == GRULE_ENABLE)
        return true;                        // 白名单模式下强制启用
    if (act == GRULE_NEEDMOD)
        return NeedModifier() && ModHeld(); // 仅按住辅助键时启用
    // 未命中规则
    if (m_params.ruleMode == 1)
        return false;                       // 白名单模式：默认全部放行
    if (NeedModifier())
        return ModHeld();                   // 全局辅助键：未按则完全放行
    return true;
}

LRESULT CALLBACK CGestureHook::Proc(int nCode, WPARAM wParam, LPARAM lParam)
{
    if (nCode < 0)
        return ::CallNextHookEx(NULL, nCode, wParam, lParam);

    CGestureHook* p = s_pThis;
    if (p == NULL || p->m_hHook == NULL)
        return ::CallNextHookEx(NULL, nCode, wParam, lParam);

    const MSLLHOOKSTRUCT* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);
    if (ms == NULL)
        return ::CallNextHookEx(p->m_hHook, nCode, wParam, lParam);

    // 自己注入的事件（补发右键）：直接放行，避免递归
    if (ms->dwExtraInfo == GESTURE_MAGIC_EXTRAINFO)
        return ::CallNextHookEx(p->m_hHook, nCode, wParam, lParam);

    UINT downMsg = WM_RBUTTONDOWN, upMsg = WM_RBUTTONUP;
    GestureButtonMsgs(p->m_params.button, downMsg, upMsg);

    // 录制浮层打开期间：全部放行（浮层自己处理鼠标，全局手势不参与）。
    // 例外：挂起前 Cancel() 已吞掉 DOWN，它的配对 UP 仍须吞掉，保持 down/up
    // 对称 —— 否则孤立 UP 会透传给目标窗口。
    if (g_hookSuspended)
    {
        if (p->m_suppressUp && wParam == upMsg)
        {
            p->m_suppressUp = false;
            return 1;
        }
        return ::CallNextHookEx(p->m_hHook, nCode, wParam, lParam);
    }

    const POINT pt = ms->pt;

    if (wParam == downMsg)
    {
        // 新一轮按下开始：必须先清掉上轮遗留的吞除标记。
        // 若本次被放行（ShouldCapture=false），DOWN 已交给目标程序，
        // 此时绝不能再吞它的 UP —— 否则目标程序收到孤立 DOWN 会卡在按下状态。
        p->m_suppressUp = false;
        // ShouldCapture 内部已处理全部让位情形：主窗口内 / 管理员窗口(UIPI) /
        // 规则禁用 / 辅助键未按 → 一律完全放行（目标程序 100% 原生行为）
        if (!p->ShouldCapture(pt))
            return ::CallNextHookEx(p->m_hHook, nCode, wParam, lParam);
        p->m_active = true;
        p->m_usedModifier = p->NeedModifier();
        p->m_rec.Reset();
        p->m_rec.Begin(pt);
        return 1;   // 吞掉按下：避免目标窗口预响应
    }

    // 取消/超时后的抬起必须在这里就被吞掉：此时 m_active 已被 Cancel() 置 false，
    // 若放进下面的 if(m_active) 分支内判断，就会漏判 —— 孤立 UP 会透传给目标
    // 程序（右键菜单莫名弹出 / 拖动被意外提交）。
    if (p->m_suppressUp && wParam == upMsg)
    {
        p->m_suppressUp = false;
        return 1;
    }

    if (p->m_active)
    {
        if (wParam == WM_MOUSEMOVE)
        {
            if (::GetAsyncKeyState(VK_ESCAPE) & 0x8000)
            {
                p->Cancel();
                return 1;
            }
            bool changed = false;
            p->m_rec.AddPoint(pt, p->m_params.minDist, changed);
            // 采样转发门限：方向段变化立即转发；否则 10ms 一条。
            // 裸 move 可达 125~1000Hz，逐点 PostMessage 会把主线程消息队列
            // 打满（钩子回调恰在主线程消息循环派发 → 全系统鼠标延迟 → 卡顿）。
            const DWORD now = ::GetTickCount();
            if (changed || now - p->m_lastSampleTick >= 10)
            {
                p->m_lastSampleTick = now;
                p->Notify(GRMSG_SAMPLE, changed ? 1 : 0, 0);
            }
            // 移动必须放行！低级钩子吞掉 move = 系统级丢弃 = 光标冻结
            //（按住右键期间整个鼠标"动不了"）。底层窗口收到的只是
            // 无害的悬停移动：DOWN 已被吞，目标窗口并未进入拖拽状态。
            return ::CallNextHookEx(p->m_hHook, nCode, wParam, lParam);
        }
        if (wParam == upMsg)
        {
            // 注意：带 m_suppressUp 的 UP 已在上方（if(m_active) 之前）统一吞除，
            // 走到这里必然是正常抬起。
            const bool wasGesture = p->m_rec.Gesturing();
            p->m_active = false;

            if (!wasGesture)
            {
                // 未超阈值 = 普通单击：吞掉抬起，由主线程补发完整一对
                // （必须先补 down 再补 up，否则目标窗口收到孤立 up 不会弹菜单）
                //
                // 例外：因按住辅助键而启动的手势不补发 —— 否则会把「Ctrl+右键单击」
                // 这类组合塞给目标程序，少数程序（浏览器扩展 / IDE）会误触发。
                if (!p->m_usedModifier)
                {
                    // LPARAM 带上触发键：补发必须与吞掉的键一致
                    p->Notify(GRMSG_REPLAY,
                              GesturePackPoint(pt),
                              (LPARAM)p->m_params.button);
                }
                return 1;
            }
            p->Notify(GRMSG_DONE, GestureEncode(p->m_rec.Seq()), 0);
            return 1;
        }
        // 手势中按下其他鼠标键 → 一并吞掉并取消
        if (wParam == WM_LBUTTONDOWN || wParam == WM_RBUTTONDOWN ||
            wParam == WM_MBUTTONDOWN)
        {
            p->Cancel();
            return 1;
        }
    }

    return ::CallNextHookEx(p->m_hHook, nCode, wParam, lParam);
}
