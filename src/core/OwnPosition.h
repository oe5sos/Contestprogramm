// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Contestprogramm - der eigene Standort: der Locator FUER DIE WERTUNG
// und, wenn der Betreiber es eingeschaltet hat, die genaue Position.
//
// Zwei Fragen, zwei Antworten -- und sie duerfen nie vermischt werden:
//
//   * "Was zaehlt fuer die Punkte?"  Der Locator. Die Regeln (IARU R1
//     VHF+, 1.10.1) rechnen von Feldmitte zu Feldmitte; Cabrillo, EDI,
//     Austausch, LogCheck und die Entfernung im Log bleiben dabei.
//     Dafuer gibt es weiter `grid` und iaruQrbKm() -- diese Klasse hat
//     mit der Wertung nichts zu tun, und ein Test sichert das ab
//     (tests/test_genauer_standort.cpp: Punkte mit Option an = aus).
//
//   * "Wohin zeigt die Antenne, wie weit ist es wirklich, was sieht der
//     Standort vom Gelaende?"  Die wirkliche Position. Ein Feld mit
//     sechs Stellen ist rund 6,2 x 4,6 km gross; der Mittelpunkt kann
//     gut 3 km neben dem Standort liegen -- im Nahbereich (Karte bei
//     25 bis 100 km), bei der Richtung zu nahen Stationen und beim
//     Horizontprofil ist das sichtbar.
//
// Ohne die Option (oder ohne brauchbare Koordinaten) liefert jede
// Funktion hier genau das, was die alten Aufrufe lieferten --
// Mittelpunkt des Locators, bitgleich.
//
// Copyright (C) 2026 Contestprogramm contributors.

#pragma once

#include <QString>

#include <optional>

namespace Contestprogramm {

class OwnPosition {
public:
    OwnPosition() = default;

    // `grid`: der eigene Locator wie in ContestSettings::ownGrid.
    // `useExact` + (lat, lon): die genaue Position -- sie zaehlt nur,
    // wenn sie eingeschaltet, im Bereich (Breite -90..90, Laenge
    // -180..180) und nicht (0, 0) ist ((0, 0) heisst in den Einstellungen
    // "nicht gesetzt"). Alles andere faellt auf die Feldmitte zurueck.
    OwnPosition(const QString& grid, bool useExact, double lat, double lon);

    // Der Locator, wie er in die Wertung geht (unveraendert durchgereicht).
    const QString& grid() const { return m_grid; }

    // Es gibt einen brauchbaren Locator -- Voraussetzung fuer alles hier,
    // auch mit genauer Position: ohne Locator gibt es weder Wertung noch
    // Karte, und das soll die Option nicht stillschweigend aendern.
    bool isValid() const;

    // Rechnet gerade die genaue Position (Option an UND Koordinaten ok)?
    bool isExact() const { return m_exact.has_value(); }

    // Breite/Laenge des Standorts: die genaue Position oder die Mitte des
    // Locatorfelds. false, wenn kein gueltiger Locator da ist (Ausgaben
    // unveraendert).
    bool latLon(double& lat, double& lon) const;

    // Richtung (Grad wahr, 0-360) und Entfernung (km, Erdradius 6371 wie
    // calculateDistanceKm) von hier zur Feldmitte des Locators `otherGrid`.
    // Ohne exakte Position identisch mit calculateBearingInDegrees() /
    // calculateDistanceKm(). Ungueltige Locatoren vorher pruefen, wie bei den alten Funktionen.
    double bearingTo(const QString& otherGrid) const;
    double distanceKmTo(const QString& otherGrid) const;

    bool operator==(const OwnPosition& other) const;
    bool operator!=(const OwnPosition& other) const { return !(*this == other); }

private:
    QString m_grid;
    struct Exact {
        double lat;
        double lon;
        bool operator==(const Exact& o) const { return lat == o.lat && lon == o.lon; }
    };
    std::optional<Exact> m_exact;
};

// Ist (lat, lon) als genaue Position brauchbar? Breite -90..90, Laenge
// -180..180, endlich, und nicht (0, 0).
bool isUsableExactPosition(double lat, double lon);

} // namespace Contestprogramm
