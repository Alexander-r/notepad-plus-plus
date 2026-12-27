# JSON Viewer 2.2.1.0 by Kapil Ratnani and Rajendra Singh: https://github.com/NPP-JSONViewer/JSON-Viewer
#
# Qt port: the panel and the dialogs are written with Qt. rapidjson/ is the project's own fork of RapidJSON.
file(GLOB NPPJSONVIEWER_SOURCES CONFIGURE_DEPENDS src/*.cpp src/*.h)
npp_add_plugin(NPPJSONViewer ${NPPJSONVIEWER_SOURCES} NPPJSONViewer.qrc)
set_target_properties(NPPJSONViewer PROPERTIES AUTORCC ON)
target_compile_features(NPPJSONViewer PRIVATE cxx_std_23) # std::expected
target_include_directories(NPPJSONViewer SYSTEM PRIVATE rapidjson/include)

# Upstream's unit tests, which need GoogleTest
if(NPP_BUILD_TESTS)
	find_package(GTest QUIET)
	if(TARGET GTest::gtest_main)
		file(GLOB NPPJSONVIEWER_TESTS CONFIGURE_DEPENDS test/*.cpp)
		add_executable(jsonViewerUnitTest ${NPPJSONVIEWER_TESTS} src/JsonHandler.cpp src/RapidJsonHandler.cpp
			src/Profile.cpp src/StringHelper.cpp ${NPP_PLUGINS_DIR}/compat/compat.cpp)
		npp_plugin_settings(jsonViewerUnitTest)
		target_compile_features(jsonViewerUnitTest PRIVATE cxx_std_23)
		target_include_directories(jsonViewerUnitTest PRIVATE src)
		target_include_directories(jsonViewerUnitTest SYSTEM PRIVATE rapidjson/include)
		target_link_libraries(jsonViewerUnitTest PRIVATE GTest::gtest_main)
		add_test(NAME jsonViewerUnit COMMAND jsonViewerUnitTest)
		set_tests_properties(jsonViewerUnit PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
	else()
		message(WARNING "The unit tests of JSON Viewer are left out, as GoogleTest was not found")
	endif()
endif()
