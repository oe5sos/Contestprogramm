// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Genauer eigener Standort (Martin, 2026-12-06): "durch eingabe des genauen
// spottes, ev. der ganz genauen koordinaten als option sollte der standort
// noch genauer dargestellt werden".
//
// Geprueft wird, in dieser Reihenfolge:
//   1. Locatoren mit 8 und 10 Stellen: Mitte, Umkehrung, Gueltigkeit --
//      und dass sich die bestehenden 4/6-Stellen-Funktionen NICHT bewegen.
//   2. Der Koordinaten-Parser: Dezimalgrad, Grad/Minuten/Sekunden,
//      Himmelsrichtungen, Paare, Fehler.
//   3. OwnPosition: ohne Option bitgleich wie bisher, mit Option exakt.
//   4. Einstellungen: Vorgabe AUS, speichern/laden, alte Datenbank.
//   5. Karte, Geofilter, Gelaende rechnen mit der exakten Position.
//   6. Die WERTUNG aendert sich nie: Punkte, EDI, Cabrillo, LogCheck mit
//      Option an = mit Option aus.
//   7. Der Einstellungsdialog: Koordinaten -> Locator, 8-stelliger Locator
//      -> Koordinaten, stiller Hinweis, Hoehe nur als Vorschlag.

#include "app/ContestSettings.h"
#include "core/GeoCoordinate.h"
#include "core/GeoFilter.h"
#include "core/Maidenhead.h"
#include "core/OwnPosition.h"
#include "core/SpotCandidate.h"
#include "core/terrain/SrtmTileLoader.h"
#include "core/terrain/TerrainDataManager.h"
#include "data/CabrilloExporter.h"
#include "data/ContestDatabase.h"
#include "data/ContestDefinition.h"
#include "data/ContestScoring.h"
#include "data/EdiExporter.h"
#include "data/LogCheck.h"
#include "data/QsoRecord.h"
#include "ui/MapWidget.h"
#include "ui/SettingsDialog.h"

#include <QCheckBox>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QtTest>

#include <cmath>

using namespace Contestprogramm;

namespace {

constexpr double kEps = 1e-9;

QVector<qint16> flatTile(qint16 elevationM)
{
    return QVector<qint16>(SrtmTileLoader::kSrtmSize * SrtmTileLoader::kSrtmSize, elevationM);
}

// Eine flache Kachel N47E013 (500 m) mit einer Mauer (3000 m) zwischen
// 47.9000 und 47.9058 Grad Nord, quer ueber die ganze Kachel. Zeile 0 ist
// der Nordrand (48 Grad), eine Zeile = 1/(kSrtmSize-1) Grad.
QVector<qint16> tileWithWall()
{
    QVector<qint16> samples = flatTile(500);
    const double perDegree = SrtmTileLoader::kSrtmSize - 1;
    const int firstRow = static_cast<int>(std::floor((48.0 - 47.9058) * perDegree));
    const int lastRow = static_cast<int>(std::ceil((48.0 - 47.9000) * perDegree));
    for (int row = firstRow; row <= lastRow; ++row) {
        for (int col = 0; col < SrtmTileLoader::kSrtmSize; ++col) {
            samples[row * SrtmTileLoader::kSrtmSize + col] = 3000;
        }
    }
    return samples;
}

ParsedCoordinate lat(const QString& text) { return parseCoordinate(text, CoordinateAxis::Latitude); }
ParsedCoordinate lon(const QString& text) { return parseCoordinate(text, CoordinateAxis::Longitude); }

QsoRecord qso(const QString& call, const QString& band, const QString& grid)
{
    QsoRecord r;
    r.callsign = call;
    r.band = band;
    r.mode = QStringLiteral("SSB");
    r.timestampUtc = QStringLiteral("2026-10-03T14:10:00Z");
    r.gridSquare = grid;
    r.serialSent = 1;
    r.serialRcvd = 7;
    r.rstSent = QStringLiteral("59");
    r.rstRcvd = QStringLiteral("59");
    r.contestId = QStringLiteral("IARU_R1_UHF");
    return r;
}

void typeInto(QLineEdit* edit, const QString& text)
{
    edit->clear();
    QTest::keyClicks(edit, text);
}

} // namespace

class TestGenauerStandort : public QObject
{
    Q_OBJECT

private slots:
    // 1. Erweiterte Locatoren
    void achtStelligerLocatorHatDieErwartereMitte();
    void zehnStelligerLocatorHatDieErwartereMitte();
    void sechsUndVierStellenBleibenBitgleich();
    void gueltigkeitVierSechsAchtZehn();
    void bisherigeFunktionenKuerzenWeiterAufSechsStellen();
    void umkehrungLiegtInderZelle();
    void locatorFromLatLonMitSechsStellenIstGridSquareFromLatLon();

    // 2. Koordinaten
    void dezimalgrad();
    void gradMinutenSekunden();
    void himmelsrichtungen();
    void grenzenUndFehler();
    void paare();
    void ausgabeformate();

    // 3. OwnPosition
    void ohneOptionBitgleichWieBisher();
    void mitOptionExakt();
    void unbrauchbareKoordinatenFallenZurueck();

    // 4. Einstellungen
    void einstellungenVorgabeAus();
    void einstellungenSpeichernUndLaden();
    void alteDatenbankOhneSchluesselBleibtAus();

    // 5. Verbraucher
    void geofilterRechnetVonDerExaktenPosition();
    void karteRichtungUndEntfernungExaktGegenFeldmitte();
    void gelaendeSiehtDenWirklichenStandort();

    // 6. Wertung
    void wertungUnveraendertMitOption();
    void exportUndLogCheckUnveraendertMitOption();

    // 7. Dialog
    void dialogVorgabeAusUndBitgleich();
    void dialogKoordinatenTragenDenLocatorEin();
    void dialogEinWeichenderLocatorIstNurEinHinweis();
    void dialogAchtStelligerLocatorWirdZurPosition();
    void dialogLaesstUnlesbarePositionNichtZu();
    void dialogHoeheNurAlsVorschlag();
    void dialogBild();
    void karteBild();
};

// ── 1. Erweiterte Locatoren ───────────────────────────────────────────────

void TestGenauerStandort::achtStelligerLocatorHatDieErwartereMitte()
{
    // JN67VV: Ecke (47.875, 13.75). "34": 3 * 30" Laenge, 4 * 15" Breite,
    // dann die halbe Zelle (15" / 7,5") dazu.
    double la = 0.0;
    double lo = 0.0;
    QVERIFY(calculateLatLonFromLocator(QStringLiteral("JN67VV34"), la, lo));
    QVERIFY2(std::fabs(la - (47.875 + 4 * 15.0 / 3600.0 + 7.5 / 3600.0)) < kEps, qPrintable(QString::number(la, 'f', 9)));
    QVERIFY2(std::fabs(lo - (13.75 + 3 * 30.0 / 3600.0 + 15.0 / 3600.0)) < kEps, qPrintable(QString::number(lo, 'f', 9)));
}

void TestGenauerStandort::zehnStelligerLocatorHatDieErwartereMitte()
{
    // "AA": die erste Unterzelle (1,25" x 0,625"), Mitte = halbe Zelle.
    double la = 0.0;
    double lo = 0.0;
    QVERIFY(calculateLatLonFromLocator(QStringLiteral("JN67VV34AA"), la, lo));
    QVERIFY(std::fabs(la - (47.875 + 4 * 15.0 / 3600.0 + 0.3125 / 3600.0)) < kEps);
    QVERIFY(std::fabs(lo - (13.75 + 3 * 30.0 / 3600.0 + 0.625 / 3600.0)) < kEps);
    // "XX" ist die letzte Unterzelle: 23 * Zelle + halbe Zelle.
    QVERIFY(calculateLatLonFromLocator(QStringLiteral("jn67vv34xx"), la, lo));
    QVERIFY(std::fabs(la - (47.875 + 4 * 15.0 / 3600.0 + (23 * 0.625 + 0.3125) / 3600.0)) < kEps);
    QVERIFY(std::fabs(lo - (13.75 + 3 * 30.0 / 3600.0 + (23 * 1.25 + 0.625) / 3600.0)) < kEps);
}

void TestGenauerStandort::sechsUndVierStellenBleibenBitgleich()
{
    for (const QString& grid : {QStringLiteral("JN67VV"), QStringLiteral("JN67"), QStringLiteral("IO91WM"),
                                QStringLiteral("FN31PR"), QStringLiteral("RE78IR"), QStringLiteral("AA00AA"),
                                QStringLiteral("RR99XX")}) {
        double la = 0.0, lo = 0.0, la2 = 0.0, lo2 = 0.0;
        QVERIFY(calculateLatLonFromLocator(grid, la, lo));
        calculateLatLonFromGridSquare(grid, la2, lo2);
        QCOMPARE(la, la2);   // bitgleich, kein "fast"
        QCOMPARE(lo, lo2);
    }
}

void TestGenauerStandort::gueltigkeitVierSechsAchtZehn()
{
    for (const char* ok : {"JN67", "JN67VV", "JN67VV34", "JN67VV34XK", "jn67vv34xk", " JN67VV34 ", "RR99XX99XX", "AA00AA00AA"}) {
        QVERIFY2(isValidExtendedLocator(QString::fromLatin1(ok)), ok);
    }
    for (const char* bad : {"", "JN", "JN6", "JN67V", "JN67VV3", "JN67VV345", "JN67VV34X", "JN67VV34XKA", "JN67VVAA",
                            "JN67VV3A", "JN67VV34Y1", "JN67VV34XY", "JN67VV34YA", "SN67VV34", "JN67YV34", "JN6AVV34"}) {
        QVERIFY2(!isValidExtendedLocator(QString::fromLatin1(bad)), bad);
    }
    double la = 1.0, lo = 2.0;
    QVERIFY(!calculateLatLonFromLocator(QStringLiteral("JN67VV3"), la, lo));
    QCOMPARE(la, 1.0);   // Ausgaben bei Fehler unveraendert
    QCOMPARE(lo, 2.0);
}

void TestGenauerStandort::bisherigeFunktionenKuerzenWeiterAufSechsStellen()
{
    // Die Wertung haengt daran: ein 8-stelliger Locator aus einer fremden
    // Logdatei bleibt fuer isValidGridSquare ungueltig und fuer
    // normalizedGridSquare ein Sechsstelliger. Das darf sich nie aendern.
    QVERIFY(!isValidGridSquare(QStringLiteral("JN67VV34")));
    QVERIFY(!isFullLocator(QStringLiteral("JN67VV34")));
    QCOMPARE(normalizedGridSquare(QStringLiteral("jn67vv34")).value_or(QString()), QStringLiteral("JN67VV"));
    QCOMPARE(normalizedGridSquare(QStringLiteral("JN67VV34XK")).value_or(QString()), QStringLiteral("JN67VV"));
    // calculateLatLonFromGridSquare liest bei 8 Zeichen weiter nur die ersten sechs.
    double a = 0, b = 0, c = 0, d = 0;
    calculateLatLonFromGridSquare(QStringLiteral("JN67VV34"), a, b);
    calculateLatLonFromGridSquare(QStringLiteral("JN67VV"), c, d);
    QCOMPARE(a, c);
    QCOMPARE(b, d);
}

void TestGenauerStandort::umkehrungLiegtInderZelle()
{
    // Gitter ueber Mitteleuropa, kleine Schritte, auch auf Zellgrenzen.
    for (double la = 47.0; la < 48.01; la += 0.0371) {
        for (double lo = 13.0; lo < 14.01; lo += 0.0413) {
            const QString l10 = locatorFromLatLon(la, lo, 10);
            const QString l8 = locatorFromLatLon(la, lo, 8);
            QVERIFY2(isValidExtendedLocator(l10), qPrintable(l10));
            QCOMPARE(l10.left(8), l8);
            QCOMPARE(l10.left(6), gridSquareFromLatLon(la, lo));
            double cLa = 0, cLo = 0;
            QVERIFY(calculateLatLonFromLocator(l10, cLa, cLo));
            QVERIFY2(std::fabs(cLa - la) <= 0.3125 / 3600.0 + 1e-9, qPrintable(l10));
            QVERIFY2(std::fabs(cLo - lo) <= 0.625 / 3600.0 + 1e-9, qPrintable(l10));
            QVERIFY(calculateLatLonFromLocator(l8, cLa, cLo));
            QVERIFY2(std::fabs(cLa - la) <= 7.5 / 3600.0 + 1e-9, qPrintable(l8));
            QVERIFY2(std::fabs(cLo - lo) <= 15.0 / 3600.0 + 1e-9, qPrintable(l8));
        }
    }
    // Die Ecken der Welt kippen nicht aus dem Wertebereich.
    for (const auto& corner : {std::pair{-90.0, -180.0}, std::pair{90.0, 180.0}, std::pair{-90.0, 179.9999999},
                               std::pair{89.9999999, -180.0}, std::pair{0.0, 0.0}}) {
        QVERIFY(isValidExtendedLocator(locatorFromLatLon(corner.first, corner.second, 10)));
    }
}

void TestGenauerStandort::locatorFromLatLonMitSechsStellenIstGridSquareFromLatLon()
{
    QCOMPARE(locatorFromLatLon(47.89375, 13.7791667, 6), gridSquareFromLatLon(47.89375, 13.7791667));
    QCOMPARE(locatorFromLatLon(47.89375, 13.7791667, 4), QStringLiteral("JN67"));
    QCOMPARE(locatorFromLatLon(47.89375, 13.7791667, 8), QStringLiteral("JN67VV34"));
    QCOMPARE(locatorFromLatLon(47.89375, 13.7791667, 10).left(8), QStringLiteral("JN67VV34"));
}

// ── 2. Koordinaten ────────────────────────────────────────────────────────

void TestGenauerStandort::dezimalgrad()
{
    QVERIFY(lat(QStringLiteral("47.875")).ok);
    QCOMPARE(lat(QStringLiteral("47.875")).degrees, 47.875);
    QCOMPARE(lat(QStringLiteral("47,875")).degrees, 47.875);       // Dezimalkomma
    QCOMPARE(lat(QStringLiteral("  47.875  ")).degrees, 47.875);
    QCOMPARE(lat(QStringLiteral("+47.875")).degrees, 47.875);
    QCOMPARE(lat(QStringLiteral("-47.875")).degrees, -47.875);
    QCOMPARE(lat(QStringLiteral("−47.875")).degrees, -47.875);     // typografisches Minus
    QCOMPARE(lon(QStringLiteral("13.9364")).degrees, 13.9364);
    QCOMPARE(lon(QStringLiteral("-13.9364")).degrees, -13.9364);
    QCOMPARE(lat(QStringLiteral("47")).degrees, 47.0);
    QCOMPARE(lat(QStringLiteral("0")).degrees, 0.0);
    QVERIFY(!std::signbit(lat(QStringLiteral("-0")).degrees));     // kein "-0"
}

void TestGenauerStandort::gradMinutenSekunden()
{
    const double expected = 47.0 + 52.0 / 60.0 + 30.0 / 3600.0;   // 47.875
    for (const char* text : {"47°52'30\"N", "47 52 30 N", "47°52'30\"", "47:52:30", "47 52 30", "N 47°52'30\"",
                             "47° 52' 30\" N", "47°52′30″N", "47º52'30''N", "n47 52 30"}) {
        const ParsedCoordinate p = lat(QString::fromUtf8(text));
        QVERIFY2(p.ok, text);
        QVERIFY2(std::fabs(p.degrees - expected) < 1e-12, text);
    }
    // Grad und Dezimalminuten.
    QVERIFY(std::fabs(lat(QStringLiteral("47°52.5'N")).degrees - 47.875) < 1e-12);
    QVERIFY(std::fabs(lat(QStringLiteral("47 52.5")).degrees - 47.875) < 1e-12);
    // Sekunden mit Bruchteil.
    QVERIFY(std::fabs(lat(QStringLiteral("47°52'30.5\"N")).degrees - (47.875 + 0.5 / 3600.0)) < 1e-12);
    // Laenge.
    QVERIFY(std::fabs(lon(QStringLiteral("13°56'11\"E")).degrees - (13.0 + 56.0 / 60.0 + 11.0 / 3600.0)) < 1e-12);
    // Minus vor Grad/Minuten/Sekunden gilt fuer das Ganze.
    QVERIFY(std::fabs(lat(QStringLiteral("-47°52'30\"")).degrees + 47.875) < 1e-12);
}

void TestGenauerStandort::himmelsrichtungen()
{
    QCOMPARE(lat(QStringLiteral("47.875 N")).degrees, 47.875);
    QCOMPARE(lat(QStringLiteral("N 47.875")).degrees, 47.875);
    QCOMPARE(lat(QStringLiteral("n47.875")).degrees, 47.875);
    QCOMPARE(lat(QStringLiteral("47.875 S")).degrees, -47.875);
    QCOMPARE(lat(QStringLiteral("S47.875")).degrees, -47.875);
    QCOMPARE(lon(QStringLiteral("13.9364 E")).degrees, 13.9364);
    QCOMPARE(lon(QStringLiteral("13.9364 O")).degrees, 13.9364);    // deutsch: Ost
    QCOMPARE(lon(QStringLiteral("E13.9364")).degrees, 13.9364);
    QCOMPARE(lon(QStringLiteral("13.9364 W")).degrees, -13.9364);
    QCOMPARE(lon(QStringLiteral("w 13.9364")).degrees, -13.9364);
    QVERIFY(!lat(QStringLiteral("47.875 E")).ok);                   // falsche Achse
    QVERIFY(!lat(QStringLiteral("47.875 W")).ok);
    QVERIFY(!lon(QStringLiteral("13.9 N")).ok);
    QVERIFY(!lon(QStringLiteral("13.9 S")).ok);
    QVERIFY(!lat(QStringLiteral("-47.875 S")).ok);                  // Minus UND Richtung
    QVERIFY(!lat(QStringLiteral("N 47.875 S")).ok);
}

void TestGenauerStandort::grenzenUndFehler()
{
    QCOMPARE(lat(QStringLiteral("90")).degrees, 90.0);
    QCOMPARE(lat(QStringLiteral("-90")).degrees, -90.0);
    QCOMPARE(lon(QStringLiteral("180")).degrees, 180.0);
    QCOMPARE(lon(QStringLiteral("-180")).degrees, -180.0);
    QVERIFY(lat(QStringLiteral("90")).ok);
    QVERIFY(!lat(QStringLiteral("90.0001")).ok);
    QVERIFY(!lat(QStringLiteral("-91")).ok);
    QVERIFY(!lat(QStringLiteral("90°0'1\"N")).ok);
    QVERIFY(!lon(QStringLiteral("180.0001")).ok);
    QVERIFY(!lon(QStringLiteral("-181")).ok);
    QVERIFY(!lon(QStringLiteral("200")).ok);
    QVERIFY(lat(QStringLiteral("91")).error.contains(QStringLiteral("zwischen")));

    for (const char* bad : {"", "   ", "abc", "47.875.3", "47..8", "--47", "47 N 3", "47,5,3", "47°60'0\"N",
                            "47 52 60", "47.5°52'", "47 52.5 30", "°", "N", "47/52", "47.8x", "1e2"}) {
        QVERIFY2(!lat(QString::fromUtf8(bad)).ok, bad);
    }
    QVERIFY(lat(QString()).error.contains(QStringLiteral("fehlt")));
    QVERIFY(lon(QString()).error.contains(QStringLiteral("fehlt")));
    QVERIFY(!lat(QStringLiteral("abc")).error.isEmpty());
    QVERIFY(lat(QStringLiteral("47°60'0\"N")).error.contains(QStringLiteral("Minuten")));
}

void TestGenauerStandort::paare()
{
    const auto check = [](const char* text, double expectLat, double expectLon) {
        const auto pair = parseCoordinatePair(QString::fromUtf8(text));
        QVERIFY2(pair.has_value(), text);
        QVERIFY2(std::fabs(pair->first - expectLat) < 1e-9, text);
        QVERIFY2(std::fabs(pair->second - expectLon) < 1e-9, text);
    };
    check("47.8203, 13.9364", 47.8203, 13.9364);                // Google/Apple Maps
    check("47.8203,13.9364", 47.8203, 13.9364);
    check("47,8203; 13,9364", 47.8203, 13.9364);                // Dezimalkomma, Strichpunkt
    check("47,8203, 13,9364", 47.8203, 13.9364);
    check("47.875 13.936", 47.875, 13.936);
    check("-33.9 -58.4", -33.9, -58.4);
    check("47°52'30\"N 13°56'11\"E", 47.875, 13.0 + 56.0 / 60.0 + 11.0 / 3600.0);
    check("N47.875 E13.9", 47.875, 13.9);
    check("47.875 N, 13.9 E", 47.875, 13.9);
    check("47 52 30 N 13 56 11 E", 47.875, 13.0 + 56.0 / 60.0 + 11.0 / 3600.0);
    check("47, 13", 47.0, 13.0);

    // Kein Paar -- und vor allem: "47 52.5" ist Grad und Minuten EINER Breite,
    // nicht Breite 47 und Laenge 52,5 (beim Tippen wuerde sonst das zweite
    // Feld ueberschrieben).
    QVERIFY(!parseCoordinatePair(QStringLiteral("47 52.5")).has_value());
    QVERIFY(!parseCoordinatePair(QStringLiteral("47.875")).has_value());
    QVERIFY(!parseCoordinatePair(QStringLiteral("47 52 30")).has_value());
    QVERIFY(!parseCoordinatePair(QStringLiteral("47°52'30\"N")).has_value());
    QVERIFY(!parseCoordinatePair(QStringLiteral("47, ")).has_value());   // halb getippt
    QVERIFY(!parseCoordinatePair(QStringLiteral("")).has_value());
    QVERIFY(!parseCoordinatePair(QStringLiteral("abc, def")).has_value());
    QVERIFY(!parseCoordinatePair(QStringLiteral("95.0, 13.9")).has_value());   // Breite ausser Bereich
    QVERIFY(!parseCoordinatePair(QStringLiteral("47.0, 213.9")).has_value());
}

void TestGenauerStandort::ausgabeformate()
{
    QCOMPARE(formatDecimalDegrees(47.8, 6), QStringLiteral("47.800000"));
    QCOMPARE(formatDecimalDegrees(-13.936389, 6), QStringLiteral("-13.936389"));
    QCOMPARE(formatDegMinSec(47.875, CoordinateAxis::Latitude), QStringLiteral("47°52'30.0\"N"));
    QCOMPARE(formatDegMinSec(-47.875, CoordinateAxis::Latitude), QStringLiteral("47°52'30.0\"S"));
    QCOMPARE(formatDegMinSec(13.0 + 56.0 / 60.0 + 11.0 / 3600.0, CoordinateAxis::Longitude), QStringLiteral("13°56'11.0\"E"));
    QCOMPARE(formatDegMinSec(-13.5, CoordinateAxis::Longitude), QStringLiteral("13°30'0.0\"W"));
    // Aufrunden ueber die Minutengrenze: nie "59'60.0".
    QCOMPARE(formatDegMinSec(47.99999999, CoordinateAxis::Latitude), QStringLiteral("48°0'0.0\"N"));
    // Hin und zurueck.
    for (double v : {47.815814, -13.721506, 0.5, 89.99999}) {
        const ParsedCoordinate back = lat(formatDegMinSec(v, CoordinateAxis::Latitude, 3));
        QVERIFY(back.ok);
        QVERIFY(std::fabs(back.degrees - v) < 0.5 / 3600.0 / 1000.0 + 1e-12);
        QCOMPARE(lat(formatDecimalDegrees(v, 6)).degrees, std::round(v * 1e6) / 1e6);
    }
}

// ── 3. OwnPosition ────────────────────────────────────────────────────────

void TestGenauerStandort::ohneOptionBitgleichWieBisher()
{
    const QStringList grids = {QStringLiteral("JN67VV"), QStringLiteral("JN67"), QStringLiteral("IO91WM"),
                               QStringLiteral("FN31PR"), QStringLiteral("JN88TC"), QStringLiteral("JN67VW"),
                               QStringLiteral("JM66XX"), QStringLiteral("KO02AA")};
    for (const QString& own : grids) {
        // Option aus -- und selbst mit Koordinaten daneben bleibt es bitgleich.
        for (const OwnPosition& pos : {OwnPosition(own, false, 0.0, 0.0), OwnPosition(own, false, 47.9, 13.8)}) {
            QVERIFY(!pos.isExact());
            QCOMPARE(pos.grid(), own);
            double la = 0, lo = 0, la2 = 0, lo2 = 0;
            QVERIFY(pos.latLon(la, lo));
            calculateLatLonFromGridSquare(own, la2, lo2);
            QCOMPARE(la, la2);
            QCOMPARE(lo, lo2);
            for (const QString& other : grids) {
                QCOMPARE(pos.bearingTo(other), calculateBearingInDegrees(own, other));
                QCOMPARE(pos.distanceKmTo(other), calculateDistanceKm(own, other));
            }
        }
    }
}

void TestGenauerStandort::mitOptionExakt()
{
    // Knapp 3 km oestlich der Feldmitte von JN67VV (47.8958, 13.7917), noch im
    // selben Feld. Die Station im Feld darueber liegt von der Mitte aus genau
    // im Norden, vom wirklichen Standort aus im Nordwesten.
    const double exactLat = 47.9000;
    const double exactLon = 13.8300;
    const OwnPosition pos(QStringLiteral("JN67VV"), true, exactLat, exactLon);
    QVERIFY(pos.isExact());
    QVERIFY(pos.isValid());
    double la = 0, lo = 0;
    QVERIFY(pos.latLon(la, lo));
    QCOMPARE(la, exactLat);
    QCOMPARE(lo, exactLon);

    const QString near = QStringLiteral("JN67VW");   // Nachbarfeld im Norden, wenige km
    double nLa = 0, nLo = 0;
    calculateLatLonFromGridSquare(near, nLa, nLo);
    QCOMPARE(pos.bearingTo(near), calculateBearingInDegreesBetween(exactLat, exactLon, nLa, nLo));
    QCOMPARE(pos.distanceKmTo(near), calculateDistanceKmBetween(exactLat, exactLon, nLa, nLo));
    // Der Unterschied zur Feldmitte ist bei einer nahen Station gross -- das
    // ist der ganze Zweck.
    const double centre = calculateBearingInDegrees(QStringLiteral("JN67VV"), near);
    QVERIFY2(std::fabs(pos.bearingTo(near) - centre) > 5.0,
             qPrintable(QStringLiteral("exakt %1 gegen Feldmitte %2").arg(pos.bearingTo(near)).arg(centre)));

    // Ohne gueltigen Locator nichts: die Option aendert das nicht still.
    const OwnPosition noGrid(QString(), true, exactLat, exactLon);
    QVERIFY(!noGrid.isValid());
    double x = 5, y = 6;
    QVERIFY(!noGrid.latLon(x, y));
    QCOMPARE(x, 5.0);

    QVERIFY(pos == OwnPosition(QStringLiteral("JN67VV"), true, exactLat, exactLon));
    QVERIFY(pos != OwnPosition(QStringLiteral("JN67VV"), false, exactLat, exactLon));
    QVERIFY(pos != OwnPosition(QStringLiteral("JN67VV"), true, exactLat + 1e-6, exactLon));
}

void TestGenauerStandort::unbrauchbareKoordinatenFallenZurueck()
{
    const QString grid = QStringLiteral("JN67VV");
    for (const auto& c : {std::pair{0.0, 0.0},            // "nicht gesetzt"
                          std::pair{91.0, 13.8}, std::pair{-91.0, 13.8}, std::pair{47.9, 181.0},
                          std::pair{47.9, -181.0}, std::pair{std::nan(""), 13.8}, std::pair{47.9, std::nan("")},
                          std::pair{HUGE_VAL, 13.8}}) {
        const OwnPosition pos(grid, true, c.first, c.second);
        QVERIFY2(!pos.isExact(), qPrintable(QStringLiteral("%1/%2").arg(c.first).arg(c.second)));
        double la = 0, lo = 0, la2 = 0, lo2 = 0;
        QVERIFY(pos.latLon(la, lo));
        calculateLatLonFromGridSquare(grid, la2, lo2);
        QCOMPARE(la, la2);
        QCOMPARE(lo, lo2);
    }
    // Nur ein Wert null ist in Ordnung (Aequator, Nullmeridian).
    QVERIFY(OwnPosition(grid, true, 0.0, 13.8).isExact());
    QVERIFY(OwnPosition(grid, true, 47.9, 0.0).isExact());
    QVERIFY(isUsableExactPosition(-90.0, -180.0));
    QVERIFY(!isUsableExactPosition(0.0, 0.0));
}

// ── 4. Einstellungen ──────────────────────────────────────────────────────

void TestGenauerStandort::einstellungenVorgabeAus()
{
    const ContestSettings settings;
    QVERIFY(!settings.useExactOwnLocation);
    QCOMPARE(settings.ownExactLatitude, 0.0);
    QCOMPARE(settings.ownExactLongitude, 0.0);
    QVERIFY(!settings.ownPosition().isExact());

    // Auch eingeschaltet, aber ohne Koordinaten: Feldmitte.
    ContestSettings on;
    on.ownGrid = QStringLiteral("JN67VV");
    on.useExactOwnLocation = true;
    QVERIFY(!on.ownPosition().isExact());
    on.ownExactLatitude = 47.9;
    on.ownExactLongitude = 13.8;
    QVERIFY(on.ownPosition().isExact());
    on.useExactOwnLocation = false;
    QVERIFY(!on.ownPosition().isExact());
}

void TestGenauerStandort::einstellungenSpeichernUndLaden()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    ContestDatabase db;
    QVERIFY(db.open(dir.filePath(QStringLiteral("standort.sqlite")), QStringLiteral("genauer_standort")));

    ContestSettings settings;
    settings.ownGrid = QStringLiteral("JN67VV");
    settings.ownElevationM = 480.0;
    settings.antennaHeightM = 12.0;
    settings.useExactOwnLocation = true;
    settings.ownExactLatitude = 47.815814;
    settings.ownExactLongitude = -13.721506;   // auch negative Werte
    settings.saveTo(db);

    // Die Schluessel, die MainWindow, Startcheck und Contestwahl schon lasen.
    QCOMPARE(db.settingValue(QStringLiteral("use_exact_own_location")), QStringLiteral("1"));
    QCOMPARE(db.settingValue(QStringLiteral("own_exact_latitude")), QStringLiteral("47.815814"));
    QCOMPARE(db.settingValue(QStringLiteral("own_exact_longitude")), QStringLiteral("-13.721506"));

    ContestSettings loaded;
    loaded.loadFrom(db);
    QVERIFY(loaded.useExactOwnLocation);
    QCOMPARE(loaded.ownExactLatitude, 47.815814);     // sechs Nachkommastellen bleiben erhalten
    QCOMPARE(loaded.ownExactLongitude, -13.721506);
    QCOMPARE(loaded.ownGrid, QStringLiteral("JN67VV"));
    QCOMPARE(loaded.ownElevationM, 480.0);
    QCOMPARE(loaded.antennaHeightM, 12.0);
    QVERIFY(loaded.ownPosition().isExact());

    // Wieder ausschalten: bleibt aus, Koordinaten bleiben stehen.
    loaded.useExactOwnLocation = false;
    loaded.saveTo(db);
    ContestSettings again;
    again.loadFrom(db);
    QVERIFY(!again.useExactOwnLocation);
    QCOMPARE(again.ownExactLatitude, 47.815814);
    QCOMPARE(db.settingValue(QStringLiteral("use_exact_own_location")), QStringLiteral("0"));
}

void TestGenauerStandort::alteDatenbankOhneSchluesselBleibtAus()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    ContestDatabase db;
    QVERIFY(db.open(dir.filePath(QStringLiteral("alt.sqlite")), QStringLiteral("genauer_standort_alt")));
    // Eine Datenbank von vor dieser Fassung: nur der Locator ist da.
    db.setSettingValue(QStringLiteral("own_grid"), QStringLiteral("JN67VV"));

    ContestSettings loaded;
    loaded.loadFrom(db);
    QCOMPARE(loaded.ownGrid, QStringLiteral("JN67VV"));
    QVERIFY(!loaded.useExactOwnLocation);
    QCOMPARE(loaded.ownExactLatitude, 0.0);
    QCOMPARE(loaded.ownExactLongitude, 0.0);
    QVERIFY(!loaded.ownPosition().isExact());

    // Muell im Schalter: bleibt aus.
    db.setSettingValue(QStringLiteral("use_exact_own_location"), QStringLiteral("vielleicht"));
    ContestSettings garbage;
    garbage.loadFrom(db);
    QVERIFY(!garbage.useExactOwnLocation);
}

// ── 5. Verbraucher ────────────────────────────────────────────────────────

void TestGenauerStandort::geofilterRechnetVonDerExaktenPosition()
{
    SpotCandidate candidate;
    candidate.callsign = QStringLiteral("OE3XYZ");
    candidate.grid = QStringLiteral("JN67WW");

    // Ohne Option: Feldmitte, bitgleich setOwnGrid.
    GeoFilter plain;
    plain.setOwnGrid(QStringLiteral("JN67VV"));
    GeoFilter off;
    off.setOwnPosition(OwnPosition(QStringLiteral("JN67VV"), false, 47.9150, 13.8300));
    const GeoFilter::Result a = plain.classify(candidate);
    const GeoFilter::Result b = off.classify(candidate);
    QVERIFY(a.distanceKnown);
    QCOMPARE(b.distanceKm, a.distanceKm);
    QCOMPARE(b.bearingDeg, a.bearingDeg);
    QCOMPARE(off.ownGrid(), QStringLiteral("JN67VV"));

    // Mit Option: von dort aus. Der Radius liegt zwischen den beiden Entfernungen.
    GeoFilter exact;
    exact.setOwnPosition(OwnPosition(QStringLiteral("JN67VV"), true, 47.9150, 13.8300));
    const GeoFilter::Result c = exact.classify(candidate);
    QVERIFY(c.distanceKm < a.distanceKm - 1.0);
    const double between = (a.distanceKm + c.distanceKm) / 2.0;
    plain.setRadiusKm(between);
    exact.setRadiusKm(between);
    QVERIFY(!plain.classify(candidate).inRange);   // von der Feldmitte: zu weit
    QVERIFY(exact.classify(candidate).inRange);    // vom wirklichen Standort: noch drin
}

void TestGenauerStandort::karteRichtungUndEntfernungExaktGegenFeldmitte()
{
    MapWidget widget;
    widget.resize(900, 700);
    widget.setVisibleRangeKm(50.0);
    MapWidget::Station near;
    near.callsign = QStringLiteral("OE3XYZ");
    near.grid = QStringLiteral("JN67VW");
    widget.setStations({near});
    const QRectF area = widget.scopeRect();

    // Nur der Locator (der alte Weg): Feldmitte, bitgleich.
    widget.setOwnGrid(QStringLiteral("JN67VV"));
    QVector<MapWidget::Plotted> plotted = widget.plotStations(area);
    QCOMPARE(plotted.size(), 1);
    const double centreBearing = plotted.first().bearingDeg;
    const double centreKm = plotted.first().distanceKm;
    QCOMPARE(centreBearing, calculateBearingInDegrees(QStringLiteral("JN67VV"), near.grid));
    QCOMPARE(centreKm, calculateDistanceKm(QStringLiteral("JN67VV"), near.grid));
    const QPointF centrePoint = plotted.first().point;

    // Position gesetzt, Option aus: unveraendert.
    widget.setOwnPosition(OwnPosition(QStringLiteral("JN67VV"), false, 47.9000, 13.8300));
    plotted = widget.plotStations(area);
    QCOMPARE(plotted.first().bearingDeg, centreBearing);
    QCOMPARE(plotted.first().distanceKm, centreKm);
    QCOMPARE(plotted.first().point, centrePoint);

    // Option an: von dort. Der Locator (Gueltigkeit, Wertung) bleibt.
    widget.setOwnPosition(OwnPosition(QStringLiteral("JN67VV"), true, 47.9000, 13.8300));
    QCOMPARE(widget.ownGrid(), QStringLiteral("JN67VV"));
    plotted = widget.plotStations(area);
    double nLa = 0, nLo = 0;
    calculateLatLonFromGridSquare(near.grid, nLa, nLo);
    QCOMPARE(plotted.first().bearingDeg, calculateBearingInDegreesBetween(47.9000, 13.8300, nLa, nLo));
    QCOMPARE(plotted.first().distanceKm, calculateDistanceKmBetween(47.9000, 13.8300, nLa, nLo));
    QVERIFY(std::fabs(plotted.first().bearingDeg - centreBearing) > 5.0);
    QVERIFY(plotted.first().point != centrePoint);

    // Zurueck auf den Locator allein: wieder bitgleich die Feldmitte.
    widget.setOwnGrid(QStringLiteral("JN67VV"));
    plotted = widget.plotStations(area);
    QCOMPARE(plotted.first().bearingDeg, centreBearing);
    QCOMPARE(plotted.first().distanceKm, centreKm);

    // Und es laesst sich zeichnen.
    widget.setOwnPosition(OwnPosition(QStringLiteral("JN67VV"), true, 47.9000, 13.8300));
    QVERIFY(!widget.grab().isNull());
}

void TestGenauerStandort::gelaendeSiehtDenWirklichenStandort()
{
    // Feldmitte von JN67VV (47.8958 N): zwischen ihr und JN67VW (47.9375 N)
    // steht die Mauer (47.9000-47.9058). Ein Standort NORDLICH der Mauer
    // (47.9150) sieht JN67VW ungehindert -- derselbe Locator, anderer Berg.
    TerrainDataManager manager;
    manager.tileLoaderForTest().injectTileForTest(QStringLiteral("N47E013"), tileWithWall());
    const QString other = QStringLiteral("JN67VW");

    manager.setOwnStation(QStringLiteral("JN67VV"), 500.0, 60.0);
    QCOMPARE(manager.classification(other, 144.0, 500.0, 60.0), LineOfSightClass::Blocked);

    manager.setOwnStation(OwnPosition(QStringLiteral("JN67VV"), true, 47.9150, 13.7917), 500.0, 60.0);
    QCOMPARE(manager.classification(other, 144.0, 500.0, 60.0), LineOfSightClass::Clear);

    // Option aus (Position da, aber nicht eingeschaltet): wieder die Feldmitte.
    manager.setOwnStation(OwnPosition(QStringLiteral("JN67VV"), false, 47.9150, 13.7917), 500.0, 60.0);
    QCOMPARE(manager.classification(other, 144.0, 500.0, 60.0), LineOfSightClass::Blocked);
}

// ── 6. Wertung ────────────────────────────────────────────────────────────

void TestGenauerStandort::wertungUnveraendertMitOption()
{
    const QString own = QStringLiteral("JN67UT");
    QVector<QsoRecord> log;
    int id = 1;
    for (const char* g : {"JN58SD", "JN88TC", "JN67VW", "JN67UT", "IO91WM", "JO30QV", "JN77AA"}) {
        QsoRecord r = qso(QStringLiteral("DL%1ABC").arg(id), QStringLiteral("432"), QString::fromLatin1(g));
        r.id = id++;
        r.distanceKm = iaruQrbKm(own, r.gridSquare);
        log.append(r);
    }

    ContestSettings off;
    off.ownCallsign = QStringLiteral("OE5SOS");
    off.ownGrid = own;
    ContestSettings on = off;
    on.useExactOwnLocation = true;
    on.ownExactLatitude = 47.8300;     // irgendwo im Feld, weit von der Mitte
    on.ownExactLongitude = 13.5200;
    QVERIFY(on.ownPosition().isExact());
    // Die Option fasst den Locator nicht an.
    QCOMPARE(on.ownGrid, off.ownGrid);

    const QStringList bands{QStringLiteral("432")};
    const ContestScore a = computeContestScore(log, off.ownGrid, bands);
    const ContestScore b = computeContestScore(log, on.ownGrid, bands);
    QCOMPARE(b.points, a.points);
    QCOMPARE(b.validQsos, a.validQsos);
    QCOMPARE(b.odxKm, a.odxKm);
    QVERIFY(a.points > 0);
    for (const QsoRecord& r : std::as_const(log)) {
        QCOMPARE(qsoDistancePoints(r, on.ownGrid), qsoDistancePoints(r, off.ownGrid));
        QCOMPARE(qsoDistanceKm(r, on.ownGrid), qsoDistanceKm(r, off.ownGrid));
        QCOMPARE(qsoPoints(r, on.ownGrid, QStringLiteral("distance_km")), qsoPoints(r, off.ownGrid, QStringLiteral("distance_km")));
        // Die Wertungsentfernung ist die Locator-Entfernung -- nicht die der Position.
        QCOMPARE(iaruQrbKm(on.ownGrid, r.gridSquare), iaruQrbKm(off.ownGrid, r.gridSquare));
    }
    // ... waehrend die Anzeige-Entfernung der exakten Position wirklich anders ist.
    QVERIFY(std::fabs(on.ownPosition().distanceKmTo(QStringLiteral("JN67VW"))
                      - off.ownPosition().distanceKmTo(QStringLiteral("JN67VW"))) > 1.0);

    // Die Datenbank: Entfernungen neu rechnen (anderer Locator ist der einzige
    // Anlass) -- mit Option an wie aus, und der Schalter allein loest es nicht aus.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    ContestDatabase db;
    QVERIFY(db.open(dir.filePath(QStringLiteral("wertung.sqlite")), QStringLiteral("genauer_standort_wertung")));
    for (const QsoRecord& r : std::as_const(log)) {
        QsoRecord copy = r;
        copy.id = 0;
        QVERIFY(db.insertQso(copy));
    }
    const QVector<QsoRecord> before = db.qsosForContest(QStringLiteral("IARU_R1_UHF"));
    QCOMPARE(db.recomputeDistances(QStringLiteral("IARU_R1_UHF"), on.ownGrid), log.size());
    const QVector<QsoRecord> after = db.qsosForContest(QStringLiteral("IARU_R1_UHF"));
    QCOMPARE(after.size(), before.size());
    for (int i = 0; i < after.size(); ++i) {
        QVERIFY(after.at(i).distanceKm.has_value());
        QVERIFY(std::fabs(*after.at(i).distanceKm - iaruQrbKm(own, after.at(i).gridSquare)) < 1e-9);
    }
}

void TestGenauerStandort::exportUndLogCheckUnveraendertMitOption()
{
    QString error;
    const ContestDefinition def = ContestDefinition::loadFromFile(
        QString::fromUtf8(CP_SOURCE_DIR "/resources/contest_definitions/iaru_r1_uhf.json"), &error);
    QVERIFY2(def.isValid(), qPrintable(error));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    ContestDatabase db;
    QVERIFY(db.open(dir.filePath(QStringLiteral("export.sqlite")), QStringLiteral("genauer_standort_export")));
    const QString own = QStringLiteral("JN67UT");
    for (const char* g : {"JN58SD", "JN88TC", "JN67VW"}) {
        QsoRecord r = qso(QStringLiteral("DL1%1").arg(QString::fromLatin1(g).left(2)), QStringLiteral("432"),
                          QString::fromLatin1(g));
        r.distanceKm = iaruQrbKm(own, r.gridSquare);
        QVERIFY(db.insertQso(r));
    }

    ContestSettings off;
    off.ownCallsign = QStringLiteral("OE5SOS");
    off.ownGrid = own;
    off.activeContestId = QStringLiteral("IARU_R1_UHF");
    off.ownElevationM = 480.0;
    off.antennaHeightM = 12.0;
    ContestSettings on = off;
    on.useExactOwnLocation = true;
    on.ownExactLatitude = 47.8300;
    on.ownExactLongitude = 13.5200;

    // EDI: Datei fuer Datei dieselben Bytes.
    EdiStationInfo station;
    const EdiExporter exporter(db);
    QCOMPARE(exporter.exportBand(off.activeContestId, QStringLiteral("432"), def, on, station),
             exporter.exportBand(off.activeContestId, QStringLiteral("432"), def, off, station));

    // Cabrillo ebenso.
    const CabrilloExporter cabrillo(db);
    QCOMPARE(cabrillo.exportContest(off.activeContestId, def, on),
             cabrillo.exportContest(off.activeContestId, def, off));

    // LogCheck: der Kontext kennt nur den Locator.
    LogCheckContext context;
    context.ownCallsign = off.ownCallsign;
    context.ownGrid = on.ownGrid;
    context.bands = {QStringLiteral("432")};
    LogCheckContext contextOff = context;
    contextOff.ownGrid = off.ownGrid;
    const QVector<QsoRecord> log = db.qsosForContest(off.activeContestId);
    QCOMPARE(checkLog(log, context).issues.size(), checkLog(log, contextOff).issues.size());
}

// ── 7. Dialog ─────────────────────────────────────────────────────────────

void TestGenauerStandort::dialogVorgabeAusUndBitgleich()
{
    ContestSettings initial;
    initial.ownCallsign = QStringLiteral("OE5SOS");
    initial.ownGrid = QStringLiteral("JN67VV");
    initial.ownElevationM = 480.0;
    initial.antennaHeightM = 12.0;
    SettingsDialog dialog(initial, {});

    auto* check = dialog.findChild<QCheckBox*>(QStringLiteral("exactPositionCheck"));
    auto* latEdit = dialog.findChild<QLineEdit*>(QStringLiteral("exactLatEdit"));
    auto* lonEdit = dialog.findChild<QLineEdit*>(QStringLiteral("exactLonEdit"));
    QVERIFY(check && latEdit && lonEdit);
    QVERIFY(!check->isChecked());
    QVERIFY(!latEdit->isEnabled());
    QVERIFY(!lonEdit->isEnabled());
    QVERIFY(latEdit->text().isEmpty());

    const ContestSettings result = dialog.settings();
    QCOMPARE(result.ownGrid, QStringLiteral("JN67VV"));
    QCOMPARE(result.ownElevationM, 480.0);
    QCOMPARE(result.antennaHeightM, 12.0);
    QVERIFY(!result.useExactOwnLocation);
    QCOMPARE(result.ownExactLatitude, 0.0);
    QCOMPARE(result.ownExactLongitude, 0.0);
    QVERIFY(!result.ownPosition().isExact());

    // Eine gespeicherte Position wird angezeigt, bleibt aber ausgeschaltet.
    ContestSettings saved = initial;
    saved.ownExactLatitude = 47.815814;
    saved.ownExactLongitude = 13.721506;
    SettingsDialog second(saved, {});
    QCOMPARE(second.findChild<QLineEdit*>(QStringLiteral("exactLatEdit"))->text(), QStringLiteral("47.815814"));
    QVERIFY(!second.findChild<QCheckBox*>(QStringLiteral("exactPositionCheck"))->isChecked());
    QVERIFY(!second.settings().useExactOwnLocation);
    QCOMPARE(second.settings().ownExactLatitude, 47.815814);
}

void TestGenauerStandort::dialogKoordinatenTragenDenLocatorEin()
{
    ContestSettings initial;
    initial.ownGrid = QStringLiteral("JN67VV");
    SettingsDialog dialog(initial, {});
    auto* check = dialog.findChild<QCheckBox*>(QStringLiteral("exactPositionCheck"));
    auto* latEdit = dialog.findChild<QLineEdit*>(QStringLiteral("exactLatEdit"));
    auto* lonEdit = dialog.findChild<QLineEdit*>(QStringLiteral("exactLonEdit"));
    auto* gridEdit = dialog.findChild<QLineEdit*>(QStringLiteral("ownGridEdit"));
    auto* hint = dialog.findChild<QLabel*>(QStringLiteral("locationHint"));
    QVERIFY(check && latEdit && lonEdit && gridEdit && hint);

    check->setChecked(true);
    QVERIFY(latEdit->isEnabled());
    // Beim Einschalten ohne Koordinaten: Start in der Feldmitte.
    double cLa = 0, cLo = 0;
    calculateLatLonFromGridSquare(QStringLiteral("JN67VV"), cLa, cLo);
    QCOMPARE(latEdit->text(), formatDecimalDegrees(cLa));
    QCOMPARE(lonEdit->text(), formatDecimalDegrees(cLo));

    // Grad/Minuten/Sekunden tippen: der Locator folgt von selbst.
    typeInto(latEdit, QStringLiteral("47°52'30\"N"));
    typeInto(lonEdit, QStringLiteral("13°56'11\"E"));
    const double expectLat = 47.875;
    const double expectLon = 13.0 + 56.0 / 60.0 + 11.0 / 3600.0;
    QCOMPARE(gridEdit->text(), locatorFromLatLon(expectLat, expectLon, 6));
    QVERIFY(hint->text().simplified().contains(QStringLiteral("47°52'30.0\"N")));
    QVERIFY(hint->text().simplified().contains(QLatin1String("von der Feldmitte")));

    ContestSettings result = dialog.settings();
    QVERIFY(result.useExactOwnLocation);
    QVERIFY(std::fabs(result.ownExactLatitude - expectLat) < 1e-9);
    QVERIFY(std::fabs(result.ownExactLongitude - expectLon) < 1e-9);
    QCOMPARE(result.ownGrid, gridEdit->text());
    QVERIFY(result.ownPosition().isExact());

    // Dezimalgrad mit Komma.
    typeInto(latEdit, QStringLiteral("47,9"));
    QVERIFY(std::fabs(dialog.settings().ownExactLatitude - 47.9) < 1e-9);

    // Von Hand getippt wird nichts umgeschrieben -- auch nicht, wenn der Text
    // zwischendurch schon ein gueltiges Paar ist ("47.8203, 1").
    typeInto(latEdit, QStringLiteral("47.8203, 13.9364"));
    QCOMPARE(latEdit->text(), QStringLiteral("47.8203, 13.9364"));
    QVERIFY(hint->text().simplified().contains(QStringLiteral("Breite nicht lesbar")));

    // Ein ganzes Paar in EIN Feld EINFUEGEN (Karten-App, Zwischenablage)
    // fuellt beide.
    latEdit->selectAll();
    QTest::keyClick(latEdit, Qt::Key_Delete);   // wie von Hand geleert
    QVERIFY(latEdit->text().isEmpty());
    latEdit->insert(QStringLiteral("47.8203, 13.9364"));
    QVERIFY(std::fabs(dialog.settings().ownExactLatitude - 47.8203) < 1e-9);
    QVERIFY(std::fabs(dialog.settings().ownExactLongitude - 13.9364) < 1e-9);
    QCOMPARE(lonEdit->text(), QStringLiteral("13.936400"));
    QCOMPARE(gridEdit->text(), locatorFromLatLon(47.8203, 13.9364, 6));

    // Ein Paar ueber einen markierten Text EINFUEGEN (Strg+A, Strg+V) -- auch
    // gleich lang wie der Text davor.
    latEdit->selectAll();
    latEdit->insert(QStringLiteral("48.2100, 14.2900"));
    QVERIFY(std::fabs(dialog.settings().ownExactLatitude - 48.21) < 1e-9);
    QVERIFY(std::fabs(dialog.settings().ownExactLongitude - 14.29) < 1e-9);

    // Halb getippt ("47 52"): kein Paar, das zweite Feld bleibt.
    typeInto(latEdit, QStringLiteral("47 52"));
    QCOMPARE(lonEdit->text(), QStringLiteral("14.290000"));
}

void TestGenauerStandort::dialogEinWeichenderLocatorIstNurEinHinweis()
{
    ContestSettings initial;
    initial.ownGrid = QStringLiteral("JN67VV");
    SettingsDialog dialog(initial, {});
    auto* check = dialog.findChild<QCheckBox*>(QStringLiteral("exactPositionCheck"));
    auto* latEdit = dialog.findChild<QLineEdit*>(QStringLiteral("exactLatEdit"));
    auto* lonEdit = dialog.findChild<QLineEdit*>(QStringLiteral("exactLonEdit"));
    auto* gridEdit = dialog.findChild<QLineEdit*>(QStringLiteral("ownGridEdit"));
    auto* hint = dialog.findChild<QLabel*>(QStringLiteral("locationHint"));
    check->setChecked(true);
    typeInto(latEdit, QStringLiteral("47.875"));
    typeInto(lonEdit, QStringLiteral("13.9364"));
    const QString fromCoordinates = gridEdit->text();
    QVERIFY(!hint->text().simplified().contains(QStringLiteral("weicht ab")));

    // Von Hand ein anderer Locator: Hinweis, kein Sperren, kein Fehler.
    typeInto(gridEdit, QStringLiteral("JN67VW"));
    QVERIFY2(hint->text().simplified().contains(QStringLiteral("weicht ab")), qPrintable(hint->text().simplified()));
    QVERIFY(hint->text().simplified().contains(fromCoordinates));
    const ContestSettings result = dialog.settings();
    QCOMPARE(result.ownGrid, QStringLiteral("JN67VW"));          // fuer die Wertung gilt, was getippt wurde
    QVERIFY(std::fabs(result.ownExactLatitude - 47.875) < 1e-9);  // Karte/Rotor die Koordinaten
    dialog.accept();
    QCOMPARE(dialog.result(), static_cast<int>(QDialog::Accepted));

    // Derselbe Locator wie die Koordinaten: kein Hinweis.
    typeInto(gridEdit, fromCoordinates);
    QVERIFY(!hint->text().simplified().contains(QStringLiteral("weicht ab")));
}

void TestGenauerStandort::dialogAchtStelligerLocatorWirdZurPosition()
{
    ContestSettings initial;
    initial.ownGrid = QStringLiteral("JN67VV");
    SettingsDialog dialog(initial, {});
    auto* check = dialog.findChild<QCheckBox*>(QStringLiteral("exactPositionCheck"));
    auto* latEdit = dialog.findChild<QLineEdit*>(QStringLiteral("exactLatEdit"));
    auto* lonEdit = dialog.findChild<QLineEdit*>(QStringLiteral("exactLonEdit"));
    auto* gridEdit = dialog.findChild<QLineEdit*>(QStringLiteral("ownGridEdit"));
    auto* hint = dialog.findChild<QLabel*>(QStringLiteral("locationHint"));
    QCOMPARE(gridEdit->maxLength(), 10);

    typeInto(gridEdit, QStringLiteral("jn67vv34"));
    double la = 0, lo = 0;
    QVERIFY(calculateLatLonFromLocator(QStringLiteral("JN67VV34"), la, lo));
    QCOMPARE(latEdit->text(), formatDecimalDegrees(la));
    QCOMPARE(lonEdit->text(), formatDecimalDegrees(lo));

    // Schalter aus: die Position wird gemerkt, benutzt wird sie nicht -- und
    // das sagt die Zeile.
    ContestSettings result = dialog.settings();
    QCOMPARE(result.ownGrid, QStringLiteral("JN67VV"));   // die Wertung bekommt sechs Stellen
    QVERIFY(!result.useExactOwnLocation);
    QVERIFY(!result.ownPosition().isExact());
    QVERIFY(std::fabs(result.ownExactLatitude - la) < 1e-6);
    QVERIFY(hint->text().simplified().contains(QStringLiteral("Aus")));
    QVERIFY(hint->text().simplified().contains(QStringLiteral("JN67VV")));

    // Schalter an: genau diese Position.
    check->setChecked(true);
    result = dialog.settings();
    QVERIFY(result.useExactOwnLocation);
    QVERIFY(result.ownPosition().isExact());
    QCOMPARE(result.ownGrid, QStringLiteral("JN67VV"));

    // Zehn Stellen ebenso, mit Kleinbuchstaben.
    typeInto(gridEdit, QStringLiteral("jn67vv34xk"));
    QVERIFY(calculateLatLonFromLocator(QStringLiteral("JN67VV34XK"), la, lo));
    QVERIFY(std::fabs(dialog.settings().ownExactLatitude - la) < 1e-6);
    QCOMPARE(dialog.settings().ownGrid, QStringLiteral("JN67VV"));

    // Ein 7- oder 9-stelliger (unvollstaendiger) Locator bleibt, wie getippt --
    // der Startcheck mahnt ihn an, wie bisher.
    typeInto(gridEdit, QStringLiteral("JN67VV3"));
    QCOMPARE(dialog.settings().ownGrid, QStringLiteral("JN67VV3"));
}

void TestGenauerStandort::dialogLaesstUnlesbarePositionNichtZu()
{
    ContestSettings initial;
    initial.ownGrid = QStringLiteral("JN67VV");
    SettingsDialog dialog(initial, {});
    auto* check = dialog.findChild<QCheckBox*>(QStringLiteral("exactPositionCheck"));
    auto* latEdit = dialog.findChild<QLineEdit*>(QStringLiteral("exactLatEdit"));
    auto* lonEdit = dialog.findChild<QLineEdit*>(QStringLiteral("exactLonEdit"));
    auto* hint = dialog.findChild<QLabel*>(QStringLiteral("locationHint"));
    check->setChecked(true);
    typeInto(latEdit, QStringLiteral("47.875"));
    typeInto(lonEdit, QStringLiteral("dreizehn"));
    QVERIFY2(hint->text().simplified().contains(QStringLiteral("Länge nicht lesbar")), qPrintable(hint->text().simplified()));

    dialog.accept();
    QVERIFY(dialog.result() != QDialog::Accepted);   // offen geblieben
    // Breite ausser Bereich ebenso.
    typeInto(lonEdit, QStringLiteral("13.9"));
    typeInto(latEdit, QStringLiteral("147"));
    dialog.accept();
    QVERIFY(dialog.result() != QDialog::Accepted);
    QVERIFY(hint->text().simplified().contains(QStringLiteral("zwischen")));

    // Ohne Schalter spielt der Inhalt der Felder keine Rolle.
    check->setChecked(false);
    dialog.accept();
    QCOMPARE(dialog.result(), static_cast<int>(QDialog::Accepted));
}

void TestGenauerStandort::dialogHoeheNurAlsVorschlag()
{
    ContestSettings initial;
    initial.ownGrid = QStringLiteral("JN67VV");
    initial.ownElevationM = 480.0;
    SettingsDialog dialog(initial, {});
    dialog.elevationLoaderForTest().injectTileForTest(QStringLiteral("N47E013"), flatTile(512));
    auto* lookup = dialog.findChild<QPushButton*>(QStringLiteral("elevationLookupButton"));
    auto* accept = dialog.findChild<QPushButton*>(QStringLiteral("elevationAcceptButton"));
    auto* suggestion = dialog.findChild<QLabel*>(QStringLiteral("elevationSuggestion"));
    QVERIFY(lookup && accept && suggestion);
    QVERIFY(accept->isHidden());
    QVERIFY(suggestion->isHidden());

    lookup->click();
    QVERIFY2(suggestion->text().simplified().contains(QStringLiteral("512")), qPrintable(suggestion->text().simplified()));
    QVERIFY(suggestion->text().simplified().contains(QStringLiteral("Eingetragen: 480")));
    QVERIFY(!accept->isHidden());
    // Nur vorgeschlagen: nichts ueberschrieben.
    QCOMPARE(dialog.settings().ownElevationM, 480.0);

    accept->click();
    QCOMPARE(dialog.settings().ownElevationM, 512.0);
    QVERIFY(accept->isHidden());

    // Stimmt die Eintragung schon: kein Knopf.
    lookup->click();
    QVERIFY(accept->isHidden());
    QVERIFY(suggestion->text().simplified().contains(QStringLiteral("stimmt")));

    // Ohne Locator und ohne Koordinaten: ein Satz, kein Absturz, nichts geaendert.
    ContestSettings blank;
    SettingsDialog empty(blank, {});
    auto* lookup2 = empty.findChild<QPushButton*>(QStringLiteral("elevationLookupButton"));
    lookup2->click();
    QVERIFY(empty.findChild<QLabel*>(QStringLiteral("elevationSuggestion"))->text().simplified().contains(QStringLiteral("Zuerst")));
    QCOMPARE(empty.settings().ownElevationM, 0.0);
}

void TestGenauerStandort::dialogBild()
{
    // Bilder des Blocks "Station" -- nur, wenn ein Zielordner genannt ist
    // (CONTESTPROGRAMM_BILD_DIR); sonst genuegt, dass es sich zeichnen laesst.
    const QString dir = qEnvironmentVariable("CONTESTPROGRAMM_BILD_DIR");
    const auto snap = [&](SettingsDialog& dialog, const QString& name) {
        dialog.show();
        QTest::qWait(50);
        QWidget* group = nullptr;
        for (QWidget* w : dialog.findChildren<QWidget*>()) {
            if (w->inherits("QGroupBox") && w->findChild<QLineEdit*>(QStringLiteral("exactLatEdit"))) {
                group = w;
                break;
            }
        }
        QVERIFY(group);
        const QPixmap image = group->grab();
        QVERIFY(!image.isNull());
        if (!dir.isEmpty()) {
            QDir().mkpath(dir);
            QVERIFY(image.save(QDir(dir).filePath(name)));
        }
    };

    ContestSettings base;
    base.ownCallsign = QStringLiteral("OE5SOS");
    base.ownGrid = QStringLiteral("JN77XV");
    base.ownElevationM = 1080.0;
    base.antennaHeightM = 12.0;
    base.radiusKm = 600.0;

    // 1. So sieht es aus, wenn nichts eingeschaltet ist (die Vorgabe).
    {
        SettingsDialog dialog(base, {});
        snap(dialog, QStringLiteral("einstellungen-block-station-1-aus.png"));
    }
    // 2. Eingeschaltet, Koordinaten in Grad/Minuten/Sekunden getippt, Hoehenvorschlag.
    {
        SettingsDialog dialog(base, {});
        dialog.elevationLoaderForTest().injectTileForTest(QStringLiteral("N47E013"), flatTile(1126));
        dialog.findChild<QCheckBox*>(QStringLiteral("exactPositionCheck"))->setChecked(true);
        typeInto(dialog.findChild<QLineEdit*>(QStringLiteral("exactLatEdit")), QStringLiteral("47°49'13.1\"N"));
        typeInto(dialog.findChild<QLineEdit*>(QStringLiteral("exactLonEdit")), QStringLiteral("13°56'11.0\"E"));
        dialog.findChild<QPushButton*>(QStringLiteral("elevationLookupButton"))->click();
        snap(dialog, QStringLiteral("einstellungen-block-station-2-an.png"));
    }
    // 3. Ein von Hand getippter Locator weicht ab: stiller Hinweis, kein Fehler.
    {
        SettingsDialog dialog(base, {});
        dialog.findChild<QCheckBox*>(QStringLiteral("exactPositionCheck"))->setChecked(true);
        typeInto(dialog.findChild<QLineEdit*>(QStringLiteral("exactLatEdit")), QStringLiteral("47.8203"));
        typeInto(dialog.findChild<QLineEdit*>(QStringLiteral("exactLonEdit")), QStringLiteral("13.9364"));
        typeInto(dialog.findChild<QLineEdit*>(QStringLiteral("ownGridEdit")), QStringLiteral("JN77XW"));
        snap(dialog, QStringLiteral("einstellungen-block-station-3-weicht-ab.png"));
    }
    // 4. Ein 8-stelliger Locator, Schalter noch aus: die Position ist gemerkt,
    //    benutzt wird sie nicht -- und das steht da.
    {
        SettingsDialog dialog(base, {});
        typeInto(dialog.findChild<QLineEdit*>(QStringLiteral("ownGridEdit")), QStringLiteral("JN77XV34"));
        snap(dialog, QStringLiteral("einstellungen-block-station-4-achtstellig.png"));
    }
}

void TestGenauerStandort::karteBild()
{
    // Dieselbe Karte mit und ohne genaue Position -- nur als Bild, wenn ein
    // Zielordner genannt ist (CONTESTPROGRAMM_BILD_DIR). Vier Stationen in den
    // Nachbarfeldern von JN67VV, Weite 15 km: von der Feldmitte aus liegt keine
    // davon da, wo sie von dem Standort aus (47.900 N, 13.830 O) liegt.
    const QString dir = qEnvironmentVariable("CONTESTPROGRAMM_BILD_DIR");
    MapWidget widget;
    widget.resize(720, 560);
    widget.setVisibleRangeKm(15.0);
    QVector<MapWidget::Station> stations;
    for (const char* grid : {"JN67VW", "JN67WV", "JN67UV", "JN67VU", "JN67WW"}) {
        MapWidget::Station station;
        station.grid = QString::fromLatin1(grid);
        station.callsign = QStringLiteral("OE%1").arg(stations.size() + 1);
        station.worked = stations.size() % 2 == 0;
        stations.append(station);
    }
    widget.setStations(stations);
    widget.setOwnLabel(QStringLiteral("OE5SOS"));
    widget.setOwnGrid(QStringLiteral("JN67VV"));
    widget.show();
    QTest::qWait(50);
    const QPixmap off = widget.grab();
    widget.setOwnPosition(OwnPosition(QStringLiteral("JN67VV"), true, 47.9000, 13.8300));
    QTest::qWait(50);
    const QPixmap on = widget.grab();
    QVERIFY(!off.isNull());
    QVERIFY(!on.isNull());
    QVERIFY(off.toImage() != on.toImage());   // die Option ist auf der Karte zu sehen
    if (!dir.isEmpty()) {
        QDir().mkpath(dir);
        QVERIFY(off.save(QDir(dir).filePath(QStringLiteral("karte-15km-feldmitte.png"))));
        QVERIFY(on.save(QDir(dir).filePath(QStringLiteral("karte-15km-genaue-position.png"))));
    }
}

QTEST_MAIN(TestGenauerStandort)
#include "test_genauer_standort.moc"
