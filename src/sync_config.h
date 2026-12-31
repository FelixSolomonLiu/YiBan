// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QSettings>
#include <QString>
#include <QStringList>
#include <cstdint>
#include <memory>
#include <mutex>

namespace yiban {

enum class SourceMode { Auto, WebOnly, FileOnly, AudioOnly };
enum class BufferMode { Off, Fixed, Adaptive };
enum class SpeedPreset { FollowFirst, Balanced, StableFirst, Custom };

struct SyncConfig {
    // 16 persisted settings matching preferences.ini QSettings paths
    SourceMode sourceMode = SourceMode::Auto;       // engine/mode
    bool allowAudioFallback = true;                 // sync/allowAudioFallback
    int trackAheadSec = 45;                         // sync/trackAheadSec [5..120, step 5]
    int audioAheadSec = 20;                         // sync/audioAheadSec [5..60, step 5]
    int startupWaitSec = 3;                         // sync/startupWaitSec [0..10, step 1]
    bool precise = false;                           // precise
    int draftIntervalMs = 384;                      // sync/draftIntervalMs [256..768, step 64]
    int confirmations = 2;                          // sync/confirmations [1..3, step 1]
    bool refine = true;                             // sync/refine
    BufferMode bufferMode = BufferMode::Off;        // sync/bufferMode
    int bufferMs = 2000;                            // sync/bufferMs [500..5000, step 250]
    int offsetMs = 0;                               // sync/offsetMs [-2000..2000, step 50]
    bool finalOnly = false;                         // video/finalOnly
    bool twoLine = true;                            // video/twoLine
    int previousHoldMs = 2000;                      // sync/previousHoldMs [0..5000, step 250]
    bool bilingual = true;                          // video/bilingual

    // Session-only flags (never persisted to preferences.ini)
    bool meetingMode = false;
    uint64_t settingsRev = 1;

    BufferMode effectiveBufferMode() const {
        return meetingMode ? BufferMode::Off : bufferMode;
    }
    int effectiveBufferMs() const {
        return (meetingMode || bufferMode == BufferMode::Off) ? 0 : bufferMs;
    }
    int effectiveStartupWaitSec() const {
        return meetingMode ? 0 : startupWaitSec;
    }
    SpeedPreset preset() const;
    void applyPreset(SpeedPreset p);

    static QString sourceModeKey(SourceMode m);
    static SourceMode parseSourceMode(const QString& raw, bool* ok = nullptr);
    static QString bufferModeKey(BufferMode m);
    static BufferMode parseBufferMode(const QString& raw, bool* ok = nullptr);
    static QString presetLabel(SpeedPreset p);
    static int snapInt(int value, int minVal, int maxVal, int step);
    static SyncConfig normalized(const SyncConfig& in);
};

// Migrates legacy preferences.ini idempotently with sync/schema=1.
// Writes a recoverable backup copy before the first migration when iniPath exists.
SyncConfig loadSyncConfig(QSettings& prefs, const QString& iniPath, QStringList* warnings = nullptr);
void saveSyncConfig(QSettings& prefs, const SyncConfig& cfg);

// Thread-safe immutable snapshot store shared by UI, audio, bridge, and player threads.
class SyncConfigStore {
    mutable std::mutex mu;
    std::shared_ptr<const SyncConfig> currentSnapshot;
public:
    SyncConfigStore();
    explicit SyncConfigStore(const SyncConfig& initial);
    std::shared_ptr<const SyncConfig> snapshot() const;
    std::shared_ptr<const SyncConfig> update(const SyncConfig& next);
    uint64_t revision() const;
};

} // namespace yiban
