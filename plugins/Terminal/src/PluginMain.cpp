// The plugin as Notepad++ sees it: its name, its menu and the notifications. See ../README.md.

#include <QPointer>

#include <cwchar>
#include <iterator>

#include "keys.h"

#include "Npp.h"
#include "TerminalPanel.h"

namespace
{
	using terminal::TerminalPanel;
	using terminal::TerminalView;

	enum Command
	{
		toggleCommand, newCommand, splitRightCommand, splitDownCommand, closeCommand, terminalSeparator,
		folderCommand, sendCommand, documentSeparator,
		settingsCommand,
		commandCount
	};
	FuncItem funcItems[commandCount];
	ShortcutKey toggleKey{ true, false, true, VK_Y }; // Ctrl+Shift+Y, as Ctrl+` is NppExec's

	QPointer<TerminalPanel> panel; // Notepad++'s, once it is docked
	bool isReady = false;

	TerminalPanel& thePanel()
	{
		if (!panel)
		{
			panel = new TerminalPanel;
			panel->dock(toggleCommand, funcItems[toggleCommand]._cmdID);
			if (isReady)
				panel->setReady();
		}
		return *panel;
	}

	void toggle() { thePanel().toggle(); }

	void addTerminal()
	{
		TerminalPanel& shown = thePanel();
		TerminalView* before = shown.current();
		shown.showTerminal();
		if (before) // or else this was the first
			shown.addTab(before->workingDirectory());
	}

	void splitRight() { thePanel().split(Qt::Horizontal); }
	void splitDown() { thePanel().split(Qt::Vertical); }

	void close()
	{
		if (panel)
			panel->closeCurrent();
	}

	// In the terminal that is there, if its shell waits for a command, or else in a new one
	void goToDocumentFolder()
	{
		const QString folder = npp::documentFolder();
		if (folder.isEmpty())
			return;
		TerminalPanel& shown = thePanel();
		const bool hadTerminal = shown.current() != nullptr;
		shown.setShownWithoutShell();
		if (!hadTerminal)
			shown.addTab(folder);
		else if (shown.current()->workingDirectory() != folder && !shown.current()->goToFolder(folder))
			shown.addTab(folder);
		else
			shown.current()->setFocus();
	}

	void sendSelection()
	{
		const QString text = npp::selectedText();
		if (text.trimmed().isEmpty())
			return;
		thePanel().showTerminal();
		if (TerminalView* terminal = thePanel().current())
			terminal->run(text);
	}

	void editSettings() { thePanel().editSettings(); }

	struct MenuItem
	{
		const wchar_t* name;
		PFUNCPLUGINCMD function;
	};
	const MenuItem menuItems[] = {
		{ L"Terminal", toggle },
		{ L"New Terminal", addTerminal },
		{ L"Split Right", splitRight },
		{ L"Split Down", splitDown },
		{ L"Close Terminal", close },
		{ nullptr, nullptr },
		{ L"Go to the Document's Folder", goToDocumentFolder },
		{ L"Run Selection or Line in Terminal", sendSelection },
		{ nullptr, nullptr },
		{ L"Settings...", editSettings } };
	static_assert(std::size(menuItems) == commandCount);
}

extern "C"
{
	NPP_PLUGIN_EXPORT void setInfo(NppData data)
	{
		npp::setData(data);
		for (int i = 0; i < commandCount; ++i)
		{
			if (menuItems[i].name)
				std::wcsncpy(funcItems[i]._itemName, menuItems[i].name, menuItemSize - 1);
			funcItems[i]._pFunc = menuItems[i].function;
		}
		funcItems[toggleCommand]._pShKey = &toggleKey;
	}

	NPP_PLUGIN_EXPORT const wchar_t* getName()
	{
		return L"Terminal";
	}

	NPP_PLUGIN_EXPORT FuncItem* getFuncsArray(int* count)
	{
		*count = commandCount;
		return funcItems;
	}

	NPP_PLUGIN_EXPORT void beNotified(SCNotification* notification)
	{
		switch (notification->nmhdr.code)
		{
			case NPPN_READY:
				isReady = true;
				if (panel)
					panel->setReady();
				break;
			case NPPN_WORDSTYLESUPDATED:
			case NPPN_DARKMODECHANGED:
				if (panel)
					panel->applyTheme();
				break;
			case NPPN_SHUTDOWN:
				if (panel)
					panel->shutDown();
				break;
			default:
				break;
		}
	}

	NPP_PLUGIN_EXPORT LRESULT messageProc(UINT, WPARAM, LPARAM)
	{
		return TRUE;
	}

	NPP_PLUGIN_EXPORT BOOL isUnicode()
	{
		return TRUE;
	}
}
