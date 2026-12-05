#include "ui/PanelLayoutManager.h"

#include "data/ContestDatabase.h"
#include "ui/PanelContainerWidget.h"

#include <QEvent>
#include <QGuiApplication>
#include <QScreen>
#include <QTimer>
#include <QWidget>

#include <algorithm>
#include <utility>

namespace Contestprogramm {

namespace {

QString layoutKeyFor(const QString& id)
{
    return QStringLiteral("PanelLayout_%1").arg(id);
}

const QString kOrderKey = QStringLiteral("PanelLayoutOrder");

// Die gemerkte Fensterlage eines abgelösten Panels auf einen Schirm
// bringen, den es HEUTE gibt.
//
// Zu Hause zwei Schirme, am Feuerkogel einer: wer ein Panel auf den
// zweiten legt, hat dessen Koordinaten in der Datenbank. Auf dem
// Laptop allein liegt dort nichts mehr -- das Fenster geht auf, ist
// unsichtbar und nicht erreichbar, und mit ihm der Weg zurück, denn
// der Griff zum Andocken sitzt in seiner eigenen Kopfzeile. Gemessen
// mit einem Schirm von 800x800 und einer gemerkten Lage bei 5200,3400
// (tests/test_panel_abloesen.cpp).
//
// Angefasst wird nur, was wirklich unerreichbar wäre: liegt die Lage
// auf einem vorhandenen Schirm und ist ihre obere linke Ecke greifbar,
// bleibt sie auf den Bildpunkt genau stehen.
QRect erreichbareFensterlage(const QRect& gemerkt)
{
    // Platz für die Titelzeile: setGeometry() setzt die INNENfläche,
    // der Rahmen sitzt darüber. Ohne diesen Abstand liegt die
    // Titelzeile unter der Menüleiste und das Fenster lässt sich nicht
    // mehr ziehen.
    constexpr int kTitelzeile = 30;

    const QScreen* ziel = nullptr;
    for (const QScreen* schirm : QGuiApplication::screens()) {
        if (schirm->availableGeometry().intersects(gemerkt)) {
            ziel = schirm;
            break;
        }
    }

    if (!ziel) {
        // Kein Schirm mehr an dieser Stelle: in die Mitte des
        // Hauptschirms, damit es dem Bediener auffällt und greifbar
        // ist.
        const QScreen* haupt = QGuiApplication::primaryScreen();
        if (!haupt) {
            return gemerkt;
        }
        const QRect frei = haupt->availableGeometry();
        QRect lage(QPoint(0, 0), gemerkt.size().boundedTo(frei.size()));
        lage.moveCenter(frei.center());
        if (lage.top() < frei.top() + kTitelzeile) {
            lage.moveTop(frei.top() + kTitelzeile);
        }
        return lage;
    }

    const QRect frei = ziel->availableGeometry();
    QRect lage = gemerkt;
    lage.setSize(lage.size().boundedTo(frei.size()));
    const int x = qBound(frei.left(), lage.left(), qMax(frei.left(), frei.right() - lage.width() + 1));
    const int y = qBound(frei.top() + kTitelzeile, lage.top(),
                         qMax(frei.top() + kTitelzeile, frei.bottom() - lage.height() + 1));
    if (frei.contains(QPoint(lage.left(), lage.top())) && lage.top() >= frei.top() + kTitelzeile
        && lage.size() == gemerkt.size()) {
        return gemerkt;   // war in Ordnung, bleibt auf den Bildpunkt
    }
    lage.moveTo(x, y);
    return lage;
}

} // namespace

PanelLayoutManager::PanelLayoutManager(ContestDatabase& database, QWidget* canvasParent, QObject* parent)
    : QObject(parent)
    , m_database(database)
{
    m_canvas = new QWidget(canvasParent);
    m_canvas->setObjectName(QStringLiteral("panelCanvas"));
    // See clampPanelsToCanvas()'s own comment -- this is what actually
    // catches the canvas settling into its real on-screen size (and any
    // later live resize), the one moment a canvas-bounds clamp can be
    // applied correctly.
    m_canvas->installEventFilter(this);

    m_designSettleTimer = new QTimer(this);
    m_designSettleTimer->setSingleShot(true);
    m_designSettleTimer->setInterval(1500);
}

void PanelLayoutManager::setDesignSettleMs(int ms)
{
    m_designSettleTimer->setInterval(ms);
}

bool PanelLayoutManager::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_canvas && event->type() == QEvent::Resize) {
        // A fresh install: once the canvas has a real size, place the
        // panels by the design that fits it -- before the clamp below,
        // which would otherwise cram the large design into a smaller
        // canvas (see kCompactDesignCanvas). Placed again for every
        // resize within the settle time: the window is first shown at
        // its requested size and only then cut down to the screen by
        // macOS, and the design has to follow the final size (found
        // 2026-09-21: the first profile held the design stretched to
        // the larger, never-seen canvas).
        if (m_freshInstall && canvasHasRealSize() && (!m_initialDesignApplied || m_designSettleTimer->isActive())) {
            m_initialDesignApplied = true;
            m_designSettleTimer->start();
            applyDesignDefaults();
            emit initialDesignApplied();
        }
        clampPanelsToCanvas();
        emit flaecheGeklemmt();
    }
    // Jede Lageänderung eines Panels, die NICHT vom Klemmer kommt, ist
    // die neue gewollte Lage -- egal wer sie gesetzt hat: der Bediener
    // mit der Maus, ein Profil, ein Entwurf oder ein Aufruf von außen.
    // Ein Engpass statt vieler Stellen, die man einzeln nachziehen
    // müsste (und von denen ich beim ersten Versuch zwei übersehen
    // habe).
    if (!m_clampingNow && (event->type() == QEvent::Move || event->type() == QEvent::Resize)) {
        for (auto it = m_panels.begin(); it != m_panels.end(); ++it) {
            if (it.value().container == watched) {
                it.value().desiredGeometry = it.value().container->geometry();
                break;
            }
        }
    }
    return QObject::eventFilter(watched, event);
}

bool PanelLayoutManager::canvasFitsLargeDesign(const QSize& canvasSize)
{
    return canvasSize.width() >= kLargeDesignCanvas.width() && canvasSize.height() >= kLargeDesignCanvas.height();
}

int PanelLayoutManager::designWidth() const
{
    return canvasFitsLargeDesign(m_canvas->size()) ? kLargeDesignCanvas.width() : kCompactDesignCanvas.width();
}

QRect PanelLayoutManager::scaledCompactRect(const QRect& rect, const QSize& canvasSize)
{
    // The compact design is drawn for kCompactDesignCanvas; a canvas
    // that is bigger (but still too small for the large design -- a
    // 1080p monitor) gets it stretched to fill, positions and sizes
    // alike, never shrunk (a smaller canvas is the clamp's business).
    const double fx = std::max(1.0, canvasSize.width() / double(kCompactDesignCanvas.width()));
    const double fy = std::max(1.0, canvasSize.height() / double(kCompactDesignCanvas.height()));
    return QRect(qRound(rect.x() * fx), qRound(rect.y() * fy), qRound(rect.width() * fx), qRound(rect.height() * fy));
}

void PanelLayoutManager::applyDesignDefaults()
{
    const bool large = canvasFitsLargeDesign(m_canvas->size());
    for (auto it = m_panels.begin(); it != m_panels.end(); ++it) {
        PanelContainerWidget* container = it.value().container;
        // Unlock first -- trySetGeometry() is a no-op while locked, and
        // "reset" means the operator wants their panels back where they
        // started, not to stay stuck wherever they were locked.
        container->setLocked(false);
        const QRect ziel = (large || it.value().compactGeometry.isNull())
            ? it.value().defaultGeometry
            : scaledCompactRect(it.value().compactGeometry, m_canvas->size());
        // Der Entwurf sagt, wo das Panel hin soll -- ab jetzt ist das
        // die gewollte Lage, an der sich der Klemmer orientiert.
        it.value().desiredGeometry = ziel;
        container->trySetGeometry(ziel);
        if (!large && it.value().compactGeometry.isNull() && it.key() != QStringLiteral("cwMacroRow")) {
            // No place in the compact design: Fenster > Panels brings it
            // back, at its large-design spot.
            container->setVisible(false);
        }
    }
}

PanelContainerWidget* PanelLayoutManager::registerPanel(const QString& id, const QString& title, QWidget* content,
                                                         bool contentHasOwnChrome, const QRect& defaultGeometry,
                                                         const QRect& compactGeometry)
{
    auto* container = new PanelContainerWidget(id, title, content, contentHasOwnChrome, m_canvas);

    // Scoped to `id` -- see saveLayout()'s own doc comment for why a
    // save triggered by ONE panel must not also re-persist every OTHER
    // panel's current geometry (which can be a transient
    // clampPanelsToCanvas() shrink, not a real edit).
    connect(container, &PanelContainerWidget::geometryEdited, this, [this, id]() {
        // Nur ein echter Griff des Bedieners ändert die gewollte Lage --
        // geometryEdited kommt genau dafür, nicht für das Zurückklemmen
        // (siehe PanelEntry::desiredGeometry).
        const auto it = m_panels.find(id);
        if (it != m_panels.end() && it.value().container) {
            it.value().desiredGeometry = it.value().container->geometry();
        }
        saveLayout(id);
    });
    connect(container, &PanelContainerWidget::lockedChanged, this, [this, id](bool) { saveLayout(id); });
    connect(container, &PanelContainerWidget::raiseRequested, this, &PanelLayoutManager::bumpZOrder);
    // Jede Lageänderung außerhalb des Klemmers ist die neue gewollte
    // Lage. Zwei Wege, weil keiner allein alles erwischt:
    //  * geometryApplied deckt jedes programmatische trySetGeometry ab
    //    (Laden, Entwurf, Profil, fremder Aufrufer) -- auch bei einem
    //    noch nicht gezeigten Panel, das von Qt kein Move/Resize
    //    bekommt (so laufen die Prüfstände);
    //  * der Ereignisfilter deckt Ziehen und Größenziehen ab, die
    //    move()/resize() direkt rufen (siehe eventFilter()).
    connect(container, &PanelContainerWidget::geometryApplied, this, [this, id](const QRect& rect) {
        if (m_clampingNow) {
            return;
        }
        const auto it = m_panels.find(id);
        if (it != m_panels.end()) {
            it.value().desiredGeometry = rect;
        }
    });
    container->setDockTarget(m_canvas);
    connect(container, &PanelContainerWidget::floatingChanged, this, [this, id](bool floating) {
        // Zurueck von aussen (siehe vonAussenGefuehrt): hier wird nichts
        // gemerkt, sondern das Gemerkte wiederhergestellt.
        const PanelContainerWidget* c = panel(id);
        if (!floating && c && c->vonAussenGefuehrt()) {
            emit vonAussenZurueck(id);
            return;
        }
        // Auch der Rückweg über das ✕ des Fensters gehört gemerkt.
        saveLayout(id);
    });
    container->installEventFilter(this);

    PanelEntry entry;
    entry.container = container;
    entry.compactGeometry = compactGeometry;
    entry.defaultGeometry = defaultGeometry;
    m_panels.insert(id, entry);

    if (!m_zOrder.contains(id)) {
        m_zOrder.append(id);
    }

    loadLayoutForPanel(id, container, defaultGeometry);
    // Was hier steht -- aus der Datenbank geholt oder die Vorgabe --,
    // ist die gewollte Lage. Der Klemmer rechnet ab ihr, damit eine
    // vorübergehend kleinere Fläche sie nicht dauerhaft verschiebt.
    m_panels[id].desiredGeometry = container->geometry();
    container->show();
    container->raise();
    return container;
}

PanelContainerWidget* PanelLayoutManager::panel(const QString& id) const
{
    const auto it = m_panels.constFind(id);
    return it == m_panels.constEnd() ? nullptr : it.value().container;
}

void PanelLayoutManager::loadLayoutForPanel(const QString& id, PanelContainerWidget* container,
                                             const QRect& defaultGeometry)
{
    const QString raw = m_database.settingValue(layoutKeyFor(id));
    if (raw.isEmpty()) {
        container->trySetGeometry(defaultGeometry);
        return;
    }
    m_sawSavedLayout = true;

    // x|y|w|h|locked -- same pipe-joined-fields shape ContainerWidget::
    // serialize() uses, scoped down to the fields this simpler system
    // actually has.
    const QStringList parts = raw.split(QLatin1Char('|'));
    if (parts.size() < 5) {
        container->trySetGeometry(defaultGeometry);
        return;
    }

    bool xOk = false;
    bool yOk = false;
    bool wOk = false;
    bool hOk = false;
    const int x = parts[0].toInt(&xOk);
    const int y = parts[1].toInt(&yOk);
    const int w = parts[2].toInt(&wOk);
    const int h = parts[3].toInt(&hOk);
    if (!xOk || !yOk || !wOk || !hOk) {
        container->trySetGeometry(defaultGeometry);
        return;
    }

    // Geometry first, then lock -- restoring a locked panel's geometry
    // through the same trySetGeometry() gate everything else uses would
    // otherwise be a no-op, exactly the same ordering restoreState()
    // uses for ContainerWidget::deserialize() + setLocked().
    container->trySetGeometry(QRect(x, y, w, h));
    container->setLocked(parts[4].compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0);

    // War es abgelöst, kommt es abgelöst zurück -- an derselben Stelle
    // auf dem Schirm. Wer ein Panel auf den zweiten Bildschirm legt,
    // will es dort beim nächsten Start wiederfinden.
    if (parts.size() >= 10 && parts[5] == QStringLiteral("float")) {
        bool fxOk = false;
        bool fyOk = false;
        bool fwOk = false;
        bool fhOk = false;
        const int fx = parts[6].toInt(&fxOk);
        const int fy = parts[7].toInt(&fyOk);
        const int fw = parts[8].toInt(&fwOk);
        const int fh = parts[9].toInt(&fhOk);
        container->setDockTarget(m_canvas);
        container->setFloating(true);
        if (fxOk && fyOk && fwOk && fhOk) {
            container->setGeometry(erreichbareFensterlage(QRect(fx, fy, fw, fh)));
        }
    }
}

void PanelLayoutManager::finalizeInitialLayout()
{
    const QString orderRaw = m_database.settingValue(kOrderKey);
    if (orderRaw.isEmpty()) {
        return;
    }

    const QStringList savedOrder = orderRaw.split(QLatin1Char(','), Qt::SkipEmptyParts);
    QStringList applied;
    for (const QString& id : savedOrder) {
        if (PanelContainerWidget* container = panel(id)) {
            container->raise();
            applied.append(id);
        }
    }
    // Panels the saved order didn't mention (registered this session
    // but never saved before) keep whatever stacking the loop above
    // already put them in relative to each other -- append them after
    // the saved ones, in registration order, so the very next
    // saveLayout() call persists the order actually on screen instead
    // of the pre-restore registration order still sitting in m_zOrder.
    for (const QString& id : std::as_const(m_zOrder)) {
        if (!applied.contains(id)) {
            applied.append(id);
        }
    }
    m_zOrder = applied;
}

void PanelLayoutManager::raisePanel(const QString& id)
{
    if (PanelContainerWidget* container = panel(id)) {
        container->raise();
        bumpZOrder(id);
    }
}

void PanelLayoutManager::bumpZOrder(const QString& id)
{
    if (!m_zOrder.contains(id)) {
        return;
    }
    m_zOrder.removeAll(id);
    m_zOrder.append(id);
    // A raise never changes `id`'s own geometry -- scoped the same as
    // every other single-panel save (see saveLayout()'s doc comment);
    // the order itself is always written in full below regardless.
    saveLayout(id);
}

void PanelLayoutManager::resetToDefaultLayout()
{
    // The design that fits the canvas as it is right now -- on a small
    // screen the compact one, not the large one clamped into it.
    applyDesignDefaults();
    saveLayout();
}

void PanelLayoutManager::revealPanel(const QString& id)
{
    PanelContainerWidget* container = panel(id);
    if (!container) {
        return;
    }
    // Sichtbar machen gehört dazu. "Reveal" hieß bisher nur "nach vorne
    // und auf die Fläche" -- ein VERSTECKTES Panel blieb versteckt, und
    // der Aufrufer musste selbst daran denken.
    //
    // Live gefunden 2026-09-28: Panels, die in den Seitenbereich gelegt
    // wurden, waren danach spurlos weg. Der Bereich hat auf dem
    // 13"-Layout keine Vorgabe, ist also anfangs versteckt -- und blieb
    // es, während die Panels hineinwanderten.
    container->setVisible(true);
    raisePanel(id);
    clampPanelToCanvas(container);
}

bool PanelLayoutManager::canvasHasRealSize() const
{
    // A QWidget that was never laid out reports a placeholder (100×30);
    // clamping panels into that shrinks every one of them to its
    // minimum in the top-left corner, for good -- the clamp never grows
    // anything back. Seen on a fresh install's first run (the first-run
    // dialog's event loop laid the canvas out early) and again, worse,
    // when applying a profile in the constructor started clamping
    // (2026-09-21): every start opened a heap of minimal panels.
    return m_canvas && m_canvas->width() >= 300 && m_canvas->height() >= 200;
}

void PanelLayoutManager::clampPanelsToCanvas()
{
    if (!canvasHasRealSize()) {
        return;
    }
    for (auto it = m_panels.constBegin(); it != m_panels.constEnd(); ++it) {
        clampPanelToCanvas(it.value().container);
    }
}

// Die gewollte Lage eines Panels; ohne gemerkte die aktuelle (ein
// Panel, das nie durch registerPanel gegangen ist, gibt es nicht --
// die Rückfallebene ist reine Vorsicht).
void PanelLayoutManager::setPanelFloating(const QString& id, bool floating)
{
    const auto it = m_panels.find(id);
    if (it == m_panels.end() || !it.value().container) {
        return;
    }
    PanelContainerWidget* container = it.value().container;
    if (container->isFloating() == floating) {
        return;
    }
    // Vor dem Andocken fragen -- setFloating() loescht das Zeichen.
    const bool vonAussenZurueck = !floating && container->vonAussenGefuehrt();
    container->setDockTarget(m_canvas);
    container->setFloating(floating);
    if (!vonAussenZurueck) {
        saveLayout(id);
    }
}

bool PanelLayoutManager::isPanelFloating(const QString& id) const
{
    const auto it = m_panels.constFind(id);
    return it != m_panels.constEnd() && it.value().container && it.value().container->isFloating();
}

bool PanelLayoutManager::applyTransientGeometry(PanelContainerWidget* container, const QRect& rect)
{
    if (!container) {
        return false;
    }
    // Derselbe Schutz wie beim Klemmen -- siehe m_clampingNow.
    const bool vorher = m_clampingNow;
    m_clampingNow = true;
    const bool ok = container->trySetGeometry(rect);
    m_clampingNow = vorher;
    return ok;
}

QRect PanelLayoutManager::desiredGeometryFor(PanelContainerWidget* container) const
{
    for (auto it = m_panels.constBegin(); it != m_panels.constEnd(); ++it) {
        if (it.value().container == container) {
            return it.value().desiredGeometry.isNull() ? container->geometry() : it.value().desiredGeometry;
        }
    }
    return container->geometry();
}

void PanelLayoutManager::clampPanelToCanvas(PanelContainerWidget* container)
{
    // A locked panel is frozen exactly where the operator put it --
    // trySetGeometry() already refuses to move a locked panel for any
    // other caller (see PanelContainerWidget::trySetGeometry()), so this
    // leaves locked panels alone too rather than silently unsticking
    // them out from under a lock.
    if (!container || container->isLocked() || !canvasHasRealSize()) {
        return;
    }
    // Nur Panels, die wirklich IN der Fläche liegen. Ein abgelöstes
    // Panel ist ein eigenes Fenster, und eines im Seitenbereich ist
    // Kind eines Stapels -- beide hier hineinzuzwingen heißt, ihnen
    // eine Lage auf der Fläche zu geben, die sie gar nicht haben.
    //
    // Härtung, kein belegter Fehler: als im Seitenbereich nach einem
    // Klick auf "BA" die Skeds-Seite stehen blieb, hielt ich den
    // Klemmer für die Ursache. Die Gegenprobe sagt nein -- der
    // Prüfstand bleibt auch OHNE diesen Ausschluss grün. Richtig ist er
    // trotzdem: ein abgelöstes Fenster oder ein eingelegtes Panel hat
    // keine Lage auf der Fläche, in die es geklemmt werden könnte.
    if (container->isFloating() || container->parentWidget() != m_canvas) {
        return;
    }
    const QRect current = container->geometry();
    // Gerechnet wird ab der GEWOLLTEN Lage, nicht ab der sichtbaren.
    // Sonst frisst sich jede vorübergehend kleinere Fläche in das
    // Layout: das Panel wandert nach links oben, und die volle Fläche
    // holt es nie zurück, weil der Klemmer nie etwas vergrößert. Genau
    // das ist Martin am 2026-09-28 passiert -- beim Start geht das
    // Fenster durch Zwischengrößen, und danach stand das Rotor-Panel
    // links statt rechts.
    QRect clamped = desiredGeometryFor(container);
    // Shrink first (mirrors PanelContainerWidget::updateResize()'s
    // own min-size floor), then reposition -- a panel that is both
    // too far right/down AND wider/taller than the canvas needs both
    // to end up fully on-canvas.
    clamped.setWidth(std::min(clamped.width(), std::max(PanelContainerWidget::kMinWidth, m_canvas->width())));
    clamped.setHeight(std::min(clamped.height(), std::max(PanelContainerWidget::kMinHeight, m_canvas->height())));
    const int maxX = std::max(0, m_canvas->width() - clamped.width());
    const int maxY = std::max(0, m_canvas->height() - clamped.height());
    clamped.moveLeft(std::clamp(clamped.left(), 0, maxX));
    clamped.moveTop(std::clamp(clamped.top(), 0, maxY));
    if (clamped != current) {
        // Das Setzen unten darf die gewollte Lage nicht überschreiben --
        // siehe m_clampingNow.
        m_clampingNow = true;
        // trySetGeometry() only (setGeometry() + the min-size floor
        // it already enforces) -- deliberately NOT geometryEdited(),
        // which would persist this on every single resize tick of a
        // live window drag. The clamp is idempotent and re-derives
        // itself from the live canvas size on every resize, so there
        // is nothing that needs to survive as a standalone saved
        // edit; the operator's own next real drag/resize still saves
        // normally through the usual endDrag()/endResize() path.
        container->trySetGeometry(clamped);
        m_clampingNow = false;
    }
}

namespace {
QString serializeGeometry(const PanelContainerWidget* container)
{
    // Bei einem abgelösten Panel ist geometry() die Lage AUF DEM SCHIRM,
    // nicht die in der Fläche -- die merkt sich das Panel selbst für den
    // Rückweg. Gespeichert wird also beides: die Lage in der Fläche
    // (damit ein Andocken dort landet, wo es herkam) und dahinter, dass
    // es abgelöst ist, mit seiner Fensterlage.
    const QRect g = container->isFloating() ? container->dockedGeometry() : container->geometry();
    QString wert = QStringLiteral("%1|%2|%3|%4|%5")
                       .arg(g.x())
                       .arg(g.y())
                       .arg(g.width())
                       .arg(g.height())
                       .arg(container->isLocked() ? QStringLiteral("true") : QStringLiteral("false"));
    // Feld 6 aufwärts: abgelöst und wo. Ältere Stände haben es nicht --
    // loadLayoutForPanel() kommt damit zurecht (parts.size() < 5 ist die
    // einzige harte Grenze), also bleibt eine alte Datenbank lesbar.
    if (container->isFloating()) {
        const QRect f = container->geometry();
        wert += QStringLiteral("|float|%1|%2|%3|%4").arg(f.x()).arg(f.y()).arg(f.width()).arg(f.height());
    }
    return wert;
}
} // namespace

void PanelLayoutManager::saveLayout(const QString& onlyId)
{
    if (m_eingefroren) {
        return;
    }
    // Writing every panel's CURRENT geometry on every single edit used
    // to be the whole body of this method -- but "current" includes
    // whatever clampPanelsToCanvas() last squeezed an UNTOUCHED panel
    // down to while the canvas was temporarily smaller than its real
    // saved layout (a smaller-than-usual window at startup, another
    // panel's drag/resize briefly making room, etc.). clampPanelsToCanvas()
    // deliberately never itself calls saveLayout() (see its own doc
    // comment) precisely so a transient shrink stays visual-only -- but
    // that guarantee only holds if THIS method also never persists a
    // panel nobody actually edited. Confirmed live, 2026-09-12: adding
    // one new panel (and the z-order churn from registering it) alone
    // was enough to silently overwrite four unrelated, already-correct
    // saved panel geometries with their currently-clamped, much smaller
    // values. `onlyId` fixes that: every caller except
    // resetToDefaultLayout() (where every panel's geometry has
    // genuinely just changed) now passes the one id that was actually
    // edited/raised.
    // Nur Lagen, die der Bediener selbst gesetzt hat: ein von aussen
    // gefuehrtes Panel oder eines im Seitenbereich behaelt seinen
    // gespeicherten Platz (siehe lageGehoertDemBediener).
    const auto merke = [this](const QString& id, const PanelContainerWidget* container) {
        if (container->lageGehoertDemBediener()) {
            m_database.setSettingValue(layoutKeyFor(id), serializeGeometry(container));
        }
    };
    if (onlyId.isEmpty()) {
        for (auto it = m_panels.constBegin(); it != m_panels.constEnd(); ++it) {
            merke(it.key(), it.value().container);
        }
    } else if (const auto it = m_panels.constFind(onlyId); it != m_panels.constEnd()) {
        merke(onlyId, it.value().container);
    }
    // The z-order is one global value, not per-panel -- always correct
    // to write in full regardless of which single panel triggered this.
    m_database.setSettingValue(kOrderKey, m_zOrder.join(QLatin1Char(',')));
    emit layoutSaved();
}

} // namespace Contestprogramm
