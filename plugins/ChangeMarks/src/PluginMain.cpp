// The plugin as Notepad++ sees it: its name, its menu and the notifications. See ../README.md.

#include <cwchar>
#include <iterator>
#include <memory>

#include "keys.h"

#include "Marks.h"

namespace npp
{
	NppData data;
}

namespace
{
	using changes::Marks;

	std::unique_ptr<Marks> marks; // once Notepad++ is ready
	QSet<UINT_PTR> restored; // documents that were loaded before that with changes

	template <void (Marks::*command)()>
	void run()
	{
		if (marks)
			(marks.get()->*command)();
	}

	template <Marks::Option option>
	void toggle()
	{
		if (marks)
			marks->toggle(option);
	}

	struct MenuItem
	{
		const wchar_t* name;
		PFUNCPLUGINCMD function;
		ShortcutKey key; // none without a key
	};

	// The first ones in the order of Marks::Option
	MenuItem menuItems[] = {
		{ L"Show Changes in the Margin", toggle<Marks::shownOption>, {} },
		{ L"Compare with the Last Git Commit", toggle<Marks::gitOption>, {} },
		{ L"Hide the Margin of Change History", toggle<Marks::ownOption>, {} },
		{ nullptr, nullptr, {} },
		{ L"Next Change", run<&Marks::next>, { false, true, false, VK_F3 } },
		{ L"Previous Change", run<&Marks::previous>, { false, true, true, VK_F3 } },
		{ L"Show Previous Text", run<&Marks::showPrevious>, {} },
		{ L"Revert Change", run<&Marks::revert>, {} },
		{ L"Clear Marks of a File without Git", run<&Marks::clear>, {} } };
	constexpr int commandCount = std::size(menuItems);
	FuncItem funcItems[commandCount];
}

extern "C"
{
	NPP_PLUGIN_EXPORT void setInfo(NppData data)
	{
		npp::data = data;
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
		return L"Change Marks";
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
				marks = std::make_unique<Marks>([](Marks::Option option, bool isChosen)
				{
					::SendMessage(npp::data._nppHandle, NPPM_SETMENUITEMCHECK, static_cast<WPARAM>(funcItems[option]._cmdID), isChosen);
				}, restored);
				marks->start();
				break;
			case NPPN_SHUTDOWN:
				marks.reset();
				break;
			case NPPN_SNAPSHOTDIRTYFILELOADED:
				if (!marks)
				{
					restored.insert(notification->nmhdr.idFrom);
					break;
				}
				[[fallthrough]];
			default:
				if (marks)
					marks->handleNotification(*notification);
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
