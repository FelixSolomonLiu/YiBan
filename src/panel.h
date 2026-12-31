#pragma once
#include "jobs.h"
#include "audio.h"
#include "view.h"
#include "bridge.h"
#include "online.h"
#include "local_llm.h"
#include "secrets.h"
#include "sync_config.h"
#include "subtitle_state.h"
#include "subtitle_track.h"
#include "media_player.h"
#include "live_sync.h"
#include "telemetry_log.h"
#include <QSystemTrayIcon>
#include <QSettings>
#include <QPlainTextEdit>
#include <QComboBox>
#include <QPointer>
#include <QScreen>
#include <QScrollArea>
#include <QMenu>
#include <QLineEdit>
#include <QSizeGrip>
#include <QElapsedTimer>
#include <QVariantAnimation>
#include <atomic>
#include <mutex>

namespace yiban {
struct HistoryItem {
    QString en, zh, kind;
    qint64 ms=0;
    qint64 endMs=0;
    uint64_t unitId=0;
    uint64_t historyRev=0;
};
class Panel:public QWidget{
    enum Mode {Video,Web,Text};
    Mode mode=Video;
    bool live=false,paused=false,closing=false,textComplete=false;
    QString lastHistoryPage;
    std::atomic<int> historyRevision=0;
    std::atomic<bool> skipDrafts=false;
    bool captureExcluded=false,selectingPending=false;
    bool mainExcludeCapture=false;
    bool darkMode=false;
    bool kbFocus=false;
    bool previewAudioOn=false;
    std::atomic<bool> webCueActive=false;
    std::atomic<qint64> webCueAtMs=0;
    std::atomic<bool> llmForText=false;
    std::atomic<EngineMode> engineMode=EngineMode::Auto;
    std::atomic<AccelMode> accelMode=AccelMode::Auto;
    std::atomic<TranslatorKind> translatorKind=TranslatorKind::LocalLlm;
    SyncConfigStore syncStore;
    SubtitleStateMachine subState;
    KeyTokenGuard tokenGuard;
    PerfEventLog perfLog;
    std::atomic<uint64_t> nextUnitId{1};
    std::atomic<uint64_t> sessionSeq{1};
    std::atomic<bool> launchedByExtension{false};
    std::atomic<bool> extAudioAuthorized{false};
    std::atomic<bool> audioCaptureRunning{false};
    std::atomic<int> webMissedTicks{0};
    std::atomic<int> webHealthyRecoveryTicks{0};
    QString webSourceId, webVideoId, webTrackMode;
    uint64_t webLastEpoch=0, webLastSeq=0;
    bool webHasHealthyTrack=false, webPlaying=false;
    qint64 webStateAtMs=0;
    double webPreparedSec=0.0, webRate=1.0;
    QStringList configWarnings;
    QString preferredLlmModel;
    QString hotkeySeqs[4]={"Ctrl+F8","Ctrl+F9","Ctrl+F10","Ctrl+F11"};
    mutable std::mutex cfgLock;
    OnlineConfig onlineCfg;
    BridgeServer bridge;
    LocalLlmServer localLlm;
    QString lastWebCueEn;
    HWND targetWindow=nullptr;
    QString targetAppName;
    QPoint targetOffset{};
    QElapsedTimer sessionClock;
    QVariantAnimation* tabAnim=nullptr;
    float tabSlide=0.f;
    QMetaObject::Connection workAreaChanged;
    void refreshDevices();
    void fitWindow();
    void activateSession();
    void toggleAudioPreview();
    void stopAudioPreview();
    void openGlossary(QString prefillEn={});
    void openSettings(int initialTab = 0);
    void openDownloader();
    void openOpacityPopup();
    void applyTheme();
    QString dialogStyleSheet() const;
    void registerHotkeys(bool notifyConflicts=false);
    void setupBridge();
    void syncLocalLlm(bool forceRestart=false);
    void refreshDevHint();
    OnlineConfig activeTranslatorConfig() const;
    void importTextFile(QString path={});
    void updateCharCount();
    bool eventFilter(QObject*,QEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    Style styles[2]={{true,26,82},{true,18,92}};
    bool hotkeys[4]{};
    QSettings prefs;
    QPixmap lake;
    QPushButton* tabs[3]{};
    QPushButton *run=nullptr,*dual[2][2]{};
    QWidget* dualShell[2]{};
    QPushButton *quickFinal=nullptr,*quickTwoLine=nullptr,*quickThrough=nullptr,*previewBtn=nullptr,*opacityBtn=nullptr;
    QPushButton *glossLink=nullptr,*captureLink=nullptr,*importBtn=nullptr,*settingsLink=nullptr,*devPillBtn=nullptr;
    QPushButton *themeBtn=nullptr,*gearBtn=nullptr,*histBtn=nullptr,*helpBtn=nullptr,*minBtnTop=nullptr,*closeBtnTop=nullptr;
    QPushButton *minusBtns[2]{},*plusBtns[2]{};
    SiriWave* previewWave=nullptr;
    QSizeGrip* panelGrip=nullptr;
    QAction* excludeAction=nullptr;
    QAction* throughAction=nullptr;
    QAction* hotkeyMenuActs[3]{};
    QLabel *keyHint=nullptr,*hint=nullptr,*sizes[2]{},*charBadge=nullptr,*devHintLabel=nullptr,*effectiveLbl=nullptr;
    QLabel *brandTitle=nullptr,*brandSub=nullptr,*verBadge=nullptr,*webSkipLbl=nullptr;
    QLabel *webPreviewTitle=nullptr,*webPreviewSub=nullptr,*webPreviewSrc=nullptr;
    QLabel *srcLbl=nullptr,*dstLbl=nullptr;
    QList<QLabel*> themedInkLabels,themedMutedLabels;
    QList<std::pair<QLabel*,QString>> themedIcons;
    QList<QLabel*> comboChevrons;
    QPushButton *clearTxtBtn=nullptr,*pasteTxtBtn=nullptr,*copyTxtBtn=nullptr;
    QPushButton *openVideoBtn=nullptr,*openLiveBtn=nullptr,*syncBtn=nullptr,*authFallbackBtn=nullptr;
    QComboBox *sourceBox=nullptr,*presetBox=nullptr;
    QWidget* pages[3]{};
    QScrollArea* bodyScroll=nullptr;
    QWidget* body=nullptr;
    QPlainTextEdit *source=nullptr,*target=nullptr;
    QComboBox *device=nullptr,*speed=nullptr,*period=nullptr;
    QTimer typing,ticker,syncTicker;
    Float* floating=nullptr;
    RegionOutline* outline=nullptr;
    QList<Selection*> pads;
    QRect region;
    QPointer<QScreen> display;
    QImage previous;
    std::vector<HistoryItem> videoHistory,webHistory,textHistory,undoHistory;
    std::vector<HistoryItem> displayedHistory;
    std::vector<std::pair<int,int>> historyBlocks;
    int selectedHistoryIdx=-1;
    QString historyFilter="all",historyQuery,undoKind;
    QPointer<QWidget> records;
    QPointer<QTextBrowser> log;
    QPointer<QPushButton> hTabs[4]{};
    QPointer<QLineEdit> searchBox;
    QPointer<QPushButton> undoBtn;
    QPointer<QWidget> itemBar;
    std::jthread previewThread;
    QSystemTrayIcon tray;
    QMenu menu;
    Jobs jobs;
    Jobs bridgeJobs;
    Jobs bridgeFastJobs;
    RefineLane refineLane;
    std::jthread capture;
    QPointer<LocalMediaWindow> localPlayer;
    std::unique_ptr<MediaPredecoder> predecoder;
    std::vector<SubtitleCue> localCues;
    bool localTranslating=false;
    QPointer<ControlledLiveWindow> liveWindow;
    void translateLocalCuesAround(qint64 mediaMs, double rate);
    void applySyncConfig(const SyncConfig& next, bool persist=true);
    void refreshEffectiveStatus();
    void applyHistoryOp(const IngestResult& res, const QString& kind);
    void onSyncTick();
    void openLocalVideo(QString path={});
    void openControlledLive();
    void layoutPanel();
    void options(int index);
    void switchTo(Mode page);
    void updateControls();
    void save();
    void showHistory();
    void renderHistory();
    void exportHistory();
    void remember(const Pairs&,const QString& kind,bool allowRepeat=false);
    void deliver(int token,Action fn);
    void fail(int token,QString message);
    void selectArea();
    void removePads();
    void snapshot();
    void runText();
    void streamText(int token,Jobs::Context&,QString,bool page,int historyKey);
    void videoKey();
    void listen();
    void submit(int token,bool best,Clip clip);
    void submitLocalPredecode(uint64_t preEpoch, const QString& mediaPath, Clip clip);
    void handleWebCue(const WebCue& cue);
    void handleWebState(const WebPlayerState& st);
    void handleWebClear(const QString& sourceId, uint64_t epoch);
    void start();
    void pause();
    void stop(bool restore=true);
    void restoreWindow();
    void hotkey(int index);
    bool isRunningLive() const { return live; }
    SyncConfig currentSyncConfig() const { return *syncStore.snapshot(); }
    const PerfEventLog& perfEvents() const { return perfLog; }
    SubtitleStateMachine& subtitleMachine() { return subState; }
    const std::vector<HistoryItem>& getVideoHistory() const { return videoHistory; }
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void closeEvent(QCloseEvent*) override;
    bool nativeEvent(const QByteArray&,void*,qintptr*) override;
public:
    Panel();
    ~Panel();
};
}
