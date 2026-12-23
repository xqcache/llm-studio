#pragma once
#include "Instances.h"

class Gateway : public QObject {
    Instances &instances;
    QTcpServer server;
    QNetworkAccessManager upstream;
    QSet<QTcpSocket *> connections;
    void receive(QTcpSocket *socket);
    void route(QTcpSocket *socket, const QByteArray &body);
  public:
    explicit Gateway(Instances &instances);
    bool running() const { return server.isListening(); }
    Data::Map command(const Data::Map &request);
};
