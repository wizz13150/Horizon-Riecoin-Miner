#pragma once

#include "riecoin_canary_stage_control.h"
#include "riecoin_availability.h"

#include <QString>
#include <QHash>
#include <QSet>
#include <QWidget>
#include <memory>
#include <vector>

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProcess;
class QPushButton;
class QSpinBox;
class QTabWidget;
class RiecoinMiningSurface;
class RiecoinResultArchiveWorkspace;
class RiecoinConstellationGraph;
class RiecoinExternalObserver;
struct FrontierResourceTelemetrySnapshot;

class RiecoinCudaWorkspace final : public QWidget
{
public:
    explicit RiecoinCudaWorkspace(QString applicationDirectory,
                                  QWidget* parent = nullptr);
    ~RiecoinCudaWorkspace() override;
    void setResourceTelemetry(const FrontierResourceTelemetrySnapshot& snapshot);
    QSet<QString> telemetryActiveDeviceIds() const;

private:
    RiecoinConstellationGraph* m_constellationGraph{};
    std::vector<std::shared_ptr<RiecoinExternalObserver>> m_externalObservers;
    QHash<QString,qint64> m_externalDiagnosticMs;
    QHash<QString,QString> m_externalScreenshotRun;
    void discoverGpus();
    void recoverInterruptedIntent();
    void refreshArchive();
    void startClosedProof();
    void startAuxiliaryProof(const QString& executable,
                             const QString& stageExecutable,
                             const QString& baseConfigPath);
    void refreshBronzeAvailability();
    void toggleBronzeProof();
    void startBronzeProof();
    void requestBronzeStop();
    void finishBronzeProof(int exitCode, bool crashed);
    void finishClosedProof(int exitCode, bool crashed);
    void finishAuxiliaryProof(int exitCode, bool crashed);
    void persistActiveInterruption();
    bool persistInflightIntent();
    void clearInflightIntent();
    bool persistTerminalReceipt(const QString& standardOutput,
                                const QString& standardError,
                                int exitCode,
                                bool crashed,
                                const QString& forcedTerminalStatus = {});
    void setState(const QString& text, const QString& color);

    QString m_applicationDirectory;
    QString m_stateRoot;
    QString m_journalPath;
    QString m_resultJournalPath;
    QString m_inflightPath;
    QString m_activeWorkMaterial;
    QString m_activeGpuUuid;
    QString m_activeRuntimePath;
    QString m_activeStartedAt;
    QString m_streamedStdout;
    QString m_liveLineBuffer;
    QComboBox* m_gpu{};
    QComboBox* m_pattern{};
    QSpinBox* m_candidates{};
    QSpinBox* m_primeLimit{};
    QSpinBox* m_primorialNumber{};
    QSpinBox* m_initialTargetBits{};
    QSpinBox* m_targetBits{};
    QLineEdit* m_primorialOffset{};
    QLineEdit* m_factorMax{};
    QLineEdit* m_targetHex{};
    QLabel* m_state{};
    QLabel* m_device{};
    QLabel* m_throughput{};
    QLabel* m_survivors{};
    QLabel* m_oracle{};
    QLabel* m_parity{};
    QLabel* m_work{};
    QPlainTextEdit* m_receipt{};
    QLabel* m_science{};
    RiecoinResultArchiveWorkspace* m_scienceArchive{};
    RiecoinResultArchiveWorkspace* m_resultArchive{};
    QPushButton* m_start{};
    QPushButton* m_bronze{};
    QProcess* m_process{};
    QProcess* m_auxProcess{};
    QProcess* m_bronzeProcess{};
    QTabWidget* m_tabs{};
    RiecoinMiningSurface* m_miningSurface{};
    bool m_terminalPersisted{true};
    QString m_auxStreamedStdout;
    QString m_auxLiveLineBuffer;
    QString m_auxGpuUuid;
    QString m_auxStartedAt;
    QString m_auxJournalPath;
    QString m_auxInflightPath;
    bool m_auxTerminalPersisted{true};
    bool m_auxCanary{false};
    bool m_auxCanaryConsumed{false};
    RiecoinCanaryStageControl m_auxCanaryStageControl;
    bool m_closing{false};
    quint64 m_auxGeneration{0};
    QString m_auxBackendPath, m_auxSilverStage, m_auxBaseConfig;
    QString m_pendingCanaryStage, m_pendingCanarySha, m_lastCanaryRequest;
    QString m_pendingCanaryBackend, m_pendingCanaryBackendSha;
    QString m_auxStopPath, m_auxGracefulRequest;
    QHash<QString,QString> m_auxGracefulMetrics;
    QHash<QString,QString> m_auxCanaryTerminalMetrics;
    QHash<QString,QString> m_auxCanaryNetworkMetrics;
    QString m_bronzeDeviceId;
    QString m_bronzeDeviceName;
    QString m_bronzeStartedAt;
    QString m_bronzeLiveState;
    QString m_bronzeLineBuffer;
    bool m_bronzeStopping{false};
    bool m_bronzeSolo{false};
    RiecoinAvailability m_bronzeAvailability;
};

// Non-GPU closed contract gate. It writes only beneath the supplied isolated
// directory and never constructs a QWidget or starts a process.
bool RunRiecoinPersistenceContractHarness(const QString& isolatedDirectory,
                                          QString* compactReceipt);
