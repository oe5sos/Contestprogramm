// Ein Pruefstand darf nie das echte Funkgeraet erreichen.
//
// ContestSettings steht ab Werk auf 127.0.0.1:4532 (rigctld) und
// :4533/:4534 (rotctld), und AppController::openDatabase() waehlt sofort
// an. Am Rechner des Betreibers lauscht dort das echte Geraet -- ein
// Pruefstand, der ein Band waehlt, haette es verstellt. Im Pruefmodus
// bleiben diese drei Ports deshalb unberuehrt; eigene Fake-Server auf
// freien Ports werden angewaehlt wie immer.
//
// Geprueft wird das ZIEL des Klienten, nicht die Verbindung: so faellt
// der Lauf auch dann, wenn gerade niemand auf dem Port lauscht.
#include <QtTest>

#include <QTcpServer>
#include <QTemporaryDir>

#include "app/AppController.h"

using namespace Contestprogramm;

class TestPruefsperre : public QObject {
    Q_OBJECT
private slots:
    void vorgabenWaehlenNiemandenAn();
    void standardPortBleibtGesperrtAuchAusdruecklich();
    void eigenerServerAufFreiemPortWirdAngewaehlt();
    void zurueckAufDenStandardPortLegtAuf();
};

void TestPruefsperre::vorgabenWaehlenNiemandenAn()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    AppController controller;
    QVERIFY(controller.openDatabase(dir.filePath(QStringLiteral("cp.sqlite"))));

    QCOMPARE(controller.rigctldClient().host(), QString());
    QCOMPARE(controller.rotor1Client().host(), QString());
    QCOMPARE(controller.rotor2Client().host(), QString());
    QCOMPARE(controller.rigctldClient().state(), RigctldClient::State::Disconnected);
    QCOMPARE(controller.rotor1Client().state(), RotctldClient::State::Disconnected);
}

void TestPruefsperre::standardPortBleibtGesperrtAuchAusdruecklich()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    AppController controller;
    QVERIFY(controller.openDatabase(dir.filePath(QStringLiteral("cp.sqlite"))));
    ContestSettings settings = controller.settings();
    settings.rigctldHost = QStringLiteral("localhost");
    settings.rigctldPort = 4532;
    settings.rotor1Enabled = true;
    settings.rotor1Host = QStringLiteral("localhost");
    settings.rotor1Port = 4533;
    settings.rotor2Enabled = true;
    settings.rotor2Host = QStringLiteral("127.0.0.1");
    settings.rotor2Port = 4534;
    controller.setSettings(settings);

    QCOMPARE(controller.rigctldClient().host(), QString());
    QCOMPARE(controller.rotor1Client().host(), QString());
    QCOMPARE(controller.rotor2Client().host(), QString());
}

void TestPruefsperre::eigenerServerAufFreiemPortWirdAngewaehlt()
{
    QTcpServer rig;
    QTcpServer rotor;
    QVERIFY(rig.listen(QHostAddress::LocalHost, 0));
    QVERIFY(rotor.listen(QHostAddress::LocalHost, 0));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    AppController controller;
    QVERIFY(controller.openDatabase(dir.filePath(QStringLiteral("cp.sqlite"))));
    ContestSettings settings = controller.settings();
    settings.rigctldHost = QStringLiteral("127.0.0.1");
    settings.rigctldPort = rig.serverPort();
    settings.rotor1Enabled = true;
    settings.rotor1Host = QStringLiteral("127.0.0.1");
    settings.rotor1Port = rotor.serverPort();
    controller.setSettings(settings);

    QTRY_VERIFY_WITH_TIMEOUT(rig.hasPendingConnections(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(rotor.hasPendingConnections(), 5000);
}

void TestPruefsperre::zurueckAufDenStandardPortLegtAuf()
{
    QTcpServer rig;
    QVERIFY(rig.listen(QHostAddress::LocalHost, 0));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    AppController controller;
    QVERIFY(controller.openDatabase(dir.filePath(QStringLiteral("cp.sqlite"))));
    ContestSettings settings = controller.settings();
    settings.rigctldHost = QStringLiteral("127.0.0.1");
    settings.rigctldPort = rig.serverPort();
    controller.setSettings(settings);
    QTRY_VERIFY_WITH_TIMEOUT(controller.rigctldClient().isConnected(), 5000);

    settings.rigctldPort = 4532;
    controller.setSettings(settings);
    QCOMPARE(controller.rigctldClient().host(), QString());
    QCOMPARE(controller.rigctldClient().state(), RigctldClient::State::Disconnected);
}

QTEST_MAIN(TestPruefsperre)
#include "test_pruefsperre.moc"
