#include "StdAfx.h"
#include "Dialogs.h"
#include "LibXml2Wrapper.h"
#include "Report.h"
#include "XMLTools.h"
#include "menuCmdID.h"
#include "nppHelpers.h"

#include <QBoxLayout>
#include <QClipboard>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>

#define PAYPAL_URL L"https://www.paypal.com/cgi-bin/webscr?cmd=_donations&business=DG57JGRGA8KQY&lc=CH&item_name=XMLTools&currency_code=USD&bn=PP%2dDonationsBF%3abtn_donateCC_LG%2egif%3aNonHosted"

namespace {
    // A widget with the number that it has in the original
    template <typename T>
    T* numbered(T* widget, int id) {
        widget->setProperty("nppId", id);
        return widget;
    }

    QLabel* wrappedLabel(const QString& text) {
        auto* label = new QLabel(text);
        label->setWordWrap(true);
        label->setTextFormat(Qt::PlainText);
        return label;
    }

    void showDialog(QDialog* dialog) {
        dialog->show();
        dialog->raise();
        dialog->activateWindow();
    }

    QString browse(QWidget* parent, const QString& filter) {
        const QString path = QFileDialog::getOpenFileName(parent, QString(), QString::fromStdWString(currentDocumentFolder()), filter);
        return QDir::toNativeSeparators(path);
    }
}

///////////////////////////////////////////////////////////////////////////////
// About

void aboutBox() {
    dbgln("aboutBox()");

    QDialog dialog(nppData._nppHandle);
    dialog.setWindowTitle(QStringLiteral("XML Tools"));

    auto* about = numbered(new QLabel(QString::fromStdWString(Report::str_format(L"XML Tools Plugin\nversion %s\n%s\n\nXML engine: libxml2 %s",
        XMLTOOLS_VERSION_NUMBER, XMLTOOLS_VERSION_STATUS, libXml2Version().c_str()))), 2019);
    about->setAlignment(Qt::AlignCenter);
    const QString home = QString::fromWCharArray(XMLTOOLS_HOMEPAGE_URL);
    auto* link = numbered(new QLabel(QStringLiteral("Home page: <a href=\"%1\">%1</a>").arg(home)), 2056);
    link->setOpenExternalLinks(true);

    auto* donate = numbered(new QPushButton(QStringLiteral("Donate")), 2027);
    QObject::connect(donate, &QPushButton::clicked, &dialog, []() { QDesktopServices::openUrl(QUrl(QString::fromWCharArray(PAYPAL_URL))); });
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok);
    buttons->addButton(donate, QDialogButtonBox::ActionRole);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);

    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(about);
    layout->addWidget(link);
    layout->addWidget(buttons);
    dialog.exec();
}

///////////////////////////////////////////////////////////////////////////////
// Message

void showMessageDlg(const std::wstring& message) {
    auto* dialog = new QDialog(nppData._nppHandle);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QStringLiteral("Information"));

    auto* text = numbered(new QPlainTextEdit(QString::fromStdWString(message)), 2010);
    text->setReadOnly(true);
    text->setLineWrapMode(QPlainTextEdit::NoWrap);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::close);

    auto* layout = new QVBoxLayout(dialog);
    layout->addWidget(text);
    layout->addWidget(buttons);
    dialog->resize(620, 280);
    showDialog(dialog);
}

///////////////////////////////////////////////////////////////////////////////
// XPath

namespace {
    class XPathEvalDlg : public QDialog {
        QLineEdit* _expression = numbered(new QLineEdit, 2002);
        QLineEdit* _namespaces = numbered(new QLineEdit, 2031);
        QTreeWidget* _results = numbered(new QTreeWidget, 2005);
        QString _result; // as text, for the clipboard

        void evaluate();
        void addToList(const QString& type, const QString& name, const QString& value);
        void copy();
        void clear();

    public:
        explicit XPathEvalDlg(QWidget* parent);
        void focusExpression() { _expression->setFocus(); }
    };
}

XPathEvalDlg::XPathEvalDlg(QWidget* parent) : QDialog(parent) {
    setWindowTitle(QStringLiteral("XPath Expression Evaluation"));

    auto* info = numbered(wrappedLabel(QStringLiteral("If your expression requires namespaces, please declare them in \"Namespace definition\" field the same way you declare namespaces in xml, for instance:\nxmlns:npp='http://notepad-plus-plus.org' xmlns:a='another-namespace'")), 2034);
    auto* form = new QFormLayout;
    form->addRow(QStringLiteral("XPath expression"), _expression);
    form->addRow(QStringLiteral("Namespace definition"), _namespaces);
    form->addRow(QString(), info);

    auto* evaluateButton = numbered(new QPushButton(QStringLiteral("Evaluate")), 2004);
    auto* copyButton = numbered(new QPushButton(QStringLiteral("Copy")), 2006);
    auto* clearButton = numbered(new QPushButton(QStringLiteral("Clear")), 2008);
    evaluateButton->setDefault(true);
    connect(evaluateButton, &QPushButton::clicked, this, [this]() { evaluate(); });
    connect(copyButton, &QPushButton::clicked, this, [this]() { copy(); });
    connect(clearButton, &QPushButton::clicked, this, [this]() { clear(); });
    auto* buttons = new QHBoxLayout;
    buttons->addStretch();
    buttons->addWidget(evaluateButton);
    buttons->addWidget(copyButton);
    buttons->addWidget(clearButton);

    _results->setHeaderLabels({ QStringLiteral("Type"), QStringLiteral("Name"), QStringLiteral("Value") });
    _results->setRootIsDecorated(false);
    _results->setUniformRowHeights(true);
    _results->header()->resizeSection(0, 100);
    _results->header()->resizeSection(1, 150);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addLayout(buttons);
    layout->addWidget(_results, 1);
    resize(720, 460);
}

void XPathEvalDlg::evaluate() {
    _result.clear();
    if (_expression->text().isEmpty()) {
        Report::_printf_err(L"Empty expression; evaluation aborted.");
        return;
    }

    HWND hCurrentEditView = getCurrentHScintilla();
    std::unique_ptr<XmlWrapperInterface> wrapper = documentWrapper(hCurrentEditView);
    const std::vector<XPathResultEntryType> nodes = wrapper->xpathEvaluate(_expression->text().toStdWString(), _namespaces->text().toStdWString());

    const std::vector<ErrorEntryType> errors = wrapper->getLastErrors();
    if (!errors.empty()) {
        displayXMLErrors(errors, hCurrentEditView, L"Error: unable to parse XML", ERRORS_DISPLAY_MODE_ALERT);
        return;
    }
    _results->clear();
    if (nodes.empty()) addToList(QString(), QStringLiteral("No result"), QString());
    for (const XPathResultEntryType& node : nodes) {
        addToList(QString::fromStdWString(node.type), QString::fromStdWString(node.name), QString::fromStdWString(node.value));
    }
}

void XPathEvalDlg::addToList(const QString& type, const QString& name, const QString& value) {
    auto* item = new QTreeWidgetItem(_results, { type, name, value.left(1000).simplified() });
    item->setToolTip(2, value.left(1000));
    _result += type + u'\t' + name + u'\t' + value + u'\n';
}

void XPathEvalDlg::copy() {
    if (_result.isEmpty()) {
        Report::_printf_inf(L"Result is empty.");
        return;
    }
    QGuiApplication::clipboard()->setText(_result);
    Report::_printf_inf(L"Result has been copied into clipboard.");
}

void XPathEvalDlg::clear() {
    _results->clear();
    _result.clear();
}

void showXPathEvalDlg() {
    static QPointer<XPathEvalDlg> dialog;
    if (!dialog) dialog = new XPathEvalDlg(nppData._nppHandle);
    showDialog(dialog);
    dialog->focusExpression();
}

///////////////////////////////////////////////////////////////////////////////
// XSL transformation

namespace {
    // The command for documents in this encoding, or 0 for UTF-8 and those that Notepad++ does not have
    int encodingCommand(const std::string& encoding) {
        static const std::pair<const char*, int> commands[] = {
            { "UTF-16", IDM_FORMAT_UTF_16LE }, { "UTF-16LE", IDM_FORMAT_UTF_16LE }, { "UTF-16BE", IDM_FORMAT_UTF_16BE },
            { "ISO-8859-1", IDM_FORMAT_ISO_8859_1 }, { "ISO-8859-2", IDM_FORMAT_ISO_8859_2 }, { "ISO-8859-3", IDM_FORMAT_ISO_8859_3 },
            { "ISO-8859-4", IDM_FORMAT_ISO_8859_4 }, { "ISO-8859-5", IDM_FORMAT_ISO_8859_5 }, { "ISO-8859-6", IDM_FORMAT_ISO_8859_6 },
            { "ISO-8859-7", IDM_FORMAT_ISO_8859_7 }, { "ISO-8859-8", IDM_FORMAT_ISO_8859_8 }, { "ISO-8859-9", IDM_FORMAT_ISO_8859_9 },
            { "ISO-8859-13", IDM_FORMAT_ISO_8859_13 }, { "ISO-8859-14", IDM_FORMAT_ISO_8859_14 }, { "ISO-8859-15", IDM_FORMAT_ISO_8859_15 },
            { "windows-1250", IDM_FORMAT_WIN_1250 }, { "windows-1251", IDM_FORMAT_WIN_1251 }, { "windows-1252", IDM_FORMAT_WIN_1252 },
            { "windows-1253", IDM_FORMAT_WIN_1253 }, { "windows-1254", IDM_FORMAT_WIN_1254 }, { "windows-1255", IDM_FORMAT_WIN_1255 },
            { "windows-1256", IDM_FORMAT_WIN_1256 }, { "windows-1257", IDM_FORMAT_WIN_1257 }, { "windows-1258", IDM_FORMAT_WIN_1258 },
            { "KOI8-R", IDM_FORMAT_KOI8R_CYRILLIC }, { "KOI8-U", IDM_FORMAT_KOI8U_CYRILLIC }, { "Shift_JIS", IDM_FORMAT_SHIFT_JIS },
            { "EUC-KR", IDM_FORMAT_EUC_KR }, { "Big5", IDM_FORMAT_BIG5 }, { "GB2312", IDM_FORMAT_GB2312 },
        };
        for (const auto& [name, command] : commands) {
            if (!qstricmp(name, encoding.c_str())) return command;
        }
        return 0;
    }

    class XSLTransformDlg : public QDialog {
        QLineEdit* _file = numbered(new QLineEdit, 2011);
        QPlainTextEdit* _options = numbered(new QPlainTextEdit, 2013);

        void transform();

    public:
        explicit XSLTransformDlg(QWidget* parent);
    };
}

XSLTransformDlg::XSLTransformDlg(QWidget* parent) : QDialog(parent) {
    setWindowTitle(QStringLiteral("XSL Transformation settings"));

    auto* browseButton = numbered(new QToolButton, 2012);
    browseButton->setText(QStringLiteral("..."));
    connect(browseButton, &QToolButton::clicked, this, [this]() {
        const QString path = browse(this, QStringLiteral("XML/XSL Files (*.xml *.xsl *.xslt);;All files (*)"));
        if (!path.isEmpty()) _file->setText(path);
    });
    auto* file = new QHBoxLayout;
    file->addWidget(_file);
    file->addWidget(browseButton);

    auto* transformButton = numbered(new QPushButton(QStringLiteral("Transform")), 2014);
    transformButton->setDefault(true);
    connect(transformButton, &QPushButton::clicked, this, [this]() { transform(); });
    _options->setTabChangesFocus(true);
    _options->setMaximumHeight(_options->fontMetrics().lineSpacing() * 5);
    auto* bottom = new QHBoxLayout;
    // Qt port: without the original's "concat('abc','123')", as values are texts and not expressions there either
    bottom->addWidget(wrappedLabel(QStringLiteral("You can enter options using following syntax:\nparam1=123 param2='abc'")), 1);
    bottom->addWidget(transformButton, 0, Qt::AlignBottom);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(file);
    layout->addWidget(wrappedLabel(QStringLiteral("Select either XSL or XML. If active document is XML then select the XSL Stylesheet to use for transformation; if active document is XSL then select XML you want to transform using active XSL.")));
    layout->addWidget(new QLabel(QStringLiteral("Options:")));
    layout->addWidget(_options);
    layout->addLayout(bottom);
    resize(520, sizeHint().height());
}

void XSLTransformDlg::transform() {
    if (_file->text().isEmpty()) {
        Report::_printf_err(L"Cannot continue, missing parameters. Please select a file.");
        return;
    }

    HWND hCurrentEditView = getCurrentHScintilla();
    clearErrors(hCurrentEditView);
    std::unique_ptr<XmlWrapperInterface> wrapper = documentWrapper(hCurrentEditView);

    XSLTransformResultType res;
    if (!wrapper->xslTransform(_file->text().toStdWString(), &res, _options->toPlainText().toStdWString())) {
        displayXMLErrors(wrapper->getLastErrors(), hCurrentEditView, L"Error while XSL transformation");
        return;
    }

    ::SendMessage(nppData._nppHandle, NPPM_MENUCOMMAND, 0, IDM_FILE_NEW);
    const int command = encodingCommand(res.encoding);
    ::SendMessage(nppData._nppHandle, NPPM_MENUCOMMAND, 0, command ? command : IDM_FORMAT_AS_UTF_8);
    ::SendMessage(getCurrentHScintilla(), SCI_SETTEXT, 0, reinterpret_cast<LPARAM>(res.data.c_str()));
}

void showXSLTransformDlg() {
    static QPointer<XSLTransformDlg> dialog;
    if (!dialog) dialog = new XSLTransformDlg(nppData._nppHandle);
    showDialog(dialog);
}

///////////////////////////////////////////////////////////////////////////////
// Schema

bool askForSchema(const std::wstring& rootElement, std::wstring& schema, std::wstring& validationNamespace) {
    // They are kept until the next time
    static QString lastFile, lastNamespace;

    QDialog dialog(nppData._nppHandle);
    dialog.setWindowTitle(QStringLiteral("Select file..."));

    auto* file = numbered(new QLineEdit(lastFile), 2007);
    auto* ns = numbered(new QLineEdit(lastNamespace), 2031);
    auto* sample = numbered(new QPlainTextEdit(QStringLiteral("Please select a XML schema file")), 2009);
    sample->setReadOnly(true);
    sample->setLineWrapMode(QPlainTextEdit::NoWrap);
    sample->setMaximumHeight(sample->fontMetrics().lineSpacing() * 5 + 20);

    // The file's namespace, and how to name the file in the document
    const auto showSchema = [&](const QString& path) {
        QFile schemaFile(path);
        if (rootElement.empty() || !schemaFile.open(QIODevice::ReadOnly)) return;
        // As UTF-8, which nearly all schemas are in
        const QByteArray content = schemaFile.readAll();
        LibXml2Wrapper wrapper(content.constData(), content.size());
        const std::vector<XPathResultEntryType> nodes = wrapper.xpathEvaluate(L"/xs:schema/@targetNamespace", L"xmlns:xs=\"http://www.w3.org/2001/XMLSchema\"");
        const QString target = (nodes.size() == 1) ? QString::fromStdWString(nodes.at(0).value) : QString();
        ns->setText(target);
        const QString url = QString::fromUtf8(QUrl::fromLocalFile(path).toEncoded());
        sample->setPlainText(QStringLiteral("<%1\n    xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\"\n    xsi:%2>").arg(QString::fromStdWString(rootElement),
            target.isEmpty() ? QStringLiteral("noNamespaceSchemaLocation=\"%1\"").arg(url) : QStringLiteral("schemaLocation=\"%1 %2\"").arg(target, url)));
    };
    if (!lastFile.isEmpty()) showSchema(lastFile);
    QObject::connect(file, &QLineEdit::textEdited, &dialog, showSchema);

    auto* browseButton = numbered(new QToolButton, 2008);
    browseButton->setText(QStringLiteral("..."));
    QObject::connect(browseButton, &QToolButton::clicked, &dialog, [&]() {
        const QString path = browse(&dialog, QStringLiteral("XML Schema (*.xsd);;All files (*)"));
        if (path.isEmpty()) return;
        file->setText(path);
        showSchema(path);
    });
    auto* fileRow = new QHBoxLayout;
    fileRow->addWidget(file);
    fileRow->addWidget(browseButton);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto enableOk = [&]() { buttons->button(QDialogButtonBox::Ok)->setEnabled(!file->text().isEmpty()); };
    QObject::connect(file, &QLineEdit::textChanged, &dialog, enableOk);
    enableOk();

    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(QStringLiteral("Please select XML schema (XSD):")));
    layout->addLayout(fileRow);
    layout->addWidget(new QLabel(QStringLiteral("Namespace URI:")));
    layout->addWidget(ns);
    layout->addWidget(new QLabel(QStringLiteral("Important:")));
    layout->addWidget(wrappedLabel(QStringLiteral("This dialog box is displayed because default validation schema cannot be found in XML root element. To avoid having to specify the XSD for every validation, please define the default XML schema in your root element using following syntax:")));
    layout->addWidget(sample);
    layout->addWidget(buttons);
    dialog.resize(600, dialog.sizeHint().height());
    if (dialog.exec() != QDialog::Accepted) return false;

    lastFile = file->text();
    lastNamespace = ns->text();
    schema = lastFile.toStdWString();
    validationNamespace = lastNamespace.toStdWString();
    return true;
}
