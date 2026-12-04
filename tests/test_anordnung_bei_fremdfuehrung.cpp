// 2026-12-04, am Geraet gefunden: nach Arbeit mit den Panels in Longpaths
// Combined-Feld standen im eigenen Layout Zeilen wie
// "unifiedlog:1:0:0:221:346;ratemeter:1:0:0:221:346" -- die Masse des
// FELDES. Eigenstaendig gestartet fehlten dann Log und Rate oder lagen
// als schmaler Streifen links oben. Bei abgeloesten Fenstern standen
// Bildschirmkoordinaten im Profil.
//
// Die Regel, die hier festgehalten wird: ins eigene Layout kommt nur,
// was der Bediener DIESES Programms selbst gelegt hat.

#include <QtTest>

#include <QAction>
#include <QApplication>
#include <QTemporaryDir>
#include <QVBoxLayout>

#include "app/AppController.h"
#include "app/ContestSettings.h"
#include "data/ContestDatabase.h"
#include "ui/MainWindow.h"
#include "ui/PanelContainerWidget.h"

using namespace Contestprogramm;

namespace {

bool oeffne(AppController& controller, const QString& ordner)
{
    QString fehler;
    if (!controller.openDatabase(ordner + QStringLiteral("/log.sqlite"), &fehler)) {
        qWarning("%s", qPrintable(fehler));
        return false;
    }
    ContestSettings s = controller.settings();
    s.ownCallsign = QStringLiteral("OE5SOS");
    s.ownGrid = QStringLiteral("JN67VV");
    s.activeContestId = QStringLiteral("IARU_R1_VHF_UHF");
    s.rigctldHost.clear();
    s.rotor1Enabled = false;
    s.rotor2Enabled = false;
    s.esmEnabled = false;
    controller.setSettings(s);
    return true;
}

// Die Zeile eines Panels im gespeicherten Profil 1.
QString profilZeile(AppController& controller, const QString& id)
{
    const QString roh = controller.database().settingValue(QStringLiteral("LayoutProfile_1"));
    for (const QString& teil : roh.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
        if (teil.startsWith(id + QLatin1Char(':'))) {
            return teil;
        }
    }
    return QString();
}

QString panelLage(AppController& controller, const QString& id)
{
    return controller.database().settingValue(QStringLiteral("PanelLayout_%1").arg(id));
}

// Ein Speichern ausloesen, das mit dem beobachteten Panel nichts zu tun
// hat -- so geschieht es auch am Geraet: irgendein Handgriff, und das
// ganze Profil wird neu geschrieben.
void irgendeinHandgriff(MainWindow& fenster)
{
    PanelContainerWidget* karte = fenster.panelForTest(QStringLiteral("map"));
    karte->setLocked(true);
    karte->setLocked(false);
}

void zeige(MainWindow& fenster)
{
    fenster.resize(1440, 900);
    fenster.show();
    QVERIFY(QTest::qWaitForWindowExposed(&fenster, 10000));
    QTest::qWait(50);
}

} // namespace

class TestAnordnungBeiFremdfuehrung : public QObject
{
    Q_OBJECT

private slots:
    void feldUndFremdfensterLassenDasLayoutInRuhe();
    void dasEigeneAbloesenSpeichertNieSchirmkoordinaten();
};

void TestAnordnungBeiFremdfuehrung::feldUndFremdfensterLassenDasLayoutInRuhe()
{
    QTemporaryDir ordner;
    QVERIFY(ordner.isValid());
    AppController controller;
    QVERIFY(oeffne(controller, ordner.path()));

    QString logZeile, rateZeile, logLage, rateLage;
    QRect logVorher, rateVorher;
    {
        MainWindow fenster(controller);
        zeige(fenster);
        PanelContainerWidget* log = fenster.panelForTest(QStringLiteral("unifiedlog"));
        PanelContainerWidget* rate = fenster.panelForTest(QStringLiteral("ratemeter"));
        QVERIFY(log && rate);
        rate->setVisible(true);
        irgendeinHandgriff(fenster);
        // Einmal selbst gespeichert, damit es eine PanelLayout-Zeile gibt.
        log->setLocked(true);
        log->setLocked(false);
        rate->setLocked(true);
        rate->setLocked(false);

        logVorher = log->geometry();
        rateVorher = rate->geometry();
        logZeile = profilZeile(controller, QStringLiteral("unifiedlog"));
        rateZeile = profilZeile(controller, QStringLiteral("ratemeter"));
        logLage = panelLage(controller, QStringLiteral("unifiedlog"));
        rateLage = panelLage(controller, QStringLiteral("ratemeter"));
        QVERIFY(!logZeile.isEmpty() && !rateZeile.isEmpty());
        QVERIFY(!logLage.isEmpty() && !rateLage.isEmpty());

        // Wie Longpaths Combined-Feld: erst abloesen, dann ins eigene
        // Gehaeuse nehmen.
        QWidget feld(nullptr, Qt::Window);
        auto* lay = new QVBoxLayout(&feld);
        lay->setContentsMargins(0, 0, 0, 0);
        feld.resize(221, 346);
        fenster.setzePanelSchwebend(QStringLiteral("unifiedlog"), true);
        log->setzeFremdesGehaeuse(true);
        lay->addWidget(log);
        feld.show();
        QVERIFY(QTest::qWaitForWindowExposed(&feld, 10000));
        QTest::qWait(50);

        // Und wie ein Longpath-Fenster irgendwo auf dem Schirm.
        fenster.setzePanelSchwebend(QStringLiteral("ratemeter"), true);
        rate->setGeometry(60, 80, 300, 200);

        irgendeinHandgriff(fenster);
        log->setLocked(true);
        log->setLocked(false);
        QCOMPARE(profilZeile(controller, QStringLiteral("unifiedlog")), logZeile);
        QCOMPARE(profilZeile(controller, QStringLiteral("ratemeter")), rateZeile);
        QCOMPARE(panelLage(controller, QStringLiteral("unifiedlog")), logLage);
        QCOMPARE(panelLage(controller, QStringLiteral("ratemeter")), rateLage);

        // Zurueckgeben, wie es Longpath beim Schliessen tut.
        lay->removeWidget(log);
        log->setParent(nullptr);
        log->setzeFremdesGehaeuse(false);
        fenster.setzePanelSchwebend(QStringLiteral("unifiedlog"), false);
        fenster.setzePanelSchwebend(QStringLiteral("ratemeter"), false);

        QVERIFY(!log->isFloating() && !rate->isFloating());
        QCOMPARE(log->geometry(), logVorher);
        QCOMPARE(rate->geometry(), rateVorher);
        irgendeinHandgriff(fenster);
        QCOMPARE(profilZeile(controller, QStringLiteral("unifiedlog")), logZeile);
        QCOMPARE(profilZeile(controller, QStringLiteral("ratemeter")), rateZeile);
        QCOMPARE(panelLage(controller, QStringLiteral("unifiedlog")), logLage);
        QCOMPARE(panelLage(controller, QStringLiteral("ratemeter")), rateLage);
    }

    // Und der naechste eigenstaendige Start zeigt, was vorher da war.
    MainWindow neu(controller);
    zeige(neu);
    PanelContainerWidget* log = neu.panelForTest(QStringLiteral("unifiedlog"));
    PanelContainerWidget* rate = neu.panelForTest(QStringLiteral("ratemeter"));
    QVERIFY(!log->isFloating() && !log->isHidden());
    QVERIFY(!rate->isFloating() && !rate->isHidden());
    QCOMPARE(log->geometry(), logVorher);
    QCOMPARE(rate->geometry(), rateVorher);
}

void TestAnordnungBeiFremdfuehrung::dasEigeneAbloesenSpeichertNieSchirmkoordinaten()
{
    QTemporaryDir ordner;
    QVERIFY(ordner.isValid());
    AppController controller;
    QVERIFY(oeffne(controller, ordner.path()));
    MainWindow fenster(controller);
    zeige(fenster);

    PanelContainerWidget* log = fenster.panelForTest(QStringLiteral("unifiedlog"));
    QVERIFY(log);
    irgendeinHandgriff(fenster);
    const QRect vorher = log->geometry();
    const QString zeile = profilZeile(controller, QStringLiteral("unifiedlog"));
    QVERIFY(!zeile.isEmpty());

    // Der eigene Weg: Fenster > Als eigenes Fenster.
    auto* schalter = fenster.findChild<QAction*>(QStringLiteral("float_unifiedlog"));
    QVERIFY(schalter);
    schalter->setChecked(true);
    QVERIFY(log->isFloating());
    log->setGeometry(220, 140, 520, 300);
    irgendeinHandgriff(fenster);

    // Im Profil steht weiter der Platz in der Flaeche ...
    QCOMPARE(profilZeile(controller, QStringLiteral("unifiedlog")), zeile);
    // ... und dass es abgeloest ist, weiss die Panel-Lage (fuer den
    // naechsten Start).
    QVERIFY(panelLage(controller, QStringLiteral("unifiedlog")).contains(QStringLiteral("|float|")));

    schalter->setChecked(false);
    QVERIFY(!log->isFloating());
    QCOMPARE(log->geometry(), vorher);
}

QTEST_MAIN(TestAnordnungBeiFremdfuehrung)
#include "test_anordnung_bei_fremdfuehrung.moc"
