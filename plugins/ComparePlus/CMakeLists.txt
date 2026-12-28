# ComparePlus 3.1.0 by Pavel Nedev: https://github.com/pnedev/comparePlus
#
# Qt port: the dialogs and the navigation bar are written with Qt, and Git is the program in place of libgit2.
# See README.md.

file(GLOB COMPAREPLUS_SOURCES CONFIGURE_DEPENDS src/*.cpp src/*.h src/Engine/*.cpp src/Engine/*.h src/Icons/*.h src/*Dlg/*.cpp src/*Dlg/*.h)
npp_add_plugin(ComparePlus ${COMPAREPLUS_SOURCES} ComparePlus.qrc)
set_target_properties(ComparePlus PROPERTIES AUTORCC ON)
target_include_directories(ComparePlus PRIVATE src src/Engine src/Icons src/AboutDlg src/CompareOptionsDlg src/GitCommitDlg
	src/NavDlg src/ProgressDlg src/SettingsDlg src/VisualFiltersDlg)
target_include_directories(ComparePlus SYSTEM BEFORE PRIVATE src/boost_regex/include)
target_compile_definitions(ComparePlus PRIVATE MULTITHREAD BOOST_REGEX_STANDALONE)
find_package(Threads REQUIRED)
target_link_libraries(ComparePlus PRIVATE Threads::Threads)

# The translations, which the plugin reads from beside itself
file(GLOB COMPAREPLUS_TRANSLATIONS CONFIGURE_DEPENDS localization/*.json)
add_custom_command(TARGET ComparePlus POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E make_directory ${NPP_PLUGINS_OUTPUT_DIR}/ComparePlus/localization
	COMMAND ${CMAKE_COMMAND} -E copy_if_different ${COMPAREPLUS_TRANSLATIONS} ${NPP_PLUGINS_OUTPUT_DIR}/ComparePlus/localization)
install(FILES ${COMPAREPLUS_TRANSLATIONS} DESTINATION ${NPP_INSTALL_PLUGINSDIR}/ComparePlus/localization COMPONENT Plugins)
