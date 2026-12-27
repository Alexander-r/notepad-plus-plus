# Auto Detect Indention 2.3 by Mike Tzou (Chocobo1): https://github.com/Chocobo1/nppAutoDetectIndent
npp_add_plugin(nppAutoDetectIndent
	src/dllmain.cpp
	src/nppAutoDetectIndent.cpp
	src/nppAutoDetectIndent.h
	src/settings.cpp
	src/settings.h
	src/stdafx.h)
target_compile_definitions(nppAutoDetectIndent PRIVATE NPPAUTODETECTINDENT_EXPORTS)
