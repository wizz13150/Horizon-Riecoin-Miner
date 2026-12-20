// Tab 03 · POOL: the pool accounts. Look and widgets: PGN Horizon's vanity page
// as ported in riecoin_vanity_workspace.cpp.
#include "riecoin_pool_view.h"
#include "riecoin_config_profiles.h"
#include "pgn_chart_chip.h"
#include "pgn_wallet_style.h"

#include <QBoxLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QTableWidget>

using namespace pgn::ui;

namespace riecoin_profiles {

PoolView::PoolView(QWidget* parent) : QWidget(parent) {
    auto& store = Store::instance();
    setObjectName("riecoin-pool-accounts"); setStyleSheet(formStyle());
    auto* outer = new QVBoxLayout(this); outer->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea; scroll->setWidgetResizable(true); scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* page = new QWidget; scroll->setWidget(page); outer->addWidget(scroll);
    auto* layout = new QVBoxLayout(page); layout->setContentsMargins(20, 14, 20, 14); layout->setSpacing(12);

    auto* title = new QLabel("POOL ACCOUNTS"); title->setObjectName("riecoin-form-title"); layout->addWidget(title);
    layout->addWidget(formLabel("Where your devices mine and who is paid. Each profile of tab 02 points to one of these accounts. Connection and share results are reported in MINING once a device is ON; no accepted share is inferred from local proofs.", "hint"));

    m_composer = new QBoxLayout(QBoxLayout::LeftToRight); m_composer->setSpacing(28); layout->addLayout(m_composer);
    auto card = [this](const char* name, int stretch) {
        auto* frame = new QFrame; frame->setObjectName(name);
        auto* inner = new QVBoxLayout(frame); inner->setContentsMargins(0, 0, 0, 0); inner->setSpacing(10);
        m_composer->addWidget(frame, stretch); return inner;
    };

    // Step 1, the accounts.
    auto* list = card("riecoin-pool-list-card", 3);
    auto* listHeading = new QHBoxLayout; auto* listTitle = formLabel("1 · Accounts", "step"); listTitle->setMinimumHeight(26);
    listHeading->addWidget(listTitle); listHeading->addStretch();
    auto* add = new ChartChip("+ New", false); add->setObjectName("riecoin-pool-new");
    auto* duplicate = new ChartChip("Duplicate", false); duplicate->setObjectName("riecoin-pool-duplicate");
    listHeading->addWidget(add); listHeading->addWidget(duplicate); list->addLayout(listHeading);
    m_accounts = new QTableWidget; m_accounts->setObjectName("riecoin-pool-accounts-table"); m_accounts->setColumnCount(4);
    m_accounts->setHorizontalHeaderLabels({"Account", "Pool", "Login / worker", "Used by"});
    m_accounts->setEditTriggers(QAbstractItemView::NoEditTriggers); m_accounts->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_accounts->setSelectionMode(QAbstractItemView::SingleSelection); m_accounts->setAlternatingRowColors(true);
    m_accounts->verticalHeader()->hide(); m_accounts->setShowGrid(false); m_accounts->verticalHeader()->setDefaultSectionSize(34);
    m_accounts->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter); m_accounts->horizontalHeader()->setHighlightSections(false);
    m_accounts->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch); m_accounts->setMinimumHeight(190);
    list->addWidget(m_accounts, 1);
    m_usedBy = formLabel({}, "quiet"); list->addWidget(m_usedBy);

    // Step 2, the account shown. Field names are those of every earlier version.
    auto* editor = card("riecoin-pool-editor-card", 2);
    auto* editorTitle = formLabel("2 · Account", "step"); editorTitle->setMinimumHeight(26); editor->addWidget(editorTitle);
    auto* fields = new QGridLayout; fields->setHorizontalSpacing(12); fields->setVerticalSpacing(8); fields->setColumnStretch(1, 1);
    int row = 0;
    auto field = [&](QLineEdit*& input, const char* name, const QString& label, bool secret = false) {
        fields->addWidget(formLabel(label, "caption"), row, 0);
        input = new QLineEdit; input->setObjectName(name); input->setMaxLength(256);
        if (secret) input->setEchoMode(QLineEdit::Password);
        fields->addWidget(input, row++, 1, 1, secret ? 1 : 2);
    };
    field(m_name, "riecoin-pool-account-name", "Name");
    field(m_host, "riecoin_host", "Pool host");
    field(m_port, "riecoin_port", "Pool port");
    field(m_address, "riecoin_address", "Payout address");
    field(m_worker, "riecoin_worker", "Pool login / worker");
    field(m_password, "riecoin_password", "Pool password", true);
    m_reveal = new ChartChip("Show"); m_reveal->setObjectName("riecoin-pool-password-show"); fields->addWidget(m_reveal, row - 1, 2);
    editor->addLayout(fields);
    editor->addWidget(formLabel("Saved in your private profile. Credentials are not encrypted. Changes apply at the next start; no miner starts automatically.", "quiet"));
    auto* accountActions = new QHBoxLayout; accountActions->setSpacing(8);
    m_delete = new QPushButton("Delete account"); m_delete->setObjectName("riecoin-pool-delete");
    accountActions->addWidget(m_delete); accountActions->addStretch(); editor->addLayout(accountActions); editor->addStretch();

    auto* actions = new QHBoxLayout; actions->setSpacing(8);
    m_save = new QPushButton("Save accounts"); m_save->setObjectName("saveCoinAccount"); m_save->setProperty("pgn_primary", true);
    m_revert = new QPushButton("Discard changes"); m_revert->setObjectName("riecoin-pool-revert");
    m_status = formLabel({}, "hint"); m_status->setObjectName("accountSaveStatus");
    actions->addWidget(m_save); actions->addWidget(m_revert); actions->addWidget(m_status, 1); layout->addLayout(actions);
    layout->addStretch();

    const auto edited = [this](QLineEdit* input, QString Account::*member) {
        connect(input, &QLineEdit::textEdited, this, [this, member](const QString& value) {
            for (auto& a : Store::instance().accounts()) if (a.id == m_selected) a.*member = value.trimmed();
            m_filling = true; Store::instance().touch(); m_filling = false;
        });
    };
    edited(m_name, &Account::name); edited(m_host, &Account::host); edited(m_port, &Account::port);
    edited(m_address, &Account::address); edited(m_worker, &Account::username); edited(m_password, &Account::password);
    connect(m_reveal, &QPushButton::toggled, this, [this](bool shown) { m_password->setEchoMode(shown ? QLineEdit::Normal : QLineEdit::Password); m_reveal->setText(shown ? "Hide" : "Show"); });
    connect(add, &QPushButton::clicked, this, [this] { m_selected = Store::instance().newAccount(); rebuild(); });
    connect(duplicate, &QPushButton::clicked, this, [this] { m_selected = Store::instance().newAccount(m_selected); rebuild(); });
    connect(m_delete, &QPushButton::clicked, this, [this] {
        QString why;
        if (!Store::instance().removeAccount(m_selected, &why)) { m_status->setStyleSheet(WalletHintStyle() + "color:#ffad4a;"); m_status->setText(why); }
    });
    connect(m_accounts, &QTableWidget::currentCellChanged, this, [this](int current, int, int, int) {
        if (m_filling || current < 0 || current >= Store::instance().accounts().size()) return;
        m_selected = Store::instance().accounts()[current].id; showAccount(); updateActions();
    });
    connect(m_save, &QPushButton::clicked, this, [this] {
        const QString error = Store::instance().save();
        m_status->setStyleSheet(WalletHintStyle() + (error.isEmpty() ? "" : "color:#ffad4a;"));
        m_status->setText(error.isEmpty() ? "SAVED · applies at next start. Use the ON button in MINING." : error);
    });
    connect(m_revert, &QPushButton::clicked, this, [] { Store::instance().revert(); });
    store.subscribe(this, [this] { rebuild(); });
    if (const auto* base = store.profile(store.defaultProfile())) m_selected = base->account;
    rebuild();
}

void PoolView::rebuild() {
    auto& store = Store::instance();
    if (!store.account(m_selected)) m_selected = store.accounts().value(0).id;
    const bool keepFields = m_filling; // typing in a field: refresh the list, leave the cursor alone
    m_filling = true;
    const auto* base = store.profile(store.defaultProfile());
    m_accounts->setRowCount(store.accounts().size());
    int selectedRow = 0;
    for (int row = 0; row < store.accounts().size(); ++row) {
        const auto& a = store.accounts()[row];
        QStringList users;
        for (const auto& p : store.profiles()) if (p.account == a.id) users << p.name;
        const bool main = base && base->account == a.id;
        const QStringList columns{a.name + (main ? QStringLiteral(" · default") : QString{}), QStringLiteral("%1:%2").arg(a.host, a.port),
            a.username.isEmpty() ? QStringLiteral("not set") : a.username, users.isEmpty() ? QStringLiteral("no profile") : users.join(QStringLiteral(", "))};
        for (int column = 0; column < columns.size(); ++column) {
            auto* item = new QTableWidgetItem(columns[column]);
            if ((column == 2 && a.username.isEmpty()) || (column == 3 && users.isEmpty())) item->setForeground(QColor(column == 2 ? "#ffad4a" : "#6f9296"));
            m_accounts->setItem(row, column, item);
        }
        if (a.id == m_selected) selectedRow = row;
    }
    if (!store.accounts().isEmpty()) m_accounts->selectRow(selectedRow);
    m_filling = keepFields;
    if (!keepFields) showAccount();
    updateActions();
}

void PoolView::showAccount() {
    auto& store = Store::instance();
    const auto* a = store.account(m_selected);
    const bool usable = a && store.available() && store.loadError().isEmpty();
    for (auto* input : {m_name, m_host, m_port, m_address, m_worker, m_password}) input->setEnabled(usable);
    if (!a) return;
    m_name->setText(a->name); m_host->setText(a->host); m_port->setText(a->port);
    m_address->setText(a->address); m_worker->setText(a->username); m_password->setText(a->password);
}

void PoolView::updateActions() {
    auto& store = Store::instance();
    const bool usable = store.available() && store.loadError().isEmpty();
    const auto* a = store.account(m_selected);
    m_save->setEnabled(usable && (store.dirty() || store.migrated()));
    m_revert->setEnabled(usable && store.dirty());
    m_delete->setEnabled(usable && a && store.accounts().size() > 1);
    const auto* base = store.profile(store.defaultProfile());
    m_usedBy->setText(a && base && base->account == a->id
        ? "The default account is the one the launcher, the command line and earlier versions read."
        : store.perCardAccounts() ? "Another account reaches a device through the profile you give that device in tab 02."
        : "Another account reaches the processor through its profile. This install's device controller reads one account, the default one, for all graphics cards.");
    if (!store.available()) { m_status->setStyleSheet(WalletHintStyle() + "color:#ffad4a;"); m_status->setText("Portable profile unavailable"); }
    else if (!store.loadError().isEmpty()) { m_status->setStyleSheet(WalletHintStyle() + "color:#ffad4a;"); m_status->setText(store.loadError()); }
    else if (store.dirty()) { m_status->setStyleSheet(WalletHintStyle()); m_status->setText("Unsaved changes. Running devices keep the account they started with."); }
    else if (m_status->text().startsWith("Unsaved")) m_status->clear();
}

void PoolView::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (!m_composer) return;
    const bool compact = width() < 900;
    m_composer->setDirection(compact ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    m_composer->setStretch(0, compact ? 0 : 3); m_composer->setStretch(1, compact ? 0 : 2);
}

} // namespace riecoin_profiles
