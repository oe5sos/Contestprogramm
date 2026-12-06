#include "ui/ProfileRail.h"

#include "ui/StyleKit.h"

#include <QMenu>
#include <QPushButton>
#include <QVBoxLayout>

namespace Contestprogramm {

namespace {
constexpr int kBadgeSize = 32;
constexpr int kBadgeSpacing = 8;
constexpr int kBadgeSizeWaagrecht = 26;
} // namespace

ProfileRail::ProfileRail(QWidget* parent)
    : QWidget(parent)
{
    setFixedWidth(kWidth);
    setAttribute(Qt::WA_StyledBackground, true);
    setStyleSheet(QStringLiteral("QWidget { background: %1; border-right: 1px solid %2; }")
                      .arg(Style::kAppBg(), Style::kBorderSubtle()));

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(6, 12, 6, 12);
    outer->setSpacing(kBadgeSpacing);

    m_badgeColumn = new QVBoxLayout();
    m_badgeColumn->setSpacing(kBadgeSpacing);
    outer->addLayout(m_badgeColumn);
    outer->addStretch(1);

    auto* addButton = new QPushButton(QStringLiteral("+"), this);
    addButton->setFixedSize(kBadgeSize, kBadgeSize);
    addButton->setCursor(Qt::PointingHandCursor);
    addButton->setToolTip(QStringLiteral("Neues Profil (leer)"));
    addButton->setStyleSheet(QStringLiteral(
        "QPushButton { background: transparent; border: 1px dashed %1;"
        " border-radius: %2px; color: %1; font-size: 16px; }"
        "QPushButton:hover { border-color: %3; color: %3; }")
        .arg(Style::kTextInactive())
        .arg(kBadgeSize / 2)
        .arg(Style::kAmberText()));
    connect(addButton, &QPushButton::clicked, this, &ProfileRail::newProfileRequested);
    outer->addWidget(addButton, 0, Qt::AlignHCenter);
    m_addButton = addButton;
}

void ProfileRail::setzeWaagrecht(bool an)
{
    if (an == m_waagrecht) {
        return;
    }
    m_waagrecht = an;
    auto* outer = static_cast<QVBoxLayout*>(layout());
    outer->setDirection(an ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
    m_badgeColumn->setDirection(an ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
    const int spacing = an ? 6 : kBadgeSpacing;
    outer->setSpacing(spacing);
    m_badgeColumn->setSpacing(spacing);
    outer->setContentsMargins(an ? 0 : 6, an ? 0 : 12, an ? 0 : 6, an ? 0 : 12);
    outer->setStretch(1, an ? 0 : 1);
    if (an) {
        setMinimumWidth(0);
        setMaximumWidth(QWIDGETSIZE_MAX);
        setFixedHeight(kBadgeSizeWaagrecht);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    } else {
        setMinimumHeight(0);
        setMaximumHeight(QWIDGETSIZE_MAX);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
        setFixedWidth(kWidth);
    }
    setStyleSheet(QStringLiteral("QWidget { background: %1; border-right: %2; }")
                      .arg(Style::kAppBg(),
                           an ? QStringLiteral("none") : QStringLiteral("1px solid %1").arg(Style::kBorderSubtle())));
    const int groesse = an ? kBadgeSizeWaagrecht : kBadgeSize;
    m_addButton->setFixedSize(groesse, groesse);
    m_addButton->setStyleSheet(QStringLiteral(
        "QPushButton { background: transparent; border: 1px dashed %1;"
        " border-radius: %2px; color: %1; font-size: 16px; %4}"
        "QPushButton:hover { border-color: %3; color: %3; }")
        .arg(Style::kTextInactive())
        .arg(groesse / 2)
        .arg(Style::kAmberText(), an ? QStringLiteral("padding: 0; ") : QString()));
    rebuildBadges();
}

void ProfileRail::setProfiles(const QStringList& names, const QString& activeName)
{
    m_names = names;
    m_activeName = activeName;
    rebuildBadges();
}

void ProfileRail::rebuildBadges()
{
    QLayoutItem* item = nullptr;
    while ((item = m_badgeColumn->takeAt(0)) != nullptr) {
        delete item->widget();
        delete item;
    }
    for (const QString& name : std::as_const(m_names)) {
        m_badgeColumn->addWidget(makeBadge(name, name == m_activeName), 0, Qt::AlignHCenter);
    }
}

QPushButton* ProfileRail::makeBadge(const QString& name, bool active)
{
    // First character only -- HAUSSTIL rule 1 ("caps, tracked"), and a
    // 32px circle has room for one glyph, not a whole profile name.
    const QString glyph = name.isEmpty() ? QStringLiteral("?") : name.left(1).toUpper();
    auto* badge = new QPushButton(glyph, this);
    const int groesse = m_waagrecht ? kBadgeSizeWaagrecht : kBadgeSize;
    badge->setFixedSize(groesse, groesse);
    badge->setCursor(Qt::PointingHandCursor);
    badge->setToolTip(name);
    badge->setFont(Style::capsFont(badge->font(), Style::kFontSmall));
    badge->setStyleSheet(active
        ? QStringLiteral(
              "QPushButton { background: %1; border: 2px solid %2; border-radius: %3px; color: %4; }")
              // Bernstein, nicht Blau: das Abzeichen war das einzige
              // kräftige Blau im ganzen Fenster und sitzt direkt neben
              // dem bernsteinfarbenen Akzentbalken der Panelköpfe.
              // Jetzt ein dunkler Kreis mit Ring statt einer vollen
              // Farbfläche -- dieselbe Sprache wie alles andere
              // (Martins Entscheidung am Blätterpaar, 2026-09-23).
              .arg(Style::kAmberBg(), Style::kAmberBorder())
              .arg(groesse / 2)
              .arg(Style::kAmberText())
        : QStringLiteral(
              "QPushButton { background: %1; border: 1px solid %2; border-radius: %3px; color: %4; }"
              "QPushButton:hover { border-color: %5; }")
              .arg(Style::kButtonBg(), Style::kBorder())
              .arg(groesse / 2)
              .arg(Style::kTextSecondary(), Style::kAmberText()));
    if (m_waagrecht) {
        // 26 px Kreise: der Innenabstand der App schnitte die Zahl ab.
        badge->setStyleSheet(badge->styleSheet() + QStringLiteral(" QPushButton { padding: 0; }"));
    }
    connect(badge, &QPushButton::clicked, this, [this, name]() { emit profileActivated(name); });

    badge->setContextMenuPolicy(Qt::CustomContextMenu);
    // Removing the last remaining profile would leave the rail with
    // nothing to switch back to -- LayoutProfileManager::removeProfile()
    // already refuses that too, but leaving the action out here avoids
    // an unexplained no-op click.
    const bool canRemove = m_names.size() > 1;
    connect(badge, &QPushButton::customContextMenuRequested, this, [this, badge, name, canRemove](const QPoint& pos) {
        QMenu menu(badge);
        QAction* renameAction = menu.addAction(QStringLiteral("Umbenennen…"));
        QAction* duplicateAction = menu.addAction(QStringLiteral("Duplizieren"));
        QAction* removeAction = canRemove ? menu.addAction(QStringLiteral("Entfernen")) : nullptr;
        QAction* chosen = menu.exec(badge->mapToGlobal(pos));
        if (chosen == renameAction) {
            emit renameRequested(name);
        } else if (chosen == duplicateAction) {
            emit duplicateRequested(name);
        } else if (removeAction != nullptr && chosen == removeAction) {
            emit removeRequested(name);
        }
    });

    return badge;
}

} // namespace Contestprogramm
