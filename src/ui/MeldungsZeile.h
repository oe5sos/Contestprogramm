#pragma once

#include <QString>
#include <QStringList>
#include <QWidget>

class QTimer;

namespace Contestprogramm {

// Das Feld, in dem Meldungen ganz zu lesen sind.
//
// Gemessen am 2026-12-05: links der festen Anzeigen in der Fusszeile
// blieben bei 1100, 1250 und 1440 Breite 2 px -- jede Meldung ueber
// statusBar()->showMessage() war unsichtbar. Dieses Feld bricht um,
// notfalls mitten im Wort (lange Pfade), und wird so hoch, wie der Text
// braucht: nie abgeschnitten, nie ueber den Rand.
//
// Fehler tragen einen Bernstein-Balken, kein Rot. Ein gehaltener Fehler
// bleibt stehen, solange seine Zeit laeuft; ein Hinweis, der inzwischen
// kommt, steht darunter, ohne Balken.
class MeldungsZeile : public QWidget {
    Q_OBJECT
public:
    explicit MeldungsZeile(QWidget* parent = nullptr);

    // Was dasteht, solange keine Meldung anliegt. Verdraengt nie eine.
    void setRuhetext(const QString& text);
    // Leer = keine Meldung mehr, es steht wieder der Ruhetext da -- ausser
    // ein gehaltener Fehler laeuft noch.
    void setMeldung(const QString& text, bool fehler);
    // Den eben gesetzten Fehler fuer diese Zeit stehen lassen. Ohne Zeit
    // (0) wird nichts gehalten: er stuende sonst fuer immer da.
    void halteFehler(int ms);

    // Alles, was gerade gemeldet wird: der Fehler zuerst, darunter der
    // Hinweis. Leer, wenn nichts anliegt.
    QString meldung() const;
    QString ruhetext() const { return m_ruhetext; }
    QString angezeigt() const;
    bool istFehler() const { return !fehlertext().isEmpty(); }

    // Der angezeigte Text, umbrochen fuer ein Feld dieser Breite.
    QStringList zeilen(int breite) const;
    // Breite, die der Text innerhalb des Felds zur Verfuegung hat.
    static int textBreite(int breite);

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int breite) const override;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    void passeHoeheAn();
    QString fehlertext() const;
    QStringList umbrochen(QString text, int breite) const;

    QString m_ruhetext;
    QString m_meldung;      // was zuletzt kam
    bool m_fehler = false;  // ... und ob es ein Fehler war
    QString m_gehalten;     // Fehler, dessen Zeit noch laeuft
    QTimer* m_halter = nullptr;
};

} // namespace Contestprogramm
