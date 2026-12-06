#include "core/GeoFilter.h"

#include "core/Maidenhead.h"
#include "core/terrain/TerrainDataManager.h"

namespace Contestprogramm {

void GeoFilter::setOwnGrid(const QString& grid)
{
    m_own = OwnPosition(grid, false, 0.0, 0.0);
}

void GeoFilter::setOwnPosition(const OwnPosition& position)
{
    m_own = position;
}

void GeoFilter::setRadiusKm(double radiusKm)
{
    m_radiusKm = radiusKm;
}

void GeoFilter::setTerrainDataManager(TerrainDataManager* manager, double frequencyMhz)
{
    m_terrainDataManager = manager;
    m_terrainFrequencyMhz = frequencyMhz;
}

GeoFilter::Result GeoFilter::classify(const SpotCandidate& candidate) const
{
    Result result;
    if (!m_own.isValid() || !isValidGridSquare(candidate.grid)) {
        return result; // distanceKnown == false, inRange == true (default)
    }
    result.distanceKnown = true;
    result.distanceKm = m_own.distanceKmTo(candidate.grid);
    result.bearingDeg = m_own.bearingTo(candidate.grid);
    // Radius 0 heißt "keine Grenze", nicht "alles weg". Das Feld im
    // Einstellungsfenster lässt 0 ausdrücklich zu, und dort liest es
    // sich wie "kein Filter" -- gerechnet hätte es jede Station
    // verschwinden lassen, deren Entfernung überhaupt bekannt ist.
    result.inRange = m_radiusKm <= 0.0 || result.distanceKm <= m_radiusKm;

    if (m_terrainDataManager) {
        result.terrain = m_terrainDataManager->classification(candidate.grid, m_terrainFrequencyMhz);
        if (result.terrain == LineOfSightClass::Blocked) {
            // Hard exclude -- Marginal/Clear/Unknown all leave `inRange`
            // exactly as the radius check alone already decided it (see
            // this method's own doc comment in the header).
            result.inRange = false;
        }
    }
    return result;
}

} // namespace Contestprogramm
