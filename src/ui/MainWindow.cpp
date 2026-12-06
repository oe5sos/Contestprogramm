#include "ui/MainWindow.h"

#include "BuildInfo.h"

#include "app/AppController.h"
#include "core/BandUtils.h"
#include "core/CallsignPrefix.h"
#include "core/BandmapModel.h"
#include "core/BeamHeading.h"
#include "core/ColorTheme.h"
#include "core/Transverter.h"
#include "core/CallsignLocatorLookup.h"
#include "core/CheckPartialIndex.h"
#include "core/DxInfo.h"
#include "core/DxClusterClient.h"
#include "core/EsmPlanner.h"
#include "core/OnlineScoreboard.h"
#include "core/Maidenhead.h"
#include "core/RigctldClient.h"
#include "core/RotctldClient.h"
#include "core/WeatherClient.h"
#include "core/assistant/MessageDrafter.h"
#include "core/assistant/NextTargetSuggester.h"
#include "core/terrain/HorizonProfile.h"
#include "core/terrain/SrtmTileLoader.h"
#include "core/terrain/TerrainDataManager.h"
#include "data/AdifExporter.h"
#include "data/BackupRestore.h"
#include "data/CabrilloExporter.h"
#include "data/FileWrite.h"
#include "data/ContestScoring.h"
#include "data/ContestDatabase.h"
#include "data/DupeChecker.h"
#include "data/DupeRescore.h"
#include "data/LogCheck.h"
#include "core/ClockCheck.h"
#include "data/ReadinessCheck.h"
#include "data/LogFileReader.h"
#include "data/QsoRecord.h"
#include "models/ChatFeedModel.h"
#include "models/LogTableModel.h"
#include "ui/BackupRestoreDialog.h"
#include "ui/BandmapWidget.h"
#include "ui/WaterfallWidget.h"
#include "core/SpectrumClient.h"
#include "ui/ChatPanelWidget.h"
#include "ui/CabrilloExportDialog.h"
#include "ui/CheckPartialWidget.h"
#include "ui/ContestPickerDialog.h"
#include "ui/ContestRulesEditor.h"
#include "ui/CwMacroPanel.h"
#include "ui/EdiExportDialog.h"
#include "ui/EsmTemplatesDialog.h"
#include "ui/LayoutProfileManager.h"
#include "ui/LogCheckWindow.h"
#include "ui/ReadinessWindow.h"
#include "ui/AboutDialog.h"
#include "ui/UpdateDialog.h"
#include "ui/ShortcutsWindow.h"
#include "ui/TransverterDialog.h"
#include "ui/MapWidget.h"
#include "ui/Fusszeile.h"
#include "ui/MeldungsZeile.h"
#include "ui/MultiplierWindow.h"
#include "ui/PanelContainerWidget.h"
#include "ui/PanelHeaderBar.h"
#include "ui/PanelLayoutManager.h"
#include "ui/SideAreaWidget.h"
#include "ui/ProfileRail.h"
#include "ui/RateMeterWidget.h"
#include "ui/RotorRowWidget.h"
#include "ui/RotorWidget.h"
#include "ui/ScoreboardDialog.h"
#include "ui/SkedPanel.h"
#include "ui/StatisticsWindow.h"
#include "ui/SettingsDialog.h"
#include "ui/StyleKit.h"
#include "ui/SuggestionPanel.h"
#include "ui/UnifiedLogWidget.h"
#include "ui/UtcClockWidget.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QByteArray>
#include <QCheckBox>
#include <QCloseEvent>
#include <QDateTime>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QTimeZone>
#include <QHash>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMoveEvent>
#include <QPair>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>

#include <cmath>
#include <QRect>
#include <QResizeEvent>
#include <QSet>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QDir>
#include <QTimer>
#include <QVBoxLayout>
#include <QVector>
#include <QWidget>

#include <algorithm>
#include <memory>
#include <optional>

namespace Contestprogramm {

namespace {

// Composes the exchange text sent/received in the declared field order
// of `def.exchangeFields()` (per the plan: "hängt exchange_fields in
// deklarierter Reihenfolge zusammen") -- fields without a value in
// `values` are skipped rather than leaving a gap. Auto-increment
// integer fields ("serial") are zero-padded to 3 digits, matching the
// plan's own Cabrillo example line ("001", "002") -- see
// buildReceivedExchangeValues/buildSentExchangeValues below, which do
// that padding before calling this.
QString composeExchange(const ContestDefinition& def, const QMap<QString, QString>& values)
{
    QStringList parts;
    for (const ContestDefinition::ExchangeField& field : def.exchangeFields()) {
        const QString value = values.value(field.key);
        if (!value.isEmpty()) {
            parts << value;
        }
    }
    return parts.join(QStringLiteral(" "));
}

// UnifiedLogWidget's "Exch Emp." sub-fields are built dynamically from
// def.exchangeFields() (see UnifiedLogWidget::setExchangeFields), so
// MainWindow can no longer assume the grid/serial keys are literally
// named "grid"/"serial" -- a ContestRulesEditor save can rename them.
// These two helpers locate "the grid field" / "the serial field" by
// the same type/auto_increment markers UnifiedLogWidget itself uses
// (see UnifiedLogWidget::applyKnownExchange), so every place that used
// to read a fixed key now agrees on the same generalization.
const ContestDefinition::ExchangeField* findFieldByType(const ContestDefinition& def, const QString& type)
{
    for (const ContestDefinition::ExchangeField& field : def.exchangeFields()) {
        if (field.type == type) {
            return &field;
        }
    }
    return nullptr;
}

const ContestDefinition::ExchangeField* findAutoIncrementField(const ContestDefinition& def)
{
    for (const ContestDefinition::ExchangeField& field : def.exchangeFields()) {
        if (field.autoIncrement) {
            return &field;
        }
    }
    return nullptr;
}

// DXLog.net's own rule (dxlog.net/docs, verified for this task): "RST
// sent and RST rcvd items are set to 59 (if the mode is SSB or FM) or
// 599 (if the mode is CW, RTTY, or PSK)". Unknown/empty mode falls back
// to 59, matching this file's own m_currentMode default. Mirrors
// UnifiedLogWidget.cpp's own defaultRstForMode() -- two small
// self-contained anonymous-namespace helpers rather than a shared
// utility header for four lines of logic, matching this codebase's
// existing per-file-helper style (e.g. cabrilloModeCode() in
// CabrilloExporter.cpp).
QString defaultRstForMode(const QString& mode)
{
    const QString m = mode.trimmed().toUpper();
    if (m == QStringLiteral("CW") || m == QStringLiteral("RTTY") || m == QStringLiteral("PSK")) {
        return QStringLiteral("599");
    }
    return QStringLiteral("59");
}

// The exchange-sent values: own grid into whichever field is grid6-
// typed, the next serial (zero-padded to 3 digits) into whichever
// field is auto-incrementing, "59"/"599" (per `mode`) into whichever
// field is rst-typed. Shared by currentSentExchangeText() and
// handleLogRequested() so both compose the sent line the same way.
QMap<QString, QString> buildSentExchangeValues(const ContestDefinition& def, const ContestSettings& settings,
                                                int serialSent, const QString& mode,
                                                int eigeneCqZone)
{
    QMap<QString, QString> values;
    if (const ContestDefinition::ExchangeField* serialField = findAutoIncrementField(def)) {
        values.insert(serialField->key, QString::number(serialSent).rightJustified(3, QLatin1Char('0')));
    }
    if (const ContestDefinition::ExchangeField* gridField = findFieldByType(def, QStringLiteral("grid6"))) {
        values.insert(gridField->key, settings.ownGrid);
    }
    if (const ContestDefinition::ExchangeField* rstField = findFieldByType(def, QStringLiteral("rst"))) {
        values.insert(rstField->key, defaultRstForMode(mode));
    }
    // ── Die eigene CQ-Zone ───────────────────────────────────────────
    //
    // Dazugekommen 2026-10-23, einen Tag vor CQ WW SSB. Bis dahin
    // fuellte diese Stelle Nummer, Locator und RST -- ein Zonenfeld
    // kannte sie nicht. Bei CQ WW haette der Betreiber also „59"
    // gesendet und geloggt, ohne die 15, und das waere jedes QSO im
    // Log falsch gewesen, ohne dass irgendwo etwas rot wird.
    //
    // Die Zone kommt NICHT aus einer eigenen Einstellung, sondern aus
    // derselben Laenderliste, aus der das Programm die Zone der
    // Gegenstation holt (CountryPrefixIndex, siehe
    // handleCallsignLookupRequested). Eine Einstellung mehr waere eine
    // Einstellung mehr, die jemand vergisst -- und sie stuende bei
    // einem Rufzeichen aus einem anderen Land sofort falsch da.
    if (eigeneCqZone > 0) {
        if (const ContestDefinition::ExchangeField* zoneField =
                findFieldByType(def, QStringLiteral("cqzone"))) {
            values.insert(zoneField->key, QString::number(eigeneCqZone));
        }
    }
    return values;
}

// The exchange-received values straight from UnifiedLogWidget::
// exchangeReceived(), with the same zero-padding applied to whichever
// field is auto-incrementing (grid6-typed fields are already
// upper-cased by exchangeReceived() itself). Empty fields are dropped
// rather than composed as a gap (composeExchange does that too, this
// just avoids handing it a value that is only whitespace).
QMap<QString, QString> buildReceivedExchangeValues(const ContestDefinition& def, const QMap<QString, QString>& exchangeReceived)
{
    QMap<QString, QString> values;
    for (const ContestDefinition::ExchangeField& field : def.exchangeFields()) {
        QString value = exchangeReceived.value(field.key).trimmed();
        if (value.isEmpty()) {
            continue;
        }
        if (field.autoIncrement) {
            bool ok = false;
            const int number = value.toInt(&ok);
            if (ok && number > 0) {
                value = QString::number(number).rightJustified(3, QLatin1Char('0'));
            }
        }
        values.insert(field.key, value);
    }
    return values;
}

// A bearing is meaningless between two stations in the same locator
// square (centre to centre is 0 km; the maths returned "180" for the
// operator's own-square test QSO, 2026-09-21) -- unknown is a dash,
// HAUSSTIL rule 7, not a fabricated heading.
std::optional<double> bearingIfApart(double distanceKm, double bearingDeg)
{
    if (distanceKm < 0.5) {
        return std::nullopt;
    }
    return bearingDeg;
}

// Type-aware split of a hand-edited received exchange ("Nr./Grid" cell,
// see UnifiedLogWidget's setData): the RST is the record's own (that
// column is not editable, and setData prepends it verbatim when it is
// set), everything after it goes to the field it LOOKS like -- a
// locator to grid6, an integer to the serial. Positional parsing lost
// data in the operator's own log (2026-09-21): "JN67UT" typed alone
// was taken as a failed serial and the locator vanished; "59003" on a
// row without RST became the RST.
struct EditedExchange {
    QString rst;
    std::optional<int> serial;
    QString grid;
};

EditedExchange parseEditedExchange(const ContestDefinition& def, const QString& knownRst, const QString& text)
{
    EditedExchange out;
    QStringList tokens = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (findFieldByType(def, QStringLiteral("rst")) && !knownRst.isEmpty() && !tokens.isEmpty()
        && tokens.first().compare(knownRst, Qt::CaseInsensitive) == 0) {
        out.rst = knownRst;
        tokens.removeFirst();
    }
    const bool hasSerial = findAutoIncrementField(def) != nullptr;
    const bool hasGrid = findFieldByType(def, QStringLiteral("grid6")) != nullptr;
    for (const QString& token : tokens) {
        if (hasGrid && out.grid.isEmpty() && isValidGridSquare(token.toUpper())) {
            out.grid = token.toUpper();
            continue;
        }
        bool isNumber = false;
        const int number = token.toInt(&isNumber);
        if (hasSerial && !out.serial && isNumber && number > 0) {
            out.serial = number;
        }
    }
    return out;
}

QString rigctldStateText(RigctldClient::State state)
{
    switch (state) {
    case RigctldClient::State::Connected:    return QStringLiteral("verbunden");
    case RigctldClient::State::Connecting:   return QStringLiteral("verbindet...");
    case RigctldClient::State::Error:        return QStringLiteral("Fehler");
    case RigctldClient::State::Disconnected: return QStringLiteral("getrennt");
    }
    return QStringLiteral("getrennt");
}

QString operatingModeButtonText(ContestSettings::OperatingMode mode)
{
    return mode == ContestSettings::OperatingMode::Run
        ? QStringLiteral("Modus: Run")
        : QStringLiteral("Modus: S&&P");
}

// A small connect/disconnected status badge, per HAUSSTIL rule 5
// ("Zustand steht als umrandete Kapsel"). Colours come from
// Style::badgeStyle() (the named kBadgeOkBg/kBadgeOffBg pairs), never
// an invented one-off colour.
QLabel* makeStatusBadge(QWidget* parent)
{
    auto* label = new NachgebendeZeile(FusszeilenText::zustand, parent);
    label->setAlignment(Qt::AlignCenter);
    return label;
}

// Eine Zahl im Rufzeichenfeld ist keine Station, sondern eine Frequenz
// -- das macht N1MM so (Callsign-Feld: "Entering a frequency in kHz and
// pressing Enter moves the radio there") und DXLog ebenso. Bis
// 2026-09-23 gab es in diesem Programm überhaupt keinen anderen Weg,
// das Band zu wechseln, als am Funkgerät zu drehen: ohne CAT blieb das
// Log auf dem ersten Band des Contests stehen. Auf Kurzwelle, wo man
// zwischen acht Bändern springt, ist das keine Einschränkung, sondern
// ein Riegel.
//
// Zurück kommen Hertz auf der Antenne, oder 0, wenn das kein
// Frequenzeintrag ist.
//
// Mit Punkt oder Komma sind es Megahertz ("14.045", "1,8"). Ohne
// Trennzeichen erst Kilohertz ("14045" -> 20 m), und nur wenn das kein
// Band ergibt, Megahertz ("144" -> 2 m, "50" -> 6 m). Die
// Zweideutigkeit löst sich damit von selbst auf, weil die beiden
// Lesarten nie gleichzeitig auf einem Amateurband landen. Was auf gar
// keinem Band liegt -- ein verirrtes "59" -- ist keine Frequenz und
// geht den gewohnten Weg weiter.
qint64 frequencyFromEntry(const QString& text)
{
    const QString t = text.trimmed();
    if (t.isEmpty()) {
        return 0;
    }
    static const QRegularExpression number(QStringLiteral("^(\\d+)(?:[.,](\\d+))?$"));
    const QRegularExpressionMatch match = number.match(t);
    if (!match.hasMatch()) {
        return 0;
    }
    const bool hasFraction = !match.captured(2).isEmpty();
    if (hasFraction) {
        const double mhz = QStringLiteral("%1.%2").arg(match.captured(1), match.captured(2)).toDouble();
        const qint64 hz = static_cast<qint64>(std::llround(mhz * 1000000.0));
        return bandLabelForFrequencyHz(hz).isEmpty() ? 0 : hz;
    }
    bool ok = false;
    const qint64 whole = match.captured(1).toLongLong(&ok);
    // Oberhalb von 100 GHz gibt es hier nichts mehr, und die
    // Multiplikation unten soll nicht überlaufen -- eine lange
    // Ziffernfolge ist ohnehin keine Frequenz.
    if (!ok || whole <= 0 || whole > 100000000LL) {
        return 0;
    }
    const qint64 asKhz = whole * 1000LL;
    if (!bandLabelForFrequencyHz(asKhz).isEmpty()) {
        return asKhz;
    }
    const qint64 asMhz = whole * 1000000LL;
    return bandLabelForFrequencyHz(asMhz).isEmpty() ? 0 : asMhz;
}

// Die Rückrichtung zu contestModeForRigctldMode(): SSB heißt am Gerät
// USB oder LSB, und welches davon, sagt das Band -- unter 10 MHz LSB,
// darüber USB, wie es auf allen Bändern üblich ist. Auf UKW ist es
// immer USB.
QString rigctldModeForContestMode(const QString& contestMode, const QString& band)
{
    const QString mode = contestMode.trimmed().toUpper();
    if (mode == QStringLiteral("SSB")) {
        const qint64 baseHz = bandBaseHz(band);
        return (baseHz > 0 && baseHz < 10000000LL) ? QStringLiteral("LSB") : QStringLiteral("USB");
    }
    return mode;
}

void setStatusBadge(QLabel* label, bool ok, const QString& text)
{
    label->setText(text);
    label->setStyleSheet(Style::badgeStyle(ok));
}

} // namespace

MainWindow::MainWindow(AppController& appController, QWidget* parent)
    : QMainWindow(parent)
    , m_appController(appController)
{
    setWindowTitle(QStringLiteral("Contestprogramm"));
    // Vor dem ersten statusBar(), sonst legt QMainWindow die gewoehnliche an.
    auto* fusszeile = new Fusszeile(this);
    setStatusBar(fusszeile);
    // App-wide dark palette comes from Style::appStyleSheet() (see
    // main.cpp); this window only needs the panel-level chrome below.

    auto* central = new QWidget(this);
    auto* layout = new QVBoxLayout(central);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(10);

    // Die oberste Zeile: links der Grid-Filter, rechts das Zahnrad und
    // die UTC-Uhr mit dem Countdown ("UTC-Uhr + Countdown oben in der
    // Titelzeile" aus dem Plan, Uhrbehandlung wie im Entwurf
    // Main.dc.html).
    //
    // Bis 2026-09-23 stand darunter eine zweite Zeile mit vier
    // Kästchen -- Rohdaten, CW-Makros, Countdown, ESM -- und dem
    // Transverter. Die sind jetzt Einträge im Zahnrad. Martins Regel
    // dazu steht seit dem 20.09. fest: Optionen gehören rechts oben
    // unter das ⚙, nicht als Kästchenreihe quer über das Fenster. Was
    // sie schalten, ist unverändert; nur eine Zeile Höhe gewinnt die
    // Arbeitsfläche dazu.
    auto* topBarRow = new QWidget(central);
    auto* topBarLayout = new QHBoxLayout(topBarRow);
    topBarLayout->setContentsMargins(0, 0, 0, 0);
    m_topBarRow = topBarRow;
    m_topBarLayout = topBarLayout;

    // Band und Betriebsart, sichtbar und anklickbar. Sie hatten seit
    // dem Umbau auf CAT keine eigene Bedienung mehr -- die Frequenz des
    // Funkgeräts bestimmte beides. Martin, 2026-09-27: "alles muss auch
    // ohne verbindung zum funkgerät passieren", und die UKW-Conteste
    // sind der Hauptfall. Ohne Gerät stand das Log sonst für immer auf
    // dem ersten Band des Contests.
    //
    // Tucnak, der UKW-Logger in Europa, macht es genauso: ein Bandmenü
    // auf Alt+B und je Band eine Taste. Hier Alt+B und Alt+M für die
    // beiden Menüs, dazu Strg+1…9 für die Bänder des Contests in ihrer
    // Reihenfolge.
    m_bandButton = new QPushButton(topBarRow);
    m_bandButton->setObjectName(QStringLiteral("bandButton"));
    m_bandButton->setCursor(Qt::PointingHandCursor);
    m_bandButton->setToolTip(QStringLiteral("Band wählen (Alt+B, oder Strg+1…9)"));
    m_bandButton->setStyleSheet(Style::iconButtonStyle());
    m_bandButton->setFont(Style::monoFont(m_bandButton->font(), Style::kFontBody));
    m_bandMenu = new QMenu(this);
    m_bandMenu->setObjectName(QStringLiteral("bandMenu"));
    m_bandButton->setMenu(m_bandMenu);
    topBarLayout->addWidget(m_bandButton);

    m_modeButton = new QPushButton(topBarRow);
    m_modeButton->setObjectName(QStringLiteral("modeButton"));
    m_modeButton->setCursor(Qt::PointingHandCursor);
    m_modeButton->setToolTip(QStringLiteral("Betriebsart wählen (Alt+M)"));
    m_modeButton->setStyleSheet(Style::iconButtonStyle());
    m_modeButton->setFont(Style::monoFont(m_modeButton->font(), Style::kFontBody));
    m_modeMenu = new QMenu(this);
    m_modeMenu->setObjectName(QStringLiteral("modeMenu"));
    m_modeButton->setMenu(m_modeMenu);
    topBarLayout->addWidget(m_modeButton);

    // Die Ansicht: freie Anordnung oder eines der drei festen Bilder.
    // Dasselbe Menue haengt auch unter Fenster > Ansicht.
    m_ansichtMenu = new QMenu(QStringLiteral("&Ansicht"), this);
    m_ansichtMenu->setObjectName(QStringLiteral("viewMenu"));
    auto* ansichtGruppe = new QActionGroup(this);
    for (const AnsichtWidget::Art art :
         {AnsichtWidget::Art::Frei, AnsichtWidget::Art::LogZuerst, AnsichtWidget::Art::KarteAlsBuehne,
          AnsichtWidget::Art::DreiZonen}) {
        QAction* wahl = m_ansichtMenu->addAction(AnsichtWidget::titel(art));
        wahl->setObjectName(QStringLiteral("view_%1").arg(AnsichtWidget::schluessel(art)));
        wahl->setCheckable(true);
        wahl->setChecked(art == AnsichtWidget::Art::Frei);
        ansichtGruppe->addAction(wahl);
        connect(wahl, &QAction::triggered, this, [this, art] { setzeAnsicht(art); });
    }
    m_ansichtButton = new QPushButton(topBarRow);
    m_ansichtButton->setObjectName(QStringLiteral("viewButton"));
    m_ansichtButton->setCursor(Qt::PointingHandCursor);
    m_ansichtButton->setToolTip(QStringLiteral("Ansicht wählen"));
    m_ansichtButton->setStyleSheet(Style::iconButtonStyle());
    m_ansichtButton->setMenu(m_ansichtMenu);
    topBarLayout->addWidget(m_ansichtButton);
    topBarLayout->addSpacing(12);

    auto* filterLabel = new QLabel(QStringLiteral("Grid-Filter:"), topBarRow);
    filterLabel->setFont(Style::capsFont(filterLabel->font()));
    filterLabel->setStyleSheet(QStringLiteral("color: %1;").arg(Style::kTextScale()));
    topBarLayout->addWidget(filterLabel);
    m_gridFilterLabel = filterLabel;
    m_gridFilterEdit = new QLineEdit(topBarRow);
    m_gridFilterEdit->setObjectName(QStringLiteral("gridFilter"));
    m_gridFilterEdit->setMaximumWidth(120);
    m_gridFilterEdit->setFont(Style::monoFont(m_gridFilterEdit->font(), Style::kFontBody));
    topBarLayout->addWidget(m_gridFilterEdit);
    topBarLayout->addStretch();
    // Nur in den festen Ansichten sichtbar, anstelle der Uhr daneben.
    m_ansichtZeit = new AnsichtZeit(topBarRow);
    m_ansichtZeit->hide();

    // Dasselbe Zahnrad, das PanelHeaderBar::setOptionsAffordanceEnabled()
    // jedem einzelnen Panel gibt (Style::iconButtonStyle()) -- hier für
    // das Fenster selbst. "Einstellungen" lag einmal nur unter Datei ›
    // Einstellungen…, hinter der Menüleiste vergraben; Martin wollte es
    // ausdrücklich auch auf dem Fenster haben. Diese Zeile ist der eine
    // immer sichtbare Streifen, den jede Anordnung behält, also gehört
    // es hierher, neben die Uhr, an der es ohnehin schon hängt.
    m_windowOptionsMenu = new QMenu(this);
    m_windowOptionsMenu->setObjectName(QStringLiteral("windowOptionsMenu"));

    auto* rawFeedCheck = m_windowOptionsMenu->addAction(QStringLiteral("Chat/Cluster: Rohdaten (ungefiltert)"));
    rawFeedCheck->setObjectName(QStringLiteral("optionRawFeed"));
    rawFeedCheck->setCheckable(true);
    // Dieselbe Familie wie darüber -- Anzeigeschalter, die der Bediener
    // mitten im Contest umlegen will und die darum nicht im
    // Einstellungsfenster liegen.
    auto* cwMacroVisibleCheck = m_windowOptionsMenu->addAction(QStringLiteral("CW-Makros anzeigen"));
    cwMacroVisibleCheck->setObjectName(QStringLiteral("optionCwMacros"));
    cwMacroVisibleCheck->setCheckable(true);
    cwMacroVisibleCheck->setChecked(m_appController.settings().cwMacroPanelVisible);
    auto* countdownVisibleCheck = m_windowOptionsMenu->addAction(QStringLiteral("Contest-Countdown anzeigen"));
    countdownVisibleCheck->setObjectName(QStringLiteral("optionCountdown"));
    countdownVisibleCheck->setCheckable(true);
    countdownVisibleCheck->setChecked(m_appController.settings().countdownVisible);
    // Enter Sends Message (core/EsmPlanner.h) -- live umschaltbar wie
    // die beiden darüber; die Texte stehen unter Datei › ESM-Texte.
    auto* esmCheck = m_windowOptionsMenu->addAction(QStringLiteral("ESM (Enter sendet, CW)"));
    esmCheck->setObjectName(QStringLiteral("optionEsm"));
    esmCheck->setCheckable(true);
    esmCheck->setChecked(m_appController.settings().esmEnabled);

    // Der Transverterschalter (core/Transverter.h): sichtbar, sobald
    // einer eingerichtet ist (Datei › Transverter…), an = die
    // Zwischenfrequenz des Funkgeräts ist das Band auf der Antenne.
    // Weil er aus der Zeile ins Menü gewandert ist, sagt es zusätzlich
    // die CAT-Plakette in der Fußzeile, wenn er an ist -- ein
    // Schalter, der jede Frequenz umdeutet, darf nicht unsichtbar sein.
    m_transverter = TransverterSetup::load(m_appController.database());
    m_appController.setTransverter(m_transverter);
    m_transverterAction = m_windowOptionsMenu->addAction(QString());
    m_transverterAction->setObjectName(QStringLiteral("transverterCheck"));
    m_transverterAction->setCheckable(true);
    syncTransverterCheck();
    connect(m_transverterAction, &QAction::toggled, this, [this](bool on) {
        if (m_transverter.enabled == on) {
            return;
        }
        m_transverter.enabled = on;
        m_transverter.save(m_appController.database());
        m_appController.setTransverter(m_transverter);
        // The rig has not moved, but what its frequency means has.
        if (m_appController.rigctldClient().isConnected()) {
            applyRigFrequency(m_appController.rigctldClient().frequencyHz());
        }
        refreshBandmap();
        updateStatusBar();
    });

    m_windowOptionsMenu->addSeparator();
    auto* windowSettingsAction = m_windowOptionsMenu->addAction(QStringLiteral("Einstellungen…"));
    windowSettingsAction->setObjectName(QStringLiteral("optionSettings"));
    connect(windowSettingsAction, &QAction::triggered, this, &MainWindow::openSettingsDialog);

    auto* settingsButton = new QPushButton(QString::fromUtf8("⚙"), topBarRow);
    settingsButton->setFixedSize(24, 22);
    settingsButton->setCursor(Qt::PointingHandCursor);
    settingsButton->setToolTip(QStringLiteral("Optionen und Einstellungen"));
    settingsButton->setStyleSheet(Style::iconButtonStyle());
    connect(settingsButton, &QPushButton::clicked, this, [this, settingsButton]() {
        m_windowOptionsMenu->popup(settingsButton->mapToGlobal(QPoint(0, settingsButton->height())));
    });
    topBarLayout->addWidget(settingsButton);
    m_fensterOptionenKnopf = settingsButton;
    m_utcClockWidget = new UtcClockWidget(topBarRow);
    topBarLayout->addWidget(m_utcClockWidget);
    topBarLayout->addWidget(m_ansichtZeit);
    layout->addWidget(topBarRow);

    // Kern-Welle "movable/resizable/dockable panels": everything below
    // used to be a fixed QVBoxLayout/QSplitter arrangement (entry bar in
    // a bare panel, CW row, a 3-way Log/ON4KST/Cluster QSplitter, a
    // rotor+map row, a bare rate-meter panel). It now lives in one
    // freely-arrangeable canvas instead -- see ui/PanelLayoutManager.h's
    // class comment for the scoping (a port of Longpath's own
    // ContainerWidget/ContainerManager, restricted to the single dock
    // mode -- absolute position within a canvas, like Longpath's
    // OverlayDocked -- this project actually needs) and ui/
    // PanelContainerWidget.h for the per-panel chrome. The UTC clock and
    // filter row above stay fixed, non-dockable strips -- small
    // persistent controls, not the operator "windows" Martin asked to
    // make movable/resizable/lockable. The QRects below are this
    // canvas's first-run default layout (roughly today's arrangement:
    // entry bar top, log/chat feeds in a row beneath it, rotor row/map/
    // rate meter below that) -- overwritten by whatever the operator
    // actually arranges from the second launch on, via
    // PanelLayoutManager's own persistence (ContestDatabase's `settings`
    // key/value table, the same store ContestSettings already uses).
    m_panelLayoutManager = new PanelLayoutManager(m_appController.database(), central, this);
    layout->addWidget(m_panelLayoutManager->canvas(), 1);
    m_zentralLayout = layout;

    // CW F-key macro row, per the plan's CW-Unterstützung nachziehen
    // item -- now the very top row of the canvas: the merged Log panel
    // below it absorbed the old standalone entry bar (Martin: "eingabe
    // sollte im gleichen fenster wie die logs sein" -- see
    // ui/UnifiedLogWidget.h), so there is no separate entry-bar row left
    // for this to sit under any more. Hidden by default (ContestSettings::
    // cwMacroPanelVisible) -- the operator wants it out of the way
    // unless actually operating CW; the "CW-Makros anzeigen" checkbox in
    // the filter row above shows/hides it and persists the choice (now
    // via m_cwMacroPanelContainer -- see the connect() below and the
    // class comment in MainWindow.h). This is purely display --
    // RigctldClient::sendMorse() and the macro templates themselves are
    // unaffected by the panel being hidden, and it stays part of the
    // dockable layout (position/size/lock persist) even while hidden,
    // rather than being torn down.
    auto* cwContent = new QWidget(this);
    auto* cwLayout = new QHBoxLayout(cwContent);
    cwLayout->setContentsMargins(0, 0, 0, 0);
    auto* cwLabel = new QLabel(QStringLiteral("CW:"), cwContent);
    cwLabel->setFont(Style::capsFont(cwLabel->font()));
    cwLabel->setStyleSheet(QStringLiteral("color: %1;").arg(Style::kTextScale()));
    cwLayout->addWidget(cwLabel);
    m_cwMacroPanel = new CwMacroPanel(cwContent);
    cwLayout->addWidget(m_cwMacroPanel);
    cwLayout->addStretch();
    // "cwMacroRow" is both this panel's PanelLayoutManager persistence
    // key and its objectName (see PanelContainerWidget's constructor) --
    // the same stable findChild<QWidget*>() test hook the pre-docking
    // bare m_cwRow widget already carried under that exact name.
    // Height 48 (was 56) -- part of the 2026-09-13 default-layout
    // shrink (see unifiedlog/rotorrow/map/suggestion/ratemeter's own
    // comments below): a real ~923px-tall screen (Martin's own, found
    // live) could not fit the old defaults' 1130px total canvas height
    // at all -- "Rate"/the chat panels ended up below the visible
    // window with no way to reach them short of "Fenster zurücksetzen"
    // plus manually resizing every panel. New total: 799px. A single
    // row of macro buttons has no real need for 56px; still comfortably
    // above any button's own natural minimum height.
    // Height 72, not 48: bench-found live, 2026-09-14 -- PanelContainerWidget::
    // kMinHeight is 72, a generic floor trySetGeometry() applies to every
    // panel regardless of its own registerPanel() default (see that
    // function's own comment), so a smaller request here was always
    // silently rounded back up to 72 anyway. Writing 72 here directly
    // keeps this literal honest about what the panel actually renders
    // at, instead of implying a shorter row than the one every other
    // panel's own y-coordinate below is actually measured against.
    m_cwMacroPanelContainer = m_panelLayoutManager->registerPanel(
        QStringLiteral("cwMacroRow"), QStringLiteral("CW-Makros"), cwContent,
        /*contentHasOwnChrome=*/false, QRect(0, 0, 1440, 72), QRect(0, 0, 1372, 72));
    m_cwMacroPanelContainer->setVisible(m_appController.settings().cwMacroPanelVisible);

    // The merged Log panel: EntryBarWidget + LogTableView + both
    // ChatFeedViews collapsed into this one dockable panel -- see
    // ui/UnifiedLogWidget.h's class comment for the full rationale.
    // Registered under a NEW id ("unifiedlog"), deliberately NOT the old
    // "log" id reused: Martin's real, already-running database has a
    // PanelLayout_log row left over from the narrow (698x537) old
    // log-only panel (confirmed live: `SELECT * FROM settings WHERE
    // key='PanelLayout_log'` in ~/Library/Application Support/
    // Contestprogramm/Contestprogramm/contestprogramm.sqlite) -- reusing
    // "log" would have silently loaded that stale narrow geometry for
    // this much bigger merged panel instead of the generous default
    // below. A fresh id sidesteps the collision entirely; see this
    // task's report for the full judgment call. The old "entry"/
    // "chat_on4kst"/"chat_cluster" PanelLayout_* rows are simply never
    // looked up again now that those ids are not re-registered --
    // harmless orphaned settings rows, not a crash risk (see
    // PanelLayoutManager::finalizeInitialLayout()'s panel(id)-not-found
    // guard).
    //
    // Full canvas width, matching the "Log wird zur schmalen unteren
    // Leiste" direction from the 2026-09-13/14 kartendominante-
    // Anordnung proposal round (operator picked "A -- Kartenreihe
    // groß"): this panel moves from its old near-top slab down to a
    // slim strip along the very bottom of the canvas (y=585, see the
    // map/rotorrow/suggestion/ratemeter comments below for how their
    // combined bottom edge frees this space), trading log height for
    // the map's own. 95px still shows the entry row and the status line
    // before scrolling -- the feed table itself was always scrollable,
    // so this only changes how much is visible up front. Bottom edge
    // 585+95=680 -- see the map panel's own comment for why that stays
    // inside a real ~690px-tall canvas rather than the more generous
    // 799/950 the file's older comments assumed.
    m_logModel = new LogTableModel(this);
    m_unifiedLog = new UnifiedLogWidget(this);
    m_unifiedLog->setLogModel(m_logModel);
    PanelContainerWidget* logContainer = m_panelLayoutManager->registerPanel(
        QStringLiteral("unifiedlog"), QStringLiteral("Log"), m_unifiedLog,
        // Entwurf 3 „Karte als Buehne", vom Betreiber am 2026-10-24
        // aus vier Blaettern gewaehlt: die Arbeitsspalte steht links
        // und bleibt schmal, die Karte nimmt den Rest. Das Log stand
        // vorher quer unten und war 95 Bildpunkte hoch -- vier Zeilen.
        /*contentHasOwnChrome=*/false, QRect(0, 0, 700, 330),
        // Derselbe Entwurf noch einmal fuer das kleine Feld (1372x692).
        // Das ist der Entwurf, den man WIRKLICH zu sehen bekommt: der
        // grosse greift erst ab einem Feld von 1440x982, und das Feld
        // ist immer kleiner als das Fenster (Menueleiste, Kopfzeile,
        // Statusleiste gehen ab). Auf einem 1440er Schirm wird der
        // grosse Entwurf nie erreicht -- deshalb steht Entwurf 3 hier
        // genauso wie oben, nur enger.
        QRect(0, 0, 700, 250));
    // A live clock fixed to the Log panel's own header -- operator,
    // 2026-09-11: "uhrzeit fehlt, muss fix beim logfenster sein",
    // matching DXLog.net's own "Contest recorder" window, which shows
    // time right inside the log window itself, not only in a separate
    // global title bar (the top bar's own UtcClockWidget stays as-is).
    if (logContainer && logContainer->headerBar()) {
        logContainer->headerBar()->setClockVisible(true);
        // The Log panel's own ⚙ view-mode affordance (Kompakt / DXLog-
        // Vollspalten) -- operator, same 2026-09-11 DXLog.net-screenshot
        // follow-up as the clock above, picking proposals "1 und 2".
        // PanelHeaderBar has no notion of what its panel's content can
        // show (see its own setOptionsAffordanceEnabled() doc comment),
        // so MainWindow -- which owns both m_unifiedLog and
        // m_appController.settings() -- builds and shows the menu
        // itself, same "caller decides" contract RotorWidget's own ⚙
        // popup already uses one level down.
        logContainer->headerBar()->setOptionsAffordanceEnabled(true);
        m_logHeaderBar = logContainer->headerBar();
        connect(m_logHeaderBar, &PanelHeaderBar::optionsRequested, this, &MainWindow::showLogViewOptionsPopup);
    }

    // Up to two independent rotor compasses, per the plan's Phase 3
    // direction ("die UI zeigt entsprechend zwei Kompass-Widgets
    // nebeneinander") -- generalized so either slot can be disabled
    // entirely (see ContestSettings::rotor1Enabled/rotor2Enabled). The
    // widgets themselves are created lazily by applyRotorWidgetSettings()
    // below, not here -- this row starts out holding only the trailing
    // stretch so insertWidget(0, ...)/insertWidget(1, ...) there always
    // lands a newly (re-)enabled slot in the right place regardless of
    // which slot(s) already exist. Each RotorWidget paints its own full
    // panel chrome (background, border, header bar) itself -- see
    // RotorWidget::paintEvent() -- so this panel's own header (registered
    // below) reads as one instrument *group*, not a doubled header; the
    // dockable-panel system tolerates the rotor slots appearing/
    // disappearing at runtime the same way the old fixed layout did,
    // since applyRotorSlot() below still only ever touches m_rotorRow,
    // never this panel's own container.
    // RotorRowWidget statt QHBoxLayout (2026-11-04): die Zeile kann so
    // schmal werden wie EIN Rotor, dann stehen sie untereinander. Siehe
    // RotorRowWidget.h fuer den Betreiberwunsch dahinter.
    m_rotorRow = new RotorRowWidget(this);
    // y=632: below the merged Log panel's own bottom edge (64+560=624)
    // plus an 8px gap.
    // Height 370 (was 272, originally 236): RotorWidget::minimumSizeHint()
    // grew again this session when the Digital dial style (RotorDialStyle::
    // Digital) was added -- its own glass-panel readout
    // (kDigitalTextAreaHeight, RotorWidget.cpp) is taller than the other
    // three styles' shared plain-text kTextAreaHeight footer, and this
    // pass's own live-app verification screenshot found the old 272px
    // default clipping Digital's ENTFERNUNG panel, target-station
    // caption and connection-status row entirely (PanelContainerWidget's
    // generic kMinWidth/kMinHeight resize floor has no idea what a
    // specific content widget actually needs, so an outgrown default
    // just silently clips instead of refusing to shrink). 370, not a
    // literal 440 (the un-trimmed sum of Digital's own geometry
    // constants) -- that same verification pass also found 440 pushed
    // the panel's TOP off the visible canvas on a real, already-
    // populated layout, so RotorWidget.cpp's own Digital padding/gap
    // constants were tightened first (see their own comment) to bring
    // the actual minimum down to a number that fits real screens, not
    // just grown blindly to match the mockup's literal, unconstrained
    // padding. Same re-tuning practice as the 236->272 bump before it
    // (RotorWidget's own three-column AKTUELL/ZIEL/ENTFERNUNG block) and
    // UnifiedLogWidget's own entry-row width re-tune: grow the default
    // to fit what the content now actually draws, rather than leaving a
    // stale number that silently clips again.
    // x=0, width=620 (was 708, 300): that same earlier readout pass also
    // grew RotorWidget's own minimum WIDTH, 220 -> 300 (RotorWidget.cpp's
    // kReadoutMinWidth -- the three big AKTUELL/ZIEL/ENTFERNUNG numbers
    // measure ~90px each at kFontDisplay and were overlapping at the old
    // 220px). With both rotor slots enabled (the default), two widgets
    // at 300px plus the rotor row's 10px spacing need >=610px, which the
    // old 300px-wide row/708 x-offset could never have fit even before
    // this pass (a pre-existing mismatch this pass's own live-app
    // verification screenshot exposed). Moved to x=0 (rather than
    // widened in place) so its new right edge -- 620 -- stays clear of
    // the Karte panel at x=1016 without having to also move that
    // unrelated panel; still directly below the Log panel above it
    // (x=0..1276), same as before.
    // y=78 (was 326) -- 2026-09-13/14, kartendominante Anordnung ("A --
    // Kartenreihe groß", operator's pick from the 3-proposal round):
    // this row moves back up to sit directly under cwMacroRow (0+72=72
    // plus a 6px gap -- see that panel's own comment for why 72, not
    // 48), the same slot unifiedlog used to occupy -- the two swapped
    // places, freeing unifiedlog's old near-top slab for the map below
    // to grow into instead. Width/height unchanged (620x365):
    // RotorWidget::minimumSizeHint()'s own height (kHeaderHeight + 220 +
    // kTextAreaHeight = 28+220+114 = 362px) is a hard floor -- shrinking
    // this row below it would squeeze the dial/readout below what
    // RotorWidget itself can legibly draw, not just make the panel
    // smaller. This row's own bottom edge (78+365=443) is deliberately
    // NOT where the map/suggestion/rate column ends -- see the map
    // panel's own comment below for why they run taller.
    m_rotorRowContainer = m_panelLayoutManager->registerPanel(
        QStringLiteral("rotorrow"), QStringLiteral("Rotoren"), m_rotorRow,
        /*contentHasOwnChrome=*/false, QRect(706, 566, 734, 160), QRect(706, 256, 666, 120));
    // Martin, 2026-10-09: "es sollte auch in jeder leiste die optionen
    // geben die bestimmen, was im fenster darunter passiert! ... als
    // 1,2 oder 3 antenne zB". Also hier, im Kopf des Panels, nicht im
    // Einstellungsdialog: welche Instrumente darunter stehen.
    if (m_rotorRowContainer && m_rotorRowContainer->headerBar()) {
        m_rotorRowContainer->headerBar()->setOptionsAffordanceEnabled(true);
        connect(m_rotorRowContainer->headerBar(), &PanelHeaderBar::optionsRequested, this,
                &MainWindow::showRotorPanelOptionsPopup);
    }

    // MapWidget ("Karte / Verbindungen") is its own panel now -- it used
    // to share m_rotorRow with the rotor compasses, but this wave's own
    // panel list separates it out (see this wave's design notes). It
    // paints its own full panel chrome itself (background, border,
    // header bar with its own title) -- see MapWidget::paintEvent() --
    // so it registers chromeless, the same reasoning each individual
    // RotorWidget uses one level down inside the rotor row above.
    m_mapWidget = new MapWidget(this);
    // View and layer toggles live in the settings table; a fresh
    // install starts on the radar (the design sheet the operator chose,
    // 2026-09-20) -- each view's own layer defaults are the widget's.
    m_mapWidget->applyPreferencesText(m_appController.database().settingValue(
        QStringLiteral("map_preferences"), QStringLiteral("view=radar")));
    // Die runde Scheibe ist seit 2026-09-23 die Vorgabe (siehe
    // MapWidget::m_fitToWindow). Eine Datenbank, die schon läuft, trägt
    // aber das alte "fit=1" und sähe von der Entscheidung nichts --
    // darum genau einmal nachgezogen. Wer danach im ⚙ der Karte wieder
    // "Fläche füllen" einschaltet, behält das: der Schlüssel unten ist
    // dann längst gesetzt.
    if (m_appController.database().settingValue(QStringLiteral("map_round_default_applied")).isEmpty()) {
        m_mapWidget->setFitToWindowEnabled(false);
        m_appController.database().setSettingValue(QStringLiteral("map_round_default_applied"), QStringLiteral("1"));
        m_appController.database().setSettingValue(QStringLiteral("map_preferences"), m_mapWidget->preferencesText());
    }
    connect(m_mapWidget, &MapWidget::preferencesChanged, this, [this] {
        m_appController.database().setSettingValue(QStringLiteral("map_preferences"), m_mapWidget->preferencesText());
        // The beamwidth set in the map's ⚙ menu is also the cone the
        // rotor dials draw -- one number, two instruments.
        applyRotorBeamwidths();
    });
    // "Zweitantenne" from the map's ⚙ menu is the station setting the
    // settings dialog edits: stored once, then re-applied to the rotor
    // dials and the map alike.
    connect(m_mapWidget, &MapWidget::secondAntennaToggled, this, [this](int rotor, bool enabled) {
        ContestSettings settings = m_appController.settings();
        (rotor == 1 ? settings.rotor1SecondAntennaEnabled : settings.rotor2SecondAntennaEnabled) = enabled;
        m_appController.setSettings(settings);
        applyRotorWidgetSettings();
    });
    // 2026-09-13/14, kartendominante Anordnung ("A -- Kartenreihe
    // groß"): the map becomes the single biggest panel on the canvas,
    // both wider AND taller than before. x=910: right of rotorrow
    // (0-620) and the suggestion/ratemeter column (630-900, see those
    // panels' own comments for why 270 not 300), the same 10px gap the
    // row already uses elsewhere.
    // Width 530 (was 336, then briefly 660, then 500) -- 660 was picked
    // 2026-09-14 after the settings row grew a 9th checkbox and
    // overflowed 336px, but that pass also pushed the *window's own*
    // default width to 1600, which turned out to be the real mistake:
    // this operator's screen is only 1470 points wide (confirmed live via
    // `osascript -e 'tell application "Finder" to get bounds of window of
    // desktop'`, not guessed), so every launch since then had macOS
    // squeeze the whole layout back down to fit -- a different-looking
    // result each time depending on exactly how that squeeze landed,
    // which read as "verschiebt sich von selbst" but was really just a
    // default that never fit the actual screen. 500 was the first
    // corrected width (940+500=1440), but still left this panel's own
    // settings row visibly tight even after abbreviating every label
    // (see buildSettingsRow()'s own comment) -- 530 (910+530=1440, same
    // total) claims back the 30px freed by narrowing the suggestion/
    // ratemeter column instead, real width traded for real width rather
    // than exceeding the screen again.
    // y=78 matches rotorrow's own top edge (see its own comment for why
    // 78, not 56). Height 501 -- taller than rotorrow's own row (365)
    // because this panel's bottom edge (78+501=579) is set to match the
    // suggestion/ratemeter column's own combined bottom edge (see those
    // panels' comments below), not rotorrow's -- the map visually spans
    // both the "instrument row" and the space below it that would
    // otherwise sit empty, which is the actual mechanism behind "Karte
    // übernimmt den Rest der Zeile plus eine zweite Reihe darunter":
    // one tall panel, not two stacked map panels. Bench-found live,
    // 2026-09-13/14: a real saved window on a real laptop screen
    // restores to a canvas only ~690px tall (not the 799-950 earlier
    // comments in this file assumed) -- 501 keeps the whole layout's
    // bottom edge (see unifiedlog's own comment) inside that real
    // ceiling with a real safety margin, instead of relying on
    // clampPanelsToCanvas() to trim the overflow at random. Only the
    // WIDTH changes in this pass -- that real ~690px height ceiling is
    // unrelated to and unaffected by the width fix above.
    // Header mode: the container's PanelHeaderBar carries title, lock
    // and the ⚙ -- top right with its own symbol like every other panel
    // (operator, 2026-09-20) -- which opens the map's own layer menu.
    PanelContainerWidget* mapContainer = m_panelLayoutManager->registerPanel(
        QStringLiteral("map"), QStringLiteral("Karte / Verbindungen"), m_mapWidget,
        // Zwei Drittel der Flaeche: das ist der Entwurf.
        /*contentHasOwnChrome=*/false, QRect(706, 0, 734, 560), QRect(706, 0, 666, 250));
    if (mapContainer && mapContainer->headerBar()) {
        mapContainer->headerBar()->setOptionsAffordanceEnabled(true);
        connect(mapContainer->headerBar(), &PanelHeaderBar::optionsRequested, this,
                &MainWindow::zeigeKartenOptionen);
    }
    // Clicking a station marker on the map -- same signal shape (and the
    // same consumer, which also commands the rotor when one is
    // configured) ChatFeedView/UnifiedLogWidget's own candidateActivated
    // already uses. Operator, 2026-09-13: "klickbare Stationen".
    connect(m_mapWidget, &MapWidget::candidateActivated, this, &MainWindow::handleCandidateActivated);

    // Betriebsassistent (plan section of the same name) -- the one
    // still-open "Kern" item from the plan's priority list. Sits in the
    // gap between rotorrow's own right edge (0+620=620) and the map
    // panel's left edge (940), same y as rotorrow (see its own
    // 2026-09-13/14 comment above) so their top edges line up. Width
    // 340 -> 300 (kartendominante Anordnung): gives the freed 40px to
    // the map panel. 300, not narrower -- SuggestionPanel's own button
    // row ("Ziel übernehmen" + "Ruf senden", see its own buttonLayout)
    // needs roughly 220px before the panel's 14px side margins even
    // start, so 300 keeps real slack rather than running the buttons
    // flush against the panel edge. Height still 365, same as rotorrow
    // -- this panel's own ratemeter neighbour picks up the extra
    // vertical room instead (see ratemeter's own comment below).
    m_suggestionPanel = new SuggestionPanel(this);
    // Width 300->270, same 2026-09-14 screen-width-budget pass as the map
    // panel's own comment -- still a real ~26px of slack past the ~248px
    // floor this panel's own button row needs (220 + 2*14 margins, see
    // this class's original comment above), just less of it, freeing 30px
    // for the map's settings row instead.
    m_panelLayoutManager->registerPanel(QStringLiteral("suggestion"), QStringLiteral("Nächstes Ziel"),
                                         m_suggestionPanel, /*contentHasOwnChrome=*/false, QRect(1158, 732, 282, 250),
                                         QRect(1042, 382, 330, 130));
    connect(m_suggestionPanel, &SuggestionPanel::targetAccepted, this, [this](const QString& ruf, const QString& grid, qint64 hz) {
        // Diese Quellen tragen einen ECHTEN Locator (aus dem Spot
        // oder aus dem Log), keinen Landesmittelpunkt -- nur die
        // Karte muss das unterscheiden.
        handleCandidateActivated(ruf, grid, hz, false);
    });
    connect(m_suggestionPanel, &SuggestionPanel::sendRequested, this, &MainWindow::handleSuggestionSendRequested);
    connect(m_suggestionPanel, &SuggestionPanel::rotorGefragt, this,
            [this](const QString& ruf, const QString& grid, qint64 hz) {
        // Ohne Frequenz (Chatzeile) gilt das Band, auf dem geloggt wird.
        const QString band = hz > 0 ? bandLabelForFrequencyHz(hz) : m_currentBand;
        if (!drehRotorAufBand(ruf, grid, band)) {
            meldeFehler(
                QStringLiteral("Kein Rotor für %1 verbunden -- nichts gedreht.").arg(band), 5000);
        }
    });

    // Rate meter now gets a real header -- it used to be a bare,
    // header-less panel (RateMeterWidget's own applyPanelFrameStyle()
    // border only), but a dockable panel needs a header to drag by, the
    // same reasoning the merged Log panel above gained one for.
    m_rateMeterWidget = new RateMeterWidget(this);
    // 2026-09-13/14, kartendominante Anordnung ("A -- Kartenreihe
    // groß"): ratemeter gives up its own old full-width bottom row
    // entirely -- that whole row now belongs to unifiedlog's new
    // bottom-strip placement (see its own comment above) -- and moves
    // into the suggestion panel's column instead, directly below it.
    // x/width match suggestion (630, 300) so the column's left/right
    // edges line up; y=449 is suggestion's own bottom edge (78+365)
    // plus a 6px gap (see rotorrow's own comment for why 6, not 8).
    // Height 130 -- RateMeterWidget's own labels gained
    // setWordWrap(true) in this same pass (see that file's own comment),
    // so this fits its three content rows without the old full-width
    // row's extra slack. This sets the map panel's own bottom edge two
    // panels over (449+130=579 -- see the map panel's own comment for
    // why that number matters). A machine with an already-persisted
    // "ratemeter" geometry from before this change keeps its own saved
    // position (PanelLayoutManager persists per-panel) until "Fenster
    // zurücksetzen"; this default only affects a fresh install/reset.
    // Width 270, matching suggestion's own column above (see that
    // registerPanel() call's own comment for why 270, not 300).
    m_panelLayoutManager->registerPanel(QStringLiteral("ratemeter"), QStringLiteral("Rate"), m_rateMeterWidget,
                                         /*contentHasOwnChrome=*/false, QRect(982, 732, 170, 250),
                                         QRect(706, 382, 330, 130));
    // Check Partial, under the rate panel in the same 270px column --
    // hidden in every already-saved profile (LayoutProfileManager's
    // "a panel the profile never saved starts hidden"), switched on
    // via Fenster > Panels > Check.
    m_checkPartialWidget = new CheckPartialWidget(this);
    connect(m_checkPartialWidget, &CheckPartialWidget::callsignChosen, this,
            [this](const QString& callsign, const QString& grid) { handleCandidateActivated(callsign, grid, 0); });
    connect(m_checkPartialWidget, &CheckPartialWidget::scpLoadRequested, this, &MainWindow::loadScpFile);
    m_panelLayoutManager->registerPanel(QStringLiteral("checkpartial"), QStringLiteral("Check"), m_checkPartialWidget,
                                         /*contentHasOwnChrome=*/false, QRect(0, 336, 700, 180), QRect(0, 256, 700, 130));
    // Bandmap -- same "starts hidden in a saved profile" rule as Check.
    m_bandmapWidget = new BandmapWidget(this);
    connect(m_bandmapWidget, &BandmapWidget::spotActivated, this,
            [this](const QString& callsign, const QString& grid, qint64 freqHz) {
        // A bandmap click is a QSY: tune first, then fill the entry row
        // the way a feed-row click does (rotor included).
        if (m_appController.rigctldClient().isConnected() && freqHz > 0) {
            // Through the transverter: 1296.300 on the antenna is
            // 144.300 on the rig.
            m_appController.rigctldClient().setFrequency(m_transverter.rigFrequencyHz(freqHz));
        }
        handleCandidateActivated(callsign, grid, freqHz);
    });
    // Im kleinen Entwurf neben Skeds, das die linken zwei Drittel der
    // unteren Reihe braucht (gemessen 764 Bildpunkte, auf Linux mehr
    // als auf macOS -- deshalb stehen dort 800).
    m_panelLayoutManager->registerPanel(QStringLiteral("bandmap"), QStringLiteral("Bandmap"), m_bandmapWidget,
                                         /*contentHasOwnChrome=*/false, QRect(806, 732, 170, 250),
                                         QRect(806, 518, 566, 174));

    // ── Wasserfall ───────────────────────────────────────────────────
    //
    // Das Bild kommt fertig von Longpath (core/SpectrumClient.h), es
    // wird hier nicht gerechnet. Der Betreiber am 2026-11-01: „WICHTIG
    // ist, dass das logprogramm nie abstürzt" -- darum hängt an diesem
    // Panel nichts, was das Log umwerfen könnte: kein Faden, keine FFT,
    // keine Bedienung, die etwas sendet.
    //
    // Es steht ab Werk AUS (ContestSettings::spectrumEnabled) und wird
    // in Datei > Einstellungen eingeschaltet. Ein schwarzes Feld, das
    // nie etwas zeigt, weil Longpath nicht läuft, wäre schlimmer als
    // kein Feld.
    //
    // Die Vorgabelage liegt auf der KARTE, in beiden Entwürfen. Das ist
    // Absicht und nicht Platzmangel: beide sind das große Bild, auf das
    // man schaut, und man schaut immer nur auf eines. Weil das Panel
    // versteckt startet, verschiebt sich für niemanden etwas, der es
    // nicht einschaltet.
    m_waterfallWidget = new WaterfallWidget(this);
    SpectrumClient& spektrum = m_appController.spectrumClient();
    connect(&spektrum, &SpectrumClient::spektrumDa, m_waterfallWidget,
            [this](const QVector<quint8>& werte, int /*fps*/) {
        m_waterfallWidget->zeigeSpektrum(werte);
    });
    connect(&spektrum, &SpectrumClient::verbindungGeaendert, m_waterfallWidget,
            [this](bool verbunden) { m_waterfallWidget->setVerbunden(verbunden); });
    // Nur das Panel weiß, wie breit es ist; Longpath verdichtet auf
    // genau diese Punktzahl (Spitzenwert, nicht Mittel). 10 Bilder je
    // Sekunde: genug, um ein Rufzeichen im Rauschen aufblitzen zu
    // sehen, und rund 27 kB/s statt der 404 kB/s eines I/Q-Stroms.
    connect(m_waterfallWidget, &WaterfallWidget::breiteGeaendert, &spektrum,
            [&spektrum](int bildpunkte) { spektrum.setGeometrie(bildpunkte, 10); });
    // Den Stand GLEICH nachziehen, nicht auf das nächste Signal warten.
    // AppController::openDatabase ruft applyNetworkSettings() schon,
    // bevor dieses Fenster existiert -- bei eingeschaltetem Spektrum
    // kann die Verbindung also längst stehen, und die Meldung darüber
    // ist dann vorbei. Das Panel schriebe „kein Spektrum" in ein
    // laufendes Bild. Gefunden von tests/test_wasserfall_leitung.cpp
    // am 2026-11-01.
    // Skala und eigene Frequenz (2026-11-03): aus den Textzeilen, die
    // Longpath ohnehin schickt. Stand gleich nachziehen, wie oben.
    connect(&spektrum, &SpectrumClient::lageGeaendert, m_waterfallWidget,
            [this](double mitte, double spanne, double vfo, double tx, bool sendet) {
        m_waterfallWidget->setLage(mitte, spanne, vfo, tx, sendet);
    });
    {
        const SpectrumClient::Lage& l = spektrum.lage();
        m_waterfallWidget->setLage(l.mitteHz, l.spanneHz, l.vfoHz, l.txHz, l.sendet);
    }
    m_waterfallWidget->setVerbunden(spektrum.istVerbunden());
    m_waterfallWidget->setFarbig(m_appController.settings().spectrumFarbig);
    m_panelLayoutManager->registerPanel(QStringLiteral("wasserfall"), QStringLiteral("Wasserfall"),
                                         m_waterfallWidget, /*contentHasOwnChrome=*/false,
                                         QRect(706, 0, 734, 560), QRect(706, 0, 666, 250));
    // Skeds (design sheet B, 2026-09-18) -- hidden in saved profiles
    // like Check and Bandmap.
    m_skedPanel = new SkedPanel(this);
    connect(m_skedPanel, &SkedPanel::addRequested, this, &MainWindow::addSkedFromEntry);
    connect(m_skedPanel, &SkedPanel::skedActivated, this, &MainWindow::activateSked);
    connect(m_skedPanel, &SkedPanel::suggestionAccepted, this, [this](int skedId) {
        m_appController.database().updateSkedState(skedId, Sked::State::Open);
        reloadSkeds();
    });
    connect(m_skedPanel, &SkedPanel::deleteRequested, this, [this](int skedId) {
        m_appController.database().deleteSked(skedId);
        reloadSkeds();
    });
    m_panelLayoutManager->registerPanel(QStringLiteral("skeds"), QStringLiteral("Skeds"), m_skedPanel,
                                         /*contentHasOwnChrome=*/false, QRect(0, 732, 800, 250), QRect(0, 518, 800, 174));

    // Der Chat: was auf ON4KST geschrieben wird und was der Cluster
    // meldet. Bis 2026-09-28 standen diese Zeilen in der Log-Liste --
    // sie sind dort heraus (siehe UnifiedFeedModel::rebuild()), und
    // damit war der Chatverlauf nirgends mehr zu sehen: man konnte
    // senden und bekam die Antwort nicht. Das ist dieser Ort, ein
    // eigenes Panel wie in N1MM und DXLog.net.
    m_chatPanel = new ChatPanelWidget(this);
    m_chatPanel->setFeedModels(&m_appController.on4kstFeedModel(), &m_appController.clusterFeedModel());
    connect(m_chatPanel, &ChatPanelWidget::candidateActivated, this, [this](const QString& ruf, const QString& grid, qint64 hz) {
        // Diese Quellen tragen einen ECHTEN Locator (aus dem Spot
        // oder aus dem Log), keinen Landesmittelpunkt -- nur die
        // Karte muss das unterscheiden.
        handleCandidateActivated(ruf, grid, hz, false);
    });
    connect(m_chatPanel, &ChatPanelWidget::messageSubmitted, this, &MainWindow::handleSuggestionSendRequested);
    PanelContainerWidget* chatContainer =
        // Im großen Entwurf unten rechts, neben den Skeds. Im KOMPAKTEN
    // (dem 13"-Layout, das Martin fährt) bewusst OHNE Vorgabe, also
    // zunächst versteckt: dort ist die Fläche vollständig belegt --
    // Rotoren, Karte, Nächstes Ziel, Rate, Log, Bandmap teilen sich
    // 1372x793 ohne Lücke. Jede Vorgabe läge unter einem anderen Panel,
    // und ein Panel, das man erst hervorziehen muss, ist schlechter als
    // eines, das man über Fenster > Panels bewusst einschaltet und
    // hinlegt, wo man es haben will. Das Profil merkt sich die Lage
    // dann.
    m_panelLayoutManager->registerPanel(QStringLiteral("chat"), QStringLiteral("Chat"), m_chatPanel,
                                             /*contentHasOwnChrome=*/false, QRect(0, 522, 700, 204), QRect(0, 392, 700, 120));
    // Optionen rechts oben im Panelkopf -- Martins Regel vom 2026-09-20.
    if (chatContainer && chatContainer->headerBar()) {
        // Ohne diese Zeile gibt es das Menü zwar, aber keinen Knopf, der
        // es öffnet. Genau so war es: Martin, 2026-09-28, "im chat gibt
        // es keine optionen - diese sollten dafür dienen, dass ich zb
        // die gruppe wechseln kann". Der Kopf zeigt den ⚙ erst, wenn er
        // ausdrücklich eingeschaltet wird (setOptionsAffordanceEnabled),
        // das Verbinden des Signals allein genügt nicht.
        chatContainer->headerBar()->setOptionsAffordanceEnabled(true);
        connect(chatContainer->headerBar(), &PanelHeaderBar::optionsRequested, this,
                &MainWindow::showChatOptionsPopup);
    }

    // Der Seitenbereich: eine schmale Leiste, dahinter teilen sich
    // mehrere Panels ein Fenster. Martin, 2026-09-28: "ich möchte wie
    // bei longpath eine leiste haben, wo mehrere fenster untergebracht
    // sind, welches ich mit klicken öffne" -- dort ist das
    // SideAreaWindow (Zweig feature/seitenbereich), und die Bedienung
    // ist hier dieselbe: Klick auf ein inaktives Symbol zeigt dessen
    // Panel, Klick auf das aktive klappt zu.
    //
    // Ohne Vorgabe im kompakten Entwurf, wie der Chat: die Fläche ist
    // dort voll. Eingeschaltet wird er über Fenster > Panels.
    m_sideArea = new SideAreaWidget(this);
    connect(m_sideArea, &SideAreaWidget::removeRequested, this, [this](const QString& id) {
        takePanelOutOfSideArea(id);
    });
    connect(m_sideArea, &SideAreaWidget::pageDraggedOut, this, &MainWindow::dragPanelOutOfSideArea);
    // Welche Seite oben liegt und ob der Bereich zugeklappt ist, gehört
    // zur Lage dazu -- sonst steht nach dem Neustart eine andere Seite
    // vorne als beim Beenden.
    connect(m_sideArea, &SideAreaWidget::activeChanged, this, [this](const QString&) { saveSideAreaState(); });
    connect(m_sideArea, &SideAreaWidget::collapsedChanged, this, [this](bool) { saveSideAreaState(); });
    m_panelLayoutManager->registerPanel(QStringLiteral("sidearea"), QStringLiteral("Seitenbereich"),
                                         m_sideArea, /*contentHasOwnChrome=*/false,
                                         QRect(1100, 78, 340, 600));

    // Ein Panel, das über dem Seitenbereich losgelassen wird, fällt
    // hinein. Martin, 2026-09-28: "karte verbindungen kann ich aber
    // nicht reinziehen" -- über das Menü ging es schon, aber ziehen ist
    // der Weg, den man erwartet (und den Longpath anbietet).
    for (const QString& id : {QStringLiteral("unifiedlog"), QStringLiteral("rotorrow"), QStringLiteral("map"),
                               QStringLiteral("suggestion"), QStringLiteral("ratemeter"),
                               QStringLiteral("checkpartial"), QStringLiteral("bandmap"),
                               QStringLiteral("skeds"), QStringLiteral("chat"),
                               QStringLiteral("wasserfall")}) {
        if (PanelContainerWidget* panel = m_panelLayoutManager->panel(id)) {
            connect(panel, &PanelContainerWidget::dragFinished, this, [this, id](const QPoint& globalPos) {
                // Beide Richtungen am selben Griff: liegt das Panel
                // schon im Seitenbereich, holt der Zug es heraus, sonst
                // legt er es hinein. Martin, 2026-09-28: "ich kann
                // nichts herausziehen" -- der Leistenknopf ging, aber
                // gezogen wird am Panelkopf, spiegelbildlich zum
                // Hineinziehen.
                if (m_sideArea && m_sideArea->hasPage(id)) {
                    dragPanelOutOfSideArea(id, globalPos);
                } else {
                    dropPanelIfOverSideArea(id, globalPos);
                }
            });
        }
    }

    m_panelLayoutManager->finalizeInitialLayout();

    // Erst jetzt, wo jedes Panel seine gespeicherte Lage hat: die
    // gemerkte Lage merkt sich beim Hineinlegen genau diese Geometrie
    // als Zuhause für den Rückweg.
    restoreSideAreaState();

    // Left-side profile rail, "wie bei longpath" (operator, 2026-09-14)
    // -- Longpath's own ProfileRail sits at the very left, full window
    // height, outside its central content column
    // (MainWindow.cpp:4089: "Profilschiene ganz links über die volle
    // Höhe, wie bei Zeus"); reproduced here the same way, wrapping the
    // existing `central` (toolbar rows + panel canvas) rather than
    // living inside it. Constructed AFTER finalizeInitialLayout() so
    // LayoutProfileManager's first-run migration snapshots each panel's
    // already-restored (legacy PanelLayout_*) geometry as profile "1",
    // not whatever placeholder state a not-yet-laid-out panel would
    // otherwise report.
    m_layoutProfileManager = new LayoutProfileManager(
        m_appController.database(), *m_panelLayoutManager,
        // Jedes Panel, dessen Sichtbarkeit und Lage im Profil wohnen.
        //
        // Betreiber am 2026-10-28, mit Bild: „der chatraum ist ueberall
        // automatisch, ich kann ihn nicht ausblenden." Der Schalter in
        // Fenster > Panels wirkte, er hielt nur nicht: „chat" stand
        // nicht in dieser Liste, also schrieb serializeCurrentState()
        // keine Zeile dafuer und applyState() ruehrte das Panel nie an
        // -- in allen drei Profilen blieb es sichtbar, so wie
        // registerPanel() es beim Anmelden zeigt.
        //
        // Nicht dabei und mit Absicht: „cwMacroRow" (haengt an der
        // eigenen Einstellung cw_macro_panel_visible) und „sidearea"
        // (steht nur da, wenn etwas drin ist, siehe
        // syncSideAreaVisibility). Alles andere gehoert herein --
        // tests/test_jedes_panel_ausblendbar.cpp haelt das fest, indem
        // es jedes Panel mit Schalter ausblendet und das Fenster neu
        // baut.
        {QStringLiteral("unifiedlog"), QStringLiteral("rotorrow"), QStringLiteral("map"),
         QStringLiteral("suggestion"), QStringLiteral("ratemeter"), QStringLiteral("checkpartial"),
         QStringLiteral("bandmap"), QStringLiteral("skeds"), QStringLiteral("chat"),
         QStringLiteral("wasserfall")},
        this);
    // A fresh database only: the panels get the design that fits the
    // canvas once it has its real size, and profile "1" is snapshotted
    // again from that (its constructor's snapshot saw the unshown
    // window) -- see PanelLayoutManager::kCompactDesignCanvas.
    m_panelLayoutManager->setFreshInstall(!m_panelLayoutManager->hadSavedLayout()
                                          && m_layoutProfileManager->isFirstLaunch());
    connect(m_panelLayoutManager, &PanelLayoutManager::flaecheGeklemmt, this,
            &MainWindow::reflowRotorRowForCanvasWidth);
    connect(m_panelLayoutManager, &PanelLayoutManager::initialDesignApplied, this,
            [this] { m_layoutProfileManager->saveActiveProfileState(); });

    // ── Kein Spektrum, kein Wasserfall-Panel -- als LETZTES ─────────
    //
    // Hinter allem, was Panels zeigt: restoreSideAreaState() holt
    // gespeicherte Seiten zurück, und der LayoutProfileManager wendet
    // im Konstruktor das aktive Profil an -- samt Sichtbarkeit jedes
    // Panels, also auch der des Wasserfalls. Stand der Aufruf früher,
    // wurde das Panel versteckt und danach wieder gezeigt (live gesehen
    // am 2026-11-02: Reiter „Wasserfall" über leerer Fläche bei
    // ausgeschaltetem Spektrum; der Prüfstand test_wasserfall_folgt_
    // dem_schalter fand dann noch die zweite Stelle, den Profilverwalter).
    applyWaterfallVisibility();
    // Und bei jedem Profilwechsel noch einmal: switchTo() wendet das
    // Profil an (samt Sichtbarkeit) und meldet danach profilesChanged.
    // Ein Profil, in dem der Wasserfall sichtbar war, darf ihn bei
    // ausgeschaltetem Spektrum nicht zurückholen.
    connect(m_layoutProfileManager, &LayoutProfileManager::profilesChanged, this,
            [this] { applyWaterfallVisibility(); });
    m_profileRail = new ProfileRail(this);
    m_profileRail->setProfiles(m_layoutProfileManager->profileNames(), m_layoutProfileManager->activeProfile());
    connect(m_layoutProfileManager, &LayoutProfileManager::profilesChanged, this, [this]() {
        m_profileRail->setProfiles(m_layoutProfileManager->profileNames(), m_layoutProfileManager->activeProfile());
    });
    // Jede Zahl hat ihre Ansicht (siehe wechsleProfil()); ein neues
    // Profil faengt frei an, eine Kopie nimmt die der Vorlage mit.
    connect(m_profileRail, &ProfileRail::profileActivated, this, [this](const QString& name) {
        if (name == m_layoutProfileManager->activeProfile()) { return; }
        wechsleProfil([this, name] { m_layoutProfileManager->switchTo(name); });
    });
    connect(m_profileRail, &ProfileRail::newProfileRequested, this, [this]() {
        wechsleProfil([this] {
            merkeProfilAnsicht(m_layoutProfileManager->createProfile(),
                               AnsichtWidget::schluessel(AnsichtWidget::Art::Frei));
        });
    });
    connect(m_profileRail, &ProfileRail::duplicateRequested, this, [this](const QString& name) {
        wechsleProfil([this, name] {
            const QString vorlage = profilAnsicht(name);
            m_layoutProfileManager->duplicateProfile(name);
            merkeProfilAnsicht(m_layoutProfileManager->activeProfile(),
                               vorlage.isEmpty() ? AnsichtWidget::schluessel(AnsichtWidget::Art::Frei) : vorlage);
        });
    });
    connect(m_profileRail, &ProfileRail::removeRequested, this, [this](const QString& name) {
        wechsleProfil([this, name] { m_layoutProfileManager->removeProfile(name); });
    });
    connect(m_profileRail, &ProfileRail::renameRequested, this, &MainWindow::handleProfileRenameRequested);

    auto* rahmen = new QWidget(this);
    auto* rahmenLayout = new QVBoxLayout(rahmen);
    rahmenLayout->setContentsMargins(0, 0, 0, 0);
    rahmenLayout->setSpacing(0);
    auto* outer = new QWidget(rahmen);
    auto* outerLayout = new QHBoxLayout(outer);
    outerLayout->setContentsMargins(0, 0, 0, 0);
    outerLayout->setSpacing(0);
    outerLayout->addWidget(m_profileRail);
    outerLayout->addWidget(central, 1);
    m_aussenLayout = outerLayout;
    rahmenLayout->addWidget(outer, 1);
    // Die Meldungszeile: ueber die ganze Breite, direkt ueber der
    // Fusszeile. Kontext ist die Zeile selbst -- ist sie beim Abbau weg,
    // ist es die Leitung auch.
    m_meldungsZeile = new MeldungsZeile(rahmen);
    rahmenLayout->addWidget(m_meldungsZeile);
    // Schmaler als 1100 ist nichts geprueft. Bis 2026-12-05 hielt die
    // Fusszeile selbst das Fenster auf 1166; seit ihre Anzeigen
    // nachgeben, steht die Grenze hier. Als Platzhalter und nicht als
    // setMinimumWidth(): so bleibt eine Ansicht, die mehr braucht, bei
    // ihrem eigenen Mass.
    rahmenLayout->addItem(new QSpacerItem(1100, 0, QSizePolicy::Minimum, QSizePolicy::Fixed));
    connect(statusBar(), &QStatusBar::messageChanged, m_meldungsZeile, [this](const QString& text) {
        m_meldungsZeile->setMeldung(text, m_alsFehler);
    });
    setCentralWidget(rahmen);

    m_rigctldStatusLabel = makeStatusBadge(this);
    m_rigctldStatusLabel->setObjectName(QStringLiteral("catStatus"));
    m_on4kstStatusLabel = makeStatusBadge(this);
    m_on4kstStatusLabel->setObjectName(QStringLiteral("on4kstStatus"));
    m_clusterStatusLabel = makeStatusBadge(this);
    m_clusterStatusLabel->setObjectName(QStringLiteral("clusterStatus"));
    m_backupStatusLabel = makeStatusBadge(this);
    m_backupStatusLabel->setObjectName(QStringLiteral("backupStatus"));
    setStatusBadge(m_backupStatusLabel, false, QStringLiteral("Gesichert: %1").arg(Style::unknownDash()));
    m_backupStatusLabel->setToolTip(
        QStringLiteral("Jedes QSO steht sofort in der Datenbank. Zusätzlich wird jede Minute eine vollständige "
                        "Kopie abgelegt (Datei › Sicherungen)."));
    m_gridRadiusLabel = new NachgebendeZeile(FusszeilenText::wert, this);
    m_gridRadiusLabel->setObjectName(QStringLiteral("gridStatus"));
    m_gridRadiusLabel->setFont(Style::monoFont(m_gridRadiusLabel->font(), Style::kFontSmall));
    m_gridRadiusLabel->setStyleSheet(QStringLiteral("color: %1;").arg(Style::kTextTertiary()));
    m_weatherStatusLabel = new NachgebendeZeile(FusszeilenText::wert, this);
    m_weatherStatusLabel->setObjectName(QStringLiteral("wetterStatus"));
    // Sonst liest sich "JN67VV -2.1°C" wie eine einzige Angabe.
    m_weatherStatusLabel->setContentsMargins(10, 0, 0, 0);
    m_weatherStatusLabel->setFont(Style::monoFont(m_weatherStatusLabel->font(), Style::kFontSmall));
    m_weatherStatusLabel->setStyleSheet(QStringLiteral("color: %1;").arg(Style::kTextTertiary()));
    m_weatherStatusLabel->setText(QStringLiteral("Wetter: %1").arg(Style::unknownDash()));
    // Welche Fassung gerade läuft -- Martin, 2026-09-30: "bitte version
    // immer in die taskleiste legen, automatisch". Automatisch heißt:
    // aus BuildInfo.h, das cmake/BuildInfo.cmake bei JEDEM Bau neu
    // schreibt. Nichts von Hand zu pflegen, und keine Fassung kann
    // behaupten, eine andere zu sein. Commit und Baudatum stehen im
    // Tooltip: auf der Leiste würden sie nur Platz kosten, beim Melden
    // eines Fehlers sind sie aber genau das, was zählt.
    m_versionLabel = new QLabel(this);
    m_versionLabel->setObjectName(QStringLiteral("versionStatus"));
    m_versionLabel->setFont(Style::monoFont(m_versionLabel->font(), Style::kFontSmall));
    m_versionLabel->setStyleSheet(
        QStringLiteral("color: %1; padding-left: 10px; padding-right: 4px;").arg(Style::kTextTertiary()));
    m_versionLabel->setText(QStringLiteral("v%1").arg(QString::fromLatin1(CONTESTPROGRAMM_VERSION)));
    m_versionLabel->setToolTip(QStringLiteral("Fassung %1 · Stand %2 · %3")
                                   .arg(QString::fromLatin1(CONTESTPROGRAMM_VERSION),
                                         QString::fromLatin1(CONTESTPROGRAMM_BUILD_DATE),
                                         QString::fromLatin1(CONTESTPROGRAMM_GIT_HASH)));
    // Steht hier eine neue Fassung (siehe zeigeFassungsstand()), ist
    // der Zustandstext ein Verweis -- ein Klick oeffnet denselben
    // Updater wie Hilfe › Auf neueste Version aktualisieren. Das ist
    // der einzige Weg, auf dem der Dialog beim Start aufgeht: von
    // selbst tut er es nie.
    connect(m_versionLabel, &QLabel::linkActivated, this, [this](const QString&) {
        auto* dialog = new UpdateDialog(this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->show();
    });

    m_modeToggleButton = new QPushButton(this);
    m_rotorStatusLabel = makeStatusBadge(this);
    m_rotorStatusLabel->setObjectName(QStringLiteral("rotorStatus"));
    m_fussFeder = new QWidget(this);
    m_fussFeder->setObjectName(QStringLiteral("fussFeder"));
    // Sonst malt die Luft den Fenstergrund als Kasten in die Zeile.
    m_fussFeder->setStyleSheet(QStringLiteral("background: transparent;"));
    m_fussFeder->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    // ── Der Mitschnitt gehoert in die Statuszeile ────────────────────
    //
    // Betreiber am 2026-10-22: „wo starte und beende ich die aufnahme.
    // sollte zu sehen sein." Der Haken in den Einstellungen war bis
    // dahin beides -- Schalter und einziger Hinweis -- und er steht
    // hinter zwei Klicks und acht Gruppen. Ein Mitschnitt, von dem man
    // nicht sieht, ob er laeuft, ist keiner: man verlaesst sich auf
    // ihn und merkt es erst, wenn man die Aufnahme sucht.
    //
    // Derselbe Platz und dieselbe Kapsel wie die anderen Zustaende,
    // und ein Druck schaltet um. Was der Druck tut, ist genau das,
    // was der Haken tut -- ContestSettings::audioRecordEnabled --, es
    // gibt also keinen zweiten Schalter, der mit dem ersten uneins
    // werden koennte.
    m_audioRecordButton = new NachgebenderKnopf(FusszeilenText::mitschnitt, this);
    m_audioRecordButton->setObjectName(QStringLiteral("audioRecordButton"));
    m_audioRecordButton->setFlat(true);
    m_audioRecordButton->setCursor(Qt::PointingHandCursor);
    connect(m_audioRecordButton, &QPushButton::clicked, this, [this]() {
        ContestSettings s = m_appController.settings();
        if (!s.audioRecordEnabled && s.audioRecordFolder.trimmed().isEmpty()) {
            meldeFehler(
                QStringLiteral("Mitschnitt: erst einen Ordner waehlen "
                               "(Einstellungen \u203a QSO-Mitschnitt)."), 8000);
            return;
        }
        s.audioRecordEnabled = !s.audioRecordEnabled;
        m_appController.setSettings(s);
        aktualisiereMitschnittAnzeige();

        // Und nachsehen, ob wirklich Ton ankommt.
        //
        // Betreiber am 2026-10-25: „ich gehe auf start, dann steht die
        // zeit 00:00 aber er nimmt nicht auf." Genau so sieht es aus,
        // wenn die Datei zwar offen ist, das Geraet aber keine einzige
        // Probe liefert -- der Zaehler rechnet aus den geschriebenen
        // Proben, nicht aus der Uhr. Bis heute stand das Programm dann
        // stumm da und zeigte 00:00 wie einen gueltigen Zustand.
        //
        // An seinem Mac mini steht als Quelle das Aggregat „Funk +
        // Mikrofon" (vier Kanaele, 24 kHz -- jedes andere Geraet dort
        // laeuft mit 48). Woran es genau liegt, ist noch offen; diese
        // Meldung macht wenigstens den Fall sichtbar und nennt das
        // Geraet, um das es geht.
        if (s.audioRecordEnabled) {
            QTimer::singleShot(6000, this, [this]() {
                if (!m_appController.audioRecorder().isRecording()) { return; }
                if (m_appController.audioRecorder().recordedSeconds() > 0.0) { return; }
                const QString geraet = m_appController.settings().audioRecordDevice.trimmed();
                const QString format = m_appController.audioCapture().formatText();
                meldeFehler(
                    QStringLiteral("Mitschnitt: seit sechs Sekunden kommt kein Ton an%1%2 "
                                   "-- die Datei bleibt leer.")
                        .arg(geraet.isEmpty() ? QString()
                                              : QStringLiteral(" von \u201e%1\u201c").arg(geraet),
                             format.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(format)),
                    30000);
                qWarning().noquote()
                    << QStringLiteral("QSO-Mitschnitt: keine Proben von \"%1\"").arg(geraet);
            });
        }
    });

    // Einmal je Sekunde, damit die verstrichene Zeit mitlaeuft. Ein
    // Signal gibt es nur beim Anfangen und Aufhoeren; die Dauer
    // dazwischen hat keines, und ein Zaehler, der steht, sieht aus
    // wie eine Aufnahme, die haengt.
    m_audioRecordTicker = new QTimer(this);
    m_audioRecordTicker->setInterval(1000);
    connect(m_audioRecordTicker, &QTimer::timeout, this,
            &MainWindow::aktualisiereMitschnittAnzeige);
    m_audioRecordTicker->start();

    connect(&m_appController.audioRecorder(), &QsoAudioRecorder::recordingChanged,
            this, [this](bool) { aktualisiereMitschnittAnzeige(); });

    // Betreiber am 2026-10-25: „es sollte dort immer ein start, stop
    // sein, ich will immer dort den ein und ausschalter haben und die
    // zeit sehen, welche ich bereits aufgenommen habe."
    //
    // Bis dahin war es EIN Knopf, der je nach Zustand seinen Text
    // wechselte: mal die Zeit, mal „aus", mal „kein Ordner". Wer die
    // Zeit sehen wollte, musste also erst aufnehmen, und wer den
    // Schalter suchte, fand eine Uhr. Jetzt stehen beide nebeneinander
    // und bleiben, was sie sind.
    m_audioRecordTimeLabel = new QLabel(this);
    m_audioRecordTimeLabel->setObjectName(QStringLiteral("audioRecordTimeLabel"));
    m_audioRecordTimeLabel->setFont(Style::monoFont(font(), Style::kFontCaption));
    // Reihenfolge, Sichtbarkeit und wer bei Enge nachgibt: je nachdem,
    // ob eine feste Ansicht oder die freie Anordnung gezeigt wird.
    stelleFusszeileEin();
    aktualisiereMitschnittAnzeige();

    connect(&m_appController.rotor1Client(), &RotctldClient::stateChanged, this,
            &MainWindow::aktualisiereRotorAnzeige);
    connect(&m_appController.rotor2Client(), &RotctldClient::stateChanged, this,
            &MainWindow::aktualisiereRotorAnzeige);
    // Eigene Leitung: die Frequenz in der Fusszeile folgt dem Geraet
    // auch dann, wenn das Eingabefeld sie im Run gerade nicht uebernimmt.
    connect(&m_appController.rigctldClient(), &RigctldClient::frequencyChanged, this,
            [this](qint64) { aktualisiereCatAnzeige(); });

    // Rough tropo-ducting indicator (plan's "Wetter-/Tropo-Daten"
    // section) -- readingChanged fires on every successful Open-Meteo
    // fetch; a failed fetch (WeatherClient::fetchFailed) deliberately
    // has no handler here, leaving the last-known reading (or the
    // startup unknown-dash text above) on screen rather than blanking
    // it on a transient network hiccup -- see WeatherClient::
    // fetchFailed()'s own doc comment.
    connect(&m_appController.weatherClient(), &WeatherClient::readingChanged, this,
            [this](const WeatherReading& reading) {
                // QString::arg() has no printf-style "%%" escape -- a
                // literal "%" needs no escaping at all, only the "%1"-
                // style placeholders are special.
                m_weatherStatusLabel->setText(QStringLiteral("Wetter: %1°C · %2% · %3 hPa")
                                                   .arg(QString::number(reading.temperatureC, 'f', 1),
                                                        QString::number(reading.humidityPercent, 'f', 0),
                                                        QString::number(reading.pressureMslHpa, 'f', 0)));
            });

    connect(m_unifiedLog, &UnifiedLogWidget::logRequested, this, &MainWindow::handleLogRequested);
    connect(m_unifiedLog, &UnifiedLogWidget::makroGefragt, this,
            [this](int index) { m_cwMacroPanel->activateMacro(index); });
    connect(m_unifiedLog, &UnifiedLogWidget::formChanged, this, &MainWindow::recheckDupeIndicator);
    connect(m_unifiedLog, &UnifiedLogWidget::formChanged, this, &MainWindow::refreshCheckPartial);
    connect(m_unifiedLog, &UnifiedLogWidget::formChanged, this, [this] { m_incompleteExchangeEnterArmed = false; });
    // Calls heard on ON4KST/cluster feed the Check panel's "Seen" source
    // -- the people actually around tonight, ahead of any static list.
    const auto noteSeenCall = [this](const SpotCandidate& candidate) {
        m_checkPartialIndex.addSeenCall(candidate.callsign, candidate.grid);
    };
    connect(&m_appController.on4kstClient(), &On4kstClient::spotReceived, this, noteSeenCall);
    connect(&m_appController.on4kstClient(), &On4kstClient::chatLineReceived, this, noteSeenCall);
    connect(&m_appController.dxClusterClient(), &DxClusterClient::spotReceived, this, noteSeenCall);
    connect(m_unifiedLog, &UnifiedLogWidget::callsignLookupRequested, this, &MainWindow::handleCallsignLookupRequested);
    connect(m_unifiedLog, &UnifiedLogWidget::receivedGridChanged, this, &MainWindow::handleReceivedGridChanged);
    connect(m_unifiedLog, &UnifiedLogWidget::callsignTyped, this, &MainWindow::refreshDxInfoLine);
    connect(m_unifiedLog, &UnifiedLogWidget::historyCallsignEditRequested, this, &MainWindow::handleHistoryCallsignEditRequested);
    connect(m_unifiedLog, &UnifiedLogWidget::historyExchangeRcvdEditRequested, this, &MainWindow::handleHistoryExchangeRcvdEditRequested);
    connect(m_unifiedLog, &UnifiedLogWidget::historyInvalidToggleRequested, this, &MainWindow::handleHistoryInvalidToggleRequested);
    connect(m_unifiedLog, &UnifiedLogWidget::historyDeleteRequested, this, &MainWindow::handleHistoryDeleteRequested);
    connect(m_unifiedLog, &UnifiedLogWidget::historyTimeEditRequested, this, &MainWindow::handleHistoryTimeEditRequested);
    // The five-minute log backup (AppController's LogBackup) reports
    // into the status bar: a written copy briefly, a failure for longer
    // -- a modal box every five minutes would be worse than the fault.
    if (LogBackup* backup = m_appController.logBackup()) {
        connect(backup, &LogBackup::backupWritten, this, [this](const QString& /*path*/) {
            // Fest in der Fußzeile statt als Meldung: eine Meldung ist
            // nach fünf Sekunden weg und streitet sich obendrein mit
            // der Dupe-Meldung um dieselbe Zeile.
            m_gesichertUm = QDateTime::currentDateTimeUtc().time().toString(QStringLiteral("HH:mm"));
            m_sicherungFehler = false;
            // Der zweite Ort folgt gleich danach und meldet sich nur,
            // wenn er die Kopie nicht genommen hat.
            m_zweiterOrtFehlt = false;
            aktualisiereSicherungsAnzeige();
        });
        connect(backup, &LogBackup::mirrorFailed, this, [this](const QString&) {
            m_zweiterOrtFehlt = true;
            aktualisiereSicherungsAnzeige();
        });
        connect(backup, &LogBackup::backupFailed, this, [this](const QString& error) {
            m_sicherungFehler = true;
            aktualisiereSicherungsAnzeige();
            meldeFehler(QStringLiteral("Log-Sicherung fehlgeschlagen: %1").arg(error), 20000);
        });
    }
    connect(m_unifiedLog, &UnifiedLogWidget::chatMessageSendRequested, this, &MainWindow::handleSuggestionSendRequested);
    connect(m_unifiedLog, &UnifiedLogWidget::cqDraftRequested, this, &MainWindow::handleCqDraftRequested);
    connect(m_unifiedLog, &UnifiedLogWidget::awayStateChanged, this, &MainWindow::handleAwayToggled);
    // Tier 3 (QRZ/HamQTH) result arrives later, asynchronously -- see
    // handleCallsignLookupRequested()/handleExternalCallsignLookupFinished()
    // below.
    connect(&m_appController.callsignLocatorLookup(), &CallsignLocatorLookup::externalLookupFinished,
            this, &MainWindow::handleExternalCallsignLookupFinished);
    connect(m_gridFilterEdit, &QLineEdit::textChanged, m_unifiedLog, &UnifiedLogWidget::setGridFilter);
    connect(rawFeedCheck, &QAction::toggled, &m_appController.on4kstFeedModel(), &ChatFeedModel::setShowRawFeed);
    connect(rawFeedCheck, &QAction::toggled, &m_appController.clusterFeedModel(), &ChatFeedModel::setShowRawFeed);
    connect(cwMacroVisibleCheck, &QAction::toggled, this, [this](bool visible) {
        m_cwMacroPanelContainer->setVisible(visible);
        ContestSettings settings = m_appController.settings();
        settings.cwMacroPanelVisible = visible;
        m_appController.setSettings(settings);
        if (m_ansicht) {
            baueAnsicht(m_ansicht->art());
        }
    });
    connect(countdownVisibleCheck, &QAction::toggled, this, [this](bool visible) {
        m_utcClockWidget->setCountdownVisible(visible);
        ContestSettings settings = m_appController.settings();
        settings.countdownVisible = visible;
        m_appController.setSettings(settings);
        applyClockSettings();
    });
    connect(esmCheck, &QAction::toggled, this, [this](bool enabled) {
        ContestSettings settings = m_appController.settings();
        settings.esmEnabled = enabled;
        m_appController.setSettings(settings);
    });
    connect(m_modeToggleButton, &QPushButton::clicked, this, &MainWindow::toggleOperatingMode);

    // Rate-derived adaptive chat filtering (plan's "Adaptive
    // Chat-Filterung" (c)): forward the last-10-minutes count
    // RateMeterWidget already computes into both feed models rather
    // than duplicating the qsoCountSince() query here.
    connect(m_rateMeterWidget, &RateMeterWidget::last10MinRateChanged, this, [this](int count) {
        m_appController.on4kstFeedModel().setCurrentRatePerTenMinutes(count);
        m_appController.clusterFeedModel().setCurrentRatePerTenMinutes(count);
    });

    connect(&m_appController.rigctldClient(), &RigctldClient::stateChanged, this, &MainWindow::updateStatusBar);
    connect(&m_appController.rigctldClient(), &RigctldClient::frequencyChanged, this, [this](qint64 hz) {
        // Run-mode guard, per ContestSettings::OperatingMode: a
        // background VFO tick must not stomp on an in-progress
        // exchange mid-pileup while running. SearchAndPounce keeps
        // today's always-autofill behavior.
        if (m_appController.settings().operatingMode == ContestSettings::OperatingMode::Run
            && m_unifiedLog->hasUnsentContent()) {
            return;
        }
        // Das Funkgerät meldet sich selbst -- seine Frequenz gilt ab
        // jetzt, nicht die zuletzt eingetippte.
        m_typedFrequencyHz = 0;
        applyRigFrequency(hz);
    });
    connect(&m_appController.rigctldClient(), &RigctldClient::modeChanged, this,
            [this](const QString& mode, int /*passbandHz*/) {
        if (m_appController.settings().operatingMode == ContestSettings::OperatingMode::Run
            && m_unifiedLog->hasUnsentContent()) {
            return;
        }
        const QString contestMode = contestModeForRigctldMode(mode);
        if (!contestMode.isEmpty()) {
            // Mode has no visible UI control any more (see the class
            // comment in MainWindow.h) -- this is the one and only
            // place m_currentMode is set from a live radio, mirroring
            // frequencyChanged's own m_currentBand assignment just
            // above.
            m_currentMode = contestMode;
            m_unifiedLog->setCurrentMode(contestMode);
            syncBandModeControls();
            updateStatusBar();
        }
    });

    connect(&m_appController.on4kstClient(), &On4kstClient::connected, this, &MainWindow::updateStatusBar);
    connect(&m_appController.on4kstClient(), &On4kstClient::disconnected, this, [this]() {
        // The next login always restarts in the default 144/432 room
        // (On4kstClient::kChatIdVhfUhf) -- forget the last-synced room
        // so a reconnect's own loggedIn signal below re-evaluates
        // m_currentBand instead of skipping a switch it thinks already
        // happened.
        m_currentOn4kstRoom.clear();
        updateStatusBar();
    });
    connect(&m_appController.on4kstClient(), &On4kstClient::loggedIn, this, [this](int /*chatId*/) {
        syncOn4kstRoomForCurrentBand();
        updateStatusBar();
    });
    connect(&m_appController.on4kstClient(), &On4kstClient::loginFailed, this, &MainWindow::updateStatusBar);
    // Was der Server wirklich schickt. Martin, 2026-09-28: "bitte
    // kontrolliere ob dieser chat auch wirklich den raum ändert" -- das
    // lässt sich nur am Datenstrom ablesen, nicht am eigenen Wunsch.
    connect(&m_appController.on4kstClient(), &On4kstClient::roomObserved, this, [this](int chatId) {
        m_observedOn4kstRoom = chatId;
        updateStatusBar();
        if (m_chatPanel) {
            m_chatPanel->setConnectionStatus(on4kstRoomStatusText());
        }
    });

    connect(&m_appController.dxClusterClient(), &DxClusterClient::connected, this, &MainWindow::updateStatusBar);
    connect(&m_appController.dxClusterClient(), &DxClusterClient::disconnected, this, &MainWindow::updateStatusBar);

    // Bandmap feed: every spot with a frequency, from either source;
    // the rig's frequency report moves the marker (and, via the
    // connection above that sets m_currentBand first, the band);
    // the timer ages spots out.
    const auto noteBandmapSpot = [this](const SpotCandidate& candidate) {
        if (candidate.freqHz > 0) {
            m_bandmapModel.addSpot(candidate);
            refreshBandmap();
        }
    };
    connect(&m_appController.on4kstClient(), &On4kstClient::spotReceived, this, noteBandmapSpot);
    connect(&m_appController.dxClusterClient(), &DxClusterClient::spotReceived, this, noteBandmapSpot);
    connect(&m_appController.rigctldClient(), &RigctldClient::frequencyChanged, this, [this](qint64) { refreshBandmap(); });
    auto* bandmapTimer = new QTimer(this);
    bandmapTimer->setInterval(15000);
    connect(bandmapTimer, &QTimer::timeout, this, &MainWindow::refreshBandmap);
    bandmapTimer->start();

    // A chat line addressed to us that names a frequency is a sked
    // proposal: it lands in the Skeds panel as a suggestion, one click
    // makes it real.
    connect(&m_appController.on4kstClient(), &On4kstClient::chatLineReceived, this, [this](const SpotCandidate& candidate) {
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const auto suggestion = SkedRules::suggestionFromChat(candidate, m_appController.settings().ownCallsign, now);
        if (!suggestion) {
            return;
        }
        for (const Sked& existing : m_skeds) {
            if (existing.callsign == suggestion->callsign && existing.band == suggestion->band
                && (existing.state == Sked::State::Open || existing.state == Sked::State::Suggested)
                && std::abs(existing.timeUtc.secsTo(suggestion->timeUtc)) < 120) {
                return; // already there
            }
        }
        Sked sked = *suggestion;
        if (sked.grid.isEmpty()) {
            sked.grid = m_appController.database().lastKnownGridForCallsign(sked.callsign).value_or(QString());
        }
        m_appController.database().insertSked(m_appController.settings().activeContestId, sked);
        reloadSkeds();
        statusBar()->showMessage(QStringLiteral("Sked-Vorschlag von %1: %2 %3 UTC (Skeds-Panel)")
                                     .arg(sked.callsign)
                                     .arg(sked.freqHz / 1000000.0, 0, 'f', 3)
                                     .arg(sked.timeUtc.time().toString(QStringLiteral("HH:mm"))),
                                 8000);
    });
    auto* skedTimer = new QTimer(this);
    skedTimer->setInterval(15000);
    connect(skedTimer, &QTimer::timeout, this, &MainWindow::refreshSkeds);
    skedTimer->start();

    m_scoreboard = new OnlineScoreboard(this);
    connect(m_scoreboard, &OnlineScoreboard::posted, this,
            [this](const QString& summary) { statusBar()->showMessage(summary, 5000); });
    connect(m_scoreboard, &OnlineScoreboard::failed, this,
            [this](const QString& error) { meldeFehler(error, 20000); });

    // A terrain sector that was Unknown (its SRTM tile still loading)
    // resolving to a real classification later must still reach the
    // compass ring -- see refreshTerrainSectors()'s own doc comment.
    connect(&m_appController.terrainDataManager(), &TerrainDataManager::classificationChanged, this,
            &MainWindow::refreshTerrainSectors);

    // A ContestRulesEditor save reaches UnifiedLogWidget through this --
    // same "dialog closes, MainWindow re-applies the active contest"
    // shape openSettingsDialog() already uses below, just signal-driven
    // (see AppController::reloadContestDefinitions).
    connect(&m_appController, &AppController::contestDefinitionsChanged, this, &MainWindow::applyActiveContestDefinition);
    // A rotctld this program started for a rotor slot (see
    // AppController::rotctldLaunchFor) failed or died: Hamlib's own
    // reason, first line, where the operator looks first.
    // ── Der Mitschnitt sagt, wenn er nicht laeuft ────────────────────
    //
    // Ein Mitschnitt, der stumm ausfaellt, ist schlimmer als keiner:
    // man verlaesst sich auf ihn und merkt es erst, wenn man die
    // Aufnahme sucht. Darum in die Statuszeile UND ins Protokoll,
    // dieselbe Behandlung wie bei einem rotctld, das nicht startet.
    connect(&m_appController, &AppController::audioRecordingProblem, this,
            [this](const QString& message) {
        qWarning().noquote() << QStringLiteral("QSO-Mitschnitt: %1").arg(message);
        meldeFehler(QStringLiteral("QSO-Mitschnitt: %1").arg(message), 20000);
    });
    connect(&m_appController.audioRecorder(), &QsoAudioRecorder::stoppedWithReason, this,
            [this](const QString& reason) {
        qWarning().noquote() << QStringLiteral("QSO-Mitschnitt beendet: %1").arg(reason);
        meldeFehler(QStringLiteral("QSO-Mitschnitt beendet: %1").arg(reason), 20000);
    });
    connect(&m_appController.audioCapture(), &QsoAudioCapture::stoppedWithReason, this,
            [this](const QString& reason) {
        qWarning().noquote() << QStringLiteral("Tongeraet: %1").arg(reason);
        meldeFehler(QStringLiteral("Tongeraet: %1").arg(reason), 20000);
    });

    connect(&m_appController, &AppController::rotctldFailed, this, [this](int slot, const QString& message) {
        // Hamlib's stderr is several lines; the one naming the port
        // ("Unable to open /dev/tty... - No such file or directory")
        // says more than the first ("rot_open: error = ...").
        QString reason;
        for (const QString& line : message.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            if (line.contains(QStringLiteral("Unable to open")) || line.contains(QStringLiteral("Permission denied"))
                || line.contains(QStringLiteral("not found"))) {
                reason = line.trimmed();
                break;
            }
        }
        if (reason.isEmpty()) {
            reason = message.section(QLatin1Char('\n'), 0, 0).trimmed();
        }
        (slot == 1 ? m_rotctldError1 : m_rotctldError2) = reason;
        qWarning().noquote() << QStringLiteral("rotctld (Rotor %1): %2").arg(slot).arg(message);
        meldeFehler(QStringLiteral("rotctld (Rotor %1): %2").arg(slot).arg(reason), 15000);
    });

    // The same for a rigctld this program started for the CAT radio
    // (AppController::rigctldLaunchFor). Hamlib's stderr is where a
    // wrong model number, a serial port that is not there, or a baud
    // rate the radio's own menu disagrees with says so -- and nowhere
    // else, so it must not be swallowed.
    connect(&m_appController, &AppController::rigctldFailed, this, [this](const QString& message) {
        QString reason;
        for (const QString& line : message.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            if (line.contains(QStringLiteral("Unable to open")) || line.contains(QStringLiteral("Permission denied"))
                || line.contains(QStringLiteral("not found"))) {
                reason = line.trimmed();
                break;
            }
        }
        if (reason.isEmpty()) {
            reason = message.section(QLatin1Char('\n'), 0, 0).trimmed();
        }
        qWarning().noquote() << QStringLiteral("rigctld (CAT): %1").arg(message);
        meldeFehler(QStringLiteral("rigctld (CAT): %1").arg(reason), 15000);
    });

    // Rotor widgets themselves (and their azimuthChanged/stateChanged
    // wiring) are created on demand by applyRotorWidgetSettings() below
    // -- see applyRotorSlot() -- since either slot may start disabled.

    // MapWidget's live-update wiring, per the plan's "refreshes when a
    // new QSO is logged... and when new spot candidates arrive": rather
    // than tapping On4kstClient::spotReceived/DxClusterClient::
    // spotReceived directly (which would duplicate GeoFilter/DupeChecker
    // classification MapWidget has no business redoing), this taps each
    // ChatFeedModel's own modelReset -- fired by rebuildVisibleRows()
    // every time a candidate arrives, a contest switch reclassifies
    // "worked", or the rate-derived visibility threshold moves -- the
    // same "read the model, do not invent a parallel path" approach
    // UnifiedLogWidget's own feed table uses for display.
    connect(&m_appController.on4kstFeedModel(), &QAbstractItemModel::modelReset, this, &MainWindow::refreshMapWidget);
    connect(&m_appController.clusterFeedModel(), &QAbstractItemModel::modelReset, this, &MainWindow::refreshMapWidget);
    // Same reasoning, for the Betriebsassistent's suggestion -- a newly
    // arriving/newly filtered candidate can change which station is the
    // current highest-scored target.
    connect(&m_appController.on4kstFeedModel(), &QAbstractItemModel::modelReset, this,
            &MainWindow::refreshSuggestionPanel);
    connect(&m_appController.clusterFeedModel(), &QAbstractItemModel::modelReset, this,
            &MainWindow::refreshSuggestionPanel);

    connect(m_cwMacroPanel, &CwMacroPanel::macroActivated, this, [this](const QString& templateText) {
        const QString text = CwMacroPanel::substitute(templateText, m_unifiedLog->callsign(), currentSentExchangeText());
        m_appController.rigctldClient().sendMorse(text);
        statusBar()->showMessage(QStringLiteral("CW: %1").arg(text), 3000);
    });
    connect(m_cwMacroPanel, &CwMacroPanel::stopRequested, this, [this]() {
        m_appController.rigctldClient().stopMorse();
        statusBar()->showMessage(QStringLiteral("CW gestoppt"), 2000);
    });
    // F1..F6 = the macro buttons, Esc = stop keying -- N1MM+/DXLog.net's
    // keyboard habit, whether or not the macro row is on screen. Window
    // scope, so a dialog's own Esc stays its own.
    for (int i = 0; i < 6; ++i) {
        auto* shortcut = new QShortcut(QKeySequence(Qt::Key_F1 + i), this);
        shortcut->setContext(Qt::WindowShortcut);
        connect(shortcut, &QShortcut::activated, this, [this, i]() { m_cwMacroPanel->activateMacro(i); });
    }
    auto* stopShortcut = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    stopShortcut->setContext(Qt::WindowShortcut);
    connect(stopShortcut, &QShortcut::activated, m_cwMacroPanel, &CwMacroPanel::stopRequested);
    // Und zurück in die Eingabezeile -- Tucnaks Regel für dieselbe
    // Taste. Seit es das Löschen in der Liste gibt (2026-09-27), führt
    // ein Weg aus der Eingabe heraus, und es braucht einen zurück.
    // Zusammen heißt Escape damit: "sei still und lass mich
    // weitertippen".
    connect(stopShortcut, &QShortcut::activated, this, [this]() {
        if (m_unifiedLog) {
            m_unifiedLog->returnToEntryRow();
        }
    });
    // Alt+W wipes the entry row (N1MM+'s "Wipe"): a busted call or a
    // station that went away, gone with one chord instead of field by
    // field.
    // PgUp/PgDn: keyer speed ±2 WpM (N1MM+'s keys), sent to the rig as
    // KEYSPD and remembered; the rig gets the stored speed once it
    // connects, so a restart does not silently key at the rig's own.
    auto* fasterShortcut = new QShortcut(QKeySequence(Qt::Key_PageUp), this);
    fasterShortcut->setContext(Qt::WindowShortcut);
    connect(fasterShortcut, &QShortcut::activated, this, [this]() { adjustCwSpeed(+2); });
    auto* slowerShortcut = new QShortcut(QKeySequence(Qt::Key_PageDown), this);
    slowerShortcut->setContext(Qt::WindowShortcut);
    connect(slowerShortcut, &QShortcut::activated, this, [this]() { adjustCwSpeed(-2); });
    connect(&m_appController.rigctldClient(), &RigctldClient::stateChanged, this, [this]() {
        if (m_appController.rigctldClient().isConnected()) {
            m_appController.rigctldClient().setKeyerSpeed(m_appController.settings().cwSpeedWpm);
        }
    });
    // Alt+B / Alt+M öffnen die beiden Menüs der obersten Zeile -- wie
    // Tucnaks Alt+B, damit die Hand die Eingabezeile nicht verlassen
    // muss.
    auto* bandMenuShortcut = new QShortcut(QKeySequence(Qt::ALT | Qt::Key_B), this);
    connect(bandMenuShortcut, &QShortcut::activated, this, [this]() {
        if (m_bandButton && m_bandButton->isEnabled()) {
            m_bandButton->showMenu();
        }
    });
    auto* modeMenuShortcut = new QShortcut(QKeySequence(Qt::ALT | Qt::Key_M), this);
    connect(modeMenuShortcut, &QShortcut::activated, this, [this]() {
        if (m_modeButton && m_modeButton->isEnabled()) {
            m_modeButton->showMenu();
        }
    });

    auto* undoShortcut = new QShortcut(QKeySequence::Undo, this);
    connect(undoShortcut, &QShortcut::activated, this, &MainWindow::undoLastDelete);

    auto* wipeShortcut = new QShortcut(QKeySequence(Qt::ALT | Qt::Key_W), this);
    wipeShortcut->setContext(Qt::WindowShortcut);
    connect(wipeShortcut, &QShortcut::activated, this, [this]() {
        m_unifiedLog->resetForNextEntry();
        refreshCheckPartial();
    });

    // Eingebettet (Elternfenster = Longpath, 2026-11-05): die Menueleiste
    // bleibt IM Fenster. Sonst meldet Qt sie auf macOS als Leiste des
    // Programms an, und sobald ein Panel oder dieses Fenster vorn ist,
    // zeigt der Mac "Datei / Fenster / Hilfe" statt Longpaths Leiste --
    // am Geraet gesehen, waehrend das Log-Fenster vorn war. Eigenstaendig
    // (kein Elternfenster) aendert sich nichts.
    if (parent) {
        menuBar()->setNativeMenuBar(false);
    }
    auto* fileMenu = menuBar()->addMenu(QStringLiteral("&Datei"));
    // Operator, 2026-09-21: "sehe im log jetzt nicht, datei neu oder
    // datei speichern" -- the two things a file menu is expected to
    // start with, in this program's terms: a new log (the old one is
    // archived, nothing deleted) and a save (a backup copy -- the log
    // itself is a database that writes every QSO at once and copies
    // itself every minute). Same handlers the entries further down had;
    // they moved up here.
    QAction* newLogAction = fileMenu->addAction(QStringLiteral("&Neues Log beginnen (altes bleibt im Archiv)..."));
    newLogAction->setObjectName(QStringLiteral("newLogAction"));
    connect(newLogAction, &QAction::triggered, this, &MainWindow::archiveActiveContest);
    QAction* backupNowAction = fileMenu->addAction(QStringLiteral("Log jetzt &sichern (Kopie)"));
    backupNowAction->setObjectName(QStringLiteral("backupNowAction"));
    backupNowAction->setShortcut(QKeySequence::Save);
    connect(backupNowAction, &QAction::triggered, this, &MainWindow::backupLogNow);
    fileMenu->addSeparator();
    QAction* settingsAction = fileMenu->addAction(QStringLiteral("&Einstellungen..."));
    // settingsAction, NOT windowSettingsAction (the gear menu's own
    // entry, created at the top of this constructor and already
    // connected there). Wiring that one again here did two things at
    // once: this file-menu entry did nothing when clicked, and the
    // gear menu's entry opened the modal dialog twice in a row --
    // close it, and it came straight back. See
    // tests/test_menu_actions.cpp.
    connect(settingsAction, &QAction::triggered, this, &MainWindow::openSettingsDialog);
    // A proper contest-selection window, per the operator's explicit
    // request, distinct from the combo box buried in SettingsDialog --
    // see ui/ContestPickerDialog.h's class comment for scope.
    QAction* contestPickerAction = fileMenu->addAction(QStringLiteral("Contest &wählen..."));
    connect(contestPickerAction, &QAction::triggered, this, &MainWindow::openContestPicker);
    QAction* contestRulesAction = fileMenu->addAction(QStringLiteral("Contest-&Regeln..."));
    connect(contestRulesAction, &QAction::triggered, this, &MainWindow::openContestRulesEditor);
    fileMenu->addSeparator();

    // Vor dem ersten CQ und vor der Abgabe -- die beiden Prüfungen
    // stehen für sich, weil man sie genau zweimal braucht und dann
    // sofort finden will.
    // Before the first CQ: station, contest, links, data -- see
    // data/ReadinessCheck.h.
    QAction* readinessAction = fileMenu->addAction(QStringLiteral("Start&check (bereit?)..."));
    connect(readinessAction, &QAction::triggered, this, &MainWindow::openReadinessWindow);
    // What the robot would find, found first -- see data/LogCheck.h.
    QAction* checkLogAction = fileMenu->addAction(QStringLiteral("Log &prüfen..."));
    connect(checkLogAction, &QAction::triggered, this, &MainWindow::openLogCheckWindow);
    fileMenu->addSeparator();

    // Ab hier Untermenüs. Das Datei-Menü war auf einundzwanzig Einträge
    // gewachsen -- eine Schublade, kein Menü; gesucht wurde darin
    // zeilenweise. Alles bleibt erreichbar, nur eine Ebene tiefer, und
    // nichts wandert weiter als in die Gruppe, in der man es sucht.
    QMenu* exportMenu = fileMenu->addMenu(QStringLiteral("E&xportieren"));
    // The IARU-R1/ÖVSV submission format -- see EdiExporter.h for why
    // Cabrillo alone is not enough for a VHF/UHF contest entry.
    QAction* exportEdiAction = exportMenu->addAction(QStringLiteral("&EDI (REG1TEST)..."));
    connect(exportEdiAction, &QAction::triggered, this, &MainWindow::exportEdi);
    QAction* exportCabrilloAction = exportMenu->addAction(QStringLiteral("&Cabrillo..."));
    connect(exportCabrilloAction, &QAction::triggered, this, &MainWindow::exportCabrillo);
    QAction* exportAdifAction = exportMenu->addAction(QStringLiteral("&ADIF..."));
    connect(exportAdifAction, &QAction::triggered, this, &MainWindow::exportAdif);

    QMenu* listsMenu = fileMenu->addMenu(QStringLiteral("&Listen laden"));
    QAction* loadScpAction = listsMenu->addAction(QStringLiteral("SCP-&Liste (Rufzeichen)..."));
    connect(loadScpAction, &QAction::triggered, this, &MainWindow::loadScpFile);
    QAction* loadCountryAction = listsMenu->addAction(QStringLiteral("Länder&liste (cty.dat)..."));
    connect(loadCountryAction, &QAction::triggered, this, &MainWindow::loadCountryFile);
    QAction* importOldLogsAction = listsMenu->addAction(QStringLiteral("Locator aus alten Logs (EDI/ADIF)..."));
    connect(importOldLogsAction, &QAction::triggered, this, &MainWindow::importOldLogs);
    // Die veröffentlichten Ergebnislisten der Contestauswertung. Martin,
    // 2026-09-27: "wichtig jedoch die einreichung der ergebnsise, diese
    // sind treffsicherer" -- der Locator einer Einreichung ist der
    // Standort, VON DEM gefahren wurde, während QRZ den Heimatstandort
    // kennt. Auf UKW ist das oft nicht derselbe Berg.
    QAction* importResultsAction = listsMenu->addAction(QStringLiteral("Ergebnisliste eines Contests (CSV)..."));
    importResultsAction->setObjectName(QStringLiteral("importResultsAction"));
    connect(importResultsAction, &QAction::triggered, this, &MainWindow::importResultsCsv);

    QMenu* backupMenu = fileMenu->addMenu(QStringLiteral("Sicherun&g"));
    QAction* restoreAction = backupMenu->addAction(QStringLiteral("Sicherung &wiederherstellen..."));
    connect(restoreAction, &QAction::triggered, this, &MainWindow::restoreBackup);
    // A second copy of every backup on a stick or in a cloud folder --
    // the log survives the laptop (see LogBackup::setMirrorDirectory).
    // Die letzte Rettungsleine: das Journal, in das jedes QSO geschrieben
    // wird, bevor es die Datenbank sieht (QsoJournal). Wenn die
    // Datenbank hin ist, steht hier trotzdem alles.
    QAction* journalAction = backupMenu->addAction(QStringLiteral("Aus dem &Journal wiederherstellen..."));
    journalAction->setObjectName(QStringLiteral("restoreJournalAction"));
    connect(journalAction, &QAction::triggered, this, &MainWindow::restoreFromJournal);

    QAction* mirrorAction = backupMenu->addAction(QStringLiteral("&Zweiter Sicherungsordner..."));
    mirrorAction->setObjectName(QStringLiteral("backupMirrorAction"));
    connect(mirrorAction, &QAction::triggered, this, &MainWindow::chooseBackupMirror);
    QAction* clearMirrorAction = backupMenu->addAction(QStringLiteral("Zweiten Sicherungsordner &entfernen"));
    clearMirrorAction->setObjectName(QStringLiteral("backupMirrorClearAction"));
    connect(clearMirrorAction, &QAction::triggered, this, &MainWindow::clearBackupMirror);
    connect(backupMenu, &QMenu::aboutToShow, this, [this, clearMirrorAction] {
        const LogBackup* backup = m_appController.logBackup();
        clearMirrorAction->setEnabled(backup && !backup->mirrorDirectory().isEmpty());
    });
    if (LogBackup* backup = m_appController.logBackup()) {
        connect(backup, &LogBackup::mirrorFailed, this, [this](const QString& error) {
            qWarning().noquote() << error;
            meldeFehler(error, 15000);
        });
    }

    QMenu* scoreMenu = fileMenu->addMenu(QStringLiteral("&Online-Score"));
    QAction* scoreboardAction = scoreMenu->addAction(QStringLiteral("&Scoreboard einrichten..."));
    connect(scoreboardAction, &QAction::triggered, this, &MainWindow::openScoreboardDialog);
    QAction* postScoreAction = scoreMenu->addAction(QStringLiteral("Score &jetzt senden"));
    connect(postScoreAction, &QAction::triggered, this, &MainWindow::postScoreNow);

    QMenu* toolsMenu = fileMenu->addMenu(QStringLiteral("Werk&zeuge"));
    QAction* transverterAction = toolsMenu->addAction(QStringLiteral("Trans&verter..."));
    connect(transverterAction, &QAction::triggered, this, &MainWindow::openTransverterDialog);
    QAction* esmTemplatesAction = toolsMenu->addAction(QStringLiteral("ESM-&Texte..."));
    connect(esmTemplatesAction, &QAction::triggered, this, &MainWindow::openEsmTemplatesDialog);

    fileMenu->addSeparator();
    QAction* quitAction = fileMenu->addAction(QStringLiteral("&Beenden"));
    connect(quitAction, &QAction::triggered, this, &QWidget::close);

    auto* windowMenu = menuBar()->addMenu(QStringLiteral("&Fenster"));
    // Since the km scoring these are no multipliers -- the window is the
    // worked/open large-square list, and says so.
    QAction* multiplierAction = windowMenu->addAction(QStringLiteral("&Locator-Felder..."));
    connect(multiplierAction, &QAction::triggered, this, &MainWindow::openMultiplierWindow);
    QAction* statisticsAction = windowMenu->addAction(QStringLiteral("&Statistik..."));
    connect(statisticsAction, &QAction::triggered, this, &MainWindow::openStatisticsWindow);
    windowMenu->addSeparator();
    // "Fenster zurücksetzen" -- the real Longpath ContainerManager has no
    // literal equivalent (Thetis/Longpath never lost track of a
    // container's default position the way a first-time-docking system
    // needs a rescue action for), but PanelLayoutManager keeps each
    // panel's registration-time default around for exactly this purpose
    // -- a reasonable, in-scope addition per this wave's own task notes.
    QAction* resetLayoutAction = windowMenu->addAction(QStringLiteral("Fenster &zurücksetzen"));
    windowMenu->addMenu(m_ansichtMenu);

    // Per-panel show/hide checkboxes -- the necessary other half of the
    // profile rail: a brand-new profile starts with every one of these
    // five panels hidden (LayoutProfileManager's own explicit design),
    // and without a way to bring one back there would be no way out of
    // a blank canvas. Scoped to the same five ids LayoutProfileManager
    // itself tracks (NOT cwMacroRow -- see that class's own comment on
    // why that panel stays on its independent checkbox).
    windowMenu->addSeparator();
    auto* panelsMenu = windowMenu->addMenu(QStringLiteral("&Panels"));
    // Die Tabelle liegt seit 2026-11-04 in panelEintraege(): Longpath
    // holt sich dort dieselbe Liste (siehe MainWindow.h).
    using PanelMenuEntry = MainWindow::PanelEintrag;
    static const QList<PanelMenuEntry> kPanelMenuEntries = MainWindow::panelEintraege();
    // Panels als eigene Fenster ablösen -- Martin, 2026-09-28: "schön
    // wäre es, ein windows zu haben, wo ich alle windows auch aber auch
    // rausziehen kann um platz zu sparen. das haben wir bei longpath
    // auch erledigt." Dort heißt das Menü "Containers"; die Bedienung
    // ist dieselbe, samt "Zurück über das ✕ am Fenster".
    auto* ablösenMenu = windowMenu->addMenu(QStringLiteral("Als eigenes &Fenster"));
    ablösenMenu->setObjectName(QStringLiteral("floatPanelsMenu"));
    for (const PanelMenuEntry& entry : kPanelMenuEntries) {
        QAction* action = ablösenMenu->addAction(entry.titel);
        action->setObjectName(QStringLiteral("float_%1").arg(entry.id));
        action->setCheckable(true);
        connect(action, &QAction::toggled, this, [this, id = entry.id](bool floating) {
            m_panelLayoutManager->setPanelFloating(id, floating);
        });
        // Beim Aufklappen den Stand nachziehen -- ein Panel kann auch
        // über das ✕ seines Fensters zurückgedockt sein.
        connect(ablösenMenu, &QMenu::aboutToShow, this, [this, action, id = entry.id]() {
            if (PanelContainerWidget* panel = m_panelLayoutManager->panel(id)) {
                QSignalBlocker blocker(action);
                action->setChecked(panel->isFloating());
            }
        });
    }
    ablösenMenu->addSeparator();
    QAction* alleAblösen = ablösenMenu->addAction(QStringLiteral("Alle ablösen"));
    alleAblösen->setObjectName(QStringLiteral("floatAllPanels"));
    connect(alleAblösen, &QAction::triggered, this, [this]() {
        for (const PanelMenuEntry& entry : kPanelMenuEntries) {
            m_panelLayoutManager->setPanelFloating(entry.id, true);
        }
    });
    QAction* alleAndocken = ablösenMenu->addAction(QStringLiteral("Alle wieder andocken"));
    alleAndocken->setObjectName(QStringLiteral("dockAllPanels"));
    connect(alleAndocken, &QAction::triggered, this, [this]() {
        for (const PanelMenuEntry& entry : kPanelMenuEntries) {
            m_panelLayoutManager->setPanelFloating(entry.id, false);
        }
    });

    // Panels in den Seitenbereich legen -- dort teilen sie sich ein
    // Fenster, und man klickt zwischen ihnen um, statt sie nebeneinander
    // zu quetschen. Genau dafür ist er da (siehe SideAreaWidget).
    auto* seitenbereichMenu = windowMenu->addMenu(QStringLiteral("In den &Seitenbereich"));
    seitenbereichMenu->setObjectName(QStringLiteral("sideAreaMenu"));
    for (const PanelMenuEntry& entry : kPanelMenuEntries) {
        QAction* action = seitenbereichMenu->addAction(entry.titel);
        action->setObjectName(QStringLiteral("side_%1").arg(entry.id));
        action->setCheckable(true);
        connect(action, &QAction::toggled, this, [this, id = entry.id, label = entry.titel](bool hinein) {
            if (hinein) {
                putPanelIntoSideArea(id, label);
            } else {
                takePanelOutOfSideArea(id);
            }
        });
        connect(seitenbereichMenu, &QMenu::aboutToShow, this, [this, action, id = entry.id]() {
            QSignalBlocker blocker(action);
            action->setChecked(m_sideArea && m_sideArea->hasPage(id));
        });
    }

    // ── Auch der Seitenbereich laesst sich ausblenden ────────────────
    //
    // Betreiber am 2026-10-23: „weiters moechte ich jedes fenster auch
    // loeschen, sprich anzeigen oder nicht anzeigen koennen.
    // ausblenden meine ich!"
    //
    // Er war das einzige Panel ohne Schalter. Ausgerechnet er: er
    // nimmt die linke Spalte ein und ist das erste, was im Weg steht,
    // wenn man Platz braucht.
    //
    // Nur in DIESER Liste, nicht in `kPanelMenuEntries`: die treibt
    // auch „Als eigenes Fenster" und „In den Seitenbereich", und
    // beides ergibt fuer den Seitenbereich selbst keinen Sinn --
    // er ist der Behaelter, in den die anderen hineinfallen
    // (dropPanelIfOverSideArea ueberspringt ihn aus demselben Grund).
    QVector<PanelMenuEntry> versteckbar = kPanelMenuEntries;
    versteckbar.append({QStringLiteral("sidearea"), QStringLiteral("Seitenbereich")});

    auto panelActions = std::make_shared<QVector<QPair<QString, QAction*>>>();
    for (const PanelMenuEntry& entry : versteckbar) {
        QAction* action = panelsMenu->addAction(entry.titel);
        action->setObjectName(QStringLiteral("panelAction_%1").arg(entry.id));
        action->setCheckable(true);
        connect(action, &QAction::toggled, this, [this, id = entry.id](bool visible) {
            if (PanelContainerWidget* panel = m_panelLayoutManager->panel(id)) {
                panel->setVisible(visible);
                // A panel switched on from the menu comes to the front --
                // otherwise a newly added one (Check, Bandmap, Skeds) can
                // sit invisibly behind the map at its default place --
                // and onto the canvas, if its place lies outside it (the
                // large design's spot on a 13" screen).
                if (visible) {
                    m_panelLayoutManager->revealPanel(id);
                }
                // Visibility lives in the profile alone: keep it.
                m_layoutProfileManager->saveActiveProfileState();
            }
        });
        panelActions->append({entry.id, action});
    }
    auto syncPanelMenuChecks = [this, panelActions]() {
        for (const auto& [id, action] : *panelActions) {
            if (PanelContainerWidget* panel = m_panelLayoutManager->panel(id)) {
                const QSignalBlocker blocker(action);
                // isHidden(), not isVisible(): before the window is
                // shown every panel is "not visible", which left every
                // entry unchecked at startup until a profile switch.
                action->setChecked(!panel->isHidden());
            }
        }
    };
    syncPanelMenuChecks();
    connect(m_layoutProfileManager, &LayoutProfileManager::profilesChanged, this, syncPanelMenuChecks);
    // And whenever the menu opens: the compact design of a fresh install
    // hides two panels after this constructor has run.
    connect(windowMenu, &QMenu::aboutToShow, this, syncPanelMenuChecks);
    m_nurFreiMenues = {panelsMenu, ablösenMenu, seitenbereichMenu};
    zeigeAnsichtWahl();
    connect(resetLayoutAction, &QAction::triggered, this, [this, syncPanelMenuChecks]() {
        setzeAnsicht(AnsichtWidget::Art::Frei);
        // Erst alles zurueckholen, dann die Plaetze setzen.
        //
        // Betreiber am 2026-10-25, mit Bild: er drueckt „Fenster
        // zuruecksetzen", und es passiert fast nichts -- die Flaeche
        // bleibt leer. Der Grund: seine Panels lagen gar nicht auf der
        // Flaeche. Sechs steckten als Reiter im Seitenbereich, Log und
        // Karte schwebten als eigene Fenster. resetToDefaultLayout()
        // setzt aber nur GEOMETRIEN -- ein Panel, das anderswo
        // wohnt, bekommt davon nichts mit.
        //
        // „Zuruecksetzen" muss heissen: alles kommt heim.
        if (m_sideArea != nullptr) {
            const QStringList imBereich = m_sideArea->pageIds();
            for (const QString& id : imBereich) {
                takePanelOutOfSideArea(id);
            }
        }
        for (const QString& id : m_panelLayoutManager->panelIds()) {
            PanelContainerWidget* panel = m_panelLayoutManager->panel(id);
            if (panel == nullptr) { continue; }
            if (panel->isFloating()) {
                panel->setFloating(false);
            }
            // Die CW-Makrozeile haengt an ihrer eigenen Einstellung,
            // und der Seitenbereich steht nur da, wenn etwas drin ist
            // -- beide nicht von Hand einschalten.
            if (id != QStringLiteral("cwMacroRow") && id != QStringLiteral("sidearea")) {
                panel->setVisible(true);
            }
        }
        m_panelLayoutManager->resetToDefaultLayout();
        syncSideAreaVisibility();
        syncPanelMenuChecks();
    });

    // Hilfe: the keys and gestures, for the operator at three in the
    // morning.
    auto* helpMenu = menuBar()->addMenu(QStringLiteral("&Hilfe"));
    QAction* shortcutsAction = helpMenu->addAction(QStringLiteral("&Tastenkürzel..."));
    connect(shortcutsAction, &QAction::triggered, this, &MainWindow::openShortcutsWindow);
    // "bei HELP oben ein Button ... neuerste Version aktualisieren"
    // (operator, 2026-09-21): GitHub release -> download -> swap ->
    // restart, see ui/UpdateDialog.h.
    QAction* updateAction = helpMenu->addAction(QStringLiteral("Auf neueste Version &aktualisieren..."));
    updateAction->setObjectName(QStringLiteral("updateAction"));
    connect(updateAction, &QAction::triggered, this, [this] {
        auto* dialog = new UpdateDialog(this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->show();
    });
    helpMenu->addSeparator();
    QAction* aboutAction = helpMenu->addAction(QStringLiteral("Über &Contestprogramm..."));
    connect(aboutAction, &QAction::triggered, this, &MainWindow::openAboutDialog);

    applyActiveContestDefinition();
    applyRotorWidgetSettings();
    applyClockSettings();
    refreshLogTable();
    refreshMapWidget();
    refreshSuggestionPanel();
    m_mapWidget->setVisibleRangeKm(m_appController.settings().radiusKm);
    m_rateMeterWidget->setSource(&m_appController.database(), m_appController.settings().activeContestId);
    updateStatusBar();

    // First run: no callsign known yet, so nothing useful can be logged.
    // Opened from the event loop, after main() has shown the window at
    // its real size -- not from inside this constructor, where the modal
    // dialog's own event processing laid the canvas out at Qt's tiny
    // pre-show default and clampPanelsToCanvas() crammed every panel
    // into that (a fresh install's first screen was a heap of overlapping
    // panels in the wrong corner, 2026-09-21), and where the dialog
    // centred itself on a window that had no on-screen position yet
    // (half of it off the left screen edge).
    if (m_appController.settings().ownCallsign.isEmpty()) {
        QTimer::singleShot(0, this, [this] {
            if (m_appController.settings().ownCallsign.isEmpty()) {
                openSettingsDialog();
            }
        });
    }

    // Keyboard focus belongs in the Callsign field from the first
    // moment (2026-09-21, fresh start: it sat in the top bar's grid
    // filter, so the first callsign typed filtered the log instead of
    // starting a QSO). From the event loop, once the window is on
    // screen -- and after the first-run dialog above has closed.
    QTimer::singleShot(0, this, [this] { m_unifiedLog->focusCallsign(); });

    // Restore the window size/position the operator last actually used
    // (see the closeEvent()/resizeEvent()/moveEvent() overrides below)
    // -- only fall back to the fixed default on a genuinely fresh
    // install (empty settings row) or a corrupt/incompatible saved
    // blob (restoreGeometry() itself returns false in that case).
    // Siehe starteFassungspruefung() weiter unten: fuenf Sekunden nach
    // dem Start eine Abfrage an GitHub, Ergebnis in die Statuszeile.
    starteFassungspruefung();

    const QString savedGeometry = m_appController.database().settingValue(QStringLiteral("MainWindowGeometry"));
    bool geometryRestored = false;
    if (!savedGeometry.isEmpty()) {
        geometryRestored = restoreGeometry(QByteArray::fromBase64(savedGeometry.toUtf8()));
    }
    if (!geometryRestored) {
        // 950 -- 2026-09-13. Started as a screen-height fix (see
        // cwMacroRow's own comment for the original ~923px-tall-screen
        // reasoning); the kartendominante-Anordnung repositioning above
        // (see unifiedlog/rotorrow/map/suggestion/ratemeter's own
        // comments) moved the default canvas's own bottom edge again,
        // now to y=680 (deliberately tightened further, 2026-09-14,
        // once a real saved window on a real laptop restored to a
        // canvas only ~690px tall -- see the map panel's own comment) --
        // comfortably inside 950 with plenty of room to spare on a
        // taller screen, and no longer relying on clampPanelsToCanvas()
        // to make up the difference on a shorter one.
        // Width 1440, not 1300 or the briefly-tried 1600 -- 1600 was the
        // actual mistake this whole default-geometry saga traced back to
        // (see the map panel's own comment): this operator's real screen
        // is only 1470 points wide, confirmed live via `osascript`, not
        // guessed. 1440 leaves a real 30px margin instead of exactly
        // matching (which would still risk clipping a pixel or two of
        // window chrome/shadow) or exceeding it (which is what forced
        // macOS to silently resize the window smaller on every single
        // launch, differently each time depending on exactly how that
        // resize landed -- the actual mechanism behind "nach jedem
        // update stehen alle fenster wieder anders").
        resize(1440, 950);
    }

    m_geometrySaveTimer = new QTimer(this);
    m_geometrySaveTimer->setSingleShot(true);
    m_geometrySaveTimer->setInterval(400);
    connect(m_geometrySaveTimer, &QTimer::timeout, this, &MainWindow::persistWindowGeometryDebounced);
}

// ── Der Mitschnitt in der Statuszeile ────────────────────────────────
//
// Drei Zustaende, und jeder sagt etwas anderes:
//
//   laeuft    Bernstein, mit der verstrichenen Zeit. Dass der Zaehler
//             weiterlaeuft, ist die eigentliche Aussage -- ein
//             stehender waere eine Aufnahme, die haengt.
//   aus       grau. Ein Druck schaltet ein.
//   kein Ordner  ebenfalls grau, aber der Druck schickt in die
//             Einstellungen statt ins Leere zu schalten.
//
// Bernstein und nicht Rot: Rot bleibt in diesem Haus der Warnung
// vorbehalten, und eine laufende Aufnahme ist keine.
void MainWindow::aktualisiereMitschnittAnzeige()
{
    if (m_audioRecordButton == nullptr) { return; }

    const bool laeuft = m_appController.audioRecorder().isRecording();
    const ContestSettings s = m_appController.settings();
    const bool ordnerFehlt = s.audioRecordFolder.trimmed().isEmpty();

    // Der Knopf sagt, was der Druck TUT -- nicht, wie es gerade steht.
    QString text;
    if (laeuft) {
        text = QStringLiteral("\u25a0 Mitschnitt stoppen");
    } else if (ordnerFehlt) {
        text = QStringLiteral("\u25cb Mitschnitt: erst Ordner waehlen");
    } else {
        text = QStringLiteral("\u25b6 Mitschnitt starten");
    }
    m_audioRecordButton->setText(text);

    // Und die Zeit steht immer da, auch bei 00:00:00 -- dass sie
    // weiterlaeuft, ist die eigentliche Aussage: ein stehender
    // Zaehler ist eine Aufnahme, bei der nichts ankommt.
    if (m_audioRecordTimeLabel != nullptr) {
        const qint64 sek = laeuft
            ? static_cast<qint64>(m_appController.audioRecorder().recordedSeconds())
            : 0;
        m_audioRecordTimeLabel->setText(
            QStringLiteral("%1:%2:%3")
                .arg(sek / 3600, 2, 10, QLatin1Char('0'))
                .arg((sek / 60) % 60, 2, 10, QLatin1Char('0'))
                .arg(sek % 60, 2, 10, QLatin1Char('0')));
        m_audioRecordTimeLabel->setStyleSheet(
            QStringLiteral("color: %1; padding: 0 6px;")
                .arg(laeuft ? Style::kAmberText() : Style::kTextInactive()));
    }

    m_audioRecordButton->setStyleSheet(
        QStringLiteral("QPushButton { background: %1; color: %2;"
                       " border: none; border-radius: %3px;"
                       " padding: 2px 8px; }")
            .arg(laeuft ? Style::kAmberBg() : Style::kBadgeOffBg(),
                 laeuft ? Style::kAmberText() : Style::kTextInactive())
            .arg(Style::kRadius - 1));

    if (laeuft) {
        m_audioRecordButton->setToolTip(
            QStringLiteral("Laeuft in %1.\nDruecken beendet die Aufnahme \u2014 "
                           "die Groessenfelder der WAV-Datei stimmen erst "
                           "nach dem Schliessen.")
                .arg(QDir::toNativeSeparators(
                    m_appController.audioRecorder().currentFile())));
    } else if (ordnerFehlt) {
        m_audioRecordButton->setToolTip(QStringLiteral(
            "Es ist kein Ordner eingestellt. Einstellungen \u203a "
            "QSO-Mitschnitt \u203a Ordner..."));
    } else {
        m_audioRecordButton->setToolTip(
            QStringLiteral("Druecken beginnt den Mitschnitt nach %1.")
                .arg(QDir::toNativeSeparators(s.audioRecordFolder.trimmed())));
    }
}

void MainWindow::closeEvent(QCloseEvent* event) {
    saveWindowGeometry();
    // Hier und nicht erst im Destruktor: bei Cmd+Q läuft keiner mehr,
    // siehe AppController::vorDemBeenden().
    m_appController.vorDemBeenden();
    QMainWindow::closeEvent(event);
}

void MainWindow::meldeFehler(const QString& text, int ms)
{
    m_alsFehler = true;
    statusBar()->showMessage(text, ms);
    m_alsFehler = false;
    // Sonst nimmt der naechste Hinweis ("Band 144") ihn sofort wieder weg.
    if (m_meldungsZeile != nullptr) {
        m_meldungsZeile->halteFehler(ms);
    }
}

void MainWindow::aktualisiereRuhetext()
{
    if (m_meldungsZeile == nullptr) {
        return;
    }
    const ContestSettings settings = m_appController.settings();
    QStringList teile{settings.ownCallsign.isEmpty() ? QStringLiteral("(kein Rufzeichen)")
                                                     : settings.ownCallsign};
    if (!settings.ownGrid.isEmpty()) {
        teile << settings.ownGrid;
    }
    // In den festen Ansichten stehen Contest und QSO-Zahl schon oben, in
    // der freien Anordnung sonst nirgends zusammen.
    if (m_ansicht == nullptr) {
        const ContestDefinition* def = findContestDefinition(settings.activeContestId);
        teile << (def ? def->name() : settings.activeContestId)
              << QStringLiteral("%1 QSOs").arg(
                     m_appController.database().qsoCountForContest(settings.activeContestId));
    }
    m_meldungsZeile->setRuhetext(teile.join(QStringLiteral(" \u00b7 ")));
}

void MainWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    reflowRotorRowForCanvasWidth();
    if (m_geometrySaveTimer != nullptr) {
        m_geometrySaveTimer->start();
    }
}

void MainWindow::reflowRotorRowForCanvasWidth() {
    // Full three-column canvas width the default layout is hand-tuned
    // for (rotorrow 0-620, suggestion/ratemeter 630-900, map 910-1440 --
    // see each panel's own registerPanel() comment). Below this width
    // the columns no longer fit side by side anyway (clampPanelsToCanvas()
    // is already pushing/overlapping them), so recentering rotorrow
    // within whatever room is actually left is a real improvement, not a
    // fight against the intended layout. At or above it, this function
    // must do nothing at all -- unconditionally recentering rotorrow at
    // the default canvas width would move it from x=0 to roughly x=400,
    // straight on top of the suggestion/map columns it normally sits
    // beside (operator, 2026-09-14: "rotoren sollten sich auch mittig
    // zentrieren und dann auch ggf. kleiner werden, wenn das fenster
    // kleiner wird" -- the "ggf./wenn kleiner" is load-bearing here).
    //
    // kFullLayoutWidth is 1440 minus the central widget's own 24px
    // margin (setContentsMargins(12,12,12,12) around m_panelLayoutManager
    // ->canvas() -- see the constructor), NOT the raw 1440 the panel
    // QRects below are dimensioned against: canvas()->width() is always
    // 24px narrower than the window's own content width, so comparing
    // against the bare 1440 made this trigger even at the intended
    // default window size (bench-found live, 2026-09-14 -- a fresh
    // 1440-wide window still recentered rotorrow to ~x=400 on top of
    // the map/suggestion columns instead of leaving it at its default
    // x=0).
    // Since 2026-09-21 the width of the design in force (PanelLayout-
    // Manager::designWidth(): 1440 for the large design, 1372 for the
    // compact one a 13" screen gets) -- the old literal 1416 was above
    // the 1372 px the default window actually leaves the canvas, so the
    // rotor row was recentred onto the map column at the default size.
    constexpr int kRotorRowDefaultWidth = 620;
    constexpr int kMargin = 10;

    if (m_rotorRowContainer == nullptr || m_panelLayoutManager == nullptr || m_ansicht != nullptr) {
        return;
    }
    QWidget* canvas = m_panelLayoutManager->canvas();
    if (canvas == nullptr) {
        return;
    }
    const int canvasWidth = canvas->width();
    if (canvasWidth <= 0 || canvasWidth >= m_panelLayoutManager->designWidth()) {
        return;
    }

    const int availableWidth = std::max(0, canvasWidth - kMargin * 2);
    // trySetGeometry() itself still clamps this up to the content's real
    // minimumSizeHint() (RotorWidget's own 300px-per-dial floor -- 600px
    // for the row's two dials together) if availableWidth undershoots
    // it -- see that method's own comment.
    const int targetWidth = std::min(kRotorRowDefaultWidth, availableWidth);
    QRect r = m_rotorRowContainer->geometry();
    r.setWidth(targetWidth);
    r.moveLeft(std::max(kMargin, (canvasWidth - targetWidth) / 2));
    // Bewusst ueber applyTransientGeometry(): das Mittigstellen in einem
    // schmalen Fenster ist eine Anzeigeanpassung, nicht der Wunsch des
    // Bedieners -- siehe dort. Sonst bleibt das Panel nach dem
    // Wiedervergroessern in der Mitte stehen.
    m_panelLayoutManager->applyTransientGeometry(m_rotorRowContainer, r);

    // Below the two-dial floor, trySetGeometry() just clamped the width
    // back up past what x above was centered for -- re-center once more
    // against the width it actually ended up with, so an extreme-narrow
    // window doesn't leave the (now wider-than-requested) panel pushed
    // off-center toward the left margin instead.
    if (m_rotorRowContainer->width() != targetWidth) {
        QRect corrected = m_rotorRowContainer->geometry();
        corrected.moveLeft(std::max(kMargin, (canvasWidth - corrected.width()) / 2));
        m_panelLayoutManager->applyTransientGeometry(m_rotorRowContainer, corrected);
    }
}

void MainWindow::moveEvent(QMoveEvent* event) {
    QMainWindow::moveEvent(event);
    if (m_geometrySaveTimer != nullptr) {
        m_geometrySaveTimer->start();
    }
}

void MainWindow::persistWindowGeometryDebounced() {
    saveWindowGeometry();
}

void MainWindow::handleProfileRenameRequested(const QString& name) {
    bool ok = false;
    const QString newName = QInputDialog::getText(this, QStringLiteral("Profil umbenennen"),
                                                    QStringLiteral("Neuer Name:"), QLineEdit::Normal, name, &ok);
    if (ok && m_layoutProfileManager != nullptr) {
        const QString ansichtVorher = profilAnsicht(name);
        m_layoutProfileManager->renameProfile(name, newName);
        if (!ansichtVorher.isEmpty() && m_layoutProfileManager->profileNames().contains(newName.trimmed())) {
            merkeProfilAnsicht(newName.trimmed(), ansichtVorher);
        }
    }
}

void MainWindow::saveWindowGeometry() {
    const QByteArray geometry = saveGeometry();
    m_appController.database().setSettingValue(QStringLiteral("MainWindowGeometry"), QString::fromUtf8(geometry.toBase64()));
}

MainWindow::~MainWindow()
{
    // Nicht mehr = default: steht beim Beenden noch eine Zellenkorrektur
    // offen, dann verliert ihr Editor beim Verstecken des Fensters den
    // Fokus und committet ein letztes Mal -- mitten in der Zerstörung.
    // Das Signal landet dann in handleHistoryCallsignEditRequested() &
    // Co., deren Objekt es nicht mehr gibt, und Qt bricht mit einem
    // QFATAL ab ("Called object is not of the correct type (class
    // destructor may have already run)"). Gefunden 2026-09-28 am
    // Prüfstand test_durchgang_tastatur, mit dem Rückverfolger bis in
    // QAbstractItemView::commitData hinein. Also zuerst die Leitungen
    // kappen, dann den Editor wegräumen -- beides, damit auch ein
    // anderer, hier noch nicht bedachter Weg nicht mehr ankommt.
    if (m_unifiedLog != nullptr) {
        disconnect(m_unifiedLog, nullptr, this, nullptr);
        m_unifiedLog->closeCellEditors();
    }
    // Die geliehenen Inhalte zurueck in ihre Behaelter, damit der Abbau
    // derselbe ist wie ohne Ansicht.
    if (m_ansicht != nullptr) {
        m_ansicht->gibZurueck();
        for (const QString& id : m_panelLayoutManager->panelIds()) {
            m_panelLayoutManager->panel(id)->nimmInhaltZurueck();
        }
        delete m_ansicht;
        m_ansicht = nullptr;
    }
}

const ContestDefinition* MainWindow::findContestDefinition(const QString& contestId) const
{
    return m_appController.findContestDefinition(contestId);
}

QString MainWindow::contestModeForRigctldMode(const QString& rigMode)
{
    // rigctld mode names come from Hamlib's rmode_t string table
    // (RIG_MODE_* -> "USB"/"LSB"/"CW"/"CWR"/"FM"/"RTTY"/... per
    // hamlib/rig.h); UnifiedLogWidget's mode combo only offers the four
    // contest-relevant buckets set up in applyActiveContestDefinition().
    // Die Tabelle steht in core/BandUtils.h (contestModeName), weil
    // der Import fremder Logdateien dieselbe braucht. Hier gilt
    // zusätzlich: was keine der vier Contest-Betriebsarten ist, setzt
    // nichts -- das Gerät kann in AM, PSK oder PKTFM stehen, und dann
    // soll die Auswahl im Eingabefeld bleiben, wo sie ist.
    // AFSK-RTTY laeuft ueber den Datenbetrieb im unteren Seitenband: so
    // meldet Longpath seinen RTTY-Knopf (DIGL) und der TS-590S sein LSB-D.
    // FT8 und Verwandte nehmen das obere (PKTUSB), das setzt weiter nichts.
    // Nur hier und nicht in contestModeName(): beim Einlesen fremder Logs
    // sagt PKTLSB nicht, was gefunkt wurde.
    if (rigMode.trimmed().compare(QLatin1String("PKTLSB"), Qt::CaseInsensitive) == 0) {
        return QStringLiteral("RTTY");
    }
    const QString mode = contestModeName(rigMode);
    static const QStringList kContestModes = {QStringLiteral("SSB"), QStringLiteral("CW"),
                                              QStringLiteral("FM"), QStringLiteral("RTTY")};
    return kContestModes.contains(mode) ? mode : QString();
}

void MainWindow::applyActiveContestDefinition()
{
    const ContestDefinition* def = findContestDefinition(m_appController.settings().activeContestId);
    if (def) {
        // Band has no dedicated UI control any more (see the class
        // comment in MainWindow.h) -- m_currentBand still needs a
        // sensible starting value for dupe scope/export/rotor routing
        // before CAT ever reports a frequency (or when it never
        // connects at all), so it defaults to the new contest's first
        // declared band, mirroring EntryBarWidget's own old band combo
        // (which likewise defaulted to index 0 on a fresh setBands()
        // call). Left alone if the current value is still one of the
        // new contest's bands (e.g. re-applying the same contest, or
        // two contests sharing a band list).
        if (!def->bands().contains(m_currentBand)) {
            m_currentBand = def->bands().isEmpty() ? QString() : def->bands().first();
        }
        // Mode gets the identical treatment ("mode wird nicht benötigt"
        // -- Martin's later follow-up): no declared list to default
        // from any more (there is no UnifiedLogWidget::setModes() left
        // to call -- VHF/UHF contests mix modes freely and always did,
        // this list was only ever a fixed UI convenience, never read
        // from JSON), so this defaults to "SSB" the same way
        // m_currentBand defaults to the contest's first band: a
        // sensible starting value before CAT ever reports a mode (or if
        // it never connects at all). Pushed into UnifiedLogWidget
        // BEFORE setExchangeFields() below, so its own RST auto-default
        // (see UnifiedLogWidget::applyRstDefaults(), run at the end of
        // that call) already sees the right mode.
        if (m_currentMode.isEmpty()) {
            m_currentMode = QStringLiteral("SSB");
        }
        // A single-mode contest (the Marconi Memorial: "modes": ["CW"])
        // starts in that mode -- without CAT nothing else would ever
        // set it, and every QSO would go into the log as SSB with a
        // 59. A live radio still overrides this on its next mode report.
        if (def->modes().size() == 1 && !def->modes().contains(m_currentMode)) {
            m_currentMode = def->modes().first();
        }
        m_unifiedLog->setCurrentMode(m_currentMode);
        // The literal gap this task closes: the entry row's exchange
        // sub-fields now actually reflect the active ContestDefinition's
        // fields, instead of two hardcoded grid/serial boxes -- see
        // UnifiedLogWidget::setExchangeFields. Runs on startup, on every
        // SettingsDialog contest switch, and on every ContestRulesEditor
        // save (see the contestDefinitionsChanged connection above).
        m_unifiedLog->setExchangeFields(def->exchangeFields());
        // Nicht alle Bänder, die der Contest KENNT, sondern die, auf
        // denen wirklich gefahren wird (ContestSettings::activeBands --
        // leer heißt alle). Daran hängt die Bandspalte im Log: eine
        // Spalte, in der überall dasselbe steht, sagt nichts.
        const QStringList gefahren = m_appController.settings().activeBands;
        const int bandZahl = gefahren.isEmpty() ? def->bands().size() : gefahren.size();
        m_unifiedLog->setContestBandCount(bandZahl);
        m_unifiedLog->setCurrentBand(m_currentBand);
        rebuildBandModeControls();
        // The score rows (km per band, ODX) need the own locator and the
        // contest's band order/scoring rule -- both can change with the
        // same settings/contest switch that lands here.
        // Auf UKW ohne Multiplikator-Kachel (def->hasMultipliers()):
        // dort zaehlen Kilometer, nicht Faktoren.
        m_rateMeterWidget->setScoring(m_appController.settings().ownGrid, def->bands(), def->scoring(),
                                      def->hasMultipliers() ? def->multiplierField()
                                                            : QStringLiteral("none"),
                                      &m_appController.countryIndex());
    }
    reloadCheckPartialSources();
    refreshScoreboard();
    if (m_skedPanel) {
        m_skedPanel->setOwnGrid(m_appController.settings().ownGrid);
    }
    reloadSkeds();
    refreshSentExchangePreview();
    // The bandmap's axis follows m_currentBand, which this function may
    // just have set to the contest's first band: without this it kept
    // its 144 MHz default all night on a UHF contest whenever CAT
    // never reported a frequency (found 2026-09-21 on a fresh start).
    refreshBandmap();
    updateStatusBar();
}

void MainWindow::refreshSentExchangePreview()
{
    // "What would I send right now" -- own grid + next serial, kept
    // visible in the entry row's dim "Exch Ges." cell (UnifiedLogWidget::
    // setSentExchangePreview) instead of only existing internally at log
    // time. Cheap enough (one indexed COUNT query) to call on every
    // contest switch and after every logged QSO rather than caching it.
    m_unifiedLog->setSentExchangePreview(currentSentExchangeText());
}

void MainWindow::applyRotorWidgetSettings()
{
    const ContestSettings settings = m_appController.settings();

    // MapWidget moved out to its own dockable panel (see the
    // constructor) -- m_rotorRow now holds only the rotor compasses
    // themselves plus a trailing stretch, so slot 1 inserts at index 0.
    applyRotorSlot(settings.rotor1Enabled, settings.rotor1Label, m_appController.rotor1Client(), m_rotor1Widget, 0);
    // Slot 2 always inserts right after slot 1 if slot 1 currently has a
    // widget, or at the front otherwise -- keeps the row in slot-number
    // order no matter which slot(s) are enabled/disabled right now (see
    // the m_rotorRow class comment in the constructor).
    applyRotorSlot(settings.rotor2Enabled, settings.rotor2Label, m_appController.rotor2Client(), m_rotor2Widget,
                    m_rotor1Widget ? 1 : 0);

    if (m_rotor1Widget) {
        m_rotor1Widget->setSecondAntenna(settings.rotor1SecondAntennaEnabled, settings.rotor1SecondAntennaOffsetDeg);
        m_rotor1Widget->setExtraBandBadge(
            settings.band1296RotorSlot == ContestSettings::RotorSlot::Slot1 ? QStringLiteral("+23cm") : QString());
        m_rotor1Widget->setDialStyle(settings.rotorDialStyle);
    }
    if (m_rotor2Widget) {
        m_rotor2Widget->setSecondAntenna(settings.rotor2SecondAntennaEnabled, settings.rotor2SecondAntennaOffsetDeg);
        m_rotor2Widget->setExtraBandBadge(
            settings.band1296RotorSlot == ContestSettings::RotorSlot::Slot2 ? QStringLiteral("+23cm") : QString());
        m_rotor2Widget->setDialStyle(settings.rotorDialStyle);
    }
    applyFixedAntennaSettings();
    pushFixedAntennaToMap();
    applyRotorBeamwidths();

    m_cwMacroPanel->setMacroTemplates(settings.cwMacros);
    if (m_unifiedLog) {
        m_unifiedLog->setzeTastenTexte(settings.cwMacros);
    }

    // The map draws one cone per antenna: a rotor with a second antenna
    // shows both directions (operator, 2026-09-20).
    if (m_mapWidget) {
        m_mapWidget->setRotor1SecondAntenna(settings.rotor1SecondAntennaEnabled, settings.rotor1SecondAntennaOffsetDeg);
        m_mapWidget->setRotor2SecondAntenna(settings.rotor2SecondAntennaEnabled, settings.rotor2SecondAntennaOffsetDeg);
    }

    refreshTerrainSectors();
}

// Die feste Antenne -- dasselbe Instrument wie die beiden drehbaren,
// nur ohne Rotor dahinter (Martin, 2026-10-08: "diese antenne wird
// aber als fixantenne gesehen, hat also keinen rotor. sollte nur das
// gleiche design haben. benenne sie als Antenne Fix"). Kein
// RotctldClient, also auch nichts zu verbinden oder zu ueberwachen:
// die Richtung kommt aus den Einstellungen und steht, bis sie dort
// geaendert wird. Sie sitzt rechts neben den Rotoren, in derselben
// Reihe.
// Was im Rotoren-Panel steht: ein Haken je Instrument. Drei moegliche
// (Rotor 1, Rotor 2, Antenne Fix), angezeigt werden die angehakten --
// einer, zwei oder drei. Dazu die Richtung der festen Antenne, denn sie
// gehoert zu dem, was dieses Panel zeigt, und niemand sucht sie im
// Einstellungsdialog.
void MainWindow::showRotorPanelOptionsPopup()
{
    // Jedes Mal frisch gebaut, nicht als Mitglied gehalten: ein
    // dauerhaftes QMenu, das mit seinem Panel in einen anderen
    // Container umgehaengt wird, stuerzte beim popup() ab -- derselbe
    // Fund wie beim Kartenpanel am 2026-09-21 (cbf5b8f).
    QMenu menu(this);
    const ContestSettings settings = m_appController.settings();

    auto* ueberschrift = menu.addAction(QStringLiteral("Angezeigte Antennen"));
    ueberschrift->setEnabled(false);

    const auto haken = [&menu](const QString& text, bool an) {
        QAction* a = menu.addAction(text);
        a->setCheckable(true);
        a->setChecked(an);
        return a;
    };

    QAction* r1 = haken(QStringLiteral("Rotor 1 — %1").arg(settings.rotor1Label), settings.rotor1Enabled);
    QAction* r2 = haken(QStringLiteral("Rotor 2 — %1").arg(settings.rotor2Label), settings.rotor2Enabled);
    QAction* fix = haken(settings.fixedAntennaLabel.trimmed().isEmpty()
                             ? QStringLiteral("Antenne Fix (ohne Rotor)")
                             : QStringLiteral("%1 (ohne Rotor)").arg(settings.fixedAntennaLabel.trimmed()),
                         settings.fixedAntennaEnabled);

    connect(r1, &QAction::toggled, this, [this](bool an) {
        ContestSettings s = m_appController.settings();
        s.rotor1Enabled = an;
        m_appController.setSettings(s);
        applyRotorWidgetSettings();
    });
    connect(r2, &QAction::toggled, this, [this](bool an) {
        ContestSettings s = m_appController.settings();
        s.rotor2Enabled = an;
        m_appController.setSettings(s);
        applyRotorWidgetSettings();
    });
    connect(fix, &QAction::toggled, this, [this](bool an) {
        ContestSettings s = m_appController.settings();
        s.fixedAntennaEnabled = an;
        m_appController.setSettings(s);
        applyRotorWidgetSettings();
    });

    if (settings.fixedAntennaEnabled) {
        menu.addSeparator();
        auto* richtung = menu.addAction(QStringLiteral("Feste Richtung: %1°")
                                            .arg(QString::number(qRound(settings.fixedAntennaBearingDeg))
                                                     .rightJustified(3, QLatin1Char('0'))));
        connect(richtung, &QAction::triggered, this, [this]() {
            ContestSettings s = m_appController.settings();
            bool ok = false;
            const int grad = QInputDialog::getInt(this, QStringLiteral("Antenne Fix"),
                                                  QStringLiteral("Feste Richtung in Grad:"),
                                                  qRound(s.fixedAntennaBearingDeg), 0, 359, 1, &ok);
            if (!ok) {
                return;
            }
            s.fixedAntennaBearingDeg = grad;
            m_appController.setSettings(s);
            applyRotorWidgetSettings();
        });
    }

    menu.addSeparator();
    auto* mehr = menu.addAction(QStringLiteral("Rotoren einrichten…"));
    connect(mehr, &QAction::triggered, this, &MainWindow::openSettingsDialog);

    if (PanelHeaderBar* bar = kopfFuer(QStringLiteral("rotorrow"))) {
        const QSize groesse = menu.sizeHint();
        menu.exec(bar->mapToGlobal(QPoint(bar->width() - groesse.width() - 6, bar->height())));
    } else {
        menu.exec(QCursor::pos());
    }
}

void MainWindow::applyFixedAntennaSettings()
{
    const ContestSettings settings = m_appController.settings();
    if (!settings.fixedAntennaEnabled) {
        if (m_fixedAntennaWidget) {
            m_rotorRow->entfernen(m_fixedAntennaWidget);
            delete m_fixedAntennaWidget;
            m_fixedAntennaWidget = nullptr;
        }
        return;
    }
    const QString label = settings.fixedAntennaLabel.trimmed().isEmpty()
                              ? QStringLiteral("Antenne Fix")
                              : settings.fixedAntennaLabel.trimmed();
    if (!m_fixedAntennaWidget) {
        m_fixedAntennaWidget = new RotorWidget(label, m_rotorRow);
        m_fixedAntennaWidget->setFixedAntenna(true);
        // Hinter den vorhandenen Kompassen, vor dem Stretch am Ende.
        int index = 0;
        if (m_rotor1Widget) {
            ++index;
        }
        if (m_rotor2Widget) {
            ++index;
        }
        m_rotorRow->einfuegen(index, m_fixedAntennaWidget);
        // Der Anzeigestil gilt fuer alle Instrumente gemeinsam, also
        // auch hier -- dieselbe Runde wie bei den drehbaren.
        connect(m_fixedAntennaWidget, &RotorWidget::dialStyleRequested, m_fixedAntennaWidget,
                [this](RotorDialStyle style) {
                    ContestSettings s = m_appController.settings();
                    if (s.rotorDialStyle == style) {
                        return;
                    }
                    s.rotorDialStyle = style;
                    m_appController.setSettings(s);
                    applyRotorWidgetSettings();
                });
    }
    m_fixedAntennaWidget->setBandLabel(label);
    m_fixedAntennaWidget->setAzimuthDeg(settings.fixedAntennaBearingDeg);
    m_fixedAntennaWidget->setDialStyle(settings.rotorDialStyle);
}

// Die Keule der festen Antenne auf der Karte -- Martin, 2026-10-08:
// "bitte auch die keule". Sie steht, also gibt es hier nichts
// nachzufuehren: einmal gesetzt, wenn sich die Einstellungen aendern.
void MainWindow::pushFixedAntennaToMap()
{
    if (!m_mapWidget) {
        return;
    }
    const ContestSettings settings = m_appController.settings();
    m_mapWidget->setFixedAntennaHeading(settings.fixedAntennaEnabled, settings.fixedAntennaBearingDeg,
                                        settings.fixedAntennaLabel.trimmed().isEmpty()
                                            ? QStringLiteral("Antenne Fix")
                                            : settings.fixedAntennaLabel.trimmed());
}

void MainWindow::applyRotorBeamwidths()
{
    // The map's "Öffnungswinkel Rotor N" preference (persisted with the
    // rest of map_preferences) is the one place the beamwidth lives;
    // the dials' cones follow it.
    if (!m_mapWidget) {
        return;
    }
    if (m_rotor1Widget) {
        m_rotor1Widget->setBeamwidthDeg(m_mapWidget->rotor1BeamwidthDeg());
    }
    if (m_rotor2Widget) {
        m_rotor2Widget->setBeamwidthDeg(m_mapWidget->rotor2BeamwidthDeg());
    }
    if (m_fixedAntennaWidget) {
        m_fixedAntennaWidget->setBeamwidthDeg(m_mapWidget->fixedAntennaBeamwidthDeg());
    }
}

void MainWindow::refreshTerrainSectors()
{
    // 144 MHz -- matches AppController's own fixed-band simplification
    // for GeoFilter's terrain hookup (see AppController.cpp's own
    // comment on why: one shared GeoFilter across both bands, and 144
    // MHz is the wider/more conservative first-Fresnel-zone case of the
    // two, so a Clear result here is also Clear at 432 MHz, never the
    // reverse).
    const QVector<LineOfSightClass> sectors = m_appController.terrainDataManager().sectorSweep(144.0);
    if (m_rotor1Widget) {
        m_rotor1Widget->setTerrainSectors(sectors);
    }
    if (m_rotor2Widget) {
        m_rotor2Widget->setTerrainSectors(sectors);
    }
    // Same sweep, same "wash the rim, never a restriction" contract --
    // see MapWidget::setTerrainSectors()'s own doc comment. Direction-
    // only data (a fixed reference distance, per TerrainDataManager::
    // sectorSweep()'s own doc comment), so the one sweep already
    // computed for the rotor compasses applies unchanged here too, no
    // separate computation needed.
    if (m_mapWidget) {
        m_mapWidget->setTerrainSectors(sectors);
        m_mapWidget->setHorizonProfile(horizonProfileForOwnStation());
    }
}

QVector<double> MainWindow::horizonProfileForOwnStation()
{
    const ContestSettings settings = m_appController.settings();
    if (!isValidGridSquare(settings.ownGrid)) {
        return {};
    }
    // The exact position the settings dialog can store (keys written
    // by its "genauer Standort" option) beats the locator's centre:
    // for a hilltop station the skyline from the summit and from the
    // valley floor of the same square are different mountains.
    ContestDatabase& db = m_appController.database();
    double lat = 0.0;
    double lon = 0.0;
    calculateLatLonFromGridSquare(settings.ownGrid, lat, lon);
    if (db.settingValue(QStringLiteral("use_exact_own_location")) == QStringLiteral("1")) {
        bool okLat = false;
        bool okLon = false;
        const double exactLat = db.settingValue(QStringLiteral("own_exact_latitude")).toDouble(&okLat);
        const double exactLon = db.settingValue(QStringLiteral("own_exact_longitude")).toDouble(&okLon);
        if (okLat && okLon && std::fabs(exactLat) <= 90.0 && std::fabs(exactLon) <= 180.0) {
            lat = exactLat;
            lon = exactLon;
        }
    }
    const QString key = QStringLiteral("%1,%2|%3|%4").arg(lat, 0, 'f', 5).arg(lon, 0, 'f', 5)
                            .arg(settings.ownElevationM).arg(settings.antennaHeightM);
    if (key == m_horizonProfileKey) {
        return m_horizonProfile;
    }
    SrtmTileLoader& loader = m_appController.terrainDataManager().tileLoader();
    loader.ensureTileAvailable(lat, lon);
    // Own elevation from the settings when given, else the terrain at
    // the locator's centre; antenna height 10 m unless set.
    const double ground = settings.ownElevationM > 0.0 ? settings.ownElevationM : loader.elevationAt(lat, lon).value_or(0.0);
    const double eye = ground + (settings.antennaHeightM > 0.0 ? settings.antennaHeightM : 10.0);
    m_horizonProfile = computeHorizonProfile(loader, lat, lon, eye);
    m_horizonProfileKey = key;
    return m_horizonProfile;
}

void MainWindow::applyRotorSlot(bool enabled, const QString& label, RotctldClient& client, RotorWidget*& widget, int insertIndex)
{
    if (enabled) {
        if (!widget) {
            widget = new RotorWidget(label, m_rotorRow);
            m_rotorRow->einfuegen(insertIndex, widget);
            // `widget` as the connect() context means both connections
            // auto-disconnect the moment the widget is destroyed below
            // (the disabled-slot path) -- no dangling-pointer risk in
            // the stateChanged lambda's captured `client`/`widget`.
            connect(&client, &RotctldClient::azimuthChanged, widget, &RotorWidget::setAzimuthDeg);
            connect(&client, &RotctldClient::stateChanged, widget, [widget, &client]() {
                widget->setConnected(client.isConnected());
            });
            // Karte/Verbindungen's own "Rotoren" heading spoke (operator,
            // 2026-09-14, replacing the removed "Links" toggle) -- same
            // live signals as the RotorWidget connections just above,
            // fanned out to m_mapWidget too. `widget` as the connect()
            // context (not m_mapWidget) matches this block's own opening
            // comment: these must be torn down together with the
            // RotorWidget on the disabled-slot path below, or a later
            // re-enable would stack a second, redundant pair of
            // connections on top instead of replacing them. `label` is
            // captured by value (this lambda's own copy, not
            // `widget->bandLabel()`, which could be stale mid-toggle)
            // since it is exactly the string this call was just given
            // for the widget itself.
            // Second argument is `true` (this slot HAS a panel), not
            // `client.isConnected()` -- operator, 2026-09-14: "die zeiger
            // der rotoren werden noch nicht auf 0 grad angezeigt". The
            // dial itself (RotorWidget) already draws its needle at
            // whatever m_azimuthDeg holds regardless of live connection
            // (only the RING goes dashed/warn when disconnected, see
            // paintFullCompassDial()) -- the map's own spoke needs the
            // same "always show what the slot is tracking" rule, not a
            // stricter one of its own.
            connect(&client, &RotctldClient::azimuthChanged, widget, [this, &client, label](double az) {
                pushRotorHeadingToMap(client, true, az, label);
            });
            // Die Richtung kommt vom BEDIENFELD, nicht vom Client.
            // Martin, 2026-09-28: "ich habe den rotor-zeiger geändert,
            // aber in der karte war dieser auf null grad." Genau hier
            // ging sie verloren: ohne Draht zum Rotor meldet
            // RotctldClient::azimuthDeg() 0, und jeder Takt der
            // Verbindungsprüfung (stateChanged feuert auch bei jedem
            // erfolglosen Anlauf) schob diese 0 in die Karte -- über
            // die Richtung hinweg, die man gerade von Hand gestellt
            // hatte. Der Zeiger blieb auf 31, der Lichtkegel sprang auf
            // 0. Das Bedienfeld ist die Quelle: es zeigt, was der
            // Steckplatz verfolgt, ob echt gemessen oder von Hand
            // gestellt -- dieselbe Regel, nach der die Nadel gezeichnet
            // wird.
            connect(&client, &RotctldClient::stateChanged, widget, [this, &client, widget, label]() {
                pushRotorHeadingToMap(client, true, widget->azimuthDeg(), label);
            });
            // Mirrors the dial's OWN heading onto the map -- not just a
            // duplicate of the two connections above. This one also
            // fires from RotorWidget::startSimulatedTurn()'s hardware-
            // free animation (setAzimuthDeg() emits azimuthDegChanged()
            // regardless of what drove it, see that signal's own
            // comment), which never touches `client` at all -- without
            // this, a simulated turn moved the dial's own needle but
            // left the map's heading spoke frozen (operator, 2026-09-14:
            // "zeiger sollte sich parallel auch in der karte drehen").
            connect(widget, &RotorWidget::azimuthDegChanged, widget, [this, &client, label](double az) {
                pushRotorHeadingToMap(client, true, az, label);
            });
            // Double-click-to-aim (operator, 2026-09-14, "dies haben wir
            // bei longpath") -- exact same stop-aware plan()+setAzimuth()
            // pair commandRotorForCandidate() already uses for a map/
            // suggestion-panel click, just triggered from inside the
            // dial itself instead of from a candidate row, and with no
            // target-station identity to attach (RotorWidget::
            // setTargetBearing() is NOT called here -- an aimed-but-
            // uncommitted-to-a-callsign heading has no "SP9XYZ · 471 km"
            // caption to show, unlike the candidate-click path).
            // Dasselbe aus der Karte: die Scheiben in der Zahlenspalte
            // (Betreiber am 2026-10-25, Entwurf A) drehen ueber genau
            // diesen Weg, damit es nur EINE Stelle gibt, an der ein
            // Drehbefehl entsteht.
            //
            // Betreiber am 2026-10-28, mit Bild: „die rotorsteuerung
            // sollte auch in KARTE/Verbindungen funktionieren!" Sie
            // ging hier am Bedienfeld VORBEI -- der Klick in die
            // Kartenscheibe sprach direkt den Client an und gab bei
            // getrenntem Rotor still auf. Damit tat derselbe Klick je
            // nach Fenster zweierlei: im Rotorfenster setzte er auch
            // ohne Draht ein ZIEL und liess die Nadel laufen, in der
            // Karte nichts. Jetzt geht er durch RotorWidget::aimAt(),
            // also durch dieselbe Tuer wie ein Klick ins Zifferblatt;
            // das Kommando an die Steuerung entsteht eine Zeile
            // weiter unten aus rotateRequested().
            if (m_mapWidget != nullptr) {
                connect(m_mapWidget, &MapWidget::rotorRotateRequested, widget,
                        [widget, nummer = insertIndex + 1](int rotor, double bearingDeg) {
                            if (rotor != nummer) { return; }
                            widget->aimAt(bearingDeg);
                        });
            }
            connect(widget, &RotorWidget::rotateRequested, widget, [&client](double bearingDeg) {
                if (!client.isConnected()) {
                    return;
                }
                const BeamHeading::Move move = BeamHeading::plan(client.azimuthDeg(), bearingDeg, BeamHeading::Stop::None);
                if (move.reachable) {
                    client.setAzimuth(move.targetDeg);
                }
            });
            // The rotor panel's own ⚙ options popup (RotorWidget::
            // showOptionsPopup()) -- that widget already applies the
            // chosen style to itself. rotorDialStyle is one
            // operator-wide ContestSettings field shared by both rotor
            // compasses (see its own comment) though, so only
            // MainWindow, which sees both live RotorWidget instances,
            // is in a position to persist it and push it to the OTHER
            // one too -- via applyRotorWidgetSettings(), the exact same
            // round trip SettingsDialog's "Rotor-Anzeige" combo already
            // goes through in openSettingsDialog().
            // Die zweite Antenne dieses Rotors, aus seinem eigenen ⚙.
            // Welcher Slot das ist, sagt der Zeiger: die beiden
            // RotorWidget-Instanzen gehören MainWindow, das Widget
            // selbst kennt seine Slotnummer nicht.
            connect(widget, &RotorWidget::secondAntennaRequested, widget,
                    [this, widget](bool enabled, double offsetDeg) {
                ContestSettings settings = m_appController.settings();
                if (widget == m_rotor1Widget) {
                    settings.rotor1SecondAntennaEnabled = enabled;
                    settings.rotor1SecondAntennaOffsetDeg = offsetDeg;
                } else if (widget == m_rotor2Widget) {
                    settings.rotor2SecondAntennaEnabled = enabled;
                    settings.rotor2SecondAntennaOffsetDeg = offsetDeg;
                } else {
                    return;
                }
                m_appController.setSettings(settings);
                // Dieselbe Runde wie beim Anzeigestil darunter: die
                // Karte zeichnet ihre Kegel aus denselben Werten.
                applyRotorWidgetSettings();
            });
            connect(widget, &RotorWidget::dialStyleRequested, widget, [this](RotorDialStyle style) {
                ContestSettings settings = m_appController.settings();
                if (settings.rotorDialStyle == style) {
                    return;
                }
                settings.rotorDialStyle = style;
                m_appController.setSettings(settings);
                applyRotorWidgetSettings();
            });
            // Prime state immediately -- this slot may have been
            // re-enabled while its RotctldClient was already connected
            // (e.g. toggled off and back on without ever disconnecting
            // the underlying rotctld link), so the new widget must not
            // start out claiming "getrennt"/AZ unknown by default.
            widget->setConnected(client.isConnected());
            widget->setAzimuthDeg(client.azimuthDeg());
            pushRotorHeadingToMap(client, true, widget->azimuthDeg(), label);
        } else {
            widget->setBandLabel(label);
            pushRotorHeadingToMap(client, true, widget->azimuthDeg(), label);
        }
    } else if (widget) {
        m_rotorRow->entfernen(widget);
        widget->hide();
        widget->deleteLater();
        widget = nullptr;
        // Slot turned off -- the map must not keep drawing a heading
        // spoke for a rotor that no longer has a panel at all, even if
        // its RotctldClient link happens to stay up underneath.
        // azimuthDeg is unused on this path (MapWidget's own
        // drawHeading() returns immediately when connected is false),
        // so client.azimuthDeg() is just a harmless placeholder here.
        pushRotorHeadingToMap(client, false, client.azimuthDeg(), label);
    }
}

void MainWindow::pushRotorHeadingToMap(RotctldClient& client, bool connected, double azimuthDeg, const QString& label)
{
    if (!m_mapWidget) {
        return;
    }
    // `connected` heißt hier "dieser Steckplatz hat ein Bedienfeld"
    // (siehe die Aufrufstellen) -- ob der Draht zum Rotor wirklich
    // steht, ist eine zweite Frage, und die Karte soll sie ehrlich
    // beantworten statt eine Peilung vorzutäuschen.
    const bool isRotor1 = &client == &m_appController.rotor1Client();
    if (isRotor1) {
        m_mapWidget->setRotor1Heading(connected, azimuthDeg, label);
    } else {
        m_mapWidget->setRotor2Heading(connected, azimuthDeg, label);
    }
    m_mapWidget->setRotorLinkLive(isRotor1 ? 1 : 2, connected && client.isConnected());
}

RotorWidget* MainWindow::rotorWidgetForClient(RotctldClient* client) const
{
    if (client == &m_appController.rotor1Client()) {
        return m_rotor1Widget;
    }
    if (client == &m_appController.rotor2Client()) {
        return m_rotor2Widget;
    }
    return nullptr;
}

void MainWindow::commandRotorForCandidate(const QString& callsign, const QString& grid, qint64 freqHz)
{
    const ContestSettings settings = m_appController.settings();
    if (freqHz <= 0 || !isValidGridSquare(settings.ownGrid) || !isValidGridSquare(grid)) {
        // No known frequency, or no usable geometry -- do not guess
        // which rotor (if any) this candidate belongs to.
        return;
    }
    drehRotorAufBand(callsign, grid, bandLabelForFrequencyHz(freqHz));
}

bool MainWindow::drehRotorAufBand(const QString& callsign, const QString& grid, const QString& band)
{
    const ContestSettings settings = m_appController.settings();
    if (band.isEmpty() || !isValidGridSquare(settings.ownGrid) || !isValidGridSquare(grid)) {
        return false;
    }
    RotctldClient* rotor = m_appController.activeRotorForBand(band);
    if (!rotor || !rotor->isConnected()) {
        return false;
    }

    const double bearingDeg = calculateBearingInDegrees(settings.ownGrid, grid);
    const double distanceKm = calculateDistanceKm(settings.ownGrid, grid);

    // Stop::None: no rotor's actual mechanical end-stop position is
    // configured anywhere in ContestSettings yet -- this is a
    // deliberate placeholder default (the parameter is wired through so
    // stop-awareness only needs a settings field + this call site to
    // change later), not a claim about the real hardware's limits.
    const BeamHeading::Move move = BeamHeading::plan(rotor->azimuthDeg(), bearingDeg, BeamHeading::Stop::None);
    if (move.reachable) {
        rotor->setAzimuth(move.targetDeg);
    }

    if (RotorWidget* widget = rotorWidgetForClient(rotor)) {
        widget->setTargetBearing(bearingDeg, distanceKm, callsign, grid);
    }
    return true;
}

// ── Die eigene CQ-Zone, aus dem eigenen Rufzeichen ───────────────────
//
// Dieselbe Laenderliste, aus der die Zone der Gegenstation kommt
// (handleCallsignLookupRequested). OE5SOS -> OE -> Zone 15.
//
// Null heisst „unbekannt", und dann wird das Feld NICHT vorbelegt:
// eine geratene Zone im Log ist schlimmer als ein leeres Feld, das
// auffaellt.
QStringList MainWindow::panelIdsForTest() const
{
    return m_panelLayoutManager ? m_panelLayoutManager->panelIds() : QStringList();
}

// ── Panels von aussen (2026-11-04, fuer Longpath) ───────────────────

QList<MainWindow::PanelEintrag> MainWindow::panelEintraege()
{
    // Dieselbe Reihenfolge wie im Menue "Fenster > Panels" -- der
    // Betreiber soll in Longpath dieselbe Liste sehen wie hier.
    static const QList<PanelEintrag> eintraege = {
        {QStringLiteral("unifiedlog"), QStringLiteral("Log")},
        {QStringLiteral("rotorrow"), QStringLiteral("Rotoren")},
        {QStringLiteral("map"), QStringLiteral("Karte / Verbindungen")},
        {QStringLiteral("suggestion"), QStringLiteral("Nächstes Ziel")},
        {QStringLiteral("ratemeter"), QStringLiteral("Rate")},
        {QStringLiteral("checkpartial"), QStringLiteral("Check")},
        {QStringLiteral("bandmap"), QStringLiteral("Bandmap")},
        {QStringLiteral("skeds"), QStringLiteral("Skeds")},
        {QStringLiteral("chat"), QStringLiteral("Chat")},
        {QStringLiteral("wasserfall"), QStringLiteral("Wasserfall")},
    };
    return eintraege;
}

void MainWindow::sichereProfilNachVersteckt(const QString& id)
{
    Q_UNUSED(id);
    if (m_layoutProfileManager) { m_layoutProfileManager->saveActiveProfileState(); }
}

void MainWindow::setzePanelSichtbar(const QString& id, bool sichtbar)
{
    if (!m_panelLayoutManager) { return; }
    PanelContainerWidget* panel = m_panelLayoutManager->panel(id);
    if (!panel) { return; }
    // Von aussen gefuehrt gibt es keine feste Ansicht.
    setzeAnsicht(AnsichtWidget::Art::Frei, false);
    if (panel->isVisible() == sichtbar && !(sichtbar && panel->isFloating())) { return; }
    panel->setVisible(sichtbar);
    if (sichtbar) { m_panelLayoutManager->revealPanel(id); }
    if (m_layoutProfileManager) { m_layoutProfileManager->saveActiveProfileState(); }
}

bool MainWindow::istPanelSichtbar(const QString& id) const
{
    if (!m_panelLayoutManager) { return false; }
    const PanelContainerWidget* panel = m_panelLayoutManager->panel(id);
    return panel && panel->isVisible();
}

bool MainWindow::istPanelSchwebend(const QString& id) const
{
    return m_panelLayoutManager && m_panelLayoutManager->isPanelFloating(id);
}

void MainWindow::setzePanelSchwebend(const QString& id, bool schwebend)
{
    if (!m_panelLayoutManager) { return; }
    PanelContainerWidget* panel = m_panelLayoutManager->panel(id);
    if (!panel) { return; }
    if (schwebend) {
        // Die Inhalte muessen dafuer wieder in ihren Panels stecken.
        setzeAnsicht(AnsichtWidget::Art::Frei, false);
        // Aus dem Seitenbereich holen: dort ist es eine Seite, kein
        // Fenster, und setPanelFloating() faende es nicht in der Flaeche.
        takePanelOutOfSideArea(id);
        // Ein ausgeblendetes Panel (✕) kommt ueber den Haken wieder:
        // erst sichtbar, dann schwebend.
        if (!panel->isVisible()) { panel->setVisible(true); }
        // Das ✕ am schwebenden Panel sichert das Profil -- einmal
        // verdrahtet, so oft es will.
        // Qt::UniqueConnection geht nur mit einem Member-Zeiger -- mit
        // einem Lambda lehnt Qt die Verbindung ab (Warnung "unique
        // connections require a pointer to member function"), und das
        // ✕ sicherte seit #74 nie. Gesehen am 2026-11-05 im Longpath-Log.
        connect(panel, &PanelContainerWidget::versteckt,
                this, &MainWindow::sichereProfilNachVersteckt, Qt::UniqueConnection);
        // Wo es ab jetzt liegt, merkt sich der Aufrufer (Longpath), nicht
        // das Layout dieses Programms -- siehe vonAussenGefuehrt().
        panel->setzeVonAussenGefuehrt(true);
        m_panelLayoutManager->setPanelFloating(id, true);
        // Ein nie gezeigtes Hauptfenster hat keine ausgelegte Flaeche:
        // das Panel kaeme mit der Groesse 0x0 daher. Dann die Groesse
        // des Entwurfs, mindestens etwas Greifbares.
        if (panel->width() < 160 || panel->height() < 120) {
            QSize groesse = m_panelLayoutManager->defaultGeometryFor(id).size();
            if (groesse.isEmpty()) { groesse = panel->sizeHint(); }
            panel->resize(groesse.expandedTo(QSize(320, 240)));
        }
        if (!panel->isVisible()) { panel->show(); }
    } else {
        m_panelLayoutManager->setPanelFloating(id, false);
    }
}

QWidget* MainWindow::panelFenster(const QString& id) const
{
    return m_panelLayoutManager ? m_panelLayoutManager->panel(id) : nullptr;
}

QRect MainWindow::defaultGeometryForTest(const QString& id) const
{
    return m_panelLayoutManager ? m_panelLayoutManager->defaultGeometryFor(id) : QRect();
}

QRect MainWindow::compactGeometryForTest(const QString& id) const
{
    return m_panelLayoutManager ? m_panelLayoutManager->compactGeometryFor(id) : QRect();
}

PanelContainerWidget* MainWindow::panelForTest(const QString& id) const
{
    return m_panelLayoutManager ? m_panelLayoutManager->panel(id) : nullptr;
}

int MainWindow::eigeneCqZone() const
{
    const QString ruf = m_appController.settings().ownCallsign.trimmed();
    if (ruf.isEmpty()) {
        return 0;
    }
    const CountryEntry land = m_appController.countryIndex().lookup(ruf);
    return land.isValid() ? land.cqZone : 0;
}

QString MainWindow::currentSentExchangeText() const
{
    const ContestSettings settings = m_appController.settings();
    const ContestDefinition* def = findContestDefinition(settings.activeContestId);
    if (!def) {
        return QString();
    }
    const int serialSent = m_appController.database().nextSerialForContest(
        settings.activeContestId, def->serialScope() == QStringLiteral("band") ? m_currentBand : QString());
    return composeExchange(*def, buildSentExchangeValues(*def, settings, serialSent, m_currentMode,
                                                        eigeneCqZone()));
}

void MainWindow::refreshLogTable()
{
    if (!m_logModel) {
        return;
    }
    m_logModel->setRecords(m_appController.database().qsosForContest(m_appController.settings().activeContestId));
    if (m_logCheckWindow && m_logCheckWindow->isVisible()) {
        refreshLogCheck();
    }
}

void MainWindow::refreshMultiplierAndFeedScores()
{
    const QString contestId = m_appController.settings().activeContestId;
    if (const ContestDefinition* def = findContestDefinition(contestId)) {
        m_appController.multiplierTracker().recompute(contestId, *def);
    }
    m_appController.on4kstFeedModel().refreshWorkedAndScores();
    m_appController.clusterFeedModel().refreshWorkedAndScores();
}

void MainWindow::applyClockSettings()
{
    const ContestSettings settings = m_appController.settings();
    // The definition's schedule gives start and end for any year (see
    // data/ContestSchedule.h); a manually set contest end still wins.
    // Counting towards the next occurrence: once this year's contest
    // is over, next year's is the one the readout should name.
    const ContestDefinition* def = findContestDefinition(settings.activeContestId);
    const ContestSchedule schedule = def ? def->schedule() : ContestSchedule();
    ContestWindow window;
    if (!settings.contestEndUtc.trimmed().isEmpty()) {
        window = effectiveContestWindow(schedule, settings.contestEndUtc, QDateTime::currentDateTimeUtc());
    } else {
        window = schedule.windowUpcoming(QDateTime::currentDateTimeUtc());
    }
    m_utcClockWidget->setContestWindow(window.startUtc, window.endUtc);
    m_utcClockWidget->setCountdownVisible(settings.countdownVisible);
    m_ansichtZeit->setzeContest(def ? def->name() : QString(), window.startUtc, window.endUtc,
                                settings.countdownVisible);
}

void MainWindow::refreshMapWidget()
{
    if (!m_mapWidget) {
        return;
    }
    const ContestSettings settings = m_appController.settings();
    m_mapWidget->setOwnGrid(settings.ownGrid);
    m_mapWidget->setOwnLabel(settings.ownCallsign);
    // Dasselbe Rufzeichen färbt im Chat die Zeilen, die mich angehen
    // (Martin, 2026-09-28: "was im chat mich betrifft soll in magenta
    // gekennzeichnet werden"). Hier mitgezogen, weil diese Stelle nach
    // jeder Einstellungsänderung läuft -- wer sein Rufzeichen ändert,
    // hat sofort die richtige Hervorhebung.
    if (m_chatPanel) {
        m_chatPanel->setOwnCallsign(settings.ownCallsign);
    }

    QVector<MapWidget::Station> stations;
    QSet<QString> workedCallsigns;

    // Gearbeitete Stationen: jedes geloggte QSO des aktiven Contests,
    // für das ein Ort bekannt ist. Bis 2026-09-22 waren das nur die
    // mit getauschtem Locator (qsosWithGrid filterte das in SQL) -- auf
    // Kurzwelle hat keines einen, und dort ist der Mittelpunkt des
    // Landes die einzige Angabe, die es gibt.
    const QVector<QsoRecord> worked = m_appController.database().qsosForContest(settings.activeContestId);
    for (const QsoRecord& record : worked) {
        if (record.isInvalid) {
            continue; // struck from the log, not a worked station
        }
        bool approximate = false;
        const QString grid = mapGridForCallsign(record.callsign, record.gridSquare, &approximate);
        if (grid.isEmpty()) {
            continue; // kein Ort bekannt -- dann auch kein Punkt
        }
        MapWidget::Station station;
        station.callsign = record.callsign;
        station.grid = grid;
        station.approximate = approximate;
        station.worked = true;
        station.freqHz = record.freqHz.value_or(0);
        // Same QDateTime::fromString(..., Qt::ISODate) round-trip
        // RateMeterWidget/LogTableModel/UnifiedLogWidget's own status
        // line already use for this exact field -- invalid (a malformed
        // or missing timestamp) leaves workedAtUtc invalid too, which
        // MapWidget's aging fade already treats as "don't fade" rather
        // than guessing an age.
        station.workedAtUtc = QDateTime::fromString(record.timestampUtc, Qt::ISODate);
        stations.append(station);
        workedCallsigns.insert(record.callsign.trimmed().toUpper());
    }

    // Spotted-but-unworked candidates: both ChatFeedModels' currently
    // visible rows are, by construction, already the "in range and not
    // worked" survivors of GeoFilter/DupeChecker (see ChatFeedModel::
    // rebuildVisibleRows's hard-exclusion step) -- unless the raw-feed
    // toggle is on, in which case dupes/out-of-range rows are dimmed
    // rather than removed, so DupeRole is still checked explicitly here
    // rather than trusting "visible" alone. Deduplicated by callsign
    // across both feeds (and against the worked set) so a station
    // spotted on both ON4KST and the cluster does not draw twice.
    QSet<QString> spottedCallsigns;
    auto appendSpotted = [&](ChatFeedModel& model) {
        for (int row = 0; row < model.rowCount(); ++row) {
            const bool alreadyWorked = model.data(model.index(row, ChatFeedModel::ColumnCallsign), ChatFeedModel::DupeRole).toBool();
            if (alreadyWorked) {
                continue;
            }
            const SpotCandidate& candidate = model.candidateAt(row);
            const QString key = candidate.callsign.trimmed().toUpper();
            if (key.isEmpty() || workedCallsigns.contains(key) || spottedCallsigns.contains(key)) {
                continue;
            }
            // Eine Systemmeldung ("SERVER") ist keine Station: sie stand
            // am 05.12. als "Offen in Richtung" auf der Karte.
            if (!isStationCallsign(candidate.callsign)) {
                continue;
            }
            bool approximate = false;
            const QString grid = mapGridForCallsign(candidate.callsign, candidate.displayGrid(), &approximate);
            if (grid.isEmpty()) {
                continue;
            }
            spottedCallsigns.insert(key);
            MapWidget::Station station;
            station.callsign = candidate.callsign;
            station.grid = grid;
            station.approximate = approximate;
            station.lookedUp = candidate.grid.isEmpty() && !candidate.knownGrid.isEmpty();
            station.worked = false;
            station.freqHz = candidate.freqHz;
            // Waere das ein neuer Multiplikator? Bei CQ WW also ein
            // neues Land. Die Karte beschriftet damit nur noch das,
            // wofuer man hinsieht (MapWidget::setLabelsOnlyNeeded).
            station.neededMultiplier = m_appController.multiplierTracker().isNeededMultiplier(
                bandLabelForFrequencyHz(candidate.freqHz), grid, candidate.callsign);
            stations.append(station);
        }
    };
    appendSpotted(m_appController.on4kstFeedModel());
    appendSpotted(m_appController.clusterFeedModel());

    m_mapWidget->setStations(stations);
    // The radar's number column shows the same score as the Rate panel.
    const ContestDefinition* def = findContestDefinition(settings.activeContestId);
    const ContestScore score = computeContestScore(m_appController.database().qsosForContest(settings.activeContestId),
                                                  settings.ownGrid, def ? def->bands() : QStringList(),
                                                  def ? def->scoring() : QStringLiteral("distance_km"));
    m_mapWidget->setScoreSummary(score.validQsos, score.points,
                                 !score.odxCall.isEmpty() ? QStringLiteral("%1 %2 km").arg(score.odxCall).arg(score.odxKm) : QString());
    aktualisiereKennzahlen();
}

void MainWindow::refreshSuggestionPanel()
{
    if (!m_suggestionPanel) {
        return;
    }
    // Don't yank the suggestion out from under an in-progress QSO -- see
    // this method's own doc comment in MainWindow.h.
    if (!m_unifiedLog->callsign().isEmpty()) {
        return;
    }

    QVector<NextTargetSuggester::Candidate> candidates;
    auto appendCandidates = [&](ChatFeedModel& model) {
        for (int row = 0; row < model.rowCount(); ++row) {
            // NextTargetSuggester's own doc comment relies on every row
            // handed to it already being hard-filtered (reachable, not
            // yet worked) -- true in the model's default filtered mode,
            // but NOT when the operator's "Roh-Feed" toggle is on
            // (ChatFeedModel::rebuildVisibleRows() then shows every row,
            // dupes/out-of-range included, dimmed rather than removed).
            // Re-check explicitly here via the same DupeRole/InRangeRole
            // roles refreshMapWidget()'s own appendSpotted() above
            // already uses for exactly this reason -- without this, the
            // raw-feed toggle could make the Betriebsassistent draft a
            // message to (and one confirm-click log) an already-worked
            // or out-of-range station.
            const bool alreadyWorked =
                model.data(model.index(row, ChatFeedModel::ColumnCallsign), ChatFeedModel::DupeRole).toBool();
            const bool inRange =
                model.data(model.index(row, ChatFeedModel::ColumnCallsign), ChatFeedModel::InRangeRole).toBool();
            if (alreadyWorked || !inRange) {
                continue;
            }
            // Eine Bake steht im Feed und in der Bandmap -- sie zeigt,
            // wohin das Band offen ist -- aber sie antwortet nicht.
            // Ohne diese Zeile schlug der Assistent "OE5XBM/B" als
            // nächstes Ziel vor und entwarf einen Anruf an sie.
            if (isBeaconCallsign(model.candidateAt(row).callsign)) {
                continue;
            }
            // Und eine Systemmeldung ("SERVER") ist gar keine Station.
            if (!isStationCallsign(model.candidateAt(row).callsign)) {
                continue;
            }
            NextTargetSuggester::Candidate entry;
            entry.candidate = model.candidateAt(row);
            entry.score = model.scoreAt(row);
            entry.geo = model.geoAt(row);
            candidates.append(entry);
        }
    };
    appendCandidates(m_appController.on4kstFeedModel());
    appendCandidates(m_appController.clusterFeedModel());

    const auto suggestion = NextTargetSuggester::suggest(candidates);
    if (!suggestion) {
        m_suggestionPanel->setSuggestion(std::nullopt, std::nullopt, std::nullopt, QString());
        return;
    }

    const QString draft = MessageDrafter::draftDirectedCall(suggestion->candidate.callsign,
                                                              m_appController.settings().ownCallsign,
                                                              currentSentExchangeText());
    const std::optional<double> distanceKm =
        suggestion->geo.distanceKnown ? std::optional<double>(suggestion->geo.distanceKm) : std::nullopt;
    const std::optional<double> bearingDeg =
        suggestion->geo.distanceKnown ? std::optional<double>(suggestion->geo.bearingDeg) : std::nullopt;
    m_suggestionPanel->setSuggestion(suggestion->candidate, distanceKm, bearingDeg, draft);
}

void MainWindow::handleSuggestionSendRequested(const QString& text)
{
    // The one place that actually reaches On4kstClient -- see
    // SuggestionPanel's own class comment for the capability-separation
    // reasoning (the panel itself cannot call this). Shared with
    // UnifiedLogWidget's chat quick-send row (see MainWindow.h's own
    // doc comment on this slot).
    m_appController.on4kstClient().sendChatMessage(text);
}

void MainWindow::handleCqDraftRequested()
{
    const QString draft = MessageDrafter::draftCqCall(m_appController.settings().ownCallsign);
    m_unifiedLog->setChatInputDraft(draft);
}

void MainWindow::handleAwayToggled(bool away)
{
    if (away) {
        m_appController.on4kstClient().sendAway();
    } else {
        m_appController.on4kstClient().sendBack();
    }
}

// Alles, was sich am Chat einstellen lässt, an einer Stelle -- Martin,
// 2026-09-28: "der chat sollte auch optionen haben. wie zb wechsel des
// bandes usw.! alle möglichkeiten sollten dort änderbar sein."
//
// Was ON4KST hergibt, steht im Klassenkommentar von On4kstClient: die
// Räume ("/CHAT 50|144|GHZ|EME|HF"), Abwesend/Zurück ("/AWAY", "/BACK")
// und der CQ-Ruf. Dazu kommt, was dieses Panel selbst kann: das
// Filtern, das sonst nur in der Kopfzeile sichtbar ist.
void MainWindow::showChatOptionsPopup()
{
    if (!m_chatPanel) {
        return;
    }
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    On4kstClient& client = m_appController.on4kstClient();
    const bool angemeldet = client.isLoggedIn();

    // --- Raum ---------------------------------------------------------
    // Der Raum folgt sonst dem Band (syncOn4kstRoomForCurrentBand()).
    // Hier lässt er sich von Hand setzen: wer auf 144 arbeitet, aber im
    // Mikrowellenraum mitlesen will, kann das.
    auto* raumMenu = menu->addMenu(QStringLiteral("Chatraum"));
    // BEWUSST auch im getrennten Zustand anklickbar: der gewählte Raum
    // gilt dann für den nächsten Anlauf, und der wird sofort genommen.
    // Martin, 2026-09-29: "kann nicht anklicken" -- das Menü war an
    // "angemeldet" gekoppelt, und angemeldet war er gerade nicht.
    struct Raum {
        int id;
        const char* name;
    };
    // Die Nummern stehen in derselben Tabelle, aus der auch
    // On4kstClient::kChatIdVhfUhf stammt: 1 = 50/70 MHz, 2 = 144/432,
    // 3 = Mikrowelle, 4 = EME/JT65, 5 = Kurzwelle. Nachgeprüft ist
    // davon nur die 2 -- unser Raum, live bestätigt. Ob eine andere
    // Nummer den erwarteten Raum trifft, zeigt nach dem Wechsel der
    // Chatkopf: dort steht, aus welchem Raum die Zeilen wirklich
    // kommen.
    static const Raum raeume[] = {
        {1, "50 / 70 MHz"}, {2, "144 / 432 MHz"}, {3, "Mikrowelle (ab 1296)"},
        {4, "EME / JT65"},  {5, "Kurzwelle"},
    };
    for (const Raum& raum : raeume) {
        QAction* eintrag = raumMenu->addAction(QString::fromUtf8(raum.name));
        eintrag->setObjectName(QStringLiteral("chatRoom_%1").arg(raum.id));
        eintrag->setCheckable(true);
        eintrag->setChecked(client.currentChatId() == raum.id);
        connect(eintrag, &QAction::triggered, this, [this, raum]() {
            // Der Wechsel ist ein neues Login -- die Verbindung geht
            // dabei kurz weg und kommt mit der neuen Raumnummer wieder.
            m_appController.on4kstClient().switchRoom(raum.id);
            m_currentOn4kstRoom = QString::number(raum.id);
            statusBar()->showMessage(QStringLiteral("ON4KST: melde mich in Raum %1 neu an").arg(raum.id),
                                      4000);
        });
    }
    // Und zurück auf "folgt dem Band" -- das ist der Normalfall.
    QAction* demBandFolgen = raumMenu->addAction(QStringLiteral("dem Band folgen"));
    demBandFolgen->setObjectName(QStringLiteral("chatRoomFollowBand"));
    connect(demBandFolgen, &QAction::triggered, this, [this]() {
        m_currentOn4kstRoom.clear(); // erzwingt den Wechsel beim nächsten Abgleich
        syncOn4kstRoomForCurrentBand();
    });

    QAction* neuVerbinden = menu->addAction(QStringLiteral("Jetzt neu verbinden"));
    neuVerbinden->setObjectName(QStringLiteral("chatReconnectAction"));
    connect(neuVerbinden, &QAction::triggered, this, [this]() {
        m_appController.on4kstClient().reconnectNow();
        statusBar()->showMessage(QStringLiteral("ON4KST: neuer Anmeldeversuch läuft"), 4000);
    });

    menu->addSeparator();

    // --- Anwesenheit --------------------------------------------------
    QAction* abwesend = menu->addAction(QStringLiteral("Als abwesend melden"));
    abwesend->setObjectName(QStringLiteral("chatAwayAction"));
    abwesend->setEnabled(angemeldet);
    connect(abwesend, &QAction::triggered, this, [this]() {
        m_appController.on4kstClient().sendAway();
        statusBar()->showMessage(QStringLiteral("ON4KST: als abwesend gemeldet"), 4000);
    });
    QAction* zurueck = menu->addAction(QStringLiteral("Wieder da"));
    zurueck->setObjectName(QStringLiteral("chatBackAction"));
    zurueck->setEnabled(angemeldet);
    connect(zurueck, &QAction::triggered, this, [this]() {
        m_appController.on4kstClient().sendBack();
        statusBar()->showMessage(QStringLiteral("ON4KST: wieder da"), 4000);
    });

    menu->addSeparator();

    // --- CQ -----------------------------------------------------------
    QAction* cq = menu->addAction(QStringLiteral("CQ rufen"));
    cq->setObjectName(QStringLiteral("chatCqAction"));
    cq->setEnabled(angemeldet);
    connect(cq, &QAction::triggered, this, &MainWindow::handleCqDraftRequested);

    menu->addSeparator();

    // --- Was das Panel selbst kann -------------------------------------
    QAction* alle = menu->addAction(QStringLiteral("Alle Zeilen zeigen (auch unerreichbare)"));
    alle->setObjectName(QStringLiteral("chatShowAllAction"));
    alle->setCheckable(true);
    alle->setChecked(m_chatPanel->showsAll());
    // Das Filtern ist gewollt (Martin, 2026-09-28: "alles was mich nicht
    // erreicht ... möchte ich gefiltert haben um nicht 1000 unnötige
    // chat zu sehen"). Dieser Schalter ist für den Fall, dass man doch
    // einmal nachsehen will, was weggefiltert wurde.
    connect(alle, &QAction::triggered, this, [this](bool checked) { m_chatPanel->setShowAll(checked); });

    QAction* reichweite = menu->addAction(QStringLiteral("Reichweite ändern…"));
    reichweite->setObjectName(QStringLiteral("chatRadiusAction"));
    // Die Reichweite ist DAS Kriterium des Filters -- sie gehört
    // erreichbar, wo gefiltert wird, nicht nur in den Einstellungen.
    connect(reichweite, &QAction::triggered, this, &MainWindow::openSettingsDialog);

    menu->exec(QCursor::pos());
}

// Wurde das Panel über dem Seitenbereich losgelassen? Dann fällt es
// hinein. Der Titel kommt aus dem Menü-Eintrag desselben Panels, damit
// in der Leiste dasselbe Kürzel steht wie überall sonst.
void MainWindow::dropPanelIfOverSideArea(const QString& id, const QPoint& globalPos)
{
    if (!m_sideArea || id == QStringLiteral("sidearea")) {
        return;
    }
    PanelContainerWidget* bereichPanel = m_panelLayoutManager->panel(QStringLiteral("sidearea"));
    if (!bereichPanel || bereichPanel->isHidden()) {
        return; // ein versteckter Bereich fängt nichts auf
    }
    const QRect bereichAufDemSchirm(bereichPanel->mapToGlobal(QPoint(0, 0)), bereichPanel->size());
    if (!bereichAufDemSchirm.contains(globalPos)) {
        return;
    }
    PanelContainerWidget* panel = m_panelLayoutManager->panel(id);
    if (!panel || m_sideArea->hasPage(id)) {
        return;
    }
    putPanelIntoSideArea(id, panel->title().isEmpty() ? id : panel->title());
}

// Der Seitenbereich überlebt den Neustart. Ohne das lag nach jedem
// Start wieder alles auf der Fläche, und man müsste Chat, Skeds und
// Karte jedes Mal von Hand hineinlegen -- genau die Handgriffe, die
// der Bereich einem abnehmen soll.
void MainWindow::saveSideAreaState()
{
    if (!m_sideArea || m_restoringSideArea) {
        return;
    }
    auto& db = m_appController.database();
    db.setSettingValue(QStringLiteral("panel.sidearea.pages"), m_sideArea->pageIds().join(QLatin1Char(',')));
    db.setSettingValue(QStringLiteral("panel.sidearea.active"), m_sideArea->activeId());
    db.setSettingValue(QStringLiteral("panel.sidearea.collapsed"),
                       m_sideArea->isCollapsed() ? QStringLiteral("1") : QStringLiteral("0"));
}

void MainWindow::restoreSideAreaState()
{
    if (!m_sideArea) {
        return;
    }
    auto& db = m_appController.database();
    const QString raw = db.settingValue(QStringLiteral("panel.sidearea.pages"));
    if (raw.isEmpty()) {
        syncSideAreaVisibility();
        return;
    }
    // Während des Wiederherstellens nicht zurückschreiben: addPage()
    // setzt jede Seite kurz aktiv, das würde die gespeicherte aktive
    // Seite unterwegs überschreiben.
    m_restoringSideArea = true;
    for (const QString& id : raw.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        PanelContainerWidget* panel = m_panelLayoutManager->panel(id);
        if (!panel) {
            continue; // eine Kennung, die es nicht mehr gibt, wird still übergangen
        }
        putPanelIntoSideArea(id, panel->title().isEmpty() ? id : panel->title());
    }
    const QString active = db.settingValue(QStringLiteral("panel.sidearea.active"));
    if (!active.isEmpty() && m_sideArea->hasPage(active)) {
        m_sideArea->setActive(active);
    }
    if (db.settingValue(QStringLiteral("panel.sidearea.collapsed")) == QStringLiteral("1")) {
        m_sideArea->setCollapsed(true);
    }
    m_restoringSideArea = false;
    syncSideAreaVisibility();
}

// Der Seitenbereich erscheint, wenn etwas drin ist -- und nur dann.
//
// Bis 2026-10-24 stand er immer da, auch leer, und deckte an seinem
// Vorgabeplatz 340 x 501 Bildpunkte der Karte zu. Ein leerer Behaelter,
// der das groesste Fenster verdeckt: genau der Fall, bei dem man
// hinsieht und die eigenen QSOs nicht findet.
//
// Ueber das Menue (Fenster > Panels > Seitenbereich) laesst er sich
// weiterhin von Hand einschalten; dieser Abgleich laeuft nur dort, wo
// sich sein INHALT aendert.
void MainWindow::syncSideAreaVisibility()
{
    PanelContainerWidget* behaelter = m_panelLayoutManager
        ? m_panelLayoutManager->panel(QStringLiteral("sidearea"))
        : nullptr;
    if (!behaelter || !m_sideArea) {
        return;
    }
    const bool hatSeiten = !m_sideArea->pageIds().isEmpty();
    if (behaelter->isHidden() != hatSeiten) {
        return; // steht schon richtig
    }
    behaelter->setVisible(hatSeiten);
}

// Ein Panel in den Seitenbereich legen: es verlässt die Fläche und
// wird eine Seite im Bereich. Der Behälter wandert mit -- samt Kopfzeile,
// Schloss und ⚙, damit dort dieselben Handgriffe gelten wie draußen.
void MainWindow::putPanelIntoSideArea(const QString& id, const QString& title)
{
    if (!m_sideArea || id == QStringLiteral("sidearea")) {
        return; // der Bereich kann nicht in sich selbst
    }
    PanelContainerWidget* panel = m_panelLayoutManager->panel(id);
    if (!panel || m_sideArea->hasPage(id)) {
        return;
    }
    // Ein abgelöstes Panel erst wieder andocken -- sonst zöge man ein
    // Fenster in eine Seite, und der Rückweg wäre unklar.
    if (panel->isFloating()) {
        m_panelLayoutManager->setPanelFloating(id, false);
    }
    m_sideAreaHomeGeometry.insert(id, panel->geometry());
    m_sideArea->addPage(id, title, panel);
    syncSideAreaVisibility();
    // Der Bereich selbst soll sichtbar sein, sonst legt man etwas in
    // ein verstecktes Panel.
    m_panelLayoutManager->revealPanel(QStringLiteral("sidearea"));
    saveSideAreaState();
    statusBar()->showMessage(QStringLiteral("%1 liegt jetzt im Seitenbereich").arg(title), 4000);
}

// Herausziehen: das Panel verlässt den Bereich und legt sich dorthin,
// wo der Zeiger losgelassen wurde. Martin, 2026-09-28: "die widgets
// sollte man aber auch wieder per drag and drop rausziehen können, in
// dem fall nach rechts." Innerhalb des Bereichs losgelassen heißt
// "doch nicht" -- sonst risse ein Rutscher beim Umschalten das Panel
// heraus.
void MainWindow::dragPanelOutOfSideArea(const QString& id, const QPoint& globalPos)
{
    if (!m_sideArea || !m_sideArea->hasPage(id)) {
        return;
    }
    PanelContainerWidget* bereichPanel = m_panelLayoutManager->panel(QStringLiteral("sidearea"));
    if (bereichPanel) {
        const QRect bereichAufDemSchirm(bereichPanel->mapToGlobal(QPoint(0, 0)), bereichPanel->size());
        if (bereichAufDemSchirm.contains(globalPos)) {
            return;
        }
    }
    const QSize vorherigeGroesse = m_sideAreaHomeGeometry.value(id).size();
    takePanelOutOfSideArea(id);
    PanelContainerWidget* panel = m_panelLayoutManager->panel(id);
    if (!panel) {
        return;
    }
    // Der Griff sitzt links oben am Panelkopf, dort wo man es auch
    // wieder anfassen würde -- ein paar Pixel neben dem Zeiger, nicht
    // mittig darunter, sonst verdeckt der Mauszeiger die Kopfzeile.
    QWidget* flaeche = m_panelLayoutManager->canvas();
    if (!flaeche) {
        return;
    }
    const QPoint aufDerFlaeche = flaeche->mapFromGlobal(globalPos) - QPoint(20, 10);
    const QSize groesse = vorherigeGroesse.isValid() && !vorherigeGroesse.isEmpty() ? vorherigeGroesse
                                                                                     : panel->size();
    // Ein GESPERRTES Panel weist trySetGeometry() ab -- und Martins
    // Panels sind gesperrt. Live gefunden: Skeds kam aus der Leiste,
    // legte sich aber an seinen alten Platz links oben statt dorthin,
    // wo losgelassen wurde. Wer ein Panel eigenhändig herauszieht,
    // verschiebt es absichtlich; das Schloss schützt vor Versehen, und
    // ein Zug quer über den Schirm ist keines. Es bleibt gesperrt --
    // nur dieser eine Handgriff geht durch.
    const bool warGesperrt = panel->isLocked();
    if (warGesperrt) {
        panel->setLocked(false);
    }
    // Auf der Fläche halten. Sonst hinge ein breites Panel, ganz rechts
    // abgelegt, zur Hälfte draußen -- die Klemme, die der
    // Layout-Manager sonst besorgt, greift bei einem gesperrten Panel
    // nicht.
    const QPoint gehalten(std::clamp(aufDerFlaeche.x(), 0, std::max(0, flaeche->width() - groesse.width())),
                          std::clamp(aufDerFlaeche.y(), 0, std::max(0, flaeche->height() - groesse.height())));
    panel->trySetGeometry(QRect(gehalten, groesse));
    if (warGesperrt) {
        panel->setLocked(true);
    }
    m_panelLayoutManager->revealPanel(id);
    statusBar()->showMessage(QStringLiteral("%1 liegt wieder auf der Fläche")
                                 .arg(panel->title().isEmpty() ? id : panel->title()),
                             4000);
}

// Und zurück auf die Fläche, an die Stelle, von der es kam.
// Prüfnaht: ein Panel so in den Seitenbereich legen, wie es der Menüpunkt
// tut -- mit seinem eigenen Titel.
void MainWindow::putPanelIntoSideAreaForTest(const QString& id)
{
    if (PanelContainerWidget* p = m_panelLayoutManager->panel(id)) {
        putPanelIntoSideArea(id, p->title());
    }
}

void MainWindow::takePanelOutOfSideArea(const QString& id)
{
    if (!m_sideArea || !m_sideArea->hasPage(id)) {
        return;
    }
    QWidget* content = m_sideArea->takePage(id);
    auto* panel = qobject_cast<PanelContainerWidget*>(content);
    if (!panel) {
        return;
    }
    panel->setParent(m_panelLayoutManager->canvas());
    const QRect zuhause = m_sideAreaHomeGeometry.value(id);
    if (zuhause.isValid()) {
        panel->trySetGeometry(zuhause);
    }
    panel->show();
    panel->raise();
    m_sideAreaHomeGeometry.remove(id);
    saveSideAreaState();
    syncSideAreaVisibility();
}

// Was im Chatkopf über dem Raum steht: der angeforderte Raum und --
// wenn er davon abweicht oder noch nichts angekommen ist -- der, den
// der Server tatsächlich liefert. Zwei Angaben, weil genau die
// Differenz die Frage beantwortet, ob ein Wechsel gewirkt hat.
QString MainWindow::on4kstRoomStatusText() const
{
    if (!m_appController.on4kstClient().isLoggedIn()) {
        return QStringLiteral("ON4KST: getrennt");
    }
    const QString gewuenscht = m_currentOn4kstRoom.isEmpty() ? QStringLiteral("(dem Band folgend)")
                                                              : m_currentOn4kstRoom;
    if (m_observedOn4kstRoom < 0) {
        return QStringLiteral("ON4KST: Raum %1 angefordert, noch keine Zeile empfangen").arg(gewuenscht);
    }
    return QStringLiteral("ON4KST: Raum %1 angefordert, Zeilen kommen aus Raum %2")
        .arg(gewuenscht, QString::number(m_observedOn4kstRoom));
}

// Welcher ON4KST-Raum zu einem Band gehört -- als chat_id, denn nur
// die setzt einen Raum wirklich (siehe On4kstClient::switchRoom).
// 0 heißt "kein Raum bekannt", dann bleibt alles beim Alten.
int MainWindow::on4kstRoomValueForBand(const QString& band)
{
    if (band == QStringLiteral("1296") || band == QStringLiteral("2320")
        || band == QStringLiteral("5760") || band == QStringLiteral("10368")) {
        return 3; // Mikrowelle
    }
    if (band == QStringLiteral("144") || band == QStringLiteral("432")) {
        return On4kstClient::kChatIdVhfUhf; // 2 -- live bestätigt
    }
    if (band == QStringLiteral("50") || band == QStringLiteral("70")) {
        return 1;
    }
    return 0;
}

void MainWindow::syncOn4kstRoomForCurrentBand()
{
    if (!m_appController.on4kstClient().isLoggedIn()) {
        return;
    }
    const int zielRaum = on4kstRoomValueForBand(m_currentBand);
    // 0 heißt: für dieses Band ist kein Raum bekannt -- dann bleibt
    // alles, wie es ist, statt blind irgendwohin zu wechseln.
    if (zielRaum <= 0 || zielRaum == m_appController.on4kstClient().currentChatId()) {
        return;
    }
    m_appController.on4kstClient().switchRoom(zielRaum);
    m_currentOn4kstRoom = QString::number(zielRaum);
}

void MainWindow::zeigeZustand(QLabel* anzeige, FussZustand zustand, const QString& text)
{
    anzeige->setText(text);
    auto* zeile = dynamic_cast<NachgebendeZeile*>(anzeige);
    if (!m_fussWieEntwurf) {
        if (zeile != nullptr) {
            zeile->setzePunkt(QColor());
        }
        anzeige->setStyleSheet(Style::badgeStyle(zustand == FussZustand::Gut));
        return;
    }
    const bool warnung = zustand == FussZustand::Warnung;
    anzeige->setStyleSheet(
        QStringLiteral("color: %1;").arg(warnung ? Style::kAmberText() : Style::kTextSecondary()));
    if (zeile != nullptr) {
        const QString farbe = warnung                      ? Style::kAmberText()
                              : zustand == FussZustand::Gut ? Style::kGreenText()
                                                           : Style::kTextInactive();
        // 20 Punkte zwischen zwei Angaben, 12 bis zum Rand; sechs davon
        // gibt die Leiste selbst, am Rand zwei.
        zeile->setzePunkt(QColor(farbe), anzeige == m_rigctldStatusLabel ? 10 : 14);
    }
}

void MainWindow::aktualisiereCatAnzeige()
{
    if (m_rigctldStatusLabel == nullptr) {
        return;
    }
    const RigctldClient& rig = m_appController.rigctldClient();
    const bool ok = rig.state() == RigctldClient::State::Connected;
    QString text;
    if (m_fussWieEntwurf) {
        // Band und Betriebsart stehen in den Ansichten oben; hier zaehlt,
        // was das Geraet gerade tut.
        text = QStringLiteral("CAT");
        if (!ok) {
            text += QLatin1Char(' ') + rigctldStateText(rig.state());
        } else if (rig.frequencyHz() > 0) {
            text += QLatin1Char(' ')
                + QString::number(m_transverter.rfFrequencyHz(rig.frequencyHz()) / 1.0e6, 'f', 3);
        }
    } else {
        text = QStringLiteral("CAT: %1").arg(rigctldStateText(rig.state()));
        // Band's one remaining surface now that it has no dedicated entry-
        // row control (see the class comment in MainWindow.h and this
        // task's report) -- appended to the CAT badge, matching the
        // approved mockup's own "CAT · 144 SSB" status-bar pill.
        if (!m_currentBand.isEmpty()) {
            text += QStringLiteral(" · %1 %2").arg(m_currentBand, m_currentMode);
        }
    }
    // Der Transverter sitzt seit 2026-09-23 im ⚙-Menü und damit außer
    // Sicht. Ist er an, deutet er jede Frequenz um -- das muss hier
    // stehen, sonst merkt es niemand.
    if (m_transverter.active()) {
        text += QStringLiteral(" · TRV");
    }
    zeigeZustand(m_rigctldStatusLabel, ok ? FussZustand::Gut : FussZustand::Aus, text);
}

void MainWindow::aktualisiereOn4kstAnzeige()
{
    if (m_on4kstStatusLabel == nullptr) {
        return;
    }
    const bool angemeldet = m_appController.on4kstClient().isLoggedIn();
    QString wort;
    if (angemeldet) {
        wort = QStringLiteral("verbunden");
    } else if (m_appController.on4kstClient().isConnected()) {
        wort = QStringLiteral("anmelden...");
    } else {
        wort = QStringLiteral("getrennt");
    }
    QString text = QStringLiteral("ON4KST: %1").arg(wort);
    if (m_fussWieEntwurf) {
        // Verbunden sagt der Punkt allein, wie im Entwurf.
        text = angemeldet ? QStringLiteral("ON4KST") : QStringLiteral("ON4KST %1").arg(wort);
    }
    zeigeZustand(m_on4kstStatusLabel, angemeldet ? FussZustand::Gut : FussZustand::Aus, text);
}

void MainWindow::aktualisiereRotorAnzeige()
{
    if (m_rotorStatusLabel == nullptr) {
        return;
    }
    const ContestSettings settings = m_appController.settings();
    int an = 0;
    int verbunden = 0;
    if (settings.rotor1Enabled) {
        ++an;
        verbunden += m_appController.rotor1Client().isConnected() ? 1 : 0;
    }
    if (settings.rotor2Enabled) {
        ++an;
        verbunden += m_appController.rotor2Client().isConnected() ? 1 : 0;
    }
    // Ohne eingerichteten Rotor gibt es nichts zu melden.
    m_rotorStatusLabel->setVisible(m_fussWieEntwurf && an > 0);
    if (!m_fussWieEntwurf || an == 0) {
        return;
    }
    QString text = QStringLiteral("Rotor");
    if (verbunden == 0) {
        text += QStringLiteral(" getrennt");
    } else if (verbunden < an) {
        text += QStringLiteral(" %1/%2").arg(verbunden).arg(an);
    }
    zeigeZustand(m_rotorStatusLabel, verbunden == an ? FussZustand::Gut : FussZustand::Aus, text);
}

void MainWindow::aktualisiereSicherungsAnzeige()
{
    if (m_backupStatusLabel == nullptr) {
        return;
    }
    const FussZustand zustand = m_sicherungFehler ? FussZustand::Warnung
        : m_gesichertUm.isEmpty()                 ? FussZustand::Aus
                                                  : FussZustand::Gut;
    const QString zeit = m_gesichertUm.isEmpty() ? Style::unknownDash() : m_gesichertUm;
    if (m_sicherungFehler) {
        zeigeZustand(m_backupStatusLabel, zustand, QStringLiteral("Sicherung: Fehler"));
        return;
    }
    if (!m_fussWieEntwurf) {
        zeigeZustand(m_backupStatusLabel, zustand, QStringLiteral("Gesichert: %1").arg(zeit));
        return;
    }
    QString text = QStringLiteral("Gesichert %1").arg(zeit);
    const LogBackup* backup = m_appController.logBackup();
    const QString zweiter = backup ? backup->mirrorDirectory() : QString();
    FussZustand gezeigt = zustand;
    if (!zweiter.isEmpty() && !m_gesichertUm.isEmpty()) {
        const QString ort = zweiter.startsWith(QStringLiteral("/Volumes/")) ? QStringLiteral("Stick")
                                                                           : QStringLiteral("2. Ordner");
        if (m_zweiterOrtFehlt) {
            text += QStringLiteral(" · %1 fehlt").arg(ort);
            gezeigt = FussZustand::Warnung;
        } else {
            text += QStringLiteral(" · %1").arg(ort);
        }
    }
    zeigeZustand(m_backupStatusLabel, gezeigt, text);
}

void MainWindow::stelleFusszeileEin()
{
    if (m_fussFeder == nullptr) {
        return;
    }
    auto* leiste = static_cast<Fusszeile*>(statusBar());
    // Beide Zeilen muessen gleich hoch sein, sonst rechnet die freie
    // Anordnung beim Zurueckkommen mit einer anderen Flaeche und die
    // schwebenden Fenster verschieben sich.
    if (m_ansicht != nullptr && !m_fussWieEntwurf) {
        for (QWidget* w : leiste->findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) {
            w->ensurePolished();
        }
        m_freieFussHoehe = leiste->sizeHint().height();
    }
    m_fussWieEntwurf = m_ansicht != nullptr;
    // Bleibt auch in der freien Anordnung als Untergrenze: beim Umstecken
    // der Felder waere die Zeile sonst fuer einen Moment niedriger.
    leiste->setMinimumHeight(m_freieFussHoehe);

    const QList<QWidget*> reihe = m_fussWieEntwurf
        ? QList<QWidget*>{m_rigctldStatusLabel, m_rotorStatusLabel, m_on4kstStatusLabel,
                          m_backupStatusLabel, m_fussFeder, m_versionLabel, m_audioRecordButton,
                          m_audioRecordTimeLabel, m_modeToggleButton, m_clusterStatusLabel,
                          m_gridRadiusLabel, m_weatherStatusLabel}
        : QList<QWidget*>{m_versionLabel, m_rigctldStatusLabel, m_on4kstStatusLabel,
                          m_clusterStatusLabel, m_backupStatusLabel, m_gridRadiusLabel,
                          m_weatherStatusLabel, m_audioRecordButton, m_audioRecordTimeLabel,
                          m_modeToggleButton, m_rotorStatusLabel, m_fussFeder};
    for (QWidget* w : reihe) {
        if (w->parentWidget() == leiste) {
            leiste->removeWidget(w);
        }
    }
    for (QWidget* w : reihe) {
        leiste->addPermanentWidget(w, w == m_fussFeder ? 1 : 0);
        w->show();
    }
    const QList<QWidget*> weg = m_fussWieEntwurf
        ? QList<QWidget*>{m_clusterStatusLabel, m_gridRadiusLabel, m_weatherStatusLabel}
        : QList<QWidget*>{m_rotorStatusLabel, m_fussFeder};
    for (QWidget* w : weg) {
        w->hide();
    }

    // Im Entwurf liegt die Zeile flach auf dem Fenstergrund; die freie
    // Anordnung behaelt die Platte aus dem Stil.
    leiste->setStyleSheet(
        m_fussWieEntwurf ? QStringLiteral("QStatusBar { background: %1; border-top: 1px solid %2; }")
                               .arg(Style::kAppBg(), Style::kBorder())
                         : QString());

    const QFont schrift = m_fussWieEntwurf ? Style::monoFont(font(), 12) : QFont();
    for (QLabel* anzeige : {m_rigctldStatusLabel, m_rotorStatusLabel, m_on4kstStatusLabel,
                            m_backupStatusLabel}) {
        anzeige->setFont(schrift);
    }
    // Die Betriebsart in Messing, wie im Entwurf.
    m_modeToggleButton->setStyleSheet(
        m_fussWieEntwurf
            ? QStringLiteral("QPushButton { background: %1; border: 1px solid %2; color: %3; }")
                  .arg(Style::kAmberBg(), Style::kAmberBorder(), Style::kAmberText())
            : QString());

    // Wird es eng: in der freien Anordnung geben erst Wetter und Locator
    // nach, dann faellt "verbunden"/"getrennt" an allen Kapseln zugleich
    // weg (die Farbe sagt es), zuletzt der Wortlaut am Mitschnitt-Knopf.
    // Fassung, Zeit, Schalter und Betriebsart bleiben.
    const auto nach = [](QWidget* w) { return dynamic_cast<Nachgebend*>(w); };
    if (m_fussWieEntwurf) {
        leiste->setzeNachgebeFolge(
            {{nach(m_rigctldStatusLabel), nach(m_rotorStatusLabel), nach(m_on4kstStatusLabel)},
             {nach(m_backupStatusLabel)},
             {nach(m_audioRecordButton)},
             {nach(m_audioRecordButton)}});
    } else {
        leiste->setzeNachgebeFolge(
            {{nach(m_weatherStatusLabel)},
             {nach(m_gridRadiusLabel)},
             {nach(m_weatherStatusLabel)},
             {nach(m_gridRadiusLabel)},
             {nach(m_on4kstStatusLabel), nach(m_clusterStatusLabel), nach(m_rigctldStatusLabel)},
             {nach(m_audioRecordButton)},
             {nach(m_audioRecordButton)}});
    }

    aktualisiereCatAnzeige();
    aktualisiereOn4kstAnzeige();
    aktualisiereRotorAnzeige();
    aktualisiereSicherungsAnzeige();
}

void MainWindow::updateStatusBar()
{
    const ContestSettings settings = m_appController.settings();
    aktualisiereRuhetext();

    aktualisiereCatAnzeige();
    aktualisiereOn4kstAnzeige();
    aktualisiereRotorAnzeige();

    setStatusBadge(m_clusterStatusLabel, m_appController.dxClusterClient().isConnected(),
                    QStringLiteral("Cluster: %1")
                        .arg(m_appController.dxClusterClient().isConnected() ? QStringLiteral("verbunden") : QStringLiteral("getrennt")));

    // Unknown is a dash, not a zero/placeholder hyphen -- HAUSSTIL
    // rule 7. No own grid configured yet is genuinely unknown, not
    // "grid zero".
    m_gridRadiusLabel->setText(QStringLiteral("Grid %1 | Radius %2 km")
                                    .arg(settings.ownGrid.isEmpty() ? Style::unknownDash() : settings.ownGrid)
                                    .arg(settings.radiusKm, 0, 'f', 0));

    m_modeToggleButton->setText(operatingModeButtonText(settings.operatingMode));

    // Keeps the Log panel's own DXLog-style status line (ui/
    // UnifiedLogWidget.h's setOperatingMode()) and its ⚙ view-mode
    // choice in sync with ContestSettings on every path that reaches
    // this already-central refresh point -- toggleOperatingMode(),
    // openSettingsDialog(), a fresh QSO logged, and startup. Both
    // setters are cheap/idempotent when nothing actually changed (see
    // their own doc comments), so calling them unconditionally here
    // needs no dirty-check.
    m_unifiedLog->setOperatingMode(settings.operatingMode);
    // VOR setViewMode(): dort wird die Spalte ein- bzw. ausgeblendet,
    // und setRunningNumberVisible() ruft setViewMode() ohnehin selbst.
    m_unifiedLog->setRunningNumberVisible(settings.logShowRunningNumber);
    m_unifiedLog->setViewMode(settings.logViewMode);
    m_unifiedLog->setEntryRowPosition(settings.logEntryRowPosition);
}

// ── Fassungspruefung beim Start ──────────────────────────────────────
//
// Betreiber, 2026-11-03: „grundsaetzlich sollten alle versionen einen
// automatischen updater haben!"
//
// Der Updater selbst (app/SelfUpdater.h) ist seit 2026-09-21 fertig --
// Release holen, Paket pruefen, tauschen, neu starten. Er lag aber
// allein hinter Hilfe › Auf neueste Version aktualisieren, und was
// hinter einem Menueeintrag liegt, fragt nie von selbst. Dasselbe
// Muster hat bei Longpath Wochen gekostet: auf dem Mac mini stand
// 0.6.5, waehrend draussen laengst mehr lag.
//
// Drei Zustaende, und jeder steht sichtbar neben der Fassung in der
// Statuszeile -- auch „aktuell", denn sonst heisst „nichts gesehen"
// zweierlei: alles aktuell ODER gar nicht nachgesehen.
//
//   Pruefung aus   der Haken in den Einstellungen ist weg.
//   Eigenbau       dieses Programm laeuft nicht aus einem Paket, das
//                  sich selbst ersetzen kann (Entwicklungsbau). Der
//                  Grund steht im Tooltip.
//   aktuell / 0.x.y verfuegbar   nachgesehen, und das ist das Ergebnis.
//
// Was hier NICHT passiert: ein Dialog geht von selbst auf. Im Contest
// gehoert der Vordergrund dem Log -- ein Fenster, das beim Start ueber
// die Eingabezeile springt, kostet QSOs und im schlimmsten Fall die
// erste getippte Zeile. Wer die neue Fassung will, klickt auf die
// Anzeige; dann kommt der gewohnte UpdateDialog.
void MainWindow::starteFassungspruefung()
{
    if (!m_appController.settings().updateCheckOnStartup) {
        zeigeFassungsstand(QStringLiteral("Prüfung aus"), false,
                           QStringLiteral("Beim Start wird nicht auf eine neue Fassung geprüft "
                                          "(Einstellungen › Fassung)."));
        return;
    }

    const UpdateTarget ziel = UpdateTarget::detect();
    if (!ziel.usable()) {
        // Kein Paket, das sich selbst ersetzen kann -- und ohne
        // Paketendung gibt es im Release auch nichts zu vergleichen.
        // Das ist keine Stoerung, sondern der Normalfall waehrend der
        // Entwicklung; es muss nur dastehen, damit niemand die
        // ausbleibende Meldung fuer „alles aktuell" nimmt.
        zeigeFassungsstand(QStringLiteral("Eigenbau"), false,
                           ziel.reason.isEmpty()
                               ? QStringLiteral("Diese Fassung kann sich nicht selbst erneuern.")
                               : QStringLiteral("Keine Prüfung: %1.").arg(ziel.reason));
        return;
    }

    // Schon JETZT etwas hinschreiben, nicht erst in fuenf Sekunden:
    // sonst steht dort bis zur Antwort die nackte Fassungsnummer, und
    // die ist von „nachgesehen, alles aktuell" nicht zu unterscheiden.
    // (Die Windows-CI hat genau das am 2026-11-04 gezeigt: dort ist
    // das Ziel brauchbar, die Abfrage laeuft also wirklich an -- und
    // bis sie antwortet, stand da nichts.)
    zeigeFassungsstand(QStringLiteral("prüfe …"), false,
                       QStringLiteral("Es wird nachgesehen, ob auf GitHub eine neuere Fassung liegt."));

    // Fuenf Sekunden, nicht null: der Start soll nicht auf das Netz
    // warten (die Eingabezeile gehoert dem Bediener ab der ersten
    // Sekunde), aber man soll auch nicht weggehen muessen, bis die
    // Antwort kommt.
    QTimer::singleShot(5000, this, [this, ziel] {
        auto* pruefer = new SelfUpdater(this);
        pruefer->setRepository(QStringLiteral("oe5sos/Contestprogramm"));
        pruefer->setCurrentVersion(QVersionNumber::fromString(QStringLiteral(CONTESTPROGRAMM_VERSION)));
        pruefer->setTarget(ziel);
        connect(pruefer, &SelfUpdater::updateAvailable, this,
                [this, pruefer](const ReleaseInfo& release) {
            pruefer->deleteLater();
            zeigeFassungsstand(QStringLiteral("%1 verfügbar").arg(release.version.toString()), true,
                               QStringLiteral("Auf GitHub liegt %1. Klicken öffnet den Updater.")
                                   .arg(release.tag.isEmpty() ? release.version.toString() : release.tag));
        });
        connect(pruefer, &SelfUpdater::upToDate, this,
                [this, pruefer](const QVersionNumber& current) {
            pruefer->deleteLater();
            zeigeFassungsstand(QStringLiteral("aktuell"), false,
                               QStringLiteral("Fassung %1 ist die neueste auf GitHub.")
                                   .arg(current.toString()));
        });
        // Schweigen ist keine Auskunft: wenn die Abfrage nicht
        // durchkommt (kein Netz im Contestshack, haengender
        // TLS-Handshake), muss das dastehen, und zwar mit dem Grund im
        // Tooltip. Genau diese Stille hat bei Longpath am 2026-10-14
        // eine Stunde gekostet.
        connect(pruefer, &SelfUpdater::failed, this,
                [this, pruefer](const QString& warum) {
            pruefer->deleteLater();
            zeigeFassungsstand(QStringLiteral("nicht geprüft"), false,
                               QStringLiteral("Die Prüfung kam nicht durch: %1").arg(warum));
        });
        pruefer->check();
    });
}

void MainWindow::zeigeFassungsstand(const QString& text, bool neuer, const QString& warum)
{
    if (!m_versionLabel) {
        return;
    }
    const QString fassung = QStringLiteral("v%1").arg(QString::fromLatin1(CONTESTPROGRAMM_VERSION));
    if (neuer) {
        // Anklickbar als Verweis im Label selbst (linkActivated unten),
        // nicht als Knopf: in der Statuszeile steht alles andere auch
        // als Text, und ein Knopf dazwischen waere das einzige Element
        // mit Rahmen. Die Farbe steht ausdruecklich im Anker -- Qt
        // faerbt Verweise sonst blau, und Blau ist in diesem Haus
        // keine Zustandsfarbe.
        m_versionLabel->setText(QStringLiteral("%1 · <a href=\"pruefung\" "
                                              "style=\"color:%2; text-decoration:none;\">%3</a>")
                                    .arg(fassung, Style::kAmberText(), text));
    } else {
        m_versionLabel->setText(QStringLiteral("%1 · %2").arg(fassung, text));
    }
    m_versionLabel->setToolTip(QStringLiteral("Fassung %1 · Stand %2 · %3\n%4")
                                   .arg(QString::fromLatin1(CONTESTPROGRAMM_VERSION),
                                         QString::fromLatin1(CONTESTPROGRAMM_BUILD_DATE),
                                         QString::fromLatin1(CONTESTPROGRAMM_GIT_HASH),
                                         warum));
}

void MainWindow::handleLogRequested()
{
    const QString callsign = m_unifiedLog->callsign();
    const ContestSettings settings = m_appController.settings();

    // Erst die Frage, ob da überhaupt eine Station steht: eine nackte
    // Zahl ist eine Frequenz und wird gefahren, nicht geloggt (siehe
    // frequencyFromEntry() oben).
    if (const qint64 rfHz = frequencyFromEntry(callsign); rfHz > 0) {
        tuneToFrequency(rfHz);
        m_unifiedLog->setCallsign(QString());
        return;
    }

    // Enter Sends Message: Enter keys the text this state calls for
    // and only logs once the exchange is complete -- see
    // core/EsmPlanner.h. CW only: there is nothing to "send" in SSB
    // without a voice keyer, so Enter keeps its plain log meaning there.
    if (settings.esmEnabled && m_currentMode.trimmed().toUpper() == QStringLiteral("CW")) {
        const ContestDefinition* esmDef = findContestDefinition(settings.activeContestId);
        const bool complete = esmDef ? exchangeComplete(*esmDef, m_unifiedLog->exchangeReceived()) : true;
        EsmTemplates templates;
        templates.cq = settings.esmCq;
        templates.runExchange = settings.esmRunExchange;
        templates.tu = settings.esmTu;
        templates.myCall = settings.esmMyCall;
        templates.spExchange = settings.esmSpExchange;
        const EsmPlan plan = planEnter(settings.operatingMode == ContestSettings::OperatingMode::Run
                                           ? EsmMode::Run
                                           : EsmMode::SearchAndPounce,
                                       !callsign.isEmpty(), complete, templates);
        if (!plan.templateText.isEmpty()) {
            const QString text = substituteEsm(plan.templateText, callsign, currentSentExchangeText(), settings.ownCallsign);
            m_appController.rigctldClient().sendMorse(text);
            statusBar()->showMessage(QStringLiteral("ESM: %1").arg(text), 3000);
        }
        if (plan.focusExchange) {
            m_unifiedLog->focusFirstEmptyExchangeField();
        }
        if (!plan.logQso) {
            return;
        }
    }
    if (callsign.isEmpty()) {
        return;
    }
    // m_currentBand/m_currentMode, not UI fields -- see the class
    // comment in MainWindow.h.
    const QString band = m_currentBand;
    const QString mode = m_currentMode;
    const QMap<QString, QString> exchangeReceived = m_unifiedLog->exchangeReceived();

    const ContestDefinition* def = findContestDefinition(settings.activeContestId);

    // Enter on an incomplete exchange (no received number/locator --
    // the operator's own log had such rows, 2026-09-21): the first
    // Enter jumps to the missing field and says so, the way N1MM+'s
    // ESM does; a second Enter with nothing typed in between logs
    // anyway (the station faded before the locator came, the serial
    // sequence must go on). m_incompleteExchangeEnterArmed is cleared
    // by any edit to the entry row (formChanged).
    if (def && !exchangeComplete(*def, exchangeReceived)) {
        if (!m_incompleteExchangeEnterArmed) {
            m_incompleteExchangeEnterArmed = true;
            // Bevor gemeckert wird: ist der Locator dieser Station
            // bekannt, gehört er jetzt ins Feld. Martin, 2026-09-28:
            // "nach eingabe des rufzeichen schon automatisch der
            // locator im locator ... um einerseits weniger fehler zu
            // machen und auch schneller zu sein." Das Vorbelegen läuft
            // sonst 200 ms nach dem letzten Tastendruck -- wer schneller
            // tippt als das und sofort Enter drückt, kam bis hierher
            // mit leerem Feld an. Ein QSO ohne Locator zählt auf UKW
            // null Punkte.
            const QString known = knownGridForCallsign(callsign);
            if (!known.isEmpty()) {
                m_unifiedLog->applyKnownExchange(known, std::nullopt);
            }
            // Nochmal fragen: vielleicht ist der Austausch damit schon
            // vollständig, dann ist nichts mehr zu melden.
            if (exchangeComplete(*def, m_unifiedLog->exchangeReceived())) {
                statusBar()->showMessage(
                    QStringLiteral("Locator %1 aus früheren Logs/Listen eingesetzt — Enter loggt").arg(known), 6000);
                return;
            }
            m_unifiedLog->focusFirstEmptyExchangeField();
            meldeFehler(
                QStringLiteral("Exchange unvollständig (Nummer/Locator fehlt) — Enter nochmals loggt trotzdem"), 6000);
            return;
        }
    }
    m_incompleteExchangeEnterArmed = false;
    const QStringList dupeScope = def ? def->dupeScope() : QStringList{QStringLiteral("callsign"), QStringLiteral("band"), QStringLiteral("mode")};

    const bool dupe = m_appController.dupeChecker().isDupe(callsign, band, mode, settings.activeContestId, dupeScope);
    // A query failure (not a genuine miss) makes `dupe` above
    // untrustworthy -- see DupeChecker::lastError()'s own doc comment.
    // Warn rather than silently logging a possible double QSO as new;
    // still proceeds with logging (a DB write failure would already
    // surface its own warning at insertQso() below, and refusing to log
    // at all over a dupe-CHECK failure would be worse mid-contest).
    if (!m_appController.dupeChecker().lastError().isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"),
                              QStringLiteral("Dupe-Prüfung fehlgeschlagen, Status könnte falsch sein:\n%1")
                                  .arg(m_appController.dupeChecker().lastError()));
    }

    // Per band (IARU R1: 001 for the first contact on each band) unless
    // the definition says one sequence for the whole contest.
    const int serialSent = m_appController.database().nextSerialForContest(
        settings.activeContestId, def && def->serialScope() == QStringLiteral("band") ? band : QString());

    // The grid_square/serial_rcvd DB columns (used for distance/
    // bearing, the dupe/multiplier/known-exchange machinery -- see
    // MultiplierTracker.cpp, which reads qsos.grid_square directly, not
    // the exchange text) are independent of which literal key the
    // active ContestDefinition uses -- find them by type/auto_increment
    // like UnifiedLogWidget itself does, per this task's whole point.
    QString gridRcvd;
    int serialRcvd = 0;
    QString rstRcvd;
    if (def) {
        if (const ContestDefinition::ExchangeField* gridField = findFieldByType(*def, QStringLiteral("grid6"))) {
            gridRcvd = exchangeReceived.value(gridField->key).trimmed().toUpper();
        }
        if (const ContestDefinition::ExchangeField* serialField = findAutoIncrementField(*def)) {
            serialRcvd = exchangeReceived.value(serialField->key).trimmed().toInt();
        }
        if (const ContestDefinition::ExchangeField* rstField = findFieldByType(*def, QStringLiteral("rst"))) {
            rstRcvd = exchangeReceived.value(rstField->key).trimmed();
        }
    }

    QsoRecord record;
    record.callsign = callsign;
    record.band = band;
    record.mode = mode;
    record.timestampUtc = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    record.gridSquare = gridRcvd;
    if (isValidGridSquare(settings.ownGrid) && isValidGridSquare(gridRcvd)) {
        record.distanceKm = iaruQrbKm(settings.ownGrid, gridRcvd);   // Wertungsentfernung, IARU R1 GC 2023 1.10.1
        record.bearingDeg = bearingIfApart(*record.distanceKm, calculateBearingInDegrees(settings.ownGrid, gridRcvd));
    }
    if (const qint64 rfHz = currentRfFrequencyHz(); rfHz > 0) {
        record.freqHz = rfHz; // on the air, not the rig's IF
    }
    record.serialSent = serialSent;
    if (serialRcvd > 0) {
        record.serialRcvd = serialRcvd;
    }
    record.rstRcvd = rstRcvd;

    if (def) {
        record.exchangeSent = composeExchange(*def, buildSentExchangeValues(*def, settings, serialSent, mode,
                                                                            eigeneCqZone()));
        record.exchangeRcvd = composeExchange(*def, buildReceivedExchangeValues(*def, exchangeReceived));
        if (findFieldByType(*def, QStringLiteral("rst"))) {
            record.rstSent = defaultRstForMode(mode);
        }
    }

    record.contestId = settings.activeContestId;
    record.isDupe = dupe;
    record.source = QStringLiteral("manual");

    // ZUERST ins Journal, dann in die Datenbank. Die Reihenfolge ist
    // der ganze Sinn: wenn die Datenbank gleich versagt (Platte voll,
    // Datei gesperrt, Schema kaputt), steht das QSO trotzdem schon auf
    // der Platte -- als ADIF-Zeile, die sich überall importieren lässt.
    // Martin, 2026-09-29: "die dürfen nicht weg sein."
    if (QsoJournal* journal = m_appController.qsoJournal()) {
        if (!journal->schreibe(record, m_appController.settings())) {
            // Kein Abbruch: das Loggen geht weiter, die Datenbank ist
            // die erste Spur. Aber sagen muss man es -- ein stilles
            // halbes Netz ist schlechter als gar keines.
            meldeFehler(
                QStringLiteral("Journal konnte nicht geschrieben werden: %1").arg(journal->letzterFehler()),
                8000);
        }
    }
    if (!m_appController.database().insertQso(record)) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"),
                              QStringLiteral("QSO konnte nicht gespeichert werden:\n%1").arg(m_appController.database().lastError()));
        return;
    }

    m_appController.publishQso(record);

    // The plan's "Rate-Potenzial aus einem frischen eigenen QSO" --
    // this QSO's own bearing is live evidence of an open path on this
    // band, feeding RecentPropagationTracker before the score refresh
    // below so a nearby-bearing candidate picks up the boost
    // immediately, not on the next unrelated refresh. Only a genuinely
    // fresh log, not a later history-row correction/invalidate (see
    // handleHistoryExchangeRcvdEditRequested()/
    // handleHistoryInvalidToggleRequested(), neither of which records
    // here) -- editing a QSO from an hour ago is not live evidence of
    // anything happening right now.
    if (record.bearingDeg.has_value()) {
        m_appController.recentPropagationTracker().recordQso(record.band, *record.bearingDeg,
                                                               QDateTime::currentDateTimeUtc());
    }

    // Before refreshMapWidget()/refreshSuggestionPanel() below -- both
    // read ChatFeedModel's worked/score state, which must reflect THIS
    // QSO (and any multiplier it just completed, and any propagation
    // boost it just seeded) before either runs.
    refreshMultiplierAndFeedScores();
    refreshLogTable();
    refreshMapWidget();
    refreshSuggestionPanel();
    updateStatusBar();
    // Nicht alles neu einlesen, nur dieses eine Rufzeichen eintragen:
    // der volle Weg holt das ganze Log, die importierten Locatoren und
    // die früheren Logs aus der Datenbank und baut die Tabelle zweimal
    // neu auf -- gemessen 54 ms nach jedem Return bei 1 200 QSOs. Für
    // Korrekturen, Löschungen und den Contestwechsel bleibt er, dort
    // ändert sich wirklich die Grundlage
    // (siehe refreshAfterLogChange()).
    m_checkPartialIndex.addLogCall(record.callsign, record.band);
    refreshBandmap();
    refreshScoreboard();
    refreshSkeds();
    // Das Rate-Panel hat einen eigenen 15-s-Takt. Ohne diese Zeile
    // stand nach einem QSO bis zu 15 Sekunden lang der alte Punktestand
    // darin, waehrend das Kartenpanel daneben schon den neuen zeigte --
    // zwei Anzeigen desselben Werts, die sich widersprechen (gemessen
    // am 2026-10-08: 2 QSOs / 569 Punkte auf der Karte, 0 / 0 im Rate).
    m_rateMeterWidget->refresh();
    m_unifiedLog->resetForNextEntry();
    // The serial just advanced (this QSO consumed serialSent) -- the
    // preview must reflect the *next* one immediately, not the one that
    // was just logged.
    refreshSentExchangePreview();
    // Logged outside the contest period: a note, not a refusal --
    // practice QSOs before the start are how the dry run works, and
    // Datei > Log prüfen lists them as errors anyway before the export.
    if (def) {
        const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
        const ContestWindow window = effectiveContestWindow(def->schedule(), settings.contestEndUtc, nowUtc);
        if (window.isValid() && !window.contains(nowUtc)) {
            meldeFehler(QStringLiteral("Hinweis: QSO außerhalb des Contestzeitraums geloggt (%1)")
                                         .arg(window.describe()), 10000);
        }
    }
}

void MainWindow::recheckDupeIndicator()
{
    const QString callsign = m_unifiedLog->callsign();
    if (callsign.isEmpty()) {
        m_unifiedLog->setzeDupeKurz(QString());
        m_unifiedLog->setDupeIndicator(false);
        return;
    }
    const ContestSettings settings = m_appController.settings();
    const ContestDefinition* def = findContestDefinition(settings.activeContestId);
    const QStringList dupeScope = def ? def->dupeScope() : QStringList{QStringLiteral("callsign"), QStringLiteral("band"), QStringLiteral("mode")};
    const std::optional<int> earlierId =
        m_appController.dupeChecker().firstMatchId(callsign, m_currentBand, m_currentMode, settings.activeContestId, dupeScope);
    if (!earlierId) {
        m_unifiedLog->setzeDupeKurz(QString());
        m_unifiedLog->setDupeIndicator(false);
        return;
    }
    // Which QSO this duplicates -- its number, UTC time and band --
    // right in the log panel's status line, and that row highlighted
    // (operator, 2026-09-21: "sollte ein dupe kommen soll sofort die
    // nummer stehen, mit der ich geloggt habe, inkl. uhrzeit").
    QString detail = QStringLiteral("DUPE");
    QString kurz = detail;
    if (const auto earlier = m_appController.database().qsoById(*earlierId)) {
        const QDateTime at = QDateTime::fromString(earlier->timestampUtc, Qt::ISODate);
        detail = QStringLiteral("DUPE: %1 schon geloggt als Nr. %2 um %3 UTC auf %4")
                     .arg(earlier->callsign,
                          earlier->serialSent ? QString::number(*earlier->serialSent).rightJustified(3, QLatin1Char('0'))
                                              : Style::unknownDash(),
                          at.isValid() ? at.toUTC().time().toString(QStringLiteral("HH:mm")) : earlier->timestampUtc,
                          earlier->band.isEmpty() ? Style::unknownDash() : earlier->band);
        if (at.isValid()) {
            kurz += QStringLiteral(" · %1 UTC").arg(at.toUTC().time().toString(QStringLiteral("HH:mm")));
        }
        if (earlier->serialSent) {
            kurz += QStringLiteral(" · Nr. %1").arg(*earlier->serialSent, 3, 10, QLatin1Char('0'));
        }
        m_unifiedLog->selectHistoryQso(*earlierId);
    }
    m_unifiedLog->setzeDupeKurz(kurz);
    m_unifiedLog->setDupeIndicator(true, detail);
}

void MainWindow::handleCandidateActivated(const QString& callsign, const QString& grid, qint64 freqHz,
                                          bool gridGeschaetzt)
{
    m_unifiedLog->setCallsign(callsign);
    bool gridFieldSet = false;
    // Ein GESCHAETZTER Ort gehoert nicht in den Austausch.
    //
    // Betreiber am 2026-10-26, nach dem Contest: „weiters stimmen
    // einige locator nicht automatisch mit den rufzeichen zusammen."
    //
    // Auf Kurzwelle -- und fuer jede Station ohne getauschten Locator
    // -- traegt die Karte den Mittelpunkt des LANDES, damit der Punkt
    // ueberhaupt irgendwo sitzt (MainWindow::mapGridForCallsign setzt
    // dabei `approximate`). Der ist gut genug, um die Antenne zu
    // drehen, aber als Locator ist er schlicht falsch: ein Klick auf
    // die Station schrieb ihn bisher ins Austauschfeld, und von dort
    // ging er ins Log und ins Cabrillo.
    //
    // Zum Drehen wird er unten weiterhin benutzt.
    if (!grid.isEmpty() && !gridGeschaetzt) {
        const ContestDefinition* def = findContestDefinition(m_appController.settings().activeContestId);
        const ContestDefinition::ExchangeField* gridField = def ? findFieldByType(*def, QStringLiteral("grid6")) : nullptr;
        if (gridField) {
            // Unconditionally calls QLineEdit::setText(), which already
            // fires the grid6 sub-field's textChanged ->
            // UnifiedLogWidget::receivedGridChanged -> the live km/
            // bearing preview, the same path a manual keystroke takes --
            // no separate handleReceivedGridChanged() call needed below
            // for this branch.
            m_unifiedLog->setExchangeFieldValue(gridField->key, grid);
            gridFieldSet = true;
        }
    }
    if (!gridFieldSet) {
        // No grid6 field in this contest, or the candidate carries no
        // grid at all -- clear a stale preview from a previous entry
        // rather than leave it showing the wrong contact's distance.
        handleReceivedGridChanged(QString());
    }
    recheckDupeIndicator();
    commandRotorForCandidate(callsign, grid, freqHz);
}

void MainWindow::handleCallsignLookupRequested(const QString& callsign)
{
    // Die CQ-Zone aus der Länderliste, sobald sie bekannt ist -- sie
    // hängt am Präfix, nicht am einzelnen QSO, und steht damit vor
    // jeder anderen Quelle fest. Wer eine andere Zone hört, tippt sie
    // drüber (das Feld ist nur vorbelegt, nicht gesperrt).
    if (m_unifiedLog) {
        const CountryEntry country = m_appController.countryIndex().lookup(callsign);
        if (country.isValid()) {
            m_unifiedLog->applyKnownCqZone(country.cqZone);
        }
    }

    // Tier 1: the operator's own log for the active contest -- instant,
    // always-on, exactly as before this task.
    const auto known = m_appController.database().knownExchangeForCallsign(callsign, m_appController.settings().activeContestId);
    if (known.has_value()) {
        // applyKnownExchange() only fills a field that is still empty --
        // when it does, its own QLineEdit::setText() already fires the
        // grid6 sub-field's textChanged -> receivedGridChanged -> the
        // live km/bearing preview, same as a manual keystroke. No
        // separate call here (and no correct value to push if the field
        // was already non-empty and the fill was skipped).
        // Grid only. The received SERIAL of an earlier QSO with this
        // station is never the right prefill: on the other band the
        // station sends a fresh number, on the same band this is a
        // dupe -- and a prefilled wrong number gets logged with one
        // Enter (2026-09-21, seen live). N1MM+/DXLog never prefill it.
        m_unifiedLog->applyKnownExchange(known->gridSquare, std::nullopt);
        return;
    }

    // Tier 1b: any earlier contest in this database -- the station
    // worked last year from the same hill still sits in the same
    // square. Grid only; a serial belongs to one contest.
    if (const auto earlier = m_appController.database().lastKnownGridForCallsign(callsign)) {
        m_unifiedLog->applyKnownExchange(*earlier, std::nullopt);
        return;
    }

    // Tier 2: the imported/cached locator table (core/
    // CallsignLocatorLookup.h) -- still synchronous, instant, and
    // offline-safe. Populated by a one-time CSV import (SettingsDialog's
    // "Locator-Liste importieren...", N1MM+'s "Call History File"
    // concept) and/or by a previous tier-3 lookup this session already
    // cached.
    CallsignLocatorLookup& lookup = m_appController.callsignLocatorLookup();
    const auto localGrid = lookup.lookupLocal(callsign);
    if (localGrid.has_value()) {
        m_unifiedLog->applyKnownExchange(*localGrid, std::nullopt);
        return;
    }

    // Tier 3: a live QRZ.com/HamQTH lookup -- only once both misses above
    // AND a provider is actually configured (ContestSettings::
    // callbookProvider), and only fired off async; the result (if any)
    // arrives later in handleExternalCallsignLookupFinished(), never
    // here.
    if (lookup.isExternalLookupAvailable()) {
        lookup.lookupExternal(callsign);
    }
}

void MainWindow::handleExternalCallsignLookupFinished(const QString& callsign, bool found, const QString& grid)
{
    if (!found) {
        // Degrade silently -- no dialog, no status-bar noise, per the
        // task's own "no crash, no hang, just 'not found'" requirement.
        return;
    }
    // Stale-response guard: the operator may have already changed or
    // cleared the callsign field by the time this HTTP round trip
    // completes, and applying a grid for a callsign no longer in the
    // field would be actively wrong, not merely stale -- mirrors
    // UnifiedLogWidget's own onCallsignLookupTimeout()/
    // onCallsignTextChanged() debounce guard for the same reason.
    if (m_unifiedLog->callsign().compare(callsign, Qt::CaseInsensitive) != 0) {
        return;
    }
    m_unifiedLog->applyKnownExchange(grid, std::nullopt);
}

// Land, Richtung, Entfernung, Ortszeit und Sonne am anderen Ende --
// das, was N1MM in seinem Info-Fenster zeigt, hier in der Zeile unter
// der Eingabe (core/DxInfo.h). Gerechnet bei jedem Tastendruck: ein
// Nachschlagen in einer Hashtabelle und etwas Trigonometrie.
void MainWindow::refreshDxInfoLine()
{
    if (!m_unifiedLog) {
        return;
    }
    // Der getauschte Locator, soweit schon eingetippt -- er schlägt den
    // Landesmittelpunkt. Der Schlüssel ist der des grid-Feldes der
    // aktiven Definition, sonst schlicht "grid".
    QString grid;
    const QMap<QString, QString> received = m_unifiedLog->exchangeReceived();
    if (const ContestDefinition* def = findContestDefinition(m_appController.settings().activeContestId)) {
        if (const ContestDefinition::ExchangeField* field = findFieldByType(*def, QStringLiteral("grid6"))) {
            grid = received.value(field->key);
        }
    }
    if (grid.isEmpty()) {
        grid = received.value(QStringLiteral("grid"));
    }
    const DxInfo info = lookupDxInfo(m_appController.countryIndex(), m_appController.settings().ownGrid,
                                     m_unifiedLog->callsign(), grid, QDateTime::currentDateTimeUtc());
    m_unifiedLog->setDxInfoLine(info.statusLine());
    refreshMultiplierHint(grid);
}

// DXLogs "Check Multipliers": bringt diese Station auf diesem Band
// einen neuen Multiplikator, und auf welchen Bändern steht er schon?
// Die Antwort steht über den Treffern im Check-Panel, weil man dort
// ohnehin hinsieht, während man tippt.
void MainWindow::refreshMultiplierHint(const QString& grid)
{
    if (!m_checkPartialWidget) {
        return;
    }
    const ContestSettings settings = m_appController.settings();
    const ContestDefinition* def = findContestDefinition(settings.activeContestId);
    const QString call = m_unifiedLog ? m_unifiedLog->callsign() : QString();

    QStringList lines;

    // Zuerst die Station selbst: auf welchen Bändern steht SIE schon im
    // Log. Die Dupe-Pille beantwortet nur das laufende Band, und der
    // Multiplikator unten ist eine andere Frage -- DL1ABC kann neu sein,
    // während der Präfix DL längst steht. Auf Kurzwelle, wo dieselbe
    // Station auf acht Bändern zählt, ist das die Frage beim Tippen.
    if (!call.isEmpty() && def) {
        const QStringList worked = m_appController.database().bandsWorkedForCallsign(call, settings.activeContestId);
        if (!worked.isEmpty()) {
            // In der Reihenfolge des Contests, nicht in der der
            // Datenbank.
            QStringList ordered;
            for (const QString& band : def->bands()) {
                if (worked.contains(band)) {
                    ordered << band;
                }
            }
            for (const QString& band : worked) {
                if (!ordered.contains(band)) {
                    ordered << band;
                }
            }
            lines << QStringLiteral("%1 steht auf %2").arg(call.toUpper(), ordered.join(QStringLiteral(", ")));
        }
    }

    MultiplierTracker& tracker = m_appController.multiplierTracker();
    const QString key = (call.isEmpty() || !def || !def->hasMultipliers())
                            ? QString()
                            : tracker.multiplierKeyFor(grid, call);
    if (def && !key.isEmpty()) {
        QStringList worked;
        for (const QString& band : def->bands()) {
            if (tracker.workedMultipliers(band).contains(key)) {
                worked << band;
            }
        }
        const bool workedHere = !m_currentBand.isEmpty() && tracker.workedMultipliers(m_currentBand).contains(key);
        QStringList parts;
        parts << key;
        if (!m_currentBand.isEmpty()) {
            parts << (workedHere ? QStringLiteral("auf %1 schon gearbeitet").arg(m_currentBand)
                                 : QStringLiteral("auf %1 neu").arg(m_currentBand));
        }
        if (!worked.isEmpty()) {
            parts << QStringLiteral("steht auf %1").arg(worked.join(QStringLiteral(", ")));
        } else {
            parts << QStringLiteral("noch auf keinem Band");
        }
        lines << parts.join(QStringLiteral(" · "));
    }

    // Nichts bekannt -- kein Multiplikator in den Regeln, und die
    // Station ist neu: dann steht dort auch nichts.
    m_checkPartialWidget->setMultiplierStatus(lines.join(QLatin1Char('\n')));
}

void MainWindow::handleReceivedGridChanged(const QString& grid)
{
    refreshDxInfoLine();
    refreshLocatorCrossCheck(grid);
    const ContestSettings settings = m_appController.settings();
    // Was das QSO braechte -- nach derselben Regel, die spaeter zaehlt.
    const ContestDefinition* def = findContestDefinition(settings.activeContestId);
    const QString wertung = def ? def->scoring() : QStringLiteral("distance_km");
    QsoRecord probe;
    probe.gridSquare = grid.trimmed().toUpper();
    probe.serialRcvd = 1;
    const int punkte = qsoPoints(probe, settings.ownGrid, wertung);
    if (punkte > 0) {
        m_unifiedLog->setzePunkte(punkte);
    } else {
        m_unifiedLog->setzePunkte(std::nullopt);
    }
    if (!isValidGridSquare(settings.ownGrid) || !isValidGridSquare(grid)) {
        m_unifiedLog->setEntryDistanceBearing(std::nullopt, std::nullopt);
        return;
    }
    const double distanceKm = calculateDistanceKm(settings.ownGrid, grid);
    m_unifiedLog->setEntryDistanceBearing(distanceKm,
                                           bearingIfApart(distanceKm, calculateBearingInDegrees(settings.ownGrid, grid)));
}

// Tucnaks "cross control couple callsign - locator": der getippte
// Locator gegen den, unter dem diese Station bekannt ist. Auf UKW ist
// der Locator der Austausch -- ein Tippfehler darin kostet das QSO bei
// der Auswertung, und er fällt sonst niemandem auf.
//
// Gewarnt wird, nicht gesperrt: eine Station kann umgezogen sein oder
// von einem anderen Standort fahren, dann stimmt der neue Locator. Und
// nur ab vier Zeichen, sonst meldet sich die Zeile schon beim Tippen
// des zweiten.
void MainWindow::refreshLocatorCrossCheck(const QString& typedGrid)
{
    if (!m_unifiedLog) {
        return;
    }
    const QString typed = typedGrid.trimmed().toUpper();
    const QString call = m_unifiedLog->callsign().trimmed().toUpper();
    if (call.isEmpty() || typed.size() < 4) {
        m_unifiedLog->setEntryWarning(QString());
        return;
    }
    const QString known = knownGridForCallsign(call);
    if (known.isEmpty()) {
        m_unifiedLog->setEntryWarning(QString());
        return;
    }
    // Auf der Länge vergleichen, die beide haben: wer JN58SD kennt und
    // JN58 tippt, hat keinen Widerspruch getippt, sondern weniger.
    const int length = std::min(typed.size(), known.size());
    if (typed.left(length) == known.left(length)) {
        m_unifiedLog->setEntryWarning(QString());
        return;
    }
    m_unifiedLog->setEntryWarning(
        QStringLiteral("%1 ist bekannt als %2 — getippt: %3").arg(call, known, typed));
}

// Der Locator, unter dem eine Station bekannt ist -- in derselben
// Reihenfolge, die handleCallsignLookupRequested() für das Vorbelegen
// benutzt, aber ohne den Netzweg: dieser hier läuft bei jedem
// Tastendruck.
QString MainWindow::knownGridForCallsign(const QString& callsign) const
{
    const ContestSettings settings = m_appController.settings();
    if (const auto known = m_appController.database().knownExchangeForCallsign(callsign, settings.activeContestId)) {
        if (!known->gridSquare.trimmed().isEmpty()) {
            return known->gridSquare.trimmed().toUpper();
        }
    }
    if (const auto earlier = m_appController.database().lastKnownGridForCallsign(callsign)) {
        if (!earlier->trimmed().isEmpty()) {
            return earlier->trimmed().toUpper();
        }
    }
    if (const auto local = m_appController.callsignLocatorLookup().lookupLocal(callsign)) {
        return local->trimmed().toUpper();
    }
    return QString();
}

void MainWindow::handleHistoryCallsignEditRequested(int qsoId, const QString& newCallsign)
{
    // Fetch the full record first -- LogTableModel::updateRecord()
    // replaces the whole row, so every other already-displayed column
    // (band/mode/timestamp/exchange/...) must be carried through
    // unchanged, not just the one field this edit touched.
    const auto current = m_appController.database().qsoById(qsoId);
    if (!current) {
        return;
    }
    QString error;
    if (!m_appController.database().updateQsoCallsign(qsoId, newCallsign, &error)) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"),
                              QStringLiteral("QSO konnte nicht aktualisiert werden:\n%1").arg(error));
        return;
    }
    QsoRecord updated = *current;
    updated.callsign = newCallsign;
    m_logModel->updateRecord(updated);
    // The corrected call may now duplicate an earlier QSO, or no longer
    // be the dupe it was marked as (data/DupeRescore.h); the worked-
    // station map and the feed scoring read the callsign too.
    rescoreDupes();
    recheckDupeIndicator();
    refreshMultiplierAndFeedScores();
    refreshMapWidget();
    refreshSuggestionPanel();
}

void MainWindow::handleHistoryExchangeRcvdEditRequested(int qsoId, const QString& newText)
{
    const auto current = m_appController.database().qsoById(qsoId);
    if (!current) {
        return;
    }

    const ContestSettings settings = m_appController.settings();
    const ContestDefinition* def = findContestDefinition(settings.activeContestId);

    // Re-derive RST/Serial/Grid from the operator's own typed text, by
    // the active ContestDefinition's declared field order -- the same
    // order composeExchange()/buildReceivedExchangeValues() already
    // join/expect them in (RST, Serial, Grid, per the shipped
    // contest_definitions/*.json -- see this task's report), so
    // splitting on whitespace positionally is exactly as reliable as
    // that composition was in the first place, not fragile string
    // parsing of an arbitrary format.
    QString rstRcvd;
    QString gridRcvd;
    std::optional<int> serialRcvd;
    QString composedText = newText.trimmed();
    if (def) {
        // Type-aware, not positional -- see parseEditedExchange(). The
        // stored exchange text is then recomposed the same way a fresh
        // log composes it (zero-padded serial, field order), so the
        // Cabrillo export and the EDI's extra-exchange column see one
        // consistent form, not the raw cell text.
        const EditedExchange edited = parseEditedExchange(*def, current->rstRcvd, newText);
        rstRcvd = edited.rst;
        gridRcvd = edited.grid;
        serialRcvd = edited.serial;
        QMap<QString, QString> values;
        if (const ContestDefinition::ExchangeField* rstField = findFieldByType(*def, QStringLiteral("rst"))) {
            values.insert(rstField->key, rstRcvd);
        }
        if (const ContestDefinition::ExchangeField* serialField = findAutoIncrementField(*def)) {
            values.insert(serialField->key, serialRcvd ? QString::number(*serialRcvd) : QString());
        }
        if (const ContestDefinition::ExchangeField* gridField = findFieldByType(*def, QStringLiteral("grid6"))) {
            values.insert(gridField->key, gridRcvd);
        }
        composedText = composeExchange(*def, buildReceivedExchangeValues(*def, values));
    }

    // Distance/bearing are recomputed, same as at initial log time
    // (handleLogRequested()) -- a hand-corrected grid should not leave
    // a stale km/bearing pair behind.
    std::optional<double> distanceKm;
    std::optional<double> bearingDeg;
    if (isValidGridSquare(settings.ownGrid) && isValidGridSquare(gridRcvd)) {
        distanceKm = iaruQrbKm(settings.ownGrid, gridRcvd);   // Wertungsentfernung, wie beim Loggen
        bearingDeg = bearingIfApart(*distanceKm, calculateBearingInDegrees(settings.ownGrid, gridRcvd));
    }

    QString error;
    if (!m_appController.database().updateQsoExchangeRcvd(qsoId, composedText, gridRcvd, serialRcvd, rstRcvd,
                                                            distanceKm, bearingDeg, &error)) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"),
                              QStringLiteral("QSO konnte nicht aktualisiert werden:\n%1").arg(error));
        return;
    }

    QsoRecord updated = *current;
    updated.exchangeRcvd = composedText;
    updated.gridSquare = gridRcvd;
    updated.serialRcvd = serialRcvd;
    updated.rstRcvd = rstRcvd;
    updated.distanceKm = distanceKm;
    updated.bearingDeg = bearingDeg;
    m_logModel->updateRecord(updated);
    // The grid may have changed -- keep the worked-station map and the
    // multiplier/feed scoring in sync, same as a fresh QSO log already
    // does (a corrected grid can turn a QSO into a completed multiplier,
    // or out of one).
    refreshMultiplierAndFeedScores();
    // A corrected grid is a different distance, and distance IS the
    // score here, so the Rate panel's points and ODX have to follow the
    // correction at once, not at the next 15-second tick.
    m_rateMeterWidget->refresh();
    refreshMapWidget();
    refreshSuggestionPanel();
}

// Löschen ohne Rückfrage, dafür mit Rückgängig: eine Nachfrage bei
// jedem Griff wäre genau die Bremse, die Martin nicht will
// (2026-09-27, "einfach und schnell"). Das QSO landet im Papierkorb
// (ContestDatabase::deleteQso), nicht im Müll -- wie N1MM es in eine
// eigene Datei legt.
void MainWindow::handleHistoryDeleteRequested(int qsoId)
{
    const auto record = m_appController.database().qsoById(qsoId);
    if (!record) {
        return;
    }
    QString error;
    if (!m_appController.database().deleteQso(qsoId, &error)) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"),
                              QStringLiteral("QSO konnte nicht gelöscht werden:\n%1").arg(error));
        return;
    }
    m_lastDeletedQsoId = qsoId;
    if (QsoJournal* journal = m_appController.qsoJournal()) {
        journal->vermerke(QStringLiteral("GELOESCHT  %1  %2  Nr. %3  %4")
                              .arg(record->callsign, record->band,
                                   record->serialSent ? QString::number(*record->serialSent)
                                                      : QStringLiteral("--"),
                                   record->timestampUtc));
    }
    refreshAfterLogChange();
    statusBar()->showMessage(
        QStringLiteral("%1 gelöscht (Nr. %2) — Strg+Z macht es rückgängig")
            .arg(record->callsign,
                  record->serialSent ? QString::number(*record->serialSent) : Style::unknownDash()),
        15000);
}

void MainWindow::undoLastDelete()
{
    if (m_lastDeletedQsoId < 0) {
        statusBar()->showMessage(QStringLiteral("Nichts zurückzunehmen."), 4000);
        return;
    }
    QString error;
    if (!m_appController.database().undeleteQso(m_lastDeletedQsoId, &error)) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"),
                              QStringLiteral("QSO konnte nicht zurückgeholt werden:\n%1").arg(error));
        return;
    }
    const auto record = m_appController.database().qsoById(m_lastDeletedQsoId);
    m_lastDeletedQsoId = -1;
    if (QsoJournal* journal = m_appController.qsoJournal(); journal && record) {
        journal->vermerke(QStringLiteral("ZURUECKGEHOLT  %1  %2  Nr. %3  %4")
                              .arg(record->callsign, record->band,
                                   record->serialSent ? QString::number(*record->serialSent)
                                                      : QStringLiteral("--"),
                                   record->timestampUtc));
    }
    refreshAfterLogChange();
    // Die Nummer des gelöschten QSO wird sofort wieder vergeben (siehe
    // refreshAfterLogChange()). Wer in der Zwischenzeit weitergeloggt
    // hat und dann Strg+Z drückt, hat dieselbe gesendete Nummer zweimal
    // im Log -- der Auswerter zählt das als Fehler. Die Log-Prüfung
    // meldet es, aber erst, wenn man hinsieht; hier steht es sofort da.
    QString doppelt;
    if (record && record->serialSent) {
        QStringList andere;
        for (const QsoRecord& q : m_appController.database().qsosForContest(record->contestId)) {
            if (q.id != record->id && q.band == record->band && q.serialSent
                && *q.serialSent == *record->serialSent) {
                andere << q.callsign;
            }
        }
        if (!andere.isEmpty()) {
            doppelt = QStringLiteral("  ACHTUNG: Nr. %1 ging auf %2 auch an %3 — eine der beiden Nummern "
                                     "muss geändert werden.")
                          .arg(*record->serialSent)
                          .arg(record->band, andere.join(QStringLiteral(", ")));
        }
    }
    const QString wieder = (record ? QStringLiteral("%1 ist wieder im Log.").arg(record->callsign)
                                   : QStringLiteral("QSO ist wieder im Log."))
                           + doppelt;
    if (doppelt.isEmpty()) {
        statusBar()->showMessage(wieder, 6000);
    } else {
        meldeFehler(wieder, 30000);
    }
}

// Alles, was den Log-Inhalt liest, nach einer Änderung an ihm -- die
// Reihenfolge, die handleHistoryInvalidToggleRequested() schon
// verwendet, plus die Liste selbst (ein gelöschtes QSO verschwindet
// aus ihr, ein ungültiges nicht).
void MainWindow::refreshAfterLogChange()
{
    refreshLogTable();
    // Die nächste eigene Nummer ist MAX(serial_sent) + 1 über das
    // laufende Log (ContestDatabase::nextSerialForContest). Wer das
    // letzte QSO löscht, bekommt dessen Nummer wieder -- richtig so,
    // ein versehentliches Enter soll keine Lücke hinterlassen. Ohne
    // diese Zeile stand in der Eingabezeile aber weiter die alte,
    // schon vergebene Nummer.
    refreshSentExchangePreview();
    rescoreDupes();
    recheckDupeIndicator();
    refreshMultiplierAndFeedScores();
    refreshMapWidget();
    refreshSuggestionPanel();
    reloadCheckPartialSources();
    // Punkte, QSO-Zahl und ODX stehen auch im Rate-Panel; ein geloeschtes
    // oder zurueckgeholtes QSO aendert sie sofort, nicht erst beim
    // naechsten Takt.
    m_rateMeterWidget->refresh();
    updateStatusBar();
}

void MainWindow::handleHistoryInvalidToggleRequested(int qsoId)
{
    const auto current = m_appController.database().qsoById(qsoId);
    if (!current) {
        return;
    }
    const bool newInvalid = !current->isInvalid;
    QString error;
    if (!m_appController.database().setQsoInvalid(qsoId, newInvalid, &error)) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"),
                              QStringLiteral("QSO konnte nicht aktualisiert werden:\n%1").arg(error));
        return;
    }
    QsoRecord updated = *current;
    updated.isInvalid = newInvalid;
    m_logModel->updateRecord(updated);
    // A newly-invalidated (or un-invalidated) QSO can change the entry
    // row's dupe status, the worked-station map, AND the multiplier/
    // feed scoring -- see DupeChecker/MultiplierTracker/
    // CabrilloExporter/AdifExporter for the matching is_invalid
    // exclusion this reflects. It also frees (or re-takes) the
    // callsign for a later QSO of the same station: rescoreDupes().
    rescoreDupes();
    recheckDupeIndicator();
    refreshMultiplierAndFeedScores();
    // An invalidated QSO is out of the log for every purpose, so the
    // panel has to drop its count and points right away rather than at
    // the next 15-second tick. (rescoreDupes() refreshes too, but only
    // when a dupe flag actually moved -- striking a QSO nothing else
    // referred to moves none.)
    m_rateMeterWidget->refresh();
    refreshMapWidget();
    refreshSuggestionPanel();
}

void MainWindow::showLogViewOptionsPopup()
{
    PanelHeaderBar* kopfzeile = kopfFuer(QStringLiteral("unifiedlog"));
    if (!kopfzeile) {
        return;
    }

    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);

    const ContestSettings::LogViewMode currentMode = m_appController.settings().logViewMode;
    const auto addModeAction = [this, menu, currentMode](ContestSettings::LogViewMode mode, const QString& label) {
        QAction* action = menu->addAction(label);
        action->setCheckable(true);
        action->setChecked(currentMode == mode);
        connect(action, &QAction::triggered, this, [this, mode]() {
            // Applies to m_unifiedLog immediately, same "act on yourself
            // first" order RotorWidget::showOptionsPopup() already
            // establishes for its own dial-style menu, then persists
            // and re-runs updateStatusBar() for a full resync (which
            // re-applies the same value -- harmless, see setViewMode()'s
            // own idempotent setColumnHidden() call).
            m_unifiedLog->setViewMode(mode);
            ContestSettings settings = m_appController.settings();
            settings.logViewMode = mode;
            m_appController.setSettings(settings);
            updateStatusBar();
        });
    };
    addModeAction(ContestSettings::LogViewMode::Compact, QStringLiteral("Kompakt"));
    addModeAction(ContestSettings::LogViewMode::DxLogFullColumns, QStringLiteral("DXLog-Vollspalten"));

    menu->addSeparator();

    // Die laufende Nummer links, abschaltbar -- so löst es DXLog.net,
    // und die Begründung dort passt auf die UKW-Conteste: "Hides the
    // QSO numbers on the left, useful for serial number contests so
    // wrong serials don't get sent". Auf UKW fängt die GESENDETE Nummer
    // je Band wieder bei 001 an, die laufende nicht.
    QAction* runningNumberAction = menu->addAction(QStringLiteral("Laufende Nummer (QSO#)"));
    runningNumberAction->setObjectName(QStringLiteral("logRunningNumberAction"));
    runningNumberAction->setCheckable(true);
    runningNumberAction->setChecked(m_appController.settings().logShowRunningNumber);
    connect(runningNumberAction, &QAction::triggered, this, [this](bool checked) {
        m_unifiedLog->setRunningNumberVisible(checked);
        ContestSettings settings = m_appController.settings();
        settings.logShowRunningNumber = checked;
        m_appController.setSettings(settings);
    });

    menu->addSeparator();

    // Eingabezeile Oben/Unten -- see ContestSettings::LogEntryRowPosition's
    // own doc comment for the operator request this answers. Same
    // "act on yourself first, then persist, then resync" pattern as
    // addModeAction() above.
    const ContestSettings::LogEntryRowPosition currentPosition = m_appController.settings().logEntryRowPosition;
    const auto addPositionAction = [this, menu, currentPosition](ContestSettings::LogEntryRowPosition position,
                                                                   const QString& label) {
        QAction* action = menu->addAction(label);
        action->setCheckable(true);
        action->setChecked(currentPosition == position);
        connect(action, &QAction::triggered, this, [this, position]() {
            m_unifiedLog->setEntryRowPosition(position);
            ContestSettings settings = m_appController.settings();
            settings.logEntryRowPosition = position;
            m_appController.setSettings(settings);
            updateStatusBar();
        });
    };
    // In einer festen Ansicht steht die Eingabe fest unter der Tabelle.
    if (!m_ansicht) {
        addPositionAction(ContestSettings::LogEntryRowPosition::Top, QStringLiteral("Eingabezeile: Oben"));
        addPositionAction(ContestSettings::LogEntryRowPosition::Bottom, QStringLiteral("Eingabezeile: Unten"));
    }

    // Below the header bar, right-aligned with its own right edge -- the
    // same "below, right-aligned" rule RotorWidget::showOptionsPopup()
    // uses for its own ⚙-triggered popup, anchored here to the whole
    // header bar rather than the ⚙ button itself: PanelHeaderBar does
    // not expose that button's own geometry (by design -- see its own
    // class comment: "what opens ... is entirely the caller's choice"),
    // and the button sits right at the header's own right edge (options,
    // then the lock button, both close to the margin), so this is a
    // close, harmless approximation, not a guess at unknown geometry.
    const QSize menuSize = menu->sizeHint();
    const QPoint below = kopfzeile->mapToGlobal(
        QPoint(kopfzeile->width() - menuSize.width() - 6, kopfzeile->height()));
    menu->popup(below);
}

void MainWindow::toggleOperatingMode()
{
    ContestSettings settings = m_appController.settings();
    settings.operatingMode = (settings.operatingMode == ContestSettings::OperatingMode::Run)
        ? ContestSettings::OperatingMode::SearchAndPounce
        : ContestSettings::OperatingMode::Run;
    m_appController.setSettings(settings);
    updateStatusBar();
}

void MainWindow::openSettingsDialog()
{
    const ColorTheme previousColorTheme = m_appController.settings().colorTheme;
    SettingsDialog dialog(m_appController.settings(), m_appController.availableContestDefinitions(),
                           &m_appController.callsignLocatorLookup(), this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    m_appController.setSettings(dialog.settings());
    // Style::setActiveTheme() only takes effect for freshly-drawn
    // stylesheet strings (main.cpp applies it once at startup) -- every
    // dockable panel's own frame/badge stylesheet was already baked
    // with the OLD theme's hex values at construction time (see ui/
    // StyleKit.cpp's kXxx() functions), so a live-switch mid-session
    // would need re-invoking every one of those call sites individually.
    // Simpler and safer for now: tell the operator plainly, rather than
    // risk some corner of the UI staying stuck in the old palette.
    if (m_appController.settings().colorTheme != previousColorTheme) {
        // Operator, 2026-09-21 ("hat sich nichts geändert"): the plain
        // "wirksam beim nächsten Start" notice read as nothing having
        // happened. The choice IS saved (setSettings above); a fresh
        // process is the one reliable way onto it, and the restore path
        // (performRestore) already restarts the program that way -- so
        // offer that restart right here instead of leaving it to him.
        QMessageBox box(QMessageBox::Question, QStringLiteral("Contestprogramm"),
                        QStringLiteral("Das Farbthema „%1“ ist gespeichert und wird beim Neustart wirksam.\n\n"
                                       "Jetzt neu starten?")
                            .arg(colorThemeDisplayName(m_appController.settings().colorTheme)),
                        QMessageBox::NoButton, this);
        QPushButton* restartButton = box.addButton(QStringLiteral("Neu starten"), QMessageBox::AcceptRole);
        box.addButton(QStringLiteral("Später"), QMessageBox::RejectRole);
        box.setDefaultButton(restartButton);
        box.exec();
        if (box.clickedButton() == restartButton) {
            saveWindowGeometry();
            emit restartRequested();
            return;
        }
    }
    applyActiveContestDefinition();
    applyRotorWidgetSettings();
    applyClockSettings();
    refreshLogTable();
    refreshMapWidget();
    refreshSuggestionPanel();
    m_mapWidget->setVisibleRangeKm(m_appController.settings().radiusKm);
    m_rateMeterWidget->setSource(&m_appController.database(), m_appController.settings().activeContestId);
    applyWaterfallVisibility();
    updateStatusBar();
    // Rotorfelder koennen dazugekommen oder weg sein.
    if (m_ansicht) {
        baueAnsicht(m_ansicht->art());
    }
}

// Eine Regel, nicht zwei: ist das Spektrum in den Einstellungen aus, ist
// das Panel weg. Alles andere wäre ein schwarzes Feld mit der Aufschrift
// „kein Spektrum", das im Contest Platz und Blick kostet, ohne je etwas
// zu zeigen. Wo das Panel LIEGT, bleibt Sache der Layoutprofile.
void MainWindow::applyWaterfallVisibility()
{
    const QString id = QStringLiteral("wasserfall");
    PanelContainerWidget* panel = m_panelLayoutManager->panel(id);
    if (panel == nullptr) {
        return;
    }
    const bool an = m_appController.settings().spectrumEnabled;
    // In einer festen Ansicht entscheidet derselbe Schalter ueber den
    // Reiter.
    if (m_ansicht && m_ansicht->reiterKennungen().contains(id) != an) {
        baueAnsicht(m_ansicht->art());
        return;
    }
    const bool imSeitenbereich = m_sideArea && m_sideArea->hasPage(id);

    if (!an) {
        // ── Auch im Seitenbereich heißt aus: weg (2026-11-02) ────
        //
        // Ein Panel, das dort als Seite liegt, lässt sich nicht einfach
        // verstecken: der Reiter bleibt, und dahinter steht eine leere
        // Fläche. Genau das stand live da. Also erst heraus aus dem
        // Bereich (dann verschwindet der Reiter), dann verstecken. Dass
        // es dort lag, wird gemerkt -- geht das Spektrum wieder an,
        // kommt es dorthin zurück, statt irgendwo auf der Fläche zu
        // landen. Nur für die Sitzung: über einen Neustart hinweg trägt
        // der Seitenbereich seine Seiten selbst, und ein Panel, das aus
        // war, steht dann zu Recht nicht in seiner Liste.
        if (imSeitenbereich) {
            m_wasserfallWarImSeitenbereich = true;
            takePanelOutOfSideArea(id);
        }
        panel->setVisible(false);
        return;
    }

    if (panel->isHidden()) {
        panel->setVisible(true);
    }
    if (m_wasserfallWarImSeitenbereich && m_sideArea && !imSeitenbereich) {
        putPanelIntoSideArea(id, panel->title().isEmpty() ? QStringLiteral("Wasserfall")
                                                          : panel->title());
    }
    m_wasserfallWarImSeitenbereich = false;
    // Die Farbwahl gehoert zur selben Einstellungsseite und wird am
    // selben Ort nachgezogen (2026-11-03).
    if (m_waterfallWidget != nullptr) {
        m_waterfallWidget->setFarbig(m_appController.settings().spectrumFarbig);
    }
}

void MainWindow::openContestRulesEditor()
{
    ContestRulesEditor dialog(m_appController.availableContestDefinitions(), m_appController.settings().activeContestId, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    // ContestRulesEditor already wrote the override file itself (see
    // its onSave()) -- reloadContestDefinitions() re-scans
    // shipped+override JSON and emits contestDefinitionsChanged(),
    // which applyActiveContestDefinition() (connected in the
    // constructor) picks up to rebuild UnifiedLogWidget's exchange row.
    m_appController.reloadContestDefinitions();

    ContestSettings settings = m_appController.settings();
    const QString saved = dialog.savedContestId();
    if (dialog.deletedSelectedContest()) {
        // Der Contest kann jetzt weg sein (selbst angelegt und
        // zurückgesetzt). War er der aktive, muss ein anderer her --
        // sonst steht das Programm ohne Exchange-Zeile da.
        if (settings.activeContestId == saved && !m_appController.findContestDefinition(saved)) {
            const QVector<ContestDefinition>& available = m_appController.availableContestDefinitions();
            settings.activeContestId = available.isEmpty() ? QString() : available.first().id();
            m_appController.setSettings(settings);
            applyActiveContestDefinition();
        }
        return;
    }
    // Ein gerade angelegter Contest ist der, mit dem weitergearbeitet
    // werden soll -- ihn erst noch in "Contest wählen..." suchen zu
    // müssen wäre ein Umweg ohne Zweck.
    if (!saved.isEmpty() && saved != settings.activeContestId && m_appController.findContestDefinition(saved)) {
        settings.activeContestId = saved;
        m_appController.setSettings(settings);
        applyActiveContestDefinition();
    }
}

void MainWindow::openContestPicker()
{
    ContestPickerDialog dialog(m_appController.availableContestDefinitions(), m_appController.settings().activeContestId, this);
    // The locator is asked every time (see the dialog's class comment):
    // prefilled with the current one; the square the settings' exact
    // position lies in is offered when it differs (raw keys, like
    // horizonProfileForOwnStation()).
    QString exactGrid;
    {
        const ContestDatabase& db = m_appController.database();
        if (db.settingValue(QStringLiteral("use_exact_own_location")) == QStringLiteral("1")) {
            bool okLat = false;
            bool okLon = false;
            const double lat = db.settingValue(QStringLiteral("own_exact_latitude")).toDouble(&okLat);
            const double lon = db.settingValue(QStringLiteral("own_exact_longitude")).toDouble(&okLon);
            if (okLat && okLon && (lat != 0.0 || lon != 0.0) && std::fabs(lat) <= 90.0 && std::fabs(lon) <= 180.0) {
                exactGrid = gridSquareFromLatLon(lat, lon).toUpper();
            }
        }
    }
    dialog.setOwnGrid(m_appController.settings().ownGrid, exactGrid);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const QString selectedId = dialog.selectedContestId();
    const QString grid = dialog.ownGrid();
    const bool contestChanged = !selectedId.isEmpty() && selectedId != m_appController.settings().activeContestId;
    const bool gridChanged = isValidGridSquare(grid) && grid != m_appController.settings().ownGrid.trimmed().toUpper();
    if (!contestChanged && !gridChanged) {
        return;
    }
    // Same propagation path SettingsDialog's own contest combo already
    // triggers on accept (see openSettingsDialog() above) -- one way for
    // activeContestId (and the own locator) to change to actually reach
    // the running UI, not two independently-maintained copies of it.
    ContestSettings settings = m_appController.settings();
    if (contestChanged) {
        settings.activeContestId = selectedId;
    }
    if (gridChanged) {
        settings.ownGrid = grid;
    }
    m_appController.setSettings(settings);
    applyActiveContestDefinition();
    // The countdown follows the definition's schedule now, so a contest
    // switch must re-derive it too, not only the settings dialog.
    applyClockSettings();
    applyRotorWidgetSettings();
    refreshLogTable();
    refreshMapWidget();
    refreshSuggestionPanel();
    m_mapWidget->setVisibleRangeKm(m_appController.settings().radiusKm);
    m_rateMeterWidget->setSource(&m_appController.database(), m_appController.settings().activeContestId);
    if (gridChanged) {
        // The terrain and horizon follow the own position too.
        refreshTerrainSectors();
        statusBar()->showMessage(QStringLiteral("Eigener Locator jetzt %1.").arg(grid), 8000);
    }
    updateStatusBar();
}

void MainWindow::exportCabrillo()
{
    const ContestSettings settings = m_appController.settings();
    const ContestDefinition* def = findContestDefinition(settings.activeContestId);
    if (!def) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"), QStringLiteral("Kein aktiver Contest ausgewählt."));
        return;
    }
    // Dieselbe Frage wie beim EDI: der Cabrillo-Roboter rechnet
    // fehlerhafte QSOs genauso gegen.
    if (!confirmExportDespiteLogErrors()) {
        return;
    }

    // Erst die Angaben, die kein QSO beantworten kann (Leistung,
    // Bedienerklasse, Hilfsmittel), dann die Datei -- der Robot liest
    // sie, und falsch angegeben landet das Log in der falschen
    // Wertungsklasse.
    CabrilloExportDialog categoriesDialog(CabrilloCategories::load(m_appController.database()), this);
    if (categoriesDialog.exec() != QDialog::Accepted) {
        return;
    }
    const CabrilloCategories categories = categoriesDialog.categories();
    categories.save(m_appController.database());

    const QString suggested = settings.activeContestId + QStringLiteral(".cbr");
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Cabrillo exportieren"), suggested,
                                                        QStringLiteral("Cabrillo-Log (*.cbr *.log)"));
    if (path.isEmpty()) {
        return;
    }

    CabrilloExporter exporter(m_appController.database());
    const QString text = exporter.exportContest(settings.activeContestId, *def, settings, categories);

    QString writeError;
    if (!writeFileChecked(path, text.toUtf8(), &writeError)) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"),
                              QStringLiteral("Datei konnte nicht geschrieben werden:\n%1").arg(writeError));
        return;
    }

    statusBar()->showMessage(QStringLiteral("Cabrillo-Log exportiert: %1").arg(path), 5000);
}

void MainWindow::exportAdif()
{
    const ContestSettings settings = m_appController.settings();
    if (settings.activeContestId.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"), QStringLiteral("Kein aktiver Contest ausgewählt."));
        return;
    }

    const QString suggested = settings.activeContestId + QStringLiteral(".adi");
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("ADIF exportieren"), suggested,
                                                        QStringLiteral("ADIF-Log (*.adi *.adif)"));
    if (path.isEmpty()) {
        return;
    }

    AdifExporter exporter(m_appController.database());
    const QString text = exporter.exportContest(settings.activeContestId, settings);

    QString writeError;
    if (!writeFileChecked(path, text.toUtf8(), &writeError)) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"),
                              QStringLiteral("Datei konnte nicht geschrieben werden:\n%1").arg(writeError));
        return;
    }

    statusBar()->showMessage(QStringLiteral("ADIF-Log exportiert: %1").arg(path), 5000);
}

// Vor einem Export: hat das Log Fehlerzeilen, wird gefragt. Ein QSO
// ohne Locator oder ohne empfangene Nummer zählt null Punkte, und der
// Roboter rechnet es gegen -- das soll niemand erst erfahren, wenn die
// Auswertung kommt. Warnungen halten nicht auf; die sind zum Ansehen,
// nicht zum Anhalten.
//
// Gibt true zurück, wenn exportiert werden soll.
bool MainWindow::confirmExportDespiteLogErrors()
{
    const ContestSettings settings = m_appController.settings();
    const ContestDefinition* def = findContestDefinition(settings.activeContestId);
    if (!def) {
        return true;
    }
    const QVector<QsoRecord> records = m_appController.database().qsosForContest(settings.activeContestId);
    const LogCheckContext context = logCheckContextFor(*def, settings, records, QDateTime::currentDateTimeUtc());
    const LogCheckResult result = checkLog(records, context);
    if (result.errors == 0) {
        return true;
    }

    QMessageBox box(QMessageBox::Warning, QStringLiteral("Contestprogramm"),
                    QStringLiteral("Das Log hat %1 Fehler.").arg(result.errors), QMessageBox::NoButton, this);
    box.setInformativeText(
        QStringLiteral("%1\n\nEin QSO ohne Locator oder ohne empfangene Nummer zählt null Punkte, und die "
                        "Auswertung rechnet es gegen. Besser vorher ansehen als hinterher erfahren.")
            .arg(result.countsText()));
    QPushButton* checkButton = box.addButton(QStringLiteral("Log prüfen…"), QMessageBox::AcceptRole);
    QPushButton* exportButton = box.addButton(QStringLiteral("Trotzdem exportieren"), QMessageBox::DestructiveRole);
    box.addButton(QStringLiteral("Abbrechen"), QMessageBox::RejectRole);
    box.setDefaultButton(checkButton);
    box.exec();
    if (box.clickedButton() == checkButton) {
        openLogCheckWindow();
        return false;
    }
    return box.clickedButton() == exportButton;
}

void MainWindow::exportEdi()
{
    const ContestSettings settings = m_appController.settings();
    const ContestDefinition* def = findContestDefinition(settings.activeContestId);
    if (!def) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"), QStringLiteral("Kein aktiver Contest ausgewählt."));
        return;
    }
    if (!confirmExportDespiteLogErrors()) {
        return;
    }

    // The dialog writes the files itself (one per band) -- see
    // EdiExportDialog.h; only the confirmation is shown here.
    EdiExportDialog dialog(m_appController.database(), *def, settings, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const QStringList files = dialog.writtenFiles();
    statusBar()->showMessage(QStringLiteral("EDI-Log exportiert: %1").arg(files.join(QStringLiteral(", "))), 8000);
}

void MainWindow::reloadCheckPartialSources()
{
    if (!m_checkPartialWidget) {
        return;
    }
    const ContestSettings settings = m_appController.settings();
    QVector<QPair<QString, QString>> logCalls;
    for (const QsoRecord& record : m_appController.database().qsosForContest(settings.activeContestId)) {
        if (!record.isInvalid) {
            logCalls.append({record.callsign, record.band});
        }
    }
    m_checkPartialIndex.setLogCalls(logCalls);

    // Die Historie: erst die importierte/zwischengespeicherte
    // Locator-Liste, darüber die eigenen früheren Logs. Die eigenen
    // gewinnen bei einem Widerspruch -- Martin, 2026-09-27:
    // "insbesondere ehemalige logs bei ukw sind primär die benchmark".
    // Wer jedes Jahr vom selben Berg fährt, trifft jedes Jahr dieselben
    // Stationen; bis dahin kannte die Vorschlagsliste sie nicht.
    QHash<QString, QString> history = m_appController.database().allImportedLocators();
    const QHash<QString, QString> worked = m_appController.database().allWorkedCallsigns();
    for (auto it = worked.constBegin(); it != worked.constEnd(); ++it) {
        // Ein leerer Locator aus dem eigenen Log darf einen bekannten
        // aus der Liste nicht löschen -- das Rufzeichen zählt trotzdem.
        if (it.value().isEmpty() && history.contains(it.key())) {
            continue;
        }
        history.insert(it.key(), it.value());
    }
    m_checkPartialIndex.setHistoryCalls(history);

    // The SCP list is loaded once from the remembered path; a missing
    // or unreadable file just leaves that source empty (and the panel's
    // status line offering to load one).
    if (!m_scpLoaded) {
        m_scpLoaded = true;
        const QString path = m_appController.database().settingValue(QStringLiteral("scp_file_path"));
        QFile file(path);
        if (!path.isEmpty() && file.open(QIODevice::ReadOnly)) {
            m_checkPartialIndex.setScpCalls(CheckPartialIndex::parseScp(file.readAll()));
        }
    }
    // Dieselbe Regel für die Länderliste: einmal vom gemerkten Pfad,
    // eine fehlende Datei lässt sie eben leer.
    if (!m_countryListLoaded) {
        m_countryListLoaded = true;
        const QString countryPath = m_appController.database().settingValue(QStringLiteral("cty_file_path"));
        QFile countryFile(countryPath);
        if (!countryPath.isEmpty() && countryFile.open(QIODevice::ReadOnly)) {
            m_appController.countryIndex().loadFromCty(countryFile.readAll());
        }
    }
    const QString scpPath = m_appController.database().settingValue(QStringLiteral("scp_file_path"));
    m_checkPartialWidget->setSources(m_checkPartialIndex.scpCount(),
                                     m_checkPartialIndex.scpCount() > 0 ? QFileInfo(scpPath).fileName() : QString(),
                                     m_checkPartialIndex.historyCount(), m_checkPartialIndex.seenCount());
    refreshCheckPartial();
}

void MainWindow::refreshCheckPartial()
{
    if (!m_checkPartialWidget) {
        return;
    }
    const QString fragment = m_unifiedLog->callsign();
    const QVector<CheckPartialMatch> treffer = m_checkPartialIndex.matches(fragment, m_currentBand);
    m_checkPartialWidget->setMatches(fragment, treffer);
    // Und in einer Zeile unter den Eingabefeldern (feste Ansichten).
    QStringList aehnlich;
    for (const CheckPartialMatch& t : treffer) {
        if (t.callsign.compare(fragment, Qt::CaseInsensitive) == 0) {
            continue;
        }
        aehnlich << t.callsign;
        if (aehnlich.size() >= 3) {
            break;
        }
    }
    m_unifiedLog->setzeAehnliche(aehnlich);
}

// Eine veröffentlichte Ergebnisliste einlesen: Rufzeichen und der
// Locator, von dem die Station gefahren ist. Der ÖVSV-Auswerteserver
// (ukwauswertung.oevsv.at) gibt sie je Contest als CSV aus, und andere
// Auswertungen tun Ähnliches -- der Leser erkennt die beiden Spalten
// an ihren Überschriften, gleich an welcher Stelle sie stehen (siehe
// CallsignLocatorLookup::parseCsv).
void MainWindow::importResultsCsv()
{
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Ergebnisliste eines Contests einlesen"), QString(),
        QStringLiteral("Ergebnislisten (*.csv *.txt);;Alle Dateien (*)"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    const CallsignLocatorLookup::ImportSummary summary =
        m_appController.callsignLocatorLookup().importCsvFile(path, &error);
    if (summary.imported == 0 && summary.skipped == 0 && !error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"),
                              QStringLiteral("Datei konnte nicht gelesen werden:\n%1").arg(error));
        return;
    }
    if (summary.imported == 0) {
        QMessageBox::information(
            this, QStringLiteral("Contestprogramm"),
            QStringLiteral("Keine Zeile mit Rufzeichen und Locator gefunden (%1 Zeilen überlesen).\n\n"
                            "Erwartet wird eine Liste mit Überschriften, in der eine Spalte das Rufzeichen "
                            "(\"Call\", \"Rufzeichen\") und eine den Locator (\"WWL\", \"Locator\", \"Grid\") "
                            "benennt -- so gibt sie der ÖVSV-Auswerteserver aus.")
                .arg(summary.skipped));
        return;
    }
    // Die Vorschlagsliste liest die Tabelle beim nächsten Aufbau; ein
    // frisch importierter Name soll aber sofort vorgeschlagen werden.
    reloadCheckPartialSources();
    QMessageBox::information(
        this, QStringLiteral("Contestprogramm"),
        QStringLiteral("%1 Stationen mit Locator übernommen, %2 Zeilen überlesen.\n\n"
                        "Mehrere Listen nacheinander einlesen geht -- am besten von der ältesten zur "
                        "neuesten, denn bei einer Station, die inzwischen von einem anderen Berg fährt, "
                        "gilt die zuletzt eingelesene Liste.")
            .arg(summary.imported)
            .arg(summary.skipped));
}

void MainWindow::importOldLogs()
{
    // Old contest logs from any program (EDI is what the robots took,
    // ADIF is what every logger exports) feed the locator memory --
    // N1MM+'s Call History, grown from what was actually worked. Only
    // call + locator are taken; nothing is logged as a QSO.
    const QStringList paths = QFileDialog::getOpenFileNames(
        this, QStringLiteral("Alte Logs (EDI/ADIF)"), QString(),
        QStringLiteral("Contest-Logs (*.edi *.adi *.adif);;Alle Dateien (*)"));
    if (paths.isEmpty()) {
        return;
    }
    int imported = 0;
    int withoutGrid = 0;
    QStringList unreadable;
    for (const QString& path : paths) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            unreadable << QFileInfo(path).fileName();
            continue;
        }
        const QVector<ImportedQso> qsos = LogFileReader::parse(file.readAll(), path);
        if (qsos.isEmpty()) {
            unreadable << QFileInfo(path).fileName();
            continue;
        }
        for (const ImportedQso& qso : qsos) {
            if (isValidGridSquare(qso.grid)) {
                m_appController.database().upsertImportedLocator(qso.callsign, qso.grid);
                ++imported;
            } else {
                ++withoutGrid;
            }
        }
    }
    reloadCheckPartialSources();
    QString summary = QStringLiteral("%1 Rufzeichen mit Locator übernommen").arg(imported);
    if (withoutGrid > 0) {
        summary += QStringLiteral(", %1 ohne Locator übersprungen").arg(withoutGrid);
    }
    if (!unreadable.isEmpty()) {
        summary += QStringLiteral("\nNicht lesbar (kein EDI/ADIF?): %1").arg(unreadable.join(QStringLiteral(", ")));
    }
    QMessageBox::information(this, QStringLiteral("Contestprogramm"), summary);
}

void MainWindow::loadScpFile()
{
    const QString previous = m_appController.database().settingValue(QStringLiteral("scp_file_path"));
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("SCP-Liste laden"), previous,
                                                      QStringLiteral("Super-Check-Partial-Listen (*.scp *.txt *.dta);;Alle Dateien (*)"));
    if (path.isEmpty()) {
        return;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"),
                             QStringLiteral("SCP-Liste konnte nicht gelesen werden:\n%1").arg(file.errorString()));
        return;
    }
    const QStringList calls = CheckPartialIndex::parseScp(file.readAll());
    if (calls.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"),
                             QStringLiteral("In dieser Datei steht kein Rufzeichen (erwartet: eines je Zeile, # für Kommentare)."));
        return;
    }
    m_checkPartialIndex.setScpCalls(calls);
    m_appController.database().setSettingValue(QStringLiteral("scp_file_path"), path);
    m_checkPartialWidget->setSources(m_checkPartialIndex.scpCount(), QFileInfo(path).fileName(),
                                     m_checkPartialIndex.historyCount(), m_checkPartialIndex.seenCount());
    refreshCheckPartial();
    statusBar()->showMessage(QStringLiteral("SCP-Liste geladen: %1 Rufzeichen aus %2").arg(calls.size()).arg(QFileInfo(path).fileName()), 5000);
}

void MainWindow::loadCountryFile()
{
    const QString previous = m_appController.database().settingValue(QStringLiteral("cty_file_path"));
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Länderliste laden"), previous,
                                                      QStringLiteral("Länderlisten (cty.dat *.dat);;Alle Dateien (*)"));
    if (path.isEmpty()) {
        return;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"),
                             QStringLiteral("Länderliste konnte nicht gelesen werden:\n%1").arg(file.errorString()));
        return;
    }
    QString error;
    if (!m_appController.countryIndex().loadFromCty(file.readAll(), &error)) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"), error);
        return;
    }
    m_appController.database().setSettingValue(QStringLiteral("cty_file_path"), path);
    // Die Liste beantwortet drei Fragen auf einmal: wo eine Station
    // steht (Karte), welches Land sie ist (Multiplikator) und wie viele
    // davon schon im Log sind (Rate-Kachel).
    refreshMapWidget();
    refreshMultiplierAndFeedScores();
    m_rateMeterWidget->refresh();
    statusBar()->showMessage(QStringLiteral("Länderliste geladen: %1 Länder, %2 Präfixe aus %3")
                                 .arg(m_appController.countryIndex().countryCount())
                                 .arg(m_appController.countryIndex().prefixCount())
                                 .arg(QFileInfo(path).fileName()),
                             5000);
}

// Wo eine Station auf der Karte steht. Der getauschte Locator zuerst --
// er ist die genaue Angabe. Fehlt er (auf Kurzwelle immer), tritt der
// Mittelpunkt des Landes an seine Stelle, sofern eine Länderliste
// geladen ist. Das ist eine grobe Angabe, und die Karte zeichnet sie
// auch anders (siehe MapWidget::Station::approximate) -- ins Log kommt
// sie nie.
QString MainWindow::mapGridForCallsign(const QString& callsign, const QString& knownGrid, bool* approximate) const
{
    if (approximate) {
        *approximate = false;
    }
    if (isValidGridSquare(knownGrid)) {
        return knownGrid;
    }
    const CountryEntry country = m_appController.countryIndex().lookup(callsign);
    if (!country.isValid()) {
        return QString();
    }
    if (approximate) {
        *approximate = true;
    }
    return gridSquareFromLatLon(country.latitudeDeg, country.longitudeDeg);
}

void MainWindow::handleHistoryTimeEditRequested(int qsoId, const QString& newText)
{
    const auto current = m_appController.database().qsoById(qsoId);
    if (!current) {
        return;
    }
    const QDateTime original = QDateTime::fromString(current->timestampUtc, Qt::ISODate);
    const QString text = newText.trimmed();
    // "HH:mm" / "HH:mm:ss" keep the QSO's own date; a full
    // "yyyy-MM-dd HH:mm[:ss]" sets both. Anything else is refused with
    // the accepted forms spelled out, and the row keeps its old time.
    QDateTime corrected;
    for (const char* timeOnly : {"HH:mm", "HH:mm:ss"}) {
        const QTime t = QTime::fromString(text, QString::fromLatin1(timeOnly));
        if (t.isValid() && original.isValid()) {
            corrected = QDateTime(original.date(), t, QTimeZone::UTC);
            break;
        }
    }
    if (!corrected.isValid()) {
        for (const char* full : {"yyyy-MM-dd HH:mm", "yyyy-MM-dd HH:mm:ss"}) {
            const QDateTime dt = QDateTime::fromString(text, QString::fromLatin1(full));
            if (dt.isValid()) {
                corrected = QDateTime(dt.date(), dt.time(), QTimeZone::UTC);
                break;
            }
        }
    }
    if (!corrected.isValid()) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"),
                             QStringLiteral("Zeit nicht verstanden: \"%1\"\nErlaubt: HH:MM (UTC, Datum bleibt) "
                                            "oder YYYY-MM-DD HH:MM.").arg(text));
        return;
    }
    const QString iso = corrected.toString(Qt::ISODate);
    QString error;
    if (!m_appController.database().updateQsoTimestamp(qsoId, iso, &error)) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"),
                              QStringLiteral("QSO konnte nicht aktualisiert werden:\n%1").arg(error));
        return;
    }
    QsoRecord updated = *current;
    updated.timestampUtc = iso;
    m_logModel->updateRecord(updated);
    // The rate windows and the EDI TDate span both read the timestamp,
    // and which of two QSOs with the same station is the dupe is a
    // question of time order.
    m_rateMeterWidget->refresh();
    rescoreDupes();
}

int MainWindow::rescoreDupes()
{
    const ContestSettings settings = m_appController.settings();
    const ContestDefinition* def = findContestDefinition(settings.activeContestId);
    if (!def || !m_logModel) {
        return 0;
    }
    const QVector<QsoRecord> records = m_appController.database().qsosForContest(settings.activeContestId);
    const QVector<DupeFlagChange> changes = recomputeDupeFlags(records, def->dupeScope());
    int applied = 0;
    for (const DupeFlagChange& change : changes) {
        QString error;
        if (!m_appController.database().setQsoDupe(change.qsoId, change.isDupe, &error)) {
            meldeFehler(QStringLiteral("Dupe-Status konnte nicht gespeichert werden: %1").arg(error), 20000);
            continue;
        }
        // Patched row by row, never a model reset: this runs from a
        // history-cell edit whose editor may still be mid-commit (see
        // UnifiedFeedModel::setLogModel's own note on that).
        if (const auto refreshed = m_appController.database().qsoById(change.qsoId)) {
            m_logModel->updateRecord(*refreshed);
        }
        ++applied;
    }
    if (applied > 0) {
        m_rateMeterWidget->refresh();
        statusBar()->showMessage(QStringLiteral("Dupe-Status von %1 QSO%2 nach der Korrektur angepasst")
                                     .arg(applied).arg(applied == 1 ? QString() : QStringLiteral("s")), 8000);
    }
    return applied;
}

void MainWindow::archiveActiveContest()
{
    // The contest is over (or the test QSOs from the dry run are in the
    // way): move everything logged under the active contest id to an
    // archive id, so the next contest with the same definition starts
    // at 001 with no dupes against last year and a clean EDI -- N1MM's
    // "New log in database", DXLog's new file, without a second file.
    // The old QSOs stay in the database: locator memory and backups
    // keep them, nothing is deleted.
    const ContestSettings settings = m_appController.settings();
    const QString contestId = settings.activeContestId;
    if (contestId.isEmpty()) {
        return;
    }
    ContestDatabase& db = m_appController.database();
    const QVector<QsoRecord> records = db.qsosForContest(contestId);
    if (records.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("Contestprogramm"),
                                 QStringLiteral("Das Log des aktiven Contests ist leer -- nichts zu archivieren."));
        return;
    }
    QString lastDate = QStringLiteral("undatiert");
    for (const QsoRecord& record : records) {
        const QDateTime ts = QDateTime::fromString(record.timestampUtc, Qt::ISODate);
        if (ts.isValid()) {
            const QString date = ts.toUTC().date().toString(Qt::ISODate);
            if (lastDate == QStringLiteral("undatiert") || date > lastDate) {
                lastDate = date;
            }
        }
    }
    QString archiveId = QStringLiteral("%1@%2").arg(contestId, lastDate);
    // A second archive on the same day gets a suffix rather than merging
    // into the first.
    const QStringList existing = db.contestIdsInLog();
    for (int n = 2; existing.contains(archiveId); ++n) {
        archiveId = QStringLiteral("%1@%2-%3").arg(contestId, lastDate).arg(n);
    }
    // Martin, 2026-09-23: "werde ich gefragt, ob ich das alte löschen
    // mag. ich sagte nein, aber die logs bleiben bestehen." Genau das
    // war der Fehler -- nicht in der Mechanik, im Text. Die Frage hieß
    // "Jetzt archivieren?" mit Ja/Nein, und "archivieren" las sich wie
    // "wegwerfen". Er wollte ein leeres Log und die alten QSOs behalten
    // -- also genau das, was Ja getan hätte.
    //
    // Jetzt steht in der ersten Zeile, was der Menüpunkt verspricht,
    // und auf dem Knopf steht die Handlung statt "Ja". Dass nichts
    // gelöscht wird, kommt vor allem anderen.
    QMessageBox box(QMessageBox::Question, QStringLiteral("Contestprogramm"),
                    QStringLiteral("Neues Log beginnen?"), QMessageBox::NoButton, this);
    box.setInformativeText(
        QStringLiteral("Gelöscht wird nichts: die %1 QSOs des Contests „%2“ wandern ins Archiv „%3“ und "
                       "bleiben in der Datenbank -- für das Locator-Gedächtnis, die Sicherungen und einen "
                       "späteren Export.\n\n"
                       "Danach beginnt das Log leer: Seriennummern ab 001, keine Dupes gegen die alten QSOs.\n\n"
                       "EDI oder ADIF des alten Logs vorher exportieren -- der Export kennt danach nur noch "
                       "das leere Log.")
            .arg(records.size())
            .arg(contestId, archiveId));
    // Und in derselben Frage: auf welchen Bändern wird gefahren?
    // Martin, 2026-09-28: "beim start des contest soll ich dies ggf.
    // zusätzlich anführen, sprich ich muss gefragt werden. standard
    // nicht." Der IARU-R1-Contest kennt sieben Bänder, gefahren wird
    // meist eines -- und eine Bandspalte, in der überall dasselbe
    // steht, sagt nichts.
    //
    // Bewusst IN diesem Dialog, nicht als zweiter danach: ein zweiter
    // modaler Dialog im selben Ablauf bleibt in jedem Prüfstand stehen,
    // der den ersten wegklickt, und hängt damit die CI auf (so schon
    // einmal passiert, siehe den Linux-Hänger vom 2026-09-09). Und für
    // den Bediener ist eine Frage besser als zwei.
    QList<QCheckBox*> bandBoxes;
    const ContestDefinition* startDef = findContestDefinition(contestId);
    if (startDef && startDef->bands().size() >= 2) {
        auto* gruppe = new QGroupBox(QStringLiteral("Bänder in diesem Contest"), &box);
        gruppe->setObjectName(QStringLiteral("newLogBandGroup"));
        auto* gruppenLayout = new QVBoxLayout(gruppe);
        auto* hinweis = new QLabel(
            QStringLiteral("Nur die angekreuzten bekommen im Log eine eigene Spalte und eine eigene "
                           "Auswertung. Bleibt es bei einem, spart sich das Log die Spalte."),
            gruppe);
        hinweis->setWordWrap(true);
        gruppenLayout->addWidget(hinweis);
        const QStringList bisher = m_appController.settings().activeBands;
        for (const QString& band : startDef->bands()) {
            auto* kasten = new QCheckBox(QStringLiteral("%1 MHz").arg(band), gruppe);
            kasten->setObjectName(QStringLiteral("newLogBand_%1").arg(band));
            // Vorbelegt: was zuletzt galt -- und beim ersten Mal genau
            // das Band, auf dem gerade gearbeitet wird. Also eines.
            kasten->setChecked(bisher.isEmpty() ? (band == m_currentBand) : bisher.contains(band));
            gruppenLayout->addWidget(kasten);
            bandBoxes.append(kasten);
        }
        if (auto* grid = qobject_cast<QGridLayout*>(box.layout())) {
            grid->addWidget(gruppe, grid->rowCount(), 0, 1, grid->columnCount());
        }
    }

    QPushButton* startButton = box.addButton(QStringLiteral("Neues Log beginnen"), QMessageBox::AcceptRole);
    box.addButton(QStringLiteral("Abbrechen"), QMessageBox::RejectRole);
    box.setDefaultButton(startButton);
    box.exec();
    if (box.clickedButton() != startButton) {
        // Ohne Rückmeldung sähe ein Abbruch genauso aus wie ein Fehler.
        statusBar()->showMessage(QStringLiteral("Abgebrochen -- das Log läuft weiter, nichts wurde verschoben."),
                                  6000);
        return;
    }
    QString error;
    const int moved = db.archiveContest(contestId, archiveId, &error);
    if (moved < 0) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"),
                             QStringLiteral("Archivieren fehlgeschlagen:\n%1").arg(error));
        return;
    }
    // Die Bandwahl aus dem Dialog übernehmen. Keines angekreuzt heißt
    // nicht "gar keines": dann gelten wieder alle, sonst ließe sich
    // nichts mehr sinnvoll loggen.
    if (!bandBoxes.isEmpty()) {
        QStringList gewaehlt;
        for (QCheckBox* kasten : bandBoxes) {
            if (kasten->isChecked()) {
                gewaehlt << kasten->objectName().mid(QStringLiteral("newLogBand_").size());
            }
        }
        // Eigener Name: diese Funktion hat weiter oben schon ein
        // `settings` (der Stand VOR dem Archivieren).
        ContestSettings mitNeuenBaendern = m_appController.settings();
        mitNeuenBaendern.activeBands = gewaehlt;
        m_appController.setSettings(mitNeuenBaendern);
    }
    // Everything that reads the active contest's QSOs, same sequence
    // openContestPicker() uses after a contest switch.
    applyActiveContestDefinition();
    refreshMultiplierAndFeedScores();
    refreshLogTable();
    refreshMapWidget();
    refreshSuggestionPanel();
    refreshBandmap();
    m_rateMeterWidget->setSource(&db, contestId);
    updateStatusBar();
    if (LogBackup* backup = m_appController.logBackup()) {
        backup->backupNow(true);
    }
    statusBar()->showMessage(QStringLiteral("%1 QSOs archiviert unter %2 -- Log ist leer").arg(moved).arg(archiveId), 10000);
}

void MainWindow::adjustCwSpeed(int deltaWpm)
{
    ContestSettings settings = m_appController.settings();
    settings.cwSpeedWpm = std::clamp(settings.cwSpeedWpm + deltaWpm, 5, 60);
    m_appController.setSettings(settings);
    m_appController.rigctldClient().setKeyerSpeed(settings.cwSpeedWpm);
    statusBar()->showMessage(QStringLiteral("CW %1 WpM").arg(settings.cwSpeedWpm), 2000);
}

void MainWindow::backupLogNow()
{
    LogBackup* backup = m_appController.logBackup();
    if (!backup) {
        return;
    }
    QString error;
    const QString path = backup->backupNow(true, &error);
    if (path.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"),
                             QStringLiteral("Log-Sicherung fehlgeschlagen:\n%1").arg(error));
        return;
    }
    statusBar()->showMessage(QStringLiteral("Log gesichert: %1").arg(path), 8000);
}

void MainWindow::chooseBackupMirror()
{
    LogBackup* backup = m_appController.logBackup();
    if (!backup) {
        return;
    }
    const QString chosen = QFileDialog::getExistingDirectory(
        this, QStringLiteral("Zweiter Sicherungsordner (USB-Stick, Cloud-Ordner)"),
        backup->mirrorDirectory().isEmpty() ? QDir::homePath() : backup->mirrorDirectory());
    if (chosen.isEmpty()) {
        return;
    }
    // Markierung auf dem Datenträger anlegen, bevor irgendetwas
    // kopiert wird: an ihr erkennt mirror() später, dass der Ordner
    // noch derselbe ist (siehe LogBackup::prepareMirrorDirectory).
    QString markeFehler;
    if (!backup->prepareMirrorDirectory(chosen, &markeFehler)) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"),
                              QStringLiteral("Der zweite Sicherungsordner lässt sich nicht einrichten:\n%1\n\n%2")
                                  .arg(chosen, markeFehler));
        return;
    }
    backup->setMirrorDirectory(chosen);
    m_appController.database().setSettingValue(QStringLiteral("backup_mirror_dir"), chosen);
    // A first copy right away, so the stick is never empty.
    QString error;
    const QString path = backup->backupNow(true, &error);
    if (path.isEmpty()) {
        meldeFehler(QStringLiteral("Zweiter Sicherungsordner: %1 — Sicherung fehlgeschlagen: %2").arg(chosen, error), 15000);
        return;
    }
    statusBar()->showMessage(QStringLiteral("Zweiter Sicherungsordner: %1 — Log gesichert.").arg(chosen), 8000);
}

void MainWindow::clearBackupMirror()
{
    LogBackup* backup = m_appController.logBackup();
    if (!backup) {
        return;
    }
    backup->setMirrorDirectory(QString());
    m_zweiterOrtFehlt = false;
    aktualisiereSicherungsAnzeige();
    m_appController.database().setSettingValue(QStringLiteral("backup_mirror_dir"), QString());
    statusBar()->showMessage(QStringLiteral("Zweiter Sicherungsordner entfernt — Sicherungen nur noch neben der Datenbank."), 8000);
}

// Aus dem Journal zurückholen: die ADIF-Datei einlesen und jedes QSO,
// das noch nicht im Log steht, ergänzen. Bewusst ERGÄNZEND und nicht
// ersetzend -- wer das hier braucht, hat schon genug verloren; ein
// Werkzeug, das dabei auch noch etwas löscht, wäre das Letzte.
//
// Erkannt wird ein schon vorhandenes QSO an Rufzeichen + Band + Zeit.
// Zwei echte QSOs mit derselben Station auf demselben Band in
// derselben Minute gibt es im UKW-Contest nicht.
void MainWindow::restoreFromJournal()
{
    QsoJournal* journal = m_appController.qsoJournal();
    const QString vorschlag = journal ? journal->pfad() : QString();
    const QString pfad = QFileDialog::getOpenFileName(
        this, QStringLiteral("Journal wählen"), vorschlag,
        QStringLiteral("Journal/ADIF (*.adi *.adif);;Alle Dateien (*)"));
    if (pfad.isEmpty()) {
        return;
    }
    QFile datei(pfad);
    if (!datei.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"),
                              QStringLiteral("Das Journal lässt sich nicht lesen:\n%1").arg(datei.errorString()));
        return;
    }
    const QVector<ImportedQso> gelesen = LogFileReader::parse(datei.readAll(), pfad);
    datei.close();
    if (gelesen.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("Contestprogramm"),
                                  QStringLiteral("In dieser Datei steht kein QSO."));
        return;
    }

    const QString contestId = m_appController.settings().activeContestId;
    ContestDatabase& db = m_appController.database();
    const QVector<QsoRecord> vorhandene = db.qsosForContest(contestId);
    QSet<QString> bekannt;
    for (const QsoRecord& q : vorhandene) {
        bekannt.insert(QStringLiteral("%1|%2|%3").arg(q.callsign.toUpper(), q.band,
                                                       q.timestampUtc.left(16)));
    }

    int ergaenzt = 0;
    int uebersprungen = 0;
    int gescheitert = 0;
    QString letzterFehler;
    for (const ImportedQso& q : gelesen) {
        if (q.callsign.isEmpty() || q.timestampUtc.isEmpty()) {
            ++uebersprungen;
            continue;
        }
        const QString schluessel =
            QStringLiteral("%1|%2|%3").arg(q.callsign.toUpper(), q.band, q.timestampUtc.left(16));
        if (bekannt.contains(schluessel)) {
            ++uebersprungen;
            continue;
        }
        QsoRecord r;
        r.callsign = q.callsign.toUpper();
        r.band = q.band;
        r.mode = q.mode;
        r.timestampUtc = q.timestampUtc;
        // Achtstellige Locatoren ("JN58SD12") stehen in vielen
        // ADIF-Dateien. Unverändert übernommen zählt das QSO null
        // Punkte (core/Maidenhead.h rechnet mit vier oder sechs
        // Stellen) und die Abgabedatei trägt eine Spalte, die das
        // Format nicht kennt. Die ersten sechs Stellen stimmen, also
        // zurechtgebogen; was gar kein Locator ist, bleibt stehen, wie
        // es dasteht -- die Logprüfung meldet es dann als
        // "bad_locator", und das soll sie auch.
        if (const std::optional<QString> grid = normalizedGridSquare(q.grid)) {
            r.gridSquare = *grid;
        } else {
            r.gridSquare = q.grid.trimmed().toUpper();
        }
        r.rstSent = q.rstSent;
        r.rstRcvd = q.rstRcvd;
        if (q.serialSent > 0) {
            r.serialSent = q.serialSent;
        }
        if (q.serialRcvd > 0) {
            r.serialRcvd = q.serialRcvd;
        }
        // Der getauschte Text, soweit die Datei ihn trägt: das eigene
        // Journal tut es (STX_STRING/SRX_STRING), und ohne ihn blieben
        // die Austauschspalten im wiederhergestellten Log leer.
        r.exchangeSent = q.exchangeSent;
        r.exchangeRcvd = q.exchangeRcvd;
        r.contestId = contestId;
        r.source = QStringLiteral("journal");
        if (db.insertQso(r)) {
            bekannt.insert(schluessel);
            ++ergaenzt;
        } else {
            // Nicht verschlucken: ein QSO, das die Datenbank abweist,
            // zählte vorher weder als ergänzt noch als übersprungen --
            // es fehlte am Ende einfach, und niemand sagte es.
            ++gescheitert;
            if (letzterFehler.isEmpty()) {
                letzterFehler = db.lastError();
            }
        }
    }
    // Derselbe Weg, den auch Löschen und Korrigieren nehmen: Tabelle,
    // Punkte, Vorschau und die eigene nächste Nummer ziehen nach.
    refreshAfterLogChange();
    QString bericht = QStringLiteral("Aus dem Journal ergänzt: %1 QSO(s).\nSchon vorhanden oder unbrauchbar: %2.")
                           .arg(ergaenzt)
                           .arg(uebersprungen);
    if (gescheitert > 0) {
        bericht += QStringLiteral("\n\nNicht gespeichert: %1 QSO(s) -- die Datenbank hat sie abgewiesen:\n%2")
                       .arg(gescheitert)
                       .arg(letzterFehler);
    }
    QMessageBox::information(this, QStringLiteral("Contestprogramm"), bericht);
}

void MainWindow::restoreBackup()
{
    LogBackup* backup = m_appController.logBackup();
    if (!backup) {
        return;
    }
    BackupRestoreDialog dialog(LogBackup::listBackups(backup->directory()), this);
    if (dialog.exec() != QDialog::Accepted || dialog.selectedPath().isEmpty()) {
        return;
    }
    const QString chosen = dialog.selectedPath();
    const auto answer = QMessageBox::question(
        this, QStringLiteral("Contestprogramm"),
        QStringLiteral("Das Log wird auf den Stand dieser Sicherung zurückgesetzt:\n%1\n\nDer jetzige Stand wird "
                       "vorher gesichert, das Programm startet danach neu. Fortfahren?")
            .arg(QFileInfo(chosen).fileName()),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) {
        return;
    }
    QString error;
    if (!performRestore(chosen, &error)) {
        QMessageBox::warning(this, QStringLiteral("Contestprogramm"),
                             QStringLiteral("Wiederherstellen fehlgeschlagen, nichts geändert:\n%1").arg(error));
    }
}

bool MainWindow::performRestore(const QString& backupPath, QString* errorOut)
{
    LogBackup* backup = m_appController.logBackup();
    if (!backup) {
        return false;
    }
    // The state being replaced becomes the newest backup, so a wrong
    // pick can be undone the same way.
    QString error;
    if (backup->backupNow(true, &error).isEmpty()) {
        if (errorOut) {
            *errorOut = QStringLiteral("Der jetzige Stand konnte nicht gesichert werden: %1").arg(error);
        }
        return false;
    }
    const QString live = m_appController.database().filePath();
    m_appController.database().close();
    const bool ok = restoreDatabaseFile(backupPath, live, &error);
    if (!ok && errorOut) {
        *errorOut = error;
    }
    // Restart either way: the connection is closed, a fresh process on
    // whatever file is there now is the only sane state.
    emit restartRequested();
    return ok;
}

void MainWindow::openEsmTemplatesDialog()
{
    ContestSettings settings = m_appController.settings();
    EsmTemplates current;
    current.cq = settings.esmCq;
    current.runExchange = settings.esmRunExchange;
    current.tu = settings.esmTu;
    current.myCall = settings.esmMyCall;
    current.spExchange = settings.esmSpExchange;
    EsmTemplatesDialog dialog(current, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const EsmTemplates edited = dialog.templates();
    settings.esmCq = edited.cq;
    settings.esmRunExchange = edited.runExchange;
    settings.esmTu = edited.tu;
    settings.esmMyCall = edited.myCall;
    settings.esmSpExchange = edited.spExchange;
    m_appController.setSettings(settings);
}

void MainWindow::refreshBandmap()
{
    if (!m_bandmapWidget) {
        return;
    }
    const ContestSettings settings = m_appController.settings();
    const ContestDefinition* def = findContestDefinition(settings.activeContestId);
    const QStringList dupeScope = def ? def->dupeScope()
                                      : QStringList{QStringLiteral("callsign"), QStringLiteral("band"), QStringLiteral("mode")};
    QVector<BandmapSpot> spots = m_bandmapModel.spotsForBand(m_currentBand, QDateTime::currentDateTimeUtc());
    MultiplierTracker& tracker = m_appController.multiplierTracker();
    for (BandmapSpot& spot : spots) {
        spot.worked = m_appController.dupeChecker().isDupe(spot.callsign, m_currentBand, m_currentMode,
                                                          settings.activeContestId, dupeScope);
        // Ein Spot, der einen fehlenden Multiplikator brächte, ist mehr
        // wert als ein QSO -- die Bandmap sagt es, wie N1MM und DXLog.
        const ContestDefinition* mdef = findContestDefinition(settings.activeContestId);
        spot.neededMultiplier = mdef && mdef->hasMultipliers() && !spot.worked && !m_currentBand.isEmpty()
            && tracker.isNeededMultiplier(m_currentBand, spot.grid, spot.callsign);
    }
    m_bandmapWidget->setBand(m_currentBand);
    m_bandmapWidget->setOwnFrequencyHz(currentRfFrequencyHz());
    m_bandmapWidget->setSpots(spots);
}

void MainWindow::refreshScoreboard()
{
    if (!m_scoreboard) {
        return;
    }
    const ContestSettings settings = m_appController.settings();
    // Abgeschaltet: dann braucht der Scoreboard-Sender weder die
    // Einstellungen noch das Log. Das Lesen des ganzen Logs kostete
    // bei 1 200 QSOs rund 25 ms -- nach jedem geloggten QSO, für
    // niemanden (gemessen 2026-10-16,
    // tests/test_enter_am_contestende.cpp).
    if (!settings.scoreboardEnabled || settings.scoreboardUrl.trimmed().isEmpty()) {
        ScoreboardConfig aus;
        aus.enabled = false;
        m_scoreboard->setConfig(aus);
        return;
    }
    const ContestDefinition* def = findContestDefinition(settings.activeContestId);
    ScoreboardConfig config;
    config.enabled = settings.scoreboardEnabled;
    config.url = QUrl(settings.scoreboardUrl);
    config.username = settings.scoreboardUsername;
    config.password = settings.scoreboardPassword;
    config.intervalMinutes = settings.scoreboardIntervalMinutes;
    config.contestName = settings.scoreboardContestName.isEmpty() ? settings.activeContestId : settings.scoreboardContestName;
    config.callsign = settings.ownCallsign;
    config.grid = settings.ownGrid;
    EdiStationInfo station;
    station.loadFrom(m_appController.database());
    config.club = station.club;
    config.scoring = def ? def->scoring() : QStringLiteral("distance_km");
    config.bandOrder = def ? def->bands() : QStringList();
    m_scoreboard->setConfig(config);
    m_scoreboard->setRecords(m_appController.database().qsosForContest(settings.activeContestId));
}

void MainWindow::openScoreboardDialog()
{
    ContestSettings settings = m_appController.settings();
    ScoreboardDialog dialog(settings, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    dialog.applyTo(settings);
    m_appController.setSettings(settings);
    refreshScoreboard();
}

void MainWindow::postScoreNow()
{
    refreshScoreboard();
    QString error;
    if (!m_scoreboard->postNow(&error)) {
        QMessageBox::information(this, QStringLiteral("Contestprogramm"),
                                 error.isEmpty() ? QStringLiteral("Online-Scoreboard ist nicht eingeschaltet "
                                                                  "(Datei > Online-Scoreboard...).")
                                                 : error);
    }
}

void MainWindow::reloadSkeds()
{
    if (!m_skedPanel) {
        return;
    }
    m_skeds = m_appController.database().skedsForContest(m_appController.settings().activeContestId);
    refreshSkeds();
}

void MainWindow::refreshSkeds()
{
    if (!m_skedPanel) {
        return;
    }
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const ContestSettings settings = m_appController.settings();
    static const QStringList kCallBandScope{QStringLiteral("callsign"), QStringLiteral("band")};
    bool changed = false;
    for (Sked& sked : m_skeds) {
        if (sked.state != Sked::State::Open) {
            continue;
        }
        // Worked on that band since the sked was made: done -- the log
        // closes the sked, nobody has to tick it off.
        const QString band = sked.band.isEmpty() ? m_currentBand : sked.band;
        if (m_appController.dupeChecker().isDupe(sked.callsign, band, QString(), settings.activeContestId, kCallBandScope)) {
            sked.state = Sked::State::Done;
            m_appController.database().updateSkedState(sked.id, Sked::State::Done);
            changed = true;
        } else if (SkedRules::isOverdue(sked, now)) {
            sked.state = Sked::State::Missed;
            m_appController.database().updateSkedState(sked.id, Sked::State::Missed);
            changed = true;
        }
    }
    Q_UNUSED(changed);
    // One alarm per sked, two minutes ahead: status line + the system
    // beep -- the operator is on the radio, not on the screen.
    if (const Sked* next = SkedRules::nextOpen(m_skeds, now)) {
        const qint64 secs = now.secsTo(next->timeUtc);
        if (secs <= SkedRules::kAlarmBeforeSecs && !m_skedAlarmed.contains(next->id)) {
            m_skedAlarmed.insert(next->id);
            statusBar()->showMessage(QStringLiteral("SKED %1 %2 MHz %3 UTC -- %4")
                                         .arg(next->callsign)
                                         .arg(next->freqHz / 1000000.0, 0, 'f', 3)
                                         .arg(next->timeUtc.time().toString(QStringLiteral("HH:mm")))
                                         .arg(secs > 0 ? QStringLiteral("in %1 min").arg((secs + 30) / 60) : QStringLiteral("jetzt")),
                                     60000);
            QApplication::beep();
        }
    }
    m_skedPanel->setSkeds(m_skeds, now);
}

void MainWindow::addSkedFromEntry(const QString& callsign, const QString& grid, const QString& qrgText, const QString& timeText)
{
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const auto time = SkedRules::parseManualTime(timeText, now);
    if (!time) {
        meldeFehler(QStringLiteral("Sked-Zeit nicht verstanden: \"%1\" (UTC HH:MM oder +Minuten)").arg(timeText), 6000);
        return;
    }
    Sked sked;
    sked.callsign = callsign.trimmed().toUpper();
    sked.grid = grid.trimmed().toUpper();
    if (sked.grid.isEmpty()) {
        sked.grid = m_appController.database().lastKnownGridForCallsign(sked.callsign).value_or(QString());
    }
    if (const auto hz = SkedRules::parseFrequencyHz(qrgText)) {
        sked.freqHz = *hz;
    } else if (qrgText.trimmed().isEmpty() && m_appController.rigctldClient().isConnected()) {
        sked.freqHz = currentRfFrequencyHz();
    } else if (!qrgText.trimmed().isEmpty()) {
        meldeFehler(QStringLiteral("Sked-Frequenz nicht verstanden: \"%1\" (MHz, z.B. 144.317)").arg(qrgText), 6000);
        return;
    }
    sked.band = sked.freqHz > 0 ? bandLabelForFrequencyHz(sked.freqHz) : m_currentBand;
    sked.timeUtc = *time;
    sked.state = Sked::State::Open;
    sked.source = QStringLiteral("manual");
    sked.createdUtc = now;
    if (!m_appController.database().insertSked(m_appController.settings().activeContestId, sked)) {
        meldeFehler(QStringLiteral("Sked konnte nicht gespeichert werden: %1").arg(m_appController.database().lastError()), 8000);
        return;
    }
    m_skedPanel->clearEntry();
    reloadSkeds();
}

void MainWindow::activateSked(int skedId)
{
    for (const Sked& sked : m_skeds) {
        if (sked.id != skedId) {
            continue;
        }
        // The sked's whole point: tune, turn, fill -- the QSO can start.
        if (sked.freqHz > 0 && m_appController.rigctldClient().isConnected()) {
            m_appController.rigctldClient().setFrequency(m_transverter.rigFrequencyHz(sked.freqHz));
        }
        handleCandidateActivated(sked.callsign, sked.grid, sked.freqHz);
        statusBar()->showMessage(QStringLiteral("Sked %1: %2 MHz, Rotor %3")
                                     .arg(sked.callsign)
                                     .arg(sked.freqHz / 1000000.0, 0, 'f', 3)
                                     .arg(sked.grid.isEmpty() ? QStringLiteral("(kein Locator)") : sked.grid),
                                 5000);
        return;
    }
}

void MainWindow::openMultiplierWindow()
{
    if (!m_multiplierWindow) {
        m_multiplierWindow = new MultiplierWindow(m_appController.multiplierTracker(), this);
        // A real, separate top-level window rather than an embedded
        // child -- see the class comment in MultiplierWindow.h. Parented
        // to `this` purely for lifetime cleanup when MainWindow closes.
        m_multiplierWindow->setWindowFlag(Qt::Window, true);
    }
    const ContestSettings settings = m_appController.settings();
    // Vor setContest(): die km-Spalte entscheidet beim Aufbau, ob sie
    // ueberhaupt etwas zu zeigen hat.
    m_multiplierWindow->setOwnGrid(settings.ownGrid);
    m_multiplierWindow->setContest(settings.activeContestId, findContestDefinition(settings.activeContestId));
    m_multiplierWindow->show();
    m_multiplierWindow->raise();
    m_multiplierWindow->activateWindow();
}

void MainWindow::openStatisticsWindow()
{
    if (!m_statisticsWindow) {
        m_statisticsWindow = new StatisticsWindow(m_appController.database(), this);
        m_statisticsWindow->setWindowFlag(Qt::Window, true);
    }
    const ContestSettings settings = m_appController.settings();
    const ContestDefinition* def = findContestDefinition(settings.activeContestId);
    m_statisticsWindow->setContest(settings.activeContestId, settings.ownGrid, def ? def->bands() : QStringList(),
                                   def ? def->scoring() : QStringLiteral("distance_km"));
    m_statisticsWindow->show();
    m_statisticsWindow->raise();
    m_statisticsWindow->activateWindow();
}

void MainWindow::openLogCheckWindow()
{
    if (!m_logCheckWindow) {
        m_logCheckWindow = new LogCheckWindow(this);
        m_logCheckWindow->setWindowFlag(Qt::Window, true);
        connect(m_logCheckWindow, &LogCheckWindow::refreshRequested, this, &MainWindow::refreshLogCheck);
        connect(m_logCheckWindow, &LogCheckWindow::qsoActivated, this, &MainWindow::jumpToQso);
    }
    refreshLogCheck();
    m_logCheckWindow->show();
    m_logCheckWindow->raise();
    m_logCheckWindow->activateWindow();
}

void MainWindow::refreshLogCheck()
{
    if (!m_logCheckWindow) {
        return;
    }
    const ContestSettings settings = m_appController.settings();
    const ContestDefinition* def = findContestDefinition(settings.activeContestId);
    if (!def) {
        m_logCheckWindow->setResult(LogCheckResult(), QString());
        return;
    }
    const QVector<QsoRecord> records = m_appController.database().qsosForContest(settings.activeContestId);
    const LogCheckContext context = logCheckContextFor(*def, settings, records, QDateTime::currentDateTimeUtc());
    m_logCheckWindow->setResult(checkLog(records, context), def->name());
}

void MainWindow::openReadinessWindow()
{
    if (!m_readinessWindow) {
        m_readinessWindow = new ReadinessWindow(this);
        m_readinessWindow->setWindowFlag(Qt::Window, true);
        connect(m_readinessWindow, &ReadinessWindow::refreshRequested, this, &MainWindow::refreshReadiness);
        connect(m_readinessWindow, &ReadinessWindow::settingsRequested, this, &MainWindow::openSettingsDialog);
        m_clockCheck = new ClockCheck(this);
        connect(m_clockCheck, &ClockCheck::finished, this, &MainWindow::refreshReadiness);
    }
    refreshReadiness();
    m_readinessWindow->show();
    m_readinessWindow->raise();
    m_readinessWindow->activateWindow();
}

QWidget* MainWindow::zeigeStartcheck(bool alsWerkzeugfenster)
{
    openReadinessWindow();
    if (alsWerkzeugfenster && m_readinessWindow
        && m_readinessWindow->windowType() != Qt::Tool) {
        m_readinessWindow->setWindowFlags(
            (m_readinessWindow->windowFlags() & ~Qt::WindowType_Mask) | Qt::Tool);
        m_readinessWindow->setAttribute(Qt::WA_MacAlwaysShowToolWindow);
        m_readinessWindow->show();
        m_readinessWindow->raise();
    }
    return m_readinessWindow;
}

void MainWindow::openShortcutsWindow()
{
    if (!m_shortcutsWindow) {
        m_shortcutsWindow = new ShortcutsWindow(this);
        m_shortcutsWindow->setWindowFlag(Qt::Window, true);
    }
    m_shortcutsWindow->show();
    m_shortcutsWindow->raise();
    m_shortcutsWindow->activateWindow();
}

qint64 MainWindow::currentRfFrequencyHz() const
{
    const RigctldClient& rig = m_appController.rigctldClient();
    if (!rig.isConnected() || rig.frequencyHz() <= 0) {
        // Kein Funkgerät -- dann gilt, was zuletzt eingetippt wurde.
        return m_typedFrequencyHz;
    }
    return m_transverter.rfFrequencyHz(rig.frequencyHz());
}

void MainWindow::applyRigFrequency(qint64 rigHz)
{
    // Band has no visible UI control (see the class comment in
    // MainWindow.h) -- this is the one and only place m_currentBand is
    // set from a live radio: the transverter's offset applied first, so
    // a rig showing 144.300 with the 23 cm transverter switched on names
    // 1296; and a band the contest does not have (the rig parked on
    // HF, a spot tuned in on 2 m during the UHF contest) leaves the
    // band as it was rather than dragging the log there.
    const QString bandLabel = bandLabelForFrequencyHz(m_transverter.rfFrequencyHz(rigHz));
    if (bandLabel.isEmpty()) {
        return;
    }
    const ContestDefinition* def = findContestDefinition(m_appController.settings().activeContestId);
    if (def && !def->bands().isEmpty() && !def->bands().contains(bandLabel)) {
        return;
    }
    const bool bandChanged = bandLabel != m_currentBand;
    m_currentBand = bandLabel;
    if (m_unifiedLog) {
        m_unifiedLog->setCurrentBand(m_currentBand);
    }
    syncBandModeControls();
    syncOn4kstRoomForCurrentBand();
    updateStatusBar();
    // The next serial is per band -- a band change shows the other
    // band's next number at once.
    if (bandChanged) {
        refreshSentExchangePreview();
        recheckDupeIndicator();
        refreshBandmap();
    }
}

// Auf eine Frequenz gehen: das Funkgerät mitnehmen, wenn eines hängt,
// und in jedem Fall das Band im Log umstellen -- ohne CAT ist das der
// einzige Weg dorthin.
// Band und Betriebsart von Hand: beides geht auch ohne Funkgerät, und
// mit einem geht es ans Gerät -- sonst überschriebe dessen nächster
// Abfragetakt die Wahl innerhalb einer Sekunde wieder.
void MainWindow::chooseBand(const QString& band)
{
    if (band.isEmpty() || band == m_currentBand) {
        return;
    }
    const qint64 baseHz = bandBaseHz(band);
    if (m_appController.rigctldClient().isConnected() && baseHz > 0) {
        // Auf die untere Bandkante; von dort dreht der Bediener weiter.
        // Durch den Transverter, wie überall sonst.
        m_appController.rigctldClient().setFrequency(m_transverter.rigFrequencyHz(baseHz));

        // ── Das Seitenband gehört zum Band, nicht zur Betriebsart ────
        //
        // Betreiber am 2026-10-23: „80 und 40 meter sollte immer
        // automatisch LSB sein."
        //
        // rigctldModeForContestMode() kennt die Regel seit jeher
        // (unter 10 MHz LSB, darüber USB) -- aber gerufen wurde sie
        // nur in chooseMode(). Wer auf 20 m in SSB stand und das BAND
        // auf 40 wechselte, bekam die neue Frequenz und das ALTE
        // Seitenband: USB auf 40 m, und niemand sagte es.
        //
        // Nur bei SSB. CW, RTTY und FM haben kein Seitenband in
        // diesem Sinn, und ein Befehl dorthin waere falsch.
        //
        // Gesendet wird bei JEDEM Bandwechsel in SSB, auch wenn das
        // Seitenband dasselbe bleibt. Erst stand hier ein Vergleich
        // mit dem bisherigen Band („von 20 auf 15 bleibt es USB, da
        // ist nichts zu tun") -- und der haengt an m_currentBand,
        // das der Abfragetakt des Geraets jederzeit umschreiben kann.
        // Im Prueflauf fiel es dadurch mal so und mal so aus.
        //
        // Ein ueberfluessiges „M LSB 0" kostet ein Paket und stellt
        // das Geraet auf etwas, worauf es schon steht. Eine
        // Sparsamkeit, die davon abhaengt, ob gerade eine Antwort des
        // Geraets eingetroffen ist, ist den Preis nicht wert.
        if (contestModeName(m_currentMode) == QStringLiteral("SSB")) {
            const QString seitenband = rigctldModeForContestMode(m_currentMode, band);
            if (!seitenband.isEmpty()) {
                m_appController.rigctldClient().setMode(seitenband);
            }
        }
    }
    m_currentBand = band;
    m_typedFrequencyHz = 0; // die Bandkante ist keine gemessene Frequenz
    if (m_unifiedLog) {
        m_unifiedLog->setCurrentBand(band);
    }
    syncOn4kstRoomForCurrentBand();
    refreshSentExchangePreview();
    recheckDupeIndicator();
    refreshBandmap();
    syncBandModeControls();
    updateStatusBar();
    statusBar()->showMessage(QStringLiteral("Band %1").arg(band), 3000);
}

void MainWindow::chooseMode(const QString& mode)
{
    if (mode.isEmpty() || mode == m_currentMode) {
        return;
    }
    if (m_appController.rigctldClient().isConnected()) {
        m_appController.rigctldClient().setMode(rigctldModeForContestMode(mode, m_currentBand));
    }
    m_currentMode = mode;
    if (m_unifiedLog) {
        m_unifiedLog->setCurrentMode(mode);
    }
    refreshSentExchangePreview();
    recheckDupeIndicator();
    syncBandModeControls();
    updateStatusBar();
    statusBar()->showMessage(QStringLiteral("Betriebsart %1").arg(mode), 3000);
}

void MainWindow::rebuildBandModeControls()
{
    if (!m_bandButton || !m_modeButton) {
        return;
    }
    const ContestDefinition* def = findContestDefinition(m_appController.settings().activeContestId);

    m_bandMenu->clear();
    qDeleteAll(m_bandShortcuts);
    m_bandShortcuts.clear();
    const QStringList bands = def ? def->bands() : knownBands();
    int index = 0;
    for (const QString& band : bands) {
        QAction* action = m_bandMenu->addAction(band);
        action->setObjectName(QStringLiteral("bandAction_%1").arg(band));
        action->setCheckable(true);
        action->setChecked(band == m_currentBand);
        connect(action, &QAction::triggered, this, [this, band]() { chooseBand(band); });
        // Strg+1…9 in der Reihenfolge des Contests -- kürzer als jedes
        // Menü und unabhängig davon, welche Bänder er führt.
        if (index < 9) {
            action->setShortcut(QKeySequence(Qt::CTRL | static_cast<Qt::Key>(Qt::Key_1 + index)));
            auto* shortcut = new QShortcut(QKeySequence(Qt::CTRL | static_cast<Qt::Key>(Qt::Key_1 + index)), this);
            connect(shortcut, &QShortcut::activated, this, [this, band]() { chooseBand(band); });
            m_bandShortcuts.append(shortcut);
        }
        ++index;
    }
    m_bandButton->setEnabled(!bands.isEmpty());

    m_modeMenu->clear();
    const QStringList modes = def && !def->modes().isEmpty()
        ? def->modes()
        : QStringList{QStringLiteral("SSB"), QStringLiteral("CW"), QStringLiteral("FM")};
    for (const QString& mode : modes) {
        QAction* action = m_modeMenu->addAction(mode);
        action->setObjectName(QStringLiteral("modeAction_%1").arg(mode));
        action->setCheckable(true);
        action->setChecked(mode == m_currentMode);
        connect(action, &QAction::triggered, this, [this, mode]() { chooseMode(mode); });
    }
    m_modeButton->setEnabled(modes.size() > 1);
    syncBandModeControls();
}

// Nur nachziehen, was sich am Stand geändert hat -- kein Neubau der
// Menüs. Ein Neubau löscht die Aktionen, und genau eine davon
// verarbeitet in diesem Moment ihren eigenen Klick: das wäre ein
// Zugriff auf Gelöschtes. Gebaut wird nur beim Contestwechsel.
void MainWindow::syncBandModeControls()
{
    if (!m_bandButton || !m_modeButton) {
        return;
    }
    // In einer festen Ansicht wie im Bild: "144 MHz ▾" und "SSB ▾".
    const bool bild = m_ansichtZeit && m_ansichtZeit->isVisibleTo(m_topBarRow);
    QString band = m_currentBand.isEmpty() ? Style::unknownDash() : m_currentBand;
    QString mode = m_currentMode.isEmpty() ? Style::unknownDash() : m_currentMode;
    if (bild) {
        bool zahl = false;
        band.toDouble(&zahl);
        band += (zahl ? QStringLiteral(" MHz") : QString()) + QStringLiteral("  ▾");
        mode += QStringLiteral("  ▾");
    }
    m_bandButton->setText(band);
    m_modeButton->setText(mode);
    for (QAction* action : m_bandMenu->actions()) {
        action->setChecked(action->text() == m_currentBand);
    }
    for (QAction* action : m_modeMenu->actions()) {
        action->setChecked(action->text() == m_currentMode);
    }
}

void MainWindow::tuneToFrequency(qint64 rfHz)
{
    const QString bandLabel = bandLabelForFrequencyHz(rfHz);
    const ContestDefinition* def = findContestDefinition(m_appController.settings().activeContestId);
    if (def && !def->bands().isEmpty() && !def->bands().contains(bandLabel)) {
        // Lieber sagen, warum nichts passiert, als stillschweigend
        // stehenbleiben: applyRigFrequency() lässt so eine Frequenz
        // bewusst liegen, und das sieht sonst nach einem Fehler aus.
        meldeFehler(
            QStringLiteral("%1 MHz liegt auf %2 m -- dieses Band hat der Contest nicht (%3).")
                .arg(QString::number(rfHz / 1000000.0, 'f', 3), bandLabel, def->bands().join(QStringLiteral(", "))),
            8000);
        return;
    }
    m_typedFrequencyHz = rfHz;
    if (m_appController.rigctldClient().isConnected()) {
        // Durch den Transverter, wie beim Bandmap-Klick.
        m_appController.rigctldClient().setFrequency(m_transverter.rigFrequencyHz(rfHz));
    }
    // Auch ohne Funkgerät: das Band gilt ab jetzt. applyRigFrequency()
    // erwartet die Frequenz, wie sie am Gerät steht.
    applyRigFrequency(m_transverter.rigFrequencyHz(rfHz));
    // Und die Betriebsart nach dem Bandplan -- ohne CAT gäbe es sonst
    // keine: sie bliebe auf SSB stehen, auch auf 14,045 MHz, und der
    // Rapport käme mit 59 statt 599. Hängt ein Funkgerät dran, sagt es
    // gleich darauf seine eigene und die gilt.
    const QString planMode = usualModeForFrequencyHz(rfHz);
    if (!planMode.isEmpty() && planMode != m_currentMode
        && (!def || def->modes().isEmpty() || def->modes().contains(planMode))) {
        m_currentMode = planMode;
        m_unifiedLog->setCurrentMode(planMode);
        updateStatusBar();
    }
    statusBar()->showMessage(QStringLiteral("%1 MHz · %2").arg(QString::number(rfHz / 1000000.0, 'f', 3), bandLabel),
                              4000);
}

void MainWindow::syncTransverterCheck()
{
    if (!m_transverterAction) {
        return;
    }
    const QSignalBlocker blocker(m_transverterAction);
    m_transverterAction->setVisible(m_transverter.configured());
    m_transverterAction->setText(QStringLiteral("Transverter %1").arg(m_transverter.describe()));
    m_transverterAction->setChecked(m_transverter.active());
    m_transverterAction->setToolTip(QStringLiteral("An: die Zwischenfrequenz des Funkgeräts ist das Band auf der Antenne "
                                                    "(Datei › Transverter…)"));
}

void MainWindow::openTransverterDialog()
{
    TransverterDialog dialog(m_transverter, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    m_transverter = dialog.setup();
    m_transverter.save(m_appController.database());
    m_appController.setTransverter(m_transverter);
    syncTransverterCheck();
    if (m_appController.rigctldClient().isConnected()) {
        applyRigFrequency(m_appController.rigctldClient().frequencyHz());
    }
    refreshBandmap();
    updateStatusBar();
    refreshReadiness();
}

void MainWindow::openAboutDialog()
{
    AboutDialog::Facts facts;
    facts.databasePath = m_appController.database().filePath();
    if (const LogBackup* backup = m_appController.logBackup()) {
        facts.backupDirectory = backup->directory();
        facts.mirrorDirectory = backup->mirrorDirectory();
    }
    AboutDialog dialog(facts, this);
    dialog.exec();
}

void MainWindow::refreshReadiness()
{
    if (!m_readinessWindow) {
        return;
    }
    const ContestSettings settings = m_appController.settings();
    ReadinessContext ctx;
    ctx.nowUtc = QDateTime::currentDateTimeUtc();
    ctx.ownCallsign = settings.ownCallsign;
    ctx.ownGrid = settings.ownGrid;
    // The exact position the settings dialog can store -- read by its
    // raw keys, like horizonProfileForOwnStation() does.
    {
        const ContestDatabase& db = m_appController.database();
        ctx.useExactOwnLocation = db.settingValue(QStringLiteral("use_exact_own_location")) == QStringLiteral("1");
        bool okLat = false;
        bool okLon = false;
        const double exactLat = db.settingValue(QStringLiteral("own_exact_latitude")).toDouble(&okLat);
        const double exactLon = db.settingValue(QStringLiteral("own_exact_longitude")).toDouble(&okLon);
        if (okLat && okLon && std::fabs(exactLat) <= 90.0 && std::fabs(exactLon) <= 180.0) {
            ctx.ownExactLatitude = exactLat;
            ctx.ownExactLongitude = exactLon;
        }
    }
    ctx.ownElevationM = settings.ownElevationM;
    ctx.antennaHeightM = settings.antennaHeightM;
    ctx.radiusKm = settings.radiusKm;

    // The clock, asked anew once a minute while the window is open; the
    // answer arrives later and refreshes this snapshot again.
    if (m_clockCheck) {
        if (!m_clockCheck->isRunning()
            && (!m_clockCheck->hasResult() || m_clockCheck->checkedAtUtc().secsTo(ctx.nowUtc) >= 60)) {
            m_clockCheck->start();
        }
        ctx.clockChecked = m_clockCheck->hasResult();
        ctx.clockReachable = m_clockCheck->reachable();
        ctx.clockOffsetSecs = m_clockCheck->offsetSecs();
        ctx.clockSource = m_clockCheck->source();
    }

    if (const ContestDefinition* def = findContestDefinition(settings.activeContestId)) {
        ctx.contestFound = true;
        ctx.contestName = def->name();
        ctx.contestBands = def->bands();
        ctx.window = effectiveContestWindow(def->schedule(), settings.contestEndUtc, ctx.nowUtc);
        ctx.qsoCount = m_appController.database().qsoCountForContest(settings.activeContestId);
        // The next serial the way the definition numbers -- per band
        // for IARU Region 1 (ContestDefinition::serialScope()).
        if (def->serialScope() == QStringLiteral("band")) {
            for (const QString& band : def->bands()) {
                ctx.nextSerials.append({band, m_appController.database().nextSerialForContest(settings.activeContestId, band)});
            }
        } else {
            ctx.nextSerials.append({QString(), m_appController.database().nextSerialForContest(settings.activeContestId)});
        }
    }
    ctx.esmEnabled = settings.esmEnabled;
    ctx.transverterConfigured = m_transverter.configured();
    ctx.transverterActive = m_transverter.active();
    ctx.transverterText = m_transverter.describe();

    const auto rigLink = [](RigctldClient::State state) {
        switch (state) {
        case RigctldClient::State::Connected: return LinkState::Connected;
        case RigctldClient::State::Connecting: return LinkState::Connecting;
        case RigctldClient::State::Disconnected:
        case RigctldClient::State::Error: return LinkState::Disconnected;
        }
        return LinkState::Disconnected;
    };
    const auto rotorLink = [](RotctldClient::State state) {
        switch (state) {
        case RotctldClient::State::Connected: return LinkState::Connected;
        case RotctldClient::State::Connecting: return LinkState::Connecting;
        case RotctldClient::State::Disconnected:
        case RotctldClient::State::Error: return LinkState::Disconnected;
        }
        return LinkState::Disconnected;
    };
    if (!settings.rigctldHost.trimmed().isEmpty()) {
        ctx.catTarget = QStringLiteral("%1:%2").arg(settings.rigctldHost.trimmed())
                            .arg(m_appController.rigctldClient().port());
        ctx.cat = rigLink(m_appController.rigctldClient().state());
    }
    const auto rotor = [&](bool enabled, const QString& label, const QString& host, int port, RotctldClient& client,
                           QString& lastError) {
        ReadinessContext::Rotor r;
        r.enabled = enabled;
        r.label = label;
        r.target = QStringLiteral("%1:%2").arg(host.trimmed()).arg(port);
        r.link = enabled ? rotorLink(client.state()) : LinkState::NotConfigured;
        if (r.link == LinkState::Connected) {
            lastError.clear();
        }
        r.rotctldError = lastError;
        return r;
    };
    ctx.rotor1 = rotor(settings.rotor1Enabled, settings.rotor1Label, settings.rotor1Host, settings.rotor1Port,
                       m_appController.rotor1Client(), m_rotctldError1);
    ctx.rotor2 = rotor(settings.rotor2Enabled, settings.rotor2Label, settings.rotor2Host, settings.rotor2Port,
                       m_appController.rotor2Client(), m_rotctldError2);
    ctx.on4kstConfigured = !settings.on4kstUsername.trimmed().isEmpty();
    ctx.on4kst = !ctx.on4kstConfigured ? LinkState::NotConfigured
                 : m_appController.on4kstClient().isConnected() ? LinkState::Connected
                                                                 : LinkState::Disconnected;
    if (!settings.clusterHost.trimmed().isEmpty()) {
        ctx.clusterTarget = QStringLiteral("%1:%2").arg(settings.clusterHost.trimmed()).arg(settings.clusterPort);
        ctx.cluster = m_appController.dxClusterClient().isConnected() ? LinkState::Connected : LinkState::Disconnected;
    }

    if (LogBackup* backup = m_appController.logBackup()) {
        ctx.backupDirectory = backup->directory();
        // The folder appears with the first copy; before that, its
        // parent (the data folder) has to take it.
        ctx.backupDirectoryWritable = QFileInfo::exists(ctx.backupDirectory)
            ? QFileInfo(ctx.backupDirectory).isWritable()
            : QFileInfo(QFileInfo(ctx.backupDirectory).path()).isWritable();
        const QVector<LogBackup::Entry> backups = LogBackup::listBackups(ctx.backupDirectory);
        if (!backups.isEmpty()) {
            ctx.lastBackupUtc = backups.first().utc;
        }
        ctx.mirrorDirectory = backup->mirrorDirectory();
        // Reachable = its folder exists (a stick) or can be made
        // (a cloud folder's subfolder); an unplugged stick has neither.
        ctx.mirrorWritable = !ctx.mirrorDirectory.isEmpty()
            && (QFileInfo(ctx.mirrorDirectory).isWritable()
                || (!QFileInfo::exists(ctx.mirrorDirectory)
                    && QFileInfo(QFileInfo(ctx.mirrorDirectory).path()).isWritable()));
    }
    {
        double lat = 0.0;
        double lon = 0.0;
        bool known = false;
        if (ctx.useExactOwnLocation && (ctx.ownExactLatitude != 0.0 || ctx.ownExactLongitude != 0.0)) {
            lat = ctx.ownExactLatitude;
            lon = ctx.ownExactLongitude;
            known = true;
        } else if (isValidGridSquare(settings.ownGrid)) {
            calculateLatLonFromGridSquare(settings.ownGrid, lat, lon);
            known = true;
        }
        ctx.terrainLoadedForOwnLocation = known
            && m_appController.terrainDataManager().tileLoader().isTileLoaded(SrtmTileLoader::tileNameForLatLon(lat, lon));
    }
    ctx.importedLocators = m_appController.database().importedLocatorCount();
    ctx.countryEntries = m_appController.countryIndex().countryCount();
    // Gebraucht wird sie, wo kein Locator getauscht wird oder wo der
    // Multiplikator das Land ist -- bei einem UKW-Contest hat sie
    // nichts zu sagen.
    if (const ContestDefinition* def = findContestDefinition(settings.activeContestId)) {
        bool hasGridField = false;
        for (const ContestDefinition::ExchangeField& field : def->exchangeFields()) {
            if (field.type.compare(QStringLiteral("grid6"), Qt::CaseInsensitive) == 0
                || field.type.compare(QStringLiteral("grid"), Qt::CaseInsensitive) == 0
                || field.key.compare(QStringLiteral("grid"), Qt::CaseInsensitive) == 0) {
                hasGridField = true;
                break;
            }
        }
        ctx.countryListNeeded = !hasGridField || def->multiplierField() == QStringLiteral("dxcc");
    }

    m_readinessWindow->setResult(checkReadiness(ctx));
}

void MainWindow::jumpToQso(int qsoId)
{
    if (!m_unifiedLog) {
        return;
    }
    m_panelLayoutManager->raisePanel(QStringLiteral("unifiedlog"));
    m_unifiedLog->selectHistoryQso(qsoId);
}

// ── Feste Ansichten ─────────────────────────────────────────────────

AnsichtWidget::Art MainWindow::ansicht() const
{
    return m_ansicht ? m_ansicht->art() : AnsichtWidget::Art::Frei;
}

void MainWindow::setzeAnsicht(AnsichtWidget::Art art, bool merken)
{
    if (art != ansicht()) {
        baueAnsicht(art);
    }
    // Gemerkt wird, was wirklich steht -- eine abgelehnte Wahl nicht.
    if (merken && ansicht() == art) {
        const QString schluessel = AnsichtWidget::schluessel(art);
        if (m_appController.database().settingValue(QStringLiteral("view_kind"), QStringLiteral("frei"))
            != schluessel) {
            m_appController.database().setSettingValue(QStringLiteral("view_kind"), schluessel);
        }
        merkeProfilAnsicht(m_layoutProfileManager->activeProfile(), schluessel);
    }
    zeigeAnsichtWahl();
}

// 2026-12-05, Betreiber: "bitte erstelle die anordnung wie in version
// 1,2,3". Was im Menue "Ansicht" gewaehlt wird, gehoert dem aktiven
// Profil; die freie Anordnung des Profils bleibt darunter, wie sie war.
QString MainWindow::profilAnsicht(const QString& profil) const
{
    return m_appController.database().settingValue(QStringLiteral("ProfileView_%1").arg(profil));
}

void MainWindow::merkeProfilAnsicht(const QString& profil, const QString& schluessel)
{
    if (profilAnsicht(profil) != schluessel) {
        m_appController.database().setSettingValue(QStringLiteral("ProfileView_%1").arg(profil), schluessel);
    }
}

void MainWindow::wechsleProfil(const std::function<void()>& wechsel)
{
    // Erst zurueck zur freien Anordnung -- nur sie wechselt der
    // Profilverwalter --, ohne das als Wahl zu merken.
    setzeAnsicht(AnsichtWidget::Art::Frei, false);
    wechsel();
    setzeAnsicht(AnsichtWidget::artAus(profilAnsicht(m_layoutProfileManager->activeProfile())));
}

void MainWindow::stelleAnsichtWiederHer()
{
    QString schluessel = profilAnsicht(m_layoutProfileManager->activeProfile());
    if (schluessel.isEmpty()) {
        schluessel = m_appController.database().settingValue(QStringLiteral("view_kind"));
    }
    setzeAnsicht(AnsichtWidget::artAus(schluessel), false);
}

void MainWindow::baueAnsicht(AnsichtWidget::Art art)
{
    verlasseAnsicht();
    if (art == AnsichtWidget::Art::Frei || m_panelLayoutManager == nullptr || m_zentralLayout == nullptr) {
        return;
    }
    const QStringList ids = m_panelLayoutManager->panelIds();
    for (const QString& id : ids) {
        const PanelContainerWidget* panel = m_panelLayoutManager->panel(id);
        if (panel->vonAussenGefuehrt() || panel->fremdesGehaeuse()) {
            meldeFehler(
                QStringLiteral("Ansicht nicht möglich, solange Longpath ein Panel führt."), 6000);
            return;
        }
    }

    // Ab hier ist die Flaeche nicht mehr das, was der Bediener sieht --
    // nichts davon wird gespeichert.
    m_panelLayoutManager->setzeEingefroren(true);
    // Eigene abgeloeste Fenster waeren jetzt leer: solange verstecken.
    m_ansichtVersteckteFenster.clear();
    for (const QString& id : ids) {
        PanelContainerWidget* panel = m_panelLayoutManager->panel(id);
        if (panel->isFloating() && !panel->isHidden()) {
            panel->hide();
            m_ansichtVersteckteFenster << id;
        }
    }

    const ContestSettings settings = m_appController.settings();
    const auto leihe = [this](const QString& id) -> QWidget* {
        PanelContainerWidget* panel = m_panelLayoutManager->panel(id);
        return panel ? panel->gibInhaltHer() : nullptr;
    };
    AnsichtWidget::Teile teile;
    leihe(QStringLiteral("unifiedlog"));
    leihe(QStringLiteral("map"));
    leihe(QStringLiteral("suggestion"));
    leihe(QStringLiteral("chat"));
    teile.log = m_unifiedLog;
    teile.karte = m_mapWidget;
    teile.ziel = m_suggestionPanel;
    teile.chat = m_chatPanel;
    teile.skeds = leihe(QStringLiteral("skeds"));
    teile.check = leihe(QStringLiteral("checkpartial"));
    teile.bandmap = leihe(QStringLiteral("bandmap"));
    teile.rate = leihe(QStringLiteral("ratemeter"));
    teile.rotoren = leihe(QStringLiteral("rotorrow"));
    teile.rotorReihe = m_rotorRow;
    for (RotorWidget* feld : {m_rotor1Widget, m_rotor2Widget, m_fixedAntennaWidget}) {
        if (feld) {
            teile.rotorFelder << feld;
        }
    }
    teile.wasserfall = settings.spectrumEnabled ? leihe(QStringLiteral("wasserfall")) : nullptr;
    teile.cwMakros = settings.cwMacroPanelVisible ? leihe(QStringLiteral("cwMacroRow")) : nullptr;

    QWidget* flaeche = m_panelLayoutManager->canvas();
    m_ansicht = new AnsichtWidget(art, teile, flaeche->parentWidget());
    connect(m_ansicht, &AnsichtWidget::optionenGefragt, this, &MainWindow::zeigeAnsichtOptionen);
    connect(m_ansicht, &AnsichtWidget::kennzahlenGefragt, this, &MainWindow::aktualisiereKennzahlen);
    flaeche->hide();
    // Erst jetzt: solange die freie Flaeche zu sehen ist, darf sich die
    // Fusszeile nicht aendern, sonst rechnet die Anordnung mit ihrer Hoehe.
    stelleFusszeileEin();
    zeigeAnsichtLeiste(true);
    m_zentralLayout->addWidget(m_ansicht, 1);
    if (!m_ansichtReiter.isEmpty()) {
        m_ansicht->waehleReiter(m_ansichtReiter);
    }
    m_ansicht->show();
    aktualisiereKennzahlen();
    refreshCheckPartial();
    zeigeAnsichtWahl();
    aktualisiereRuhetext();
    m_unifiedLog->focusCallsign();
    m_unifiedLog->zurNeuestenZeile();
    m_chatPanel->zurNeuestenZeile();
}

void MainWindow::verlasseAnsicht()
{
    if (m_ansicht == nullptr) {
        return;
    }
    AnsichtWidget* alt = m_ansicht;
    m_ansicht = nullptr;
    // Vor dem Zeigen der freien Flaeche, siehe baueAnsicht().
    stelleFusszeileEin();
    m_ansichtReiter = alt->reiter();
    alt->gibZurueck();
    for (const QString& id : m_panelLayoutManager->panelIds()) {
        m_panelLayoutManager->panel(id)->nimmInhaltZurueck();
    }
    alt->hide();
    m_zentralLayout->removeWidget(alt);
    alt->deleteLater();

    zeigeAnsichtLeiste(false);
    m_panelLayoutManager->canvas()->show();
    for (const QString& id : std::as_const(m_ansichtVersteckteFenster)) {
        if (PanelContainerWidget* panel = m_panelLayoutManager->panel(id)) {
            panel->show();
        }
    }
    m_ansichtVersteckteFenster.clear();
    m_panelLayoutManager->setzeEingefroren(false);
    applyWaterfallVisibility();
    reflowRotorRowForCanvasWidth();
    zeigeAnsichtWahl();
    m_unifiedLog->focusCallsign();
    m_unifiedLog->zurNeuestenZeile();
    m_chatPanel->zurNeuestenZeile();
    aktualisiereRuhetext();
}

// 2026-12-05: "genau so abspeichern, wie du sie mir im vorschlag
// gezeigt hast". Oben stehen dort Band, Mode, Grid-Filter, rechts der
// Contest mit Restzeit und die grosse UTC-Uhr -- keine Schiene links.
// Die drei Zahlen der Profile braucht es trotzdem; sie ruecken als
// kurze Reihe hinter den Grid-Filter. Das Menue "Ansicht" bleibt unter
// Fenster.
void MainWindow::zeigeAnsichtLeiste(bool an)
{
    if (!m_topBarRow || !m_profileRail || !m_aussenLayout) {
        return;
    }
    if (m_filterAbstand == nullptr) {
        m_filterAbstand = new QWidget(m_topBarRow);
        m_filterAbstand->setFixedWidth(0);
    }
    m_zentralLayout->setContentsMargins(12, an ? 0 : 12, 12, an ? 6 : 12);
    m_zentralLayout->setSpacing(an ? 5 : 10);
    m_topBarRow->setMinimumHeight(an ? 40 : 0);
    m_topBarLayout->setSpacing(an ? 8 : -1);
    // Erst weg, was geht, dann her, was kommt -- stuende beides einen
    // Augenblick in der Zeile, ginge das Fenster davon in die Breite.
    const auto wechsle = [this](bool ansichtTeile) {
        m_ansichtButton->setVisible(!ansichtTeile);
        m_gridFilterLabel->setVisible(!ansichtTeile);
        m_utcClockWidget->setVisible(!ansichtTeile);
    };
    if (an) {
        wechsle(true);
        m_ansichtZeit->show();
    } else {
        m_ansichtZeit->hide();
    }
    m_gridFilterEdit->setPlaceholderText(an ? QStringLiteral("Grid-Filter") : QString());
    m_gridFilterEdit->setFixedWidth(an ? 140 : 120);
    if (!an) {
        m_gridFilterEdit->setMinimumWidth(0);
        m_gridFilterEdit->setMaximumWidth(120);
    }

    const QString plakette = QStringLiteral(
        "QPushButton { background: %1; border: 1px solid %2; border-radius: 6px;"
        " color: %3; padding: 4px 12px; }"
        "QPushButton::menu-indicator { image: none; width: 0px; }")
        .arg(Style::kButtonBg(), Style::kBorder(), Style::kTextPrimary());
    for (QPushButton* knopf : {m_bandButton, m_modeButton}) {
        knopf->setStyleSheet(an ? plakette : Style::iconButtonStyle());
        knopf->setMinimumWidth(an ? (knopf == m_bandButton ? 96 : 62) : 0);
    }
    syncBandModeControls();

    const bool inZeile = m_profileRail->parentWidget() == m_topBarRow;
    if (an && !inZeile) {
        m_aussenLayout->removeWidget(m_profileRail);
        const int hinter = m_topBarLayout->indexOf(m_gridFilterEdit) + 1;
        m_topBarLayout->insertWidget(hinter, m_filterAbstand);
        m_topBarLayout->insertWidget(hinter + 1, m_profileRail, 0, Qt::AlignVCenter);
        m_profileRail->setzeWaagrecht(true);
        m_filterAbstand->setFixedWidth(8);
        m_filterAbstand->show();
        m_profileRail->show();
    } else if (!an && inZeile) {
        m_topBarLayout->removeWidget(m_profileRail);
        m_topBarLayout->removeWidget(m_filterAbstand);
        m_filterAbstand->hide();
        m_aussenLayout->insertWidget(0, m_profileRail);
        m_profileRail->setzeWaagrecht(false);
        m_profileRail->show();
    }
    if (!an) {
        wechsle(false);
    }
}

void MainWindow::zeigeAnsichtWahl()
{
    const AnsichtWidget::Art art = ansicht();
    if (m_ansichtButton) {
        m_ansichtButton->setText(QStringLiteral("Ansicht: %1").arg(AnsichtWidget::titel(art)));
    }
    if (m_ansichtMenu) {
        const QString name = QStringLiteral("view_%1").arg(AnsichtWidget::schluessel(art));
        for (QAction* wahl : m_ansichtMenu->actions()) {
            wahl->setChecked(wahl->objectName() == name);
        }
    }
    // Panels ein- und ausblenden, abloesen, in den Seitenbereich -- das
    // gibt es nur in der freien Anordnung.
    for (QMenu* menu : std::as_const(m_nurFreiMenues)) {
        menu->menuAction()->setEnabled(art == AnsichtWidget::Art::Frei);
    }
}

void MainWindow::zeigeAnsichtOptionen(const QString& id)
{
    if (id == QStringLiteral("unifiedlog")) {
        showLogViewOptionsPopup();
    } else if (id == QStringLiteral("map")) {
        zeigeKartenOptionen();
    } else if (id == QStringLiteral("chat")) {
        showChatOptionsPopup();
    } else if (id == QStringLiteral("rotorrow")) {
        showRotorPanelOptionsPopup();
    }
}

void MainWindow::zeigeKartenOptionen()
{
    PanelHeaderBar* header = kopfFuer(QStringLiteral("map"));
    // In Ansicht 3 hat die Karte keinen Panelkopf, dort sitzt das ⚙ in
    // ihrer eigenen Kopfleiste.
    const bool ohneKopf = ansicht() == AnsichtWidget::Art::DreiZonen;
    if (!header && !ohneKopf) {
        return;
    }
    // A fresh menu per click, parented to the main window and gone on
    // close -- the same shape as the Log panel's ⚙ popup (see
    // showLogViewOptionsPopup). A QMenu kept alive as a child of the map
    // widget crashed inside Cocoa's popup path (stale platform window)
    // once the widget had been re-parented into its panel container.
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    m_mapWidget->populateOptionsMenu(menu);
    const QSize menuSize = menu->sizeHint();
    menu->popup(ohneKopf
                    ? m_mapWidget->optionenKnopfUnten() - QPoint(menuSize.width(), 0)
                    : header->mapToGlobal(QPoint(header->width() - menuSize.width() - 6, header->height())));
}

PanelHeaderBar* MainWindow::kopfFuer(const QString& id) const
{
    if (m_ansicht != nullptr) {
        return m_ansicht->kopf(id);
    }
    PanelContainerWidget* panel = m_panelLayoutManager ? m_panelLayoutManager->panel(id) : nullptr;
    return panel ? panel->headerBar() : nullptr;
}

void MainWindow::aktualisiereKennzahlen()
{
    if (m_ansicht == nullptr) {
        return;
    }
    const ContestSettings settings = m_appController.settings();
    const QVector<QsoRecord> records = m_appController.database().qsosForContest(settings.activeContestId);
    const ContestDefinition* def = findContestDefinition(settings.activeContestId);
    const ContestScore score = computeContestScore(records, settings.ownGrid, def ? def->bands() : QStringList(),
                                                   def ? def->scoring() : QStringLiteral("distance_km"));
    const RateBreakdown rate = computeRateBreakdown(records, QDateTime::currentDateTimeUtc());
    m_ansicht->setzeKennzahlen(score.validQsos, score.points, rate.lastHour, score.odxKm);
}

} // namespace Contestprogramm
