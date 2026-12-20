#pragma once
#include <QFileInfo>
#include <QRegularExpression>
#include <QString>

// Display metadata only. Call after the observer verifies binary identity;
// never infer a version from a device name, a planned promotion or a run label.
inline QString riecoinRuntimeLabel(const QString& executable)
{
    if (executable.isEmpty()) return {};
    const QString basename = QFileInfo(executable).completeBaseName();
    static const QRegularExpression version(
        QStringLiteral("(?:^|[-_])([ar][0-9]+[a-z]*)(?=[-_.]|$)"),
        QRegularExpression::CaseInsensitiveOption);
    const auto match = version.match(basename);
    return match.hasMatch() ? match.captured(1).toUpper() : basename.left(48);
}
