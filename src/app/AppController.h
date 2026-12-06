#pragma once

#include "app/ContestSettings.h"
#include "core/BroadcastPublisher.h"
#include "core/QsoAudioCapture.h"
#include "core/QsoAudioRecorder.h"
#include "core/CallsignLocatorLookup.h"
#include "core/CountryPrefixIndex.h"
#include "core/DxClusterClient.h"
#include "core/GeoFilter.h"
#include "core/On4kstClient.h"
#include "core/StationLocatorDirectory.h"
#include "core/RecentPropagationTracker.h"
#include "core/RigctldClient.h"
#include "core/SpectrumClient.h"
#include "core/RotctldClient.h"
#include "core/RigctldProcess.h"
#include "core/RotctldProcess.h"
#include "core/Transverter.h"
#include "core/WeatherClient.h"
#include "core/terrain/TerrainDataManager.h"
#include "data/ContestDatabase.h"
#include "data/LogBackup.h"
#include "data/QsoJournal.h"
#include "data/ContestDefinition.h"
#include "data/DupeChecker.h"
#include "data/MultiplierTracker.h"
#include "data/QsoRecord.h"
#include "models/ChatFeedModel.h"

#include <QDateTime>
#include <QObject>

#include <memory>
#include <QString>
#include <QVector>

#include <optional>

class QTimer;

namespace Contestprogramm {

// Owns the pieces that used to be wired directly inside MainWindow /
// main.cpp: the database connection, the dupe checker, the multiplier
// tracker, the three network clients (RigctldClient for CAT,
// On4kstClient for ON4KST chat/spots, DxClusterClient for a classic
// telnet DX cluster -- a second, independent spot source), two more
// RotctldClient instances (Kern-Welle 2 -- two independent rotor
// "slots", each optional and freely relabelable, see
// ContestSettings::rotor1Enabled/-Label etc. and activeRotorForBand()),
// the GeoFilter that classifies both spot clients' candidates, and the
// two ChatFeedModel
// instances (one per spot source) that present the result. See the
// plan's module table -- AppController "verdrahtet TciClient/
// On4kstClient, DB, GeoFilter, Assistant" (TciClient/Assistant are not
// built in this phase; RigctldClient stands in as the active radio
// source, per the plan's own radio-integration pivot).
//
// MainWindow reaches all of this through one reference instead of
// constructing/wiring each piece itself; MainWindow still owns and
// wires the UI-only pieces (UnifiedLogWidget's entry-row autofill,
// RateMeterWidget, status bar labels) since AppController deliberately
// has no QWidget dependency.
class AppController : public QObject {
    Q_OBJECT

public:
    explicit AppController(QObject* parent = nullptr);
    // A last log copy on the way out (LogBackup::backupNow(false): only
    // when a QSO was written since the previous copy) -- the five-minute
    // timer never sees the QSOs of the final minutes otherwise.
    ~AppController() override;

    // Was beim Beenden geschehen muss: die letzte Sicherung und das Ende
    // der eigenen rotctld/rigctld. Aufruf aus MainWindow::closeEvent()
    // UND aus dem Destruktor, mehrfach ohne Schaden.
    //
    // Der Destruktor allein reicht nicht. Gemessen am 2026-11-07 (Qt 6.11,
    // macOS): Cmd+Q und QCoreApplication::quit() enden über
    // [NSApp terminate:] in exit(), noch innerhalb von closeEvent(). Die
    // Objekte auf dem Stapel von main() werden dabei nie zerstört. Nur
    // der rote Punkt erreicht den Destruktor. closeEvent() läuft auf
    // allen drei Wegen.
    void vorDemBeenden();

    // Opens `path`, loads settings + available ContestDefinitions, and
    // applies them to the network clients/GeoFilter. Returns false and
    // fills `errorOut` (if given) on failure.
    bool openDatabase(const QString& path, QString* errorOut = nullptr);

    /// In Longpath eingebettet ist Longpath der CAT-Server und haelt den
    /// Anschluss. Ein eigener rigctld wuerde ihm beides wegnehmen, sobald
    /// der erste Anruf noch vor dessen Server kommt. Vor openDatabase().
    void setRigctldSelbstStarten(bool darf) { m_rigctldSelbstStarten = darf; }

    /// Wo im Wirt ein eigener rigctld lauscht -- neben seinem CAT-Server
    /// (4532), den Rotoren (4533/4534) und Longpaths Begleitgeraet (4534).
    static constexpr quint16 kRigctldPortImWirt = 4537;

    /// Eingebettet: Ist ein eigenes Funkgeraet eingetragen (Hamlib-Modell
    /// und Anschluss), fragt das Logbuch DIESES, nicht den CAT-Server des
    /// Wirts. `mitlesenPort` ungleich 0: dort laeuft schon ein rigctld
    /// dafuer (der des Wirts) -- nur mitfragen. 0: einen eigenen auf
    /// `eigenerPort` starten. Getastet wird dabei nie. Auch im Betrieb
    /// umschaltbar.
    void setGeraetImWirt(quint16 mitlesenPort = 0, quint16 eigenerPort = kRigctldPortImWirt);

    ContestDatabase& database() { return m_database; }
    // Periodic copies of the database (data/LogBackup.h); created in
    // openDatabase() beside the database file, null before that.
    LogBackup* logBackup() { return m_logBackup; }

    // Die zweite Spur für jedes QSO -- siehe QsoJournal. Nullptr,
    // solange keine Datenbank offen ist.
    QsoJournal* qsoJournal() { return m_qsoJournal.get(); }
    const ContestDatabase& database() const { return m_database; }
    DupeChecker& dupeChecker() { return m_dupeChecker; }
    RigctldClient& rigctldClient() { return m_rigctldClient; }

    // Der Spektrum-Zulauf fuer den Wasserfall (ui/WaterfallWidget.h).
    // Liegt hier und nicht im Fenster, weil er eine Netzverbindung ist
    // wie rigctld -- applyNetworkSettings() schaltet ihn mit.
    SpectrumClient& spectrumClient() { return m_spectrumClient; }
    On4kstClient& on4kstClient() { return m_on4kstClient; }
    DxClusterClient& dxClusterClient() { return m_dxClusterClient; }
    // Two independent rotor slots -- see ContestSettings::rotor1Host/
    // -Port etc. and the plan's Phase 3 "Zwei getrennte Rotoren"
    // section. Both objects always exist regardless of rotor1Enabled/
    // rotor2Enabled (a disabled slot simply never gets connectToRotor()
    // called on it, see applyNetworkSettings) -- "does not exist in the
    // UI" is MainWindow's concern (it adds/removes the RotorWidget), not
    // AppController's.
    RotctldClient& rotor1Client() { return m_rotor1; }
    RotctldClient& rotor2Client() { return m_rotor2; }
    // Tier 2 (imported_locators)/tier 3 (QRZ/HamQTH) of callsign->grid
    // autofill -- see core/CallsignLocatorLookup.h. Owned here alongside
    // the other network-touching core/ objects (On4kstClient etc.);
    // provider/username/password are kept in sync with ContestSettings
    // by applyNetworkSettings(), same as every other credential-bearing
    // client below.
    CallsignLocatorLookup& callsignLocatorLookup() { return m_callsignLocatorLookup; }
    // Which RotctldClient (if any) is responsible for `band` ("144"/
    // "432"/"1296") per ContestSettings::band144RotorSlot etc. Returns
    // nullptr for an unrecognized band, for a band assigned
    // RotorSlot::None, or for a band assigned to a slot that is
    // currently disabled -- callers never need to separately check
    // rotor1Enabled/rotor2Enabled themselves.
    RotctldClient* activeRotorForBand(const QString& band);
    GeoFilter& geoFilter() { return m_geoFilter; }
    // Phase 2 terrain line-of-sight -- see setTerrainDataManager()'s own
    // wiring in the constructor (m_geoFilter consults this already;
    // exposed here too for a future UI consumer, e.g. RotorWidget's own
    // Sperrzone-arc, to query/connect to classificationChanged()
    // directly without going through GeoFilter).
    TerrainDataManager& terrainDataManager() { return m_terrainDataManager; }
    // Rough tropo-ducting indicator (plan's "Wetter-/Tropo-Daten"
    // section) -- own-grid pressure/temperature/humidity from Open-Meteo,
    // kept in sync with ContestSettings::ownGrid by applyNetworkSettings()
    // below, same as every other grid-dependent client here.
    WeatherClient& weatherClient() { return m_weatherClient; }
    // The plan's "Rate-Potenzial aus einem frischen eigenen QSO"
    // refinement -- MainWindow records each logged QSO's band+bearing
    // here (recordQso()); both ChatFeedModel instances are wired to
    // read it (see the constructor) for their own importance scoring.
    RecentPropagationTracker& recentPropagationTracker() { return m_propagationTracker; }
    MultiplierTracker& multiplierTracker() { return m_multiplierTracker; }
    CountryPrefixIndex& countryIndex() { return m_countryIndex; }
    const CountryPrefixIndex& countryIndex() const { return m_countryIndex; }
    // UDP-Contact-Broadcast-Standard (plan section of the same name) --
    // MainWindow calls publishQso() right after a successful
    // ContestDatabase::insertQso(), the one QSO-insert path that
    // already exists (see MainWindow::handleLogRequested). RadioInfo
    // publishing needs no equivalent call from MainWindow: it is wired
    // entirely inside this class, from m_rigctldClient's own signals --
    // see the constructor.
    BroadcastPublisher& broadcastPublisher() { return m_broadcastPublisher; }
    QsoAudioRecorder& audioRecorder() { return m_audioRecorder; }
    QsoAudioCapture&  audioCapture()  { return m_audioCapture; }
    void publishQso(const QsoRecord& record);
    // ON4KST and classic-DX-cluster candidates deliberately do not
    // share one ChatFeedModel -- see ChatFeedModel.h's class comment
    // and the plan's two-feed-panel UI direction ("ON4KST" and
    // "Cluster", not one blended feed).
    ChatFeedModel& on4kstFeedModel() { return m_on4kstFeedModel; }
    ChatFeedModel& clusterFeedModel() { return m_clusterFeedModel; }

    ContestSettings settings() const { return m_settings; }
    // Persists `settings`, then re-applies it to the network clients/
    // GeoFilter (see applyNetworkSettings). This is what
    // MainWindow::openSettingsDialog used to do by hand against
    // ContestDatabase directly.
    void setSettings(const ContestSettings& settings);

    const QVector<ContestDefinition>& availableContestDefinitions() const { return m_availableContestDefinitions; }
    const ContestDefinition* findContestDefinition(const QString& contestId) const;

    // Re-scans resources/contest_definitions/*.json plus any
    // ContestRulesEditor-saved overrides (see ContestDefinition::
    // overrideDirectory()), re-applies the active contest to
    // MultiplierTracker, and emits contestDefinitionsChanged(). Call
    // after a ContestRulesEditor dialog.exec() == Accepted -- the
    // mechanism behind "Änderung zusätzlich möglich wenn falsch"
    // actually reaching the running UI.
    void reloadContestDefinitions();

    // rotctld, started by this program (core/RotctldProcess.h) when a
    // rotor slot needs one: the slot enabled, its host the loopback
    // (someone else's rotctld on another machine is never ours to
    // start) and a device named in the settings. A launch is what the
    // process gets started with; nothing means the slot is left to the
    // operator's own rotctld.
    struct RotctldLaunch {
        int hamlibModel = 0;
        QString device;
        int baud = 0;
        quint16 port = 0;
        bool operator==(const RotctldLaunch&) const = default;
    };
    static std::optional<RotctldLaunch> rotctldLaunchFor(const ContestSettings& settings, int slot);
    bool rotctldRunning(int slot) const;

    // rigctld, the same arrangement for the CAT radio
    // (core/RigctldProcess.h): started only for a loopback host with a
    // device named in the settings, and only after the client's own
    // dial was refused, so an operator already running their own
    // rigctld is never interfered with. Nothing means exactly that --
    // leave the device empty and host/port are all that is used.
    struct RigctldLaunch {
        int hamlibModel = 0;
        QString device;
        int baud = 0;
        quint16 port = 0;
        bool operator==(const RigctldLaunch&) const = default;
    };
    static std::optional<RigctldLaunch> rigctldLaunchFor(const ContestSettings& settings);
    bool rigctldRunning() const;

    // The transverter between rig and antenna (core/Transverter.h),
    // loaded with the database and kept current by MainWindow (its
    // dialog and switch): the <RadioInfo> broadcast carries the
    // frequency on the air, the way N1MM reports through a transverter.
    const TransverterSetup& transverter() const { return m_transverter; }
    void setTransverter(const TransverterSetup& setup) { m_transverter = setup; }

signals:
    // Der Mitschnitt kam nicht zustande oder musste aufhoeren --
    // Tongeraet weg, Ordner nicht schreibbar, Platte fast voll. Ein
    // Mitschnitt, der stumm ausfaellt, ist schlimmer als keiner: man
    // verlaesst sich auf ihn.
    void audioRecordingProblem(const QString& message);

    // A rotctld this program started for `slot` (1 or 2) could not be
    // started or has exited -- `message` is Hamlib's own stderr (a
    // wrong model number, a serial port that is not there).
    void rotctldFailed(int slot, const QString& message);

    // The same for a rigctld this program started -- `message` is
    // Hamlib's own stderr, which is the only place a wrong model
    // number, a missing serial port or a baud rate the radio's menu
    // disagrees with ever says so.
    void rigctldFailed(const QString& message);

    // MainWindow::applyActiveContestDefinition is connected to this so
    // UnifiedLogWidget's dynamic exchange fields (and mode list)
    // immediately reflect a ContestRulesEditor save -- the same
    // "dialog closes, MainWindow re-applies" shape as
    // MainWindow::openSettingsDialog's own follow-up calls, just
    // signal-driven so any future non-modal caller of
    // reloadContestDefinitions() gets the same propagation for free.
    void contestDefinitionsChanged();

private:
    void loadAvailableContestDefinitions();
    // Pushes m_settings into GeoFilter (own grid/radius), RigctldClient
    // (host/port -- connects if a host is set) and ChatFeedModel (active
    // contest for the worked-check), and starts an On4kstClient login
    // if credentials are present. Called once from openDatabase() and
    // again whenever setSettings() changes something relevant.
    void applyNetworkSettings();
    // Connected to m_rigctldClient's frequencyChanged/modeChanged/
    // pttChanged signals -- publishes a <RadioInfo> broadcast reflecting
    // current CAT state on every change. A zero-parameter slot matches
    // all three signals (Qt allows a slot with fewer parameters than
    // the signal it is connected to).
    void publishRadioInfoNow();
    // Resolves a RotorSlot to its RotctldClient -- nullptr for
    // RotorSlot::None or for a slot that is currently disabled. Shared
    // by activeRotorForBand() for all three bands.
    RotctldClient* rotorForSlot(ContestSettings::RotorSlot slot);
    // Keeps the slot's rotctld in step with the settings: stops one
    // that is no longer wanted or was started with other arguments,
    // and -- with `mayStart`, after the slot's own client failed to
    // reach anything -- starts one. See rotctldLaunchFor().
    void superviseRotctld(int slot, bool mayStart);
    // Stops the slot's rotctld without its exit counting as a failure.
    void stopRotctld(int slot);
    // The same pair for the CAT radio's rigctld. See rigctldLaunchFor().
    void superviseRigctld(bool mayStart);
    void stopRigctld();
    // Eingebettet am eigenen Geraet (setGeraetImWirt() und eingetragen).
    bool geraetDirekt() const;
    // Ziel des CAT-Klienten nach Einstellungen und Wirt.
    void richteCatEin();

    ContestSettings m_settings;
    ContestDatabase m_database;
    LogBackup* m_logBackup = nullptr; // owned via QObject parent
    std::unique_ptr<QsoJournal> m_qsoJournal;
    DupeChecker m_dupeChecker; // holds ContestDatabase& -- declared after m_database
    // Rufzeichen -> Land, aus einer cty.dat, die der Bediener selbst
    // lädt (MainWindow: Datei > Länderliste laden). Liegt hier und
    // nicht im Fenster, weil auch der Multiplikator-Zähler sie braucht:
    // mit multiplier_field "dxcc" zählt er Länder.
    CountryPrefixIndex m_countryIndex;
    MultiplierTracker m_multiplierTracker; // holds ContestDatabase& -- declared after m_database
    RigctldClient m_rigctldClient;
    SpectrumClient m_spectrumClient;
    On4kstClient m_on4kstClient;
    DxClusterClient m_dxClusterClient;
    RotctldClient m_rotor1;
    RotctldClient m_rotor2;
    RotctldProcess m_rotctld1;
    RotctldProcess m_rotctld2;
    RigctldProcess m_rigctld;
    RotctldLaunch m_rotctldLaunch1; // what m_rotctld1 runs with; empty when not ours/not running
    RotctldLaunch m_rotctldLaunch2;
    QDateTime m_rotctldFailedAt1; // last failure, for the restart cool-down
    QDateTime m_rotctldFailedAt2;
    int m_rotctldStoppingSlot = 0; // the slot whose rotctld stopRotctld() is ending right now
    RigctldLaunch m_rigctldLaunch;  // what m_rigctld runs with; empty when not ours/not running
    QDateTime m_rigctldFailedAt;    // last failure, for the restart cool-down
    bool m_rigctldStopping = false; // true while our own stopRigctld() is ending it
    bool m_rigctldSelbstStarten = true;
    bool m_geraetImWirt = false;
    quint16 m_mitlesenPort = 0;
    quint16 m_eigenerPortImWirt = kRigctldPortImWirt;
    bool m_anschlussFehltGemeldet = false;
    TransverterSetup m_transverter;
    CallsignLocatorLookup m_callsignLocatorLookup; // holds ContestDatabase& -- declared after m_database
    TerrainDataManager m_terrainDataManager; // declared before m_geoFilter -- setTerrainDataManager() takes its address
    GeoFilter m_geoFilter;
    WeatherClient m_weatherClient;
    RecentPropagationTracker m_propagationTracker;
    BroadcastPublisher m_broadcastPublisher;

    // ── Stundenlanger QSO-Mitschnitt (2026-10-22) ────────────────────
    //
    // Hier und nicht in der Oberflaeche: eine Flaeche darf
    // verschwinden, eine laufende Aufnahme nicht. Dieselbe Begruendung
    // wie bei allem anderen, was weiterlaufen muss, wenn ein Fenster
    // zugeht.
    //
    // Der Mitschneider weiss von keinem Tongeraet (pruefbar ohne
    // eines), der Aufnehmer kennt das Geraet und sonst nichts.
    QsoAudioRecorder m_audioRecorder;
    QsoAudioCapture  m_audioCapture;
    QTimer* m_radioInfoTimer;
    // Bekannte Locatoren fuer km/Grad; die Modelle lesen daraus.
    StationLocatorDirectory m_locatorDirectory;
    // Both hold GeoFilter&/DupeChecker& -- declared after those.
    ChatFeedModel m_on4kstFeedModel;
    ChatFeedModel m_clusterFeedModel;
    QVector<ContestDefinition> m_availableContestDefinitions;
};

} // namespace Contestprogramm
