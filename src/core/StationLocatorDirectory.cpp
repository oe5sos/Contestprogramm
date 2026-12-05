#include "core/StationLocatorDirectory.h"

#include "core/Maidenhead.h"

#include <QRegularExpression>
#include <QTimer>

namespace Contestprogramm {

namespace {
// Lang genug, um die Liste beim Anmelden zu buendeln, kurz genug, dass
// niemand darauf wartet.
constexpr int kCollectMs = 300;
} // namespace

StationLocatorDirectory::StationLocatorDirectory(QObject* parent)
    : QObject(parent)
    , m_timer(new QTimer(this))
{
    m_timer->setSingleShot(true);
    m_timer->setInterval(kCollectMs);
    connect(m_timer, &QTimer::timeout, this, [this] {
        const QStringList keys(m_pending.cbegin(), m_pending.cend());
        m_pending.clear();
        emit userListChanged(keys);
    });
}

QString StationLocatorDirectory::key(const QString& callsign)
{
    static const QRegularExpression rxSession(QStringLiteral("-\\d{1,2}$"));
    return callsign.trimmed().toUpper().remove(rxSession);
}

void StationLocatorDirectory::addFromUserList(const QString& callsign, const QString& grid)
{
    const QString station = key(callsign);
    const QString clean = grid.trimmed().toUpper();
    if (station.isEmpty() || !isValidGridSquare(clean) || m_userList.value(station) == clean) {
        return;
    }
    m_userList.insert(station, clean);
    m_pending.insert(station);
    if (!m_timer->isActive()) {
        m_timer->start();
    }
}

QString StationLocatorDirectory::lookup(const QString& callsign) const
{
    const QString station = key(callsign);
    if (station.isEmpty()) {
        return QString();
    }
    const auto usable = [](const QString& grid) {
        const QString clean = grid.trimmed().toUpper();
        return isValidGridSquare(clean) ? clean : QString();
    };
    if (m_contestLog) {
        const QString grid = usable(m_contestLog(station));
        if (!grid.isEmpty()) {
            return grid;
        }
    }
    const QString listed = m_userList.value(station);
    if (!listed.isEmpty()) {
        return listed;
    }
    return m_fallback ? usable(m_fallback(station)) : QString();
}

} // namespace Contestprogramm
