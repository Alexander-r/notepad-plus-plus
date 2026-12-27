// The standard headers of all sources. Qt port: the headers of Windows' API, MFC and COM are gone.
#pragma once

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <ctime>
#include <functional>
#include <stdexcept>
#include <iterator>
#include <string>
#include <vector>

#include "PluginInterface.h"

// Milliseconds, which clock() counts on Windows
inline long long clockMs() {
    return static_cast<long long>(clock()) * 1000 / CLOCKS_PER_SEC;
}
