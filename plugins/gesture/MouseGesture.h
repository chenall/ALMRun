// MouseGesture.h - 鼠标手势：方向序列识别 + 全局低级鼠标钩子
//
// 序列表示：存储/比较一律用 ASCII "UDLR"（上/下/左/右），显示时转箭头 "↑↓←→"。
// 坐标一律为屏幕坐标（物理像素），与 MSLLHOOKSTRUCT.pt 一致；
// 绘制时由调用方减去虚拟屏幕原点换算到 overlay 位图坐标。
#pragma once

#include "stdafx.h"
#include "GestureSeq.h"

#include <vector>

// ---- 辅助键（Modifier）----
// 设置后必须按住该键，手势才生效；未按住时触发键被完全放行（目标程序零感知）。
// 这是与「目标程序自带鼠标手势」共存的核心手段。
enum EGestureModifier
{
    GMOD_NONE   = 0,   // 无
    GMOD_CTRL   = 1,
    GMOD_ALT    = 2,
    GMOD_SHIFT  = 3,
    GMOD_WIN    = 4,
    GMOD_LBTN   = 5,   // 鼠标左键（注意：左键按下不会被吞，目标程序可见）
    GMOD_MBTN   = 6,   // 鼠标中键
    GMOD_XBTN1  = 7,   // 侧键 X1
    GMOD_XBTN2  = 8,   // 侧键 X2
};

// ---- 程序规则（与目标程序自带手势共存）----
// 一条规则描述「在哪些窗口里，手势该怎么让位」。非空字段全部匹配（AND）才算命中，
// 命中即停止（列表顺序 = 优先级）。
enum EGestureRuleAction
{
    GRULE_DISABLE = 0,   // 禁用手势：完全放行，目标程序原生行为 100% 保留
    GRULE_NEEDMOD = 1,   // 仅按住辅助键时启用：平时归它，按住归我
    GRULE_ENABLE  = 2,   // 始终启用（白名单模式下覆盖默认禁用）
};

struct CGestureRule
{
    CString process;             // 进程名（小写，支持 * ? 通配；空 = 匹配任意）
    CString cls;                 // 窗口类名（支持通配；空 = 匹配任意）
    CString title;               // 标题子串（空 = 匹配任意）
    int     action  = GRULE_DISABLE;
    bool    enabled = true;
};

// 取鼠标下的顶层窗口（WindowFromPoint + GA_ROOT）；失败返回 NULL
HWND GestureWindowFromCursor();
// 取窗口的进程名（纯文件名，小写）/ 类名 / 标题（供规则对话框显示与拾取器填充）
bool GestureWindowInfo(HWND hwnd, CString& proc, CString& cls, CString& title);
// 规则是否命中该窗口（进程名/类名/标题均需匹配；调用方传入已解析好的三项）
bool GestureRuleMatch(const CGestureRule& r, const CString& proc,
                      const CString& cls, const CString& title);

// ---- 插件内部私有消息（Notify 目标 = 插件内部消息窗口）----
// 与宿主 AppMessages 完全无关：SAMPLE/DONE/CANCEL/REPLAY 在插件内闭环，
// 接收端是 Plugin.cpp 的 CPluginWnd。钩子与入口共用，宏必须在此定义。
#define GRMSG_SAMPLE  (WM_APP + 60)
#define GRMSG_DONE    (WM_APP + 61)
#define GRMSG_CANCEL  (WM_APP + 62)
#define GRMSG_REPLAY  (WM_APP + 63)

// ---- 触发键（button 0=右 1=中 2=左）统一映射 ----
// 钩子侧要用消息（WM_*BUTTONDOWN/UP），补发侧要用 SendInput 标志
// （MOUSEEVENTF_*DOWN/UP）。二者必须出自同一张表，否则改了触发键后
// 补发仍在发右键（旧实现把按钮硬编码在 ReplayRightClick 里）。
void GestureButtonMsgs(int button, UINT& downMsg, UINT& upMsg);
void GestureButtonFlags(int button, DWORD& downFlag, DWORD& upFlag);

// 坐标打包进 WPARAM（供 PostMessage 跨线程传参，避免堆分配）：
// 实现在共享的 GestureSeq.h（GesturePackPoint/GestureUnpackPoint），
// 此处不得重复定义 —— 双份 inline 定义会触发 C2084。

// ---- 识别器（纯逻辑，无窗口依赖）----
class CGestureRecognizer
{
public:
    void Reset();
    void Begin(const POINT& pt);

    // 追加采样点；minDist = 方向判定阈值（像素）。
    // changed 返回本次是否提交了新方向段（供调用方决定是否重绘）。
    // 返回是否已进入手势态（起点位移超过 minDist）。
    bool AddPoint(const POINT& pt, int minDist, bool& changed);

    const CString& Seq() const { return m_seq; }
    bool Gesturing() const { return m_gesturing; }
    // 全部采样点（屏幕坐标），供轨迹绘制
    const std::vector<POINT>& Points() const { return m_points; }
    // 起点到当前点的位移（切比雪夫距离，够用且省一次开方）
    int  TotalDist() const;

private:
    CString              m_seq;
    std::vector<POINT>   m_points;
    POINT                m_start  = { 0, 0 };   // 按下点
    POINT                m_anchor = { 0, 0 };   // 上次提交方向时的锚点
    POINT                m_last   = { 0, 0 };   // 最新点
    bool                 m_gesturing = false;
};

// ---- 全局低级鼠标钩子 ----
//
// 生命周期：随 CMainFrame 安装/卸载（主线程）。回调由系统在 GetMessage 时机
// 于安装线程（= 主线程）执行，因此内部状态无需加锁；但正因如此，回调里
// 绝不能做耗时操作——LowLevelHooksTimeout（默认 300ms）超时后系统会静默
// 摘钩且不再恢复。回调只做 O(1) 判定 + PostMessage，执行/绘制/查库全在主
// 线程的消息处理里完成。
class CGestureHook
{
public:
    CGestureHook();
    ~CGestureHook();

    struct Params
    {
        int      button       = 0;      // 触发键：0=右键 1=中键 2=左键
        int      modifier     = 0;      // 辅助键（EGestureModifier）：非 0 时必须按住才生效
        int      minDist      = 20;     // 方向判定阈值（像素）
        bool     enableInMain = false;  // 主窗口内是否启用（false：保留列表右键菜单）
        int      ruleMode     = 0;      // 规则模式：0=黑名单（除命中外都启用）1=白名单（仅命中启用）
        std::vector<CGestureRule> rules;
        HWND     hMainWnd     = NULL;   // 主窗口（用于「主窗口内不启用」判定）
    };

    bool Install(HWND hNotify, const Params& p);
    void Uninstall();
    bool IsInstalled() const { return m_hHook != NULL; }
    void SetParams(const Params& p);

    // 挂起/恢复全局手势（录制浮层打开期间调用：避免录制拖动与全局手势
    // 互相抢鼠标键 —— 否则右键被钩子吞掉，浮层收不到任何事件、看起来像卡死）。
    // 挂起时钩子全部放行；若挂起瞬间手势正在进行则先取消（吞掉抬起）。
    static void SuspendAll(bool susp);

    // 外部取消（超时 / Esc）：结束手势，并吞掉本次按键的抬起事件
    void Cancel();

    CGestureRecognizer& Rec() { return m_rec; }
    const CGestureRecognizer& Rec() const { return m_rec; }

private:
    static LRESULT CALLBACK Proc(int nCode, WPARAM wParam, LPARAM lParam);
    static CGestureHook* s_pThis;   // 低级钩子过程为静态，需单例指针

    // 是否应捕获本次按下（主窗口内 / 规则禁用 / 管理员窗口 → 放行）
    bool ShouldCapture(const POINT& pt);
    // 辅助键是否按住（O(1)）
    bool ModHeld() const;
    // 鼠标下顶层窗口应采用的规则动作：-1=未命中规则，否则为 EGestureRuleAction。
    // 结果按 hwnd 缓存（避免每次按下都开进程句柄 / 查窗口信息）
    int  RuleActionFor(HWND hwnd);
    // 目标窗口进程完整性级别是否高于本进程（高于 → 必须放行：补发会被 UIPI 拦截）
    static bool HigherIntegrity(HWND hwnd);
    // HigherIntegrity 的按 hwnd 缓存版本：完整性判定要 OpenProcess + OpenProcessToken，
    // 每次按下都做会让钩子回调变重（有 LowLevelHooksTimeout 摘钩风险）
    bool BlockedByUipi(HWND hwnd);
    // 本次手势是否要求辅助键（决定是否需要在抬起时补发普通单击）
    bool NeedModifier() const { return m_params.modifier != GMOD_NONE; }

    void Notify(UINT msg, WPARAM wp = 0, LPARAM lp = 0)
    {
        if (m_hNotify) ::PostMessage(m_hNotify, msg, wp, lp);
    }

    HHOOK    m_hHook  = NULL;
    HWND     m_hNotify = NULL;
    Params   m_params;
    bool     m_active = false;           // 触发键已按下，采样中
    bool     m_suppressUp = false;       // 取消/超时后：吞掉本次抬起，不补发
    bool     m_usedModifier = false;     // 本次手势是否因按住辅助键而启动
    DWORD    m_lastSampleTick = 0;       // 上次转发采样消息的时刻（10ms 门限防消息洪泛）
    CGestureRecognizer m_rec;

    // 窗口规则判定缓存（SetParams 时整体失效）。
    // 键 = 窗口句柄 + 标题：仅按 hwnd 缓存时，浏览器切标签这类「标题变了但
    // 窗口没变」的场景会一直用旧判定结果。标题只在存在「标题非空」的启用
    // 规则时才取（GetWindowText 会同步 SendMessage，有阻塞钩子回调的风险）。
    HWND     m_cacheHwnd = NULL;
    CString  m_cacheTitle;
    int      m_cacheAction = -1;
    // UIPI 判定缓存：与规则缓存同生命周期，但键不同（规则缓存可能被
    // 早期 return 跳过），故独立维护
    HWND     m_cacheUipiHwnd = NULL;
    bool     m_cacheUipi = false;
};
