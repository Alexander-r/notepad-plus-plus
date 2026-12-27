# Windows has no iconv, so there libxml2 gets win-iconv through this file, which it finds before CMake's own.
# An imported target, as libxml2's rules to install and export it allow no other library of this build.
if(NOT TARGET Iconv::Iconv)
	add_library(Iconv::Iconv INTERFACE IMPORTED GLOBAL)
	set_target_properties(Iconv::Iconv PROPERTIES INTERFACE_LINK_LIBRARIES npp_iconv)
endif()
set(Iconv_FOUND TRUE)
