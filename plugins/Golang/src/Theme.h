// The plugin's colours, for a light and a dark surface.

#pragma once

#include <QColor>

namespace golang::theme
{
	// Blue, orange and aqua, which are told apart with any kind of colour vision
	inline QColor series(int index, bool isDark)
	{
		static constexpr QRgb light[] = { 0x257de0, 0xf47230, 0x00b894 };
		static constexpr QRgb dark[] = { 0x338ced, 0xe76624, 0x00a888 };
		return QColor((isDark ? dark : light)[index % 3]);
	}
	inline QColor good(bool isDark) { return QColor(isDark ? 0x3fb950 : 0x1a7f37); }
	inline QColor bad(bool isDark) { return QColor(isDark ? 0xf85149 : 0xcf222e); }
	inline QColor warning(bool isDark) { return QColor(isDark ? 0xd29922 : 0x9a6700); }
}
