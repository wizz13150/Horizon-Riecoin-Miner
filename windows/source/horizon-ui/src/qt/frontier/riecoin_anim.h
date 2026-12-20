#pragma once
// Riecoin mining animation band (8 selectable scenes) for the Mining tab.
//
// Contract, taken from the PGN Horizon animation:
//  - one point = one real engine count, born at the instant the app's own
//    counters move (the same telemetry sample that repaints cards and graphs);
//  - a point is born under the card of the worker that produced it, crosses the
//    selected scene and lands on its level (V4..V7) of the survival graph;
//  - each event reaches the graph exactly once, never zero, never twice, also
//    across a scene switch (the Switcher below owns that rule, with no drawing);
//  - no live worker or telemetry older than the app's freshness rule: the scene
//    clock stops and everything freezes in place;
//  - a scene that fails is replaced by the default scene, never a blank band.
#include <QColor>
#include <QElapsedTimer>
#include <QFont>
#include <QHash>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPointer>
#include <QRadialGradient>
#include <QSettings>
#include <QTimer>
#include <QToolButton>
#include <QWidget>
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <vector>

namespace RiecoinAnim {

// ---------------------------------------------------------------- data
struct Event { quint64 id{}; int k{4}; int worker{}; double seed{}; qint64 born{}; };
struct Port { QPointF at; QColor color; double cs{}; bool live{}; };
struct Frame {
    QRectF band; QVector<Port> ports; double totalCs{}; double bits{}; qint64 now{};
    std::function<void(const Event&, QPointF)> depart;
};
inline const std::array<int,8> kOrder{13,15,17,18,14,1,3,8};
inline constexpr int kDefault = 13;

// ---------------------------------------------------------------- drawing helpers
inline double clamp01(double x){ return std::clamp(x,0.,1.); }
inline double ease(double x){ x=clamp01(x); return x*x*(3-2*x); }
inline double hsh(double x){ const double v=std::sin(x*12.9898+78.233)*43758.5453; return v-std::floor(v); }
inline double lerp(double a,double b,double t){ return a+(b-a)*t; }
inline QPointF bez(QPointF a,QPointF b,double t,double bend,double seed){
    t=clamp01(t); const QPointF m=(a+b)/2, d=b-a; const double L=std::max(1.,std::hypot(d.x(),d.y()));
    const double k=bend*(seed-.5)*2; const QPointF c(m.x()-d.y()/L*k,m.y()+d.x()/L*k); const double u=1-t;
    return a*u*u+c*2*u*t+b*t*t;
}
inline QColor level(int k){
    switch(std::min(7,k)){ case 5: return QColor(0x69,0xcf,0x8b); case 6: return QColor(0xc8,0xd0,0xd4);
        case 7: return QColor(0xff,0xd7,0x00); default: return QColor(0xbd,0xe9,0xe4); }
}
inline const QColor kStream(0x62,0xcf,0xff), kBad(0xff,0x64,0x74), kMuted(0x6f,0xa9,0xa2), kFaint(0x4d,0x7c,0x78);
inline double radius(int k){ return k>=7?3.8:k==6?3.2:k==5?2.6:1.4; }
inline QColor alpha(QColor c,double a){ c.setAlphaF(std::clamp(a,0.,1.)*c.alphaF()); return c; }
inline const QPixmap& glow(const QColor& c){
    static QHash<QRgb,QPixmap> cache; const QRgb key=c.rgb();
    auto it=cache.find(key); if(it!=cache.end()) return *it;
    QPixmap px(64,64); px.fill(Qt::transparent); QPainter g(&px); g.setRenderHint(QPainter::Antialiasing);
    QRadialGradient gr(32,32,32); gr.setColorAt(0,alpha(c,.8)); gr.setColorAt(.35,alpha(c,.22)); gr.setColorAt(1,alpha(c,0));
    g.fillRect(px.rect(),gr); g.end(); return *cache.insert(key,px);
}
inline void dot(QPainter& p,QPointF c,double r,const QColor& col,double a=1){
    a=clamp01(a); if(a<=0) return; const double o=p.opacity(); p.setOpacity(o*a);
    p.drawPixmap(QRectF(c.x()-r*4,c.y()-r*4,r*8,r*8),glow(col),QRectF(0,0,64,64));
    p.setPen(Qt::NoPen); p.setBrush(col); p.drawEllipse(c,r,r); p.setOpacity(o);
}
inline QFont mono(int px,bool bold=false){ QFont f(QStringLiteral("Consolas")); f.setPixelSize(px); f.setBold(bold); return f; }
inline void text(QPainter& p,QPointF at,const QString& s,const QColor& c,int px=10,Qt::Alignment al=Qt::AlignLeft){
    p.setFont(mono(px)); p.setPen(c);
    const double w=2000; QRectF r(al&Qt::AlignHCenter?at.x()-w/2:al&Qt::AlignRight?at.x()-w:at.x(),at.y()-px,w,px+4);
    p.drawText(r,al|Qt::AlignVCenter,s);
}
inline void hole(QPainter& p,QPointF c,qint64 now,double s=1){
    p.save(); p.translate(c); p.scale(s,s); p.rotate(-14); p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(153,219,223,140),1.6)); p.drawArc(QRectF(-24,-8,48,16),int(-now/700.*57.3*16)%5760,270*16);
    p.setPen(QPen(QColor(99,168,181,77),1)); p.drawEllipse(QPointF(0,0),12,12);
    p.setBrush(QColor(0,4,7)); p.setPen(QPen(QColor(98,182,199,153),1)); p.drawEllipse(QPointF(0,0),7,7); p.restore();
}
inline QPointF swallow(QPointF c,double seed,double s){ const double an=seed*6.28+s*9,q=std::sqrt(1-clamp01(s)); return {c.x()+std::cos(an)*24*q,c.y()+std::sin(an)*8*q}; }
inline QString fmtRate(double n){ return n>=1e6?QString::number(n/1e6,'f',2)+" M":n>=1e3?QString::number(std::round(n/1e3))+" k":QString::number(n,'f',n>=10?0:1); }

// ---------------------------------------------------------------- scene interface
class Scene {
public:
    virtual ~Scene() = default;
    virtual QString title() const = 0;
    virtual QPointF entry(const Frame& f) const = 0;       // where a point born at its card enters the scene
    virtual void add(const Event& e, const Frame& f) = 0; // the point has arrived at entry(): the scene owns it
    virtual void draw(QPainter& p, const Frame& f) = 0;   // must call f.depart(e, from) exactly once per event it owns
};

// ---------------------------------------------------------------- the brain (no drawing)
class Switcher {
public:
    using Factory = std::function<std::unique_ptr<Scene>(int)>;
    using ToGraph = std::function<void(const Event&, QPointF)>;
    Switcher(Factory f, ToGraph g, int fadeMs, int initialKey) : m_factory(std::move(f)), m_toGraph(std::move(g)), m_fade(fadeMs)
    { m_active = make(isKnown(initialKey)?initialKey:kDefault, -1000000); }
    static bool isKnown(int key){ return std::find(kOrder.begin(),kOrder.end(),key)!=kOrder.end(); }
    int activeKey() const { return m_active.key; }
    int leavingKey() const { return m_out ? m_out->key : 0; }
    bool select(int key, qint64 wall){
        if(!isKnown(key) || key==m_active.key) return false;
        if(m_out) flush(*m_out, QPointF());               // a second switch during a fade settles the first one now
        m_out = std::make_unique<Slot>(std::move(m_active)); m_out->since = wall;
        m_active = make(key, wall); return true;
    }
    // every engine count enters here once; it belongs to the scene active at its birth
    quint64 born(Event& e){ e.id=++m_seq; m_pending.emplace(e.id, Pending{e, m_active.key, false}); return e.id; }
    // the inbound leg (card -> scene entry) is over: hand it to its scene, or straight to the graph if that scene left
    void arrive(const Event& e, const Frame& f, QPointF entry){
        auto it=m_pending.find(e.id); if(it==m_pending.end()) return;
        Slot* s = slotOf(it->second.scene);
        if(!s || s==m_out.get()){ complete(e.id, entry); return; }
        it->second.inScene=true; try{ s->scene->add(e,f); } catch(...){ fail(s->key, f.now); }
    }
    void depart(int sceneKey, const Event& e, QPointF from){
        auto it=m_pending.find(e.id); if(it==m_pending.end() || it->second.scene!=sceneKey) return;
        complete(e.id, from);
    }
    void tick(qint64 wall){ if(m_out && wall-m_out->since>=m_fade) flush(*m_out, QPointF()); }
    double alphaIn(qint64 wall) const { return ease(double(wall-m_active.since)/m_fade); }
    double alphaOut(qint64 wall) const { return m_out ? 1-ease(double(wall-m_out->since)/m_fade) : 0; }
    Scene* active() const { return m_active.scene.get(); }
    Scene* leaving() const { return m_out ? m_out->scene.get() : nullptr; }
    void setExit(std::function<QPointF(int)> exitOf){ m_exitOf=std::move(exitOf); }
    void fail(int key, qint64 wall){
        ++m_failures; m_notice=QStringLiteral("animation %1 stopped on an error · back to %2").arg(key).arg(kDefault); m_noticeAt=wall;
        if(m_out && m_out->key==key){ flush(*m_out, QPointF()); return; }
        if(key==kDefault){ flush(m_active, QPointF()); m_active=make(kDefault, wall); return; }
        select(kDefault, wall); if(m_out && m_out->key==key) flush(*m_out, QPointF());
    }
    QString notice(qint64 wall) const { return wall-m_noticeAt<5000 ? m_notice : QString(); }
    int failures() const { return m_failures; }
    size_t pending() const { return m_pending.size(); }
    quint64 issued() const { return m_seq; }
    quint64 delivered() const { return m_delivered; }
private:
    struct Slot { int key{}; std::unique_ptr<Scene> scene; qint64 since{}; };
    struct Pending { Event e; int scene{}; bool inScene{}; };
    Slot make(int key, qint64 wall){ Slot s; s.key=key; s.scene=m_factory(key); s.since=wall; return s; }
    Slot* slotOf(int key){ if(m_active.key==key) return &m_active; if(m_out && m_out->key==key) return m_out.get(); return nullptr; }
    void complete(quint64 id, QPointF from){ auto it=m_pending.find(id); if(it==m_pending.end()) return;
        const Event e=it->second.e; m_pending.erase(it); ++m_delivered; m_toGraph(e, from); }
    void flush(Slot& s, QPointF){
        const int key=s.key; std::vector<quint64> ids;
        for(const auto& [id,p] : m_pending) if(p.scene==key && p.inScene) ids.push_back(id);
        const QPointF from = m_exitOf ? m_exitOf(key) : QPointF();
        for(auto id : ids) complete(id, from);
        if(m_out && &s==m_out.get()) m_out.reset();
    }
    Factory m_factory; ToGraph m_toGraph; int m_fade{650};
    Slot m_active; std::unique_ptr<Slot> m_out;
    std::map<quint64, Pending> m_pending; quint64 m_seq{0}, m_delivered{0};
    std::function<QPointF(int)> m_exitOf;
    QString m_notice; qint64 m_noticeAt{-100000}; int m_failures{0};
};

// ---------------------------------------------------------------- counter deltas -> events
// One device: the engine's cumulative processing counts V0..V7. Each update turns the
// increase into exact per-level counts (V4-V5 stopped at 4, V5-V6 at 5, V6-V7 at 6, V7 at 7).
// A decrease (new run, history view) or an implausible jump re-anchors without emitting.
class CounterFeed {
public:
    std::array<int,4> step(const QString& key, const QVector<double>& v){
        std::array<int,4> out{0,0,0,0}; if(v.size()<8) return out;
        auto& last=m_last[key];
        if(last.size()==8){
            std::array<double,4> d{}; bool ok=true;
            for(int i=4;i<8;++i){ d[i-4]=v[i]-last[i]; if(!(d[i-4]>=0) || !std::isfinite(d[i-4])) ok=false; }
            if(ok){ const double n4=d[0]-d[1], n5=d[1]-d[2], n6=d[2]-d[3], n7=d[3];
                if(n4>=0 && n5>=0 && n6>=0 && n7>=0 && n5+n6+n7<=5000){
                    out={int(std::llround(n4)),int(std::llround(n5)),int(std::llround(n6)),int(std::llround(n7))}; } }
        }
        last=v.mid(0,8); return out;
    }
    void forget(const QString& key){ m_last.remove(key); }
private:
    QHash<QString,QVector<double>> m_last;
};

// ================================================================ the 8 scenes
// 13 · Lehmer's chains: the sieve as the 1926 bicycle-chain machine. Pins are the exact
// residues the Riecoin pattern forbids for each small prime.
class Lehmer final : public Scene {
public:
    QString title() const override { return QStringLiteral("13 · Lehmer's chains"); }
    QPointF entry(const Frame& f) const override { return {slotX(f), f.band.top()+16}; }
    void add(const Event& e,const Frame& f) override { m_it.push_back({e,f.now}); }
    void draw(QPainter& p,const Frame& f) override {
        static const std::array<int,8> P{3,5,7,11,13,17,19,23};
        static const std::array<int,7> pat{0,2,6,8,12,18,20};
        const QRectF r=f.band; const double sx=slotX(f);
        const double sp=40+std::log10(f.totalCs+1)*22, pos=f.now/1000.*sp; const qint64 base=qint64(pos/16); const double shift=std::fmod(pos,16.);
        for(const auto& port : f.ports){ QLinearGradient g(port.at,QPointF(sx,r.top()+18)); g.setColorAt(0,alpha(port.color,.05+.35*(f.totalCs>0?port.cs/f.totalCs:0))); g.setColorAt(1,QColor(98,207,255,0));
            p.setPen(QPen(QBrush(g),6)); p.drawLine(port.at,QPointF(sx,r.top()+18)); }
        dot(p,QPointF(sx,r.top()+16),4,QColor(0xe8,0xff,0xf9),.9);
        const double rowH=(r.height()-52)/8.;
        for(int i=0;i<8;++i){ const int pr=P[i]; const double y=r.top()+22+i*rowH; std::set<int> blocked;
            for(int o:pat) blocked.insert(((-o)%pr+pr)%pr);
            for(int j=0;;++j){ const double x=r.right()-14-j*16+shift; if(j>400) break; if(x<r.left()+62) break; if(x>r.right()-76) continue; const int res=int((base+j)%pr); const bool bl=blocked.count(res);
                p.setPen(Qt::NoPen); p.setBrush(bl?QColor(0x4a,0x1f,0x27):QColor(0x16,0x3f,0x3c)); p.drawEllipse(QPointF(x,y),bl?3.4:2.4,bl?3.4:2.4);
                if(bl){ p.setPen(QPen(QColor(255,100,116,140),1)); p.drawLine(QPointF(x,y-6),QPointF(x,y+6)); } }
            text(p,QPointF(r.left()+12,y+4),QStringLiteral("mod %1").arg(pr),QColor(0x8f,0xb7,0xb0),10);
            text(p,QPointF(r.right()-8,y+4),QStringLiteral("%1/%2 open").arg(pr-int(blocked.size())).arg(pr),kFaint,9,Qt::AlignRight); }
        const QRectF slot(sx-9,r.top()+26,18,r.height()-34);
        p.setPen(QPen(QColor(98,207,255,64),1)); p.setBrush(QColor(98,207,255,13)); p.drawRect(slot);
        for(auto it=m_it.begin(); it!=m_it.end();){ const double a=double(f.now-it->t)/380.;
            if(a<1){ QColor c=level(it->e.k); p.setPen(Qt::NoPen); p.setBrush(alpha(c,(it->e.k>=5?.6:.2)*(1-std::abs(a-.5)*2)));
                p.drawRect(QRectF(sx-6,slot.top(),12,slot.height()*a)); ++it; continue; }
            f.depart(it->e,QPointF(sx,slot.bottom())); it=m_it.erase(it); }
    }
private:
    static double slotX(const Frame& f){ return f.band.left()+f.band.width()*.66; }
    struct It{ Event e; qint64 t; }; std::vector<It> m_it;
};

// 15 · The forecast and the rain: per-level lanes over two minutes; the corridor is the
// session's own measured average for this window (no invented model).
class Forecast final : public Scene {
public:
    Forecast(){ m_start=-1; }
    QString title() const override { return QStringLiteral("15 · The forecast and the rain"); }
    QPointF entry(const Frame& f) const override { return {x1(f), f.band.top()+12}; }
    void add(const Event& e,const Frame& f) override { if(m_start<0) m_start=f.now; m_it.push_back({e,f.now}); }
    void draw(QPainter& p,const Frame& f) override {
        if(m_start<0) m_start=f.now; const QRectF r=f.band; const double X0=r.left()+96, X1=x1(f); const qint64 span=120000;
        const double elapsed=std::max(1.,(f.now-m_start)/1000.);
        auto tx=[&](qint64 t){ return X1-double(f.now-t)/span*(X1-X0); };
        for(int k=4;k<=7;++k){ const double y=lane(f,k); p.setPen(QPen(QColor(143,183,176,38),1)); p.drawLine(QPointF(X0,y),QPointF(X1,y));
            text(p,QPointF(X0-10,y+4),QStringLiteral("%1 primes").arg(k),level(k),10,Qt::AlignRight);
            const double avg=m_total[k-4]/elapsed, per10=avg*10, hh=std::min(18.,3+6*std::log10(1+per10*3));
            p.setPen(Qt::NoPen); p.setBrush(alpha(level(k),.08)); p.drawRect(QRectF(X0,y-hh,X1-X0,hh*2));
            text(p,QPointF(X1,y-hh-3),avg>=1?QStringLiteral("session avg %1/s").arg(avg,0,'f',1):avg*60>=1?QStringLiteral("session avg %1/min").arg(avg*60,0,'f',1):
                 m_total[k-4]?QStringLiteral("session avg 1 per %1 min").arg(1/avg/60,0,'f',0):QStringLiteral("none yet this session"),kMuted,9,Qt::AlignRight);
            for(int b=0;b<12;++b){ const qint64 t0=f.now-(b+1)*10000, t1=f.now-b*10000; int n=0; for(const auto& m:m_marks) if(m.k==k&&m.t>t0&&m.t<=t1) ++n;
                const double x=tx(t1), w=(X1-X0)/12-6, he=std::min(16.,5*std::log2(1+per10)), ho=std::min(16.,5*std::log2(1+n));
                p.setBrush(Qt::NoBrush); p.setPen(QPen(QColor(143,183,176,64),1)); p.drawRect(QRectF(x,y+20-he,w,he));
                p.setPen(Qt::NoPen); p.setBrush(alpha(level(k),.35)); p.drawRect(QRectF(x+2,y+20-ho,w-4,ho)); } }
        while(!m_marks.empty() && f.now-m_marks.front().t>span) m_marks.pop_front();
        for(const auto& m:m_marks) dot(p,QPointF(tx(m.t),lane(f,m.k)+(m.s-.5)*12),m.k>=5?2.2:1.1,level(m.k),.85);
        for(auto it=m_it.begin(); it!=m_it.end();){ const double a=double(f.now-it->t)/300.; const QPointF to(X1,lane(f,std::min(7,it->e.k))+(it->e.seed-.5)*12);
            if(a<1){ dot(p,bez(entry(f),to,a,20,it->e.seed),radius(it->e.k),level(it->e.k)); ++it; continue; }
            m_marks.push_back({std::min(7,it->e.k),f.now,it->e.seed}); if(m_marks.size()>1500) m_marks.pop_front(); ++m_total[std::min(7,it->e.k)-4]; f.depart(it->e,to); it=m_it.erase(it); }
    }
private:
    static double x1(const Frame& f){ return f.band.right()-24; }
    static double lane(const Frame& f,int k){ return f.band.top()+34+(k-4)*(f.band.height()-48)/3.6; }
    struct It{ Event e; qint64 t; }; struct Mark{ int k; qint64 t; double s; };
    std::vector<It> m_it; std::deque<Mark> m_marks; std::array<double,4> m_total{0,0,0,0}; qint64 m_start;
};

// 17 · General Han Xin counts his soldiers: rows of 3, 5, 7; one column survives each time,
// one spoke in 210 at the end (n ≡ 11 mod 210, exact for the Riecoin pattern).
class HanXin final : public Scene {
public:
    QString title() const override { return QStringLiteral("17 · Han Xin counts his soldiers"); }
    QPointF entry(const Frame& f) const override { return colTop(f,0,2); }
    void add(const Event& e,const Frame& f) override { m_it.push_back({e,f.now}); }
    void draw(QPainter& p,const Frame& f) override {
        const QRectF r=f.band; static const std::array<int,3> P{3,5,7}, open{2,1,4};
        const double Y0=r.top()+30, Y1=r.bottom()-26;
        for(int g=0;g<3;++g){ text(p,QPointF(gx(f,g)+40,r.top()+18),QStringLiteral("rows of %1").arg(P[g]),QColor(0x8f,0xb7,0xb0),10);
            for(int c=0;c<P[g];++c){ const double x=colTop(f,g,c).x(); const bool ok=c==open[g];
                p.setPen(Qt::NoPen); p.setBrush(ok?QColor(105,207,139,26):QColor(255,100,116,15)); p.drawRect(QRectF(x-7,Y0,14,Y1-Y0));
                text(p,QPointF(x,Y1+14),QStringLiteral("≡%1").arg(c),ok?QColor(0x69,0xcf,0x8b):QColor(0xa0,0x54,0x5e),9,Qt::AlignHCenter); } }
        const double sp=.25+std::log10(f.totalCs+1)*.05; const int n=8+int(std::log10(f.totalCs+1)*3);
        for(int i=0;i<n;++i){ const double s=hsh(i+5), tr=f.now/1000.*sp+s*20; const qint64 cy=qint64(tr); const double u=tr-cy;
            const int g=std::min(2,int(hsh(i*3+cy)*3)), c=std::min(P[g]-1,int(hsh(i*7+cy)*P[g])); const bool ok=c==open[g];
            dot(p,QPointF(colTop(f,g,c).x()+(hsh(i)-.5)*6,lerp(Y0,Y1,u)),1.2,ok?QColor(0x9f,0xe0,0xc0):kBad,ok?.5:.45*(1-u)); }
        const QPointF W=wheel(f); const double R=std::min(62.,r.height()*.3);
        p.setBrush(Qt::NoBrush); p.setPen(QPen(QColor(143,183,176,77),1)); p.drawEllipse(W,R,R);
        for(int s=0;s<210;++s){ const double a=s/210.*6.2832-M_PI/2; const bool ok=s==11; p.setPen(QPen(ok?QColor(0xff,0xd7,0x00):QColor(143,183,176,46),ok?2.5:1));
            p.drawLine(W+QPointF(std::cos(a),std::sin(a))*(ok?R*.55:R*.85),W+QPointF(std::cos(a),std::sin(a))*R); }
        text(p,W+QPointF(0,4),QStringLiteral("n ≡ 11"),QColor(0xff,0xd7,0x00),12,Qt::AlignHCenter);
        text(p,W+QPointF(0,R+16),QStringLiteral("mod 210 · 1 spoke of 210"),QColor(0x8f,0xb7,0xb0),9,Qt::AlignHCenter);
        const double a11=11/210.*6.2832-M_PI/2; const QPointF spoke=W+QPointF(std::cos(a11),std::sin(a11))*R;
        for(auto it=m_it.begin(); it!=m_it.end();){ const double a=double(f.now-it->t)/900.;
            const std::array<QPointF,7> pts{colTop(f,0,2),QPointF(colTop(f,0,2).x(),Y1),colTop(f,1,1),QPointF(colTop(f,1,1).x(),Y1),colTop(f,2,4),QPointF(colTop(f,2,4).x(),Y1),spoke};
            if(a<1){ const double u=clamp01(a)*6; const int i=std::min(5,int(u)); const double fr=u-i; dot(p,pts[i]*(1-fr)+pts[i+1]*fr,radius(it->e.k),level(it->e.k)); ++it; continue; }
            f.depart(it->e,spoke); it=m_it.erase(it); }
    }
private:
    static double gx(const Frame& f,int g){ return f.band.left()+f.band.width()*(.04+g*.25); }
    static QPointF colTop(const Frame& f,int g,int c){ static const std::array<int,3> P{3,5,7}; return {gx(f,g)+30+c*(f.band.width()*.18/P[g]),f.band.top()+30}; }
    static QPointF wheel(const Frame& f){ return {f.band.left()+f.band.width()*.88,f.band.center().y()-6}; }
    struct It{ Event e; qint64 t; }; std::vector<It> m_it;
};

// 18 · Gauss's ledger: one column under each card, one line per second of that worker's
// measured work, every result written in ink on the line of the second it arrived.
class Gauss final : public Scene {
public:
    QString title() const override { return QStringLiteral("18 · Gauss's ledger"); }
    QPointF entry(const Frame& f) const override { return {f.band.center().x(), f.band.top()+12}; }
    QPointF entryFor(const Frame& f,int w) const { const auto c=column(f,w); return {c.left()+90,f.band.top()+18}; }
    void add(const Event& e,const Frame& f) override { auto& col=m_cols[e.worker]; ensure(col,f,e.worker);
        if(int(col.front().marks.size())<maxMarks(f,e.worker)) col.front().marks.push_back(std::min(7,e.k));
        f.depart(e,QPointF(column(f,e.worker).left()+90+(col.front().marks.size()-1)*9,f.band.top()+22)); }
    void draw(QPainter& p,const Frame& f) override {
        const int lh=15, maxL=std::max(1,int((f.band.height()-36)/lh));
        for(int w=0; w<f.ports.size(); ++w){ auto& col=m_cols[w]; ensure(col,f,w); while(int(col.size())>maxL) col.pop_back();
            const QRectF c=column(f,w); p.setPen(Qt::NoPen); p.setBrush(QColor(222,205,160,11)); p.drawRect(c);
            p.setPen(QPen(QColor(222,205,160,38),1)); p.drawLine(QPointF(c.left()+70,c.top()),QPointF(c.left()+70,c.bottom()));
            int row=0; for(const auto& ln : col){ const double y=f.band.top()+24+row*lh, al=1-double(row)/maxL;
                text(p,QPointF(c.left()+64,y),fmtRate(ln.n),QColor(222,205,160,int(180*al)),10,Qt::AlignRight);
                for(size_t q=0;q<ln.marks.size();++q){ const int k=ln.marks[q]; text(p,QPointF(c.left()+80+q*9,y),k==4?QStringLiteral("·"):QString::number(k),alpha(k==4?QColor(0xbf,0xae,0x8a):level(k),al),k==4?12:11); }
                ++row; } }
        const double lnN=f.bits*std::log(2.);
        if(f.bits>0) text(p,QPointF(f.band.right()-12,f.band.bottom()-6),QStringLiteral("ln N = %1 · 1 prime in ≈ %2 integers near N").arg(lnN,0,'f',1).arg(std::llround(lnN)),QColor(0xbf,0xae,0x8a),10,Qt::AlignRight);
    }
private:
    struct Line{ qint64 s; double n; std::vector<int> marks; };
    QRectF column(const Frame& f,int w) const { const int n=std::max<int>(1,f.ports.size()); const double x=w<f.ports.size()?f.ports[w].at.x():f.band.center().x();
        const double spacing=n>1?std::abs(f.ports[1].at.x()-f.ports[0].at.x()):f.band.width(); const double cw=std::min({spacing-20,420.,f.band.width()-20});
        return {std::clamp(x-cw/2,f.band.left()+6,f.band.right()-6-cw),f.band.top()+8,cw,f.band.height()-16}; }
    int maxMarks(const Frame& f,int w) const { return std::max(1,int((column(f,w).width()-100)/9)); }
    void ensure(std::deque<Line>& col,const Frame& f,int w){ const qint64 s=f.now/1000; if(col.empty()||col.front().s!=s) col.push_front({s,w<f.ports.size()?f.ports[w].cs:0,{}}); }
    std::map<int,std::deque<Line>> m_cols;
};

// 14 · Riemann's music: the sum of the waves of the first zeta zeros (real heights);
// each result is written as a step on the string.
class Riemann final : public Scene {
public:
    QString title() const override { return QStringLiteral("14 · Riemann's music"); }
    QPointF entry(const Frame& f) const override { return {cur(f), f.band.top()+12}; }
    void add(const Event& e,const Frame& f) override { m_it.push_back({e,f.now}); }
    void draw(QPainter& p,const Frame& f) override {
        static const std::array<double,10> Z{14.134725,21.022040,25.010858,30.424876,32.935062,37.586178,40.918719,43.327073,48.005151,49.773832};
        const QRectF r=f.band; const int nz=std::min(10,2+3*int(std::max<qsizetype>(1,f.ports.size()))); const double t=f.now/1000.*(.4+std::log10(f.totalCs+1)*.08);
        const double Y=r.center().y()+14, X0=r.left()+30, X1=r.right()-20, amp=std::min(16.,r.height()*.08);
        auto fz=[&](double x){ double s=0; for(int j=0;j<nz;++j) s+=std::cos(Z[j]*(x*.02+t*.15))/std::sqrt(j+1.); return s; };
        QPainterPath path; for(double x=X0;x<=X1;x+=3){ const QPointF q(x,Y+fz(x)*amp); x==X0?path.moveTo(q):path.lineTo(q); }
        p.setBrush(Qt::NoBrush); p.setPen(QPen(QColor(98,207,255,46),7)); p.drawPath(path); p.setPen(QPen(QColor(0x8f,0xe6,0xff),1.3)); p.drawPath(path);
        text(p,QPointF(X0,r.bottom()-8),QStringLiteral("zeros summed: %1 · γ₁ = 14.1347 · γ₂ = 21.0220 · γ₃ = 25.0109 …").arg(nz),kMuted,10);
        const double cx=cur(f); p.setPen(QPen(QColor(255,255,255,64),1)); p.drawLine(QPointF(cx,r.top()+30),QPointF(cx,r.bottom()-22));
        while(!m_steps.empty() && cx-(f.now-m_steps.front().t)*.06<X0) m_steps.pop_front();
        for(const auto& s : m_steps){ const double x=cx-(f.now-s.t)*.06, y=Y+fz(x)*amp, h=(s.k-3)*12; p.setPen(QPen(alpha(level(s.k),.6*clamp01((x-X0)/200)),2));
            p.drawLine(QPointF(x,y),QPointF(x,y-h)); p.drawLine(QPointF(x,y-h),QPointF(x-10,y-h)); }
        for(auto it=m_it.begin(); it!=m_it.end();){ const double a=double(f.now-it->t)/350.; const double y=Y+fz(cx)*amp;
            if(a<1){ p.setPen(QPen(level(it->e.k),2)); p.drawLine(QPointF(cx,y),QPointF(cx,y-(it->e.k-3)*12*ease(a))); ++it; continue; }
            if(it->e.k>=5) m_steps.push_back({std::min(7,it->e.k),f.now}); f.depart(it->e,QPointF(cx,y)); it=m_it.erase(it); }
    }
private:
    static double cur(const Frame& f){ return f.band.left()+f.band.width()*.9; }
    struct It{ Event e; qint64 t; }; struct Step{ int k; qint64 t; };
    std::vector<It> m_it; std::deque<Step> m_steps;
};

// Scenes 1, 3 and 8 were designed on a 560 × 260 canvas: drawn in that frame, scaled into the band.
class Small : public Scene {
protected:
    static constexpr double W=560, H=260;
    static double scale(const Frame& f){ return std::min(f.band.width()/W,f.band.height()/H); }
    static QPointF origin(const Frame& f){ const double s=scale(f); return {f.band.left()+(f.band.width()-W*s)/2,f.band.top()+(f.band.height()-H*s)/2}; }
    static QPointF toBand(const Frame& f,QPointF l){ return origin(f)+l*scale(f); }
    static QPointF toLocal(const Frame& f,QPointF b){ return (b-origin(f))/scale(f); }
    void begin(QPainter& p,const Frame& f) const { p.save(); p.translate(origin(f)); p.scale(scale(f),scale(f)); }
    static void inlet(QPainter& p,QPointF at){ p.setBrush(Qt::NoBrush); p.setPen(QPen(QColor(98,207,255,90),1,Qt::DashLine)); p.drawRoundedRect(QRectF(at.x()-59,at.y()-17,118,34),6,6); text(p,at+QPointF(0,4),QStringLiteral("from the cards ↑"),kMuted,9,Qt::AlignHCenter); }
    static void stream(QPainter& p,QPointF a,QPointF b,qint64 now,int n,double bend=30){
        for(int i=0;i<n;++i){ const double r=hsh(i+1), tr=now/1000.*(.35+r*.3)+r*7; const qint64 cyc=qint64(tr); const double u=tr-cyc, s=hsh(i*65537+cyc*7919+17);
            dot(p,bez(a,b,u,bend,s),.8+s*.7,kStream,.1+.35*std::sin(u*M_PI)); } }
    static int streamN(const Frame& f){ return int(4+std::log10(f.totalCs+1)*3); }
};

// 1 · The seven-anchor lens (direct transposition of the PGN animation)
class Lens final : public Small {
public:
    QString title() const override { return QStringLiteral("1 · The seven-anchor lens"); }
    QPointF entry(const Frame& f) const override { return toBand(f,{79,46}); }
    void add(const Event& e,const Frame& f) override { m_it.push_back({e,f.now}); }
    void draw(QPainter& p,const Frame& f) override {
        static const std::array<int,7> P{0,2,6,8,12,18,20};
        const QPointF SRC(79,46),C(288,124),BH(64,196),R(490,124); auto ax=[&](int i){ return C.x()-110+P[i]*11; };
        begin(p,f); inlet(p,SRC); hole(p,BH,f.now); text(p,BH+QPointF(0,30),QStringLiteral("black hole · 4 members"),kMuted,9,Qt::AlignHCenter);
        p.setBrush(Qt::NoBrush); for(int i=0;i<3;++i){ p.setPen(QPen(QColor(77,175,170,56),1)); p.drawEllipse(R,28+i*8,8+i*3); }
        text(p,R+QPointF(0,44),QStringLiteral("collector · 5+ shares"),kMuted,9,Qt::AlignHCenter);
        stream(p,SRC,QPointF(C.x()-122,C.y()),f.now,streamN(f),40);
        p.setBrush(Qt::NoBrush); p.setPen(QPen(QColor(105,207,139,82),1)); p.drawEllipse(C,130,27);
        const It* act=nullptr; for(const auto& x:m_it){ const qint64 a=f.now-x.t; if(a>=700&&a<1500) act=&x; }
        for(int i=0;i<7;++i){ QColor col(0x2a,0x5a,0x5c); bool lit=false; if(act){ const int step=int((f.now-act->t-700)/110); if(i<=step&&i<=std::min(6,act->e.k)){ lit=true; col=i<act->e.k?level(act->e.k):kBad; } }
            p.setBrush(QColor(0x07,0x1c,0x24)); p.setPen(QPen(col,lit?1.8:1)); p.drawEllipse(QPointF(ax(i),C.y()),5,5);
            text(p,QPointF(ax(i),C.y()-12),QStringLiteral("+%1").arg(P[i]),lit?col:kFaint,9,Qt::AlignHCenter); }
        for(const auto& k:m_kept){ const double an=k.seed*6.28+f.now/1000.*(.06+k.seed*.05), rr=14+k.seed*55; dot(p,R+QPointF(std::cos(an)*rr,std::sin(an)*(5+k.seed*12)),radius(k.k)*.85,level(k.k),.85); }
        for(auto it=m_it.begin(); it!=m_it.end();){ const auto& e=it->e; const qint64 a=f.now-it->t; const double end=ax(std::min(6,e.k)); QPointF q;
            if(a<700) q=bez(SRC,QPointF(ax(0),C.y()),a/700.,50,e.seed);
            else if(a<1500) q=QPointF(lerp(ax(0),end,ease((a-700)/800.)),C.y()-3);
            else { if(!it->gone){ it->gone=true; p.restore(); f.depart(e,toBand(f,QPointF(end,C.y()))); begin(p,f); }
                const double u=(a-1500)/900.;
                if(e.k<5){ if(u<1) q=bez(QPointF(end,C.y()),BH,u,70,e.seed); else { const double s=(u-1)/.5; if(s>=1){ it=m_it.erase(it); continue; } q=swallow(BH,e.seed,s); } }
                else { if(u<1) q=bez(QPointF(end,C.y()),R,u,70,e.seed); else { m_kept.push_back({std::min(7,e.k),e.seed}); if(m_kept.size()>40) m_kept.pop_front(); it=m_it.erase(it); continue; } } }
            dot(p,q,radius(e.k),level(e.k)); ++it; }
        p.restore();
    }
private:
    struct It{ Event e; qint64 t; bool gone{false}; }; struct Kept{ int k; double seed; };
    std::vector<It> m_it; std::deque<Kept> m_kept;
};

// 3 · The comb on the number line
class Comb final : public Small {
public:
    QString title() const override { return QStringLiteral("3 · The comb on the number line"); }
    QPointF entry(const Frame& f) const override { return toBand(f,{79,46}); }
    void add(const Event& e,const Frame& f) override { m_it.push_back({e,f.now}); }
    void draw(QPainter& p,const Frame& f) override {
        static const std::array<int,7> P{0,2,6,8,12,18,20};
        const double Y=100,X0=170; auto tx=[&](int i){ return X0+P[i]*12; }; const QPointF BH(60,215),SH(400,150);
        begin(p,f); inlet(p,QPointF(79,46));
        const double off=std::fmod(f.now*.12,14.); p.setPen(QPen(QColor(143,183,176,90),1)); p.drawLine(QPointF(10,Y),QPointF(550,Y));
        for(double x=10-off;x<550;x+=14) p.drawLine(QPointF(x,Y-3),QPointF(x,Y+3));
        text(p,QPointF(300,Y+20),QStringLiteral("… n − 2   n   n + 2 …  (number line, symbolic scale)"),kFaint,9,Qt::AlignHCenter);
        stream(p,QPointF(79,46),QPointF(tx(3),Y-30),f.now,streamN(f),30);
        const It* act=nullptr; for(const auto& x:m_it) if(f.now-x.t<450) act=&x;
        for(int i=0;i<7;++i){ const bool lit=act&&i<=std::min(6,act->e.k); const QColor col=lit?(i<act->e.k?level(act->e.k):kBad):QColor(0x3f,0x7c,0x78);
            p.setPen(QPen(col,lit?2:1.2)); p.drawLine(QPointF(tx(i),Y-34),QPointF(tx(i),Y-2)); text(p,QPointF(tx(i),Y-38),QStringLiteral("+%1").arg(P[i]),lit?col:kFaint,9,Qt::AlignHCenter); }
        p.setPen(QPen(QColor(0x3f,0x7c,0x78),1.2)); p.drawLine(QPointF(tx(0),Y-34),QPointF(tx(6),Y-34));
        hole(p,BH,f.now); text(p,BH+QPointF(0,26),QStringLiteral("black hole"),kMuted,9,Qt::AlignHCenter); text(p,SH+QPointF(70,-12),QStringLiteral("share shelf"),kMuted,9,Qt::AlignHCenter);
        for(size_t i=0;i<m_shelf.size();++i){ const int k=m_shelf[i]; for(int q=0;q<7;++q) dot(p,SH+QPointF(q*5.5,i*14.),q<k?1.6:.7,q<k?level(k):QColor(0x2a,0x5a,0x5c),q<k?1:.6);
            text(p,SH+QPointF(40,i*14.+3),QStringLiteral("%1-prime").arg(k),level(k),9); }
        for(auto it=m_it.begin(); it!=m_it.end();){ const auto& e=it->e; const qint64 a=f.now-it->t; QPointF b; double sc=1;
            if(a<450) b=QPointF(X0,Y);
            else { if(!it->gone){ it->gone=true; p.restore(); f.depart(e,toBand(f,QPointF(X0+60,Y))); begin(p,f); } const double u=(a-450)/1000.;
                if(e.k<5){ if(u>=1.4){ it=m_it.erase(it); continue; } b=u<1?bez(QPointF(X0,Y),BH,u,40,e.seed):swallow(BH,e.seed,(u-1)/.4); sc=1-ease(u)*.85; }
                else { if(u>=1){ m_shelf.push_front(std::min(7,e.k)); if(m_shelf.size()>7) m_shelf.pop_back(); it=m_it.erase(it); continue; } b=bez(QPointF(X0,Y),SH,u,40,e.seed); sc=1-ease(u)*.73; } }
            for(int q=0;q<7;++q){ if(q>=e.k&&a>=450) continue; dot(p,b+QPointF(P[q]*12*sc,0),q<e.k?radius(e.k)*.7:.8,q<e.k?level(e.k):kBad,a<450?.9:.8); }
            ++it; }
        p.restore();
    }
private:
    struct It{ Event e; qint64 t; bool gone{false}; }; std::vector<It> m_it; std::deque<int> m_shelf;
};

// 8 · Prime molecules: one atom per prime member, bonds of the real gaps 2, 4, 2, 4, 6, 2
class Molecules final : public Small {
public:
    QString title() const override { return QStringLiteral("8 · Prime molecules"); }
    QPointF entry(const Frame& f) const override { return toBand(f,{79,46}); }
    void add(const Event& e,const Frame& f) override { m_it.push_back({e,f.now,QPointF(110+e.seed*250,50+hsh(e.seed*7)*150)}); }
    void draw(QPainter& p,const Frame& f) override {
        static const std::array<int,7> P{0,2,6,8,12,18,20}; const QPointF BH(46,226); const double SX=470;
        auto atoms=[&](int k,QPointF c,double s){ std::vector<QPointF> v; for(int i=0;i<k&&i<7;++i) v.push_back(c+QPointF((P[i]-10)*4.4*s,(i%2?-1:1)*7*s)); return v; };
        auto mol=[&](const std::vector<QPointF>& pts,const QColor& col,double a,bool bonds){ if(pts.empty()) return; QPainterPath path(pts[0]); for(size_t i=1;i<pts.size();++i) path.lineTo(pts[i]);
            p.setBrush(Qt::NoBrush); p.setPen(QPen(alpha(col,.5*a),1.3)); p.drawPath(path); for(const auto& q:pts) dot(p,q,2,col,a);
            if(bonds) for(size_t i=1;i<pts.size();++i) text(p,(pts[i]+pts[i-1])/2+QPointF(0,-5),QString::number(P[i]-P[i-1]),alpha(col,.8),8,Qt::AlignHCenter); };
        begin(p,f); inlet(p,QPointF(79,46));
        for(int i=0;i<streamN(f);++i){ const double s=hsh(i*13+(f.now/220)%991); dot(p,QPointF(90+hsh(s*5)*290,40+hsh(s*9)*170),.7,kStream,.3*hsh(s*3)); }
        hole(p,BH,f.now); text(p,BH+QPointF(34,4),QStringLiteral("black hole"),kMuted,9); p.setPen(QPen(QColor(0x1f,0x4f,0x50),1)); p.drawLine(QPointF(SX-62,20),QPointF(SX-62,250));
        text(p,QPointF(SX+20,16),QStringLiteral("share shelf"),kMuted,9,Qt::AlignHCenter);
        for(size_t i=0;i<m_shelf.size();++i) mol(atoms(m_shelf[i],QPointF(SX+18,34+i*28.),.42),level(m_shelf[i]),1,false);
        for(auto it=m_it.begin(); it!=m_it.end();){ const auto& e=it->e; const qint64 a=f.now-it->t; const bool share=e.k>=5; const double s=share?1:.55; const int step=share?110:45; const qint64 form=e.k*step+(share?250:60);
            if(a<form){ auto v=atoms(e.k,it->c,s); v.resize(std::min<size_t>(v.size(),a/step+1)); mol(v,level(e.k),share?1:.65,share); ++it; continue; }
            if(!it->gone){ it->gone=true; p.restore(); f.depart(e,toBand(f,it->c)); begin(p,f); }
            const double u=(a-form)/900.;
            if(share){ if(u>=1){ m_shelf.push_front(std::min(7,e.k)); if(m_shelf.size()>8) m_shelf.pop_back(); it=m_it.erase(it); continue; }
                mol(atoms(e.k,bez(it->c,QPointF(SX+18,34),u,40,e.seed),lerp(1,.42,ease(u))),level(e.k),1,false); ++it; continue; }
            if(u>=1.4){ it=m_it.erase(it); continue; }
            const auto v=atoms(e.k,it->c,s); for(size_t i=0;i<v.size();++i){ const QPointF q=u<1?bez(v[i],BH,u,40,hsh(e.seed+i)):swallow(BH,hsh(e.seed+i),(u-1)/.4); dot(p,q,1,level(4),.8); }
            ++it; }
        p.restore();
    }
private:
    struct It{ Event e; qint64 t; QPointF c; bool gone{false}; }; std::vector<It> m_it; std::deque<int> m_shelf;
};

inline std::unique_ptr<Scene> makeScene(int key){
    switch(key){ case 13: return std::make_unique<Lehmer>(); case 15: return std::make_unique<Forecast>(); case 17: return std::make_unique<HanXin>();
        case 18: return std::make_unique<Gauss>(); case 14: return std::make_unique<Riemann>(); case 1: return std::make_unique<Lens>();
        case 3: return std::make_unique<Comb>(); case 8: return std::make_unique<Molecules>(); default: return std::make_unique<Lehmer>(); }
}
// Glyphs present in Segoe UI Symbol and DejaVu (U+26D3 was missing on Ubuntu, hence ≡ for Lehmer).
inline QString glyph(int key){
    switch(key){ case 13: return QStringLiteral("≡"); case 15: return QStringLiteral("☂"); case 17: return QStringLiteral("⚑"); case 18: return QStringLiteral("✒");
        case 14: return QStringLiteral("∿"); case 1: return QStringLiteral("◎"); case 3: return QStringLiteral("⋔"); default: return QStringLiteral("⌬"); }
}

// ================================================================ widgets
// Inputs the band reads from the Mining surface at every frame. Nothing here is computed
// by the band itself: ports are the cards' own geometry, rates and liveness.
struct Host {
    std::function<QVector<Port>()> ports;           // one per card, in card order, in surface coordinates
    std::function<bool()> live;                     // at least one worker live and fresh
    std::function<double()> bits;                   // network target bits, 0 when unknown
    std::function<QPointF(int)> graphAnchor;        // level 4..7 -> point on the survival graph, null when not shown
    std::function<QRectF()> graphRect;              // whole graph panel, for the fallback landing
};

// Flights: from a scene exit to the graph's level point. Drawn above everything,
// transparent to the mouse, repainting only the small area each flight covers.
class FlightLayer final : public QWidget {
public:
    explicit FlightLayer(QWidget* parent) : QWidget(parent) { setAttribute(Qt::WA_TransparentForMouseEvents); setAttribute(Qt::WA_NoSystemBackground); }
    void launch(const Event& e, QPointF from, qint64 wall, std::function<QPointF(int)> anchor, QRectF graph){
        QPointF to = anchor ? anchor(std::min(7,e.k)) : QPointF(); if(to.isNull()) to=QPointF(graph.center().x(),graph.top()+20);
        m_f.push_back({e,from,to,wall}); if(m_f.size()>160) m_f.pop_front();
    }
    void step(qint64 wall, bool frozen){
        QRegion dirty=m_lastDirty; QRegion now;
        if(!frozen) m_clock=wall-m_pausedTotal; else if(m_pauseStart<0) m_pauseStart=wall;
        if(!frozen && m_pauseStart>=0){ m_pausedTotal+=wall-m_pauseStart; m_pauseStart=-1; m_clock=wall-m_pausedTotal; }
        for(auto it=m_f.begin(); it!=m_f.end();){ if(!frozen && it->t<0) it->t=m_clock; const double u=double(m_clock-it->t)/650.;
            if(u>=1.25){ it=m_f.erase(it); continue; } const QPointF q=bez(it->from,it->to,ease(std::min(1.,u)),60,it->e.seed);
            now+=QRect(q.toPoint()-QPoint(14,14),QSize(28,28)); if(u>=1) now+=QRect(it->to.toPoint()-QPoint(16,16),QSize(32,32)); ++it; }
        m_lastDirty=now; dirty+=now; if(!dirty.isEmpty()) update(dirty);
    }
    void restamp(qint64 wall){ for(auto& f:m_f) if(f.t==-1) f.t=wall-m_pausedTotal; }
    qint64 clock() const { return m_clock; }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
        for(const auto& f:m_f){ const double u=double(m_clock-f.t)/650.;
            if(u<1) dot(p,bez(f.from,f.to,ease(u),60,f.e.seed),radius(f.e.k),level(f.e.k));
            else { const double g=(u-1)/.25; p.setBrush(Qt::NoBrush); p.setPen(QPen(alpha(level(f.e.k),.8*(1-g)),1.5)); p.drawEllipse(f.to,6+g*8,6+g*8); } }
    }
private:
    struct F{ Event e; QPointF from,to; qint64 t; }; std::deque<F> m_f; QRegion m_lastDirty;
    qint64 m_clock{0}, m_pausedTotal{0}, m_pauseStart{-1};
};

class Band final : public QWidget {
public:
    Band(QWidget* parent, Host host) : QWidget(parent), m_host(std::move(host)),
        m_brain([](int k){ return makeScene(k); }, [this](const Event& e, QPointF from){ toGraph(e,from); }, 650,
                QSettings().value(QStringLiteral("riecoin/animation/scene"),kDefault).toInt())
    {
        m_wall.start(); // not opaque: the rounded top corners show the shared frame drawn by the surface
        m_flights=new FlightLayer(parent);
        m_brain.setExit([this](int){ return QPointF(m_frame.band.center().x()+x(),m_frame.band.bottom()-8+y()); });
        for(int key:kOrder){ auto* b=new QToolButton(this); b->setCheckable(true); b->setAutoRaise(true); b->setCursor(Qt::PointingHandCursor);
            // Named buttons on the left (Alex, 19 Dec): the name replaces the scene number.
            const QString name=makeScene(key)->title().section(QStringLiteral(" · "),1);
            b->setText(glyph(key)+QStringLiteral(" ")+name); b->setToolTip(name); b->setProperty("sceneName",name); b->setProperty("sceneGlyph",glyph(key));
            b->setStyleSheet(QStringLiteral("QToolButton{color:#8fb7b0;background:transparent;border:1px solid transparent;border-radius:10px;padding:1px 7px;font:10px 'Segoe UI';}"
                "QToolButton:hover{border-color:#2c6a6a;color:#dff7f1;}QToolButton:checked{background:#103a3a;border-color:#69cf8b;color:#ffffff;}"));
            connect(b,&QToolButton::clicked,this,[this,key]{ if(m_brain.select(key,m_wall.elapsed())) QSettings().setValue(QStringLiteral("riecoin/animation/scene"),key); syncButtons(); });
            m_buttons.push_back({key,b}); }
        syncButtons();
        m_timer.setTimerType(Qt::PreciseTimer); m_timer.setInterval(33);
        connect(&m_timer,&QTimer::timeout,this,[this]{ tick(); }); m_timer.start();
    }
    FlightLayer* flights() const { return m_flights; }
    // one engine count, at the instant the app counted it; worker = card index
    void count(int worker, int k){
        if(k<5 && m_inbound.size()>=64) return; // at most 64 four-prime points in flight (counters stay exact); a 5, 6 or 7 is never dropped
        Event e; e.k=k; e.worker=worker; e.seed=hsh(double(++m_salt)*1.618+k); e.born=m_clock; m_brain.born(e);
        m_inbound.push_back({e,m_clock});
    }
    void relayout(const QRectF& bandInSurface){
        setGeometry(bandInSurface.adjusted(1,1,-1,0).toRect()); m_flights->setGeometry(parentWidget()->rect()); m_flights->raise();
        // Left to right from the band's left edge; a narrow window drops the glyphs, then shows the scene numbers.
        for(int mode=0;mode<3;++mode){
            int x=8;
            for(auto& [key,b]:m_buttons){
                b->setText(mode==0?b->property("sceneGlyph").toString()+QStringLiteral(" ")+b->property("sceneName").toString()
                          :mode==1?b->property("sceneName").toString():b->property("sceneGlyph").toString()+QStringLiteral(" ")+QString::number(key));
                b->adjustSize(); b->move(x,5); x+=b->width()+4; }
            if(x<=width()-8) break; }
    }
    void selectScene(int key){ if(m_brain.select(key,m_wall.elapsed())) syncButtons(); }
    size_t pending() const { return m_brain.pending(); }
    quint64 issued() const { return m_brain.issued(); }
    quint64 delivered() const { return m_brain.delivered(); }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
        // Inside the frame it shares with the graphs: rounded top corners, square bottom, no border of its own.
        const QRectF r=rect(); QPainterPath shape; shape.setFillRule(Qt::WindingFill); shape.addRoundedRect(r,13,13); shape.addRect(r.adjusted(0,r.height()/2.,0,0));
        p.setClipPath(shape); p.fillRect(r,QColor(3,13,18));
        const qint64 wall=m_wall.elapsed();
        auto paintScene=[&](Scene* s,double a,int key){ if(!s||a<=.002) return; p.save(); p.setClipRect(r.adjusted(1,1,-1,-1),Qt::IntersectClip); p.setOpacity(a);
            Frame f=m_frame; f.depart=[this,key](const Event& e,QPointF from){ m_brain.depart(key,e,from+pos()); };
            try{ s->draw(p,f); } catch(...){ m_brain.fail(key,wall); } p.restore(); };
        paintScene(m_brain.leaving(),m_brain.alphaOut(wall),m_brain.leavingKey());
        paintScene(m_brain.active(),m_brain.alphaIn(wall),m_brain.activeKey());
        for(const auto& in:m_inbound){ const double u=clamp01(double(m_clock-in.t)/220.); const auto& ports=m_frame.ports;
            const QPointF from=in.e.worker<ports.size()?ports[in.e.worker].at:QPointF(r.center().x(),0); dot(p,bez(from,targetOf(in.e),u,24,in.e.seed),radius(in.e.k),level(in.e.k)); }
        const QString n=m_brain.notice(wall); if(!n.isEmpty()) text(p,QPointF(r.center().x(),46),n,kBad,11,Qt::AlignHCenter); // below the button row
        p.setPen(QPen(QColor(0x18,0x43,0x4d),1)); p.drawLine(QPointF(10,28),QPointF(r.right()-10,28));
        if(!m_live){ p.fillRect(r.adjusted(1,1,-1,-1),QColor(3,13,18,90));
            text(p,r.center(),m_everLive?QStringLiteral("MINER STOPPED OR TELEMETRY STALE · EVERYTHING FROZEN WHERE IT WAS"):QStringLiteral("WAITING FOR A RUNNING RIECOIN WORKER"),QColor(0xe6,0xc3,0x6a),12,Qt::AlignHCenter); }
    }
private:
    QPointF targetOf(const Event& e) const { if(auto* g=dynamic_cast<Gauss*>(m_brain.active())) return g->entryFor(m_frame,e.worker); return m_brain.active()?m_brain.active()->entry(m_frame):QPointF(); }
    void syncButtons(){ for(auto& [k,b]:m_buttons){ b->setChecked(k==m_brain.activeKey()); } }
    void tick(){
        const qint64 wall=m_wall.elapsed();
        m_live = m_host.live && m_host.live(); m_everLive = m_everLive || m_live;
        if(m_live) m_clock += std::min<qint64>(250, wall-m_lastWall);
        m_lastWall=wall;
        Frame f; f.band=QRectF(rect()).adjusted(0,28,0,0); f.now=m_clock; f.bits=m_host.bits?m_host.bits():0;
        if(m_host.ports) for(auto port:m_host.ports()){ port.at-=QPointF(pos()); f.ports.push_back(port); f.totalCs+=port.cs; }
        m_frame=f;
        for(auto it=m_inbound.begin(); it!=m_inbound.end();){ if(m_clock-it->t>=220){ const Event e=it->e; it=m_inbound.erase(it); Frame fr=m_frame; const int key=m_brain.activeKey();
                fr.depart=[this,key](const Event& ev,QPointF from){ m_brain.depart(key,ev,from+pos()); }; m_brain.arrive(e,fr,targetOf(e)+pos()); } else ++it; }
        m_brain.tick(wall); syncButtons();
        if(isVisible()) update();
        m_flights->step(wall,!m_live);
    }
    void toGraph(const Event& e, QPointF fromInSurface){ m_flights->launch(e,fromInSurface,m_flights->clock(),m_host.graphAnchor,m_host.graphRect?m_host.graphRect():QRectF()); }
    struct In{ Event e; qint64 t; };
    Host m_host; Switcher m_brain; FlightLayer* m_flights{}; QTimer m_timer; QElapsedTimer m_wall;
    std::vector<std::pair<int,QToolButton*>> m_buttons; std::deque<In> m_inbound; Frame m_frame;
    qint64 m_clock{0}, m_lastWall{0}; quint64 m_salt{0}; bool m_live{false}, m_everLive{false};
};

} // namespace RiecoinAnim
