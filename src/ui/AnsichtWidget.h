#pragma once

#include <QList>
#include <QString>
#include <QWidget>

class QPushButton;
class QStackedWidget;

namespace Contestprogramm {

class ChatPanelWidget;
class MapWidget;
class PanelHeaderBar;
class SuggestionPanel;
class UnifiedLogWidget;
class AnsichtKasten;
class KopfZahlen;

// ── Feste Ansichten (2026-12-04) ─────────────────────────────────────
//
// Neben der freien Anordnung (Panels verschieben, Profile) drei fertige
// Bilder, nach den Blaettern, aus denen der Betreiber "1 und 2 als
// varianten" und "vielleicht baue auch die variante 3 noch dazu"
// gewaehlt hat:
//
//   LogZuerst       Log mit grossem Eingabeblock links, rechts Karte,
//                   Reiter und "Naechstes Ziel".
//   KarteAlsBuehne  Log und Reiter schmal links, die Karte nimmt die
//                   Hoehe, Ziel und Rotorscheiben in ihrer Spalte.
//   DreiZonen       Log ueber die ganze Breite, darunter Karte, Reiter
//                   und Rotoren.
//
// Eine Ansicht LEIHT sich die Inhalte der Panels (PanelContainerWidget::
// gibInhaltHer) und gibt sie mit gibZurueck() wieder her. Lage,
// Sichtbarkeit und Profile der freien Anordnung bleiben dabei, wie sie
// waren. Dieses Widget baut nur das Bild; wann geliehen und was dabei
// nicht gespeichert wird, regelt MainWindow.
class AnsichtWidget : public QWidget {
    Q_OBJECT

public:
    enum class Art { Frei, LogZuerst, KarteAlsBuehne, DreiZonen };

    // Fuer die Einstellungstabelle ("frei", "log", "karte", "zonen").
    static QString schluessel(Art art);
    static Art artAus(const QString& schluessel);
    static QString titel(Art art);

    // Was die Ansicht zeigt. Wasserfall und CW-Zeile sind nullptr,
    // wenn sie ausgeschaltet sind.
    struct Teile {
        UnifiedLogWidget* log = nullptr;
        MapWidget* karte = nullptr;
        SuggestionPanel* ziel = nullptr;
        ChatPanelWidget* chat = nullptr;
        QWidget* skeds = nullptr;
        QWidget* check = nullptr;
        QWidget* bandmap = nullptr;
        QWidget* rate = nullptr;
        QWidget* rotoren = nullptr;
        QWidget* wasserfall = nullptr;
        QWidget* cwMakros = nullptr;
    };

    AnsichtWidget(Art art, const Teile& teile, QWidget* parent = nullptr);
    ~AnsichtWidget() override;

    Art art() const { return m_art; }

    // Alle Inhalte loslassen und Log, Karte, Chat und Ziel wieder auf
    // ihre freie Form stellen. Danach MUSS der Aufrufer die Inhalte in
    // ihre Behaelter zuruecknehmen und die Ansicht loeschen.
    void gibZurueck();

    // Die Kopfzeile eines Kastens, nach der Panel-Kennung ("unifiedlog",
    // "map", "chat", "rotorrow") -- fuer ⚙-Menues, die sich daran
    // ausrichten. nullptr, wenn es den Kasten in dieser Ansicht nicht
    // gibt.
    PanelHeaderBar* kopf(const QString& id) const;

    void setzeKennzahlen(int qsos, qint64 punkte, int jeStunde, double odxKm);
    QString kennzahlenText() const;

    // Welcher Reiter vorne liegt ("chat", "skeds", "bandmap", "check",
    // "ratemeter", "wasserfall").
    QString reiter() const;
    void waehleReiter(const QString& id);
    QStringList reiterKennungen() const;

    // Die Kaesten, wie sie liegen -- fuer den Prueflauf.
    QList<QRect> kastenLagen() const;

signals:
    // Der ⚙ eines Kastens, mit der Panel-Kennung.
    void optionenGefragt(const QString& id);
    // Die Kennzahlen im Logkopf altern ("je Stunde") -- bitte neu.
    void kennzahlenGefragt();

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    AnsichtKasten* baueKasten(const QString& name, const QString& titel);
    AnsichtKasten* baueLogKasten();
    AnsichtKasten* baueReiterKasten(const QStringList& ids);
    void ordne();

    Art m_art;
    Teile m_teile;

    AnsichtKasten* m_logKasten = nullptr;
    AnsichtKasten* m_karteKasten = nullptr;
    AnsichtKasten* m_reiterKasten = nullptr;
    AnsichtKasten* m_rotorKasten = nullptr;
    KopfZahlen* m_zahlen = nullptr;
    QStackedWidget* m_stapel = nullptr;
    QList<QPushButton*> m_reiterKnoepfe;
    QStringList m_reiterIds;
    bool m_zurueckgegeben = false;
};

} // namespace Contestprogramm
