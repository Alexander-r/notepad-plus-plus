// The debug window. Qt port: written with Qt. The text is kept from the start, and the window is made when first shown.
#include "StdAfx.h"
#include "Debug.h"
#include "Config.h"

#include <QBoxLayout>
#include <QDialog>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>

extern NppData nppData;

namespace {
    constexpr int maxDebugText = 1000000; // characters

    QString debugText;
    QPointer<QDialog> debugDlg;
    QPointer<QPlainTextEdit> debugEdit;

    void add(const QString& text, DBG_LEVEL level) {
        if (level < config.dbgLevel) return;

        debugText += text;
        if (debugText.size() > maxDebugText) debugText.remove(0, debugText.indexOf(u'\n', debugText.size() - maxDebugText / 2) + 1);

        if (debugEdit && debugDlg->isVisible()) {
            debugEdit->setPlainText(debugText);
            debugEdit->verticalScrollBar()->setValue(debugEdit->verticalScrollBar()->maximum());
        }
    }
}

void detroyDebugDlg() {
    delete debugDlg;
}

void showDebugDlg() {
    if (!debugDlg) {
        debugDlg = new QDialog(nppData._nppHandle);
        debugDlg->setWindowTitle(QStringLiteral("Debug"));

        debugEdit = new QPlainTextEdit;
        debugEdit->setProperty("nppId", 2029);
        debugEdit->setReadOnly(true);
        debugEdit->setLineWrapMode(QPlainTextEdit::NoWrap);

        auto* clear = new QPushButton(QStringLiteral("Clear"));
        clear->setProperty("nppId", 2053);
        auto* close = new QPushButton(QStringLiteral("Close"));
        close->setProperty("nppId", 2054);
        close->setDefault(true); // or Qt takes the first button, and Enter in the text clears it
        QObject::connect(clear, &QPushButton::clicked, debugEdit, []() {
            debugText.clear();
            debugEdit->clear();
        });
        QObject::connect(close, &QPushButton::clicked, debugDlg, &QDialog::accept);

        auto* buttons = new QHBoxLayout;
        buttons->addStretch();
        buttons->addWidget(clear);
        buttons->addWidget(close);
        buttons->addStretch();
        auto* layout = new QVBoxLayout(debugDlg);
        layout->addWidget(debugEdit);
        layout->addLayout(buttons);
        debugDlg->resize(640, 400);
    }
    debugDlg->show();
    debugDlg->raise();
    debugDlg->activateWindow();
    debugEdit->setPlainText(debugText);
    debugEdit->verticalScrollBar()->setValue(debugEdit->verticalScrollBar()->maximum());
}

void dbg(const char* line, DBG_LEVEL level) {
    add(QString::fromUtf8(line), level);
}

void dbg(const std::wstring& line, DBG_LEVEL level) {
    add(QString::fromStdWString(line), level);
}

void dbgln(const char* line, DBG_LEVEL level) {
    add(QString::fromUtf8(line) + u'\n', level);
}

void dbgln(const std::wstring& line, DBG_LEVEL level) {
    add(QString::fromStdWString(line) + u'\n', level);
}
