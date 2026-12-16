// GestureCtrl.h - 手势录制浮层（插件内；供 RecordGesture 导出接口驱动）
//
// 录制不在控件内拖动：弹出覆盖虚拟屏幕的半透明浮层，在其中用左键拖动，
// 阈值与运行时完全一致，保证「录成什么样就识别成什么样」。
//
// 插件化改造：不再有宿主编辑区的 BUTTON 录制控件 —— RecordGesture 导出
// 函数创建浮层后跑局部消息循环同步等待结果（录制期间父对话框消息照常
// 派发，但输入被全屏浮层接管）。
#pragma once

#include "stdafx.h"
#include "MouseGesture.h"
#include "Theme.h"

// 录制完成通知（wParam=序列编码，见 GestureEncode；0 表示已清除）
#define WM_ALMRUN_GESTURE_RECORDED (WM_APP + 51)

namespace GestureUI
{

// 录制浮层：覆盖虚拟屏幕，按住左键拖动手势，松开完成、Esc 取消
class CRecordOverlay : public CWindowImpl<CRecordOverlay>
{
public:
    DECLARE_WND_CLASS(_T("ALMRun_GestureRecord"))

    // owner：录制结束后回调（序列为空表示取消）
    bool CreateOverlay(HWND hOwner, int minDist)
    {
        m_hOwner = hOwner;
        m_minDist = minDist;
        // 浮层对象是控件的成员、跨多次录制复用：上一轮 Finish 置位的
        // m_finishing（防重入标记）必须在这里复位，否则第二轮起所有
        // Finish 直接 return —— 松开/右键/Esc 全部失效，表现为「卡死无法退出」。
        // 顺带复位轨迹状态，避免新浮层闪现上一轮的残迹。
        m_tracking = false;
        m_finishing = false;
        m_result.Empty();
        m_rec.Reset();
        // 关键：挂起全局手势钩子。否则钩子会把录制期间的右键/移动全部吞掉
        // 进入手势态，浮层收不到任何鼠标事件 —— 表现为「卡死、无法退出」，
        // 且松开右键还会误执行一条真实命令。
        CGestureHook::SuspendAll(true);
        CRect rc(::GetSystemMetrics(SM_XVIRTUALSCREEN),
                 ::GetSystemMetrics(SM_YVIRTUALSCREEN),
                 ::GetSystemMetrics(SM_XVIRTUALSCREEN) + ::GetSystemMetrics(SM_CXVIRTUALSCREEN),
                 ::GetSystemMetrics(SM_YVIRTUALSCREEN) + ::GetSystemMetrics(SM_CYVIRTUALSCREEN));
        if (Create(NULL, rc, NULL, WS_POPUP | WS_VISIBLE,
                   WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED) == NULL)
        {
            CGestureHook::SuspendAll(false);
            return false;
        }
        // 整体半透明：既能看清轨迹，又不完全遮挡下方内容
        ::SetLayeredWindowAttributes(m_hWnd, 0, 150, LWA_ALPHA);
        ShowWindow(SW_SHOW);
        SetFocus();
        return true;
    }

    ~CRecordOverlay() { CGestureHook::SuspendAll(false); }   // 兜底：异常销毁也恢复钩子

    BEGIN_MSG_MAP(CRecordOverlay)
        MSG_WM_ERASEBKGND(OnEraseBkgnd)
        MSG_WM_PAINT(OnPaint)
        MSG_WM_LBUTTONDOWN(OnLButtonDown)
        MSG_WM_LBUTTONUP(OnLButtonUp)
        MSG_WM_RBUTTONDOWN(OnRButtonDown)
        MSG_WM_RBUTTONUP(OnRButtonUp)
        MSG_WM_MOUSEMOVE(OnMouseMove)
        MSG_WM_CAPTURECHANGED(OnCaptureChanged)
        MSG_WM_KEYDOWN(OnKeyDown)
        MSG_WM_KILLFOCUS(OnKillFocus)
    END_MSG_MAP()

private:
    HWND  m_hOwner = NULL;
    int   m_minDist = 20;
    bool  m_tracking = false;
    bool  m_finishing = false;
    CString m_result;
    CGestureRecognizer m_rec;

    void Finish(bool accept)
    {
        if (m_finishing)
            return;   // DestroyWindow 会再次触发 KillFocus，防重入
        m_finishing = true;
        // 无论如何都恢复全局手势钩子（先于 DestroyWindow，保证不遗漏）
        CGestureHook::SuspendAll(false);
        m_result = accept ? m_rec.Seq() : CString();
        HWND owner = m_hOwner;
        m_hOwner = NULL;
        if (::IsWindow(owner))
            ::PostMessage(owner, WM_NULL, 0, 0);   // 惊醒 owner 队列（保险）
        DestroyWindow();
    }

public:
    // 局部模态循环：派发消息直到浮层销毁（Finish → DestroyWindow）。
    // 录制期间父窗口消息照常派发（浮层全屏接管输入，父窗口不响应点击）。
    // Plugin.cpp 的录制入口调用 —— 必须公开。
    void RunModal()
    {
        MSG msg;
        while (IsWindow() && ::GetMessage(&msg, NULL, 0, 0) > 0)
        {
            ::TranslateMessage(&msg);
            ::DispatchMessage(&msg);
        }
    }

    // 录制结果（RunModal 返回后有效；空 = 取消/未画出手势）
    const CString& Result() const { return m_result; }

    BOOL OnEraseBkgnd(CDCHandle /*dc*/) { return TRUE; }

    void OnPaint(CDCHandle /*dc*/)
    {
        CPaintDC dc(m_hWnd);
        CRect rc;
        GetClientRect(&rc);
        dc.FillSolidRect(&rc, RGB(0, 0, 0));

        const CTheme& t = Theme::Get();
        const std::vector<POINT>& pts = m_rec.Points();
        if (pts.size() > 1)
        {
            CPen pen;
            pen.CreatePen(PS_SOLID, Theme::S(3), RGB(255, 255, 255));
            HPEN hOld = dc.SelectPen(pen);
            int ox = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
            int oy = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
            dc.MoveTo(pts[0].x - ox, pts[0].y - oy);
            for (size_t i = 1; i < pts.size(); ++i)
                dc.LineTo(pts[i].x - ox, pts[i].y - oy);
            dc.SelectPen(hOld);
        }

        // 提示 + 当前序列
        CString tip = _T("按住左键拖动手势，松开完成；右键或 Esc 取消");
        if (!m_rec.Seq().IsEmpty())
            tip += _T("    当前：") + GestureToArrows(m_rec.Seq());
        dc.SetBkMode(TRANSPARENT);
        dc.SetTextColor(RGB(255, 255, 255));
        CFont font;
        font.CreateFont(-Theme::S(16), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                        CLEARTYPE_QUALITY, DEFAULT_PITCH, _T("Microsoft YaHei"));
        dc.SelectFont(font);
        CRect rcTip(rc);
        rcTip.top = rc.top + Theme::S(24);
        rcTip.bottom = rcTip.top + Theme::S(28);
        dc.DrawText(tip, -1, &rcTip, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        dc.SelectFont((HFONT)::GetStockObject(SYSTEM_FONT));
        (void)t;
    }

    void OnLButtonDown(UINT /*nFlags*/, CPoint pt)
    {
        m_tracking = true;
        SetCapture();
        CPoint sp = pt;
        ClientToScreen(&sp);
        m_rec.Reset();
        m_rec.Begin(sp);
        Invalidate();
    }

    void OnMouseMove(UINT /*nFlags*/, CPoint pt)
    {
        if (!m_tracking)
            return;
        CPoint sp = pt;
        ClientToScreen(&sp);
        bool changed = false;
        m_rec.AddPoint(sp, m_minDist, changed);
        Invalidate();
    }

    void OnLButtonUp(UINT /*nFlags*/, CPoint /*pt*/)
    {
        if (!m_tracking)
            return;
        m_tracking = false;
        ReleaseCapture();
        // 未画出任何方向段 = 误触/单击：取消而不是清空已有绑定
        Finish(!m_rec.Seq().IsEmpty());
    }

    // 右键 = 取消录制（录制态手势钩子已挂起，右键会正常到达浮层）
    void OnRButtonDown(UINT /*nFlags*/, CPoint /*pt*/)
    {
        // 吞掉按下，抬起时统一取消
    }

    void OnRButtonUp(UINT /*nFlags*/, CPoint /*pt*/)
    {
        if (m_tracking)
        {
            m_tracking = false;
            ReleaseCapture();
        }
        Finish(false);
    }

    // SetCapture 被系统抢占（如弹窗/其他程序抢鼠标）：立即收尾，避免假死
    void OnCaptureChanged(HWND /*hWndNew*/)
    {
        if (m_tracking && !m_finishing)
        {
            m_tracking = false;
            Finish(!m_rec.Seq().IsEmpty());
        }
    }

    void OnKeyDown(UINT nChar, UINT /*nRepCnt*/, UINT /*nFlags*/)
    {
        if (nChar == VK_ESCAPE)
        {
            // 先清 m_tracking 再 ReleaseCapture：WM_CAPTURECHANGED 会同步送达，
            // 若保留 tracking=true 会被 OnCaptureChanged 按已有序列接受（而非取消）
            m_tracking = false;
            ReleaseCapture();
            Finish(false);
        }
    }

    void OnKillFocus(CWindow /*wndFocus*/)
    {
        if (m_tracking)
            ReleaseCapture();
        m_tracking = false;
        Finish(false);   // 失去焦点视为放弃
    }
};

}   // namespace GestureUI
