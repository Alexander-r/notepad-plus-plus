# Development in Go, written for the Qt port. See README.md.

if(NOT TARGET Qt6::Network)
	find_package(Qt6 REQUIRED COMPONENTS Network)
endif()

file(GLOB GOLANG_SOURCES CONFIGURE_DEPENDS src/*.cpp src/*.h)
npp_add_plugin(Golang ${GOLANG_SOURCES})
target_link_libraries(Golang PRIVATE Qt6::Network) # the debugger's socket
if(WIN32)
	npp_add_windows_code(golangWindows src/windows/WindowsProcesses.cpp src/windows/WindowsProcesses.h)
	target_link_libraries(golangWindows PRIVATE psapi)
	target_link_libraries(Golang PRIVATE golangWindows)
endif()

if(NPP_BUILD_TESTS)
	if(NOT TARGET Qt6::Test)
		find_package(Qt6 REQUIRED COMPONENTS Test)
	endif()
	add_executable(golangUnitTest test/unitTest.cpp src/GoOutput.cpp src/Settings.cpp)
	npp_plugin_settings(golangUnitTest)
	target_include_directories(golangUnitTest PRIVATE src)
	target_link_libraries(golangUnitTest PRIVATE Qt6::Test)
	add_test(NAME golangUnit COMMAND golangUnitTest)
	set_tests_properties(golangUnit PROPERTIES TIMEOUT 60)
endif()
