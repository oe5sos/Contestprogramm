// tests/test_verwaister_helfer.cpp
//
// Am 2026-12-05 hing nach einem hart beendeten Programm noch stundenlang
// dessen rigctld auf Port 4532; Longpaths CAT-Server kam nicht hoch. Beim
// naechsten Start muss genau dieser Helfer weg -- und nichts anderes.

#include <QtTest>

#include <QFile>
#include <QProcess>
#include <QTemporaryDir>

#include "app/AppController.h"
#include "app/ContestSettings.h"
#include "core/HamlibBinary.h"

#ifdef Q_OS_UNIX
#include <signal.h>
#endif

using namespace Contestprogramm;

class TestVerwaisterHelfer : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }
    // Auch nach einem Fehlschlag bleibt keine Attrappe stehen.
    void cleanup();
    void beimOeffnenDesLogsGehtDerVerwaisteHelfer();
    void alleAnderenBleiben();
    void auchDerHelferImWirt();

private:
    // Ein Prozess, der wie ein rigctld auf diesem Port aussieht.
    qint64 starteAttrappe(const QTemporaryDir& dir, int port);
    static bool lebt(qint64 pid);
    static qint64 toteNummer();
    static void schreibe(const QString& zettel, qint64 helfer, qint64 starter);
    QList<qint64> m_attrappen;
};

qint64 TestVerwaisterHelfer::starteAttrappe(const QTemporaryDir& dir, int port)
{
    const QString skript = dir.filePath(QStringLiteral("rigctld-attrappe"));
    QFile f(skript);
    if (!f.open(QIODevice::WriteOnly)) {
        return 0;
    }
    // Ausgabe weg (sonst wartet ctest auf sie) und von selbst nach 30 s aus.
    f.write("exec >/dev/null 2>&1\ni=0\nwhile [ $i -lt 150 ]; do sleep 0.2; i=$((i+1)); done\n");
    f.close();
    qint64 pid = 0;
    QProcess::startDetached(QStringLiteral("/bin/sh"),
                            {skript, QStringLiteral("-t"), QString::number(port)}, dir.path(), &pid);
    m_attrappen << pid;
    return pid;
}

void TestVerwaisterHelfer::cleanup()
{
#ifdef Q_OS_UNIX
    for (const qint64 pid : m_attrappen) {
        if (pid > 1 && lebt(pid)) {
            ::kill(static_cast<pid_t>(pid), SIGTERM);
        }
    }
#endif
    m_attrappen.clear();
}

bool TestVerwaisterHelfer::lebt(qint64 pid)
{
#ifdef Q_OS_UNIX
    return ::kill(static_cast<pid_t>(pid), 0) == 0;
#else
    Q_UNUSED(pid)
    return false;
#endif
}

qint64 TestVerwaisterHelfer::toteNummer()
{
    QProcess p;
    p.start(QStringLiteral("true"), QStringList());
    p.waitForStarted();
    const qint64 pid = p.processId();
    p.waitForFinished();
    return pid;
}

void TestVerwaisterHelfer::schreibe(const QString& zettel, qint64 helfer, qint64 starter)
{
    QFile f(zettel);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(QByteArray::number(helfer) + ' ' + QByteArray::number(starter) + '\n');
}

void TestVerwaisterHelfer::beimOeffnenDesLogsGehtDerVerwaisteHelfer()
{
#ifndef Q_OS_UNIX
    QSKIP("nur Unix");
#endif
    QTemporaryDir dir;
    const QString db = dir.filePath(QStringLiteral("log.sqlite"));
    {
        AppController erst;
        QVERIFY(erst.openDatabase(db));
        ContestSettings s = erst.settings();
        s.rigctldHost.clear();
        s.rigctldPort = 4599;
        erst.setSettings(s);
    }
    const qint64 helfer = starteAttrappe(dir, 4599);
    QVERIFY(helfer > 1);
    QTRY_VERIFY(lebt(helfer));
    schreibe(dir.filePath(QStringLiteral("rigctld.pid")), helfer, toteNummer());

    AppController danach;
    QVERIFY(danach.openDatabase(db));
    QTRY_VERIFY(!lebt(helfer));
    QVERIFY(!QFile::exists(dir.filePath(QStringLiteral("rigctld.pid"))));
}

void TestVerwaisterHelfer::alleAnderenBleiben()
{
#ifndef Q_OS_UNIX
    QSKIP("nur Unix");
#endif
    QTemporaryDir dir;
    const QString zettel = dir.filePath(QStringLiteral("rigctld.pid"));
    const qint64 helfer = starteAttrappe(dir, 4599);
    QTRY_VERIFY(lebt(helfer));

    // Der Starter lebt noch.
    schreibe(zettel, helfer, QCoreApplication::applicationPid());
    QVERIFY(!raeumeVerwaistenHelfer(zettel, QStringLiteral("rigctld"), 4599));
    // Anderer Port, anderer Name: die Nummer gehoert inzwischen wem anderen.
    schreibe(zettel, helfer, toteNummer());
    QVERIFY(!raeumeVerwaistenHelfer(zettel, QStringLiteral("rigctld"), 4598));
    QVERIFY(!raeumeVerwaistenHelfer(zettel, QStringLiteral("rotctld"), 4599));
    QVERIFY(lebt(helfer));

    QVERIFY(raeumeVerwaistenHelfer(zettel, QStringLiteral("rigctld"), 4599));
    QTRY_VERIFY(!lebt(helfer));
}

// Eingebettet laeuft der eigene rigctld auf einem anderen Port als dem der
// Einstellungen.
void TestVerwaisterHelfer::auchDerHelferImWirt()
{
#ifndef Q_OS_UNIX
    QSKIP("nur Unix");
#endif
    QTemporaryDir dir;
    const qint64 helfer = starteAttrappe(dir, 4598);
    QTRY_VERIFY(lebt(helfer));
    schreibe(dir.filePath(QStringLiteral("rigctld.pid")), helfer, toteNummer());

    AppController wirt;
    wirt.setGeraetImWirt(0, 4598);
    QVERIFY(wirt.openDatabase(dir.filePath(QStringLiteral("log.sqlite"))));
    QTRY_VERIFY(!lebt(helfer));
}

QTEST_GUILESS_MAIN(TestVerwaisterHelfer)
#include "test_verwaister_helfer.moc"
