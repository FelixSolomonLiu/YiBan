#pragma once
#include <QString>
#include <functional>
#include <stop_token>
#include <span>
#include <vector>
#include <memory>

namespace yiban {
struct Endpoint { QString id, label; };
struct Clip {
    std::vector<float> pcm;
    bool final = false;
    quint64 segment = 0;
    qint64 startSample = 0;
    qint64 endSample = 0;
    bool isBegin = false;
    uint32_t revision = 0;
    bool isCancel = false;
};
using Submit = std::function<void(Clip)>;
struct AudioCallbacks {
    Submit submit;
    std::function<void(float)> meter;
    std::function<void(QString)> ready;
};
std::vector<Endpoint> speakers();
void loopback(std::stop_token stop, QString id, bool precise, const AudioCallbacks& callbacks, int draftIntervalMs = 0);

class Segmenter {
    struct State;
    std::unique_ptr<State> s;
public:
    Segmenter(bool precise, Submit submit, int draftIntervalMs = 0);
    ~Segmenter();
    void push(float sample);
    void flush();
    // Applied cleanly on the next new speech segment (never mid-segment).
    void setNextParameters(bool precise, int draftIntervalMs);
};
}
