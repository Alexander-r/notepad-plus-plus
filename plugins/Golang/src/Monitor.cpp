#include "Monitor.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLocale>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QSet>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#ifdef Q_OS_WIN
#include <QCoreApplication>

#include "windows/WindowsProcesses.h"
#else
#include <unistd.h>
#endif

#include "GoOutput.h"
#include "Npp.h"
#include "Theme.h"

namespace golang
{

namespace
{
	constexpr double shownSeconds = 120;
	constexpr int keptUsages = 3600;

	QByteArray contentOf(const QString& path)
	{
		QFile file(path);
		return file.open(QIODevice::ReadOnly | QIODevice::Unbuffered) ? file.readAll() : QByteArray();
	}

#ifndef Q_OS_WIN
	// The process, and those that it and they have started
	QList<qint64> treeOf(qint64 process)
	{
		QList<qint64> all{ process };
		for (qsizetype i = 0; i < all.size(); ++i)
		{
			const QString tasks = QStringLiteral("/proc/%1/task").arg(all[i]);
			for (const QString& task : QDir(tasks).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
			{
				for (const QByteArray& child : contentOf(tasks + u'/' + task + QStringLiteral("/children")).simplified().split(' '))
				{
					if (const qint64 id = child.toLongLong(); id > 0 && !all.contains(id))
						all.append(id);
				}
			}
		}
		return all;
	}
#endif

	QString bytes(double value) { return formatValue(value, QStringLiteral("space/bytes")); }
	QString bytesPerSecond(double value) { return bytes(value) + QStringLiteral("/s"); }
	QString number(double value) { return QLocale().toString(qRound64(value)); }
	QString percent(double value) { return QStringLiteral("%1 %").arg(value, 0, 'f', value < 10 ? 1 : 0); }

	enum Chart { cpuChart, memoryChart, goroutinesChart, heapChart, collectionsChart, threadsChart, filesChart, readChart, writeChart };
}

#ifdef Q_OS_WIN
// ---- Asking Windows ----

std::optional<Usage> UsageReader::read()
{
	const double now = static_cast<double>(_clock.nsecsElapsed()) / 1e9;
	const double passed = now - _lastSeconds;
	Usage usage;
	usage.seconds = now;
	QHash<qint64, Counters> counters;
	QHash<qint64, quint64> started; // when the ones of the tree did
	const QList<windows::ProcessEntry> entries = windows::processes();
	for (QList<qint64> tree{ _process }; !tree.isEmpty();)
	{
		const qint64 id = tree.takeFirst();
		const std::optional<windows::ProcessUsage> one = windows::usageOf(id);
		if (!one)
		{
			if (id == _process)
				return std::nullopt;
			continue;
		}
		started.insert(id, one->started);
		for (const windows::ProcessEntry& entry : entries)
		{
			if (entry.id == id)
			{
				// The parent of a process may have ended, and its number may be another's by now, which is then younger
				if (id != _process && started.value(entry.parent) > one->started)
				{
					started.remove(id);
					break;
				}
				usage.threads += entry.threads;
			}
		}
		if (!started.contains(id))
			continue;
		for (const windows::ProcessEntry& entry : entries)
		{
			if (entry.parent == id && entry.id != id && !started.contains(entry.id) && !tree.contains(entry.id))
				tree.append(entry.id);
		}
		usage.memory += one->memory;
		usage.files += one->handles;
		Counters& counter = counters[id];
		counter = { one->time, one->read, one->written };
		if (const auto last = _last.constFind(id); last != _last.cend() && passed > 0)
		{
			usage.cpu += static_cast<double>(counter.ticks - last->ticks) / 1e7 / passed * 100;
			usage.read += static_cast<double>(counter.read - last->read) / passed;
			usage.written += static_cast<double>(counter.written - last->written) / passed;
		}
	}
	_last = counters;
	_lastSeconds = now;
	return usage;
}

QList<RunningProcess> runningProcesses()
{
	QList<RunningProcess> processes;
	for (const windows::ProcessEntry& entry : windows::processes())
	{
		if (entry.id == QCoreApplication::applicationPid() || !windows::usageOf(entry.id))
			continue;
		RunningProcess process;
		process.id = entry.id;
		process.name = entry.name;
		process.command = windows::programOf(entry.id);
		// Go puts the ID of the build at the start of every program's code
		QFile program(process.command);
		process.isGo = program.open(QIODevice::ReadOnly) && program.read(64 * 1024).contains("Go build ID: ");
		processes.append(process);
	}
	std::sort(processes.begin(), processes.end(), [](const RunningProcess& a, const RunningProcess& b)
	{
		return std::tuple(!a.isGo, -a.id) < std::tuple(!b.isGo, -b.id);
	});
	return processes;
}
#else
// ---- Reading /proc ----

std::optional<Usage> UsageReader::read()
{
	static const double ticksPerSecond = static_cast<double>(::sysconf(_SC_CLK_TCK));
	static const double pageSize = static_cast<double>(::sysconf(_SC_PAGESIZE));
	const double now = static_cast<double>(_clock.nsecsElapsed()) / 1e9;
	const double passed = now - _lastSeconds;
	Usage usage;
	usage.seconds = now;
	QHash<qint64, Counters> counters;
	for (const qint64 id : treeOf(_process))
	{
		const QString folder = QStringLiteral("/proc/%1/").arg(id);
		const QByteArray stat = contentOf(folder + QStringLiteral("stat"));
		// The name, in brackets, may have anything in it
		const QList<QByteArray> fields = stat.mid(stat.lastIndexOf(')') + 2).split(' ');
		if (fields.size() < 22 || fields[0] == "Z" || fields[0] == "X")
		{
			if (id == _process)
				return std::nullopt;
			continue;
		}
		Counters& counter = counters[id];
		counter.ticks = fields[11].toULongLong() + fields[12].toULongLong();
		usage.threads += fields[17].toDouble();
		usage.memory += fields[21].toDouble() * pageSize;
		usage.files += static_cast<double>(QDir(folder + QStringLiteral("fd")).entryList(QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot).size());
		for (const QByteArray& line : contentOf(folder + QStringLiteral("io")).split('\n'))
		{
			if (line.startsWith("read_bytes: "))
				counter.read = line.mid(12).toULongLong();
			else if (line.startsWith("write_bytes: "))
				counter.written = line.mid(13).toULongLong();
		}
		if (const auto last = _last.constFind(id); last != _last.cend() && passed > 0)
		{
			usage.cpu += static_cast<double>(counter.ticks - last->ticks) / ticksPerSecond / passed * 100;
			usage.read += static_cast<double>(counter.read - last->read) / passed;
			usage.written += static_cast<double>(counter.written - last->written) / passed;
		}
	}
	_last = counters;
	_lastSeconds = now;
	return usage;
}

QList<RunningProcess> runningProcesses()
{
	QList<RunningProcess> processes;
	const uint user = ::getuid();
	for (const QFileInfo& folder : QDir(QStringLiteral("/proc")).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
	{
		bool isNumber = false;
		const qint64 id = folder.fileName().toLongLong(&isNumber);
		if (!isNumber || folder.ownerId() != user || id == ::getpid())
			continue;
		RunningProcess process;
		process.id = id;
		process.name = QString::fromUtf8(contentOf(folder.filePath() + QStringLiteral("/comm")).trimmed());
		process.command = QString::fromUtf8(contentOf(folder.filePath() + QStringLiteral("/cmdline")).replace('\0', ' ').trimmed());
		if (process.command.isEmpty())
			continue;
		// Go puts what it was built from into every program, behind a mark that is near the start of a section
		QFile program(folder.filePath() + QStringLiteral("/exe"));
		if (program.open(QIODevice::ReadOnly) && program.size() > 64)
		{
			const qint64 size = qMin<qint64>(program.size(), 64 * 1024);
			process.isGo = program.read(size).contains(QByteArrayView("Go\0\0", 4)); // the note with the build ID, at the start of the file
		}
		processes.append(process);
	}
	std::sort(processes.begin(), processes.end(), [](const RunningProcess& a, const RunningProcess& b)
	{
		return std::tuple(!a.isGo, -a.id) < std::tuple(!b.isGo, -b.id);
	});
	return processes;
}
#endif

// ---- A chart ----

UsageChart::UsageChart(const QString& title, Format format, double smallestTop, QWidget* parent)
	: QWidget(parent), _title(title), _format(std::move(format)), _smallestTop(smallestTop)
{
	setMouseTracking(true);
	setAccessibleName(title);
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void UsageChart::add(double seconds, double value)
{
	_points.append({ seconds, value });
	while (_points.size() > 2 && _points[1].x() < seconds - shownSeconds)
		_points.removeFirst();
	setAccessibleDescription(_format(value));
	update();
}

void UsageChart::clear()
{
	_points.clear();
	update();
}

QRectF UsageChart::plot() const
{
	const int line = fontMetrics().height();
	return QRectF(rect()).adjusted(8, line + 8, -8, -6);
}

void UsageChart::paintEvent(QPaintEvent*)
{
	QPainter painter(this);
	painter.setRenderHint(QPainter::Antialiasing);
	const QPalette colors = palette();
	const QColor text = colors.color(QPalette::Text);
	QColor quiet = text;
	quiet.setAlphaF(0.65F);
	QColor grid = text;
	grid.setAlphaF(0.12F);
	const QColor series = theme::series(0, colors.color(QPalette::Base).lightness() < 128);

	painter.setPen(Qt::NoPen);
	painter.setBrush(colors.color(QPalette::Base));
	painter.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 4, 4);

	const QRectF area = plot();
	double top = _smallestTop;
	for (const QPointF& point : _points)
		top = qMax(top, point.y() * 1.15);
	const double end = qMax(shownSeconds, _points.isEmpty() ? 0.0 : _points.last().x());
	const auto at = [&](const QPointF& point)
	{
		return QPointF(area.right() - (end - point.x()) / shownSeconds * area.width(), area.bottom() - point.y() / top * area.height());
	};

	painter.setPen(QPen(grid, 1));
	for (const double part : { 0.0, 0.5, 1.0 })
	{
		const double y = std::round(area.bottom() - part * area.height()) + 0.5;
		painter.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
	}

	// The point that is told about: the mouse's, or the last
	qsizetype told = _points.size() - 1;
	if (_mouse && !_points.isEmpty())
	{
		for (qsizetype i = 0; i < _points.size(); ++i)
		{
			if (qAbs(at(_points[i]).x() - *_mouse) < qAbs(at(_points[told]).x() - *_mouse))
				told = i;
		}
	}

	if (_points.size() > 1)
	{
		painter.save();
		painter.setClipRect(area.adjusted(0, -2, 2, 2));
		QPainterPath line(at(_points.first()));
		for (qsizetype i = 1; i < _points.size(); ++i)
			line.lineTo(at(_points[i]));
		QPainterPath fill = line;
		fill.lineTo(at(_points.last()).x(), area.bottom());
		fill.lineTo(at(_points.first()).x(), area.bottom());
		QColor wash = series;
		wash.setAlphaF(0.12F);
		painter.fillPath(fill, wash);
		painter.setBrush(Qt::NoBrush);
		painter.setPen(QPen(series, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
		painter.drawPath(line);
		painter.restore();
	}
	if (told >= 0)
	{
		const QPointF point = at(_points[told]);
		if (_mouse)
		{
			painter.setPen(QPen(quiet, 1));
			painter.drawLine(QPointF(point.x(), area.top()), QPointF(point.x(), area.bottom()));
		}
		painter.setPen(QPen(colors.color(QPalette::Base), 2));
		painter.setBrush(series);
		painter.drawEllipse(point, 4, 4);
	}

	const QRectF header(8, 4, width() - 16, fontMetrics().height());
	QString value = (told < 0) ? QStringLiteral("\u2013") : _format(_points[told].y());
	if (_mouse && told >= 0)
		value += tr(", %1 s ago").arg(qRound(_points.last().x() - _points[told].x()));
	QFont bold = font();
	bold.setBold(true);
	painter.setFont(bold);
	painter.setPen(text);
	painter.drawText(header, Qt::AlignRight | Qt::AlignVCenter, value);
	const int used = QFontMetrics(bold).horizontalAdvance(value) + 8;
	painter.setFont(font());
	painter.setPen(quiet);
	painter.drawText(header, Qt::AlignLeft | Qt::AlignVCenter, fontMetrics().elidedText(_title, Qt::ElideRight, static_cast<int>(header.width()) - used));
}

void UsageChart::mouseMoveEvent(QMouseEvent* event)
{
	_mouse = event->position().x();
	update();
}

void UsageChart::leaveEvent(QEvent*)
{
	_mouse.reset();
	update();
}

// ---- The view ----

MonitorView::MonitorView(QWidget* parent) : QWidget(parent)
{
	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(4, 4, 4, 4);
	auto* top = new QHBoxLayout;
	layout->addLayout(top);
	_processes = new QComboBox(this);
	_processes->setObjectName(QStringLiteral("goMonitorProcesses"));
	_processes->setSizeAdjustPolicy(QComboBox::AdjustToContents);
	top->addWidget(_processes);
	auto* other = new QToolButton(this);
	other->setText(tr("Other Process..."));
	top->addWidget(other);
	connect(other, &QToolButton::clicked, this, &MonitorView::processPicked);
	_status = new QLabel(this);
	_status->setObjectName(QStringLiteral("goMonitorStatus"));
	top->addWidget(_status, 1);
	_details = new QCheckBox(tr("Goroutines and heap"), this);
	_details->setObjectName(QStringLiteral("goMonitorDetails"));
	_details->setToolTip(tr("Builds a small helper into the programs that are run from now on, which tells these.\nThe project's files are not changed."));
	top->addWidget(_details);
	connect(_details, &QCheckBox::toggled, this, &MonitorView::detailsWantedChanged);
	_save = new QToolButton(this);
	_save->setText(tr("Save as CSV..."));
	_save->setEnabled(false);
	top->addWidget(_save);
	connect(_save, &QToolButton::clicked, this, &MonitorView::saveAs);

	auto* scroll = new QScrollArea(this);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	_area = new QWidget(scroll);
	_grid = new QGridLayout(_area);
	_grid->setContentsMargins(0, 0, 0, 0);
	_grid->setSpacing(6);
	scroll->setWidget(_area);
	layout->addWidget(scroll, 1);

	// In the order of Chart
	_charts = { new UsageChart(tr("Processor"), percent, 100, _area), new UsageChart(tr("Memory"), bytes, 1048576, _area),
		new UsageChart(tr("Goroutines"), number, 5, _area), new UsageChart(tr("Heap"), bytes, 1048576, _area),
		new UsageChart(tr("Garbage collections"), number, 5, _area), new UsageChart(tr("Threads"), number, 5, _area),
		new UsageChart(tr("Open files"), number, 5, _area), new UsageChart(tr("Read from disk"), bytesPerSecond, 1024, _area),
		new UsageChart(tr("Written to disk"), bytesPerSecond, 1024, _area) };
	for (const Chart chart : { goroutinesChart, heapChart, collectionsChart })
		_charts[chart]->hide();

	connect(_processes, &QComboBox::activated, this, [this](int index)
	{
		_shown = _watched[static_cast<size_t>(index)];
		showProcess();
	});
	_timer.setInterval(1000);
	connect(&_timer, &QTimer::timeout, this, &MonitorView::sample);
	updateStatus();
	arrange();
}

void MonitorView::setDetailsWanted(bool isWanted)
{
	const QSignalBlocker blocker(_details);
	_details->setChecked(isWanted);
}

void MonitorView::addProcess(qint64 process, const QString& name)
{
	for (const auto& one : _watched)
	{
		if (!one->hasEnded && one->reader->process() == process)
		{
			_shown = one;
			_processes->setCurrentIndex(static_cast<int>(std::find(_watched.begin(), _watched.end(), one) - _watched.begin()));
			showProcess();
			return;
		}
	}
	while (_watched.size() >= 10) // the oldest that has ended makes room
	{
		const auto ended = std::find_if(_watched.begin(), _watched.end(), [](const auto& one) { return one->hasEnded; });
		if (ended == _watched.end())
			break;
		_processes->removeItem(static_cast<int>(ended - _watched.begin()));
		_watched.erase(ended);
	}
	auto watched = std::make_shared<Watched>();
	watched->name = name;
	watched->reader = std::make_unique<UsageReader>(process);
	_watched.push_back(watched);
	_processes->addItem(tr("%1 (%2)").arg(name).arg(process));
	_processes->setCurrentIndex(_processes->count() - 1);
	_shown = watched;
	showProcess();
	sample();
	_timer.start();
}

void MonitorView::addDetails(qint64 process, const RuntimeDetails& details)
{
	for (const auto& one : _watched)
	{
		if (!one->hasEnded && one->reader->process() == process)
			one->details = details;
	}
}

void MonitorView::sample()
{
	bool isAnyLeft = false;
	for (const auto& one : _watched)
	{
		if (one->hasEnded)
			continue;
		std::optional<Usage> usage = one->reader->read();
		if (!usage)
		{
			one->hasEnded = true;
			continue;
		}
		isAnyLeft = true;
		if (one->details)
		{
			usage->goroutines = one->details->goroutines;
			usage->heap = one->details->heap;
			usage->collections = one->details->collections;
		}
		one->usages.append(*usage);
		if (one->usages.size() > keptUsages)
			one->usages.removeFirst();
		if (one == _shown)
			addToCharts(*usage);
	}
	if (!isAnyLeft)
		_timer.stop();
	updateStatus();
}

void MonitorView::addToCharts(const Usage& usage)
{
	const double time = usage.seconds;
	if (usage.seconds > 0.2) // the first look has nothing to compare with
		_charts[cpuChart]->add(time, usage.cpu);
	_charts[memoryChart]->add(time, usage.memory);
	_charts[threadsChart]->add(time, usage.threads);
	_charts[filesChart]->add(time, usage.files);
	_charts[readChart]->add(time, usage.read);
	_charts[writeChart]->add(time, usage.written);
	if (usage.goroutines)
	{
		_charts[goroutinesChart]->add(time, *usage.goroutines);
		_charts[heapChart]->add(time, usage.heap);
		_charts[collectionsChart]->add(time, usage.collections);
	}
	if (usage.goroutines.has_value() == _charts[goroutinesChart]->isHidden())
	{
		for (const Chart chart : { goroutinesChart, heapChart, collectionsChart })
			_charts[chart]->setVisible(usage.goroutines.has_value());
		arrange();
	}
}

void MonitorView::showProcess()
{
	for (UsageChart* chart : std::as_const(_charts))
		chart->clear();
	if (_shown)
	{
		for (const Usage& usage : std::as_const(_shown->usages))
			addToCharts(usage);
	}
	updateStatus();
}

void MonitorView::updateStatus()
{
	_processes->setVisible(!_watched.empty());
	_save->setEnabled(_shown && !_shown->usages.isEmpty());
	if (!_shown)
		_status->setText(tr("Programs that are run or debugged show here what they use."));
	else if (_shown->hasEnded)
		_status->setText(tr("Has ended"));
	else
		_status->setText(tr("Running for %1 s").arg(_shown->usages.isEmpty() ? 0 : qRound(_shown->usages.last().seconds)));
}

void MonitorView::resizeEvent(QResizeEvent* event)
{
	QWidget::resizeEvent(event);
	arrange();
}

void MonitorView::arrange()
{
	const int columns = qBound(1, width() / 250, 5);
	int index = 0;
	for (UsageChart* chart : std::as_const(_charts))
	{
		if (chart->isHidden())
			continue;
		_grid->addWidget(chart, index / columns, index % columns);
		++index;
	}
}

void MonitorView::saveAs()
{
	if (!_shown)
		return;
	const std::shared_ptr<Watched> shown = _shown;
	const QString path = QFileDialog::getSaveFileName(npp::window(), tr("Save as CSV"), QDir::homePath() + u'/' + shown->name + QStringLiteral(".csv"), tr("CSV files (*.csv)"));
	if (path.isEmpty())
		return;
	QByteArray text = "seconds,cpu_percent,memory_bytes,threads,open_files,read_bytes_per_second,written_bytes_per_second,goroutines,heap_bytes,gc_count\n";
	for (const Usage& usage : std::as_const(shown->usages))
	{
		QList<QByteArray> fields;
		for (const double value : { usage.seconds, usage.cpu, usage.memory, usage.threads, usage.files, usage.read, usage.written })
			fields.append(QByteArray::number(value, 'f', (value == std::floor(value)) ? 0 : 2));
		for (const double value : { usage.goroutines.value_or(0), usage.heap, usage.collections })
			fields.append(usage.goroutines ? QByteArray::number(value, 'f', 0) : QByteArray());
		text += fields.join(',') + '\n';
	}
	QFile file(path);
	if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size())
		QMessageBox::warning(npp::window(), tr("Golang"), tr("%1 cannot be written: %2").arg(path, file.errorString()));
}

}
