#pragma once
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStringList>

// Optional CPU-only launch adapter. No credential contents, RPC, or worker here.
// Pool launch and its pins are deliberately separate.
namespace RiecoinSoloUi {
inline constexpr auto BackendSha = "A07D09A2D128CFA7320E5D44F06D55B1971430139030F55CD582AB5035D28901";
inline constexpr auto StageSha = "3A8D16DD7AA3B407F5ADFBFFD8EAC54786EA9EA16032EA9677942C971B699591";
inline bool isSolo(const QHash<QString,QString>& e) {
    return e.value("mode")==QLatin1String("solo") && e.value("protocol")==QLatin1String("rpc");
}
inline void adaptEvent(QHash<QString,QString>& e) {
    if (!isSolo(e)) return;
    // Connection/work receipt is not submission. Block counters are never shares.
    e.remove("network_submitted");
    e.insert("outcome_scope", "solo_blocks_current_run");
}
inline QString outcomes(const QHash<QString,QString>& e) {
    return QStringLiteral("BLOCKS A %1 · R %2 · U %3 · E %4 (run)")
        .arg(e.value("accepted_blocks","0"),e.value("rejected_blocks","0"),
             e.value("unknown_blocks","0"),e.value("solo_errors","0"));
}
inline QString status(const QString& phase, const QString& outcome={}) {
    if(phase=="solo_template") return "CPU SOLO · GBT VALIDATED";
    if(phase=="stage_started") return "CPU SOLO · MINING";
    if(phase=="solo_rpc_unavailable") return "CPU SOLO · RPC UNAVAILABLE";
    if(phase=="solo_error" || phase=="solo_reconciliation_required") return "CPU SOLO · FAIL CLOSED / RECONCILE";
    if(phase=="solo_block_unknown") return "CPU SOLO · BLOCK RESULT UNKNOWN";
    if(phase=="solo_block_result") return outcome=="accepted" ? "CPU SOLO · BLOCK ACCEPTED" :
        outcome=="rejected" ? "CPU SOLO · BLOCK REJECTED" : "CPU SOLO · RPC ERROR";
    if(phase=="graceful_draining") return "CPU SOLO · DRAINING";
    if(phase=="stopped") return "CPU SOLO · STOPPED CLEANLY";
    return {};
}
inline bool templateValid(const QJsonObject& c) {
    const auto absolute=[&](const char* k){return c.value(k).isString() &&
        !c.value(k).toString().isEmpty() && QFileInfo(c.value(k).toString()).isAbsolute();};
    const auto integer=[&](const char* k,qint64 lo,qint64 hi){const auto v=c.value(k);
        const qint64 n=v.toInteger(-1);return v.isDouble() && n>=lo && n<=hi && v.toDouble()==double(n);};
    const int pattern=c.value("pattern").toInt(-1);
    const qint64 offset=pattern==0?114023297140211LL:226193845148639LL;
    const auto offsets=c.value("primorial_offsets").toArray();
    const auto prefix=c.value("prefix_arguments").toArray();
    const QJsonArray p32{"--solo-single-offset","--sieve-prime-limit","32000000"};
    // The initial UI gate is the explicit qualified P32 singleton profile.
    return c.value("schema")=="riecoin-solo-loop-config-v1" &&
        (c.value("rpc_host")=="127.0.0.1" || c.value("rpc_host")=="::1") &&
        integer("rpc_port",1,65535) && c.value("auth_format")=="cookie" && absolute("auth_file") &&
        integer("deadline_ms",1,60000) && integer("maximum_target_bits",1,2048) &&
        c.value("payout_script_authorized").isBool() && c.value("payout_script_authorized").toBool() &&
        QRegularExpression("^(0014[0-9a-fA-F]{40}|0020[0-9a-fA-F]{64}|5120[0-9a-fA-F]{64})$")
            .match(c.value("payout_script_hex").toString()).hasMatch() &&
        absolute("stage_executable") && absolute("state_directory") && absolute("live_state") &&
        QDir::cleanPath(c.value("state_directory").toString())!=QDir::cleanPath(c.value("live_state").toString()) &&
        c.value("stage_sha256").toString().compare(QLatin1String(StageSha),Qt::CaseInsensitive)==0 &&
        (pattern==0 || pattern==1) && integer("pattern",0,1) &&
        integer("primorial_number",116,116) && integer("primorial_offset",offset,offset) &&
        offsets.size()==1 && offsets[0].toInteger(-1)==offset &&
        integer("difficulty_offset",0,0) && integer("production_session_seconds",0,0) &&
        integer("production_max_batches",1,1) && prefix==p32 &&
        integer("positions",1,4294967295LL) && integer("factor_origin",0,0) &&
        integer("stage_limit",0,0) && integer("refresh_ms",100,60000);
}
inline bool loadTemplate(const QString& path,QJsonObject& out) {
    if(!QFileInfo(path).isAbsolute()) return false;
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly) || file.size()<=0 || file.size()>16384) return false;
    const auto bytes=file.read(16385);
    QJsonParseError error;
    const auto doc=QJsonDocument::fromJson(bytes,&error);
    if(error.error!=QJsonParseError::NoError || !doc.isObject() || !templateValid(doc.object())) return false;
    out=doc.object(); return true;
}
struct Plan { QJsonObject config; QString token,liveState,configPath; QStringList arguments; };
inline bool prepare(const QJsonObject& base,const QString& cpu,const QString& token,Plan& out) {
    if(!templateValid(base) || cpu.isEmpty() ||
       !QRegularExpression("^[a-zA-Z0-9_-]{16,96}$").match(token).hasMatch()) return false;
    Plan p; p.config=base;p.token=token;
    p.liveState=QDir(base.value("live_state").toString()).filePath("run-"+token);
    p.configPath=QDir(p.liveState).filePath("solo-config.json");
    p.config.insert("control_token",token);
    p.config.insert("live_state",p.liveState);
    p.config.insert("gpu_uuid",cpu);
    p.config.insert("gpu_pci","CPU:0");p.config.insert("device_index",0);
    p.config.insert("stage_sha256",QLatin1String(StageSha).toString().toLower());
    // Stable durable state is intentional: a new UI run cannot bypass UNKNOWN.
    p.arguments={"--config",p.configPath,"--run"};out=std::move(p);return true;
}
inline bool saveFresh(const Plan& p) {
    if(QFileInfo::exists(p.liveState) || !QDir().mkpath(p.liveState)) return false;
    QSaveFile file(p.configPath);
    const auto bytes=QJsonDocument(p.config).toJson(QJsonDocument::Indented);
    return file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size() && file.commit();
}
inline QJsonObject stopRequest(qint64 pid,const QString& token) {
    return {{"schema","riecoin-graceful-stop-v1"},{"action","drain"},{"backend_pid",pid},
        {"control_token",token},{"request_id","ui-"+token}};
}
} // namespace RiecoinSoloUi
