#pragma once
#include <QString>
#include <QStringList>

namespace yiban {
struct OnlineConfig {
    bool enabled=false;
    QString baseUrl="https://api.deepseek.com/v1";
    QString apiKey;
    QString model="deepseek-chat";
};

// Optional synchronous OpenAI-compatible translation call (used only on worker thread when user opts in).
// Returns empty string on timeout/error so callers seamlessly fall back to the local offline engine.
QString translateOnline(const OnlineConfig& cfg,const QString& enText,bool spoken,int timeoutMs=2500);
}
