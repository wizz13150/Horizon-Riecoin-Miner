#pragma once

#include "riecoin_result_archive.h"
#include <array>
#include <memory>

struct sqlite3;

namespace riecoin_archive {

enum class DensityAxis { DiscoverySequence, RecordedUtc };
struct DensityRect {
    qint64 left{}, right{1}; // integer half-open bounds
    int bottom{}, top{1};
    bool contains(qint64 x, int bits) const { return x >= left && x < right && bits >= bottom && bits < top; }
};
struct DensityQuery {
    quint64 token{};
    bool active{false}, fit{true}, currentSession{false};
    QString gpu;
    DensityAxis axis{DensityAxis::DiscoverySequence};
    DensityRect viewport;
    int columns{80}, rows{36};
    bool pick{false};
    DensityRect pickArea;
    qint64 pickBefore{};
    QString selectedId;
};
// A rendering budget, never a device allowlist. Additional identities retain
// exact counts and fully identified, paginated records in the same SQL index.
inline constexpr int DENSITY_DEVICE_LEGEND = 8;
inline constexpr int DENSITY_CLASS_COUNT = 5; // Q5/Q6/Q7, qualified scientific Q8/Q9
struct DensityDevice { QString identity, sourceId, kind, name, color; };
struct DensityBin {
    std::array<qint64, (DENSITY_DEVICE_LEGEND + 1) * DENSITY_CLASS_COUNT> counts{};
    qint64 singleSequence{}, singleX{};
    int singleBits{};
    QString singleDevice;
    qint64 total() const;
};
struct DensityFrame {
    quint64 token{};
    quint64 snapshotRevision{}; // Actual rebuild identity, independent of the UI request token.
    DensityAxis axis{DensityAxis::DiscoverySequence};
    DensityRect viewport;
    int columns{}, rows{};
    QVector<DensityBin> bins;
    QVector<DensityDevice> devices;
    bool additionalDevices{};
    bool complete{}, coordinateIndexPending{}, sourceHistoryPending{}, newerData{};
    qint64 recordWatermark{}, visited{}, matched{}, knownUtc{}, missingUtc{}, unclassified{};
    qint64 lastQueryVmSteps{}, maxQueryVmSteps{}; // query-cost evidence, not mining work
    qint64 pickTotal{};
    bool pickComplete{}, pickHasOlder{};
    QVector<Row> pickRows;
    QString selectedId;
    Row selected;
    bool selectedFound{}, selectedInside{};
    QString error;
};

// Exact integer bin edges. No floating-point boundary classification.
qint64 densityEdge(qint64 low, qint64 high, int edge, int bins);
int densityBin(qint64 value, qint64 low, qint64 high, int bins);
DensityRect densityCell(const DensityFrame& frame, int column, int row);
QPair<int, int> densityCellAt(const DensityFrame& frame, double xFraction, double yFraction);
int candidateBitLength(QString hex);
bool explicitUtcMilliseconds(const QString& text, qint64* milliseconds);

// Worker-only compact SQL coordinate index and incremental fixed-size bin scans.
// Each call visits at most 2048 coordinate rows; no corpus-sized object collection.
class DensityIndex final {
public:
    explicit DensityIndex(sqlite3* db);
    ~DensityIndex();
    bool syncStep();
    DensityFrame step(int slot, const DensityQuery& query);
private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace riecoin_archive
