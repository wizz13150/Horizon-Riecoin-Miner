// Horizon Riecoin: the Riecoin workspace of Horizon RC9 as its own program.
// The window hosts exactly the RiecoinCudaWorkspace that Horizon RC9 shows in
// its RIECOIN coin space, and feeds it the same CPU/GPU resource telemetry the
// Horizon shell fed it (persistent asynchronous probes, never a blocking call
// on the GUI thread). Gapcoin and Primecoin are not part of this program.
#include "riecoin_cuda_workspace.h"
#include "telemetry.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QMainWindow>
#include <QMessageBox>
#include <QProcess>
#include <QSettings>
#include <QTimer>
#include <QTabWidget>
#include <QShowEvent>
#include <QEvent>

#include <algorithm>

#ifdef Q_OS_WIN
#include <windows.h>
#include <dwmapi.h>
#endif

namespace {

class RiecoinWindow final : public QMainWindow
{
protected:
    void showEvent(QShowEvent* event) override
    {
        QMainWindow::showEvent(event);
        // Same frame as the full Horizon (ApplyFrontierNativeFrame): applied once the
        // native window exists, after Qt has set its own light/dark default.
        QTimer::singleShot(0, this, [this] { applyDarkFrame(); });
    }
    void changeEvent(QEvent* event) override
    {
        QMainWindow::changeEvent(event);
        if (event->type() == QEvent::ThemeChange || event->type() == QEvent::PaletteChange)
            QTimer::singleShot(0, this, [this] { applyDarkFrame(); });
    }
private:
    void applyDarkFrame()
    {
#ifdef Q_OS_WIN
        const HWND handle = reinterpret_cast<HWND>(winId());
        const BOOL dark = TRUE;
        if (FAILED(DwmSetWindowAttribute(handle, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark))))
            DwmSetWindowAttribute(handle, 19 /*pre-20H1*/, &dark, sizeof(dark));
        const COLORREF border = RGB(23, 70, 83), caption = RGB(1, 10, 15), text = RGB(219, 255, 249);
        DwmSetWindowAttribute(handle, 34 /*border*/, &border, sizeof(border));
        DwmSetWindowAttribute(handle, 35 /*caption*/, &caption, sizeof(caption));
        DwmSetWindowAttribute(handle, 36 /*text*/, &text, sizeof(text));
#endif
    }
public:
    explicit RiecoinWindow(QString applicationDirectory)
        : m_applicationDirectory(std::move(applicationDirectory))
    {
        setWindowTitle(QStringLiteral("Horizon Riecoin"));
        setWindowIcon(QIcon(QStringLiteral(":/frontier/app-icon.png")));
        resize(1280, 768);
        setMinimumSize(1080, 680);
        m_workspace = new RiecoinCudaWorkspace(m_applicationDirectory, this);
        setCentralWidget(m_workspace);

        m_cpuProbe.setProcessChannelMode(QProcess::SeparateChannels);
        m_gpuProbe.setProcessChannelMode(QProcess::SeparateChannels);
        connect(&m_cpuProbe, &QProcess::readyReadStandardOutput, this, [this] { consumeCpu(); });
        connect(&m_gpuProbe, &QProcess::readyReadStandardOutput, this, [this] { consumeGpu(); });
        connect(&m_gpuProbe, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
                [this](int code, QProcess::ExitStatus status) {
                    // Old drivers may lack the clock-mask query: keep the basic gauges.
                    if (status == QProcess::NormalExit && code != 0 && m_gpuUsesClockMasks)
                        m_gpuClockMasksUnavailable = true;
                });
#ifdef Q_OS_WIN
        connect(&m_cpuProbe, &QProcess::started, this, [this] { bindProbe(m_cpuProbe, "CPU"); });
        connect(&m_gpuProbe, &QProcess::started, this, [this] { bindProbe(m_gpuProbe, "GPU"); });
#endif
        m_supervisor.setInterval(2000);
        connect(&m_supervisor, &QTimer::timeout, this, [this] { ensureProbes(); });
        m_supervisor.start();
        m_publisher.setInterval(250);
        connect(&m_publisher, &QTimer::timeout, this, [this] {
            if (m_dirty) { m_dirty = false; publish(); }
        });
        m_publisher.start();
        QTimer::singleShot(0, this, [this] { ensureProbes(); });
    }

    ~RiecoinWindow() override
    {
        m_supervisor.stop();
        m_publisher.stop();
        for (QProcess* probe : {&m_cpuProbe, &m_gpuProbe}) {
            if (probe->state() != QProcess::NotRunning) {
                probe->kill();
                probe->waitForFinished(750);
            }
        }
#ifdef Q_OS_WIN
        if (m_probeJob != nullptr) CloseHandle(m_probeJob);
#endif
    }

private:
    static FrontierResourceDevice identityOnly(const FrontierResourceDevice& device)
    {
        FrontierResourceDevice identity;
        identity.deviceId = device.deviceId;
        identity.kind = device.kind;
        identity.name = device.name;
        identity.computeProfile = device.computeProfile;
        identity.computeShift = device.computeShift;
        identity.memoryTotalBytes = device.memoryTotalBytes;
        return identity;
    }

#ifdef Q_OS_WIN
    // A long-lived sampler must die with this window, even on a forced kill.
    bool ensureProbeJob()
    {
        if (m_probeJob != nullptr) return true;
        HANDLE job = CreateJobObjectW(nullptr, nullptr);
        if (job == nullptr) return false;
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (SetInformationJobObject(job, JobObjectExtendedLimitInformation,
                                    &limits, sizeof(limits)) == FALSE) {
            CloseHandle(job);
            return false;
        }
        m_probeJob = job;
        return true;
    }

    void bindProbe(QProcess& process, const char* label)
    {
        const DWORD processId = static_cast<DWORD>(process.processId());
        HANDLE child = processId == 0 ? nullptr
            : OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, processId);
        const bool assigned = child != nullptr &&
            AssignProcessToJobObject(m_probeJob, child) != FALSE;
        if (child != nullptr) CloseHandle(child);
        if (assigned) return;
        qWarning("%s RESOURCE PROBE JOB ASSIGNMENT FAILED; PROBE STOPPED", label);
        process.kill();
        process.waitForFinished(750);
    }
#endif

    void ensureProbes()
    {
#ifdef Q_OS_WIN
        if (!ensureProbeJob()) return;
#endif
        const QSet<QString> active = m_workspace->telemetryActiveDeviceIds();
        bool cpuOn = false;
        QStringList gpuOn;
        for (const QString& id : active) {
            if (id.startsWith(QStringLiteral("CPU"))) cpuOn = true;
            else if (id.startsWith(QStringLiteral("GPU-"))) gpuOn.append(id);
        }
        std::sort(gpuOn.begin(), gpuOn.end());
        if (cpuOn != m_cpuActive) {
            m_cpuActive = cpuOn;
            if (m_cpuProbe.state() != QProcess::NotRunning) m_cpuProbe.kill();
            for (auto& device : m_cpuDevices) device = identityOnly(device);
            m_dirty = true;
        }
        if (gpuOn != m_gpuActiveIds) {
            m_gpuActiveIds = gpuOn;
            if (m_gpuProbe.state() != QProcess::NotRunning) m_gpuProbe.kill();
            for (auto it = m_gpuDevices.begin(); it != m_gpuDevices.end(); ++it)
                if (!active.contains(it.key().toUpper())) it.value() = identityOnly(it.value());
            m_dirty = true;
        }
        if (m_cpuProbe.state() == QProcess::NotRunning && (cpuOn || !m_cpuInventoryKnown)) {
            m_cpuPending.clear();
#ifdef Q_OS_WIN
            const QString script = QStringLiteral(
                "$ErrorActionPreference='Stop';"
                "[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false);"
                "$parent=[Diagnostics.Process]::GetProcessById(%1);"
                "while(-not $parent.HasExited){"
                "$c=@(Get-CimInstance Win32_Processor|Select-Object %2);"
                "$j=[pscustomobject]@{cpus=$c}|ConvertTo-Json -Depth 4 -Compress;"
                "[Console]::Out.WriteLine($j);[Console]::Out.Flush();"
                "%3;Start-Sleep -Milliseconds 1000}")
                .arg(QCoreApplication::applicationPid())
                .arg(cpuOn ? QStringLiteral("Name,DeviceID,LoadPercentage") : QStringLiteral("Name,DeviceID"))
                .arg(cpuOn ? QString{} : QStringLiteral("break"));
            m_cpuProbe.start(QStringLiteral("powershell.exe"),
                             {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"),
                              QStringLiteral("-Command"), script});
#else
            QStringList arguments{QDir(m_applicationDirectory).filePath(QStringLiteral("linux-cpu-probe.py")),
                                  QStringLiteral("--parent"), QString::number(QCoreApplication::applicationPid())};
            if (cpuOn) arguments << QStringLiteral("--live");
            m_cpuProbe.start(QStringLiteral("python3"), arguments);
#endif
        }
        if (m_gpuProbe.state() == QProcess::NotRunning && (!gpuOn.isEmpty() || !m_gpuInventoryKnown)) {
            m_gpuPending.clear();
            m_gpuUsesClockMasks = !gpuOn.isEmpty() && !m_gpuClockMasksUnavailable;
            QStringList arguments{gpuOn.isEmpty()
                ? QStringLiteral("--query-gpu=uuid,name")
                : QStringLiteral("--query-gpu=uuid,name,utilization.gpu,memory.used,memory.total,power.draw,power.limit,temperature.gpu") +
                    (m_gpuUsesClockMasks ? QStringLiteral(",clocks_event_reasons.supported,clocks_event_reasons.active") : QString{}),
                QStringLiteral("--format=csv,noheader,nounits")};
            if (!gpuOn.isEmpty()) {
                // nvidia-smi matches UUIDs case-sensitively; internal keys are not.
                QStringList driverIds;
                for (const QString& id : gpuOn)
                    driverIds.append(QStringLiteral("GPU-") + id.mid(4).toLower());
                if (driverIds.isEmpty()) return;
                arguments << QStringLiteral("--id=") + driverIds.join(',') << QStringLiteral("--loop-ms=250");
            }
            m_gpuProbe.start(QStringLiteral("nvidia-smi"), arguments);
        }
    }

    void consumeCpu()
    {
        m_cpuPending += m_cpuProbe.readAllStandardOutput();
        while (true) {
            const qsizetype newline = m_cpuPending.indexOf('\n');
            if (newline < 0) break;
            const QByteArray line = m_cpuPending.left(newline).trimmed();
            m_cpuPending.remove(0, newline + 1);
            if (line.isEmpty()) continue;
            QJsonParseError error;
            const QJsonDocument document = QJsonDocument::fromJson(line, &error);
            if (error.error != QJsonParseError::NoError || !document.isObject()) continue;
            QStringList names;
            double total = 0.0;
            int samples = 0;
            const QJsonArray values = document.object().value(QStringLiteral("cpus")).toArray();
            for (const QJsonValue& value : values) {
                const QJsonObject cpu = value.toObject();
                const QString name = cpu.value(QStringLiteral("Name")).toString().trimmed();
                if (!name.isEmpty()) names.append(name);
                const QJsonValue load = cpu.value(QStringLiteral("LoadPercentage"));
                if (load.isDouble()) { total += load.toDouble(); ++samples; }
            }
            if (names.isEmpty()) continue;
            m_cpuInventoryKnown = true;
            const bool identical = std::all_of(names.cbegin(), names.cend(), [&names](const QString& n) {
                return n.compare(names.constFirst(), Qt::CaseInsensitive) == 0;
            });
            QString systemName;
            if (identical && names.size() > 1) {
                systemName = QStringLiteral("%1 x %2").arg(names.size()).arg(names.constFirst());
            } else {
                names.removeDuplicates();
                systemName = names.join(QStringLiteral(" + "));
            }
            FrontierResourceDevice cpu;
            cpu.deviceId = QStringLiteral("CPU-R4-SYSTEM");
            cpu.kind = QStringLiteral("CPU");
            cpu.name = systemName;
#ifdef Q_OS_WIN
            MEMORYSTATUSEX memory{};
            memory.dwLength = sizeof(memory);
            if (GlobalMemoryStatusEx(&memory)) {
                cpu.memoryTotalBytes = QString::number(memory.ullTotalPhys);
                if (m_cpuActive)
                    cpu.memoryUsedBytes = QString::number(memory.ullTotalPhys - memory.ullAvailPhys);
            }
#endif
            if (samples > 0) cpu.utilizationPercent = total / samples;
            m_cpuDevices = {cpu};
            m_dirty = true;
        }
    }

    void consumeGpu()
    {
        m_gpuPending += m_gpuProbe.readAllStandardOutput();
        while (true) {
            const qsizetype newline = m_gpuPending.indexOf('\n');
            if (newline < 0) break;
            const QString line = QString::fromUtf8(m_gpuPending.left(newline)).trimmed();
            m_gpuPending.remove(0, newline + 1);
            if (line.isEmpty()) continue;
            const QStringList fields = line.split(QLatin1Char(','));
            if (fields.size() != 10 && fields.size() != 8 && fields.size() != 2) continue;
            FrontierResourceDevice device;
            device.deviceId = fields.at(0).trimmed();
            device.kind = QStringLiteral("GPU");
            device.name = fields.at(1).trimmed();
            m_gpuInventoryKnown = true;
            if (fields.size() == 2) { m_gpuDevices.insert(device.deviceId, device); m_dirty = true; continue; }
            bool ok = false;
            const double utilization = fields.at(2).trimmed().toDouble(&ok);
            if (ok) device.utilizationPercent = utilization;
            const double usedMiB = fields.at(3).trimmed().toDouble(&ok);
            if (ok) device.memoryUsedBytes = QString::number(qint64(usedMiB * 1048576.0));
            const double totalMiB = fields.at(4).trimmed().toDouble(&ok);
            if (ok) device.memoryTotalBytes = QString::number(qint64(totalMiB * 1048576.0));
            const double power = fields.at(5).trimmed().toDouble(&ok);
            if (ok) device.powerWatts = power;
            const double powerLimit = fields.at(6).trimmed().toDouble(&ok);
            if (ok) device.powerLimitWatts = powerLimit;
            const double temperature = fields.at(7).trimmed().toDouble(&ok);
            if (ok) device.temperatureC = temperature;
            if (fields.size() == 10) FrontierApplyGpuClockMasks(fields.at(8), fields.at(9), device);
            m_gpuDevices.insert(device.deviceId, device);
            m_dirty = true;
        }
    }

    void publish()
    {
        FrontierResourceTelemetrySnapshot resources;
        resources.valid = !m_cpuDevices.isEmpty() || !m_gpuDevices.isEmpty();
        if (!resources.valid) return;
        resources.sequence = ++m_sequence;
        resources.observedUtc = QDateTime::currentDateTimeUtc();
        resources.samplerIntervalMs = 250.0;
        resources.samplerObservedIntervalMs = 250.0;
        resources.devices = m_cpuDevices;
        QStringList gpuIds = m_gpuDevices.keys();
        std::sort(gpuIds.begin(), gpuIds.end());
        for (const QString& id : gpuIds) resources.devices.append(m_gpuDevices.value(id));
        const QSet<QString> active = m_workspace->telemetryActiveDeviceIds();
        for (auto& device : resources.devices)
            if (!active.contains(device.deviceId.toUpper())) device = identityOnly(device);
        m_workspace->setResourceTelemetry(resources);
    }

    QString m_applicationDirectory;
    RiecoinCudaWorkspace* m_workspace{};
    QProcess m_cpuProbe;
    QProcess m_gpuProbe;
    QByteArray m_cpuPending;
    QByteArray m_gpuPending;
    QTimer m_supervisor;
    QTimer m_publisher;
    QVector<FrontierResourceDevice> m_cpuDevices;
    QHash<QString, FrontierResourceDevice> m_gpuDevices;
    QStringList m_gpuActiveIds;
    bool m_cpuActive{false};
    bool m_cpuInventoryKnown{false};
    bool m_gpuInventoryKnown{false};
    bool m_gpuUsesClockMasks{false};
    bool m_gpuClockMasksUnavailable{false};
    bool m_dirty{false};
    qint64 m_sequence{0};
#ifdef Q_OS_WIN
    HANDLE m_probeJob{nullptr};
#endif
};

} // namespace

int main(int argc, char* argv[])
{
    QApplication application(argc, argv);
    const QDir binaryDirectory(QCoreApplication::applicationDirPath());
#ifdef Q_OS_WIN
    // A double-click on the EXE enters the same portable bootstrap as the
    // root launcher; the bootstrap marks its child to prevent recursion.
    if (binaryDirectory.exists(QStringLiteral("release-runtime.json")) &&
        qEnvironmentVariableIntValue("HORIZON_PORTABLE_RELEASE") != 1 && argc == 1) {
        QProcess bootstrap;
        bootstrap.setProgram(QDir(qEnvironmentVariable("SystemRoot")).filePath(
            QStringLiteral("System32/WindowsPowerShell/v1.0/powershell.exe")));
        bootstrap.setArguments({QStringLiteral("-NoLogo"), QStringLiteral("-NoProfile"),
            QStringLiteral("-NonInteractive"), QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"),
            QStringLiteral("-File"), binaryDirectory.filePath(QStringLiteral("launch-horizon.ps1"))});
        bootstrap.setWorkingDirectory(binaryDirectory.absolutePath());
        bootstrap.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* arguments) {
            arguments->flags |= CREATE_NO_WINDOW;
        });
        if (!bootstrap.startDetached()) {
            QMessageBox::critical(nullptr, QStringLiteral("Horizon Riecoin"),
                QStringLiteral("Cannot start the portable runtime. Keep the complete app folder together."));
            return 3;
        }
        return 0;
    }
#endif
    // Same storage namespace as Horizon RC9: an existing user keeps the Riecoin
    // history, mining clocks and archive written by the full Horizon window.
    application.setOrganizationName(QStringLiteral("Gapcoin"));
    application.setApplicationName(QStringLiteral("GapMiner Horizon RC3"));
    application.setApplicationDisplayName(QStringLiteral("Horizon Riecoin"));
    application.setApplicationVersion(QStringLiteral("RC9-riecoin"));
    const QString releaseProfile = qEnvironmentVariable("HORIZON_RELEASE_DATA");
    if (qEnvironmentVariableIntValue("HORIZON_PORTABLE_RELEASE") == 1 && !releaseProfile.isEmpty()) {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, releaseProfile);
    }

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Horizon Riecoin: GPU and CPU miner for the Riecoin network."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOption({QStringLiteral("screenshot"), QStringLiteral("Create-only PNG of the window after the capture delay."), QStringLiteral("path")});
    parser.addOption({QStringLiteral("exit-after-screenshot"), QStringLiteral("Exit once the screenshot is written.")});
    parser.addOption({QStringLiteral("qa-capture-delay-ms"), QStringLiteral("Capture delay (250-600000 ms)."), QStringLiteral("milliseconds")});
    parser.addOption({QStringLiteral("qa-tab"), QStringLiteral("Open this page first (0 = Mining ... 5 = Vanity), for captures."), QStringLiteral("index")});
    parser.process(application);

    // One lock with Horizon RC9 itself: the two windows never drive the same
    // cards at the same time.
    const QString lockSuffix = qEnvironmentVariableIntValue("HORIZON_PORTABLE_RELEASE") == 1 && !releaseProfile.isEmpty()
        ? QStringLiteral("-%1").arg(QString::fromLatin1(QCryptographicHash::hash(
              QDir(releaseProfile).absolutePath().toUtf8(), QCryptographicHash::Sha256).toHex().left(16)))
        : QString{};
    QLockFile lock(QDir(QDir::tempPath()).filePath(QStringLiteral("gapminer-horizon.lock") + lockSuffix));
    if (!lock.tryLock(0)) {
        qCritical("Another Horizon window is already running.");
        if (!parser.isSet(QStringLiteral("exit-after-screenshot")))
            QMessageBox::information(nullptr, QStringLiteral("Horizon already open"),
                QStringLiteral("Another Horizon window is already running. Use that window, or close it normally before opening this one. No second miner was started."));
        return 2;
    }

    RiecoinWindow window(binaryDirectory.absolutePath());
    window.show();
    if (parser.isSet(QStringLiteral("qa-tab")))
        if (auto* pages = window.findChild<QTabWidget*>(QStringLiteral("riecoinPages")))
            pages->setCurrentIndex(parser.value(QStringLiteral("qa-tab")).toInt());
    if (parser.isSet(QStringLiteral("screenshot"))) {
        const QString path = QFileInfo(parser.value(QStringLiteral("screenshot"))).absoluteFilePath();
        bool delayOk = false;
        const int requested = parser.value(QStringLiteral("qa-capture-delay-ms")).toInt(&delayOk);
        const int delay = delayOk ? std::clamp(requested, 250, 600000) : 900;
        const bool exitAfter = parser.isSet(QStringLiteral("exit-after-screenshot"));
        QTimer::singleShot(delay, &window, [&window, path, exitAfter] {
            const bool saved = !QFile::exists(path) && window.grab().save(path, "PNG");
            if (exitAfter) QApplication::exit(saved ? 0 : 5);
        });
    }
    return application.exec();
}
