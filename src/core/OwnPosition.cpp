// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Contestprogramm - der eigene Standort. Implementierung, siehe
// OwnPosition.h.
//
// Copyright (C) 2026 Contestprogramm contributors.

#include "OwnPosition.h"

#include "Maidenhead.h"

#include <cmath>

namespace Contestprogramm {

bool isUsableExactPosition(double lat, double lon)
{
    if (!std::isfinite(lat) || !std::isfinite(lon)) {
        return false;
    }
    if (std::fabs(lat) > 90.0 || std::fabs(lon) > 180.0) {
        return false;
    }
    return lat != 0.0 || lon != 0.0;
}

OwnPosition::OwnPosition(const QString& grid, bool useExact, double lat, double lon)
    : m_grid(grid)
{
    if (useExact && isUsableExactPosition(lat, lon)) {
        m_exact = Exact{lat, lon};
    }
}

bool OwnPosition::operator==(const OwnPosition& other) const
{
    return m_grid == other.m_grid && m_exact == other.m_exact;
}

bool OwnPosition::isValid() const
{
    return isValidGridSquare(m_grid);
}

bool OwnPosition::latLon(double& lat, double& lon) const
{
    if (!isValid()) {
        return false;
    }
    if (m_exact) {
        lat = m_exact->lat;
        lon = m_exact->lon;
        return true;
    }
    calculateLatLonFromGridSquare(m_grid, lat, lon);
    return true;
}

double OwnPosition::bearingTo(const QString& otherGrid) const
{
    if (!m_exact) {
        return calculateBearingInDegrees(m_grid, otherGrid);   // wie bisher, bitgleich
    }
    double lat2 = 0.0;
    double lon2 = 0.0;
    calculateLatLonFromGridSquare(otherGrid, lat2, lon2);
    return calculateBearingInDegreesBetween(m_exact->lat, m_exact->lon, lat2, lon2);
}

double OwnPosition::distanceKmTo(const QString& otherGrid) const
{
    if (!m_exact) {
        return calculateDistanceKm(m_grid, otherGrid);         // wie bisher, bitgleich
    }
    double lat2 = 0.0;
    double lon2 = 0.0;
    calculateLatLonFromGridSquare(otherGrid, lat2, lon2);
    return calculateDistanceKmBetween(m_exact->lat, m_exact->lon, lat2, lon2);
}

} // namespace Contestprogramm
