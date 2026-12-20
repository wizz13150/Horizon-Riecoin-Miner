#pragma once
// Tab 02 · CONFIG. Profiles and workers of Horizon Riecoin.
//
// A pool ACCOUNT says where a device mines and who is paid (tab 03 edits them).
// A PROFILE says how a device mines: one account and the CPU threads.
// A WORKER is one device of this PC with the profile it was given.
//
// Everything is kept in <profile folder>/riecoin-profiles.json. The default
// profile is also written to the files every earlier version reads
// (settings.json, riecoin-pool.json, riecoin-account.conf), with the same keys,
// so the launcher, the device controller and the command line keep working.
#include <QHash>
#include <QJsonObject>
#include <QProcessEnvironment>
#include <QString>
#include <QVector>
#include <QWidget>

#include <functional>

class QBoxLayout;
class QButtonGroup;
class QComboBox;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace riecoin_profiles {

struct Account {
    QString id, name, host, port, address, username, password;
    // The same rule as riecoin-pool.json "network_mining_enabled" in earlier versions.
    bool miningEnabled() const { return !address.isEmpty() && !username.isEmpty(); }
};
struct Profile {
    QString id, name, account;
    QString engine{QStringLiteral("auto")}; // auto | cuda: graphics cards mine with CUDA
    int cpuThreads{0};                      // 0 = automatic: half the logical processors, as before
};
struct Device {
    QString id, name;
    bool cpu{false}, running{false}, bound{true};
};
struct CpuLaunch {
    QString poolConfig; // empty: keep HORIZON_RIECOIN_POOL_CONFIG
    int threads{0};     // 0: automatic
};

// One store for the window: the two tabs edit the same working copy and the
// launch code reads the saved one.
class Store final {
public:
    static Store& instance();

    bool available() const { return !m_directory.isEmpty(); }
    QString loadError() const { return m_loadError; }
    bool migrated() const { return m_migrated; }   // no profile file yet: built from the earlier settings
    bool dirty() const { return m_dirty; }
    // What the installed device controller can do (read from the controller itself).
    bool perCardAccounts() const { return m_perCardAccounts; }

    // Working copy (what the tabs show).
    QVector<Account>& accounts() { return m_accounts; }
    QVector<Profile>& profiles() { return m_profiles; }
    QHash<QString, QString>& assignments() { return m_assignments; }
    QString defaultProfile() const { return m_default; }
    void setDefaultProfile(const QString& id) { m_default = id; }
    const Account* account(const QString& id) const;
    const Profile* profile(const QString& id) const;
    const Profile* profileOf(const QString& deviceId) const; // assigned, else the default profile
    QString newAccount(const QString& copyOf = {});
    QString newProfile(const QString& copyOf = {});
    bool removeAccount(const QString& id, QString* why);
    bool removeProfile(const QString& id, QString* why);
    void touch();                 // the working copy changed
    QString save();               // empty on success, else what went wrong (nothing half-written is kept)
    void revert();                // back to what is on disk

    // What the launch code uses: always the SAVED state, never unsaved edits.
    QProcessEnvironment gpuLaunchEnvironment(const QString& deviceId) const;
    CpuLaunch cpuLaunch(const QString& deviceId) const;

    void subscribe(QObject* owner, std::function<void()> listener);
    std::function<void()> saved; // the window refreshes its engine availability

private:
    Store();
    void load();
    void notify();
    QString accountFolder(const QString& id) const;
    QString m_directory, m_loadError, m_default;
    bool m_migrated{false}, m_dirty{false}, m_perCardAccounts{false};
    QVector<Account> m_accounts, m_savedAccounts;
    QVector<Profile> m_profiles, m_savedProfiles;
    QHash<QString, QString> m_assignments, m_savedAssignments;
    QString m_savedDefault;
    struct Listener { QObject* owner; std::function<void()> call; };
    QVector<Listener> m_listeners;
};

// The look of tabs 02 and 03: PGN Horizon's vanity page (pgn_panel_style.h, pgn_wallet_style.h).
QString formStyle();
QLabel* formLabel(const QString& text, const char* role);

// Tab 02. `devices` lists the cards and the processor the window knows;
// `refreshHardware` rescans them; `advanced` is the window's own engine row
// (and, outside the portable release, the lab geometry form).
class ConfigView final : public QWidget {
public:
    ConfigView(std::function<QVector<Device>()> devices, std::function<void()> refreshHardware,
               QWidget* engineControls, QWidget* labGeometry, QWidget* parent = nullptr);
protected:
    void resizeEvent(QResizeEvent*) override;
    void showEvent(QShowEvent*) override;
private:
    void rebuildProfiles(bool fields = true);
    void showProfile();
    void rebuildWorkers(bool force);
    void updateActions();
    Profile* current();
    std::function<QVector<Device>()> m_devices;
    QVector<Device> m_shown;
    QString m_shownSignature, m_selected;
    QBoxLayout* m_composer{};
    QTableWidget* m_workers{};
    QHBoxLayout* m_profileChips{};
    QButtonGroup* m_profileGroup{};
    QLineEdit* m_name{};
    QComboBox* m_account{};
    QButtonGroup* m_threadMode{};
    QSpinBox* m_threads{};
    QLabel *m_threadNote{}, *m_accountNote{}, *m_status{}, *m_defaultNote{};
    QPushButton *m_save{}, *m_revert{}, *m_delete{}, *m_makeDefault{}, *m_applyAll{};
    bool m_filling{false};
};

} // namespace riecoin_profiles
