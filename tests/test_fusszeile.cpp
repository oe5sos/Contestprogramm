// tests/test_fusszeile.cpp  (Contestprogramm)
//
// 2026-12-05: bei 1100 Breite waren "CAT: getrennt" und "Mitschnitt: ..."
// in der Fusszeile beidseits angeschnitten. Nichts darf abschneiden, bei
// schmal wie bei breit:
//
//   * Jedes Feld ist so breit wie das, was es zeigt, und liegt ganz in
//     der Leiste; keines ueberlappt das naechste.
//   * Das gilt auch im laengsten Wortlaut (alles verbunden, Transverter,
//     neue Fassung, Mitschnitt laeuft).
//   * Fassung, Mitschnitt-Schalter, Zeit und Betriebsart sind immer da.
//   * Es gibt nur so viel nach wie noetig: in der Breite steht alles voll,
//     und die Kapseln behalten ihr Wort, solange Wetter und Locator noch
//     nachgeben koennen.
//   * Die festen Ansichten zeigen die Zeile wie der Entwurf (2026-12-05):
//     Punkt und Text, links CAT, Rotor, ON4KST und Sicherung, rechts
//     Fassung, Mitschnitt, Zeit und Betriebsart; kein Cluster, Locator
//     oder Wetter. Die freie Anordnung bekommt ihre Kapseln zurueck.
//   * Sie kommt zur Ruhe. Am 2026-12-05 forderte jede Verteilung die
//     naechste an: ein Kern lief voll, die Oberflaeche stand still
//     und die Knoepfe 1-3 nahmen keinen Klick mehr an.

#include <QtTest>

#include <QLabel>
#include <QPushButton>
#include <QStatusBar>
#include <QTemporaryDir>

#include "app/AppController.h"
#include "app/ContestSettings.h"
#include "data/LogBackup.h"
#include "data/QsoRecord.h"
#include "ui/AnsichtWidget.h"
#include "ui/Fusszeile.h"
#include "ui/MainWindow.h"
#include "ui/StyleKit.h"

using namespace Contestprogramm;
using Art = AnsichtWidget::Art;

namespace {

const QList<int> kBreiten = {1100, 1166, 1250, 1280, 1366, 1440, 1700, 1920, 2600};

// Von links nach rechts, wie sie stehen.
QStringList felder(bool entwurf = false)
{
    if (entwurf) {
        return {QStringLiteral("catStatus"), QStringLiteral("rotorStatus"),
                QStringLiteral("on4kstStatus"), QStringLiteral("backupStatus"),
                QStringLiteral("versionStatus"), QStringLiteral("audioRecordButton"),
                QStringLiteral("audioRecordTimeLabel"), QStringLiteral("modeButton")};
    }
    return {QStringLiteral("versionStatus"), QStringLiteral("catStatus"),
            QStringLiteral("on4kstStatus"), QStringLiteral("clusterStatus"),
            QStringLiteral("backupStatus"), QStringLiteral("gridStatus"),
            QStringLiteral("wetterStatus"), QStringLiteral("audioRecordButton"),
            QStringLiteral("audioRecordTimeLabel"), QStringLiteral("modeButton")};
}

QWidget* feld(MainWindow& fenster, const QString& name)
{
    if (name == QStringLiteral("modeButton")) {
        for (QPushButton* knopf : fenster.statusBar()->findChildren<QPushButton*>()) {
            if (knopf->text().startsWith(QStringLiteral("Modus:"))) {
                return knopf;
            }
        }
        return nullptr;
    }
    return fenster.statusBar()->findChild<QWidget*>(name);
}

void setzeText(MainWindow& fenster, const char* name, const QString& text)
{
    QWidget* w = feld(fenster, QLatin1String(name));
    if (auto* label = qobject_cast<QLabel*>(w)) {
        label->setText(text);
    } else if (auto* knopf = qobject_cast<QPushButton*>(w)) {
        knopf->setText(text);
    }
}

// Der laengste Wortlaut, den die Fusszeile im Betrieb zeigt.
void alsLangeFassung(MainWindow& fenster)
{
    setzeText(fenster, "versionStatus", QStringLiteral("v0.1.7 · 0.1.12 verfügbar"));
    setzeText(fenster, "catStatus", QStringLiteral("CAT: verbunden · 144 SSB · TRV"));
    setzeText(fenster, "on4kstStatus", QStringLiteral("ON4KST: anmelden..."));
    setzeText(fenster, "clusterStatus", QStringLiteral("Cluster: verbunden"));
    setzeText(fenster, "backupStatus", QStringLiteral("Sicherung: Fehler"));
    setzeText(fenster, "gridStatus", QStringLiteral("Grid JN67VV | Radius 1000 km"));
    setzeText(fenster, "wetterStatus", QStringLiteral("Wetter: -12.2°C · 100% · 1039 hPa"));
}

// Dasselbe fuer die Zeile der festen Ansichten.
void alsLangeEntwurfsFassung(MainWindow& fenster)
{
    setzeText(fenster, "versionStatus", QStringLiteral("v0.1.7 · 0.1.12 verfügbar"));
    setzeText(fenster, "catStatus", QStringLiteral("CAT verbindet... · TRV"));
    setzeText(fenster, "rotorStatus", QStringLiteral("Rotor getrennt"));
    setzeText(fenster, "on4kstStatus", QStringLiteral("ON4KST anmelden..."));
    setzeText(fenster, "backupStatus", QStringLiteral("Gesichert 07:02 · 2. Ordner fehlt"));
}

void alsUeblicheFassung(MainWindow& fenster)
{
    setzeText(fenster, "gridStatus", QStringLiteral("Grid JN67VV | Radius 500 km"));
    setzeText(fenster, "wetterStatus", QStringLiteral("Wetter: -2.2°C · 99% · 1039 hPa"));
}

// Der Mitschnitt-Knopf zieht seinen Wortlaut im Sekundentakt selbst nach;
// hier wird er unmittelbar vor der Messung gesetzt.
const QStringList kKnopfTexte = {QStringLiteral("○ Mitschnitt: erst Ordner waehlen"),
                                 QStringLiteral("▶ Mitschnitt starten"),
                                 QStringLiteral("■ Mitschnitt stoppen")};

void warte()
{
    for (int i = 0; i < 4; ++i) {
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        QCoreApplication::processEvents();
    }
}

QString gezeigt(MainWindow& fenster, const char* name)
{
    QWidget* w = feld(fenster, QLatin1String(name));
    w->grab();
    return w->property("gezeigt").toString();
}

// Prueft den Stand, wie er gerade auf dem Schirm steht.
void nichtsAngeschnitten(MainWindow& fenster, const QString& wo, bool entwurf)
{
    QStatusBar* leiste = fenster.statusBar();
    const QStringList namen = felder(entwurf);
    QList<QWidget*> alle;
    for (const QString& name : namen) {
        QWidget* w = feld(fenster, name);
        QVERIFY2(w, qPrintable(wo + name));
        QVERIFY2(w->isVisible(), qPrintable(wo + name + QStringLiteral(" ist weg")));
        const QRect ort(w->mapTo(leiste, QPoint(0, 0)), w->size());
        QVERIFY2(ort.left() >= 0 && ort.right() < leiste->width(),
                 qPrintable(wo + QStringLiteral("%1 ragt hinaus: %2..%3 in %4")
                                     .arg(name).arg(ort.left()).arg(ort.right()).arg(leiste->width())));
        QVERIFY2(w->width() >= w->sizeHint().width(),
                 qPrintable(wo + QStringLiteral("%1 ist angeschnitten: %2 statt %3")
                                     .arg(name).arg(w->width()).arg(w->sizeHint().width())));
        if (dynamic_cast<Nachgebend*>(w) != nullptr) {
            w->grab();
            const QString text = w->property("gezeigt").toString();
            QVERIFY2(!text.isEmpty(), qPrintable(wo + name));
            QVERIFY2(w->fontMetrics().horizontalAdvance(text) <= w->width(),
                     qPrintable(wo + name + QStringLiteral(": ") + text));
        }
        alle << w;
    }
    for (int i = 0; i + 1 < alle.size(); ++i) {
        QVERIFY2(alle.at(i)->geometry().right() < alle.at(i + 1)->geometry().left(),
                 qPrintable(wo + QStringLiteral("%1 ueberlappt %2")
                                     .arg(namen.at(i), namen.at(i + 1))));
    }
}

} // namespace

class TestFusszeile : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void nichtsWirdAngeschnitten_data();
    void nichtsWirdAngeschnitten();
    void nurSoVielWieNoetig();
    void ansichtZeigtDieZeileWieDerEntwurf();
    void sicherungNenntDenZweitenOrtNurWennErMitschreibt();
    void kommtZurRuhe_data();
    void kommtZurRuhe();

private:
    std::unique_ptr<AppController> baue(const QTemporaryDir& ordner)
    {
        auto c = std::make_unique<AppController>();
        // Mit einem gueltigen ownGrid holt der WeatherClient sofort das
        // ECHTE Wetter und ueberschreibt den Text, den die Pruefung der
        // Fusszeile selbst gesetzt hat: auf der CI (mit Netz) stand dann
        // "-2.8°C" statt der gesetzten "-2.2°C". Hier zaehlt nur, wie
        // breit die Zeile ist -- das Wetter darf also nichts melden.
        c->weatherClient().blockSignals(true);
        if (!c->openDatabase(ordner.filePath(QStringLiteral("log.sqlite")))) {
            return nullptr;
        }
        ContestSettings s = c->settings();
        s.ownCallsign = QStringLiteral("OE5SOS");
        s.ownGrid = QStringLiteral("JN67VV");
        s.activeContestId = QStringLiteral("IARU_R1_VHF_UHF");
        s.rigctldHost.clear();
        s.rotor1Enabled = false;
        s.rotor2Enabled = false;
        s.updateCheckOnStartup = false;
        c->setSettings(s);
        return c;
    }
};

void TestFusszeile::initTestCase()
{
    Style::setActiveTheme(ContestSettings().colorTheme);
    Style::applyToApplication();
}

void TestFusszeile::nichtsWirdAngeschnitten_data()
{
    QTest::addColumn<int>("art");
    QTest::newRow("Frei") << int(Art::Frei);
    QTest::newRow("Log zuerst") << int(Art::LogZuerst);
    QTest::newRow("Drei Zonen") << int(Art::DreiZonen);
}

void TestFusszeile::nichtsWirdAngeschnitten()
{
    QFETCH(int, art);
    QTemporaryDir ordner;
    QVERIFY(ordner.isValid());
    auto controller = baue(ordner);
    QVERIFY(controller);
    MainWindow fenster(*controller);
    fenster.resize(1440, 815);
    fenster.show();
    QVERIFY(QTest::qWaitForWindowExposed(&fenster, 10000));
    const bool entwurf = static_cast<Art>(art) != Art::Frei;
    if (entwurf) {
        // Mit Rotor, damit seine Angabe mitgemessen wird. Im Pruefmodus
        // waehlt niemand den Standardport an.
        ContestSettings s = controller->settings();
        s.rotor1Enabled = true;
        controller->setSettings(s);
    }
    fenster.setzeAnsicht(static_cast<Art>(art), false);

    // Erst von breit nach schmal, dann wieder zurueck: was nachgegeben
    // hat, muss auch wiederkommen, ohne dabei anzustossen.
    QList<int> runde = kBreiten;
    for (auto it = kBreiten.crbegin(); it != kBreiten.crend(); ++it) {
        runde.prepend(*it);
    }
    for (const bool lang : {false, true}) {
        if (lang && entwurf) {
            alsLangeEntwurfsFassung(fenster);
        } else if (lang) {
            alsLangeFassung(fenster);
        } else if (!entwurf) {
            alsUeblicheFassung(fenster);
        }
        for (const int breite : std::as_const(runde)) {
            fenster.resize(breite, 815);
            warte();
#ifdef Q_OS_MACOS
            // Mit den Schriften hier passt auch der laengste Wortlaut in 1100.
            QCOMPARE(fenster.width(), breite);
#else
            QVERIFY(fenster.width() >= breite);
#endif
            for (const QString& knopf : kKnopfTexte) {
                setzeText(fenster, "audioRecordButton", knopf);
                warte();
                nichtsAngeschnitten(fenster, QStringLiteral("%1 %2 %3: ")
                                                 .arg(breite)
                                                 .arg(lang ? QStringLiteral("lang") : QStringLiteral("ueblich"))
                                                 .arg(knopf),
                                    entwurf);
                if (QTest::currentTestFailed()) {
                    return;
                }
            }
        }
    }
}

void TestFusszeile::nurSoVielWieNoetig()
{
    QTemporaryDir ordner;
    QVERIFY(ordner.isValid());
    auto controller = baue(ordner);
    QVERIFY(controller);
    MainWindow fenster(*controller);
    fenster.resize(2600, 815);
    fenster.show();
    QVERIFY(QTest::qWaitForWindowExposed(&fenster, 10000));
    alsUeblicheFassung(fenster);
    setzeText(fenster, "audioRecordButton", kKnopfTexte.at(1));
    warte();
    for (const char* name : {"gridStatus", "wetterStatus", "catStatus", "on4kstStatus",
                             "clusterStatus", "audioRecordButton"}) {
        const QWidget* w = feld(fenster, QLatin1String(name));
        const QString voll = qobject_cast<const QLabel*>(w) ? qobject_cast<const QLabel*>(w)->text()
                                                           : qobject_cast<const QPushButton*>(w)->text();
        QCOMPARE(gezeigt(fenster, name), voll);
    }

    // Fehlt nur wenig, reicht es, wenn Wetter und Locator nachgeben.
    // Gemessen an der Leiste selbst, nicht an einer festen Breite: die
    // Schriften sind nicht auf jedem System gleich breit.
    fenster.resize(fenster.statusBar()->sizeHint().width() - 60, 815);
    warte();
    setzeText(fenster, "audioRecordButton", kKnopfTexte.at(1));
    warte();
    QCOMPARE(gezeigt(fenster, "on4kstStatus"), QStringLiteral("ON4KST: getrennt"));
    QCOMPARE(gezeigt(fenster, "clusterStatus"), QStringLiteral("Cluster: getrennt"));
    QVERIFY(gezeigt(fenster, "catStatus").startsWith(QStringLiteral("CAT: getrennt")));
    QCOMPARE(gezeigt(fenster, "audioRecordButton"), kKnopfTexte.at(1));

    // Wird es noch enger, faellt das Wort an den Kapseln weg, an allen
    // zugleich -- die Farbe sagt es weiter, und der volle Wortlaut steht
    // im Tooltip. Wie eng das sein muss, haengt von der Schrift ab: auf
    // dem Mac faellt es bei 1100 an, auf dem Windows-Laeufer der CI
    // (schmalere Schrift, 06.12.) passt dort noch alles. Also wird das
    // Fenster Schritt fuer Schritt schmaler gemacht, bis das Wort faellt
    // oder das Fenster nicht weiter schrumpft -- gemessen an dem, was
    // die Zeile zeigt, nicht an einer geratenen Breite.
    bool wortFaellt = false;
    for (int breite = 1100;; breite -= 60) {
        fenster.resize(breite, 815);
        warte();
        setzeText(fenster, "audioRecordButton", kKnopfTexte.at(0));
        warte();
        if (gezeigt(fenster, "on4kstStatus") == QStringLiteral("ON4KST")) {
            wortFaellt = true;
            break;
        }
        if (fenster.width() > breite) {
            break; // kleiner wird das Fenster nicht
        }
    }
    if (wortFaellt) {
        QCOMPARE(gezeigt(fenster, "wetterStatus"), QStringLiteral("-2.2°C"));
        QCOMPARE(gezeigt(fenster, "gridStatus"), QStringLiteral("JN67VV"));
        QCOMPARE(gezeigt(fenster, "on4kstStatus"), QStringLiteral("ON4KST"));
        QCOMPARE(gezeigt(fenster, "clusterStatus"), QStringLiteral("Cluster"));
        QVERIFY(gezeigt(fenster, "catStatus").startsWith(QStringLiteral("CAT · ")));
        auto* on4kst = qobject_cast<QLabel*>(feld(fenster, QStringLiteral("on4kstStatus")));
        QCOMPARE(on4kst->text(), QStringLiteral("ON4KST: getrennt"));
        QCOMPARE(on4kst->toolTip(), on4kst->text());
    } else {
        qInfo() << "die Zeile passt auch im schmalsten Fenster (" << fenster.width()
                << "px) -- das Wort muss hier nie fallen";
    }

    // "Fehler" und "anmelden..." sagt keine Farbe -- sie bleiben.
    setzeText(fenster, "on4kstStatus", QStringLiteral("ON4KST: anmelden..."));
    setzeText(fenster, "catStatus", QStringLiteral("CAT: Fehler · 144 SSB"));
    warte();
    QCOMPARE(gezeigt(fenster, "on4kstStatus"), QStringLiteral("ON4KST: anmelden..."));
    QCOMPARE(gezeigt(fenster, "catStatus"), QStringLiteral("CAT: Fehler · 144 SSB"));
}

void TestFusszeile::ansichtZeigtDieZeileWieDerEntwurf()
{
    QTemporaryDir ordner;
    QVERIFY(ordner.isValid());
    auto controller = baue(ordner);
    QVERIFY(controller);
    ContestSettings s = controller->settings();
    s.rotor1Enabled = true;
    s.operatingMode = ContestSettings::OperatingMode::SearchAndPounce;
    controller->setSettings(s);
    MainWindow fenster(*controller);
    fenster.resize(1440, 815);
    fenster.show();
    QVERIFY(QTest::qWaitForWindowExposed(&fenster, 10000));

    const auto zeile = [&fenster](const char* name) {
        return static_cast<NachgebendeZeile*>(feld(fenster, QLatin1String(name)));
    };
    const auto links = [&fenster](const char* name) {
        return feld(fenster, QLatin1String(name))->mapTo(fenster.statusBar(), QPoint(0, 0)).x();
    };

    // Beide Zeilen sind gleich hoch -- sonst rechnet die freie Anordnung
    // beim Zurueckkommen mit der falschen Flaeche.
    warte();
    const int hoehe = fenster.statusBar()->height();

    // Hin, zurueck und noch einmal hin: nichts darf haengen bleiben.
    for (int runde = 0; runde < 2; ++runde) {
        fenster.setzeAnsicht(Art::LogZuerst, false);
        warte();
        QCOMPARE(fenster.statusBar()->height(), hoehe);
        QCOMPARE(zeile("catStatus")->text(), QStringLiteral("CAT getrennt"));
        QCOMPARE(zeile("rotorStatus")->text(), QStringLiteral("Rotor getrennt"));
        QCOMPARE(zeile("on4kstStatus")->text(), QStringLiteral("ON4KST getrennt"));
        QCOMPARE(zeile("backupStatus")->text(), QStringLiteral("Gesichert %1").arg(Style::unknownDash()));
        for (const char* name : {"catStatus", "rotorStatus", "on4kstStatus", "backupStatus"}) {
            QVERIFY2(zeile(name)->punkt().isValid(), name);
        }
        for (const char* name : {"clusterStatus", "gridStatus", "wetterStatus"}) {
            QVERIFY2(!feld(fenster, QLatin1String(name))->isVisible(), name);
        }
        // Links die Zustaende, rechts Fassung bis Betriebsart.
        QVERIFY(links("catStatus") < 20);
        QVERIFY(links("backupStatus") < links("versionStatus"));
        QVERIFY2(links("versionStatus") > fenster.statusBar()->width() / 2,
                 qPrintable(QString::number(links("versionStatus"))));
        // "S&P", nicht "SP": ein einzelnes & waere ein Tastenkuerzel.
        QCOMPARE(qobject_cast<QPushButton*>(feld(fenster, QStringLiteral("modeButton")))->text(),
                 QStringLiteral("Modus: S&&P"));

        fenster.setzeAnsicht(Art::Frei, false);
        warte();
        QVERIFY(zeile("catStatus")->text().startsWith(QStringLiteral("CAT: getrennt")));
        QCOMPARE(zeile("on4kstStatus")->text(), QStringLiteral("ON4KST: getrennt"));
        QCOMPARE(zeile("backupStatus")->text(), QStringLiteral("Gesichert: %1").arg(Style::unknownDash()));
        QVERIFY(!zeile("rotorStatus")->isVisible());
        for (const char* name : {"clusterStatus", "gridStatus", "wetterStatus"}) {
            QVERIFY2(feld(fenster, QLatin1String(name))->isVisible(), name);
        }
        QVERIFY(!zeile("catStatus")->punkt().isValid());
        QVERIFY(links("versionStatus") < links("catStatus"));
    }
}

void TestFusszeile::sicherungNenntDenZweitenOrtNurWennErMitschreibt()
{
    QTemporaryDir ordner;
    QTemporaryDir zweiter;
    QVERIFY(ordner.isValid() && zweiter.isValid());
    auto controller = baue(ordner);
    QVERIFY(controller);
    MainWindow fenster(*controller);
    fenster.setzeAnsicht(Art::LogZuerst, false);
    auto* anzeige = static_cast<NachgebendeZeile*>(feld(fenster, QStringLiteral("backupStatus")));

    LogBackup* sicherung = controller->logBackup();
    QVERIFY(sicherung);
    QsoRecord r;
    r.callsign = QStringLiteral("DL1ABC");
    r.band = QStringLiteral("144");
    r.mode = QStringLiteral("SSB");
    r.timestampUtc = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    r.contestId = controller->settings().activeContestId;
    QVERIFY(controller->database().insertQso(r));

    QString fehler;
    QVERIFY2(sicherung->prepareMirrorDirectory(zweiter.path(), &fehler), qPrintable(fehler));
    sicherung->setMirrorDirectory(zweiter.path());
    QVERIFY2(!sicherung->backupNow(true, &fehler).isEmpty(), qPrintable(fehler));
    QVERIFY2(anzeige->text().endsWith(QStringLiteral(" · 2. Ordner")), qPrintable(anzeige->text()));
    const QColor gut = anzeige->punkt();

    // Wie ein abgezogener Stick: derselbe Pfad, aber leer.
    QDir leeren(zweiter.path());
    for (const QString& name : leeren.entryList(QDir::Files | QDir::Hidden)) {
        QVERIFY(leeren.remove(name));
    }
    QVERIFY2(!sicherung->backupNow(true, &fehler).isEmpty(), qPrintable(fehler));
    QVERIFY2(anzeige->text().endsWith(QStringLiteral(" · 2. Ordner fehlt")), qPrintable(anzeige->text()));
    QVERIFY(anzeige->punkt() != gut);
    // Auch bei Enge bleibt die Warnung stehen.
    QCOMPARE(FusszeilenText::zustand(anzeige->text()).constLast(), QStringLiteral("2. Ordner fehlt"));
}

void TestFusszeile::kommtZurRuhe_data()
{
    nichtsWirdAngeschnitten_data();
}

void TestFusszeile::kommtZurRuhe()
{
    QFETCH(int, art);
    QTemporaryDir ordner;
    QVERIFY(ordner.isValid());
    auto controller = baue(ordner);
    QVERIFY(controller);
    MainWindow fenster(*controller);
    fenster.resize(1440, 815);
    fenster.show();
    QVERIFY(QTest::qWaitForWindowExposed(&fenster, 10000));
    fenster.setzeAnsicht(static_cast<Art>(art), false);

    struct Zaehler : QObject {
        int anfragen = 0;
        bool eventFilter(QObject*, QEvent* e) override
        {
            anfragen += e->type() == QEvent::LayoutRequest ? 1 : 0;
            return false;
        }
    } zaehler;

    // Breit, eng (die Anzeigen geben nach) und wieder breit; zuletzt
    // eng und breit mit stehendem Fehler und einem Hinweis darunter.
    for (const int breite : {1440, 1100, 1920, -1100, -1920}) {
        if (breite < 0) {
            QVERIFY(QMetaObject::invokeMethod(
                &fenster, "meldeFehler",
                Q_ARG(QString, QStringLiteral("Sicherung auf den Stick ist fehlgeschlagen")),
                Q_ARG(int, 60000)));
            fenster.statusBar()->showMessage(QStringLiteral("Band 144"), 60000);
        }
        fenster.resize(qAbs(breite), 815);
        QTest::qWait(300);
        zaehler.anfragen = 0;
        fenster.statusBar()->installEventFilter(&zaehler);
        QTest::qWait(500);
        fenster.statusBar()->removeEventFilter(&zaehler);
        // Ein paar duerfen von Uhr und Anzeigen kommen, eine Schleife
        // bringt Dutzende.
        QVERIFY2(zaehler.anfragen <= 5,
                 qPrintable(QStringLiteral("%1 breit: %2 Anfragen in 0,5 s ohne jede Aenderung")
                                .arg(breite)
                                .arg(zaehler.anfragen)));
    }
}

QTEST_MAIN(TestFusszeile)
#include "test_fusszeile.moc"
