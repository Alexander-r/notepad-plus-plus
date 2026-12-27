#pragma once

// Qt port: written anew around a QTreeWidget, with the interface of the original

#include <functional>
#include <optional>
#include <string>

#include <QTreeWidget>

#include "JsonNode.h"
#include "TreeHandler.h"

// An item of the tree, with the place of its key or value in the document
class JsonTreeItem : public QTreeWidgetItem
{
public:
    std::optional<Position> position;
};

// The tree itself, which tells apart what the user does and what the program does, as TVN_SELCHANGED did
class JsonTreeWidget : public QTreeWidget
{
public:
    using QTreeWidget::QTreeWidget;

    std::function<void(HTREEITEM)>                onSelectedByUser;    // another item than before
    std::function<void(HTREEITEM, const QPoint&)> onContextMenu;       // at a point of the screen
    std::function<void(int)>                      onZoom;              // Ctrl and the wheel, by its angle

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
};

class TreeViewCtrl
{
    JsonTreeWidget* m_pTree = nullptr;

public:
    TreeViewCtrl()  = default;
    ~TreeViewCtrl() = default;

    void OnInit(JsonTreeWidget* pTree);

    auto InitTree() -> HTREEITEM;
    void DeleteChildren(HTREEITEM node);
    auto InsertNode(const std::wstring& text, const std::optional<Position>& pos, HTREEITEM parentNode) -> HTREEITEM;
    void UpdateNodeText(HTREEITEM node, const std::wstring& text);
    bool HasMoreThanRoot() const;

    bool IsExpanded(HTREEITEM node) const;
    bool IsThisOrAnyChildExpanded(HTREEITEM node) const;
    bool IsThisOrAnyChildCollapsed(HTREEITEM node) const;

    void Expand(HTREEITEM node) const;
    void Collapse(HTREEITEM node) const;

    auto GetRoot() const -> HTREEITEM;
    bool HasChild(HTREEITEM hti) const;

    HTREEITEM GetSelection() const;
    void      SetSelection(HTREEITEM hItem) const;

    HTREEITEM NextItem(HTREEITEM htiCurrent) const
    {
        return NextItem(htiCurrent, nullptr);
    }

    HTREEITEM NextItem(HTREEITEM htiCurrent, HTREEITEM htiNextRoot) const;

    auto GetNodeName(HTREEITEM hti, bool removeTrailingCount) const -> std::wstring;
    auto GetNodeKey(HTREEITEM hti) const -> std::wstring;
    auto GetNodeValue(HTREEITEM hti) const -> std::wstring;
    auto GetNodePath(HTREEITEM hti) const -> std::wstring;
    auto GetNodePosition(HTREEITEM hti) const -> const Position*;
};
