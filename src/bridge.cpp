#include "bridge.h"
#include <QTcpSocket>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QPointer>
#include <QTimer>

namespace yiban {
BridgeServer::BridgeServer(QObject* parent):QObject(parent){
    connect(&server,&QTcpServer::newConnection,this,&BridgeServer::handleConnection);
}
bool BridgeServer::start(quint16 p){
    if(server.isListening()) return true;
    return server.listen(QHostAddress::LocalHost,p);
}
void BridgeServer::stop(){
    if(server.isListening()) server.close();
}
void BridgeServer::setHandlers(CueHandler onCue,ClearHandler onClear,BatchHandler onBatch,StatusProvider status){
    cueHandler=std::move(onCue);
    clearHandler=std::move(onClear);
    batchHandler=std::move(onBatch);
    statusProvider=std::move(status);
}
bool BridgeServer::isAllowedOrigin(const QByteArray& origin){
    if(origin.isEmpty()) return true;
    const auto low=origin.trimmed().toLower();
    return low.startsWith("chrome-extension://") ||
           low.startsWith("edge-extension://") ||
           low.startsWith("moz-extension://") ||
           low.startsWith("http://127.0.0.1") ||
           low.startsWith("http://localhost");
}
void BridgeServer::sendJson(QTcpSocket* sock,int status,const QByteArray& body,const QByteArray& origin){
    if(!sock) return;
    const char* reason=status==200?"OK":(status==204?"No Content":
        (status==400?"Bad Request":(status==403?"Forbidden":
        (status==503?"Service Unavailable":"Not Found"))));
    QByteArray resp;
    resp+="HTTP/1.1 "+QByteArray::number(status)+" "+reason+"\r\n";
    resp+="Content-Type: application/json; charset=utf-8\r\n";
    if(!origin.isEmpty() && isAllowedOrigin(origin)){
        resp+="Access-Control-Allow-Origin: "+origin+"\r\n";
        resp+="Vary: Origin\r\n";
        resp+="Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n";
        resp+="Access-Control-Allow-Headers: Content-Type\r\n";
        resp+="Access-Control-Allow-Private-Network: true\r\n";
    }
    resp+="Content-Length: "+QByteArray::number(body.size())+"\r\n";
    resp+="Connection: close\r\n\r\n";
    resp+=body;
    sock->write(resp);
    sock->flush();
    sock->disconnectFromHost();
}
void BridgeServer::handleConnection(){
    while(server.hasPendingConnections()){
        QTcpSocket* sock=server.nextPendingConnection();
        if(!sock) continue;
        auto buf=std::make_shared<QByteArray>();
        auto done=std::make_shared<bool>(false);
        connect(sock,&QTcpSocket::disconnected,sock,&QObject::deleteLater);
        connect(sock,&QTcpSocket::readyRead,this,[this,sock,buf,done]{
            if(*done) return;
            const QByteArray chunk=sock->readAll();
            if(buf->size()+chunk.size()>2*1024*1024){
                *done=true;
                sendJson(sock,400,"{\"ok\":false,\"error\":\"payload_too_large\"}");
                return;
            }
            buf->append(chunk);
            const int headerEnd=buf->indexOf("\r\n\r\n");
            if(headerEnd<0) return;
            const QByteArray headers=buf->left(headerEnd);
            int contentLen=0;
            for(const auto& line:headers.split('\n')){
                auto lower=line.trimmed().toLower();
                if(lower.startsWith("content-length:")){
                    bool ok=false;
                    contentLen=lower.mid(15).trimmed().toInt(&ok);
                    if(!ok || contentLen<0 || contentLen>2*1024*1024){
                        *done=true;
                        sendJson(sock,400,"{\"ok\":false,\"error\":\"invalid_length\"}");
                        return;
                    }
                }
            }
            if(buf->size()<headerEnd+4+contentLen) return;
            *done=true;
            processHttp(sock,*buf);
        });
        QTimer::singleShot(15000,sock,[sock]{
            if(sock->state()!=QAbstractSocket::UnconnectedState) sock->abort();
        });
    }
}
void BridgeServer::processHttp(QTcpSocket* sock,const QByteArray& raw){
    const int headerEnd=raw.indexOf("\r\n\r\n");
    const QByteArray head=raw.left(headerEnd);
    const QByteArray body=raw.mid(headerEnd+4);
    const QList<QByteArray> linesHead=head.split('\n');
    const QList<QByteArray> firstLine=linesHead.first().trimmed().split(' ');
    if(firstLine.size()<2){sendJson(sock,400,"{\"ok\":false}");return;}
    QByteArray origin;
    for(const auto& line:linesHead){
        auto trimmed=line.trimmed();
        if(trimmed.toLower().startsWith("origin:")) origin=trimmed.mid(7).trimmed();
    }
    if(!isAllowedOrigin(origin)){
        sendJson(sock,403,"{\"ok\":false,\"error\":\"forbidden_origin\"}");
        return;
    }
    const QByteArray method=firstLine[0];
    const QByteArray path=firstLine[1].split('?').front();
    if(method=="OPTIONS"){sendJson(sock,204,"",origin);return;}
    if(method=="GET" && path=="/health"){
        const QString mode=statusProvider?statusProvider():QString("auto");
        QJsonObject obj{{"ok",true},{"version","2.6.1"},{"mode",mode}};
        sendJson(sock,200,QJsonDocument(obj).toJson(QJsonDocument::Compact),origin);
        return;
    }
    if(method=="POST" && path=="/clear"){
        if(clearHandler) clearHandler();
        sendJson(sock,200,"{\"ok\":true}",origin);
        return;
    }
    // Route check BEFORE JSON parsing so unknown GET/POST paths return clean 404.
    if(!(method=="POST" && (path=="/cue" || path=="/translate-batch"))){
        sendJson(sock,404,"{\"ok\":false,\"error\":\"not_found\"}",origin);
        return;
    }
    QJsonParseError err{};
    const auto doc=QJsonDocument::fromJson(body,&err);
    if(err.error!=QJsonParseError::NoError || !doc.isObject()){
        sendJson(sock,400,"{\"ok\":false,\"error\":\"bad_json\"}",origin);
        return;
    }
    const auto obj=doc.object();
    if(path=="/cue"){
        WebCue cue;
        cue.en=obj["en"].toString().left(1024);
        cue.zh=obj["zh"].toString().left(1024);
        cue.prevZh=obj["prevZh"].toString().left(1024);
        cue.source=obj["source"].toString("web").left(128);
        cue.videoId=obj["videoId"].toString().left(128);
        cue.timeSec=obj["time"].toDouble();
        cue.playing=obj["playing"].toBool(true);
        if(cueHandler) cueHandler(cue);
        sendJson(sock,200,"{\"ok\":true}",origin);
        return;
    }
    QStringList lines;
    for(const auto& v:obj["lines"].toArray()) lines<<v.toString().left(1024);
    if(lines.size()>200) lines=lines.mid(0,200);
    if(lines.isEmpty()){
        sendJson(sock,200,"{\"ok\":true,\"zh\":[]}",origin);
        return;
    }
    if(!batchHandler){
        sendJson(sock,503,"{\"ok\":false,\"error\":\"unavailable\"}",origin);
        return;
    }
    QPointer<QTcpSocket> safeSock(sock);
    batchHandler(std::move(lines),[this,safeSock,origin](QStringList translated){
        if(!safeSock) return;
        if(translated.isEmpty()){
            sendJson(safeSock,503,"{\"ok\":false,\"error\":\"cancelled\"}",origin);
            return;
        }
        QJsonArray arr;
        for(const auto& s:translated) arr.append(s);
        sendJson(safeSock,200,QJsonDocument(QJsonObject{{"ok",true},{"zh",arr}}).toJson(QJsonDocument::Compact),origin);
    });
}
}
