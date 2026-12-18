# A terminal in a panel, written for the Qt port around the terminal widget of LXQt. See README.md.

find_package(qtermwidget6 QUIET)
if(NOT qtermwidget6_FOUND)
	message(WARNING "QTermWidget for Qt 6 is not installed (qtermwidget on Arch, libqtermwidget-dev on Debian), so the Terminal plugin is not built")
	return()
endif()

file(GLOB TERMINAL_SOURCES CONFIGURE_DEPENDS src/*.cpp src/*.h)
npp_add_plugin(Terminal ${TERMINAL_SOURCES})
target_link_libraries(Terminal PRIVATE qtermwidget6)
