#include "TreeViewCtrl.h"

#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QWheelEvent>

#include "Define.h"

void JsonTreeWidget::mousePressEvent(QMouseEvent* event)
{
    // The context menu selects the item itself, without moving the caret
    if (event->button() == Qt::RightButton)
        return;

    HTREEITEM before = currentItem();
    QTreeWidget::mousePressEvent(event);
    if (currentItem() && currentItem() != before && onSelectedByUser)
        onSelectedByUser(currentItem());
}

void JsonTreeWidget::keyPressEvent(QKeyEvent* event)
{
    HTREEITEM before = currentItem();
    QTreeWidget::keyPressEvent(event);
    if (currentItem() && currentItem() != before && onSelectedByUser)
        onSelectedByUser(currentItem());
}

void JsonTreeWidget::contextMenuEvent(QContextMenuEvent* event)
{
    // The menu key has no place of its own, so the menu comes up at the selected item
    const bool byKey = event->reason() == QContextMenuEvent::Keyboard;
    HTREEITEM  item  = byKey ? currentItem() : itemAt(event->pos());
    if (item && onContextMenu)
        onContextMenu(item, byKey ? viewport()->mapToGlobal(visualItemRect(item).bottomLeft()) : event->globalPos());
}

void JsonTreeWidget::wheelEvent(QWheelEvent* event)
{
    if ((event->modifiers() & Qt::ControlModifier) && onZoom)
    {
        if (event->angleDelta().y())
            onZoom(event->angleDelta().y());
        event->accept();
        return;
    }
    QTreeWidget::wheelEvent(event);
}

void TreeViewCtrl::OnInit(JsonTreeWidget* pTree)
{
    m_pTree = pTree;
}

auto TreeViewCtrl::InitTree() -> HTREEITEM
{
    m_pTree->clear();
    return InsertNode(JSON_ROOT, std::nullopt, nullptr);
}

void TreeViewCtrl::DeleteChildren(HTREEITEM node)
{
    qDeleteAll(node->takeChildren());
}

auto TreeViewCtrl::InsertNode(const std::wstring& text, const std::optional<Position>& pos, HTREEITEM parentNode) -> HTREEITEM
{
    auto item      = new JsonTreeItem;
    item->position = pos;
    item->setText(0, QString::fromStdWString(text));

    if (parentNode)
        parentNode->addChild(item);
    else
        m_pTree->addTopLevelItem(item);

    return item;
}

void TreeViewCtrl::UpdateNodeText(HTREEITEM node, const std::wstring& text)
{
    node->setText(0, QString::fromStdWString(text));
}

bool TreeViewCtrl::HasMoreThanRoot() const
{
    return HasChild(GetRoot());
}

bool TreeViewCtrl::IsExpanded(HTREEITEM node) const
{
    return node->isExpanded();
}

bool TreeViewCtrl::IsThisOrAnyChildExpanded(HTREEITEM node) const
{
    if (node)
    {
        if (node != GetRoot() && HasChild(node) && IsExpanded(node))
            return true;

        for (int i = 0; i < node->childCount(); ++i)
        {
            if (IsThisOrAnyChildExpanded(node->child(i)))
                return true;
        }
    }
    return false;
}

bool TreeViewCtrl::IsThisOrAnyChildCollapsed(HTREEITEM node) const
{
    if (node)
    {
        if (!IsExpanded(node) && HasChild(node))
            return true;

        for (int i = 0; i < node->childCount(); ++i)
        {
            if (IsThisOrAnyChildCollapsed(node->child(i)))
                return true;
        }
    }
    return false;
}

void TreeViewCtrl::Expand(HTREEITEM node) const
{
    node->setExpanded(true);
}

void TreeViewCtrl::Collapse(HTREEITEM node) const
{
    node->setExpanded(false);
}

HTREEITEM TreeViewCtrl::GetRoot() const
{
    return m_pTree->topLevelItem(0);
}

bool TreeViewCtrl::HasChild(HTREEITEM hti) const
{
    return hti && hti->childCount() > 0;
}

auto TreeViewCtrl::GetNodeName(HTREEITEM hti, bool removeTrailingCount) const -> std::wstring
{
    if (!hti)
        return L"";

    std::wstring retVal = hti->text(0).toStdWString();

    // If it is an array or list then remove trailing {} or []
    if (removeTrailingCount && HasChild(hti) && (retVal.ends_with(L"}") || retVal.ends_with(L"]")))
    {
        auto pos = retVal.rfind(retVal.back() == L'}' ? L" {" : L" [");
        if (pos != std::wstring::npos)
            retVal.resize(pos);
    }

    return retVal;
}

auto TreeViewCtrl::GetNodeKey(HTREEITEM hti) const -> std::wstring
{
    std::wstring retVal = GetNodeName(hti, true);

    auto pos = retVal.find(L" : ");
    if (pos != std::wstring::npos)
    {
        retVal = retVal.substr(0, pos);
    }
    return retVal;
}

auto TreeViewCtrl::GetNodeValue(HTREEITEM hti) const -> std::wstring
{
    std::wstring retVal = GetNodeName(hti, true);

    auto pos = retVal.find(L" : ");
    if (pos != std::wstring::npos)
    {
        retVal = retVal.substr(pos + 3);
    }
    return retVal;
}

auto TreeViewCtrl::GetNodePath(HTREEITEM hti) const -> std::wstring
{
    std::wstring wstrJsonPath;
    HTREEITEM    hitTravel = hti;
    bool         bArray    = false;

    while (hitTravel != nullptr)
    {
        std::wstring nodeKey = GetNodeKey(hitTravel);

        // remove " from the beginning and end
        if (!nodeKey.empty() && nodeKey.front() == L'"')
            nodeKey.erase(0, 1);
        if (!nodeKey.empty() && nodeKey.back() == L'"')
            nodeKey.pop_back();

        if (!nodeKey.empty())
        {
            std::wstring separator = L".";
            if (nodeKey[0] == L'[')
            {
                bArray       = true;
                wstrJsonPath = nodeKey + separator + wstrJsonPath;
            }
            else
            {
                if (bArray)
                {
                    bArray = false;
                    separator.clear();
                }
                wstrJsonPath = nodeKey + separator + wstrJsonPath;
            }
        }

        hitTravel = hitTravel->parent();
    }

    // remove trailing dot (.)
    if (!wstrJsonPath.empty())
        wstrJsonPath.pop_back();

    return wstrJsonPath;
}

auto TreeViewCtrl::GetNodePosition(HTREEITEM hti) const -> const Position*
{
    auto item = static_cast<JsonTreeItem*>(hti);
    return item && item->position ? &*item->position : nullptr;
}

HTREEITEM TreeViewCtrl::GetSelection() const
{
    return m_pTree->currentItem();
}

void TreeViewCtrl::SetSelection(HTREEITEM hItem) const
{
    m_pTree->setCurrentItem(hItem);
    if (hItem)
        m_pTree->scrollToItem(hItem); // opens what it is in, too
}

/*
 * Get next item of current item on the TreeView.
 * If current item has a child (or children) item, next will be the first child item.
 * If current item has no child, next will be its sibling item.
 * If current item has no child and no sibling, next will be its parent's (parent's parent's ...) sibling item.
 * If it is the last one below htiNextRoot, it will return NULL.
 */
HTREEITEM TreeViewCtrl::NextItem(HTREEITEM htiCurrent, HTREEITEM htiNextRoot) const
{
    if (!htiCurrent)
        return nullptr;

    if (HasChild(htiCurrent))
        return htiCurrent->child(0);

    // Qt port: does not leave htiNextRoot when that has no children itself
    for (HTREEITEM hti = htiCurrent; hti && hti != htiNextRoot; hti = hti->parent())
    {
        HTREEITEM htiParent = hti->parent();
        if (!htiParent)
            break;

        const int next = htiParent->indexOfChild(hti) + 1;
        if (next < htiParent->childCount())
            return htiParent->child(next);
    }

    return nullptr;
}
