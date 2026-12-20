#pragma once

#include "riecoin_vanity.h"
#include "riecoin_vanity_cuda.h"
#include "pgn_vanity_batch.h"

#include <QDateTime>
#include <QSet>
#include <QWidget>
#include <future>
#include <memory>
#include <vector>

class QBoxLayout;
class QButtonGroup;
class QCheckBox;
class QFrame;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QTimer;
namespace pgn::ui { class VanityDevicePicker; }

// Tab 06 of Horizon Riecoin: PGN Horizon's Vanity page (same widgets, styles and
// layout, see pgn_*.h) driving the Riecoin ric1p search (riecoin_vanity.h).
// Keys stay in locked memory until the owner exports them; nothing is saved automatically.
class RiecoinVanityWorkspace final : public QWidget {
public:
    explicit RiecoinVanityWorkspace(QWidget* parent = nullptr);
    ~RiecoinVanityWorkspace() override;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    struct Entry {
        QString id, prefix, suffix, origin;
        QDateTime created;
        bool exported{false};
        std::unique_ptr<riecoin::vanity::KeyMaterial> key;
    };
    struct Discovery { std::vector<riecoin::vanity::CudaDevice> devices; QString error; };

    QString patternPrefix() const;
    QString patternSuffix() const;
    void patternInputChanged();
    void updatePreview();
    void showPatternReady();
    void showFound();
    void showProgress(quint64 tried, double rate, qint64 ms);
    void busy(bool on);
    void arrangeResults();
    void updateKeyActions();
    void loadResults();
    void begin();
    bool startItem();
    void poll();
    void endBatch();
    void addEntry(std::unique_ptr<riecoin::vanity::KeyMaterial> key, const QString& origin);
    std::vector<Entry*> selectedEntries();
    void exportSelected();
    void copySelected();
    void verifyBackupFile();
    void removeSelected();
    bool mayDiscard(const std::vector<Entry*>& entries);
    bool cudaSelected() const;

    riecoin::vanity::Search m_search;
    pgn::ui::VanityBatch batch_;
    std::uint64_t item_{};
    std::vector<std::unique_ptr<Entry>> entries_;
    QSet<QString> checked_;
    std::future<Discovery> discovery_;
    bool discovering_{false}, busy_{false}, cancelled_{false}, patternReady_{false};
    double lastRate_{}, searchDifficulty_{1};
    int patternBits_{};

    QLineEdit *prefix_{}, *suffix_{};
    QButtonGroup *patternModes_{}, *countChoices_{}, *keyTypes_{};
    QLabel *patternFeedback_{}, *patternJoin_{}, *preview_{}, *state_{}, *batchCount_{}, *stats_{}, *saved_{}, *empty_{};
    QFrame* patternField_{};
    pgn::ui::VanityDevicePicker* devicePicker_{};
    struct Device { QString id; bool gpu; QCheckBox* box; };
    std::vector<Device> devices_;
    QSpinBox* count_{};
    QPushButton *generate_{}, *cancel_{}, *export_{}, *copy_{}, *verifyFile_{}, *remove_{};
    QProgressBar* chance_{};
    QTableWidget* results_{};
    QBoxLayout *composer_{}, *keyActions_{};
    QTimer* timer_{};
};
