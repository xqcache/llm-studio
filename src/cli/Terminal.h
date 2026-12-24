#pragma once
#include <QtCore>

namespace Cli {
class Terminal {
    struct State;
    std::unique_ptr<State> state;
public:
    enum Key { Quit=-1, Up=256, Down, Left, Right, PageUp, PageDown, Home, End };
    Terminal();
    ~Terminal();
    QSize size() const;
    int key();
    void draw(const QStringList &rows);
    void leave();
    void enter();
};
}
