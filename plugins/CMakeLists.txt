# The plugins that Notepad++ for Windows comes with, built for the Qt port. See README.md.
#
# Inside the Notepad++ tree this is part of its build, and puts the plugins beside the program in bin/plugins.
# On its own it needs the Notepad++ source for the plugin headers:
#
#   cmake -S plugins -B build-plugins -DNPP_SOURCE_DIR=/path/to/notepad-plus-plus
#   cmake --build build-plugins -j
#   cmake --install build-plugins --prefix /usr     # to lib/notepad++/plugins, where Notepad++ also looks

cmake_minimum_required(VERSION 3.21)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR) # on its own
	project(NotepadPlusPlusPlugins LANGUAGES C CXX)
	set(CMAKE_CXX_STANDARD 20)
	set(CMAKE_CXX_STANDARD_REQUIRED ON)
	set(CMAKE_CXX_EXTENSIONS OFF)
	if(WIN32)
		set(npp_tests_default OFF)
	else()
		set(npp_tests_default ON)
	endif()
	if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
		set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
	endif()
	find_package(Qt6 REQUIRED COMPONENTS Widgets Network)
	set(NPP_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.." CACHE PATH "The Notepad++ source, for the plugin headers")
	set(NPP_PLUGINS_OUTPUT_DIR "${CMAKE_BINARY_DIR}/plugins" CACHE PATH "Where the plugins go, each in a folder of its name")
	option(NPP_BUILD_TESTS "Build the plugins' unit tests" ${npp_tests_default})
	if(NPP_BUILD_TESTS)
		enable_testing()
	endif()
	# Where Notepad++ looks for the plugins of the system's packages
	include(GNUInstallDirs)
	if(WIN32)
		set(NPP_INSTALL_PLUGINSDIR plugins)
	else()
		set(NPP_INSTALL_PLUGINSDIR ${CMAKE_INSTALL_LIBDIR}/notepad++/plugins)
	endif()
else()
	set(NPP_SOURCE_DIR "${CMAKE_SOURCE_DIR}")
	set(NPP_PLUGINS_OUTPUT_DIR "${CMAKE_BINARY_DIR}/bin/plugins")
endif()

set(NPP_PLUGINS_DIR ${CMAKE_CURRENT_SOURCE_DIR})
include(${NPP_SOURCE_DIR}/cmake/NppWindows.cmake)

# The plugins, each of which is left out with its option off
set(NPP_PLUGINS mimeTools NppConverter NppExport DSpellCheck NppExec LanguageClient Terminal Golang ChangeMarks ComparePlus nppAutoDetectIndent NPPJSONViewer XMLTools)
set(npp_plugins_not_on_windows NppExec Terminal) # they run programs in ways that only Unix has
foreach(plugin IN LISTS NPP_PLUGINS)
	if(WIN32 AND plugin IN_LIST npp_plugins_not_on_windows)
		option(NPP_PLUGIN_${plugin} "Build the ${plugin} plugin, which has not been ported to Windows" OFF)
	else()
		option(NPP_PLUGIN_${plugin} "Build the ${plugin} plugin" ON)
	endif()
endforeach()

# What a plugin may use of Notepad++: the plugin interface, the messages, the docking data and Scintilla's API.
# These headers are all of it, and are what a plugin SDK would hold.
set(NPP_PLUGIN_INCLUDE_DIRS
	${NPP_SOURCE_DIR}/PowerEditor/src/MISC/PluginsManager # PluginInterface.h, Notepad_plus_msgs.h
	${NPP_SOURCE_DIR}/PowerEditor/src/NppQt # NppMessages.h: SendMessage and HWND
	${NPP_SOURCE_DIR}/PowerEditor/src/MISC/Common # NppPlatform.h
	${NPP_SOURCE_DIR}/PowerEditor/src/WinControls/DockingWnd # Docking.h, dockingResource.h
	${NPP_SOURCE_DIR}/PowerEditor/src # menuCmdID.h
	${NPP_SOURCE_DIR}/scintilla/include # Scintilla.h, Sci_Position.h
	${NPP_SOURCE_DIR}/lexilla/include) # SciLexer.h

# Windows takes <Windows.h> and <windows.h> for the same file, and so do the sources of plugins. The other spellings
# cannot be in the source, as there they would be one file on Windows.
set(NPP_COMPAT_DIRS ${NPP_PLUGINS_DIR}/compat)
if(NOT CMAKE_HOST_WIN32)
	foreach(spelling Windows.h=windows.h CommCtrl.h=commctrl.h Shlwapi.h=shlwapi.h TCHAR.h=tchar.h)
		string(REPLACE "=" ";" names ${spelling})
		list(GET names 0 other)
		list(GET names 1 header)
		file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/compat/${other} CONTENT "#pragma once\n#include \"${header}\"\n")
	endforeach()
	list(APPEND NPP_COMPAT_DIRS ${CMAKE_CURRENT_BINARY_DIR}/compat)
endif()

# The compile settings of plugin code, for a plugin and for the libraries and tests of its code
function(npp_plugin_settings target)
	set_target_properties(${target} PROPERTIES
		C_VISIBILITY_PRESET hidden # only the exports are seen, as with a DLL
		CXX_VISIBILITY_PRESET hidden
		VISIBILITY_INLINES_HIDDEN ON
		POSITION_INDEPENDENT_CODE ON
		AUTOMOC ON)
	target_include_directories(${target} BEFORE PRIVATE ${NPP_COMPAT_DIRS})
	target_include_directories(${target} PRIVATE ${NPP_PLUGIN_INCLUDE_DIRS})
	target_compile_definitions(${target} PRIVATE SCINTILLA_QT=1 UNICODE _UNICODE)
	npp_windows_settings(${target} PRIVATE ${NPP_SOURCE_DIR})
	# The original plugin headers bring <windows.h> in, which plugin code counts on
	npp_first_include(${target} PRIVATE windows.h)
	target_link_libraries(${target} PRIVATE Qt6::Widgets ${CMAKE_DL_LIBS})
	if(WIN32)
		target_link_libraries(${target} PRIVATE npp_plugin_host)
	endif()
endfunction()

# All the plugins
add_custom_target(npp_plugins)

# The real Windows API, for the few files that need it, which have neither compat/windows.h nor the types of Notepad++.
# What they offer to the rest of the plugin is in headers with plain types. On Windows only.
function(npp_add_windows_code target)
	add_library(${target} STATIC ${ARGN})
	set_target_properties(${target} PROPERTIES POSITION_INDEPENDENT_CODE ON)
	target_compile_definitions(${target} PRIVATE UNICODE _UNICODE NOMINMAX)
	if(MSVC)
		target_compile_options(${target} PRIVATE /utf-8)
	endif()
	target_link_libraries(${target} PUBLIC Qt6::Core)
endfunction()

if(WIN32)
	# SendMessage(), from the program that loads the plugin, and the plugin's own file
	npp_add_windows_code(npp_plugin_host ${NPP_SOURCE_DIR}/PowerEditor/src/NppQt/NppPluginHost.cpp)

	# iconv, which is in the C library on Linux. Windows has none, and one that CMake finds there can be of a program built
	# with another compiler, so it is always win-iconv, which converts with Windows' own functions.
	set(npp_iconv_dir ${NPP_PLUGINS_DIR}/DSpellCheck/deps/win-iconv)
	add_library(npp_iconv STATIC EXCLUDE_FROM_ALL ${npp_iconv_dir}/win_iconv.c ${npp_iconv_dir}/iconv.h)
	set_target_properties(npp_iconv PROPERTIES POSITION_INDEPENDENT_CODE ON)
	target_include_directories(npp_iconv PUBLIC ${npp_iconv_dir})
	target_compile_definitions(npp_iconv PUBLIC WINICONV_CONST= PRIVATE _CRT_SECURE_NO_WARNINGS) # char**, as other iconvs take
endif()

# A plugin as Notepad++ looks for it: plugins/Name/Name.so, or Name.dll on Windows, built and installed
function(npp_add_plugin name)
	add_library(${name} MODULE ${ARGN} ${NPP_PLUGINS_DIR}/compat/compat.cpp)
	set_target_properties(${name} PROPERTIES
		PREFIX ""
		LIBRARY_OUTPUT_DIRECTORY ${NPP_PLUGINS_OUTPUT_DIR}/${name}$<0:>) # without a folder of the configuration's name
	npp_plugin_settings(${name})
	add_dependencies(npp_plugins ${name})
	install(TARGETS ${name} LIBRARY DESTINATION ${NPP_INSTALL_PLUGINSDIR}/${name} COMPONENT Plugins)
endfunction()

foreach(plugin IN LISTS NPP_PLUGINS)
	if(NPP_PLUGIN_${plugin})
		add_subdirectory(${plugin})
	endif()
	# One built earlier and left out now would still be loaded from the build folder
	if(NOT TARGET ${plugin} AND NOT CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
		file(REMOVE ${NPP_PLUGINS_OUTPUT_DIR}/${plugin}/${plugin}${CMAKE_SHARED_MODULE_SUFFIX})
	endif()
endforeach()

# The tests run the plugins in Notepad++ itself, so they need its build
if(TARGET nppapp AND NPP_BUILD_TESTS)
	add_subdirectory(tests)
endif()
