#include "ui/MeldungsZeile.h"

#include "ui/StyleKit.h"

#include <QEvent>
#include <QPainter>
#include <QTextLayout>
#include <QTextOption>

#include <algorithm>

namespace Contestprogramm {

namespace {
constexpr int kLinks = 14;      // Platz fuer den Balken
constexpr int kRechts = 10;
constexpr int kOben = 3;
constexpr int kSchrift = 12;
constexpr int kMindestHoehe = 22;
} // namespace

MeldungsZeile::MeldungsZeile(QWidget* parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("meldungsZeile"));
    QFont f = font();
    f.setPixelSize(kSchrift);
    setFont(f);
    QSizePolicy regel(QSizePolicy::Ignored, QSizePolicy::Fixed);
    regel.setHeightForWidth(true);
    setSizePolicy(regel);
    setFixedHeight(kMindestHoehe);
}

void MeldungsZeile::setRuhetext(const QString& text)
{
    m_ruhetext = text;
    passeHoeheAn();
}

void MeldungsZeile::setMeldung(const QString& text, bool fehler)
{
    m_meldung = text;
    m_fehler = fehler;
    passeHoeheAn();
}

int MeldungsZeile::textBreite(int breite)
{
    return std::max(1, breite - kLinks - kRechts);
}

QStringList MeldungsZeile::zeilen(int breite) const
{
    // QTextLayout kennt nur den Zeilentrenner, nicht '\n'.
    QString text = angezeigt();
    text.replace(QLatin1Char('\n'), QChar::LineSeparator);
    if (text.isEmpty()) {
        return {};
    }

    QTextOption wahl;
    // "OrAnywhere": ein Pfad ohne Leerzeichen ragt sonst hinaus.
    wahl.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    QTextLayout satz(text, font());
    satz.setTextOption(wahl);

    QStringList ergebnis;
    satz.beginLayout();
    for (QTextLine zeile = satz.createLine(); zeile.isValid(); zeile = satz.createLine()) {
        zeile.setLineWidth(textBreite(breite));
        ergebnis << text.mid(zeile.textStart(), zeile.textLength()).remove(QChar::LineSeparator);
    }
    satz.endLayout();
    return ergebnis;
}

int MeldungsZeile::heightForWidth(int breite) const
{
    const int anzahl = static_cast<int>(zeilen(breite).size());
    return std::max(kMindestHoehe, anzahl * fontMetrics().lineSpacing() + 2 * kOben);
}

QSize MeldungsZeile::sizeHint() const
{
    return {200, heightForWidth(width())};
}

QSize MeldungsZeile::minimumSizeHint() const
{
    // Die Breite gibt das Fenster vor, nie die Meldung.
    return {0, kMindestHoehe};
}

void MeldungsZeile::passeHoeheAn()
{
    setFixedHeight(heightForWidth(width()));
    setToolTip(angezeigt());
    update();
}

void MeldungsZeile::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    const int soll = heightForWidth(width());
    if (soll != height()) {
        setFixedHeight(soll);
    }
}

void MeldungsZeile::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::FontChange) {
        passeHoeheAn();
    }
}

void MeldungsZeile::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    // Dieselbe Platte wie die Fusszeile darunter, oben ein Haarstrich --
    // auch leer, sonst spraenge die Flaeche beim ersten Wort.
    p.fillRect(rect(), QColor(Style::kStatusBarBg()));
    p.fillRect(QRect(0, 0, width(), 1), QColor(Style::kBorder()));
    const QStringList satz = zeilen(width());
    if (satz.isEmpty()) {
        return;
    }
    if (istFehler()) {
        p.fillRect(QRect(4, kOben, 3, height() - 2 * kOben), QColor(Style::kAmberText()));
    }
    const QString farbe = m_meldung.isEmpty() ? Style::kTextTertiary()
                          : m_fehler          ? Style::kTextPrimary()
                                              : Style::kTextSecondary();
    p.setPen(QColor(farbe));
    p.setFont(font());
    const int abstand = fontMetrics().lineSpacing();
    int y = (height() - static_cast<int>(satz.size()) * abstand) / 2 + fontMetrics().ascent();
    for (const QString& zeile : satz) {
        p.drawText(QPoint(kLinks, y), zeile);
        y += abstand;
    }
}

} // namespace Contestprogramm
