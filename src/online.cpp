#include "online.h"
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QEventLoop>
#include <QTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QRegularExpression>
#include <QUrl>

namespace yiban {
QString translateOnline(const OnlineConfig& cfg,const QString& enText,bool spoken,int timeoutMs){
    if(!cfg.enabled || cfg.baseUrl.trimmed().isEmpty() || enText.trimmed().isEmpty())
        return {};
    QString urlStr=cfg.baseUrl.trimmed();
    if(urlStr.endsWith('/')) urlStr.chop(1);
    if(!urlStr.endsWith("/chat/completions")) urlStr+="/chat/completions";
    QUrl url(urlStr);
    if(!url.isValid() || (url.scheme()!="https" && url.scheme()!="http")) return {};
    const bool isLocal=(url.host()=="127.0.0.1" || url.host()=="localhost");
    if(!isLocal && cfg.apiKey.trimmed().isEmpty()) return {};

    QNetworkAccessManager mgr;
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader,"application/json");
    if(!cfg.apiKey.trimmed().isEmpty())
        req.setRawHeader("Authorization",("Bearer "+cfg.apiKey.trimmed()).toUtf8());

    const QString sys=spoken
        ?"Translate English speech into natural, concise Simplified Chinese. Output ONLY the Chinese translation, no English, no quotes, no explanation."
        :"Translate the English text into accurate, natural Simplified Chinese. Output ONLY the Chinese translation, no quotes, no explanation.";
    QJsonArray msgs;
    msgs.append(QJsonObject{{"role","system"},{"content",sys}});
    msgs.append(QJsonObject{{"role","user"},{"content","It's not too bad, right?"}});
    msgs.append(QJsonObject{{"role","assistant"},{"content","还不赖，对吧？"}});
    msgs.append(QJsonObject{{"role","user"},{"content",enText}});
    QJsonObject body{
        {"model",cfg.model.trimmed().isEmpty()?QString("qwen2.5-3b-instruct"):cfg.model.trimmed()},
        {"messages",msgs},
        {"temperature",0.0},
        {"max_tokens",96}
    };

    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    auto* reply=mgr.post(req,QJsonDocument(body).toJson(QJsonDocument::Compact));
    QObject::connect(&timer,&QTimer::timeout,&loop,[&]{if(reply) reply->abort(); loop.quit();});
    QObject::connect(reply,&QNetworkReply::finished,&loop,&QEventLoop::quit);
    timer.start(timeoutMs);
    loop.exec();
    timer.stop();

    QString out;
    if(reply->error()==QNetworkReply::NoError){
        const auto doc=QJsonDocument::fromJson(reply->readAll());
        const auto choices=doc.object()["choices"].toArray();
        if(!choices.isEmpty()){
            out=choices.first().toObject()["message"].toObject()["content"].toString().trimmed();
            // Reject accidental English-only echoes so callers seamlessly fall back to local Argos.
            static const QRegularExpression han("[\\x{4e00}-\\x{9fff}]");
            static const QRegularExpression latin("[A-Za-z]{3,}");
            if(enText.contains(latin) && !out.contains(han)) out.clear();
        }
    }
    reply->deleteLater();
    return out;
}
}
