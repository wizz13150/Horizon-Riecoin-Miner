#include "riecoin_constellation_graph.h"
#include "horizon_workspace_style.h"
#include "horizon_device_visuals.h"
#include "horizon_graph_controls.h"
#include "horizon_graph_tooltip.h"
#include "horizon_graph_ranges.h"
#include <QButtonGroup>
#include <QGridLayout>

#include <QComboBox>
#include <QDateTime>
#include <QHeaderView>
#include <QHideEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShowEvent>
#include <QSplitter>
#include <QTableWidget>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

using namespace riecoin_archive;
namespace {
// Fonts/identity accents call the existing Gapcoin renderer. Tuple class is
// encoded by shape, never by a fabricated ACK or block-confirmation colour.
void marker(QPainter& p, const QPointF& center, int prime, qreal radius) {
    if(prime>=8){
        p.drawLine(center+QPointF(-radius,-radius),center+QPointF(radius,radius));
        p.drawLine(center+QPointF(-radius,radius),center+QPointF(radius,-radius));
        if(prime==9)p.drawEllipse(center,radius+2,radius+2);
        return;
    }
    if (prime == 5) p.drawEllipse(center, radius, radius);
    else if (prime == 6) p.drawRect(QRectF(center.x() - radius, center.y() - radius, 2 * radius, 2 * radius));
    else {
        const QPolygonF diamond{center + QPointF(0, -radius - 1), center + QPointF(radius + 1, 0), center + QPointF(0, radius + 1), center + QPointF(-radius - 1, 0)};
        p.drawPolygon(diamond);
    }
}
QString xTickLabel(qint64 x, DensityAxis axis, long double span) {
    if (axis == DensityAxis::DiscoverySequence) return QStringLiteral("#%1").arg(x);
    const auto date = QDateTime::fromMSecsSinceEpoch(x, Qt::UTC);
    if (span >= 48.0L * 60.0L * 60.0L * 1000.0L) return date.toString(QStringLiteral("MM-dd"));
    if (span >= 6.0L * 60.0L * 60.0L * 1000.0L) return date.toString(QStringLiteral("MM-dd HH:mm"));
    if (span >= 60.0L * 1000.0L) return date.toString(QStringLiteral("HH:mm"));
    return date.toString(QStringLiteral("HH:mm:ss"));
}
}

class RiecoinConstellationGraph::Canvas final : public QWidget {
public:
    explicit Canvas(RiecoinConstellationGraph* owner) : QWidget(owner), m_owner(owner) {
        // Mining embeds this canvas below the device rail. A fixed 180 px
        // minimum forced the child outside its parent and clipped the axes.
        setMinimumHeight(90); setMouseTracking(true);
        m_bubble=new HorizonGraphBubble(owner);
        setToolTip(QStringLiteral("Wheel: zoom · drag: pan · click: exact cell members · double-click: zoom into cell. Density is display aggregation only; records are never removed."));
    }
    QRectF plot() const { return QRectF(66, 30, std::max(1, width() - 90), std::max(1, height() - 76)); }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), HorizonDeviceVisuals::canvasBrush(rect()));
        const auto& f = m_owner->m_frame; const QRectF graph = plot();
        p.setFont(HorizonDeviceVisuals::font(8, QFont::Normal, true)); p.setPen(QColor(QStringLiteral("#779f9d")));
        p.drawText(QRectF(10, 4, width() - 20, 18), Qt::AlignLeft,
            QStringLiteral("CONSTELLATIONS · candidate size (bits) · %1").arg(f.complete ? QStringLiteral("exact viewport counts") : QStringLiteral("partial density scan")));
        p.setPen(QPen(QColor(42, 82, 88, 105), 1)); p.drawRect(graph);
        const long double xSpan = static_cast<long double>(f.viewport.right) - f.viewport.left;
        int xTicks = std::clamp(qFloor(graph.width() / 170.0), 3, 6);
        if (xSpan < xTicks) xTicks = std::max(2, int(xSpan));
        const int yTicks = std::clamp(qFloor(graph.height() / 70.0), 3, 6);
        p.setPen(QPen(QColor(42, 82, 88, 105), 1));
        for (int n = 1; n < xTicks; ++n) {
            const qreal x = graph.left() + graph.width() * n / xTicks;
            p.drawLine(QPointF(x, graph.top()), QPointF(x, graph.bottom()));
        }
        for (int n = 1; n < yTicks; ++n) {
            const qreal y = graph.bottom() - graph.height() * n / yTicks;
            p.drawLine(QPointF(graph.left(), y), QPointF(graph.right(), y));
        }
        if (f.columns < 1 || f.rows < 1 || f.bins.isEmpty()) return;
        const auto position = [&](qint64 x, int bits) {
            const long double fx = (static_cast<long double>(x) - f.viewport.left) / (static_cast<long double>(f.viewport.right) - f.viewport.left);
            const double fy = double(bits - f.viewport.bottom) / double(f.viewport.top - f.viewport.bottom);
            return QPointF(graph.left() + graph.width() * double(fx), graph.bottom() - graph.height() * fy);
        };
        p.save(); p.setClipRect(graph.adjusted(-5, -5, 5, 5));
        for (int row = 0; row < f.rows; ++row) for (int col = 0; col < f.columns; ++col) {
            const auto& bin = f.bins[row * f.columns + col]; const qint64 total = bin.total(); if (!total) continue;
            if (total == 1 && bin.singleSequence) {
                for (int c = 0; c < int(bin.counts.size()); ++c) if (bin.counts[c]) {
                    const QColor colour = m_owner->deviceColor(bin.singleDevice);
                    p.setPen(QPen(colour, 1.2)); p.setBrush(colour); marker(p, position(bin.singleX, bin.singleBits), c % DENSITY_CLASS_COUNT + 5, 3.0);
                }
                continue;
            }
            const auto cell = densityCell(f, col, row);
            QRectF box(position(cell.left, cell.top), position(cell.right, cell.bottom));
            box = box.normalized();
            const int visibleLanes = std::max(1, int(f.devices.size()) + int(f.additionalDevices));
            const qreal laneWidth = box.width() / visibleLanes;
            for (int visibleLane = 0; visibleLane < visibleLanes; ++visibleLane) {
                const int lane = visibleLane < f.devices.size() ? visibleLane : DENSITY_DEVICE_LEGEND;
                for (int prime = 0; prime < DENSITY_CLASS_COUNT; ++prime) {
                    const auto count = bin.counts[lane * DENSITY_CLASS_COUNT + prime]; if (!count) continue;
                    const QRectF part(box.left() + visibleLane * laneWidth, box.top() + prime * box.height() / DENSITY_CLASS_COUNT,
                                      std::max<qreal>(1, laneWidth), box.height() / DENSITY_CLASS_COUNT);
                    const QColor colour = HorizonDeviceVisuals::alpha(m_owner->laneColor(lane), std::clamp(55 + int(20 * std::log2(double(count) + 1)), 55, 215));
                    p.fillRect(part, colour);
                    if (part.width() > 10 && part.height() > 10) { p.setBrush(Qt::NoBrush); p.setPen(QPen(m_owner->laneColor(lane), 1)); marker(p, part.center(), prime + 5, 3); }
                }
            }
            if (box.width() > 32 && box.height() > 16) { p.setPen(QColor(QStringLiteral("#e8f7f4"))); p.drawText(box, Qt::AlignCenter, QString::number(total)); }
        }
        if (f.selectedFound && f.selectedInside) {
            qint64 x = f.selected.sequence;
            if (f.axis == DensityAxis::RecordedUtc && !explicitUtcMilliseconds(f.selected.timestamp, &x)) x = f.viewport.left - 1;
            const int bits = candidateBitLength(scalar(f.selected.data, "candidate_hex"));
            if (f.viewport.contains(x, bits)) { p.setBrush(Qt::NoBrush); p.setPen(QPen(QColor(QStringLiteral("#e8f7f4")), 1.8)); p.drawEllipse(position(x, bits), 7, 7); }
        }
        p.restore(); p.setPen(QColor(QStringLiteral("#8eb8b4"))); p.setFont(HorizonDeviceVisuals::font(8, QFont::Normal, true));
        for (int n = 0; n <= yTicks; ++n) {
            const qreal fraction = double(n) / yTicks;
            const qreal y = graph.bottom() - graph.height() * fraction;
            const int bits = n == yTicks ? f.viewport.top - 1 : int(densityEdge(f.viewport.bottom, f.viewport.top, n, yTicks));
            p.drawText(QRectF(1, y - 9, 59, 18), Qt::AlignRight | Qt::AlignVCenter, QString::number(bits));
        }
        for (int n = 0; n <= xTicks; ++n) {
            const qreal fraction = double(n) / xTicks;
            const qreal x = graph.left() + graph.width() * fraction;
            const qint64 value = n == xTicks ? f.viewport.right - 1 : densityEdge(f.viewport.left, f.viewport.right, n, xTicks);
            const qreal segment = graph.width() / xTicks;
            QRectF label(x - segment / 2, graph.bottom() + 5, segment, 18);
            Qt::Alignment alignment = Qt::AlignHCenter;
            if (n == 0) { label.setLeft(graph.left()); alignment = Qt::AlignLeft; }
            else if (n == xTicks) { label.setRight(graph.right()); alignment = Qt::AlignRight; }
            p.drawText(label, alignment | Qt::AlignVCenter, xTickLabel(value, f.axis, xSpan));
        }
        p.drawText(QRectF(graph.left(), graph.bottom() + 22, graph.width(), 16), Qt::AlignCenter,
            f.axis == DensityAxis::RecordedUtc ? QStringLiteral("EXPLICIT RECORDED UTC ONLY") : QStringLiteral("ARCHIVE DISCOVERY SEQUENCE · NOT TIME"));
    }
    void wheelEvent(QWheelEvent* event) override {
        const auto& f = m_owner->m_frame; if (f.columns < 1 || !plot().contains(event->position())) return;
        const double scale = event->angleDelta().y() > 0 ? 0.5 : 2.0;
        const double fx = std::clamp((event->position().x() - plot().left()) / plot().width(), 0.0, 1.0);
        const double fy = std::clamp((plot().bottom() - event->position().y()) / plot().height(), 0.0, 1.0);
        const long double oldSpan = static_cast<long double>(f.viewport.right) - f.viewport.left;
        const qint64 span = std::max<qint64>(1, qint64(std::min<long double>(oldSpan * scale, 1.0e16L)));
        const int height = std::clamp(qRound((f.viewport.top - f.viewport.bottom) * scale), 1, 4097);
        const qint64 left = qint64(f.viewport.left + oldSpan * fx - static_cast<long double>(span) * fx);
        const int bottom = std::clamp(int(f.viewport.bottom + (f.viewport.top - f.viewport.bottom) * fy - height * fy), 0, 4097 - height);
        m_owner->zoomTo({left, left + span, bottom, bottom + height}); event->accept();
    }
    void mousePressEvent(QMouseEvent* event) override { m_press = event->position(); m_drag = false; }
    void mouseMoveEvent(QMouseEvent* event) override {
        if (event->buttons() & Qt::LeftButton) {m_bubble->hide(); if ((event->position() - m_press).manhattanLength() > 5) m_drag = true; return; }
        const auto cell = cellAt(event->position()); if (cell.first < 0) {m_bubble->hide();return;}
        const auto& f = m_owner->m_frame; const auto& bin = f.bins[cell.second * f.columns + cell.first];
        const auto bounds = densityCell(f, cell.first, cell.second);
        if(!bin.total()){m_bubble->hide();return;}
        QString text=QStringLiteral("<div class='headline'>RIECOIN · %1 RECORDED CONSTELLATION(S)</div><div class='device'>%2 · ACK / block confirmation is separate</div><table>")
            .arg(bin.total()).arg(f.complete?QStringLiteral("Exact viewport counts"):QStringLiteral("Partial scan"));
        if(bin.total()==1)text+=HorizonGraphTooltip::row("DEVICE",bin.singleDevice);
        const auto timeLabel=[&](qint64 x){return f.axis==DensityAxis::RecordedUtc?QDateTime::fromMSecsSinceEpoch(x,Qt::UTC).toString(Qt::ISODateWithMs):QStringLiteral("#%1").arg(x);};
        text+=HorizonGraphTooltip::row(f.axis==DensityAxis::RecordedUtc?"OBSERVED UTC":"SEQUENCE",bin.total()==1?timeLabel(bin.singleX):timeLabel(bounds.left)+QStringLiteral(" → ")+timeLabel(bounds.right)+QStringLiteral(" (exclusive)"));
        text+=HorizonGraphTooltip::row("CANDIDATE BITS",bin.total()==1?QString::number(bin.singleBits):QStringLiteral("[%1, %2)").arg(bounds.bottom).arg(bounds.top));
        for (int lane = 0; lane <= DENSITY_DEVICE_LEGEND; ++lane) {
            if (lane >= f.devices.size() && lane != DENSITY_DEVICE_LEGEND) continue;
            if (lane == DENSITY_DEVICE_LEGEND && !f.additionalDevices) continue;
            qint64 laneTotal=0;for(int q=0;q<DENSITY_CLASS_COUNT;++q)laneTotal+=bin.counts[lane*DENSITY_CLASS_COUNT+q];
            if(!laneTotal)continue;
            const QString name=lane<f.devices.size()?f.devices[lane].name:QStringLiteral("Other devices");
            const int base=lane*DENSITY_CLASS_COUNT;
            text+=HorizonGraphTooltip::row(name,QStringLiteral("Q5: %1 · Q6: %2 · Q7: %3 · Q8 sci: %4 · Q9 sci: %5").arg(bin.counts[base]).arg(bin.counts[base+1]).arg(bin.counts[base+2]).arg(bin.counts[base+3]).arg(bin.counts[base+4]));
        }
        text+=HorizonGraphTooltip::row("DETAILS","Click for exact members and proof details.")+QStringLiteral("</table>");
        QToolTip::hideText();m_bubble->present(this,event->position(),event->position(),text,bin.total()==1?m_owner->deviceColor(bin.singleDevice):QColor("#69efc5"));
    }
    void leaveEvent(QEvent* event) override {m_bubble->hide();QWidget::leaveEvent(event);}
    bool event(QEvent* event) override {if(event->type()==QEvent::ToolTip&&m_bubble->isVisible())return true;return QWidget::event(event);}
    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton) return;
        const auto& f = m_owner->m_frame;
        if (m_drag && f.columns > 0) {
            const auto delta = event->position() - m_press;
            const qint64 dx = qint64(delta.x() / plot().width() * (static_cast<long double>(f.viewport.right) - f.viewport.left));
            const int dy = qRound(delta.y() / plot().height() * (f.viewport.top - f.viewport.bottom));
            const int bottom = std::clamp(f.viewport.bottom + dy, 0, 4097 - (f.viewport.top - f.viewport.bottom));
            m_owner->zoomTo({f.viewport.left - dx, f.viewport.right - dx, bottom, bottom + f.viewport.top - f.viewport.bottom});
        } else { const auto cell = cellAt(event->position()); if (cell.first >= 0) m_owner->pickCell(cell.first, cell.second); }
    }
    void mouseDoubleClickEvent(QMouseEvent* event) override {
        const auto cell = cellAt(event->position()); if (cell.first >= 0) m_owner->zoomTo(densityCell(m_owner->m_frame, cell.first, cell.second));
    }
private:
    QPair<int, int> cellAt(QPointF point) const {
        const auto& f = m_owner->m_frame; if (f.columns < 1 || f.rows < 1 || !plot().contains(point)) return {-1, -1};
        return densityCellAt(f, (point.x() - plot().left()) / plot().width(), (plot().bottom() - point.y()) / plot().height());
    }
    RiecoinConstellationGraph* m_owner;
    HorizonGraphBubble* m_bubble{};
    QPointF m_press;
    bool m_drag{};
};

RiecoinConstellationGraph::RiecoinConstellationGraph(std::shared_ptr<Service> service, int slot, QWidget* parent)
    : QWidget(parent), m_service(std::move(service)), m_slot(std::clamp(slot, 0, 1)) {
    setStyleSheet(HorizonWorkspaceControlStyle()); setObjectName(QStringLiteral("riecoinConstellationGraph"));
    auto* layout = new QVBoxLayout(this); layout->setContentsMargins(4, 50, 4, 4); layout->setSpacing(2);
    m_headerHost=this;
    m_axis = new QComboBox(this); m_axis->setObjectName(QStringLiteral("riecoinDensityAxis"));
    m_axis->addItems({QStringLiteral("Archive discovery sequence (NOT time)"), QStringLiteral("Recorded UTC (known timestamps only)")});
    m_axis->hide(); // Exact axis model retained; visible controls use the Gapcoin renderer.
    auto* sequence=new HorizonGraphToggleButton(QStringLiteral("SEQUENCE"),this);
    auto* time=new HorizonGraphToggleButton(QStringLiteral("TIME"),this);
    sequence->setObjectName(QStringLiteral("riecoinSequenceControl"));
    time->setObjectName(QStringLiteral("riecoinTimeControl"));
    m_timeControl=time;m_sequenceControl=sequence;
    auto* axes=new QButtonGroup(this);axes->addButton(sequence,0);axes->addButton(time,1);
    sequence->setChecked(true);
    for(auto* button:{time,sequence})button->setFixedSize(56,19);
    time->setToolTip(QStringLiteral("Recorded UTC only. Missing timestamps remain available on SEQUENCE, never invented."));
    sequence->setToolTip(QStringLiteral("Archive discovery order, not a time axis."));
    connect(axes,&QButtonGroup::idClicked,this,[this](int axis){m_axis->setCurrentIndex(axis);});
    auto* fit = new HorizonGraphResetButton(this);m_resetControl=fit;
    fit->setObjectName(QStringLiteral("riecoinResetControl"));
    fit->setCheckable(false);fit->setFixedSize(72,21);
    m_legend = new QLabel(this); m_legend->setObjectName(QStringLiteral("riecoinDensityLegend")); m_legend->setTextFormat(Qt::RichText);
    m_legend->setFont(HorizonDeviceVisuals::font(9, QFont::Normal, true));
    m_legend->setWordWrap(true); m_legend->setMaximumHeight(28);m_legend->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    m_timeRanges=new HorizonTimeRangeSelector(this);m_timeRanges->setObjectName(QStringLiteral("riecoinTimeRanges"));
    m_timeRanges->setSelectionHandler([this](int i){
        m_axis->setCurrentIndex(1);selectTimeRange(FrontierTimeRangePresets[i].spanMs);
    });
    layout->addWidget(m_legend);
    m_status = new QLabel(QStringLiteral("Read-only density index pending. No synthetic timestamps."), this);
    m_status->setMaximumHeight(16);m_status->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);layout->addWidget(m_status);
    m_canvas = new Canvas(this); m_canvas->setObjectName(QStringLiteral("riecoinDensityCanvas")); layout->addWidget(m_canvas, 3);
    auto* membershipControls = new QHBoxLayout;
    m_membership = new QLabel(QStringLiteral("Click a density cell to list every overlapping record; no nearest-neighbour substitution."), this);
    m_membership->setWordWrap(true);
    m_newer = new HorizonGraphToggleButton(QStringLiteral("NEWER MEMBERS"), this);
    m_older = new HorizonGraphToggleButton(QStringLiteral("OLDER MEMBERS"), this);
    m_newer->setCheckable(false); m_older->setCheckable(false);
    m_newer->setFixedSize(122, 24); m_older->setFixedSize(122, 24);
    m_older->setObjectName(QStringLiteral("riecoinDensityOlder")); m_newer->setObjectName(QStringLiteral("riecoinDensityNewer"));
    membershipControls->addWidget(m_membership, 1); membershipControls->addWidget(m_newer); membershipControls->addWidget(m_older); layout->addLayout(membershipControls);
    auto* split = new QSplitter(Qt::Horizontal, this);
    m_members = new QTableWidget(0, 4, split); m_members->setObjectName(QStringLiteral("riecoinDensityMembers"));
    m_members->setHorizontalHeaderLabels({QStringLiteral("Device identity / class"), QStringLiteral("Bits"), QStringLiteral("Recorded UTC"), QStringLiteral("Stable record ID")});
    m_members->setSelectionBehavior(QAbstractItemView::SelectRows); m_members->setSelectionMode(QAbstractItemView::SingleSelection); m_members->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_members->horizontalHeader()->setStretchLastSection(true); m_members->verticalHeader()->hide(); m_members->setMinimumHeight(100);
    m_details = new QPlainTextEdit(split); m_details->setObjectName(QStringLiteral("riecoinDensityDetails")); m_details->setReadOnly(true);
    m_details->setPlainText(QStringLiteral("Select an exact membership row for the existing proof details and provenance. Selection remains stable when zooming."));
    split->addWidget(m_members); split->addWidget(m_details); layout->addWidget(split, 2);
    split->hide();m_membership->hide();m_older->hide();m_newer->hide();
    connect(m_axis, &QComboBox::currentIndexChanged, this, [this,axes] {
        const bool isTime=m_axis->currentIndex()!=0;axes->button(isTime?1:0)->setChecked(true);
        m_query.axis=isTime?DensityAxis::RecordedUtc:DensityAxis::DiscoverySequence;
        m_timeRanges->setSelected(isTime?int(FrontierTimeRangePresetCount)-1:-1);
        setHeaderVisible(m_headerVisible);m_resetControl->setZoomed(false);
        m_query.fit=true;m_query.pick=false;m_timeRangeMs=0;request();
    });
    connect(fit, &QPushButton::clicked, this, [this] {
        m_resetControl->setZoomed(false);
        if(m_query.axis==DensityAxis::RecordedUtc){selectTimeRange(0);return;}
        m_query.fit=true;m_query.pick=false;request();
    });
    connect(m_older, &QPushButton::clicked, this, [this] { if (!m_frame.pickComplete || !m_frame.pickHasOlder || m_frame.pickRows.isEmpty()) return; m_pickHistory << m_query.pickBefore; m_query.pickBefore = m_frame.pickRows.back().sequence; request(); });
    connect(m_newer, &QPushButton::clicked, this, [this] { if (m_pickHistory.isEmpty()) return; m_query.pickBefore = m_pickHistory.takeLast(); request(); });
    connect(m_members, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) { if (row >= 0 && row < m_frame.pickRows.size()) selectRecord(m_frame.pickRows[row].id); });
    auto* timer = new QTimer(this); timer->setInterval(250); connect(timer, &QTimer::timeout, this, [this] { if (isVisible()) refreshFrame(); }); timer->start();
    m_lastRequest.start(); m_older->setEnabled(false); m_newer->setEnabled(false); setDeviceColors({});
}
void RiecoinConstellationGraph::setScope(bool current, const QString& gpu) {
    if (m_query.currentSession == current && m_query.gpu == gpu) return;
    m_query.currentSession = current; m_query.gpu = gpu; m_query.fit = true; m_query.pick = false; m_pickHistory.clear(); request();
}
void RiecoinConstellationGraph::zoomTo(const DensityRect& viewport) {
    if (viewport.right <= viewport.left || viewport.top <= viewport.bottom) return;
    m_timeRangeMs=-1;
    m_resetControl->setZoomed(true);
    m_timeRanges->setSelected(-1);
    m_query.fit = false; m_query.viewport = viewport; m_query.pick = false; m_pickHistory.clear(); request();
}
void RiecoinConstellationGraph::selectTimeRange(qint64 durationMs) {
    m_timeRangeMs=std::max<qint64>(0,durationMs);
    m_resetControl->setZoomed(false);
    m_query.fit=m_timeRangeMs==0;m_query.pick=false;m_pickHistory.clear();
    if(m_timeRangeMs){const qint64 end=QDateTime::currentMSecsSinceEpoch()+1;
        m_query.viewport={end-m_timeRangeMs,end,0,4097};}
    int selected=-1;for(int i=0;i<int(FrontierTimeRangePresetCount);++i)
        if(FrontierTimeRangePresets[i].spanMs==m_timeRangeMs)selected=i;
    m_timeRanges->setSelected(selected);
    request();
}
void RiecoinConstellationGraph::pickCell(int col, int row) {
    if (col < 0 || row < 0 || col >= m_frame.columns || row >= m_frame.rows) return;
    m_query.fit = false; m_query.viewport = m_frame.viewport; m_query.pick = true; m_query.pickArea = densityCell(m_frame, col, row); m_query.pickBefore = 0; m_pickHistory.clear();
    m_automaticSinglePick = m_frame.complete && m_frame.bins[row * m_frame.columns + col].total() == 1; request();
}
void RiecoinConstellationGraph::selectRecord(const QString& id) { if (id.isEmpty() || id == m_query.selectedId) return; m_query.selectedId = id; request(); }
void RiecoinConstellationGraph::setSelectionHandler(std::function<void(const Row&)> handler) { m_selectionHandler = std::move(handler); }
QWidget* RiecoinConstellationGraph::timeRangeControls() const { return m_timeRanges; }
void RiecoinConstellationGraph::setHeaderHost(QWidget* host) {
    m_headerHost=host?host:this;
    for(QWidget* control:QList<QWidget*>{m_timeRanges,m_timeControl,m_sequenceControl,m_resetControl})
        control->setParent(m_headerHost);
    layout()->setContentsMargins(4,m_headerHost==this?50:4,4,4);
    setHeaderVisible(m_headerVisible);
}
void RiecoinConstellationGraph::positionHeader(const QRectF& graph) {
    m_timeRanges->setGeometry(HorizonGraphControls::timeRangePanel(graph).toRect());
    m_resetControl->setGeometry(HorizonGraphControls::reset(graph).toRect());
    m_timeControl->setGeometry(HorizonGraphControls::axis(graph,0).toRect());
    m_sequenceControl->setGeometry(HorizonGraphControls::axis(graph,1).toRect());
}
void RiecoinConstellationGraph::setHeaderVisible(bool visible) {
    m_headerVisible=visible;
    m_timeRanges->setVisible(visible&&m_axis->currentIndex()==1);
    for(auto* control:{m_timeControl,m_sequenceControl,static_cast<QPushButton*>(m_resetControl)})control->setVisible(visible);
}
void RiecoinConstellationGraph::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);if(m_headerHost==this)positionHeader(rect());
}
QColor RiecoinConstellationGraph::deviceColor(const QString& identity, const QString& kind) {
    return HorizonDeviceVisuals::identityColor(m_deviceColors, identity, kind);
}
QColor RiecoinConstellationGraph::laneColor(int lane) {
    if (lane >= m_frame.devices.size()) return QColor(QStringLiteral("#779f9d")); // existing Horizon neutral text/grid colour, not a device identity
    const auto& device = m_frame.devices[lane]; return deviceColor(device.identity, device.kind);
}
void RiecoinConstellationGraph::renderLegend() {
    QStringList labels;
    for (const auto& device : m_frame.devices) {
        const QColor supplied(device.color); if (supplied.isValid()) m_deviceColors.insert(device.identity, supplied);
        labels << QStringLiteral("<span style='color:%1'>%2</span>").arg(deviceColor(device.identity, device.kind).name(), device.name.left(42).toHtmlEscaped());
    }
    if (m_frame.additionalDevices) labels << QStringLiteral("Additional identities: exact counts and paginated provenance retained");
    if (labels.isEmpty()) labels << QStringLiteral("No indexed device identities yet");
    const QString classes = QStringLiteral("○ 5-of-7 min5-with-holes · □ 6-of-7 min5-with-holes · ◇ 7-of-7 strict Q7 candidate · × Q8 sci · ⊗ Q9 sci<br>Highest verified class, no double counting. Q8/Q9: GMP64 scientific replay, not certificates or new share classes; legacy runs did not measure extensions.");
    m_legend->setText(labels.join(QStringLiteral(" · ")) + QStringLiteral("<br>") + classes);
    m_legend->setToolTip(labels.join(QStringLiteral(" · "))+QStringLiteral("<br>")+classes+QStringLiteral("<br>Density aggregation preserves exact membership; strict-prefix counters and ACK/block outcomes are separate. Colours follow stable device identity."));
}
void RiecoinConstellationGraph::setDeviceColors(const QHash<QString, QColor>& sourceColors) {
    for (auto it = sourceColors.cbegin(); it != sourceColors.cend(); ++it) if (it.value().isValid()) m_suppliedColors.insert(it.key().trimmed().toLower(), it.value());
    m_deviceColors = m_suppliedColors; renderLegend();
    m_canvas->update();
}
void RiecoinConstellationGraph::showEvent(QShowEvent* event) { QWidget::showEvent(event);setHeaderVisible(true);m_query.active = true;request(); }
void RiecoinConstellationGraph::hideEvent(QHideEvent* event) { setHeaderVisible(false);m_query.active = false;request();QWidget::hideEvent(event); }
void RiecoinConstellationGraph::setStatusText(const QString& text) {
    if (text == m_lastStatusText) return;
    m_lastStatusText = text;
    m_status->setText(text);
    m_status->setToolTip(text);
}
void RiecoinConstellationGraph::request() {
    ++m_query.token; m_lastRequest.restart(); m_service->requestDensity(m_slot, m_query);
    if (!m_query.active) return;
    if (m_frame.complete && m_frame.token) {
        // A background refresh is not a visual loading state. Keep the old
        // snapshot AND its status until its replacement is complete.
        m_status->setToolTip(QStringLiteral("Updating off-screen; %1 recorded tuples remain visible. Source journals are unchanged.").arg(m_frame.matched));
    } else {
        setStatusText(QStringLiteral("BUILDING FIRST COMPLETE SNAPSHOT OFF-SCREEN · source journals are read-only"));
        m_older->setEnabled(false); m_newer->setEnabled(false);
    }
}
void RiecoinConstellationGraph::refreshFrame() {
    const auto frame = m_service->densitySnapshot(m_slot);
    if (!frame.error.isEmpty()) { setStatusText(QStringLiteral("DENSITY INDEX ERROR: %1").arg(frame.error)); return; }
    if (frame.token != m_query.token) return;
    const bool ready = frame.complete && (!m_query.pick || frame.pickComplete);
    if (!ready) {
        if (m_frame.complete && m_frame.token) return;
        setStatusText(QStringLiteral("UPDATING OFF-SCREEN · %1 rows scanned · last complete snapshot remains visible · no partial publication")
            .arg(frame.visited));
        return;
    }

    const bool publish = m_frame.token != frame.token;
    if (!publish) {
        // Generation metadata may advance while the exact pixels for this token
        // remain immutable. Observe it for refresh scheduling without repainting.
        m_frame.newerData = frame.newerData;
    } else {
        m_deviceColors = m_suppliedColors; // viewport-bounded identity colour cache
        m_frame = frame;
        ++m_presentationSwaps;
        renderLegend();
        m_canvas->update();
    }

    QString status = QStringLiteral("%1 recorded tuples · COMPLETE ATOMIC SNAPSHOT · %2")
        .arg(frame.matched)
        .arg(frame.sourceHistoryPending || frame.coordinateIndexPending
                 ? QStringLiteral("history/index catching up off-screen")
                 : QStringLiteral("history retained"));
    if (m_query.axis == DensityAxis::RecordedUtc && frame.missingUtc)
        status += QStringLiteral(" · missing-UTC proofs remain on SEQUENCE");
    setStatusText(status);

    if (!publish) {
        if (frame.complete && (!m_query.pick || frame.pickComplete) && frame.newerData && m_lastRequest.elapsed() > 1500) {
            if(m_query.axis==DensityAxis::RecordedUtc&&m_timeRangeMs>0&&!m_query.pick)selectTimeRange(m_timeRangeMs);
            else request();
        }
        return;
    }

    const bool detailVisible=m_query.pick||frame.selectedFound;
    m_details->parentWidget()->setVisible(detailVisible);m_membership->setVisible(detailVisible);
    m_older->setVisible(detailVisible);m_newer->setVisible(detailVisible);
    m_membership->setText(m_query.pick ? QStringLiteral("CELL MEMBERS: %1%2 · displayed ≤50, exact paginated membership · select a row explicitly").arg(frame.pickTotal).arg(frame.pickComplete ? QString{} : QStringLiteral(" so far (partial)")) : QStringLiteral("Click a density cell for exact members. Overlapping points are never replaced by an arbitrary neighbour."));
    m_members->blockSignals(true); m_members->setRowCount(frame.pickRows.size());
    int chosen = -1;
    for (int i = 0; i < frame.pickRows.size(); ++i) {
        const auto& r = frame.pickRows[i];
        const int primeCount = scalar(r.data, "prime_count").toInt();
        const int science=scalar(r.metadata,"strict_science_length").toInt();
        const QString tupleClass = science>7?QStringLiteral("Q%1 scientific GMP64 · network Q7").arg(science):primeCount == 7 ? QStringLiteral("7-of-7 strict Q7 candidate") : QStringLiteral("%1-of-7 min5-with-holes").arg(primeCount);
        const QStringList cells{QStringLiteral("%1 [%2] · %3").arg(r.gpu, scalar(r.metadata, "device_identity"), tupleClass), scalar(r.metadata, "candidate_bits"), r.timestamp.isEmpty() ? QStringLiteral("not recorded") : r.timestamp, r.id};
        for (int c = 0; c < cells.size(); ++c) { auto* item = new QTableWidgetItem(cells[c]); item->setToolTip(cells[c]); m_members->setItem(i, c, item); }
        if (r.id == m_query.selectedId) chosen = i;
    }
    if (chosen >= 0) m_members->selectRow(chosen); else m_members->clearSelection();
    m_members->blockSignals(false);
    m_older->setEnabled(frame.pickComplete && frame.pickHasOlder); m_newer->setEnabled(frame.pickComplete && !m_pickHistory.isEmpty());
    if (frame.selectedFound) {
        if (m_lastDetailId != frame.selectedId || m_lastDetailInside != frame.selectedInside || m_lastDetailOutcomes != frame.selected.outcomes) {
            m_details->setPlainText((frame.selectedInside ? QStringLiteral("SELECTED PROOF (stable identity)\n") : QStringLiteral("SELECTED PROOF RETAINED — outside current viewport, axis or scope\n")) + details(frame.selected));
            m_lastDetailId = frame.selectedId; m_lastDetailInside = frame.selectedInside;
            m_lastDetailOutcomes = frame.selected.outcomes;
            if (m_selectionHandler) m_selectionHandler(frame.selected);
        }
    }
    if (m_automaticSinglePick && frame.pickComplete) { m_automaticSinglePick = false; if (frame.pickTotal == 1 && frame.pickRows.size() == 1) selectRecord(frame.pickRows[0].id); }
    if (frame.complete && (!m_query.pick || frame.pickComplete) && frame.newerData && m_lastRequest.elapsed() > 1500) {
        if(m_query.axis==DensityAxis::RecordedUtc&&m_timeRangeMs>0&&!m_query.pick)selectTimeRange(m_timeRangeMs);
        else request();
    }
}
