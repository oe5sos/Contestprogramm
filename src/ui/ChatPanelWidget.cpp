#include "ui/ChatPanelWidget.h"

#include "core/SpotCandidate.h"
#include "models/ChatFeedModel.h"
#include "ui/StyleKit.h"

#include <QAbstractTableModel>
#include <QEvent>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QStyle>
#include <QTableView>
#include <QTimer>
#include <QVBoxLayout>

namespace Contestprogramm {

namespace {

constexpr int kColumnWidths[ChatPanelWidget::ColumnCount] = {56, 44, 92, 74, 420};

// "1227 · 341°" muss ganz stehen: mit den nachgeschlagenen Locatoren
// hat fast jede Zeile eine Richtung, und 74 Punkte schnitten sie an.
int richtungsBreite(const QFont& font)
{
    return qMax(kColumnWidths[ChatPanelWidget::ColumnDistance],
                QFontMetrics(font).horizontalAdvance(QString::fromUtf8("9999 · 359°")) + 16);
}

} // namespace

// Beide Quellen in einer Liste, nach Zeit geordnet, älteste oben --
// dieselbe Leserichtung wie im Log und wie in jedem Chatfenster.
//
// Kein QSortFilterProxyModel und kein QConcatenateTablesProxyModel: die
// beiden ChatFeedModels bauen ihre sichtbaren Zeilen bei jedem
// Neubewerten komplett neu auf (rebuildVisibleRows), und ein Proxy
// darüber müsste jedes Mal mitsortieren. Eine eigene, flache Liste aus
// Zeigern auf (Modell, Zeile) ist hier weniger Mechanik und leichter zu
// lesen.
class MergedChatModel : public QAbstractTableModel {
    Q_OBJECT

public:
    explicit MergedChatModel(QObject* parent = nullptr) : QAbstractTableModel(parent) {}

    // Eine zusammengeführte Zeile: woher sie kam und was drinsteht.
    struct Zeile {
        bool ausKst = true;
        ChatFeedModel::FeedLine linie;
    };

    void setFeeds(ChatFeedModel* onKst, ChatFeedModel* cluster)
    {
        for (ChatFeedModel* alt : {m_onKst, m_cluster}) {
            if (alt) {
                disconnect(alt, nullptr, this, nullptr);
            }
        }
        m_onKst = onKst;
        m_cluster = cluster;
        for (ChatFeedModel* neu : {m_onKst, m_cluster}) {
            if (!neu) {
                continue;
            }
            connect(neu, &QAbstractItemModel::modelReset, this, &MergedChatModel::rebuild);
            connect(neu, &QAbstractItemModel::rowsInserted, this, &MergedChatModel::rebuild);
            connect(neu, &QAbstractItemModel::dataChanged, this, &MergedChatModel::rebuild);
            // Und für den Fall, dass die neue Zeile durch den Filter
            // fällt und es gar keine sichtbare gibt: in der Ansicht
            // "alles zeigen" steht sie hier trotzdem (siehe
            // ChatFeedModel::feedChanged()).
            connect(neu, &ChatFeedModel::feedChanged, this, &MergedChatModel::rebuild);
        }
        rebuild();
    }

    // In den festen Ansichten steht hinter der Richtung ein "°".
    void setzeMitGrad(bool an)
    {
        if (an == m_mitGrad) {
            return;
        }
        m_mitGrad = an;
        if (!m_rows.isEmpty()) {
            emit dataChanged(index(0, ChatPanelWidget::ColumnDistance),
                             index(m_rows.size() - 1, ChatPanelWidget::ColumnDistance), {Qt::DisplayRole});
        }
    }

    int rowCount(const QModelIndex& parent = QModelIndex()) const override
    {
        return parent.isValid() ? 0 : m_rows.size();
    }
    int columnCount(const QModelIndex& parent = QModelIndex()) const override
    {
        return parent.isValid() ? 0 : ChatPanelWidget::ColumnCount;
    }

    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override
    {
        if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size()) {
            return QVariant();
        }
        const Zeile& zeile = m_rows.at(index.row());

        if (role == Qt::DisplayRole) {
            switch (index.column()) {
            case ChatPanelWidget::ColumnTime:
                return zeile.linie.candidate.timestampUtc.toString(QStringLiteral("HH:mm"));
            case ChatPanelWidget::ColumnSource:
                return zeile.ausKst ? QStringLiteral("KST") : QStringLiteral("CLU");
            case ChatPanelWidget::ColumnCall:
                return zeile.linie.candidate.callsign;
            case ChatPanelWidget::ColumnDistance:
                // Nur wenn in der Zeile ein Locator stand -- sonst ein
                // Strich, keine erfundene Zahl (HAUSSTIL-Regel 7).
                if (!zeile.linie.distanceKnown) {
                    return Style::unknownDash();
                }
                return QStringLiteral("%1 · %2%3")
                    .arg(QString::number(qRound(zeile.linie.distanceKm)),
                          QString::number(qRound(zeile.linie.bearingDeg)),
                          m_mitGrad ? QStringLiteral("°") : QString());
            case ChatPanelWidget::ColumnText:
                // Der lesbare Text, nicht die Protokollzeile -- siehe
                // SpotCandidate::message. Fällt auf rawLine zurück,
                // falls eine Quelle ihn (noch) nicht setzt.
                return zeile.linie.candidate.message.isEmpty() ? zeile.linie.candidate.rawLine
                                                                : zeile.linie.candidate.message;
            default:
                return QVariant();
            }
        }
        // Gekuerzter Text steht ganz im Tooltip.
        if (role == Qt::ToolTipRole && index.column() == ChatPanelWidget::ColumnText) {
            return data(index, Qt::DisplayRole);
        }
        if (role == Qt::ForegroundRole) {
            // Was mich betrifft, zuerst -- auch wenn die Station schon
            // gearbeitet ist: wer mich anspricht, ist wichtiger als die
            // Frage, ob ich ihn schon im Log habe.
            if (betrifftMich(zeile)) {
                return QVariant::fromValue(QColor(Style::kMentionMagenta()));
            }
            // Schon gearbeitet: gedämpft. Das Auge soll an den offenen
            // Stationen hängenbleiben.
            if (zeile.linie.worked) {
                return QVariant::fromValue(QColor(Style::kTextInactive()));
            }
            if (index.column() == ChatPanelWidget::ColumnCall) {
                return QVariant::fromValue(QColor(Style::kTextPrimary()));
            }
            return QVariant::fromValue(QColor(Style::kTextSecondary()));
        }
        return QVariant();
    }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const override
    {
        if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
            return QAbstractTableModel::headerData(section, orientation, role);
        }
        switch (section) {
        case ChatPanelWidget::ColumnTime: return QStringLiteral("Zeit");
        case ChatPanelWidget::ColumnSource: return QStringLiteral("Quelle");
        case ChatPanelWidget::ColumnCall: return QStringLiteral("Call");
        case ChatPanelWidget::ColumnDistance: return QStringLiteral("km · °");
        case ChatPanelWidget::ColumnText: return QStringLiteral("Text");
        default: return QVariant();
        }
    }

    // Rufzeichen, Locator und Frequenz einer Zeile -- für den
    // Doppelklick.
    bool spotForRow(int row, QString* callsign, QString* grid, qint64* freqHz) const
    {
        if (row < 0 || row >= m_rows.size()) {
            return false;
        }
        const SpotCandidate& kandidat = m_rows.at(row).linie.candidate;
        if (callsign) {
            *callsign = kandidat.callsign;
        }
        if (grid) {
            *grid = kandidat.grid;
        }
        if (freqHz) {
            *freqHz = kandidat.freqHz;
        }
        return !kandidat.callsign.isEmpty();
    }

public slots:
    // Ob ALLE Zeilen gezeigt werden oder nur die gefilterten.
    void setOwnCallsign(const QString& callsign)
    {
        const QString neu = callsign.trimmed().toUpper();
        if (m_ownCallsign == neu) {
            return;
        }
        m_ownCallsign = neu;
        if (!m_rows.isEmpty()) {
            emit dataChanged(index(0, 0), index(m_rows.size() - 1, ChatPanelWidget::ColumnCount - 1),
                             {Qt::ForegroundRole});
        }
    }

    QString ownCallsign() const { return m_ownCallsign; }

    // Betrifft mich diese Zeile? Wenn mein Rufzeichen darin steht --
    // als eigenes Wort, nicht als Teil eines anderen Rufzeichens:
    // "OE5SOS" darf nicht in "OE5SOSX" anschlagen. ON4KST schreibt die
    // Anrede mitten in den Text ("OE5SOS de DL1ABC ..."), deshalb wird
    // der ganze Text durchsucht und nicht nur ein Empfängerfeld.
    bool betrifftMich(const Zeile& zeile) const
    {
        if (m_ownCallsign.isEmpty()) {
            return false;
        }
        if (zeile.linie.candidate.callsign.trimmed().compare(m_ownCallsign, Qt::CaseInsensitive) == 0) {
            return true;
        }
        const QString text = zeile.linie.candidate.message.isEmpty() ? zeile.linie.candidate.rawLine
                                                                      : zeile.linie.candidate.message;
        int ab = 0;
        while (true) {
            const int pos = text.indexOf(m_ownCallsign, ab, Qt::CaseInsensitive);
            if (pos < 0) {
                return false;
            }
            const bool linksFrei = pos == 0 || !(text.at(pos - 1).isLetterOrNumber() || text.at(pos - 1) == QLatin1Char('/'));
            const int nach = pos + m_ownCallsign.size();
            const bool rechtsFrei = nach >= text.size()
                                     || !(text.at(nach).isLetterOrNumber() || text.at(nach) == QLatin1Char('/'));
            if (linksFrei && rechtsFrei) {
                return true;
            }
            ab = pos + 1;
        }
    }

    void setShowAll(bool alle)
    {
        if (m_alleZeigen == alle) {
            return;
        }
        m_alleZeigen = alle;
        rebuild();
    }
    bool showsAll() const { return m_alleZeigen; }
    // Wie viele Zeilen insgesamt hereinkamen -- für den Hinweis "x von y".
    int totalCount() const
    {
        int summe = 0;
        for (ChatFeedModel* modell : {m_onKst, m_cluster}) {
            if (modell) {
                summe += modell->lineCount();
            }
        }
        return summe;
    }

    void rebuild()
    {
        beginResetModel();
        m_rows.clear();
        const auto sammle = [this](ChatFeedModel* modell, bool ausKst) {
            if (!modell) {
                return;
            }
            // Standardmäßig nur die gefilterten Zeilen. Martin,
            // 2026-09-28: "alles was mich nicht erreicht bzw. was
            // absolut nicht funktionieren kann möchte ich gefiltert
            // haben um nicht 1000 unnötige chat zu sehen." Das Filtern
            // ist also gewollt -- es soll nur nicht UNSICHTBAR
            // geschehen: die Kopfzeile sagt, wie viele Zeilen gerade
            // stehen und wie viele hereinkamen, und über den ⚙ lässt
            // sich alles zeigen.
            if (!m_alleZeigen) {
                for (int r = 0; r < modell->rowCount(); ++r) {
                    Zeile zeile;
                    zeile.ausKst = ausKst;
                    // candidateAt() geht über die SICHTBAREN Zeilen;
                    // die Entfernung dazu holt lineAt() nicht, also aus
                    // dem Modell lesen.
                    zeile.linie.candidate = modell->candidateAt(r);
                    zeile.linie.worked =
                        modell->data(modell->index(r, ChatFeedModel::ColumnCallsign), ChatFeedModel::DupeRole)
                            .toBool();
                    const QString km = modell->data(modell->index(r, ChatFeedModel::ColumnDistanceKm)).toString();
                    zeile.linie.distanceKnown = !km.isEmpty() && km != Style::unknownDash();
                    zeile.linie.distanceKm = km.toDouble();
                    zeile.linie.bearingDeg =
                        modell->data(modell->index(r, ChatFeedModel::ColumnBearingDeg)).toString().toDouble();
                    m_rows.append(zeile);
                }
                return;
            }
            for (int i = 0; i < modell->lineCount(); ++i) {
                Zeile zeile;
                zeile.ausKst = ausKst;
                zeile.linie = modell->lineAt(i);
                m_rows.append(zeile);
            }
        };
        sammle(m_onKst, true);
        sammle(m_cluster, false);
        std::stable_sort(m_rows.begin(), m_rows.end(), [](const Zeile& a, const Zeile& b) {
            return a.linie.candidate.timestampUtc < b.linie.candidate.timestampUtc;
        });
        endResetModel();
    }

private:
    QString m_ownCallsign;
    ChatFeedModel* m_onKst = nullptr;
    ChatFeedModel* m_cluster = nullptr;
    bool m_mitGrad = false;
    QVector<Zeile> m_rows;
    bool m_alleZeigen = false;
};

namespace {

// Eine Zeile, die in der Mitte kuerzt, statt rechts abgeschnitten zu
// werden: vorne der Verbindungsstand, hinten die Zeilenzahl bleiben
// lesbar. text() behaelt den ganzen Wortlaut.
class GekuerzteZeile : public QLabel {
public:
    explicit GekuerzteZeile(QWidget* parent)
        : QLabel(parent)
    {
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    }
    QSize minimumSizeHint() const override { return QSize(0, QLabel::minimumSizeHint().height()); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setFont(font());
        p.setPen(palette().color(QPalette::WindowText));
        const QString anzeige =
            QFontMetrics(font()).elidedText(text().toUpper(), Qt::ElideMiddle, contentsRect().width() - 4);
        p.drawText(contentsRect(), Qt::AlignLeft | Qt::AlignVCenter, anzeige);
    }
};

} // namespace

ChatPanelWidget::ChatPanelWidget(QWidget* parent)
    : QWidget(parent)
    , m_model(new MergedChatModel(this))
    , m_table(new QTableView(this))
    , m_input(new QLineEdit(this))
    , m_sendButton(new QPushButton(QStringLiteral("Senden"), this))
    , m_status(new GekuerzteZeile(this))
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);

    m_status->setObjectName(QLatin1String(kStatusObjectName));
    m_status->setFont(Style::capsFont(m_status->font()));
    m_status->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(Style::kTextScale()));
    layout->addWidget(m_status);

    m_table->setObjectName(QLatin1String(kTableObjectName));
    m_table->setModel(m_model);
    m_table->horizontalHeader()->hide();
    m_table->verticalHeader()->hide();
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setShowGrid(false);
    m_table->setFont(Style::monoFont(m_table->font(), Style::kFontBody));
    m_table->verticalHeader()->setDefaultSectionSize(QFontMetrics(m_table->font()).height() + 8);
    for (int spalte = 0; spalte < ColumnCount; ++spalte) {
        m_table->setColumnWidth(spalte, kColumnWidths[spalte]);
    }
    m_table->setColumnWidth(ColumnDistance, richtungsBreite(m_table->font()));
    m_table->horizontalHeader()->setStretchLastSection(true);
    // Als Reiter: der Rest ueber den ganzen Zeilen (siehe passeZeilenAn).
    m_zeilenRest = new QWidget(this);
    m_zeilenRest->setFixedHeight(0);
    m_zeilenRest->hide();
    layout->addWidget(m_zeilenRest);
    layout->addWidget(m_table, 1);
    m_table->installEventFilter(this);

    // Neueste Zeile im Blick behalten -- ein Chat, der nicht mitläuft,
    // ist keiner. ABER nur, solange der Bediener auch unten steht: wer
    // hochgescrollt hat, liest gerade etwas (im UKW-Contest werden die
    // Skeds über diesen Chat ausgemacht), und alle paar Sekunden kommt
    // eine neue Zeile herein. Ohne diese Unterscheidung riss ihn jede
    // davon zurück ans Ende -- und wer hochgescrollt war, landete nach
    // dem Umbau der Liste sogar ganz oben, weil eine zurückgesetzte
    // Ansicht dort anfängt.
    connect(m_model, &QAbstractItemModel::modelAboutToBeReset, this, [this]() {
        const QScrollBar* leiste = m_table->verticalScrollBar();
        // Zwei Zeilen Spielraum: "unten" heißt nicht "auf den
        // Bildpunkt genau unten".
        m_warUnten = leiste->value() >= leiste->maximum() - 2;
        m_vorigerBildlauf = leiste->value();
    });
    connect(m_model, &QAbstractItemModel::modelReset, this, [this]() {
        if (m_warUnten) {
            m_table->scrollToBottom();
        } else {
            // Die Zeilen kommen hinten dazu, also steht an derselben
            // Stelle noch dasselbe.
            QScrollBar* leiste = m_table->verticalScrollBar();
            leiste->setValue(qMin(m_vorigerBildlauf, leiste->maximum()));
        }
        updateStatusLine();
    });
    connect(m_model, &QAbstractItemModel::modelAboutToBeReset, this, [this]() { m_baut = m_imReiter; });
    connect(m_model, &QAbstractItemModel::modelReset, this, [this]() {
        m_neuAufgebaut = m_imReiter;
        zeilenSpaeterAnpassen();
    });
    connect(m_table->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int wert) {
        if (m_imReiter && !m_baut) {
            m_warUnten = wert >= m_table->verticalScrollBar()->maximum() - 2;
        }
    });

    connect(m_table, &QTableView::doubleClicked, this, [this](const QModelIndex& index) {
        QString callsign;
        QString grid;
        qint64 freqHz = 0;
        if (m_model->spotForRow(index.row(), &callsign, &grid, &freqHz) && !callsign.isEmpty()) {
            emit candidateActivated(callsign, grid, freqHz);
        }
    });

    auto* eingabeZeile = new QHBoxLayout;
    eingabeZeile->setContentsMargins(0, 0, 0, 0);
    eingabeZeile->setSpacing(6);
    m_input->setObjectName(QLatin1String(kInputObjectName));
    m_input->setPlaceholderText(QStringLiteral("Nachricht an ON4KST ..."));
    eingabeZeile->addWidget(m_input, 1);
    m_sendButton->setObjectName(QLatin1String(kSendButtonObjectName));
    eingabeZeile->addWidget(m_sendButton);
    layout->addLayout(eingabeZeile);

    connect(m_input, &QLineEdit::returnPressed, this, &ChatPanelWidget::sendCurrentInput);
    connect(m_sendButton, &QPushButton::clicked, this, &ChatPanelWidget::sendCurrentInput);
}

void ChatPanelWidget::setFeedModels(ChatFeedModel* onKst, ChatFeedModel* cluster)
{
    m_model->setFeeds(onKst, cluster);
}

void ChatPanelWidget::setOwnCallsign(const QString& callsign)
{
    if (m_model) {
        m_model->setOwnCallsign(callsign);
    }
}

QString ChatPanelWidget::ownCallsign() const
{
    return m_model ? m_model->ownCallsign() : QString();
}

void ChatPanelWidget::setConnectionStatus(const QString& text)
{
    m_connectionText = text;
    updateStatusLine();
}

void ChatPanelWidget::setShowAll(bool showAll)
{
    m_model->setShowAll(showAll);
    updateStatusLine();
}

bool ChatPanelWidget::showsAll() const
{
    return m_model->showsAll();
}

// "ON4KST: verbunden · 12 von 87 Zeilen (gefiltert)" -- damit sichtbar
// ist, DASS gefiltert wird. Das Filtern selbst ist gewollt, siehe
// setShowAll().
void ChatPanelWidget::updateStatusLine()
{
    const int gezeigt = m_model->rowCount();
    const int gesamt = m_model->totalCount();
    QString text = m_connectionText;
    if (!text.isEmpty()) {
        text += QStringLiteral(" · ");
    }
    if (m_model->showsAll() || gezeigt == gesamt) {
        text += QStringLiteral("%1 Zeilen").arg(gesamt);
    } else {
        text += QStringLiteral("%1 von %2 Zeilen (gefiltert)").arg(gezeigt).arg(gesamt);
    }
    m_status->setText(text);
    m_status->setToolTip(text);
    emit standGeaendert();
}

int ChatPanelWidget::gezeigteZeilen() const
{
    return m_model->rowCount();
}

QString ChatPanelWidget::standText() const
{
    return m_status->text().isEmpty() ? m_connectionText : m_status->toolTip();
}

void ChatPanelWidget::sendCurrentInput()
{
    const QString text = m_input->text().trimmed();
    if (text.isEmpty()) {
        return;
    }
    emit messageSubmitted(text);
    m_input->clear();
}

void ChatPanelWidget::setzeImReiter(bool an)
{
    m_imReiter = an;
    m_input->setVisible(!an);
    m_sendButton->setVisible(!an);
    m_status->setVisible(!an);
    m_table->setHorizontalScrollBarPolicy(an ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
    // Als Reiter wachsen die Zeilen mit (passeZeilenAn): lange
    // Nachrichten brechen um, nichts wird gekuerzt.
    m_table->setWordWrap(true);
    if (an) {
        m_bildlaufVorher = m_table->verticalScrollMode();
        m_table->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    } else {
        m_table->setVerticalScrollMode(m_bildlaufVorher);
    }
    m_table->setVerticalScrollBarPolicy(an ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
    m_zeilenRest->setVisible(an);
    if (!an) {
        m_zeilenRest->setFixedHeight(0);
        const int zeile = m_table->verticalHeader()->defaultSectionSize();
        for (int r = 0; r < m_model->rowCount(); ++r) {
            m_table->setRowHeight(r, zeile);
        }
    }
    m_table->setFrameShape(an ? QFrame::NoFrame : QFrame::StyledPanel);
    m_table->setStyleSheet(an ? QStringLiteral("QTableView { border: none; }") : QString());
    m_model->setzeMitGrad(an);
    passeSpaltenAn();
    zeilenSpaeterAnpassen();
}

void ChatPanelWidget::zurNeuestenZeile()
{
    QTimer::singleShot(0, this, [this] {
        m_warUnten = true;
        m_table->scrollToBottom();
        zeilenSpaeterAnpassen();
    });
}

void ChatPanelWidget::zeilenSpaeterAnpassen()
{
    if (!m_imReiter || m_zeilenGeplant) {
        return;
    }
    m_zeilenGeplant = true;
    QTimer::singleShot(0, this, [this] {
        m_zeilenGeplant = false;
        passeZeilenAn();
    });
}

void ChatPanelWidget::passeZeilenAn()
{
    if (!m_imReiter) {
        return;
    }
    m_baut = true;
    passeSpaltenAn();

    // Zeilenhoehe nach dem Text: eine Zeile bleibt, wie sie war.
    const QFontMetrics fm(m_table->font());
    const int zeile = m_table->verticalHeader()->defaultSectionSize();
    int andere = 0;
    for (int spalte = 0; spalte < ColumnText; ++spalte) {
        if (!m_table->isColumnHidden(spalte)) {
            andere += m_table->columnWidth(spalte);
        }
    }
    const int rand = 2 * (m_table->style()->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, m_table) + 1) + 8;
    const int breite = qMax(40, m_table->viewport()->width() - andere - rand);
    for (int r = 0; r < m_model->rowCount(); ++r) {
        const QString text = m_model->index(r, ColumnText).data(Qt::DisplayRole).toString();
        int zeilen = 1;
        if (fm.horizontalAdvance(text) > breite) {
            const QRect q = fm.boundingRect(QRect(0, 0, breite, 100000), Qt::TextWordWrap, text);
            zeilen = qMax(2, (q.height() + fm.height() - 1) / fm.height());
        }
        const int hoehe = zeile + (zeilen - 1) * fm.lineSpacing();
        if (m_table->rowHeight(r) != hoehe) {
            m_table->setRowHeight(r, hoehe);
        }
    }

    // Nur ganze Zeilen, wenn die Liste am Ende steht.
    const int platz = m_table->height() + m_zeilenRest->height() - 2 * m_table->frameWidth();
    int summe = 0;
    bool allePassen = true;
    for (int r = m_model->rowCount() - 1; r >= 0; --r) {
        if (summe + m_table->rowHeight(r) > platz) {
            allePassen = false;
            break;
        }
        summe += m_table->rowHeight(r);
    }
    const int rest = allePassen || summe == 0 ? 0 : platz - summe;
    if (rest != m_zeilenRest->height()) {
        m_zeilenRest->setFixedHeight(rest);
    }
    // Erst wenn die Tabelle den neuen Bereich kennt: am Ende bleibt am
    // Ende, wer zurueckgeblaettert hat, bleibt bei seiner Stelle.
    QTimer::singleShot(0, this, [this] {
        m_table->doItemsLayout();
        if (m_warUnten) {
            m_table->scrollToBottom();
        } else if (m_neuAufgebaut) {
            m_table->verticalScrollBar()->setValue(m_vorigerBildlauf);
        }
        m_neuAufgebaut = false;
        m_baut = false;
    });
}

bool ChatPanelWidget::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_table && event->type() == QEvent::Resize) {
        zeilenSpaeterAnpassen();
    }
    return QWidget::eventFilter(watched, event);
}

void ChatPanelWidget::passeSpaltenAn()
{
    if (!m_imReiter) {
        for (int spalte = 0; spalte < ColumnCount; ++spalte) {
            m_table->setColumnWidth(spalte, kColumnWidths[spalte]);
        }
        m_table->setColumnWidth(ColumnDistance, richtungsBreite(m_table->font()));
        m_table->setColumnHidden(ColumnSource, false);
        m_table->setColumnHidden(ColumnDistance, false);
        return;
    }
    // Mindestens die Masse aus dem Bild, sonst so breit wie der Inhalt:
    // "341 · 22…" stand am 05.12. in der Richtungsspalte.
    const QFontMetrics fm(m_table->font());
    const auto breiteFuer = [this, &fm](int spalte, int mindestens, const QString& muster) {
        int w = fm.horizontalAdvance(muster);
        for (int r = 0; r < m_model->rowCount(); ++r) {
            w = qMax(w, fm.horizontalAdvance(m_model->index(r, spalte).data(Qt::DisplayRole).toString()));
        }
        return qMax(mindestens, w + 16);
    };
    m_table->setColumnWidth(ColumnTime, breiteFuer(ColumnTime, 52, QStringLiteral("00:00")));
    m_table->setColumnHidden(ColumnSource, width() < 640);
    m_table->setColumnWidth(ColumnSource, breiteFuer(ColumnSource, 44, QStringLiteral("KST")));
    m_table->setColumnWidth(ColumnCall, breiteFuer(ColumnCall, 82, QString()));
    // Ganz schmal geht der Text vor; km und Grad stehen im Tooltip.
    m_table->setColumnHidden(ColumnDistance, width() < 360);
    m_table->setColumnWidth(ColumnDistance, breiteFuer(ColumnDistance, 88, QString::fromUtf8("999 · 359°")));
    // Der Text bekommt den Rest (letzte Spalte gestreckt).
    m_table->setColumnWidth(ColumnText, 60);
}

void ChatPanelWidget::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (m_imReiter) {
        passeSpaltenAn();
    }
}

} // namespace Contestprogramm

#include "ChatPanelWidget.moc"
