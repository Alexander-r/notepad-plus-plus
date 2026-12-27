#pragma once

#include <memory>
#include <string>

#include <QDialog>

#include "Define.h"

class QButtonGroup;
class QCheckBox;
class QSpinBox;

// Qt port: the dialog IDD_SETTING of resource.rc, whose controls keep their IDs in the nppId property. It is modal.
class SettingsDlg : public QDialog
{
public:
    SettingsDlg(QWidget* parent, const std::wstring& configPath, const std::shared_ptr<Setting>& pSetting);

    void accept() override;

private:
    void Apply();

    std::wstring             m_configPath;
    std::shared_ptr<Setting> m_pSetting;

    // The radio buttons have the values of their enumerations
    QButtonGroup* m_pLineEnding = nullptr;
    QButtonGroup* m_pLineFormat = nullptr;
    QButtonGroup* m_pIndent     = nullptr;
    QSpinBox*     m_pSpaceCount = nullptr;

    QCheckBox* m_pFollowTab        = nullptr;
    QCheckBox* m_pAutoFormat       = nullptr;
    QCheckBox* m_pIgnoreComma      = nullptr;
    QCheckBox* m_pIgnoreComment    = nullptr;
    QCheckBox* m_pHighlight        = nullptr;
    QCheckBox* m_pReplaceUndefined = nullptr;
};
