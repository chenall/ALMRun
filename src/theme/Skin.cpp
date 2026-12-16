// Skin.cpp - 皮肤实现（Executor Scale 皮肤）
// 参考 https://executor.dk/scale-skin-guide：
//   .skn 为 Windows INI 格式，字段集中在 [skinvalues] 段，颜色为 #RRGGBB。
//   本实现将 Executor 字段映射覆盖到主题变量，缺省字段保留内置主题值。
#include "stdafx.h"
#include "Skin.h"
#include "IniUtil.h"

namespace Skin
{
    // 取 .skn 所在目录（含尾部反斜杠；无目录返回空）
    static CString SkinDirOf(const CString& sknPath)
    {
        int pos = sknPath.ReverseFind(_T('\\'));
        if (pos < 0)
            return CString();
        return sknPath.Left(pos + 1);
    }

    // 素材名必须是纯文件名：拒绝路径分隔符与盘符，防止 .skn 内字段越界读删文件。
    // 允许普通文件名（含空格、点），但拒绝 "."、".." 及任何 \ / : 分隔符。
    static bool IsSafeAssetName(const CString& name)
    {
        if (name.IsEmpty())
            return false;
        if (name == _T(".") || name == _T(".."))
            return false;
        if (name.Find(_T('\\')) >= 0 || name.Find(_T('/')) >= 0 ||
            name.Find(_T(':')) >= 0)
            return false;
        return true;
    }

    // 加载皮肤图标：优先 LoadImage（ico/bmp），png/jpg 用 GDI+ 转 HICON
    static HICON LoadSkinIcon(const CString& fullPath)
    {
        HICON hIcon = (HICON)::LoadImage(NULL, fullPath, IMAGE_ICON, 32, 32,
                                         LR_LOADFROMFILE | LR_DEFAULTSIZE);
        if (hIcon)
            return hIcon;
        Gdiplus::Bitmap bmp(fullPath);
        if (bmp.GetLastStatus() != Gdiplus::Ok)
            return NULL;
        HICON h = NULL;
        bmp.GetHICON(&h);
        return h;
    }

    bool ParseColor(const CString& text, COLORREF& color)
    {
        CString s = text;
        s.Trim();
        if (s.IsEmpty())
            return false;

        // "#RRGGBB"（Executor 标准写法）
        if (s[0] == _T('#'))
            s = s.Mid(1);

        // "R,G,B"
        if (s.Find(_T(',')) >= 0)
        {
            int r = 0, g = 0, b = 0;
            if (::_stscanf_s(s, _T("%d,%d,%d"), &r, &g, &b) == 3)
            {
                color = RGB(r, g, b);
                return true;
            }
            return false;
        }

        // 0xRRGGBB
        if (s.Left(2).CompareNoCase(_T("0x")) == 0)
        {
            s = s.Mid(2);
            unsigned v = 0;
            if (::_stscanf_s(s, _T("%x"), &v) == 1)
            {
                color = RGB((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
                return true;
            }
            return false;
        }

        // RRGGBB
        if (s.GetLength() == 6)
        {
            unsigned v = 0;
            if (::_stscanf_s(s, _T("%x"), &v) == 1)
            {
                color = RGB((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
                return true;
            }
        }
        return false;
    }

    bool Load(const CString& sknPath)
    {
        if (::GetFileAttributes(sknPath) == INVALID_FILE_ATTRIBUTES)
            return false;

        CTheme& t = Theme::Get();

        // 先恢复内置主题基线，再让 .skn 逐字段覆盖：字段解析是"读到非空值才
        // 覆盖"，若不先复位，换皮肤（A→B）时 A 配置过、B 未配置的字段会残留 A
        // 的值（表现为配色混杂/改了没效果）。t.Load() 内部会先 ClearSkinAssets()
        // 释放平铺图并复位字体/边框/行高，再按 t.dark 加载深浅色（深浅偏好不随皮肤变）。
        t.Load(t.dark);

        // Executor Scale 皮肤字段 → 主题颜色映射
        struct SkinMap
        {
            const wchar_t* key;         // [skinvalues] 段字段名
            COLORREF CTheme::* target;  // 对应主题变量
        };
        const SkinMap map[] = {
            // 影响位置：textbackcolor → 输入框+结果列表整体背景；textcolor → 输入框文字（也派生
            // 强调色/徽标色）；titletextcolor → 标题/描述强调字；inputwindowcolor → 输入框描边；
            // windowcolor → 列表外框(独立字段 borderList)；listfocusbgcolor → 选中行背景；
            // listtitlecolor → 列表项描述文字；listtextcolor → 列表普通名称；
            // listfocustextcolor → 选中行文字；failcolor → 失败
            // 提示。其余 CTheme 字段（bgPanel/bgHover/topGlow/accent/accentShadow/accentGlow/
            // groupLabel/groupSep/keyBadgeBg/keyBadgeText）由下方派生逻辑自动计算，
            // 不直接读 .skn。
            { L"textbackcolor",     &CTheme::bg },           // 主背景（输入框+列表）
            { L"textcolor",         &CTheme::text },         // 输入框文字色
            { L"titletextcolor",    &CTheme::accentText },   // 标题/描述强调色
            { L"inputwindowcolor",  &CTheme::border },       // 输入框边框（未配置则继承 windowcolor）
            { L"windowcolor",       &CTheme::borderList },   // 列表外框（官方语义：包围列表的边框）
            { L"listfocusbgcolor",  &CTheme::bgSelected },   // 选中项背景
            { L"listtitlecolor",    &CTheme::descText },     // 列表项描述文字
            { L"listtextcolor",     &CTheme::textDim },      // 列表普通文字
            { L"listfocustextcolor",&CTheme::textSelected }, // 选中项文字（与输入框分离）
            { L"failcolor",         &CTheme::textFaint },    // 失败文字
        };

        CString inWinCol   = IniReadString(_T("skinvalues"), _T("inputwindowcolor"), _T(""), sknPath);
        CString listWinCol = IniReadString(_T("skinvalues"), _T("windowcolor"), _T(""), sknPath);
        for (size_t i = 0; i < _countof(map); ++i)
        {
            CString sv = IniReadString(_T("skinvalues"), map[i].key, _T(""),
                                       sknPath);
            COLORREF color = 0;
            if (!sv.IsEmpty() && ParseColor(sv, color))
                t.*(map[i].target) = color;
        }

        // 官方继承规则：inputwindowcolor 未定义时，输入框边框继承 windowcolor
        if (inWinCol.IsEmpty() && !listWinCol.IsEmpty())
        {
            COLORREF c = 0;
            if (ParseColor(listWinCol, c))
                t.border = c;
        }

        // ---- bordersizewindow / bordertweaks ----
        // bordersizewindow: 输入框与列表边框像素宽（unscaled，官方默认 2）。
        //   .skn 未配置宽度但配置了任一边框颜色 → 取官方默认 2（此时才绘制列表外框）；
        //   两者都未配置 → 保持 0，沿用 ALMRun 自绘现状（输入框 1px/聚焦 2px，列表无框）。
        // bordertweaks: 1(默认)=输入框边框保留圆角微调; 0=直角单色矩形
        t.borderTweaks = ::IniReadInt(_T("skinvalues"), _T("bordertweaks"), 1, sknPath) != 0;
        // 官方 bordersizelist 与 bordersizewindow 描述完全相同（文档重复条目），
        // 部分皮肤只写 bordersizelist，故两者互为备选（bordersizewindow 优先）。
        int bw = ::IniReadInt(_T("skinvalues"), _T("bordersizewindow"), 0, sknPath);
        if (bw <= 0)
            bw = ::IniReadInt(_T("skinvalues"), _T("bordersizelist"), 0, sknPath);
        if (bw > 0)
            t.borderSizeWindow = Theme::S(bw);
        else if (!inWinCol.IsEmpty() || !listWinCol.IsEmpty() || !t.borderTweaks)
            t.borderSizeWindow = Theme::S(2);   // 官方默认 2：配了边框色或关掉圆角微调即启用

        // 派生缺失颜色（executor 皮肤仅提供 11 个颜色字段，无法一一对应
        // CTheme 的 18 个字段；以下从已映射色派生，保证整体协调）。
        auto lighten = [](COLORREF c, float k) -> COLORREF {
            int r = (int)(GetRValue(c) + (255 - GetRValue(c)) * k);
            int g = (int)(GetGValue(c) + (255 - GetGValue(c)) * k);
            int b = (int)(GetBValue(c) + (255 - GetBValue(c)) * k);
            return RGB(r, g, b);
        };
        auto darken = [](COLORREF c, float k) -> COLORREF {
            int r = (int)(GetRValue(c) * (1.0f - k));
            int g = (int)(GetGValue(c) * (1.0f - k));
            int b = (int)(GetBValue(c) * (1.0f - k));
            return RGB(r, g, b);
        };
        t.bgPanel      = lighten(t.bg, 0.08f);   // 输入框/状态栏面板 = 主背景提亮
        t.bgHover      = lighten(t.bgSelected, 0.10f);  // 悬停 = 选中色提亮
        t.topGlow      = lighten(t.bg, 0.05f);   // 顶部微光
        // Executor 风格：所有"强调"统一 = 输入文字色（与输入框文字呼应），
        // 徽章字用背景色作强对比；listfocustextcolor 独立写入 textSelected
        // （选中项文字），不参与强调/徽章派生（避免紫色污染整套配色）。
        t.accent       = t.text;                 // 强调色 = 输入色
        t.accentShadow = darken(t.text, 0.25f);  // 强调弱化（与底色协调的深色变体）
        t.accentGlow   = darken(t.text, 0.35f);  // 选中强调条
        t.groupSep     = t.border;               // 分隔线 = 描边
        t.keyBadgeBg   = t.text;                 // 快捷键徽标背景 = 输入色（统一强调）
        t.keyBadgeText = t.bg;                   // 徽标文字 = 背景色（强对比，黑/深棕）
        t.groupLabel   = t.textFaint;            // 描述行次级文字（与主标题形成层级）
        // everythingText 保留内置（Everything 高亮绿，与皮肤无关）

        // 行高（基础像素，按当前 DPI 缩放后生效）
        int rowH = ::IniReadInt(_T("skinvalues"), _T("listrowheight"), 0,
                                sknPath);
        if (rowH > 0)
            t.itemHeight = (int)(rowH * t.dpiScale + 0.5f);

        // ---- 皮肤几何：minimumwidth / listitems（官方均为 unscaled 像素值）----
        // minimumwidth：官方默认 0=禁用；文档明确 <250 不生效，故低于 250 忽略。
        int minW = ::IniReadInt(_T("skinvalues"), _T("minimumwidth"), 0, sknPath);
        t.skinMinWidth = (minW >= 250) ? minW : 0;
        // listitems：可见列表项数（>0 时窗口高度=N*行高，列表不滚动）；异常值夹紧防撑爆屏幕
        int nItems = ::IniReadInt(_T("skinvalues"), _T("listitems"), 0, sknPath);
        if (nItems < 0)   nItems = 0;
        if (nItems > 50)  nItems = 50;      // 上限保护（50 行远超实际需要的屏幕高度）
        t.skinListItems = nItems;

        // ---- 二期：皮肤字体（语义对齐老版 skin.txt）----
        // fontsize=输入框文字；listfontsize=列表框文字（缺省跟随 fontsize）；
        // fontname=输入框字体族；listfontname=列表字体族（空则跟随 fontname）；fontbold 全局加粗。
        // 先无条件复位四件套，避免"皮肤A→皮肤B"切换时残留上一套的字体设置。
        t.skinFontName.Empty();
        t.skinListFontName.Empty();
        t.skinFontSize = 0;
        t.skinListFontSize = 0;
        t.skinFontBold = false;
        {
            CString fn = IniReadString(_T("skinvalues"), _T("fontname"), _T(""), sknPath);
            CString listFn = IniReadString(_T("skinvalues"), _T("listfontname"), _T(""), sknPath);
            int inputFs = ::IniReadInt(_T("skinvalues"), _T("fontsize"), 0, sknPath);
            int listFs  = ::IniReadInt(_T("skinvalues"), _T("listfontsize"), 0, sknPath);
            bool fb = ::IniReadInt(_T("skinvalues"), _T("fontbold"), 0, sknPath) != 0;
            t.skinFontName = fn;
            t.skinListFontName = listFn;  // 空 → CreateSkinFont(isList) 内回退 fontname
            t.skinFontSize = inputFs > 0 ? inputFs : 0;
            // listfontsize 缺省时回退 fontsize：只配置 fontsize 的旧皮肤
            // （altrun.skn/merry.skn 及 Executor 皮肤）可让列表整体跟随字号。
            t.skinListFontSize = listFs > 0 ? listFs : t.skinFontSize;
            t.skinFontBold = fb;
        }

        // ---- 二期：背景平铺图 / 默认图标（路径相对 .skn 所在目录）----
        CString skinDir = SkinDirOf(sknPath);
        if (!skinDir.IsEmpty())
        {
            // 输入区背景平铺图
            CString inPos = IniReadString(_T("skinvalues"), _T("skintilepictureposition"), _T(""), sknPath);
            if (inPos.CompareNoCase(_T("center")) == 0)
                t.skinTileInputPos = 1;
            CString inName = IniReadString(_T("skinvalues"), _T("skintilepicture"), _T(""), sknPath);
            if (!inName.IsEmpty())
            {
                CString full = skinDir + inName;
                if (::GetFileAttributes(full) != INVALID_FILE_ATTRIBUTES)
                {
                    Gdiplus::Bitmap* nb = Gdiplus::Bitmap::FromFile(full);
                    if (nb && nb->GetLastStatus() == Gdiplus::Ok)
                    {
                        if (t.skinTileInput)
                            delete t.skinTileInput;
                        t.skinTileInput = nb;
                    }
                    else if (nb)
                        delete nb;
                }
            }
            // 列表区背景平铺图
            CString listPos = IniReadString(_T("skinvalues"), _T("listtilepictureposition"), _T(""), sknPath);
            if (listPos.CompareNoCase(_T("center")) == 0)
                t.skinTileListPos = 1;
            else if (listPos.CompareNoCase(_T("cover")) == 0 ||
                     listPos.CompareNoCase(_T("coverlist")) == 0)
                t.skinTileListPos = 2;   // 等比缩放铺满列表区（不平铺）
            CString listName = IniReadString(_T("skinvalues"), _T("listtilepicture"), _T(""), sknPath);
            if (!listName.IsEmpty())
            {
                CString full = skinDir + listName;
                if (::GetFileAttributes(full) != INVALID_FILE_ATTRIBUTES)
                {
                    Gdiplus::Bitmap* nb = Gdiplus::Bitmap::FromFile(full);
                    if (nb && nb->GetLastStatus() == Gdiplus::Ok)
                    {
                        if (t.skinTileList)
                            delete t.skinTileList;
                        t.skinTileList = nb;
                    }
                    else if (nb)
                        delete nb;
                }
            }
            CString icoName = IniReadString(_T("skinvalues"), _T("icondefault"), _T(""), sknPath);
            if (!icoName.IsEmpty())
            {
                CString full = skinDir + icoName;
                if (::GetFileAttributes(full) != INVALID_FILE_ATTRIBUTES)
                {
                    HICON hIcon = LoadSkinIcon(full);
                    if (hIcon)
                    {
                        if (t.skinIcon)
                            ::DestroyIcon(t.skinIcon);
                        t.skinIcon = hIcon;
                    }
                }
            }
        }

        return true;
    }

    void LoadBuiltin(bool dark)
    {
        Theme::Get().Load(dark);
    }

    bool CopyAssets(const CString& srcSkn, const CString& dstDir)
    {
        CString srcDir = SkinDirOf(srcSkn);
        if (srcDir.IsEmpty())
            return false;
        CString dir = dstDir;
        if (!dir.IsEmpty() && dir.Right(1) != _T("\\"))
            dir += _T("\\");
        bool any = false;
        const wchar_t* keys[] = { L"skintilepicture", L"listtilepicture", L"icondefault" };
        for (int i = 0; i < 3; ++i)
        {
            CString name = IniReadString(_T("skinvalues"), keys[i], _T(""), srcSkn);
            if (!IsSafeAssetName(name))
                continue;
            CString full = srcDir + name;
            if (::GetFileAttributes(full) == INVALID_FILE_ATTRIBUTES)
                continue;
            ::CopyFile(full, dir + name, FALSE);
            any = true;
        }
        return any;
    }

    void RemoveAssets(const CString& sknPath, const CString& dir)
    {
        CString d = dir;
        if (!d.IsEmpty() && d.Right(1) != _T("\\"))
            d += _T("\\");
        const wchar_t* keys[] = { L"skintilepicture", L"listtilepicture", L"icondefault" };
        for (int i = 0; i < 3; ++i)
        {
            CString name = IniReadString(_T("skinvalues"), keys[i], _T(""), sknPath);
            if (!IsSafeAssetName(name))
                continue;
            ::DeleteFile(d + name);
        }
    }
}
