#pragma once
#include <QString>

namespace RiecoinCpuProfile {
struct Profile { bool valid{}; QString backendSha, stageSha, label; };
inline Profile select(const QString& flag, const QString& defaultBackend,
                      const QString& defaultStage, bool min5Supported) {
    if(flag.isEmpty() || flag==QLatin1String("0"))
        return {true,defaultBackend,defaultStage,QStringLiteral("BRONZE STRICT")};
    if(flag!=QLatin1String("1") || !min5Supported) return {};
    return {true,
        QStringLiteral("A47E0F5D39329E7B2B415ED6B64D4C49BDE14B6E09205AF7E4D46FAAEED2DD79"),
        QStringLiteral("3753336976FC5CD0A7614A2F9F5AEB37A9FB92AE3EE44CF87BC1FF8F9227C9B8"),
        QStringLiteral("BRONZE MIN5 TAIL")};
}
}
