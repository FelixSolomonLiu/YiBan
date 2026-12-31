// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "sync_config.h"
#include <QSet>
#include <QString>
#include <QStringList>
#include <cstdint>
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>

namespace yiban {

enum class SubtitleSourceKind { Audio, WebTrack, WebDom, LocalTrack, LocalPredecode, ControlledLive };
enum class SubtitleClockKind { MonotonicSample, MediaPts, DomOrder };
enum class SubtitleStage { Begin = 0, Draft = 1, Final = 2, Refined = 3, Clear = 4 };

struct SubtitleEvent {
    uint64_t sessionId = 1;
    QString sourceId;
    QString mediaId;
    uint64_t epoch = 1;
    uint64_t unitId = 0;
    uint64_t revision = 0;
    SubtitleStage stage = SubtitleStage::Draft;
    SubtitleSourceKind sourceKind = SubtitleSourceKind::Audio;
    SubtitleClockKind clockKind = SubtitleClockKind::MonotonicSample;
    qint64 startMs = 0;
    std::optional<qint64> endMs;
    std::optional<qint64> captureMonoMs;
    qint64 readyMonoMs = 0;
    QString sourceText;
    QString translatedText;
    uint64_t historyRevision = 0;
    uint64_t settingsRev = 0;
};

struct DisplayState {
    bool hasPrimary = false;
    bool primaryWaiting = false;
    bool primaryProvisional = false;
    bool primarySynced = false;
    uint64_t primaryUnitId = 0;
    uint64_t primaryRevision = 0;
    SubtitleStage primaryStage = SubtitleStage::Clear;
    SubtitleSourceKind primarySourceKind = SubtitleSourceKind::Audio;
    QString primarySourceId;
    QString primaryMediaId;
    uint64_t primaryEpoch = 0;
    QString primaryEn;
    QString primaryZh;
    qint64 primaryStartMs = 0;
    std::optional<qint64> primaryEndMs;

    bool hasPrevious = false;
    uint64_t prevUnitId = 0;
    uint64_t prevRevision = 0;
    SubtitleStage prevStage = SubtitleStage::Clear;
    QString prevEn;
    QString prevZh;
    qint64 prevEnteredMonoMs = 0;

    QString statusText;
    QString badgeText;
};

enum class HistoryOp { None, Insert, Update };

struct IngestResult {
    bool accepted = false;
    bool displayChanged = false;
    HistoryOp historyOp = HistoryOp::None;
    uint64_t historyUnitId = 0;
    uint64_t historyEventRev = 0;
    QString historyEn;
    QString historyZh;
    qint64 historyStartMs = 0;
    std::optional<qint64> historyEndMs;
    QString rejectReason;
};

// Tracks key semantic tokens (negations, digits/time/money/percent) across consecutive drafts
// so uncertain flips (e.g., "nine" -> "night" or missing "not"/"without") require N confirmations.
class KeyTokenGuard {
    struct Entry {
        std::unordered_map<std::string, int> tokenStreaks;
        QString safeEn;
        QString safeZh;
    };
    std::unordered_map<uint64_t, Entry> states;
public:
    static QStringList tokens(const QString& en);
    static QString signature(const QString& en);
    static bool hasSensitiveToken(const QString& en);
    // Returns true if the draft may be displayed as-is; false if held back / replaced with safe prior.
    bool filterDraft(uint64_t unitId, int requiredConfirmations, const QString& en, const QString& zh,
                     QString& outEn, QString& outZh);
    void clearUnit(uint64_t unitId);
    void reset();
};

// Single authoritative subtitle ordering, late-arrival rejection, timeline selection, and history guard.
class SubtitleStateMachine {
    struct CachedCue {
        SubtitleEvent ev;
    };
    uint64_t sessionId = 1;
    QString activeSourceId;
    QString activeMediaId;
    uint64_t activeEpoch = 1;
    uint64_t historyRevision = 1;
    bool finalOnly = false;
    bool twoLine = true;
    int previousHoldMs = 2000;
    bool bilingual = true;
    int offsetMs = 0;
    bool timelineMode = false;
    bool paused = false;
    qint64 pausedMonoMs = 0;
    qint64 lastPresentationMs = 0;
    double playbackRate = 1.0;

    DisplayState state;
    // Per-unit highest accepted stage/revision to reject late drafts/reordered revisions.
    struct AcceptedMeta { SubtitleStage stage = SubtitleStage::Begin; uint64_t revision = 0; bool emittedHistory = false; uint64_t historyRev = 0; };
    std::unordered_map<uint64_t, AcceptedMeta> accepted;
    std::map<uint64_t, CachedCue> timelineCues;
    QSet<uint64_t> deletedHistoryUnits;
    static constexpr size_t maxTimelineCues = 512;

    void promotePrimaryToPrevious(qint64 nowMonoMs);
    bool isHistoryAllowed(uint64_t unitId, uint64_t eventHistoryRev) const;
    void pruneAccepted();

public:
    explicit SubtitleStateMachine(uint64_t initialSessionId = 1);
    void resetSession(uint64_t newSessionId);
    void bindSource(const QString& sourceId, const QString& mediaId, bool newEpoch = true);
    uint64_t advanceEpoch(bool clearDisplay = true);
    void applyConfig(const SyncConfig& cfg);
    void setPaused(bool isPaused, qint64 nowMonoMs);
    void setPlaybackRate(double rate);

    // Notify history clear/delete so late final/refined events never resurrect erased entries.
    uint64_t markHistoryCleared();
    void markHistoryUnitDeleted(uint64_t unitId);

    // Main ingest gate for live audio, web cues, local tracks, and controlled live streams.
    IngestResult ingest(const SubtitleEvent& ev, qint64 nowMonoMs);

    // Timeline playback selection: queryMs = presentationMs - offsetMs, matching [startMs, endMs).
    bool selectAtClock(qint64 presentationMs, bool playing, qint64 nowMonoMs, bool forceRefresh = false);
    // Expires secondary line if previousHoldMs elapsed while not paused.
    bool expirePrevious(qint64 nowMonoMs);

    const DisplayState& display() const { return state; }
    uint64_t currentSessionId() const { return sessionId; }
    uint64_t currentEpoch() const { return activeEpoch; }
    uint64_t currentHistoryRevision() const { return historyRevision; }
    const QString& currentSourceId() const { return activeSourceId; }
    const QString& currentMediaId() const { return activeMediaId; }
    int effectiveOffsetMs() const { return offsetMs; }
    qint64 lastPresentation() const { return lastPresentationMs; }
    double currentRate() const { return playbackRate; }
    void clearTimelineCache();
    size_t timelineCacheSize() const { return timelineCues.size(); }
};

} // namespace yiban
