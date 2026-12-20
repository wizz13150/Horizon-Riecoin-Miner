#pragma once

#include "riecoin_constellation_density.h"
#include <QElapsedTimer>
#include <QColor>
#include <QHash>
#include <QWidget>
#include <functional>
#include <memory>

class QComboBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;
class HorizonTimeRangeSelector;
class HorizonGraphResetButton;

// Reusable alternative content for the existing Horizon graph stack. Root owns
// the Survival/Constellations switch; this widget never touches mining controls.
class RiecoinConstellationGraph final : public QWidget {
public:
    RiecoinConstellationGraph(std::shared_ptr<riecoin_archive::Service> service,
                             int viewSlot, QWidget* parent = nullptr);
    void setScope(bool currentSession, const QString& gpu = {});
    void zoomTo(const riecoin_archive::DensityRect& viewport);
    void pickCell(int column, int row);
    void selectRecord(const QString& id);
    QString selectedRecordId() const { return m_query.selectedId; }
    riecoin_archive::DensityFrame displayedFrame() const { return m_frame; }
    quint64 presentationSwaps() const { return m_presentationSwaps; }
    bool presentationPending() const { return m_query.token != m_frame.token; }
    void setSelectionHandler(std::function<void(const riecoin_archive::Row&)> handler);
    void setDeviceColors(const QHash<QString, QColor>& sourceColors);
    QWidget* timeRangeControls() const;
    void setHeaderHost(QWidget* host);
    void positionHeader(const QRectF& graph);
    void setHeaderVisible(bool visible);
protected:
    void resizeEvent(QResizeEvent*) override;
    void showEvent(QShowEvent*) override;
    void hideEvent(QHideEvent*) override;
private:
    class Canvas;
    void request();
    void refreshFrame();
    void setStatusText(const QString& text);
    QColor deviceColor(const QString& identity, const QString& kind = {});
    QColor laneColor(int lane);
    void renderLegend();
    void selectTimeRange(qint64 durationMs);
    std::shared_ptr<riecoin_archive::Service> m_service;
    int m_slot{};
    riecoin_archive::DensityQuery m_query;
    riecoin_archive::DensityFrame m_frame;
    QVector<qint64> m_pickHistory;
    QElapsedTimer m_lastRequest;
    QComboBox* m_axis{};
    HorizonTimeRangeSelector* m_timeRanges{};
    QPushButton *m_timeControl{}, *m_sequenceControl{};
    HorizonGraphResetButton* m_resetControl{};
    QWidget* m_headerHost{};
    bool m_headerVisible{true};
    qint64 m_timeRangeMs{0}; // 0=all, -1=manual zoom
    QLabel *m_status{}, *m_membership{}, *m_legend{};
    Canvas* m_canvas{};
    QTableWidget* m_members{};
    QPlainTextEdit* m_details{};
    QPushButton *m_older{}, *m_newer{};
    QString m_lastDetailId;
    QString m_lastDetailOutcomes;
    QString m_lastStatusText;
    bool m_lastDetailInside{};
    quint64 m_presentationSwaps{};
    QHash<QString, QColor> m_deviceColors;
    QHash<QString, QColor> m_suppliedColors;
    bool m_automaticSinglePick{};
    std::function<void(const riecoin_archive::Row&)> m_selectionHandler;
};
