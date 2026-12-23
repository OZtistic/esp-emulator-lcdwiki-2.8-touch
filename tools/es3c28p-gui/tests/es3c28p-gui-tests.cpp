#include <QByteArray>
#include <QColor>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QHostAddress>
#include <QImage>
#include <QObject>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>

#include <cstdio>

#include "EmuControlClient.hpp"
#include "EmuProcessCommand.hpp"
#include "FrameStore.hpp"
#include "RenderPoll.hpp"

namespace {

int g_checks = 0;
int g_failures = 0;

void check(bool ok, const char* expression, int line) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::fprintf(stderr, "FAIL line %d: %s\n", line, expression);
    }
}

#define CHECK(expression) check((expression), #expression, __LINE__)

void appendU16(QByteArray& out, int value) {
    out.append(char(value & 0xff));
    out.append(char((value >> 8) & 0xff));
}

QByteArray makeRenderReply(int firstRow, int rowCount, int width, int height,
                           const QByteArray& rgba) {
    QByteArray raw;
    appendU16(raw, firstRow);
    appendU16(raw, rowCount);
    appendU16(raw, width);
    appendU16(raw, height);
    raw.append(rgba);
    return QByteArrayLiteral("ok ") + raw.toHex();
}

void testFramebufferParsing() {
    RenderReply reply = parseRenderReply(QByteArrayLiteral("ok"));
    CHECK(reply.kind == RenderReply::Kind::NoChange);

    // 3 x 3 panel, two changed rows: firstRow=1, rowCount=2.
    QByteArray pixels;
    pixels.append(QByteArray::fromHex("ff0000ff")); // row 1 pixel 0: red
    pixels.append(QByteArray::fromHex("00ff00ff")); // row 1 pixel 1: green
    pixels.append(QByteArray::fromHex("0000ffff")); // row 1 pixel 2: blue
    pixels.append(QByteArray::fromHex("ffff00ff")); // row 2 pixel 0: yellow
    pixels.append(QByteArray::fromHex("00ffffff")); // row 2 pixel 1: cyan
    pixels.append(QByteArray::fromHex("ff00ffff")); // row 2 pixel 2: magenta
    reply = parseRenderReply(makeRenderReply(1, 2, 3, 3, pixels));
    CHECK(reply.kind == RenderReply::Kind::Frame);
    CHECK(reply.error.isEmpty());
    CHECK(reply.frame.firstRow == 1);
    CHECK(reply.frame.rowCount == 2);
    CHECK(reply.frame.width == 3);
    CHECK(reply.frame.height == 3);
    CHECK(reply.frame.rgba == pixels);

    FrameStore store;
    CHECK(!store.hasFrame());
    store.apply(reply.frame);
    CHECK(store.hasFrame());
    CHECK(store.image().size() == QSize(3, 3));
    CHECK(store.image().pixelColor(0, 0) == QColor(0, 0, 0));
    CHECK(store.image().pixelColor(0, 1) == QColor(255, 0, 0));
    CHECK(store.image().pixelColor(1, 1) == QColor(0, 255, 0));
    CHECK(store.image().pixelColor(2, 1) == QColor(0, 0, 255));
    CHECK(store.image().pixelColor(0, 2) == QColor(255, 255, 0));
    CHECK(store.image().pixelColor(1, 2) == QColor(0, 255, 255));
    CHECK(store.image().pixelColor(2, 2) == QColor(255, 0, 255));
    store.clear();
    CHECK(!store.hasFrame());
    CHECK(store.image().pixelColor(0, 1) == QColor(0, 0, 0));

    reply = parseRenderReply(QByteArrayLiteral("ok 0102"));
    CHECK(reply.kind == RenderReply::Kind::Error);
    CHECK(reply.error.contains(QStringLiteral("Short display render reply")));

    // Header says two rows follow, but only one row of pixels is present.
    QByteArray oneRow;
    oneRow.append(QByteArray::fromHex("ff0000ff"));
    oneRow.append(QByteArray::fromHex("00ff00ff"));
    oneRow.append(QByteArray::fromHex("0000ffff"));
    reply = parseRenderReply(makeRenderReply(0, 2, 3, 3, oneRow));
    CHECK(reply.kind == RenderReply::Kind::Error);
    CHECK(reply.error.contains(QStringLiteral("Bad display render header")));

    // Row range is outside the panel height.
    reply = parseRenderReply(makeRenderReply(2, 2, 3, 3, pixels));
    CHECK(reply.kind == RenderReply::Kind::Error);
    CHECK(reply.error.contains(QStringLiteral("Bad display render header")));

    reply = parseRenderReply(QByteArrayLiteral("err display is off"));
    CHECK(reply.kind == RenderReply::Kind::Error);
    CHECK(reply.error == QStringLiteral("Display render failed: err display is off"));
}

void testAdaptivePolling() {
    RenderPoll poll;
    CHECK(poll.fastPollsRemaining() == 0);
    CHECK(poll.onNoChange() == RenderPoll::IdleMs);
    CHECK(RenderPoll::IdleMs == 25);
    CHECK(RenderPoll::FastMs == 5);
    CHECK(RenderPoll::FastPolls == 40);

    CHECK(poll.onFrameChanged() == 0);
    CHECK(poll.fastPollsRemaining() == RenderPoll::FastPolls);
    for (int i = 0; i < RenderPoll::FastPolls; ++i) {
        CHECK(poll.onNoChange() == RenderPoll::FastMs);
    }
    CHECK(poll.fastPollsRemaining() == 0);
    CHECK(poll.onNoChange() == RenderPoll::IdleMs);
    CHECK(poll.onNoChange() == RenderPoll::IdleMs);

    poll.startBurst();
    CHECK(poll.fastPollsRemaining() == RenderPoll::FastPolls);
    CHECK(poll.onNoChange() == RenderPoll::FastMs);
    CHECK(poll.fastPollsRemaining() == RenderPoll::FastPolls - 1);
    poll.startBurst();
    CHECK(poll.fastPollsRemaining() == RenderPoll::FastPolls);

    poll.reset();
    CHECK(poll.fastPollsRemaining() == 0);
    CHECK(poll.onNoChange() == RenderPoll::IdleMs);
}

template <typename Predicate>
bool waitUntil(Predicate condition, int timeoutMs = 3000) {
    QElapsedTimer timer;
    timer.start();
    while (!condition()) {
        if (timer.elapsed() > timeoutMs) {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return true;
}

void pumpEvents(int ms) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    }
}

void testPingPriority() {
    QTcpServer server;
    CHECK(server.listen(QHostAddress::LocalHost, 0));
    if (!server.isListening()) {
        return;
    }

    QStringList received;
    QByteArray rx;
    QTcpSocket* peer = nullptr;
    auto drainServer = [&]() {
        if (!peer) {
            return;
        }
        rx.append(peer->readAll());
        for (;;) {
            const qsizetype pos = rx.indexOf('\n');
            if (pos < 0) {
                break;
            }
            received.append(QString::fromUtf8(rx.left(pos)).trimmed());
            rx.remove(0, pos + 1);
        }
    };

    EmuControlClient client;
    int pingCount = 0;
    int frameUpdates = 0;
    double lastPingMs = -1.0;
    QStringList errors;
    QObject::connect(&client, &EmuControlClient::pingMeasured, [&](double ms) {
        ++pingCount;
        lastPingMs = ms;
    });
    QObject::connect(&client, &EmuControlClient::frameUpdate,
                     [&](const FrameUpdate&) { ++frameUpdates; });
    QObject::connect(&client, &EmuControlClient::errorText,
                     [&](const QString& text) { errors.append(text); });

    client.connectToHost(QStringLiteral("127.0.0.1"), server.serverPort());
    CHECK(waitUntil([&] { return server.hasPendingConnections(); }));
    peer = server.nextPendingConnection();
    CHECK(peer != nullptr);
    if (!peer) {
        client.disconnectFromHost();
        return;
    }
    QObject::connect(peer, &QTcpSocket::readyRead, [&] { drainServer(); });
    auto sendReply = [&](const QByteArray& line) {
        peer->write(line);
        peer->write("\n");
        peer->flush();
    };
    auto waitReceived = [&](int count) {
        return waitUntil([&] {
            drainServer();
            return received.size() >= count;
        });
    };

    // On connect the client asks for a full redraw, then the first render.
    CHECK(waitReceived(2));
    pumpEvents(40);
    drainServer();
    CHECK(received.size() == 2);
    CHECK(received.value(0) == QStringLiteral("part display input redraw"));
    CHECK(received.value(1) == QStringLiteral("part display render"));
    CHECK(pingCount == 0);

    // Queue another command behind the render, then answer the redraw first.
    client.sendCommand(QStringLiteral("reset"));
    CHECK(waitReceived(3));
    CHECK(received.value(2) == QStringLiteral("reset"));

    QByteArray pixel;
    pixel.append(QByteArray::fromHex("ff0000ff"));
    sendReply(QByteArrayLiteral("ok"));
    sendReply(makeRenderReply(0, 1, 1, 1, pixel));
    CHECK(waitUntil([&] { return frameUpdates == 1; }));
    pumpEvents(40);
    drainServer();
    // The first render reply sets the ping due, but the reset is still pending,
    // so the ping must wait for an empty queue.
    CHECK(received.size() == 3);
    CHECK(pingCount == 0);

    // The reset reply drains the queue, so the ping is sent next, before any
    // new render poll.
    sendReply(QByteArrayLiteral("ok"));
    CHECK(waitReceived(4));
    CHECK(received.value(3) == QStringLiteral("ping"));

    // The next render stays deferred while the ping is in flight.
    pumpEvents(40);
    drainServer();
    CHECK(received.size() == 4);
    CHECK(pingCount == 0);

    // The ping reply resumes the render poll and reports the round trip.
    sendReply(QByteArrayLiteral("ok"));
    CHECK(waitReceived(5));
    CHECK(received.value(4) == QStringLiteral("part display render"));
    CHECK(pingCount == 1);
    CHECK(lastPingMs >= 0.0);
    CHECK(frameUpdates == 1);
    CHECK(errors.isEmpty());

    client.disconnectFromHost();
    pumpEvents(20);
}

void testProcessCommands() {
    const QString tag = EmuProcessCommand::tagForPid(4242);
    CHECK(tag == QStringLiteral("es3c28p-gui-4242"));
    CHECK(EmuProcessCommand::tagForPid(4243) != tag);

    const QString start = EmuProcessCommand::startScript(
        tag, QStringLiteral("/home/agent/esp-emu-run/es3c28p"), 5555, 5556);
    CHECK(start == QStringLiteral(
                       "command -v esp-emu >/dev/null 2>&1 || "
                       "{ echo 'esp-emu not found in WSL; use Setup to check it' >&2; exit 127; }; "
                       "cd '/home/agent/esp-emu-run/es3c28p' && exec -a es3c28p-gui-4242 "
                       "esp-emu --chip esp32s3 --firmware lcdwiki_es3c28p_demo.bin "
                       "--psram-size 8M --cosim-board board.json "
                       "--uart-tcp 127.0.0.1:5555 --control-tcp 127.0.0.1:5556"));

    const QString stop = EmuProcessCommand::stopScript(tag);
    CHECK(stop == QStringLiteral(
                      "for i in {1..40}; do pkill -TERM -f '^es3c28p-gui-4242' "
                      ">/dev/null 2>&1 && exit 0; sleep 0.05; done; exit 0"));

    const QStringList args = EmuProcessCommand::wslArguments(QStringLiteral("Debian"), start);
    CHECK(args.size() == 6);
    CHECK(args.value(0) == QStringLiteral("-d"));
    CHECK(args.value(1) == QStringLiteral("Debian"));
    CHECK(args.value(2) == QStringLiteral("--"));
    CHECK(args.value(3) == QStringLiteral("bash"));
    CHECK(args.value(4) == QStringLiteral("-lc"));
    CHECK(args.value(5) == start);
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    testFramebufferParsing();
    testAdaptivePolling();
    testPingPriority();
    testProcessCommands();
    if (g_failures != 0) {
        std::fprintf(stderr, "es3c28p-gui-tests: %d of %d checks failed\n", g_failures, g_checks);
        return 1;
    }
    std::printf("es3c28p-gui-tests: all %d checks passed\n", g_checks);
    return 0;
}
