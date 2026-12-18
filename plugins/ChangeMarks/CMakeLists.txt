# Marks of what has changed, written for the Qt port. See README.md.

file(GLOB CHANGEMARKS_SOURCES CONFIGURE_DEPENDS src/*.cpp src/*.h)
npp_add_plugin(ChangeMarks ${CHANGEMARKS_SOURCES})

if(NPP_BUILD_TESTS)
	if(NOT TARGET Qt6::Test)
		find_package(Qt6 REQUIRED COMPONENTS Test)
	endif()
	add_executable(changeMarksUnitTest test/unitTest.cpp src/Diff.cpp src/Git.cpp src/Git.h src/Text.cpp)
	npp_plugin_settings(changeMarksUnitTest)
	target_include_directories(changeMarksUnitTest PRIVATE src)
	target_link_libraries(changeMarksUnitTest PRIVATE Qt6::Test)
	add_test(NAME changeMarksUnit COMMAND changeMarksUnitTest)
	set_tests_properties(changeMarksUnit PROPERTIES TIMEOUT 60)
endif()
