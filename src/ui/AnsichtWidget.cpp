#include "ui/AnsichtWidget.h"

#include "ui/ChatPanelWidget.h"
#include "ui/MapWidget.h"
#include "ui/PanelHeaderBar.h"
#include "ui/RotorRowWidget.h"
#include "ui/RotorWidget.h"
#include "ui/StyleKit.h"
#include "ui/SuggestionPanel.h"
#include "ui/UnifiedLogWidget.h"

#include <QFontMetricsF>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QResizeEvent>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace Contestprogramm {

namespace {

constexpr int kFuge = 8;

// Die Masse der Vorschlagsblaetter (1416 x 712 zwischen Werkzeug- und
// Statuszeile). Im anders grossen Fenster gelten dieselben Anteile.
constexpr double kBlattBreite = 1416.0;
constexpr double kBlattHoehe = 712.0;

// "Karte als Buehne": das Rotorfeld in der Zahlenspalte.
constexpr int kSpaltenRotorBreite = 164;
constexpr int kSpaltenRotorHoehe = 193;

UnifiedLogWidget::Blockbild blockbild(AnsichtWidget::Art art)
{
    UnifiedLogWidget::Blockbild b;
    switch (art) {
    case AnsichtWidget::Art::LogZuerst:
        b.vorlage = 872;
        b.nr = 58; b.utc = 74; b.ruf = 180; b.rstGes = 48; b.ges = 66;
        b.empf = 72; b.locator = 120; b.km = 66; b.grad = 60;
        b.feldRuf = 300; b.feldGes = 96; b.feldRst = 56; b.feldNr = 110; b.feldLoc = 150;
        break;
    case AnsichtWidget::Art::KarteAlsBuehne:
        b.vorlage = 572;
        b.nr = 40; b.utc = 52; b.ruf = 92;
        b.empf = 50; b.locator = 76; b.km = 40; b.grad = 44;
        b.feldRuf = 190; b.feldGes = 80; b.feldRst = 56; b.feldNr = 72; b.feldLoc = 98;
        break;
    case AnsichtWidget::Art::DreiZonen:
        b.vorlage = 1416;
        b.nr = 90; b.utc = 120; b.ruf = 300; b.rstGes = 90; b.ges = 120;
        b.empf = 120; b.locator = 200; b.km = 100; b.grad = 90;
        b.feldRuf = 280; b.feldGes = 96; b.feldRst = 56; b.feldNr = 100; b.feldLoc = 140;
        b.danebenMitTasten = true;
        break;
    case AnsichtWidget::Art::Frei:
        break;
    }
    return b;
}

// 44317 -> "44 317" (schmales Leerzeichen).
QString gruppiert(qint64 wert)
{
    QString s = QString::number(wert);
    for (int i = s.size() - 3; i > 0; i -= 3) {
        s.insert(i, QChar(0x2009));
    }
    return s;
}

// Die Reiter in einer Kopfzeile. Was nicht passt, steht hinter "»" --
// nie angeschnitten; der gewaehlte bleibt immer sichtbar.
class ReiterLeiste : public QWidget {
public:
    explicit ReiterLeiste(QWidget* parent = nullptr)
        : QWidget(parent)
        , m_mehr(new QPushButton(QString::fromUtf8("»"), this))
    {
        setStyleSheet(QStringLiteral("background: transparent;"));
        gestalte(m_mehr);
        m_mehr->setCheckable(false);
        m_mehr->hide();
        connect(m_mehr, &QPushButton::clicked, this, [this] {
            QMenu menu(this);
            for (QPushButton* knopf : std::as_const(m_knoepfe)) {
                if (!knopf->isHidden()) {
                    continue;
                }
                QAction* a = menu.addAction(knopf->text());
                connect(a, &QAction::triggered, knopf, &QPushButton::click);
            }
            menu.exec(m_mehr->mapToGlobal(QPoint(0, m_mehr->height())));
        });
        setMinimumWidth(1);
        setFixedHeight(24);
    }

    QPushButton* neuerReiter(const QString& text)
    {
        auto* knopf = new QPushButton(text, this);
        gestalte(knopf);
        m_knoepfe.append(knopf);
        knopf->show();
        ordne();
        return knopf;
    }

    void ordne()
    {
        int gesamt = 0;
        for (QPushButton* k : std::as_const(m_knoepfe)) {
            gesamt += k->sizeHint().width() + 2;
        }
        const bool passtAlles = gesamt <= width();
        const int grenze = passtAlles ? width() : width() - m_mehr->sizeHint().width() - 2;
        // Zuerst Platz fuer den gewaehlten.
        QPushButton* gewaehlt = nullptr;
        for (QPushButton* k : std::as_const(m_knoepfe)) {
            if (k->isChecked()) {
                gewaehlt = k;
            }
        }
        int frei = grenze - (gewaehlt ? gewaehlt->sizeHint().width() + 2 : 0);
        QList<QPushButton*> sichtbar;
        bool voll = false;
        for (QPushButton* k : std::as_const(m_knoepfe)) {
            const int breite = k->sizeHint().width() + 2;
            if (k == gewaehlt) {
                sichtbar.append(k);
            } else if (!voll && breite <= frei) {
                sichtbar.append(k);
                frei -= breite;
            } else {
                voll = true;
            }
        }
        int x = 0;
        for (QPushButton* k : std::as_const(m_knoepfe)) {
            if (!sichtbar.contains(k)) {
                k->hide();
                continue;
            }
            k->setGeometry(x, 1, k->sizeHint().width(), height() - 2);
            k->show();
            x += k->width() + 2;
        }
        m_mehr->setVisible(!passtAlles);
        m_mehr->setGeometry(x, 1, m_mehr->sizeHint().width(), height() - 2);
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QWidget::resizeEvent(event);
        ordne();
    }

private:
    static void gestalte(QPushButton* knopf)
    {
        // Gewaehlt ist eine Mulde, kein Farbfeld.
        knopf->setCheckable(true);
        knopf->setCursor(Qt::PointingHandCursor);
        knopf->setFocusPolicy(Qt::NoFocus);
        knopf->setFont(Style::capsFont(knopf->font()));
        knopf->setStyleSheet(
            QStringLiteral("QPushButton { background: transparent; border: 1px solid transparent;"
                           " border-radius: 6px; color: %1; padding: 0 9px; }"
                           " QPushButton:hover { color: %2; }"
                           " QPushButton:checked { background: %3; border-color: %4; color: %2; }")
                .arg(Style::kTextScale(), Style::kTextPrimary(), Style::kInsetBg(), Style::kInsetBorder()));
    }

    QList<QPushButton*> m_knoepfe;
    QPushButton* m_mehr;
};

} // namespace

// Die Kennzahlen im Kopf des Logs. Gezeichnet wird, was ganz passt.
class KopfZahlen : public QWidget {
public:
    explicit KopfZahlen(QWidget* parent = nullptr)
        : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setStyleSheet(QStringLiteral("background: transparent;"));
        setMinimumWidth(1);
        setFixedHeight(24);
    }

    // Schmaler Logkopf: "Pkt" und "/ h", ohne ODX (das steht neben der
    // Karte).
    void setzeKurz(bool kurz) { m_kurz = kurz; }

    void setze(int qsos, qint64 punkte, int jeStunde, double odxKm)
    {
        m_teile = {
            {gruppiert(qsos), QStringLiteral("QSOs"), false},
            {gruppiert(punkte), QStringLiteral("Punkte"), true},
            {gruppiert(jeStunde), QStringLiteral("je Stunde"), false},
            {odxKm > 0 ? QStringLiteral("%1 km").arg(gruppiert(qRound64(odxKm))) : Style::unknownDash(),
             QStringLiteral("ODX"), false},
        };
        if (m_kurz) {
            m_teile[1].name = QStringLiteral("Pkt");
            m_teile[2].name = QStringLiteral("/ h");
            m_teile.removeLast();
        }
        QStringList text;
        for (const Teil& t : std::as_const(m_teile)) {
            text << QStringLiteral("%1 %2").arg(t.wert, t.name);
        }
        setToolTip(text.join(QStringLiteral(" · ")));
        m_text = text.join(QStringLiteral(" · "));
        update();
    }

    QString text() const { return m_text; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::TextAntialiasing, true);
        const QFont wert = Style::monoFont(font(), Style::kFontSub, QFont::Bold);
        const QFont name = Style::capsFont(font(), Style::kFontCaption);
        const int grund = (height() + QFontMetrics(wert).capHeight()) / 2;
        double x = 4.0;
        for (const Teil& t : std::as_const(m_teile)) {
            const double breiteWert = QFontMetricsF(wert).horizontalAdvance(t.wert);
            const double breiteName = QFontMetricsF(name).horizontalAdvance(t.name.toUpper());
            if (x + breiteWert + 5.0 + breiteName > width()) {
                break;
            }
            p.setFont(wert);
            p.setPen(QColor(t.betont ? Style::kAmberText() : Style::kTextPrimary()));
            p.drawText(QPointF(x, grund), t.wert);
            x += breiteWert + 5.0;
            p.setFont(name);
            p.setPen(QColor(Style::kTextScale()));
            p.drawText(QPointF(x, grund), t.name.toUpper());
            x += breiteName + 16.0;
        }
    }

private:
    struct Teil {
        QString wert;
        QString name;
        bool betont;
    };
    QList<Teil> m_teile;
    QString m_text;
    bool m_kurz = false;
};

AnsichtZeit::AnsichtZeit(QWidget* parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("ansichtZeit"));
    setStyleSheet(QStringLiteral("background: transparent;"));
    auto* zeile = new QHBoxLayout(this);
    zeile->setContentsMargins(0, 0, 0, 0);
    zeile->setSpacing(18);
    const auto label = [this, zeile](const QFont& schrift, const QString& farbe) {
        auto* l = new QLabel(this);
        l->setFont(schrift);
        l->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(farbe));
        zeile->addWidget(l, 0, Qt::AlignVCenter);
        return l;
    };
    m_name = label(Style::capsFont(font(), Style::kFontCaption), Style::kTextScale());
    // Nie das Fenster breiter druecken, nur weil ein Contest lang heisst.
    m_name->setMinimumWidth(1);
    m_rest = label(Style::monoFont(font(), 14), Style::kTextPrimary());
    m_uhr = label(Style::monoFont(font(), 20, QFont::DemiBold), Style::kTextPrimary());
    m_uhr->setObjectName(QStringLiteral("ansichtUhr"));
    m_utc = label(Style::capsFont(font(), Style::kFontCaption), Style::kTextScale());
    m_utc->setText(QStringLiteral("UTC"));

    auto* uhr = new QTimer(this);
    uhr->setInterval(1000);
    connect(uhr, &QTimer::timeout, this, [this] { takt(); });
    uhr->start();
    takt();
}

QString AnsichtZeit::restText(const QDateTime& jetzt, const QDateTime& start, const QDateTime& ende)
{
    const auto dauer = [](qint64 sekunden) {
        return QStringLiteral("%1:%2 h")
            .arg(sekunden / 3600, 2, 10, QLatin1Char('0'))
            .arg((sekunden % 3600) / 60, 2, 10, QLatin1Char('0'));
    };
    if (!ende.isValid()) {
        return QString();
    }
    if (start.isValid() && jetzt < start) {
        const qint64 bis = jetzt.secsTo(start);
        // Weiter als eine Woche weg sagt eine Stundenzahl nichts.
        return bis > 7 * 24 * 3600
            ? QStringLiteral("Start %1 UTC").arg(start.toUTC().toString(QStringLiteral("dd.MM. HH:mm")))
            : QStringLiteral("Start in %1").arg(dauer(bis));
    }
    if (jetzt > ende) {
        return QStringLiteral("Beendet");
    }
    return QStringLiteral("noch %1").arg(dauer(jetzt.secsTo(ende)));
}

QString AnsichtZeit::kurzName(const QString& name)
{
    QString kurz = name.section(QStringLiteral(" ("), 0, 0).trimmed();
    const QString strich = QStringLiteral(" \u2014 ");
    if (kurz.contains(strich)) {
        // "WAEDC -- Worked All Europe CW": die Betriebsart bleibt.
        const QString letztes = kurz.section(QLatin1Char(' '), -1);
        kurz = kurz.section(strich, 0, 0);
        if (letztes == QLatin1String("CW") || letztes == QLatin1String("SSB") || letztes == QLatin1String("RTTY")) {
            kurz += QLatin1Char(' ') + letztes;
        }
    }
    kurz.replace(QStringLiteral("Region 1"), QStringLiteral("R1"));
    kurz.remove(QStringLiteral(" Contest"));
    return kurz.simplified();
}

void AnsichtZeit::setzeContest(const QString& name, const QDateTime& startUtc, const QDateTime& endUtc,
                               bool restZeigen)
{
    m_name->setText(kurzName(name));
    m_name->setToolTip(name);
    m_start = startUtc;
    m_ende = endUtc;
    m_restZeigen = restZeigen;
    takt();
}

void AnsichtZeit::takt()
{
    const QDateTime jetzt = QDateTime::currentDateTimeUtc();
    m_uhr->setText(jetzt.time().toString(QStringLiteral("HH:mm:ss")));
    const QString rest = m_restZeigen ? restText(jetzt, m_start, m_ende) : QString();
    m_rest->setText(rest);
    m_rest->setVisible(!rest.isEmpty());
}

// Ein Kasten mit Panelkopf, wie die Panels der freien Anordnung.
class AnsichtKasten : public QWidget {
public:
    AnsichtKasten(const QString& name, const QString& titel, QWidget* parent)
        : QWidget(parent)
        , m_kopf(new PanelHeaderBar(titel, this))
        , m_anordnung(new QVBoxLayout(this))
    {
        Style::applyPanelFrameStyle(this, name);
        m_anordnung->setContentsMargins(1, 1, 1, 1);
        m_anordnung->setSpacing(0);
        m_anordnung->addWidget(m_kopf);
    }

    PanelHeaderBar* kopf() const { return m_kopf; }
    void hinzu(QWidget* w, int streckung = 0)
    {
        m_anordnung->addWidget(w, streckung);
        w->show();
    }

private:
    PanelHeaderBar* m_kopf;
    QVBoxLayout* m_anordnung;
};

QString AnsichtWidget::schluessel(Art art)
{
    switch (art) {
    case Art::LogZuerst: return QStringLiteral("log");
    case Art::KarteAlsBuehne: return QStringLiteral("karte");
    case Art::DreiZonen: return QStringLiteral("zonen");
    case Art::Frei: break;
    }
    return QStringLiteral("frei");
}

AnsichtWidget::Art AnsichtWidget::artAus(const QString& schluessel)
{
    for (const Art art : {Art::LogZuerst, Art::KarteAlsBuehne, Art::DreiZonen}) {
        if (AnsichtWidget::schluessel(art) == schluessel) {
            return art;
        }
    }
    return Art::Frei;
}

QString AnsichtWidget::titel(Art art)
{
    switch (art) {
    case Art::LogZuerst: return QStringLiteral("Log zuerst");
    case Art::KarteAlsBuehne: return QStringLiteral("Karte als Bühne");
    case Art::DreiZonen: return QStringLiteral("Drei Zonen");
    case Art::Frei: break;
    }
    return QStringLiteral("Frei");
}

AnsichtWidget::AnsichtWidget(Art art, const Teile& teile, QWidget* parent)
    : QWidget(parent)
    , m_art(art)
    , m_teile(teile)
{
    setObjectName(QStringLiteral("ansicht"));

    m_logKasten = baueLogKasten();

    QStringList ids{QStringLiteral("chat"), QStringLiteral("skeds"), QStringLiteral("bandmap")};
    switch (art) {
    case Art::LogZuerst:
        ids << QStringLiteral("checkpartial") << QStringLiteral("ratemeter");
        break;
    case Art::KarteAlsBuehne:
        ids << QStringLiteral("checkpartial");
        break;
    case Art::DreiZonen:
        ids << QStringLiteral("ratemeter");
        break;
    case Art::Frei:
        break;
    }
    if (teile.wasserfall != nullptr) {
        ids << QStringLiteral("wasserfall");
    }
    m_reiterKasten = baueReiterKasten(ids);

    m_karteKasten = baueKasten(QStringLiteral("ansichtKarte"), QStringLiteral("Karte / Verbindungen"));
    m_karteKasten->kopf()->setOptionsAffordanceEnabled(true);
    connect(m_karteKasten->kopf(), &PanelHeaderBar::optionsRequested, this,
            [this] { emit optionenGefragt(QStringLiteral("map")); });
    // Die Ansicht rechnet die Hoehen selbst; im niedrigen Fenster zeichnet
    // die Karte kleiner, statt unten abgeschnitten zu werden.
    teile.karte->setMinimumSize(1, 1);
    if (art == Art::LogZuerst) {
        // Wie im Entwurf: Luft links und rechts, die Karte steht nicht
        // am Rand des Kastens.
        auto* halter = new QWidget(this);
        m_kartenLuft = new QHBoxLayout(halter);
        m_kartenLuft->setContentsMargins(0, 0, 0, 0); // ordne() setzt die Breite
        m_kartenLuft->addWidget(teile.karte);
        teile.karte->show();
        m_karteKasten->hinzu(halter, 1);
    } else {
        m_karteKasten->hinzu(teile.karte, 1);
    }
    // In den Bildern steht die Peilung als Zahl in der Spalte ("Beam ·
    // Rotor 1"), keine Scheibe auf der Karte. Der Haken des Bedieners
    // bleibt, wie er ist, und gilt in der freien Anordnung weiter.
    teile.karte->setzeScheibenAus(art != Art::KarteAlsBuehne);
    teile.karte->setzeBildform(true);
    if (art == Art::DreiZonen) {
        // Dort hat die Karte keinen Kopf; der ⚙ sitzt rechts oben in
        // ihrer eigenen Leiste.
        m_karteKasten->kopf()->hide();
        teile.karte->setzeOptionenKnopf(true);
        connect(teile.karte, &MapWidget::optionenGefragt, this,
                [this] { emit optionenGefragt(QStringLiteral("map")); });
    }

    switch (art) {
    case Art::LogZuerst:
        teile.ziel->setzeForm(SuggestionPanel::Form::Leiste);
        teile.ziel->setParent(this);
        teile.ziel->show();
        break;
    case Art::KarteAlsBuehne: {
        teile.ziel->setzeForm(SuggestionPanel::Form::Spalte);
        RotorWidget* rotor = teile.rotorFelder.value(0);
        if (rotor != nullptr && teile.rotorReihe != nullptr) {
            // Ziel und darunter das echte Feld von Rotor 1.
            m_spalte = new QWidget(this);
            m_spalte->setStyleSheet(QStringLiteral("background: transparent;"));
            auto* v = new QVBoxLayout(m_spalte);
            // Wie im Entwurf: Ziel, Tasten und Rotorfeld gleich breit und
            // gegenueber den Zahlen darueber eingerueckt.
            v->setContentsMargins(9, 0, 0, 0);
            v->setSpacing(10);
            v->addWidget(teile.ziel);
            teile.ziel->show();
            teile.rotorReihe->entfernen(rotor);
            rotor->setParent(m_spalte);
            rotor->setzeKlein(true);
            rotor->setFixedSize(kSpaltenRotorBreite, kSpaltenRotorHoehe);
            v->addWidget(rotor, 0, Qt::AlignHCenter);
            rotor->show();
            teile.karte->setzeSpaltenWidget(m_spalte);
            teile.karte->setzeScheibenAus(true);
        } else {
            teile.karte->setzeSpaltenWidget(teile.ziel);
            teile.karte->setzeScheibenErzwungen(true);
        }
        break;
    }
    case Art::DreiZonen:
        m_rotorKasten = baueKasten(QStringLiteral("ansichtRotoren"), QStringLiteral("Rotoren"));
        m_rotorKasten->kopf()->setOptionsAffordanceEnabled(true);
        connect(m_rotorKasten->kopf(), &PanelHeaderBar::optionsRequested, this,
                [this] { emit optionenGefragt(QStringLiteral("rotorrow")); });
        for (RotorWidget* rotor : std::as_const(teile.rotorFelder)) {
            rotor->setzeKlein(true);
        }
        {
            // Luft um die Felder, wie im Bild.
            auto* halter = new QWidget(m_rotorKasten);
            halter->setStyleSheet(QStringLiteral("background: transparent;"));
            auto* v = new QVBoxLayout(halter);
            v->setContentsMargins(8, 6, 8, 0);
            v->addWidget(teile.rotoren);
            teile.rotoren->show();
            m_rotorKasten->hinzu(halter, 1);
        }
        teile.ziel->setzeForm(SuggestionPanel::Form::Zeile);
        m_rotorKasten->hinzu(teile.ziel);
        // Der Eingabeblock in seinem eigenen Kasten mit Messingrand.
        if (QWidget* block = teile.log->gibBlockHer()) {
            m_eingabeKasten = new QWidget(this);
            m_eingabeKasten->setObjectName(QStringLiteral("ansichtEingabe"));
            m_eingabeKasten->installEventFilter(this);
            m_eingabeKasten->setAttribute(Qt::WA_StyledBackground, true);
            m_eingabeKasten->setStyleSheet(
                QStringLiteral("QWidget#ansichtEingabe { background: %1; border: 1px solid %2;"
                               " border-radius: 7px; }")
                    .arg(Style::kPanelBg(), Style::kAmberBorder()));
            auto* v = new QVBoxLayout(m_eingabeKasten);
            v->setContentsMargins(1, 1, 1, 1);
            v->addStretch(1);
            v->addWidget(block);
            v->addStretch(1);
            block->show();
            m_eingabeKasten->show();
        }
        break;
    case Art::Frei:
        break;
    }

    auto* takt = new QTimer(this);
    takt->setInterval(30 * 1000);
    connect(takt, &QTimer::timeout, this, &AnsichtWidget::kennzahlenGefragt);
    takt->start();
}

AnsichtWidget::~AnsichtWidget() = default;

AnsichtKasten* AnsichtWidget::baueKasten(const QString& name, const QString& titel)
{
    auto* kasten = new AnsichtKasten(name, titel, this);
    kasten->show();
    return kasten;
}

AnsichtKasten* AnsichtWidget::baueLogKasten()
{
    AnsichtKasten* kasten = baueKasten(QStringLiteral("ansichtLog"), QStringLiteral("Log"));
    m_zahlen = new KopfZahlen(this);
    m_zahlen->setzeKurz(m_art == Art::KarteAlsBuehne);
    kasten->kopf()->setzeMitte(m_zahlen);
    // Die Uhr steht in den Ansichten gross rechts oben (Blatt 1 bis 3),
    // nicht noch einmal im Logkopf.
    kasten->kopf()->setOptionsAffordanceEnabled(true);
    connect(kasten->kopf(), &PanelHeaderBar::optionsRequested, this,
            [this] { emit optionenGefragt(QStringLiteral("unifiedlog")); });
    if (m_teile.cwMakros != nullptr) {
        kasten->hinzu(m_teile.cwMakros);
    }
    m_teile.log->setzeBlockEingabe(true);
    m_teile.log->setzeLoggenKnopf(m_art == Art::DreiZonen);
    kasten->hinzu(m_teile.log, 1);
    m_teile.log->setzeBlockbild(blockbild(m_art));
    return kasten;
}

AnsichtKasten* AnsichtWidget::baueReiterKasten(const QStringList& ids)
{
    AnsichtKasten* kasten = baueKasten(QStringLiteral("ansichtReiter"), QString());
    auto* leiste = new ReiterLeiste(this);
    kasten->kopf()->setzeMitte(leiste);
    m_stapel = new QStackedWidget(this);
    connect(kasten->kopf(), &PanelHeaderBar::optionsRequested, this,
            [this] { emit optionenGefragt(QStringLiteral("chat")); });

    for (const QString& id : ids) {
        QWidget* seite = nullptr;
        QString name;
        if (id == QStringLiteral("chat")) {
            name = QStringLiteral("Chat");
            seite = new QWidget(m_stapel);
            auto* v = new QVBoxLayout(seite);
            v->setContentsMargins(0, 0, 0, 0);
            v->setSpacing(0);
            m_teile.chat->setzeImReiter(true);
            v->addWidget(m_teile.chat, 1);
            m_teile.chat->show();
            QWidget* zeile = m_teile.log->gibChatZeileHer();
            v->addWidget(zeile);
            zeile->show();
        } else if (id == QStringLiteral("skeds")) {
            name = QStringLiteral("Skeds");
            seite = m_teile.skeds;
        } else if (id == QStringLiteral("bandmap")) {
            name = QStringLiteral("Bandmap");
            seite = m_teile.bandmap;
        } else if (id == QStringLiteral("checkpartial")) {
            name = QStringLiteral("Check");
            seite = m_teile.check;
        } else if (id == QStringLiteral("ratemeter")) {
            name = QStringLiteral("Rate");
            seite = m_teile.rate;
        } else if (id == QStringLiteral("wasserfall")) {
            name = QStringLiteral("Wasserfall");
            seite = m_teile.wasserfall;
        }
        if (seite == nullptr) {
            continue;
        }
        m_stapel->addWidget(seite);
        m_reiterIds << id;
        QPushButton* knopf = leiste->neuerReiter(name);
        knopf->setObjectName(QStringLiteral("reiter_%1").arg(id));
        m_reiterKnoepfe << knopf;
        if (id == QStringLiteral("chat")) {
            m_chatReiter = knopf;
        }
        connect(knopf, &QPushButton::clicked, this, [this, id] { waehleReiter(id); });
    }
    kasten->hinzu(m_stapel, 1);
    m_reiterKasten = kasten;
    waehleReiter(m_reiterIds.value(0));
    connect(m_teile.chat, &ChatPanelWidget::standGeaendert, this, &AnsichtWidget::zeigeChatZahl);
    zeigeChatZahl();
    return kasten;
}

void AnsichtWidget::zeigeChatZahl()
{
    if (m_chatReiter == nullptr || m_zurueckgegeben) {
        return;
    }
    const int zeilen = m_teile.chat->gezeigteZeilen();
    m_chatReiter->setText(zeilen > 0 ? QStringLiteral("Chat %1").arg(zeilen) : QStringLiteral("Chat"));
    // Verbindung und Filter stehen am Reiter, nicht in einer eigenen Zeile.
    m_chatReiter->setToolTip(m_teile.chat->standText());
    static_cast<ReiterLeiste*>(m_chatReiter->parentWidget())->ordne();
}

void AnsichtWidget::waehleReiter(const QString& id)
{
    const int index = m_reiterIds.indexOf(id);
    if (index < 0 || m_stapel == nullptr) {
        return;
    }
    m_stapel->setCurrentIndex(index);
    for (int i = 0; i < m_reiterKnoepfe.size(); ++i) {
        m_reiterKnoepfe.at(i)->setChecked(i == index);
    }
    if (!m_reiterKnoepfe.isEmpty()) {
        static_cast<ReiterLeiste*>(m_reiterKnoepfe.first()->parentWidget())->ordne();
    }
    if (m_reiterKasten != nullptr) {
        // Nur der Chat hat Einstellungen hinter dem ⚙.
        m_reiterKasten->kopf()->setOptionsAffordanceEnabled(id == QStringLiteral("chat"));
    }
}

QString AnsichtWidget::reiter() const
{
    return m_stapel != nullptr ? m_reiterIds.value(m_stapel->currentIndex()) : QString();
}

QStringList AnsichtWidget::reiterKennungen() const
{
    return m_reiterIds;
}

void AnsichtWidget::gibZurueck()
{
    if (m_zurueckgegeben) {
        return;
    }
    m_zurueckgegeben = true;

    disconnect(m_teile.chat, nullptr, this, nullptr);
    disconnect(m_teile.karte, nullptr, this, nullptr);
    m_teile.karte->setzeSpaltenWidget(nullptr);
    m_teile.karte->setzeScheibenErzwungen(false);
    m_teile.karte->setzeScheibenAus(false);
    m_teile.karte->setzeBildform(false);
    m_teile.karte->setzeOptionenKnopf(false);
    // Das Ziel und die Rotorfelder zurueck an ihre Plaetze.
    if (m_spalte != nullptr) {
        m_teile.ziel->setParent(this);
        RotorWidget* rotor = m_teile.rotorFelder.value(0);
        if (rotor != nullptr && rotor->parentWidget() == m_spalte) {
            rotor->setMinimumSize(0, 0);
            rotor->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
            rotor->setzeKlein(false);
            rotor->setMinimumSize(rotor->minimumSizeHint());
            m_teile.rotorReihe->einfuegen(0, rotor);
        }
        m_spalte->deleteLater();
        m_spalte = nullptr;
    }
    for (RotorWidget* feld : std::as_const(m_teile.rotorFelder)) {
        feld->setzeKlein(false);
    }
    m_teile.log->nimmBlockZurueck();
    m_teile.karte->setMinimumSize(m_teile.karte->minimumSizeHint());
    m_teile.log->nimmChatZeileZurueck();
    m_teile.log->setzeBlockEingabe(false);
    m_teile.chat->setzeImReiter(false);
    m_teile.ziel->setzeForm(SuggestionPanel::Form::Panel);

    // Was noch in der Ansicht haengt, loslassen -- sonst ginge es mit
    // ihr unter. Das Ziel neben der Karte haengt an der Karte.
    for (QWidget* w : {static_cast<QWidget*>(m_teile.ziel), static_cast<QWidget*>(m_teile.log),
                       static_cast<QWidget*>(m_teile.karte), static_cast<QWidget*>(m_teile.chat), m_teile.skeds,
                       m_teile.check, m_teile.bandmap, m_teile.rate, m_teile.rotoren, m_teile.wasserfall,
                       m_teile.cwMakros}) {
        if (w == nullptr) {
            continue;
        }
        if (isAncestorOf(w) || w == m_teile.ziel) {
            w->hide();
            w->setParent(nullptr);
        }
    }
}

PanelHeaderBar* AnsichtWidget::kopf(const QString& id) const
{
    AnsichtKasten* kasten = nullptr;
    if (id == QStringLiteral("unifiedlog")) {
        kasten = m_logKasten;
    } else if (id == QStringLiteral("map")) {
        kasten = m_karteKasten;
    } else if (id == QStringLiteral("chat")) {
        kasten = m_reiterKasten;
    } else if (id == QStringLiteral("rotorrow")) {
        kasten = m_rotorKasten;
    }
    return kasten != nullptr ? kasten->kopf() : nullptr;
}

void AnsichtWidget::setzeKennzahlen(int qsos, qint64 punkte, int jeStunde, double odxKm)
{
    m_zahlen->setze(qsos, punkte, jeStunde, odxKm);
}

QString AnsichtWidget::kennzahlenText() const
{
    return m_zahlen->text();
}

QList<QRect> AnsichtWidget::kastenLagen() const
{
    QList<QRect> lagen;
    for (const AnsichtKasten* kasten : {m_logKasten, m_karteKasten, m_reiterKasten, m_rotorKasten}) {
        if (kasten != nullptr) {
            lagen << kasten->geometry();
        }
    }
    if (m_art == Art::LogZuerst) {
        lagen << m_teile.ziel->geometry();
    }
    if (m_eingabeKasten != nullptr) {
        lagen << m_eingabeKasten->geometry();
    }
    return lagen;
}

void AnsichtWidget::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    ordne();
}

// Von Hand gelegt statt ueber Layouts: die Anteile sollen sich mit dem
// Fenster aendern, und kein Inhalt soll die Spalten auseinanderschieben.
bool AnsichtWidget::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_eingabeKasten && event->type() == QEvent::LayoutRequest && !m_zurueckgegeben) {
        if (qMax(102, m_eingabeKasten->minimumSizeHint().height()) != m_eingabeKasten->height()) {
            QTimer::singleShot(0, this, [this] { ordne(); });
        }
    }
    return QWidget::eventFilter(watched, event);
}

void AnsichtWidget::ordne()
{
    if (m_zurueckgegeben || m_logKasten == nullptr) {
        return;
    }
    const int b = width();
    const int h = height();
    const auto anteil = [](int ganzes, double teil, double von) { return qRound(ganzes * teil / von); };

    if (m_art == Art::LogZuerst) {
        const int rechts = qMax(anteil(b, 536, kBlattBreite), qMin(400, qRound(b * 0.45)));
        const int links = b - kFuge - rechts;
        const int leiste = qMax(48, m_teile.ziel->sizeHint().height());
        int reiterHoehe = qBound(180, anteil(h, 212, kBlattHoehe), 320);
        // Die Karte braucht Hoehe: lieber ein kurzer Chat als ein
        // Streifen Karte.
        reiterHoehe = qMin(reiterHoehe, qMax(120, h - leiste - 2 * kFuge - 260));
        const int karte = h - leiste - reiterHoehe - 2 * kFuge;
        const int x = links + kFuge;
        m_logKasten->setGeometry(0, 0, links, h);
        // Unter 448 Breite faellt die Zahlenspalte neben der Karte weg --
        // die geht vor, dann wird die Luft schmaler.
        if (m_kartenLuft != nullptr) {
            const int luft = qBound(0, (rechts - 448) / 2, 22);
            m_kartenLuft->setContentsMargins(luft, 0, luft, 0);
        }
        m_karteKasten->setGeometry(x, 0, rechts, karte);
        m_reiterKasten->setGeometry(x, karte + kFuge, rechts, reiterHoehe);
        m_teile.ziel->setGeometry(x, h - leiste, rechts, leiste);
        return;
    }

    if (m_art == Art::KarteAlsBuehne) {
        const int links = qMin(qBound(540, anteil(b, 572, kBlattBreite), 760), qRound(b * 0.55));
        const int reiterHoehe = qBound(160, anteil(h, 208, kBlattHoehe), 300);
        m_logKasten->setGeometry(0, 0, links, h - reiterHoehe - kFuge);
        m_reiterKasten->setGeometry(0, h - reiterHoehe, links, reiterHoehe);
        m_karteKasten->setGeometry(links + kFuge, 0, b - links - kFuge, h);
        return;
    }

    // Drei Zonen. Im niedrigen Fenster geht das Log vor; 252 ist die
    // Hoehe, in der die Rotorfelder samt Zielzeile noch ganz sind.
    // 256 statt 258: so gehen im Blattmass zehn ganze Logzeilen auf.
    const int unten = h < 640 ? qMin(252, qRound(h * 0.5))
                              : qBound(256, anteil(h, 256, kBlattHoehe), 340);
    const int eingabe = m_eingabeKasten != nullptr ? qMax(102, m_eingabeKasten->minimumSizeHint().height()) : 0;
    const int oben = h - unten - kFuge - (eingabe > 0 ? eingabe + kFuge : 0);
    // Je Rotorfeld mindestens 132 nebeneinander.
    const int felder = qMax(2, int(m_teile.rotorFelder.size()));
    const int noetig = felder * 132 + (felder - 1) * 10 + 18;
    const int rotoren = b >= 900 ? qBound(noetig, anteil(b, 316, kBlattBreite), qMax(noetig, 420))
                                 : qMax(150, qRound(b * 0.30));
    const int rest = b - rotoren - 2 * kFuge;
    const int karte = anteil(rest, 548, 548 + 536);
    const int y = h - unten;
    m_logKasten->setGeometry(0, 0, b, oben);
    if (m_eingabeKasten != nullptr) {
        m_eingabeKasten->setGeometry(0, oben + kFuge, b, eingabe);
    }
    m_karteKasten->setGeometry(0, y, karte, unten);
    m_reiterKasten->setGeometry(karte + kFuge, y, rest - karte, unten);
    m_rotorKasten->setGeometry(b - rotoren, y, rotoren, unten);
}

} // namespace Contestprogramm
