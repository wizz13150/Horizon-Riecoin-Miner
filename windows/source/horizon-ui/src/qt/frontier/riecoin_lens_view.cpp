// Tab 04 · the Tuple Lens. See riecoin_lens_view.h for what is ported from PGN
// Horizon's Number Lens. Palette and proportions: assets/number-lens.html of
// PGN lot 144 (base #071418, panel #0a2025, plate #06161b, line #264247, text
// #e9f4ef, muted #9fb4b7, green #69efc5, orange #ffad4a, axis #a5c2c1).
#include "riecoin_lens_view.h"
#include "riecoin_lens_data.h"
#include "riecoin_network_data.h"

#include <QButtonGroup>
#include <QComboBox>
#include <QFile>
#include <QFileInfo>
#include <QFileDialog>
#include <QFontMetricsF>
#include <QFrame>
#include <QGridLayout>
#include <QHash>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>

using namespace riecoin_lens;

namespace {
const QColor Plate("#06161b"), Line("#264247"), Text("#e9f4ef"), Muted("#9fb4b7"), Green("#69efc5"),
    Orange("#ffad4a"), Quiet("#75979b"), Axis("#a5c2c1"), Note("#efc184"), Deep("#3f9f8a"), Red("#ff6b6b");

const double Pi = 3.14159265358979323846;

QFont mono(int px, bool strong = false) {
    QFont font(QStringLiteral("Consolas")); font.setStyleHint(QFont::Monospace); font.setPixelSize(px);
    if (strong) font.setWeight(QFont::DemiBold);
    return font;
}
QString number(double value, int decimals = 0) { return QLocale(QLocale::English).toString(value, 'f', decimals); }
QString integer(qint64 value) { return QLocale(QLocale::English).toString(value); }
QString signedZ(double z) { return (z >= 0 ? QStringLiteral("+") : QStringLiteral("−")) + number(std::abs(z), 2); }
double twoSided(double z) { return std::erfc(std::abs(z) / std::sqrt(2.0)); }
// Wilson-Hilferty: a chi-square statistic with df degrees as a standard normal score.
double chiZ(double chi, double df) {
    if (df <= 0) return std::numeric_limits<double>::quiet_NaN();
    const double k = 2.0 / (9.0 * df);
    return (std::cbrt(chi / df) - (1.0 - k)) / std::sqrt(k);
}
QString probability(double p) {
    if (!(p == p)) return QStringLiteral("—");
    if (p < 1e-4) return QStringLiteral("below 0.0001");
    return number(p, p < 0.01 ? 4 : 3);
}

struct Scale {
    double a0{}, a1{1}, p0{}, p1{1};
    bool log{false};
    double at(double v) const {
        if (log) { const double l0 = std::log10(a0), l1 = std::log10(a1); return p0 + (std::log10(std::max(v, a0)) - l0) / (l1 - l0) * (p1 - p0); }
        return p0 + (v - a0) / (a1 - a0) * (p1 - p0);
    }
};
QVector<double> ticks(double lo, double hi, int wanted) {
    QVector<double> out;
    if (!(hi > lo)) return out;
    const double raw = (hi - lo) / std::max(1, wanted), magnitude = std::pow(10.0, std::floor(std::log10(raw)));
    const double unit = raw / magnitude, step = (unit < 1.5 ? 1 : unit < 3.5 ? 2 : unit < 7.5 ? 5 : 10) * magnitude;
    for (double v = std::ceil(lo / step) * step; v <= hi + step * 1e-9; v += step) out.append(std::abs(v) < step * 1e-9 ? 0 : v);
    return out;
}
QString tickText(double v, double span) {
    for (const auto& [unit, suffix] : {std::pair{1e12, "T"}, std::pair{1e9, "B"}, std::pair{1e6, "M"}})
        if (span >= 2 * unit || std::abs(v) >= 100 * unit) return number(v / unit, span < 4 * unit ? 1 : 0) + QLatin1String(suffix);
    if (span >= 20 || v == std::floor(v)) return number(v, 0);
    return number(v, span < 0.2 ? 3 : span < 2 ? 2 : 1);
}
QRectF plotArea(const QRectF& area) { return area.adjusted(84, 14, -18, -46); }
void frame(QPainter& p, const QRectF& plot, const Scale& x, const Scale& y, const QString& xTitle, const QString& yTitle, bool xAxis = true) {
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setFont(mono(12));
    if (y.log) {
        for (double v = std::pow(10.0, std::ceil(std::log10(y.a0))); v <= y.a1 * 1.0001; v *= 10) {
            const double py = y.at(v);
            p.setPen(QPen(QColor("#12292e"), 1)); p.drawLine(QPointF(plot.left(), py), QPointF(plot.right(), py));
            p.setPen(Axis); p.drawText(QRectF(plot.left() - 64, py - 9, 58, 18), Qt::AlignRight | Qt::AlignVCenter, integer(qint64(v)));
        }
    } else {
        for (double v : ticks(y.a0, y.a1, 5)) {
            const double py = y.at(v);
            p.setPen(QPen(QColor("#12292e"), 1)); p.drawLine(QPointF(plot.left(), py), QPointF(plot.right(), py));
            p.setPen(Axis); p.drawText(QRectF(plot.left() - 64, py - 9, 58, 18), Qt::AlignRight | Qt::AlignVCenter, tickText(v, y.a1 - y.a0));
        }
    }
    if (xAxis) for (double v : ticks(x.a0, x.a1, 8)) {
        const double px = x.at(v);
        p.setPen(QPen(Line, 1)); p.drawLine(QPointF(px, plot.bottom()), QPointF(px, plot.bottom() + 4));
        p.setPen(Axis); p.drawText(QRectF(px - 50, plot.bottom() + 5, 100, 16), Qt::AlignHCenter | Qt::AlignTop, tickText(v, x.a1 - x.a0));
    }
    p.setPen(QPen(Line, 1)); p.setBrush(Qt::NoBrush); p.drawRect(plot);
    p.setFont(mono(12, true)); p.setPen(QColor("#d3ebde"));
    p.drawText(QRectF(plot.left(), plot.bottom() + 24, plot.width(), 18), Qt::AlignCenter, xTitle);
    p.save(); p.translate(plot.left() - 64, plot.center().y()); p.rotate(-90);
    p.drawText(QRectF(-plot.height() / 2, -16, plot.height(), 16), Qt::AlignCenter, yTitle); p.restore();
    p.setRenderHint(QPainter::Antialiasing, true);
}
void note(QPainter& p, const QPointF& at, const QString& text, Qt::Alignment align = Qt::AlignLeft) {
    p.setFont(mono(11));
    const double width = QFontMetricsF(p.font()).horizontalAdvance(text) + 8;
    const QRectF box(align & Qt::AlignRight ? at.x() - width : at.x(), at.y() - 9, width, 18);
    p.fillRect(box, QColor(6, 22, 27, 215)); p.setPen(Note);
    p.drawText(box, Qt::AlignCenter, text);
}

// One view of the lens: what it reads, what it draws, what it says.
class Lens {
public:
    virtual ~Lens() = default;
    QString key, title, eyebrow, lead, card;
    QStringList tags;                       // live, computed, null, new
    std::array<std::pair<QString, QString>, 3> reading;
    QStringList keys;                       // "#colour|label"
    bool hasNull{false}, zoomable{false}, stepper{false}, byDesign{false};
    bool networkAware{false}; // reads the aggregates, so the chain counts in network mode
    // Results of the last compute().
    bool empty{true};
    QString emptyText{QStringLiteral("No tuple has been read yet.")};
    QString facts, board;
    double z{std::numeric_limits<double>::quiet_NaN()};
    virtual void compute(const Corpus& corpus, int device) = 0;
    virtual void paint(QPainter& p, const QRectF& area, bool null, double v0, double v1) = 0;
    virtual QString csv() const = 0;
    virtual void step(int) {}
    virtual QString stepLabel() const { return {}; }
protected:
    static bool selected(const Tuple& t, int device) { return device < 0 || t.device == device; }
    static QString row(const QString& term, const QString& value) {
        return QStringLiteral("<tr><td style='color:#9fb4b7;padding:0 10px 5px 0'>%1</td><td style='color:#e9f4ef;padding:0 0 5px 0'><b>%2</b></td></tr>").arg(term, value);
    }
    static QString table(const QStringList& rows) { return QStringLiteral("<table cellspacing='0' cellpadding='0'>") + rows.join(QString{}) + QStringLiteral("</table>"); }
};

// ---- Tuple classes --------------------------------------------------------------------
class ClassesLens final : public Lens {
    std::array<qint64, 8> n{}; int open{5}; double p{}, e7{}; bool fitted{};
public:
    ClassesLens() {
        key = "classes"; title = "Tuple classes"; eyebrow = "HOW MANY OF SEVEN";
        lead = "Every tuple your devices journaled, by how many of its seven members are prime. The orange marks are an independence null: each open member prime with one common chance, fitted from the 5/7 and 6/7 counts.";
        card = "5/7, 6/7 and 7/7 counts, and how many 7/7 an independence null expects.";
        tags = {"live", "null"}; hasNull = true;
        keys = {"#69efc5|recorded tuples", "#ffad4a|independence null (fitted)"};
        reading = {{{"What you see", "One bar per class on a logarithmic scale: each step of the grid is ten times more tuples."},
                    {"The null model", "Members that are prime in every recorded tuple are taken as required by the engine; the others are drawn independently with one chance p. p comes from the ratio of 6/7 to 5/7, so those two marks match by construction. Only the 7/7 mark is a prediction."},
                    {"Caveats", "A share is not a block. The null says nothing about block time; it only asks whether 7/7 tuples are as rare as independent members would make them."}}};
    }
    void compute(const Corpus& c, int device) override {
        n = {}; std::array<qint64, 7> holes{};
        for (const auto& t : c.tuples) if (selected(t, device)) {
            ++n[t.primeCount];
            for (int i = 0; i < 7; ++i) if (!((t.fermat >> i) & 1)) ++holes[i];
        }
        const qint64 total = n[5] + n[6] + n[7];
        empty = total == 0; fitted = false; z = std::numeric_limits<double>::quiet_NaN(); board.clear();
        open = 0; for (auto h : holes) if (h > 0) ++open;
        if (open < 2) open = 5;
        QStringList rows{row("Tuples read", integer(total)), row("5/7", integer(n[5])), row("6/7", integer(n[6])), row("7/7", integer(n[7]))};
        if (n[5] > 0 && n[6] > 0) {
            const double r = double(n[6]) / double(n[5]);
            p = r * (open - 1) / (2.0 + r * (open - 1)); e7 = n[6] * p / (open * (1.0 - p)); fitted = true;
            z = e7 > 0 ? (n[7] - e7) / std::sqrt(e7) : z;
            rows << row("Open members", QString::number(open) + " of 7") << row("Fitted chance p", number(p, 4))
                 << row("7/7 expected (null)", number(e7, 2)) << row("7/7 recorded", integer(n[7]))
                 << row("Chance of none (null)", number(std::exp(-e7), 3));
            board = QStringLiteral("%1 recorded 7/7 against %2 expected").arg(integer(n[7]), number(e7, 2));
        } else rows << row("Null model", "needs both 5/7 and 6/7 tuples");
        facts = table(rows);
    }
    void paint(QPainter& p_, const QRectF& area, bool null, double, double) override {
        const QRectF plot = plotArea(area);
        const double top = std::max<double>({double(n[5]), double(n[6]), double(n[7]), 10.0}) * 3;
        Scale x{0, 3, plot.left(), plot.right()}, y{0.5, top, plot.bottom(), plot.top(), true};
        frame(p_, plot, x, y, "primes among the seven members", "tuples (log scale)", false);
        const double expected[3] = {double(n[5]), double(n[6]), e7};
        for (int k = 0; k < 3; ++k) {
            const qint64 count = n[5 + k];
            const QRectF bar(x.at(k + 0.25), y.at(std::max<double>(count, 0.5)), x.at(k + 0.75) - x.at(k + 0.25), plot.bottom() - y.at(std::max<double>(count, 0.5)));
            if (count > 0) p_.fillRect(bar, QColor(105, 239, 197, 190));
            p_.setFont(mono(13, true)); p_.setPen(Text);
            p_.drawText(QRectF(bar.left() - 30, std::min(bar.top(), plot.bottom()) - 22, bar.width() + 60, 18), Qt::AlignCenter, integer(count));
            p_.setFont(mono(12)); p_.setPen(Axis);
            p_.drawText(QRectF(bar.left() - 30, plot.bottom() + 5, bar.width() + 60, 16), Qt::AlignCenter, QStringLiteral("%1/7").arg(5 + k));
            if (null && fitted && expected[k] >= 0.5 * 1.0001) {
                const double py = y.at(expected[k]);
                p_.setPen(QPen(Orange, 2)); p_.drawLine(QPointF(bar.left() - 12, py), QPointF(bar.right() + 12, py));
                if (k == 2) note(p_, QPointF(plot.right() - 6, py - 30), QStringLiteral("null expects %1").arg(number(e7, 2)), Qt::AlignRight);
            } else if (null && fitted && k == 2) {
                note(p_, QPointF(plot.right() - 6, plot.bottom() - 12), QStringLiteral("null expects %1 (below the scale)").arg(number(e7, 2)), Qt::AlignRight);
            }
        }
    }
    QString csv() const override {
        QString out = "class,recorded,null_expected\n";
        out += QStringLiteral("5/7,%1,%2\n6/7,%3,%4\n7/7,%5,%6\n").arg(n[5]).arg(fitted ? QString::number(n[5]) : QString{}).arg(n[6]).arg(fitted ? QString::number(n[6]) : QString{}).arg(n[7]).arg(fitted ? QString::number(e7, 'f', 4) : QString{});
        return out;
    }
};

// ---- Hole map -------------------------------------------------------------------------
class HolesLens final : public Lens {
    std::array<qint64, 7> h5{}, h6{}; std::array<std::array<qint64, 7>, 7> pair{};
    qint64 n5{}, n6{}; int open{}, pattern{}; double expected{}, sigma{};
public:
    HolesLens() {
        key = "holes"; title = "Hole map"; eyebrow = "WHICH MEMBER IS MISSING";
        lead = "The journal records how many members of a tuple are prime, not which. The lens tests each member itself (base-2 Fermat) and shows where the composite ones sit: per member on the left, per pair of a 5/7 tuple on the right.";
        card = "Which of the seven members is composite in a 5/7 or 6/7 tuple. Computed by the lens.";
        tags = {"computed", "null", "new"}; hasNull = true;
        keys = {"#69efc5|missing in a 5/7 tuple", "#3f9f8a|missing in a 6/7 tuple", "#ffad4a|uniform null ± 2σ"};
        reading = {{{"What you see", "Seven columns, one per member of the constellation (its offset from the first). A tall column is a member that is often the composite one."},
                    {"The null model", "Among the members that are ever missing, a hole falls on each with the same chance. The band is two standard deviations of that count; the statistic compares all open members at once."},
                    {"Caveats", "A base-2 Fermat test is a probable-prime test, not a proof; the lens checks that its count equals the recorded count for every tuple and says how many agree."}}};
    }
    void compute(const Corpus& c, int device) override {
        h5 = {}; h6 = {}; pair = {}; n5 = n6 = 0; qint64 total = 0, agree = 0; std::array<qint64, 2> patterns{};
        for (const auto& t : c.tuples) if (selected(t, device)) {
            ++total; ++patterns[t.pattern & 1];
            int passed = 0; for (int i = 0; i < 7; ++i) passed += (t.fermat >> i) & 1;
            if (passed != t.primeCount) continue;
            ++agree;
            if (t.primeCount == 5) { ++n5; int first = -1; for (int i = 0; i < 7; ++i) if (!((t.fermat >> i) & 1)) { ++h5[i]; if (first < 0) first = i; else { ++pair[first][i]; ++pair[i][first]; } } }
            else if (t.primeCount == 6) { ++n6; for (int i = 0; i < 7; ++i) if (!((t.fermat >> i) & 1)) ++h6[i]; }
        }
        pattern = patterns[1] > patterns[0] ? 1 : 0;
        empty = total == 0; z = std::numeric_limits<double>::quiet_NaN(); board.clear();
        open = 0; qint64 holes = 0, best = -1, worst = -1; int bestAt = 0, worstAt = 0;
        for (int i = 0; i < 7; ++i) { const qint64 h = h5[i] + h6[i]; holes += h; if (h > 0) { ++open; if (h > best) { best = h; bestAt = i; } if (worst < 0 || h < worst) { worst = h; worstAt = i; } } }
        QStringList rows{row("Tuples read", integer(total)), row("Fermat count = recorded count", QStringLiteral("%1 of %2").arg(integer(agree), integer(total))),
                         row("Holes placed", integer(holes))};
        expected = sigma = 0;
        if (open >= 2 && holes > 0) {
            expected = (2.0 * n5 + n6) / open;
            const double variance = n5 * (2.0 / open) * (1 - 2.0 / open) + n6 * (1.0 / open) * (1 - 1.0 / open);
            sigma = std::sqrt(variance);
            double q = 0; for (int i = 0; i < 7; ++i) { const double h = double(h5[i] + h6[i]); if (h > 0) q += (h - expected) * (h - expected) / variance; }
            q *= double(open - 1) / open;
            z = chiZ(q, open - 1);
            const int* o = patternOffsets(pattern);
            QStringList closed; for (int i = 0; i < 7; ++i) if (h5[i] + h6[i] == 0) closed << QStringLiteral("+%1").arg(o[i]);
            rows << row("Never missing", closed.isEmpty() ? "none" : closed.join(", ")) << row("Open members", QString::number(open))
                 << row("Expected per open member", number(expected, 1) + " ± " + number(2 * sigma, 1))
                 << row("Most often missing", QStringLiteral("+%1 (%2)").arg(o[bestAt]).arg(integer(best)))
                 << row("Least often missing", QStringLiteral("+%1 (%2)").arg(o[worstAt]).arg(integer(worst)))
                 << row("Chi-square", QStringLiteral("%1 on %2 degrees").arg(number(q, 2)).arg(open - 1)) << row("Distance from the null", signedZ(z) + " σ");
            board = QStringLiteral("holes over %1 open members, chi-square %2").arg(open).arg(number(q, 2));
        }
        facts = table(rows);
    }
    void paint(QPainter& p, const QRectF& area, bool null, double, double) override {
        const int* o = patternOffsets(pattern);
        QRectF left = area; left.setWidth(area.width() * 0.60);
        const QRectF plot = plotArea(left);
        double top = 10; for (int i = 0; i < 7; ++i) top = std::max(top, double(h5[i] + h6[i]));
        top = std::max(top, expected + 2 * sigma) * 1.15;
        Scale x{0, 7, plot.left(), plot.right()}, y{0, top, plot.bottom(), plot.top()};
        frame(p, plot, x, y, "member of the constellation (offset from the first)", "times missing", false);
        for (int i = 0; i < 7; ++i) {
            const double l = x.at(i + 0.2), r = x.at(i + 0.8);
            p.fillRect(QRectF(l, y.at(h5[i]), r - l, plot.bottom() - y.at(h5[i])), QColor(105, 239, 197, 190));
            p.fillRect(QRectF(l, y.at(h5[i] + h6[i]), r - l, y.at(h5[i]) - y.at(h5[i] + h6[i])), Deep);
            p.setFont(mono(12)); p.setPen(Axis);
            p.drawText(QRectF(l - 20, plot.bottom() + 5, r - l + 40, 16), Qt::AlignCenter, QStringLiteral("+%1").arg(o[i]));
            p.setFont(mono(12, true)); p.setPen(Text);
            p.drawText(QRectF(l - 20, y.at(h5[i] + h6[i]) - 20, r - l + 40, 16), Qt::AlignCenter, integer(h5[i] + h6[i]));
        }
        if (null && expected > 0) {
            p.fillRect(QRectF(plot.left(), y.at(expected + 2 * sigma), plot.width(), y.at(expected - 2 * sigma) - y.at(expected + 2 * sigma)), QColor(255, 173, 74, 36));
            p.setPen(QPen(Orange, 1.5, Qt::DashLine)); p.drawLine(QPointF(plot.left(), y.at(expected)), QPointF(plot.right(), y.at(expected)));
            note(p, QPointF(plot.left() + 8, y.at(expected - 2 * sigma) + 14), "uniform over the open members");
        }
        // Which two are missing together, 5/7 tuples.
        QRectF right = area; right.setLeft(left.right() + 8);
        const double side = std::min(right.width() - 70, right.height() - 76), cellSide = side / 7;
        const QPointF origin(right.left() + 52, right.top() + 30);
        qint64 most = 1; for (const auto& line : pair) for (auto v : line) most = std::max(most, v);
        p.setFont(mono(12, true)); p.setPen(QColor("#d3ebde"));
        p.drawText(QRectF(origin.x(), right.top() + 6, side, 18), Qt::AlignCenter, "missing together (5/7 tuples)");
        for (int i = 0; i < 7; ++i) {
            p.setFont(mono(11)); p.setPen(Axis);
            p.drawText(QRectF(origin.x() - 44, origin.y() + i * cellSide, 38, cellSide), Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("+%1").arg(o[i]));
            p.drawText(QRectF(origin.x() + i * cellSide, origin.y() + side + 3, cellSide, 16), Qt::AlignCenter, QStringLiteral("+%1").arg(o[i]));
            for (int j = 0; j < 7; ++j) {
                const QRectF box(origin.x() + j * cellSide + 1, origin.y() + i * cellSide + 1, cellSide - 2, cellSide - 2);
                if (i == j) { p.fillRect(box, QColor("#0a1d21")); continue; }
                const double share = double(pair[i][j]) / most;
                p.fillRect(box, QColor(105, 239, 197, int(22 + 190 * share)));
                if (cellSide >= 30) { p.setPen(share > 0.55 ? QColor("#06221c") : Text); p.setFont(mono(11)); p.drawText(box, Qt::AlignCenter, integer(pair[i][j])); }
            }
        }
        if (null && open >= 2 && n5 > 0)
            note(p, QPointF(origin.x(), origin.y() + side + 30), QStringLiteral("uniform null: %1 per open pair").arg(number(double(n5) / (open * (open - 1) / 2.0), 1)));
    }
    QString csv() const override {
        const int* o = patternOffsets(pattern);
        QString out = "member,offset,missing_in_5of7,missing_in_6of7,null_expected\n";
        for (int i = 0; i < 7; ++i) out += QStringLiteral("%1,%2,%3,%4,%5\n").arg(i).arg(o[i]).arg(h5[i]).arg(h6[i]).arg(h5[i] + h6[i] > 0 ? QString::number(expected, 'f', 2) : QStringLiteral("0"));
        out += "\npair_first_offset,pair_second_offset,missing_together_5of7\n";
        for (int i = 0; i < 7; ++i) for (int j = i + 1; j < 7; ++j) out += QStringLiteral("%1,%2,%3\n").arg(o[i]).arg(o[j]).arg(pair[i][j]);
        return out;
    }
};

// ---- Waiting times --------------------------------------------------------------------
class WaitingLens final : public Lens {
    QVector<double> dt; double mean{}, span{};
public:
    WaitingLens() {
        key = "waiting"; title = "Waiting times"; eyebrow = "TIME BETWEEN TWO SHARES";
        lead = "The time between one submitted tuple and the next from the same engine run, from the engine's own uptime clock. If finds are independent events at a steady rate, the waits follow the orange exponential curve.";
        card = "Seconds between consecutive tuples of a run, against the exponential law of a steady random process.";
        tags = {"live", "null"}; hasNull = true; zoomable = true;
        keys = {"#69efc5|recorded waits", "#ffad4a|exponential null, same mean"};
        reading = {{{"What you see", "A histogram of waits on a logarithmic count scale: an exponential law is a straight falling line. Scroll to zoom the time axis, drag to move, double-click for the full range; the bins are recomputed for what is visible."},
                    {"The null model", "A Poisson process: tuples arrive independently at the mean rate measured here. Its coefficient of variation is exactly 1 and its median is the mean times ln 2."},
                    {"Caveats", "Waits come from share_submitted ticks: a queue or a batch before submission shows up as very short waits. A rate that changes during a run (new difficulty, a job replaced) widens the spread on its own. The mean is fitted from the same data, so the Kolmogorov-Smirnov probability is lenient. Tuples without a recorded tick are left out; while the journal index is still being built at start, ticks arrive after their tuples and the count of waits grows."}}};
    }
    void compute(const Corpus& c, int device) override {
        QVector<QPair<qint64, qint64>> ticks; // session, tick
        for (const auto& t : c.tuples) if (selected(t, device) && t.tickMs >= 0) ticks.append({qint64(t.session), t.tickMs});
        std::sort(ticks.begin(), ticks.end());
        dt.clear(); QSet<qint64> sessions;
        for (int i = 1; i < ticks.size(); ++i) if (ticks[i].first == ticks[i - 1].first) { dt.append((ticks[i].second - ticks[i - 1].second) / 1000.0); sessions.insert(ticks[i].first); }
        std::sort(dt.begin(), dt.end());
        empty = dt.size() < 2; emptyText = "No pair of consecutive tuples with a recorded submission tick yet.";
        z = std::numeric_limits<double>::quiet_NaN(); board.clear(); facts.clear();
        if (empty) return;
        double sum = 0, squares = 0; for (double v : dt) { sum += v; squares += v * v; }
        const double n = dt.size(); mean = sum / n;
        const double sd = std::sqrt(std::max(0.0, squares / n - mean * mean)), cv = mean > 0 ? sd / mean : 0;
        span = dt[std::min<int>(dt.size() - 1, int(n * 0.995))];
        if (span <= 0) span = dt.last() > 0 ? dt.last() : 1;
        double ks = 0;
        for (int i = 0; i < dt.size(); ++i) { const double f = 1 - std::exp(-dt[i] / mean); ks = std::max({ks, std::abs((i + 1) / n - f), std::abs(i / n - f)}); }
        const double lambda = (std::sqrt(n) + 0.12 + 0.11 / std::sqrt(n)) * ks; double pk = 0;
        for (int k = 1; k <= 100; ++k) pk += 2 * ((k & 1) ? 1 : -1) * std::exp(-2.0 * k * k * lambda * lambda);
        pk = std::clamp(pk, 0.0, 1.0);
        z = (cv - 1) * std::sqrt(n);
        facts = table({row("Waits", integer(dt.size())), row("Engine runs", integer(sessions.size())), row("Mean wait", number(mean, 2) + " s"),
            row("Median", number(dt[dt.size() / 2], 2) + " s"), row("Median under the null", number(mean * std::log(2.0), 2) + " s"),
            row("Longest", number(dt.last(), 1) + " s"), row("Coefficient of variation", number(cv, 3) + " (null: 1)"),
            row("Kolmogorov-Smirnov D", number(ks, 4)), row("Probability (lenient)", probability(pk)), row("Distance from the null", signedZ(z) + " σ")});
        board = QStringLiteral("spread of waits %1 times the exponential one").arg(number(cv, 3));
    }
    void paint(QPainter& p, const QRectF& area, bool null, double v0, double v1) override {
        const QRectF plot = plotArea(area);
        const double lo = v0 * span, hi = std::max(v1 * span, lo + span * 1e-6); const int bins = 60;
        QVector<double> counts(bins, 0); double top = 10;
        auto at = [&](double value) { return int(std::lower_bound(dt.begin(), dt.end(), value) - dt.begin()); };
        for (int b = 0; b < bins; ++b) { counts[b] = at(lo + (hi - lo) * (b + 1) / bins) - at(lo + (hi - lo) * b / bins); top = std::max(top, counts[b]); }
        Scale x{lo, hi, plot.left(), plot.right()}, y{0.5, top * 3, plot.bottom(), plot.top(), true};
        frame(p, plot, x, y, "wait between two tuples of the same run (seconds)", "waits per bin (log scale)");
        const double w = plot.width() / bins;
        for (int b = 0; b < bins; ++b) if (counts[b] > 0)
            p.fillRect(QRectF(plot.left() + b * w + 0.5, y.at(counts[b]), w - 1, plot.bottom() - y.at(counts[b])), QColor(105, 239, 197, 190));
        if (null && mean > 0) {
            QPainterPath path; bool started = false;
            for (int b = 0; b < bins; ++b) {
                const double a = lo + (hi - lo) * b / bins, c = lo + (hi - lo) * (b + 1) / bins, e = dt.size() * (std::exp(-a / mean) - std::exp(-c / mean));
                if (e < 0.5) continue;
                const QPointF point(plot.left() + (b + 0.5) * w, y.at(e));
                if (started) path.lineTo(point); else { path.moveTo(point); started = true; }
            }
            p.setPen(QPen(Orange, 2)); p.setBrush(Qt::NoBrush); p.drawPath(path);
        }
    }
    QString csv() const override {
        QString out = "wait_seconds\n"; const int step = std::max<int>(1, dt.size() / 100000);
        for (int i = 0; i < dt.size(); i += step) out += QString::number(dt[i], 'f', 3) + '\n';
        return out;
    }
};

// ---- Number line and arrival order ----------------------------------------------------
class OrdersLens final : public Lens {
    struct Point { quint64 factor; qint32 work; quint8 count; qint64 seq; };
    QVector<Point> points; quint64 top{1}; QStringList works;
public:
    OrdersLens() {
        key = "orders"; title = "Numerical and arrival order"; eyebrow = "TWO ORDERS OF THE SAME TUPLES";
        lead = "Each tuple twice: across, in the order your engines found it; up, by its position on the number line of its job (the recorded factor). A job is one sweep: each new job starts a new rising streak.";
        card = "Each tuple by when it was found and by where it sits on the number line of its job.";
        tags = {"live", "new"}; zoomable = true; byDesign = true;
        keys = {"#69efc5|5/7", "#ffad4a|6/7", "#ffffff|7/7"};
        reading = {{{"What you see", "Rising streaks are sweeps: the engine walks the candidates of a job upward and tuples appear along the way. Scroll to zoom the order axis, drag to move, double-click for all."},
                    {"What to look for", "A streak that stops low is a job replaced early by a new block. Several streaks side by side at once are several devices or jobs interleaved."},
                    {"Caveats", "No null model here: the order is set by the engine, not by chance, so the share of ascending pairs is a description of the sweep, not a test."}}};
    }
    void compute(const Corpus& c, int device) override {
        points.clear(); top = 1; works = c.works;
        for (const auto& t : c.tuples) if (selected(t, device) && t.factorKnown) { points.append({t.factor, t.work, t.primeCount, t.seq}); top = std::max(top, t.factor); }
        empty = points.isEmpty(); emptyText = "No tuple with a recorded factor yet."; board.clear(); z = std::numeric_limits<double>::quiet_NaN();
        if (empty) { facts.clear(); return; }
        qint64 pairs = 0, ascending = 0; QSet<int> seen;
        for (int i = 0; i < points.size(); ++i) { seen.insert(points[i].work); if (i && points[i].work == points[i - 1].work) { ++pairs; ascending += points[i].factor > points[i - 1].factor; } }
        QStringList rows{row("Tuples placed", integer(points.size())), row("Jobs (sweeps)", integer(seen.size())), row("Highest factor", integer(qint64(top)))};
        if (pairs > 0) {
            rows << row("Consecutive pairs in a job", integer(pairs)) << row("Ascending", number(100.0 * ascending / pairs, 1) + " %") << row("If order were chance", "50 %");
            z = (ascending - pairs / 2.0) / std::sqrt(pairs / 4.0);
            board = QStringLiteral("%1 % of consecutive pairs ascend (the engine sweeps upward)").arg(number(100.0 * ascending / pairs, 1));
        }
        facts = table(rows);
    }
    void paint(QPainter& p, const QRectF& area, bool, double v0, double v1) override {
        const QRectF plot = plotArea(area);
        const double n = points.size(), lo = v0 * n, hi = std::max(v1 * n, lo + 1);
        const int first = std::clamp(int(lo), 0, int(n) - 1), last = std::clamp(int(std::ceil(hi)), first + 1, int(n));
        quint64 visibleTop = 1; for (int i = first; i < last; ++i) visibleTop = std::max(visibleTop, points[i].factor);
        Scale x{lo, hi, plot.left(), plot.right()}, y{0, double(visibleTop) * 1.05, plot.bottom(), plot.top()};
        frame(p, plot, x, y, "arrival order (tuples as found)", "factor: position in the job");
        p.save(); p.setClipRect(plot);
        int changes = 0; for (int i = first + 1; i < last; ++i) changes += points[i].work != points[i - 1].work;
        if (changes <= 400) { p.setPen(QPen(QColor("#1b3a40"), 1)); for (int i = first + 1; i < last; ++i) if (points[i].work != points[i - 1].work) p.drawLine(QPointF(x.at(i), plot.top()), QPointF(x.at(i), plot.bottom())); }
        const double size = last - first > 20000 ? 1.5 : last - first > 3000 ? 2.2 : 3.2;
        p.setPen(Qt::NoPen);
        for (int pass = 5; pass <= 7; ++pass) {
            p.setBrush(pass == 5 ? QColor(105, 239, 197, 170) : pass == 6 ? Orange : QColor(Qt::white));
            const double s = pass == 5 ? size : pass == 6 ? size + 1.2 : size + 3;
            for (int i = first; i < last; ++i) if (points[i].count == pass) p.drawEllipse(QPointF(x.at(i + 0.5), y.at(double(points[i].factor))), s / 2, s / 2);
        }
        p.restore();
    }
    QString csv() const override {
        QString out = "arrival_rank,index_sequence,job,factor,primes_of_seven\n";
        for (int i = 0; i < points.size(); ++i) out += QStringLiteral("%1,%2,%3,%4,%5\n").arg(i).arg(points[i].seq).arg(works.value(points[i].work)).arg(points[i].factor).arg(points[i].count);
        return out;
    }
};

// Residue counts of the selected devices, one vector for all primes.
QVector<quint32> residuesOf(const Corpus& c, int device, quint32* tuples) {
    QVector<quint32> counts(residueTotal(), 0); *tuples = 0;
    for (int d = 0; d < c.aggregates.size(); ++d) if (device < 0 || d == device) {
        const auto& a = c.aggregates[d]; *tuples += a.tuples;
        for (int i = 0; i < counts.size() && i < a.residues.size(); ++i) counts[i] += a.residues[i];
    }
    return counts;
}
struct PrimeTest { bool construction{}; int occupied{}; qint64 forbiddenHits{}; double chi{}, df{}, z{std::numeric_limits<double>::quiet_NaN()}, expected{}; };
// built: how many of the first primes some primorial in use covers; those remainders are fixed by construction.
PrimeTest testPrime(const QVector<quint32>& counts, int index, quint32 tuples, const std::array<bool, 2>& patterns, int built = 0) {
    PrimeTest test; const int q = lensPrimes()[index]; const quint32* row = counts.constData() + residueOffset(index);
    quint32 most = 0; for (int r = 0; r < q; ++r) { if (row[r]) ++test.occupied; most = std::max(most, row[r]); }
    test.construction = index < built || (tuples > 0 && most >= 0.3 * tuples);
    QVector<bool> forbidden(q, false);
    for (int pattern = 0; pattern < 2; ++pattern) if (patterns[pattern]) for (int i = 0; i < 7; ++i) forbidden[((q - patternOffsets(pattern)[i] % q) % q)] = true;
    int admissible = 0; for (int r = 0; r < q; ++r) { if (forbidden[r]) test.forbiddenHits += row[r]; else ++admissible; }
    if (test.construction || admissible < 2 || tuples == 0) return test;
    test.expected = double(tuples - test.forbiddenHits) / admissible;
    if (test.expected < 1) return test;
    for (int r = 0; r < q; ++r) if (!forbidden[r]) test.chi += (row[r] - test.expected) * (row[r] - test.expected) / test.expected;
    test.df = admissible - 1; test.z = chiZ(test.chi, test.df);
    return test;
}
std::array<bool, 2> patternsOf(const Corpus& c, int device) {
    // Pattern 1 is tallied mirrored (tallyResidue): every tuple then obeys the forbidden remainders of pattern 0.
    std::array<bool, 2> seen{};
    for (int d = 0; d < c.aggregates.size(); ++d) if (device < 0 || d == device) seen[0] = seen[0] || c.aggregates[d].patternMask != 0;
    return seen;
}
int builtOf(const Corpus& c, int device) {
    int built = 0;
    for (int d = 0; d < c.aggregates.size(); ++d) if (device < 0 || d == device) if (c.aggregates[d].tuples) built = std::max<int>(built, c.aggregates[d].primorialMax);
    return built;
}

// ---- Residue map ----------------------------------------------------------------------
class ResidueMapLens final : public Lens {
    QVector<quint32> counts; quint32 tuples{}; QVector<PrimeTest> tests; int wall{-1};
public:
    ResidueMapLens() {
        key = "residues"; title = "Residue map"; eyebrow = "EVERY CANDIDATE, MODULO EVERY SMALL PRIME";
        lead = "One column per prime up to 1021; in it, each remainder the first member of a tuple leaves when divided by that prime, from 0 at the bottom to the prime at the top. Left of the orange line the remainders are fixed by the primorials in use; right of it they spread. Pattern 1 tuples are drawn as their mirror −(n+20), so that both patterns share one set of forbidden remainders.";
        card = "The first member of each tuple modulo every prime up to 1021: the primorial wall and what lies beyond it.";
        tags = {"computed", "null", "new"}; hasNull = true; zoomable = true; networkAware = true;
        keys = {"#ffad4a|one remainder for all tuples (primorial)", "#69efc5|remainders in use", "#75979b|null strip: within 2σ", "#ff6b6b|null strip: beyond 3σ"};
        reading = {{{"What you see", "The wall is the primorial: candidates are built as a multiple of the product of the first primes plus a fixed offset, so below it the remainder is decided in advance. Scroll to zoom the primes, drag to move, double-click for all."},
                    {"The null model", "Above the wall, seven remainders per prime would make a member divisible by that prime; the sieve removes them. The null spreads the tuples evenly over the other remainders. The strip under the map colours each prime by its distance from that null."},
                    {"Caveats", "A prime where two primorials meet (some jobs include it, some do not) is marked as built, not tested. With few tuples the expected count per remainder is small and the statistic is rough; primes with less than one expected are skipped."}}};
    }
    void compute(const Corpus& c, int device) override {
        counts = residuesOf(c, device, &tuples); const auto patterns = patternsOf(c, device); const int built = builtOf(c, device);
        tests.clear(); wall = -1; empty = tuples == 0; board.clear(); z = std::numeric_limits<double>::quiet_NaN(); facts.clear();
        if (empty) return;
        const auto& primes = lensPrimes(); double chi = 0, df = 0; int tested = 0, beyondTwo = 0; qint64 forbidden = 0;
        for (int i = 0; i < primes.size(); ++i) {
            tests.append(testPrime(counts, i, tuples, patterns, built));
            const auto& t = tests.last();
            if (t.construction) { wall = i; continue; }
            if (t.z == t.z) { ++tested; chi += t.chi; df += t.df; beyondTwo += std::abs(t.z) > 2; forbidden += t.forbiddenHits; }
        }
        QStringList rows{row("Tuples", integer(tuples)), row("Primes shown", QString::number(primes.size()) + " (2 to 1021)"),
                         row("Wall (last built prime)", wall >= 0 ? QString::number(primes[wall]) : QStringLiteral("none"))};
        if (tested > 0) {
            z = chiZ(chi, df);
            rows << row("Primes tested above it", QString::number(tested)) << row("Tuples on a sieved remainder", integer(forbidden))
                 << row("Primes beyond 2σ", QStringLiteral("%1 (chance: about %2)").arg(beyondTwo).arg(number(tested * 0.0455, 1)))
                 << row("All primes together", QStringLiteral("chi-square %1 on %2").arg(number(chi, 0), number(df, 0))) << row("Distance from the null", signedZ(z) + " σ");
            board = QStringLiteral("%1 primes above the wall, %2 beyond 2σ").arg(tested).arg(beyondTwo);
        } else rows << row("Null model", "needs more tuples per remainder");
        facts = table(rows);
    }
    void paint(QPainter& p, const QRectF& area, bool null, double v0, double v1) override {
        const auto& primes = lensPrimes();
        QRectF plot = plotArea(area); if (null) plot.setBottom(plot.bottom() - 14);
        const double n = primes.size(), lo = v0 * n, hi = std::max(v1 * n, lo + 1);
        Scale x{lo, hi, plot.left(), plot.right()}, y{0, 1, plot.bottom(), plot.top()};
        frame(p, plot, x, y, "prime (one column each)", "remainder ÷ prime", false);
        const int first = std::clamp(int(lo), 0, int(n) - 1), last = std::clamp(int(std::ceil(hi)), first + 1, int(n));
        const double w = plot.width() / (hi - lo);
        p.save(); p.setClipRect(plot.adjusted(0, 0, 0, null ? 14 : 0)); p.setRenderHint(QPainter::Antialiasing, false); p.setPen(Qt::NoPen);
        for (int i = first; i < last; ++i) {
            const int q = primes[i]; const quint32* line = counts.constData() + residueOffset(i);
            const double left = x.at(i), cell = plot.height() / q, expected = double(tuples) / q;
            const bool built = i < tests.size() && tests[i].construction;
            for (int r = 0; r < q; ++r) if (line[r]) {
                const double share = double(line[r]) / tuples;
                if (built && share >= 0.3) { p.setBrush(Orange); p.drawRect(QRectF(left, plot.bottom() - (r + 1) * cell - (cell < 3 ? 1.5 : 0), std::max(w, 2.0), std::max(cell, 3.0))); }
                else { p.setBrush(QColor(105, 239, 197, std::clamp(int(70 + 110 * line[r] / std::max(expected, 1.0)), 70, 255))); p.drawRect(QRectF(left, plot.bottom() - (r + 1) * cell, std::max(w - (w > 3 ? 1 : 0), 1.0), std::max(cell, 1.0))); }
            }
            if (null && i < tests.size()) {
                const auto& t = tests[i];
                p.setBrush(t.construction ? QColor(255, 173, 74, 150) : !(t.z == t.z) ? QColor("#12292e") : std::abs(t.z) > 3 ? Red : std::abs(t.z) > 2 ? Orange : Quiet);
                p.drawRect(QRectF(left, plot.bottom() + 4, std::max(w - (w > 3 ? 1 : 0), 1.0), 8));
            }
        }
        p.restore(); p.setRenderHint(QPainter::Antialiasing, true);
        p.setFont(mono(12));
        const int stride = std::max(1, int((last - first) / 9.0 + 0.5));
        for (int i = first; i < last; i += stride) {
            p.setPen(Axis); p.drawText(QRectF(x.at(i + 0.5) - 30, plot.bottom() + (null ? 15 : 5), 60, 16), Qt::AlignHCenter | Qt::AlignTop, QString::number(primes[i]));
        }
        if (wall >= first && wall < last) {
            const double px = x.at(wall + 1);
            p.setPen(QPen(Orange, 1.5, Qt::DashLine)); p.drawLine(QPointF(px, plot.top()), QPointF(px, plot.bottom()));
            note(p, QPointF(px - 6, plot.top() + 14), QStringLiteral("primorial wall: built up to %1").arg(primes[wall]), Qt::AlignRight);
        }
    }
    QString csv() const override {
        const auto& primes = lensPrimes(); QString out = "prime,built_by_primorial,remainders_in_use,tuples_on_sieved_remainders,expected_per_remainder,chi_square,degrees,z\n";
        for (int i = 0; i < tests.size(); ++i) { const auto& t = tests[i]; const bool ok = t.z == t.z;
            out += QStringLiteral("%1,%2,%3,%4,%5,%6,%7,%8\n").arg(primes[i]).arg(t.construction ? 1 : 0).arg(t.occupied).arg(t.forbiddenHits).arg(ok ? QString::number(t.expected, 'f', 3) : QString{}, ok ? QString::number(t.chi, 'f', 3) : QString{}, ok ? QString::number(t.df) : QString{}, ok ? QString::number(t.z, 'f', 3) : QString{}); }
        return out;
    }
};

// ---- Residue ring ---------------------------------------------------------------------
class RingLens final : public Lens {
    QVector<quint32> counts; quint32 tuples{}; int index{-1}; PrimeTest test; std::array<bool, 2> patterns{}; int built{}; bool chosen{false};
    void describe() {
        const int q = lensPrimes()[index]; test = testPrime(counts, index, tuples, patterns, built);
        QStringList rows{row("Prime", QString::number(q)), row("Tuples", integer(tuples)), row("Remainders in use", QStringLiteral("%1 of %2").arg(test.occupied).arg(q))};
        z = std::numeric_limits<double>::quiet_NaN(); board.clear();
        if (test.construction) rows << row("Reading", "built by the primorial: one remainder");
        else {
            rows << row("Tuples on a sieved remainder", integer(test.forbiddenHits));
            if (test.z == test.z) {
                z = test.z;
                rows << row("Expected per free remainder", number(test.expected, 2) + " ± " + number(2 * std::sqrt(test.expected), 2))
                     << row("Chi-square", QStringLiteral("%1 on %2 degrees").arg(number(test.chi, 1), number(test.df, 0)))
                     << row("Distance from the null", signedZ(z) + " σ") << row("Probability", probability(twoSided(z)));
                board = QStringLiteral("modulo %1: chi-square %2 on %3").arg(q).arg(number(test.chi, 1), number(test.df, 0));
            } else rows << row("Null model", "needs more tuples per remainder");
        }
        facts = table(rows);
    }
public:
    RingLens() {
        key = "ring"; title = "Residue ring"; eyebrow = "ONE PRIME, ALL ITS REMAINDERS";
        lead = "One prime at a time, its remainders around a ring like the hours of a clock, each with a spoke as long as the number of tuples that leave it. The arrows step through the primes.";
        card = "One prime as a clock of remainders: the seven sieved hours, the even null, the spokes that stand out.";
        tags = {"computed", "null"}; hasNull = true; stepper = true; networkAware = true;
        keys = {"#69efc5|tuples per remainder", "#ffad4a|even null ± 2σ, and the seven sieved remainders"};
        reading = {{{"What you see", "Remainder 0 is at the top, then clockwise. A spoke reaching the orange circle holds exactly the even share of the tuples."},
                    {"The null model", "Seven remainders make one member of the constellation divisible by this prime (marked in orange, just before the top): the sieve leaves them empty. The other remainders share the tuples evenly; the band is two standard deviations of a count."},
                    {"Caveats", "Below the primorial wall the ring has a single spoke, by construction. One prime among many will stand out by chance alone: read the Residue map for all of them together."}}};
    }
    void compute(const Corpus& c, int device) override {
        counts = residuesOf(c, device, &tuples); patterns = patternsOf(c, device); built = builtOf(c, device);
        empty = tuples == 0; if (empty) { facts.clear(); board.clear(); z = std::numeric_limits<double>::quiet_NaN(); return; }
        if (!chosen) { // start just above the wall
            int wall = -1; for (int i = 0; i < lensPrimes().size(); ++i) if (testPrime(counts, i, tuples, patterns, built).construction) wall = i;
            index = std::min<int>(wall + 1, lensPrimes().size() - 1);
        }
        describe();
    }
    void step(int by) override { if (index < 0) return; chosen = true; index = std::clamp<int>(index + by, 0, lensPrimes().size() - 1); if (!empty) describe(); }
    QString stepLabel() const override { return index < 0 ? QString{} : QStringLiteral("modulo %1").arg(lensPrimes()[index]); }
    void paint(QPainter& p, const QRectF& area, bool null, double, double) override {
        const int q = lensPrimes()[index]; const quint32* line = counts.constData() + residueOffset(index);
        const QPointF centre = area.center(); const double outer = std::min(area.width(), area.height()) / 2 - 16, inner = outer * 0.42;
        quint32 most = 1; for (int r = 0; r < q; ++r) most = std::max(most, line[r]);
        const double full = test.construction ? double(most) : std::max<double>(most, test.expected + 2 * std::sqrt(std::max(test.expected, 0.0)));
        const auto radius = [&](double count) { return inner + (outer - inner) * count / full; };
        const auto at = [&](double r, double length) { const double angle = 2 * Pi * r / q - Pi / 2; return QPointF(centre.x() + length * std::cos(angle), centre.y() + length * std::sin(angle)); };
        p.setPen(QPen(Line, 1)); p.setBrush(Qt::NoBrush); p.drawEllipse(centre, inner, inner); p.drawEllipse(centre, outer, outer);
        if (null && !test.construction && test.expected > 0) {
            const double s = 2 * std::sqrt(test.expected), a = radius(std::max(0.0, test.expected - s)), b = radius(test.expected + s);
            QPainterPath band; band.addEllipse(centre, b, b); QPainterPath hole; hole.addEllipse(centre, a, a);
            p.fillPath(band.subtracted(hole), QColor(255, 173, 74, 34));
            p.setPen(QPen(Orange, 1.5, Qt::DashLine)); p.drawEllipse(centre, radius(test.expected), radius(test.expected));
        }
        p.setPen(QPen(Green, std::clamp(2 * Pi * inner / q * 0.7, 1.0, 6.0), Qt::SolidLine, Qt::FlatCap));
        for (int r = 0; r < q; ++r) if (line[r]) p.drawLine(at(r, inner), at(r, radius(line[r])));
        if (null) {
            p.setPen(QPen(Orange, 2, Qt::SolidLine, Qt::FlatCap));
            for (int pattern = 0; pattern < 2; ++pattern) if (patterns[pattern]) for (int i = 0; i < 7; ++i) { const int r = (q - patternOffsets(pattern)[i] % q) % q; p.drawLine(at(r, inner - 12), at(r, inner - 3)); }
        }
        p.setPen(Text); p.setFont(mono(20, true)); p.drawText(QRectF(centre.x() - inner, centre.y() - 26, 2 * inner, 26), Qt::AlignCenter, QStringLiteral("mod %1").arg(q));
        p.setPen(Muted); p.setFont(mono(12)); p.drawText(QRectF(centre.x() - inner, centre.y() + 2, 2 * inner, 18), Qt::AlignCenter, integer(tuples) + " tuples");
        p.setPen(Axis); p.setFont(mono(11));
        for (int quarter = 0; quarter < 4; ++quarter) { const int r = q * quarter / 4; const QPointF where = at(r, outer + 9); p.drawText(QRectF(where.x() - 24, where.y() - 8, 48, 16), Qt::AlignCenter, QString::number(r)); }
        if (test.construction) note(p, QPointF(area.left() + 12, area.top() + 14), "built by the primorial: every tuple leaves the same remainder");
    }
    QString csv() const override {
        if (index < 0) return {};
        const int q = lensPrimes()[index]; const quint32* line = counts.constData() + residueOffset(index);
        QVector<bool> forbidden(q, false);
        for (int pattern = 0; pattern < 2; ++pattern) if (patterns[pattern]) for (int i = 0; i < 7; ++i) forbidden[(q - patternOffsets(pattern)[i] % q) % q] = true;
        QString out = QStringLiteral("prime,remainder,tuples,sieved_remainder\n");
        for (int r = 0; r < q; ++r) out += QStringLiteral("%1,%2,%3,%4\n").arg(q).arg(r).arg(line[r]).arg(forbidden[r] ? 1 : 0);
        return out;
    }
};

// ---- Bit profile ----------------------------------------------------------------------
class BitsLens final : public Lens {
    enum Kind : quint8 { Job, Carry, Search };
    QVector<double> ones, seen, flips; QVector<quint8> kind; int length{}; double pairs{}, jobSigma{}, tuples{};
    double sigmaAt(int i) const { return kind[i] == Job ? jobSigma : 0.5 / std::sqrt(std::max(1.0, seen[i])); }
public:
    BitsLens() {
        key = "bits"; title = "Bit profile"; eyebrow = "THE CANDIDATES, BIT BY BIT";
        lead = "The first member of every tuple written in binary, from its leading bit on the left: for each position, the share of tuples where that bit is 1. The high bits come from the job and are the same for all its tuples; the low bits are the ones the search walks through.";
        card = "How often each bit of the candidates is 1: where the job's target ends and the search begins.";
        tags = {"computed", "null"}; hasNull = true; zoomable = true; networkAware = true;
        keys = {"#3f9f8a|bit set by the job", "#75979b|carry zone (not tested)", "#69efc5|bit walked by the search", "#ffad4a|coin-flip null ± 2σ"};
        reading = {{{"What you see", "A position is counted as set by the job when it never changes between two consecutive tuples of the same job, and as walked by the search when it changes about every other time. In between is the carry zone. Scroll to zoom, drag to move, double-click for all."},
                    {"The null model", "A fair coin for every bit. For a search bit the coin is thrown once per tuple, so the band is narrow. For a job bit it is thrown once per job, so the band is as wide as the number of jobs allows; with few jobs it is very wide."},
                    {"Caveats", "About one position in twenty-two leaves its band by chance. With few jobs the job band is a rough normal approximation. Candidates of different lengths are aligned on their leading bit; positions seen in fewer than half of the tuples are not drawn. The last bit is always 1: candidates are odd."}}};
    }
    void compute(const Corpus& c, int device) override {
        ones.fill(0, 4096); seen.fill(0, 4096); flips.fill(0, 4096); tuples = 0; pairs = 0;
        for (int d = 0; d < c.aggregates.size(); ++d) if (device < 0 || d == device) {
            const auto& a = c.aggregates[d]; tuples += a.tuples; pairs += a.pairs;
            for (int i = 0; i < 4096 && i < a.bitSeen.size(); ++i) { ones[i] += a.bitOnes[i]; seen[i] += a.bitSeen[i]; flips[i] += a.bitFlips[i]; }
        }
        length = 0; for (int i = 0; i < 4096; ++i) if (seen[i] >= std::max(1.0, tuples / 2)) length = i + 1;
        empty = tuples == 0 || length == 0; board.clear(); z = std::numeric_limits<double>::quiet_NaN(); facts.clear();
        if (empty) return;
        QHash<quint64, int> jobs;
        for (const auto& t : c.tuples) if (selected(t, device)) ++jobs[(quint64(quint32(t.device)) << 32) | quint32(t.work)];
        double squares = 0; for (int n : jobs) squares += double(n) * n;
        jobSigma = 0.5 * std::sqrt(squares) / tuples;
        kind.fill(Carry, length);
        int count[3] = {}, outside[3] = {};
        for (int i = 0; i < length; ++i) {
            const double rate = pairs > 0 ? flips[i] / pairs : 0.5;
            kind[i] = pairs > 0 && flips[i] == 0 ? Job : rate >= 0.4 ? Search : Carry;
            if (i == length - 1) kind[i] = Carry; // always 1
            ++count[kind[i]]; outside[kind[i]] += std::abs(ones[i] / seen[i] - 0.5) > 2 * sigmaAt(i);
        }
        QStringList rows{row("Tuples", integer(qint64(tuples))), row("Jobs", QStringLiteral("%1 (worth %2 equal ones)").arg(jobs.size()).arg(number(tuples * tuples / std::max(1.0, squares), 1))),
            row("Positions drawn", QString::number(length)), row("Set by the job", QString::number(count[Job])), row("Carry zone, not tested", QString::number(count[Carry])),
            row("Walked by the search", QString::number(count[Search]))};
        if (count[Job] > 0) rows << row("Job bits outside their band", QStringLiteral("%1 (chance: about %2)").arg(outside[Job]).arg(number(count[Job] * 0.0455, 1)));
        if (count[Search] >= 20) {
            const double expected = count[Search] * 0.0455; z = (outside[Search] - expected) / std::sqrt(count[Search] * 0.0455 * 0.9545);
            rows << row("Search bits outside their band", QStringLiteral("%1 (chance: about %2)").arg(outside[Search]).arg(number(expected, 1))) << row("Distance from the null", signedZ(z) + " σ");
            board = QStringLiteral("%1 of %2 search bits outside the coin-flip band").arg(outside[Search]).arg(count[Search]);
        }
        facts = table(rows);
    }
    void paint(QPainter& p, const QRectF& area, bool null, double v0, double v1) override {
        const QRectF plot = plotArea(area);
        const double lo = v0 * length, hi = std::max(v1 * length, lo + 4);
        Scale x{lo, hi, plot.left(), plot.right()}, y{0, 1, plot.bottom(), plot.top()};
        frame(p, plot, x, y, "bit position, counted from the leading bit", "share of tuples with a 1");
        const int first = std::clamp(int(lo), 0, length - 1), last = std::clamp(int(std::ceil(hi)), first + 1, length);
        p.save(); p.setClipRect(plot);
        if (null) {
            p.setRenderHint(QPainter::Antialiasing, false);
            for (int i = first; i < last; ) { // one rectangle per run of positions with the same band
                int end = i + 1; while (end < last && kind[end] == kind[i] && (kind[i] == Job || std::abs(seen[end] - seen[i]) < 0.5)) ++end;
                if (kind[i] != Carry) { const double s = std::min(0.5, 2 * sigmaAt(i)); p.fillRect(QRectF(QPointF(x.at(i), y.at(0.5 + s)), QPointF(x.at(end), std::max(y.at(0.5 - s), y.at(0.5 + s) + 1))), QColor(255, 173, 74, 40)); }
                i = end;
            }
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(QPen(Orange, 1.2, Qt::DashLine)); p.drawLine(QPointF(plot.left(), y.at(0.5)), QPointF(plot.right(), y.at(0.5)));
        }
        const double size = last - first > 600 ? 2.2 : 3.4; p.setPen(Qt::NoPen);
        for (int i = first; i < last; ++i) if (seen[i] > 0) {
            p.setBrush(kind[i] == Job ? Deep : kind[i] == Search ? Green : Quiet);
            p.drawEllipse(QPointF(x.at(i + 0.5), y.at(ones[i] / seen[i])), size / 2, size / 2);
        }
        int search = -1; for (int i = 0; i < length; ++i) if (kind[i] == Search) { search = i; break; }
        if (search > first && search < last) { p.setPen(QPen(Orange, 1.5, Qt::DashLine)); p.drawLine(QPointF(x.at(search), plot.top()), QPointF(x.at(search), plot.bottom())); note(p, QPointF(x.at(search) + 6, plot.top() + 14), QStringLiteral("the search walks from position %1").arg(search)); }
        p.restore();
    }
    QString csv() const override {
        QString out = "position_from_leading_bit,share_of_ones,tuples_seen,changes_between_consecutive_tuples_of_a_job,kind,null_two_sigma\n";
        for (int i = 0; i < length; ++i) if (seen[i] > 0) out += QStringLiteral("%1,%2,%3,%4,%5,%6\n").arg(i).arg(QString::number(ones[i] / seen[i], 'f', 5)).arg(qint64(seen[i])).arg(qint64(flips[i]))
            .arg(QString(kind[i] == Job ? "job" : kind[i] == Search ? "search" : "carry"), kind[i] == Carry ? QString{} : QString::number(2 * sigmaAt(i), 'f', 5));
        return out;
    }
};

// The plate: the drawing itself, with zoom on its horizontal axis where the view has one.
// ---- The network ----------------------------------------------------------------------
// Network mode only: every block of the chain since fork 2, from the block headers (riecoin_network_data.cpp).
class NetworkLens final : public Lens {
    std::shared_ptr<const NetworkCorpus> net;
    int page{0};
    QVector<double> gaps; double mean{}, cv{}; qint64 backwards{};
    QVector<qint64> walked; qint64 walkedTop{1};
    std::array<qint64, 2> patterns{};
    static constexpr int Pages = 4;
    const NetBlock* at(double share) const { return net->blocks.constData() + std::clamp<qsizetype>(qsizetype(share * (net->blocks.size() - 1)), 0, net->blocks.size() - 1); }
public:
    NetworkLens() {
        key = "network"; title = "The network"; eyebrow = "THE RIECOIN CHAIN, BLOCK BY BLOCK";
        lead = "Every Riecoin block since the chain moved to prime septuplets (block 1,482,768) is a certified 7/7: its header gives the first member exactly. "
               "The lens downloads the headers from the Riecoin network and recomputes it. Four plates, with the arrows: the size of the numbers, the time between blocks, how far the winners walked, the primorials they used.";
        card = "Every block of the chain is a certified 7/7: number size, block times, search depth, primorials.";
        tags = {"network", "null", "new"}; hasNull = true; zoomable = true; stepper = true; networkAware = true;
        keys = {"#69efc5|blocks of the chain", "#ffad4a|null model or reference"};
        reading = {{{"What you see", "1 · bit length of each block's first member along the chain. 2 · seconds between consecutive blocks, against the exponential law of a steady random process. "
                                     "3 · bit length of the primorial factor: the winner's number is target + primorial × factor + offset, so this is how many primorial steps its search walked. 4 · the primorial number each winner used, a fingerprint of the mining software."},
                    {"The null model", "Plate 2: if blocks are independent finds at a steady rate, their spacing is exponential with the measured mean (the chain aims at 150 s); its coefficient of variation is 1. "
                                       "Plate 1 draws the number size the difficulty asks for. The residue map, ring and bit profile add the chain to your tuples in this mode."},
                    {"Caveats", "Plate 3: a miner that starts its walk at a random factor shows up near 128 bits whatever it walked; the hump near 28 bits is the miners that start from zero. Block times are the miners' own timestamps, clamped to zero when they go backwards. "
                                "Headers come from public Riecoin nodes; each one must chain to the previous, and all seven members of every 1000th block and of the newest ones pass a Fermat test computed here."}}};
    }
    void step(int delta) override { page = (page + delta + Pages) % Pages; }
    QString stepLabel() const override {
        static const char* names[Pages] = {"size of the numbers", "time between blocks", "how far the winners walked", "primorials of the winners"};
        return QStringLiteral("%1/%2 · %3").arg(page + 1).arg(Pages).arg(QLatin1String(names[page]));
    }
    void compute(const Corpus& c, int) override {
        net = c.network; z = std::numeric_limits<double>::quiet_NaN(); board.clear(); facts.clear();
        empty = !net || net->blocks.isEmpty() || !net->error.isEmpty();
        emptyText = !net ? QStringLiteral("Choose \"My data + network\" above: the lens then downloads the block headers of the Riecoin chain from the Riecoin network (about 300 MB once, then a few kilobytes per block) and recomputes every constellation.")
                  : !net->error.isEmpty() ? net->error : net->state;
        if (!net) return;
        QStringList rows{row("Chain height", integer(net->headers)), row("Septuplet blocks", integer(net->blocks.size())), row("Sextuplet blocks before", integer(net->sextuplets))};
        if (net->rejected) rows << row("Headers not read", integer(net->rejected));
        rows << row("Fermat checks", QStringLiteral("%1 of %2 pass").arg(integer(net->checked - net->failed), integer(net->checked)));
        if (empty) { facts = table(rows); return; }
        gaps.clear(); gaps.reserve(net->blocks.size()); backwards = 0; patterns = {};
        walked.fill(0, 130); walkedTop = 1;
        for (qsizetype i = 0; i < net->blocks.size(); ++i) {
            const auto& b = net->blocks[i]; ++patterns[b.pattern & 1]; walkedTop = std::max(walkedTop, ++walked[std::min<int>(b.factorBits, 129)]);
            if (i && b.height == net->blocks[i - 1].height + 1) { qint64 dt = b.time - net->blocks[i - 1].time; if (dt < 0) { ++backwards; dt = 0; } gaps.append(double(dt)); }
        }
        std::sort(gaps.begin(), gaps.end());
        double sum = 0, squares = 0; for (double v : gaps) { sum += v; squares += v * v; }
        const double n = std::max<qsizetype>(1, gaps.size()); mean = sum / n;
        cv = mean > 0 ? std::sqrt(std::max(0.0, squares / n - mean * mean)) / mean : 0;
        if (gaps.size() > 1) { z = (cv - 1) * std::sqrt(n); board = QStringLiteral("block times: spread %1 times the exponential one").arg(number(cv, 3)); }
        qint64 seen = 0, median = 0; for (int b = 0; b < walked.size(); ++b) { seen += walked[b]; if (seen * 2 >= net->blocks.size()) { median = b; break; } }
        QHash<int, qint64> used; for (const auto& b : net->blocks) ++used[b.primorial];
        QVector<QPair<qint64, int>> ranked; for (auto it = used.cbegin(); it != used.cend(); ++it) ranked.append({it.value(), it.key()});
        std::sort(ranked.begin(), ranked.end(), std::greater<>());
        QStringList top; for (int i = 0; i < std::min<int>(3, ranked.size()); ++i) top << QStringLiteral("%1 (%2 %)").arg(ranked[i].second).arg(number(100.0 * ranked[i].first / net->blocks.size(), 1));
        const auto& last = net->blocks.last();
        rows << row("Pattern 0 · 2 · 6 · 8 …", number(100.0 * patterns[0] / net->blocks.size(), 1) + " %") << row("Newest block", QStringLiteral("%1 bits, window 2^%2").arg(last.bits).arg(last.window))
             << row("Mean time between blocks", number(mean, 1) + " s (aim: 150 s)") << row("Coefficient of variation", number(cv, 3) + " (null: 1)")
             << row("Timestamps going back", integer(backwards)) << row("Median factor", QStringLiteral("%1 bits").arg(median)) << row("Primorials most used", top.join(QStringLiteral(", ")))
             << row("Distance from the null", signedZ(z) + " σ");
        facts = table(rows);
    }
    void paint(QPainter& p, const QRectF& area, bool null, double v0, double v1) override {
        const QRectF plot = plotArea(area);
        if (page == 0 || page == 3) {
            const NetBlock* first = at(v0); const NetBlock* last = at(v1);
            const qsizetype i0 = first - net->blocks.constData(), i1 = std::max<qsizetype>(i0 + 1, qsizetype(last - net->blocks.constData()));
            double lo = 1e9, hi = 0;
            for (qsizetype i = i0; i <= i1; ++i) { const double v = page == 0 ? net->blocks[i].bits : net->blocks[i].primorial; lo = std::min(lo, v); hi = std::max(hi, v); }
            if (hi <= lo) hi = lo + 1;
            const double pad = (hi - lo) * 0.06;
            Scale x{double(first->height), double(std::max(first->height + 1, net->blocks[i1].height)), plot.left(), plot.right()}, y{lo - pad, hi + pad, plot.bottom(), plot.top()};
            frame(p, plot, x, y, "block height", page == 0 ? "bits of the first member" : "primorial number of the winner");
            const int columns = std::max(1, int(plot.width()));
            p.save(); p.setClipRect(plot); p.setRenderHint(QPainter::Antialiasing, false);
            for (int col = 0; col < columns; ++col) {
                const qsizetype a = i0 + (i1 - i0) * col / columns, b = std::max(a + 1, i0 + (i1 - i0) * (col + 1) / columns);
                if (page == 0) {
                    double mn = 1e9, mx = 0, window = 0; for (qsizetype i = a; i < b && i <= i1; ++i) { mn = std::min<double>(mn, net->blocks[i].bits); mx = std::max<double>(mx, net->blocks[i].bits); window = net->blocks[i].window + 265; }
                    p.setPen(QPen(Green, 1)); p.drawLine(QPointF(plot.left() + col + 0.5, y.at(mn) + 1), QPointF(plot.left() + col + 0.5, y.at(mx) - 1));
                    if (null) { p.setPen(QPen(Orange, 1)); p.drawPoint(QPointF(plot.left() + col + 0.5, y.at(window))); }
                } else {
                    QSet<int> seen; for (qsizetype i = a; i < b && i <= i1; ++i) seen.insert(net->blocks[i].primorial);
                    p.setPen(QPen(QColor(105, 239, 197, 200), 2)); for (int v : seen) p.drawPoint(QPointF(plot.left() + col + 0.5, y.at(v)));
                }
            }
            p.restore();
            if (page == 0 && null) note(p, QPointF(plot.right() - 6, plot.top() + 14), QStringLiteral("orange: size the difficulty asks for (window + 265 bits)"), Qt::AlignRight);
        } else if (page == 1) {
            const double span = gaps.isEmpty() ? 1 : std::max(1.0, gaps[std::min<int>(gaps.size() - 1, int(gaps.size() * 0.995))]);
            const double lo = v0 * span, hi = std::max(v1 * span, lo + 1); const int bins = 60;
            QVector<double> counts(bins, 0); double top = 10;
            auto upto = [&](double value) { return int(std::lower_bound(gaps.begin(), gaps.end(), value) - gaps.begin()); };
            for (int b = 0; b < bins; ++b) { counts[b] = upto(lo + (hi - lo) * (b + 1) / bins) - upto(lo + (hi - lo) * b / bins); top = std::max(top, counts[b]); }
            Scale x{lo, hi, plot.left(), plot.right()}, y{0.5, top * 3, plot.bottom(), plot.top(), true};
            frame(p, plot, x, y, "seconds between two consecutive blocks", "blocks per bin (log scale)");
            const double w = plot.width() / bins;
            for (int b = 0; b < bins; ++b) if (counts[b] > 0) p.fillRect(QRectF(plot.left() + b * w + 0.5, y.at(counts[b]), w - 1, plot.bottom() - y.at(counts[b])), QColor(105, 239, 197, 190));
            if (null && mean > 0) {
                QPainterPath path; bool started = false;
                for (int b = 0; b < bins; ++b) {
                    const double a = lo + (hi - lo) * b / bins, c = lo + (hi - lo) * (b + 1) / bins, e = gaps.size() * (std::exp(-a / mean) - std::exp(-c / mean));
                    if (e < 0.5) continue;
                    const QPointF point(plot.left() + (b + 0.5) * w, y.at(e));
                    if (started) path.lineTo(point); else { path.moveTo(point); started = true; }
                }
                p.setPen(QPen(Orange, 2)); p.setBrush(Qt::NoBrush); p.drawPath(path);
            }
        } else {
            int top = 0; for (int b = 0; b < walked.size(); ++b) if (walked[b]) top = b;
            const double lo = v0 * (top + 1), hi = std::max(v1 * (top + 1), lo + 2);
            Scale x{lo, hi, plot.left(), plot.right()}, y{0.5, walkedTop * 3.0, plot.bottom(), plot.top(), true};
            frame(p, plot, x, y, "bits of the primorial factor (log2 of the steps walked)", "blocks (log scale)");
            const double w = plot.width() / (hi - lo);
            p.save(); p.setClipRect(plot);
            for (int b = 0; b < walked.size(); ++b) if (walked[b] > 0 && b + 1 > lo && b < hi)
                p.fillRect(QRectF(x.at(b) + 0.5, y.at(double(walked[b])), std::max(1.0, w - 1), plot.bottom() - y.at(double(walked[b]))), QColor(105, 239, 197, 190));
            p.restore();
        }
    }
    QString csv() const override {
        QString out = "height,time,difficulty_nbits,bits,primorial,window_bits,factor_bits,pattern\n";
        if (!net) return out;
        for (const auto& b : net->blocks) out += QStringLiteral("%1,%2,%3,%4,%5,%6,%7,%8\n").arg(b.height).arg(b.time).arg(b.difficulty).arg(b.bits).arg(b.primorial).arg(b.window).arg(b.factorBits).arg(b.pattern);
        return out;
    }
};

class Canvas final : public QWidget {
public:
    Lens* lens{}; bool null{true}; double v0{0}, v1{1};
    explicit Canvas(QWidget* parent = nullptr) : QWidget(parent) { setMinimumHeight(330); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding); }
    void reset() { v0 = 0; v1 = 1; update(); }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this); p.setRenderHint(QPainter::Antialiasing, true);
        p.fillRect(rect(), Plate);
        if (!lens) return;
        if (lens->empty) { p.setPen(Muted); QFont font(QStringLiteral("Segoe UI")); font.setPixelSize(14); p.setFont(font); p.drawText(rect().adjusted(30, 0, -30, 0), Qt::AlignCenter | Qt::TextWordWrap, lens->emptyText); return; }
        lens->paint(p, QRectF(rect()), null, v0, v1);
    }
    void wheelEvent(QWheelEvent* event) override {
        if (!lens || !lens->zoomable || lens->empty) { event->ignore(); return; }
        const QRectF plot = plotArea(QRectF(rect()));
        const double at = std::clamp((event->position().x() - plot.left()) / plot.width(), 0.0, 1.0), pivot = v0 + (v1 - v0) * at;
        const double width = std::clamp((v1 - v0) * (event->angleDelta().y() > 0 ? 0.8 : 1.25), 0.002, 1.0);
        v0 = std::clamp(pivot - width * at, 0.0, 1.0 - width); v1 = v0 + width; update(); event->accept();
    }
    void mousePressEvent(QMouseEvent* event) override { m_drag = event->position().x(); m_from = v0; }
    void mouseMoveEvent(QMouseEvent* event) override {
        if (!lens || !lens->zoomable || !(event->buttons() & Qt::LeftButton)) return;
        const double width = v1 - v0, moved = (m_drag - event->position().x()) / plotArea(QRectF(rect())).width() * width;
        v0 = std::clamp(m_from + moved, 0.0, 1.0 - width); v1 = v0 + width; update();
    }
    void mouseDoubleClickEvent(QMouseEvent*) override { if (lens && lens->zoomable) reset(); }
private:
    double m_drag{}, m_from{};
};

// Left-to-right rows that wrap, after Qt's Flow Layout example: the view buttons keep their full text whatever the
// window width and the platform's font (Linux falls back to a wider face than Segoe UI).
class FlowLayout final : public QLayout {
    QList<QLayoutItem*> m_items; int m_space;
    int arrange(const QRect& rect, bool apply) const {
        const QMargins m = contentsMargins(); const QRect area = rect.marginsRemoved(m);
        int x = area.x(), y = area.y(), line = 0;
        for (auto* item : m_items) {
            const QSize size = item->sizeHint();
            if (x > area.x() && x + size.width() > area.right() + 1) { x = area.x(); y += line + m_space; line = 0; }
            if (apply) item->setGeometry(QRect(QPoint(x, y), size));
            x += size.width() + m_space; line = std::max(line, size.height());
        }
        return y + line - rect.y() + m.bottom();
    }
public:
    explicit FlowLayout(QWidget* parent, int space) : QLayout(parent), m_space(space) {}
    ~FlowLayout() override { while (auto* item = takeAt(0)) delete item; }
    void addItem(QLayoutItem* item) override { m_items.append(item); }
    int count() const override { return int(m_items.size()); }
    QLayoutItem* itemAt(int i) const override { return m_items.value(i); }
    QLayoutItem* takeAt(int i) override { return i >= 0 && i < m_items.size() ? m_items.takeAt(i) : nullptr; }
    Qt::Orientations expandingDirections() const override { return {}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override { return arrange(QRect(0, 0, width, 0), false); }
    void setGeometry(const QRect& rect) override { QLayout::setGeometry(rect); arrange(rect, true); }
    QSize sizeHint() const override { return minimumSize(); }
    QSize minimumSize() const override {
        QSize size; for (auto* item : m_items) size = size.expandedTo(item->minimumSize());
        const QMargins m = contentsMargins(); return size + QSize(m.left() + m.right(), m.top() + m.bottom());
    }
};

QString lensStyle() {
    return QStringLiteral(
        "QWidget{background:transparent;color:#e9f4ef;font-family:'Segoe UI';font-size:13px;}"
        "QLabel#lens-h1{font:700 26px 'Segoe UI';color:#e9f4ef;} QLabel#lens-sub{color:#9fb4b7;font-size:13px;}"
        "QLabel#lens-status{border:1px solid #264247;border-radius:5px;color:#b3cbc7;font:600 11px 'Consolas';padding:6px 9px;}"
        "QFrame#lens-viewbar{border:1px solid #264247;border-radius:7px;background:#0b252a;}"
        "QPushButton[lensTab=true]{min-height:0;min-width:0;padding:7px 8px;border:1px solid #305054;border-radius:5px;color:#c4d8d3;background:#0b2025;font:600 12px 'Segoe UI';}"
        "QPushButton[lensTab=true]:hover{border-color:#77aa9f;} QPushButton[lensTab=true]:checked{background:#164039;border-color:#5d9984;color:#b8fbe5;}"
        "QPushButton[lensTool=true]{min-height:0;min-width:0;border:1px solid #34535a;border-radius:5px;background:#0c2429;color:#e9f4ef;padding:6px 10px;font:13px 'Segoe UI';}"
        "QPushButton[lensTool=true]:hover{border-color:#77aa9f;} QPushButton[lensTool=true]:checked{background:#17423e;color:#b6f9e4;border-color:#4b917e;}"
        "QPushButton[lensTool=true]:disabled{color:#5f7f82;border-color:#22393e;}"
        "QComboBox{min-height:0;border:1px solid #34535a;border-radius:5px;background:#0c2429;color:#e9f4ef;padding:6px 30px 6px 10px;font:13px 'Segoe UI';}"
        "QComboBox::drop-down{subcontrol-origin:padding;subcontrol-position:center right;width:26px;border:0;background:transparent;}"
        "QComboBox::down-arrow{image:url(:/frontier/chevron-down.svg);width:11px;height:7px;}"
        "QComboBox QAbstractItemView{background:#0a2025;color:#e9f4ef;border:1px solid #34535a;selection-background-color:#17423e;outline:0;}"
        "QFrame#lens-pane{border:1px solid #264247;border-radius:9px;background:#0a2025;}"
        "QLabel#lens-eyebrow{color:#69efc5;font:600 12px 'Consolas';letter-spacing:1px;}"
        "QLabel#lens-h2{font:700 24px 'Segoe UI';color:#e9f4ef;} QLabel#lens-lead{color:#bad0cf;font-size:14px;}"
        "QFrame#lens-plate{background:#06161b;border:1px solid #264247;border-radius:8px;}"
        "QFrame#lens-aside{background:#0e282d;border:1px solid #28484b;border-radius:7px;} QLabel#lens-aside-title{color:#9fb4b7;font:600 11px 'Consolas';letter-spacing:1px;}"
        "QLabel#lens-keys{color:#b6cfcb;font-size:12px;}"
        "QLabel#lens-reading-title{color:#69efc5;font:600 11px 'Consolas';letter-spacing:1px;}"
        "QFrame[lensBox=true]{border:1px solid #264247;border-radius:6px;background:#0a1d21;}"
        "QFrame[lensBox=true] QLabel{color:#bad0cf;font-size:13px;}"
        "QPushButton[lensCard=true]{min-height:96px;text-align:left;border:1px solid #264247;border-radius:8px;background:#0a1d21;color:#bad0cf;padding:10px 12px;font:13px 'Segoe UI';}"
        "QPushButton[lensCard=true]:hover{border-color:#4b917e;background:#0d2a2e;}"
        "QLabel#lens-h3{font:600 16px 'Segoe UI';color:#e9f8f3;}"
        "QScrollArea{border:0;background:transparent;} QScrollBar:vertical{background:#071418;width:10px;margin:0;}"
        "QScrollBar::handle:vertical{background:#264247;border-radius:5px;min-height:24px;} QScrollBar::add-line,QScrollBar::sub-line{height:0;}");
}
QPushButton* tool(const QString& text, bool checkable = false) {
    auto* button = new QPushButton(text); button->setProperty("lensTool", true); button->setCheckable(checkable); button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    button->setCursor(Qt::PointingHandCursor); button->setFocusPolicy(Qt::TabFocus); return button;
}
QString tagHtml(const QString& tag) {
    const char* colour = tag == "live" ? "#69efc5" : tag == "null" ? "#9cd0f5" : tag == "computed" ? "#f4c685" : tag == "network" ? "#c3a8ff" : "#ffad4a";
    return QStringLiteral("<span style='font-family:Consolas;font-size:10px;color:%1'>%2</span>").arg(colour, tag.toUpper());
}
} // namespace

struct RiecoinLensView::Impl {
    std::unique_ptr<Reader> reader;
    std::unique_ptr<NetworkReader> network;
    std::vector<std::unique_ptr<Lens>> lenses;
    std::shared_ptr<const Corpus> corpus;
    quint64 shownRevision{~0ull}, shownNetRevision{~0ull}; int shownDevice{-2};
    QPushButton *mine{}, *withNetwork{}; QLabel* asideTitle{};
    QButtonGroup* tabs{}; QStackedWidget* stack{}; QComboBox* devices{}; QLabel* status{};
    // The pane of one view.
    QLabel *eyebrow{}, *title{}, *lead{}, *keys{}, *facts{}, *stepLabel{};
    QPushButton *nullButton{}, *fullRange{}, *exportCsv{}, *previous{}, *next{};
    Canvas* canvas{}; std::array<QLabel*, 3> readingTitle{}, readingText{};
    // The start page.
    QLabel *best{}, *yours{}, *board{};
    std::vector<QPushButton*> cards;
    int current{0}; // 0 start, 1..n lenses, n+1 journal
    Lens* lens() const { return current >= 1 && current <= int(lenses.size()) ? lenses[current - 1].get() : nullptr; }
};

RiecoinLensView::RiecoinLensView(const QString& indexPath, const QString& networkDir, QWidget* journal, QWidget* parent) : QWidget(parent), d(std::make_unique<Impl>()) {
    // The lens style is given to the lens's own parts only: the science tab kept below as the last view is not restyled.
    setObjectName("riecoin-lens"); setAttribute(Qt::WA_StyledBackground, true); setStyleSheet("QWidget#riecoin-lens{background:#071418;}");
    d->reader = std::make_unique<Reader>(indexPath);
    d->network = std::make_unique<NetworkReader>(networkDir);
    d->lenses.emplace_back(new ClassesLens); d->lenses.emplace_back(new HolesLens); d->lenses.emplace_back(new WaitingLens);
    d->lenses.emplace_back(new OrdersLens); d->lenses.emplace_back(new ResidueMapLens); d->lenses.emplace_back(new RingLens); d->lenses.emplace_back(new BitsLens);
    d->lenses.emplace_back(new NetworkLens);

    auto* layout = new QVBoxLayout(this); layout->setContentsMargins(18, 12, 18, 12); layout->setSpacing(9);
    auto* top = new QWidget; top->setStyleSheet(lensStyle()); layout->addWidget(top);
    auto* topLayout = new QVBoxLayout(top); topLayout->setContentsMargins(0, 0, 0, 0); topLayout->setSpacing(9);
    auto* mast = new QHBoxLayout; mast->setSpacing(14);
    auto* h1 = new QLabel("Tuple Lens"); h1->setObjectName("lens-h1"); mast->addWidget(h1, 0, Qt::AlignBottom);
    auto* sub = new QLabel("Particular views on your tuples and, in network mode, on every block of the Riecoin chain. Every computation and null model is labelled."); sub->setObjectName("lens-sub"); sub->setWordWrap(true);
    mast->addWidget(sub, 1, Qt::AlignBottom);
    // Two sources: the journals of this computer, or the same plus every block of the Riecoin chain.
    d->mine = tool("My data", true); d->withNetwork = tool("My data + network", true);
    d->mine->setObjectName("riecoin-lens-mine"); d->withNetwork->setObjectName("riecoin-lens-network");
    d->mine->setToolTip("Only the tuples journaled by the devices of this computer.");
    d->withNetwork->setToolTip("Adds every block of the Riecoin chain, downloaded from the Riecoin network (about 300 MB once).");
    auto* sources = new QButtonGroup(this); sources->setExclusive(true); sources->addButton(d->mine); sources->addButton(d->withNetwork);
    (d->network->enabled() ? d->withNetwork : d->mine)->setChecked(true);
    mast->addWidget(d->mine, 0, Qt::AlignBottom); mast->addWidget(d->withNetwork, 0, Qt::AlignBottom);
    d->status = new QLabel("Reading the index…"); d->status->setObjectName("lens-status"); mast->addWidget(d->status, 0, Qt::AlignBottom);
    topLayout->addLayout(mast);

    auto* viewbar = new QFrame; viewbar->setObjectName("lens-viewbar");
    auto* bar = new QHBoxLayout(viewbar); bar->setContentsMargins(8, 7, 8, 7); bar->setSpacing(5);
    auto* tabRows = new QWidget; auto* flow = new FlowLayout(tabRows, 5); flow->setContentsMargins(0, 0, 0, 0);
    QSizePolicy rowsPolicy(QSizePolicy::Preferred, QSizePolicy::Preferred); rowsPolicy.setHeightForWidth(true); tabRows->setSizePolicy(rowsPolicy);
    bar->addWidget(tabRows, 1);
    d->tabs = new QButtonGroup(this); d->tabs->setExclusive(true);
    QStringList names{"Start here"}; for (const auto& lens : d->lenses) names << lens->title; names << "Journal and constellations";
    for (int i = 0; i < names.size(); ++i) {
        auto* tab = new QPushButton(names[i]); tab->setProperty("lensTab", true); tab->setCheckable(true); tab->setCursor(Qt::PointingHandCursor);
        tab->setObjectName(QStringLiteral("riecoin-lens-tab-%1").arg(i)); d->tabs->addButton(tab, i); flow->addWidget(tab);
    }
    d->devices = new QComboBox; d->devices->setObjectName("riecoin-lens-device"); d->devices->addItem("All devices", -1); d->devices->setMinimumWidth(170); bar->addWidget(d->devices, 0, Qt::AlignTop);
    topLayout->addWidget(viewbar);

    d->stack = new QStackedWidget; layout->addWidget(d->stack, 1);

    // Start here: the three boxes of PGN's start page, then every tool as a card.
    auto* startScroll = new QScrollArea; startScroll->setStyleSheet(lensStyle()); startScroll->setWidgetResizable(true); startScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* startPane = new QFrame; startPane->setObjectName("lens-pane"); startScroll->setWidget(startPane);
    auto* start = new QVBoxLayout(startPane); start->setContentsMargins(20, 16, 20, 16); start->setSpacing(10);
    auto* startEyebrow = new QLabel("TUPLE LENS · START"); startEyebrow->setObjectName("lens-eyebrow"); start->addWidget(startEyebrow);
    auto* startTitle = new QLabel("Start here"); startTitle->setObjectName("lens-h2"); start->addWidget(startTitle);
    auto* steps = new QHBoxLayout; steps->setSpacing(12);
    const auto box = [&](const QString& heading, QLabel*& body) {
        auto* frame = new QFrame; frame->setProperty("lensBox", true); auto* inner = new QVBoxLayout(frame); inner->setContentsMargins(12, 10, 12, 10); inner->setSpacing(6);
        auto* h3 = new QLabel(heading); h3->setObjectName("lens-h3"); inner->addWidget(h3);
        body = new QLabel; body->setWordWrap(true); body->setTextFormat(Qt::RichText); body->setAlignment(Qt::AlignTop | Qt::AlignLeft); inner->addWidget(body, 1);
        steps->addWidget(frame, heading.startsWith(QLatin1String("Distance")) ? 2 : 1);
    };
    box("The best tuple so far", d->best); box("Your tuples", d->yours); box("Distance from chance", d->board);
    start->addLayout(steps);
    auto* toolsTitle = new QLabel("All tools"); toolsTitle->setObjectName("lens-h3"); start->addWidget(toolsTitle);
    auto* grid = new QGridLayout; grid->setSpacing(10);
    for (int i = 0; i <= int(d->lenses.size()); ++i) {
        auto* cardButton = new QPushButton; cardButton->setProperty("lensCard", true); cardButton->setCursor(Qt::PointingHandCursor); cardButton->setMinimumHeight(104);
        auto* inner = new QVBoxLayout(cardButton); inner->setContentsMargins(12, 9, 12, 9); inner->setSpacing(4);
        const bool isJournal = i == int(d->lenses.size());
        auto* name = new QLabel(isJournal ? QStringLiteral("Journal and constellations") : d->lenses[i]->title); name->setObjectName("lens-h3"); name->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto* text = new QLabel(isJournal ? QStringLiteral("The science tab as it was: every recorded tuple with its provenance, and the constellation density graph.") : d->lenses[i]->card);
        text->setWordWrap(true); text->setAttribute(Qt::WA_TransparentForMouseEvents); text->setStyleSheet("color:#bad0cf;font-size:13px;");
        QStringList tags; for (const auto& tag : isJournal ? QStringList{"live"} : d->lenses[i]->tags) tags << tagHtml(tag);
        auto* tagLine = new QLabel(tags.join(QStringLiteral(" &nbsp; "))); tagLine->setTextFormat(Qt::RichText); tagLine->setAttribute(Qt::WA_TransparentForMouseEvents);
        inner->addWidget(name); inner->addWidget(text, 1); inner->addWidget(tagLine);
        grid->addWidget(cardButton, i / 4, i % 4); d->cards.push_back(cardButton);
        connect(cardButton, &QPushButton::clicked, this, [this, i] { d->tabs->button(i + 1)->click(); });
    }
    start->addLayout(grid); start->addStretch();
    d->stack->addWidget(startScroll);

    // One pane for every view: eyebrow, title, lead; the plate with its tools; the facts; the reading.
    auto* paneScroll = new QScrollArea; paneScroll->setStyleSheet(lensStyle()); paneScroll->setWidgetResizable(true); paneScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* pane = new QFrame; pane->setObjectName("lens-pane"); paneScroll->setWidget(pane);
    auto* body = new QVBoxLayout(pane); body->setContentsMargins(20, 14, 20, 16); body->setSpacing(7);
    d->eyebrow = new QLabel; d->eyebrow->setObjectName("lens-eyebrow"); body->addWidget(d->eyebrow);
    d->title = new QLabel; d->title->setObjectName("lens-h2"); body->addWidget(d->title);
    d->lead = new QLabel; d->lead->setObjectName("lens-lead"); d->lead->setWordWrap(true); body->addWidget(d->lead);
    auto* split = new QHBoxLayout; split->setSpacing(12);
    auto* plate = new QFrame; plate->setObjectName("lens-plate"); auto* plateLayout = new QVBoxLayout(plate); plateLayout->setContentsMargins(12, 10, 12, 12); plateLayout->setSpacing(8);
    auto* head = new QHBoxLayout; head->setSpacing(8);
    d->keys = new QLabel; d->keys->setObjectName("lens-keys"); d->keys->setTextFormat(Qt::RichText); d->keys->setWordWrap(true); d->keys->setMinimumWidth(120); head->addWidget(d->keys, 1);
    d->previous = tool("←"); d->next = tool("→"); d->stepLabel = new QLabel; d->stepLabel->setStyleSheet("font:600 12px 'Consolas';color:#e9f4ef;");
    d->previous->setAccessibleName("Previous prime"); d->next->setAccessibleName("Next prime");
    d->nullButton = tool("Null model", true); d->nullButton->setObjectName("riecoin-lens-null"); d->nullButton->setChecked(true);
    d->fullRange = tool("Full range"); d->exportCsv = tool("Export CSV"); d->exportCsv->setObjectName("riecoin-lens-export");
    for (QWidget* w : {static_cast<QWidget*>(d->previous), static_cast<QWidget*>(d->stepLabel), static_cast<QWidget*>(d->next), static_cast<QWidget*>(d->nullButton), static_cast<QWidget*>(d->fullRange), static_cast<QWidget*>(d->exportCsv)}) head->addWidget(w);
    plateLayout->addLayout(head);
    d->canvas = new Canvas; plateLayout->addWidget(d->canvas, 1);
    split->addWidget(plate, 1);
    auto* aside = new QFrame; aside->setObjectName("lens-aside"); aside->setFixedWidth(300);
    auto* asideLayout = new QVBoxLayout(aside); asideLayout->setContentsMargins(13, 12, 13, 12); asideLayout->setSpacing(8);
    d->asideTitle = new QLabel("MEASURED ON YOUR TUPLES"); d->asideTitle->setObjectName("lens-aside-title"); asideLayout->addWidget(d->asideTitle);
    d->facts = new QLabel; d->facts->setTextFormat(Qt::RichText); d->facts->setWordWrap(true); d->facts->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    d->facts->setTextInteractionFlags(Qt::TextSelectableByMouse); asideLayout->addWidget(d->facts, 1);
    split->addWidget(aside);
    body->addLayout(split, 1);
    auto* readingTitle = new QLabel("READING AND CAVEATS"); readingTitle->setObjectName("lens-reading-title"); body->addWidget(readingTitle);
    auto* readingRow = new QHBoxLayout; readingRow->setSpacing(8);
    for (int i = 0; i < 3; ++i) {
        auto* frame = new QFrame; frame->setProperty("lensBox", true); auto* inner = new QVBoxLayout(frame); inner->setContentsMargins(10, 7, 10, 8); inner->setSpacing(3);
        d->readingTitle[i] = new QLabel; d->readingTitle[i]->setStyleSheet("color:#e9f8f3;font:600 13px 'Segoe UI';");
        d->readingText[i] = new QLabel; d->readingText[i]->setWordWrap(true); d->readingText[i]->setAlignment(Qt::AlignTop | Qt::AlignLeft);
        inner->addWidget(d->readingTitle[i]); inner->addWidget(d->readingText[i], 1); readingRow->addWidget(frame, 1);
    }
    body->addLayout(readingRow);
    d->stack->addWidget(paneScroll);

    // The science tab as it was, whole.
    if (journal) { journal->setParent(d->stack); d->stack->addWidget(journal); }

    const auto refresh = [this](bool force) {
        const auto own = d->reader->snapshot();
        const auto net = d->network->snapshot();
        const bool combined = d->network->enabled();
        if (!force && own->revision == d->shownRevision && net->revision == d->shownNetRevision && d->devices->currentData().toInt() == d->shownDevice) return;
        // Network mode: the chain joins as one more device, through its aggregate (residues, bits); it has no tuples of its own.
        std::shared_ptr<const Corpus> corpus = own;
        if (combined) {
            auto merged = std::make_shared<Corpus>(*own); merged->network = net;
            if (!net->blocks.isEmpty() && net->error.isEmpty()) {
                merged->aggregates.resize(merged->devices.size()); merged->devices << QStringLiteral("Riecoin network");
                merged->aggregates << net->aggregate; merged->networkDevice = merged->devices.size() - 1;
            }
            corpus = merged;
        }
        QStringList listed; for (int i = 1; i < d->devices->count(); ++i) listed << d->devices->itemText(i);
        if (listed != corpus->devices) {
            const QSignalBlocker block(d->devices); const QString keep = d->devices->currentText();
            d->devices->clear(); d->devices->addItem("All devices", -1);
            for (int i = 0; i < corpus->devices.size(); ++i) d->devices->addItem(corpus->devices[i], i);
            d->devices->setCurrentIndex(std::max(0, d->devices->findText(keep)));
        }
        const int device = d->devices->currentData().toInt();
        d->corpus = corpus; d->shownRevision = own->revision; d->shownNetRevision = net->revision; d->shownDevice = device;
        for (auto& lens : d->lenses) {
            lens->compute(*corpus, device);
            if (device >= 0 && device == corpus->networkDevice && !lens->networkAware) {
                lens->empty = true; lens->facts.clear(); lens->board.clear(); lens->z = std::numeric_limits<double>::quiet_NaN();
                lens->emptyText = QStringLiteral("The chain keeps only the winning 7/7 of each block: this view needs the tuples of your own devices. Choose All devices or one of yours.");
            }
        }
        qint64 shown = 0; std::array<qint64, 8> classes{}; qint64 lastSeven = -1; int sevenDevice = -1;
        for (const auto& t : corpus->tuples) if (device < 0 || t.device == device) { ++shown; ++classes[t.primeCount]; if (t.primeCount == 7) { lastSeven = t.seq; sevenDevice = t.device; } }
        d->status->setText(!corpus->opened ? QStringLiteral("Waiting for the journal index…")
            : QStringLiteral("%1 tuples read · %2 %3%4").arg(integer(corpus->tuples.size())).arg(corpus->devices.size()).arg(QString(corpus->devices.size() == 1 ? "device" : "devices"))
                  .arg(corpus->capped ? QStringLiteral(" · first %1 only").arg(integer(MaxTuples)) : corpus->caughtUp ? QStringLiteral(" · all indexed tuples read") : QStringLiteral(" · reading…"))
            + (!combined ? QString{} : !net->error.isEmpty() ? QStringLiteral(" · network: check failed")
               : net->syncing ? QStringLiteral(" · network: downloading %1").arg(integer(net->headers)) : net->computing ? QStringLiteral(" · network: computing %1 %").arg(int(100 * net->computed))
               : net->blocks.isEmpty() ? QStringLiteral(" · network: connecting…") : QStringLiteral(" · network: %1 blocks").arg(integer(net->blocks.size()))));
        const int bestClass = classes[7] ? 7 : classes[6] ? 6 : classes[5] ? 5 : 0;
        d->best->setText(!bestClass ? QStringLiteral("<span style='color:#9fb4b7'>No tuple has been journaled yet. Tuples appear here as soon as a device has mined.</span>")
            : bestClass == 7 ? QStringLiteral("<span style='font:700 30px Consolas;color:#69efc5'>7/7</span><br>%1 full constellation%2 recorded. The latest is tuple number %3 of the index, found by %4. A 7/7 is a block candidate; confirmation by the pool or the chain is a separate matter, shown in the journal.")
                  .arg(integer(classes[7]), QString(classes[7] == 1 ? "" : "s")).arg(lastSeven).arg(corpus->devices.value(sevenDevice))
            : QStringLiteral("<span style='font:700 30px Consolas;color:#69efc5'>%1/7</span><br>%2 tuples of this class recorded, and no 7/7 yet. The Tuple classes view says how many 7/7 an independence null expects by now.").arg(bestClass).arg(integer(classes[bestClass])));
        d->yours->setText(QStringLiteral("<table cellspacing='0' cellpadding='0'>"
            "<tr><td style='color:#9fb4b7;padding:0 14px 4px 0'>Tuples</td><td><b>%1</b></td></tr><tr><td style='color:#9fb4b7;padding:0 14px 4px 0'>5/7</td><td><b>%2</b></td></tr>"
            "<tr><td style='color:#9fb4b7;padding:0 14px 4px 0'>6/7</td><td><b>%3</b></td></tr><tr><td style='color:#9fb4b7;padding:0 14px 4px 0'>7/7</td><td><b>%4</b></td></tr>"
            "<tr><td style='color:#9fb4b7;padding:0 14px 4px 0'>Jobs</td><td><b>%5</b></td></tr><tr><td style='color:#9fb4b7;padding:0 14px 4px 0'>Records left out</td><td><b>%6</b></td></tr></table>")
            .arg(integer(shown), integer(classes[5]), integer(classes[6]), integer(classes[7]), integer(corpus->works.size()), integer(corpus->skipped))
            + (!combined ? QString{} : QStringLiteral("<br><span style='color:#c3a8ff'>Network</span> &nbsp;<b>%1</b> septuplet blocks<br><span style='color:#75979b;font-size:12px'>%2</span>")
                  .arg(integer(net->blocks.size()), net->error.isEmpty() ? net->state.toHtmlEscaped() : net->error.toHtmlEscaped())));
        QStringList lines;
        for (const auto& lens : d->lenses) if (lens->z == lens->z) {
            const double a = std::abs(lens->z);
            const QString verdict = lens->byDesign ? QStringLiteral("<span style='color:#9fb4b7'>by design</span>")
                : a < 2 ? QStringLiteral("<span style='color:#69efc5'>like chance</span>") : a < 3 ? QStringLiteral("<span style='color:#ffad4a'>worth a look</span>") : QStringLiteral("<span style='color:#ff6b6b'>far from chance</span>");
            lines << QStringLiteral("<tr><td style='padding:0 10px 6px 0'><b>%1</b> &nbsp;<span style='color:#9fb4b7'>%2</span></td><td style='padding:0 8px 5px 0;font-family:Consolas' align='right'>%3&nbsp;σ</td><td style='padding:0 0 5px 0'>%4</td></tr>")
                .arg(lens->title, lens->board, signedZ(lens->z), verdict);
        }
        d->board->setText(lines.isEmpty() ? QStringLiteral("<span style='color:#9fb4b7'>Each tool that has a null model reports here how far your tuples are from it, once there are enough of them.</span>")
            : QStringLiteral("<table cellspacing='0' cellpadding='0'>") + lines.join(QString{}) + QStringLiteral("</table><span style='color:#75979b;font-size:12px'>σ: standard deviations from the tool's own null model. With this many tests at once, one beyond 2σ is ordinary.</span>"));
        if (auto* lens = d->lens()) d->asideTitle->setText(lens->key == QLatin1String("network") ? "MEASURED ON THE CHAIN"
            : combined && lens->networkAware && corpus->networkDevice >= 0 && (device < 0 || device == corpus->networkDevice) ? (device < 0 ? "MEASURED ON YOUR TUPLES AND THE CHAIN" : "MEASURED ON THE CHAIN") : "MEASURED ON YOUR TUPLES");
        if (auto* lens = d->lens()) { d->facts->setText(lens->facts.isEmpty() ? QStringLiteral("<span style='color:#9fb4b7'>Nothing to measure yet.</span>") : lens->facts); d->stepLabel->setText(lens->stepLabel()); d->canvas->update(); }
    };
    const auto show = [this, refresh](int index) {
        d->current = index;
        if (index == 0) d->stack->setCurrentIndex(0);
        else if (index > int(d->lenses.size())) d->stack->setCurrentIndex(2);
        else {
            auto* lens = d->lens(); d->stack->setCurrentIndex(1);
            d->eyebrow->setText(lens->eyebrow + QStringLiteral(" · ") + lens->tags.join(QStringLiteral(" · ")).toUpper()); d->title->setText(lens->title); d->lead->setText(lens->lead);
            QStringList keys; for (const auto& key : lens->keys) { const auto parts = key.split('|'); keys << QStringLiteral("<span style='color:%1'>■</span> %2").arg(parts.value(0), parts.value(1)); }
            d->keys->setText(keys.join(QStringLiteral(" &nbsp;&nbsp; ")));
            for (int i = 0; i < 3; ++i) { d->readingTitle[i]->setText(lens->reading[i].first); d->readingText[i]->setText(lens->reading[i].second); }
            d->nullButton->setVisible(lens->hasNull); d->fullRange->setVisible(lens->zoomable);
            d->previous->setVisible(lens->stepper); d->next->setVisible(lens->stepper); d->stepLabel->setVisible(lens->stepper);
            d->canvas->lens = lens; d->canvas->null = d->nullButton->isChecked(); d->canvas->reset();
        }
        d->devices->setEnabled(index <= int(d->lenses.size()));
        refresh(true);
    };
    connect(d->tabs, &QButtonGroup::idClicked, this, show);
    connect(d->devices, &QComboBox::currentIndexChanged, this, [refresh] { refresh(true); });
    connect(d->withNetwork, &QPushButton::toggled, this, [this, refresh](bool on) { d->network->setEnabled(on); d->network->setActive(on && isVisible()); refresh(true); });
    connect(d->nullButton, &QPushButton::toggled, this, [this](bool on) { d->canvas->null = on; d->canvas->update(); });
    connect(d->fullRange, &QPushButton::clicked, this, [this] { d->canvas->reset(); });
    connect(d->previous, &QPushButton::clicked, this, [this, refresh] { if (auto* lens = d->lens()) { lens->step(-1); refresh(true); } });
    connect(d->next, &QPushButton::clicked, this, [this, refresh] { if (auto* lens = d->lens()) { lens->step(1); refresh(true); } });
    connect(d->exportCsv, &QPushButton::clicked, this, [this] {
        auto* lens = d->lens(); if (!lens || lens->empty) return;
        const QString path = QFileDialog::getSaveFileName(window(), QStringLiteral("Save %1").arg(lens->title), QStringLiteral("riecoin-lens-%1.csv").arg(lens->key), QStringLiteral("CSV (*.csv)"));
        if (path.isEmpty()) return;
        QFile file(path); if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) file.write(lens->csv().toUtf8());
    });
    auto* timer = new QTimer(this); timer->setInterval(1000);
    connect(timer, &QTimer::timeout, this, [this, refresh] { if (isVisible()) refresh(false); });
    timer->start();
    d->tabs->button(0)->setChecked(true); show(0);
    // QA only (off-screen captures): HORIZON_RIECOIN_LENS_QA=<view index>[,null-off][,zoom][,step:n][,bottom] opens that view.
    if (const auto qa = qEnvironmentVariable("HORIZON_RIECOIN_LENS_QA"); !qa.isEmpty()) QTimer::singleShot(400, this, [this, qa, refresh] {
        const auto parts = qa.split(',');
        if (auto* tab = d->tabs->button(parts.value(0).toInt())) tab->click();
        for (const auto& part : parts.mid(1)) {
            if (part == QLatin1String("null-off")) d->nullButton->setChecked(false);
            else if (part == QLatin1String("network")) d->withNetwork->setChecked(true);
            else if (part == QLatin1String("zoom")) { d->canvas->v0 = 0.55; d->canvas->v1 = 0.75; d->canvas->update(); }
            else if (part == QLatin1String("bottom")) QTimer::singleShot(300, this, [this] { for (auto* area : findChildren<QScrollArea*>()) if (area->isVisible()) area->verticalScrollBar()->setValue(area->verticalScrollBar()->maximum()); });
            else if (part.startsWith(QLatin1String("step:"))) { if (auto* lens = d->lens()) { lens->step(part.mid(5).toInt()); refresh(true); } }
        }
    });
}

RiecoinLensView::~RiecoinLensView() = default;
void RiecoinLensView::showEvent(QShowEvent* event) { QWidget::showEvent(event); d->reader->setActive(true); d->network->setActive(true); }
void RiecoinLensView::hideEvent(QHideEvent* event) { QWidget::hideEvent(event); d->reader->setActive(false); d->network->setActive(false); }
