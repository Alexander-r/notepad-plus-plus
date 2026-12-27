# libxml2 and libxslt as static libraries, built by their own CMake files, with the names that find_package() gives them:
# LibXml2::LibXml2, LibXslt::LibXslt and LibXslt::LibExslt. See README.md.

# These stand in for the options of the libraries' CMake files, and only in here
set(BUILD_SHARED_LIBS OFF)
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_INSTALL_SYSCONFDIR /etc) # where the system's XML catalog is, whatever the prefix

set(LIBXML2_WITH_DEBUG OFF)
set(LIBXML2_WITH_MODULES OFF)
set(LIBXML2_WITH_PROGRAMS OFF)
set(LIBXML2_WITH_TESTS OFF)
set(LIBXSLT_WITH_PROGRAMS OFF)
set(LIBXSLT_WITH_PYTHON OFF)
set(LIBXSLT_WITH_TESTS OFF)

if(WIN32)
	list(PREPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)
endif()

add_subdirectory(libxml2)
add_subdirectory(libxslt)
