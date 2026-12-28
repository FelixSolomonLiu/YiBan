#pragma once
#include <QImage>
#include <memory>
namespace yiban {
class Reader {
    struct State;
    std::unique_ptr<State> state;
public:
    Reader();
    ~Reader();
    QString read(const QImage&);
};
}
