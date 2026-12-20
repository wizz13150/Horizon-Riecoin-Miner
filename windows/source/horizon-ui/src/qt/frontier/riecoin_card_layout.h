#pragma once

#include <QFont>
#include <QFontMetricsF>
#include <QLocale>
#include <QRectF>
#include <QString>
#include <algorithm>
#include <cmath>
#include "horizon_device_visuals.h"
#include "gauge_layout.h"

// One geometry for painting and hit testing. Labels occupy the open bottom of
// each arc; details have dedicated rows rather than competing with the meters.
namespace RiecoinCardLayout {
inline constexpr qreal BrandHeight = 48;
inline constexpr qreal SummaryTop = BrandHeight + 4;
inline constexpr qreal SummaryHeight = 36;
inline constexpr qreal CardTop = SummaryTop + SummaryHeight + 8;
inline constexpr qreal Height = 162;
// Keep measured tables/r0-r6 in the content, even in a short host window.
// The containing page scrolls vertically instead of dropping those metrics.
inline constexpr int SurfaceMinimumHeight = 700;
inline constexpr qreal RailTop = CardTop + Height + 15;
inline constexpr qreal RailHeight = 62;
inline constexpr qreal GraphTop = RailTop + RailHeight + 10;
inline constexpr qreal Radius = 22;
inline constexpr qreal DetailTop = 112;
inline constexpr qreal DetailLineHeight = 19;
inline QFont font(int pixels = 12, bool bold = false) {
    QFont value=HorizonDeviceVisuals::font(pixels,QFont::DemiBold,true,true);
    value.setPixelSize(pixels); value.setBold(bold); return value;
}
struct Gauge { QRectF ring; QRectF value; QRectF label; QRectF hit; };
inline Gauge gauge(const QRectF& card, int index, int count=8) {
    const auto layout=FrontierGaugeGeometryForCard(card.left(),card.width(),index,count,card.top()+(card.height()<340?57.:70.),card.height()<340?18.:Radius);
    const qreal width=layout.meterWidth;
    const QPointF center(layout.centerX,card.top()+(card.height()<340?57.:70.));
    const qreal radius = card.height()<340?18.:Radius;
    const QRectF ring(center.x()-radius, center.y()-radius, radius*2, radius*2);
    const QRectF value(center.x()-20, center.y()-9, 40, 18);
    const QRectF label(center.x()-width/2+2, center.y()+radius-3, width-4, 14);
    return {ring, value, label, ring.united(label).adjusted(-3,-3,3,3)};
}
inline QString compact(double number) {
    if (!std::isfinite(number) || number < 0) return QStringLiteral("—");
    if (number == 0) return QStringLiteral("0");
    static constexpr const char* suffix[] = {"", "K", "M", "B", "T", "P", "E"};
    int scale = 0;
    while (number >= 999.5 && scale < 6) { number /= 1000; ++scale; }
    if (number >= 1000 || number < .001)
        return QLocale::c().toString(number * std::pow(1000., scale), 'e', 1)
            .replace(QStringLiteral("e-0"),QStringLiteral("e-"))
            .replace(QStringLiteral("e+0"),QStringLiteral("e+"));
    const int digits = number >= 100 ? 0 : number >= 10 ? 1 : number >= 1 ? 2
        : static_cast<int>(std::ceil(-std::log10(number))) + 2;
    return QLocale::c().toString(number, 'f', digits) + QLatin1String(suffix[scale]);
}
inline QString compact(const QString& raw) {
    QString number = raw.trimmed();
    QString suffix;
    if (number.endsWith(QLatin1Char('%'))) { suffix=QStringLiteral("%"); number.chop(1); }
    if (number.endsWith(QStringLiteral(" MiB"))) number.chop(4);
    bool ok=false;
    const double value=QLocale(QLocale::English, QLocale::UnitedStates).toDouble(number, &ok);
    return ok ? compact(value)+suffix : raw;
}
// Candidate rates have no useful hard maximum and may change by orders of
// magnitude as engines improve.  A fixed or peak-following linear scale either
// saturates or appears to empty when it rescales.  Keep one monotone logarithmic
// visual law for every CPU/GPU instead; the exact compact value remains primary.
inline double rateFraction(double candidatesPerSecond) {
    if (!std::isfinite(candidatesPerSecond) || candidatesPerSecond <= 0.0) return 0.0;
    constexpr double visualCeiling = 10'000'000.0;
    return std::clamp(std::log1p(candidatesPerSecond) / std::log1p(visualCeiling),
                      0.08, 1.0);
}
// The live card is deliberately the raw rate of the latest telemetry interval:
// no cumulative average, EMA, smoothing window, component-rate clamp or
// outlier substitution.  Counter monotonicity and a positive interval are the
// only admissibility conditions.  A caller must advance the anchor after every
// observation so the value can never silently become a multi-interval average.
inline bool instantaneousDeltaRate(double previousEntered, double previousWall,
                                   double entered, double wall, double& rate) {
    if (!std::isfinite(previousEntered) || !std::isfinite(previousWall) ||
        !std::isfinite(entered) || !std::isfinite(wall) ||
        entered < previousEntered || wall <= previousWall) return false;
    rate = (entered - previousEntered) / (wall - previousWall);
    return std::isfinite(rate) && rate >= 0.0;
}
inline QFont fittedFont(const QString& text, const QRectF& bounds) {
    QFont value=font(13,true);
    while(value.pixelSize()>9 && QFontMetricsF(value).horizontalAdvance(text)>bounds.width())
        value.setPixelSize(value.pixelSize()-1);
    return value;
}
}
