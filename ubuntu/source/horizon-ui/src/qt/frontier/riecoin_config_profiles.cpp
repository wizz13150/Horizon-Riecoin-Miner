// Tab 02 · CONFIG: profiles and workers. Look and widgets: PGN Horizon's vanity
// page as ported in riecoin_vanity_workspace.cpp (cards, step labels, chips,
// outline buttons, one filled button).
#include "riecoin_config_profiles.h"
#include "pgn_chart_chip.h"
#include "pgn_panel_style.h"
#include "pgn_wallet_style.h"

#include <QScrollBar>
#include <QPointer>
#include <QApplication>
#include <QButtonGroup>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QResizeEvent>
#include <QSaveFile>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStyle>
#include <QTableWidget>
#include <QThread>
#include <QTimer>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>

using namespace pgn::ui;

namespace riecoin_profiles {
namespace {
const char* const CardAccountMarker = "HORIZON_RIECOIN_CARD_POOL_CONFIG";

// RC3:PROFILE-PRESERVE, as horizon_account_settings.h: a missing file is new,
// an unreadable or corrupt one is never treated as empty.
QJsonObject readJson(const QString& path, QString& error) {
    QFile file(path);
    if (!file.exists()) return {};
    if (!file.open(QIODevice::ReadOnly) || file.size() > 262144) {
        error = QStringLiteral("Account file cannot be read safely; nothing was overwritten: ") + path;
        return {};
    }
    const auto bytes = file.read(262145);
    QJsonParseError parse;
    const auto document = QJsonDocument::fromJson(bytes, &parse);
    if (file.error() != QFile::NoError || bytes.size() > 262144 || parse.error != QJsonParseError::NoError || !document.isObject()) {
        error = QStringLiteral("Invalid account file; preserve it and restore a valid backup before saving: ") + path;
        return {};
    }
    return document.object();
}
bool writeFile(const QString& path, const QByteArray& bytes) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}
QHash<QString, QString> readCredential(const QString& path) {
    QHash<QString, QString> values;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 65536) return values;
    for (const auto& raw : file.readAll().split('\n')) {
        const QString line = QString::fromUtf8(raw).trimmed();
        const int equals = line.indexOf('=');
        if (equals <= 0 || line.startsWith('#') || line.startsWith(';')) continue;
        values.insert(line.left(equals).trimmed().toLower(), line.mid(equals + 1).trimmed());
    }
    return values;
}
QString text(const QJsonObject& object, const char* key, const QString& fallback = {}) {
    const auto value = object.value(QLatin1String(key));
    if (value.isString()) return value.toString();
    if (value.isDouble()) return QString::number(value.toInt());
    return fallback;
}
QString validEngine(const QString& value) {
    const QString engine = value.trimmed().toLower();
    return engine == QLatin1String("cuda") ? engine : QStringLiteral("auto");
}
QString freshId() { return QUuid::createUuid().toString(QUuid::Id128).left(12); }
bool hasControl(const QString& value) { return value.contains('\n') || value.contains('\r') || value.contains(QChar(0)); }
QByteArray credentialBytes(const Account& a, int port) {
    return QStringLiteral("mode=pool\nhost=%1\nport=%2\npayout_address=%3\nusername=%4\npassword=%5\n")
        .arg(a.host, QString::number(port), a.address, a.username, a.password).toUtf8();
}
void poolFields(QJsonObject& pool, const Account& a, int port, const QString& credential) {
    pool.insert("schema", "riecoin-pool-config-v1"); pool.insert("network", "mainnet");
    pool.insert("host", a.host); pool.insert("port", port);
    pool.insert("payout_address", a.address); pool.insert("credential_source", credential);
    pool.insert("network_mining_enabled", a.miningEnabled());
    pool.insert("observability_gate", "ready-full-horizon-network-runtime");
}
int automaticThreads() { return std::max(1, QThread::idealThreadCount() / 2); }
} // namespace

Store& Store::instance() { static Store store; return store; }

Store::Store() : m_directory(qEnvironmentVariable("HORIZON_RELEASE_DATA")) {
    const QString app = QCoreApplication::applicationDirPath();
#ifdef Q_OS_WIN
    QString controller = qEnvironmentVariable("HORIZON_RIECOIN_DEVICE_CONTROL_SCRIPT");
    if (controller.isEmpty()) controller = QDir(app).filePath(QStringLiteral("riecoin-device-control.ps1"));
#else
    const QString controller = QDir(app).filePath(QStringLiteral("linux-device-control.py"));
#endif
    QFile script(controller);
    if (script.open(QIODevice::ReadOnly) && script.size() < 4 * 1024 * 1024)
        m_perCardAccounts = script.readAll().contains(CardAccountMarker);
    load();
}

QString Store::accountFolder(const QString& id) const {
    return QDir(m_directory).filePath(QStringLiteral("riecoin-accounts/") + id);
}

void Store::load() {
    m_accounts.clear(); m_profiles.clear(); m_assignments.clear(); m_default.clear();
    m_loadError.clear(); m_migrated = false; m_dirty = false;
    if (!available()) return;
    const QDir dir(m_directory);
    QString error;
    const auto settings = readJson(dir.filePath("settings.json"), error);
    const auto pool = readJson(dir.filePath("riecoin-pool.json"), error);
    const auto stored = readJson(dir.filePath("riecoin-profiles.json"), error);
    m_loadError = error;
    const auto credential = readCredential(dir.filePath("riecoin-account.conf"));
    // The account of every earlier version: settings.json first (what the POOL
    // page showed), then the files the miners read.
    Account legacy;
    legacy.host = text(settings, "riecoin_host", text(pool, "host", credential.value("host", QStringLiteral("Stelo.xyz"))));
    legacy.port = text(settings, "riecoin_port", text(pool, "port", credential.value("port", QStringLiteral("2005"))));
    legacy.address = text(settings, "riecoin_address", text(pool, "payout_address", credential.value("payout_address")));
    legacy.username = text(settings, "riecoin_worker", credential.value("username"));
    legacy.password = text(settings, "riecoin_password", credential.value("password"));
    const bool legacyPresent = !settings.isEmpty() || !pool.isEmpty() || !credential.isEmpty();

    for (const auto& value : stored.value("accounts").toArray()) {
        const auto o = value.toObject();
        Account a{text(o, "id"), text(o, "name"), text(o, "host"), text(o, "port"), text(o, "payout_address"), text(o, "username"), text(o, "password")};
        if (!a.id.isEmpty() && !account(a.id)) m_accounts.append(a);
    }
    for (const auto& value : stored.value("profiles").toArray()) {
        const auto o = value.toObject();
        Profile p;
        p.id = text(o, "id"); p.name = text(o, "name"); p.account = text(o, "account");
        p.engine = validEngine(text(o, "gpu_engine")); p.cpuThreads = std::clamp(o.value("cpu_threads").toInt(0), 0, 4096);
        if (!p.id.isEmpty() && !profile(p.id) && account(p.account)) m_profiles.append(p);
    }
    m_default = text(stored, "default_profile");
    if (m_profiles.isEmpty() || m_accounts.isEmpty()) {
        // First start of this version: one account and one profile, from the earlier settings. Nothing is written here.
        m_accounts.clear(); m_profiles.clear();
        m_migrated = true;
        legacy.id = QStringLiteral("main"); legacy.name = QStringLiteral("Main account");
        m_accounts.append(legacy);
        Profile p;
        p.id = QStringLiteral("default"); p.name = QStringLiteral("Default"); p.account = legacy.id;
        p.engine = validEngine(text(pool, "gpu_engine"));
        m_profiles.append(p); m_default = p.id;
    } else {
        if (!profile(m_default)) m_default = m_profiles.first().id;
        const auto assigned = stored.value("assignments").toObject();
        for (auto it = assigned.begin(); it != assigned.end(); ++it)
            if (profile(it.value().toString())) m_assignments.insert(it.key().toLower(), it.value().toString());
        // The earlier files stay the reference for the default profile: an account
        // changed by the launcher's own configuration is found here again.
        if (legacyPresent) {
            Profile& p = *std::find_if(m_profiles.begin(), m_profiles.end(), [&](const Profile& x) { return x.id == m_default; });
            for (auto& a : m_accounts) if (a.id == p.account) {
                a.host = legacy.host; a.port = legacy.port; a.address = legacy.address;
                a.username = legacy.username; a.password = legacy.password;
            }
            if (pool.contains("gpu_engine")) p.engine = validEngine(text(pool, "gpu_engine"));
        }
    }
    m_savedAccounts = m_accounts; m_savedProfiles = m_profiles; m_savedAssignments = m_assignments; m_savedDefault = m_default;
}

const Account* Store::account(const QString& id) const {
    for (const auto& a : m_accounts) if (a.id == id) return &a;
    return nullptr;
}
const Profile* Store::profile(const QString& id) const {
    for (const auto& p : m_profiles) if (p.id == id) return &p;
    return nullptr;
}
const Profile* Store::profileOf(const QString& deviceId) const {
    if (const auto* p = profile(m_assignments.value(deviceId.toLower()))) return p;
    return profile(m_default);
}
QString Store::newAccount(const QString& copyOf) {
    Account a;
    if (const auto* source = account(copyOf)) { a = *source; a.name += QStringLiteral(" copy"); }
    else { a.name = QStringLiteral("Account %1").arg(m_accounts.size() + 1); a.host = QStringLiteral("Stelo.xyz"); a.port = QStringLiteral("2005"); }
    a.id = freshId(); m_accounts.append(a); touch(); return a.id;
}
QString Store::newProfile(const QString& copyOf) {
    Profile p;
    if (const auto* source = profile(copyOf)) { p = *source; p.name += QStringLiteral(" copy"); }
    else {
        p.name = QStringLiteral("Profile %1").arg(m_profiles.size() + 1);
        const auto* base = profile(m_default);
        p.account = base ? base->account : m_accounts.value(0).id;
    }
    p.id = freshId(); m_profiles.append(p); touch(); return p.id;
}
bool Store::removeAccount(const QString& id, QString* why) {
    if (m_accounts.size() <= 1) { if (why) *why = QStringLiteral("Keep at least one account."); return false; }
    QStringList users;
    for (const auto& p : m_profiles) if (p.account == id) users << p.name;
    if (!users.isEmpty()) { if (why) *why = QStringLiteral("Used by profile %1. Give that profile another account in tab 02 first.").arg(users.join(QStringLiteral(", "))); return false; }
    m_accounts.erase(std::remove_if(m_accounts.begin(), m_accounts.end(), [&](const Account& a) { return a.id == id; }), m_accounts.end());
    touch(); return true;
}
bool Store::removeProfile(const QString& id, QString* why) {
    if (id == m_default) { if (why) *why = QStringLiteral("This is the default profile. Make another profile the default first."); return false; }
    m_profiles.erase(std::remove_if(m_profiles.begin(), m_profiles.end(), [&](const Profile& p) { return p.id == id; }), m_profiles.end());
    for (auto it = m_assignments.begin(); it != m_assignments.end();) it = it.value() == id ? m_assignments.erase(it) : std::next(it);
    touch(); return true;
}
void Store::touch() { m_dirty = true; notify(); }
void Store::revert() { load(); notify(); }
void Store::subscribe(QObject* owner, std::function<void()> listener) {
    m_listeners.append({owner, std::move(listener)});
    QObject::connect(owner, &QObject::destroyed, owner, [this, owner] {
        m_listeners.erase(std::remove_if(m_listeners.begin(), m_listeners.end(), [owner](const Listener& l) { return l.owner == owner; }), m_listeners.end());
    });
}
void Store::notify() { const auto listeners = m_listeners; for (const auto& l : listeners) l.call(); }

QString Store::save() {
    if (!available()) return QStringLiteral("Portable profile unavailable");
    const QDir dir(m_directory);
    const auto* base = profile(m_default);
    const auto* main = base ? account(base->account) : nullptr;
    if (!main) return QStringLiteral("The default profile has no pool account.");
    QHash<QString, int> ports;
    for (const auto& a : m_accounts) {
        for (const auto& value : {a.name, a.host, a.port, a.address, a.username, a.password})
            if (hasControl(value)) return QStringLiteral("Invalid control character in account \"%1\".").arg(a.name);
        if (a.name.trimmed().isEmpty()) return QStringLiteral("Every account needs a name.");
        bool valid = false; const int port = a.port.toInt(&valid);
        if (!valid || port < 1 || port > 65535 || a.host.isEmpty())
            return QStringLiteral("Account \"%1\": enter a pool host and a port from 1 to 65535.").arg(a.name);
        ports.insert(a.id, port);
    }
    for (const auto& p : m_profiles)
        if (p.name.trimmed().isEmpty() || hasControl(p.name)) return QStringLiteral("Every profile needs a name.");
    QString error;
    auto settings = readJson(dir.filePath("settings.json"), error);
    auto pool = readJson(dir.filePath("riecoin-pool.json"), error);
    if (!error.isEmpty()) return error;
    // 1. The files every earlier version reads, same keys, same content rules.
    settings.insert("riecoin_host", main->host); settings.insert("riecoin_port", main->port);
    settings.insert("riecoin_address", main->address); settings.insert("riecoin_worker", main->username);
    settings.insert("riecoin_password", main->password);
    const QString credential = dir.filePath("riecoin-account.conf");
    poolFields(pool, *main, ports.value(main->id), credential);
    pool.insert("gpu_engine", base->engine);
    if (!writeFile(credential, credentialBytes(*main, ports.value(main->id))) ||
        !writeFile(dir.filePath("riecoin-pool.json"), QJsonDocument(pool).toJson()))
        return QStringLiteral("Account files could not be saved. Do not start until saving succeeds.");
    if (!writeFile(dir.filePath("settings.json"), QJsonDocument(settings).toJson()))
        return QStringLiteral("Settings could not be saved. Retry before starting a miner.");
    // 2. One pair of files per account, for the devices whose profile names another account.
    const QString accountsRoot = dir.filePath("riecoin-accounts");
    for (const auto& a : m_accounts) {
        const QString folder = accountFolder(a.id);
        if (!QDir().mkpath(folder)) return QStringLiteral("Account folder could not be created.");
        const QString file = QDir(folder).filePath("riecoin-account.conf");
        QJsonObject own; poolFields(own, a, ports.value(a.id), file);
        if (!writeFile(file, credentialBytes(a, ports.value(a.id))) ||
            !writeFile(QDir(folder).filePath("riecoin-pool.json"), QJsonDocument(own).toJson()))
            return QStringLiteral("Account \"%1\" could not be saved.").arg(a.name);
    }
    // A removed account leaves no login behind.
    for (const auto& entry : QDir(accountsRoot).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        if (!account(entry)) QDir(QDir(accountsRoot).filePath(entry)).removeRecursively();
    // 3. Profiles, accounts and the device assignments.
    QJsonArray accounts, profiles; QJsonObject assignments;
    for (const auto& a : m_accounts)
        accounts.append(QJsonObject{{"id", a.id}, {"name", a.name.trimmed()}, {"host", a.host}, {"port", a.port},
            {"payout_address", a.address}, {"username", a.username}, {"password", a.password}});
    for (const auto& p : m_profiles)
        profiles.append(QJsonObject{{"id", p.id}, {"name", p.name.trimmed()}, {"account", p.account}, {"gpu_engine", p.engine}, {"cpu_threads", p.cpuThreads}});
    for (auto it = m_assignments.cbegin(); it != m_assignments.cend(); ++it) assignments.insert(it.key(), it.value());
    const QJsonObject document{{"schema", "horizon-riecoin-profiles-v1"}, {"default_profile", m_default},
        {"accounts", accounts}, {"profiles", profiles}, {"assignments", assignments}};
    if (!writeFile(dir.filePath("riecoin-profiles.json"), QJsonDocument(document).toJson()))
        return QStringLiteral("Profiles could not be saved. The default account was saved.");
    m_savedAccounts = m_accounts; m_savedProfiles = m_profiles; m_savedAssignments = m_assignments; m_savedDefault = m_default;
    m_dirty = false; m_migrated = false;
    qputenv("HORIZON_RIECOIN_PAYOUT_ADDRESS", main->address.toUtf8());
    if (saved) saved();
    notify();
    return {};
}

namespace {
template <class T> const T* find(const QVector<T>& items, const QString& id) {
    for (const auto& item : items) if (item.id == id) return &item;
    return nullptr;
}
}

QProcessEnvironment Store::gpuLaunchEnvironment(const QString& deviceId) const {
    auto environment = QProcessEnvironment::systemEnvironment();
    if (!available()) return environment;
    const auto* base = find(m_savedProfiles, m_savedDefault);
    const auto* p = find(m_savedProfiles, m_savedAssignments.value(deviceId.toLower()));
    if (!p) p = base;
    if (!p || !base) return environment;
    // The device controller reads this variable.
    if (!environment.contains(QStringLiteral("HORIZON_RIECOIN_ENGINE")))
        environment.insert(QStringLiteral("HORIZON_RIECOIN_ENGINE"), p->engine);
    const QString own = QDir(accountFolder(p->account)).filePath(QStringLiteral("riecoin-pool.json"));
    if (m_perCardAccounts && p->account != base->account && QFileInfo(own).isFile())
        environment.insert(QString::fromLatin1(CardAccountMarker), QDir::toNativeSeparators(own));
    return environment;
}

CpuLaunch Store::cpuLaunch(const QString& deviceId) const {
    CpuLaunch launch;
    if (!available()) return launch;
    const auto* base = find(m_savedProfiles, m_savedDefault);
    const auto* p = find(m_savedProfiles, m_savedAssignments.value(deviceId.toLower()));
    if (!p) p = base;
    if (!p || !base) return launch;
    launch.threads = p->cpuThreads;
    const QString own = QDir(accountFolder(p->account)).filePath(QStringLiteral("riecoin-pool.json"));
    if (p->account != base->account && QFileInfo(own).isFile()) launch.poolConfig = own;
    return launch;
}

// ---- The look ------------------------------------------------------------------------
QString formStyle() {
    return dataPanelStyle() + WalletAccountStyle() + QStringLiteral(
        "QLabel#riecoin-form-title{font:600 15px 'Segoe UI';letter-spacing:1px;color:#e8fffb;}"
        "QLabel[vanityRole=step]{font:600 13px 'Segoe UI';color:#e8fffb;} QLabel[vanityRole=status]{color:#e8fffb;}"
        "QLabel[vanityRole=quiet]{font:12px 'Segoe UI';color:#6f9296;}"
        "QLabel[vanityRole=warn]{font:12px 'Segoe UI';color:#ffad4a;}"
        "QLineEdit{font:13px 'Segoe UI';color:#e8fffb;background:#08242d;border:1px solid #286d73;border-radius:7px;padding:7px 9px;min-height:0;}"
        "QLineEdit:focus{border-color:#69efc5;} QLineEdit:disabled{color:#6f9296;border-color:#17434d;}"
        "QComboBox{font:13px 'Segoe UI';color:#e8fffb;background:#08242d;border:1px solid #286d73;border-radius:7px;padding:6px 30px 6px 9px;min-height:0;}"
        "QComboBox:focus{border-color:#69efc5;background:#08242d;} QComboBox:disabled{color:#6f9296;border-color:#17434d;}"
        "QComboBox::drop-down{subcontrol-origin:padding;subcontrol-position:center right;width:26px;border:0;background:transparent;}"
        "QComboBox::down-arrow{image:url(:/frontier/chevron-down.svg);width:11px;height:7px;}"
        "QComboBox QAbstractItemView{background:#061b22;color:#e8fffb;border:1px solid #256573;selection-background-color:#0d4948;selection-color:#ffffff;outline:0;padding:4px;}"
        "QSpinBox{font:13px 'Segoe UI';background:#08242d;color:#e8fffb;border:1px solid #286d73;border-radius:7px;padding:3px 6px;min-height:22px;}"
        "QSpinBox:disabled{color:#6f9296;border-color:#17434d;} QSpinBox QLineEdit{border:0;background:transparent;padding:0;}"
        "QSpinBox::up-button,QSpinBox::down-button{width:18px;background:transparent;border:0;}"
        "QSpinBox::up-arrow{image:url(:/frontier/chevron-up.svg);width:9px;height:6px;}"
        "QSpinBox::down-arrow{image:url(:/frontier/chevron-down.svg);width:9px;height:6px;}"
        "QTableWidget QComboBox{border-color:#17434d;border-radius:6px;padding:3px 26px 3px 8px;margin:3px 6px;}"
        "QScrollArea{border:0;background:transparent;} QScrollBar:vertical{background:#061b22;width:10px;margin:0;}"
        "QScrollBar::handle:vertical{background:#256573;border-radius:5px;min-height:24px;} QScrollBar::add-line,QScrollBar::sub-line{height:0;}"
        "QFrame[formRule=true]{background:#17434d;max-height:1px;min-height:1px;border:0;}");
}
QLabel* formLabel(const QString& text, const char* role) {
    auto* item = new QLabel(text);
    item->setProperty("vanityRole", role);
    item->setWordWrap(qstrcmp(role, "step") != 0);
    if (qstrcmp(role, "caption") == 0) item->setStyleSheet(WalletCaptionStyle());
    else if (qstrcmp(role, "hint") == 0) item->setStyleSheet(WalletHintStyle());
    return item;
}

namespace {
QTableWidgetItem* cell(const QString& text, const char* colour = nullptr) {
    auto* item = new QTableWidgetItem(text);
    item->setFlags(Qt::ItemIsEnabled);
    if (colour) item->setForeground(QColor(colour));
    return item;
}
QFrame* rule() { auto* line = new QFrame; line->setProperty("formRule", true); return line; }
}

ConfigView::ConfigView(std::function<QVector<Device>()> devices, std::function<void()> refreshHardware,
                       QWidget* engineControls, QWidget* labGeometry, QWidget* parent)
    : QWidget(parent), m_devices(std::move(devices)) {
    auto& store = Store::instance();
    setObjectName("riecoin-config-profiles"); setStyleSheet(formStyle());
    auto* outer = new QVBoxLayout(this); outer->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea; scroll->setWidgetResizable(true); scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* page = new QWidget; scroll->setWidget(page); outer->addWidget(scroll);
    auto* layout = new QVBoxLayout(page); layout->setContentsMargins(20, 14, 20, 14); layout->setSpacing(12);

    auto* title = new QLabel("PROFILES AND WORKERS"); title->setObjectName("riecoin-form-title"); layout->addWidget(title);
    layout->addWidget(formLabel("A profile says how a device mines: its pool account and the CPU threads. Give each card and the processor a profile; a change applies the next time that device starts.", "hint"));

    // The workers take the full width (device names are long); the profile shown and what no profile changes sit side by side below.
    m_composer = new QBoxLayout(QBoxLayout::LeftToRight); m_composer->setSpacing(28);
    auto card = [this, layout](const char* name, int stretch) {
        auto* frame = new QFrame; frame->setObjectName(name);
        auto* inner = new QVBoxLayout(frame); inner->setContentsMargins(0, 0, 0, 0); inner->setSpacing(10);
        if (stretch) m_composer->addWidget(frame, stretch); else layout->addWidget(frame);
        return inner;
    };

    // Step 1, the workers: every device of this PC and the profile it uses.
    auto* workers = card("riecoin-config-workers-card", 0);
    auto* workersHeading = new QHBoxLayout; auto* workersTitle = formLabel("1 · Workers", "step"); workersTitle->setMinimumHeight(26);
    workersHeading->addWidget(workersTitle); workersHeading->addStretch();
    auto* rescan = new ChartChip("Refresh hardware", false); rescan->setObjectName("riecoin-config-refresh");
    workersHeading->addWidget(rescan); workers->addLayout(workersHeading);
    m_workers = new QTableWidget; m_workers->setObjectName("riecoin-config-workers"); m_workers->setColumnCount(5);
    m_workers->setHorizontalHeaderLabels({"Device", "Profile", "Engine", "Pool account", "State"});
    m_workers->setEditTriggers(QAbstractItemView::NoEditTriggers); m_workers->setSelectionMode(QAbstractItemView::NoSelection);
    m_workers->setFocusPolicy(Qt::NoFocus); m_workers->setAlternatingRowColors(true); m_workers->verticalHeader()->hide(); m_workers->setShowGrid(false);
    m_workers->verticalHeader()->setDefaultSectionSize(38);
    m_workers->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter); m_workers->horizontalHeader()->setHighlightSections(false);
    m_workers->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_workers->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed); m_workers->setColumnWidth(1, 220);
    m_workers->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Fixed); m_workers->setColumnWidth(4, 150);
    m_workers->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    workers->addWidget(m_workers);
    auto* workerActions = new QHBoxLayout; workerActions->setSpacing(8);
    m_applyAll = new QPushButton; m_applyAll->setObjectName("riecoin-config-apply-all");
    workerActions->addWidget(m_applyAll); workerActions->addStretch(); workers->addLayout(workerActions);

    layout->addWidget(rule());
    layout->addLayout(m_composer);
    // Step 2, the profile shown: its account, its threads.
    auto* editor = card("riecoin-config-profile-card", 3);
    auto* editorHeading = new QHBoxLayout; auto* editorTitle = formLabel("2 · Profile", "step"); editorTitle->setMinimumHeight(26);
    editorHeading->addWidget(editorTitle); editorHeading->addStretch();
    auto* add = new ChartChip("+ New", false); add->setObjectName("riecoin-config-profile-new");
    auto* duplicate = new ChartChip("Duplicate", false); duplicate->setObjectName("riecoin-config-profile-duplicate");
    editorHeading->addWidget(add); editorHeading->addWidget(duplicate); editor->addLayout(editorHeading);
    m_profileGroup = new QButtonGroup(this); m_profileGroup->setExclusive(true);
    m_profileChips = new QHBoxLayout; m_profileChips->setSpacing(6); editor->addLayout(m_profileChips);
    auto* fields = new QGridLayout; fields->setHorizontalSpacing(12); fields->setVerticalSpacing(8); fields->setColumnStretch(1, 1);
    fields->addWidget(formLabel("Name", "caption"), 0, 0);
    m_name = new QLineEdit; m_name->setObjectName("riecoin-config-profile-name"); m_name->setMaxLength(40); fields->addWidget(m_name, 0, 1);
    fields->addWidget(formLabel("Pool account", "caption"), 1, 0);
    m_account = new QComboBox; m_account->setObjectName("riecoin-config-profile-account"); fields->addWidget(m_account, 1, 1);
    m_accountNote = formLabel({}, "quiet"); fields->addWidget(m_accountNote, 2, 1);
    fields->addWidget(formLabel("CPU threads", "caption"), 5, 0);
    m_threadMode = new QButtonGroup(this); m_threadMode->setExclusive(true);
    auto* threads = new QHBoxLayout; threads->setSpacing(6);
    auto* automatic = new ChartChip(QString("Auto · %1").arg(automaticThreads())); automatic->setObjectName("riecoin-config-threads-auto");
    auto* chosen = new ChartChip("Custom"); chosen->setObjectName("riecoin-config-threads-custom");
    m_threadMode->addButton(automatic, 0); m_threadMode->addButton(chosen, 1); threads->addWidget(automatic); threads->addWidget(chosen); threads->addSpacing(8);
    m_threads = new QSpinBox; m_threads->setObjectName("riecoin-config-threads"); m_threads->setRange(1, std::max(1, QThread::idealThreadCount()));
    m_threads->setFixedWidth(80); m_threads->setAccessibleName("CPU threads"); threads->addWidget(m_threads); threads->addStretch();
    fields->addLayout(threads, 5, 1);
    m_threadNote = formLabel({}, "quiet"); fields->addWidget(m_threadNote, 6, 1);
    editor->addLayout(fields);
    auto* profileActions = new QHBoxLayout; profileActions->setSpacing(8);
    m_makeDefault = new QPushButton("Make default"); m_makeDefault->setObjectName("riecoin-config-profile-default");
    m_delete = new QPushButton("Delete profile"); m_delete->setObjectName("riecoin-config-profile-delete");
    m_defaultNote = formLabel({}, "quiet"); m_defaultNote->setWordWrap(true);
    profileActions->addWidget(m_makeDefault); profileActions->addWidget(m_delete); profileActions->addStretch();
    editor->addLayout(profileActions); editor->addWidget(m_defaultNote); editor->addStretch();

    // What no profile changes, said plainly.
    auto* same = card("riecoin-config-global-card", 2);
    auto* sameTitle = formLabel("3 · The same for every device", "step"); sameTitle->setMinimumHeight(26); same->addWidget(sameTitle);
    QStringList global{
        "Sieve geometry, primorial and engine switches belong to this release; they are not settings.",
        "On a CUDA card the deep-sieve depth follows the free memory of that card each time it starts."};
    if (store.perCardAccounts())
        global << "Pool account and CPU threads come from the profile of each device.";
    else
        global << "Pool account: this install's device controller reads one account for all graphics cards, the account of the default profile. The processor follows its own profile.";
    for (const auto& line : global) { auto* statement = formLabel(line, "hint"); statement->setWordWrap(true); same->addWidget(statement); }
    same->addStretch();

    // The one filled button of the page.
    auto* actions = new QHBoxLayout; actions->setSpacing(8);
    m_save = new QPushButton("Save profiles"); m_save->setObjectName("riecoin-config-save"); m_save->setProperty("pgn_primary", true);
    m_revert = new QPushButton("Discard changes"); m_revert->setObjectName("riecoin-config-revert");
    m_status = formLabel({}, "hint"); m_status->setObjectName("riecoin-config-status");
    actions->addWidget(m_save); actions->addWidget(m_revert); actions->addWidget(m_status, 1); layout->addLayout(actions);

    if (engineControls) {
        layout->addWidget(rule());
        layout->addWidget(formLabel("4 · Engine controls", "step"));
        layout->addWidget(formLabel("Start one device from here with the profile it has above. The ON buttons of tab 01 do the same.", "quiet"));
        engineControls->setParent(page); layout->addWidget(engineControls);
    }
    if (labGeometry) {
        layout->addWidget(rule());
        layout->addWidget(formLabel("5 · Closed-proof geometry (development build)", "step"));
        layout->addWidget(formLabel("Used only by the offline closed proof of a development build. The portable release never reads these values.", "quiet"));
        labGeometry->setParent(page); layout->addWidget(labGeometry);
    }
    layout->addStretch();

    connect(rescan, &QPushButton::clicked, this, [this, refreshHardware] { if (refreshHardware) refreshHardware(); rebuildWorkers(true); });
    connect(add, &QPushButton::clicked, this, [this] { m_selected = Store::instance().newProfile(); rebuildProfiles(); updateActions(); });
    connect(duplicate, &QPushButton::clicked, this, [this] { m_selected = Store::instance().newProfile(m_selected); rebuildProfiles(); updateActions(); });
    connect(m_profileGroup, &QButtonGroup::buttonClicked, this, [this](QAbstractButton* button) { m_selected = button->property("profile").toString(); showProfile(); updateActions(); });
    connect(m_name, &QLineEdit::textEdited, this, [this](const QString& value) { if (auto* p = current()) { p->name = value; m_filling = true; Store::instance().touch(); m_filling = false; } });
    connect(m_account, &QComboBox::activated, this, [this] { if (auto* p = current()) { p->account = m_account->currentData().toString(); Store::instance().touch(); } });
    connect(m_threadMode, &QButtonGroup::idClicked, this, [this](int id) { if (auto* p = current()) { p->cpuThreads = id ? m_threads->value() : 0; Store::instance().touch(); } });
    connect(m_threads, qOverload<int>(&QSpinBox::valueChanged), this, [this](int value) { if (m_filling) return; if (auto* p = current()) { p->cpuThreads = value; Store::instance().touch(); } });
    connect(m_makeDefault, &QPushButton::clicked, this, [this] { Store::instance().setDefaultProfile(m_selected); Store::instance().touch(); });
    connect(m_delete, &QPushButton::clicked, this, [this] {
        QString why; const QString doomed = m_selected;
        if (!Store::instance().removeProfile(doomed, &why)) { m_status->setStyleSheet(WalletHintStyle() + "color:#ffad4a;"); m_status->setText(why); }
    });
    connect(m_applyAll, &QPushButton::clicked, this, [this] {
        auto& s = Store::instance();
        for (const auto& d : m_shown) { if (m_selected == s.defaultProfile()) s.assignments().remove(d.id.toLower()); else s.assignments().insert(d.id.toLower(), m_selected); }
        s.touch();
    });
    connect(m_save, &QPushButton::clicked, this, [this] {
        const QString error = Store::instance().save();
        m_status->setStyleSheet(WalletHintStyle() + (error.isEmpty() ? "" : "color:#ffad4a;"));
        m_status->setText(error.isEmpty() ? "Saved · each device uses its profile at its next start. Use the ON buttons in MINING." : error);
    });
    connect(m_revert, &QPushButton::clicked, this, [this] { Store::instance().revert(); });
    store.subscribe(this, [this] { rebuildProfiles(!m_filling); rebuildWorkers(true); updateActions(); });
    auto* timer = new QTimer(this); timer->setInterval(1000);
    connect(timer, &QTimer::timeout, this, [this] { if (isVisible()) rebuildWorkers(false); });
    timer->start();
    m_selected = store.defaultProfile();
    rebuildProfiles(); rebuildWorkers(true); updateActions();
}

Profile* ConfigView::current() {
    for (auto& p : Store::instance().profiles()) if (p.id == m_selected) return &p;
    return nullptr;
}

namespace {
// Rebuilding rows or profile chips deletes widgets; when one of them held the focus, Qt hands it to the next field and the
// scroll area jumps there (the window then opens scrolled to section 4). Keep the reader where they were.
class KeepScroll {
public:
    explicit KeepScroll(QWidget* view) : m_area(view->findChild<QScrollArea*>(QString(), Qt::FindDirectChildrenOnly)),
        m_value(m_area ? m_area->verticalScrollBar()->value() : 0) {}
    ~KeepScroll() {
        if (!m_area) return;
        m_area->verticalScrollBar()->setValue(m_value);
        QPointer<QScrollArea> area = m_area; const int value = m_value;
        QTimer::singleShot(0, m_area, [area, value] { if (area) area->verticalScrollBar()->setValue(value); });
    }
private:
    QScrollArea* m_area; int m_value;
};
} // namespace

void ConfigView::rebuildProfiles(bool fields) {
    const KeepScroll keep(this);
    auto& store = Store::instance();
    if (!store.profile(m_selected)) m_selected = store.defaultProfile();
    for (auto* button : m_profileGroup->buttons()) { m_profileGroup->removeButton(button); button->deleteLater(); }
    while (auto* item = m_profileChips->takeAt(0)) delete item;
    for (const auto& p : store.profiles()) {
        auto* chip = new ChartChip(p.name.isEmpty() ? QStringLiteral("(no name)") : p.name + (p.id == store.defaultProfile() ? QStringLiteral(" (default)") : QString{}));
        chip->setProperty("profile", p.id); chip->setChecked(p.id == m_selected);
        m_profileGroup->addButton(chip); m_profileChips->addWidget(chip);
    }
    m_profileChips->addStretch();
    if (fields) showProfile(); // not while the name is being typed
}

void ConfigView::showProfile() {
    auto& store = Store::instance();
    const auto* p = store.profile(m_selected);
    const bool usable = p && store.available() && store.loadError().isEmpty();
    const bool outer = m_filling;
    m_filling = true;
    for (QWidget* w : {static_cast<QWidget*>(m_name), static_cast<QWidget*>(m_account), static_cast<QWidget*>(m_threads)}) w->setEnabled(usable);
    for (auto* b : m_threadMode->buttons()) b->setEnabled(usable);
    if (p) {
        if (m_name->text() != p->name) m_name->setText(p->name);
        { const QSignalBlocker block(m_account); m_account->clear();
          for (const auto& a : store.accounts()) m_account->addItem(QStringLiteral("%1 · %2:%3").arg(a.name, a.host, a.port), a.id);
          m_account->setCurrentIndex(m_account->findData(p->account)); }
        const auto* a = store.account(p->account);
        m_accountNote->setProperty("vanityRole", a && a->miningEnabled() ? "quiet" : "warn"); m_accountNote->style()->unpolish(m_accountNote); m_accountNote->style()->polish(m_accountNote);
        m_accountNote->setText(!a ? QString{} : a->miningEnabled()
            ? QStringLiteral("Login %1 · paid to %2. Accounts are edited in tab 03 · POOL.").arg(a->username, a->address.size() > 22 ? a->address.left(12) + QStringLiteral("…") + a->address.right(6) : a->address)
            : QStringLiteral("This account has no payout address or no login yet: complete it in tab 03 · POOL before mining."));
        m_threadMode->button(p->cpuThreads > 0 ? 1 : 0)->setChecked(true);
        m_threads->setValue(p->cpuThreads > 0 ? std::min(p->cpuThreads, m_threads->maximum()) : automaticThreads());
        m_threads->setEnabled(usable && p->cpuThreads > 0);
        m_threadNote->setText(QStringLiteral("Processor only: the threads the CPU engine starts with, out of %1 logical processors.").arg(QThread::idealThreadCount()));
    }
    m_filling = outer;
}

void ConfigView::updateActions() {
    auto& store = Store::instance();
    const bool usable = store.available() && store.loadError().isEmpty();
    const auto* p = store.profile(m_selected);
    m_save->setEnabled(usable && (store.dirty() || store.migrated()));
    m_revert->setEnabled(usable && store.dirty());
    m_makeDefault->setEnabled(usable && p && p->id != store.defaultProfile());
    m_delete->setEnabled(usable && p && p->id != store.defaultProfile());
    m_applyAll->setEnabled(usable && p && !m_shown.isEmpty());
    m_applyAll->setText(QStringLiteral("Use \"%1\" for every device").arg(p ? p->name : QString{}));
    m_defaultNote->setText(p && p->id == store.defaultProfile()
        ? "The default profile is used by every device without a profile of its own, and by the launcher and the command line."
        : QString{});
    if (!store.available()) { m_status->setStyleSheet(WalletHintStyle() + "color:#ffad4a;"); m_status->setText("Portable profile unavailable"); }
    else if (!store.loadError().isEmpty()) { m_status->setStyleSheet(WalletHintStyle() + "color:#ffad4a;"); m_status->setText(store.loadError()); }
    else if (store.dirty()) { m_status->setStyleSheet(WalletHintStyle()); m_status->setText("Unsaved changes. Running devices keep what they started with."); }
    else if (store.migrated()) { m_status->setStyleSheet(WalletHintStyle()); m_status->setText("Your earlier pool account and engine choice are shown as the Default profile. Nothing changes until you save."); }
    else if (m_status->text().startsWith("Unsaved") || m_status->text().startsWith("Your earlier")) m_status->clear();
}

void ConfigView::rebuildWorkers(bool force) {
    auto& store = Store::instance();
    const auto devices = m_devices ? m_devices() : QVector<Device>{};
    QString signature;
    for (const auto& d : devices) signature += d.id + '|' + d.name + '|' + QString::number(d.running) + QString::number(d.bound) + ';';
    if (!force && signature == m_shownSignature) return;
    if (QApplication::activePopupWidget()) return; // a profile list is open: do not pull it from under the pointer
    m_shownSignature = signature; m_shown = devices;
    const KeepScroll keep(this);
    const auto* base = store.profile(store.defaultProfile());
    m_workers->setRowCount(0);
    m_workers->setRowCount(devices.isEmpty() ? 1 : devices.size());
    m_workers->setFixedHeight(m_workers->horizontalHeader()->sizeHint().height() + 38 * std::clamp<int>(m_workers->rowCount(), 2, 8) + 6);
    if (devices.isEmpty()) {
        m_workers->setSpan(0, 0, 1, 5);
        m_workers->setItem(0, 0, cell("No graphics card or processor is listed yet. Use Refresh hardware.", "#6f9296"));
        return;
    }
    const bool usable = store.available() && store.loadError().isEmpty();
    for (int row = 0; row < devices.size(); ++row) {
        const auto& d = devices[row];
        const auto* p = store.profileOf(d.id);
        const auto* a = p ? store.account(p->account) : nullptr;
        auto* name = cell(d.name.isEmpty() ? d.id : d.name); name->setToolTip(d.id);
        m_workers->setItem(row, 0, name);
        auto* choice = new QComboBox; choice->setEnabled(usable);
        choice->addItem(QStringLiteral("Default · %1").arg(base ? base->name : QString{}), QString{});
        for (const auto& candidate : store.profiles()) if (candidate.id != store.defaultProfile()) choice->addItem(candidate.name, candidate.id);
        choice->setCurrentIndex(std::max(0, choice->findData(store.assignments().value(d.id.toLower()))));
        const QString id = d.id.toLower();
        connect(choice, &QComboBox::activated, this, [choice, id] {
            auto& s = Store::instance(); const QString chosen = choice->currentData().toString();
            if (chosen.isEmpty()) s.assignments().remove(id); else s.assignments().insert(id, chosen);
            // Later: this list is rebuilt by the change it announces.
            QTimer::singleShot(0, qApp, [] { Store::instance().touch(); });
        });
        m_workers->setCellWidget(row, 1, choice);
        if (d.cpu) {
            m_workers->setItem(row, 2, cell(p && p->cpuThreads > 0 ? QStringLiteral("Native CPU · %1 threads").arg(std::min(p->cpuThreads, QThread::idealThreadCount()))
                                                                   : QStringLiteral("Native CPU · auto (%1 threads)").arg(automaticThreads())));
        } else if (!d.bound) {
            m_workers->setItem(row, 2, cell("No engine for this card", "#ffad4a"));
        } else {
            m_workers->setItem(row, 2, cell("CUDA"));
        }
        const auto* mainAccount = base ? store.account(base->account) : nullptr;
        if (!a) m_workers->setItem(row, 3, cell("—"));
        else if (!d.cpu && !store.perCardAccounts() && mainAccount && a->id != mainAccount->id) {
            auto* item = cell(QStringLiteral("%1 (default account: one for all cards)").arg(mainAccount->name), "#ffad4a");
            item->setToolTip("This install's device controller reads one pool account for all graphics cards.");
            m_workers->setItem(row, 3, item);
        } else m_workers->setItem(row, 3, a->miningEnabled() ? cell(QStringLiteral("%1 · %2").arg(a->name, a->username)) : cell(a->name + QStringLiteral(" · incomplete"), "#ffad4a"));
        m_workers->setItem(row, 4, d.running ? cell(store.dirty() ? "Mining · next start" : "Mining", "#69efc5") : cell("Stopped", "#9fc4c4"));
    }
    // QA only (off-screen checks): HORIZON_RIECOIN_PROFILES_QA=demo,save,dump,bottom. "demo" adds an example account and
    // profile and gives it to the first device; "save" presses Save; "dump" writes what each device would start with.
    if (const auto qa = qEnvironmentVariable("HORIZON_RIECOIN_PROFILES_QA"); !qa.isEmpty()) QTimer::singleShot(5000, this, [this, qa] {
        auto& s = Store::instance();
        for (const auto& action : qa.split(',')) {
            const auto devices = m_devices ? m_devices() : QVector<Device>{};
            if (action == QLatin1String("demo") && s.profiles().size() == 1 && !s.accounts().isEmpty()) {
                const QString account = s.newAccount(s.accounts().first().id);
                for (auto& a : s.accounts()) if (a.id == account) { a.name = "Second rig"; a.username = a.username + "-2"; }
                const QString profile = s.newProfile(s.defaultProfile());
                for (auto& p : s.profiles()) if (p.id == profile) { p.name = "Second rig"; p.account = account; p.cpuThreads = 4; }
                if (!devices.isEmpty()) s.assignments()[devices.first().id.toLower()] = profile;
                if (devices.size() > 1) s.assignments()[devices.last().id.toLower()] = profile;
                m_selected = profile; s.touch(); rebuildProfiles(); rebuildWorkers(true); updateActions();
            } else if (action == QLatin1String("save")) m_save->click();
            else if (action == QLatin1String("bottom")) QTimer::singleShot(300, this, [this] { for (auto* area : findChildren<QScrollArea*>()) area->verticalScrollBar()->setValue(area->verticalScrollBar()->maximum()); });
            else if (action == QLatin1String("dump")) {
                QFile out(QDir(qEnvironmentVariable("HORIZON_RELEASE_DATA")).filePath("qa-launch.txt"));
                if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) continue;
                for (const auto& d : devices) {
                    const auto env = s.gpuLaunchEnvironment(d.id); const auto cpu = s.cpuLaunch(d.id);
                    out.write(QStringLiteral("%1 | %2 | cpu=%3 | HORIZON_RIECOIN_ENGINE=%4 | HORIZON_RIECOIN_CARD_POOL_CONFIG=%5 | cpu --config=%6 | cpu --threads=%7\n")
                        .arg(d.id, d.name).arg(d.cpu).arg(env.value("HORIZON_RIECOIN_ENGINE"), env.value("HORIZON_RIECOIN_CARD_POOL_CONFIG"), cpu.poolConfig).arg(cpu.threads).toUtf8());
                }
                out.write(("status: " + m_status->text() + "\n").toUtf8());
            }
        }
    });
}

void ConfigView::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (!m_composer) return;
    const bool compact = width() < 900;
    m_composer->setDirection(compact ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    m_composer->setStretch(0, compact ? 0 : 3); m_composer->setStretch(1, compact ? 0 : 2);
}
void ConfigView::showEvent(QShowEvent* event) { QWidget::showEvent(event); rebuildWorkers(true); }

} // namespace riecoin_profiles
