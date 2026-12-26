#include <QByteArray>
#include <QColor>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHostAddress>
#include <QImage>
#include <QSettings>
#include <QObject>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>

#include <cstdio>

#include "AudioState.hpp"
#include "BatteryState.hpp"
#include "EmuControlClient.hpp"
#include "EmuProcessCommand.hpp"
#include "FirmwareLibrary.hpp"
#include "FrameStore.hpp"
#include "LedState.hpp"
#include "LiveAudioRate.hpp"
#include "LogSave.hpp"
#include "LogStyle.hpp"
#include "Macros.hpp"
#include "RadioState.hpp"
#include "RenderPoll.hpp"
#include "RunFiles.hpp"
#include "SdCardState.hpp"
#include "Settings.hpp"
#include "WavHeader.hpp"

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

void appendU32(QByteArray& out, quint32 value) {
    appendU16(out, int(value & 0xffffu));
    appendU16(out, int((value >> 16) & 0xffffu));
}

QByteArray makePcmWavHeader(int channels, int sampleRate, int bits, int dataBytes = 0) {
    QByteArray out;
    out.append(QByteArrayLiteral("RIFF"));
    appendU32(out, quint32(36 + dataBytes));
    out.append(QByteArrayLiteral("WAVE"));
    out.append(QByteArrayLiteral("fmt "));
    appendU32(out, 16);
    appendU16(out, 1);
    appendU16(out, channels);
    appendU32(out, quint32(sampleRate));
    const int blockAlign = channels * bits / 8;
    appendU32(out, quint32(sampleRate * blockAlign));
    appendU16(out, blockAlign);
    appendU16(out, bits);
    out.append(QByteArrayLiteral("data"));
    appendU32(out, quint32(dataBytes));
    return out;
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

void testBatteryStateParsing() {
    BatteryReading reading;
    CHECK(parseBatteryState(QStringLiteral("ok adc_mv=1850 battery_mv=3700"), &reading));
    CHECK(reading.adcMv == 1850);
    CHECK(reading.batteryMv == 3700);

    reading = {};
    CHECK(parseBatteryState(QStringLiteral("ok battery_mv=3900 adc_mv=1950"), &reading));
    CHECK(reading.adcMv == 1950);
    CHECK(reading.batteryMv == 3900);

    reading = {};
    CHECK(parseBatteryState(QStringLiteral("ok  adc_mv=1850   battery_mv=3700"), &reading));
    CHECK(reading.adcMv == 1850);
    CHECK(reading.batteryMv == 3700);
    CHECK(reading.ocvMv == 0 && reading.loadMa == 0 && reading.dropMv == 0);
    CHECK(reading.resistanceMOhm == -1);

    reading = {};
    CHECK(parseBatteryState(
        QStringLiteral(
            "ok battery_mv=3647 adc_mv=1824 ocv_mv=3700 load_ma=355 drop_mv=53 resistance_mohm=200"),
        &reading));
    CHECK(reading.batteryMv == 3647);
    CHECK(reading.adcMv == 1824);
    CHECK(reading.ocvMv == 3700);
    CHECK(reading.loadMa == 355);
    CHECK(reading.dropMv == 53);
    CHECK(reading.resistanceMOhm == 200);

    reading = {};
    CHECK(parseBatteryState(QStringLiteral("ok adc_mv=1850 battery_mv=3700 load_ma=0 drop_mv=0"),
                            &reading));
    CHECK(reading.loadMa == 0);
    CHECK(reading.dropMv == 0);
    CHECK(!parseBatteryState(QStringLiteral("ok adc_mv=1850 battery_mv=3700 load_ma=-1"),
                             &reading));
    CHECK(!parseBatteryState(QStringLiteral("ok adc_mv=1850 battery_mv=3700 drop_mv=abc"),
                             &reading));
    CHECK(!parseBatteryState(QStringLiteral("ok adc_mv=1850 battery_mv=3700 ocv_mv=0"),
                             &reading));
    CHECK(!parseBatteryState(
        QStringLiteral("ok adc_mv=1850 battery_mv=3700 resistance_mohm=-1"), &reading));

    CHECK(!parseBatteryState(QStringLiteral("err no battery"), &reading));
    CHECK(!parseBatteryState(QStringLiteral("okay adc_mv=1850 battery_mv=3700"), &reading));
    CHECK(!parseBatteryState(QStringLiteral("ok adc_mv=1850"), &reading));
    CHECK(!parseBatteryState(QStringLiteral("ok battery_mv=3700"), &reading));
    CHECK(!parseBatteryState(QStringLiteral("ok adc_mv= battery_mv=3700"), &reading));
    CHECK(!parseBatteryState(QStringLiteral("ok"), &reading));
    CHECK(!parseBatteryState(QStringLiteral("ok adc_mv=0 battery_mv=3700"), &reading));
    CHECK(!parseBatteryState(QStringLiteral("ok adc_mv=-1850 battery_mv=3700"), &reading));
    CHECK(!parseBatteryState(QStringLiteral("ok adc_mv=1850x battery_mv=3700"), &reading));
    CHECK(!parseBatteryState(QStringLiteral("ok xadc_mv=1850 battery_mv=3700"), &reading));
    CHECK(!parseBatteryState(QStringLiteral("ok my_battery_mv=3700 adc_mv=1850"), &reading));
}

void testAudioStateParsing() {
    AudioState state;
    const QString good = QStringLiteral(
        "ok playing=false level-dbfs=-99 volume-db=0 muted=false "
        "amplifier=true play-hz=16000 record-hz=16000 mic-enabled=true "
        "mic-muted=true tone-hz=0");
    CHECK(parseAudioState(good, &state));
    CHECK(!state.playing);
    CHECK(state.levelDbfs == -99);
    CHECK(state.volumeDb == 0.0);
    CHECK(!state.muted);
    CHECK(state.amplifier);
    CHECK(state.playHz == 16000);
    CHECK(state.recordHz == 16000);
    CHECK(state.micEnabled);
    CHECK(state.micMuted);
    CHECK(state.toneHz == 0);

    CHECK(parseAudioState(
        QStringLiteral("ok tone-hz=440 record-hz=48000 amplifier=false play-hz=0 "
                       "level-dbfs=-12 volume-db=-6.5 muted=true playing=true "
                       "mic-enabled=false mic-muted=false"),
        &state));
    CHECK(state.playing);
    CHECK(state.levelDbfs == -12);
    CHECK(state.volumeDb == -6.5);
    CHECK(state.muted);
    CHECK(!state.amplifier);
    CHECK(state.playHz == 0);
    CHECK(state.recordHz == 48000);
    CHECK(!state.micEnabled);
    CHECK(!state.micMuted);
    CHECK(state.toneHz == 440);

    const auto bad = [&](const QString& from, const QString& to) {
        QString reply = good;
        reply.replace(from, to);
        return reply;
    };
    state.levelDbfs = 42;
    CHECK(!parseAudioState(QStringLiteral("err no codec"), &state));
    CHECK(!parseAudioState(QStringLiteral("okay") + good.mid(2), &state));
    CHECK(!parseAudioState(bad(QStringLiteral(" tone-hz=0"), QString()), &state));
    CHECK(!parseAudioState(bad(QStringLiteral("playing=false"),
                               QStringLiteral("playing=yes")),
                           &state));
    CHECK(!parseAudioState(bad(QStringLiteral("playing=false"),
                               QStringLiteral("playing=false playing=false")),
                           &state));
    CHECK(!parseAudioState(bad(QStringLiteral("level-dbfs=-99"),
                               QStringLiteral("level-dbfs=-201")),
                           &state));
    CHECK(!parseAudioState(bad(QStringLiteral("level-dbfs=-99"),
                               QStringLiteral("level-dbfs=1")),
                           &state));
    CHECK(!parseAudioState(bad(QStringLiteral("level-dbfs=-99"),
                               QStringLiteral("level-dbfs=abc")),
                           &state));
    CHECK(!parseAudioState(bad(QStringLiteral("volume-db=0"),
                               QStringLiteral("volume-db=nan")),
                           &state));
    CHECK(!parseAudioState(bad(QStringLiteral("volume-db=0"),
                               QStringLiteral("volume-db=100")),
                           &state));
    CHECK(!parseAudioState(bad(QStringLiteral("play-hz=16000"),
                               QStringLiteral("play-hz=-1")),
                           &state));
    CHECK(!parseAudioState(bad(QStringLiteral("record-hz=16000"),
                               QStringLiteral("record-hz=400000")),
                           &state));
    CHECK(!parseAudioState(bad(QStringLiteral("tone-hz=0"),
                               QStringLiteral("tone-hz=-1")),
                           &state));
    CHECK(!parseAudioState(bad(QStringLiteral("tone-hz=0"),
                               QStringLiteral("tone-hz=20001")),
                           &state));
    CHECK(!parseAudioState(bad(QStringLiteral("mic-enabled=true"),
                               QStringLiteral("mic-enabled=yes")),
                           &state));
    CHECK(!parseAudioState(bad(QStringLiteral("mic-muted=true"),
                               QStringLiteral("mic-muted=maybe")),
                           &state));
    CHECK(!parseAudioState(bad(QStringLiteral("mic-muted=true"), QString()),
                           &state));
    CHECK(!parseAudioState(good + QStringLiteral(" junk"), &state));
    CHECK(state.levelDbfs == 42);
}

void testLedStateParsing() {
    LedState state;
    CHECK(parseLedState(QStringLiteral("ok frames=1 pixels=1 0=#001000"), &state));
    CHECK(state.frames == 1);
    CHECK(state.pixels == 1);
    CHECK(state.colors.size() == 1);
    CHECK(state.colors.value(0) == QStringLiteral("#001000"));

    CHECK(parseLedState(QStringLiteral("ok 1=#010203 pixels=2 frames=3 0=#AABBCC"),
                        &state));
    CHECK(state.frames == 3);
    CHECK(state.pixels == 2);
    CHECK(state.colors.size() == 2);
    CHECK(state.colors.value(0) == QStringLiteral("#aabbcc"));
    CHECK(state.colors.value(1) == QStringLiteral("#010203"));

    CHECK(parseLedState(QStringLiteral("ok frames=0 pixels=0"), &state));
    CHECK(state.frames == 0);
    CHECK(state.pixels == 0);
    CHECK(state.colors.isEmpty());

    state = {};
    CHECK(!parseLedState(QStringLiteral("err no led"), &state));
    CHECK(!parseLedState(QStringLiteral("okay frames=1 pixels=1 0=#001000"), &state));
    CHECK(!parseLedState(QStringLiteral("ok frames=1 pixels=1"), &state));
    CHECK(!parseLedState(QStringLiteral("ok frames=1"), &state));
    CHECK(!parseLedState(QStringLiteral("ok pixels=1 0=#001000"), &state));
    CHECK(!parseLedState(QStringLiteral("ok frames=-1 pixels=0"), &state));
    CHECK(!parseLedState(QStringLiteral("ok frames=1x pixels=1 0=#001000"), &state));
    CHECK(!parseLedState(QStringLiteral("ok frames=1 pixels=1 0=#00100"), &state));
    CHECK(!parseLedState(QStringLiteral("ok frames=1 pixels=1 0=#00100g"), &state));
    CHECK(!parseLedState(QStringLiteral("ok frames=1 pixels=2 0=#001000"), &state));
    CHECK(!parseLedState(QStringLiteral("ok frames=1 pixels=1 1=#001000"), &state));
    CHECK(!parseLedState(QStringLiteral("ok frames=1 pixels=1 0=#001000 0=#001000"), &state));
    CHECK(!parseLedState(QStringLiteral("ok frames=1 pixels=1 0=#001000 1=#001000"),
                         &state));
    CHECK(state.colors.isEmpty());
}

void testRadioStateParsing() {
    RadioState state;
    const QString good = QStringLiteral(
        "[INFO  machine] WiFi SoftAP: WPA2/WPA3 transition enabled (PWE Both) "
        "for SSID 'myssid'");
    CHECK(applyRadioLine(good, &state));
    CHECK(state.wifiSoftAp);
    CHECK(state.wifiSsid == QStringLiteral("myssid"));
    CHECK(state.wifiSecurity ==
          QStringLiteral("WPA2/WPA3 transition enabled (PWE Both)"));

    CHECK(applyRadioLine(
        QStringLiteral("WiFi SoftAP: WPA2-PSK for SSID 'lab ap'\r"), &state));
    CHECK(state.wifiSsid == QStringLiteral("lab ap"));
    CHECK(state.wifiSecurity == QStringLiteral("WPA2-PSK"));

    CHECK(!applyRadioLine(QStringLiteral("STAGE: ready"), &state));
    CHECK(!applyRadioLine(QStringLiteral("WiFi SoftAP: for SSID 'myssid'"), &state));
    CHECK(!applyRadioLine(QStringLiteral("WiFi SoftAP: WPA2 for SSID ''"), &state));
    CHECK(!applyRadioLine(QStringLiteral("WiFi SoftAP: WPA2 for SSID 'myssid"), &state));
    CHECK(!applyRadioLine(QStringLiteral("WiFi SoftAP: WPA2 for SSID"), &state));
    CHECK(!applyRadioLine(QStringLiteral("WiFi SoftAP:"), &state));
    CHECK(state.wifiSoftAp);
    CHECK(state.wifiSsid == QStringLiteral("lab ap"));
    CHECK(state.wifiSecurity == QStringLiteral("WPA2-PSK"));

    CHECK(state.bleState.isEmpty());
    CHECK(applyBleLine(QStringLiteral(
        "[INFO  periph::radio::ble_hci] BLE: 7 functions intercepted "
        "(ESP32/C3/S3 controller, VHCI)"), &state));
    CHECK(state.bleState == QStringLiteral("7 functions intercepted"));
    CHECK(applyBleLine(QStringLiteral("BLE: 3 functions intercepted (VHCI)"), &state));
    CHECK(state.bleState == QStringLiteral("3 functions intercepted"));
    CHECK(applyBleLine(QStringLiteral(
        "[INFO  periph::radio::ble_hci] BLE: no VHCI symbols found "
        "(firmware may not use Bluetooth)"), &state));
    CHECK(state.bleState == QStringLiteral("No BLE symbols in firmware"));
    CHECK(!applyBleLine(QStringLiteral(
        "[WARN  periph::radio::ble_hci] BLE: no read_mac_wrapper in the ELF; "
        "Read_BD_ADDR returns zeros"), &state));
    CHECK(!applyBleLine(QStringLiteral(
        "[INFO  periph::radio::ble_hci] BLE: intercepting 'esp_bt_controller_init' "
        "at 0x42029D38"), &state));
    CHECK(!applyBleLine(QStringLiteral("BLE: forwarding intercept: cmd"), &state));
    CHECK(!applyBleLine(QStringLiteral("BLE:"), &state));
    CHECK(!applyBleLine(QStringLiteral("STAGE: ready"), &state));
    CHECK(state.bleState == QStringLiteral("No BLE symbols in firmware"));
    CHECK(state.wifiSsid == QStringLiteral("lab ap"));
}

void testWavHeaderParsing() {
    WavFormat format;
    const QByteArray good = makePcmWavHeader(1, 16000, 16, 64000);
    CHECK(parseWavHeader(good, &format));
    CHECK(format.channels == 1);
    CHECK(format.sampleRate == 16000);
    CHECK(format.bits == 16);
    CHECK(format.blockAlign == 2);
    CHECK(format.dataOffset == 44);
    CHECK(format.isValid());

    CHECK(parseWavHeader(makePcmWavHeader(2, 48000, 16, 0), &format));
    CHECK(format.channels == 2);
    CHECK(format.sampleRate == 48000);
    CHECK(format.blockAlign == 4);

    CHECK(!parseWavHeader(good.left(20), &format));
    CHECK(!parseWavHeader(good.left(36), &format));
    CHECK(!parseWavHeader(QByteArrayLiteral("RIFF\0\0\0\0WAVE"), &format));

    QByteArray bad = good;
    bad[20] = char(3);
    CHECK(!parseWavHeader(bad, &format));
    bad = good;
    bad[22] = 0;
    bad[23] = 0;
    CHECK(!parseWavHeader(bad, &format));
    bad = good;
    bad[34] = char(8);
    bad[35] = 0;
    CHECK(!parseWavHeader(bad, &format));
}

void testLiveAudioSampleRate() {
    LiveAudioRate rate;
    CHECK(rate.rate() == 16000);
    CHECK(!rate.hasReport());
    rate.reset(0);
    CHECK(rate.rate() == 16000);
    CHECK(!rate.hasReport());
    rate.reset(48000);
    CHECK(rate.rate() == 48000);
    rate.reset(16000);
    CHECK(rate.rate() == 16000);

    AudioState state;
    CHECK(parseAudioState(QStringLiteral(
              "ok playing=true level-dbfs=-12 volume-db=0 muted=false "
              "amplifier=true play-hz=48000 record-hz=16000 mic-enabled=true "
              "mic-muted=true tone-hz=0"),
          &state));
    CHECK(rate.updateFromCodec(state.playHz));
    CHECK(rate.hasReport());
    CHECK(rate.rate() == 48000);
    CHECK(!rate.updateFromCodec(state.playHz));
    CHECK(rate.rate() == 48000);

    CHECK(parseAudioState(QStringLiteral(
              "ok playing=false level-dbfs=-99 volume-db=-20 muted=true "
              "amplifier=false play-hz=0 record-hz=0 mic-enabled=false "
              "mic-muted=false tone-hz=0"),
          &state));
    CHECK(!rate.updateFromCodec(state.playHz));
    CHECK(rate.rate() == 48000);
    CHECK(!rate.updateFromCodec(999));
    CHECK(!rate.updateFromCodec(384001));
    CHECK(rate.rate() == 48000);

    LiveAudioRate fallbackRate;
    CHECK(!fallbackRate.updateFromCodec(0));
    CHECK(!fallbackRate.hasReport());
    CHECK(fallbackRate.rate() == 16000);
    CHECK(!fallbackRate.updateFromCodec(999));
    CHECK(!fallbackRate.hasReport());

    fallbackRate.reset(16000);
    CHECK(!fallbackRate.hasReport());
    CHECK(!fallbackRate.updateFromCodec(16000));
    CHECK(fallbackRate.hasReport());
    CHECK(fallbackRate.rate() == 16000);
}

void testSdCardStateParsing() {
    SdCardState state;
    CHECK(state.mount == SdCardState::Mount::Unknown);
    CHECK(state.sizeMiB == 0);
    CHECK(state.files.isEmpty());
    CHECK(!applySdCardLine(QStringLiteral("STAGE: sd ready"), &state));
    CHECK(!applySdCardLine(QStringLiteral("SD: file orphan.txt"), &state));

    CHECK(applySdCardLine(QStringLiteral("SD: mounted 4 MiB"), &state));
    CHECK(state.mount == SdCardState::Mount::Mounted);
    CHECK(state.sizeMiB == 4);
    CHECK(state.files.isEmpty());
    CHECK(state.note.isEmpty());

    CHECK(applySdCardLine(QStringLiteral("SD: file hello.txt"), &state));
    CHECK(applySdCardLine(QStringLiteral("SD: file notes.txt"), &state));
    CHECK(applySdCardLine(QStringLiteral("SD: file hello.txt"), &state));
    CHECK(state.files.size() == 2);
    CHECK(state.files.value(0) == QStringLiteral("hello.txt"));
    CHECK(state.files.value(1) == QStringLiteral("notes.txt"));

    // A second mount line replaces the previous card contents.
    CHECK(applySdCardLine(QStringLiteral("SD: mounted 16 MiB"), &state));
    CHECK(state.mount == SdCardState::Mount::Mounted);
    CHECK(state.sizeMiB == 16);
    CHECK(state.files.isEmpty());

    CHECK(isMissingSdImageError(QStringLiteral(
        "Error: --cosim-board: board.json: device sd: ./card.img: No such file or directory (os error 2)")));
    CHECK(!isMissingSdImageError(QStringLiteral(
        "[INFO cosim::parts] co-simulation: device sd: SD card ./card.img")));
    CHECK(!isMissingSdImageError(QStringLiteral("Error: --cosim-board: board.json: bad json")));
    CHECK(sdEjectCommand() == QStringLiteral("sd eject"));
    CHECK(sdInsertCommand() == QStringLiteral("sd insert card.img,slot=1"));

    CHECK(applySdCardLine(QStringLiteral("SD: no card (ESP_FAIL)"), &state));
    CHECK(state.mount == SdCardState::Mount::NoCard);
    CHECK(state.sizeMiB == 0);
    CHECK(state.files.isEmpty());
    CHECK(state.note == QStringLiteral("Card image is invalid or unreadable."));

    CHECK(!applySdCardLine(QStringLiteral("SD: mounted nope MiB"), &state));
    CHECK(!applySdCardLine(QStringLiteral("SD: mounted 4 GiB"), &state));
    CHECK(!applySdCardLine(QStringLiteral("SD: mounted 4"), &state));
    CHECK(!applySdCardLine(QStringLiteral("SD: mounted -4 MiB"), &state));
    CHECK(!applySdCardLine(QStringLiteral("SD: mounted 4 MiB extra"), &state));
    CHECK(!applySdCardLine(QStringLiteral("SD: unknown"), &state));
    CHECK(state.mount == SdCardState::Mount::NoCard);

    CHECK(applySdCardLine(QStringLiteral("SD: mounted   8   MiB"), &state));
    CHECK(state.mount == SdCardState::Mount::Mounted);
    CHECK(state.sizeMiB == 8);
    CHECK(state.note.isEmpty());
    CHECK(applySdCardLine(QStringLiteral("SD: could not list /sdcard"), &state));
    CHECK(state.mount == SdCardState::Mount::Mounted);
    CHECK(state.note == QStringLiteral("could not list /sdcard"));

    state.files.append(QStringLiteral("old.txt"));
    setSdCardUnknown(&state, QStringLiteral("Press Reset to read the SD card."));
    CHECK(state.mount == SdCardState::Mount::Unknown);
    CHECK(state.sizeMiB == 0);
    CHECK(state.files.isEmpty());
    CHECK(state.note == QStringLiteral("Press Reset to read the SD card."));
    CHECK(applySdCardLine(QStringLiteral("SD: mounted 4 MiB"), &state));
    CHECK(state.mount == SdCardState::Mount::Mounted);
    CHECK(state.note.isEmpty());
}

void testSdCardCorruptRootGuard() {
    const QString corruptNote = QStringLiteral(
        "Card root looks corrupt: non-printable file names skipped.");
    const QStringList badLines = {
        QStringLiteral("SD: file bad") + QChar(0x03) + QStringLiteral("name.txt"),
        QStringLiteral("SD: file bad") + QChar(0xfffd) + QStringLiteral("name.txt"),
        QStringLiteral("SD: file line") + QChar(0x2028) + QStringLiteral("break.txt"),
        QStringLiteral("SD: file para") + QChar(0x2029) + QStringLiteral("break.txt"),
        QStringLiteral("SD: file soft") + QChar(0x00ad) + QStringLiteral("hyphen.txt"),
        QStringLiteral("SD: file \ttab.txt"),
        QStringLiteral("SD: file lead\tname.txt"),
        QStringLiteral("SD: file lone") + QChar(0xd800) + QStringLiteral("surrogate.txt"),
        QStringLiteral("SD: file unassigned") + QChar(0xfdd0) + QStringLiteral(".txt"),
    };
    for (const QString& line : badLines) {
        SdCardState state;
        CHECK(applySdCardLine(QStringLiteral("SD: mounted 4 MiB"), &state));
        CHECK(applySdCardLine(QStringLiteral("SD: file good.txt"), &state));
        CHECK(state.note.isEmpty());
        CHECK(applySdCardLine(line, &state));
        CHECK(state.files == QStringList{QStringLiteral("good.txt")});
        CHECK(state.note == corruptNote);

        // The note stays after a later valid name, and a new mount clears it.
        CHECK(applySdCardLine(QStringLiteral("SD: file after.txt"), &state));
        CHECK(state.files == QStringList({QStringLiteral("good.txt"),
                                          QStringLiteral("after.txt")}));
        CHECK(state.note == corruptNote);
        CHECK(applySdCardLine(QStringLiteral("SD: mounted 4 MiB"), &state));
        CHECK(state.files.isEmpty());
        CHECK(state.note.isEmpty());
    }

    SdCardState state;
    CHECK(applySdCardLine(QStringLiteral("SD: mounted 4 MiB"), &state));
    const QString printableUnicode = QStringLiteral("SD: file caf") + QChar(0x00e9) +
                                      QStringLiteral(".txt");
    CHECK(applySdCardLine(printableUnicode, &state));
    CHECK(applySdCardLine(QStringLiteral("SD: file my notes.txt"), &state));
    CHECK(state.files == QStringList({QStringLiteral("caf") + QChar(0x00e9) +
                                          QStringLiteral(".txt"),
                                      QStringLiteral("my notes.txt")}));
    CHECK(state.note.isEmpty());
}

void testSetupRunFiles() {
    QTemporaryDir temp;
    CHECK(temp.isValid());
    if (!temp.isValid()) {
        return;
    }

    QList<SetupFile> files = setupRunFiles(temp.path(), QString());
    CHECK(files.size() == 7);
    CHECK(files.value(0).name == QStringLiteral("board.json"));
    CHECK(files.value(1).name == QStringLiteral("ili9341.wasm"));
    CHECK(files.value(2).name == QStringLiteral("ft6336g.wasm"));
    CHECK(files.value(3).name == QStringLiteral("es8311.wasm"));
    CHECK(files.value(4).name == QStringLiteral("ws2812.wasm"));
    CHECK(files.value(5).name == QStringLiteral("battery.wasm"));
    CHECK(files.value(6).name == QStringLiteral("card.img"));
    CHECK(files.value(6).isCard);
    CHECK(!files.value(6).required);
    CHECK(files.value(6).path.contains(QStringLiteral("lcdwiki_es3c28p")));
    for (const SetupFile& file : files) {
        CHECK(!file.exists);
    }

    const QList<SetupFile> bareFirmware = activeFirmwareRunFiles(false);
    CHECK(bareFirmware.size() == 1);
    CHECK(bareFirmware.value(0).name == QStringLiteral("firmware.bin"));
    CHECK(bareFirmware.value(0).required);
    const QList<SetupFile> elfFirmware = activeFirmwareRunFiles(true);
    CHECK(elfFirmware.size() == 2);
    CHECK(elfFirmware.value(0).name == QStringLiteral("firmware.bin"));
    CHECK(elfFirmware.value(1).name == QStringLiteral("firmware.elf"));
    CHECK(elfFirmware.value(1).required);

    const auto createFile = [](const QString& path) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly)) {
            return false;
        }
        file.write("x");
        file.close();
        return true;
    };
    for (int i = 0; i < 6; ++i) {
        CHECK(createFile(files.value(i).path));
    }
    files = setupRunFiles(temp.path(), QString());
    for (int i = 0; i < 6; ++i) {
        CHECK(files.value(i).exists);
        CHECK(files.value(i).required);
    }
    CHECK(!files.value(6).exists);

    CHECK(createFile(files.value(6).path));
    files = setupRunFiles(temp.path(), QString());
    CHECK(files.value(6).exists);
    CHECK(!files.value(6).required);

    const QString customCard = temp.filePath(QStringLiteral("custom.img"));
    CHECK(createFile(customCard));
    files = setupRunFiles(temp.path(), customCard);
    CHECK(files.size() == 7);
    CHECK(files.value(6).path == customCard);
    CHECK(files.value(6).exists);
    CHECK(files.value(6).required);
    CHECK(files.value(6).isCard);

    const QString missingCard = temp.filePath(QStringLiteral("missing.img"));
    files = setupRunFiles(temp.path(), missingCard);
    CHECK(files.value(6).path == missingCard);
    CHECK(!files.value(6).exists);
    CHECK(files.value(6).required);
}

void testFirmwareLibrary() {
    QTemporaryDir repo;
    QTemporaryDir files;
    CHECK(repo.isValid());
    CHECK(files.isValid());
    if (!repo.isValid() || !files.isValid()) {
        return;
    }
    const auto createFile = [](const QString& path, const QByteArray& data = QByteArrayLiteral("x")) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly)) {
            return false;
        }
        file.write(data);
        file.close();
        return true;
    };
    QTemporaryDir emptyRepo;
    CHECK(emptyRepo.isValid());
    if (emptyRepo.isValid()) {
        FirmwareLibrary emptyLibrary;
        emptyLibrary.load(emptyRepo.path());
        CHECK(emptyLibrary.entries().size() == 2);
        CHECK(FirmwareLibrary::status(emptyLibrary.entries().value(0)) ==
              FirmwareStatus::Missing);
        CHECK(FirmwareLibrary::status(emptyLibrary.entries().value(1)) ==
              FirmwareStatus::Missing);
        CHECK(FirmwareLibrary::statusText(emptyLibrary.entries().value(0)) ==
              QStringLiteral("Missing"));
    }

    // Long button names keep their trailing duplicate suffix visible.
    CHECK(FirmwareLibrary::compactButtonName(QStringLiteral("coremark_es3c28p")) ==
          QStringLiteral("coremark_es3c28p"));
    CHECK(FirmwareLibrary::compactButtonName(QStringLiteral("coremark_es3c28p (2)")) ==
          QStringLiteral("coremark_es... (2)"));
    CHECK(FirmwareLibrary::compactButtonName(QStringLiteral("coremark_es3c28p (3)")) ==
          QStringLiteral("coremark_es... (3)"));
    CHECK(FirmwareLibrary::compactButtonName(QStringLiteral("coremark_es3c28p (10)")) ==
          QStringLiteral("coremark_e... (10)"));
    CHECK(FirmwareLibrary::compactButtonName(QStringLiteral("coremark_es3c28p_extra")) ==
          QStringLiteral("coremark_es3c28..."));
    CHECK(FirmwareLibrary::compactButtonName(QStringLiteral("Smoke Demo")) ==
          QStringLiteral("Smoke Demo"));

    const QString demoBin = repo.filePath(QStringLiteral(
        "firmware/lcdwiki_es3c28p_demo/lcdwiki_es3c28p_demo.bin"));
    const QString demoElf = repo.filePath(QStringLiteral(
        "firmware/lcdwiki_es3c28p_demo/build/lcdwiki_es3c28p_demo.elf"));
    const QString coreBin = repo.filePath(QStringLiteral(
        "firmware/coremark_es3c28p/coremark_es3c28p.bin"));
    const QString coreElf = repo.filePath(QStringLiteral(
        "firmware/coremark_es3c28p/build/coremark_es3c28p.elf"));
    CHECK(createFile(demoBin));
    CHECK(createFile(demoElf));
    CHECK(createFile(coreBin));
    CHECK(createFile(coreElf));

    FirmwareLibrary library;
    library.load(repo.path());
    CHECK(library.entries().size() == 2);
    CHECK(library.entries().value(0).id == FirmwareLibrary::demoId());
    CHECK(library.entries().value(0).name == QStringLiteral("ES3C28P Demo"));
    CHECK(library.entries().value(0).builtin);
    CHECK(library.entries().value(1).id == FirmwareLibrary::coremarkId());
    CHECK(library.entries().value(1).name == QStringLiteral("CoreMark"));
    CHECK(library.selectedId().isEmpty());
    CHECK(library.selectedEntry() == nullptr);
    CHECK(FirmwareLibrary::statusText(library.entries().value(0)) == QStringLiteral("Ready"));
    CHECK(FirmwareLibrary::statusText(library.entries().value(1)) == QStringLiteral("Ready"));
    CHECK(library.setSelectedId(FirmwareLibrary::coremarkId()));
    CHECK(library.selectedEntry() && library.selectedEntry()->name == QStringLiteral("CoreMark"));
    CHECK(!library.setSelectedId(QStringLiteral("no-such-entry")));
    CHECK(!library.removeEntry(FirmwareLibrary::demoId()));

    // ELF lookup finds the same folder first, then build/ next to the .bin.
    const QString pairDir = files.filePath(QStringLiteral("pair"));
    const QString pairBin = pairDir + QStringLiteral("/My Firmware.bin");
    CHECK(createFile(pairBin));
    CHECK(FirmwareLibrary::findMatchingElf(pairBin).isEmpty());
    CHECK(createFile(pairDir + QStringLiteral("/build/My Firmware.elf")));
    CHECK(FirmwareLibrary::findMatchingElf(pairBin) ==
          QDir::cleanPath(pairDir + QStringLiteral("/build/My Firmware.elf")));
    CHECK(createFile(pairDir + QStringLiteral("/My Firmware.elf")));
    CHECK(FirmwareLibrary::findMatchingElf(pairBin) ==
          QDir::cleanPath(pairDir + QStringLiteral("/My Firmware.elf")));

    const QString customId = library.addCustomEntry(pairBin);
    CHECK(!customId.isEmpty());
    CHECK(library.customCount() == 1);
    const FirmwareEntry* custom = library.find(customId);
    CHECK(custom != nullptr);
    if (custom) {
        CHECK(custom->name == QStringLiteral("My Firmware"));
        CHECK(!custom->builtin);
        CHECK(custom->elfPath == QDir::cleanPath(pairDir + QStringLiteral("/My Firmware.elf")));
        CHECK(FirmwareLibrary::status(*custom) == FirmwareStatus::Ready);
        CHECK(!FirmwareLibrary::hasMissingElf(*custom));
        CHECK(FirmwareLibrary::entryError(*custom).isEmpty());
    }

    const QString duplicateId = library.addCustomEntry(pairBin);
    CHECK(!duplicateId.isEmpty());
    const FirmwareEntry* duplicate = library.find(duplicateId);
    CHECK(duplicate && duplicate->name == QStringLiteral("My Firmware (2)"));
    CHECK(library.removeEntry(duplicateId));

    // Bin-only entries are valid and remove any old staged ELF.
    const QString bareBin = files.filePath(QStringLiteral("bare.bin"));
    CHECK(createFile(bareBin));
    const QString bareId = library.addCustomEntry(bareBin);
    CHECK(!bareId.isEmpty());
    const FirmwareEntry* bare = library.find(bareId);
    CHECK(bare != nullptr);
    if (bare) {
        CHECK(FirmwareLibrary::status(*bare) == FirmwareStatus::NoElf);
        CHECK(!FirmwareLibrary::hasMissingElf(*bare));
        CHECK(FirmwareLibrary::entryError(*bare).isEmpty());
        CHECK(FirmwareLibrary::statusText(*bare) == QStringLiteral("No ELF"));
        const QString bareScript = FirmwareLibrary::stageScript(
            QStringLiteral("/tmp/run's"), *bare);
        CHECK(bareScript.contains(QStringLiteral("firmware.bin.tmp")));
        CHECK(bareScript.contains(QStringLiteral("rm -f '/tmp/run'\\''s/firmware.elf.tmp' "
                                                 "'/tmp/run'\\''s/firmware.elf'")));
        CHECK(!bareScript.contains(QStringLiteral("firmware.elf.tmp'\n")));
    }

    // Missing files show Missing, and clearing an ELF returns to No ELF.
    const QString missingBin = files.filePath(QStringLiteral("gone.bin"));
    CHECK(createFile(missingBin));
    const QString goneId = library.addCustomEntry(missingBin);
    CHECK(!goneId.isEmpty());
    QFile::remove(missingBin);
    const FirmwareEntry* gone = library.find(goneId);
    CHECK(gone != nullptr);
    if (gone) {
        CHECK(FirmwareLibrary::status(*gone) == FirmwareStatus::Missing);
        CHECK(FirmwareLibrary::entryError(*gone).contains(QStringLiteral("missing or empty")));
        CHECK(FirmwareLibrary::statusText(*gone) == QStringLiteral("Missing"));
    }
    CHECK(createFile(pairDir + QStringLiteral("/NoElf.bin")));
    const QString noElfId = library.addCustomEntry(pairDir + QStringLiteral("/NoElf.bin"));
    CHECK(!noElfId.isEmpty());
    CHECK(library.setCustomElf(noElfId, pairDir + QStringLiteral("/missing.elf")));
    const FirmwareEntry* missingElf = library.find(noElfId);
    CHECK(missingElf && FirmwareLibrary::status(*missingElf) == FirmwareStatus::Missing);
    CHECK(missingElf && FirmwareLibrary::hasMissingElf(*missingElf));
    CHECK(library.setCustomElf(noElfId, QString()));
    missingElf = library.find(noElfId);
    CHECK(missingElf && FirmwareLibrary::status(*missingElf) == FirmwareStatus::NoElf);
    CHECK(missingElf && !FirmwareLibrary::hasMissingElf(*missingElf));
    CHECK(!library.setCustomElf(FirmwareLibrary::demoId(), pairBin));

    // Staging copies to temp names, verifies size, then renames.
    const FirmwareEntry* ready = library.find(customId);
    CHECK(ready != nullptr);
    if (ready) {
        const QString script = FirmwareLibrary::stageScript(
            QStringLiteral("/tmp/run's"), *ready);
        CHECK(script.startsWith(QStringLiteral("set -e\n")));
        CHECK(script.contains(QStringLiteral("mkdir -p '/tmp/run'\\''s'")));
        CHECK(script.contains(QStringLiteral("firmware.bin.tmp")));
        CHECK(script.contains(QStringLiteral("firmware.elf.tmp")));
        CHECK(script.contains(QStringLiteral("wslpath -u")));
        CHECK(script.contains(QStringLiteral("mv -f")));
        CHECK(script.contains(QStringLiteral("test -s")));
        CHECK(!script.contains(QStringLiteral("firmware staged")));
    }

    // Source paths with an apostrophe are shell quoted in the copy script.
    const QString quoteBin = files.filePath(QStringLiteral("quote's dir/q.bin"));
    CHECK(createFile(quoteBin));
    const QString quoteId = library.addCustomEntry(quoteBin);
    CHECK(!quoteId.isEmpty());
    const FirmwareEntry* quoteEntry = library.find(quoteId);
    CHECK(quoteEntry != nullptr);
    if (quoteEntry) {
        const QString script = FirmwareLibrary::stageScript(QStringLiteral("/tmp/run"),
                                                            *quoteEntry);
        QString quotedBin = QDir::cleanPath(quoteBin);
        quotedBin.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
        CHECK(script.contains(quotedBin));
    }

    // The custom list is limited to 16 entries.
    while (library.customCount() < FirmwareLibrary::kMaxCustomEntries) {
        CHECK(!library.addCustomEntry(pairBin).isEmpty());
    }
    CHECK(library.customCount() == FirmwareLibrary::kMaxCustomEntries);
    CHECK(library.addCustomEntry(bareBin).isEmpty());

    // Selection and custom entries survive save and load.
    CHECK(library.setSelectedId(customId));
    library.save();
    FirmwareLibrary reloaded;
    reloaded.load(repo.path());
    CHECK(reloaded.entries().size() == 2 + reloaded.customCount());
    CHECK(reloaded.find(customId) != nullptr);
    CHECK(reloaded.selectedId() == customId);
    CHECK(reloaded.find(customId) &&
          reloaded.find(customId)->binPath == QDir::cleanPath(pairBin));
    CHECK(reloaded.removeEntry(customId));
    CHECK(reloaded.selectedId().isEmpty());
    CHECK(reloaded.selectedEntry() == nullptr);
    CHECK(!reloaded.find(customId));
    CHECK(reloaded.addCustomEntry(files.filePath(QStringLiteral("missing.bin"))).isEmpty());
}

void testBleSettings() {
    Settings settings;
    CHECK(settings.bleHciBackend().isEmpty());
    CHECK(settings.bleBackendLabel() == QStringLiteral("Built-in virtual controller"));

    settings.bleController = BleController::ExternalTcp;
    settings.bleHost = QStringLiteral("192.168.1.20");
    settings.blePort = 9600;
    CHECK(settings.bleHciBackend() == QStringLiteral("tcp:192.168.1.20:9600"));
    CHECK(settings.bleBackendLabel() ==
          QStringLiteral("External controller (tcp:192.168.1.20:9600)"));
    settings.bleHost = QStringLiteral("  ");
    settings.blePort = 0;
    CHECK(settings.bleHciBackend() == QStringLiteral("tcp:127.0.0.1:9544"));

    settings.bleController = BleController::ExternalAdapter;
    settings.bleAdapter = QStringLiteral("hci1");
    CHECK(settings.bleHciBackend() == QStringLiteral("hci1"));
    CHECK(settings.bleBackendLabel() == QStringLiteral("External adapter (hci1)"));
    settings.bleAdapter = QString();
    CHECK(settings.bleHciBackend() == QStringLiteral("hci0"));
}

void testRunFolderCheck() {
    SetupFile board;
    board.name = QStringLiteral("board.json");
    SetupFile card;
    card.name = QStringLiteral("card.img");
    card.required = false;
    card.isCard = true;
    const QList<SetupFile> files = {board, card};

    const QString script = runFolderCheckScript(
        QStringLiteral("/home/agent/esp-emu-run/es3c28p"), files);
    CHECK(script == QStringLiteral(
                       "[ -f '/home/agent/esp-emu-run/es3c28p/board.json' ] || "
                       "printf '%s\\n' 'board.json'; "
                       "[ -f '/home/agent/esp-emu-run/es3c28p/card.img' ] || "
                       "printf '%s\\n' 'card.img'"));
    CHECK(runFolderCheckScript(QStringLiteral("/tmp/run's"), files)
              .startsWith(QStringLiteral("[ -f '/tmp/run'\\''s/board.json' ] || ")));
    CHECK(runFolderCardSizeScript(QStringLiteral("/home/agent/esp-emu-run/es3c28p")) ==
          QStringLiteral("stat -c 'CARD_SIZE %s' "
                         "'/home/agent/esp-emu-run/es3c28p/card.img' 2>/dev/null || true"));
    CHECK(runFolderCardSizeScript(QStringLiteral("/tmp/run's")) ==
          QStringLiteral("stat -c 'CARD_SIZE %s' "
                         "'/tmp/run'\\''s/card.img' 2>/dev/null || true"));
    CHECK(parseRunFolderCardBytes(
              QStringLiteral("board.json\nCARD_SIZE 4194304\n")) == 4194304);
    CHECK(parseRunFolderCardBytes(QStringLiteral("CARD_SIZE 0\n")) == 0);
    CHECK(parseRunFolderCardBytes(QStringLiteral("CARD_SIZE nope\n")) == 0);
    CHECK(parseRunFolderCardBytes(QString()) == 0);

    QStringList missing = parseMissingRunFiles(QStringLiteral("board.json\r\n\ncard.img\n"));
    CHECK(missing.size() == 2);
    CHECK(missing.value(0) == QStringLiteral("board.json"));
    CHECK(missing.value(1) == QStringLiteral("card.img"));
    CHECK(parseMissingRunFiles(QStringLiteral("board.json\nCARD_SIZE 4194304\ncard.img\n")) ==
          missing);
    CHECK(parseMissingRunFiles(QString()).isEmpty());

    QByteArray utf16;
    utf16.append("\xff\xfe" "H\x00i\x00\n\x00", 8);
    CHECK(decodeWslOutput(utf16) == QStringLiteral("Hi\n"));
    QByteArray utf16NoBom;
    utf16NoBom.append("A\x00" "B\x00" "\n\x00", 6);
    CHECK(decodeWslOutput(utf16NoBom) == QStringLiteral("AB\n"));
    CHECK(decodeWslOutput(QByteArray("plain text\n")) == QStringLiteral("plain text\n"));
    CHECK(decodeWslOutput(QByteArray()).isEmpty());

    const QString message = runFolderCheckErrorMessage(
        QStringLiteral("Debian"),
        QStringLiteral("wsl.exe exit code 127.\nThere is no distribution."));
    CHECK(message.contains(QStringLiteral("Could not check the run folder in WSL.")));
    CHECK(message.contains(QStringLiteral("Details:")));
    CHECK(message.contains(QStringLiteral("exit code 127")));
    CHECK(message.contains(QStringLiteral("There is no distribution.")));
    CHECK(message.contains(QStringLiteral("How to fix:")));
    CHECK(message.contains(QStringLiteral("wsl.exe -d \"Debian\" -- true")));
    CHECK(message.contains(QStringLiteral("Check and copy files")));
    CHECK(runFolderCheckErrorMessage(QStringLiteral("Debian"), QString())
              .contains(QStringLiteral("gave no details")));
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
    QStringList commandReplies;
    QObject::connect(&client, &EmuControlClient::pingMeasured, [&](double ms) {
        ++pingCount;
        lastPingMs = ms;
    });
    QObject::connect(&client, &EmuControlClient::commandReply,
                     [&](const QString& command, const QString& reply) {
                         commandReplies.append(command + QLatin1Char('=') + reply);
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
    CHECK(commandReplies.size() == 2);
    CHECK(commandReplies.value(0) == QStringLiteral("redraw=ok"));
    CHECK(commandReplies.value(1) == QStringLiteral("reset=ok"));

    client.disconnectFromHost();
    pumpEvents(20);
}

void testProcessCommands() {
    const QString tag = EmuProcessCommand::tagForPid(4242);
    CHECK(tag == QStringLiteral("es3c28p-gui-4242"));
    CHECK(EmuProcessCommand::tagForPid(4243) != tag);

    CHECK(EmuProcessCommand::wslPath(
              QStringLiteral("C:\\Users\\Test User\\Temp\\a.wav")) ==
          QStringLiteral("/mnt/c/Users/Test User/Temp/a.wav"));
    CHECK(EmuProcessCommand::wslPath(QStringLiteral("/mnt/c/a.wav")) ==
          QStringLiteral("/mnt/c/a.wav"));

    const QString start = EmuProcessCommand::startScript(
        tag, QStringLiteral("/home/agent/esp-emu-run/es3c28p"), 5555, 5556,
        QStringLiteral("C:/Users/Test User/AppData/Local/Temp/es3c28p-gui-audio-4242.wav"));
    CHECK(start == QStringLiteral(
                       "command -v esp-emu >/dev/null 2>&1 || "
                       "{ echo 'esp-emu not found in WSL; use Setup to check it' >&2; exit 127; }; "
                       "cd '/home/agent/esp-emu-run/es3c28p' && exec -a es3c28p-gui-4242 "
                       "esp-emu --chip esp32s3 --firmware firmware.bin "
                       "--elf firmware.elf "
                       "--psram-size 8M --cosim-board board.json "
                       "--uart-tcp 127.0.0.1:5555 --control-tcp 127.0.0.1:5556 "
                       "--part-wav 'codec=/mnt/c/Users/Test User/AppData/Local/Temp/"
                       "es3c28p-gui-audio-4242.wav'"));

    const QString noElfStart = EmuProcessCommand::startScript(
        tag, QStringLiteral("/home/agent/esp-emu-run/es3c28p"), 5555, 5556, QString(),
        QString(), false);
    CHECK(noElfStart.contains(QStringLiteral(
        "--firmware firmware.bin --psram-size 8M --cosim-board board.json")));
    CHECK(!noElfStart.contains(QStringLiteral("--elf")));

    const QString externalStart = EmuProcessCommand::startScript(
        tag, QStringLiteral("/home/agent/esp-emu-run/es3c28p"), 5555, 5556,
        QString(), QStringLiteral("tcp:127.0.0.1:9544"));
    CHECK(externalStart.contains(
        QStringLiteral("--elf firmware.elf --psram-size 8M")));
    CHECK(externalStart.endsWith(
        QStringLiteral("--control-tcp 127.0.0.1:5556 --ble-hci 'tcp:127.0.0.1:9544'")));

    const QString adapterStart = EmuProcessCommand::startScript(
        tag, QStringLiteral("/home/agent/esp-emu-run/es3c28p"), 5555, 5556,
        QString(), QStringLiteral("hci0"));
    CHECK(adapterStart.endsWith(
        QStringLiteral("--control-tcp 127.0.0.1:5556 --ble-hci 'hci0'")));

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

void testMacros() {
    CHECK(Macros::tapDownCommand() == QStringLiteral("part touch input down:120,160"));
    CHECK(Macros::tapUpCommand() == QStringLiteral("part touch input up"));
    CHECK(Macros::batterySetCommand(3600) ==
          QStringLiteral("part battery input set:voltage=3.60"));
    CHECK(Macros::batterySetCommand(1850) ==
          QStringLiteral("part battery input set:voltage=1.85"));
    CHECK(Macros::batteryPowerCommand(true) ==
          QStringLiteral("part battery input set:usb-power=1"));
    CHECK(Macros::batteryPowerCommand(false) ==
          QStringLiteral("part battery input set:usb-power=0"));
    CHECK(Macros::batteryLoadCommand(40) ==
          QStringLiteral("part battery input set:load-ma=40"));
    CHECK(Macros::batteryLoadCommand(0) ==
          QStringLiteral("part battery input set:load-ma=0"));
    CHECK(Macros::isReadyLine(QStringLiteral("STAGE: ready")));
    CHECK(Macros::isReadyLine(QStringLiteral("STAGE:  ready ")));
    CHECK(!Macros::isReadyLine(QStringLiteral("STAGE: boot")));
    CHECK(!Macros::isReadyLine(QStringLiteral("stage: ready")));
    CHECK(!Macros::isReadyLine(QStringLiteral("TOUCH: x=120 y=160")));
}

void testLogSave() {
    const QDateTime time(QDate(2026, 12, 24), QTime(5, 6, 7));
    CHECK(LogSave::defaultLogFileName(time) ==
          QStringLiteral("es3c28p-uart-20261224-050607.log"));

    QTemporaryDir temp;
    CHECK(temp.isValid());
    if (!temp.isValid()) {
        return;
    }
    const QString path = temp.filePath(QStringLiteral("uart.log"));
    const QString longLine = QStringLiteral("LONG ") + QString(400, QLatin1Char('x'));
    const QString text = QStringLiteral("STAGE: boot\n") + longLine +
                         QStringLiteral("\ncaf") + QChar(0x00e9) + QStringLiteral("\n");
    CHECK(LogSave::writeLogFile(path, text));
    QFile file(path);
    CHECK(file.open(QIODevice::ReadOnly));
    CHECK(QString::fromUtf8(file.readAll()) == text);
    file.close();
    CHECK(!LogSave::writeLogFile(temp.filePath(QStringLiteral("no/dir/uart.log")), text));
}

void testLogStyle() {
    const LogLineStyle plain = styleForLogLine(QStringLiteral("hello world"), false);
    CHECK(plain.color.isEmpty());
    CHECK(plain.background.isEmpty());
    CHECK(!plain.bold);

    const LogLineStyle boot = styleForLogLine(QStringLiteral("STAGE: boot"), false);
    CHECK(boot.color == QStringLiteral("#4fd18b"));
    CHECK(!boot.bold);
    const LogLineStyle ready = styleForLogLine(QStringLiteral("STAGE: ready"), false);
    CHECK(ready.color == QStringLiteral("#4fd18b"));
    CHECK(ready.bold);
    CHECK(styleForLogLine(QStringLiteral("TOUCH: x=120 y=160"), false).color ==
          QStringLiteral("#6ea8fe"));
    CHECK(styleForLogLine(QStringLiteral("SD: mounted 4 MiB"), false).color ==
          QStringLiteral("#c58cff"));
    CHECK(styleForLogLine(QStringLiteral("BATTERY: adc_mv=1850 battery_mv=3700"), false).color ==
          QStringLiteral("#ff9d5c"));

    const LogLineStyle error = styleForLogLine(QStringLiteral("E (123) wifi: failed"), false);
    CHECK(error.color == QStringLiteral("#ff8080"));
    CHECK(error.background.isEmpty());
    CHECK(error.bold);
    const LogLineStyle guru =
        styleForLogLine(QStringLiteral("Guru Meditation Error: Core 0 panic'ed"), false);
    CHECK(guru.color == QStringLiteral("#ff8080"));
    CHECK(guru.bold);

    const LogLineStyle guiError =
        styleForLogLine(QStringLiteral("[gui] error: start timed out after 15 s"), true);
    CHECK(guiError.color == QStringLiteral("#ff8080"));
    CHECK(guiError.bold);
    const LogLineStyle gui = styleForLogLine(QStringLiteral("[gui] reset"), true);
    CHECK(gui.color == QStringLiteral("#5c6172"));
    CHECK(!gui.bold);
    const LogLineStyle emu = styleForLogLine(QStringLiteral("[emu] machine ready"), true);
    CHECK(emu.color == QStringLiteral("#5c6172"));
    const LogLineStyle warning = styleForLogLine(QStringLiteral("W (88) sd: slow"), false);
    CHECK(warning.color == QStringLiteral("#e8b455"));
    CHECK(!warning.bold);

    // A stage line with extra spaces is still a stage line.
    CHECK(styleForLogLine(QStringLiteral("  STAGE: ready "), false).bold);
}

} // namespace

int main(int argc, char** argv) {
    QTemporaryDir settingsDir;
    if (!settingsDir.isValid()) {
        std::fprintf(stderr, "es3c28p-gui-tests: settings temp folder failed\n");
        return 1;
    }
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDir.path());
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("OZtistic"));
    QCoreApplication::setApplicationName(QStringLiteral("es3c28p-gui-tests"));
    testFramebufferParsing();
    testAdaptivePolling();
    testBatteryStateParsing();
    testAudioStateParsing();
    testWavHeaderParsing();
    testLiveAudioSampleRate();
    testLedStateParsing();
    testRadioStateParsing();
    testSdCardStateParsing();
    testSdCardCorruptRootGuard();
    testSetupRunFiles();
    testFirmwareLibrary();
    testBleSettings();
    testRunFolderCheck();
    testPingPriority();
    testProcessCommands();
    testMacros();
    testLogSave();
    testLogStyle();
    if (g_failures != 0) {
        std::fprintf(stderr, "es3c28p-gui-tests: %d of %d checks failed\n", g_failures, g_checks);
        return 1;
    }
    std::printf("es3c28p-gui-tests: all %d checks passed\n", g_checks);
    return 0;
}
