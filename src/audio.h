#pragma once
#include <QString>
#include <functional>
#include <stop_token>
#include <span>
#include <vector>
#include <memory>

namespace yiban {
struct Endpoint { QString id, label; };
struct Clip { std::vector<float> pcm; bool final; quint64 segment=0; };
using Submit = std::function<void(Clip)>;
struct AudioCallbacks {
    Submit submit;
    std::function<void(float)> meter;
    std::function<void(QString)> ready;
};
std::vector<Endpoint> speakers();
void loopback(std::stop_token stop, QString id, bool precise, const AudioCallbacks& callbacks);

class Segmenter {
    struct State;
    std::unique_ptr<State> s;
public:
    Segmenter(bool precise, Submit submit);
    ~Segmenter();
    void push(float sample);
};
}
