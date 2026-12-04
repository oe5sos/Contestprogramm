#include "ui/AnsichtWidget.h"

#include "ui/ChatPanelWidget.h"
#include "ui/MapWidget.h"
#include "ui/PanelHeaderBar.h"
#include "ui/StyleKit.h"
#include "ui/SuggestionPanel.h"
#include "ui/UnifiedLogWidget.h"

#include <QFontMetricsF>
#include <QHBoxLayout>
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

    void setze(int qsos, qint64 punkte, int jeStunde, double odxKm)
    {
        m_teile = {
            {gruppiert(qsos), QStringLiteral("QSOs"), false},
            {gruppiert(punkte), QStringLiteral("Punkte"), true},
            {gruppiert(jeStunde), QStringLiteral("je Stunde"), false},
            {odxKm > 0 ? QStringLiteral("%1 km").arg(gruppiert(qRound64(odxKm))) : Style::unknownDash(),
             QStringLiteral("ODX"), false},
        };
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
};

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
    m_karteKasten->hinzu(teile.karte, 1);

    switch (art) {
    case Art::LogZuerst:
        teile.ziel->setzeForm(SuggestionPanel::Form::Leiste);
        teile.ziel->setParent(this);
        teile.ziel->show();
        break;
    case Art::KarteAlsBuehne:
        teile.ziel->setzeForm(SuggestionPanel::Form::Spalte);
        teile.karte->setzeSpaltenWidget(teile.ziel);
        teile.karte->setzeScheibenErzwungen(true);
        break;
    case Art::DreiZonen:
        m_rotorKasten = baueKasten(QStringLiteral("ansichtRotoren"), QStringLiteral("Rotoren"));
        m_rotorKasten->kopf()->setOptionsAffordanceEnabled(true);
        connect(m_rotorKasten->kopf(), &PanelHeaderBar::optionsRequested, this,
                [this] { emit optionenGefragt(QStringLiteral("rotorrow")); });
        m_rotorKasten->hinzu(teile.rotoren, 1);
        teile.ziel->setzeForm(SuggestionPanel::Form::Zeile);
        m_rotorKasten->hinzu(teile.ziel);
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
    kasten->kopf()->setzeMitte(m_zahlen);
    // Die Uhr gehoert fest ins Logfenster (Betreiber, 2026-09-11).
    kasten->kopf()->setClockVisible(true);
    kasten->kopf()->setOptionsAffordanceEnabled(true);
    connect(kasten->kopf(), &PanelHeaderBar::optionsRequested, this,
            [this] { emit optionenGefragt(QStringLiteral("unifiedlog")); });
    if (m_teile.cwMakros != nullptr) {
        kasten->hinzu(m_teile.cwMakros);
    }
    m_teile.log->setzeBlockEingabe(true);
    m_teile.log->setzeLoggenKnopf(m_art == Art::DreiZonen);
    kasten->hinzu(m_teile.log, 1);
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
        connect(knopf, &QPushButton::clicked, this, [this, id] { waehleReiter(id); });
    }
    kasten->hinzu(m_stapel, 1);
    m_reiterKasten = kasten;
    waehleReiter(m_reiterIds.value(0));
    return kasten;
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

    m_teile.karte->setzeSpaltenWidget(nullptr);
    m_teile.karte->setzeScheibenErzwungen(false);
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
    return lagen;
}

void AnsichtWidget::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    ordne();
}

// Von Hand gelegt statt ueber Layouts: die Anteile sollen sich mit dem
// Fenster aendern, und kein Inhalt soll die Spalten auseinanderschieben.
void AnsichtWidget::ordne()
{
    if (m_zurueckgegeben || m_logKasten == nullptr) {
        return;
    }
    const int b = width();
    const int h = height();

    if (m_art == Art::LogZuerst) {
        const int rechts = qMax(b - qRound(b * 0.615) - kFuge, qMin(400, qRound(b * 0.45)));
        const int links = b - kFuge - rechts;
        const int leiste = qMax(46, m_teile.ziel->sizeHint().height());
        int reiterHoehe = qBound(180, qRound(h * 0.36), 300);
        // Die Karte braucht Hoehe: lieber ein kurzer Chat als ein
        // Streifen Karte.
        reiterHoehe = qMin(reiterHoehe, qMax(120, h - leiste - 2 * kFuge - 260));
        const int karte = h - leiste - reiterHoehe - 2 * kFuge;
        const int x = links + kFuge;
        m_logKasten->setGeometry(0, 0, links, h);
        m_karteKasten->setGeometry(x, 0, rechts, karte);
        m_reiterKasten->setGeometry(x, karte + kFuge, rechts, reiterHoehe);
        m_teile.ziel->setGeometry(x, h - leiste, rechts, leiste);
        return;
    }

    if (m_art == Art::KarteAlsBuehne) {
        const int links = qMin(qBound(560, qRound(b * 0.40), 680), qRound(b * 0.55));
        const int reiterHoehe = qBound(160, qRound(h * 0.30), 260);
        m_logKasten->setGeometry(0, 0, links, h - reiterHoehe - kFuge);
        m_reiterKasten->setGeometry(0, h - reiterHoehe, links, reiterHoehe);
        m_karteKasten->setGeometry(links + kFuge, 0, b - links - kFuge, h);
        return;
    }

    // Drei Zonen.
    // Unter etwa 300 zeigen die Rotorfelder nur noch das Blatt ohne
    // Gradzahl darunter.
    // Im niedrigen Fenster geht das Log vor. 252 ist die Hoehe, in der
    // die Rotorfelder samt Zielzeile gerade noch ganz sind.
    const int unten = h < 640 ? qMin(252, qRound(h * 0.5))
                              : qMin(qBound(270, qRound(h * 0.43), 340), qRound(h * 0.5));
    const int oben = h - unten - kFuge;
    // Zwei Rotoren nebeneinander brauchen 2 x 186 + Abstand + Rahmen;
    // erst im wirklich schmalen Fenster stehen sie untereinander.
    const int rotoren = b >= 920 ? qMax(386, qRound(b * 0.23)) : qMax(190, qRound(b * 0.30));
    const int rest = b - rotoren - 2 * kFuge;
    const int karte = rest / 2;
    m_logKasten->setGeometry(0, 0, b, oben);
    m_karteKasten->setGeometry(0, oben + kFuge, karte, unten);
    m_reiterKasten->setGeometry(karte + kFuge, oben + kFuge, rest - karte, unten);
    m_rotorKasten->setGeometry(b - rotoren, oben + kFuge, rotoren, unten);
}

} // namespace Contestprogramm
