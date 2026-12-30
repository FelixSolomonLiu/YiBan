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
#include <memory>

namespace yiban {
namespace {
QNetworkAccessManager& threadMgr(){
    // Reuse a keep-alive connection pool per worker thread to skip repeated TCP/TLS handshakes.
    thread_local std::unique_ptr<QNetworkAccessManager> mgr;
    if(!mgr) mgr=std::make_unique<QNetworkAccessManager>();
    return *mgr;
}
QUrl resolveEndpoint(const OnlineConfig& cfg){
    if(!cfg.enabled || cfg.baseUrl.trimmed().isEmpty()) return {};
    QString urlStr=cfg.baseUrl.trimmed();
    if(urlStr.endsWith('/')) urlStr.chop(1);
    if(!urlStr.endsWith("/chat/completions")) urlStr+="/chat/completions";
    QUrl url(urlStr);
    if(!url.isValid() || (url.scheme()!="https" && url.scheme()!="http")) return {};
    const bool isLocal=(url.host()=="127.0.0.1" || url.host()=="localhost");
    if(!isLocal && cfg.apiKey.trimmed().isEmpty()) return {};
    return url;
}
QString buildGlossaryHint(const QList<std::pair<QString,QString>>& terms){
    if(terms.isEmpty()) return {};
    QStringList pairs;
    pairs.reserve(terms.size());
    for(const auto& [en,zh]:terms){
        if(!en.isEmpty() && !zh.isEmpty()) pairs<<QString("\"%1\"=\"%2\"").arg(en,zh);
        if(pairs.size()>=12) break;
    }
    if(pairs.isEmpty()) return {};
    return " Use these exact glossary translations: "+pairs.join("; ")+".";
}
bool looksLikeEcho(const QString& enText,const QString& zhText){
    if(zhText.isEmpty()) return true;
    static const QRegularExpression han("[\\x{4e00}-\\x{9fff}]");
    static const QRegularExpression latin("[A-Za-z]{3,}");
    return enText.contains(latin) && !zhText.contains(han);
}
QString postChat(const OnlineConfig& cfg,const QJsonArray& msgs,int maxTokens,int timeoutMs){
    const QUrl url=resolveEndpoint(cfg);
    if(!url.isValid()) return {};
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader,"application/json");
    req.setRawHeader("Connection","keep-alive");
    if(!cfg.apiKey.trimmed().isEmpty())
        req.setRawHeader("Authorization",("Bearer "+cfg.apiKey.trimmed()).toUtf8());
    QJsonObject body{
        {"model",cfg.model.trimmed().isEmpty()?QString("qwen2.5-3b-instruct"):cfg.model.trimmed()},
        {"messages",msgs},
        {"temperature",0.0},
        {"max_tokens",maxTokens}
    };
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QNetworkReply* reply=threadMgr().post(req,QJsonDocument(body).toJson(QJsonDocument::Compact));
    QObject::connect(&timer,&QTimer::timeout,&loop,[&]{if(reply) reply->abort(); loop.quit();});
    QObject::connect(reply,&QNetworkReply::finished,&loop,&QEventLoop::quit);
    timer.start(timeoutMs);
    loop.exec();
    timer.stop();

    QString out;
    if(reply->error()==QNetworkReply::NoError){
        const auto doc=QJsonDocument::fromJson(reply->readAll());
        const auto choices=doc.object()["choices"].toArray();
        if(!choices.isEmpty())
            out=choices.first().toObject()["message"].toObject()["content"].toString().trimmed();
    }
    reply->deleteLater();
    return out;
}
}

QString translateOnline(const OnlineConfig& cfg,const QString& enText,bool spoken,
                        int timeoutMs,const PromptContext& ctx){
    if(enText.trimmed().isEmpty()) return {};
    QString sys=spoken
        ?"Translate English speech into natural, concise Simplified Chinese. Translate every ordinary English word and phrase into Chinese (keep only proper nouns, acronyms, brands, URLs, or code). Output ONLY the Chinese translation, no quotes, no explanation."
        :"Translate the English text into accurate, natural Simplified Chinese. Translate every ordinary English word and phrase into Chinese (keep only proper nouns, acronyms, brands, URLs, or code). Output ONLY the Chinese translation, no quotes, no explanation.";
    sys+=buildGlossaryHint(ctx.terms);
    QJsonArray msgs;
    msgs.append(QJsonObject{{"role","system"},{"content",sys}});
    msgs.append(QJsonObject{{"role","user"},{"content","It's not too bad, right?"}});
    msgs.append(QJsonObject{{"role","assistant"},{"content","还不赖，对吧？"}});
    if(!ctx.prevEn.trimmed().isEmpty()){
        const QString ref=ctx.prevZh.trimmed().isEmpty()
            ?QString("Previous line (context only, do NOT translate): %1").arg(ctx.prevEn.left(180))
            :QString("Previous line (context only, do NOT translate): %1 => %2").arg(ctx.prevEn.left(140),ctx.prevZh.left(140));
        msgs.append(QJsonObject{{"role","system"},{"content",ref}});
    }
    msgs.append(QJsonObject{{"role","user"},{"content",enText}});
    QString out=postChat(cfg,msgs,128,timeoutMs);
    if(looksLikeEcho(enText,out)) return {};
    return out;
}

QStringList translateOnlineBatch(const OnlineConfig& cfg,const QStringList& lines,bool spoken,
                                 int timeoutMs,const QList<std::pair<QString,QString>>& terms){
    if(lines.isEmpty()) return {};
    if(lines.size()==1){
        PromptContext ctx;
        ctx.terms=terms;
        QString one=translateOnline(cfg,lines.first(),spoken,timeoutMs,ctx);
        return one.isEmpty()?QStringList{}:QStringList{one};
    }
    QString sys=spoken
        ?"Translate each numbered English speech line into natural, concise Simplified Chinese. Keep the EXACT same numbering format `[1] ...`, `[2] ...`, one per line. Output ONLY the translated numbered lines."
        :"Translate each numbered English line into accurate, natural Simplified Chinese. Keep the EXACT same numbering format `[1] ...`, `[2] ...`, one per line. Output ONLY the translated numbered lines.";
    sys+=buildGlossaryHint(terms);
    QStringList numbered;
    numbered.reserve(lines.size());
    for(int i=0;i<lines.size();++i)
        numbered<<QString("[%1] %2").arg(i+1).arg(lines[i].simplified());
    QJsonArray msgs;
    msgs.append(QJsonObject{{"role","system"},{"content",sys}});
    msgs.append(QJsonObject{{"role","user"},{"content","[1] Hello everyone.\n[2] That makes a huge difference."}});
    msgs.append(QJsonObject{{"role","assistant"},{"content","[1] 大家好。\n[2] 这差别可太大了。"}});
    msgs.append(QJsonObject{{"role","user"},{"content",numbered.join('\n')}});
    const int maxTokens=std::clamp(int(lines.size())*64,128,768);
    const QString raw=postChat(cfg,msgs,maxTokens,timeoutMs);
    if(raw.isEmpty()) return {};

    QStringList out(lines.size());
    static const QRegularExpression rowRe(R"(^\s*\[(\d+)\]\s*(.+?)\s*$)");
    int matched=0;
    for(const auto& row:raw.split('\n',Qt::SkipEmptyParts)){
        auto m=rowRe.match(row);
        if(!m.hasMatch()) continue;
        const int idx=m.captured(1).toInt()-1;
        if(idx>=0 && idx<lines.size() && out[idx].isEmpty()){
            const QString zh=m.captured(2).trimmed();
            if(!looksLikeEcho(lines[idx],zh)){
                out[idx]=zh;
                ++matched;
            }
        }
    }
    return matched==lines.size()?out:QStringList{};
}

bool warmupOnline(const OnlineConfig& cfg,int timeoutMs){
    QJsonArray msgs;
    msgs.append(QJsonObject{{"role","user"},{"content","Hi"}});
    return !postChat(cfg,msgs,4,timeoutMs).isEmpty();
}
}
