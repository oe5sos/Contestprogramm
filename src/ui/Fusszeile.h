#pragma once

#include <QColor>
#include <QLabel>
#include <QList>
#include <QPushButton>
#include <QStatusBar>
#include <QString>
#include <QStringList>

#include <functional>

namespace Contestprogramm {

// Eine Anzeige der Fusszeile, die bei Platzmangel eine kuerzere Fassung
// zeigt, statt angeschnitten zu werden. text() bleibt immer der volle
// Wortlaut; gemalt wird die Fassung der Stufe, die die Fusszeile ihr
// zuweist (0 = voll). Was gerade gemalt ist, steht in der Eigenschaft
// "gezeigt".
class Nachgebend {
public:
    // Macht aus dem vollen Wortlaut die Fassungen, von lang nach kurz.
    // Die erste ist der Wortlaut selbst.
    using Fassungen = std::function<QStringList(const QString&)>;

    virtual ~Nachgebend() = default;

    virtual QWidget* anzeige() = 0;
    virtual int anzahl() const = 0;
    // Breite des Widgets mit der Fassung dieser Stufe.
    virtual int breiteBei(int stufe) const = 0;

    int stufe() const;
    void setzeStufe(int stufe);

protected:
    int m_stufe = 0;
};

class NachgebendeZeile : public QLabel, public Nachgebend {
public:
    NachgebendeZeile(Fassungen fassungen, QWidget* parent);

    QWidget* anzeige() override { return this; }
    int anzahl() const override;
    int breiteBei(int stufe) const override;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

    // Zustandspunkt vor dem Text, wie im Entwurf der festen Ansichten.
    // `einzug` ist die Luft davor. Ungueltige Farbe = kein Punkt, kein
    // Einzug (die Kapsel der freien Anordnung).
    void setzePunkt(const QColor& farbe, int einzug = 0);
    QColor punkt() const { return m_punkt; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    // Rahmen und Innenabstand rund um den Text.
    int rand() const;

    Fassungen m_fassungen;
    QColor m_punkt;
    int m_einzug = 0;
};

class NachgebenderKnopf : public QPushButton, public Nachgebend {
public:
    NachgebenderKnopf(Fassungen fassungen, QWidget* parent);

    QWidget* anzeige() override { return this; }
    int anzahl() const override;
    int breiteBei(int stufe) const override;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    Fassungen m_fassungen;
};

// Die Fassungen der einzelnen Anzeigen.
namespace FusszeilenText {
// "Grid JN67VV | Radius 500 km" und "Wetter: -2.2°C · 99% · 1039 hPa":
// erst ohne die Beschriftung, dann nur der erste Wert.
QStringList wert(const QString& voll);
// "CAT: getrennt · 144 SSB": das Wort faellt nur dort weg, wo die Farbe
// der Kapsel (oder des Punkts) dasselbe sagt (verbunden/getrennt).
// "Fehler" und "anmelden..." bleiben stehen. "Gesichert 19:55 · Stick"
// darf den Ort verschweigen, "Stick fehlt" nie.
QStringList zustand(const QString& voll);
// "▶ Mitschnitt starten" -> "▶ Mitschnitt".
QStringList mitschnitt(const QString& voll);
} // namespace FusszeilenText

// Die Statusleiste traegt nur die festen Anzeigen.
//
// Meldungen aus showMessage() malt sie nicht selbst: links davon blieben
// bei 1440 Breite 2 px (gemessen 2026-12-05). Sie stehen in der
// MeldungsZeile darueber; currentMessage() und die Fristen bleiben die
// von QStatusBar.
//
// Wird es eng, verteilt sie den Platz selbst: die Anzeigen geben in der
// festgelegten Reihenfolge Schritt fuer Schritt nach, und nur so weit
// wie noetig. Sonst nimmt Qt jedem Feld gleich viel weg und schneidet an.
class Fusszeile : public QStatusBar {
public:
    using QStatusBar::QStatusBar;

    // Wer in EINEM Schritt steht, gibt zugleich eine Stufe nach; wer
    // zweimal nachgeben kann, steht in zwei Schritten.
    using Schritt = QList<Nachgebend*>;
    void setzeNachgebeFolge(const QList<Schritt>& folge);

protected:
    void paintEvent(QPaintEvent* event) override;
    bool event(QEvent* event) override;

private:
    void verteile();
    // Alles, wovon die Verteilung abhaengt -- ohne das, was sie selbst
    // veraendert (die Stufen).
    QString eingaben() const;

    QList<Schritt> m_folge;
    QString m_stand; // eingaben() beim letzten Neurechnen der Layouts
};

} // namespace Contestprogramm
