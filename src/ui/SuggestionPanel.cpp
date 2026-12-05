#include "ui/SuggestionPanel.h"

#include "ui/StyleKit.h"

#include <QContextMenuEvent>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QVBoxLayout>
#include <QHBoxLayout>

namespace Contestprogramm {

namespace {
// Same rich-text label+value span technique RateMeterWidget's own
// readoutSpan() uses -- a caps caption in kTextScale followed by a
// monospace value, so this panel's headline reads consistently with
// the rest of the dockable canvas.
QString readoutSpan(const QString& label, const QString& value)
{
    // Die Familienliste aus StyleKit, nicht "Menlo": das gibt es nur auf
    // dem Mac. Auf Windows und Linux fiel genau dieser eine Wert aus der
    // Monoschrift heraus, waehrend alles andere laengst ueber
    // Style::monoFont() mit Rueckfallkette laeuft.
    return QStringLiteral(
               "<span style='color:%1; font-size:%2px;'>%3</span>"
               "&nbsp;<span style='font-family:%7; font-size:%4px; color:%5;'>%6</span>")
        .arg(Style::kTextScale())
        .arg(Style::kFontCaption)
        .arg(label.toUpper())
        .arg(Style::kFontSub)
        .arg(Style::kTextPrimary())
        .arg(value)
        .arg(Style::monoFontFamilyCss());
}
} // namespace

SuggestionPanel::SuggestionPanel(QWidget* parent)
    : QWidget(parent)
    , m_targetLabel(new QLabel(this))
    , m_messageLabel(new QLabel(this))
    , m_acceptButton(new QPushButton(QStringLiteral("Ziel übernehmen"), this))
    , m_sendButton(new QPushButton(QStringLiteral("Ruf senden"), this))
{
    // A plain bordered/rounded panel, no header bar of its own content
    // -- matches RateMeterWidget's own bare `.panel` treatment; this
    // panel is registered chromeless in MainWindow (PanelHeaderBar
    // supplies the draggable title/lock chrome from the outside, same
    // as every other chromeless-content panel).
    Style::applyPanelFrameStyle(this);

    m_targetLabel->setTextFormat(Qt::RichText);
    m_targetLabel->setFont(Style::capsFont(m_targetLabel->font()));
    m_targetLabel->setWordWrap(true);

    m_messageLabel->setFont(Style::monoFont(m_messageLabel->font(), Style::kFontBody));
    m_messageLabel->setStyleSheet(QStringLiteral("color: %1;").arg(Style::kTextSecondary()));
    m_messageLabel->setWordWrap(true);

    m_rotorButton = new QPushButton(QStringLiteral("Rotor drehen"), this);
    m_rotorButton->setObjectName(QLatin1String(kRotorKnopfObjectName));
    // Messing: die eine Handlung, die man hier sucht.
    m_rotorButton->setStyleSheet(
        QStringLiteral("QPushButton { background: %1; border: 1px solid %2; color: %3;"
                       " border-radius: 5px; padding: 5px 10px; }"
                       " QPushButton:disabled { background: transparent; border-color: %4; color: %5; }")
            .arg(Style::kAmberBg(), Style::kAmberBorder(), Style::kAmberText(), Style::kBorder(),
                 Style::kTextInactive()));

    // Die kurzen Formen: eigene Beschriftungen, damit jede fuer sich
    // gekuerzt werden kann.
    m_kopfLabel = new QLabel(QStringLiteral("Nächstes Ziel"), this);
    m_kopfLabel->setFont(Style::capsFont(m_kopfLabel->font()));
    m_kopfLabel->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(Style::kTextScale()));
    m_rufLabel = new QLabel(this);
    m_rufLabel->setFont(Style::monoFont(m_rufLabel->font(), Style::kFontSub, QFont::Bold));
    m_rufLabel->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(Style::kTextPrimary()));
    m_wegLabel = new QLabel(this);
    m_wegLabel->setFont(Style::monoFont(m_wegLabel->font(), Style::kFontBody));
    m_wegLabel->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(Style::kTextScale()));

    connect(m_acceptButton, &QPushButton::clicked, this, [this]() {
        if (!m_currentSuggestion) {
            return;
        }
        emit targetAccepted(m_currentSuggestion->callsign, m_currentSuggestion->grid, m_currentSuggestion->freqHz);
    });
    connect(m_sendButton, &QPushButton::clicked, this, [this]() {
        if (!m_currentSuggestion || m_currentDraft.isEmpty()) {
            return;
        }
        emit sendRequested(m_currentDraft);
    });
    connect(m_rotorButton, &QPushButton::clicked, this, [this]() {
        if (!m_currentSuggestion) {
            return;
        }
        // Gedreht wird auch auf einen nachgeschlagenen Locator;
        // "Uebernehmen" oben schreibt nur den gehoerten ins Log.
        emit rotorGefragt(m_currentSuggestion->callsign, m_currentSuggestion->displayGrid(), m_currentSuggestion->freqHz);
    });

    baueLayout();
    // Empty/disabled until the first setSuggestion() call -- matches
    // RateMeterWidget's own "genuinely unknown, not a zero" no-source
    // state (HAUSSTIL rule 7).
    setSuggestion(std::nullopt, std::nullopt, std::nullopt, QString());
}

void SuggestionPanel::setzeForm(Form form)
{
    if (form == m_form) {
        return;
    }
    m_form = form;
    baueLayout();
    zeige();
}

void SuggestionPanel::baueLayout()
{
    // Die Bausteine bleiben, nur ihre Anordnung wird neu gelegt. Zuerst
    // zurueck an dieses Widget, dann faellt die alte Anordnung weg.
    for (QWidget* w : {static_cast<QWidget*>(m_targetLabel), static_cast<QWidget*>(m_messageLabel),
                       static_cast<QWidget*>(m_acceptButton), static_cast<QWidget*>(m_sendButton),
                       static_cast<QWidget*>(m_rotorButton), static_cast<QWidget*>(m_kopfLabel),
                       static_cast<QWidget*>(m_rufLabel), static_cast<QWidget*>(m_wegLabel)}) {
        w->setParent(this);
        w->hide();
    }
    if (m_inhalt != nullptr) {
        delete m_inhalt;
        m_inhalt = nullptr;
    }
    delete layout();

    // Der Rahmen: in der freien Anordnung und als Leiste ein Feld (die
    // Leiste mit dem Akzent links wie jeder Panelkopf), in Spalte und
    // Zeile steht das Ziel ohne eigenen Kasten.
    if (m_form == Form::Panel) {
        Style::applyPanelFrameStyle(this);
    } else if (m_form == Form::Leiste) {
        setStyleSheet(QStringLiteral("QWidget#%1 { background: %2; border: 1px solid %3;"
                                     " border-left: 3px solid %4; border-radius: 7px; }")
                          .arg(objectName(), Style::kPanelBg(), Style::kBorderSubtle(), Style::kAmberText()));
    } else {
        setStyleSheet(QStringLiteral("QWidget#%1 { background: transparent; border: none; }").arg(objectName()));
    }

    const auto zeigen = [](std::initializer_list<QWidget*> widgets) {
        for (QWidget* w : widgets) {
            w->show();
        }
    };

    auto* aussen = new QVBoxLayout(this);

    if (m_form == Form::Panel) {
        m_acceptButton->setText(QStringLiteral("Ziel übernehmen"));
        aussen->setContentsMargins(14, 10, 14, 10);
        aussen->setSpacing(8);
        m_inhalt = new QWidget(this);
        auto* buttonLayout = new QHBoxLayout(m_inhalt);
        buttonLayout->setContentsMargins(0, 0, 0, 0);
        buttonLayout->addWidget(m_acceptButton);
        buttonLayout->addWidget(m_sendButton);
        buttonLayout->addStretch(1);
        aussen->addWidget(m_targetLabel);
        aussen->addWidget(m_messageLabel);
        aussen->addWidget(m_inhalt);
        aussen->addStretch(1);
        zeigen({m_targetLabel, m_messageLabel, m_inhalt, m_acceptButton, m_sendButton});
        return;
    }

    m_acceptButton->setText(QStringLiteral("Übernehmen"));
    for (QLabel* label : {m_kopfLabel, m_rufLabel, m_wegLabel}) {
        // Wird es eng, kuerzt zeige() -- nie die Anordnung sprengen.
        label->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
        label->setMinimumWidth(1);
        label->setMaximumWidth(QWIDGETSIZE_MAX);
    }

    // In der Spalte neben der Karte fuehrt das Rufzeichen gross.
    const bool spalte = m_form == Form::Spalte;
    m_rufLabel->setFont(Style::monoFont(font(), spalte ? Style::kFontReading : Style::kFontSub, QFont::Bold));
    m_wegLabel->setFont(Style::monoFont(font(), spalte ? Style::kFontSmall : Style::kFontBody));

    if (spalte) {
        aussen->setContentsMargins(0, 4, 0, 4);
        aussen->setSpacing(4);
        aussen->addWidget(m_kopfLabel);
        aussen->addWidget(m_rufLabel);
        aussen->addWidget(m_wegLabel);
        aussen->addWidget(m_rotorButton);
        aussen->addWidget(m_acceptButton);
        zeigen({m_kopfLabel, m_rufLabel, m_wegLabel, m_rotorButton, m_acceptButton});
        return;
    }

    aussen->setContentsMargins(10, 6, 10, 6);
    auto* zeile = new QHBoxLayout;
    zeile->setContentsMargins(0, 0, 0, 0);
    zeile->setSpacing(8);
    if (m_form == Form::Leiste) {
        zeile->addWidget(m_kopfLabel);
    }
    zeile->addWidget(m_rufLabel);
    zeile->addWidget(m_wegLabel);
    zeile->addStretch(1);
    zeile->addWidget(m_rotorButton);
    if (m_form == Form::Leiste) {
        zeile->addWidget(m_acceptButton);
    }
    aussen->addLayout(zeile);
    zeigen({m_rufLabel, m_wegLabel, m_rotorButton});
    if (m_form == Form::Leiste) {
        zeigen({m_kopfLabel, m_acceptButton});
    }
}

void SuggestionPanel::setSuggestion(const std::optional<SpotCandidate>& suggestion,
                                     const std::optional<double>& distanceKm,
                                     const std::optional<double>& bearingDeg,
                                     const QString& draftedMessage)
{
    m_currentSuggestion = suggestion;
    m_currentDraft = suggestion ? draftedMessage : QString();
    m_km = suggestion ? distanceKm : std::nullopt;
    m_grad = suggestion ? bearingDeg : std::nullopt;
    zeige();
}

void SuggestionPanel::zeige()
{
    const bool da = m_currentSuggestion.has_value();
    m_acceptButton->setEnabled(da);
    m_sendButton->setEnabled(da && !m_currentDraft.isEmpty());
    m_rotorButton->setEnabled(da && m_grad.has_value());
    m_rotorButton->setToolTip(da ? QStringLiteral("Die Antenne zu %1 drehen").arg(m_currentSuggestion->callsign)
                                 : QString());

    if (!da) {
        m_targetLabel->setText(readoutSpan(QStringLiteral("Ziel"), Style::unknownDash()));
        m_messageLabel->clear();
        m_rufLabel->setText(Style::unknownDash());
        m_wegLabel->clear();
        passeLeisteAn();
        return;
    }

    const SpotCandidate& s = *m_currentSuggestion;
    const QString grid = s.displayGrid().isEmpty() ? Style::unknownDash() : s.displayGrid();
    const QString km = m_km ? QStringLiteral("%1 km").arg(QString::number(*m_km, 'f', 1)) : Style::unknownDash();
    const QString deg = m_grad ? QStringLiteral("%1°").arg(QString::number(*m_grad, 'f', 0)) : Style::unknownDash();
    m_targetLabel->setText(readoutSpan(QStringLiteral("Ziel"),
                                        QStringLiteral("%1 &middot; %2 &middot; %3 &middot; %4")
                                            .arg(s.callsign, grid, km, deg)));
    m_messageLabel->setText(m_currentDraft);

    m_rufLabel->setText(s.callsign);
    const QString kmKurz = m_km ? QStringLiteral("%1 km").arg(QString::number(*m_km, 'f', 0)) : Style::unknownDash();
    m_wegLabel->setText(m_form == Form::Zeile    ? deg
                        : m_form == Form::Spalte && !s.displayGrid().isEmpty()
                            ? QStringLiteral("%1 · %2 · %3").arg(s.displayGrid(), kmKurz, deg)
                            : QStringLiteral("%1 · %2").arg(kmKurz, deg));
    m_rufLabel->setToolTip(QStringLiteral("%1 · %2 · %3 · %4").arg(s.callsign, grid, kmKurz, deg));
    passeLeisteAn();
}

void SuggestionPanel::passeLeisteAn()
{
    if (m_form != Form::Leiste) {
        return;
    }
    // Reicht die Breite nicht, weicht erst die Ueberschrift, dann die km,
    // zuletzt die Gradzahl -- das Rufzeichen bleibt immer ganz.
    const QString km = m_km ? QStringLiteral("%1 km").arg(QString::number(*m_km, 'f', 0)) : Style::unknownDash();
    const QString deg = m_grad ? QStringLiteral("%1°").arg(QString::number(*m_grad, 'f', 0)) : Style::unknownDash();
    const QString voll = m_currentSuggestion ? QStringLiteral("%1 · %2").arg(km, deg) : QString();
    m_rufLabel->setMinimumWidth(m_rufLabel->sizeHint().width());
    const int abstand = 8;
    const int rand = 20 + 4;
    const int bedarf = rand + m_rufLabel->sizeHint().width() + m_rotorButton->sizeHint().width()
        + m_acceptButton->sizeHint().width() + 3 * abstand;
    const auto breiteMit = [this](const QString& text) {
        m_wegLabel->setText(text);
        return m_wegLabel->sizeHint().width() + 8;
    };
    const int vollBreite = breiteMit(voll);
    const int kopfBreite = m_kopfLabel->sizeHint().width() + abstand;
    if (bedarf + vollBreite <= width()) {
        m_wegLabel->setVisible(true);
        m_kopfLabel->setVisible(bedarf + vollBreite + kopfBreite <= width());
        return;
    }
    m_kopfLabel->setVisible(false);
    m_wegLabel->setVisible(bedarf + breiteMit(m_currentSuggestion ? deg : QString()) <= width());
}

void SuggestionPanel::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    passeLeisteAn();
}

void SuggestionPanel::contextMenuEvent(QContextMenuEvent* event)
{
    if (m_form == Form::Panel || !m_currentSuggestion) {
        QWidget::contextMenuEvent(event);
        return;
    }
    QMenu menu(this);
    QAction* uebernehmen = menu.addAction(QStringLiteral("Ziel übernehmen"));
    connect(uebernehmen, &QAction::triggered, m_acceptButton, &QPushButton::click);
    if (!m_currentDraft.isEmpty()) {
        QAction* senden = menu.addAction(QStringLiteral("Ruf senden: %1").arg(m_currentDraft));
        connect(senden, &QAction::triggered, m_sendButton, &QPushButton::click);
    }
    menu.exec(event->globalPos());
}

} // namespace Contestprogramm
