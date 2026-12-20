#pragma once
#include <QByteArray>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QLibrary>
#include <QLockFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>
#include <functional>
#include <memory>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dpapi.h>
#endif

// DPAPI authenticates AND encrypts the state under the Windows user's secret.
// This detects file editing, not an administrator replaying a valid old backup.
struct HorizonUptimeCodec {
    static QByteArray transform(const QByteArray& input,const QByteArray& coin,bool protect) {
#ifdef Q_OS_WIN
        if(input.isEmpty()||input.size()>16384)return {};
        QLibrary crypt(QStringLiteral("crypt32"));if(!crypt.load())return {};
        QByteArray protectedInput=input;
        // The outer checksum also detects damage to non-secret DPAPI metadata.
        // Security of the COUNTER VALUES remains the Windows keyed DPAPI MAC.
        if(!protect){
            if(input.size()<37||input.left(4)!=QByteArray("HUC1"))return {};
            protectedInput=input.mid(36);
            if(QCryptographicHash::hash(protectedInput,QCryptographicHash::Sha256)!=input.mid(4,32))return {};
        }
        DATA_BLOB in{DWORD(protectedInput.size()),reinterpret_cast<BYTE*>(protectedInput.data())};
        QByteArray context=QByteArray("Horizon mining uptime v1/")+coin;
        DATA_BLOB entropy{DWORD(context.size()),reinterpret_cast<BYTE*>(context.data())},out{};
        BOOL ok=FALSE;
        if(protect){
            using Fn=BOOL(WINAPI*)(DATA_BLOB*,LPCWSTR,DATA_BLOB*,PVOID,CRYPTPROTECT_PROMPTSTRUCT*,DWORD,DATA_BLOB*);
            auto fn=reinterpret_cast<Fn>(crypt.resolve("CryptProtectData"));
            if(fn)ok=fn(&in,L"Horizon authenticated mining duration",&entropy,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out);
        }else{
            using Fn=BOOL(WINAPI*)(DATA_BLOB*,LPWSTR*,DATA_BLOB*,PVOID,CRYPTPROTECT_PROMPTSTRUCT*,DWORD,DATA_BLOB*);
            auto fn=reinterpret_cast<Fn>(crypt.resolve("CryptUnprotectData"));
            if(fn)ok=fn(&in,nullptr,&entropy,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out);
        }
        QByteArray result;if(ok&&out.cbData<=16384)result=QByteArray(reinterpret_cast<char*>(out.pbData),out.cbData);
        if(out.pbData){SecureZeroMemory(out.pbData,out.cbData);LocalFree(out.pbData);}
        if(protect&&!result.isEmpty())return QByteArray("HUC1")+QCryptographicHash::hash(result,QCryptographicHash::Sha256)+result;
        return result;
#else
        Q_UNUSED(input);Q_UNUSED(coin);Q_UNUSED(protect);return {};
#endif
    }
};

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QMap>
#include <QSet>
#include <QSettings>
#include <QFileInfo>
#include <QFontMetrics>
#include <QVBoxLayout>

// Identified worker lifetime, not the lifetime of the window displaying it.
struct HorizonMiningWorker {
    QString identity;
    qint64 bornUtcMs{};
};
inline HorizonMiningWorker horizonMiningWorker(qint64 pid,const QString& run={}) {
#ifdef Q_OS_WIN
    if(pid<=0)return {};
    HANDLE h=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,DWORD(pid));
    if(!h)return {};
    FILETIME birth{},exit{},kernel{},user{};DWORD code{};
    const bool ok=GetProcessTimes(h,&birth,&exit,&kernel,&user)&&GetExitCodeProcess(h,&code)&&code==STILL_ACTIVE;
    CloseHandle(h);if(!ok)return {};
    const quint64 ticks=(quint64(birth.dwHighDateTime)<<32)|birth.dwLowDateTime;
    return {QString::number(pid)+QLatin1Char('@')+QString::number(ticks)+QLatin1Char('/')+run,qint64(ticks/10000)-11644473600000ll};
#else
    Q_UNUSED(pid);Q_UNUSED(run);return {};
#endif
}
inline QVector<HorizonMiningWorker> horizonMiningWorkers(std::initializer_list<qint64> pids) {
    QVector<HorizonMiningWorker> result;
    for(auto pid:pids){auto w=horizonMiningWorker(pid);if(!w.identity.isEmpty())result.append(w);}return result;
}
inline quint64 horizonMiningAwakeMs() {
#ifdef Q_OS_WIN
    ULONGLONG t{};if(QueryUnbiasedInterruptTime(&t))return t/10000;
#endif
    QElapsedTimer fallbackTimer;fallbackTimer.start();return quint64(fallbackTimer.msecsSinceReference());
}

class HorizonMiningClockStrip final : public QWidget {
public:
    using Probe=std::function<QVector<HorizonMiningWorker>()>;
    explicit HorizonMiningClockStrip(const QByteArray& coin,Probe probe,QWidget* parent=nullptr)
        :QWidget(parent),m_coin(coin),m_probe(std::move(probe)) {
        setFixedHeight(40);setObjectName(QStringLiteral("authenticatedMiningClock"));
        setStyleSheet(QStringLiteral("#authenticatedMiningClock{background:#041a20;border-bottom:1px solid #20504f;} QLabel{background:transparent;font-family:Consolas;}"));
        auto* row=new QHBoxLayout(this);row->setContentsMargins(12,1,12,1);row->setSpacing(18);
        for(int i=0;i<3;++i){auto* group=new QWidget(this);auto* col=new QVBoxLayout(group);col->setContentsMargins(0,0,0,0);col->setSpacing(0);m_captions[i]=new QLabel(group);m_values[i]=new QLabel(group);m_captions[i]->setStyleSheet("color:#80aaa9;font-size:10px;");m_values[i]->setStyleSheet("color:#dcfff2;font-size:15px;font-weight:600;");col->addWidget(m_captions[i]);col->addWidget(m_values[i]);row->addWidget(group,1);}
        // Horizon Riecoin mines one coin: the cross-coin sum column has no meaning here.
        m_captions[2]->parentWidget()->hide();
        const QString base=qEnvironmentVariable("HORIZON_UPTIME_STATE_DIR",QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/history/mining-time");
        QDir().mkpath(base);m_path=QDir(base).filePath(QString::fromLatin1(coin)+"-v2.dpapi");m_legacy=QDir(base).filePath(QString::fromLatin1(coin)+"-v1.dpapi");
        m_registryKey=QString::fromLatin1(hash(base.toUtf8()).toHex())+QLatin1Char('/')+QString::fromLatin1(coin);
        m_lock=std::make_unique<QLockFile>(m_path+".lock");m_lock->setStaleLockTime(0);
        m_writer=m_lock->tryLock(0);load();tick();
        auto* timer=new QTimer(this);timer->setInterval(1000);connect(timer,&QTimer::timeout,this,[this]{tick();});timer->start();
    }
    ~HorizonMiningClockStrip() override {if(m_writer)save();}
    // Horizon Riecoin: the two counters sit in the brand row instead of a row of their own.
    void embedInHeader()
    {
        setStyleSheet(QStringLiteral("#authenticatedMiningClock{background:transparent;border:none;} QLabel{background:transparent;font-family:Consolas;}"));
        setAttribute(Qt::WA_TranslucentBackground);setFixedSize(520,40);
    }
private:
    struct Total {quint64 ms{};bool valid{};};
    inline static QMap<QByteArray,Total> s_totals;
    static constexpr quint64 Limit=quint64(200)*366*86400000ull;
    static QByteArray hash(const QByteArray& b){return QCryptographicHash::hash(b,QCryptographicHash::Sha256);}
    static QString duration(quint64 ms){const quint64 s=ms/1000,days=s/86400;const QString clock=QStringLiteral("%1:%2:%3").arg((s/3600)%24,2,10,QLatin1Char('0')).arg((s/60)%60,2,10,QLatin1Char('0')).arg(s%60,2,10,QLatin1Char('0'));return days?QString::number(days)+" d "+clock:clock;}
    static QByteArray read(const QString& path){QFile f(path);if(!f.open(QIODevice::ReadOnly)||f.size()>16384)return {};return f.readAll();}
    bool unpack(const QByteArray& blob,QJsonObject& o) const {
        const auto plain=HorizonUptimeCodec::transform(blob,m_coin,false);QJsonParseError e{};o=QJsonDocument::fromJson(plain,&e).object();
        bool a=false,b=false,c=false,d=false;const auto total=o["total_ms"].toString().toULongLong(&a),run=o["run_ms"].toString().toULongLong(&b);o["awake_ms"].toString().toULongLong(&c);o["sequence"].toString().toULongLong(&d);
        return e.error==QJsonParseError::NoError&&o["version"].toInt()==2&&o["coin"].toString()==QString::fromLatin1(m_coin)&&a&&b&&c&&d&&total<=Limit&&run<=Limit&&o["workers"].isArray()&&o["workers"].toArray().size()<=32;
    }
    void load(){
        QSettings registry("Coderoux","HorizonTiming");
        const auto primary=read(m_path),backup=read(m_path+".backup"),anchor=registry.value(m_registryKey).toByteArray();
        QJsonObject selected;QByteArray good;quint64 sequence=0;
        for(const auto& blob:{primary,backup,anchor}){QJsonObject o;if(unpack(blob,o)&&(good.isEmpty()||o["sequence"].toString().toULongLong()>sequence)){selected=o;good=blob;sequence=o["sequence"].toString().toULongLong();}}
        if(!good.isEmpty()){
            m_total=selected["total_ms"].toString().toULongLong();m_run=selected["run_ms"].toString().toULongLong();m_awake=selected["awake_ms"].toString().toULongLong();m_sequence=sequence;m_partial=selected["partial"].toBool();m_lastUtc=selected["utc_ms"].toString().toLongLong();
            for(const auto& v:selected["workers"].toArray()) {
                QString worker=v.toString();
                // Riecoin previously persisted PID@birth/run_label. Migrate
                // the mutable suffix without resetting authenticated durations.
                // Other coin contracts and persisted totals remain unchanged.
                if(m_coin=="riecoin") {
                    const auto slash=worker.indexOf(QLatin1Char('/'));
                    if(slash>=0)worker=worker.left(slash+1);
                }
                m_workers.insert(worker);
            }
            m_trusted=good;m_fingerprint=hash(primary);m_valid=true;
            QJsonObject primaryObject;if(!unpack(primary,primaryObject)||primaryObject["sequence"].toString().toULongLong()<sequence){m_notice="RECOVERED COPY";preserveChangedFile();}
            return;
        }
        if(QFile::exists(m_path)||QFile::exists(m_path+".backup")||!anchor.isEmpty()){m_error="TOTAL INTEGRITY ERROR";return;}
        // Migrate the previously authenticated observed totals; never rewrite v1.
        if(QFile::exists(m_legacy)){
            const auto plain=HorizonUptimeCodec::transform(read(m_legacy),m_coin,false);QDataStream s(plain);s.setByteOrder(QDataStream::LittleEndian);quint32 magic{},version{};quint64 total{};qint64 since{};s>>magic>>version>>total>>since;
            if(plain.size()!=24||s.status()!=QDataStream::Ok||magic!=0x48525431u||version!=1||total>Limit||since<=0){m_error="LEGACY TOTAL INTEGRITY ERROR";return;}
            m_total=total;m_notice="V1 TOTAL PRESERVED";
        }
        m_partial=true;m_valid=true;m_awake=horizonMiningAwakeMs();m_lastUtc=QDateTime::currentMSecsSinceEpoch();
    }
    void preserveChangedFile(){
        if(!m_writer||!QFile::exists(m_path))return;
        const auto bytes=read(m_path);const QString target=m_path+".preserved-"+QString::fromLatin1(hash(bytes).toHex().left(16));
        if(!QFile::exists(target)&&!QFile::copy(m_path,target)){m_error="CANNOT PRESERVE ALTERED FILE";}
    }
    static bool atomicWrite(const QString& path,const QByteArray& data){QSaveFile f(path);return f.open(QIODevice::WriteOnly)&&f.write(data)==data.size()&&f.commit();}
    void save(){
        if(!m_writer||!m_valid||!m_error.isEmpty())return;
        if(!m_fingerprint.isEmpty()&&hash(read(m_path))!=m_fingerprint){preserveChangedFile();m_notice="ALTERATION RECOVERED";if(!m_error.isEmpty())return;}
        QJsonArray workers;for(const auto& w:m_workers)workers.append(w);
        QJsonObject o{{"version",2},{"coin",QString::fromLatin1(m_coin)},{"total_ms",QString::number(m_total)},{"run_ms",QString::number(m_run)},{"awake_ms",QString::number(m_awake)},{"utc_ms",QString::number(m_lastUtc)},{"sequence",QString::number(++m_sequence)},{"workers",workers},{"partial",m_partial}};
        const auto blob=HorizonUptimeCodec::transform(QJsonDocument(o).toJson(QJsonDocument::Compact),m_coin,true);
        if(blob.isEmpty()||(!m_trusted.isEmpty()&&!atomicWrite(m_path+".backup",m_trusted))||!atomicWrite(m_path,blob)){m_error="TOTAL SAVE ERROR";return;}
        QSettings registry("Coderoux","HorizonTiming");registry.setValue(m_registryKey,blob);registry.sync();
        if(registry.status()!=QSettings::NoError)m_notice="REGISTRY BACKUP UNAVAILABLE";
        m_trusted=blob;m_fingerprint=hash(blob);
    }
    void tick(){
        if(!m_writer){load();render();return;}
        const quint64 awake=horizonMiningAwakeMs();const qint64 utc=QDateTime::currentMSecsSinceEpoch();const auto observed=m_probe();QSet<QString> current;
        qint64 youngest=0;for(const auto& w:observed)if(!w.identity.isEmpty()){current.insert(w.identity);youngest=std::max(youngest,w.bornUtcMs);}
        QSet<QString> common=current;common.intersect(m_workers);
        const bool changed=current!=m_workers;
        if(!current.isEmpty()&&!common.isEmpty()&&awake>=m_awake){
            const quint64 delta=awake-m_awake;
            // A surviving PID + creation time proves continuity across UI restarts.
            // Unbiased OS uptime excludes system sleep. No CPU/GPU double count.
            if(delta<=Limit-m_total&&delta<=Limit-m_run){m_run+=delta;if(m_valid)m_total+=delta;}else m_error="DURATION RANGE ERROR";
        }else if(!current.isEmpty()){
            m_run=0;m_partial=youngest<=0||utc-youngest>3000;
        }else if(!m_workers.isEmpty()&&utc-m_lastUtc>3000){m_partial=true;m_notice="UNOBSERVED STOP — NO GUESSED TIME";}
        m_workers=current;m_awake=awake;m_lastUtc=utc;
        if(changed||++m_ticks%5==0)save();render();
    }
    void render(){
        s_totals[m_coin]={m_total,m_valid&&m_error.isEmpty()};quint64 global=0;bool complete=s_totals.size()==3;
        for(const auto& total:s_totals){complete&=total.valid;global+=total.ms;}
        const QString status=!m_error.isEmpty()?m_error:!m_notice.isEmpty()?m_notice:QStringLiteral("AUTHENTICATED · 2 BACKUPS");
        m_captions[0]->setText(QString::fromLatin1(m_coin).toUpper()+" · SESSION ACTIVE TIME · "+(m_workers.isEmpty()?"STOPPED":"MINING"));
        m_captions[1]->setText(QString::fromLatin1(m_coin).toUpper()+" · TOTAL ACTIVE TIME");m_captions[2]->setText("ALL COINS · SUM OF ACTIVE COIN-TIME");
        m_values[0]->setText(duration(m_run)+(m_partial?" *":""));m_values[1]->setText(m_valid?duration(m_total):QStringLiteral("UNAVAILABLE"));m_values[2]->setText(complete?duration(global):QStringLiteral("UNAVAILABLE"));
        const QString tip=QStringLiteral("%1\nSession: identified miner workers, not the UI window or a binary/configuration version. Same-process configuration changes preserve session time; the displayed placement identity changes separately. This duration does not certify constant settings or promotion. A new non-overlapping worker session starts a new session. CPU/GPU overlap counts once per coin. Total global sums the three coin totals; simultaneous different coins count separately.\n* Partial initial coverage or an unobserved stop: missing time is never invented. A surviving verified process preserves the session across UI reopening; OS sleep is excluded. Legacy observed totals are preserved, not backfilled.\nState uses Windows-authenticated encryption, atomic replacement, a previous copy and a separate registry copy. Altered files are preserved before recovery. This is not protection against the Windows account/admin deliberately rewriting or deleting all copies.").arg(status);
        setToolTip(tip);for(auto* label:m_values)label->setToolTip(tip);
        m_values[1]->setStyleSheet(m_error.isEmpty()?"color:#dcfff2;font-size:15px;font-weight:600;":"color:#ffad7a;font-size:15px;font-weight:600;");
    }
    QByteArray m_coin,m_trusted,m_fingerprint;Probe m_probe;QString m_path,m_legacy,m_registryKey,m_error,m_notice;
    std::unique_ptr<QLockFile> m_lock;QLabel* m_captions[3]{};QLabel* m_values[3]{};QSet<QString> m_workers;
    quint64 m_total{},m_run{},m_awake{},m_sequence{};qint64 m_lastUtc{};int m_ticks{};bool m_writer{},m_valid{},m_partial{};
};
