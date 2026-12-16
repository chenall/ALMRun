// CmdManagerDlg.h - 命令管理器对话框（原版经典样式）
// 大重构：编辑缓冲 + items/final_items 视图切换 + 保存按钮 + 关闭提示 + 拖放排序
#pragma once

#include "stdafx.h"
#include "Command.h"
#include "resource.h"
#include "DirDlg.h"
#include "DlgSkin.h"

// 列表列（对齐原版）
enum {
    CMGR_COL_NAME = 0,   // 快捷命令
    CMGR_COL_CMD,        // 命令行
    CMGR_COL_KEY,        // 热键/包含
    CMGR_COL_GESTURE,    // 鼠标手势（↑→↓；与热键同级，均可启动该命令）
    CMGR_COL_DESC,       // 备注/排除
    CMGR_COL_BEHAVIOR,   // 行为（前缀标识：?唯一进程 *管理员 >管理员 @隐藏 +强制参数）
    CMGR_COL_ID,         // ID
    CMGR_COL_MAX
};

class CCmdManagerDlg : public CDialogImpl<CCmdManagerDlg>
{
public:
    enum { IDD = IDD_CMDMANAGER };

    explicit CCmdManagerDlg(CCommandManager& mgr, bool dupCmd)
        : m_mgr(mgr), m_dupCmd(dupCmd) {}

    BEGIN_MSG_MAP(CCmdManagerDlg)
        MSG_WM_INITDIALOG(OnInitDialog)
        MSG_WM_CLOSE(OnClose)
        MSG_WM_DESTROY(OnDestroy)
        MESSAGE_HANDLER(WM_SIZE, OnSize)
        MESSAGE_HANDLER(WM_GETMINMAXINFO, OnGetMinMaxInfo)
        COMMAND_ID_HANDLER(IDC_CMD_ADD, OnAdd)
        COMMAND_ID_HANDLER(IDC_CMD_ADDMENU, OnAddMenu)
        COMMAND_ID_HANDLER(IDC_CMD_EDIT, OnEdit)
        COMMAND_ID_HANDLER(IDC_CMD_DEL, OnDelete)
        COMMAND_ID_HANDLER(IDC_CMD_CHECK, OnCheck)
        COMMAND_ID_HANDLER(IDC_CMD_EXPORT, OnExport)
        COMMAND_ID_HANDLER(IDC_CMD_UP, OnMoveUp)
        COMMAND_ID_HANDLER(IDC_CMD_DOWN, OnMoveDown)
        COMMAND_ID_HANDLER(IDC_CMD_SAVE, OnSave)
        COMMAND_HANDLER(IDC_CMD_VIEWFINAL, BN_CLICKED, OnViewChange)
        COMMAND_HANDLER(IDC_CMD_FILTER, EN_CHANGE, OnFilterChange)
        NOTIFY_HANDLER(IDC_CMDLIST, NM_DBLCLK, OnListDblClk)
        NOTIFY_HANDLER(IDC_CMDLIST, NM_CUSTOMDRAW, OnListCustomDraw)
        NOTIFY_HANDLER(IDC_CMDLIST, LVN_ITEMCHANGED, OnListItemChanged)
        NOTIFY_HANDLER(IDC_CMDLIST, LVN_BEGINDRAG, OnListBeginDrag)
        MSG_WM_MOUSEMOVE(OnMouseMove)
        MSG_WM_LBUTTONUP(OnLButtonUp)
        MSG_WM_DROPFILES(OnDropFiles)
        MESSAGE_HANDLER(WM_DRAWITEM, OnDrawItem)
        MSG_WM_ERASEBKGND(OnEraseBkgnd)
        MESSAGE_HANDLER(WM_CTLCOLORSTATIC, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLORBTN, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLOREDIT, OnCtlColor)
        MESSAGE_HANDLER(WM_CTLCOLORDLG, OnCtlColor)
        MESSAGE_HANDLER(WM_ALMRUN_THEMECHANGED, OnThemeChanged)
        COMMAND_ID_HANDLER(IDCANCEL, OnEscClose)   // 支持 ESC 退出
    END_MSG_MAP()

private:
    CCommandManager& m_mgr;
    bool m_dupCmd = false;            // DuplicateCMD 配置（添加命令去重）
    CListViewCtrl m_list;
    CEdit m_filter;
    CFont m_fontFilter;          // 过滤框字体（偏大、与主界面一致）
    CDlgSkin m_skin;             // 对话框深色换肤（跟随主界面主题）

    bool m_dirty = false;        // 编辑缓冲有未保存修改
    bool m_loading = false;      // 防嵌套 ReloadList
    bool m_viewFinal = false;    // false=items(可编辑) true=final_items(只读)

    // 编辑缓冲：打开时拷贝 items(GetAll())，所有编辑操作改这里，"保存"才写库
    std::vector<CCommand> m_editItems;
    // final_items 视图快照（只读，GetFinalItems 获取）
    std::vector<CCommand> m_finalView;
    std::vector<long long> m_finalIds;
    std::vector<int> m_finalKinds;

    std::vector<int> m_rowToIdx;   // 行 -> 缓冲/视图下标（列表过滤后的映射）
    std::vector<bool> m_invalid;   // 校验标记：行索引 -> 是否无效

    // 原始行 -> 行数据（供校验恢复）
    struct RowData {
        int   cmdIdx = -1;   // 命令索引（-1 = 目录扫描规则行）
        int   dirId  = 0;    // 目录规则 ID（负值表示自动扫描目录规则）
        int   dirSection = -1; // [dirs/N] 段号（-1 非目录行）
        bool  isDir  = false;// 是否为自动扫描目录规则行
        int   sub    = 0;    // 扫描子目录层级（-1=所有 0=当前 N=层数）
        CString path;        // 用于校验的路径
    };
    std::vector<RowData> m_rows;

    // 拖放排序状态
    bool m_dragging = false;
    int  m_dragRow = -1;      // 拖拽起始行
    int  m_dragTarget = -1;   // 当前目标行（高亮）
    HIMAGELIST m_hDragImage = NULL;  // 拖动图像（收尾销毁）

    BOOL OnInitDialog(HWND wndFocus, LPARAM lInitParam);
    void OnClose();
    void OnDestroy();         // 拖动中窗口被销毁时的兜底收尾
    void CancelDrag();        // 拖动收尾：销毁拖动图像 / 结束拖放 / 归还鼠标捕获
    LRESULT OnSize(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled);
    LRESULT OnGetMinMaxInfo(UINT uMsg, WPARAM wParam, LPARAM lParam,
                            BOOL& bHandled);
    LRESULT OnAdd(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                  BOOL& /*bHandled*/);
    LRESULT OnAddMenu(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                      BOOL& /*bHandled*/);
    LRESULT OnEdit(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                   BOOL& /*bHandled*/);
    LRESULT OnDelete(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                     BOOL& /*bHandled*/);
    LRESULT OnCheck(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                    BOOL& /*bHandled*/);
    LRESULT OnImport(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                     BOOL& /*bHandled*/);
    LRESULT OnExport(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                     BOOL& /*bHandled*/);
    LRESULT OnSave(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                   BOOL& /*bHandled*/);
    LRESULT OnViewChange(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                         BOOL& /*bHandled*/);
    LRESULT OnMoveUp(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                     BOOL& /*bHandled*/);
    LRESULT OnMoveDown(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                       BOOL& /*bHandled*/);
    void MoveSelected(int delta);   // 上移(-1)/下移(+1)选中命令
    // 收集列表当前选中行的数据指针（GetItemData -> m_rows，越界行防御性跳过）
    std::vector<const RowData*> GetSelectedRows() const;
    // 命令是否只读：自动扫描 / --LUA 内联（编辑、删除、排序均跳过）
    static bool IsReadOnlyCmd(const CCommand& c);
    LRESULT OnFilterChange(WORD /*wNotifyCode*/, WORD /*wID*/,
                           HWND /*hWndCtl*/, BOOL& /*bHandled*/);
    LRESULT OnListDblClk(int /*idCtrl*/, LPNMHDR /*pnmh*/, BOOL& /*bHandled*/);
    LRESULT OnListCustomDraw(int /*idCtrl*/, LPNMHDR pnmh, BOOL& /*bHandled*/);
    LRESULT OnListItemChanged(int idCtrl, LPNMHDR pnmh, BOOL& bHandled);
    LRESULT OnListBeginDrag(int idCtrl, LPNMHDR pnmh, BOOL& bHandled);
    LRESULT OnMouseMove(UINT nFlags, CPoint pt);
    LRESULT OnLButtonUp(UINT nFlags, CPoint pt);
    LRESULT OnDrawItem(UINT uMsg, WPARAM wParam, LPARAM lParam,
                       BOOL& bHandled);   // emoji 图标按钮自绘
    void RefreshToolbar();   // 按选中项/视图动态启用/禁用工具栏按钮
    BOOL OnEraseBkgnd(CDCHandle dc);
    LRESULT OnCtlColor(UINT uMsg, WPARAM wParam, LPARAM lParam,
                       BOOL& bHandled);
    LRESULT OnThemeChanged(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnEscClose(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/,
                       BOOL& /*bHandled*/);

    int  InsertCommandRow(const CCommand& c, const CString& filterUp,
                          const CString& dispId, bool showSourcePrefix);
    void ReloadList();
    void RefreshItem(int row);
    void EditCommand(int idx);
    void EditDirRule(int section);      // 编辑 [dirs/N] 扫描目录规则
    void DeleteDirRule(int section);    // 删除 [dirs/N] 扫描目录规则
    int  AppendDirRule(const CString& path, const CString& include,
                       const CString& exclude, int sub); // 追加规则，返回段号
    int  GetSelectedIndex() const;
    bool SaveIfModified();        // 关闭时：有未保存修改则提示保存/放弃/取消（返回是否允许关闭）
    void ReorderByDrag(int fromRow, int toRow);   // 拖放重排（重新分配 sortId）
    void SetViewMode(bool finalView);             // 切换 items/final 视图
    void ReloadFinalView();                       // 拉取 final_items 快照
    CString GetViewTitle() const;
    void OnDropFiles(HDROP hDrop);
    void LayoutControls();          // 随窗口大小调整布局
    void ApplyListTheme();          // 应用主题到列表/列头/自绘
    bool CheckPathValid(const CString& path) const;   // 校验路径是否有效
};
