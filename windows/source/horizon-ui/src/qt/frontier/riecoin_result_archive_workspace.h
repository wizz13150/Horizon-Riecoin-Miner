#pragma once

#include "riecoin_result_archive.h"
#include <QWidget>
#include <memory>

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;
class RiecoinConstellationGraph;

class RiecoinResultArchiveWorkspace final : public QWidget {
public:
    RiecoinResultArchiveWorkspace(std::shared_ptr<riecoin_archive::Service> service,
                                  int slot, QWidget* parent = nullptr);
    void refresh();
    QString diagnosticText() const;
    std::shared_ptr<riecoin_archive::Service> archiveService() const { return m_service; }
private:
    void request(bool reset);
    void render();
    std::shared_ptr<riecoin_archive::Service> m_service;
    int m_slot{};
    riecoin_archive::Query m_query;
    riecoin_archive::Page m_page;
    QVector<qint64> m_previous;
    QComboBox *m_scope{}, *m_kind{};
    QComboBox *m_gpu{}, *m_primeCount{};
    QLineEdit* m_identity{};
    QLabel* m_status{};
    QTableWidget* m_table{};
    QPlainTextEdit* m_details{};
    QPushButton *m_newer{}, *m_older{};
    QString m_renderedSignature;
    QStringList m_sourceSuggestions;
    RiecoinConstellationGraph* m_graph{};
};
