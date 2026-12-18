// The plugin as Notepad++ sees it: its name, its menu and the notifications. See ../README.md.

#include <cwchar>
#include <iterator>
#include <memory>

#include "keys.h"

#include "Ide.h"
#include "Npp.h"

namespace
{
	using golang::Ide;

	std::unique_ptr<Ide> ide;

	Ide& theIde();

	template <void (Ide::*command)()>
	void run()
	{
		(theIde().*command)();
	}

	struct MenuItem
	{
		const wchar_t* name;
		PFUNCPLUGINCMD function;
		ShortcutKey key; // none without a key
	};

	constexpr ShortcutKey plain(UCHAR key) { return { false, false, false, key }; }
	constexpr ShortcutKey shift(UCHAR key) { return { false, false, true, key }; }
	constexpr ShortcutKey ctrl(UCHAR key) { return { true, false, false, key }; }
	constexpr ShortcutKey alt(UCHAR key) { return { false, true, false, key }; }
	constexpr ShortcutKey ctrlShift(UCHAR key) { return { true, false, true, key }; }

	// The keys are GoLand's where Notepad++ has not given them another meaning
	MenuItem menuItems[] = {
		{ L"Golang Panel", run<&Ide::togglePanel>, {} }, // the first, as theIde() names it by its place
		{ nullptr, nullptr, {} },
		{ L"Run", run<&Ide::run>, shift(VK_F10) },
		{ L"Debug", run<&Ide::debug>, shift(VK_F9) },
		{ L"Stop", run<&Ide::stop>, ctrlShift(VK_F2) },
		{ L"Build", run<&Ide::build>, ctrl(VK_F9) },
		{ L"Run with Coverage", run<&Ide::runWithCoverage>, {} },
		{ L"Profile...", run<&Ide::profile>, {} },
		{ L"Edit Configurations...", run<&Ide::editConfigurations>, {} },
		{ nullptr, nullptr, {} },
		{ L"Run Test at Caret", run<&Ide::runTestAtCaret>, ctrlShift(VK_F10) },
		{ L"Debug Test at Caret", run<&Ide::debugTestAtCaret>, ctrlShift(VK_F9) },
		{ L"Test Package", run<&Ide::testPackage>, {} },
		{ L"Test Project", run<&Ide::testProject>, {} },
		{ L"Test Project with Coverage", run<&Ide::coverTests>, {} },
		{ nullptr, nullptr, {} },
		{ L"Toggle Breakpoint", run<&Ide::toggleBreakpoint>, ctrl(VK_F8) },
		{ L"Edit Breakpoint...", run<&Ide::editBreakpointAtCaret>, ctrlShift(VK_F8) },
		{ L"Resume", run<&Ide::resume>, plain(VK_F9) },
		{ L"Pause", run<&Ide::pause>, {} },
		{ L"Step Over (F8 while debugging)", run<&Ide::stepOver>, {} },
		{ L"Step Into (F7 while debugging)", run<&Ide::stepInto>, {} },
		{ L"Step Out", run<&Ide::stepOut>, shift(VK_F8) },
		{ L"Run to Caret", run<&Ide::runToCaret>, alt(VK_F9) },
		{ L"Evaluate Expression...", run<&Ide::evaluate>, alt(VK_F8) },
		{ L"Watch Expression", run<&Ide::watch>, {} },
		{ L"Debug a Running Program...", run<&Ide::attach>, {} },
		{ L"Open a Core Dump...", run<&Ide::openCore>, {} },
		{ nullptr, nullptr, {} },
		{ L"Inspect Code", run<&Ide::inspect>, {} },
		{ L"Go Tools...", run<&Ide::showTools>, {} },
		{ nullptr, nullptr, {} },
		{ L"Settings...", run<&Ide::editSettings>, {} } };
	constexpr int commandCount = std::size(menuItems);

	FuncItem funcItems[commandCount];

	// Notepad++ may run the command that shows the panel before it is ready
	Ide& theIde()
	{
		if (!ide)
			ide = std::make_unique<Ide>(0, [](int index) { return funcItems[index]._cmdID; });
		return *ide;
	}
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
			funcItems[i]._pShKey = menuItems[i].key._key ? &menuItems[i].key : nullptr;
		}
	}

	NPP_PLUGIN_EXPORT const wchar_t* getName()
	{
		return L"Golang";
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
				theIde().start();
				break;
			case NPPN_SHUTDOWN:
				if (ide)
					ide->shutDown();
				ide.reset();
				break;
			default:
				if (ide)
					ide->handleNotification(*notification);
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
