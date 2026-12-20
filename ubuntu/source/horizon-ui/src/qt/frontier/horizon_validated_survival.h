#pragma once
#include "riecoin_measured_yield.h"
#include "horizon_device_visuals.h"
#include <QPainter>
#include <QPainterPath>
#include <QVector>
#include <cmath>
namespace HorizonValidatedSurvival {
struct Lane {QString name;QColor color;RiecoinMeasuredYield::Snapshot values;};
inline QRectF plotRect(const QRectF& area){return area.width()<650?area.adjusted(16,24,-24,-18):area.adjusted(38,22,-245,-16);}
inline QString tooltip(const QPointF& position,const QRectF& area,const QVector<Lane>& lanes){
    if(!area.contains(position))return {};
    const auto plot=plotRect(area);
    const int q=std::clamp(int(std::llround((position.x()-plot.left())*4/std::max(1.,plot.width()))),0,4);
    QString text=QStringLiteral("Q%1 · individually validated · last 1 h observed\nCounts are measured, not estimated. * = partial observation; N/D is not zero.").arg(q+5);
    for(const auto& lane:lanes){const auto c=lane.values.cells[RiecoinMeasuredYield::Validated][q][3];
        text+=QStringLiteral("\n%1: %2").arg(lane.name,c.available?QString::number(c.count)+(c.complete?"":"*"):"N/D");}
    text+=QStringLiteral("\nConfirmed blocks: N/D — current attachment does not provide a block-confirmation event.\nA local Q7 proof is a block candidate, not evidence of network acceptance. A generic pool share ACK alone does not identify a confirmed block.\nQ8/Q9 are scientific extensions, not extra block rewards. GMP validation is not a primality certificate.");
    return text;
}
inline void draw(QPainter& p,const QRectF& area,const QVector<Lane>& lanes){
    p.save();p.setClipRect(area);p.setPen(QPen(QColor("#28515b"),1));p.drawLine(area.topLeft(),area.topRight());
    auto font=HorizonDeviceVisuals::font(12,QFont::DemiBold,true,true);font.setPixelSize(12);p.setFont(font);p.setPen(QColor("#bcd8dc"));
    p.drawText(area.adjusted(0,3,0,0),Qt::AlignTop,area.width()<650?"Q5…Q9 VALIDATED · observed 1 h · * partial":"VALIDATED RESULTS · Q5…Q9 · last 1 h observed · * partial · independent log scale");
    const QRectF plot=plotRect(area);
    double maximum=1.;bool any=false;
    for(const auto& lane:lanes)for(int q=0;q<5;++q){const auto c=lane.values.cells[RiecoinMeasuredYield::Validated][q][3];if(c.available){any=true;maximum=std::max(maximum,std::log10(double(c.count)+1));}}
    for(int q=0;q<5;++q){const double x=plot.left()+plot.width()*q/4.;p.setPen(QColor("#21414b"));p.drawLine(QPointF(x,plot.top()),QPointF(x,plot.bottom()));p.setPen(QColor("#9cbfc7"));p.drawText(QRectF(x-22,plot.bottom()+1,44,15),Qt::AlignCenter,QStringLiteral("Q%1").arg(q+5));bool known=false;for(const auto& lane:lanes)known|=lane.values.cells[RiecoinMeasuredYield::Validated][q][3].available;if(any&&!known&&q>=3)p.drawText(QRectF(x-22,plot.top()+8,44,15),Qt::AlignCenter,"N/D");}
    if(!any){p.setPen(QColor("#91acb4"));p.drawText(plot,Qt::AlignCenter,"N/D — waiting for qualified validation events");}
    int row=0;
    for(const auto& lane:lanes){
        QPainterPath path;bool connected=false;QStringList counts;
        for(int q=0;q<5;++q){const auto c=lane.values.cells[RiecoinMeasuredYield::Validated][q][3];counts.append(c.available?QString::number(c.count)+(c.complete?"":"*"):"N/D");if(!c.available){connected=false;continue;}
            const QPointF point(plot.left()+plot.width()*q/4.,plot.bottom()-std::log10(double(c.count)+1)/maximum*plot.height());
            if(connected)path.lineTo(point);else path.moveTo(point);connected=true;
            p.setPen(lane.color);p.setBrush(lane.color);p.drawEllipse(point,3,3);
            const QString count=QString::number(c.count)+(c.complete?QString{}:QStringLiteral("*"));
            const qreal labelWidth=QFontMetricsF(p.font()).horizontalAdvance(count)+6.;
            const qreal labelX=q==4?point.x()-labelWidth-7.:point.x()+7.;
            const qreal labelY=std::clamp(point.y()-18.+row*12.,plot.top(),plot.bottom()-14.);
            const QRectF labelBox(labelX,labelY,labelWidth,15.);
            p.fillRect(labelBox.adjusted(-1,0,1,0),QColor("#041820"));
            p.drawText(labelBox,Qt::AlignCenter,count);
        }
        p.setPen(QPen(lane.color,1.8,Qt::DashLine));p.setBrush(Qt::NoBrush);p.drawPath(path);
        p.setPen(lane.color);QString label=lane.name;label.remove("NVIDIA GeForce ");const QString text=label+"  "+counts.join(" / ");
        if(area.width()>=650)p.drawText(QRectF(plot.right()+16,plot.top()+row*17,225,17),Qt::AlignVCenter,QFontMetrics(p.font()).elidedText(text,Qt::ElideRight,225));++row;
    }
    p.setPen(QColor("#91acb4"));if(area.width()>=650)p.drawText(QRectF(plot.right()+16,area.bottom()-17,225,17),Qt::AlignVCenter,"BLOCKS N/D · details on hover");
    p.restore();
}
}
