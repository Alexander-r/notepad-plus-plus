# What building on Windows needs, for the program and for the plugins. Elsewhere npp_windows_settings() does nothing.

# The compile settings of code that uses NppPlatform.h in place of <windows.h>. The folder is that of the Notepad++ source.
# See NppWindowsTypes.h for why it comes first in every source file. The scope is PUBLIC or PRIVATE, as for CMake's own
# commands: the program's is public, as whatever uses its headers needs it too.
function(npp_windows_settings target scope source_dir)
	if(NOT WIN32)
		return()
	endif()
	npp_first_include(${target} ${scope} "${source_dir}/PowerEditor/src/MISC/Common/NppWindowsTypes.h")
	# The C library's own function names, such as _wfopen and wcsncpy, and no macros named min and max
	target_compile_definitions(${target} ${scope} _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE _SCL_SECURE_NO_WARNINGS NOMINMAX=)
	if(MSVC)
		target_compile_options(${target} ${scope} /utf-8 /bigobj)
	endif()
endfunction()

# Includes a header at the start of every C++ source file of the target
function(npp_first_include target scope header)
	if(MSVC)
		target_compile_options(${target} ${scope} "$<$<COMPILE_LANGUAGE:CXX>:/FI${header}>")
	else()
		target_compile_options(${target} ${scope} "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include \"${header}\">")
	endif()
endfunction()
