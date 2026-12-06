#pragma once

#include "core/BandmapModel.h"
#include "core/Transverter.h"
#include "core/SkedList.h"
#include "core/CheckPartialIndex.h"
#include "ui/AnsichtWidget.h"

#include <functional>

#include <QMainWindow>
#include <QSet>
#include <QString>

class QAction;
class QCloseEvent;
class QShortcut;
class QHBoxLayout;
class QVBoxLayout;
class QLabel;
class QLineEdit;
class QMoveEvent;
class QCheckBox;
class QMenu;
class QPushButton;
class QResizeEvent;
class QTimer;

namespace Contestprogramm {

class AppController;
class ContestDefinition;
class BandmapWidget;
class WaterfallWidget;
class ChatPanelWidget;
class SideAreaWidget;
class OnlineScoreboard;
class CheckPartialWidget;
class ContestRulesEditor;
class CwMacroPanel;
class LayoutProfileManager;
class LogTableModel;
class MapWidget;
class MeldungsZeile;
class MultiplierWindow;
class PanelContainerWidget;
class PanelHeaderBar;
class PanelLayoutManager;
class ProfileRail;
class RateMeterWidget;
class LogCheckWindow;
class ReadinessWindow;
class ShortcutsWindow;
class ClockCheck;
class StatisticsWindow;
class RotctldClient;
class RotorWidget;
class SkedPanel;
class SuggestionPanel;
class UnifiedLogWidget;
class UtcClockWidget;

// Wires UnifiedLogWidget (entry row + log history + spot/chat
// candidates, one merged panel -- see ui/UnifiedLogWidget.h) +
// RateMeterWidget + MultiplierWindow to AppController, which owns the
// database, dupe checker, multiplier tracker, RigctldClient,
// On4kstClient, DxClusterClient, GeoFilter and the two ChatFeedModel
// instances (see app/AppController.h). MainWindow itself owns the UI
// widgets and the UI-facing wiring: CAT-radio autofill into
// UnifiedLogWidget (subject to the Run-mode guard below), click-to-fill
// from a spot/chat candidate row, grid-autofill lookups, history-row
// hand-corrections/invalid-toggle (see UnifiedLogWidget's
// historyCallsignEditRequested/historyExchangeRcvdEditRequested/
// historyInvalidToggleRequested), and the status bar labels. Band has
// no dedicated UI control any more (Martin: "band ... bitte weg") --
// MainWindow tracks it internally (m_currentBand, CAT-driven,
// defaulting to the active contest's first band) purely for the data
// that still needs it (dupe scope, Cabrillo/ADIF export, rotor band
// routing) and surfaces it only in the status bar's CAT badge. Mode
// gets the identical later follow-up treatment ("mode wird nicht
// benötigt"): m_currentMode, CAT-driven, defaulting to "SSB" until CAT
// says otherwise, surfaced in that same CAT badge alongside band.
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(AppController& appController, QWidget* parent = nullptr);
    ~MainWindow() override;

    // Der Startcheck fuer einen Wirt ohne dieses Menue (Longpath bettet das
    // Logbuch ein und zeigt nur seine Panels). Als Werkzeugfenster steht er
    // auf derselben Ebene wie die schwebenden Panels und nicht darunter.
    QWidget* zeigeStartcheck(bool alsWerkzeugfenster);

    // The restore itself, without the dialogs (public for the tests):
    // safety backup, close, replace the file, restartRequested().
    // False = nothing replaced (the safety backup failed) or the copy
    // failed; restartRequested() is emitted whenever the connection was
    // closed.
    bool performRestore(const QString& backupPath, QString* errorOut = nullptr);

    // Das Band, auf dem geloggt wird. Es hat keine eigene Anzeige im
    // Fenster (siehe den Klassenkommentar): es kommt vom Funkgerät oder
    // von einer Frequenz im Rufzeichenfeld. Die Fußzeile zeigt es an
    // der CAT-Plakette, und die Prüfstände fragen hier.
    QString currentBand() const { return m_currentBand; }
    /// Die Betriebsart, wie das Log sie fuehrt ("SSB", "CW", ...).
    /// Fuer Prueflaeufe, die eine Lage herstellen muessen, bevor sie
    /// etwas messen -- siehe tests/test_seitenband_folgt_dem_band.cpp.
    QString currentMode() const { return m_currentMode; }
    /// Die Kennungen aller angemeldeten Panels, und ein einzelnes
    /// Panel dazu. Fuer tests/test_jedes_panel_ausblendbar.cpp.
    QStringList panelIdsForTest() const;
    class PanelContainerWidget* panelForTest(const QString& id) const;

    // ── Panels von aussen (2026-11-04, fuer Longpath) ───────────────
    //
    // Betreiber: "jedes panel vom contestprogramm sollte in longpath
    // eigens hinzuzufuegen sein, das waere die beste version." Longpath
    // bettet dieses Fenster ein (siehe README "Als Fenster in Longpath")
    // und will jedes Panel EINZELN als eigenes Fenster holen -- auch
    // ohne dieses Hauptfenster zu zeigen. Dieselbe Liste und derselbe
    // Weg wie das Menue "Fenster > Als eigenes Fenster" hier; nur nach
    // aussen gereicht, damit Longpath keine Panel-Kennung raten muss.
    struct PanelEintrag { QString id; QString titel; };
    static QList<PanelEintrag> panelEintraege();
    bool istPanelSchwebend(const QString& id) const;
    // Loest das Panel als eigenes Fenster (Qt::Tool-Kind dieses
    // Fensters) oder holt es zurueck in die Flaeche. Ein Panel im
    // Seitenbereich wird vorher herausgeholt. Ist dieses Hauptfenster
    // noch nie gezeigt worden, hat das Panel keine Groesse aus der
    // Flaeche -- dann bekommt es die des Entwurfs.
    void setzePanelSchwebend(const QString& id, bool schwebend);
    // Das Panel als Fenster (oder nullptr, wenn es die Kennung nicht gibt).
    QWidget* panelFenster(const QString& id) const;
    // Ein- oder ausblenden wie ueber Fenster > Panels (und das Profil
    // sichern). Fuer das ✕ in Longpath und den Haken dort.
    void setzePanelSichtbar(const QString& id, bool sichtbar);
    bool istPanelSichtbar(const QString& id) const;
    // ── Feste Ansichten (2026-12-04, siehe ui/AnsichtWidget.h) ───────
    //
    // Frei = die gewohnte Anordnung. `merken` schreibt die Wahl in die
    // Einstellungen; wer die Ansicht nur verlaesst, weil sie gerade
    // nicht geht (Longpath loest ein Panel), merkt nichts.
    void setzeAnsicht(AnsichtWidget::Art art, bool merken = true);
    AnsichtWidget::Art ansicht() const;
    // Die gemerkte Ansicht aufbauen -- ruft nur das eigenstaendige
    // Programm (main.cpp), nie ein Wirt.
    void stelleAnsichtWiederHer();
    AnsichtWidget* ansichtForTest() const { return m_ansicht; }
    class SideAreaWidget* sideAreaForTest() const { return m_sideArea; }
    void applyWaterfallVisibilityForTest() { applyWaterfallVisibility(); }
    void putPanelIntoSideAreaForTest(const QString& id);
    /// Der Vorgabeplatz aus dem Entwurf, nicht die gerade sichtbare Lage.
    QRect defaultGeometryForTest(const QString& id) const;
    QRect compactGeometryForTest(const QString& id) const;
    /// Die eigene CQ-Zone, aus dem eigenen Rufzeichen ueber dieselbe
    /// Laenderliste wie die der Gegenstation. 0 = unbekannt, dann wird
    /// nichts vorbelegt. Oeffentlich, weil der Prueflauf sie braucht.
    int eigeneCqZone() const;
    /// Was jetzt als eigener Austausch hinausginge. Oeffentlich fuer
    /// tests/test_eigene_cq_zone.cpp -- die Zusammensetzung dieser
    /// Zeile ist das, was im Log und im Cabrillo landet.
    QString currentSentExchangeTextForTest() const { return currentSentExchangeText(); }

signals:
    // Datei > Sicherung wiederherstellen has put a backup in place of
    // the database: main() releases the instance lock, starts a fresh
    // process on it and quits this one.
    void restartRequested();

private slots:
    // Das ✕ am schwebenden Panel sichert das Profil (siehe setzePanelSchwebend).
    void sichereProfilNachVersteckt(const QString& id);
    void handleLogRequested();
    void recheckDupeIndicator();
    void openSettingsDialog();
    void applyWaterfallVisibility();
    void openContestRulesEditor();
    void openContestPicker();
    void exportCabrillo();
    void exportAdif();
    void exportEdi();
    void loadScpFile();
    void loadCountryFile();
    QString mapGridForCallsign(const QString& callsign, const QString& knownGrid, bool* approximate = nullptr) const;
    void importOldLogs();
    // Eine veröffentlichte Ergebnisliste (CSV) als Locator-Quelle.
    void importResultsCsv();
    // Vor einem Export: bei Fehlerzeilen im Log nachfragen. true =
    // exportieren.
    bool confirmExportDespiteLogErrors();
    void archiveActiveContest();
    void refreshCheckPartial();
    void openMultiplierWindow();
    void openStatisticsWindow();
    // Datei > Log prüfen... (data/LogCheck.h): the window, its refresh,
    // and the jump from one of its rows to the QSO in the log.
    void openLogCheckWindow();
    void refreshLogCheck();
    // Datei > Startcheck (bereit?)... (data/ReadinessCheck.h): the
    // window and the snapshot it is refreshed from.
    void openReadinessWindow();
    void refreshReadiness();
    // Hilfe > Tastenkürzel... (ui/ShortcutsWindow.h)
    void openShortcutsWindow();
    // Hilfe > Über Contestprogramm... (ui/AboutDialog.h)
    void openAboutDialog();
    void jumpToQso(int qsoId);
    // After a history-row correction: re-derive every dupe flag of the
    // active contest (data/DupeRescore.h), write the ones that changed,
    // patch their rows in place. Returns how many changed.
    int rescoreDupes();
    void handleCandidateActivated(const QString& callsign, const QString& grid, qint64 freqHz,
                                  bool gridGeschaetzt = false);
    void handleCallsignLookupRequested(const QString& callsign);
    // Live km/bearing preview for the in-progress entry -- recomputes
    // from ContestSettings::ownGrid + whatever is currently typed in the
    // active contest's grid6-typed exchange sub-field (see
    // UnifiedLogWidget::receivedGridChanged) and pushes the result back
    // via UnifiedLogWidget::setEntryDistanceBearing().
    void handleReceivedGridChanged(const QString& grid);
    void refreshDxInfoLine();
    void refreshMultiplierHint(const QString& grid);
    // Tier 3 (QRZ/HamQTH) result, arriving asynchronously well after
    // handleCallsignLookupRequested() returned -- see core/
    // CallsignLocatorLookup.h. Re-checks the entry row's callsign field
    // still matches `callsign` before applying anything (the operator
    // may have changed or cleared it while the HTTP round trip was in
    // flight), the same staleness guard UnifiedLogWidget's own debounce
    // timer already applies to itself.
    void handleExternalCallsignLookupFinished(const QString& callsign, bool found, const QString& grid);
    // History-row hand-corrections and the invalid-toggle (see
    // UnifiedLogWidget's historyCallsignEditRequested/
    // historyExchangeRcvdEditRequested/historyInvalidToggleRequested
    // doc comments for the DXLog.net-equivalent scope: Call/RST/Serial/
    // Grid are correctable in place, there is deliberately no delete --
    // a QSO is marked invalid instead). Each patches ContestDatabase
    // then LogTableModel::updateRecord() for just the affected row,
    // rather than a full refreshLogTable() reset -- see
    // LogTableModel::updateRecord()'s own doc comment for why a reset
    // is specifically the wrong tool here (a QTableView cell editor is
    // still mid-commit on the very edit that triggered this).
    void handleHistoryCallsignEditRequested(int qsoId, const QString& newCallsign);
    void handleHistoryExchangeRcvdEditRequested(int qsoId, const QString& newText);
    void handleHistoryInvalidToggleRequested(int qsoId);
    // Ein QSO aus dem Log nehmen (ContestDatabase::deleteQso -- es
    // wandert in den Papierkorb, nicht in den Müll) und die Umkehrung.
    void handleHistoryDeleteRequested(int qsoId);
    void undoLastDelete();
    void refreshAfterLogChange();
    // Der getippte Locator gegen den bekannten (Tucnaks
    // "cross control couple callsign - locator").
    void refreshLocatorCrossCheck(const QString& typedGrid);
    QString knownGridForCallsign(const QString& callsign) const;
    void handleHistoryTimeEditRequested(int qsoId, const QString& newText);
    void backupLogNow();
    void restoreBackup();
    // QSOs aus dem Journal zurück ins aktive Log holen -- die letzte
    // Rettungsleine, wenn die Datenbank hin ist (siehe QsoJournal).
    void restoreFromJournal();
    // Datei > Zweiter Sicherungsordner... / ...entfernen: where every
    // backup is also copied (LogBackup::setMirrorDirectory), kept in
    // the settings table as backup_mirror_dir.
    void chooseBackupMirror();
    void clearBackupMirror();
    void adjustCwSpeed(int deltaWpm);
    void openEsmTemplatesDialog();
    // Datei > Transverter... (core/Transverter.h, ui/TransverterDialog.h)
    void openTransverterDialog();
    void openScoreboardDialog();
    void postScoreNow();
    void toggleOperatingMode();
    void updateStatusBar();
    // Meldungen laufen ueber statusBar()->showMessage() und erscheinen in
    // der MeldungsZeile. meldeFehler() ist fuer das, was nicht geklappt hat
    // oder nicht stimmt -- dort steht ein Bernstein-Balken davor.
    void meldeFehler(const QString& text, int ms);
    // Was die Zeile zeigt, solange nichts zu melden ist.
    void aktualisiereRuhetext();

    // ── Fassungspruefung beim Start ──────────────────────────────────
    //
    // „grundsaetzlich sollten alle versionen einen automatischen
    // updater haben!" (Betreiber, 2026-11-03). Fuenf Sekunden nach
    // dem Start eine Abfrage an GitHub; das Ergebnis steht neben der
    // Fassung in der Statuszeile und nirgends sonst -- ein Dialog,
    // der im Contest von selbst aufgeht, waere schlimmer als eine
    // alte Fassung. Ein Klick auf die Anzeige oeffnet den Updater.
    //
    // Der Schalter dazu: ContestSettings::updateCheckOnStartup.
    void starteFassungspruefung();
    // Setzt die Anzeige: `text` steht hinter der Fassung, `neuer`
    // faerbt sie bernstein und macht sie anklickbar, `warum` ist der
    // Tooltip (Begruendung, wenn nicht geprueft wurde).
    void zeigeFassungsstand(const QString& text, bool neuer, const QString& warum);
    // Kern-Welle 2: rotor + CW wiring. Creates/destroys each slot's
    // RotorWidget to match ContestSettings::rotor1Enabled/rotor2Enabled
    // (see the class comment) and otherwise keeps an existing widget's
    // label/second-antenna/badge in sync -- called once from the
    // constructor and again after every SettingsDialog save. A private
    // slot (not just a plain method) purely so tests can drive it via
    // QMetaObject::invokeMethod without going through a modal
    // SettingsDialog::exec() -- it is never itself connected to a
    // signal.
    void applyRotorWidgetSettings();
    // The rotor dials' beam cones take the map's beamwidth preferences.
    void applyRotorBeamwidths();
    // Die feste Antenne (ContestSettings::fixedAntennaEnabled) anlegen,
    // auffrischen oder wieder entfernen.
    void showRotorPanelOptionsPopup();
    void applyFixedAntennaSettings();
    void pushFixedAntennaToMap();
    // Rebuilds MapWidget's worked/spotted station set from the current
    // contest's logged QSOs (ContestDatabase::qsosWithGrid) plus both
    // ChatFeedModels' currently-visible, not-yet-worked rows -- called
    // once from the constructor, again after every successful QSO log
    // and every SettingsDialog save (own grid/callsign can change
    // there), and connected to both ChatFeedModels' modelReset signal
    // so a newly arriving/newly filtered spot candidate reaches the map
    // live, the same "tap the existing model, do not invent a parallel
    // path" approach UnifiedLogWidget's own feed table uses for its
    // display. A private slot (not just a plain method) for the same reason
    // applyRotorWidgetSettings() is -- QMetaObject::invokeMethod-able
    // by tests without needing a live network/DB event.
    void refreshMapWidget();
    // Betriebsassistent (plan section of the same name): recomputes the
    // single best next-target suggestion across both ChatFeedModel
    // instances (core/assistant/NextTargetSuggester.h) and its drafted
    // ON4KST message (core/assistant/MessageDrafter.h), then pushes the
    // result into m_suggestionPanel -- called from the same reactive
    // points refreshMapWidget() already is (both feeds' modelReset, a
    // fresh QSO log, a history-row edit/invalidate, a Settings/contest
    // switch), since all of those can change which candidate is
    // reachable/still-needed/highest-scored. Skips overwriting the
    // panel while the entry row already has a callsign typed in (see
    // the plan's "kein konkurrierender Zielwechsel während eines
    // laufenden QSO") -- a private slot (not just a plain method) for
    // the same QMetaObject::invokeMethod-testability reason
    // refreshMapWidget() is.
    void refreshSuggestionPanel();
    // "Ruf senden" from m_suggestionPanel, AND (since 2026-09-12)
    // UnifiedLogWidget's own chat quick-send row (m_unifiedLog::
    // chatMessageSendRequested is connected to this same slot) -- the
    // one place that actually calls On4kstClient::sendChatMessage(),
    // per the plan's capability-separation requirement (see
    // SuggestionPanel's own class comment, which applies identically to
    // UnifiedLogWidget's chat row).
    void handleSuggestionSendRequested(const QString& text);
    // UnifiedLogWidget's "CQ" button (m_unifiedLog::cqDraftRequested) --
    // composes MessageDrafter::draftCqCall(settings.ownCallsign) and
    // hands it back via UnifiedLogWidget::setChatInputDraft(), rather
    // than sending directly: the operator still gets a visible draft to
    // review/edit before Enter actually sends it, same confirm-before-
    // send principle as everywhere else this program can reach
    // On4kstClient.
    void handleCqDraftRequested();
    // UnifiedLogWidget's Away/Zurück toggle (m_unifiedLog::
    // awayStateChanged) -- the one place that calls
    // On4kstClient::sendAway()/sendBack(), same capability-separation
    // reasoning as handleSuggestionSendRequested above.
    void handleAwayToggled(bool away);
    // Rebuilds UnifiedLogWidget's mode list + dynamic exchange-received
    // sub-fields, and resets m_currentBand to the new contest's first
    // band, from the currently active ContestDefinition (see
    // ContestSettings::activeContestId) -- called once from the
    // constructor, again whenever AppController::contestDefinitionsChanged
    // fires (a ContestRulesEditor save, see the constructor's connect()),
    // and again after every SettingsDialog/ContestPickerDialog contest
    // switch. A private slot (not just a plain method) for the same
    // reason applyRotorWidgetSettings() is -- QMetaObject::invokeMethod-
    // able by tests without needing a real modal SettingsDialog::exec()
    // or ContestPickerDialog::exec().
    void applyActiveContestDefinition();
    // Pulls a fresh 360-degree terrain sweep from
    // AppController::terrainDataManager() and pushes it into whichever
    // RotorWidget instance(s) currently exist (see RotorWidget::
    // setTerrainSectors()) -- called once at the end of
    // applyRotorWidgetSettings() (covers both initial setup and a
    // freshly (re)created RotorWidget after an enabled-flag toggle) and
    // connected to TerrainDataManager::classificationChanged so a
    // sector that resolves later (once its SRTM tile finishes loading)
    // reaches the compass ring live, without the operator needing to
    // reopen Settings. A private slot (not just a plain method) for the
    // same reason applyRotorWidgetSettings() is -- QMetaObject::
    // invokeMethod-able by tests without needing a real async tile
    // fetch to complete.
    void refreshTerrainSectors();
    // The terrain horizon around the own locator (core/terrain/
    // HorizonProfile.h) for the map's rim and skyline; computed once per
    // grid/elevation/antenna-height combination, then cached.
    QVector<double> horizonProfileForOwnStation();
    // Fires ~400ms after the last resizeEvent()/moveEvent(), so a live
    // window drag/resize doesn't hammer the settings table on every
    // pixel -- see saveWindowGeometry()'s doc comment for the full
    // persistence story (this is the crash-safety half; closeEvent()
    // is the clean-quit half).
    void persistWindowGeometryDebounced();
    // Keeps the Rotoren panel centered and, if the window has been
    // narrowed below the full three-column layout's own design width,
    // shrinks it to fit -- operator, 2026-09-14: "rotoren sollten sich
    // auch mittig zentrieren und dann auch ggf. kleiner werden, wenn das
    // fenster kleiner wird". See the .cpp definition for why this only
    // engages below kFullLayoutWidth rather than always recentering.
    void reflowRotorRowForCanvasWidth();
    // Only the rename action needs a modal prompt (the new name) --
    // activate/duplicate/remove act on the clicked badge's name alone.
    void handleProfileRenameRequested(const QString& name);
    // Jede Zahl der Profilschiene hat ihre eigene Ansicht.
    void wechsleProfil(const std::function<void()>& wechsel);
    QString profilAnsicht(const QString& profil) const;
    void merkeProfilAnsicht(const QString& profil, const QString& schluessel);

protected:
    // Window-geometry persistence (Martin: "der letzte stand sollte
    // immer gespeichert bleiben. ich muss immer wieder die fenster neu
    // verschieben") -- QMainWindow::saveGeometry()/restoreGeometry(),
    // base64-encoded into the same settings key/value store
    // PanelLayoutManager already uses for per-panel geometry (see
    // ContestDatabase::settingValue/setSettingValue). closeEvent() is
    // the guaranteed clean-quit save; resizeEvent()/moveEvent() also
    // schedule a debounced save (persistWindowGeometryDebounced()) so a
    // force-quit/crash mid-session still keeps a recent geometry, the
    // same "don't lose it to a crash" philosophy PanelLayoutManager
    // already applies to panel geometry.
    void closeEvent(QCloseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void moveEvent(QMoveEvent* event) override;

private:
    // ── Die Fusszeile der festen Ansichten ───────────────────────────
    //
    // 2026-12-05, wie in den drei Entwuerfen: Text mit Punkt davor,
    // links CAT, Rotor, ON4KST und Sicherung, rechts Fassung, Mitschnitt
    // mit Zeit und Betriebsart. Cluster, Locator/Radius und Wetter
    // stehen dort nicht. Die freie Anordnung behaelt ihre Kapseln.
    enum class FussZustand { Gut, Aus, Warnung };
    void stelleFusszeileEin();
    // Text und Zustand im Stil der gerade gezeigten Fusszeile.
    void zeigeZustand(QLabel* anzeige, FussZustand zustand, const QString& text);
    void aktualisiereCatAnzeige();
    void aktualisiereOn4kstAnzeige();
    void aktualisiereRotorAnzeige();
    void aktualisiereSicherungsAnzeige();

    MeldungsZeile* m_meldungsZeile = nullptr;
    bool m_alsFehler = false;     // nur waehrend meldeFehler()
    void refreshSentExchangePreview();
    void refreshLogTable();
    // Pushes ContestSettings::contestEndUtc/countdownVisible into
    // m_utcClockWidget -- called once from the constructor and again
    // after every SettingsDialog save (contestEndUtc lives there; the
    // countdown-visible checkbox in the filter row updates the widget
    // directly on toggle instead of going through this, see the
    // constructor).
    void applyClockSettings();
    // Re-derives MultiplierTracker's worked-multiplier sets for the
    // active contest, then both ChatFeedModels' cached worked/score
    // state (ChatFeedModel::refreshWorkedAndScores()) -- call after any
    // QSO log/edit/invalidate. Neither refreshes on its own: a QSO just
    // logged does not, by itself, touch MultiplierTracker at all (it
    // only ever ran on a contest switch/Settings save before this), and
    // even a fresh MultiplierTracker recompute would not reach a
    // candidate ChatFeedModel already cached the score for -- see
    // ChatFeedModel::refreshWorkedAndScores()'s own doc comment for the
    // concrete "already-worked station keeps scoring as new/needed"
    // failure this closes.
    void refreshMultiplierAndFeedScores();
    // Writes saveGeometry()'s current QByteArray (base64-encoded) to
    // the "MainWindowGeometry" settings key -- called from closeEvent()
    // immediately and from persistWindowGeometryDebounced() after the
    // resize/move settle timer fires.
    void saveWindowGeometry();
    const ContestDefinition* findContestDefinition(const QString& contestId) const;
    static QString contestModeForRigctldMode(const QString& rigMode);
    // "/CHAT value" room per band -- "GHZ" for 1296 (ON4KST's
    // microwave room), "144" for 144/432 (the shared VHF/UHF room this
    // program logs into by default, see On4kstClient::kChatIdVhfUhf).
    // Empty for a band this program doesn't operate/an as-yet-unknown
    // band -- syncOn4kstRoomForCurrentBand() below then leaves the
    // current room alone rather than switching to a meaningless value.
    // Die chat_id des Raums, der zu diesem Band gehört; 0 = keiner bekannt.
    static int on4kstRoomValueForBand(const QString& band);
    QString on4kstRoomStatusText() const;
    // Automatic 23cm room-switch (plan's chat-capability item 4,
    // 2026-09-12): m_currentBand is already fully CAT-driven with no
    // manual UI control (see the class comment above) -- reusing that
    // same live signal to switch ON4KST rooms automatically, rather
    // than adding a manual toggle, keeps this consistent with how
    // Band/Mode already work and needs zero operator action. Called
    // from the rigctldClient frequencyChanged handler (band may have
    // just changed) and from On4kstClient::loggedIn (the login itself
    // always starts in the default 144/432 room, per
    // On4kstClient::kChatIdVhfUhf -- if the radio is already parked on
    // 23cm at that moment, the room must be corrected right away, not
    // only on the next frequency tick). Only calls switchRoom() when
    // the target room actually differs from m_currentOn4kstRoom AND the
    // client is logged in (switching before login would transmit
    // "/CHAT ..." ahead of the LOGIN handshake).
    void syncOn4kstRoomForCurrentBand();

    // Creates `*widget` (inserted into m_rotorRow at `insertIndex`,
    // wired to `client`'s azimuthChanged/stateChanged) if `enabled` and
    // it does not exist yet; updates its label in place if it already
    // exists; tears it down (removed from the layout, hidden, then
    // deleteLater()d -- an actually-disappears removal, not merely a
    // disconnected-looking widget left sitting in the row) if `enabled`
    // is now false.
    void applyRotorSlot(bool enabled, const QString& label, RotctldClient& client, RotorWidget*& widget, int insertIndex);
    // Commands whichever rotor `freqHz` maps to (if any, and if it is
    // connected) to the candidate's bearing, and updates that rotor's
    // RotorWidget target display -- see AppController::activeRotorForBand
    // and BeamHeading::plan. A no-op when the band/bearing cannot be
    // determined (freqHz == 0, an unrecognized band, or an invalid grid),
    // or when the mapped rotor is disabled/not connected -- this never
    // guesses.
    void commandRotorForCandidate(const QString& callsign, const QString& grid, qint64 freqHz);
    RotorWidget* rotorWidgetForClient(RotctldClient* client) const;
    // Der Teil dahinter, mit schon bestimmtem Band. false = kein Rotor
    // fuer dieses Band verbunden oder keine Peilung moeglich.
    bool drehRotorAufBand(const QString& callsign, const QString& grid, const QString& band);
    void baueAnsicht(AnsichtWidget::Art art);
    void verlasseAnsicht();
    // Die Werkzeugzeile in der Form der Vorschlagsbilder (und zurueck).
    void zeigeAnsichtLeiste(bool an);
    void zeigeAnsichtOptionen(const QString& id);
    void aktualisiereKennzahlen();
    void zeigeAnsichtWahl();
    void zeigeKartenOptionen();
    // Die Kopfzeile, an der sich ein ⚙-Menue ausrichtet -- in einer
    // festen Ansicht die ihres Kastens.
    PanelHeaderBar* kopfFuer(const QString& id) const;
    // Pushes a connected/azimuth pair into m_mapWidget's matching heading
    // slot (see MapWidget::setRotor1Heading()/setRotor2Heading()) --
    // `&client == &m_appController.rotor1Client()` picks the slot, same
    // comparison rotorWidgetForClient() already uses. `connected` and
    // `azimuthDeg` are both passed in rather than re-read from `client`:
    // `connected` so the disabled-slot path in applyRotorSlot() can call
    // this with `false` to clear a heading whose RotctldClient may still
    // itself be connected (rotor slot off, link not torn down); `azimuthDeg`
    // so a call driven by RotorWidget::azimuthDegChanged() (which also
    // fires from a simulated, hardware-free turn -- see that signal's
    // own comment) mirrors the WIDGET's own heading, not client.azimuthDeg(),
    // which a simulated turn never touches at all.
    void pushRotorHeadingToMap(RotctldClient& client, bool connected, double azimuthDeg, const QString& label);
    // The exchange text that would be sent right now (next serial + own
    // grid), for CwMacroPanel's "{exchange}" placeholder -- same
    // composition handleLogRequested() uses for exchangeSent.
    QString currentSentExchangeText() const;

    // Opens the Log panel's own ⚙ view-mode menu (Kompakt / DXLog-
    // Vollspalten -- see ui/UnifiedLogWidget.h's setViewMode() doc
    // comment) -- connected to m_logHeaderBar's PanelHeaderBar::
    // optionsRequested. Same heap-allocated + WA_DeleteOnClose +
    // non-blocking popup() QMenu pattern RotorWidget::showOptionsPopup()
    // already established for this exact "⚙ opens a small view-choice
    // menu" affordance; not a private slot (like that method) since it
    // is only ever reached via the signal/function-pointer connect()
    // below, never QMetaObject::invokeMethod.
    void showLogViewOptionsPopup();
    // Das ⚙ des Chat-Panels: Raum, Anwesenheit, CQ, Filter, Reichweite
    // -- siehe die Umsetzung. Q_INVOKABLE, damit der Prüfstand es rufen
    // kann, ohne den ⚙-Knopf zu treffen.
    Q_INVOKABLE void showChatOptionsPopup();
    // Panels in den Seitenbereich legen und wieder herausnehmen.
    // Q_INVOKABLE, damit der Prüfstand sie rufen kann, ohne das Menü
    // zu treffen.
    Q_INVOKABLE void putPanelIntoSideArea(const QString& id, const QString& title);
    Q_INVOKABLE void takePanelOutOfSideArea(const QString& id);
    // Ein losgelassenes Panel über dem Seitenbereich -- siehe dort.
    Q_INVOKABLE void dropPanelIfOverSideArea(const QString& id, const QPoint& globalPos);
    // Der Rückweg: aus dem Seitenbereich heraus an die Stelle, wo man
    // losgelassen hat.
    Q_INVOKABLE void dragPanelOutOfSideArea(const QString& id, const QPoint& globalPos);
    // Wer im Seitenbereich liegt, welche Seite oben ist und ob er
    // zugeklappt war -- das überlebt den Neustart, wie jede andere
    // Panel-Lage auch.
    void saveSideAreaState();
    void restoreSideAreaState();
    /// Der Seitenbereich erscheint, wenn etwas drin ist -- und nur dann.
    void syncSideAreaVisibility();

    AppController& m_appController;

    UnifiedLogWidget* m_unifiedLog = nullptr;
    LogTableModel* m_logModel = nullptr;
    // CAT-driven, no dedicated UI control -- see the class comment above.
    QString m_currentBand;
    // CAT-driven, no dedicated UI control -- see the class comment
    // above. Defaults to "SSB" (applyActiveContestDefinition()) the
    // same way m_currentBand defaults to the active contest's first
    // band -- a sensible starting value before CAT ever reports a mode.
    QString m_currentMode;
    // The transverter between rig and antenna (core/Transverter.h):
    // every rig frequency goes through rfFrequencyHz() before it names
    // a band, and every QSY through rigFrequencyHz(). Loaded from the
    // settings table with the window, switched by m_transverterAction
    // im ⚙-Menü der obersten Zeile.
    TransverterSetup m_transverter;
    QAction* m_transverterAction = nullptr;
    QMenu* m_windowOptionsMenu = nullptr;
    // Band und Betriebsart als sichtbare Bedienung in der obersten
    // Zeile -- der einzige Weg dorthin, solange kein Funkgerät hängt
    // (Martin, 2026-09-27). Die Menüs werden bei jedem Contestwechsel
    // aus dessen Bändern/Betriebsarten neu gebaut.
    QPushButton* m_bandButton = nullptr;
    QPushButton* m_modeButton = nullptr;
    QMenu* m_bandMenu = nullptr;
    QMenu* m_modeMenu = nullptr;
    QVector<QShortcut*> m_bandShortcuts;
    // Set by handleLogRequested() when Enter met an incomplete exchange
    // (first Enter: focus the missing field); cleared by any entry-row
    // edit. A second Enter in that state logs anyway.
    bool m_incompleteExchangeEnterArmed = false;
    // The rig's frequency as it is on the air (0 without CAT), and the
    // one place a rig frequency becomes m_currentBand: the transverter
    // applied, bands outside the contest ignored.
    qint64 currentRfFrequencyHz() const;
    // Die zuletzt von Hand eingetippte Frequenz auf der Antenne (siehe
    // tuneToFrequency()). Ohne CAT ist sie die einzige, die es gibt --
    // ohne sie stünde im Cabrillo-Log die Bandkante statt der Stelle,
    // an der das QSO wirklich lief. Ein Funkgerät, das seine eigene
    // Frequenz meldet, löscht sie: seine gilt.
    qint64 m_typedFrequencyHz = 0;
    // Das zuletzt gelöschte QSO, für Strg+Z. Gelöscht wird ohne
    // Rückfrage -- Martin will es schnell (2026-09-27) -- und genau
    // darum muss ein Griff daneben in einem Tastendruck zurückzunehmen
    // sein. -1: nichts zurückzunehmen.
    int m_lastDeletedQsoId = -1;
    void applyRigFrequency(qint64 rigHz);
    void syncTransverterCheck();
    // Auf eine Frequenz auf der Antenne gehen (Hertz): Funkgerät
    // mitnehmen, falls verbunden, und das Band im Log umstellen. Der
    // einzige Weg zu einem anderen Band ohne CAT -- ausgelöst durch
    // eine Zahl im Rufzeichenfeld, wie bei N1MM und DXLog.
    void tuneToFrequency(qint64 rfHz);
    // Band bzw. Betriebsart von Hand wählen. Hängt ein Funkgerät dran,
    // wird es mitgenommen (QSY auf die Bandkante, Betriebsart gesetzt)
    // -- sonst überschriebe sein nächster Abfragetakt die Wahl sofort
    // wieder. Ohne Gerät gilt sie einfach im Log.
    void chooseBand(const QString& band);
    void chooseMode(const QString& mode);
    // Baut die beiden Menüs aus dem laufenden Contest und schreibt den
    // aktuellen Stand auf die Knöpfe.
    void rebuildBandModeControls();
    // Nur den Stand nachziehen (Knopftexte, Häkchen) -- ohne die Menüs
    // neu zu bauen, siehe die Begründung an der Umsetzung.
    void syncBandModeControls();
    // The ON4KST room this program last actually switched into -- see
    // syncOn4kstRoomForCurrentBand()'s own doc comment. Empty until the
    // first sync, so that call's "differs from current" check does not
    // skip the very first (post-login) switch.
    QString m_currentOn4kstRoom;
    // Der Raum, den der Server WIRKLICH liefert (chat_id aus den
    // eingehenden Zeilen) -- nicht der, den wir angefordert haben.
    int m_observedOn4kstRoom = -1;
    RateMeterWidget* m_rateMeterWidget = nullptr;
    // Check Partial (core/CheckPartialIndex.h + ui/CheckPartialWidget.h):
    // the index is refilled by reloadCheckPartialSources() on every
    // contest switch and logged QSO, the widget is refreshed from
    // the entry row's formChanged.
    CheckPartialIndex m_checkPartialIndex;
    // Die Länderliste selbst liegt im AppController (auch der
    // Multiplikator-Zähler braucht sie); hier steht nur, ob sie beim
    // Start schon einmal vom gemerkten Pfad gelesen wurde.
    bool m_countryListLoaded = false;
    CheckPartialWidget* m_checkPartialWidget = nullptr;
    void reloadCheckPartialSources();
    bool m_scpLoaded = false;
    QVector<double> m_horizonProfile;
    QString m_horizonProfileKey;
    // Bandmap (core/BandmapModel.h + ui/BandmapWidget.h): fed by both
    // spot feeds, redrawn on every rig frequency report, logged QSO and
    // a 15 s timer for the age-out.
    BandmapModel m_bandmapModel;
    BandmapWidget* m_bandmapWidget = nullptr;
    WaterfallWidget* m_waterfallWidget = nullptr;
    // Lag der Wasserfall im Seitenbereich, als das Spektrum ausging?
    // Dann kommt er dorthin zurück, wenn es wieder angeht. Nur für die
    // Dauer der Sitzung -- siehe applyWaterfallVisibility.
    bool m_wasserfallWarImSeitenbereich = false;
    // Der Chatverlauf (ON4KST + Cluster) als eigenes Panel -- siehe
    // ChatPanelWidget's Klassenkommentar.
    ChatPanelWidget* m_chatPanel = nullptr;
    // Der Seitenbereich und die Lagen, aus denen die Panels dorthin
    // gewandert sind -- siehe putPanelIntoSideArea().
    SideAreaWidget* m_sideArea = nullptr;
    QHash<QString, QRect> m_sideAreaHomeGeometry;
    bool m_restoringSideArea = false;
    void refreshBandmap();
    // Online scoreboard (core/OnlineScoreboard.h): config follows the
    // settings/contest, records follow the log.
    OnlineScoreboard* m_scoreboard = nullptr;
    void refreshScoreboard();
    // Skeds (core/SkedList.h + ui/SkedPanel.h): kept in the database,
    // reloaded per contest, statuses refreshed every 15 s and after each
    // logged QSO; a suggestion arrives from the ON4KST chat.
    SkedPanel* m_skedPanel = nullptr;
    QVector<Sked> m_skeds;
    QSet<int> m_skedAlarmed;
    void reloadSkeds();
    void refreshSkeds();
    void addSkedFromEntry(const QString& callsign, const QString& grid, const QString& qrgText, const QString& timeText);
    void activateSked(int skedId);
    MultiplierWindow* m_multiplierWindow = nullptr;
    StatisticsWindow* m_statisticsWindow = nullptr;
    LogCheckWindow* m_logCheckWindow = nullptr;
    ReadinessWindow* m_readinessWindow = nullptr;
    ShortcutsWindow* m_shortcutsWindow = nullptr;
    ClockCheck* m_clockCheck = nullptr; // the Startcheck's clock round, created with the window
    // The last failure of a rotctld this program started, per slot --
    // shown by the Startcheck until the rotor connects.
    QString m_rotctldError1;
    QString m_rotctldError2;
    // Seit 2026-11-04 eine RotorRowWidget (nebeneinander oder
    // untereinander, je nach Platz) statt QWidget + QHBoxLayout.
    class RotorRowWidget* m_rotorRow = nullptr;
    RotorWidget* m_rotor1Widget = nullptr;
    RotorWidget* m_rotor2Widget = nullptr;
    // Die feste Antenne (ContestSettings::fixedAntennaEnabled): dasselbe
    // Instrument, nur ohne Rotor dahinter -- kein RotctldClient, keine
    // Verbindung, keine Zielvorgabe.
    RotorWidget* m_fixedAntennaWidget = nullptr;
    MapWidget* m_mapWidget = nullptr;
    // The rotorrow panel's own container -- kept (unlike most other
    // panels, whose container is looked up via m_panelLayoutManager->
    // panel(id) on the rare occasion it's needed) because
    // reflowRotorRowForCanvasWidth() calls trySetGeometry() on it from
    // every resizeEvent(), so a map lookup there would run needlessly
    // often.
    PanelContainerWidget* m_rotorRowContainer = nullptr;
    SuggestionPanel* m_suggestionPanel = nullptr;
    CwMacroPanel* m_cwMacroPanel = nullptr;
    // The dockable-panel wrapper around the CW macro row's content ("CW:"
    // label + m_cwMacroPanel) -- objectName is "cwMacroRow" (set via
    // PanelLayoutManager::registerPanel()'s id), the same test-hook name
    // the pre-docking bare m_cwRow QWidget already carried
    // (findChild<QWidget*>("cwMacroRow")->isHidden() in
    // test_cw_macro_visibility.cpp). Its own setVisible() is now what
    // the "CW-Makros anzeigen" checkbox toggles (see the constructor),
    // instead of a separate inner row widget -- the container itself
    // stays part of the persisted dockable layout either way, only its
    // visibility changes.
    PanelContainerWidget* m_cwMacroPanelContainer = nullptr;
    // The merged Log panel's own header bar -- kept so
    // showLogViewOptionsPopup() can position its QMenu against it (see
    // that method) without also having to keep the whole
    // PanelContainerWidget* around for a purpose that needs only the
    // header.
    PanelHeaderBar* m_logHeaderBar = nullptr;
    PanelLayoutManager* m_panelLayoutManager = nullptr;
    // Feste Ansicht -- nullptr in der freien Anordnung.
    AnsichtWidget* m_ansicht = nullptr;
    QVBoxLayout* m_zentralLayout = nullptr;
    QWidget* m_topBarRow = nullptr;
    QHBoxLayout* m_topBarLayout = nullptr;
    QHBoxLayout* m_aussenLayout = nullptr;
    QLabel* m_gridFilterLabel = nullptr;
    QWidget* m_filterAbstand = nullptr;
    QPushButton* m_fensterOptionenKnopf = nullptr;
    AnsichtZeit* m_ansichtZeit = nullptr;
    QMenu* m_ansichtMenu = nullptr;
    QPushButton* m_ansichtButton = nullptr;
    QString m_ansichtReiter;
    QStringList m_ansichtVersteckteFenster;
    QList<QMenu*> m_nurFreiMenues;
    // Left-side profile rail + the manager backing it -- operator,
    // 2026-09-14: "mache zusätzlich wie bei longpath auf der linken
    // seite eine leiste, dass ich ein zweites profil anlegen kann um
    // zb die karte dort alleine zu platzieren". See
    // LayoutProfileManager's own class comment for scope (five canvas
    // panels, not cwMacroRow) and ProfileRail's for the widget itself.
    ProfileRail* m_profileRail = nullptr;
    LayoutProfileManager* m_layoutProfileManager = nullptr;
    UtcClockWidget* m_utcClockWidget = nullptr;
    QLineEdit* m_gridFilterEdit = nullptr;
    QLabel* m_rigctldStatusLabel = nullptr;
    QLabel* m_on4kstStatusLabel = nullptr;
    QLabel* m_clusterStatusLabel = nullptr;
    // Wann zuletzt gesichert wurde -- fest in der Fußzeile, nicht als
    // Meldung, die nach fünf Sekunden weg ist. Martin, 2026-09-27:
    // "automatische speicherung immer wieder". Sie lief auch vorher,
    // aber zu sehen war sie nur, wenn sie scheiterte; zwischen zwei
    // Kopien wusste niemand, ob überhaupt noch eine kommt.
    QLabel* m_backupStatusLabel = nullptr;
    QLabel* m_gridRadiusLabel = nullptr;
    // Rough tropo-ducting indicator (WeatherClient) -- plain readout
    // label, not a connect/disconnect badge, same treatment as
    // m_gridRadiusLabel above.
    QLabel* m_weatherStatusLabel = nullptr;
    // Welche Fassung läuft -- aus BuildInfo.h, also immer die gebaute.
    QLabel* m_versionLabel = nullptr;
    QPushButton* m_modeToggleButton = nullptr;
    // Nur in den festen Ansichten: "Rotor" und die Luft, die links und
    // rechts der Fusszeile trennt.
    QLabel* m_rotorStatusLabel = nullptr;
    QWidget* m_fussFeder = nullptr;
    bool m_fussWieEntwurf = false;
    int m_freieFussHoehe = 0;
    QString m_gesichertUm; // "19:55", leer = noch keine Kopie
    bool m_sicherungFehler = false;
    bool m_zweiterOrtFehlt = false;

    /// ── Der Mitschnitt, sichtbar ──────────────────────────────────
    ///
    /// Betreiber am 2026-10-22: „wo starte und beende ich die
    /// aufnahme. sollte zu sehen sein." Bis dahin war der Haken in
    /// den Einstellungen der einzige Schalter und der einzige
    /// Hinweis -- und der steht hinter zwei Klicks und acht
    /// Gruppen. Ein Mitschnitt, von dem man nicht sieht, ob er
    /// laeuft, ist keiner.
    QPushButton* m_audioRecordButton = nullptr;
    /// Die aufgenommene Zeit, immer sichtbar neben dem Schalter.
    QLabel* m_audioRecordTimeLabel = nullptr;
    class QTimer* m_audioRecordTicker = nullptr;
    void aktualisiereMitschnittAnzeige();
    // See saveWindowGeometry()'s doc comment.
    QTimer* m_geometrySaveTimer = nullptr;
};

} // namespace Contestprogramm
