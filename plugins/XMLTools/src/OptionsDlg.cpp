// The options. Qt port: a tree in place of the original's property grid, with the options that mean something here.
// Those of MSXML and the proxy that do not are left alone in XMLTools.ini.
#include "StdAfx.h"
#include "Dialogs.h"
#include "Report.h"
#include "XMLTools.h"

#include <QApplication>
#include <QBoxLayout>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QTreeWidget>

#include <map>

extern NppData nppData;

void highlightError(size_t num);

namespace {
    enum class Kind { Group, Boolean, Tristate, Integer, Text, Choice, Level };

    struct Option {
        Kind kind;
        const char* name;
        const char* help = "";
        void* value = nullptr;
        std::vector<const char*> choices = {};
        int minimum = 0;
        int maximum = 0;
    };

    const Option optionTable[] = {
        { Kind::Group, "Options" },
        { Kind::Level, "Debug level", "0 = TRACE, 1 = INFO, 2 = WARNINGS, 3 = ERRORS", &config.dbgLevel },
        { Kind::Choice, "Error display mode", "This property let you choose the mode use to report errors.\n- Annotation: make errors display inline. Use Annotations style option below to customize the annotations style.\n- Dialog: make the error display in a scrollable dialog. All errors are display in a single dialog.\n- Alert: display error in a single alert dialog.", &xmltoolsoptions.errorDisplayMode, { "Annotation", "Dialog", "Alert" } },
        { Kind::Integer, "Annotations style", "Error messages style when displayed as annotations.\nUse \"Annotation preview\" button below to display an annotation sample.", &xmltoolsoptions.annotationStyle, {}, 0, 255 },
        { Kind::Integer, "Highlighted annotations style", "Highlighted error messages style when displayed as annotations.\nUse \"Annotation preview\" button below to display an annotation sample.", &xmltoolsoptions.annotationHighlightStyle, {}, 0, 255 },
        { Kind::Integer, "Max displayed errors", "Maximum number of displayed errors. You can allow an infinite number of errors by setting the value `-1`, but be aware that it can slow down the application when XML has many errors.", &xmltoolsoptions.maxErrorsNum, {}, -1, 100000 },
        { Kind::Boolean, "Add node position in XPath", "Additionally shows the nodes position in XPath. When enabled, the XPath of \"<a><b></b><b>Content</b></a>\" will resolve to \"/a/b[2]\" instead of \"/a/b\".", &xmltoolsoptions.printXPathIndex },
        { Kind::Group, "Status bar" },
        { Kind::Boolean, "Display current XPath in statusbar", "When enabled, current XPath is automatically printed in statusbar", &xmltoolsoptions.xpathOnStatusbar },
        { Kind::Text, "Identity attribute names", "Specifies a semi-colon separated list of attributes names which could contain identity values. The values of theses attributes are copied into statusbar xpath value. For instance, if attribute \"id\" is referenced and a tag \"<sample id='hello'>\" is present, the status bar will contain \".../sample[id='hello']/...\".", &xmltoolsoptions.identityAttributes },
        { Kind::Boolean, "Dump attributes name", "Introduce the indentity attributes with their name. When enabled, elements are dumped like \".../sample[id='hello']/...\". When disabled, elements are dumped like \".../sample[hello]/...\".", &xmltoolsoptions.dumpAttributeName },
        { Kind::Group, "XML to Text conversion" },
        { Kind::Boolean, "& / &amp;", "When enabled, & are converted into &amp; (and reverse) when using XML / Text conversion functions", &xmltoolsoptions.convertAmp },
        { Kind::Boolean, "< / &lt;", "When enabled, < are converted into &lt; (and reverse) when using XML / Text conversion functions", &xmltoolsoptions.convertLt },
        { Kind::Boolean, "> / &gt;", "When enabled, > are converted into &gt; (and reverse) when using XML / Text conversion functions", &xmltoolsoptions.convertGt },
        { Kind::Boolean, "\" / &quot;", "When enabled, \" are converted into &quot; (and reverse) when using XML / Text conversion functions", &xmltoolsoptions.convertQuote },
        { Kind::Boolean, "' / &apos;", "When enabled, ' are converted into &apos; (and reverse) when using XML / Text conversion functions", &xmltoolsoptions.convertApos },
        { Kind::Group, "Pretty print options" },
        { Kind::Choice, "Formating engine", "This property let you choose the pretty print and linearize formating engine. Currently, you have choice between:\n- SimpleXml: A fast and low memory engine developped by LetMeSleepAlready (https://github.com/LetMeSleepAlready)\n- QuickXml: A quick and simple engine which focus on conformity\n- StringXml: An engine based on string processing. This engine is more permissive on invalid xml, but very slow on big xml files.", &xmltoolsoptions.formatingEngine, { "SimpleXml", "QuickXml", "StringXml" } },
        { Kind::Boolean, "Auto-close tags", "Enable auto-close tags on pretty print. For instance, when enabled, \"<sample></sample>\" is replaced with \"<sample/>\".", &xmltoolsoptions.ppAutoclose },
        { Kind::Boolean, "Ensure conformity", "Make the prettyprint/linearize engine maintain XML conformity. Whitespace are trimmed and linebreaks are added only if it does not modify the xml structure. Currently only available on QuickXml.", &xmltoolsoptions.ensureConformity },
        { Kind::Integer, "Max indent level", "The max indentation level for pretty print. A zero (0) value means no indentation limit", &xmltoolsoptions.maxIndentLevel, {}, 0, 100000 },
        { Kind::Boolean, "Apply xml:space=\"preserve\"", "Make the formating engine take care of xml:space=\"preserve\" and xml:space=\"default\" declarations. Currently only available on QuickXml.", &xmltoolsoptions.applySpacePreserve },
        { Kind::Group, "libxml2 features" },
        { Kind::Tristate, "Allow document function", "Enables (true) or disables (false) the document() function in XSLT, which lets a stylesheet read other files of this computer. The default is false.", &msxmloptions.allowDocumentFunction },
        { Kind::Integer, "Max element depth", "Limits the element depth of an XML document. A zero (0) value means the limit of libxml2 itself, which is higher with \"Allow huge files\" in the menu.", &msxmloptions.maxElementDepth, {}, 0, 1000000 },
        { Kind::Integer, "Max XML size", "Limits the size of an XML document, in blocks of 1024 characters. A zero (0) or negative value means no limit.", &msxmloptions.maxXMLSize, {}, -1, 2000000 },
        { Kind::Tristate, "Multiple error messages", "Shows all errors that are found in a document (true), or only the first one (false). The default is true.", &msxmloptions.multipleErrorMessages },
        { Kind::Tristate, "Prohibit DTD", "Specifies whether to prohibit (true) or allow (false) a DTD in a document. The default is false.", &msxmloptions.prohibitDTD },
        { Kind::Tristate, "Resolve externals", "Specifies whether the external DTD and entities are also read when only the syntax is checked or an XPath expression is evaluated. \"Prevent XXE\" in the menu goes before this. The default is false.", &msxmloptions.resolveExternals },
        { Kind::Text, "Selection namespaces", "Specifies namespaces that XPath expressions can always use, as a space-separated list of namespace declarations like in XML: xmlns:a='...' xmlns:b='...'", &msxmloptions.selectionNamespace },
        { Kind::Group, "Toolbar" },
        { Kind::Boolean, "Enable toolbar icons", "Enable toolbar icons. All options below are ignored if toolbar is disabled. Change will be applied upon Notepad++ restart.", &xmltoolsoptions.tbEnabled },
        { Kind::Boolean, "Check XML syntax now", "Shows the `Check XML syntax now` icon in toolbar. Change will be applied upon Notepad++ restart.", &xmltoolsoptions.tbCheckXML },
        { Kind::Boolean, "Validate now", "Shows the `Validate now` icon in toolbar. Change will be applied upon Notepad++ restart.", &xmltoolsoptions.tbValidateXML },
        { Kind::Boolean, "First error", "Shows the `First error` icon in toolbar. Change will be applied upon Notepad++ restart.", &xmltoolsoptions.tbFirstError },
        { Kind::Boolean, "Previous error", "Shows the `Previous error` icon in toolbar. Change will be applied upon Notepad++ restart.", &xmltoolsoptions.tbPrevError },
        { Kind::Boolean, "Next error", "Shows the `Next error` icon in toolbar. Change will be applied upon Notepad++ restart.", &xmltoolsoptions.tbNextError },
        { Kind::Boolean, "Last error", "Shows the `Last error` icon in toolbar. Change will be applied upon Notepad++ restart.", &xmltoolsoptions.tbLastError },
        { Kind::Boolean, "Pretty print", "Shows the `Pretty print` icon in toolbar. Change will be applied upon Notepad++ restart.", &xmltoolsoptions.tbPrettyPrint },
        { Kind::Boolean, "Pretty print - indent attributes", "Shows the `Pretty print - indent attributes` icon in toolbar. Change will be applied upon Notepad++ restart.", &xmltoolsoptions.tbPrettyPrintIndentAttr },
        { Kind::Boolean, "Pretty print - indent only", "Shows the `Pretty print - indent only` icon in toolbar. Change will be applied upon Notepad++ restart.", &xmltoolsoptions.tbPrettyPrintIndentOnly },
        { Kind::Boolean, "Linearize", "Shows the `Linearize` icon in toolbar. Change will be applied upon Notepad++ restart.", &xmltoolsoptions.tbLinearize },
        { Kind::Boolean, "Current XML Path", "Shows the `Current XML Path` icon in toolbar. Change will be applied upon Notepad++ restart.", &xmltoolsoptions.tbCurrentXMLPath },
        { Kind::Boolean, "Current XML Path with predicates", "Shows the `Current XML Path with predicates` icon in toolbar. Change will be applied upon Notepad++ restart.", &xmltoolsoptions.tbCurrentXMLPathNS },
        { Kind::Boolean, "Evaluate XPath expression...", "Shows the `Evaluate XPath expression...` icon in toolbar. Change will be applied upon Notepad++ restart.", &xmltoolsoptions.tbEvalXPath },
        { Kind::Boolean, "XSL Transformation...", "Shows the `XSL Transformation...` icon in toolbar. Change will be applied upon Notepad++ restart.", &xmltoolsoptions.tbXSLTransform },
        { Kind::Boolean, "Escape characters in selection", "Shows the `Escape characters in selection` icon in toolbar. Change will be applied upon Notepad++ restart.", &xmltoolsoptions.tbEscape },
        { Kind::Boolean, "Unescape characters in selection", "Shows the `Unescape characters in selection` icon in toolbar. Change will be applied upon Notepad++ restart.", &xmltoolsoptions.tbUnescape },
        { Kind::Boolean, "Comment selection", "Shows the `Comment selection` icon in toolbar. Change will be applied upon Notepad++ restart.", &xmltoolsoptions.tbComment },
        { Kind::Boolean, "Uncomment selection", "Shows the `Uncomment selection` icon in toolbar. Change will be applied upon Notepad++ restart.", &xmltoolsoptions.tbUncomment },
        { Kind::Boolean, "Options...", "Shows the `Options...` icon in toolbar. Change will be applied upon Notepad++ restart.", &xmltoolsoptions.tbOptions },
    };

    class OptionsDlg : public QDialog {
        QTreeWidget* _tree = new QTreeWidget;
        QLabel* _help = new QLabel;
        std::map<const Option*, QWidget*> _editors;

        QWidget* newEditor(const Option& option);
        void apply() const;
        void showAnnotations() const;
        int integerOf(const int* value) const;

    public:
        explicit OptionsDlg(QWidget* parent);
        void done(int result) override;
    };
}

OptionsDlg::OptionsDlg(QWidget* parent) : QDialog(parent) {
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(QStringLiteral("Options"));

    _tree->setProperty("nppId", 2051);
    _tree->setColumnCount(2);
    _tree->setHeaderHidden(true);
    QTreeWidgetItem* group = nullptr;
    for (const Option& option : optionTable) {
        const QString name = QString::fromUtf8(option.name);
        if (option.kind == Kind::Group) {
            group = new QTreeWidgetItem(_tree, { name });
            group->setFirstColumnSpanned(true);
            group->setExpanded(name != u"Toolbar");
            continue;
        }
        const QString help = QString::fromUtf8(option.help);
        auto* item = new QTreeWidgetItem(group, { name });
        item->setData(0, Qt::UserRole, help);
        QWidget* editor = newEditor(option);
        editor->setObjectName(name);
        editor->setAccessibleName(name);
        _editors[&option] = editor;
        _tree->setItemWidget(item, 1, editor);
    }
    _tree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);

    _help->setWordWrap(true);
    _help->setTextFormat(Qt::PlainText);
    _help->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    _help->setMinimumHeight(_help->fontMetrics().lineSpacing() * 8);
    connect(_tree, &QTreeWidget::currentItemChanged, this, [this](const QTreeWidgetItem* item) {
        _help->setText(item ? item->data(0, Qt::UserRole).toString() : QString());
    });
    // An editor that is used shows its help as well
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, const QWidget* now) {
        for (QTreeWidgetItemIterator it(_tree); *it; ++it) {
            const QWidget* editor = _tree->itemWidget(*it, 1);
            if (editor && now && (editor == now || editor->isAncestorOf(now))) _tree->setCurrentItem(*it);
        }
    });

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto* preview = new QPushButton(QStringLiteral("Annotation preview"));
    preview->setProperty("nppId", 2039);
    preview->setAutoDefault(false);
    buttons->addButton(preview, QDialogButtonBox::ActionRole);
    connect(preview, &QPushButton::clicked, this, [this]() { showAnnotations(); });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(_tree, 1);
    layout->addWidget(_help);
    layout->addWidget(buttons);
    resize(620, 640);
}

QWidget* OptionsDlg::newEditor(const Option& option) {
    switch (option.kind) {
        case Kind::Boolean: {
            auto* editor = new QCheckBox;
            editor->setChecked(*static_cast<const bool*>(option.value));
            return editor;
        }
        case Kind::Tristate: {
            auto* editor = new QComboBox;
            editor->addItems({ QStringLiteral("Default"), QStringLiteral("False"), QStringLiteral("True") });
            const int value = *static_cast<const int*>(option.value);
            editor->setCurrentIndex(value < 0 ? 0 : (value == 0 ? 1 : 2));
            return editor;
        }
        case Kind::Level: {
            auto* editor = new QSpinBox;
            editor->setRange(0, 3);
            editor->setValue(static_cast<int>(*static_cast<const DBG_LEVEL*>(option.value)));
            return editor;
        }
        case Kind::Integer: {
            auto* editor = new QSpinBox;
            editor->setRange(option.minimum, option.maximum);
            editor->setValue(*static_cast<const int*>(option.value));
            return editor;
        }
        case Kind::Choice: {
            auto* editor = new QComboBox;
            for (const char* choice : option.choices) editor->addItem(QString::fromUtf8(choice));
            editor->setCurrentText(QString::fromStdWString(*static_cast<const std::wstring*>(option.value)));
            return editor;
        }
        default: return new QLineEdit(QString::fromStdWString(*static_cast<const std::wstring*>(option.value)));
    }
}

void OptionsDlg::apply() const {
    for (const auto& [option, editor] : _editors) {
        switch (option->kind) {
            case Kind::Boolean: *static_cast<bool*>(option->value) = static_cast<const QCheckBox*>(editor)->isChecked(); break;
            case Kind::Tristate: *static_cast<int*>(option->value) = static_cast<const QComboBox*>(editor)->currentIndex() - 1; break;
            case Kind::Level: *static_cast<DBG_LEVEL*>(option->value) = static_cast<DBG_LEVEL>(static_cast<const QSpinBox*>(editor)->value()); break;
            case Kind::Integer: *static_cast<int*>(option->value) = static_cast<const QSpinBox*>(editor)->value(); break;
            case Kind::Choice: *static_cast<std::wstring*>(option->value) = static_cast<const QComboBox*>(editor)->currentText().toStdWString(); break;
            default: *static_cast<std::wstring*>(option->value) = static_cast<const QLineEdit*>(editor)->text().toStdWString(); break;
        }
    }
}

int OptionsDlg::integerOf(const int* value) const {
    for (const auto& [option, editor] : _editors) {
        if (option->value == value) return static_cast<const QSpinBox*>(editor)->value();
    }
    return *value;
}

// Annotations of all styles, below the current line of the document
void OptionsDlg::showAnnotations() const {
    const std::wstring prevStatus = xmltoolsoptions.errorDisplayMode;
    const int prevStyle = xmltoolsoptions.annotationStyle;
    const int prevHighlightStyle = xmltoolsoptions.annotationHighlightStyle;
    const int prevMaxErrorsNum = xmltoolsoptions.maxErrorsNum;

    xmltoolsoptions.errorDisplayMode = L"Annotation";
    xmltoolsoptions.annotationStyle = integerOf(&xmltoolsoptions.annotationStyle);
    xmltoolsoptions.annotationHighlightStyle = integerOf(&xmltoolsoptions.annotationHighlightStyle);
    xmltoolsoptions.maxErrorsNum = -1;

    clearErrors(NULL, true);
    registerError(displayXMLError(L"This is an annotation example."));
    registerError(displayXMLError(L"This is an highlighted annotation example."));

    for (int i = 0; i < 64; ++i) {
        xmltoolsoptions.annotationStyle = i;
        registerError(displayXMLError(Report::str_format(L"Example of annotation style #%d", i)));
    }

    highlightError(1);

    xmltoolsoptions.errorDisplayMode = prevStatus;
    xmltoolsoptions.annotationStyle = prevStyle;
    xmltoolsoptions.annotationHighlightStyle = prevHighlightStyle;
    xmltoolsoptions.maxErrorsNum = prevMaxErrorsNum;
}

void OptionsDlg::done(int result) {
    clearErrors(NULL, true); // the preview
    if (result == QDialog::Accepted) {
        apply();
        savePluginParams();
    }
    QDialog::done(result);
}

void optionsDlg() {
    dbgln("optionsDlg()");

    static QPointer<OptionsDlg> dialog;
    if (!dialog) dialog = new OptionsDlg(nppData._nppHandle);
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}
