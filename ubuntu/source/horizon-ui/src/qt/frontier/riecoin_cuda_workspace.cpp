#include "horizon_coin_status.h"
#include "horizon_mining_clock.h"
#include "horizon_account_settings.h"
#include "riecoin_cuda_workspace.h"
#include "riecoin_external_observer.h"
#include "riecoin_device_command.h"
#include "riecoin_solo_ui.h"
#include "riecoin_cpu_profile.h"
#include "riecoin_native_payload.h"

#include "riecoin_card_layout.h"
#include "device_strip_layout.h"
#include "horizon_coin_navigation.h"
#include "horizon_graph_controls.h"
#include "horizon_difficulty_graph.h"
#include "horizon_graph_tooltip.h"
#include "horizon_graph_model.h"
#include <QMouseEvent>
#include <QResizeEvent>
#include <QWheelEvent>
#include <QStandardItemModel>
#include "riecoin_canary_gate.h"
#include "horizon_workspace_style.h"
#include "riecoin_vanity_workspace.h"
#include "riecoin_result_archive_workspace.h"
#include "riecoin_constellation_graph.h"
#include "horizon_yield_graph.h"
#include "horizon_validated_survival.h"
#include "riecoin_anim.h"
#include "riecoin_measured_ratios.h"
#include "riecoin_mining_power.h"
#include "riecoin_short_rate.h"
#include "riecoin_live_rate.h"
#include "telemetry.h"

#include <QComboBox>
#include <QColor>
#include <QAbstractButton>
#include <QButtonGroup>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHash>
#include <QHelpEvent>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPixmap>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStringList>
#include <QSet>
#include <QTabWidget>
#include <QTimer>
#include <QThread>
#include <QUuid>
#include <QToolTip>
#include <QScrollArea>
#include <QVBoxLayout>

#include <array>
#include <cmath>
#include <utility>

#ifdef Q_OS_WIN
#include <io.h>
#endif

namespace {

// Legacy lane aliases are resolved from the release launcher's live inventory.
// All mining cards use UUID-addressed portable controllers; no machine is trusted by name.
const QByteArray primaryUuid=qgetenv("HORIZON_RIECOIN_PRIMARY_GPU_UUID");
const QByteArray primaryPci=qgetenv("HORIZON_RIECOIN_PRIMARY_GPU_PCI");
const QByteArray secondaryUuid=qgetenv("HORIZON_RIECOIN_SECONDARY_GPU_UUID");
const QByteArray secondaryPci=qgetenv("HORIZON_RIECOIN_SECONDARY_GPU_PCI");
const QByteArray payoutAddress=qgetenv("HORIZON_RIECOIN_PAYOUT_ADDRESS");
const char* const RIECOIN_AUTHORIZED_GPU_UUID=primaryUuid.constData();
const char* const RIECOIN_AUTHORIZED_GPU_PCI=primaryPci.constData();
const char* const RIECOIN_AUXILIARY_GPU_UUID=secondaryUuid.constData();
const char* const RIECOIN_AUXILIARY_GPU_PCI=secondaryPci.constData();
const char* const RIECOIN_PAYOUT_ADDRESS=payoutAddress.constData();
constexpr auto RIECOIN_SILVER_BACKEND_SHA256 =
    "69C5180BC0A14A7ED7946DFCCA7E132C28C49D01DB64292245F8CA42275C77EE";
constexpr auto RIECOIN_SILVER_STAGE_SHA256 =
    "2B0E48306F62DC5806FE94468887A50F5DC778822C2B4A977F192AB67F3DE5D8";

QString persistentRiecoinStateRoot(const QString& applicationDirectory)
{
    const QString configured =
        qEnvironmentVariable("HORIZON_RIECOIN_STATE_ROOT").trimmed();
    if (!configured.isEmpty())
        return QDir::cleanPath(QFileInfo(configured).absoluteFilePath());

    const QString localData =
        QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (!localData.isEmpty())
        return QDir(localData).filePath(QStringLiteral("state/riecoin"));

    // Last-resort portable fallback for platforms without an application data
    // location. Normal desktop releases never depend on their extraction path.
    return QDir(applicationDirectory).filePath(QStringLiteral("state/riecoin"));
}

QLabel* metricLabel(const QString& initial, QWidget* parent)
{
    auto* label = new QLabel(initial, parent);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setStyleSheet(QStringLiteral(
        "font:700 15px monospace;color:#e8fffb;background:#041820;"
        "border:1px solid #174b56;border-radius:8px;padding:10px;"));
    return label;
}

QLocale horizonEnglishLocale()
{
    QLocale locale(QLocale::English, QLocale::UnitedStates);
    locale.setNumberOptions(locale.numberOptions() & ~QLocale::OmitGroupSeparator);
    return locale;
}

QString localizedReal(const QString& raw, int decimals, const QString& unavailable = QStringLiteral("—"))
{
    bool ok = false;
    const double value = QLocale::c().toDouble(raw, &ok);
    return ok && std::isfinite(value) ? horizonEnglishLocale().toString(value, 'f', decimals)
                                      : unavailable;
}

QString localizedInteger(const QString& raw, const QString& unavailable = QStringLiteral("—"))
{
    bool ok = false;
    const double value = QLocale::c().toDouble(raw, &ok);
    return ok && std::isfinite(value)
        ? horizonEnglishLocale().toString(static_cast<qlonglong>(std::llround(value)))
        : unavailable;
}

bool isAuthorizedRiecoinGpu(const QString& uuid, const QString& pci)
{
    // Only identities discovered from the live CUDA driver enter this function.
    // The controller independently re-enumerates and validates the requested UUID/PCI.
    return uuid.startsWith(QStringLiteral("GPU-"),Qt::CaseInsensitive) && !pci.trimmed().isEmpty();
}

QHash<QString, QString> parseReceipt(const QString& text)
{
    QHash<QString, QString> values;
    static const QRegularExpression token(
        QStringLiteral(R"((?:^|\s)([a-zA-Z0-9_]+)=([^\s]+))"));
    auto match = token.globalMatch(text);
    while (match.hasNext()) {
        const auto item = match.next();
        values.insert(item.captured(1), item.captured(2));
    }
    return values;
}

QString jsonScalarText(const QJsonValue& value)
{
    if (value.isString()) return value.toString();
    if (value.isDouble()) return QString::number(value.toDouble(), 'g', 17);
    if (value.isBool()) return value.toBool() ? QStringLiteral("1") : QStringLiteral("0");
    if (value.isArray()) {
        QStringList values;
        for (const QJsonValue& item : value.toArray()) values << jsonScalarText(item);
        return QStringLiteral("[%1]").arg(values.join(QLatin1Char(',')));
    }
    return {};
}

QHash<QString, QString> parseBackendEvent(const QString& line)
{
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(line.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) return {};
    const QJsonObject object = document.object();
    QHash<QString, QString> values;
    for (auto it = object.constBegin(); it != object.constEnd(); ++it) {
        if (!it.value().isObject()) values.insert(it.key(), jsonScalarText(it.value()));
    }
    if (object.value(QStringLiteral("conservation")).isObject()) {
        const QJsonObject conservation = object.value(QStringLiteral("conservation")).toObject();
        values.insert(QStringLiteral("conservation_pass"),
                      jsonScalarText(conservation.value(QStringLiteral("pass"))));
        values.insert(QStringLiteral("range_positions"),
                      jsonScalarText(conservation.value(QStringLiteral("range_positions"))));
        values.insert(QStringLiteral("terminal_results"),
                      jsonScalarText(conservation.value(QStringLiteral("terminal_results"))));
        values.insert(QStringLiteral("validated_results"),
                      jsonScalarText(conservation.value(QStringLiteral("validated_results"))));
    }
    if (object.value(QStringLiteral("funnel")).isObject()) {
        const QJsonObject funnel = object.value(QStringLiteral("funnel")).toObject();
        values.insert(QStringLiteral("member_prp_passed"),
                      jsonScalarText(funnel.value(QStringLiteral("member_prp_passed"))));
        values.insert(QStringLiteral("member_tested"),
                      jsonScalarText(funnel.value(QStringLiteral("member_tested"))));
        values.insert(QStringLiteral("active_after_member"),
                      jsonScalarText(funnel.value(QStringLiteral("active_after_member"))));
    }
    if (object.value(QStringLiteral("rlow")).isObject()) {
        const auto rlow=object.value(QStringLiteral("rlow")).toObject();
        for(auto it=rlow.constBegin();it!=rlow.constEnd();++it)
            if(!it.value().isObject()) values.insert(it.key(),jsonScalarText(it.value()));
    }
    if(values.contains(QStringLiteral("r_star_q7_exact")))
        values.insert(QStringLiteral("r_star"),values.value(QStringLiteral("r_star_q7_exact")));
    if(values.contains(QStringLiteral("q7_strict_r_vector")))
        values.insert(QStringLiteral("r_vector"),values.value(QStringLiteral("q7_strict_r_vector")));
    if(values.value(QStringLiteral("phase"))==QLatin1String("network_canary_complete") &&
       values.contains(QStringLiteral("canary_e2e_c_s")))
        values.insert(QStringLiteral("e2e_c_s"),values.value(QStringLiteral("canary_e2e_c_s")));
    // Preserve the semantic boundary: the primary Horizon c/s card is only
    // populated by full-batch wall throughput, never by the component Q0 rate.
    if (values.contains(QStringLiteral("e2e_c_s")))
        values.insert(QStringLiteral("q0_candidates_per_s"),
                      values.value(QStringLiteral("e2e_c_s")));
    if (values.contains(QStringLiteral("positions_per_s")))
        values.insert(QStringLiteral("q0_positions_per_s"),
                      values.value(QStringLiteral("positions_per_s")));
    if (values.contains(QStringLiteral("prp_s_secondary")))
        values.insert(QStringLiteral("q0_prp_per_s"),
                      values.value(QStringLiteral("prp_s_secondary")));
    if (values.value(QStringLiteral("phase"))==QLatin1String("stage_complete") &&
        values.contains(QStringLiteral("e2e_c_s"))) {
        bool candidateOk=false,ratioOk=false;
        const double candidates=values.value(QStringLiteral("e2e_c_s")).toDouble(&candidateOk);
        const double physicalRatio=values.value(QStringLiteral("prp_per_candidate")).toDouble(&ratioOk);
        values.remove(QStringLiteral("q0_prp_per_s"));
        if(candidateOk && ratioOk) {
            const auto aligned=riecoinCompletedWallPrp(candidates,physicalRatio);
            if(aligned)values.insert(QStringLiteral("q0_prp_per_s"),QString::number(*aligned,'g',17));
        }
        values.insert(QStringLiteral("prp_rate_scope"),QStringLiteral("completed_stage_wall_pre_submit"));
    }
    if (values.contains(QStringLiteral("prp_per_candidate")))
        values.insert(QStringLiteral("q0_prp_per_candidate"),
                      values.value(QStringLiteral("prp_per_candidate")));
    if (values.contains(QStringLiteral("positions")))
        values.insert(QStringLiteral("fixture_candidates"),
                      values.value(QStringLiteral("positions")));
    if (values.contains(QStringLiteral("proofs")))
        values.insert(QStringLiteral("oracle_accepted"),
                      values.value(QStringLiteral("proofs")));
    if (values.contains(QStringLiteral("network_used")))
        values.insert(QStringLiteral("network_submitted"),
                      values.value(QStringLiteral("network_used")));
    const QString phase = values.value(QStringLiteral("phase"));
    if (values.contains(QStringLiteral("submitted")) ||
        phase == QStringLiteral("connected") ||
        phase == QStringLiteral("subscribed") ||
        phase == QStringLiteral("authorized") ||
        phase == QStringLiteral("work_received") ||
        phase == QStringLiteral("stage_started") ||
        phase.startsWith(QStringLiteral("share_")))
        values.insert(QStringLiteral("network_submitted"), QStringLiteral("1"));
    RiecoinSoloUi::adaptEvent(values);
    return values;
}

QHash<QString, QString> latestBackendEvent(const QString& stream)
{
    QHash<QString, QString> latest;
    for (const QString& line : stream.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const auto event = parseBackendEvent(line.trimmed());
        if (!event.isEmpty()) latest = event;
    }
    return latest;
}

QString sha256Hex(const QByteArray& bytes)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

QString sha256File(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file)) return {}; // read failure must not spin forever
    return QString::fromLatin1(hash.result().toHex());
}

bool loadRiecoinPoolConfig(const QString& configPath, QJsonObject& config,
                           QString& credentialPath)
{
    QFile file(configPath);
    if (!file.open(QIODevice::ReadOnly) || file.size() <= 0 || file.size() > 64 * 1024)
        return false;
    QJsonParseError error;
    const QJsonDocument document=QJsonDocument::fromJson(file.readAll(),&error);
    if(error.error!=QJsonParseError::NoError||!document.isObject())return false;
    config=document.object();
    if (qEnvironmentVariableIntValue("HORIZON_PORTABLE_RELEASE") == 1 &&
        (!config.value(QStringLiteral("network_mining_enabled")).toBool() ||
         config.value(QStringLiteral("host")).toString().trimmed().isEmpty() ||
         config.value(QStringLiteral("payout_address")).toString().trimmed().isEmpty() ||
         config.value(QStringLiteral("port")).toInt() < 1 ||
         config.value(QStringLiteral("port")).toInt() > 65535)) return false;
    credentialPath=qEnvironmentVariable("HORIZON_RIECOIN_CREDENTIAL_FILE").trimmed();
    if(credentialPath.isEmpty())
        credentialPath=config.value(QStringLiteral("credential_source")).toString().trimmed();
    if(credentialPath.isEmpty())return false;
    const QFileInfo credentialInfo(credentialPath);
    credentialPath=credentialInfo.isAbsolute()
        ?credentialInfo.absoluteFilePath()
        :QDir(QFileInfo(configPath).absolutePath()).absoluteFilePath(credentialPath);
    credentialPath=QDir::cleanPath(credentialPath);
    if(!QFileInfo(credentialPath).isFile())return false;
    config.insert(QStringLiteral("credential_source"),credentialPath);
    return true;
}

bool appendDurableLine(const QString& path, const QByteArray& encoded)
{
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) return false;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append)) return false;
    if (file.write(encoded) != encoded.size() || !file.flush()) return false;
#ifdef Q_OS_WIN
    if (_commit(static_cast<int>(file.handle())) != 0) return false;
#endif
    return true;
}

bool persistAtomicTerminal(const QString& journalPath,
                           const QString& runId,
                           const QByteArray& encoded)
{
    const QString stateDirectory = QFileInfo(journalPath).absolutePath();
    const QString archiveDirectory = QDir(stateDirectory).filePath(QStringLiteral("archive"));
    if (!QDir().mkpath(archiveDirectory)) return false;
    QSaveFile receipt(QDir(archiveDirectory).filePath(runId + QStringLiteral(".json")));
    if (!receipt.open(QIODevice::WriteOnly) || receipt.write(encoded) != encoded.size() ||
        !receipt.commit()) return false;
    return appendDurableLine(journalPath, encoded);
}

void drawRiecoinBrand(QPainter& painter, qreal surfaceWidth)
{
    const QColor mint(QStringLiteral("#69efc5"));
    const QColor cyan(QStringLiteral("#7fd8ff"));
    const QPointF center(31.0, 24.5);
    const QPixmap officialLogo(QStringLiteral(":/frontier/riecoin-logo.png"));
    painter.save();
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(HorizonDeviceVisuals::alpha(mint, 165), 1.0));
    painter.drawEllipse(center, 21.0, 21.0);
    painter.setPen(QPen(HorizonDeviceVisuals::alpha(cyan, 75), 1.0));
    painter.drawEllipse(center, 18.0, 18.0);
    for (const QPointF& node : std::array<QPointF, 7>{
             QPointF(center.x(), center.y()-21.0),
             QPointF(center.x()+16.5, center.y()-13.0),
             QPointF(center.x()+20.5, center.y()+4.5),
             QPointF(center.x()+12.5, center.y()+17.0),
             QPointF(center.x()-12.5, center.y()+17.0),
             QPointF(center.x()-20.5, center.y()+4.5),
             QPointF(center.x()-16.5, center.y()-13.0)}) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(HorizonDeviceVisuals::alpha(mint, 235));
        painter.drawEllipse(node, 1.8, 1.8);
    }
    if (!officialLogo.isNull())
        painter.drawPixmap(QRectF(center.x()-17.5, center.y()-17.5, 35.0, 35.0),
                           officialLogo, officialLogo.rect());

    painter.setFont(HorizonDeviceVisuals::font(18, QFont::DemiBold, true, true));
    painter.setPen(QColor(QStringLiteral("#effffb")));
    painter.drawText(QRectF(62, 2, surfaceWidth-260, 25),
                     Qt::AlignLeft|Qt::AlignVCenter, QStringLiteral("RIECOIN HORIZON"));
    painter.setFont(HorizonDeviceVisuals::font(7, QFont::DemiBold, true, true));
    painter.setPen(HorizonDeviceVisuals::alpha(mint, 225));
    painter.drawText(QRectF(63, 29, surfaceWidth-260, 14),
                     Qt::AlignLeft|Qt::AlignVCenter,
                     QStringLiteral("PRIME CONSTELLATION SEARCH · SILVER GPU + BRONZE CPU"));
    painter.restore();
}

} // namespace

class RiecoinMiningSurface final : public QWidget
{
public:
    explicit RiecoinMiningSurface(QString storageRoot, QWidget* parent = nullptr)
        : QWidget(parent), m_storageRoot(std::move(storageRoot)),
          m_runId(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs))
    {
        setMinimumHeight(0);setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
        setMouseTracking(true);
        m_graphBubble=new HorizonGraphBubble(this);
        m_yieldGraph=new HorizonYieldGraph(this);m_yieldGraph->hide();
        m_difficultyMode = new HorizonDifficultyMode(HorizonDifficulty::Coin::Riecoin, this);
        m_difficultyMode->graph()->setHistoryState(QStringLiteral(
            "UNAVAILABLE · network-difficulty source not connected · receipt target_bits is not substituted"));
        loadHistory();
        m_anim=new RiecoinAnim::Band(this,RiecoinAnim::Host{
            [this]{return animPorts();},[this]{return animLive();},[this]{return animBits();},
            [this](int k){return survivalAnchor(k);},[this]{return graphPanel();}});
        // QA only (inert unless HORIZON_RIECOIN_ANIM_QA=1, run with a throw-away HORIZON_RELEASE_DATA):
        // pushes cumulative counters through the engine's own entry point every 250 ms.
        if(qEnvironmentVariableIntValue("HORIZON_RIECOIN_ANIM_QA")==1){
            auto* qa=new QTimer(this);
            connect(qa,&QTimer::timeout,this,[this]{
                if(m_devices.isEmpty())return;
                const QString key=m_devices.first().deviceId.toUpper();
                if(!m_runningDevices.contains(key))setDeviceRunning(key,true);
                static std::array<double,8> v{};static quint64 n=0;++n;if(n%40==0)v.fill(0);
                auto draw=[](double mean){double l=std::exp(-mean),p=1;int k=0;do{++k;p*=double(std::rand())/RAND_MAX;}while(p>l&&k<10000);return double(k-1);};
                const double inc[8]{600,300,150,60,draw(6.),0,0,0};
                const double n5=draw(.6),n6=draw(.06),n7=draw(.008);
                for(int i=0;i<4;++i)v[i]+=inc[i];
                v[7]+=n7;v[6]+=n7+n6;v[5]+=n7+n6+n5;v[4]+=n7+n6+n5+inc[4];
                QStringList t;for(double x:v)t<<QString::number(qulonglong(x));
                setLiveMetricsForGpu(key,{{QStringLiteral("tuple_counts"),QStringLiteral("[%1]").arg(t.join(','))},
                    {QStringLiteral("e2e_c_s"),QStringLiteral("2400")},{QStringLiteral("work_id"),QStringLiteral("qa-%1").arg(n/40)},{QStringLiteral("live_c_s_average_5s"),QStringLiteral("2400")},
                    {QStringLiteral("r"),QStringLiteral("18.4")},{QStringLiteral("target_bits"),QStringLiteral("1100")}});
            });
            const QString shots=qEnvironmentVariable("HORIZON_RIECOIN_ANIM_QA_SHOTS");
            if(!shots.isEmpty()){
                // offscreen proof: 2 captures per scene, 3 s apart, every scene in bar order, then quit
                auto* cam=new QTimer(this);
                connect(cam,&QTimer::timeout,this,[this,shots]{
                    static int shot=0;const int scene=shot/2;
                    if(scene>=int(RiecoinAnim::kOrder.size())){QFile log(shots+"/counts.txt");
                        if(log.open(QIODevice::WriteOnly))log.write(QStringLiteral("issued %1 delivered %2 pending %3\n").arg(m_anim->issued()).arg(m_anim->delivered()).arg(m_anim->pending()).toUtf8());
                        QCoreApplication::exit(0);return;}
                    if(shot%2==0)m_anim->selectScene(RiecoinAnim::kOrder[scene]);
                    else window()->grab().save(QStringLiteral("%1/scene-%2.png").arg(shots).arg(RiecoinAnim::kOrder[scene],2,10,QLatin1Char('0')));
                    ++shot;
                });
                QTimer::singleShot(8000,cam,[cam]{cam->start(3000);});
            }
            qa->start(250);
        }
    }

    HorizonDifficultyGraph* networkDifficultyGraph() const
    { return m_difficultyMode->graph(); }

    void setSurvivalVisible(bool visible)
    {
        m_yieldVisible=false;m_yieldGraph->hide();
        m_survivalVisible=visible;
        if(m_constellationContent)m_constellationContent->setVisible(!visible);
        if(m_constellationHeader)m_constellationHeader->setHeaderVisible(!visible);
        positionGraphControls();
        update();
    }
    void setYieldVisible() {
        m_yieldVisible=true;m_survivalVisible=false;
        if(m_constellationContent)m_constellationContent->hide();
        if(m_constellationHeader)m_constellationHeader->setHeaderVisible(false);
        m_yieldGraph->show();positionGraphControls();update();
    }
    void setGraphControls(QWidget* current, QWidget* history, QWidget* survival,
                          QWidget* constellations, QWidget* yield, RiecoinConstellationGraph* content)
    {
        m_graphButtons={current,history,survival,constellations,yield};
        m_constellationContent=content;
        if(content){content->setParent(this);content->hide();}
        m_constellationHeader=content;
        if(content){content->setHeaderHost(this);content->setHeaderVisible(false);}
        positionGraphControls();
    }
    void setHistoryMode(bool history)
    {
        m_historyMode = history;
        for (auto it = m_deviceMetrics.begin(); it != m_deviceMetrics.end(); ++it)
            applyViewTotals(it.key(), it.value());
        rebuildAggregateTupleCounts();
    }

    void setStateText(QString value, QColor color)
    {
        m_state = std::move(value);
        m_stateColor = std::move(color);
        update();
    }

    void setReceiptMetrics(const QHash<QString, QString>& values)
    {
        m_device = values.value(QStringLiteral("device"), QStringLiteral("Unbound device"));
        m_uuid = values.value(QStringLiteral("uuid"), QStringLiteral("—"));
        m_candidatesPerSecond = localizedReal(
            values.value(QStringLiteral("q0_candidates_per_s")), 1);
        m_componentQ0CandidatesPerSecond = localizedReal(
            values.value(QStringLiteral("component_q0_candidates_s")), 1);
        m_positionsPerSecond = localizedInteger(
            values.value(QStringLiteral("q0_positions_per_s")));
        m_prpPerSecond = localizedInteger(values.value(QStringLiteral("live_prp_average_5s"),values.value(QStringLiteral("q0_prp_per_s"))));
        m_prpPerCandidate = localizedReal(
            values.value(QStringLiteral("q0_prp_per_candidate")), 3);
        m_kernelMs = localizedReal(values.value(QStringLiteral("q0_measured_ms")), 3);
        m_survivors = localizedInteger(values.value(QStringLiteral("survivors")));
        m_domain = localizedInteger(values.value(QStringLiteral("fixture_candidates")));
        m_shareCandidates = localizedInteger(values.value(QStringLiteral("oracle_accepted")));
        m_mismatches = localizedInteger(values.value(QStringLiteral("mismatch_words")));
        m_tupleCounts = processingTupleCounts(values);
        bool directROk = false;
        const double directR = QLocale::c().toDouble(values.value(QStringLiteral("r")), &directROk);
        if ((directROk && directR > 0.0) ||
            (m_tupleCounts.size() >= 2 && m_tupleCounts.at(1) > 0.0)) {
            const double r = directROk ? directR
                                       : m_tupleCounts.at(0) / m_tupleCounts.at(1);
            bool difficultyOk = false;
            const double difficulty = QLocale::c().toDouble(
                values.value(QStringLiteral("target_bits")), &difficultyOk);
            m_r = horizonEnglishLocale().toString(r, 'f', 2);
            const QString rStarRaw = values.value(QStringLiteral("r_star"));
            bool rStarOk = false;
            const double rStar = QLocale::c().toDouble(rStarRaw, &rStarOk);
            m_rStar = rStarOk && std::isfinite(rStar) && rStar > 0.0
                ? horizonEnglishLocale().toString(rStar, 'f', 3)
                : QStringLiteral("—");
            m_blocksPerDay = localizedReal(values.value(QStringLiteral("exact_per_day")), 2);
            m_a = QStringLiteral("N/A");
            if (difficultyOk && std::isfinite(difficulty) && difficulty > 0.0) {
                m_difficulty = horizonEnglishLocale().toString(difficulty, 'f', 3);
            } else {
                m_difficulty = QStringLiteral("—");
            }
        } else {
            m_r = QStringLiteral("—");
            m_rStar = QStringLiteral("—");
            m_blocksPerDay = QStringLiteral("—");
            m_a = QStringLiteral("N/A");
        }
        m_primorialNumber = values.value(QStringLiteral("primorial_number"), QStringLiteral("—"));
        m_sieveBits = values.value(QStringLiteral("fixture_candidates"), QStringLiteral("—"));
        m_primeTableLimit = values.value(QStringLiteral("prime_limit"), QStringLiteral("—"));
        const bool networkSubmitted = values.value(QStringLiteral("network_submitted")) ==
            QStringLiteral("1");
        if (RiecoinSoloUi::isSolo(values)) {
            m_accepted = m_rejected = m_stale = m_errors = QStringLiteral("—");
            m_networkState = QStringLiteral("SOLO · BLOCK OUTCOMES ON CPU CARD");
        } else if (networkSubmitted) {
            m_accepted = localizedInteger(values.value(QStringLiteral("accepted")));
            m_rejected = localizedInteger(values.value(QStringLiteral("rejected")));
            m_stale = localizedInteger(values.value(QStringLiteral("stale")));
            m_errors = localizedInteger(values.value(QStringLiteral("errors")));
            m_networkState = QStringLiteral("NETWORK OUTCOMES");
        } else {
            m_accepted = m_rejected = m_stale = m_errors = QStringLiteral("—");
            m_networkState = QStringLiteral("OFFLINE · NOT SUBMITTED");
        }
        update();
    }

    void setReceiptMetricsForGpu(const QString& uuid,
                                 const QHash<QString, QString>& values)
    {
        const auto merged = mergeDeviceMetrics(uuid, values);
        setReceiptMetrics(merged);
        rebuildAggregateTupleCounts();
    }

    void setLiveMetricsForGpu(const QString& uuid,
                              const QHash<QString, QString>& values)
    {
        const auto merged = mergeDeviceMetrics(uuid, values);
        animFeed(uuid.toUpper(),m_runTotals.value(uuid.toUpper()).tuples);
        setReceiptMetrics(merged);
        rebuildAggregateTupleCounts();
    }

    void observeOwnedProof(const QString& uuid, const QString& scope, const QString& line)
    {
        const auto event=QJsonDocument::fromJson(line.toUtf8()).object();
        const qint64 tick=event.value("event_tick_ms").toInteger(-1);
        if(tick<0 || uuid.isEmpty() || scope.isEmpty())return;
        auto& tracker=m_ownedProofs[uuid.toUpper()];
        tracker.bind(scope,quint64(tick));
        tracker.source(true,true,quint64(tick));
        tracker.consume(event,quint64(tick));
        m_ownedProofSnapshots.insert(uuid.toUpper(),tracker.snapshot(quint64(tick)));
    }
    RiecoinMeasuredYield::Snapshot proofSnapshot(const QString& key) const
    {
        return m_runningDevices.contains(key) && m_ownedProofSnapshots.contains(key)
            ?m_ownedProofSnapshots.value(key):m_externalObservations.value(key).measuredYield;
    }
    void setDeviceRunning(const QString& uuid, bool running)
    {
        if (running) m_runningDevices.insert(uuid.toUpper());
        else {m_runningDevices.remove(uuid.toUpper());m_deviceHardware.remove(uuid.toUpper());}
        update();
    }
    bool cardMiningActive(const QString& key) const {
        if(m_runningDevices.contains(key))return true;
        const auto o=m_externalObservations.value(key);
        return (o.identityValid||o.testActive)&&!horizonMiningWorker(o.backendPid,o.runId).identity.isEmpty();
    }
    QVariantList miningCardStates() const {
        QVariantList result;for(const auto& d:m_devices)result.append(HorizonCardState(d.deviceId,d.name,cardMiningActive(d.deviceId.toUpper())));return result;
    }
    QVector<HorizonMiningWorker> externalClockWorkers() const {
        QVector<HorizonMiningWorker> result;
        for(const auto& o:m_externalObservations)if(o.identityValid||o.testActive){
            // Session continuity is process birth, not a mutable manifest label.
            // Placement/version epochs are exposed independently on the card.
            auto w=horizonMiningWorker(o.backendPid);if(!w.identity.isEmpty())result.append(w);
        }return result;
    }
    QSet<QString> telemetryActiveDeviceIds() const
    {
        QSet<QString> active=m_runningDevices;
        for(auto it=m_externalObservations.cbegin();it!=m_externalObservations.cend();++it)
            if(it->identityValid || it->testActive)active.insert(it.key());
        return active;
    }

    void setExternalObservation(const RiecoinExternalObservation& observation, const QString& source = QStringLiteral("fixture"))
    {
        const QString previous=m_externalSourceDevices.value(source);
        if(!previous.isEmpty())m_externalObservations.remove(previous);
        if (!observation.gpuUuid.isEmpty())
        {
            const auto key=observation.gpuUuid.toUpper();
            m_externalSourceDevices.insert(source,key);
            m_externalObservations.insert(key,observation);
            m_yieldGraph->observe(key,observation.measuredYield,
                HorizonDeviceVisuals::identityColor(m_deviceColors,key,QStringLiteral("GPU")));
        }
        else if(observation.configured && !previous.isEmpty()) {
            auto invalid=observation;invalid.gpuUuid=previous;
            m_externalObservations.insert(previous,invalid);
        }
        const QVector<double> processing = processingTupleCounts(observation.metrics);
        if(observation.identityValid && observation.telemetryFresh && !observation.testActive &&
           !m_runningDevices.contains(observation.gpuUuid.toUpper()) && !processing.isEmpty()) {
            // Reuse the durable per-work delta ledger. Repainting an observation
            // is not new work, and the next pool job must not reset the run.
            auto progress=observation.metrics;
            progress.insert(QStringLiteral("tuple_counts"),encodeTupleCounts(processing));
            progress.insert(QStringLiteral("work_id"),observation.runId+QLatin1Char('/')+
                observation.metrics.value(QStringLiteral("work_id")));
            progress.insert(QStringLiteral("phase"),QStringLiteral("external_tuple_progress"));
            mergeDeviceMetrics(observation.gpuUuid,progress);
        }
        if(observation.identityValid && observation.telemetryFresh && !observation.gpuUuid.isEmpty() &&
           !m_runningDevices.contains(observation.gpuUuid.toUpper()))
            animFeed(observation.gpuUuid.toUpper(),m_runTotals.value(observation.gpuUuid.toUpper()).tuples);
        rebuildAggregateTupleCounts();
        // No hover bubble on the mining surface: it fired everywhere (Alex, 19 Dec).
        setToolTip(QString());
    }

    QString displayedTupleCounts() const { return encodeTupleCounts(m_tupleCounts); }

    QHash<QString,QString> displayedDeviceMetrics(const QString& uuid) const
    {
        const auto key=uuid.toUpper();
        if(!m_externalObservations.contains(key) || m_runningDevices.contains(key))return m_deviceMetrics.value(key);
        const auto& observed=m_externalObservations[key];
        auto metrics=observed.metrics;
        metrics.insert("variant",observed.identityValid&&!observed.runtimeLabel.isEmpty()
            ?QStringLiteral("%1 · PID %2").arg(observed.runtimeLabel).arg(observed.backendPid)
            :QStringLiteral("EXTERNAL PID %1").arg(observed.backendPid));
        metrics.insert("runtime_sha256",observed.identityValid?observed.runtimeSha256:QString{});
        metrics.insert("miner_version",observed.identityValid?observed.runtimeLabel:QString{});
        metrics.insert("pci",observed.gpuPci);
        metrics.insert("external_run_id",observed.runId);
        metrics.insert("backend_pid",QString::number(observed.backendPid));
        return metrics;
    }

    void setCanaryNetworkReceipt(const QString& uuid,
                                 const QHash<QString, QString>& receipt,
                                 bool verified)
    {
        auto& metrics = m_deviceMetrics[uuid.toUpper()];
        metrics.insert(QStringLiteral("canary_network_verified"),
                       verified ? QStringLiteral("1") : QStringLiteral("0"));
        metrics.insert(QStringLiteral("last_network_e2e_c_s"),
                       receipt.value(QStringLiteral("canary_e2e_c_s")));
        metrics.insert(QStringLiteral("last_network_wall_s"),
                       receipt.value(QStringLiteral("canary_wall_s")));
        update();
    }

    void setDeviceIdentity(const QString& uuid,const QString& variant,
                           const QString& runtimeSha,const QString& pci)
    {
        auto& metrics=m_deviceMetrics[uuid.toUpper()];
        for(const auto& field:{QStringLiteral("q0_candidates_per_s"),QStringLiteral("e2e_c_s"),
                QStringLiteral("mode"),QStringLiteral("protocol"),QStringLiteral("network_submitted"),
                QStringLiteral("accepted_blocks"),QStringLiteral("rejected_blocks"),
                QStringLiteral("unknown_blocks"),QStringLiteral("solo_errors"),QStringLiteral("outcome_scope"),
                QStringLiteral("r"),QStringLiteral("r_star"),QStringLiteral("r_vector"),
                QStringLiteral("q7_strict_r_vector"),QStringLiteral("component_q0_candidates_s"),
                QStringLiteral("q0_prp_per_s"),QStringLiteral("work_id"),
                QStringLiteral("live_c_s_instantaneous"),QStringLiteral("live_c_s_ema"),
                QStringLiteral("live_c_s_average_5s"),QStringLiteral("live_prp_average_5s"),QStringLiteral("live_c_s_average_window_s"),
                QStringLiteral("canary_network_verified"),QStringLiteral("last_network_e2e_c_s"),
                QStringLiteral("last_network_wall_s")}) metrics.remove(field);
        metrics.insert(QStringLiteral("variant"),variant);
        metrics.insert(QStringLiteral("runtime_sha256"),runtimeSha);
        metrics.insert(QStringLiteral("pci"),pci);
        m_deviceEngineMs.remove(uuid.toUpper());
        m_liveRates.remove(uuid.toUpper());
        update();
    }

    void setLiveMetrics(const QHash<QString, QString>& values)
    {
        m_candidatesPerSecond = localizedReal(
            values.value(QStringLiteral("q0_candidates_per_s")), 1);
        m_positionsPerSecond = localizedInteger(
            values.value(QStringLiteral("q0_positions_per_s")));
        m_prpPerSecond = localizedInteger(values.value(QStringLiteral("live_prp_average_5s"),values.value(QStringLiteral("q0_prp_per_s"))));
        m_survivors = localizedInteger(
            values.value(QStringLiteral("q0_survivors_per_loop")));
        m_uptime = localizedReal(values.value(QStringLiteral("elapsed_s")), 1);
        m_networkState = QStringLiteral("OFFLINE COMPONENT · NOT SUBMITTED");
        update();
    }

    void setHardwareTelemetry(const QString& utilization, const QString& vram,
                              const QString& power, const QString& temperature,
                              const QString& smClock, const QString& fan,
                              const QString& throttle)
    {
        m_gpuUtilization = utilization;
        m_vram = vram;
        m_power = power;
        m_temperature = temperature;
        m_smClock = smClock;
        m_fan = fan;
        m_throttle = throttle;
        bool powerOk = false;
        bool rateOk = false;
        const double watts = QLocale::c().toDouble(power, &powerOk);
        const QString rawRate = m_candidatesPerSecond;
        const double rate = horizonEnglishLocale().toDouble(rawRate, &rateOk);
        m_candidatesPerWatt = powerOk && rateOk && watts > 0.0
            ? horizonEnglishLocale().toString(rate / watts, 'f', 1)
            : QStringLiteral("—");
        update();
    }

    void setHardwareTelemetryForGpu(const QString& uuid, const QString& utilization,
                                    const QString& vram, const QString& power,
                                    const QString& temperature, const QString& smClock,
                                    const QString& fan, const QString& throttle)
    {
        QHash<QString, QString> hardware;
        hardware.insert(QStringLiteral("gpu"), utilization);
        hardware.insert(QStringLiteral("vram"), vram);
        hardware.insert(QStringLiteral("power"), power);
        hardware.insert(QStringLiteral("temperature"), temperature);
        hardware.insert(QStringLiteral("clock"), smClock);
        hardware.insert(QStringLiteral("fan"), fan);
        hardware.insert(QStringLiteral("throttle"), throttle);
        m_deviceHardware.insert(uuid.toUpper(), hardware);
        if (uuid.compare(QLatin1String(RIECOIN_AUTHORIZED_GPU_UUID),
                         Qt::CaseInsensitive) == 0) {
            setHardwareTelemetry(utilization, vram, power, temperature,
                                 smClock, fan, throttle);
        }
        update();
    }

    void registerDevice(const FrontierResourceDevice& device)
    {
        if(device.deviceId.trimmed().isEmpty())return;
        for(auto& existing:m_devices)
            if(existing.deviceId.compare(device.deviceId,Qt::CaseInsensitive)==0){existing=device;return;}
        m_devices.append(device);
        HorizonDeviceVisuals::identityColor(m_deviceColors,device.deviceId,device.kind);
        m_scrollToEnd=true;update();
    }
    void setResourceInventory(const FrontierResourceTelemetrySnapshot& snapshot)
    {
        if(snapshot.valid){
            QVector<FrontierResourceDevice> devices;
            QSet<QString> seen;
            for(const auto& device:snapshot.devices){
                const QString id=device.deviceId.trimmed().toUpper();
                if(id.isEmpty()||seen.contains(id))continue;
                seen.insert(id);devices.append(device);
                HorizonDeviceVisuals::identityColor(m_deviceColors,device.deviceId,device.kind);
            }
            if(devices.size()!=m_devices.size())m_scrollToEnd=true;
            const bool changed=devices.size()!=m_devices.size();
            m_devices=devices;
            if(changed)positionGraphControls();
        }
        if(!snapshot.valid||snapshot.stale)m_deviceHardware.clear();
        update();
    }
    void setResourceLimits(const FrontierResourceDevice& device)
    {
        auto& hardware=m_deviceHardware[device.deviceId.toUpper()];
        bool ok=false;const double total=device.memoryTotalBytes.toDouble(&ok);
        if(ok)hardware.insert(QStringLiteral("memory_total_mib"),QString::number(total/1048576.));
        if(device.powerLimitWatts)hardware.insert(QStringLiteral("power_limit"),QString::number(*device.powerLimitWatts));
    }
    QVector<QRectF> deviceCards() const
    {
        std::vector<double> widths;
        for(const auto& d:m_devices)widths.push_back(d.kind.compare(QStringLiteral("CPU"),Qt::CaseInsensitive)==0?(compactCards()?400.:300.):(compactCards()?600.:520.));
        const qreal total=FrontierDeviceStripMixedTotalWidth(widths,14.);
        m_cardScrollMaximum=FrontierDeviceStripMaximumScroll(total,width()-16.);
        m_cardScroll=m_scrollToEnd?m_cardScrollMaximum:std::clamp(m_cardScroll,0.,m_cardScrollMaximum);
        m_scrollToEnd=false;
        qreal x=FrontierDeviceStripStartX(8.,width()-16.,total,m_cardScroll);
        QVector<QRectF> cards;
        for(qsizetype i=0;i<qsizetype(widths.size());++i){
            const bool compact=i<m_devices.size()&&cardCompact(m_devices[i].deviceId.toUpper());
            cards.append(QRectF(x,RiecoinCardLayout::CardTop,widths[i],compact?CompactCardHeight:cardHeight()));x+=widths[i]+14.;}
        return cards;
    }
    static constexpr qreal CompactCardHeight=64;
    bool cardCompact(const QString& key) const {return !m_expandedCards.contains(key);}
    static QRectF cardChevron(const QRectF& card) {return QRectF(card.left()+8,card.top()+7,16,17);}
    qreal stripHeight() const {
        if(m_devices.isEmpty())return RiecoinCardLayout::Height;
        qreal h=0;for(const auto& d:m_devices)h=std::max(h,cardCompact(d.deviceId.toUpper())?CompactCardHeight:cardHeight());
        return h;
    }
    // The graph keeps its original place (cards at full height); the band only uses the room
    // the compact cards free. An expanded card pushes the graph down by the band's minimum only.
    QRectF animBandRect() const {
        const qreal top=RiecoinCardLayout::CardTop+stripHeight()+(m_cardScrollMaximum>0?14.:8.);
        const qreal originalGraphTop=RiecoinCardLayout::CardTop+cardHeight()+(compactCards()?10.:24.);
        const qreal w=std::min(std::max(qreal(1),width()-16.),qreal(1200));
        return QRectF((width()-w)/2.,top,w,std::clamp(originalGraphTop-8.-top,qreal(120),qreal(260)));
    }
    qreal cardHeight() const {
        // Five measured Q rows, not the former fifteen-row allocation.
        return compactCards()?275.:375.;
    }
    bool compactCards() const {return height()<800;}
    static int ratioRows(const QRectF& card) {return card.height()<340?1:(card.width()<420.?2:1);}
    static qreal detailTop(const QRectF& card) {return card.height()<340?92.:112.;}
    static qreal ratioTop(const QRectF& card) {return card.height()<340?121.:153.;}
    static qreal yieldTop(const QRectF& card) {return card.height()<340?137.:153.+20.*ratioRows(card)+4.;}
    // Alex, 19 Dec: the graphs no longer switch between stacked and side by side with the window
    // height; survival and validated results always sit side by side.
    static bool sideBySideGraphs(const QRectF&) {return true;}
    QRectF validatedPanel(const QRectF& graph) const {
        return sideBySideGraphs(graph) ? QRectF(graph.center().x()+14,graph.top()+54,graph.width()/2.-34,graph.height()-60)
                                 : QRectF(graph.left()+20,graph.bottom()-81,graph.width()-40,77);
    }
    int inventoryCount() const {return m_devices.size();}
    std::function<void(const QString&,bool,bool)> deviceControl;
    static QRectF cpuThreadSlider(const QRectF& card) {return QRectF(card.right()-132,card.top()+30,116,6);}
    int cpuThreadSelection(const QString& key,const QRectF& card,qreal x) const {
        const int capacity=std::max(1,displayedDeviceMetrics(key).value("cpu_threads_capacity").toInt());
        const auto slider=cpuThreadSlider(card);
        return 1+qRound(std::clamp((x-slider.left())/slider.width(),0.,1.)*(capacity-1));
    }
    void requestCpuThreads(const QString& key,int count) {
        const auto observed=m_externalObservations.value(key);
        const auto metrics=displayedDeviceMetrics(key);
        const QString path=metrics.value("cpu_thread_control"),token=metrics.value("cpu_thread_control_token");
        if(!observed.identityValid||!observed.telemetryFresh||path.isEmpty()||token.isEmpty())return;
        static qint64 lastRequest=0;
        const qint64 id=lastRequest=std::max(lastRequest+1,QDateTime::currentMSecsSinceEpoch());
        const QJsonObject request{{"schema","horizon-cpu-threads-v1"},{"backend_pid",observed.backendPid},
            {"control_token",token},{"request_id",id},{"threads",count}};
        QSaveFile file(path);const auto bytes=QJsonDocument(request).toJson(QJsonDocument::Compact);
        if(file.open(QIODevice::WriteOnly)&&file.write(bytes)==bytes.size()&&file.commit())m_requestedCpuThreads[key]=count;
        else m_requestedCpuThreads.remove(key);
        update();
    }
    void setControlState(const QString& key,const QString& state)
    { if(state.isEmpty())m_controlStates.remove(key.toUpper());else m_controlStates[key.toUpper()]=state;update(); }
    void setCpuEngineAvailability(const QString& key,bool ready,bool pending)
    {
        if(key.isEmpty())return;
        const QString state=ready?QStringLiteral("READY"):
            pending?QStringLiteral("CHECKING"):QStringLiteral("LOCKED · CHECK CONFIG");
        if(m_cpuEngineAvailability.value(key.toUpper())==state)return;
        m_cpuEngineAvailability[key.toUpper()]=state;update();
    }
    qreal cardScroll() const {deviceCards();return m_cardScroll;}
    QStringList inventoryIds() const {QStringList ids;for(const auto& d:m_devices)ids.append(d.deviceId.toUpper());return ids;}
    QString candidatesPerSecondText() const { return m_candidatesPerSecond; }
    QString positionsPerSecondText() const { return m_positionsPerSecond; }
    QHash<QString,QString> semanticSnapshot(const QString& uuid) const
    {
        return m_deviceMetrics.value(uuid.toUpper());
    }

public:
    void setHeaderClock(QWidget* clock)
    {
        m_headerClock=clock;clock->setParent(this);clock->move(qMax(380,width()-clock->width()-8),4);clock->show();
    }
protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QWidget::resizeEvent(event);positionGraphControls();
        if(m_headerClock)m_headerClock->move(qMax(380,width()-m_headerClock->width()-8),4);
    }
    void mousePressEvent(QMouseEvent* event) override
    {
        const auto cards=deviceCards();
        if(event->button()==Qt::LeftButton)for(int i=0;i<cards.size()&&i<m_devices.size();++i)
            if(cardChevron(cards[i]).adjusted(-4,-4,4,4).contains(event->position())){
                const QString key=m_devices[i].deviceId.toUpper();
                if(m_expandedCards.contains(key))m_expandedCards.remove(key);else m_expandedCards.insert(key);
                positionGraphControls();update();event->accept();return;
            }
        if(event->button()==Qt::LeftButton)for(int i=0;i<cards.size();++i){
            const QString key=m_devices[i].deviceId.toUpper();
            const auto metrics=displayedDeviceMetrics(key);
            if(m_devices[i].kind.compare("CPU",Qt::CaseInsensitive)==0 && !cardCompact(m_devices[i].deviceId.toUpper()) &&
               !metrics.value("cpu_thread_control").isEmpty() && metrics.value("cpu_threads_capacity").toInt()>0 &&
               cpuThreadSlider(cards[i]).adjusted(-5,-7,5,7).contains(event->position())){
                m_threadDragKey=key;m_threadDragCard=cards[i];
                m_requestedCpuThreads[key]=cpuThreadSelection(key,cards[i],event->position().x());
                update();event->accept();return;
            }
        }
        if(event->button()==Qt::LeftButton)for(int i=0;i<cards.size();++i){
            const QRectF area(cards[i].left()+8,cards[i].top()+yieldTop(cards[i]),cards[i].width()-16,cards[i].height()-yieldTop(cards[i])-8);
            if(area.height()>=120 && HorizonMeasuredYieldPanel::stageButton(area).contains(event->position())){
                const QString key=m_devices[i].deviceId.toUpper();
                m_yieldPanelStage[key]=(m_yieldPanelStage.value(key,1)+1)%3;update();event->accept();return;
            }
        }
        if(event->button()==Qt::LeftButton && deviceControl) {
            for(int i=0;i<cards.size();++i) {
                const QRectF hit(cards[i].right()-140,cards[i].top()+7,128,17);
                if(!hit.contains(event->position()))continue;
                const auto& device=m_devices[i];const QString key=device.deviceId.toUpper();
                if(!m_controlStates.contains(key))deviceControl(key,
                    device.kind.compare(QStringLiteral("CPU"),Qt::CaseInsensitive)==0,
                    m_runningDevices.contains(key)||m_externalObservations.value(key).identityValid);
                event->accept();return;
            }
        }
        if(event->button()==Qt::LeftButton &&
           event->position().y()>=RiecoinCardLayout::CardTop &&
           event->position().y()<RiecoinCardLayout::CardTop+RiecoinCardLayout::Height &&
           m_cardScrollMaximum>0){
            m_draggingCards=true;
            m_cardDragAnchor=event->position().x()+m_cardScroll;
            setCursor(Qt::ClosedHandCursor);QToolTip::hideText();event->accept();return;
        }
        QWidget::mousePressEvent(event);
    }
    void mouseMoveEvent(QMouseEvent* event) override
    {
        if(!m_threadDragKey.isEmpty()){
            m_requestedCpuThreads[m_threadDragKey]=cpuThreadSelection(m_threadDragKey,m_threadDragCard,event->position().x());
            update();event->accept();return;
        }
        if(m_draggingCards){
            m_graphBubble->hide();
            m_cardScroll=std::clamp(m_cardDragAnchor-event->position().x(),0.,m_cardScrollMaximum);
            m_scrollToEnd=false;update();event->accept();return;
        }
        setCursor(event->position().y()>=RiecoinCardLayout::CardTop&&
                  event->position().y()<RiecoinCardLayout::CardTop+RiecoinCardLayout::Height&&
                  m_cardScrollMaximum>0
            ?Qt::OpenHandCursor:Qt::ArrowCursor);
        QWidget::mouseMoveEvent(event);
        if(graphPanel().contains(event->position())&&m_survivalVisible&&!m_difficultyMode->active()) {
            QHelpEvent help(QEvent::ToolTip,event->position().toPoint(),event->globalPosition().toPoint());
            this->event(&help);
        } else m_graphBubble->hide();
    }
    void leaveEvent(QEvent* event) override {m_graphBubble->hide();QWidget::leaveEvent(event);}
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if(event->button()==Qt::LeftButton&&!m_threadDragKey.isEmpty()){
            const QString key=m_threadDragKey;m_threadDragKey.clear();
            requestCpuThreads(key,m_requestedCpuThreads.value(key));event->accept();return;
        }
        if(event->button()==Qt::LeftButton&&m_draggingCards){
            m_draggingCards=false;setCursor(Qt::OpenHandCursor);event->accept();return;
        }
        QWidget::mouseReleaseEvent(event);
    }
    void wheelEvent(QWheelEvent* event) override
    {
        if(event->position().y()>=RiecoinCardLayout::CardTop&&
           event->position().y()<RiecoinCardLayout::CardTop+RiecoinCardLayout::Height&&
           m_cardScrollMaximum>0){
            const auto d=event->pixelDelta();
            m_cardScroll-=d.isNull()?(event->angleDelta().x()!=0?event->angleDelta().x():event->angleDelta().y()):(d.x()!=0?d.x():d.y());
            m_cardScroll=std::clamp(m_cardScroll,0.,m_cardScrollMaximum);
            m_scrollToEnd=false;update();event->accept();return;
        }
        QWidget::wheelEvent(event);
    }
    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::ToolTip) {
            const auto* help = static_cast<QHelpEvent*>(event);
            const auto cards=deviceCards();
            const std::array<QString, 7> tooltips{
                QStringLiteral("GPU BUSY — instantaneous CUDA utilization (%). Hardware activity is not useful E2E throughput."),
                QStringLiteral("VRAM — dedicated GPU memory utilization (%), as in Gapcoin. Full reported usage below is in MiB; it does not measure throughput."),
                QStringLiteral("W — instantaneous GPU power in watts; used to calculate measured c/s/W."),
                QStringLiteral("Temperature in degrees Celsius. The details below show fan speed, clock and throttle reason."),
                QStringLiteral("c/s — short rolling average (~5 seconds), measured completed-candidate deltas / actual worker-frontier duration. No EMA or interpolation; resets with work/runtime identity and stale data. Raw interval rate remains in diagnostics. K = 1,000; M = 1,000,000."),
                QStringLiteral("r — measured empirical r0 = candidates entering the first test / positive verdicts. Distinct from theoretical r* = D ln(2) times the product of (1−1/p) over the sieve. Strict conditional ratios and min-5/7 classification remain separate."),
                QStringLiteral("b/d — continuous current-run estimate: 86,400 × accumulated c/s / accumulated r0^7. It does not reset at a job boundary. The equal-ratio model is not an observed block count or a guarantee; strict verified results remain separate."),
            };
            for(qsizetype cardIndex=0;cardIndex<cards.size();++cardIndex){
                const QRectF& card=cards[cardIndex];
                const auto& device=m_devices[cardIndex];
                const QString uuid=device.deviceId;
                const bool cpu=device.kind.compare(QStringLiteral("CPU"),Qt::CaseInsensitive)==0;
                const auto metrics=displayedDeviceMetrics(uuid);
                if(QRectF(card.left(),card.top()+157,card.width(),card.height()-157).contains(help->pos())) {
                    const auto measured=proofSnapshot(uuid.toUpper());
                    const QString tip=QStringLiteral("MEASURED PROOF EVENTS — exact class 5/6/7 of 7, never V0…V7 viability.\nSeen: N/D until a pre-validation event source is qualified.\nValidated: individually admitted GMP32 min5-with-holes proof, not a certificate of primality or completed stage coverage.\nSent: share_submitted, not a pool acceptance.\nWindows are (now − duration, now], using producer event_tick_ms. Every * count is observed-only with incomplete coverage (startup, gap, backlog or malformed record). N/D is not zero.\nScope: %1\nCoverage state: %2\nPhysical r0…r6 = tested / positive verdicts: %3\nNo cross-device/run summation or rates-to-count interpolation.")
                        .arg(measured.scope.isEmpty()?QStringLiteral("No verified event source"):measured.scope,measured.reason,physicalRatios(metrics));
                    QToolTip::showText(help->globalPos(),tip,this);return true;
                }
                if(QRectF(card.left(),card.top(),card.width(),40).contains(help->pos())) {
                    const QString tip=QStringLiteral("%1 · Device %2 · PCI %3\nRuntime SHA256 %4\nWork %5\nChanging the variant invalidates previous throughput. STALE means no fresh engine event.")
                        .arg(device.name,uuid,
                             metrics.value(QStringLiteral("pci")),metrics.value(QStringLiteral("runtime_sha256")),metrics.value(QStringLiteral("work_id")));
                    QToolTip::showText(help->globalPos(),tip+QStringLiteral("\nExternal run: %1\n%2").arg(
                        metrics.value("external_run_id",QStringLiteral("not attached")),metrics.value("rate_scope")),this);return true;
                }
                if(QRectF(card.left(),card.top()+detailTop(card),card.width(),
                           card.height()-RiecoinCardLayout::DetailTop).contains(help->pos())){
                    const auto h=m_deviceHardware.value(uuid.toUpper());
                    const QString tip=QStringLiteral("Device: %1\nAccepted: %2 · Rejected: %3 · Stale: %4 · Errors: %5\nClock: %6 MHz · Fan: %7% · Throttle: %8\nTarget: %9 bits\nQ0 component: %10 candidates/s · PRP: %11 tests/s\nPositions: %12 /s · Empirical r0: %13")
                        .arg(uuid,metrics.value("accepted","—"),metrics.value("rejected","—"),
                             metrics.value("stale","—"),metrics.value("errors","—"),
                             h.value("clock","—"),h.value("fan","—"),h.value("throttle","UNKNOWN"),
                             metrics.value("target_bits","—"),metrics.value("component_q0_candidates_s","—"),
                             metrics.value("q0_prp_per_s","—"),metrics.value("q0_positions_per_s","—"),
                             metrics.value("r","—"));
                    const auto displayTip=RiecoinSoloUi::isSolo(metrics)
                        ?QStringLiteral("CPU SOLO · %1\nCurrent-run node outcomes, not pool shares or local proofs.\nQ0/wall %2 c/s · target %3 bits\nNo lifetime block count inferred.")
                            .arg(RiecoinSoloUi::outcomes(metrics),metrics.value("e2e_c_s","—"),metrics.value("target_bits","—"))
                        :tip;
                    QToolTip::showText(help->globalPos(),displayTip + miningPowerTooltip(metrics),this);return true;
                }
                for(int index=0;index<(cpu?5:6);++index){
                    const QRectF hit=RiecoinCardLayout::gauge(card,index,cpu?5:6).hit;
                    if (!hit.contains(help->pos())) continue;
                    QString tip=cpu&&index==0?QStringLiteral("HOST LOAD — physical CPU utilization, not mining throughput."):
                        cpu&&index==1?QStringLiteral("RAM — shared system memory, not an independent per-socket allocation."):
                        cpu&&index==2?QStringLiteral("c/s — completed-batch end-to-end candidate throughput, including orchestration."):
                        cpu&&index==3?QStringLiteral("PRP/s — physical probable-prime tests per second, not chains or accepted shares."):
                        cpu&&index==4?tooltips[5]:tooltips[index];
                    const auto hardware = m_deviceHardware.value(uuid.toUpper());
                    const std::array<QString,7> preciseValues{
                        hardware.value(QStringLiteral("gpu")),hardware.value(QStringLiteral("vram")),
                        hardware.value(QStringLiteral("power")),hardware.value(QStringLiteral("temperature")),
                        metrics.value(QStringLiteral("live_c_s_instantaneous")),metrics.value(QStringLiteral("r")),
                        metrics.value(QStringLiteral("run_modeled_blocks_per_day"))};
                    if(!cpu && !preciseValues[index].isEmpty())
                        tip += QStringLiteral("\nFull reported value: %1").arg(preciseValues[index]);
                    if (index == 4) tip += QStringLiteral("\nFull-wall E2E average: %1 c/s\nQ0 component: %2 candidates/s")
                        .arg(metrics.value(QStringLiteral("q0_candidates_per_s"), QStringLiteral("—")),
                             metrics.value(QStringLiteral("component_q0_candidates_s"), QStringLiteral("—")));
                    if (index == 5) tip += QStringLiteral("\nr0…r6 (physical tests / positive verdicts): %1\nQ7/input : %2")
                        .arg(physicalRatios(metrics), metrics.value(QStringLiteral("q7_input_ratio"), QStringLiteral("—")));
                    if (index == 6) tip += QStringLiteral("\nObserved verified-result rate, projected per day: %1\nWindow: %2 s · Approx. 95% CI: %3 verified results/day\nExact GMP32 : %4 · submitted : %5 · A/R/S : %6/%7/%8")
                        .arg(localizedReal(metrics.value(QStringLiteral("exact_per_day")),1))
                        .arg(metrics.value(QStringLiteral("observed_window_s")), metrics.value(QStringLiteral("exact_day_ci95"), QStringLiteral("—")),
                             metrics.value(QStringLiteral("exact_total")), metrics.value(QStringLiteral("submitted")),
                             metrics.value(QStringLiteral("accepted")), metrics.value(QStringLiteral("rejected")), metrics.value(QStringLiteral("stale")));
                    if (index == 2) {
                        bool pOk=false, cOk=false;
                        const double watts=QLocale::c().toDouble(m_deviceHardware.value(uuid.toUpper()).value(QStringLiteral("power")), &pOk);
                        const double cps=QLocale::c().toDouble(metrics.value(QStringLiteral("live_c_s_instantaneous")), &cOk);
                        tip += QStringLiteral("\nc/s/W : %1").arg(pOk && cOk && watts>0
                            ? horizonEnglishLocale().toString(cps/watts, 'f', 1) : QStringLiteral("—"));
                    }
                    QToolTip::showText(help->globalPos(), tip, this, hit.toRect());
                    return true;
                }
            }
            if (m_survivalVisible) {
                const auto graph=graphPanel();
                const QString tip=HorizonValidatedSurvival::tooltip(help->pos(),validatedPanel(graph),validationLanes());
                if(!tip.isEmpty()){QToolTip::showText(help->globalPos(),tip,this);return true;}
            }
            if (m_survivalVisible && !m_tupleCounts.isEmpty()) {
                const QRectF graph=graphPanel();
                const bool compactGraph=sideBySideGraphs(graph);
        const QRectF plot = compactGraph ? QRectF(graph.left()+58,graph.top()+82,graph.width()/2.-84,graph.height()-124)
                                         : graph.adjusted(76,76,-24,-122);
                double maximumLog = 1.0;
                for (double value : m_tupleCounts)
                    maximumLog = std::max(maximumLog, std::log10(value + 1.0));
                for (int index = 0;
                     index < std::min<qsizetype>(8, m_tupleCounts.size()); ++index) {
                    const double x = plot.left() + plot.width() * index / 7.0;
                    const double ratio = std::log10(m_tupleCounts.at(index) + 1.0) /
                                         maximumLog;
                    const double y = plot.bottom() - ratio * plot.height();
                    const QRectF hit(x - 13.0, y - 13.0, 26.0, 26.0);
                    if (!hit.contains(help->pos())) continue;
                    const auto deviceCount = [this, index](const QString& uuid) {
                        QString raw = m_deviceMetrics.value(uuid.toUpper())
                                          .value(QStringLiteral("tuple_counts"));
                        raw.remove(QLatin1Char('['));
                        raw.remove(QLatin1Char(']'));
                        const QStringList parts = raw.split(QLatin1Char(','),
                                                            Qt::SkipEmptyParts);
                        if (index >= parts.size()) return QStringLiteral("—");
                        bool ok = false;
                        const qulonglong count = parts.at(index).trimmed().toULongLong(&ok);
                        return ok ? horizonEnglishLocale().toString(count) : QStringLiteral("—");
                    };
                    const qulonglong total = static_cast<qulonglong>(
                        std::llround(m_tupleCounts.at(index)));
                    const bool networkWork = std::any_of(
                        m_deviceMetrics.constBegin(), m_deviceMetrics.constEnd(),
                        [](const QHash<QString, QString>& metrics) {
                            return metrics.value(QStringLiteral("work_id"))
                                .startsWith(QStringLiteral("net-"));
                        });
                    const QString meaning = index == 0
                        ? QStringLiteral("completed Q0 PRP tests")
                        : index == 1
                            ? QStringLiteral("Q0 PRP passes; not GMP-validated results or pool ACKs")
                            : QStringLiteral("source-qualified processing checkpoint V%1; min5 paths can skip composite members, not a fixed-member prefix or validated prime class").arg(index);
                    const QString networkState = networkWork
                        ? QStringLiteral("NETWORK WORK · verified/submitted/A/R/S tracked separately")
                        : QStringLiteral("OFFLINE COMPONENT");
                    QString tip = QStringLiteral(
                        "V%1 — %2\n%3\nGPU lane 1 : %4 · GPU lane 2 : %5\n%6")
                        .arg(index)
                        .arg(horizonEnglishLocale().toString(total), meaning)
                        .arg(deviceCount(QString::fromLatin1(RIECOIN_AUTHORIZED_GPU_UUID)))
                        .arg(deviceCount(QString::fromLatin1(RIECOIN_AUXILIARY_GPU_UUID)))
                        .arg(networkState);
                    QStringList sources;
                    for(auto source=m_deviceMetrics.cbegin();source!=m_deviceMetrics.cend();++source) {
                        const auto counts=parseTupleCounts(source.value().value(QStringLiteral("tuple_counts")));
                        if(index<counts.size())sources.push_back(QStringLiteral("%1 : %2")
                            .arg(source.value().value(QStringLiteral("device"),source.key()),
                                 horizonEnglishLocale().toString(static_cast<qulonglong>(std::llround(counts[index])))));
                    }
                    tip+=QStringLiteral("\nOBSERVED SOURCES (unsupported counters omitted):\n")+sources.join(QLatin1Char('\n'));
                    for (const auto& gpu : {QString::fromLatin1(RIECOIN_AUTHORIZED_GPU_UUID),
                                            QString::fromLatin1(RIECOIN_AUXILIARY_GPU_UUID)}) {
                        const auto metrics=m_deviceMetrics.value(gpu.toUpper());
                        tip += QStringLiteral("\n%1 : exact %2 · submitted %3 · A/R/S %4/%5/%6 · pending %7 · invalidated exact %8\n%9")
                            .arg(gpu,metrics.value(QStringLiteral("exact_total")),metrics.value(QStringLiteral("submitted")),
                                 metrics.value(QStringLiteral("accepted")),metrics.value(QStringLiteral("rejected")),metrics.value(QStringLiteral("stale")),
                                 metrics.value(QStringLiteral("pending")),metrics.value(QStringLiteral("invalidated_exact")),metrics.value(QStringLiteral("last_outcome")));
                        tip += QStringLiteral("\nmember_prp_passed %1 · active_after_member %2")
                            .arg(metrics.value(QStringLiteral("member_prp_passed"),QStringLiteral("—")),
                                 metrics.value(QStringLiteral("active_after_member"),QStringLiteral("—")));
                    }
                    QString html=QStringLiteral("<div class='headline'>RIECOIN · SURVIVAL V%1</div><div class='device'>%2</div><table>").arg(index).arg(networkState.toHtmlEscaped());
                    html+=HorizonGraphTooltip::row("TOTAL",horizonEnglishLocale().toString(total));
                    html+=HorizonGraphTooltip::row("MEANING",meaning);
                    html+=HorizonGraphTooltip::row("GPU lane 1",deviceCount(QString::fromLatin1(RIECOIN_AUTHORIZED_GPU_UUID)));
                    html+=HorizonGraphTooltip::row("GPU lane 2",deviceCount(QString::fromLatin1(RIECOIN_AUXILIARY_GPU_UUID)));
                    html+=HorizonGraphTooltip::row("NETWORK","Candidate survival is not an accepted share. Exact verification and pool ACK remain separate.")+QStringLiteral("</table>");
                    QToolTip::hideText();m_graphBubble->present(this,help->pos(),hit.center(),html);
                    return true;
                }
            }
            QToolTip::hideText();
            m_graphBubble->hide();
        }
        return QWidget::event(event);
    }

    void paintEvent(QPaintEvent*) override
    {
        // A card appearing pushes the band and the graph down without a resize: keep the graph buttons on their panel.
        // The band's top moves with the card strip even when the graph's bottom stays: check both, before painting.
        if(graphPanel()!=m_controlsGraph||animBandRect()!=m_controlsBand)positionGraphControls();
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QRectF bounds(rect());
        painter.fillRect(bounds,HorizonDeviceVisuals::canvasBrush(bounds));

        qulonglong exactTotal=0, strictTotal=0, submittedTotal=0, acceptedTotal=0,
            rejectedTotal=0, staleTotal=0, errorTotal=0, invalidatedTotal=0,
            unknownTotal=0;
        bool strictKnown=false;
        bool externalExactUnknown=false;
        double liveCandidates=0.0, livePrp=0.0;
        int activeEngines=0;
        QString networkTarget=QStringLiteral("—"), primorial=QStringLiteral("—");
        auto displayedMetrics=m_deviceMetrics;
        for(auto it=m_externalObservations.cbegin();it!=m_externalObservations.cend();++it) {
            displayedMetrics.insert(it.key(),displayedDeviceMetrics(it.key()));
            if(it.value().identityValid && !m_runningDevices.contains(it.key()) &&
               !it.value().metrics.contains(QStringLiteral("exact_total"))) externalExactUnknown=true;
        }
        for (auto it=displayedMetrics.constBegin();it!=displayedMetrics.constEnd();++it) {
            const auto& metrics=it.value();
            exactTotal += metrics.value(QStringLiteral("exact_total")).toULongLong();
            strictTotal += metrics.value(QStringLiteral("strict_q7_exact_total")).toULongLong();
            strictKnown = strictKnown || metrics.value(QStringLiteral("strict_q7_known"))==QStringLiteral("1");
            submittedTotal += metrics.value(QStringLiteral("submitted")).toULongLong();
            acceptedTotal += metrics.value(QStringLiteral("accepted")).toULongLong();
            rejectedTotal += metrics.value(QStringLiteral("rejected")).toULongLong();
            staleTotal += metrics.value(QStringLiteral("stale")).toULongLong();
            errorTotal += metrics.value(QStringLiteral("errors")).toULongLong();
            unknownTotal += metrics.value(QStringLiteral("outcomes_unknown")).toULongLong();
            invalidatedTotal += metrics.value(QStringLiteral("invalidated_exact")).toULongLong();
            // Live CPU/GPU paths share consecutive completed-frontier deltas.
            // Closed stages retain their measured full-batch wall boundary.
            // A stopped engine must not retain a live rate.
            const auto externalState=m_externalObservations.value(it.key());
            const bool rateActive=m_runningDevices.contains(it.key()) ||
                (externalState.identityValid && externalState.telemetryFresh);
            bool rateOk=false;
            const double rate=QLocale::c().toDouble(metrics.value(QStringLiteral("live_c_s_average_5s"),metrics.value(QStringLiteral("live_c_s_instantaneous"),metrics.value(QStringLiteral("e2e_c_s")))),&rateOk);
            if(rateActive&&rateOk&&std::isfinite(rate)&&rate>=0.0)liveCandidates+=rate;
            bool prpOk=false;
            const double prp=QLocale::c().toDouble(metrics.value(QStringLiteral("live_prp_average_5s"),metrics.value(QStringLiteral("q0_prp_per_s"))),&prpOk);
            if(rateActive&&prpOk&&std::isfinite(prp)&&prp>=0.0)livePrp+=prp;
            if(networkTarget==QStringLiteral("—")&&!metrics.value(QStringLiteral("target_bits")).isEmpty())
                networkTarget=metrics.value(QStringLiteral("target_bits"));
            if(primorial==QStringLiteral("—")&&!metrics.value(QStringLiteral("primorial_number")).isEmpty())
                primorial=metrics.value(QStringLiteral("primorial_number"));
        }
        activeEngines=m_runningDevices.size();
        int externalEngines=0;
        for(auto it=m_externalObservations.cbegin();it!=m_externalObservations.cend();++it)
            if(it->identityValid&&!m_runningDevices.contains(it.key())){++activeEngines;++externalEngines;}

        drawRiecoinBrand(painter, width());

        const std::array<QString,5> summaryLabels{
            QStringLiteral("RIECOIN ENGINE"),QStringLiteral("LIVE C/S · PRP/S"),
            QStringLiteral("CONSTELLATIONS"),QStringLiteral("POOL A/R/S/E"),
            QStringLiteral("NETWORK TARGET")};
        const std::array<QString,5> summaryValues{
            activeEngines>0?QStringLiteral("%1 ACTIVE · SILVER/BRONZE").arg(activeEngines)
                           :QStringLiteral("OFF · SILVER + BRONZE"),
            QStringLiteral("%1 · %2").arg(RiecoinCardLayout::compact(liveCandidates),
                                            RiecoinCardLayout::compact(livePrp)),
            QStringLiteral("MIN5 %1 · Q7 %2").arg(externalExactUnknown?QStringLiteral("—"):QString::number(exactTotal))
                .arg(strictKnown?QString::number(strictTotal):QStringLiteral("—")),
            QStringLiteral("%1/%2/%3/%4").arg(acceptedTotal).arg(rejectedTotal)
                .arg(staleTotal).arg(errorTotal),
            QStringLiteral("P%1 · %2 bits").arg(primorial,networkTarget)};
        const std::array<QColor,5> summaryColors{
            QColor(QStringLiteral("#69efc5")),QColor(QStringLiteral("#7fd8ff")),
            QColor(QStringLiteral("#ffad4a")),QColor(QStringLiteral("#cf8cff")),
            QColor(QStringLiteral("#f2c76e"))};
        constexpr qreal summaryGap=5.0;
        const qreal summaryWidth=(width()-16.0-summaryGap*4.0)/5.0;
        for(int i=0;i<5;++i){
            const QRectF tile(8.0+i*(summaryWidth+summaryGap),RiecoinCardLayout::SummaryTop,
                              summaryWidth,RiecoinCardLayout::SummaryHeight);
            painter.setPen(QPen(HorizonDeviceVisuals::alpha(summaryColors[i],155),1));
            painter.setBrush(QColor(2,18,25,235));
            painter.drawRoundedRect(tile,7,7);
            painter.setPen(HorizonDeviceVisuals::alpha(summaryColors[i],205));
            painter.setFont(HorizonDeviceVisuals::font(6,QFont::DemiBold,true,true));
            painter.drawText(tile.adjusted(7,3,-7,-18),Qt::AlignRight|Qt::AlignVCenter,
                             summaryLabels[i]);
            painter.setPen(QColor(QStringLiteral("#e8fffb")));
            painter.setFont(HorizonDeviceVisuals::font(9,QFont::DemiBold,true,true));
            painter.drawText(tile.adjusted(7,15,-7,-3),Qt::AlignRight|Qt::AlignVCenter,
                QFontMetrics(painter.font()).elidedText(summaryValues[i],Qt::ElideLeft,
                    qFloor(tile.width()-14)));
        }

        const auto cards=deviceCards();
        painter.save();painter.setClipRect(QRectF(4,RiecoinCardLayout::CardTop-4,width()-8,
                                                  stripHeight()+8));
        const auto drawNativeCard=[&](const QRectF& card,const FrontierResourceDevice& device){
            const QString uuid=device.deviceId;
            QString title=device.name;title.remove(QStringLiteral("NVIDIA GeForce "));
            const bool cpu=device.kind.compare(QStringLiteral("CPU"),Qt::CaseInsensitive)==0;
            const bool bound=true;
            const QColor accent=HorizonDeviceVisuals::identityColor(m_deviceColors,uuid,device.kind);
            const QString key = uuid.toUpper();
            const bool external=m_externalObservations.contains(key)&&!m_runningDevices.contains(key);
            const auto observed=m_externalObservations.value(key);
            const bool running = cardMiningActive(key);
            const QHash<QString, QString> metrics = running ? displayedDeviceMetrics(key) : QHash<QString,QString>{};
            const QHash<QString, QString> hardware = running ? m_deviceHardware.value(key) : QHash<QString,QString>{};
            const qint64 age=external?observed.sampleAgeMs:m_deviceEngineMs.contains(key)
                ? QDateTime::currentMSecsSinceEpoch()-m_deviceEngineMs.value(key):-1;
            const bool live=external?observed.identityValid&&observed.telemetryFresh:running && age>=0 && age<=2500;
            // A final, pool-verified wall-clock measurement is not live mining.
            const bool finalNetwork = !running &&
                metrics.value(QStringLiteral("canary_network_verified")) == QLatin1String("1");
            HorizonDeviceVisuals::frame(painter,card,accent,running);
            painter.setPen(QPen(HorizonDeviceVisuals::alpha(accent,running?235:105),running?3.:1.,Qt::SolidLine,Qt::RoundCap));
            painter.drawLine(QPointF(card.left()+18,card.top()+1.5),QPointF(card.right()-18,card.top()+1.5));
            painter.setFont(HorizonDeviceVisuals::font(8,QFont::DemiBold,true,true));painter.setPen(accent);
            const bool testRun=external&&(observed.testActive || observed.runRole==QLatin1String("TEST"));
            const bool referenceRun=external&&observed.identityValid&&
                (observed.runRole==QLatin1String("CONSTANT") || observed.runId.startsWith(QStringLiteral("CONTINUOUS-"))||
                 observed.runId.startsWith(QStringLiteral("TEST-A19-CONTINUOUS-")));
            // CPU is not exempt from run-role visibility. A CONSTANT session
            // label is not a promotion receipt or proof of unchanged config.
            const bool showFlag=running;
            const QRectF titleRect(card.left()+28,card.top()+7,card.width()-(showFlag?240:160)-16,17);
            const bool compactCard=cardCompact(key);
            {const QPointF c=cardChevron(card).center();painter.save();painter.setPen(QPen(HorizonDeviceVisuals::alpha(accent,200),1.5));
             painter.drawPolyline(compactCard?QPolygonF{c+QPointF(-4,-2),c+QPointF(0,2),c+QPointF(4,-2)}:QPolygonF{c+QPointF(-4,2),c+QPointF(0,-2),c+QPointF(4,2)});painter.restore();}
            const QString version=external&&observed.identityValid?observed.runtimeLabel:QString{};
            const QString versionedTitle=version.isEmpty()?title:title+QStringLiteral(" · ")+version;
            painter.drawText(titleRect,Qt::AlignLeft|Qt::AlignVCenter,
                QFontMetrics(painter.font()).elidedText(versionedTitle,Qt::ElideRight,qFloor(titleRect.width())));
            if(showFlag){
                const QColor color=testRun?QColor("#ffad4a"):referenceRun?QColor("#7fd8ff"):QColor("#ffad4a");
                const QPointF pole(card.right()-220,card.top()+7);
                painter.setPen(QPen(color,1.5));painter.drawLine(pole,pole+QPointF(0,17));
                painter.setBrush(color);painter.drawPolygon(QPolygonF{pole,pole+QPointF(15,0),pole+QPointF(11,5),pole+QPointF(15,10),pole+QPointF(0,10)});
                painter.setFont(HorizonDeviceVisuals::font(7,QFont::DemiBold,true,true));
                painter.drawText(QRectF(pole.x()+20,pole.y()-1,68,15),Qt::AlignLeft|Qt::AlignVCenter,
                    referenceRun&&!testRun?QStringLiteral("CONSTANT"):testRun?QStringLiteral("TEST"):QStringLiteral("N/D"));
            }
            const QRectF statePill(card.right()-140,card.top()+7,128,17);
            const QColor controlColor=running?accent:QColor(QStringLiteral("#739da8"));
            painter.setBrush(HorizonDeviceVisuals::alpha(controlColor,42));
            painter.setPen(QPen(HorizonDeviceVisuals::alpha(controlColor,190),1));
            painter.drawRoundedRect(statePill,8,8);
            painter.setFont(HorizonDeviceVisuals::font(7,QFont::DemiBold,true,true));painter.setPen(controlColor);
            painter.drawText(statePill,Qt::AlignCenter,m_controlStates.contains(key)?m_controlStates.value(key):testRun?QStringLiteral("TEST · %1").arg(observed.testLabel):external?(observed.identityValid?
                (live?QStringLiteral("ON · STOP"):QStringLiteral("ON · WAIT / STOP")):QStringLiteral("OFF · START")):
                cpu?(running?QStringLiteral("ON · STOP"):
                    m_cpuEngineAvailability.value(key)==QStringLiteral("READY")?QStringLiteral("OFF · START"):
                    (m_cpuEngineAvailability.value(key)==QStringLiteral("CHECKING")?QStringLiteral("CHECKING"):QStringLiteral("OFF · CONFIG"))):
                running?(live?QStringLiteral("ON"):QStringLiteral("STALE / WAIT")):
                (finalNetwork?QStringLiteral("FINAL / OFF"):QStringLiteral("OFF")));
            if(compactCard){
                const QString rate=metrics.value(QStringLiteral("live_c_s_average_5s"),metrics.value(QStringLiteral("live_c_s_instantaneous"),metrics.value(QStringLiteral("e2e_c_s"))));
                const QString line=!running?(cpu?QStringLiteral("Bronze %1 · no CPU miner running").arg(m_cpuEngineAvailability.value(key,QStringLiteral("CHECKING"))):QStringLiteral("no miner running")):
                    cpu?QStringLiteral("c/s %1 · PRP/s %2 · r %3 · A/R %4/%5 · %6 bits")
                        .arg(live?RiecoinCardLayout::compact(rate):QStringLiteral("—"),RiecoinCardLayout::compact(metrics.value(QStringLiteral("live_prp_average_5s"),metrics.value(QStringLiteral("q0_prp_per_s")))),
                             live?localizedReal(metrics.value(QStringLiteral("r")),2):QStringLiteral("—"),metrics.value("accepted","—"),metrics.value("rejected","—"),metrics.value(QStringLiteral("target_bits"),QStringLiteral("—"))):
                    QStringLiteral("c/s %1 · r %2 · b/d %3 · %4 °C · %5 W · A/R %6/%7 · %8 bits")
                        .arg(live?RiecoinCardLayout::compact(rate):QStringLiteral("—"),live?localizedReal(metrics.value(QStringLiteral("r")),2):QStringLiteral("—"),
                             localizedReal(metrics.value(QStringLiteral("run_modeled_blocks_per_day")),4),hardware.value(QStringLiteral("temperature"),QStringLiteral("—")),
                             hardware.value(QStringLiteral("power"),QStringLiteral("—")),metrics.value("accepted","—"),metrics.value("rejected","—"))
                        .arg(metrics.value(QStringLiteral("target_bits"),QStringLiteral("—")));
                painter.setFont(RiecoinCardLayout::font(11));painter.setPen(QColor(QStringLiteral("#adced4")));
                const QRectF lineRect(card.left()+12,card.top()+27,card.width()-24,15);
                painter.drawText(lineRect,Qt::AlignLeft|Qt::AlignVCenter,QFontMetrics(painter.font()).elidedText(line,Qt::ElideRight,qFloor(lineRect.width())));
                bool rateOk=false;const double rateValue=QLocale::c().toDouble(rate,&rateOk);
                const QRectF track(card.left()+12,card.top()+48,card.width()-24,4);
                painter.setPen(Qt::NoPen);painter.setBrush(QColor(98,207,255,30));painter.drawRoundedRect(track,2,2);
                if(live&&rateOk){painter.setBrush(accent);painter.drawRoundedRect(QRectF(track.left(),track.top(),track.width()*RiecoinCardLayout::rateFraction(rateValue),track.height()),2,2);}
                return;
            }
            painter.setFont(HorizonDeviceVisuals::font(7,QFont::DemiBold,true,true));
            const bool solo=RiecoinSoloUi::isSolo(metrics);
            const double nativeCpuEntered=QLocale::c().toDouble(metrics.value(QStringLiteral("q0_entered")));
            const bool nativeCpuFrontier=metrics.value(QStringLiteral("candidate_rate_clock"))==QLatin1String("worker_completed_frontier") &&
                std::isfinite(nativeCpuEntered) && nativeCpuEntered>0.;
            const QString cpuPhase=!running?m_cpuEngineAvailability.value(key,QStringLiteral("CHECKING")):
                !metrics.contains(QStringLiteral("e2e_c_s"))&&!nativeCpuFrontier?QStringLiteral("STARTING · FIRST BATCH PENDING"):
                solo?(metrics.value("accepted_blocks").toULongLong()==0?QStringLiteral("MINING · NO ACCEPTED BLOCK YET"):QStringLiteral("MINING · SOLO")):
                metrics.value(QStringLiteral("accepted")).toULongLong()==0?QStringLiteral("MINING · NO ACCEPTED SHARE YET"):QStringLiteral("MINING");
            const QString identity=cpu&&external?QStringLiteral("SHA %1 · P %2 · %3s*")
                    .arg(observed.backendSha256.isEmpty()?QStringLiteral("N/D"):observed.backendSha256.left(8),
                         observed.placementId.isEmpty()?QStringLiteral("N/D"):observed.placementId.left(8),
                         observed.placementObservedSinceUtcMs>0?QString::number(std::max<qint64>(0,QDateTime::currentMSecsSinceEpoch()-observed.placementObservedSinceUtcMs)/1000):QStringLiteral("N/D")):
                cpu?QStringLiteral("%1 · %2").arg(solo?QStringLiteral("BRONZE SOLO"):QStringLiteral("BRONZE POOL"),cpuPhase):
                QStringLiteral("%1 · %2 · SHA %3 · %4 ms")
                    .arg(metrics.value(QStringLiteral("variant"),QStringLiteral("NO RUN")),
                         metrics.value(QStringLiteral("work_id"),QStringLiteral("—")).right(22),
                         metrics.value(QStringLiteral("runtime_sha256"),QStringLiteral("—")).left(8),
                         age>=0?QString::number(age):QStringLiteral("—"));
            const qreal identityWidth=card.width()-(cpu?230:24);
            painter.drawText(QRectF(card.left()+12,card.top()+26,identityWidth,13),
                Qt::AlignLeft|Qt::AlignVCenter,QFontMetrics(painter.font()).elidedText(identity,Qt::ElideRight,qFloor(identityWidth)));
            if(cpu){
                const int capacity=std::max(1,metrics.value("cpu_threads_capacity",QString::number(QThread::idealThreadCount())).toInt());
                const int actual=std::max(1,metrics.value("cpu_threads_requested",metrics.value("cpu_threads","1")).toInt());
                const bool applied=metrics.value("cpu_threads_applied")=="true";
                if(m_threadDragKey!=key&&applied&&m_requestedCpuThreads.value(key)==actual)m_requestedCpuThreads.remove(key);
                const int wanted=m_requestedCpuThreads.value(key,actual);
                const bool controllable=live&&!metrics.value("cpu_thread_control").isEmpty()&&metrics.value("cpu_threads_capacity").toInt()>0;
                const QColor color=controllable?accent:QColor("#739da8");const auto slider=cpuThreadSlider(card);
                painter.setPen(QPen(HorizonDeviceVisuals::alpha(color,100),3));painter.drawLine(slider.topLeft(),slider.topRight());
                const qreal position=capacity>1?qreal(wanted-1)/(capacity-1):0.;
                painter.setPen(QPen(color,3));painter.drawLine(slider.topLeft(),QPointF(slider.left()+position*slider.width(),slider.top()));
                painter.setBrush(color);painter.drawEllipse(QPointF(slider.left()+position*slider.width(),slider.top()),4,4);
                painter.setPen(color);painter.drawText(QRectF(card.right()-219,card.top()+26,80,13),Qt::AlignRight|Qt::AlignVCenter,
                    QStringLiteral("%1/%2 TH%3").arg(wanted).arg(capacity).arg(controllable&&(!applied||wanted!=actual)?QStringLiteral(" …"):QString{}));
            }
            bool temperatureOk=false;
            const double temperature=hardware.value(QStringLiteral("temperature")).toDouble(&temperatureOk);
            const std::array<QColor,7> colors{accent,HorizonDeviceVisuals::vramColor(),
                HorizonDeviceVisuals::powerColor(),HorizonDeviceVisuals::temperatureColor(
                    temperatureOk?temperature:std::numeric_limits<double>::quiet_NaN()),
                HorizonDeviceVisuals::rateColor(),HorizonDeviceVisuals::prpColor(),
                HorizonDeviceVisuals::yieldColor()};
            const std::array<QString,7> labels{cpu?QStringLiteral("HOST LOAD"):QStringLiteral("GPU BUSY"),
                cpu?QStringLiteral("RAM"):QStringLiteral("VRAM"),QStringLiteral("W"),QStringLiteral("°C"),
                QStringLiteral("c/s"),QStringLiteral("r"),QStringLiteral("b/d")};

            const QString rValue = localizedReal(metrics.value(QStringLiteral("r")), 2);
            const QString liveRate=metrics.value(QStringLiteral("live_c_s_average_5s"),metrics.value(QStringLiteral("live_c_s_instantaneous"),metrics.value(QStringLiteral("e2e_c_s"))));
            const QString modeledBlocks=localizedReal(
                metrics.value(QStringLiteral("run_modeled_blocks_per_day")),4);
            const double memoryTotal=hardware.value(QStringLiteral("memory_total_mib")).toDouble();
            QString memoryUsedText=hardware.value(QStringLiteral("vram"));
            memoryUsedText.remove(QStringLiteral(" MiB"));
            bool memoryUsedOk=false;
            const double memoryUsed=QLocale::c().toDouble(memoryUsedText,&memoryUsedOk);
            const QString memoryDisplay=memoryTotal>0 && memoryUsedOk
                ?horizonEnglishLocale().toString(100.*memoryUsed/memoryTotal,'f',1)+QLatin1Char('%')
                :QStringLiteral("—");
            const std::array<QString, 7> values = bound && running
                ? std::array<QString, 7>{
                      hardware.value(QStringLiteral("gpu"), QStringLiteral("—")) +
                          (hardware.contains(QStringLiteral("gpu")) ? QStringLiteral("%") : QString{}),
                      memoryDisplay,
                      hardware.value(QStringLiteral("power"), QStringLiteral("—")),
                      hardware.value(QStringLiteral("temperature"), QStringLiteral("—")),
                      live?localizedReal(liveRate, 1)
                          :(finalNetwork?localizedReal(metrics.value(QStringLiteral("last_network_e2e_c_s")),1):QStringLiteral("—")),
                      (live || finalNetwork)?rValue:QStringLiteral("—"),
                      modeledBlocks}
                : std::array<QString, 7>{QStringLiteral("—"), QStringLiteral("—"),
                                         QStringLiteral("—"), QStringLiteral("—"),
                                         QStringLiteral("—"), QStringLiteral("—"),
                                         QStringLiteral("—")};
            for(int index=0;index<(cpu?5:6);++index){
                const auto geometry=RiecoinCardLayout::gauge(card,index,cpu?5:6);
                const QString gaugeValue=cpu&&index==2?(running?localizedReal(liveRate,1):QStringLiteral("—")):
                    cpu&&index==3?(running?localizedReal(metrics.value(QStringLiteral("live_prp_average_5s"),metrics.value(QStringLiteral("q0_prp_per_s"))),1):QStringLiteral("—")):
                    cpu&&index==4?(live?rValue:QStringLiteral("—")):values[index];
                const QString displayed=(index==5||(cpu&&index==4))?gaugeValue:RiecoinCardLayout::compact(gaugeValue);
                QString numeric=gaugeValue;numeric.remove('%');numeric.remove(QStringLiteral(" MiB"));
                bool ok=false;const double value=horizonEnglishLocale().toDouble(numeric,&ok);
                const QString scaleKey=key+QString::number(index);
                if(ok&&std::isfinite(value))m_meterPeaks[scaleKey]=std::max(m_meterPeaks.value(scaleKey),value);
                const double scale=(index==0||index==1)?100.:cpu?m_meterPeaks.value(scaleKey)*1.15:
                    index==2?hardware.value(QStringLiteral("power_limit")).toDouble():index==3?100.:m_meterPeaks.value(scaleKey)*1.15;
                const double fraction=(cpu?index==2:index==4) && ok
                    ?RiecoinCardLayout::rateFraction(value)
                    :(ok&&scale>0?value/scale:0.);
                HorizonDeviceVisuals::gauge(painter,geometry.ring.center(),geometry.ring.width()/2.,
                    fraction,cpu&&index==4?colors[5]:cpu&&index>=2?colors[index+2]:colors[index],displayed,
                    cpu&&index==2?QStringLiteral("c/s"):cpu&&index==3?QStringLiteral("PRP/s"):cpu&&index==4?QStringLiteral("r"):(index==4&&finalNetwork)?QStringLiteral("c/s FINAL"):labels[index],
                    geometry.label.width(),-3.,8,true);
            }
            painter.setFont(RiecoinCardLayout::font(compactCards()?11:13));
            painter.setPen(QColor(QStringLiteral("#adced4")));
            const QString miningPower = (live || finalNetwork) && metrics.contains(QStringLiteral("run_estimated_mining_power"))
                ? localizedReal(metrics.value(QStringLiteral("run_estimated_mining_power")),3)
                : QStringLiteral("N/D");
            const QString component = QStringLiteral("MP EST %1 · %2 bits · %3 %4 c/s · PRP %5 /s")
                .arg(miningPower)
                .arg(metrics.value(QStringLiteral("target_bits"),QStringLiteral("—")),
                     (external||cpu||metrics.value(QStringLiteral("prp_rate_scope"))==QStringLiteral("physical_all_members_completed_frontier_delta"))?QStringLiteral("pipeline Δ"):QStringLiteral("Q0"),
                     RiecoinCardLayout::compact(external?liveRate:cpu?metrics.value(QStringLiteral("e2e_c_s")):metrics.value(QStringLiteral("component_q0_candidates_s"))),
                     RiecoinCardLayout::compact(metrics.value(QStringLiteral("live_prp_average_5s"),metrics.value(QStringLiteral("q0_prp_per_s")))));
            const std::array<QString,2> lines=cpu&&!running
                ?std::array<QString,2>{QStringLiteral("Bronze %1 · no CPU miner running").arg(
                    m_cpuEngineAvailability.value(key,QStringLiteral("CHECKING"))),
                    QStringLiteral("MP EST N/D · Throttle %1").arg(hardware.value(QStringLiteral("throttle"),QStringLiteral("UNKNOWN")))}
                :std::array<QString,2>{solo?RiecoinSoloUi::outcomes(metrics):QStringLiteral("A %1 · R %2 · S %3 · E %4 · Throttle %5")
                    .arg(metrics.value("accepted","—"),metrics.value("rejected","—"),
                         metrics.value("stale","—"),metrics.value("errors","—"),hardware.value("throttle","UNKNOWN")),
                    component};
            for(size_t line=0;line<lines.size();++line)
                painter.drawText(QRectF(card.left()+12,card.top()+detailTop(card)+
                    line*(compactCards()?13.:RiecoinCardLayout::DetailLineHeight),card.width()-24,compactCards()?13.:19.),
                    Qt::AlignLeft|Qt::AlignVCenter,
                    QFontMetrics(painter.font()).elidedText(lines[line],Qt::ElideRight,qFloor(card.width()-24)));
            if(card.height()>RiecoinCardLayout::Height+50) {
                const auto ratios=riecoinMeasuredRatios(running?metrics:QHash<QString,QString>{});
                const int ratioColumns=ratioRows(card)==2?4:7;
                const qreal col=(card.width()-20)/ratioColumns;
                painter.setFont(RiecoinCardLayout::font(compactCards()?11:12,true));
                for(int r=0;r<7;++r){
                    const QRectF field(card.left()+10+(r%ratioColumns)*col,card.top()+ratioTop(card)+(r/ratioColumns)*20,col,compactCards()?14.:20.);
                    painter.setPen(QColor("#c5dce3"));
                    painter.drawText(field,Qt::AlignCenter,QStringLiteral("r%1 %2").arg(r).arg(ratios[r]));
                }
                HorizonMeasuredYieldPanel::draw(painter,
                    QRectF(card.left()+8,card.top()+yieldTop(card),card.width()-16,card.height()-yieldTop(card)-8),accent,
                    running?proofSnapshot(key):RiecoinMeasuredYield::Snapshot{},
                    {"Q5","Q6","Q7","Q8+","Q9"},"Q5/6/7: GMP32 · Q8+/9: GMP64 extensions, same Q7 share",
                    running?QString{}:QStringLiteral("OFF · N/D: no event polling / no inferred zeros"),
                    m_yieldPanelStage.value(device.deviceId.toUpper(),1),true);
            }
        };
        for(qsizetype i=0;i<cards.size();++i)drawNativeCard(cards[i],m_devices[i]);
        painter.restore();
        if(cards.isEmpty()){
            painter.setFont(HorizonDeviceVisuals::font(9,QFont::DemiBold,true,true));painter.setPen(QColor("#ffad4a"));
            painter.drawText(QRectF(8,RiecoinCardLayout::CardTop,width()-16,RiecoinCardLayout::Height),
                             Qt::AlignCenter,QStringLiteral("WAITING FOR RIECOIN HARDWARE INVENTORY"));
        }
        if(m_cardScrollMaximum>0){
            const QRectF track(88,RiecoinCardLayout::CardTop+stripHeight()+5,
                               width()-176,3);
            painter.setPen(Qt::NoPen);painter.setBrush(QColor(39,78,86,180));painter.drawRoundedRect(track,2,2);
            const qreal thumbWidth=std::max<qreal>(80.,track.width()*(width()-16)/(width()-16+m_cardScrollMaximum));
            painter.setBrush(HorizonDeviceVisuals::alpha(QColor("#69efc5"),210));
            painter.drawRoundedRect(QRectF(track.left()+(track.width()-thumbWidth)*m_cardScroll/m_cardScrollMaximum,track.top()-1,thumbWidth,5),3,3);
        }

        if(cardHeight()==RiecoinCardLayout::Height) {
        const QRectF rail=HorizonGraphControls::miningRail(width(),RiecoinCardLayout::CardTop+cardHeight()+15,graphPanel());
        const QColor railA(QStringLiteral("#69efc5")),railB(QStringLiteral("#7fd8ff"));
        painter.setPen(QPen(QColor(QStringLiteral("#18434d")),1));
        painter.setBrush(QColor(2,17,23,235));
        painter.drawRoundedRect(rail,12,12);
        const qreal railTopY=HorizonGraphControls::railLineY(rail,0),railBottomY=HorizonGraphControls::railLineY(rail,1);
        painter.setPen(QPen(HorizonDeviceVisuals::alpha(railA,180),2));
        painter.drawLine(QPointF(rail.left()+38,railTopY),QPointF(rail.right()-38,railTopY));
        painter.setPen(QPen(HorizonDeviceVisuals::alpha(railB,150),2));
        painter.drawLine(QPointF(rail.left()+38,railBottomY),QPointF(rail.right()-38,railBottomY));
        const QPointF sourceNode(rail.left()+18,rail.center().y());
        const QPointF resultNode(rail.right()-18,rail.center().y());
        painter.setBrush(QColor(QStringLiteral("#07333a")));
        painter.setPen(QPen(railA,1.8));painter.drawEllipse(sourceNode,20,20);
        const QPixmap riecoinLogo(QStringLiteral(":/frontier/riecoin-logo.png"));
        if(!riecoinLogo.isNull())
            painter.drawPixmap(QRectF(sourceNode.x()-16,sourceNode.y()-16,32,32),
                               riecoinLogo,riecoinLogo.rect());
        painter.setBrush(QColor(QStringLiteral("#07333a")));
        painter.setPen(QPen(railA,1.8));painter.drawEllipse(resultNode,18,18);
        painter.setFont(HorizonDeviceVisuals::font(11,QFont::DemiBold,true,true));
        painter.setPen(QColor(QStringLiteral("#d9fff8")));
        painter.drawText(QRectF(resultNode.x()-14,resultNode.y()-12,28,24),
                         Qt::AlignCenter,QStringLiteral("Σ"));
        painter.setFont(HorizonDeviceVisuals::font(7,QFont::DemiBold,true,true));
        painter.setPen(railA);
        painter.drawText(QRectF(rail.left()+45,rail.top()+2,rail.width()-90,13),Qt::AlignCenter,
                         QStringLiteral("RIECOIN CONSTELLATION PIPELINE"));
        const QRectF candidatePill(rail.left()+104,railTopY-9,rail.width()-208,18);
        const QRectF exactPill(rail.left()+104,railBottomY-9,rail.width()-208,18);
        painter.setPen(QPen(QColor(QStringLiteral("#17444d")),1));
        painter.setBrush(QColor(2,17,23,245));
        painter.drawRoundedRect(candidatePill,7,7);
        painter.drawRoundedRect(exactPill,7,7);
        painter.setPen(QColor(QStringLiteral("#9fded7")));
        painter.drawText(candidatePill.adjusted(7,0,-7,0),Qt::AlignCenter,
            QFontMetrics(painter.font()).elidedText(
                externalEngines?QStringLiteral("EXTERNAL RIECOIN · READ ONLY · PRE-SUBMIT INTERVAL TELEMETRY"):
                    QStringLiteral("SIEVE + Q0…Q6 · %1").arg(m_state),Qt::ElideRight,
                qFloor(candidatePill.width()-14)));
        painter.setPen(QColor(QStringLiteral("#8fc7e1")));
        painter.drawText(exactPill.adjusted(7,0,-7,0),Qt::AlignCenter,
            QStringLiteral("EXACT GMP32 + STRATUM · SUB %1 · A/R/S %2/%3/%4 · INV %5 · ? %6")
                .arg(submittedTotal).arg(acceptedTotal).arg(rejectedTotal).arg(staleTotal)
                .arg(invalidatedTotal).arg(unknownTotal));
        }

        const QRectF graph=graphPanel();
        // Animation and graphs share one frame (Alex, 19 Dec): the band is inset in its top part.
        painter.setPen(QPen(QColor(QStringLiteral("#18434d")), 1));
        painter.setBrush(QColor(1, 13, 19, 220));
        painter.drawRoundedRect(m_anim?graph.united(animBandRect()):graph, 14, 14);
        if(m_anim)painter.drawLine(QPointF(graph.left()+10,graph.top()+.5),QPointF(graph.right()-10,graph.top()+.5));
        m_difficultyMode->position(graph, 440);
        if (m_difficultyMode->active()) return;
        painter.setPen(QColor(QStringLiteral("#78b9c6")));
        painter.setFont(QFont(QStringLiteral("Consolas"), 8, QFont::Bold));
        painter.drawText(QRectF(graph.left()+16,graph.top()+7,graph.width()-252,18),
                         Qt::AlignTop | Qt::AlignLeft,
                         m_yieldVisible?QStringLiteral("MEASURED YIELD · EXACT CLASS COUNTS"):
                         m_survivalVisible?QStringLiteral("CONSTELLATION SURVIVAL · MIN-5/7 PROCESSING")
                                          :QStringLiteral("CONSTELLATION MAP · VERIFIED RESULTS"));
        if(m_survivalVisible)painter.drawText(QRectF(graph.left()+14,graph.top()+53,graph.width()/2.-28,16), Qt::AlignTop | Qt::AlignLeft,
            QStringLiteral("MIN5 EXACT %1 · Q7(7/7) EXACT %2 · SUB %3 · A/R/S %4/%5/%6 · INVALIDATED %7 · UNKNOWN %8")
                .arg(externalExactUnknown?QStringLiteral("—"):QString::number(exactTotal)).arg(strictKnown?QString::number(strictTotal):QStringLiteral("—"))
                .arg(submittedTotal).arg(acceptedTotal).arg(rejectedTotal).arg(staleTotal).arg(invalidatedTotal).arg(unknownTotal));
        if(!m_survivalVisible)return;
        const bool compactGraph=sideBySideGraphs(graph);
        const QRectF plot = compactGraph ? QRectF(graph.left()+58,graph.top()+82,graph.width()/2.-84,graph.height()-124)
                                         : graph.adjusted(76,76,-24,-122);
        painter.setPen(QPen(QColor(QStringLiteral("#10333d")), 1));
        for (int i = 0; i <= 7; ++i) {
            const double x = plot.left() + plot.width() * i / 7.0;
            painter.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
            painter.setPen(QColor(QStringLiteral("#4f8792")));
            painter.drawText(QRectF(x - 18, plot.bottom() + 5, 36, 16), Qt::AlignCenter,
                             QStringLiteral("V%1").arg(i));
            if(i>=m_tupleCounts.size())painter.drawText(QRectF(x-18,plot.bottom()-20,36,16),
                Qt::AlignCenter,QStringLiteral("N/D"));
            painter.setPen(QPen(QColor(QStringLiteral("#10333d")), 1));
        }
        painter.setPen(QColor(QStringLiteral("#5d9eaa")));
        painter.drawText(QRectF(plot.left(), compactGraph?graph.bottom()-17:plot.bottom()+22, plot.width(), 16),
                         Qt::AlignCenter,
                         compactGraph?QStringLiteral("OBSERVED PROCESSING · V7 ≠ VALIDATED Q7"):
                         QStringLiteral("OBSERVED PROCESSING COUNTS · MIN5 MAY HAVE HOLES · GMP / ACK COUNTS BELOW"));
        painter.save();
        painter.translate(graph.left() + 14, plot.center().y());
        painter.rotate(-90.0);
        // The plot is short when the animation band takes height: use the longest wording that fits, never a clipped one.
        QString yLabel = QStringLiteral("OBSERVED PROCESSING (LOG)");
        for (const auto& shorter : {QStringLiteral("PROCESSING (LOG)"), QStringLiteral("LOG")})
            if (painter.fontMetrics().horizontalAdvance(yLabel) > plot.height()) yLabel = shorter;
        painter.drawText(QRectF(-plot.height() / 2.0, -8, plot.height(), 16), Qt::AlignCenter, yLabel);
        painter.restore();
        const auto compactAxisValue = [](double value) {
            struct Scale { double divisor; const char* suffix; };
            static constexpr std::array<Scale, 4> scales{{
                {1.0e12, "T"}, {1.0e9, "G"}, {1.0e6, "M"}, {1.0e3, "k"}}};
            for (const Scale& scale : scales) {
                if (value >= scale.divisor) {
                    const double scaled = value / scale.divisor;
                    const int decimals = scaled < 10.0 ? 1 : 0;
                    return horizonEnglishLocale().toString(scaled, 'f', decimals) +
                           QString::fromLatin1(scale.suffix);
                }
            }
            return horizonEnglishLocale().toString(
                static_cast<qlonglong>(std::llround(value)));
        };
        double maximumLog = 1.0;
        for (double value : m_tupleCounts)
            maximumLog = std::max(maximumLog, std::log10(value + 1.0));
        for (int tick = 0; tick <= 4; ++tick) {
            if(plot.height()<120 && (tick&1))continue;
            const double fraction = tick / 4.0;
            const double y = plot.bottom() - fraction * plot.height();
            const double count = std::pow(10.0, fraction * maximumLog) - 1.0;
            painter.setPen(QPen(QColor(QStringLiteral("#10333d")), 1));
            painter.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
            painter.setPen(QColor(QStringLiteral("#4f8792")));
            painter.drawText(QRectF(graph.left() + 8, y - 8, compactGraph?44.:62., 16),
                             Qt::AlignRight | Qt::AlignVCenter,
                             compactAxisValue(count));
        }
        if (!m_tupleCounts.isEmpty()) {
            QPainterPath path;
            for (int i = 0; i < std::min<qsizetype>(8, m_tupleCounts.size()); ++i) {
                const double x = plot.left() + plot.width() * i / 7.0;
                const double ratio = std::log10(m_tupleCounts.at(i) + 1.0) / maximumLog;
                const double y = plot.bottom() - ratio * plot.height();
                i == 0 ? path.moveTo(x, y) : path.lineTo(x, y);
            }
            painter.setPen(QPen(QColor(QStringLiteral("#69efc5")), 2.2));
            painter.drawPath(path);
            for (int i = 0; i < std::min<qsizetype>(8, m_tupleCounts.size()); ++i) {
                const double x = plot.left() + plot.width() * i / 7.0;
                const double ratio = std::log10(m_tupleCounts.at(i) + 1.0) / maximumLog;
                const double y = plot.bottom() - ratio * plot.height();
                painter.setPen(QPen(QColor(QStringLiteral("#d8fff7")), 1));
                painter.setBrush(i >= 5 ? QColor(QStringLiteral("#ffad4a"))
                                         : QColor(QStringLiteral("#2cc6b3")));
                painter.drawEllipse(QPointF(x, y), 5.5, 5.5);
                if (i >= 5) {
                    const QString exactCount = horizonEnglishLocale().toString(
                        static_cast<qulonglong>(std::llround(m_tupleCounts.at(i))));
                    const QRectF countLabel = i == 7
                        ? QRectF(x - 76, y - 25, 68, 18)
                        : QRectF(x + 8, y - 25, 68, 18);
                    painter.setPen(QColor(QStringLiteral("#ffd99a")));
                    painter.setFont(QFont(QStringLiteral("Consolas"), 8, QFont::Bold));
                    painter.drawText(countLabel,
                                     i == 7 ? Qt::AlignRight | Qt::AlignVCenter
                                            : Qt::AlignLeft | Qt::AlignVCenter,
                                     exactCount);
                }
            }
        } else {
            painter.setPen(QColor(QStringLiteral("#436e77")));
            painter.drawText(plot, Qt::AlignCenter,
                             QStringLiteral("PROCESSING COUNTS UNAVAILABLE · VALIDATED RESULTS ARE SEPARATE"));
        }
        HorizonValidatedSurvival::draw(painter,validatedPanel(graph),validationLanes());
    }

private:
    QPointer<QWidget> m_headerClock;
    QVector<HorizonValidatedSurvival::Lane> validationLanes() {
        QVector<HorizonValidatedSurvival::Lane> lanes;
        for(const auto& device:m_devices){const QString key=device.deviceId.toUpper();const auto observation=m_externalObservations.value(key);
            if(observation.identityValid||m_runningDevices.contains(key))lanes.append({device.name,HorizonDeviceVisuals::identityColor(m_deviceColors,key,device.kind),proofSnapshot(key)});}
        return lanes;
    }
    void animFeed(const QString& key,const QVector<double>& counts){
        if(!m_anim)return;
        const auto n=m_animFeed.step(key,counts);
        int worker=0;for(qsizetype i=0;i<m_devices.size();++i)if(m_devices[i].deviceId.toUpper()==key){worker=int(i);break;}
        for(int level=4;level<=7;++level)for(int c=0;c<n[level-4];++c)m_anim->count(worker,level);
    }
    QVector<RiecoinAnim::Port> animPorts(){
        QVector<RiecoinAnim::Port> out;const auto cards=deviceCards();
        for(qsizetype i=0;i<cards.size()&&i<m_devices.size();++i){
            const QString key=m_devices[i].deviceId.toUpper();const bool active=cardMiningActive(key);
            const auto metrics=displayedDeviceMetrics(key);bool ok=false;
            const double cs=QLocale::c().toDouble(metrics.value(QStringLiteral("live_c_s_average_5s"),metrics.value(QStringLiteral("live_c_s_instantaneous"),metrics.value(QStringLiteral("e2e_c_s")))),&ok);
            out.append({QPointF(cards[i].center().x(),cards[i].bottom()),HorizonDeviceVisuals::identityColor(m_deviceColors,key,m_devices[i].kind),
                        active&&ok&&std::isfinite(cs)&&cs>0?cs:0.,active});
        }
        return out;
    }
    bool animLive() const {
        const qint64 now=QDateTime::currentMSecsSinceEpoch();
        for(auto it=m_externalObservations.cbegin();it!=m_externalObservations.cend();++it)
            if(!m_runningDevices.contains(it.key())&&it->identityValid&&it->telemetryFresh)return true;
        for(const auto& key:m_runningDevices)if(m_deviceEngineMs.contains(key)&&now-m_deviceEngineMs.value(key)<=2500)return true;
        return false;
    }
    double animBits() const {
        for(const auto& d:m_devices){bool ok=false;const double b=QLocale::c().toDouble(displayedDeviceMetrics(d.deviceId.toUpper()).value(QStringLiteral("target_bits")),&ok);if(ok&&b>0)return b;}
        return 0;
    }
    // Same geometry as the survival curve in paintEvent: a point lands on its own level.
    QPointF survivalAnchor(int k) const {
        if(!m_survivalVisible||m_yieldVisible||!m_difficultyMode||m_difficultyMode->active()||m_tupleCounts.isEmpty())return {};
        const QRectF graph=graphPanel();const bool compactGraph=sideBySideGraphs(graph);
        const QRectF plot=compactGraph?QRectF(graph.left()+58,graph.top()+82,graph.width()/2.-84,graph.height()-124):graph.adjusted(76,76,-24,-122);
        double maximumLog=1.0;for(double v:m_tupleCounts)maximumLog=std::max(maximumLog,std::log10(v+1.0));
        const int i=std::clamp(k,0,7);if(i>=m_tupleCounts.size())return {};
        return {plot.left()+plot.width()*i/7.0,plot.bottom()-std::log10(m_tupleCounts.at(i)+1.0)/maximumLog*plot.height()};
    }
    QRectF graphPanel() const {
        const qreal top=m_anim?animBandRect().bottom()+1.:animBandRect().top();
        const qreal w=std::min(std::max(qreal(1),width()-16.),qreal(1200));
        return QRectF((width()-w)/2.,top,w,std::max(qreal(1),height()-top-8.));
    }
    void positionGraphControls()
    {
        const QRectF graph=graphPanel();m_controlsGraph=graph;m_controlsBand=animBandRect();
        const bool map=!m_survivalVisible&&!m_yieldVisible;
        const std::array<QRectF,5> areas{HorizonGraphControls::current(graph),HorizonGraphControls::history(graph),
            QRectF(graph.left()+(map?140:16),graph.top()+28,88,19),
            QRectF(graph.left()+(map?232:108),graph.top()+28,110,19),
            QRectF(graph.left()+(map?346:222),graph.top()+28,78,19)};
        for(int i=0;i<5;++i)if(m_graphButtons[i]){m_graphButtons[i]->setGeometry(areas[i].toRect());m_graphButtons[i]->raise();}
        if(m_constellationContent)m_constellationContent->setGeometry(graph.adjusted(8,50,-8,-8).toRect());
        if(m_constellationHeader)m_constellationHeader->positionHeader(graph);
        m_yieldGraph->setGeometry(graph.adjusted(8,50,-8,-8).toRect());
        if(m_difficultyMode)m_difficultyMode->position(graph,440);
        if(m_anim)m_anim->relayout(animBandRect());
    }
    static QString physicalRatios(const QHash<QString, QString>& metrics)
    {
        const auto ratios=riecoinMeasuredRatios(metrics);QStringList text;
        for(int r=0;r<7;++r)text<<QStringLiteral("r%1=%2").arg(r).arg(ratios[r]);
        return text.join(QStringLiteral(" · "));
    }

    struct LedgerTotals {
        QVector<double> tuples; // Empty/prefix means unavailable, never synthesized V2..V7 zero.
        qulonglong exact{0}, submitted{0}, accepted{0}, rejected{0}, stale{0}, unknown{0};
        qulonglong strictExact{0}; bool strictKnown{false};
        qulonglong invalidatedExact{0}, invalidatedProbable{0};
        double wallSeconds{0.0};
    };
    struct WorkTotals {
        QVector<double> tuples;
        qulonglong exact{0};
        qulonglong strictExact{0};
        bool invalidated{false};
        QHash<QString,QString> requests;
    };
    using LiveRateAnchor = RiecoinLiveRate;

    static QJsonObject workJson(const WorkTotals& work)
    {
        QJsonArray counts;for(double count:work.tuples)counts.append(count);
        QJsonObject requests;for(auto it=work.requests.constBegin();it!=work.requests.constEnd();++it)requests.insert(it.key(),it.value());
        return {{QStringLiteral("tuples"),counts},{QStringLiteral("exact"),static_cast<double>(work.exact)},
            {QStringLiteral("processing_counts_known"),!work.tuples.isEmpty()},
            {QStringLiteral("strict_exact"),static_cast<double>(work.strictExact)},
            {QStringLiteral("invalidated"),work.invalidated},{QStringLiteral("requests"),requests}};
    }

    static WorkTotals decodeWork(const QJsonObject& object)
    {
        WorkTotals work;work.tuples=storedTupleCounts(object,QStringLiteral("tuples"));
        work.exact=static_cast<qulonglong>(object.value(QStringLiteral("exact")).toDouble());
        work.strictExact=static_cast<qulonglong>(object.value(QStringLiteral("strict_exact")).toDouble());
        work.invalidated=object.value(QStringLiteral("invalidated")).toBool();
        const auto requests=object.value(QStringLiteral("requests")).toObject();
        for(auto it=requests.constBegin();it!=requests.constEnd();++it)work.requests.insert(it.key(),it.value().toString());
        return work;
    }

    QString workCheckpointPath(const QString& key) const
    {
        return QDir(m_storageRoot).filePath(QStringLiteral("work-heads/%1.json").arg(sha256Hex(key.toUtf8())));
    }

    bool saveWorkCheckpoint(const QString& key,const WorkTotals& work)
    {
        const QString path=workCheckpointPath(key);QDir().mkpath(QFileInfo(path).absolutePath());
        QSaveFile file(path);const auto bytes=QJsonDocument(workJson(work)).toJson(QJsonDocument::Compact);
        return bytes.size()<=65536 && file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size() && file.commit();
    }

    static QJsonObject totalsJson(const LedgerTotals& value)
    {
        QJsonArray tuples;
        for (double count : value.tuples) tuples.append(count);
        return {{QStringLiteral("tuple_counts"), tuples},
                {QStringLiteral("processing_counts_known"),!value.tuples.isEmpty()},
                {QStringLiteral("exact"), static_cast<double>(value.exact)},
                {QStringLiteral("strict_exact"),static_cast<double>(value.strictExact)},
                {QStringLiteral("strict_known"),value.strictKnown},
                {QStringLiteral("submitted"), static_cast<double>(value.submitted)},
                {QStringLiteral("accepted"), static_cast<double>(value.accepted)},
                {QStringLiteral("rejected"), static_cast<double>(value.rejected)},
                {QStringLiteral("stale"), static_cast<double>(value.stale)},
                {QStringLiteral("outcomes_unknown"), static_cast<double>(value.unknown)},
                {QStringLiteral("invalidated_exact"), static_cast<double>(value.invalidatedExact)},
                {QStringLiteral("invalidated_probable"), static_cast<double>(value.invalidatedProbable)},
                {QStringLiteral("wall_seconds"), value.wallSeconds}};
    }

    void loadHistory()
    {
        QFile head(QDir(m_storageRoot).filePath(QStringLiteral("observatory-head.json")));
        if (!head.exists()) { migrateHistory(); return; }
        if (!head.open(QIODevice::ReadOnly) || head.size() > 65536) {
            m_historyError=QStringLiteral("HISTORY HEAD UNREADABLE"); return;
        }
        const QJsonObject root = QJsonDocument::fromJson(head.read(65536)).object();
        if (root.value(QStringLiteral("schema")).toString() !=
            QStringLiteral("riecoin-observatory-head-v1")) {
            m_historyError=QStringLiteral("HISTORY SCHEMA INVALID"); return;
        }
        const QJsonObject devices = root.value(QStringLiteral("devices")).toObject();
        for (auto it = devices.constBegin(); it != devices.constEnd(); ++it) {
            const QJsonObject object = it.value().toObject();
            LedgerTotals totals;
            totals.tuples=storedTupleCounts(object,QStringLiteral("tuple_counts"));
            totals.exact = static_cast<qulonglong>(object.value(QStringLiteral("exact")).toDouble());
            totals.strictExact=static_cast<qulonglong>(object.value(QStringLiteral("strict_exact")).toDouble());
            totals.strictKnown=object.value(QStringLiteral("strict_known")).toBool();
            totals.submitted = static_cast<qulonglong>(object.value(QStringLiteral("submitted")).toDouble());
            totals.accepted = static_cast<qulonglong>(object.value(QStringLiteral("accepted")).toDouble());
            totals.rejected = static_cast<qulonglong>(object.value(QStringLiteral("rejected")).toDouble());
            totals.stale = static_cast<qulonglong>(object.value(QStringLiteral("stale")).toDouble());
            totals.unknown = static_cast<qulonglong>(object.value(QStringLiteral("outcomes_unknown")).toDouble());
            totals.invalidatedExact = static_cast<qulonglong>(object.value(QStringLiteral("invalidated_exact")).toDouble());
            totals.invalidatedProbable = static_cast<qulonglong>(object.value(QStringLiteral("invalidated_probable")).toDouble());
            totals.wallSeconds = object.value(QStringLiteral("wall_seconds")).toDouble();
            m_historyTotals.insert(it.key().toUpper(), totals);
            QHash<QString,QString> metrics;
            applyViewTotals(it.key().toUpper(),metrics);
            m_deviceMetrics.insert(it.key().toUpper(),metrics);
        }
        // The append record is the write-ahead truth. Recover only records
        // beyond the atomic head's byte cursor, never reread the whole archive.
        QFile archive(QDir(m_storageRoot).filePath(QStringLiteral("observatory-events.jsonl")));
        if(archive.open(QIODevice::ReadOnly)) {
            const qint64 offset=static_cast<qint64>(root.value(QStringLiteral("event_offset")).toDouble());
            if(offset<0 || offset>archive.size()) {m_historyError=QStringLiteral("HISTORY CURSOR INVALID");return;}
            archive.seek(offset);
            while(!archive.atEnd()) {
                const QByteArray line=archive.readLine(65537);
                if(line.size()>65536 || !line.endsWith('\n')){m_historyError=QStringLiteral("HISTORY PARTIAL RECORD");break;}
                const auto event=QJsonDocument::fromJson(line).object();
                const QString uuid=event.value(QStringLiteral("gpu_uuid")).toString().toUpper();
                const auto snapshot=event.value(QStringLiteral("full_history")).toObject();
                if(uuid.isEmpty() || snapshot.isEmpty())continue;
                LedgerTotals& totals=m_historyTotals[uuid];
                totals.tuples=storedTupleCounts(snapshot,QStringLiteral("tuple_counts"));
                totals.exact=static_cast<qulonglong>(snapshot.value(QStringLiteral("exact")).toDouble());
                totals.strictExact=static_cast<qulonglong>(snapshot.value(QStringLiteral("strict_exact")).toDouble());
                totals.strictKnown=snapshot.value(QStringLiteral("strict_known")).toBool();
                totals.submitted=static_cast<qulonglong>(snapshot.value(QStringLiteral("submitted")).toDouble());
                totals.accepted=static_cast<qulonglong>(snapshot.value(QStringLiteral("accepted")).toDouble());
                totals.rejected=static_cast<qulonglong>(snapshot.value(QStringLiteral("rejected")).toDouble());
                totals.stale=static_cast<qulonglong>(snapshot.value(QStringLiteral("stale")).toDouble());
                totals.unknown=static_cast<qulonglong>(snapshot.value(QStringLiteral("outcomes_unknown")).toDouble());
                totals.invalidatedExact=static_cast<qulonglong>(snapshot.value(QStringLiteral("invalidated_exact")).toDouble());
                totals.invalidatedProbable=static_cast<qulonglong>(snapshot.value(QStringLiteral("invalidated_probable")).toDouble());
                totals.wallSeconds=snapshot.value(QStringLiteral("wall_seconds")).toDouble();
                const QString workId=event.value(QStringLiteral("work_id")).toString();
                if(!workId.isEmpty() && event.value(QStringLiteral("work_state")).isObject()) {
                    const QString key=uuid+QLatin1Char('/')+workId;
                    const WorkTotals work=decodeWork(event.value(QStringLiteral("work_state")).toObject());
                    m_workTotals.insert(key,work);
                    if(!saveWorkCheckpoint(key,work))m_historyError=QStringLiteral("HISTORY WORK RECOVERY ERROR");
                }
                applyViewTotals(uuid,m_deviceMetrics[uuid]);
            }
        }
    }

    void migrateHistory()
    {
        // One-time bounded-record recovery. Source journals remain untouched;
        // cancelled runs are recovered from their exact-result journal too.
        m_recovering=true;
        for (int device=0;device<2;++device) {
            const QString uuid=QString::fromLatin1(device==0?RIECOIN_AUTHORIZED_GPU_UUID:RIECOIN_AUXILIARY_GPU_UUID).toUpper();
            const QString path=QDir(m_storageRoot).filePath(QStringLiteral("devices/%1/local-bridge-1154-r053-wizz")
                .arg(device==0?QStringLiteral("rtx3060"):QStringLiteral("rtx3090")));
            const QDir runs(QDir(path).filePath(QStringLiteral("runs")));
            for (const QFileInfo& run:runs.entryInfoList(QDir::Dirs|QDir::NoDotAndDotDot,QDir::Name)) {
                QHash<QString,QString> values;
                values.insert(QStringLiteral("work_id"),run.fileName());
                QFile summary(QDir(run.filePath()).filePath(QStringLiteral("q0-summary.json")));
                if(summary.exists() && summary.size()<=65536 && summary.open(QIODevice::ReadOnly)) {
                    const QJsonObject object=QJsonDocument::fromJson(summary.read(65536)).object();
                    const QJsonObject counts=object.value(QStringLiteral("counts")).toObject();
                    values.insert(QStringLiteral("tuple_counts"),jsonScalarText(counts.value(QStringLiteral("tuple_counts"))));
                    values.insert(QStringLiteral("proofs"),jsonScalarText(counts.value(QStringLiteral("proofs"))));
                    const double seconds=object.value(QStringLiteral("window")).toObject().value(QStringLiteral("stage_wall_s")).toDouble();
                    m_historyTotals[uuid].wallSeconds+=std::max(0.0,seconds);
                }
                QFile results(QDir(run.filePath()).filePath(QStringLiteral("results.jsonl")));
                qulonglong exact=0;
                if(results.exists() && results.open(QIODevice::ReadOnly)) {
                    while(!results.atEnd()) {
                        const QByteArray line=results.readLine(65537);
                        if(line.size()>65536) {m_historyError=QStringLiteral("OVERSIZED RESULT RECORD");break;}
                        const auto object=QJsonDocument::fromJson(line).object();
                        if(object.value(QStringLiteral("schema")).toString()==QStringLiteral("riecoin-exact-result-v1")) ++exact;
                    }
                }
                values.insert(QStringLiteral("proofs"),QString::number(std::max(exact,values.value(QStringLiteral("proofs")).toULongLong())));
                mergeDeviceMetrics(uuid,values);
            }
            QFile protocol(QDir(path).filePath(QStringLiteral("protocol-events.jsonl")));
            if(protocol.exists() && protocol.open(QIODevice::ReadOnly)) {
                while(!protocol.atEnd()) {
                    const QByteArray line=protocol.readLine(65537);
                    if(line.size()>65536) {m_historyError=QStringLiteral("OVERSIZED PROTOCOL RECORD");break;}
                    const auto values=parseBackendEvent(QString::fromUtf8(line));
                    if(!values.isEmpty()) mergeDeviceMetrics(uuid,values);
                }
            }
        }
        m_runTotals.clear();
        m_deviceFirstEventMs.clear();
        m_recovering=false;
        for(auto it=m_deviceMetrics.begin();it!=m_deviceMetrics.end();++it) applyViewTotals(it.key(),it.value());
        // Snapshot commits migration once; histories are not erased on clean jobs.
        persistSemanticEvent(QString::fromLatin1(RIECOIN_AUTHORIZED_GPU_UUID).toUpper(),
            {{QStringLiteral("phase"),QStringLiteral("history_migrated")}});
    }

    void persistSemanticEvent(const QString& uuid, const QHash<QString, QString>& values)
    {
        QJsonObject event{{QStringLiteral("schema"), QStringLiteral("riecoin-observatory-event-v1")},
                          {QStringLiteral("run_id"), m_runId},
                          {QStringLiteral("timestamp_utc"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                          {QStringLiteral("gpu_uuid"), uuid}};
        for (const QString& key : {QStringLiteral("phase"), QStringLiteral("work_id"),
                 QStringLiteral("template_id"), QStringLiteral("request_id"),
                 QStringLiteral("tuple_counts"), QStringLiteral("proofs"),
                 QStringLiteral("reason"), QStringLiteral("backend_pid"),
                 QStringLiteral("event_tick_ms")})
            if (values.contains(key)) event.insert(key, values.value(key));
        event.insert(QStringLiteral("current_run"), totalsJson(m_runTotals.value(uuid)));
        event.insert(QStringLiteral("full_history"), totalsJson(m_historyTotals.value(uuid)));
        const QString workId=values.value(QStringLiteral("work_id"));
        const QString workKey=uuid+QLatin1Char('/')+workId;
        if(!workId.isEmpty())event.insert(QStringLiteral("work_state"),workJson(m_workTotals.value(workKey)));
        if (!appendDurableLine(QDir(m_storageRoot).filePath(QStringLiteral("observatory-events.jsonl")),
                               QJsonDocument(event).toJson(QJsonDocument::Compact) + '\n')) {
            m_state = QStringLiteral("OBSERVATORY JOURNAL ERROR");
            m_stateColor = QColor(QStringLiteral("#ff6b6b"));
            return;
        }
        if(!workId.isEmpty() && !saveWorkCheckpoint(workKey,m_workTotals.value(workKey))) {
            m_historyError=QStringLiteral("HISTORY WORK CHECKPOINT ERROR");return;
        }
        QJsonObject devices;
        for (auto it = m_historyTotals.constBegin(); it != m_historyTotals.constEnd(); ++it)
            devices.insert(it.key(), totalsJson(it.value()));
        const QByteArray encoded = QJsonDocument(QJsonObject{
            {QStringLiteral("schema"), QStringLiteral("riecoin-observatory-head-v1")},
            {QStringLiteral("event_offset"),static_cast<double>(QFileInfo(QDir(m_storageRoot).filePath(
                QStringLiteral("observatory-events.jsonl"))).size())},
            {QStringLiteral("devices"), devices}}).toJson(QJsonDocument::Compact);
        QSaveFile head(QDir(m_storageRoot).filePath(QStringLiteral("observatory-head.json")));
        if (encoded.size() > 65536 || !head.open(QIODevice::WriteOnly) ||
            head.write(encoded) != encoded.size() || !head.commit())
            m_historyError=QStringLiteral("HISTORY SNAPSHOT WRITE ERROR");
    }

    static QString miningPowerTooltip(const QHash<QString, QString>& metrics)
    {
        return QStringLiteral("\n\nMINING POWER ESTIMATE — %1\n"
            "MP EST: %2 · modeled blocks/day: %3\n"
            "rieMiner normalization: 150 × bpd × (D/600)^(pattern length + 2.3) / 86400.\n"
            "bpd model: current-run wall-time Q0 c/s divided by r0^7; identical independent stages are an assumption, not measured conditional Q7 yield.\n"
            "D: %4 · difficulty source: %5\nPattern length: %6 · pattern source: %7\n"
            "Scope: %8 · source run: %9\n"
            "N/D is missing/unqualified data, never zero. target_bits is not network D; pool ACKs are not blocks.\n"
            "Compare CPU/GPU or runs only with matched D, pattern, bpd model and observation scope. This estimate is not measured Mining Power or a production-gain claim.\n"
            "Formula source: github.com/RiecoinTeam/rieMiner/blob/master/API.cpp")
            .arg(metrics.value(QStringLiteral("mining_power_status"),QStringLiteral("N/D: inputs unavailable")),
                 metrics.value(QStringLiteral("run_estimated_mining_power"),QStringLiteral("N/D")),
                 metrics.value(QStringLiteral("run_modeled_blocks_per_day"),QStringLiteral("N/D")),
                 metrics.value(QStringLiteral("mp_network_difficulty"),QStringLiteral("N/D")),
                 metrics.value(QStringLiteral("mp_network_difficulty_source"),QStringLiteral("N/D")),
                 metrics.value(QStringLiteral("mp_pattern_length"),QStringLiteral("N/D")),
                 metrics.value(QStringLiteral("mp_pattern_source"),QStringLiteral("N/D")),
                 metrics.value(QStringLiteral("mp_bpd_scope"),QStringLiteral("N/D")),
                 metrics.value(QStringLiteral("mp_source_run_id"),QStringLiteral("N/D")));
    }

    void applyViewTotals(const QString& uuid, QHash<QString, QString>& metrics) const
    {
        const LedgerTotals totals = m_historyMode ? m_historyTotals.value(uuid)
                                                  : m_runTotals.value(uuid);
        metrics.insert(QStringLiteral("tuple_counts"), encodeTupleCounts(totals.tuples));
        metrics.insert(QStringLiteral("exact_total"), QString::number(totals.exact));
        metrics.insert(QStringLiteral("strict_q7_exact_total"),QString::number(totals.strictExact));
        metrics.insert(QStringLiteral("strict_q7_known"),totals.strictKnown?QStringLiteral("1"):QStringLiteral("0"));
        metrics.insert(QStringLiteral("submitted"), QString::number(totals.submitted));
        metrics.insert(QStringLiteral("accepted"), QString::number(totals.accepted));
        metrics.insert(QStringLiteral("rejected"), QString::number(totals.rejected));
        metrics.insert(QStringLiteral("stale"), QString::number(totals.stale));
        metrics.insert(QStringLiteral("outcomes_unknown"), QString::number(totals.unknown));
        metrics.insert(QStringLiteral("invalidated_exact"), QString::number(totals.invalidatedExact));
        metrics.insert(QStringLiteral("invalidated_probable"), QString::number(totals.invalidatedProbable));
        const qulonglong terminal = totals.accepted + totals.rejected + totals.stale + totals.unknown;
        metrics.insert(QStringLiteral("pending"), QString::number(
            totals.submitted > terminal ? totals.submitted - terminal : 0));
        metrics.insert(QStringLiteral("not_submitted"), QString::number(
            totals.exact > totals.submitted + totals.invalidatedExact
                ? totals.exact - totals.submitted - totals.invalidatedExact : 0));
        metrics.insert(QStringLiteral("observed_window_s"), QString::number(totals.wallSeconds, 'g', 12));
        metrics.insert(QStringLiteral("q7_input_ratio"),totals.tuples.size()>7 && totals.tuples[0]>0
            ? QString::number(totals.tuples[7]/totals.tuples[0],'g',8):QStringLiteral("—"));
        metrics.remove(QStringLiteral("b_d")); // r0^7 is not this conditional cascade's yield.
        metrics.remove(QStringLiteral("run_modeled_blocks_per_day"));
        metrics.remove(QStringLiteral("exact_per_day"));
        metrics.remove(QStringLiteral("exact_day_ci95"));
        if (totals.wallSeconds > 0.0) {
            if (totals.tuples.size()>1 && totals.tuples[0] > 0.0 && totals.tuples[1] > 0.0) {
                const double accumulatedCps = totals.tuples[0] / totals.wallSeconds;
                const double accumulatedR0 = totals.tuples[0] / totals.tuples[1];
                const auto modeled = RiecoinMiningPower::independentBlocksPerDay(
                    accumulatedCps, accumulatedR0, 7);
                if (modeled)
                    metrics.insert(QStringLiteral("run_modeled_blocks_per_day"),
                                   QString::number(*modeled, 'g', 12));
            }
            const double scale = 86400.0 / totals.wallSeconds;
            const double n = static_cast<double>(totals.exact);
            metrics.insert(QStringLiteral("exact_per_day"), QString::number(n * scale, 'g', 12));
            // Wilson-Hilferty approximation to the Garwood Poisson interval.
            const double z = 1.95996398454005;
            const double lower = n == 0.0 ? 0.0 : n * std::pow(
                std::max(0.0, 1.0 - 1.0 / (9.0 * n) - z / (3.0 * std::sqrt(n))), 3.0);
            const double upperN = n + 1.0;
            const double upper = n == 0.0 ? 3.6888794541139363 : upperN * std::pow(
                1.0 - 1.0 / (9.0 * upperN) + z / (3.0 * std::sqrt(upperN)), 3.0);
            metrics.insert(QStringLiteral("exact_day_ci95"), QStringLiteral("%1–%2")
                .arg(horizonEnglishLocale().toString(lower * scale, 'f', 1),
                     horizonEnglishLocale().toString(upper * scale, 'f', 1)));
        }
        metrics.remove(QStringLiteral("run_estimated_mining_power"));
        RiecoinMiningPower::Inputs mpInputs;
        bool bpdOk=false, difficultyOk=false, patternOk=false;
        const double bpd=QLocale::c().toDouble(metrics.value(QStringLiteral("run_modeled_blocks_per_day")),&bpdOk);
        const double difficulty=QLocale::c().toDouble(metrics.value(QStringLiteral("mp_network_difficulty")),&difficultyOk);
        const uint pattern=metrics.value(QStringLiteral("mp_pattern_length")).toUInt(&patternOk);
        if(bpdOk)mpInputs.blocksPerDay=bpd;
        if(difficultyOk)mpInputs.networkDifficulty=difficulty;
        if(patternOk)mpInputs.patternLength=pattern;
        const QString sourceRun=metrics.value(QStringLiteral("mp_source_run_id"));
        const QString currentRun=metrics.value(QStringLiteral("external_run_id"),metrics.value(QStringLiteral("run_id")));
        // This bpd model uses exponent7; require an explicit same-run uniform
        // work-parameter receipt rather than borrowing the current job's D.
        mpInputs.sameScopeQualified=!m_historyMode && pattern==7 && !sourceRun.isEmpty() &&
            sourceRun==currentRun &&
            metrics.value(QStringLiteral("mp_work_id"))==metrics.value(QStringLiteral("work_id")) &&
            metrics.value(QStringLiteral("mp_bpd_scope"))==QStringLiteral("current_run_uniform_difficulty_pattern") &&
            !metrics.value(QStringLiteral("mp_network_difficulty_source")).isEmpty() &&
            !metrics.value(QStringLiteral("mp_pattern_source")).isEmpty();
        const auto mp=RiecoinMiningPower::estimate(mpInputs);
        metrics.insert(QStringLiteral("mining_power_status"),QString::fromLatin1(RiecoinMiningPower::statusText(mp.status)));
        if(mp.value)metrics.insert(QStringLiteral("run_estimated_mining_power"),QString::number(*mp.value,'g',12));
    }

    static QVector<double> parseTupleCounts(QString tuples)
    {
        QVector<double> parsed;
        tuples.remove(QLatin1Char('['));
        tuples.remove(QLatin1Char(']'));
        if(tuples.trimmed().isEmpty())return parsed;
        for (const QString& token : tuples.split(QLatin1Char(','), Qt::KeepEmptyParts)) {
            bool ok = false;
            const double count = QLocale::c().toDouble(token.trimmed(), &ok);
            if (!ok || !std::isfinite(count) || count<0.0 || parsed.size()==8)return {};
            parsed.push_back(count);
        }
        return parsed;
    }

    static QVector<double> processingTupleCounts(const QHash<QString,QString>& metrics)
    {
        const auto source=parseTupleCounts(metrics.value(QStringLiteral("tuple_counts")));
        if(!source.isEmpty())return source;
        // Completed Q0 counters are an observed prefix, not physical-member
        // test counters and not a fabricated complete min5/GMP/ACK curve.
        bool enteredOk=false,passedOk=false;
        const double entered=QLocale::c().toDouble(metrics.value(QStringLiteral("q0_entered")),&enteredOk);
        const double passed=QLocale::c().toDouble(metrics.value(QStringLiteral("q0_passed")),&passedOk);
        if(!enteredOk || !passedOk || !std::isfinite(entered) || !std::isfinite(passed) ||
           entered<0.0 || passed<0.0 || passed>entered)return {};
        return {entered,passed};
    }

    static QVector<double> storedTupleCounts(const QJsonObject& object,const QString& field)
    {
        QVector<double> counts;
        const QString known=QStringLiteral("processing_counts_known");
        if(object.contains(known) && !object.value(known).toBool())return counts;
        for(const auto& value:object.value(field).toArray()) {
            const double count=value.toDouble(-1.0);
            if(!value.isDouble() || !std::isfinite(count) || count<0.0 || counts.size()==8)return {};
            counts.push_back(count);
        }
        // Old heads initialized eight zeroes even without tuple telemetry.
        // Preserve positive legacy evidence; unknown zero placeholders stay N/D.
        if(!object.contains(known) && std::none_of(counts.cbegin(),counts.cend(),
            [](double count){return count>0.0;}))return {};
        return counts;
    }

    static QString encodeTupleCounts(const QVector<double>& values)
    {
        QStringList encoded;
        for (const double value : values)
            encoded.push_back(QString::number(static_cast<qulonglong>(std::llround(value))));
        return QStringLiteral("[%1]").arg(encoded.join(QLatin1Char(',')));
    }

    QHash<QString, QString> mergeDeviceMetrics(
        const QString& uuid, const QHash<QString, QString>& update)
    {
        const QString key = uuid.toUpper();
        QHash<QString, QString> effective = update;
        bool resetInstantaneousRate = false;
        bool resetPrpRate = false;
        if (!m_recovering && update.value(QStringLiteral("phase")) == QStringLiteral("q0_measure_progress")) {
            effective.remove(QStringLiteral("live_c_s_instantaneous"));
            effective.remove(QStringLiteral("q0_prp_per_s"));
            bool enteredOk = false, wallOk = false;
            const double entered = QLocale::c().toDouble(
                update.value(QStringLiteral("q0_entered")), &enteredOk);
            const bool sourceClock=update.contains(QStringLiteral("elapsed_s"));
            const double wall = QLocale::c().toDouble(
                update.value(sourceClock?QStringLiteral("elapsed_s"):QStringLiteral("bridge_elapsed_s")), &wallOk);
            const QString observedWork = update.value(QStringLiteral("work_id"));
            if (enteredOk && wallOk && entered >= 0.0 && wall > 0.0 && !observedWork.isEmpty()) {
                auto& sample = m_liveRates[key];
                double physicalPrps{};
                const bool hasPrps=riecoinPhysicalPrpCount(entered,
                    QJsonValue(update.value(QStringLiteral("member_tested"))),physicalPrps);
                const QString scope=key+QLatin1Char('/')+update.value(QStringLiteral("backend_pid"))+
                    QLatin1Char('/')+observedWork+(sourceClock?QStringLiteral("/worker"):QStringLiteral("/bridge"));
                const auto rates=sample.observe(scope,entered,
                    hasPrps?std::optional<double>(physicalPrps):std::nullopt,wall);
                resetInstantaneousRate=!rates.candidates;resetPrpRate=!rates.prps;
                if(rates.candidates)effective.insert(QStringLiteral("live_c_s_instantaneous"),QString::number(*rates.candidates,'g',17));
                if(rates.prps)effective.insert(QStringLiteral("q0_prp_per_s"),QString::number(*rates.prps,'g',17));
                effective.insert(QStringLiteral("prp_rate_scope"),QStringLiteral("physical_all_members_completed_frontier_delta"));
                effective.insert(QStringLiteral("candidate_rate_clock"),sourceClock?
                    QStringLiteral("worker_completed_frontier"):QStringLiteral("legacy_bridge_observation"));
            } else {
                m_liveRates.remove(key);resetInstantaneousRate=resetPrpRate=true;
            }
        }
        QHash<QString, QString> merged = m_deviceMetrics.value(key);
        // Remove the legacy smoothed field unconditionally.  On a new or
        // invalid interval, also blank the instantaneous card until two valid
        // consecutive observations exist.
        merged.remove(QStringLiteral("live_c_s_ema"));
        merged.remove(QStringLiteral("live_c_s_average_5s"));
        merged.remove(QStringLiteral("live_prp_average_5s"));
        merged.remove(QStringLiteral("live_c_s_average_window_s"));
        if (resetInstantaneousRate)
            merged.remove(QStringLiteral("live_c_s_instantaneous"));
        if (resetPrpRate)merged.remove(QStringLiteral("q0_prp_per_s"));
        LedgerTotals& current = m_runTotals[key];
        LedgerTotals& history = m_historyTotals[key];
        const QString workId = update.value(QStringLiteral("work_id"));
        const QString phase = update.value(QStringLiteral("phase"));
        bool semanticChange = false;
        if (!workId.isEmpty()) {
            const QString workKey=key+QLatin1Char('/')+workId;
            if(!m_workTotals.contains(workKey) && !m_recovering) {
                QFile file(workCheckpointPath(workKey));
                if(file.exists() && file.size()<=65536 && file.open(QIODevice::ReadOnly))
                    m_workTotals.insert(workKey,decodeWork(QJsonDocument::fromJson(file.read(65536)).object()));
            }
            WorkTotals& work = m_workTotals[workKey];
            const QVector<double> incoming = processingTupleCounts(update);
            work.tuples.resize(std::max(work.tuples.size(),incoming.size()));
            current.tuples.resize(std::max(current.tuples.size(),incoming.size()));
            history.tuples.resize(std::max(history.tuples.size(),incoming.size()));
            for (int i = 0; i < std::min(8, static_cast<int>(incoming.size())); ++i) {
                const double delta = std::max(0.0, incoming[i] - work.tuples[i]);
                current.tuples[i] += delta;
                history.tuples[i] += delta;
                work.tuples[i] = std::max(work.tuples[i], incoming[i]);
                if (i == 7 && delta > 0.0) semanticChange = true;
            }
            bool exactOk = false;
            bool strictOk=false;
            const qulonglong strict=update.value(QStringLiteral("q7_exact")).toULongLong(&strictOk);
            if(strictOk) {
                current.strictKnown=history.strictKnown=true;
                const qulonglong delta=strict>work.strictExact?strict-work.strictExact:0;
                current.strictExact+=delta;history.strictExact+=delta;
                work.strictExact=std::max(work.strictExact,strict);
                semanticChange=semanticChange || delta>0;
            }
            const qulonglong exact = update.value(QStringLiteral("proofs")).toULongLong(&exactOk);
            if (exactOk && exact > work.exact) {
                const qulonglong delta = exact - work.exact;
                current.exact += delta; history.exact += delta;
                if (work.invalidated) {current.invalidatedExact += delta; history.invalidatedExact += delta;}
                work.exact = exact;
                semanticChange = true;
            }
            if (phase == QStringLiteral("work_cancelled") && !work.invalidated) {
                work.invalidated = true;
                current.invalidatedExact += work.exact; history.invalidatedExact += work.exact;
                if(work.tuples.size()>7) {
                    current.invalidatedProbable += static_cast<qulonglong>(work.tuples[7]);
                    history.invalidatedProbable += static_cast<qulonglong>(work.tuples[7]);
                }
                semanticChange = true;
            }
            const QString request = update.value(QStringLiteral("request_id"));
            if (!request.isEmpty() && (phase.startsWith(QStringLiteral("share_")) ||
                                      phase == QStringLiteral("outcomes_unknown"))) {
                const QString prior = work.requests.value(request);
                if (phase == QStringLiteral("share_submitted") && prior.isEmpty()) {
                    ++current.submitted; ++history.submitted;
                    work.requests.insert(request, QStringLiteral("pending"));
                    semanticChange = true;
                } else if ((phase == QStringLiteral("share_accepted") || phase == QStringLiteral("share_rejected") ||
                            phase == QStringLiteral("share_stale")) &&
                           (prior.isEmpty() || prior == QStringLiteral("pending"))) {
                    if (prior.isEmpty()) {++current.submitted; ++history.submitted;}
                    if (phase == QStringLiteral("share_accepted")) {++current.accepted; ++history.accepted;}
                    if (phase == QStringLiteral("share_rejected")) {++current.rejected; ++history.rejected;}
                    if (phase == QStringLiteral("share_stale")) {++current.stale; ++history.stale;}
                    work.requests.insert(request, phase.mid(6).toUpper());
                    semanticChange = true;
                } else if (phase == QStringLiteral("outcomes_unknown") &&
                           (prior.isEmpty() || prior == QStringLiteral("pending"))) {
                    if (prior.isEmpty()) {++current.submitted; ++history.submitted;}
                    ++current.unknown; ++history.unknown;
                    work.requests.insert(request, QStringLiteral("UNKNOWN"));
                    semanticChange = true;
                }
                merged.insert(QStringLiteral("last_outcome"), QStringLiteral("%1 · work=%2 · request=%3")
                    .arg(work.requests.value(request), workId, request));
            }
        }
        if(!m_recovering) {
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            if(update.contains(QStringLiteral("e2e_c_s")))m_deviceEngineMs.insert(key,now);
            if (!m_deviceFirstEventMs.contains(key)) m_deviceFirstEventMs.insert(key, now);
            const double elapsed = (now - m_deviceFirstEventMs.value(key)) / 1000.0;
            const double wallDelta = std::max(0.0, elapsed - current.wallSeconds);
            current.wallSeconds += wallDelta; history.wallSeconds += wallDelta;
        }
        const QSet<QString> monotoneCounters{QStringLiteral("submitted"), QStringLiteral("accepted"),
                                             QStringLiteral("rejected"), QStringLiteral("stale"),
                                             QStringLiteral("outcomes_unknown"),
                                             QStringLiteral("b_d")};
        for (auto it = effective.constBegin(); it != effective.constEnd(); ++it) {
            if (!it.value().isEmpty() && !monotoneCounters.contains(it.key()))
                merged.insert(it.key(), it.value());
        }
        applyViewTotals(key, merged);
        if(RiecoinSoloUi::isSolo(merged)) merged.remove(QStringLiteral("network_submitted"));
        m_deviceMetrics.insert(key, merged);
        if (!m_recovering && (semanticChange || phase == QStringLiteral("stage_complete")))
            persistSemanticEvent(key, effective);
        return merged;
    }

    void rebuildAggregateTupleCounts()
    {
        QVector<double> aggregate;
        for (auto it = m_deviceMetrics.constBegin(); it != m_deviceMetrics.constEnd(); ++it) {
            const auto counts=parseTupleCounts(it.value().value(QStringLiteral("tuple_counts")));
            aggregate.resize(std::max(aggregate.size(),counts.size()));
            for(int index=0;index<counts.size();++index)aggregate[index]+=counts[index];
        }
        m_tupleCounts = std::move(aggregate);
        update();
    }

    QString m_state{QStringLiteral("DISCOVERING")};
    QColor m_stateColor{QStringLiteral("#ffad4a")};
    QString m_device{QStringLiteral("Unbound device")};
    QString m_uuid{QStringLiteral("—")};
    QString m_candidatesPerSecond{QStringLiteral("—")};
    QString m_positionsPerSecond{QStringLiteral("—")};
    QString m_prpPerSecond{QStringLiteral("—")};
    QString m_componentQ0CandidatesPerSecond{QStringLiteral("—")};
    QString m_prpPerCandidate{QStringLiteral("—")};
    QString m_kernelMs{QStringLiteral("—")};
    QString m_survivors{QStringLiteral("—")};
    QString m_domain{QStringLiteral("—")};
    QString m_shareCandidates{QStringLiteral("—")};
    QString m_mismatches{QStringLiteral("—")};
    QString m_r{QStringLiteral("—")};
    QString m_rStar{QStringLiteral("—")};
    QString m_blocksPerDay{QStringLiteral("—")};
    QString m_a{QStringLiteral("—")};
    QString m_difficulty{QStringLiteral("—")};
    QString m_primorialNumber{QStringLiteral("—")};
    QString m_sieveBits{QStringLiteral("—")};
    QString m_primeTableLimit{QStringLiteral("—")};
    QString m_uptime{QStringLiteral("—")};
    QString m_networkState{QStringLiteral("OFFLINE · NOT SUBMITTED")};
    QString m_accepted{QStringLiteral("—")};
    QString m_rejected{QStringLiteral("—")};
    QString m_stale{QStringLiteral("—")};
    QString m_errors{QStringLiteral("—")};
    QString m_gpuUtilization{QStringLiteral("—")};
    QString m_vram{QStringLiteral("—")};
    QString m_power{QStringLiteral("—")};
    QString m_temperature{QStringLiteral("—")};
    QString m_smClock{QStringLiteral("—")};
    QString m_fan{QStringLiteral("—")};
    QString m_throttle{QStringLiteral("—")};
    QString m_candidatesPerWatt{QStringLiteral("—")};
    QVector<double> m_tupleCounts;
    QHash<QString, QHash<QString, QString>> m_deviceMetrics;
    QString m_storageRoot;
    QString m_runId;
    bool m_historyMode{false};
    bool m_survivalVisible{true};
    bool m_recovering{false};
    QString m_historyError;
    QHash<QString, LedgerTotals> m_runTotals, m_historyTotals;
    QHash<QString, WorkTotals> m_workTotals;
    QHash<QString, qint64> m_deviceFirstEventMs;
    QHash<QString, qint64> m_deviceEngineMs;
    QHash<QString, LiveRateAnchor> m_liveRates;
    QHash<QString, QHash<QString, QString>> m_deviceHardware;
    QSet<QString> m_runningDevices;
    HorizonGraphBubble* m_graphBubble{};
    HorizonDifficultyMode* m_difficultyMode{};
    RiecoinConstellationGraph* m_constellationHeader{};
    QHash<QString,RiecoinExternalObservation> m_externalObservations;
    QHash<QString,RiecoinMeasuredYield> m_ownedProofs;
    QHash<QString,RiecoinMeasuredYield::Snapshot> m_ownedProofSnapshots;
    QHash<QString,QString> m_externalSourceDevices;
    QHash<QString,QString> m_controlStates;
    QHash<QString,QString> m_cpuEngineAvailability;
    QHash<QString,int> m_requestedCpuThreads;
    QString m_threadDragKey;
    QRectF m_threadDragCard;
    QHash<QString,int> m_yieldPanelStage;
    QVector<FrontierResourceDevice> m_devices;
    QHash<QString,QColor> m_deviceColors;
    QHash<QString,double> m_meterPeaks;
    std::array<QWidget*,5> m_graphButtons{};
    QRectF m_controlsGraph, m_controlsBand;
    HorizonYieldGraph* m_yieldGraph{};
    RiecoinAnim::Band* m_anim{};
    RiecoinAnim::CounterFeed m_animFeed;
    QSet<QString> m_expandedCards;
    bool m_yieldVisible{};
    QWidget* m_constellationContent{};
    bool m_draggingCards{false};
    qreal m_cardDragAnchor{};
    mutable qreal m_cardScroll{0},m_cardScrollMaximum{0};
    mutable bool m_scrollToEnd{true};
};

// Tabs 02, 03 and 04 live in their own files; only their hooks are here.
#include "riecoin_config_profiles.h"
#include "riecoin_pool_view.h"
#include "riecoin_lens_view.h"

RiecoinCudaWorkspace::RiecoinCudaWorkspace(QString applicationDirectory,
                                           QWidget* parent)
    : QWidget(parent),
      m_applicationDirectory(std::move(applicationDirectory)),
      m_stateRoot(persistentRiecoinStateRoot(m_applicationDirectory)),
      m_journalPath(QDir(m_stateRoot).filePath(QStringLiteral("results.jsonl"))),
      m_resultJournalPath(QDir(m_stateRoot).filePath(
          QStringLiteral("exact-results.jsonl"))),
      m_inflightPath(QDir(m_stateRoot).filePath(QStringLiteral("inflight.json"))),
      m_process(new QProcess(this)),
      m_auxProcess(new QProcess(this)),
      m_bronzeProcess(new QProcess(this))
{
    setObjectName(QStringLiteral("riecoinCudaWorkspace"));
    setStyleSheet(HorizonWorkspaceControlStyle() + QStringLiteral(
        "QWidget#riecoinCudaWorkspace{background:#02131a;color:#edf9f7;}"
        "QTabWidget#riecoinPages::pane{border:0;background:#02131a;}"));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    m_tabs = new QTabWidget(this);
    m_tabs->setObjectName(QStringLiteral("riecoinPages"));
    m_tabs->setDocumentMode(true);
    m_tabs->tabBar()->hide();
    auto* miningPage = new QWidget(m_tabs);
    auto* miningLayout = new QVBoxLayout(miningPage);
    miningLayout->setContentsMargins(8, 12, 8, 8);
    miningLayout->setSpacing(15);

    auto* controls = new QFrame(miningPage);
    auto* controlsLayout = new QGridLayout(controls);
    controlsLayout->setContentsMargins(0, 0, 0, 0);
    controlsLayout->addWidget(new QLabel(QStringLiteral("GPU DEVICE · CUDA"), controls), 0, 0);
    m_gpu = new QComboBox(controls);
    controlsLayout->addWidget(m_gpu, 1, 0, 1, 2);
    auto* refresh = new QPushButton(QStringLiteral("REFRESH GPU INVENTORY"), controls);
    m_start = new QPushButton(QStringLiteral("GPU SILVER · LOCKED"), controls);
    m_start->setEnabled(false);
    controlsLayout->addWidget(refresh, 1, 2);
    controlsLayout->addWidget(m_start, 1, 3);
    controlsLayout->addWidget(new QLabel(QStringLiteral("CPU ENGINE"), controls), 2, 0);
    m_bronze = new QPushButton(QStringLiteral("CPU BRONZE · LOCKED"), controls);
    m_bronze->setEnabled(false);
    controlsLayout->addWidget(m_bronze, 2, 3);

    m_miningSurface = new RiecoinMiningSurface(m_stateRoot, miningPage);
    auto* statusTimer=new QTimer(this);
    connect(statusTimer,&QTimer::timeout,this,[this]{setProperty("miningCardStates",m_miningSurface->miningCardStates());});
    statusTimer->start(250);
    {
        auto* clock=new HorizonMiningClockStrip("riecoin",[this]{auto workers=horizonMiningWorkers({m_process->processId(),m_auxProcess->processId(),m_bronzeProcess->processId()});if(m_miningSurface)workers+=m_miningSurface->externalClockWorkers();return workers;},miningPage);
        clock->embedInHeader();m_miningSurface->setHeaderClock(clock);
    }
    m_miningSurface->deviceControl=[this](const QString& key,bool cpu,bool running){
        if(cpu){
            refreshBronzeAvailability();
            if(m_bronze->isEnabled())toggleBronzeProof();
            else setState(QStringLiteral("CPU START UNAVAILABLE · CHECK CONFIG AND QUALIFIED R167"),QStringLiteral("#ffad4a"));
            return;
        }
#ifdef Q_OS_WIN
        const auto command=riecoinDeviceCommand(true,m_applicationDirectory,key,running,
            qEnvironmentVariable("SystemRoot",QStringLiteral("C:/Windows")),
            qEnvironmentVariable("HORIZON_RIECOIN_DEVICE_CONTROL_SCRIPT"));
#else
        const auto command=riecoinDeviceCommand(false,m_applicationDirectory,key,running,{});
#endif
        if(!QFileInfo(command.script).isAbsolute() || !QFileInfo(command.script).isFile()){
            setState(QStringLiteral("GPU CONTROL NOT INSTALLED"),QStringLiteral("#ff6b6b"));return;
        }
        auto* control=new QProcess(this);
        control->setProgram(command.program);
        control->setArguments(command.arguments);
        control->setProcessEnvironment(riecoin_profiles::Store::instance().gpuLaunchEnvironment(key)); // tab 02: this card's profile
#ifdef Q_OS_WIN
        control->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args){args->flags|=0x08000000; /* CREATE_NO_WINDOW */});
#endif
        m_miningSurface->setControlState(key,running?QStringLiteral("DRAINING…"):QStringLiteral("STARTING…"));
        auto pending = std::make_shared<QByteArray>();
        connect(control,&QProcess::readyReadStandardOutput,this,[this,control,key,pending]{
            pending->append(control->readAllStandardOutput());
            if(pending->size()>65536)pending->remove(0,pending->size()-65536);
            int end;
            while((end=pending->indexOf('\n'))>=0){
                const auto line=pending->left(end).trimmed();pending->remove(0,end+1);
                const QByteArray prefix("HORIZON_DATA_PROGRESS ");
                if(!line.startsWith(prefix))continue;
                const auto state=QJsonDocument::fromJson(line.mid(prefix.size())).object();
                const int index=state.value("index").toInt(),total=state.value("total").toInt();
                if(index>0&&index<=total&&total==8)
                    m_miningSurface->setControlState(key,QStringLiteral("PREPARING %1/%2").arg(index).arg(total));
            }
        });
        connect(control,&QProcess::errorOccurred,this,[this,control,key](QProcess::ProcessError error){
            if(error==QProcess::FailedToStart){m_miningSurface->setControlState(key,{});
                setState(QStringLiteral("DEVICE CONTROL FAILED TO START"),QStringLiteral("#ff6b6b"));control->deleteLater();}
        });
        connect(control,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this,control,key](int code,QProcess::ExitStatus status){
            m_miningSurface->setControlState(key,{});
            setState(code==0&&status==QProcess::NormalExit?QStringLiteral("DEVICE CONTROL COMPLETE"):
                QStringLiteral("DEVICE CONTROL FAILED · MINER STATE PRESERVED; CHECK CONTROL RECEIPT"),
                code==0?QStringLiteral("#69efc5"):QStringLiteral("#ff6b6b"));
            control->deleteLater();
        });
        control->start();
    };
    auto* currentRun = new HorizonGraphToggleButton(QStringLiteral("CURRENT RUN"), m_miningSurface);
    auto* fullHistory = new HorizonGraphToggleButton(QStringLiteral("FULL HISTORY"), m_miningSurface);
    currentRun->setObjectName(QStringLiteral("riecoinGraphCurrentRun"));
    fullHistory->setObjectName(QStringLiteral("riecoinGraphFullHistory"));
    auto* historyGroup = new QButtonGroup(miningPage);
    for (auto* button : {currentRun, fullHistory}) {
        button->setCheckable(true);
        historyGroup->addButton(button);
    }
    currentRun->setChecked(true);
    connect(currentRun, &QPushButton::clicked, this,
            [this] { m_miningSurface->setHistoryMode(false); if(m_constellationGraph)m_constellationGraph->setScope(true); });
    connect(fullHistory, &QPushButton::clicked, this,
            [this] { m_miningSurface->setHistoryMode(true); if(m_constellationGraph)m_constellationGraph->setScope(false); });
    miningLayout->addWidget(m_miningSurface, 1);

    // Compatibility text sinks retain the exact receipt contract while the
    // visible mining surface uses the same gauge/graph language as Horizon.
    m_state = metricLabel(QStringLiteral("STATE  DISCOVERING"), miningPage);
    m_device = metricLabel(QStringLiteral("GPU  —"), miningPage);
    m_throughput = metricLabel(QStringLiteral("DOMAIN/S  —"), miningPage);
    m_survivors = metricLabel(QStringLiteral("SURVIVORS  —"), miningPage);
    m_oracle = metricLabel(QStringLiteral("EXACT ORACLE  —"), miningPage);
    m_parity = metricLabel(QStringLiteral("CONSERVATION  —"), miningPage);
    m_work = metricLabel(QStringLiteral("RIECOIN WORK  —"), miningPage);
    for (QLabel* sink : {m_state, m_device, m_throughput, m_survivors,
                         m_oracle, m_parity, m_work}) sink->hide();

    m_receipt = new QPlainTextEdit(miningPage);
    m_receipt->setReadOnly(true);
    m_receipt->setPlaceholderText(QStringLiteral(
        "The content-addressed backend receipt appears here. A local kernel rate is never presented as network mining yield."));
    m_receipt->hide();
    m_tabs->addTab(miningPage, QStringLiteral("MINING"));

    // Tab 02 is riecoin_config_profiles.cpp: profiles and workers. The closed-proof
    // geometry keeps its fields for the development build; the portable release never reads them.
    auto* labGeometry = new QWidget(m_tabs);
    auto* configLayout = new QFormLayout(labGeometry);
    configLayout->setContentsMargins(0, 0, 0, 0);
    m_pattern = new QComboBox(labGeometry);
    m_pattern->addItem(QStringLiteral("MAINNET A · 0,2,6,8,12,18,20"), 0);
    m_pattern->addItem(QStringLiteral("MAINNET B · 0,2,8,12,14,18,20"), 1);
    m_candidates = new QSpinBox(labGeometry);
    m_candidates->setRange(1024, 268435456);
    // Keep production geometry equal to the validated deep-sieve canary.
    // A smaller launch silently underfills Q0; the backend still validates
    // the entire reserved factor window against each network target.
    m_candidates->setValue(524288);
    m_primeLimit = new QSpinBox(labGeometry);
    m_primeLimit->setRange(23, 10000000);
    m_primeLimit->setValue(32768);
    m_primorialNumber = new QSpinBox(labGeometry);
    m_primorialNumber->setRange(1, 65535);
        m_primorialNumber->setValue(114);
    m_initialTargetBits = new QSpinBox(labGeometry);
    m_initialTargetBits->setRange(0, 65535);
    m_initialTargetBits->setValue(0);
    m_initialTargetBits->setToolTip(QStringLiteral(
        "Derived from the observed 1152.359375 difficulty; 0 keeps the explicit primorial number."));
    m_targetBits = new QSpinBox(labGeometry);
    m_targetBits->setRange(2, 65535);
    m_targetBits->setValue(1154);
    m_primorialOffset = new QLineEdit(QStringLiteral("114023297140211"), labGeometry);
    m_factorMax = new QLineEdit(QStringLiteral("536870912"), labGeometry);
    m_targetHex = new QLineEdit(labGeometry);
    m_targetHex->setPlaceholderText(QStringLiteral("optional exact target; otherwise target bits are used"));
    configLayout->addRow(QStringLiteral("Consensus pattern"), m_pattern);
    configLayout->addRow(QStringLiteral("Factor-domain positions"), m_candidates);
    configLayout->addRow(QStringLiteral("Prime table limit"), m_primeLimit);
    configLayout->addRow(QStringLiteral("Primorial number"), m_primorialNumber);
    configLayout->addRow(QStringLiteral("Initial target bits (derive P#)"), m_initialTargetBits);
    configLayout->addRow(QStringLiteral("Factor max"), m_factorMax);
    configLayout->addRow(QStringLiteral("Primorial offset"), m_primorialOffset);
    configLayout->addRow(QStringLiteral("Deterministic target bits"), m_targetBits);
    configLayout->addRow(QStringLiteral("Offline target (hex)"), m_targetHex);
    const bool portableRelease = qEnvironmentVariableIntValue("HORIZON_PORTABLE_RELEASE") == 1;
    if (portableRelease) labGeometry->hide();
    auto* configPage = new riecoin_profiles::ConfigView([this] {
        QVector<riecoin_profiles::Device> devices;
        for (int i = 0; i < m_gpu->count(); ++i) {
            const auto identity = m_gpu->itemData(i).toMap();
            riecoin_profiles::Device device;
            device.id = identity.value(QStringLiteral("uuid")).toString();
            if (device.id.isEmpty()) continue;
            device.name = m_gpu->itemText(i).section(QStringLiteral(" \u00b7 "), 0, 0);
            device.bound = identity.value(QStringLiteral("mining_authorized")).toBool();
            device.running = m_miningSurface->cardMiningActive(device.id.toUpper());
            devices.append(device);
        }
        if (!m_bronzeDeviceId.isEmpty()) {
            riecoin_profiles::Device device;
            device.id = m_bronzeDeviceId; device.name = m_bronzeDeviceName; device.cpu = true;
            device.running = m_bronzeProcess->state() != QProcess::NotRunning || m_miningSurface->cardMiningActive(m_bronzeDeviceId.toUpper());
            devices.append(device);
        }
        return devices;
    }, [this] { discoverGpus(); }, controls, portableRelease ? nullptr : labGeometry, m_tabs);
    riecoin_profiles::Store::instance().saved = [this] { refreshBronzeAvailability(); };
    m_tabs->addTab(configPage, QStringLiteral("CONFIG"));

    // Tab 03 is riecoin_pool_view.cpp: the pool accounts the profiles point to.
    auto* poolPage = new riecoin_profiles::PoolView(m_tabs);
    m_tabs->addTab(poolPage, QStringLiteral("POOL"));

    const auto archiveRoot = m_stateRoot;
    const QString requestedArchiveCache=qEnvironmentVariable("HORIZON_RIECOIN_ARCHIVE_CACHE");
    const QString archiveCache=QFileInfo(requestedArchiveCache).isAbsolute()
        ?QDir::cleanPath(requestedArchiveCache):riecoin_archive::defaultCachePath(archiveRoot);
    auto archiveService = std::make_shared<riecoin_archive::Service>(
        archiveRoot, archiveCache);
    m_scienceArchive = new RiecoinResultArchiveWorkspace(archiveService, 0, m_tabs);
    // Retain the closed-proof diagnostic sink without presenting it as the live
    // science archive. The real pages derive exclusively from durable journals.
    m_science = metricLabel(
        QStringLiteral("No exact Riecoin corpus has been measured in this session."),
        this);
    m_science->hide();
    // Tab 04 is riecoin_lens_view.cpp: the Tuple Lens, with the science workspace above kept whole as its last view.
    // Network mode keeps the chain's headers beside the journals' state root, in the private profile.
    const QString networkDir = QDir::cleanPath(QFileInfo(archiveRoot).absolutePath() + QStringLiteral("/riecoin-network"));
    m_tabs->addTab(new RiecoinLensView(archiveCache, networkDir, m_scienceArchive, m_tabs), QStringLiteral("RIECOIN SCIENCE"));
    m_resultArchive = new RiecoinResultArchiveWorkspace(std::move(archiveService), 1, m_tabs);
    m_tabs->addTab(m_resultArchive, QStringLiteral("ARCHIVE"));
    m_tabs->addTab(new RiecoinVanityWorkspace(m_tabs), QStringLiteral("VANITY"));
    m_constellationGraph=new RiecoinConstellationGraph(m_scienceArchive->archiveService(),1,miningPage);
    m_constellationGraph->setScope(true);m_constellationGraph->hide();
    auto* survival=new HorizonGraphToggleButton(QStringLiteral("SURVIVAL"),m_miningSurface);
    auto* constellations=new HorizonGraphToggleButton(QStringLiteral("CONSTELLATIONS"),m_miningSurface);
    auto* yield=new HorizonGraphToggleButton(QStringLiteral("YIELD"),m_miningSurface);
    yield->setObjectName(QStringLiteral("riecoinGraphYield"));
    survival->setObjectName(QStringLiteral("riecoinGraphSurvival"));
    constellations->setObjectName(QStringLiteral("riecoinGraphConstellations"));
    auto* graphModes=new QButtonGroup(miningPage);
    for(auto* button:{survival,constellations,yield})graphModes->addButton(button);
    m_miningSurface->setGraphControls(currentRun,fullHistory,survival,constellations,yield,m_constellationGraph);
    connect(yield,&QPushButton::clicked,this,[this]{m_miningSurface->setYieldVisible();});
    survival->setChecked(true);
    connect(survival,&QPushButton::clicked,this,[this]{
        m_miningSurface->setSurvivalVisible(true);
    });
    connect(constellations,&QPushButton::clicked,this,[this]{
        m_miningSurface->setSurvivalVisible(false);
    });

    auto* navigation=HorizonCoinNavigation(m_tabs,{
        {"01  MINING","CONSTELLATION ENGINE"},{"02  CONFIG","STELLA + GPU"},
        {"03  POOL","STRATUM + WORKER"},{"04  RIECOIN SCIENCE","TUPLE LENS"},
        {"05  ARCHIVE","PROOF + OUTCOMES"},{"06  VANITY","YOUR RIC ADDRESS"}},this);
    root->addWidget(navigation);
    root->addWidget(m_tabs, 1);

    connect(refresh, &QPushButton::clicked, this, [this] { discoverGpus(); });
    connect(m_start, &QPushButton::clicked, this, [this] { startClosedProof(); });
    connect(m_bronze, &QPushButton::clicked, this, [this] { toggleBronzeProof(); });
    connect(m_process, &QProcess::readyReadStandardOutput, this, [this] {
        const QString chunk = QString::fromUtf8(m_process->readAllStandardOutput());
        m_streamedStdout += chunk;
        m_liveLineBuffer += chunk;
        qsizetype newline = -1;
        while ((newline = m_liveLineBuffer.indexOf(QLatin1Char('\n'))) >= 0) {
            const QString line = m_liveLineBuffer.left(newline).trimmed();
            m_liveLineBuffer.remove(0, newline + 1);
            const auto event = parseBackendEvent(line);
            if (!event.isEmpty()) {
                const QString phase = event.value(QStringLiteral("phase"));
                m_miningSurface->observeOwnedProof(m_activeGpuUuid,m_activeStartedAt,line);
                m_miningSurface->setLiveMetricsForGpu(m_activeGpuUuid, event);
                if (phase == QStringLiteral("stage_started")) {
                    m_miningSurface->setDeviceRunning(m_activeGpuUuid, true);
                    setState(QStringLiteral("RUNNING · NETWORK-BATCH Q0…Q6"),
                             QStringLiteral("#ffad4a"));
                } else if (phase == QStringLiteral("local_stage_fixture") ||
                           phase == QStringLiteral("stage_complete")) {
                    setState(QStringLiteral("TERMINAL EXACT VERIFICATION"),
                             QStringLiteral("#7fd8ff"));
                } else if (phase == QStringLiteral("error")) {
                    setState(QStringLiteral("BACKEND FAIL CLOSED"),
                             QStringLiteral("#ff6b6b"));
                }
                continue;
            }
            const auto live = parseReceipt(line);
            if (line.contains(QStringLiteral("phase=q0_measure_progress"))) {
                m_miningSurface->setLiveMetrics(live);
                setState(QStringLiteral("RUNNING · %1 s · %2 c/s · %3 POSITIONS/s")
                             .arg(localizedReal(live.value(QStringLiteral("elapsed_s")), 1),
                                  localizedReal(live.value(QStringLiteral("q0_candidates_per_s")), 1),
                                  localizedInteger(live.value(QStringLiteral("q0_positions_per_s")))),
                         QStringLiteral("#ffad4a"));
            } else if (line.contains(QStringLiteral("phase=q0_measure_complete"))) {
                setState(QStringLiteral("Q0 TERMINAL VERIFICATION"), QStringLiteral("#7fd8ff"));
            }
        }
    });
    connect(m_process, &QProcess::finished, this,
            [this](int code, QProcess::ExitStatus status) {
                finishClosedProof(code, status == QProcess::CrashExit);
    });
    connect(m_auxProcess, &QProcess::readyReadStandardOutput, this, [this] {
        const QString chunk = QString::fromUtf8(m_auxProcess->readAllStandardOutput());
        m_auxStreamedStdout += chunk;
        m_auxLiveLineBuffer += chunk;
        qsizetype newline = -1;
        while ((newline = m_auxLiveLineBuffer.indexOf(QLatin1Char('\n'))) >= 0) {
            const QString line = m_auxLiveLineBuffer.left(newline).trimmed();
            m_auxLiveLineBuffer.remove(0, newline + 1);
            const auto event = parseBackendEvent(line);
            if (event.isEmpty()) continue;
            m_miningSurface->observeOwnedProof(m_auxGpuUuid,m_auxStartedAt,line);
            m_miningSurface->setLiveMetricsForGpu(m_auxGpuUuid, event);
            if (event.value(QStringLiteral("phase")) == QLatin1String("stage_started"))
                m_miningSurface->setDeviceRunning(m_auxGpuUuid, true);
            if (m_auxCanary && event.value(QStringLiteral("phase")) == QLatin1String("stage_complete")) {
                m_auxCanaryTerminalMetrics=event;
                setState(QStringLiteral("GPU lane 2 · EXACT STAGE COMPLETE · WAITING FOR POOL ACKS"),
                         QStringLiteral("#7fd8ff"));
            }
            if (m_auxCanary && event.value(QStringLiteral("phase")) == QLatin1String("network_canary_complete"))
                m_auxCanaryNetworkMetrics=event;
            if (event.value(QStringLiteral("terminal_status")) == QLatin1String("graceful_stopped"))
                m_auxGracefulMetrics=event;
        }
    });
    connect(m_auxProcess, &QProcess::finished, this,
            [this](int code, QProcess::ExitStatus status) {
        finishAuxiliaryProof(code, status == QProcess::CrashExit);
    });
    connect(m_bronzeProcess, &QProcess::readyReadStandardOutput, this, [this] {
        m_bronzeLineBuffer += QString::fromUtf8(m_bronzeProcess->readAllStandardOutput());
        qsizetype newline = -1;
        while ((newline = m_bronzeLineBuffer.indexOf(QLatin1Char('\n'))) >= 0) {
            const QString line = m_bronzeLineBuffer.left(newline).trimmed();
            m_bronzeLineBuffer.remove(0, newline + 1);
            const auto event = parseBackendEvent(line);
            if (event.isEmpty()) continue;
            m_miningSurface->observeOwnedProof(m_bronzeDeviceId,m_bronzeLiveState,line);
            m_miningSurface->setLiveMetricsForGpu(m_bronzeDeviceId, event);
            const QString phase = event.value(QStringLiteral("phase"));
            if (m_bronzeSolo) {
                const auto label=RiecoinSoloUi::status(phase,event.value("outcome"));
                if(!label.isEmpty()) setState(label,
                    phase=="solo_error" || phase=="solo_reconciliation_required" || phase=="solo_block_unknown"
                        ?QStringLiteral("#ff6b6b"):QStringLiteral("#69efc5"));
                if(phase=="stage_started")m_miningSurface->setDeviceRunning(m_bronzeDeviceId,true);
            } else if (phase == QLatin1String("authorized"))
                setState(QStringLiteral("CPU BRONZE · AUTHORIZED"), QStringLiteral("#69efc5"));
            else if (phase == QLatin1String("stage_started"))
                m_miningSurface->setDeviceRunning(m_bronzeDeviceId, true);
            else if (phase == QLatin1String("share_accepted"))
                setState(QStringLiteral("CPU BRONZE · SHARE ACCEPTED"), QStringLiteral("#69efc5"));
            else if (phase == QLatin1String("error"))
                setState(QStringLiteral("CPU BRONZE · FAIL CLOSED"), QStringLiteral("#ff6b6b"));
        }
    });
    connect(m_bronzeProcess, &QProcess::finished, this,
            [this](int code, QProcess::ExitStatus status) {
        finishBronzeProof(code, status == QProcess::CrashExit);
    });
    connect(m_bronzeProcess, &QProcess::errorOccurred, this,
            [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return;
        m_miningSurface->setDeviceRunning(m_bronzeDeviceId, false);
        m_bronzeStopping = false;
        refreshBronzeAvailability();
        setState(QStringLiteral("CPU BRONZE · START ERROR"), QStringLiteral("#ff6b6b"));
    });
    auto* bronzeAvailabilityTimer = new QTimer(this);
    bronzeAvailabilityTimer->setInterval(250);
    connect(bronzeAvailabilityTimer, &QTimer::timeout, this, [this] {
        if (!m_closing) refreshBronzeAvailability();
    });
    bronzeAvailabilityTimer->start();
    // Explicit opt-in launch through the same pinned CPU path as the button.
    // Bounded canaries stop normally; a separately requested constant run does
    // not acquire a timer. Neither option controls the GPU.
    bool bronzeCanaryOk = false;
    const int bronzeCanarySeconds = qEnvironmentVariableIntValue(
        "HORIZON_RIECOIN_BRONZE_CANARY_SECONDS", &bronzeCanaryOk);
    const bool bronzeContinuous = qEnvironmentVariable("HORIZON_RIECOIN_BRONZE_AUTOSTART")==QLatin1String("1");
    if (qEnvironmentVariable("HORIZON_RIECOIN_BRONZE_SOLO_CONFIG").trimmed().isEmpty() &&
        (bronzeContinuous || (bronzeCanaryOk && bronzeCanarySeconds >= 30 && bronzeCanarySeconds <= 900))) {
        auto* startTimer = new QTimer(this);
        auto attempts = std::make_shared<int>(0);
        startTimer->setInterval(500);
        connect(startTimer, &QTimer::timeout, this, [this, startTimer, attempts, bronzeCanarySeconds, bronzeContinuous] {
            if (m_closing || ++*attempts > 120) { startTimer->stop(); return; }
            if (!m_bronzeAvailability.canAttemptStart(!m_bronzeDeviceId.isEmpty())) return;
            startTimer->stop();
            startBronzeProof();
            if (!bronzeContinuous && m_bronzeProcess->state() != QProcess::NotRunning)
                QTimer::singleShot(bronzeCanarySeconds * 1000, this, [this] { requestBronzeStop(); });
        });
        startTimer->start();
    }
    auto* canaryControl=new QTimer(this);
    canaryControl->setInterval(250);
    connect(canaryControl,&QTimer::timeout,this,[this] {
        if(m_closing || m_auxCanary || !m_pendingCanaryStage.isEmpty() || m_auxBackendPath.isEmpty() ||
           m_auxProcess->state()==QProcess::Starting)return;
        QFile file(QDir(m_stateRoot).filePath(QStringLiteral("control/canary-rtx3090.json")));
        if(!file.exists() || file.size()>8192 || !file.open(QIODevice::ReadOnly))return;
        const auto command=QJsonDocument::fromJson(file.read(8192)).object();
        const QString request=command.value(QStringLiteral("request_id")).toString();
        if(request.isEmpty() || request==m_lastCanaryRequest)return;
        int stageLimit=RiecoinCanaryStageControl::DefaultLimit;
        const bool stageLimitValid=RiecoinCanaryStageControl::parseLimit(command,stageLimit);
        int sessionSeconds=RiecoinCanaryStageControl::DefaultSessionSeconds;
        const bool sessionValid=RiecoinCanaryStageControl::parseSessionSeconds(command,sessionSeconds);
        const QString path=QFileInfo(command.value(QStringLiteral("stage_exe")).toString()).canonicalFilePath();
        const QString sha=command.value(QStringLiteral("sha256")).toString();
        QString backendPath,backendSha;
        bool backendValid=RiecoinCanaryStageControl::parseBackend(command,backendPath,backendSha);
        if(backendValid && !backendPath.isEmpty()) {
            backendPath=QFileInfo(backendPath).canonicalFilePath();
            backendValid=backendPath.startsWith(QStringLiteral("C:/Gapcoin/stage/"),Qt::CaseInsensitive) &&
                QFileInfo(backendPath).fileName()==QStringLiteral("riecoin-network-backend.exe") &&
                sha256File(backendPath).compare(backendSha,Qt::CaseInsensitive)==0;
        }
        const bool valid=backendValid && stageLimitValid && sessionValid && command.value(QStringLiteral("gpu_uuid")).toString().compare(
            QLatin1String(RIECOIN_AUXILIARY_GPU_UUID),Qt::CaseInsensitive)==0 &&
            path.startsWith(QStringLiteral("C:/Gapcoin/stage/"),Qt::CaseInsensitive) &&
            QFileInfo(path).fileName().startsWith(QStringLiteral("riecoin-rlow-e2e")) &&
            command.value(QStringLiteral("positions")).toInt()==524288 &&
            sha.size()==64 &&
            sha256File(path).compare(sha,Qt::CaseInsensitive)==0;
        m_lastCanaryRequest=request;
        const QJsonObject ack{{QStringLiteral("request_id"),request},{QStringLiteral("accepted"),valid},
            {QStringLiteral("stage_limit"),RiecoinCanaryStageControl::limitForAck(stageLimitValid,stageLimit)},
            {QStringLiteral("measured_seconds"),sessionValid?QJsonValue(sessionSeconds):QJsonValue(QJsonValue::Null)},
            {QStringLiteral("watchdog_ms"),RiecoinCanaryStageControl::watchdogForAck(stageLimitValid&&sessionValid,stageLimit,sessionSeconds)},
            {QStringLiteral("sha256"),sha},{QStringLiteral("timestamp_utc"),QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)}};
        if(!appendDurableLine(QDir(m_stateRoot).filePath(QStringLiteral("control/canary-acks.jsonl")),
            QJsonDocument(ack).toJson(QJsonDocument::Compact)+'\n'))return;
        if(!valid){setState(QStringLiteral("CANARY CONTROL REJECTED"),QStringLiteral("#ff6b6b"));return;}
        if(!m_auxCanaryStageControl.queueLimit(stageLimit,sessionSeconds))return;
        m_pendingCanaryStage=path;m_pendingCanarySha=sha;
        m_pendingCanaryBackend=backendPath;m_pendingCanaryBackendSha=backendSha;
        if(m_auxProcess->state()==QProcess::NotRunning)
            startAuxiliaryProof(m_auxBackendPath,m_auxSilverStage,m_auxBaseConfig);
        else {
            const QJsonObject stop{{QStringLiteral("schema"),QStringLiteral("riecoin-graceful-stop-v1")},
                {QStringLiteral("action"),QStringLiteral("drain")},
                {QStringLiteral("backend_pid"),static_cast<qint64>(m_auxProcess->processId())},
                {QStringLiteral("control_token"),m_auxStartedAt},
                {QStringLiteral("request_id"),request}};
            const QByteArray body=QJsonDocument(stop).toJson(QJsonDocument::Compact)+'\n';
            QSaveFile stopFile(m_auxStopPath);
            if(m_auxStopPath.isEmpty() || !stopFile.open(QIODevice::WriteOnly) ||
               stopFile.write(body)!=body.size() || !stopFile.commit()) {
                m_pendingCanaryStage.clear();m_pendingCanarySha.clear();
                m_pendingCanaryBackend.clear();m_pendingCanaryBackendSha.clear();
                m_auxCanaryStageControl.cancelPending();
                setState(QStringLiteral("CANARY HANDOFF FAILED · SILVER UNTOUCHED"),QStringLiteral("#ff6b6b"));
                return;
            }
            m_auxGracefulRequest=request;
            m_auxGracefulMetrics.clear();
            setState(QStringLiteral("GPU lane 2 SILVER · DRAINING STAGE AND POOL ACKS"),QStringLiteral("#7fd8ff"));
        }
    });
    canaryControl->start();
    QStringList externalManifests=qEnvironmentVariable("HORIZON_RIECOIN_EXTERNAL_ATTACHMENTS").split(';',Qt::SkipEmptyParts);
    const auto legacyManifest=qEnvironmentVariable("HORIZON_RIECOIN_EXTERNAL_ATTACHMENT");
    if(!legacyManifest.isEmpty())externalManifests.prepend(legacyManifest);
    // Launchers already share the persistent state root. Observe its canonical
    // manifest when no explicit observer binding was supplied; the observer
    // still verifies executable hashes, process birth, GPU and freshness.
    // Keep the path even before it exists so a later ON can be discovered.
    if(externalManifests.isEmpty() &&
       !qEnvironmentVariableIsSet("HORIZON_RIECOIN_EXTERNAL_ATTACHMENTS") &&
       !qEnvironmentVariableIsSet("HORIZON_RIECOIN_EXTERNAL_ATTACHMENT") &&
       qEnvironmentVariableIsEmpty("HORIZON_RIECOIN_UI_QA_RECEIPT"))
        externalManifests.append(QDir(m_stateRoot).filePath(QStringLiteral("external-attachment.json")));
    externalManifests.removeDuplicates();
    for(int externalSlot=0;externalSlot<externalManifests.size();++externalSlot) {
        const auto externalManifest=externalManifests[externalSlot];
        const auto observer=std::make_shared<RiecoinExternalObserver>(externalManifest);
        m_externalObservers.push_back(observer);
        auto* observerTimer=new QTimer(this);observerTimer->setInterval(250);
        connect(observerTimer,&QTimer::timeout,this,[this,archiveCache,observer,externalManifest,externalSlot]{
            const auto observation=observer->poll();
            m_miningSurface->setExternalObservation(observation,externalManifest);
            m_scienceArchive->archiveService()->setExternalSource(
                observation.identityValid?observation.archiveSourceRoot:QString{},observation.gpuUuid,externalManifest);
            const qint64 now=QDateTime::currentMSecsSinceEpoch();
            if(now-m_externalDiagnosticMs.value(externalManifest)<1000)return;
            m_externalDiagnosticMs[externalManifest]=now;
            const auto visibleMetrics=m_miningSurface->displayedDeviceMetrics(observation.gpuUuid);
            QString screenshot=qEnvironmentVariable("HORIZON_RIECOIN_EXTERNAL_SCREENSHOT");
            if(externalSlot && !screenshot.isEmpty())screenshot+=QStringLiteral(".%1.png").arg(externalSlot);
            bool captured=m_externalScreenshotRun.value(externalManifest)==observation.runId&&!observation.runId.isEmpty();
            if(!screenshot.isEmpty() && !captured && isVisible() && observation.identityValid && observation.telemetryFresh &&
               visibleMetrics.contains("live_c_s_instantaneous")) {
                captured=grab().save(screenshot,"PNG");
                if(captured)m_externalScreenshotRun[externalManifest]=observation.runId;
            }
            QString diagnostic=qEnvironmentVariable("HORIZON_RIECOIN_EXTERNAL_DIAGNOSTICS");
            if(diagnostic.isEmpty())return;
            if(externalSlot)diagnostic+=QStringLiteral(".%1.json").arg(externalSlot);
            QJsonObject values;
            for(const char* key:{"work_id","miner_version","live_c_s_instantaneous","live_c_s_average_5s","live_prp_average_5s","live_c_s_average_window_s","q0_prp_per_s","r","r_emp","r_vector","q0_entered","q0_passed","member_tested","member_prp_passed","accepted","rejected","stale","errors","submitted","target_bits","rate_scope"})
                if(visibleMetrics.contains(QLatin1String(key)))values.insert(QLatin1String(key),visibleMetrics.value(QLatin1String(key)));
            const auto archivePage=m_scienceArchive->archiveService()->snapshot(0);
            const auto visibleConstellations=m_constellationGraph->displayedFrame();
            const QJsonObject receipt{{"schema","horizon-riecoin-external-display-v1"},
                {"observed_utc",QDateTime::fromMSecsSinceEpoch(now,Qt::UTC).toString(Qt::ISODateWithMs)},
                {"run_id",observation.runId},{"backend_pid",observation.backendPid},{"gpu_uuid",observation.gpuUuid},
                {"runtime_sha256",observation.runtimeSha256},{"identity_valid",observation.identityValid},
                {"backend_label",observation.backendLabel},{"backend_sha256",observation.backendSha256},
                {"placement_id",observation.placementId},{"applied_placement",observation.appliedPlacement},
                {"placement_observed_since_utc_ms",observation.placementObservedSinceUtcMs},
                {"promotion_state","N/D"},
                {"run_role",observation.testActive?QStringLiteral("TEST"):observation.runRole},
                {"archive_source_root",observation.archiveSourceRoot},{"archive_central_root",m_stateRoot},
                {"archive_cache",archiveCache},{"archive_index_sources",archivePage.sources},
                {"archive_page_rows",archivePage.rows.size()},{"archive_page_kind",archivePage.query.kind},
                {"archive_indexing",archivePage.indexing},{"archive_error",archivePage.error},
                {"constellation_matched",visibleConstellations.matched},{"constellation_complete",visibleConstellations.complete},
                {"constellation_swaps",qint64(m_constellationGraph->presentationSwaps())},
                {"survival_totals",m_miningSurface->displayedTupleCounts()},
                {"telemetry_fresh",observation.telemetryFresh},{"sample_age_ms",observation.sampleAgeMs},
                {"status",observation.status},{"workspace_visible",isVisible()},{"read_only",true},
                {"miner_started_by_attachment",false},{"synthetic_fixture",!qEnvironmentVariableIsEmpty("HORIZON_RIECOIN_UI_QA_RECEIPT")},
                {"bronze_control",QJsonObject{{"physical_cpu",!m_bronzeDeviceId.isEmpty()},
                    {"cpu_device_id",m_bronzeDeviceId},{"ready",m_bronzeAvailability.ready()},
                    {"checking",m_bronzeAvailability.pending()},
                    {"button_enabled",m_bronze&&m_bronze->isEnabled()},
                    {"button_text",m_bronze?m_bronze->text():QString{}},
                    {"running",m_bronzeProcess->state()!=QProcess::NotRunning}}},
                {"displayed_metrics",values},{"measured_yield",observation.measuredYield.json()},
                {"screenshot_saved",captured},{"screenshot",screenshot}};
            QSaveFile output(diagnostic);const auto bytes=QJsonDocument(receipt).toJson(QJsonDocument::Compact)+'\n';
            if(output.open(QIODevice::WriteOnly) && output.write(bytes)==bytes.size())output.commit();
        });
        observerTimer->start();
    }
    connect(m_auxProcess, &QProcess::errorOccurred, this,
            [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart || m_auxTerminalPersisted) return;
        m_auxTerminalPersisted = true;
        m_miningSurface->setDeviceRunning(m_auxGpuUuid, false);
        setState(QStringLiteral("GPU lane 2 BACKEND START ERROR"), QStringLiteral("#ff6b6b"));
    });
    connect(m_process, &QProcess::errorOccurred, this,
            [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart || m_terminalPersisted) return;
        m_terminalPersisted = true;
        const QString detail = QStringLiteral("QProcess failed to start: %1")
                                   .arg(m_process->errorString());
        persistTerminalReceipt({}, detail, -1, false, QStringLiteral("error"));
        refreshArchive();
        setState(QStringLiteral("BACKEND START ERROR · JOURNALED"), QStringLiteral("#ff6b6b"));
        m_start->setEnabled(false);
    });
        connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit,
            this, [this] {
                m_closing=true;
                if (m_bronzeProcess->state() != QProcess::NotRunning)
                    requestBronzeStop();
                persistActiveInterruption();
            });
    QTimer::singleShot(0, this, [this] {
        recoverInterruptedIntent();
        discoverGpus();
        refreshArchive();
    });
    if (qEnvironmentVariableIntValue("HORIZON_RIECOIN_AUTOSTART_OFFLINE") == 1 &&
        qEnvironmentVariableIsEmpty("HORIZON_RIECOIN_UI_QA_RECEIPT")) {
        QTimer::singleShot(1200, this, [this] {
            if (m_start->isEnabled() && m_process->state() == QProcess::NotRunning)
                m_start->click();
        });
    }
    const QString qaReceiptPath = qEnvironmentVariable("HORIZON_RIECOIN_UI_QA_RECEIPT");
    if (!qaReceiptPath.isEmpty()) {
        const bool hardwareQa=qEnvironmentVariableIntValue("HORIZON_RIECOIN_UI_QA_HARDWARE")==1;
        const QString qaScreenshotPath = qEnvironmentVariable("HORIZON_RIECOIN_UI_QA_SCREENSHOT");
        QTimer::singleShot(900, this, [this, qaReceiptPath, qaScreenshotPath, hardwareQa] {
            refreshArchive();
            m_tabs->setCurrentIndex(4);
            resize(qEnvironmentVariableIntValue("HORIZON_RIECOIN_UI_QA_WIDTH")>0?qEnvironmentVariableIntValue("HORIZON_RIECOIN_UI_QA_WIDTH"):1180,
                   qEnvironmentVariableIntValue("HORIZON_RIECOIN_UI_QA_HEIGHT")>0?qEnvironmentVariableIntValue("HORIZON_RIECOIN_UI_QA_HEIGHT"):700);
            ensurePolished();
            layout()->activate();
            QJsonArray tabNames;
            const QStringList expectedTabs{
                QStringLiteral("MINING"), QStringLiteral("CONFIG"), QStringLiteral("POOL"),
                QStringLiteral("RIECOIN SCIENCE"), QStringLiteral("ARCHIVE"), QStringLiteral("VANITY")};
            bool tabsPass = m_tabs->count() == expectedTabs.size();
            for (int index = 0; index < m_tabs->count(); ++index) {
                tabNames.append(m_tabs->tabText(index));
                tabsPass = tabsPass && index < expectedTabs.size() &&
                           m_tabs->tabText(index) == expectedTabs.at(index);
            }
            const QString archiveText = m_resultArchive->diagnosticText();
            const bool archivePass = archiveText.size() <= 512 * 1024 &&
                archiveText.contains(QStringLiteral("INDEXED EXACT RESULTS 2")) &&
                archiveText.contains(QStringLiteral("factor=17")) &&
                archiveText.contains(QStringLiteral("factor=29"));
            const bool fixtureReady = m_start->isEnabled() &&
                (m_start->text() == QStringLiteral("GPU SILVER · START") ||
                 m_start->text() == QStringLiteral("START GPU lane 1 · EXACT NETWORK-BATCH FIXTURE"));
            const bool locked = !m_start->isEnabled() &&
                (m_start->text() == QStringLiteral("GPU SILVER · LOCKED") ||
                 m_start->text() == QStringLiteral("CUDA LOCKED · ARCHIVE GATE"));
            const bool startSafe = m_process->state() == QProcess::NotRunning &&
                                   (fixtureReady || locked);
            const bool localizedRatePass = localizedReal(QStringLiteral("123456.75"),2)==QStringLiteral("123,456.75") &&
                localizedInteger(QStringLiteral("123456"))==QStringLiteral("123,456");
            bool inventoryPass=false;
            if(hardwareQa){
                FrontierResourceTelemetrySnapshot snapshot;
                snapshot.valid=true;snapshot.observedUtc=QDateTime::currentDateTimeUtc();
                for(int i=0;i<4;++i){
                    FrontierResourceDevice device;
                    device.deviceId=QStringLiteral("fixture-%1-%2").arg(i<2?QStringLiteral("cpu"):QStringLiteral("gpu")).arg(i);
                    device.kind=i<2?QStringLiteral("CPU"):QStringLiteral("GPU");
                    device.name=QStringLiteral("SYNTHETIC %1 %2 · UI TEST").arg(device.kind).arg(i);
                    device.utilizationPercent=i<2?23.:92.;
                    device.memoryUsedBytes=QStringLiteral("1073741824");device.memoryTotalBytes=QStringLiteral("12884901888");
                    if(i>=2){device.powerWatts=230.;device.powerLimitWatts=350.;device.temperatureC=80.;}
                    snapshot.devices.append(device);
                }
                snapshot.devices.append(snapshot.devices.back()); // Duplicate identity must not add a card.
                setResourceTelemetry(snapshot);
                if(qEnvironmentVariableIntValue("HORIZON_RIECOIN_UI_QA_EXTERNAL")==1) {
                    RiecoinExternalObservation fixture;
                    fixture.configured=fixture.identityValid=fixture.telemetryFresh=true;
                    fixture.gpuUuid=snapshot.devices[3].deviceId;fixture.runId=QStringLiteral("SYNTHETIC UI ATTACHMENT / NO PROCESS");
                    fixture.runtimeSha256=QString(64,'0');fixture.sampleAgeMs=200;
                    fixture.runtimeLabel=QStringLiteral("R189-FIXTURE");
                    fixture.status=QStringLiteral("SYNTHETIC EXTERNAL / READ ONLY");
                    fixture.metrics={{"work_id","SYNTHETIC UI TEST / NO MINING"},{"live_c_s_instantaneous","523456"},
                        {"q0_prp_per_s","654321"},{"target_bits","1154"}};
                    if(qEnvironmentVariableIntValue("HORIZON_RIECOIN_UI_QA_YIELD")==1) {
                        RiecoinMeasuredYield measured;measured.bind("SYNTHETIC DISPLAY FIXTURE / NO MINING",1000);
                        for(int i=0;i<180;++i){
                            const quint64 tick=1000+i*1000;measured.source(true,true,tick);
                            QJsonObject proof{{"phase","share_proof_admitted"},{"event_tick_ms",qint64(tick)},
                                {"prime_count",5+i%3},{"work_id","synthetic"},{"template_id","fixture"},
                                {"nonce_v1_uint256_hex",QString::number(i,16).rightJustified(64,'0')},
                                {"proof_scope","individual_gmp32_min5_with_holes_not_stage_coverage"}};
                            proof.insert("science_qualified",true);
                            proof.insert("science_scope","gmp64_extended_tuple_not_certificate");
                            proof.insert("science_length",i%3==2?7+(i/3)%3:0);
                            measured.consume(proof,tick);auto sent=proof;sent.insert("phase","share_submitted");measured.consume(sent,tick);
                            fixture.measuredYield=measured.snapshot(tick);m_miningSurface->setExternalObservation(fixture);
                        }
                        fixture.metrics.insert("r_vector","[23.752,18.652,3.251,2.542,1.711,1.221,1.050]");
                        fixture.metrics.insert("q0_entered","237520");fixture.metrics.insert("q0_passed","10000");
                        fixture.metrics.insert("member_tested","[186520,32510,25420,17110,12210,10500]");
                        fixture.metrics.insert("member_prp_passed","[10000,10000,10000,10000,10000,10000]");
                    }
                    m_miningSurface->setExternalObservation(fixture);
                }
                inventoryPass=m_miningSurface->inventoryCount()==4 && m_miningSurface->inventoryIds().removeDuplicates()==0;
                for(int i=2;i<4;++i){
                    const QString uuid=snapshot.devices[i].deviceId;
                    m_miningSurface->setDeviceIdentity(uuid,QStringLiteral("SYNTHETIC UI QA"),QString(64,'0'),QStringLiteral("fixture"));
                    m_miningSurface->setLiveMetricsForGpu(uuid,{{QStringLiteral("e2e_c_s"),QStringLiteral("1234567.8")},
                        {QStringLiteral("q0_candidates_per_s"),QStringLiteral("1234567.8")},
                        {QStringLiteral("r"),QStringLiteral("20.051")},{QStringLiteral("target_bits"),QStringLiteral("1128")}});
                    // No process is marked ON and no network result is manufactured.
                }
                snapshot.devices.clear();setResourceTelemetry(snapshot);
                inventoryPass=inventoryPass&&m_miningSurface->inventoryCount()==0;
                for(int i=0;i<4;++i){
                    FrontierResourceDevice d;d.deviceId=QStringLiteral("fixture-%1-%2").arg(i<2?QStringLiteral("cpu"):QStringLiteral("gpu")).arg(i);
                    d.kind=i<2?QStringLiteral("CPU"):QStringLiteral("GPU");d.name=QStringLiteral("SYNTHETIC %1 %2 · NO MINING").arg(d.kind).arg(i);
                    d.utilizationPercent=0.;snapshot.devices.append(d);
                }
                setResourceTelemetry(snapshot);
            }
            m_tabs->setCurrentIndex(0);
            bool interactionPass=true;
            if(hardwareQa){
                const qreal before=m_miningSurface->cardScroll();
                const QPointF begin(180,RiecoinCardLayout::CardTop+70),end(420,RiecoinCardLayout::CardTop+70);
                QMouseEvent press(QEvent::MouseButtonPress,begin,begin,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
                QMouseEvent move(QEvent::MouseMove,end,end,Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
                QMouseEvent release(QEvent::MouseButtonRelease,end,end,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
                QCoreApplication::sendEvent(m_miningSurface,&press);QCoreApplication::sendEvent(m_miningSurface,&move);
                QCoreApplication::sendEvent(m_miningSurface,&release);
                interactionPass=before>0&&m_miningSurface->cardScroll()<before;
                for(const auto& name:{"riecoinGraphCurrentRun","riecoinGraphFullHistory","riecoinGraphSurvival","riecoinGraphConstellations"}){
                    auto* button=m_miningSurface->findChild<QPushButton*>(QString::fromLatin1(name));
                    interactionPass=interactionPass&&button&&button->parentWidget()==m_miningSurface
                        &&button->y()>=RiecoinCardLayout::GraphTop&&button->height()<=21;
                }
                interactionPass=interactionPass&&!m_gpu->isVisibleTo(m_tabs->widget(0));
                auto* constellation=m_miningSurface->findChild<QPushButton*>(QStringLiteral("riecoinGraphConstellations"));
                constellation->click();
                auto* axis=m_constellationGraph->findChild<QComboBox*>(QStringLiteral("riecoinDensityAxis"));
                axis->setCurrentIndex(1);
                auto* ranges=m_miningSurface->findChild<QWidget*>(QStringLiteral("riecoinTimeRanges"));
                m_constellationGraph->layout()->activate();
                interactionPass=interactionPass&&ranges&&ranges->isVisibleTo(m_miningSurface)
                    &&ranges->size()==QSize(227,41);
                for(const auto& name:{"riecoinTimeControl","riecoinSequenceControl","riecoinResetControl"}) {
                    auto* button=m_miningSurface->findChild<QPushButton*>(QString::fromLatin1(name));
                    const QSize expected=QString::fromLatin1(name)==QStringLiteral("riecoinResetControl")?QSize(72,21):QSize(56,19);
                    interactionPass=interactionPass&&button&&button->size()==expected;
                    const QRectF referenceGraph=HorizonGraphControls::miningPanel(
                        m_miningSurface->width(),m_miningSurface->height(),RiecoinCardLayout::GraphTop);
                    const QRect expectedRect=QString::fromLatin1(name)==QStringLiteral("riecoinResetControl")
                        ?HorizonGraphControls::reset(referenceGraph).toRect():HorizonGraphControls::axis(referenceGraph,
                            QString::fromLatin1(name)==QStringLiteral("riecoinTimeControl")?0:1).toRect();
                    interactionPass=interactionPass&&button&&button->geometry()==expectedRect;
                }
                if(auto* canvas=m_constellationGraph->findChild<QWidget*>(QStringLiteral("riecoinDensityCanvas")))
                    interactionPass=interactionPass&&m_constellationGraph->rect().contains(canvas->geometry());
                if(!qaScreenshotPath.isEmpty()) {
                    grab().save(qaScreenshotPath+QStringLiteral(".time.png"),"PNG");
                    const QRect graph=HorizonGraphControls::miningPanel(
                        m_miningSurface->width(),m_miningSurface->height(),RiecoinCardLayout::GraphTop).toRect();
                    m_miningSurface->grab(graph).save(qaScreenshotPath+QStringLiteral(".riecoin-graph.png"),"PNG");
                    m_tabs->setCurrentIndex(3);layout()->activate();
                    if(auto* scienceAxis=m_scienceArchive->findChild<QComboBox*>(QStringLiteral("riecoinDensityAxis")))
                        scienceAxis->setCurrentIndex(1);
                    grab().save(qaScreenshotPath+QStringLiteral(".science.png"),"PNG");
                    m_tabs->setCurrentIndex(0);
                    if(qEnvironmentVariableIntValue("HORIZON_RIECOIN_UI_QA_YIELD")==1) {
                        if(auto* yield=m_miningSurface->findChild<QPushButton*>(QStringLiteral("riecoinGraphYield")))yield->click();
                        layout()->activate();grab().save(qaScreenshotPath+QStringLiteral(".yield.png"),"PNG");
                    }
                }
                m_miningSurface->findChild<QPushButton*>(QStringLiteral("riecoinGraphSurvival"))->click();
            }
            bool screenshotSaved = qaScreenshotPath.isEmpty();
            if (!qaScreenshotPath.isEmpty()) {
                const QFileInfo screenshotInfo(qaScreenshotPath);
                QDir().mkpath(screenshotInfo.absolutePath());
                QPixmap image(size());
                image.fill(QColor(QStringLiteral("#02131a")));
                render(&image);
                screenshotSaved = image.save(qaScreenshotPath, "PNG");
            }
            const bool pass=tabsPass&&(hardwareQa?inventoryPass:archivePass)&&interactionPass&&startSafe&&localizedRatePass&&screenshotSaved;
            const QJsonObject receipt{
                {QStringLiteral("schema"),hardwareQa?QStringLiteral("horizon-hardware-ui-gate-v1"):QStringLiteral("riecoin-ui-offscreen-gate-v1")},
                {QStringLiteral("hardware_inventory_pass"),inventoryPass},
                {QStringLiteral("external_fixture_only"),qEnvironmentVariableIntValue("HORIZON_RIECOIN_UI_QA_EXTERNAL")==1},
                {QStringLiteral("shared_graph_interactions_pass"),interactionPass},
                {QStringLiteral("archive_test_in_scope"),!hardwareQa},
                {QStringLiteral("verdict"), pass ? QStringLiteral("PASS") : QStringLiteral("FAIL")},
                {QStringLiteral("workspace_object"), objectName()},
                {QStringLiteral("tabs"), tabNames},
                {QStringLiteral("tabs_pass"), tabsPass},
                {QStringLiteral("archive_pass"), archivePass},
                {QStringLiteral("archive_characters"), archiveText.size()},
                {QStringLiteral("cuda_button_locked"), locked},
                {QStringLiteral("fixture_button_ready"), fixtureReady},
                {QStringLiteral("start_control_safe"), startSafe},
                {QStringLiteral("localized_rate_pass"), localizedRatePass},
                {QStringLiteral("candidates_per_second_display"), m_miningSurface->candidatesPerSecondText()},
                {QStringLiteral("positions_per_second_display"), m_miningSurface->positionsPerSecondText()},
                {QStringLiteral("backend_process_started"), false},
                {QStringLiteral("screenshot_saved"), screenshotSaved},
                {QStringLiteral("screenshot"), qaScreenshotPath},
                {QStringLiteral("state_root"), QFileInfo(m_journalPath).absolutePath()}
            };
            const QByteArray encoded = QJsonDocument(receipt).toJson(QJsonDocument::Compact) + '\n';
            QSaveFile receiptFile(qaReceiptPath);
            const bool receiptSaved = receiptFile.open(QIODevice::WriteOnly) &&
                receiptFile.write(encoded) == encoded.size() && receiptFile.commit();
            QCoreApplication::exit(pass && receiptSaved ? 0 : 7);
        });
    }
}

RiecoinCudaWorkspace::~RiecoinCudaWorkspace()
{
    m_closing=true;
    if (m_bronzeProcess && m_bronzeProcess->state() != QProcess::NotRunning)
        requestBronzeStop();
    persistActiveInterruption();
}

void RiecoinCudaWorkspace::setState(const QString& text, const QString& color)
{
    m_state->setText(QStringLiteral("STATE  %1").arg(text));
    m_state->setStyleSheet(QStringLiteral(
        "font:700 15px monospace;color:%1;background:#041820;"
        "border:1px solid %1;border-radius:8px;padding:10px;").arg(color));
    m_miningSurface->setStateText(text, QColor(color));
}

QSet<QString> RiecoinCudaWorkspace::telemetryActiveDeviceIds() const
{ return m_miningSurface->telemetryActiveDeviceIds(); }

void RiecoinCudaWorkspace::setResourceTelemetry(
    const FrontierResourceTelemetrySnapshot& snapshot)
{
    m_miningSurface->setResourceInventory(snapshot);
    if(!snapshot.valid||snapshot.stale)return;
    for(const FrontierResourceDevice& device:snapshot.devices){
        if (m_bronzeDeviceId.isEmpty() &&
            (device.kind.compare(QStringLiteral("CPU"), Qt::CaseInsensitive) == 0 ||
             device.deviceId.startsWith(QStringLiteral("CPU"), Qt::CaseInsensitive))) {
            m_bronzeDeviceId = device.deviceId;
            m_bronzeDeviceName = device.name;
        }
        bool bytesOk = false;
        if(!telemetryActiveDeviceIds().contains(device.deviceId.toUpper()))continue;
        const double bytes = QLocale::c().toDouble(device.memoryUsedBytes, &bytesOk);
        const QString memoryMiB = bytesOk
            ? QString::number(bytes / 1048576.0, 'f', 0) + QStringLiteral(" MiB")
            : QStringLiteral("—");
        const QString utilization = device.utilizationPercent
            ? QString::number(*device.utilizationPercent, 'f', 0) : QStringLiteral("—");
        const QString power = device.powerWatts
            ? QString::number(*device.powerWatts, 'f', 0) : QStringLiteral("—");
        const QString temperature = device.temperatureC
            ? QString::number(*device.temperatureC, 'f', 0) : QStringLiteral("—");
        const QString throttle = device.throttleTelemetryAuthoritative
            ? device.throttleClass : QStringLiteral("UNKNOWN");
        m_miningSurface->setHardwareTelemetryForGpu(
            device.deviceId, utilization, memoryMiB, power, temperature,
            QStringLiteral("—"), QStringLiteral("—"), throttle);
        m_miningSurface->setResourceLimits(device);
    }
}

void RiecoinCudaWorkspace::discoverGpus()
{
    if (m_process->state() != QProcess::NotRunning) return;
    m_gpu->clear();
    QProcess probe;
    probe.start(QStringLiteral("nvidia-smi"),
                {QStringLiteral("--query-gpu=index,name,uuid,pci.bus_id"),
                  QStringLiteral("--format=csv,noheader")});
    const bool nvidiaInventory = probe.waitForFinished(2500) && probe.exitCode() == 0;
    const auto rows = nvidiaInventory
        ? QString::fromUtf8(probe.readAllStandardOutput()).split('\n', Qt::SkipEmptyParts)
        : QStringList();
    for (const QString& row : rows) {
        const QStringList fields = row.split(QLatin1Char(','));
        if (fields.size() != 4) continue;
        bool indexValid = false;
        const int index = fields[0].trimmed().toInt(&indexValid);
        const QString name = fields[1].trimmed();
        const QString uuid = fields[2].trimmed();
        const QString pci = fields[3].trimmed();
        if(!indexValid||uuid.isEmpty())continue;
        FrontierResourceDevice detected;
        detected.deviceId=uuid;detected.name=name;detected.kind=QStringLiteral("GPU");
        m_miningSurface->registerDevice(detected);
        QVariantMap identity;
        identity.insert(QStringLiteral("uuid"), uuid);
        identity.insert(QStringLiteral("pci"), pci);
        identity.insert(QStringLiteral("index"), index);
        identity.insert(QStringLiteral("mining_authorized"),isAuthorizedRiecoinGpu(uuid,pci));
        m_gpu->addItem(QStringLiteral("%1 · %2 · %3").arg(name,uuid,pci),identity);
        if(!isAuthorizedRiecoinGpu(uuid,pci)){
            m_gpu->setItemData(m_gpu->count()-1,QStringLiteral("Detected; no configured Riecoin engine binding."),Qt::ToolTipRole);
            if(auto* model=qobject_cast<QStandardItemModel*>(m_gpu->model()))model->item(m_gpu->count()-1)->setEnabled(false);
        }
    }
    if (m_gpu->count() == 0) {
        setState(QStringLiteral("GPU INVENTORY ERROR"), QStringLiteral("#ff6b6b"));
        m_start->setEnabled(false);
        return;
    }
    const QString configured = qEnvironmentVariable("HORIZON_RIECOIN_NETWORK_BACKEND");
    const QString executable = configured.isEmpty()
        ? QDir(m_applicationDirectory).filePath(
              QStringLiteral("backend/riecoin-network-backend.exe"))
        : configured;
    const QString stageConfigured = qEnvironmentVariable("HORIZON_RIECOIN_NETWORK_STAGE");
    const QString stageExecutable = stageConfigured.isEmpty()
        ? QDir(m_applicationDirectory).filePath(
              QStringLiteral("backend/riecoin-cuda-network-batch.exe"))
        : stageConfigured;
    const QString poolConfigPath=qEnvironmentVariable("HORIZON_RIECOIN_POOL_CONFIG", QDir(m_applicationDirectory).filePath(QStringLiteral("riecoin-pool.json")));
    QJsonObject poolConfig;
    QString credentialPath;
    const bool poolReady=loadRiecoinPoolConfig(poolConfigPath,poolConfig,credentialPath);
    const bool backendReady = QFileInfo(executable).isExecutable() &&
                               QFileInfo(stageExecutable).isExecutable() &&
        sha256File(executable).compare(QLatin1String(RIECOIN_SILVER_BACKEND_SHA256),
                                      Qt::CaseInsensitive) == 0 &&
        sha256File(stageExecutable).compare(QLatin1String(RIECOIN_SILVER_STAGE_SHA256),
                                            Qt::CaseInsensitive) == 0;
    int configuredDevices=0;
    for(int i=0;i<m_gpu->count();++i)
        if(m_gpu->itemData(i).toMap().value(QStringLiteral("mining_authorized")).toBool())++configuredDevices;
    const bool runnable=configuredDevices>0&&backendReady&&poolReady;
    m_start->setEnabled(runnable);
    m_start->setText(runnable
        ? QStringLiteral("GPU SILVER · START")
        : QStringLiteral("GPU SILVER · LOCKED"));
    refreshBronzeAvailability();
    if (runnable) {
        setState(QStringLiteral("READY · %1 GPU · ARCHIVE EXACT").arg(configuredDevices), QStringLiteral("#69efc5"));
        if (qEnvironmentVariableIntValue("HORIZON_RIECOIN_AUTOSTART_OFFLINE") == 1 &&
            m_process->state() == QProcess::NotRunning &&
            m_auxProcess->state() == QProcess::NotRunning) {
            QTimer::singleShot(0, this, [this] {
                if (m_process->state() == QProcess::NotRunning &&
                    m_auxProcess->state() == QProcess::NotRunning)
                    startClosedProof();
            });
        }
    } else if (m_gpu->count() == 0) {
        setState(QStringLiteral("NO CUDA GPU DETECTED"), QStringLiteral("#ffad4a"));
    } else if (backendReady && !poolReady) {
        setState(QStringLiteral("RIECOIN CREDENTIALS REQUIRED"),QStringLiteral("#ffad4a"));
    } else {
        setState(QStringLiteral("BACKEND MISSING · CUDA LOCKED"), QStringLiteral("#ffad4a"));
    }
}

void RiecoinCudaWorkspace::refreshBronzeAvailability()
{
    if (!m_bronze) return;
    if (m_bronzeProcess->state() != QProcess::NotRunning) {
        m_bronze->setEnabled(!m_bronzeStopping);
        m_bronze->setText(m_bronzeStopping
            ? QStringLiteral("CPU NATIVE · DRAINING")
            : QStringLiteral("CPU NATIVE · STOP"));
        return;
    }
    QString executable, expectedSha;
    const bool valid = HorizonNativeCpuPayload(m_applicationDirectory, executable, expectedSha);
    const auto cpuProfile = riecoin_profiles::Store::instance().cpuLaunch(m_bronzeDeviceId); // tab 02: the processor's profile
    const auto configPath = cpuProfile.poolConfig.isEmpty() ? qEnvironmentVariable("HORIZON_RIECOIN_POOL_CONFIG") : cpuProfile.poolConfig;
    if (valid) {
        m_bronzeAvailability.refresh(
            [executable, expectedSha, configPath](const RiecoinAvailability::CheckHash& check) {
                QJsonObject config;
                QString credential;
                return loadRiecoinPoolConfig(configPath, config, credential)
                    && check(executable, expectedSha);
            }, QDateTime::currentMSecsSinceEpoch());
    }
    const bool ready = valid
        && m_bronzeAvailability.canAttemptStart(!m_bronzeDeviceId.isEmpty());
    m_miningSurface->setCpuEngineAvailability(
        m_bronzeDeviceId, ready, valid && m_bronzeAvailability.pending());
    m_bronze->setEnabled(ready);
    m_bronze->setText(ready
        ? QStringLiteral("CPU NATIVE · START")
        : QStringLiteral("CPU NATIVE · LOCKED"));
    m_bronze->setToolTip(QStringLiteral(
        "One Horizon CPU engine; CPU/OS ISA admission, owned lifecycle and exact payload identity."));
}

void RiecoinCudaWorkspace::toggleBronzeProof()
{
    if (m_bronzeProcess->state() == QProcess::NotRunning)
        startBronzeProof();
    else
        requestBronzeStop();
}

void RiecoinCudaWorkspace::startBronzeProof()
{
    if (m_bronzeProcess->state() != QProcess::NotRunning ||
        m_bronzeDeviceId.isEmpty()) return;
    if(QFileInfo::exists(QDir(m_applicationDirectory).filePath("native-cpu/package.json"))) {
        QString exe,sha;QJsonObject config;QString credential;
        const auto cpuProfile=riecoin_profiles::Store::instance().cpuLaunch(m_bronzeDeviceId); // tab 02: the processor's profile
        const auto configPath=cpuProfile.poolConfig.isEmpty()?qEnvironmentVariable("HORIZON_RIECOIN_POOL_CONFIG"):cpuProfile.poolConfig;
        if(!HorizonNativeCpuPayload(m_applicationDirectory,exe,sha)||sha256File(exe).compare(sha,Qt::CaseInsensitive)!=0||!loadRiecoinPoolConfig(configPath,config,credential)) {
            setState(QStringLiteral("CPU NATIVE · CONFIG/IDENTITY ERROR"),QStringLiteral("#ff6b6b"));return;
        }
        m_bronzeLineBuffer.clear();
        m_bronzeSolo=false;m_bronzeStopping=false;m_bronzeStartedAt=QString::number(QDateTime::currentMSecsSinceEpoch());
        m_bronzeLiveState=QDir(m_stateRoot).filePath("devices/cpu-native/release-"+m_bronzeStartedAt);
        if(!QDir().mkpath(m_bronzeLiveState))return;
#ifdef Q_OS_WIN
        m_bronzeProcess->setProgram(QDir(m_applicationDirectory).filePath("python/python.exe"));
#else
        m_bronzeProcess->setProgram(QStringLiteral("python3"));
#endif
        m_bronzeProcess->setArguments({QDir(m_applicationDirectory).filePath("riecoin-native-control.py"),"--live","--config",configPath,"--live-state",m_bronzeLiveState,"--control-token",m_bronzeStartedAt,"--attachment",qEnvironmentVariable("HORIZON_RIECOIN_NATIVE_ATTACHMENT"),"--threads",QString::number(cpuProfile.threads>0?std::min(cpuProfile.threads,std::max(1,QThread::idealThreadCount())):std::max(1,QThread::idealThreadCount()/2))});
        m_bronzeProcess->setProcessEnvironment(QProcessEnvironment::systemEnvironment());
        m_bronzeProcess->start();setState(QStringLiteral("CPU NATIVE · STARTING"),QStringLiteral("#7fd8ff"));return;
    }
    // A missing native package is an integrity error, never another CPU engine.
    setState(QStringLiteral("CPU NATIVE · PAYLOAD MISSING"), QStringLiteral("#ff6b6b"));
}


void RiecoinCudaWorkspace::requestBronzeStop()
{
    if (m_bronzeProcess->state() == QProcess::NotRunning || m_bronzeStopping) return;
    const auto stop=RiecoinSoloUi::stopRequest(m_bronzeProcess->processId(),m_bronzeStartedAt);
    const QByteArray body = QJsonDocument(stop).toJson(QJsonDocument::Compact) + '\n';
    QSaveFile file(QDir(m_bronzeLiveState).filePath(QStringLiteral("stop-request.json")));
    if (!file.open(QIODevice::WriteOnly) || file.write(body) != body.size() ||
        !file.commit()) {
        setState(QStringLiteral("CPU BRONZE · STOP REQUEST ERROR"),
                 QStringLiteral("#ff6b6b"));
        return;
    }
    m_bronzeStopping = true;
    m_miningSurface->setControlState(m_bronzeDeviceId,QStringLiteral("STOPPING"));
    refreshBronzeAvailability();
    setState(m_bronzeSolo?QStringLiteral("CPU SOLO · DRAINING"):QStringLiteral("CPU BRONZE · DRAINING"), QStringLiteral("#7fd8ff"));
}

void RiecoinCudaWorkspace::finishBronzeProof(int exitCode, bool crashed)
{
    m_miningSurface->setControlState(m_bronzeDeviceId,QString{});
    m_miningSurface->setDeviceRunning(m_bronzeDeviceId, false);
    m_bronzeStopping = false;
    refreshBronzeAvailability();
    if (exitCode == 0 && !crashed)
        setState(m_bronzeSolo?QStringLiteral("CPU SOLO · STOPPED CLEANLY"):QStringLiteral("CPU BRONZE · STOPPED CLEANLY"), QStringLiteral("#69efc5"));
    else
        setState(m_bronzeSolo?QStringLiteral("CPU SOLO · FAIL CLOSED / CHECK JOURNAL"):QStringLiteral("CPU BRONZE · BACKEND ERROR"), QStringLiteral("#ff6b6b"));
    refreshArchive();
}

void RiecoinCudaWorkspace::recoverInterruptedIntent()
{
    QFile intent(m_inflightPath);
    if (!intent.exists()) return;
    if (!intent.open(QIODevice::ReadOnly)) {
        setState(QStringLiteral("INFLIGHT RECOVERY ERROR"), QStringLiteral("#ff6b6b"));
        return;
    }
    constexpr qint64 maximumIntentBytes = 64 * 1024;
    const QByteArray encoded = intent.read(maximumIntentBytes + 1);
    if (encoded.size() > maximumIntentBytes) {
        setState(QStringLiteral("INFLIGHT INTENT OVERSIZED"), QStringLiteral("#ff6b6b"));
        return;
    }
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(encoded, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        setState(QStringLiteral("INFLIGHT INTENT CORRUPT"), QStringLiteral("#ff6b6b"));
        return;
    }
    const QJsonObject record = document.object();
    if (record.value(QStringLiteral("schema")).toString() !=
        QLatin1String("horizon-riecoin-inflight-v1")) {
        setState(QStringLiteral("INFLIGHT SCHEMA UNKNOWN"), QStringLiteral("#ff6b6b"));
        return;
    }
    m_activeWorkMaterial = record.value(QStringLiteral("work_material")).toString();
    m_activeGpuUuid = record.value(QStringLiteral("gpu_uuid")).toString();
    m_activeRuntimePath = record.value(QStringLiteral("runtime_path")).toString();
    m_activeStartedAt = record.value(QStringLiteral("started_at_utc")).toString();
    const bool recovered = persistTerminalReceipt(
        {}, QStringLiteral("Recovered an unfinished Riecoin run after Horizon restart."),
        -1, false, QStringLiteral("interrupted"));
    if (recovered) {
        clearInflightIntent();
        setState(QStringLiteral("INTERRUPTED RUN RECOVERED"), QStringLiteral("#ffad4a"));
    } else {
        setState(QStringLiteral("INTERRUPTION ARCHIVE ERROR"), QStringLiteral("#ff6b6b"));
    }
}

void RiecoinCudaWorkspace::refreshArchive()
{
    // Archive history has no authority to update live card metrics or their age.
    // In particular a prior GPU/run/canary receipt must never become live data.
    if (m_scienceArchive) m_scienceArchive->refresh();
    if (m_resultArchive) m_resultArchive->refresh();
}

void RiecoinCudaWorkspace::startClosedProof()
{
    if(qEnvironmentVariableIntValue("HORIZON_PORTABLE_RELEASE")==1) {
        const auto identity=m_gpu->currentData().toMap();
        const QString uuid=identity.value(QStringLiteral("uuid")).toString();
        if(!uuid.isEmpty() && m_miningSurface->deviceControl)
            m_miningSurface->deviceControl(uuid,false,false);
        return;
    }
    if(!qEnvironmentVariableIsEmpty("HORIZON_RIECOIN_UI_QA_RECEIPT"))return;
    for(const auto& observer:m_externalObservers)
        if(observer->poll().identityValid) {
            setState(QStringLiteral("EXTERNAL RIECOIN BACKEND · NO DUPLICATE GPU LAUNCH"),QStringLiteral("#7fd8ff"));
            return;
        }
    if (m_process->state() != QProcess::NotRunning ||
        m_auxProcess->state() != QProcess::NotRunning) return;
    const QString configured = qEnvironmentVariable("HORIZON_RIECOIN_NETWORK_BACKEND");
    const QString executable = configured.isEmpty()
        ? QDir(m_applicationDirectory).filePath(
              QStringLiteral("backend/riecoin-network-backend.exe"))
        : configured;
    const QString stageConfigured = qEnvironmentVariable("HORIZON_RIECOIN_NETWORK_STAGE");
    const QString stageExecutable = stageConfigured.isEmpty()
        ? QDir(m_applicationDirectory).filePath(
              QStringLiteral("backend/riecoin-cuda-network-batch.exe"))
        : stageConfigured;
    const QString baseConfigPath = qEnvironmentVariable("HORIZON_RIECOIN_POOL_CONFIG", QDir(m_applicationDirectory).filePath(QStringLiteral("riecoin-pool.json")));
    if (!QFileInfo(executable).isExecutable() ||
        !QFileInfo(stageExecutable).isExecutable() || !QFileInfo(baseConfigPath).isFile() ||
        sha256File(executable).compare(QLatin1String(RIECOIN_SILVER_BACKEND_SHA256),
                                      Qt::CaseInsensitive) != 0 ||
        sha256File(stageExecutable).compare(QLatin1String(RIECOIN_SILVER_STAGE_SHA256),
                                            Qt::CaseInsensitive) != 0) {
        setState(QStringLiteral("SILVER IDENTITY MISMATCH"), QStringLiteral("#ff6b6b"));
        m_receipt->setPlainText(QStringLiteral(
            "Missing or unpinned Silver backend, CUDA stage, or pool config."));
        return;
    }
    QJsonObject baseConfig;
    QString credentialPath;
    if(!loadRiecoinPoolConfig(baseConfigPath,baseConfig,credentialPath)){
        setState(QStringLiteral("RIECOIN CREDENTIALS REQUIRED"),QStringLiteral("#ffad4a"));
        return;
    }
    int primaryIndex = -1;
    int auxiliaryIndex = -1;
    for (int index = 0; index < m_gpu->count(); ++index) {
        const QString candidateUuid = m_gpu->itemData(index).toMap()
                                          .value(QStringLiteral("uuid")).toString();
        if (candidateUuid.compare(QLatin1String(RIECOIN_AUTHORIZED_GPU_UUID),
                                  Qt::CaseInsensitive) == 0) primaryIndex = index;
        if (candidateUuid.compare(QLatin1String(RIECOIN_AUXILIARY_GPU_UUID),
                                  Qt::CaseInsensitive) == 0) auxiliaryIndex = index;
    }
    if (primaryIndex < 0 || auxiliaryIndex < 0) {
        setState(QStringLiteral("AUTHORIZED GPU PAIR INCOMPLETE"), QStringLiteral("#ff6b6b"));
        return;
    }
    if (qEnvironmentVariableIntValue("HORIZON_RIECOIN_3090_ONLY") == 1) {
        m_gpu->setCurrentIndex(auxiliaryIndex);
        m_start->setEnabled(false);
        setState(QStringLiteral("GPU lane 2 ONLY · CONNECTING TO STELO"), QStringLiteral("#ffad4a"));
        startAuxiliaryProof(executable, stageExecutable, baseConfigPath);
        return;
    }
    m_gpu->setCurrentIndex(primaryIndex);
    const QVariantMap gpuIdentity = m_gpu->itemData(primaryIndex).toMap();
    const QString uuid = gpuIdentity.value(QStringLiteral("uuid")).toString();
    const QString pci = gpuIdentity.value(QStringLiteral("pci")).toString();
    const int deviceIndex = gpuIdentity.value(QStringLiteral("index"), -1).toInt();
    if (uuid != QLatin1String(RIECOIN_AUTHORIZED_GPU_UUID) ||
        pci.compare(QLatin1String(RIECOIN_AUTHORIZED_GPU_PCI), Qt::CaseInsensitive) != 0 ||
        deviceIndex < 0) {
        setState(QStringLiteral("UNAUTHORIZED GPU"), QStringLiteral("#ff6b6b"));
        return;
    }
    m_activeGpuUuid = uuid;
    m_activeRuntimePath = executable;
    m_activeStartedAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    const QString primaryDeviceRoot =
        QDir(m_stateRoot).filePath(QStringLiteral("devices/rtx3060"));
    if(!QDir().mkpath(primaryDeviceRoot)){
        setState(QStringLiteral("GPU lane 1 STATE ERROR"),QStringLiteral("#ff6b6b"));
        return;
    }
    baseConfig.insert(QStringLiteral("gpu_uuid"),uuid);
    baseConfig.insert(QStringLiteral("gpu_pci"),pci);
    baseConfig.insert(QStringLiteral("payout_label"),QStringLiteral("horizon-riecoin-rtx3060"));
    baseConfig.insert(QStringLiteral("network_mining_enabled"),true);
    const QString primaryConfigPath=QDir(primaryDeviceRoot).filePath(
        QStringLiteral("pool-config.json"));
    QSaveFile primaryConfigFile(primaryConfigPath);
    const QByteArray primaryConfigWire=QJsonDocument(baseConfig).toJson(QJsonDocument::Indented);
    if(!primaryConfigFile.open(QIODevice::WriteOnly)||
       primaryConfigFile.write(primaryConfigWire)!=primaryConfigWire.size()||
       !primaryConfigFile.commit()){
        setState(QStringLiteral("GPU lane 1 CONFIG WRITE ERROR"),QStringLiteral("#ff6b6b"));
        return;
    }
    m_journalPath = QDir(primaryDeviceRoot).filePath(QStringLiteral("results.jsonl"));
    m_resultJournalPath = QDir(primaryDeviceRoot).filePath(QStringLiteral("exact-results.jsonl"));
    m_inflightPath = QDir(primaryDeviceRoot).filePath(QStringLiteral("inflight.json"));
    const QString targetIdentity = QStringLiteral("stelo-live:mainnet");
    m_activeWorkMaterial = QStringList{
        targetIdentity,
        QString::number(m_pattern->currentData().toInt()),
        QString::number(m_primorialNumber->value()),
        QString::number(m_initialTargetBits->value()),
        m_factorMax->text().trimmed(),
        m_primorialOffset->text().trimmed(),
        QString::number(m_candidates->value()),
        QString::number(m_primeLimit->value()),
        QString::number(m_targetBits->value())
    }.join(QLatin1Char('|'));
    const QString runtimeSha = sha256File(executable);
    const QString stageSha = sha256File(stageExecutable);
    if (runtimeSha.isEmpty() || stageSha.isEmpty()) {
        setState(QStringLiteral("BACKEND HASH ERROR"), QStringLiteral("#ff6b6b"));
        return;
    }
    if (!persistInflightIntent()) {
        setState(QStringLiteral("INFLIGHT JOURNAL ERROR"), QStringLiteral("#ff6b6b"));
        m_receipt->setPlainText(QStringLiteral(
            "The run was not started because its write-ahead identity could not be persisted."));
        return;
    }
    m_start->setEnabled(false);
    m_terminalPersisted = false;
    setState(QStringLiteral("CONNECTING · STELO STRATUM"), QStringLiteral("#ffad4a"));
    m_receipt->clear();
    m_streamedStdout.clear();
    m_liveLineBuffer.clear();
    m_process->setProgram(executable);
    const QString liveState = QDir(QFileInfo(m_inflightPath).absolutePath()).filePath(
        QStringLiteral("local-bridge-1154-r053-wizz"));
    QStringList arguments{QStringLiteral("--live"),
                          QStringLiteral("--config"), primaryConfigPath,
                          QStringLiteral("--stage-exe"), stageExecutable,
                          QStringLiteral("--live-state"), liveState,
                          QStringLiteral("--control-token"), m_activeStartedAt,
                          QStringLiteral("--positions"), QString::number(m_candidates->value()),
                          QStringLiteral("--primorial-number"), QStringLiteral("114"),
                          QStringLiteral("--primorial-offset"), QStringLiteral("114023297140211"),
                          QStringLiteral("--difficulty-offset"), QStringLiteral("0"),
                          QStringLiteral("--device"), QStringLiteral("0"),
                          QStringLiteral("--factor-origin"), QStringLiteral("0"),
                          QStringLiteral("--production-session-seconds"),
                              QString::number(RiecoinCanaryStageControl::SilverSessionSeconds),
                          QStringLiteral("--production-max-batches"),
                              QString::number(RiecoinCanaryStageControl::SilverProductionMaxBatches),
                          QStringLiteral("--rejected-audit-per-stage"), QStringLiteral("8")};
    m_process->setArguments(arguments);
    auto primaryEnvironment=QProcessEnvironment::systemEnvironment();
    primaryEnvironment.insert(QStringLiteral("CUDA_DEVICE_ORDER"),QStringLiteral("PCI_BUS_ID"));
    primaryEnvironment.insert(QStringLiteral("CUDA_VISIBLE_DEVICES"),uuid);
    m_process->setProcessEnvironment(primaryEnvironment);
    m_miningSurface->setDeviceIdentity(uuid,QStringLiteral("SILVER"),stageSha,pci);
    m_process->setWorkingDirectory(m_applicationDirectory);
    m_process->start();
    m_miningSurface->setDeviceRunning(uuid, true);
    startAuxiliaryProof(executable, stageExecutable, baseConfigPath);
}

void RiecoinCudaWorkspace::startAuxiliaryProof(const QString& executable,
                                                const QString& stageExecutable,
                                                const QString& baseConfigPath)
{
    if(m_closing || m_auxProcess->state()!=QProcess::NotRunning) return;
    m_auxCanaryStageControl.resetActive();
    int auxiliaryIndex = -1;
    for (int index = 0; index < m_gpu->count(); ++index) {
        if (m_gpu->itemData(index).toMap().value(QStringLiteral("uuid")).toString()
                .compare(QLatin1String(RIECOIN_AUXILIARY_GPU_UUID),
                         Qt::CaseInsensitive) == 0) {
            auxiliaryIndex = index;
            break;
        }
    }
    if (auxiliaryIndex < 0) return;
    const QVariantMap identity = m_gpu->itemData(auxiliaryIndex).toMap();
    const int deviceIndex = identity.value(QStringLiteral("index"), -1).toInt();
    if (deviceIndex < 0) return;
    m_auxGpuUuid = identity.value(QStringLiteral("uuid")).toString();
    if(identity.value(QStringLiteral("pci")).toString().compare(
        QLatin1String(RIECOIN_AUXILIARY_GPU_PCI),Qt::CaseInsensitive)!=0) return;
    m_auxBackendPath=executable; m_auxSilverStage=stageExecutable; m_auxBaseConfig=baseConfigPath;
    QString selectedStage=stageExecutable;
    QString selectedBackend=executable;
    m_auxCanary=false;
    const bool pendingControl=!m_pendingCanaryStage.isEmpty();
    const QString candidate=!pendingControl
        ? qEnvironmentVariable("HORIZON_RIECOIN_AUX_STAGE_EXE"):m_pendingCanaryStage;
    if((!m_auxCanaryConsumed || !m_pendingCanaryStage.isEmpty()) && !candidate.isEmpty()) {
        const QString expected=m_pendingCanaryStage.isEmpty()
            ?qEnvironmentVariable("HORIZON_RIECOIN_AUX_STAGE_SHA256"):m_pendingCanarySha;
        if(expected.size()!=64 || sha256File(candidate).compare(expected,Qt::CaseInsensitive)!=0) {
            m_pendingCanaryStage.clear();m_pendingCanarySha.clear();
            m_pendingCanaryBackend.clear();m_pendingCanaryBackendSha.clear();
            m_auxCanaryStageControl.cancelPending();
            setState(QStringLiteral("RTX3090 CANARY HASH MISMATCH"),QStringLiteral("#ff6b6b")); return;
        }
        if(!m_pendingCanaryBackend.isEmpty()) {
            if(sha256File(m_pendingCanaryBackend).compare(m_pendingCanaryBackendSha,Qt::CaseInsensitive)!=0) {
                m_pendingCanaryStage.clear();m_pendingCanarySha.clear();
                m_pendingCanaryBackend.clear();m_pendingCanaryBackendSha.clear();
                m_auxCanaryStageControl.cancelPending();
                setState(QStringLiteral("RTX3090 CANARY BACKEND HASH MISMATCH"),QStringLiteral("#ff6b6b"));return;
            }
            selectedBackend=m_pendingCanaryBackend;
        }
        selectedStage=candidate; m_auxCanary=true; m_auxCanaryConsumed=true;
        m_auxCanaryStageControl.selectCanary(pendingControl);
        m_pendingCanaryStage.clear();m_pendingCanarySha.clear();
        m_pendingCanaryBackend.clear();m_pendingCanaryBackendSha.clear();
    }
    const quint64 generation=++m_auxGeneration;
    m_auxStartedAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    const QString deviceRoot =
        QDir(m_stateRoot).filePath(QStringLiteral("devices/rtx3090"));
    if (!QDir().mkpath(deviceRoot)) {
        setState(QStringLiteral("GPU lane 2 STATE ERROR"), QStringLiteral("#ff6b6b"));
        return;
    }
    m_auxJournalPath = QDir(deviceRoot).filePath(QStringLiteral("results.jsonl"));
    m_auxInflightPath = QDir(deviceRoot).filePath(QStringLiteral("inflight.json"));
    const QString configPath = QDir(deviceRoot).filePath(QStringLiteral("pool-fixture.json"));
    QJsonObject config;
    QString credentialPath;
    if(!loadRiecoinPoolConfig(baseConfigPath,config,credentialPath)){
        setState(QStringLiteral("RTX3090 CREDENTIAL ERROR"),QStringLiteral("#ff6b6b"));
        return;
    }
    config.insert(QStringLiteral("gpu_uuid"), m_auxGpuUuid);
    config.insert(QStringLiteral("gpu_pci"), identity.value(QStringLiteral("pci")).toString());
    config.insert(QStringLiteral("payout_label"), QStringLiteral("horizon-riecoin-rtx3090"));
    config.insert(QStringLiteral("network_mining_enabled"), true);
    if (m_auxCanary && !RiecoinCanaryStageControl::bindSessionReservation(
            config, sha256File(selectedStage), m_auxGpuUuid, 524288,
            m_auxCanaryStageControl.activeSessionSeconds())) {
        m_auxCanaryStageControl.resetActive();
        setState(QStringLiteral("RTX3090 CANARY RESERVATION INVALID"), QStringLiteral("#ff6b6b"));
        return;
    }
    QSaveFile savedConfig(configPath);
    const QByteArray encoded = QJsonDocument(config).toJson(QJsonDocument::Indented);
    if (!savedConfig.open(QIODevice::WriteOnly) ||
        savedConfig.write(encoded) != encoded.size() || !savedConfig.commit()) return;

    const QJsonObject intent{{QStringLiteral("schema"), QStringLiteral("horizon-riecoin-inflight-v1")},
                             {QStringLiteral("coin"), QStringLiteral("riecoin")},
                             {QStringLiteral("started_at_utc"), m_auxStartedAt},
                             {QStringLiteral("gpu_uuid"), m_auxGpuUuid},
                             {QStringLiteral("runtime_path"), selectedBackend},
                             {QStringLiteral("runtime_sha256"), sha256File(selectedBackend)}};
    QSaveFile inflight(m_auxInflightPath);
    const QByteArray intentBytes = QJsonDocument(intent).toJson(QJsonDocument::Compact) + '\n';
    if (!inflight.open(QIODevice::WriteOnly) ||
        inflight.write(intentBytes) != intentBytes.size() || !inflight.commit()) return;

    m_auxTerminalPersisted = false;
    m_auxCanaryTerminalMetrics.clear();
    m_auxCanaryNetworkMetrics.clear();
    m_auxStreamedStdout.clear();
    m_auxLiveLineBuffer.clear();
    m_auxProcess->setProgram(selectedBackend);
    const QString liveState = QDir(deviceRoot).filePath(QStringLiteral("local-bridge-1154-r053-wizz"));
    m_auxStopPath=QDir(liveState).filePath(QStringLiteral("stop-request.json"));
    m_auxGracefulRequest.clear();m_auxGracefulMetrics.clear();
    m_auxProcess->setArguments(m_auxCanaryStageControl.auxiliaryArguments(
        configPath,selectedStage,liveState,m_auxStartedAt,m_auxCanary,m_candidates->value()));
    m_auxProcess->setWorkingDirectory(m_applicationDirectory);
    auto auxiliaryEnvironment=QProcessEnvironment::systemEnvironment();
    auxiliaryEnvironment.insert(QStringLiteral("CUDA_DEVICE_ORDER"),QStringLiteral("PCI_BUS_ID"));
    auxiliaryEnvironment.insert(QStringLiteral("CUDA_VISIBLE_DEVICES"),m_auxGpuUuid);
    m_auxProcess->setProcessEnvironment(auxiliaryEnvironment);
    m_miningSurface->setDeviceIdentity(m_auxGpuUuid,m_auxCanary?QStringLiteral("CANARI RLOW"):QStringLiteral("SILVER"),
        sha256File(selectedStage),identity.value(QStringLiteral("pci")).toString());
    m_auxProcess->start();
    m_miningSurface->setDeviceRunning(m_auxGpuUuid, true);
    if(m_auxCanary) QTimer::singleShot(m_auxCanaryStageControl.watchdogMs(),this,[this,generation] {
        if(m_auxCanary && m_auxGeneration==generation && m_auxProcess->state()!=QProcess::NotRunning) {
            setState(QStringLiteral("GPU lane 2 CANARY TIMEOUT · NOT NETWORK VERIFIED"), QStringLiteral("#ff6b6b"));
            m_auxProcess->kill();
        }
    });
}

bool RiecoinCudaWorkspace::persistInflightIntent()
{
    const QString stateDirectory = QFileInfo(m_inflightPath).absolutePath();
    if (!QDir().mkpath(stateDirectory)) return false;
    const QJsonObject intent{
        {QStringLiteral("schema"), QStringLiteral("horizon-riecoin-inflight-v1")},
        {QStringLiteral("coin"), QStringLiteral("riecoin")},
        {QStringLiteral("started_at_utc"), m_activeStartedAt},
        {QStringLiteral("work_material"), m_activeWorkMaterial},
        {QStringLiteral("gpu_uuid"), m_activeGpuUuid},
        {QStringLiteral("runtime_path"), m_activeRuntimePath},
        {QStringLiteral("runtime_sha256"), sha256File(m_activeRuntimePath)}
    };
    const QByteArray encoded = QJsonDocument(intent).toJson(QJsonDocument::Compact) + '\n';
    QSaveFile file(m_inflightPath);
    return file.open(QIODevice::WriteOnly) && file.write(encoded) == encoded.size() && file.commit();
}

void RiecoinCudaWorkspace::clearInflightIntent()
{
    if (QFileInfo::exists(m_inflightPath)) QFile::remove(m_inflightPath);
}

void RiecoinCudaWorkspace::finishClosedProof(int exitCode, bool crashed)
{
    if (m_terminalPersisted) return;
    m_terminalPersisted = true;
    const QString out = m_streamedStdout +
        QString::fromUtf8(m_process->readAllStandardOutput());
    m_streamedStdout.clear();
    const QString err = QString::fromUtf8(m_process->readAllStandardError());
    auto values = latestBackendEvent(out);
    const bool structuredBackend = !values.isEmpty();
    if (!structuredBackend) values = parseReceipt(out);
    m_miningSurface->setReceiptMetricsForGpu(m_activeGpuUuid, values);
    m_miningSurface->setDeviceRunning(m_activeGpuUuid, false);
    m_receipt->setPlainText(out + (err.isEmpty() ? QString{} : QStringLiteral("\nSTDERR\n") + err));
    m_device->setText(QStringLiteral("GPU  %1\n%2")
                          .arg(values.value(QStringLiteral("device"), QStringLiteral("—")),
                               values.value(QStringLiteral("uuid"), QStringLiteral("—"))));
    m_throughput->setText(QStringLiteral("%1 c/s\n%2 positions/s · %3 PRP/s")
                               .arg(localizedReal(values.value(QStringLiteral("q0_candidates_per_s")), 1),
                                    localizedInteger(values.value(QStringLiteral("q0_positions_per_s"))),
                                    localizedInteger(values.value(QStringLiteral("live_prp_average_5s"),values.value(QStringLiteral("q0_prp_per_s"))))));
    m_throughput->setToolTip(QStringLiteral(
        "c/s = sieve survivors entering the first primality test, following rieMiner 2507; "
        "positions/s = raw GPU search domain. "
        "Neither value means shares/s or blocks/s."));
    m_survivors->setText(QStringLiteral("SURVIVORS  %1 / %2")
                             .arg(values.value(QStringLiteral("survivors"), QStringLiteral("—")),
                                  values.value(QStringLiteral("fixture_candidates"), QStringLiteral("—"))));
    m_oracle->setText(QStringLiteral("EXACT ORACLE  %1 checked\n%2 share candidates")
                          .arg(values.value(QStringLiteral("oracle_checked"), QStringLiteral("—")),
                               values.value(QStringLiteral("oracle_accepted"), QStringLiteral("—"))));
    m_parity->setText(QStringLiteral("CONSERVATION  mismatch=%1\nterminal=%2 errors=%3")
                          .arg(values.value(QStringLiteral("mismatch_words"), QStringLiteral("—")),
                               values.value(QStringLiteral("terminal_fragment"), QStringLiteral("—")),
                               values.value(QStringLiteral("errors"), QStringLiteral("—"))));
    m_work->setText(QStringLiteral("RIECOIN WORK  P#%1 · %2 bits · offset %3\nNONCE ROUND-TRIP  %4 checked · %5 mismatches")
                        .arg(values.value(QStringLiteral("primorial_number"), QStringLiteral("—")),
                             values.value(QStringLiteral("primorial_bits"), QStringLiteral("—")),
                             values.value(QStringLiteral("primorial_offset"), QStringLiteral("—")),
                             values.value(QStringLiteral("nonce_roundtrip_checked"), QStringLiteral("—")),
                             values.value(QStringLiteral("nonce_roundtrip_mismatches"), QStringLiteral("—"))));
    m_science->setText(QStringLiteral(
        "EXACT CLOSED CORPUS\nPattern %1 · %2 factor positions · %3 survivors\n"
        "GPU sieve %4 ms · total measured wall %5 ms · exact oracle %6 ms\n"
        "Exact >=5/7 share candidates %7 · tuple counts [%8] · network submissions were not attempted.")
        .arg(values.value(QStringLiteral("pattern"), QStringLiteral("—")),
             values.value(QStringLiteral("fixture_candidates"), QStringLiteral("—")),
             values.value(QStringLiteral("survivors"), QStringLiteral("—")),
             values.value(QStringLiteral("gpu_ms"), QStringLiteral("—")),
             values.value(QStringLiteral("wall_ms"), QStringLiteral("—")),
             values.value(QStringLiteral("oracle_ms"), QStringLiteral("—")),
              values.value(QStringLiteral("oracle_accepted"), QStringLiteral("—")),
              values.value(QStringLiteral("tuple_counts"), QStringLiteral("—"))));
    const bool bridgeFixturePass = structuredBackend && !crashed && exitCode == 0 &&
        values.value(QStringLiteral("phase")) == QStringLiteral("local_stage_fixture") &&
        values.value(QStringLiteral("terminal_status")) == QStringLiteral("completed") &&
        values.value(QStringLiteral("exactness")) == QStringLiteral("pass") &&
        values.value(QStringLiteral("conservation_pass")) == QStringLiteral("1") &&
        values.value(QStringLiteral("network_used")) == QStringLiteral("0") &&
        values.value(QStringLiteral("gpu_used")) == QStringLiteral("1") &&
        values.value(QStringLiteral("errors"), QStringLiteral("0")) == QStringLiteral("0") &&
        !values.value(QStringLiteral("e2e_c_s")).isEmpty();
    const bool legacyOfflinePass = !structuredBackend && !crashed && exitCode == 0 &&
        values.value(QStringLiteral("verdict")) == QStringLiteral("PASS") &&
        values.value(QStringLiteral("mismatch_words")) == QStringLiteral("0") &&
        values.value(QStringLiteral("q0_warmup_mismatches")) == QStringLiteral("0") &&
        values.value(QStringLiteral("q0_prime_false_negatives")) == QStringLiteral("0") &&
        values.value(QStringLiteral("q0_replay_mismatch_words")) == QStringLiteral("0") &&
        values.value(QStringLiteral("q0_replay_verdict_mismatches")) == QStringLiteral("0") &&
        values.value(QStringLiteral("drops")) == QStringLiteral("0") &&
        values.value(QStringLiteral("duplicates")) == QStringLiteral("0") &&
        QLocale::c().toDouble(values.value(QStringLiteral("q0_measured_ms"))) >= 30000.0 &&
        values.value(QStringLiteral("nonce_roundtrip_mismatches")) == QStringLiteral("0") &&
        values.value(QStringLiteral("results_journaled")) ==
            values.value(QStringLiteral("oracle_accepted")) &&
        values.value(QStringLiteral("result_journal_errors")) == QStringLiteral("0") &&
        values.value(QStringLiteral("terminal_fragment")) == QStringLiteral("1") &&
        values.value(QStringLiteral("errors")) == QStringLiteral("0");
    const bool mathematicalPass = bridgeFixturePass || legacyOfflinePass;
    const bool journaled = persistTerminalReceipt(out, err, exitCode, crashed);
    if (journaled) clearInflightIntent();
    refreshArchive();
    const bool pass = mathematicalPass && journaled;
    setState(pass ? QStringLiteral("EXACT PROOF PASS · JOURNALED")
                  : mathematicalPass ? QStringLiteral("JOURNAL FAIL · PROOF HELD")
                                     : QStringLiteral("FAIL CLOSED"),
             pass ? QStringLiteral("#69efc5") : QStringLiteral("#ff6b6b"));
    m_start->setEnabled(false);
}

void RiecoinCudaWorkspace::finishAuxiliaryProof(int exitCode, bool crashed)
{
    if (m_auxTerminalPersisted) return;
    m_auxTerminalPersisted = true;
    const QString out = m_auxStreamedStdout +
        QString::fromUtf8(m_auxProcess->readAllStandardOutput());
    m_auxStreamedStdout.clear();
    const QString err = QString::fromUtf8(m_auxProcess->readAllStandardError());
    const bool wasCanary=m_auxCanary;
    const auto lastEvent=latestBackendEvent(out);
    if(m_auxGracefulMetrics.isEmpty() &&
       lastEvent.value(QStringLiteral("terminal_status"))==QLatin1String("graceful_stopped"))
        m_auxGracefulMetrics=lastEvent;
    const bool completedCanary=wasCanary && !m_auxCanaryTerminalMetrics.isEmpty();
    auto values = completedCanary?m_auxCanaryTerminalMetrics:latestBackendEvent(out);
    if(wasCanary && m_auxCanaryNetworkMetrics.isEmpty()) {
        const auto last=latestBackendEvent(out);
        if(last.value(QStringLiteral("phase"))==QLatin1String("network_canary_complete"))
            m_auxCanaryNetworkMetrics=last;
    }
    if(wasCanary && m_auxCanaryNetworkMetrics.contains(QStringLiteral("canary_e2e_c_s"))) {
        const QString rate=m_auxCanaryNetworkMetrics.value(QStringLiteral("canary_e2e_c_s"));
        values.insert(QStringLiteral("e2e_c_s"),rate);
        values.insert(QStringLiteral("q0_candidates_per_s"),rate);
        values.insert(QStringLiteral("canary_e2e_c_s"),rate);
    }
    m_miningSurface->setReceiptMetricsForGpu(m_auxGpuUuid, values);
    m_miningSurface->setDeviceRunning(m_auxGpuUuid, false);
    const bool exactPass = !crashed && exitCode == 0 &&
        (values.value(QStringLiteral("phase")) == QLatin1String("local_stage_fixture") ||
         values.value(QStringLiteral("phase")) == QLatin1String("stage_complete")) &&
        values.value(QStringLiteral("terminal_status")) == QLatin1String("completed") &&
        values.value(QStringLiteral("exactness")) == QLatin1String("pass") &&
        values.value(QStringLiteral("conservation_pass")) == QLatin1String("1") &&
        values.value(QStringLiteral("errors"), QStringLiteral("0")) == QLatin1String("0");
    RiecoinCanaryNetworkGate networkGate;
    networkGate.process_clean=!crashed && exitCode==0;
    networkGate.stage_exact=exactPass;
    networkGate.network_completed=m_auxCanaryNetworkMetrics.value(QStringLiteral("phase"))==
        QLatin1String("network_canary_complete") &&
        m_auxCanaryNetworkMetrics.value(QStringLiteral("terminal_status"))==QLatin1String("completed");
    networkGate.work_matches=!values.value(QStringLiteral("work_id")).isEmpty() &&
        values.value(QStringLiteral("work_id"))==m_auxCanaryNetworkMetrics.value(QStringLiteral("work_id"));
    networkGate.pool_verified=m_auxCanaryNetworkMetrics.value(QStringLiteral("pool_verified"))==QLatin1String("1");
    networkGate.counters_present=true;
    const auto counter=[this,&networkGate](const char* key) {
        bool valid=false;
        const auto value=m_auxCanaryNetworkMetrics.value(QString::fromLatin1(key)).toULongLong(&valid);
        networkGate.counters_present=networkGate.counters_present && valid;
        return value;
    };
    networkGate.submitted=counter("submitted"); networkGate.accepted=counter("accepted");
    networkGate.rejected=counter("rejected"); networkGate.stale=counter("stale");
    networkGate.errors=counter("errors"); networkGate.pending=counter("pending_submissions");
    networkGate.unknown=counter("outcomes_unknown");
    const bool networkPass=wasCanary && networkGate.verified();
    RiecoinHandoffGate handoffGate;
    handoffGate.process_clean=!wasCanary && !crashed && exitCode==0;
    handoffGate.receipt_matches=!m_auxGracefulRequest.isEmpty() &&
        m_auxGracefulMetrics.value(QStringLiteral("phase"))==QLatin1String("stopped") &&
        m_auxGracefulMetrics.value(QStringLiteral("terminal_status"))==QLatin1String("graceful_stopped") &&
        m_auxGracefulMetrics.value(QStringLiteral("control_request_id"))==m_auxGracefulRequest;
    handoffGate.counters_present=true;
    const auto drainedCounter=[this,&handoffGate](const char* key) {
        bool valid=false;
        const auto value=m_auxGracefulMetrics.value(QString::fromLatin1(key)).toULongLong(&valid);
        handoffGate.counters_present=handoffGate.counters_present && valid;
        return value;
    };
    handoffGate.pending=drainedCounter("active_pending_submissions");
    handoffGate.unknown=drainedCounter("outcomes_unknown");
    handoffGate.errors=drainedCounter("errors");
    const bool handoffDrained=handoffGate.process_clean && handoffGate.receipt_matches &&
        handoffGate.counters_present && handoffGate.pending==0 && handoffGate.unknown==0 && handoffGate.errors==0;
    QJsonObject metrics;
    for (auto it = values.cbegin(); it != values.cend(); ++it)
        metrics.insert(it.key(), it.value());
    for (auto it = m_auxCanaryNetworkMetrics.cbegin(); it != m_auxCanaryNetworkMetrics.cend(); ++it)
        metrics.insert(QStringLiteral("network_")+it.key(),it.value());
    const QString timestamp = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    const QString runId = sha256Hex((m_auxGpuUuid + QLatin1Char('|') + timestamp +
                                    QLatin1Char('|') + out).toUtf8());
    const QJsonObject record{
        {QStringLiteral("schema"), QStringLiteral("horizon-riecoin-terminal-v1")},
        {QStringLiteral("timestamp_utc"), timestamp},
        {QStringLiteral("run_id"), runId},
        {QStringLiteral("coin"), QStringLiteral("riecoin")},
        {QStringLiteral("gpu_uuid"), m_auxGpuUuid},
        {QStringLiteral("terminal_status"), handoffDrained ? QStringLiteral("graceful_stopped") :
            (wasCanary?networkPass:exactPass) ? QStringLiteral("completed")
                                                       : QStringLiteral("not_network_verified")},
        {QStringLiteral("proof_status"), handoffDrained ? QStringLiteral("network_drained") :
            exactPass ? QStringLiteral("exact_pass")
                                                    : QStringLiteral("failed_closed")},
        {QStringLiteral("pool_verified"),networkPass},
        {QStringLiteral("handoff_request_id"),m_auxGracefulRequest},
        {QStringLiteral("handoff_drained"),handoffDrained},
        {QStringLiteral("network_receipt"),QJsonObject::fromVariantHash([this] {
            QVariantHash receipt;
            for(auto it=m_auxCanaryNetworkMetrics.cbegin();it!=m_auxCanaryNetworkMetrics.cend();++it)
                receipt.insert(it.key(),it.value());
            return receipt;
        }())},
        {QStringLiteral("exit_code"), exitCode},
        {QStringLiteral("crashed"), crashed},
        {QStringLiteral("stop_reason"),networkPass?QStringLiteral("canary_pool_acks_drained"):
            handoffDrained?QStringLiteral("silver_pool_acks_drained_for_canary"):
            QStringLiteral("process_exit_without_network_pass")},
        {QStringLiteral("metrics"), metrics},
        {QStringLiteral("stdout_tail"), out.right(64 * 1024)},
        {QStringLiteral("stderr"), err.right(64 * 1024)}};
    const QByteArray encoded = QJsonDocument(record).toJson(QJsonDocument::Compact) + '\n';
    const bool journaled=persistAtomicTerminal(m_auxJournalPath, runId, encoded);
    handoffGate.journaled=journaled;
    if(journaled) QFile::remove(m_auxInflightPath);
    if(wasCanary) m_miningSurface->setCanaryNetworkReceipt(
        m_auxGpuUuid, m_auxCanaryNetworkMetrics, networkPass && journaled);
    refreshArchive();
    if(wasCanary) setState(networkPass && journaled
        ? QStringLiteral("GPU lane 2 CANARY · POOL ACCEPTED · JOURNALED")
        : QStringLiteral("GPU lane 2 CANARY · NOT NETWORK VERIFIED · STOPPED"),
        networkPass && journaled?QStringLiteral("#69efc5"):QStringLiteral("#ff6b6b"));
    m_auxCanary=false;
    m_auxCanaryStageControl.resetActive();
    const bool approvedRollback=wasCanary && networkGate.safelyDrained() && journaled &&
        qEnvironmentVariableIntValue("HORIZON_RIECOIN_CANARY_ROLLBACK")==1;
    const bool approvedHandoff=!m_pendingCanaryStage.isEmpty() && handoffGate.verified();
    if(!m_pendingCanaryStage.isEmpty() && !approvedHandoff) {
        m_pendingCanaryStage.clear();m_pendingCanarySha.clear();
        m_auxCanaryStageControl.cancelPending();
        setState(QStringLiteral("CANARY HANDOFF BLOCKED · NO DRAINED NETWORK RECEIPT"),QStringLiteral("#ff6b6b"));
    }
    if((approvedRollback || approvedHandoff) && !m_closing) {
        QTimer::singleShot(0,this,[this] {
            startAuxiliaryProof(m_auxBackendPath,m_auxSilverStage,m_auxBaseConfig);
        });
    }
}

void RiecoinCudaWorkspace::persistActiveInterruption()
{
    if (m_terminalPersisted || m_process->state() == QProcess::NotRunning) return;
    m_terminalPersisted = true;
    m_process->terminate();
    if (!m_process->waitForFinished(250)) {
        m_process->kill();
        m_process->waitForFinished(1000);
    }
    const QString out = m_streamedStdout +
        QString::fromUtf8(m_process->readAllStandardOutput());
    m_streamedStdout.clear();
    const QString err = QString::fromUtf8(m_process->readAllStandardError());
    if (persistTerminalReceipt(out, err, -1, false, QStringLiteral("interrupted")))
        clearInflightIntent();
    refreshArchive();
}

bool RiecoinCudaWorkspace::persistTerminalReceipt(const QString& standardOutput,
                                                  const QString& standardError,
                                                  int exitCode,
                                                  bool crashed,
                                                  const QString& forcedTerminalStatus)
{
    auto values = latestBackendEvent(standardOutput);
    const bool structuredBackend = !values.isEmpty();
    if (!structuredBackend) values = parseReceipt(standardOutput);
    const QString timestamp = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    QString workMaterial = QStringLiteral("%1|%2|%3|%4|%5|%6")
        .arg(values.value(QStringLiteral("target_hex")),
             values.value(QStringLiteral("pattern")),
             values.value(QStringLiteral("primorial_number")),
             values.value(QStringLiteral("primorial_offset")),
             values.value(QStringLiteral("fixture_candidates")),
             values.value(QStringLiteral("prime_limit")));
    if (workMaterial == QLatin1String("|||||") && !m_activeWorkMaterial.isEmpty())
        workMaterial = m_activeWorkMaterial;
    const QString derivedWorkId = sha256Hex(workMaterial.toUtf8());
    const QString workId = values.value(QStringLiteral("work_id"), derivedWorkId);
    const QString runtimePath = m_process->program().isEmpty()
        ? m_activeRuntimePath : m_process->program();
    const QString runtimeSha = sha256File(runtimePath);
    const QString gpuUuid = values.value(QStringLiteral("uuid")).isEmpty()
        ? m_activeGpuUuid : values.value(QStringLiteral("uuid"));
    const QString runId = sha256Hex((workId + QLatin1Char('|') +
        gpuUuid + QLatin1Char('|') + runtimeSha +
        QLatin1Char('|') + timestamp + QLatin1Char('|') + standardOutput).toUtf8());

    QJsonObject metrics;
    for (auto it = values.cbegin(); it != values.cend(); ++it)
        metrics.insert(it.key(), it.value());
    const bool exactPass = !crashed && exitCode == 0 &&
        ((structuredBackend &&
          values.value(QStringLiteral("terminal_status")) == QLatin1String("completed") &&
          values.value(QStringLiteral("exactness")) == QLatin1String("pass") &&
          values.value(QStringLiteral("conservation_pass")) == QLatin1String("1") &&
          values.value(QStringLiteral("errors"), QStringLiteral("0")) == QLatin1String("0")) ||
         (!structuredBackend && values.value(QStringLiteral("verdict")) == QLatin1String("PASS")));
    const QString terminalStatus = !forcedTerminalStatus.isEmpty()
        ? forcedTerminalStatus
        : exactPass ? QStringLiteral("completed")
                    : crashed ? QStringLiteral("error")
                              : QStringLiteral("failed_closed");
    auto counter = [&values](const QString& key, int fallback = 0) {
        bool ok = false;
        const int parsed = values.value(key).toInt(&ok);
        return ok ? parsed : fallback;
    };
    const QString proofStatus = terminalStatus == QLatin1String("interrupted")
        ? QStringLiteral("interrupted")
        : terminalStatus == QLatin1String("error")
            ? QStringLiteral("error")
            : exactPass ? QStringLiteral("exact_pass")
                        : QStringLiteral("failed_closed");
    const int errors = counter(QStringLiteral("errors"),
        terminalStatus == QLatin1String("error") || terminalStatus == QLatin1String("failed_closed") ? 1 : 0);
    const QString stdoutTail = standardOutput.right(64 * 1024);
    QJsonObject record{
        {QStringLiteral("schema"), QStringLiteral("horizon-riecoin-terminal-v1")},
        {QStringLiteral("timestamp_utc"), timestamp},
        {QStringLiteral("run_id"), runId},
        {QStringLiteral("coin"), QStringLiteral("riecoin")},
        {QStringLiteral("event"), QStringLiteral("offline_benchmark_%1").arg(terminalStatus)},
        {QStringLiteral("terminal_status"), terminalStatus},
        {QStringLiteral("proof_status"), proofStatus},
        {QStringLiteral("submission_status"), values.value(
             QStringLiteral("submission_status"), QStringLiteral("not_attempted"))},
        {QStringLiteral("accepted"), counter(QStringLiteral("accepted"))},
        {QStringLiteral("rejected"), counter(QStringLiteral("rejected"))},
        {QStringLiteral("stale"), counter(QStringLiteral("stale"))},
        {QStringLiteral("errors"), errors},
        {QStringLiteral("interesting_results"), counter(QStringLiteral("oracle_accepted"))},
        {QStringLiteral("results_journaled"), counter(QStringLiteral("results_journaled"))},
        {QStringLiteral("result_journal_path"), m_resultJournalPath},
        {QStringLiteral("result_journal_size_bytes"), QFileInfo(m_resultJournalPath).size()},
        {QStringLiteral("work_id"), workId},
        {QStringLiteral("gpu_uuid"), gpuUuid},
        {QStringLiteral("started_at_utc"), m_activeStartedAt},
        {QStringLiteral("runtime_sha256"), runtimeSha},
        {QStringLiteral("exit_code"), exitCode},
        {QStringLiteral("crashed"), crashed},
        {QStringLiteral("metrics"), metrics},
        {QStringLiteral("stdout_tail"), stdoutTail},
        {QStringLiteral("stderr"), standardError.right(64 * 1024)}
    };
    const QByteArray encoded = QJsonDocument(record).toJson(QJsonDocument::Compact) + '\n';
    return persistAtomicTerminal(m_journalPath, runId, encoded);
}

bool RunRiecoinPersistenceContractHarness(const QString& isolatedDirectory,
                                          QString* compactReceipt)
{
    const QDir root(isolatedDirectory);
    const QString canonicalRoot = QFileInfo(root.absolutePath()).absoluteFilePath();
    const QString stateDirectory = root.filePath(QStringLiteral("state/riecoin"));
    const QString journalPath = QDir(stateDirectory).filePath(QStringLiteral("results.jsonl"));
    const QString exactPath = QDir(stateDirectory).filePath(QStringLiteral("exact-results.jsonl"));
    const QString inflightPath = QDir(stateDirectory).filePath(QStringLiteral("inflight.json"));
    if (!QDir().mkpath(stateDirectory)) return false;

    const QString workId = sha256Hex(QByteArray("fixture-work-v1"));
    const QString templateId = sha256Hex(QByteArray("fixture-template-v1"));
    const auto terminal = [&](const QString& status, int accepted, int rejected,
                              int stale, int errors, int interesting) {
        const QString runId = sha256Hex((workId + QLatin1Char('|') + status).toUtf8());
        const QJsonObject record{
            {QStringLiteral("schema"), QStringLiteral("horizon-riecoin-terminal-v1")},
            {QStringLiteral("timestamp_utc"), QStringLiteral("2026-08-25T00:00:00.000Z")},
            {QStringLiteral("run_id"), runId},
            {QStringLiteral("coin"), QStringLiteral("riecoin")},
            {QStringLiteral("terminal_status"), status},
            {QStringLiteral("proof_status"), status == QLatin1String("completed")
                ? QStringLiteral("exact_pass") : status},
            {QStringLiteral("submission_status"), QStringLiteral("not_attempted")},
            {QStringLiteral("accepted"), accepted},
            {QStringLiteral("rejected"), rejected},
            {QStringLiteral("stale"), stale},
            {QStringLiteral("errors"), errors},
            {QStringLiteral("interesting_results"), interesting},
            {QStringLiteral("results_journaled"), interesting},
            {QStringLiteral("work_id"), workId},
            {QStringLiteral("template_id"), templateId},
            {QStringLiteral("gpu_uuid"), QStringLiteral("GPU-fixture")},
            {QStringLiteral("runtime_sha256"), QString(64, QLatin1Char('a'))}
        };
        const QByteArray encoded = QJsonDocument(record).toJson(QJsonDocument::Compact) + '\n';
        return encoded.size() <= 64 * 1024 &&
               persistAtomicTerminal(journalPath, runId, encoded);
    };

    QSet<QString> exactIdentities;
    for (int factor : {17, 29}) {
        const QString nonce = QStringLiteral("%1").arg(factor, 64, 16, QLatin1Char('0'));
        const QJsonObject result{
            {QStringLiteral("schema"), QStringLiteral("riecoin-exact-result-v1")},
            {QStringLiteral("event"), QStringLiteral("exact_constellation")},
            {QStringLiteral("coin"), QStringLiteral("riecoin")},
            {QStringLiteral("work_id"), workId},
            {QStringLiteral("template_id"), templateId},
            {QStringLiteral("factor"), QString::number(factor)},
            {QStringLiteral("nonce_v1_uint256_hex"), nonce},
            {QStringLiteral("candidate_hex"), QStringLiteral("deadbeef%1").arg(factor)},
            {QStringLiteral("pattern"), 0},
            {QStringLiteral("proof_state"), QStringLiteral("exact_31_rounds")},
            {QStringLiteral("terminal_status"), QStringLiteral("proof_complete")},
            {QStringLiteral("submission_status"), QStringLiteral("not_attempted")}
        };
        const QByteArray encoded = QJsonDocument(result).toJson(QJsonDocument::Compact) + '\n';
        if (encoded.size() > 64 * 1024 || !appendDurableLine(exactPath, encoded)) return false;
        exactIdentities.insert(workId + QLatin1Char('|') + nonce);
    }
    if (exactIdentities.size() != 2 ||
        !terminal(QStringLiteral("completed"), 2, 0, 0, 0, 2) ||
        !terminal(QStringLiteral("error"), 0, 1, 0, 1, 0)) return false;

    const QJsonObject intent{
        {QStringLiteral("schema"), QStringLiteral("horizon-riecoin-inflight-v1")},
        {QStringLiteral("work_id"), workId},
        {QStringLiteral("gpu_uuid"), QStringLiteral("GPU-fixture")}
    };
    QSaveFile inflight(inflightPath);
    const QByteArray intentEncoded = QJsonDocument(intent).toJson(QJsonDocument::Compact) + '\n';
    if (!inflight.open(QIODevice::WriteOnly) ||
        inflight.write(intentEncoded) != intentEncoded.size() || !inflight.commit() ||
        !terminal(QStringLiteral("interrupted"), 0, 0, 1, 0, 0) ||
        !QFile::remove(inflightPath)) return false;

    QFile exact(exactPath);
    if (!exact.open(QIODevice::ReadOnly)) return false;
    const QList<QByteArray> resultLines = exact.readAll().split('\n');
    int exactCount = 0;
    QSet<QString> recoveredIdentities;
    for (const QByteArray& line : resultLines) {
        if (line.trimmed().isEmpty() || line.size() > 64 * 1024) continue;
        const QJsonDocument document = QJsonDocument::fromJson(line);
        if (!document.isObject()) return false;
        const QJsonObject result = document.object();
        recoveredIdentities.insert(result.value(QStringLiteral("work_id")).toString() +
            QLatin1Char('|') + result.value(QStringLiteral("nonce_v1_uint256_hex")).toString());
        ++exactCount;
    }

    const QDir archive(QDir(stateDirectory).filePath(QStringLiteral("archive")));
    const QFileInfoList receipts = archive.entryInfoList(
        {QStringLiteral("*.json")}, QDir::Files, QDir::Name);
    QHash<QString, int> statuses;
    int accepted = 0, rejected = 0, stale = 0, errors = 0, interesting = 0;
    for (const QFileInfo& info : receipts) {
        if (!info.absoluteFilePath().startsWith(canonicalRoot) || info.size() > 64 * 1024)
            return false;
        QFile file(info.absoluteFilePath());
        if (!file.open(QIODevice::ReadOnly)) return false;
        const QJsonDocument document = QJsonDocument::fromJson(file.read(64 * 1024));
        if (!document.isObject()) return false;
        const QJsonObject record = document.object();
        ++statuses[record.value(QStringLiteral("terminal_status")).toString()];
        accepted += record.value(QStringLiteral("accepted")).toInt();
        rejected += record.value(QStringLiteral("rejected")).toInt();
        stale += record.value(QStringLiteral("stale")).toInt();
        errors += record.value(QStringLiteral("errors")).toInt();
        interesting += record.value(QStringLiteral("interesting_results")).toInt();
    }
    const bool pass = exactCount == 2 && recoveredIdentities == exactIdentities &&
        receipts.size() == 3 && statuses.value(QStringLiteral("completed")) == 1 &&
        statuses.value(QStringLiteral("error")) == 1 &&
        statuses.value(QStringLiteral("interrupted")) == 1 &&
        accepted == 2 && rejected == 1 && stale == 1 && errors == 1 &&
        interesting == exactCount && !QFileInfo::exists(inflightPath);
    const QJsonObject receipt{
        {QStringLiteral("schema"), QStringLiteral("riecoin-persistence-gate-v1")},
        {QStringLiteral("verdict"), pass ? QStringLiteral("PASS") : QStringLiteral("FAIL")},
        {QStringLiteral("exact_results"), exactCount},
        {QStringLiteral("terminals"), receipts.size()},
        {QStringLiteral("completed"), statuses.value(QStringLiteral("completed"))},
        {QStringLiteral("error"), statuses.value(QStringLiteral("error"))},
        {QStringLiteral("interrupted"), statuses.value(QStringLiteral("interrupted"))},
        {QStringLiteral("accepted"), accepted},
        {QStringLiteral("rejected"), rejected},
        {QStringLiteral("stale"), stale},
        {QStringLiteral("errors"), errors},
        {QStringLiteral("identity_unique"), recoveredIdentities.size() == exactCount},
        {QStringLiteral("inflight_recovered"), !QFileInfo::exists(inflightPath)},
        {QStringLiteral("bounded_receipts"), true}
    };
    if (compactReceipt)
        *compactReceipt = QString::fromUtf8(QJsonDocument(receipt).toJson(QJsonDocument::Compact));
    return pass;
}
