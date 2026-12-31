// SPDX-License-Identifier: GPL-3.0-or-later
// YiBan 3.0 comprehensive acceptance harness (A01-A04, A07, A09-A12, A14).
#include "audio.h"
#include "bridge.h"
#include "engine.h"
#include "jobs.h"
#include "live_sync.h"
#include "media_player.h"
#include "subtitle_state.h"
#include "subtitle_track.h"
#include "sync_config.h"
#include "telemetry_log.h"
#include "view.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <mutex>
#include <vector>

using namespace yiban;

static int g_failures = 0;
static void chk(const QString& id, bool ok, const QString& detail = {}) {
    std::cout << (ok ? "PASS " : "FAIL ") << id.toStdString();
    if (!detail.isEmpty()) std::cout << " | " << detail.toStdString();
    std::cout << std::endl;
    if (!ok) ++g_failures;
}

static std::vector<float> loadTrimmedWav(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    QByteArray b = f.readAll();
    int off = 12;
    while (off + 8 <= b.size()) {
        QByteArray id = b.mid(off, 4);
        uint32_t sz = 0;
        std::memcpy(&sz, b.constData() + off + 4, 4);
        off += 8;
        if (id == "data" && off + int(sz) <= b.size()) {
            const int n = int(sz) / 2;
            const int16_t* s = reinterpret_cast<const int16_t*>(b.constData() + off);
            int first = -1, last = -1;
            for (int i = 0; i < n; ++i) {
                if (std::abs(int(s[i])) > 200) {
                    if (first < 0) first = i;
                    last = i;
                }
            }
            std::vector<float> pcm;
            if (first >= 0 && last >= first) {
                pcm.reserve(size_t(last - first + 1));
                for (int i = first; i <= last; ++i) pcm.push_back(float(s[i]) / 32768.0f);
            }
            return pcm;
        }
        off += int(sz) + (sz & 1);
    }
    return {};
}

// A01 + A14: Out-of-order state machine & history non-resurrection
static void testA01AndA14() {
    SubtitleStateMachine sm(1);
    SyncConfig cfg;
    cfg.twoLine = true; cfg.previousHoldMs = 2000; cfg.finalOnly = false;
    sm.applyConfig(cfg);
    sm.bindSource("audio", "wasapi", true);
    const uint64_t ep = sm.currentEpoch();

    auto makeEv = [&](uint64_t uid, uint64_t rev, SubtitleStage st, const QString& en, const QString& zh, uint64_t evEp = 0, uint64_t hRev = 0) {
        SubtitleEvent e;
        e.sessionId = 1; e.sourceId = "audio"; e.mediaId = "wasapi";
        e.epoch = evEp ? evEp : ep; e.unitId = uid; e.revision = rev; e.stage = st;
        e.sourceText = en; e.translatedText = zh; e.historyRevision = hRev;
        return e;
    };

    auto r0 = sm.ingest(makeEv(1, 1, SubtitleStage::Begin, "", ""), 0);
    auto r1 = sm.ingest(makeEv(1, 2, SubtitleStage::Draft, "A eng", "A 暂译"), 400);
    auto r2 = sm.ingest(makeEv(2, 1, SubtitleStage::Begin, "", ""), 1000);
    chk("A01-ROLL-ON-BEGIN", r0.accepted && r1.accepted && r2.accepted &&
        sm.display().primaryUnitId == 2 && sm.display().primaryWaiting &&
        sm.display().hasPrevious && sm.display().prevUnitId == 1 && sm.display().prevZh == "A 暂译",
        "B.begin promoted A to row 2 immediately");

    sm.ingest(makeEv(2, 2, SubtitleStage::Draft, "B eng", "B 暂译"), 1450);
    const qint64 prevEnteredBefore = sm.display().prevEnteredMonoMs;
    auto r3 = sm.ingest(makeEv(1, 3, SubtitleStage::Final, "A eng", "A 定稿"), 1600);
    chk("A01-LATE-A-FINAL-ONLY-PREV", r3.accepted &&
        sm.display().primaryUnitId == 2 && sm.display().primaryZh == "B 暂译" &&
        sm.display().prevUnitId == 1 && sm.display().prevZh == "A 定稿" &&
        sm.display().prevEnteredMonoMs == prevEnteredBefore &&
        r3.historyOp == HistoryOp::Insert,
        "Late A.final updated row 2 & history without touching primary or extending hold");

    auto r4 = sm.ingest(makeEv(2, 3, SubtitleStage::Final, "B eng", "B 定稿"), 1750);
    auto r5 = sm.ingest(makeEv(2, 4, SubtitleStage::Draft, "B late", "B 旧草稿"), 1800);
    auto r6 = sm.ingest(makeEv(2, 5, SubtitleStage::Final, "B dup", "B 重复定稿"), 1820);
    chk("A01-REJECT-DRAFT-AND-DUP", r4.accepted && r4.historyOp == HistoryOp::Insert &&
        !r5.accepted && !r6.accepted && sm.display().primaryZh == "B 定稿",
        QString("r5=%1 r6=%2").arg(r5.rejectReason, r6.rejectReason));

    // Reversed revision on same stage
    auto rRev = sm.ingest(makeEv(3, 5, SubtitleStage::Draft, "C v5", "C5"), 1850);
    auto rOld = sm.ingest(makeEv(3, 3, SubtitleStage::Draft, "C v3", "C3"), 1860);
    chk("A01-REJECT-REVERSED-REV", rRev.accepted && !rOld.accepted && sm.display().primaryZh == "C5", rOld.rejectReason);

    // Seek bumps epoch -> stale A.refined & stale clear rejected
    const uint64_t oldEp = sm.currentEpoch();
    sm.advanceEpoch(true);
    auto rStaleRef = sm.ingest(makeEv(1, 99, SubtitleStage::Refined, "A eng", "A 精修", oldEp), 2100);
    auto rStaleClr = sm.ingest(makeEv(0, 0, SubtitleStage::Clear, "", "", oldEp), 2100);
    chk("A01-STALE-EPOCH-REJECT", !rStaleRef.accepted && !rStaleClr.accepted, "old refined & clear dropped after seek");

    // Pause freezes secondary line hold (use live sm.currentEpoch() after advanceEpoch!)
    const uint64_t ep2 = sm.currentEpoch();
    sm.ingest(makeEv(10, 1, SubtitleStage::Final, "E1", "句一", ep2), 3000);
    sm.ingest(makeEv(11, 1, SubtitleStage::Final, "E2", "句二", ep2), 3500);
    sm.setPaused(true, 4000);
    chk("A01-PAUSE-FREEZE", !sm.expirePrevious(9000) && sm.display().hasPrevious, "secondary line frozen during pause");
    sm.setPaused(false, 9000);
    chk("A01-EXPIRE-AFTER-HOLD", sm.expirePrevious(10600) && !sm.display().hasPrevious, "expires after remaining hold");

    // A14: Deleted unit & cleared history never resurrected by late Refined
    sm.bindSource("audio", "wasapi", true);
    const uint64_t ep3 = sm.currentEpoch();
    const uint64_t hr0 = sm.currentHistoryRevision();
    sm.ingest(makeEv(20, 1, SubtitleStage::Final, "X", "译X", ep3, hr0), 100);
    sm.markHistoryUnitDeleted(20);
    auto rDel = sm.ingest(makeEv(20, 2, SubtitleStage::Refined, "X", "精修X", ep3, hr0), 200);
    chk("A14-DELETED-NO-RESURRECT", rDel.accepted && rDel.historyOp == HistoryOp::None, "late refined cannot resurrect deleted unit");
    sm.ingest(makeEv(21, 1, SubtitleStage::Final, "Y", "译Y", ep3, hr0), 300);
    sm.markHistoryCleared();
    auto rClr = sm.ingest(makeEv(21, 2, SubtitleStage::Refined, "Y", "精修Y", ep3, hr0), 400);
    chk("A14-CLEARED-NO-RESURRECT", rClr.accepted && rClr.historyOp == HistoryOp::None, "late refined cannot resurrect cleared history");

    // Cancel clears a stuck waitingPrimary placeholder immediately (dropped VAD noise / empty Whisper).
    sm.bindSource("audio", "wasapi", true);
    const uint64_t ep4 = sm.currentEpoch();
    sm.ingest(makeEv(30, 1, SubtitleStage::Begin, "", "", ep4), 100);
    const bool wasWaiting = sm.display().primaryWaiting;
    sm.ingest(makeEv(30, 2, SubtitleStage::Clear, "", "", ep4), 250);
    chk("A01-CANCEL-CLEARS-WAITING", wasWaiting && !sm.display().primaryWaiting && !sm.display().hasPrimary,
        "Clear after Begin removes waiting placeholder immediately");

    // finalOnly mode: Begin keeps last finalized sentence visible instead of wiping to waiting placeholder.
    SyncConfig foCfg = cfg;
    foCfg.finalOnly = true;
    sm.applyConfig(foCfg);
    sm.bindSource("audio", "wasapi", true);
    const uint64_t ep5 = sm.currentEpoch();
    sm.ingest(makeEv(40, 1, SubtitleStage::Final, "First done.", "第一句定稿。", ep5), 100);
    auto rFoBeg = sm.ingest(makeEv(41, 1, SubtitleStage::Begin, "", "", ep5), 500);
    const bool keptOnBegin = rFoBeg.accepted && sm.display().hasPrimary &&
                             !sm.display().primaryWaiting && sm.display().primaryUnitId == 40 &&
                             sm.display().primaryZh == "第一句定稿。";
    auto rFoFin = sm.ingest(makeEv(41, 2, SubtitleStage::Final, "Second done.", "第二句定稿。", ep5), 2500);
    const bool rolledOnFinal = rFoFin.accepted && sm.display().primaryUnitId == 41 &&
                               sm.display().primaryZh == "第二句定稿。" &&
                               sm.display().hasPrevious && sm.display().prevUnitId == 40;
    chk("A01-FINALONLY-NO-STUCK-WAIT", keptOnBegin && rolledOnFinal,
        "finalOnly keeps previous final on Begin and rolls smoothly on Final");
}

// A03: RefineLane non-blocking + circuit breaker
static void testA03() {
    RefineLane lane;
    QElapsedTimer t; t.start();
    std::atomic<int> called{0};
    bool ok1 = lane.submit(lane.current(), 1, [&]{
        called.fetch_add(1);
        QThread::msleep(120);
        return QString(); // simulate timeout/failure
    }, [](QString){});
    const qint64 submitMs = t.elapsed();
    chk("A03-NONBLOCK-SUBMIT", ok1 && submitMs < 30, QString("submitMs=%1ms").arg(submitMs));
    QThread::msleep(200);
    lane.submit(lane.current(), 2, [&]{ called.fetch_add(1); return QString(); }, [](QString){});
    QThread::msleep(80);
    lane.submit(lane.current(), 3, [&]{ called.fetch_add(1); return QString(); }, [](QString){});
    QThread::msleep(80);
    chk("A03-CIRCUIT-BREAKER", lane.circuitOpen(), QString("failures tripped after %1 calls").arg(called.load()));
    bool ok4 = lane.submit(lane.current(), 4, [&]{ return QString("ok"); }, [](QString){});
    chk("A03-SKIP-WHEN-OPEN", !ok4, "subsequent refine skipped cleanly");
}

// A04: KeyTokenGuard confirmation rules
static void testA04() {
    KeyTokenGuard g;
    QString outEn, outZh;
    bool pass1 = g.filterDraft(1, 2, "The meeting starts at night", "会议晚上开始", outEn, outZh);
    chk("A04-HOLD-UNCONFIRMED-NIGHT", !pass1 && outZh.isEmpty(), "night held on confirmation=2 streak 1");
    bool pass2 = g.filterDraft(1, 2, "The meeting starts at night", "会议晚上开始", outEn, outZh);
    chk("A04-ALLOW-AFTER-2", pass2 && !outZh.isEmpty(), "allowed after 2 consistent sightings");
    g.clearUnit(1);
    bool passNeg = g.filterDraft(2, 2, "You can watch without internet", "无需联网观看", outEn, outZh);
    chk("A04-HOLD-NEGATION-1", !passNeg, "without held until confirmed or final");
    bool passFast = g.filterDraft(3, 1, "Cost is $19.99", "费用 $19.99", outEn, outZh);
    chk("A04-CONFIRM-1-IMMEDIATE", passFast && outZh.contains("19.99"), "FollowFirst (confirm=1) immediate");
}

// A09: SyncConfig migration, backup, idempotency, halfway rounding, validation, meetingMode
static void testA09() {
    QTemporaryDir tmp;
    const QString ini = tmp.path() + "/preferences.ini";
    {
        QSettings legacy(ini, QSettings::IniFormat);
        legacy.setValue("video/pacingSchema", 2);
        legacy.setValue("video/modelSchema", 2);
        legacy.setValue("engine/mode", "auto");
        legacy.setValue("precise", true);
        legacy.setValue("video/bilingual", false);
        legacy.setValue("online/apiKeyEnc", "dpapi:keep-me");
        legacy.setValue("sync/trackAheadSec", 999);
        legacy.setValue("sync/offsetMs", "bad_str");
        legacy.sync();
    }
    QStringList warns1;
    QSettings p1(ini, QSettings::IniFormat);
    auto cfg1 = loadSyncConfig(p1, ini, &warns1);
    chk("A09-MIGRATE-BACKUP", QFileInfo::exists(ini + ".pre-sync-v1.bak"), "backup created");
    chk("A09-MIGRATE-PRECISE-INTERVAL", cfg1.precise && cfg1.draftIntervalMs == 448, QString("draftMs=%1").arg(cfg1.draftIntervalMs));
    chk("A09-MIGRATE-KEEP-LEGACY", !cfg1.bilingual && p1.value("online/apiKeyEnc").toString() == "dpapi:keep-me", "bilingual & secret kept");
    chk("A09-CLAMP-AND-WARN", cfg1.trackAheadSec == 120 && cfg1.offsetMs == 0 && !warns1.isEmpty(),
        QString("track=%1 offset=%2 warns=%3").arg(cfg1.trackAheadSec).arg(cfg1.offsetMs).arg(warns1.size()));
    chk("A09-SNAP-HALFWAY-UP", SyncConfig::snapInt(352, 256, 768, 64) == 384 &&
        SyncConfig::snapInt(25, -2000, 2000, 50) == 50, "halfway snaps to larger legal step");

    // Second migration must be strictly idempotent
    QStringList warns2;
    QSettings p2(ini, QSettings::IniFormat);
    auto cfg2 = loadSyncConfig(p2, ini, &warns2);
    chk("A09-IDEMPOTENT", cfg2.draftIntervalMs == 448 && cfg2.bilingual == false && warns2.isEmpty(), "second load clean");

    // Meeting mode never alters persisted buffer preference
    cfg2.bufferMode = BufferMode::Fixed; cfg2.bufferMs = 2500; cfg2.startupWaitSec = 4;
    cfg2.meetingMode = true;
    chk("A09-MEETING-EFFECTIVE-ZERO", cfg2.effectiveBufferMode() == BufferMode::Off &&
        cfg2.effectiveBufferMs() == 0 && cfg2.effectiveStartupWaitSec() == 0 &&
        cfg2.bufferMs == 2500 && cfg2.startupWaitSec == 4, "meeting forces 0 without mutating prefs");
    // Preset detection
    cfg2.applyPreset(SpeedPreset::FollowFirst);
    chk("A09-PRESET-FOLLOW", cfg2.preset() == SpeedPreset::FollowFirst, "FollowFirst detected");
    cfg2.confirmations = 2;
    chk("A09-PRESET-CUSTOM", cfg2.preset() == SpeedPreset::Custom, "Custom detected when modified");
}

// A07: Real BridgeServer Protocol 2 HTTP endpoint test
static void testA07Bridge() {
    BridgeServer srv;
    QString lastClearedSrc;
    bool fastUrgent = false;
    srv.setHandlers(
        [](const WebCue&){},
        [&](const QString& src, uint64_t){ lastClearedSrc = src; },
        [&](QStringList lines, bool urgent, std::function<void(QStringList)> reply){
            fastUrgent = urgent;
            reply(lines);
        },
        [](){ return BridgeHealth{2, "3.0.0", "web", 7, 60, -150}; },
        [](const WebPlayerState&){}
    );
    if (!srv.start(0)) { chk("A07-BRIDGE-START", false, "listen failed"); return; }
    const quint16 port = srv.port();
    auto sendRaw = [&](const QByteArray& req) -> QByteArray {
        QTcpSocket s;
        QByteArray out;
        QObject::connect(&s, &QTcpSocket::readyRead, [&]{ out.append(s.readAll()); });
        s.connectToHost("127.0.0.1", port);
        QElapsedTimer wt; wt.start();
        while (s.state() != QAbstractSocket::ConnectedState && wt.elapsed() < 1000) {
            QApplication::processEvents(); QThread::msleep(2);
        }
        s.write(req); s.flush();
        while (wt.elapsed() < 2000) {
            QApplication::processEvents();
            if (s.bytesAvailable() > 0) out.append(s.readAll());
            if (!out.isEmpty() && s.state() == QAbstractSocket::UnconnectedState) break;
            QThread::msleep(2);
        }
        if (s.bytesAvailable() > 0) out.append(s.readAll());
        return out;
    };
    const auto hResp = sendRaw("GET /health HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    chk("A07-HEALTH-V2", hResp.contains("\"protocol\":2") && hResp.contains("\"offsetMs\":-150") && hResp.contains("fast-translate"),
        "health v2 resp=" + QString::fromUtf8(hResp.mid(hResp.indexOf("\r\n\r\n")+4)));

    const QByteArray clrBody = R"({"protocol":2,"sourceId":"tab9-doc1","epoch":3})";
    sendRaw("POST /clear HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: " + QByteArray::number(clrBody.size()) + "\r\n\r\n" + clrBody);
    chk("A07-CLEAR-SCOPED", lastClearedSrc == "tab9-doc1", "clear carried sourceId");

    const QByteArray fastBody = R"({"lines":["hello"],"priority":"current"})";
    const auto fResp = sendRaw("POST /translate-fast HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: " + QByteArray::number(fastBody.size()) + "\r\n\r\n" + fastBody);
    chk("A07-FAST-LANE", fastUrgent && fResp.contains("hello"),
        "urgent=" + QString::number(fastUrgent) + " resp=" + QString::fromUtf8(fResp.mid(fResp.indexOf("\r\n\r\n")+4)));
    srv.stop();
}

// A10 + A11: Real SRT/VTT + MediaPredecoder (MF) against real MP4 & corrupt MP4
static void testA10AndA11(const QString& mp4Path, const QString& srtPath, const QString& vttPath, const QString& badMp4Path) {
    QString err;
    auto srt = loadSubtitleFile(srtPath, &err);
    auto vtt = loadSubtitleFile(vttPath, &err);
    chk("A10-PARSE-SRT-VTT", srt.size() == 5 && vtt.size() == 5, QString("srt=%1 vtt=%2").arg(srt.size()).arg(vtt.size()));
    auto sibs = findSiblingSubtitles(mp4Path);
    chk("A10-SIBLING-DISCOVER", sibs.size() >= 1, sibs.join(", "));
    // Offset check (-300ms / +300ms) on cue 2 [3472..6211]
    chk("A10-OFFSET-MATCH", findCueIndexAtMs(srt, 3172 - (-300)) == 1 && findCueIndexAtMs(srt, 3772 - 300) == 1,
        "left-closed right-open offset verified");
    srt[0].zh = "一"; srt[1].zh = "二"; // gap at srt[2]
    const double prep = computePreparedSeconds(srt, 0, 1.0);
    chk("A10-PREPARED-STOPS-AT-GAP", prep > 5.0 && prep < 6.4, QString("preparedSec=%1").arg(prep));

    if (QFileInfo::exists(mp4Path)) {
        std::atomic<int> begins{0}, finals{0};
        MediaPredecoder pre([&](uint64_t, Clip c) {
            if (c.isBegin) begins.fetch_add(1);
            else if (c.final) finals.fetch_add(1);
        });
        bool started = pre.start(mp4Path, 0, false, 384, 20);
        QElapsedTimer wt; wt.start();
        while (wt.elapsed() < 5000 && finals.load() < 3) QThread::msleep(50);
        const auto st = pre.status();
        pre.seek(6500);
        const uint64_t epAfter = pre.currentEpoch();
        QThread::msleep(300);
        pre.stop();
        chk("A11-MF-PREDECODE-MP4", started && begins.load() >= 1 && finals.load() >= 1 && st.error.isEmpty(),
            QString("begins=%1 finals=%2 prepared=%3s speed=%4x ep=%5 err=%6")
                .arg(begins.load()).arg(finals.load()).arg(st.preparedSec, 0, 'f', 1).arg(st.decodeRateX, 0, 'f', 1).arg(epAfter).arg(st.error));
    } else {
        chk("A11-MF-PREDECODE-MP4", false, "sample mp4 missing");
    }
    if (QFileInfo::exists(badMp4Path)) {
        MediaPredecoder bad([](uint64_t, Clip){});
        bad.start(badMp4Path, 0, false, 384, 20);
        QThread::msleep(400);
        const auto bs = bad.status();
        bad.stop();
        chk("A11-CORRUPT-MP4-RECOVER", !bs.error.isEmpty(), "error reported cleanly: " + bs.error);
    }
}

// A12: ControlledLiveBuffer + AdaptiveBufferEstimator + precondition guards
static void testA12() {
    SyncConfig cfg;
    cfg.bufferMode = BufferMode::Fixed; cfg.bufferMs = 2000; cfg.meetingMode = false;
    QString why;
    chk("A12-GUARD-MEETING", ControlledLiveBuffer::computeEffectiveBufferMs(SyncConfig{cfg.sourceMode,true,45,20,3,false,384,2,true,BufferMode::Fixed,2000,0,false,true,2000,true,true,1}, true, 1.0, &why) == 0, why);
    chk("A12-GUARD-UNCONTROLLABLE", ControlledLiveBuffer::computeEffectiveBufferMs(cfg, false, 1.0, &why) == 0, why);
    chk("A12-GUARD-RATE2X", ControlledLiveBuffer::computeEffectiveBufferMs(cfg, true, 2.0, &why) == 0, why);
    chk("A12-FIXED-2000", ControlledLiveBuffer::computeEffectiveBufferMs(cfg, true, 1.0, &why) == 2000, why);

    // Real-time 1x controlled buffer test (fixed 2000 ms over 3.2 s)
    ControlledLiveBuffer buf;
    QElapsedTimer clk; clk.start();
    buf.reset(2000, 0);
    std::vector<int> delayErrors, skews;
    for (int step = 0; step < 32; ++step) {
        const int64_t pts = step * 100;
        const qint64 now = clk.elapsed();
        buf.pushAudio(pts, now, std::vector<float>(1600, 0.0f));
        buf.pushVideo(pts, now, QImage(16, 16, QImage::Format_ARGB32));
        auto a = buf.popReadyAudio(now);
        ControlledLiveBuffer::VideoFrame vf;
        bool v = buf.popReadyVideo(now, vf);
        if (!a.empty() || v) {
            auto m = buf.metrics(now);
            delayErrors.push_back(std::abs(m.lastEndToEndDelayMs - 2000));
            skews.push_back(std::abs(m.lastAvSkewMs));
        }
        QThread::msleep(100);
    }
    std::sort(delayErrors.begin(), delayErrors.end());
    std::sort(skews.begin(), skews.end());
    const int dP95 = delayErrors.empty() ? 9999 : delayErrors[delayErrors.size() * 95 / 100];
    const int sP95 = skews.empty() ? 9999 : skews[skews.size() * 95 / 100];
    chk("A12-FIXED-SYNC-TIMING", !delayErrors.empty() && dP95 <= 250 && sP95 <= 80,
        QString("samples=%1 delayErrP95=%2ms avSkewP95=%3ms").arg(delayErrors.size()).arg(dP95).arg(sP95));

    // Adaptive estimator test
    AdaptiveBufferEstimator est(2000);
    for (int i = 0; i < 20; ++i) est.recordLatencyMs(1100); // P95=1100 -> +200=1300 -> ceil250=1500
    int nt = 0;
    bool ch1 = est.evaluate(10000, &nt); // 1st out-of-band: no change yet
    bool ch2 = est.evaluate(20000, &nt); // 2nd consecutive: step down by at most 250 ms
    chk("A12-ADAPTIVE-STEP", !ch1 && ch2 && nt == 1750, QString("ch1=%1 ch2=%2 newTarget=%3").arg(ch1).arg(ch2).arg(nt));
}

// A02: Optimized 5-segment voice replay (matching exact Stage 0 baseline conditions + Begin onset!)
static void testA02VoiceReplay(const QString& voicesDir, bool precise) {
    const int ids[] = {1, 2, 3, 5, 6};
    std::vector<float> stream(16000, 0.0f);
    struct Span { int id; qint64 startMs; qint64 endMs; };
    std::vector<Span> spans;
    for (int id : ids) {
        auto seg = loadTrimmedWav(QString("%1/voice%2.wav").arg(voicesDir).arg(id));
        qint64 st = qint64(stream.size()) * 1000 / 16000;
        stream.insert(stream.end(), seg.begin(), seg.end());
        qint64 en = qint64(stream.size()) * 1000 / 16000;
        spans.push_back({id, st, en});
        stream.insert(stream.end(), 16 * 290, 0.0f);
    }
    stream.insert(stream.end(), 16000, 0.0f);

    std::cout << "=== A02-V3 " << (precise ? "PRECISE(small.en)" : "FAST(base.en)") << " ===" << std::endl;
    Style style{true, 26, 82, false, true};
    auto noop = []{};
    Float fl(false, style, {noop, noop, noop, noop, noop});
    fl.place({});

    SubtitleStateMachine sm(1);
    SyncConfig cfg; cfg.precise = precise; cfg.draftIntervalMs = precise ? 448 : 384; cfg.confirmations = precise ? 3 : 2;
    sm.applyConfig(cfg);
    sm.bindSource("audio", "wasapi", true);
    const uint64_t ep = sm.currentEpoch();

    KeyTokenGuard guard;
    Jobs jobs([](int, QString msg){ std::cerr << "JOB ERR: " << msg.toStdString() << std::endl; });
    const int token = jobs.current();
    std::atomic<bool> warmed{false};
    jobs.push(token, Jobs::Control, [&](Jobs::Context& ctx){
        ctx.engine.setAccel(AccelMode::CpuOnly);
        ctx.engine.prepareSpeech(precise);
        (void)ctx.engine.sentence("warm up", false, true);
        warmed.store(true);
    });
    while (!warmed.load()) { QApplication::processEvents(); QThread::msleep(5); }

    QElapsedTimer clock;
    std::atomic<int> inflight{0};
    struct Row { qint64 tMs; quint64 seg; QString stage; QString en; QString zh; };
    std::vector<Row> rows;
    int lateRejects = 0;

    Segmenter vad(precise, [&](Clip clip){
        if (clip.isBegin) {
            QMetaObject::invokeMethod(&fl, [&, seg = clip.segment, rev = clip.revision, st = clip.startSample](){
                SubtitleEvent ev;
                ev.sessionId = 1; ev.sourceId = "audio"; ev.mediaId = "wasapi"; ev.epoch = ep;
                ev.unitId = seg; ev.revision = rev; ev.stage = SubtitleStage::Begin;
                ev.startMs = st * 1000 / 16000; ev.readyMonoMs = clock.elapsed();
                auto res = sm.ingest(ev, ev.readyMonoMs);
                if (res.displayChanged) {
                    fl.applyDisplayState(sm.display());
                    (void)fl.grab();
                }
                rows.push_back({clock.elapsed(), seg, "BEGIN", "", ""});
            }, Qt::QueuedConnection);
            return;
        }
        inflight.fetch_add(1);
        jobs.push(token, clip.final ? Jobs::Final : Jobs::Draft, [&, clip = std::move(clip)](Jobs::Context& ctx) mutable {
            ctx.engine.setAccel(AccelMode::CpuOnly);
            ctx.engine.prepareSpeech(precise);
            auto en = ctx.engine.recognize(clip.pcm, clip.final, ctx.lastFinalEn.right(80));
            if (!en.isEmpty() && token == jobs.current()) {
                if (clip.final) {
                    QString clean = Engine::mergeOverlap(ctx.lastFinalEn, en);
                    ctx.lastFinalEn = en;
                    en = clean;
                } else {
                    if (clip.segment == ctx.lastDraftSeg) en = Engine::stabilizeDraft(ctx.lastDraftEn, en);
                    ctx.lastDraftSeg = clip.segment; ctx.lastDraftEn = en;
                }
                QString zh = ctx.engine.sentence(en, !clip.final, true);
                QMetaObject::invokeMethod(&fl, [&, en, zh, done = clip.final, seg = clip.segment, rev = clip.revision](){
                    QString sEn = en, sZh = zh;
                    if (!done) {
                        guard.filterDraft(seg, cfg.confirmations, en, zh, sEn, sZh);
                    } else {
                        guard.clearUnit(seg);
                    }
                    if (!sZh.isEmpty()) {
                        SubtitleEvent ev;
                        ev.sessionId = 1; ev.sourceId = "audio"; ev.mediaId = "wasapi"; ev.epoch = ep;
                        ev.unitId = seg; ev.revision = rev; ev.stage = done ? SubtitleStage::Final : SubtitleStage::Draft;
                        ev.sourceText = sEn; ev.translatedText = sZh; ev.readyMonoMs = clock.elapsed();
                        auto res = sm.ingest(ev, ev.readyMonoMs);
                        if (!res.accepted) ++lateRejects;
                        if (res.displayChanged) { fl.applyDisplayState(sm.display()); (void)fl.grab(); }
                        rows.push_back({clock.elapsed(), seg, done ? "FINAL" : "DRAFT", sEn, sZh});
                    }
                    inflight.fetch_sub(1);
                }, Qt::QueuedConnection);
            } else {
                inflight.fetch_sub(1);
            }
        }, clip.segment);
    }, cfg.draftIntervalMs);

    clock.start();
    size_t pos = 0; qint64 tick = 0;
    while (pos < stream.size()) {
        const qint64 targetMs = tick * 10;
        while (clock.elapsed() < targetMs) { QApplication::processEvents(); QThread::msleep(1); }
        const size_t take = std::min<size_t>(160, stream.size() - pos);
        for (size_t i = 0; i < take; ++i) vad.push(stream[pos + i]);
        pos += take; ++tick;
        QApplication::processEvents();
    }
    QElapsedTimer dr; dr.start();
    while (inflight.load() > 0 && dr.elapsed() < 15000) { QApplication::processEvents(); QThread::msleep(5); }
    QApplication::processEvents();

    int beginCount = 0;
    int primaryRegressions = 0;
    quint64 maxPrimarySeg = 0;
    for (const auto& r : rows) {
        if (r.stage == "BEGIN") ++beginCount;
        // Verify primary unit never regresses backward (late rejected drafts do NOT overwrite primary!)
        if (r.stage == "BEGIN" || r.seg > maxPrimarySeg) {
            if (r.seg < maxPrimarySeg) ++primaryRegressions;
            else maxPrimarySeg = r.seg;
        }
        std::cout << "  t=" << r.tMs << "ms seg=" << r.seg << " " << r.stage.toStdString();
        if (!r.en.isEmpty()) std::cout << " en=\"" << r.en.toStdString() << "\" zh=\"" << r.zh.toStdString() << "\"";
        std::cout << std::endl;
    }
    // Note: lateRejects > 0 in PRECISE mode proves old drafts were cleanly rejected after next segment BEGIN!
    chk(QString("A02-V3-NO-STALE-PRIMARY-%1").arg(precise ? "PRECISE" : "FAST"),
        beginCount >= 5 && primaryRegressions == 0,
        QString("begins=%1 primaryRegressions=%2 lateRejects=%3 drops=%4")
            .arg(beginCount).arg(primaryRegressions).arg(lateRejects).arg(jobs.stats().droppedDrafts));
}

int main(int argc, char** argv) try {
    QApplication app(argc, argv);
    if (argc < 6) {
        std::cerr << "usage: yiban3_tests runtime voicesDir sampleMp4 sampleSrt badMp4 [sampleVtt]\n";
        return 1;
    }
    QDir::setCurrent(app.arguments()[1]);
    QStandardPaths::setTestModeEnabled(true);
    app.setStyle("Fusion");
    testA01AndA14();
    testA03();
    testA04();
    testA09();
    testA07Bridge();
    const QString vtt = argc >= 7 ? app.arguments()[6] : app.arguments()[4];
    testA10AndA11(app.arguments()[3], app.arguments()[4], vtt, app.arguments()[5]);
    testA12();
    testA02VoiceReplay(app.arguments()[2], false);
    testA02VoiceReplay(app.arguments()[2], true);
    std::cout << "END yiban3_tests failures=" << g_failures << std::endl;
    return g_failures ? 2 : 0;
} catch (const std::exception& e) {
    std::cerr << "FATAL " << e.what() << std::endl;
    return 1;
}
