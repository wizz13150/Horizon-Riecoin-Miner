#pragma once
#include "riecoin_measured_yield.h"
#include "horizon_device_visuals.h"
#include <QPainter>
#include <QFontMetrics>

namespace HorizonMeasuredYieldPanel {
inline QFont font(int px,bool bold=false) {
    auto f=HorizonDeviceVisuals::font(px,QFont::DemiBold,true,true);f.setPixelSize(px);f.setBold(bold);return f;
}
inline QRectF stageButton(const QRectF& area) {return QRectF(area.right()-117,area.top()+5,107,23);}
inline void draw(QPainter& p,const QRectF& area,const QColor& accent,
                 const RiecoinMeasuredYield::Snapshot& values={},
                 const QStringList& classes={"Q5","Q6","Q7"},
                 const QString& definition="Exactly 5 / 6 / 7 of 7 · validated: GMP32",
                 const QString& state={},int selectedStage=1,bool singleStage=false) {
    if(area.height()<48 || area.width()<160)return;
    p.save();p.setClipRect(area);p.setBrush(QColor("#03151d"));
    p.setPen(QPen(HorizonDeviceVisuals::alpha(accent,95),1));p.drawRoundedRect(area,9,9);
    p.setPen(accent);p.setFont(font(13,true));
    p.drawText(area.adjusted(10,5,-10,-5),Qt::AlignTop|Qt::AlignLeft,"MEASURED YIELD");
    if(singleStage || area.height()<79+classes.size()*3*14) {
        selectedStage=std::clamp(selectedStage,0,2);
        const std::array<QString,3> stages{"SEEN","VALIDATED","SENT"};
        const std::array<QString,4> windows{"1 s","1 min","5 min","1 h"};
        p.setBrush(QColor("#10303a"));p.setPen(QPen(accent,1));p.drawRoundedRect(stageButton(area),5,5);
        p.setFont(font(12,true));p.drawText(stageButton(area),Qt::AlignCenter,stages[selectedStage]+"  ›");
        const qreal label=43,col=(area.width()-label-12)/4;
        const bool extended=classes.size()>3;
        const bool compact=extended&&area.height()<155;
        const qreal top=compact?39.:extended?45.:50.;
        const qreal row=std::clamp((area.height()-top-(compact?20:24))/classes.size(),extended?qreal(13):qreal(17),qreal(26));
        p.setFont(font(12,true));p.setPen(QColor("#c5e0e6"));
        for(int w=0;w<4;++w)p.drawText(QRectF(area.left()+label+w*col,area.top()+(compact?26:extended?29:31),col,14),Qt::AlignCenter,windows[w]);
        for(int q=0;q<classes.size();++q){
            const qreal y=area.top()+top+q*row;
            p.fillRect(QRectF(area.left()+5,y,area.width()-10,row),q%2?QColor("#061d26"):QColor("#08212b"));
            p.setFont(font(extended?12:13,true));p.setPen(accent);p.drawText(QRectF(area.left()+9,y,label-9,row),Qt::AlignVCenter,classes[q]);
            for(int w=0;w<4;++w){const auto& c=values.cells[selectedStage][q][w];
                p.setPen(c.available?(c.complete?QColor("#f1fffa"):QColor("#ffcd83")):QColor("#76929c"));
                const QString count=c.available?QString::number(c.count)+(c.complete?"":"*"):QStringLiteral("N/D");
                p.drawText(QRectF(area.left()+label+w*col,y,col,row),Qt::AlignCenter,count);
            }
        }
        p.setFont(font(10));p.setPen(QColor("#b0c5cd"));
        p.drawText(QRectF(area.left()+9,area.bottom()-16,area.width()-18,14),Qt::AlignVCenter,
            QFontMetrics(p.font()).elidedText(state.isEmpty()?QStringLiteral("* partial · N/D unavailable · sent ≠ accepted"):state,Qt::ElideRight,int(area.width()-18)));
        p.restore();return;
    }
    p.setFont(font(11));p.setPen(QColor("#97bac2"));
    p.drawText(area.adjusted(10,23,-10,-4),Qt::AlignTop|Qt::AlignLeft,
        QFontMetrics(p.font()).elidedText(definition,Qt::ElideRight,int(area.width()-20)));
    const qreal labelWidth=std::min(qreal(94),area.width()*.27);
    const qreal col=(area.width()-labelWidth-16)/4;
    const qreal rowHeight=std::min(qreal(23),(area.height()-79)/(classes.size()*3));
    const qreal top=area.top()+54;
    const std::array<QString,4> windows{"1 s","1 min","5 min","1 h"};
    const std::array<QString,3> stages{"seen","valid","sent"};
    for(int w=0;w<4;++w){
        p.setFont(font(12,true));p.setPen(QColor("#d5e8eb"));
        p.drawText(QRectF(area.left()+labelWidth+w*col,area.top()+37,col,16),Qt::AlignCenter,windows[w]);
    }
    for(int q=0;q<classes.size();++q)for(int s=0;s<3;++s){
        const qreal y=top+(q*3+s)*rowHeight;
        if(s==0){p.fillRect(QRectF(area.left()+5,y,area.width()-10,rowHeight*3),q%2?QColor("#061d26"):QColor("#08212b"));}
        p.setFont(font(11,s==0));p.setPen(s==0?accent:QColor("#9ab6bf"));
        p.drawText(QRectF(area.left()+10,y,labelWidth-10,rowHeight),Qt::AlignVCenter|Qt::AlignLeft,classes[q]+" "+stages[s]);
        for(int w=0;w<4;++w){
            const auto& c=values.cells[s][q][w];
            const QString text=!c.available?QStringLiteral("N/D"):QString::number(c.count)+(c.complete?"":"*");
            p.setFont(font(int(std::clamp(rowHeight-1,qreal(12),qreal(20))),c.available));
            p.setPen(c.available?(c.complete?QColor("#f1fffa"):QColor("#ffcd83")):QColor("#76929c"));
            p.drawText(QRectF(area.left()+labelWidth+w*col,y,col,rowHeight),Qt::AlignCenter,text);
        }
    }
    p.setFont(font(10));p.setPen(QColor("#b0c5cd"));
    p.drawText(QRectF(area.left()+10,area.bottom()-22,area.width()-20,19),Qt::AlignLeft|Qt::AlignVCenter,
        QFontMetrics(p.font()).elidedText(state.isEmpty()?"* partial window · N/D = no qualified source · sent ≠ accepted":state,Qt::ElideRight,int(area.width()-20)));
    p.restore();
}
}
