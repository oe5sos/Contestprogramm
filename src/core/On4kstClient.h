#pragma once

// =================================================================
// src/core/On4kstClient.h  (Contestprogramm)
// =================================================================
//
// Contestprogramm-original. Architecture ported from
// Longpath/NereusSDR's DxClusterClient.h/.cpp (QTcpSocket +
// exponential-backoff reconnect + telnet-IAC stripping + line-buffered
// reads + signal-based output, public *ForTest() seams for the parser)
// -- see the plan's "ON4KST-Telnet-Client" section for the concrete
// protocol this speaks instead of DxClusterClient's free-text
// "DX de ..." parsing:
//
//   Port 23001, line-based text protocol.
//   Login:      LOGIN|callsign|password|chat_id|client_version|
//   Confirm:    SDONE|chat_id|
//   Failure:    LOGSTAT|code|message|
//   Room:       chat_id 2 = 144/432 MHz (this program's target room);
//               /CHAT value switches rooms after login ("50"/"144"/
//               "GHZ"/"EME"/"HF") -- SO STEHT ES IN DER wtKST-DOKU,
//               nachgeprüft ist es NICHT. Die einzige belegte Stelle,
//               an der ein Raum gesetzt wird, ist das Login selbst
//               (LOGINC|...|chat_id|) und die Bestätigung des Servers
//               (LOGSTAT|100|chat_id|). Wer wissen will, in welchem
//               Raum er sitzt, sieht auf roomObserved(): die chat_id,
//               die in den eingehenden Zeilen wirklich steht.
//   Spot:       DL|unix_time|dx_utc|spotter|qrg|dx|info|spotter_locator|dx_locator|
//   Chat:       CH|chat_id|date|callsign|firstname|destination|msg|highlight|
//               (CR|... in the login batch, same fields)
//   Keepalive:  server sends CK|, client replies with a bare "\r\n".
//   Commands:   /AWAY, /BACK, /CQ callsign msg, /SHLOC callsign, /QUIT.
//
// Per the plan's own "Offene Punkte": this is implemented against the
// wtKST protocol documentation quoted in the plan, not verified live --
// that verification is a deliberate separate manual step for the
// operator, later, with real credentials. This class and its tests
// never connect to the real www.on4kst.org:23001.
//
// =================================================================
// Modification history (Contestprogramm):
//   2026-09-09 — Created in C++20/Qt6, architecture ported from
//                 Longpath/NereusSDR's DxClusterClient. AI-assisted via
//                 Anthropic Claude Code, operator Ralph Martin Fischer.
// =================================================================

#include "core/SpotCandidate.h"

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QTcpSocket>
#include <QTimer>

#include <atomic>

namespace Contestprogramm {

class On4kstClient : public QObject {
    Q_OBJECT

public:
    // ON4KST's combined 144/432 MHz room, per the plan's chat-id table
    // (1=50/70 MHz, 2=144/432 MHz, 3=microwave, 4=EME/JT65, 5=low band,
    // 7=50 MHz IARU R2).
    static constexpr int kChatIdVhfUhf = 2;

    explicit On4kstClient(QObject* parent = nullptr);
    ~On4kstClient() override;

    void connectAndLogin(const QString& host, quint16 port,
                          const QString& callsign, const QString& password,
                          int chatId = kChatIdVhfUhf);
    void disconnectFromServer();
    bool isConnected() const { return m_connected; }
    bool isLoggedIn() const { return m_loggedIn; }

    // Den Raum wechseln. Geht NUR über ein neues Login: die chat_id ist
    // ein Feld von LOGINC, und der Server bestätigt sie mit
    // LOGSTAT|100|chat_id|. Das früher hier verschickte "/CHAT <wert>"
    // stammt aus der wtKST-Doku, die dieser Client selbst als
    // ungeprüft führt -- Martin, 2026-09-29: "bitte kontrolliere ob
    // dieser chat auch wirklich den raum ändert." Ob es wirkt, zeigt
    // roomObserved(): die chat_id, die in den eingehenden Zeilen steht.
    void switchRoom(int chatId);
    int currentChatId() const { return m_chatId; }

    // Für Prüfstände: steht ein neuer Anlauf an, und wie lange dauert
    // es noch? Ein abgelehnter Login darf nicht das Ende sein.
    // Sofort einen neuen Anlauf nehmen, ohne auf den Takt zu warten --
    // für den Knopf "Neu verbinden" im ⚙ des Chats.
    void reconnectNow();

    bool hasPendingRetryForTest() const;
    int pendingRetryDelayMsForTest() const;
    void sendChatMessage(const QString& text);
    void sendCqCall(const QString& callsign, const QString& message); // "/CQ callsign message"
    void sendAway();
    void sendBack();

    // Public test seams -- same idea as DxClusterClient's *ForTest()
    // methods: exercise the parser/stripper without a live socket.
    static bool parseDxSpotLineForTest(const QString& line, SpotCandidate& candidateOut);
    static bool parseChatLineForTest(const QString& line, SpotCandidate& candidateOut);
    // Die Zeilen, die einen Locator zu einem Rufzeichen tragen:
    //   UA0|chat|call|firstname|locator|state|   (Liste beim Anmelden)
    //   UA5|... (neu dazugekommen), UM3|... (geaendert)
    //   LOC|unix_time|call|locator|
    static bool parseUserLine(const QString& line, QString* callsign, QString* grid);
    // Eine Zeile des Servers als Text. Er reicht durch, was die Sender
    // schicken -- die einen UTF-8, die anderen Latin-1.
    static QString decodeLine(const QByteArray& bytes);
    static void stripTelnetIACForTest(QByteArray& buf) { stripTelnetIACBuffer(buf); }

signals:
    void connected();
    void disconnected();
    void connectionError(const QString& error);
    void loggedIn(int chatId);
    void loginFailed(int code, const QString& message);
    void spotReceived(const SpotCandidate& candidate);
    void chatLineReceived(const SpotCandidate& candidate); // grid may be empty
    void userLocatorReceived(const QString& callsign, const QString& grid);
    void rawLineReceived(const QString& line);
    // Der Raum, aus dem die zuletzt eingegangene Chatzeile kam (das
    // Feld chat_id in CH|/CR|). Damit lässt sich NACHSEHEN, in welchem
    // Raum man wirklich sitzt, statt es zu glauben -- Martin,
    // 2026-09-28: "bitte kontrolliere ob dieser chat auch wirklich den
    // raum ändert."
    void roomObserved(int chatId);

private:
    // Meldet sich mit dem vorgemerkten Raum neu an -- siehe switchRoom().
    void startPendingRoomLogin();

private slots:
    void onConnected();
    void onDisconnected();
    void onReadyRead();
    void onSocketError(QAbstractSocket::SocketError err);
    void onReconnectTimer();
    // Arms the exponential-backoff reconnect (once; never after a
    // deliberate disconnect) -- shared by a lost connection and a
    // connect attempt that never got through.
    void scheduleReconnect();

private:
    void sendRaw(const QString& line); // appends "\r\n"
    void handleLine(const QString& line);
    void stripTelnetIAC();
    static void stripTelnetIACBuffer(QByteArray& buf);

    QTcpSocket* m_socket;
    QByteArray  m_readBuffer;
    // Hard cap on the unparsed read buffer -- see onReadyRead(). A
    // ON4KST line is tens of bytes; a megabyte without a single
    // newline in it is a broken peer, not a long line.
    static constexpr int kMaxBufferBytes = 1024 * 1024;
    QTimer*     m_reconnectTimer;
    QTimer*     m_connectTimer; // one connect attempt's deadline; restarted per attempt, never stale

    QString m_host;
    quint16 m_port{23001};
    QString m_callsign;
    QString m_password;
    int     m_chatId{kChatIdVhfUhf};
    int     m_observedChatId{-1};   // aus eingehenden CH|/CR|-Zeilen
    int     m_pendingRoomChatId{0}; // gewünschter Raum, sobald die Leitung unten ist
    bool    m_loginRejected{false}; // letzter Login abgelehnt -> langsamer weiterprobieren

    std::atomic<bool> m_connected{false};
    bool    m_loggedIn{false};
    bool    m_intentionalDisconnect{false};
    int     m_reconnectAttempts{0};

    static constexpr int kMaxReconnectDelayMs = 60000;
    static constexpr int kInitialReconnectDelayMs = 5000;
    // Nach einem abgelehnten Login: langsamer Takt statt Aufgeben.
    static constexpr int kRejectedLoginRetryDelayMs = 60000;   // 1 min
    static constexpr int kRejectedLoginMaxDelayMs = 600000;    // 10 min
    static constexpr int kConnectTimeoutMs = 10000;
};

} // namespace Contestprogramm
