#pragma once
#include <QString>
#include <QStringList>
#include <atomic>
#include <mutex>
#include <thread>
#include <windows.h>

namespace yiban {

enum class TranslatorKind { LocalLlm, LocalArgos, CustomApi };

// Manages an optional 100% local llama-server.exe process bound strictly to 127.0.0.1:18433.
// Uses a Windows Job Object with KILL_ON_JOB_CLOSE so the child never outlives YiBan.
class LocalLlmServer {
    mutable std::mutex procLock;
    HANDLE process=nullptr;
    HANDLE job=nullptr;
    quint16 activePort=18433;
    QString activeModel;
    QString preferredModel;
    std::atomic<bool> readyFlag=false;
    std::atomic<bool> warmedFlag=false;
    std::atomic<qint64> backoffUntilMs=0;
    std::atomic<qint64> lastActivityMs=0;
    qint64 idleSleepMs=300000; // Auto-sleep llama-server after 5 min idle to reclaim ~2.3 GB RAM.
    std::jthread monitor;
    void cleanupIfExited() const;
    void stopProcessLocked();
    void startMonitor();
public:
    LocalLlmServer()=default;
    ~LocalLlmServer();
    LocalLlmServer(const LocalLlmServer&)=delete;
    LocalLlmServer& operator=(const LocalLlmServer&)=delete;

    static std::pair<QString,QString> locatePair(const QString& preferred={});
    static QStringList availableModels();
    static QString findExecutable();
    static QString findModel(const QString& preferred={});
    static bool available();

    void setPreferredModel(const QString& fileName);
    QString getPreferredModel() const;
    void setIdleSleepSeconds(int sec) { idleSleepMs = qint64(std::max(30, sec)) * 1000; }
    void touchActivity();
    bool start(quint16 port=18433);
    void stop();
    bool isRunning() const;
    bool isReady() const { return readyFlag.load(std::memory_order_relaxed) && !inBackoff(); }
    quint16 port() const { return activePort; }
    QString modelName() const;
    QString endpointUrl() const { return QString("http://127.0.0.1:%1/v1").arg(activePort); }
    bool probeReady();
    void markFailed();
    bool inBackoff() const;
};
}
