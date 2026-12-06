#include "app/AppController.h"

#include "core/HamlibBinary.h"
#include "core/Maidenhead.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTimer>

namespace Contestprogramm {

namespace {

// N1MM's own documented RadioInfo cadence ("at least every 10 seconds,
// or when radio frequency or mode change") -- matched here rather than
// invented, since publishRadioInfoNow() already covers the on-change
// half via m_rigctldClient's signals.
constexpr int kRadioInfoIntervalMs = 10000;

// Search order for resources/contest_definitions/*.json: next to the
// built binary first (matches how a packaged app would ship them via
// macdeployqt later), falling back to the source tree so a plain
// `cmake --build build` dev run finds them too without a packaging
// step. Moved here from MainWindow.cpp when contest-definition loading
// moved into AppController.
QString findContestDefinitionsDir()
{
    const QString besideBinary = QCoreApplication::applicationDirPath() + QStringLiteral("/resources/contest_definitions");
    if (QDir(besideBinary).exists()) {
        return besideBinary;
    }
#ifdef CONTESTPROGRAMM_SOURCE_DIR
    const QString besideSource = QStringLiteral(CONTESTPROGRAMM_SOURCE_DIR) + QStringLiteral("/resources/contest_definitions");
    if (QDir(besideSource).exists()) {
        return besideSource;
    }
#endif
    return QString();
}

// ON4KST's public server. Not a ContestSettings field: it is a fixed
// public service (unlike the CAT rig, which is on the operator's own
// machine), so only credentials are configurable, per the existing
// schema.
const QString kOn4kstHost = QStringLiteral("www.on4kst.org");
constexpr quint16 kOn4kstPort = 23001;

} // namespace

AppController::AppController(QObject* parent)
    : QObject(parent)
    , m_dupeChecker(m_database)
    , m_multiplierTracker(m_database)
    , m_callsignLocatorLookup(m_database, this)
    , m_broadcastPublisher(this)
    , m_radioInfoTimer(new QTimer(this))
    , m_on4kstFeedModel(m_geoFilter, m_dupeChecker)
    , m_clusterFeedModel(m_geoFilter, m_dupeChecker)
{
    // Der Zähler holt sich das Land aus derselben Liste, die auch die
    // Karte benutzt -- eine Liste, ein Stand.
    m_multiplierTracker.setCountryIndex(&m_countryIndex);
    // Terrain line-of-sight (Phase 2) -- fixed at 144 MHz for now: this
    // codebase has one shared GeoFilter across both spot feeds/bands
    // (see GeoFilter.h's own setTerrainDataManager() comment on what a
    // per-band-live frequency would need instead), and 144 MHz is the
    // wider/more conservative first-Fresnel-zone case of the two VHF/UHF
    // bands this project targets (144/432 MHz) -- a path Clear at 144
    // MHz is also Clear at 432 MHz, never the reverse, so this never
    // hides a 432 MHz candidate that would actually have been fine.
    m_geoFilter.setTerrainDataManager(&m_terrainDataManager, 144.0);

    connect(&m_on4kstClient, &On4kstClient::spotReceived, &m_on4kstFeedModel, &ChatFeedModel::addCandidate);
    connect(&m_on4kstClient, &On4kstClient::chatLineReceived, &m_on4kstFeedModel, &ChatFeedModel::addCandidate);
    connect(&m_dxClusterClient, &DxClusterClient::spotReceived, &m_clusterFeedModel, &ChatFeedModel::addCandidate);

    // km und Grad auch fuer Zeilen ohne Locator (StationLocatorDirectory).
    m_locatorDirectory.setContestLogLookup([this](const QString& call) {
        const auto known = m_database.knownExchangeForCallsign(call, m_settings.activeContestId);
        return known ? known->gridSquare : QString();
    });
    m_locatorDirectory.setFallbackLookup([this](const QString& call) {
        if (const auto earlier = m_database.lastKnownGridForCallsign(call)) {
            return *earlier;
        }
        const auto imported = m_database.importedLocatorForCallsign(call);
        return imported ? imported->grid : QString();
    });
    m_on4kstFeedModel.setLocatorDirectory(&m_locatorDirectory);
    m_clusterFeedModel.setLocatorDirectory(&m_locatorDirectory);
    connect(&m_on4kstClient, &On4kstClient::userLocatorReceived, &m_locatorDirectory,
            &StationLocatorDirectory::addFromUserList);
    connect(&m_locatorDirectory, &StationLocatorDirectory::userListChanged, &m_on4kstFeedModel,
            &ChatFeedModel::refreshKnownGrids);
    connect(&m_locatorDirectory, &StationLocatorDirectory::userListChanged, &m_clusterFeedModel,
            &ChatFeedModel::refreshKnownGrids);

    m_on4kstFeedModel.setMultiplierTracker(&m_multiplierTracker);
    m_clusterFeedModel.setMultiplierTracker(&m_multiplierTracker);
    m_on4kstFeedModel.setRecentPropagationTracker(&m_propagationTracker);
    m_clusterFeedModel.setRecentPropagationTracker(&m_propagationTracker);

    // BroadcastPublisher's <RadioInfo> half -- on every CAT change, plus
    // the periodic heartbeat below, mirroring N1MM's own documented
    // cadence (see BroadcastPublisher.h's class comment).
    connect(&m_rigctldClient, &RigctldClient::frequencyChanged, this, &AppController::publishRadioInfoNow);
    connect(&m_rigctldClient, &RigctldClient::modeChanged, this, &AppController::publishRadioInfoNow);
    connect(&m_rigctldClient, &RigctldClient::pttChanged, this, &AppController::publishRadioInfoNow);
    m_radioInfoTimer->setInterval(kRadioInfoIntervalMs);
    connect(m_radioInfoTimer, &QTimer::timeout, this, &AppController::publishRadioInfoNow);
    m_radioInfoTimer->start();

    // rotctld on demand: the slot's own client dials first, so an
    // operator's own rotctld is always preferred; only a refused dial
    // (state back to Disconnected) starts ours. When ours exits, the
    // client's retries bring it back after a cool-down, with Hamlib's
    // reason surfaced through rotctldFailed().
    connect(&m_rotor1, &RotctldClient::stateChanged, this,
            [this] { superviseRotctld(1, m_rotor1.state() == RotctldClient::State::Disconnected); });
    connect(&m_rotor2, &RotctldClient::stateChanged, this,
            [this] { superviseRotctld(2, m_rotor2.state() == RotctldClient::State::Disconnected); });
    // rigctld on demand, same arrangement as the rotors above: the CAT
    // client dials first, so an operator's own rigctld is always
    // preferred; only a refused dial starts ours.
    connect(&m_rigctldClient, &RigctldClient::stateChanged, this,
            [this] { superviseRigctld(m_rigctldClient.state() == RigctldClient::State::Disconnected); });
    connect(&m_rigctld, &RigctldProcess::exited, this, [this](int code, const QString& stderrText) {
        if (m_rigctldStopping) {
            return; // our own stopRigctld()
        }
        m_rigctldLaunch = RigctldLaunch();
        m_rigctldFailedAt = QDateTime::currentDateTimeUtc();
        emit rigctldFailed(stderrText.isEmpty() ? QStringLiteral("rigctld beendet (Code %1)").arg(code) : stderrText);
    });
    connect(&m_rotctld1, &RotctldProcess::exited, this, [this](int code, const QString& stderrText) {
        if (m_rotctldStoppingSlot == 1) {
            return; // our own stopRotctld()
        }
        m_rotctldLaunch1 = RotctldLaunch();
        m_rotctldFailedAt1 = QDateTime::currentDateTimeUtc();
        emit rotctldFailed(1, stderrText.isEmpty() ? QStringLiteral("rotctld beendet (Code %1)").arg(code) : stderrText);
    });
    connect(&m_rotctld2, &RotctldProcess::exited, this, [this](int code, const QString& stderrText) {
        if (m_rotctldStoppingSlot == 2) {
            return; // our own stopRotctld()
        }
        m_rotctldLaunch2 = RotctldLaunch();
        m_rotctldFailedAt2 = QDateTime::currentDateTimeUtc();
        emit rotctldFailed(2, stderrText.isEmpty() ? QStringLiteral("rotctld beendet (Code %1)").arg(code) : stderrText);
    });
}

std::optional<AppController::RotctldLaunch> AppController::rotctldLaunchFor(const ContestSettings& settings, int slot)
{
    const bool enabled = slot == 1 ? settings.rotor1Enabled : settings.rotor2Enabled;
    const QString host = (slot == 1 ? settings.rotor1Host : settings.rotor2Host).trimmed();
    const QString device = (slot == 1 ? settings.rotor1Device : settings.rotor2Device).trimmed();
    const bool loopback = host == QStringLiteral("127.0.0.1") || host == QStringLiteral("::1")
                          || host.compare(QStringLiteral("localhost"), Qt::CaseInsensitive) == 0;
    if (!enabled || device.isEmpty() || !loopback) {
        return std::nullopt;
    }
    RotctldLaunch launch;
    launch.hamlibModel = slot == 1 ? settings.rotor1HamlibModel : settings.rotor2HamlibModel;
    launch.device = device;
    launch.baud = slot == 1 ? settings.rotor1Baud : settings.rotor2Baud;
    launch.port = static_cast<quint16>(slot == 1 ? settings.rotor1Port : settings.rotor2Port);
    return launch;
}

bool AppController::rotctldRunning(int slot) const
{
    return (slot == 1 ? m_rotctld1 : m_rotctld2).isRunning();
}

void AppController::stopRotctld(int slot)
{
    // stop() waits for the exit, so exited() fires from inside it --
    // flagged, so it is not taken for a failure (no cool-down, no
    // message).
    RotctldProcess& process = slot == 1 ? m_rotctld1 : m_rotctld2;
    m_rotctldStoppingSlot = slot;
    process.stop();
    m_rotctldStoppingSlot = 0;
    (slot == 1 ? m_rotctldLaunch1 : m_rotctldLaunch2) = RotctldLaunch();
}

std::optional<AppController::RigctldLaunch> AppController::rigctldLaunchFor(const ContestSettings& settings)
{
    const QString host = settings.rigctldHost.trimmed();
    const QString device = settings.rigctldDevice.trimmed();
    const bool loopback = host == QStringLiteral("127.0.0.1") || host == QStringLiteral("::1")
                          || host.compare(QStringLiteral("localhost"), Qt::CaseInsensitive) == 0;
    // No device named means "the operator runs rigctld their own way"
    // -- the one deliberate way to switch this off, same as the rotor.
    if (device.isEmpty() || !loopback) {
        return std::nullopt;
    }
    RigctldLaunch launch;
    launch.hamlibModel = settings.rigctldHamlibModel;
    launch.device = device;
    launch.baud = settings.rigctldBaud;
    launch.port = static_cast<quint16>(settings.rigctldPort);
    return launch;
}

bool AppController::rigctldRunning() const
{
    return m_rigctld.isRunning();
}

void AppController::stopRigctld()
{
    // stop() waits for the exit, so exited() fires from inside it --
    // flagged, so it is not taken for a failure (no cool-down, no
    // message).
    m_rigctldStopping = true;
    m_rigctld.stop();
    m_rigctldStopping = false;
    m_rigctldLaunch = RigctldLaunch();
}

bool AppController::geraetDirekt() const
{
    return m_geraetImWirt && rigctldLaunchFor(m_settings).has_value();
}

void AppController::setGeraetImWirt(quint16 mitlesenPort, quint16 eigenerPort)
{
    m_geraetImWirt = true;
    m_mitlesenPort = mitlesenPort;
    m_eigenerPortImWirt = eigenerPort;
    if (m_database.isOpen()) {
        richteCatEin();
    }
}

void AppController::superviseRigctld(bool mayStart)
{
    std::optional<RigctldLaunch> wanted = rigctldLaunchFor(m_settings);
    const bool direkt = geraetDirekt();
    if (direkt) {
        if (m_mitlesenPort != 0) {
            wanted.reset(); // der Wirt haelt den Anschluss schon
        } else {
            wanted->port = m_eigenerPortImWirt;
        }
    }

    if (!wanted) {
        if (m_rigctld.isRunning()) {
            stopRigctld();
        }
        m_rigctldLaunch = RigctldLaunch();
        return;
    }
    if (m_rigctld.isRunning()) {
        if (m_rigctldLaunch == *wanted) {
            return;
        }
        // Started with other settings: gone, and the client's next
        // failed dial brings a fresh one.
        stopRigctld();
    }
    if (!mayStart || !(direkt || m_rigctldSelbstStarten)) {
        return;
    }
    // Im Wirt kein Dauerfehler, wenn das Geraet aus oder abgesteckt ist:
    // einmal sagen, dann warten, bis der Anschluss wieder da ist.
    if (direkt && wanted->device.startsWith(QStringLiteral("/dev/")) && !QFileInfo::exists(wanted->device)) {
        if (!m_anschlussFehltGemeldet) {
            m_anschlussFehltGemeldet = true;
            emit rigctldFailed(QStringLiteral("Funkgerät nicht gefunden: %1 (aus oder USB ab)").arg(wanted->device));
        }
        return;
    }
    m_anschlussFehltGemeldet = false;
    // A rigctld that just died (a serial port that is not there, a
    // baud rate the radio disagrees with) is not restarted every three
    // seconds with the client's retries.
    constexpr qint64 kRestartCoolDownSecs = 30;
    if (m_rigctldFailedAt.isValid()
        && m_rigctldFailedAt.secsTo(QDateTime::currentDateTimeUtc()) < kRestartCoolDownSecs) {
        return;
    }
    QString error;
    if (!m_rigctld.start(wanted->hamlibModel, wanted->device, wanted->baud, wanted->port, &error)) {
        m_rigctldFailedAt = QDateTime::currentDateTimeUtc();
        emit rigctldFailed(error);
        return;
    }
    m_rigctldLaunch = *wanted;
}

void AppController::superviseRotctld(int slot, bool mayStart)
{
    RotctldProcess& process = slot == 1 ? m_rotctld1 : m_rotctld2;
    RotctldLaunch& current = slot == 1 ? m_rotctldLaunch1 : m_rotctldLaunch2;
    QDateTime& failedAt = slot == 1 ? m_rotctldFailedAt1 : m_rotctldFailedAt2;
    const std::optional<RotctldLaunch> wanted = rotctldLaunchFor(m_settings, slot);

    if (!wanted) {
        if (process.isRunning()) {
            stopRotctld(slot);
        }
        current = RotctldLaunch();
        return;
    }
    if (process.isRunning()) {
        if (current == *wanted) {
            return;
        }
        // Started with other settings: gone, and the client's next
        // failed dial brings a fresh one.
        stopRotctld(slot);
    }
    if (!mayStart) {
        return;
    }
    // A rotctld that just died (a serial port that is not there) is
    // not restarted every three seconds with the client's retries.
    constexpr qint64 kRestartCoolDownSecs = 30;
    if (failedAt.isValid() && failedAt.secsTo(QDateTime::currentDateTimeUtc()) < kRestartCoolDownSecs) {
        return;
    }
    QString error;
    if (!process.start(wanted->hamlibModel, wanted->device, wanted->baud, wanted->port, &error)) {
        failedAt = QDateTime::currentDateTimeUtc();
        emit rotctldFailed(slot, error);
        return;
    }
    current = *wanted;
}

AppController::~AppController()
{
    vorDemBeenden();
}

void AppController::vorDemBeenden()
{
    // Zuerst die Leitungen kappen. Wer gleich rotctld und rigctld beendet,
    // verliert die Verbindung zu ihnen, und die Aufsicht wuerde sie
    // sofort neu starten -- im Destruktor auf schon abgebauten Mitgliedern
    // (SIGSEGV in RigctldProcess::start, gemessen 2026-11-07).
    disconnect(&m_rigctldClient, nullptr, this, nullptr);
    disconnect(&m_rotor1, nullptr, this, nullptr);
    disconnect(&m_rotor2, nullptr, this, nullptr);
    if (m_logBackup && m_database.isOpen()) {
        m_logBackup->backupNow(false);
    }
    // Our rotctld/rigctld processes go with us -- stopped here, while
    // the members their exited() handlers touch still exist.
    stopRotctld(1);
    stopRotctld(2);
    stopRigctld();
}

bool AppController::openDatabase(const QString& path, QString* errorOut)
{
    if (!m_database.open(path)) {
        if (errorOut) {
            *errorOut = m_database.lastError();
        }
        return false;
    }

    m_settings.loadFrom(m_database);
    m_transverter = TransverterSetup::load(m_database);
    // Was eine hart beendete Sitzung zurueckgelassen hat, geht zuerst weg --
    // sonst haelt es Port und Schnittstelle, auch gegen Longpaths CAT-Server.
    {
        const QDir ordner = QFileInfo(path).dir();
        const QString rig = ordner.filePath(QStringLiteral("rigctld.pid"));
        const QString rotor1 = ordner.filePath(QStringLiteral("rotctld1.pid"));
        const QString rotor2 = ordner.filePath(QStringLiteral("rotctld2.pid"));
        raeumeVerwaistenHelfer(rig, QStringLiteral("rigctld"), m_settings.rigctldPort);
        raeumeVerwaistenHelfer(rig, QStringLiteral("rigctld"), m_eigenerPortImWirt);
        raeumeVerwaistenHelfer(rotor1, QStringLiteral("rotctld"), m_settings.rotor1Port);
        raeumeVerwaistenHelfer(rotor2, QStringLiteral("rotctld"), m_settings.rotor2Port);
        m_rigctld.setZettel(rig);
        m_rotctld1.setZettel(rotor1);
        m_rotctld2.setZettel(rotor2);
    }
    // Backups live beside the database itself ("backups/" next to the
    // .sqlite), where a rescue after a crash looks first.
    // Das Journal liegt neben der Datenbank und trägt denselben Namen
    // mit der Endung .adi -- wer nach einem Unglück sucht, findet es
    // dort, ohne ein Verzeichnis tiefer zu gehen.
    m_qsoJournal = std::make_unique<QsoJournal>(
        QFileInfo(path).dir().filePath(QFileInfo(path).completeBaseName() + QStringLiteral("-journal.adi")));
    if (m_logBackup == nullptr) {
        m_logBackup = new LogBackup(m_database, QFileInfo(path).dir().filePath(QStringLiteral("backups")), this);
        // The second copy's folder (a stick, a cloud folder) is a
        // settings-table key of its own, set from Datei > Zweiter
        // Sicherungsordner.
        m_logBackup->setMirrorDirectory(m_database.settingValue(QStringLiteral("backup_mirror_dir")));
        m_logBackup->start();
    }
    loadAvailableContestDefinitions();
    if (m_settings.activeContestId.isEmpty() && !m_availableContestDefinitions.isEmpty()) {
        // ── Womit eine frische Datenbank anfaengt ────────────────────
        //
        // Zwei Bedingungen, und die Reihenfolge ist die Aussage:
        //
        //   1. ein UKW-Contest (144 oder 432). Dieses Programm ist
        //      dafuer gebaut; die Kurzwellenconteste kamen am
        //      2026-10-23 dazu und sollen den ersten Start nicht
        //      uebernehmen, bloss weil „arrl_dx_cw.json" im Ordner
        //      vorne steht.
        //   2. alle Betriebsarten, nicht eine einzelne -- sonst
        //      landet ein neuer Betrieb im Marconi Memorial und damit
        //      in CW.
        //   3. ein CONTEST, kein Alltagslog. Das Alltagslog hat alle
        //      Baender und alle Betriebsarten und passt damit auf die
        //      ersten beiden Bedingungen besser als jeder Contest --
        //      ohne diese dritte startet ein neuer Betrieb in einem
        //      Buch statt in einem Contest.
        //
        // Vorher stand hier nur die zweite. Sie reichte, solange alle
        // Regeln UKW waren.
        m_settings.activeContestId = m_availableContestDefinitions.first().id();
        const auto istUkw = [](const ContestDefinition& def) {
            return def.bands().contains(QStringLiteral("144"))
                || def.bands().contains(QStringLiteral("432"));
        };
        for (const ContestDefinition& def : m_availableContestDefinitions) {
            if (istUkw(def) && def.modes().isEmpty() && !def.isEverydayLog()) {
                m_settings.activeContestId = def.id();
                break;
            }
        }
    }

    applyNetworkSettings();
    return true;
}

void AppController::setSettings(const ContestSettings& settings)
{
    // Neuer eigener Locator: das LAUFENDE Log neu vermessen (nur dieses --
    // aeltere Logs wurden an anderen Standorten gefuehrt und behalten ihre
    // Entfernungen). Siehe ContestDatabase::recomputeDistances.
    const QString oldGrid = m_settings.ownGrid.trimmed().toUpper();
    const QString newGrid = settings.ownGrid.trimmed().toUpper();
    if (newGrid != oldGrid && isValidGridSquare(newGrid) && !settings.activeContestId.isEmpty()) {
        m_database.recomputeDistances(settings.activeContestId, newGrid);
    }
    m_settings = settings;
    m_settings.saveTo(m_database);
    applyNetworkSettings();
}

void AppController::loadAvailableContestDefinitions()
{
    m_availableContestDefinitions.clear();
    QSet<QString> seenIds;
    // Leer, wenn das Verzeichnis nicht gefunden wurde -- dann bleiben
    // nur die selbst angelegten Contests weiter unten (ein leerer Pfad
    // an QDir wäre das Arbeitsverzeichnis, also irgendwelche JSON).
    const QString dir = findContestDefinitionsDir();
    const QStringList files = dir.isEmpty()
        ? QStringList()
        : QDir(dir).entryList(QStringList{QStringLiteral("*.json")}, QDir::Files, QDir::Name);
    for (const QString& fileName : files) {
        QString error;
        ContestDefinition def = ContestDefinition::loadFromFile(dir + QLatin1Char('/') + fileName, &error);
        if (!def.isValid()) {
            continue;
        }
        // Prefer a ContestRulesEditor-saved override for this contest
        // id, if one exists (see ContestDefinition::overrideFilePath
        // and the plan's "Änderung zusätzlich möglich wenn falsch"
        // note). Falls back to the shipped definition on any load
        // failure -- e.g. a hand-corrupted override file -- rather
        // than silently dropping the contest from the list.
        const QString overridePath = ContestDefinition::overrideFilePath(def.id());
        if (QFile::exists(overridePath)) {
            QString overrideError;
            ContestDefinition overrideDef = ContestDefinition::loadFromFile(overridePath, &overrideError);
            if (overrideDef.isValid()) {
                def = overrideDef;
            }
        }
        m_availableContestDefinitions.append(def);
        seenIds.insert(def.id());
    }

    // Contests the operator invented themselves (ContestRulesEditor's
    // "Neuer Contest") have no shipped file at all -- they exist only
    // as an override. They come after the shipped ones, so the
    // "first all-mode contest" a fresh database starts in stays one of
    // ours.
    const QStringList overrideFiles =
        QDir(ContestDefinition::overrideDirectory())
            .entryList(QStringList{QStringLiteral("*.json")}, QDir::Files, QDir::Name);
    for (const QString& fileName : overrideFiles) {
        QString error;
        const ContestDefinition def = ContestDefinition::loadFromFile(
            ContestDefinition::overrideDirectory() + QLatin1Char('/') + fileName, &error);
        if (!def.isValid() || seenIds.contains(def.id())) {
            continue;
        }
        m_availableContestDefinitions.append(def);
        seenIds.insert(def.id());
    }
}

void AppController::reloadContestDefinitions()
{
    loadAvailableContestDefinitions();
    if (const ContestDefinition* def = findContestDefinition(m_settings.activeContestId)) {
        m_multiplierTracker.recompute(m_settings.activeContestId, *def);
    }
    emit contestDefinitionsChanged();
}

RotctldClient* AppController::rotorForSlot(ContestSettings::RotorSlot slot)
{
    if (slot == ContestSettings::RotorSlot::Slot1 && m_settings.rotor1Enabled) {
        return &m_rotor1;
    }
    if (slot == ContestSettings::RotorSlot::Slot2 && m_settings.rotor2Enabled) {
        return &m_rotor2;
    }
    return nullptr;
}

RotctldClient* AppController::activeRotorForBand(const QString& band)
{
    if (band == QStringLiteral("144")) {
        return rotorForSlot(m_settings.band144RotorSlot);
    }
    if (band == QStringLiteral("432")) {
        return rotorForSlot(m_settings.band432RotorSlot);
    }
    if (band == QStringLiteral("1296")) {
        // Shares one of the two rotor slots -- no third rotor. See
        // ContestSettings::band1296RotorSlot.
        return rotorForSlot(m_settings.band1296RotorSlot);
    }
    // Alles andere -- Kurzwelle, 6 m, 4 m, die Mikrowellenbänder. Bis
    // 2026-09-23 gab es hier nur nullptr: auf Kurzwelle drehte kein
    // Rotor mit, egal was angeschlossen war. Vorgabe bleibt None.
    return rotorForSlot(m_settings.bandOtherRotorSlot);
}

const ContestDefinition* AppController::findContestDefinition(const QString& contestId) const
{
    for (const ContestDefinition& def : m_availableContestDefinitions) {
        if (def.id() == contestId) {
            return &def;
        }
    }
    return nullptr;
}

namespace {

// Pruefstaende (QStandardPaths-Pruefmodus, siehe tests/Pruefmodus.cpp)
// waehlen die Hamlib-Standardports nie an: dort lauscht am Rechner des
// Betreibers das echte rigctld/rotctld, und mit den Vorgaben aus
// ContestSettings traf jede frisch geoeffnete Datenbank das Funkgeraet.
// Ein leerer Host heisst fuer beide Clients "kein Ziel"; Fake-Server auf
// freien Ports laufen unveraendert. Im Programm ist der Pruefmodus aus.
QString geraeteHost(const QString& host, int port)
{
    const ContestSettings vorgabe;
    const bool standardPort = port == vorgabe.rigctldPort || port == vorgabe.rotor1Port
                              || port == vorgabe.rotor2Port || port == AppController::kRigctldPortImWirt;
    return standardPort && QStandardPaths::isTestModeEnabled() ? QString() : host;
}

} // namespace

void AppController::richteCatEin()
{
    const bool direkt = geraetDirekt();
    const quint16 port = !direkt ? static_cast<quint16>(m_settings.rigctldPort)
                         : m_mitlesenPort != 0 ? m_mitlesenPort
                                               : m_eigenerPortImWirt;
    const QString rigHost = geraeteHost(m_settings.rigctldHost, port);
    // Vor dem Anwaehlen: beim ersten Verbinden geht schon die
    // Keyer-Geschwindigkeit ans Geraet.
    m_rigctldClient.setTastenErlaubt(!direkt);
    // A rigctld of ours that the new settings no longer want (or want
    // with other arguments) goes; starting one is left to the client's
    // own failed dial -- see the constructor.
    m_rigctldClient.setTarget(rigHost, port);
    superviseRigctld(false);
    if (!rigHost.isEmpty() && !m_rigctldClient.isConnected()) {
        m_rigctldClient.connectToRig();
    }
}

void AppController::applyNetworkSettings()
{
    m_geoFilter.setOwnGrid(m_settings.ownGrid);
    m_geoFilter.setRadiusKm(m_settings.radiusKm);
    // Re-runs every already-requested candidate's terrain classification
    // against the (possibly just-changed) own grid/elevation/antenna
    // height -- does NOT re-fetch already-loaded SRTM tiles, only the
    // cheap profile+classification step (see TerrainDataManager's own
    // doc comment).
    m_terrainDataManager.setOwnStation(m_settings.ownGrid, m_settings.ownElevationM, m_settings.antennaHeightM);
    m_weatherClient.setOwnGrid(m_settings.ownGrid);
    m_on4kstFeedModel.setActiveContest(m_settings.activeContestId);
    m_clusterFeedModel.setActiveContest(m_settings.activeContestId);

    if (const ContestDefinition* def = findContestDefinition(m_settings.activeContestId)) {
        m_multiplierTracker.recompute(m_settings.activeContestId, *def);
        // "Worked" in the feeds is per band (see ChatFeedModel's class
        // comment) -- the models need the contest's band list for it.
        m_on4kstFeedModel.setContestBands(def->bands());
        m_clusterFeedModel.setContestBands(def->bands());
    }

    // Der Wasserfall haengt an derselben Adresse wie der uebrige
    // TCI-Verkehr. AUS bleibt AUS: ohne den Schalter wird nicht einmal
    // eine Verbindung versucht, damit ein Logbuch ohne Longpath keine
    // Leitung aufmacht, die niemand bestellt hat.
    m_spectrumClient.setEndpunkt(m_settings.tciHost,
                                 static_cast<quint16>(m_settings.tciPort));
    if (m_settings.spectrumEnabled) {
        m_spectrumClient.starten();
    } else {
        m_spectrumClient.beenden();
    }

    richteCatEin();

    // A disabled slot is never dialed -- and is actively hung up if it
    // was connected before the operator just disabled it (a live
    // settings-save toggle, not only the startup path) -- matching
    // "does not exist" rather than "exists but idle".
    // A rotctld of ours that the new settings no longer want (or want
    // with other arguments) goes first; starting one is left to the
    // client's own failed dial -- see the constructor.
    superviseRotctld(1, false);
    superviseRotctld(2, false);
    if (m_settings.rotor1Enabled) {
        const QString host = geraeteHost(m_settings.rotor1Host, m_settings.rotor1Port);
        m_rotor1.setTarget(host, static_cast<quint16>(m_settings.rotor1Port));
        if (!host.isEmpty() && !m_rotor1.isConnected()) {
            m_rotor1.connectToRotor();
        }
    } else if (m_rotor1.isConnected()) {
        m_rotor1.disconnectFromRotor();
    }
    if (m_settings.rotor2Enabled) {
        const QString host = geraeteHost(m_settings.rotor2Host, m_settings.rotor2Port);
        m_rotor2.setTarget(host, static_cast<quint16>(m_settings.rotor2Port));
        if (!host.isEmpty() && !m_rotor2.isConnected()) {
            m_rotor2.connectToRotor();
        }
    } else if (m_rotor2.isConnected()) {
        m_rotor2.disconnectFromRotor();
    }

    // ON4KST needs real credentials to be worth dialing out for. Per
    // the plan's own "Offene Punkte": live-server verification is a
    // deliberate separate manual step for the operator, with real
    // credentials -- this program does not attempt it on its own with
    // placeholder/empty settings.
    if (!m_settings.on4kstUsername.isEmpty() && !m_on4kstClient.isConnected()) {
        m_on4kstClient.connectAndLogin(kOn4kstHost, kOn4kstPort,
                                        m_settings.on4kstUsername, m_settings.on4kstPassword);
    }

    // Classic DX cluster: no fixed public host (see ContestSettings.h),
    // so only dial out once the operator has actually configured one --
    // same "no attempt with placeholder/empty settings" reasoning as
    // ON4KST above. Needs a callsign too (cluster login is "send your
    // callsign back", not credentials).
    if (!m_settings.clusterHost.isEmpty() && !m_settings.ownCallsign.isEmpty() && !m_dxClusterClient.isConnected()) {
        m_dxClusterClient.connectToCluster(m_settings.clusterHost, static_cast<quint16>(m_settings.clusterPort),
                                            m_settings.ownCallsign);
    }

    m_broadcastPublisher.setEnabled(m_settings.broadcastEnabled);
    m_broadcastPublisher.setTarget(m_settings.broadcastHost, static_cast<quint16>(m_settings.broadcastPort));

    // ── Mitschnitt nach den Einstellungen ────────────────────────────
    //
    // Start und Stopp hier, nicht in der Oberflaeche: wird der Haken
    // mitten im Contest gesetzt, soll ab dann mitgeschnitten werden,
    // ohne Neustart. Umgekehrt beendet ein Wegnehmen die laufende
    // Aufnahme ordentlich -- die Groessenfelder der WAV-Datei stimmen
    // erst nach dem Schliessen.
    {
        QsoAudioRecorder::Settings as;
        as.folder         = m_settings.audioRecordFolder;
        as.rollMinutes    = m_settings.audioRecordRollMinutes;
        as.minFreePercent = m_settings.audioRecordMinFreePercent;
        m_audioRecorder.setSettings(as);
        m_audioCapture.setRecorder(&m_audioRecorder);

        const bool soll = m_settings.audioRecordEnabled
                          && !m_settings.audioRecordFolder.trimmed().isEmpty();
        const bool laeuft = m_audioCapture.isRunning();

        if (!soll && laeuft) {
            m_audioCapture.stop();
            m_audioRecorder.stop();
        } else if (soll && !laeuft) {
            QString fehler;
            // Reihenfolge: erst das Geraet (es nennt Rate und Kanaele,
            // die der Mitschneider VOR dem Oeffnen der Datei braucht),
            // dann die Aufnahme. Andersherum stuende im WAV-Kopf eine
            // geratene Rate.
            if (!m_audioCapture.start(m_settings.audioRecordDevice, &fehler)) {
                emit audioRecordingProblem(fehler);
            } else if (!m_audioRecorder.start(&fehler)) {
                m_audioCapture.stop();
                emit audioRecordingProblem(fehler);
            }
        } else if (soll && laeuft && m_audioCapture.deviceName() != m_settings.audioRecordDevice
                   && !m_settings.audioRecordDevice.trimmed().isEmpty()) {
            // Geraetewechsel bei laufender Aufnahme: die alte Datei
            // ordentlich abschliessen, dann neu aufmachen. Ein Wechsel
            // in derselben Datei waere ein Formatwechsel mitten im
            // WAV-Kopf.
            m_audioCapture.stop();
            m_audioRecorder.stop();
            QString fehler;
            if (!m_audioCapture.start(m_settings.audioRecordDevice, &fehler)
                || !m_audioRecorder.start(&fehler)) {
                m_audioCapture.stop();
                emit audioRecordingProblem(fehler);
            }
        }
    }

    // Tier 3 of callsign->grid autofill (core/CallsignLocatorLookup.h) --
    // kept in sync here rather than only at startup, so a mid-session
    // Settings save (e.g. the operator entering QRZ credentials for the
    // first time) takes effect on the very next lookup.
    m_callsignLocatorLookup.setProviderSettings(m_settings.callbookProvider, m_settings.callbookUsername,
                                                 m_settings.callbookPassword);
}

void AppController::publishQso(const QsoRecord& record)
{
    const ContestDefinition* def = findContestDefinition(record.contestId);
    const QString contestName = def ? def->id() : record.contestId;
    m_broadcastPublisher.publishContact(record, m_settings.ownCallsign, contestName);

    // Dieselbe Stelle, derselbe Augenblick: der Mitschnitt bekommt
    // eine Indexzeile mit der Sekunde IM Mitschnitt. Ein Mitschnitt
    // von acht Stunden, in dem man eine Verbindung suchen muss, ist
    // wertlos. Ohne laufende Aufnahme ist der Ruf ein Leerlauf -- das
    // Logprogramm soll nicht wissen muessen, ob mitgeschnitten wird.
    // timestampUtc ist in QsoRecord ein ISO-8601-TEXT, kein QDateTime.
    m_audioRecorder.markQso(record.callsign, record.band, record.mode,
                            QDateTime::fromString(record.timestampUtc, Qt::ISODate));
}

void AppController::publishRadioInfoNow()
{
    // On the air, not the rig's IF -- see transverter().
    m_broadcastPublisher.publishRadioInfo(m_settings.ownCallsign, m_transverter.rfFrequencyHz(m_rigctldClient.frequencyHz()),
                                           m_rigctldClient.mode(), m_rigctldClient.pttActive());
}

} // namespace Contestprogramm
