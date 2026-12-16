// GestureTrail.h - 鼠标手势轨迹 overlay（分层透明窗口）
//
// 覆盖整个虚拟屏幕的 WS_EX_LAYERED 窗口，用 GDI+ 在 32bpp DIB 上画抗锯齿折线，
// 再 UpdateLayeredWindow 推送。WS_EX_TRANSPARENT 保证鼠标事件完全穿透。
//
// 重绘由 16ms 定时器驱动（节流），避免鼠标高频移动时每点都推送整屏位图。
#pragma once

#include "stdafx.h"

#include <vector>

class CGestureTrail : public CWindowImpl<CGestureTrail>
{
public:
    DECLARE_WND_CLASS(_T("ALMRun_GestureTrail"))

    enum
    {
        kTimerRepaint = 1,   // 节流重绘
        kTimerFade    = 2,   // 未匹配：闪红后隐藏
    };

    CGestureTrail();
    ~CGestureTrail();

    // 惰性创建（仅在需要显示轨迹时调用；ShowTrail 关闭时完全不创建）
    bool CreateTrail();
    void DestroyTrail();

    void SetStyle(COLORREF color, int width);
    void Begin();
    // pts：屏幕坐标序列；seq：当前识别出的方向序列（显示在固定提示块内）；
    // hint：当前匹配到的命令名（空 = 未匹配，不显示）
    void Update(const std::vector<POINT>& pts, const CString& seq,
                const CString& hint);
    // matched=false：轨迹变红并在短暂延迟后隐藏
    void End(bool matched);
    void Hide();

    BEGIN_MSG_MAP(CGestureTrail)
        MSG_WM_TIMER(OnTimer)
    END_MSG_MAP()

private:
    void OnTimer(UINT_PTR nIDEvent);
    // 返回 true = 已把本帧内容推送出去（ULW 成功且非空）；
    // 返回 false = 无内容 / 资源未就绪（调用方据此决定是否显示窗口）。
    // 千万不能用「窗口是否可见」来判断 —— 未显示过的窗口 IsWindowVisible
    // 恒为 false，会导致首帧绘制后永远走不到 ShowWindow（轨迹消失 bug）。
    bool Redraw();
    bool EnsureBitmap();
    // 本帧待绘制内容的包围盒（位图坐标）。用于把「清屏 + 推送」限制在脏矩形内：
    // 全屏 memset + 全屏 UpdateLayeredWindow 在 4K 下是 33MB/帧，是主要卡顿源。
    // 内容 = 轨迹折线包围盒 ∪ 固定提示块矩形。
    CRect ContentBox() const;
    // 固定提示块（半透明圆角底板 + 两行文字）矩形，位图坐标。
    // 锚定手势所在显示器：水平居中、垂直位于显示器高度 kHintRatioY% 处。
    // 无提示内容（seq/hint 均空）时返回空矩形。
    CRect HintBlockRect() const;
    // 文字像素宽度（供提示块布局，Gdiplus::MeasureString 实测，非按字数估算）
    int   MeasureTextPx(const CString& s, Gdiplus::Font* font) const;

    COLORREF m_color = RGB(0, 120, 215);
    int      m_width = 3;
    bool     m_miss  = false;          // 未匹配：红色
    std::vector<POINT> m_pts;
    CString  m_seq;
    CString  m_hint;                   // 当前匹配的命令名（拖动中实时提示）

    CDC      m_memDC;
    CBitmap  m_bmp;
    HBITMAP  m_oldBmp = NULL;
    void*    m_bits   = NULL;
    int      m_w = 0, m_h = 0;
    bool     m_repaintPending = false;   // 已设 16ms 重绘定时器（防 SetTimer 反复重置饿死）
    CRect    m_prevBox;                  // 上一帧绘制区域（位图坐标）：本次需一并清除
};
