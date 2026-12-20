#pragma once

struct FrontierGaugeGeometry {
    double centerX{0.0};
    double meterWidth{0.0};
    double ringTop{0.0};
    double ringBottom{0.0};
    double labelLeft{0.0};
    double labelTop{0.0};
    double labelRight{0.0};
    double labelBottom{0.0};
    double centerTextGuardRadius{0.0};
    double needleInnerRadius{0.0};
};

inline FrontierGaugeGeometry FrontierGaugeGeometryForCard(double cardLeft,
                                                           double cardWidth,
                                                           int index,
                                                           int count,
                                                           double centerY,
                                                           double radius)
{
    const double meterWidth = (cardWidth - 22.0) / count;
    const double centerX = cardLeft + 11.0 + meterWidth * (index + 0.5);
    const double labelWidth = meterWidth - 4.0;
    return {
        centerX,
        meterWidth,
        centerY - radius,
        centerY + radius,
        centerX - labelWidth / 2.0,
        centerY + radius + 4.0,
        centerX + labelWidth / 2.0,
        centerY + radius + 18.0,
        22.0,
        23.0,
    };
}
