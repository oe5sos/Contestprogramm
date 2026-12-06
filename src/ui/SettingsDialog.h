#pragma once

#include "app/ContestSettings.h"
#include "data/ContestDefinition.h"

#include <QDialog>
#include <QVector>

class QCheckBox;
class QComboBox;
class QDateTimeEdit;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

namespace Contestprogramm {

class CallsignLocatorLookup;
class SrtmTileLoader;

// Minimal first-run / preferences dialog: own callsign, own grid, site
// elevation, antenna height, active contest, a radius field (now
// active -- GeoFilter uses it to classify ON4KST candidates), and a
// "Contest-Ende (UTC)" date+time field for the top-bar countdown (ui/
// UtcClockWidget.h) -- see ContestSettings::contestEndUtc; the "Gesetzt"
// checkbox next to it distinguishes "unset" (the countdown shows a dash)
// from any particular timestamp, including midnight. The "CAT
// (rigctld)" group is wired up (RigctldClient reads host/port from
// here). TCI host/port and ON4KST credentials remain plain fields in a
// "connected later" group -- TciClient is not built in this phase (the
// classic-transceiver CAT path via rigctld is the primary radio source
// per the plan), and ON4KST live-server verification is a deliberate
// separate manual step for the operator.
//
// Kern-Welle 2 adds three more groups: "Rotor 1"/"Rotor 2" (each slot's
// enabled toggle, free-text label, rotctld host/port, an optional
// fixed-offset second antenna, and -- ported from Longpath/NereusSDR's
// rotor-comfort feature, 2026-09-11 -- a Hamlib model combo (populated
// from core/RotorModels.h's commonRotorModels(), Yaesu GS-232A
// preselected per the operator's own confirmation), a serial-device
// text field, and a baud-rate combo (commonRotorBauds()); these three
// are only consulted if/when this program is wired up to start rotctld
// itself for that slot (core/RotctldProcess.h) -- an operator who runs
// rotctld their own way is unaffected, see that class's own comment.
// See ContestSettings::rotor1Enabled etc. and RotctldClient; disabling
// a slot grays out the rest of its group),
// "Band-Zuordnung" (which slot -- by its current label, or "Kein Rotor"
// -- handles 144/432/1296 MHz; a disabled slot cannot be selected, see
// refreshBandRotorCombos()), a "Rotor-Anzeige" combo (m_rotorDialStyleCombo
// -- which of RotorWidget's four paint styles both compasses use, see
// ContestSettings::rotorDialStyle; one operator-wide choice, not
// per-slot like the two groups above), and "CW-Makros" (one QLineEdit
// per ContestSettings::cwMacros entry, consumed by ui/CwMacroPanel.h).
class SettingsDialog : public QDialog {
    Q_OBJECT

public:
    // `callsignLocatorLookup` backs the "Locator-Liste importieren..."
    // button (core/CallsignLocatorLookup.h) -- optional (defaults to
    // nullptr) so existing call sites/tests that only care about the
    // other fields keep compiling unchanged; the import button is simply
    // disabled when null (see the constructor).
    SettingsDialog(const ContestSettings& initial,
                   const QVector<ContestDefinition>& availableContests,
                   CallsignLocatorLookup* callsignLocatorLookup = nullptr,
                   QWidget* parent = nullptr);

    ContestSettings settings() const;

    // Fuer Pruefstaende: der Kachelleser der Hoehenabfrage ("Hoehe aus
    // Gelaendedaten"), damit eine Kachel eingespeist werden kann, ohne
    // das Netz zu beruehren (SrtmTileLoader::injectTileForTest()).
    SrtmTileLoader& elevationLoaderForTest();

private:
    // "Locator-Liste importieren..." button handler -- opens a
    // QFileDialog for a CSV file, imports it via
    // m_callsignLocatorLookup->importCsvFile(), and reports the
    // imported/skipped counts via QMessageBox. A no-op (button is
    // disabled, so this is never actually reachable) when
    // m_callsignLocatorLookup is null.
    void importLocatorCsv();

    // Rebuilds the three band->rotor combo boxes' item lists from the
    // current rotor1/rotor2 enabled-checkbox + label-edit state
    // (connected to both, live, so toggling a slot off or renaming it
    // updates the combos immediately) -- an item only exists for a slot
    // that is currently checked as enabled, so a disabled slot can never
    // be selected as a band's rotor assignment. Preserves each combo's
    // current selection across the rebuild where the selected slot is
    // still available; falls back to "Kein Rotor" when the previously
    // selected slot just became disabled.
    void refreshBandRotorCombos();

    // ---- Eigener Standort: Locator, genaue Position, Hoehe ---------------
    //
    // Martin, 2026-12-06: "durch eingabe des genauen spottes, ev. der ganz
    // genauen koordinaten als option sollte der standort noch genauer
    // dargestellt werden ... als eingabe nicht nur der grid, sondern ev.
    // auch als option hoehenangabe und ganz genau koordination, jedoch
    // als option". Der Block "Station" hat darum, in dieser Reihenfolge:
    // Locator (4/6 Stellen; 8 oder 10 Stellen werden angenommen und als
    // Position gelesen), den Schalter "Genaue Position verwenden" (AUS
    // als Vorgabe), Breite und Laenge (Dezimalgrad oder Grad/Minuten/
    // Sekunden, siehe core/GeoCoordinate.h), Standorthoehe mit dem Knopf
    // "Hoehe aus Geländedaten", Antennenhoehe.
    //
    //  * Koordinaten eingeben -> der sechsstellige Locator wird von selbst
    //    eingetragen. Tippt man danach von Hand einen anderen Locator,
    //    steht eine stille Zeile da (kein Fehler, kein Sperren): fuer die
    //    Wertung gilt der Locator, fuer Karte und Rotor die Koordinaten.
    //  * Ein 8- oder 10-stelliger Locator im Locatorfeld setzt Breite und
    //    Laenge auf seine Mitte; ContestSettings::ownGrid bekommt davon
    //    die ersten sechs Stellen (die Wertung rechnet damit).
    //  * "Hoehe aus Geländedaten" schlaegt die Hoehe aus den SRTM-Daten
    //    VOR (Zeile + "Uebernehmen"); die Standorthoehe wird nie
    //    ungefragt ueberschrieben.
    void refreshLocationHint();
    void handleGridEdited(const QString& text);
    void handleCoordinatesEdited(const QString& text);
    static void setCoordinateText(QLineEdit* edit, const QString& text);
    void lookupElevation();
    void showElevationSuggestion(double terrainM, const QString& where);

    // Liest die beiden Koordinatenfelder: beide gueltig -> true und
    // (lat, lon) gesetzt; sonst false und `error` mit dem ersten Satz.
    bool readExactCoordinates(double& lat, double& lon, QString* error = nullptr) const;

public:
    // Nur "Genaue Position verwenden" angekreuzt UND die Felder
    // unlesbar? Dann bleibt der Dialog offen (accept() unten), statt
    // eine Position zu speichern, die es nicht gibt.
    void accept() override;

private:

    ContestSettings m_initial;
    QVector<ContestDefinition> m_availableContests;
    CallsignLocatorLookup* m_callsignLocatorLookup = nullptr;

    QLineEdit* m_callsignEdit;
    QLineEdit* m_gridEdit;
    QDoubleSpinBox* m_elevationSpin;
    QDoubleSpinBox* m_antennaHeightSpin;
    // Genaue Position, siehe oben. m_gpsElevationLoader ist ein dem Dialog
    // eigener SrtmTileLoader, unabhaengig von AppController::
    // terrainDataManager() (das Fenster kommt an das Objekt der hoeheren
    // Schicht nicht heran) -- beide lesen und schreiben aber DENSELBEN
    // Kachel-Zwischenspeicher auf der Platte (QStandardPaths::
    // AppDataLocation + "/srtm/"), diese Instanz profitiert also von
    // Kacheln, die das Gelaende schon geholt hat, und umgekehrt. Wird
    // erst beim ersten Klick auf "Hoehe aus Geländedaten" angelegt.
    QCheckBox* m_exactCheck;
    QLineEdit* m_exactLatEdit;
    QLineEdit* m_exactLonEdit;
    QLabel* m_locationHintLabel;
    QPushButton* m_elevationLookupButton;
    QLabel* m_elevationSuggestionLabel;
    QPushButton* m_elevationAcceptButton;
    double m_elevationSuggestionM = 0.0;
    SrtmTileLoader* m_gpsElevationLoader = nullptr;
    QDoubleSpinBox* m_radiusSpin;
    QComboBox* m_contestCombo;

    // Contest-end timestamp for the top-bar countdown (ui/
    // UtcClockWidget.h) -- see ContestSettings::contestEndUtc.
    // m_contestEndSetCheck grays out (not auto-unchecks) m_contestEndEdit
    // when unset, same "off means the rest of the row cannot apply"
    // convention as the rotor-enabled checkboxes below.
    QCheckBox* m_contestEndSetCheck;
    QDateTimeEdit* m_contestEndEdit;
    QLineEdit* m_tciHostEdit;
    QSpinBox* m_tciPortSpin;
    QCheckBox* m_spectrumEnabledCheck;
    QCheckBox* m_spectrumFarbigCheck;
    QLineEdit* m_rigctldHostEdit;
    QSpinBox* m_rigctldPortSpin;
    // Hamlib-Modell, Anschluss und Baudrate für ein rigctld, das DIESES
    // Programm startet (core/RigctldProcess.h) -- genau die drei Felder,
    // die der Rotor seit 2026-09-11 hat. Anschluss leer = rigctld läuft
    // schon, dann zählen nur Host und Port.
    QComboBox* m_rigModelCombo;
    QLineEdit* m_rigDeviceEdit;
    QComboBox* m_rigBaudCombo;
    QLineEdit* m_on4kstUserEdit;
    QLineEdit* m_on4kstPassEdit;
    QLineEdit* m_clusterHostEdit;
    QSpinBox* m_clusterPortSpin;

    // Callsign->grid autofill's external tier (core/
    // CallsignLocatorLookup.h) -- provider choice + credentials, and the
    // one-time CSV import button for the offline imported_locators
    // table. See ContestSettings::callbookProvider etc.
    QComboBox* m_callbookProviderCombo;
    QLineEdit* m_callbookUserEdit;
    QLineEdit* m_callbookPassEdit;
    QPushButton* m_importLocatorsButton;

    // Rotor slot 1 (Kern-Welle 2, generalized) -- see
    // ContestSettings::rotor1Enabled etc.
    QCheckBox* m_rotor1EnabledCheck;
    QLineEdit* m_rotor1LabelEdit;
    QLineEdit* m_rotor1HostEdit;
    QSpinBox* m_rotor1PortSpin;
    QCheckBox* m_rotor1SecondAntennaCheck;
    QDoubleSpinBox* m_rotor1SecondAntennaOffsetSpin;
    // Hamlib rotctld model/device/baud (core/RotorModels.h,
    // core/RotctldProcess.h) -- see ContestSettings::rotor1HamlibModel
    // etc.
    QComboBox* m_rotor1ModelCombo;
    QLineEdit* m_rotor1DeviceEdit;
    QComboBox* m_rotor1BaudCombo;

    // Rotor slot 2 -- see ContestSettings::rotor2Enabled etc.
    QCheckBox* m_rotor2EnabledCheck;
    QLineEdit* m_rotor2LabelEdit;
    // Die feste Antenne: kein Host, kein Port, kein Modell -- nur
    // Bezeichnung und Richtung.
    QCheckBox* m_fixedAntennaCheck;
    QLineEdit* m_fixedAntennaLabelEdit;
    QDoubleSpinBox* m_fixedAntennaBearingSpin;
    QLineEdit* m_rotor2HostEdit;
    QSpinBox* m_rotor2PortSpin;
    QCheckBox* m_rotor2SecondAntennaCheck;
    QDoubleSpinBox* m_rotor2SecondAntennaOffsetSpin;
    // See m_rotor1ModelCombo etc. above -- same fields, slot 2.
    QComboBox* m_rotor2ModelCombo;
    QLineEdit* m_rotor2DeviceEdit;
    QComboBox* m_rotor2BaudCombo;

    // Band -> rotor-slot assignment, see ContestSettings::
    // band144RotorSlot etc. and refreshBandRotorCombos().
    QComboBox* m_band144RotorCombo;
    QComboBox* m_band432RotorCombo;
    QComboBox* m_band1296RotorCombo;
    QComboBox* m_bandOtherRotorCombo;

    // Which RotorWidget paint style both compasses use (core/
    // RotorDialStyle.h) -- one operator-wide combo, not per-slot, see
    // ContestSettings::rotorDialStyle.
    QComboBox* m_rotorDialStyleCombo;

    // Which of the five selectable colour palettes the whole app uses
    // (core/ColorTheme.h) -- see ContestSettings::colorTheme. Its own
    // small "Darstellung" group, not folded into "Rotor-Anzeige" above:
    // this one is app-wide, not rotor-specific.
    QComboBox* m_colorThemeCombo;

    // CW F-key macros (Kern-Welle 2) -- see ContestSettings::cwMacros.
    QVector<QLineEdit*> m_cwMacroEdits;

    // UDP-Contact-Broadcast-Standard (core/BroadcastPublisher.h) --
    // see ContestSettings::broadcastEnabled etc. Off by default, so the
    // checkbox starts unchecked unless the operator already turned it
    // on in a previous session.
    QCheckBox* m_broadcastEnabledCheck;
    QCheckBox* m_updateCheckOnStartupCheck;   // ContestSettings::updateCheckOnStartup
    QLineEdit* m_broadcastHostEdit;
    QSpinBox* m_broadcastPortSpin;

    // Stundenlanger QSO-Mitschnitt (core/QsoAudioRecorder.h,
    // ContestSettings::audioRecordEnabled). Aus, bis ein Ordner steht.
    /// Der Mitschnitt hat hier KEINEN Haken mehr: ein und aus macht
    /// der Knopf in der Statuszeile (Betreiber, 2026-10-22). Der
    /// Zustand geht trotzdem durch diesen Dialog hindurch -- sonst
    /// beendete ein Druck auf OK eine laufende Aufnahme.
    bool m_audioRecordEnabledDurchgereicht = false;
    QComboBox* m_audioRecordDeviceCombo;
    QLineEdit* m_audioRecordFolderEdit;
    QSpinBox*  m_audioRecordRollSpin;
    QSpinBox*  m_audioRecordFreeSpin;
};

} // namespace Contestprogramm
