#include "Settings.h"

#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>

#include "Notepad_plus_msgs.h"
#include "Protocol.h"

namespace lsp
{

namespace
{
	QStringList stringsFrom(const QJsonValue& value)
	{
		QStringList strings;
		const QJsonArray array = value.toArray();
		for (const QJsonValue& string : array)
			strings.append(string.toString());
		return strings;
	}

	ServerConfig serverFrom(const QJsonObject& json)
	{
		ServerConfig server;
		server.name = json[u"name"].toString();
		server.isEnabled = json[u"enabled"].toBool(true);
		server.languages = stringsFrom(json[u"languages"]);
		server.patterns = stringsFrom(json[u"filePatterns"]);
		server.command = json[u"command"].toString();
		server.arguments = json[u"arguments"].toString();
		server.startsWithProject = json[u"startWithProject"].toBool(true);
		server.rootMarkers = stringsFrom(json[u"rootMarkers"]);
		server.initializationOptions = json[u"initializationOptions"].toObject();
		server.settings = json[u"settings"].toObject();
		return server;
	}

	QJsonObject toJson(const ServerConfig& server)
	{
		return {
			{ QStringLiteral("name"), server.name },
			{ QStringLiteral("enabled"), server.isEnabled },
			{ QStringLiteral("languages"), QJsonArray::fromStringList(server.languages) },
			{ QStringLiteral("filePatterns"), QJsonArray::fromStringList(server.patterns) },
			{ QStringLiteral("command"), server.command },
			{ QStringLiteral("arguments"), server.arguments },
			{ QStringLiteral("startWithProject"), server.startsWithProject },
			{ QStringLiteral("rootMarkers"), QJsonArray::fromStringList(server.rootMarkers) },
			{ QStringLiteral("initializationOptions"), server.initializationOptions },
			{ QStringLiteral("settings"), server.settings } };
	}

	struct Option
	{
		const char* key;
		bool Settings::* member;
	};

	const Option options[] = {
		{ "completeWhileTyping", &Settings::completesWhileTyping },
		{ "replaceOwnCompletion", &Settings::replacesOwnCompletion },
		{ "showSignatures", &Settings::showsSignatures },
		{ "showTooltips", &Settings::showsTooltips },
		{ "highlightSymbol", &Settings::highlightsSymbol },
		{ "highlightSemantics", &Settings::highlightsSemantics },
		{ "showInlineHints", &Settings::showsInlineHints },
		{ "staticcheck", &Settings::usesStaticcheck },
		{ "formatOnSave", &Settings::formatsOnSave },
		{ "followCtrlClick", &Settings::followsCtrlClick } };
}

bool ServerConfig::matchesName(const QString& path) const
{
	for (const QString& pattern : patterns)
	{
		if (QRegularExpression(globToRegularExpression(pattern)).match(path).hasMatch())
			return true;
	}
	return false;
}

bool ServerConfig::matches(const QString& path, const QString& languageId) const
{
	return languages.contains(languageId) || matchesName(path);
}

QList<ServerConfig> Settings::defaultServers()
{
	ServerConfig clangd;
	clangd.name = QStringLiteral("clangd");
	clangd.languages = { QStringLiteral("c"), QStringLiteral("cpp"), QStringLiteral("objective-c") };
	clangd.patterns = { QStringLiteral("*.{c,cc,cpp,cxx,c++,h,hh,hpp,hxx,ipp,inl,mm}") };
	clangd.command = QStringLiteral("clangd");
	clangd.arguments = QStringLiteral("--background-index");
	clangd.rootMarkers = { QStringLiteral("compile_commands.json"), QStringLiteral("compile_flags.txt"), QStringLiteral(".clangd"), QStringLiteral(".git") };

	ServerConfig gopls;
	gopls.name = QStringLiteral("gopls");
	gopls.languages = { QStringLiteral("go") };
	gopls.patterns = { QStringLiteral("*.go"), QStringLiteral("go.{mod,work,sum}") };
	gopls.command = QStringLiteral("gopls");
	gopls.rootMarkers = { QStringLiteral("go.work"), QStringLiteral("go.mod"), QStringLiteral(".git") };
	// Off by default in gopls
	gopls.initializationOptions = { { QStringLiteral("semanticTokens"), true } };
	gopls.settings = { { QStringLiteral("gopls"), QJsonObject{ { QStringLiteral("semanticTokens"), true } } } };

	return { clangd, gopls };
}

ServerConfig Settings::withFeatures(const ServerConfig& server) const
{
	if (const QString name = QFileInfo(server.command).fileName(); name != u"gopls" && name != u"gopls.exe")
		return server;
	ServerConfig changed = server;
	QJsonObject gopls = changed.settings[u"gopls"].toObject();
	for (QJsonObject* options : { &gopls, &changed.initializationOptions })
	{
		if (showsInlineHints && !options->contains(u"hints") && !options->contains(u"ui.inlayhint.hints"))
		{
			QJsonObject hints;
			for (const char* hint : { "parameterNames", "assignVariableTypes", "rangeVariableTypes", "constantValues" })
				hints.insert(QLatin1String(hint), true);
			options->insert(QStringLiteral("hints"), hints);
		}
		if (usesStaticcheck && !options->contains(u"staticcheck") && !options->contains(u"ui.diagnostic.staticcheck"))
			options->insert(QStringLiteral("staticcheck"), true);
	}
	changed.settings[u"gopls"] = gopls;
	return changed;
}

void Settings::load(const QString& path)
{
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly))
	{
		servers = defaultServers();
		return;
	}
	const QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
	if (json.contains(u"servers"))
	{
		const QJsonArray array = json[u"servers"].toArray();
		for (const QJsonValue& server : array)
			servers.append(serverFrom(server.toObject()));
	}
	else
		servers = defaultServers();

	projects = stringsFrom(json[u"projects"]);
	for (const Option& option : options)
		this->*option.member = json[QLatin1String(option.key)].toBool(this->*option.member);
	completionLength = qBound(1, json[u"completionLength"].toInt(completionLength), 20);
	lightColors = json[u"lightColors"].toObject();
	darkColors = json[u"darkColors"].toObject();
}

bool Settings::save(const QString& path) const
{
	QJsonObject json;
	QJsonArray array;
	for (const ServerConfig& server : servers)
		array.append(toJson(server));
	json[u"servers"] = array;
	json[u"projects"] = QJsonArray::fromStringList(projects);
	for (const Option& option : options)
		json[QLatin1String(option.key)] = this->*option.member;
	json[u"completionLength"] = completionLength;
	json[u"lightColors"] = lightColors;
	json[u"darkColors"] = darkColors;

	QSaveFile file(path);
	return file.open(QIODevice::WriteOnly) && file.write(QJsonDocument(json).toJson()) >= 0 && file.commit();
}

QColor Settings::tokenColor(const QString& type, bool isDark) const
{
	const QString own = (isDark ? darkColors : lightColors)[type].toString();
	if (!own.isEmpty())
		return QColor::fromString(own);

	struct Colors
	{
		QRgb light;
		QRgb dark;
	};
	static constexpr Colors typeColors = { 0x267f99, 0x4ec9b0 };
	static constexpr Colors functionColors = { 0x795e26, 0xdcdcaa };
	static constexpr Colors memberColors = { 0x7a1f5c, 0xc8a0dc };
	static constexpr Colors constantColors = { 0x0070c1, 0x4fc1ff };
	static const QHash<QString, Colors> colors = {
		{ QStringLiteral("namespace"), { 0x5f6a6a, 0xa9b7b7 } },
		{ QStringLiteral("type"), typeColors }, { QStringLiteral("class"), typeColors }, { QStringLiteral("struct"), typeColors },
		{ QStringLiteral("enum"), typeColors }, { QStringLiteral("interface"), typeColors },
		{ QStringLiteral("typeParameter"), typeColors }, { QStringLiteral("concept"), typeColors },
		{ QStringLiteral("function"), functionColors }, { QStringLiteral("method"), functionColors },
		{ QStringLiteral("property"), memberColors }, { QStringLiteral("event"), memberColors },
		{ QStringLiteral("enumMember"), constantColors },
		{ QStringLiteral("parameter"), { 0x8a4b08, 0xe0b080 } },
		{ QStringLiteral("macro"), { 0x6f42c1, 0xbd93f9 } }, { QStringLiteral("decorator"), functionColors },
		{ QStringLiteral("comment"), { 0x909090, 0x808080 } } }; // clangd's for code that the preprocessor leaves out
	const auto found = colors.constFind(type);
	return (found == colors.cend()) ? QColor() : QColor(isDark ? found->dark : found->light);
}

QString languageIdOf(const QString& path, int langType)
{
	const QString name = QFileInfo(path).fileName();
	for (const QLatin1String own : { QLatin1String("go.mod"), QLatin1String("go.work"), QLatin1String("go.sum") })
	{
		if (name == own)
			return own;
	}

	static const QHash<int, QString> ids = {
		{ L_PHP, QStringLiteral("php") }, { L_C, QStringLiteral("c") }, { L_CPP, QStringLiteral("cpp") }, { L_CS, QStringLiteral("csharp") },
		{ L_OBJC, QStringLiteral("objective-c") }, { L_JAVA, QStringLiteral("java") }, { L_HTML, QStringLiteral("html") },
		{ L_XML, QStringLiteral("xml") }, { L_MAKEFILE, QStringLiteral("makefile") }, { L_PASCAL, QStringLiteral("pascal") },
		{ L_BATCH, QStringLiteral("bat") }, { L_INI, QStringLiteral("ini") }, { L_SQL, QStringLiteral("sql") }, { L_MSSQL, QStringLiteral("sql") },
		{ L_VB, QStringLiteral("vb") }, { L_CSS, QStringLiteral("css") }, { L_PERL, QStringLiteral("perl") }, { L_PYTHON, QStringLiteral("python") },
		{ L_LUA, QStringLiteral("lua") }, { L_TEX, QStringLiteral("tex") }, { L_LATEX, QStringLiteral("latex") },
		{ L_FORTRAN, QStringLiteral("fortran") }, { L_FORTRAN_77, QStringLiteral("fortran") }, { L_BASH, QStringLiteral("shellscript") },
		{ L_TCL, QStringLiteral("tcl") }, { L_LISP, QStringLiteral("lisp") }, { L_SCHEME, QStringLiteral("scheme") }, { L_ASM, QStringLiteral("asm") },
		{ L_DIFF, QStringLiteral("diff") }, { L_RUBY, QStringLiteral("ruby") }, { L_VHDL, QStringLiteral("vhdl") }, { L_CAML, QStringLiteral("ocaml") },
		{ L_ADA, QStringLiteral("ada") }, { L_VERILOG, QStringLiteral("verilog") }, { L_MATLAB, QStringLiteral("matlab") },
		{ L_HASKELL, QStringLiteral("haskell") }, { L_CMAKE, QStringLiteral("cmake") }, { L_YAML, QStringLiteral("yaml") },
		{ L_D, QStringLiteral("d") }, { L_POWERSHELL, QStringLiteral("powershell") }, { L_R, QStringLiteral("r") },
		{ L_COFFEESCRIPT, QStringLiteral("coffeescript") }, { L_JSON, QStringLiteral("json") }, { L_JSON5, QStringLiteral("json5") },
		{ L_JS_EMBEDDED, QStringLiteral("javascript") }, { L_JAVASCRIPT, QStringLiteral("javascript") }, { L_TYPESCRIPT, QStringLiteral("typescript") },
		{ L_SWIFT, QStringLiteral("swift") }, { L_ERLANG, QStringLiteral("erlang") }, { L_NIM, QStringLiteral("nim") }, { L_RUST, QStringLiteral("rust") },
		{ L_GDSCRIPT, QStringLiteral("gdscript") }, { L_GOLANG, QStringLiteral("go") }, { L_RAKU, QStringLiteral("raku") }, { L_TOML, QStringLiteral("toml") } };
	return ids.value(langType, QStringLiteral("plaintext"));
}

}
