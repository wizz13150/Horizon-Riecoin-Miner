#pragma once
// Tab 03 · POOL. The pool accounts of Horizon Riecoin: where the devices mine
// and who is paid. Profiles (tab 02) point to these accounts. The store in
// riecoin_config_profiles.h keeps them and still writes the default account to
// settings.json, riecoin-pool.json and riecoin-account.conf as before.
#include <QString>
#include <QWidget>

class QBoxLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

namespace riecoin_profiles {

class PoolView final : public QWidget {
public:
    explicit PoolView(QWidget* parent = nullptr);
protected:
    void resizeEvent(QResizeEvent*) override;
private:
    void rebuild();
    void showAccount();
    void updateActions();
    QString m_selected;
    QBoxLayout* m_composer{};
    QTableWidget* m_accounts{};
    QLineEdit *m_name{}, *m_host{}, *m_port{}, *m_address{}, *m_worker{}, *m_password{};
    QLabel *m_status{}, *m_usedBy{};
    QPushButton *m_save{}, *m_revert{}, *m_delete{}, *m_reveal{};
    bool m_filling{false};
};

} // namespace riecoin_profiles
