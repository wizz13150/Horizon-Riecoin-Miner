#pragma once
#include <QString>
#include <deque>
#include <optional>
#include <cmath>
// Completed one-shot stages publish c/s over stage wall and physical PRP per
// entered candidate separately. Use their measured ratio, not the faster
// component-clock PRP/s, when presenting the two wall rates side by side.
inline std::optional<double> riecoinCompletedWallPrp(double candidatesPerSecond,
                                                    double physicalPrpPerCandidate) {
    if(!std::isfinite(candidatesPerSecond) || candidatesPerSecond<0. ||
       !std::isfinite(physicalPrpPerCandidate) || physicalPrpPerCandidate<1.)return {};
    const double result=candidatesPerSecond*physicalPrpPerCandidate;
    return std::isfinite(result)?std::optional<double>(result):std::nullopt;
}
// Display-only rolling quotient of measured counter deltas / measured duration.
// Whole intervals only: no interpolation, EMA, or arithmetic mean of rates.
class RiecoinShortRate {
    struct Point {double count,seconds;};
    QString scope;std::deque<Point> points;
public:
    void clear(){scope.clear();points.clear();}
    double duration() const {return points.size()>1?points.back().seconds-points.front().seconds:0.;}
    std::optional<double> observe(const QString& identity,double count,double seconds){
        if(!std::isfinite(count)||!std::isfinite(seconds)||count<0||seconds<0){clear();return {};}
        if(identity!=scope||(!points.empty()&&(count<points.back().count||seconds<points.back().seconds||seconds-points.back().seconds>6.))){points.clear();scope=identity;}
        if(!points.empty()&&seconds==points.back().seconds){if(count!=points.back().count){clear();return {};}}
        else points.push_back({count,seconds});
        while(points.size()>2 && seconds-points[1].seconds>=5.)points.pop_front();
        while(points.size()>512)points.pop_front();
        if(points.size()<2||duration()<=0)return {};
        return (points.back().count-points.front().count)/duration();
    }
};
