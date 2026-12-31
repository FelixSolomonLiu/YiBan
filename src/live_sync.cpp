// SPDX-License-Identifier: GPL-3.0-or-later
#include "live_sync.h"
#include "telemetry_log.h"
#include <QCloseEvent>
#include <QPixmap>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <ksmedia.h>
#include <wrl/client.h>

namespace yiban {
using Microsoft::WRL::ComPtr;

// Lightweight shared-mode WASAPI render sink for synchronized buffered audio output.
// Outputs 16 kHz mono float chunks resampled linearly to the system mix format.
struct ControlledLiveWindow::AudioOutImpl {
    HRESULT comHr = E_FAIL;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioRenderClient> render;
    UINT32 bufferFrames = 0;
    UINT32 mixRate = 48000;
    UINT32 mixCh = 2;
    bool mixFloat = true;
    bool active = false;

    bool init() {
        if (active) return true;
        comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ComPtr<IMMDeviceEnumerator> en;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) return false;
        ComPtr<IMMDevice> dev;
        if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev))) return false;
        if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.GetAddressOf())))) return false;
        WAVEFORMATEX* wf = nullptr;
        if (FAILED(client->GetMixFormat(&wf)) || !wf) return false;
        mixRate = wf->nSamplesPerSec ? wf->nSamplesPerSec : 48000;
        mixCh = wf->nChannels ? wf->nChannels : 2;
        mixFloat = (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT);
        if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
            auto* ext = reinterpret_cast<WAVEFORMATEXTENSIBLE*>(wf);
            mixFloat = (ext->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);
        }
        const HRESULT ihr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 2000000, 0, wf, nullptr);
        CoTaskMemFree(wf);
        if (FAILED(ihr) || !mixFloat) { client.Reset(); return false; }
        if (FAILED(client->GetBufferSize(&bufferFrames))) return false;
        if (FAILED(client->GetService(IID_PPV_ARGS(&render)))) return false;
        if (FAILED(client->Start())) return false;
        active = true;
        return true;
    }

    void writeMono16k(const std::vector<float>& pcm) {
        if (!active || !client || !render || pcm.empty()) return;
        UINT32 padding = 0;
        if (FAILED(client->GetCurrentPadding(&padding)) || padding >= bufferFrames) return;
        const UINT32 avail = bufferFrames - padding;
        const UINT32 outFrames = std::min<UINT32>(avail, UINT32(std::ceil(double(pcm.size()) * mixRate / 16000.0)));
        if (outFrames == 0) return;
        BYTE* dst = nullptr;
        if (FAILED(render->GetBuffer(outFrames, &dst)) || !dst) return;
        float* fdst = reinterpret_cast<float*>(dst);
        const double step = 16000.0 / double(mixRate);
        const size_t lastIdx = pcm.size() - 1;
        for (UINT32 i = 0; i < outFrames; ++i) {
            const double pos = i * step;
            const size_t i0 = std::min(lastIdx, size_t(pos));
            const size_t i1 = std::min(lastIdx, i0 + 1);
            const float frac = float(pos - double(i0));
            const float v = std::clamp(pcm[i0] + (pcm[i1] - pcm[i0]) * frac, -1.0f, 1.0f);
            for (UINT32 c = 0; c < mixCh; ++c) fdst[i * mixCh + c] = v;
        }
        (void)render->ReleaseBuffer(outFrames, 0);
    }

    void shutdown() {
        if (client && active) { (void)client->Stop(); }
        render.Reset();
        client.Reset();
        active = false;
        if (SUCCEEDED(comHr)) { CoUninitialize(); comHr = E_FAIL; }
    }
    ~AudioOutImpl() { shutdown(); }
};

// --- AdaptiveBufferEstimator ---

AdaptiveBufferEstimator::AdaptiveBufferEstimator(int initialMs)
    : currentTargetMs(SyncConfig::snapInt(initialMs, 500, 5000, 250)) {}

void AdaptiveBufferEstimator::reset(int initialMs) {
    samples.clear();
    currentTargetMs = SyncConfig::snapInt(initialMs, 500, 5000, 250);
    lastEvalMonoMs = 0;
    consecutiveOutOfBand = 0;
}

void AdaptiveBufferEstimator::recordLatencyMs(int latencyMs) {
    if (latencyMs < 0 || latencyMs > 30000) return;
    if (samples.size() >= maxSamples) samples.pop_front();
    samples.push_back(latencyMs);
}

bool AdaptiveBufferEstimator::evaluate(qint64 nowMonoMs, int* outNewTargetMs) {
    if (samples.size() < 20) return false;
    if (lastEvalMonoMs != 0 && (nowMonoMs - lastEvalMonoMs) < 10000) return false;
    lastEvalMonoMs = nowMonoMs;

    std::vector<int> sorted(samples.begin(), samples.end());
    std::sort(sorted.begin(), sorted.end());
    const size_t idx = std::min(sorted.size() - 1, size_t(std::ceil(sorted.size() * 0.95)) - 1);
    const int p95 = sorted[idx];
    const int rawDesired = p95 + 200;
    const int ceil250 = ((rawDesired + 249) / 250) * 250;
    const int desired = std::clamp(ceil250, 500, 5000);

    if (std::abs(desired - currentTargetMs) > 250) {
        consecutiveOutOfBand += 1;
        if (consecutiveOutOfBand >= 2) {
            consecutiveOutOfBand = 0;
            const int step = (desired > currentTargetMs) ? 250 : -250;
            currentTargetMs = std::clamp(currentTargetMs + step, 500, 5000);
            if (outNewTargetMs) *outNewTargetMs = currentTargetMs;
            return true;
        }
    } else {
        consecutiveOutOfBand = 0;
    }
    return false;
}

// --- ControlledLiveBuffer ---

int ControlledLiveBuffer::computeEffectiveBufferMs(const SyncConfig& cfg, bool isControllable, double rate, QString* reasonOut) {
    if (cfg.meetingMode) {
        if (reasonOut) *reasonOut = "本次会议模式强制缓冲为 0";
        return 0;
    }
    if (!isControllable) {
        if (reasonOut) *reasonOut = "当前来源不可控（无法同步延迟音画），实际为 0";
        return 0;
    }
    if (std::abs(rate - 1.0) > 0.01) {
        if (reasonOut) *reasonOut = "仅 1× 实时速率支持同步缓冲，当前实际为 0";
        return 0;
    }
    if (cfg.bufferMode == BufferMode::Off) {
        if (reasonOut) *reasonOut = "音画缓冲已关闭，实际为 0";
        return 0;
    }
    if (reasonOut) *reasonOut = QString("同步缓冲生效（目标 %1 ms）").arg(cfg.bufferMs);
    return SyncConfig::snapInt(cfg.bufferMs, 500, 5000, 250);
}

void ControlledLiveBuffer::reset(int initialBufferMs, qint64 /*nowMonoMs*/) {
    std::lock_guard<std::mutex> lk(mu);
    hasOrigin = false;
    originMonoMs = 0;
    originPtsMs = 0;
    effectiveBufMs = std::max(0, initialBufferMs);
    lastDelayMs = 0;
    lastSkewMs = 0;
    lastAudioPts = -1;
    lastVideoPts = -1;
    audioQ.clear();
    videoQ.clear();
}

void ControlledLiveBuffer::setTargetBufferMs(int nextMs) {
    std::lock_guard<std::mutex> lk(mu);
    effectiveBufMs = std::max(0, nextMs);
}

void ControlledLiveBuffer::pushAudio(int64_t ptsMs, qint64 arrivedMonoMs, std::vector<float> pcm) {
    std::lock_guard<std::mutex> lk(mu);
    if (!hasOrigin) {
        hasOrigin = true;
        originMonoMs = arrivedMonoMs;
        originPtsMs = ptsMs;
    }
    if (audioQ.size() >= maxAudioChunks) audioQ.pop_front();
    audioQ.push_back({ptsMs, arrivedMonoMs, std::move(pcm)});
}

void ControlledLiveBuffer::pushVideo(int64_t ptsMs, qint64 arrivedMonoMs, QImage img) {
    std::lock_guard<std::mutex> lk(mu);
    if (!hasOrigin) {
        hasOrigin = true;
        originMonoMs = arrivedMonoMs;
        originPtsMs = ptsMs;
    }
    if (videoQ.size() >= maxVideoFrames) videoQ.pop_front();
    videoQ.push_back({ptsMs, arrivedMonoMs, std::move(img)});
}

std::vector<ControlledLiveBuffer::AudioChunk> ControlledLiveBuffer::popReadyAudio(qint64 nowMonoMs) {
    std::lock_guard<std::mutex> lk(mu);
    std::vector<AudioChunk> ready;
    if (!hasOrigin) return ready;
    const int64_t duePts = originPtsMs + (nowMonoMs - originMonoMs) - effectiveBufMs;
    while (!audioQ.empty() && audioQ.front().ptsMs <= duePts) {
        auto c = std::move(audioQ.front());
        audioQ.pop_front();
        lastAudioPts = c.ptsMs;
        lastDelayMs = int(nowMonoMs - c.arrivedMonoMs);
        if (lastVideoPts >= 0) lastSkewMs = int(lastVideoPts - lastAudioPts);
        ready.push_back(std::move(c));
    }
    return ready;
}

bool ControlledLiveBuffer::popReadyVideo(qint64 nowMonoMs, VideoFrame& outFrame) {
    std::lock_guard<std::mutex> lk(mu);
    if (!hasOrigin || videoQ.empty()) return false;
    const int64_t duePts = originPtsMs + (nowMonoMs - originMonoMs) - effectiveBufMs;
    bool got = false;
    while (!videoQ.empty() && videoQ.front().ptsMs <= duePts) {
        outFrame = std::move(videoQ.front());
        videoQ.pop_front();
        lastVideoPts = outFrame.ptsMs;
        lastDelayMs = int(nowMonoMs - outFrame.arrivedMonoMs);
        if (lastAudioPts >= 0) lastSkewMs = int(lastVideoPts - lastAudioPts);
        got = true;
    }
    return got;
}

qint64 ControlledLiveBuffer::currentPresentMediaMs(qint64 nowMonoMs) const {
    std::lock_guard<std::mutex> lk(mu);
    if (!hasOrigin) return -1;
    return std::max<qint64>(0, originPtsMs + (nowMonoMs - originMonoMs) - effectiveBufMs);
}

LiveSyncMetrics ControlledLiveBuffer::metrics(qint64 /*nowMonoMs*/) const {
    std::lock_guard<std::mutex> lk(mu);
    return {
        effectiveBufMs, lastDelayMs, lastSkewMs, 0,
        lastAudioPts, lastVideoPts, audioQ.size(), videoQ.size(), {}
    };
}

// --- ControlledLiveWindow ---

ControlledLiveWindow::ControlledLiveWindow(Callbacks cb, QWidget* parent)
    : QWidget(parent, Qt::Window), callbacks(std::move(cb)) {
    setWindowTitle("译伴 3.0 · 可控直播同步接收端");
    resize(640, 440);
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(10, 10, 10, 10);
    lay->setSpacing(6);
    videoLbl = new QLabel("等待 127.0.0.1:18435 YLV1 实时流输入…\n（可用 tools/live_sender_ffmpeg.py 推送本地或网络流）", this);
    videoLbl->setAlignment(Qt::AlignCenter);
    videoLbl->setStyleSheet("background:#0b1020;color:#93a1c4;border-radius:10px;");
    videoLbl->setMinimumHeight(260);
    subLbl = new QLabel("", this);
    subLbl->setAlignment(Qt::AlignCenter);
    subLbl->setWordWrap(true);
    subLbl->setStyleSheet("background:#151b32;color:#f4f7ff;border-radius:8px;padding:8px;font-size:15px;font-weight:700;");
    infoLbl = new QLabel("待机", this);
    infoLbl->setStyleSheet("color:#64748b;font-size:11.5px;");
    lay->addWidget(videoLbl, 1);
    lay->addWidget(subLbl);
    lay->addWidget(infoLbl);
    connect(&server, &QTcpServer::newConnection, this, &ControlledLiveWindow::onNewClient);
    tickTimer.setInterval(20);
    connect(&tickTimer, &QTimer::timeout, this, &ControlledLiveWindow::onTick);
}

ControlledLiveWindow::~ControlledLiveWindow() { stop(); }

bool ControlledLiveWindow::startListening(quint16 port, const SyncConfig& cfg, double rate) {
    stop();
    mode = cfg.effectiveBufferMode();
    const int eff = ControlledLiveBuffer::computeEffectiveBufferMs(cfg, true, rate, &disabledReason);
    buffer.reset(eff, steadyMonoMs());
    estimator.reset(cfg.bufferMs);
    if (!server.listen(QHostAddress::LocalHost, port)) {
        infoLbl->setText("无法监听本地端口 " + QString::number(port));
        return false;
    }
    audioOut = std::make_unique<AudioOutImpl>();
    (void)audioOut->init();
    tickTimer.start();
    infoLbl->setText(QString("监听 127.0.0.1:%1 · %2").arg(server.serverPort()).arg(disabledReason));
    return true;
}

void ControlledLiveWindow::applyConfig(const SyncConfig& cfg, double rate) {
    mode = cfg.effectiveBufferMode();
    const int eff = ControlledLiveBuffer::computeEffectiveBufferMs(cfg, true, rate, &disabledReason);
    buffer.setTargetBufferMs(eff);
    infoLbl->setText(QString("监听 127.0.0.1:%1 · %2").arg(server.serverPort()).arg(disabledReason));
}

void ControlledLiveWindow::stop() {
    tickTimer.stop();
    if (audioOut) { audioOut->shutdown(); audioOut.reset(); }
    if (client) {
        QTcpSocket* c = client;
        client = nullptr;
        disconnect(c, nullptr, this, nullptr);
        c->abort();
        c->deleteLater();
    }
    if (server.isListening()) server.close();
    rxBuf.clear();
}

void ControlledLiveWindow::recordTranslationLatency(int latencyMs) {
    estimator.recordLatencyMs(latencyMs);
}

void ControlledLiveWindow::setOverlaySubtitle(const QString& zh, const QString& en, int targetStartMs) {
    subLbl->setText(en.isEmpty() ? zh : (zh + "\n" + en));
    const qint64 pm = buffer.currentPresentMediaMs(steadyMonoMs());
    if (targetStartMs >= 0 && pm >= 0) {
        lastSubErrMs = int(pm - targetStartMs);
    }
}

LiveSyncMetrics ControlledLiveWindow::currentMetrics() const {
    auto m = buffer.metrics(steadyMonoMs());
    m.lastSubtitleErrMs = lastSubErrMs;
    m.disabledReason = disabledReason;
    return m;
}

void ControlledLiveWindow::onNewClient() {
    while (server.hasPendingConnections()) {
        auto* s = server.nextPendingConnection();
        if (client) {
            QTcpSocket* old = client;
            client = nullptr;
            disconnect(old, nullptr, this, nullptr);
            old->abort();
            old->deleteLater();
        }
        client = s;
        rxBuf.clear();
        connect(s, &QTcpSocket::readyRead, this, &ControlledLiveWindow::onClientData);
        connect(s, &QTcpSocket::disconnected, this, [this, s] { if (client == s) client = nullptr; s->deleteLater(); });
    }
}

void ControlledLiveWindow::onClientData() {
    if (!client) return;
    rxBuf.append(client->readAll());
    parsePackets();
}

void ControlledLiveWindow::parsePackets() {
    const qint64 now = steadyMonoMs();
    while (rxBuf.size() >= 20) {
        if (std::memcmp(rxBuf.constData(), "YLV1", 4) != 0) {
            rxBuf.clear();
            return;
        }
        uint32_t kind = 0, len = 0;
        int64_t ptsMs = 0;
        std::memcpy(&kind, rxBuf.constData() + 4, 4);
        std::memcpy(&ptsMs, rxBuf.constData() + 8, 8);
        std::memcpy(&len, rxBuf.constData() + 16, 4);
        if (len > 16 * 1024 * 1024) { rxBuf.clear(); return; }
        if (rxBuf.size() < 20 + qint64(len)) return;
        const char* payload = rxBuf.constData() + 20;
        if (kind == 1 && len >= 4 && (len % 4) == 0) {
            std::vector<float> pcm(len / 4);
            std::memcpy(pcm.data(), payload, len);
            if (callbacks.onRawAudio) callbacks.onRawAudio(ptsMs, pcm);
            buffer.pushAudio(ptsMs, now, std::move(pcm));
        } else if (kind == 2 && len >= 8) {
            uint32_t w = 0, h = 0;
            std::memcpy(&w, payload, 4);
            std::memcpy(&h, payload + 4, 4);
            const size_t expected = 8 + size_t(w) * size_t(h) * 4;
            if (w > 0 && h > 0 && w <= 4096 && h <= 4096 && len == expected) {
                QImage img(reinterpret_cast<const uchar*>(payload + 8), int(w), int(h), int(w) * 4, QImage::Format_ARGB32);
                buffer.pushVideo(ptsMs, now, img.copy());
            }
        }
        rxBuf.remove(0, 20 + int(len));
    }
}

void ControlledLiveWindow::onTick() {
    const qint64 now = steadyMonoMs();
    if (mode == BufferMode::Adaptive) {
        int newTarget = 0;
        if (estimator.evaluate(now, &newTarget)) {
            buffer.setTargetBufferMs(newTarget);
        }
    }
    auto readyAudio = buffer.popReadyAudio(now);
    if (audioOut && audioOut->active) {
        for (const auto& chunk : readyAudio) {
            audioOut->writeMono16k(chunk.pcm);
        }
    }
    ControlledLiveBuffer::VideoFrame vf;
    if (buffer.popReadyVideo(now, vf) && !vf.img.isNull()) {
        videoLbl->setPixmap(QPixmap::fromImage(vf.img).scaled(videoLbl->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
    auto m = currentMetrics();
    infoLbl->setText(QString("缓冲 %1ms · 整体延迟 %2ms · 音画偏移 %3ms · 队列 A:%4 V:%5")
                         .arg(m.effectiveBufferMs).arg(m.lastEndToEndDelayMs).arg(m.lastAvSkewMs)
                         .arg(m.queuedAudioChunks).arg(m.queuedVideoFrames));
    if (callbacks.onPresentTick) {
        callbacks.onPresentTick(buffer.currentPresentMediaMs(now), m);
    }
}

void ControlledLiveWindow::closeEvent(QCloseEvent* e) {
    stop();
    if (callbacks.onClosed) callbacks.onClosed();
    e->accept();
}

} // namespace yiban
