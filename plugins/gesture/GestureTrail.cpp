// GestureTrail.cpp - 鼠标手势轨迹 overlay 实现
#include "stdafx.h"
#include "GestureTrail.h"
#include "MouseGesture.h"
#include "Theme.h"

// 提示块几何（Theme::S 在使用点应用）。
// ContentBox 计算的脏矩形必须与 Redraw 的实际绘制坐标完全一致 —— 两处
// 硬编码各自漂移是残影 bug 的经典来源，故统一为这组常量。
namespace
{
    constexpr int kHintPadX   = 14;   // 提示块水平内边距
    constexpr int kHintPadY   = 10;   // 提示块垂直内边距
    constexpr int kHintGapY   = 6;    // 两行文字间距
    constexpr int kSeqRowH    = 22;   // 方向箭头行高（16px 字体）
    constexpr int kHintRowH   = 18;   // 命令名行高（13px 字体）
    constexpr int kHintRadius = 8;    // 提示块圆角半径
    constexpr int kHintRatioY = 74;   // 提示块中心线的显示器高度百分比（屏幕中下方、略偏上）
    constexpr int kHintMargin = 8;    // 提示块距显示器边缘的最小留白

    // 字体对象缓存：GDI+ FontFamily/Font 构造（内部字体枚举/匹配）每帧执行
    // 一次要 5~20ms，是全屏重绘卡顿的大头，故缓存而非每帧重建。
    // 但字号由 Theme::S() 缩放，跨屏/改系统缩放后 Theme::Scale() 会变——若缓存
    // 不跟随，字体仍是旧 DPI 尺寸而 HintBlockRect 的 pad/行高用新 DPI，导致裁字。
    // 因此记录创建时的 scale，检测到变化时重建字体（FontFamily 可复用，无需重建）。
    struct GestureFonts
    {
        Gdiplus::FontFamily* family = NULL;
        Gdiplus::Font*       seq    = NULL;   // 方向箭头（16px）
        Gdiplus::Font*       hint   = NULL;   // 命令名提示（13px）
        float                scale  = -1.0f; // 创建字体时的缩放系数（哨兵：未初始化）
    };

    GestureFonts& GetFonts()
    {
        static GestureFonts s_f;
        const float curScale = Theme::Scale();
        if (s_f.seq == NULL)
        {
            s_f.family = new Gdiplus::FontFamily(L"Microsoft YaHei");
        }
        // DPI 变化或首次使用时，按当前缩放重建两个字号
        if (s_f.seq == NULL || s_f.hint == NULL || s_f.scale != curScale)
        {
            delete s_f.seq;   // 删旧字体（GDI+ 对象），保留 family
            delete s_f.hint;
            s_f.seq    = new Gdiplus::Font(s_f.family, (Gdiplus::REAL)Theme::S(16),
                                           Gdiplus::FontStyleRegular,
                                           Gdiplus::UnitPixel);
            s_f.hint   = new Gdiplus::Font(s_f.family, (Gdiplus::REAL)Theme::S(13),
                                           Gdiplus::FontStyleRegular,
                                           Gdiplus::UnitPixel);
            s_f.scale  = curScale;
        }
        return s_f;
    }

    // 测量专用 Graphics：附着在一张 1x1 位图上，与窗口位图无关，可长期持有
    //（MeasureString 只做排版计算，不依赖表面尺寸）。
    Gdiplus::Graphics* MeasureGraphics()
    {
        static Gdiplus::Bitmap*   s_surf = NULL;
        static Gdiplus::Graphics* s_g    = NULL;
        if (s_g == NULL)
        {
            s_surf = new Gdiplus::Bitmap(1, 1, PixelFormat32bppARGB);
            s_g    = new Gdiplus::Graphics(s_surf);
        }
        return s_g;
    }

    // 圆角矩形路径（GDI+ 无内置 AddRoundRect）
    void AddRoundRectPath(Gdiplus::GraphicsPath& path, const Gdiplus::RectF& rc,
                          Gdiplus::REAL radius)
    {
        if (radius <= 0.0f)
        {
            path.AddRectangle(rc);
            return;
        }
        const Gdiplus::REAL d = radius * 2.0f;
        path.StartFigure();
        path.AddArc(rc.X,              rc.Y,               d, d, 180.0f, 90.0f);
        path.AddArc(rc.GetRight() - d, rc.Y,               d, d, 270.0f, 90.0f);
        path.AddArc(rc.GetRight() - d, rc.GetBottom() - d, d, d,   0.0f, 90.0f);
        path.AddArc(rc.X,              rc.GetBottom() - d, d, d,  90.0f, 90.0f);
        path.CloseFigure();
    }
}

CGestureTrail::CGestureTrail() {}

CGestureTrail::~CGestureTrail() { DestroyTrail(); }

bool CGestureTrail::CreateTrail()
{
    if (IsWindow())
        return true;

    CRect rc(::GetSystemMetrics(SM_XVIRTUALSCREEN),
             ::GetSystemMetrics(SM_YVIRTUALSCREEN),
             ::GetSystemMetrics(SM_XVIRTUALSCREEN) + ::GetSystemMetrics(SM_CXVIRTUALSCREEN),
             ::GetSystemMetrics(SM_YVIRTUALSCREEN) + ::GetSystemMetrics(SM_CYVIRTUALSCREEN));
    if (Create(NULL, rc, NULL, WS_POPUP,
               WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST |
               WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE) == NULL)
        return false;
    return EnsureBitmap();
}

void CGestureTrail::DestroyTrail()
{
    KillTimer(kTimerRepaint);
    KillTimer(kTimerFade);
    m_repaintPending = false;
    if (m_memDC.m_hDC && m_oldBmp)
        m_memDC.SelectBitmap(m_oldBmp);
    m_oldBmp = NULL;
    if (m_bmp.m_hBitmap)
        m_bmp.DeleteObject();
    if (m_memDC.m_hDC)
        m_memDC.DeleteDC();
    m_bits = NULL;
    if (IsWindow())
        DestroyWindow();
}

void CGestureTrail::SetStyle(COLORREF color, int width)
{
    m_color = color;
    m_width = width;
}

bool CGestureTrail::EnsureBitmap()
{
    if (!IsWindow())
        return false;

    const int vw = ::GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int vh = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (vw <= 0 || vh <= 0)
        return false;

    // 分辨率 / 多屏布局变化后旧位图尺寸失效：整体重建（否则轨迹画到错误位置或被截断）
    if (m_memDC.m_hDC != NULL && m_bmp.m_hBitmap != NULL && m_w == vw && m_h == vh)
        return true;
    if (m_memDC.m_hDC != NULL)
    {
        if (m_oldBmp)
            m_memDC.SelectBitmap(m_oldBmp);
        m_oldBmp = NULL;
        if (m_bmp.m_hBitmap)
            m_bmp.DeleteObject();
        m_memDC.DeleteDC();
        m_bits = NULL;
        m_w = m_h = 0;
        m_prevBox.SetRectEmpty();
    }

    m_w = vw;
    m_h = vh;
    MoveWindow(::GetSystemMetrics(SM_XVIRTUALSCREEN),
               ::GetSystemMetrics(SM_YVIRTUALSCREEN), m_w, m_h);

    HDC hdcScreen = ::GetDC(NULL);
    if (hdcScreen == NULL)
        return false;
    m_memDC.CreateCompatibleDC(hdcScreen);
    ::ReleaseDC(NULL, hdcScreen);
    if (m_memDC.m_hDC == NULL)
        return false;

    BITMAPINFO bi = { 0 };
    bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth       = m_w;
    bi.bmiHeader.biHeight      = -m_h;   // 自上而下，GDI+ 直接可画
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    HBITMAP hb = ::CreateDIBSection(m_memDC.m_hDC, &bi, DIB_RGB_COLORS,
                                    &m_bits, NULL, 0);
    if (hb == NULL)
        return false;
    m_bmp.Attach(hb);
    m_oldBmp = m_memDC.SelectBitmap(m_bmp);
    return true;
}

void CGestureTrail::Begin()
{
    if (!CreateTrail())
        return;
    m_miss = false;
    m_pts.clear();
    m_seq.Empty();
    m_hint.Empty();
    m_prevBox.SetRectEmpty();   // 新一轮：无需清除上一轮的残留（窗口会先隐藏）
    Hide();
}

void CGestureTrail::Update(const std::vector<POINT>& pts, const CString& seq,
                           const CString& hint)
{
    if (!IsWindow())
        return;
    // 抽稀拷贝：原始采样点可达数千个，折线画点数与拷贝量都按上限截断
    //（首尾保留，等距取样）。视觉上与全量折线几乎无差别，重绘成本大幅下降。
    const size_t kMaxPts = 400;
    if (pts.size() > kMaxPts)
    {
        size_t stride = pts.size() / (kMaxPts - 1);
        if (stride < 1)
            stride = 1;
        m_pts.clear();
        m_pts.reserve(kMaxPts);
        for (size_t i = 0; i < pts.size(); i += stride)
            m_pts.push_back(pts[i]);
        // clamp：等距取样可能多出 1 个点，末点必须保留（否则轨迹终点落后于光标）
        if (m_pts.size() >= kMaxPts)
            m_pts.resize(kMaxPts - 1);
        if (m_pts.back().x != pts.back().x || m_pts.back().y != pts.back().y)
            m_pts.push_back(pts.back());
    }
    else
    {
        m_pts = pts;
    }
    m_seq  = seq;
    m_hint = hint;
    m_miss = false;
    if (!IsWindowVisible())
    {
        // 先重绘再显示：窗口此刻的尺寸/位置还是上一帧的脏矩形，
        // 直接 ShowWindow 会先闪一帧旧尺寸的残留内容。
        // 判据必须是 Redraw 的返回值 —— UpdateLayeredWindow 不会显示窗口，
        // 此时 IsWindowVisible 恒为 false，用它判断会把首帧的 ShowWindow
        // 永远跳掉（表现为轨迹完全不显示但手势照常触发）。
        if (!Redraw())
            return;   // 无内容 / 资源未就绪：窗口保持隐藏
        ShowWindow(SW_SHOWNA);   // SW_SHOWNA：不激活，避免抢焦点
        SetWindowPos(HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    // 节流：16ms 内多次采样只实际重绘一次。
    // 注意不能每次采样都 SetTimer —— SetTimer 会重置到期时间，高频采样下
    // 定时器永远到不了期（饿死），轨迹卡住不刷新。只在无挂起重绘时设置一次。
    if (!m_repaintPending)
    {
        m_repaintPending = true;
        SetTimer(kTimerRepaint, 16, NULL);
    }
}

void CGestureTrail::End(bool matched)
{
    if (!IsWindow())
        return;
    KillTimer(kTimerRepaint);
    m_repaintPending = false;
    m_miss = !matched;
    if (matched)
        Hide();                            // 命中即隐藏（此前先 Redraw 再 Hide，白画一帧）
    else
    {
        Redraw();                          // 未命中：红色定格一帧提示
        SetTimer(kTimerFade, 260, NULL);   // 短暂提示后隐藏
    }
}

void CGestureTrail::Hide()
{
    if (!IsWindow())
        return;
    KillTimer(kTimerRepaint);
    m_repaintPending = false;
    ShowWindow(SW_HIDE);
    m_prevBox.SetRectEmpty();   // 下次显示是全新一帧，无需清除本轮内容
}

void CGestureTrail::OnTimer(UINT_PTR nIDEvent)
{
    if (nIDEvent == kTimerRepaint)
    {
        KillTimer(kTimerRepaint);
        if (m_repaintPending)
        {
            m_repaintPending = false;
            Redraw();
        }
        return;
    }
    if (nIDEvent == kTimerFade)
    {
        KillTimer(kTimerFade);
        Hide();
        return;
    }
    SetMsgHandled(FALSE);
}

// 本帧内容的包围盒（位图坐标）= 轨迹折线包围盒 ∪ 固定提示块矩形。
// 折线外扩留出抗锯齿与圆头线帽的溢出余量，否则拖出轨迹后边缘会留下残影。
CRect CGestureTrail::ContentBox() const
{
    CRect box;
    box.SetRectEmpty();
    const int ox = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int oy = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
    bool first = true;
    for (size_t i = 0; i < m_pts.size(); ++i)
    {
        // 不能直接与空矩形 UnionRect：空矩形实为 (0,0,0,0)，会把原点卷进来，
        // 导致屏幕右下角的手势也产生覆盖整屏的脏矩形。
        const int x = m_pts[i].x - ox;
        const int y = m_pts[i].y - oy;
        if (first)
        {
            box.SetRect(x, y, x, y);
            first = false;
        }
        else
        {
            if (x < box.left)   box.left   = x;
            if (x > box.right)  box.right  = x;
            if (y < box.top)    box.top    = y;
            if (y > box.bottom) box.bottom = y;
        }
    }
    // 注意：单点时 box 宽高为 0（IsRectEmpty 为真），仍要外扩，故用 m_pts 判空
    if (!m_pts.empty())
    {
        const int pad = Theme::S(m_width) + Theme::S(4);
        box.InflateRect(pad, pad);
    }
    // 固定提示块（屏幕中下方居中）与轨迹包围盒可能相距很远，必须一并并入
    // 脏矩形，否则推送区域不覆盖提示块 → 提示不显示或整片残留。
    // 注意：block 为空时不能 UnionRect（空矩形实为 (0,0,0,0)，会把原点卷进来）。
    const CRect block = HintBlockRect();
    if (!block.IsRectEmpty())
    {
        if (box.IsRectEmpty())
            box = block;
        else
            box.UnionRect(box, block);
    }
    return box;
}

// 固定提示块矩形（位图坐标）。锚定手势所在显示器：水平居中，垂直中心位于
// 显示器高度 kHintRatioY% 处（"屏幕中下方、略偏上"），并 clamp 进显示器。
CRect CGestureTrail::HintBlockRect() const
{
    if (!IsWindow() || (m_seq.IsEmpty() && m_hint.IsEmpty()))
        return CRect(0, 0, 0, 0);

    // 锚点：轨迹末点优先；无轨迹点时退化为当前光标
    POINT anchor;
    if (!m_pts.empty())
        anchor = m_pts.back();
    else if (!::GetCursorPos(&anchor))
        return CRect(0, 0, 0, 0);

    HMONITOR hMon = ::MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(MONITORINFO) };
    if (hMon == NULL || !::GetMonitorInfo(hMon, &mi))
        return CRect(0, 0, 0, 0);
    const RECT mr = mi.rcMonitor;   // 屏幕坐标

    const GestureFonts& f = GetFonts();
    const int padX = Theme::S(kHintPadX);
    const int padY = Theme::S(kHintPadY);
    const int gapY = Theme::S(kHintGapY);
    const int seqH = Theme::S(kSeqRowH);
    const int hintH = Theme::S(kHintRowH);

    const int wSeq  = m_seq.IsEmpty()  ? 0 : MeasureTextPx(m_seq, f.seq);
    const int wHint = m_hint.IsEmpty() ? 0 : MeasureTextPx(m_hint, f.hint);
    int bw = (wSeq > wHint ? wSeq : wHint) + padX * 2;

    int rowsH = 0;
    if (!m_seq.IsEmpty())
        rowsH += seqH;
    if (!m_hint.IsEmpty())
        rowsH += hintH;
    if (!m_seq.IsEmpty() && !m_hint.IsEmpty())
        rowsH += gapY;
    int bh = rowsH + padY * 2;

    const int monW = mr.right - mr.left;
    const int monH = mr.bottom - mr.top;
    const int margin = Theme::S(kHintMargin);
    // 极端窄/矮的显示器兜底（多屏串接时可能出现）
    if (bw > monW - margin * 2)
        bw = monW - margin * 2;
    if (bh > monH - margin * 2)
        bh = monH - margin * 2;
    if (bw <= 0 || bh <= 0)
        return CRect(0, 0, 0, 0);

    int x = mr.left + (monW - bw) / 2;
    int y = mr.top + monH * kHintRatioY / 100 - bh / 2;
    if (x < mr.left)        x = mr.left;
    if (y < mr.top)         y = mr.top;
    if (x + bw > mr.right)  x = mr.right - bw;
    if (y + bh > mr.bottom) y = mr.bottom - bh;

    const int ox = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int oy = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
    return CRect(x - ox, y - oy, x - ox + bw, y - oy + bh);
}

int CGestureTrail::MeasureTextPx(const CString& s, Gdiplus::Font* font) const
{
    if (s.IsEmpty() || font == NULL)
        return 0;
    Gdiplus::Graphics* g = MeasureGraphics();
    if (g == NULL)
        return 0;
    Gdiplus::RectF rf(0.0f, 0.0f, 0.0f, 0.0f);
    g->MeasureString((LPCTSTR)s, -1, font, Gdiplus::PointF(0.0f, 0.0f), &rf);
    return (int)(rf.Width + 1.5f);   // +2：缓解 GDI+ 末字符贴边裁切
}

bool CGestureTrail::Redraw()
{
    if (!IsWindow() || !EnsureBitmap() || m_bits == NULL)
        return false;

    const int ox = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int oy = ::GetSystemMetrics(SM_YVIRTUALSCREEN);

    // ---- 脏矩形：本帧内容 ∪ 上一帧内容 ----
    // 4K 单屏整屏位图 33MB，逐帧全量 memset + 全屏 UpdateLayeredWindow 约
    // 2GB/s 内存带宽，是轨迹卡顿的主因。手势内容通常只占屏幕一小块，
    // 只处理两帧并集即可；GDI+ 仍按位图坐标绘制，不会画到 box 之外。
    CRect box = ContentBox();
    if (!m_prevBox.IsRectEmpty())
    {
        // 注意：不能无条件 UnionRect —— 空矩形实为 (0,0,0,0)，会把屏幕原点
        // 卷进脏矩形（表现为突然重绘/移动一大块到左上角）
        if (box.IsRectEmpty())
            box = m_prevBox;
        else
            box.UnionRect(box, m_prevBox);
    }
    CRect bounds(0, 0, m_w, m_h);
    box.IntersectRect(box, bounds);
    if (box.IsRectEmpty())
    {
        m_prevBox.SetRectEmpty();
        Hide();
        return false;
    }

    // 只清零脏矩形内的扫描线（逐行 memset，步长为一整行字节数）
    BYTE* base = static_cast<BYTE*>(m_bits);
    const size_t strideB = static_cast<size_t>(m_w) * 4;
    const size_t rowBytes = static_cast<size_t>(box.Width()) * 4;
    for (int y = box.top; y < box.bottom; ++y)
        memset(base + static_cast<size_t>(y) * strideB +
                      static_cast<size_t>(box.left) * 4, 0, rowBytes);

    const COLORREF c = m_miss ? RGB(220, 60, 60) : m_color;
    const BYTE a = m_miss ? (BYTE)220 : (BYTE)235;

    Gdiplus::Graphics g(m_memDC.m_hDC);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);

    if (m_pts.size() > 1)
    {
        Gdiplus::Pen pen(Gdiplus::Color(a, GetRValue(c), GetGValue(c), GetBValue(c)),
                         (Gdiplus::REAL)Theme::S(m_width));
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        pen.SetLineJoin(Gdiplus::LineJoinRound);
        std::vector<Gdiplus::PointF> p;
        p.reserve(m_pts.size());
        for (size_t i = 0; i < m_pts.size(); ++i)
            p.push_back(Gdiplus::PointF((Gdiplus::REAL)(m_pts[i].x - ox),
                                        (Gdiplus::REAL)(m_pts[i].y - oy)));
        g.DrawLines(&pen, p.data(), (INT)p.size());
    }

    // 提示块：固定锚定在显示器中下方（不再跟随光标），带半透明圆角底板，
    // 保证任何壁纸下文字都清晰可读。
    if (!m_seq.IsEmpty() || !m_hint.IsEmpty())
    {
        const CRect block = HintBlockRect();
        if (!block.IsRectEmpty())
        {
            const GestureFonts& f = GetFonts();
            const int padX = Theme::S(kHintPadX);
            const int padY = Theme::S(kHintPadY);
            const int gapY = Theme::S(kHintGapY);
            const int seqH = Theme::S(kSeqRowH);
            const int hintH = Theme::S(kHintRowH);

            // 底板：深色半透明 + 细描边（不随壁纸，深/浅背景下都清晰）
            const Gdiplus::RectF rcf((Gdiplus::REAL)block.left,
                                     (Gdiplus::REAL)block.top,
                                     (Gdiplus::REAL)block.Width(),
                                     (Gdiplus::REAL)block.Height());
            Gdiplus::GraphicsPath path;
            AddRoundRectPath(path, rcf, (Gdiplus::REAL)Theme::S(kHintRadius));
            Gdiplus::SolidBrush bg(Gdiplus::Color(205, 22, 25, 30));
            g.FillPath(&bg, &path);
            Gdiplus::Pen edge(Gdiplus::Color(70, 255, 255, 255), 1.0f);
            g.DrawPath(&edge, &path);

            Gdiplus::StringFormat fmt;
            fmt.SetAlignment(Gdiplus::StringAlignmentCenter);
            fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);

            const int innerL = block.left + padX;
            const int innerR = block.right - padX;
            int innerTop = block.top + padY;
            if (!m_seq.IsEmpty())
            {
                // 方向箭头：沿用轨迹强调色（未匹配时同为红色）
                Gdiplus::SolidBrush br(Gdiplus::Color(255, GetRValue(c),
                                                      GetGValue(c), GetBValue(c)));
                Gdiplus::RectF rf((Gdiplus::REAL)innerL, (Gdiplus::REAL)innerTop,
                                  (Gdiplus::REAL)(innerR - innerL),
                                  (Gdiplus::REAL)seqH);
                g.DrawString((LPCTSTR)m_seq, -1, f.seq, rf, &fmt, &br);
                innerTop += seqH + gapY;
            }
            if (!m_hint.IsEmpty())
            {
                // 命令名：近白色，在深色底板上对比度最好
                Gdiplus::SolidBrush brh(m_miss
                                        ? Gdiplus::Color(255, 235, 150, 150)
                                        : Gdiplus::Color(235, 228, 233, 240));
                Gdiplus::RectF rf((Gdiplus::REAL)innerL, (Gdiplus::REAL)innerTop,
                                  (Gdiplus::REAL)(innerR - innerL),
                                  (Gdiplus::REAL)hintH);
                g.DrawString((LPCTSTR)m_hint, -1, f.hint, rf, &fmt, &brh);
            }
        }
    }

    BLENDFUNCTION bf = { 0 };
    bf.BlendOp             = AC_SRC_OVER;
    bf.BlendFlags          = 0;
    bf.SourceConstantAlpha = 255;
    bf.AlphaFormat         = AC_SRC_ALPHA;

    // 局部推送：窗口左上角移到 box 原点对应的屏幕位置，尺寸收缩为 box，
    // 源点取 box.left/top —— 屏幕上的内容位置不变，但只上传 box 大小的像素。
    CPoint ptSrc(box.left, box.top);
    CSize  size(box.Width(), box.Height());
    CPoint ptWin(ox + box.left, oy + box.top);
    ::UpdateLayeredWindow(m_hWnd, NULL, &ptWin, &size, m_memDC.m_hDC,
                          &ptSrc, 0, &bf, ULW_ALPHA);

    m_prevBox = box;   // 下一帧需连同本帧区域一起清除
    return true;
}
