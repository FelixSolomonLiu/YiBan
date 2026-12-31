// SPDX-License-Identifier: GPL-3.0-or-later
#include "subtitle_state.h"
#include <QRegularExpression>
#include <algorithm>

namespace yiban {

// --- KeyTokenGuard ---

QStringList KeyTokenGuard::tokens(const QString& en) {
    static const QRegularExpression negRe(
        R"(\b(?:no|not|never|none|nothing|neither|nor|without|cannot|can't|don't|doesn't|didn't|won't|wouldn't|shouldn't|couldn't|isn't|aren't|wasn't|weren't)\b)",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression numRe(
        R"((?:[$€£¥+-]?\d+(?:[,.]\d+)*(?:%|°[CF])?|\b(?:zero|one|two|three|four|five|six|seven|eight|nine|ten|eleven|twelve|twenty|thirty|forty|fifty|hundred|thousand|million|billion|a\.m\.|p\.m\.|night)\b))",
        QRegularExpression::CaseInsensitiveOption);
    QStringList out;
    auto m1 = negRe.globalMatch(en);
    while (m1.hasNext()) {
        const QString tok = "!" + m1.next().captured(0).toLower();
        if (!out.contains(tok)) out << tok;
    }
    auto m2 = numRe.globalMatch(en);
    while (m2.hasNext()) {
        const QString tok = "#" + m2.next().captured(0).toLower();
        if (!out.contains(tok)) out << tok;
    }
    return out;
}

QString KeyTokenGuard::signature(const QString& en) {
    return tokens(en).join('|');
}

bool KeyTokenGuard::hasSensitiveToken(const QString& en) {
    return !tokens(en).isEmpty();
}

bool KeyTokenGuard::filterDraft(uint64_t unitId, int requiredConfirmations,
                                const QString& en, const QString& zh,
                                QString& outEn, QString& outZh) {
    const int req = std::clamp(requiredConfirmations, 1, 3);
    const QStringList curTokens = tokens(en);
    auto& e = states[unitId];
    std::unordered_map<std::string, int> nextStreaks;
    bool allConfirmed = true;
    for (const auto& t : curTokens) {
        const std::string key = t.toStdString();
        auto prev = e.tokenStreaks.find(key);
        const int count = (prev != e.tokenStreaks.end()) ? std::min(10, prev->second + 1) : 1;
        nextStreaks[key] = count;
        if (count < req) allConfirmed = false;
    }
    e.tokenStreaks = std::move(nextStreaks);

    if (curTokens.isEmpty() || req <= 1 || allConfirmed) {
        e.safeEn = en;
        e.safeZh = zh;
        outEn = en;
        outZh = zh;
        return true;
    }
    // Hold unconfirmed negation/time/amount flip: keep previous safe draft if any, else suppress zh flip.
    if (!e.safeZh.isEmpty()) {
        outEn = e.safeEn;
        outZh = e.safeZh;
        return false;
    }
    outEn = en;
    outZh.clear();
    return false;
}

void KeyTokenGuard::clearUnit(uint64_t unitId) { states.erase(unitId); }
void KeyTokenGuard::reset() { states.clear(); }

// --- SubtitleStateMachine ---

SubtitleStateMachine::SubtitleStateMachine(uint64_t initialSessionId)
    : sessionId(initialSessionId) {}

void SubtitleStateMachine::resetSession(uint64_t newSessionId) {
    sessionId = newSessionId;
    activeSourceId.clear();
    activeMediaId.clear();
    ++activeEpoch;
    state = DisplayState{};
    accepted.clear();
    timelineCues.clear();
    paused = false;
    pausedMonoMs = 0;
    lastPresentationMs = 0;
    playbackRate = 1.0;
}

void SubtitleStateMachine::bindSource(const QString& sourceId, const QString& mediaId, bool newEpoch) {
    const bool changed = (activeSourceId != sourceId) || (activeMediaId != mediaId);
    activeSourceId = sourceId;
    activeMediaId = mediaId;
    if (changed || newEpoch) {
        ++activeEpoch;
        state = DisplayState{};
        accepted.clear();
        timelineCues.clear();
    }
}

uint64_t SubtitleStateMachine::advanceEpoch(bool clearDisplay) {
    ++activeEpoch;
    timelineCues.clear();
    accepted.clear();
    if (clearDisplay) {
        state = DisplayState{};
    }
    return activeEpoch;
}

void SubtitleStateMachine::applyConfig(const SyncConfig& cfg) {
    const bool finalTurnedOn = (!finalOnly && cfg.finalOnly);
    finalOnly = cfg.finalOnly;
    twoLine = cfg.twoLine;
    previousHoldMs = cfg.previousHoldMs;
    bilingual = cfg.bilingual;
    offsetMs = cfg.offsetMs;
    if (!twoLine || previousHoldMs == 0) {
        state.hasPrevious = false;
        state.prevEn.clear();
        state.prevZh.clear();
    }
    if (finalTurnedOn && state.hasPrimary && state.primaryProvisional) {
        state.hasPrimary = false;
        state.primaryWaiting = false;
        state.primaryProvisional = false;
        state.primaryZh.clear();
        state.primaryEn.clear();
        state.statusText = "仅显示定稿";
    }
}

void SubtitleStateMachine::setPaused(bool isPaused, qint64 nowMonoMs) {
    if (paused == isPaused) return;
    if (isPaused) {
        paused = true;
        pausedMonoMs = nowMonoMs;
    } else {
        // Freeze secondary line hold timer across pause duration.
        if (state.hasPrevious && pausedMonoMs > 0 && nowMonoMs > pausedMonoMs) {
            state.prevEnteredMonoMs += (nowMonoMs - pausedMonoMs);
        }
        paused = false;
        pausedMonoMs = 0;
    }
}

void SubtitleStateMachine::setPlaybackRate(double rate) {
    if (rate > 0.1 && rate <= 8.0) playbackRate = rate;
}

uint64_t SubtitleStateMachine::markHistoryCleared() {
    ++historyRevision;
    deletedHistoryUnits.clear();
    return historyRevision;
}

void SubtitleStateMachine::markHistoryUnitDeleted(uint64_t unitId) {
    if (unitId > 0) deletedHistoryUnits.insert(unitId);
}

void SubtitleStateMachine::clearTimelineCache() {
    timelineCues.clear();
}

void SubtitleStateMachine::promotePrimaryToPrevious(qint64 nowMonoMs) {
    if (!twoLine || previousHoldMs == 0) {
        state.hasPrevious = false;
        return;
    }
    if (state.hasPrimary && !state.primaryZh.trimmed().isEmpty()) {
        state.hasPrevious = true;
        state.prevUnitId = state.primaryUnitId;
        state.prevRevision = state.primaryRevision;
        state.prevStage = state.primaryStage;
        state.prevEn = state.primaryEn;
        state.prevZh = state.primaryZh;
        state.prevEnteredMonoMs = nowMonoMs;
    }
}

bool SubtitleStateMachine::isHistoryAllowed(uint64_t unitId, uint64_t eventHistoryRev) const {
    if (eventHistoryRev != 0 && eventHistoryRev < historyRevision) return false;
    if (deletedHistoryUnits.contains(unitId)) return false;
    return true;
}

void SubtitleStateMachine::pruneAccepted() {
    if (accepted.size() <= 1024) return;
    const uint64_t floorId = state.primaryUnitId > 512 ? state.primaryUnitId - 512 : 0;
    for (auto it = accepted.begin(); it != accepted.end();) {
        if (it->first < floorId) it = accepted.erase(it);
        else ++it;
    }
}

IngestResult SubtitleStateMachine::ingest(const SubtitleEvent& ev, qint64 nowMonoMs) {
    IngestResult res;
    if (ev.sessionId != sessionId) { res.rejectReason = "session_mismatch"; return res; }
    if (!activeSourceId.isEmpty() && ev.sourceId != activeSourceId) { res.rejectReason = "source_mismatch"; return res; }
    if (!activeMediaId.isEmpty() && !ev.mediaId.isEmpty() && ev.mediaId != activeMediaId) { res.rejectReason = "media_mismatch"; return res; }
    if (ev.epoch != activeEpoch) { res.rejectReason = "stale_epoch"; return res; }

    if (ev.stage == SubtitleStage::Clear) {
        if (ev.unitId == 0 || (state.hasPrimary && ev.unitId == state.primaryUnitId)) {
            state.hasPrimary = false;
            state.primaryWaiting = false;
            state.primaryProvisional = false;
            state.primaryEn.clear();
            state.primaryZh.clear();
            res.accepted = true;
            res.displayChanged = true;
        } else if (finalOnly && ev.unitId > 0) {
            state.statusText = "正在听取声音";
            res.accepted = true;
            res.displayChanged = true;
        }
        return res;
    }

    if (ev.unitId == 0) { res.rejectReason = "zero_unit"; return res; }

    // Check per-unit stage & revision monotonicity.
    auto it = accepted.find(ev.unitId);
    if (it != accepted.end()) {
        const auto& prev = it->second;
        if (ev.stage == SubtitleStage::Begin) {
            // Duplicate begin for already-active or past unit must not re-roll previous row.
            res.rejectReason = "duplicate_begin";
            return res;
        }
        if (ev.stage == SubtitleStage::Draft && prev.stage >= SubtitleStage::Final) {
            res.rejectReason = "late_draft_after_final";
            return res;
        }
        if (ev.stage == SubtitleStage::Refined && prev.stage < SubtitleStage::Final) {
            res.rejectReason = "refined_without_final";
            return res;
        }
        if (ev.stage == SubtitleStage::Final && prev.stage >= SubtitleStage::Final) {
            res.rejectReason = "duplicate_final";
            return res;
        }
        if (ev.stage == prev.stage && ev.revision <= prev.revision) {
            res.rejectReason = "stale_revision";
            return res;
        }
    } else if (ev.stage == SubtitleStage::Refined) {
        res.rejectReason = "refined_without_final";
        return res;
    }

    // Reject unrequested drafts in finalOnly mode (still track nothing so final succeeds cleanly).
    if (ev.stage == SubtitleStage::Draft && finalOnly) {
        res.rejectReason = "final_only_mode";
        return res;
    }
    // In finalOnly mode, keep the last finalized sentence cleanly visible on row 1 instead of
    // wiping the screen with a multi-second "等待句末定稿…" placeholder on every breath/onset.
    if (ev.stage == SubtitleStage::Begin && finalOnly) {
        state.statusText = "等待句末定稿…";
        state.badgeText = "● 仅定稿";
        res.accepted = true;
        res.displayChanged = true;
        return res;
    }

    // Timeline cues are cached and displayed only by selectAtClock().
    if (ev.clockKind == SubtitleClockKind::MediaPts && ev.endMs.has_value()) {
        timelineMode = true;
        accepted[ev.unitId] = {ev.stage, ev.revision,
                               it != accepted.end() ? it->second.emittedHistory : false,
                               it != accepted.end() ? it->second.historyRev : historyRevision};
        timelineCues[ev.unitId] = {ev};
        if (timelineCues.size() > maxTimelineCues) {
            timelineCues.erase(timelineCues.begin());
        }
        res.accepted = true;
        // If this cue covers the current playback clock right now, update immediately.
        if (selectAtClock(lastPresentationMs, !paused, nowMonoMs)) {
            res.displayChanged = true;
        }
        pruneAccepted();
        return res;
    }

    // Monotonic live / DOM ordering.
    const bool isOlderThanPrimary = state.hasPrimary && ev.unitId < state.primaryUnitId;
    const bool isNewerThanPrimary = !state.hasPrimary || ev.unitId > state.primaryUnitId;
    const bool isCurrentPrimary = state.hasPrimary && ev.unitId == state.primaryUnitId;

    // Older unit handling: may ONLY revise matching secondary slot & history — NEVER reclaim primary!
    if (isOlderThanPrimary) {
        if (ev.stage == SubtitleStage::Final || ev.stage == SubtitleStage::Refined) {
            auto& meta = accepted[ev.unitId];
            meta.stage = ev.stage;
            meta.revision = ev.revision;
            res.accepted = true;
            if (state.hasPrevious && state.prevUnitId == ev.unitId && !ev.translatedText.trimmed().isEmpty()) {
                state.prevZh = ev.translatedText;
                if (!ev.sourceText.isEmpty()) state.prevEn = ev.sourceText;
                state.prevStage = ev.stage;
                state.prevRevision = ev.revision;
                // Do NOT extend prevEnteredMonoMs!
                res.displayChanged = true;
            }
            if (!ev.translatedText.trimmed().isEmpty() && isHistoryAllowed(ev.unitId, ev.historyRevision)) {
                res.historyOp = meta.emittedHistory ? HistoryOp::Update : HistoryOp::Insert;
                meta.emittedHistory = true;
                meta.historyRev = historyRevision;
                res.historyUnitId = ev.unitId;
                res.historyEventRev = meta.historyRev;
                res.historyEn = ev.sourceText;
                res.historyZh = ev.translatedText;
                res.historyStartMs = ev.startMs;
                res.historyEndMs = ev.endMs;
            }
            pruneAccepted();
            return res;
        }
        res.rejectReason = "older_unit_cannot_reclaim_primary";
        return res;
    }

    // Promote previous sentence when a brand-new unit arrives.
    if (isNewerThanPrimary) {
        if (state.hasPrimary && (state.primaryUnitId != ev.unitId)) {
            promotePrimaryToPrevious(nowMonoMs);
        }
        state.primaryUnitId = ev.unitId;
        state.primarySourceId = ev.sourceId;
        state.primaryMediaId = ev.mediaId;
        state.primaryEpoch = ev.epoch;
        state.primarySourceKind = ev.sourceKind;
        state.primaryStartMs = ev.startMs;
        state.primaryEndMs = ev.endMs;
        state.primaryEn.clear();
        state.primaryZh.clear();
    }

    auto& meta = accepted[ev.unitId];
    meta.stage = ev.stage;
    meta.revision = ev.revision;

    state.hasPrimary = true;
    state.primaryRevision = ev.revision;
    state.primaryStage = ev.stage;
    state.primarySynced = (ev.sourceKind == SubtitleSourceKind::WebTrack ||
                           ev.sourceKind == SubtitleSourceKind::LocalTrack ||
                           ev.sourceKind == SubtitleSourceKind::ControlledLive);

    if (ev.stage == SubtitleStage::Begin) {
        state.primaryWaiting = true;
        state.primaryProvisional = false;
        if (!ev.sourceText.isEmpty()) state.primaryEn = ev.sourceText;
        state.statusText = finalOnly ? "等待句末定稿…" : "正在识别当前句…";
        state.badgeText = "● 实时";
    } else if (ev.stage == SubtitleStage::Draft) {
        state.primaryWaiting = false;
        state.primaryProvisional = true;
        if (!ev.sourceText.isEmpty()) state.primaryEn = ev.sourceText;
        if (!ev.translatedText.isEmpty()) state.primaryZh = ev.translatedText;
        state.statusText = "实时同传中";
        state.badgeText = "● 暂译";
    } else {
        // Final or Refined
        state.primaryWaiting = false;
        state.primaryProvisional = false;
        if (!ev.sourceText.isEmpty()) state.primaryEn = ev.sourceText;
        if (!ev.translatedText.isEmpty()) state.primaryZh = ev.translatedText;
        state.statusText = (ev.stage == SubtitleStage::Refined) ? "已精修" : "正在听取声音";
        state.badgeText = state.primarySynced ? "● 同频" : QString();
        if (!ev.translatedText.trimmed().isEmpty() && isHistoryAllowed(ev.unitId, ev.historyRevision)) {
            res.historyOp = meta.emittedHistory ? HistoryOp::Update : HistoryOp::Insert;
            meta.emittedHistory = true;
            meta.historyRev = historyRevision;
            res.historyUnitId = ev.unitId;
            res.historyEventRev = meta.historyRev;
            res.historyEn = state.primaryEn;
            res.historyZh = state.primaryZh;
            res.historyStartMs = ev.startMs;
            res.historyEndMs = ev.endMs;
        }
    }

    (void)isCurrentPrimary;
    res.accepted = true;
    res.displayChanged = true;
    pruneAccepted();
    return res;
}

bool SubtitleStateMachine::selectAtClock(qint64 presentationMs, bool playing, qint64 nowMonoMs, bool forceRefresh) {
    lastPresentationMs = presentationMs;
    if (!playing && !forceRefresh && state.hasPrimary && timelineMode) {
        return false; // Pause freezes current timeline caption unless user changed offsetMs.
    }
    const qint64 queryMs = presentationMs - offsetMs;
    const CachedCue* winner = nullptr;
    for (const auto& [uid, cue] : timelineCues) {
        if (!cue.ev.endMs.has_value()) continue;
        if (cue.ev.translatedText.trimmed().isEmpty() && cue.ev.sourceText.trimmed().isEmpty()) continue;
        if (cue.ev.startMs <= queryMs && queryMs < *cue.ev.endMs) {
            if (!winner || cue.ev.startMs > winner->ev.startMs ||
                (cue.ev.startMs == winner->ev.startMs && uid > winner->ev.unitId)) {
                winner = &cue;
            }
        }
    }
    if (!winner) {
        if (state.hasPrimary && timelineMode) {
            promotePrimaryToPrevious(nowMonoMs);
            state.hasPrimary = false;
            state.primaryWaiting = false;
            state.primaryEn.clear();
            state.primaryZh.clear();
            return true;
        }
        return false;
    }
    if (state.hasPrimary && state.primaryUnitId == winner->ev.unitId &&
        state.primaryZh == winner->ev.translatedText && state.primaryEn == winner->ev.sourceText) {
        return false;
    }
    if (state.hasPrimary && state.primaryUnitId != winner->ev.unitId) {
        promotePrimaryToPrevious(nowMonoMs);
    }
    state.hasPrimary = true;
    state.primaryWaiting = false;
    state.primaryProvisional = false;
    state.primarySynced = true;
    state.primaryUnitId = winner->ev.unitId;
    state.primaryRevision = winner->ev.revision;
    state.primaryStage = winner->ev.stage;
    state.primarySourceKind = winner->ev.sourceKind;
    state.primarySourceId = winner->ev.sourceId;
    state.primaryMediaId = winner->ev.mediaId;
    state.primaryEpoch = winner->ev.epoch;
    state.primaryEn = winner->ev.sourceText;
    state.primaryZh = winner->ev.translatedText;
    state.primaryStartMs = winner->ev.startMs;
    state.primaryEndMs = winner->ev.endMs;
    state.badgeText = "● 同频";
    state.statusText = "时间轴同步";
    return true;
}

bool SubtitleStateMachine::expirePrevious(qint64 nowMonoMs) {
    if (!state.hasPrevious || paused) return false;
    if (!twoLine || previousHoldMs == 0 || (nowMonoMs - state.prevEnteredMonoMs) >= previousHoldMs) {
        state.hasPrevious = false;
        state.prevEn.clear();
        state.prevZh.clear();
        return true;
    }
    return false;
}

} // namespace yiban
