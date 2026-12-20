#pragma once
// Tab 04 · RIECOIN SCIENCE, the Tuple Lens.
//
// The idea is PGN Horizon's Number Lens (tab 03 there): particular, sometimes
// new, views on the numbers the miner found, each with its reading, its caveats
// and, where one can be computed, a null model to compare with. PGN's page is a
// web document (assets/number-lens.html); Horizon Riecoin has no web engine, so
// its structure and palette are ported here to widgets: the view bar, the pane
// (eyebrow, title, lead), the plate with its tools, the facts aside, the three
// reading boxes, the start page with its tool cards and its distance-from-chance
// board, the exports.
//
// The science tab that existed before is kept whole as the last view.
#include <QWidget>
#include <memory>

class RiecoinLensView final : public QWidget {
public:
    // indexPath: the science tab's own disposable index. networkDir: where network mode keeps the chain's headers
    // (the private profile, not the cache). journal: the existing science workspace.
    RiecoinLensView(const QString& indexPath, const QString& networkDir, QWidget* journal, QWidget* parent = nullptr);
    ~RiecoinLensView() override;
protected:
    void showEvent(QShowEvent*) override;
    void hideEvent(QHideEvent*) override;
private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
