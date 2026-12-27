#include "AboutDlg.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QVBoxLayout>

#include "Define.h"

void ShowAboutDlg(QWidget* parent)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(QStringLiteral("About JSON Viewer"));

    auto group = new QGroupBox(QString::fromWCharArray(PLUGIN_NAME) + QStringLiteral(" (") + QString::fromWCharArray(STR_VERSION)
        + QString::fromWCharArray(PLUGIN_VERSION) + QStringLiteral(")"));
    group->setAlignment(Qt::AlignHCenter);

    auto description = new QLabel(QStringLiteral("Hopefully a decent JSON plugin for Notepad++ which can validate, format and compress any JSON file."));
    description->setWordWrap(true);

    auto form = new QFormLayout;
    auto addRow = [form](const QString& name, const QString& value)
    {
        auto label = new QLabel(value);
        label->setTextInteractionFlags(Qt::TextBrowserInteraction);
        label->setOpenExternalLinks(true);
        form->addRow(name, label);
    };
    auto link = [](const QString& target, const QString& text) { return QStringLiteral("<a href=\"%1\">%2</a>").arg(target, text); };

    const QString urlSource = QString::fromWCharArray(URL_SOURCE_CODE);
    addRow(QStringLiteral("Developed by:"), QStringLiteral("Kapil Ratnani"));
    addRow(QStringLiteral("Maintained by:"), QStringLiteral("Rajendra Singh"));
    addRow(QStringLiteral("Source code:"), link(urlSource, urlSource));
    addRow(QStringLiteral("Report an issue:"), link(QString::fromWCharArray(URL_REPORT_ISSUE), urlSource + QStringLiteral("/issues")));
    addRow(QStringLiteral("License:"), QStringLiteral("MIT license"));
    addRow(QStringLiteral("Special thanks to:"), QStringLiteral("Don Ho for Notepad++"));

    auto groupLayout = new QVBoxLayout(group);
    groupLayout->addWidget(description);
    groupLayout->addLayout(form);

    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);

    auto layout = new QVBoxLayout(&dialog);
    layout->addWidget(group);
    layout->addWidget(buttons);
    dialog.exec();
}
