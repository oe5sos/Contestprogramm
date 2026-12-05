#pragma once

#include <QString>
#include <QStringList>
#include <QWidget>

namespace Contestprogramm {

// Das Feld, in dem Meldungen ganz zu lesen sind.
//
// Gemessen am 2026-12-05: links der festen Anzeigen in der Fusszeile
// blieben bei 1100, 1250 und 1440 Breite 2 px -- jede Meldung ueber
// statusBar()->showMessage() war unsichtbar. Dieses Feld bricht um,
// notfalls mitten im Wort (lange Pfade), und wird so hoch, wie der Text
// braucht: nie abgeschnitten, nie ueber den Rand.
//
// Fehler tragen einen Bernstein-Balken, kein Rot.
class MeldungsZeile : public QWidget {
    Q_OBJECT
public:
    explicit MeldungsZeile(QWidget* parent = nullptr);

    // Was dasteht, solange keine Meldung anliegt. Verdraengt nie eine.
    void setRuhetext(const QString& text);
    // Leer = keine Meldung, es steht wieder der Ruhetext da.
    void setMeldung(const QString& text, bool fehler);

    QString meldung() const { return m_meldung; }
    QString ruhetext() const { return m_ruhetext; }
    QString angezeigt() const { return m_meldung.isEmpty() ? m_ruhetext : m_meldung; }
    bool istFehler() const { return m_fehler && !m_meldung.isEmpty(); }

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

    QString m_ruhetext;
    QString m_meldung;
    bool m_fehler = false;
};

} // namespace Contestprogramm
