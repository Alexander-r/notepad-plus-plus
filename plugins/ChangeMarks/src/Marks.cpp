#include "Marks.h"

#include <QAbstractScrollArea>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QSaveFile>

#include <cmath>
#include <vector>

#include "Popup.h"
#include "Text.h"

namespace npp
{
	extern NppData data;
}

namespace changes
{

namespace
{
	constexpr int margin = 5; // the first one that neither Notepad++ nor the Golang plugin has
	constexpr int ownMargin = 2; // Notepad++'s Change History
	constexpr int marginWidth = 4; // which the marks fill, up to the highlight of the caret's line
	constexpr LRESULT maximumSize = 20 * 1024 * 1024;

	enum Marker { addedMarker, changedMarker, removedAboveMarker, removedBelowMarker, markerCount };

	LRESULT send(UINT message, WPARAM wParam = 0, LPARAM lParam = 0)
	{
		return ::SendMessage(npp::data._nppHandle, message, wParam, lParam);
	}

	LRESULT sci(HWND editor, UINT message, WPARAM wParam = 0, LPARAM lParam = 0)
	{
		return ::SendMessage(editor, message, wParam, lParam);
	}

	QList<HWND> editors()
	{
		return { npp::data._scintillaMainHandle, npp::data._scintillaSecondHandle };
	}

	HWND currentEditor()
	{
		int which = 0;
		send(NPPM_GETCURRENTSCINTILLA, 0, reinterpret_cast<LPARAM>(&which));
		return (which == 1) ? npp::data._scintillaSecondHandle : npp::data._scintillaMainHandle;
	}

	UINT_PTR bufferIn(HWND editor) // or 0 while it is hidden
	{
		if (editor == currentEditor())
			return static_cast<UINT_PTR>(send(NPPM_GETCURRENTBUFFERID));
		const int view = (editor == npp::data._scintillaSecondHandle) ? SUB_VIEW : MAIN_VIEW;
		const LRESULT index = send(NPPM_GETCURRENTDOCINDEX, 0, view);
		return (index < 0) ? 0 : static_cast<UINT_PTR>(send(NPPM_GETBUFFERIDFROMPOS, static_cast<WPARAM>(index), view));
	}

	QString pathOf(UINT_PTR buffer)
	{
		const LRESULT length = buffer ? send(NPPM_GETFULLPATHFROMBUFFERID, buffer, 0) : 0;
		if (length <= 0)
			return QString();
		std::vector<wchar_t> path(static_cast<size_t>(length) + 1, L'\0');
		send(NPPM_GETFULLPATHFROMBUFFERID, buffer, reinterpret_cast<LPARAM>(path.data()));
		const QString text = QDir::fromNativeSeparators(QString::fromWCharArray(path.data()));
		return QDir::isAbsolutePath(text) && !text.startsWith(u':') ? text : QString(); // a document without a file has only a name
	}

	QByteArray textOf(HWND editor)
	{
		return QByteArray(reinterpret_cast<const char*>(sci(editor, SCI_GETCHARACTERPOINTER)), static_cast<qsizetype>(sci(editor, SCI_GETLENGTH)));
	}

	bool isUtf8(HWND editor)
	{
		return sci(editor, SCI_GETCODEPAGE) == SC_CP_UTF8;
	}

	QByteArray contentOf(const QString& path)
	{
		QFile file(path);
		return (file.size() <= maximumSize && file.open(QIODevice::ReadOnly)) ? file.readAll() : QByteArray();
	}

	QColor editorBackground()
	{
		const LRESULT value = send(NPPM_GETEDITORDEFAULTBACKGROUNDCOLOR);
		return QColor(static_cast<int>(value & 0xFF), static_cast<int>((value >> 8) & 0xFF), static_cast<int>((value >> 16) & 0xFF));
	}

	LPARAM colorOf(const QColor& color)
	{
		return color.red() | (color.green() << 8) | (color.blue() << 16);
	}

	const char* endOfLine(HWND editor)
	{
		const LRESULT mode = sci(editor, SCI_GETEOLMODE);
		return (mode == SC_EOL_CRLF) ? "\r\n" : (mode == SC_EOL_CR) ? "\r" : "\n";
	}
}

// ---- Settings ----

void Settings::load(const QString& path)
{
	const QJsonObject json = QJsonDocument::fromJson(contentOf(path)).object();
	isShown = json[u"show"].toBool(isShown);
	usesGit = json[u"compareWithGit"].toBool(usesGit);
	hidesOwn = json[u"hideChangeHistoryMargin"].toBool(hidesOwn);
}

bool Settings::save(const QString& path) const
{
	QDir().mkpath(QFileInfo(path).path());
	QSaveFile file(path);
	const QJsonObject json{ { QStringLiteral("show"), isShown }, { QStringLiteral("compareWithGit"), usesGit }, { QStringLiteral("hideChangeHistoryMargin"), hidesOwn } };
	return file.open(QIODevice::WriteOnly) && file.write(QJsonDocument(json).toJson()) >= 0 && file.commit();
}

QString Marks::settingsPath() const
{
	std::vector<wchar_t> text(4097, L'\0');
	send(NPPM_GETPLUGINSCONFIGDIR, text.size() - 1, reinterpret_cast<LPARAM>(text.data()));
	return QString::fromWCharArray(text.data()) + QStringLiteral("/ChangeMarks.json");
}

// ---- Life ----

Marks::Marks(std::function<void(Option, bool)> check, const QSet<UINT_PTR>& restored) : _check(std::move(check)), _restored(restored)
{
	_timer.setSingleShot(true);
	connect(&_timer, &QTimer::timeout, this, &Marks::refresh);
	connect(&_git, &Git::changed, this, [this](const QString& repository)
	{
		for (Document& document : _documents)
		{
			if (document.repository == repository)
				document.isCommittedKnown = false; // it is asked for when the document is shown
		}
		_timer.start(0);
	});
}

Marks::~Marks()
{
	npp::data._nppHandle->removeEventFilter(this);
	delete _popup;
}

void Marks::start()
{
	_settings.load(settingsPath());
	_check(shownOption, _settings.isShown);
	_check(gitOption, _settings.usesGit);
	_check(ownOption, _settings.hidesOwn);
	_isReady = true;
	npp::data._nppHandle->installEventFilter(this);
	refresh();
}

void Marks::toggle(Option option)
{
	bool& value = (option == shownOption) ? _settings.isShown : (option == gitOption) ? _settings.usesGit : _settings.hidesOwn;
	value = !value;
	_check(option, value);
	_settings.save(settingsPath());
	refresh();
}

bool Marks::eventFilter(QObject* watched, QEvent* event)
{
	// A commit may have been made elsewhere in a way that the watching has missed
	if (event->type() == QEvent::WindowActivate && watched == npp::data._nppHandle && _isReady && _settings.isShown && _settings.usesGit)
	{
		for (HWND editor : editors())
		{
			if (const BufferId buffer = bufferIn(editor); _documents.contains(buffer))
				askGit(editor, buffer);
		}
	}
	return QObject::eventFilter(watched, event);
}

void Marks::handleNotification(const SCNotification& notification)
{
	if (!_isReady)
		return;
	const auto buffer = static_cast<BufferId>(notification.nmhdr.idFrom);
	switch (notification.nmhdr.code)
	{
		case NPPN_BUFFERACTIVATED:
			refresh();
			break;
		case NPPN_FILESAVED:
			if (const auto document = _documents.find(buffer); document != _documents.end())
			{
				document->isSavedUnseen = true;
				refresh();
			}
			break;
		case NPPN_FILERENAMED:
			_timer.start(0);
			break;
		case NPPN_FILECLOSED:
			_documents.remove(buffer);
			break;
		case NPPN_SNAPSHOTDIRTYFILELOADED:
			_restored.insert(buffer);
			break;
		case NPPN_WORDSTYLESUPDATED:
		case NPPN_DARKMODECHANGED:
			if (_firstMarker >= 0)
			{
				for (HWND editor : editors())
					defineMarkers(editor);
			}
			break;
		case SCN_ZOOM:
			if (_firstMarker >= 0)
				defineMarkers(static_cast<HWND>(notification.nmhdr.hwndFrom));
			break;
		// Also what Notepad++ changes without telling, such as a reload in the other view
		case SCN_UPDATEUI:
			if ((notification.updated & SC_UPDATE_CONTENT) && !_timer.isActive())
				_timer.start(_delay);
			break;
		case SCN_MARGINCLICK:
			if (notification.margin == margin && editors().contains(static_cast<HWND>(notification.nmhdr.hwndFrom)))
			{
				refresh();
				auto editor = static_cast<HWND>(notification.nmhdr.hwndFrom);
				const auto line = static_cast<int>(sci(editor, SCI_LINEFROMPOSITION, static_cast<WPARAM>(notification.position)));
				if (const Hunk* hunk = hunkAt(editor, line))
					showPopup(editor, Hunk(*hunk));
			}
			break;
		default:
			break;
	}
}

// ---- What has changed ----

void Marks::refresh()
{
	_timer.stop();
	QElapsedTimer elapsed;
	elapsed.start();
	QSet<BufferId> done; // a document may be in both
	for (HWND editor : editors())
	{
		setUpMargin(editor);
		const BufferId buffer = bufferIn(editor);
		if (!buffer || done.contains(buffer) || _firstMarker < 0)
			continue;
		done.insert(buffer);
		update(editor, buffer);
	}
	_delay = static_cast<int>(qBound(qint64(200), elapsed.elapsed() * 10, qint64(3000)));
}

void Marks::update(HWND editor, BufferId buffer)
{
	const QString path = pathOf(buffer);
	if (path.isEmpty() || sci(editor, SCI_GETLENGTH) > maximumSize || !_settings.isShown)
	{
		if (const auto document = _documents.find(buffer); document != _documents.end() && document->isMarked)
		{
			mark(editor, {});
			document->isMarked = false;
		}
		if (path.isEmpty())
			_documents.remove(buffer);
		if (_settings.isShown) // or else it goes on being followed, for when the marks are shown again
			return;
		if (path.isEmpty() || sci(editor, SCI_GETLENGTH) > maximumSize)
			return;
	}

	const QByteArray text = textOf(editor);
	auto known = _documents.find(buffer);
	if (known != _documents.end() && known->isRestored && (known->isSavedUnseen || text == known->disk)) // saved, or reloaded
		known->isRestored = false;
	const bool isChanged = sci(editor, SCI_GETMODIFY) != 0 || (known != _documents.end() && known->isRestored) || _restored.contains(buffer);
	if (known == _documents.end() || known->path != path)
	{
		Document document;
		document.path = path;
		document.disk = text;
		document.isRestored = _restored.remove(buffer);
		if (isChanged && QFileInfo(path).isFile()) // so the file itself is asked
			document.disk = editorText(contentOf(path), isUtf8(editor), QByteArray(), QByteArray()).value_or(text);
		document.base = document.disk;
		known = _documents.insert(buffer, document);
	}
	else if (!isChanged && text != known->disk)
	{
		// Saved, or else read again from the disk, after which what came new is of interest
		known->base = known->isSavedUnseen ? text : known->disk;
		known->isReloaded = !known->isSavedUnseen;
		known->disk = text;
	}
	else if (!isChanged && known->isSavedUnseen) // the same text, so what a reload brought is known by now
	{
		known->base = text;
		known->isReloaded = false;
	}
	if (!isChanged)
		known->isSavedUnseen = false;

	if (_settings.usesGit && !known->isCommittedKnown)
		askGit(editor, buffer);
	known = _documents.find(buffer); // as that may have answered at once
	if (!_settings.isShown)
		return;
	const bool isWaiting = _settings.usesGit && !known->isCommittedKnown && !known->isMarked;
	if (isWaiting) // rather than show the other marks for a moment
		return;
	const QByteArray base = (_settings.usesGit && known->committed) ? *known->committed : known->base;
	if (known->isMarked && text == known->text && base == known->compared)
	{
		if (!areMarked(editor, known->hunks))
			mark(editor, known->hunks);
		return;
	}
	known->text = text;
	known->compared = base;
	known->isMarked = true;
	known->hunks = (base == text) ? QList<Hunk>() : differences(linesOf(known->compared), linesOf(known->text));
	mark(editor, known->hunks);
}

void Marks::askGit(HWND editor, BufferId buffer)
{
	Document& document = _documents[buffer];
	const QString path = QFileInfo(document.path).canonicalFilePath(); // where a link leads to
	document.request = ++_requests;
	document.repository = path.isEmpty() ? QString() : Git::repositoryOf(path);
	if (document.repository.isEmpty())
	{
		document.isCommittedKnown = true;
		document.committed.reset();
		return;
	}
	_git.read(path, [this, buffer, request = document.request, isUtf8Editor = isUtf8(editor)](const std::optional<QByteArray>& content)
	{
		const auto known = _documents.find(buffer);
		if (known == _documents.end() || known->request != request)
			return;
		known->isCommittedKnown = true;
		known->committed.reset();
		// Of a file in Git LFS the commit has only its number
		if (content && content->size() <= maximumSize && !content->startsWith("version https://git-lfs.github.com/spec/"))
		{
			const bool isPlain = !content->contains('\0') && content->isValidUtf8();
			QByteArray committed = *content;
#ifdef Q_OS_WIN
			// Git for Windows keeps files with LF and gives them CRLF in the folder, unless told otherwise, and then does not
			// take that for a change either
			if (isPlain && !committed.contains('\r') && known->disk.contains("\r\n"))
				committed.replace("\n", "\r\n");
#endif
			known->committed = editorText(committed, isUtf8Editor, isPlain ? QByteArray() : contentOf(known->path), known->disk);
		}
		_timer.start(0);
	});
}

// ---- The margin ----

void Marks::setUpMargin(HWND editor)
{
	if (_firstMarker < 0)
	{
		int first = 0;
		if (!_settings.isShown || !send(NPPM_ALLOCATEMARKER, markerCount, reinterpret_cast<LPARAM>(&first)))
			return;
		_firstMarker = first;
		for (HWND one : editors())
		{
			if (sci(one, SCI_GETMARGINS) <= margin)
				sci(one, SCI_SETMARGINS, margin + 1);
			sci(one, SCI_SETMARGINTYPEN, margin, SC_MARGIN_BACK);
			sci(one, SCI_SETMARGINMASKN, margin, static_cast<LPARAM>(((1U << markerCount) - 1) << first));
			sci(one, SCI_SETMARGINSENSITIVEN, margin, true);
			sci(one, SCI_SETMARGINCURSORN, margin, SC_CURSORARROW);
			defineMarkers(one);
		}
	}
	const int width = _settings.isShown ? marginWidth : 0;
	if (sci(editor, SCI_GETMARGINWIDTHN, margin) != width)
		sci(editor, SCI_SETMARGINWIDTHN, margin, width);
	hideOwnMargin(editor);
}

// The marks of Notepad++'s Change History beside these would tell half of the same in other colours. Scintilla colours the
// whole line for a marker whose margin is not shown, so they are made empty too. They stay there for the commands in the
// Search menu.
void Marks::hideOwnMargin(HWND editor)
{
	const auto width = static_cast<int>(sci(editor, SCI_GETMARGINWIDTHN, ownMargin));
	if (_settings.isShown && _settings.hidesOwn)
	{
		if (width <= 0)
			return;
		OwnMargin own;
		own.width = width;
		for (WPARAM marker = SC_MARKNUM_HISTORY_REVERTED_TO_ORIGIN; marker <= SC_MARKNUM_HISTORY_REVERTED_TO_MODIFIED; ++marker)
		{
			const LRESULT symbol = sci(editor, SCI_MARKERSYMBOLDEFINED, marker);
			own.symbols.append(symbol == SC_MARK_EMPTY ? SC_MARK_BAR : symbol); // it may be hidden again after the Preferences
			sci(editor, SCI_MARKERDEFINE, marker, SC_MARK_EMPTY);
		}
		_ownMargins.insert(editor, own);
		sci(editor, SCI_SETMARGINWIDTHN, ownMargin, 0);
	}
	else if (const auto hidden = _ownMargins.constFind(editor); hidden != _ownMargins.cend())
	{
		for (qsizetype i = 0; i < hidden->symbols.size(); ++i)
			sci(editor, SCI_MARKERDEFINE, static_cast<WPARAM>(SC_MARKNUM_HISTORY_REVERTED_TO_ORIGIN + i), hidden->symbols[i]);
		if (width == 0)
			sci(editor, SCI_SETMARGINWIDTHN, ownMargin, hidden->width);
		_ownMargins.erase(hidden);
	}
}

void Marks::defineMarkers(HWND editor)
{
	if (!editors().contains(editor))
		return;
	const bool isDark = editorBackground().lightness() < 128;
	const QColor green(isDark ? 0x3fb950 : 0x2da44e);
	const QColor blue(isDark ? 0x58a6ff : 0x3b82d6);
	const QColor red(isDark ? 0xf85149 : 0xcf222e);
	for (const auto& [marker, color] : { std::pair(addedMarker, green), std::pair(changedMarker, blue) })
	{
		const auto number = static_cast<WPARAM>(_firstMarker + marker);
		sci(editor, SCI_MARKERDEFINE, number, SC_MARK_FULLRECT);
		sci(editor, SCI_MARKERSETBACK, number, colorOf(color));
		sci(editor, SCI_MARKERSETFORE, number, colorOf(color));
	}
	// Lines that are gone have a wedge between those that were around them, which is as high as a line to be at its edge
	const double scale = editor->devicePixelRatioF();
	const auto height = static_cast<int>(sci(editor, SCI_TEXTHEIGHT, 0));
	for (const Marker marker : { removedAboveMarker, removedBelowMarker })
	{
		QImage image(static_cast<int>(std::lround(marginWidth * scale)), static_cast<int>(std::lround(height * scale)), QImage::Format_RGBA8888);
		image.fill(Qt::transparent);
		QPainter painter(&image);
		painter.setRenderHint(QPainter::Antialiasing);
		painter.scale(image.width() / static_cast<double>(marginWidth), image.height() / static_cast<double>(height));
		painter.setPen(Qt::NoPen);
		painter.setBrush(red);
		const double edge = (marker == removedAboveMarker) ? 0 : height;
		const double side = (marker == removedAboveMarker) ? 6 : -6;
		painter.drawPolygon(QPolygonF({ QPointF(0, edge), QPointF(marginWidth, edge), QPointF(0, edge + side) }));
		painter.end();
		sci(editor, SCI_RGBAIMAGESETWIDTH, static_cast<WPARAM>(image.width()));
		sci(editor, SCI_RGBAIMAGESETHEIGHT, static_cast<WPARAM>(image.height()));
		sci(editor, SCI_RGBAIMAGESETSCALE, static_cast<WPARAM>(std::lround(scale * 100)));
		sci(editor, SCI_MARKERDEFINERGBAIMAGE, static_cast<WPARAM>(_firstMarker + marker), reinterpret_cast<LPARAM>(image.constBits()));
	}
	sci(editor, SCI_RGBAIMAGESETSCALE, 100); // as others take it to be
}

QList<std::pair<LRESULT, int>> Marks::marksOf(HWND editor, const QList<Hunk>& hunks) const
{
	QList<std::pair<LRESULT, int>> marks;
	const LRESULT lineCount = sci(editor, SCI_GETLINECOUNT);
	for (const Hunk& hunk : hunks)
	{
		if (hunk.count == 0)
		{
			const bool isAtEnd = hunk.start >= lineCount;
			marks.append({ isAtEnd ? lineCount - 1 : hunk.start, _firstMarker + (isAtEnd ? removedBelowMarker : removedAboveMarker) });
		}
		for (qsizetype line = hunk.start; line < hunk.start + hunk.count; ++line)
			marks.append({ line, _firstMarker + (hunk.oldCount == 0 ? addedMarker : changedMarker) });
	}
	return marks;
}

// Loading a file again removes them, and so does editing a line away, which Undo does not bring back
bool Marks::areMarked(HWND editor, const QList<Hunk>& hunks) const
{
	const unsigned mask = ((1U << markerCount) - 1) << _firstMarker;
	LRESULT line = -1;
	for (const auto& [expected, marker] : marksOf(editor, hunks))
	{
		line = sci(editor, SCI_MARKERNEXT, static_cast<WPARAM>(line + 1), mask);
		if (line != expected || (static_cast<unsigned>(sci(editor, SCI_MARKERGET, static_cast<WPARAM>(line))) & mask) != (1U << marker))
			return false;
	}
	return sci(editor, SCI_MARKERNEXT, static_cast<WPARAM>(line + 1), mask) < 0;
}

void Marks::mark(HWND editor, const QList<Hunk>& hunks)
{
	for (int marker = 0; marker < markerCount; ++marker)
		sci(editor, SCI_MARKERDELETEALL, static_cast<WPARAM>(_firstMarker + marker));
	for (const auto& [line, marker] : marksOf(editor, hunks))
		sci(editor, SCI_MARKERADD, static_cast<WPARAM>(line), marker);
}

// ---- Commands ----

Marks::Document* Marks::documentIn(HWND editor)
{
	const auto document = _documents.find(bufferIn(editor));
	return (document == _documents.end() || !document->isMarked || !_settings.isShown) ? nullptr : &*document;
}

const Hunk* Marks::hunkAt(HWND editor, int line)
{
	const Document* document = documentIn(editor);
	if (!document)
		return nullptr;
	const LRESULT lineCount = sci(editor, SCI_GETLINECOUNT);
	for (const Hunk& hunk : document->hunks)
	{
		const qsizetype first = (hunk.start >= lineCount) ? lineCount - 1 : hunk.start;
		if (line >= first && line < first + qMax<qsizetype>(1, hunk.count))
			return &hunk;
	}
	return nullptr;
}

void Marks::goTo(int step)
{
	HWND editor = currentEditor();
	refresh();
	const Document* document = documentIn(editor);
	if (!document || document->hunks.isEmpty())
		return;
	const LRESULT caret = sci(editor, SCI_LINEFROMPOSITION, static_cast<WPARAM>(sci(editor, SCI_GETCURRENTPOS)));
	const LRESULT last = sci(editor, SCI_GETLINECOUNT) - 1;
	const QList<Hunk>& hunks = document->hunks;
	LRESULT line = qMin<LRESULT>(last, (step > 0) ? hunks.first().start : hunks.last().start); // from the other end, if there is none
	for (qsizetype i = 0; i < hunks.size(); ++i)
	{
		const LRESULT start = qMin<LRESULT>(last, hunks[step > 0 ? i : hunks.size() - 1 - i].start);
		if (step > 0 ? start > caret : start < caret)
		{
			line = start;
			break;
		}
	}
	sci(editor, SCI_ENSUREVISIBLE, static_cast<WPARAM>(line));
	sci(editor, SCI_GOTOLINE, static_cast<WPARAM>(line));
	sci(editor, SCI_VERTICALCENTRECARET);
}

void Marks::showPrevious()
{
	HWND editor = currentEditor();
	refresh();
	if (const Hunk* hunk = hunkAt(editor, static_cast<int>(sci(editor, SCI_LINEFROMPOSITION, static_cast<WPARAM>(sci(editor, SCI_GETCURRENTPOS))))))
		showPopup(editor, Hunk(*hunk));
}

void Marks::revert()
{
	HWND editor = currentEditor();
	refresh();
	if (const Hunk* hunk = hunkAt(editor, static_cast<int>(sci(editor, SCI_LINEFROMPOSITION, static_cast<WPARAM>(sci(editor, SCI_GETCURRENTPOS))))))
		revert(editor, Hunk(*hunk));
}

void Marks::clear()
{
	HWND editor = currentEditor();
	refresh();
	if (Document* document = documentIn(editor); document && !(_settings.usesGit && document->committed))
	{
		document->base = document->text;
		document->isReloaded = false;
		refresh();
	}
}

void Marks::showPopup(HWND editor, const Hunk& hunk)
{
	const Document* document = documentIn(editor);
	if (!document)
		return;
	const QList<QByteArrayView> oldLines = linesOf(document->compared);
	QByteArrayList lines;
	for (qsizetype i = hunk.oldStart; i < hunk.oldStart + hunk.oldCount; ++i)
		lines.append(oldLines[i].toByteArray());
	const QByteArray bytes = lines.join('\n');
	const QString since = (_settings.usesGit && document->committed) ? tr("since the last commit") : document->isReloaded ? tr("since it was reloaded") : tr("since it was saved");
	const QString title = (hunk.oldCount == 0) ? tr("New %1").arg(since) : (hunk.count == 0) ? tr("Removed %1").arg(since) : tr("Changed %1").arg(since);

	delete _popup;
	_popup = new Popup(editor);
	connect(_popup, &Popup::revertRequested, this, [this, editor, hunk]()
	{
		refresh();
		const Document* now = documentIn(editor);
		if (now && now->hunks.contains(hunk)) // it may have changed meanwhile
			revert(editor, hunk);
	});
	connect(_popup, &Popup::moveRequested, this, [this](int step)
	{
		goTo(step);
		QTimer::singleShot(0, this, &Marks::showPrevious); // which deletes the one that asks
	});

	const LRESULT line = qMin<LRESULT>(sci(editor, SCI_GETLINECOUNT) - 1, hunk.count ? hunk.start + hunk.count - 1 : hunk.start);
	const LRESULT position = sci(editor, SCI_POSITIONFROMLINE, static_cast<WPARAM>(line));
	const auto* area = qobject_cast<QAbstractScrollArea*>(editor);
	const QWidget* viewport = area ? area->viewport() : editor;
	const auto height = static_cast<int>(sci(editor, SCI_TEXTHEIGHT, static_cast<WPARAM>(line)));
	const int bottom = static_cast<int>(sci(editor, SCI_POINTYFROMPOSITION, 0, position)) + (hunk.count ? height : 0);
	const QPoint at(static_cast<int>(sci(editor, SCI_POINTXFROMPOSITION, 0, position)), qBound(0, bottom, viewport->height()));
	char name[256]{};
	sci(editor, SCI_STYLEGETFONT, STYLE_DEFAULT, reinterpret_cast<LPARAM>(name));
	QFont font(QString::fromUtf8(name));
	font.setPointSize(qMax(4, static_cast<int>(sci(editor, SCI_STYLEGETSIZE, STYLE_DEFAULT) + sci(editor, SCI_GETZOOM))));
	_popup->showText(title, isUtf8(editor) ? QString::fromUtf8(bytes) : QString::fromLatin1(bytes), font, viewport->mapToGlobal(at), !sci(editor, SCI_GETREADONLY));
}

void Marks::revert(HWND editor, const Hunk& hunk)
{
	const Document* document = documentIn(editor);
	if (!document || sci(editor, SCI_GETREADONLY))
		return;
	const QByteArray end = endOfLine(editor);
	const QList<QByteArrayView> oldLines = linesOf(document->compared);
	QByteArrayList lines;
	for (qsizetype i = hunk.oldStart; i < hunk.oldStart + hunk.oldCount; ++i)
		lines.append(oldLines[i].toByteArray());
	const LRESULT lineCount = sci(editor, SCI_GETLINECOUNT);
	const LRESULT after = hunk.start + hunk.count;
	LRESULT from = 0;
	LRESULT to = sci(editor, SCI_GETLENGTH);
	QByteArray text = lines.join(end);
	if (after < lineCount) // each with its end
	{
		from = sci(editor, SCI_POSITIONFROMLINE, static_cast<WPARAM>(hunk.start));
		to = sci(editor, SCI_POSITIONFROMLINE, static_cast<WPARAM>(after));
		if (!lines.isEmpty())
			text += end;
	}
	else if (hunk.start > 0) // the last line has no end, so each is put in with the one before it
	{
		from = sci(editor, SCI_GETLINEENDPOSITION, static_cast<WPARAM>(hunk.start - 1));
		if (!lines.isEmpty())
			text.prepend(end);
	}
	sci(editor, SCI_BEGINUNDOACTION);
	sci(editor, SCI_SETTARGETRANGE, static_cast<WPARAM>(from), to);
	sci(editor, SCI_REPLACETARGET, static_cast<WPARAM>(text.size()), reinterpret_cast<LPARAM>(text.constData()));
	sci(editor, SCI_ENDUNDOACTION);
	sci(editor, SCI_GOTOPOS, static_cast<WPARAM>(sci(editor, SCI_POSITIONFROMLINE, static_cast<WPARAM>(hunk.start))));
	refresh();
}

}
