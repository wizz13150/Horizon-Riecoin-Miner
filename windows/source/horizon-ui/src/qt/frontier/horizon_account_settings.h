#pragma once
#include <QWidget>
#include <QFormLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QLabel>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <functional>

// One native settings component for coin accounts. Never starts/restarts a
// miner. Running sessions keep their captured credentials until their stop.
class HorizonAccountSettings final : public QWidget {
public:
    explicit HorizonAccountSettings(const QString& coin,QWidget* parent=nullptr,
                                   std::function<void()> saved={}) : QWidget(parent) {
        const QString directory=qEnvironmentVariable("HORIZON_RELEASE_DATA");
        auto* form=new QFormLayout(this);
        auto* title=new QLabel(coin.toUpper()+QStringLiteral(" · ACCOUNT SETTINGS"),this);
        title->setStyleSheet("color:#69efc5;font-weight:700;");form->addRow(title);
        QString initialError;
        const auto initial=read(QDir(directory).filePath("settings.json"),initialError);
        QHash<QString,QLineEdit*> fields;
        auto field=[&](const QString& key,const QString& label,const QString& fallback=QString{},bool secret=false){
            auto* input=new QLineEdit(initial.value(key).toString(fallback),this);
            input->setObjectName(key);if(secret)input->setEchoMode(QLineEdit::Password);
            fields.insert(key,input);form->addRow(label,input);
        };
        if(coin=="riecoin") {
            field("riecoin_host","Pool host","Stelo.xyz");field("riecoin_port","Pool port","2005");
            field("riecoin_address","Payout address");field("riecoin_worker","Pool login / worker");
            field("riecoin_password","Pool password",{},true);
        } else {
            field("primecoin_address","Primecoin payout address");field("primecoin_worker","Worker name","Horizon");
            field("primecoin_pool_account","CoinsForAll login (case-sensitive)");
            auto* pool=new QLabel("Pool: coinsforall.io:6680 · X153 GPU engine. Set your payout address on the pool website too; the login is not your public display name.",this);pool->setWordWrap(true);form->addRow(pool);
        }
        auto* notice=new QLabel("Saved in your private profile. Credentials are not encrypted. Changes apply at the next start; no miner starts automatically.",this);
        notice->setWordWrap(true);form->addRow(notice);
        auto* save=new QPushButton("SAVE ACCOUNT",this);save->setObjectName("saveCoinAccount");form->addRow(save);
        auto* status=new QLabel(directory.isEmpty()?"Portable profile unavailable":initialError,this);status->setObjectName("accountSaveStatus");status->setWordWrap(true);form->addRow(status);
        save->setEnabled(!directory.isEmpty()&&initialError.isEmpty());
        connect(save,&QPushButton::clicked,this,[=]{
            QString error;
            auto settings=read(QDir(directory).filePath("settings.json"),error);
            if(!error.isEmpty()){status->setText(error);return;}
            for(auto it=fields.cbegin();it!=fields.cend();++it){
                const QString value=it.value()->text().trimmed();
                if(value.contains('\n')||value.contains('\r')||value.contains(QChar(0))){status->setText("Invalid control character in account field.");return;}
                settings.insert(it.key(),value);
            }
            if(coin=="riecoin") {
                bool valid=false;const int port=settings["riecoin_port"].toString().toInt(&valid);
                if(!valid||port<1||port>65535||settings["riecoin_host"].toString().isEmpty()){status->setText("Enter a pool host and a port from 1 to 65535.");return;}
                const QString credential=QDir(directory).filePath("riecoin-account.conf");
                const QByteArray account=(QStringLiteral("mode=pool\nhost=%1\nport=%2\npayout_address=%3\nusername=%4\npassword=%5\n")
                    .arg(settings["riecoin_host"].toString(),QString::number(port),settings["riecoin_address"].toString(),settings["riecoin_worker"].toString(),settings["riecoin_password"].toString())).toUtf8();
                auto pool=read(QDir(directory).filePath("riecoin-pool.json"),error);
                if(!error.isEmpty()){status->setText(error);return;}
                pool.insert("schema","riecoin-pool-config-v1");pool.insert("network","mainnet");
                pool.insert("host",settings["riecoin_host"]);pool.insert("port",port);
                pool.insert("payout_address",settings["riecoin_address"]);pool.insert("credential_source",credential);
                pool.insert("network_mining_enabled",!settings["riecoin_address"].toString().isEmpty()&&!settings["riecoin_worker"].toString().isEmpty());
                pool.insert("observability_gate","ready-full-horizon-network-runtime");
                if(!write(credential,account)||!write(QDir(directory).filePath("riecoin-pool.json"),QJsonDocument(pool).toJson()))error="Account files could not be saved. Do not start until saving succeeds.";
            } else {
                auto config=read(QDir(directory).filePath("primecoin.json"),error);
                if(!error.isEmpty()){status->setText(error);return;}
                config.insert("address",settings["primecoin_address"]);config.insert("worker",settings["primecoin_worker"]);
                config.insert("pool_account",settings["primecoin_pool_account"]);
                config.insert("pool_host","coinsforall.io");config.insert("pool_port",6680);
                if(!write(QDir(directory).filePath("primecoin.json"),QJsonDocument(config).toJson()))error="Primecoin account could not be saved.";
            }
            if(error.isEmpty()&&!write(QDir(directory).filePath("settings.json"),QJsonDocument(settings).toJson()))error="Settings could not be saved. Retry before starting a miner.";
            if(!error.isEmpty()){status->setText(error);return;}
            if(coin=="riecoin")qputenv("HORIZON_RIECOIN_PAYOUT_ADDRESS",settings["riecoin_address"].toString().toUtf8());
            status->setText("SAVED · applies at next start. Use the ON button in MINING.");
            if(saved)saved();
        });
    }
private:
    // RC3:PROFILE-PRESERVE — missing is new; unreadable/corrupt is not empty.
    // Refuse the whole save before touching account files in the latter case.
    static QJsonObject read(const QString& path,QString& error){
        QFile file(path);if(!file.exists())return {};
        if(!file.open(QIODevice::ReadOnly)||file.size()>262144){error="Account file cannot be read safely; nothing was overwritten: "+path;return {};}
        const auto bytes=file.read(262145);QJsonParseError parse;
        const auto document=QJsonDocument::fromJson(bytes,&parse);
        if(file.error()!=QFile::NoError||bytes.size()>262144||parse.error!=QJsonParseError::NoError||!document.isObject()){
            error="Invalid account file; preserve it and restore a valid backup before saving: "+path;return {};
        }
        return document.object();
    }
    static bool write(const QString& path,const QByteArray& bytes){QSaveFile file(path);return file.open(QIODevice::WriteOnly)&&file.write(bytes)==bytes.size()&&file.commit();}
};
