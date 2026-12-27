# XML Tools 3.1.1.14 beta by Nicolas Crittin: https://github.com/morbac/xmltools
#
# Qt port: libxml2 and libxslt do what Microsoft's MSXML does in the original, and the dialogs are written with Qt.

# The system's libxml2 and libxslt, or else the copies in deps/
option(NPP_BUNDLED_LIBXML2 "Build XML Tools with its own copies of libxml2 and libxslt, even if the system has them" OFF)
set(XMLTOOLS_SYSTEM_LIBRARIES FALSE)
if(NOT NPP_BUNDLED_LIBXML2)
	add_subdirectory(deps/system)
endif()
if(XMLTOOLS_SYSTEM_LIBRARIES)
	find_package(LibXml2 REQUIRED)
	find_package(LibXslt REQUIRED)
else()
	message(STATUS "XML Tools is built with its own copies of libxml2 and libxslt")
	add_subdirectory(deps EXCLUDE_FROM_ALL) # which also leaves their files out of the installation
endif()

file(GLOB_RECURSE XMLTOOLS_SOURCES CONFIGURE_DEPENDS src/*.cpp src/*.h)
set(XMLTOOLS_INCLUDE_DIRS src src/QuickXml src/SimpleXml src/StringXml)
npp_add_plugin(XMLTools ${XMLTOOLS_SOURCES} XMLTools.qrc)
set_target_properties(XMLTools PROPERTIES AUTORCC ON)
target_include_directories(XMLTools PRIVATE ${XMLTOOLS_INCLUDE_DIRS})
target_link_libraries(XMLTools PRIVATE LibXslt::LibExslt LibXslt::LibXslt LibXml2::LibXml2)
if(NOT XMLTOOLS_SYSTEM_LIBRARIES AND UNIX AND NOT APPLE)
	# The libraries mark their functions as exported, and these must not meet a system's libxml2 in the same program
	target_link_options(XMLTools PRIVATE LINKER:--exclude-libs,ALL)
endif()

# Upstream's unit tests of the formatters and the tests of the libxml2 engine, which need GoogleTest
if(NPP_BUILD_TESTS)
	find_package(GTest QUIET)
	if(TARGET GTest::gtest_main)
		file(GLOB XMLTOOLS_TESTS CONFIGURE_DEPENDS test/*.cpp)
		add_executable(xmlToolsUnitTest ${XMLTOOLS_TESTS} src/SimpleXml/ChunkedStream.cpp src/SimpleXml/Lexer.cpp
			src/SimpleXml/PrettyPrinter.cpp src/StringXml/StringXml.cpp src/QuickXml/XmlParser.cpp src/QuickXml/XmlFormater.cpp src/LibXml2Wrapper.cpp src/Config.cpp
			${NPP_PLUGINS_DIR}/compat/compat.cpp)
		npp_plugin_settings(xmlToolsUnitTest)
		target_include_directories(xmlToolsUnitTest PRIVATE test ${XMLTOOLS_INCLUDE_DIRS})
		target_compile_definitions(xmlToolsUnitTest PRIVATE XMLTOOLS_TEST_FILES="${CMAKE_CURRENT_SOURCE_DIR}/test/TestFiles/")
		target_link_libraries(xmlToolsUnitTest PRIVATE LibXslt::LibExslt LibXslt::LibXslt LibXml2::LibXml2 GTest::gtest_main)
		add_test(NAME xmlToolsUnit COMMAND xmlToolsUnitTest)
		set_tests_properties(xmlToolsUnit PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
	else()
		message(WARNING "The unit tests of XML Tools are left out, as GoogleTest was not found")
	endif()
endif()
