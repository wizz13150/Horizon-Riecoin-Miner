#pragma once
#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRunnable>
#include <QThreadPool>
#include <atomic>
#include <functional>
#include <memory>

// Availability is advisory. The launch path MUST still revalidate both full
// hashes and credentials. All filesystem work here runs outside the GUI thread.
class RiecoinAvailability {
    struct Entry { qint64 size{}, modified{}; QString expected; bool valid{}; };
    struct State {
        std::atomic_bool pending{false}, ready{false};
        QHash<QString, Entry> hashes; // one outstanding worker owns this cache
        quint64 hashReads{};
    };
    std::shared_ptr<State> m_state{std::make_shared<State>()};
    qint64 m_nextCheck{};
public:
    using CheckHash = std::function<bool(const QString&, const QString&)>;
    using Probe = std::function<bool(const CheckHash&)>;
    bool ready() const { return m_state->ready.load(); }
    bool pending() const { return m_state->pending.load(); }
    // A periodic advisory refresh must not disable an already qualified
    // start button. The launch path still rechecks the complete identities.
    bool canAttemptStart(bool hasDevice) const { return hasDevice && ready(); }
    quint64 completedHashReads() const { return pending() ? 0 : m_state->hashReads; }
    void refresh(Probe probe, qint64 now) {
        if (now < m_nextCheck || m_state->pending.exchange(true)) return;
        m_nextCheck = now + 5000;
        auto state = m_state;
        QThreadPool::globalInstance()->start(QRunnable::create([state, probe = std::move(probe)] {
            const CheckHash check = [state](const QString& path, const QString& expected) {
                const QFileInfo info(path);
                if (!info.isFile() || !info.isExecutable() || info.size() <= 0 || info.size() > 64 * 1024 * 1024)
                    return false;
                const auto modified = info.lastModified().toMSecsSinceEpoch();
                const auto old = state->hashes.constFind(path);
                if (old != state->hashes.cend() && old->size == info.size() &&
                    old->modified == modified && old->expected == expected) return old->valid;
                QFile file(path);
                QCryptographicHash hash(QCryptographicHash::Sha256);
                ++state->hashReads;
                const bool valid = file.open(QIODevice::ReadOnly) && hash.addData(&file) &&
                    QString::fromLatin1(hash.result().toHex()).compare(expected, Qt::CaseInsensitive) == 0;
                state->hashes[path] = {info.size(), modified, expected, valid};
                return valid;
            };
            bool ready = false;
            try { ready = probe(check); } catch (...) { /* fail closed */ }
            state->ready.store(ready);
            state->pending.store(false);
        }));
    }
};
