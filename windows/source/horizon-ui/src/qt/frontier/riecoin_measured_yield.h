#pragma once

#include <QHash>
#include <QJsonObject>
#include <QJsonArray>
#include <QString>
#include <array>
#include <map>

// Counts of individual, timestamped proof events. Never consumes funnel counts,
// rates, sampled cumulative counters, pool ACKs or modeled yield.
class RiecoinMeasuredYield {
public:
    enum Stage { Seen, Validated, Submitted, StageCount };
    static constexpr quint64 Hour = 3600000;
    static constexpr size_t Capacity = 65536;
    static constexpr std::array<quint64,4> Windows{1000,60000,300000,Hour};
    struct Cell { quint64 count{}; bool available{}, complete{}; };
    struct Snapshot {
        std::array<std::array<std::array<Cell,4>,5>,3> cells{};
        // Q8/Q9 windows remain unavailable until individually timestamped,
        // identity-qualified scientific events are connected. No Q7 inference.
        QString scope;
        QString reason;
        quint64 tick{};
        QJsonObject json() const {
            QJsonObject stages;const std::array<QString,3> names{"seen","validated_gmp32","submitted"};
            for(int s=0;s<3;++s){QJsonArray classes;
                for(int q=0;q<5;++q){QJsonArray windows;
                    for(const auto& c:cells[s][q])windows.append(QJsonObject{{"count",c.available?QJsonValue(QString::number(c.count)):QJsonValue(QJsonValue::Null)},{"complete",c.complete}});
                    classes.append(windows);
                }stages.insert(names[s],classes);
            }
            return {{"schema","horizon-measured-proof-windows-v1"},{"scope",scope},{"producer_tick_ms",qint64(tick)},
                {"classes_exact_n_of_7",QJsonArray{5,6,7}},{"windows_ms",QJsonArray{1000,60000,300000,3600000}},
                {"classes_scientific_at_least_n",QJsonArray{8,9}},
                {"scientific_scope","GMP64 extensions; sent refers to the same Q7 network share, not an extra share"},
                {"last_coverage_boundary",reason},{"counts",stages}};
        }
    };
    void bind(QString identity, quint64 now) {
        if(identity==m_scope)return;
        m_scope=std::move(identity);m_events.clear();m_seen.clear();
        m_known.fill(false);m_fault.fill(false);m_since.fill(now);
        m_scienceKnown.fill(false);m_scienceFault.fill(false);m_scienceSince.fill(now);
        m_readable=false;m_caughtUp=false;m_lastPoll=now;m_reason="startup";
    }
    void gap(quint64 now, const QString& reason) {
        for(auto& since:m_since)since=std::max(since,now);
        for(auto& since:m_scienceSince)since=std::max(since,now);
        m_reason=reason;
    }
    void source(bool readable,bool caughtUp,quint64 now) {
        if(m_lastPoll && now>m_lastPoll+5000)gap(now,"observer gap");
        if(!readable || !caughtUp)gap(now,readable?"journal catch-up / partial write":"source unavailable");
        m_readable=readable;m_caughtUp=caughtUp;m_lastPoll=now;
        expire(now);
    }
    // Manifest identity (GPU/PID/birth/runtime) is verified by the attachment.
    // Event keys add work, template and full nonce; retransmissions are one proof.
    bool consume(const QJsonObject& event,quint64 now) {
        const QString phase=event.value("phase").toString();
        Stage stage;
        if(phase=="share_proof_admitted")stage=Validated;
        else if(phase=="share_submitted")stage=Submitted;
        else return false; // There is no qualified pre-validation Qn source yet.
        const qint64 tick=event.value("event_tick_ms").toInteger(-1);
        const int primes=event.value("prime_count").toInt(-1);
        const auto work=event.value("work_id").toString();
        const auto templ=event.value("template_id").toString();
        const auto nonce=event.value("nonce_v1_uint256_hex").toString().toLower();
        bool nonceOk=nonce.size()==64;
        for(const QChar c:nonce)nonceOk=nonceOk&&((c>='0'&&c<='9')||(c>='a'&&c<='f'));
        if(tick<0 || quint64(tick)>now || work.isEmpty() || templ.isEmpty() || !nonceOk || primes<0 || primes>7) {
            m_since[stage]=now;m_reason="unclassified / malformed proof event";return false;
        }
        if(stage==Validated && event.value("proof_scope").toString()!=
            "individual_gmp32_min5_with_holes_not_stage_coverage") {
            m_since[stage]=now;m_reason="unqualified validation scope";return false;
        }
        m_known[stage]=true;
        const bool science=event.value("science_qualified").toBool() &&
            event.value("science_scope").toString()=="gmp64_extended_tuple_not_certificate";
        const int scienceLength=science?event.value("science_length").toInt(-1):0;
        if(science && !((primes<7&&scienceLength==0)||(primes==7&&scienceLength>=7&&scienceLength<=9))){
            m_scienceFault[stage]=true;m_reason="invalid scientific classification";
        }
        if(science){if(!m_scienceKnown[stage])m_scienceSince[stage]=now;m_scienceKnown[stage]=true;}
        else if(m_scienceKnown[stage]){m_scienceKnown[stage]=false;m_scienceSince[stage]=now;m_reason="scientific association unavailable";}
        if(now-quint64(tick)>5000){m_since[stage]=now;m_scienceSince[stage]=now;m_reason="late producer event";}
        if(now-quint64(tick)>=Hour)return false;
        // Length framing prevents ambiguous separators in externally supplied IDs.
        const QString key=QString::number(stage)+":"+QString::number(work.size())+":"+work+
            QString::number(templ.size())+":"+templ+":"+nonce;
        const auto prior=m_seen.find(key);
        if(prior!=m_seen.end()) {
            if(prior->primes!=primes){m_fault[stage]=true;m_reason="conflicting proof classification";}
            if(science&&prior->science&&scienceLength!=prior->scienceLength){m_scienceFault[stage]=true;m_reason="conflicting scientific classification";}
            if(science&&!prior->science){
                prior->science=true;prior->scienceLength=scienceLength;m_scienceSince[stage]=now;
                const auto range=m_events.equal_range(prior->tick);
                for(auto i=range.first;i!=range.second;++i)if(i->second.key==key){i->second.science=true;i->second.scienceLength=scienceLength;}
            }
            return false;
        }
        expire(now);
        if(m_events.size()>=Capacity) {
            gap(now,"bounded buffer capacity");
            auto oldest=m_events.begin();m_seen.remove(oldest->second.key);m_events.erase(oldest);
        }
        const Event value{key,stage,primes,quint64(tick),science,scienceLength};
        m_seen.insert(key,value);m_events.emplace(quint64(tick),value);
        return true;
    }
    Snapshot snapshot(quint64 now) const {
        Snapshot out;out.scope=m_scope;out.reason=m_reason;out.tick=now;
        for(int s=0;s<3;++s)for(int q=0;q<5;++q)for(int w=0;w<4;++w) {
            auto& cell=out.cells[s][q][w];
            const auto since=q<3?m_since[s]:m_scienceSince[s];
            cell.available=m_known[s]&&!m_fault[s]&&m_readable&&!m_scope.isEmpty() &&
                (q<3||(m_scienceKnown[s]&&!m_scienceFault[s]));
            cell.complete=cell.available&&m_caughtUp&&now>=since&&now-since>=Windows[w];
        }
        for(const auto& [tick,event]:m_events) {
            if(tick>now || event.primes<5 || event.primes>7)continue;
            for(int w=0;w<4;++w)if(now-tick<Windows[w]){
                ++out.cells[event.stage][event.primes-5][w].count;
                if(event.science&&event.scienceLength>=8)++out.cells[event.stage][3][w].count;
                if(event.science&&event.scienceLength>=9)++out.cells[event.stage][4][w].count;
            }
        }
        return out;
    }
    size_t retained() const { return m_events.size(); }
private:
    struct Event { QString key;Stage stage;int primes;quint64 tick;bool science{};int scienceLength{}; };
    void expire(quint64 now) {
        while(!m_events.empty() && m_events.begin()->first<=now && now-m_events.begin()->first>=Hour) {
            m_seen.remove(m_events.begin()->second.key);m_events.erase(m_events.begin());
        }
    }
    QString m_scope,m_reason;
    std::multimap<quint64,Event> m_events;
    QHash<QString,Event> m_seen;
    std::array<bool,3> m_known{},m_fault{};
    std::array<bool,3> m_scienceKnown{},m_scienceFault{};
    std::array<quint64,3> m_since{};
    std::array<quint64,3> m_scienceSince{};
    bool m_readable{},m_caughtUp{};
    quint64 m_lastPoll{};
};
