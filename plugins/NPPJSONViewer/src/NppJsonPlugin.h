#pragma once

#include <string>
#include <memory>

#include "Define.h"
#include "Notepad_plus_msgs.h"
#include "ShortcutCommand.h"
#include "JsonViewDlg.h"


class NppJsonPlugin
{
public:
    NppJsonPlugin();
    ~NppJsonPlugin() = default;

    void PluginCleanup();

    // Notepad++ APIs to be implemented
    void SetInfo(const NppData& nppData);

    const TCHAR* GetPluginName() const;

    FuncItem* GetFuncsArray(int* nbF);

    void ProcessNotification(const SCNotification* notifyCode);

    LRESULT MessageProc(UINT msg, WPARAM wParam, LPARAM lParam);

    BOOL IsUnicode();

private:
    class Callback
    {
        friend class NppJsonPlugin;
        inline static NppJsonPlugin* m_pNppJsonPlugin = nullptr;

    public:
        Callback()  = default;
        ~Callback() = default;

        static void ShowJsonDlg()
        {
            m_pNppJsonPlugin->ShowJsonDlg();
        }
        static void FormatJson()
        {
            m_pNppJsonPlugin->FormatJson();
        }
        static void FormatJsonLines()
        {
            m_pNppJsonPlugin->FormatJsonLines();
        }
        static void CompressJson()
        {
            m_pNppJsonPlugin->CompressJson();
        }
        static void SortJsonByKey()
        {
            m_pNppJsonPlugin->SortJsonByKey();
        }
        static void OpenSettingDlg()
        {
            m_pNppJsonPlugin->OpenSettingDlg();
        }
        static void ShowAboutDlg()
        {
            m_pNppJsonPlugin->ShowAboutDlg();
        }
    };

    void SetMenuIcon();
    void InitCommandMenu();
    void InitConfigPath();

    void ConstructJsonDlg();
    void ConstructSetting();

    void ShowJsonDlg();
    void FormatJson();
    void FormatJsonLines();
    void CompressJson();
    void SortJsonByKey();
    void OpenSettingDlg();
    void ShowAboutDlg();

private:
    QIcon                        m_toolbarIcon;
    QPixmap                      m_toolbarBmp;
    ShortcutCommand              m_shortcutCommands;
    NppData                      m_NppData = {};
    std::wstring                 m_configPath;
    bool                         m_bAboutToClose = false;
    bool                         m_bNppReady     = false;
    std::unique_ptr<JsonViewDlg> m_pJsonViewDlg  = nullptr;
    std::shared_ptr<Setting>     m_pSetting      = nullptr;
};
