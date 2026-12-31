// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "audio.h"
#include "subtitle_track.h"
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QTimer>
#include <QWidget>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

namespace yiban {

struct PredecodeStatus {
    double preparedSec = 0.0;
    double decodeRateX = 0.0;
    qint64 decodedUntilMs = 0;
    bool degraded = false;
    bool eof = false;
    QString error;
};

// Independent Windows Media Foundation ahead-of-time 16 kHz mono PCM pre-decoder.
// Streams a bounded forward window ahead of playheadMs without holding full film PCM in memory.
class MediaPredecoder {
public:
    using SegmentCallback = std::function<void(uint64_t epoch, Clip clip)>;
    explicit MediaPredecoder(SegmentCallback onClip);
    ~MediaPredecoder();
    bool start(const QString& filePath, qint64 startMs, bool precise, int draftIntervalMs, int audioAheadSec);
    void stop();
    void updatePlayhead(qint64 playheadMs, double rate, int audioAheadSec);
    void seek(qint64 targetMs);
    uint64_t currentEpoch() const { return epoch.load(); }
    PredecodeStatus status() const;

private:
    SegmentCallback callback;
    mutable std::mutex mu;
    PredecodeStatus stat;
    QString mediaPath;
    std::atomic<uint64_t> epoch{1};
    std::atomic<qint64> playheadMs{0};
    std::atomic<qint64> seekRequestMs{-1};
    std::atomic<double> rate{1.0};
    std::atomic<int> aheadSec{20};
    std::atomic<bool> preciseMode{false};
    std::atomic<int> draftMs{384};
    std::atomic<bool> running{false};
    std::jthread worker;
    void run(std::stop_token st);
};

// Minimal Windows Media Foundation local video player window (IMFMediaEngine) with real media clock,
// play/pause, seek, rate control, SRT/VTT binding, and optional independent audio pre-decode.
class LocalMediaWindow : public QWidget {
public:
    struct Callbacks {
        std::function<void(qint64 mediaMs, bool playing, double rate, const QString& trackName, double preparedSec, bool degraded, const QString& err)> onClock;
        std::function<void(qint64 seekMs)> onSeek;
        std::function<void(const QString& subtitlePath)> onTrackSelected;
        std::function<void()> onClosed;
    };
    explicit LocalMediaWindow(Callbacks cb, QWidget* parent = nullptr);
    ~LocalMediaWindow() override;

    bool openFile(const QString& videoPath, const QString& explicitSubPath = {}, int startupWaitSec = 0);
    void notifyFirstReady();
    void play();
    void pause();
    void seekMs(qint64 targetMs);
    void setRate(double rate);
    void setPreparedDisplay(double preparedSec, bool degraded, const QString& extraStatus = {});
    qint64 positionMs() const;
    qint64 durationMs() const;
    bool isPlaying() const;
    bool isEnded() const;
    double playbackRate() const;
    QString currentVideoPath() const { return videoPath; }
    QString currentSubtitlePath() const { return subtitlePath; }

protected:
    void resizeEvent(QResizeEvent*) override;
    void closeEvent(QCloseEvent*) override;

private:
    struct EngineImpl;
    std::unique_ptr<EngineImpl> impl;
    Callbacks callbacks;
    QString videoPath, subtitlePath;
    QWidget* videoHost = nullptr;
    QPushButton* playBtn = nullptr;
    QSlider* seekSlider = nullptr;
    QComboBox* rateBox = nullptr;
    QComboBox* trackBox = nullptr;
    QLabel* timeLbl = nullptr;
    QLabel* statusLbl = nullptr;
    QTimer pollTimer, startupTimer;
    bool waitingStartup = false;
    bool userDragging = false;
    double preparedSec = 0.0;
    bool degraded = false;
    QString extraInfo;
    void updateVideoRect();
    void pollClock();
};

} // namespace yiban
