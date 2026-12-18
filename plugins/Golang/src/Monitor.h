// What a program uses of the machine, as the system's /proc or Windows tells, second by second.

#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QLabel>
#include <QPointer>
#include <QTimer>
#include <QWidget>

#include <functional>
#include <optional>

class QComboBox;
class QGridLayout;
class QCheckBox;
class QToolButton;

namespace golang
{
	struct Usage
	{
		double seconds = 0; // since it was first looked at
		double cpu = 0; // percent of one processor
		double memory = 0; // bytes that are in memory
		double threads = 0;
		double files = 0; // open ones, with sockets and pipes
		double read = 0; // bytes a second, from and to disks, and on Windows all that it reads and writes
		double written = 0;
		std::optional<double> goroutines; // and what follows, from the helper in the program
		double heap = 0;
		double collections = 0;
	};

	struct RuntimeDetails
	{
		double goroutines = 0;
		double heap = 0;
		double collections = 0;
	};

	// A process with all that it has started
	class UsageReader
	{
	public:
		explicit UsageReader(qint64 process) : _process(process) { _clock.start(); }
		std::optional<Usage> read(); // none once it has ended
		qint64 process() const { return _process; }

	private:
		struct Counters { quint64 ticks = 0; quint64 read = 0; quint64 written = 0; };
		qint64 _process;
		QElapsedTimer _clock;
		QHash<qint64, Counters> _last;
		double _lastSeconds = 0;
	};

	// One measure over time. The value under the mouse is told, and the last one otherwise.
	class UsageChart : public QWidget
	{
		Q_OBJECT

	public:
		using Format = std::function<QString(double)>;
		UsageChart(const QString& title, Format format, double smallestTop, QWidget* parent);
		void add(double seconds, double value);
		void clear();
		const QList<QPointF>& points() const { return _points; } // seconds and values
		QString title() const { return _title; }
		QSize sizeHint() const override { return QSize(240, 110); }
		QSize minimumSizeHint() const override { return QSize(150, 80); }

	protected:
		void paintEvent(QPaintEvent* event) override;
		void mouseMoveEvent(QMouseEvent* event) override;
		void leaveEvent(QEvent* event) override;

	private:
		QRectF plot() const;
		QString _title;
		Format _format;
		double _smallestTop;
		QList<QPointF> _points;
		std::optional<double> _mouse;
	};

	class MonitorView : public QWidget
	{
		Q_OBJECT

	public:
		explicit MonitorView(QWidget* parent = nullptr);
		void addProcess(qint64 process, const QString& name);
		void addDetails(qint64 process, const RuntimeDetails& details);
		void setDetailsWanted(bool isWanted);
		QList<UsageChart*> charts() const { return _charts; }

	signals:
		void detailsWantedChanged(bool isWanted);
		void processPicked(); // another one than those of the plugin

	protected:
		void resizeEvent(QResizeEvent* event) override;

	private:
		struct Watched
		{
			QString name;
			std::unique_ptr<UsageReader> reader;
			QList<Usage> usages;
			std::optional<RuntimeDetails> details;
			bool hasEnded = false;
		};
		void sample();
		void showProcess();
		void addToCharts(const Usage& usage);
		void arrange();
		void updateStatus();
		void saveAs();

		std::vector<std::shared_ptr<Watched>> _watched;
		std::shared_ptr<Watched> _shown;
		QComboBox* _processes = nullptr;
		QLabel* _status = nullptr;
		QCheckBox* _details = nullptr;
		QToolButton* _save = nullptr;
		QWidget* _area = nullptr;
		QGridLayout* _grid = nullptr;
		QList<UsageChart*> _charts;
		QTimer _timer;
	};

	struct RunningProcess
	{
		qint64 id = 0;
		QString name;
		QString command;
		bool isGo = false;
	};
	QList<RunningProcess> runningProcesses(); // this user's
}
