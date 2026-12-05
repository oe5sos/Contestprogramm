// 2026-12-04, die drei festen Ansichten ("Log zuerst", "Karte als
// Buehne", "Drei Zonen"). Was hier festgehalten wird:
//
//   * Eine Ansicht leiht sich die Inhalte und gibt sie wieder her. Die
//     freie Anordnung -- Lage, Profil, gespeicherte Zeilen -- ist danach
//     auf den Buchstaben dieselbe.
//   * In jeder Ansicht laesst sich mit der Tastatur loggen.
//   * Die Wahl wird gemerkt, aber nur wiederhergestellt, wenn das
//     Programm es verlangt (nie in einem Wirt).
//   * Fuehrt Longpath ein Panel, gibt es keine Ansicht.
//   * Die Kaesten liegen in jeder Breite nebeneinander, nie uebereinander
//     und nie ueber den Rand.

#include <QtTest>

#include <QApplication>
#include <QLineEdit>
#include <QMap>
#include <QMetaObject>
#include <QLabel>
#include <QStatusBar>
#include <QHeaderView>
#include <QScrollBar>
#include <QTableView>
#include <QTemporaryDir>

#include "app/AppController.h"
#include "app/ContestSettings.h"
#include "core/SpotCandidate.h"
#include "data/ContestDatabase.h"
#include "ui/AnsichtWidget.h"
#include "models/ChatFeedModel.h"
#include "ui/ChatPanelWidget.h"
#include "ui/MainWindow.h"
#include "ui/MapWidget.h"
#include "ui/PanelContainerWidget.h"
#include "ui/ProfileRail.h"
#include "ui/SideAreaWidget.h"
#include "ui/UnifiedLogWidget.h"

using namespace Contestprogramm;
using Art = AnsichtWidget::Art;

namespace {

const QList<Art> kAnsichten = {Art::LogZuerst, Art::KarteAlsBuehne, Art::DreiZonen};

bool oeffne(AppController& controller, const QString& ordner)
{
    QString fehler;
    if (!controller.openDatabase(ordner + QStringLiteral("/log.sqlite"), &fehler)) {
        qWarning("%s", qPrintable(fehler));
        return false;
    }
    ContestSettings s = controller.settings();
    s.ownCallsign = QStringLiteral("OE5SOS");
    s.ownGrid = QStringLiteral("JN67UT");
    s.activeContestId = QStringLiteral("IARU_R1_VHF_UHF");
    s.rigctldHost.clear();
    s.rotor1Enabled = false;
    s.rotor2Enabled = false;
    s.esmEnabled = false;
    controller.setSettings(s);
    return true;
}

void zeige(MainWindow& fenster, int breite = 1440, int hoehe = 815)
{
    fenster.resize(breite, hoehe);
    fenster.show();
    QVERIFY(QTest::qWaitForWindowExposed(&fenster, 10000));
    QTest::qWait(50);
}

// Alles, was die freie Anordnung in der Datenbank hinterlaesst.
QMap<QString, QString> gespeichert(AppController& controller, const QStringList& ids)
{
    QMap<QString, QString> werte;
    for (const QString& id : ids) {
        const QString name = QStringLiteral("PanelLayout_%1").arg(id);
        werte.insert(name, controller.database().settingValue(name));
    }
    for (int n = 1; n <= 4; ++n) {
        const QString name = QStringLiteral("LayoutProfile_%1").arg(n);
        werte.insert(name, controller.database().settingValue(name));
    }
    return werte;
}

QMap<QString, QRect> lagen(const MainWindow& fenster)
{
    QMap<QString, QRect> werte;
    for (const QString& id : fenster.panelIdsForTest()) {
        werte.insert(id, fenster.panelForTest(id)->geometry());
    }
    return werte;
}

QMap<QString, bool> sichtbar(const MainWindow& fenster)
{
    QMap<QString, bool> werte;
    for (const QString& id : fenster.panelIdsForTest()) {
        werte.insert(id, !fenster.panelForTest(id)->isHidden());
    }
    return werte;
}

// Rufzeichen, RST, empfangene Nr., Locator -- wo immer sie gerade stehen.
QList<QLineEdit*> eingabefelder(MainWindow& fenster)
{
    auto* block = fenster.findChild<QWidget*>(QLatin1String(UnifiedLogWidget::kEingabeBlockObjectName));
    if (block && block->isVisible()) {
        return block->findChildren<QLineEdit*>();
    }
    auto* zeile = fenster.findChild<QWidget*>(QLatin1String(UnifiedLogWidget::kEntryRowObjectName));
    return zeile ? zeile->findChildren<QLineEdit*>() : QList<QLineEdit*>();
}

// Ein Umlauf, damit die fuer spaeter vorgemerkten Loeschungen geschehen.
void aufraeumen()
{
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
}

int anzahlQsos(AppController& controller)
{
    return controller.database().qsosForContest(QStringLiteral("IARU_R1_VHF_UHF")).size();
}

} // namespace

class TestAnsichten : public QObject
{
    Q_OBJECT

private slots:
    void hinUndZurueckLaesstDieFreieAnordnungInRuhe();
    void inJederAnsichtWirdMitDerTastaturGeloggt();
    void dieWahlWirdGemerktAberNurAufVerlangenAufgebaut();
    void solangeLongpathEinPanelFuehrtGibtEsKeineAnsicht();
    void dieKaestenBleibenInJederBreiteImBild();
    void jedeZahlLinksHatIhreAnsicht();
    void statuszeileStehtGanzOderGarNicht();
    void derChatImReiterKuerztNichts();
    void eineSystemmeldungIstKeineStationAufDerKarte();
};

void TestAnsichten::hinUndZurueckLaesstDieFreieAnordnungInRuhe()
{
    QTemporaryDir ordner;
    QVERIFY(ordner.isValid());
    AppController controller;
    QVERIFY(oeffne(controller, ordner.path()));

    QMap<QString, QString> vorher;
    QMap<QString, QRect> vorherLagen;
    QMap<QString, bool> vorherSichtbar;
    QStringList ids;
    {
        MainWindow fenster(controller);
        zeige(fenster);
        ids = fenster.panelIdsForTest();
        PanelContainerWidget* karte = fenster.panelForTest(QStringLiteral("map"));
        QVERIFY(karte);
        // Ein selbst abgeloestes Fenster: in der Ansicht waere es leer und
        // wird versteckt -- das darf nirgends als "ausgeblendet" landen.
        PanelContainerWidget* band = fenster.panelForTest(QStringLiteral("bandmap"));
        QVERIFY(band);
        band->show();
        band->setFloating(true);
        QVERIFY(band->isFloating());
        // Und eines im Seitenbereich: es muss dort auch danach stecken.
        fenster.putPanelIntoSideAreaForTest(QStringLiteral("skeds"));
        QVERIFY(fenster.sideAreaForTest()->hasPage(QStringLiteral("skeds")));
        // Einmal selbst gespeichert, damit es etwas zu vergleichen gibt.
        karte->setLocked(true);
        karte->setLocked(false);
        vorher = gespeichert(controller, ids);
        vorherLagen = lagen(fenster);
        vorherSichtbar = sichtbar(fenster);

        // Reihum, auch von Ansicht zu Ansicht ohne Umweg ueber Frei.
        for (const Art art : {Art::LogZuerst, Art::KarteAlsBuehne, Art::DreiZonen, Art::LogZuerst}) {
            fenster.setzeAnsicht(art);
            aufraeumen();
            QCOMPARE(fenster.ansicht(), art);
            AnsichtWidget* ansicht = fenster.ansichtForTest();
            QVERIFY(ansicht);
            auto* log = fenster.findChild<UnifiedLogWidget*>();
            QVERIFY(log);
            QVERIFY2(ansicht->isAncestorOf(log), "das Log steht nicht in der Ansicht");
            QVERIFY(fenster.panelForTest(QStringLiteral("unifiedlog"))->inhaltVerliehen());
            QVERIFY2(band->isHidden(), "das leere abgeloeste Fenster steht noch da");
            // Irgendein Handgriff, der sonst alles neu schriebe.
            karte->setLocked(true);
            karte->setLocked(false);
            QCOMPARE(gespeichert(controller, ids), vorher);
        }

        fenster.setzeAnsicht(Art::Frei);
        aufraeumen();
        QCOMPARE(fenster.ansicht(), Art::Frei);
        QVERIFY(!fenster.ansichtForTest());
        for (const QString& id : fenster.panelIdsForTest()) {
            QVERIFY2(!fenster.panelForTest(id)->inhaltVerliehen(), qPrintable(id));
        }
        auto* log = fenster.findChild<UnifiedLogWidget*>();
        QVERIFY(log);
        QVERIFY(fenster.panelForTest(QStringLiteral("unifiedlog"))->isAncestorOf(log));
        QVERIFY(log->isVisible());
        QVERIFY(!log->blockEingabe());
        QVERIFY(band->isFloating());
        QVERIFY2(!band->isHidden(), "das abgeloeste Fenster kam nicht wieder");
        QVERIFY(fenster.sideAreaForTest()->hasPage(QStringLiteral("skeds")));
        QCOMPARE(lagen(fenster), vorherLagen);
        QCOMPARE(sichtbar(fenster), vorherSichtbar);
        karte->setLocked(true);
        karte->setLocked(false);
        QCOMPARE(gespeichert(controller, ids), vorher);

        // Und das Fenster darf mitten in einer Ansicht zugehen.
        fenster.setzeAnsicht(Art::DreiZonen);
        aufraeumen();
    }
    aufraeumen();

    // Das Schliessen mitten in der Ansicht hat nichts Gespeichertes
    // veraendert. (Beim naechsten Start werden nur die Hauptfelder
    // verglichen: ausgeblendete Panels bekommen dort auch ohne jede
    // Ansicht andere Anfangsmasse.)
    QCOMPARE(gespeichert(controller, ids), vorher);
    MainWindow zweites(controller);
    zeige(zweites);
    QCOMPARE(zweites.ansicht(), Art::Frei);
    for (const QString& id : {QStringLiteral("unifiedlog"), QStringLiteral("map"), QStringLiteral("rotorrow")}) {
        QCOMPARE(lagen(zweites).value(id), vorherLagen.value(id));
    }
    QCOMPARE(sichtbar(zweites), vorherSichtbar);
}

void TestAnsichten::inJederAnsichtWirdMitDerTastaturGeloggt()
{
    QTemporaryDir ordner;
    QVERIFY(ordner.isValid());
    AppController controller;
    QVERIFY(oeffne(controller, ordner.path()));
    MainWindow fenster(controller);
    zeige(fenster);

    // Auch der Rueckweg in die freie Anordnung muss danach noch loggen.
    const QList<Art> reihe = {Art::LogZuerst, Art::KarteAlsBuehne, Art::DreiZonen, Art::Frei};
    const QStringList rufe = {QStringLiteral("DL1AAA"), QStringLiteral("OK2BBB"), QStringLiteral("S51CCC"),
                              QStringLiteral("I3DDD")};
    const QStringList felder = {QStringLiteral("JO62QM"), QStringLiteral("JN99AB"), QStringLiteral("JN76DB"),
                                QStringLiteral("JN55LK")};
    for (int i = 0; i < reihe.size(); ++i) {
        fenster.setzeAnsicht(reihe.at(i));
        aufraeumen();
        QTest::qWait(30);
        const QList<QLineEdit*> eingabe = eingabefelder(fenster);
        QVERIFY2(eingabe.size() >= 4,
                 qPrintable(QStringLiteral("Ansicht %1: nur %2 Eingabefelder")
                                .arg(AnsichtWidget::schluessel(reihe.at(i)))
                                .arg(eingabe.size())));
        QLineEdit* ruf = eingabe.at(0);
        QLineEdit* nummer = eingabe.at(2);
        QLineEdit* grid = eingabe.at(3);
        for (QLineEdit* feld : eingabe) {
            QVERIFY(feld->isVisible());
        }

        ruf->setFocus();
        QTest::keyClicks(ruf, rufe.at(i));
        nummer->setFocus();
        QTest::keyClicks(nummer, QStringLiteral("00%1").arg(i + 1));
        grid->setFocus();
        QTest::keyClicks(grid, felder.at(i));
        QTest::keyClick(grid, Qt::Key_Return);
        QCoreApplication::processEvents();

        QCOMPARE(anzahlQsos(controller), i + 1);
        QVERIFY2(ruf->text().isEmpty(), "nach Return steht noch etwas im Rufzeichenfeld");
        if (fenster.ansichtForTest()) {
            QVERIFY2(fenster.ansichtForTest()->kennzahlenText().startsWith(QString::number(i + 1)),
                     qPrintable(fenster.ansichtForTest()->kennzahlenText()));
        }
    }

    // Ein Contestwechsel baut die Austauschfelder neu -- auch in der
    // Ansicht muessen sie danach dastehen und wieder zurueckkommen.
    fenster.setzeAnsicht(Art::LogZuerst);
    aufraeumen();
    ContestSettings s = controller.settings();
    s.activeContestId = QStringLiteral("CQ_WW_SSB");
    controller.setSettings(s);
    QVERIFY(QMetaObject::invokeMethod(&fenster, "applyActiveContestDefinition", Qt::DirectConnection));
    aufraeumen();
    QCOMPARE(eingabefelder(fenster).size(), 3);   // Rufzeichen, RST, CQ-Zone
    for (QLineEdit* feld : eingabefelder(fenster)) {
        QVERIFY(feld->isVisible());
    }
    fenster.setzeAnsicht(Art::Frei);
    aufraeumen();
    QCOMPARE(eingabefelder(fenster).size(), 3);
    for (QLineEdit* feld : eingabefelder(fenster)) {
        QVERIFY(feld->isVisible());
    }
}

void TestAnsichten::dieWahlWirdGemerktAberNurAufVerlangenAufgebaut()
{
    QTemporaryDir ordner;
    QVERIFY(ordner.isValid());
    AppController controller;
    QVERIFY(oeffne(controller, ordner.path()));
    {
        MainWindow fenster(controller);
        zeige(fenster);
        fenster.setzeAnsicht(Art::KarteAlsBuehne);
        aufraeumen();
    }
    aufraeumen();
    QCOMPARE(controller.database().settingValue(QStringLiteral("view_kind")), QStringLiteral("karte"));

    MainWindow fenster(controller);
    zeige(fenster);
    // So kommt es in einen Wirt: ohne den Aufruf bleibt es frei.
    QCOMPARE(fenster.ansicht(), Art::Frei);
    fenster.stelleAnsichtWiederHer();
    aufraeumen();
    QCOMPARE(fenster.ansicht(), Art::KarteAlsBuehne);
}

// 2026-12-05, Betreiber: "bitte erstelle die anordnung wie in version
// 1,2,3" -- ein Klick auf die Zahl links soll die Version zeigen. Vorher
// verliess jeder Klick auf eine Zahl die Ansicht.
void TestAnsichten::jedeZahlLinksHatIhreAnsicht()
{
    QTemporaryDir ordner;
    QVERIFY(ordner.isValid());
    AppController controller;
    QVERIFY(oeffne(controller, ordner.path()));
    const auto zeile = [&controller](const char* name) {
        return controller.database().settingValue(QLatin1String(name));
    };
    {
        MainWindow fenster(controller);
        zeige(fenster);
        auto* schiene = fenster.findChild<ProfileRail*>();
        QVERIFY(schiene);

        fenster.setzeAnsicht(Art::LogZuerst);
        schiene->newProfileRequested();
        aufraeumen();
        // Ein neues Profil faengt frei an.
        QCOMPARE(fenster.ansicht(), Art::Frei);
        fenster.setzeAnsicht(Art::KarteAlsBuehne);
        schiene->newProfileRequested();
        aufraeumen();
        QCOMPARE(fenster.ansicht(), Art::Frei);
        fenster.setzeAnsicht(Art::DreiZonen);
        aufraeumen();

        const auto druecke = [&](const char* name) {
            schiene->profileActivated(QLatin1String(name));
            aufraeumen();
        };
        druecke("1");
        QCOMPARE(fenster.ansicht(), Art::LogZuerst);
        const QString frei1 = zeile("LayoutProfile_1");
        const QString frei2 = zeile("LayoutProfile_2");
        const QString frei3 = zeile("LayoutProfile_3");
        druecke("2");
        QCOMPARE(fenster.ansicht(), Art::KarteAlsBuehne);
        druecke("3");
        QCOMPARE(fenster.ansicht(), Art::DreiZonen);
        // Ein zweiter Druck auf dieselbe Zahl aendert nichts.
        druecke("3");
        QCOMPARE(fenster.ansicht(), Art::DreiZonen);
        druecke("1");
        QCOMPARE(fenster.ansicht(), Art::LogZuerst);

        // Die freien Anordnungen darunter sind dieselben geblieben.
        QCOMPARE(zeile("LayoutProfile_1"), frei1);
        QCOMPARE(zeile("LayoutProfile_2"), frei2);
        QCOMPARE(zeile("LayoutProfile_3"), frei3);

        // "Frei" gehoert ebenso dem Profil, in dem es gewaehlt wurde.
        fenster.setzeAnsicht(Art::Frei);
        druecke("2");
        druecke("1");
        QCOMPARE(fenster.ansicht(), Art::Frei);

        // Duplizieren nimmt die Ansicht mit.
        schiene->duplicateRequested(QStringLiteral("2"));
        aufraeumen();
        QCOMPARE(fenster.ansicht(), Art::KarteAlsBuehne);
        druecke("3");
    }
    aufraeumen();

    MainWindow fenster(controller);
    zeige(fenster);
    fenster.stelleAnsichtWiederHer();
    aufraeumen();
    QCOMPARE(fenster.ansicht(), Art::DreiZonen);
}

void TestAnsichten::solangeLongpathEinPanelFuehrtGibtEsKeineAnsicht()
{
    QTemporaryDir ordner;
    QVERIFY(ordner.isValid());
    AppController controller;
    QVERIFY(oeffne(controller, ordner.path()));
    MainWindow fenster(controller);
    zeige(fenster);

    // Aus der Ansicht heraus: Longpath loest die Karte -- die Ansicht
    // geht, die Wahl bleibt gemerkt.
    fenster.setzeAnsicht(Art::DreiZonen);
    aufraeumen();
    fenster.setzePanelSchwebend(QStringLiteral("map"), true);
    aufraeumen();
    QCOMPARE(fenster.ansicht(), Art::Frei);
    QCOMPARE(controller.database().settingValue(QStringLiteral("view_kind")), QStringLiteral("zonen"));

    // Und solange sie draussen ist, laesst sich keine neu aufbauen.
    for (const Art art : kAnsichten) {
        fenster.setzeAnsicht(art);
        aufraeumen();
        QCOMPARE(fenster.ansicht(), Art::Frei);
    }
    QCOMPARE(controller.database().settingValue(QStringLiteral("view_kind")), QStringLiteral("zonen"));

    fenster.setzePanelSchwebend(QStringLiteral("map"), false);
    aufraeumen();
    fenster.setzeAnsicht(Art::LogZuerst);
    aufraeumen();
    QCOMPARE(fenster.ansicht(), Art::LogZuerst);
}

void TestAnsichten::dieKaestenBleibenInJederBreiteImBild()
{
    QTemporaryDir ordner;
    QVERIFY(ordner.isValid());
    AppController controller;
    QVERIFY(oeffne(controller, ordner.path()));
    MainWindow fenster(controller);
    zeige(fenster);

    for (const QSize groesse : {QSize(1100, 700), QSize(1440, 815), QSize(1920, 1080)}) {
        for (const Art art : kAnsichten) {
            fenster.setzeAnsicht(art);
            fenster.resize(groesse);
            aufraeumen();
            QTest::qWait(30);
            AnsichtWidget* ansicht = fenster.ansichtForTest();
            QVERIFY(ansicht);
            const QList<QRect> kaesten = ansicht->kastenLagen();
            QVERIFY(kaesten.size() >= 3);
            const QString wo = QStringLiteral("%1 bei %2x%3")
                                   .arg(AnsichtWidget::schluessel(art))
                                   .arg(groesse.width())
                                   .arg(groesse.height());
            for (int i = 0; i < kaesten.size(); ++i) {
                QVERIFY2(ansicht->rect().contains(kaesten.at(i)), qPrintable(wo + QStringLiteral(": ueber den Rand")));
                QVERIFY2(kaesten.at(i).width() >= 150 && kaesten.at(i).height() >= 40,
                         qPrintable(wo + QStringLiteral(": ein Kasten ist zu klein")));
                for (int j = i + 1; j < kaesten.size(); ++j) {
                    QVERIFY2(!kaesten.at(i).intersects(kaesten.at(j)),
                             qPrintable(wo + QStringLiteral(": zwei Kaesten liegen uebereinander")));
                }
            }
        }
    }
}

// 2026-12-05, Bildschirmfoto des Betreibers: unten links stand nur "OE" --
// die festen Anzeigen hatten die Kurzzeile bis auf einen Stummel
// zugedeckt. Sie steht ganz da oder gar nicht.
void TestAnsichten::statuszeileStehtGanzOderGarNicht()
{
    QTemporaryDir ordner;
    QVERIFY(ordner.isValid());
    AppController controller;
    QVERIFY(oeffne(controller, ordner.path()));
    MainWindow fenster(controller);
    zeige(fenster);
    auto* version = fenster.findChild<QLabel*>(QStringLiteral("versionStatus"));
    QVERIFY(version);

    // Von breit nach schmal und zurueck: dazwischen muss auch eine kurze
    // Fassung ("OE5SOS | 0 QSOs" oder nur das Rufzeichen) vorkommen.
    bool kurzGesehen = false;
    QList<int> breiten = {3200};
    for (int b = 2900; b >= 1100; b -= 40) {
        breiten << b;
    }
    breiten << 1440 << 3200;
    for (const int breite : std::as_const(breiten)) {
        fenster.resize(breite, 815);
        QTest::qWait(40);
        const QString zeile = fenster.statusBar()->currentMessage();
        const int bedarf = fenster.statusBar()->fontMetrics().horizontalAdvance(zeile);
        QVERIFY2(zeile.isEmpty() || bedarf <= version->x(),
                 qPrintable(QStringLiteral("Breite %1: Zeile braucht %2, Platz %3")
                                .arg(breite).arg(bedarf).arg(version->x())));
        if (breite == 3200) {
            QVERIFY2(zeile.startsWith(QStringLiteral("OE5SOS | ")), "bei viel Platz fehlt die Zeile");
            QCOMPARE(zeile.count(QLatin1Char('|')), 2);
        }
        if (zeile.startsWith(QStringLiteral("OE5SOS")) && zeile.count(QLatin1Char('|')) < 2) {
            kurzGesehen = true;
        }
    }
    QVERIFY2(kurzGesehen, "zwischen ganz und gar nicht kam keine Kurzform");
}

namespace {

void sende(AppController& controller, const QString& ruf, const QString& grid, const QString& text, int vorSekunden)
{
    SpotCandidate k;
    k.callsign = ruf;
    k.grid = grid;
    k.rawLine = text;
    k.message = text;
    k.timestampUtc = QDateTime::currentDateTimeUtc().addSecs(-vorSekunden);
    k.source = QStringLiteral("on4kst");
    controller.on4kstFeedModel().addCandidate(k);
}

} // namespace

// 05.12., Bild vom Betrieb: "341 · 22..." in der Richtungsspalte, lange
// Nachrichten abgeschnitten, oben eine halbe Zeile.
void TestAnsichten::derChatImReiterKuerztNichts()
{
    QTemporaryDir dir;
    AppController controller;
    QVERIFY(oeffne(controller, dir.path()));
    MainWindow fenster(controller);
    zeige(fenster);
    fenster.setzeAnsicht(Art::LogZuerst);
    // Alle Zeilen: der Chatfilter ist hier nicht der Pruefgegenstand.
    auto* chat = fenster.findChild<ChatPanelWidget*>();
    QVERIFY(chat);
    chat->setShowAll(true);
    for (int i = 0; i < 30; ++i) {
        sende(controller, QStringLiteral("OK%1A%2").arg(i % 10).arg(QChar('A' + i)), QString(), QStringLiteral("gm"), 100 - i);
    }
    const QString lang = QStringLiteral(
        "gm Giovanni, fb signal on the back of the antenna, pse try again in five minutes on 144.277 tnx");
    sende(controller, QStringLiteral("DK5KMA"), QStringLiteral("JN48AA"), lang, 5);

    QTableView* tabelle = fenster.findChild<QTableView*>(QLatin1String(ChatPanelWidget::kTableObjectName));
    QVERIFY(tabelle);
    QTRY_VERIFY_WITH_TIMEOUT(tabelle->model()->rowCount() >= 25, 5000);
    QTest::qWait(300);
    const int letzte = tabelle->model()->rowCount() - 1;
    const int zeile = tabelle->verticalHeader()->defaultSectionSize();

    QCOMPARE(tabelle->model()->index(letzte, ChatPanelWidget::ColumnText).data().toString(), lang);

    const QString richtung = tabelle->model()->index(letzte, ChatPanelWidget::ColumnDistance).data().toString();
    QVERIFY2(richtung.endsWith(QStringLiteral("°")), qPrintable(richtung));
    QVERIFY(tabelle->columnWidth(ChatPanelWidget::ColumnDistance)
            >= tabelle->fontMetrics().horizontalAdvance(richtung) + 8);
    QVERIFY2(tabelle->rowHeight(letzte) > zeile, "lange Nachricht bricht nicht um");
    QCOMPARE(tabelle->rowHeight(letzte - 1), zeile);

    // Die oberste sichtbare Zeile beginnt am Rand: keine halbe.
    const int oben = tabelle->rowAt(0);
    QVERIFY(oben > 0);
    QCOMPARE(tabelle->rowViewportPosition(oben), 0);
    // ... und die neueste steht ganz da.
    QVERIFY(tabelle->rowViewportPosition(letzte) + tabelle->rowHeight(letzte)
            <= tabelle->viewport()->height());

    // Wer zurueckblaettert (hier: ueber die umbrochene Zeile hinweg gibt
    // es nichts, also in die Mitte), bleibt dort, wenn Neues kommt.
    sende(controller, QStringLiteral("DK5KMB"), QStringLiteral("JN48AA"), lang, 4);
    QTest::qWait(300);
    QScrollBar* leiste = tabelle->verticalScrollBar();
    leiste->setValue(leiste->maximum() / 2);
    QTest::qWait(100);
    const int gelesen = tabelle->rowAt(0);
    const int versatz = tabelle->rowViewportPosition(gelesen);
    sende(controller, QStringLiteral("OK9ZZZ"), QString(), QStringLiteral("neu"), 1);
    QTest::qWait(300);
    QCOMPARE(tabelle->rowAt(0), gelesen);
    QCOMPARE(tabelle->rowViewportPosition(gelesen), versatz);

    fenster.setzeAnsicht(Art::Frei);
    QTest::qWait(100);
    QCOMPARE(tabelle->rowHeight(letzte), zeile);
}

void TestAnsichten::eineSystemmeldungIstKeineStationAufDerKarte()
{
    QTemporaryDir dir;
    AppController controller;
    QVERIFY(oeffne(controller, dir.path()));
    MainWindow fenster(controller);
    zeige(fenster);
    // Im Betrieb riet die Karte den Ort aus "SE" = Schweden; hier ein
    // Locator in Reichweite, damit es ohne Laenderliste dasselbe prueft.
    sende(controller, QStringLiteral("SERVER"), QStringLiteral("JN67AA"), QStringLiteral("welcome"), 20);
    sende(controller, QStringLiteral("DL2ABC"), QStringLiteral("JN68QV"), QStringLiteral("cq"), 10);

    auto* karte = fenster.findChild<MapWidget*>();
    QVERIFY(karte);
    const auto hat = [karte](const char* ruf) {
        for (const MapWidget::Station& s : karte->stations()) {
            if (s.callsign == QLatin1String(ruf)) {
                return true;
            }
        }
        return false;
    };
    QTRY_VERIFY_WITH_TIMEOUT(hat("DL2ABC"), 8000);
    QVERIFY(!hat("SERVER"));
}

QTEST_MAIN(TestAnsichten)
#include "test_ansichten.moc"
