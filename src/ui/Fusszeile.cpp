#include "ui/Fusszeile.h"

#include <QEvent>
#include <QHash>
#include <QLayout>
#include <QStyleOption>
#include <QStylePainter>

#include <utility>

namespace Contestprogramm {

namespace {

constexpr int kPunktGroesse = 7;
constexpr int kPunktPlatz = 13; // Punkt und die Luft bis zum Text

// Auch die inneren Layouts der Statusleiste neu rechnen lassen -- sie
// merken sich ihre Wunschbreiten.
void frischeAuf(QLayout* layout)
{
    layout->invalidate();
    for (int i = 0; i < layout->count(); ++i) {
        if (QLayout* innen = layout->itemAt(i)->layout()) {
            frischeAuf(innen);
        }
    }
}

// Die Fassung ab der zugewiesenen Stufe, die in die Breite passt.
QString passende(const QStringList& fassungen, int stufe, const std::function<bool(int)>& passt)
{
    int i = qMin(stufe, static_cast<int>(fassungen.size()) - 1);
    while (i + 1 < fassungen.size() && !passt(i)) {
        ++i;
    }
    return fassungen.at(i);
}

} // namespace

int Nachgebend::stufe() const
{
    return qMin(m_stufe, anzahl() - 1);
}

void Nachgebend::setzeStufe(int stufe)
{
    if (stufe == m_stufe) {
        return;
    }
    m_stufe = stufe;
    anzeige()->updateGeometry();
    anzeige()->update();
}

// ── Beschriftung ────────────────────────────────────────────────────

NachgebendeZeile::NachgebendeZeile(Fassungen fassungen, QWidget* parent)
    : QLabel(parent)
    , m_fassungen(std::move(fassungen))
{
}

int NachgebendeZeile::anzahl() const
{
    return static_cast<int>(m_fassungen(text()).size());
}

int NachgebendeZeile::rand() const
{
    return qMax(0, QLabel::sizeHint().width() - fontMetrics().horizontalAdvance(text()));
}

int NachgebendeZeile::breiteBei(int stufe) const
{
    const QStringList alle = m_fassungen(text());
    const int i = qBound(0, stufe, static_cast<int>(alle.size()) - 1);
    if (i == 0) {
        return QLabel::sizeHint().width();
    }
    return fontMetrics().horizontalAdvance(alle.at(i)) + rand();
}

QSize NachgebendeZeile::sizeHint() const
{
    return {breiteBei(m_stufe), QLabel::sizeHint().height()};
}

void NachgebendeZeile::setzePunkt(const QColor& farbe, int einzug)
{
    m_punkt = farbe;
    m_einzug = farbe.isValid() ? einzug : 0;
    setContentsMargins(farbe.isValid() ? m_einzug + kPunktPlatz : 0, 0, 0, 0);
    updateGeometry();
    update();
}

QSize NachgebendeZeile::minimumSizeHint() const
{
    // Die Mindestbreite ist immer die der kuerzesten Fassung, sonst
    // liesse sich das Fenster nicht mehr schmaler ziehen als gerade
    // angezeigt.
    return {breiteBei(anzahl() - 1), QLabel::minimumSizeHint().height()};
}

void NachgebendeZeile::paintEvent(QPaintEvent* event)
{
    const QString gezeigt = passende(m_fassungen(text()), m_stufe,
                                     [this](int i) { return breiteBei(i) <= width(); });
    setProperty("gezeigt", gezeigt);
    setToolTip(text());
    if (gezeigt == text()) {
        QLabel::paintEvent(event);
    } else {
        // Kapsel (Stylesheet) wie bei QLabel, darin die kurze Fassung.
        QFrame::paintEvent(event);
        QPainter p(this);
        p.setFont(font());
        p.setPen(palette().color(foregroundRole()));
        p.drawText(contentsRect(), static_cast<int>(alignment()) | Qt::AlignVCenter, gezeigt);
    }
    if (m_punkt.isValid()) {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(m_punkt);
        p.drawEllipse(QRectF(m_einzug, (height() - kPunktGroesse) / 2.0, kPunktGroesse, kPunktGroesse));
    }
}

// ── Knopf ───────────────────────────────────────────────────────────

NachgebenderKnopf::NachgebenderKnopf(Fassungen fassungen, QWidget* parent)
    : QPushButton(parent)
    , m_fassungen(std::move(fassungen))
{
    // Ein Knopf darf sonst nie unter seine Wunschbreite: das Fenster
    // liesse sich dann nicht schmaler ziehen, als er gerade zeigt.
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
}

int NachgebenderKnopf::anzahl() const
{
    return static_cast<int>(m_fassungen(text()).size());
}

int NachgebenderKnopf::breiteBei(int stufe) const
{
    const QStringList alle = m_fassungen(text());
    const int i = qBound(0, stufe, static_cast<int>(alle.size()) - 1);
    return QPushButton::sizeHint().width() - fontMetrics().horizontalAdvance(text())
        + fontMetrics().horizontalAdvance(alle.at(i));
}

QSize NachgebenderKnopf::sizeHint() const
{
    return {breiteBei(m_stufe), QPushButton::sizeHint().height()};
}

QSize NachgebenderKnopf::minimumSizeHint() const
{
    return {breiteBei(anzahl() - 1), QPushButton::minimumSizeHint().height()};
}

void NachgebenderKnopf::paintEvent(QPaintEvent*)
{
    const QString gezeigt = passende(m_fassungen(text()), m_stufe,
                                     [this](int i) { return breiteBei(i) <= width(); });
    setProperty("gezeigt", gezeigt);
    QStylePainter p(this);
    QStyleOptionButton wahl;
    initStyleOption(&wahl);
    wahl.text = gezeigt;
    p.drawControl(QStyle::CE_PushButton, wahl);
}

// ── Fassungen ───────────────────────────────────────────────────────

namespace FusszeilenText {

QStringList wert(const QString& voll)
{
    QString ohne = voll;
    ohne.remove(QStringLiteral("Wetter: "));
    ohne.remove(QStringLiteral("Grid "));
    ohne.replace(QStringLiteral(" | Radius "), QStringLiteral(" · "));
    return {voll, ohne, ohne.section(QStringLiteral(" · "), 0, 0)};
}

QStringList zustand(const QString& voll)
{
    // "Gesichert 07:02 · Stick fehlt": die Warnung bleibt, die Uhrzeit
    // geht zuerst (sie steht weiter im Tooltip).
    if (voll.startsWith(QStringLiteral("Gesichert ")) && voll.endsWith(QStringLiteral(" fehlt"))) {
        return {voll, voll.section(QStringLiteral(" · "), -1)};
    }
    QString ohne = voll;
    ohne.remove(QStringLiteral(": verbunden"));
    ohne.remove(QStringLiteral(": getrennt"));
    // Die festen Ansichten schreiben ohne Doppelpunkt ("CAT getrennt").
    ohne.remove(QStringLiteral(" getrennt"));
    // Dass der zweite Ort mitschreibt, ist der Normalfall.
    for (const QString& ort : {QStringLiteral(" · Stick"), QStringLiteral(" · 2. Ordner")}) {
        if (ohne.endsWith(ort)) {
            ohne.chop(ort.size());
        }
    }
    if (ohne == voll) {
        return {voll};
    }
    return {voll, ohne};
}

QStringList mitschnitt(const QString& voll)
{
    if (voll.endsWith(QStringLiteral("Mitschnitt starten"))
        || voll.endsWith(QStringLiteral("Mitschnitt stoppen"))) {
        return {voll, voll.left(voll.lastIndexOf(QLatin1Char(' ')))};
    }
    if (voll.contains(QStringLiteral("erst Ordner waehlen"))) {
        QString fehlt = voll;
        fehlt.replace(QStringLiteral("erst Ordner waehlen"), QStringLiteral("Ordner fehlt"));
        return {voll, fehlt, voll.left(voll.indexOf(QLatin1Char(':')))};
    }
    return {voll};
}

} // namespace FusszeilenText

// ── Statusleiste ────────────────────────────────────────────────────

void Fusszeile::setzeNachgebeFolge(const QList<Schritt>& folge)
{
    m_folge = folge;
    m_stand.clear();
    verteile();
}

void Fusszeile::paintEvent(QPaintEvent*)
{
    QStylePainter p(this);
    QStyleOption wahl;
    wahl.initFrom(this);
    p.drawPrimitive(QStyle::PE_PanelStatusBar, wahl);
}

bool Fusszeile::event(QEvent* event)
{
    const bool erledigt = QStatusBar::event(event);
    if (event->type() == QEvent::Resize || event->type() == QEvent::LayoutRequest
        || event->type() == QEvent::Show) {
        verteile();
    }
    return erledigt;
}

QString Fusszeile::eingaben() const
{
    QString stand = QString::number(width());
    for (QWidget* w : findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) {
        const auto* n = dynamic_cast<const Nachgebend*>(w);
        stand += QStringLiteral("|%1;%2;%3x%4")
                     .arg(w->property("text").toString())
                     .arg(w->isHidden() ? 0 : 1)
                     .arg(n ? n->breiteBei(0) : w->sizeHint().width())
                     .arg(w->sizeHint().height());
    }
    return stand;
}

void Fusszeile::verteile()
{
    if (layout() == nullptr || m_folge.isEmpty()) {
        return;
    }
    // Nur neu rechnen lassen, wenn sich wirklich etwas geaendert hat:
    // layout()->invalidate() bestellt den naechsten LayoutRequest, und
    // der landet wieder hier. Ohne diese Frage lief am 2026-12-05 ein
    // Kern voll, und die Oberflaeche nahm keinen Klick mehr an.
    const QString stand = eingaben();
    if (stand != m_stand) {
        m_stand = stand;
        frischeAuf(layout());
    }

    // Was die Leiste braeuchte, wenn alle den vollen Wortlaut zeigten.
    int bedarf = layout()->totalSizeHint().width();
    QHash<Nachgebend*, int> stufen;
    for (const Schritt& schritt : std::as_const(m_folge)) {
        for (Nachgebend* n : schritt) {
            if (!stufen.contains(n) && !n->anzeige()->isHidden()) {
                bedarf += n->breiteBei(0) - n->anzeige()->sizeHint().width();
                stufen.insert(n, 0);
            }
        }
    }
    // Dann Schritt fuer Schritt nachgeben, bis es passt.
    for (const Schritt& schritt : std::as_const(m_folge)) {
        if (bedarf <= width()) {
            break;
        }
        for (Nachgebend* n : schritt) {
            if (!stufen.contains(n)) {
                continue; // in dieser Fusszeile ausgeblendet
            }
            int& s = stufen[n];
            if (s + 1 < n->anzahl()) {
                bedarf += n->breiteBei(s + 1) - n->breiteBei(s);
                ++s;
            }
        }
    }
    // setzeStufe() meldet nur eine echte Aenderung -- daher kommt der
    // naechste LayoutRequest zum Stillstand.
    for (auto it = stufen.cbegin(); it != stufen.cend(); ++it) {
        it.key()->setzeStufe(it.value());
    }
}

} // namespace Contestprogramm
