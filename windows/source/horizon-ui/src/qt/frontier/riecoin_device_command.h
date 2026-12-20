#pragma once
#include <QDir>
#include <QStringList>

struct RiecoinDeviceCommand {
    QString program;
    QStringList arguments;
    QString script;
};

inline RiecoinDeviceCommand riecoinDeviceCommand(bool windows, const QString& app,
        const QString& gpu, bool running, const QString& windowsRoot,
        const QString& windowsScriptOverride = {}) {
    const QString action = running ? QStringLiteral("stop") : QStringLiteral("start");
    if (windows) {
        const QString script = windowsScriptOverride.isEmpty()
            ? QDir(app).filePath(QStringLiteral("riecoin-device-control.ps1"))
            : windowsScriptOverride;
        return {QDir(windowsRoot).filePath(QStringLiteral("System32/WindowsPowerShell/v1.0/powershell.exe")),
                {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"),
                 QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"),
                 QStringLiteral("-File"), script, QStringLiteral("-GpuUuid"), gpu,
                 QStringLiteral("-Action"), action}, script};
    }
    const QString script = QDir(app).filePath(QStringLiteral("linux-device-control.py"));
    return {QStringLiteral("python3"), {script, QStringLiteral("riecoin"),
            QStringLiteral("--gpu"), gpu, QStringLiteral("--action"), action}, script};
}
