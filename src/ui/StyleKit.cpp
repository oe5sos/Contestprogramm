#include "ui/StyleKit.h"

#include <QApplication>
#include <QColor>
#include <QHash>
#include <QPalette>
#include <QStringList>
#include <QWidget>

#include <algorithm>
#include <array>

// Außerhalb jedes Namensraums, so verlangt es Qt für eine Ressource in
// einer statischen Bibliothek.
static void ladeStilRessourcen()
{
    Q_INIT_RESOURCE(style);
}

namespace Contestprogramm::Style {

namespace {

// One full theme's worth of color values, in the exact declaration
// order the kXxx() functions below read them back in. A plain array of
// hex-string fields (not a named struct) -- adding/reordering a color
// only ever needs touching this one block plus the matching kXxx()
// getter, the same "one place per value" shape the rest of this file
// already follows.
enum ColorIndex {
    IdxAppBg, IdxPanelBg, IdxPanelHeadTop, IdxPanelHeadMid, IdxPanelHeadBot, IdxTitleBorder, IdxBorder, IdxBorderSubtle, IdxButtonBg, IdxButtonHover,
    IdxTextPrimary, IdxTextSecondary, IdxTextTertiary, IdxTextScale, IdxTextInactive,
    IdxBlueBg, IdxBlueBorder, IdxBlueText,
    IdxAmberText, IdxAmberDim, IdxAmberWarn, IdxAmberBg, IdxAmberBorder,
    IdxGreenBg, IdxGreenText, IdxGreenBorder,
    IdxRedBg, IdxRedText, IdxRedBorder,
    IdxBadgeOkBg, IdxBadgeOffBg, IdxBadgeWarnBg,
    IdxInsetBg, IdxInsetBorder, IdxGroove,
    IdxStatusBarBg, IdxStatusBarBorder,
    IdxInstrumentFace, IdxInstrumentGlowHi, IdxInstrumentGlowLo,
    IdxAccent, IdxPlateTop, IdxPlateBot,
    IdxSelTop, IdxSelBot, IdxSelBorder, IdxSelText,
    IdxColorCount,
};

using Palette = std::array<const char*, IdxColorCount>;

// Bernstein: the original, still-default palette -- every value here is
// byte-for-byte the same literal this file shipped with before themes
// existed (see StyleKit.h's own class comment for where these came
// from). Gruen (below) is the one alternative; the 2026-09-12/13
// Gelb/Blau/Graphit palettes were removed 2026-09-21 at the operator's
// request ("nur 2 varianten anbieten"), see core/ColorTheme.h.
constexpr Palette kPaletteBernstein = {
    // PanelHeadTop/Mid/Bot/TitleBorder corrected 2026-09-14 to Longpath's
    // exact StyleConstants.h kTitleGradTop/Mid/Bot/kTitleBorder literals
    // (#26262b / #1c1c20 / #141417 / #0d0d0f) -- the earlier #16161a/
    // #111113 two-stop pair was an invented approximation, not a byte-
    // for-byte copy, and Bernstein is specifically the theme meant to be
    // pixel-identical to real Longpath.
    "#08080a", "#0c0c0e", "#26262b", "#1c1c20", "#141417", "#0d0d0f", "#2c2c31", "#1f1f23", "#1a1a1e", "#26262b",
    "#dcdce1", "#a6a6ac", "#909096", "#7e7e85", "#58585e",
    "#3576e0", "#2a5fbe", "#ffffff",
    "#d8a55f", "#6b5630", "#a8853f", "#33280f", "#6b5426",
    "#1c3a2a", "#6fa384", "#2c5c44",
    "#7a2c2e", "#f0dcdc", "#a86b6d",
    "#212b27", "#18181a", "#372c1d",
    "#050507", "#232329", "#1f1f23",
    "#0a0a0c", "#1f1f23",
    "#f2f2ec", "#817b5c", "#47463b",
    "#4a7ba8", "#17171b", "#0e0e10",
    "#131317", "#0d0d10", "#55555e", "#f0f0f4",
};

// Gruen -- operator, 2026-09-21: "dieses farbeschema bitte zusätzlich
// einbauen", from a screenshot of a dark web page he sent as the
// example (charcoal page, lighter chips, near-white text, ONE green
// accent for the day bar/route line/legend, amber only for the small
// pass markers and the "ZUGABE" callout). Values sampled from that
// screenshot, not invented: page #1c2024, chips #272f35, rule
// #343a3f, text #e6ebe9 / #a6acae / #757b7d, green #309a68, green
// area fill #243c34, amber #c0881c. Role mapping: the "amber"
// (measured/highlight) slots carry the green -- that is what makes
// the header accent bar, the readings and the rate tiles look like
// his page -- while kAmberWarn keeps a real amber so a warning still
// reads as a warning; blue stays blue for the interactive/commanded
// family so a commanded rotor target and a worked station never share
// a hue; kGreenText (OK/worked) is a lighter mint than the accent
// green for the same reason. Insets are LIGHTER than the panel here
// (his chips are raised cards), the opposite of Bernstein's recessed
// #050507 -- deliberate, it is the page's own layering.
constexpr Palette kPaletteGruen = {
    "#16191c", "#1c2024", "#2a3238", "#222a2f", "#1c2327", "#121618", "#343a3f", "#2b3237", "#262e33", "#313a40",
    "#e6ebe9", "#a8aeb0", "#8b9295", "#757b7d", "#555c60",
    "#3f86e0", "#2f6cc0", "#ffffff",
    "#38ac74", "#256a4a", "#c9901f", "#243c34", "#2f6b4f",
    "#1e4a38", "#86cfa6", "#2f7a58",
    "#6e2a2c", "#f2dcdc", "#a8666a",
    "#1f3a30", "#1e2428", "#3a2e14",
    "#262e33", "#2f373c", "#262d32",
    "#16191c", "#2b3237",
    "#eef3f0", "#6f8a7c", "#3a4a42",
    "#38ac74", "#22272c", "#1a1e22",
    "#171b1f", "#121619", "#5a646a", "#f2f6f4",
};

const Palette& paletteFor(ColorTheme theme)
{
    switch (theme) {
    case ColorTheme::Gruen:
        return kPaletteGruen;
    case ColorTheme::Bernstein:
        break;
    }
    return kPaletteBernstein;
}

// The one piece of mutable global state this file has -- deliberately
// a plain variable, not a QSettings-backed or signal-emitting object:
// MainWindow owns persistence (ContestSettings::colorTheme) and live-
// repaint (applyColorTheme()) already, so this only needs to be "the
// value every kXxx() call reads right now."
ColorTheme g_activeTheme = ColorTheme::Bernstein;

QString colorAt(ColorIndex idx)
{
    return QString::fromLatin1(paletteFor(g_activeTheme)[idx]);
}

} // namespace

void setActiveTheme(ColorTheme theme)
{
    g_activeTheme = theme;
}

ColorTheme activeTheme()
{
    return g_activeTheme;
}

QString kAppBg() { return colorAt(IdxAppBg); }
QString kPanelBg() { return colorAt(IdxPanelBg); }
QString kPanelHeadTop() { return colorAt(IdxPanelHeadTop); }
QString kPanelHeadMid() { return colorAt(IdxPanelHeadMid); }
QString kPanelHeadBot() { return colorAt(IdxPanelHeadBot); }
QString kTitleBorder() { return colorAt(IdxTitleBorder); }
QString kBorder() { return colorAt(IdxBorder); }
QString kBorderSubtle() { return colorAt(IdxBorderSubtle); }
QString kButtonBg() { return colorAt(IdxButtonBg); }
QString kButtonHover() { return colorAt(IdxButtonHover); }

QString kTextPrimary() { return colorAt(IdxTextPrimary); }
QString kTextSecondary() { return colorAt(IdxTextSecondary); }
QString kTextTertiary() { return colorAt(IdxTextTertiary); }
QString kTextScale() { return colorAt(IdxTextScale); }
QString kTextInactive() { return colorAt(IdxTextInactive); }

QString kBlueBg() { return colorAt(IdxBlueBg); }
QString kBlueBorder() { return colorAt(IdxBlueBorder); }
QString kBlueText() { return colorAt(IdxBlueText); }

QString kAmberText() { return colorAt(IdxAmberText); }

QString kMentionMagenta()
{
    // Helligkeit vom Haupttext übernehmen: auf einem dunklen Thema
    // muss die Farbe hell genug sein, auf einem hellen dunkel genug.
    const QColor text(kTextPrimary());
    const int l = text.lightness();
    // Kräftig genug, um zwischen grauen Zeilen sofort aufzufallen,
    // aber nicht vollgesättigt -- das flimmert auf Schrift.
    return QColor::fromHsl(310, 200, std::clamp(l, 115, 170)).name();
}

QString bandTint(const QString& band)
{
    // Grad Abstand zum Akzentton des Themas, nicht absolute Farbtöne:
    // das niedrigste Band trägt den Akzentton selbst, die höheren
    // laufen im Kreis davon weg. Elf Bänder wollen elf unterscheidbare
    // Töne, also wird der Kreis weit ausgenutzt -- benachbarte Bänder
    // liegen aber nie dichter als 20 Grad beieinander.
    static const QHash<QString, int> kOffsets{
        {QStringLiteral("1.8"), -20},  {QStringLiteral("3.5"), 0},    {QStringLiteral("7"), 35},
        {QStringLiteral("10"), 70},    {QStringLiteral("14"), 105},   {QStringLiteral("18"), 130},
        {QStringLiteral("21"), 150},   {QStringLiteral("24"), 185},   {QStringLiteral("28"), 225},
        {QStringLiteral("50"), 260},   {QStringLiteral("70"), 290},
    };
    const auto it = kOffsets.constFind(band.trimmed());
    if (it == kOffsets.constEnd()) {
        return QString();
    }
    const QColor accent(kAmberText());
    int hue = accent.hslHue();
    if (hue < 0) {
        // Ein grauer Akzent hat keinen Ton -- dann von Bernstein aus.
        hue = 40;
    }
    hue = (hue + it.value() % 360 + 360) % 360;
    // Gedämpfter als der Akzent (die Zelle soll nicht schreien) und so
    // hell wie der normale Text, damit sie auf derselben dunklen
    // Fläche gleich gut lesbar ist.
    const int saturation = qBound(70, accent.hslSaturation() * 3 / 4, 160);
    const int lightness = qBound(130, QColor(kTextPrimary()).lightness() - 55, 205);
    return QColor::fromHsl(hue, saturation, lightness).name();
}
QString kAmberDim() { return colorAt(IdxAmberDim); }
QString kAmberWarn() { return colorAt(IdxAmberWarn); }
QString kAmberBg() { return colorAt(IdxAmberBg); }
QString kAmberBorder() { return colorAt(IdxAmberBorder); }

QString kGreenBg() { return colorAt(IdxGreenBg); }
QString kGreenText() { return colorAt(IdxGreenText); }
QString kGreenBorder() { return colorAt(IdxGreenBorder); }

QString kRedBg() { return colorAt(IdxRedBg); }
QString kRedText() { return colorAt(IdxRedText); }
QString kRedBorder() { return colorAt(IdxRedBorder); }

QString kBadgeOkBg() { return colorAt(IdxBadgeOkBg); }
QString kBadgeOffBg() { return colorAt(IdxBadgeOffBg); }
QString kBadgeWarnBg() { return colorAt(IdxBadgeWarnBg); }

QString kInsetBg() { return colorAt(IdxInsetBg); }
QString kInsetBorder() { return colorAt(IdxInsetBorder); }
QString kGroove() { return colorAt(IdxGroove); }

QString kStatusBarBg() { return colorAt(IdxStatusBarBg); }
QString kStatusBarBorder() { return colorAt(IdxStatusBarBorder); }

QString kInstrumentFace() { return colorAt(IdxInstrumentFace); }
QString kInstrumentGlowHi() { return colorAt(IdxInstrumentGlowHi); }
QString kInstrumentGlowLo() { return colorAt(IdxInstrumentGlowLo); }

QString kAccent() { return colorAt(IdxAccent); }
QString kPlateTop() { return colorAt(IdxPlateTop); }
QString kPlateBot() { return colorAt(IdxPlateBot); }
QString kSelTop() { return colorAt(IdxSelTop); }
QString kSelBot() { return colorAt(IdxSelBot); }
QString kSelBorder() { return colorAt(IdxSelBorder); }
QString kSelText() { return colorAt(IdxSelText); }
QString kGridLine() { return colorAt(IdxBorderSubtle); }

QFont capsFont(const QFont& base, int px)
{
    QFont f = base;
    f.setPixelSize(px);
    f.setWeight(QFont::DemiBold);
    f.setCapitalization(QFont::AllUppercase);
    f.setLetterSpacing(QFont::AbsoluteSpacing, px * kCapsTracking);
    return f;
}

namespace {
// Eine Liste, zwei Wege hinaus: monoFont() fuer QFont, monoFontFamilyCss()
// fuer die wenigen Stellen, die eine Schrift in Rich Text setzen muessen.
QStringList monoFamilies()
{
    // Menlo zuerst, wie Longpath: "SF Mono" ist auf dem Mac nicht als
    // Familie ansprechbar (dort nachgezählt, 2026-10-06) und steht nur
    // noch als Ausweich dahinter -- vorn kostete es eine Qt-Warnung.
    return {QStringLiteral("Menlo"), QStringLiteral("SF Mono"), QStringLiteral("Consolas"),
            QStringLiteral("Cascadia Mono"), QStringLiteral("DejaVu Sans Mono"),
            QStringLiteral("Liberation Mono"), QStringLiteral("Courier New")};
}
} // namespace

QString monoFontFamilyCss()
{
    QStringList quoted;
    for (const QString& family : monoFamilies()) {
        quoted << QStringLiteral("\"%1\"").arg(family);
    }
    quoted << QStringLiteral("monospace");
    return quoted.join(QStringLiteral(", "));
}

QFont monoFont(const QFont& base, int px, QFont::Weight weight)
{
    QFont f = base;
    f.setPixelSize(px);
    f.setWeight(weight);
    // Menlo auf dem Mac, wie Longpath; Consolas/Cascadia unter Windows,
    // DejaVu/Liberation unter Linux -- alle 0,55 bis 0,6 em breit, damit
    // die gemessenen Spaltenbreiten (RotorWidget.cpp, kReadoutMinWidth)
    // überall halten.
    f.setFamilies(monoFamilies());
    f.setStyleHint(QFont::Monospace);
    f.setFixedPitch(true);
    return f;
}

QString unknownDash()
{
    return QStringLiteral("——");
}

QString shiftL(const QColor& base, int deltaL)
{
    QColor c = base.toHsl();
    const int l = std::clamp(c.lightness() + deltaL, 0, 255);
    c.setHsl(c.hslHue(), c.hslSaturation(), l, c.alpha());
    return c.name();
}

QString raisedFill(const QString& baseHex, int lift, int drop)
{
    const QColor base = QColor(baseHex);
    return QStringLiteral(
        "qlineargradient(x1:0, y1:0, x2:0, y2:1,"
        " stop:0 %1, stop:0.55 %2, stop:1 %3)")
        .arg(shiftL(base, lift), base.name(), shiftL(base, -drop));
}

QString sunkenFill(const QString& baseHex, int deepen, int lift)
{
    const QColor base = QColor(baseHex);
    return QStringLiteral(
        "qlineargradient(x1:0, y1:0, x2:0, y2:1,"
        " stop:0 %1, stop:1 %2)")
        .arg(shiftL(base, -deepen), shiftL(base, lift));
}

namespace {

// Die Bausteine von Longpaths Hausstil ("Glas & Tiefe"), aus den Farben
// des aktiven Themas gerechnet wie dort in StyleConstants.h.
QString glassShade() { return QStringLiteral("rgba(0, 0, 0, 160)"); }
QString glassLight() { return QStringLiteral("rgba(255, 255, 255, 18)"); }
QString edgeLight() { return shiftL(QColor(kBorder()), 12); }
QString edgeDark() { return shiftL(QColor(kBorder()), -14); }

QString verlauf(const QString& oben, const QString& unten)
{
    return QStringLiteral("qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %1, stop:1 %2)")
        .arg(oben, unten);
}

QString buttonBlock()
{
    // Erhaben: Verlauf, Lichtkante oben, dunkle Kante unten; gedrückt
    // kippt der Verlauf; eingeschaltet gelb.
    QString css = QStringLiteral(
        "QPushButton { background: %1; border: 1px solid %2;"
        "  border-top-color: %3; border-bottom-color: %4;"
        "  border-radius: %5px; color: %6; padding: 4px 12px; }"
        "QPushButton:hover { background: %7; }"
        "QPushButton:pressed { background: %8; border-top-color: %4; border-bottom-color: %3; }")
        .arg(raisedFill(kButtonBg()), kBorder(), edgeLight(), edgeDark())
        .arg(kRadius)
        .arg(kTextPrimary(), raisedFill(kButtonHover(), 20, 10), sunkenFill(kButtonBg()));
    css += QStringLiteral(
        "QPushButton:checked { background: %1; color: %2; border: 1px solid %3; }"
        "QPushButton:disabled { color: %4; border-color: %5; background: %6; }")
        .arg(verlauf(QLatin1String(kActiveTop), QLatin1String(kActiveBot)),
             QLatin1String(kActiveText), QLatin1String(kActiveBorder),
             kTextInactive(), kBorderSubtle(), kPanelBg());
    return css;
}

QString fieldBlock()
{
    // Versenkt: dunkel, Schattenkante oben, Lichtkante unten.
    QString css = QStringLiteral(
        "QLineEdit, QSpinBox, QDoubleSpinBox, QDateTimeEdit, QPlainTextEdit, QTextEdit {"
        "  background: %1; border: 1px solid %2;"
        "  border-top-color: %3; border-bottom-color: %4;"
        "  border-radius: %5px; color: %6; padding: 3px 8px;"
        "  selection-background-color: %7; selection-color: %8; }")
        .arg(sunkenFill(kInsetBg(), 8, 4), kBorder(), glassShade(), glassLight())
        .arg(kRadius)
        .arg(kTextPrimary(), kSelBorder(), kSelText());
    css += QStringLiteral(
        "QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QDateTimeEdit:focus,"
        "QPlainTextEdit:focus, QTextEdit:focus { border: 1px solid %1; }"
        "QLineEdit:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled { color: %2; border-color: %3; }"
        "QSpinBox::up-button, QDoubleSpinBox::up-button {"
        "  subcontrol-origin: border; subcontrol-position: top right; width: 18px; border: none; }"
        "QSpinBox::down-button, QDoubleSpinBox::down-button {"
        "  subcontrol-origin: border; subcontrol-position: bottom right; width: 18px; border: none; }"
        "QSpinBox::up-arrow, QDoubleSpinBox::up-arrow { image: url(:/cpstyle/pfeil-auf.png); width: 8px; height: 8px; }"
        "QSpinBox::down-arrow, QDoubleSpinBox::down-arrow { image: url(:/cpstyle/pfeil-ab.png); width: 8px; height: 8px; }")
        .arg(kAccent(), kTextInactive(), kBorderSubtle());
    return css;
}

QString comboBlock()
{
    QString css = QStringLiteral(
        "QComboBox { background: %1; color: %2; border: 1px solid %3;"
        "  border-top-color: %4; border-bottom-color: %5; border-radius: %6px; padding: 3px 8px; }")
        .arg(verlauf(shiftL(QColor(kButtonBg()), 8), shiftL(QColor(kButtonBg()), -6)),
             kTextPrimary(), kBorder(), edgeLight(), edgeDark())
        .arg(kRadius);
    css += QStringLiteral(
        "QComboBox:hover { background: %1; }"
        "QComboBox:on { background: %2; border-top-color: %3; border-bottom-color: %4; }"
        "QComboBox:disabled { color: %5; border-color: %6; }"
        "QComboBox::drop-down { border: none; width: 18px; subcontrol-origin: padding;"
        "  subcontrol-position: center right; }"
        "QComboBox::down-arrow { image: url(:/cpstyle/pfeil-ab.png); width: 8px; height: 8px; }"
        "QDateTimeEdit::drop-down { border: none; width: 18px; subcontrol-origin: padding;"
        "  subcontrol-position: center right; }"
        "QDateTimeEdit::down-arrow { image: url(:/cpstyle/pfeil-ab.png); width: 8px; height: 8px; }")
        .arg(raisedFill(kButtonHover()), sunkenFill(kButtonBg()), edgeDark(), edgeLight(),
             kTextInactive(), kBorderSubtle());
    css += QStringLiteral(
        "QComboBox QAbstractItemView { background: %1; color: %2; border: 1px solid %3;"
        "  selection-background-color: %4; selection-color: %5; outline: none; }"
        "QComboBox QAbstractItemView::item { padding: 3px 6px; min-height: 18px; }")
        .arg(kPlateBot(), kTextPrimary(), kBorder(), kButtonHover(), kSelText());
    return css;
}

QString checkBlock()
{
    QString css = QStringLiteral(
        "QCheckBox, QRadioButton { color: %1; spacing: 6px; min-height: 20px; background: transparent; }"
        "QCheckBox:disabled, QRadioButton:disabled { color: %2; }"
        "QCheckBox::indicator, QRadioButton::indicator { width: 14px; height: 14px;"
        "  background: %3; border: 1px solid %4; border-top-color: %5; border-bottom-color: %6; }"
        "QCheckBox::indicator { border-radius: 4px; }"
        "QRadioButton::indicator { border-radius: 7px; }")
        .arg(kTextPrimary(), kTextInactive(), sunkenFill(kInsetBg(), 8, 4), kBorder(),
             glassShade(), glassLight());
    css += QStringLiteral(
        "QCheckBox::indicator:hover, QRadioButton::indicator:hover { border-color: %1; }"
        "QCheckBox::indicator:checked, QRadioButton::indicator:checked {"
        "  background: %2; border: 1px solid %3; }"
        "QCheckBox::indicator:checked { image: url(:/cpstyle/check.png); }"
        "QRadioButton::indicator:checked { image: url(:/cpstyle/radio-dot.png); }"
        "QCheckBox::indicator:checked:disabled { image: url(:/cpstyle/check-dim.png); }"
        "QRadioButton::indicator:checked:disabled { image: url(:/cpstyle/radio-dot-dim.png); }")
        .arg(kAccent(), verlauf(kSelTop(), kSelBot()), kSelBorder());
    return css;
}

QString tableBlock()
{
    // Longpaths tableStyle(): versenkt, Kopfzeile ohne Kästen, leises
    // Gitter, Auswahl als Mulde.
    // Im grünen Farbsatz ist der Feldgrund HELLER als das Panel; als
    // Tabellengrund stünde dort rechts neben dem Log ein heller Block.
    const bool versenkt = QColor(kInsetBg()).lightness() < QColor(kPanelBg()).lightness();
    const QString grund = versenkt ? kInsetBg() : kPanelBg();
    const QString zebra = versenkt ? kPlateBot()
                                   : QColor(kPanelBg()).lighter(110).name();
    QString css = QStringLiteral(
        "QTableView, QTableWidget, QTreeView, QTreeWidget, QListView, QListWidget {"
        "  background: %1; color: %2; border: 1px solid %3;"
        "  border-top-color: %4; border-bottom-color: %5; border-radius: %6px;"
        "  gridline-color: %7; outline: none; alternate-background-color: %8;"
        "  selection-background-color: %9; }")
        .arg(grund, kTextPrimary(), kBorder(), glassShade(), glassLight())
        .arg(kRadius)
        .arg(kGridLine(), zebra, kSelBot());
    css += QStringLiteral(
        "QTableView::item:selected, QTreeView::item:selected, QListView::item:selected {"
        "  background: %1; color: %2; }"
        "QHeaderView { background: transparent; border: none; }"
        "QHeaderView::section { background: transparent; color: %3; border: none;"
        "  border-bottom: 1px solid %4; padding: 4px 6px; }"
        "QTableCornerButton::section { background: transparent; border: none; }")
        .arg(verlauf(shiftL(QColor(kButtonHover()), 4), kButtonBg()), kSelText(),
             kTextScale(), kBorder());
    return css;
}

QString containerBlock()
{
    QString css = QStringLiteral(
        "QGroupBox { border: 1px solid %1; border-top-color: %2; border-radius: 10px;"
        "  margin-top: 8px; padding-top: 12px; color: %3; }"
        "QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 4px; color: %3; }")
        .arg(kBorder(), edgeLight(), kTextSecondary());
    css += QStringLiteral(
        "QTabWidget::pane { border: 1px solid %1; border-top-color: %2; border-radius: 10px;"
        "  background: %3; top: -1px; }"
        "QTabBar::tab { background: %4; color: %5; border: 1px solid %1; border-top-color: %2;"
        "  border-bottom: none; border-top-left-radius: %6px; border-top-right-radius: %6px;"
        "  padding: 5px 14px; margin-right: 2px; }")
        .arg(kBorder(), edgeLight(), kPlateBot(),
             verlauf(shiftL(QColor(kButtonBg()), 8), shiftL(QColor(kButtonBg()), -6)),
             kTextSecondary())
        .arg(kRadius);
    css += QStringLiteral(
        "QTabBar::tab:hover { color: %1; }"
        "QTabBar::tab:selected { background: %2; color: %1; margin-bottom: -1px; }")
        .arg(kTextPrimary(), kPlateBot());
    return css;
}

QString sliderAndScrollBlock()
{
    QString css = QStringLiteral(
        "QSlider::groove:horizontal { height: 4px; border-radius: 2px; background: %1; }"
        "QSlider::groove:vertical { width: 4px; border-radius: 2px; background: %1; }"
        "QSlider::handle:horizontal { width: 10px; margin: -5px 0; border-radius: 5px; background: %2; }"
        "QSlider::handle:vertical { height: 10px; margin: 0 -5px; border-radius: 5px; background: %2; }")
        .arg(kInsetBg(), kAccent());
    css += QStringLiteral(
        "QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }"
        "QScrollBar::handle:vertical { background: %1; border-radius: 4px; min-height: 24px; margin: 2px; }"
        "QScrollBar::handle:vertical:hover { background: %2; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; border: none; background: none; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: none; }"
        "QScrollBar:horizontal { background: transparent; height: 10px; margin: 0; }"
        "QScrollBar::handle:horizontal { background: %1; border-radius: 4px; min-width: 24px; margin: 2px; }"
        "QScrollBar::handle:horizontal:hover { background: %2; }"
        "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; border: none; background: none; }"
        "QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: none; }")
        .arg(kBorder(), shiftL(QColor(kBorder()), 14));
    return css;
}

} // namespace

QString plateFill()
{
    return verlauf(kPlateTop(), kPlateBot());
}

QString pillStyle(bool large)
{
    // CommandBar::pillStyle() aus Longpath: erhabene Pille, die aktive
    // gelb mit dunkler Schrift. Die Schriftgröße steht hier im Blatt,
    // weil es das Blatt eines einzelnen Knopfs ist.
    const int hoehe = large ? kPillHeightLarge : kPillHeight;
    QString css = QStringLiteral(
        "QPushButton { background: %1; border: 1px solid %2; border-radius: %3px;"
        "  border-top-color: %4; border-bottom-color: %5;"
        "  color: %6; font-size: %7px; font-weight: 600;"
        "  padding: 0 %8px; min-height: %9px; max-height: %9px; }")
        .arg(verlauf(shiftL(QColor(kButtonBg()), 8), shiftL(QColor(kButtonBg()), -6)), kBorder())
        .arg(kPillRadius)
        .arg(edgeLight(), edgeDark(), kTextSecondary())
        .arg(large ? kFontSmall : kFontCaption)
        .arg(large ? 9 : 7)
        .arg(hoehe);
    css += QStringLiteral(
        "QPushButton:hover { background: %1; }"
        "QPushButton:checked { background: %2; border: 1px solid %3; color: %4; }"
        "QPushButton:disabled { color: %5; }"
        "QPushButton::menu-indicator { image: none; width: 0; }")
        .arg(kButtonHover(),
             verlauf(QLatin1String(kActiveTop), QLatin1String(kActiveBot)),
             QLatin1String(kActiveBorder), QLatin1String(kActiveText), kTextInactive());
    return css;
}

QString tabellenBlatt()
{
    return tableBlock();
}

QString appStyleSheet()
{
    // Farben, Kanten und Rundungen -- keine font-size (siehe die Notiz
    // an capsFont()/monoFont() in StyleKit.h). Aufbau und Werte wie
    // Longpaths applyAppBaselineQss().
    ladeStilRessourcen();

    QString css = QStringLiteral(
        "QWidget { background: %1; color: %2; }"
        "QMainWindow { background: %1; }"
        "QDialog { background: %1; color: %2; }"
        "QMainWindow::separator { background: %3; width: 6px; height: 6px; }"
        "QLabel { background: transparent; color: %2; }"
        "QToolTip { color: %2; background: %4; border: 1px solid %3; padding: 3px; border-radius: 6px; }")
        .arg(kAppBg(), kTextPrimary(), kBorder(), kButtonBg());

    css += QStringLiteral(
        "QMenuBar { background: %1; color: %2; border-bottom: 1px solid %3; }"
        "QMenuBar::item { background: transparent; padding: 4px 10px; }"
        "QMenuBar::item:selected { background: %4; }"
        "QMenu { background: %5; color: %2; border: 1px solid %3; }"
        "QMenu::item { padding: 4px 20px; }"
        "QMenu::item:selected { background: %4; color: %6; }"
        "QMenu::item:disabled { color: %7; }"
        "QMenu::separator { height: 1px; background: %3; margin: 4px 8px; }")
        .arg(kAppBg(), kTextPrimary(), kBorder(), kButtonHover(), kButtonBg(), kSelText(),
             kTextInactive());

    css += buttonBlock() + fieldBlock() + comboBlock() + checkBlock() + tableBlock()
        + containerBlock() + sliderAndScrollBlock();

    // Die Leiste des Seitenbereichs. Ohne eigene Regel sah man dem
    // gedrückten Knopf nichts an (2026-09-28). Aktiv = Balken in der
    // Farbe der eingeschalteten Pillen.
    css += QStringLiteral(
        "QWidget#sideAreaRail QToolButton { background: transparent; color: %1;"
        "  border: none; border-left: 2px solid transparent; border-radius: 0;"
        "  padding: 6px 4px 6px 8px; text-align: left; }"
        "QWidget#sideAreaRail QToolButton:hover { background: %2; color: %3; }"
        "QWidget#sideAreaRail QToolButton:checked { background: %4; color: %5;"
        "  border-left: 2px solid %5; }")
        .arg(kTextInactive(), kButtonHover(), kTextPrimary(), kPanelBg(), QLatin1String(kActiveTop));

    // Die Fußzeile ist dieselbe Platte wie die Köpfe, mit Lichtkante
    // oben statt eines harten Strichs (Longpath, 2026-09-26).
    css += QStringLiteral(
        "QStatusBar { background: %1; border-top: 1px solid %2; color: %3; }"
        "QStatusBar::item { border: none; }")
        .arg(plateFill(), glassLight(), kTextSecondary());

    return css;
}

void applyToApplication()
{
    auto* app = qobject_cast<QApplication*>(QCoreApplication::instance());
    if (!app) {
        return;
    }
    // Longpaths applyDarkPalette(): für alles, was kein Blatt hat
    // (eigene Delegaten, Platzhalter, Textauswahl).
    QPalette p = app->palette();
    for (auto group : {QPalette::Active, QPalette::Inactive}) {
        p.setColor(group, QPalette::Window, QColor(kAppBg()));
        p.setColor(group, QPalette::WindowText, QColor(kTextPrimary()));
        p.setColor(group, QPalette::Base, QColor(kInsetBg()));
        p.setColor(group, QPalette::AlternateBase, QColor(kPlateBot()));
        p.setColor(group, QPalette::Text, QColor(kTextPrimary()));
        p.setColor(group, QPalette::Button, QColor(kButtonBg()));
        p.setColor(group, QPalette::ButtonText, QColor(kTextPrimary()));
        p.setColor(group, QPalette::ToolTipBase, QColor(kButtonBg()));
        p.setColor(group, QPalette::ToolTipText, QColor(kTextPrimary()));
        p.setColor(group, QPalette::Highlight, QColor(kButtonHover()));
        p.setColor(group, QPalette::HighlightedText, QColor(kSelText()));
        p.setColor(group, QPalette::Link, QColor(kAccent()));
        p.setColor(group, QPalette::PlaceholderText, QColor(kTextInactive()));
        p.setColor(group, QPalette::Mid, QColor(kPanelBg()));
        p.setColor(group, QPalette::Dark, QColor(kPanelBg()));
    }
    p.setColor(QPalette::Disabled, QPalette::WindowText, QColor(kTextInactive()));
    p.setColor(QPalette::Disabled, QPalette::Text, QColor(kTextInactive()));
    p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(kTextInactive()));
    app->setPalette(p);
    app->setStyleSheet(appStyleSheet());
}

void applyPanelFrameStyle(QWidget* widget)
{
    // Historical shared name -- see the two-argument overload below for
    // why a dockable panel calls that one directly with its own id
    // instead of going through this delegate.
    applyPanelFrameStyle(widget, QStringLiteral("contestPanelFrame"));
}

void applyPanelFrameStyle(QWidget* widget, const QString& objectName)
{
    applyPanelFrameStyle(widget, objectName, kPanelRadius);
}

void applyPanelFrameStyle(QWidget* widget, const QString& objectName, int radiusPx)
{
    if (!widget) {
        return;
    }
    // A shared-per-call objectName used purely as a QSS ID-selector hook
    // (Qt has no "class" attribute the way CSS does) -- every panel
    // wrapped this way gets the identical rule, scoped to exactly the
    // widget it's set on. See the declaration in StyleKit.h for why a
    // bare class selector doesn't work here.
    widget->setObjectName(objectName);
    // A plain QWidget's default paintEvent() does not draw its own
    // stylesheet's background/border at all (Qt requires this
    // attribute for that; QFrame and other widgets with their own
    // paintEvent() already do it, but setting the attribute on those
    // too is harmless) -- without it the "panel" background/border
    // below would silently never appear.
    widget->setAttribute(Qt::WA_StyledBackground, true);
    widget->setStyleSheet(QStringLiteral(
        "QWidget#%1 { background: %2; border: 1px solid %3; border-radius: %4px; }")
        .arg(objectName, plateFill(), kBorderSubtle())
        .arg(radiusPx));
}

QString badgeStyle(bool ok)
{
    return QStringLiteral(
        "QLabel { background: %1; color: %2; border: 1px solid %4;"
        " border-radius: %3px; padding: 1px 8px; }")
        .arg(ok ? kBadgeOkBg() : kBadgeOffBg(),
             ok ? kGreenText() : kTextTertiary())
        .arg(kRadius - 1)
        .arg(ok ? kGreenBorder() : kBorder());
}

QString iconButtonStyle()
{
    // Ported verbatim (colour roles, not literal hex) from the real
    // Longpath GridCellWidget::buildCellButtons() `btnCss`
    // (~/Longpath/NereusSDR/src/gui/applets/GridCellWidget.cpp) -- a
    // flat, borderless button that only shows itself on hover, used
    // there for the detach/close/⚙ row. kTextScale/kButtonHover/
    // kTextPrimary are this codebase's own names for the same three
    // roles that precedent uses (kTextScale/kButtonHover/kTextPrimary
    // there too).
    return QStringLiteral(
        "QPushButton { background: transparent; border: none;"
        " color: %1; padding: 0; }"
        "QPushButton:hover { background: %2; color: %3; border-radius: 6px; }")
        .arg(kTextScale(), kButtonHover(), kTextPrimary());
}

QString lockBadgeStyle(bool locked)
{
    return QStringLiteral(
        "QPushButton { background: %1; color: %2; border: 1px solid %3;"
        " border-radius: %4px; padding: 0px 4px; }"
        "QPushButton:hover { background: %5; }")
        .arg(locked ? kBadgeWarnBg() : kBadgeOffBg(),
             locked ? kAmberText() : kTextInactive(),
             locked ? kAmberBorder() : kBorderSubtle())
        .arg(kRadius - 1)
        .arg(locked ? kAmberDim() : kButtonHover());
}

} // namespace Contestprogramm::Style
