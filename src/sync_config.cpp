// SPDX-License-Identifier: GPL-3.0-or-later
#include "sync_config.h"
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <thread>

namespace yiban {
namespace {

bool parseStrictBool(const QVariant& v, bool fallback, bool* valid) {
    if (v.metaType().id() == QMetaType::Bool) {
        if (valid) *valid = true;
        return v.toBool();
    }
    const QString s = v.toString().trimmed().toLower();
    if (s == "true" || s == "1") {
        if (valid) *valid = true;
        return true;
    }
    if (s == "false" || s == "0") {
        if (valid) *valid = true;
        return false;
    }
    if (valid) *valid = false;
    return fallback;
}

int parseStrictInt(const QVariant& v, int fallback, int minV, int maxV, int step, bool* valid) {
    bool ok = false;
    double d = 0.0;
    const int tid = v.metaType().id();
    if (tid == QMetaType::Int || tid == QMetaType::LongLong || tid == QMetaType::UInt || tid == QMetaType::ULongLong) {
        d = double(v.toLongLong(&ok));
    } else if (tid == QMetaType::Double || tid == QMetaType::Float) {
        d = v.toDouble(&ok);
    } else {
        const QString s = v.toString().trimmed();
        static const QRegularExpression intRe(R"(^[+-]?\d+(?:\.0+)?$)");
        if (intRe.match(s).hasMatch()) {
            d = s.toDouble(&ok);
        }
    }
    if (!ok || !std::isfinite(d) || std::floor(d) != d) {
        if (valid) *valid = false;
        return fallback;
    }
    if (valid) *valid = true;
    // Clamp safely before casting to int to avoid overflow UB.
    const double clamped = std::clamp(d, double(minV), double(maxV));
    return SyncConfig::snapInt(int(clamped), minV, maxV, step);
}

} // namespace

int SyncConfig::snapInt(int value, int minVal, int maxVal, int step) {
    if (step <= 1) return std::clamp(value, minVal, maxVal);
    const int clamped = std::clamp(value, minVal, maxVal);
    const int offset = clamped - minVal;
    const int quot = offset / step;
    const int rem = offset % step;
    // Halfway rounds up to the larger legal step (per spec 3.2 rule 5).
    const int snapped = minVal + (rem * 2 >= step ? (quot + 1) * step : quot * step);
    return std::clamp(snapped, minVal, maxVal);
}

QString SyncConfig::sourceModeKey(SourceMode m) {
    switch (m) {
    case SourceMode::WebOnly: return "web";
    case SourceMode::FileOnly: return "file";
    case SourceMode::AudioOnly: return "audio";
    default: return "auto";
    }
}

SourceMode SyncConfig::parseSourceMode(const QString& raw, bool* ok) {
    const QString s = raw.trimmed().toLower();
    if (s == "auto") { if (ok) *ok = true; return SourceMode::Auto; }
    if (s == "web") { if (ok) *ok = true; return SourceMode::WebOnly; }
    if (s == "file") { if (ok) *ok = true; return SourceMode::FileOnly; }
    if (s == "audio") { if (ok) *ok = true; return SourceMode::AudioOnly; }
    if (ok) *ok = false;
    return SourceMode::Auto;
}

QString SyncConfig::bufferModeKey(BufferMode m) {
    switch (m) {
    case BufferMode::Fixed: return "fixed";
    case BufferMode::Adaptive: return "adaptive";
    default: return "off";
    }
}

BufferMode SyncConfig::parseBufferMode(const QString& raw, bool* ok) {
    const QString s = raw.trimmed().toLower();
    if (s == "off") { if (ok) *ok = true; return BufferMode::Off; }
    if (s == "fixed") { if (ok) *ok = true; return BufferMode::Fixed; }
    if (s == "adaptive") { if (ok) *ok = true; return BufferMode::Adaptive; }
    if (ok) *ok = false;
    return BufferMode::Off;
}

SpeedPreset SyncConfig::preset() const {
    if (!precise && draftIntervalMs == 320 && confirmations == 1 && !refine) return SpeedPreset::FollowFirst;
    if (!precise && draftIntervalMs == 384 && confirmations == 2 && refine) return SpeedPreset::Balanced;
    if (precise && draftIntervalMs == 448 && confirmations == 3 && refine) return SpeedPreset::StableFirst;
    return SpeedPreset::Custom;
}

void SyncConfig::applyPreset(SpeedPreset p) {
    switch (p) {
    case SpeedPreset::FollowFirst:
        precise = false; draftIntervalMs = 320; confirmations = 1; refine = false; break;
    case SpeedPreset::Balanced:
        precise = false; draftIntervalMs = 384; confirmations = 2; refine = true; break;
    case SpeedPreset::StableFirst:
        precise = true; draftIntervalMs = 448; confirmations = 3; refine = true; break;
    case SpeedPreset::Custom:
        break;
    }
}

QString SyncConfig::presetLabel(SpeedPreset p) {
    switch (p) {
    case SpeedPreset::FollowFirst: return "跟读优先";
    case SpeedPreset::Balanced: return "均衡";
    case SpeedPreset::StableFirst: return "稳定优先";
    default: return "自定义";
    }
}

SyncConfig SyncConfig::normalized(const SyncConfig& in) {
    SyncConfig c = in;
    c.trackAheadSec = snapInt(c.trackAheadSec, 5, 120, 5);
    c.audioAheadSec = snapInt(c.audioAheadSec, 5, 60, 5);
    c.startupWaitSec = snapInt(c.startupWaitSec, 0, 10, 1);
    c.draftIntervalMs = snapInt(c.draftIntervalMs, 256, 768, 64);
    c.confirmations = snapInt(c.confirmations, 1, 3, 1);
    c.bufferMs = snapInt(c.bufferMs, 500, 5000, 250);
    c.offsetMs = snapInt(c.offsetMs, -2000, 2000, 50);
    c.previousHoldMs = snapInt(c.previousHoldMs, 0, 5000, 250);
    return c;
}

SyncConfig loadSyncConfig(QSettings& prefs, const QString& iniPath, QStringList* warnings) {
    SyncConfig cfg;
    const int syncSchema = prefs.value("sync/schema", 0).toInt();
    const int pacingSchema = prefs.value("video/pacingSchema", 1).toInt();
    const int modelSchema = prefs.value("video/modelSchema", 1).toInt();
    const bool hasLegacyFile = !iniPath.isEmpty() && QFileInfo::exists(iniPath) && QFileInfo(iniPath).size() > 0;

    if (syncSchema < 1 && hasLegacyFile) {
        const QString backupPath = iniPath + ".pre-sync-v1.bak";
        if (!QFileInfo::exists(backupPath)) {
            QFile::copy(iniPath, backupPath);
        }
    }

    auto warn = [&](const QString& key, const QString& msg) {
        if (warnings) warnings->push_back(key + ": " + msg);
    };

    if (prefs.contains("engine/mode")) {
        bool ok = false;
        cfg.sourceMode = SyncConfig::parseSourceMode(prefs.value("engine/mode").toString(), &ok);
        if (!ok) warn("engine/mode", "非法枚举值，已回退自动模式");
    }
    if (prefs.contains("sync/allowAudioFallback")) {
        bool ok = false;
        cfg.allowAudioFallback = parseStrictBool(prefs.value("sync/allowAudioFallback"), true, &ok);
        if (!ok) warn("sync/allowAudioFallback", "非法布尔值，已回退开启");
    }
    if (prefs.contains("sync/trackAheadSec")) {
        bool ok = false;
        cfg.trackAheadSec = parseStrictInt(prefs.value("sync/trackAheadSec"), 45, 5, 120, 5, &ok);
        if (!ok) warn("sync/trackAheadSec", "非法整数，已回退 45 秒");
    }
    if (prefs.contains("sync/audioAheadSec")) {
        bool ok = false;
        cfg.audioAheadSec = parseStrictInt(prefs.value("sync/audioAheadSec"), 20, 5, 60, 5, &ok);
        if (!ok) warn("sync/audioAheadSec", "非法整数，已回退 20 秒");
    }
    if (prefs.contains("sync/startupWaitSec")) {
        bool ok = false;
        cfg.startupWaitSec = parseStrictInt(prefs.value("sync/startupWaitSec"), 3, 0, 10, 1, &ok);
        if (!ok) warn("sync/startupWaitSec", "非法整数，已回退 3 秒");
    }
    if (prefs.contains("precise")) {
        bool ok = false;
        const bool defaultPrecise = (modelSchema < 2) ? (std::thread::hardware_concurrency() >= 8) : false;
        cfg.precise = (modelSchema < 2) ? defaultPrecise : parseStrictBool(prefs.value("precise"), false, &ok);
        if (modelSchema >= 2 && !ok) warn("precise", "非法布尔值，已回退快速档");
    } else if (syncSchema < 1 && hasLegacyFile && modelSchema < 2) {
        cfg.precise = std::thread::hardware_concurrency() >= 8;
    }

    if (prefs.contains("sync/draftIntervalMs")) {
        bool ok = false;
        cfg.draftIntervalMs = parseStrictInt(prefs.value("sync/draftIntervalMs"), cfg.precise ? 448 : 384, 256, 768, 64, &ok);
        if (!ok) warn("sync/draftIntervalMs", "非法整数，已按当前识别档回退默认值");
    } else if (syncSchema < 1) {
        // Legacy migration rule (3.2.4): precise -> 448 ms, fast -> 384 ms.
        cfg.draftIntervalMs = cfg.precise ? 448 : 384;
    }

    if (prefs.contains("sync/confirmations")) {
        bool ok = false;
        cfg.confirmations = parseStrictInt(prefs.value("sync/confirmations"), 2, 1, 3, 1, &ok);
        if (!ok) warn("sync/confirmations", "非法整数，已回退 2 次");
    }
    if (prefs.contains("sync/refine")) {
        bool ok = false;
        cfg.refine = parseStrictBool(prefs.value("sync/refine"), true, &ok);
        if (!ok) warn("sync/refine", "非法布尔值，已回退开启");
    }
    if (prefs.contains("sync/bufferMode")) {
        bool ok = false;
        cfg.bufferMode = SyncConfig::parseBufferMode(prefs.value("sync/bufferMode").toString(), &ok);
        if (!ok) warn("sync/bufferMode", "非法枚举值，已回退关闭");
    }
    if (prefs.contains("sync/bufferMs")) {
        bool ok = false;
        cfg.bufferMs = parseStrictInt(prefs.value("sync/bufferMs"), 2000, 500, 5000, 250, &ok);
        if (!ok) warn("sync/bufferMs", "非法整数，已回退 2000 毫秒");
    }
    if (prefs.contains("sync/offsetMs")) {
        bool ok = false;
        cfg.offsetMs = parseStrictInt(prefs.value("sync/offsetMs"), 0, -2000, 2000, 50, &ok);
        if (!ok) warn("sync/offsetMs", "非法整数，已回退 0 毫秒");
    }
    if (prefs.contains("video/finalOnly")) {
        bool ok = false;
        cfg.finalOnly = (pacingSchema < 3) ? false : parseStrictBool(prefs.value("video/finalOnly"), false, &ok);
        if (pacingSchema >= 3 && !ok) warn("video/finalOnly", "非法布尔值，已回退关闭");
    }
    if (prefs.contains("video/twoLine")) {
        bool ok = false;
        cfg.twoLine = (pacingSchema < 2) ? true : parseStrictBool(prefs.value("video/twoLine"), true, &ok);
        if (pacingSchema >= 2 && !ok) warn("video/twoLine", "非法布尔值，已回退开启");
    }
    if (prefs.contains("sync/previousHoldMs")) {
        bool ok = false;
        cfg.previousHoldMs = parseStrictInt(prefs.value("sync/previousHoldMs"), 2000, 0, 5000, 250, &ok);
        if (!ok) warn("sync/previousHoldMs", "非法整数，已回退 2000 毫秒");
    }
    if (prefs.contains("video/bilingual")) {
        bool ok = false;
        cfg.bilingual = parseStrictBool(prefs.value("video/bilingual"), true, &ok);
        if (!ok) warn("video/bilingual", "非法布尔值，已回退开启");
    }

    cfg = SyncConfig::normalized(cfg);
    cfg.meetingMode = false;
    cfg.settingsRev = 1;

    if (syncSchema < 1) {
        saveSyncConfig(prefs, cfg);
    }
    return cfg;
}

void saveSyncConfig(QSettings& prefs, const SyncConfig& raw) {
    const SyncConfig cfg = SyncConfig::normalized(raw);
    prefs.setValue("engine/mode", SyncConfig::sourceModeKey(cfg.sourceMode));
    prefs.setValue("sync/allowAudioFallback", cfg.allowAudioFallback);
    prefs.setValue("sync/trackAheadSec", cfg.trackAheadSec);
    prefs.setValue("sync/audioAheadSec", cfg.audioAheadSec);
    prefs.setValue("sync/startupWaitSec", cfg.startupWaitSec);
    prefs.setValue("precise", cfg.precise);
    prefs.setValue("sync/draftIntervalMs", cfg.draftIntervalMs);
    prefs.setValue("sync/confirmations", cfg.confirmations);
    prefs.setValue("sync/refine", cfg.refine);
    prefs.setValue("sync/bufferMode", SyncConfig::bufferModeKey(cfg.bufferMode));
    prefs.setValue("sync/bufferMs", cfg.bufferMs);
    prefs.setValue("sync/offsetMs", cfg.offsetMs);
    prefs.setValue("video/finalOnly", cfg.finalOnly);
    prefs.setValue("video/twoLine", cfg.twoLine);
    prefs.setValue("sync/previousHoldMs", cfg.previousHoldMs);
    prefs.setValue("video/bilingual", cfg.bilingual);
    prefs.setValue("video/pacingSchema", 3);
    prefs.setValue("video/modelSchema", 2);
    prefs.setValue("sync/schema", 1);
    prefs.sync();
}

SyncConfigStore::SyncConfigStore()
    : currentSnapshot(std::make_shared<const SyncConfig>()) {}

SyncConfigStore::SyncConfigStore(const SyncConfig& initial)
    : currentSnapshot(std::make_shared<const SyncConfig>(SyncConfig::normalized(initial))) {}

std::shared_ptr<const SyncConfig> SyncConfigStore::snapshot() const {
    std::lock_guard<std::mutex> lk(mu);
    return currentSnapshot;
}

std::shared_ptr<const SyncConfig> SyncConfigStore::update(const SyncConfig& next) {
    std::lock_guard<std::mutex> lk(mu);
    auto copy = std::make_shared<SyncConfig>(SyncConfig::normalized(next));
    copy->settingsRev = currentSnapshot ? (currentSnapshot->settingsRev + 1) : 1;
    currentSnapshot = copy;
    return currentSnapshot;
}

uint64_t SyncConfigStore::revision() const {
    std::lock_guard<std::mutex> lk(mu);
    return currentSnapshot ? currentSnapshot->settingsRev : 0;
}

} // namespace yiban
