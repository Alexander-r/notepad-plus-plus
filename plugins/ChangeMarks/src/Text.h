// Files as the editor has their text.

#pragma once

#include <QByteArray>

#include <optional>

namespace changes
{
	// A file's bytes in the encoding of the editor, which has UTF-8 unless it has bytes of an old code page. Files in other
	// encodings do not tell which, so it is found by the file on the disk and what the editor has for it.
	std::optional<QByteArray> editorText(const QByteArray& bytes, bool isUtf8Editor, const QByteArray& onDisk, const QByteArray& inEditor);
}
