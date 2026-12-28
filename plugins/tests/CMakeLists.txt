# The plugins run in Notepad++ itself, from bin/plugins beside the program, which is where the test has to be. A test is
# left out with the plugins it needs.
find_package(Qt6 REQUIRED COMPONENTS Test Network)
if(TARGET mimeTools AND TARGET NppConverter AND TARGET NppExport AND TARGET DSpellCheck AND TARGET LanguageClient)
	qt_add_executable(pluginsTest pluginsTest.cpp)
	set_target_properties(pluginsTest PROPERTIES
		AUTOMOC ON
		RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
		ENABLE_EXPORTS ON) # SendMessage for the plugins, as the program has it
	target_link_libraries(pluginsTest PRIVATE nppapp Qt6::Test Qt6::Network)
	target_include_directories(pluginsTest PRIVATE ${NPP_PLUGINS_DIR}/DSpellCheck/include) # the messages it takes
	target_compile_definitions(pluginsTest PRIVATE NPP_PLUGINS_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")
	add_dependencies(pluginsTest notepad++ mimeTools NppConverter NppExport DSpellCheck LanguageClient)

	add_test(NAME plugins COMMAND pluginsTest)
	set_tests_properties(plugins PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)

	# Converter with a converter.ini of the user's own
	add_test(NAME pluginsConverterSettings COMMAND pluginsTest converterSettingsFile asciiToHex)
	set_tests_properties(pluginsConverterSettings PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;NPP_TEST_CONVERTER_INI=1" TIMEOUT 60)

	# DSpellCheck with its less used settings
	add_test(NAME pluginsSpellingSettings COMMAND pluginsTest dspellcheckButtonAndCapitalized dspellcheckWithoutDictionaries)
	set_tests_properties(pluginsSpellingSettings PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;NPP_TEST_SPELLING_INI=1" TIMEOUT 60)
endif()

# The Language Client with a server of its own for the test, and with clangd and gopls where they are installed
if(TARGET LanguageClient)
	add_executable(fakeLanguageServer fakeLanguageServer.cpp)
	target_link_libraries(fakeLanguageServer PRIVATE Qt6::Core)
	qt_add_executable(languageClientTest languageClientTest.cpp)
	set_target_properties(languageClientTest PROPERTIES
		AUTOMOC ON
		RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
		ENABLE_EXPORTS ON)
	target_link_libraries(languageClientTest PRIVATE nppapp Qt6::Test)
	target_compile_definitions(languageClientTest PRIVATE NPP_FAKE_LANGUAGE_SERVER="$<TARGET_FILE:fakeLanguageServer>")
	add_dependencies(languageClientTest notepad++ LanguageClient fakeLanguageServer)
	# In parts that need nothing of each other, so that ctest -j can run them at the same time
	set(languageClientParts_Fake shortcuts fakeServer synchronization clonedDocument completionOfFakeServer completionKeys quietWhenIdle formattingOfFakeServer
		renameInFiles codeActionOfFakeServer inlineHints contextMenu ctrlClick settingsDialog formatOnSave crash missingServer leaveProject)
	set(languageClientParts_Clangd clangdProject clangdHighlighting clangdCompletion clangdProblems clangdNavigation clangdOutlineAndSymbols
		clangdHierarchies clangdChanges closeProjects)
	set(languageClientParts_Gopls goProject goHints goChanges filesOfOtherPrograms closeProjects)
	foreach(part IN ITEMS Fake Clangd Gopls)
		add_test(NAME languageClient${part} COMMAND languageClientTest ${languageClientParts_${part}})
		set_tests_properties(languageClient${part} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
	endforeach()
endif()

# The Terminal, which is only built where the terminal library is installed
if(TARGET Terminal)
	find_package(qtermwidget6 REQUIRED) # its target is only known in the folder that looks for it
	qt_add_executable(terminalTest terminalTest.cpp)
	set_target_properties(terminalTest PROPERTIES
		AUTOMOC ON
		RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
		ENABLE_EXPORTS ON)
	target_link_libraries(terminalTest PRIVATE nppapp Qt6::Test qtermwidget6)
	add_dependencies(terminalTest notepad++ Terminal)
	add_test(NAME terminal COMMAND terminalTest)
	set_tests_properties(terminal PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
endif()

# Go development, with the Go, Delve and staticcheck of the machine. What is not installed is skipped. The build cache is
# kept, as building Go's own packages takes the most time.
if(TARGET Golang AND TARGET LanguageClient)
	qt_add_executable(golangTest golangTest.cpp)
	set_target_properties(golangTest PROPERTIES
		AUTOMOC ON
		RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
		ENABLE_EXPORTS ON)
	target_link_libraries(golangTest PRIVATE nppapp Qt6::Test Qt6::Network)
	target_compile_definitions(golangTest PRIVATE NPP_TEST_GO_CACHE="${CMAKE_CURRENT_BINARY_DIR}/goCache")
	add_dependencies(golangTest notepad++ Golang LanguageClient)
	# In parts that need nothing of each other, so that ctest -j can run them at the same time
	set(golangParts_Run shortcuts runPackage outputLink buildErrors configuration input monitorAndStop tools singleFile settingsDialog)
	set(golangParts_Debug breakpoints debugProgram steps variables runToCaretAndEnd conditions pauseInputAndPanic goroutines remote attach)
	set(golangParts_Test testProject testAtCaret debugTest coverage profile inspections lintOnSave)
	foreach(part IN ITEMS Run Debug Test)
		add_test(NAME golang${part} COMMAND golangTest ${golangParts_${part}})
		set_tests_properties(golang${part} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 240)
	endforeach()
endif()

# Marks of what has changed, with a real repository where Git is installed
if(TARGET ChangeMarks AND TARGET Golang AND TARGET LanguageClient)
	qt_add_executable(changeMarksTest changeMarksTest.cpp)
	set_target_properties(changeMarksTest PROPERTIES
		AUTOMOC ON
		RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
		ENABLE_EXPORTS ON)
	target_link_libraries(changeMarksTest PRIVATE nppapp Qt6::Test)
	add_dependencies(changeMarksTest notepad++ ChangeMarks Golang LanguageClient)
	add_test(NAME changeMarks COMMAND changeMarksTest)
	set_tests_properties(changeMarks PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
	add_test(NAME changeMarksRestored COMMAND changeMarksTest restored)
	set_tests_properties(changeMarksRestored PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;NPP_TEST_RESTORED_SESSION=1" TIMEOUT 60)
endif()

# The plugins that work on a document's text
if(TARGET nppAutoDetectIndent AND TARGET NPPJSONViewer AND TARGET XMLTools AND TARGET LanguageClient)
	qt_add_executable(textPluginsTest textPluginsTest.cpp)
	set_target_properties(textPluginsTest PROPERTIES
		AUTOMOC ON
		RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
		ENABLE_EXPORTS ON)
	target_link_libraries(textPluginsTest PRIVATE nppapp Qt6::Test)
	add_dependencies(textPluginsTest notepad++ nppAutoDetectIndent NPPJSONViewer XMLTools LanguageClient)
	add_test(NAME textPlugins COMMAND textPluginsTest)
	set_tests_properties(textPlugins PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
endif()

# Comparisons, with the plugins that have markers and margins too
if(TARGET ComparePlus AND TARGET ChangeMarks AND TARGET Golang AND TARGET LanguageClient)
	qt_add_executable(comparePlusTest comparePlusTest.cpp)
	set_target_properties(comparePlusTest PROPERTIES
		AUTOMOC ON
		RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
		ENABLE_EXPORTS ON)
	target_link_libraries(comparePlusTest PRIVATE nppapp Qt6::Test)
	add_dependencies(comparePlusTest notepad++ ComparePlus ChangeMarks Golang LanguageClient)
	add_test(NAME comparePlus COMMAND comparePlusTest)
	set_tests_properties(comparePlus PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
endif()
