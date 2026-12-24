#pragma once
#include "LocalBackend.h"
#include "ChatSession.h"

class LocalInference : public ChatSession {
    Q_OBJECT
  public:
    LocalInference();
  private:
    friend class Studio;
    bool canSelect() const { return !managed && !starting && !stopping && !requested && !generating(); }
    void select(int index);
    void launch();
    bool stop();
    const LocalBackend &backend() const { return backends[selected]; }
    void poll();
    void status(QString reason, bool available = false, int context = 0, bool vision = false);
    void reload();
    bool contact(bool stop = false) const;
    QList<LocalBackend> backends = LocalBackend::configured();
    QNetworkReply *probe = nullptr;
    QTimer timer;
    QElapsedTimer transition;
    int selected = 0;
    std::function<bool(int)> backgroundPort;
    bool managed = false, starting = false, stopping = false, requested = false;
};
