#pragma once
#include <QString>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <cmath>
#include <optional>

// One completed producer interval, shared by CPU observer and GPU cards.
// No EMA, rolling window, interpolation or component-clock substitution.
class RiecoinLiveRate {
    QString scope;
    double entered{}, wall{};
    std::optional<double> physical;
    bool anchored{};
public:
    struct Rates { std::optional<double> candidates, prps; double seconds{}; };
    void clear() { scope.clear(); physical.reset(); anchored=false; }
    Rates observe(const QString& identity, double count,
                  std::optional<double> totalPhysicalPrps, double seconds) {
        Rates result;
        if(identity.isEmpty() || !std::isfinite(count) || count<0. ||
           !std::isfinite(seconds) || seconds<=0.) { clear(); return result; }
        if(totalPhysicalPrps && (!std::isfinite(*totalPhysicalPrps) ||
                                *totalPhysicalPrps<count)) totalPhysicalPrps.reset();
        const bool reset=!anchored || scope!=identity || count<entered || seconds<=wall ||
                         seconds-wall>6. || (physical && totalPhysicalPrps && *totalPhysicalPrps<*physical);
        if(!reset) {
            result.seconds=seconds-wall;
            const double candidateRate=(count-entered)/result.seconds;
            if(std::isfinite(candidateRate))result.candidates=candidateRate;
            if(physical && totalPhysicalPrps) {
                const double prpRate=(*totalPhysicalPrps-*physical)/result.seconds;
                if(std::isfinite(prpRate))result.prps=prpRate;
            }
        }
        // Always advance: the next value can never hide a multi-interval mean.
        scope=identity;entered=count;wall=seconds;physical=totalPhysicalPrps;anchored=true;
        return result;
    }
};

// Qualified R202 schema: member_tested contains physical Q1..Q6 tests.
// Certificates/classifications are not tests; seven items remain ambiguous.
inline bool riecoinPhysicalPrpCount(double q0Entered, const QJsonValue& value, double& result) {
    if(!std::isfinite(q0Entered) || q0Entered<0.)return false;
    const auto array=value.isArray()?value.toArray():QJsonDocument::fromJson(value.toString().toUtf8()).array();
    if(array.size()!=6)return false;
    result=q0Entered;
    for(const auto& item:array) {
        bool ok=item.isDouble();const double n=ok?item.toDouble():item.toString().toDouble(&ok);
        if(!ok || !std::isfinite(n) || n<0.)return false;
        result+=n;
    }
    return std::isfinite(result);
}
