#pragma once
#include <QObject>
#include <QTcpServer>
#include <QStringList>
#include <functional>

namespace yiban {

struct WebCue {
    QString en, zh, prevZh, source, videoId;
    double timeSec=0.0;
    bool playing=true;
};

// Local-only HTTP bridge (127.0.0.1:18432) for the optional Chrome/Edge 0-latency subtitle extension.
class BridgeServer:public QObject {
public:
    using CueHandler=std::function<void(const WebCue&)>;
    using ClearHandler=std::function<void()>;
    using BatchHandler=std::function<void(QStringList lines,std::function<void(QStringList)> reply)>;
    using StatusProvider=std::function<QString()>;

    explicit BridgeServer(QObject* parent=nullptr);
    bool start(quint16 port=18432);
    void stop();
    bool listening() const {return server.isListening();}
    quint16 port() const {return server.serverPort();}
    void setHandlers(CueHandler onCue,ClearHandler onClear,BatchHandler onBatch,StatusProvider status);
private:
    QTcpServer server;
    CueHandler cueHandler;
    ClearHandler clearHandler;
    BatchHandler batchHandler;
    StatusProvider statusProvider;
    void handleConnection();
    void processHttp(class QTcpSocket* sock,const QByteArray& raw);
    void sendJson(class QTcpSocket* sock,int status,const QByteArray& body,const QByteArray& origin={});
    static bool isAllowedOrigin(const QByteArray& origin);
};
}
