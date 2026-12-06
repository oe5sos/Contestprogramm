#include "ui/PanelContainerWidget.h"

#include "ui/PanelHeaderBar.h"
#include "ui/StyleKit.h"

#include <QApplication>
#include <QMouseEvent>
#include <QPushButton>
#include <QScreen>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace Contestprogramm {

PanelContainerWidget::PanelContainerWidget(const QString& id, const QString& title, QWidget* content,
                                            bool contentHasOwnChrome, QWidget* parent)
    : QWidget(parent)
    , m_id(id)
    , m_title(title)
    , m_contentHasOwnChrome(contentHasOwnChrome)
    , m_content(content)
{
    // Kept stable across the panel's lifetime -- the same purpose the
    // pre-docking cwMacroRow objectName already served (a test hook),
    // now also PanelLayoutManager's persistence key. Set via the
    // two-argument Style::applyPanelFrameStyle() overload below in
    // header mode (which needs this exact name as its QSS ID selector,
    // not the shared "contestPanelFrame" one), or directly here in
    // chromeless mode, which draws no frame of its own.
    setObjectName(id);
    setToolTip(title);
    content->setParent(this);

    auto* layout = new QVBoxLayout(this);
    layout->setSpacing(0);

    if (contentHasOwnChrome) {
        // See the class comment: MapWidget already paints its own full
        // panel chrome including a header band -- no frame, no
        // PanelHeaderBar here, content fills the container completely.
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(content, 1);
        content->installEventFilter(this);
        buildChromelessOverlay();
    } else {
        // Same structure MainWindow's wrapInPanel() free function
        // already builds (QFrame-style panel + PanelHeaderBar + 1px
        // margin so the rounded border stays visible all the way
        // around), just as this stateful widget's own chrome instead
        // of a helper called once. See StyleKit.h for why the
        // two-argument overload (this panel's own id, not the shared
        // "contestPanelFrame" name) is required here.
        Style::applyPanelFrameStyle(this, id);
        layout->setContentsMargins(1, 1, 1, 1);
        m_headerBar = new PanelHeaderBar(title, this);
        m_headerBar->setLockAffordanceEnabled(true);
        m_headerBar->installEventFilter(this);
        connect(m_headerBar, &PanelHeaderBar::lockToggled, this, &PanelContainerWidget::setLocked);
        connect(m_headerBar, &PanelHeaderBar::dockRequested, this, [this]() { setFloating(false); });
        connect(m_headerBar, &PanelHeaderBar::closeRequested, this, [this]() { schliessenUndAusblenden(); });
        layout->addWidget(m_headerBar);
        layout->addWidget(content, 1);
    }

    m_resizeGrip = new QWidget(this);
    m_resizeGrip->setFixedSize(kResizeGripSize, kResizeGripSize);
    m_resizeGrip->setCursor(Qt::SizeFDiagCursor);
    m_resizeGrip->setToolTip(QStringLiteral("Ziehen zum Verändern der Größe"));
    m_resizeGrip->setStyleSheet(QStringLiteral("background: %1; border-radius: %2px;")
                                     .arg(Style::kTextInactive())
                                     .arg(kResizeGripSize / 2));
    // Wie in Longpaths ContainerWidget: der Anfasser erscheint erst,
    // wenn die Maus ueber dem Panel steht -- siehe enterEvent().
    m_resizeGrip->hide();
    m_resizeGrip->installEventFilter(this);

    setMinimumSize(kMinWidth, kMinHeight);
    layoutOverlayWidgets();
}

QWidget* PanelContainerWidget::gibInhaltHer()
{
    if (!m_inhaltVerliehen && m_content != nullptr) {
        m_inhaltVerliehen = true;
        layout()->removeWidget(m_content);
    }
    return m_content;
}

void PanelContainerWidget::nimmInhaltZurueck()
{
    if (!m_inhaltVerliehen || m_content == nullptr) {
        return;
    }
    m_inhaltVerliehen = false;
    m_content->setParent(this);
    static_cast<QVBoxLayout*>(layout())->addWidget(m_content, 1);
    m_content->show();
    // Der Anfasser liegt wieder obenauf.
    if (m_resizeGrip) {
        m_resizeGrip->raise();
    }
    if (m_overlayLockButton) {
        m_overlayLockButton->raise();
    }
}

namespace {
bool s_rahmenlosSchwebend = false;
}

void PanelContainerWidget::setzeRahmenlosSchwebend(bool an) { s_rahmenlosSchwebend = an; }
bool PanelContainerWidget::rahmenlosSchwebend() { return s_rahmenlosSchwebend; }

void PanelContainerWidget::schliessenUndAusblenden()
{
    // Betreiber 2026-11-04: "alle fenster muessen sich mit X schliessen
    // lassen!" Schliessen = zurueck in die Flaeche und dort ausgeblendet,
    // wie ein weggenommener Haken in Fenster > Panels. Wieder da ist es
    // ueber den Haken (im Logbuch oder in Longpath).
    setFloating(false);
    setVisible(false);
    emit versteckt(m_id);
}

void PanelContainerWidget::zeigeRueckwegAffordanz(bool an)
{
    if (m_headerBar) {
        m_headerBar->setDockAffordanceEnabled(an);
        m_headerBar->setCloseAffordanceEnabled(an);
    }
    if (m_contentHasOwnChrome) {
        if (an && !m_overlayDockButton) {
            m_overlayDockButton = new QPushButton(QString::fromUtf8("↙"), this);
            m_overlayDockButton->setObjectName(QStringLiteral("panelOverlayDockButton"));
            m_overlayDockButton->setFixedSize(24, 18);
            m_overlayDockButton->setCursor(Qt::PointingHandCursor);
            m_overlayDockButton->setToolTip(QStringLiteral("Zurück ins Logbuch"));
            m_overlayDockButton->setStyleSheet(Style::iconButtonStyle());
            connect(m_overlayDockButton, &QPushButton::clicked, this, [this]() {
                setFloating(false);
            });
        }
        if (an && !m_overlayCloseButton) {
            m_overlayCloseButton = new QPushButton(QString::fromUtf8("✕"), this);
            m_overlayCloseButton->setObjectName(QStringLiteral("panelOverlayCloseButton"));
            m_overlayCloseButton->setFixedSize(24, 18);
            m_overlayCloseButton->setCursor(Qt::PointingHandCursor);
            m_overlayCloseButton->setToolTip(QStringLiteral("Schließen (zurück ins Logbuch, ausgeblendet)"));
            m_overlayCloseButton->setStyleSheet(Style::iconButtonStyle());
            connect(m_overlayCloseButton, &QPushButton::clicked, this, [this]() {
                schliessenUndAusblenden();
            });
        }
        if (m_overlayDockButton) {
            m_overlayDockButton->setVisible(an);
        }
        if (m_overlayCloseButton) {
            m_overlayCloseButton->setVisible(an);
        }
        layoutOverlayWidgets();
    }
}

void PanelContainerWidget::buildChromelessOverlay()
{
    m_overlayLockButton = new QPushButton(this);
    m_overlayLockButton->setFixedSize(24, 18);
    m_overlayLockButton->setCursor(Qt::ArrowCursor);
    connect(m_overlayLockButton, &QPushButton::clicked, this, [this]() {
        setLocked(!m_locked);
    });
    updateChromelessLockBadge();
}

void PanelContainerWidget::updateChromelessLockBadge()
{
    if (!m_overlayLockButton) {
        return;
    }
    m_overlayLockButton->setText(m_locked ? QString::fromUtf8("\U0001F512")
                                           : QString::fromUtf8("\U0001F513"));
    m_overlayLockButton->setToolTip(m_locked
        ? QStringLiteral("Gesperrt -- klicken zum Entsperren")
        : QStringLiteral("Panel sperren"));
    m_overlayLockButton->setStyleSheet(Style::lockBadgeStyle(m_locked));
}

void PanelContainerWidget::setLocked(bool locked)
{
    if (m_locked == locked) {
        return;
    }
    m_locked = locked;
    if (m_headerBar) {
        m_headerBar->setLocked(locked);
    }
    updateChromelessLockBadge();
    m_resizeGrip->setCursor(locked ? Qt::ArrowCursor : Qt::SizeFDiagCursor);
    if (locked) {
        m_resizeGrip->hide();
    }
    emit lockedChanged(locked);
}

bool PanelContainerWidget::trySetGeometry(const QRect& rect)
{
    if (m_locked) {
        return false;
    }
    QRect clamped = rect;
    // Bench-found live, 2026-09-13 (operator screenshot): kMinWidth
    // (160) is a generic floor for whatever ends up hosted here, not a
    // promise that any given content widget can still draw legibly at
    // that width -- MapWidget's own minimumSizeHint() is 300px, and a
    // fresh/default-geometry launch squeezed its panel down to a sliver
    // well under that. A header bar spans the container's full width
    // regardless of chrome mode, so the content's minimum width IS the
    // container's real minimum width -- unlike height, where header-mode
    // panels add their own header strip on top of the content, this
    // needs no such offset. Widgets with no meaningful minimumSizeHint()
    // (the common case) return (0, 0)/invalid here, so std::max leaves
    // kMinWidth as the effective floor for them, unchanged from before.
    const int contentMinWidth = m_content ? m_content->minimumSizeHint().width() : 0;
    clamped.setWidth(std::max({kMinWidth, contentMinWidth, clamped.width()}));
    clamped.setHeight(std::max(kMinHeight, clamped.height()));
    setGeometry(clamped);
    emit geometryApplied(clamped);
    return true;
}

void PanelContainerWidget::setzeLageInDerFlaeche(const QRect& rect)
{
    if (!m_floating) {
        trySetGeometry(rect);
        return;
    }
    if (!m_locked) {
        m_dockedGeometry = QRect(rect.topLeft(), rect.size().expandedTo(QSize(kMinWidth, kMinHeight)));
    }
}

void PanelContainerWidget::setzeFremdesGehaeuse(bool an)
{
    if (m_fremdesGehaeuse == an) { return; }
    m_fremdesGehaeuse = an;
    if (an) {
        // Keine eigenen Knoepfe: das Gehaeuse hat seine.
        zeigeRueckwegAffordanz(false);
        if (m_overlayLockButton) { m_overlayLockButton->hide(); }
        if (m_resizeGrip)        { m_resizeGrip->hide(); }
    } else {
        if (m_overlayLockButton) { m_overlayLockButton->show(); }
        zeigeRueckwegAffordanz(m_floating && s_rahmenlosSchwebend);
        layoutOverlayWidgets();
    }
}

void PanelContainerWidget::enterEvent(QEnterEvent* event)
{
    if (m_resizeGrip && !m_locked && !m_fremdesGehaeuse) {
        m_resizeGrip->show();
        m_resizeGrip->raise();
    }
    QWidget::enterEvent(event);
}

void PanelContainerWidget::leaveEvent(QEvent* event)
{
    if (m_resizeGrip && !m_resizing) {
        m_resizeGrip->hide();
    }
    QWidget::leaveEvent(event);
}

void PanelContainerWidget::setFloating(bool floating)
{
    if (m_floating == floating) {
        return;
    }
    // Im fremden Gehaeuse entscheidet das Gehaeuse (siehe
    // setzeFremdesGehaeuse): ein Andocken von hier aus (Fenster-Menue,
    // Profil) risse das Widget aus dem Feld, das es noch fuehrt.
    if (m_fremdesGehaeuse && !floating) {
        return;
    }
    if (floating) {
        // Die Lage in der Fläche merken, damit der Rückweg dort landet,
        // wo das Panel herkam.
        m_dockedGeometry = geometry();
        if (!m_dockTarget) {
            m_dockTarget = parentWidget();
        }
        const QPoint aufDemSchirm = mapToGlobal(QPoint(0, 0));
        // Ein schwebendes Panel bleibt ein KIND des Hauptfensters.
        //
        // Betreiber am 2026-10-25: „fenster nur im eigenen
        // contestprogramm schwebend sein, wenn ich diese in die
        // taskleiste lege oder verkleinere muss das auch alle
        // betreffen" -- und vorher: „wenn ich dieses zu mache muessen
        // alle mit."
        //
        // Mit setParent(nullptr) wurde jedes abgedockte Panel ein
        // eigenstaendiges Fenster: beim Minimieren blieb es stehen,
        // beim Vollbild lag es irgendwo, und im Dock tauchte es
        // einzeln auf. Qt::Tool mit dem Hauptfenster als Elternteil
        // haengt es daran -- es folgt beim Minimieren, beim Wechsel
        // des Schirms und beim Schliessen.
        QWidget* hauptfenster = m_dockTarget ? m_dockTarget->window() : window();
        // Das OBERSTE Fenster, nicht das naechste (2026-11-04): in Longpath
        // ist dieses Hauptfenster selbst ein Werkzeugfenster am
        // Longpath-Hauptfenster. Haengt ein Panel am Logbuch und Longpaths
        // eigene Panels am Hauptfenster, sind es zwei Geschwisterkreise,
        // und ein Klick hebt nur innerhalb des eigenen Kreises -- Betreiber:
        // "nicht alle offenen fenster lassen sich durch anklicken in den
        // vordergrund schieben." Als Geschwister EINES Fensters gilt die
        // Klickreihenfolge fuer alle. Eigenstaendig aendert sich nichts
        // (das Hauptfenster hat dann kein Elternfenster).
        while (hauptfenster && hauptfenster->parentWidget()) {
            hauptfenster = hauptfenster->parentWidget()->window();
        }
        if (s_rahmenlosSchwebend) {
            // Ohne Systemrahmen, eckig, mit eigenem Rueckweg (↙) -- siehe
            // setzeRahmenlosSchwebend(). WA_MacAlwaysShowToolWindow: ein
            // Werkzeugfenster verschwaende sonst, sobald das Programm
            // nicht mehr vorn ist; ein Log-Panel soll stehen bleiben.
            setParent(hauptfenster, Qt::Tool | Qt::FramelessWindowHint);
            setAttribute(Qt::WA_MacAlwaysShowToolWindow, true);
            if (!m_contentHasOwnChrome) {
                Style::applyPanelFrameStyle(this, m_id, 0);
            }
            // Eingebettet haengt das Panel am Fenster des Wirts und erbt
            // das Blatt des Logbuchs nicht: Tabellen standen dort mit
            // Kaestchenkopf und grauem Grund (05.12.). Alles andere bringt
            // Longpaths eigenes Blatt gleich mit.
            const QString tabellen = Style::tabellenBlatt();
            if (!styleSheet().endsWith(tabellen)) {
                setStyleSheet(styleSheet() + tabellen);
            }
            zeigeRueckwegAffordanz(true);
        } else {
            setParent(hauptfenster, Qt::Tool);
        }
        setWindowTitle(m_title.isEmpty() ? m_id : m_title);
        // Dort aufmachen, wo es gerade stand -- nicht irgendwo.
        move(aufDemSchirm);
        resize(m_dockedGeometry.size());
        show();
        raise();
        activateWindow();
    } else {
        setWindowFlag(Qt::Tool, false);
        setWindowFlag(Qt::FramelessWindowHint, false);
        setWindowFlag(Qt::Window, false);
        setAttribute(Qt::WA_MacAlwaysShowToolWindow, false);
        zeigeRueckwegAffordanz(false);
        if (!m_contentHasOwnChrome) {
            Style::applyPanelFrameStyle(this, m_id);
        }
        setParent(m_dockTarget);
        if (m_dockedGeometry.isValid()) {
            setGeometry(m_dockedGeometry);
        }
        show();
        raise();
    }
    m_floating = floating;
    emit floatingChanged(m_floating);
    // Erst NACH dem Melden: wer zuhoert, muss noch sehen koennen, dass
    // dieses Panel gerade von aussen zurueckkommt.
    if (!m_floating) {
        m_vonAussen = false;
    }
}

void PanelContainerWidget::closeEvent(QCloseEvent* event)
{
    if (m_floating) {
        // Nicht schließen, sondern andocken. Ein Panel, das man
        // wegklicken kann und das dann nirgends mehr steht, wäre eine
        // Falle -- der Bediener sucht es im Fenster und findet es nicht.
        event->ignore();
        setFloating(false);
        return;
    }
    QWidget::closeEvent(event);
}

void PanelContainerWidget::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    layoutOverlayWidgets();
}

void PanelContainerWidget::layoutOverlayWidgets()
{
    if (m_resizeGrip) {
        m_resizeGrip->move(width() - kResizeGripSize - 2, height() - kResizeGripSize - 2);
        m_resizeGrip->raise();
    }
    if (m_overlayLockButton) {
        m_overlayLockButton->move(width() - m_overlayLockButton->width() - 6, 6);
        m_overlayLockButton->raise();
    }
    if (m_overlayDockButton && m_overlayLockButton) {
        // Links vom Schloss: ↙ dann ✕ ganz rechts -- wie in der Kopfzeile.
        int x = width() - m_overlayLockButton->width() - 6;
        if (m_overlayCloseButton && m_overlayCloseButton->isVisible()) {
            x -= m_overlayCloseButton->width() + 4;
            m_overlayCloseButton->move(x, 6);
            m_overlayCloseButton->raise();
        }
        x -= m_overlayDockButton->width() + 4;
        m_overlayDockButton->move(x, 6);
        m_overlayDockButton->raise();
    }
}

void PanelContainerWidget::beginDrag(const QPoint& globalPos)
{
    m_dragging = true;
    raise();
    m_dragStartOffset = globalPos - pos();
    m_lastDragGlobal = globalPos;
}

void PanelContainerWidget::updateDrag(const QPoint& globalPos)
{
    if (!m_dragging) {
        return;
    }
    m_lastDragGlobal = globalPos;
    // Liegt das Panel im Seitenbereich, sitzt es in einem
    // QStackedWidget und füllt es ganz aus. Dort etwas zu verschieben
    // ergibt nur Gezitter -- der Zug zählt trotzdem, sein Ende
    // entscheidet über das Herausziehen (siehe dragFinished).
    if (qobject_cast<QStackedWidget*>(parentWidget()) != nullptr) {
        return;
    }
    QPoint newPos = globalPos - m_dragStartOffset;
    if (m_floating) {
        // Als eigenes Fenster: am Schirm halten, nicht am Elternfenster
        // -- das waere das Hauptfenster, und ein Panel soll auch neben
        // ihm stehen duerfen. Die Kopfzeile muss greifbar bleiben.
        if (QScreen* scr = screen()) {
            const QRect platz = scr->availableGeometry();
            newPos.setX(std::clamp(newPos.x(), platz.left() - width() + 60, platz.right() - 60));
            newPos.setY(std::clamp(newPos.y(), platz.top(), platz.bottom() - 40));
        }
        if (pos() != newPos) {
            move(newPos);
        }
        return;
    }
    // Clamped to the parent canvas -- same overlay-docked behavior as
    // ContainerWidget::updateDrag()'s non-floating branch.
    if (parentWidget()) {
        const int maxX = std::max(0, parentWidget()->width() - width());
        const int maxY = std::max(0, parentWidget()->height() - height());
        newPos.setX(std::clamp(newPos.x(), 0, maxX));
        newPos.setY(std::clamp(newPos.y(), 0, maxY));
    }
    if (pos() != newPos) {
        move(newPos);
    }
}

void PanelContainerWidget::endDrag()
{
    if (!m_dragging) {
        return;
    }
    m_dragging = false;
    // Wo der Zeiger losgelassen wurde -- daran hängt, ob das Panel in
    // den Seitenbereich fällt. Martin, 2026-09-28: "karte verbindungen
    // kann ich aber nicht reinziehen." Über das Menü ging es schon; mit
    // der Maus hineinziehen ist der Weg, den er erwartet, und den
    // Longpath auch anbietet.
    // Die zuletzt GEMELDETE Zeigerposition, nicht QCursor::pos(): bei
    // einem von außen eingespeisten Zug (Bedienungshilfen, meine eigene
    // Live-Prüfung) steht der Zeiger beim Loslassen schon wieder am
    // Ausgangspunkt -- das Panel wäre dann nie im Seitenbereich
    // gelandet, obwohl es dort losgelassen wurde.
    emit dragFinished(m_lastDragGlobal);
    emit geometryEdited();
}

void PanelContainerWidget::beginResize(const QPoint& globalPos)
{
    m_resizing = true;
    raise();
    m_resizeStartGlobal = globalPos;
    m_resizeStartSize = size();
}

void PanelContainerWidget::updateResize(const QPoint& globalPos)
{
    if (!m_resizing) {
        return;
    }
    const int dx = globalPos.x() - m_resizeStartGlobal.x();
    const int dy = globalPos.y() - m_resizeStartGlobal.y();
    int newW = std::max(kMinWidth, m_resizeStartSize.width() + dx);
    int newH = std::max(kMinHeight, m_resizeStartSize.height() + dy);
    if (!m_floating && parentWidget()) {
        newW = std::min(newW, std::max(kMinWidth, parentWidget()->width() - x()));
        newH = std::min(newH, std::max(kMinHeight, parentWidget()->height() - y()));
    }
    if (QSize(newW, newH) != size()) {
        resize(newW, newH);
    }
}

void PanelContainerWidget::endResize()
{
    if (!m_resizing) {
        return;
    }
    m_resizing = false;
    emit geometryEdited();
}

bool PanelContainerWidget::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_resizeGrip) {
        if (m_locked) {
            return QWidget::eventFilter(watched, event);
        }
        if (event->type() == QEvent::MouseButtonPress) {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::LeftButton) {
                emit raiseRequested(m_id);
                beginResize(me->globalPosition().toPoint());
                return true;
            }
        } else if (event->type() == QEvent::MouseMove && m_resizing) {
            updateResize(static_cast<QMouseEvent*>(event)->globalPosition().toPoint());
            return true;
        } else if (event->type() == QEvent::MouseButtonRelease && m_resizing) {
            endResize();
            return true;
        }
        return QWidget::eventFilter(watched, event);
    }

    // Drag surface: the header bar in header mode, or the content
    // widget's own self-painted header band in chromeless mode --
    // mirrors ContainerWidget's own eventFilter on m_titleBar/
    // m_titleLabel/m_grip, gated on "!m_locked" the same way.
    const bool isDragSurface = (watched == m_headerBar) || (m_contentHasOwnChrome && watched == m_content);
    if (isDragSurface && !m_locked) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() != Qt::LeftButton) {
                return QWidget::eventFilter(watched, event);
            }
            if (m_contentHasOwnChrome && me->position().y() >= kChromelessDragBandHeight) {
                // Below the content's own painted header band -- leave
                // it alone so e.g. MapWidget's own buttons still work.
                return QWidget::eventFilter(watched, event);
            }
            emit raiseRequested(m_id);
            beginDrag(me->globalPosition().toPoint());
            return true;
        }
        if (event->type() == QEvent::MouseMove && m_dragging) {
            updateDrag(static_cast<QMouseEvent*>(event)->globalPosition().toPoint());
            return true;
        }
        if (event->type() == QEvent::MouseButtonRelease && m_dragging) {
            endDrag();
            return true;
        }
    }

    return QWidget::eventFilter(watched, event);
}

} // namespace Contestprogramm
