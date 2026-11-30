// Jeder Prüfstand läuft im QStandardPaths-Prüfmodus.
//
// Ohne ihn schrieb jeder Prüfstand, der ein MainWindow baut, in die
// ECHTEN Programmdaten unter ~/Library/Application Support/<Prüfstand>,
// und der SrtmTileLoader lud dort Geländekacheln aus dem Netz:
// test_seitenband_folgt_dem_band hinterließ 445 MB, test_einbettung
// (Anwendungsname „Longpath") schrieb sogar in Longpaths eigene Daten.
// 42 der 137 Prüfstände setzten den Prüfmodus nicht selbst.
//
// Die Startfunktion läuft, sobald die QCoreApplication steht -- vor
// initTestCase. Beim Abbau räumt sie die Prüfmodus-Ordner wieder weg,
// aber nur, wenn der Pfad wirklich unter ~/.qttest liegt.
#include <QCoreApplication>
#include <QDir>
#include <QStandardPaths>

namespace {

void raeumePruefmodusOrdnerAuf()
{
    if (!QStandardPaths::isTestModeEnabled())
        return;
    const QStandardPaths::StandardLocation orte[] = {
        QStandardPaths::AppDataLocation,
        QStandardPaths::AppLocalDataLocation,
        QStandardPaths::AppConfigLocation,
        QStandardPaths::CacheLocation,
    };
    for (const auto ort : orte) {
        const QString pfad = QStandardPaths::writableLocation(ort);
        if (pfad.isEmpty() || !pfad.contains(QStringLiteral("/.qttest/")))
            continue;
        QDir(pfad).removeRecursively();
    }
}

void schaltePruefmodusEin()
{
    QStandardPaths::setTestModeEnabled(true);
    qAddPostRoutine(raeumePruefmodusOrdnerAuf);
}

} // namespace

Q_COREAPP_STARTUP_FUNCTION(schaltePruefmodusEin)
