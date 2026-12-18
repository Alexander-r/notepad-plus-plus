# DSpellCheck 1.5.0 by Sergey Semushin: https://github.com/Predelnik/DSpellCheck
#
# Qt port: built with the system's Hunspell where there is one, without the FTP client
# and the zip files it gave (so without minizip), the Windows controls and the Windows speller. The code is a static
# library, which the plugin and the unit tests of test/ share, as upstream does.

# The system's Hunspell, by pkg-config or else where CMake looks for libraries, such as vcpkg's folder. Without one it is
# the copy in deps/.
option(NPP_BUNDLED_HUNSPELL "Build DSpellCheck with its own copy of Hunspell, even if the system has one" OFF)
set(DSPELLCHECK_HUNSPELL)
if(NOT NPP_BUNDLED_HUNSPELL)
	find_package(PkgConfig QUIET)
	if(PkgConfig_FOUND)
		pkg_check_modules(HUNSPELL QUIET IMPORTED_TARGET hunspell)
	endif()
	if(TARGET PkgConfig::HUNSPELL)
		set(DSPELLCHECK_HUNSPELL PkgConfig::HUNSPELL)
	else()
		find_path(HUNSPELL_INCLUDE_DIR hunspell/hunspell.hxx)
		find_library(HUNSPELL_LIBRARY NAMES hunspell hunspell-1.7 hunspell-1.7-0 libhunspell libhunspell-1.7)
		if(HUNSPELL_INCLUDE_DIR AND HUNSPELL_LIBRARY)
			add_library(dspellcheckHunspell INTERFACE)
			target_include_directories(dspellcheckHunspell INTERFACE ${HUNSPELL_INCLUDE_DIR} ${HUNSPELL_INCLUDE_DIR}/hunspell)
			target_link_libraries(dspellcheckHunspell INTERFACE ${HUNSPELL_LIBRARY})
			set(DSPELLCHECK_HUNSPELL dspellcheckHunspell)
		endif()
	endif()
endif()
if(NOT DSPELLCHECK_HUNSPELL)
	message(STATUS "DSpellCheck is built with its own copy of Hunspell")
	file(GLOB HUNSPELL_SOURCES CONFIGURE_DEPENDS deps/hunspell/hunspell/*.cxx deps/hunspell/hunspell/*.hxx deps/hunspell/hunspell/*.h)
	add_library(dspellcheckHunspell STATIC ${HUNSPELL_SOURCES})
	set_target_properties(dspellcheckHunspell PROPERTIES
		POSITION_INDEPENDENT_CODE ON
		CXX_VISIBILITY_PRESET hidden # so that it cannot meet another Hunspell in the same program
		VISIBILITY_INLINES_HIDDEN ON)
	target_compile_definitions(dspellcheckHunspell PUBLIC HUNSPELL_STATIC= PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS)
	target_include_directories(dspellcheckHunspell PUBLIC deps/hunspell)
	if(MSVC)
		target_compile_options(dspellcheckHunspell PRIVATE /utf-8)
	endif()
	set(DSPELLCHECK_HUNSPELL dspellcheckHunspell)
endif()

# iconv is in the C library on Linux. Windows has none, and one that CMake finds there can be of a program built with
# another compiler, so it is always win-iconv, which converts with Windows' own functions.
if(WIN32)
	add_library(dspellcheckIconv STATIC deps/win-iconv/win_iconv.c deps/win-iconv/iconv.h)
	target_include_directories(dspellcheckIconv PUBLIC deps/win-iconv)
	target_compile_definitions(dspellcheckIconv PUBLIC WINICONV_CONST= PRIVATE _CRT_SECURE_NO_WARNINGS) # char**, as other iconvs take
	set(DSPELLCHECK_ICONV dspellcheckIconv)
else()
	find_package(Iconv REQUIRED)
	set(DSPELLCHECK_ICONV Iconv::Iconv)
endif()

if(NOT TARGET Qt6::Network)
	find_package(Qt6 REQUIRED COMPONENTS Network)
endif()

file(GLOB_RECURSE DSPELLCHECK_SOURCES CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM DSPELLCHECK_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/plugin/DllMain.cpp)

add_library(DSpellCheckStatic STATIC ${DSPELLCHECK_SOURCES} ${NPP_PLUGINS_DIR}/compat/compat.cpp)
npp_plugin_settings(DSpellCheckStatic)
target_include_directories(DSpellCheckStatic PUBLIC include src deps/json deps/lsignal deps/aspell)
# Its own PluginInterface.h comes before the one of Notepad++
target_include_directories(DSpellCheckStatic BEFORE PUBLIC deps/npp_extra)
target_precompile_headers(DSpellCheckStatic PRIVATE src/common/PrecompiledHeader.h)
target_link_libraries(DSpellCheckStatic PUBLIC ${DSPELLCHECK_HUNSPELL} ${DSPELLCHECK_ICONV} Qt6::Widgets Qt6::Network ${CMAKE_DL_LIBS})

npp_add_plugin(DSpellCheck src/plugin/DllMain.cpp DSpellCheck.qrc)
set_target_properties(DSpellCheck PROPERTIES AUTORCC ON)
target_include_directories(DSpellCheck BEFORE PRIVATE deps/npp_extra)
target_precompile_headers(DSpellCheck REUSE_FROM DSpellCheckStatic)
target_link_libraries(DSpellCheck PRIVATE DSpellCheckStatic)

# Upstream's unit tests, with a mocked editor and speller
if(NPP_BUILD_TESTS)
	file(GLOB DSPELLCHECK_TESTS CONFIGURE_DEPENDS test/*.cpp test/*.h)
	add_executable(dspellcheckUnitTest ${DSPELLCHECK_TESTS})
	npp_plugin_settings(dspellcheckUnitTest)
	target_include_directories(dspellcheckUnitTest PRIVATE test deps/Catch)
	target_include_directories(dspellcheckUnitTest BEFORE PRIVATE deps/npp_extra)
	# Catch 2.13 takes SIGSTKSZ for a constant, which newer glibc has not
	target_compile_definitions(dspellcheckUnitTest PRIVATE CATCH_CONFIG_NO_POSIX_SIGNALS)
	target_precompile_headers(dspellcheckUnitTest REUSE_FROM DSpellCheckStatic)
	target_link_libraries(dspellcheckUnitTest PRIVATE DSpellCheckStatic)
	add_test(NAME dspellcheckUnit COMMAND dspellcheckUnitTest)
	set_tests_properties(dspellcheckUnit PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
endif()
