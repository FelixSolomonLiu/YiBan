// SPDX-License-Identifier: GPL-3.0-or-later
#include "media_player.h"
#include <QCloseEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <vector>

#include <windows.h>
#include <dxgi.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfmediaengine.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <propvarutil.h>
#include <wrl/client.h>

namespace yiban {
using Microsoft::WRL::ComPtr;

namespace {

// Initialize Media Foundation once per process instead of churning MFStartup/MFShutdown per file
// (repeated MFShutdown cycles leak Media Foundation resolver / work-queue handles on Windows).
void ensureMfStarted() {
    static std::once_flag once;
    std::call_once(once, [] {
        (void)MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET);
    });
}

struct ComScope {
    HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ComScope() { ensureMfStarted(); }
    ~ComScope() {
        if (SUCCEEDED(comHr)) CoUninitialize();
    }
};

class EngineNotify final : public IMFMediaEngineNotify {
    std::atomic<ULONG> refs{1};
public:
    std::atomic<bool> ready{false};
    std::atomic<bool> ended{false};
    std::atomic<bool> hasError{false};
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == __uuidof(IMFMediaEngineNotify)) {
            *ppv = static_cast<IMFMediaEngineNotify*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return refs.fetch_add(1) + 1; }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG n = refs.fetch_sub(1) - 1;
        if (n == 0) delete this;
        return n;
    }
    STDMETHODIMP EventNotify(DWORD ev, DWORD_PTR, DWORD) override {
        if (ev == MF_MEDIA_ENGINE_EVENT_LOADEDMETADATA || ev == MF_MEDIA_ENGINE_EVENT_CANPLAY) ready.store(true);
        else if (ev == MF_MEDIA_ENGINE_EVENT_ENDED) ended.store(true);
        else if (ev == MF_MEDIA_ENGINE_EVENT_PLAYING) ended.store(false);
        else if (ev == MF_MEDIA_ENGINE_EVENT_ERROR) hasError.store(true);
        return S_OK;
    }
};

QString friendlyMfError(HRESULT hr) {
    const unsigned code = unsigned(hr);
    switch (code) {
    case 0xC00D3E84: return "文件格式无效或已损坏 (0xc00d3e84)";
    case 0xC00D5212: return "系统缺少该视频/音频编码解码器 (0xc00d5212，如 HEVC/VP9/MKV)";
    case 0xC00D36C4: return "不支持该媒体封装格式 (0xc00d36c4)";
    case 0x80070002: return "找不到视频文件 (0x80070002)";
    case 0x80070005: return "无权访问该视频文件 (0x80070005)";
    default: return QString("无法打开媒体文件 (0x%1)").arg(code, 0, 16);
    }
}

QString fmtTime(qint64 ms) {
    if (ms < 0) ms = 0;
    const qint64 sec = ms / 1000;
    return QString("%1:%2").arg(sec / 60, 2, 10, QChar('0')).arg(sec % 60, 2, 10, QChar('0'));
}

} // namespace

// --- MediaPredecoder ---

MediaPredecoder::MediaPredecoder(SegmentCallback onClip)
    : callback(std::move(onClip)) {}

MediaPredecoder::~MediaPredecoder() { stop(); }

// Reject obviously truncated/invalid container files before hitting Windows mfreadwrite.dll,
// which leaks 2 OS handles per failed MP4 source-reader creation.
bool hasPlausibleMediaHeader(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QByteArray hdr = f.read(16);
    if (hdr.size() < 16) return false;
    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext == "mp4" || ext == "m4a" || ext == "mov" || ext == "m4v") {
        const QByteArray box = hdr.mid(4, 4);
        if (box != "ftyp" && box != "moov" && box != "mdat" && box != "wide" && box != "free" && box != "skip") {
            return false;
        }
    }
    return true;
}

bool MediaPredecoder::start(const QString& filePath, qint64 startMs, bool precise, int draftIntervalMs, int audioAheadSec) {
    stop();
    if (!QFileInfo::exists(filePath)) {
        std::lock_guard<std::mutex> lk(mu);
        stat.error = "找不到视频文件";
        return false;
    }
    if (!hasPlausibleMediaHeader(filePath)) {
        std::lock_guard<std::mutex> lk(mu);
        stat = PredecodeStatus{};
        stat.error = "媒体文件头无效或已损坏";
        return false;
    }
    mediaPath = filePath;
    preciseMode.store(precise);
    draftMs.store(draftIntervalMs);
    aheadSec.store(std::clamp(audioAheadSec, 5, 60));
    playheadMs.store(std::max<qint64>(0, startMs));
    seekRequestMs.store(startMs > 0 ? startMs : -1);
    epoch.fetch_add(1);
    {
        std::lock_guard<std::mutex> lk(mu);
        stat = PredecodeStatus{};
    }
    running.store(true);
    worker = std::jthread([this](std::stop_token st) { run(st); });
    return true;
}

void MediaPredecoder::stop() {
    running.store(false);
    worker = std::jthread();
}

void MediaPredecoder::updatePlayhead(qint64 phMs, double r, int audioAheadSec) {
    playheadMs.store(std::max<qint64>(0, phMs));
    rate.store(std::clamp(r, 0.25, 4.0));
    aheadSec.store(std::clamp(audioAheadSec, 5, 60));
}

void MediaPredecoder::seek(qint64 targetMs) {
    epoch.fetch_add(1);
    playheadMs.store(std::max<qint64>(0, targetMs));
    seekRequestMs.store(std::max<qint64>(0, targetMs));
}

PredecodeStatus MediaPredecoder::status() const {
    std::lock_guard<std::mutex> lk(mu);
    return stat;
}

void MediaPredecoder::run(std::stop_token st) {
    ComScope com;
    if (FAILED(com.comHr) && com.comHr != RPC_E_CHANGED_MODE) {
        std::lock_guard<std::mutex> lk(mu);
        stat.error = "COM 初始化失败";
        return;
    }
    ComPtr<IMFSourceReader> reader;
    HRESULT hr = MFCreateSourceReaderFromURL(mediaPath.toStdWString().c_str(), nullptr, &reader);
    if (FAILED(hr) || !reader) {
        reader.Reset();
        std::lock_guard<std::mutex> lk(mu);
        stat.error = friendlyMfError(hr);
        return;
    }
    hr = reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
    hr = reader->SetStreamSelection(MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE);
    if (FAILED(hr)) {
        std::lock_guard<std::mutex> lk(mu);
        stat.error = "媒体文件不包含可解码音轨";
        return;
    }
    ComPtr<IMFMediaType> outType;
    if (FAILED(MFCreateMediaType(&outType)) ||
        FAILED(outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio)) ||
        FAILED(outType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float)) ||
        FAILED(outType->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 1)) ||
        FAILED(outType->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, 16000)) ||
        FAILED(outType->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 32))) {
        std::lock_guard<std::mutex> lk(mu);
        stat.error = "无法配置 16 kHz 单声道预解码输出";
        return;
    }
    hr = reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, outType.Get());
    if (FAILED(hr)) {
        // Fallback: ask for native Float and resample linearly to 16 kHz mono.
        ComPtr<IMFMediaType> natType;
        outType.Reset();
        if (FAILED(MFCreateMediaType(&outType)) ||
            FAILED(outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio)) ||
            FAILED(outType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float)) ||
            FAILED(reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, outType.Get())) ||
            FAILED(reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, &natType))) {
            std::lock_guard<std::mutex> lk(mu);
            stat.error = QString("无法协商音频解码格式 (0x%1)").arg(unsigned(hr), 0, 16);
            return;
        }
    }
    ComPtr<IMFMediaType> actual;
    UINT32 srcRate = 16000, srcCh = 1;
    if (SUCCEEDED(reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, &actual)) && actual) {
        (void)actual->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &srcRate);
        (void)actual->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &srcCh);
    }
    if (srcRate == 0) srcRate = 16000;
    if (srcCh == 0) srcCh = 1;

    uint64_t activeEp = epoch.load();
    auto makeSegmenter = [&](uint64_t ep) {
        return std::make_unique<Segmenter>(preciseMode.load(), [this, ep](Clip clip) {
            if (ep == epoch.load() && callback) {
                callback(ep, std::move(clip));
            }
        }, draftMs.load());
    };
    auto seg = makeSegmenter(activeEp);
    double resampleAcc = 0.0;
    const double resampleStep = double(srcRate) / 16000.0;
    qint64 decodedMs = 0;
    auto wallStart = std::chrono::steady_clock::now();
    qint64 mediaStartMs = 0;
    bool eof = false;

    while (!st.stop_requested() && running.load()) {
        const qint64 reqSeek = seekRequestMs.exchange(-1);
        if (reqSeek >= 0) {
            PROPVARIANT pos{};
            pos.vt = VT_I8;
            pos.hVal.QuadPart = reqSeek * 10000LL;
            (void)reader->SetCurrentPosition(GUID_NULL, pos);
            activeEp = epoch.load();
            seg = makeSegmenter(activeEp);
            decodedMs = reqSeek;
            mediaStartMs = reqSeek;
            wallStart = std::chrono::steady_clock::now();
            resampleAcc = 0.0;
            eof = false;
        }
        const double curRate = rate.load();
        const qint64 ph = playheadMs.load();
        const qint64 maxTargetMs = ph + qint64(aheadSec.load() * 1000.0 * std::max(1.0, curRate));
        if (eof || decodedMs >= maxTargetMs) {
            {
                std::lock_guard<std::mutex> lk(mu);
                stat.eof = eof;
                stat.decodedUntilMs = decodedMs;
                stat.preparedSec = std::max(0.0, double(decodedMs - ph) / 1000.0 / std::max(0.25, curRate));
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
            continue;
        }

        DWORD streamIdx = 0, flags = 0;
        LONGLONG ts100ns = 0;
        ComPtr<IMFSample> sample;
        hr = reader->ReadSample(MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, &streamIdx, &flags, &ts100ns, &sample);
        if (FAILED(hr)) {
            std::lock_guard<std::mutex> lk(mu);
            stat.error = QString("音频预解码读取失败 (0x%1)").arg(unsigned(hr), 0, 16);
            break;
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
            seg->flush();
            eof = true;
            continue;
        }
        if (!sample) continue;
        decodedMs = std::max(decodedMs, qint64(ts100ns / 10000LL));

        ComPtr<IMFMediaBuffer> buf;
        if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buf)) && buf) {
            BYTE* ptr = nullptr;
            DWORD len = 0;
            if (SUCCEEDED(buf->Lock(&ptr, nullptr, &len)) && ptr && len >= 4) {
                const size_t totalFloats = len / sizeof(float);
                const size_t frames = totalFloats / srcCh;
                const float* data = reinterpret_cast<const float*>(ptr);
                if (srcRate == 16000 && srcCh == 1) {
                    for (size_t i = 0; i < frames; ++i) seg->push(data[i]);
                } else {
                    while (size_t(resampleAcc) < frames) {
                        const size_t idx = size_t(resampleAcc);
                        float mono = 0.0f;
                        for (UINT32 c = 0; c < srcCh; ++c) mono += data[idx * srcCh + c];
                        seg->push(mono / float(srcCh));
                        resampleAcc += resampleStep;
                    }
                    resampleAcc -= double(frames);
                }
                buf->Unlock();
            }
        }
        const double wallSec = std::max(0.05, std::chrono::duration<double>(std::chrono::steady_clock::now() - wallStart).count());
        const double mediaSec = std::max(0.0, double(decodedMs - mediaStartMs) / 1000.0);
        const double speedX = mediaSec / wallSec;
        std::lock_guard<std::mutex> lk(mu);
        stat.decodedUntilMs = decodedMs;
        stat.decodeRateX = speedX;
        stat.preparedSec = std::max(0.0, double(decodedMs - ph) / 1000.0 / std::max(0.25, curRate));
        stat.degraded = (wallSec > 0.5 && speedX < curRate);
    }
}

// --- LocalMediaWindow ---

struct LocalMediaWindow::EngineImpl {
    ComScope mf;
    ComPtr<IMFMediaEngine> engine;
    EngineNotify* notify = nullptr;
    void releaseEngine() {
        if (engine) {
            engine->Shutdown();
            engine.Reset();
        }
        if (notify) {
            notify->Release();
            notify = nullptr;
        }
    }
    ~EngineImpl() { releaseEngine(); }
};

LocalMediaWindow::LocalMediaWindow(Callbacks cb, QWidget* parent)
    : QWidget(parent, Qt::Window), callbacks(std::move(cb)), impl(std::make_unique<EngineImpl>()) {
    setWindowTitle("译伴 3.0 · 本地视频播放器");
    resize(800, 500);
    setMinimumSize(480, 300);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    videoHost = new QWidget(this);
    videoHost->setAttribute(Qt::WA_NativeWindow, true);
    videoHost->setStyleSheet("background:#0b1020;");
    root->addWidget(videoHost, 1);

    auto* bar = new QWidget(this);
    bar->setObjectName("playerBar");
    bar->setStyleSheet(
        "#playerBar{background:#12172b;border-top:1px solid #263057;color:#e6ecff;}"
        "QLabel{background:transparent;color:#d5dff8;font-size:12px;}"
        "QPushButton{background:#594df1;color:white;border:0;border-radius:8px;padding:5px 12px;font-size:12.5px;font-weight:700;}"
        "QPushButton:hover{background:#6b60f8;}"
        "QComboBox{background:#1b2240;color:#eef2ff;border:1px solid #303963;border-radius:7px;padding:4px 10px;font-size:12px;}"
        "QComboBox:hover{border-color:#594df1;}"
        "QComboBox QAbstractItemView{background:#1b2240;color:#eef2ff;selection-background-color:#594df1;border:1px solid #303963;}"
        "QSlider{height:18px;background:transparent;border:0;}"
        "QSlider::groove:horizontal{height:4px;border-radius:2px;background:#2a345c;border:0;}"
        "QSlider::sub-page:horizontal{height:4px;border-radius:2px;background:qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 #594df1,stop:1 #14b8a6);}"
        "QSlider::handle:horizontal{width:12px;height:12px;margin:-4px 0;border-radius:6px;background:white;border:2px solid #594df1;}");
    auto* bl = new QVBoxLayout(bar);
    bl->setContentsMargins(12, 7, 12, 9);
    bl->setSpacing(6);

    seekSlider = new QSlider(Qt::Horizontal, bar);
    seekSlider->setRange(0, 1000);
    connect(seekSlider, &QSlider::sliderPressed, this, [this] { userDragging = true; });
    connect(seekSlider, &QSlider::sliderReleased, this, [this] {
        userDragging = false;
        const qint64 dur = durationMs();
        if (dur > 0) seekMs(qint64(double(seekSlider->value()) / 1000.0 * dur));
    });
    bl->addWidget(seekSlider);

    auto* ctrl = new QHBoxLayout;
    playBtn = new QPushButton("播放", bar);
    playBtn->setFixedWidth(64);
    connect(playBtn, &QPushButton::clicked, this, [this] {
        if (isPlaying()) pause(); else play();
    });
    timeLbl = new QLabel("00:00 / 00:00", bar);
    rateBox = new QComboBox(bar);
    for (const double r : {0.5, 1.0, 1.5, 2.0}) rateBox->addItem(QString("%1×").arg(r), r);
    rateBox->setCurrentIndex(1);
    connect(rateBox, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        setRate(rateBox->currentData().toDouble());
    });
    trackBox = new QComboBox(bar);
    trackBox->setMinimumWidth(140);
    connect(trackBox, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        const QString d = trackBox->currentData().toString();
        if (d == "__pick__") {
            const QString p = QFileDialog::getOpenFileName(this, "选择 SRT/VTT 字幕", QString(), "字幕 (*.srt *.vtt)");
            if (!p.isEmpty()) {
                subtitlePath = p;
                if (callbacks.onTrackSelected) callbacks.onTrackSelected(p);
            }
            return;
        }
        subtitlePath = d;
        if (callbacks.onTrackSelected) callbacks.onTrackSelected(d);
    });
    statusLbl = new QLabel("就绪", bar);
    statusLbl->setStyleSheet("color:#9fb0d6;font-size:11.5px;");
    ctrl->addWidget(playBtn);
    ctrl->addWidget(timeLbl);
    ctrl->addWidget(rateBox);
    ctrl->addWidget(trackBox);
    ctrl->addWidget(statusLbl, 1);
    bl->addLayout(ctrl);
    root->addWidget(bar);

    pollTimer.setInterval(50);
    connect(&pollTimer, &QTimer::timeout, this, &LocalMediaWindow::pollClock);
    startupTimer.setSingleShot(true);
    connect(&startupTimer, &QTimer::timeout, this, [this] {
        if (waitingStartup) {
            waitingStartup = false;
            play();
        }
    });
}

LocalMediaWindow::~LocalMediaWindow() {
    pollTimer.stop();
    startupTimer.stop();
}

bool LocalMediaWindow::openFile(const QString& path, const QString& explicitSubPath, int startupWaitSec) {
    if (!QFileInfo::exists(path)) {
        statusLbl->setText("找不到视频文件");
        return false;
    }
    videoPath = path;
    setWindowTitle("译伴 3.0 · " + QFileInfo(path).fileName());

    trackBox->blockSignals(true);
    trackBox->clear();
    trackBox->addItem("无字幕（音频预解码）", QString());
    const QStringList sibs = findSiblingSubtitles(path);
    for (const auto& s : sibs) trackBox->addItem(QFileInfo(s).fileName(), s);
    if (!explicitSubPath.isEmpty() && !sibs.contains(explicitSubPath)) {
        trackBox->addItem(QFileInfo(explicitSubPath).fileName(), explicitSubPath);
    }
    trackBox->addItem("手选字幕文件…", "__pick__");
    subtitlePath = !explicitSubPath.isEmpty() ? explicitSubPath : (sibs.isEmpty() ? QString() : sibs.front());
    trackBox->setCurrentIndex(std::max(0, trackBox->findData(subtitlePath)));
    trackBox->blockSignals(false);

    impl->releaseEngine();

    ComPtr<IMFMediaEngineClassFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (FAILED(hr) || !factory) {
        statusLbl->setText("系统 Media Foundation 不可用");
        return false;
    }
    ComPtr<IMFAttributes> attrs;
    if (FAILED(MFCreateAttributes(&attrs, 2))) return false;
    impl->notify = new EngineNotify();
    attrs->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, impl->notify);
    attrs->SetUINT64(MF_MEDIA_ENGINE_PLAYBACK_HWND, static_cast<UINT64>(videoHost->winId()));
    attrs->SetUINT32(MF_MEDIA_ENGINE_VIDEO_OUTPUT_FORMAT, DXGI_FORMAT_B8G8R8A8_UNORM);
    hr = factory->CreateInstance(0, attrs.Get(), &impl->engine);
    if (FAILED(hr) || !impl->engine) {
        statusLbl->setText(friendlyMfError(hr));
        return false;
    }
    const QString url = QUrl::fromLocalFile(QFileInfo(path).absoluteFilePath()).toString();
    BSTR bstr = SysAllocString(reinterpret_cast<const OLECHAR*>(url.utf16()));
    hr = impl->engine->SetSource(bstr);
    SysFreeString(bstr);
    if (FAILED(hr)) {
        statusLbl->setText("无法加载视频文件（可能不支持该编码/封装）");
        return false;
    }
    updateVideoRect();
    pollTimer.start();
    waitingStartup = (startupWaitSec > 0);
    if (waitingStartup) {
        startupTimer.start(std::clamp(startupWaitSec, 0, 10) * 1000);
        statusLbl->setText(QString("准备首批字幕/音频（最多等待 %1 s）…").arg(startupWaitSec));
    } else {
        startupTimer.stop();
        statusLbl->setText(subtitlePath.isEmpty() ? "已加载（音频预解码）" : "已关联 " + QFileInfo(subtitlePath).fileName());
    }
    return true;
}

void LocalMediaWindow::notifyFirstReady() {
    if (waitingStartup) {
        waitingStartup = false;
        startupTimer.stop();
        play();
    }
}

void LocalMediaWindow::play() {
    if (impl->engine) {
        impl->engine->Play();
        playBtn->setText("暂停");
    }
}

void LocalMediaWindow::pause() {
    if (impl->engine) {
        impl->engine->Pause();
        playBtn->setText("播放");
    }
}

void LocalMediaWindow::seekMs(qint64 targetMs) {
    if (!impl->engine) return;
    const double sec = std::max(0.0, double(targetMs) / 1000.0);
    impl->engine->SetCurrentTime(sec);
    if (callbacks.onSeek) callbacks.onSeek(targetMs);
}

void LocalMediaWindow::setRate(double r) {
    if (!impl->engine) return;
    impl->engine->SetPlaybackRate(std::clamp(r, 0.25, 4.0));
}

void LocalMediaWindow::setPreparedDisplay(double pSec, bool deg, const QString& extra) {
    preparedSec = pSec;
    degraded = deg;
    extraInfo = extra;
}

qint64 LocalMediaWindow::positionMs() const {
    if (!impl->engine) return 0;
    const double t = impl->engine->GetCurrentTime();
    return std::isfinite(t) && t >= 0 ? qint64(t * 1000.0) : 0;
}

qint64 LocalMediaWindow::durationMs() const {
    if (!impl->engine) return 0;
    const double d = impl->engine->GetDuration();
    return std::isfinite(d) && d > 0 ? qint64(d * 1000.0) : 0;
}

bool LocalMediaWindow::isPlaying() const {
    return impl->engine && !impl->engine->IsPaused() && !impl->engine->IsEnded();
}

bool LocalMediaWindow::isEnded() const {
    return impl->engine && (impl->engine->IsEnded() || (impl->notify && impl->notify->ended.load()));
}

double LocalMediaWindow::playbackRate() const {
    if (!impl->engine) return 1.0;
    const double r = impl->engine->GetPlaybackRate();
    return std::isfinite(r) && r > 0 ? r : 1.0;
}

void LocalMediaWindow::updateVideoRect() {
    ComPtr<IMFMediaEngineEx> ex;
    if (impl->engine && SUCCEEDED(impl->engine.As(&ex)) && videoHost) {
        const double dpr = devicePixelRatioF();
        RECT rc{0, 0, int(videoHost->width() * dpr), int(videoHost->height() * dpr)};
        ex->UpdateVideoStream(nullptr, &rc, nullptr);
    }
}

void LocalMediaWindow::pollClock() {
    const qint64 pos = positionMs();
    const qint64 dur = durationMs();
    if (!userDragging && dur > 0) {
        seekSlider->blockSignals(true);
        seekSlider->setValue(int(std::clamp<qint64>(pos * 1000 / dur, 0, 1000)));
        seekSlider->blockSignals(false);
    }
    timeLbl->setText(fmtTime(pos) + " / " + fmtTime(dur));
    playBtn->setText(isPlaying() ? "暂停" : "播放");
    QString err;
    if (impl->notify && impl->notify->hasError.load()) err = "媒体解码错误（请检查编码或文件是否损坏）";
    QString st = err.isEmpty()
        ? QString("已备 %1s%2%3").arg(preparedSec, 0, 'f', 1).arg(degraded ? " · 预读不足" : "").arg(extraInfo.isEmpty() ? QString() : " · " + extraInfo)
        : err;
    statusLbl->setText(st);
    if (callbacks.onClock) {
        callbacks.onClock(pos, isPlaying(), playbackRate(), subtitlePath, preparedSec, degraded, err);
    }
}

void LocalMediaWindow::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    updateVideoRect();
}

void LocalMediaWindow::closeEvent(QCloseEvent* e) {
    pollTimer.stop();
    startupTimer.stop();
    pause();
    impl->releaseEngine();
    if (callbacks.onClosed) callbacks.onClosed();
    e->accept();
}

} // namespace yiban
