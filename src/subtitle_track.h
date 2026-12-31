// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QString>
#include <QStringList>
#include <cstdint>
#include <vector>

namespace yiban {

struct SubtitleCue {
    uint64_t unitId = 0;
    qint64 startMs = 0;
    qint64 endMs = 0;
    QString en;
    QString zh;
};

// Parses SRT or WebVTT content into sorted, overlap-clamped cues with millisecond [startMs, endMs).
std::vector<SubtitleCue> parseSubtitleText(const QString& raw);
std::vector<SubtitleCue> loadSubtitleFile(const QString& path, QString* errorOut = nullptr);
QStringList findSiblingSubtitles(const QString& videoPath);

// Left-closed right-open match: queryMs = presentationMs - offsetMs.
int findCueIndexAtMs(const std::vector<SubtitleCue>& cues, qint64 queryMs);
// Contiguous translated duration from mediaMs forward, divided by rate (actual watchable seconds).
double computePreparedSeconds(const std::vector<SubtitleCue>& cues, qint64 mediaMs, double rate);

} // namespace yiban
