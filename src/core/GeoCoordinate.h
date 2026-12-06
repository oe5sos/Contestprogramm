// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Contestprogramm - Koordinaten lesen und schreiben: Dezimalgrad und
// Grad/Minuten/Sekunden, mit Pruefung.
//
// Gebraucht fuer die optionale exakte Position des eigenen Standorts
// (core/OwnPosition.h, Einstellungen -> Station). Was Martin vom
// Telefon abliest oder aus einer Karte kopiert, kommt in sehr
// verschiedener Gestalt:
//
//   47.875            47,875            -13.9364
//   47.875 N          N 47.875          13.9364 E / 13.9364 O
//   47 52.5 N         47°52.5'N
//   47°52'30"N        47 52 30 N        47:52:30
//   47.8203, 13.9364  (ein ganzes Paar aus Google/Apple Maps)
//
// Alles andere ist ein Fehler mit einem Satz, den der Dialog anzeigen
// kann -- nie ein geratener Wert: eine falsche Koordinate wanderte
// sonst unbemerkt in Karte und Rotor.
//
// Copyright (C) 2026 Contestprogramm contributors.

#pragma once

#include <QString>

#include <optional>
#include <utility>

namespace Contestprogramm {

enum class CoordinateAxis { Latitude, Longitude };

struct ParsedCoordinate {
    bool ok = false;
    double degrees = 0.0;   // Breite: -90..90, Laenge: -180..180; Ost/Nord positiv
    QString error;          // ein Satz, wenn !ok
};

// Liest EINE Koordinate. Leerer Text ist ein Fehler ("fehlt"), kein Wert.
// Breite akzeptiert N/S, Laenge E/W/O (auch klein), vorn oder hinten.
ParsedCoordinate parseCoordinate(const QString& text, CoordinateAxis axis);

// Liest ein Paar "Breite, Laenge": getrennt durch Strichpunkt, durch ein
// Komma mit Leerraum dahinter, durch ein einzelnes Komma bei Dezimal-
// punkt oder durch die Himmelsrichtung ("47°52'30"N 13°56'11"E").
// Zwei Zahlen mit nur einem Leerzeichen dazwischen sind nur dann ein Paar,
// wenn beide einen Dezimalpunkt haben ("47.875 13.936"); "47 52.5" ist
// Grad und Minuten einer Breite. std::nullopt, wenn der
// Text kein Paar aus zwei gueltigen Koordinaten ist.
std::optional<std::pair<double, double>> parseCoordinatePair(const QString& text);

// Dezimalgrad mit Punkt als Trenner, wie es jede Karten-App kopiert:
// "47.875000". Unabhaengig von der Sprache des Systems.
QString formatDecimalDegrees(double degrees, int decimals = 6);

// Grad/Minuten/Sekunden mit Himmelsrichtung: 47°52'30.0"N bzw.
// 13°56'11.0"E. `secondDecimals` Nachkommastellen der Sekunden.
QString formatDegMinSec(double degrees, CoordinateAxis axis, int secondDecimals = 1);

} // namespace Contestprogramm
