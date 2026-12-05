#include "ui/MeldungsZeile.h"

#include "ui/StyleKit.h"

#include <QEvent>
#include <QPainter>
#include <QTextLayout>
#include <QTextOption>
#include <QTimer>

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

    m_halter = new QTimer(this);
    m_halter->setSingleShot(true);
    connect(m_halter, &QTimer::timeout, this, [this] {
        m_gehalten.clear();
        passeHoeheAn();
    });
}

void MeldungsZeile::setRuhetext(const QString& text)
{
    m_ruhetext = text;
    passeHoeheAn();
}

void MeldungsZeile::setMeldung(const QString& text, bool fehler)
{
    // Ein neuer Fehler loest den gehaltenen ab.
    if (fehler && !text.isEmpty()) {
        m_gehalten.clear();
        m_halter->stop();
    }
    m_meldung = text;
    m_fehler = fehler;
    passeHoeheAn();
}

void MeldungsZeile::halteFehler(int ms)
{
    if (ms <= 0 || !m_fehler || m_meldung.isEmpty()) {
        return;
    }
    m_gehalten = m_meldung;
    m_halter->start(ms);
    passeHoeheAn();
}

QString MeldungsZeile::fehlertext() const
{
    if (!m_gehalten.isEmpty()) {
        return m_gehalten;
    }
    return m_fehler ? m_meldung : QString();
}

QString MeldungsZeile::meldung() const
{
    const QString fehler = fehlertext();
    if (fehler.isEmpty() || fehler == m_meldung) {
        return m_meldung;
    }
    return m_meldung.isEmpty() ? fehler : fehler + QLatin1Char('\n') + m_meldung;
}

QString MeldungsZeile::angezeigt() const
{
    const QString alles = meldung();
    return alles.isEmpty() ? m_ruhetext : alles;
}

int MeldungsZeile::textBreite(int breite)
{
    return std::max(1, breite - kLinks - kRechts);
}

QStringList MeldungsZeile::zeilen(int breite) const
{
    return umbrochen(angezeigt(), breite);
}

QStringList MeldungsZeile::umbrochen(QString text, int breite) const
{
    // QTextLayout kennt nur den Zeilentrenner, nicht '\n'.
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
    // Oben der Fehler mit Balken und in voller Schrift, darunter der
    // Hinweis. Ein Zeilentrenner trennt beide, also bricht jeder Teil fuer
    // sich genauso um wie im Ganzen.
    const QString fehler = fehlertext();
    const int fehlerzeilen = fehler.isEmpty() ? 0 : static_cast<int>(umbrochen(fehler, width()).size());
    const int abstand = fontMetrics().lineSpacing();
    const int oben = (height() - static_cast<int>(satz.size()) * abstand) / 2;
    if (fehlerzeilen > 0) {
        const int ende = fehlerzeilen == satz.size() ? height() - kOben : oben + fehlerzeilen * abstand;
        p.fillRect(QRect(4, kOben, 3, ende - kOben), QColor(Style::kAmberText()));
    }
    p.setFont(font());
    int y = oben + fontMetrics().ascent();
    for (int i = 0; i < satz.size(); ++i) {
        const QString farbe = m_gehalten.isEmpty() && m_meldung.isEmpty() ? Style::kTextTertiary()
                              : i < fehlerzeilen                          ? Style::kTextPrimary()
                                                                          : Style::kTextSecondary();
        p.setPen(QColor(farbe));
        p.drawText(QPoint(kLinks, y), satz.at(i));
        y += abstand;
    }
}

} // namespace Contestprogramm
