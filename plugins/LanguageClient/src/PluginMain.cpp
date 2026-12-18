// The plugin as Notepad++ sees it: its name, its menu and the notifications. See ../README.md.

#include <cwchar>
#include <iterator>
#include <memory>

#include "keys.h"

#include "Client.h"
#include "Protocol.h"

namespace
{
	std::unique_ptr<lsp::Client> client;

	int commandId(int index);

	enum Command
	{
		openProjectCommand, closeProjectCommand, projectSeparator,
		locateCommand, documentSymbolsCommand, projectSymbolsCommand, locatorSeparator,
		definitionCommand, declarationCommand, typeDefinitionCommand, implementationCommand, backCommand, forwardCommand, navigationSeparator,
		completeCommand, signatureCommand, hoverCommand, informationSeparator,
		referencesCommand, callHierarchyCommand, typeHierarchyCommand, searchSeparator,
		renameCommand, codeActionsCommand, formatDocumentCommand, formatSelectionCommand, changeSeparator,
		projectPanelCommand, outlinePanelCommand, resultsPanelCommand, panelSeparator,
		restartCommand, settingsCommand,
		commandCount
	};

	// Notepad++ may run the commands that show panels before it is ready
	lsp::Client& theClient()
	{
		if (!client)
			client = std::make_unique<lsp::Client>(projectPanelCommand, outlinePanelCommand, resultsPanelCommand, commandId);
		return *client;
	}

	template <void (lsp::Client::*command)()>
	void run()
	{
		(theClient().*command)();
	}

	struct MenuItem
	{
		const wchar_t* name;
		PFUNCPLUGINCMD function;
		ShortcutKey key; // none without a key
	};

	constexpr ShortcutKey ctrlAltKey(UCHAR key) { return { true, true, false, key }; }
	constexpr ShortcutKey ctrlShiftKey(UCHAR key) { return { true, false, true, key }; }
	constexpr ShortcutKey altKey(UCHAR key) { return { false, true, false, key }; }
	constexpr ShortcutKey shiftKey(UCHAR key) { return { false, false, true, key }; }

	// In the order of Command
	MenuItem menuItems[] = {
		{ L"Open Folder as Project...", run<&lsp::Client::openProject>, {} },
		{ L"Close Project", run<&lsp::Client::closeProject>, {} },
		{ nullptr, nullptr, {} },
		{ L"Locate File...", []() { theClient().locate(QString()); }, ctrlAltKey(VK_K) },
		{ L"Symbols in Document...", []() { theClient().locate(QStringLiteral(".")); }, ctrlShiftKey(VK_O) },
		{ L"Symbols in Project...", []() { theClient().locate(QStringLiteral(":")); }, ctrlAltKey(VK_O) },
		{ nullptr, nullptr, {} },
		{ L"Go to Definition", run<&lsp::Client::goToDefinition>, altKey(VK_F12) },
		{ L"Go to Declaration", run<&lsp::Client::goToDeclaration>, {} },
		{ L"Go to Type Definition", run<&lsp::Client::goToTypeDefinition>, {} },
		{ L"Go to Implementation", run<&lsp::Client::goToImplementation>, {} },
		{ L"Go Back", run<&lsp::Client::goBack>, altKey(VK_LEFT) },
		{ L"Go Forward", run<&lsp::Client::goForward>, altKey(VK_RIGHT) },
		{ nullptr, nullptr, {} },
		{ L"Complete Code", run<&lsp::Client::complete>, {} },
		{ L"Show Function Hint", run<&lsp::Client::showSignature>, {} },
		{ L"Show Symbol and Problems", run<&lsp::Client::showHoverAtCaret>, {} },
		{ nullptr, nullptr, {} },
		{ L"Find References", run<&lsp::Client::findReferences>, shiftKey(VK_F12) },
		{ L"Call Hierarchy", run<&lsp::Client::showCallHierarchy>, {} },
		{ L"Type Hierarchy", run<&lsp::Client::showTypeHierarchy>, {} },
		{ nullptr, nullptr, {} },
		{ L"Rename Symbol...", run<&lsp::Client::renameSymbol>, ctrlShiftKey(VK_N) },
		{ L"Code Actions...", run<&lsp::Client::showCodeActions>, altKey(VK_RETURN) },
		{ L"Format Document", run<&lsp::Client::formatDocument>, ctrlShiftKey(VK_I) },
		{ L"Format Selection", run<&lsp::Client::formatSelection>, {} },
		{ nullptr, nullptr, {} },
		{ L"Project Panel", run<&lsp::Client::toggleProjectPanel>, {} },
		{ L"Outline Panel", run<&lsp::Client::toggleOutlinePanel>, {} },
		{ L"Results Panel", run<&lsp::Client::toggleResultsPanel>, {} },
		{ nullptr, nullptr, {} },
		{ L"Restart Language Servers", run<&lsp::Client::restartServers>, {} },
		{ L"Settings...", run<&lsp::Client::editSettings>, {} } };
	static_assert(std::size(menuItems) == commandCount);

	FuncItem funcItems[commandCount];

	int commandId(int index)
	{
		return funcItems[index]._cmdID;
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
		return L"Language Client";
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
				theClient().start();
				break;
			case NPPN_SHUTDOWN:
				if (client)
					client->shutdown();
				client.reset();
				break;
			default:
				if (client)
					client->handleNotification(*notification);
				break;
		}
	}

	// For other plugins: whether the document of a path has a server, which then tells its problems. The answer goes into
	// what they give, as Notepad++ does not pass on what this returns.
	NPP_PLUGIN_EXPORT LRESULT messageProc(UINT message, WPARAM, LPARAM lParam)
	{
		constexpr long hasServer = 1;
		struct Question
		{
			const wchar_t* path;
			bool hasServer;
		};
		const auto* asked = reinterpret_cast<const CommunicationInfo*>(lParam);
		if (message == NPPM_MSGTOPLUGIN && asked && asked->internalMsg == hasServer && asked->info)
		{
			auto* question = static_cast<Question*>(asked->info);
			question->hasServer = client && client->hasServer(lsp::pathFromSystem(QString::fromWCharArray(question->path)));
		}
		return TRUE;
	}

	NPP_PLUGIN_EXPORT BOOL isUnicode()
	{
		return TRUE;
	}
}
