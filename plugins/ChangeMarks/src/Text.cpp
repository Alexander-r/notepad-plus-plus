#include "Text.h"

#include <QStringDecoder>

namespace changes
{

namespace
{
	std::optional<QByteArray> decoded(const QByteArray& bytes, QStringDecoder decoder)
	{
		if (!decoder.isValid())
			return std::nullopt;
		const QString text = decoder.decode(bytes);
		if (decoder.hasError())
			return std::nullopt;
		return text.toUtf8();
	}
}

std::optional<QByteArray> editorText(const QByteArray& bytes, bool isUtf8Editor, const QByteArray& onDisk, const QByteArray& inEditor)
{
	if (bytes.startsWith("\xEF\xBB\xBF"))
		return bytes.mid(3);
	if (bytes.startsWith("\xFF\xFE"))
		return decoded(bytes, QStringDecoder(QStringDecoder::Utf16LE));
	if (bytes.startsWith("\xFE\xFF"))
		return decoded(bytes, QStringDecoder(QStringDecoder::Utf16BE));
	if (!isUtf8Editor)
		return bytes;
	if (!bytes.contains('\0') && bytes.isValidUtf8())
		return bytes;
	for (const char* name : { "UTF-16LE", "UTF-16BE", "windows-1252", "windows-1251", "windows-1250", "windows-1253", "windows-1254", "windows-1255", "windows-1256",
		"windows-1257", "windows-1258", "windows-874", "KOI8-R", "KOI8-U", "ISO-8859-1", "ISO-8859-2", "ISO-8859-3", "ISO-8859-4", "ISO-8859-5", "ISO-8859-7", "ISO-8859-9",
		"ISO-8859-13", "ISO-8859-15", "Shift_JIS", "EUC-JP", "GB18030", "Big5", "EUC-KR", "IBM866", "IBM850", "IBM852", "IBM437", "macintosh", "x-mac-cyrillic" })
	{
		if (decoded(onDisk, QStringDecoder(name)) == inEditor)
			return decoded(bytes, QStringDecoder(name));
	}
	return std::nullopt;
}

}
