#pragma once
#include "horizon_measured_yield_panel.h"
#include <QComboBox>
#include <QPaintEvent>
#include <QVector>
#include <deque>

// Presentation only: one bounded sample per second, no disk or process polling.
class HorizonYieldGraph final : public QWidget {
public:
    explicit HorizonYieldGraph(QWidget* parent=nullptr):QWidget(parent) {
        setAttribute(Qt::WA_OpaquePaintEvent);
        m_stage=new QComboBox(this);m_stage->addItems({"Seen locally","Validated (GMP32/64)","Sent to protocol"});m_stage->setCurrentIndex(1);
        m_window=new QComboBox(this);m_window->addItems({"1 s window","1 min window","5 min window","1 h window"});m_window->setCurrentIndex(1);
        for(auto* box:{m_stage,m_window}){
            box->setFixedHeight(25); // Override global minimum height; preserve the class legend below.
            box->setStyleSheet("QComboBox{background:#08252e;color:#d8f6ee;border:1px solid #32646a;padding:3px;min-height:17px;max-height:17px;font:12px monospace;}");
            connect(box,&QComboBox::currentIndexChanged,this,[this]{update();});
        }
    }
    void observe(const QString& device,const RiecoinMeasuredYield::Snapshot& value,const QColor& color) {
        auto& series=m_series[device];
        if(series.scope!=value.scope){series.points.clear();series.scope=value.scope;}
        series.color=color;
        const bool sameBucket=!series.points.empty() && value.tick/1000==series.points.back().tick/1000;
        if(sameBucket)series.points.back()=value;
        else series.points.push_back(value);
        while(series.points.size()>3601 || (!series.points.empty() && value.tick>=series.points.front().tick && value.tick-series.points.front().tick>3600000))series.points.pop_front();
        if(!sameBucket)update();
    }
protected:
    void resizeEvent(QResizeEvent*) override {m_stage->setGeometry(10,0,175,25);m_window->setGeometry(195,0,135,25);}
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);p.fillRect(rect(),QColor("#03131b"));
        const QRectF plot=QRectF(rect()).adjusted(60,49,-18,-36);
        if(plot.height()<5)return;
        const int stage=m_stage->currentIndex(),window=m_window->currentIndex();
        const auto duration=std::max(quint64(60000),RiecoinMeasuredYield::Windows[window]);
        quint64 now=0,maximum=1;bool any=false;
        for(const auto& series:m_series)if(!series.points.empty())now=std::max(now,series.points.back().tick);
        for(const auto& series:m_series)for(const auto& sample:series.points)if(sample.tick<=now && now-sample.tick<=duration)
            for(int q=0;q<5;++q){const auto& c=sample.cells[stage][q][window];if(c.available){maximum=std::max(maximum,c.count);any=true;}}
        p.setFont(HorizonMeasuredYieldPanel::font(11));
        for(int n=0;n<=4;++n){
            const qreal y=plot.bottom()-plot.height()*n/4.;p.setPen(QPen(QColor("#183842"),1));p.drawLine(QPointF(plot.left(),y),QPointF(plot.right(),y));
            p.setPen(QColor("#9dbbc3"));p.drawText(QRectF(0,y-7,52,16),Qt::AlignRight|Qt::AlignVCenter,QString::number(maximum*n/4));
        }
        p.setPen(QColor("#a7c6cd"));
        p.drawText(QRectF(plot.left(),plot.bottom()+5,plot.width(),17),Qt::AlignLeft|Qt::AlignVCenter,QString("−%1 min").arg(duration/60000));
        p.drawText(QRectF(plot.left(),plot.bottom()+5,plot.width(),17),Qt::AlignRight|Qt::AlignVCenter,"now");
        int legend=0;
        for(auto it=m_series.cbegin();it!=m_series.cend();++it){
            if(it->scope.isEmpty())continue;
            p.setPen(it->color);p.drawText(QRectF(345+legend*210,3,205,21),Qt::AlignVCenter,it.key().left(22));++legend;
            for(const auto& sample:it->points)if(sample.tick<=now && now-sample.tick<=duration){
                const qreal x=plot.right()-plot.width()*qreal(now-sample.tick)/duration;
                for(int q=0;q<5;++q){const auto& c=sample.cells[stage][q][window];if(!c.available)continue;
                    const qreal y=plot.bottom()-plot.height()*qreal(c.count)/maximum;
                    p.setPen(QPen(it->color,c.complete?1.5:1.,c.complete?Qt::SolidLine:Qt::DotLine));p.setBrush(c.complete?QBrush(it->color):QBrush(Qt::NoBrush));
                    if(q==0)p.drawEllipse(QPointF(x,y),2.5,2.5);
                    else if(q==1)p.drawRect(QRectF(x-2.5,y-2.5,5,5));
                    else if(q==2)p.drawPolygon(QPolygonF{QPointF(x,y-3),QPointF(x-3,y+3),QPointF(x+3,y+3)});
                    else if(q==3)p.drawPolygon(QPolygonF{QPointF(x,y-4),QPointF(x-4,y),QPointF(x,y+4),QPointF(x+4,y)});
                    else{p.drawLine(QPointF(x-3,y-3),QPointF(x+3,y+3));p.drawLine(QPointF(x-3,y+3),QPointF(x+3,y-3));}
                }
            }
        }
        if(!any){p.setFont(HorizonMeasuredYieldPanel::font(15,true));p.setPen(QColor("#a8c1ca"));p.drawText(plot,Qt::AlignCenter,"N/D · no qualified event source for this stage");}
        p.setFont(HorizonMeasuredYieldPanel::font(10));p.setPen(QColor("#92b6bf"));
        p.drawText(QRectF(10,29,width()-20,17),Qt::AlignVCenter,"Q5 ○ Q6 □ Q7 △ · scientific Q8+ ◇ Q9 × · same Q7 share · measured events · hollow = partial coverage");
    }
private:
    struct Series {QString scope;QColor color;std::deque<RiecoinMeasuredYield::Snapshot> points;};
    QHash<QString,Series> m_series;
    QComboBox *m_stage{},*m_window{};
};
