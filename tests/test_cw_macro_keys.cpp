#include <QtTest>

#include <QApplication>
#include <QPushButton>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>

#include "app/AppController.h"
#include "app/ContestSettings.h"
#include "ui/CwMacroPanel.h"
#include "ui/MainWindow.h"
#include "ui/UnifiedLogWidget.h"

#include <algorithm>
#include <memory>

using namespace Contestprogramm;

namespace {

// Eine rigctld-Gegenstelle auf einem freien Port (2026-12-11): antwortet
// auf f/m/t und quittiert alles andere mit RPRT 0. Die Betriebsart ist
// einstellbar -- in SSB gehen F1–F6 als Ansage hinaus, sonst als CW.
class FalscherRigctld : public QObject
{
public:
    QString mode = QStringLiteral("USB");
    QList<QByteArray> befehle;

    bool hoeren()
    {
        connect(&m_server, &QTcpServer::newConnection, this, [this]() {
            m_client = m_server.nextPendingConnection();
            connect(m_client, &QTcpSocket::readyRead, this, [this]() {
                m_puffer += m_client->readAll();
                int nl;
                while ((nl = m_puffer.indexOf('\n')) >= 0) {
                    const QByteArray zeile = m_puffer.left(nl).trimmed();
                    m_puffer.remove(0, nl + 1);
                    if (zeile.isEmpty()) { continue; }
                    befehle.append(zeile);
                    if (zeile == "f") {
                        m_client->write("145200000\n");
                    } else if (zeile == "m") {
                        m_client->write(mode.toLatin1() + "\n2400\n");
                    } else if (zeile == "t") {
                        m_client->write("0\n");
                    } else {
                        m_client->write("RPRT 0\n");
                    }
                }
            });
        });
        return m_server.listen(QHostAddress::LocalHost, 0);
    }
    quint16 port() const { return m_server.serverPort(); }
    bool hat(const QByteArray& befehl) const { return befehle.contains(befehl); }

private:
    QTcpServer  m_server;
    QTcpSocket* m_client = nullptr;
    QByteArray  m_puffer;
};

std::unique_ptr<AppController> makeReadyController(QTemporaryDir& dir, quint16 rigPort = 0)
{
    auto controller = std::make_unique<AppController>();
    if (!controller->openDatabase(dir.filePath(QStringLiteral("keys.sqlite")))) {
        return nullptr;
    }
    ContestSettings settings = controller->settings();
    settings.ownCallsign = QStringLiteral("OE5SOS");
    settings.ownGrid = QStringLiteral("JN67UT");
    // Nie die Vorgabe 127.0.0.1:4532: dort lauscht auf Martins Rechner
    // Longpaths rigctld, und seit 2026-12-11 schickt F1 in SSB eine
    // Ansage -- ein Pruefstand haette ueber sein Longpath gesendet.
    if (rigPort == 0) {
        settings.rigctldHost.clear();
    } else {
        settings.rigctldHost = QStringLiteral("127.0.0.1");
        settings.rigctldPort = rigPort;
    }
    controller->setSettings(settings);
    return controller;
}

} // namespace

// F1..F6 fire the macro row's templates and Esc requests a keying stop
// -- through the real MainWindow, as key presses.
class TestCwMacroKeys : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }
    void panelActivatesByIndexAndOffersStop();
    void functionKeysKeyTheMacroAndEscStops();
    void inSsbFunctionKeysSendTheVoiceMessages();
};

void TestCwMacroKeys::panelActivatesByIndexAndOffersStop()
{
    CwMacroPanel panel;
    panel.setMacroTemplates({QStringLiteral("{call}"), QStringLiteral("TU")});
    QSignalSpy activated(&panel, &CwMacroPanel::macroActivated);
    panel.activateMacro(1);
    QCOMPARE(activated.size(), 1);
    QCOMPARE(activated.first().at(0).toString(), QStringLiteral("TU"));
    panel.activateMacro(2); // no such template
    panel.activateMacro(-1);
    QCOMPARE(activated.size(), 1);

    QSignalSpy stop(&panel, &CwMacroPanel::stopRequested);
    QPushButton* stopButton = nullptr;
    for (QPushButton* button : panel.findChildren<QPushButton*>()) {
        if (button->text().contains(QStringLiteral("Esc"))) {
            stopButton = button;
        }
    }
    QVERIFY(stopButton);
    stopButton->click();
    QCOMPARE(stop.size(), 1);
}

void TestCwMacroKeys::functionKeysKeyTheMacroAndEscStops()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    auto controller = makeReadyController(dir);
    QVERIFY(controller);
    MainWindow window(*controller);
    window.show();
    // QShortcut matching needs an active window (QShortcutMap::
    // correctContext returns false without one); a headless test run
    // does not get one from show() alone.
    QT_WARNING_PUSH
    QT_WARNING_DISABLE_DEPRECATED
    QApplication::setActiveWindow(&window);
    QT_WARNING_POP
    auto* log = window.findChild<UnifiedLogWidget*>();
    QVERIFY(log);
    log->setCallsign(QStringLiteral("DL1ABC"));

    // F2 is the second default template, "{call} 5NN {exchange}".
    QTest::keyClick(&window, Qt::Key_F2);
    QVERIFY2(window.statusBar()->currentMessage().startsWith(QStringLiteral("CW: DL1ABC 5NN ")),
             qPrintable(window.statusBar()->currentMessage()));

    QTest::keyClick(&window, Qt::Key_Escape);
    QCOMPARE(window.statusBar()->currentMessage(), QStringLiteral("CW gestoppt"));

    // Alt+W wipes the entry row.
    QCOMPARE(log->callsign(), QStringLiteral("DL1ABC"));
    QTest::keyClick(&window, Qt::Key_W, Qt::AltModifier);
    QVERIFY(log->callsign().isEmpty());

    // PgUp/PgDn move the keyer speed by 2 WpM and remember it.
    QCOMPARE(controller->settings().cwSpeedWpm, 24);
    QTest::keyClick(&window, Qt::Key_PageUp);
    QCOMPARE(controller->settings().cwSpeedWpm, 26);
    QCOMPARE(window.statusBar()->currentMessage(), QStringLiteral("CW 26 WpM"));
    QTest::keyClick(&window, Qt::Key_PageDown);
    QTest::keyClick(&window, Qt::Key_PageDown);
    QCOMPARE(controller->settings().cwSpeedWpm, 22);
}

// F1–F6 in SSB (2026-12-11): `\\send_voice_mem <n>` an Longpath, Esc
// `\\stop_voice_mem`. In CW bleibt es beim Makro.
void TestCwMacroKeys::inSsbFunctionKeysSendTheVoiceMessages()
{
    FalscherRigctld rig;
    QVERIFY(rig.hoeren());
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    auto controller = makeReadyController(dir, rig.port());
    QVERIFY(controller);
    MainWindow window(*controller);
    window.show();
    QT_WARNING_PUSH
    QT_WARNING_DISABLE_DEPRECATED
    QApplication::setActiveWindow(&window);
    QT_WARNING_POP
    QTRY_COMPARE_WITH_TIMEOUT(controller->rigctldClient().mode(), QStringLiteral("USB"), 5000);
    QVERIFY(controller->rigctldClient().isConnected());

    QTest::keyClick(&window, Qt::Key_F1);
    QTRY_VERIFY_WITH_TIMEOUT(rig.hat("\\send_voice_mem 1"), 3000);
    QCOMPARE(window.statusBar()->currentMessage(), QStringLiteral("Ansage F1"));
    QTest::keyClick(&window, Qt::Key_F6);
    QTRY_VERIFY_WITH_TIMEOUT(rig.hat("\\send_voice_mem 6"), 3000);
    QTest::keyClick(&window, Qt::Key_Escape);
    QTRY_VERIFY_WITH_TIMEOUT(rig.hat("\\stop_voice_mem"), 3000);
    QCOMPARE(window.statusBar()->currentMessage(), QStringLiteral("Ansage gestoppt"));
    // Kein CW in SSB.
    for (const QByteArray& befehl : rig.befehle) {
        QVERIFY2(!befehl.startsWith("b ") && befehl != "\\stop_morse", befehl.constData());
    }

    // In CW gilt wieder das Makro.
    rig.mode = QStringLiteral("CW");
    QTRY_COMPARE_WITH_TIMEOUT(controller->rigctldClient().mode(), QStringLiteral("CW"), 5000);
    rig.befehle.clear();
    // F4 ist „TU" (F1 waere „{call}", ohne Rufzeichen leer -- nichts zu senden).
    QTest::keyClick(&window, Qt::Key_F4);
    QTRY_VERIFY_WITH_TIMEOUT(rig.hat("b TU"), 3000);
    QVERIFY(!rig.hat("\\send_voice_mem 4"));
}

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    TestCwMacroKeys tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "test_cw_macro_keys.moc"
