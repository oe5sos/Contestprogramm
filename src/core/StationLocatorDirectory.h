#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>

class QTimer;

namespace Contestprogramm {

// Welcher Locator zu einem Rufzeichen schon bekannt ist.
//
// Betreiber am 2026-12-05, zum Bildschirm neben dem Entwurf: im Chat
// standen statt km und Grad nur Striche. Eine Chatzeile traegt selten
// einen Locator -- aber der ON4KST-Server schickt die Benutzerliste mit
// jedem Locator, und das eigene Log kennt viele Stationen.
//
// Das Ergebnis ist NACHGESCHLAGEN, nicht gehoert: fuer km, Grad, Karte
// und den Rotorknopf. Es gehoert nicht in den Austausch eines QSOs
// (SpotCandidate::knownGrid, nie SpotCandidate::grid).
//
// Reihenfolge: eigenes Log des laufenden Contests, dann die
// ON4KST-Benutzerliste (was die Station heute angibt), dann aeltere
// Contests und die importierte Liste.
class StationLocatorDirectory : public QObject {
    Q_OBJECT

public:
    using Lookup = std::function<QString(const QString& callsign)>;

    explicit StationLocatorDirectory(QObject* parent = nullptr);

    void setContestLogLookup(Lookup lookup) { m_contestLog = std::move(lookup); }
    void setFallbackLookup(Lookup lookup) { m_fallback = std::move(lookup); }

    void addFromUserList(const QString& callsign, const QString& grid);
    // Leer, wenn nichts bekannt ist.
    QString lookup(const QString& callsign) const;
    int userListCount() const { return m_userList.size(); }

    // So heisst eine Station in diesem Verzeichnis: grossgeschrieben,
    // ohne die "-2", die ON4KST fuer eine zweite Anmeldung anhaengt.
    static QString key(const QString& callsign);

signals:
    // Gesammelt: beim Anmelden kommen hunderte Zeilen auf einmal.
    void userListChanged(const QStringList& keys);

private:
    QHash<QString, QString> m_userList;
    QSet<QString> m_pending;
    QTimer* m_timer = nullptr;
    Lookup m_contestLog;
    Lookup m_fallback;
};

} // namespace Contestprogramm
