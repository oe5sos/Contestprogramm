#pragma once

#include "core/Cities.h"
#include "core/CountryBorders.h"
#include "core/terrain/LineOfSight.h"

#include <QColor>
#include <QDateTime>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>
#include <QWidget>

class QAction;
class QLabel;
class QMenu;
class QMouseEvent;
class QPainter;
class QPushButton;
class QToolButton;
class QTimer;

namespace Contestprogramm {

// "Karte / Verbindungen": the own-QTH-centred instrument for the one
// question a VHF contest asks all night -- where to turn the antenna,
// and who is still open there. Rebuilt 2026-09-20 from two chosen
// design sheets (operator: "baue 1 und 4, die man wechseln kann"):
//
//   The radar: a dark scope, range rings, bearing ticks, the stations
//   as dots (green worked, blue open), the rotor as a light cone, the
//   terrain horizon as a dark rim -- thick where mountains block -- and
//   a column of numbers (beam, open in that direction, QSOs/points,
//   ODX). No map ballast. (A second view, "Karte + Horizont" -- a quiet
//   map with the skyline unrolled beneath -- existed from 2026-09-20 to
//   2026-09-21; operator: "karte/horizont bitte weg".)
//
// Every layer the panel had before stays available -- Grid, Ringe,
// Speichen, Gearbeitet, Grenzen, Städte, Altern, Füllen, Rotor 1/2,
// plus Horizont -- behind one ⚙ menu instead of ten checkboxes, and
// all toggles are reported through preferencesChanged() so MainWindow
// can keep them in the settings table (preferencesText()/
// applyPreferencesText()).
//
// Sits in a PanelContainerWidget in header mode: the container's
// PanelHeaderBar carries title, lock and the ⚙ whose menu
// populateOptionsMenu() fills
// -- top right with its own symbol, like every other panel (operator,
// 2026-09-20: "optionen sollen immer rechts oben mit eigenem symbol
// erreichbar sein"). Projection is azimuthal equidistant around the own
// locator: bearing on screen is the bearing to turn the rotor to,
// distance is the distance to log.
class MapWidget : public QWidget {
    Q_OBJECT

public:
    // One plottable row -- a worked QSO or a spotted-but-unworked
    // candidate. freqHz 0 = unknown (passed through candidateActivated
    // unchanged); workedAtUtc invalid = "age unknown, never fade".
    struct Station {
        QString callsign;
        QString grid;
        bool worked = false;
        qint64 freqHz = 0;
        QDateTime workedAtUtc;
        // Der Ort ist nur der Mittelpunkt eines Landes, nicht ein
        // getauschter Locator (auf Kurzwelle der Normalfall, siehe
        // MainWindow::mapGridForCallsign). Solche Punkte bekommen einen
        // gepunkteten Hof -- ein blanker Punkt behauptet eine
        // Genauigkeit, die es hier nicht gibt. Steht bewusst am Ende:
        // die Reihenfolge davor ist die, in der überall im Baum
        // Stationen aufgezählt werden.
        bool approximate = false;
        // Waere diese Station auf diesem Band ein NEUER Multiplikator?
        // Bei CQ WW also ein neues Land. MainWindow fuellt es aus dem
        // MultiplierTracker; die Karte entscheidet damit, wen sie
        // beschriftet, wenn nur noch das Wesentliche hingehoert.
        bool neededMultiplier = false;
        // Locator nachgeschlagen (Benutzerliste, altes Log), nicht
        // gehoert: zum Zeichnen und Drehen gut, nicht fuer den Austausch.
        bool lookedUp = false;
    };

    explicit MapWidget(QWidget* parent = nullptr);

    void setOwnGrid(const QString& grid);
    QString ownGrid() const { return m_ownGrid; }
    void setOwnLabel(const QString& label);

    // Full replace on every change -- contest-scale counts make a
    // re-projection per call a non-issue.
    void setStations(const QVector<Station>& stations);
    const QVector<Station>& stations() const { return m_stations; }

    // Layer toggles. Each also drives the ⚙ menu's checkmark. Grid,
    // cells, borders and cities start off but the worked squares -- the
    // radar without map ballast -- and can be switched on (operator,
    // 2026-09-21: "bei RADAR ein- und ausblenden").
    void setGridLayerVisible(bool visible);
    void setRingsLayerVisible(bool visible);
    void setSpokesLayerVisible(bool visible);
    void setWorkedCellsLayerVisible(bool visible);
    void setBordersLayerVisible(bool visible);
    void setCitiesLayerVisible(bool visible);
    // Die Dämmerungszone: wo gerade die Sonne auf- oder untergeht
    // (core/SolarPosition.h). Auf Kurzwelle die eine Schicht, die über
    // die Ausbreitung etwas sagt; auf UKW ohne Bedeutung, darum aus.
    void setGreylineLayerVisible(bool visible);
    // ── Zwei Schalter fuer die Kurzwelle (2026-10-23) ────────────────
    //
    // Betreiber hat aus vier Entwuerfen „3c" gewaehlt: Punkte nach
    // BAND eingefaerbt, und beschriftet wird nur, was ein neues Land
    // waere. Der Grund steht im Entwurf: auf 10 000 km draengen sich
    // zwanzig Rufzeichen auf wenigen Bildpunkten, und die Farbe sagt
    // mehr als der Name -- sie sagt, wo das Band offen ist.
    //
    // Beide aus, solange niemand sie einschaltet: auf UKW ist das
    // eine Verschlechterung (ein Band, und jeder Name zaehlt).
    void setBandColorsEnabled(bool enabled);
    void setLabelsOnlyNeededEnabled(bool enabled);
    // Betreiber am 2026-10-24: „die symbole fuer die spots sehr gross,
    // ggf. andere variante plus ein ein und ausblenden als option."
    //
    // Spots sind die gespotteten, noch nicht gearbeiteten Stationen.
    // Sie lassen sich ganz ausblenden -- dann steht nur noch das
    // eigene Log in der Karte.
    void setSpotsVisible(bool on);
    /// Die eigenen QSOs -- derselbe Schalter wie fuer die Spots.
    void setWorkedVisible(bool on);
    // Betreiber am 2026-10-25: „man sollte als option die beiden
    // rotoren unterhalb der sonne hier im fenster ein/ausblenden
    // koennen, dann kann man auf wunsch ein fenster sparen. aber dort
    // sollte man auch den rotor drehen koennen."
    //
    // Entwurf A aus drei Blaettern: zwei kleine Scheiben in der
    // Zahlenspalte, live, klickbar, mit der Rueckrichtung als eigenem
    // Schalter.
    void setRotorDialsVisible(bool on);
    void setRotorDialsBackward(bool on);
    // Fuer eine feste Ansicht: die Scheiben zeigen, sobald ein Rotor
    // verbunden ist -- ohne den gemerkten Haken des Bedieners zu aendern.
    void setzeScheibenErzwungen(bool an);
    // Fuer eine Ansicht, die das Rotorfeld selbst in die Spalte legt:
    // die kleinen Scheiben bleiben weg, der gemerkte Haken unberuehrt.
    void setzeScheibenAus(bool aus);
    // Ein ⚙ rechts in der Kopfleiste der Karte, fuer eine Ansicht ohne
    // Panelkopf darueber.
    void setzeOptionenKnopf(bool an);
    // Die Form der festen Ansichten: rechteckig bis an den Rand mit
    // runden Ringen ("Vollflaeche" an, "Flaeche fuellen" aus), ohne die
    // gemerkten Haken zu aendern. Betreiber, 2026-12-05: "Ja, fest
    // rechteckig".
    void setzeBildform(bool an);
    // Wo er sitzt (global), um das Menue daran auszurichten.
    QPoint optionenKnopfUnten() const;
    // Ein Stueck in der Zahlenspalte, unter den Zahlen und ueber den
    // Rotorscheiben ("Naechstes Ziel" neben der Karte). Die Karte setzt
    // nur Lage und Sichtbarkeit; wer es hineinlegt, nimmt es auch wieder
    // heraus (setzeSpaltenWidget(nullptr)).
    void setzeSpaltenWidget(QWidget* widget);
    // Der gepunktete Hof um einen geschaetzten Ort. Auf Kurzwelle hat
    // KEINE Station einen getauschten Locator, also traegt dort jeder
    // Punkt einen Hof -- und ein Hinweis, der immer gilt, sagt nichts
    // mehr und kostet nur den dreifachen Durchmesser. Deshalb aus;
    // auf UKW, wo er wirklich die Ausnahme meint, einschaltbar.
    void setApproximateHaloEnabled(bool on);
    void setAgingEnabled(bool enabled);
    void setFitToWindowEnabled(bool enabled);
    // "Vollfläche": the map uses the whole panel and the panel's own
    // frame is its rim -- no scope circle at all (operator, 2026-10-18:
    // "nicht durch den runden kreis minimiert ... sondern optional
    // flächenfüllend ... die linien des fensters als begrenzer. nur als
    // zusätzliche option"). Off by default; the disc stays the default
    // face. The projection stays azimuthal equidistant and isotropic --
    // the range still lands on the nearer pair of edges, the corners
    // simply reach further out.
    void setFullBleedEnabled(bool enabled);
    void setRotor1HeadingLayerVisible(bool visible);
    void setRotor2HeadingLayerVisible(bool visible);
    void setHorizonLayerVisible(bool visible);
    bool gridLayerVisible() const { return m_layers.grid; }
    bool ringsLayerVisible() const { return m_showRings; }
    bool spokesLayerVisible() const { return m_showSpokes; }
    bool workedCellsLayerVisible() const { return m_layers.cells; }
    bool bordersLayerVisible() const { return m_layers.borders; }
    bool citiesLayerVisible() const { return m_layers.cities; }
    bool greylineLayerVisible() const { return m_layers.greyline; }
    bool agingEnabled() const { return m_showAging; }
    bool fitToWindowEnabled() const { return m_fitToWindow; }
    bool fullBleedEnabled() const { return m_fullBleed; }
    bool rotor1HeadingLayerVisible() const { return m_showRotor1Heading; }
    bool rotor2HeadingLayerVisible() const { return m_showRotor2Heading; }
    bool horizonLayerVisible() const { return m_showHorizon; }

    // Terrain, two levels of detail. The profile (core/terrain/
    // HorizonProfile.h: elevation angle per bearing degree, 360 values)
    // draws the rim and the skyline; without one, the line-of-sight
    // classes per degree (TerrainDataManager::sectorSweep) still give a
    // coarse rim -- Blocked thick, Marginal thin.
    void setHorizonProfile(const QVector<double>& elevationDegByBearing);
    const QVector<double>& horizonProfile() const { return m_horizonProfile; }
    void setTerrainSectors(const QVector<LineOfSightClass>& sectorsByDegree);

    void setRotor1Heading(bool connected, double azimuthDeg, const QString& label);
    // Ob die Verbindung zu diesem Rotor gerade wirklich steht. Die
    // Speiche zeigt weiter, was der Steckplatz verfolgt (Martin,
    // 2026-09-14) -- aber ohne Verbindung gestrichelt und gedämpft,
    // wie der Ring der Rotorscheibe daneben, statt wie eine gemessene
    // Peilung auszusehen. `rotor` ist 1 oder 2.
    void setRotorLinkLive(int rotor, bool live);
    bool rotorLinkLive(int rotor) const { return rotor == 2 ? m_rotor2Live : m_rotor1Live; }
    void setRotor2Heading(bool connected, double azimuthDeg, const QString& label);
    // A second antenna on the same rotor (ContestSettings::rotorN
    // SecondAntennaEnabled/-OffsetDeg): its own cone at heading +
    // offset, in a second colour. Operator, 2026-09-20: "auf rotor 1
    // sind 2 antennen, graph sollte dann auch in 2 richtungen sein".
    void setRotor1SecondAntenna(bool enabled, double offsetDeg);
    void setRotor2SecondAntenna(bool enabled, double offsetDeg);
    // Opening angle (full -3 dB beamwidth) of each rotor's antennas --
    // the cone's width. A map preference (⚙ menu), persisted with the
    // layer toggles; 30° unless set.
    // Die feste Antenne (ContestSettings::fixedAntennaEnabled) -- eine
    // Keule wie die der Rotoren, nur dass sie steht. Martin,
    // 2026-10-08: "bitte auch die keule". `vorhanden` false nimmt sie
    // wieder aus der Karte.
    void setFixedAntennaHeading(bool vorhanden, double azimuthDeg, const QString& label);
    void setFixedAntennaBeamwidthDeg(double degrees);
    double fixedAntennaBeamwidthDeg() const { return m_fixedBeamwidthDeg; }

    void setRotor1BeamwidthDeg(double degrees);
    void setRotor2BeamwidthDeg(double degrees);
    double rotor1BeamwidthDeg() const { return m_beamwidth1Deg; }
    double rotor2BeamwidthDeg() const { return m_beamwidth2Deg; }

    // The radar's number column. Unset (qsos < 0) means "count the
    // worked stations and sum their kilometres" -- MainWindow passes
    // the real contest score so both agree with the Rate panel.
    void setScoreSummary(int qsos, qint64 points, const QString& odxText);

    void setVisibleRangeKm(double rangeKm);
    double visibleRangeKm() const { return m_visibleRangeKm; }
    void zoomIn();
    void zoomOut();

    // Fills `menu` (a fresh QMenu the caller owns and pops up -- MainWindow
    // on PanelHeaderBar::optionsRequested) with the layer toggles, the
    // second-antenna switches and the beamwidth submenus.
    void populateOptionsMenu(QMenu* menu);

    // "view=radar;grid=1;..." -- what MainWindow persists.
    QString preferencesText() const;
    void applyPreferencesText(const QString& text);

    // Pure projection helpers (unit-tested): bearing/distance from the
    // centre of `mapRect` scaled so `visibleRangeKm` lands on its rim,
    // per axis (an ellipse when the rect is not square).
    static QPointF projectBearingDistance(double bearingDeg, double distanceKm, double visibleRangeKm,
                                           const QRectF& mapRect);
    static QVector<QPointF> projectGridSquareCorners(const QString& gridSquare, double homeLat, double homeLon,
                                                       double visibleRangeKm, const QRectF& mapRect);
    static QColor markerColor(bool worked);
    static QColor gridLabelColor(bool worked);
    static QColor agedMarkerColor(const QColor& base, qint64 secondsSinceWorked);

    // The scope rectangle -- its centre is the own station. Tests click
    // there.
    QRectF canvasRectForTest() const { return scopeRect(); }
    // Was die Karte gerade als Peilung führt -- für Prüfstände, die
    // nachsehen, ob eine Drehung am Rotor hier ankommt.
    /// Wo die Scheibe zuletzt lag (1 oder 2) -- fuer den Prueflauf.
    QRectF rotorDialRectForTest(int rotor) const { return m_rotorDialRect[rotor == 2 ? 1 : 0]; }
    double rotorHeadingForTest(int rotor) const { return rotor == 2 ? m_rotor2AzimuthDeg : m_rotor1AzimuthDeg; }
    QRectF openInBeamRectForTest() const { return m_openInBeamRect; }
    /// Jede Keule, die die Karte gerade zeichnet: Richtung in Grad und
    /// ob es die Rueckseite ist. Fuer den Prueflauf -- Beam selbst
    /// bleibt privat.
    QVector<QPair<double, bool>> beamAzimuthsForTest() const;
    /// Wo der Block der Rotorscheiben zuletzt endete und wo die
    /// Legende beginnt -- beide in Widget-Koordinaten, beide beim
    /// Zeichnen gesetzt. Der Prueflauf haelt fest, dass sie einander
    /// nicht ueberschreiben.
    double rotorBlockBottomForTest() const { return m_rotorBlockBottom; }
    double legendTopForTest() const { return m_legendTop; }

    QSize minimumSizeHint() const override;
    QSize sizeHint() const override;

signals:
    // A click on a station (marker or skyline tick).
    // `gridGeschaetzt` sagt, dass `grid` nur der Mittelpunkt des
    // Landes ist und NICHT der Locator der Station (Station::
    // approximate). Zum Drehen des Rotors taugt er, als Austausch
    // nicht -- siehe MainWindow::handleCandidateActivated.
    void candidateActivated(const QString& callsign, const QString& grid, qint64 freqHz,
                            bool gridGeschaetzt = false);
    // The ⚙ menu's "Zweitantenne" entry for rotor 1 or 2 -- the same
    // station setting the settings dialog edits (operator, 2026-09-20:
    // "dies soll eine option sein, dann kann ich es selbst machen");
    // MainWindow stores it and feeds it back via setRotorNSecondAntenna.
    void secondAntennaToggled(int rotor, bool enabled);
    /// Klick in eine der Scheiben in der Zahlenspalte: dreh dorthin.
    void rotorRotateRequested(int rotor, double bearingDeg);
    // View or any layer toggle changed by the operator or a setter.
    void preferencesChanged();
    // Klick auf den ⚙ aus setzeOptionenKnopf().
    void optionenGefragt();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    bool event(QEvent* event) override;

private:
    struct GridCell {
        QString code;
        QVector<QPointF> corners; // always 4 points, screen space
        bool isHome = false;
        bool hasWorked = false;
        bool hasSpotted = false;
        QDateTime freshestWorkedAtUtc;
    };
    struct Plotted {
        const Station* station = nullptr;
        double bearingDeg = 0.0;
        double distanceKm = 0.0;
        QPointF point;
    };

    void buildControls();
    void syncControls();
    void notePreferenceChange();
    void refreshZoomLabel() const;

    // Geometry
    QRectF canvasRect() const;       // everything below the controls
    QRectF paintRect() const;        // what the map is clipped to (the frame in Vollfläche)
    QRectF scopeRect() const;        // the (possibly elliptical) map/scope area
    QRectF numbersRect() const;      // Radar: the column to the right, empty when too narrow
    // The open (spotted, not worked) stations inside rotor 1's cone(s),
    // farthest first -- the "Offen in Richtung" reading, and what a
    // click on it walks through.
    QVector<const Station*> openStationsInBeam() const;
    double horizonAngleAt(int bearingDeg) const; // profile, else from sectors, 0 = flat
    bool hasHorizon() const;
    QVector<Plotted> plotStations(const QRectF& area) const;
    // Where the bearing ray leaves the painted area, pulled `inset` px
    // back along it (negative = outside): the ellipse's rim, or the
    // panel edge in Vollfläche.
    QPointF rimPoint(const QRectF& area, double bearingDeg, double inset) const;
    // How far past visibleRangeKm the painted area still reaches --
    // 1.0 for the disc, up to the diagonal when the frame is the rim.
    double visibleRangeFactor() const;
    QVector<GridCell> computeGridCells(const QRectF& area) const;

    // Painting
    void drawScopeFace(QPainter& painter, const QRectF& area) const;
    void drawBordersLayer(QPainter& painter, const QRectF& area) const;
    void drawGreylineLayer(QPainter& painter, const QRectF& area) const;
    void syncGreylineTimer();
    void drawCitiesLayer(QPainter& painter, const QRectF& area) const;
    void drawGridLayer(QPainter& painter, const QRectF& area) const;
    void drawRingsLayer(QPainter& painter, const QRectF& area) const;
    void drawSpokesLayer(QPainter& painter, const QRectF& area) const;
    void drawHorizonRim(QPainter& painter, const QRectF& area) const;
    void drawRotorHeadingsLayer(QPainter& painter, const QRectF& area) const;
    struct Beam {
        double azimuthDeg = 0.0;
        double halfWidthDeg = 15.0;
        QColor color;
        Qt::PenStyle lineStyle = Qt::SolidLine;
        QString label;
        int labelPx = 11;
        // Die Rueckseite derselben Antenne. Betreiber am 2026-10-28:
        // „der beam strahlt auf der rueckseite auch. dies wollte ich
        // auch farblich, aber im anderen design markieren." Also die
        // FARBE der Antenne, damit man sieht, wessen Rueckseite es ist
        // -- aber blasser, gepunktet und ohne Gradzahl, damit sie nie
        // mit der Hauptrichtung verwechselt wird. drawBeam() macht den
        // Unterschied.
        bool rear = false;
    };
    QVector<Beam> beams() const; // every antenna direction currently to draw
    void drawBeam(QPainter& painter, const QRectF& area, const Beam& beam, bool labelsOnly,
                  QVector<QRectF>* takenLabels = nullptr) const;
    void drawStations(QPainter& painter, const QRectF& area) const;
    void drawHomeMarker(QPainter& painter, const QRectF& area) const;
    void drawNumbersColumn(QPainter& painter, const QRectF& column) const;
    void drawLegend(QPainter& painter, const QPointF& bottomLeft, double width) const;

    QString m_ownGrid;
    QString m_ownLabel;
    QVector<Station> m_stations;
    // Where the "Offen in Richtung" reading was last painted (the
    // click target), and which of its stations the next click takes.
    mutable QRectF m_openInBeamRect;
    int m_openInBeamCursor = 0;
    // The map layers -- off by default but the worked squares: a radar
    // without map ballast.
    struct Layers {
        bool grid = false;
        bool cells = true;
        bool borders = false;
        bool cities = false;
        bool greyline = false;
    };
    Layers m_layers;
    bool m_showRings = true;
    bool m_showSpokes = true;
    bool m_showAging = true;
    // Aus: die Scheibe ist ein Kreis. Angepasst füllt sie zwar die
    // Fläche, aber die Entfernungsringe werden dabei zu Ellipsen, und
    // damit stimmt der abgelesene Winkel nicht mehr -- eine Station auf
    // 45° sitzt auf dem Schirm woanders. Bei einer Karte, deren Zweck
    // das Ablesen von Richtungen ist, wiegt das schwerer als die
    // ungenutzte Breite links und rechts (Martins Entscheidung am
    // Blätterpaar, 2026-09-23). Über das ⚙ der Karte weiterhin
    // umschaltbar.
    bool m_fitToWindow = false;
    bool m_bildform = false;
    bool vollflaeche() const { return m_fullBleed || m_bildform; }
    bool fuelltFlaeche() const { return m_fitToWindow && !m_bildform; }
    // Vollfläche lässt denselben runden Maßstab stehen -- sie nimmt nur
    // den Kreis als Rand weg: deshalb bleibt der abgelesene Winkel hier
    // richtig, anders als beim Anpassen oben.
    bool m_fullBleed = false;
    /// Siehe setBandColorsEnabled / setLabelsOnlyNeededEnabled.
    bool m_bandColors = false;
    bool m_labelsOnlyNeeded = false;
    QAction* m_bandColorsAction = nullptr;
    QAction* m_labelsOnlyNeededAction = nullptr;
    /// Siehe setSpotsVisible / setApproximateHaloEnabled.
    bool m_showSpots = true;
    bool m_showWorked = true;
    QAction* m_workedAction = nullptr;
    /// Siehe setRotorDialsVisible / setRotorDialsBackward.
    bool m_rotorDials = false;
    bool m_rotorDialsBackward = false;
    bool m_scheibenErzwungen = false;
    bool m_scheibenAus = false;
    QPushButton* m_optionenKnopf = nullptr;
    QWidget* m_spaltenWidget = nullptr;
    // Sollen die Scheiben gerade gezeichnet werden?
    bool scheibenGezeigt() const
    {
        if (m_scheibenAus) {
            return false;
        }
        return m_rotorDials || (m_scheibenErzwungen && (m_rotor1Connected || m_rotor2Connected));
    }
    // Das Spaltenstueck auf `ziel` legen (leer = verstecken).
    void legeSpaltenWidget(const QRect& ziel) const;
    QAction* m_rotorDialsAction = nullptr;
    QAction* m_rotorDialsBackAction = nullptr;
    /// Wo die beiden Scheiben zuletzt lagen -- fuer den Klick.
    mutable QRectF m_rotorDialRect[2];
    mutable double m_rotorBlockBottom = 0.0;
    mutable double m_legendTop = 0.0;
    bool m_approxHalo = false;
    QAction* m_spotsAction = nullptr;
    QAction* m_approxHaloAction = nullptr;
    bool m_showRotor1Heading = true;
    bool m_showRotor2Heading = true;
    bool m_showHorizon = true;
    double m_visibleRangeKm = 400.0;
    QVector<double> m_horizonProfile;
    QVector<LineOfSightClass> m_terrainSectors;
    bool m_rotor1Connected = false;
    bool m_rotor1Live = false;
    bool m_rotor2Live = false;
    double m_rotor1AzimuthDeg = 0.0;
    QString m_rotor1Label;
    bool m_rotor2Connected = false;
    double m_rotor2AzimuthDeg = 0.0;
    QString m_rotor2Label;
    bool m_rotor1SecondEnabled = false;
    double m_rotor1SecondOffsetDeg = 0.0;
    bool m_rotor2SecondEnabled = false;
    double m_rotor2SecondOffsetDeg = 0.0;
    bool m_fixedAntennaPresent = false;
    double m_fixedAntennaAzimuthDeg = 0.0;
    QString m_fixedAntennaLabel;
    double m_fixedBeamwidthDeg = 30.0;
    double m_beamwidth1Deg = 30.0;
    double m_beamwidth2Deg = 30.0;
    int m_scoreQsos = -1;
    qint64 m_scorePoints = 0;
    QString m_scoreOdx;
    QVector<CountryBorderRing> m_countryBorders;
    QVector<CityPoint> m_cities;

    QWidget* m_controlsRow = nullptr;
    QAction* m_gridAction = nullptr;
    QAction* m_ringsAction = nullptr;
    QAction* m_spokesAction = nullptr;
    QAction* m_workedCellsAction = nullptr;
    QAction* m_bordersAction = nullptr;
    QAction* m_citiesAction = nullptr;
    QAction* m_agingAction = nullptr;
    QAction* m_fitAction = nullptr;
    QAction* m_fullBleedAction = nullptr;
    QAction* m_rotor1Action = nullptr;
    QAction* m_rotor2Action = nullptr;
    QAction* m_horizonAction = nullptr;
    QAction* m_rotor1OneAction = nullptr;
    QAction* m_rotor1SecondAction = nullptr;
    QAction* m_rotor2OneAction = nullptr;
    QAction* m_rotor2SecondAction = nullptr;
    QPushButton* m_zoomOutButton = nullptr;
    QPushButton* m_zoomInButton = nullptr;
    QLabel* m_zoomRangeLabel = nullptr;
    QAction* m_greylineAction = nullptr;
    QTimer* m_agingRefreshTimer = nullptr;
    // Die Graulinie wandert 15 Grad je Stunde -- einmal je Minute neu
    // zeichnen reicht, und nur solange die Schicht an ist.
    QTimer* m_greylineTimer = nullptr;
    bool m_syncingControls = false;
};

} // namespace Contestprogramm
