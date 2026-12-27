#include "SettingsDlg.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QRadioButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include "Profile.h"
#include "resource.h"

SettingsDlg::SettingsDlg(QWidget* parent, const std::wstring& configPath, const std::shared_ptr<Setting>& pSetting)
    : QDialog(parent)
    , m_configPath(configPath)
    , m_pSetting(pSetting)
{
    setWindowTitle(QStringLiteral("JSON Viewer Settings"));

    auto checks   = new QVBoxLayout;
    auto addCheck = [checks](int id, const QString& text, bool bChecked)
    {
        auto check = new QCheckBox(text);
        check->setProperty("nppId", id);
        check->setChecked(bChecked);
        checks->addWidget(check);
        return check;
    };
    m_pFollowTab        = addCheck(IDC_CHK_FOLLOW_CURRENT_DOC, QStringLiteral("Follow current tab if it is json file"), m_pSetting->bFollowCurrentTab);
    m_pAutoFormat       = addCheck(IDC_CHK_FORMAT_ON_OPEN, QStringLiteral("Auto format json file when opened"), m_pSetting->bAutoFormat);
    m_pIgnoreComma      = addCheck(IDC_CHK_IGNORE_COMMA, QStringLiteral("Ignore trailing comma"), m_pSetting->parseOptions.bIgnoreTrailingComma);
    m_pIgnoreComment    = addCheck(IDC_CHK_IGNORE_COMMENT, QStringLiteral("Ignore comments in json"), m_pSetting->parseOptions.bIgnoreComment);
    m_pHighlight        = addCheck(IDC_CHK_JSON_HIGHLIGHT, QStringLiteral("Use json highlighting"), m_pSetting->bUseJsonHighlight);
    m_pReplaceUndefined = addCheck(IDC_CHK_REPLACE_UNDEFINED, QStringLiteral("Replace value 'undefined' with 'null'"), m_pSetting->parseOptions.bReplaceUndefined);
    checks->addStretch();

    auto addRadio = [this](QButtonGroup* group, QGridLayout* grid, int row, int column, int id, const QString& text, int value)
    {
        auto radio = new QRadioButton(text);
        radio->setProperty("nppId", id);
        group->addButton(radio, value);
        grid->addWidget(radio, row, column);
        return radio;
    };
    auto choose = [](QButtonGroup* group, int value)
    {
        // A value that the file should not have means the first one
        QAbstractButton* button = group->button(value);
        (button ? button : group->button(0))->setChecked(true);
    };

    auto indentBox  = new QGroupBox(QStringLiteral("Indentation:"));
    auto indentGrid = new QGridLayout(indentBox);
    m_pIndent       = new QButtonGroup(this);
    addRadio(m_pIndent, indentGrid, 0, 0, IDC_RADIO_INDENT_AUTO, QStringLiteral("Auto detect"), static_cast<int>(IndentStyle::AUTO));
    addRadio(m_pIndent, indentGrid, 0, 1, IDC_RADIO_INDENT_TAB, QStringLiteral("Use tab"), static_cast<int>(IndentStyle::TAB));
    auto useSpace = addRadio(m_pIndent, indentGrid, 1, 0, IDC_RADIO_INDENT_SPACE, QStringLiteral("Use space"), static_cast<int>(IndentStyle::SPACE));
    auto countLabel = new QLabel(QStringLiteral("Count:"));
    countLabel->setProperty("nppId", IDC_STATIC_SPACECOUNT);
    m_pSpaceCount = new QSpinBox;
    m_pSpaceCount->setProperty("nppId", IDC_EDT_INDENT_SPACECOUNT);
    m_pSpaceCount->setRange(0, 99);
    m_pSpaceCount->setValue(static_cast<int>(m_pSetting->indent.len));
    auto count = new QHBoxLayout;
    count->addWidget(countLabel);
    count->addWidget(m_pSpaceCount);
    count->addStretch();
    indentGrid->addLayout(count, 1, 1);
    choose(m_pIndent, static_cast<int>(m_pSetting->indent.style));

    // Hidden but with its place kept, so that the dialog does not jump
    for (QWidget* widget : {static_cast<QWidget*>(countLabel), static_cast<QWidget*>(m_pSpaceCount)})
    {
        QSizePolicy policy = widget->sizePolicy();
        policy.setRetainSizeWhenHidden(true);
        widget->setSizePolicy(policy);
        widget->setVisible(useSpace->isChecked());
        connect(useSpace, &QRadioButton::toggled, widget, &QWidget::setVisible);
    }

    auto lineBox  = new QGroupBox(QStringLiteral("Line Ending:"));
    auto lineGrid = new QGridLayout(lineBox);
    m_pLineEnding = new QButtonGroup(this);
    addRadio(m_pLineEnding, lineGrid, 0, 0, IDC_RADIO_LINE_AUTO, QStringLiteral("Auto detect"), static_cast<int>(LineEnding::AUTO));
    addRadio(m_pLineEnding, lineGrid, 0, 1, IDC_RADIO_LINE_WINDOW, QStringLiteral("Windows (CR LF)"), static_cast<int>(LineEnding::WINDOWS));
    addRadio(m_pLineEnding, lineGrid, 1, 0, IDC_RADIO_LINE_UNIX, QStringLiteral("Unix (LF)"), static_cast<int>(LineEnding::UNIX));
    addRadio(m_pLineEnding, lineGrid, 1, 1, IDC_RADIO_LINE_MAC, QStringLiteral("Macintosh (CR)"), static_cast<int>(LineEnding::MAC));
    choose(m_pLineEnding, static_cast<int>(m_pSetting->lineEnding));

    auto formatBox  = new QGroupBox(QStringLiteral("Line formatting:"));
    auto formatGrid = new QGridLayout(formatBox);
    m_pLineFormat   = new QButtonGroup(this);
    addRadio(m_pLineFormat, formatGrid, 0, 0, IDC_RADIO_LINEFORMAT_DEFAULT, QStringLiteral("Default formatting"), static_cast<int>(LineFormat::DEFAULT));
    addRadio(m_pLineFormat, formatGrid, 1, 0, IDC_RADIO_LINEFORMAT_SINGLE, QStringLiteral("Format arrays on a single line"), static_cast<int>(LineFormat::SINGLELINE));
    choose(m_pLineFormat, static_cast<int>(m_pSetting->lineFormat));

    auto groups = new QVBoxLayout;
    groups->addWidget(indentBox);
    groups->addWidget(lineBox);
    groups->addWidget(formatBox);

    auto columns = new QHBoxLayout;
    columns->addLayout(checks);
    columns->addLayout(groups);

    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto layout = new QVBoxLayout(this);
    layout->addLayout(columns);
    layout->addWidget(buttons);
}

void SettingsDlg::accept()
{
    Apply();
    if (ProfileSetting(m_configPath).SetSettings(*m_pSetting))
        QDialog::accept();
    else
        ::MessageBox(this, JSON_ERR_SAVE_SETTING, JSON_ERROR_TITLE, MB_OK | MB_ICONERROR);
}

void SettingsDlg::Apply()
{
    m_pSetting->lineEnding   = static_cast<LineEnding>(m_pLineEnding->checkedId());
    m_pSetting->lineFormat   = static_cast<LineFormat>(m_pLineFormat->checkedId());
    m_pSetting->indent.style = static_cast<IndentStyle>(m_pIndent->checkedId());
    m_pSetting->indent.len   = static_cast<unsigned>(m_pSpaceCount->value());

    m_pSetting->bFollowCurrentTab                 = m_pFollowTab->isChecked();
    m_pSetting->bAutoFormat                       = m_pAutoFormat->isChecked();
    m_pSetting->bUseJsonHighlight                 = m_pHighlight->isChecked();
    m_pSetting->parseOptions.bIgnoreTrailingComma = m_pIgnoreComma->isChecked();
    m_pSetting->parseOptions.bIgnoreComment       = m_pIgnoreComment->isChecked();
    m_pSetting->parseOptions.bReplaceUndefined    = m_pReplaceUndefined->isChecked();
}
