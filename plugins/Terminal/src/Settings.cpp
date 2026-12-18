#include "Settings.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace terminal
{

void Settings::load(const QString& path)
{
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly))
		return;
	const QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
	shell = json[u"shell"].toString();
	arguments = json[u"arguments"].toString();
	startsInDocumentFolder = json[u"startInDocumentFolder"].toBool(startsInDocumentFolder);
	fontFamily = json[u"fontFamily"].toString();
	fontSize = qBound(0, json[u"fontSize"].toInt(), 72);
	colorScheme = json[u"colorScheme"].toString();
	historyLines = qMax(-1, json[u"historyLines"].toInt(historyLines));
	cursorShape = qBound(0, json[u"cursorShape"].toInt(), 2);
	cursorBlinks = json[u"cursorBlinks"].toBool(cursorBlinks);
	copiesSelection = json[u"copySelection"].toBool(copiesSelection);
	confirmsMultilinePaste = json[u"confirmMultilinePaste"].toBool(confirmsMultilinePaste);
}

bool Settings::save(const QString& path) const
{
	const QJsonObject json{ { QStringLiteral("shell"), shell }, { QStringLiteral("arguments"), arguments },
		{ QStringLiteral("startInDocumentFolder"), startsInDocumentFolder }, { QStringLiteral("fontFamily"), fontFamily },
		{ QStringLiteral("fontSize"), fontSize }, { QStringLiteral("colorScheme"), colorScheme }, { QStringLiteral("historyLines"), historyLines },
		{ QStringLiteral("cursorShape"), cursorShape }, { QStringLiteral("cursorBlinks"), cursorBlinks },
		{ QStringLiteral("copySelection"), copiesSelection }, { QStringLiteral("confirmMultilinePaste"), confirmsMultilinePaste } };
	QSaveFile file(path);
	return file.open(QIODevice::WriteOnly) && file.write(QJsonDocument(json).toJson()) >= 0 && file.commit();
}

}
