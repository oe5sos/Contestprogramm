// km und Grad im Chat auch fuer Zeilen ohne Locator.
//
// Betreiber am 2026-12-05: neben dem Entwurf ("255 · 11°") standen im
// laufenden Chat nur Striche. Die Locatoren sind aber da: die
// ON4KST-Benutzerliste und das eigene Log. Nachgeschlagenes darf dabei
// weder eine Zeile ausblenden noch in den Austausch geraten.
#include <QtTest>

#include <QSignalSpy>
#include <QTemporaryDir>

#include "app/AppController.h"
#include "core/On4kstClient.h"
#include "core/StationLocatorDirectory.h"
#include "models/ChatFeedModel.h"
#include "ui/ChatPanelWidget.h"
#include "ui/StyleKit.h"

#include <QHeaderView>
#include <QTableView>

using namespace Contestprogramm;

namespace {

SpotCandidate chatLine(const QString& callsign, const QString& grid = QString())
{
    SpotCandidate candidate;
    candidate.callsign = callsign;
    candidate.grid = grid;
    candidate.message = QStringLiteral("qrg?");
    candidate.timestampUtc = QDateTime::currentDateTimeUtc();
    candidate.source = QStringLiteral("on4kst");
    return candidate;
}

QString cell(const ChatFeedModel& model, int row, int column)
{
    return model.data(model.index(row, column)).toString();
}

// Eigener Standort JN67VV, Reichweite 300 km, leeres Log.
struct Station {
    QTemporaryDir dir;
    AppController app;
    bool open()
    {
        if (!dir.isValid() || !app.openDatabase(dir.filePath(QStringLiteral("cp.sqlite")))) {
            return false;
        }
        ContestSettings settings = app.settings();
        settings.ownCallsign = QStringLiteral("OE5SOS");
        settings.ownGrid = QStringLiteral("JN67VV");
        settings.radiusKm = 300;
        app.setSettings(settings);
        return true;
    }
};

} // namespace

class TestChatLocator : public QObject {
    Q_OBJECT
private slots:
    void userLinesCarryTheLocator();
    void otherLinesAreNotUserLines();
    void ownLogBeatsUserListBeatsOlderSources();
    void userListFillsLinesThatArrivedEarlier();
    void lookedUpLocatorNeitherHidesNorEntersTheLine();
    void aLocatorFromTheLineWins();
    void theChatShowsDistanceAndBearingInFull();
};

void TestChatLocator::userLinesCarryTheLocator()
{
    // Die Beispielzeilen aus ON4KST_23001_documentation.txt.
    const QList<QPair<QString, QPair<QString, QString>>> lines{
        {QStringLiteral("UA0|2|DK5EW|Erwin MMMonVHF|JN47NX|0|"), {QStringLiteral("DK5EW"), QStringLiteral("JN47NX")}},
        {QStringLiteral("UA5|2|PA0GUS|GUUS|JO23TA|2|"), {QStringLiteral("PA0GUS"), QStringLiteral("JO23TA")}},
        {QStringLiteral("UM3|2|OZ2M|Bo|JO65FR|2|"), {QStringLiteral("OZ2M"), QStringLiteral("JO65FR")}},
        {QStringLiteral("LOC|1186820576|DK7DR|JN47DP|"), {QStringLiteral("DK7DR"), QStringLiteral("JN47DP")}},
    };
    for (const auto& line : lines) {
        QString call;
        QString grid;
        QVERIFY2(On4kstClient::parseUserLine(line.first, &call, &grid), qPrintable(line.first));
        QCOMPARE(call, line.second.first);
        QCOMPARE(grid, line.second.second);
    }
}

void TestChatLocator::otherLinesAreNotUserLines()
{
    for (const QString& line : {QStringLiteral("US4|2|OH2JXA|1|"), QStringLiteral("UR6|2|RA3MR/3|"),
                                QStringLiteral("UE|2|4777|"), QStringLiteral("UA0|2|DK5EW|"),
                                QStringLiteral("CH|2|1|F6APE|JEAN|0|UA0|0|"), QString()}) {
        QString call;
        QString grid;
        QVERIFY2(!On4kstClient::parseUserLine(line, &call, &grid), qPrintable(line));
    }
}

void TestChatLocator::ownLogBeatsUserListBeatsOlderSources()
{
    StationLocatorDirectory directory;
    QHash<QString, QString> contestLog;
    QHash<QString, QString> older{{QStringLiteral("DL1ABC"), QStringLiteral("JO31AA")}};
    directory.setContestLogLookup([&](const QString& call) { return contestLog.value(call); });
    directory.setFallbackLookup([&](const QString& call) { return older.value(call); });

    QCOMPARE(directory.lookup(QStringLiteral("DL1ABC")), QStringLiteral("JO31AA"));

    QSignalSpy changed(&directory, &StationLocatorDirectory::userListChanged);
    // ON4KST haengt bei einer zweiten Anmeldung "-2" an.
    directory.addFromUserList(QStringLiteral("DL1ABC-2"), QStringLiteral("jn58sm"));
    directory.addFromUserList(QStringLiteral("OK1XY"), QStringLiteral("Prag"));
    QVERIFY(changed.wait(2000));
    QCOMPARE(changed.count(), 1);
    QCOMPARE(changed.first().first().toStringList(), QStringList{QStringLiteral("DL1ABC")});
    QCOMPARE(directory.lookup(QStringLiteral("dl1abc")), QStringLiteral("JN58SM"));
    QCOMPARE(directory.lookup(QStringLiteral("OK1XY")), QString());

    contestLog.insert(QStringLiteral("DL1ABC"), QStringLiteral("JN59NN"));
    QCOMPARE(directory.lookup(QStringLiteral("DL1ABC")), QStringLiteral("JN59NN"));
}

void TestChatLocator::userListFillsLinesThatArrivedEarlier()
{
    Station station;
    QVERIFY(station.open());
    ChatFeedModel& model = station.app.on4kstFeedModel();

    // Beim Anmelden kommen die alten Chatzeilen VOR der Benutzerliste.
    emit station.app.on4kstClient().chatLineReceived(chatLine(QStringLiteral("OE1XYZ")));
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(cell(model, 0, ChatFeedModel::ColumnDistanceKm), Style::unknownDash());

    QSignalSpy reset(&model, &QAbstractItemModel::modelReset);
    emit station.app.on4kstClient().userLocatorReceived(QStringLiteral("OE1XYZ"), QStringLiteral("JN88EF"));
    QVERIFY(reset.wait(2000));

    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(cell(model, 0, ChatFeedModel::ColumnGrid), QStringLiteral("JN88EF"));
    const double km = cell(model, 0, ChatFeedModel::ColumnDistanceKm).toDouble();
    QVERIFY2(km > 150 && km < 230, qPrintable(QString::number(km)));
    QVERIFY(model.geoAt(0).distanceKnown);
    QVERIFY(model.lineAt(0).distanceKnown);
}

void TestChatLocator::lookedUpLocatorNeitherHidesNorEntersTheLine()
{
    Station station;
    QVERIFY(station.open());
    ChatFeedModel& model = station.app.on4kstFeedModel();

    // Rom: weit ausserhalb der 300 km.
    emit station.app.on4kstClient().userLocatorReceived(QStringLiteral("IZ0AAA"), QStringLiteral("JN61GV"));
    emit station.app.on4kstClient().chatLineReceived(chatLine(QStringLiteral("IZ0AAA")));

    QCOMPARE(model.rowCount(), 1); // bleibt stehen
    QVERIFY(cell(model, 0, ChatFeedModel::ColumnDistanceKm).toDouble() > 500);
    QVERIFY(model.geoAt(0).inRange);
    QVERIFY(model.candidateAt(0).grid.isEmpty()); // nichts fuer den Austausch
    QCOMPARE(model.candidateAt(0).knownGrid, QStringLiteral("JN61GV"));
}

void TestChatLocator::aLocatorFromTheLineWins()
{
    Station station;
    QVERIFY(station.open());
    ChatFeedModel& model = station.app.on4kstFeedModel();

    emit station.app.on4kstClient().userLocatorReceived(QStringLiteral("OE3AAA"), QStringLiteral("JN88EF"));
    emit station.app.on4kstClient().chatLineReceived(chatLine(QStringLiteral("OE3AAA"), QStringLiteral("JN77AA")));

    QCOMPARE(model.candidateAt(0).grid, QStringLiteral("JN77AA"));
    QVERIFY(model.candidateAt(0).knownGrid.isEmpty());
    QCOMPARE(cell(model, 0, ChatFeedModel::ColumnGrid), QStringLiteral("JN77AA"));
}

void TestChatLocator::theChatShowsDistanceAndBearingInFull()
{
    Station station;
    QVERIFY(station.open());
    // Lissabon: vierstellig.
    emit station.app.on4kstClient().userLocatorReceived(QStringLiteral("CT1AAA"), QStringLiteral("IM58KR"));
    emit station.app.on4kstClient().chatLineReceived(chatLine(QStringLiteral("CT1AAA")));

    ChatPanelWidget panel;
    panel.setFeedModels(&station.app.on4kstFeedModel(), &station.app.clusterFeedModel());
    panel.resize(740, 300);
    panel.show();
    auto* table = panel.findChild<QTableView*>();
    QVERIFY(table);

    for (const bool asTab : {false, true}) {
        panel.setzeImReiter(asTab);
        QTest::qWait(50);
        QCOMPARE(table->model()->rowCount(), 1);
        const QString text = table->model()->index(0, ChatPanelWidget::ColumnDistance).data().toString();
        QVERIFY2(text.size() >= 10, qPrintable(text));
        const int needed = QFontMetrics(table->font()).horizontalAdvance(text);
        QVERIFY2(table->columnWidth(ChatPanelWidget::ColumnDistance) >= needed + 10,
                 qPrintable(QStringLiteral("%1 passt nicht in %2 (Reiter %3)")
                                .arg(text)
                                .arg(table->columnWidth(ChatPanelWidget::ColumnDistance))
                                .arg(asTab)));
    }
}

QTEST_MAIN(TestChatLocator)
#include "test_chat_locator.moc"
