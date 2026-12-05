// 2026-12-05: links der festen Anzeigen blieben bei 1100, 1250 und 1440
// Breite 2 px -- jede Meldung war unsichtbar. Das Feld, das sie aufnimmt,
// darf nie abschneiden und nie hinausragen:
//
//   * Jede Zeile passt in die Breite, und zusammen sind sie der ganze Text.
//   * Auch ein Pfad ohne Leerzeichen bricht um.
//   * Das Feld ist so hoch wie seine Zeilen.
//   * Der Ruhetext (Rufzeichen | Contest | QSOs) verdraengt keine Meldung.
//   * Fehler tragen einen Bernstein-Balken, Hinweise keinen.

#include <QtTest>

#include <QImage>

#include "ui/MeldungsZeile.h"
#include "ui/StyleKit.h"

using namespace Contestprogramm;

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

} // namespace

class TestMeldungen : public QObject {
    Q_OBJECT
private slots:
    void langeMeldungStehtGanzImFeld();
    void pfadOhneLeerzeichenRagtNichtHinaus();
    void ruhetextVerdraengtNieEineMeldung();
    void nurFehlerTragenDenBalken();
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

QTEST_MAIN(TestMeldungen)
#include "test_meldungen.moc"
