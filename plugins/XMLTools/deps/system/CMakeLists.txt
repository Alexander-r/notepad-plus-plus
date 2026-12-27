# Looks for the system's libxml2 and libxslt. It is in a folder of its own because what find_package() finds is only seen
# in the folder that asks: with one of the two missing, the other would be in the way of the copy that is then built.
find_package(LibXml2 QUIET)
find_package(LibXslt QUIET)
if(LibXml2_FOUND AND LibXslt_FOUND AND TARGET LibXml2::LibXml2 AND TARGET LibXslt::LibExslt)
	set(XMLTOOLS_SYSTEM_LIBRARIES TRUE PARENT_SCOPE)
endif()
