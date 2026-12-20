#pragma once
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
inline bool HorizonNativeCpuPayload(const QString& app,QString& exe,QString& sha) {
    QFile file(QDir(app).filePath("native-cpu/package.json"));
    if(!file.open(QIODevice::ReadOnly)||file.size()>8192)return false;
    const auto obj=QJsonDocument::fromJson(file.readAll()).object();
    const auto name=obj.value("executable").toString();
    if(name.isEmpty()||QFileInfo(name).fileName()!=name)return false;
    exe=QDir(app).filePath("native-cpu/"+name);sha=obj.value("sha256").toString();
    return QFileInfo(exe).isExecutable()&&sha.size()==64;
}
