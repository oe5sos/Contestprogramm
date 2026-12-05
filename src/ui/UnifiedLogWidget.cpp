#include "ui/UnifiedLogWidget.h"

#include "core/SpotCandidate.h"
#include "data/QsoRecord.h"
#include "models/ChatFeedModel.h"
#include "models/LogTableModel.h"
#include "ui/StyleKit.h"

#include <QAbstractTableModel>
#include <QApplication>
#include <QColor>
#include <QDateTime>
#include <QFont>
#include <QFontMetrics>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QFile>
#include <QHeaderView>
#include <QTextStream>
#include <QIntValidator>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPen>
#include <QShortcut>
#include <QPushButton>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSizePolicy>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTableView>
#include <QTimer>
#include <QVBoxLayout>

#include <functional>

#include <iterator>

namespace Contestprogramm {

namespace {

// 200ms per EntryBarWidget's own debounce -- long enough that a fast
// typist does not fire a lookup per keystroke, short enough the autofill
// still feels immediate once they stop.
constexpr int kCallsignLookupDebounceMs = 200;

// Local short aliases for UnifiedLogWidget's public Column/Role enums
// (see UnifiedLogWidget.h) -- those are the single authoritative
// definition (public so tests can query a cell's role data directly);
// these aliases just keep the rest of this file's internal code
// readable without an "UnifiedLogWidget::" prefix on every column
// reference.
constexpr int ColSerial = UnifiedLogWidget::ColumnSerial;
constexpr int ColTime = UnifiedLogWidget::ColumnTime;
constexpr int ColCall = UnifiedLogWidget::ColumnCall;
constexpr int ColExchSent = UnifiedLogWidget::ColumnExchangeSent;
constexpr int ColExchRcvd = UnifiedLogWidget::ColumnExchangeRcvd;
constexpr int ColKm = UnifiedLogWidget::ColumnDistanceKm;
constexpr int ColDeg = UnifiedLogWidget::ColumnBearingDeg;
constexpr int ColStatus = UnifiedLogWidget::ColumnStatus;
constexpr int ColBand = UnifiedLogWidget::ColumnBand;
constexpr int ColRstSent = UnifiedLogWidget::ColumnRstSent;
constexpr int ColSerialSent = UnifiedLogWidget::ColumnSerialSent;
constexpr int ColRstRcvd = UnifiedLogWidget::ColumnRstRcvd;
constexpr int ColSerialGridRcvd = UnifiedLogWidget::ColumnSerialGridRcvd;
constexpr int ColCount = UnifiedLogWidget::ColumnCount;

// Extra data() roles the shared PillDelegate below reads -- a small
// rounded status/source capsule (KST/CLU on a candidate row, UNGÜLTIG on
// an invalid history row), painted on top of whatever the normal cell
// background already is rather than a separate widget, so it survives
// UnifiedFeedModel's frequent resets with no widget-lifecycle cost at
// all. The entry row's own DUPE/NEU pill is a real QLabel now (see
// UnifiedLogWidget::updateStatusPill()) -- it is not part of any
// QAbstractItemModel any more, so it has no need of these roles, but
// they stay the shared vocabulary the feed table's pills use.
constexpr int kPillTextRole = UnifiedLogWidget::PillTextRole;
constexpr int kPillBgRole = UnifiedLogWidget::PillBgRole;
constexpr int kPillFgRole = UnifiedLogWidget::PillFgRole;
constexpr int kPillBorderRole = UnifiedLogWidget::PillBorderRole;

QVariant columnHeaderText(int section)
{
    switch (section) {
    // DXLog.net's own literal header for this column -- see the
    // Column enum's doc comment in UnifiedLogWidget.h.
    case ColSerial: return QStringLiteral("QSO#");
    case ColTime: return QStringLiteral("Zeit");
    case ColCall: return QStringLiteral("Call");
    case ColExchSent: return QStringLiteral("Exch Ges.");
    case ColExchRcvd: return QStringLiteral("Exch Emp.");
    case ColKm: return QStringLiteral("km");
    case ColDeg: return QString::fromUtf8("°");
    case ColStatus: return QStringLiteral("Status");
    // DXLog-Vollspalten-only -- DXLog.net's own literal header text for
    // each (see the Column enum's doc comment in the header).
    case ColBand: return QStringLiteral("Band");
    case ColRstSent: return QStringLiteral("Sent");
    case ColSerialSent: return QStringLiteral("Nr.");
    case ColRstRcvd: return QStringLiteral("Rcvd");
    case ColSerialGridRcvd: return QStringLiteral("Nr./Grid");
    default: return QVariant();
    }
}

// Fixed pixel widths for the feed table only (log history + spot/chat
// candidates) -- the entry row above it no longer shares this column
// grid at all (see UnifiedLogWidget.h's class comment for the mockup-E
// restructuring), so these no longer need to accommodate the old
// cramped 3-sub-field-in-one-cell entry row; re-tuned down from the
// original {70,150,120,230,70,60,160} now that ColExchRcvd only ever
// has to fit a plain display string (a logged QSO's composed received
// exchange, or a candidate's bare grid), never a live multi-field
// editor host. Every column is QHeaderView::Fixed (the header is hidden
// entirely -- see the constructor -- so there is no visible per-column
// resize affordance regardless) -- but the LAST visible column (Status,
// in both view modes -- see setViewMode()'s own applyColumnOrder()
// calls) grows to soak up a panel dragged wider than this array's own
// total, so it no longer leaves dead, grid-less space on the right
// (operator, 2026-09-11: "rechts sind frei felder die nicht gebraucht
// werden") -- capped at kStatusColumnMaxWidth (same-day follow-up,
// after the fill made the column itself look like the same dead space
// it was meant to fix: "benötigen wir die letzte spalte im log?"), and
// matched by the entry row's own Status cell (see syncEntryRowWidth()).
// See syncStatusColumnWidth() for the actual sizing (not Qt's own
// setStretchLastSection(), which has no notion of a maximum). ColSerial
// (leads the array to match its position in the Column enum) is hidden
// by default (see setViewMode()) so its width only matters once the
// operator switches to "DXLog-Vollspalten".
// DXLog-Vollspalten-only widths (Band/Sent/Nr./Rcvd/Nr.-Grid) appended
// after the original Compact set, matching the Column enum's own
// append-only ordering -- see its doc comment. "Nr./Grid" is the widest
// of the five: it has to fit e.g. "002 JN59FF" in the same mono font as
// every other cell.
// Call narrowed 150->100px, then back up to 115px (operator, 2026-09-11:
// first "abstand zwischen rufzeichen und 59 kann kleiner werden", then
// the whole ladder moved up a step -- see kFontBody below -- and 100px
// no longer had the same margin to spare it did at the smaller size).
// Every width other than Status/RST/Serial (short, fixed-format values
// that don't grow with the font) bumped by roughly the same ~15-20%
// this same font-size step needs, so nothing that used to just fit at
// kFontSmall starts clipping at kFontBody.
// Status base width cut 160->90 (operator, 2026-09-14, pointing at the
// Log panel: "können wir beim log die letzte spalte weg lassen. dann
// ist das fenster auch kleiner ohne balken" -- the column itself stays,
// since it is the only place "UNGÜLTIG" and the KST/CLU candidate-source
// tag are shown (see this task's own clarifying question/answer), but
// 90px is close to what the pill text actually needs instead of the old
// 160px minimum that read as a big blank trailing block on most rows.
constexpr int kColumnWidths[ColCount] = {55, 70, 115, 130, 175, 75, 60, 90, 60, 55, 55, 55, 130};

// How far the trailing Status column (and the entry row's own matching
// cell) may grow to fill a wider panel -- see kColumnWidths' own comment
// and syncStatusColumnWidth(). Its content is always short (a blank
// valid row, or "DUPE"/"UNGÜLTIG"/"KST"/"CLU"), so this is headroom, not
// a tight fit -- just a ceiling so the column stops reading as
// unlabelled dead space on a panel dragged wider than the rest of the
// grid needs. Cut 220->110 alongside kColumnWidths' own base-width cut
// above, same 2026-09-14 request -- the old 220px ceiling was itself
// most of the "too-wide last column" complaint, not just the 160px
// floor.
constexpr int kStatusColumnMaxWidth = 110;


// Narrow-panel fit (operator's own layout, 2026-09-21: a 620px-wide
// "Log" panel showed a horizontal scrollbar with km/°/Status pushed
// off the right edge -- the DUPE/UNGÜLTIG pills and the invalid-toggle
// click target were simply not on screen). When the visible columns'
// natural widths (kColumnWidths) do not fit the viewport, every
// visible column except Status shrinks by ONE common factor, never
// below kMinColumnScale and never below its own floor here, so the
// text still fits ("59 001 JN67VV" needs ~120px in the body mono font,
// the entry row's own cells carry 10px of padding each side) and the
// entry row keeps lining up with the table (both read the fitted
// widths, see UnifiedLogWidget::columnWidthFor()). Narrower than that,
// the scrollbar comes back rather than clipping text.
constexpr int kMinColumnWidths[ColCount] = {44, 62, 90, 126, 140, 60, 44, 90, 48, 42, 44, 42, 128};
constexpr double kMinColumnScale = 0.8;
// When even the floors do not fit, these columns give way, in this
// order, before the scrollbar comes back: the bearing (the rotor
// panel shows it, and the operator has just turned there) and then
// the own sent exchange (predictable: RST, the QSO number, own
// locator -- the entry row shows the next one anyway). Zeit, Call,
// received RST/Nr./Grid, km and Status always stay.
constexpr int kGiveWayOrder[] = {ColDeg, ColExchSent};
// In den festen Ansichten geht zuerst der eigene Austausch: er steht
// dort gross im Eingabeblock.
// Schmal (Karte als Buehne) gehen danach das Band (steht oben in der
// Werkzeugzeile) und die RST-Spalten.
constexpr int kGiveWayOrderBlock[] = {ColExchSent, ColBand, ColRstSent, ColSerialSent, ColRstRcvd, ColDeg};
// So weit duerfen die Spalten im Blockmodus mitwachsen.
constexpr double kMaxColumnScale = 1.7;
// Masse des Eingabeblocks.
constexpr int kBlockFeldHoehe = 40;
constexpr int kBlockRufBreite = 130;

// DXLog.net's own rule (dxlog.net/docs, verified for this task): "RST
// sent and RST rcvd items are set to 59 (if the mode is SSB or FM) or
// 599 (if the mode is CW, RTTY, or PSK)". Unknown/empty mode falls back
// to 59 -- VHF/UHF contest operators run predominantly phone, so
// "assume SSB" is the more useful default than leaving it blank.
// MainWindow.cpp carries its own copy of this same small mapping for
// composing the SENT exchange preview/record (see this task's report:
// two small self-contained anonymous-namespace helpers, matching this
// codebase's existing per-file-helper style, e.g. CabrilloExporter.cpp's
// own cabrilloModeCode(), rather than a new shared utility header for
// four lines of logic).
QString defaultRstForMode(const QString& mode)
{
    const QString m = mode.trimmed().toUpper();
    if (m == QStringLiteral("CW") || m == QStringLiteral("RTTY") || m == QStringLiteral("PSK")) {
        return QStringLiteral("599");
    }
    return QStringLiteral("59");
}

// The "Nr./Grid" column's own combined text (Serial-received + Grid-
// received, space-joined, RST deliberately excluded -- see
// UnifiedFeedModel::flags()'s own comment on why RST never belongs in
// this column at all) -- shared by historyData()'s EditRole (what a
// double-click editor pre-fills) and its DisplayRole (what the static
// cell shows), so both stay byte-for-byte the same composition instead
// of two copies of this drifting apart.
// Serials read as three digits everywhere ("004", never "4") --
// operator, 2026-09-21: "nummern bitte automatisch bei 001 und nicht
// bei 1 anfangen". The value stays an int; only the text is padded, the
// same way the composed exchange and the EDI already print it.
QString paddedSerial(int serial)
{
    return QString::number(serial).rightJustified(3, QLatin1Char('0'));
}

QString serialGridRcvdText(const QsoRecord& record)
{
    QStringList parts;
    if (record.serialRcvd) {
        parts << paddedSerial(*record.serialRcvd);
    }
    if (!record.gridSquare.isEmpty()) {
        parts << record.gridSquare;
    }
    if (!parts.isEmpty()) {
        return parts.join(QLatin1Char(' '));
    }

    // ── Was weder Nummer noch Locator ist ────────────────────────────
    //
    // Betreiber am 2026-10-24, waehrend CQ WW: „kann ich zwar die
    // nummer 15 fuer den locator eingeben, wird aber nicht
    // ersichtlich."
    //
    // Er hatte recht, und es war schlimmer als es klingt. Diese Spalte
    // zeigte genau zwei Dinge: serialRcvd und gridSquare. Der
    // CQ-WW-Austausch ist RST + ZONE -- beides leer, die Zelle leer.
    // Und die zusammengesetzte Spalte, in der „59 15" stuende, ist in
    // BEIDEN Ansichten ausgeblendet (columnWantedByViewMode: „the
    // composed received exchange never"). Es gab also im ganzen
    // Fenster keine Stelle, an der die empfangene Zone zu sehen war --
    // gespeichert und im Cabrillo war sie die ganze Zeit.
    //
    // Darum als Rueckfall das, was wirklich ankam: der empfangene
    // Austausch ohne den Rapport. Das traegt jede Sorte, die das
    // Modell nicht als eigenes Feld kennt -- Zone, Staat, ITU-Zone,
    // IOTA-Kennung.
    //
    // Nur als RUECKFALL: wo Nummer oder Locator dastehen, bleibt
    // alles, wie es war.
    const QString empfangen = record.exchangeRcvd.trimmed();
    if (empfangen.isEmpty()) {
        return {};
    }
    const QString rapport = record.rstRcvd.trimmed();
    if (!rapport.isEmpty() && empfangen.startsWith(rapport)) {
        return empfangen.mid(rapport.size()).trimmed();
    }
    return empfangen;
}

// Matches MainWindow.cpp's own operatingModeButtonText() wording
// exactly (its m_modeToggleButton text) -- two small self-contained
// anonymous-namespace helpers doing the same one-line mapping in two
// translation units, the same "no new shared utility header for four
// lines of logic" pattern defaultRstForMode() above already follows
// (see its own comment), rather than exporting either as shared API for
// this one string.
QString operatingModeStatusText(ContestSettings::OperatingMode mode)
{
    return mode == ContestSettings::OperatingMode::Run
        ? QStringLiteral("Modus: Run")
        : QStringLiteral("Modus: S&P");
}

// Flat field style matching m_feedTable's own plain-text cells --
// operator, 2026-09-11, pointing at DXLog.net's real "Contest recorder"
// screenshot, row 10 (the in-progress entry, literally the next row of
// the same grid, no boxed/highlighted fields of any kind): "die
// eingabezeile sollte keine seperate zeile sein ... gleiche grafik uns
// stil wie die fertigen qso." Replaces the old boxed/amber-tinted
// EntryBarWidget-era look entirely -- no background, same mono/
// kFontBody/kTextPrimary the table itself uses. `autoFilled` only
// nudges the text to kTextSecondary (the same dimming family
// m_feedTable already uses for a worked/inactive row -- see
// candidateData()'s own kTextInactive treatment) rather than a coloured
// box, so "the program filled this in, still overridable" survives as a
// subtle cue without reintroducing a separate visual language.
//
// A single right-hand gridline WAS deliberately left off here at first
// -- a follow-up correction (operator, same day: "mache auch einen
// raster über das callsign, was ich eingebe usw.! wie bei den bereits
// abgeschlossenen qso") pointed out m_feedTable itself is NOT borderless
// either: Style::appStyleSheet() gives every QTableView a real
// `gridline-color` between cells (StyleKit.cpp: "QTableView ...
// gridline-color: %3" -- Style::kGridLine()). Matching the table's own look
// therefore means matching ITS gridlines too, not omitting them --
// this is that same kBorder colour, one thin line on the trailing edge
// of each field, everywhere the table itself would have a column
// boundary.
// Der waagrechte Abstand vom Trennstrich zum Text -- EINE Zahl für
// die ganze Eingabezeile. Vorher hatten die Beschriftungen 10 und die
// Eingabefelder 0: dieselbe Zeile war in sich uneinheitlich eingerückt,
// und das fiel neben der Tabelle darüber auf.
// Der Austausch-Feldtyp ("int", "grid6", "rst", "text", ...) am
// QLineEdit selbst -- siehe eventFilter()s Leertasten-Zweig.
constexpr const char* kFieldTypeProperty = "cpExchangeFieldType";

constexpr int kEntryRowHPadding = 6;

// Beim Tippen gleich in Großbuchstaben anzeigen. Gespeichert wurde
// schon immer groß (callsign() und die Locator-Felder rufen toUpper
// auf) -- im Feld stand aber, was getippt wurde, und damit zeigte die
// Eingabezeile etwas anderes an als eine Zeile weiter oben im Log
// (Martin am 2026-09-27 mit Bildschirmfoto: "oe5abd" im Feld, "OE5ABD"
// in der Liste). N1MM und DXLog wandeln ebenfalls sofort um.
//
// Ohne Signalsperre: die zweite Runde durch textChanged findet Text ==
// Großtext vor und hört sofort auf, und die Mitleser bekommen dadurch
// obendrein den endgültigen Wert zu sehen.
void upshiftWhileTyping(QLineEdit* edit)
{
    QObject::connect(edit, &QLineEdit::textChanged, edit, [edit](const QString& text) {
        const QString upper = text.toUpper();
        if (upper == text) {
            return;
        }
        const int cursor = edit->cursorPosition();
        edit->setText(upper);
        edit->setCursorPosition(cursor);
    });
}

QString flatFieldStyle(bool autoFilled)
{
    // border-radius: 0 ist kein Beiwerk: die App-Vorlage gibt jedem
    // QLineEdit einen Eckenradius (ui/StyleKit.cpp), und der biegt den
    // Trennstrich rechts zu einem runden Bogen, der kürzer ist als die
    // Zeile hoch. Neben den geraden, durchgehenden Gitterlinien der
    // Tabelle darüber sah die Eingabezeile damit aus wie etwas
    // anderes -- Martin, 2026-09-27: "es soll wie die darüber
    // aussehen, nichts extra. quasi wie bei excel."
    return QStringLiteral("QLineEdit { background: transparent; border: none; border-radius: 0;"
                           " border-right: 1px solid %1; padding: 0 %3px; color: %2; }")
        .arg(Style::kGridLine(), autoFilled ? Style::kTextSecondary() : Style::kTextPrimary())
        .arg(kEntryRowHPadding);
}

// Die Felder des Eingabeblocks: als Felder erkennbar, anders als die
// Zellen der Eingabezeile.
QString blockFeldStil(bool autoFilled)
{
    return QStringLiteral("QLineEdit { background: %1; border: 1px solid %2; border-radius: 5px;"
                           " padding: 0 8px; color: %3; }"
                           " QLineEdit:focus { border: 1px solid %4; }")
        .arg(Style::kInsetBg(), Style::kInsetBorder(), autoFilled ? Style::kTextSecondary() : Style::kTextPrimary(),
             Style::kAmberText());
}

// NEU (gruen) und DUPE (Messing, kein Rot) im Eingabeblock.
QString blockSchildStil(bool dupe)
{
    return QStringLiteral("QLabel { background: %1; border: 1px solid %2; color: %3;"
                          " border-radius: 5px; padding: 2px 10px; }")
        .arg(dupe ? Style::kAmberBg() : Style::kGreenBg(), dupe ? Style::kAmberBorder() : Style::kGreenBorder(),
             dupe ? Style::kAmberText() : Style::kGreenText());
}

// Beschriftung ueber einem Feld des Blocks.
QWidget* beschrifteteZelle(const QString& titel, QWidget* feld, QWidget* parent)
{
    auto* zelle = new QWidget(parent);
    zelle->setStyleSheet(QStringLiteral("background: transparent;"));
    auto* v = new QVBoxLayout(zelle);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(2);
    auto* kopf = new QLabel(titel, zelle);
    kopf->setFont(Style::capsFont(kopf->font()));
    kopf->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(Style::kTextScale()));
    v->addWidget(kopf);
    feld->setParent(zelle);
    v->addWidget(feld);
    feld->show();
    return zelle;
}

// The entry row's dupe indicator -- now a plain QLabel styled exactly
// like m_feedTable's Status column shows a real logged row (see
// UnifiedFeedModel::historyData()'s own comment: "Status: blank for a
// valid, already-logged row"): blank text, no pill/box, while the
// operator is still typing a new (non-dupe) callsign, matching DXLog's
// own row 10 (blank "Stn" cell). Only a real dupe gets a small red
// badge -- the same PillDelegate visual family m_feedTable's own
// UNGÜLTIG/DUPE cells already use one section down, just painted via a
// QLabel stylesheet here instead of a delegate, since this one row is
// never part of that QAbstractItemModel.
QString dupePillStyle()
{
    return QStringLiteral(
        "QLabel { background: %1; border: 1px solid %2; color: %3;"
        " border-radius: %4px; padding: 0 8px; }")
        .arg(Style::kRedBg(), Style::kRedBorder(), Style::kRedText())
        .arg(Style::kRadius - 1);
}

// --- Entry row layout constants -----------------------------------
//
// The entry row is now sized off the SAME kColumnWidths array
// m_feedTable itself uses (see the file-scope kColumnWidths definition
// below) -- see rebuildEntryRowLayout() -- rather than its own
// independent field-width constants: the whole point of the 2026-09-11
// restyle (see flatFieldStyle()'s own comment) is that the entry row
// IS the table's own column grid, one more row, not a differently-
// proportioned panel next to it. What remains here is genuinely
// independent of the table: horizontal cell padding and the DXLog-style
// status line's own height.
// Not related to the entry row's own layout (added for the DXLog-style
// status line, see setOperatingMode()'s doc comment) -- a slim single-
// text-line strip, narrower than PanelHeaderBar's own 30px
// kHeaderHeight since it is read-only chrome with no button row to fit.
constexpr int kStatusLineHeight = 24;

// Paints a small rounded status/source capsule for any cell that
// carries kPillTextRole, on top of the cell's normal background/text
// (painted first via the base QStyledItemDelegate::paint(), so a
// dimmed already-worked candidate row's colour still shows through
// underneath). Falls back to plain QStyledItemDelegate behavior for
// every other cell. Used only by m_feedTable now -- the entry row's own
// status pill is a real QLabel (see statusPillStyle() above).
class PillDelegate : public QStyledItemDelegate {
public:
    explicit PillDelegate(QObject* parent = nullptr) : QStyledItemDelegate(parent) {}

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        QStyledItemDelegate::paint(painter, option, index);

        const QVariant textVar = index.data(kPillTextRole);
        if (!textVar.isValid()) {
            return;
        }
        const QString text = textVar.toString();
        if (text.isEmpty()) {
            return;
        }

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);

        QFont font = option.font;
        font.setPixelSize(Style::kFontCaption);
        font.setWeight(QFont::DemiBold);
        painter->setFont(font);
        const QFontMetrics metrics(font);

        const int pillH = 18;
        const int pillW = metrics.horizontalAdvance(text) + 16;
        const QRect pillRect(option.rect.left() + 6, option.rect.center().y() - pillH / 2, pillW, pillH);

        const QColor bg(index.data(kPillBgRole).toString());
        const QColor fg(index.data(kPillFgRole).toString());
        const QColor border(index.data(kPillBorderRole).toString());

        painter->setPen(QPen(border, 1));
        painter->setBrush(bg);
        painter->drawRoundedRect(pillRect, 4, 4);
        painter->setPen(fg);
        painter->drawText(pillRect, Qt::AlignCenter, text);

        painter->restore();
    }
};

// Splits ColSerialGridRcvd's own composed "Serial Grid" text into two
// independently drawn halves with a real divider line between them --
// operator, 2026-09-11, after finding the old combined "Exch Emp." cell
// let an edit reach RST too (see UnifiedFeedModel::flags()'s own
// comment): "das gehört auch optisch geteilt mit einem raster", the
// same per-field grid-line language the entry row's own flatFieldStyle()
// already uses (border-right, Style::kGridLine()). Uses the style's own
// SE_ItemViewItemText rect so the LEFT half starts at exactly the x
// every other plain-text column's default-rendered text would -- no
// visual seam versus its neighbours, just one added internal divider.
// The split point is a fixed pixel offset, not content-width-dependent
// -- matching this codebase's general "fixed grid, not organic" column
// philosophy (kColumnWidths) -- so the divider doesn't jump around as
// the serial number grows from "1" to "999".
// The Nr./Grid column's two halves. "12 JN58SD" splits at the space;
// a grid-only value ("JN58SD", a QSO logged without a received serial
// -- seen in the operator's own log 2026-09-21) still belongs in the
// GRID half with a dash in the serial half, not left-aligned into the
// serial half as if it were a number. Serial-only ("12") and the
// unknown dash stay unsplit (drawn plainly in the serial half).
bool looksLikeGrid(const QString& text)
{
    static const QRegularExpression grid(QStringLiteral("^[A-Ra-r]{2}[0-9]{2}([A-Xa-x]{2})?$"));
    return grid.match(text).hasMatch();
}

bool splitSerialGrid(const QString& text, QString* serialPart, QString* gridPart)
{
    const int splitPos = text.indexOf(QLatin1Char(' '));
    if (splitPos > 0) {
        *serialPart = text.left(splitPos);
        *gridPart = text.mid(splitPos + 1);
        return true;
    }
    if (looksLikeGrid(text)) {
        *serialPart = Style::unknownDash();
        *gridPart = text;
        return true;
    }
    return false;
}

class SerialGridDelegate : public QStyledItemDelegate {
public:
    explicit SerialGridDelegate(QObject* parent = nullptr) : QStyledItemDelegate(parent) {}

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        const QString fullText = index.data(Qt::DisplayRole).toString();
        QString serialPart;
        QString gridPart;
        if (!splitSerialGrid(fullText, &serialPart, &gridPart)) {
            // Nothing to split (empty, the unknown-dash placeholder, or
            // a serial-only value) -- plain default paint.
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }

        // QStyledItemDelegate::paint() re-derives its OWN working copy's
        // text via initStyleOption(index) internally, regardless of what
        // is passed in as `option` -- clearing a local copy's `text`
        // before calling it does nothing (Qt overwrites it right back
        // from the model). The override below is the only way to
        // actually suppress the base class's single-string text draw:
        // it runs via virtual dispatch from INSIDE this same paint()
        // call, blanking `text` for exactly this splittable case, so
        // this draws background/selection/focus only -- our own two-part
        // text goes on top of that, not underneath a duplicate.
        QStyledItemDelegate::paint(painter, option, index);

        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);

        QStyle* style = opt.widget ? opt.widget->style() : QApplication::style();
        const QRect textRect = style->subElementRect(QStyle::SE_ItemViewItemText, &opt, opt.widget);

        QColor textColor = index.data(Qt::ForegroundRole).value<QColor>();
        if (!textColor.isValid()) {
            textColor = opt.palette.color(QPalette::Text);
        }
        if (opt.state & QStyle::State_Selected) {
            textColor = opt.palette.color(QPalette::HighlightedText);
        }

        // In den festen Ansichten gibt die Spaltenaufteilung die Stelle
        // vor, und es steht kein Strich dazwischen.
        const int vorgabe = opt.widget ? opt.widget->property("cpEmpfBreite").toInt() : 0;
        const int leftWidth = vorgabe > 0 ? qMax(18, vorgabe - 6)
                                          : qMax(18, qMin(46, textRect.width() - 20));
        const int dividerX = textRect.left() + leftWidth + kEntryRowHPadding / 2;

        painter->save();
        painter->setFont(opt.font);
        painter->setPen(textColor);
        painter->drawText(QRect(textRect.left(), textRect.top(), leftWidth, textRect.height()),
                           Qt::AlignVCenter | Qt::AlignLeft, serialPart);

        if (vorgabe <= 0) {
            painter->setPen(QColor(Style::kGridLine()));
            painter->drawLine(dividerX, textRect.top(), dividerX, textRect.bottom());
        }

        painter->setPen(textColor);
        painter->drawText(QRect(dividerX + kEntryRowHPadding / 2, textRect.top(),
                                 textRect.right() - (dividerX + kEntryRowHPadding / 2), textRect.height()),
                           Qt::AlignVCenter | Qt::AlignLeft, gridPart);
        painter->restore();
    }

protected:
    void initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const override
    {
        QStyledItemDelegate::initStyleOption(option, index);
        // Only for the splittable case (see paint() above) -- a plain
        // dash/serial-only value goes through the ordinary, unmodified
        // base-class draw untouched.
        QString serialPart;
        QString gridPart;
        if (splitSerialGrid(option->text, &serialPart, &gridPart)) {
            option->text.clear();
        }
    }
};

// The entry row's own chrome: a flat panel-background fill, the single
// 2px amber left accent bar that replaces the old full-row amber tint
// (see UnifiedLogWidget.h's class comment -- this is the concrete fix
// for Martin's "too much colour" complaint), and a 1px bottom border
// shared with m_feedTable directly below it, with zero layout gap, so
// the two read as one continuous panel surface with one header (the
// "Log" PanelHeaderBar MainWindow already registers this whole widget
// under -- see MainWindow.cpp's registerPanel(QStringLiteral("unifiedlog"), ...)).
// Painting its own background explicitly (rather than relying on
// Style::appStyleSheet()'s generic "QWidget { background }" QSS
// cascade) keeps this row visually identical to its parent panel
// (kPanelBg) regardless of stylesheet inheritance quirks, the same
// reasoning PanelHeaderBar::paintEvent() already applies to its own
// header strip.
class EntryRowFrame : public QWidget {
public:
    explicit EntryRowFrame(QWidget* parent = nullptr) : QWidget(parent) {}

protected:
    void paintEvent(QPaintEvent* /*event*/) override
    {
        // No amber accent bar any more -- this row IS a table row now,
        // not a distinct panel beside one (see flatFieldStyle()'s own
        // comment on the 2026-09-11 DXLog.net "row 10" reference); a
        // left accent bar was exactly the kind of "separate design
        // language" cue the operator pointed at.
        //
        // The bottom line is now always drawn, regardless of
        // setEntryRowPosition() -- a follow-up correction the same day
        // ("mache auch einen raster über das callsign, was ich eingebe
        // usw.! wie bei den bereits abgeschlossenen qso") pointed out
        // every one of m_feedTable's OWN rows has a bottom gridline
        // (Style::kGridLine(), via appStyleSheet()'s QTableView rule) --
        // this row is one more row of that same grid regardless of
        // which end of the table it sits at, so it keeps the same
        // gridline unconditionally. Same colour as the table's own
        // gridline-color (kBorder), not the dimmer kBorderSubtle this
        // used before that correction.
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, false);
        painter.fillRect(rect(), QColor(Style::kPanelBg()));
        painter.setPen(QColor(Style::kGridLine()));
        painter.drawLine(0, height() - 1, width() - 1, height() - 1);
    }
};

} // namespace

// Das frei zurücksetzbare Modell der Log-Liste: die geloggten QSOs, in
// der Zeitfolge aufsteigend (ältestes zuerst -- DXLog.nets eigene
// Reihenfolge, siehe rebuild()). Sonst nichts.
//
// Bis 2026-09-28 hingen hier zusätzlich eine Trennzeile und darunter
// die noch nicht gearbeiteten Spots aus ON4KST und Cluster. Das ist
// raus: bei leerem Log füllten sie die ganze Liste mit Zeilen ohne
// Nummer, Band und Zeit, die wie kaputte QSOs aussahen (Martin,
// 2026-09-28, mit Bild: "nach neuem log beginnen erscheint dies"). N1MM
// und DXLog.net halten ihr Log-Fenster ebenso frei davon. Die Spots
// stehen weiter in Bandmap, Karte und Zielvorschlag, und der Chat
// ohnehin -- verloren geht nichts, es steht nur nicht mehr im Log.
//
// Vollständig neu gebaut (beginResetModel/endResetModel) bei jedem
// modelReset darunter -- hier unbedenklich, weil dieses Modell keine
// lebenden Editor-Widgets hält, nur Anzeigezellen und die vom
// PillDelegate gezeichneten Pillen. Die Eingabezeile (m_entryRow, ein
// schlichtes QWidget) gehört zu gar keinem Modell, die häufigen
// Rücksetzungen können ihr also nichts anhaben.
class UnifiedFeedModel : public QAbstractTableModel {
    Q_OBJECT

public:
    explicit UnifiedFeedModel(QObject* parent = nullptr) : QAbstractTableModel(parent) {}

    void setLogModel(LogTableModel* model)
    {
        if (m_logModel) {
            disconnect(m_logModel, nullptr, this, nullptr);
        }
        m_logModel = model;
        if (m_logModel) {
            connect(m_logModel, &QAbstractItemModel::modelReset, this, &UnifiedFeedModel::rebuild);
            // A history-row hand-correction/invalid-toggle patches
            // LogTableModel in place (LogTableModel::updateRecord)
            // rather than resetting it -- row count/order is unchanged,
            // only cell values are, so this just re-paints the affected
            // rows rather than rebuilding m_rows (a full rebuild would
            // also risk resetting this model synchronously out from
            // under the QTableView cell editor that is still mid-commit
            // on the very edit that triggered it).
            connect(m_logModel, &QAbstractItemModel::dataChanged, this, [this] {
                if (!m_rows.isEmpty()) {
                    emit dataChanged(index(0, 0), index(m_rows.size() - 1, ColCount - 1));
                }
            });
        }
        rebuild();
    }


    // Bandfarbe in der Bandzelle an/aus -- gesetzt von
    // UnifiedLogWidget::setContestBandCount().
    void setBandTintEnabled(bool on)
    {
        if (m_bandTint == on) {
            return;
        }
        m_bandTint = on;
        if (!m_rows.isEmpty()) {
            emit dataChanged(index(0, ColBand), index(m_rows.size() - 1, ColBand));
        }
    }

    void setGridFilter(const QString& text)
    {
        if (m_gridFilter == text) {
            return;
        }
        m_gridFilter = text;
        rebuild();
    }

    int rowCount(const QModelIndex& parent = QModelIndex()) const override { return parent.isValid() ? 0 : m_rows.size(); }
    int columnCount(const QModelIndex& parent = QModelIndex()) const override { return parent.isValid() ? 0 : ColCount; }

    QVariant data(const QModelIndex& index, int role) const override
    {
        if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size()) {
            return QVariant();
        }
        const RowRef& ref = m_rows.at(index.row());
        switch (ref.kind) {
        case RowKind::History: return historyData(ref.sourceRow, index.column(), role);
        }
        return QVariant();
    }

    // Die festen Ansichten zeigen die Tabelle wie ihr Vorschlagsbild.
    void setBildModus(bool an)
    {
        if (m_bildModus == an) {
            return;
        }
        m_bildModus = an;
        m_empfKopf.clear();
        if (!m_rows.isEmpty()) {
            emit dataChanged(index(0, 0), index(m_rows.size() - 1, ColCount - 1));
        }
        emit headerDataChanged(Qt::Horizontal, 0, ColCount - 1);
    }

    // "EMPF" und "LOCATOR" stehen ueber EINER Spalte; der Zwischenraum
    // haengt an ihrer Breite.
    void setEmpfKopf(const QString& text)
    {
        if (m_empfKopf == text) {
            return;
        }
        m_empfKopf = text;
        emit headerDataChanged(Qt::Horizontal, ColSerialGridRcvd, ColSerialGridRcvd);
    }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const override
    {
        if (orientation == Qt::Horizontal && m_bildModus) {
            if (role == Qt::DisplayRole) {
                switch (section) {
                case ColSerial: return QStringLiteral("NR");
                case ColBand: return QStringLiteral("BAND");
                case ColTime: return QStringLiteral("UTC");
                case ColCall: return QStringLiteral("RUFZEICHEN");
                case ColRstSent: return QStringLiteral("RST");
                case ColSerialSent: return QStringLiteral("GES");
                case ColRstRcvd: return QStringLiteral("RST");
                case ColSerialGridRcvd: return m_empfKopf;
                case ColKm: return QStringLiteral("KM");
                case ColDeg: return QString::fromUtf8("°");
                default: return QString();
                }
            }
            if (role == Qt::TextAlignmentRole) {
                const bool rechts = section == ColKm || section == ColDeg;
                return QVariant::fromValue(Qt::Alignment((rechts ? Qt::AlignRight : Qt::AlignLeft)
                                                         | Qt::AlignVCenter));
            }
        }
        if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
            return QAbstractTableModel::headerData(section, orientation, role);
        }
        return columnHeaderText(section);
    }


    // Logged-QSO rows only (everything above the divider) -- what
    // UnifiedLogWidget::rebuildFeedRows() watches to scroll a newly
    // logged QSO into view.
    int historyRowCount() const { return m_rows.size(); }


    // The QSO's real database id for a History row at `row`, or -1 if
    // `row` is not a History row (Divider/Candidate) or out of range --
    // used by handleFeedRowClicked()'s Status-column invalid-toggle.
    int historyQsoIdForRow(int row) const
    {
        if (!m_logModel || row < 0 || row >= m_rows.size()) {
            return -1;
        }
        const RowRef& ref = m_rows.at(row);
        if (ref.kind != RowKind::History) {
            return -1;
        }
        return m_logModel->recordAt(ref.sourceRow).id;
    }

    // Only a History row's Call/Nr.-Grid cells are editable -- NOT
    // ColRstRcvd, deliberately (operator, 2026-09-11: "59 ist immer fix,
    // kann man nicht ändern, man soll auch nicht hier reinklicken
    // können" -- RST is a fixed contest-report convention, never
    // genuinely-exchanged information, so it must not even open an
    // editor). ColExchRcvd (the old single combined "59 001 JN67VV"
    // cell) is likewise excluded now -- it used to be the only editable
    // received-exchange cell in Compact view, which is exactly what let
    // an edit reach RST in the first place: double-clicking anywhere in
    // that one cell (operator, same day: "ich habe bei 59 reingeklickt
    // und der locator war in der gleichen raster") opened the WHOLE
    // string, RST included. Both view modes now always show the split
    // Rcvd columns instead (see setViewMode()), so ColSerialGridRcvd is
    // the one and only editable received-exchange cell in either mode.
    // See UnifiedLogWidget.h's historyCallsignEditRequested/
    // historyExchangeRcvdEditRequested doc comment for the DXLog.net-
    // equivalent scope this covers (date/time/frequency/operator go
    // through a separate dialog in real DXLog.net, not sub-fields of
    // this cell).
    Qt::ItemFlags flags(const QModelIndex& index) const override
    {
        const Qt::ItemFlags base = QAbstractTableModel::flags(index);
        if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size()) {
            return base;
        }
        const RowRef& ref = m_rows.at(index.row());
        if (ref.kind == RowKind::History
            && (index.column() == ColCall || index.column() == ColSerialGridRcvd || index.column() == ColTime)) {
            return base | Qt::ItemIsEditable;
        }
        return base;
    }

    // Commits an in-place edit of a History row's Call or Nr.-Grid
    // cell -- does not touch LogTableModel/the database directly (this
    // model has no reference to either); it just re-emits the edit as a
    // signal for UnifiedLogWidget to bubble up to MainWindow (which owns
    // AppController::database() and the active ContestDefinition needed
    // to re-derive RST/Serial/Grid from the typed text). The actual
    // on-screen update then arrives back through LogTableModel::
    // updateRecord()'s dataChanged (see setLogModel() above), not from
    // here directly.
    bool setData(const QModelIndex& index, const QVariant& value, int role = Qt::EditRole) override
    {
        if (role != Qt::EditRole || !index.isValid() || index.row() < 0 || index.row() >= m_rows.size() || !m_logModel) {
            return false;
        }
        const RowRef& ref = m_rows.at(index.row());
        if (ref.kind != RowKind::History) {
            return false;
        }
        const QsoRecord& record = m_logModel->recordAt(ref.sourceRow);
        if (index.column() == ColCall) {
            const QString newCall = value.toString().trimmed().toUpper();
            if (newCall.isEmpty()) {
                return false;
            }
            emit historyCallsignEditRequested(record.id, newCall);
            return true;
        }
        if (index.column() == ColTime) {
            // Typed as "HH:MM" (keeps the date) or "YYYY-MM-DD HH:MM";
            // MainWindow::handleHistoryTimeEditRequested() parses and
            // rejects anything else with a message, not here.
            const QString text = value.toString().trimmed();
            if (text.isEmpty()) {
                return false;
            }
            emit historyTimeEditRequested(record.id, text);
            return true;
        }
        if (index.column() == ColSerialGridRcvd) {
            // Re-attach the record's OWN existing RST unchanged as the
            // first token -- MainWindow::handleHistoryExchangeRcvdEditRequested()
            // re-derives RST/Serial/Grid from this text POSITIONALLY, by
            // the active ContestDefinition's declared field order (RST
            // first, matching every shipped contest_definitions/*.json
            // and this row's own visual RST-then-Nr./Grid order). Without
            // this, the operator's typed Serial digits would land in the
            // RST slot instead -- exactly the "59 darf nicht editierbar
            // sein" the operator was reacting to, just moved into the
            // re-parse instead of the click.
            const QString rest = value.toString().trimmed();
            const QString composed =
                record.rstRcvd.isEmpty() ? rest : (record.rstRcvd + QLatin1Char(' ') + rest);
            emit historyExchangeRcvdEditRequested(record.id, composed);
            return true;
        }
        return false;
    }

public slots:
    void rebuild()
    {
        beginResetModel();
        m_rows.clear();

        if (m_logModel) {
            // Chronological ascending (oldest first, growing downward) --
            // DXLog.net's OWN real "Contest recorder" behaviour (operator,
            // 2026-09-11, after a screenshot proving it directly: QSO#1
            // at the top through QSO#9, THEN the live entry row as
            // QSO#10, continuing the SAME sequence -- "fortlaufend").
            // The previous newest-first order here was wrong -- see this
            // same comment's own earlier (incorrect) claim that
            // newest-first was "the DXLog.net/N1MM+ convention"; it
            // wasn't, confirmed against the operator's real screenshot,
            // not assumed from memory. LogTableModel's own row order
            // (ORDER BY id ASC) already matches this directly, so this
            // loop is now a straight pass-through, not a reversal.
            for (int r = 0; r < m_logModel->rowCount(); ++r) {
                if (!m_gridFilter.isEmpty()) {
                    const QString grid = m_logModel->data(m_logModel->index(r, LogTableModel::ColumnGrid)).toString();
                    if (!grid.contains(m_gridFilter, Qt::CaseInsensitive)) {
                        continue;
                    }
                }
                m_rows.append({RowKind::History, r});
            }
        }

        // Seit 2026-09-28 stehen hier NUR noch geloggte QSOs. Die Spots
        // aus ON4KST und Cluster hingen bis dahin unter einer Trennzeile
        // in derselben Liste -- und bei leerem Log füllten sie die ganze
        // Liste mit Zeilen ohne Nummer, Band und Zeit, die wie kaputte
        // QSOs aussahen (Martin, 2026-09-28, mit Bild: "nach neuem log
        // beginnen erscheint dies"). N1MM und DXLog.net halten ihr
        // Log-Fenster ebenfalls frei davon; die Spots stehen dort in
        // Bandmap und Spot-Fenster. Hier genauso: Bandmap, Karte und die
        // Zielvorschläge zeigen sie weiter, der Chat ohnehin.

        endResetModel();
        emit rebuilt();
    }

signals:
    // A reset (see rebuild() above) silently drops any QTableView::
    // setSpan() previously applied to the divider row -- the view
    // reapplies it in response to this.
    void rebuilt();

    // See setData() above -- bubbled up verbatim by UnifiedLogWidget as
    // its own same-named public signals.
    void historyCallsignEditRequested(int qsoId, const QString& newCallsign);
    void historyExchangeRcvdEditRequested(int qsoId, const QString& newText);
    void historyTimeEditRequested(int qsoId, const QString& newText);

private:
    enum class RowKind { History };
    struct RowRef {
        RowKind kind;
        int sourceRow = -1;
    };


    QVariant historyData(int sourceRow, int column, int role) const
    {
        if (!m_logModel) {
            return QVariant();
        }
        const QsoRecord& record = m_logModel->recordAt(sourceRow);

        if (m_bildModus) {
            if (role == Qt::TextAlignmentRole && (column == ColKm || column == ColDeg)) {
                return QVariant::fromValue(Qt::Alignment(Qt::AlignRight | Qt::AlignVCenter));
            }
            if (!record.isInvalid) {
                // Das Rufzeichen fuehrt, die Beiwerte treten zurueck.
                if (role == Qt::ForegroundRole
                    && (column == ColSerial || column == ColTime || column == ColRstSent
                        || column == ColSerialSent || column == ColRstRcvd || column == ColDeg)) {
                    return QColor(Style::kTextSecondary());
                }
                if (role == Qt::FontRole && column == ColCall) {
                    QFont font = Style::monoFont(QFont(), Style::kFontBody + 1, QFont::DemiBold);
                    return font;
                }
            }
            if (role == Qt::DisplayRole && (column == ColKm || column == ColDeg)) {
                const QString roh = m_logModel
                    ->data(m_logModel->index(sourceRow, column == ColKm ? LogTableModel::ColumnDistanceKm
                                                                        : LogTableModel::ColumnBearingDeg))
                    .toString();
                bool zahl = false;
                const double wert = roh.toDouble(&zahl);
                if (!zahl) {
                    return roh;
                }
                return column == ColKm ? QString::number(qRound(wert))
                                       : QString::number(qRound(wert)) + QString::fromUtf8("°");
            }
        }

        // Qt's default cell editor (QStyledItemDelegate, no custom
        // delegate needed here -- see flags()/setData() above) pre-fills
        // from EditRole, not DisplayRole -- the raw record field, not
        // the "unknown is a dash" formatted text LogTableModel's own
        // DisplayRole values give the other columns below.
        if (role == Qt::EditRole) {
            switch (column) {
            case ColCall: return record.callsign;
            // Serial+Grid only, RST excluded -- see setData()'s own
            // comment on why RST is re-attached separately rather than
            // ever entering the editable text at all.
            case ColSerialGridRcvd: return serialGridRcvdText(record);
            // The shown HH:mm; a corrected time keeps the date unless
            // one is typed along (see setData()).
            case ColTime: return m_logModel->data(m_logModel->index(sourceRow, LogTableModel::ColumnTime));
            default: return QVariant();
            }
        }

        if (record.isInvalid) {
            // A QSO marked invalid (see this task's report on
            // DXLog.net's own "mark invalid, never delete" model) reads
            // as struck-through and dimmed across the whole row -- the
            // same visual family a worked-and-dimmed candidate row
            // already uses one section down (candidateData() below).
            if (role == Qt::ForegroundRole) {
                return QColor(Style::kTextInactive());
            }
            if (role == Qt::FontRole) {
                QFont font;
                font.setStrikeOut(true);
                return font;
            }
        }

        if (role == Qt::ForegroundRole && column == ColBand && m_bandTint) {
            // Nur die Bandzelle, nur der Text. Ein ungültiges QSO ist
            // oben schon abgefangen -- dort schlägt das gedimmte Grau
            // die Bandfarbe, weil "zählt nicht" die wichtigere Aussage
            // ist.
            // Der Ton kommt aus dem Farbthema (Style::bandTint), nicht
            // aus einer festen Tabelle hier -- sonst passte die Zelle
            // im einen Thema und im anderen nicht.
            const QString tint = Style::bandTint(record.band);
            if (!tint.isEmpty()) {
                return QColor(tint);
            }
        }

        if (role != Qt::DisplayRole) {
            if (column == ColStatus && record.isInvalid) {
                // UNGÜLTIG pill -- red, the same warning family DUPE
                // already uses on the entry row, clicking it again (see
                // handleFeedRowClicked()) toggles it back.
                if (role == kPillTextRole) { return QStringLiteral("UNGÜLTIG"); }
                if (role == kPillBgRole) { return Style::kRedBg(); }
                if (role == kPillFgRole) { return Style::kRedText(); }
                if (role == kPillBorderRole) { return Style::kRedBorder(); }
            }
            if (column == ColStatus && record.isDupe) {
                // DUPE pill for an already-logged duplicate (0 points,
                // "D" in the EDI) -- found 2026-09-21 checking the log
                // end to end: a logged dupe looked exactly like a valid
                // QSO, only the entry row ever showed DUPE. Amber, not
                // red: it is a fact about the log, not a mistake to
                // undo the way UNGÜLTIG is.
                if (role == kPillTextRole) { return QStringLiteral("DUPE"); }
                if (role == kPillBgRole) { return Style::kAmberBg(); }
                if (role == kPillFgRole) { return Style::kAmberWarn(); }
                if (role == kPillBorderRole) { return Style::kAmberBorder(); }
            }
            return QVariant();
        }
        switch (column) {
        // Real per-QSO data (QsoRecord::serialSent, from
        // ContestDatabase::nextSerialForContest() at log time -- see
        // MainWindow::handleLogRequested()), read straight off `record`
        // since LogTableModel itself has no matching column of its own
        // to proxy through (unlike every other case here). Unknown is a
        // dash, not "0" -- HAUSSTIL rule 7 -- for the (today
        // unreachable, since every logged QSO gets a serial) case where
        // it was never set.
        // Die CHRONOLOGISCHE Nummer: das wievielte QSO dieses Logs das
        // ist, 1 aufwärts. Martin, 2026-09-28: "es ist keine
        // chronologische nmer vorhanden."
        //
        // Bis dahin stand hier die GESENDETE Contest-Nummer
        // (record.serialSent). Das war zweimal falsch: sie steht schon
        // im gesendeten Austausch daneben ("59 001 JN67VV"), und in der
        // Ansicht DXLog-Vollspalten hätte sie mit der eigenen Spalte
        // "Nr. gesendet" (ColSerialSent) buchstäblich dasselbe gezeigt.
        // Und sie ist auf UKW gar nicht chronologisch: die laufende
        // Nummer fängt je Band wieder bei 001 an (IARU R1), also stünde
        // nach einem Bandwechsel wieder eine 1 in der Liste.
        //
        // LogTableModel ist aufsteigend sortiert (ältestes QSO zuerst,
        // siehe rebuild()), sourceRow ist also schon die Position in der
        // Zeitfolge.
        case ColSerial: return paddedSerial(sourceRow + 1);
        case ColTime: return m_logModel->data(m_logModel->index(sourceRow, LogTableModel::ColumnTime));
        case ColCall: return m_logModel->data(m_logModel->index(sourceRow, LogTableModel::ColumnCallsign));
        // "Exch Ges." / "Exch Emp." == what we sent / what we received,
        // matching LogTableModel's own ColumnExchangeSent/-Rcvd exactly.
        case ColExchSent: return m_logModel->data(m_logModel->index(sourceRow, LogTableModel::ColumnExchangeSent));
        case ColExchRcvd: return m_logModel->data(m_logModel->index(sourceRow, LogTableModel::ColumnExchangeRcvd));
        case ColKm: return m_logModel->data(m_logModel->index(sourceRow, LogTableModel::ColumnDistanceKm));
        case ColDeg: return m_logModel->data(m_logModel->index(sourceRow, LogTableModel::ColumnBearingDeg));
        // DXLog-Vollspalten-only -- read straight off `record`, same
        // "no matching LogTableModel column to proxy through" reasoning
        // ColSerial above already documents. Each is real per-QSO data
        // QsoRecord already stores as its own field (see QsoRecord.h);
        // unknown is a dash, not a fabricated value -- HAUSSTIL rule 7.
        case ColBand: return record.band.isEmpty() ? Style::unknownDash() : record.band;
        case ColRstSent: return record.rstSent.isEmpty() ? Style::unknownDash() : record.rstSent;
        case ColSerialSent: return record.serialSent ? paddedSerial(*record.serialSent) : Style::unknownDash();
        case ColRstRcvd: return record.rstRcvd.isEmpty() ? Style::unknownDash() : record.rstRcvd;
        case ColSerialGridRcvd: {
            // DXLog.net combines Nr. and Grid into one trailing column
            // on the received side only (the sent side never carries an
            // own-grid field) -- see the mockup's own header/sample row.
            // Now this cell's whole column is ALWAYS shown (both view
            // modes -- see setViewMode()) and is the one editable
            // received-exchange cell (see flags()/setData() above); its
            // own SerialGridDelegate paints a real divider line between
            // the two values (operator, 2026-09-11: "das gehört auch
            // optisch geteilt mit einem raster").
            const QString text = serialGridRcvdText(record);
            return text.isEmpty() ? Style::unknownDash() : text;
        }
        default: return QVariant(); // Status: blank for a valid, already-logged row, matching the mockup.
        }
    }



    LogTableModel* m_logModel = nullptr;
    QString m_gridFilter;
    bool m_bandTint = false;
    bool m_bildModus = false;
    QString m_empfKopf;
    QVector<RowRef> m_rows;
};

UnifiedLogWidget::UnifiedLogWidget(QWidget* parent)
    : QWidget(parent)
    , m_entryRow(new EntryRowFrame(this))
    , m_feedTable(new QTableView(this))
    , m_feedModel(new UnifiedFeedModel(this))
    , m_callsignEdit(new QLineEdit(this))
    , m_sentExchangeLabel(new QLabel(this))
    , m_statusPillLabel(new QLabel(this))
    , m_callsignLookupTimer(new QTimer(this))
{
    // --- Entry row: one more row of m_feedTable's own grid, not a ----
    // --- separate panel (2026-09-11 DXLog.net "row 10" restyle) -------
    // See flatFieldStyle()'s own comment and rebuildEntryRowLayout()
    // below, which does the actual per-column sizing/ordering (mode-
    // aware: Compact vs DxLogFullColumns) every time it is needed --
    // construction just builds the persistent value widgets themselves
    // once.
    m_entryRow->setObjectName(QLatin1String(kEntryRowObjectName));
    // Fixed vertical size policy: this row's height comes entirely from
    // its own children's fixed sizes, matching m_feedTable's own fixed
    // per-row height -- the same "no scrollbars, deterministic height"
    // intent the original frozen single-row entry table had.
    m_entryRow->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

    // See m_entryRowScroll's own doc comment in the header -- keeps
    // m_entryRow at its own natural (column-sum) width and lets the
    // viewport scroll it horizontally, driven from m_feedTable's own
    // horizontal scrollbar (connected once m_feedTable exists, below).
    m_entryRowScroll = new QScrollArea(this);
    m_entryRowScroll->setObjectName(QLatin1String(kEntryRowScrollObjectName));
    m_entryRowScroll->setWidgetResizable(false);
    m_entryRowScroll->setFrameShape(QFrame::NoFrame);
    m_entryRowScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_entryRowScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_entryRowScroll->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    m_entryRowScroll->setWidget(m_entryRow);

    m_entryRowLayout = new QHBoxLayout(m_entryRow);
    m_entryRowLayout->setContentsMargins(0, 0, 0, 0);
    m_entryRowLayout->setSpacing(0);

    m_callsignEdit->setPlaceholderText(QStringLiteral("Callsign"));
    m_callsignEdit->setMaxLength(16);
    // Regular weight, matching m_feedTable's own Call column exactly --
    // no FontRole::Bold anywhere in historyData()/candidateData() for
    // that column (only an invalid row's strike-through changes its
    // font at all).
    m_callsignEdit->setFont(Style::monoFont(m_callsignEdit->font(), Style::kFontBody));
    m_callsignEdit->setObjectName(QLatin1String(kCallsignEditObjectName));
    m_callsignEdit->setStyleSheet(flatFieldStyle(false));
    upshiftWhileTyping(m_callsignEdit);
    m_callsignEdit->setFrame(false);
    m_callsignEdit->setTextMargins(kEntryRowHPadding, 0, kEntryRowHPadding, 0);
    // DXLog.net's real model (dxlog.net/docs/index.php/Main_Window,
    // verified for this task -- see the report): "[Enter] is used to
    // log a contact" from ANY entry-row field, not only the last one in
    // sequence -- a plain signal-to-signal connection, same as every
    // exchange sub-field gets in rebuildExchangeCell() below. Getting
    // from Call to the exchange sub-fields is [Space]/[Tab] (see
    // eventFilter()/nextFieldForTab()), never Enter.
    // Enter -> logRequested() is handled in eventFilter() for every
    // entry-row field (not via QLineEdit::returnPressed -- see there).
    connect(m_callsignEdit, &QLineEdit::textChanged, this, &UnifiedLogWidget::formChanged);
    connect(m_callsignEdit, &QLineEdit::textChanged, this, &UnifiedLogWidget::onCallsignTextChanged);
    m_callsignEdit->installEventFilter(this);

    // Live-ticking Time cell -- see its own doc comment in the header.
    // Same flat styling as rebuildEntryRowLayout()'s throwaway blank
    // cells (built once here instead, since this one is never actually
    // blank).
    m_entryTimeLabel = new QLabel(this);
    m_entryTimeLabel->setFont(Style::monoFont(m_entryTimeLabel->font(), Style::kFontBody));
    m_entryTimeLabel->setStyleSheet(
        QStringLiteral("color: %1; background: transparent; border-right: 1px solid %2; padding: 0 %3px;")
            .arg(Style::kTextPrimary(), Style::kGridLine())
            .arg(kEntryRowHPadding));
    m_liveClockTimer = new QTimer(this);
    m_liveClockTimer->setInterval(1000);
    connect(m_liveClockTimer, &QTimer::timeout, this, [this]() {
        m_entryTimeLabel->setText(QDateTime::currentDateTimeUtc().time().toString(QStringLiteral("HH:mm")));
    });
    m_liveClockTimer->start();
    m_entryTimeLabel->setText(QDateTime::currentDateTimeUtc().time().toString(QStringLiteral("HH:mm")));

    // Live km/bearing preview -- operator, 2026-09-11: "die grad anzeige
    // von meinem standort zum qsp partner sollten sofort angezeigt
    // werden" (a direct reversal of the earlier mockup-E decision to
    // omit this, see setEntryDistanceBearing()'s own doc comment).
    // Persistent, same "survives rebuildEntryRowLayout() via detach/
    // reattach, not delete/recreate" reasoning as m_entryTimeLabel just
    // above -- MainWindow keeps pushing fresh values into these via
    // setEntryDistanceBearing() as the operator types the other
    // station's grid, so they must be the SAME instance across any
    // later rebuild, not a throwaway addBlank() cell.
    m_entryKmLabel = new QLabel(Style::unknownDash(), this);
    m_entryDegLabel = new QLabel(Style::unknownDash(), this);
    for (QLabel* label : {m_entryKmLabel, m_entryDegLabel}) {
        label->setFont(Style::monoFont(label->font(), Style::kFontBody));
        label->setStyleSheet(
            QStringLiteral("color: %1; background: transparent; border-right: 1px solid %2; padding: 0 %3px;")
                .arg(Style::kTextPrimary(), Style::kGridLine())
                .arg(kEntryRowHPadding));
    }

    // Placeholder host for the per-contest exchange sub-fields, torn
    // down and rebuilt by rebuildExchangeCell() every setExchangeFields()
    // call. Empty at construction time; the shipped app always calls
    // setExchangeFields() shortly after construction (see
    // MainWindow.cpp).
    m_exchangeFieldsHost = new QWidget(m_entryRow);
    auto* emptyHostLayout = new QHBoxLayout(m_exchangeFieldsHost);
    emptyHostLayout->setContentsMargins(0, 0, 0, 0);
    emptyHostLayout->setSpacing(0);

    m_sentExchangeLabel->setText(Style::unknownDash());
    m_sentExchangeLabel->setFont(Style::monoFont(m_sentExchangeLabel->font(), Style::kFontBody));
    m_sentExchangeLabel->setStyleSheet(
        QStringLiteral("color: %1; background: transparent; border-right: 1px solid %2; padding: 0 %3px;")
            .arg(Style::kTextPrimary(), Style::kGridLine())
            .arg(kEntryRowHPadding));

    // No coloured pill box while the row is still just "new" -- blank,
    // matching m_feedTable's own Status column on an ordinary valid
    // logged row (see UnifiedFeedModel::historyData()'s own comment)
    // and DXLog's row 10 itself (blank "Stn" cell). Only updateStatusPill(true)
    // (a real dupe) paints the small red badge -- see dupePillStyle().
    m_statusPillLabel->setObjectName(QLatin1String(kStatusPillObjectName));
    m_statusPillLabel->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    updateStatusPill(false);

    // rebuildEntryRowLayout() (called from setViewMode() below, and
    // again on every later setViewMode() call) does the actual
    // addWidget()s in the right order/widths for the current column
    // mode -- nothing more to add to m_entryRowLayout here.

    // --- DXLog-style status line (see setOperatingMode()'s doc comment
    // in UnifiedLogWidget.h) -- a thin strip directly above the feed
    // table, one line: "most recently logged QSO" on the left, the
    // current Run/S&P operating mode on the right. kStatusBarBg/
    // kStatusBarBorder (StyleKit.h: "Status bar, per StyleConstants.h")
    // is exactly this surface's own token family, not the panel/inset
    // fills used elsewhere in this row. WA_StyledBackground is required
    // for a plain QWidget to paint its own stylesheet background at all
    // -- see Style::applyPanelFrameStyle()'s own comment on this exact
    // Qt gotcha; not reusing that helper directly here since it also
    // draws a full rounded panel border, which this flat single-line
    // strip does not want.
    m_statusLine = new QWidget(this);
    m_statusLine->setObjectName(QLatin1String(kStatusLineObjectName));
    m_statusLine->setAttribute(Qt::WA_StyledBackground, true);
    m_statusLine->setStyleSheet(QStringLiteral("QWidget#%1 { background: %2; border-bottom: 1px solid %3; }")
                                     .arg(QLatin1String(kStatusLineObjectName), Style::kStatusBarBg(),
                                          Style::kStatusBarBorder()));
    m_statusLine->setFixedHeight(kStatusLineHeight);
    auto* statusLineLayout = new QHBoxLayout(m_statusLine);
    statusLineLayout->setContentsMargins(kEntryRowHPadding, 0, kEntryRowHPadding, 0);
    statusLineLayout->setSpacing(kEntryRowHPadding);

    m_lastQsoLabel = new QLabel(m_statusLine);
    m_lastQsoLabel->setObjectName(QLatin1String(kLastQsoLabelObjectName));
    m_lastQsoLabel->setFont(Style::monoFont(m_lastQsoLabel->font(), Style::kFontSmall));
    m_lastQsoLabel->setStyleSheet(
        QStringLiteral("color: %1; background: transparent;").arg(Style::kTextSecondary()));
    statusLineLayout->addWidget(m_lastQsoLabel);
    statusLineLayout->addStretch(1);

    // Ein gesetzter Grid-Filter wirft Log-Zeilen aus der Liste. Das ist
    // gewollt -- aber es muss dastehen: Martin hatte am 2026-09-28 ein
    // "#" im Filterfeld und sah ein Log ohne ein einziges QSO. Ohne
    // diesen Hinweis sieht ein gefiltertes Log aus wie ein verlorenes.
    // Bernstein wie die Dupe-Meldung: etwas, das den Blick verdient,
    // aber kein Fehler.
    m_filterNoticeLabel = new QLabel(m_statusLine);
    m_filterNoticeLabel->setObjectName(QLatin1String(kFilterNoticeObjectName));
    m_filterNoticeLabel->setFont(Style::capsFont(m_filterNoticeLabel->font()));
    m_filterNoticeLabel->setStyleSheet(
        QStringLiteral("color: %1; background: transparent;").arg(Style::kAmberWarn()));
    m_filterNoticeLabel->hide();
    statusLineLayout->addWidget(m_filterNoticeLabel);

    // Amber, matching m_sentExchangeLabel's own "a value worth the
    // operator's attention" treatment just above, not a state-badge
    // colour (this is plain read-only status text, not a clickable
    // control -- Style.h's blue = interactive/commanded rule does not
    // apply to it).
    m_operatingModeLabel = new QLabel(m_statusLine);
    m_operatingModeLabel->setObjectName(QLatin1String(kOperatingModeLabelObjectName));
    m_operatingModeLabel->setFont(Style::capsFont(m_operatingModeLabel->font()));
    m_operatingModeLabel->setStyleSheet(
        QStringLiteral("color: %1; background: transparent;").arg(Style::kAmberText()));
    statusLineLayout->addWidget(m_operatingModeLabel);

    // --- Feed table: log history + not-yet-worked spot/chat rows -----
    // Sits directly below the entry row with zero layout gap -- the
    // entry row's own EntryRowFrame::paintEvent() draws the 1px shared
    // border between them, and both live inside the same "Log"
    // PanelHeaderBar panel MainWindow registers this whole widget under
    // -- see UnifiedLogWidget.h's class comment.
    m_feedTable->setObjectName(QLatin1String(kFeedTableObjectName));
    m_feedTable->setModel(m_feedModel);
    m_feedTable->horizontalHeader()->hide();
    m_feedTable->verticalHeader()->hide();
    m_feedTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    // A History row's Call/Exch Emp. cells are editable in place
    // (double-click, or select-then-F2/Enter) -- see UnifiedFeedModel::
    // flags()/setData() above; Divider/Candidate rows and every other
    // History column stay non-editable via those same flags(), so a
    // broad trigger set here is safe.
    m_feedTable->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    m_feedTable->setAlternatingRowColors(true);
    // Deliberately not sortingEnabled(true) (unlike the old LogTableView):
    // this one column grid now serves three structurally different row
    // kinds (log history, a divider, spot/chat candidates) that must
    // stay in that fixed relative order -- a free column-header sort
    // would scramble them together.
    m_feedTable->setSortingEnabled(false);
    m_feedTable->setFont(Style::monoFont(m_feedTable->font(), Style::kFontBody));
    // Row height no longer relies on Qt's own lazily-computed default
    // (which does not retroactively track a later setFont() call) --
    // pinned explicitly off THIS font's metrics so every entry-row cell
    // (which reads this same defaultSectionSize(), see
    // rebuildEntryRowLayout()'s own comment) sizes correctly the first
    // time, not just after some row happens to get resized to content.
    // Padding matches the original DXLog-mockup CSS this whole grid
    // follows (log-final-layout.html: "td{padding:7px 10px}").
    m_feedTable->verticalHeader()->setDefaultSectionSize(QFontMetrics(m_feedTable->font()).height() + 14);
    // NOT setStretchLastSection() -- that has no notion of a maximum,
    // and an unbounded-width Status column just relocates the "looks
    // like unused dead space" problem into a real column instead of
    // fixing it (operator, 2026-09-11: "benötigen wir die letzte spalte
    // im log?"). syncStatusColumnWidth() does the same fill, capped at
    // kStatusColumnMaxWidth -- called below once now, and again from
    // resizeEvent()/setViewMode() whenever the panel width or the
    // visible column set changes.
    m_feedTable->setItemDelegateForColumn(ColStatus, new PillDelegate(m_feedTable));
    m_feedTable->setItemDelegateForColumn(ColSerialGridRcvd, new SerialGridDelegate(m_feedTable));

    // Der Tabulator soll weitertragen: Qt schliesst den Editor mit dem
    // Hinweis EditNextItem/EditPreviousItem und rueckt genau eine Spalte
    // weiter -- ist die nicht bearbeitbar (und das sind die meisten,
    // siehe UnifiedFeedModel::flags()), macht es dort gar nichts auf,
    // und das Korrigieren endet nach einer Zelle. Also selbst zur
    // naechsten korrigierbaren Zelle weiter. Verzoegert um einen
    // Durchlauf, weil die Ansicht ihren eigenen Sprung erst nach diesem
    // Signal macht und ihn sonst gleich wieder ueberschreiben wuerde.
    const auto tabulatorTraegtWeiter = [this](QAbstractItemDelegate* delegate) {
        if (!delegate) {
            return;
        }
        connect(delegate, &QAbstractItemDelegate::closeEditor, this,
                [this](QWidget* editor, QAbstractItemDelegate::EndEditHint hint) {
                    const int richtung = hint == QAbstractItemDelegate::EditNextItem
                                             ? 1
                                             : (hint == QAbstractItemDelegate::EditPreviousItem ? -1 : 0);
                    if (richtung == 0) {
                        // Mit Return abgeschlossen (SubmitModelCache):
                        // die Korrektur ist fertig, also zurück in die
                        // Eingabezeile -- dort entsteht das nächste QSO.
                        // Martin, 2026-09-28: "nach einer änderung muss
                        // wieder zur nächsten zeile im contest spring."
                        // Beim Abbrechen mit Esc (RevertModelCache)
                        // genauso: wer abbricht, will weiterloggen.
                        // Nur der Tabulator bleibt in der Tabelle, der
                        // ist zum Weiterkorrigieren da.
                        if (hint == QAbstractItemDelegate::SubmitModelCache
                            || hint == QAbstractItemDelegate::RevertModelCache) {
                            QTimer::singleShot(0, this, [this]() { focusCallsign(); });
                        }
                        return;
                    }
                    if (!editor) {
                        return;
                    }
                    // Nicht currentIndex() fragen: die Ansicht hat ihren
                    // eigenen Sprung um eine Spalte schon gemacht, wenn
                    // dieses Signal ankommt. Der Editor selbst liegt
                    // genau auf seiner Zelle -- also von dort ablesen,
                    // solange er noch steht (geloescht wird er erst
                    // danach).
                    const QModelIndex von = m_feedTable->indexAt(editor->geometry().center());
                    if (!von.isValid()) {
                        return;
                    }
                    const int zeile = von.row();
                    const int spalte = von.column();
                    QTimer::singleShot(0, m_feedTable, [this, zeile, spalte, richtung]() {
                        editNextCorrectableCell(m_feedModel->index(zeile, spalte), richtung);
                    });
                });
    };
    tabulatorTraegtWeiter(m_feedTable->itemDelegate());
    tabulatorTraegtWeiter(m_feedTable->itemDelegateForColumn(ColSerialGridRcvd));
    // The table's viewport gets its real width only when the layout
    // runs AFTER this widget's own resizeEvent() -- so the column fit
    // (fitColumnsToViewport()) listens to the viewport's own resize,
    // see eventFilter().
    m_feedTable->viewport()->installEventFilter(this);
    m_feedTable->installEventFilter(this);
    connect(m_feedTable, &QTableView::clicked, this, &UnifiedLogWidget::handleFeedRowClicked);

    // Mitschrift für die Fehlersuche am Log: CP_LOG_MITSCHRIFT=<pfad>
    // hält fest, was beim Klicken wirklich ankommt. Gebraucht für
    // Martins Meldung vom 2026-09-29 ("möchte log ändern, funktioniert
    // nicht"): der Prüfstand kann es nicht klären, weil QTest-Mausklicks
    // ein Fenster brauchen, das wirklich auf dem Schirm liegt -- in der
    // Reihe läuft keiner. Also im laufenden Programm nachsehen.
    if (!qgetenv("CP_LOG_MITSCHRIFT").isEmpty()) {
        auto schreibe = [](const QString& text) {
            QFile mit(QString::fromLocal8Bit(qgetenv("CP_LOG_MITSCHRIFT")));
            if (mit.open(QIODevice::Append | QIODevice::Text)) {
                QTextStream(&mit) << QDateTime::currentDateTimeUtc().toString(Qt::ISODate) << ' ' << text
                                  << '\n';
            }
        };
        connect(m_feedTable, &QTableView::clicked, this, [this, schreibe](const QModelIndex& i) {
            schreibe(QStringLiteral("clicked Zeile %1 Spalte %2 editierbar=%3")
                          .arg(i.row()).arg(i.column())
                          .arg(bool(m_feedModel->flags(i) & Qt::ItemIsEditable)));
        });
        connect(m_feedTable, &QTableView::doubleClicked, this, [this, schreibe](const QModelIndex& i) {
            schreibe(QStringLiteral("doubleClicked Zeile %1 Spalte %2 editierbar=%3 -> edit() folgt")
                          .arg(i.row()).arg(i.column())
                          .arg(bool(m_feedModel->flags(i) & Qt::ItemIsEditable)));
        });
    }

    // Löschen: Rechtsklick auf die Zeile oder die Entf-Taste. Martin,
    // 2026-09-27: "fehler sollen einfach und schnell geändert und
    // gelöscht werden" -- also ohne Umweg über ein Menü am Fensterrand.
    // N1MM macht es genauso (Rechtsklick > Delete Contact, Strg+D).
    m_feedTable->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_feedTable, &QTableView::customContextMenuRequested, this, [this](const QPoint& pos) {
        const QModelIndex index = m_feedTable->indexAt(pos);
        const int qsoId = index.isValid() ? m_feedModel->historyQsoIdForRow(index.row()) : -1;
        if (qsoId < 0) {
            return; // eine Spot-/Chat-Zeile ist kein QSO
        }
        QMenu menu(m_feedTable);
        QAction* deleteAction = menu.addAction(QStringLiteral("QSO löschen"));
        // Rückschritt, nicht QKeySequence::Delete: auf einer
        // MacBook-Tastatur gibt es keine eigene Entf-Taste, die Taste
        // mit dem Pfeil ist Rückschritt, und Entf käme nur über
        // fn+Rückschritt (Martin, 2026-09-27: "bei mac gibt es keine
        // entf taste"). Gebunden sind unten beide; im Menü steht die,
        // die er wirklich hat.
        deleteAction->setShortcut(QKeySequence(Qt::Key_Backspace));
        QAction* invalidAction = menu.addAction(QStringLiteral("Als ungültig markieren"));
        invalidAction->setToolTip(QStringLiteral("Bleibt im Log stehen, zählt aber nicht -- für ein strittiges QSO"));
        QAction* chosen = menu.exec(m_feedTable->viewport()->mapToGlobal(pos));
        if (chosen == deleteAction) {
            emit historyDeleteRequested(qsoId);
        } else if (chosen == invalidAction) {
            emit historyInvalidToggleRequested(qsoId);
        }
    });
    // Beide Tasten, und nur solange die Log-Liste den Fokus hat -- beim
    // Tippen in der Eingabezeile löscht Rückschritt weiter Zeichen.
    const auto deleteSelectedRow = [this]() {
        const QModelIndex index = m_feedTable->currentIndex();
        const int qsoId = index.isValid() ? m_feedModel->historyQsoIdForRow(index.row()) : -1;
        if (qsoId >= 0) {
            emit historyDeleteRequested(qsoId);
        }
    };
    for (const QKeySequence& key : {QKeySequence(Qt::Key_Backspace), QKeySequence(QKeySequence::Delete)}) {
        auto* shortcut = new QShortcut(key, m_feedTable);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        connect(shortcut, &QShortcut::activated, this, deleteSelectedRow);
    }
    connect(m_feedModel, &UnifiedFeedModel::rebuilt, this, &UnifiedLogWidget::rebuildFeedRows);
    connect(m_feedModel, &UnifiedFeedModel::historyCallsignEditRequested, this, &UnifiedLogWidget::historyCallsignEditRequested);
    connect(m_feedModel, &UnifiedFeedModel::historyExchangeRcvdEditRequested, this, &UnifiedLogWidget::historyExchangeRcvdEditRequested);
    connect(m_feedModel, &UnifiedFeedModel::historyTimeEditRequested, this, &UnifiedLogWidget::historyTimeEditRequested);
    // Drives m_entryRowScroll from m_feedTable's own horizontal
    // scrollbar (see that member's doc comment) -- one-directional:
    // m_entryRowScroll's own scrollbar is always hidden, the operator
    // only ever drags the table's, so there is no loop to guard against.
    connect(m_feedTable->horizontalScrollBar(), &QAbstractSlider::valueChanged, this,
            [this](int value) { m_entryRowScroll->horizontalScrollBar()->setValue(value); });

    configureFeedColumns();
    // Default Compact view -- hides ColumnSerial until the operator
    // opts into "DXLog-Vollspalten" via the Log panel's own ⚙ (see
    // setViewMode()'s doc comment).
    setViewMode(m_viewMode);

    m_callsignLookupTimer->setSingleShot(true);
    m_callsignLookupTimer->setInterval(kCallsignLookupDebounceMs);
    connect(m_callsignLookupTimer, &QTimer::timeout, this, &UnifiedLogWidget::onCallsignLookupTimeout);

    // --- Chat quick-send row --------------------------------------
    // Operator, 2026-09-12, during a quiet spell ("wenig qso beim
    // rufen"): wants to leave an ON4KST chat message "mit wenig
    // aufwand". Two low-effort paths into the SAME field: type freely
    // and press Enter/"Senden", or click "CQ" to have MainWindow drop
    // a ready-to-send "CQ DE <call>" text in (see setChatInputDraft()'s
    // own doc comment) and just press Enter. Always the panel's last
    // row -- setEntryRowPosition() appends it after the Top/Bottom
    // branch every time, so it stays put regardless of where the entry
    // row itself sits. Plain QLineEdit/QPushButton, no per-widget
    // stylesheet: Style::appStyleSheet() already styles both globally
    // (unlike the entry row's own flatFieldStyle() cells, which
    // deliberately mimic m_feedTable's column grid -- this row is a
    // distinct control, not another table column).
    m_chatRow = new QWidget(this);
    m_chatRow->setAttribute(Qt::WA_StyledBackground, true);
    m_chatRow->setObjectName(QLatin1String("unifiedLogChatRow"));
    m_chatRow->setStyleSheet(QStringLiteral("QWidget#unifiedLogChatRow { border-top: 1px solid %1; }")
                                  .arg(Style::kGridLine()));
    auto* chatRowLayout = new QHBoxLayout(m_chatRow);
    chatRowLayout->setContentsMargins(kEntryRowHPadding, 6, kEntryRowHPadding, 6);
    chatRowLayout->setSpacing(6);

    // Away/Zurück presence toggle -- protocol-level "/AWAY", "/BACK"
    // (On4kstClient::sendAway()/sendBack(), built 2026-09-09 but never
    // wired to any UI control until now). Checkable QPushButton, no
    // per-widget stylesheet: Style::appStyleSheet() already gives
    // QPushButton:checked its own highlighted look globally (the same
    // rule any other checkable control in this codebase relies on) --
    // the label itself flips between the two commands' names so the
    // button always reads as "what clicking it does next", not "what
    // state it's in".
    m_awayToggleButton = new QPushButton(QStringLiteral("Away"), m_chatRow);
    m_awayToggleButton->setObjectName(QLatin1String(kAwayToggleButtonObjectName));
    m_awayToggleButton->setCheckable(true);
    m_awayToggleButton->setToolTip(QStringLiteral("Als abwesend/zurück im ON4KST-Chat melden"));
    connect(m_awayToggleButton, &QPushButton::toggled, this, [this](bool checked) {
        m_awayToggleButton->setText(checked ? QStringLiteral("Zurück") : QStringLiteral("Away"));
        emit awayStateChanged(checked);
    });
    chatRowLayout->addWidget(m_awayToggleButton);

    m_chatCqButton = new QPushButton(QStringLiteral("CQ"), m_chatRow);
    m_chatCqButton->setObjectName(QLatin1String(kChatCqButtonObjectName));
    m_chatCqButton->setToolTip(QStringLiteral(
        "CQ-Text mit eigenem Rufzeichen einsetzen -- danach Enter zum Senden"));
    connect(m_chatCqButton, &QPushButton::clicked, this, &UnifiedLogWidget::cqDraftRequested);
    chatRowLayout->addWidget(m_chatCqButton);

    m_chatInputEdit = new QLineEdit(m_chatRow);
    m_chatInputEdit->setObjectName(QLatin1String(kChatInputObjectName));
    m_chatInputEdit->setPlaceholderText(QStringLiteral("Chat-Nachricht an ON4KST ..."));
    m_chatInputEdit->setFont(Style::monoFont(m_chatInputEdit->font(), Style::kFontBody));
    chatRowLayout->addWidget(m_chatInputEdit, 1);

    m_chatSendButton = new QPushButton(QStringLiteral("Senden"), m_chatRow);
    m_chatSendButton->setObjectName(QLatin1String(kChatSendButtonObjectName));
    chatRowLayout->addWidget(m_chatSendButton);

    auto sendChatInput = [this]() {
        const QString text = m_chatInputEdit->text().trimmed();
        if (text.isEmpty()) {
            return;
        }
        emit chatMessageSendRequested(text);
        m_chatInputEdit->clear();
    };
    connect(m_chatInputEdit, &QLineEdit::returnPressed, this, sendChatInput);
    connect(m_chatSendButton, &QPushButton::clicked, this, sendChatInput);

    m_mainLayout = new QVBoxLayout(this);
    m_mainLayout->setContentsMargins(0, 0, 0, 0);
    m_mainLayout->setSpacing(0);
    // setEntryRowPosition() does the actual addWidget() calls (Top's
    // order matches this class's original, unchanged construction
    // order) -- one place owns the ordering instead of duplicating it
    // here and in that method.
    setEntryRowPosition(m_entryRowPosition);

    updateStatusLine();
    m_callsignEdit->setFocus();
}

QWidget* UnifiedLogWidget::buildFieldCell(QWidget* parent, QWidget* valueWidget, int width, int height,
                                           Qt::Alignment align)
{
    // No label above the value any more, no box around it -- just the
    // value widget itself at a fixed width, exactly like one of
    // m_feedTable's own plain cells (see flatFieldStyle()'s own
    // comment). Still returns a thin wrapping QWidget rather than
    // adding `valueWidget` straight into the caller's layout: a fixed-
    // width host keeps `valueWidget` from stretching past its column's
    // share when several sub-fields share one column group (see
    // rebuildExchangeCell()), which a bare addWidget(valueWidget, 0)
    // cannot express as cleanly.
    //
    // `height` is always m_feedTable's own row height (see
    // rebuildEntryRowLayout()'s own comment on why every entry-row cell
    // is pinned to it) -- set on BOTH `cell` and `valueWidget` itself:
    // QLineEdit's default vertical size policy is Fixed, so merely
    // giving the (taller) `cell`/host container the right height would
    // leave the QLineEdit sitting at its own shorter natural height,
    // top-aligned inside it, which is exactly the uneven-row-height
    // look this was meant to fix in the first place.
    auto* cell = new QWidget(parent);
    auto* h = new QHBoxLayout(cell);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);

    valueWidget->setParent(cell);
    valueWidget->setFixedHeight(height);
    if (auto* valueLabel = qobject_cast<QLabel*>(valueWidget)) {
        valueLabel->setAlignment(align | Qt::AlignVCenter);
    }
    h->addWidget(valueWidget);

    cell->setFixedSize(width, height);
    return cell;
}

// Siehe die Erklaerung an der Deklaration: einen offenen Zelleneditor
// beim Beenden nicht mehr committen lassen. Die Tabelle vom Modell zu
// trennen schliesst jeden Editor, ohne ihn abzuschicken.
UnifiedLogWidget::~UnifiedLogWidget()
{
    closeCellEditors();
}

void UnifiedLogWidget::closeCellEditors()
{
    // reset() räumt die offenen Zelleneditoren der Ansicht weg, ohne sie
    // vorher abzuschicken -- genau das Gegenteil dessen, was ein
    // Fokusverlust tut.
    if (m_feedTable) {
        m_feedTable->reset();
    }
}

void UnifiedLogWidget::configureFeedColumns()
{
    m_columnWidths.resize(ColCount);
    for (int col = 0; col < ColCount; ++col) {
        m_columnWidths[col] = kColumnWidths[col];
        m_feedTable->setColumnWidth(col, kColumnWidths[col]);
        m_feedTable->horizontalHeader()->setSectionResizeMode(col, QHeaderView::Fixed);
    }
}

int UnifiedLogWidget::columnWidthFor(int col) const
{
    // Die Breite, die die TABELLE wirklich hat -- nicht die, die
    // fitColumnsToViewport() zuletzt ausgerechnet hat. Beides sollte
    // dasselbe sein, war es aber nicht überall: auf dem CI-Mac (Qt
    // 6.8.3) saß das Rufzeichenfeld der Eingabezeile in der Ansicht
    // DXLog-Vollspalten 6 px links von seiner Spalte, lokal (Qt 6.11.1)
    // stimmte es. Eine zweite Rechnung neben der Wahrheit driftet
    // irgendwann -- also gar nicht erst zwei Rechnungen führen.
    // m_columnWidths bleibt als Rückfall, solange die Tabelle ihre
    // Breiten noch nicht hat (Spalte versteckt, oder vor dem ersten
    // Layout: columnWidth() gibt dann 0 zurück).
    const int echt = m_feedTable ? m_feedTable->columnWidth(col) : 0;
    if (echt > 0) {
        return echt;
    }
    return m_columnWidths.value(col, kColumnWidths[col]);
}

bool UnifiedLogWidget::fitColumnsToViewport()
{
    // See kMinColumnWidths' own comment. The viewport is a placeholder
    // (a few px) until the widget has been laid out for real -- keep
    // the natural widths then, the first real resize refits.
    const int viewportWidth = m_feedTable->viewport()->width();
    if (viewportWidth < 200) {
        return false;
    }
    if (bildAktiv()) {
        return passeBildSpaltenAn();
    }
    const int available = viewportWidth - kColumnWidths[ColStatus];

    // Which columns give way (see kGiveWayOrder): none while the floors
    // fit, then one more at a time. Recomputed from scratch on every
    // fit, so a panel dragged wide again gets them back.
    QVector<int> hiddenByFit;
    const auto shown = [&](int col) { return columnWantedByViewMode(col) && !hiddenByFit.contains(col); };
    const auto floorSum = [&] {
        int sum = 0;
        for (int col = 0; col < ColCount; ++col) {
            if (col != ColStatus && shown(col)) {
                sum += kMinColumnWidths[col];
            }
        }
        return sum;
    };
    const int anzahl = m_blockModus ? int(std::size(kGiveWayOrderBlock)) : int(std::size(kGiveWayOrder));
    for (int i = 0; i < anzahl; ++i) {
        const int giveWay = m_blockModus ? kGiveWayOrderBlock[i] : kGiveWayOrder[i];
        if (floorSum() <= available) {
            break;
        }
        if (columnWantedByViewMode(giveWay)) {
            hiddenByFit.append(giveWay);
        }
    }
    bool changed = false;
    if (hiddenByFit != m_columnsHiddenByFit) {
        m_columnsHiddenByFit = hiddenByFit;
        changed = true;
    }
    for (int col = 0; col < ColCount; ++col) {
        m_feedTable->setColumnHidden(col, !shown(col));
    }

    int naturalWidth = 0;
    for (int col = 0; col < ColCount; ++col) {
        if (col != ColStatus && shown(col)) {
            naturalWidth += kColumnWidths[col];
        }
    }
    double factor = 1.0;
    if (naturalWidth > 0 && available > 0 && naturalWidth > available) {
        factor = qMax(kMinColumnScale, static_cast<double>(available) / static_cast<double>(naturalWidth));
    } else if (m_blockModus && naturalWidth > 0 && available > naturalWidth) {
        // Die Eingabe haengt hier nicht an den Spalten -- sie duerfen
        // eine breite Flaeche fuellen.
        factor = qMin(kMaxColumnScale, static_cast<double>(available) / static_cast<double>(naturalWidth));
    }
    QVector<int> widths(ColCount);
    int fitted = 0;
    for (int col = 0; col < ColCount; ++col) {
        widths[col] = kColumnWidths[col];
        if (col != ColStatus && shown(col)) {
            // Beim Dehnen abrunden: aufgerundet laegen ein paar Pixel
            // ueber, und der Rollbalken kaeme zurueck.
            widths[col] = qMax(kMinColumnWidths[col],
                               factor > 1.0 ? int(kColumnWidths[col] * factor) : qRound(kColumnWidths[col] * factor));
            fitted += widths[col];
        }
    }
    // The per-column floors can leave a few px of overhang -- take them
    // off the columns with the most room above their floor, one px at
    // a time, so the grid really ends inside the viewport (a 2px
    // overhang would still bring the scrollbar back).
    while (factor < 1.0 && fitted > available) {
        int best = -1;
        int bestSlack = 0;
        for (int col = 0; col < ColCount; ++col) {
            if (col == ColStatus || m_feedTable->isColumnHidden(col)) {
                continue;
            }
            const int slack = widths[col] - kMinColumnWidths[col];
            if (slack > bestSlack) {
                bestSlack = slack;
                best = col;
            }
        }
        if (best < 0) {
            break;
        }
        --widths[best];
        --fitted;
    }
    for (int col = 0; col < ColCount; ++col) {
        if (m_columnWidths.value(col) != widths[col]) {
            m_columnWidths[col] = widths[col];
            m_feedTable->setColumnWidth(col, widths[col]);
            changed = true;
        }
    }
    return changed;
}

bool UnifiedLogWidget::columnWantedByViewMode(int col) const
{
    // The view mode's own column set (see setViewMode()): the split
    // QSO#/Band/Sent/Nr. columns only in DXLog-Vollspalten, the
    // composed sent exchange only in Compact, the composed received
    // exchange never (it is always shown split).
    const bool dxLog = (m_viewMode == ContestSettings::LogViewMode::DxLogFullColumns);
    if (bildAktiv()) {
        // Genau die Spalten des Vorschlagsbilds.
        switch (col) {
        case ColSerial: return m_runningNumberVisible && m_bild.nr > 0;
        case ColBand: return mehrereBaenderImLog();
        case ColTime: return m_bild.utc > 0;
        case ColCall: return true;
        case ColRstSent:
        case ColRstRcvd: return m_bild.rstGes > 0;
        case ColSerialSent: return m_bild.ges > 0;
        case ColSerialGridRcvd: return true;
        case ColKm: return m_distanceColumnsWanted;
        case ColDeg: return m_distanceColumnsWanted && m_bild.grad > 0;
        case ColStatus: return true;
        default: return false;
        }
    }
    switch (col) {
    case ColSerial:
        // Die laufende Nummer steht in BEIDEN Ansichten: sie ist die
        // Orientierung im Log ("das wievielte QSO war das?"), keine
        // Feinheit der Vollspalten. Martin, 2026-09-28: "es ist keine
        // chronologische nmer vorhanden." Sie doppelt auch nichts mehr
        // -- siehe data(), wo ColSerial seit heute die Position in der
        // Zeitfolge trägt und nicht die gesendete Contest-Nummer.
        // Abschaltbar wie in DXLog.net, siehe
        // ContestSettings::logShowRunningNumber.
        return m_runningNumberVisible;
    case ColRstSent:
    case ColSerialSent:
        return dxLog;
    case ColBand:
        // In den Vollspalten immer, sonst nur, wenn der Contest
        // überhaupt mehrere Bänder hat -- siehe
        // setContestHasSeveralBands().
        return dxLog || m_bandColumnWanted;
    case ColExchSent:
        return !dxLog;
    case ColExchRcvd:
        return false;
    case ColKm:
    case ColDeg:
        // Kein Locator im Exchange, keine Entfernung und keine Peilung
        // -- siehe applyDistanceColumnsVisibility().
        return m_distanceColumnsWanted;
    default:
        return true;
    }
}

QVector<int> UnifiedLogWidget::exchangeFieldWidths() const
{
    // Weighted split of the received-exchange column group's own pixel
    // width, instead of a naive equal division across however many
    // sub-fields this contest declares (see rcvdGroupWidth()'s own
    // comment) -- a 6-character grid6 field genuinely needs more room
    // than a 2-3 digit RST/serial field, and dividing evenly left grid6
    // cramped right up against its own border regardless of how much
    // spare width rcvdGroupWidth() actually had. Operator, 2026-09-11,
    // on exactly that: "der raster schneidet fast die buchstaben ab".
    // Each type gets a sane minimum (grid6 widest, matching its own
    // 6-character max length -- see setMaxLength(6) in
    // rebuildExchangeCell()), scaled up together if rcvdGroupWidth()
    // leaves room to spare, with the LAST field absorbing whatever
    // rounding remainder is left so the per-field widths still sum to
    // exactly rcvdGroupWidth() (the fixed width m_exchangeFieldsHost
    // itself is set to).
    const auto minFieldWidth = [](const QString& type) {
        if (type == QStringLiteral("grid6")) { return 74; }
        if (type == QStringLiteral("rst")) { return 46; }
        return 50; // "int" (serial) and any other/future type
    };
    QVector<int> fieldWidths;
    if (m_exchangeFields.isEmpty()) {
        return fieldWidths;
    }
    int totalMinWidth = 0;
    for (const ContestDefinition::ExchangeField& field : m_exchangeFields) {
        totalMinWidth += minFieldWidth(field.type);
    }
    const double scale = totalMinWidth > 0
        ? qMax(1.0, static_cast<double>(rcvdGroupWidth()) / static_cast<double>(totalMinWidth))
        : 1.0;
    int runningWidth = 0;
    for (int i = 0; i < m_exchangeFields.size(); ++i) {
        const bool isLastField = (i == m_exchangeFields.size() - 1);
        const int width = isLastField
            ? qMax(36, rcvdGroupWidth() - runningWidth)
            : qMax(36, qRound(minFieldWidth(m_exchangeFields.at(i).type) * scale));
        fieldWidths.append(width);
        runningWidth += width;
    }
    return fieldWidths;
}

void UnifiedLogWidget::applyEntryRowWidths()
{
    // Re-pin every entry-row cell to the CURRENT (possibly fitted, see
    // fitColumnsToViewport()) column widths in place -- no widget is
    // recreated, so a resize mid-entry never loses the operator's
    // typing, focus or caret.
    if (!m_entryRowLayoutBuilt || m_blockModus) {
        return;
    }
    const int rowHeight = m_feedTable->verticalHeader()->defaultSectionSize();
    const bool dxLog = (m_viewMode == ContestSettings::LogViewMode::DxLogFullColumns);
    // Die QSO-Nummer ist die einzige leere Zelle, die es hier noch
    // gibt: die Bandzelle trägt seit 2026-09-23 einen echten Wert und
    // steht in m_entryBandLabel (siehe rebuildEntryRowLayout()). Vorher
    // stand hier eine Prüfung auf genau zwei Platzhalter -- die traf
    // seitdem nie mehr zu, und damit folgte in den Vollspalten keine
    // der beiden Zellen mehr der angepassten Spaltenbreite: die
    // Eingabezeile verrutschte gegen die Tabelle, sobald das Panel
    // schmaler oder breiter wurde.
    // Die drei Zellen VOR dem Rufzeichen bekommen die ABSTÄNDE der
    // Spaltenpositionen, nicht die Spaltenbreiten. Das klingt nach
    // demselben, ist es aber nicht: Ränder, Gitterlinien und Rundungen
    // summieren sich, und auf dem CI-Mac (Qt 6.8.3) fing das
    // Rufzeichenfeld in den Vollspalten dadurch 6 px vor seiner Spalte
    // an, während es lokal (Qt 6.11.1) genau saß. Abstände zwischen
    // Positionen, die die Tabelle selbst meldet, stimmen dagegen per
    // Konstruktion -- und sie berücksichtigen eine versteckte Spalte
    // (Abstand 0) wie eine umsortierte Reihenfolge von allein.
    QHeaderView* kopf = m_feedTable->horizontalHeader();
    const int xSerial = kopf->sectionPosition(ColSerial);
    const int xBand = kopf->sectionPosition(ColBand);
    const int xTime = kopf->sectionPosition(ColTime);
    const int xCall = kopf->sectionPosition(ColCall);

    if (!m_entryRowBlanks.isEmpty()) {
        // Auch SICHTBAR schalten, nicht nur breit machen: die laufende
        // Nummer lässt sich abschalten und wieder einschalten (⚙ des
        // Logs). Beim Abschalten blieb die leere Zelle stehen und wurde
        // nur nicht mehr angepasst -- beim Wiedereinschalten fehlte sie
        // dann in der Eingabezeile, während die Tabelle ihre Spalte
        // längst wieder zeigte: Rufzeichenfeld bei 70, Spalte bei 185.
        // Von der Windows-CI im Rüttel-Prüfstand gefunden (2026-09-28).
        const bool nummerSichtbar = !m_feedTable->isColumnHidden(ColSerial);
        m_entryRowBlanks.at(0)->setVisible(nummerSichtbar);
        m_entryRowBlanks.at(0)->setFixedSize(nummerSichtbar ? std::max(0, xBand - xSerial) : 0, rowHeight);
    }
    if (m_entryBandLabel) {
        m_entryBandLabel->setFixedSize(std::max(0, xTime - xBand), rowHeight);
    }
    m_entryTimeLabel->setFixedSize(std::max(0, xCall - xTime), rowHeight);
    m_callsignEdit->setFixedSize(columnWidthFor(ColCall), rowHeight);
    const int sentWidth = dxLog ? (columnWidthFor(ColRstSent) + columnWidthFor(ColSerialSent))
                                : columnWidthFor(ColExchSent);
    m_sentExchangeLabel->setObjectName(QStringLiteral("sentExchangePreview"));
    m_sentExchangeLabel->setFixedSize(sentWidth, rowHeight);
    // The cells of columns that gave way (see kGiveWayOrder) go with
    // them, so the row keeps lining up with the table.
    m_sentExchangeLabel->setVisible(dxLog || !m_feedTable->isColumnHidden(ColExchSent));
    m_entryDegLabel->setVisible(!m_feedTable->isColumnHidden(ColDeg));
    m_exchangeFieldsHost->setFixedSize(rcvdGroupWidth(), rowHeight);
    const QVector<int> fieldWidths = exchangeFieldWidths();
    for (int i = 0; i < m_exchangeEdits.size() && i < fieldWidths.size(); ++i) {
        if (QWidget* cell = m_exchangeEdits.at(i)->parentWidget()) {
            cell->setFixedSize(fieldWidths.at(i), rowHeight);
        }
    }
    m_entryKmLabel->setFixedSize(columnWidthFor(ColKm), rowHeight);
    m_entryDegLabel->setFixedSize(columnWidthFor(ColDeg), rowHeight);
    syncEntryRowWidth();
    // Und noch einmal, sobald Qt das Layout gerechnet hat.
    //
    // Werden die Spalten schmaler, verschwindet die waagrechte
    // Bildlaufleiste -- und der Viewport wird um ihre Breite groesser.
    // Das merkt man an Ort und Stelle nicht: viewport()->width() traegt
    // den neuen Wert erst nach dem naechsten Layout-Durchlauf. Die
    // Zeile wird also auf Spalten gelegt, die sich gleich noch einmal
    // verschieben, und steht danach sieben bis acht Bildpunkte daneben.
    //
    // Gemessen am 2026-10-24 (test_vorgabe_ueberlappt_nicht::
    // dieEingabezeileStehtBeiJederBreiteInDerFlucht): ab einer
    // Panelbreite von 640 abwaerts „Feld bei 103, Spalte bei 110" --
    // und im zweiten Durchlauf stimmte es jedes Mal. Genau den holt
    // dieser Nachschlag.
    //
    // m_entryRowResyncQueued laesst nur EINEN offen: der Nachschlag
    // selbst plant keinen weiteren, sonst liefe das endlos weiter.
    if (!m_entryRowResyncQueued && m_entryRowResyncRunde < kMaxEntryRowResyncRunden) {
        m_entryRowResyncQueued = true;
        const int runde = m_entryRowResyncRunde + 1;
        QMetaObject::invokeMethod(
            this,
            [this, runde] {
                m_entryRowResyncQueued = false;
                if (!m_entryRowLayoutBuilt) {
                    return;
                }
                m_entryRowResyncRunde = runde;
                fitColumnsToViewport();
                applyEntryRowWidths();
                syncEntryRowWidth();
                m_entryRowResyncRunde = 0;
            },
            Qt::QueuedConnection);
    }

}

bool UnifiedLogWidget::mehrereBaenderImLog() const
{
    // Das Band steht oben in der Werkzeugzeile; eine eigene Spalte
    // braucht es erst, wenn im Log wirklich zwei Baender liegen.
    if (!m_logModel || m_logModel->rowCount() < 2) {
        return false;
    }
    const QString erstes = m_logModel->recordAt(0).band;
    for (int r = 1; r < m_logModel->rowCount(); ++r) {
        if (m_logModel->recordAt(r).band != erstes) {
            return true;
        }
    }
    return false;
}

bool UnifiedLogWidget::passeBildSpaltenAn()
{
    const int viewportWidth = m_feedTable->viewport()->width();
    const double mass = double(viewportWidth) / qMax(1, m_bild.vorlage);

    QFont rufSchrift = Style::monoFont(m_feedTable->font(), Style::kFontBody + 1, QFont::DemiBold);
    const QFontMetrics ruf(rufSchrift);
    const QFontMetrics text(m_feedTable->font());
    // 4 px Innenabstand je Seite aus dem Stil, dazu der Rand von Qt --
    // mit weniger stand "07:..." in der Spalte.
    const auto breiteFuer = [](const QFontMetrics& m, const char* muster) {
        return m.horizontalAdvance(QString::fromUtf8(muster)) + 16;
    };

    QVector<int> soll(ColCount, 0);
    QVector<int> mindest(ColCount, 0);
    soll[ColSerial] = m_bild.nr;
    soll[ColBand] = 52;
    soll[ColTime] = m_bild.utc;
    soll[ColCall] = m_bild.ruf;
    soll[ColRstSent] = m_bild.rstGes;
    soll[ColSerialSent] = m_bild.ges;
    soll[ColRstRcvd] = m_bild.rstGes;
    soll[ColSerialGridRcvd] = m_bild.empf + m_bild.locator;
    soll[ColKm] = m_bild.km;
    soll[ColDeg] = m_bild.grad;
    mindest[ColSerial] = breiteFuer(text, "000");
    mindest[ColBand] = breiteFuer(text, "2m");
    mindest[ColTime] = breiteFuer(text, "00:00");
    mindest[ColCall] = breiteFuer(ruf, "OE5ABC/P");
    mindest[ColRstSent] = breiteFuer(text, "599");
    mindest[ColSerialSent] = breiteFuer(text, "000");
    mindest[ColRstRcvd] = breiteFuer(text, "599");
    mindest[ColSerialGridRcvd] = breiteFuer(text, "000 JN88DD") + 6;
    mindest[ColKm] = breiteFuer(text, "000");
    mindest[ColDeg] = breiteFuer(text, "000°");
    // Auch die Ueberschriften muessen ganz dastehen.
    const QFontMetrics ueberschrift(m_feedTable->horizontalHeader()->font());
    mindest[ColCall] = qMax(mindest[ColCall], ueberschrift.horizontalAdvance(QStringLiteral("RUFZEICHEN")) + 16);
    if (m_bild.empf > 0) {
        mindest[ColSerialGridRcvd] =
            qMax(mindest[ColSerialGridRcvd],
                 qMax(text.horizontalAdvance(QStringLiteral("0000")) + 8, int(m_bild.empf * mass))
                     + ueberschrift.horizontalAdvance(QStringLiteral("LOCATOR")) + 20);
    }

    QVector<int> versteckt;
    const auto sichtbar = [&](int col) {
        return col != ColStatus && columnWantedByViewMode(col) && !versteckt.contains(col);
    };
    const auto breite = [&](int col) { return qMax(mindest[col], int(soll[col] * mass)); };
    const auto summe = [&] {
        int s = 0;
        for (int col = 0; col < ColCount; ++col) {
            if (sichtbar(col)) {
                s += breite(col);
            }
        }
        return s;
    };
    // Wird es eng, gehen zuerst der eigene Austausch und das Band --
    // beides steht anderswo gross da.
    for (const int geht : {ColSerialSent, ColRstSent, ColBand, ColRstRcvd, ColDeg, ColSerial}) {
        if (summe() <= viewportWidth) {
            break;
        }
        if (columnWantedByViewMode(geht)) {
            versteckt.append(geht);
        }
    }

    bool geaendert = false;
    if (versteckt != m_columnsHiddenByFit) {
        m_columnsHiddenByFit = versteckt;
        geaendert = true;
    }
    int belegt = summe();
    QVector<int> breiten(ColCount, 0);
    for (int col = 0; col < ColCount; ++col) {
        if (sichtbar(col)) {
            breiten[col] = breite(col);
        }
    }
    // Die Mindestbreiten koennen ein paar Punkte ueberstehen.
    while (belegt > viewportWidth) {
        int beste = -1;
        int luft = 0;
        for (int col = 0; col < ColCount; ++col) {
            if (sichtbar(col) && breiten[col] - mindest[col] > luft) {
                luft = breiten[col] - mindest[col];
                beste = col;
            }
        }
        if (beste < 0) {
            break;
        }
        --breiten[beste];
        --belegt;
    }
    // Die letzte, unbeschriftete Spalte nimmt den Rest (dort stehen
    // DUPE und UNGUELTIG).
    breiten[ColStatus] = qMax(0, viewportWidth - belegt);

    for (int col = 0; col < ColCount; ++col) {
        const bool weg = col == ColStatus ? false : !sichtbar(col);
        m_feedTable->setColumnHidden(col, weg);
        if (!weg && (m_columnWidths.value(col) != breiten[col] || m_feedTable->columnWidth(col) != breiten[col])) {
            m_columnWidths[col] = breiten[col];
            m_feedTable->setColumnWidth(col, breiten[col]);
            geaendert = true;
        }
    }

    // "EMPF" links, "LOCATOR" ab der Teilung.
    const int teilung = m_bild.empf > 0 ? qMax(text.horizontalAdvance(QStringLiteral("0000")) + 8,
                                              int(m_bild.empf * mass))
                                        : 0;
    m_feedTable->setProperty("cpEmpfBreite", teilung);
    const QFontMetrics kopf(m_feedTable->horizontalHeader()->font());
    QString empf = QStringLiteral("EMPF");
    while (kopf.horizontalAdvance(empf) < teilung) {
        empf += QChar(0x2009);
    }
    empf += QStringLiteral("LOCATOR");
    if (kopf.horizontalAdvance(empf) + 12 > breiten[ColSerialGridRcvd]) {
        empf = QStringLiteral("EMPF");
    }
    m_feedModel->setEmpfKopf(empf);
    m_feedTable->viewport()->update();
    return geaendert;
}

void UnifiedLogWidget::stelleBildTabelle()
{
    const bool an = bildAktiv();
    QHeaderView* kopf = m_feedTable->horizontalHeader();
    m_feedModel->setBildModus(an);
    if (an) {
        if (m_zeilenHoeheVorher == 0) {
            m_zeilenHoeheVorher = m_feedTable->verticalHeader()->defaultSectionSize();
            m_gitterVorher = m_feedTable->showGrid();
        }
        m_feedTable->setShowGrid(false);
        // Im Bild steht keine Bildlaufleiste; Rad, Trackpad und Tasten
        // rollen wie immer.
        m_feedTable->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_feedTable->verticalHeader()->setDefaultSectionSize(28);
        m_feedTable->verticalHeader()->setMinimumSectionSize(28);
        kopf->setMinimumSectionSize(1);
        kopf->setHighlightSections(false);
        kopf->setFont(Style::capsFont(kopf->font()));
        kopf->setFixedHeight(24);
        kopf->setStyleSheet(
            QStringLiteral("QHeaderView { background: transparent; border: none; }"
                           " QHeaderView::section { background: transparent; border: none;"
                           " border-bottom: 1px solid %1; color: %2; padding: 0 6px; }")
                .arg(Style::kInsetBorder(), Style::kTextScale()));
        m_feedTable->setStyleSheet(
            QStringLiteral("QTableView { border: none; }"
                           " QTableView::item { padding: 0 4px; border-bottom: 1px solid %1; }")
                .arg(Style::kBorderSubtle()));
    } else {
        if (m_zeilenHoeheVorher > 0) {
            m_feedTable->setShowGrid(m_gitterVorher);
            m_feedTable->verticalHeader()->setMinimumSectionSize(-1);
            m_feedTable->verticalHeader()->setDefaultSectionSize(m_zeilenHoeheVorher);
            m_zeilenHoeheVorher = 0;
        }
        m_feedTable->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        kopf->setStyleSheet(QString());
        kopf->setMinimumHeight(0);
        kopf->setMaximumHeight(QWIDGETSIZE_MAX);
        kopf->setFont(QFont());
        m_feedTable->setStyleSheet(QString());
        m_feedTable->setProperty("cpEmpfBreite", QVariant());
    }
    passeZeilenRestAn();
}

void UnifiedLogWidget::passeZeilenRestAn()
{
    if (!m_zeilenRest) {
        return;
    }
    if (!bildAktiv()) {
        m_zeilenRest->setFixedHeight(0);
        return;
    }
    const int zeile = m_feedTable->verticalHeader()->defaultSectionSize();
    const int kopf = m_feedTable->horizontalHeader()->height() + 2 * m_feedTable->frameWidth();
    // Tabelle und Rest zusammen sind der Platz, den das Layout vergibt.
    const int platz = m_feedTable->height() + m_zeilenRest->height() - kopf;
    const int rest = zeile > 0 && platz > zeile ? platz % zeile : 0;
    if (rest != m_zeilenRest->height()) {
        m_zeilenRest->setFixedHeight(rest);
        zurNeuestenZeile();
    }
}

void UnifiedLogWidget::stelleBlockStil()
{
    if (!m_block) {
        return;
    }
    // Blatt 1 und 2: dunklerer Streifen mit feiner Messinglinie; Blatt 3
    // hat seinen eigenen Kasten drumherum.
    QString regel = QStringLiteral("border-top: 2px solid %1;").arg(Style::kAmberBorder());
    if (bildAktiv()) {
        regel = m_bild.danebenMitTasten
            ? QStringLiteral("background: transparent; border: none;")
            : QStringLiteral("background: %1; border-top: 1px solid %2;")
                  .arg(Style::kStatusBarBg(), Style::kAmberBorder());
    }
    m_block->setStyleSheet(QStringLiteral("QWidget#%1 { %2 }").arg(QLatin1String(kEingabeBlockObjectName), regel));
    if (m_sentExchangeLabel) {
        // Mit Rahmen rueckte QLabel den Text sonst noch einmal ein.
        m_sentExchangeLabel->setIndent(m_blockModus && bildAktiv() ? 0 : -1);
    }
    if (m_blockModus && m_sentExchangeLabel) {
        // Im Bild steht "Gesendet" in einem Kasten wie die Felder.
        m_sentExchangeLabel->setStyleSheet(
            bildAktiv() ? QStringLiteral("QLabel { background: %1; border: 1px solid %2; border-radius: 5px;"
                                         " padding: 0 6px; color: %3; }")
                              .arg(Style::kInsetBg(), Style::kInsetBorder(), Style::kTextSecondary())
                        : QStringLiteral("color: %1; background: transparent;").arg(Style::kAmberText()));
    }
}

void UnifiedLogWidget::setzeBlockbild(const Blockbild& bild)
{
    m_bild = bild;
    if (!m_blockModus) {
        return;
    }
    stelleBlockStil();
    stelleBildTabelle();
    const bool dxLog = (m_viewMode == ContestSettings::LogViewMode::DxLogFullColumns);
    if (bildAktiv()) {
        applyColumnOrder({ColSerial, ColBand, ColTime, ColCall, ColRstSent, ColSerialSent, ColRstRcvd,
                          ColSerialGridRcvd, ColKm, ColDeg, ColStatus, ColExchSent, ColExchRcvd});
    } else if (!dxLog) {
        applyColumnOrder({ColSerial, ColBand, ColTime, ColCall, ColExchSent, ColRstRcvd, ColSerialGridRcvd,
                          ColKm, ColDeg, ColStatus, ColRstSent, ColSerialSent, ColExchRcvd});
    }
    m_columnWidths.fill(0, ColCount);
    baueBlockTausch(exchangeReceived());
    zeigeGesendet();
    fuelleInfoZeile();
    updateStatusPill(m_dupe);
    updateStatusLine();
    fitColumnsToViewport();
    syncStatusColumnWidth();
    ordneBlock();
}

void UnifiedLogWidget::setzePunkte(const std::optional<int>& punkte)
{
    m_punkte = punkte;
    if (m_blockPunkte) {
        m_blockPunkte->setText(punkte ? QStringLiteral("%1 Punkte").arg(*punkte) : QString());
        m_blockPunkte->setVisible(bildAktiv() && punkte.has_value() && !m_dupe && !m_bild.danebenMitTasten);
    }
}

void UnifiedLogWidget::setzeDupeKurz(const QString& kurz)
{
    if (m_dupeKurz == kurz) {
        return;
    }
    m_dupeKurz = kurz;
    if (m_blockModus) {
        updateStatusPill(m_dupe);
    }
}

QString UnifiedLogWidget::tastenName(const QString& makro)
{
    const QString text = makro.trimmed();
    if (text.isEmpty()) {
        return QString();
    }
    if (text.contains(QStringLiteral("CQ"), Qt::CaseInsensitive)) {
        return QStringLiteral("CQ");
    }
    const bool ruf = text.contains(QStringLiteral("{call}"));
    const bool austausch = text.contains(QStringLiteral("{exchange}"));
    if (ruf && austausch) {
        return QStringLiteral("Ruf+Nr");
    }
    if (austausch) {
        return QStringLiteral("Nummer");
    }
    if (ruf) {
        return QStringLiteral("Ruf");
    }
    if (text.contains(QStringLiteral("TU"), Qt::CaseInsensitive)) {
        return QStringLiteral("TU");
    }
    return text.left(6);
}

void UnifiedLogWidget::setzeTastenTexte(const QStringList& makros)
{
    m_makroTexte = makros;
    for (int i = 0; i < 3; ++i) {
        auto* knopf = static_cast<QPushButton*>(m_makroKnoepfe[i]);
        if (!knopf) {
            continue;
        }
        const QString makro = makros.value(i);
        knopf->setText(QStringLiteral("F%1 %2").arg(i + 1).arg(tastenName(makro)).trimmed());
        knopf->setToolTip(QStringLiteral("Nur in CW: sendet „%1“ über das Funkgerät").arg(makro));
    }
}

QWidget* UnifiedLogWidget::gibBlockHer()
{
    if (!m_block) {
        return nullptr;
    }
    m_blockVerliehen = true;
    m_mainLayout->removeWidget(m_block);
    return m_block;
}

void UnifiedLogWidget::nimmBlockZurueck()
{
    if (!m_blockVerliehen) {
        return;
    }
    m_blockVerliehen = false;
    m_block->setParent(this);
    setEntryRowPosition(m_entryRowPosition);
    m_block->setVisible(m_blockModus);
}

// "59 001 JN67VV" -> "59 001": der eigene Locator ist immer derselbe
// und steht in der Statuszeile; ganz bleibt der Text als Hinweis.
void UnifiedLogWidget::zeigeGesendet()
{
    QString text = m_gesendetVoll.isEmpty() ? Style::unknownDash() : m_gesendetVoll;
    if (bildAktiv()) {
        const int letzte = text.lastIndexOf(QLatin1Char(' '));
        if (letzte > 0 && looksLikeGrid(text.mid(letzte + 1))) {
            text = text.left(letzte);
        }
        m_sentExchangeLabel->setToolTip(m_gesendetVoll);
    } else {
        m_sentExchangeLabel->setToolTip(QString());
    }
    m_sentExchangeLabel->setText(text);
    if (bildAktiv()) {
        passeGesendetSchriftAn();
    }
}

void UnifiedLogWidget::passeGesendetSchriftAn()
{
    const int breite = m_sentExchangeLabel->maximumWidth();
    if (breite >= QWIDGETSIZE_MAX) {
        return;
    }
    // Rand und Innenabstand des Kastens (stelleBlockStil()): 14 px.
    int punkt = 18;
    QFont schrift = Style::monoFont(m_sentExchangeLabel->font(), punkt);
    while (punkt > Style::kFontSmall
           && QFontMetrics(schrift).horizontalAdvance(m_sentExchangeLabel->text()) + 16 > breite) {
        schrift = Style::monoFont(m_sentExchangeLabel->font(), --punkt);
    }
    m_sentExchangeLabel->setFont(schrift);
}

void UnifiedLogWidget::fuelleInfoZeile()
{
    if (!m_blockModus || !m_block) {
        return;
    }
    // Alles aus dem alten Aufbau nehmen; die Teile selbst bleiben.
    const std::function<void(QLayout*)> leere = [&leere](QLayout* layout) {
        while (QLayoutItem* item = layout->takeAt(0)) {
            if (QLayout* kind = item->layout()) {
                leere(kind);
            }
            delete item;
        }
    };
    leere(m_blockInfo);

    const bool bild = bildAktiv();
    const bool daneben = bild && m_bild.danebenMitTasten;

    QFont wertSchrift = daneben ? Style::monoFont(font(), 20, QFont::Bold)
                                : Style::monoFont(font(), bild ? Style::kFontBody + 1 : Style::kFontSub);
    for (QLabel* wert : {m_entryKmLabel, m_entryDegLabel, m_blockKm, m_blockGrad}) {
        wert->setFont(wertSchrift);
        wert->setStyleSheet(QStringLiteral("color: %1; background: transparent;")
                                .arg(daneben || wert == m_entryKmLabel || wert == m_entryDegLabel
                                         ? Style::kTextPrimary()
                                         : Style::kTextScale()));
    }
    m_blockKm->setText(daneben ? QString::fromUtf8("km ·") : bild ? QStringLiteral("km") : QString::fromUtf8("km  ·"));
    m_aehnlichLabel->setAlignment((bild && !daneben ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);

    const auto werte = [this, bild](QHBoxLayout* h) {
        h->setSpacing(bild ? 0 : 8);
        h->addWidget(m_statusPillLabel, 0, Qt::AlignVCenter);
        if (bild) {
            h->addSpacing(12);
        }
        h->addWidget(m_entryKmLabel);
        if (bild) {
            h->addSpacing(5);
        }
        h->addWidget(m_blockKm);
        h->addSpacing(bild ? 14 : 0);
        h->addWidget(m_entryDegLabel);
        h->addWidget(m_blockGrad);
    };

    if (daneben) {
        // Zwei Zeilen neben den Feldern, rechts die Tasten.
        auto* quer = new QHBoxLayout;
        quer->setSpacing(8);
        auto* links = new QVBoxLayout;
        links->setSpacing(6);
        auto* oben = new QHBoxLayout;
        werte(oben);
        oben->addStretch(1);
        links->addLayout(oben);
        links->addWidget(m_aehnlichLabel);
        quer->addLayout(links, 1);
        for (QWidget* knopf : m_makroKnoepfe) {
            quer->addWidget(knopf, 0, Qt::AlignVCenter);
        }
        quer->addWidget(m_loggenKnopf, 0, Qt::AlignVCenter);
        m_blockInfo->addLayout(quer, 1);
    } else {
        werte(m_blockInfo);
        m_blockInfo->addSpacing(bild ? 14 : 8);
        m_blockInfo->addWidget(m_blockPunkte);
        m_blockInfo->addSpacing(8);
        m_blockInfo->addWidget(m_aehnlichLabel, 1);
        m_blockInfo->addWidget(m_loggenKnopf);
    }
    for (QWidget* knopf : m_makroKnoepfe) {
        knopf->setVisible(daneben);
    }
    m_loggenKnopf->setStyleSheet(
        daneben ? QStringLiteral("QPushButton { border: 1px solid %1; color: %2; background: %3;"
                                 " border-radius: 5px; padding: 4px 12px; }")
                      .arg(Style::kAmberBorder(), Style::kAmberText(), Style::kAmberBg())
                : QString());
    setzePunkte(m_punkte);
    zeigeAehnliche();
}

void UnifiedLogWidget::syncStatusColumnWidth()
{
    if (bildAktiv()) {
        return; // die Restspalte setzt passeBildSpaltenAn()
    }
    // See kStatusColumnMaxWidth's own comment -- ColStatus fills a panel
    // wider than the rest of the fixed grid needs, but only up to that
    // cap; a still-wider panel just leaves a bounded, honest margin past
    // it (matching every other column's own fixed-width philosophy)
    // rather than growing one column without limit.
    // So schmal wie ihr Schild -- gemessen, nicht geschätzt. Martin,
    // 2026-09-29: "bitte viel schmäler machen, ich benötige platz!!!"
    // Die Spalte trägt nur kurze Schilder (UNGÜLTIG, DUPE, KST, CLU),
    // und wie breit die wirklich sind, weiß allein die Schrift, in der
    // PillDelegate sie zeichnet: dieselbe Schriftgröße, derselbe
    // Innenabstand (+16) und dieselben 6 px Einzug links wie dort.
    // Vorher wuchs sie bis 110 px in jede freie Lücke und las sich auf
    // fast jeder Zeile als breiter leerer Block.
    QFont pillenSchrift = m_feedTable->font();
    pillenSchrift.setPixelSize(Style::kFontCaption);
    pillenSchrift.setWeight(QFont::DemiBold);
    const QFontMetrics pillenMasse(pillenSchrift);
    int schildBreite = 0;
    for (const QString& schild : {QStringLiteral("UNGÜLTIG"), QStringLiteral("DUPE"),
                                   QStringLiteral("KST"), QStringLiteral("CLU")}) {
        schildBreite = std::max(schildBreite, pillenMasse.horizontalAdvance(schild) + 16);
    }
    const int statusBreite = schildBreite + 6 + 6; // Einzug links, etwas Luft rechts
    m_feedTable->setColumnWidth(ColStatus, statusBreite);

    // Der frei gewordene Platz bleibt Rand. Erst hatte ich ihn an die
    // Rufzeichenspalte gegeben -- die wuchs damit auf 205 px, und das
    // ist genau das Gegenteil von dem, was Martin wollte ("ich
    // benötige platz!!!"): ein breiter Block, nur woanders. Keine
    // Spalte dehnt sich mehr.
}

void UnifiedLogWidget::setLogModel(LogTableModel* model)
{
    // Own connections to `model`, independent of m_feedModel's own (see
    // UnifiedLogWidget.h's m_logModel doc comment) -- multiple listeners
    // on the same QAbstractItemModel signals is ordinary Qt, not a
    // conflict with m_feedModel::setLogModel()'s identical connect()
    // calls just below.
    if (m_logModel) {
        disconnect(m_logModel, nullptr, this, nullptr);
    }
    m_logModel = model;
    if (m_logModel) {
        connect(m_logModel, &QAbstractItemModel::modelReset, this, &UnifiedLogWidget::updateStatusLine);
        // A history-row hand-correction (see historyCallsignEditRequested/
        // historyExchangeRcvdEditRequested) patches LogTableModel in
        // place rather than resetting it -- catches the case where the
        // operator corrects the LAST row's own callsign/time.
        connect(m_logModel, &QAbstractItemModel::dataChanged, this, &UnifiedLogWidget::updateStatusLine);
    }
    m_feedModel->setLogModel(model);
    updateStatusLine();
}

void UnifiedLogWidget::setExchangeFields(const QVector<ContestDefinition::ExchangeField>& fields)
{
    // Preserve values for keys that survive the rebuild unchanged --
    // same "never silently discard what the operator already typed"
    // posture EntryBarWidget::setExchangeFields established.
    const QMap<QString, QString> previousValues = exchangeReceived();
    m_exchangeFields = fields;
    rebuildExchangeCell(previousValues);
    applyDistanceColumnsVisibility();
}

// Kilometer und Grad stehen und fallen mit dem Locator: tauscht der
// Contest keinen (auf Kurzwelle tut das keiner), bleiben beide Spalten
// für immer leer und nehmen nur Platz weg. Sie hängen an der
// Definition, nicht an der Ansicht -- deshalb hier und nicht in
// setViewMode().
void UnifiedLogWidget::applyDistanceColumnsVisibility()
{
    bool hasGrid = false;
    for (const ContestDefinition::ExchangeField& field : m_exchangeFields) {
        if (field.type.compare(QStringLiteral("grid6"), Qt::CaseInsensitive) == 0
            || field.type.compare(QStringLiteral("grid"), Qt::CaseInsensitive) == 0
            || field.key.compare(QStringLiteral("grid"), Qt::CaseInsensitive) == 0) {
            hasGrid = true;
            break;
        }
    }
    if (m_distanceColumnsWanted == hasGrid) {
        return;
    }
    m_distanceColumnsWanted = hasGrid;
    // Beides: hier sofort, damit es auch gilt, wenn die Tabelle noch
    // keine echte Breite hat (fitColumnsToViewport() steigt dann früh
    // aus), und dann der Anpasser, der die Breiten neu verteilt. Die
    // Regel steht zusätzlich in columnWantedByViewMode(), sonst holte
    // der nächste Anpasser die Spalten wieder zurück.
    m_feedTable->setColumnHidden(ColKm, !hasGrid);
    m_feedTable->setColumnHidden(ColDeg, !hasGrid);
    fitColumnsToViewport();
}

// Auf einem Einbandcontest sagt eine Bandspalte nichts und nimmt nur
// Platz weg; auf Kurzwelle stehen QSOs von acht Bändern untereinander
// und ohne sie weiß niemand, welches QSO auf welchem Band liegt. Bis
// 2026-09-23 gab es die Spalte nur in den DXLog-Vollspalten -- in der
// voreingestellten Ansicht also nie.
void UnifiedLogWidget::setCurrentBand(const QString& band)
{
    if (m_currentBand == band) {
        return;
    }
    m_currentBand = band;
    if (m_entryBandLabel) {
        m_entryBandLabel->setText(band.isEmpty() ? Style::unknownDash() : band);
    }
}

void UnifiedLogWidget::setContestBandCount(int bandCount)
{
    // Ab vier Bändern trägt die Bandzelle ihre Farbe (siehe
    // bandTint()); darunter bleibt sie im normalen Textton.
    m_feedModel->setBandTintEnabled(bandCount > 3);

    const bool several = bandCount > 1;
    if (m_bandColumnWanted == several) {
        return;
    }
    m_bandColumnWanted = several;
    // Die Eingabezeile spiegelt die Spalten -- sie muss die Zelle
    // bekommen oder verlieren.
    if (m_entryRowLayoutBuilt) {
        rebuildEntryRowLayout();
    }
    // Wie bei den Entfernungsspalten: sofort setzen (der Anpasser
    // steigt bei schmalem Fenster früh aus) und die Regel steht
    // zusätzlich in columnWantedByViewMode().
    const bool dxLog = (m_viewMode == ContestSettings::LogViewMode::DxLogFullColumns);
    m_feedTable->setColumnHidden(ColBand, !(dxLog || several));
    fitColumnsToViewport();
}

QLineEdit* UnifiedLogWidget::erzeugeTauschFeld(const ContestDefinition::ExchangeField& field, QWidget* parent,
                                                 const QString& previous)
{
    auto* edit = new QLineEdit(parent);
    // Der Feldtyp wandert mit, damit eventFilter() die Leertaste
    // nur dort abfangen kann, wo ein Leerzeichen nie sinnvoll ist.
    edit->setProperty(kFieldTypeProperty, field.type);

    if (field.type == QStringLiteral("int")) {
        edit->setValidator(new QIntValidator(0, 999999, edit));
    } else if (field.type == QStringLiteral("cqzone")) {
        // CQ-Zonen gehen von 1 bis 40; mehr als zwei Stellen gibt
        // es nicht.
        edit->setValidator(new QIntValidator(1, 40, edit));
        edit->setMaxLength(2);
    } else if (field.type == QStringLiteral("grid6")) {
        edit->setMaxLength(6);
        upshiftWhileTyping(edit);
    } else if (field.type == QStringLiteral("rst")) {
        edit->setMaxLength(4); // "59"/"599", occasionally "5NN" etc.
    }

    if (!previous.isEmpty()) {
        edit->setText(previous);
    }

    // DXLog.net's real model (dxlog.net/docs/index.php/Main_Window,
    // verified for this task -- see the report): "[Enter] is used
    // to log a contact" from ANY entry-row field, not only the last
    // one in sequence -- replaces the old progressive-Enter scheme
    // (advance to the next sub-field, log only from the last one).
    // Enter -> logRequested(): see eventFilter(), not returnPressed.
    // textEdited (not textChanged) fires only for user interaction,
    // never for applyKnownExchange()'s/applyRstDefaults()'s own
    // setText() calls, so this cannot immediately undo its own fill.
    connect(edit, &QLineEdit::textEdited, this, [this, edit] { setFieldAutoFilled(edit, false); });

    if (field.type == QStringLiteral("grid6")) {
        // Live km/bearing preview plumbing -- MainWindow recomputes
        // from ContestSettings::ownGrid on every keystroke here and
        // calls setEntryDistanceBearing() back, which now actually
        // renders into m_entryKmLabel/m_entryDegLabel (see that
        // method's own doc comment).
        connect(edit, &QLineEdit::textChanged, this, [this](const QString& text) {
            emit receivedGridChanged(text.trimmed().toUpper());
        });
    }

    edit->installEventFilter(this);
    m_exchangeEdits.append(edit);
    m_exchangeEditsByKey.insert(field.key, edit);
    return edit;
}

void UnifiedLogWidget::rebuildExchangeCell(const QMap<QString, QString>& previousValues)
{
    if (m_blockModus) {
        baueBlockTausch(previousValues);
        return;
    }
    m_exchangeEdits.clear();
    m_exchangeEditsByKey.clear();

    auto* host = new QWidget(m_entryRow);
    // Ohne das trägt dieser Behälter den App-Hintergrund aus der
    // Basisregel "QWidget { background: ... }" (ui/StyleKit.cpp) und
    // liegt damit sichtbar dunkler als die Zeile, in der er steht --
    // die Tauschfelder sahen aus wie Eingabekästen statt wie Zellen.
    // Martin, 2026-09-27: "es soll wie die darüber aussehen, nichts
    // extra. quasi wie bei excel."
    host->setStyleSheet(QStringLiteral("background: transparent;"));
    auto* hostLayout = new QHBoxLayout(host);
    hostLayout->setContentsMargins(0, 0, 0, 0);
    hostLayout->setSpacing(0);

    // Same fixed row height every other entry-row cell uses -- see
    // rebuildEntryRowLayout()'s own comment on why this must be pinned
    // explicitly rather than left to each widget's own natural
    // sizeHint().
    const int rowHeight = m_feedTable->verticalHeader()->defaultSectionSize();

    const QVector<int> fieldWidths = exchangeFieldWidths();

    int fieldIndex = 0;
    for (const ContestDefinition::ExchangeField& field : m_exchangeFields) {
        QLineEdit* edit = erzeugeTauschFeld(field, host, previousValues.value(field.key));
        edit->setPlaceholderText(field.label);
        edit->setFont(Style::monoFont(edit->font(), Style::kFontBody));
        edit->setStyleSheet(flatFieldStyle(false));
        edit->setFrame(false);
        edit->setTextMargins(kEntryRowHPadding / 2, 0, kEntryRowHPadding / 2, 0);
        hostLayout->addWidget(buildFieldCell(host, edit, fieldWidths.at(fieldIndex++), rowHeight));
    }

    m_entryRowLayout->replaceWidget(m_exchangeFieldsHost, host);
    m_exchangeFieldsHost->deleteLater();
    m_exchangeFieldsHost = host;
    applyRstDefaults();
}

void UnifiedLogWidget::baueBlockTausch(const QMap<QString, QString>& previousValues)
{
    m_exchangeEdits.clear();
    m_exchangeEditsByKey.clear();

    auto* host = new QWidget(m_block);
    host->setStyleSheet(QStringLiteral("background: transparent;"));
    auto* lay = new QHBoxLayout(host);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(8);

    for (const ContestDefinition::ExchangeField& field : m_exchangeFields) {
        QLineEdit* edit = erzeugeTauschFeld(field, host, previousValues.value(field.key));
        edit->setFont(Style::monoFont(edit->font(), Style::kFontSub));
        edit->setStyleSheet(blockFeldStil(false));
        edit->setFixedSize(84, kBlockFeldHoehe); // die Breite setzt ordneBlock()
        QString titel = field.label;
        if (bildAktiv()) {
            edit->setFixedHeight(46);
            edit->setFont(Style::monoFont(edit->font(), 18));
            if (field.type == QStringLiteral("rst")) {
                titel = QStringLiteral("RST");
            } else if (field.type == QStringLiteral("int")) {
                titel = QStringLiteral("Nummer");
                edit->setPlaceholderText(QStringLiteral("___"));
            } else if (field.type == QStringLiteral("grid6")) {
                titel = QStringLiteral("Locator");
            }
        }
        lay->addWidget(beschrifteteZelle(titel, edit, host));
    }

    if (m_blockTausch) {
        m_blockRaster->removeWidget(m_blockTausch);
        m_blockTausch->hide();
        m_blockTausch->deleteLater();
    }
    m_blockTausch = host;
    m_blockRaster->addWidget(m_blockTausch, 0, 2, Qt::AlignBottom | Qt::AlignLeft);
    m_blockTausch->show();
    applyRstDefaults();
    ordneBlock();
}

void UnifiedLogWidget::baueBlock()
{
    m_block = new QWidget(this);
    m_block->setObjectName(QLatin1String(kEingabeBlockObjectName));
    m_block->setAttribute(Qt::WA_StyledBackground, true);
    m_block->setStyleSheet(QStringLiteral("QWidget#%1 { border-top: 2px solid %2; }")
                               .arg(QLatin1String(kEingabeBlockObjectName), Style::kAmberBorder()));
    // Ein ausdruecklicher Mindestwert: sonst haelt das Raster in seiner
    // breiten Anordnung das ganze Panel breit, und ordneBlock() kaeme
    // nie zur schmalen.
    m_block->setMinimumWidth(1);
    m_block->installEventFilter(this);

    auto* v = new QVBoxLayout(m_block);
    v->setContentsMargins(10, 8, 10, 8);
    v->setSpacing(8);

    m_blockRaster = new QGridLayout;
    m_blockRaster->setContentsMargins(0, 0, 0, 0);
    m_blockRaster->setHorizontalSpacing(10);
    m_blockRaster->setVerticalSpacing(6);
    v->addLayout(m_blockRaster);

    // Die Infozeile ist ein eigenes Widget: bei viel Breite rueckt sie
    // neben die Felder (ordneBlock()).
    m_blockInfoZeile = new QWidget(m_block);
    m_blockInfoZeile->setStyleSheet(QStringLiteral("background: transparent;"));
    m_blockInfoZeile->setMinimumWidth(1);
    m_blockInfo = new QHBoxLayout(m_blockInfoZeile);
    m_blockInfo->setContentsMargins(0, 0, 0, 0);
    m_blockInfo->setSpacing(8);
    v->addWidget(m_blockInfoZeile);

    const auto einheit = [this](const QString& text) {
        auto* label = new QLabel(text, m_block);
        label->setFont(Style::monoFont(label->font(), Style::kFontBody));
        label->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(Style::kTextScale()));
        return label;
    };
    m_blockKm = einheit(QStringLiteral("km  ·"));
    m_blockGrad = einheit(QStringLiteral("°"));
    m_aehnlichLabel = einheit(QString());
    m_aehnlichLabel->setObjectName(QLatin1String(kAehnlichObjectName));
    m_aehnlichLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_loggenKnopf = new QPushButton(QString::fromUtf8("↵ Loggen"), m_block);
    m_loggenKnopf->setObjectName(QLatin1String(kLoggenKnopfObjectName));
    // Kein Fokus: nach dem Klick geht das Tippen dort weiter, wo es war.
    m_loggenKnopf->setFocusPolicy(Qt::NoFocus);
    m_loggenKnopf->hide();
    connect(m_loggenKnopf, &QPushButton::clicked, this, &UnifiedLogWidget::logRequested);

    m_blockPunkte = einheit(QString());
    m_blockPunkte->setObjectName(QLatin1String(kPunkteObjectName));
    m_blockPunkte->hide();
    // Dieselben Makros wie F1 bis F3 der Tastatur; was sie tun duerfen,
    // regelt der Empfaenger.
    for (int i = 0; i < 3; ++i) {
        auto* knopf = new QPushButton(QStringLiteral("F%1").arg(i + 1), m_block);
        knopf->setObjectName(QString::fromLatin1(kMakroKnopfObjectName).arg(i + 1));
        knopf->setFocusPolicy(Qt::NoFocus);
        knopf->setEnabled(m_currentMode == QStringLiteral("CW"));
        knopf->hide();
        connect(knopf, &QPushButton::clicked, this, [this, i] { emit makroGefragt(i); });
        m_makroKnoepfe[i] = knopf;
    }
    setzeTastenTexte(m_makroTexte);
}

// Der Block in den Massen des Vorschlagsbilds: eine Reihe Felder,
// darunter (oder daneben) die Angaben.
void UnifiedLogWidget::ordneBildBlock()
{
    const bool daneben = m_bild.danebenMitTasten;
    const int innen = m_block->width() - 24;
    const QMargins rand = daneben ? QMargins(14, 11, 14, 11) : QMargins(12, 10, 12, 8);
    auto* v = static_cast<QVBoxLayout*>(m_block->layout());
    v->setContentsMargins(rand);
    v->setSpacing(8);
    m_blockRaster->setHorizontalSpacing(8);

    int anzahl = 0;
    int tauschSoll = 0;
    for (QLineEdit* edit : std::as_const(m_exchangeEdits)) {
        const QString typ = edit->property(kFieldTypeProperty).toString();
        tauschSoll += typ == QStringLiteral("rst") ? m_bild.feldRst
                      : typ == QStringLiteral("grid6") || typ == QStringLiteral("text") ? m_bild.feldLoc
                                                                                         : m_bild.feldNr;
        ++anzahl;
    }
    const int fugen = (anzahl + 1) * 8;
    const int soll = m_bild.feldRuf + m_bild.feldGes + tauschSoll;
    // Nie breiter als der Block: dann alle Felder im selben Verhaeltnis.
    const int raum = daneben ? qMax(m_bild.feldRuf, qRound(innen * 0.50)) : innen - fugen;
    const double mass = soll > raum ? double(raum) / soll : 1.0;

    for (QLineEdit* edit : std::as_const(m_exchangeEdits)) {
        const QString typ = edit->property(kFieldTypeProperty).toString();
        const int w = typ == QStringLiteral("rst") ? m_bild.feldRst
                      : typ == QStringLiteral("grid6") || typ == QStringLiteral("text") ? m_bild.feldLoc
                                                                                         : m_bild.feldNr;
        edit->setFixedSize(int(w * mass), 46);
    }
    m_sentExchangeLabel->setFixedSize(int(m_bild.feldGes * mass), 46);
    passeGesendetSchriftAn();
    m_callsignEdit->setMinimumWidth(1);
    m_callsignEdit->setFixedSize(int(m_bild.feldRuf * mass), 46);

    if (m_blockRaster->indexOf(m_blockGesZelle) < 0 || m_blockSchmal) {
        m_blockRaster->removeWidget(m_blockGesZelle);
        m_blockRaster->addWidget(m_blockGesZelle, 0, 1, Qt::AlignBottom | Qt::AlignLeft);
        m_blockSchmal = false;
    }
    m_blockRaster->setColumnStretch(3, 1);

    const int feldReihe = int(soll * mass) + fugen;
    const bool passtDaneben = daneben && innen - feldReihe >= 470;
    if (passtDaneben && m_blockRaster->indexOf(m_blockInfoZeile) < 0) {
        v->removeWidget(m_blockInfoZeile);
        m_blockInfoZeile->setMinimumHeight(0);
        m_blockInfoZeile->setMaximumHeight(QWIDGETSIZE_MAX);
        m_blockRaster->addWidget(m_blockInfoZeile, 0, 3, Qt::AlignBottom);
    } else if (!passtDaneben && v->indexOf(m_blockInfoZeile) < 0) {
        m_blockRaster->removeWidget(m_blockInfoZeile);
        m_blockInfoZeile->setMinimumHeight(0);
        m_blockInfoZeile->setMaximumHeight(QWIDGETSIZE_MAX);
        v->addWidget(m_blockInfoZeile);
    }
    zeigeAehnliche();
}

void UnifiedLogWidget::ordneBlock()
{
    if (!m_blockModus || !m_block || !m_blockRufZelle || !m_blockGesZelle || !m_blockTausch) {
        return;
    }
    if (bildAktiv()) {
        ordneBildBlock();
        return;
    }
    const int fuge = 8;
    // Felder und "Gesendet" in zwei Groessen: erst enger werden, dann
    // erst eine zweite Reihe.
    const auto bemesse = [this](bool eng) {
        QFont gesendet = Style::monoFont(m_sentExchangeLabel->font(), eng ? Style::kFontBody : Style::kFontSub);
        m_sentExchangeLabel->setFont(gesendet);
        int summe = 0;
        int felder = 0;
        for (QLineEdit* edit : std::as_const(m_exchangeEdits)) {
            const QString typ = edit->property(kFieldTypeProperty).toString();
            const bool breit = typ == QStringLiteral("grid6") || typ == QStringLiteral("text");
            const bool schmal = typ == QStringLiteral("rst") || typ == QStringLiteral("cqzone");
            const int w = breit ? (eng ? 96 : 112) : (schmal ? (eng ? 48 : 60) : (eng ? 66 : 84));
            edit->setFixedSize(w, kBlockFeldHoehe);
            summe += w;
            ++felder;
        }
        return summe + qMax(0, felder - 1) * 8;
    };
    const auto gesendetBreite = [this] {
        return qMax(70, QFontMetrics(m_sentExchangeLabel->font()).horizontalAdvance(m_sentExchangeLabel->text()) + 6);
    };

    const int innen = m_block->width() - 20;
    bool eng = false;
    int tausch = bemesse(false);
    int ges = gesendetBreite();
    if (innen < kBlockRufBreite + ges + tausch + 2 * m_blockRaster->horizontalSpacing()) {
        eng = true;
        tausch = bemesse(true);
        ges = gesendetBreite();
    }
    const bool schmal = innen < kBlockRufBreite + ges + tausch + 2 * fuge;
    m_blockRaster->setHorizontalSpacing(eng ? fuge : 10);

    // Das Rufzeichenfeld nimmt, was bleibt -- aber nicht mehr, als ein
    // Rufzeichen braucht.
    const int rest = innen - tausch - (schmal ? 0 : ges) - 2 * m_blockRaster->horizontalSpacing();
    const int ruf = qBound(kBlockRufBreite, rest, 330);
    m_callsignEdit->setFixedWidth(ruf);

    // Ist rechts neben den Feldern noch viel Platz, steht die Infozeile
    // dort (Ansicht "Drei Zonen"), sonst darunter.
    const int daneben = innen - ruf - ges - tausch - 3 * m_blockRaster->horizontalSpacing();
    const bool infoDaneben = !schmal && daneben >= 440;

    // Umgehaengt wird nur, was wirklich den Platz wechselt.
    const int gesStelle = m_blockRaster->indexOf(m_blockGesZelle);
    if (gesStelle < 0 || schmal != m_blockSchmal) {
        m_blockRaster->removeWidget(m_blockGesZelle);
        if (schmal) {
            m_blockRaster->addWidget(m_blockGesZelle, 1, 0, 1, 3);
        } else {
            m_blockRaster->addWidget(m_blockGesZelle, 0, 1, Qt::AlignBottom | Qt::AlignLeft);
        }
    }
    m_blockRaster->setColumnStretch(3, 1);
    auto* v = static_cast<QVBoxLayout*>(m_block->layout());
    if (infoDaneben && m_blockRaster->indexOf(m_blockInfoZeile) < 0) {
        v->removeWidget(m_blockInfoZeile);
        m_blockInfoZeile->setFixedHeight(kBlockFeldHoehe);
        m_blockRaster->addWidget(m_blockInfoZeile, 0, 3, Qt::AlignBottom);
    } else if (!infoDaneben && v->indexOf(m_blockInfoZeile) < 0) {
        m_blockRaster->removeWidget(m_blockInfoZeile);
        m_blockInfoZeile->setMinimumHeight(0);
        m_blockInfoZeile->setMaximumHeight(QWIDGETSIZE_MAX);
        v->addWidget(m_blockInfoZeile);
    }
    m_blockSchmal = schmal;
    zeigeAehnliche();
}

void UnifiedLogWidget::setzeAehnliche(const QStringList& rufzeichen)
{
    m_aehnliche = rufzeichen;
    zeigeAehnliche();
}

void UnifiedLogWidget::zeigeAehnliche()
{
    if (!m_aehnlichLabel) {
        return;
    }
    const QString trenner = bildAktiv() && !m_bild.danebenMitTasten ? QStringLiteral("  ")
                                                                    : QString::fromUtf8("  ·  ");
    const QString text = m_aehnliche.isEmpty()
        ? QString()
        : QString::fromUtf8("ähnlich: %1").arg(m_aehnliche.join(trenner));
    m_aehnlichLabel->setToolTip(text);
    // Nie angeschnitten: was nicht passt, wird mit "..." gekuerzt.
    m_aehnlichLabel->setText(m_aehnlichLabel->fontMetrics().elidedText(
        text, Qt::ElideRight, qMax(0, m_aehnlichLabel->width())));
}

void UnifiedLogWidget::setzeLoggenKnopf(bool sichtbar)
{
    if (m_loggenKnopf) {
        m_loggenKnopf->setVisible(sichtbar);
    }
}

void UnifiedLogWidget::setzeBlockEingabe(bool an)
{
    if (an == m_blockModus) {
        return;
    }
    // Was schon getippt ist, zieht mit -- samt dem Merkmal "von selbst
    // eingesetzt", sonst ueberschriebe ein Betriebsartwechsel das RST
    // nicht mehr.
    const QMap<QString, QString> werte = exchangeReceived();
    QStringList vonSelbst;
    for (auto it = m_exchangeEditsByKey.constBegin(); it != m_exchangeEditsByKey.constEnd(); ++it) {
        if (isFieldAutoFilled(it.value())) {
            vonSelbst << it.key();
        }
    }

    if (an) {
        if (!m_block) {
            baueBlock();
        }
        m_blockModus = true;

        for (QWidget* w : {static_cast<QWidget*>(m_callsignEdit), static_cast<QWidget*>(m_sentExchangeLabel),
                           static_cast<QWidget*>(m_statusPillLabel), static_cast<QWidget*>(m_entryKmLabel),
                           static_cast<QWidget*>(m_entryDegLabel)}) {
            m_entryRowLayout->removeWidget(w);
            w->setMinimumSize(0, 0);
            w->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
        }
        // Die Felder der Zeile gehen -- die Zeile bekommt einen leeren Platz.
        auto* leer = new QWidget(m_entryRow);
        m_entryRowLayout->replaceWidget(m_exchangeFieldsHost, leer);
        m_exchangeFieldsHost->hide();
        m_exchangeFieldsHost->deleteLater();
        m_exchangeFieldsHost = leer;

        QFont ruf = Style::monoFont(m_callsignEdit->font(), Style::kFontReading, QFont::Bold);
        m_callsignEdit->setFont(ruf);
        m_callsignEdit->setStyleSheet(blockFeldStil(false));
        m_callsignEdit->setTextMargins(0, 0, 0, 0);
        m_callsignEdit->setMinimumWidth(kBlockRufBreite);
        m_callsignEdit->setFixedHeight(kBlockFeldHoehe);
        m_blockRufZelle = beschrifteteZelle(QStringLiteral("Rufzeichen"), m_callsignEdit, m_block);
        m_blockRaster->addWidget(m_blockRufZelle, 0, 0, Qt::AlignBottom);

        m_sentExchangeLabel->setFont(Style::monoFont(m_sentExchangeLabel->font(), Style::kFontSub));
        m_sentExchangeLabel->setStyleSheet(
            QStringLiteral("color: %1; background: transparent;").arg(Style::kAmberText()));
        m_sentExchangeLabel->setFixedHeight(kBlockFeldHoehe);
        m_blockGesZelle = beschrifteteZelle(QStringLiteral("Gesendet"), m_sentExchangeLabel, m_block);
        m_blockRaster->addWidget(m_blockGesZelle, 0, 1, Qt::AlignBottom);

        m_statusPillLabel->setParent(m_blockInfoZeile);
        m_entryKmLabel->setParent(m_blockInfoZeile);
        m_entryDegLabel->setParent(m_blockInfoZeile);
        m_aehnlichLabel->setParent(m_blockInfoZeile);
        m_loggenKnopf->setParent(m_blockInfoZeile);
        stelleBlockStil();
        stelleBildTabelle();
        fuelleInfoZeile();
        zeigeGesendet();
        m_entryKmLabel->show();
        m_entryDegLabel->show();
        m_aehnlichLabel->show();

        rebuildExchangeCell(werte);
        m_entryRowScroll->hide();
        m_block->show();
        m_feedTable->horizontalHeader()->show();
    } else {
        m_blockModus = false;
        m_bild = Blockbild();
        stelleBlockStil();
        stelleBildTabelle();
        m_columnWidths.fill(0, ColCount);
        nimmBlockZurueck();

        for (QWidget* w : {static_cast<QWidget*>(m_callsignEdit), static_cast<QWidget*>(m_sentExchangeLabel),
                           static_cast<QWidget*>(m_statusPillLabel), static_cast<QWidget*>(m_entryKmLabel),
                           static_cast<QWidget*>(m_entryDegLabel)}) {
            m_blockInfo->removeWidget(w);
            w->setParent(m_entryRow);
            w->setMinimumSize(0, 0);
            w->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
            w->show();
        }
        // Die Infozeile leeren: ihre uebrigen Teile bleiben bestehen,
        // nur die Reihenfolge entsteht beim naechsten Mal neu.
        const std::function<void(QLayout*)> leere = [&leere](QLayout* layout) {
            while (QLayoutItem* item = layout->takeAt(0)) {
                if (QLayout* kind = item->layout()) {
                    leere(kind);
                }
                delete item;
            }
        };
        leere(m_blockInfo);
        zeigeGesendet();
        for (QWidget** zelle : {&m_blockRufZelle, &m_blockGesZelle, &m_blockTausch}) {
            if (*zelle) {
                m_blockRaster->removeWidget(*zelle);
                (*zelle)->hide();
                (*zelle)->deleteLater();
                *zelle = nullptr;
            }
        }

        m_callsignEdit->setFont(Style::monoFont(m_callsignEdit->font(), Style::kFontBody));
        m_callsignEdit->setStyleSheet(flatFieldStyle(false));
        m_callsignEdit->setTextMargins(kEntryRowHPadding, 0, kEntryRowHPadding, 0);
        const QString zellenStil =
            QStringLiteral("color: %1; background: transparent; border-right: 1px solid %2; padding: 0 %3px;")
                .arg(Style::kTextPrimary(), Style::kGridLine())
                .arg(kEntryRowHPadding);
        for (QLabel* label : {m_sentExchangeLabel, m_entryKmLabel, m_entryDegLabel}) {
            label->setFont(Style::monoFont(label->font(), Style::kFontBody));
            label->setStyleSheet(zellenStil);
        }

        m_block->hide();
        m_entryRowScroll->show();
        m_feedTable->horizontalHeader()->hide();
        // setViewMode() baut Zeile und Tauschfelder neu; die Werte liest
        // sie aus den Feldern des Blocks, die noch in der Tabelle stehen.
        m_entryRowLayoutBuilt = false;
        setViewMode(m_viewMode);
    }

    for (const QString& schluessel : std::as_const(vonSelbst)) {
        if (QLineEdit* edit = m_exchangeEditsByKey.value(schluessel, nullptr)) {
            setFieldAutoFilled(edit, true);
        }
    }
    updateStatusPill(m_dupe);
    setEntryRowPosition(m_entryRowPosition);
    fitColumnsToViewport();
    if (m_blockModus) {
        syncStatusColumnWidth();
        ordneBlock();
    } else {
        applyEntryRowWidths();
        syncStatusColumnWidth();
    }
}

QWidget* UnifiedLogWidget::gibChatZeileHer()
{
    m_chatZeileVerliehen = true;
    m_mainLayout->removeWidget(m_chatRow);
    return m_chatRow;
}

void UnifiedLogWidget::nimmChatZeileZurueck()
{
    if (!m_chatZeileVerliehen) {
        return;
    }
    m_chatZeileVerliehen = false;
    m_chatRow->setParent(this);
    m_chatRow->show();
    setEntryRowPosition(m_entryRowPosition);
}

QString UnifiedLogWidget::callsign() const
{
    return m_callsignEdit->text().trimmed().toUpper();
}

QMap<QString, QString> UnifiedLogWidget::exchangeReceived() const
{
    QMap<QString, QString> result;
    for (const ContestDefinition::ExchangeField& field : m_exchangeFields) {
        QLineEdit* edit = m_exchangeEditsByKey.value(field.key, nullptr);
        if (!edit) {
            continue;
        }
        QString text = edit->text().trimmed();
        if (field.type == QStringLiteral("grid6")) {
            text = text.toUpper();
        }
        result.insert(field.key, text);
    }
    return result;
}

void UnifiedLogWidget::setSentExchangePreview(const QString& text)
{
    m_gesendetVoll = text;
    zeigeGesendet();
    if (m_blockModus) {
        ordneBlock();
    }
}

void UnifiedLogWidget::setEntryDistanceBearing(const std::optional<double>& distanceKm,
                                                const std::optional<double>& bearingDeg)
{
    // See this method's doc comment in UnifiedLogWidget.h -- reversed
    // from the earlier mockup-E "no live readout" decision, per the
    // operator's own follow-up. Formatting matches LogTableModel::data()'s
    // own ColumnDistanceKm/ColumnBearingDeg exactly (LogTableModel.cpp):
    // one decimal place for km, zero for degrees, Style::unknownDash()
    // when not yet computable -- so a logged QSO's Km/° cell and this
    // live preview never disagree on formatting.
    m_entryKmLabel->setText(distanceKm ? QString::number(*distanceKm, 'f', bildAktiv() ? 0 : 1)
                                       : Style::unknownDash());
    m_entryDegLabel->setText(bearingDeg ? QString::number(*bearingDeg, 'f', 0) : Style::unknownDash());
}

void UnifiedLogWidget::setDupeIndicator(bool isDupe, const QString& detail)
{
    const bool wasDupe = m_dupe;
    updateStatusPill(isDupe);
    m_dupeDetail = isDupe ? detail : QString();
    if (wasDupe && !isDupe) {
        // MainWindow highlighted the earlier QSO's row while the dupe
        // stood (selectHistoryQso()); the highlight goes with the DUPE.
        m_feedTable->clearSelection();
    }
    updateStatusLine();
}

void UnifiedLogWidget::updateStatusPill(bool dupe)
{
    m_dupe = dupe;
    if (m_blockModus) {
        const bool zeigen = dupe || !callsign().isEmpty();
        QFont schrift = m_statusPillLabel->font();
        schrift.setPixelSize(Style::kFontSmall);
        schrift.setWeight(QFont::DemiBold);
        m_statusPillLabel->setFont(schrift);
        m_statusPillLabel->setStyleSheet(blockSchildStil(dupe));
        m_statusPillLabel->setText(!dupe                                    ? QStringLiteral("NEU")
                                   : bildAktiv() && !m_dupeKurz.isEmpty() ? m_dupeKurz
                                                                           : QStringLiteral("DUPE"));
        m_statusPillLabel->setVisible(zeigen);
        setzePunkte(m_punkte);
        return;
    }
    m_statusPillLabel->show();
    if (!dupe) {
        // Blank -- matching m_feedTable's own Status column on an
        // ordinary valid logged row and DXLog's row 10 itself. See
        // dupePillStyle()'s own comment.
        m_statusPillLabel->clear();
        m_statusPillLabel->setStyleSheet(QStringLiteral("background: transparent;"));
        return;
    }
    m_statusPillLabel->setText(QStringLiteral("DUPE"));
    QFont font = m_statusPillLabel->font();
    font.setPixelSize(Style::kFontCaption);
    font.setWeight(QFont::DemiBold);
    m_statusPillLabel->setFont(font);
    m_statusPillLabel->setStyleSheet(dupePillStyle());
}

void UnifiedLogWidget::setCurrentMode(const QString& mode)
{
    m_currentMode = mode;
    for (QWidget* knopf : m_makroKnoepfe) {
        if (knopf) {
            knopf->setEnabled(mode == QStringLiteral("CW"));
        }
    }
    applyRstDefaults();
}

void UnifiedLogWidget::setCallsign(const QString& callsign)
{
    m_callsignEdit->setText(callsign);
}

void UnifiedLogWidget::setExchangeFieldValue(const QString& key, const QString& value)
{
    QLineEdit* edit = m_exchangeEditsByKey.value(key, nullptr);
    if (edit) {
        edit->setText(value);
    }
}

void UnifiedLogWidget::focusFirstEmptyExchangeField()
{
    for (const ContestDefinition::ExchangeField& field : m_exchangeFields) {
        QLineEdit* edit = m_exchangeEditsByKey.value(field.key, nullptr);
        if (edit && field.type != QStringLiteral("rst") && edit->text().trimmed().isEmpty()) {
            edit->setFocus();
            return;
        }
    }
}

bool UnifiedLogWidget::selectHistoryQso(int qsoId)
{
    for (int row = 0; row < m_feedModel->rowCount(); ++row) {
        if (m_feedModel->historyQsoIdForRow(row) != qsoId) {
            continue;
        }
        const QModelIndex index = m_feedModel->index(row, ColCall);
        m_feedTable->selectRow(row);
        m_feedTable->setCurrentIndex(index);
        m_feedTable->scrollTo(index, QAbstractItemView::PositionAtCenter);
        return true;
    }
    return false;
}

bool UnifiedLogWidget::returnToEntryRow()
{
    // Ein offener Zelleneditor ist ein eigenes Widget IM Tabellenfeld.
    // Steht der Fokus dort, gehört die Taste ihm -- dort heißt Escape
    // "Korrektur verwerfen". (QAbstractItemView::state() wäre die
    // direkte Frage, ist aber geschützt.)
    const QWidget* focused = QApplication::focusWidget();
    if (focused && focused != m_feedTable && m_feedTable->isAncestorOf(focused)) {
        return false;
    }
    m_callsignEdit->setFocus();
    return true;
}

void UnifiedLogWidget::resetForNextEntry()
{
    m_callsignEdit->clear();
    for (QLineEdit* edit : m_exchangeEdits) {
        edit->clear();
        setFieldAutoFilled(edit, false);
    }
    // DXLog.net re-defaults RST the moment a fresh entry starts, not
    // only once when the field is first built -- see applyRstDefaults()'s
    // own doc comment.
    applyRstDefaults();
    setDupeIndicator(false);
    setEntryDistanceBearing(std::nullopt, std::nullopt);
    // Die Eingabezeile wieder auf die Spaltenbreiten nageln -- aber
    // einen Ereignisdurchlauf SPÄTER, nicht jetzt.
    //
    // Mit dem eben geloggten QSO ist die Tabelle um eine Zeile
    // gewachsen. Ihre Spalten passen sich erst im nächsten
    // Layout-Durchlauf an (der Rollbalken kann erscheinen, der Viewport
    // wird schmaler, fitColumnsToViewport() rechnet neu) -- wer hier
    // sofort abgleicht, nagelt die Zeile auf Breiten fest, die gleich
    // nicht mehr gelten. Genau daran sind vier Anläufe gescheitert: ein
    // Abgleich an dieser Stelle, in rebuildExchangeCell() und in
    // setViewMode() machte es nicht besser, zum Teil schlechter.
    //
    // Ohne das stand nach jedem geloggten QSO in der Ansicht
    // DXLog-Vollspalten das Rufzeichenfeld 6 px links von seiner Spalte
    // (x=179 statt 185). Gefunden 2026-09-28 mit dem Rüttel-Prüfstand
    // (tests/test_ruetteln.cpp), unabhängig davon auch vom CI-Mac
    // gemeldet -- Martin: "ich komme immer sofort auf fehler und du zu
    // selten."
    QTimer::singleShot(0, this, [this]() {
        if (m_entryRowLayoutBuilt) {
            applyEntryRowWidths();
        }
    });
    m_callsignEdit->setFocus();
}

void UnifiedLogWidget::applyKnownExchange(const QString& gridSquare, const std::optional<int>& serialRcvd)
{
    for (const ContestDefinition::ExchangeField& field : m_exchangeFields) {
        QLineEdit* edit = m_exchangeEditsByKey.value(field.key, nullptr);
        if (!edit) {
            continue;
        }
        // Nur ein SECHSSTELLIGER Vorschlag darf in ein grid6-Feld. Ein
        // vierstelliger Locator ist gültig, aber für eine UKW-Einreichung
        // zu grob -- und im Feld sieht er fertig aus, sodass ein Return
        // ihn logt. Solche stehen wirklich in alten Logs: in
        // logbuch-sandbox/logbook.adi (9271 QSOs) ist "JN17" einer von
        // ihnen, und Datei > Listen laden > "Locator aus alten Logs"
        // nimmt sie mit -- zu Recht, für Check Partial und als grobe
        // Peilung taugen sie. Nur vorschlagen darf man sie nicht: ein
        // leeres Feld fragt nach, ein halb gefülltes nicht.
        // Selbst tippen kann der Bediener natürlich, was er will.
        const bool grobeAngabe = gridSquare.size() < 6;
        if (field.type == QStringLiteral("grid6") && !gridSquare.isEmpty() && !grobeAngabe
            && edit->text().isEmpty()) {
            edit->setText(gridSquare);
            setFieldAutoFilled(edit, true);
        }
        if (field.autoIncrement && serialRcvd.has_value() && edit->text().isEmpty()) {
            edit->setText(QString::number(*serialRcvd));
            setFieldAutoFilled(edit, true);
        }
    }
}

void UnifiedLogWidget::applyKnownCqZone(int zone)
{
    if (zone <= 0) {
        return;
    }
    for (const ContestDefinition::ExchangeField& field : m_exchangeFields) {
        const bool isZoneField = field.type.compare(QStringLiteral("cqzone"), Qt::CaseInsensitive) == 0
            || field.key.compare(QStringLiteral("cqzone"), Qt::CaseInsensitive) == 0
            || field.key.compare(QStringLiteral("zone"), Qt::CaseInsensitive) == 0;
        if (!isZoneField) {
            continue;
        }
        QLineEdit* edit = m_exchangeEditsByKey.value(field.key, nullptr);
        if (edit && edit->text().isEmpty()) {
            edit->setText(QString::number(zone));
            setFieldAutoFilled(edit, true);
        }
    }
}

bool UnifiedLogWidget::hasUnsentContent() const
{
    return !m_callsignEdit->text().trimmed().isEmpty();
}

void UnifiedLogWidget::setGridFilter(const QString& text)
{
    m_feedModel->setGridFilter(text);
    updateFilterNotice(text);
}

// Wie viele QSOs der Filter übrig lässt -- und dass überhaupt einer
// gesetzt ist. Martin, 2026-09-28: ein "#" im Filterfeld, und das Log
// sah aus, als wäre es weg. Es war nur gefiltert, aber das stand
// nirgends.
void UnifiedLogWidget::editNextCorrectableCell(const QModelIndex& from, int direction)
{
    if (!m_feedTable || !m_feedModel || !from.isValid() || direction == 0) {
        return;
    }
    QHeaderView* header = m_feedTable->horizontalHeader();
    // Sichtbare Spalten in der Reihenfolge, in der sie DASTEHEN -- die
    // Ansicht "DXLog-Vollspalten" ordnet sie per moveSection() um, also
    // waere die logische Reihenfolge hier die falsche.
    QVector<int> sichtbar;
    for (int v = 0; v < header->count(); ++v) {
        const int logisch = header->logicalIndex(v);
        if (!header->isSectionHidden(logisch)) {
            sichtbar.append(logisch);
        }
    }
    if (sichtbar.isEmpty()) {
        return;
    }
    int pos = sichtbar.indexOf(from.column());
    if (pos < 0) {
        pos = direction > 0 ? -1 : sichtbar.size();
    }
    int zeile = from.row();
    // Hoechstens einmal durch das ganze Log -- eine Notbremse, falls
    // gar keine Zelle mehr korrigierbar ist (leeres Log, nur Kandidaten).
    const int maxSchritte = sichtbar.size() * (m_feedModel->rowCount() + 1) + 1;
    for (int schritt = 0; schritt < maxSchritte; ++schritt) {
        pos += direction;
        if (pos >= sichtbar.size()) {
            pos = 0;
            ++zeile;
        } else if (pos < 0) {
            pos = sichtbar.size() - 1;
            --zeile;
        }
        if (zeile < 0 || zeile >= m_feedModel->rowCount()) {
            // Oben oder unten angekommen -- und hier darf der Tabulator
            // nicht einfach aufhoeren. Die Ansicht hat ihren eigenen
            // Sprung schon gemacht (siehe die Verbindung in
            // tabulatorTraegtWeiter): der Cursor stand danach auf
            // irgendeiner Zelle -- gemessen auf der Entfernungsspalte,
            // die gar nicht korrigierbar ist -- und KEIN Editor war
            // offen. Die Tabelle macht einen nur bei Doppelklick oder
            // Bearbeiten-Taste auf (setEditTriggers), also tippte der
            // Bediener von da an ins Leere. Genau das Bild aus Martins
            // Meldung vom 2026-09-29 ("moechte log aendern,
            // funktioniert nicht").
            m_feedTable->setCurrentIndex(from);
            if (direction > 0) {
                // Nach dem letzten korrigierbaren Feld des letzten QSOs
                // ist die Korrekturrunde zu Ende -- dann gehoert der
                // Cursor dorthin, wo das naechste QSO entsteht, genau
                // wie nach einem Return (Martin, 2026-09-28: "nach
                // einer aenderung muss wieder zur naechsten zeile im
                // contest spring").
                focusCallsign();
            } else {
                // Rueckwaerts ueber die erste Zeile hinaus: dort gibt
                // es kein "weiterloggen", also bleibt der Editor
                // stehen, wo er war. Ein Shift+Tab, das nichts tut, ist
                // eine Antwort; ein verschwundener Editor ist keine.
                m_feedTable->edit(from);
            }
            return;
        }
        const QModelIndex ziel = m_feedModel->index(zeile, sichtbar.at(pos));
        if (ziel.isValid() && (m_feedModel->flags(ziel) & Qt::ItemIsEditable)) {
            m_feedTable->setCurrentIndex(ziel);
            m_feedTable->scrollTo(ziel);
            m_feedTable->edit(ziel);
            return;
        }
    }
}

void UnifiedLogWidget::updateFilterNotice(const QString& text)
{
    if (!m_filterNoticeLabel) {
        return;
    }
    const QString filter = text.trimmed();
    if (filter.isEmpty()) {
        m_filterNoticeLabel->hide();
        if (bildAktiv()) {
            updateStatusLine();
        }
        return;
    }
    const int gesamt = m_logModel ? m_logModel->rowCount() : 0;
    int sichtbar = 0;
    for (int row = 0; row < m_feedModel->rowCount(); ++row) {
        if (m_feedModel->historyQsoIdForRow(row) >= 0) {
            ++sichtbar;
        }
    }
    m_filterNoticeLabel->setText(
        QStringLiteral("Grid-Filter „%1“: %2 von %3 QSOs").arg(filter).arg(sichtbar).arg(gesamt));
    m_filterNoticeLabel->show();
    if (bildAktiv()) {
        updateStatusLine();
    }
}

void UnifiedLogWidget::setOperatingMode(ContestSettings::OperatingMode mode)
{
    m_operatingMode = mode;
    updateStatusLine();
}

void UnifiedLogWidget::setRunningNumberVisible(bool visible)
{
    if (m_runningNumberVisible == visible) {
        return;
    }
    m_runningNumberVisible = visible;
    // Den vorhandenen Weg gehen statt einen zweiten zu bauen:
    // setViewMode() teilt die Spalten neu ein (und liest dabei
    // m_runningNumberVisible), fitColumnsToViewport() passt die Breiten
    // an, rebuildEntryRowLayout() zieht die Eingabezeile nach, damit
    // beide in einer Flucht bleiben.
    m_entryRowLayoutBuilt = false; // erzwingt den Neuaufbau der Zeile
    setViewMode(m_viewMode);
    fitColumnsToViewport();
    // Und zum Schluss die Zeile auf die Spalten legen. setViewMode()
    // hat sie neu gebaut, fitColumnsToViewport() danach die Breiten
    // geändert -- dazwischen passt niemand die Zeile an. Ohne diese
    // Zeile stand das Rufzeichenfeld nach dem Wiedereinschalten der
    // laufenden Nummer bei 70, während seine Spalte bei 185 anfing:
    // die QSO#-Spalte war in der Tabelle da, in der Eingabezeile
    // nicht. Von der Windows-CI im Rüttel-Prüfstand gefunden
    // (2026-09-28); auf macOS fing ein späterer Layout-Durchlauf es
    // ein, weshalb es dort nur dem auffiel, der sofort hinsah.
    applyEntryRowWidths();
}

void UnifiedLogWidget::setEntryRowPosition(ContestSettings::LogEntryRowPosition position)
{
    m_entryRowPosition = position;
    const bool bottom = (position == ContestSettings::LogEntryRowPosition::Bottom);

    // removeWidget() only detaches from the layout -- the widgets stay
    // alive as children of `this`, safe to re-add in the new order.
    // m_entryRowScroll (not m_entryRow itself) is the layout item --
    // see its own doc comment in the header.
    m_mainLayout->removeWidget(m_entryRowScroll);
    if (m_block && !m_blockVerliehen) {
        m_mainLayout->removeWidget(m_block);
    }
    m_mainLayout->removeWidget(m_statusLine);
    m_mainLayout->removeWidget(m_feedTable);
    if (m_zeilenRest) {
        m_mainLayout->removeWidget(m_zeilenRest);
        m_zeilenRest->setFixedHeight(0);
        m_zeilenRest->hide();
    }
    // Drain anything left -- specifically the trailing addStretch()
    // Bottom mode adds below (see the `bottom` branch) -- so toggling
    // back and forth does not accumulate orphaned stretch items every
    // call. Only ever a spacer item at this point, never a widget (the
    // three real widgets are already detached above).
    while (QLayoutItem* item = m_mainLayout->takeAt(0)) {
        delete item;
    }

    if (m_blockModus) {
        // Feste Ansichten: die Tabelle fuellt, darunter der Eingabeblock
        // und seine Infozeile. Die (versteckte) Zeile bleibt im Layout.
        m_mainLayout->addWidget(m_feedTable, 1);
        if (!m_zeilenRest) {
            m_zeilenRest = new QWidget(this);
            m_zeilenRest->setFixedHeight(0);
        }
        m_zeilenRest->show();
        m_mainLayout->addWidget(m_zeilenRest);
        if (!m_blockVerliehen) {
            m_mainLayout->addWidget(m_block);
        }
        m_mainLayout->addWidget(m_statusLine);
        m_mainLayout->addWidget(m_entryRowScroll);
    } else if (bottom) {
        // Status strip FIRST (matching DXLog.net's own placement: one
        // status line above the whole grid, not sandwiched between the
        // last QSO and the entry row), then the table, then the entry
        // row directly against the table's own last row with nothing
        // between them -- operator, 2026-09-11: "die zeile muss genau
        // über dem 4 ten qso sein stehen, es sollte genau so aussehen,
        // wie ein qso." Top mode below keeps its original, unrelated
        // adjacency (status line between entry row and table) --
        // nobody asked to change that one. No stretch factor on the
        // table here (unlike Top mode) -- syncFeedTableHeight() below
        // caps it to exactly its own content height, and giving a
        // height-capped widget a nonzero stretch factor is a known Qt
        // box-layout quirk: the leftover-past-the-cap space can land in
        // the wrong place (observed: ABOVE the status line, not below
        // the entry row). A dedicated trailing stretch instead owns
        // 100% of the leftover, so it unambiguously ends up below the
        // entry row where it belongs.
        m_mainLayout->addWidget(m_statusLine);
        m_mainLayout->addWidget(m_feedTable);
        m_mainLayout->addWidget(m_entryRowScroll);
        m_mainLayout->addStretch(1);
    } else {
        m_mainLayout->addWidget(m_entryRowScroll);
        m_mainLayout->addWidget(m_statusLine);
        m_mainLayout->addWidget(m_feedTable, 1);
    }

    // Chat quick-send row: always last, in BOTH modes -- the drain loop
    // above took it out along with everything else (see that loop's own
    // comment; a QWidgetItem's deletion does not delete the widget it
    // wraps, matching how m_entryRowScroll/m_statusLine/m_feedTable
    // already survive this same re-add every call), so it must be
    // explicitly re-added here every time, not just once at construction.
    if (!m_chatZeileVerliehen) {
        m_mainLayout->addWidget(m_chatRow);
    }

    // Border only on the edge that actually touches the table -- see
    syncFeedTableHeight();
}

void UnifiedLogWidget::setChatInputDraft(const QString& text)
{
    m_chatInputEdit->setText(text);
    m_chatInputEdit->setFocus();
    m_chatInputEdit->selectAll();
}

void UnifiedLogWidget::applyColumnOrder(const QVector<int>& logicalOrder)
{
    QHeaderView* header = m_feedTable->horizontalHeader();
    // Move each logical column into its target VISUAL position, left to
    // right -- once position i is settled, every earlier position stays
    // put for the rest of the loop, so this converges to exactly
    // `logicalOrder` regardless of the header's current order (hidden
    // columns still occupy a visual slot, so they must be listed too;
    // see the two full-ColCount call sites in setViewMode() below).
    for (int targetVisual = 0; targetVisual < logicalOrder.size(); ++targetVisual) {
        const int logical = logicalOrder.at(targetVisual);
        const int currentVisual = header->visualIndex(logical);
        if (currentVisual != targetVisual) {
            header->moveSection(currentVisual, targetVisual);
        }
    }
}

void UnifiedLogWidget::setViewMode(ContestSettings::LogViewMode mode)
{
    // MainWindow::updateStatusBar() calls this UNCONDITIONALLY on every
    // CAT frequency/mode tick, on4kst/cluster connect events, etc. (see
    // its own doc comment: "cheap/idempotent when nothing actually
    // changed... needs no dirty-check") -- real, frequent, steady-state
    // traffic, not just an operator's own ⚙ click. The column-hide/
    // -order calls below already tolerated that (Qt no-ops a
    // setColumnHidden()/moveSection() to a value it already has), but
    // rebuildEntryRowLayout()/rebuildExchangeCell() do not: they tear
    // down and rebuild real, focused, mid-typing QLineEdits every time
    // they run. Without this guard, live CAT traffic reconstructs the
    // entry row's Callsign/exchange fields out from under the operator
    // continuously -- exactly the "ich kann nichts eingeben" bug this
    // guard fixes (2026-09-11): only a GENUINE mode change (or the very
    // first call, before m_entryRowLayoutBuilt is set) rebuilds them.
    const bool needsEntryRowRebuild = (mode != m_viewMode) || !m_entryRowLayoutBuilt;
    m_viewMode = mode;
    const bool dxLog = (mode == ContestSettings::LogViewMode::DxLogFullColumns);

    // Die laufende Nummer steht in BEIDEN Ansichten -- sie ist die
    // Orientierung im Log ("das wievielte QSO war das?"), nicht ein
    // Feinheit der Vollspalten-Ansicht. Martin, 2026-09-28: "es ist
    // keine chronologische nmer vorhanden."
    m_feedTable->setColumnHidden(ColSerial, !m_runningNumberVisible);
    // Die Bandspalte hängt nicht nur an der Ansicht: ein Contest mit
    // mehreren Bändern zeigt sie auch kompakt (siehe
    // setContestHasSeveralBands()). Ohne dieses ODER holte der nächste
    // CAT-Takt -- setViewMode() läuft bei jedem -- die Spalte sofort
    // wieder weg.
    m_feedTable->setColumnHidden(ColBand, !(dxLog || m_bandColumnWanted));
    m_feedTable->setColumnHidden(ColRstSent, !dxLog);
    m_feedTable->setColumnHidden(ColSerialSent, !dxLog);
    // ColRstRcvd/ColSerialGridRcvd are ALWAYS visible now, in BOTH view
    // modes -- no longer gated by dxLog. Operator, 2026-09-11: after
    // double-clicking Compact's old combined "Exch Emp." cell to fix a
    // grid and finding RST editable right along with it ("ich habe bei
    // 59 reingeklickt und der locator war in der gleichen raster"), the
    // received exchange is now ALWAYS shown split (RST separately from
    // Nr./Grid) -- see flags()/setData() above for why only
    // ColSerialGridRcvd is actually editable. ColExchRcvd (the old
    // combined cell) is correspondingly ALWAYS hidden now -- superseded
    // by the two split columns in every mode, not just DxLogFullColumns.
    // Exch Ges. (the SENT side) is unaffected -- it was never editable
    // in the first place (a read-only preview of what we sent), so it
    // keeps its original Compact-only/DxLog-split behaviour.
    m_feedTable->setColumnHidden(ColRstRcvd, false);
    m_feedTable->setColumnHidden(ColSerialGridRcvd, false);
    m_feedTable->setColumnHidden(ColExchSent, dxLog);
    m_feedTable->setColumnHidden(ColExchRcvd, true);
    // (The same set, as columnWantedByViewMode() -- fitColumnsToViewport()
    // below may still hide a give-way column on top of it.)

    if (dxLog) {
        // DXLog.net's own literal order: QSO# / Band / Zeit / Call /
        // Sent / Nr. / Rcvd / Nr./Grid -- then this widget's own extra
        // km/°/Status columns trailing (see setViewMode()'s doc comment
        // in the header for why those stay rather than being hidden).
        applyColumnOrder({ColSerial, ColBand, ColTime, ColCall, ColRstSent, ColSerialSent, ColRstRcvd,
                           ColSerialGridRcvd, ColKm, ColDeg, ColStatus, ColExchSent, ColExchRcvd});
    } else {
        // Compact's own order, with the received exchange now split the
        // same way DxLogFullColumns always showed it (ColRstRcvd/
        // ColSerialGridRcvd where the old combined ColExchRcvd used to
        // sit) -- ColExchRcvd trails, hidden, alongside the DXLog-only
        // Sent-side split columns Compact still doesn't use.
        applyColumnOrder({ColSerial, ColBand, ColTime, ColCall, ColExchSent, ColRstRcvd, ColSerialGridRcvd, ColKm,
                           ColDeg, ColStatus, ColRstSent, ColSerialSent, ColExchRcvd});
    }

    // The entry row is sized off these same columns (see
    // rebuildEntryRowLayout()'s own comment) -- resync it only on a
    // real mode change (see needsEntryRowRebuild's own comment above),
    // re-running the exchange sub-fields at their new group width
    // (preserving whatever the operator already typed) if any are
    // already built.
    // The visible column set just (potentially) changed -- refit the
    // widths to the viewport (see fitColumnsToViewport()) BEFORE the
    // entry row is (re)built off them.
    fitColumnsToViewport();
    if (needsEntryRowRebuild) {
        rebuildEntryRowLayout();
        if (!m_exchangeFields.isEmpty()) {
            rebuildExchangeCell(exchangeReceived());
        }
        m_entryRowLayoutBuilt = true;
        // Frisch gebaut heißt: in Standardbreiten, und die leere
        // QSO-Nummern-Zelle steht noch auf dem Zustand von vorher.
        // Erst das hier legt die Zeile auf die Spalten. Ohne den
        // Aufruf fing das Rufzeichenfeld nach einem Ansichtswechsel
        // bei 70 an, während seine Spalte bei 185 begann -- von der
        // Windows-CI im Rüttel-Prüfstand gefunden (2026-09-30). Auf
        // macOS fängt ein späterer Layout-Durchlauf es ein, deshalb
        // fiel es hier nie auf.
        //
        // Ein früherer Anlauf an derselben Stelle brach die
        // DXLog-Vollspalten (6 px Versatz). Das lag an der damaligen
        // Rechnung aus SPALTENBREITEN; seit applyEntryRowWidths() die
        // ABSTÄNDE der Spaltenpositionen nimmt, stimmt beides -- und
        // nur diese zweite Rechnung stimmt per Konstruktion, weil sich
        // Ränder, Gitterlinien und Rundungen sonst aufsummieren.
        //
        // Warum der Aufruf auf DIESEM Weg bisher nie lief: seine
        // Schranke prüft m_entryRowLayoutBuilt, und das wird erst in
        // der Zeile darüber gesetzt. Jeder Aufruf aus dem Neuaufbau
        // heraus verpuffte still; der else-Zweig unten rief ihn,
        // dieser nicht.
        //
        // Gemessen am 2026-10-28 (Qt 6.11.1, macOS): über acht
        // Panelbreiten, beide Ansichten, Nummer an und aus liefern
        // Breiten- und Positionsrechnung HIER denselben Wert -- die
        // Zeile ist auf macOS also folgenlos. Sie steht trotzdem, weil
        // die Positionsrechnung die verbindliche ist und es keinen
        // Grund gibt, dass ausgerechnet dieser Weg ohne sie auskommt.
        //
        // Sie ist NICHT die Erklärung für den Windows-Fehlschlag in
        // test_ruetteln: dort lagen Feld und Spalte 94 Punkte
        // auseinander, das ist eine ganze Spalte und keine Rundung.
        applyEntryRowWidths();
    } else {
        applyEntryRowWidths();
    }

    // "Other visible width" for Status's own fill
    // (syncStatusColumnWidth()) depends on the visible set too, so
    // resync now rather than waiting for the next panel resize.
    syncStatusColumnWidth();
}

int UnifiedLogWidget::rcvdGroupWidth() const
{
    // m_feedTable's received-exchange columns are ALWAYS the split
    // ColRstRcvd/ColSerialGridRcvd pair now, in BOTH view modes (see
    // setViewMode()'s own comment on always showing RST separately from
    // Nr./Grid) -- no more DxLogFullColumns-only branch here. The entry
    // row's own RST/Serial/Grid sub-fields size off this same total, or
    // the two stop lining up.
    return columnWidthFor(ColRstRcvd) + columnWidthFor(ColSerialGridRcvd);
}

void UnifiedLogWidget::rebuildEntryRowLayout()
{
    if (m_blockModus) {
        return; // die Eingabefelder wohnen gerade im Block
    }
    // Detach the persistent value widgets -- removeWidget() only
    // detaches (a safe no-op if the widget is not currently in the
    // layout, e.g. this method's very first call), their own state
    // (text, focus, signals) survives untouched.
    m_entryRowLayout->removeWidget(m_callsignEdit);
    m_entryRowLayout->removeWidget(m_exchangeFieldsHost);
    m_entryRowLayout->removeWidget(m_sentExchangeLabel);
    m_entryRowLayout->removeWidget(m_statusPillLabel);
    m_entryRowLayout->removeWidget(m_entryTimeLabel);
    m_entryRowLayout->removeWidget(m_entryKmLabel);
    m_entryRowLayout->removeWidget(m_entryDegLabel);

    // Delete every blank placeholder cell this method built last time --
    // the only kind of item still left in the layout at this point.
    m_entryRowBlanks.clear();
    QLayoutItem* item;
    while ((item = m_entryRowLayout->takeAt(0)) != nullptr) {
        delete item->widget();
        delete item;
    }

    const bool dxLog = (m_viewMode == ContestSettings::LogViewMode::DxLogFullColumns);

    // Every entry-row cell gets this SAME fixed height -- m_feedTable's
    // own default row height (defaultSectionSize(), which is defined
    // even with zero rows loaded, unlike rowHeight(0)). Operator,
    // 2026-09-11, pointing at a live screenshot: "die zeile mit 19.00
    // ist sehr klein, die darüber liegende viel größer" -- before this
    // fix, each cell's height came from its own natural (Qt-computed)
    // sizeHint, which for a frameless QLineEdit/QLabel at kFontSmall
    // collapsed noticeably SHORTER than the table's own real row height
    // -- so once real QSO rows exist above it, the entry row would
    // visibly not match them. Pinning every cell to the table's own
    // row height by construction removes that risk instead of hoping
    // two independent Qt sizeHint computations happen to agree.
    const int rowHeight = m_feedTable->verticalHeader()->defaultSectionSize();

    // Unknown until the QSO is actually logged -- Style::unknownDash(),
    // same convention every other "no data yet" cell in this codebase
    // uses (HAUSSTIL rule 7), not a fabricated value.
    const auto addBlank = [this, rowHeight](int width) {
        auto* label = new QLabel(Style::unknownDash(), m_entryRow);
        label->setFont(Style::monoFont(label->font(), Style::kFontBody));
        label->setStyleSheet(
            QStringLiteral("color: %1; background: transparent; border-right: 1px solid %2; padding: 0 %3px;")
                .arg(Style::kTextPrimary(), Style::kGridLine())
                .arg(kEntryRowHPadding));
        label->setFixedSize(width, rowHeight);
        m_entryRowLayout->addWidget(label);
        m_entryRowBlanks.append(label);
    };

    // Die Zelle der laufenden Nummer -- leer, denn das QSO gibt es noch
    // nicht (Zeit, Band und km/° darunter sind anders: die sind bekannt,
    // bevor geloggt wird). Sie hängt an der SICHTBARKEIT der Spalte,
    // nicht mehr an der Ansicht: seit die Nummer auch kompakt dasteht,
    // fehlte der Eingabezeile hier eine Zelle, und dadurch rutschte die
    // ganze Zeile um eine Spalte nach links gegen die Tabelle -- Martin,
    // 2026-09-28, mit Bild: "sollte alles in einer reihe sein".
    if (!m_feedTable->isColumnHidden(ColSerial)) {
        addBlank(columnWidthFor(ColSerial));
    }
    // Die Bandzelle, wo die Spalte steht: sie trägt das Band, auf dem
    // das nächste QSO landet. Sonst gäbe es im ganzen Fenster außer der
    // Fußzeile keine Stelle, die es sagt.
    m_entryBandLabel = nullptr;
    if (dxLog || m_bandColumnWanted) {
        auto* band = new QLabel(m_currentBand.isEmpty() ? Style::unknownDash() : m_currentBand, m_entryRow);
        band->setFont(Style::monoFont(band->font(), Style::kFontBody));
        band->setStyleSheet(
            QStringLiteral("color: %1; background: transparent; border-right: 1px solid %2; padding: 0 %3px;")
                .arg(Style::kTextPrimary(), Style::kGridLine())
                .arg(kEntryRowHPadding));
        band->setObjectName(QLatin1String(kEntryBandLabelObjectName));
        band->setFixedSize(columnWidthFor(ColBand), rowHeight);
        m_entryRowLayout->addWidget(band);
        m_entryBandLabel = band;
    }
    m_entryTimeLabel->setFixedSize(columnWidthFor(ColTime), rowHeight);
    m_entryRowLayout->addWidget(m_entryTimeLabel);

    m_callsignEdit->setFixedSize(columnWidthFor(ColCall), rowHeight);
    m_entryRowLayout->addWidget(m_callsignEdit);

    const int sentWidth = dxLog ? (columnWidthFor(ColRstSent) + columnWidthFor(ColSerialSent))
                                : columnWidthFor(ColExchSent);
    m_sentExchangeLabel->setFixedSize(sentWidth, rowHeight);
    m_entryRowLayout->addWidget(m_sentExchangeLabel);

    m_exchangeFieldsHost->setFixedSize(rcvdGroupWidth(), rowHeight);
    m_entryRowLayout->addWidget(m_exchangeFieldsHost);

    m_entryKmLabel->setFixedSize(columnWidthFor(ColKm), rowHeight);
    m_entryRowLayout->addWidget(m_entryKmLabel);
    m_entryDegLabel->setFixedSize(columnWidthFor(ColDeg), rowHeight);
    m_entryRowLayout->addWidget(m_entryDegLabel);

    m_entryRowLayout->addStretch(1);

    m_statusPillLabel->setFixedSize(kColumnWidths[ColStatus], rowHeight);
    m_entryRowLayout->addWidget(m_statusPillLabel);

    // With setWidgetResizable(false), QScrollArea does NOT resize its
    // contained widget to its sizeHint() the way a normal QLayout
    // parent would -- m_entryRow would otherwise stay at whatever
    // (possibly 0x0) size it last had, invisible inside the scroll
    // area's viewport. Height is fixed here (every cell is pinned to
    // `rowHeight`); WIDTH is handled by syncEntryRowWidth() below, since
    // it depends on the panel's current width, not just this layout.
    m_entryRowScroll->setFixedHeight(rowHeight);
    syncEntryRowWidth();
}

void UnifiedLogWidget::syncEntryRowWidth()
{
    // Operator, 2026-09-11, pointing at a widened "Log" panel: "die
    // abstände sind viel zu klein, rechts sind frei felder die nicht
    // gebraucht werden" -- kColumnWidths is a fixed pixel grid, so once
    // the panel is dragged wider than that grid's own total width, both
    // m_feedTable and this row used to just leave the extra width as
    // dead, grid-less space on the right. m_feedTable's own fix is
    // syncStatusColumnWidth() -- the last VISIBLE column (Status, in
    // both view modes, see setViewMode()'s own applyColumnOrder() calls)
    // grows to fill the panel, capped at kStatusColumnMaxWidth (same-day
    // follow-up, once an UNCAPPED fill just moved the "looks like dead
    // space" complaint into a real column: "benötigen wir die letzte
    // spalte im log?"). This mirrors that exact capped behaviour for the
    // entry row's own Status cell, so the two stay column-aligned at any
    // panel width instead of only agreeing up to kColumnWidths' own
    // fixed total.
    //
    // `baseWidth` is "every cell except Status", derived from the
    // status label's OWN current width rather than a separately tracked
    // constant -- self-correcting across repeated calls (Compact vs.
    // DxLogFullColumns already have different base totals via
    // rebuildEntryRowLayout()'s own dxLog branch, so there is no single
    // constant to subtract here anyway).
    if (m_blockModus) {
        return;
    }
    const int viewportWidth = m_feedTable->viewport()->width();
    const int baseWidth = m_entryRow->sizeHint().width() - m_statusPillLabel->width();
    const int statusWidth = qBound(kColumnWidths[ColStatus], viewportWidth - baseWidth, kStatusColumnMaxWidth);
    const int rowHeight = m_feedTable->verticalHeader()->defaultSectionSize();
    m_statusPillLabel->setFixedSize(statusWidth, rowHeight);
    // Die Zeile bekommt die Breite des RASTERS, nicht einen sizeHint.
    //
    // sizeHint() kommt aus einem Zwischenspeicher, den Qt erst beim
    // naechsten Durchlauf erneuert. Nach einem Spaltenwechsel steht
    // dort die alte, kleinere Summe -- und ein resize() darauf macht
    // die Zeile schmaler als ihre eigenen Zellen. Ein QHBoxLayout
    // staucht dann, auch ueber setFixedSize() hinweg, und verteilt die
    // fehlenden Bildpunkte auf die Zellen davor: das Rufzeichenfeld
    // steht ein paar Bildpunkte links von seiner Spalte.
    //
    // Gemessen am 2026-10-25 (Panelbreite 500, Nummer aus): Zeile 322
    // breit, Layout braucht 540. Auf Windows traf es auch breitere
    // Panels -- „Rufzeichenfeld bei 152, Spalte bei 154" im
    // Ruettel-Prueflauf.
    //
    // Die Spaltenpositionen der Tabelle sind dagegen immer aktuell:
    // sie kommen vom QHeaderView, nicht aus einem Layout-Cache. Ihre
    // rechte Kante ist genau die Breite, die die Zeile braucht.
    QHeaderView* rasterKopf = m_feedTable->horizontalHeader();
    int rasterBreite = 0;
    for (int c = 0; c < ColCount; ++c) {
        if (m_feedTable->isColumnHidden(c)) { continue; }
        rasterBreite = qMax(rasterBreite, rasterKopf->sectionPosition(c) + m_feedTable->columnWidth(c));
    }
    m_entryRow->resize(qMax(rasterBreite, m_entryRow->sizeHint().width()),
                       m_entryRow->sizeHint().height());
}

void UnifiedLogWidget::setEntryWarning(const QString& text)
{
    if (m_entryWarning == text) {
        return;
    }
    m_entryWarning = text;
    updateStatusLine();
}

void UnifiedLogWidget::updateStatusLine()
{
    // LogTableModel keeps its own ascending (oldest-first, ORDER BY id
    // ASC) order (see UnifiedFeedModel::rebuild()'s own comment on this
    // same fact) -- the last row is therefore the most recently logged
    // QSO for ordinary live entry (a bulk historical import could in
    // principle insert out of chronological order, but there is no such
    // import path in this codebase today).
    if (!m_dupeDetail.isEmpty()) {
        // While the entry row says DUPE, this strip says WHICH QSO --
        // number, time (UTC), band -- operator, 2026-09-21: "sollte ein
        // dupe kommen soll sofort die nummer stehen, mit der ich
        // geloggt habe, inkl. uhrzeit".
        m_lastQsoLabel->setStyleSheet(
            QStringLiteral("color: %1; background: transparent;").arg(Style::kAmberWarn()));
        m_lastQsoLabel->setText(m_dupeDetail);
    } else if (!m_entryWarning.isEmpty()) {
        // Der getippte Locator widerspricht dem, unter dem die Station
        // bekannt ist. Bernstein wie beim Dupe: es ist keine Sperre,
        // sondern ein Hinweis -- vielleicht ist sie umgezogen, dann
        // stimmt der neue.
        m_lastQsoLabel->setStyleSheet(
            QStringLiteral("color: %1; background: transparent;").arg(Style::kAmberWarn()));
        m_lastQsoLabel->setText(m_entryWarning);
    } else if (!m_dxInfoLine.isEmpty()) {
        // Während ein Rufzeichen dasteht, zählt, was über diese Station
        // bekannt ist -- Land, Richtung, Entfernung, Sonne dort (siehe
        // core/DxInfo.h). Der zuletzt geloggte QSO kommt zurück, sobald
        // das Feld wieder leer ist.
        m_lastQsoLabel->setStyleSheet(
            QStringLiteral("color: %1; background: transparent;").arg(Style::kTextSecondary()));
        m_lastQsoLabel->setText(m_dxInfoLine);
    } else if (m_logModel && m_logModel->rowCount() > 0) {
        m_lastQsoLabel->setStyleSheet(
            QStringLiteral("color: %1; background: transparent;").arg(Style::kTextSecondary()));
        const QsoRecord& last = m_logModel->recordAt(m_logModel->rowCount() - 1);
        const QDateTime loggedAt = QDateTime::fromString(last.timestampUtc, Qt::ISODate);
        const QString timeText = loggedAt.isValid()
            ? loggedAt.toUTC().time().toString(QStringLiteral("HH:mm:ss")) + QStringLiteral("Z")
            : last.timestampUtc;
        m_lastQsoLabel->setText(QStringLiteral("Letzter QSO: %1  %2").arg(last.callsign, timeText));
    } else {
        m_lastQsoLabel->setStyleSheet(
            QStringLiteral("color: %1; background: transparent;").arg(Style::kTextSecondary()));
        // Unknown is a dash, not a blank/zero-QSO placeholder -- HAUSSTIL
        // rule 7. Genuinely true before the first QSO of a fresh contest
        // is logged.
        m_lastQsoLabel->setText(QStringLiteral("Letzter QSO: %1").arg(Style::unknownDash()));
    }
    m_operatingModeLabel->setText(operatingModeStatusText(m_operatingMode));

    // Die festen Ansichten haben keine Statuszeile im Bild; sie kommt
    // nur, wenn ein Filter Zeilen verbirgt oder etwas zur Eingabe zu
    // sagen ist. Der Betriebsmodus steht unten rechts im Fenster.
    const bool bild = bildAktiv();
    const bool dupeSteht = bild && !m_dupeKurz.isEmpty() && !m_dupeDetail.isEmpty();
    m_operatingModeLabel->setVisible(!bild);
    const bool hinweis = !m_entryWarning.isEmpty() || (!m_dupeDetail.isEmpty() && !dupeSteht);
    m_lastQsoLabel->setVisible(!bild || hinweis);
    m_statusLine->setVisible(!bild || hinweis || !m_filterNoticeLabel->isHidden());
}

void UnifiedLogWidget::onCallsignTextChanged()
{
    if (m_blockModus) {
        updateStatusPill(m_dupe);
    }
    m_callsignLookupTimer->start();
    emit callsignTyped(callsign());
}

void UnifiedLogWidget::setDxInfoLine(const QString& text)
{
    if (m_dxInfoLine == text) {
        return;
    }
    m_dxInfoLine = text;
    updateStatusLine();
}

void UnifiedLogWidget::onCallsignLookupTimeout()
{
    const QString call = callsign();
    if (!call.isEmpty()) {
        emit callsignLookupRequested(call);
    }
}

void UnifiedLogWidget::handleFeedRowClicked(const QModelIndex& index)
{
    if (!index.isValid()) {
        return;
    }
    if (index.column() == ColStatus) {
        // Die Status-Zelle einer Log-Zeile, angeklickt: die Gültigkeit
        // umschalten (siehe historyInvalidToggleRequested in
        // UnifiedLogWidget.h).
        const int qsoId = m_feedModel->historyQsoIdForRow(index.row());
        if (qsoId >= 0) {
            emit historyInvalidToggleRequested(qsoId);
        }
    }
}

void UnifiedLogWidget::rebuildFeedRows()
{
    syncFeedTableHeight();
    // A newly logged QSO must be on screen -- the operator's own 7-QSO
    // log (2026-09-21) sat scrolled to the top, the newest row hidden
    // below the fold. Only when the history row count changes (a log
    // or a filter), never on the spot/chat churn that also rebuilds
    // this model several times a minute, so manual scrolling is never
    // fought.
    // Queued: the layout pass that sizes the table to the panel runs
    // after this rebuild, and scrollTo() must see the final viewport.
    const int historyRows = m_feedModel->historyRowCount();
    if (historyRows != m_lastHistoryRowCount) {
        m_lastHistoryRowCount = historyRows;
        if (historyRows > 0) {
            QTimer::singleShot(0, this, [this] {
                const int rows = m_feedModel->historyRowCount();
                if (rows > 0) {
                    m_feedTable->scrollTo(m_feedModel->index(rows - 1, ColCall), QAbstractItemView::EnsureVisible);
                }
            });
        }
    }
}

void UnifiedLogWidget::focusCallsign()
{
    m_callsignEdit->setFocus();
}

void UnifiedLogWidget::zurNeuestenZeile()
{
    // Erst wenn die neue Hoehe steht.
    QTimer::singleShot(0, this, [this] {
        const int rows = m_feedModel->historyRowCount();
        if (rows > 0) {
            m_feedTable->scrollTo(m_feedModel->index(rows - 1, ColCall), QAbstractItemView::EnsureVisible);
        }
    });
}

void UnifiedLogWidget::syncFeedTableHeight()
{
    if (!m_blockModus && m_entryRowPosition != ContestSettings::LogEntryRowPosition::Top) {
        // Bottom mode: hug exactly the table's current row content so
        // the entry row sits directly against the table's own last row
        // -- no trailing blank table area (m_feedTable's default
        // Expanding size policy otherwise claims the whole panel,
        // pushing the entry row all the way to the panel's bottom edge
        // regardless of how few rows are actually logged) -- operator,
        // 2026-09-11: "viel zu weit unten, direkt unterhalb die nächste
        // zeile." Recomputed on every model change (new QSO, new
        // candidate) and on every setEntryRowPosition() call.
        int height = m_feedTable->frameWidth() * 2;
        const int rowCount = m_feedModel->rowCount();
        for (int row = 0; row < rowCount; ++row) {
            height += m_feedTable->rowHeight(row);
        }
        m_feedTable->setMaximumHeight(qMax(height, 0));
        return;
    }
    // Top mode: unconstrained, exactly as before this method existed --
    // the table expands to fill the panel; the entry row sits above it
    // and is unaffected by how much of the panel the table fills.
    m_feedTable->setMaximumHeight(QWIDGETSIZE_MAX);
}


void UnifiedLogWidget::setFieldAutoFilled(QLineEdit* field, bool autoFilled)
{
    field->setStyleSheet(m_blockModus ? blockFeldStil(autoFilled) : flatFieldStyle(autoFilled));
    // A dynamic property, not just the stylesheet, so applyRstDefaults()
    // below can ask "is this field still showing an auto-filled value"
    // later (e.g. from a mode change) without depending on parsing its
    // own stylesheet string back out.
    field->setProperty("autoFilled", autoFilled);
}

bool UnifiedLogWidget::isFieldAutoFilled(const QLineEdit* field)
{
    return field->property("autoFilled").toBool();
}

void UnifiedLogWidget::applyRstDefaults()
{
    for (const ContestDefinition::ExchangeField& field : m_exchangeFields) {
        if (field.type != QStringLiteral("rst")) {
            continue;
        }
        QLineEdit* edit = m_exchangeEditsByKey.value(field.key, nullptr);
        if (!edit) {
            continue;
        }
        // Only ever replaces an empty field or one still showing its
        // own previous auto-filled value -- an operator's own typed RST
        // is never silently overwritten by a later mode change, same
        // "auto-filled, still overridable" convention grid/serial
        // autofill already use (applyKnownExchange() above).
        if (edit->text().isEmpty() || isFieldAutoFilled(edit)) {
            edit->setText(defaultRstForMode(m_currentMode));
            setFieldAutoFilled(edit, true);
        }
    }
}

void UnifiedLogWidget::padSerialField(QLineEdit* field) const
{
    // The received-number field shows "004" the moment the operator
    // leaves it (Space/Tab), not just once the QSO is in the table --
    // see paddedSerial(). Only the auto-increment ("int") field, only a
    // plain number.
    for (int i = 0; i < m_exchangeEdits.size() && i < m_exchangeFields.size(); ++i) {
        if (m_exchangeEdits.at(i) != field || !m_exchangeFields.at(i).autoIncrement) {
            continue;
        }
        bool isNumber = false;
        const int number = field->text().trimmed().toInt(&isNumber);
        if (isNumber && number > 0) {
            field->setText(paddedSerial(number));
        }
    }
}

QLineEdit* UnifiedLogWidget::nextRelevantField(QLineEdit* current) const
{
    QVector<QLineEdit*> relevant;
    relevant.append(m_callsignEdit);
    for (int i = 0; i < m_exchangeEdits.size(); ++i) {
        // DXLog.net: "[Space] to step through relevant entry fields" --
        // RST is excluded, it is "rarely changed" per that same docs
        // page.
        if (i < m_exchangeFields.size() && m_exchangeFields.at(i).type == QStringLiteral("rst")) {
            continue;
        }
        relevant.append(m_exchangeEdits.at(i));
    }
    const int idx = relevant.indexOf(current);
    if (idx < 0 || idx + 1 >= relevant.size()) {
        return nullptr;
    }
    return relevant.at(idx + 1);
}

QLineEdit* UnifiedLogWidget::nextFieldForTab(QLineEdit* current) const
{
    // Was "every field, RST included" per DXLog.net's own documented
    // [Tab] behaviour -- overridden by the operator directly, 2026-09-11
    // ("der cursor spring zu 59, was unwichtig ist, dies sollte
    // übersprungen werden"): RST is skipped here too now, same as
    // [Space]'s own nextRelevantField() -- the value is essentially
    // always "59"/"599" from applyRstDefaults() and only rarely needs a
    // manual override, which is still reachable by clicking directly
    // into the field with the mouse.
    QVector<QLineEdit*> relevant;
    relevant.append(m_callsignEdit);
    for (int i = 0; i < m_exchangeEdits.size(); ++i) {
        if (i < m_exchangeFields.size() && m_exchangeFields.at(i).type == QStringLiteral("rst")) {
            continue;
        }
        relevant.append(m_exchangeEdits.at(i));
    }
    const int idx = relevant.indexOf(current);
    if (idx < 0 || idx + 1 >= relevant.size()) {
        return nullptr;
    }
    return relevant.at(idx + 1);
}

bool UnifiedLogWidget::eventFilter(QObject* watched, QEvent* event)
{
    if (m_block && watched == m_block && event->type() == QEvent::Resize) {
        ordneBlock();
        return false;
    }
    if (watched == m_feedTable && event->type() == QEvent::Resize) {
        passeZeilenRestAn();
        return false;
    }
    if (watched == m_feedTable->viewport() && event->type() == QEvent::Resize && m_entryRowLayoutBuilt) {
        if (fitColumnsToViewport()) {
            applyEntryRowWidths();
        } else {
            syncEntryRowWidth();
        }
        syncStatusColumnWidth();
        return false;
    }
    if (event->type() == QEvent::KeyPress) {
        auto* keyEvent = static_cast<QKeyEvent*>(event);
        if ((keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter)
            && (keyEvent->modifiers() & ~Qt::KeypadModifier) == Qt::NoModifier) {
            if (qobject_cast<QLineEdit*>(watched)) {
                // Straight to logRequested(), not via QLineEdit::
                // returnPressed: that signal stays silent while a
                // validator reports Intermediate -- an EMPTY Nr. field
                // under its QIntValidator -- which made Enter dead in
                // exactly the field the incomplete-exchange check moves
                // the focus to (2026-09-21, seen live: the second Enter
                // that is meant to log anyway did nothing).
                emit logRequested();
                return true;
            }
        }
        if (keyEvent->key() == Qt::Key_Space && keyEvent->modifiers() == Qt::NoModifier) {
            if (auto* current = qobject_cast<QLineEdit*>(watched)) {
                // Nur dort, wo ein Leerzeichen nachweislich sinnlos ist:
                // Rufzeichen, RST, Nummer, CQ-Zone, Locator. Ein FREIES
                // Textfeld braucht es ("St. Veit", "OE 05"), und genau
                // als "text" legt der Regeleditor neue Austauschfelder
                // an (ContestRulesEditor.cpp) -- dort war ein
                // Leerzeichen vorher nicht einzutippen. Ein Typ, den
                // dieses Programm nicht kennt, zählt als Text: er hat
                // auch keinen Validator, ist also ein freies Feld.
                static const QSet<QString> kSpaceJumpsOn = {
                    QStringLiteral("int"), QStringLiteral("cqzone"),
                    QStringLiteral("grid6"), QStringLiteral("rst"),
                };
                const QVariant fieldType = current->property(kFieldTypeProperty);
                // Kein Typ am Feld = das Rufzeichenfeld, dort springt
                // die Leertaste wie eh und je.
                if (fieldType.isValid() && !kSpaceJumpsOn.contains(fieldType.toString())) {
                    return QWidget::eventFilter(watched, event);
                }
                padSerialField(current);
                if (QLineEdit* next = nextRelevantField(current)) {
                    next->setFocus();
                    next->selectAll();
                }
                // Consumed unconditionally (even at the last relevant
                // field, where there is nowhere left to go) -- a space
                // character is never meaningful in a callsign, RST,
                // serial or grid square, so there is nothing useful for
                // the QLineEdit itself to do with this keystroke either
                // way.
                return true;
            }
        }
        if (keyEvent->key() == Qt::Key_Tab && keyEvent->modifiers() == Qt::NoModifier) {
            if (auto* current = qobject_cast<QLineEdit*>(watched)) {
                padSerialField(current);
                if (QLineEdit* next = nextFieldForTab(current)) {
                    next->setFocus();
                    next->selectAll();
                    return true;
                }
                // At the last field (Grid, normally) -- fall through to
                // Qt's own default Tab handling instead of trapping
                // focus inside the entry row.
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void UnifiedLogWidget::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    // Guard against the handful of resize events Qt fires while this
    // widget's own children are still being constructed (before
    // setViewMode()'s first call has built the entry row at all).
    if (m_entryRowLayoutBuilt) {
        if (fitColumnsToViewport()) {
            applyEntryRowWidths();
        } else {
            syncEntryRowWidth();
        }
        syncStatusColumnWidth();
    }
}

} // namespace Contestprogramm

#include "UnifiedLogWidget.moc"
