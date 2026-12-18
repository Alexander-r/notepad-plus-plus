# The client for language servers, written for the Qt port. See README.md.

file(GLOB LANGUAGECLIENT_SOURCES CONFIGURE_DEPENDS src/*.cpp src/*.h)
npp_add_plugin(LanguageClient ${LANGUAGECLIENT_SOURCES})

if(NPP_BUILD_TESTS)
	if(NOT TARGET Qt6::Test)
		find_package(Qt6 REQUIRED COMPONENTS Test)
	endif()
	add_executable(languageClientUnitTest test/unitTest.cpp src/DocumentText.cpp src/Protocol.cpp src/Settings.cpp src/Snippet.cpp)
	npp_plugin_settings(languageClientUnitTest)
	target_include_directories(languageClientUnitTest PRIVATE src)
	target_link_libraries(languageClientUnitTest PRIVATE Qt6::Test)
	add_test(NAME languageClientUnit COMMAND languageClientUnitTest)
	set_tests_properties(languageClientUnit PROPERTIES TIMEOUT 60)
endif()
