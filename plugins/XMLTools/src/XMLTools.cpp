// XMLTools.cpp : Defines the initialization routines for the DLL.
//

// notepad++
#include "StdAfx.h"
#include "Config.h"
#include "XMLTools.h"
#include "PluginInterface.h"
#include "nppHelpers.h"

#include "nppMenu.h"
#include "Dialogs.h"
#include "Report.h"

#include <QApplication>
#include <QIcon>
#include <QKeyEvent>
#include <QPixmap>
#include <QTimer>

// This is the name which will be displayed in Plugins Menu
const wchar_t PLUGIN_NAME[] = L"XML Tools";
extern std::vector<FuncItem> nppMenu;

///////////////////////////////////////////////////////////////////////////////

NppData nppData;

// Here're the declaration my functions ///////////////////////////////////////
void initMenu();

bool hasCurrentDocAnnotations();
void autoXMLCheck();
void autoValidation();
void closeXMLTag();
LangType setAutoXMLType(bool force = false);

int performXMLCheck(int informIfNoError);
void initializePlugin();
void savePluginParams();

void clearBufferAnnnotation();
void deleteAnnotations();

/////////////////////////////////////////////////////////////////////////////

void initializePlugin() {

  dbgln("XML Tools plugin");
  dbg("version "); dbg(XMLTOOLS_VERSION_NUMBER); dbg(" "); dbgln(XMLTOOLS_VERSION_STATUS);

  dbgln("initializePlugin()");
  /*
  dbg("Get plugin home dir... ");
  ::SendMessage(nppData._nppHandle, NPPM_GETPLUGINHOMEPATH, MAX_PATH, (LPARAM)pluginHomePath);
  PathAppend(pluginHomePath, L"\\XMLTools");
  dbgln(pluginHomePath);
  */
  dbg("Get plugin config dir... ");
  wchar_t pluginConfigPath[MAX_PATH] = { 0 };
  ::SendMessage(nppData._nppHandle, NPPM_GETPLUGINSCONFIGDIR, MAX_PATH, (LPARAM)pluginConfigPath);
  dbgln(pluginConfigPath);

  dbgln ("Reading configuration... ", DBG_LEVEL::DBG_INFO);
  config.Read(pluginConfigPath);

  initMenu();

  dbgln("Initialization finished.", DBG_LEVEL::DBG_INFO);
}

void savePluginParams() {
  dbgln("savePluginParams()");
  config.Write();
}

// Qt port: Escape anywhere in Notepad++ takes the errors away, for which the original has a keyboard hook
class EscapeFilter : public QObject {
public:
  using QObject::QObject;

protected:
  bool eventFilter(QObject* object, QEvent* event) override {
    if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
      clearErrors();
    }
    return QObject::eventFilter(object, event);
  }
};

EscapeFilter* escapeFilter = NULL;

// Qt port: the original has these lines once for each icon
static void addToolbarIcon(bool isShown, int menuitem, const char* name) {
    if (!isShown) return;

    const QString path = QStringLiteral(":/XMLTools/") + QString::fromLatin1(name);
    QIcon icon(path + QStringLiteral(".ico"));
    QIcon iconDarkMode(path + QStringLiteral("_DM.ico"));
    QPixmap bitmap = icon.pixmap(16);

    toolbarIconsWithDarkMode icons{};
    icons.hToolbarBmp = &bitmap;
    icons.hToolbarIcon = &icon;
    icons.hToolbarIconDarkMode = &iconDarkMode;
    ::SendMessage(nppData._nppHandle, NPPM_ADDTOOLBARICON_FORDARKMODE, nppMenu[menuitem]._cmdID, (LPARAM)&icons);
}

void onToolBarReady() {
    if (xmltoolsoptions.tbEnabled) {
        addToolbarIcon(xmltoolsoptions.tbCheckXML, menuitems.menuitemCheckXML, "CheckXml");
        addToolbarIcon(xmltoolsoptions.tbValidateXML, menuitems.menuitemValidateXML, "ValidateXml");
        addToolbarIcon(xmltoolsoptions.tbFirstError, menuitems.menuitemFirstError, "First");
        addToolbarIcon(xmltoolsoptions.tbPrevError, menuitems.menuitemPreviousError, "Previous");
        addToolbarIcon(xmltoolsoptions.tbNextError, menuitems.menuitemNextError, "Next");
        addToolbarIcon(xmltoolsoptions.tbLastError, menuitems.menuitemLastError, "Last");
        addToolbarIcon(xmltoolsoptions.tbPrettyPrint, menuitems.menuitemPrettyPrint, "PrettyPrint");
        addToolbarIcon(xmltoolsoptions.tbPrettyPrintIndentAttr, menuitems.menuitemPrettyPrintIndentAttr, "PrettyPrintAttr");
        addToolbarIcon(xmltoolsoptions.tbPrettyPrintIndentOnly, menuitems.menuitemPrettyPrintIndentOnly, "PrettyPrintIndentOnly");
        addToolbarIcon(xmltoolsoptions.tbLinearize, menuitems.menuitemLinearize, "Linearize");
        addToolbarIcon(xmltoolsoptions.tbCurrentXMLPath, menuitems.menuitemCurrentXMLPath, "CurrentXPath");
        addToolbarIcon(xmltoolsoptions.tbCurrentXMLPathNS, menuitems.menuitemCurrentXMLPathNS, "CurrentXPathNS");
        addToolbarIcon(xmltoolsoptions.tbEvalXPath, menuitems.menuitemEvalXPath, "EvaluateXPath");
        addToolbarIcon(xmltoolsoptions.tbXSLTransform, menuitems.menuitemXSLTransform, "XslTransform");
        addToolbarIcon(xmltoolsoptions.tbEscape, menuitems.menuitemEscape, "EscapeXml");
        addToolbarIcon(xmltoolsoptions.tbUnescape, menuitems.menuitemUnescape, "UnescapeXml");
        addToolbarIcon(xmltoolsoptions.tbComment, menuitems.menuitemComment, "Comment");
        addToolbarIcon(xmltoolsoptions.tbUncomment, menuitems.menuitemUncomment, "Uncomment");
        addToolbarIcon(xmltoolsoptions.tbOptions, menuitems.menuitemOptions, "Options");
    }
}

/*
 *--------------------------------------------------
 * The 4 extern functions are mandatory
 * They will be called by Notepad++ plugins system
 *--------------------------------------------------
*/

// The setInfo function gets the needed infos from Notepad++ plugins system
extern "C" __declspec(dllexport) void setInfo(NppData notpadPlusData) {
  nppData = notpadPlusData;

  initializePlugin();
}

// The getName function tells Notepad++ plugins system its name
extern "C" __declspec(dllexport) const TCHAR* getName() {
  return PLUGIN_NAME;
}

// The getFuncsArray function gives Notepad++ plugins system the pointer FuncItem Array
// and the size of this array (the number of functions)
extern "C" __declspec(dllexport) FuncItem * getFuncsArray(int *nbF) {
    
    *nbF = static_cast<int>(nppMenu.size());
    return &nppMenu[0];
}

// For v.3.3 compatibility
extern "C" __declspec(dllexport) LRESULT messageProc(UINT Message, WPARAM wParam, LPARAM lParam) {
  return TRUE;
}

// If you don't need get the notification from Notepad++, just let it be empty.
extern "C" __declspec(dllexport) void beNotified(SCNotification *notifyCode) {
  switch (notifyCode->nmhdr.code) {
    case NPPN_READY: {
      dbgln("NPP Event: NPPN_READY");
      if (!escapeFilter) {
        escapeFilter = new EscapeFilter();
        qApp->installEventFilter(escapeFilter);
      }
      break;
    }
    case NPPN_FILEBEFORESAVE: {
      dbgln("NPP Event: NPPN_FILEBEFORESAVE");
      LangType docType;
      ::SendMessage(nppData._nppHandle, NPPM_GETCURRENTLANGTYPE, 0, (LPARAM)&docType);
      if (docType == LangType::L_XML) {
        // comme la validation XSD effectue également un check de syntaxe, on n'exécute
        // le autoXMLCheck() que si doValidation est FALSE et doCheckXML est TRUE.
        if (config.doValidation) autoValidation();
        else if (config.doCheckXML) autoXMLCheck();
      }
      break;
    }
    case SCN_CHARADDED: {
      dbgln("NPP Event: SCN_CHARADDED");
      LangType docType = setAutoXMLType();
      if (docType == LangType::L_XML) {
        // remarque: le closeXMLTag doit s'exécuter avant les autres
        if (config.doCloseTag && notifyCode->ch == '>') {
          closeXMLTag();
        }
        //if (doAutoIndent && lastChar == '\n') tagAutoIndent();
        //if (doAttrAutoComplete && lastChar == '"') attributeAutoComplete();
      }
      break;
    }
    case SCN_MODIFIED: {
      // Qt port: the type also tells who made the change, so the original's comparison is never true. The annotations are
      // cleared when the editor is done with the change.
      if ((notifyCode->modificationType & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT)) && hasCurrentDocAnnotations()) {
        dbgln(Report::str_format("NPP Event: SCN_MODIFIED [%d]", notifyCode->modificationType).c_str());
        QTimer::singleShot(0, qApp, []() { clearErrors(); });
      }
      break;
    }
    case SCN_UPDATEUI: {
        dbgln("NPP Event: SCN_UPDATEUI");
        if (xmltoolsoptions.xpathOnStatusbar) {
          LangType docType = setAutoXMLType();
          if (docType == LangType::L_XML) {
            printCurrentXPathInStatusbar();
          }
        }
        break;
    }
    case NPPN_FILEOPENED: {
      dbgln("NPP Event: NPPN_FILEOPENED");
      TCHAR filename[MAX_PATH] = { 0 };
      ::SendMessage(nppData._nppHandle, NPPM_GETFULLPATHFROMBUFFERID, notifyCode->nmhdr.idFrom, reinterpret_cast<LPARAM>(filename));
      dbg("  bufferID: "); dbgln(std::to_string(static_cast<unsigned long long>(notifyCode->nmhdr.idFrom)).c_str());
      dbg("  filename: "); dbgln(filename);
      break;
    }
    case NPPN_BUFFERACTIVATED: {
      dbgln("NPP Event: NPPN_BUFFERACTIVATED");
      setAutoXMLType();
      break;
    }
    case NPPN_FILEBEFORECLOSE: {
        clearBufferAnnnotation();
        break;
    }
    case NPPN_TBMODIFICATION: {
      onToolBarReady();
      break;
    }
    case NPPN_SHUTDOWN: {
      delete escapeFilter;
      escapeFilter = NULL;

      deleteAnnotations();

      savePluginParams();
      detroyDebugDlg();
      break;
    }
    default: {
      //dbg("NPP Event: "); dbgln(std::to_string(notifyCode->nmhdr.code).c_str());
    }
  }
}



#ifdef UNICODE
  extern "C" __declspec(dllexport) BOOL isUnicode() {
    return TRUE;
  }
#endif //UNICODE
