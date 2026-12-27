#pragma once

#include <string>
#include <memory>
#include <vector>
#include <optional>

#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QSlider>

#include "DockingFeature/DockingDlgInterface.h"
#include "PluginInterface.h"
#include "resource.h"
#include "TreeViewCtrl.h"
#include "ScintillaEditor.h"
#include "JsonHandler.h"
#include "JsonNode.h"
#include "TreeHandler.h"


class JsonViewDlg
    : public DockingDlgInterface
    , public TreeHandler
{
    enum class eMethod
    {
        FormatJson,
        GetCompressedJson,
        ParseJson,
        ValidateJson,
        SortJsonByKey
    };

public:
    JsonViewDlg(HINSTANCE hInstance, const NppData& nppData, const bool& isReady, int nCmdId, std::shared_ptr<Setting>& pSetting);

    void ShowDlg(bool bShow);
    bool isVisible() const;
    bool isShown() const;    // also behind another panel
    void Refresh();
    void FormatJson();
    void FormatJsonLines();
    void CompressJson();
    void SortJsonByKey();
    void HandleTabActivated();
    void UpdateTitle();

    HTREEITEM InsertToTree(HTREEITEM parent, const std::string& text) override;
    HTREEITEM InsertToTree(HTREEITEM parent, const std::string& text, const Position& pos) override;
    void      AppendNodeCount(HTREEITEM node, unsigned elementCount, bool bArray) override;

private:
    void DrawJsonTree();
    void ReDrawJsonTree(bool bForce = false);
    void HighlightAsJson(bool bForcefully = false) const;
    auto PopulateTreeUsingSax(HTREEITEM tree_root, const std::string& jsonText) -> std::optional<std::wstring>;

    void ValidateJson();

    void UpdateNodePath(HTREEITEM htiNode) const;
    void SetNodePathText(const std::wstring& text) const;
    void GoToLine(size_t nLineToGo) const;
    void GoToPosition(size_t nLineToGo, size_t nPos, size_t nLen) const;

    void SearchInTree();

    auto GetTitleFileName() const -> std::wstring;

    // Context menu related functions
    void ShowContextMenu(HTREEITEM htiNode, const QPoint& point);
    void ContextMenuExpand(bool bExpand);

    auto CopyName() const -> std::wstring;
    auto CopyKey() const -> std::wstring;
    auto CopyValue() const -> std::wstring;
    auto CopyPath() const -> std::wstring;

    int  ShowMessage(const std::wstring& title, const std::wstring& msg, int flag, bool bDonotShow = false);
    void ReportError(const JsonError& error);

    void ToggleMenuItemState(bool bVisible);

    void SetZoom(int percentage);

    void HandleTreeSelection(HTREEITEM hItem) const;
    void HandleTreeDoubleClick(HTREEITEM hItem) const;

    auto GetFormatSetting() const -> std::tuple<LE, LF, char, unsigned>;

    bool CheckForTokenUndefined(eMethod method, std::string selectedText, Result& res, HTREEITEM tree_root);

    bool IsMultiSelection(const ScintillaData& scintillaData) const;
    auto IsSelectionValidJson(const ScintillaData& scintillaData) const -> std::optional<std::string>;
    void ProcessScintillaData(const ScintillaData& scintillaData, std::string& text, ScintillaCode& code) const;

protected:
    void createForm(QWidget* form) override;
    virtual INT_PTR CALLBACK run_dlgProc(UINT message, WPARAM wParam, LPARAM lParam) override;

private:
    static constexpr int FILENAME_LEN_IN_TITLE = 16;

    int         m_nDlgId  = -1;
    NppData     m_NppData = {};
    const bool& m_IsNppReady;
    bool        m_bShown = false;

    QIcon   m_tabIcon;
    wchar_t m_szCurrFileName[FILENAME_LEN_IN_TITLE] {};

    // The controls, which go with the panel
    QLineEdit*      m_pSearch      = nullptr;
    QLineEdit*      m_pNodePath    = nullptr;
    QSlider*        m_pZoom        = nullptr;
    QLabel*         m_pZoomPercent = nullptr;
    JsonTreeWidget* m_pTree        = nullptr;

    // The last search
    int          m_foundCount = 0;
    std::wstring m_previousSearch;
    HTREEITEM    m_nextNode = nullptr;

    std::unique_ptr<ScintillaEditor> m_pEditor   = nullptr;
    std::unique_ptr<TreeViewCtrl>    m_pTreeView = nullptr;
    std::shared_ptr<Setting>         m_pSetting  = nullptr;
};
