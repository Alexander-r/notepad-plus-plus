#include <algorithm>
#include "JsonViewDlg.h"

#include <format>
#include <regex>

#include <QClipboard>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMenu>
#include <QMouseEvent>
#include <QToolButton>

#include "Define.h"
#include "StringHelper.h"
#include "RapidJsonHandler.h"
#include "ScintillaEditor.h"
#include "Profile.h"


namespace
{
    // The zoom of the tree, in percent
    constexpr int ZOOM_MIN     = 80;
    constexpr int ZOOM_MAX     = 250;
    constexpr int ZOOM_STEP    = 10;
    constexpr int ZOOM_DEFAULT = 100;

    // The percentage next to the slider, which a double click sets back
    class ZoomLabel : public QLabel
    {
    public:
        std::function<void()> onDoubleClick;

    protected:
        void mouseDoubleClickEvent(QMouseEvent*) override
        {
            onDoubleClick();
        }
    };
}    // namespace

JsonViewDlg::JsonViewDlg(HINSTANCE hInstance, const NppData& nppData, const bool& isReady, int nCmdId, std::shared_ptr<Setting>& pSetting)
    : DockingDlgInterface(IDD_TREEDLG)
    , m_nDlgId(nCmdId)
    , m_NppData(nppData)
    , m_IsNppReady(isReady)
    , m_pEditor(std::make_unique<ScintillaEditor>(nppData))
    , m_pTreeView(std::make_unique<TreeViewCtrl>())
    , m_pSetting(pSetting)
{
    _hParent = nppData._nppHandle;
    _hInst   = hInstance;
}

// Qt port: the dialog IDD_TREEDLG of resource.rc
void JsonViewDlg::createForm(QWidget* form)
{
    form->setWindowTitle(QString::fromWCharArray(TITLE_JSON_PANEL));

    auto addButton = [this, form](int id, const QString& icon, const wchar_t* toolTip, void (JsonViewDlg::*onClick)())
    {
        auto button = new QToolButton(form);
        button->setProperty("nppId", id);
        button->setIcon(QIcon(QStringLiteral(":/NPPJSONViewer/") + icon));
        button->setToolTip(QString::fromWCharArray(toolTip));
        button->setAutoRaise(true);
        QObject::connect(button, &QToolButton::clicked, form, [this, onClick]() { (this->*onClick)(); });
        return button;
    };

    m_pSearch = new QLineEdit(form);
    m_pSearch->setProperty("nppId", IDC_EDT_SEARCH);
    m_pSearch->setClearButtonEnabled(true);
    QObject::connect(m_pSearch, &QLineEdit::returnPressed, form, [this]() { SearchInTree(); });

    auto tools = new QHBoxLayout;
    tools->setSpacing(2);
    tools->addWidget(addButton(IDC_BTN_REFRESH, QStringLiteral("Refresh.ico"), TOOLTIP_REFRESH, &JsonViewDlg::DrawJsonTree));
    tools->addWidget(addButton(IDC_BTN_VALIDATE, QStringLiteral("validate.ico"), TOOLTIP_VALIDATE, &JsonViewDlg::ValidateJson));
    tools->addWidget(addButton(IDC_BTN_FORMAT, QStringLiteral("format.ico"), TOOLTIP_FORMAT, &JsonViewDlg::FormatJson));
    tools->addWidget(m_pSearch, 1);
    tools->addWidget(addButton(IDC_BTN_SEARCH, QStringLiteral("search.ico"), TOOLTIP_SEARCH, &JsonViewDlg::SearchInTree));

    m_pZoom = new QSlider(Qt::Horizontal, form);
    m_pZoom->setProperty("nppId", IDC_ZOOM_SLIDER);
    m_pZoom->setRange(ZOOM_MIN, ZOOM_MAX);
    m_pZoom->setPageStep(ZOOM_STEP);
    m_pZoom->setValue(std::clamp(m_pSetting->nTreeZoom, ZOOM_MIN, ZOOM_MAX));
    auto percent = new ZoomLabel;
    percent->setProperty("nppId", IDC_ZOOM_PERCENT);
    percent->setMinimumWidth(percent->fontMetrics().horizontalAdvance(QStringLiteral("000%")));
    percent->onDoubleClick = [this]() { m_pZoom->setValue(ZOOM_DEFAULT); };
    m_pZoomPercent         = percent;

    auto zoom = new QHBoxLayout;
    zoom->addWidget(m_pZoom);
    zoom->addWidget(m_pZoomPercent);
    zoom->addStretch();

    auto tree = new JsonTreeWidget(form);
    tree->setProperty("nppId", IDC_TREE);
    tree->setHeaderHidden(true);
    tree->setUniformRowHeights(true);
    tree->header()->setSectionResizeMode(QHeaderView::ResizeToContents);    // a long line scrolls
    tree->header()->setStretchLastSection(false);
    tree->onSelectedByUser = [this](HTREEITEM hItem) { HandleTreeSelection(hItem); };
    tree->onContextMenu    = [this](HTREEITEM hItem, const QPoint& point) { ShowContextMenu(hItem, point); };
    tree->onZoom           = [this](int delta) { m_pZoom->setValue(m_pZoom->value() + (delta > 0 ? ZOOM_STEP : -ZOOM_STEP)); };
    QObject::connect(tree, &QTreeWidget::itemDoubleClicked, form, [this](HTREEITEM hItem, int) { HandleTreeDoubleClick(hItem); });
    m_pTree = tree;
    m_pTreeView->OnInit(tree);

    m_pNodePath = new QLineEdit(QString::fromWCharArray(JSON_ROOT), form);
    m_pNodePath->setProperty("nppId", IDC_EDT_NODEPATH);
    m_pNodePath->setReadOnly(true);

    auto layout = new QVBoxLayout(form);
    layout->setContentsMargins(2, 2, 2, 2);
    layout->setSpacing(2);
    layout->addLayout(tools);
    layout->addLayout(zoom);
    layout->addWidget(tree, 1);
    layout->addWidget(m_pNodePath);

    QObject::connect(m_pZoom, &QSlider::valueChanged, form, [this](int percentage) { SetZoom(percentage); });
    SetZoom(m_pZoom->value());
}

void JsonViewDlg::ShowDlg(bool bShow)
{
    if (!isCreated())
    {
        init(_hInst, _hParent);
        tTbData data {};
        create(&data);

        m_tabIcon = QIcon(QStringLiteral(":/NPPJSONViewer/Icon.ico"));

        // define the default docking behaviour
        data.uMask         = DWS_DF_CONT_LEFT | DWS_ICONTAB | DWS_ADDINFO;
        data.pszModuleName = getPluginFileName();
        data.pszName       = const_cast<TCHAR*>(TITLE_JSON_PANEL);
        data.hIconTab      = &m_tabIcon;
        data.pszAddInfo    = m_szCurrFileName;

        // the dlgDlg should be the index of funcItem where the current function pointer is
        data.dlgID = static_cast<int>(CallBackID::SHOW_DOC_PANEL);
        ::SendMessage(_hParent, NPPM_DMMREGASDCKDLG, 0, (LPARAM)&data);
    }

    if (bShow)
    {
        // Draw json tree now
        DrawJsonTree();
    }

    DockingDlgInterface::display(bShow);
    m_bShown = bShow;
    ToggleMenuItemState(bShow);
    if (bShow)
        updateDockingDlg();    // its title, which Notepad++ does not change while the panel is hidden
}

// Whether the panel can be seen, which it cannot behind another one
bool JsonViewDlg::isVisible() const
{
    return m_bShown && isCreated() && getHSelf()->isVisible() && !getHSelf()->visibleRegion().isEmpty();
}

bool JsonViewDlg::isShown() const
{
    return m_bShown && isCreated();
}

void JsonViewDlg::Refresh()
{
    DrawJsonTree();
}

void JsonViewDlg::FormatJson()
{
    UpdateTitle();

    const auto selectedData = m_pEditor->GetJsonText();
    const auto selectedText = IsSelectionValidJson(selectedData);

    if (!selectedText.has_value() || selectedText.value().empty())
    {
        const std::wstring msg = IsMultiSelection(selectedData) ? JSON_ERR_MULTI_SELECTION : JSON_ERR_PARSE;
        ShowMessage(JSON_INFO_TITLE, msg, MB_OK | MB_ICONINFORMATION);
        return;
    }

    auto [le, lf, indentChar, indentLen] = GetFormatSetting();

    Result res = JsonHandler(m_pSetting->parseOptions).FormatJson(selectedText.value(), le, lf, indentChar, indentLen);

    if (res)
    {
        m_pEditor->ReplaceSelection(*res);
        HighlightAsJson();
    }
    else
    {
        if (CheckForTokenUndefined(JsonViewDlg::eMethod::FormatJson, selectedText.value(), res, NULL))
            return;

        ReportError(res.error());
    }

    ReDrawJsonTree();
}

void JsonViewDlg::FormatJsonLines()
{
    UpdateTitle();
    m_pEditor->RefreshViewHandle();

    const auto selectedData = m_pEditor->GetJsonText();
    const auto selectedText = IsSelectionValidJson(selectedData);
    if (!selectedText.has_value() || selectedText.value().empty())
    {
        const std::wstring msg = IsMultiSelection(selectedData) ? JSON_ERR_MULTI_SELECTION : JSON_ERR_PARSE;
        ShowMessage(JSON_INFO_TITLE, msg, MB_OK | MB_ICONINFORMATION);
        return;
    }

    auto [le, lf, indentChar, indentLen] = GetFormatSetting();
    const Result res = JsonHandler(m_pSetting->parseOptions).FormatJsonLines(selectedText.value(), le, lf, indentChar, indentLen);
    if (res)
    {
        m_pEditor->ReplaceSelection(*res);
        HighlightAsJson();
    }
    else
    {
        ReportError(res.error());
    }

    // The tree viewer accepts a single JSON document, not a stream of records.
    // Do not redraw it here: doing so would report a second, unrelated parse error.
}

void JsonViewDlg::CompressJson()
{
    UpdateTitle();

    const auto selectedData = m_pEditor->GetJsonText();
    const auto selectedText = IsSelectionValidJson(selectedData);

    if (!selectedText.has_value() || selectedText.value().empty())
    {
        const std::wstring msg = IsMultiSelection(selectedData) ? JSON_ERR_MULTI_SELECTION : JSON_ERR_PARSE;
        ShowMessage(JSON_INFO_TITLE, msg, MB_OK | MB_ICONINFORMATION);
        return;
    }

    Result res = JsonHandler(m_pSetting->parseOptions).GetCompressedJson(selectedText.value());

    if (res)
    {
        m_pEditor->ReplaceSelection(*res);
        HighlightAsJson();
    }
    else
    {
        if (CheckForTokenUndefined(JsonViewDlg::eMethod::GetCompressedJson, selectedText.value(), res, NULL))
            return;

        ReportError(res.error());
    }

    ReDrawJsonTree();
}

void JsonViewDlg::SortJsonByKey()
{
    UpdateTitle();

    const auto selectedData = m_pEditor->GetJsonText();
    const auto selectedText = IsSelectionValidJson(selectedData);

    if (!selectedText.has_value() || selectedText.value().empty())
    {
        const std::wstring msg = IsMultiSelection(selectedData) ? JSON_ERR_MULTI_SELECTION : JSON_ERR_PARSE;
        ShowMessage(JSON_INFO_TITLE, msg, MB_OK | MB_ICONINFORMATION);
        return;
    }

    auto [le, lf, indentChar, indentLen] = GetFormatSetting();

    Result res = JsonHandler(m_pSetting->parseOptions).SortJsonByKey(selectedText.value(), le, lf, indentChar, indentLen);

    if (res)
    {
        m_pEditor->ReplaceSelection(*res);
        HighlightAsJson();
    }
    else
    {
        if (CheckForTokenUndefined(JsonViewDlg::eMethod::SortJsonByKey, selectedText.value(), res, NULL))
            return;

        ReportError(res.error());
    }

    ReDrawJsonTree();
}

bool JsonViewDlg::CheckForTokenUndefined(eMethod method, std::string selectedText, Result& res, HTREEITEM tree_root)
{
    auto [le, lf, indentChar, indentLen] = GetFormatSetting();

    // Qt port: an error may be at the end of the text or past it
    if (m_pSetting->parseOptions.bReplaceUndefined && static_cast<size_t>(res.error().position) <= selectedText.size())
    {
        auto text = selectedText.substr(res.error().position, 9);
        StringHelper::ToLower(text);

        if (text == "undefined")
        {
            try
            {
                std::regex regex("([:\\[,])([\\s]*?)undefined([\\s,}]*?)", std::regex_constants::icase);
                text = std::regex_replace(selectedText, regex, "$1$2null");
                switch (method)
                {
                case eMethod::FormatJson:
                    res = JsonHandler(m_pSetting->parseOptions).FormatJson(text, le, lf, indentChar, indentLen);
                    break;
                case eMethod::GetCompressedJson:
                    res = JsonHandler(m_pSetting->parseOptions).GetCompressedJson(text);
                    break;
                case eMethod::ParseJson:
                {
                    // Qt port: with the stream that the handler asks for the positions, without which this crashed,
                    // and without the nodes from before the error, which are read again
                    m_pTreeView->DeleteChildren(tree_root);
                    auto                    pTS = std::make_shared<TrackingStream>(text);
                    RapidJsonHandler        handler(this, tree_root, pTS);
                    rapidjson::StringBuffer sb;
                    res = JsonHandler(m_pSetting->parseOptions).ParseJson<flgBaseReader>(text, sb, handler, pTS);
                    break;
                }
                case eMethod::ValidateJson:
                    res = JsonHandler(m_pSetting->parseOptions).ValidateJson(text);
                    break;
                case eMethod::SortJsonByKey:
                    res = JsonHandler(m_pSetting->parseOptions).SortJsonByKey(text, le, lf, indentChar, indentLen);
                    break;
                }
                if (res)
                {
                    bool bShouldReplace = method == eMethod::ParseJson || method == eMethod::ValidateJson || method == eMethod::SortJsonByKey;
                    m_pEditor->ReplaceSelection(bShouldReplace ? text : *res);
                    HighlightAsJson();
                    return true;
                }
                else
                {
                    m_pEditor->ReplaceSelection(text);
                    m_pEditor->MakeSelection(m_pEditor->GetSelectionStart(), m_pEditor->GetSelectionStart() + text.length()); // Qt port: was the length
                    m_pEditor->RefreshSelectionPos();
                }
            }
            catch (const std::exception&)
            {
            }
        }
    }
    return false;
}

bool JsonViewDlg::IsMultiSelection(const ScintillaData& scintillaData) const
{
    std::string   text;
    ScintillaCode code = ScintillaCode::Unknown;

    ProcessScintillaData(scintillaData, text, code);

    bool bRetVal = code == ScintillaCode::MultiLineSelection ? true : false;
    return bRetVal;
}

auto JsonViewDlg::IsSelectionValidJson(const ScintillaData& scintillaData) const -> std::optional<std::string>
{
    std::string   text;
    ScintillaCode code = ScintillaCode::Unknown;

    ProcessScintillaData(scintillaData, text, code);

    if (code == ScintillaCode::Success)
        return text;

    return std::nullopt;
}

void JsonViewDlg::ProcessScintillaData(const ScintillaData& scintillaData, std::string& text, ScintillaCode& code) const
{
    text.clear();
    code = ScintillaCode::Unknown;

    std::visit(
        [&text, &code](auto&& arg)
        {
            using T = std::decay_t<decltype(arg)>;
            if constexpr (std::is_same_v<T, std::string>)
            {
                text = arg;
                code = ScintillaCode::Success;
            }
            else if constexpr (std::is_same_v<T, ScintillaCode>)
            {
                code = arg;
            }
        },
        scintillaData);
}

void JsonViewDlg::HandleTabActivated()
{
    if (isVisible())
    {
        m_pEditor->RefreshViewHandle();
        if (m_pEditor->IsJsonFile())
        {
            if (m_pSetting->bFollowCurrentTab)
            {
                DrawJsonTree();
            }

            if (m_pSetting->bAutoFormat)
            {
                FormatJson();
            }
        }
    }
}

void JsonViewDlg::ValidateJson()
{
    UpdateTitle();

    const auto selectedData = m_pEditor->GetJsonText();
    const auto selectedText = IsSelectionValidJson(selectedData);

    if (!selectedText.has_value() || selectedText.value().empty())
    {
        const std::wstring msg = IsMultiSelection(selectedData) ? JSON_ERR_MULTI_SELECTION : JSON_ERR_PARSE;
        ShowMessage(JSON_INFO_TITLE, msg, MB_OK | MB_ICONINFORMATION);
        return;
    }

    Result res = JsonHandler(m_pSetting->parseOptions).ValidateJson(selectedText.value());

    if (res)
    {
        ShowMessage(JSON_INFO_TITLE, JSON_ERR_VALIDATE_SUCCESS, MB_OK | MB_ICONINFORMATION);
    }
    else
    {
        if (CheckForTokenUndefined(JsonViewDlg::eMethod::ValidateJson, selectedText.value(), res, NULL))
        {
            ShowMessage(JSON_INFO_TITLE, JSON_ERR_VALIDATE_SUCCESS, MB_OK | MB_ICONINFORMATION);
            return;
        }

        ReportError(res.error());
    }

    DrawJsonTree();
}

void JsonViewDlg::DrawJsonTree()
{
    UpdateTitle();

    HTREEITEM rootNode = m_pTreeView->InitTree();
    m_nextNode         = nullptr;    // Qt port: it was kept, and pointed to a node that was gone

    // Refresh the view
    m_pEditor->RefreshViewHandle();
    const auto selectedData = m_pEditor->GetJsonText();
    const auto selectedText = IsSelectionValidJson(selectedData);

    if (!selectedText.has_value() || selectedText.value().empty())
    {
        m_pTreeView->InsertNode(JSON_ERR_PARSE, std::nullopt, rootNode);

        if (IsMultiSelection(selectedData))
        {
            ShowMessage(JSON_INFO_TITLE, JSON_ERR_MULTI_SELECTION, MB_OK | MB_ICONINFORMATION);
        }
    }
    else
    {
        auto res = PopulateTreeUsingSax(rootNode, selectedText.value());
        if (res.has_value())
        {
            // This is the case when Notepad++ has JsonViewer Window opened for previous instance
            // Later on second launch, don't show the error message as this could be some text file
            // If it is real json file but has some error, then there must be more than 1 node exist.

            if (!m_IsNppReady && !m_pTreeView->HasMoreThanRoot())
            {
                m_pTreeView->InsertNode(JSON_ERR_VALIDATE, std::nullopt, rootNode);
            }
            else
            {
                ShowMessage(JSON_ERROR_TITLE, res.value(), MB_OK | MB_ICONERROR);
            }
        }
    }

    m_pTreeView->Expand(rootNode);
}

void JsonViewDlg::ReDrawJsonTree(bool bForce)
{
    if (bForce || isVisible())
    {
        DrawJsonTree();
    }
}

void JsonViewDlg::HighlightAsJson(bool bForcefully) const
{
    bool setJsonLang = bForcefully || m_pSetting->bUseJsonHighlight;
    if (setJsonLang)
        m_pEditor->SetLangAsJson();
}

auto JsonViewDlg::PopulateTreeUsingSax(HTREEITEM tree_root, const std::string& jsonText) -> std::optional<std::wstring>
{
    std::optional<std::wstring> retVal = std::nullopt;

    auto                    pTS = std::make_shared<TrackingStream>(jsonText);
    RapidJsonHandler        handler(this, tree_root, pTS);
    rapidjson::StringBuffer sb;

    Result res = JsonHandler(m_pSetting->parseOptions).ParseJson<flgBaseReader>(jsonText, sb, handler, pTS);
    if (!res)
    {
        if (CheckForTokenUndefined(JsonViewDlg::eMethod::ParseJson, jsonText, res, tree_root))
            return retVal;

        // Intimate user
        if (jsonText.empty())
        {
            retVal = std::make_optional<std::wstring>(JSON_ERR_PARSE);
        }
        else
        {
            // Mark the error position
            size_t start       = m_pEditor->GetSelectionStart();
            size_t errPosition = start + static_cast<size_t>(res.error().position);
            m_pEditor->MakeSelection(errPosition, errPosition + 1);

            std::string err = std::format("\n\nError: ({} : {})", res.error().code, res.error().message);
            retVal          = std::make_optional<std::wstring>((JSON_ERR_VALIDATE + StringHelper::ToWstring(err)));
        }
    }
    else
    {
        HighlightAsJson();
    }

    return retVal;
}

HTREEITEM JsonViewDlg::InsertToTree(HTREEITEM parent, const std::string& text)
{
    auto wText = StringHelper::ToWstring(text, CP_UTF8);
    return m_pTreeView->InsertNode(wText, std::nullopt, parent);
}

HTREEITEM JsonViewDlg::InsertToTree(HTREEITEM parent, const std::string& text, const Position& pos)
{
    auto wText = StringHelper::ToWstring(text, CP_UTF8);
    return m_pTreeView->InsertNode(wText, pos, parent);
}

void JsonViewDlg::AppendNodeCount(HTREEITEM node, unsigned elementCount, bool bArray)
{
    if (!node)
        return;

    auto txt = m_pTreeView->GetNodeName(node, false);

    txt += L" ";
    txt += bArray ? L"[" : L"{";
    txt += std::to_wstring(elementCount);
    txt += bArray ? L"]" : L"}";

    m_pTreeView->UpdateNodeText(node, txt);
}

void JsonViewDlg::UpdateNodePath(HTREEITEM htiNode) const
{
    SetNodePathText(m_pTreeView->GetNodePath(htiNode));
}

void JsonViewDlg::SetNodePathText(const std::wstring& text) const
{
    m_pNodePath->setText(QString::fromStdWString(text));
}

void JsonViewDlg::GoToLine(size_t nLineToGo) const
{
    m_pEditor->GoToLine(nLineToGo);
}

void JsonViewDlg::GoToPosition(size_t nLineToGo, size_t nPos, size_t nLen) const
{
    m_pEditor->GoToPosition(nLineToGo, nPos, nLen);
}

void JsonViewDlg::SearchInTree()
{
    std::wstring itemToSearch = m_pSearch->text().toStdWString();
    SetNodePathText(STR_SRCH_SEARCHING + itemToSearch);
    m_pTreeView->SetSelection(nullptr);

    auto& foundCount     = m_foundCount;
    auto& previousSearch = m_previousSearch;
    auto& nextNode       = m_nextNode;

    // New search, hence search from beginning
    if (previousSearch != itemToSearch || !nextNode)
    {
        previousSearch = itemToSearch;
        nextNode       = m_pTreeView->NextItem(m_pTreeView->GetRoot());
        foundCount     = 0;
    }
    else
    {
        nextNode = m_pTreeView->NextItem(nextNode);
    }

    // Qt port: at the last node, where Windows gave the root for the one after it
    if (!nextNode && foundCount)
    {
        SetNodePathText(STR_SRCH_NOMOREFOUND + itemToSearch);
        return;
    }

    // Check if this is an empty json
    std::wstring nodeText = m_pTreeView->GetNodeName(nextNode, true);
    if (nodeText.empty() || wcscmp(nodeText.c_str(), JSON_ERR_PARSE) == 0)
    {
        SetNodePathText(STR_SRCH_NOTFOUND + itemToSearch);
    }
    else
    {
        bool bFound = false;
        while (!bFound && nextNode)
        {
            nodeText     = m_pTreeView->GetNodeName(nextNode, true);
            auto nodeKey = m_pTreeView->GetNodeKey(nextNode);
            auto nodeVal = m_pTreeView->GetNodeValue(nextNode);

            // Search in node value
            //  1. If both key and value are not equal
            //  2. If both are equal, but not all three (key, value and keyValue)
            //  3. If all three equal, but key does not start with '[' and end with ']'

            bool shouldSearch = (nodeKey != nodeVal);
            shouldSearch |= (nodeKey == nodeVal && nodeKey != nodeText);
            shouldSearch |= (nodeKey == nodeVal && nodeKey == nodeText && !nodeKey.starts_with(L"[") && !nodeKey.ends_with(L"]"));
            if (shouldSearch)
                bFound = StringHelper::Contains(nodeVal, itemToSearch);

            // Search in Key if not found in value
            //  1. If key does not start with '[' and end with ']'

            shouldSearch = (!nodeKey.starts_with(L"[") && !nodeKey.ends_with(L"]"));
            if (!bFound && shouldSearch)
                bFound = StringHelper::Contains(nodeKey, itemToSearch);

            if (bFound)
                break;

            nextNode = m_pTreeView->NextItem(nextNode);
        }

        if (bFound)
        {
            UpdateNodePath(nextNode);
            m_pTreeView->SetSelection(nextNode);
            ++foundCount;
        }
        else
        {
            if (foundCount)
                SetNodePathText(STR_SRCH_NOMOREFOUND + itemToSearch);
            else
                SetNodePathText(STR_SRCH_NOTFOUND + itemToSearch);
        }
    }
}

void JsonViewDlg::UpdateTitle()
{
    const auto titleFileName = GetTitleFileName();
    if (!titleFileName.empty() && titleFileName != m_szCurrFileName)
    {
        wcsncpy_s(m_szCurrFileName, FILENAME_LEN_IN_TITLE, titleFileName.c_str(), _TRUNCATE);
        if (isCreated())
            updateDockingDlg();
    }
}

auto JsonViewDlg::GetTitleFileName() const -> std::wstring
{
    auto currFile = m_pEditor->GetCurrentFileName();
    if (currFile.length() >= FILENAME_LEN_IN_TITLE)
    {
        // If the filename is too long, truncate it and add "..."
        currFile = currFile.substr(0, FILENAME_LEN_IN_TITLE - 4) + L"...";
    }

    return currFile;
}

void JsonViewDlg::ShowContextMenu(HTREEITEM htiNode, const QPoint& point)
{
    // Select it
    m_pTreeView->SetSelection(htiNode);
    UpdateNodePath(htiNode);

    const bool bRoot     = m_pTreeView->GetRoot() == htiNode;
    const bool bHasChild = m_pTreeView->HasChild(htiNode);

    QMenu menu(m_pTree);
    auto  addItem = [&menu](const wchar_t* text, int id, bool bEnabled)
    {
        QAction* action = menu.addAction(QString::fromWCharArray(text));
        action->setData(id);
        action->setEnabled(bEnabled);
    };
    addItem(STR_COPY, IDM_COPY_TREEITEM, true);
    menu.addSeparator();
    addItem(STR_COPYNAME, IDM_COPY_NODENAME, !bRoot && !bHasChild);
    addItem(STR_COPYVALUE, IDM_COPY_NODEVALUE, !bRoot && !bHasChild);
    addItem(STR_COPYPATH, IDM_COPY_NODEPATH, !bRoot);
    menu.addSeparator();
    addItem(STR_EXPANDALL, IDM_EXPANDALL, m_pTreeView->IsThisOrAnyChildCollapsed(htiNode));
    addItem(STR_COLLAPSEALL, IDM_COLLAPSEALL, m_pTreeView->IsThisOrAnyChildExpanded(htiNode));

    const QAction* chosen = menu.exec(point);
    if (!chosen)
        return;

    auto copy = [](const std::wstring& text) { QGuiApplication::clipboard()->setText(QString::fromStdWString(text)); };
    switch (chosen->data().toInt())
    {
    case IDM_COPY_TREEITEM:
        copy(CopyName());
        break;

    case IDM_COPY_NODENAME:
        copy(CopyKey());
        break;

    case IDM_COPY_NODEVALUE:
        copy(CopyValue());
        break;

    case IDM_COPY_NODEPATH:
        copy(CopyPath());
        break;

    case IDM_EXPANDALL:
        ContextMenuExpand(true);
        break;

    case IDM_COLLAPSEALL:
        ContextMenuExpand(false);
        break;
    }
}

void JsonViewDlg::ContextMenuExpand(bool bExpand)
{
    HTREEITEM htiSelected = m_pTreeView->GetSelection();
    if (htiSelected == NULL)
        return;

    HTREEITEM htiRoot = m_pTreeView->GetRoot();
    HTREEITEM htiNext = htiSelected;
    while (htiNext != NULL)
    {
        if (!(htiNext == htiRoot && !bExpand))
            bExpand ? m_pTreeView->Expand(htiNext) : m_pTreeView->Collapse(htiNext);
        htiNext = m_pTreeView->NextItem(htiNext, htiSelected);
    }
}

auto JsonViewDlg::CopyName() const -> std::wstring
{
    HTREEITEM selectedNode = m_pTreeView->GetSelection();
    if (selectedNode)
    {
        return m_pTreeView->GetNodeName(selectedNode, true);
    }
    return std::wstring();
}

auto JsonViewDlg::CopyKey() const -> std::wstring
{
    HTREEITEM selectedNode = m_pTreeView->GetSelection();
    if (selectedNode)
    {
        return m_pTreeView->GetNodeKey(selectedNode);
    }
    return std::wstring();
}

auto JsonViewDlg::CopyValue() const -> std::wstring
{
    HTREEITEM selectedNode = m_pTreeView->GetSelection();
    if (selectedNode)
    {
        return m_pTreeView->GetNodeValue(selectedNode);
    }
    return std::wstring();
}

auto JsonViewDlg::CopyPath() const -> std::wstring
{
    HTREEITEM selectedNode = m_pTreeView->GetSelection();
    if (selectedNode)
    {
        return m_pTreeView->GetNodePath(selectedNode);
    }
    return std::wstring();
}

int JsonViewDlg::ShowMessage(const std::wstring& title, const std::wstring& msg, int flag, bool bDonotShow)
{
    return !bDonotShow ? ::MessageBox(_hParent, msg.c_str(), title.c_str(), flag) : IDOK;
}

void JsonViewDlg::ReportError(const JsonError& error)
{
    // Mark the error position
    size_t start = m_pEditor->GetSelectionStart() + error.position;
    size_t end   = m_pEditor->GetSelectionEnd();
    m_pEditor->MakeSelection(start, end);

    // Intimate user
    std::string err = std::format("\n\nError: ({} : {})", error.code, error.message);

    ShowMessage(JSON_ERROR_TITLE, (JSON_ERR_VALIDATE + StringHelper::ToWstring(err)).c_str(), MB_OK | MB_ICONERROR);
}

void JsonViewDlg::ToggleMenuItemState(bool bVisible)
{
    ::SendMessage(_hParent, NPPM_SETMENUITEMCHECK, static_cast<WPARAM>(m_nDlgId), bVisible);
}

void JsonViewDlg::SetZoom(int percentage)
{
    m_pZoomPercent->setText(QString::number(percentage) + u'%');
    m_pSetting->nTreeZoom = percentage;

    QFont font = getHSelf()->font();
    if (font.pointSizeF() > 0)
        font.setPointSizeF(font.pointSizeF() * percentage / 100);
    else
        font.setPixelSize(font.pixelSize() * percentage / 100);
    m_pTree->setFont(font);
}

void JsonViewDlg::HandleTreeSelection(HTREEITEM hItem) const
{
    UpdateNodePath(hItem);

    auto pPosition = m_pTreeView->GetNodePosition(hItem);
    if (pPosition != nullptr)
    {
        GoToLine(pPosition->nLine);
    }
}

void JsonViewDlg::HandleTreeDoubleClick(HTREEITEM hItem) const
{
    auto pPosition = m_pTreeView->GetNodePosition(hItem);
    if (pPosition != nullptr)
    {
        GoToPosition(pPosition->nLine, pPosition->nColumn, pPosition->nKeyLength);
    }
}

auto JsonViewDlg::GetFormatSetting() const -> std::tuple<LE, LF, char, unsigned>
{
    LE       le         = LE::kCrLf;
    LF       lf         = LF::kFormatDefault;
    char     indentChar = ' ';
    unsigned indentLen  = 0;

    // Line formatting options
    lf = static_cast<LF>(m_pSetting->lineFormat);

    // End of line options
    switch (m_pSetting->lineEnding)
    {
    case LineEnding::WINDOWS:
        le = LE::kCrLf;
        break;

    case LineEnding::UNIX:
        le = LE::kLf;
        break;

    case LineEnding::MAC:
        le = LE::kCr;
        break;

        // Takes from Notepad++
    case LineEnding::AUTO:
    default:
    {
        const auto eol = m_pEditor->GetEOL();
        switch (eol)
        {
        case 0:
            le = LE::kCrLf;
            break;
        case 1:
            le = LE::kCr;
            break;
        default:
            le = LE::kLf;
            break;
        }
    }
    }

    // Indentation options
    switch (m_pSetting->indent.style)
    {
    case IndentStyle::TAB:
        indentChar = '\t';
        indentLen  = 1;
        break;

    case IndentStyle::SPACE:
        indentChar = ' ';
        indentLen  = m_pSetting->indent.len;
        break;

        // Takes from Notepad++
    case IndentStyle::AUTO:
    default:
        auto [c, l] = m_pEditor->GetIndent();
        indentChar  = c;
        indentLen   = l;
        break;
    }

    return std::tuple<LE, LF, char, unsigned>(le, lf, indentChar, indentLen);
}

INT_PTR JsonViewDlg::run_dlgProc(UINT message, WPARAM wParam, LPARAM lParam)
{
    // Qt port: the menu item shows whether the panel is seen, as WM_SHOWWINDOW told on Windows
    if (message == WM_NOTIFY)
    {
        switch (LOWORD(reinterpret_cast<LPNMHDR>(lParam)->code))
        {
        case DMN_CLOSE:
            m_bShown = false;
            ToggleMenuItemState(false);
            break;

        case DMN_SWITCHIN:
            m_bShown = true;
            ToggleMenuItemState(true);
            break;

        case DMN_SWITCHOFF:
            ToggleMenuItemState(false);
            break;
        }
    }
    return DockingDlgInterface::run_dlgProc(message, wParam, lParam);
}
