#include "ui/SettingsDialog.h"

#include "core/QsoAudioCapture.h"

#include "ui/StyleKit.h"

#include "core/RigModels.h"
#include "core/CallsignLocatorLookup.h"
#include "core/GeoCoordinate.h"
#include "core/Maidenhead.h"
#include "core/OwnPosition.h"
#include "core/RotorModels.h"
#include "core/terrain/SrtmTileLoader.h"

#include <algorithm>
#include <cmath>
#include <optional>

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDateTimeEdit>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QDir>
#include <QFileDialog>
#include <QStandardPaths>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSet>
#include <QSizePolicy>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollArea>
#include <QSpinBox>
#include <QTimeZone>
#include <QVBoxLayout>

namespace Contestprogramm {

namespace {

// Bricht einen Hinweistext selbst um. Ein QLabel mit setWordWrap(true) in
// einem Scrollbereich (dieser Dialog) meldet als Hoehe die eines schmalen
// Streifens -- heightForWidth() kommt durch die QScrollArea nicht durch --,
// und die Zeile sitzt dann zwischen viel Leerraum. Ohne Umbruch im Label und
// mit festen Zeilen stimmt die Hoehe. `columns` Zeichen je Zeile; Absaetze
// ("\n") bleiben.
QString wrapHint(const QString& text, int columns = 44)
{
    QStringList lines;
    for (const QString& paragraph : text.split(QLatin1Char('\n'))) {
        QString line;
        const QStringList words = paragraph.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        for (const QString& word : words) {
            if (!line.isEmpty() && line.size() + 1 + word.size() > columns) {
                lines << line;
                line.clear();
            }
            line += (line.isEmpty() ? QString() : QStringLiteral(" ")) + word;
        }
        lines << line;
    }
    return lines.join(QLatin1Char('\n'));
}

} // namespace

SettingsDialog::SettingsDialog(const ContestSettings& initial,
                               const QVector<ContestDefinition>& availableContests,
                               CallsignLocatorLookup* callsignLocatorLookup,
                               QWidget* parent)
    : QDialog(parent)
    , m_initial(initial)
    , m_availableContests(availableContests)
    , m_callsignLocatorLookup(callsignLocatorLookup)
    , m_callsignEdit(new QLineEdit(this))
    , m_gridEdit(new QLineEdit(this))
    , m_elevationSpin(new QDoubleSpinBox(this))
    , m_antennaHeightSpin(new QDoubleSpinBox(this))
    , m_exactCheck(new QCheckBox(QStringLiteral("Genaue Position verwenden"), this))
    , m_exactLatEdit(new QLineEdit(this))
    , m_exactLonEdit(new QLineEdit(this))
    , m_locationHintLabel(new QLabel(this))
    , m_elevationLookupButton(new QPushButton(QStringLiteral("Höhe aus Geländedaten"), this))
    , m_elevationSuggestionLabel(new QLabel(this))
    , m_elevationAcceptButton(new QPushButton(QStringLiteral("Übernehmen"), this))
    , m_radiusSpin(new QDoubleSpinBox(this))
    , m_contestCombo(new QComboBox(this))
    , m_contestEndSetCheck(new QCheckBox(QStringLiteral("Gesetzt"), this))
    , m_contestEndEdit(new QDateTimeEdit(this))
    , m_tciHostEdit(new QLineEdit(this))
    , m_tciPortSpin(new QSpinBox(this))
    , m_spectrumEnabledCheck(new QCheckBox(QStringLiteral("Wasserfall von Longpath holen"), this))
    , m_spectrumFarbigCheck(new QCheckBox(QStringLiteral("In Farbe wie Longpath (statt Bernstein)"), this))
    , m_rigctldHostEdit(new QLineEdit(this))
    , m_rigctldPortSpin(new QSpinBox(this))
    , m_rigModelCombo(new QComboBox(this))
    , m_rigDeviceEdit(new QLineEdit(this))
    , m_rigBaudCombo(new QComboBox(this))
    , m_on4kstUserEdit(new QLineEdit(this))
    , m_on4kstPassEdit(new QLineEdit(this))
    , m_clusterHostEdit(new QLineEdit(this))
    , m_clusterPortSpin(new QSpinBox(this))
    , m_callbookProviderCombo(new QComboBox(this))
    , m_callbookUserEdit(new QLineEdit(this))
    , m_callbookPassEdit(new QLineEdit(this))
    , m_importLocatorsButton(new QPushButton(QStringLiteral("Locator-Liste importieren..."), this))
    , m_rotor1EnabledCheck(new QCheckBox(QStringLiteral("Aktiv"), this))
    , m_rotor1LabelEdit(new QLineEdit(this))
    , m_rotor1HostEdit(new QLineEdit(this))
    , m_rotor1PortSpin(new QSpinBox(this))
    , m_rotor1SecondAntennaCheck(new QCheckBox(QStringLiteral("Zweitantenne aktiv"), this))
    , m_rotor1SecondAntennaOffsetSpin(new QDoubleSpinBox(this))
    , m_rotor1ModelCombo(new QComboBox(this))
    , m_rotor1DeviceEdit(new QLineEdit(this))
    , m_rotor1BaudCombo(new QComboBox(this))
    , m_rotor2EnabledCheck(new QCheckBox(QStringLiteral("Aktiv"), this))
    , m_rotor2LabelEdit(new QLineEdit(this))
    , m_fixedAntennaCheck(new QCheckBox(QStringLiteral("Aktiv"), this))
    , m_fixedAntennaLabelEdit(new QLineEdit(this))
    , m_fixedAntennaBearingSpin(new QDoubleSpinBox(this))
    , m_rotor2HostEdit(new QLineEdit(this))
    , m_rotor2PortSpin(new QSpinBox(this))
    , m_rotor2SecondAntennaCheck(new QCheckBox(QStringLiteral("Zweitantenne aktiv"), this))
    , m_rotor2SecondAntennaOffsetSpin(new QDoubleSpinBox(this))
    , m_rotor2ModelCombo(new QComboBox(this))
    , m_rotor2DeviceEdit(new QLineEdit(this))
    , m_rotor2BaudCombo(new QComboBox(this))
    , m_band144RotorCombo(new QComboBox(this))
    , m_band432RotorCombo(new QComboBox(this))
    , m_band1296RotorCombo(new QComboBox(this))
    , m_bandOtherRotorCombo(new QComboBox(this))
    , m_rotorDialStyleCombo(new QComboBox(this))
    , m_colorThemeCombo(new QComboBox(this))
    , m_broadcastEnabledCheck(new QCheckBox(QStringLiteral("Aktiv"), this))
    , m_updateCheckOnStartupCheck(new QCheckBox(QStringLiteral("Beim Start auf eine neue Fassung prüfen"), this))
    , m_broadcastHostEdit(new QLineEdit(this))
    , m_broadcastPortSpin(new QSpinBox(this))
    , m_audioRecordDeviceCombo(new QComboBox(this))
    , m_audioRecordFolderEdit(new QLineEdit(this))
    , m_audioRecordRollSpin(new QSpinBox(this))
    , m_audioRecordFreeSpin(new QSpinBox(this))
{
    setWindowTitle(QStringLiteral("Contestprogramm - Einstellungen"));

    m_callsignEdit->setText(initial.ownCallsign);
    m_callsignEdit->setMaxLength(16);

    m_gridEdit->setObjectName(QStringLiteral("ownGridEdit"));
    m_gridEdit->setText(initial.ownGrid);
    // Zehn Zeichen, damit ein 8- oder 10-stelliger Locator hineinpasst
    // (JN67VV34 ~ 620 x 460 m). In die Wertung geht davon nur der
    // sechsstellige Anfang, siehe settings().
    m_gridEdit->setMaxLength(10);
    m_gridEdit->setPlaceholderText(QStringLiteral("JN67VV"));
    m_gridEdit->setToolTip(QStringLiteral(
        "Der Locator, der in den Austausch und in die Wertung geht (sechs Stellen, z. B. JN67VV).\n"
        "Acht oder zehn Stellen (JN67VV34, JN67VV34XK) werden als genaue Position gelesen;\n"
        "die Wertung rechnet weiter mit den ersten sechs."));

    m_elevationSpin->setRange(-500.0, 9000.0);
    m_elevationSpin->setSuffix(QStringLiteral(" m"));
    m_elevationSpin->setValue(initial.ownElevationM);

    m_antennaHeightSpin->setRange(0.0, 200.0);
    m_antennaHeightSpin->setSuffix(QStringLiteral(" m"));
    m_antennaHeightSpin->setValue(initial.antennaHeightM);

    // ---- Genaue Position (Option) -----------------------------------------
    m_exactCheck->setObjectName(QStringLiteral("exactPositionCheck"));
    m_exactCheck->setChecked(initial.useExactOwnLocation);
    m_exactCheck->setToolTip(QStringLiteral(
        "Aus (Vorgabe): Karte, Rotorrichtung, Chatfilter und Gelände rechnen mit der Mitte des\n"
        "Locatorfelds -- das kann gut 3 km neben dem Standort liegen.\n"
        "An: sie rechnen mit den Koordinaten unten. Punkte, Entfernungen im Log, Cabrillo und EDI\n"
        "bleiben immer beim Locator -- die Wertung ändert sich dadurch nie."));
    m_exactLatEdit->setObjectName(QStringLiteral("exactLatEdit"));
    m_exactLonEdit->setObjectName(QStringLiteral("exactLonEdit"));
    m_exactLatEdit->setPlaceholderText(QStringLiteral("47.875  oder  47°52'30\"N"));
    m_exactLonEdit->setPlaceholderText(QStringLiteral("13.936  oder  13°56'11\"E"));
    m_exactLatEdit->setToolTip(QStringLiteral(
        "Breite: Dezimalgrad (47.875, auch 47,875) oder Grad/Minuten/Sekunden (47°52'30\"N, 47 52 30 N).\n"
        "Süd und West als Minus oder S/W. Ein ganzes Paar aus der Karten-App (\"47.820300, 13.936400\")\n"
        "kann in eines der beiden Felder eingefügt werden."));
    m_exactLonEdit->setToolTip(QStringLiteral(
        "Länge: Dezimalgrad (13.936) oder Grad/Minuten/Sekunden (13°56'11\"E).\n"
        "West als Minus oder W; Ost als E oder O."));
    if (isUsableExactPosition(initial.ownExactLatitude, initial.ownExactLongitude)) {
        setCoordinateText(m_exactLatEdit, formatDecimalDegrees(initial.ownExactLatitude));
        setCoordinateText(m_exactLonEdit, formatDecimalDegrees(initial.ownExactLongitude));
    }
    m_exactLatEdit->setEnabled(initial.useExactOwnLocation);
    m_exactLonEdit->setEnabled(initial.useExactOwnLocation);
    m_locationHintLabel->setObjectName(QStringLiteral("locationHint"));
    m_locationHintLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);   // Umbruch: wrapHint()
    m_locationHintLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_locationHintLabel->setStyleSheet(QStringLiteral("color: %1;").arg(Style::kTextSecondary()));
    m_elevationSuggestionLabel->setObjectName(QStringLiteral("elevationSuggestion"));
    m_elevationSuggestionLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_elevationSuggestionLabel->setStyleSheet(QStringLiteral("color: %1;").arg(Style::kTextSecondary()));
    m_elevationSuggestionLabel->hide();
    m_elevationAcceptButton->setObjectName(QStringLiteral("elevationAcceptButton"));
    m_elevationAcceptButton->hide();
    m_elevationLookupButton->setObjectName(QStringLiteral("elevationLookupButton"));
    m_elevationLookupButton->setToolTip(QStringLiteral(
        "Schlägt die Standorthöhe aus den SRTM-Geländedaten vor (an den Koordinaten, sonst an der Mitte\n"
        "des Locatorfelds). Es wird nichts überschrieben, bevor Sie „Übernehmen“ drücken."));

    connect(m_exactCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_exactLatEdit->setEnabled(on);
        m_exactLonEdit->setEnabled(on);
        // Gerade eingeschaltet, Felder leer: mit der Mitte des
        // Locatorfelds beginnen, damit man nicht bei null anfaengt.
        double lat = 0.0;
        double lon = 0.0;
        if (on && !readExactCoordinates(lat, lon) && m_exactLatEdit->text().trimmed().isEmpty()
            && m_exactLonEdit->text().trimmed().isEmpty()) {
            if (calculateLatLonFromLocator(m_gridEdit->text(), lat, lon)) {
                setCoordinateText(m_exactLatEdit, formatDecimalDegrees(lat));
                setCoordinateText(m_exactLonEdit, formatDecimalDegrees(lon));
            }
        }
        refreshLocationHint();
    });
    connect(m_gridEdit, &QLineEdit::textEdited, this, &SettingsDialog::handleGridEdited);
    connect(m_exactLatEdit, &QLineEdit::textEdited, this, &SettingsDialog::handleCoordinatesEdited);
    connect(m_exactLonEdit, &QLineEdit::textEdited, this, &SettingsDialog::handleCoordinatesEdited);
    connect(m_elevationLookupButton, &QPushButton::clicked, this, &SettingsDialog::lookupElevation);
    connect(m_elevationAcceptButton, &QPushButton::clicked, this, [this] {
        m_elevationSpin->setValue(m_elevationSuggestionM);
        m_elevationSuggestionLabel->setText(wrapHint(QStringLiteral("Standorthöhe auf %1 m gesetzt.")
                                                .arg(m_elevationSuggestionM, 0, 'f', 0)));
        m_elevationAcceptButton->hide();
    });
    refreshLocationHint();

    m_radiusSpin->setRange(0.0, 5000.0);
    m_radiusSpin->setSuffix(QStringLiteral(" km"));
    // Der Radius tut ZWEIERLEI, und das zweite stand nirgends: er ist
    // die Weite der Karte beim Start UND die Grenze, hinter der eine
    // Chat- oder Clusterzeile gar nicht mehr erscheint
    // (core/GeoFilter.h). Im UKW-Contest zählen die Kilometer -- wer
    // hier 300 stehen lässt, sieht die Stationen nicht, die die Punkte
    // bringen.
    m_radiusSpin->setToolTip(QStringLiteral(
        "Weite der Karte beim Start -- und die Grenze für Chat und Vorschlagsliste: "
        "Stationen weiter weg werden dort nicht angezeigt.\n"
        "Vom Berg aus sind im UKW-Contest 500 bis 800 km üblich.\n"
        "0 heißt: keine Grenze."));
    m_radiusSpin->setValue(initial.radiusKm);

    for (const ContestDefinition& def : m_availableContests) {
        m_contestCombo->addItem(def.name(), def.id());
    }
    const int activeIdx = m_contestCombo->findData(initial.activeContestId);
    if (activeIdx >= 0) {
        m_contestCombo->setCurrentIndex(activeIdx);
    }

    // Contest-end timestamp (ui/UtcClockWidget.h's countdown) -- an
    // operator-set date+time in UTC, per ContestSettings::contestEndUtc.
    // Unset (empty string) is a genuinely different state from "midnight
    // today", so the checkbox -- not an empty/zeroed QDateTimeEdit --
    // carries that distinction; the edit itself always shows a valid
    // value (defaulting to 24h from now, a real 24h contest's duration)
    // whether or not it is currently "active".
    m_contestEndEdit->setDisplayFormat(QStringLiteral("yyyy-MM-dd HH:mm"));
    m_contestEndEdit->setCalendarPopup(true);
    m_contestEndEdit->setTimeZone(QTimeZone::utc());
    QDateTime existingEnd = QDateTime::fromString(initial.contestEndUtc, Qt::ISODate);
    if (existingEnd.isValid()) {
        existingEnd.setTimeZone(QTimeZone::utc());
    }
    const bool hasContestEnd = existingEnd.isValid();
    m_contestEndSetCheck->setChecked(hasContestEnd);
    m_contestEndEdit->setDateTime(hasContestEnd ? existingEnd : QDateTime::currentDateTimeUtc().addSecs(24 * 3600));
    m_contestEndEdit->setEnabled(hasContestEnd);
    connect(m_contestEndSetCheck, &QCheckBox::toggled, m_contestEndEdit, &QWidget::setEnabled);

    // Die beiden TCI-Felder stehen in keinem Layout mehr (siehe die
    // Begründung weiter unten bei networkForm). Ein Kind ohne Layout
    // bekommt von Qt eine Vorgabegeometrie und läge sonst sichtbar in
    // der linken oberen Ecke des Dialogs -- also ausdrücklich
    // verstecken. Gelesen und zurückgeschrieben werden sie weiterhin,
    // damit ein vorhandener Eintrag erhalten bleibt.
    m_tciHostEdit->setText(initial.tciHost);
    m_tciPortSpin->setRange(1, 65535);
    m_tciPortSpin->setValue(initial.tciPort);
    m_spectrumEnabledCheck->setChecked(initial.spectrumEnabled);
    m_spectrumFarbigCheck->setChecked(initial.spectrumFarbig);
    // Adresse nur eingeben, wenn sie auch gebraucht wird.
    auto tciFelderNachziehen = [this](bool an) {
        m_tciHostEdit->setEnabled(an);
        m_tciPortSpin->setEnabled(an);
        m_spectrumFarbigCheck->setEnabled(an);
    };
    connect(m_spectrumEnabledCheck, &QCheckBox::toggled, this, tciFelderNachziehen);
    tciFelderNachziehen(m_spectrumEnabledCheck->isChecked());

    m_rigctldHostEdit->setText(initial.rigctldHost);
    // Das Funkgerät: oben die kurze, nach Wahrscheinlichkeit geordnete
    // Liste (core/RigModels.h), darunter alles, was das INSTALLIERTE
    // Hamlib kennt. Die Nummern wandern zwischen Hamlib-Fassungen, also
    // gewinnt immer die Liste der Maschine; die kurze trägt nur, wenn
    // noch kein Hamlib da ist.
    const QVector<RigModel> installed = rigModelsFromHamlib();
    const auto hamlibNameFor = [&installed](int id) {
        for (const RigModel& model : installed) {
            if (model.hamlibId == id) {
                return model.name;
            }
        }
        return QString();
    };
    QSet<int> alreadyListed;
    for (const RigModel& model : commonRigModels()) {
        const QString fromHamlib = hamlibNameFor(model.hamlibId);
        if (!installed.isEmpty() && fromHamlib.isEmpty()) {
            continue; // Nummer, die dieses Hamlib nicht kennt
        }
        m_rigModelCombo->addItem(model.name, model.hamlibId);
        m_rigModelCombo->setItemData(m_rigModelCombo->count() - 1, model.note, Qt::ToolTipRole);
        alreadyListed.insert(model.hamlibId);
    }
    if (!installed.isEmpty()) {
        m_rigModelCombo->insertSeparator(m_rigModelCombo->count());
        QVector<RigModel> rest;
        for (const RigModel& model : installed) {
            if (!alreadyListed.contains(model.hamlibId)) {
                rest.append(model);
            }
        }
        std::sort(rest.begin(), rest.end(), [](const RigModel& a, const RigModel& b) {
            return a.name.localeAwareCompare(b.name) < 0;
        });
        for (const RigModel& model : rest) {
            m_rigModelCombo->addItem(model.name, model.hamlibId);
        }
    }
    const int rigModelIdx = m_rigModelCombo->findData(initial.rigctldHamlibModel);
    m_rigModelCombo->setCurrentIndex(rigModelIdx >= 0 ? rigModelIdx : 0);

    m_rigDeviceEdit->setText(initial.rigctldDevice);
    m_rigDeviceEdit->setPlaceholderText(QStringLiteral("z.B. /dev/cu.usbserial-1410 — leer: rigctld läuft schon"));

    for (int baud : commonRigBauds()) {
        m_rigBaudCombo->addItem(QString::number(baud), baud);
    }
    const int rigBaudIdx = m_rigBaudCombo->findData(initial.rigctldBaud);
    m_rigBaudCombo->setCurrentIndex(rigBaudIdx >= 0 ? rigBaudIdx : m_rigBaudCombo->findData(115200));

    m_rigctldPortSpin->setRange(1, 65535);
    m_rigctldPortSpin->setValue(initial.rigctldPort);

    m_on4kstUserEdit->setText(initial.on4kstUsername);
    m_on4kstPassEdit->setText(initial.on4kstPassword);
    m_on4kstPassEdit->setEchoMode(QLineEdit::Password);

    m_clusterHostEdit->setText(initial.clusterHost);
    m_clusterPortSpin->setRange(1, 65535);
    m_clusterPortSpin->setValue(initial.clusterPort);

    // Callsign->grid autofill's external tier (core/
    // CallsignLocatorLookup.h) -- see ContestSettings::callbookProvider.
    // "Keine" (None) is the default, same "off unless the operator
    // explicitly configures it" posture as ON4KST/cluster above -- this
    // dials out to a third party using the operator's own account.
    m_callbookProviderCombo->addItem(QStringLiteral("Keine"), static_cast<int>(ContestSettings::CallbookProvider::None));
    m_callbookProviderCombo->addItem(QStringLiteral("QRZ.com"), static_cast<int>(ContestSettings::CallbookProvider::Qrz));
    m_callbookProviderCombo->addItem(QStringLiteral("HamQTH"), static_cast<int>(ContestSettings::CallbookProvider::HamQth));
    const int callbookProviderIdx = m_callbookProviderCombo->findData(static_cast<int>(initial.callbookProvider));
    m_callbookProviderCombo->setCurrentIndex(callbookProviderIdx >= 0 ? callbookProviderIdx : 0);

    m_callbookUserEdit->setText(initial.callbookUsername);
    m_callbookPassEdit->setText(initial.callbookPassword);
    m_callbookPassEdit->setEchoMode(QLineEdit::Password);

    // The import writes straight into ContestDatabase's imported_locators
    // table (see CallsignLocatorLookup::importCsvFile) -- immediately,
    // independent of this dialog's own OK/Cancel, same as any other
    // "does a real thing right now" button. Disabled (not hidden) when
    // no CallsignLocatorLookup was given -- see the constructor's own
    // parameter comment in the header -- so the group box still shows
    // what the button is for, just not clickable yet.
    m_importLocatorsButton->setEnabled(m_callsignLocatorLookup != nullptr);
    connect(m_importLocatorsButton, &QPushButton::clicked, this, &SettingsDialog::importLocatorCsv);

    m_rotor1EnabledCheck->setChecked(initial.rotor1Enabled);
    m_rotor1LabelEdit->setText(initial.rotor1Label);
    m_rotor1LabelEdit->setMaxLength(24);
    m_rotor1HostEdit->setText(initial.rotor1Host);
    m_rotor1PortSpin->setRange(1, 65535);
    m_rotor1PortSpin->setValue(initial.rotor1Port);
    m_rotor1SecondAntennaCheck->setChecked(initial.rotor1SecondAntennaEnabled);
    m_rotor1SecondAntennaOffsetSpin->setRange(-360.0, 360.0);
    m_rotor1SecondAntennaOffsetSpin->setSuffix(QStringLiteral(" °"));
    m_rotor1SecondAntennaOffsetSpin->setValue(initial.rotor1SecondAntennaOffsetDeg);

    // Hamlib model/device/baud for this slot's rotctld (core/
    // RotorModels.h, core/RotctldProcess.h) -- see
    // ContestSettings::rotor1HamlibModel etc. commonRotorModels()'s own
    // first entry is Yaesu GS-232A (601), the operator's confirmed
    // rotor, so a fresh install lands on it without searching the list.
    for (const RotorModel& model : commonRotorModels()) {
        m_rotor1ModelCombo->addItem(model.name, model.hamlibId);
        m_rotor1ModelCombo->setItemData(m_rotor1ModelCombo->count() - 1, model.note, Qt::ToolTipRole);
    }
    const int rotor1ModelIdx = m_rotor1ModelCombo->findData(initial.rotor1HamlibModel);
    m_rotor1ModelCombo->setCurrentIndex(rotor1ModelIdx >= 0 ? rotor1ModelIdx : 0);

    m_rotor1DeviceEdit->setText(initial.rotor1Device);
    m_rotor1DeviceEdit->setPlaceholderText(QStringLiteral("z.B. /dev/tty.usbserial-1410"));

    for (int baud : commonRotorBauds()) {
        m_rotor1BaudCombo->addItem(QString::number(baud), baud);
    }
    const int rotor1BaudIdx = m_rotor1BaudCombo->findData(initial.rotor1Baud);
    m_rotor1BaudCombo->setCurrentIndex(rotor1BaudIdx >= 0 ? rotor1BaudIdx : m_rotor1BaudCombo->findData(9600));

    m_rotor2EnabledCheck->setChecked(initial.rotor2Enabled);
    m_rotor2LabelEdit->setText(initial.rotor2Label);
    m_rotor2LabelEdit->setMaxLength(24);
    m_fixedAntennaCheck->setChecked(initial.fixedAntennaEnabled);
    m_fixedAntennaLabelEdit->setText(initial.fixedAntennaLabel);
    m_fixedAntennaLabelEdit->setMaxLength(24);
    m_fixedAntennaLabelEdit->setPlaceholderText(QStringLiteral("Antenne Fix"));
    m_fixedAntennaBearingSpin->setRange(0.0, 359.0);
    m_fixedAntennaBearingSpin->setDecimals(0);
    m_fixedAntennaBearingSpin->setSuffix(QStringLiteral(" °"));
    m_fixedAntennaBearingSpin->setWrapping(true);
    m_fixedAntennaBearingSpin->setValue(initial.fixedAntennaBearingDeg);
    m_rotor2HostEdit->setText(initial.rotor2Host);
    m_rotor2PortSpin->setRange(1, 65535);
    m_rotor2PortSpin->setValue(initial.rotor2Port);
    m_rotor2SecondAntennaCheck->setChecked(initial.rotor2SecondAntennaEnabled);
    m_rotor2SecondAntennaOffsetSpin->setRange(-360.0, 360.0);
    m_rotor2SecondAntennaOffsetSpin->setSuffix(QStringLiteral(" °"));
    m_rotor2SecondAntennaOffsetSpin->setValue(initial.rotor2SecondAntennaOffsetDeg);

    // See the rotor1 block above -- same setup, slot 2.
    for (const RotorModel& model : commonRotorModels()) {
        m_rotor2ModelCombo->addItem(model.name, model.hamlibId);
        m_rotor2ModelCombo->setItemData(m_rotor2ModelCombo->count() - 1, model.note, Qt::ToolTipRole);
    }
    const int rotor2ModelIdx = m_rotor2ModelCombo->findData(initial.rotor2HamlibModel);
    m_rotor2ModelCombo->setCurrentIndex(rotor2ModelIdx >= 0 ? rotor2ModelIdx : 0);

    m_rotor2DeviceEdit->setText(initial.rotor2Device);
    m_rotor2DeviceEdit->setPlaceholderText(QStringLiteral("z.B. /dev/tty.usbserial-70CM"));

    for (int baud : commonRotorBauds()) {
        m_rotor2BaudCombo->addItem(QString::number(baud), baud);
    }
    const int rotor2BaudIdx = m_rotor2BaudCombo->findData(initial.rotor2Baud);
    m_rotor2BaudCombo->setCurrentIndex(rotor2BaudIdx >= 0 ? rotor2BaudIdx : m_rotor2BaudCombo->findData(9600));

    // A disabled slot's own connection/label details are moot, and it
    // cannot be picked as a band's rotor assignment either (see
    // refreshBandRotorCombos()) -- graying them out here matches this
    // codebase's established convention for "off means the rest of the
    // row cannot apply" (see e.g. WinAntenna's checkbox).
    const auto applyRotor1EnabledState = [this](bool enabled) {
        m_rotor1LabelEdit->setEnabled(enabled);
        m_rotor1HostEdit->setEnabled(enabled);
        m_rotor1PortSpin->setEnabled(enabled);
        m_rotor1SecondAntennaCheck->setEnabled(enabled);
        m_rotor1SecondAntennaOffsetSpin->setEnabled(enabled);
        m_rotor1ModelCombo->setEnabled(enabled);
        m_rotor1DeviceEdit->setEnabled(enabled);
        m_rotor1BaudCombo->setEnabled(enabled);
    };
    applyRotor1EnabledState(m_rotor1EnabledCheck->isChecked());
    connect(m_rotor1EnabledCheck, &QCheckBox::toggled, this, applyRotor1EnabledState);

    const auto applyRotor2EnabledState = [this](bool enabled) {
        m_rotor2LabelEdit->setEnabled(enabled);
        m_rotor2HostEdit->setEnabled(enabled);
        m_rotor2PortSpin->setEnabled(enabled);
        m_rotor2SecondAntennaCheck->setEnabled(enabled);
        m_rotor2SecondAntennaOffsetSpin->setEnabled(enabled);
        m_rotor2ModelCombo->setEnabled(enabled);
        m_rotor2DeviceEdit->setEnabled(enabled);
        m_rotor2BaudCombo->setEnabled(enabled);
    };
    applyRotor2EnabledState(m_rotor2EnabledCheck->isChecked());
    connect(m_rotor2EnabledCheck, &QCheckBox::toggled, this, applyRotor2EnabledState);

    // Band -> rotor-slot combos: built from the two slots' current
    // enabled/label state, then seeded from `initial`'s actual per-band
    // assignment (a combo's item list has no "previous selection" to
    // preserve yet on this first call -- see refreshBandRotorCombos()).
    refreshBandRotorCombos();
    const auto selectRotorSlot = [](QComboBox* combo, ContestSettings::RotorSlot slot) {
        const int idx = combo->findData(static_cast<int>(slot));
        combo->setCurrentIndex(idx >= 0 ? idx : 0);
    };
    selectRotorSlot(m_band144RotorCombo, initial.band144RotorSlot);
    selectRotorSlot(m_band432RotorCombo, initial.band432RotorSlot);
    selectRotorSlot(m_band1296RotorCombo, initial.band1296RotorSlot);
    selectRotorSlot(m_bandOtherRotorCombo, initial.bandOtherRotorSlot);

    // Live sync: a slot being disabled or renamed while the dialog is
    // still open must be reflected in the band combos immediately, not
    // only after the next SettingsDialog run.
    connect(m_rotor1EnabledCheck, &QCheckBox::toggled, this, &SettingsDialog::refreshBandRotorCombos);
    connect(m_rotor2EnabledCheck, &QCheckBox::toggled, this, &SettingsDialog::refreshBandRotorCombos);
    connect(m_rotor1LabelEdit, &QLineEdit::textChanged, this, &SettingsDialog::refreshBandRotorCombos);
    connect(m_rotor2LabelEdit, &QLineEdit::textChanged, this, &SettingsDialog::refreshBandRotorCombos);

    // Which of RotorWidget's four paint styles both compasses use --
    // one operator-wide combo, see ContestSettings::rotorDialStyle.
    // Names match the mockups this pass followed (Rotor-A/-B/-C.dc.html,
    // plus Design2.dc.html for the newer "Digital" style) and RotorWidget::
    // showOptionsPopup()'s own menu labels exactly, so the same style
    // reads identically in both places.
    m_rotorDialStyleCombo->addItem(QStringLiteral("Kompass (360°)"), static_cast<int>(RotorDialStyle::FullCompass));
    m_rotorDialStyleCombo->addItem(QStringLiteral("Skala (linear)"), static_cast<int>(RotorDialStyle::LinearScale));
    m_rotorDialStyleCombo->addItem(QStringLiteral("Rotor-Box (Bogen)"), static_cast<int>(RotorDialStyle::PartialArc));
    m_rotorDialStyleCombo->addItem(QStringLiteral("Digital (Zahlen)"), static_cast<int>(RotorDialStyle::Digital));
    const int rotorDialStyleIdx = m_rotorDialStyleCombo->findData(static_cast<int>(initial.rotorDialStyle));
    m_rotorDialStyleCombo->setCurrentIndex(rotorDialStyleIdx >= 0 ? rotorDialStyleIdx : 0);

    // App-wide colour theme (core/ColorTheme.h) -- built from
    // allColorThemes()/colorThemeDisplayName() rather than a hand-typed
    // list, so a future sixth theme only needs adding there, not here
    // too.
    for (ColorTheme theme : allColorThemes()) {
        m_colorThemeCombo->addItem(colorThemeDisplayName(theme), static_cast<int>(theme));
    }
    const int colorThemeIdx = m_colorThemeCombo->findData(static_cast<int>(initial.colorTheme));
    m_colorThemeCombo->setCurrentIndex(colorThemeIdx >= 0 ? colorThemeIdx : 0);

    // Off by default -- see ContestSettings::broadcastEnabled.
    // Der Haken ist weg (siehe unten); der Zustand geht unveraendert
    // durch, damit ein Druck auf OK waehrend einer laufenden
    // Aufnahme sie nicht beendet.
    m_audioRecordEnabledDurchgereicht = initial.audioRecordEnabled;

    // Die Geraeteliste kommt vom System, nicht aus einer Vorgabe. Der
    // erste Eintrag ist der Standardeingang und steht fuer „leer" --
    // damit ein Umstecken am Rechner nicht eine Einstellung ins Leere
    // zeigen laesst.
    m_audioRecordDeviceCombo->addItem(QStringLiteral("(Standardeingang)"), QString());
    for (const QString& name : QsoAudioCapture::inputDeviceNames()) {
        m_audioRecordDeviceCombo->addItem(name, name);
    }
    const int geraetIdx = m_audioRecordDeviceCombo->findData(initial.audioRecordDevice);
    m_audioRecordDeviceCombo->setCurrentIndex(geraetIdx >= 0 ? geraetIdx : 0);
    m_audioRecordDeviceCombo->setToolTip(QStringLiteral(
        "Fuer Empfang UND eigene Stimme ein Aggregat-Geraet waehlen "
        "(macOS: Audio-MIDI-Setup) \u2014 links Empfang, rechts Mikrofon. "
        "Zwei getrennte Geraete haetten zwei Takte und liefen ueber "
        "Stunden auseinander."));

    m_audioRecordFolderEdit->setObjectName(QStringLiteral("audioRecordFolderEdit"));
    m_audioRecordFolderEdit->setText(initial.audioRecordFolder);
    m_audioRecordFolderEdit->setPlaceholderText(
        QStringLiteral("leer = kein Mitschnitt"));
    m_audioRecordFolderEdit->setToolTip(QStringLiteral(
        "Ein VOLLSTAENDIGER Pfad, zum Beispiel /Users/ich/Desktop/Mitschnitte.\n"
        "Der Ordner wird angelegt, wenn es ihn noch nicht gibt \u2014 aber nur "
        "sein letztes Stueck.\n\nEin Name allein (\u201edesktop\u201c) ist KEIN Pfad: "
        "er zaehlt vom Arbeitsordner des Programms aus, und der ist bei "
        "einer Mac-App die Wurzel des Laufwerks. Dort darf niemand "
        "schreiben, und der Mitschnitt faengt nicht an.\n\nMit dem Knopf "
        "daneben kommt man um die Frage herum \u2014 er legt auch neue Ordner "
        "an."));

    m_audioRecordRollSpin->setRange(0, 24 * 60);
    m_audioRecordRollSpin->setValue(initial.audioRecordRollMinutes);
    m_audioRecordRollSpin->setSuffix(QStringLiteral(" min"));
    m_audioRecordRollSpin->setSpecialValueText(QStringLiteral("nie"));
    m_audioRecordRollSpin->setToolTip(QStringLiteral(
        "Nach dieser Zeit beginnt eine neue Datei. Eine WAV-Datei fasst "
        "knapp 4 GB \u2014 bei 48 kHz Stereo gut sechs Stunden; danach ist "
        "sie kaputt, nicht voll. Und ein Absturz kostet nur die laufende "
        "Datei."));

    m_audioRecordFreeSpin->setRange(0, 90);
    m_audioRecordFreeSpin->setValue(initial.audioRecordMinFreePercent);
    m_audioRecordFreeSpin->setSuffix(QStringLiteral(" %"));
    m_audioRecordFreeSpin->setToolTip(QStringLiteral(
        "Darunter hoert der Mitschnitt auf und sagt, warum. 0 schaltet "
        "die Wache ab \u2014 dann laeuft die Platte voll."));

    m_broadcastEnabledCheck->setChecked(initial.broadcastEnabled);
    m_updateCheckOnStartupCheck->setChecked(initial.updateCheckOnStartup);
    m_broadcastHostEdit->setText(initial.broadcastHost);
    m_broadcastPortSpin->setRange(1, 65535);
    m_broadcastPortSpin->setValue(initial.broadcastPort);

    auto* contestEndRow = new QWidget(this);
    auto* contestEndLayout = new QHBoxLayout(contestEndRow);
    contestEndLayout->setContentsMargins(0, 0, 0, 0);
    contestEndLayout->addWidget(m_contestEndSetCheck);
    contestEndLayout->addWidget(m_contestEndEdit);
    contestEndLayout->addStretch();

    auto* stationForm = new QFormLayout();
    stationForm->addRow(QStringLiteral("Eigenes Rufzeichen:"), m_callsignEdit);
    stationForm->addRow(QStringLiteral("Eigener Locator:"), m_gridEdit);
    stationForm->addRow(QString(), m_exactCheck);
    stationForm->addRow(QStringLiteral("Breite:"), m_exactLatEdit);
    stationForm->addRow(QStringLiteral("Länge:"), m_exactLonEdit);
    stationForm->addRow(QString(), m_locationHintLabel);
    auto* elevationRow = new QWidget(this);
    auto* elevationRowLayout = new QHBoxLayout(elevationRow);
    elevationRowLayout->setContentsMargins(0, 0, 0, 0);
    elevationRowLayout->addWidget(m_elevationSpin);
    elevationRowLayout->addWidget(m_elevationLookupButton);
    elevationRowLayout->addStretch();
    stationForm->addRow(QStringLiteral("Standorthöhe:"), elevationRow);
    // Text ueber die ganze Breite, der Knopf darunter -- neben dem Knopf
    // bricht der Satz auf fuenf Zeilen um.
    auto* elevationSuggestionRow = new QWidget(this);
    auto* elevationSuggestionLayout = new QVBoxLayout(elevationSuggestionRow);
    elevationSuggestionLayout->setContentsMargins(0, 0, 0, 0);
    elevationSuggestionLayout->setSpacing(4);
    elevationSuggestionLayout->addWidget(m_elevationSuggestionLabel);
    auto* acceptRow = new QHBoxLayout();
    acceptRow->setContentsMargins(0, 0, 0, 0);
    acceptRow->addWidget(m_elevationAcceptButton);
    acceptRow->addStretch();
    elevationSuggestionLayout->addLayout(acceptRow);
    stationForm->addRow(QString(), elevationSuggestionRow);
    stationForm->addRow(QStringLiteral("Antennenhöhe:"), m_antennaHeightSpin);
    stationForm->addRow(QStringLiteral("Radius (Karte + Chatfilter):"), m_radiusSpin);
    stationForm->addRow(QStringLiteral("Aktiver Contest:"), m_contestCombo);
    stationForm->addRow(QStringLiteral("Contest-Ende (UTC):"), contestEndRow);

    auto* stationGroup = new QGroupBox(QStringLiteral("Station"), this);
    stationGroup->setLayout(stationForm);

    // Active: RigctldClient reads this host/port to reach the contest
    // station's CAT radio (TS-590/K3 via Hamlib rigctld, default port
    // 4532 -- see ContestSettings.h).
    auto* catForm = new QFormLayout();
    catForm->addRow(QStringLiteral("Funkgerät:"), m_rigModelCombo);
    catForm->addRow(QStringLiteral("Anschluss:"), m_rigDeviceEdit);
    catForm->addRow(QStringLiteral("Baudrate:"), m_rigBaudCombo);
    catForm->addRow(QStringLiteral("rigctld-Host:"), m_rigctldHostEdit);
    catForm->addRow(QStringLiteral("rigctld-Port:"), m_rigctldPortSpin);
    // What the three fields above are FOR -- the program starts rigctld
    // itself now (core/RigctldProcess.h), exactly as it has started
    // rotctld for the rotor since 2026-09-11. Worth saying plainly,
    // because the escape hatch (leave the port empty, run rigctld your
    // own way) is not something a dialog shows by itself.
    auto* catHint = new QLabel(
        QStringLiteral("Mit einem Anschluss startet das Programm rigctld selbst, wie beim Rotor.\n"
                       "Feld leer lassen, wenn rigctld schon von Hand läuft — dann gelten nur Host und Port.\n"
                       "Anschluss finden: ls /dev/cu.*   ·   Baudrate muss zum Menü des Geräts passen,\n"
                       "PTT dort auf CAT (beim TS-590S z. B. Menü Nr. 62, beim TS-590SG Nr. 68)."),
        this);
    catHint->setWordWrap(true);
    // Mono, weil ein Gerätepfad Zeichen für Zeichen gelesen wird.
    catHint->setTextInteractionFlags(Qt::TextSelectableByMouse);
    catHint->setFont(Style::monoFont(catHint->font(), Style::kFontSmall));
    catHint->setObjectName(QStringLiteral("rigctldHint"));
    catForm->addRow(catHint);

    auto* catGroup = new QGroupBox(QStringLiteral("CAT (rigctld)"), this);
    catGroup->setLayout(catForm);

    // ON4KST credentials are used by On4kstClient, but live connection
    // to the real server is deliberately left to the operator (see
    // AppController::applyNetworkSettings).
    //
    // TCI-Host/-Port standen hier bis zum 2026-10-16 nur herum: zwei
    // Felder, die nichts taten, weil es nichts gab, das sie benutzte.
    // Damals stand hier „angeboten werden sie wieder, wenn es etwas
    // gibt, das sie benutzt." Seit dem 2026-11-01 gibt es das:
    // SpectrumClient holt über genau diese Adresse das fertige
    // Spektrum für das Wasserfall-Panel. CAT geht weiterhin über
    // rigctld, nicht über TCI -- diese Verbindung HOLT nur ein Bild
    // und bedient nichts.
    auto* spektrumForm = new QFormLayout();
    spektrumForm->addRow(QString(), m_spectrumEnabledCheck);
    spektrumForm->addRow(QString(), m_spectrumFarbigCheck);
    spektrumForm->addRow(QStringLiteral("Longpath-Host:"), m_tciHostEdit);
    spektrumForm->addRow(QStringLiteral("Longpath-Port:"), m_tciPortSpin);
    auto* spektrumGroup = new QGroupBox(QStringLiteral("Wasserfall (Longpath, TCI)"), this);
    spektrumGroup->setLayout(spektrumForm);

    auto* networkForm = new QFormLayout();
    networkForm->addRow(QStringLiteral("ON4KST-Benutzer:"), m_on4kstUserEdit);
    networkForm->addRow(QStringLiteral("ON4KST-Passwort:"), m_on4kstPassEdit);
    // DxClusterClient -- a second, independent spot source alongside
    // ON4KST (see ContestSettings::clusterHost/clusterPort). No fixed
    // public host the way ON4KST has one, so both fields are always
    // active/editable here.
    networkForm->addRow(QStringLiteral("DX-Cluster-Host:"), m_clusterHostEdit);
    networkForm->addRow(QStringLiteral("DX-Cluster-Port:"), m_clusterPortSpin);

    auto* networkGroup = new QGroupBox(QStringLiteral("Netzwerk (ON4KST, DX-Cluster)"), this);
    networkGroup->setLayout(networkForm);

    // Callsign->grid autofill: local import first (offline, see
    // CallsignLocatorLookup::importCsvFile), QRZ/HamQTH as the network
    // fallback (see ContestSettings::callbookProvider etc.).
    auto* callbookForm = new QFormLayout();
    callbookForm->addRow(QStringLiteral("Anbieter:"), m_callbookProviderCombo);
    callbookForm->addRow(QStringLiteral("Benutzername:"), m_callbookUserEdit);
    callbookForm->addRow(QStringLiteral("Passwort:"), m_callbookPassEdit);
    callbookForm->addRow(QStringLiteral("Lokale Liste:"), m_importLocatorsButton);

    auto* callbookGroup = new QGroupBox(QStringLiteral("Rufzeichen-Nachschlagen"), this);
    callbookGroup->setLayout(callbookForm);

    // Two independent, individually optional rotor slots (Kern-Welle 2,
    // generalized) -- each with its own enabled toggle, free-text
    // label, rotctld host/port, and an optional fixed-offset second
    // antenna. See ContestSettings::rotor1Enabled etc. and RotctldClient.
    auto* rotor1SecondRow = new QWidget(this);
    auto* rotor1SecondLayout = new QHBoxLayout(rotor1SecondRow);
    rotor1SecondLayout->setContentsMargins(0, 0, 0, 0);
    rotor1SecondLayout->addWidget(m_rotor1SecondAntennaCheck);
    rotor1SecondLayout->addWidget(new QLabel(QStringLiteral("Versatz:"), rotor1SecondRow));
    rotor1SecondLayout->addWidget(m_rotor1SecondAntennaOffsetSpin);
    rotor1SecondLayout->addStretch();

    auto* rotor1Form = new QFormLayout();
    rotor1Form->addRow(QStringLiteral("Aktiv:"), m_rotor1EnabledCheck);
    rotor1Form->addRow(QStringLiteral("Bezeichnung:"), m_rotor1LabelEdit);
    rotor1Form->addRow(QStringLiteral("rotctld-Host:"), m_rotor1HostEdit);
    rotor1Form->addRow(QStringLiteral("rotctld-Port:"), m_rotor1PortSpin);
    rotor1Form->addRow(QStringLiteral("Hamlib-Modell:"), m_rotor1ModelCombo);
    rotor1Form->addRow(QStringLiteral("Serielles Gerät:"), m_rotor1DeviceEdit);
    rotor1Form->addRow(QStringLiteral("Baudrate:"), m_rotor1BaudCombo);
    rotor1Form->addRow(QStringLiteral("Zweitantenne:"), rotor1SecondRow);

    auto* rotor1Group = new QGroupBox(QStringLiteral("Rotor 1"), this);
    rotor1Group->setLayout(rotor1Form);

    auto* rotor2SecondRow = new QWidget(this);
    auto* rotor2SecondLayout = new QHBoxLayout(rotor2SecondRow);
    rotor2SecondLayout->setContentsMargins(0, 0, 0, 0);
    rotor2SecondLayout->addWidget(m_rotor2SecondAntennaCheck);
    rotor2SecondLayout->addWidget(new QLabel(QStringLiteral("Versatz:"), rotor2SecondRow));
    rotor2SecondLayout->addWidget(m_rotor2SecondAntennaOffsetSpin);
    rotor2SecondLayout->addStretch();

    auto* rotor2Form = new QFormLayout();
    rotor2Form->addRow(QStringLiteral("Aktiv:"), m_rotor2EnabledCheck);
    rotor2Form->addRow(QStringLiteral("Bezeichnung:"), m_rotor2LabelEdit);
    rotor2Form->addRow(QStringLiteral("rotctld-Host:"), m_rotor2HostEdit);
    rotor2Form->addRow(QStringLiteral("rotctld-Port:"), m_rotor2PortSpin);
    rotor2Form->addRow(QStringLiteral("Hamlib-Modell:"), m_rotor2ModelCombo);
    rotor2Form->addRow(QStringLiteral("Serielles Gerät:"), m_rotor2DeviceEdit);
    rotor2Form->addRow(QStringLiteral("Baudrate:"), m_rotor2BaudCombo);
    rotor2Form->addRow(QStringLiteral("Zweitantenne:"), rotor2SecondRow);

    auto* rotor2Group = new QGroupBox(QStringLiteral("Rotor 2"), this);
    rotor2Group->setLayout(rotor2Form);

    // Eine Antenne ohne Rotor: steht fest in eine Richtung und zeigt
    // dasselbe Instrument wie die beiden drehbaren (Martin,
    // 2026-10-08). Darum auch nur zwei Angaben -- was sie ist und
    // wohin sie schaut.
    auto* fixedForm = new QFormLayout();
    fixedForm->addRow(QStringLiteral("Aktiv:"), m_fixedAntennaCheck);
    fixedForm->addRow(QStringLiteral("Bezeichnung:"), m_fixedAntennaLabelEdit);
    fixedForm->addRow(QStringLiteral("Feste Richtung:"), m_fixedAntennaBearingSpin);
    auto* fixedGroup = new QGroupBox(QStringLiteral("Antenne Fix (ohne Rotor)"), this);
    fixedGroup->setLayout(fixedForm);
    const auto fixedEnabledChanged = [this](bool an) {
        m_fixedAntennaLabelEdit->setEnabled(an);
        m_fixedAntennaBearingSpin->setEnabled(an);
    };
    connect(m_fixedAntennaCheck, &QCheckBox::toggled, this, fixedEnabledChanged);
    fixedEnabledChanged(m_fixedAntennaCheck->isChecked());

    // Explicit per-band rotor assignment -- combo items are the current
    // labels of whichever slot(s) are enabled, plus "Kein Rotor" (see
    // refreshBandRotorCombos()). "144 MHz"/"432 MHz"/"1296 MHz" name the
    // actual amateur-radio bands (fixed, independent of whatever the
    // operator names their rotors); the parenthetical nicknames are
    // purely informational.
    auto* bandRoutingForm = new QFormLayout();
    bandRoutingForm->addRow(QStringLiteral("144 MHz (2m):"), m_band144RotorCombo);
    bandRoutingForm->addRow(QStringLiteral("432 MHz (70cm):"), m_band432RotorCombo);
    bandRoutingForm->addRow(QStringLiteral("1296 MHz (23cm):"), m_band1296RotorCombo);
    // Alles übrige in einer Zeile: auf Kurzwelle hängt an einem Rotor
    // in aller Regel eine Antenne für mehrere Bänder, eine Zeile je
    // Band wäre acht Mal dieselbe Antwort.
    bandRoutingForm->addRow(QStringLiteral("Übrige Bänder (Kurzwelle …):"), m_bandOtherRotorCombo);

    auto* bandRoutingGroup = new QGroupBox(QStringLiteral("Band-Zuordnung"), this);
    bandRoutingGroup->setLayout(bandRoutingForm);

    // Rotor-display style -- one operator-wide choice for both
    // compasses (see ContestSettings::rotorDialStyle and
    // RotorWidget::setDialStyle()), not per-slot like Rotor 1/Rotor 2
    // above.
    auto* rotorDisplayForm = new QFormLayout();
    rotorDisplayForm->addRow(QStringLiteral("Darstellung:"), m_rotorDialStyleCombo);

    auto* rotorDisplayGroup = new QGroupBox(QStringLiteral("Rotor-Anzeige"), this);
    rotorDisplayGroup->setLayout(rotorDisplayForm);

    // App-wide colour theme -- see ContestSettings::colorTheme. Its own
    // group (not folded into "Rotor-Anzeige" above): this choice affects
    // the entire app, not just the rotor compasses.
    auto* appearanceForm = new QFormLayout();
    appearanceForm->addRow(QStringLiteral("Farbthema:"), m_colorThemeCombo);

    auto* appearanceGroup = new QGroupBox(QStringLiteral("Darstellung"), this);
    appearanceGroup->setLayout(appearanceForm);

    // ── Fassung ──────────────────────────────────────────────────────
    //
    // Der Haken schaltet die Abfrage beim Start ab (siehe
    // MainWindow::starteFassungspruefung()). An heisst: eine Abfrage
    // an GitHub, fuenf Sekunden nach dem Start, Ergebnis neben der
    // Fassung in der Statuszeile. Aus heisst: dort steht „Pruefung
    // aus" -- nicht nichts, damit eine fehlende Meldung nicht fuer
    // „alles aktuell" genommen wird.
    auto* fassungForm = new QFormLayout();
    fassungForm->addRow(QStringLiteral("Prüfung:"), m_updateCheckOnStartupCheck);

    auto* fassungGroup = new QGroupBox(QStringLiteral("Fassung"), this);
    fassungGroup->setLayout(fassungForm);

    // CW F-key macros (Kern-Welle 2) -- editable templates with
    // {call}/{exchange} placeholders, see ui/CwMacroPanel.h.
    auto* cwForm = new QFormLayout();
    for (int i = 0; i < initial.cwMacros.size() && i < 6; ++i) {
        auto* edit = new QLineEdit(initial.cwMacros.at(i), this);
        m_cwMacroEdits.append(edit);
        cwForm->addRow(QStringLiteral("F%1:").arg(i + 1), edit);
    }

    auto* cwGroup = new QGroupBox(QStringLiteral("CW-Makros"), this);
    cwGroup->setLayout(cwForm);

    // UDP-Contact-Broadcast-Standard (core/BroadcastPublisher.h) --
    // same N1MM-format <contactinfo>/<RadioInfo> broadcast N1MM+/
    // DXLog.net implement, so AirScout/KST4Contest-style tools can pick
    // this program's QSOs up "for free". Off by default -- see
    // ContestSettings::broadcastEnabled.
    auto* broadcastForm = new QFormLayout();
    broadcastForm->addRow(QStringLiteral("Broadcast:"), m_broadcastEnabledCheck);
    broadcastForm->addRow(QStringLiteral("Ziel-Host:"), m_broadcastHostEdit);
    broadcastForm->addRow(QStringLiteral("Ziel-Port:"), m_broadcastPortSpin);

    auto* broadcastGroup = new QGroupBox(QStringLiteral("UDP-Broadcast (N1MM-Format)"), this);
    broadcastGroup->setLayout(broadcastForm);

    // ── Mitschnitt ───────────────────────────────────────────────────
    //
    // Unabhaengig von jeder Konsole: hier haengt ein gewoehnliches
    // Eingangsgeraet des Rechners, kein SDR-Programm. Damit schneidet
    // das Logprogramm am Flex genauso mit wie an einem Geraet, das
    // Longpath gar nicht kennt (Betreiber, 2026-10-22).
    auto* audioForm = new QFormLayout();
    // ── Hier stand ein Haken „Aktiv" ────────────────────────────────
    //
    // Er ist weg. Betreiber am 2026-10-22: „mitschnitt sollte nicht
    // automatisch starten, ein und aus auf meinen befehl." Ein Haken,
    // der nach jedem Start aus ist, luegt ueber seinen eigenen
    // Zweck -- und zwei Schalter fuer eine Sache werden frueher oder
    // spaeter uneins.
    //
    // Diese Seite stellt nur noch EIN: Geraet, Ordner, Dateilaenge,
    // Platzgrenze. Ein und aus macht der Knopf in der Statuszeile.
    auto* audioHinweis = new QLabel(
        QStringLiteral("Ein und aus unten rechts in der Statuszeile."), this);
    audioHinweis->setStyleSheet(
        QStringLiteral("color: %1;").arg(Style::kTextSecondary()));
    audioForm->addRow(QStringLiteral("Mitschnitt:"), audioHinweis);
    audioForm->addRow(QStringLiteral("Tongeraet:"), m_audioRecordDeviceCombo);
    // ── Ein Knopf statt eines getippten Pfades ───────────────────────
    //
    // Betreiber am 2026-10-22, vor genau diesem Feld: „wie kann ich
    // hier einen ordner anlegen bzw suchen." Im Feld stand
    // „desktop" -- ein Name, kein Pfad. QDir::mkpath haette daraus
    // „/desktop" gemacht, und daran scheitert jede Aufnahme still.
    //
    // Der Waehler von Qt kann beides, was er fragt: suchen UND einen
    // neuen Ordner anlegen. EdiExportDialog macht es seit jeher so.
    auto* audioFolderButton = new QPushButton(QStringLiteral("Ordner..."), this);
    audioFolderButton->setObjectName(QStringLiteral("audioRecordFolderButton"));
    connect(audioFolderButton, &QPushButton::clicked, this, [this]() {
        QString start = m_audioRecordFolderEdit->text().trimmed();
        if (start.isEmpty() || !QDir::isAbsolutePath(start)) {
            start = QStandardPaths::writableLocation(
                QStandardPaths::DesktopLocation);
        }
        const QString gewaehlt = QFileDialog::getExistingDirectory(
            this, QStringLiteral("Ordner fuer den QSO-Mitschnitt"), start);
        if (!gewaehlt.isEmpty()) {
            m_audioRecordFolderEdit->setText(gewaehlt);
        }
    });
    auto* audioFolderRow = new QHBoxLayout();
    audioFolderRow->setContentsMargins(0, 0, 0, 0);
    audioFolderRow->addWidget(m_audioRecordFolderEdit, 1);
    audioFolderRow->addWidget(audioFolderButton);
    audioForm->addRow(QStringLiteral("Ordner:"), audioFolderRow);
    audioForm->addRow(QStringLiteral("Neue Datei nach:"), m_audioRecordRollSpin);
    audioForm->addRow(QStringLiteral("Mindestens frei:"), m_audioRecordFreeSpin);

    auto* audioGroup = new QGroupBox(
        QStringLiteral("QSO-Mitschnitt (stundenlang, geraeteunabhaengig)"), this);
    audioGroup->setLayout(audioForm);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    // Eight group boxes stacked vertically routinely exceed a laptop's
    // screen height (reported: dialog taller than the display, nothing
    // below the fold reachable, on a MacBook Air-class screen) -- a
    // QScrollArea around everything but the OK/Cancel row fixes that
    // regardless of how many groups this dialog grows to next. The
    // button row stays outside the scroll area so it is always visible.
    auto* scrollContent = new QWidget(this);
    auto* scrollLayout = new QVBoxLayout(scrollContent);
    scrollLayout->addWidget(stationGroup);
    scrollLayout->addWidget(catGroup);
    scrollLayout->addWidget(spektrumGroup);
    scrollLayout->addWidget(networkGroup);
    scrollLayout->addWidget(callbookGroup);
    scrollLayout->addWidget(rotor1Group);
    scrollLayout->addWidget(rotor2Group);
    scrollLayout->addWidget(fixedGroup);
    scrollLayout->addWidget(bandRoutingGroup);
    scrollLayout->addWidget(rotorDisplayGroup);
    scrollLayout->addWidget(appearanceGroup);
    scrollLayout->addWidget(fassungGroup);
    scrollLayout->addWidget(cwGroup);
    scrollLayout->addWidget(broadcastGroup);
    scrollLayout->addWidget(audioGroup);
    scrollLayout->addStretch();

    auto* scrollArea = new QScrollArea(this);
    scrollArea->setWidget(scrollContent);
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(scrollArea, 1);
    layout->addWidget(buttons);

    // Open at a height that fits the screen the dialog is actually on
    // (85% of available height, capped so a very tall display does not
    // exaggerate the dialog either) rather than always sizing to fit
    // every group box at once -- the scroll area above makes anything
    // beyond that reachable.
    const QScreen* screen = this->screen();
    const int availableHeight = screen ? screen->availableGeometry().height() : 900;
    const int initialHeight = std::min(880, static_cast<int>(availableHeight * 0.85));

    // Width: `scrollContent`'s own natural sizeHint(), computed HERE
    // while it still reflects the widest group's actual QFormLayout
    // content -- setWidgetResizable(true) above makes the scroll area
    // stretch/shrink `scrollContent` to whatever width it is GIVEN from
    // this point on, so querying it later would just report back
    // whatever the dialog's own (otherwise never-set) width already
    // was. Before this fix, only height was ever passed to resize()
    // here -- width silently stayed at Qt's bare default, clipping
    // every field (operator, 2026-09-11: "das ist mir aufgefallen",
    // confirming a screenshot showing labels/fields cut off mid-word).
    // +32px covers the scroll area's own frame/margins.
    const int contentWidth = scrollContent->sizeHint().width();
    resize(contentWidth + 32, initialHeight);

    // Centered over the main window (screen, if somehow parentless) --
    // Qt does not do this for a QDialog automatically on every platform,
    // and it was not happening here in practice (operator, 2026-09-11:
    // "weiters sollte das zentriert sein", right after the width fix
    // above made the dialog's real footprint visible for the first
    // time). Centers on the FINAL width/height just set above, not
    // whatever position Qt would have otherwise placed an unsized
    // dialog at.
    if (QWidget* owner = parentWidget()) {
        move(owner->geometry().center() - QPoint(width() / 2, height() / 2));
    } else if (screen) {
        move(screen->availableGeometry().center() - QPoint(width() / 2, height() / 2));
    }
}

ContestSettings SettingsDialog::settings() const
{
    ContestSettings result = m_initial;
    result.ownCallsign = m_callsignEdit->text().trimmed().toUpper();
    // Ein 8- oder 10-stelliger Locator ist hier eine Eingabeform fuer die
    // genaue Position (handleGridEdited() hat sie schon in Breite/Laenge
    // uebertragen); in die Wertung geht davon der sechsstellige Anfang.
    // Alles andere bleibt, wie es getippt wurde -- auch ein unvollstaendiger
    // Locator, den der Startcheck dann anmahnt.
    QString grid = m_gridEdit->text().trimmed().toUpper();
    if (grid.size() > 6 && isValidExtendedLocator(grid)) {
        grid = grid.left(6);
    }
    result.ownGrid = grid;
    result.useExactOwnLocation = m_exactCheck->isChecked();
    {
        double lat = 0.0;
        double lon = 0.0;
        if (readExactCoordinates(lat, lon)) {
            result.ownExactLatitude = lat;
            result.ownExactLongitude = lon;
        } else if (m_exactCheck->isChecked()) {
            // Eingeschaltet, aber nichts Lesbares: lieber "nicht gesetzt"
            // (0, 0 -> Feldmitte) als eine alte Position, die niemand
            // mehr sieht. accept() laesst es gar nicht so weit kommen.
            result.ownExactLatitude = 0.0;
            result.ownExactLongitude = 0.0;
        }
    }
    result.ownElevationM = m_elevationSpin->value();
    result.antennaHeightM = m_antennaHeightSpin->value();
    result.radiusKm = m_radiusSpin->value();
    result.activeContestId = m_contestCombo->currentData().toString();
    result.contestEndUtc = m_contestEndSetCheck->isChecked() ? m_contestEndEdit->dateTime().toString(Qt::ISODate) : QString();
    result.tciHost = m_tciHostEdit->text().trimmed();
    result.tciPort = m_tciPortSpin->value();
    result.spectrumEnabled = m_spectrumEnabledCheck->isChecked();
    result.spectrumFarbig = m_spectrumFarbigCheck->isChecked();
    result.rigctldHost = m_rigctldHostEdit->text().trimmed();
    result.rigctldHamlibModel = m_rigModelCombo->currentData().toInt();
    result.rigctldDevice = m_rigDeviceEdit->text().trimmed();
    result.rigctldBaud = m_rigBaudCombo->currentData().toInt();
    result.rigctldPort = m_rigctldPortSpin->value();
    result.on4kstUsername = m_on4kstUserEdit->text().trimmed();
    result.on4kstPassword = m_on4kstPassEdit->text();
    result.clusterHost = m_clusterHostEdit->text().trimmed();
    result.clusterPort = m_clusterPortSpin->value();

    result.callbookProvider = static_cast<ContestSettings::CallbookProvider>(m_callbookProviderCombo->currentData().toInt());
    result.callbookUsername = m_callbookUserEdit->text().trimmed();
    result.callbookPassword = m_callbookPassEdit->text();

    result.rotor1Enabled = m_rotor1EnabledCheck->isChecked();
    result.rotor1Label = m_rotor1LabelEdit->text().trimmed();
    result.rotor1Host = m_rotor1HostEdit->text().trimmed();
    result.rotor1Port = m_rotor1PortSpin->value();
    result.rotor1SecondAntennaEnabled = m_rotor1SecondAntennaCheck->isChecked();
    result.rotor1SecondAntennaOffsetDeg = m_rotor1SecondAntennaOffsetSpin->value();
    result.rotor1HamlibModel = m_rotor1ModelCombo->currentData().toInt();
    result.rotor1Device = m_rotor1DeviceEdit->text().trimmed();
    result.rotor1Baud = m_rotor1BaudCombo->currentData().toInt();

    result.fixedAntennaEnabled = m_fixedAntennaCheck->isChecked();
    result.fixedAntennaLabel = m_fixedAntennaLabelEdit->text().trimmed().isEmpty()
                                   ? QStringLiteral("Antenne Fix")
                                   : m_fixedAntennaLabelEdit->text().trimmed();
    result.fixedAntennaBearingDeg = m_fixedAntennaBearingSpin->value();
    result.rotor2Enabled = m_rotor2EnabledCheck->isChecked();
    result.rotor2Label = m_rotor2LabelEdit->text().trimmed();
    result.rotor2Host = m_rotor2HostEdit->text().trimmed();
    result.rotor2Port = m_rotor2PortSpin->value();
    result.rotor2SecondAntennaEnabled = m_rotor2SecondAntennaCheck->isChecked();
    result.rotor2SecondAntennaOffsetDeg = m_rotor2SecondAntennaOffsetSpin->value();
    result.rotor2HamlibModel = m_rotor2ModelCombo->currentData().toInt();
    result.rotor2Device = m_rotor2DeviceEdit->text().trimmed();
    result.rotor2Baud = m_rotor2BaudCombo->currentData().toInt();

    result.band144RotorSlot = static_cast<ContestSettings::RotorSlot>(m_band144RotorCombo->currentData().toInt());
    result.band432RotorSlot = static_cast<ContestSettings::RotorSlot>(m_band432RotorCombo->currentData().toInt());
    result.band1296RotorSlot = static_cast<ContestSettings::RotorSlot>(m_band1296RotorCombo->currentData().toInt());
    result.bandOtherRotorSlot = static_cast<ContestSettings::RotorSlot>(m_bandOtherRotorCombo->currentData().toInt());

    result.rotorDialStyle = static_cast<RotorDialStyle>(m_rotorDialStyleCombo->currentData().toInt());
    result.colorTheme = static_cast<ColorTheme>(m_colorThemeCombo->currentData().toInt());

    QStringList macros;
    for (QLineEdit* edit : m_cwMacroEdits) {
        macros << edit->text();
    }
    result.cwMacros = macros;

    result.broadcastEnabled = m_broadcastEnabledCheck->isChecked();
    result.updateCheckOnStartup = m_updateCheckOnStartupCheck->isChecked();
    result.audioRecordEnabled = m_audioRecordEnabledDurchgereicht;
    result.audioRecordDevice = m_audioRecordDeviceCombo->currentData().toString();
    result.audioRecordFolder = m_audioRecordFolderEdit->text().trimmed();
    result.audioRecordRollMinutes = m_audioRecordRollSpin->value();
    result.audioRecordMinFreePercent = m_audioRecordFreeSpin->value();
    result.broadcastHost = m_broadcastHostEdit->text().trimmed();
    result.broadcastPort = m_broadcastPortSpin->value();

    return result;
}

void SettingsDialog::setCoordinateText(QLineEdit* edit, const QString& text)
{
    // Vom Programm geschrieben, nicht getippt: setText() meldet kein
    // textEdited, aber die Laenge davor muss stimmen, sonst sieht der naechste
    // getippte Buchstabe wie ein Einfuegen aus (handleCoordinatesEdited()).
    edit->setText(text);
    edit->setProperty("textBeforeEdit", text);
}

bool SettingsDialog::readExactCoordinates(double& lat, double& lon, QString* error) const
{
    const ParsedCoordinate parsedLat = parseCoordinate(m_exactLatEdit->text(), CoordinateAxis::Latitude);
    if (!parsedLat.ok) {
        if (error) {
            *error = parsedLat.error;
        }
        return false;
    }
    const ParsedCoordinate parsedLon = parseCoordinate(m_exactLonEdit->text(), CoordinateAxis::Longitude);
    if (!parsedLon.ok) {
        if (error) {
            *error = parsedLon.error;
        }
        return false;
    }
    lat = parsedLat.degrees;
    lon = parsedLon.degrees;
    return true;
}

void SettingsDialog::refreshLocationHint()
{
    const QString typed = m_gridEdit->text().trimmed().toUpper();
    QStringList lines;
    if (!m_exactCheck->isChecked()) {
        lines << QStringLiteral("Aus: Karte, Rotor und Gelände rechnen mit der Mitte des Locatorfelds.");
        if (typed.size() > 6 && isValidExtendedLocator(typed)) {
            lines << QStringLiteral("Der Locator hat %1 Stellen; die Wertung nimmt %2. Zum Nutzen der genauen "
                                    "Lage „Genaue Position verwenden“ einschalten.")
                         .arg(typed.size())
                         .arg(typed.left(6));
        }
    } else {
        double lat = 0.0;
        double lon = 0.0;
        QString error;
        if (!readExactCoordinates(lat, lon, &error)) {
            lines << error;
        } else {
            QString line = QStringLiteral("%1  %2  ·  Locator %3")
                               .arg(formatDegMinSec(lat, CoordinateAxis::Latitude),
                                    formatDegMinSec(lon, CoordinateAxis::Longitude),
                                    locatorFromLatLon(lat, lon, 6));
            double centreLat = 0.0;
            double centreLon = 0.0;
            if (isValidGridSquare(typed)) {
                calculateLatLonFromGridSquare(typed, centreLat, centreLon);
                line += QStringLiteral("  ·  %1 km von der Feldmitte")
                            .arg(calculateDistanceKmBetween(lat, lon, centreLat, centreLon), 0, 'f', 1);
            }
            lines << line;
            // Stiller Hinweis, kein Fehler: eine Station kann zwischen zwei
            // Feldern stehen oder ihren Locator ausdruecklich anders fuehren.
            if (isValidGridSquare(typed)) {
                const QString exactGrid = locatorFromLatLon(lat, lon, typed.size() <= 4 ? 4 : 6);
                if (typed != exactGrid) {
                    lines << QStringLiteral("Der Locator %1 weicht ab, die Koordinaten liegen in %2. Für die Wertung "
                                            "gilt der Locator, für Karte und Rotor die Koordinaten.")
                                 .arg(typed, exactGrid);
                }
            }
        }
    }
    m_locationHintLabel->setText(wrapHint(lines.join(QLatin1Char('\n'))));
}

void SettingsDialog::handleGridEdited(const QString& text)
{
    const QString typed = text.trimmed().toUpper();
    if (typed.size() > 6 && isValidExtendedLocator(typed)) {
        double lat = 0.0;
        double lon = 0.0;
        if (calculateLatLonFromLocator(typed, lat, lon)) {
            setCoordinateText(m_exactLatEdit, formatDecimalDegrees(lat));
            setCoordinateText(m_exactLonEdit, formatDecimalDegrees(lon));
        }
    }
    refreshLocationHint();
}

void SettingsDialog::handleCoordinatesEdited(const QString& text)
{
    // Ein ganzes Paar aus einer Karten-App ("47.820300, 13.936400") landet
    // in dem Feld, in das EINGEFUEGT wurde -- beide Felder daraus fuellen.
    // Nur beim Einfuegen (mehrere Zeichen auf einmal): wer von Hand tippt,
    // hat nach "47.8203, 1" schon ein gueltiges Paar, und das Feld darf
    // ihm nicht unter den Fingern umgeschrieben werden.
    if (auto* edited = qobject_cast<QLineEdit*>(sender())) {
        // Wie viele Zeichen kamen mit dieser einen Aenderung dazu? Gemeinsamen
        // Anfang und Ende mit dem Text davor abziehen: ein getipptes Zeichen
        // ist eines, ein Einfuegen (auch ueber einen markierten Text) mehr.
        const QString before = edited->property("textBeforeEdit").toString();
        edited->setProperty("textBeforeEdit", text);
        const qsizetype common = std::min(before.size(), text.size());
        qsizetype head = 0;
        while (head < common && before.at(head) == text.at(head)) {
            ++head;
        }
        qsizetype tail = 0;
        while (tail < common - head && before.at(before.size() - 1 - tail) == text.at(text.size() - 1 - tail)) {
            ++tail;
        }
        const qsizetype inserted = text.size() - head - tail;
        if (inserted > 1) {
            if (const auto pair = parseCoordinatePair(text)) {
                setCoordinateText(m_exactLatEdit, formatDecimalDegrees(pair->first));
                setCoordinateText(m_exactLonEdit, formatDecimalDegrees(pair->second));
            }
        }
    }
    double lat = 0.0;
    double lon = 0.0;
    if (readExactCoordinates(lat, lon)) {
        // Wer Koordinaten eingibt, bekommt den sechsstelligen Locator.
        m_gridEdit->setText(locatorFromLatLon(lat, lon, 6));
    }
    refreshLocationHint();
}

SrtmTileLoader& SettingsDialog::elevationLoaderForTest()
{
    if (!m_gpsElevationLoader) {
        m_gpsElevationLoader = new SrtmTileLoader(this);
    }
    return *m_gpsElevationLoader;
}

void SettingsDialog::lookupElevation()
{
    double lat = 0.0;
    double lon = 0.0;
    QString where;
    if (m_exactCheck->isChecked() && readExactCoordinates(lat, lon)) {
        where = QStringLiteral("an den Koordinaten");
    } else if (calculateLatLonFromLocator(m_gridEdit->text(), lat, lon)) {
        where = QStringLiteral("in der Mitte des Locatorfelds");
    } else {
        m_elevationSuggestionLabel->setText(wrapHint(QStringLiteral("Zuerst einen Locator oder Koordinaten eintragen.")));
        m_elevationSuggestionLabel->show();
        m_elevationAcceptButton->hide();
        return;
    }

    if (!m_gpsElevationLoader) {
        m_gpsElevationLoader = new SrtmTileLoader(this);
    }
    // Einen Handler vom letzten Klick abhaengen, bevor ein neuer kommt --
    // sonst stapeln sich bei einem zweiten Klick waehrend des Ladens zwei.
    disconnect(m_gpsElevationLoader, nullptr, this, nullptr);

    const auto resolveElevation = [this, lat, lon, where]() {
        const std::optional<double> elevation = m_gpsElevationLoader->elevationAt(lat, lon);
        if (!elevation) {
            return false;
        }
        m_elevationLookupButton->setEnabled(true);
        showElevationSuggestion(*elevation, where);
        return true;
    };
    if (resolveElevation()) {
        return;
    }

    // Kachel noch nicht im Speicher: ensureTileAvailable() schaut zuerst in
    // den Zwischenspeicher auf der Platte (meist sofort), sonst dauert der
    // Abruf einige Sekunden.
    m_elevationLookupButton->setEnabled(false);
    m_elevationAcceptButton->hide();
    m_elevationSuggestionLabel->setText(wrapHint(QStringLiteral("Höhe wird aus den SRTM-Geländedaten ermittelt…")));
    m_elevationSuggestionLabel->show();
    connect(m_gpsElevationLoader, &SrtmTileLoader::tileLoaded, this,
            [resolveElevation](const QString&) { resolveElevation(); });
    connect(m_gpsElevationLoader, &SrtmTileLoader::tileLoadFailed, this,
            [this](const QString&, const QString& error) {
                m_elevationLookupButton->setEnabled(true);
                m_elevationSuggestionLabel->setText(wrapHint(
                    QStringLiteral("Höhe konnte nicht ermittelt werden (%1) — bitte von Hand eintragen.").arg(error)));
            });
    m_gpsElevationLoader->ensureTileAvailable(lat, lon);
}

void SettingsDialog::showElevationSuggestion(double terrainM, const QString& where)
{
    m_elevationSuggestionM = std::round(terrainM);
    const double current = m_elevationSpin->value();
    if (std::fabs(current - m_elevationSuggestionM) < 0.5) {
        m_elevationSuggestionLabel->setText(wrapHint(QStringLiteral("Geländedaten (SRTM) %1 m %2 — stimmt mit der "
                                                           "eingetragenen Höhe überein.")
                                                .arg(m_elevationSuggestionM, 0, 'f', 0)
                                                .arg(where)));
        m_elevationAcceptButton->hide();
    } else {
        m_elevationSuggestionLabel->setText(wrapHint(QStringLiteral("Vorschlag aus den Geländedaten (SRTM) %1 m %2. "
                                                           "Eingetragen: %3 m.")
                                                .arg(m_elevationSuggestionM, 0, 'f', 0)
                                                .arg(where)
                                                .arg(current, 0, 'f', 0)));
        m_elevationAcceptButton->setText(QStringLiteral("%1 m übernehmen").arg(m_elevationSuggestionM, 0, 'f', 0));
        m_elevationAcceptButton->show();
    }
    m_elevationSuggestionLabel->show();
}

void SettingsDialog::accept()
{
    if (m_exactCheck->isChecked()) {
        double lat = 0.0;
        double lon = 0.0;
        QString error;
        if (!readExactCoordinates(lat, lon, &error)) {
            // Offen lassen, mit dem Satz dort, wo man hinsieht -- statt eine
            // Position zu speichern, die es nicht gibt.
            m_locationHintLabel->setText(wrapHint(error + QStringLiteral(" Oder „Genaue Position verwenden“ ausschalten.")));
            (m_exactLatEdit->text().trimmed().isEmpty() || !parseCoordinate(m_exactLatEdit->text(), CoordinateAxis::Latitude).ok
                 ? m_exactLatEdit
                 : m_exactLonEdit)
                ->setFocus();
            return;
        }
    }
    QDialog::accept();
}

void SettingsDialog::importLocatorCsv()
{
    if (!m_callsignLocatorLookup) {
        return;
    }
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Locator-Liste importieren"), QString(),
                                                        QStringLiteral("CSV-Dateien (*.csv);;Alle Dateien (*)"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    const CallsignLocatorLookup::ImportSummary summary = m_callsignLocatorLookup->importCsvFile(path, &error);
    if (summary.imported == 0 && summary.skipped == 0 && !error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"),
                              QStringLiteral("Datei konnte nicht gelesen werden:\n%1").arg(error));
        return;
    }
    QMessageBox::information(this, QStringLiteral("Contestprogramm"),
                              QStringLiteral("%1 Einträge importiert, %2 Zeilen übersprungen.")
                                  .arg(summary.imported)
                                  .arg(summary.skipped));
}

void SettingsDialog::refreshBandRotorCombos()
{
    const auto rebuild = [this](QComboBox* combo) {
        const QVariant previous = combo->count() > 0 ? combo->currentData() : QVariant();
        combo->blockSignals(true);
        combo->clear();
        combo->addItem(QStringLiteral("Kein Rotor"), static_cast<int>(ContestSettings::RotorSlot::None));
        if (m_rotor1EnabledCheck->isChecked()) {
            combo->addItem(m_rotor1LabelEdit->text(), static_cast<int>(ContestSettings::RotorSlot::Slot1));
        }
        if (m_rotor2EnabledCheck->isChecked()) {
            combo->addItem(m_rotor2LabelEdit->text(), static_cast<int>(ContestSettings::RotorSlot::Slot2));
        }
        const int idx = previous.isValid() ? combo->findData(previous) : -1;
        combo->setCurrentIndex(idx >= 0 ? idx : 0);
        combo->blockSignals(false);
    };
    rebuild(m_band144RotorCombo);
    rebuild(m_band432RotorCombo);
    rebuild(m_band1296RotorCombo);
    rebuild(m_bandOtherRotorCombo);
}

} // namespace Contestprogramm
