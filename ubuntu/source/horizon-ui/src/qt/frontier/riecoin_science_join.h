#pragma once
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

// Attach independently GMP64-replayed extensions to the SAME individually
// admitted proof. No file timestamp, V7 count, or pool ACK becomes a Q8/Q9.
class RiecoinScienceJoin {
    struct Cursor { qint64 position{}; };
    QHash<QString,Cursor> files;
    QHash<QString,QJsonObject> proofs;
    static QString key(const QJsonObject& e) {
        const auto work=e.value("work_id").toString(),templ=e.value("template_id").toString();
        return QString::number(work.size())+":"+work+QString::number(templ.size())+":"+templ+":"+
            e.value("nonce_v1_uint256_hex").toString().toLower();
    }
public:
    void clear(){files.clear();proofs.clear();}
    static QJsonObject qualify(const QJsonObject& r,const QJsonObject& m) {
        if(r.value("schema").toString()!="riecoin-exact-result-v1" ||
           r.value("event").toString()!="exact_constellation" ||
           r.value("proof_state").toString()!="riecoin_v1_min5_exact_32_rounds" ||
           r.value("terminal_status").toString()!="proof_complete" ||
           r.value("runtime_sha256").toString().compare(m.value("stage_sha256").toString(),Qt::CaseInsensitive)!=0 ||
           r.value("gpu_uuid").toString().compare(m.value("gpu_uuid").toString(),Qt::CaseInsensitive)!=0 ||
           r.value("strict_science_verifier").toString()!="gmp_probab_prime_64_rare_tail" ||
           r.value("strict_science_scope").toString()!="independent_probable_prime_replay_not_certificate")return {};
        const int n=r.value("prime_count").toInt(-1),len=r.value("strict_science_length").toInt(-1);
        const int pattern=r.value("pattern").toInt(-1);
        if(n<5||n>7||pattern<0||pattern>1)return {};
        const QJsonArray q7=pattern==0?QJsonArray{0,2,6,8,12,18,20}:QJsonArray{0,2,8,12,14,18,20};
        if(r.value("offsets").toArray()!=q7)return {};
        const auto offsets=r.value("strict_science_offsets").toArray();
        if(n<7){
            if(len!=0||r.value("strict_science_q7_replayed").toBool()||!offsets.isEmpty())return {};
        }else{
            if(len<7||len>9||!r.value("strict_science_q7_replayed").toBool())return {};
            QJsonArray expected=q7;
            if(pattern==0){if(len>=8)expected.append(26);if(len>=9)expected.append(30);}
            else{if(len>=8)expected.prepend(-6);if(len>=9)expected.prepend(-10);}
            if(offsets!=expected)return {};
        }
        return {{"science_qualified",true},{"science_length",len},{"science_prime_count",n},
            {"science_scope","gmp64_extended_tuple_not_certificate"}};
    }
    QJsonObject enrich(QJsonObject e,const QJsonObject& m) {
        for(const auto* field:{"science_qualified","science_length","science_prime_count","science_scope"})e.remove(field);
        const auto phase=e.value("phase").toString();
        if(phase!="share_proof_admitted"&&phase!="share_submitted")return e;
        const auto wanted=key(e);
        if(!proofs.contains(wanted)&&phase=="share_proof_admitted"){
            const QString work=e.value("work_id").toString();
            bool safe=!work.isEmpty()&&work!="."&&work!="..";
            for(const auto c:work)safe=safe&&(c.isLetterOrNumber()||c=='-'||c=='_'||c=='.');
            if(!safe)return e;
            const QFileInfo protocol(m.value("protocol_events").toString());
            const QDir directory(protocol.absolutePath()+"/runs/"+work);
            const QFileInfo dirInfo(directory.absolutePath()),info(directory.filePath("results.jsonl"));
            const auto admission=QDir::cleanPath(e.value("admission_journal").toString());
            if(admission.compare(QDir::cleanPath(directory.filePath("proof-admissions.jsonl")),Qt::CaseInsensitive)!=0 ||
               !info.isFile()||info.isSymLink()||dirInfo.isSymLink()||
               dirInfo.canonicalFilePath().compare(dirInfo.absoluteFilePath(),Qt::CaseInsensitive)!=0 ||
               info.size()>8*1024*1024)return e;
            if(files.size()>=64&&!files.contains(info.absoluteFilePath()))files.clear();
            auto& cursor=files[info.absoluteFilePath()];
            QFile file(info.absoluteFilePath());if(!file.open(QIODevice::ReadOnly))return e;
            if(cursor.position>file.size())return e; // immutable admission source cannot shrink
            if(!file.seek(cursor.position))return e;
            qint64 bytes=0;
            while(!file.atEnd()&&bytes<2*1024*1024){
                const auto start=file.pos();const auto line=file.readLine(65537);
                if(!line.endsWith('\n')){file.seek(start);break;}
                cursor.position=file.pos();bytes+=line.size();if(line.size()>65536)continue;
                QJsonParseError error;const auto doc=QJsonDocument::fromJson(line,&error);
                if(error.error!=QJsonParseError::NoError||!doc.isObject())continue;
                const auto record=doc.object();if(record.value("work_id").toString()!=work)continue;
                const auto metadata=qualify(record,m);if(metadata.isEmpty())continue;
                if(proofs.size()>=32768)proofs.clear(); // missing association stays N/D, never inferred
                const auto recordKey=key(record);
                // A conflicting duplicate stays unavailable for this run.
                if(proofs.contains(recordKey)&&proofs.value(recordKey)!=metadata)proofs.insert(recordKey,{});
                else if(!proofs.contains(recordKey))proofs.insert(recordKey,metadata);
            }
        }
        const auto metadata=proofs.value(wanted);
        if(metadata.value("science_prime_count").toInt(-1)!=e.value("prime_count").toInt(-2))return e;
        for(auto i=metadata.begin();i!=metadata.end();++i)e.insert(i.key(),i.value());
        return e;
    }
};
