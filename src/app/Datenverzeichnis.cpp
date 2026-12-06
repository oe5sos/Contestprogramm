#include "app/Datenverzeichnis.h"

#include <QProcessEnvironment>
#include <QStandardPaths>

namespace Contestprogramm {

QString standardDatenverzeichnis()
{
    const QString vorgabe = QProcessEnvironment::systemEnvironment().value(
        QStringLiteral("CONTESTPROGRAMM_DATA_DIR"));
    if (!vorgabe.isEmpty()) { return vorgabe; }
    // Nicht AppDataLocation: die haengt an applicationName/organizationName
    // des laufenden Prozesses, und der heisst eingebettet "Longpath".
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
        + QStringLiteral("/Contestprogramm/Contestprogramm");
}

namespace {
QString s_beiwerk;
}

void setzeBeiwerkVerzeichnis(const QString& ordner) { s_beiwerk = ordner; }

QString beiwerkVerzeichnis()
{
    return s_beiwerk.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                               : s_beiwerk;
}

QString datenbankPfad(const QString& datenverzeichnis)
{
    return datenverzeichnis + QStringLiteral("/contestprogramm.sqlite");
}

} // namespace Contestprogramm
