#include "riecoin_result_archive_workspace.h"
#include "horizon_workspace_style.h"
#include "horizon_graph_controls.h"
#include "riecoin_constellation_graph.h"

#include <QComboBox>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QTableWidget>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

using namespace riecoin_archive;

RiecoinResultArchiveWorkspace::RiecoinResultArchiveWorkspace(
    std::shared_ptr<Service> service, int slot, QWidget* parent)
    : QWidget(parent), m_service(std::move(service)), m_slot(slot)
{
    setStyleSheet(HorizonWorkspaceControlStyle());
    auto* layout = new QVBoxLayout(this);
    auto* meaning = new QLabel(QStringLiteral(
        "REAL JOURNALED TUPLES · ALL RECORDED DEVICES\n"
        "5/7 or 6/7 min5-with-holes shares ≠ strict Q5/Q6. ACK ≠ Q7. "
        "7/7 = strict Q7 / block candidate; pool or chain confirmation is separate.\n"
        "No block-rate forecast: conditional model not established. Missing members, UTC, D or verdicts stay unknown."), this);
    meaning->setWordWrap(true);
    meaning->setText((m_slot==0?QStringLiteral("SCIENCE · EXPLORE VERIFIED CONSTELLATIONS\n")
                               :QStringLiteral("ARCHIVE · PROOFS, JOBS AND NETWORK OUTCOMES\n"))+meaning->text());
    meaning->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(meaning);
    auto* controls = new QHBoxLayout;
    m_scope = new QComboBox(this);
    m_scope->setObjectName(QStringLiteral("riecoinArchiveScope"));
    m_scope->addItems({QStringLiteral("FULL DISK HISTORY (indexed)"), QStringLiteral("CURRENT / LATEST JOURNAL SESSION PER DEVICE SOURCE")});
    m_scope->setToolTip(QStringLiteral("Current means latest modified protocol journal and last backend session per device source, not proof that the miner is running. Records without a session remain in full history. This control never changes live mining cards."));
    m_kind = new QComboBox(this);
    m_kind->setObjectName(QStringLiteral("riecoinArchiveKind"));
    m_kind->addItems({QStringLiteral("Exact tuples / tested members"), QStringLiteral("Submission + proof events"), QStringLiteral("Terminal receipts"), QStringLiteral("Raw science / work geometry")});
    auto* refreshButton = new HorizonGraphToggleButton(QStringLiteral("RESCAN JOURNALS"), this);
    m_newer = new HorizonGraphToggleButton(QStringLiteral("NEWER"), this);
    m_older = new HorizonGraphToggleButton(QStringLiteral("OLDER"), this);
    refreshButton->setCheckable(false); m_newer->setCheckable(false); m_older->setCheckable(false);
    refreshButton->setFixedSize(126, 24); m_newer->setFixedSize(78, 24); m_older->setFixedSize(78, 24);
    m_newer->setObjectName(QStringLiteral("riecoinArchiveNewer"));
    m_older->setObjectName(QStringLiteral("riecoinArchiveOlder"));
    controls->addWidget(m_scope, 2); controls->addWidget(m_kind, 2);
    controls->addWidget(refreshButton); controls->addWidget(m_newer); controls->addWidget(m_older);
    layout->addLayout(controls);
    auto* filters = new QHBoxLayout;
    m_gpu = new QComboBox(this);
    m_gpu->setObjectName(QStringLiteral("riecoinArchiveGpu"));
    m_gpu->setEditable(true); m_gpu->setInsertPolicy(QComboBox::NoInsert);
    m_gpu->addItem(QStringLiteral("ALL DEVICES / all provenance"), QString{});
    m_gpu->setToolTip(QStringLiteral("Discovered source suggestions are bounded. Type any exact source ID or recorded UUID to filter; there is no hardware allowlist."));
    m_primeCount = new QComboBox(this);
    m_primeCount->setObjectName(QStringLiteral("riecoinArchivePrimeCount"));
    m_primeCount->addItem(QStringLiteral("ALL TUPLES"), 0);
    m_primeCount->addItem(QStringLiteral("5/7 · min5 shares"), 5);
    m_primeCount->addItem(QStringLiteral("6/7 · min5 shares"), 6);
    m_primeCount->addItem(QStringLiteral("7/7 · Q7 block candidates"), 7);
    m_identity = new QLineEdit(this);
    m_identity->setObjectName(QStringLiteral("riecoinArchiveIdentity"));
    m_identity->setPlaceholderText(QStringLiteral("Find exact work ID or nonce across history · Enter to apply"));
    m_identity->setMaxLength(256);
    filters->addWidget(m_gpu); filters->addWidget(m_primeCount); filters->addWidget(m_identity, 1);
    layout->addLayout(filters);
    m_status = new QLabel(QStringLiteral("Background discovery pending…"), this);
    m_status->setWordWrap(true); m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(m_status);
    auto* splitter = new QSplitter(Qt::Vertical, this);
    m_table = new QTableWidget(0, 7, splitter);
    m_table->setObjectName(QStringLiteral("riecoinArchiveRows"));
    m_table->setHorizontalHeaderLabels({QStringLiteral("Device source"), QStringLiteral("UTC / absence"), QStringLiteral("Tuple / event"),
        QStringLiteral("D / bits"), QStringLiteral("Work / job"), QStringLiteral("Proof / terminal"), QStringLiteral("Pool outcome history")});
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setAlternatingRowColors(true);
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_table->horizontalHeader()->setStretchLastSection(true);
    const int widths[] = {90, 150, 275, 115, 205, 230, 300};
    for (int i = 0; i < 7; ++i) m_table->setColumnWidth(i, widths[i]);
    m_details = new QPlainTextEdit(splitter);
    m_details->setObjectName(QStringLiteral("riecoinArchiveDetails"));
    m_details->setReadOnly(true);
    m_details->setPlainText(QStringLiteral("Select a row for exact decimal/hex members, original proof fields, identifiers and provenance. Journals are read-only; the cache is disposable."));
    splitter->addWidget(m_table); splitter->addWidget(m_details);
    splitter->setStretchFactor(0, 3); splitter->setStretchFactor(1, 2);
    if (m_slot == 0) {
        auto* views = new QTabWidget(this); views->setObjectName(QStringLiteral("riecoinScienceViews"));
        views->addTab(splitter, QStringLiteral("Results and provenance"));
        m_graph = new RiecoinConstellationGraph(m_service, 0, views);
        views->addTab(m_graph, QStringLiteral("Constellations")); layout->addWidget(views, 1);
        connect(views, &QTabWidget::currentChanged, this, [this](int tab) {
            m_kind->setEnabled(tab == 0); m_primeCount->setEnabled(tab == 0 && m_query.kind == 0);
            m_identity->setEnabled(tab == 0); m_older->setEnabled(tab == 0 && m_page.hasOlder);
            m_newer->setEnabled(tab == 0 && !m_previous.isEmpty());
        });
        views->setCurrentIndex(1);
    } else layout->addWidget(splitter, 1);
    connect(m_scope, &QComboBox::currentIndexChanged, this, [this] { request(true); });
    connect(m_kind, &QComboBox::currentIndexChanged, this, [this] { request(true); });
    connect(m_gpu, &QComboBox::currentIndexChanged, this, [this] { request(true); });
    connect(m_gpu->lineEdit(), &QLineEdit::editingFinished, this, [this] { request(true); });
    connect(m_primeCount, &QComboBox::currentIndexChanged, this, [this] { request(true); });
    connect(m_identity, &QLineEdit::editingFinished, this, [this] { request(true); });
    connect(refreshButton, &QPushButton::clicked, this, [this] { refresh(); });
    connect(m_older, &QPushButton::clicked, this, [this] {
        if (m_page.rows.isEmpty() || !m_page.hasOlder) return;
        m_previous.push_back(m_query.before); m_query.before = m_page.rows.back().sequence; request(false);
    });
    connect(m_newer, &QPushButton::clicked, this, [this] {
        if (m_previous.isEmpty()) return;
        m_query.before = m_previous.takeLast(); request(false);
    });
    connect(m_table, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (row >= 0 && row < m_page.rows.size()) m_details->setPlainText(details(m_page.rows[row]));
    });
    auto* timer = new QTimer(this); timer->setInterval(300);
    connect(timer, &QTimer::timeout, this, [this] { render(); }); timer->start();
    request(true);
}
void RiecoinResultArchiveWorkspace::refresh() {
    // Rescanning journals must not clear a user's page, selection or graph.
    m_service->rescan(); m_service->request(m_slot, m_query);
}
QString RiecoinResultArchiveWorkspace::diagnosticText() const {
    const auto page = m_service->snapshot(m_slot);
    QString text = QStringLiteral("INDEXED EXACT RESULTS %1\n").arg(page.rows.size());
    for (const auto& row : page.rows) text += QStringLiteral("factor=%1 work=%2 outcome=%3\n").arg(scalar(row.data, "factor"), row.work, row.outcomes);
    return text;
}
void RiecoinResultArchiveWorkspace::request(bool reset) {
    if (reset) { m_query.before = 0; m_previous.clear(); }
    m_query.currentSession = m_scope->currentIndex() == 1;
    m_query.kind = m_kind->currentIndex();
    m_primeCount->setEnabled(m_query.kind == 0 && (!m_graph || !m_graph->isVisible()));
    m_query.primeCount = m_query.kind == 0 ? m_primeCount->currentData().toInt() : 0;
    m_query.gpu = m_gpu->currentIndex() >= 0 && m_gpu->currentText() == m_gpu->itemText(m_gpu->currentIndex()) ? m_gpu->currentData().toString() : m_gpu->currentText().trimmed().toLower();
    if (m_graph) m_graph->setScope(m_query.currentSession, m_query.gpu);
    m_query.identity = m_identity->text().trimmed();
    m_renderedSignature.clear();
    m_table->setRowCount(0); m_page = {};
    m_details->setPlainText(QStringLiteral("Loading the requested indexed scope…"));
    m_older->setEnabled(false); m_newer->setEnabled(false);
    m_service->request(m_slot, m_query);
}
void RiecoinResultArchiveWorkspace::render() {
    // A34: ingestion/indexing continues in the service; only hidden widgets'
    // snapshot copying, JSON signatures and status rendering are deferred.
    // The existing 300 ms timer refreshes the view as soon as it is shown.
    if (!isVisible()) return;
    const auto next = m_service->snapshot(m_slot);
    if (m_sourceSuggestions != next.deviceSources) {
        m_sourceSuggestions = next.deviceSources;
        const QString deviceText = m_gpu->currentText();
        m_gpu->blockSignals(true);
        m_gpu->clear(); m_gpu->addItem(QStringLiteral("ALL DEVICES / all provenance"), QString{});
        for (const auto& source : next.deviceSources) m_gpu->addItem(source, source);
        const int deviceIndex = m_gpu->findText(deviceText); m_gpu->setCurrentIndex(deviceIndex);
        if (deviceIndex < 0) m_gpu->setEditText(deviceText);
        m_gpu->blockSignals(false);
    }
    if (next.error.isEmpty() && (next.query.kind != m_query.kind || next.query.before != m_query.before || next.query.currentSession != m_query.currentSession ||
        next.query.primeCount != m_query.primeCount || next.query.gpu != m_query.gpu || next.query.identity != m_query.identity)) return;
    m_status->setText(next.error.isEmpty() ? QStringLiteral(
        "%1 · %2 sources · %3 bytes read this process · %4 invalid/oversized records · page ≤50, newest indexed first. "
        "History stays on disk; discovery may still add older work. No journal rewrite. %5")
        .arg(next.indexing ? QStringLiteral("INDEXING / partial history") : QStringLiteral("CAUGHT UP with discovered sources"))
        .arg(next.sources).arg(next.bytesRead).arg(next.invalidRecords)
        .arg(m_query.currentSession ? QStringLiteral("Scope: latest known backend session per device source; liveness unknown.") : QStringLiteral("Scope: full indexed history, all recorded devices."))
        : QStringLiteral("ARCHIVE INDEX ERROR: %1 · source journals unchanged").arg(next.error));
    // A global ingestion revision includes unrelated progress records. Only
    // displayed content changes may rebuild this bounded result table.
    QString signature = QString::number(m_query.kind) + ':' + QString::number(m_query.before) + ':' + QString::number(next.hasOlder);
    for (const auto& row : next.rows) {
        signature += row.id + row.gpu + row.phase + row.timestamp + row.outcomes;
        signature += QString::fromUtf8(QJsonDocument(row.data).toJson(QJsonDocument::Compact));
        signature += QString::fromUtf8(QJsonDocument(row.metadata).toJson(QJsonDocument::Compact));
    }
    if (signature == m_renderedSignature) return;
    m_renderedSignature = signature;
    QString selected;
    if (m_table->currentRow() >= 0 && m_table->currentRow() < m_page.rows.size()) selected = m_page.rows[m_table->currentRow()].id;
    m_table->blockSignals(true);
    m_page = next; m_table->setRowCount(m_page.rows.size());
    int selectedRow = -1;
    for (int i = 0; i < m_page.rows.size(); ++i) {
        const Row& row = m_page.rows[i];
        const QString d = scalar(row.metadata, "difficulty");
        const QString bits = scalar(row.metadata, "target_bits");
        const QStringList columns{row.gpu, row.timestamp.isEmpty() ? QStringLiteral("UTC not recorded") : row.timestamp,
            m_query.kind == 0 ? classification(row.data) : row.phase,
            QStringLiteral("D %1 / bits %2").arg(d.isEmpty() ? QStringLiteral("?") : d, bits.isEmpty() ? QStringLiteral("?") : bits),
            row.work + "\n" + scalar(row.metadata, "pool_job_id"),
            scalar(row.data, "proof_state") + " " + scalar(row.data, "terminal_status"), row.outcomes};
        for (int col = 0; col < columns.size(); ++col) {
            auto* cell = new QTableWidgetItem(columns[col]); cell->setToolTip(columns[col]); m_table->setItem(i, col, cell);
        }
        if (row.id == selected) selectedRow = i;
    }
    m_table->blockSignals(false);
    if (selectedRow < 0 && !m_page.rows.isEmpty()) selectedRow = 0;
    if (selectedRow >= 0) { m_table->selectRow(selectedRow); m_details->setPlainText(details(m_page.rows[selectedRow])); }
    else m_details->setPlainText(QStringLiteral("No matching records in the indexed scope yet. Check indexing status; full history also includes records whose backend session is unknown."));
    m_older->setEnabled(m_page.hasOlder && (!m_graph || !m_graph->isVisible()));
    m_newer->setEnabled(!m_previous.isEmpty() && (!m_graph || !m_graph->isVisible()));
}
