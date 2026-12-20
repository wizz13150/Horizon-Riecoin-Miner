#pragma once
#include <QHash>
#include <QJsonDocument>
#include <QJsonArray>
#include <QLocale>
#include <array>
#include <cmath>
inline std::array<QString,7> riecoinMeasuredRatios(const QHash<QString,QString>& metrics){
    std::array<QString,7> out;out.fill(QStringLiteral("—"));
    const auto ratio=[](double tested,double passed){return std::isfinite(tested)&&std::isfinite(passed)&&passed>0&&tested>=passed?QLocale::c().toString(tested/passed,'f',2):QStringLiteral("—");};
    bool enteredOk=false,passedOk=false;
    const double entered=QLocale::c().toDouble(metrics.value("q0_entered"),&enteredOk),passed=QLocale::c().toDouble(metrics.value("q0_passed"),&passedOk);
    if(enteredOk&&passedOk)out[0]=ratio(entered,passed);
    else{bool ok=false;const double r=QLocale::c().toDouble(metrics.value("r"),&ok);if(ok&&std::isfinite(r)&&r>=1)out[0]=QLocale::c().toString(r,'f',2);}
    // A certified composite is a logical failure, not an executed PRP. Keep
    // r honest when a sieve certificate removes work from the PRP numerator.
    const auto tests=QJsonDocument::fromJson(metrics.value(metrics.contains("member_classified")?"member_classified":"member_tested").toUtf8()).array();
    const auto passes=QJsonDocument::fromJson(metrics.value("member_prp_passed").toUtf8()).array();
    if(tests.size()==6&&passes.size()==6)for(int i=0;i<6;++i){
        bool a=false,b=false;const double x=tests[i].toVariant().toString().toDouble(&a),y=passes[i].toVariant().toString().toDouble(&b);
        if(a&&b)out[i+1]=ratio(x,y);
    }
    return out; // No r*, stage-survival ratio, model or missing-data zero substitution.
}
