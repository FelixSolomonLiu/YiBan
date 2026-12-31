#pragma once
#include <QObject>
#include <QTcpServer>
#include <QStringList>
#include <cstdint>
#include <functional>

namespace yiban {

struct WebCue {
    QString en, zh, prevZh, source, videoId;
    double timeSec=0.0;
    bool playing=true;
    // Protocol 2 fields (optional for legacy 2.6.x extensions)
    int protocol=1;
    QString sourceId;
    uint64_t epoch=0;
    uint64_t seq=0;
    QString unitId;
    uint64_t revision=0;
    qint64 startMs=-1;
    qint64 endMs=-1;
    double rate=1.0;
    uint64_t settingsRev=0;
};

struct WebPlayerState {
    int protocol=2;
    QString sourceId;
    QString videoId;
    uint64_t epoch=0;
    uint64_t seq=0;
    double timeSec=0.0;
    double rate=1.0;
    bool playing=false;
    bool paused=false;
    bool buffering=false;
    bool ended=false;
    bool pageHidden=false;
    QString trackMode;     // youtube-track | youtube-asr | bilibili-track | vtt-track | web-dom | idle
    bool trackHealthy=false;
    bool hasTrack=false;
    double preparedSec=0.0;
    bool seek=false;
};

struct BridgeHealth {
    int protocol=2;
    QString version="3.0.0";
    QString sourceMode="auto";
    uint64_t settingsRev=1;
    int trackAheadSec=45;
    int offsetMs=0;
};

// Local-only HTTP bridge (127.0.0.1:18432) for the optional Chrome/Edge subtitle sync extension.
class BridgeServer:public QObject {
public:
    using CueHandler=std::function<void(const WebCue&)>;
    using ClearHandler=std::function<void(const QString& sourceId, uint64_t epoch)>;
    using BatchHandler=std::function<void(QStringList lines, bool urgent, std::function<void(QStringList)> reply)>;
    using StateHandler=std::function<void(const WebPlayerState&)>;
    using HealthProvider=std::function<BridgeHealth()>;

    explicit BridgeServer(QObject* parent=nullptr);
    bool start(quint16 port=18432);
    void stop();
    bool listening() const {return server.isListening();}
    quint16 port() const {return server.serverPort();}
    void setHandlers(CueHandler onCue,ClearHandler onClear,BatchHandler onBatch,HealthProvider health,StateHandler onState={});
private:
    QTcpServer server;
    CueHandler cueHandler;
    ClearHandler clearHandler;
    BatchHandler batchHandler;
    StateHandler stateHandler;
    HealthProvider healthProvider;
    void handleConnection();
    void processHttp(class QTcpSocket* sock,const QByteArray& raw);
    void sendJson(class QTcpSocket* sock,int status,const QByteArray& body,const QByteArray& origin={});
    static bool isAllowedOrigin(const QByteArray& origin);
};
}
