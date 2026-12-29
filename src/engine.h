#pragma once
#include <QStringList>
#include <memory>
#include <span>
#include <vector>

namespace yiban {
enum class AccelMode { Auto, CpuOnly };
enum class EngineMode { Auto, AudioOnly, WebOnly };
struct Pair { QString en, zh; };
using Pairs = std::vector<Pair>;

// Owned solely by the inference worker. No Qt widgets or audio devices here.
class Engine {
    Pairs translatePlain(const QStringList&, bool);
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    Engine();
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;
    void setAccel(AccelMode mode);
    QString activeDevice() const;
    static bool cudaReady();
    void prepareSpeech(bool precise);
    QString recognize(std::span<const float> samples, bool final);
    Pairs translate(const QStringList& lines, bool draft = false, bool spoken = false);
    QString sentence(const QString& text, bool draft = false, bool spoken = false);
    void forget();
    void unload();
    static QString trimEcho(const QString& text, double seconds);
    static QString mergeOverlap(const QString& previousEn, const QString& nextEn);
    static QString dedupRepeats(const QString& text);
    static QString stabilizeDraft(const QString& prevDraftEn, const QString& currDraftEn);
    static QStringList split(const QString& text);
};
}
