// 2026-12-05: links der festen Anzeigen blieben bei 1100, 1250 und 1440
// Breite 2 px -- jede Meldung war unsichtbar. Das Feld, das sie aufnimmt,
// darf nie abschneiden und nie hinausragen:
//
//   * Jede Zeile passt in die Breite, und zusammen sind sie der ganze Text.
//   * Auch ein Pfad ohne Leerzeichen bricht um.
//   * Das Feld ist so hoch wie seine Zeilen.
//   * Der Ruhetext (Rufzeichen | Contest | QSOs) verdraengt keine Meldung.
//   * Fehler tragen einen Bernstein-Balken, Hinweise keinen.
//   * Ein gehaltener Fehler bleibt, wenn ein Hinweis kommt und geht; der
//     Hinweis steht darunter, ohne Balken. Nach seiner Zeit ist er weg.
//
// Und im Fenster:
//
//   * Jede Meldung ist bei 1100, 1440 und 1280x720, in jeder Anordnung,
//     ganz im Bild, ueber der Fusszeile; das Fenster waechst davon nicht.
//   * Die Fusszeile malt sie nicht ein zweites Mal.
//   * Der Ruhetext ueberschreibt keine Meldung und kommt danach wieder.
//   * Was nicht geklappt hat, traegt auch aus dem Programm den Balken.
//   * Eine zweizeilige Meldung laesst die freie Anordnung, wie sie war.
//   * Waehrend sie dasteht und danach zeigt der Chat im Reiter nur ganze
//     Zeilen und bleibt bei der neuesten.

#include <QtTest>

#include <QImage>
#include <QMetaObject>
#include <QStatusBar>
#include <QTableView>
#include <QTemporaryDir>

#include "app/AppController.h"
#include "app/ContestSettings.h"
#include "core/SpotCandidate.h"
#include "data/ContestDatabase.h"
#include "models/ChatFeedModel.h"
#include "ui/AnsichtWidget.h"
#include "ui/ChatPanelWidget.h"
#include "ui/MainWindow.h"
#include "ui/MeldungsZeile.h"
#include "ui/PanelContainerWidget.h"
#include "ui/StyleKit.h"

using namespace Contestprogramm;
using Art = AnsichtWidget::Art;

namespace {

const QString kLang = QStringLiteral(
    "Zweiter Sicherungsordner: /Volumes/SICHERUNG/Contest/2026-12-05_IARU_VHF/automatische-Kopien/OE5SOS — "
    "Sicherung fehlgeschlagen: Datei kann nicht geschrieben werden (kein Platz auf dem Datenträger)");
const QString kOhneLeerzeichen = QStringLiteral("/Volumes/") + QString(300, QLatin1Char('x'));
const QList<int> kBreiten = {1440, 1100, 754, 332, 160};

QString ohneWeissraum(QString text)
{
    text.remove(QLatin1Char(' '));
    text.remove(QLatin1Char('\n'));
    return text;
}

void pruefeGanzUndInnerhalb(MeldungsZeile& feld, const QString& text)
{
    feld.setMeldung(text, false);
    for (const int breite : kBreiten) {
        feld.resize(breite, feld.height());
        const QStringList zeilen = feld.zeilen(breite);
        QString zusammen;
        for (QString zeile : zeilen) {
            zusammen += zeile;
            while (zeile.endsWith(QLatin1Char(' '))) {
                zeile.chop(1);
            }
            const int bedarf = feld.fontMetrics().horizontalAdvance(zeile);
            QVERIFY2(bedarf <= MeldungsZeile::textBreite(breite),
                     qPrintable(QStringLiteral("Breite %1: Zeile ragt hinaus (%2 px)").arg(breite).arg(bedarf)));
        }
        QCOMPARE(ohneWeissraum(zusammen), ohneWeissraum(text));
        const int noetig = static_cast<int>(zeilen.size()) * feld.fontMetrics().lineSpacing();
        QVERIFY2(feld.height() >= noetig,
                 qPrintable(QStringLiteral("Breite %1: Feld %2 hoch, Text braucht %3")
                                .arg(breite).arg(feld.height()).arg(noetig)));
    }
}

bool hatBalken(MeldungsZeile& feld)
{
    const QImage bild = feld.grab().toImage();
    const int x = static_cast<int>(5 * bild.devicePixelRatio());
    return bild.pixelColor(x, bild.height() / 2) == QColor(Style::kAmberText());
}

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
    Style::setActiveTheme(controller.settings().colorTheme);
    Style::applyToApplication();
    return true;
}

bool zeige(MainWindow& fenster, int breite, int hoehe)
{
    fenster.resize(breite, hoehe);
    fenster.show();
    const bool da = QTest::qWaitForWindowExposed(&fenster, 10000);
    QTest::qWait(60);
    return da;
}

QRect imFenster(const MainWindow& fenster, const QWidget* feld)
{
    return {feld->mapTo(&fenster, QPoint(0, 0)), feld->size()};
}

// Lage jedes Panels und was davon gespeichert ist.
QStringList anordnung(const MainWindow& fenster, AppController& controller)
{
    QStringList werte;
    for (const QString& id : fenster.panelIdsForTest()) {
        const QRect r = fenster.panelForTest(id)->geometry();
        werte << QStringLiteral("%1 %2,%3 %4x%5 | %6")
                     .arg(id).arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height())
                     .arg(controller.database().settingValue(QStringLiteral("PanelLayout_%1").arg(id)));
    }
    return werte;
}

} // namespace

class TestMeldungen : public QObject {
    Q_OBJECT
private slots:
    void langeMeldungStehtGanzImFeld();
    void pfadOhneLeerzeichenRagtNichtHinaus();
    void ruhetextVerdraengtNieEineMeldung();
    void nurFehlerTragenDenBalken();
    void gehaltenerFehlerUeberstehtEinenHinweis();
    void imFensterIstJedeMeldungGanzZuLesen_data();
    void imFensterIstJedeMeldungGanzZuLesen();
    void dieFusszeileMaltDieMeldungNicht();
    void ruhetextKommtDanachWieder();
    void fehlerAusDemProgrammTragenDenBalken();
    void freieAnordnungUeberstehtEineZweizeiligeMeldung();
    void derChatBleibtBeiGanzenZeilen_data();
    void derChatBleibtBeiGanzenZeilen();
};

void TestMeldungen::langeMeldungStehtGanzImFeld()
{
    MeldungsZeile feld;
    feld.show();
    pruefeGanzUndInnerhalb(feld, kLang);
    pruefeGanzUndInnerhalb(feld, QStringLiteral("erste Zeile\nzweite Zeile"));
}

void TestMeldungen::pfadOhneLeerzeichenRagtNichtHinaus()
{
    MeldungsZeile feld;
    feld.show();
    pruefeGanzUndInnerhalb(feld, kOhneLeerzeichen);
}

void TestMeldungen::ruhetextVerdraengtNieEineMeldung()
{
    MeldungsZeile feld;
    const QString ruhe = QStringLiteral("OE5SOS | IARU | 3 QSOs");
    feld.setRuhetext(ruhe);
    QCOMPARE(feld.angezeigt(), ruhe);
    feld.setMeldung(kLang, true);
    feld.setRuhetext(QStringLiteral("OE5SOS | IARU | 4 QSOs"));
    QCOMPARE(feld.angezeigt(), kLang);
    feld.setMeldung(QString(), false);
    QCOMPARE(feld.angezeigt(), QStringLiteral("OE5SOS | IARU | 4 QSOs"));
    QVERIFY(!feld.istFehler());
}

void TestMeldungen::nurFehlerTragenDenBalken()
{
    MeldungsZeile feld;
    feld.resize(600, feld.height());
    feld.show();
    feld.setMeldung(QStringLiteral("Log-Sicherung fehlgeschlagen"), true);
    QVERIFY(hatBalken(feld));
    feld.setMeldung(QStringLiteral("ON4KST: wieder da"), false);
    QVERIFY(!hatBalken(feld));
}

void TestMeldungen::gehaltenerFehlerUeberstehtEinenHinweis()
{
    MeldungsZeile feld;
    feld.setRuhetext(QStringLiteral("OE5SOS \u00b7 JN67UT"));
    feld.resize(600, feld.height());
    feld.show();
    const QString fehler = QStringLiteral("Journal konnte nicht geschrieben werden: Platte voll");
    const QString hinweis = QStringLiteral("Band 144");

    feld.setMeldung(fehler, true);
    feld.halteFehler(400);
    const int einzeilig = feld.height();
    feld.setMeldung(hinweis, false);
    QCOMPARE(feld.angezeigt(), fehler + QLatin1Char('\n') + hinweis);
    QVERIFY(feld.istFehler());
    QCOMPARE(feld.zeilen(feld.width()), QStringList({fehler, hinweis}));
    QVERIFY(feld.height() > einzeilig);

    // Der Balken steht neben dem Fehler, nicht neben dem Hinweis.
    const QImage bild = feld.grab().toImage();
    const qreal dpr = bild.devicePixelRatio();
    const int abstand = feld.fontMetrics().lineSpacing();
    const int oben = (feld.height() - 2 * abstand) / 2;
    const auto balkenIn = [&](int zeile) {
        return bild.pixelColor(static_cast<int>(5 * dpr), static_cast<int>((oben + zeile * abstand + abstand / 2) * dpr))
               == QColor(Style::kAmberText());
    };
    QVERIFY(balkenIn(0));
    QVERIFY(!balkenIn(1));

    // Der Hinweis geht, der Fehler bleibt.
    feld.setMeldung(QString(), false);
    QCOMPARE(feld.angezeigt(), fehler);
    QVERIFY(feld.istFehler());

    // Nach seiner Zeit steht wieder der Ruhetext da.
    QTRY_COMPARE(feld.meldung(), QString());
    QCOMPARE(feld.angezeigt(), feld.ruhetext());
    QVERIFY(!feld.istFehler());

    // Ein neuer Fehler loest den gehaltenen ab, statt sich dazuzustellen.
    feld.setMeldung(fehler, true);
    feld.halteFehler(10000);
    feld.setMeldung(QStringLiteral("rigctld (CAT): weg"), true);
    feld.halteFehler(10000);
    QCOMPARE(feld.angezeigt(), QStringLiteral("rigctld (CAT): weg"));
}

void TestMeldungen::imFensterIstJedeMeldungGanzZuLesen_data()
{
    QTest::addColumn<int>("breite");
    QTest::addColumn<int>("hoehe");
    QTest::addColumn<int>("art");
    const QList<QSize> groessen = {{1100, 815}, {1440, 815}, {1280, 720}};
    const QList<QPair<QString, Art>> arten = {{QStringLiteral("frei"), Art::Frei},
                                              {QStringLiteral("log"), Art::LogZuerst},
                                              {QStringLiteral("karte"), Art::KarteAlsBuehne},
                                              {QStringLiteral("zonen"), Art::DreiZonen}};
    for (const QSize& g : groessen) {
        for (const auto& [name, art] : arten) {
            QTest::addRow("%s %dx%d", qPrintable(name), g.width(), g.height())
                << g.width() << g.height() << static_cast<int>(art);
        }
    }
}

void TestMeldungen::imFensterIstJedeMeldungGanzZuLesen()
{
    QFETCH(int, breite);
    QFETCH(int, hoehe);
    QFETCH(int, art);
    QTemporaryDir ordner;
    QVERIFY(ordner.isValid());
    AppController controller;
    QVERIFY(oeffne(controller, ordner.path()));
    MainWindow fenster(controller);
    QVERIFY(zeige(fenster, breite, hoehe));
    fenster.setzeAnsicht(static_cast<Art>(art), false);
    QTest::qWait(60);
    auto* zeile = fenster.findChild<MeldungsZeile*>();
    QVERIFY(zeile);
    // Nicht die Fensterbreite: die bestimmt die Fusszeile selbst, und die
    // waechst, sobald das Wetter eintrifft. Was an der Meldung liegt, ist
    // die Hoehe und was die Mitte an Breite verlangt.
    const int hoeheVorher = fenster.height();
    const int mitteVorher = fenster.centralWidget()->minimumSizeHint().width();
    QCOMPARE(zeile->minimumSizeHint().width(), 0);

    for (const QString& text : {QStringLiteral("Log gesichert: /tmp/x"), kLang, kOhneLeerzeichen}) {
        fenster.statusBar()->showMessage(text);
        QTest::qWait(30);
        QCOMPARE(zeile->angezeigt(), text);
        QVERIFY(zeile->isVisible());
        QCOMPARE(fenster.height(), hoeheVorher);
        QCOMPARE(fenster.centralWidget()->minimumSizeHint().width(), mitteVorher);
        const QRect feld = imFenster(fenster, zeile);
        QCOMPARE(feld.width(), fenster.width());
        QVERIFY2(fenster.rect().contains(feld), "Zeile ragt aus dem Fenster");
        QVERIFY(feld.bottom() < imFenster(fenster, fenster.statusBar()).top());
        const QStringList zeilen = zeile->zeilen(zeile->width());
        QVERIFY(feld.height() >= static_cast<int>(zeilen.size()) * zeile->fontMetrics().lineSpacing());
        for (const QString& z : zeilen) {
            QVERIFY(zeile->fontMetrics().horizontalAdvance(z.trimmed()) <= MeldungsZeile::textBreite(zeile->width()));
        }
    }
}

// Sonst stuende sie doppelt da, sobald das Fenster breit ist.
void TestMeldungen::dieFusszeileMaltDieMeldungNicht()
{
    QTemporaryDir ordner;
    QVERIFY(ordner.isValid());
    AppController controller;
    QVERIFY(oeffne(controller, ordner.path()));
    MainWindow fenster(controller);
    QVERIFY(zeige(fenster, 3200, 815));
    fenster.statusBar()->clearMessage();
    // Ohne Ereignisschleife dazwischen: Uhr und Wetter bleiben stehen.
    const QImage ohne = fenster.statusBar()->grab().toImage();
    fenster.statusBar()->showMessage(QStringLiteral("MMMMMMMM"));
    const QImage mit = fenster.statusBar()->grab().toImage();
    QCOMPARE(mit, ohne);
}

void TestMeldungen::ruhetextKommtDanachWieder()
{
    QTemporaryDir ordner;
    QVERIFY(ordner.isValid());
    AppController controller;
    QVERIFY(oeffne(controller, ordner.path()));
    MainWindow fenster(controller);
    QVERIFY(zeige(fenster, 1440, 815));
    auto* zeile = fenster.findChild<MeldungsZeile*>();
    QVERIFY(zeile);
    const QString kurz = QStringLiteral("OE5SOS \u00b7 JN67UT");

    // Frei: Contest und QSO-Zahl stehen mit da.
    QVERIFY2(zeile->angezeigt().startsWith(kurz + QStringLiteral(" \u00b7 ")), qPrintable(zeile->angezeigt()));
    QVERIFY2(zeile->angezeigt().endsWith(QStringLiteral("0 QSOs")), qPrintable(zeile->angezeigt()));

    const QString meldung = QStringLiteral("Log-Sicherung fehlgeschlagen: Platte voll");
    fenster.statusBar()->showMessage(meldung, 20000);
    QVERIFY(QMetaObject::invokeMethod(&fenster, "updateStatusBar"));
    QCOMPARE(zeile->angezeigt(), meldung);
    QCOMPARE(fenster.statusBar()->currentMessage(), meldung);

    fenster.statusBar()->showMessage(QStringLiteral("CW gestoppt"), 50);
    QTRY_COMPARE(zeile->meldung(), QString());
    QVERIFY(zeile->angezeigt().startsWith(kurz));

    // In einer festen Ansicht wie im Vorschlag, und zurueck.
    fenster.setzeAnsicht(Art::LogZuerst, false);
    QCOMPARE(zeile->angezeigt(), kurz);
    fenster.setzeAnsicht(Art::Frei, false);
    QVERIFY(zeile->angezeigt().endsWith(QStringLiteral("0 QSOs")));
}

void TestMeldungen::fehlerAusDemProgrammTragenDenBalken()
{
    QTemporaryDir ordner;
    QVERIFY(ordner.isValid());
    AppController controller;
    QVERIFY(oeffne(controller, ordner.path()));
    MainWindow fenster(controller);
    QVERIFY(zeige(fenster, 1440, 815));
    auto* zeile = fenster.findChild<MeldungsZeile*>();
    QVERIFY(zeile);

    emit controller.rigctldFailed(QStringLiteral("Unable to open /dev/cu.nichtda"));
    QCOMPARE(zeile->angezeigt(), QStringLiteral("rigctld (CAT): Unable to open /dev/cu.nichtda"));
    QVERIFY(zeile->istFehler());

    // Der Hinweis stellt sich darunter, der Fehler bleibt.
    fenster.statusBar()->showMessage(QStringLiteral("ON4KST: wieder da"), 50);
    QVERIFY(zeile->istFehler());
    QCOMPARE(zeile->angezeigt(),
             QStringLiteral("rigctld (CAT): Unable to open /dev/cu.nichtda\nON4KST: wieder da"));
    // Und ueberdauert ihn.
    QTRY_COMPARE(zeile->angezeigt(), QStringLiteral("rigctld (CAT): Unable to open /dev/cu.nichtda"));
    QVERIFY(zeile->istFehler());
}

void TestMeldungen::freieAnordnungUeberstehtEineZweizeiligeMeldung()
{
    QTemporaryDir ordner;
    QVERIFY(ordner.isValid());
    AppController controller;
    QVERIFY(oeffne(controller, ordner.path()));
    MainWindow fenster(controller);
    QVERIFY(zeige(fenster, 1100, 815));
    auto* zeile = fenster.findChild<MeldungsZeile*>();
    QVERIFY(zeile);
    QTest::qWait(1800);   // der erste Entwurf setzt sich 1,5 s lang
    const QStringList vorher = anordnung(fenster, controller);
    const int ruhig = zeile->height();

    fenster.statusBar()->showMessage(kLang + QStringLiteral(" ") + kLang);
    QTest::qWait(80);
    QVERIFY2(zeile->height() > ruhig, "Meldung sollte hier mehrzeilig sein");
    fenster.statusBar()->clearMessage();
    QTest::qWait(80);
    QCOMPARE(zeile->height(), ruhig);
    QCOMPARE(anordnung(fenster, controller), vorher);
}

// Die Meldungszeile nimmt der Ansicht Hoehe weg und gibt sie zurueck.
// Der Chat im Reiter (seit 2c05802) darf davon weder eine halbe Zeile
// zeigen noch die neueste aus dem Blick verlieren.
void TestMeldungen::derChatBleibtBeiGanzenZeilen_data()
{
    QTest::addColumn<int>("art");
    QTest::addColumn<int>("breite");
    QTest::addColumn<int>("hoehe");
    QTest::newRow("Log zuerst 1440x815") << int(Art::LogZuerst) << 1440 << 815;
    QTest::newRow("Karte 1440x815") << int(Art::KarteAlsBuehne) << 1440 << 815;
    QTest::newRow("Drei Zonen 1440x815") << int(Art::DreiZonen) << 1440 << 815;
    QTest::newRow("Log zuerst 1280x720") << int(Art::LogZuerst) << 1280 << 720;
    QTest::newRow("Karte 1100x815") << int(Art::KarteAlsBuehne) << 1100 << 815;
    QTest::newRow("Drei Zonen 1280x720") << int(Art::DreiZonen) << 1280 << 720;
}

void TestMeldungen::derChatBleibtBeiGanzenZeilen()
{
    QFETCH(int, art);
    QFETCH(int, breite);
    QFETCH(int, hoehe);
    QTemporaryDir ordner;
    QVERIFY(ordner.isValid());
    AppController controller;
    QVERIFY(oeffne(controller, ordner.path()));
    MainWindow fenster(controller);
    QVERIFY(zeige(fenster, breite, hoehe));
    fenster.setzeAnsicht(static_cast<Art>(art), false);
    auto* chat = fenster.findChild<ChatPanelWidget*>();
    QVERIFY(chat);
    chat->setShowAll(true);
    for (int i = 0; i < 40; ++i) {
        SpotCandidate k;
        k.callsign = QStringLiteral("OK%1A%2").arg(i % 10).arg(QChar('A' + i % 26));
        k.rawLine = k.message = QStringLiteral("gm %1").arg(i);
        k.timestampUtc = QDateTime::currentDateTimeUtc().addSecs(i - 100);
        k.source = QStringLiteral("on4kst");
        controller.on4kstFeedModel().addCandidate(k);
    }
    auto* tabelle = fenster.findChild<QTableView*>(QLatin1String(ChatPanelWidget::kTableObjectName));
    QVERIFY(tabelle);
    QTRY_VERIFY_WITH_TIMEOUT(tabelle->model()->rowCount() >= 30, 5000);

    const auto ganzeZeilen = [tabelle] {
        const int letzte = tabelle->model()->rowCount() - 1;
        const int oben = tabelle->rowAt(0);
        return oben > 0 && tabelle->rowViewportPosition(oben) == 0
            && tabelle->rowViewportPosition(letzte) + tabelle->rowHeight(letzte)
                   <= tabelle->viewport()->height();
    };
    QTRY_VERIFY_WITH_TIMEOUT(ganzeZeilen(), 3000);
    const int ruhig = tabelle->height();

    fenster.statusBar()->showMessage(kLang + QStringLiteral(" ") + kLang);
    QTest::qWait(300);
    auto* zeile = fenster.findChild<MeldungsZeile*>();
    QVERIFY(zeile);
    QVERIFY(!zeile->meldung().isEmpty());
    const int mitMeldung = tabelle->height();
    QVERIFY2(ganzeZeilen(), "mit Meldung steht eine halbe Zeile da");

    fenster.statusBar()->clearMessage();
    QTest::qWait(300);
    QVERIFY2(ganzeZeilen(), "nach der Meldung steht eine halbe Zeile da");
    qInfo("Chat-Tabelle ruhig %d, mit Meldung %d, danach %d", ruhig, mitMeldung, tabelle->height());
}

QTEST_MAIN(TestMeldungen)
#include "test_meldungen.moc"
