// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "sync_config.h"
#include <QImage>
#include <QLabel>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QWidget>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <vector>

namespace yiban {

// Adaptive buffer estimator per YiBan 3.0 Section 7.2:
// - Wait until >= 20 valid segment latencies recorded
// - Re-evaluate every 10 s: P95 + 200 ms, rounded up to 250 ms, clamped [500, 5000] ms
// - Adjust only after 2 consecutive evaluations deviate > 250 ms from current target
// - Max step per adjustment: +/-250 ms
class AdaptiveBufferEstimator {
    std::deque<int> samples;
    int currentTargetMs = 2000;
    qint64 lastEvalMonoMs = 0;
    int consecutiveOutOfBand = 0;
    static constexpr size_t maxSamples = 200;
public:
    explicit AdaptiveBufferEstimator(int initialMs = 2000);
    void reset(int initialMs);
    void recordLatencyMs(int latencyMs);
    // Returns true if currentTargetMs changed.
    bool evaluate(qint64 nowMonoMs, int* outNewTargetMs = nullptr);
    int targetMs() const { return currentTargetMs; }
    size_t sampleCount() const { return samples.size(); }
};

struct LiveSyncMetrics {
    int effectiveBufferMs = 0;
    int lastEndToEndDelayMs = 0;
    int lastAvSkewMs = 0;
    int lastSubtitleErrMs = 0;
    qint64 presentedAudioPtsMs = -1;
    qint64 presentedVideoPtsMs = -1;
    size_t queuedAudioChunks = 0;
    size_t queuedVideoFrames = 0;
    QString disabledReason;
};

// Bounded single-clock synchronized A/V buffer engine for controllable local live streams.
// Protocol (little-endian TCP on 127.0.0.1):
//   Header (16 bytes): magic 'YLV1', uint32_t kind (1=audio float32 16kHz mono, 2=video BGRA w*h),
//                      int64_t ptsMs, followed by uint32_t payloadLen (+ w,h for video) and bytes.
// Raw audio is forwarded immediately to onRawAudio() on arrival (ZERO buffer wait);
// presentation waits inside the shared bounded buffer until streamClock >= ptsMs + effectiveBufferMs.
class ControlledLiveBuffer {
public:
    struct AudioChunk { int64_t ptsMs; qint64 arrivedMonoMs; std::vector<float> pcm; };
    struct VideoFrame { int64_t ptsMs; qint64 arrivedMonoMs; QImage img; };

    static int computeEffectiveBufferMs(const SyncConfig& cfg, bool isControllable, double rate, QString* reasonOut = nullptr);

    void reset(int initialBufferMs, qint64 nowMonoMs);
    void pushAudio(int64_t ptsMs, qint64 arrivedMonoMs, std::vector<float> pcm);
    void pushVideo(int64_t ptsMs, qint64 arrivedMonoMs, QImage img);
    void setTargetBufferMs(int nextMs);

    // Pops chunks whose presentation time (ptsMs + effectiveBufferMs) <= elapsed since stream origin.
    std::vector<AudioChunk> popReadyAudio(qint64 nowMonoMs);
    bool popReadyVideo(qint64 nowMonoMs, VideoFrame& outFrame);

    LiveSyncMetrics metrics(qint64 nowMonoMs) const;
    qint64 currentPresentMediaMs(qint64 nowMonoMs) const;
    int targetBufferMs() const { return effectiveBufMs; }

private:
    mutable std::mutex mu;
    bool hasOrigin = false;
    qint64 originMonoMs = 0;
    int64_t originPtsMs = 0;
    int effectiveBufMs = 0;
    int lastDelayMs = 0;
    int lastSkewMs = 0;
    int64_t lastAudioPts = -1;
    int64_t lastVideoPts = -1;
    std::deque<AudioChunk> audioQ;
    std::deque<VideoFrame> videoQ;
    static constexpr size_t maxAudioChunks = 500;
    static constexpr size_t maxVideoFrames = 300;
};

// Lightweight controllable live receiver window accepting local 127.0.0.1 YLV1 stream
// (cannot read future stream data — strictly consumes arrived packets).
class ControlledLiveWindow : public QWidget {
public:
    struct Callbacks {
        std::function<void(int64_t ptsMs, std::vector<float> pcm)> onRawAudio;
        std::function<void(qint64 presentMediaMs, const LiveSyncMetrics& m)> onPresentTick;
        std::function<void()> onClosed;
    };
    explicit ControlledLiveWindow(Callbacks cb, QWidget* parent = nullptr);
    ~ControlledLiveWindow() override;

    bool startListening(quint16 port, const SyncConfig& cfg, double rate = 1.0);
    void applyConfig(const SyncConfig& cfg, double rate = 1.0);
    void stop();
    void recordTranslationLatency(int latencyMs);
    void setOverlaySubtitle(const QString& zh, const QString& en, int targetStartMs = -1);
    quint16 listeningPort() const { return server.serverPort(); }
    LiveSyncMetrics currentMetrics() const;

protected:
    void closeEvent(QCloseEvent*) override;

private:
    Callbacks callbacks;
    QTcpServer server;
    QTcpSocket* client = nullptr;
    QByteArray rxBuf;
    ControlledLiveBuffer buffer;
    AdaptiveBufferEstimator estimator;
    BufferMode mode = BufferMode::Off;
    QString disabledReason;
    QLabel* videoLbl = nullptr;
    QLabel* subLbl = nullptr;
    QLabel* infoLbl = nullptr;
    QTimer tickTimer;
    int lastSubErrMs = 0;
    struct AudioOutImpl;
    std::unique_ptr<AudioOutImpl> audioOut;
    void onNewClient();
    void onClientData();
    void onTick();
    void parsePackets();
};

} // namespace yiban
