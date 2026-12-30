#pragma once
#include <QList>
#include <QString>
#include <QStringList>
#include <utility>

namespace yiban {
struct OnlineConfig {
    bool enabled=false;
    QString baseUrl="https://api.deepseek.com/v1";
    QString apiKey;
    QString model="deepseek-chat";
};

struct PromptContext {
    QString prevEn;
    QString prevZh;
    QList<std::pair<QString,QString>> terms;
};

// Keep-alive OpenAI-compatible translation call (used on worker threads only).
// Returns empty string on timeout/error so callers seamlessly fall back to local Argos.
QString translateOnline(const OnlineConfig& cfg,const QString& enText,bool spoken,
                        int timeoutMs=2500,const PromptContext& ctx={});

// Single-request numbered batch translation for extension pre-translation & multi-line text.
// Returns empty list if parsing or count verification fails so caller falls back cleanly.
QStringList translateOnlineBatch(const OnlineConfig& cfg,const QStringList& lines,bool spoken,
                                 int timeoutMs=12000,const QList<std::pair<QString,QString>>& terms={});

// Fire a tiny request once llama-server is up so Vulkan shaders & HTTP keep-alive socket are primed.
bool warmupOnline(const OnlineConfig& cfg,int timeoutMs=8000);
}
