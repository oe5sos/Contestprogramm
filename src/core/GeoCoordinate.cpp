// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Contestprogramm - Koordinaten lesen und schreiben. Implementierung.
// Siehe GeoCoordinate.h.
//
// Copyright (C) 2026 Contestprogramm contributors.

#include "GeoCoordinate.h"

#include <QRegularExpression>
#include <QStringList>

#include <cmath>

namespace Contestprogramm {

namespace {

ParsedCoordinate failure(const QString& message)
{
    ParsedCoordinate result;
    result.ok = false;
    result.error = message;
    return result;
}

// Alle Schreibweisen von Grad/Minute/Sekunde/Minus auf die ASCII-Form,
// die der Rest versteht. Telefone und Textverarbeitungen setzen gern
// typografische Zeichen (′ ″ − º).
QString unifySymbols(QString s)
{
    for (const QChar c : {QChar(0x2032), QChar(0x2019), QChar(0x2018), QChar(0x00B4), QChar(0x0060), QChar(0x02B9)}) {
        s.replace(c, QLatin1Char('\''));
    }
    for (const QChar c : {QChar(0x2033), QChar(0x201D), QChar(0x201C), QChar(0x02BA)}) {
        s.replace(c, QLatin1Char('"'));
    }
    for (const QChar c : {QChar(0x00BA), QChar(0x02DA)}) {
        s.replace(c, QChar(0x00B0));
    }
    s.replace(QChar(0x2212), QLatin1Char('-'));
    s.replace(QChar(0x2013), QLatin1Char('-'));
    s.replace(QStringLiteral("''"), QStringLiteral("\""));
    return s;
}

} // namespace

ParsedCoordinate parseCoordinate(const QString& text, CoordinateAxis axis)
{
    const bool isLat = axis == CoordinateAxis::Latitude;
    const QString name = isLat ? QStringLiteral("Breite") : QStringLiteral("Länge");
    const double limit = isLat ? 90.0 : 180.0;
    const QString unreadable = QStringLiteral("%1 nicht lesbar — erwartet z. B. 47.875 oder 47°52'30\"N.").arg(name);

    QString s = unifySymbols(text).trimmed();
    if (s.isEmpty()) {
        return failure(QStringLiteral("%1 fehlt.").arg(name));
    }

    // Himmelsrichtung: genau ein Buchstabe, ganz vorn oder ganz hinten.
    int hemisphereSign = 0;
    {
        static const QRegularExpression letters(QStringLiteral("[A-Za-z]"));
        QRegularExpressionMatchIterator it = letters.globalMatch(s);
        int count = 0;
        QRegularExpressionMatch only;
        while (it.hasNext()) {
            only = it.next();
            ++count;
        }
        if (count > 1) {
            return failure(unreadable);
        }
        if (count == 1) {
            const int pos = static_cast<int>(only.capturedStart());
            if (pos != 0 && pos != s.size() - 1) {
                return failure(unreadable);
            }
            const QChar letter = only.captured(0).at(0).toUpper();
            if (isLat) {
                if (letter == QLatin1Char('N')) {
                    hemisphereSign = 1;
                } else if (letter == QLatin1Char('S')) {
                    hemisphereSign = -1;
                }
            } else {
                if (letter == QLatin1Char('E') || letter == QLatin1Char('O')) {
                    hemisphereSign = 1;
                } else if (letter == QLatin1Char('W')) {
                    hemisphereSign = -1;
                }
            }
            if (hemisphereSign == 0) {
                return failure(isLat ? QStringLiteral("Breite: nur N oder S möglich.")
                                     : QStringLiteral("Länge: nur E (oder O) und W möglich."));
            }
            s.remove(pos, 1);
            s = s.trimmed();
        }
    }

    // Vorzeichen.
    bool negative = false;
    if (s.startsWith(QLatin1Char('-'))) {
        negative = true;
        s.remove(0, 1);
    } else if (s.startsWith(QLatin1Char('+'))) {
        s.remove(0, 1);
    }
    if (negative && hemisphereSign != 0) {
        return failure(QStringLiteral("%1: Minus und Himmelsrichtung zugleich — bitte nur eines.").arg(name));
    }

    // Zahlen: Grad [Minuten [Sekunden]], getrennt von Leerzeichen,
    // °, ', " oder ':'. Dazwischen darf nichts anderes stehen.
    static const QRegularExpression number(QStringLiteral(R"(\d+(?:[.,]\d+)?)"));
    static const QRegularExpression onlySeparators(QStringLiteral(R"(^[\s°'":]*$)"));
    QStringList tokens;
    qsizetype cursor = 0;
    QRegularExpressionMatchIterator it = number.globalMatch(s);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        if (!onlySeparators.match(s.mid(cursor, m.capturedStart() - cursor)).hasMatch()) {
            return failure(unreadable);
        }
        tokens << m.captured(0).replace(QLatin1Char(','), QLatin1Char('.'));
        cursor = m.capturedEnd();
    }
    if (!onlySeparators.match(s.mid(cursor)).hasMatch() || tokens.isEmpty() || tokens.size() > 3) {
        return failure(unreadable);
    }

    // Nur die letzte Zahl darf einen Bruchteil haben.
    for (int i = 0; i + 1 < tokens.size(); ++i) {
        if (tokens.at(i).contains(QLatin1Char('.'))) {
            return failure(QStringLiteral("%1: Nachkommastellen nur beim letzten Teil (Grad, Minuten oder Sekunden).")
                               .arg(name));
        }
    }
    double value = tokens.at(0).toDouble();
    if (tokens.size() >= 2) {
        const double minutes = tokens.at(1).toDouble();
        if (minutes >= 60.0) {
            return failure(QStringLiteral("%1: Minuten müssen unter 60 liegen.").arg(name));
        }
        value += minutes / 60.0;
    }
    if (tokens.size() == 3) {
        const double seconds = tokens.at(2).toDouble();
        if (seconds >= 60.0) {
            return failure(QStringLiteral("%1: Sekunden müssen unter 60 liegen.").arg(name));
        }
        value += seconds / 3600.0;
    }

    if (negative || hemisphereSign < 0) {
        value = -value;
    }
    if (std::fabs(value) > limit) {
        return failure(QStringLiteral("%1 muss zwischen −%2° und %2° liegen.").arg(name).arg(limit, 0, 'f', 0));
    }
    if (value == 0.0) {
        value = 0.0;   // kein "-0"
    }

    ParsedCoordinate result;
    result.ok = true;
    result.degrees = value;
    return result;
}

std::optional<std::pair<double, double>> parseCoordinatePair(const QString& text)
{
    const QString s = unifySymbols(text).trimmed();
    if (s.isEmpty()) {
        return std::nullopt;
    }
    const auto tryParts = [](const QString& a, const QString& b) -> std::optional<std::pair<double, double>> {
        const ParsedCoordinate lat = parseCoordinate(a, CoordinateAxis::Latitude);
        const ParsedCoordinate lon = parseCoordinate(b, CoordinateAxis::Longitude);
        if (lat.ok && lon.ok) {
            return std::make_pair(lat.degrees, lon.degrees);
        }
        return std::nullopt;
    };

    // 1. Strichpunkt: eindeutig, auch bei Dezimalkomma.
    if (s.count(QLatin1Char(';')) == 1) {
        const QStringList parts = s.split(QLatin1Char(';'));
        return tryParts(parts.at(0), parts.at(1));
    }
    // 2. Komma mit Leerraum dahinter, genau einmal ("47,875, 13,9" oder "47.8, 13.9").
    static const QRegularExpression commaSpace(QStringLiteral(R"(,\s+)"));
    {
        QRegularExpressionMatchIterator it = commaSpace.globalMatch(s);
        QList<QRegularExpressionMatch> found;
        while (it.hasNext()) {
            found << it.next();
        }
        if (found.size() == 1) {
            return tryParts(s.left(found.first().capturedStart()), s.mid(found.first().capturedEnd()));
        }
    }
    // 3. Ein einziges Komma bei vorhandenem Dezimalpunkt ("47.8203,13.9364").
    if (s.count(QLatin1Char(',')) == 1 && s.contains(QLatin1Char('.'))) {
        const qsizetype at = s.indexOf(QLatin1Char(','));
        return tryParts(s.left(at), s.mid(at + 1));
    }
    // 4. Die Himmelsrichtung trennt: "47°52'30"N 13°56'11"E", "N47.875 E13.9".
    static const QRegularExpression byHemisphere(
        QStringLiteral(R"(^\s*([NSns]\s*[^A-Za-z]+|[^A-Za-z]+[NSns])\s*(.+)$)"));
    {
        const QRegularExpressionMatch m = byHemisphere.match(s);
        if (m.hasMatch()) {
            return tryParts(m.captured(1), m.captured(2));
        }
    }
    // 5. Zwei Dezimalzahlen mit Leerraum dazwischen ("47.875 13.936"). Beide
    //    brauchen einen Punkt: "47 52.5" waere sonst ein Paar statt Grad und
    //    Minuten einer Breite.
    static const QRegularExpression twoDecimals(QStringLiteral(R"(^\s*(-?\d+\.\d+)\s+(-?\d+\.\d+)\s*$)"));
    {
        const QRegularExpressionMatch m = twoDecimals.match(s);
        if (m.hasMatch()) {
            return tryParts(m.captured(1), m.captured(2));
        }
    }
    return std::nullopt;
}

QString formatDecimalDegrees(double degrees, int decimals)
{
    return QString::number(degrees, 'f', decimals);   // QString::number: immer Punkt
}

QString formatDegMinSec(double degrees, CoordinateAxis axis, int secondDecimals)
{
    const bool isLat = axis == CoordinateAxis::Latitude;
    const bool negative = degrees < 0.0;
    const double scale = std::pow(10.0, secondDecimals);
    // Erst auf die gewuenschte Sekundenstelle runden, dann zerlegen --
    // sonst entsteht "59.95" als "60.0".
    double totalSeconds = std::round(std::fabs(degrees) * 3600.0 * scale) / scale;
    const long deg = static_cast<long>(std::floor(totalSeconds / 3600.0));
    totalSeconds -= static_cast<double>(deg) * 3600.0;
    const long min = static_cast<long>(std::floor(totalSeconds / 60.0));
    const double sec = totalSeconds - static_cast<double>(min) * 60.0;
    const QChar hemisphere = isLat ? (negative ? QLatin1Char('S') : QLatin1Char('N'))
                                   : (negative ? QLatin1Char('W') : QLatin1Char('E'));
    return QStringLiteral("%1°%2'%3\"%4")
        .arg(deg)
        .arg(min)
        .arg(sec, 0, 'f', secondDecimals)
        .arg(hemisphere);
}

} // namespace Contestprogramm
