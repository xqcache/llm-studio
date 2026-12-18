#include "engine/ChatSession.h"
#include <QtTest>
#include <QImage>

class Session : public ChatSession {
  public:
    void enableOcr() {
        chatParameters["ocr"] = true;
        images = true;
    }
    explicit Session(quint16 port) {
        network.setProxy(QNetworkProxy::NoProxy);
        chatRequest.setUrl(QUrl(QString("http://127.0.0.1:%1/v1/chat/completions").arg(port)));
        chatParameters = {{"temperature","auto"},{"replyLimit",512}};
        chatModel = "fixture";
        setArchive("llama","fixture");
        ready = true;
    }
};

class ChatTests : public QObject {
    Q_OBJECT
  private slots:
    void pasteRequest() {
        QTemporaryDir home;
        QVERIFY(home.isValid());
        qputenv("LLM_STUDIO_HOME",home.path().toUtf8());
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost,0));
        Session chat(server.serverPort());
        QSignalSpy pasted(&chat,&ChatSession::imagePasted);
        QMimeData data;
        data.setText("sample");
        QVERIFY(!chat.attachMimeImage(data));
        QImage image(8,8,QImage::Format_RGB32);
        image.fill(Qt::red);
        data.setImageData(image);
        QVERIFY(chat.attachMimeImage(data));
        QVERIFY(pasted.isEmpty());
        chat.enableOcr();
        QVERIFY(chat.attachMimeImage(data));
        QCOMPARE(pasted.size(),1);
        auto url = pasted.first().first().toUrl();
        QVERIFY(!server.hasPendingConnections());
        chat.discardPaste();
        QVERIFY(!chat.send("",url));
        QVERIFY(chat.attachMimeImage(data));
        QVERIFY(chat.send("",url));
        QTRY_VERIFY(server.hasPendingConnections());
        auto *peer = server.nextPendingConnection();
        QTRY_VERIFY(peer->peek(65536).contains("data:image/png;base64"));
        const auto body = peer->readAll();
        QVERIFY(body.contains("Markdown"));
        QVERIFY(body.contains("iVBORw0KGgo"));
        chat.cancel();
    }
    void ocrRequest() {
        QTemporaryDir home;
        QVERIFY(home.isValid());
        qputenv("LLM_STUDIO_HOME",home.path().toUtf8());
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost,0));
        Session chat(server.serverPort());
        chat.enableOcr();
        QImage image(8,8,QImage::Format_RGB32);
        image.fill(Qt::white);
        const auto file = home.filePath("page.png");
        QVERIFY(image.save(file));
        QVERIFY(chat.send("", QUrl::fromLocalFile(file)));
        QTRY_VERIFY(server.hasPendingConnections());
        auto *peer = server.nextPendingConnection();
        QTRY_VERIFY(peer->peek(65536).contains("data:image/png;base64"));
        const auto body = peer->readAll();
        QVERIFY(body.contains("Markdown"));
        QVERIFY(body.contains("\"enable_thinking\":false"));
        chat.cancel();
    }
    void stream() {
        QTemporaryDir home;
        QVERIFY(home.isValid());
        qputenv("LLM_STUDIO_HOME",home.path().toUtf8());
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost,0));
        Session chat(server.serverPort());
        QVERIFY(!chat.send("",{}));
        QVERIFY(!chat.send("describe",QUrl::fromLocalFile("unknown.png")));
        QVERIFY(chat.send("hello",{}));
        QTRY_VERIFY(server.hasPendingConnections());
        auto *peer=server.nextPendingConnection();
        QTRY_VERIFY(peer->peek(65536).contains("hello"));
        auto request=peer->readAll();
        QVERIFY(request.startsWith("POST /v1/chat/completions "));
        QVERIFY(!request.contains("temperature"));
        QVERIFY(request.contains("\"max_tokens\":512"));
        peer->write("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nConnection: close\r\n\r\n"
                    "data: {\"choices\":[{\"delta\":{\"reasoning\":\"thinking\"}}]}\n\n"
                    "data: {\"choices\":[{\"delta\":{\"cont");
        QTRY_COMPARE(chat.property("reasoning").toString(),QString("thinking"));
        peer->write("ent\":\"ok\"}}]}\n\ndata: [DONE]\n\n");
        peer->disconnectFromHost();
        QTRY_VERIFY(!chat.generating());
        QCOMPARE(chat.property("answer").toString(),QString("ok"));
        QVERIFY(chat.send("more",{}));
        QTRY_VERIFY(server.hasPendingConnections());
        peer=server.nextPendingConnection();
        QTRY_VERIFY(peer->peek(65536).contains("more"));
        QVERIFY(peer->readAll().contains("\"role\":\"assistant\""));
        chat.cancel();
        QVERIFY(!chat.generating());
        Session restored(server.serverPort());
        restored.openChat(0);
        QVERIFY(restored.property("transcript").toString().contains("hello"));
        QVERIFY(!restored.property("transcript").toString().contains("thinking"));
        QVERIFY(!restored.property("transcript").toString().contains("more"));
        chat.clear();
        Session empty(server.serverPort());
        QVERIFY(empty.property("archives").toList().isEmpty());
        QVERIFY(chat.property("answer").toString().isEmpty());
        QVERIFY(chat.property("transcript").toString().isEmpty());
    }
};
QTEST_GUILESS_MAIN(ChatTests)
#include "chat_tests.moc"
