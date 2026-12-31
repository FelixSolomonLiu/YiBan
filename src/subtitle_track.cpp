// SPDX-License-Identifier: GPL-3.0-or-later
#include "subtitle_track.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTextStream>
#include <algorithm>

namespace yiban {
namespace {

qint64 parseTimestampMs(const QString& s) {
    static const QRegularExpression re(R"((?:(\d+):)?(\d{1,2}):(\d{2})[.,](\d{3}))");
    const auto m = re.match(s.trimmed());
    if (!m.hasMatch()) return -1;
    const qint64 h = m.captured(1).isEmpty() ? 0 : m.captured(1).toLongLong();
    const qint64 min = m.captured(2).toLongLong();
    const qint64 sec = m.captured(3).toLongLong();
    const qint64 ms = m.captured(4).toLongLong();
    return ((h * 3600 + min * 60 + sec) * 1000) + ms;
}

} // namespace

std::vector<SubtitleCue> parseSubtitleText(const QString& raw) {
    QString text = raw;
    if (text.startsWith(QChar(0xFEFF))) text.remove(0, 1);
    text.replace("\r\n", "\n").replace('\r', '\n');
    const QStringList blocks = text.split(QRegularExpression(R"(\n{2,})"), Qt::SkipEmptyParts);
    static const QRegularExpression tagRe(R"(<[^>]+>)");
    static const QRegularExpression wsRe(R"(\s+)");

    std::vector<SubtitleCue> out;
    uint64_t nextId = 1;
    for (const auto& blk : blocks) {
        QStringList lines;
        for (const auto& l : blk.split('\n')) {
            const QString t = l.trimmed();
            if (!t.isEmpty()) lines << t;
        }
        int tcIdx = -1;
        for (int i = 0; i < lines.size(); ++i) {
            if (lines[i].contains("-->")) { tcIdx = i; break; }
        }
        if (tcIdx < 0) continue;
        const QStringList parts = lines[tcIdx].split("-->");
        if (parts.size() < 2) continue;
        const qint64 startMs = parseTimestampMs(parts[0]);
        const qint64 endMs = parseTimestampMs(parts[1].trimmed().section(' ', 0, 0));
        if (startMs < 0 || endMs <= startMs) continue;
        QString body = lines.mid(tcIdx + 1).join(' ');
        body.remove(tagRe).replace(wsRe, " ");
        body = body.trimmed();
        if (body.isEmpty() || body == "[Music]" || body == "(Music)" || body == "[Applause]") continue;
        out.push_back({nextId++, startMs, endMs, body, {}});
    }
    std::stable_sort(out.begin(), out.end(), [](const SubtitleCue& a, const SubtitleCue& b) {
        return a.startMs < b.startMs;
    });
    for (size_t i = 0; i + 1 < out.size(); ++i) {
        if (out[i].endMs > out[i + 1].startMs) out[i].endMs = out[i + 1].startMs;
    }
    out.erase(std::remove_if(out.begin(), out.end(), [](const SubtitleCue& c) { return c.endMs <= c.startMs; }), out.end());
    return out;
}

std::vector<SubtitleCue> loadSubtitleFile(const QString& path, QString* errorOut) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (errorOut) *errorOut = "无法读取字幕文件：" + path;
        return {};
    }
    QTextStream in(&f);
    in.setEncoding(QStringConverter::Utf8);
    const auto cues = parseSubtitleText(in.readAll());
    if (cues.empty() && errorOut) *errorOut = "字幕文件为空或时间轴格式无效";
    return cues;
}

QStringList findSiblingSubtitles(const QString& videoPath) {
    QFileInfo fi(videoPath);
    if (!fi.exists()) return {};
    const QString stem = fi.completeBaseName();
    const QDir dir = fi.dir();
    QStringList found;
    const QStringList candidates = {
        stem + ".en.srt", stem + ".en.vtt",
        stem + ".srt", stem + ".vtt",
        stem + ".eng.srt", stem + ".eng.vtt"
    };
    for (const auto& name : candidates) {
        const QString full = dir.absoluteFilePath(name);
        if (QFileInfo::exists(full) && !found.contains(full)) found << full;
    }
    return found;
}

int findCueIndexAtMs(const std::vector<SubtitleCue>& cues, qint64 queryMs) {
    for (size_t i = 0; i < cues.size(); ++i) {
        if (cues[i].startMs <= queryMs && queryMs < cues[i].endMs) return int(i);
        if (cues[i].startMs > queryMs) break;
    }
    return -1;
}

double computePreparedSeconds(const std::vector<SubtitleCue>& cues, qint64 mediaMs, double rate) {
    if (cues.empty()) return 0.0;
    const double effRate = std::clamp(rate, 0.25, 4.0);
    qint64 contiguousEnd = mediaMs;
    bool started = false;
    for (const auto& c : cues) {
        if (c.endMs <= mediaMs) continue;
        const bool hasZh = !c.zh.trimmed().isEmpty();
        if (!hasZh) break; // Stop at the first untranslated gap!
        if (!started) {
            contiguousEnd = std::max(contiguousEnd, c.endMs);
            started = true;
        } else {
            contiguousEnd = std::max(contiguousEnd, c.endMs);
        }
    }
    return std::max(0.0, double(contiguousEnd - mediaMs) / 1000.0 / effRate);
}

} // namespace yiban
